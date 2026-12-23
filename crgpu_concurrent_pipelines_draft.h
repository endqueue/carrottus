/*
 * crgpu_concurrent_pipelines_draft.h - Carrottus GPU: shader modules,
 * descriptor set layouts, samplers and pipelines made on one device from
 * several threads at once (card S100).
 *
 * DRAFT, not approved. Version 5, 2026-12-22 (1, then lenses 1 to 4). Not built, not in any target.
 * Card S100, decided 2026-12-01 with the user (as recommended: "words and
 * locks, no ABI break; TSan"), widened 2026-12-22 (descriptor set layouts
 * and samplers made concurrently too, with shader modules and pipelines).
 * No version raise while carrottus' 0.7.0 is untagged (card X2).
 *
 * Written unattended on the Fedora desktop (X64) against include/crgpu.h
 * and include/crcore.h as read on 2026-12-22 (carrottus 0.7.0, untagged,
 * commit 36987f1; HEAD 1ed6efb changes nothing under include/, src/,
 * tests/ or abi.txt): crcore.h's "Threads" (106 to 135), M3 (1018 to 1025)
 * and the allocator's rules (1205 to 1213); crgpu.h's @par Threads (17 to
 * 25), the calls already marked Thread: (248, 1161 to 1446, 1614, 2091 to
 * 2133, 7816, 7894, 9729),
 * crgpu_descriptor_set_layout_create() (5185 to 5281),
 * crgpu_sampler_create() (5596 to 5630), crgpu_shader_module_create()
 * (6558 to 6631), crgpu_graphics_pipeline_create() (7119 to 7258),
 * crgpu_compute_pipeline_create() (9172 to 9216); and every backend's code
 * under them (the record, prompts/owed_drafts_18_s100_record.md, lists each
 * shared read and write by file and line). Vulkan's is read and its rule
 * checked against the Vulkan specification; D3D12's and Metal's are read,
 * not run: "Not verified yet".
 *
 * Every item below is marked [ADDED], [CHANGED] or [REMOVED]; nothing
 * unmarked changes. Every change is a comment (a Thread: line, a
 * paragraph); the ten declarations are repeated unchanged so their
 * comments sit on them, and the file compiles after the real header with
 *   clang -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * and the same with gcc and g++, after crgpu.h (Vulkan's definitions, as
 * the build machine's). Each [CHANGED] declaration's comment is given whole
 * as it would read.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * A pipeline is made when its shaders and states are known, never inside a
 * frame (CONVENTIONS.md, "The GPU's own costs"): a driver's compile is
 * milliseconds to seconds. A caller that learns which pipeline it needs
 * only while it records must make it then, and today it can do so only on the thread that records
 * and submits: every call taking the device is a use of the device, one
 * caller at a time (crcore.h, "Threads"), so a compile on another thread
 * would stall every recording, submission and wait for its length. All
 * three graphics APIs let a device make these objects from any thread while
 * it records and submits on others (Vulkan's external synchronization
 * lists none of these creates' parameters but a pipeline cache, never
 * passed; D3D12's device is free-threaded; Metal's MTLDevice, MTLLibrary
 * and MTLFunction are Sendable: "Compared", below). So this lifts
 * Carrottus GPU's own rule for these calls only, and states what the
 * backends then guard. Nothing else changes: no declaration, no result
 * code, no layout.
 *
 * Which calls (settled 2026-12-22 with the user: layouts and samplers in):
 * a pipeline's inputs, and the pipeline. Shader modules; descriptor set
 * layouts with their immutable samplers; samplers (an immutable sampler's
 * desc is a sampler's, and a caller making a layout off the drawing thread
 * makes its samplers there too); graphics pipelines (mesh, task, geometry
 * and tessellation stages included: they are graphics pipelines); compute
 * pipelines; and the five destroys. The header has no other pipeline kind.
 * Out, with why: descriptor pools, descriptor set creation and
 * crgpu_device_update_descriptor_sets() (Metal writes a set through its
 * layout's one MTLArgumentEncoder, which is not thread-safe, so these stay
 * device calls ordered with each other: a change would need a lock there,
 * a card of its own); buffers, images, heaps, views, acceleration
 * structures, fences (not a pipeline's inputs; no caller has asked);
 * the render-pass layout of card S78, not built (Q1).
 *
 * ---------------------------------------------------------------------------
 * [CHANGED] crgpu.h, the file comment's @par Threads, whole
 * ---------------------------------------------------------------------------
 *
 * @par Threads
 * The library rule holds (@ref cr_threads "Threads", crcore.h): every
 * handle - an instance, a device, a queue, a command allocator, a command
 * list, a swap chain - is used by one caller at a time, on every backend,
 * whatever the graphics API underneath would allow. A `crgpu_command_list_*` call
 * is a use of the command list it records into. What Carrottus GPU keeps behind
 * the handles (an adapter's one device, a device's descriptor budget, the
 * bindless table, D3D12's shared descriptor heaps) it guards itself. The
 * calls that may overlap others on one object say so with `Thread:`.
 *
 * [ADDED] The device's pipeline-making calls are such an exception (card
 * S100): crgpu_shader_module_create(), crgpu_descriptor_set_layout_create(),
 * crgpu_sampler_create(), crgpu_graphics_pipeline_create(),
 * crgpu_compute_pipeline_create() and their five destroys. Each may overlap
 * any call on the same device, and on any object made from it, except
 * crgpu_device_destroy(): the others of these calls on any number of
 * threads, a recording, a submission, a wait, a present,
 * cr_debug_name_set() on the device, every other device call. So a
 * driver's compile may run on a thread of the caller's while another
 * records and submits. Three rules go with it, on every backend:
 * - The objects a call reads are the caller's to keep alive and unchanged
 *   until it returns (the caller orders the return before a destroy: a
 *   fence, a lock, a join): `desc` and what it points to, and for a
 *   pipeline the modules and layouts it names. Any number of calls may
 *   read one module or layout at once (two pipelines made from one vertex
 *   module). A pipeline create naming a layout may overlap
 *   crgpu_descriptor_set_create() and crgpu_device_update_descriptor_sets()
 *   with sets of that layout, and any other call on its modules and
 *   layouts but their destroys; those two stay ordered with each other as
 *   device calls. A
 *   destroy of an object a call is reading is undefined and not checked,
 *   as any use of a destroyed handle is. A pipeline needs no module once
 *   made, so a module may be destroyed after the pipelines made from it;
 *   a layout keeps its own rule (crgpu_descriptor_set_layout_destroy()).
 * - Each object such a call makes or destroys is still used by one caller
 *   at a time: the handle a create returns, and the handle a destroy
 *   takes, which no other call may be using.
 * - What the calls share behind the handles is Carrottus GPU's to guard
 *   (a Debug build's count of live objects and its quarantine of destroyed
 *   blocks), and no lock of Carrottus GPU's is held while the graphics API
 *   compiles or while the caller's allocator is called. A failure on one
 *   thread changes nothing another thread sees: the failed call leaves no
 *   handle and nothing taken, as every create's.
 * The caller's CR_ALLOCATOR is then called from several threads at once,
 * as crcore.h already allows; an allocator that can't take it is kept to
 * one thread by the caller (crcore.h, the allocator's rules). These calls
 * never return CR_RESULT_GPU_DEVICE_LOST: on a lost device a create may
 * succeed, or fail with a result it lists (CR_RESULT_API_SPECIFIC_FAILURE,
 * CR_RESULT_OUT_OF_MEMORY; on Metal a module's
 * CR_RESULT_GPU_INVALID_SHADER_CODE), and the loss is reported by the calls
 * that list it. Carrottus GPU keeps nothing one create writes and another
 * reads; but a device the graphics API loses during one thread's call (a
 * driver's fault in a compile among the causes) is lost for every thread.
 * A Debug build's overlap
 * check (today a queue's only) never opens on these calls, as on any
 * call marked `Thread:` (CONVENTIONS.md, "Thread rules").
 *
 * ---------------------------------------------------------------------------
 * [CHANGED] crgpu.h, the ten declarations, each comment whole
 * ---------------------------------------------------------------------------
 *
 * Each comment as crgpu.h has it today with its Thread: line [ADDED]
 * before its first @param (and, on crgpu_shader_module_destroy(), the
 * paragraph on what a pipeline keeps). The declarations themselves are
 * unchanged, repeated so the comments sit on them; C and C++ take a
 * compatible redeclaration.
 *
 * A destroy took its own handle and so could already overlap the device's
 * calls under crcore.h's "Threads" (different objects are independent);
 * what its line adds is that it may overlap the creates too, which it
 * couldn't while those were uses of the device that ordered it.
 *
 * (Vulkan: "A shader module can be destroyed while pipelines created using
 * its shaders are still in use" (vkDestroyShaderModule). D3D12: read in the
 * source, not quoted, Not verified yet: the bytecode is passed to
 * CreatePipelineState and kept by nothing of ours. Metal: "release any
 * strong references to them after you finish creating pipeline instances"
 * (MTLFunction's page), Not verified yet.)
 *
 */

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 5268)
 * @brief Creates a descriptor set layout: the fixed list of binding slots a
 * descriptor set exposes to shaders.
 *
 * The layout cannot be changed after creation. Pass it to a pipeline desc to
 * declare the binding shape the pipeline expects. The caller owns the returned
 * layout and releases it with crgpu_descriptor_set_layout_destroy().
 *
 * Backend mapping:
 * - Vulkan: creates a VkDescriptorSetLayout.
 * - Metal: creates an MTLArgumentEncoder describing the bindings.
 * - D3D12: creates no native object; records each binding's offset into the
 *   set's CBV/SRV/UAV and sampler heap ranges.
 *
 * A crgpu_descriptor_set_layout_immutable_samplers_desc chained on
 * `desc->base.next` gives some SAMPLER and COMBINED_IMAGE_SAMPLER bindings
 * samplers fixed for the layout's life (immutable samplers, card S90). The
 * layout makes those samplers from their descs and destroys them in
 * crgpu_descriptor_set_layout_destroy(), whose rule (every set and pipeline
 * made with the layout destroyed first) keeps them valid while used.
 *
 * @note On Metal every texture binding is declared as a 2D texture.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"). `desc` and
 * what it points to are read until the call returns.
 *
 * @param[in]  device     Device the layout is created on.
 * @param[in]  desc       Binding slots to declare. The struct, its chain,
 *                        its `debug_name` string and every sampler desc an
 *                        immutable samplers desc points to are read during
 *                        the call only; none needs to outlive it.
 * @param[out] out_layout Receives the new layout on success. Not written on
 *                        failure.
 *
 * @retval CR_SUCCESS The layout was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC; or, checked with
 *         the immutable samplers' own (below), a sampler desc's type is not
 *         CR_STRUCT_TYPE_GPU_SAMPLER_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` holds a
 *         struct other than crgpu_descriptor_set_layout_immutable_samplers_desc
 *         (since 0.7.0); or, checked with the immutable samplers' own, a
 *         sampler desc's `base.next` is not NULL.
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN The immutable samplers desc
 *         appears twice in the chain. Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_layout` is NULL.
 * @retval CR_RESULT_GPU_TOO_MANY_DESCRIPTOR_BINDINGS `desc->binding_count`
 *         exceeds CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET.
 * @retval CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE A
 *         binding's `descriptor_type` is not a CRGPU_DESCRIPTOR_TYPE
 *         (every backend).
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED A binding's
 *         `descriptor_type` is CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE
 *         and the device wasn't created with CRGPU_FEATURE_RAY_QUERY.
 * @retval CR_RESULT_GPU_DYNAMIC_UNIFORM_BUFFER_ARRAY A binding's
 *         `descriptor_type` is CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
 *         and its `count` is not 1. The bindings are checked in order, each
 *         for the three results above. Since 0.7.0.
 * @retval CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS More bindings are
 *         CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC than the adapter's
 *         CRGPU_ADAPTER_PROPERTIES::max_dynamic_uniform_buffers. Since 0.7.0.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS The immutable samplers desc's
 *         `entry_count` is 0 or more than `desc->binding_count`, or its
 *         `entries` is NULL. Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING An entry names a
 *         binding the layout doesn't declare, a binding whose type is
 *         neither SAMPLER nor COMBINED_IMAGE_SAMPLER, or a binding an
 *         earlier entry named, or has a NULL `samplers`. Every entry is
 *         checked for this, in order, before any sampler desc is read.
 *         Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_BORDER_COLOR A sampler desc's, as
 *         crgpu_sampler_create() refuses it. Each sampler desc is checked
 *         as crgpu_sampler_create() checks its desc (its base, then its
 *         fields), entry by entry and element by element, before anything
 *         native is made. Since 0.7.0.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The native API failed to create the
 *         layout or one of its samplers (Vulkan and Metal only); nothing is
 *         kept.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY.
 *
 * @see crgpu_descriptor_set_layout_destroy()
 */
CR_RESULT crgpu_descriptor_set_layout_create(
    crgpu_device device,
    const crgpu_descriptor_set_layout_desc *desc,
    crgpu_descriptor_set_layout *out_layout);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 5281)
 * @brief Destroys a descriptor set layout.
 *
 * @warning All descriptor sets allocated from this layout, and all pipelines
 * referencing it, must be destroyed before calling this.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"), but no
 * call using this object: no pipeline create or descriptor set create
 * naming it (and, by the @warning above, no set made from it still alive).
 *
 * @param[in] layout Layout to destroy.
 */
void crgpu_descriptor_set_layout_destroy(crgpu_descriptor_set_layout layout);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 5620)
 * @brief Creates a sampler.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"). `desc` and
 * what it points to are read until the call returns.
 *
 * @param[in]  device      Device to create the sampler on.
 * @param[in]  desc        Sampler configuration.
 * @param[out] out_sampler Receives the new sampler on success.
 *
 * @retval CR_SUCCESS The sampler was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_SAMPLER_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_sampler` is NULL.
 * @retval CR_RESULT_GPU_INVALID_BORDER_COLOR An address mode is
 *         CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER and `desc->border_color` is not
 *         a CRGPU_BORDER_COLOR. Since 0.7.0 (card S90).
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * Maps to: VkSamplerCreateInfo::borderColor, VK_BORDER_COLOR_FLOAT_<colour>
 * (Vulkan); D3D12_SAMPLER_DESC::BorderColor as four floats (D3D12);
 * MTLSamplerDescriptor::borderColor (Metal).
 *
 * @see crgpu_sampler_destroy()
 */
CR_RESULT crgpu_sampler_create(
    crgpu_device device,
    const crgpu_sampler_desc *desc,
    crgpu_sampler *out_sampler);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 5630)
 * @brief Destroys a sampler.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"), but no
 * call using this object.
 *
 * @param[in] sampler Sampler to destroy.
 */
void crgpu_sampler_destroy(crgpu_sampler sampler);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 6621)
 * @brief Creates a shader module from code in the device's own shader
 * format. Translates and compiles nothing.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"). `desc` and
 * what it points to are read until the call returns.
 *
 * @param[in]  device     Device to create the module on.
 * @param[in]  desc       The stage, format, code, entry point and workgroup
 *                        size.
 * @param[out] out_module Receives the module; untouched on failure.
 *
 * Checked in this order, on every backend:
 * @retval CR_SUCCESS The module was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_NULL_DESC `desc` is NULL. Or, checked after
 *         CR_RESULT_GPU_FEATURE_NOT_SUPPORTED below (since 0.7.0), a task
 *         stage with no crgpu_shader_module_task_desc chained.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_SHADER_MODULE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` holds a
 *         struct other than a crgpu_shader_module_task_desc, or one with a
 *         stage other than CRGPU_SHADER_STAGE_TASK (since 0.7.0).
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN two of it. Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_module` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SHADER_STAGE `desc->stage` is not one
 *         known stage.
 * @retval CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED `desc->format`
 *         is not in the device's shader_formats (CRGPU_SHADER_FORMAT_NONE
 *         included).
 * @retval CR_RESULT_GPU_NULL_SHADER_CODE `desc->code` is NULL or
 *         `desc->code_size` is 0.
 * @retval CR_RESULT_GPU_INVALID_SHADER_CODE_ALIGNMENT
 *         `desc->code` is not 4-byte aligned, or `desc->code_size` is not a
 *         multiple of 4 for SPIR-V or DXIL.
 * @retval CR_RESULT_GPU_NULL_ENTRY_POINT `desc->entry_point` is
 *         NULL or empty.
 * @retval CR_RESULT_GPU_INVALID_WORKGROUP_SIZE a compute, mesh or
 *         task stage with a 0 in `desc->workgroup_size`, or another stage
 *         with anything but 0.
 * @retval CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED a mesh or task
 *         stage on a device created without CRGPU_FEATURE_MESH_SHADING (a
 *         task stage needs mesh shading first).
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED a task stage on a device
 *         created without CRGPU_FEATURE_TASK_SHADING. Since 0.7.0.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS its payload_size above
 *         CRGPU_TASK_SHADING_LIMITS::max_task_payload_size, or not a
 *         multiple of 4; or a task stage's workgroup_size whose product is
 *         above max_task_workgroup_invocations (worked out in 64 bits).
 *         Since 0.7.0.
 * @retval CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED a geometry stage
 *         on a device created without CRGPU_FEATURE_GEOMETRY_SHADER.
 * @retval CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED a tessellation
 *         control or evaluation stage on a device created without
 *         CRGPU_FEATURE_TESSELLATION.
 * @retval CR_RESULT_GPU_INVALID_SHADER_CODE the code isn't the format
 *         (SPIR-V's magic word, a DXIL container's 'DXBC' and its PSV0 part, a
 *         library Metal refuses).
 * @retval CR_RESULT_GPU_SHADER_ENTRY_POINT_NOT_FOUND the module has
 *         no entry point named `desc->entry_point` for `desc->stage`.
 * @retval CR_RESULT_OUT_OF_MEMORY the copy or the module couldn't be
 *         allocated.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails
 *         otherwise.
 */
CR_RESULT crgpu_shader_module_create(
    crgpu_device device,
    const crgpu_shader_module_desc *desc,
    crgpu_shader_module *out_module);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 6631)
 * @brief Destroys a shader module.
 *
 * [ADDED] A pipeline made from the module keeps nothing of it: the module
 * may be destroyed once the pipelines that name it are made.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"), but no
 * call using this object: no pipeline create naming it.
 *
 * @param[in] shader_module Module to destroy.
 */
void crgpu_shader_module_destroy(crgpu_shader_module shader_module);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 7246)
 * @brief Creates a graphics pipeline.
 *
 * One rule links the stages on every backend, whatever the graphics API
 * underneath matches by: the fragment shader declares the inputs the vertex
 * (or mesh) shader outputs from location 0 up to the last one it reads, each
 * at the same location with the same type and interpolation, whether it
 * reads it or not. It may leave out only the outputs after that. Vulkan and
 * Metal match inputs to outputs by location, but D3D12 matches them by
 * hardware register, in order, so a fragment shader that skips a lower
 * location doesn't link there, and the pipeline fails with
 * CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"), other
 * pipeline creates naming the same modules and layouts included. `desc`,
 * its chain and the modules and layouts it names are read until the call
 * returns, and none of them is destroyed meanwhile. The pipeline needs
 * none of its modules once made (crgpu_shader_module_destroy()); a layout
 * keeps its own rule (crgpu_descriptor_set_layout_destroy()).
 *
 * @param[in]  device       Device to create the pipeline on.
 * @param[in]  desc         Pipeline configuration.
 * @param[out] out_pipeline Receives the new pipeline on success.
 *
 * @retval CR_SUCCESS The pipeline was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in `desc->base.next`'s
 *         chain is none of crgpu_graphics_pipeline_stencil_desc,
 *         crgpu_graphics_pipeline_multisample_desc and
 *         crgpu_graphics_pipeline_color_write_desc (any struct at all
 *         before 0.7.0).
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN The chain holds two of any.
 *         Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_pipeline` is NULL.
 * @retval CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED
 *         Both `desc->vertex_module` and `desc->mesh_module` are NULL; or
 *         `desc->fragment_module` is NULL and `desc->color_attachment_count`
 *         is above 0. Or, checked after CR_RESULT_GPU_INVALID_SAMPLE_COUNT
 *         below, `desc->fragment_module` is NULL and a chained
 *         crgpu_graphics_pipeline_multisample_desc has alpha_to_coverage.
 *         Before 0.7.0 (card S89), any NULL `desc->fragment_module`.
 * @retval CR_RESULT_GPU_INVALID_SHADER_STAGE `desc->vertex_module` and
 *         `desc->mesh_module` are both set. Or, checked after
 *         CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED below (since 0.7.0),
 *         `desc->task_module` is set and `desc->mesh_module` isn't, or
 *         `desc->task_module`'s stage is not CRGPU_SHADER_STAGE_TASK.
 * @retval CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED `desc->mesh_module`
 *         is set and the device wasn't created with
 *         CRGPU_FEATURE_MESH_SHADING.
 * @retval CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS
 *         `desc->color_attachment_count` is above
 *         CRGPU_MAX_COLOR_ATTACHMENTS; or, checked last of the blend
 *         checks (after CR_RESULT_GPU_FEATURE_NOT_SUPPORTED below), an
 *         enabled blend attachment names an SRC1 factor and
 *         `desc->color_attachment_count` is above 1 (since 0.4.0).
 * @retval CR_RESULT_GPU_INVALID_FORMAT A block-compressed (BC or ASTC)
 *         format in the first `desc->color_attachment_count`
 *         `desc->color_attachment_formats`, as `desc->depth_format`, or, with
 *         `desc->vertex_module` set, as the format of one of the first
 *         `desc->vertex_attribute_count` `desc->vertex_attributes`: no API
 *         renders to or fetches vertices from one. Checked in that order,
 *         before any backend translates a format. Since 0.4.0. Or, checked
 *         after every blend check below (the dual-source count included),
 *         the format of one of the first `desc->color_attachment_count`
 *         attachments with blend_enable lacks CRGPU_FORMAT_CAPABILITY_BLEND
 *         on the device's adapter, attachments in index order. Since 0.4.0.
 *         Or, since 0.7.0, a crgpu_graphics_pipeline_stencil_desc is
 *         chained and `desc->depth_format` has no stencil aspect
 *         (CRGPU_FORMAT_UNKNOWN included): checked after
 *         CR_RESULT_GPU_FEATURE_NOT_SUPPORTED below and before
 *         CR_RESULT_GPU_INVALID_STENCIL_OP.
 * @retval CR_RESULT_GPU_DEPTH_BIAS_CLAMP_NOT_SUPPORTED
 *         `desc->depth_bias_clamp` is not 0 and the device wasn't created
 *         with CRGPU_FEATURE_DEPTH_BIAS_CLAMP.
 * @retval CR_RESULT_GPU_INVALID_BLEND_FACTOR A factor of one of the first
 *         `desc->color_attachment_count` blend attachments with
 *         blend_enable is no CRGPU_BLEND_FACTOR. Attachments in index order,
 *         each one's fields in declaration order with its ops. Since 0.4.0.
 * @retval CR_RESULT_GPU_INVALID_BLEND_OP An op of such an attachment is no
 *         CRGPU_BLEND_OP. Since 0.4.0.
 * @retval CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK A
 *         crgpu_graphics_pipeline_color_write_desc is chained and one of its
 *         first `desc->color_attachment_count` masks, in index order, holds
 *         a bit outside CRGPU_COLOR_WRITE_ALL. Since 0.7.0 (card S89).
 * @retval CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED Two of the first
 *         `desc->color_attachment_count` blend attachments differ, or two of
 *         a chained crgpu_graphics_pipeline_color_write_desc's first
 *         `desc->color_attachment_count` masks differ (since 0.7.0, card
 *         S89), and the device wasn't created with
 *         CRGPU_FEATURE_INDEPENDENT_BLEND.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED Such an attachment names an
 *         SRC1 factor and the device wasn't created with
 *         CRGPU_FEATURE_DUAL_SOURCE_BLEND. Since 0.4.0. Or, checked right
 *         after `desc->task_module`'s stage (CR_RESULT_GPU_INVALID_SHADER_STAGE
 *         above), `desc->task_module` is set and the device wasn't created
 *         with CRGPU_FEATURE_TASK_SHADING (unreachable through a module made
 *         on the same device, which was refused; kept for a module of
 *         another device, which is already undefined). Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_STENCIL_OP An operation of the stencil
 *         state is no CRGPU_STENCIL_OP: the front face's then the back's,
 *         each in fail_op, pass_op, depth_fail_op order, its compare_op
 *         checked after its operations. Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_COMPARE_OP A face's compare_op is no
 *         CRGPU_COMPARE_OP, in the order above. Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_SAMPLE_COUNT A
 *         crgpu_graphics_pipeline_multisample_desc is chained and its
 *         `sample_count` is not 1, 2, 4 or 8. Checked after the stencil
 *         state, and before its alpha_to_coverage with no fragment stage
 *         (CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED, above). Since
 *         0.7.0 (card A4).
 * @retval CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED Its `sample_count` is
 *         above 1 and one of the first `desc->color_attachment_count`
 *         colour attachment formats, in index order, then
 *         `desc->depth_format` (unless CRGPU_FORMAT_UNKNOWN), lacks the
 *         count's CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit on the
 *         device's adapter. Since 0.7.0 (card A4).
 * @retval CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS The first
 *         `desc->descriptor_set_layout_count` layouts have more
 *         CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC bindings together
 *         than CRGPU_ADAPTER_PROPERTIES::max_dynamic_uniform_buffers.
 *         Since 0.7.0 (card A3).
 * @retval CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH On Metal, a module's
 *         argument buffer for a set it reads isn't that set's layout
 *         (crgpu_shader_module_desc, "Every binding of a set"): a binding
 *         of the layout left out, one it doesn't hold, or one of another
 *         type or count. Checked for each stage's module and each of its
 *         sets. Not returned by Vulkan or D3D12.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_graphics_pipeline_destroy()
 */
CR_RESULT crgpu_graphics_pipeline_create(
    crgpu_device device,
    const crgpu_graphics_pipeline_desc *desc,
    crgpu_graphics_pipeline *out_pipeline);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 7258)
 * @brief Destroys a graphics pipeline.
 *
 * @warning Command lists that bind the pipeline must have finished executing.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"), but no
 * call using this object.
 *
 * @param[in] pipeline Pipeline to destroy.
 */
void crgpu_graphics_pipeline_destroy(crgpu_graphics_pipeline pipeline);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 9203)
 * @brief Creates a compute pipeline.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"), other
 * pipeline creates naming the same modules and layouts included. `desc`,
 * its chain and the modules and layouts it names are read until the call
 * returns, and none of them is destroyed meanwhile. The pipeline needs
 * none of its modules once made (crgpu_shader_module_destroy()); a layout
 * keeps its own rule (crgpu_descriptor_set_layout_destroy()).
 *
 * @param[in]  device       Device to create the pipeline on.
 * @param[in]  desc         Pipeline configuration.
 * @param[out] out_pipeline Receives the new pipeline on success.
 *
 * @retval CR_SUCCESS The pipeline was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_pipeline` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMPUTE_MODULE `desc->compute_module` is
 *         NULL.
 * @retval CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS The first
 *         `desc->descriptor_set_layout_count` layouts have more
 *         CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC bindings together
 *         than CRGPU_ADAPTER_PROPERTIES::max_dynamic_uniform_buffers.
 *         Since 0.7.0 (card A3).
 * @retval CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH On Metal, the module's
 *         argument buffer for a set it reads isn't that set's layout
 *         (crgpu_shader_module_desc, "Every binding of a set"): a binding
 *         of the layout left out, one it doesn't hold, or one of another
 *         type or count. Checked for each of its sets. Not returned by
 *         Vulkan or D3D12.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_compute_pipeline_destroy()
 */
CR_RESULT crgpu_compute_pipeline_create(
    crgpu_device device,
    const crgpu_compute_pipeline_desc *desc,
    crgpu_compute_pipeline *out_pipeline);

/** [CHANGED] (card S100: Thread: line; read at crgpu.h 9216)
 * @brief Destroys a compute pipeline.
 *
 * @warning Command lists that dispatch against the pipeline must have
 * finished executing.
 *
 * Thread: [ADDED] may overlap any call on the same device and on the
 * objects made from it except crgpu_device_destroy() (card S100; the
 * file's @par Threads, "the device's pipeline-making calls"), but no
 * call using this object.
 *
 * @param[in] pipeline Pipeline to destroy.
 */
void crgpu_compute_pipeline_destroy(crgpu_compute_pipeline pipeline);

/*
 * ---------------------------------------------------------------------------
 * [CHANGED] crcore.h, two Thread: lines
 * ---------------------------------------------------------------------------
 *
 * The allocator's rules (crcore.h, 1205), whole as it would read:
 * - Thread: either function may be called on any thread, and by calls
 *   that overlap: different objects of one instance are independent
 *   (@ref cr_threads "Threads"), [CHANGED] and a call marked `Thread:` may
 *   overlap others on one object (Carrottus GPU's pipeline-making calls on
 *   one device, card S100), so their calls may allocate at once, and a few
 *   calls allocate on a thread that is not the caller's, each marked so in
 *   its module's header (Carrottus Audio's device-event watch, Carrottus
 *   Input's GameInput device callback). An allocator that can't take
 *   overlapping calls is the caller's to keep to itself, by using that
 *   instance and everything made from it one call at a time and leaving
 *   those calls out.
 *
 * M3 and its Thread: line (crcore.h, 1018 to 1025), whole as they would
 * read:
 * - M3. The callback is called inside the call that failed, on the thread
 *   that made it, before the call returns. Calls on different objects may
 *   run at the same time (@ref cr_threads "Threads"), [CHANGED] and so may
 *   the calls marked `Thread:` on one object, so the callback may be
 *   called from several of the caller's threads at once, and must allow
 *   it. Carrottus never calls it from a thread of its own or a platform's.
 *
 * Thread: a message callback is called on the thread of the call that
 * failed, so on several of the caller's threads at once where the caller
 * makes calls on different objects at once [CHANGED], or calls marked
 * `Thread:` on one object at once (M3).
 *
 * (Carrottus GPU sends no message yet, card S10: its backends still print.
 * The words are true of it from the day S10 reaches it, and of Carrottus
 * Files' and Net's marked calls today.)
 *
 * ---------------------------------------------------------------------------
 * What each backend changes (no lock is added, but for Q3 b's around
 * D3D12SerializeRootSignature only; the record lists every read)
 * ---------------------------------------------------------------------------
 *
 * Shared by all three, as they are: the Debug live-object counts
 * (crgpu___live_objects, src/gpu/crgpushared.c 2173 to 2184) under their
 * cr_mutex, taken after the graphics API's create returns and never with
 * another lock held (a leaf); the Debug quarantine's push
 * (src/crallocator.h 140 to 158), lock-free; the device's features, its
 * adapter's facts and its CR_ALLOCATOR, written only by
 * crgpu_device_create(); CR_STALE()'s read of the device's tag, written
 * only by its destroy. The descriptor budget's lock, the bindless lock and
 * D3D12's shader-visible heap and indirect signature locks are not taken
 * by these calls, so no order between locks arises.
 *
 * The one shared write that reaches them is cr_debug_name_set() on the
 * device, which frees the device's name and stores a new one
 * (src/crcore.c 21 to 30, through cr_object_name_set(), src/crallocator.h
 * 295 to 305), now able to overlap them:
 *
 * - Vulkan: each object keeps the device by value, and the five creates
 *   copy it whole (crgpuvulkanshader.c 243, 357, 818;
 *   crgpuvulkandescriptors.c 103, 176), reading the device's name while it
 *   may be replaced. [CHANGED] The five creates copy it through one helper,
 *   crgpuvulkan___device_copy(), which copies every member but
 *   head.debug_name and leaves the copy's NULL, by member or by a memcpy
 *   from the member after it (the head's first, crallocator.h): never a
 *   whole-struct copy then a store of NULL, which still reads it. No
 *   copy's name is read (only the device's own, at its destroy,
 *   crgpuvulkancontext.c 1457), so the other seven copies (buffer 211,
 *   image 216, heap 325, pool 312, command allocator 143, bindless 859,
 *   swap chain 918, ordered with
 *   a rename as device calls) use it too, and no copy holds a name that
 *   dangles after a rename. No lock.
 * - D3D12: the debug layer's message callback (crgpud3d12context.cpp 30 to
 *   45) reads the device's name on any thread: the thread of the D3D12
 *   call that raised the message (a pipeline create's or destroy's, any
 *   other thread's D3D12 call), or one
 *   of the layer's own ("callbacks could be invoked from internal debug
 *   layer threads", Microsoft's D3D12 Message Callback spec), so it races a
 *   rename even today. [CHANGED] It reads a copy of the name made by
 *   crgpu_device_create() before RegisterMessageCallback (today the name
 *   is set at 727, after registering at 699), never written after, and freed
 *   only after UnregisterMessageCallback returns ("won't return until any
 *   outstanding callbacks have completed"; today at 69, the name freed at
 *   646): a renamed device's layer lines keep the name it was created with
 *   (Q2). The source comment at 28 is corrected with it. Objects hold the
 *   device by pointer; nothing else of it is written. No lock. Not
 *   verified yet.
 * - Metal: objects hold the device by pointer and read only what
 *   crgpu_device_create() wrote; MTLDevice's factories are thread-safe.
 *   [CHANGED] Not a lock but the rule of card S53, which a caller's worker
 *   thread with no pool of its own now meets ("Cocoa always expects code to
 *   be executed within an autorelease pool block, otherwise autoreleased
 *   objects do not get released", Apple's Memory Management guide): both
 *   pipeline creates and the layout create make autoreleased objects (the
 *   reflection, MTLVertexDescriptor, NSError; NSMutableArray and
 *   MTLArgumentDescriptor: crgpumetalshader.m 512, 563, 603, 774;
 *   crgpumetaldescriptors.m 294, 323, 351) outside any pool, and the
 *   sampler creates call Metal's factories, which may autorelease within.
 *   So the other four creates get an @autoreleasepool of their own, closed
 *   before the call returns on every path and enclosing every read of the
 *   reflection and the NSError (the failure printf included); the pipeline
 *   creates' work inside it moves to a helper returning its CR_RESULT, so
 *   no goto leaves the pool (crgpumetalshader.m 534 to 545, 618 to 628,
 *   785 to 793 jump today), as the module create's
 *   (crgpumetalshader.m 190). The same guide's note that a POSIX thread
 *   needs Cocoa in multithreading mode is archived, and the Mac's pass
 *   rules it out. Not verified yet.
 *
 * Inside the graphics API: Vulkan's creates and destroys of these objects
 * are externally synchronized only on the object destroyed and on a
 * pipeline cache (none is passed: VK_NULL_HANDLE), and on the Debug
 * layout create's vkSetDebugUtilsObjectNameEXT, whose object is the new
 * layout no other thread holds; pAllocator is NULL
 * throughout, so the driver's own heap is the driver's to guard. D3D12's
 * D3D12SerializeRootSignature is a free function the documentation says
 * nothing of for threads (Not verified yet: Q3; its b locks that call
 * only). A driver's fault on
 * hostile or malformed code takes the process whatever the thread:
 * Carrottus checks only what crgpu_shader_module_create() lists (the
 * format's magic word, a DXIL container's parts, an entry point by name),
 * as today.
 *
 * ---------------------------------------------------------------------------
 * ABI
 * ---------------------------------------------------------------------------
 *
 * None. Read against abi.txt (2,614 lines): every declaration named here
 * is there as it stands (crgpu_shader_module_create at 1170,
 * crgpu_descriptor_set_layout_create 1128, crgpu_sampler_create 1168,
 * crgpu_graphics_pipeline_create 1148, crgpu_compute_pipeline_create
 * 1121, and the destroys) and none changes: no signature, struct, enum or
 * value. What changes is a contract a caller may now lean on, and only
 * widens: a caller that keeps today's rule is still inside it. From 1.0 it
 * can't be narrowed again without a major version, which is why it is
 * drafted (X21, tier 1).
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each is built with the change)
 * ---------------------------------------------------------------------------
 *
 * T1. [ADDED] tests/crgpu_concurrent_pipelines_test.c, a ctest of its own
 *   in C (`LABELS threads`, carrottus' first, then `./check.sh
 *   --thread-census`; exit 77 with no adapter; TIMEOUT 300), with no swap
 *   chain or surface: card S37's race inside Vulkan's validation layer
 *   (vvl::Queue::ThreadFunc against DestroyFence, reached through a swap
 *   chain's VkFences) halts crgpu_objects_test under TSan
 *   (prompts/owed_builds_13_s90_record.md). Threads as crgpu_device_test's
 *   (pthreads, its _WIN32 split); C_STANDARD 11 and /experimental:c11atomics
 *   for the target. Its allocator is the test's own, thread-safe, every
 *   counter a relaxed atomic so it adds no ordering between threads
 *   (tests/crtest_allocator.h says it isn't safe from two threads, and a
 *   lock there would hide the races looked for). Eight workers each run a
 *   fixed count of rounds, printed: make and destroy a module of each stage
 *   used (objects_draw_vert and _frag, objects_immutable_comp, from
 *   tests/crgpu_test_shaders.h), a layout matching each module's sets (one
 *   with an immutable sampler), a sampler, a graphics and a compute
 *   pipeline, half from one module and layout all workers share. A ninth
 *   makes a pool once and, each round, a set of the shared layout, updates
 *   it, records a dispatch with it, submits and waits on a fence; a tenth
 *   renames the device with cr_debug_name_set() in a loop; both stop on an
 *   atomic flag set when the workers join. Each result is checked; the
 *   device's destroy finds nothing live (Debug's count, which asserts) and
 *   the allocator balanced. Run under linux-vulkan-tsan in Debug and in
 *   Release (Debug's layer and live lock order the workers; Release has
 *   neither), under -asan, under tests/run_validated.sh with the layer's
 *   threading checks (UNASSIGNED-Threading-*: what TSan can't see of our
 *   use of the API), and once with MESA_SHADER_CACHE_DISABLE=true so real
 *   compiles overlap. Any messenger a test registers (card S37) takes
 *   calls from several threads at once ("A callback can be called from
 *   multiple threads simultaneously", the Vulkan specification's Debug
 *   Utilities). First seen failing on Vulkan at the build, under TSan,
 *   with the five creates' whole-device copy as today: the copy's read of
 *   the device's name against cr_debug_name_set()'s write.
 * T2. Each guard seen failing with it taken out, by hand at the build and
 *   put back, the reports in the record: the live counts' lock removed
 *   (TSan: the counter's write against another thread's), the quarantine's
 *   compare-and-swap made a plain store (TSan), the device copy made whole
 *   again (T1's report). Vulkan only.
 * T3. [ADDED] An allocation refused on one thread, in T1: the worker named
 *   by its thread id (pthread_self, GetCurrentThreadId, as
 *   tests/alloctrace.h) has its call's k-th allocation refused, for every k
 *   from 1 to the call's count, with a debug_name set so the last step,
 *   the name's copy, fails too and runs the object's destroy (the live
 *   remove under its lock, the quarantine's push) while the others create.
 *   Each such call returns CR_RESULT_OUT_OF_MEMORY with `out_` untouched;
 *   the others succeed. Seen failing at the build by hand, as T2: a
 *   failure path made to skip its live remove (the device's destroy
 *   asserts) or to free a block twice (the allocator's wrong frees).
 * T4. [ADDED] Lifetimes, in T1's file: a pipeline made, its modules
 *   destroyed, then bound and dispatched, its output checked (the module
 *   destroy's new paragraph). Seen failing by hand on Vulkan, a module the
 *   backend still read destroyed; on Metal at the Mac's pass.
 * T5. What TSan can't see is told apart from ours. It sees no access of
 *   uninstrumented code (Mesa, RADV's cache and compile threads, the
 *   layer) but through its interceptors (memcpy, free, pthread calls), as
 *   S37's was. A report with no frame in src/ or tests/ gets a
 *   module-scoped entry in tests/sanitizers/linux-tsan.supp
 *   (`called_from_lib:` for a driver's intercepted calls) with its reason,
 *   as that file's rule asks, never a `race:` entry that could match a
 *   stack holding a frame of ours, which is ours and fixed. T1 takes the
 *   suppressions through TSAN_OPTIONS as craudio_test does (CMakeLists.txt
 *   1022); the GPU tests set none today, and the presets halt on the first
 *   report.
 * T6. D3D12 and Metal: T1 to T4 on each, Not verified yet. Metal under its
 *   -tsan preset on the Mac's pass, with OBJC_DEBUG_MISSING_POOLS=YES and
 *   FAIL_REGULAR_EXPRESSION "MISSING POOLS" on the ctest: first seen
 *   failing there on today's pipeline and layout creates. D3D12 with its
 *   debug layer, no TSan (MSVC has ASan only): the device made named A,
 *   renamed B, a layer message provoked, A expected in run_validated's
 *   D3D12 log.
 * cr_misuse_tests and cr_noalloc_tests don't change (no new handle kind, no
 *   new steady-state path) and run as usual.
 *
 * ---------------------------------------------------------------------------
 * Compared
 * ---------------------------------------------------------------------------
 *
 * - Vulkan (vk.xml, header 341; the specification's sections named): the
 *   six creates mark nothing externsync but pipelineCache ("maybe"), each
 *   vkDestroy* its object only. "Any object parameters that are not
 *   labeled as externally synchronized are either not mutated by the
 *   command or are internally synchronized" (Threading Behavior): two
 *   pipeline creates may read one module or layout. "Applications must
 *   not free or destroy any object while it is being accessed" (Object
 *   Lifetime): the destroy rule. A VkDescriptorSetLayout given to
 *   VkPipelineLayoutCreateInfo: "The implementation must not access these
 *   objects outside of the duration of the command" (the same for a
 *   pipeline's layout needs 1.3 or maintenance4; the backend requires 1.3,
 *   crgpuvulkancontext.c 512, and keeps a VkPipelineLayout per pipeline).
 *   No create lists VK_ERROR_DEVICE_LOST.
 * - D3D12: "All methods on the device interface are free-threaded" and
 *   "Pipeline State objects must be able to be created in a free-threaded
 *   manner" (DirectX-Specs, "CPU Efficiency"; the ID3D12Device reference
 *   page says nothing of threads). Not verified yet. The backend's sampler
 *   and layout creates make no D3D12 object (a D3D12_SAMPLER_DESC, a
 *   static sampler array).
 * - Metal: Apple states no Objective-C thread safety for MTLDevice; its
 *   Swift declarations make MTLDevice, MTLLibrary and MTLFunction
 *   Sendable, MTLArgumentEncoder not, and "Everything used to set up your
 *   compute pass is CPU thread-safe, except for MTLComputeCommandEncoder"
 *   (Compute passes). Two pipeline creates read one module's MTLFunction
 *   at once; no call of the ten uses an argument encoder of a layout
 *   already made. Not verified yet.
 * - The other backends: none of the three keeps a pipeline cache, a
 *   library list or a root signature cache today, so none has a shared
 *   table to guard (the step's prompt guessed D3D12's root signatures and
 *   Metal's libraries: each is per object).
 */
