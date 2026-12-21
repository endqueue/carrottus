#ifndef CRGPUSHARED_H
#define CRGPUSHARED_H

/* Internal header - never included outside carrottus/src/gpu/. What every
 * backend shares: format facts the public header doesn't expose, and the
 * checks of a call that are the same on every backend, written once so that
 * all three return the same result for the same condition. */

#include "crgpu.h"
#include "../crallocator.h"
#include "../crthread.h"

#if __cplusplus
extern "C" {
#endif

/*
 * The checks every backend's create makes of its desc, in this order, before
 * anything else: CR_RESULT_NULL_DESC, the struct base's,
 * CR_RESULT_NULL_OUTPUT_PARAMETER (and *out set to NULL from there on), then
 * the allocator's (CR_RESULT_NULL_ALLOCATOR, CR_RESULT_INVALID_ALLOCATOR).
 */
CR_RESULT crgpu___internal_check_instance_desc(
    const crgpu_instance_desc *desc,
    crgpu_instance *out_instance);

/* Which family of block compression a format is in: the creates' and the
 * pipelines' block checks, and the feature bit each family needs. */
typedef enum CRGPU___BLOCK_FAMILY {
	CRGPU___BLOCK_FAMILY_NONE = 0,
	CRGPU___BLOCK_FAMILY_BC,
	CRGPU___BLOCK_FAMILY_ASTC,
} CRGPU___BLOCK_FAMILY;

/* A format's texel block (crgpu_format_get_texel_block()): width and height
 * in texels, bytes, and its family. Plain data, 4 bytes. */
typedef struct crgpu___texel_block {
	uint8_t width;
	uint8_t height;
	uint8_t bytes;
	uint8_t family;
} crgpu___texel_block;

/* [fmt]'s texel block from crgpuformat.c's table: bytes 0 (and everything
 * else 0) for a format with none (UNKNOWN, R1_UNORM, the planar formats,
 * unnamed values). Reads only the table: any thread, any time. */
crgpu___texel_block crgpu___internal_texel_block(CRGPU_FORMAT fmt);

/* The one shader format the backend compiled in takes: SPIR-V (Vulkan),
 * DXIL (D3D12) or a .metallib (Metal). */
CRGPU_SHADER_FORMAT crgpu___internal_shader_format(void);

/* crgpu_shader_module_create()'s check of [desc]'s base, in place of
 * cr_struct_check() (card S93): CR_RESULT_STRUCT_WRONG_TYPE,
 * CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN for anything chained but a
 * crgpu_shader_module_task_desc, or one on a stage other than
 * CRGPU_SHADER_STAGE_TASK, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN for two.
 * [out_task] is the chained struct, or NULL. */
CR_RESULT crgpu___internal_shader_module_chain(
    const crgpu_shader_module_desc *desc,
    const crgpu_shader_module_task_desc **out_task);

/* The checks of crgpu_shader_module_create() every backend makes the same
 * way, in the header's order, after the device, desc, base and out_module
 * checks: CR_RESULT_GPU_INVALID_SHADER_STAGE,
 * CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED, CR_RESULT_GPU_NULL_SHADER_CODE,
 * CR_RESULT_GPU_INVALID_SHADER_CODE_ALIGNMENT,
 * CR_RESULT_GPU_NULL_ENTRY_POINT, CR_RESULT_GPU_INVALID_WORKGROUP_SIZE,
 * CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED, then a task stage's
 * (card S93) CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, CR_RESULT_NULL_DESC (no
 * [task]) and CR_RESULT_DESC_INVALID_PARAMETERS (its payload, then the
 * workgroup against [adapter]'s limits),
 * CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED and
 * CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED. What is left (whether the
 * code is its format, and has the entry point) only the backend can read.
 * [task] is crgpu___internal_shader_module_chain()'s; [features] are the
 * device's, [adapter] the facts of the adapter it was made on. */
struct crgpu___adapter_facts;
CR_RESULT crgpu___internal_check_shader_module_desc(
    const crgpu_shader_module_desc *desc,
    const crgpu_shader_module_task_desc *task,
    CRGPU_FEATURES features,
    const struct crgpu___adapter_facts *adapter);

/* The checks of crgpu_graphics_pipeline_create() on its geometry and
 * tessellation stages, its color attachments and its depth bias, in this
 * order, after the mesh check:
 * CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED,
 * CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED,
 * CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS,
 * CR_RESULT_GPU_INVALID_FORMAT (a block-compressed format as a colour
 * attachment, the depth attachment or, with a vertex module, a vertex
 * attribute, in that order),
 * CR_RESULT_GPU_DEPTH_BIAS_CLAMP_NOT_SUPPORTED,
 * CR_RESULT_GPU_INVALID_BLEND_FACTOR and CR_RESULT_GPU_INVALID_BLEND_OP (an
 * enabled attachment's, in index order and field order),
 * CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK (a mask of [color_write], NULL for
 * none, in index order; card S89),
 * CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED (the blend attachments or
 * the masks differing),
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED (an SRC1 factor without
 * CRGPU_FEATURE_DUAL_SOURCE_BLEND), CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS
 * (an SRC1 factor with more than one attachment), and last
 * CR_RESULT_GPU_INVALID_FORMAT again (card S51: an enabled blend
 * attachment, in index order, whose format lacks
 * CRGPU_FORMAT_CAPABILITY_BLEND in [adapter]). So a backend translates
 * only values of the enums. [features] are the device's, [adapter] the
 * facts of the adapter it was made on. */
CR_RESULT crgpu___internal_check_pipeline_outputs(
    const crgpu_graphics_pipeline_desc *desc,
    const crgpu_graphics_pipeline_color_write_desc *color_write,
    CRGPU_FEATURES features,
    const struct crgpu___adapter_facts *adapter);

/* crgpu_graphics_pipeline_create()'s check of [desc]'s base, in place of
 * cr_struct_check() (card A5, 0.7.0): CR_RESULT_STRUCT_WRONG_TYPE,
 * CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN for anything chained but a
 * crgpu_graphics_pipeline_stencil_desc, a
 * crgpu_graphics_pipeline_multisample_desc and a
 * crgpu_graphics_pipeline_color_write_desc (card S89),
 * CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN for two of one. Each out is the
 * chained struct, or NULL. */
CR_RESULT crgpu___internal_graphics_pipeline_chain(
    const crgpu_graphics_pipeline_desc *desc,
    const crgpu_graphics_pipeline_stencil_desc **out_stencil,
    const crgpu_graphics_pipeline_multisample_desc **out_multisample,
    const crgpu_graphics_pipeline_color_write_desc **out_color_write);

/* crgpu_graphics_pipeline_create()'s stage rule, after the out_pipeline
 * check and before the vertex-and-mesh check:
 * CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED with neither a vertex
 * nor a mesh module, or with no fragment module and a colour attachment
 * (card S89; alpha to coverage's half is the multisample check's). */
CR_RESULT crgpu___internal_check_pipeline_stages(const crgpu_graphics_pipeline_desc *desc);

/* crgpu_graphics_pipeline_create()'s task stage (card S93), after the mesh
 * check and before crgpu___internal_check_pipeline_outputs():
 * CR_RESULT_GPU_INVALID_SHADER_STAGE with a task module and no mesh module,
 * or a task module whose stage ([task_stage], read from the module by the
 * backend; ignored without one) is not CRGPU_SHADER_STAGE_TASK;
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED with a task module on a device
 * without CRGPU_FEATURE_TASK_SHADING. [features] are the device's. */
CR_RESULT crgpu___internal_check_pipeline_task(
    const crgpu_graphics_pipeline_desc *desc,
    CRGPU_SHADER_STAGE task_stage,
    CRGPU_FEATURES features);

/* The write mask of colour attachment [attachment]: [color_write]'s entry,
 * or every channel without one (card S89). [attachment] is below
 * CRGPU_MAX_COLOR_ATTACHMENTS. */
CRGPU_COLOR_WRITE_MASK crgpu___internal_color_write_mask(
    const crgpu_graphics_pipeline_color_write_desc *color_write,
    uint32_t attachment);

/* The stencil state's checks, after crgpu___internal_check_pipeline_outputs()
 * (card A5): CR_RESULT_GPU_INVALID_FORMAT ([depth_format] has no stencil),
 * then each face, front then back, its operations
 * (CR_RESULT_GPU_INVALID_STENCIL_OP) in field order before its comparison
 * (CR_RESULT_GPU_INVALID_COMPARE_OP). So a backend translates only values of
 * the enums. */
CR_RESULT crgpu___internal_check_pipeline_stencil(
    const crgpu_graphics_pipeline_stencil_desc *stencil,
    CRGPU_FORMAT depth_format);

/* Whether [fmt] is a depth format with a stencil aspect
 * (D32_FLOAT_S8X24_UINT, D24_UNORM_S8_UINT). */
bool crgpu___internal_format_has_stencil(CRGPU_FORMAT fmt);

/* What crgpu_command_list_begin_rendering()'s checks read of a view (card
 * A4): its format, its image's sample count and usage, and the image's size
 * at the view's first mip level. Each backend defines
 * crgpu___backend_view_facts() for its own views; a NULL view gives all
 * zeros. */
typedef struct crgpu___view_facts {
	CRGPU_FORMAT format;
	uint32_t sample_count;
	CRGPU_IMAGE_USAGE usage;
	uint32_t width;
	uint32_t height;
} crgpu___view_facts;
void crgpu___backend_view_facts(crgpu_image_view view, crgpu___view_facts *out);

/* crgpu_command_list_begin_rendering()'s checks of [desc] (cards A11 and
 * A4, 0.7.0), in the header's order: false if nothing is to be recorded.
 * [depth_format] is the format of the image of the depth attachment's view
 * (UNKNOWN for none); [adapter] the device's adapter's facts. [out_layout]
 * is the depth attachment's layout for the pass:
 * CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL with no
 * crgpu_rendering_depth_read_only_desc chained, else its layout.
 * [out_resolve] is the chained crgpu_rendering_resolve_desc, or NULL;
 * [out_sample_count] the attachments' one sample count (1 with none). */
struct crgpu___adapter_facts;
bool crgpu___internal_check_rendering_begin(
    const crgpu_rendering_begin_desc *desc,
    CRGPU_FORMAT depth_format,
    const struct crgpu___adapter_facts *adapter,
    CRGPU_IMAGE_LAYOUT *out_layout,
    const crgpu_rendering_resolve_desc **out_resolve,
    uint32_t *out_sample_count);

/* The CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit of [count] (2, 4 or 8), or
 * 0 for any other count. */
uint32_t crgpu___internal_sample_count_capability(uint32_t count);

/* Whether [fmt] is a colour format of integer channels (_UINT, _SINT),
 * which a colour resolve never averages (card A4). */
bool crgpu___internal_format_is_integer(CRGPU_FORMAT fmt);

/* Whether [count] is 1, 2, 4 or 8. */
bool crgpu___internal_sample_count_valid(uint32_t count);

/* crgpu_image_create()'s (and the placement calls') check of [desc]'s base,
 * in place of cr_struct_check() (cards A4 and S94):
 * CR_RESULT_STRUCT_WRONG_TYPE, _UNKNOWN_IN_CHAIN for anything but a
 * crgpu_image_multisample_desc and a crgpu_resource_queue_kinds_desc,
 * _DUPLICATE_IN_CHAIN for two of either. [out_sample_count] is the chained
 * count, or 1 with none; [out_kinds] the chained kinds, or NULL (both
 * written only on success). */
CR_RESULT crgpu___internal_image_chain(
    const crgpu_image_desc *desc,
    uint32_t *out_sample_count,
    const crgpu_resource_queue_kinds_desc **out_kinds);

/* crgpu_buffer_create()'s (and the placement calls') check of [desc]'s
 * base, in place of cr_struct_check() (card S94): CR_RESULT_STRUCT_WRONG_TYPE,
 * _UNKNOWN_IN_CHAIN for anything but a crgpu_resource_queue_kinds_desc,
 * _DUPLICATE_IN_CHAIN for two. [out_kinds] is the chained kinds, or NULL
 * (written only on success). */
CR_RESULT crgpu___internal_buffer_chain(
    const crgpu_buffer_desc *desc,
    const crgpu_resource_queue_kinds_desc **out_kinds);

/* The checks of a chained crgpu_resource_queue_kinds_desc (card S94), NULL
 * passing, the same on every backend, right after the out-parameter check
 * and before every check of the desc's own fields:
 * CR_RESULT_GPU_INVALID_QUEUE_KINDS (fewer than two kinds, or a bit that is
 * no kind), then CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE (a kind of which
 * the device was made with no queue: its three counts). */
CR_RESULT crgpu___internal_check_queue_kinds(
    const crgpu_resource_queue_kinds_desc *kinds,
    uint32_t direct_count,
    uint32_t compute_count,
    uint32_t copy_count);

/* An image's own rule for [kinds] (card S94, Q3), NULL passing, right after
 * crgpu___internal_check_queue_kinds(): CR_RESULT_GPU_INVALID_IMAGE_USAGE
 * for a depth-stencil attachment or a [sample_count] above 1. */
CR_RESULT crgpu___internal_check_image_queue_kinds(
    const crgpu_resource_queue_kinds_desc *kinds,
    const crgpu_image_desc *desc,
    uint32_t sample_count);

/* The multisample checks of an image desc (card A4), after the block-format
 * checks and before the size check, the same on every backend, in the
 * header's order: CR_RESULT_GPU_INVALID_SAMPLE_COUNT, then for a count
 * above 1 CR_RESULT_GPU_INVALID_IMAGE_TYPE, _INVALID_IMAGE_USAGE,
 * CR_RESULT_DESC_INVALID_PARAMETERS, CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED. */
CR_RESULT crgpu___internal_check_image_multisample(
    const struct crgpu___adapter_facts *adapter,
    const crgpu_image_desc *desc,
    uint32_t sample_count);

/* The multisample checks of a graphics pipeline (card A4), after the
 * stencil state's, for a chained [multisample] (NULL: none):
 * CR_RESULT_GPU_INVALID_SAMPLE_COUNT, then
 * CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED (alpha to coverage with
 * no fragment module, card S89), then
 * CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED for the colour formats in order,
 * then the depth format. */
CR_RESULT crgpu___internal_check_pipeline_multisample(
    const struct crgpu___adapter_facts *adapter,
    const crgpu_graphics_pipeline_desc *desc,
    const crgpu_graphics_pipeline_multisample_desc *multisample);

#if CRGPU_EXT_BUNDLES
/* crgpu_command_list_begin_bundle()'s check of [desc]'s base and chain (card
 * A4): false if nothing is to be recorded. [out_sample_count] is the
 * chained count, or 1 with none. */
bool crgpu___internal_bundle_chain(
    const crgpu_bundle_inheritance_desc *desc,
    uint32_t *out_sample_count);
#endif // CRGPU_EXT_BUNDLES

/* Whether depth (or stencil) is read-only in the depth attachment layout
 * [layout] (CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY and the mixed ones). */
bool crgpu___internal_layout_depth_read_only(CRGPU_IMAGE_LAYOUT layout);
bool crgpu___internal_layout_stencil_read_only(CRGPU_IMAGE_LAYOUT layout);

/* Whether [factor] is one of the four that read the fragment's second
 * output (CRGPU_BLEND_FACTOR_SRC1_COLOR to _ONE_MINUS_SRC1_ALPHA). */
bool crgpu___internal_blend_factor_is_src1(CRGPU_BLEND_FACTOR factor);

/* Whether blend attachment [a] and [b] blend the same way. Two that don't
 * blend are the same whatever their factors. */
bool crgpu___internal_blend_attachments_equal(
    const crgpu_blend_attachment_desc *a,
    const crgpu_blend_attachment_desc *b);

/* ---------------------------------------------------------------------------
 * Adapters and devices
 * ------------------------------------------------------------------------ */

/* Card S51: the slots of an adapter's format table. A named format's slot
 * is its value from 1 to CRGPU_FORMAT_V408 (132; 116 to 129 and 0 are
 * never used), and 133 to 160 for ASTC's 1000 to 1027, as crgpuformat.c's
 * texel-block table is split. */
#define CRGPU___FORMAT_SLOTS 161

/* [fmt]'s slot in an adapter's format table, or -1 for UNKNOWN and every
 * value CRGPU_FORMAT doesn't name. Reads nothing: any thread. */
int32_t crgpu___internal_format_index(CRGPU_FORMAT fmt);

/* Whether [fmt]'s use differs by backend (card S51, Q3): a TYPELESS format,
 * one a backend makes as another (A8_UNORM, B8G8R8X8_UNORM and _SRGB), or a
 * video or palette format (the packed 4:2:2 ones, the planar ones, AYUV,
 * Y410, Y416, AI44, IA44, P8, A8P8). Such a format reports COPY at most. */
bool crgpu___internal_format_differs_by_backend(CRGPU_FORMAT fmt);

/* Whether [fmt] is of the combined depth-stencil family (the two
 * depth-stencil formats, their TYPELESS resource formats and their four
 * view formats): an image of one has two aspects on some backend, and a
 * buffer-image copy names none, so it never reports COPY. */
bool crgpu___internal_format_two_aspects(CRGPU_FORMAT fmt);

/* What every backend keeps of an adapter: its properties as
 * crgpu_adapter_get_properties() hands them out (base set to its own type,
 * no chain), and the limits of the chained structs, which this build may not
 * declare. Filled in once, when the instance is created, and never changed,
 * so it is read from any thread with no lock. */
/* At most one queue pool per kind: every kind is in exactly one pool. A
 * kind added later raises it. */
#define CRGPU___MAX_QUEUE_POOLS 3

typedef struct crgpu___adapter_facts {
	CRGPU_ADAPTER_PROPERTIES properties;
	/* The adapter's own array CRGPU_ADAPTER_PROPERTIES::queue_pools points
	 * at (card S11 a), properties.queue_pool_count of them: the facts live
	 * in the adapter, which lives until its instance is destroyed. The
	 * pointer in [properties] is set by crgpu_adapter_get_properties(),
	 * since the facts may be filled in before they reach their place. */
	CRGPU_QUEUE_POOL queue_pools[CRGPU___MAX_QUEUE_POOLS];
	uint32_t mesh_max_output_vertices;
	uint32_t mesh_max_output_primitives;
	uint32_t mesh_max_workgroup_invocations;
	// CRGPU_TASK_SHADING_LIMITS, all 0 without CRGPU_FEATURE_TASK_SHADING
	// (card S93).
	uint32_t task_max_payload_size;
	uint32_t task_max_workgroup_invocations;
	uint32_t task_max_mesh_workgroups;
	uint32_t bindless_max_sampled_images;
	uint32_t bindless_max_storage_images;
	uint32_t bindless_max_storage_buffers;
	// CRGPU_RAY_QUERY_LIMITS, all 0 without CRGPU_FEATURE_RAY_QUERY.
	uint64_t ray_query_max_geometries;
	uint64_t ray_query_max_instances;
	uint64_t ray_query_max_primitives;
	uint32_t ray_query_scratch_offset_alignment;
	uint32_t ray_query_placement_alignment;
	// Card S51: each named format's CRGPU_FORMAT_CAPABILITIES as the
	// backend read them from the graphics API, at
	// crgpu___internal_format_index(); unmasked (what every backend masks
	// the same way is crgpu___internal_format_capabilities()'s).
	uint16_t format_capabilities[CRGPU___FORMAT_SLOTS];
} crgpu___adapter_facts;

/* The block-format checks of crgpu_image_create()'s desc (card S48), the same
 * on every backend, after its format check (CR_RESULT_GPU_INVALID_FORMAT for
 * UNKNOWN) and before anything the backend reads of the format: for a BC or
 * ASTC format, in this order, CR_RESULT_GPU_FEATURE_NOT_SUPPORTED (the
 * family's bit not in the device's [features]),
 * CR_RESULT_GPU_INVALID_IMAGE_USAGE (anything but sampled and the two
 * transfers), CR_RESULT_GPU_INVALID_IMAGE_TYPE (not 2D),
 * CR_RESULT_DESC_INVALID_PARAMETERS (level 0 not whole blocks). Nothing for
 * any other format. So no ASTC value reaches D3D12's cast. */
CR_RESULT crgpu___internal_check_image_block(
    CRGPU_FEATURES features,
    const crgpu_image_desc *desc);

/* How a checked copy between a buffer and an image lays the buffer out, for
 * the backend to translate: the image format's texel block, the bytes
 * between rows of blocks, between slices (#image_rows rows of blocks) and
 * between layers (a slice times the region's depth), and the region in
 * blocks, rounded up where it stops at the level's edge. */
typedef struct crgpu___copy_layout {
	crgpu___texel_block block;
	uint32_t region_blocks_wide;
	uint32_t region_blocks_high;
	uint64_t row_pitch;
	uint64_t image_rows;
	uint64_t slice_bytes;
	uint64_t layer_bytes;
} crgpu___copy_layout;

/* The checks of crgpu_command_list_copy_buffer_to_image() ([to_image]) and
 * crgpu_command_list_copy_image_to_buffer() after their handles and desc, in
 * the header's order, reading only [image]'s and [buffer]'s descs and the
 * copy's: CR_RESULT_GPU_INVALID_FORMAT (no texel block), the usages in
 * parameter order (CR_RESULT_GPU_INVALID_BUFFER_USAGE,
 * CR_RESULT_GPU_INVALID_IMAGE_USAGE), then CR_RESULT_DESC_INVALID_PARAMETERS
 * for the region (level, layers, sizes, extent, the block's rules), then
 * (card S52) CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT,
 * CR_RESULT_GPU_COPY_IMAGE_HEIGHT_TOO_SHORT and
 * CR_RESULT_GPU_COPY_SLICE_PITCH_NOT_SUPPORTED, then
 * CR_RESULT_DESC_INVALID_PARAMETERS again for the offset against
 * [offset_alignment], the row pitch against [row_pitch_alignment] and
 * above 2^31 - 1 bytes, each later layer's start, the buffer's range. The
 * two alignments are the backend's for the image's format (what its
 * crgpu_image_get_buffer_copy_offset_alignment() and
 * crgpu_image_get_buffer_copy_row_pitch_alignment() give), read only once
 * the format has a block. On CR_SUCCESS [out_layout] is filled in;
 * otherwise it isn't written. No allocation. */
CR_RESULT crgpu___internal_check_buffer_image_copy(
    const crgpu_image_desc *image,
    const crgpu_buffer_desc *buffer,
    bool to_image,
    uint64_t offset_alignment,
    uint64_t row_pitch_alignment,
    const crgpu_image_buffer_copy_desc *desc,
    crgpu___copy_layout *out_layout);

/* crgpu_image_get_buffer_copy_size()'s answer where the row is tight (Vulkan
 * and Metal): one row of blocks of [image]'s level [mip_level], and that
 * times its rows of blocks and its depth. Both 0 for a format with no
 * texel block. */
void crgpu___internal_tight_copy_size(
    const crgpu_image_desc *image,
    uint32_t mip_level,
    uint64_t *out_row_pitch,
    uint64_t *out_total_size);

/* The size check of crgpu_image_create() and crgpu_image_create_placed()
 * (CR_RESULT_GPU_IMAGE_TOO_LARGE), the same on every backend: one `if` per
 * field of [limits], in the order CRGPU_ADAPTER_PROPERTIES lists them (1D,
 * 2D, 3D, cube, layers), each reached only for the image's own type. Called
 * after the desc's other checks and before anything is asked of the
 * graphics API, which on Metal ends the process for an image past these
 * limits. [desc] has passed the backend's desc checks. */
CR_RESULT crgpu___internal_check_image_size(
    const CRGPU_ADAPTER_PROPERTIES *limits,
    const crgpu_image_desc *desc);

/* [fmt]'s CRGPU_FORMAT_CAPABILITIES on the adapter of [facts] (card S51),
 * the same masks on every backend: 0 for a value no slot holds; COPY at
 * most for a format whose use differs by backend; no COPY for a format with
 * no texel block or with two aspects. */
CRGPU_FORMAT_CAPABILITIES crgpu___internal_format_capabilities(
    const crgpu___adapter_facts *facts,
    CRGPU_FORMAT fmt);

/* crgpu_adapter_get_format_capabilities() after its adapter checks, the
 * same on every backend: CR_RESULT_GPU_INVALID_FORMAT (UNKNOWN, or a value
 * CRGPU_FORMAT doesn't name), CR_RESULT_NULL_OUTPUT_PARAMETER, then
 * *out_flags written from crgpu___internal_format_capabilities(); nothing
 * written on a refusal. */
CR_RESULT crgpu___internal_get_format_capabilities(
    const crgpu___adapter_facts *facts,
    CRGPU_FORMAT format,
    CRGPU_FORMAT_CAPABILITIES *out_flags);

/* crgpu_adapter_get_properties() after its adapter check, the same on
 * every backend: CR_RESULT_NULL_OUTPUT_PARAMETER, the base's type, then the
 * chain (CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, _DUPLICATE_IN_CHAIN), all before
 * anything is written; then every struct of the chain is filled in. */
CR_RESULT crgpu___internal_get_adapter_properties(
    const crgpu___adapter_facts *facts,
    CRGPU_ADAPTER_PROPERTIES *out_properties);

/* The checks of crgpu_device_create() after its adapter check, in the
 * header's order: CR_RESULT_NULL_DESC, the base's,
 * CR_RESULT_NULL_OUTPUT_PARAMETER (and *out_device NULL from there on),
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, CR_RESULT_ZERO_SIZE,
 * CR_RESULT_GPU_TOO_MANY_QUEUES, CR_RESULT_GPU_DESCRIPTOR_BUDGET_TOO_LARGE,
 * CR_RESULT_GPU_OUT_OF_DESCRIPTORS (the bindless table past the budget).
 * The backend then claims the adapter (CR_RESULT_GPU_ADAPTER_IN_USE). */
CR_RESULT crgpu___internal_check_device_desc(
    const crgpu___adapter_facts *facts,
    const crgpu_device_desc *desc,
    crgpu_device *out_device);

/* ---------------------------------------------------------------------------
 * Swap chains
 * ------------------------------------------------------------------------ */

/* The checks of crgpu_swap_chain_create() after its device check, in the
 * header's order, none of which reads the surface: CR_RESULT_NULL_DESC, the
 * base's, CR_RESULT_NULL_OUTPUT_PARAMETER, CR_RESULT_GPU_INVALID_SURFACE,
 * CR_RESULT_GPU_INVALID_COMMAND_QUEUE, CR_RESULT_GPU_FEATURE_NOT_SUPPORTED
 * (no CRGPU_FEATURE_PRESENT in the device's [features]),
 * CR_RESULT_GPU_INVALID_PRESENT_SCALING, CR_RESULT_GPU_INVALID_COLOR_SPACE,
 * CR_RESULT_GPU_INVALID_PRESENT_MODE, CR_RESULT_DESC_INVALID_PARAMETERS
 * (max_frames_in_flight 0 or above CRGPU___MAX_FRAMES_IN_FLIGHT). Then,
 * reading the surface, each backend:
 * CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED,
 * CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED,
 * CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED, then
 * crgpu___internal_check_swap_chain_image_count(). */
CR_RESULT crgpu___internal_check_swap_chain_desc(
    CRGPU_FEATURES features,
    const crgpu_swap_chain_desc *desc,
    const crgpu_swap_chain *out_swap_chain);

/* The most frames a swap chain may have in flight
 * (crgpu_swap_chain_desc::max_frames_in_flight, card S95 Q2): DXGI's
 * SetMaximumFrameLatency range, the narrowest every API takes. */
#define CRGPU___MAX_FRAMES_IN_FLIGHT 16u

/* CR_RESULT_DESC_INVALID_PARAMETERS where [buffer_count] is outside
 * [least, most], the surface's crgpu_surface_get_image_count_range(); the
 * last of crgpu_swap_chain_create()'s checks that read the surface. */
CR_RESULT crgpu___internal_check_swap_chain_image_count(
    uint32_t buffer_count,
    uint32_t least,
    uint32_t most);

/* The checks of crgpu_surface_get_present_modes() after its device check:
 * CR_RESULT_GPU_INVALID_SURFACE (also for a destroyed surface, in a Debug
 * build), CR_RESULT_NULL_OUTPUT_PARAMETER,
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. */
CR_RESULT crgpu___internal_check_surface_present_modes(
    CRGPU_FEATURES features,
    const void *surface,
    const CRGPU_PRESENT_MODES *out_modes);

/* The checks of crgpu_surface_get_image_count_range() after its device
 * check: CR_RESULT_GPU_INVALID_SURFACE (also for a destroyed surface, in a
 * Debug build), CR_RESULT_NULL_OUTPUT_PARAMETER ([out_min] NULL, then
 * [out_max] NULL), CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. */
CR_RESULT crgpu___internal_check_surface_image_count_range(
    CRGPU_FEATURES features,
    const void *surface,
    const uint32_t *out_min,
    const uint32_t *out_max);

/* The checks of crgpu_surface_get_present_scalings() after its device
 * check: CR_RESULT_GPU_INVALID_SURFACE (also for a destroyed surface, in a
 * Debug build), CR_RESULT_NULL_OUTPUT_PARAMETER,
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. */
CR_RESULT crgpu___internal_check_surface_present_scalings(
    CRGPU_FEATURES features,
    const void *surface,
    const uint32_t *out_scalings);

/* The checks of crgpu_surface_get_formats() after its device check:
 * CR_RESULT_GPU_INVALID_SURFACE (also for a destroyed surface, in a Debug
 * build), CR_RESULT_NULL_OUTPUT_PARAMETER ([out_count] NULL, or
 * [out_formats] NULL with a [capacity]), CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. */
CR_RESULT crgpu___internal_check_surface_formats(
    CRGPU_FEATURES features,
    const void *surface,
    uint32_t capacity,
    const CRGPU_SURFACE_FORMAT *out_formats,
    const uint32_t *out_count);

/* crgpu_surface_get_formats()'s answer from a backend's [count] pairs: the
 * first min([capacity], [count]) into [out_formats], [count] into
 * [out_count]. */
void crgpu___internal_write_surface_formats(
    const CRGPU_SURFACE_FORMAT *pairs,
    uint32_t count,
    uint32_t capacity,
    CRGPU_SURFACE_FORMAT *out_formats,
    uint32_t *out_count);

/* Whether [format] in [color_space] is among a backend's [count] [pairs]. */
bool crgpu___internal_surface_formats_have(
    const CRGPU_SURFACE_FORMAT *pairs,
    uint32_t count,
    CRGPU_FORMAT format,
    CRGPU_COLOR_SPACE color_space);

/* The checks of crgpu_swap_chain_present() after its swap chain check:
 * CR_RESULT_NULL_DESC, then the base's. */
CR_RESULT crgpu___internal_check_present_desc(const crgpu_present_desc *desc);

/* The fence waits' checks of crgpu_command_queue_submit(), after the
 * lists': CR_RESULT_GPU_INVALID_FENCE when [desc]'s wait_fence_count isn't 0
 * and its wait_fences or wait_fence_values is NULL, or an entry of
 * wait_fences is NULL (or, in a Debug build, destroyed). */
CR_RESULT crgpu___internal_check_submit_waits(const crgpu_submit_desc *desc);

/* How many queues of [type] [desc] asks for; 0 for BUNDLE or a value that
 * is not a type. */
uint32_t crgpu___internal_queue_count(
    const crgpu_device_desc *desc,
    CRGPU_COMMAND_LIST_TYPE type);

/* The descriptors and samplers a pool of [desc] takes out of its device's
 * budget (crgpu_device_desc::max_descriptors). [desc] has passed the
 * pool's own checks. */
void crgpu___internal_pool_descriptor_counts(
    const crgpu_descriptor_pool_desc *desc,
    uint64_t *out_descriptors,
    uint64_t *out_samplers);

/* A device's descriptor budget, as Vulkan and Metal keep it (D3D12 keeps it
 * as its shader-visible heaps). Pools are made and destroyed on any thread,
 * and the budget is the device's, not the caller's, so it has its own lock.
 * Lives where it is never copied. */
typedef struct crgpu___descriptor_budget {
	cr_mutex lock;
	uint64_t max_descriptors;
	uint64_t max_samplers;
	uint64_t used_descriptors;
	uint64_t used_samplers;
} crgpu___descriptor_budget;

/* False when the lock can't be made (CR_RESULT_GENERAL_FAILURE). */
bool crgpu___internal_budget_init(
    crgpu___descriptor_budget *budget,
    uint32_t max_descriptors,
    uint32_t max_samplers);
void crgpu___internal_budget_destroy(crgpu___descriptor_budget *budget);
/* Takes both or neither: CR_RESULT_GPU_OUT_OF_DESCRIPTORS when either
 * doesn't fit in what is left. */
CR_RESULT crgpu___internal_budget_take(
    crgpu___descriptor_budget *budget,
    uint64_t descriptors,
    uint64_t samplers);
void crgpu___internal_budget_give_back(
    crgpu___descriptor_budget *budget,
    uint64_t descriptors,
    uint64_t samplers);

/* ---------------------------------------------------------------------------
 * Acceleration structures (CRGPU_EXT_RAY_QUERY)
 *
 * What every backend checks the same way, written once. A backend's
 * acceleration structure starts with the members of
 * crgpu___acceleration_structure_common, in that order, so the checks
 * below read any backend's through it.
 * ------------------------------------------------------------------------ */

#if CRGPU_EXT_RAY_QUERY

/* What an update must keep of one geometry of a bottom level's last build:
 * the exact values, so no update with another layout reaches the driver.
 * Plain data, 20 bytes. */
typedef struct crgpu___geometry_layout {
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_KIND kind;
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_FLAGS flags;
	uint32_t data_count;
	CRGPU_FORMAT index_format;
	uint32_t index_count;
} crgpu___geometry_layout;

typedef EQ_ARRAY(crgpu___geometry_layout) crgpu___geometry_layouts;

/* What a structure is and what it was last built from: everything the
 * checks read, kept on the handle. The hot part (size to the bottom-level
 * count, 48 bytes on a 64-bit target) follows the head's 32 (40 in Debug)
 * on the handle's first two cache lines; the geometry layouts an update
 * compares (cold: read only by an update of a bottom level) after them. Set
 * at creation, and by every build or copy as it is recorded. Lives where it
 * is never copied: the layouts' array points at the allocator beside it. */
typedef struct crgpu___acceleration_structure_state {
	/* The desc's size, level, list capacity and compaction choice. */
	uint64_t size;
	CRGPU_ACCELERATION_STRUCTURE_LEVEL level;
	uint32_t max_bottom_levels;
	bool allow_compaction;
	/* Whether a build or copy into it has been recorded. */
	bool built;
	/* The last build's flags, and its instance count for a top level: with
	 * the geometry layouts below, what an update must keep. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS build_flags;
	uint32_t instance_count;
	/* A top level's bottom levels as its last build named them (R5 of the
	 * draft): max_bottom_levels entries made with the structure, through its
	 * allocator, bottom_level_count of them in use. NULL for a bottom level
	 * or a capacity of 0. */
	crgpu_acceleration_structure *bottom_levels;
	uint32_t bottom_level_count;
	/* A bottom level's last build's geometries, one each, kept only when it
	 * allows updates (no update of another can be taken). Grown through
	 * eq_allocator, the head's allocator, when a build or copy with more
	 * geometries than ever before is recorded: a bottom level's first
	 * update-allowing build allocates it once, and a refit loop never. */
	EQ_ALLOCATOR eq_allocator;
	crgpu___geometry_layouts geometries;
} crgpu___acceleration_structure_state;

/* The front of every backend's struct crgpu_acceleration_structure_t. */
typedef struct crgpu___acceleration_structure_common {
	cr_object_head head;
	crgpu___acceleration_structure_state state;
} crgpu___acceleration_structure_common;

/* The state of [structure], a live handle of any backend. */
static inline crgpu___acceleration_structure_state *crgpu___as_state(crgpu_acceleration_structure structure) {
	return &((crgpu___acceleration_structure_common *)(void *)structure)->state;
}

/* The device's instance layout: the backend's, fixed at compile time. */
crgpu_acceleration_structure_instance_layout crgpu___internal_instance_layout(void);

/* The checks of crgpu_acceleration_structure_create() after its handle,
 * desc, base and out checks and the feature check: the level, a bottom
 * level's max_bottom_levels, the size. */
CR_RESULT crgpu___internal_check_acceleration_structure_desc(const crgpu_acceleration_structure_desc *desc);

/* Makes [state] for [desc] in place: the list of a top level from
 * [allocator], which is the handle's head's (the layouts' array keeps a
 * pointer to the state's copy of it). False when it can't be allocated. */
bool crgpu___internal_acceleration_structure_state_init(
    crgpu___acceleration_structure_state *state,
    const CR_ALLOCATOR *allocator,
    const crgpu_acceleration_structure_desc *desc);
/* Frees what init made. */
void crgpu___internal_acceleration_structure_state_free(
    crgpu___acceleration_structure_state *state,
    const CR_ALLOCATOR *allocator);

/* Every check of crgpu_device_get_acceleration_structure_build_sizes() on
 * [inputs], from its base on, in the header's order. [facts] are the
 * device's adapter's. Reads buffers through the public calls, so a
 * destroyed one is refused as the header says. */
CR_RESULT crgpu___internal_check_acceleration_structure_inputs(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_inputs *inputs);

/* The checks of a command list for a build, copy or compacted-size write,
 * after the feature check (card S26): its queue type
 * (CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE for a copy list
 * or a bundle) and whether a rendering pass is open
 * (CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING). */
CR_RESULT crgpu___internal_check_acceleration_structure_list(CRGPU_COMMAND_LIST_TYPE type, bool rendering);

/* What a command list has bound that a draw or dispatch reads, by the rule
 * crgpu.h states on crgpu_command_list_draw() and _dispatch() (cards S55
 * and S56): written by the same events at the same point of the same call
 * on every backend, the union of what any API underneath loses, so that a
 * draw or dispatch is refused alike everywhere. A call refused, or one that
 * records nothing, changes nothing. 4 bytes of plain data, kept by each
 * backend's list beside the fields its draws already read. */
typedef struct crgpu___bound_state {
	uint8_t graphics;     /* CRGPU___BOUND_NONE, _VERTEX or _MESH */
	uint8_t compute;      /* 1 when a compute pipeline is bound */
	uint8_t index_buffer; /* 1 when an index buffer is bound */
	uint8_t reserved;     /* 0 */
} crgpu___bound_state;

/* crgpu___bound_state::graphics: no graphics pipeline, one of vertex
 * input, a mesh one (crgpu_graphics_pipeline_desc::mesh_module). */
enum {
	CRGPU___BOUND_NONE   = 0,
	CRGPU___BOUND_VERTEX = 1,
	CRGPU___BOUND_MESH   = 2,
};

/* A dispatch's group count in any dimension, at most: D3D12's
 * D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION, the smallest of the
 * three APIs' (crgpu_command_list_dispatch()). */
#define CRGPU___MAX_DISPATCH_GROUPS 65535u
/* A mesh dispatch's groups in all, at most: a mesh grid on every Metal 3
 * GPU (crgpu_command_list_dispatch_mesh()). */
#define CRGPU___MAX_MESH_GROUPS 1024u

/* The events (drafts/built/crgpu_draw_dispatch_checks_draft.h, "The
 * tracked state"). */
/* crgpu_command_list_begin(), _begin_bundle(): nothing bound. */
static inline void crgpu___bound_begin(crgpu___bound_state *bound) {
	bound->graphics     = CRGPU___BOUND_NONE;
	bound->compute      = 0;
	bound->index_buffer = 0;
}
/* crgpu_command_list_begin_rendering(): the pipelines end; the index buffer
 * stays. */
static inline void crgpu___bound_pass_begin(crgpu___bound_state *bound) {
	bound->graphics = CRGPU___BOUND_NONE;
	bound->compute  = 0;
}
/* A copy, blit or clear outside a pass, a debug label begun or ended
 * outside a pass, an acceleration structure build, copy or compacted-size
 * write: the compute pipeline ends (Metal's compute encoder ends there). */
static inline void crgpu___bound_compute_break(crgpu___bound_state *bound) { bound->compute = 0; }
/* crgpu_command_list_execute_bundle(): the graphics pipeline and the index
 * buffer end. */
static inline void crgpu___bound_bundle_executed(crgpu___bound_state *bound) {
	bound->graphics     = CRGPU___BOUND_NONE;
	bound->index_buffer = 0;
}
/* A graphics bind that records: its kind, and the compute pipeline ends
 * (D3D12's one pipeline slot). */
static inline void crgpu___bound_graphics(crgpu___bound_state *bound, bool mesh) {
	bound->graphics = mesh ? CRGPU___BOUND_MESH : CRGPU___BOUND_VERTEX;
	bound->compute  = 0;
}
/* A compute bind that records: and the graphics pipeline ends. */
static inline void crgpu___bound_compute(crgpu___bound_state *bound) {
	bound->compute  = 1;
	bound->graphics = CRGPU___BOUND_NONE;
}
/* crgpu_command_list_set_index_buffer() that records. */
static inline void crgpu___bound_index(crgpu___bound_state *bound) { bound->index_buffer = 1; }
/* Whether a graphics bind records: inside a pass, or on a bundle. */
static inline bool crgpu___bound_graphics_bind_records(CRGPU_COMMAND_LIST_TYPE type, bool rendering) {
	return rendering || type == CRGPU_COMMAND_LIST_TYPE_BUNDLE;
}

/* The checks of crgpu_command_list_dispatch_indirect() after its handles,
 * in the header's order (card A15): the list's type (DIRECT or COMPUTE),
 * no rendering pass open, a compute pipeline bound (card S56), the
 * buffer's CRGPU_BUFFER_USAGE_INDIRECT, the
 * offset a multiple of 4, and the 12 bytes from it within the buffer. No
 * allocation. */
CR_RESULT crgpu___internal_check_dispatch_indirect(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    const crgpu_buffer_desc *buffer,
    uint64_t offset);

/* The checks of a direct draw after its handle (cards S55 and S56), in the
 * header's order: the list's type (DIRECT or BUNDLE), a DIRECT list's pass,
 * a graphics pipeline bound, of vertex input, and for an indexed draw an
 * index buffer. No allocation. */
CR_RESULT crgpu___internal_check_draw(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    bool indexed);

/* The checks of an indirect draw after its two handles: those of
 * crgpu___internal_check_draw(), then the buffer's
 * CRGPU_BUFFER_USAGE_INDIRECT, the offset a multiple of 4, the stride (a
 * multiple of 4, at least [entry_size]), [draw_count] at most
 * [max_draw_count] (1 on a device without
 * CRGPU_FEATURE_MULTI_DRAW_INDIRECT), and the entries within the buffer,
 * worked out with no wrap. No allocation. */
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
    uint32_t max_draw_count);

/* The checks of an indirect draw with a count from the GPU (card S91)
 * after its three handles, in the header's order: the list's type (DIRECT
 * or BUNDLE), the device's CRGPU_FEATURE_DRAW_INDIRECT_COUNT ([counted]),
 * then crgpu___internal_check_draw()'s pass and binds, both buffers'
 * CRGPU_BUFFER_USAGE_INDIRECT, both offsets a multiple of 4, the stride,
 * [max_draw_count] at most [max_allowed], and the ranges: the entries'
 * when [max_draw_count] is 1 or more, the count's 4 bytes always, each
 * worked out with no wrap. No allocation. */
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
    uint32_t max_allowed);

/* The checks of crgpu_device_get_memory_budget() after its device (card
 * S92), in the header's order: [out_budget] NULL, its base's type, its
 * chain, then the device's CRGPU_FEATURE_MEMORY_BUDGET ([features]).
 * Nothing written. */
CR_RESULT crgpu___internal_check_memory_budget(
    CRGPU_FEATURES features,
    const CRGPU_MEMORY_BUDGET *out_budget);

/* Copies the four values a backend read into its own [read] out to the
 * caller's [out_budget], once the read has succeeded: a refusal or a
 * failed read leaves the caller's struct as it was. Its base is kept. */
void crgpu___internal_put_memory_budget(
    CRGPU_MEMORY_BUDGET *out_budget,
    const CRGPU_MEMORY_BUDGET *read);

/* The checks of a direct dispatch after its handle: the list's type
 * (DIRECT or COMPUTE), no pass open, a compute pipeline bound, and each
 * count at most CRGPU___MAX_DISPATCH_GROUPS. No allocation. */
CR_RESULT crgpu___internal_check_dispatch(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z);

/* The checks of a mesh dispatch after its handle and the device's feature:
 * the list's type (DIRECT), a pass open, a graphics pipeline bound, a mesh
 * one, and the counts (each at most CRGPU___MAX_DISPATCH_GROUPS, their
 * product at most CRGPU___MAX_MESH_GROUPS). No allocation. */
CR_RESULT crgpu___internal_check_dispatch_mesh(
    CRGPU_COMMAND_LIST_TYPE type,
    bool rendering,
    const crgpu___bound_state *bound,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z);

/* crgpu_command_list_set_vertex_buffers()'s checks after the list's
 * handle (card S97), in the header's order: [bindings] NULL or
 * [binding_count] 0, the slots past CRGPU_MAX_VERTEX_BINDINGS, then each
 * binding's buffer NULL (or destroyed, Debug), its usage, its size and
 * range. NULL when the bind is to be recorded; otherwise the check that
 * refused it, in words, for the message channel Carrottus GPU doesn't have
 * yet (card S10). No allocation. */
const char *crgpu___internal_check_vertex_buffer_bindings(
    uint32_t start_slot,
    uint32_t binding_count,
    const crgpu_vertex_buffer_binding *bindings);

/* crgpu_command_list_set_index_buffer()'s checks after the list's handle,
 * in the header's order: [buffer] NULL (or destroyed, Debug), its usage,
 * [format], [offset]'s alignment to the index size, [size] and the range.
 * Returns as crgpu___internal_check_vertex_buffer_bindings() does. */
const char *crgpu___internal_check_index_buffer_binding(
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    CRGPU_FORMAT format);

/* Room in [destination]'s geometry layouts for what a build of [inputs]
 * (which have passed their checks) records: CR_RESULT_OUT_OF_MEMORY when
 * the array can't grow, the structure otherwise unchanged. */
CR_RESULT crgpu___internal_reserve_build_layout(
    crgpu_acceleration_structure destination,
    const crgpu_acceleration_structure_inputs *inputs);

/* The checks of one build of crgpu_command_list_build_acceleration_structures()
 * up to and including its inputs': the base, the mode, inputs NULL, then
 * crgpu___internal_check_acceleration_structure_inputs. */
CR_RESULT crgpu___internal_check_build_head(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_build *build);

/* The rest of one build's checks, once the backend knows its [sizes]:
 * source, destination (its size included), the bottom-level limit, then
 * scratch. */
CR_RESULT crgpu___internal_check_build_tail(
    const crgpu___adapter_facts *facts,
    const crgpu_acceleration_structure_build *build,
    const crgpu_acceleration_structure_sizes *sizes);

/* What a recorded build leaves on its destination: built, its flags and
 * layout hash, a top level's bottom levels. */
void crgpu___internal_record_build(const crgpu_acceleration_structure_build *build);

/* crgpu_command_list_copy_acceleration_structure()'s checks after cmd, the
 * feature and the list's, in the header's order, then room in the
 * destination's geometry layouts for the source's
 * (CR_RESULT_OUT_OF_MEMORY). */
CR_RESULT crgpu___internal_check_copy(
    crgpu_acceleration_structure source,
    crgpu_acceleration_structure destination,
    CRGPU_ACCELERATION_STRUCTURE_COPY_MODE mode);
/* What a recorded copy leaves on its destination: the source's build. */
void crgpu___internal_record_copy(crgpu_acceleration_structure source, crgpu_acceleration_structure destination);

/* crgpu_command_list_write_acceleration_structure_compacted_sizes()'s checks after
 * cmd and the feature, in the header's order. */
CR_RESULT crgpu___internal_check_compacted_sizes(
    const crgpu_acceleration_structure *structures,
    uint32_t count,
    crgpu_buffer buffer,
    uint64_t offset);

/* crgpu_command_list_acceleration_structure_barrier()'s element checks: false when
 * the call records nothing. */
bool crgpu___internal_check_acceleration_structure_barriers(
    const crgpu_acceleration_structure_barrier *barriers,
    uint32_t count);

/* crgpu_device_write_acceleration_structure_instances() after its device and
 * feature checks: the argument checks, every instance's, then the writes in
 * [layout]. */
CR_RESULT crgpu___internal_write_instances(
    crgpu_acceleration_structure_instance_layout layout,
    const crgpu_acceleration_structure_instance *instances,
    uint32_t count,
    void *out_bytes);

/* The descriptor write checks every backend makes of an
 * CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE write before any write:
 * false when the call writes nothing. [features] are the device's. */
bool crgpu___internal_check_acceleration_structure_writes(
    CRGPU_FEATURES features,
    const crgpu_write_descriptor_set *writes,
    uint32_t write_count);

#endif // CRGPU_EXT_RAY_QUERY

/* Whether a descriptor set layout or pool may name [type] on a device of
 * [features]: CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE for
 * a type that is not one, CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED for
 * CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE without
 * CRGPU_FEATURE_RAY_QUERY (card S23). */
CR_RESULT crgpu___internal_check_descriptor_type(CRGPU_DESCRIPTOR_TYPE type, CRGPU_FEATURES features);

/* ---------------------------------------------------------------------------
 * Immutable samplers and the border colour (card S90)
 *
 * The sampler desc's field checks, written once for crgpu_sampler_create()
 * and a layout's immutable samplers so the two never disagree; the layout's
 * chain and its immutable samplers desc's checks; and what a layout keeps
 * of its immutable bindings, which a set copies and the write check reads.
 * ------------------------------------------------------------------------- */

/* A layout's bindings with immutable samplers, by binding number, in the
 * immutable samplers desc's order. */
typedef struct crgpu___immutable_bindings {
	uint32_t count;
	uint32_t bindings[CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
} crgpu___immutable_bindings;

/* crgpu_sampler_create()'s checks of [desc]'s fields, after its base and
 * output checks (an immutable sampler's after its base):
 * CR_RESULT_GPU_INVALID_BORDER_COLOR where an address mode is
 * CLAMP_TO_BORDER and border_color is not a CRGPU_BORDER_COLOR. */
CR_RESULT crgpu___internal_check_sampler_fields(const crgpu_sampler_desc *desc);

/* Whether one of [desc]'s address modes is CLAMP_TO_BORDER: where its
 * border_color is read. */
bool crgpu___internal_sampler_reads_border(const crgpu_sampler_desc *desc);

/* crgpu_descriptor_set_layout_create()'s base check, in place of
 * cr_struct_check(): [desc]'s type, then its chain, which may hold one
 * crgpu_descriptor_set_layout_immutable_samplers_desc ([out_immutable], or
 * NULL when there is none; NULL on a refusal too). */
CR_RESULT crgpu___internal_layout_chain(
    const crgpu_descriptor_set_layout_desc *desc,
    const crgpu_descriptor_set_layout_immutable_samplers_desc **out_immutable);

/* The index in [desc]'s bindings of the binding numbered [binding], or -1. */
int32_t crgpu___internal_layout_binding_index(const crgpu_descriptor_set_layout_desc *desc, uint32_t binding);

/* crgpu_descriptor_set_layout_create()'s checks of [immutable], after its
 * binding checks (crgpu.h's order): its entry_count and entries
 * (CR_RESULT_DESC_INVALID_PARAMETERS); each entry in order, its binding
 * declared, a SAMPLER or COMBINED_IMAGE_SAMPLER one, not named by an
 * earlier entry, and its samplers not NULL
 * (CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING); then each sampler
 * desc, entry by entry and element by element, its base (cr_struct_check())
 * then its fields (crgpu___internal_check_sampler_fields()). Fills [out]
 * on success. */
CR_RESULT crgpu___internal_check_immutable_samplers(
    const crgpu_descriptor_set_layout_desc *desc,
    const crgpu_descriptor_set_layout_immutable_samplers_desc *immutable,
    crgpu___immutable_bindings *out);

/* Whether [bindings] holds the binding numbered [binding]. */
bool crgpu___internal_is_immutable(const crgpu___immutable_bindings *bindings, uint32_t binding);

/* Whether [write], to a set whose layout's immutable bindings are
 * [bindings], is a SAMPLER write to one of them: refused, and with it the
 * whole crgpu_device_update_descriptor_sets() call (crgpu.h). */
bool crgpu___internal_immutable_write_refused(const crgpu___immutable_bindings *bindings, const crgpu_write_descriptor_set *write);

/* ---------------------------------------------------------------------------
 * Dynamic uniform buffers (card A3)
 *
 * What every backend keeps of CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
 * bindings, and the checks of crgpu.h, the same on every backend.
 * ------------------------------------------------------------------------- */

/* A layout's dynamic uniform buffer bindings, by increasing binding number:
 * the order a bind's offsets come in. */
typedef struct crgpu___dynamic_layout {
	uint32_t count;
	uint32_t bindings[CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
} crgpu___dynamic_layout;

/* What one of a set's dynamic bindings was last written with; `buffer` NULL
 * until it is. */
typedef struct crgpu___dynamic_binding {
	crgpu_buffer buffer;
	uint64_t buffer_size;
	uint64_t offset;
	uint64_t range;
} crgpu___dynamic_binding;

/* A set's: its layout's dynamic bindings, copied when the set is made, and
 * each one's write, at the same index. */
typedef struct crgpu___dynamic_set {
	crgpu___dynamic_layout layout;
	crgpu___dynamic_binding written[CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
} crgpu___dynamic_set;

/* crgpu_descriptor_set_layout_create()'s binding checks, after its count
 * check: each binding in order, its type
 * (crgpu___internal_check_descriptor_type()) then, for a dynamic uniform
 * buffer, its count (CR_RESULT_GPU_DYNAMIC_UNIFORM_BUFFER_ARRAY); then the
 * dynamic bindings against [max_dynamic]
 * (CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS). Fills [out] on success. */
CR_RESULT crgpu___internal_check_layout_bindings(
    const crgpu_descriptor_set_layout_desc *desc,
    CRGPU_FEATURES features,
    uint32_t max_dynamic,
    crgpu___dynamic_layout *out);

/* A pipeline's layouts' dynamic bindings together against [max_dynamic]:
 * CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS over it. A NULL layout
 * counts none. */
CR_RESULT crgpu___internal_check_pipeline_dynamic(
    const crgpu___dynamic_layout *const *layouts,
    uint32_t layout_count,
    uint32_t max_dynamic);

/* The index of [binding] among [layout]'s dynamic bindings, or -1. */
int32_t crgpu___internal_dynamic_index(const crgpu___dynamic_layout *layout, uint32_t binding);

/* crgpu_device_update_descriptor_sets()'s checks of its buffer writes
 * (crgpu.h), with the adapter's [properties]: false, and nothing is
 * written, if a dynamic one has a descriptor_count other than 1, no buffer
 * info or buffer, a range of 0 or an offset not a multiple of the uniform
 * alignment (card A3); or if any uniform, dynamic uniform or storage
 * buffer's window doesn't start inside its buffer or ends past it, its
 * effective range is past the type's limit, or a uniform window's end
 * rounded up to the uniform alignment is past the buffer (card S96). */
bool crgpu___internal_check_buffer_writes(
    const crgpu_write_descriptor_set *writes,
    uint32_t write_count,
    const CRGPU_ADAPTER_PROPERTIES *properties);

/* Keeps [write], a checked dynamic write, in [set] at its binding's index;
 * a binding [set]'s layout has no dynamic binding of is left. */
void crgpu___internal_dynamic_record_write(crgpu___dynamic_set *set, const crgpu_write_descriptor_set *write);

/* The dynamic bindings [sets] have together. */
uint32_t crgpu___internal_dynamic_count(const crgpu___dynamic_set *const *sets, uint32_t set_count);

/* A bind's offsets, after its handle, set and count checks (crgpu.h's
 * order): CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT, then each offset in order,
 * CR_RESULT_GPU_DYNAMIC_OFFSET_ALIGNMENT then
 * CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE. */
CR_RESULT crgpu___internal_check_dynamic_bind(
    const crgpu___dynamic_set *const *sets,
    uint32_t set_count,
    const uint32_t *offsets,
    uint32_t offset_count,
    uint32_t alignment);

/* ---------------------------------------------------------------------------
 * Live objects (debug builds)
 *
 * A debug build counts, per device, the objects of each kind made from it
 * and not yet destroyed, and crgpu_device_destroy() reports any left and
 * asserts. Release builds have no counter: the macros below compile to
 * nothing there, and the counter members are under #if _DEBUG.
 * ------------------------------------------------------------------------ */

typedef enum CRGPU___OBJECT_KIND {
	CRGPU___OBJECT_BUFFER = 0,
	CRGPU___OBJECT_BUFFER_VIEW,
	CRGPU___OBJECT_IMAGE,
	CRGPU___OBJECT_IMAGE_VIEW,
	CRGPU___OBJECT_SAMPLER,
	CRGPU___OBJECT_HEAP,
	CRGPU___OBJECT_SHADER_MODULE,
	CRGPU___OBJECT_SHADER_PIPELINE,
	CRGPU___OBJECT_COMPUTE_PIPELINE,
	CRGPU___OBJECT_DESCRIPTOR_SET_LAYOUT,
	CRGPU___OBJECT_DESCRIPTOR_POOL,
	CRGPU___OBJECT_COMMAND_ALLOCATOR,
	CRGPU___OBJECT_COMMAND_LIST,
	CRGPU___OBJECT_FENCE,
	CRGPU___OBJECT_SWAP_CHAIN,
	CRGPU___OBJECT_TIMESTAMP_SET,
	CRGPU___OBJECT_ACCELERATION_STRUCTURE,
	CRGPU___OBJECT_KIND_COUNT
} CRGPU___OBJECT_KIND;

#if _DEBUG
typedef struct crgpu___live_objects {
	cr_mutex lock;
	uint64_t counts[CRGPU___OBJECT_KIND_COUNT];
} crgpu___live_objects;

bool crgpu___internal_live_init(crgpu___live_objects *live);
void crgpu___internal_live_destroy(crgpu___live_objects *live);
void crgpu___internal_live_add(crgpu___live_objects *live, CRGPU___OBJECT_KIND kind);
void crgpu___internal_live_remove(crgpu___live_objects *live, CRGPU___OBJECT_KIND kind);
/* Prints every kind still alive on the device named [device_name] (or
 * unnamed) and asserts none is. */
void crgpu___internal_live_check_none(crgpu___live_objects *live, const char *device_name);

#define CRGPU___LIVE_ADD(live, kind) crgpu___internal_live_add((live), (kind))
#define CRGPU___LIVE_REMOVE(live, kind) crgpu___internal_live_remove((live), (kind))
#else
#define CRGPU___LIVE_ADD(live, kind) ((void)0)
#define CRGPU___LIVE_REMOVE(live, kind) ((void)0)
#endif

#if __cplusplus
}
#endif

#endif // CRGPUSHARED_H
