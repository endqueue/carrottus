/*
 * crgpu_record_measure — what recording a draw and a dispatch costs on the
 * CPU (crgpu_draw_dispatch_checks_draft.h's test 10, objects_record_measure;
 * cards S55 and S56). Not a ctest: it measures, it checks nothing but that
 * every object is made, and its figures go into CRGPU_DEVICE_TODO.md.
 *
 *   crgpu_record_measure [--adapter N]
 *
 * - 1,000,000 crgpu_command_list_draw_instanced() calls recorded inside
 *   one pass, the pipeline bound once.
 * - 100,000 crgpu_command_list_dispatch() calls recorded after one bind of
 *   a compute pipeline.
 *
 * Each is recorded ROUNDS times after one warm-up round, between
 * crgpu_command_list_begin() and crgpu_command_list_end(), never submitted;
 * the median, minimum and maximum of the rounds are printed, in
 * nanoseconds a call. Run it in Release, with no validation layer.
 */

#include <crgpu.h>
#include <crperf.h>

#include "crgpu_test_shaders.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROUNDS 3
#define DRAWS 1000000u
#define DISPATCHES 100000u

static int failures = 0;

#define CHECK(cond)                                                              \
	do {                                                                         \
		if (!(cond)) {                                                           \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			++failures;                                                          \
		}                                                                        \
	} while (0)

static crgpu_shader_module make_module(crgpu_device device, CRGPU_SHADER_FORMAT format, const crgpu_test_shader *shader) {
	const crgpu_shader_module_desc desc = crgpu_test_module_desc(shader, format, shader->entry_point);
	crgpu_shader_module module = NULL;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_SUCCESS);
	return module;
}

static int compare_u64(const void *a, const void *b) {
	const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
	return x < y ? -1 : x > y ? 1 : 0;
}

static void print_rounds(const char *what, uint64_t rounds[ROUNDS], uint32_t calls) {
	qsort(rounds, ROUNDS, sizeof(uint64_t), compare_u64);
	printf("objects_record_measure: %s: median %.2f ns a call (min %.2f, max %.2f), %u calls, %d rounds\n", what,
	       (double)rounds[ROUNDS / 2] / calls, (double)rounds[0] / calls, (double)rounds[ROUNDS - 1] / calls, calls, ROUNDS);
}

int main(int argc, char **argv) {
	uint32_t adapter_index = 0;
	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--adapter") == 0 && i + 1 < argc) {
			adapter_index = (uint32_t)strtoul(argv[++i], NULL, 10);
		} else {
			fprintf(stderr, "usage: crgpu_record_measure [--adapter N]\n");
			return 2;
		}
	}
	CR_ALLOCATOR allocator = cr_allocator_system();
	crgpu_instance_desc instance_desc;
	memset(&instance_desc, 0, sizeof(instance_desc));
	instance_desc.base.type        = CR_STRUCT_TYPE_GPU_INSTANCE_DESC;
	instance_desc.allocator        = &allocator;
	instance_desc.application_name = "crgpu_record_measure";
	instance_desc.engine_name      = "crgpu_record_measure";
	crgpu_instance instance        = NULL;
	if (crgpu_instance_create(&instance_desc, &instance) != CR_SUCCESS) {
		fprintf(stderr, "crgpu_record_measure: no instance\n");
		return 1;
	}
	const crgpu_adapter *adapters = NULL;
	uint32_t adapter_count        = 0;
	crgpu_adapter_enumerate(instance, &adapters, &adapter_count);
	if (adapter_index >= adapter_count) {
		fprintf(stderr, "crgpu_record_measure: no adapter %u (%u listed)\n", adapter_index, adapter_count);
		crgpu_instance_destroy(instance);
		return 2;
	}
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapters[adapter_index], &properties) == CR_SUCCESS);
	printf("crgpu_record_measure: adapter %u: %s\n", adapter_index, properties.description);
	const CRGPU_SHADER_FORMAT format = crgpu_test_shader_format(properties.shader_formats);

	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.direct_queue_count = 1;
	device_desc.max_descriptors    = 16;
	device_desc.max_samplers       = 4;
	device_desc.debug_name         = "crgpu_record_measure";
	crgpu_device device            = NULL;
	CHECK(crgpu_device_create(adapters[adapter_index], &device_desc, &device) == CR_SUCCESS);
	if (!device) {
		crgpu_instance_destroy(instance);
		return 1;
	}
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type          = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type               = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator commands  = NULL;
	crgpu_command_list cmd            = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &commands) == CR_SUCCESS);
	if (commands)
		CHECK(crgpu_command_list_create(commands, &cmd) == CR_SUCCESS);

	// The draws: the clip shaders, one quad over a 4 x 4 target.
	crgpu_shader_module vertex   = make_module(device, format, &crgpu_test_objects_clip_vert);
	crgpu_shader_module fragment = make_module(device, format, &crgpu_test_objects_clip_frag);
	crgpu_graphics_pipeline_desc gd;
	memset(&gd, 0, sizeof(gd));
	gd.base.type                           = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	gd.vertex_module                       = vertex;
	gd.fragment_module                     = fragment;
	gd.vertex_attributes[0].format         = CRGPU_FORMAT_R32G32B32A32_FLOAT;
	gd.vertex_attribute_count              = 1;
	gd.vertex_bindings[0].stride           = 4 * sizeof(float);
	gd.vertex_binding_count                = 1;
	gd.primitive_topology                  = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	gd.cull_mode                           = CRGPU_CULL_MODE_NONE;
	gd.depth_compare_op                    = CRGPU_COMPARE_OP_ALWAYS;
	gd.color_attachment_formats[0]         = CRGPU_FORMAT_R8G8B8A8_UNORM;
	gd.color_attachment_count              = 1;
	gd.depth_format                        = CRGPU_FORMAT_UNKNOWN;
	gd.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_FRAGMENT;
	gd.push_constant_ranges[0].size        = 4 * sizeof(float);
	gd.push_constant_range_count           = 1;
	gd.debug_name                          = "measure draws";
	crgpu_graphics_pipeline graphics       = NULL;
	if (vertex && fragment)
		CHECK(crgpu_graphics_pipeline_create(device, &gd, &graphics) == CR_SUCCESS);
	static const float corners[6][4] = {{-1, -1, 0.5f, 1}, {1, -1, 0.5f, 1}, {-1, 1, 0.5f, 1}, {-1, 1, 0.5f, 1}, {1, -1, 0.5f, 1}, {1, 1, 0.5f, 1}};
	crgpu_buffer_desc bd;
	memset(&bd, 0, sizeof(bd));
	bd.base.type          = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	bd.size               = sizeof(corners);
	bd.usage              = CRGPU_BUFFER_USAGE_VERTEX;
	bd.memory_kind        = CRGPU_MEMORY_KIND_UPLOAD;
	crgpu_buffer vertices = NULL;
	CHECK(crgpu_buffer_create(device, &bd, &vertices) == CR_SUCCESS);
	crgpu_image_desc id;
	memset(&id, 0, sizeof(id));
	id.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	id.type               = CRGPU_IMAGE_TYPE_2D;
	id.format             = CRGPU_FORMAT_R8G8B8A8_UNORM;
	id.width              = 4;
	id.height             = 4;
	id.depth              = 1;
	id.mip_levels         = 1;
	id.array_layers       = 1;
	id.usage              = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT;
	crgpu_image target    = NULL;
	CHECK(crgpu_image_create(device, &id, &target) == CR_SUCCESS);
	crgpu_image_view_desc vd;
	memset(&vd, 0, sizeof(vd));
	vd.base.type                           = CR_STRUCT_TYPE_GPU_IMAGE_VIEW_DESC;
	vd.parent_image                        = target;
	vd.type                                = CRGPU_IMAGE_VIEW_TYPE_2D;
	vd.subresource_range.aspect_mask       = CRGPU_IMAGE_ASPECT_COLOR;
	vd.subresource_range.mip_level_count   = 1;
	vd.subresource_range.array_layer_count = 1;
	crgpu_image_view view                  = NULL;
	if (target)
		CHECK(crgpu_image_view_create(target, &vd, &view) == CR_SUCCESS);

	// The dispatches: the group counter, its set unbound (never submitted).
	crgpu_shader_module count = make_module(device, format, &crgpu_test_objects_dispatch_count_comp);
	crgpu_descriptor_set_layout_desc ld;
	memset(&ld, 0, sizeof(ld));
	ld.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	ld.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	ld.bindings[0].count           = 1;
	ld.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	ld.binding_count               = 1;
	crgpu_descriptor_set_layout layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &ld, &layout) == CR_SUCCESS);
	crgpu_compute_pipeline_desc cd;
	memset(&cd, 0, sizeof(cd));
	cd.base.type                   = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	cd.compute_module              = count;
	cd.descriptor_set_layouts[0]   = layout;
	cd.descriptor_set_layout_count = 1;
	cd.debug_name                  = "measure dispatches";
	crgpu_compute_pipeline compute = NULL;
	if (count && layout)
		CHECK(crgpu_compute_pipeline_create(device, &cd, &compute) == CR_SUCCESS);

	if (cmd && graphics && vertices && view && compute) {
		crgpu_vertex_buffer_binding binding = {vertices, 0, sizeof(corners)};
		const float color[4]                = {1.0f, 0.0f, 0.0f, 1.0f};
		CRGPU_VIEWPORT viewport             = {0.0f, 0.0f, 4.0f, 4.0f, 0.0f, 1.0f};
		CRGPU_SCISSOR_RECT scissor          = {0.0f, 0.0f, 4.0f, 4.0f};
		uint64_t draws[ROUNDS], dispatches[ROUNDS];
		for (int round = -1; round < ROUNDS; ++round) {
			CHECK(crgpu_command_allocator_reset(commands) == CR_SUCCESS);
			crgpu_command_list_begin(cmd);
			crgpu_rendering_begin_desc pass;
			memset(&pass, 0, sizeof(pass));
			pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
			pass.color_attachments[0].image_view = view;
			pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_DONT_CARE;
			pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
			pass.color_attachment_count          = 1;
			pass.width                           = 4;
			pass.height                          = 4;
			crgpu_command_list_begin_rendering(cmd, &pass);
			crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
			crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
			crgpu_command_list_bind_graphics_pipeline(cmd, graphics);
			crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &binding);
			crgpu_command_list_push_graphics_constants(cmd, graphics, 0, sizeof(color), color);
			uint64_t start = crperf_get_monotonic_time_ns();
			for (uint32_t i = 0; i < DRAWS; ++i)
				crgpu_command_list_draw_instanced(cmd, 6, 1, 0, 0);
			const uint64_t drew = crperf_get_monotonic_time_ns() - start;
			crgpu_command_list_end_rendering(cmd);
			crgpu_command_list_bind_compute_pipeline(cmd, compute);
			start = crperf_get_monotonic_time_ns();
			for (uint32_t i = 0; i < DISPATCHES; ++i)
				crgpu_command_list_dispatch(cmd, 1, 1, 1);
			const uint64_t dispatched = crperf_get_monotonic_time_ns() - start;
			crgpu_command_list_end(cmd);
			if (round >= 0) {
				draws[round]      = drew;
				dispatches[round] = dispatched;
			}
		}
		CHECK(crgpu_command_allocator_reset(commands) == CR_SUCCESS);
		print_rounds("draw_instanced inside one pass", draws, DRAWS);
		print_rounds("dispatch after one bind", dispatches, DISPATCHES);
	} else {
		fprintf(stderr, "crgpu_record_measure: an object wasn't made\n");
		++failures;
	}

	crgpu_compute_pipeline_destroy(compute);
	crgpu_shader_module_destroy(count);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_image_view_destroy(view);
	crgpu_image_destroy(target);
	crgpu_buffer_destroy(vertices);
	crgpu_graphics_pipeline_destroy(graphics);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(commands);
	crgpu_device_destroy(device);
	crgpu_instance_destroy(instance);
	return failures ? 1 : 0;
}
