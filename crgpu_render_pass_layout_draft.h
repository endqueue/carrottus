/*
 * crgpu_render_pass_layout_draft.h - Carrottus GPU: version floors, a
 * capability for dynamic rendering, the native API's versions for logs, and
 * a render-pass layout and a framebuffer the caller owns for a device
 * without dynamic rendering (card S78, decided 2026-11-30 with the user:
 * every recommendation, Q1 a to Q6 a).
 *
 * DRAFT, not approved. Not built, not in any target. Built when Android
 * drawing starts (Q1 a), after card S47's wait.
 *   Version 1: the first. Version 2, lens 1 (Vulkan 1.1's render pass
 *   rules); 3, lens 2 (D3D12 and Metal); 4, lens 3 (the tests); 5,
 *   lens 4 (the caller that records passes, and the whole against the card).
 *   Findings: the workspace's prompts/owed_drafts_12_s78_record.md.
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * "Since 0.7.0" below is what CARROTTUS_VERSION reads when it is built,
 * 0.8.0 if v0.7.0 is tagged first; the build writes it. A feature bit,
 * struct type or result code numbered "when built" takes the next free
 * value then, after the approved drafts built before it (the form of
 * crgpu_task_shaders_draft.h).
 *
 * Written against include/crgpu.h and include/crcore.h as read on
 * 2026-12-17 (carrottus 0.7.0, untagged; commit e9a0ffd with the working
 * tree's uncommitted S78 @todo on crgpu_rendering_begin_desc, which this
 * draft replaces), the Vulkan backend (crgpuvulkancontext.c: the adapter's
 * facts and the device's base set; crgpuvulkanrenderpass.c: begin and end,
 * bundles, the two clears; crgpuvulkanshader.c:
 * VkPipelineRenderingCreateInfo), the D3D12 and Metal backends' renderpass,
 * shader, context, image and swapchain files, the shared checks
 * (crgpushared.c, crgpushared.h), the shader step (cmake/cr_shaders.cmake:
 * SPIR-V 1.5), CMakeLists.txt (GRAPHICS_BACKEND) and abi.txt; the APIs' own
 * documentation as listed under "What was compared".
 *
 * Every item below is marked [ADDED], [CHANGED] or [REMOVED]; nothing
 * unmarked changes. It compiles beside today's crgpu.h (the form of
 * drafts/built/crnet_http_address_policy_draft.h, lines 25 to 39): an
 * [ADDED] result code, struct type or feature bit is a macro here only so
 * the file compiles; [ADDED] handles, structs and functions are declared
 * as they will be; a [CHANGED] declaration crgpu.h already makes is a
 * comment; text that changes without a declaration is a comment marked
 * [CHANGED]. Checked with
 *   clang/gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang/g++ -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * after crgpu.h, with -DCRGPU_COMPILE_VULKAN_API=1
 * -DCARROTTUS_PLATFORM_LINUX=1, with -DCRGPU_COMPILE_D3D12_API=1
 * -DCARROTTUS_PLATFORM_WIN32=1, and with -DCRGPU_COMPILE_METAL_API=1
 * -DCARROTTUS_PLATFORM_APPLE=1 (a stub TargetConditionals.h).
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * Carrottus GPU lists a Vulkan GPU only at Vulkan 1.3
 * (crgpu_adapter_enumerate(), crgpuvulkancontext.c), because it records
 * every pass with dynamic rendering (`vkCmdBeginRendering`) and every
 * barrier with synchronization2. Phones of a few years ago keep a frozen
 * driver below that: the Galaxy A53's Mali-G68 (r32p1) reports Vulkan
 * 1.1.177 with neither dynamic rendering, synchronization2 nor
 * VK_KHR_format_feature_flags2, though timeline semaphores and buffer
 * device addresses are there through their KHR extensions (card S67's
 * base-set table). On it Carrottus GPU lists no GPU. Such phones are a
 * large share of the Android devices in use.
 *
 * What differs between the two kinds of Vulkan device is a fact of the
 * device, not of the build: one Android package meets both, and can't
 * carry two Vulkan builds. So it is a run-time capability (Q3 a), never a
 * version a caller branches on, and never a compile-time macro (Q3's c;
 * Q6 a: CRGPU_LEGACY_* stays for a real legacy backend). What the build
 * may decide is the oldest device it serves (Q2 a), which only removes
 * Carrottus GPU's own paths below it and changes nothing in this header.
 *
 * Without dynamic rendering, Vulkan records a pass against a
 * `VkRenderPass` and a `VkFramebuffer`, and creates each graphics pipeline
 * against a `VkRenderPass` compatible with the passes it draws in. Those
 * objects live across frames and must be made again when an attachment
 * changes (a resize). Someone owns them: a cache inside Carrottus GPU
 * keyed on attachment sets (Q4's c) is the hidden state and the hidden
 * decision Carrottus' zero-policy rule forbids, and one framebuffer object
 * whose render pass pipeline creation makes in secret (Q4's b) hides the
 * compatibility the caller has to keep. So the caller owns two objects
 * (Q4 a): a render-pass layout and a framebuffer, on every backend, which
 * a device without the capability requires and every other device
 * accepts. D3D12's `BeginRenderPass` and Metal's render pass descriptors
 * already take attachments per pass, so there the two are descriptions,
 * checked and kept, with no native object behind them.
 *
 * Because the capability is enabled at device creation, a caller can
 * create a desktop device without it and run the same path on every GPU
 * it tests on (Q3 a), not only on the phone.
 *
 * ---------------------------------------------------------------------------
 * 1. The floors (Q2 a): build options, no header change
 * ---------------------------------------------------------------------------
 *
 * [ADDED] Two CMake cache variables, each set by the caller's preset with
 * no default: configure stops with an error naming the variable when the
 * backend built needs it and it is unset or not one of its values. Each
 * is a PRIVATE compile definition of carrottus: no public header reads
 * it, so crgpu.h, its types and its functions are the same at every
 * floor, and no caller has an #if on one.
 *
 * - CRGPU_VULKAN_MIN_VERSION, "1.1" or "1.3", with GRAPHICS_BACKEND
 *   Vulkan. The oldest Vulkan an adapter may report and still be listed.
 *   At "1.3" the backend leaves out its translations for older devices
 *   (section 5): every listed device has synchronization2,
 *   VkFormatProperties3 and the 1.2 and 1.3 feature structs. At "1.1" it
 *   carries them and picks per device at run time. The render-pass path
 *   (sections 3 and 4) is in both: it is core Vulkan 1.0, and it is what
 *   a device created without CRGPU_FEATURE_DYNAMIC_RENDERING runs at any
 *   floor.
 *   The shader step follows it: cmake/cr_shaders.cmake makes SPIR-V 1.3
 *   (spirv-val --target-env vulkan1.1) at "1.1", and SPIR-V 1.5 (vulkan1.2,
 *   as today) at "1.3", so a module the step makes runs on every adapter
 *   the build lists. The callers' steps that wrap it (cr_add_shader) take
 *   the same variable.
 * - CRGPU_D3D12_MIN_FEATURE_LEVEL, "12_0" only for now, with
 *   GRAPHICS_BACKEND D3D12: the feature level crgpu_device_create() asks
 *   `D3D12CreateDevice` for and the lowest an adapter is listed at (today
 *   crgpu_d3d12___minimum_feature_level, crgpud3d12context.cpp:82).
 *   "12_1" and "12_2" are added with the first path either lets the
 *   backend leave out: raising it before then would only hide adapters,
 *   which a caller does from feature_level.
 * - Metal: the Apple deployment target (CMAKE_OSX_DEPLOYMENT_TARGET). The
 *   iOS presets set it (26.5); the macOS presets don't, and an unset one
 *   falls back to the SDK's, a hidden default. [CHANGED] configure stops
 *   when GRAPHICS_BACKEND is Metal and it is unset, and macos-metal and
 *   macos-metal-xcode set 26.5.
 *
 * [CHANGED] crgpu_adapter_enumerate(), the sentence on which GPUs are
 * listed:
 *   was: "(Vulkan: the physical device's `apiVersion` is 1.3 or later;
 *        D3D12: a device of feature level 12_0 can be created on it;
 *        Metal: the GPU is in `MTLGPUFamilyMetal3`)"
 *   now: "(Vulkan: the physical device's `apiVersion` is at least the
 *        build's floor, and it has the base set crgpu_device_create()
 *        names; D3D12: a device of the build's floor's feature level can
 *        be created on it; Metal: the GPU is in `MTLGPUFamilyMetal3`). The
 *        floor is a build option of the caller's (CRGPU_VULKAN_MIN_VERSION,
 *        CRGPU_D3D12_MIN_FEATURE_LEVEL); nothing in this header differs
 *        with it."
 *
 * [CHANGED] crgpu_device_create(), its Vulkan and D3D12 sentences:
 *   was: "Vulkan: `vkCreateDevice` with the base set Carrottus GPU relies
 *        on (`dynamicRendering`, `synchronization2`, `timelineSemaphore`,
 *        `bufferDeviceAddress`, all required by Vulkan 1.3) and the
 *        extensions and feature bits `required_features` needs, and
 *        nothing else. D3D12: `D3D12CreateDevice` at feature level 12_0."
 *   now: "Vulkan: `vkCreateDevice` with the base set Carrottus GPU relies
 *        on (`timelineSemaphore` and `bufferDeviceAddress`, core in 1.2
 *        and through VK_KHR_timeline_semaphore and
 *        VK_KHR_buffer_device_address below it; `shaderDrawParameters`;
 *        `synchronization2` where the device has it) and the extensions
 *        and feature bits `required_features` needs, and nothing else:
 *        `dynamicRendering` only with CRGPU_FEATURE_DYNAMIC_RENDERING
 *        (with VK_KHR_dynamic_rendering below 1.3);
 *        below 1.2 and 1.3, VK_KHR_create_renderpass2 with
 *        VK_KHR_depth_stencil_resolve, and a load-store-op-none
 *        extension, wherever the adapter has them, for the facts it
 *        reports from them (depth_resolve_modes, section 5); without
 *        flags2, `shaderStorageImageWriteWithoutFormat` and
 *        `...ReadWithoutFormat` where it has them (the storage
 *        capabilities, section 5).
 *        D3D12: `D3D12CreateDevice` at the build's floor's feature level."
 *
 * CRGPU_SHADER_FORMAT_SPIRV is unchanged ("1.0 to the device's Vulkan
 * version's highest"): within the floor the device decides; the floor
 * changes only what the shader step emits.
 */

/*
 * ---------------------------------------------------------------------------
 * 2. The capability, and the versions for logs (Q3 a)
 * ---------------------------------------------------------------------------
 */

/** [ADDED] The device records a rendering pass from the attachments given
 * to crgpu_command_list_begin_rendering() alone, and creates a graphics
 * pipeline from the formats in its desc alone. On a device created
 * without it, a graphics pipeline needs a render-pass layout
 * (crgpu_graphics_pipeline_render_pass_layout_desc), a pass a framebuffer
 * (crgpu_rendering_framebuffer_desc), and a bundle a render-pass layout
 * (crgpu_bundle_render_pass_layout_desc); a device with it takes them too,
 * checks them and records the same. What a pass draws is the same either
 * way. Vulkan: Vulkan 1.3's `dynamicRendering`, or
 * VK_KHR_dynamic_rendering's, enabled with it; without it, a
 * `VkRenderPass` and a `VkFramebuffer`. D3D12 and Metal: every adapter,
 * and nothing differs but the checks. A desktop device may be created
 * without it to run the same path as a device that lacks it. Numbered
 * when built. Since 0.7.0. */
#define CRGPU_FEATURE_DYNAMIC_RENDERING (UINT64_C(1) << /* numbered when built */)

/*
 * [CHANGED] CRGPU_ADAPTER_PROPERTIES gets four fields, after
 * depth_resolve_modes. Facts for logs and bug reports: the struct's own
 * rule ("Facts only") holds, and a caller branches on
 * supported_features and the limits, never on these. Since 0.7.0.
 *
 * - uint32_t api_version: the graphics API's version the adapter's
 *   driver reports, packed as Vulkan packs one: bits 22 to 28 the major
 *   version, 12 to 21 the minor, 0 to 11 the patch, 29 to 31 zero. For
 *   logs and bug reports; branch on supported_features. Vulkan:
 *   `VkPhysicalDeviceProperties::apiVersion`, its variant bits cleared.
 *   D3D12: 0 (its version is feature_level). Metal: 0 (Metal reports no
 *   version; a GPU family isn't one, and its features are the bits).
 * - char driver_version[128]: the driver's own version, as text the
 *   driver writes, NUL-terminated and cut to fit; empty where the API
 *   reports none. For logs and bug reports. Vulkan:
 *   `VkPhysicalDeviceDriverProperties::driverName`, a space and
 *   `driverInfo` (Vulkan 1.2, or VK_KHR_driver_properties); without them,
 *   `VkPhysicalDeviceProperties::driverVersion` in decimal, whose encoding
 *   is the vendor's. D3D12: the user-mode driver's version from
 *   `IDXGIAdapter::CheckInterfaceSupport(__uuidof(IDXGIDevice))`, as its
 *   four 16-bit parts "a.b.c.d" (HighPart >> 16, HighPart & 0xffff,
 *   LowPart >> 16, LowPart & 0xffff), read in the adapter's probe. Metal: empty (the driver is the operating system's).
 * - uint32_t feature_level: D3D12: the highest `D3D12_FEATURE_LEVEL` a
 *   device on the adapter has (`D3D12_FEATURE_FEATURE_LEVELS` over 12_0,
 *   12_1 and 12_2), as the API
 *   numbers it (0xc000 is 12_0, 0xc100 12_1, 0xc200 12_2). 0 on Vulkan
 *   and Metal. For logs and bug reports.
 * - uint32_t shader_model: D3D12: the highest shader model the device
 *   runs (`D3D12_FEATURE_SHADER_MODEL`, asked from the highest the build's
 *   headers know and stepped down on E_INVALIDARG; 0 on any other
 *   failure), as the API numbers it (0x66 is 6.6). 0 on Vulkan and Metal. For logs and bug reports.
 *
 * Why fields and not a chained struct: the card names them as adapter
 * properties, and every caller that logs an adapter wants them; fields at
 * a struct's end before 1.0 are the gentlest break (CONVENTIONS.md,
 * struct bases), listed in the ABI section below.
 */

/*
 * ---------------------------------------------------------------------------
 * 3. The two objects (Q4 a)
 * ---------------------------------------------------------------------------
 */

/** [ADDED] A render-pass layout: what a pass's attachments are (formats,
 * sample count, resolves) and what it does with them (load and store
 * operations, the depth attachment's layout). Owned by the caller. */
typedef struct crgpu_render_pass_layout_t *crgpu_render_pass_layout;

/** [ADDED] A framebuffer: the image views a pass renders into, and its
 * size, made against a render-pass layout. Owned by the caller. */
typedef struct crgpu_framebuffer_t *crgpu_framebuffer;

/** [ADDED] Registered in crcore.h's CR_STRUCT_TYPE, Carrottus GPU's
 * block, numbered when built, each "Since 0.7.0":
 * crgpu_render_pass_layout_desc and crgpu_framebuffer_desc
 * (CR_STRUCT_BASE); crgpu_graphics_pipeline_render_pass_layout_desc,
 * crgpu_rendering_framebuffer_desc and
 * crgpu_bundle_render_pass_layout_desc (CR_STRUCT_BASE), chained onto
 * crgpu_graphics_pipeline_desc, crgpu_rendering_begin_desc and
 * crgpu_bundle_inheritance_desc. */
#define CR_STRUCT_TYPE_GPU_RENDER_PASS_LAYOUT_DESC                   ((CR_STRUCT_TYPE)0 /* numbered when built */)
#define CR_STRUCT_TYPE_GPU_FRAMEBUFFER_DESC                          ((CR_STRUCT_TYPE)0 /* numbered when built */)
#define CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_RENDER_PASS_LAYOUT_DESC ((CR_STRUCT_TYPE)0 /* numbered when built */)
#define CR_STRUCT_TYPE_GPU_RENDERING_FRAMEBUFFER_DESC                ((CR_STRUCT_TYPE)0 /* numbered when built */)
#define CR_STRUCT_TYPE_GPU_BUNDLE_RENDER_PASS_LAYOUT_DESC            ((CR_STRUCT_TYPE)0 /* numbered when built */)

/** [ADDED] Result codes in crcore.h's CR_RESULT, Carrottus GPU's block,
 * numbered when built, each "Since 0.7.0":
 * - CR_RESULT_GPU_INVALID_RENDER_PASS_LAYOUT: a render-pass layout is
 *   NULL where the call needs one (a device without
 *   CRGPU_FEATURE_DYNAMIC_RENDERING), or of another device.
 * - CR_RESULT_GPU_RENDER_PASS_LAYOUT_MISMATCH: a render-pass layout, or a
 *   framebuffer's views, don't match what the call is given beside them
 *   (the rules on crgpu_render_pass_layout_desc and
 *   crgpu_rendering_framebuffer_desc).
 * Each names the object or rule broken, as CR_RESULT_GPU_INVALID_<OBJECT>
 * and CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH do. */
#define CR_RESULT_GPU_INVALID_RENDER_PASS_LAYOUT  ((CR_RESULT)0 /* numbered when built */)
#define CR_RESULT_GPU_RENDER_PASS_LAYOUT_MISMATCH ((CR_RESULT)0 /* numbered when built */)

/**
 * @brief [ADDED] One colour attachment of a render-pass layout. Since 0.7.0.
 */
/* Frozen: an array element, held by value in crgpu_render_pass_layout_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_render_pass_layout_color_attachment {
	/** The attachment's format: the format of the view a framebuffer and a
	 * pass give for it. Not CRGPU_FORMAT_UNKNOWN, and with
	 * CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT on the device's adapter. */
	CRGPU_FORMAT format;
	/** What the pass does with the attachment's contents as it begins. */
	CRGPU_LOAD_OP load_op;
	/** What the pass does with them as it ends. */
	CRGPU_STORE_OP store_op;
	/** True when the pass averages the attachment into a single-sampled
	 * resolve view (crgpu_rendering_resolve_desc::color_resolve_views) of
	 * this format. Needs a layout's sample count above 1 and the format's
	 * CRGPU_FORMAT_CAPABILITY_RESOLVE. */
	bool resolve;
} crgpu_render_pass_layout_color_attachment;

/**
 * @brief [ADDED] What crgpu_render_pass_layout_create() makes a render-pass
 * layout of. No field has a default. Since 0.7.0.
 *
 * A layout says, for every pass begun with it,
 * what crgpu_rendering_begin_desc and its chain say per pass on a device
 * with CRGPU_FEATURE_DYNAMIC_RENDERING: the attachments' formats in order,
 * the sample count, each attachment's load and store operations, which
 * attachments resolve and how depth does, and the layout the depth
 * attachment is in. A pass begun with it gives the same in its desc, and
 * a difference is refused (crgpu_rendering_framebuffer_desc); its clear
 * values, render area, layer count, timestamps and bundle flag stay the
 * desc's alone.
 *
 * Two layouts are compatible when their colour attachment counts, colour
 * formats, depth formats and sample counts are the same; load and store
 * operations, resolves and the depth layout don't matter (Vulkan's render
 * pass compatibility for one subpass, which ignores resolves; the rest of
 * what Vulkan compares is fixed by construction: one subpass, no input or
 * preserve attachments, no dependencies, no multiview, so a change adding
 * one touches compatibility). A pipeline created against one layout draws
 * in a pass begun with any compatible one, a bundle the same, and a
 * framebuffer begins a pass with any. Drawing or executing a bundle in a
 * pass of an incompatible layout is outside the contract, unchecked at the
 * draw (a void call), as a format mismatch is with dynamic rendering;
 * Vulkan's validation reports it.
 */
typedef struct crgpu_render_pass_layout_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_RENDER_PASS_LAYOUT_DESC; `next` is NULL
	 * (nothing is chained onto this struct yet). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
	/** The colour attachments, in the order of the pass's
	 * crgpu_rendering_begin_desc::color_attachments and of a pipeline's
	 * fragment outputs. Only the first #color_attachment_count are read. */
	crgpu_render_pass_layout_color_attachment color_attachments[CRGPU_MAX_COLOR_ATTACHMENTS];
	/** Number of valid entries in #color_attachments, 0 to
	 * CRGPU_MAX_COLOR_ATTACHMENTS. 0 with no depth format is refused: a
	 * pass has at least one attachment. */
	uint32_t color_attachment_count;
	/** The depth/stencil attachment's format, with
	 * CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT on the device's
	 * adapter; CRGPU_FORMAT_UNKNOWN for none, and then the six fields
	 * after it aren't read. */
	CRGPU_FORMAT depth_format;
	/** What happens to the depth values as the pass begins. */
	CRGPU_LOAD_OP depth_load_op;
	/** What happens to them as it ends. */
	CRGPU_STORE_OP depth_store_op;
	/** What happens to the stencil values as the pass begins. Read only
	 * for a format with stencil. */
	CRGPU_LOAD_OP stencil_load_op;
	/** What happens to them as it ends. Read only for a format with
	 * stencil. */
	CRGPU_STORE_OP stencil_store_op;
	/**
	 * The layout the depth/stencil attachment is in for the pass:
	 * CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL for a pass with
	 * no crgpu_rendering_depth_read_only_desc, else that desc's
	 * `depth_attachment_layout`, with its rules (a read-only aspect is
	 * loaded and stored). No other value.
	 */
	CRGPU_IMAGE_LAYOUT depth_attachment_layout;
	/** How depth is resolved into a single-sampled view
	 * (crgpu_rendering_resolve_desc::depth_resolve_view): exactly one
	 * CRGPU_RESOLVE_MODE_* bit of the adapter's
	 * CRGPU_ADAPTER_PROPERTIES::depth_resolve_modes, with that desc's
	 * rules; 0 for no depth resolve. */
	CRGPU_RESOLVE_MODES depth_resolve_mode;
	/** Samples a pixel of every attachment: 1, 2, 4 or 8, its images'
	 * (crgpu_image_multisample_desc), each format having the count's
	 * CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit where it is above 1. */
	uint32_t sample_count;
} crgpu_render_pass_layout_desc;

/**
 * @brief [ADDED] Creates a render-pass layout. Since 0.7.0.
 *
 * On a device without CRGPU_FEATURE_DYNAMIC_RENDERING, a graphics pipeline
 * is created against one (crgpu_graphics_pipeline_render_pass_layout_desc),
 * a bundle is begun against one (crgpu_bundle_render_pass_layout_desc),
 * and a framebuffer is made against one; a device with it takes them and
 * checks them the same way, so one caller's code serves both. Creating
 * one is a creation, not a per-frame call. Make one per kind of pass when
 * its attachments are known.
 *
 * Vulkan, on a device without the feature: a `VkRenderPass` of one
 * subpass, each attachment's `initialLayout`, `finalLayout` and reference
 * layout the one a pass with dynamic rendering has it in
 * (CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL for colour and its
 * resolves, #crgpu_render_pass_layout_desc::depth_attachment_layout for
 * depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL for a depth
 * resolve), so the pass changes no image's layout and the caller's
 * barriers outside the pass order it as they order a dynamic pass; no
 * subpass dependency of its own. The attachment descriptions are in this
 * order: colour 0 to n-1, one per resolving colour attachment, depth,
 * the depth resolve; a resolve's load operation DONT_CARE and store
 * STORE. A depth resolve is a `VkSubpassDescriptionDepthStencilResolve`
 * through `vkCreateRenderPass2` (Vulkan 1.2, or VK_KHR_create_renderpass2
 * with VK_KHR_depth_stencil_resolve); an adapter with neither reports no
 * depth resolve mode, so no layout there asks for one. With the feature,
 * and on D3D12 and Metal: a copy of the desc, checked, and no native
 * object.
 *
 * @param[in]  device     Device the layout is used with.
 * @param[in]  desc       What the layout is. Only read during the call.
 * @param[out] out_layout Receives the new layout on success; NULL on
 *                        failure.
 *
 * @retval CR_SUCCESS The layout was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_RENDER_PASS_LAYOUT_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_layout` is NULL.
 * @retval CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS
 *         `desc->color_attachment_count` is above
 *         CRGPU_MAX_COLOR_ATTACHMENTS.
 * @retval CR_RESULT_ZERO_SIZE `desc->color_attachment_count` is 0 and
 *         `desc->depth_format` is CRGPU_FORMAT_UNKNOWN.
 * @retval CR_RESULT_GPU_INVALID_SAMPLE_COUNT `desc->sample_count` is not 1,
 *         2, 4 or 8.
 * @retval CR_RESULT_GPU_INVALID_FORMAT A colour attachment's format is
 *         CRGPU_FORMAT_UNKNOWN, or a colour or depth format lacks its
 *         attachment capability on the device's adapter (colour in order,
 *         then depth).
 * @retval CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED A format lacks the
 *         CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit of
 *         `desc->sample_count` (colour in order, then depth).
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS A load or store operation is
 *         none of CRGPU_LOAD_OP's or CRGPU_STORE_OP's values; the depth
 *         layout is none of the four it may be, or a mixed one for a
 *         format without stencil, or a read-only aspect isn't loaded and
 *         stored; a colour attachment resolves with a sample count of 1 or
 *         a format without CRGPU_FORMAT_CAPABILITY_RESOLVE; a depth
 *         resolve mode is set with no depth format, a sample count of 1, a
 *         format with stencil or a read-only depth layout, or isn't exactly
 *         one bit of the adapter's depth_resolve_modes. Checked in that
 *         order.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED A read-only
 *         `desc->depth_attachment_layout` on a Vulkan device without a
 *         store operation of none (section 5). Checked last.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_render_pass_layout_create(
    crgpu_device device,
    const crgpu_render_pass_layout_desc *desc,
    crgpu_render_pass_layout *out_layout);

/**
 * @brief [ADDED] Destroys a render-pass layout. Since 0.7.0.
 *
 * Pipelines created against it keep working: they hold what they need of
 * it.
 *
 * @warning Every framebuffer made against it is destroyed first, and every
 * bundle begun against it re-recorded or destroyed (Vulkan's framebuffer
 * begins with the layout's `VkRenderPass`, and a bundle references it), and
 * command lists that used it must have finished executing.
 *
 * @param[in] layout Layout to destroy. NULL does nothing.
 */
void crgpu_render_pass_layout_destroy(crgpu_render_pass_layout layout);

/**
 * @brief [ADDED] What crgpu_framebuffer_create() makes a framebuffer of. No
 * field has a default. Since 0.7.0.
 *
 * A pass begun with the framebuffer renders into these views, which are
 * the views its crgpu_rendering_begin_desc names, in the same places; the
 * desc's views stay the call's argument, and a difference is refused.
 */
typedef struct crgpu_framebuffer_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_FRAMEBUFFER_DESC; `next` is NULL
	 * (nothing is chained onto this struct yet). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
	/** The layout the framebuffer is made against, which sets what it is
	 * compatible with; a pass may be begun with it through any compatible
	 * layout (crgpu_rendering_framebuffer_desc::layout). It outlives the
	 * framebuffer. */
	crgpu_render_pass_layout layout;
	/** One view per colour attachment of the layout, in its order, each of
	 * its attachment's format and sample count. */
	crgpu_image_view color_views[CRGPU_MAX_COLOR_ATTACHMENTS];
	/** For each colour attachment the layout resolves, the single-sampled
	 * view it resolves into; NULL for every other. */
	crgpu_image_view color_resolve_views[CRGPU_MAX_COLOR_ATTACHMENTS];
	/** The depth/stencil view, exactly when the layout has a depth format. */
	crgpu_image_view depth_view;
	/** The view depth resolves into, exactly when the layout has a depth
	 * resolve mode. */
	crgpu_image_view depth_resolve_view;
	/** The framebuffer's width in pixels: not 0, and at most every view's
	 * width at its mip level. A pass's render area lies inside it. */
	uint32_t width;
	/** The same for height. */
	uint32_t height;
	/** The layer count of the passes begun with it, with
	 * crgpu_rendering_begin_desc::layer_count's rules: 0 for passes that
	 * aren't layered, else every view's array layer count. */
	uint32_t layer_count;
} crgpu_framebuffer_desc;

/**
 * @brief [ADDED] Creates a framebuffer. Since 0.7.0.
 *
 * On a device without CRGPU_FEATURE_DYNAMIC_RENDERING, every pass is
 * begun with one (crgpu_rendering_framebuffer_desc); a device with it
 * takes one and checks it the same way. A framebuffer names its views:
 * when a view is replaced (a swap chain made again at a new size, a render
 * target resized), the framebuffers naming it are made again. A swap
 * chain's back buffers take one each, chosen by the acquired image's
 * index. Creating one is a creation, not a per-frame call.
 *
 * Vulkan, on a device without the feature: a `VkFramebuffer` against the
 * layout's `VkRenderPass`, its attachments the colour views, the colour
 * resolve views, the depth view and the depth resolve view, in the order
 * the layout's attachment descriptions name them, `layers` the layer
 * count or 1. With the feature, and on D3D12 and Metal: a copy of the
 * views and size, checked, and no native object.
 *
 * @param[in]  device          Device the views were created on.
 * @param[in]  desc            What the framebuffer is. Only read during
 *                             the call.
 * @param[out] out_framebuffer Receives the new framebuffer on success;
 *                             NULL on failure.
 *
 * @retval CR_SUCCESS The framebuffer was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_FRAMEBUFFER_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_framebuffer` is NULL.
 * @retval CR_RESULT_GPU_INVALID_RENDER_PASS_LAYOUT `desc->layout` is NULL
 *         or of another device.
 * @retval CR_RESULT_ZERO_SIZE `desc->width` or `desc->height` is 0.
 * @retval CR_RESULT_GPU_INVALID_IMAGE_VIEW A view the layout needs is NULL,
 *         or one it doesn't need is set (colour in order, colour resolves
 *         in order, depth, depth resolve).
 * @retval CR_RESULT_GPU_RENDER_PASS_LAYOUT_MISMATCH A view's format or its
 *         image's sample count isn't the layout's for its place, a view
 *         is smaller than the size at its mip level, a view's array layer
 *         count isn't `desc->layer_count` (or 1 for 0), a view covers
 *         more than one mip level or is 3D, or a view's image
 *         lacks its usage (CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT or
 *         CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT). In the views' order
 *         above.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED `desc->layer_count` is not 0
 *         and the device wasn't created with
 *         CRGPU_FEATURE_LAYERED_RENDERING.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_framebuffer_create(
    crgpu_device device,
    const crgpu_framebuffer_desc *desc,
    crgpu_framebuffer *out_framebuffer);

/**
 * @brief [ADDED] Destroys a framebuffer. Since 0.7.0.
 *
 * @warning Command lists that began a pass with it must have finished
 * executing. Once one of its views is destroyed, it may only be destroyed
 * (a swap chain made again: its back buffers' framebuffers go with it).
 *
 * @param[in] framebuffer Framebuffer to destroy. NULL does nothing.
 */
void crgpu_framebuffer_destroy(crgpu_framebuffer framebuffer);

/*
 * ---------------------------------------------------------------------------
 * 4. Where they are given
 * ---------------------------------------------------------------------------
 */

/**
 * @brief [ADDED] Chained onto crgpu_graphics_pipeline_desc: the render-pass
 * layout the pipeline is created against. Since 0.7.0.
 *
 * Required on a device without CRGPU_FEATURE_DYNAMIC_RENDERING, where the
 * pipeline then draws only in passes begun with a compatible layout
 * (crgpu_render_pass_layout_desc). Taken on a device with it, checked, and
 * otherwise unused. Either way the layout's colour formats, depth format
 * and sample count are the pipeline desc's own
 * (`color_attachment_formats`, `color_attachment_count`, `depth_format`
 * and a chained crgpu_graphics_pipeline_multisample_desc's
 * `sample_count`, or 1), which stay what the pipeline is created from.
 *
 * Vulkan, without the feature: `VkGraphicsPipelineCreateInfo::renderPass`,
 * subpass 0, in place of `VkPipelineRenderingCreateInfo`.
 */
typedef struct crgpu_graphics_pipeline_render_pass_layout_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_RENDER_PASS_LAYOUT_DESC;
	 * `next` is the rest of crgpu_graphics_pipeline_desc's chain. Set by
	 * the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The layout. Only read during the call; the pipeline keeps what it
	 * needs of it. */
	crgpu_render_pass_layout layout;
} crgpu_graphics_pipeline_render_pass_layout_desc;

/*
 * [CHANGED] crgpu_graphics_pipeline_desc::base: `next` may also chain a
 * crgpu_graphics_pipeline_render_pass_layout_desc, at most once (since
 * 0.7.0).
 *
 * [CHANGED] crgpu_graphics_pipeline_create(), @retval lines:
 * - CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN: "... neither a
 *   crgpu_graphics_pipeline_stencil_desc, a
 *   crgpu_graphics_pipeline_multisample_desc nor (since 0.7.0) a
 *   crgpu_graphics_pipeline_render_pass_layout_desc ..."
 * - added, checked after every check of the desc's own fields and its
 *   other chained structs, before anything is created:
 *   @retval CR_RESULT_GPU_INVALID_RENDER_PASS_LAYOUT The device wasn't
 *           created with CRGPU_FEATURE_DYNAMIC_RENDERING and no
 *           crgpu_graphics_pipeline_render_pass_layout_desc is chained, or
 *           a chained one's `layout` is NULL or of another device. Since
 *           0.7.0.
 *   @retval CR_RESULT_GPU_RENDER_PASS_LAYOUT_MISMATCH The chained layout's
 *           colour attachment count, a colour format, its depth format or
 *           its sample count differs from the desc's. Since 0.7.0.
 */

/**
 * @brief [ADDED] Chained onto crgpu_rendering_begin_desc: the framebuffer
 * the pass renders through. Since 0.7.0.
 *
 * Required on a device without CRGPU_FEATURE_DYNAMIC_RENDERING; taken on a
 * device with it, checked, and otherwise unused. Either way, the desc and
 * its chain say what they say without it, and the framebuffer and
 * #layout agree with them:
 * - its colour views are `color_attachments[i].image_view`, in order and
 *   as many, and its depth view `depth_attachment.image_view`;
 * - its resolve views are a chained crgpu_rendering_resolve_desc's, NULL
 *   where that has none (and all NULL without one);
 * - #layout is compatible with the framebuffer's; its load and store
 *   operations are the desc's (stencil's for
 *   a format with stencil only), and its depth
 *   layout is a chained crgpu_rendering_depth_read_only_desc's
 *   `depth_attachment_layout`, or
 *   CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL without one;
 * - #layout's resolves are the resolve desc's (a colour attachment
 *   resolving exactly where it has a resolve view, and the framebuffer's
 *   own layout resolving the same: Vulkan counts a framebuffer's
 *   attachments), and its depth resolve
 *   mode the resolve desc's
 *   `depth_resolve_mode` where a depth resolve view is given, else 0;
 * - its layer count is `layer_count`, and the render area (`width`,
 *   `height`) lies inside its size and inside each view's size as it is
 *   at this call (a swap chain's back buffer view may change size before
 *   the swap chain is made again, on Metal at each acquire).
 * The clear values, the timestamps and `will_execute_bundles` stay the
 * desc's alone.
 *
 * Vulkan, without the feature: `vkCmdBeginRenderPass` with #layout's
 * `VkRenderPass`, the `VkFramebuffer`, the render area and the desc's
 * clear values at their attachment descriptions' indices (resolves' slots
 * unread); `VK_SUBPASS_CONTENTS_INLINE`, or
 * `VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS` with
 * `will_execute_bundles`. crgpu_command_list_end_rendering() is then
 * `vkCmdEndRenderPass`.
 */
typedef struct crgpu_rendering_framebuffer_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_RENDERING_FRAMEBUFFER_DESC; `next` is
	 * the rest of crgpu_rendering_begin_desc's chain. Set by the caller.
	 * See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The framebuffer. Used by the command list until it has finished
	 * executing (crgpu_framebuffer_destroy()'s warning). */
	crgpu_framebuffer framebuffer;
	/** The layout the pass begins with: its load and store operations,
	 * depth layout and resolves are the pass's. Compatible with the
	 * framebuffer's (crgpu_render_pass_layout_desc), so one framebuffer
	 * serves a pass that clears and one that loads. Not NULL; used until
	 * the command list has finished executing. */
	crgpu_render_pass_layout layout;
} crgpu_rendering_framebuffer_desc;

/*
 * [CHANGED] crgpu_rendering_begin_desc's comment:
 *   was: "Rendering is dynamic: there is no render pass or framebuffer
 *        object, and a pipeline is not created against one. The
 *        attachments and their load and store operations are given per
 *        call, here." and the @todo (card S78's).
 *   now: "The attachments and their load and store operations are given
 *        per call, here. On a device without
 *        CRGPU_FEATURE_DYNAMIC_RENDERING the pass also names a framebuffer
 *        (crgpu_rendering_framebuffer_desc), made against a render-pass
 *        layout that says the same, and its pipelines are created against
 *        a compatible layout; a device with it takes both and checks
 *        them." The "Maps to" paragraph gains: "or, without the feature,
 *        `vkCmdBeginRenderPass` / `vkCmdEndRenderPass` (Vulkan)". The
 *        @todo is removed.
 *
 * [CHANGED] crgpu_rendering_begin_desc::base: `next` may also chain a
 * crgpu_rendering_framebuffer_desc, at most once (since 0.7.0).
 *
 * [CHANGED] crgpu_command_list_begin_rendering(), "Nothing is recorded
 * if, checked in this order:": the chain's types gain
 * CR_STRUCT_TYPE_GPU_RENDERING_FRAMEBUFFER_DESC, and after the resolve
 * desc's checks:
 *   "- since 0.7.0, the device wasn't created with
 *      CRGPU_FEATURE_DYNAMIC_RENDERING and no
 *      crgpu_rendering_framebuffer_desc is chained, or a chained one's
 *      `framebuffer` or `layout` is NULL or of another device; then, with one
 *      chained, the framebuffer or the layout doesn't agree with the desc
 *      (the rules on crgpu_rendering_framebuffer_desc, in their order);
 *    - since 0.7.0, a chained crgpu_rendering_depth_read_only_desc on a
 *      Vulkan device without a store operation of none (section 5)."
 *
 * [CHANGED] crgpu_rendering_begin_desc::will_execute_bundles, a sentence
 * added, where CRGPU_EXT_BUNDLES is 1 (elsewhere the field stays a no-op,
 * as crgpu.h says): "A pass begun with it true records nothing but
 * crgpu_command_list_execute_bundle() and the viewport and scissor sets
 * the bundles name, on every backend: any other call inside it (a bind,
 * a draw, a push, a debug label) records nothing." Vulkan records the
 * two sets into nothing there (each bundle sets its own from its
 * inheritance desc); D3D12 records them. Why: Vulkan's
 * `VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS` allows only
 * `vkCmdExecuteCommands` in the subpass (mixing needs maintenance7, which
 * the older devices lack); one rule on every backend, so a caller's code
 * passing on one device passes on the other. Inside: Vulkan and D3D12
 * keep a bundles-only flag on the command list from begin to end, and every
 * void call recordable in a pass checks it.
 *
 * Not changed here (question 3 in the record): a barrier inside a pass is
 * invalid on both Vulkan paths (VUID-vkCmdPipelineBarrier-None-07889,
 * -09553), and crgpu.h's barrier rules ("between two draws") don't say
 * "outside every pass".
 *
 * [CHANGED] crgpu_command_list_clear_color_attachment() and
 * crgpu_command_list_clear_depth_attachment(): a paragraph after the
 * first:
 *   "Each begins and ends a pass of its own, outside every pass. A device
 *    without CRGPU_FEATURE_DYNAMIC_RENDERING can't without a framebuffer:
 *    there nothing is recorded, and the caller clears through its own
 *    pass's load operation (CRGPU_LOAD_OP_CLEAR)."
 *   Why: a pass of its own would need a render-pass layout and a
 *   framebuffer for the view, made and kept by Carrottus GPU: the cache
 *   Q4 refuses. Not changed here: a clear inside a pass, which the
 *   backends record differently today (Vulkan in the pass with
 *   `vkCmdClearAttachments`; Metal opens a second encoder without ending
 *   the first, crgpumetalrenderpass.m:604; D3D12 not verified), question 5
 *   in the record.
 */

#if CRGPU_EXT_BUNDLES

/**
 * @brief [ADDED] Chained onto crgpu_bundle_inheritance_desc: the render-pass
 * layout of the passes the bundle is executed in. Since 0.7.0.
 *
 * Required on a device without CRGPU_FEATURE_DYNAMIC_RENDERING, where a
 * bundle is executed only in a pass begun with a compatible layout; taken
 * on a device with it, checked, and otherwise unused. Its colour formats,
 * depth format and sample count are the inheritance desc's own
 * (`color_attachment_formats`, `color_attachment_count`, `depth_format`,
 * a chained crgpu_bundle_multisample_desc's `sample_count`, or 1).
 *
 * Vulkan, without the feature: `VkCommandBufferInheritanceInfo::renderPass`,
 * subpass 0, framebuffer `VK_NULL_HANDLE`, in place of
 * `VkCommandBufferInheritanceRenderingInfo`. D3D12 reads nothing of it but
 * the checks.
 */
typedef struct crgpu_bundle_render_pass_layout_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_BUNDLE_RENDER_PASS_LAYOUT_DESC; `next`
	 * is the rest of crgpu_bundle_inheritance_desc's chain. Set by the
	 * caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The layout, which outlives the bundle until it is recorded again
	 * or destroyed (its destroy's warning). */
	crgpu_render_pass_layout layout;
} crgpu_bundle_render_pass_layout_desc;

/*
 * [CHANGED] crgpu_bundle_inheritance_desc::base: `next` may also chain a
 * crgpu_bundle_render_pass_layout_desc, at most once (since 0.7.0).
 *
 * [CHANGED] crgpu_command_list_begin_bundle(), "Nothing is recorded if":
 * the chain's types gain CR_STRUCT_TYPE_GPU_BUNDLE_RENDER_PASS_LAYOUT_DESC,
 * and last: "or, since 0.7.0, the device wasn't created with
 * CRGPU_FEATURE_DYNAMIC_RENDERING and no
 * crgpu_bundle_render_pass_layout_desc is chained, or its `layout` is
 * NULL, of another device, or differs from the desc in colour attachment
 * count, a colour format, the depth format or the sample count."
 *
 * [CHANGED] crgpu_bundle_inheritance_desc's comment, its first paragraph,
 * gains after "via VkCommandBufferInheritanceRenderingInfo": "(and, on a
 * device without CRGPU_FEATURE_DYNAMIC_RENDERING, a render pass:
 * crgpu_bundle_render_pass_layout_desc)".
 */

#endif /* CRGPU_EXT_BUNDLES */

/*
 * Inside, on every backend: the layout's, framebuffer's and agreement
 * checks are written once in crgpushared.c, run before anything is made
 * or recorded. crgpu___view_facts (crgpushared.h) gains the view's mip
 * level count, array layer count, view type and device (a D3D12 swap
 * chain view's from its image), and every backend's swap chain views fill
 * their range (one level, one layer, the colour aspect), today zeroed
 * (crgpud3d12swapchain.cpp:202, crgpumetalswapchain.m:244,
 * crgpuvulkanswapchain.c:565).
 *
 * ---------------------------------------------------------------------------
 * 5. The rest of the 1.1 gap, inside the Vulkan backend (Q5): no API change
 * ---------------------------------------------------------------------------
 *
 * Built only at CRGPU_VULKAN_MIN_VERSION "1.1", and chosen per device at
 * run time by what it reports; at "1.3" none of it is compiled. Each is a
 * translation the header already allows, and a capability the older path
 * can't express is reported absent, never guessed.
 *
 * - Barriers: synchronization2 (`vkCmdPipelineBarrier2`,
 *   `vkQueueSubmit2`) where the device has it, else
 *   `vkCmdPipelineBarrier` and `vkQueueSubmit`, each 64-bit stage and
 *   access bit of the backend's translation mapped to the 32-bit bit that
 *   holds it (a copy, blit, clear or resolve stage to TRANSFER; a sampled
 *   or storage read to SHADER_READ; NONE to TOP_OF_PIPE as a source and
 *   BOTTOM_OF_PIPE as a destination), the timeline values through
 *   `VkTimelineSemaphoreSubmitInfo`. As D3D12's enhanced barriers would be
 *   translated down to legacy ones: wider, never narrower.
 * - Formats: `VkFormatProperties` where the device has no
 *   VK_KHR_format_feature_flags2 (crgpuvulkan___format_capabilities()).
 *   CRGPU_FORMAT_CAPABILITY_STORAGE and _STORAGE_READ, which need the
 *   without-format bits, come from the device's
 *   `shaderStorageImageWriteWithoutFormat` and
 *   `shaderStorageImageReadWithoutFormat` features as the specification
 *   states for a device without flags2, and are absent where those are.
 * - Timeline semaphores and buffer device addresses: their KHR extensions'
 *   entry points and feature structs below 1.2, required in the base set
 *   (an adapter without them isn't listed).
 * - Feature structs: `VkPhysicalDeviceVulkan12Features` and
 *   `VkPhysicalDeviceVulkan13Features` only on a device of that version;
 *   below, each extension's own structure.
 * - A read-only depth or stencil aspect is stored with
 *   `VK_ATTACHMENT_STORE_OP_NONE`, which needs Vulkan 1.3,
 *   VK_KHR_load_store_op_none, VK_EXT_load_store_op_none or
 *   VK_QCOM_render_pass_store_ops. Without one, no read-only layout:
 *   `VK_ATTACHMENT_STORE_OP_STORE` writes the aspect, so a pass sampling
 *   it breaks Vulkan's feedback-loop rule (VUID-vkCmdDraw-None-10796,
 *   -10797) and leaves a write no read-only barrier makes available.
 *   crgpu_render_pass_layout_create() then refuses a read-only
 *   #depth_attachment_layout with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, and
 *   crgpu_command_list_begin_rendering() a chained
 *   crgpu_rendering_depth_read_only_desc by recording nothing. How a
 *   caller learns it beforehand is question 1 in the record.
 * - Depth resolve modes: CRGPU_ADAPTER_PROPERTIES::depth_resolve_modes
 *   from `VkPhysicalDeviceDepthStencilResolveProperties` where the device
 *   has Vulkan 1.2 or VK_KHR_depth_stencil_resolve, else 0.
 *
 * ---------------------------------------------------------------------------
 * The caller's half, named and not drafted here
 * ---------------------------------------------------------------------------
 *
 * A caller that records passes makes a layout per distinct pass shape and
 * a framebuffer per set of views (per back buffer for a swap chain) before
 * the pass using them is recorded, creates its pipelines against a
 * compatible layout, and destroys a view's framebuffers with the view;
 * when is its choice. Its clears outside a pass become passes of its own
 * with CRGPU_LOAD_OP_CLEAR (LOAD on an aspect not cleared). That half is
 * its own draft, against its own header.
 *
 * ---------------------------------------------------------------------------
 * ABI break, read against abi.txt
 * ---------------------------------------------------------------------------
 *
 * - CRGPU_ADAPTER_PROPERTIES grows by four fields at its end: its size
 *   changes, a listed break before 1.0 (`./check.sh --update-abi` lists
 *   it when built). A caller compiled against 0.7.0's header and run on
 *   the new library would have the library write past its struct: every
 *   caller is rebuilt with the library.
 * - Behaviour: a device created without CRGPU_FEATURE_DYNAMIC_RENDERING
 *   (every device created today, since the bit is new) refuses a pipeline
 *   without a layout and records no pass without a framebuffer. Every
 *   caller that draws adds the bit to `required_features` where the
 *   adapter has it, in the same change (the record counts the device
 *   creations in the workspace).
 * - Additions only otherwise: two handles, six structs (one a frozen
 *   array element), four functions, one feature bit, five struct types,
 *   two result codes; chains that accept more. No enumerator is
 *   renumbered.
 * - The floors change no header: abi.txt is the same at every floor. But
 *   every preset that builds carrottus (each repo's) sets
 *   CRGPU_VULKAN_MIN_VERSION or CRGPU_D3D12_MIN_FEATURE_LEVEL, and the
 *   macOS Metal ones CMAKE_OSX_DEPLOYMENT_TARGET, or stops at configure.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now)
 * ---------------------------------------------------------------------------
 *
 * Each is first seen failing on RADV at run time: the declarations land
 * with stub bodies (a create that succeeds, a begin that records as
 * today), so every refusal and "records nothing" check fails red before
 * its code exists. D3D12 and Metal: the same tests, Not verified yet (X65,
 * the Mac's pass).
 *
 * How the path without the feature runs on the desktop: every drawing
 * fixture always passes a layout and a framebuffer, so the run with the
 * bit checks agreement; each drawing ctest is registered a second time
 * with an argument leaving the bit off, which run_validated.sh's val and
 * sync modes take. Section 5's translations need a device lacking
 * synchronization2, flags2 and store-op-none, which RADV has: a
 * floor-1.1 preset (and its -asan) runs on RADV under the Khronos
 * profiles layer simulating a profile made from the A53's `vulkaninfo
 * --json` (Vulkan 1.1, none of the three, nor VK_KHR_dynamic_rendering),
 * validation above it in the layer order; the profile and the command
 * that made it kept beside the tests, the run a run_validated.sh mode.
 * The A53 run (an NDK build of the GPU tests, an adb runner keeping exit
 * 77, the validation layer pushed) is the build card's.
 *
 * T1 The bit: reported by every D3D12 and Metal adapter and a Vulkan 1.3
 *    one, and by a 1.1 one with VK_KHR_dynamic_rendering (profiled); a
 *    device created with it reports it.
 * T2 The requirement: on a device without the bit, a pipeline without a
 *    layout is CR_RESULT_GPU_INVALID_RENDER_PASS_LAYOUT; a pass without a
 *    framebuffer, a bundle without a layout record nothing (a readback).
 * T3, T4 The layout's and the framebuffer's refusals, each in its order.
 * T5 Agreement: a pass differing from its framebuffer in each rule
 *    records nothing, with the bit and without.
 * T6 Compatibility and lifetime: a pipeline made against a layout then
 *    destroyed draws through a framebuffer of a second, compatible layout
 *    with other load operations; validation silent.
 * T7 The drawing suites twice (above), the same pixels; validation and
 *    synchronization validation silent, warnings fatal; then the profiled
 *    floor-1.1 run, storage-image draws and dispatches among them.
 * T8 Resolves and read-only depth through a framebuffer; on the profiled
 *    device the read-only layout refused (create) and the chained desc
 *    recording nothing (begin).
 * T9 Bundles: one begun against a layout runs in a pass through a
 *    compatible framebuffer; in a bundles-only pass a draw, a bind and a
 *    label record nothing (Vulkan, D3D12).
 * T10 The clears outside every pass, without the bit: nothing recorded;
 *    a pass with CRGPU_LOAD_OP_CLEAR gives the helper's pixels.
 * T11 The properties: api_version the driver's, variant bits cleared, 0 on
 *    D3D12 and Metal; driver_version NUL-terminated, cut at 128, not empty
 *    on Vulkan and D3D12; feature_level and shader_model 0 off D3D12.
 * T12 The floors: configure stops without CRGPU_VULKAN_MIN_VERSION, or
 *    with Metal and no deployment target; at "1.1" the profiled adapter is
 *    listed, at "1.3" not; the step's SPIR-V at "1.1" has version word
 *    0x00010300 and loads there.
 * T13 Section 5 as tables: every 64-bit stage and access bit the backend
 *    emits maps to a 32-bit bit holding it; on the profiled device each
 *    format's capabilities are a subset of the flags2 run's, storage
 *    matching the features; depth_resolve_modes 0 without 1.2 or
 *    VK_KHR_depth_stencil_resolve.
 * T14 No allocation and misuse: a pass through a framebuffer allocates
 *    nothing (cr_noalloc_tests, both kinds of device); the harness gets
 *    factories for the two handles, its device factory adds the bit, and
 *    no new "not covered" line appears.
 * The render area against a view's size at the call bites on Metal only:
 * the Mac's pass. Existing tests that change: every drawing device
 * creation adds the bit (crgpu_device_test.c:693's unknown-bit test keeps
 * bit 63 free); validated_expect.txt gets the second registrations'
 * entries (crgpu_sample_count_misuse gives an incompatible-render-pass
 * VUID on the render-pass path).
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - Vulkan: the specification's render pass chapter
 *   (VkRenderPassCreateInfo, VkAttachmentDescription's layouts and load
 *   and store operations, "Render Pass Compatibility",
 *   VkFramebufferCreateInfo, vkCmdBeginRenderPass and
 *   VkRenderPassBeginInfo, the implicit subpass dependencies),
 *   VkCommandBufferInheritanceInfo, VK_KHR_dynamic_rendering,
 *   VK_KHR_synchronization2, VK_KHR_format_feature_flags2,
 *   VK_KHR_depth_stencil_resolve, VK_KHR_create_renderpass2,
 *   VK_KHR_load_store_op_none; the registry's validusage.json (Vulkan SDK
 *   1.4.363.1) for VkRenderPassBeginInfo's and vkCmdBeginRenderPass's
 *   rules.
 * - D3D12: `ID3D12GraphicsCommandList4::BeginRenderPass` (render target
 *   and depth stencil descriptions per call),
 *   `D3D12_GRAPHICS_PIPELINE_STATE_DESC` (RTVFormats, DSVFormat,
 *   SampleDesc), `D3D12CreateDevice`'s minimum feature level,
 *   `CheckFeatureSupport` (FEATURE_LEVELS, SHADER_MODEL),
 *   `IDXGIAdapter::CheckInterfaceSupport` (the user-mode driver's
 *   version). Not verified yet (X65).
 * - Metal: `MTLRenderPassDescriptor` (attachments per encoder),
 *   `MTLRenderPipelineDescriptor` (colorAttachments' pixel formats, depth
 *   and stencil formats, rasterSampleCount), `supportsFamily:` for
 *   MTLGPUFamilyMetal3 and MTLGPUFamilyMetal4. Not verified yet (the
 *   Mac's pass).
 * - The approved drafts not yet built that touch the same declarations:
 *   crgpu_depth_only_pipeline_draft.h (S89: a pipeline with no colour
 *   attachment, which a layout of no colour attachment and a depth format
 *   describes) and crgpu_room_before_1_0_draft.h (the swap chain's
 *   rebuild, after which its views' framebuffers are made again).
 */
