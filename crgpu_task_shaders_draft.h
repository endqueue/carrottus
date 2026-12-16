/*
 * crgpu_task_shaders_draft.h - Carrottus GPU's task shaders (amplification
 * shaders on D3D12, object shaders on Metal): a stage upstream of the mesh
 * shader that decides, on the GPU, how many mesh workgroups to launch and
 * hands them a payload. Its own feature bit beside
 * CRGPU_FEATURE_MESH_SHADING, its limits reported, its payload size stated,
 * and the task_module crgpu_graphics_pipeline_desc already declares given
 * a contract every backend keeps (card S93).
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S93), every
 * question as recommended. Not built.
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * change below is listed against the ABI snapshot (./check.sh --update-abi
 * carrottus) when built.
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (CRGPU_FEATURE_MESH_SHADING, lines 585 to
 * 592; CRGPU_ADAPTER_PROPERTIES' chain, 776 to 787;
 * CRGPU_SHADER_STAGE_TASK, 4394 to 4399; crgpu_shader_module_desc, 5600 to
 * 5622, and crgpu_shader_module_create()'s refusals, 5640 to 5670;
 * crgpu_graphics_pipeline_desc::task_module, 5728 to 5733;
 * crgpu_graphics_pipeline_create()'s refusals, 6090 to 6125;
 * CRGPU_EXT_MESH_SHADING, 6575 to 6593; CRGPU_MESH_SHADING_LIMITS, 6596 to
 * 6616; crgpu_command_list_dispatch_mesh(), 6618 to 6657), the approved,
 * unbuilt crgpu_draw_dispatch_checks_draft.h (dispatch_mesh returning
 * CR_RESULT, its counts checked on the CPU: each at most 65535, the product
 * at most 1024) and crgpu_dispatch_indirect_draft.h (which deferred task
 * shaders), the three backends (crgpuvulkancontext.c: the feature reported
 * at 714, the device's mesh features at 1183 to 1192, "meshShader alone:
 * taskShader stays off"; crgpuvulkanshader.c: the task stage put into a
 * pipeline at 373 to 385; crgpud3d12shader.cpp: AS set in the mesh pipeline
 * stream at 467 to 471; crgpumetalshader.m: the mesh pipeline at 442 to 470,
 * which never reads task_module; crgpumetalcommand.m: dispatch_mesh at 1095
 * to 1113, "task_module isn't wired to a real pipeline path yet"), and the
 * shader build (cmake/cr_shaders.cmake, tools/crgpu_msl/crgpu_msl.c).
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. Not compilable: it names types crgpu.h and
 * crcore.h declare. Struct type numbers, feature bit and any result code
 * are named, not numbered: they are numbered when built (today the
 * features hold bits 0 to 17 and 19, bit 18 held by the unbuilt
 * crgpu_anisotropy_draft.h; struct types run to 1041).
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * Found 2026-12-01 by a caller porting meshlet work: its culling and its
 * level-of-detail selection each run a task stage that tests meshlets
 * against the view and launches mesh workgroups only for those that
 * survive. A caller's culling and LOD meshlet work waits on this.
 *
 * What crgpu.h has today is half a stage, and it is wrong in three ways:
 *
 *  1. CRGPU_SHADER_STAGE_TASK exists ("declared alongside MESH for
 *     completeness"), crgpu_shader_module_create() takes a task module on a
 *     device with CRGPU_FEATURE_MESH_SHADING, and
 *     crgpu_graphics_pipeline_desc::task_module exists, documented as
 *     optional, "ignored unless mesh_module is also set".
 *  2. On Vulkan, the device is created with VkPhysicalDeviceMeshShader-
 *     FeaturesEXT::meshShader alone; taskShader stays off. A pipeline with
 *     the task stage is then outside Vulkan's rules
 *     (VUID-VkPipelineShaderStageCreateInfo-stage-02092), and so is a
 *     module whose SPIR-V declares TaskEXT; nothing refuses either.
 *  3. On Metal, the mesh pipeline never reads task_module, so a pipeline
 *     with a task stage is made without it, and a dispatch launches the
 *     mesh workgroups directly: the caller's task shader silently doesn't
 *     run. Only D3D12 does what the field says.
 *
 * So the field is a contract only one backend keeps, which carrottus' rules
 * don't allow (a backend's difference is never a behaviour). And
 * CRGPU_FEATURE_MESH_SHADING says "Vulkan: VK_EXT_mesh_shader with
 * meshShader": turning taskShader on under that bit would change which
 * Vulkan adapters report it (an adapter with meshShader and no taskShader
 * would lose mesh shading), a public change; hence this draft.
 *
 * ---------------------------------------------------------------------------
 * The three APIs compared
 * ---------------------------------------------------------------------------
 *
 * Vulkan (VK_EXT_mesh_shader):
 *  - Feature: VkPhysicalDeviceMeshShaderFeaturesEXT::taskShader, separate
 *    from meshShader; a device may have meshShader without taskShader. The
 *    task stage needs it enabled at device creation.
 *  - Stage: VK_SHADER_STAGE_TASK_BIT_EXT, SPIR-V execution model TaskEXT;
 *    the shader ends with OpEmitMeshTasksEXT(x, y, z, payload), which
 *    launches that grid of mesh workgroups, each reading the payload
 *    (TaskPayloadWorkgroupEXT storage).
 *  - Limits (VkPhysicalDeviceMeshShaderPropertiesEXT): maxTaskWorkGroupCount
 *    [3] (at least 65535 each), maxTaskWorkGroupTotalCount (at least 2^22),
 *    maxTaskWorkGroupInvocations (at least 128), maxTaskWorkGroupSize[3]
 *    (at least 128, 128, 128), maxTaskPayloadSize (at least 16384),
 *    maxTaskSharedMemorySize (at least 32768),
 *    maxTaskPayloadAndSharedMemorySize (at least 32768); and what one task
 *    workgroup may launch: maxMeshWorkGroupCount[3] (at least 65535 each)
 *    and maxMeshWorkGroupTotalCount (at least 2^22).
 *  - Dispatch: vkCmdDrawMeshTasksEXT(x, y, z) counts task workgroups when
 *    the pipeline has a task stage, mesh workgroups when it hasn't
 *    (VUID-vkCmdDrawMeshTasksEXT-TaskEXT-07322 to -07325 for the task
 *    grid's limits).
 *
 * D3D12 (mesh shader tier 1, Shader Model 6.5):
 *  - Feature: amplification shaders come with D3D12_MESH_SHADER_TIER_1;
 *    there is no tier with mesh shaders and without them.
 *  - Stage: the AS subobject of the mesh pipeline state stream
 *    (D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS); profile as_6_5; the shader
 *    calls DispatchMesh(x, y, z, payload) once.
 *  - Limits, fixed by the specification, no query: payload at most 16384
 *    bytes; [numthreads] at most 128 threads; DispatchMesh's counts each at
 *    most 65535 and their product at most 2^22; the API's DispatchMesh
 *    counts the same for the amplification grid.
 *  - Dispatch: ID3D12GraphicsCommandList6::DispatchMesh(x, y, z), counting
 *    amplification groups when the pipeline has an AS.
 *
 * Metal (Metal 3, object functions):
 *  - Feature: every GPU with mesh shaders (Apple7 and up, and the Macs'
 *    Metal 3 GPUs) runs object functions.
 *  - Stage: MTLMeshRenderPipelineDescriptor::objectFunction
 *    (MTLFunctionTypeObject); the function sets its mesh grid with
 *    mesh_grid_properties::set_threadgroups_per_grid() and writes an
 *    [[payload]] object_data argument.
 *  - Pipeline: payloadMemoryLength (the payload's bytes, set on the
 *    descriptor at creation; to confirm at build whether Metal can take it
 *    from the function instead), maxTotalThreadsPerObjectThreadgroup,
 *    maxTotalThreadgroupsPerMeshGrid (what one object threadgroup may
 *    launch: at most 1024 on every Metal 3 GPU, Apple's "Metal Feature Set
 *    Tables"), and threadgroup memory set by
 *    -setObjectThreadgroupMemoryLength:atIndex: on the render encoder.
 *  - Limits: the payload at most 16384 bytes (Apple's tables, "Maximum
 *    payload size"; to confirm at build against the SDK's headers); the
 *    object grid's own limit is not in the headers (to confirm at build).
 *  - Dispatch: drawMeshThreadgroups:threadsPerObjectThreadgroup:
 *    threadsPerMeshThreadgroup:, the grid counting object threadgroups
 *    when the pipeline has an object function; the two thread counts are
 *    the call's, which Carrottus GPU reads from the modules'
 *    workgroup_size, as it does for the mesh stage today.
 *
 * In common: one optional stage before the mesh stage; one dispatch call
 * whose grid counts that stage's workgroups when it is present; a payload
 * of at most 16384 bytes; a task workgroup of at most 128 invocations
 * (Vulkan's and D3D12's floor); what one task workgroup may launch, 1024
 * mesh workgroups in all on Metal, 2^22 at least on the other two. The
 * differences: Vulkan alone may lack the stage where it has mesh shading,
 * and Metal alone needs the payload's size at pipeline creation.
 *
 * Industry: NVRHI (MeshletPipelineDesc's AS, MS and PS, one dispatchMesh),
 * Diligent (PIPELINE_TYPE_MESH with an amplification shader, DrawMesh, and
 * MeshShader's DeviceFeatures one bit for both), The Forge (mesh pipeline
 * with an amplification shader where the renderer reports it), as
 * remembered of each project's public API, none read on this machine. The
 * shape below, one optional module and one dispatch, is theirs.
 *
 * ---------------------------------------------------------------------------
 * The shader build (no change, what it does today, and what the build
 * confirms)
 * ---------------------------------------------------------------------------
 *
 *  - SPIR-V: cr_add_shader() runs slangc with the stage the source names
 *    ([shader("amplification")]) to spirv_1_5, then spirv-val; slangc emits
 *    the TaskEXT execution model for it. Nothing in cr_shaders.cmake is
 *    stage-specific.
 *  - DXIL (Windows): the same, with DXIL_PROFILE as_6_5.
 *  - Metal: two routes (card S21). Slang's own Metal target (METAL_ROUTE
 *    SLANG) and crgpu_msl, which runs SPIRV-Cross over the SPIR-V and
 *    reads the entry point's execution model (crgpu_msl.c, 743) with no
 *    stage-specific code. Whether SPIRV-Cross's MSL backend translates a
 *    TaskEXT entry point to an [[object]] function (its mesh support is
 *    MeshEXT; its task support is to confirm at build), and whether
 *    Slang's Metal target does, is the build's first step: if neither
 *    does, the Metal half waits and this draft's Metal backend reports
 *    no CRGPU_FEATURE_TASK_SHADING until one does (a fact about what the
 *    build can make, as CRGPU_EXT_BINDLESS is 0 on Metal), written in the
 *    bit's "Maps to".
 *
 * ---------------------------------------------------------------------------
 * The declarations
 * ---------------------------------------------------------------------------
 */

/* [ADDED] beside CRGPU_FEATURE_MESH_SHADING, appended at the next free
 * bit, numbered when built. Why: the task stage is a capability Vulkan
 * reports apart from mesh shading (Q1). */
/** Task shaders (D3D12's amplification shaders, Metal's object shaders):
 * crgpu_graphics_pipeline_desc::task_module and a module of
 * CRGPU_SHADER_STAGE_TASK, each refused with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED
 * on a device created without it. Reported only beside
 * CRGPU_FEATURE_MESH_SHADING, and a device desc asking for it without
 * CRGPU_FEATURE_MESH_SHADING is refused with
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. Its limits are
 * CRGPU_TASK_SHADING_LIMITS. Since 0.8.0.
 * Vulkan: `VK_EXT_mesh_shader` with `taskShader` (enabled with
 * `meshShader`). D3D12: every adapter with CRGPU_FEATURE_MESH_SHADING
 * (mesh shader tier 1 includes amplification shaders). Metal: every
 * adapter with CRGPU_FEATURE_MESH_SHADING, once the shader build makes
 * object functions (to confirm at build; until then none). */
#define CRGPU_FEATURE_TASK_SHADING (UINT64_C(1) << /* numbered when built */)

/* [CHANGED] CRGPU_FEATURE_MESH_SHADING's comment only: "a mesh or task
 * shader module" becomes "a mesh shader module"; the task stage is
 * CRGPU_FEATURE_TASK_SHADING's. The bit's meaning on Vulkan (meshShader
 * alone) is unchanged, so no adapter gains or loses it. */

/* [CHANGED] CRGPU_SHADER_STAGE_TASK's comment, which said "Not used by any
 * sample yet - declared alongside MESH for completeness". Why: it names a
 * caller, and the stage is now used. Value unchanged (1 << 7). */
	/**
	 * Task shader (D3D12's amplification shader, Metal's object shader),
	 * upstream of a mesh shader: it launches the mesh workgroups and hands
	 * them a payload. Needs CRGPU_FEATURE_TASK_SHADING.
	 */
	CRGPU_SHADER_STAGE_TASK                    = 1 << 7

/* [ADDED] chained onto CRGPU_ADAPTER_PROPERTIES, beside
 * CRGPU_MESH_SHADING_LIMITS, inside #if CRGPU_EXT_MESH_SHADING. Struct type
 * CR_STRUCT_TYPE_GPU_TASK_SHADING_LIMITS, numbered when built. Why: the
 * payload's and the task grid's limits differ by backend and by Vulkan
 * driver, and a caller sizes its payload and its culling groups by them;
 * a new chained struct rather than CRGPU_MESH_SHADING_LIMITS grown, so
 * nothing already released changes size (STRUCT_BASE_TODO.md rule 2; Q2).
 * CRGPU_ADAPTER_PROPERTIES::base's comment gains it in its list. */
/**
 * @brief Task shading's limits, chained onto CRGPU_ADAPTER_PROPERTIES. All 0
 * when the adapter lacks CRGPU_FEATURE_TASK_SHADING. Since 0.8.0.
 *
 * Vulkan: VkPhysicalDeviceMeshShaderPropertiesEXT. D3D12: the limits Shader
 * Model 6.5 fixes for amplification shaders (it has no query). Metal: the
 * limits of Metal 3's object shaders on every Apple GPU (Apple's "Metal
 * Feature Set Tables").
 */
typedef struct CRGPU_TASK_SHADING_LIMITS {
	/** `type` is CR_STRUCT_TYPE_GPU_TASK_SHADING_LIMITS; `next` is the rest
	 * of the adapter properties' chain. The caller sets the type; Carrottus
	 * GPU fills in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** Most bytes in one task workgroup's payload: the most a task module's
	 * crgpu_shader_module_task_desc::payload_size may be. Vulkan:
	 * maxTaskPayloadSize. D3D12: 16384. Metal: 16384. */
	uint32_t max_task_payload_size;
	/** Most invocations in one task workgroup. Vulkan:
	 * maxTaskWorkGroupInvocations. D3D12: 128. Metal: the device's
	 * maxThreadsPerThreadgroup, at most 1024 (to confirm at build whether
	 * an object threadgroup has a lower limit). */
	uint32_t max_task_workgroup_invocations;
	/** Most mesh workgroups one task workgroup may launch, all three
	 * counts multiplied. Vulkan: maxMeshWorkGroupTotalCount. D3D12: 2^22.
	 * Metal: 1024 (a mesh grid's threadgroups). A task workgroup that
	 * launches more is undefined: the count is the GPU's, so nothing on
	 * the CPU can check it (Q3). */
	uint32_t max_mesh_workgroups_per_task_workgroup;
} CRGPU_TASK_SHADING_LIMITS;

/* [ADDED] chained onto crgpu_shader_module_desc (whose `next` is NULL
 * today), required for CRGPU_SHADER_STAGE_TASK and refused for every
 * other stage. Struct type CR_STRUCT_TYPE_GPU_SHADER_MODULE_TASK_DESC,
 * numbered when built. Why: Metal needs the payload's size when the
 * pipeline is made (payloadMemoryLength), and the shader declares it;
 * stated by the caller, as the workgroup size is (crgpu_shader_module_desc::
 * workgroup_size), never guessed by a backend and never the largest
 * reserved behind the caller's back (Q4). crgpu_shader_module_desc::base's
 * comment says `next` may chain it. */
/**
 * @brief A task module's payload, chained onto crgpu_shader_module_desc.
 * Required when the module's stage is CRGPU_SHADER_STAGE_TASK, refused
 * otherwise. Since 0.8.0.
 *
 * Maps to: MTLMeshRenderPipelineDescriptor::payloadMemoryLength (Metal), set
 * from it when a pipeline is made with the module. Vulkan and D3D12 read the
 * payload's size from the shader and use this only for the check below.
 */
typedef struct crgpu_shader_module_task_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_SHADER_MODULE_TASK_DESC; `next` is NULL.
	 * Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The bytes of the payload the task shader writes for its mesh
	 * workgroups, as the shader declares it: 0 (no payload) to
	 * CRGPU_TASK_SHADING_LIMITS::max_task_payload_size, a multiple of 4. A
	 * size other than the shader's is undefined (Metal can't check it, so
	 * no backend does, as for workgroup_size). */
	uint32_t payload_size;
} crgpu_shader_module_task_desc;

/* [CHANGED] crgpu_shader_module_create()'s refusals. Why: the task stage
 * gets its own feature and its payload. Order: after
 * CR_RESULT_GPU_INVALID_WORKGROUP_SIZE, the mesh line narrows and three
 * lines follow it; the chain's lines are the existing struct checks. */
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` holds a
 *         struct other than a crgpu_shader_module_task_desc, or one with a
 *         stage other than CRGPU_SHADER_STAGE_TASK (since 0.8.0).
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN two of it. Since 0.8.0.
 *   ...
 * @retval CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED a mesh or task
 *         stage on a device created without CRGPU_FEATURE_MESH_SHADING.
 *         (Unchanged: a task stage still needs mesh shading first.)
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED a task stage on a device
 *         created without CRGPU_FEATURE_TASK_SHADING. Since 0.8.0.
 * @retval CR_RESULT_NULL_DESC a task stage with no
 *         crgpu_shader_module_task_desc chained. Since 0.8.0.
 * @retval CR_RESULT_INVALID_ARGUMENT its payload_size above
 *         CRGPU_TASK_SHADING_LIMITS::max_task_payload_size, or not a
 *         multiple of 4; or a task stage's workgroup_size whose product is
 *         above max_task_workgroup_invocations (worked out in 64 bits).
 *         Since 0.8.0.
 *   (the rest unchanged)
 *
 * Codes: CR_RESULT_NULL_DESC and CR_RESULT_INVALID_ARGUMENT as named are the
 * build's to match to crcore.h's existing generic codes (a missing required
 * chained struct and an out-of-range field); a new code only if none fits,
 * then numbered when built and recorded as a shape for review.
 */

/* [CHANGED] crgpu_graphics_pipeline_desc::task_module's comment. Layout
 * unchanged: the field is already there. Why: "Ignored unless mesh_module
 * is also set" let a field be dropped without a word, a hidden choice;
 * it is now refused, and the stage's feature named. */
	/**
	 * Compiled task shader module (CRGPU_SHADER_STAGE_TASK), upstream of
	 * mesh_module, or NULL for a mesh pipeline with no task stage. With it,
	 * crgpu_command_list_dispatch_mesh() counts task workgroups, and each
	 * launches the mesh workgroups it chooses on the GPU. Needs
	 * mesh_module set and CRGPU_FEATURE_TASK_SHADING on the device.
	 * Maps to: VkPipelineShaderStageCreateInfo with VK_SHADER_STAGE_TASK_BIT_EXT
	 * (Vulkan), the AS subobject (D3D12), objectFunction and
	 * payloadMemoryLength from its crgpu_shader_module_task_desc (Metal).
	 */
	crgpu_shader_module task_module;

/* [CHANGED] crgpu_graphics_pipeline_create()'s refusals: two lines added
 * after CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED. Why: the field now
 * has a contract every backend keeps. */
 * @retval CR_RESULT_GPU_INVALID_SHADER_STAGE ... or `desc->task_module` is
 *         set and `desc->mesh_module` isn't, or `desc->task_module`'s stage
 *         is not CRGPU_SHADER_STAGE_TASK. Since 0.8.0 for task_module.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED `desc->task_module` is set
 *         and the device wasn't created with CRGPU_FEATURE_TASK_SHADING
 *         (unreachable through a module made on the same device, which was
 *         refused; kept for a module of another device, which is already
 *         undefined). Since 0.8.0.

/* [CHANGED] crgpu_command_list_dispatch_mesh(): its comment, the "Maps to"
 * and the counts' rule for a pipeline with a task stage. Signature as the
 * approved crgpu_draw_dispatch_checks_draft.h left it (CR_RESULT, the
 * counts checked on the CPU); nothing else in that draft changes. Why: one
 * call, as every API has (Q5). */
/**
 * ...
 * With a task stage in the bound pipeline, the group counts are task
 * workgroups (the task module's workgroup_size), and each task workgroup
 * launches the mesh workgroups it chooses, at most
 * CRGPU_TASK_SHADING_LIMITS::max_mesh_workgroups_per_task_workgroup in all
 * (undefined past it). Without one, as before, they are mesh workgroups.
 * The counts' rule is the same either way: each at most 65535, their
 * product at most 1024, checked (Q5).
 *
 * Maps to: vkCmdDrawMeshTasksEXT (Vulkan); ID3D12GraphicsCommandList6::
 * DispatchMesh (D3D12); drawMeshThreadgroups:threadsPerObjectThreadgroup:
 * threadsPerMeshThreadgroup: (Metal), threadsPerObjectThreadgroup from the
 * task module's workgroup_size when the pipeline has one, {1,1,1} (which
 * Metal ignores) when it hasn't.
 * ...
 */

/* [CHANGED] crgpu_command_list_dispatch_mesh_indirect() (the approved,
 * unbuilt crgpu_dispatch_indirect_draft.h): the same sentence about a task
 * stage; nothing else. Built in whichever order the two land. */

/*
 * ---------------------------------------------------------------------------
 * ABI breaks
 * ---------------------------------------------------------------------------
 *
 * None in layout: additions only (a feature bit, two chained structs and
 * their type numbers); no struct changes size, no function changes its
 * signature. Behaviour that changes for an existing caller, listed in the
 * commit as a break of contract:
 *  - a task module, and a pipeline with task_module, on a device without
 *    CRGPU_FEATURE_TASK_SHADING are refused (before: accepted, and on
 *    Vulkan outside its rules, on Metal the stage dropped);
 *  - a task module without a chained crgpu_shader_module_task_desc is
 *    refused;
 *  - task_module set without mesh_module is refused (before: ignored).
 * No caller in the workspace sets task_module or makes a task module today
 * (grepped when built, and recorded).
 *
 * ---------------------------------------------------------------------------
 * Tests (carrottus' own suites; written and seen failing before the code)
 * ---------------------------------------------------------------------------
 *
 * crgpu_device_test:
 *  1. Every adapter: CRGPU_FEATURE_TASK_SHADING only where
 *     CRGPU_FEATURE_MESH_SHADING is reported; CRGPU_TASK_SHADING_LIMITS all
 *     0 without it, and with it at least the floors (payload 16384,
 *     invocations 128, mesh workgroups per task workgroup 1024). RADV
 *     reports taskShader on RDNA 3 (to confirm by the test, not assumed).
 *  2. A device desc with TASK_SHADING and without MESH_SHADING refused.
 *  3. The limits chain twice refused (STRUCT_DUPLICATE_IN_CHAIN), as for
 *     the other limits.
 *
 * crgpu_objects_test (a task stage culling on the GPU, read back):
 *  4. A task shader of 32 invocations a workgroup, 4 workgroups dispatched,
 *     each launching one mesh workgroup for each odd invocation and
 *     writing a payload of colours; the mesh shader draws one quad per
 *     launched workgroup into a 128x128 image in the payload's colour. The
 *     readback has the odd cells drawn in their colours and the even ones
 *     the clear colour. Seen failing first on today's code: on Vulkan the
 *     layer's VUID (taskShader off) under tests/run_validated.sh, and the
 *     Metal and D3D12 halves on their port passes (Metal draws every cell,
 *     its task stage dropped).
 *  5. A task workgroup launching 0 mesh workgroups draws nothing; one
 *     launching a 2x2x1 grid draws four, each reading its own
 *     gl_WorkGroupID.
 *  6. A payload of max_task_payload_size bytes, its last word read by the
 *     mesh shader.
 *  7. Refusals, each in the contract's order: a task module on a device
 *     without the feature; without its chained desc; with the desc on a
 *     mesh module; payload_size above the limit and not a multiple of 4;
 *     a workgroup over max_task_workgroup_invocations; task_module without
 *     mesh_module; a task_module whose stage is MESH; dispatch_mesh's
 *     counts (unchanged, the approved draft's tests) with a task pipeline
 *     bound.
 *  8. Its shaders through cr_add_shader() to SPIR-V and, under
 *     -DCR_SHADERS_CHECK_METAL=ON, both Metal routes; to DXIL by slangc
 *     -target hlsl and dxc -T as_6_5 -WX: "translated, not run" off
 *     Windows and Apple.
 *
 * cr_misuse_tests: regenerated from abi.txt (no new call; the new structs
 * reach it through the module and pipeline calls it already covers).
 * cr_noalloc_tests: no new per-draw call; the existing dispatch_mesh frame
 * takes a task pipeline once, its allocations still 0 of ours.
 *
 * ---------------------------------------------------------------------------
 * What each backend does
 * ---------------------------------------------------------------------------
 *
 * Vulkan: reports the bit where VkPhysicalDeviceMeshShaderFeaturesEXT::
 * taskShader and meshShader are both VK_TRUE; enables taskShader only on a
 * device created with the bit (meshShader alone otherwise, as today, so a
 * device without it is unchanged); fills the limits from
 * VkPhysicalDeviceMeshShaderPropertiesEXT. The pipeline's task stage is
 * already put in (crgpuvulkanshader.c, 373); only the checks are new.
 *
 * D3D12: reports the bit with CRGPU_FEATURE_MESH_SHADING; the limits are
 * the specification's constants; the AS subobject is already set
 * (crgpud3d12shader.cpp, 467). Only the checks are new.
 *
 * Metal: reports the bit with CRGPU_FEATURE_MESH_SHADING once the shader
 * build makes object functions (above); sets objectFunction,
 * payloadMemoryLength from the module's chained desc, and
 * maxTotalThreadgroupsPerMeshGrid to the reported 1024 (the hardware's
 * limit, a fact, not a choice: the caller's grid past it is undefined on
 * every backend); dispatch_mesh passes the task module's workgroup_size as
 * threadsPerObjectThreadgroup in place of today's {1,1,1}. The task stage's
 * descriptor sets and push constants are bound with -setObjectBuffer:...
 * as the mesh stage's are with -setMeshBuffer:... (the set masks read from
 * the pipeline's reflection, as today's non-fragment mask is). Object
 * threadgroup memory, where SPIRV-Cross declares it as an argument rather
 * than in the function, is -setObjectThreadgroupMemoryLength:atIndex: from
 * the reflection (to confirm at build which it does).
 *
 * ---------------------------------------------------------------------------
 * Questions
 * ---------------------------------------------------------------------------
 *
 * Q1. THE FEATURE.
 *  (a) A new bit, CRGPU_FEATURE_TASK_SHADING, reported only beside
 *      CRGPU_FEATURE_MESH_SHADING, asked for with it.
 *  (b) Widen CRGPU_FEATURE_MESH_SHADING to need taskShader on Vulkan: one
 *      bit, but a Vulkan adapter with meshShader and no taskShader loses
 *      mesh shading it has today.
 *  (c) No bit: the task stage wherever mesh shading is, Vulkan's device
 *      enabling taskShader where offered and refusing the stage where not
 *      (a refusal no query predicts).
 *  Recommendation: (a). It is what Vulkan reports, it costs no adapter
 *  anything it has today, and D3D12 and Metal simply report both bits.
 *
 * Q2. THE LIMITS.
 *  (a) A new chained CRGPU_TASK_SHADING_LIMITS beside
 *      CRGPU_MESH_SHADING_LIMITS.
 *  (b) CRGPU_MESH_SHADING_LIMITS grown by the three fields: one struct,
 *      but a layout change (a break, allowed before 1.0 and listed).
 *  Recommendation: (a): no break, and the limits are 0 exactly when the
 *  feature is absent, as each limits struct's are.
 *
 * Q3. WHAT ONE TASK WORKGROUP MAY LAUNCH.
 *  (a) Report the adapter's own (Vulkan's maxMeshWorkGroupTotalCount,
 *      D3D12's 2^22, Metal's 1024), undefined past it.
 *  (b) One rule on every backend, 1024 (Metal's), as dispatch_mesh's
 *      CPU-side product is, reported as 1024 everywhere.
 *  Recommendation: (a). The count is chosen on the GPU, so no backend
 *  could hold a common rule anyway; reporting the fact lets a caller use
 *  what the adapter has, and a caller writing for every backend reads 1024
 *  where Metal is. dispatch_mesh's own CPU-side rule is the approved
 *  draft's and unchanged.
 *
 * Q4. THE PAYLOAD'S SIZE, WHICH METAL NEEDS AT PIPELINE CREATION.
 *  (a) A chained crgpu_shader_module_task_desc, required for a task stage,
 *      as workgroup_size is stated on the module.
 *  (b) A chained struct on crgpu_graphics_pipeline_desc instead: the size
 *      at the pipeline, where Metal reads it.
 *  (c) The Metal backend reserves max_task_payload_size for every task
 *      pipeline: no field, but a cost the caller didn't choose (16 KB of
 *      payload memory per object threadgroup, limiting occupancy).
 *  (d) The Metal backend reads it from the shader's reflection, if Metal or
 *      the shader build reports it (to confirm at build).
 *  Recommendation: (a). The size is the shader's, so it travels with the
 *  module, as its workgroup size does; (c) is a hidden choice, and (d)
 *  isn't known to be possible. If the build finds (d) possible, the field
 *  stays as the check against the limit on every backend.
 *
 * Q5. THE DISPATCH.
 *  (a) crgpu_command_list_dispatch_mesh() (and _indirect) count task
 *      workgroups when the bound pipeline has a task stage; its CPU-side
 *      rule unchanged (each at most 65535, product at most 1024).
 *  (b) A separate crgpu_command_list_dispatch_task(): the caller says
 *      which grid it means, at the cost of a call no API has, refused
 *      against the bound pipeline's kind.
 *  (c) As (a), with the product rule for a task pipeline raised to a
 *      reported task-grid limit (Vulkan's maxTaskWorkGroupTotalCount,
 *      D3D12's 2^22, Metal's object grid's, not in its headers).
 *  Recommendation: (a). Every API has one call; 1024 task workgroups,
 *  each launching up to 1024 mesh workgroups, covers a million meshlets a
 *  dispatch, and a caller splits past it as it does today. (c) waits until
 *  Metal's object grid limit is confirmed, and is then an addition.
 *
 * Video: n/a (no queue, format, sampler or presentation is touched).
 */
