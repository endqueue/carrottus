/*
 * crgpu_queue_sharing_draft.h - Carrottus GPU's buffers and images used on
 * more than one kind of queue: which kinds will use a resource is declared
 * when it is created, and the backends make it usable there (card S94).
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S94), every
 * question as recommended. Not built.
 *
 * Found 2026-12-01 by a caller porting work: a buffer written by compute
 * dispatches on a COMPUTE queue and read as vertices on a DIRECT queue, the
 * two ordered by semaphores. It draws right on RADV and every validation
 * mode is silent, but Vulkan leaves the buffer's contents undefined on the
 * second queue (see "Why"), so no test can be seen failing first: the gap
 * is the contract's, not a bug a test shows. This draft is that contract.
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2). Struct
 * types and result codes below are named, not numbered: they are numbered
 * when built (results are held to 393 today, 380 to 386 by drafts; struct
 * types to 1041, 1036 and 1037 also claimed by crgpu_format_uses_draft.h).
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (CRGPU_QUEUE_KINDS and CRGPU_QUEUE_POOL,
 * 670 to 710; CRGPU_ADAPTER_PROPERTIES::queue_pools, 917; crgpu_device_desc
 * and its family rule, 1300 to 1325; the submits, 1500 to 1655;
 * crgpu_buffer_desc, 2212; crgpu_image_desc, 2655, and its chained
 * crgpu_image_multisample_desc, 2738 to 2770; crgpu_buffer_barrier and
 * crgpu_image_barrier, 3711 to 3775; crgpu_command_list_pipeline_barrier(),
 * 3777 to 3825; crgpu_swap_chain_desc::queue, 4044 to 4054), include/crcore.h
 * (codes 202, 210, 213, 222), the Vulkan backend (crgpuvulkanbuffer.c:160 and
 * crgpuvulkanimage.c:143, `sharingMode = VK_SHARING_MODE_EXCLUSIVE`;
 * crgpuvulkanraytracing.c:165 and 220, the same for acceleration structures;
 * crgpuvulkancommand.c:943, 944, 980, 981 and crgpuvulkanrenderpass.c:166,
 * 167, every barrier's queue family indices VK_QUEUE_FAMILY_IGNORED;
 * crgpuvulkanswapchain.c:380, "Handle graphics vs presentation queue
 * sharing here", nothing done; crgpuvulkan.h:51 to 58, the three families),
 * the D3D12 backend (crgpud3d12command.cpp:629 to 700, the states), and the
 * approved crgpu_room_before_1_0_draft.h ((a) queue pools by pointer, (f) a
 * queue waiting on a fence) and crgpu_concurrent_compute_draft.h (Metal's
 * barriers; every resource stays tracked), with neither of which this one
 * overlaps.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * crgpu.h has queues of three kinds (DIRECT, COMPUTE, COPY), semaphores to
 * order them, and nothing at all about a resource used on more than one of
 * them. Each API answers differently:
 *
 *  - Vulkan. Every buffer and image is created VK_SHARING_MODE_EXCLUSIVE
 *    (the backend's choice, unstated). An exclusive resource belongs to one
 *    queue family at a time. Using it on a queue of another family needs a
 *    queue family ownership transfer: a release barrier recorded on the old
 *    family's queue and a matching acquire barrier on the new one (the
 *    specification's "Queue Family Ownership Transfer"), or, without one,
 *    the contents are undefined after the first use on the new family
 *    (buffers: undefined; images: undefined unless the old contents are
 *    discarded, a layout from UNDEFINED). Carrottus records every barrier
 *    with VK_QUEUE_FAMILY_IGNORED, so no transfer ever happens. The device's
 *    families follow crgpu_device_desc's rule: on RADV the COMPUTE queues
 *    and the COPY queues each come from a family of their own, so a buffer
 *    written on COMPUTE and read on DIRECT is in exactly the undefined case.
 *    The alternative is VK_SHARING_MODE_CONCURRENT with the list of families
 *    (`queueFamilyIndexCount`, `pQueueFamilyIndices`, at least two distinct
 *    families): no transfer is needed, at a cost the driver chooses. For
 *    buffers no desktop driver is known to lose anything; for images a
 *    driver may turn compression off (AMD's DCC: RADV keys it on the
 *    families an image is shared across, to confirm at build).
 *  - D3D12. A resource belongs to no queue. A buffer, and a texture created
 *    with D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS, decays to COMMON at
 *    the end of every ExecuteCommandLists and is promoted from COMMON on its
 *    next use, on any queue: what crgpu.h's buffer rule already says. Any
 *    resource accessed on a copy queue decays too. A texture without the
 *    flag stays in the state it was left in; moving it between queue types
 *    is through COMMON (to confirm at build: the documentation's "Implicit
 *    state transitions" and the debug layer's cross-queue messages are the
 *    sources). Simultaneous access is refused for depth-stencil and
 *    multisampled textures, and may turn compression off for the others
 *    (Microsoft documents it as "may limit" compression). Compute lists take
 *    only the states compute can use (no RENDER_TARGET, DEPTH_*,
 *    PIXEL_SHADER_RESOURCE), copy lists COMMON, COPY_SOURCE and COPY_DEST.
 *  - Metal. A resource belongs to no queue either. Work on two
 *    MTLCommandQueues is ordered by MTLEvent or MTLSharedEvent
 *    (encodeSignalEvent:value:, encodeWaitForEvent:value:), which
 *    Carrottus' semaphores already map to (the room draft's (f)). Whether
 *    Metal's hazard tracking orders a tracked resource across two queues
 *    with no event is not promised (to confirm at build); this draft's
 *    rule never relies on it.
 *
 * So the same caller code is right on D3D12 and Metal and undefined on
 * Vulkan wherever the device's kinds come from different families, which
 * Carrottus GPU reports (CRGPU_QUEUE_POOL) but never says matters. That is
 * a hidden policy (EXCLUSIVE, chosen for the caller) and a gap in the
 * contract (no way to say otherwise).
 *
 * ---------------------------------------------------------------------------
 * What changes, in one paragraph
 * ---------------------------------------------------------------------------
 *
 * [ADDED] crgpu_resource_queue_kinds_desc, chained onto crgpu_buffer_desc and
 * crgpu_image_desc, names the queue kinds (CRGPU_QUEUE_KINDS, two or more)
 * that will use the resource. Without it a resource is used on queues of one
 * kind only, the kind of the first queue that uses it, as every resource is
 * today: rule 7 of STRUCT_BASE_TODO.md, the addition not used, stated in
 * crgpu.h rather than left implied. With it, Vulkan creates the resource
 * VK_SHARING_MODE_CONCURRENT over the distinct families those kinds come
 * from (EXCLUSIVE when they are one family: nothing to share, no cost);
 * D3D12 creates an image with D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS
 * (buffers need nothing); Metal does nothing. A crgpu.h rule says how work
 * moves a resource from one queue to another (a semaphore, then the barriers
 * as crgpu.h already has them), and what the swap chain's images may do
 * (nothing: they stay on crgpu_swap_chain_desc::queue). One result code is
 * added. Ownership transfer barriers (Q1's b) are left out, addable later as
 * chained structs on the two barrier structs without a break.
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 *  - Vulkan 1.4: VkBufferCreateInfo and VkImageCreateInfo's `sharingMode`,
 *    `queueFamilyIndexCount`, `pQueueFamilyIndices` (VUIDs -sharingMode-00914
 *    and -01419: at least two indices, each unique and below the device's
 *    family count); VkBufferMemoryBarrier2 and VkImageMemoryBarrier2's
 *    `srcQueueFamilyIndex`, `dstQueueFamilyIndex`; "Queue Family Ownership
 *    Transfer" (release and acquire, equal layouts on both halves, the
 *    acquire's source access mask ignored); VkSwapchainCreateInfoKHR's
 *    `imageSharingMode`.
 *  - D3D12: D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS (not with
 *    ALLOW_DEPTH_STENCIL, not with a sample count above 1, not on buffers,
 *    which behave so always); "Using Resource Barriers to Synchronize
 *    Resource States", its "Implicit State Transitions" (promotion, decay,
 *    the copy queue's decay); the states a compute or copy command list
 *    may transition (to confirm at build against the debug layer).
 *  - Metal: MTLCommandQueue, MTLEvent and MTLSharedEvent;
 *    MTLHazardTrackingMode (tracking across queues: to confirm at build).
 *  - WebGPU has one queue (nothing to compare). wgpu likewise. NVRHI keeps
 *    every Vulkan resource EXCLUSIVE and documents async compute as needing
 *    the caller's care (to confirm at build); bgfx and sokol_gfx have one
 *    queue. Hazel is not compared (Carrottus is not measured against an
 *    engine).
 *
 * ---------------------------------------------------------------------------
 * What the caller decides, and what Carrottus GPU only reports
 * ---------------------------------------------------------------------------
 *
 * The caller decides which kinds of queue use a resource, at creation, and
 * pays what sharing costs on the adapter, knowing from
 * CRGPU_ADAPTER_PROPERTIES::queue_pools whether the kinds are one pool
 * (one Vulkan family: free) or several. Carrottus GPU decides nothing: it
 * never makes a resource CONCURRENT the caller didn't ask for, and never
 * records an ownership transfer on the caller's behalf. The order of the
 * queues' work is the caller's semaphores', as now.
 *
 * ---------------------------------------------------------------------------
 * The declarations
 * ---------------------------------------------------------------------------
 */

/* [ADDED] A result code, in crcore.h's GPU block after the last one built
 * (numbered when built). Why: a kinds mask that is empty, of one kind, or
 * holds a bit no kind has is the caller's mistake of its own kind; no
 * existing code says it (CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE is kept for
 * a kind the device has no queue of, which it already says). */
/** A crgpu_resource_queue_kinds_desc's `kinds` has fewer than two
 * CRGPU_QUEUE_KIND_* bits, or a bit that is no kind. */
/* CR_RESULT_GPU_INVALID_QUEUE_KINDS = <numbered when built>, */

/* [ADDED] A struct type, in crcore.h's GPU block (numbered when built):
 * CR_STRUCT_TYPE_GPU_RESOURCE_QUEUE_KINDS_DESC. */

/**
 * @brief Chained onto crgpu_buffer_desc or crgpu_image_desc: the kinds of
 * queue that will use the resource, when more than one will (card S94).
 * Since 0.8.0.
 *
 * Without it, a buffer or image is used on queues of one kind only: every
 * command that reads or writes it is in command lists submitted to queues of
 * the kind of the first queue that uses it. Using it on a queue of another
 * kind is undefined: on Vulkan its contents there are undefined when the two
 * kinds come from different queue families (CRGPU_ADAPTER_PROPERTIES::
 * queue_pools: different pools), and nothing reports it.
 *
 * With it, the resource may be used on queues of any kind in #kinds, one
 * queue at a time, under these rules on every backend:
 *
 * - **Order.** Work on a queue that uses the resource after another queue
 *   used it waits for that work, by a semaphore the earlier submission
 *   signals and the later one waits on (crgpu_submit_desc), at a stage
 *   mask that covers the later use. Two queues never use it at once, read
 *   or write, unless both only read it.
 * - **Buffers.** The later submission's first barrier for the buffer is
 *   from CRGPU_RESOURCE_STATE_COMMON, as for every submission
 *   (crgpu_buffer_barrier): nothing more is needed.
 * - **Images.** An image keeps the layout the earlier queue left it in. The
 *   later queue's first barrier for it is from that layout, and is recorded
 *   on the later queue, in a layout the later queue's kind can use (a COPY
 *   queue: TRANSFER_SRC and TRANSFER_DST only; a COMPUTE queue: no
 *   attachment layout). To discard its contents instead, the barrier is
 *   from CRGPU_IMAGE_LAYOUT_UNDEFINED.
 * - **Not for images that are attachments of depth or stencil, or
 *   multisampled** (Q3): crgpu_image_create() refuses #kinds on an image
 *   whose usage has CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT or that has a
 *   crgpu_image_multisample_desc with a count above 1.
 *
 * A kind in #kinds that the device has no queue of is refused, so the
 * struct says only what the device can do.
 *
 * Taken by crgpu_buffer_create(), crgpu_buffer_create_placed(),
 * crgpu_image_create(), crgpu_image_create_placed() and the heap's
 * placement-requirement queries alike (sharing may change a resource's
 * memory requirements on Vulkan). crgpu_buffer_get_desc() and
 * crgpu_image_get_desc() return the desc without its chain, as for
 * crgpu_image_multisample_desc (Q4).
 *
 * The swap chain's images never take it: they are used on
 * crgpu_swap_chain_desc::queue only, rendered to and presented there (see
 * crgpu_swap_chain_desc::queue, which gains that sentence).
 *
 * Maps to: Vulkan's VkBufferCreateInfo / VkImageCreateInfo `sharingMode`
 * VK_SHARING_MODE_CONCURRENT with `pQueueFamilyIndices` the distinct
 * families #kinds' queues come from (crgpu_device_desc's rule), or
 * VK_SHARING_MODE_EXCLUSIVE when they are one family, so an adapter whose
 * kinds share a family pays nothing; D3D12's
 * D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS on an image (a buffer
 * already decays and is promoted on every queue: nothing set); Metal:
 * nothing (a resource belongs to no queue; the semaphore is the order).
 */
typedef struct crgpu_resource_queue_kinds_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_RESOURCE_QUEUE_KINDS_DESC; `next` is the
	 * rest of the chain it is in. Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The kinds of queue that will use the resource: two or more
	 * CRGPU_QUEUE_KIND_* bits, each a kind the device has at least one
	 * queue of. A kind added later (a decode or encode queue) is a new bit
	 * here, nothing else. */
	CRGPU_QUEUE_KINDS kinds;
} crgpu_resource_queue_kinds_desc;

/* [CHANGED] crgpu_buffer_desc::base's comment: `next` is NULL or a
 * crgpu_resource_queue_kinds_desc (since 0.8.0). Layout unchanged.
 *
 * [CHANGED] crgpu_image_desc::base's comment: `next` is NULL, a
 * crgpu_image_multisample_desc (since 0.7.0), a
 * crgpu_resource_queue_kinds_desc (since 0.8.0), or both, in either order.
 * Layout unchanged.
 *
 * [CHANGED] crgpu_buffer_create(), crgpu_buffer_create_placed(),
 * crgpu_image_create(), crgpu_image_create_placed() and the two placement
 * queries gain these @retval lines, after the chain's own checks
 * (CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, _DUPLICATE_IN_CHAIN) and before the
 * size, usage and format checks they have, in this order:
 *
 * @retval CR_RESULT_GPU_INVALID_QUEUE_KINDS A chained
 *         crgpu_resource_queue_kinds_desc's `kinds` has fewer than two
 *         CRGPU_QUEUE_KIND_* bits, or a bit that is no kind.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE A kind in its `kinds` is
 *         one the device has no queue of (crgpu_device_desc's counts).
 * @retval CR_RESULT_GPU_INVALID_IMAGE_USAGE (images only) It is chained on
 *         an image whose usage has CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT,
 *         or with a crgpu_image_multisample_desc whose count is above 1 (Q3).
 *
 * Why the order: the struct's own field first, then what it means against
 * the device, then against the rest of the desc; each check reads only what
 * the one before it has passed.
 *
 * [CHANGED] crgpu_buffer_barrier's comment, after "Nothing more is needed to
 * overwrite a buffer the last submission read or wrote.": "That holds
 * across queues too, for a buffer created with a
 * crgpu_resource_queue_kinds_desc naming both queues' kinds, once the later
 * submission waits on a semaphore the earlier one signals. A buffer created
 * without one is used on queues of one kind only." Layout unchanged.
 *
 * [CHANGED] crgpu_command_list_image_barrier()'s, _subresource()'s and
 * crgpu_image_barrier's comments: "An image created with a
 * crgpu_resource_queue_kinds_desc keeps its layout from one queue to the
 * next; the first barrier on the next queue is recorded there, from that
 * layout (crgpu_resource_queue_kinds_desc)." Layout unchanged.
 *
 * [CHANGED] crgpu_swap_chain_desc::queue's comment gains: "The swap chain's
 * images are used on this queue only: rendered to, copied and presented
 * here. Vulkan creates them VK_SHARING_MODE_EXCLUSIVE on this queue's
 * family, which crgpu_adapter_supports_surface() has said can present."
 * (The backend's comment at crgpuvulkanswapchain.c:380 goes: the decision
 * is made, and is this one.)
 *
 * [CHANGED] crgpu_command_queue_get()'s and CRGPU_QUEUE_POOL's comments
 * point at crgpu_resource_queue_kinds_desc: "A resource is used on queues of
 * one kind unless it was created with a crgpu_resource_queue_kinds_desc;
 * kinds in one pool share a Vulkan family, and sharing among them costs
 * nothing."
 *
 * ---------------------------------------------------------------------------
 * ABI breaks
 * ---------------------------------------------------------------------------
 *
 * None: additions only (a struct, a struct type, a result code) and
 * comments. Behaviour: none for a resource created without the struct
 * (Vulkan keeps EXCLUSIVE, D3D12 no flag, as now); a caller using a
 * resource on two kinds today was undefined on Vulkan and stays so until it
 * chains the struct, which the new text now says.
 *
 * ---------------------------------------------------------------------------
 * What each backend does
 * ---------------------------------------------------------------------------
 *
 *  - Shared (crgpushared.c): the chain walk accepts the type on the four
 *    creates and the two queries; the three checks, in order, on every
 *    backend, before any API call.
 *  - Vulkan: the kinds mapped to the device's families (crgpuvulkan.h's
 *    `_family_direct`, `_family_compute`, `_family_copy`), duplicates
 *    removed; two or more distinct families: CONCURRENT with that list, one:
 *    EXCLUSIVE. Buffers (crgpuvulkanbuffer.c:160), images
 *    (crgpuvulkanimage.c:143), and the memory requirements read after with
 *    the same info. Barriers keep VK_QUEUE_FAMILY_IGNORED, which is right
 *    for a CONCURRENT resource and for an exclusive one used on one family.
 *    The swap chain stays EXCLUSIVE (the comment at :380 replaced).
 *  - D3D12: an image with the struct gets
 *    D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS; its tracked state
 *    follows D3D12's decay and promotion at each ExecuteCommandLists (the
 *    backend's image-state tracking: the record of crgpu_command_list_
 *    pipeline_barrier()'s D3D12 gap is the place to fix both, to confirm at
 *    build). A compute or copy list's barrier into a state its kind can't
 *    take is refused by D3D12's debug layer; Carrottus states the rule in
 *    the struct's comment (above) and does not check it (Q2).
 *  - Metal: accepts and checks the struct; nothing else.
 *
 * ---------------------------------------------------------------------------
 * Tests (carrottus' own suites, each seen failing first)
 * ---------------------------------------------------------------------------
 *
 *  - crgpu_objects_test, refusals in the contract's order, on each create
 *    and query: `kinds` 0, one kind, a bit past COPY; a kind the device has
 *    no queue of (a device made with no COPY queue); on an image, a
 *    depth-stencil attachment and a 4x multisampled one; the struct twice
 *    in a chain; beside crgpu_image_multisample_desc in either order
 *    (accepted at a count of 1). Seen failing first: the struct refused as
 *    unknown in the chain.
 *  - crgpu_objects_test, the use it exists for, on a device with a DIRECT
 *    and a COMPUTE queue (and a COPY queue): (1) a storage buffer written by
 *    a dispatch on COMPUTE, a semaphore, then read as vertices by a draw on
 *    DIRECT, the target read back; (2) an image filled on COPY (TRANSFER_DST),
 *    a semaphore, then moved to SHADER_READ_ONLY on DIRECT and sampled, read
 *    back; (3) a buffer written on DIRECT and read back by a copy on COPY.
 *    On RADV these families differ, so the Vulkan create infos are
 *    CONCURRENT (asserted through the backend's native handle query where
 *    one exists, else by `vkGetBufferMemoryRequirements` parity, to confirm
 *    at build). Nothing here can be seen failing on RADV without the struct
 *    (the found case drew right): the readbacks are the test of the path,
 *    and "seen failing" is the refusal half. Run under run_validated.sh
 *    in both modes: the synchronization layer checks the semaphore order.
 *  - crgpu_device_test: nothing new is reported (the pools are).
 *  - cr_misuse_tests: regenerated from abi.txt (no new call, no new
 *    handle; the struct appears in the generated chain checks if the
 *    generator covers chained descs).
 *  - cr_noalloc_tests: nothing (no per-draw call).
 *
 * ---------------------------------------------------------------------------
 * Left out, and why
 * ---------------------------------------------------------------------------
 *
 *  - Ownership transfer barriers (Q1's b): kept addable, a chained struct
 *    on crgpu_buffer_barrier and crgpu_image_barrier (both based, `next`
 *    NULL today, not frozen) naming the source and destination kinds, and a
 *    _subresource form; for when a measurement shows CONCURRENT costing on
 *    an image a caller shares (AMD's DCC), and for depth and multisampled
 *    images (Q3).
 *  - Acceleration structures (CRGPU_EXT_RAY_QUERY): their buffers are
 *    created by the backend, EXCLUSIVE (crgpuvulkanraytracing.c:165, 220);
 *    a structure built on COMPUTE and traced on DIRECT is the same gap. The
 *    same struct chained on the structure's create desc is the shape, in a
 *    revision of the ray tracing contract, not here.
 *  - Video queues: no kind exists yet (the "Video:" line).
 *  - Simultaneous use by two queues at once (D3D12 allows reads and one
 *    writer on a simultaneous-access texture; Vulkan CONCURRENT allows
 *    reads): only concurrent reads are allowed here, the narrowest rule all
 *    three keep.
 *
 * ---------------------------------------------------------------------------
 * Questions
 * ---------------------------------------------------------------------------
 *
 * Q1. THE SHAPE.
 *     (a) RECOMMENDED. Declared at creation (this draft): a chained struct
 *         naming the kinds; Vulkan CONCURRENT only where the kinds are
 *         different families; no barrier changes. One struct, no record-time
 *         bookkeeping, the same caller code right on all three, and the
 *         cost visible to the caller through the pools. Its cost (images
 *         maybe uncompressed on AMD and D3D12) is the caller's, chosen per
 *         resource.
 *     (b) Ownership transfers: release and acquire barriers on the two
 *         queues (a chained struct on the barrier structs, a new call for
 *         the layout barriers, which take no struct). Full speed on Vulkan,
 *         but two barriers in two lists that must match exactly (layouts,
 *         ranges) or the result is undefined, no-ops on D3D12 and Metal
 *         (so code that forgets one works there and breaks on Vulkan only),
 *         and the layout path needs a new call.
 *     (c) Both now. More to build and test than any caller has asked for.
 *     (d) Every resource CONCURRENT over every family the device has:
 *         hidden policy, a cost on every image of every caller. Rejected.
 *
 * Q2. A BARRIER INTO A STATE THE QUEUE'S KIND CAN'T USE (a COPY list moving
 *     an image to SHADER_READ_ONLY; a COMPUTE list to COLOR_ATTACHMENT).
 *     (a) RECOMMENDED. Stated in the struct's comment as the rule, not
 *         checked: the barrier calls are void and record nothing on a bad
 *         chain only; checking needs the list's type against every state,
 *         a table the D3D12 debug layer and the Vulkan layer already hold
 *         (both report it). Revisited when S2's message callback exists.
 *     (b) Checked now in the shared code, the entry skipped (a void call
 *         can't refuse). A silent skip is worse than the layers' message.
 *
 * Q3. DEPTH-STENCIL AND MULTISAMPLED IMAGES.
 *     (a) RECOMMENDED. Refused with the struct, on every backend: D3D12
 *         forbids simultaneous access on them, and without it moving them
 *         across queue types needs barriers through COMMON that the
 *         layout model doesn't have. Async compute reading depth waits on
 *         Q1's (b) or a copy.
 *     (b) Allowed, D3D12's backend moving them to COMMON at the end of
 *         each submission that used them and back at the next (hidden
 *         barriers the caller didn't record: rejected by "no hidden
 *         policy" unless stated as part of the contract).
 *
 * Q4. THE GETTERS (crgpu_buffer_get_desc(), crgpu_image_get_desc()).
 *     (a) RECOMMENDED. Return the desc without its chain, as for
 *         crgpu_image_multisample_desc today; the caller who chained it
 *         knows it.
 *     (b) A query of the kinds (crgpu_buffer_get_queue_kinds()): a call for
 *         a fact the caller supplied. Not now.
 *
 * ---------------------------------------------------------------------------
 * Video
 * ---------------------------------------------------------------------------
 *
 * Video: keeps it open. A decode or encode queue is a queue family of its
 * own on Vulkan and a queue type of its own on D3D12 (the room draft's (a)
 * makes the pools grow for it); a decoded image is written on that queue
 * and sampled on DIRECT, exactly this draft's case. It is a new
 * CRGPU_QUEUE_KIND_* bit in the same `kinds` mask, with no change to the
 * struct. Vulkan's video images commonly need CONCURRENT or an ownership
 * transfer between the decode and graphics families; (a) covers the first,
 * and Q1's (b), added later as chained structs, the second.
 */
