/*
 * crgpu_uniform_range_draft.h - the largest range of one uniform buffer (and
 * of one storage buffer) reported by the adapter and checked when a
 * descriptor is written, and Carrottus GPU's input arrays taken `const`
 * (card S96).
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S96), every
 * question as recommended. Not built.
 * Not compilable: it names types crgpu.h and crcore.h declare. Every
 * declaration below is marked [ADDED], [CHANGED] or [REMOVED]; nothing
 * unmarked changes. Once approved it is the contract; where building finds
 * it wrong or incomplete, a card says so and this file is not edited to
 * match.
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * break below is listed against the ABI snapshot (./check.sh --update-abi
 * carrottus).
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (CRGPU_ADAPTER_PROPERTIES, 783 to 1014:
 * uniform_buffer_offset_alignment 877, storage_buffer_offset_alignment 886,
 * max_dynamic_uniform_buffers 1000, depth_resolve_modes 1013;
 * crgpu_descriptor_buffer_info, 4834; crgpu_write_descriptor_set and
 * crgpu_device_update_descriptor_sets(), 4870 to 4954;
 * crgpu_command_queue_submit_lists() 1542, _submit_lists_synced() 1572,
 * crgpu_submit_desc 1581, crgpu_fence_wait() 1953,
 * crgpu_command_list_set_vertex_buffers() 6351), include/crcore.h (results
 * 387 to 393), src/gpu/crgpushared.c (crgpu___internal_check_dynamic_writes(),
 * 814), the three backends' descriptor files
 * (crgpuvulkandescriptors.c 490: VK_WHOLE_SIZE for a range of 0;
 * crgpud3d12descriptors.cpp 671 to 683: a CBV's size the range, or the rest
 * of the buffer, rounded up to 256) and abi.txt (lines 1036, 1041, 1042,
 * 1066, 2007).
 *
 * Found by a caller's porting work, 2026-11-30 and 12-01: a constant array
 * of vertex buffer views warned when passed to
 * crgpu_command_list_set_vertex_buffers(); and card A3's dynamic uniform
 * buffers, built 2026-11-30, left their range unchecked against what the
 * API reads of one uniform buffer, since no property reports it (crgpu.h,
 * the update call's contract: "which no property reports yet: unchecked,
 * as for UNIFORM_BUFFER").
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * 1. A uniform buffer's range. A shader reads at most so many bytes of one
 *    uniform (constant) buffer binding: 64 KiB on D3D12 (HLSL's cbuffer of
 *    4096 16-byte constants), whatever Vulkan's driver reports
 *    (maxUniformBufferRange: 65536 on many drivers, 4 GiB - 1 on RADV), and
 *    Metal's own limit. A write past it is outside the API's rules on every
 *    backend:
 *      - Vulkan: VUID-VkWriteDescriptorSet-descriptorType-00332 (a
 *        UNIFORM_BUFFER or _DYNAMIC range at most maxUniformBufferRange;
 *        with VK_WHOLE_SIZE, the buffer's size less the offset);
 *      - D3D12: D3D12_CONSTANT_BUFFER_VIEW_DESC::SizeInBytes at most
 *        D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT x 16 = 65536, and a
 *        multiple of 256;
 *      - Metal: see "The three APIs".
 *    Carrottus GPU reports none of it, so a caller can't keep within it
 *    portably, and the update call checks nothing: on D3D12 the backend
 *    makes a CBV of whatever size it is given (a range of 0, "the whole
 *    buffer", over a 1 MiB buffer is a 1 MiB CBV, invalid), and rounds the
 *    size up to 256 bytes, so a range ending within 256 bytes of the
 *    buffer's end becomes a view past it. Carrottus is a translation layer
 *    that reports what the platform limits are and refuses what is outside
 *    them (no hidden policy): here it does neither.
 *
 * 2. A storage buffer's range: the same gap, one binding kind over
 *    (Vulkan's maxStorageBufferRange, D3D12's raw view's element count,
 *    Metal's buffer length). Q1 asks whether it belongs here; recommended
 *    yes, since the shape and the check are the same and both fields are
 *    appended to the same struct once.
 *
 * 3. `const` input arrays. Four calls and one struct take an array the
 *    call only reads through a pointer that isn't `const`, so a caller
 *    holding its views or lists in a `const` array gets a warning (C) or an
 *    error (C++) and casts it away. Every other input array in crgpu.h is
 *    `const` (crgpu_command_list_set_viewports' and _set_scissor_rects',
 *    crgpu_fence_wait's `values`, the update call's `writes`). Found:
 *      - crgpu_command_list_set_vertex_buffers(), `buffer_views`;
 *      - crgpu_command_queue_submit_lists(), `cmd_lists`;
 *      - crgpu_command_queue_submit_lists_synced(), `cmd_lists`;
 *      - crgpu_fence_wait(), `fences` (beside its `const uint64_t *values`);
 *      - crgpu_submit_desc's `cmd_lists`, `wait_semaphores`,
 *        `wait_stage_masks` and `signal_semaphores`.
 *    How found: every function parameter and struct field in abi.txt that
 *    is a pointer without `const` and isn't an output (`out_` parameters,
 *    the platform's window and display handles, user data). The two
 *    pipelines' `descriptor_set_layouts` are arrays of handles inside the
 *    struct, not pointers: unchanged.
 *
 * ---------------------------------------------------------------------------
 * The three APIs (and industry practice)
 * ---------------------------------------------------------------------------
 *
 * Vulkan. VkPhysicalDeviceLimits::maxUniformBufferRange (uint32_t; the
 *   specification's required minimum 16384, 65536 in the Roadmap 2022
 *   profile) and ::maxStorageBufferRange (uint32_t; minimum 2^27). Both
 *   checked against a write's effective range by VUID-VkWriteDescriptorSet-
 *   descriptorType-00332 (uniform) and -00333 (storage), VK_WHOLE_SIZE
 *   included. A dynamic binding's offset is added at bind time; its range is
 *   the write's, so the write's check covers it. Vulkan 1.3's
 *   maxBufferSize (maintenance4) is the largest buffer, not a binding's
 *   range. RADV: maxUniformBufferRange and maxStorageBufferRange both
 *   UINT32_MAX (to read from vulkaninfo at build).
 *
 * D3D12. A CBV: D3D12_CONSTANT_BUFFER_VIEW_DESC::SizeInBytes, a multiple of
 *   256 (D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT) up to 65536 (4096
 *   elements of 16 bytes, D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT); a fixed
 *   limit, no query. A root CBV (card A3's dynamic bindings) has no size:
 *   HLSL reads at most the cbuffer's declared size, itself at most 64 KiB.
 *   A storage buffer is a raw SRV or UAV (D3D12_BUFFER_SRV_FLAG_RAW), its
 *   NumElements in 4-byte units; the element count's limit is
 *   2^D3D12_REQ_BUFFER_RESOURCE_TEXEL_COUNT_2_TO_EXP (2^27), giving 512 MiB
 *   (to confirm at build whether the debug layer applies that limit to raw
 *   views or only to typed ones; if only typed, UINT32_MAX x 4 bytes, and
 *   the property says the smaller of that and the largest buffer).
 *   Whether CreateConstantBufferView's debug layer refuses a view whose
 *   BufferLocation + SizeInBytes passes the resource's end: to confirm at
 *   build (Q4 removes the case either way).
 *
 * Metal. A uniform buffer is a buffer in the `constant` address space,
 *   bound by setVertexBuffer:offset:atIndex: and its kin, or by an argument
 *   buffer. Apple's Metal feature set tables give no per-binding limit for
 *   a `constant` buffer beyond MTLDevice.maxBufferLength (to confirm at
 *   build against the tables; the 4 KiB limit is setVertexBytes:'s, which
 *   Carrottus GPU uses only for the dynamic offsets, not a binding's
 *   range). Metal's offset alignment for a constant buffer is the one
 *   uniform_buffer_offset_alignment already reports (256). So Metal
 *   reports maxBufferLength for both fields.
 *
 * Industry. WebGPU: GPUSupportedLimits.maxUniformBufferBindingSize (default
 *   65536) and maxStorageBufferBindingSize (default 2^27), both checked at
 *   bind group creation, which is this draft's shape. SDL_GPU: no limit
 *   reported; uniform data pushed through its own ring of at most 32 KiB a
 *   slot. NVRHI: none reported; D3D12's 64 KiB left to the caller.
 *
 * ---------------------------------------------------------------------------
 * Declarations
 * ---------------------------------------------------------------------------
 */

typedef struct CRGPU_ADAPTER_PROPERTIES {
	/* ... every field through depth_resolve_modes unchanged ... */

	/**
	 * [ADDED] The most bytes one uniform buffer binding may cover: the
	 * `range` of a CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER or
	 * _UNIFORM_BUFFER_DYNAMIC write (crgpu_descriptor_buffer_info::range,
	 * or, for a range of 0, the buffer's size less the offset).
	 * crgpu_device_update_descriptor_sets() refuses a larger one. At least
	 * 16384 on every adapter Carrottus GPU lists.
	 *
	 * Why it earns its place: the one limit on a uniform binding that
	 * differs by an order of magnitude between drivers (64 KiB on D3D12 and
	 * many Vulkan drivers, 4 GiB on others), which a caller sizing one
	 * buffer for many objects must read, and without which the update call
	 * can't refuse an invalid write.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxUniformBufferRange`. D3D12: 65536
	 * (`D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT` x 16). Metal:
	 * `MTLDevice.maxBufferLength` (no smaller limit on a `constant`
	 * buffer). Card S96. Since 0.8.0.
	 */
	uint64_t max_uniform_buffer_range;
	/**
	 * [ADDED] (Q1 a) The most bytes one storage buffer binding may cover:
	 * the `range` of a CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER write, or, for
	 * a range of 0, the buffer's size less the offset.
	 * crgpu_device_update_descriptor_sets() refuses a larger one.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxStorageBufferRange`. D3D12: the
	 * raw view's element limit, 2^27 elements of 4 bytes (512 MiB; to
	 * confirm at build, "The three APIs"). Metal: `MTLDevice.maxBufferLength`.
	 * Card S96. Since 0.8.0.
	 */
	uint64_t max_storage_buffer_range;
} CRGPU_ADAPTER_PROPERTIES;

/*
 * [CHANGED] crgpu_descriptor_buffer_info::range's comment (the struct is
 * frozen, an array element of crgpu_write_descriptor_set; its layout is
 * untouched, only the text):
 *
 *   Byte size of the binding window, or 0 for the rest of the buffer from
 *   `offset`. Either way at most the adapter's max_uniform_buffer_range for
 *   a uniform buffer and max_storage_buffer_range for a storage buffer, and
 *   for a uniform buffer `offset` plus `range` rounded up to a multiple of
 *   uniform_buffer_offset_alignment within the buffer (Q4): the update
 *   refuses anything else.
 */

/**
 * [CHANGED] (Q3 a) The update call's contract gains two refusals; the call
 * stays `void`, as card A3 kept it, and refuses the whole update (nothing
 * written) as its other refusals do.
 *
 * @brief Writes resource handles into one or more descriptor sets.
 *
 * (Unchanged text through the CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
 * paragraph, whose last two sentences, "The range is the caller's to keep
 * ... unchecked, as for UNIFORM_BUFFER.", are [REMOVED] and replaced by
 * the paragraph below.)
 *
 * Nor if a CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER or _UNIFORM_BUFFER_DYNAMIC
 * write's effective range (its `range`, or for 0 the buffer's size less
 * `offset`) is more than CRGPU_ADAPTER_PROPERTIES::max_uniform_buffer_range,
 * or its `offset` plus that range, rounded up to a multiple of
 * CRGPU_ADAPTER_PROPERTIES::uniform_buffer_offset_alignment, is past the
 * buffer's end (D3D12 reads a constant buffer view in 256-byte units); nor
 * if a CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER write's effective range is more
 * than CRGPU_ADAPTER_PROPERTIES::max_storage_buffer_range. Each buffer
 * write's `offset` plus `range` within the buffer is checked as well, for
 * every buffer type (today only the dynamic type's is). Card S96. Since
 * 0.8.0.
 *
 * Maps to: the limits checked on the CPU in crgpushared.c, every backend
 * alike, before the backend's write (vkUpdateDescriptorSets on Vulkan;
 * CreateConstantBufferView, whose SizeInBytes is then the checked range
 * rounded up to 256 and never more than 65536, and
 * CreateShaderResourceView / CreateUnorderedAccessView on D3D12; the
 * argument buffer's or binding table's entries on Metal).
 *
 * @param[in] device      Device that owns the sets.
 * @param[in] writes      Array of write operations.
 * @param[in] write_count Number of elements in `writes`.
 */
void crgpu_device_update_descriptor_sets(
    crgpu_device device,
    const crgpu_write_descriptor_set *writes,
    uint32_t write_count);

/*
 * Q3 (b), not recommended, would instead make it:
 *
 *   CR_RESULT crgpu_device_update_descriptor_sets(...);
 *
 * with @retval for each of its refusals in the order checked
 * (CR_RESULT_GPU_INVALID_DEVICE, CR_RESULT_NULL_OBJECT for `writes`,
 * CR_RESULT_ZERO_SIZE, the base check's CR_RESULT_INVALID_STRUCT_TYPE,
 * then per write the storage cube, the acceleration structure, the
 * dynamic write's, and the new range codes), and a new
 * CR_RESULT_GPU_BUFFER_RANGE_TOO_LARGE (numbered when built) for the two
 * limits; the alignment rounding past the end would reuse
 * CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE's meaning under a new name or a code
 * of its own.
 */

/**
 * [CHANGED] `buffer_views` is `const`: the call only reads it.
 *
 * @brief Binds vertex buffers to consecutive input assembler slots.
 *
 * @param[in] cmd          Command list being recorded.
 * @param[in] start_slot   First vertex buffer slot to set.
 * @param[in] view_count   Number of elements in `buffer_views`.
 * @param[in] buffer_views Array of buffer views holding vertex data, read
 *                         during the call only.
 */
void crgpu_command_list_set_vertex_buffers(
    crgpu_command_list cmd,
    uint32_t start_slot,
    uint32_t view_count,
    const crgpu_buffer_view *buffer_views);

/**
 * [CHANGED] `cmd_lists` is `const` (Q5 a). Contract otherwise unchanged.
 */
CR_RESULT crgpu_command_queue_submit_lists(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count);

/**
 * [CHANGED] `cmd_lists` is `const` (Q5 a). Contract otherwise unchanged.
 */
CR_RESULT crgpu_command_queue_submit_lists_synced(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count,
    crgpu_swap_chain swap_chain);

/**
 * [CHANGED] `fences` is `const`, as `values` beside it already is (Q5 a).
 * Contract otherwise unchanged.
 */
CR_RESULT crgpu_fence_wait(
    crgpu_device device,
    const crgpu_fence *fences,
    const uint64_t *values,
    uint32_t fence_count,
    bool wait_all,
    uint64_t timeout_ns);

/**
 * [CHANGED] (Q5 a) Four array fields `const`; the layout is unchanged
 * (a pointer to `const` has the same size and alignment). The struct is
 * based, not frozen, so its text may change; nothing is added.
 */
typedef struct crgpu_submit_desc {
	CR_STRUCT_BASE base;
	/** Array of closed command lists to submit, read during the call. */
	const crgpu_command_list *cmd_lists;
	uint32_t cmd_list_count;
	/** GPU-to-GPU sync: semaphores to wait on before executing. */
	const crgpu_semaphore *wait_semaphores;
	uint32_t wait_semaphore_count;
	/** (unchanged text) */
	const uint32_t *wait_stage_masks;
	/** (unchanged text) */
	const crgpu_semaphore *signal_semaphores;
	/* ... every other field unchanged ... */
} crgpu_submit_desc;

/*
 * ---------------------------------------------------------------------------
 * ABI breaks
 * ---------------------------------------------------------------------------
 *
 * 1. CRGPU_ADAPTER_PROPERTIES grows 16 bytes (328 to 344: two uint64_t
 *    after depth_resolve_modes, which ends at 328, already 8-aligned). A
 *    caller built against the old header passes a smaller struct, which
 *    the library writes past: every caller is rebuilt, as for cards A3 and
 *    A4 (each appended a field to this struct in 0.7.0). Two fields in one
 *    change, so the struct grows once.
 * 2. The five signatures and crgpu_submit_desc's four fields gain `const`.
 *    check_abi.py keys a function by its name and a field by struct and
 *    name, so `./check.sh --update-abi carrottus` lists each as
 *    "changed: fn crgpu_command_list_set_vertex_buffers void (...,
 *    crgpu_buffer_view *) -> ... const crgpu_buffer_view *)" and the same
 *    for the other eight: nine entries named in carrottus' commit as
 *    breaks by the snapshot's reading. In fact none breaks a binary: the C
 *    ABI passes and lays out a pointer to `const` as a pointer, and C++
 *    callers see no mangling (the header is `extern "C"`). For source: a C
 *    or C++ caller passing a non-const array compiles unchanged; only a
 *    function pointer declared with the old type needs its type changed.
 * 3. Q3 (b), if chosen: crgpu_device_update_descriptor_sets returns
 *    CR_RESULT instead of void, a changed function by the snapshot and a
 *    source change for any function pointer to it; callers ignoring the
 *    result compile unchanged.
 * No enum value, result code or struct type is added under the
 * recommendations (the refusals are the void call's, as A3's are).
 *
 * ---------------------------------------------------------------------------
 * Tests (carrottus' suites, each seen failing before the code passes it)
 * ---------------------------------------------------------------------------
 *
 * crgpu_device_test:
 *  1. Both fields non-zero on every adapter listed; max_uniform_buffer_range
 *     at least 16384; on Vulkan each equal to the physical device's limit
 *     read by the test through the instance's native handle (as the
 *     alignment test reads minUniformBufferOffsetAlignment); on D3D12 65536
 *     and 2^27 x 4 (or Q's build finding); on Metal the device's
 *     maxBufferLength for both. Seen failing: the fields read 0 before the
 *     backends fill them.
 *
 * crgpu_objects_test (a write refused leaves the binding as it was: a
 * dispatch reads it back unchanged, as A3's refused writes are tested):
 *  2. A uniform write whose `offset` plus `range` rounded up to the
 *     alignment passes the buffer's end, refused; reachable on every
 *     backend (on RADV, alignment 4: a 64-byte buffer, offset 60, range 2
 *     rounds to 64 and passes; offset 56, range 6 rounds to 64 and is
 *     taken). The alignment read from the adapter, never a constant.
 *  3. A storage and a uniform write whose `offset` plus `range` is past the
 *     buffer's end, refused (unchecked today but for the dynamic type).
 *  4. A range one past max_uniform_buffer_range (and a range of 0 over a
 *     buffer larger than it) refused, run where a buffer that large can be
 *     made: on D3D12, a 65,792-byte buffer (65536 + 256); on RADV the limit
 *     is UINT32_MAX and a 4 GiB uniform buffer is past what the test
 *     allocates, so the case is skipped there with its reason printed, and
 *     recorded "Not verified yet" until a Vulkan driver with a 64 KiB limit
 *     runs it. The same for max_storage_buffer_range, run nowhere the test
 *     can allocate past it: recorded.
 *  5. A write at exactly each limit taken (D3D12: 65536; elsewhere
 *     min(limit, 1 MiB) to keep the test's memory small) and read by a
 *     shader at its last 16 bytes.
 *  6. The `const` changes compile with a `static const` array of views,
 *     lists, fences and semaphores passed to each changed call, in a test
 *     built with -Werror (the C test sources are), which fails today with
 *     "discards 'const' qualifier".
 *
 * cr_misuse_tests: regenerated from abi.txt after
 * `./check.sh --update-abi carrottus`; no new handle type, no factory.
 * cr_noalloc_tests: no new per-draw call (set_vertex_buffers' change is a
 * type only); its existing calls recompile with the `const` arrays.
 *
 * ---------------------------------------------------------------------------
 * What each backend does
 * ---------------------------------------------------------------------------
 *
 * Shared (crgpushared.c): crgpu___internal_check_dynamic_writes() becomes a
 * check of every buffer write: the range within the buffer, the type's
 * limit, and for a uniform buffer the rounded end; each backend's update
 * calls it before its first write, as it does today for the dynamic type,
 * with the adapter's properties kept on the device at creation (the limits
 * and the alignment are already read there for A3).
 *
 * Vulkan: the two limits copied from VkPhysicalDeviceLimits; the write
 * unchanged (VK_WHOLE_SIZE stays the translation of 0, now known to be
 * within the limit).
 *
 * D3D12: the two constants; the CBV's SizeInBytes the checked effective
 * range rounded up to 256, now known to be at most 65536 and within the
 * buffer. The raw views' NumElements unchanged.
 *
 * Metal: both fields from maxBufferLength; nothing else changes (Metal
 * binds a buffer and an offset; the range is the shader's to respect).
 *
 * The `const` changes: each backend's definition takes the same `const`
 * types; no body writes through these pointers today (to confirm at build:
 * a backend that does is a bug, since the contract never said it did).
 *
 * ---------------------------------------------------------------------------
 * Questions (each with options and a recommendation)
 * ---------------------------------------------------------------------------
 *
 * Q1. THE STORAGE RANGE IN THIS DRAFT.
 *     (a) RECOMMENDED. Both fields, appended together so the properties
 *         struct grows once, and both checked by the same write check.
 *         The same gap one binding kind over; Vulkan and WebGPU report
 *         the two side by side.
 *     (b) The uniform range only, as found. The storage range stays the
 *         caller's to know, unreported; a second break of the struct
 *         later when it is needed.
 *
 * Q2. A RANGE OF 0 ("THE REST OF THE BUFFER") OVER A BUFFER PAST THE LIMIT.
 *     (a) RECOMMENDED. Refused like an explicit range past the limit: the
 *         effective range is what is checked, as Vulkan's VUID does.
 *     (b) Clamped to the limit by Carrottus GPU: a hidden choice (which
 *         bytes the shader sees), against carrottus' rule.
 *     (c) A range of 0 no longer allowed for uniform buffers: a change of
 *         meaning to a frozen struct's field for one type, and a break for
 *         every caller that writes 0 over a small buffer.
 *
 * Q3. HOW THE UPDATE CALL REFUSES.
 *     (a) RECOMMENDED. As card A3 built it: the call stays `void` and
 *         writes nothing when any write is refused, the refusals listed in
 *         its contract, until S2's message callback says which. No new
 *         code, no signature change.
 *     (b) The call returns CR_RESULT, every refusal a @retval and a new
 *         CR_RESULT_GPU_BUFFER_RANGE_TOO_LARGE: the caller learns why at
 *         once, but every caller of the most-called setup function
 *         changes its shape, and the silent refusals it already has (the
 *         storage cube, acceleration structures, A3's) are a wider change
 *         than this card; better its own card if wanted.
 *
 * Q4. D3D12'S 256-BYTE ROUNDING NEAR THE BUFFER'S END.
 *     (a) RECOMMENDED. A portable rule from a reported property: a uniform
 *         write's offset plus range, rounded up to
 *         uniform_buffer_offset_alignment, stays within the buffer, on
 *         every backend (on Vulkan with RADV's 4 it costs nothing; a
 *         caller sizing a uniform buffer in whole aligned slots, as
 *         dynamic offsets already make it, never meets it).
 *     (b) D3D12 only: refused there, taken elsewhere. A refusal one
 *         backend makes, which a caller sees only on Windows: rejected by
 *         CONVENTIONS.md's portability rule.
 *     (c) D3D12's backend makes the view smaller (rounding down): the
 *         shader then reads zeros past the view where the caller asked for
 *         data; a hidden choice.
 *
 * Q5. WHICH INPUT ARRAYS BECOME `const`.
 *     (a) RECOMMENDED. All nine found (the five parameters and
 *         crgpu_submit_desc's four fields), in one change, so the
 *         snapshot's "changed" list is read and named once, before 1.0.
 *     (b) crgpu_command_list_set_vertex_buffers() only, as found; the
 *         others when a caller meets them.
 *
 * Q6. THE FIELDS' TYPE.
 *     (a) RECOMMENDED. uint64_t, as crgpu_descriptor_buffer_info::range
 *         is and as Metal's maxBufferLength (NSUInteger) needs on a GPU
 *         with more than 4 GiB a buffer; Vulkan's uint32_t widens.
 *     (b) uint32_t, as Vulkan's limits are: Metal's value would be
 *         clamped to UINT32_MAX, a value Carrottus GPU invents.
 *
 * Video: n/a (no sampler, format or queue).
 */
