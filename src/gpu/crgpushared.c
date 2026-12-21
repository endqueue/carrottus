#include "crgpu.h"
#include "crgpushared.h"
#include "../crallocator.h"
#include "../crstructbase.h"
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#if __cplusplus
extern "C" {
#endif

CR_RESULT crgpu___internal_check_instance_desc(
    const crgpu_instance_desc *desc,
    crgpu_instance *out_instance) {
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const CR_RESULT base_result = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_INSTANCE_DESC);
	if (base_result != CR_SUCCESS)
		return base_result;
	if (!out_instance)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_instance = NULL;
	return cr_allocator_check(desc->allocator);
}

// ---- The stencil test (card A5) and read-only depth (card A11) -------------

CR_RESULT crgpu___internal_graphics_pipeline_chain(
    const crgpu_graphics_pipeline_desc *desc,
    const crgpu_graphics_pipeline_stencil_desc **out_stencil,
    const crgpu_graphics_pipeline_multisample_desc **out_multisample,
    const crgpu_graphics_pipeline_color_write_desc **out_color_write) {
	const CR_STRUCT_TYPE accepted[3] = {CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_STENCIL_DESC,
	                                    CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_MULTISAMPLE_DESC,
	                                    CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_COLOR_WRITE_DESC};
	const CR_STRUCT_BASE *found[3];
	const CR_RESULT sr = cr_struct_check_chain(&desc->base, CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC, accepted, found, 3);
	*out_stencil       = sr == CR_SUCCESS ? (const crgpu_graphics_pipeline_stencil_desc *)found[0] : NULL;
	*out_multisample   = sr == CR_SUCCESS ? (const crgpu_graphics_pipeline_multisample_desc *)found[1] : NULL;
	*out_color_write   = sr == CR_SUCCESS ? (const crgpu_graphics_pipeline_color_write_desc *)found[2] : NULL;
	return sr;
}

CR_RESULT crgpu___internal_shader_module_chain(
    const crgpu_shader_module_desc *desc,
    const crgpu_shader_module_task_desc **out_task) {
	*out_task = NULL;
	if (desc->base.type != CR_STRUCT_TYPE_GPU_SHADER_MODULE_DESC)
		return CR_RESULT_STRUCT_WRONG_TYPE;
	const crgpu_shader_module_task_desc *task = NULL;
	for (const CR_STRUCT_BASE *link = desc->base.next; link; link = link->next) {
		// The task desc only, and only on a task stage.
		if (link->type != CR_STRUCT_TYPE_GPU_SHADER_MODULE_TASK_DESC || desc->stage != CRGPU_SHADER_STAGE_TASK)
			return CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN;
		if (task)
			return CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN;
		task = (const crgpu_shader_module_task_desc *)link;
	}
	*out_task = task;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_pipeline_task(
    const crgpu_graphics_pipeline_desc *desc,
    CRGPU_SHADER_STAGE task_stage,
    CRGPU_FEATURES features) {
	if (!desc->task_module)
		return CR_SUCCESS;
	if (!desc->mesh_module || task_stage != CRGPU_SHADER_STAGE_TASK)
		return CR_RESULT_GPU_INVALID_SHADER_STAGE;
	if (!(features & CRGPU_FEATURE_TASK_SHADING))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_pipeline_stages(const crgpu_graphics_pipeline_desc *desc) {
	// A vertex or a mesh stage always; a fragment stage wherever the rest of
	// the desc needs a fragment output (card S89): a colour attachment here,
	// alpha to coverage with the multisample checks.
	if ((!desc->vertex_module && !desc->mesh_module) || (!desc->fragment_module && desc->color_attachment_count > 0))
		return CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED;
	return CR_SUCCESS;
}

CRGPU_COLOR_WRITE_MASK crgpu___internal_color_write_mask(
    const crgpu_graphics_pipeline_color_write_desc *color_write,
    uint32_t attachment) {
	return color_write ? color_write->write_masks[attachment] : CRGPU_COLOR_WRITE_ALL;
}

// ---- Multisampling and resolve (card A4) -----------------------------------

bool crgpu___internal_sample_count_valid(uint32_t count) {
	return count == 1 || count == 2 || count == 4 || count == 8;
}

uint32_t crgpu___internal_sample_count_capability(uint32_t count) {
	switch (count) {
	case 2:
		return CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2;
	case 4:
		return CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4;
	case 8:
		return CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8;
	default:
		return 0;
	}
}

bool crgpu___internal_format_is_integer(CRGPU_FORMAT fmt) {
	switch (fmt) {
	case CRGPU_FORMAT_R10G10B10A2_UINT:
	case CRGPU_FORMAT_R16G16B16A16_SINT:
	case CRGPU_FORMAT_R16G16B16A16_UINT:
	case CRGPU_FORMAT_R16G16_SINT:
	case CRGPU_FORMAT_R16G16_UINT:
	case CRGPU_FORMAT_R16_SINT:
	case CRGPU_FORMAT_R16_UINT:
	case CRGPU_FORMAT_R32G32B32A32_SINT:
	case CRGPU_FORMAT_R32G32B32A32_UINT:
	case CRGPU_FORMAT_R32G32B32_SINT:
	case CRGPU_FORMAT_R32G32B32_UINT:
	case CRGPU_FORMAT_R32G32_SINT:
	case CRGPU_FORMAT_R32G32_UINT:
	case CRGPU_FORMAT_R32_SINT:
	case CRGPU_FORMAT_R32_UINT:
	case CRGPU_FORMAT_R8G8B8A8_SINT:
	case CRGPU_FORMAT_R8G8B8A8_UINT:
	case CRGPU_FORMAT_R8G8_SINT:
	case CRGPU_FORMAT_R8G8_UINT:
	case CRGPU_FORMAT_R8_SINT:
	case CRGPU_FORMAT_R8_UINT:
		return true;
	default:
		return false;
	}
}

CR_RESULT crgpu___internal_image_chain(
    const crgpu_image_desc *desc,
    uint32_t *out_sample_count,
    const crgpu_resource_queue_kinds_desc **out_kinds) {
	const CR_STRUCT_TYPE accepted[2] = {CR_STRUCT_TYPE_GPU_IMAGE_MULTISAMPLE_DESC, CR_STRUCT_TYPE_GPU_RESOURCE_QUEUE_KINDS_DESC};
	const CR_STRUCT_BASE *found[2];
	const CR_RESULT sr = cr_struct_check_chain(&desc->base, CR_STRUCT_TYPE_GPU_IMAGE_DESC, accepted, found, 2);
	if (sr != CR_SUCCESS)
		return sr;
	*out_sample_count = found[0] ? ((const crgpu_image_multisample_desc *)found[0])->sample_count : 1;
	*out_kinds        = (const crgpu_resource_queue_kinds_desc *)found[1];
	return CR_SUCCESS;
}

// ---- A resource shared between queue kinds (card S94) ------------------------

CR_RESULT crgpu___internal_buffer_chain(
    const crgpu_buffer_desc *desc,
    const crgpu_resource_queue_kinds_desc **out_kinds) {
	const CR_STRUCT_TYPE accepted[1] = {CR_STRUCT_TYPE_GPU_RESOURCE_QUEUE_KINDS_DESC};
	const CR_STRUCT_BASE *found[1];
	const CR_RESULT sr = cr_struct_check_chain(&desc->base, CR_STRUCT_TYPE_GPU_BUFFER_DESC, accepted, found, 1);
	if (sr != CR_SUCCESS)
		return sr;
	*out_kinds = (const crgpu_resource_queue_kinds_desc *)found[0];
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_queue_kinds(
    const crgpu_resource_queue_kinds_desc *kinds,
    uint32_t direct_count,
    uint32_t compute_count,
    uint32_t copy_count) {
	if (!kinds)
		return CR_SUCCESS;
	const CRGPU_QUEUE_KINDS all  = CRGPU_QUEUE_KIND_DIRECT | CRGPU_QUEUE_KIND_COMPUTE | CRGPU_QUEUE_KIND_COPY;
	const CRGPU_QUEUE_KINDS k    = kinds->kinds;
	// Fewer than two bits: 0, or a single bit (k & (k - 1) clears the lowest).
	if ((k & ~all) || (k & (k - 1u)) == 0)
		return CR_RESULT_GPU_INVALID_QUEUE_KINDS;
	if (((k & CRGPU_QUEUE_KIND_DIRECT) && direct_count == 0) || ((k & CRGPU_QUEUE_KIND_COMPUTE) && compute_count == 0) ||
	    ((k & CRGPU_QUEUE_KIND_COPY) && copy_count == 0))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_image_queue_kinds(
    const crgpu_resource_queue_kinds_desc *kinds,
    const crgpu_image_desc *desc,
    uint32_t sample_count) {
	if (!kinds)
		return CR_SUCCESS;
	if ((desc->usage & CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT) || sample_count > 1)
		return CR_RESULT_GPU_INVALID_IMAGE_USAGE;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_image_multisample(
    const crgpu___adapter_facts *adapter,
    const crgpu_image_desc *desc,
    uint32_t sample_count) {
	if (!crgpu___internal_sample_count_valid(sample_count))
		return CR_RESULT_GPU_INVALID_SAMPLE_COUNT;
	if (sample_count == 1)
		return CR_SUCCESS;
	if (desc->type != CRGPU_IMAGE_TYPE_2D)
		return CR_RESULT_GPU_INVALID_IMAGE_TYPE;
	const CRGPU_IMAGE_USAGE allowed =
	    CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT;
	if (desc->usage & ~allowed)
		return CR_RESULT_GPU_INVALID_IMAGE_USAGE;
	if (desc->mip_levels != 1 || desc->array_layers != 1 || desc->cube_capable)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (!(crgpu___internal_format_capabilities(adapter, desc->format) & crgpu___internal_sample_count_capability(sample_count)))
		return CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_pipeline_multisample(
    const crgpu___adapter_facts *adapter,
    const crgpu_graphics_pipeline_desc *desc,
    const crgpu_graphics_pipeline_multisample_desc *multisample) {
	if (!multisample)
		return CR_SUCCESS;
	if (!crgpu___internal_sample_count_valid(multisample->sample_count))
		return CR_RESULT_GPU_INVALID_SAMPLE_COUNT;
	// Alpha to coverage reads the first colour output's alpha: with no
	// fragment stage there is none (card S89).
	if (multisample->alpha_to_coverage && !desc->fragment_module)
		return CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED;
	const uint32_t bit = crgpu___internal_sample_count_capability(multisample->sample_count);
	if (!bit)
		return CR_SUCCESS;
	for (uint32_t i = 0; i < desc->color_attachment_count; ++i)
		if (!(crgpu___internal_format_capabilities(adapter, desc->color_attachment_formats[i]) & bit))
			return CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED;
	if (desc->depth_format != CRGPU_FORMAT_UNKNOWN && !(crgpu___internal_format_capabilities(adapter, desc->depth_format) & bit))
		return CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED;
	return CR_SUCCESS;
}

#if CRGPU_EXT_BUNDLES
bool crgpu___internal_bundle_chain(
    const crgpu_bundle_inheritance_desc *desc,
    uint32_t *out_sample_count) {
	const CR_STRUCT_TYPE accepted[1] = {CR_STRUCT_TYPE_GPU_BUNDLE_MULTISAMPLE_DESC};
	const CR_STRUCT_BASE *found[1];
	if (cr_struct_check_chain(&desc->base, CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC, accepted, found, 1) != CR_SUCCESS)
		return false;
	const uint32_t count = found[0] ? ((const crgpu_bundle_multisample_desc *)found[0])->sample_count : 1;
	if (!crgpu___internal_sample_count_valid(count))
		return false;
	*out_sample_count = count;
	return true;
}
#endif // CRGPU_EXT_BUNDLES

// One resolve's checks after its view is known not NULL (the header's order
// for colour and depth alike): the attachment single sampled, the resolve
// multisampled, the formats, the sizes, the usage.
static bool crgpu___check_resolve_pair(
    const crgpu___view_facts *attachment,
    const crgpu___view_facts *resolve,
    CRGPU_IMAGE_USAGE usage) {
	if (attachment->sample_count <= 1)
		return false;
	if (resolve->sample_count != 1)
		return false;
	if (attachment->format != resolve->format)
		return false;
	if (attachment->width != resolve->width || attachment->height != resolve->height)
		return false;
	if (!(resolve->usage & usage))
		return false;
	return true;
}

bool crgpu___internal_format_has_stencil(CRGPU_FORMAT fmt) {
	return fmt == CRGPU_FORMAT_D32_FLOAT_S8X24_UINT || fmt == CRGPU_FORMAT_D24_UNORM_S8_UINT;
}

static bool crgpu___stencil_op_valid(CRGPU_STENCIL_OP op) {
	return op >= CRGPU_STENCIL_OP_KEEP && op <= CRGPU_STENCIL_OP_DECREMENT_AND_WRAP;
}

static CR_RESULT crgpu___check_stencil_face(const crgpu_stencil_face_desc *face) {
	if (!crgpu___stencil_op_valid(face->fail_op))
		return CR_RESULT_GPU_INVALID_STENCIL_OP;
	if (!crgpu___stencil_op_valid(face->pass_op))
		return CR_RESULT_GPU_INVALID_STENCIL_OP;
	if (!crgpu___stencil_op_valid(face->depth_fail_op))
		return CR_RESULT_GPU_INVALID_STENCIL_OP;
	if (face->compare_op > CRGPU_COMPARE_OP_ALWAYS)
		return CR_RESULT_GPU_INVALID_COMPARE_OP;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_pipeline_stencil(
    const crgpu_graphics_pipeline_stencil_desc *stencil,
    CRGPU_FORMAT depth_format) {
	if (!crgpu___internal_format_has_stencil(depth_format))
		return CR_RESULT_GPU_INVALID_FORMAT;
	const CR_RESULT front = crgpu___check_stencil_face(&stencil->front);
	if (front != CR_SUCCESS)
		return front;
	return crgpu___check_stencil_face(&stencil->back);
}

bool crgpu___internal_layout_depth_read_only(CRGPU_IMAGE_LAYOUT layout) {
	return layout == CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY || layout == CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT;
}

bool crgpu___internal_layout_stencil_read_only(CRGPU_IMAGE_LAYOUT layout) {
	return layout == CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY || layout == CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY;
}

static bool crgpu___check_rendering_read_only(
    const crgpu_rendering_begin_desc *desc,
    CRGPU_FORMAT depth_format,
    const crgpu_rendering_depth_read_only_desc *read_only,
    CRGPU_IMAGE_LAYOUT *out_layout) {
	const CRGPU_IMAGE_LAYOUT layout                     = read_only->depth_attachment_layout;
	const crgpu_depth_attachment_desc *depth              = &desc->depth_attachment;
	if (!depth->image_view)
		return false;
	if (layout != CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY && layout != CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT &&
	    layout != CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY)
		return false;
	const bool stencil = crgpu___internal_format_has_stencil(depth_format);
	if (layout != CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY && !stencil)
		return false;
	// A read-only aspect's contents are kept: loaded and stored, and
	// nothing else (crgpu_rendering_depth_read_only_desc).
	if (crgpu___internal_layout_depth_read_only(layout) &&
	    (depth->depth_load_op != CRGPU_LOAD_OP_LOAD || depth->depth_store_op != CRGPU_STORE_OP_STORE))
		return false;
	if (stencil && crgpu___internal_layout_stencil_read_only(layout) &&
	    (depth->stencil_load_op != CRGPU_LOAD_OP_LOAD || depth->stencil_store_op != CRGPU_STORE_OP_STORE))
		return false;
	*out_layout = layout;
	return true;
}

bool crgpu___internal_check_rendering_begin(
    const crgpu_rendering_begin_desc *desc,
    CRGPU_FORMAT depth_format,
    const crgpu___adapter_facts *adapter,
    CRGPU_IMAGE_LAYOUT *out_layout,
    const crgpu_rendering_resolve_desc **out_resolve,
    uint32_t *out_sample_count) {
	*out_layout                      = CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	*out_resolve                     = NULL;
	*out_sample_count                = 1;
	const CR_STRUCT_TYPE accepted[2] = {CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC, CR_STRUCT_TYPE_GPU_RENDERING_RESOLVE_DESC};
	const CR_STRUCT_BASE *found[2];
	if (cr_struct_check_chain(&desc->base, CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC, accepted, found, 2) != CR_SUCCESS)
		return false;
	const crgpu_rendering_depth_read_only_desc *read_only = (const crgpu_rendering_depth_read_only_desc *)found[0];
	const crgpu_rendering_resolve_desc *resolve           = (const crgpu_rendering_resolve_desc *)found[1];
	if (read_only && !crgpu___check_rendering_read_only(desc, depth_format, read_only, out_layout))
		return false;

	// One sample count for every attachment (card A4). A count above
	// CRGPU_MAX_COLOR_ATTACHMENTS is the backend's own refusal, made after.
	const uint32_t color_count = desc->color_attachment_count < CRGPU_MAX_COLOR_ATTACHMENTS ? desc->color_attachment_count
	                                                                                        : CRGPU_MAX_COLOR_ATTACHMENTS;
	crgpu___view_facts color[CRGPU_MAX_COLOR_ATTACHMENTS];
	crgpu___view_facts depth;
	uint32_t samples = 0;
	for (uint32_t i = 0; i < color_count; ++i) {
		crgpu___backend_view_facts(desc->color_attachments[i].image_view, &color[i]);
		if (!desc->color_attachments[i].image_view)
			continue;
		if (samples && color[i].sample_count != samples)
			return false;
		samples = color[i].sample_count;
	}
	crgpu___backend_view_facts(desc->depth_attachment.image_view, &depth);
	if (desc->depth_attachment.image_view) {
		if (samples && depth.sample_count != samples)
			return false;
		samples = depth.sample_count;
	}
	*out_sample_count = samples ? samples : 1;
	if (!resolve)
		return true;

	if (desc->layer_count != 0)
		return false;
	for (uint32_t i = 0; i < color_count; ++i) {
		if (!resolve->color_resolve_views[i])
			continue;
		crgpu___view_facts target;
		crgpu___backend_view_facts(resolve->color_resolve_views[i], &target);
		if (!crgpu___check_resolve_pair(&color[i], &target, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT))
			return false;
		if (!(crgpu___internal_format_capabilities(adapter, color[i].format) & CRGPU_FORMAT_CAPABILITY_RESOLVE))
			return false;
	}
	if (resolve->depth_resolve_view) {
		if (!desc->depth_attachment.image_view)
			return false;
		if (read_only)
			return false;
		if (crgpu___internal_format_has_stencil(depth_format))
			return false;
		const CRGPU_RESOLVE_MODES mode = resolve->depth_resolve_mode;
		if (mode == 0 || (mode & (mode - 1)) != 0 || !(mode & adapter->properties.depth_resolve_modes))
			return false;
		crgpu___view_facts target;
		crgpu___backend_view_facts(resolve->depth_resolve_view, &target);
		if (!crgpu___check_resolve_pair(&depth, &target, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT))
			return false;
	}
	*out_resolve = resolve;
	return true;
}

bool crgpu___internal_blend_factor_is_src1(CRGPU_BLEND_FACTOR factor) {
	return factor >= CRGPU_BLEND_FACTOR_SRC1_COLOR && factor <= CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
}

bool crgpu___internal_blend_attachments_equal(
    const crgpu_blend_attachment_desc *a,
    const crgpu_blend_attachment_desc *b) {
	if (a->blend_enable != b->blend_enable)
		return false;
	if (!a->blend_enable)
		return true;
	return a->src_color_blend_factor == b->src_color_blend_factor && a->dst_color_blend_factor == b->dst_color_blend_factor &&
	       a->color_blend_op == b->color_blend_op && a->src_alpha_blend_factor == b->src_alpha_blend_factor &&
	       a->dst_alpha_blend_factor == b->dst_alpha_blend_factor && a->alpha_blend_op == b->alpha_blend_op;
}

CRGPU_SHADER_FORMAT crgpu___internal_shader_format(void) {
#if CRGPU_COMPILE_VULKAN_API
	return CRGPU_SHADER_FORMAT_SPIRV;
#elif CRGPU_COMPILE_D3D12_API
	return CRGPU_SHADER_FORMAT_DXIL;
#else
	return CRGPU_SHADER_FORMAT_METALLIB;
#endif
}

CR_RESULT crgpu___internal_check_shader_module_desc(
    const crgpu_shader_module_desc *desc,
    const crgpu_shader_module_task_desc *task,
    CRGPU_FEATURES features,
    const crgpu___adapter_facts *adapter) {
	const CRGPU_SHADER_STAGE stage = desc->stage;
	// One known stage: a single bit of the enum.
	if (stage == CRGPU_SHADER_STAGE_NONE || (stage & (stage - 1)) != 0 || stage > CRGPU_SHADER_STAGE_TASK)
		return CR_RESULT_GPU_INVALID_SHADER_STAGE;
	if (desc->format != crgpu___internal_shader_format())
		return CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED;
	if (!desc->code || desc->code_size == 0)
		return CR_RESULT_GPU_NULL_SHADER_CODE;
	if ((uintptr_t)desc->code % 4 != 0)
		return CR_RESULT_GPU_INVALID_SHADER_CODE_ALIGNMENT;
	if (desc->format != CRGPU_SHADER_FORMAT_METALLIB && desc->code_size % 4 != 0)
		return CR_RESULT_GPU_INVALID_SHADER_CODE_ALIGNMENT;
	if (!desc->entry_point || !desc->entry_point[0])
		return CR_RESULT_GPU_NULL_ENTRY_POINT;
	const bool has_workgroup =
	    stage == CRGPU_SHADER_STAGE_COMPUTE || stage == CRGPU_SHADER_STAGE_MESH || stage == CRGPU_SHADER_STAGE_TASK;
	for (uint32_t i = 0; i < 3; ++i) {
		if (has_workgroup && desc->workgroup_size[i] == 0)
			return CR_RESULT_GPU_INVALID_WORKGROUP_SIZE;
		if (!has_workgroup && desc->workgroup_size[i] != 0)
			return CR_RESULT_GPU_INVALID_WORKGROUP_SIZE;
	}
	// A mesh or task module needs the feature even as a module: its SPIR-V
	// declares MeshShadingEXT, which Vulkan refuses without it, and the rule
	// holds on every backend.
	if ((stage == CRGPU_SHADER_STAGE_MESH || stage == CRGPU_SHADER_STAGE_TASK) &&
	    !(features & CRGPU_FEATURE_MESH_SHADING))
		return CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED;
	// A task stage (card S93): its own feature, which Vulkan reports apart
	// (taskShader), its payload's size stated, which Metal needs at a
	// pipeline's creation, and both sizes within the adapter's limits.
	if (stage == CRGPU_SHADER_STAGE_TASK) {
		if (!(features & CRGPU_FEATURE_TASK_SHADING))
			return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
		if (!task)
			return CR_RESULT_NULL_DESC;
		if (task->payload_size > adapter->task_max_payload_size || task->payload_size % 4 != 0)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		// 64 bits: three sizes near UINT32_MAX don't wrap into a small one.
		const uint64_t invocations =
		    (uint64_t)desc->workgroup_size[0] * desc->workgroup_size[1] * desc->workgroup_size[2];
		if (invocations > adapter->task_max_workgroup_invocations)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
	}
	// Geometry and tessellation SPIR-V declares capabilities Vulkan refuses
	// without the features; the rule holds on every backend, and on Metal,
	// whose GPUs never have the bits.
	if (stage == CRGPU_SHADER_STAGE_GEOMETRY && !(features & CRGPU_FEATURE_GEOMETRY_SHADER))
		return CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED;
	if ((stage == CRGPU_SHADER_STAGE_TESSELLATION_CONTROL || stage == CRGPU_SHADER_STAGE_TESSELLATION_EVALUATION) &&
	    !(features & CRGPU_FEATURE_TESSELLATION))
		return CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_pipeline_outputs(
    const crgpu_graphics_pipeline_desc *desc,
    const crgpu_graphics_pipeline_color_write_desc *color_write,
    CRGPU_FEATURES features,
    const crgpu___adapter_facts *adapter) {
	if (desc->geometry_module && !(features & CRGPU_FEATURE_GEOMETRY_SHADER))
		return CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED;
	if ((desc->tess_control_module || desc->tess_eval_module) && !(features & CRGPU_FEATURE_TESSELLATION))
		return CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED;
	if (desc->color_attachment_count > CRGPU_MAX_COLOR_ATTACHMENTS)
		return CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS;
	// No API renders to a block-compressed format or fetches vertices from
	// one, and D3D12's pipeline creation casts these values as its image
	// create does: refused before any backend translates one (card S48).
	for (uint32_t i = 0; i < desc->color_attachment_count; ++i)
		if (crgpu___internal_texel_block(desc->color_attachment_formats[i]).family != CRGPU___BLOCK_FAMILY_NONE)
			return CR_RESULT_GPU_INVALID_FORMAT;
	if (crgpu___internal_texel_block(desc->depth_format).family != CRGPU___BLOCK_FAMILY_NONE)
		return CR_RESULT_GPU_INVALID_FORMAT;
	// A mesh pipeline reads no vertex attributes. Past the array's capacity
	// no attribute is read here: what a backend makes of such a count is its
	// own (unchanged) business.
	if (desc->vertex_module)
		for (uint32_t i = 0; i < desc->vertex_attribute_count && i < CRGPU_MAX_VERTEX_ATTRIBUTES; ++i)
			if (crgpu___internal_texel_block(desc->vertex_attributes[i].format).family != CRGPU___BLOCK_FAMILY_NONE)
				return CR_RESULT_GPU_INVALID_FORMAT;
	if (desc->depth_bias_clamp != 0.0f && !(features & CRGPU_FEATURE_DEPTH_BIAS_CLAMP))
		return CR_RESULT_GPU_DEPTH_BIAS_CLAMP_NOT_SUPPORTED;
	// Every factor and op of an enabled attachment is a value of its enum,
	// in index order and each one's fields in declaration order, before the
	// independent-blend check compares them (card S50). A disabled
	// attachment's are ignored: never refused, never sent on.
	bool dual_source = false;
	for (uint32_t i = 0; i < desc->color_attachment_count; ++i) {
		const crgpu_blend_attachment_desc *blend = &desc->blend_attachments[i];
		if (!blend->blend_enable)
			continue;
		if (blend->src_color_blend_factor > CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA)
			return CR_RESULT_GPU_INVALID_BLEND_FACTOR;
		if (blend->dst_color_blend_factor > CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA)
			return CR_RESULT_GPU_INVALID_BLEND_FACTOR;
		if (blend->color_blend_op > CRGPU_BLEND_OP_MAX)
			return CR_RESULT_GPU_INVALID_BLEND_OP;
		if (blend->src_alpha_blend_factor > CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA)
			return CR_RESULT_GPU_INVALID_BLEND_FACTOR;
		if (blend->dst_alpha_blend_factor > CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA)
			return CR_RESULT_GPU_INVALID_BLEND_FACTOR;
		if (blend->alpha_blend_op > CRGPU_BLEND_OP_MAX)
			return CR_RESULT_GPU_INVALID_BLEND_OP;
		dual_source = dual_source || crgpu___internal_blend_factor_is_src1(blend->src_color_blend_factor) ||
		              crgpu___internal_blend_factor_is_src1(blend->dst_color_blend_factor) ||
		              crgpu___internal_blend_factor_is_src1(blend->src_alpha_blend_factor) ||
		              crgpu___internal_blend_factor_is_src1(blend->dst_alpha_blend_factor);
	}
	// Each attachment's write mask is CRGPU_COLOR_WRITE_*'s bits alone, in
	// index order, after the blend values and before they are compared
	// (card S89). Past the count nothing is read.
	if (color_write)
		for (uint32_t i = 0; i < desc->color_attachment_count; ++i)
			if (color_write->write_masks[i] & ~(CRGPU_COLOR_WRITE_MASK)CRGPU_COLOR_WRITE_ALL)
				return CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK;
	// Vulkan and D3D12 read the mask with the blend state: without
	// independent blend, one state, mask included, for every attachment.
	if (!(features & CRGPU_FEATURE_INDEPENDENT_BLEND))
		for (uint32_t i = 1; i < desc->color_attachment_count; ++i)
			if (!crgpu___internal_blend_attachments_equal(&desc->blend_attachments[0], &desc->blend_attachments[i]) ||
			    crgpu___internal_color_write_mask(color_write, 0) != crgpu___internal_color_write_mask(color_write, i))
				return CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED;
	// Dual-source blending writes attachment 0 alone, on every backend.
	if (dual_source && !(features & CRGPU_FEATURE_DUAL_SOURCE_BLEND))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	if (dual_source && desc->color_attachment_count > 1)
		return CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS;
	// Card S51: blending into a format the adapter can't blend, last, so
	// every refusal above keeps its place. Vulkan forbids it
	// (VUID-VkGraphicsPipelineCreateInfo-renderPass-06062), Metal's
	// validation ends the process, D3D12's debug layer reports it.
	for (uint32_t i = 0; i < desc->color_attachment_count; ++i)
		if (desc->blend_attachments[i].blend_enable &&
		    !(crgpu___internal_format_capabilities(adapter, desc->color_attachment_formats[i]) & CRGPU_FORMAT_CAPABILITY_BLEND))
			return CR_RESULT_GPU_INVALID_FORMAT;
	return CR_SUCCESS;
}

// ---------------------------------------------------------------------------
// Adapters and devices
// ---------------------------------------------------------------------------

CRGPU_FORMAT_CAPABILITIES crgpu___internal_format_capabilities(
    const crgpu___adapter_facts *facts,
    CRGPU_FORMAT fmt) {
	const int32_t index = crgpu___internal_format_index(fmt);
	if (index < 0)
		return 0;
	CRGPU_FORMAT_CAPABILITIES caps = facts->format_capabilities[index];
	// Q3: what such a format is used as differs by backend; its bytes copy
	// the same through whatever the backend makes.
	if (crgpu___internal_format_differs_by_backend(fmt))
		caps &= CRGPU_FORMAT_CAPABILITY_COPY;
	// A copy needs a texel block, and one aspect: a copy desc names none.
	if (crgpu___internal_texel_block(fmt).bytes == 0 || crgpu___internal_format_two_aspects(fmt))
		caps &= ~(CRGPU_FORMAT_CAPABILITIES)CRGPU_FORMAT_CAPABILITY_COPY;
	return caps;
}

CR_RESULT crgpu___internal_get_format_capabilities(
    const crgpu___adapter_facts *facts,
    CRGPU_FORMAT format,
    CRGPU_FORMAT_CAPABILITIES *out_flags) {
	if (crgpu___internal_format_index(format) < 0)
		return CR_RESULT_GPU_INVALID_FORMAT;
	if (!out_flags)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_flags = crgpu___internal_format_capabilities(facts, format);
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_get_adapter_properties(
    const crgpu___adapter_facts *facts,
    CRGPU_ADAPTER_PROPERTIES *out_properties) {
	if (!out_properties)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (out_properties->base.type != CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES)
		return CR_RESULT_STRUCT_WRONG_TYPE;

	// The whole chain is checked before anything is written: a call that
	// fails leaves every struct of it as it was.
	bool seen_mesh      = false;
	bool seen_task      = false;
	bool seen_bindless  = false;
	bool seen_ray_query = false;
	for (const CR_STRUCT_BASE_OUT *link = out_properties->base.next; link; link = link->next) {
		switch (link->type) {
#if CRGPU_EXT_MESH_SHADING
		case CR_STRUCT_TYPE_GPU_MESH_SHADING_LIMITS:
			if (seen_mesh)
				return CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN;
			seen_mesh = true;
			break;
		case CR_STRUCT_TYPE_GPU_TASK_SHADING_LIMITS:
			if (seen_task)
				return CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN;
			seen_task = true;
			break;
#endif
#if CRGPU_EXT_BINDLESS
		case CR_STRUCT_TYPE_GPU_BINDLESS_LIMITS:
			if (seen_bindless)
				return CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN;
			seen_bindless = true;
			break;
#endif
		// Declared on every backend, as its feature bit is.
		case CR_STRUCT_TYPE_GPU_RAY_QUERY_LIMITS:
			if (seen_ray_query)
				return CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN;
			seen_ray_query = true;
			break;
		default:
			return CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN;
		}
	}
	(void)seen_mesh;
	(void)seen_task;
	(void)seen_bindless;

	// Every field but the base is Carrottus GPU's to write; the base, chain
	// included, stays the caller's.
	const CR_STRUCT_BASE_OUT base = out_properties->base;
	*out_properties                 = facts->properties;
	out_properties->base            = base;
	out_properties->shader_formats  = 1u << crgpu___internal_shader_format();
	// The adapter's own array, the same pointer from every read (card S11 a).
	out_properties->queue_pools     = facts->queue_pools;

	for (CR_STRUCT_BASE_OUT *link = out_properties->base.next; link; link = link->next) {
#if CRGPU_EXT_MESH_SHADING
		if (link->type == CR_STRUCT_TYPE_GPU_MESH_SHADING_LIMITS) {
			CRGPU_MESH_SHADING_LIMITS *mesh   = (CRGPU_MESH_SHADING_LIMITS *)link;
			mesh->max_mesh_output_vertices       = facts->mesh_max_output_vertices;
			mesh->max_mesh_output_primitives     = facts->mesh_max_output_primitives;
			mesh->max_mesh_workgroup_invocations = facts->mesh_max_workgroup_invocations;
		}
		if (link->type == CR_STRUCT_TYPE_GPU_TASK_SHADING_LIMITS) {
			CRGPU_TASK_SHADING_LIMITS *task              = (CRGPU_TASK_SHADING_LIMITS *)link;
			task->max_task_payload_size                  = facts->task_max_payload_size;
			task->max_task_workgroup_invocations         = facts->task_max_workgroup_invocations;
			task->max_mesh_workgroups_per_task_workgroup = facts->task_max_mesh_workgroups;
		}
#endif
#if CRGPU_EXT_BINDLESS
		if (link->type == CR_STRUCT_TYPE_GPU_BINDLESS_LIMITS) {
			CRGPU_BINDLESS_LIMITS *bindless = (CRGPU_BINDLESS_LIMITS *)link;
			bindless->max_sampled_images      = facts->bindless_max_sampled_images;
			bindless->max_storage_images      = facts->bindless_max_storage_images;
			bindless->max_storage_buffers     = facts->bindless_max_storage_buffers;
		}
#endif
		if (link->type == CR_STRUCT_TYPE_GPU_RAY_QUERY_LIMITS) {
			CRGPU_RAY_QUERY_LIMITS *ray_query  = (CRGPU_RAY_QUERY_LIMITS *)link;
			ray_query->max_geometries           = facts->ray_query_max_geometries;
			ray_query->max_instances            = facts->ray_query_max_instances;
			ray_query->max_primitives           = facts->ray_query_max_primitives;
			ray_query->scratch_offset_alignment = facts->ray_query_scratch_offset_alignment;
			ray_query->placement_alignment      = facts->ray_query_placement_alignment;
		}
	}
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_swap_chain_desc(
    CRGPU_FEATURES features,
    const crgpu_swap_chain_desc *desc,
    const crgpu_swap_chain *out_swap_chain) {
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const CR_RESULT base_sr = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!out_swap_chain)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!desc->surface)
		return CR_RESULT_GPU_INVALID_SURFACE;
	if (!desc->queue)
		return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
	if (!(features & CRGPU_FEATURE_PRESENT))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	switch (desc->present_scaling) {
	case CRGPU_PRESENT_SCALING_ONE_TO_ONE:
	case CRGPU_PRESENT_SCALING_STRETCH:
	case CRGPU_PRESENT_SCALING_ASPECT_FIT:
		break;
	default:
		return CR_RESULT_GPU_INVALID_PRESENT_SCALING;
	}
	switch (desc->color_space) {
	case CRGPU_COLOR_SPACE_SRGB_NONLINEAR:
	case CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR:
	case CRGPU_COLOR_SPACE_HDR10_ST2084:
		break;
	default:
		return CR_RESULT_GPU_INVALID_COLOR_SPACE;
	}
	switch (desc->present_mode) {
	case CRGPU_PRESENT_MODE_FIFO:
	case CRGPU_PRESENT_MODE_MAILBOX:
	case CRGPU_PRESENT_MODE_IMMEDIATE:
		break;
	default:
		return CR_RESULT_GPU_INVALID_PRESENT_MODE;
	}
	if (desc->max_frames_in_flight == 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->max_frames_in_flight > CRGPU___MAX_FRAMES_IN_FLIGHT)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_swap_chain_image_count(
    uint32_t buffer_count,
    uint32_t least,
    uint32_t most) {
	if (buffer_count < least)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (buffer_count > most)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_surface_present_modes(
    CRGPU_FEATURES features,
    const void *surface,
    const CRGPU_PRESENT_MODES *out_modes) {
	if (!surface)
		return CR_RESULT_GPU_INVALID_SURFACE;
	// The surface's struct is the backend's; its head is first in every one.
	if (CR_STALE_HEAD((const cr_object_head *)surface, "crgpu_surface_get_present_modes", "surface"))
		return CR_RESULT_GPU_INVALID_SURFACE;
	if (!out_modes)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!(features & CRGPU_FEATURE_PRESENT))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_surface_image_count_range(
    CRGPU_FEATURES features,
    const void *surface,
    const uint32_t *out_min,
    const uint32_t *out_max) {
	if (!surface)
		return CR_RESULT_GPU_INVALID_SURFACE;
	// The surface's struct is the backend's; its head is first in every one.
	if (CR_STALE_HEAD((const cr_object_head *)surface, "crgpu_surface_get_image_count_range", "surface"))
		return CR_RESULT_GPU_INVALID_SURFACE;
	if (!out_min)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!out_max)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!(features & CRGPU_FEATURE_PRESENT))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_surface_present_scalings(
    CRGPU_FEATURES features,
    const void *surface,
    const uint32_t *out_scalings) {
	if (!surface)
		return CR_RESULT_GPU_INVALID_SURFACE;
	// The surface's struct is the backend's; its head is first in every one.
	if (CR_STALE_HEAD((const cr_object_head *)surface, "crgpu_surface_get_present_scalings", "surface"))
		return CR_RESULT_GPU_INVALID_SURFACE;
	if (!out_scalings)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!(features & CRGPU_FEATURE_PRESENT))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_surface_formats(
    CRGPU_FEATURES features,
    const void *surface,
    uint32_t capacity,
    const CRGPU_SURFACE_FORMAT *out_formats,
    const uint32_t *out_count) {
	if (!surface)
		return CR_RESULT_GPU_INVALID_SURFACE;
	// The surface's struct is the backend's; its head is first in every one.
	if (CR_STALE_HEAD((const cr_object_head *)surface, "crgpu_surface_get_formats", "surface"))
		return CR_RESULT_GPU_INVALID_SURFACE;
	// Both mean there is nowhere to write the answer.
	if (!out_count || (!out_formats && capacity != 0))
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!(features & CRGPU_FEATURE_PRESENT))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	return CR_SUCCESS;
}

void crgpu___internal_write_surface_formats(
    const CRGPU_SURFACE_FORMAT *pairs,
    uint32_t count,
    uint32_t capacity,
    CRGPU_SURFACE_FORMAT *out_formats,
    uint32_t *out_count) {
	const uint32_t written = capacity < count ? capacity : count;
	for (uint32_t i = 0; i < written; ++i)
		out_formats[i] = pairs[i];
	*out_count = count;
}

bool crgpu___internal_surface_formats_have(
    const CRGPU_SURFACE_FORMAT *pairs,
    uint32_t count,
    CRGPU_FORMAT format,
    CRGPU_COLOR_SPACE color_space) {
	for (uint32_t i = 0; i < count; ++i)
		if (pairs[i].format == format && pairs[i].color_space == color_space)
			return true;
	return false;
}

CR_RESULT crgpu___internal_check_present_desc(const crgpu_present_desc *desc) {
	if (!desc)
		return CR_RESULT_NULL_DESC;
	return cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_PRESENT_DESC);
}

CR_RESULT crgpu___internal_check_submit_waits(const crgpu_submit_desc *desc) {
	if (desc->wait_fence_count == 0)
		return CR_SUCCESS;
	// Each means a fence the submission can't wait on.
	if (!desc->wait_fences || !desc->wait_fence_values)
		return CR_RESULT_GPU_INVALID_FENCE;
	for (uint32_t i = 0; i < desc->wait_fence_count; ++i) {
		if (!desc->wait_fences[i])
			return CR_RESULT_GPU_INVALID_FENCE;
		// The fence's struct is the backend's; its head is first in every one.
		if (CR_STALE_HEAD((const cr_object_head *)(const void *)desc->wait_fences[i], "crgpu_command_queue_submit", "wait_fences"))
			return CR_RESULT_GPU_INVALID_FENCE;
	}
	return CR_SUCCESS;
}

uint32_t crgpu___internal_queue_count(
    const crgpu_device_desc *desc,
    CRGPU_COMMAND_LIST_TYPE type) {
	switch (type) {
	case CRGPU_COMMAND_LIST_TYPE_DIRECT:
		return desc->direct_queue_count;
	case CRGPU_COMMAND_LIST_TYPE_COMPUTE:
		return desc->compute_queue_count;
	case CRGPU_COMMAND_LIST_TYPE_COPY:
		return desc->copy_queue_count;
	default:
		return 0;
	}
}

CR_RESULT crgpu___internal_check_device_desc(
    const crgpu___adapter_facts *facts,
    const crgpu_device_desc *desc,
    crgpu_device *out_device) {
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const CR_RESULT base_result = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_DEVICE_DESC);
	if (base_result != CR_SUCCESS)
		return base_result;
	if (!out_device)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_device = NULL;

	const CRGPU_ADAPTER_PROPERTIES *properties = &facts->properties;
	if (desc->required_features & ~properties->supported_features)
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	// The task stage comes after mesh shading (card S93).
	if ((desc->required_features & CRGPU_FEATURE_TASK_SHADING) && !(desc->required_features & CRGPU_FEATURE_MESH_SHADING))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	if (desc->direct_queue_count == 0 && desc->compute_queue_count == 0 && desc->copy_queue_count == 0)
		return CR_RESULT_ZERO_SIZE;
	for (uint32_t i = 0; i < properties->queue_pool_count; ++i) {
		const CRGPU_QUEUE_POOL *pool = &facts->queue_pools[i];
		// 64 bits: three counts near UINT32_MAX don't wrap into a small sum.
		uint64_t asked = 0;
		if (pool->kinds & CRGPU_QUEUE_KIND_DIRECT)
			asked += desc->direct_queue_count;
		if (pool->kinds & CRGPU_QUEUE_KIND_COMPUTE)
			asked += desc->compute_queue_count;
		if (pool->kinds & CRGPU_QUEUE_KIND_COPY)
			asked += desc->copy_queue_count;
		if (asked > pool->max_queues)
			return CR_RESULT_GPU_TOO_MANY_QUEUES;
	}
	if (desc->max_descriptors > properties->max_descriptors)
		return CR_RESULT_GPU_DESCRIPTOR_BUDGET_TOO_LARGE;
	if (desc->max_samplers > properties->max_samplers)
		return CR_RESULT_GPU_DESCRIPTOR_BUDGET_TOO_LARGE;
	if (desc->required_features & CRGPU_FEATURE_BINDLESS) {
		const uint64_t table = (uint64_t)facts->bindless_max_sampled_images + facts->bindless_max_storage_images +
		                       facts->bindless_max_storage_buffers;
		if (table > desc->max_descriptors)
			return CR_RESULT_GPU_OUT_OF_DESCRIPTORS;
	}
	return CR_SUCCESS;
}

void crgpu___internal_pool_descriptor_counts(
    const crgpu_descriptor_pool_desc *desc,
    uint64_t *out_descriptors,
    uint64_t *out_samplers) {
	uint64_t descriptors = 0;
	uint64_t samplers    = 0;
	for (uint32_t i = 0; i < desc->pool_size_count && i < CRGPU_MAX_DESCRIPTOR_POOL_SIZES; ++i) {
		const crgpu_descriptor_pool_size *size = &desc->pool_sizes[i];
		if (size->descriptor_type == CRGPU_DESCRIPTOR_TYPE_SAMPLER) {
			samplers += size->count;
		} else {
			descriptors += size->count;
			// The image's descriptor and the sampler's, which D3D12 keeps in
			// two heaps and every backend counts the same way.
			if (size->descriptor_type == CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
				samplers += size->count;
		}
	}
	*out_descriptors = descriptors;
	*out_samplers    = samplers;
}

bool crgpu___internal_budget_init(
    crgpu___descriptor_budget *budget,
    uint32_t max_descriptors,
    uint32_t max_samplers) {
	if (!cr_mutex_init(&budget->lock))
		return false;
	budget->max_descriptors  = max_descriptors;
	budget->max_samplers     = max_samplers;
	budget->used_descriptors = 0;
	budget->used_samplers    = 0;
	return true;
}

void crgpu___internal_budget_destroy(crgpu___descriptor_budget *budget) {
	cr_mutex_destroy(&budget->lock);
}

CR_RESULT crgpu___internal_budget_take(
    crgpu___descriptor_budget *budget,
    uint64_t descriptors,
    uint64_t samplers) {
	CR_RESULT result = CR_SUCCESS;
	cr_mutex_lock(&budget->lock);
	if (descriptors > budget->max_descriptors - budget->used_descriptors ||
	    samplers > budget->max_samplers - budget->used_samplers) {
		result = CR_RESULT_GPU_OUT_OF_DESCRIPTORS;
	} else {
		budget->used_descriptors += descriptors;
		budget->used_samplers += samplers;
	}
	cr_mutex_unlock(&budget->lock);
	return result;
}

void crgpu___internal_budget_give_back(
    crgpu___descriptor_budget *budget,
    uint64_t descriptors,
    uint64_t samplers) {
	cr_mutex_lock(&budget->lock);
	assert(budget->used_descriptors >= descriptors);
	assert(budget->used_samplers >= samplers);
	budget->used_descriptors -= descriptors;
	budget->used_samplers -= samplers;
	cr_mutex_unlock(&budget->lock);
}

// ---------------------------------------------------------------------------
// Descriptor types
// ---------------------------------------------------------------------------

CR_RESULT crgpu___internal_check_descriptor_type(CRGPU_DESCRIPTOR_TYPE type, CRGPU_FEATURES features) {
	switch (type) {
	case CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
	case CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER:
	case CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
	case CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
	case CRGPU_DESCRIPTOR_TYPE_SAMPLER:
	case CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE:
	case CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
		return CR_SUCCESS;
	case CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE:
		return (features & CRGPU_FEATURE_RAY_QUERY) ? CR_SUCCESS : CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED;
	default:
		return CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE;
	}
}

// ---------------------------------------------------------------------------
// Immutable samplers and the border colour (card S90)
// ---------------------------------------------------------------------------

bool crgpu___internal_sampler_reads_border(const crgpu_sampler_desc *desc) {
	return desc->address_mode_u == CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER || desc->address_mode_v == CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER ||
	       desc->address_mode_w == CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER;
}

CR_RESULT crgpu___internal_check_sampler_fields(const crgpu_sampler_desc *desc) {
	// Read only where an address mode asks for the border; 0 is no colour.
	if (crgpu___internal_sampler_reads_border(desc) &&
	    (desc->border_color < CRGPU_BORDER_COLOR_TRANSPARENT_BLACK || desc->border_color > CRGPU_BORDER_COLOR_OPAQUE_WHITE))
		return CR_RESULT_GPU_INVALID_BORDER_COLOR;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_layout_chain(
    const crgpu_descriptor_set_layout_desc *desc,
    const crgpu_descriptor_set_layout_immutable_samplers_desc **out_immutable) {
	const CR_STRUCT_TYPE accepted[1] = {CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_IMMUTABLE_SAMPLERS_DESC};
	const CR_STRUCT_BASE *found[1];
	const CR_RESULT sr = cr_struct_check_chain(&desc->base, CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC, accepted, found, 1);
	*out_immutable     = sr == CR_SUCCESS ? (const crgpu_descriptor_set_layout_immutable_samplers_desc *)found[0] : NULL;
	return sr;
}

int32_t crgpu___internal_layout_binding_index(const crgpu_descriptor_set_layout_desc *desc, uint32_t binding) {
	for (uint32_t i = 0; i < desc->binding_count && i < CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET; ++i)
		if (desc->bindings[i].binding == binding)
			return (int32_t)i;
	return -1;
}

bool crgpu___internal_is_immutable(const crgpu___immutable_bindings *bindings, uint32_t binding) {
	for (uint32_t i = 0; i < bindings->count; ++i)
		if (bindings->bindings[i] == binding)
			return true;
	return false;
}

CR_RESULT crgpu___internal_check_immutable_samplers(
    const crgpu_descriptor_set_layout_desc *desc,
    const crgpu_descriptor_set_layout_immutable_samplers_desc *immutable,
    crgpu___immutable_bindings *out) {
	// entry_count is at most binding_count, itself checked against
	// CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET, so every entry fits [out].
	if (immutable->entry_count == 0 || immutable->entry_count > desc->binding_count)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (!immutable->entries)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	crgpu___immutable_bindings listed;
	memset(&listed, 0, sizeof(listed));
	for (uint32_t i = 0; i < immutable->entry_count; ++i) {
		const crgpu_immutable_sampler_binding *entry = &immutable->entries[i];
		const int32_t at                             = crgpu___internal_layout_binding_index(desc, entry->binding);
		if (at < 0)
			return CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING;
		const CRGPU_DESCRIPTOR_TYPE type = desc->bindings[at].descriptor_type;
		if (type != CRGPU_DESCRIPTOR_TYPE_SAMPLER && type != CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
			return CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING;
		if (crgpu___internal_is_immutable(&listed, entry->binding))
			return CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING;
		if (!entry->samplers)
			return CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING;
		listed.bindings[listed.count++] = entry->binding;
	}
	for (uint32_t i = 0; i < immutable->entry_count; ++i) {
		const crgpu_immutable_sampler_binding *entry = &immutable->entries[i];
		const uint32_t count = desc->bindings[crgpu___internal_layout_binding_index(desc, entry->binding)].count;
		for (uint32_t k = 0; k < count; ++k) {
			const CR_RESULT base_sr = cr_struct_check(&entry->samplers[k].base, CR_STRUCT_TYPE_GPU_SAMPLER_DESC);
			if (base_sr != CR_SUCCESS)
				return base_sr;
			const CR_RESULT fields_sr = crgpu___internal_check_sampler_fields(&entry->samplers[k]);
			if (fields_sr != CR_SUCCESS)
				return fields_sr;
		}
	}
	*out = listed;
	return CR_SUCCESS;
}

bool crgpu___internal_immutable_write_refused(const crgpu___immutable_bindings *bindings, const crgpu_write_descriptor_set *write) {
	return write->descriptor_type == CRGPU_DESCRIPTOR_TYPE_SAMPLER && crgpu___internal_is_immutable(bindings, write->dst_binding);
}

// ---------------------------------------------------------------------------
// Dynamic uniform buffers (card A3)
// ---------------------------------------------------------------------------

CR_RESULT crgpu___internal_check_layout_bindings(
    const crgpu_descriptor_set_layout_desc *desc,
    CRGPU_FEATURES features,
    uint32_t max_dynamic,
    crgpu___dynamic_layout *out) {
	crgpu___dynamic_layout dynamic;
	memset(&dynamic, 0, sizeof(dynamic));
	for (uint32_t i = 0; i < desc->binding_count; ++i) {
		const crgpu_descriptor_binding_desc *b = &desc->bindings[i];
		const CR_RESULT type_sr                = crgpu___internal_check_descriptor_type(b->descriptor_type, features);
		if (type_sr != CR_SUCCESS)
			return type_sr;
		if (b->descriptor_type != CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC)
			continue;
		if (b->count != 1)
			return CR_RESULT_GPU_DYNAMIC_UNIFORM_BUFFER_ARRAY;
		// Kept in increasing binding number, whatever the desc's order.
		uint32_t at = dynamic.count;
		while (at > 0 && dynamic.bindings[at - 1] > b->binding) {
			dynamic.bindings[at] = dynamic.bindings[at - 1];
			--at;
		}
		dynamic.bindings[at] = b->binding;
		++dynamic.count;
	}
	if (dynamic.count > max_dynamic)
		return CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS;
	*out = dynamic;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_pipeline_dynamic(
    const crgpu___dynamic_layout *const *layouts,
    uint32_t layout_count,
    uint32_t max_dynamic) {
	uint64_t total = 0;
	for (uint32_t i = 0; i < layout_count && i < CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS; ++i)
		if (layouts[i])
			total += layouts[i]->count;
	return total > max_dynamic ? CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS : CR_SUCCESS;
}

int32_t crgpu___internal_dynamic_index(const crgpu___dynamic_layout *layout, uint32_t binding) {
	for (uint32_t i = 0; i < layout->count; ++i)
		if (layout->bindings[i] == binding)
			return (int32_t)i;
	return -1;
}

bool crgpu___internal_check_buffer_writes(
    const crgpu_write_descriptor_set *writes,
    uint32_t write_count,
    const CRGPU_ADAPTER_PROPERTIES *properties) {
	const uint64_t alignment = properties->uniform_buffer_offset_alignment;
	for (uint32_t i = 0; i < write_count; ++i) {
		const crgpu_write_descriptor_set *w = &writes[i];
		const bool dynamic                  = w->descriptor_type == CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		const bool uniform                  = dynamic || w->descriptor_type == CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		if (!uniform && w->descriptor_type != CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER)
			continue;
		// Card A3's own refusals of a dynamic write.
		if (dynamic && (w->descriptor_count != 1 || !w->buffer_info || !w->buffer_info->buffer || w->buffer_info->range == 0))
			return false;
		if (dynamic && alignment && w->buffer_info->offset % alignment != 0)
			return false;
		if (!w->buffer_info)
			continue;
		const uint64_t limit = uniform ? properties->max_uniform_buffer_range : properties->max_storage_buffer_range;
		for (uint32_t k = 0; k < w->descriptor_count; ++k) {
			const crgpu_descriptor_buffer_info *info = &w->buffer_info[k];
			if (!info->buffer)
				continue;
			crgpu_buffer_desc buffer;
			memset(&buffer, 0, sizeof(buffer));
			if (crgpu_buffer_get_desc(info->buffer, &buffer) != CR_SUCCESS)
				return false;
			// Within the buffer (card S96): the window starts inside it and
			// ends at its end at the latest.
			if (info->offset >= buffer.size || info->range > buffer.size - info->offset)
				return false;
			// The effective range: the rest of the buffer for a range of 0.
			const uint64_t range = info->range ? info->range : buffer.size - info->offset;
			if (range > limit)
				return false;
			// A uniform window's end rounded up to the alignment stays within
			// the buffer: D3D12 reads a constant buffer view in 256-byte units.
			// offset + range <= size, so the sum can't wrap.
			if (uniform && alignment) {
				const uint64_t end = info->offset + range;
				if (end % alignment != 0 && end / alignment * alignment + alignment > buffer.size)
					return false;
			}
		}
	}
	return true;
}

void crgpu___internal_dynamic_record_write(crgpu___dynamic_set *set, const crgpu_write_descriptor_set *write) {
	const int32_t index = crgpu___internal_dynamic_index(&set->layout, write->dst_binding);
	if (index < 0)
		return;
	crgpu_buffer_desc buffer;
	memset(&buffer, 0, sizeof(buffer));
	if (crgpu_buffer_get_desc(write->buffer_info->buffer, &buffer) != CR_SUCCESS)
		return;
	crgpu___dynamic_binding *binding = &set->written[index];
	binding->buffer                  = write->buffer_info->buffer;
	binding->buffer_size             = buffer.size;
	binding->offset                  = write->buffer_info->offset;
	binding->range                   = write->buffer_info->range;
}

uint32_t crgpu___internal_dynamic_count(const crgpu___dynamic_set *const *sets, uint32_t set_count) {
	uint32_t total = 0;
	for (uint32_t i = 0; i < set_count; ++i)
		total += sets[i]->layout.count;
	return total;
}

CR_RESULT crgpu___internal_check_dynamic_bind(
    const crgpu___dynamic_set *const *sets,
    uint32_t set_count,
    const uint32_t *offsets,
    uint32_t offset_count,
    uint32_t alignment) {
	if (offset_count != crgpu___internal_dynamic_count(sets, set_count))
		return CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT;
	if (offset_count && !offsets)
		return CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT;
	uint32_t at = 0;
	for (uint32_t s = 0; s < set_count; ++s) {
		const crgpu___dynamic_set *set = sets[s];
		for (uint32_t k = 0; k < set->layout.count; ++k, ++at) {
			if (alignment && offsets[at] % alignment != 0)
				return CR_RESULT_GPU_DYNAMIC_OFFSET_ALIGNMENT;
			const crgpu___dynamic_binding *b = &set->written[k];
			if (!b->buffer)
				return CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE;
			// The write kept offset + range within the buffer.
			if ((uint64_t)offsets[at] > b->buffer_size - b->offset - b->range)
				return CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE;
		}
	}
	return CR_SUCCESS;
}

// ---------------------------------------------------------------------------
// Acceleration structures
// ---------------------------------------------------------------------------

#if CRGPU_EXT_RAY_QUERY

// Instances are written by the CPU in little-endian words, as every target
// Carrottus GPU builds for is.
#define CRGPU___RQ_INDEX_LIMIT (1u << 24)
#define CRGPU___RQ_KNOWN_BUILD_FLAGS                                                                                         \
	(CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_TRACE | CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD |           \
	 CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE | CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_COMPACTION)
#define CRGPU___RQ_KNOWN_GEOMETRY_FLAGS \
	(CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE | CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_NO_DUPLICATE_CANDIDATES)
#define CRGPU___RQ_KNOWN_INSTANCE_FLAGS                                                                                      \
	(CRGPU_ACCELERATION_STRUCTURE_INSTANCE_DISABLE_TRIANGLE_CULLING |                                                        \
	 CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FRONT_COUNTERCLOCKWISE | CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_OPAQUE |    \
	 CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_NON_OPAQUE)

crgpu_acceleration_structure_instance_layout crgpu___internal_instance_layout(void) {
	crgpu_acceleration_structure_instance_layout layout;
#if CRGPU_COMPILE_METAL_API
	// MTLIndirectAccelerationStructureInstanceDescriptor: 72 bytes, its
	// 64-bit resource ID last.
	layout.kind      = CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_COLUMN_MAJOR_72;
	layout.size      = 72;
	layout.alignment = 8;
#else
	// VkAccelerationStructureInstanceKHR and D3D12_RAYTRACING_INSTANCE_DESC:
	// the same 64 bytes, an array of them 16-byte aligned on both.
	layout.kind      = CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_ROW_MAJOR_64;
	layout.size      = 64;
	layout.alignment = 16;
#endif
	return layout;
}

// Whether [count] elements of [element] bytes, [stride] apart from
// [offset], fit in [size] bytes, with no arithmetic that can wrap.
static bool crgpu___rq_fits(uint64_t size, uint64_t offset, uint64_t count, uint64_t stride, uint64_t element) {
	if (offset > size)
		return false;
	uint64_t room = size - offset;
	if (count == 0)
		return true;
	if (element > room)
		return false;
	room -= element;
	return stride == 0 || count - 1 <= room / stride;
}

// [buffer]'s desc through the public call, which refuses a destroyed one
// in Debug: CR_RESULT_GPU_INVALID_BUFFER for NULL or destroyed.
static CR_RESULT crgpu___rq_buffer_desc(crgpu_buffer buffer, crgpu_buffer_desc *out_desc) {
	if (!buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	return crgpu_buffer_get_desc(buffer, out_desc);
}

// [structure] is NULL, or destroyed (Debug).
static bool crgpu___rq_invalid(crgpu_acceleration_structure structure, const char *function, const char *param) {
	if (!structure)
		return true;
	return CR_STALE(structure, function, param);
}

CR_RESULT crgpu___internal_check_acceleration_structure_desc(const crgpu_acceleration_structure_desc *desc) {
	if (desc->level != CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM && desc->level != CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM && desc->max_bottom_levels != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->size == 0)
		return CR_RESULT_ZERO_SIZE;
	return CR_SUCCESS;
}

bool crgpu___internal_acceleration_structure_state_init(
    crgpu___acceleration_structure_state *state,
    const CR_ALLOCATOR *allocator,
    const crgpu_acceleration_structure_desc *desc) {
	memset(state, 0, sizeof(*state));
	state->size              = desc->size;
	state->level             = desc->level;
	state->max_bottom_levels = desc->max_bottom_levels;
	state->allow_compaction  = desc->allow_compaction;
	state->eq_allocator      = cr_eq_allocator(allocator);
	eq_array_init(&state->geometries, &state->eq_allocator);
	if (desc->max_bottom_levels > 0) {
		state->bottom_levels = CR_NEW_ARRAY(allocator, crgpu_acceleration_structure, desc->max_bottom_levels);
		if (!state->bottom_levels)
			return false;
	}
	return true;
}

void crgpu___internal_acceleration_structure_state_free(
    crgpu___acceleration_structure_state *state,
    const CR_ALLOCATOR *allocator) {
	if (state->bottom_levels)
		CR_DELETE_ARRAY(allocator, crgpu_acceleration_structure, state->bottom_levels, state->max_bottom_levels);
	state->bottom_levels = NULL;
	eq_array_free(&state->geometries);
}

// A bottom level's geometries, in the header's order.
static CR_RESULT crgpu___rq_check_bottom(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_inputs *inputs) {
	if (inputs->instances || inputs->instance_offset || inputs->instance_count || inputs->bottom_levels ||
	    inputs->bottom_level_count)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (!inputs->geometries)
		return CR_RESULT_NULL_DESC;
	if (inputs->geometry_count == 0)
		return CR_RESULT_ZERO_SIZE;
	if (inputs->geometry_count > facts->ray_query_max_geometries)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT;
	const CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_KIND first_kind = inputs->geometries[0].kind;
	uint64_t primitives                                          = 0;
	for (uint32_t i = 0; i < inputs->geometry_count; ++i) {
		const crgpu_acceleration_structure_geometry *g = &inputs->geometries[i];
		if (g->kind != CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES && g->kind != CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_AABBS)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		if (g->kind != first_kind)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		if (g->flags & ~(CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_FLAGS)CRGPU___RQ_KNOWN_GEOMETRY_FLAGS)
			return CR_RESULT_DESC_INVALID_PARAMETERS;

		crgpu_buffer_desc data;
		const CR_RESULT data_sr = crgpu___rq_buffer_desc(g->data, &data);
		if (data_sr != CR_SUCCESS)
			return data_sr;
		if (!(data.usage & CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT))
			return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
		const bool triangles   = g->kind == CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES;
		const uint64_t align   = triangles ? 4 : 8;
		const uint64_t element = triangles ? 12 : 24;
		if (g->data_offset % align != 0 || g->data_stride % align != 0 || g->data_stride < element || g->data_stride > UINT32_MAX)
			return CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT;
		if (g->data_count == 0)
			return CR_RESULT_ZERO_SIZE;
		if (!crgpu___rq_fits(data.size, g->data_offset, g->data_count, g->data_stride, element))
			return CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE;

		const bool known_format = g->index_format == CRGPU_FORMAT_UNKNOWN ||
		                          (triangles && (g->index_format == CRGPU_FORMAT_R16_UINT || g->index_format == CRGPU_FORMAT_R32_UINT));
		if (!known_format)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		const bool indexed = g->index_format != CRGPU_FORMAT_UNKNOWN;
		if (!indexed && g->indices)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		uint64_t count = 0;
		if (indexed) {
			crgpu_buffer_desc index_desc;
			const CR_RESULT index_sr = crgpu___rq_buffer_desc(g->indices, &index_desc);
			if (index_sr != CR_SUCCESS)
				return index_sr;
			if (!(index_desc.usage & CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT))
				return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
			const uint64_t index_size = g->index_format == CRGPU_FORMAT_R16_UINT ? 2 : 4;
			if (g->index_offset % index_size != 0)
				return CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT;
			if (g->index_count == 0)
				return CR_RESULT_ZERO_SIZE;
			if (g->index_count % 3 != 0)
				return CR_RESULT_DESC_INVALID_PARAMETERS;
			if (!crgpu___rq_fits(index_desc.size, g->index_offset, g->index_count, index_size, index_size))
				return CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE;
			count = g->index_count / 3;
		} else {
			if (g->index_offset != 0 || g->index_count != 0)
				return CR_RESULT_DESC_INVALID_PARAMETERS;
			if (triangles && g->data_count % 3 != 0)
				return CR_RESULT_DESC_INVALID_PARAMETERS;
			count = triangles ? g->data_count / 3 : g->data_count;
		}
		primitives += count;
		if (primitives > facts->ray_query_max_primitives)
			return CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT;
	}
	return CR_SUCCESS;
}

// A top level's instances and bottom levels, in the header's order.
static CR_RESULT crgpu___rq_check_top(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_inputs *inputs,
    const char *function) {
	if (inputs->geometries || inputs->geometry_count)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	crgpu_buffer_desc instances;
	const CR_RESULT instances_sr = crgpu___rq_buffer_desc(inputs->instances, &instances);
	if (instances_sr != CR_SUCCESS)
		return instances_sr;
	if (!(instances.usage & CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT))
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
	const crgpu_acceleration_structure_instance_layout layout = crgpu___internal_instance_layout();
	if (inputs->instance_offset % layout.alignment != 0)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT;
	if (inputs->instance_count > facts->ray_query_max_instances)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT;
	if (!crgpu___rq_fits(instances.size, inputs->instance_offset, inputs->instance_count, layout.size, layout.size))
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE;
	if (inputs->bottom_level_count > 0 && !inputs->bottom_levels)
		return CR_RESULT_NULL_DESC;
	for (uint32_t i = 0; i < inputs->bottom_level_count; ++i) {
		const crgpu_acceleration_structure bottom = inputs->bottom_levels[i];
		if (crgpu___rq_invalid(bottom, function, "inputs->bottom_levels[i]"))
			return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
		if (crgpu___as_state(bottom)->level != CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM)
			return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
	}
	return CR_SUCCESS;
}

// The inputs' checks after their base, for [function]'s stale message.
static CR_RESULT crgpu___rq_check_inputs(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_inputs *inputs,
    const char *function) {
	if (inputs->level != CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM && inputs->level != CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (inputs->flags & ~(CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS)CRGPU___RQ_KNOWN_BUILD_FLAGS)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if ((inputs->flags & CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_TRACE) &&
	    (inputs->flags & CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD))
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (inputs->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM)
		return crgpu___rq_check_bottom(facts, inputs);
	return crgpu___rq_check_top(facts, inputs, function);
}

CR_RESULT crgpu___internal_check_acceleration_structure_inputs(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_inputs *inputs) {
	return crgpu___rq_check_inputs(facts, inputs, "crgpu_device_get_acceleration_structure_build_sizes");
}

CR_RESULT crgpu___internal_check_acceleration_structure_list(CRGPU_COMMAND_LIST_TYPE type, bool rendering) {
	// Direct and compute queues build on every API; a copy queue builds on
	// none of the three's portable subset (Metal has no queue kinds, D3D12
	// and Vulkan no builds there), and a bundle records no build.
	if (type != CRGPU_COMMAND_LIST_TYPE_DIRECT && type != CRGPU_COMMAND_LIST_TYPE_COMPUTE)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE;
	if (rendering)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING;
	return CR_SUCCESS;
}

// The arguments' 12 bytes, as every backend's API reads them.
static_assert(sizeof(crgpu_dispatch_indirect_args) == 12, "crgpu_dispatch_indirect_args is the APIs' 12 bytes");
static_assert(offsetof(crgpu_dispatch_indirect_args, group_count_x) == 0, "group_count_x at 0");
static_assert(offsetof(crgpu_dispatch_indirect_args, group_count_y) == 4, "group_count_y at 4");
static_assert(offsetof(crgpu_dispatch_indirect_args, group_count_z) == 8, "group_count_z at 8");

CR_RESULT crgpu___internal_check_dispatch_indirect(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    const crgpu_buffer_desc *buffer,
    uint64_t offset) {
	// Direct and compute queues dispatch on every API; a copy queue on none,
	// and a bundle records no dispatch here.
	if (type != CRGPU_COMMAND_LIST_TYPE_DIRECT && type != CRGPU_COMMAND_LIST_TYPE_COMPUTE)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	if (rendering)
		return CR_RESULT_GPU_COMMAND_INSIDE_RENDERING;
	if (!bound->compute)
		return CR_RESULT_GPU_NO_COMPUTE_PIPELINE;
	if (!(buffer->usage & CRGPU_BUFFER_USAGE_INDIRECT))
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
	if (offset % 4 != 0)
		return CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT;
	// offset past the size: stops there, so the subtraction can't wrap.
	if (offset > buffer->size || buffer->size - offset < sizeof(crgpu_dispatch_indirect_args))
		return CR_RESULT_GPU_INDIRECT_RANGE;
	return CR_SUCCESS;
}

// The record is the 4 bytes crgpushared.h says, read by every draw.
static_assert(sizeof(crgpu___bound_state) == 4, "crgpu___bound_state is 4 bytes");
// The indirect draws' entries, as every backend's API reads them.
static_assert(sizeof(crgpu_draw_indirect_args) == 16, "crgpu_draw_indirect_args is the APIs' 16 bytes");
static_assert(sizeof(crgpu_draw_indexed_indirect_args) == 20, "crgpu_draw_indexed_indirect_args is the APIs' 20 bytes");

CR_RESULT crgpu___internal_check_draw(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    bool indexed) {
	// A direct list draws inside a pass, a bundle in the pass it is executed
	// in; a copy or compute list never.
	if (type != CRGPU_COMMAND_LIST_TYPE_DIRECT && type != CRGPU_COMMAND_LIST_TYPE_BUNDLE)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	if (type == CRGPU_COMMAND_LIST_TYPE_DIRECT && !rendering)
		return CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING;
	if (bound->graphics == CRGPU___BOUND_NONE)
		return CR_RESULT_GPU_NO_GRAPHICS_PIPELINE;
	if (bound->graphics != CRGPU___BOUND_VERTEX)
		return CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND;
	if (indexed && !bound->index_buffer)
		return CR_RESULT_GPU_NO_INDEX_BUFFER;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_draw_indirect(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    bool indexed,
    const crgpu_buffer_desc *buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride,
    uint32_t entry_size,
    uint32_t max_draw_count) {
	const CR_RESULT drawn = crgpu___internal_check_draw(type, rendering, bound, indexed);
	if (drawn != CR_SUCCESS)
		return drawn;
	if (!(buffer->usage & CRGPU_BUFFER_USAGE_INDIRECT))
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
	if (offset % 4 != 0)
		return CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT;
	// At any count: Metal's loop and D3D12's signature read the stride
	// whatever the count, where Vulkan checks it only above 1.
	if (stride % 4 != 0 || stride < entry_size)
		return CR_RESULT_GPU_INDIRECT_STRIDE;
	if (draw_count > max_draw_count)
		return CR_RESULT_GPU_INDIRECT_DRAW_COUNT;
	if (draw_count == 0)
		return CR_SUCCESS;
	// offset past the size: stops there, so the subtraction can't wrap. The
	// bytes needed fit 64 bits: (2^32 - 1) squared plus an entry.
	const uint64_t needed = (uint64_t)(draw_count - 1) * stride + entry_size;
	if (offset > buffer->size || buffer->size - offset < needed)
		return CR_RESULT_GPU_INDIRECT_RANGE;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_draw_indirect_count(
    CRGPU_COMMAND_LIST_TYPE type,
    bool counted,
    bool rendering,
    const crgpu___bound_state *bound,
    bool indexed,
    const crgpu_buffer_desc *buffer,
    uint64_t offset,
    const crgpu_buffer_desc *count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride,
    uint32_t entry_size,
    uint32_t max_allowed) {
	// The type before the feature: a copy or compute list never draws,
	// whatever the device has.
	if (type != CRGPU_COMMAND_LIST_TYPE_DIRECT && type != CRGPU_COMMAND_LIST_TYPE_BUNDLE)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	if (!counted)
		return CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED;
	const CR_RESULT drawn = crgpu___internal_check_draw(type, rendering, bound, indexed);
	if (drawn != CR_SUCCESS)
		return drawn;
	// Both buffers' usage, then both offsets: the same code for either.
	if (!(buffer->usage & CRGPU_BUFFER_USAGE_INDIRECT) || !(count_buffer->usage & CRGPU_BUFFER_USAGE_INDIRECT))
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
	if (offset % 4 != 0 || count_offset % 4 != 0)
		return CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT;
	// At any maximum, as the plain indirect draws.
	if (stride % 4 != 0 || stride < entry_size)
		return CR_RESULT_GPU_INDIRECT_STRIDE;
	if (max_draw_count > max_allowed)
		return CR_RESULT_GPU_INDIRECT_DRAW_COUNT;
	// Each offset past its size: stops there, so the subtraction can't wrap.
	// The entries' bytes fit 64 bits: (2^32 - 1) squared plus an entry.
	if (max_draw_count != 0) {
		const uint64_t needed = (uint64_t)(max_draw_count - 1) * stride + entry_size;
		if (offset > buffer->size || buffer->size - offset < needed)
			return CR_RESULT_GPU_INDIRECT_RANGE;
	}
	if (count_offset > count_buffer->size || count_buffer->size - count_offset < sizeof(uint32_t))
		return CR_RESULT_GPU_INDIRECT_RANGE;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_memory_budget(
    CRGPU_FEATURES features,
    const CRGPU_MEMORY_BUDGET *out_budget) {
	if (!out_budget)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	const CR_RESULT base_result = cr_struct_out_check(&out_budget->base, CR_STRUCT_TYPE_GPU_MEMORY_BUDGET);
	if (base_result != CR_SUCCESS)
		return base_result;
	if (!(features & CRGPU_FEATURE_MEMORY_BUDGET))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	return CR_SUCCESS;
}

void crgpu___internal_put_memory_budget(
    CRGPU_MEMORY_BUDGET *out_budget,
    const CRGPU_MEMORY_BUDGET *read) {
	out_budget->local_budget     = read->local_budget;
	out_budget->local_usage      = read->local_usage;
	out_budget->non_local_budget = read->non_local_budget;
	out_budget->non_local_usage  = read->non_local_usage;
}

CR_RESULT crgpu___internal_check_dispatch(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z) {
	if (type != CRGPU_COMMAND_LIST_TYPE_DIRECT && type != CRGPU_COMMAND_LIST_TYPE_COMPUTE)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	if (rendering)
		return CR_RESULT_GPU_COMMAND_INSIDE_RENDERING;
	if (!bound->compute)
		return CR_RESULT_GPU_NO_COMPUTE_PIPELINE;
	if (group_count_x > CRGPU___MAX_DISPATCH_GROUPS || group_count_y > CRGPU___MAX_DISPATCH_GROUPS ||
	    group_count_z > CRGPU___MAX_DISPATCH_GROUPS)
		return CR_RESULT_GPU_DISPATCH_GROUP_COUNT;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_dispatch_mesh(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z) {
	// Only a direct list's pass draws a mesh: Metal has no bundles, and a
	// mesh dispatch is no bundle's command here.
	if (type != CRGPU_COMMAND_LIST_TYPE_DIRECT)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	if (!rendering)
		return CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING;
	if (bound->graphics == CRGPU___BOUND_NONE)
		return CR_RESULT_GPU_NO_GRAPHICS_PIPELINE;
	if (bound->graphics != CRGPU___BOUND_MESH)
		return CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND;
	// The product in 64 bits: three counts of 65535 overflow 32.
	if (group_count_x > CRGPU___MAX_DISPATCH_GROUPS || group_count_y > CRGPU___MAX_DISPATCH_GROUPS ||
	    group_count_z > CRGPU___MAX_DISPATCH_GROUPS ||
	    (uint64_t)group_count_x * group_count_y * group_count_z > CRGPU___MAX_MESH_GROUPS)
		return CR_RESULT_GPU_DISPATCH_GROUP_COUNT;
	return CR_SUCCESS;
}

// A bound range's buffer: NULL, destroyed (Debug), its usage, a size of 0
// and the range past its end, in that order; NULL if it passes.
static const char *crgpu___check_bound_range(
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    CRGPU_BUFFER_USAGE usage,
    const char *function,
    const char *param) {
	if (!buffer)
		return "the buffer is NULL";
	if (CR_STALE(buffer, function, param))
		return "the buffer was destroyed";
	crgpu_buffer_desc desc;
	if (crgpu_buffer_get_desc(buffer, &desc) != CR_SUCCESS)
		return "the buffer's desc can't be read";
	if (!(desc.usage & usage))
		return usage == CRGPU_BUFFER_USAGE_VERTEX ? "the buffer wasn't created with CRGPU_BUFFER_USAGE_VERTEX"
		                                          : "the buffer wasn't created with CRGPU_BUFFER_USAGE_INDEX";
	if (size == 0)
		return "the size is 0";
	// offset past the size: stops there, so the subtraction can't wrap.
	if (offset > desc.size || desc.size - offset < size)
		return "offset + size is past the buffer's end";
	return NULL;
}

const char *crgpu___internal_check_vertex_buffer_bindings(
    uint32_t start_slot,
    uint32_t binding_count,
    const crgpu_vertex_buffer_binding *bindings) {
	if (!bindings)
		return "bindings is NULL";
	if (binding_count == 0)
		return "binding_count is 0";
	// start_slot past the slots: stops there, so the subtraction can't wrap.
	if (start_slot > CRGPU_MAX_VERTEX_BINDINGS || CRGPU_MAX_VERTEX_BINDINGS - start_slot < binding_count)
		return "start_slot + binding_count is past CRGPU_MAX_VERTEX_BINDINGS";
	for (uint32_t i = 0; i < binding_count; ++i) {
		const char *refused = crgpu___check_bound_range(
		    bindings[i].buffer,
		    bindings[i].offset,
		    bindings[i].size,
		    CRGPU_BUFFER_USAGE_VERTEX,
		    "crgpu_command_list_set_vertex_buffers",
		    "bindings[].buffer");
		if (refused)
			return refused;
	}
	return NULL;
}

const char *crgpu___internal_check_index_buffer_binding(
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    CRGPU_FORMAT format) {
	if (!buffer)
		return "the buffer is NULL";
	if (CR_STALE(buffer, "crgpu_command_list_set_index_buffer", "buffer"))
		return "the buffer was destroyed";
	crgpu_buffer_desc desc;
	if (crgpu_buffer_get_desc(buffer, &desc) != CR_SUCCESS)
		return "the buffer's desc can't be read";
	if (!(desc.usage & CRGPU_BUFFER_USAGE_INDEX))
		return "the buffer wasn't created with CRGPU_BUFFER_USAGE_INDEX";
	if (format != CRGPU_FORMAT_R16_UINT && format != CRGPU_FORMAT_R32_UINT)
		return "format is not CRGPU_FORMAT_R16_UINT or CRGPU_FORMAT_R32_UINT";
	if (offset % (format == CRGPU_FORMAT_R16_UINT ? 2u : 4u) != 0)
		return "offset is not a multiple of the index size";
	if (size == 0)
		return "the size is 0";
	if (offset > desc.size || desc.size - offset < size)
		return "offset + size is past the buffer's end";
	return NULL;
}

// Whether [state]'s last build has exactly [inputs]' layout: what an update
// must keep, compared value by value.
static bool crgpu___rq_same_layout(const crgpu___acceleration_structure_state *state, const crgpu_acceleration_structure_inputs *inputs) {
	if (state->build_flags != inputs->flags)
		return false;
	if (inputs->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP)
		return state->instance_count == inputs->instance_count;
	if (state->geometries.count != inputs->geometry_count)
		return false;
	for (uint32_t i = 0; i < inputs->geometry_count; ++i) {
		const crgpu___geometry_layout *kept           = &state->geometries.data[i];
		const crgpu_acceleration_structure_geometry *g = &inputs->geometries[i];
		if (kept->kind != g->kind || kept->flags != g->flags || kept->data_count != g->data_count || kept->index_format != g->index_format ||
		    kept->index_count != g->index_count)
			return false;
	}
	return true;
}

// Whether a structure's layout is kept: a bottom level whose build allows
// updates (only an update compares it).
static bool crgpu___rq_keeps_layout(CRGPU_ACCELERATION_STRUCTURE_LEVEL level, CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS flags) {
	return level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM && (flags & CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE);
}

CR_RESULT crgpu___internal_reserve_build_layout(
    crgpu_acceleration_structure destination,
    const crgpu_acceleration_structure_inputs *inputs) {
	if (!crgpu___rq_keeps_layout(inputs->level, inputs->flags))
		return CR_SUCCESS;
	crgpu___acceleration_structure_state *state = crgpu___as_state(destination);
	return eq_array_reserve(&state->geometries, inputs->geometry_count) == EQ_SUCCESS ? CR_SUCCESS : CR_RESULT_OUT_OF_MEMORY;
}

CR_RESULT crgpu___internal_check_build_head(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_build *build) {
	const CR_RESULT base_sr = cr_struct_check(&build->base, CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BUILD);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (build->mode != CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD && build->mode != CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (!build->inputs)
		return CR_RESULT_NULL_DESC;
	const CR_RESULT inputs_base_sr = cr_struct_check(&build->inputs->base, CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_INPUTS);
	if (inputs_base_sr != CR_SUCCESS)
		return inputs_base_sr;
	return crgpu___rq_check_inputs(facts, build->inputs, "crgpu_command_list_build_acceleration_structures");
}

CR_RESULT crgpu___internal_check_build_tail(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_build *build,
    const crgpu_acceleration_structure_sizes *sizes) {
	static const char function[]                       = "crgpu_command_list_build_acceleration_structures";
	const crgpu_acceleration_structure_inputs *inputs = build->inputs;
	if (build->mode == CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD) {
		if (build->source)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
	} else {
		if (crgpu___rq_invalid(build->source, function, "builds[i].source"))
			return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
		const crgpu___acceleration_structure_state *source = crgpu___as_state(build->source);
		if (source->level != inputs->level)
			return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
		if (!source->built || !(source->build_flags & CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE) ||
		    !crgpu___rq_same_layout(source, inputs))
			return CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED;
	}
	if (crgpu___rq_invalid(build->destination, function, "builds[i].destination"))
		return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
	const crgpu___acceleration_structure_state *destination = crgpu___as_state(build->destination);
	if (destination->level != inputs->level)
		return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
	if (destination->size < sizes->storage_size)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_TOO_SMALL;
	if (inputs->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP && inputs->bottom_level_count > destination->max_bottom_levels)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT;

	crgpu_buffer_desc scratch;
	const CR_RESULT scratch_sr = crgpu___rq_buffer_desc(build->scratch, &scratch);
	if (scratch_sr != CR_SUCCESS)
		return scratch_sr;
	if (!(scratch.usage & CRGPU_BUFFER_USAGE_STORAGE))
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
	uint64_t address = 0;
	const CR_RESULT address_sr = crgpu_buffer_get_gpu_address(build->scratch, &address);
	if (address_sr != CR_SUCCESS)
		return address_sr;
	// The alignment is a power of two, so the sum's low bits are right
	// even where it wraps.
	if (((address + build->scratch_offset) & (uint64_t)(facts->ray_query_scratch_offset_alignment - 1u)) != 0)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT;
	const uint64_t needed = build->mode == CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD ? sizes->build_scratch_size : sizes->update_scratch_size;
	if (!crgpu___rq_fits(scratch.size, build->scratch_offset, 1, 0, needed))
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_SCRATCH_TOO_SMALL;
	return CR_SUCCESS;
}

void crgpu___internal_record_build(const crgpu_acceleration_structure_build *build) {
	const crgpu_acceleration_structure_inputs *inputs = build->inputs;
	crgpu___acceleration_structure_state *destination  = crgpu___as_state(build->destination);
	destination->built                                  = true;
	destination->build_flags                            = inputs->flags;
	destination->instance_count = inputs->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP ? inputs->instance_count : 0;
	// Room was made by crgpu___internal_reserve_build_layout: no resize
	// below allocates.
	eq_array_clear(&destination->geometries);
	if (crgpu___rq_keeps_layout(inputs->level, inputs->flags)) {
		(void)eq_array_resize(&destination->geometries, inputs->geometry_count);
		for (uint32_t i = 0; i < inputs->geometry_count; ++i) {
			const crgpu_acceleration_structure_geometry *g = &inputs->geometries[i];
			crgpu___geometry_layout *kept                  = &destination->geometries.data[i];
			kept->kind                                       = g->kind;
			kept->flags                                      = g->flags;
			kept->data_count                                 = g->data_count;
			kept->index_format                               = g->index_format;
			kept->index_count                                = g->index_count;
		}
	}
	if (inputs->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP) {
		// Checked against max_bottom_levels: the list made with the
		// structure holds it.
		if (inputs->bottom_level_count > 0)
			memcpy(destination->bottom_levels, inputs->bottom_levels, sizeof(crgpu_acceleration_structure) * inputs->bottom_level_count);
		destination->bottom_level_count = inputs->bottom_level_count;
	}
}

CR_RESULT crgpu___internal_check_copy(
    crgpu_acceleration_structure source,
    crgpu_acceleration_structure destination,
    CRGPU_ACCELERATION_STRUCTURE_COPY_MODE mode) {
	static const char function[] = "crgpu_command_list_copy_acceleration_structure";
	if (crgpu___rq_invalid(source, function, "source"))
		return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
	const crgpu___acceleration_structure_state *from = crgpu___as_state(source);
	if (!from->built)
		return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
	if (crgpu___rq_invalid(destination, function, "destination"))
		return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
	const crgpu___acceleration_structure_state *to = crgpu___as_state(destination);
	if (destination == source || to->level != from->level)
		return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
	if (mode != CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE && mode != CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (mode == CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT && !(from->build_flags & CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_COMPACTION))
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMPACTION_REFUSED;
	if (mode == CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE && to->size < from->size)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_TOO_SMALL;
	if (from->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP && from->bottom_level_count > to->max_bottom_levels)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT;
	// Room for the source's layout, the last thing that can fail.
	crgpu___acceleration_structure_state *grown = crgpu___as_state(destination);
	if (eq_array_reserve(&grown->geometries, from->geometries.count) != EQ_SUCCESS)
		return CR_RESULT_OUT_OF_MEMORY;
	return CR_SUCCESS;
}

void crgpu___internal_record_copy(crgpu_acceleration_structure source, crgpu_acceleration_structure destination) {
	const crgpu___acceleration_structure_state *from = crgpu___as_state(source);
	crgpu___acceleration_structure_state *to         = crgpu___as_state(destination);
	to->built                                          = true;
	to->build_flags                                    = from->build_flags;
	to->instance_count                                 = from->instance_count;
	// Room was made by crgpu___internal_check_copy.
	eq_array_clear(&to->geometries);
	if (from->geometries.count > 0)
		(void)eq_array_append(&to->geometries, from->geometries.data, from->geometries.count);
	if (from->level == CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP) {
		if (from->bottom_level_count > 0)
			memcpy(to->bottom_levels, from->bottom_levels, sizeof(crgpu_acceleration_structure) * from->bottom_level_count);
		to->bottom_level_count = from->bottom_level_count;
	}
}

CR_RESULT crgpu___internal_check_compacted_sizes(
    const crgpu_acceleration_structure *structures,
    uint32_t count,
    crgpu_buffer buffer,
    uint64_t offset) {
	if (!structures)
		return CR_RESULT_NULL_DESC;
	if (count == 0)
		return CR_RESULT_ZERO_SIZE;
	for (uint32_t i = 0; i < count; ++i) {
		if (crgpu___rq_invalid(structures[i], "crgpu_command_list_write_acceleration_structure_compacted_sizes", "structures[i]"))
			return CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE;
		const crgpu___acceleration_structure_state *state = crgpu___as_state(structures[i]);
		if (!state->allow_compaction || !state->built || !(state->build_flags & CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_COMPACTION))
			return CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMPACTION_REFUSED;
	}
	crgpu_buffer_desc desc;
	const CR_RESULT buffer_sr = crgpu___rq_buffer_desc(buffer, &desc);
	if (buffer_sr != CR_SUCCESS)
		return buffer_sr;
	const CRGPU_BUFFER_USAGE needed = CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_DST;
	if ((desc.usage & needed) != needed)
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
	if (offset % 8 != 0)
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT;
	if (!crgpu___rq_fits(desc.size, offset, count, 8, 8))
		return CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE;
	return CR_SUCCESS;
}

bool crgpu___internal_check_acceleration_structure_barriers(
    const crgpu_acceleration_structure_barrier *barriers,
    uint32_t count) {
	if (count == 0 || !barriers)
		return false;
	for (uint32_t i = 0; i < count; ++i) {
		const crgpu_acceleration_structure_barrier *b = &barriers[i];
		if (cr_struct_check(&b->base, CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BARRIER) != CR_SUCCESS)
			return false;
		if (crgpu___rq_invalid(b->structure, "crgpu_command_list_acceleration_structure_barrier", "barriers[i].structure"))
			return false;
		if (b->access_before > CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE || b->access_after > CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE)
			return false;
	}
	return true;
}

CR_RESULT crgpu___internal_write_instances(
    crgpu_acceleration_structure_instance_layout layout,
    const crgpu_acceleration_structure_instance *instances,
    uint32_t count,
    void *out_bytes) {
	if (!instances)
		return CR_RESULT_NULL_DESC;
	if (count == 0)
		return CR_RESULT_ZERO_SIZE;
	if (!out_bytes)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	for (uint32_t i = 0; i < count; ++i) {
		const crgpu_acceleration_structure_instance *instance = &instances[i];
		if (instance->user_index >= CRGPU___RQ_INDEX_LIMIT || instance->table_offset >= CRGPU___RQ_INDEX_LIMIT)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		if (instance->flags & ~(CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FLAGS)CRGPU___RQ_KNOWN_INSTANCE_FLAGS)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		if ((instance->flags & CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_OPAQUE) &&
		    (instance->flags & CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_NON_OPAQUE))
			return CR_RESULT_DESC_INVALID_PARAMETERS;
	}

	// One pass over the whole array. The flags' bits are the same in all
	// three APIs (Vulkan's VkGeometryInstanceFlagBitsKHR, D3D12's
	// D3D12_RAYTRACING_INSTANCE_FLAGS, Metal's
	// MTLAccelerationStructureInstanceOptions), so they are written as they
	// are. Bytes are copied, not stored through a cast, so out_bytes may be
	// any memory.
	uint8_t *out = (uint8_t *)out_bytes;
	for (uint32_t i = 0; i < count; ++i, out += layout.size) {
		const crgpu_acceleration_structure_instance *instance = &instances[i];
		switch (layout.kind) {
		case CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_ROW_MAJOR_64: {
			// VkAccelerationStructureInstanceKHR / D3D12_RAYTRACING_INSTANCE_DESC:
			// the 3x4 rows as they are, then two words whose low 24 bits are
			// the index (or table offset) and high 8 the mask (or flags).
			const uint32_t index_and_mask  = instance->user_index | ((uint32_t)instance->mask << 24);
			const uint32_t offset_and_flags = instance->table_offset | ((uint32_t)instance->flags << 24);
			memcpy(out, instance->transform, 48);
			memcpy(out + 48, &index_and_mask, 4);
			memcpy(out + 52, &offset_and_flags, 4);
			memcpy(out + 56, &instance->bottom_level_reference, 8);
			break;
		}
		case CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_COLUMN_MAJOR_72: {
			// MTLIndirectAccelerationStructureInstanceDescriptor: a packed
			// 4x3, four columns of three floats, then options, mask, the
			// intersection function table offset, the user ID and the
			// resource ID.
			float columns[12];
			for (uint32_t c = 0; c < 4; ++c)
				for (uint32_t r = 0; r < 3; ++r)
					columns[c * 3 + r] = instance->transform[r * 4 + c];
			const uint32_t words[4] = {instance->flags, instance->mask, instance->table_offset, instance->user_index};
			memcpy(out, columns, 48);
			memcpy(out + 48, words, 16);
			memcpy(out + 64, &instance->bottom_level_reference, 8);
			break;
		}
		default:
			break;
		}
	}
	return CR_SUCCESS;
}

bool crgpu___internal_check_acceleration_structure_writes(
    CRGPU_FEATURES features,
    const crgpu_write_descriptor_set *writes,
    uint32_t write_count) {
	for (uint32_t i = 0; i < write_count; ++i) {
		const crgpu_write_descriptor_set *write = &writes[i];
		if (write->descriptor_type != CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE)
			continue;
		if (!(features & CRGPU_FEATURE_RAY_QUERY))
			return false;
		if (!write->acceleration_structures)
			return false;
		for (uint32_t k = 0; k < write->descriptor_count; ++k) {
			const crgpu_acceleration_structure structure = write->acceleration_structures[k];
			if (crgpu___rq_invalid(structure, "crgpu_device_update_descriptor_sets", "writes[i].acceleration_structures[k]"))
				return false;
			if (crgpu___as_state(structure)->level != CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP)
				return false;
		}
	}
	return true;
}

#endif // CRGPU_EXT_RAY_QUERY

// ---------------------------------------------------------------------------
// Live objects (debug builds)
// ---------------------------------------------------------------------------

#if _DEBUG
static const char *crgpu___object_kind_name(CRGPU___OBJECT_KIND kind) {
	switch (kind) {
	case CRGPU___OBJECT_BUFFER:
		return "buffer";
	case CRGPU___OBJECT_BUFFER_VIEW:
		return "buffer view";
	case CRGPU___OBJECT_IMAGE:
		return "image";
	case CRGPU___OBJECT_IMAGE_VIEW:
		return "image view";
	case CRGPU___OBJECT_SAMPLER:
		return "sampler";
	case CRGPU___OBJECT_HEAP:
		return "heap";
	case CRGPU___OBJECT_SHADER_MODULE:
		return "shader module";
	case CRGPU___OBJECT_SHADER_PIPELINE:
		return "shader pipeline";
	case CRGPU___OBJECT_COMPUTE_PIPELINE:
		return "compute pipeline";
	case CRGPU___OBJECT_DESCRIPTOR_SET_LAYOUT:
		return "descriptor set layout";
	case CRGPU___OBJECT_DESCRIPTOR_POOL:
		return "descriptor pool";
	case CRGPU___OBJECT_COMMAND_ALLOCATOR:
		return "command allocator";
	case CRGPU___OBJECT_COMMAND_LIST:
		return "command list";
	case CRGPU___OBJECT_FENCE:
		return "fence";
	case CRGPU___OBJECT_SWAP_CHAIN:
		return "swap chain";
	case CRGPU___OBJECT_TIMESTAMP_SET:
		return "timestamp set";
	case CRGPU___OBJECT_ACCELERATION_STRUCTURE:
		return "acceleration structure";
	default:
		return "object";
	}
}

bool crgpu___internal_live_init(crgpu___live_objects *live) {
	memset(live->counts, 0, sizeof(live->counts));
	return cr_mutex_init(&live->lock);
}

void crgpu___internal_live_destroy(crgpu___live_objects *live) {
	cr_mutex_destroy(&live->lock);
}

void crgpu___internal_live_add(crgpu___live_objects *live, CRGPU___OBJECT_KIND kind) {
	cr_mutex_lock(&live->lock);
	++live->counts[kind];
	cr_mutex_unlock(&live->lock);
}

void crgpu___internal_live_remove(crgpu___live_objects *live, CRGPU___OBJECT_KIND kind) {
	cr_mutex_lock(&live->lock);
	assert(live->counts[kind] > 0 && "crgpu: an object was destroyed that its device never counted");
	if (live->counts[kind] > 0)
		--live->counts[kind];
	cr_mutex_unlock(&live->lock);
}

void crgpu___internal_live_check_none(crgpu___live_objects *live, const char *device_name) {
	cr_mutex_lock(&live->lock);
	uint64_t total = 0;
	for (int kind = 0; kind < CRGPU___OBJECT_KIND_COUNT; ++kind)
		total += live->counts[kind];
	if (total > 0) {
		printf("crgpu: device \"%s\" destroyed with", device_name ? device_name : "");
		bool first = true;
		for (int kind = 0; kind < CRGPU___OBJECT_KIND_COUNT; ++kind) {
			if (live->counts[kind] == 0)
				continue;
			printf("%s %llu %s%s", first ? "" : ",", (unsigned long long)live->counts[kind],
			    crgpu___object_kind_name((CRGPU___OBJECT_KIND)kind), live->counts[kind] == 1 ? "" : "s");
			first = false;
		}
		printf(" alive\n");
	}
	cr_mutex_unlock(&live->lock);
	assert(total == 0 && "crgpu: a device was destroyed with objects made from it still alive");
}
#endif

#if __cplusplus
}
#endif

CR_RESULT crgpu___internal_check_image_size(
    const CRGPU_ADAPTER_PROPERTIES *limits,
    const crgpu_image_desc *desc) {
	if (desc->type == CRGPU_IMAGE_TYPE_1D && desc->width > limits->max_image_width_1d)
		return CR_RESULT_GPU_IMAGE_TOO_LARGE;
	if (desc->type == CRGPU_IMAGE_TYPE_2D && !desc->cube_capable &&
	    (desc->width > limits->max_image_size_2d || desc->height > limits->max_image_size_2d))
		return CR_RESULT_GPU_IMAGE_TOO_LARGE;
	if (desc->type == CRGPU_IMAGE_TYPE_3D &&
	    (desc->width > limits->max_image_size_3d || desc->height > limits->max_image_size_3d || desc->depth > limits->max_image_size_3d))
		return CR_RESULT_GPU_IMAGE_TOO_LARGE;
	if (desc->type == CRGPU_IMAGE_TYPE_2D && desc->cube_capable && desc->width > limits->max_image_size_cube)
		return CR_RESULT_GPU_IMAGE_TOO_LARGE;
	if (desc->array_layers > limits->max_image_array_layers)
		return CR_RESULT_GPU_IMAGE_TOO_LARGE;
	return CR_SUCCESS;
}

CR_RESULT crgpu___internal_check_image_block(
    CRGPU_FEATURES features,
    const crgpu_image_desc *desc) {
	const crgpu___texel_block block = crgpu___internal_texel_block(desc->format);
	if (block.family == CRGPU___BLOCK_FAMILY_NONE)
		return CR_SUCCESS;
	const CRGPU_FEATURES needed = block.family == CRGPU___BLOCK_FAMILY_BC ? CRGPU_FEATURE_TEXTURE_COMPRESSION_BC : CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR;
	if (!(features & needed))
		return CR_RESULT_GPU_FEATURE_NOT_SUPPORTED;
	// Sampled and copied only: no API renders to a block format or writes
	// one from a shader.
	const CRGPU_IMAGE_USAGE allowed = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_SRC | CRGPU_IMAGE_USAGE_TRANSFER_DST;
	if (desc->usage & ~allowed)
		return CR_RESULT_GPU_INVALID_IMAGE_USAGE;
	// 2D only (arrays and cubes are 2D images): D3D12 has no 1D BC texture,
	// and a 3D one of 2D blocks needs a feature of its own elsewhere.
	if (desc->type != CRGPU_IMAGE_TYPE_2D)
		return CR_RESULT_GPU_INVALID_IMAGE_TYPE;
	// Level 0 a whole number of blocks, on every backend (WebGPU's rule, and
	// D3D12's for BC); smaller levels are whatever the halving gives.
	if (desc->width % block.width != 0 || desc->height % block.height != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	return CR_SUCCESS;
}

// a * b and a + b, held at UINT64_MAX where they would wrap: a layout that
// large lies past any buffer, which is the check that then refuses it.
static uint64_t crgpu___saturating_mul(
    uint64_t a,
    uint64_t b) {
	if (a != 0 && b > UINT64_MAX / a)
		return UINT64_MAX;
	return a * b;
}

static uint64_t crgpu___saturating_add(
    uint64_t a,
    uint64_t b) {
	return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

// A level's size from its image's size: halved per level, never below 1.
static uint32_t crgpu___level_size(
    uint32_t size,
    uint32_t mip_level) {
	const uint32_t level = mip_level < 32 ? size >> mip_level : 0;
	return level ? level : 1;
}

CR_RESULT crgpu___internal_check_buffer_image_copy(
    const crgpu_image_desc *image,
    const crgpu_buffer_desc *buffer,
    bool to_image,
    uint64_t offset_alignment,
    uint64_t row_pitch_alignment,
    const crgpu_image_buffer_copy_desc *desc,
    crgpu___copy_layout *out_layout) {
	const crgpu___texel_block block = crgpu___internal_texel_block(image->format);
	if (block.bytes == 0)
		return CR_RESULT_GPU_INVALID_FORMAT;
	// The usages, in parameter order: the source's, then the destination's.
	if (to_image && !(buffer->usage & CRGPU_BUFFER_USAGE_TRANSFER_SRC))
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;
	if (!to_image && !(image->usage & CRGPU_IMAGE_USAGE_TRANSFER_SRC))
		return CR_RESULT_GPU_INVALID_IMAGE_USAGE;
	if (to_image && !(image->usage & CRGPU_IMAGE_USAGE_TRANSFER_DST))
		return CR_RESULT_GPU_INVALID_IMAGE_USAGE;
	if (!to_image && !(buffer->usage & CRGPU_BUFFER_USAGE_TRANSFER_DST))
		return CR_RESULT_GPU_INVALID_BUFFER_USAGE;

	// The region within the image.
	if (desc->mip_level >= image->mip_levels)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->array_layer_count == 0 || (uint64_t)desc->base_array_layer + desc->array_layer_count > image->array_layers)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->width == 0 || desc->height == 0 || desc->depth == 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	const uint32_t level_width  = crgpu___level_size(image->width, desc->mip_level);
	const uint32_t level_height = crgpu___level_size(image->height, desc->mip_level);
	const uint32_t level_depth  = image->type == CRGPU_IMAGE_TYPE_3D ? crgpu___level_size(image->depth, desc->mip_level) : 1;
	if ((uint64_t)desc->image_x + desc->width > level_width || (uint64_t)desc->image_y + desc->height > level_height ||
	    (uint64_t)desc->image_z + desc->depth > level_depth)
		return CR_RESULT_DESC_INVALID_PARAMETERS;

	// The block's rules: the offset whole blocks, the size whole blocks or
	// to the level's edge, the buffer's row length and image height whole
	// blocks.
	if (desc->image_x % block.width != 0 || desc->image_y % block.height != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->width % block.width != 0 && desc->image_x + desc->width != level_width)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->height % block.height != 0 && desc->image_y + desc->height != level_height)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->buffer_row_length % block.width != 0 || desc->buffer_image_height % block.height != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;

	// The buffer's rows and images against the region (card S52), in
	// blocks: rows or images that overlap reach no API, and a 3D copy's
	// slices follow each other with no rows between them, the one layout
	// D3D12, which has no slice pitch, lays out as Vulkan and Metal do. A
	// block taller than one texel is 2D only, so the last comparison is in
	// texels and rows of blocks at once.
	const uint32_t blocks_wide = (uint32_t)(((uint64_t)desc->width + block.width - 1) / block.width);
	const uint32_t blocks_high = (uint32_t)(((uint64_t)desc->height + block.height - 1) / block.height);
	if (desc->buffer_row_length != 0 && desc->buffer_row_length / block.width < blocks_wide)
		return CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT;
	if (desc->buffer_image_height != 0 && desc->buffer_image_height / block.height < blocks_high)
		return CR_RESULT_GPU_COPY_IMAGE_HEIGHT_TOO_SHORT;
	if (desc->depth > 1 && desc->buffer_image_height > desc->height)
		return CR_RESULT_GPU_COPY_SLICE_PITCH_NOT_SUPPORTED;

	if (desc->buffer_offset % offset_alignment != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;

	// The buffer's layout, in rows of blocks.
	const uint32_t row_length   = desc->buffer_row_length ? desc->buffer_row_length : desc->width;
	const uint32_t image_height = desc->buffer_image_height ? desc->buffer_image_height : desc->height;
	const uint64_t row_pitch    = ((uint64_t)row_length + block.width - 1) / block.width * block.bytes;
	if (row_pitch % row_pitch_alignment != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	// Vulkan's bound (VUID-vkCmdCopyBufferToImage-bufferRowLength-09108),
	// and D3D12's footprint holds the pitch in a UINT (card S52, Q3).
	if (row_pitch > INT32_MAX)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	const uint64_t image_rows  = ((uint64_t)image_height + block.height - 1) / block.height;
	const uint64_t slice_bytes = crgpu___saturating_mul(row_pitch, image_rows);
	const uint64_t layer_bytes = crgpu___saturating_mul(slice_bytes, desc->depth);
	if (desc->array_layer_count > 1 && layer_bytes % offset_alignment != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;

	// The bytes the region covers: to the end of its last row of blocks of
	// its last slice of its last layer.
	uint64_t end               = desc->buffer_offset;
	end                        = crgpu___saturating_add(end, crgpu___saturating_mul(desc->array_layer_count - 1, layer_bytes));
	end                        = crgpu___saturating_add(end, crgpu___saturating_mul(desc->depth - 1, slice_bytes));
	end                        = crgpu___saturating_add(end, crgpu___saturating_mul(blocks_high - 1, row_pitch));
	end                        = crgpu___saturating_add(end, (uint64_t)blocks_wide * block.bytes);
	if (end > buffer->size)
		return CR_RESULT_DESC_INVALID_PARAMETERS;

	out_layout->block              = block;
	out_layout->region_blocks_wide = blocks_wide;
	out_layout->region_blocks_high = blocks_high;
	out_layout->row_pitch          = row_pitch;
	out_layout->image_rows         = image_rows;
	out_layout->slice_bytes        = slice_bytes;
	out_layout->layer_bytes        = layer_bytes;
	return CR_SUCCESS;
}

void crgpu___internal_tight_copy_size(
    const crgpu_image_desc *image,
    uint32_t mip_level,
    uint64_t *out_row_pitch,
    uint64_t *out_total_size) {
	const crgpu___texel_block block = crgpu___internal_texel_block(image->format);
	uint64_t row_pitch = 0, total = 0;
	if (block.bytes != 0) {
		const uint64_t width  = crgpu___level_size(image->width, mip_level);
		const uint64_t height = crgpu___level_size(image->height, mip_level);
		const uint64_t depth  = crgpu___level_size(image->depth, mip_level);
		row_pitch             = (width + block.width - 1) / block.width * block.bytes;
		total                 = row_pitch * ((height + block.height - 1) / block.height) * depth;
	}
	if (out_row_pitch)
		*out_row_pitch = row_pitch;
	if (out_total_size)
		*out_total_size = total;
}
