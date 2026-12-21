// The tests' shaders, as cmake/cr_shaders.cmake builds them from
// tests/shaders/*.slang: SPIR-V on every platform, DXIL where the build
// made it (CARROTTUS_TEST_SHADERS_DXIL), a .metallib where it made one
// (CARROTTUS_TEST_SHADERS_METALLIB). A test hands a module the format its
// adapter reports (CRGPU_ADAPTER_PROPERTIES::shader_formats).

#ifndef CRGPU_TEST_SHADERS_H
#define CRGPU_TEST_SHADERS_H

#include "crgpu.h"
#include <stdint.h>

#include "crgpu_test_objects_draw_vert.spv.inc"
#include "crgpu_test_objects_draw_frag.spv.inc"
#include "crgpu_test_objects_clip_vert.spv.inc"
#include "crgpu_test_objects_clip_frag.spv.inc"
#include "crgpu_test_objects_depth_read_frag.spv.inc"
#include "crgpu_test_objects_dual_source_frag.spv.inc"
#include "crgpu_test_objects_two_targets_frag.spv.inc"
#include "crgpu_test_objects_border_comp.spv.inc"
#include "crgpu_test_objects_border_compare_comp.spv.inc"
#include "crgpu_test_objects_immutable_comp.spv.inc"
#include "crgpu_test_objects_immutable_set1_comp.spv.inc"
#include "crgpu_test_objects_draw_mesh.spv.inc"
#include "crgpu_test_objects_clip_mesh.spv.inc"
#include "crgpu_test_objects_task_cull_task.spv.inc"
#include "crgpu_test_objects_task_cull_mesh.spv.inc"
#include "crgpu_test_objects_task_grid_task.spv.inc"
#include "crgpu_test_objects_task_grid_mesh.spv.inc"
#include "crgpu_test_objects_task_big_task.spv.inc"
#include "crgpu_test_objects_task_big_mesh.spv.inc"
#include "crgpu_test_objects_task_color_frag.spv.inc"
#include "crgpu_test_objects_double_comp.spv.inc"
#include "crgpu_test_objects_first_use_comp.spv.inc"
#include "crgpu_test_objects_dispatch_ids_comp.spv.inc"
#include "crgpu_test_objects_dispatch_args_comp.spv.inc"
#include "crgpu_test_objects_dispatch_count_comp.spv.inc"
#include "crgpu_test_objects_dynamic_comp.spv.inc"
#include "crgpu_test_objects_dynamic_vert.spv.inc"
#include "crgpu_test_objects_dynamic_frag.spv.inc"
#include "crgpu_test_objects_range_comp.spv.inc"
#include "crgpu_test_rq_trace.spv.inc"
#include "crgpu_test_rq_shadow.spv.inc"
#include "crgpu_test_rq_shadow_vert.spv.inc"
#include "crgpu_test_rq_instances_row64.spv.inc"
#include "crgpu_test_rq_instances_col72.spv.inc"
#include "crgpu_test_bindings_vert.spv.inc"
#include "crgpu_test_bindings_whole_frag.spv.inc"
#include "crgpu_test_bindings_part_frag.spv.inc"
#include "crgpu_test_bindings_extra_frag.spv.inc"
#include "crgpu_test_bindings_type_frag.spv.inc"
#include "crgpu_test_bindings_count_frag.spv.inc"
#include "crgpu_test_bindings_whole_comp.spv.inc"
#include "crgpu_test_bindings_part_comp.spv.inc"
#include "crgpu_test_bindings_extra_comp.spv.inc"
#include "crgpu_test_bindings_type_comp.spv.inc"
#include "crgpu_test_bindings_none_comp.spv.inc"
#include "crgpu_test_objects_caps_load_float_comp.spv.inc"
#include "crgpu_test_objects_caps_load_uint_comp.spv.inc"
#include "crgpu_test_objects_caps_load_sint_comp.spv.inc"
#include "crgpu_test_objects_caps_sample_comp.spv.inc"
#include "crgpu_test_objects_caps_store_float_comp.spv.inc"
#include "crgpu_test_objects_caps_store_uint_comp.spv.inc"
#include "crgpu_test_objects_caps_store_sint_comp.spv.inc"
#include "crgpu_test_objects_caps_rw_float_comp.spv.inc"
#include "crgpu_test_objects_caps_rw_uint_comp.spv.inc"
#include "crgpu_test_objects_caps_rw_sint_comp.spv.inc"
#include "crgpu_test_objects_caps_vert.spv.inc"
#include "crgpu_test_objects_caps_color_float_frag.spv.inc"
#include "crgpu_test_objects_caps_color_uint_frag.spv.inc"
#include "crgpu_test_objects_caps_color_sint_frag.spv.inc"
#include "crgpu_test_objects_caps_vertex_float_vert.spv.inc"
#include "crgpu_test_objects_caps_vertex_uint_vert.spv.inc"
#include "crgpu_test_objects_caps_vertex_sint_vert.spv.inc"
#include "crgpu_test_objects_caps_vertex_float_frag.spv.inc"
#include "crgpu_test_objects_caps_vertex_uint_frag.spv.inc"
#include "crgpu_test_objects_caps_vertex_sint_frag.spv.inc"
#if CARROTTUS_TEST_SHADERS_DXIL
#include "crgpu_test_objects_draw_vert.dxil.inc"
#include "crgpu_test_objects_draw_frag.dxil.inc"
#include "crgpu_test_objects_clip_vert.dxil.inc"
#include "crgpu_test_objects_clip_frag.dxil.inc"
#include "crgpu_test_objects_depth_read_frag.dxil.inc"
#include "crgpu_test_objects_dual_source_frag.dxil.inc"
#include "crgpu_test_objects_two_targets_frag.dxil.inc"
#include "crgpu_test_objects_border_comp.dxil.inc"
#include "crgpu_test_objects_border_compare_comp.dxil.inc"
#include "crgpu_test_objects_immutable_comp.dxil.inc"
#include "crgpu_test_objects_immutable_set1_comp.dxil.inc"
#include "crgpu_test_objects_draw_mesh.dxil.inc"
#include "crgpu_test_objects_clip_mesh.dxil.inc"
#include "crgpu_test_objects_task_cull_task.dxil.inc"
#include "crgpu_test_objects_task_cull_mesh.dxil.inc"
#include "crgpu_test_objects_task_grid_task.dxil.inc"
#include "crgpu_test_objects_task_grid_mesh.dxil.inc"
#include "crgpu_test_objects_task_big_task.dxil.inc"
#include "crgpu_test_objects_task_big_mesh.dxil.inc"
#include "crgpu_test_objects_task_color_frag.dxil.inc"
#include "crgpu_test_objects_double_comp.dxil.inc"
#include "crgpu_test_objects_first_use_comp.dxil.inc"
#include "crgpu_test_objects_dispatch_ids_comp.dxil.inc"
#include "crgpu_test_objects_dispatch_args_comp.dxil.inc"
#include "crgpu_test_objects_dispatch_count_comp.dxil.inc"
#include "crgpu_test_objects_dynamic_comp.dxil.inc"
#include "crgpu_test_objects_dynamic_vert.dxil.inc"
#include "crgpu_test_objects_dynamic_frag.dxil.inc"
#include "crgpu_test_objects_range_comp.dxil.inc"
#include "crgpu_test_rq_trace.dxil.inc"
#include "crgpu_test_rq_shadow.dxil.inc"
#include "crgpu_test_rq_shadow_vert.dxil.inc"
#include "crgpu_test_rq_instances_row64.dxil.inc"
#include "crgpu_test_rq_instances_col72.dxil.inc"
#include "crgpu_test_bindings_vert.dxil.inc"
#include "crgpu_test_bindings_whole_frag.dxil.inc"
#include "crgpu_test_bindings_part_frag.dxil.inc"
#include "crgpu_test_bindings_extra_frag.dxil.inc"
#include "crgpu_test_bindings_type_frag.dxil.inc"
#include "crgpu_test_bindings_count_frag.dxil.inc"
#include "crgpu_test_bindings_whole_comp.dxil.inc"
#include "crgpu_test_bindings_part_comp.dxil.inc"
#include "crgpu_test_bindings_extra_comp.dxil.inc"
#include "crgpu_test_bindings_type_comp.dxil.inc"
#include "crgpu_test_bindings_none_comp.dxil.inc"
#include "crgpu_test_objects_caps_load_float_comp.dxil.inc"
#include "crgpu_test_objects_caps_load_uint_comp.dxil.inc"
#include "crgpu_test_objects_caps_load_sint_comp.dxil.inc"
#include "crgpu_test_objects_caps_sample_comp.dxil.inc"
#include "crgpu_test_objects_caps_store_float_comp.dxil.inc"
#include "crgpu_test_objects_caps_store_uint_comp.dxil.inc"
#include "crgpu_test_objects_caps_store_sint_comp.dxil.inc"
#include "crgpu_test_objects_caps_rw_float_comp.dxil.inc"
#include "crgpu_test_objects_caps_rw_uint_comp.dxil.inc"
#include "crgpu_test_objects_caps_rw_sint_comp.dxil.inc"
#include "crgpu_test_objects_caps_vert.dxil.inc"
#include "crgpu_test_objects_caps_color_float_frag.dxil.inc"
#include "crgpu_test_objects_caps_color_uint_frag.dxil.inc"
#include "crgpu_test_objects_caps_color_sint_frag.dxil.inc"
#include "crgpu_test_objects_caps_vertex_float_vert.dxil.inc"
#include "crgpu_test_objects_caps_vertex_uint_vert.dxil.inc"
#include "crgpu_test_objects_caps_vertex_sint_vert.dxil.inc"
#include "crgpu_test_objects_caps_vertex_float_frag.dxil.inc"
#include "crgpu_test_objects_caps_vertex_uint_frag.dxil.inc"
#include "crgpu_test_objects_caps_vertex_sint_frag.dxil.inc"
#define CRGPU_TEST_DXIL(name) name##_dxil, name##_dxil_size
#else
#define CRGPU_TEST_DXIL(name) NULL, 0
#endif
#if CARROTTUS_TEST_SHADERS_METALLIB
#include "crgpu_test_objects_draw_vert.metallib.inc"
#include "crgpu_test_objects_draw_frag.metallib.inc"
#include "crgpu_test_objects_clip_vert.metallib.inc"
#include "crgpu_test_objects_clip_frag.metallib.inc"
#include "crgpu_test_objects_depth_read_frag.metallib.inc"
#include "crgpu_test_objects_dual_source_frag.metallib.inc"
#include "crgpu_test_objects_two_targets_frag.metallib.inc"
#include "crgpu_test_objects_border_comp.metallib.inc"
#include "crgpu_test_objects_border_compare_comp.metallib.inc"
#include "crgpu_test_objects_immutable_comp.metallib.inc"
#include "crgpu_test_objects_immutable_set1_comp.metallib.inc"
#include "crgpu_test_objects_draw_mesh.metallib.inc"
#include "crgpu_test_objects_clip_mesh.metallib.inc"
#include "crgpu_test_objects_task_cull_task.metallib.inc"
#include "crgpu_test_objects_task_cull_mesh.metallib.inc"
#include "crgpu_test_objects_task_grid_task.metallib.inc"
#include "crgpu_test_objects_task_grid_mesh.metallib.inc"
#include "crgpu_test_objects_task_big_task.metallib.inc"
#include "crgpu_test_objects_task_big_mesh.metallib.inc"
#include "crgpu_test_objects_task_color_frag.metallib.inc"
#include "crgpu_test_objects_double_comp.metallib.inc"
#include "crgpu_test_objects_first_use_comp.metallib.inc"
#include "crgpu_test_objects_dispatch_ids_comp.metallib.inc"
#include "crgpu_test_objects_dispatch_args_comp.metallib.inc"
#include "crgpu_test_objects_dispatch_count_comp.metallib.inc"
#include "crgpu_test_objects_dynamic_comp.metallib.inc"
#include "crgpu_test_objects_dynamic_vert.metallib.inc"
#include "crgpu_test_objects_dynamic_frag.metallib.inc"
#include "crgpu_test_objects_range_comp.metallib.inc"
#include "crgpu_test_rq_trace.metallib.inc"
#include "crgpu_test_rq_shadow.metallib.inc"
#include "crgpu_test_rq_shadow_vert.metallib.inc"
#include "crgpu_test_rq_instances_row64.metallib.inc"
#include "crgpu_test_rq_instances_col72.metallib.inc"
#include "crgpu_test_bindings_vert.metallib.inc"
#include "crgpu_test_bindings_whole_frag.metallib.inc"
#include "crgpu_test_bindings_part_frag.metallib.inc"
#include "crgpu_test_bindings_extra_frag.metallib.inc"
#include "crgpu_test_bindings_type_frag.metallib.inc"
#include "crgpu_test_bindings_count_frag.metallib.inc"
#include "crgpu_test_bindings_whole_comp.metallib.inc"
#include "crgpu_test_bindings_part_comp.metallib.inc"
#include "crgpu_test_bindings_extra_comp.metallib.inc"
#include "crgpu_test_bindings_type_comp.metallib.inc"
#include "crgpu_test_bindings_none_comp.metallib.inc"
#include "crgpu_test_objects_caps_load_float_comp.metallib.inc"
#include "crgpu_test_objects_caps_load_uint_comp.metallib.inc"
#include "crgpu_test_objects_caps_load_sint_comp.metallib.inc"
#include "crgpu_test_objects_caps_sample_comp.metallib.inc"
#include "crgpu_test_objects_caps_store_float_comp.metallib.inc"
#include "crgpu_test_objects_caps_store_uint_comp.metallib.inc"
#include "crgpu_test_objects_caps_store_sint_comp.metallib.inc"
#include "crgpu_test_objects_caps_rw_float_comp.metallib.inc"
#include "crgpu_test_objects_caps_rw_uint_comp.metallib.inc"
#include "crgpu_test_objects_caps_rw_sint_comp.metallib.inc"
#include "crgpu_test_objects_caps_vert.metallib.inc"
#include "crgpu_test_objects_caps_color_float_frag.metallib.inc"
#include "crgpu_test_objects_caps_color_uint_frag.metallib.inc"
#include "crgpu_test_objects_caps_color_sint_frag.metallib.inc"
#include "crgpu_test_objects_caps_vertex_float_vert.metallib.inc"
#include "crgpu_test_objects_caps_vertex_uint_vert.metallib.inc"
#include "crgpu_test_objects_caps_vertex_sint_vert.metallib.inc"
#include "crgpu_test_objects_caps_vertex_float_frag.metallib.inc"
#include "crgpu_test_objects_caps_vertex_uint_frag.metallib.inc"
#include "crgpu_test_objects_caps_vertex_sint_frag.metallib.inc"
#define CRGPU_TEST_METALLIB(name) name##_metallib, name##_metallib_size
#else
#define CRGPU_TEST_METALLIB(name) NULL, 0
#endif

// One shader: its entry point (the source's stem), stage and workgroup
// size, and its code in each format the build made.
typedef struct crgpu_test_shader {
	const char *entry_point;
	CRGPU_SHADER_STAGE stage;
	uint32_t workgroup_size[3];
	const uint32_t *spirv;
	uint64_t spirv_size;
	const uint32_t *dxil;
	uint64_t dxil_size;
	const uint32_t *metallib;
	uint64_t metallib_size;
} crgpu_test_shader;

#define CRGPU_TEST_SHADER(name, entry, stage, x, y, z) \
	{entry, stage, {x, y, z}, name##_spirv, name##_spirv_size, CRGPU_TEST_DXIL(name), CRGPU_TEST_METALLIB(name)}

static const crgpu_test_shader crgpu_test_objects_draw_vert =
    CRGPU_TEST_SHADER(crgpu_test_objects_draw_vert, "objects_draw_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_draw_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_draw_frag, "objects_draw_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_clip_vert =
    CRGPU_TEST_SHADER(crgpu_test_objects_clip_vert, "objects_clip_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_clip_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_clip_frag, "objects_clip_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_depth_read_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_depth_read_frag, "objects_depth_read_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_dual_source_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_dual_source_frag, "objects_dual_source_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_two_targets_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_two_targets_frag, "objects_two_targets_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_border_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_border_comp, "objects_border_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_border_compare_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_border_compare_comp, "objects_border_compare_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_immutable_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_immutable_comp, "objects_immutable_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_immutable_set1_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_immutable_set1_comp, "objects_immutable_set1_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_draw_mesh =
    CRGPU_TEST_SHADER(crgpu_test_objects_draw_mesh, "objects_draw_mesh", CRGPU_SHADER_STAGE_MESH, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_clip_mesh =
    CRGPU_TEST_SHADER(crgpu_test_objects_clip_mesh, "objects_clip_mesh", CRGPU_SHADER_STAGE_MESH, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_task_cull_task =
    CRGPU_TEST_SHADER(crgpu_test_objects_task_cull_task, "objects_task_cull_task", CRGPU_SHADER_STAGE_TASK, 32, 1, 1);
static const crgpu_test_shader crgpu_test_objects_task_cull_mesh =
    CRGPU_TEST_SHADER(crgpu_test_objects_task_cull_mesh, "objects_task_cull_mesh", CRGPU_SHADER_STAGE_MESH, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_task_grid_task =
    CRGPU_TEST_SHADER(crgpu_test_objects_task_grid_task, "objects_task_grid_task", CRGPU_SHADER_STAGE_TASK, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_task_grid_mesh =
    CRGPU_TEST_SHADER(crgpu_test_objects_task_grid_mesh, "objects_task_grid_mesh", CRGPU_SHADER_STAGE_MESH, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_task_big_task =
    CRGPU_TEST_SHADER(crgpu_test_objects_task_big_task, "objects_task_big_task", CRGPU_SHADER_STAGE_TASK, 128, 1, 1);
static const crgpu_test_shader crgpu_test_objects_task_big_mesh =
    CRGPU_TEST_SHADER(crgpu_test_objects_task_big_mesh, "objects_task_big_mesh", CRGPU_SHADER_STAGE_MESH, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_task_color_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_task_color_frag, "objects_task_color_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_double_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_double_comp, "objects_double_comp", CRGPU_SHADER_STAGE_COMPUTE, 64, 1, 1);
static const crgpu_test_shader crgpu_test_objects_first_use_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_first_use_comp, "objects_first_use_comp", CRGPU_SHADER_STAGE_COMPUTE, 8, 8, 1);
static const crgpu_test_shader crgpu_test_objects_dispatch_ids_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_dispatch_ids_comp, "objects_dispatch_ids_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_dispatch_args_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_dispatch_args_comp, "objects_dispatch_args_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_dispatch_count_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_dispatch_count_comp, "objects_dispatch_count_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_dynamic_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_dynamic_comp, "objects_dynamic_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_dynamic_vert =
    CRGPU_TEST_SHADER(crgpu_test_objects_dynamic_vert, "objects_dynamic_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_dynamic_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_dynamic_frag, "objects_dynamic_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_range_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_range_comp, "objects_range_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_rq_trace =
    CRGPU_TEST_SHADER(crgpu_test_rq_trace, "rq_trace", CRGPU_SHADER_STAGE_COMPUTE, 8, 8, 1);
static const crgpu_test_shader crgpu_test_rq_shadow =
    CRGPU_TEST_SHADER(crgpu_test_rq_shadow, "rq_shadow", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_rq_shadow_vert =
    CRGPU_TEST_SHADER(crgpu_test_rq_shadow_vert, "rq_shadow_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_rq_instances_row64 =
    CRGPU_TEST_SHADER(crgpu_test_rq_instances_row64, "rq_instances_row64", CRGPU_SHADER_STAGE_COMPUTE, 64, 1, 1);
static const crgpu_test_shader crgpu_test_rq_instances_col72 =
    CRGPU_TEST_SHADER(crgpu_test_rq_instances_col72, "rq_instances_col72", CRGPU_SHADER_STAGE_COMPUTE, 64, 1, 1);
// Every binding of a set (card S27): crgpu_objects_test's test_set_bindings.
static const crgpu_test_shader crgpu_test_bindings_vert =
    CRGPU_TEST_SHADER(crgpu_test_bindings_vert, "bindings_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_bindings_whole_frag =
    CRGPU_TEST_SHADER(crgpu_test_bindings_whole_frag, "bindings_whole_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_bindings_part_frag =
    CRGPU_TEST_SHADER(crgpu_test_bindings_part_frag, "bindings_part_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_bindings_extra_frag =
    CRGPU_TEST_SHADER(crgpu_test_bindings_extra_frag, "bindings_extra_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_bindings_type_frag =
    CRGPU_TEST_SHADER(crgpu_test_bindings_type_frag, "bindings_type_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_bindings_count_frag =
    CRGPU_TEST_SHADER(crgpu_test_bindings_count_frag, "bindings_count_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_bindings_whole_comp =
    CRGPU_TEST_SHADER(crgpu_test_bindings_whole_comp, "bindings_whole_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_bindings_part_comp =
    CRGPU_TEST_SHADER(crgpu_test_bindings_part_comp, "bindings_part_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_bindings_extra_comp =
    CRGPU_TEST_SHADER(crgpu_test_bindings_extra_comp, "bindings_extra_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_bindings_type_comp =
    CRGPU_TEST_SHADER(crgpu_test_bindings_type_comp, "bindings_type_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_bindings_none_comp =
    CRGPU_TEST_SHADER(crgpu_test_bindings_none_comp, "bindings_none_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
// Each format capability an adapter reports, used (card S51): crgpu_objects_test's test_format_capabilities.
static const crgpu_test_shader crgpu_test_objects_caps_load_float_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_load_float_comp, "objects_caps_load_float_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_load_uint_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_load_uint_comp, "objects_caps_load_uint_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_load_sint_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_load_sint_comp, "objects_caps_load_sint_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_sample_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_sample_comp, "objects_caps_sample_comp", CRGPU_SHADER_STAGE_COMPUTE, 1, 1, 1);
static const crgpu_test_shader crgpu_test_objects_caps_store_float_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_store_float_comp, "objects_caps_store_float_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_store_uint_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_store_uint_comp, "objects_caps_store_uint_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_store_sint_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_store_sint_comp, "objects_caps_store_sint_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_rw_float_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_rw_float_comp, "objects_caps_rw_float_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_rw_uint_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_rw_uint_comp, "objects_caps_rw_uint_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_rw_sint_comp =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_rw_sint_comp, "objects_caps_rw_sint_comp", CRGPU_SHADER_STAGE_COMPUTE, 4, 4, 1);
static const crgpu_test_shader crgpu_test_objects_caps_vert =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_vert, "objects_caps_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_color_float_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_color_float_frag, "objects_caps_color_float_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_color_uint_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_color_uint_frag, "objects_caps_color_uint_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_color_sint_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_color_sint_frag, "objects_caps_color_sint_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_vertex_float_vert =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_vertex_float_vert, "objects_caps_vertex_float_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_vertex_uint_vert =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_vertex_uint_vert, "objects_caps_vertex_uint_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_vertex_sint_vert =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_vertex_sint_vert, "objects_caps_vertex_sint_vert", CRGPU_SHADER_STAGE_VERTEX, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_vertex_float_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_vertex_float_frag, "objects_caps_vertex_float_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_vertex_uint_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_vertex_uint_frag, "objects_caps_vertex_uint_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);
static const crgpu_test_shader crgpu_test_objects_caps_vertex_sint_frag =
    CRGPU_TEST_SHADER(crgpu_test_objects_caps_vertex_sint_frag, "objects_caps_vertex_sint_frag", CRGPU_SHADER_STAGE_FRAGMENT, 0, 0, 0);

// [shader]'s module desc in [format] (one of the adapter's shader_formats),
// with [debug_name]. code is NULL when the build made no code in [format].
static inline crgpu_shader_module_desc crgpu_test_module_desc(
    const crgpu_test_shader *shader,
    CRGPU_SHADER_FORMAT format,
    const char *debug_name) {
	crgpu_shader_module_desc desc = {0};
	desc.base.type                  = CR_STRUCT_TYPE_GPU_SHADER_MODULE_DESC;
	desc.stage                      = shader->stage;
	desc.format                     = format;
	desc.entry_point                = shader->entry_point;
	desc.workgroup_size[0]          = shader->workgroup_size[0];
	desc.workgroup_size[1]          = shader->workgroup_size[1];
	desc.workgroup_size[2]          = shader->workgroup_size[2];
	desc.debug_name                 = debug_name;
	switch (format) {
	case CRGPU_SHADER_FORMAT_SPIRV:
		desc.code      = shader->spirv;
		desc.code_size = shader->spirv_size;
		break;
	case CRGPU_SHADER_FORMAT_DXIL:
		desc.code      = shader->dxil;
		desc.code_size = shader->dxil_size;
		break;
	case CRGPU_SHADER_FORMAT_METALLIB:
		desc.code      = shader->metallib;
		desc.code_size = shader->metallib_size;
		break;
	default:
		break;
	}
	return desc;
}

// The one format an adapter's shader_formats names.
static inline CRGPU_SHADER_FORMAT crgpu_test_shader_format(uint32_t shader_formats) {
	for (CRGPU_SHADER_FORMAT format = CRGPU_SHADER_FORMAT_SPIRV; format <= CRGPU_SHADER_FORMAT_METALLIB; ++format)
		if (shader_formats & (1u << format))
			return format;
	return CRGPU_SHADER_FORMAT_NONE;
}

#endif
