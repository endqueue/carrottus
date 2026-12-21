/*
 * crgpu_immutable_samplers_draft.h - Carrottus GPU's immutable samplers, on
 * the set-layout binding, as card S7 decided them, and the border colour a
 * sampler reads outside its texture, which no desc chooses today.
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S90), every
 * question as recommended. Not built.
 * Card S7 decided 2026-10-28 with the user: "immutable samplers go on the
 * set-layout binding, in the core API (not an EXT: every backend meets the
 * contract): native on Vulkan, folded into the root signature D3D12 builds
 * from the layout as static samplers, bound by the Metal backend whenever
 * the set is bound. The immutable sampler's desc has a struct base, so a
 * YCbCr conversion can chain onto it" (CLAUDE.md, "Known gaps"). This draft
 * follows that shape and asks only what S7 left open (Q1 to Q4). The border
 * colour (Q5 to Q7) sits beside it because a D3D12 static sampler can only
 * take one of three fixed border colours, so the two shapes must agree.
 *
 * Found by a caller porting work (2026-12-01): an image scaled into a
 * letterboxed target clamps to its edge where the original read a border,
 * since a sampler with CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER reads a colour no
 * desc chose (transparent black on every backend today, by each backend's
 * zero: a default that hides a choice).
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (crgpu_descriptor_binding_desc 4407 to
 * 4432, frozen; crgpu_descriptor_set_layout_desc 4446 to 4458;
 * crgpu_descriptor_set_layout_create() 4460 to 4514; crgpu_descriptor_set_create()
 * 4682; CRGPU_ADDRESS_MODE 4715 to 4725; crgpu_sampler_desc 4750 to 4792;
 * crgpu_sampler_create() 4794 to 4818; crgpu_write_descriptor_set and
 * crgpu_device_update_descriptor_sets() 4866 to 4952;
 * CRGPU_ADAPTER_PROPERTIES::max_samplers 907 to 912), include/crcore.h
 * (CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC 1012,
 * CR_STRUCT_TYPE_GPU_SAMPLER_DESC 1015), STRUCT_BASE_TODO.md's rules, and
 * the backends: crgpuvulkandescriptors.c (borderColor fixed to
 * VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, 76; pImmutableSamplers NULL,
 * 159), crgpud3d12descriptors.cpp (D3D12_SAMPLER_DESC zeroed, so
 * BorderColor {0,0,0,0}, 272 to 296), crgpud3d12shader.cpp (the root
 * signature from the layouts, a sampler table per set at register = binding
 * and space = set, 195 to 302; NumStaticSamplers 0, 357 to 362;
 * D3D_ROOT_SIGNATURE_VERSION_1, 367), crgpumetaldescriptors.m
 * (MTLSamplerDescriptor with supportArgumentBuffers and no borderColor set,
 * so MTLSamplerBorderColorTransparentBlack, 80 to 101; the argument encoder
 * per layout, 279; each set's argument buffer made at
 * crgpu_descriptor_set_create, 470 to 497; samplers encoded by
 * setSamplerState:atIndex:, 611 and 620). Carrottus 0.7.0, untagged. Not
 * compilable: it repeats declarations of crgpu.h and crcore.h to show them
 * changed. Every declaration below is marked [ADDED], [CHANGED] or
 * [REMOVED]; nothing unmarked changes.
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * break below is listed against the ABI snapshot (./check.sh --update-abi
 * carrottus).
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * 1. Immutable samplers. Most samplers a pipeline uses are fixed for its
 *    life: a linear clamp, a shadow comparison, a point sampler for a
 *    lookup table. Today each is a crgpu_sampler object written into every
 *    descriptor set that uses it: on D3D12 each takes a slot of the
 *    device's sampler heap (CRGPU_ADAPTER_PROPERTIES::max_samplers caps the
 *    device at 2048) and its table is set at every bind; on Vulkan each set
 *    carries a sampler descriptor written by hand. D3D12's static samplers
 *    cost no heap slot and no binding; Vulkan's immutable samplers need no
 *    write and let the driver compile the sampler into the shader. The
 *    decision (S7) is taken; this draft is its shape.
 *
 * 2. The border colour. CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER says "a border
 *    color is read outside the texture" and nothing says which. Every
 *    backend reads transparent black today because each one's zero happens
 *    to mean it (Vulkan's code sets it; D3D12's zeroed float[4]; Metal's
 *    descriptor default). That is a hidden default (Carrottus' first rule;
 *    STRUCT_BASE_TODO.md rule 7), and a caller wanting opaque black or
 *    white has no way to ask.
 *
 * ---------------------------------------------------------------------------
 * The three APIs compared
 * ---------------------------------------------------------------------------
 *
 * Immutable samplers:
 *  - Vulkan: VkDescriptorSetLayoutBinding::pImmutableSamplers, an array of
 *    descriptorCount VkSampler handles, for VK_DESCRIPTOR_TYPE_SAMPLER and
 *    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER bindings. A set made from
 *    the layout has the samplers already; a write to a SAMPLER binding with
 *    immutable samplers is invalid, and a COMBINED_IMAGE_SAMPLER write's
 *    sampler is ignored. The descriptors still count against the pool's
 *    sampler sizes. Whether a VkSampler may be destroyed while a layout
 *    made with it lives: the spec lets implementations keep only the
 *    handle, so the sampler outlives every layout, set and pipeline that
 *    uses it (to confirm at build against the current spec text). A
 *    sampler with a VkSamplerYcbcrConversion must be immutable.
 *  - D3D12: D3D12_STATIC_SAMPLER_DESC in D3D12_ROOT_SIGNATURE_DESC::
 *    pStaticSamplers: filter, address modes, MipLODBias, MaxAnisotropy,
 *    ComparisonFunc, BorderColor (D3D12_STATIC_BORDER_COLOR:
 *    TRANSPARENT_BLACK, OPAQUE_BLACK, OPAQUE_WHITE; the _UINT forms only in
 *    D3D12_STATIC_SAMPLER_DESC1, root signature version 1.2, Agility SDK),
 *    MinLOD, MaxLOD, ShaderRegister, RegisterSpace, ShaderVisibility. A
 *    description, not an object: nothing to keep alive. Up to 2032 static
 *    samplers a root signature (to confirm at build). A static sampler's
 *    register must not also be in a sampler descriptor table.
 *  - Metal: no layout object. A sampler in an argument buffer is an
 *    MTLSamplerState (supportArgumentBuffers YES) encoded with
 *    setSamplerState:atIndex:. MSL's constexpr samplers are compiled into
 *    the shader, which would need the samplers at shader translation time;
 *    Carrottus' Metal shaders are translated before any layout exists
 *    (crgpu_msl), so the backend encodes the layout's sampler states into
 *    each set's argument buffer when the set is made, which is S7's "bound
 *    by the Metal backend whenever the set is bound".
 *
 * Border colours:
 *  - Vulkan: VkSamplerCreateInfo::borderColor, VkBorderColor: FLOAT_ and
 *    INT_ forms of TRANSPARENT_BLACK, OPAQUE_BLACK, OPAQUE_WHITE (six
 *    values, core); any colour through VK_EXT_custom_border_color
 *    (FLOAT_CUSTOM_EXT, INT_CUSTOM_EXT; optional, with its own sampler
 *    count limit, maxCustomBorderColorSamplers, 4000 on many drivers). The
 *    float form is for float and normalized formats, the int form for
 *    integer formats; mismatched, the read is undefined (to confirm the
 *    exact rule at build).
 *  - D3D12: D3D12_SAMPLER_DESC::BorderColor, any float[4]; D3D12_SAMPLER_DESC2
 *    with UintBorderColor and D3D12_SAMPLER_FLAG_UINT_BORDER_COLOR (Agility
 *    SDK). Static samplers: the three enumerated colours only (above).
 *  - Metal: MTLSamplerDescriptor::borderColor, MTLSamplerBorderColor:
 *    TransparentBlack, OpaqueBlack, OpaqueWhite; no custom colour. Read
 *    only with MTLSamplerAddressModeClampToBorderColor, which is on every
 *    macOS GPU and on iOS from iOS 14 (the Apple family it needs there to
 *    confirm at build).
 *
 * So: the three colours are the set every backend has, for a sampler made
 * alone and for an immutable one, with no feature and no Agility SDK.
 * Anything else is an extension on Vulkan, an Agility-SDK path on D3D12 and
 * missing on Metal.
 *
 * ---------------------------------------------------------------------------
 * Declarations
 * ---------------------------------------------------------------------------
 */

/* --- include/crcore.h ---------------------------------------------------- */

/* [ADDED] Struct types, in Carrottus GPU's block, numbered when built. */
CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_IMMUTABLE_SAMPLERS_DESC; /* numbered when built */

/* [ADDED] Result codes, in Carrottus GPU's block, numbered when built.
 *
 * CR_RESULT_GPU_INVALID_BORDER_COLOR: a sampler desc with an address mode
 *   of CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER has a border_color that is not a
 *   CRGPU_BORDER_COLOR value (0 included). Why its own code: a program
 *   branches on it to fill the field it left out, and no existing code
 *   says "an enum field of the sampler desc".
 * CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING: an entry of a
 *   crgpu_descriptor_set_layout_immutable_samplers_desc names a binding the
 *   layout doesn't declare, one whose type is neither
 *   CRGPU_DESCRIPTOR_TYPE_SAMPLER nor _COMBINED_IMAGE_SAMPLER, or one named
 *   by an earlier entry too, or has a NULL `samplers`.
 * No code for a write to an immutable binding: the write call is void, so
 * that write is one more "nothing written" rule (below).
 */

/* --- include/crgpu.h, beside CRGPU_ADDRESS_MODE ---------------------------- */

/**
 * [ADDED] The colour a sampler reads outside its texture, where an address
 * mode is CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER.
 *
 * The three colours every backend has, for a sampler made alone and for an
 * immutable one (a D3D12 static sampler takes no other). Read by float,
 * normalized and depth formats: each component is 0 or 1 in the format's
 * own channels (a depth comparison reads 0 or 1 as the depth). What an
 * integer format reads at the border is undefined (Q7). Starts at 1: 0 is
 * not a colour, so a zeroed desc that asks for the border is refused.
 *
 * Maps to: VK_BORDER_COLOR_FLOAT_* (Vulkan); D3D12_SAMPLER_DESC::BorderColor
 * {0,0,0,0}, {0,0,0,1}, {1,1,1,1} or D3D12_STATIC_BORDER_COLOR_* (D3D12);
 * MTLSamplerBorderColor* (Metal).
 *
 * Why: the address mode exists and its colour was a hidden default.
 * Values appended with explicit numbers, never inserted.
 */
typedef uint32_t CRGPU_BORDER_COLOR;
enum {
	/** (0, 0, 0, 0). */
	CRGPU_BORDER_COLOR_TRANSPARENT_BLACK = 1,
	/** (0, 0, 0, 1). */
	CRGPU_BORDER_COLOR_OPAQUE_BLACK      = 2,
	/** (1, 1, 1, 1). */
	CRGPU_BORDER_COLOR_OPAQUE_WHITE      = 3
};

/**
 * @brief Configuration descriptor for a texture sampler.
 *
 * [CHANGED] grows one field, #border_color, at its end (Q5 a). Before 1.0 a
 * based struct may grow; the sampler desc is based, not frozen
 * (STRUCT_BASE_TODO.md, "Which structs get which"). The same desc
 * describes an immutable sampler (below), so its fields' rules are the
 * immutable sampler's too.
 */
typedef struct crgpu_sampler_desc {
	CR_STRUCT_BASE base;
	CRGPU_FILTER mag_filter;
	CRGPU_FILTER min_filter;
	CRGPU_FILTER mipmap_filter;
	CRGPU_ADDRESS_MODE address_mode_u;
	CRGPU_ADDRESS_MODE address_mode_v;
	CRGPU_ADDRESS_MODE address_mode_w;
	float mip_lod_bias;
	float min_lod;
	float max_lod;
	float max_anisotropy;
	bool compare_enable;
	CRGPU_COMPARE_OP compare_op;
	const char *debug_name;

	/**
	 * [ADDED] The colour read outside the texture, a CRGPU_BORDER_COLOR.
	 * Read only when one of #address_mode_u, #address_mode_v or
	 * #address_mode_w is CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER, and then
	 * required: 0 or any other value is refused
	 * (CR_RESULT_GPU_INVALID_BORDER_COLOR). Not read otherwise, as
	 * #compare_op isn't without #compare_enable. Since 0.8.0 (0.7.0 while
	 * untagged).
	 */
	CRGPU_BORDER_COLOR border_color;
} crgpu_sampler_desc;

/**
 * @brief Creates a sampler.
 *
 * [CHANGED] one refusal added, after the desc's struct checks and before
 * the output's (the desc's own fields first, as every create orders them;
 * card S49's anisotropy refusals, approved and unbuilt, come after this
 * one when built).
 *
 * @retval CR_SUCCESS The sampler was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_SAMPLER_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_sampler` is NULL.
 * @retval CR_RESULT_GPU_INVALID_BORDER_COLOR [ADDED] an address mode is
 *         CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER and `desc->border_color` is
 *         not a CRGPU_BORDER_COLOR. Since 0.8.0.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * Maps to: VkSamplerCreateInfo::borderColor = VK_BORDER_COLOR_FLOAT_<colour>
 * (Vulkan; today fixed to transparent black); D3D12_SAMPLER_DESC::BorderColor
 * as four floats (D3D12; today zeroed); MTLSamplerDescriptor::borderColor
 * (Metal; today not set).
 */
CR_RESULT crgpu_sampler_create(
    crgpu_device device,
    const crgpu_sampler_desc *desc,
    crgpu_sampler *out_sampler);

/**
 * @brief One binding's immutable samplers.
 *
 * [ADDED] An array element of
 * crgpu_descriptor_set_layout_immutable_samplers_desc::entries. Frozen, as
 * crgpu_descriptor_binding_desc is: it holds only a number and a pointer.
 */
/* Frozen: an array element of crgpu_descriptor_set_layout_immutable_samplers_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_immutable_sampler_binding {
	/**
	 * The binding the samplers belong to: one of the layout's
	 * crgpu_descriptor_binding_desc::binding values, whose descriptor_type
	 * is CRGPU_DESCRIPTOR_TYPE_SAMPLER or
	 * CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER.
	 */
	uint32_t binding;

	/**
	 * The binding's samplers, one desc for each of its
	 * crgpu_descriptor_binding_desc::count elements, in array order. Each
	 * is a crgpu_sampler_desc with the rules crgpu_sampler_create() checks,
	 * its own chain included (a later YCbCr conversion chains here, card
	 * S7). Read during the call only: the layout makes and owns its
	 * samplers (Q1 a). Not NULL.
	 */
	const crgpu_sampler_desc *samplers;
} crgpu_immutable_sampler_binding;

/**
 * @brief Gives some of a set layout's sampler bindings samplers fixed for
 * the layout's life.
 *
 * [ADDED] Chained onto crgpu_descriptor_set_layout_desc::base (Q2 a): the
 * binding desc is frozen, so the samplers can't go in it, and a chained
 * struct leaves every existing layout as it is. Left out, no binding has
 * immutable samplers (rule 7: the addition isn't used). Since 0.8.0 (0.7.0
 * while untagged).
 *
 * A binding listed here:
 *  - is never written: crgpu_device_update_descriptor_sets() writes nothing
 *    for a SAMPLER binding listed here, and writes only the image of a
 *    COMBINED_IMAGE_SAMPLER binding listed here, its `sampler` not read (Q3);
 *  - is already filled in every set made from the layout
 *    (crgpu_descriptor_set_create());
 *  - takes no sampler from a pool or heap on D3D12, and still counts
 *    against the pool's sampler count on Vulkan (its descriptors exist
 *    there), so a pool is sized the same either way.
 *
 * Maps to: VkDescriptorSetLayoutBinding::pImmutableSamplers, the layout
 * creating one VkSampler per desc and destroying them with itself
 * (Vulkan); D3D12_STATIC_SAMPLER_DESC per element in the root signature of
 * every pipeline made with the layout, ShaderRegister = binding + element,
 * RegisterSpace = the layout's set index, ShaderVisibility from the
 * binding's stage_flags (ALL for more than one stage), the binding taken
 * out of its set's sampler table (D3D12); one MTLSamplerState per desc,
 * made with the layout, encoded into each set's argument buffer at
 * crgpu_descriptor_set_create() (Metal).
 */
typedef struct crgpu_descriptor_set_layout_immutable_samplers_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_IMMUTABLE_SAMPLERS_DESC;
	 * `next` is NULL (nothing is chained onto this struct yet). Set by the
	 * caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Number of elements in #entries: 1 to the layout's binding_count. */
	uint32_t entry_count;
	/** The bindings with immutable samplers, each named once, in any order.
	 * Read during the call only. */
	const crgpu_immutable_sampler_binding *entries;
} crgpu_descriptor_set_layout_immutable_samplers_desc;

/**
 * @brief Creates a descriptor set layout.
 *
 * [CHANGED] takes crgpu_descriptor_set_layout_immutable_samplers_desc on
 * `desc->base.next`; the note "Immutable samplers are not supported" goes.
 * The layout makes its samplers and destroys them in
 * crgpu_descriptor_set_layout_destroy(), whose existing rule (every set and
 * pipeline made with it destroyed first) is what keeps them valid.
 *
 * @retval CR_SUCCESS The layout was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC, or a chained
 *         struct's or a sampler desc's type is 0.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN [CHANGED] `desc->base.next` holds
 *         a struct other than
 *         crgpu_descriptor_set_layout_immutable_samplers_desc, or that
 *         struct's `next`, or a sampler desc's chain, is not NULL.
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN [ADDED] the immutable samplers
 *         desc appears twice.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_layout` is NULL.
 * @retval CR_RESULT_GPU_TOO_MANY_DESCRIPTOR_BINDINGS as today.
 * @retval CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE as today.
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED as today.
 * @retval CR_RESULT_GPU_DYNAMIC_UNIFORM_BUFFER_ARRAY as today.
 * @retval CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS as today.
 * @retval CR_RESULT_INVALID_PARAMETER [ADDED] the immutable samplers desc's
 *         `entry_count` is 0 or more than `desc->binding_count`, or its
 *         `entries` is NULL.
 * @retval CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING [ADDED] an entry
 *         names a binding the layout doesn't declare, a binding whose type
 *         is neither SAMPLER nor COMBINED_IMAGE_SAMPLER, or a binding an
 *         earlier entry named, or has a NULL `samplers`. Entries are checked
 *         in order.
 * @retval CR_RESULT_GPU_INVALID_BORDER_COLOR [ADDED] a sampler desc's, as
 *         crgpu_sampler_create() refuses it; each sampler desc is checked
 *         with crgpu_sampler_create()'s field rules, entry by entry and
 *         element by element, before anything native is made.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The native API failed to create
 *         the layout or a sampler (Vulkan and Metal only); nothing is kept.
 */
CR_RESULT crgpu_descriptor_set_layout_create(
    crgpu_device device,
    const crgpu_descriptor_set_layout_desc *desc,
    crgpu_descriptor_set_layout *out_layout);

/**
 * @brief Writes resource handles into one or more descriptor sets.
 *
 * [CHANGED] one rule added to the list of writes that make nothing written
 * (the call is void; every write is checked before the first is made, as
 * today): a write of CRGPU_DESCRIPTOR_TYPE_SAMPLER to a binding with
 * immutable samplers. A COMBINED_IMAGE_SAMPLER write to such a binding is
 * made, its image only; its `sampler` is not read and may be NULL (Q3).
 *
 * Maps to: Vulkan skips nothing (its write of a combined binding with
 * immutable samplers ignores pImageInfo's sampler); D3D12 writes the SRV
 * and no sampler slot; Metal encodes the texture and leaves the sampler
 * the set was made with.
 */
void crgpu_device_update_descriptor_sets(
    crgpu_device device,
    const crgpu_write_descriptor_set *writes,
    uint32_t write_count);

/*
 * ---------------------------------------------------------------------------
 * ABI breaks
 * ---------------------------------------------------------------------------
 *
 * 1. crgpu_sampler_desc grows by 4 bytes (border_color appended). Every
 *    caller rebuilds; a caller whose samplers use CLAMP_TO_BORDER must fill
 *    the field or is refused, a behaviour break the commit names (Q5 says
 *    why a required field and not a chained struct).
 * 2. crgpu_descriptor_set_layout_create() accepts a chained struct it
 *    refused before; no existing call changes meaning.
 * Additions: CRGPU_BORDER_COLOR, two struct types, two (or three, Q6)
 * result codes. ./check.sh --update-abi carrottus lists them.
 *
 * ---------------------------------------------------------------------------
 * Tests (carrottus' own suites; each seen failing before the code)
 * ---------------------------------------------------------------------------
 *
 * crgpu_objects_test:
 *  - Border colour, read back: a 2x2 texture sampled by a compute dispatch
 *    at u = -0.5 and 1.5 with CLAMP_TO_BORDER, once per colour, through a
 *    sampler made alone and through an immutable sampler: each reads (0,0,0,0),
 *    (0,0,0,1), (1,1,1,1). Seen failing first: today all three read
 *    transparent black.
 *  - A depth comparison sampler with CLAMP_TO_BORDER and OPAQUE_WHITE
 *    reads 1 outside a depth texture compared LESS_OR_EQUAL with 0.5.
 *  - Immutable samplers, read back: a layout with a SAMPLER binding of
 *    count 2 (point and linear) and a COMBINED_IMAGE_SAMPLER binding of
 *    count 1, out of binding order, both listed; a set made from it, only
 *    the images written (the combined write's sampler NULL); a dispatch
 *    reads a texel midway between two texels through each and gets the
 *    point and the linear value. Two pipelines over the same layout, one
 *    set destroyed and made again: the same values.
 *  - The same layout in set 1 of a pipeline whose set 0 also has a
 *    sampler table, so D3D12's register spaces are exercised when the
 *    port pass runs it.
 *  - Refusals, each in the contract's order: an unknown struct after the
 *    immutable desc; the immutable desc twice; entry_count 0 and past
 *    binding_count; entries NULL; a binding not declared; a UNIFORM_BUFFER
 *    binding; a binding listed twice; samplers NULL; a sampler desc with a
 *    wrong type and one with a chain; a sampler desc asking for the border
 *    with border_color 0 and with 4 (the layout refused, nothing made);
 *    crgpu_sampler_create() the same two. A SAMPLER write to a listed
 *    binding: nothing written, a following valid write in the same call
 *    not made either (read back unchanged).
 *  - Under run_validated.sh, both modes: the layer silent through all of
 *    it (Vulkan's VUID for a write to an immutable SAMPLER binding would
 *    show a missed refusal).
 * crgpu_device_test: nothing (no adapter fact is added; Q6 b would add one).
 * cr_misuse_tests: regenerated from abi.txt (the changed desc's size; no
 *   new handle type, no new factory).
 * cr_noalloc_tests: nothing new on a per-draw path; a set bound with
 *   immutable samplers is in its frame already if a pipeline uses one, so
 *   its frame's layout takes one immutable binding, showing the bind path
 *   allocates nothing.
 *
 * ---------------------------------------------------------------------------
 * What each backend does
 * ---------------------------------------------------------------------------
 *
 * Shared (crgpushared.c): the chain walk, the entry checks and the sampler
 *   desc's field checks (one function used by crgpu_sampler_create() and
 *   the layout, so the two never disagree); the layout keeps, per binding,
 *   whether it is immutable, which the write check reads.
 * Vulkan: one VkSampler per desc (the same translation as
 *   crgpu_sampler_create(), borderColor from the field), the array put in
 *   pImmutableSamplers; destroyed after vkDestroyDescriptorSetLayout. A
 *   SAMPLER write to such a binding is refused before vkUpdateDescriptorSets.
 * D3D12: the layout keeps the translated D3D12_STATIC_SAMPLER_DESC array;
 *   the root signature builder (crgpud3d12shader.cpp) leaves those bindings
 *   out of the set's sampler table (a COMBINED binding keeps its SRV range)
 *   and appends their static samplers, RegisterSpace the set index. The
 *   pool and set code take no sampler-heap slots for them. Version 1 root
 *   signatures, as today: the three colours are D3D12_STATIC_BORDER_COLOR's
 *   first three. The 2032 limit (to confirm) is far past 16 bindings x
 *   CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS of any count a caller makes today;
 *   reaching it is the API failure the root signature's serialization
 *   reports.
 * Metal: one MTLSamplerState per desc (supportArgumentBuffers YES,
 *   borderColor from the field), kept by the layout; at
 *   crgpu_descriptor_set_create() each is encoded into the new set's
 *   argument buffer at the binding's sampler index (the combined sampler
 *   index for a COMBINED binding, CRGPU_METAL_COMBINED_SAMPLER_INDEX_BASE
 *   past it), so binding the set binds them; useResource is not needed for
 *   a sampler state.
 *
 * ---------------------------------------------------------------------------
 * Questions
 * ---------------------------------------------------------------------------
 *
 * Q1. WHAT THE LAYOUT TAKES: SAMPLER DESCS OR SAMPLER HANDLES.
 *   (a) Descs: the layout makes and owns its samplers. S7's own words ("the
 *       immutable sampler's desc has a struct base, so a YCbCr conversion
 *       can chain onto it"); D3D12's static sampler is a desc and has no
 *       object; no lifetime rule between a sampler and a layout. Cost: a
 *       sampler made twice is two samplers (Vulkan's
 *       maxSamplerAllocationCount, at least 4000, counts both).
 *   (b) crgpu_sampler handles, as Vulkan does: shared samplers, but every
 *       caller must keep each sampler alive past every layout, set and
 *       pipeline made with it, and D3D12 would read a heap sampler's desc
 *       back to make a static one.
 *   Recommendation: a.
 *
 * Q2. WHERE THE SAMPLERS HANG, crgpu_descriptor_binding_desc BEING FROZEN.
 *   (a) A struct chained onto the layout desc, listing bindings by number
 *       (above): existing layouts unchanged, one place for every binding.
 *   (b) New descriptor types (IMMUTABLE_SAMPLER and
 *       IMMUTABLE_COMBINED_IMAGE_SAMPLER) plus a parallel array for the
 *       descs: two types for one idea, and every switch over the type
 *       grows.
 *   (c) A new binding desc type replacing the frozen one in a new layout
 *       desc: the right home after 1.0 if binding descs need more, a
 *       whole second layout path now.
 *   Recommendation: a.
 *
 * Q3. A WRITE TO A BINDING WITH IMMUTABLE SAMPLERS.
 *   (a) A SAMPLER write refused (nothing written, as the call's other
 *       refusals); a COMBINED write made with its image only, its sampler
 *       not read. Vulkan's own rule, the same on every backend.
 *   (b) Refuse a COMBINED write whose sampler isn't NULL as well: stricter,
 *       catches a caller who thinks its sampler is used, but differs from
 *       Vulkan and refuses writes that are harmless.
 *   Recommendation: a.
 *
 * Q4. WHICH BINDING TYPES MAY BE IMMUTABLE.
 *   (a) SAMPLER and COMBINED_IMAGE_SAMPLER, both (Vulkan's two; D3D12 and
 *       Metal split a combined binding already).
 *   (b) SAMPLER only: simpler on D3D12, but a caller with combined
 *       samplers in its shaders couldn't use the feature.
 *   Recommendation: a.
 *
 * Q5. THE BORDER COLOUR'S PLACE: A FIELD OR A CHAINED STRUCT.
 *   (a) A field appended to crgpu_sampler_desc (above), required only when
 *       an address mode asks for the border. The address mode is already
 *       there with its colour hidden, so absence can't mean "not used":
 *       either the caller chooses or it is refused. Breaks the layout
 *       (before 1.0, allowed) and refuses today's CLAMP_TO_BORDER callers
 *       until they fill it.
 *   (b) A chained crgpu_sampler_border_desc, required when an address mode
 *       is CLAMP_TO_BORDER: no layout change, the same refusal of today's
 *       callers, but a chained struct whose absence is an error, which is
 *       not what chaining means (rule 7).
 *   (c) Keep transparent black and document it: the hidden default stays.
 *   Recommendation: a.
 *
 * Q6. WHICH COLOURS.
 *   (a) The three every backend has (above), for samplers made alone and
 *       immutable ones alike.
 *   (b) (a) plus any float colour behind a feature bit
 *       (CRGPU_FEATURE_CUSTOM_BORDER_COLOR: Vulkan's
 *       VK_EXT_custom_border_color, D3D12's float[4], never Metal),
 *       refused for an immutable sampler on D3D12: a second, non-portable
 *       path and a third result code (the feature missing), for no caller
 *       that needs it yet.
 *   Recommendation: a; (b) is an addition after 1.0 (a chained struct on
 *   the sampler desc, its absence meaning the enum colour), so nothing is
 *   closed.
 *
 * Q7. INTEGER FORMATS AT THE BORDER.
 *   (a) Undefined, stated in CRGPU_BORDER_COLOR's text: Vulkan needs the
 *       INT_ form for integer formats, D3D12's static samplers have it
 *       only in root signature 1.2 and Metal's rule is to confirm; no
 *       caller samples an integer texture at its border.
 *   (b) _INT values appended now (TRANSPARENT_BLACK_INT and kin), refused
 *       on D3D12 static samplers without root signature 1.2: complete, but
 *       an Agility SDK requirement and a Metal unknown for no use.
 *   Recommendation: a; values appended later if a caller needs them.
 *
 * ---------------------------------------------------------------------------
 * Video:
 * ---------------------------------------------------------------------------
 *
 * Video: keeps it open. A YCbCr conversion, if ever built
 * (CRGPU_EXT_SAMPLER_YCBCR_CONVERSION, Vulkan only, card S7), chains onto
 * the sampler desc an immutable sampler entry points to, which is where
 * Vulkan requires it; per-plane views and conversion in the shader (card
 * S11) need nothing here. The border colour changes no format or plane
 * rule.
 */
