/*
 * crgpu_concurrent_pipelines_test — Carrottus GPU's pipeline-making calls
 * made on one device from several threads at once (card S100; crgpu.h,
 * "Threads").
 *
 * T1. Eight workers each make and destroy, a fixed number of rounds, a
 * module of each stage, two descriptor set layouts (one with immutable
 * samplers), a sampler, a graphics and a compute pipeline, every second
 * round's pipelines from modules and layouts all the workers share. A ninth
 * thread makes and updates a set of the shared layout, records a dispatch
 * with it, submits it, waits and reads the result back; a tenth renames the
 * device; both until the workers are done. Every result is checked, the
 * device's destroy finds nothing alive (Debug asserts it) and the allocator
 * is balanced.
 *
 * T3. One of the workers also has each kind of create's allocations refused
 * one at a time, the name's copy included, while the others create.
 *
 * T4. A pipeline made, its module destroyed, then bound and dispatched, its
 * output checked.
 *
 * Made to run under ThreadSanitizer: nothing here orders the eight workers
 * with each other or with the other two threads (every counter and flag is
 * a relaxed atomic, no lock is shared with them), so a race of the
 * library's is seen. The ninth's calls on the device and the tenth's rename
 * share a lock, since two such calls may not overlap. No swap chain or
 * surface.
 *
 *   crgpu_concurrent_pipelines_test [--adapter N] [--provoke-message-after-rename]
 *
 * --adapter picks the adapter, by its index in crgpu_adapter_enumerate();
 * 0 by default. --provoke-message-after-rename, its own ctest on D3D12:
 * a device renamed, then a message of the debug layer's provoked, whose
 * line names the device as it was created. Exits 0 when every check passes,
 * 1 when one fails, 77 (skipped) with no adapter.
 */

#include <crgpu.h>

#include "../src/crthread.h"
#include "crgpu_test_shaders.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <pthread.h>
#include <sched.h>
#endif

#define SKIPPED 77

#define WORKERS 8u
#define ROUNDS 48u
#define FENCE_TIMEOUT_NS 60000000000ull

static atomic_uint failures;

#define CHECK(cond)                                                              \
	do {                                                                         \
		if (!(cond)) {                                                           \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			atomic_fetch_add_explicit(&failures, 1u, memory_order_relaxed);      \
		}                                                                        \
	} while (0)

/* ---- Threads ------------------------------------------------------------- */

#if defined(_WIN32)
typedef HANDLE test_thread;
#define THREAD_FUNCTION(name) static DWORD WINAPI name(LPVOID context)
static bool thread_start(test_thread *thread, LPTHREAD_START_ROUTINE function, void *context) {
	*thread = CreateThread(NULL, 0, function, context, 0, NULL);
	return *thread != NULL;
}
static void thread_join(test_thread thread) {
	WaitForSingleObject(thread, INFINITE);
	CloseHandle(thread);
}
static void thread_yield(void) { SwitchToThread(); }
static uintptr_t thread_id(void) { return (uintptr_t)GetCurrentThreadId(); }
#else
typedef pthread_t test_thread;
#define THREAD_FUNCTION(name) static void *name(void *context)
static bool thread_start(test_thread *thread, void *(*function)(void *), void *context) {
	return pthread_create(thread, NULL, function, context) == 0;
}
static void thread_join(test_thread thread) { pthread_join(thread, NULL); }
static void thread_yield(void) { sched_yield(); }
static uintptr_t thread_id(void) { return (uintptr_t)pthread_self(); }
#endif

/* ---- The allocator --------------------------------------------------------
 *
 * crtest_allocator.h's checks, callable from any thread: that one's counters
 * are plain, and a lock round them would order the threads and hide the
 * races looked for, so these are relaxed atomics. Each block is given back
 * to the system when it is freed, so that a sanitizer sees a use after it. */

#define BLOCK_LIVE 0x4B434F4Cu
#define BLOCK_FREED 0x45455246u

typedef struct shared_allocator {
	CR_ALLOCATOR system;
	atomic_size_t live_blocks;
	atomic_size_t live_bytes;
	atomic_size_t given;
	/* A free of a block not live, or with another size or alignment. */
	atomic_size_t wrong_frees;
	atomic_size_t wrong_allocations;
	/* The one thread (thread_id()) whose requests may be refused; 0 for
	 * none. The two counts below are that thread's alone. */
	atomic_uintptr_t refusing;
	/* Its requests since refusals were last armed, and the one refused,
	 * from 1; 0 refuses none. */
	size_t asked;
	size_t refuse_at;
} shared_allocator;

typedef struct block_header {
	size_t size;
	size_t alignment;
	size_t offset;
	uint32_t magic;
} block_header;

static size_t block_alignment(size_t alignment) {
	return alignment < _Alignof(block_header) ? _Alignof(block_header) : alignment;
}

static void *shared_allocate(void *user_data, size_t size, size_t alignment) {
	shared_allocator *a = (shared_allocator *)user_data;
	if (size == 0 || alignment == 0 || (alignment & (alignment - 1))) {
		atomic_fetch_add_explicit(&a->wrong_allocations, 1, memory_order_relaxed);
		return NULL;
	}
	if (atomic_load_explicit(&a->refusing, memory_order_relaxed) == thread_id() && ++a->asked == a->refuse_at)
		return NULL;
	const size_t in_block = block_alignment(alignment);
	size_t offset         = in_block;
	while (offset < sizeof(block_header))
		offset += in_block;
	if (size > SIZE_MAX - offset)
		return NULL;
	uint8_t *block = (uint8_t *)a->system.allocate(a->system.user_data, offset + size, in_block);
	if (!block)
		return NULL;
	uint8_t *memory           = block + offset;
	const block_header header = {size, alignment, offset, BLOCK_LIVE};
	memcpy(memory - sizeof(header), &header, sizeof(header));
	/* What a caller reads before writing is undefined: make it visible. */
	memset(memory, 0xCD, size);
	atomic_fetch_add_explicit(&a->live_blocks, 1, memory_order_relaxed);
	atomic_fetch_add_explicit(&a->live_bytes, size, memory_order_relaxed);
	atomic_fetch_add_explicit(&a->given, 1, memory_order_relaxed);
	return memory;
}

static void shared_free(void *user_data, void *memory, size_t size, size_t alignment) {
	shared_allocator *a = (shared_allocator *)user_data;
	block_header header;
	memset(&header, 0, sizeof(header));
	if (memory)
		memcpy(&header, (uint8_t *)memory - sizeof(header), sizeof(header));
	if (header.magic != BLOCK_LIVE) {
		/* Never given, or freed already: left alone. */
		atomic_fetch_add_explicit(&a->wrong_frees, 1, memory_order_relaxed);
		return;
	}
	if (header.size != size || header.alignment != alignment)
		atomic_fetch_add_explicit(&a->wrong_frees, 1, memory_order_relaxed);
	header.magic = BLOCK_FREED;
	memcpy((uint8_t *)memory - sizeof(header), &header, sizeof(header));
	atomic_fetch_sub_explicit(&a->live_blocks, 1, memory_order_relaxed);
	atomic_fetch_sub_explicit(&a->live_bytes, header.size, memory_order_relaxed);
	a->system.free(a->system.user_data, (uint8_t *)memory - header.offset, header.offset + header.size, block_alignment(header.alignment));
}

static void shared_allocator_init(shared_allocator *a) {
	memset(a, 0, sizeof(*a));
	a->system = cr_allocator_system();
	atomic_init(&a->live_blocks, 0);
	atomic_init(&a->live_bytes, 0);
	atomic_init(&a->given, 0);
	atomic_init(&a->wrong_frees, 0);
	atomic_init(&a->wrong_allocations, 0);
	atomic_init(&a->refusing, 0);
}

static void shared_allocator_check(shared_allocator *a) {
	const size_t blocks = atomic_load(&a->live_blocks), bytes = atomic_load(&a->live_bytes);
	const size_t frees = atomic_load(&a->wrong_frees), allocations = atomic_load(&a->wrong_allocations);
	printf("crgpu_concurrent_pipelines_test: %zu blocks given, %zu (%zu bytes) left, %zu wrong frees, %zu wrong allocations\n",
	       atomic_load(&a->given), blocks, bytes, frees, allocations);
	CHECK(blocks == 0 && bytes == 0);
	CHECK(frees == 0);
	CHECK(allocations == 0);
}

/* ---- What is made --------------------------------------------------------- */

/* The kinds, in an order that makes each one's inputs first. */
enum {
	MAKE_VERTEX_MODULE,
	MAKE_FRAGMENT_MODULE,
	MAKE_COMPUTE_MODULE,
	MAKE_DRAW_LAYOUT,
	MAKE_COMPUTE_LAYOUT,
	MAKE_SAMPLER,
	MAKE_GRAPHICS_PIPELINE,
	MAKE_COMPUTE_PIPELINE,
	MAKE_COUNT
};

/* One of each, by kind. */
typedef struct objects {
	void *made[MAKE_COUNT];
} objects;

/* The format the test's adapter takes, set in main() before any thread. */
static CRGPU_SHADER_FORMAT shader_format = CRGPU_SHADER_FORMAT_NONE;

static crgpu_sampler_desc sampler_desc(CRGPU_FILTER filter, CRGPU_ADDRESS_MODE mode, CRGPU_BORDER_COLOR colour) {
	crgpu_sampler_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type      = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	desc.mag_filter     = filter;
	desc.min_filter     = filter;
	desc.mipmap_filter  = CRGPU_FILTER_NEAREST;
	desc.address_mode_u = mode;
	desc.address_mode_v = mode;
	desc.address_mode_w = mode;
	desc.max_anisotropy = 1.0f;
	desc.border_color   = colour;
	return desc;
}

static crgpu_descriptor_binding_desc binding_desc(uint32_t binding, CRGPU_DESCRIPTOR_TYPE type, uint32_t count, CRGPU_SHADER_STAGE stages) {
	crgpu_descriptor_binding_desc b;
	memset(&b, 0, sizeof(b));
	b.binding         = binding;
	b.descriptor_type = type;
	b.count           = count;
	b.stage_flags     = stages;
	return b;
}

static CR_RESULT make_module(crgpu_device device, const crgpu_test_shader *shader, const char *name, void **out) {
	const crgpu_shader_module_desc desc = crgpu_test_module_desc(shader, shader_format, name);
	crgpu_shader_module module          = (crgpu_shader_module)*out;
	const CR_RESULT sr                  = crgpu_shader_module_create(device, &desc, &module);
	*out                                = module;
	return sr;
}

/* objects_draw_frag's set: a uniform buffer, a texture, a sampler. */
static CR_RESULT make_draw_layout(crgpu_device device, void **out) {
	crgpu_descriptor_set_layout_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	desc.bindings[0]                   = binding_desc(0, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, CRGPU_SHADER_STAGE_FRAGMENT);
	desc.bindings[1]                   = binding_desc(1, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, CRGPU_SHADER_STAGE_FRAGMENT);
	desc.bindings[2]                   = binding_desc(2, CRGPU_DESCRIPTOR_TYPE_SAMPLER, 1, CRGPU_SHADER_STAGE_FRAGMENT);
	desc.binding_count                 = 3;
	desc.debug_name                    = "concurrent draw layout";
	crgpu_descriptor_set_layout layout = (crgpu_descriptor_set_layout)*out;
	const CR_RESULT sr                 = crgpu_descriptor_set_layout_create(device, &desc, &layout);
	*out                               = layout;
	return sr;
}

/* objects_immutable_comp's set: a texture, the output buffer, two immutable
 * samplers (point, then linear) and a combined one (point, opaque white
 * outside). */
static CR_RESULT make_compute_layout(crgpu_device device, void **out) {
	const crgpu_sampler_desc samplers[2] = {
	    sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE, 0),
	    sampler_desc(CRGPU_FILTER_LINEAR, CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE, 0),
	};
	const crgpu_sampler_desc combined = sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER, CRGPU_BORDER_COLOR_OPAQUE_WHITE);
	const crgpu_immutable_sampler_binding entries[2] = {{2, samplers}, {4, &combined}};
	crgpu_descriptor_set_layout_immutable_samplers_desc immutable;
	memset(&immutable, 0, sizeof(immutable));
	immutable.base.type   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_IMMUTABLE_SAMPLERS_DESC;
	immutable.entry_count = 2;
	immutable.entries     = entries;
	crgpu_descriptor_set_layout_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	desc.base.next                     = &immutable.base;
	desc.bindings[0]                   = binding_desc(0, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, CRGPU_SHADER_STAGE_COMPUTE);
	desc.bindings[1]                   = binding_desc(1, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, CRGPU_SHADER_STAGE_COMPUTE);
	desc.bindings[2]                   = binding_desc(2, CRGPU_DESCRIPTOR_TYPE_SAMPLER, 2, CRGPU_SHADER_STAGE_COMPUTE);
	desc.bindings[3]                   = binding_desc(4, CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, CRGPU_SHADER_STAGE_COMPUTE);
	desc.binding_count                 = 4;
	desc.debug_name                    = "concurrent compute layout";
	crgpu_descriptor_set_layout layout = (crgpu_descriptor_set_layout)*out;
	const CR_RESULT sr                 = crgpu_descriptor_set_layout_create(device, &desc, &layout);
	*out                               = layout;
	return sr;
}

static CR_RESULT make_sampler(crgpu_device device, void **out) {
	crgpu_sampler_desc desc = sampler_desc(CRGPU_FILTER_LINEAR, CRGPU_ADDRESS_MODE_REPEAT, 0);
	desc.debug_name         = "concurrent sampler";
	crgpu_sampler sampler   = (crgpu_sampler)*out;
	const CR_RESULT sr      = crgpu_sampler_create(device, &desc, &sampler);
	*out                    = sampler;
	return sr;
}

/* objects_draw_vert and _frag, as crgpu_objects_test draws with them. */
static CR_RESULT make_graphics_pipeline(crgpu_device device, const objects *from, void **out) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                           = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name                          = "concurrent graphics pipeline";
	desc.vertex_module                       = (crgpu_shader_module)from->made[MAKE_VERTEX_MODULE];
	desc.fragment_module                     = (crgpu_shader_module)from->made[MAKE_FRAGMENT_MODULE];
	desc.vertex_attributes[0].location       = 0;
	desc.vertex_attributes[0].binding        = 0;
	desc.vertex_attributes[0].format         = CRGPU_FORMAT_R32G32_FLOAT;
	desc.vertex_attributes[1].location       = 1;
	desc.vertex_attributes[1].binding        = 1;
	desc.vertex_attributes[1].format         = CRGPU_FORMAT_R32G32_FLOAT;
	desc.vertex_attribute_count              = 2;
	desc.vertex_bindings[0].binding          = 0;
	desc.vertex_bindings[0].stride           = 2 * sizeof(float);
	desc.vertex_bindings[1].binding          = 1;
	desc.vertex_bindings[1].stride           = 2 * sizeof(float);
	desc.vertex_bindings[1].per_instance     = true;
	desc.vertex_binding_count                = 2;
	desc.primitive_topology                  = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                           = CRGPU_CULL_MODE_NONE;
	desc.color_attachment_formats[0]         = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count              = 1;
	desc.descriptor_set_layouts[0]           = from->made[MAKE_DRAW_LAYOUT];
	desc.descriptor_set_layout_count         = 1;
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = 8 * sizeof(float);
	desc.push_constant_range_count           = 1;
	crgpu_graphics_pipeline pipeline         = (crgpu_graphics_pipeline)*out;
	const CR_RESULT sr                       = crgpu_graphics_pipeline_create(device, &desc, &pipeline);
	*out                                     = pipeline;
	return sr;
}

static CR_RESULT make_compute_pipeline(crgpu_device device, const objects *from, void **out) {
	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.debug_name                  = "concurrent compute pipeline";
	desc.compute_module              = (crgpu_shader_module)from->made[MAKE_COMPUTE_MODULE];
	desc.descriptor_set_layouts[0]   = from->made[MAKE_COMPUTE_LAYOUT];
	desc.descriptor_set_layout_count = 1;
	crgpu_compute_pipeline pipeline  = (crgpu_compute_pipeline)*out;
	const CR_RESULT sr               = crgpu_compute_pipeline_create(device, &desc, &pipeline);
	*out                             = pipeline;
	return sr;
}

/* Makes one [kind] into [*out], a pipeline from [from]'s modules and
 * layouts. [*out] is what the create left there, on failure too. */
static CR_RESULT make_one(crgpu_device device, int kind, const objects *from, void **out) {
	switch (kind) {
	case MAKE_VERTEX_MODULE:
		return make_module(device, &crgpu_test_objects_draw_vert, "concurrent vertex", out);
	case MAKE_FRAGMENT_MODULE:
		return make_module(device, &crgpu_test_objects_draw_frag, "concurrent fragment", out);
	case MAKE_COMPUTE_MODULE:
		return make_module(device, &crgpu_test_objects_immutable_comp, "concurrent compute", out);
	case MAKE_DRAW_LAYOUT:
		return make_draw_layout(device, out);
	case MAKE_COMPUTE_LAYOUT:
		return make_compute_layout(device, out);
	case MAKE_SAMPLER:
		return make_sampler(device, out);
	case MAKE_GRAPHICS_PIPELINE:
		return make_graphics_pipeline(device, from, out);
	default:
		return make_compute_pipeline(device, from, out);
	}
}

static void destroy_one(int kind, void *object) {
	switch (kind) {
	case MAKE_VERTEX_MODULE:
	case MAKE_FRAGMENT_MODULE:
	case MAKE_COMPUTE_MODULE:
		crgpu_shader_module_destroy((crgpu_shader_module)object);
		break;
	case MAKE_DRAW_LAYOUT:
	case MAKE_COMPUTE_LAYOUT:
		crgpu_descriptor_set_layout_destroy((crgpu_descriptor_set_layout)object);
		break;
	case MAKE_SAMPLER:
		crgpu_sampler_destroy((crgpu_sampler)object);
		break;
	case MAKE_GRAPHICS_PIPELINE:
		crgpu_graphics_pipeline_destroy((crgpu_graphics_pipeline)object);
		break;
	default:
		crgpu_compute_pipeline_destroy((crgpu_compute_pipeline)object);
		break;
	}
}

/* The modules go first, before the pipelines made from them, then the
 * pipelines, then the layouts they name (crgpu.h's two rules). */
static void destroy_all(objects *o) {
	static const int order[MAKE_COUNT] = {
	    MAKE_VERTEX_MODULE,    MAKE_FRAGMENT_MODULE, MAKE_COMPUTE_MODULE, MAKE_GRAPHICS_PIPELINE,
	    MAKE_COMPUTE_PIPELINE, MAKE_SAMPLER,         MAKE_DRAW_LAYOUT,    MAKE_COMPUTE_LAYOUT,
	};
	for (int i = 0; i < MAKE_COUNT; ++i) {
		destroy_one(order[i], o->made[order[i]]);
		o->made[order[i]] = NULL;
	}
}

/* ---- The dispatch ---------------------------------------------------------- */

#define OUT_BYTES 48u
#define TEXEL_LEFT 0.2f
#define TEXEL_RIGHT 0.6f

typedef struct dispatcher {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	crgpu_descriptor_pool pool;
	crgpu_fence fence;
	uint64_t fence_value;
	crgpu_image texture;
	crgpu_image_view view;
	/* [zeros] is what [out] is filled with before each dispatch. */
	crgpu_buffer out, zeros, readback;
	bool ready;
} dispatcher;

static crgpu_buffer make_buffer(crgpu_device device, CRGPU_MEMORY_KIND kind, CRGPU_BUFFER_USAGE usage, uint64_t size, const void *contents) {
	crgpu_buffer_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type      = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	desc.usage          = usage;
	desc.memory_kind    = kind;
	desc.size           = size;
	crgpu_buffer buffer = NULL;
	CHECK(crgpu_buffer_create(device, &desc, &buffer) == CR_SUCCESS);
	void *mapped = NULL;
	if (buffer && contents) {
		CHECK(crgpu_buffer_map(buffer, 0, size, &mapped) == CR_SUCCESS);
		if (mapped) {
			memcpy(mapped, contents, (size_t)size);
			CHECK(crgpu_buffer_flush(buffer, 0, size) == CR_SUCCESS);
			crgpu_buffer_unmap(buffer);
		}
	}
	return buffer;
}

static crgpu_image make_image(crgpu_device device, CRGPU_IMAGE_USAGE usage, const char *name) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage        = usage;
	desc.type         = CRGPU_IMAGE_TYPE_2D;
	desc.format       = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.width        = 2;
	desc.height       = 2;
	desc.depth        = 1;
	desc.array_layers = 1;
	desc.mip_levels   = 1;
	desc.debug_name   = name;
	crgpu_image image = NULL;
	CHECK(crgpu_image_create(device, &desc, &image) == CR_SUCCESS);
	return image;
}

static crgpu_image_view make_view(crgpu_image image) {
	crgpu_image_view_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                           = CR_STRUCT_TYPE_GPU_IMAGE_VIEW_DESC;
	desc.parent_image                        = image;
	desc.type                                = CRGPU_IMAGE_VIEW_TYPE_2D;
	desc.subresource_range.aspect_mask       = CRGPU_IMAGE_ASPECT_COLOR;
	desc.subresource_range.mip_level_count   = 1;
	desc.subresource_range.array_layer_count = 1;
	crgpu_image_view view                    = NULL;
	if (image)
		CHECK(crgpu_image_view_create(image, &desc, &view) == CR_SUCCESS);
	return view;
}

static void buffer_barrier(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier barrier;
	memset(&barrier, 0, sizeof(barrier));
	barrier.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	barrier.buffer       = buffer;
	barrier.state_before = before;
	barrier.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &barrier, 1, NULL, 0);
}

/* Submits the closed list and waits for it; whether it ran. */
static bool dispatcher_submit(dispatcher *d) {
	crgpu_submit_desc submit;
	memset(&submit, 0, sizeof(submit));
	submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	submit.cmd_lists          = &d->cmd;
	submit.cmd_list_count     = 1;
	submit.signal_fence       = d->fence;
	submit.signal_fence_value = ++d->fence_value;
	const CR_RESULT submitted = crgpu_command_queue_submit(d->queue, &submit);
	CHECK(submitted == CR_SUCCESS);
	if (submitted != CR_SUCCESS)
		return false;
	const CR_RESULT waited = crgpu_fence_wait(d->device, &d->fence, &d->fence_value, 1, true, FENCE_TIMEOUT_NS);
	CHECK(waited == CR_SUCCESS);
	return waited == CR_SUCCESS;
}

/* The queue, an allocator and its list, and the fence of a submit. */
static void dispatcher_open(dispatcher *d, crgpu_device device) {
	memset(d, 0, sizeof(*d));
	d->device = device;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &d->queue) == CR_SUCCESS);
	crgpu_command_allocator_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(device, &desc, &d->allocator) == CR_SUCCESS);
	if (d->allocator)
		CHECK(crgpu_command_list_create(d->allocator, &d->cmd) == CR_SUCCESS);
	CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 0, &d->fence) == CR_SUCCESS);
}

/* The 2 x 2 texture (its left column TEXEL_LEFT, its right TEXEL_RIGHT, in
 * every channel), the buffers and the pool of one set. */
static void dispatcher_fill(dispatcher *d) {
	static const uint8_t zeros[OUT_BYTES] = {0};
	d->texture  = make_image(d->device, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST, "concurrent texture");
	d->view     = make_view(d->texture);
	d->out      = make_buffer(d->device, CRGPU_MEMORY_KIND_DEVICE,
	                          CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST, OUT_BYTES, NULL);
	d->zeros    = make_buffer(d->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, OUT_BYTES, zeros);
	d->readback = make_buffer(d->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, OUT_BYTES, NULL);
	crgpu_descriptor_pool_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	desc.max_sets                      = 1;
	desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	desc.pool_sizes[0].count           = 1;
	desc.pool_sizes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	desc.pool_sizes[1].count           = 1;
	desc.pool_sizes[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
	desc.pool_sizes[2].count           = 2;
	desc.pool_sizes[3].descriptor_type = CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	desc.pool_sizes[3].count           = 1;
	desc.pool_size_count               = 4;
	CHECK(crgpu_descriptor_pool_create(d->device, &desc, &d->pool) == CR_SUCCESS);
	if (!d->cmd || !d->fence || !d->view || !d->out || !d->zeros || !d->readback || !d->pool)
		return;

	uint64_t row_pitch = 0, total = 0;
	crgpu_image_get_buffer_copy_size(d->texture, 0, &row_pitch, &total);
	uint8_t texels[1024];
	CHECK(row_pitch != 0 && total <= sizeof(texels));
	if (!row_pitch || total > sizeof(texels))
		return;
	memset(texels, 0, sizeof(texels));
	for (uint32_t y = 0; y < 2; ++y)
		for (uint32_t x = 0; x < 2; ++x)
			memset(texels + y * row_pitch + x * 4, x == 0 ? 51 : 153, 4);
	crgpu_buffer upload = make_buffer(d->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, total, texels);
	if (!upload)
		return;
	crgpu_command_list_begin(d->cmd);
	crgpu_command_list_image_barrier(d->cmd, d->texture, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = 2;
	copy.height            = 2;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_buffer_to_image(d->cmd, upload, d->texture, &copy) == CR_SUCCESS);
	crgpu_command_list_image_barrier(d->cmd, d->texture, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
	crgpu_command_list_end(d->cmd);
	d->ready = dispatcher_submit(d);
	crgpu_buffer_destroy(upload);
}

static void dispatcher_close(dispatcher *d) {
	crgpu_descriptor_pool_destroy(d->pool);
	crgpu_buffer_destroy(d->readback);
	crgpu_buffer_destroy(d->zeros);
	crgpu_buffer_destroy(d->out);
	crgpu_image_view_destroy(d->view);
	crgpu_image_destroy(d->texture);
	crgpu_fence_destroy(d->fence);
	crgpu_command_list_destroy(d->cmd);
	crgpu_command_allocator_destroy(d->allocator);
}

/* A set of [layout] made and written, [pipeline] dispatched with it, and
 * what the shader stored read back: the texture at u = 0.45 through the
 * point then the linear sampler, and outside it through the combined one.
 * [lock], where it isn't NULL, is held over the calls on the device that
 * another caller's may not overlap. */
static bool dispatch(dispatcher *d, crgpu_compute_pipeline pipeline, crgpu_descriptor_set_layout layout, cr_mutex *lock) {
	crgpu_descriptor_pool_reset(d->pool);
	crgpu_descriptor_set_desc set_desc;
	memset(&set_desc, 0, sizeof(set_desc));
	set_desc.base.type       = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
	set_desc.pool            = d->pool;
	set_desc.set_layouts[0]  = layout;
	set_desc.set_count       = 1;
	crgpu_descriptor_set set = NULL;
	if (lock)
		cr_mutex_lock(lock);
	const CR_RESULT made = crgpu_descriptor_set_create(d->device, &set_desc, &set);
	if (made == CR_SUCCESS) {
		const crgpu_descriptor_image_info image   = {d->view, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY};
		const crgpu_descriptor_buffer_info buffer = {d->out, 0, OUT_BYTES};
		crgpu_write_descriptor_set writes[3];
		memset(writes, 0, sizeof(writes));
		for (uint32_t i = 0; i < 3; ++i) {
			writes[i].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			writes[i].dst_set          = set;
			writes[i].descriptor_count = 1;
		}
		writes[0].dst_binding     = 0;
		writes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
		writes[0].image_info      = &image;
		writes[1].dst_binding     = 1;
		writes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		writes[1].buffer_info     = &buffer;
		writes[2].dst_binding     = 4;
		writes[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[2].image_info      = &image;
		crgpu_device_update_descriptor_sets(d->device, writes, 3);
	}
	if (lock)
		cr_mutex_unlock(lock);
	CHECK(made == CR_SUCCESS);
	if (made != CR_SUCCESS)
		return false;

	CHECK(crgpu_command_allocator_reset(d->allocator) == CR_SUCCESS);
	crgpu_command_list_begin(d->cmd);
	buffer_barrier(d->cmd, d->out, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	crgpu_command_list_copy_buffer(d->cmd, d->zeros, d->out, 0, 0, OUT_BYTES);
	buffer_barrier(d->cmd, d->out, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_bind_compute_pipeline(d->cmd, pipeline);
	crgpu_command_list_bind_compute_descriptor_sets(d->cmd, pipeline, 0, &set, 1);
	CHECK(crgpu_command_list_dispatch(d->cmd, 1, 1, 1) == CR_SUCCESS);
	buffer_barrier(d->cmd, d->out, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_copy_buffer(d->cmd, d->out, d->readback, 0, 0, OUT_BYTES);
	crgpu_command_list_end(d->cmd);
	if (!dispatcher_submit(d))
		return false;

	const float want[3] = {TEXEL_LEFT, TEXEL_LEFT + (TEXEL_RIGHT - TEXEL_LEFT) * 0.4f, 1.0f};
	float got[OUT_BYTES / sizeof(float)];
	memset(got, 0xff, sizeof(got));
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(d->readback, 0, OUT_BYTES, &mapped) == CR_SUCCESS);
	if (mapped) {
		CHECK(crgpu_buffer_invalidate(d->readback, 0, OUT_BYTES) == CR_SUCCESS);
		memcpy(got, mapped, sizeof(got));
		crgpu_buffer_unmap(d->readback);
	}
	bool right = true;
	for (uint32_t i = 0; i < OUT_BYTES / sizeof(float); ++i)
		if (!(fabsf(got[i] - want[i / 4]) <= 0.02f))
			right = false;
	CHECK(right);
	return right;
}

/* ---- The threads ------------------------------------------------------------ */

typedef struct crew {
	crgpu_device device;
	shared_allocator *memory;
	/* Made before any thread starts, destroyed after the last ends, and
	 * only read between. */
	objects shared;
	dispatcher *dispatcher;
	/* The ninth's calls on the device and the tenth's: never the workers'. */
	cr_mutex device_lock;
	atomic_bool go;
	atomic_bool stop;
	atomic_uint rounds;
	atomic_uint refusals;
	atomic_uint dispatches;
	atomic_uint renames;
} crew;

typedef struct worker {
	crew *crew;
	uint32_t index;
} worker;

static void wait_for_go(crew *c) {
	while (!atomic_load_explicit(&c->go, memory_order_relaxed))
		thread_yield();
}

/* T3: one [kind] made with its first allocation refused, then its second,
 * until a create asks for no more than it is given. */
static void refuse_each(crew *c, int kind, const objects *from) {
	static char untouched;
	shared_allocator *a = c->memory;
	unsigned refused    = 0;
	for (size_t k = 1; k <= 64; ++k) {
		void *object       = &untouched;
		a->asked           = 0;
		a->refuse_at       = k;
		const CR_RESULT sr = make_one(c->device, kind, from, &object);
		a->refuse_at       = 0;
		if (a->asked < k) {
			CHECK(sr == CR_SUCCESS);
			if (sr == CR_SUCCESS)
				destroy_one(kind, object);
			break;
		}
		CHECK(sr == CR_RESULT_OUT_OF_MEMORY);
		CHECK(object == &untouched);
		if (sr == CR_SUCCESS)
			destroy_one(kind, object);
		++refused;
	}
	/* The object's block and its name's copy, at least. */
	CHECK(refused >= 2 && refused < 64);
	atomic_fetch_add_explicit(&c->refusals, refused, memory_order_relaxed);
}

THREAD_FUNCTION(worker_run) {
	const worker *w = (const worker *)context;
	crew *c         = w->crew;
	if (w->index == 0)
		atomic_store_explicit(&c->memory->refusing, thread_id(), memory_order_relaxed);
	wait_for_go(c);
	for (uint32_t round = 0; round < ROUNDS; ++round) {
		objects own;
		memset(&own, 0, sizeof(own));
		bool made = true;
		/* Every second round's pipelines are made from what all the workers
		 * share, half of the workers in one round and half in the next. */
		const objects *from = ((round + w->index) & 1) ? &c->shared : &own;
		for (int kind = 0; kind < MAKE_COUNT && made; ++kind) {
			const CR_RESULT sr = make_one(c->device, kind, from, &own.made[kind]);
			CHECK(sr == CR_SUCCESS && own.made[kind] != NULL);
			made = sr == CR_SUCCESS;
		}
		if (made && w->index == 0)
			for (int kind = 0; kind < MAKE_COUNT; ++kind)
				refuse_each(c, kind, from);
		destroy_all(&own);
		atomic_fetch_add_explicit(&c->rounds, 1u, memory_order_relaxed);
	}
	return 0;
}

THREAD_FUNCTION(dispatcher_run) {
	crew *c = (crew *)context;
	wait_for_go(c);
	bool ran;
	do {
		ran = dispatch(c->dispatcher, (crgpu_compute_pipeline)c->shared.made[MAKE_COMPUTE_PIPELINE],
		               (crgpu_descriptor_set_layout)c->shared.made[MAKE_COMPUTE_LAYOUT], &c->device_lock);
		if (ran)
			atomic_fetch_add_explicit(&c->dispatches, 1u, memory_order_relaxed);
	} while (ran && !atomic_load_explicit(&c->stop, memory_order_relaxed));
	return 0;
}

THREAD_FUNCTION(renamer_run) {
	static const char *const names[2] = {"renamed", "renamed again, to a longer name than the first"};
	crew *c                           = (crew *)context;
	wait_for_go(c);
	unsigned renames = 0;
	do {
		cr_mutex_lock(&c->device_lock);
		const CR_RESULT sr = cr_debug_name_set(c->device, names[renames & 1]);
		cr_mutex_unlock(&c->device_lock);
		CHECK(sr == CR_SUCCESS);
		++renames;
		thread_yield();
	} while (!atomic_load_explicit(&c->stop, memory_order_relaxed));
	atomic_store_explicit(&c->renames, renames, memory_order_relaxed);
	return 0;
}

/* T1, with T3 in its first worker. */
static void test_concurrent(crew *c) {
	worker workers[WORKERS];
	test_thread threads[WORKERS], ninth, tenth;
	uint32_t started = 0;
	for (; started < WORKERS; ++started) {
		workers[started].crew  = c;
		workers[started].index = started;
		if (!thread_start(&threads[started], worker_run, &workers[started]))
			break;
	}
	const bool dispatching = thread_start(&ninth, dispatcher_run, c);
	const bool renaming    = thread_start(&tenth, renamer_run, c);
	CHECK(started == WORKERS && dispatching && renaming);
	atomic_store_explicit(&c->go, true, memory_order_relaxed);
	for (uint32_t i = 0; i < started; ++i)
		thread_join(threads[i]);
	atomic_store_explicit(&c->stop, true, memory_order_relaxed);
	if (dispatching)
		thread_join(ninth);
	if (renaming)
		thread_join(tenth);
	atomic_store_explicit(&c->memory->refusing, 0, memory_order_relaxed);
	const unsigned rounds = atomic_load(&c->rounds), refusals = atomic_load(&c->refusals);
	const unsigned dispatches = atomic_load(&c->dispatches), renames = atomic_load(&c->renames);
	printf("crgpu_concurrent_pipelines_test: %u rounds of %d objects on %u threads, %u allocations refused, beside %u dispatches and %u renames\n",
	       rounds, MAKE_COUNT, WORKERS, refusals, dispatches, renames);
	CHECK(rounds == WORKERS * ROUNDS);
	CHECK(refusals >= ROUNDS * MAKE_COUNT * 2);
	CHECK(dispatches > 0 && renames > 0);
}

/* T4: a pipeline keeps nothing of its module (crgpu_shader_module_destroy()). */
static void test_module_destroyed(crew *c) {
	objects own;
	memset(&own, 0, sizeof(own));
	CHECK(make_one(c->device, MAKE_COMPUTE_MODULE, NULL, &own.made[MAKE_COMPUTE_MODULE]) == CR_SUCCESS);
	CHECK(make_one(c->device, MAKE_COMPUTE_LAYOUT, NULL, &own.made[MAKE_COMPUTE_LAYOUT]) == CR_SUCCESS);
	if (own.made[MAKE_COMPUTE_MODULE] && own.made[MAKE_COMPUTE_LAYOUT])
		CHECK(make_one(c->device, MAKE_COMPUTE_PIPELINE, &own, &own.made[MAKE_COMPUTE_PIPELINE]) == CR_SUCCESS);
	destroy_one(MAKE_COMPUTE_MODULE, own.made[MAKE_COMPUTE_MODULE]);
	own.made[MAKE_COMPUTE_MODULE] = NULL;
	bool right                    = false;
	if (own.made[MAKE_COMPUTE_PIPELINE])
		right = dispatch(c->dispatcher, (crgpu_compute_pipeline)own.made[MAKE_COMPUTE_PIPELINE],
		                 (crgpu_descriptor_set_layout)own.made[MAKE_COMPUTE_LAYOUT], NULL);
	/* The set goes before its layout. */
	crgpu_descriptor_pool_reset(c->dispatcher->pool);
	destroy_all(&own);
	printf("crgpu_concurrent_pipelines_test: a pipeline dispatched after its module's destroy, %s\n", right ? "right" : "wrong");
}

static crgpu_device make_device(crgpu_adapter adapter, const char *name) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 16;
	desc.max_samplers       = 8;
	desc.debug_name         = name;
	crgpu_device device     = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	return device;
}

static void test_adapter(crgpu_adapter adapter, shared_allocator *memory) {
	static crew c;
	dispatcher d;
	c.device = make_device(adapter, "crgpu_concurrent_pipelines_test");
	if (!c.device)
		return;
	c.memory     = memory;
	c.dispatcher = &d;
	atomic_init(&c.go, false);
	atomic_init(&c.stop, false);
	atomic_init(&c.rounds, 0u);
	atomic_init(&c.refusals, 0u);
	atomic_init(&c.dispatches, 0u);
	atomic_init(&c.renames, 0u);
	const bool locked = cr_mutex_init(&c.device_lock);
	CHECK(locked);
	dispatcher_open(&d, c.device);
	dispatcher_fill(&d);
	bool made = true;
	for (int kind = 0; kind < MAKE_COUNT && made; ++kind) {
		made = make_one(c.device, kind, &c.shared, &c.shared.made[kind]) == CR_SUCCESS;
		CHECK(made);
	}
	CHECK(d.ready);
	if (locked && made && d.ready) {
		test_concurrent(&c);
		test_module_destroyed(&c);
	}
	crgpu_descriptor_pool_reset(d.pool);
	destroy_all(&c.shared);
	dispatcher_close(&d);
	if (locked)
		cr_mutex_destroy(&c.device_lock);
	crgpu_device_destroy(c.device);
}

/* T6, D3D12's half: a device made with one name and given another, then a
 * colour attachment that names no clear value cleared, which D3D12's debug
 * layer is expected to warn of ([820]; Not verified yet, card S117). Its line
 * ends with the name the device was created with. On another backend it only
 * clears. */
static void provoke_message_after_rename(crgpu_adapter adapter) {
	crgpu_device device = make_device(adapter, "made as A");
	if (!device)
		return;
	CHECK(cr_debug_name_set(device, "renamed B") == CR_SUCCESS);
	dispatcher d;
	dispatcher_open(&d, device);
	d.texture = make_image(device, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, "no clear value");
	d.view    = make_view(d.texture);
	if (d.cmd && d.fence && d.view) {
		crgpu_command_list_begin(d.cmd);
		crgpu_command_list_image_barrier(d.cmd, d.texture, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view = d.view;
		pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
		pass.color_attachments[0].clear_color[0] = 1.0f;
		pass.color_attachment_count          = 1;
		pass.width                           = 2;
		pass.height                          = 2;
		crgpu_command_list_begin_rendering(d.cmd, &pass);
		crgpu_command_list_end_rendering(d.cmd);
		crgpu_command_list_end(d.cmd);
		CHECK(dispatcher_submit(&d));
	}
	dispatcher_close(&d);
	crgpu_device_destroy(device);
}

int main(int argc, char **argv) {
	uint32_t adapter_index = 0;
	bool provoke           = false;
	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--adapter") == 0 && i + 1 < argc) {
			adapter_index = (uint32_t)strtoul(argv[++i], NULL, 10);
		} else if (strcmp(argv[i], "--provoke-message-after-rename") == 0) {
			provoke = true;
		} else {
			fprintf(stderr, "usage: crgpu_concurrent_pipelines_test [--adapter N] [--provoke-message-after-rename]\n");
			return 2;
		}
	}
	atomic_init(&failures, 0u);

	static shared_allocator memory;
	shared_allocator_init(&memory);
	CR_ALLOCATOR allocator;
	allocator.user_data = &memory;
	allocator.allocate  = shared_allocate;
	allocator.free      = shared_free;
	crgpu_instance_desc instance_desc;
	memset(&instance_desc, 0, sizeof(instance_desc));
	instance_desc.base.type        = CR_STRUCT_TYPE_GPU_INSTANCE_DESC;
	instance_desc.allocator        = &allocator;
	instance_desc.application_name = "crgpu_concurrent_pipelines_test";
	instance_desc.engine_name      = "crgpu_concurrent_pipelines_test";
	crgpu_instance instance        = NULL;
	if (crgpu_instance_create(&instance_desc, &instance) != CR_SUCCESS) {
		fprintf(stderr, "crgpu_concurrent_pipelines_test: no instance\n");
		return 1;
	}
	const crgpu_adapter *adapters = NULL;
	uint32_t adapter_count        = 0;
	crgpu_adapter_enumerate(instance, &adapters, &adapter_count);
	if (adapter_count == 0) {
		printf("crgpu_concurrent_pipelines_test: no adapter, skipped\n");
		crgpu_instance_destroy(instance);
		return SKIPPED;
	}
	if (adapter_index >= adapter_count) {
		fprintf(stderr, "crgpu_concurrent_pipelines_test: no adapter %u (%u listed)\n", adapter_index, adapter_count);
		crgpu_instance_destroy(instance);
		return 2;
	}
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapters[adapter_index], &properties) == CR_SUCCESS);
	printf("crgpu_concurrent_pipelines_test: adapter %u: %s\n", adapter_index, properties.description);
	shader_format = crgpu_test_shader_format(properties.shader_formats);
	CHECK(shader_format != CRGPU_SHADER_FORMAT_NONE);

	if (provoke)
		provoke_message_after_rename(adapters[adapter_index]);
	else
		test_adapter(adapters[adapter_index], &memory);
	crgpu_instance_destroy(instance);
	shared_allocator_check(&memory);

	const unsigned failed = atomic_load(&failures);
	printf("crgpu_concurrent_pipelines_test: %u failed\n", failed);
	return failed ? 1 : 0;
}
