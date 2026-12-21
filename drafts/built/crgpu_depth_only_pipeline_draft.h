/*
 * crgpu_depth_only_pipeline_draft.h - Carrottus GPU's graphics pipelines
 * may have no fragment stage (a depth-only or stencil-only pipeline: shadow
 * maps, depth pre-passes), and each colour attachment's channels may be
 * masked from writing (the colour write mask). Card S89.
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S89), Q1 to Q4
 * each (a), as recommended. Not built.
 *
 * Found 2026-12-01 by a caller porting D3D12 samples to Carrottus GPU: a
 * shadow-map pass and a depth-bounds pass, both depth-only in their
 * originals (a pipeline state with a null pixel shader and no render
 * target), had to be given an empty fragment shader, since
 * crgpu_graphics_pipeline_create() refuses a NULL fragment_module with
 * CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED. The picture is the
 * same; the cost is a fragment stage the GPU runs for every covered pixel
 * of a pass whose only output is depth, and a shader every such caller
 * writes for nothing. The write mask is the other half of the same gap:
 * every backend hard-codes "all channels" today (Vulkan's colorWriteMask,
 * D3D12's RenderTargetWriteMask, Metal's default writeMask), so a pass
 * that must keep a colour attachment bound but leave some or all of its
 * channels alone (a stencil-only draw in a colour pass, an alpha channel
 * kept for a later pass, a pre-pass with the colour target bound) has no
 * way to say so short of a blend state that reproduces the destination.
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. Not compilable: it names types crgpu.h and
 * crcore.h declare.
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * change below is listed against the ABI snapshot (./check.sh
 * --update-abi carrottus) when built. Struct-type and result-code numbers
 * are not assigned here: they are numbered when built, in their blocks
 * (today held: results to 393, 380 to 386 by drafts; struct types to
 * 1041, 1036 and 1037 also claimed by crgpu_format_uses_draft.h).
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (crgpu_blend_attachment_desc, 5508 to
 * 5532, frozen; crgpu_graphics_pipeline_desc, 5696, its stages 5707 to
 * 5745, its blend array 5883 to 5897, color_attachment_formats and
 * color_attachment_count 5899 to 5916; crgpu_graphics_pipeline_stencil_desc
 * and crgpu_graphics_pipeline_multisample_desc, 6030 to 6085;
 * crgpu_graphics_pipeline_create(), 6087 to 6187;
 * CRGPU_FEATURE_INDEPENDENT_BLEND, 549; CRGPU_MAX_COLOR_ATTACHMENTS, 5385),
 * include/crcore.h (CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS 226,
 * CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED 306), and the backends
 * (crgpuvulkanshader.c: the stage check 315, the fragment stage 402, the
 * colour blend attachments 573 to 594 with colorWriteMask hard-coded at
 * 584; crgpud3d12shader.cpp: the blend desc 120 to 150 with
 * RenderTargetWriteMask hard-coded at 147, the stage checks 753, the PS
 * already conditional at 475 and 871; crgpumetalshader.m: the stage check
 * 364, the fragment function 401 to 406, 448 and 521, colorAttachments'
 * writeMask never set, so Metal's default, all channels).
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * Two things every graphics API has and Carrottus GPU refuses or hides:
 *
 *   (1) A pipeline with no fragment stage. Vulkan, D3D12 and Metal all
 *       build one: rasterization still runs, the depth and stencil tests
 *       and writes still run (depth from the interpolated position), and
 *       no fragment shader is invoked. It is the standard shape of a shadow
 *       map and a depth pre-pass, and the cheapest: on tile-based GPUs
 *       (Apple's) a pass with no fragment work and no colour store is the
 *       fast path, and on immediate-mode GPUs the fragment stage's launch
 *       is skipped. Refusing it is a decision Carrottus makes for the
 *       caller (that every pipeline shades), which its first rule forbids.
 *
 *   (2) The colour write mask. Each API has one per colour attachment, R,
 *       G, B and A. Carrottus writes all four on every backend without
 *       saying so; the choice is hidden, and a caller who needs another
 *       has no call.
 *
 * Both are pipeline state, both are on all three APIs with the same
 * meaning, and neither needs a feature bit.
 *
 * ---------------------------------------------------------------------------
 * The three APIs compared
 * ---------------------------------------------------------------------------
 *
 * No fragment stage.
 *  - Vulkan: VkGraphicsPipelineCreateInfo::pStages simply leaves out
 *    VK_SHADER_STAGE_FRAGMENT_BIT. The spec's "Fragment Operations": with
 *    no fragment shader, the depth and stencil tests and writes happen as
 *    usual, and "the values of any fragment shader outputs are undefined",
 *    so a colour attachment written by such a pipeline holds undefined
 *    values where it is covered, unless its colorWriteMask is 0. With
 *    dynamic rendering and VkPipelineRenderingCreateInfo::
 *    colorAttachmentCount 0, pColorBlendState is ignored. Alpha to
 *    coverage reads the alpha of fragment output location 0: with no
 *    fragment shader it reads an undefined value (to confirm at build
 *    against the VUIDs: VkGraphicsPipelineCreateInfo has rules on
 *    alphaToCoverageEnable and the fragment shader's Location 0 output).
 *    Mesh pipelines (VK_EXT_mesh_shader) may leave the fragment stage out
 *    the same way.
 *  - D3D12: D3D12_GRAPHICS_PIPELINE_STATE_DESC::PS (and the mesh stream's
 *    PS subobject) left as an empty D3D12_SHADER_BYTECODE: "depth-only
 *    rendering" in Microsoft's documentation, with NumRenderTargets 0.
 *    With render targets bound and no PS, nothing is written to them (the
 *    D3D11 rule D3D12 keeps; to confirm at build against the debug layer:
 *    a PSO with NumRenderTargets above 0 and no PS may warn).
 *    AlphaToCoverageEnable with no PS: no alpha to read; the debug layer's
 *    behaviour to confirm at build.
 *  - Metal: MTLRenderPipelineDescriptor::fragmentFunction nil is valid
 *    ("depth-only" rendering, Apple's documentation of fragmentFunction);
 *    rasterizationEnabled stays YES. A colour attachment's pixelFormat may
 *    be set with no fragment function; it isn't written. For
 *    MTLMeshRenderPipelineDescriptor a nil fragmentFunction is likewise
 *    allowed (to confirm at build against the macOS SDK's
 *    MTLRenderPipeline.h).
 *
 *  So the three agree on depth and stencil, and disagree only on what a
 *  colour attachment holds after a draw with no fragment shader: undefined
 *  on Vulkan, untouched on D3D12 and Metal. Carrottus takes the narrowest:
 *  a pipeline with no fragment stage has no colour attachments (Q2).
 *
 * The colour write mask.
 *  - Vulkan: VkPipelineColorBlendAttachmentState::colorWriteMask,
 *    VK_COLOR_COMPONENT_R_BIT 0x1, G 0x2, B 0x4, A 0x8, per attachment,
 *    read whether blendEnable is set or not. Without the independentBlend
 *    feature every element of pAttachments must be identical, the mask
 *    included (VUID-VkPipelineColorBlendStateCreateInfo-pAttachments-00605).
 *    0 is valid: nothing written.
 *  - D3D12: D3D12_RENDER_TARGET_BLEND_DESC::RenderTargetWriteMask,
 *    D3D12_COLOR_WRITE_ENABLE_RED 1, GREEN 2, BLUE 4, ALPHA 8, per
 *    target; with D3D12_BLEND_DESC::IndependentBlendEnable FALSE only
 *    RenderTarget[0] is read and applies to every target. 0 is valid.
 *  - Metal: MTLRenderPipelineColorAttachmentDescriptor::writeMask,
 *    MTLColorWriteMaskRed 0x8, Green 0x4, Blue 0x2, Alpha 0x1 (the
 *    reverse bit order of the other two), per attachment, always
 *    independent. MTLColorWriteMaskNone 0 is valid.
 *  - WebGPU, for practice: GPUColorTargetState::writeMask, GPUColorWrite
 *    RED 1, GREEN 2, BLUE 4, ALPHA 8, default ALL. SDL_GPU:
 *    SDL_GPUColorTargetBlendState::color_write_mask, with an
 *    enable_color_write_mask bool whose false means "all".
 *  - A channel the format doesn't have (G, B and A of R8_UNORM) is ignored
 *    by all three.
 *
 * ---------------------------------------------------------------------------
 * The declarations
 * ---------------------------------------------------------------------------
 */

/* --- crgpu.h: the pipeline's stages ------------------------------------- */

typedef struct crgpu_graphics_pipeline_desc {
	CR_STRUCT_BASE base; /* unchanged; see [CHANGED] chain text below */
	/* ... */

	/**
	 * [CHANGED] Compiled fragment shader module, or NULL for a pipeline
	 * with no fragment stage. Was "Required."
	 *
	 * Why: (1) above. NULL is a choice the caller states by leaving the
	 * field out, as for geometry_module and the tessellation modules; it
	 * hides nothing, since the rules below make a pipeline with no
	 * fragment stage one that writes depth and stencil only, and refuse
	 * anything that would need a fragment output.
	 *
	 * With NULL, on every backend:
	 * - #color_attachment_count is 0 (refused otherwise,
	 *   CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED), and the pass it
	 *   draws in has no colour attachments either (a pass's count and
	 *   formats are the pipeline's, as today);
	 * - no chained crgpu_graphics_pipeline_multisample_desc has
	 *   alpha_to_coverage (refused, the same code);
	 * - the depth and stencil tests and writes run as with a fragment
	 *   stage, the depth being the rasterized position's (no shader can
	 *   change it);
	 * - #depth_format may be CRGPU_FORMAT_UNKNOWN: such a pipeline writes
	 *   nothing a pass keeps, and is allowed, as all three APIs allow it
	 *   (its only effect is a vertex or mesh stage's own storage writes,
	 *   where the device allows them).
	 *
	 * Maps to: VkGraphicsPipelineCreateInfo::pStages without a
	 * VK_SHADER_STAGE_FRAGMENT_BIT stage (Vulkan);
	 * D3D12_GRAPHICS_PIPELINE_STATE_DESC::PS, or the mesh stream's PS
	 * subobject, left empty (D3D12); MTLRenderPipelineDescriptor's or
	 * MTLMeshRenderPipelineDescriptor's fragmentFunction nil (Metal).
	 * Since 0.8.0.
	 */
	crgpu_shader_module fragment_module;

	/* ... every other field unchanged ... */
} crgpu_graphics_pipeline_desc;

/* --- crgpu.h: the colour write mask ------------------------------------- */

/**
 * [ADDED] @brief Which channels of a colour attachment a pipeline writes.
 * A combination of CRGPU_COLOR_WRITE_* bits; 0 writes none. A bit for a
 * channel the attachment's format doesn't have is ignored, on every
 * backend. Bits other than the four below are refused.
 *
 * Why: (2) above. A typedef of its own, not a bare uint8_t, so the bits
 * have a home and grow by appended values if an API ever adds a channel.
 *
 * Maps to: VkColorComponentFlags (Vulkan, the same bits);
 * D3D12_COLOR_WRITE_ENABLE (D3D12, the same bits); MTLColorWriteMask
 * (Metal, the bits reversed: the backend translates each).
 * Since 0.8.0.
 */
typedef uint32_t CRGPU_COLOR_WRITE_MASK;

enum {
	CRGPU_COLOR_WRITE_R   = 0x1, /**< [ADDED] Red. */
	CRGPU_COLOR_WRITE_G   = 0x2, /**< [ADDED] Green. */
	CRGPU_COLOR_WRITE_B   = 0x4, /**< [ADDED] Blue. */
	CRGPU_COLOR_WRITE_A   = 0x8, /**< [ADDED] Alpha. */
	CRGPU_COLOR_WRITE_ALL = 0xF  /**< [ADDED] All four; what a pipeline
	                              *   without the chained struct below
	                              *   writes, as before 0.8.0. */
};

/**
 * [ADDED] @brief Chained onto crgpu_graphics_pipeline_desc: the channels
 * each colour attachment is written in. Since 0.8.0 (card S89).
 *
 * Without it every channel of every colour attachment is written, as
 * before 0.8.0: leaving it out means the addition isn't used
 * (STRUCT_BASE_TODO.md, rule 7), which is the behaviour every existing
 * pipeline already has, not a new default.
 *
 * Why a chained struct (Q1): crgpu_blend_attachment_desc is frozen ("It
 * never changes; a new need gets a new type"), so the mask can't join it;
 * and a required array in crgpu_graphics_pipeline_desc would need its zero
 * refused (rule 7), while 0, "write nothing", is a value every API takes
 * and a caller needs (a stencil-only draw in a colour pass).
 *
 * Rules, on every backend:
 * - Entry i is for crgpu_graphics_pipeline_desc::color_attachment_formats[i];
 *   only the first color_attachment_count are read.
 * - Each is a combination of CRGPU_COLOR_WRITE_* bits, or refused.
 * - Two of the first color_attachment_count that differ need a device
 *   created with CRGPU_FEATURE_INDEPENDENT_BLEND, as differing blend
 *   attachments do (Vulkan and D3D12 read the mask with the blend state:
 *   without independent blend, one state for every attachment).
 * - The mask applies whether blending is enabled or not: with blending,
 *   the blended value is written in the masked channels only.
 * - Chained onto a pipeline with no fragment stage (and so no colour
 *   attachments) it is accepted and reads nothing (Q3).
 *
 * Maps to: VkPipelineColorBlendAttachmentState::colorWriteMask (Vulkan);
 * D3D12_RENDER_TARGET_BLEND_DESC::RenderTargetWriteMask (D3D12);
 * MTLRenderPipelineColorAttachmentDescriptor::writeMask, bits reversed
 * (Metal).
 */
typedef struct crgpu_graphics_pipeline_color_write_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_COLOR_WRITE_DESC
	 * (numbered when built); `next` is the rest of
	 * crgpu_graphics_pipeline_desc's chain. Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The channels written in each colour attachment, entry i for
	 * attachment i. Each 0 to CRGPU_COLOR_WRITE_ALL. */
	CRGPU_COLOR_WRITE_MASK write_masks[CRGPU_MAX_COLOR_ATTACHMENTS];
} crgpu_graphics_pipeline_color_write_desc;

/* --- crcore.h ----------------------------------------------------------- */

enum {
	/**
	 * [ADDED] CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_COLOR_WRITE_DESC,
	 * numbered when built in Carrottus GPU's block (rule 8).
	 */
	CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_COLOR_WRITE_DESC = /* when built */ 0,

	/**
	 * [ADDED] CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK: a write mask holds a
	 * bit other than CRGPU_COLOR_WRITE_ALL's four. Numbered when built
	 * (Q4).
	 */
	CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK = /* when built */ 0,
};

/**
 * [CHANGED] CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED (306) keeps
 * its number and name; its comment in crcore.h becomes: "Neither a vertex
 * nor a mesh shader, or no fragment shader where the pipeline's other state
 * needs one (a colour attachment, alpha to coverage)." The name still says
 * what it refuses: a fragment shader required by the rest of the desc.
 */

/* --- crgpu.h: crgpu_graphics_pipeline_create()'s refusals ---------------- */

/**
 * [CHANGED] The @retval list, in the order checked, with only the changed
 * and added lines shown; every other line unchanged and in place:
 *
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in `desc->base.next`'s
 *         chain is none of crgpu_graphics_pipeline_stencil_desc,
 *         crgpu_graphics_pipeline_multisample_desc and (since 0.8.0)
 *         crgpu_graphics_pipeline_color_write_desc.
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN The chain holds two of any.
 * @retval CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED
 *         Both `desc->vertex_module` and `desc->mesh_module` are NULL; or
 *         (since 0.8.0) `desc->fragment_module` is NULL and either
 *         `desc->color_attachment_count` is above 0 or a chained
 *         crgpu_graphics_pipeline_multisample_desc has alpha_to_coverage.
 *         Was: `desc->fragment_module` is NULL, or both are.
 *         Checked where it is today (before CR_RESULT_GPU_INVALID_SHADER_STAGE),
 *         except the alpha-to-coverage half, checked with the chain's
 *         other contents, after CR_RESULT_GPU_INVALID_SAMPLE_COUNT
 *         (Q2's order note).
 * ... CR_RESULT_GPU_INVALID_SHADER_STAGE to CR_RESULT_GPU_INVALID_BLEND_OP
 *     unchanged ...
 * @retval CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK A
 *         crgpu_graphics_pipeline_color_write_desc is chained and one of
 *         its first `desc->color_attachment_count` masks, in index order,
 *         holds a bit outside CRGPU_COLOR_WRITE_ALL. Checked after the
 *         blend factors and ops, before independent blend. Since 0.8.0.
 * @retval CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED Two of the first
 *         `desc->color_attachment_count` blend attachments differ, or
 *         (since 0.8.0) two of a chained
 *         crgpu_graphics_pipeline_color_write_desc's first
 *         `desc->color_attachment_count` masks differ, and the device
 *         wasn't created with CRGPU_FEATURE_INDEPENDENT_BLEND.
 * ... the rest unchanged ...
 */
CR_RESULT crgpu_graphics_pipeline_create(
    crgpu_device device,
    const crgpu_graphics_pipeline_desc *desc,
    crgpu_graphics_pipeline *out_pipeline);

/**
 * [CHANGED] crgpu_graphics_pipeline_desc::base's comment names the third
 * chained struct: "`next` is NULL or a chain of a
 * crgpu_graphics_pipeline_stencil_desc, a
 * crgpu_graphics_pipeline_multisample_desc and (since 0.8.0) a
 * crgpu_graphics_pipeline_color_write_desc, each at most once."
 *
 * [CHANGED] crgpu_graphics_pipeline_desc::color_attachment_count's comment:
 * "0 for a pipeline that writes depth only" stays, and gains "and 0 when
 * #fragment_module is NULL".
 *
 * Not changed: the bundle inheritance desc and crgpu_rendering_begin_desc.
 * A pass's colour attachments already follow its pipelines' count, so a
 * depth-only pass is a pass with no colour attachments, as today.
 */

/*
 * ---------------------------------------------------------------------------
 * ABI breaks
 * ---------------------------------------------------------------------------
 *
 * None: additions only. No struct changes layout (the mask is a new
 * chained struct; fragment_module's field is unchanged, only what it may
 * hold). Two new enum names (a struct type and a result code), one new
 * typedef and its five values. One behaviour widening: a desc with a NULL
 * fragment_module and no colour attachment, refused before, is now a
 * pipeline. A caller relying on that refusal to catch a forgotten fragment
 * module still has it whenever the pipeline has a colour attachment, which
 * a forgotten one almost always does (Q2 (b) keeps the old refusal).
 *
 * ---------------------------------------------------------------------------
 * Tests (carrottus' own suites; each seen failing first)
 * ---------------------------------------------------------------------------
 *
 * crgpu_objects_test:
 *  1. A depth-only pipeline (vertex stage, no fragment, depth format,
 *     no colour attachment) draws a quad at a known depth into a cleared
 *     D32_FLOAT image; read back, the covered texels hold the quad's depth
 *     and the rest the clear. Seen failing first: refused with
 *     CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED today.
 *  2. The same with a stencil desc chained (stencil-only write, depth test
 *     off): the stencil read back holds the reference where covered.
 *  3. A mesh-stage pipeline with no fragment stage, where the device has
 *     CRGPU_FEATURE_MESH_SHADING, read back as 1.
 *  4. A depth-only pipeline used in a pass with read-only depth (card
 *     A11's chained begin desc) and the depth test on: draws nothing that
 *     writes, accepted, and the layer silent (a shadow test pass).
 *  5. The write mask: four draws of an opaque colour over a cleared
 *     R8G8B8A8_UNORM image, masks R, G|A, 0 and ALL, each read back: only
 *     the masked channels changed. One draw with blending on and mask R|B:
 *     the blended value in R and B, G and A the clear.
 *  6. Two attachments with differing masks on a device with
 *     CRGPU_FEATURE_INDEPENDENT_BLEND, each read back; refused without it.
 *  7. Every refusal in the contract's order: a NULL fragment with one
 *     colour attachment; a NULL fragment with alpha to coverage; a mask of
 *     0x10, and of 0x10 in entry 1 with entry 0 valid; differing masks
 *     without independent blend; the color write desc twice in the chain;
 *     and a mask beyond color_attachment_count left unread (0xFF there,
 *     accepted).
 *  8. Under run_validated.sh's validation and synchronization modes: no
 *     message for 1 to 6.
 *
 * crgpu_device_test: nothing (no feature bit, no property).
 * cr_misuse_tests: regenerated from abi.txt after --update-abi (no new
 * call; the new struct's zeroed misuse, a chained struct of type 0, is
 * the generator's).
 * cr_noalloc_tests: nothing (no per-draw call).
 *
 * The D3D12 and Metal halves written to their documentation and listed
 * "Not verified yet" for the port passes; their test shaders (a vertex
 * shader alone) through dxc -WX and CR_SHADERS_CHECK_METAL.
 *
 * ---------------------------------------------------------------------------
 * What each backend does
 * ---------------------------------------------------------------------------
 *
 * Shared (crgpushared.c): the stage rule, the chain walk with the new
 * type, the masks' bits and their independence, in the order above; each
 * backend's own check at its line (crgpuvulkanshader.c 315,
 * crgpud3d12shader.cpp 753, crgpumetalshader.m 364) loses its fragment
 * half and keeps the vertex-or-mesh half until the shared check replaces
 * it.
 *
 * Vulkan (crgpuvulkanshader.c): the fragment VkPipelineShaderStageCreateInfo
 * is left out of pStages when fragment_module is NULL (stageCount one
 * less); colorWriteMask from the chained struct's entry i, else all four
 * bits (line 584), the bits passed as they are. pColorBlendState stays
 * filled (attachmentCount 0 with no colour attachments).
 *
 * D3D12 (crgpud3d12shader.cpp): PS is already left empty when
 * fragment_module is NULL (475 for the mesh stream, 871 for the classic
 * desc); only the refusal at 753 changes. RenderTargetWriteMask from the
 * entry, else D3D12_COLOR_WRITE_ENABLE_ALL (147); IndependentBlendEnable
 * set when the masks differ, as it is when the blend states differ.
 *
 * Metal (crgpumetalshader.m): fragmentFunction left nil (448, 521) and the
 * NULL module never dereferenced (401 to 406); the Metal layout check
 * (CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH) skips the absent stage.
 * colorAttachments[i].writeMask set from the entry, each bit translated
 * (R to MTLColorWriteMaskRed, and on), else MTLColorWriteMaskAll, set
 * explicitly rather than left as Metal's default.
 *
 * ---------------------------------------------------------------------------
 * Questions
 * ---------------------------------------------------------------------------
 *
 * Q1. THE WRITE MASK'S SHAPE.
 *     (a) RECOMMENDED. A chained crgpu_graphics_pipeline_color_write_desc,
 *         an array of masks for the pipeline's attachments, absent meaning
 *         every channel, as today. Follows the stencil and multisample
 *         descs on the same chain; no layout changes; rule 7 holds, since
 *         absence means "the addition isn't used" and that is what every
 *         pipeline does now.
 *     (b) A required array in crgpu_graphics_pipeline_desc. Its zero must
 *         be refused (rule 7), but 0 means "write nothing", a real value
 *         on every API; so the field would need an inverted sense ("the
 *         channels not written") or a separate "set" flag, each worse to
 *         read, and every caller changes.
 *     (c) A new frozen crgpu_blend_attachment_desc2 with the mask, and a
 *         second array: every caller moves to the new type for one field,
 *         and the old array stays beside it until 1.0.
 *
 * Q2. A PIPELINE WITH NO FRAGMENT STAGE AND A COLOUR ATTACHMENT.
 *     (a) RECOMMENDED. Refused (CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_
 *         REQUIRED): Vulkan leaves the attachment's covered texels
 *         undefined where D3D12 and Metal leave them alone, so the only
 *         portable form has no colour attachment. A depth-only pass then
 *         has no colour attachments, its usual shape; a caller who wants
 *         colour kept and depth written draws with a fragment stage and a
 *         mask of 0 (Q1).
 *     (b) Keep today's refusal of every NULL fragment module and add an
 *         explicit chained "no fragment stage" struct: catches a forgotten
 *         module even with no colour attachment, at the cost of a struct
 *         whose only content is a decision NULL already states.
 *     (c) Allowed with a mask of 0 required on every attachment: portable,
 *         but ties the stage rule to Q1's struct, and gains nothing (b)
 *         or a fragment stage with mask 0 doesn't give.
 *     Order note: the alpha-to-coverage half is checked after the chain's
 *     sample count (it reads the multisample desc), the colour half where
 *     the code is checked today.
 *
 * Q3. THE MASK DESC ON A PIPELINE WITH NO COLOUR ATTACHMENTS.
 *     (a) RECOMMENDED. Accepted, nothing read: masks past
 *         color_attachment_count are unread already, and a caller sharing
 *         one chain between pipelines isn't refused for it.
 *     (b) Refused as meaningless. Stricter, but no API treats it as an
 *         error, and it would be the only chained struct refused for being
 *         unused.
 *
 * Q4. THE CODE FOR A BAD MASK.
 *     (a) RECOMMENDED. A new CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK, as
 *         each of the pipeline's value checks has its own
 *         (INVALID_BLEND_FACTOR, INVALID_BLEND_OP, INVALID_STENCIL_OP):
 *         Carrottus' errors say what kind of failure it was by code alone.
 *     (b) Bits above 0xF ignored, as a format's missing channels are. A
 *         silent choice: a caller's wrong constant would pass unseen.
 *
 * Video: n/a (pipeline state; no queue, format or sampler is touched).
 */
