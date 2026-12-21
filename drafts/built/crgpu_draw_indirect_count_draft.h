/*
 * crgpu_draw_indirect_count_draft.h - Carrottus GPU's indirect draws with a
 * draw count the GPU writes: up to `max_draw_count` draws from a buffer of
 * arguments, as many as a 32-bit count in a buffer says when the list runs
 * (card S91; the "draw count from the GPU" card A15 deferred).
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S91), every
 * question as recommended. Not built.
 *
 * Deferred by card A15 (crgpu_dispatch_indirect_draft.h, pass 1, item 2:
 * "several from one buffer, and a count the GPU writes, are the deferred
 * 'draw count from the GPU'") and left out again by cards S55 and S56
 * (crgpu_draw_dispatch_checks_draft.h, "Left out, and why"). Asked for now
 * because a caller porting GPU-driven work (culling on the GPU, the draws
 * that survive it counted by a compute shader) has no way to draw a count
 * it never sees on the CPU but to draw the maximum with zeroed entries.
 *
 * Builds on crgpu_draw_dispatch_checks_draft.h (approved 2026-11-20, not
 * built): the indirect draws return CR_RESULT and take the indirect
 * dispatch's checks, in its order, with its codes. This draft adds two calls
 * of the same shape and the same checks, plus the count's own. It is built
 * after S55 and S56, or with them; never before (it names their codes).
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * break below is listed against the ABI snapshot (./check.sh --update-abi
 * carrottus). There are none: additions only.
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (the features, 500 to 670, bits 0 to 19
 * with 18 held by crgpu_anisotropy_draft.h; CRGPU_ADAPTER_PROPERTIES::
 * max_draw_indirect_count, 887 to 897; CRGPU_BUFFER_USAGE_INDIRECT, 2190
 * to 2204; CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT, 3653; the indirect args
 * and draws, 6434 to 6540; the EXT macros' pattern, 6558 to 6595;
 * crgpu_command_list_dispatch_indirect(), 7880 to 7925), include/crcore.h
 * (CR_RESULT_GPU_FEATURE_NOT_SUPPORTED 212, _INDIRECT_OFFSET_ALIGNMENT 377,
 * _INDIRECT_RANGE 378), the Vulkan backend (crgpuvulkancontext.c: the
 * features reported, 577 to 640; the 1.2 features enabled, 1121 to 1140),
 * the D3D12 backend (crgpud3d12command.cpp: the draw signatures, 493 to
 * 540; ExecuteIndirect, 575 to 630) and the Metal backend
 * (crgpumetalcommand.m: the per-entry loop of the indirect draws, 1187 to
 * 1250).
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. Not compilable: it names types crgpu.h and
 * crcore.h declare.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * A GPU-driven renderer culls on the GPU: a compute pass reads every
 * object's bounds, writes the arguments of the draws that survive into a
 * buffer, and counts them with an atomic. Today the caller can only:
 *
 *   (1) read the count back to the CPU and record the draw a frame late
 *       (a round trip, and the frame's draws decided by the last one), or
 *   (2) draw the maximum every frame, having the compute pass write an
 *       instance_count of 0 into every entry past the count: the GPU still
 *       walks every entry (on Metal, the per-entry loop records one draw
 *       call per entry on the CPU), and the zeroing is a second write per
 *       unused entry.
 *
 * Vulkan and D3D12 both draw "as many as a count in a buffer says, at most
 * N" in one command. That is the whole of this draft: the count read by the
 * GPU, clamped by the GPU to the caller's maximum, never by Carrottus GPU.
 *
 * ---------------------------------------------------------------------------
 * The three APIs compared
 * ---------------------------------------------------------------------------
 *
 * Vulkan (core in 1.2, from VK_KHR_draw_indirect_count; Carrottus GPU's
 * floor is 1.3):
 *   - vkCmdDrawIndirectCount(commandBuffer, buffer, offset, countBuffer,
 *     countBufferOffset, maxDrawCount, stride) and
 *     vkCmdDrawIndexedIndirectCount(same). Gated by
 *     VkPhysicalDeviceVulkan12Features::drawIndirectCount, which must be
 *     enabled at device creation (VUID-vkCmdDrawIndirectCount-None-04445;
 *     numbers to confirm at build against validusage.json). Every desktop
 *     driver reports it (RADV, ANV, NVK, NVIDIA's, AMD's); some mobile
 *     drivers don't (Mali's older drivers; to confirm on the Android port).
 *   - The draws issued: min(the count read, maxDrawCount)
 *     (the spec's "the actual number of executed draw calls is the minimum
 *     of the count specified in countBuffer and maxDrawCount").
 *   - countBuffer: VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT (-02714);
 *     countBufferOffset a multiple of 4 (-02716); countBufferOffset + 4
 *     within the buffer (-04129). The count read must be at most
 *     maxDrawIndirectCount (-02717): a GPU-time rule no call can check, so
 *     a maxDrawCount at most that limit is what keeps it.
 *   - buffer, offset, stride: as vkCmdDrawIndirect's (INDIRECT_BUFFER_BIT,
 *     offset a multiple of 4, stride a multiple of 4 and at least the
 *     command's size; if maxDrawCount is 1 or more, offset + stride x
 *     (maxDrawCount - 1) + the command's size within the buffer: -03110,
 *     -03111, -03142 and their indexed twins, to confirm).
 *   - multiDrawIndirect: the count draws take no such VUID of their own (to
 *     confirm at build); Carrottus GPU holds them to the plain draws' rule
 *     anyway (Q4).
 *   - The count and the arguments may be in one buffer.
 *   - The mesh twin, vkCmdDrawMeshTasksIndirectCountEXT, exists
 *     (VK_EXT_mesh_shader); not in this draft (Q3).
 *
 * D3D12 (every adapter: ExecuteIndirect's count buffer is in the base
 * feature set, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW / _DRAW_INDEXED):
 *   - ID3D12GraphicsCommandList::ExecuteIndirect(pCommandSignature,
 *     MaxCommandCount, pArgumentBuffer, ArgumentBufferOffset, pCountBuffer,
 *     CountBufferOffset). With a count buffer, the commands executed are
 *     min(the UINT at CountBufferOffset, MaxCommandCount).
 *   - CountBufferOffset and ArgumentBufferOffset multiples of 4; both
 *     buffers in D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT (which
 *     CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT maps to). The stride is the
 *     signature's ByteStride, as the backend already makes it per stride.
 *   - ExecuteIndirect is allowed in bundles (the signature must not change
 *     the root signature, which a draw-only one doesn't; to confirm).
 *
 * Metal (no count-buffer draw on any family):
 *   - drawPrimitives:indirectBuffer:indirectBufferOffset: and
 *     drawIndexedPrimitives:...:indirectBuffer:indirectBufferOffset: issue
 *     exactly one draw each, which is why the plain indirect draws loop on
 *     the CPU (crgpumetalcommand.m, 1187).
 *   - The only way to a GPU-decided count is an indirect command buffer
 *     (MTLIndirectCommandBuffer, MTLIndirectCommandType draw / drawIndexed,
 *     inheritPipelineState and inheritBuffers YES): a compute kernel reads
 *     the count and each argument entry and encodes the draws into the ICB
 *     through MSL's `command_buffer` / `render_command`, writing an
 *     MTLIndirectCommandBufferExecutionRange; the render encoder then runs
 *     executeCommandsInBuffer:indirectBuffer:indirectBufferOffset: over
 *     that range (macOS 10.14 / iOS 12; the GPU-written range from
 *     MTLGPUFamilyApple4 / Mac2, to confirm).
 *   - That kernel is a compute pass that has to run before the render pass
 *     the draws are in (a render encoder can't dispatch compute on most
 *     families), the ICB has a size (the maximum) fixed at creation, and
 *     its memory and the kernel's pipeline belong to someone. Done inside
 *     the call it would be the backend splitting the caller's pass, owning
 *     a pool of ICBs and choosing their sizes: hidden policy (Q1).
 *
 * Industry practice: WebGPU has no count draw (the proposal, "multi-draw
 * indirect", carries a count buffer and is an optional feature, absent
 * where the platform can't); SDL_GPU has none; NVRHI exposes
 * drawIndirectCount on Vulkan and D3D12 only. A feature the caller asks for
 * and Metal never has is the common answer.
 *
 * ---------------------------------------------------------------------------
 * The shape chosen
 * ---------------------------------------------------------------------------
 *
 * An extension, as CRGPU_EXT_GEOMETRY_SHADER and CRGPU_EXT_BINDLESS are:
 * CRGPU_EXT_DRAW_INDIRECT_COUNT is 1 in a build with the Vulkan or D3D12
 * backend and 0 in a Metal build; CRGPU_FEATURE_DRAW_INDIRECT_COUNT
 * is reported where the adapter has it (every D3D12 adapter; a Vulkan one
 * with drawIndirectCount; never on Metal) and asked for at device creation.
 * Two calls, the plain indirect draws' twins with a count buffer and a
 * maximum. Metal's indirect command buffers are a later card of their own,
 * a caller-owned object (Q1 b), if a caller asks for Metal.
 *
 * ---------------------------------------------------------------------------
 * Declarations
 * ---------------------------------------------------------------------------
 */

/* [ADDED] The feature bit. Why: a capability some call refuses without it
 * is a feature (crgpu.h, "Features"), and Vulkan has it only where
 * drawIndirectCount is reported. Numbered when built: the next free bit
 * (bit 18 is held by crgpu_anisotropy_draft.h, 19 is built; other drafts
 * written beside this one may take bits too). Appended, never inserted. */

/** The two indirect draws whose number of draws the GPU reads from a count
 * buffer (CRGPU_EXT_DRAW_INDIRECT_COUNT): crgpu_command_list_draw_indirect_count()
 * and crgpu_command_list_draw_indexed_indirect_count(), each refused with
 * CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED on a device created
 * without it. Vulkan: `VkPhysicalDeviceVulkan12Features::drawIndirectCount`,
 * enabled with it. D3D12: every adapter. Metal: never (the EXT is 0).
 * Since 0.8.0. */
#define CRGPU_FEATURE_DRAW_INDIRECT_COUNT (UINT64_C(1) << /* next free, numbered when built */)

/* [ADDED] The extension macro, beside CRGPU_EXT_GEOMETRY_SHADER's (crgpu.h,
 * 6557), in its form. Why: a Metal build then has no declaration a caller
 * could call and only find refused at run time; the bit stays defined in
 * every build, as the features' rule says (Q2). A build has one backend
 * (GRAPHICS_BACKEND), so the macro says exactly whether the calls exist. */

/* [ADDED] in crcore.h, numbered when built: the extension's paired result,
 * as carrottus/CLAUDE.md asks of every CRGPU_EXT_* whose support varies by
 * GPU (Q5).
 *
 *   CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED: the device was
 *   created without CRGPU_FEATURE_DRAW_INDIRECT_COUNT.
 *
 * cr_result_str() names it. */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API
#define CRGPU_EXT_DRAW_INDIRECT_COUNT 1
#else
#define CRGPU_EXT_DRAW_INDIRECT_COUNT 0
#endif

#if CRGPU_EXT_DRAW_INDIRECT_COUNT

/**
 * [ADDED] Why: the GPU-decided count of draws Vulkan and D3D12 both take in
 * one command, which no sequence of today's calls can give without a CPU
 * round trip.
 *
 * @brief Records up to `max_draw_count` non-indexed draws, each reading its
 * arguments from a consecutive crgpu_draw_indirect_args entry in `buffer`;
 * how many is the 32-bit unsigned count at `count_offset` in
 * `count_buffer`, read by the GPU when the draws run.
 *
 * The draws issued are the smaller of the count read and `max_draw_count`,
 * clamped by the GPU on every backend that has the call; a count of 0 draws
 * nothing. Carrottus GPU never reads, clamps or rewrites the count or the
 * entries (A15's rule): they are the caller's to write before the draws
 * run. Everything else is crgpu_command_list_draw_indirect()'s: the rule
 * of crgpu_command_list_draw() for what is bound, the entries' layout,
 * CRGPU_FEATURE_DRAW_INDIRECT_FIRST_INSTANCE for a first_instance other
 * than 0.
 *
 * Both buffers are in CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT when the draws
 * run: the caller moves them there after a GPU write
 * (crgpu_command_list_pipeline_barrier()); a buffer of
 * CRGPU_MEMORY_KIND_UPLOAD is readable so from creation. They may be the
 * same buffer, the count's 4 bytes beside the entries; the call doesn't
 * check that the count overlaps no entry (the caller's layout).
 *
 * A `max_draw_count` of 0 records nothing and returns CR_SUCCESS, after
 * every check (S55's Q3 a).
 *
 * Maps to: vkCmdDrawIndirectCount (Vulkan); ExecuteIndirect with the draw
 * signature of `stride` (the one crgpu_command_list_draw_indirect() uses),
 * MaxCommandCount `max_draw_count`, and the count buffer and offset
 * (D3D12). Metal: not declared (CRGPU_EXT_DRAW_INDIRECT_COUNT is 0).
 *
 * Thread: the library's rule (a list is used by one caller at a time).
 *
 * @param[in] cmd            Command list being recorded: of a DIRECT
 *                           allocator inside a rendering pass, or a BUNDLE
 *                           allocator.
 * @param[in] buffer         Buffer holding the entries, created with
 *                           CRGPU_BUFFER_USAGE_INDIRECT. Borrowed until the
 *                           list's submission has finished.
 * @param[in] offset         Byte offset of the first entry: a multiple of 4.
 * @param[in] count_buffer   Buffer holding the count, a uint32_t, created
 *                           with CRGPU_BUFFER_USAGE_INDIRECT; may be
 *                           `buffer`. Borrowed until the list's submission
 *                           has finished.
 * @param[in] count_offset   Byte offset of the count: a multiple of 4, with
 *                           its 4 bytes within `count_buffer`'s size.
 * @param[in] max_draw_count The most draws issued, whatever the count:
 *                           0 to 1 on a device created without
 *                           CRGPU_FEATURE_MULTI_DRAW_INDIRECT, else 0 to
 *                           CRGPU_ADAPTER_PROPERTIES::max_draw_indirect_count.
 *                           The entries for all of them must be within
 *                           `buffer`, whatever the count turns out to be.
 * @param[in] stride         Byte stride between entries: a multiple of 4 and
 *                           at least sizeof(crgpu_draw_indirect_args),
 *                           whatever `max_draw_count` is.
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS The draws were recorded, or `max_draw_count` is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` or `count_buffer` is NULL
 *         (or, in Debug, destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         COMPUTE allocator.
 * @retval CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED The device
 *         was created without CRGPU_FEATURE_DRAW_INDIRECT_COUNT.
 * @retval CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING `cmd` is of a DIRECT
 *         allocator and no rendering pass is open on it.
 * @retval CR_RESULT_GPU_NO_GRAPHICS_PIPELINE As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `buffer` or `count_buffer`
 *         wasn't created with CRGPU_BUFFER_USAGE_INDIRECT.
 * @retval CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT `offset` or
 *         `count_offset` is not a multiple of 4.
 * @retval CR_RESULT_GPU_INDIRECT_STRIDE `stride` is not a multiple of 4, or
 *         is less than sizeof(crgpu_draw_indirect_args).
 * @retval CR_RESULT_GPU_INDIRECT_DRAW_COUNT `max_draw_count` is above 1 on
 *         a device created without CRGPU_FEATURE_MULTI_DRAW_INDIRECT, or
 *         above max_draw_indirect_count.
 * @retval CR_RESULT_GPU_INDIRECT_RANGE `max_draw_count` is 1 or more and
 *         `offset` + `stride` x (`max_draw_count` - 1) +
 *         sizeof(crgpu_draw_indirect_args) is past `buffer`'s size, or
 *         `count_offset` is past `count_buffer`'s size or fewer than 4 bytes
 *         of it follow (each worked out with no wrap).
 * @return CR_RESULT_API_SPECIFIC_FAILURE or CR_RESULT_OUT_OF_MEMORY where
 *         D3D12 makes the signature for a stride other than the tight one
 *         and fails, after every check; nothing is recorded.
 */
CR_RESULT crgpu_command_list_draw_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride);

/**
 * [ADDED] Why: the indexed twin, as every API has it beside the non-indexed
 * one (vkCmdDrawIndexedIndirectCount; a DRAW_INDEXED signature on D3D12).
 *
 * @brief Indexed variant of crgpu_command_list_draw_indirect_count(): reads
 * crgpu_draw_indexed_indirect_args entries and draws with the index buffer
 * bound by crgpu_command_list_set_index_buffer().
 *
 * Every rule of crgpu_command_list_draw_indirect_count() holds, the
 * entries' size being sizeof(crgpu_draw_indexed_indirect_args).
 *
 * Maps to: vkCmdDrawIndexedIndirectCount (Vulkan); ExecuteIndirect with the
 * indexed draw signature of `stride`, MaxCommandCount `max_draw_count` and
 * the count buffer (D3D12). Metal: not available.
 *
 * @param[in] cmd            As crgpu_command_list_draw_indirect_count().
 * @param[in] buffer         Buffer holding crgpu_draw_indexed_indirect_args
 *                           entries, created with CRGPU_BUFFER_USAGE_INDIRECT.
 * @param[in] offset         Byte offset of the first entry: a multiple of 4.
 * @param[in] count_buffer   As crgpu_command_list_draw_indirect_count().
 * @param[in] count_offset   As crgpu_command_list_draw_indirect_count().
 * @param[in] max_draw_count As crgpu_command_list_draw_indirect_count().
 * @param[in] stride         Byte stride between entries: a multiple of 4 and
 *                           at least sizeof(crgpu_draw_indexed_indirect_args).
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS The draws were recorded, or `max_draw_count` is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` or `count_buffer` is NULL
 *         (or, in Debug, destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         COMPUTE allocator.
 * @retval CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED The device
 *         was created without CRGPU_FEATURE_DRAW_INDIRECT_COUNT.
 * @retval CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING `cmd` is of a DIRECT
 *         allocator and no rendering pass is open on it.
 * @retval CR_RESULT_GPU_NO_GRAPHICS_PIPELINE As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_NO_INDEX_BUFFER As
 *         crgpu_command_list_draw_indexed().
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `buffer` or `count_buffer`
 *         wasn't created with CRGPU_BUFFER_USAGE_INDIRECT.
 * @retval CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT `offset` or
 *         `count_offset` is not a multiple of 4.
 * @retval CR_RESULT_GPU_INDIRECT_STRIDE `stride` is not a multiple of 4, or
 *         is less than sizeof(crgpu_draw_indexed_indirect_args).
 * @retval CR_RESULT_GPU_INDIRECT_DRAW_COUNT As
 *         crgpu_command_list_draw_indirect_count().
 * @retval CR_RESULT_GPU_INDIRECT_RANGE As
 *         crgpu_command_list_draw_indirect_count(), with
 *         sizeof(crgpu_draw_indexed_indirect_args).
 * @return CR_RESULT_API_SPECIFIC_FAILURE or CR_RESULT_OUT_OF_MEMORY As
 *         crgpu_command_list_draw_indirect_count().
 */
CR_RESULT crgpu_command_list_draw_indexed_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride);

#endif /* CRGPU_EXT_DRAW_INDIRECT_COUNT */

/* [CHANGED] Comments only, no layout:
 *  - CRGPU_BUFFER_USAGE_INDIRECT (crgpu.h, 2192): "Buffer holds
 *    crgpu_draw_indirect_args, crgpu_draw_indexed_indirect_args or
 *    crgpu_dispatch_indirect_args read by ..., or the uint32_t draw count
 *    read by crgpu_command_list_draw_indirect_count() and
 *    _draw_indexed_indirect_count()". Why: the count buffer needs the same
 *    usage on Vulkan (INDIRECT_BUFFER_BIT) and the same state on D3D12.
 *  - CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT (3653): the two calls named, the
 *    count included.
 *  - CRGPU_ADAPTER_PROPERTIES::max_draw_indirect_count (888): "the largest
 *    `draw_count` ... and `max_draw_count` crgpu_command_list_draw_indirect_count()
 *    and _draw_indexed_indirect_count() take". Why: Vulkan's -02717 asks the
 *    count read to be at most maxDrawIndirectCount, and a maximum held to
 *    the limit is the only way a call keeps that rule. */

/*
 * ---------------------------------------------------------------------------
 * What each backend does
 * ---------------------------------------------------------------------------
 *
 * Shared (crgpushared.c): the checks written once, beside S55's
 * crgpu___internal_check_draw_indirect() (one helper taking the entry size,
 * the count buffer and its offset), so the three backends refuse alike;
 * the range checks as two conditions each, the first guarding the second
 * (no wrap: A15's pass 1, item 3). The feature check reads the device's
 * created features, as every feature check does.
 *
 * Vulkan: CRGPU_FEATURE_DRAW_INDIRECT_COUNT reported from
 * VkPhysicalDeviceVulkan12Features::drawIndirectCount (the struct is
 * already queried, crgpuvulkancontext.c 627) and enabled in the 1.2
 * features chain only when asked for (1133). The calls are
 * vkCmdDrawIndirectCount and vkCmdDrawIndexedIndirectCount, the arguments
 * as given.
 *
 * D3D12: the feature reported on every adapter. The calls are
 * ExecuteIndirect with the signature the plain draws use for `stride` (the
 * tight ones made with the device, any other on first use and kept, as
 * S55 has it), MaxCommandCount `max_draw_count`, pCountBuffer and
 * CountBufferOffset. No new signature, no new state.
 *
 * Metal: CRGPU_EXT_DRAW_INDIRECT_COUNT is 0, the calls aren't declared,
 * and the backend never reports the bit. Nothing is written for Metal.
 *
 * ---------------------------------------------------------------------------
 * The version and the breaks
 * ---------------------------------------------------------------------------
 *
 *  - crgpu.h: one feature bit, one EXT macro, two calls, three comments.
 *    carrottus/CLAUDE.md's EXT list gains the macro.
 *    Additions only: no layout changes, no changed signature. ABI: none
 *    broken; ./check.sh --update-abi carrottus lists two new functions.
 *  - crcore.h: one new code, the EXT's NOT_SUPPORTED (Q5). Every other
 *    refusal is an existing code or one of S55's (CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING, _NO_GRAPHICS_PIPELINE,
 *    _GRAPHICS_PIPELINE_KIND, _NO_INDEX_BUFFER, _INDIRECT_STRIDE,
 *    _INDIRECT_DRAW_COUNT), numbered by S55's build.
 *  - No version raise: carrottus' 0.7.0 is untagged (card X2). The misuse
 *    generator is rerun (two new calls).
 *
 * New handles: none. New public struct types: none (no chained struct, so
 * no struct-type number). Stored formats: none. Thread: the library's rule.
 * Allocation: none on Vulkan; D3D12's signature for a new stride as S55.
 *
 * ---------------------------------------------------------------------------
 * Left out, and why
 * ---------------------------------------------------------------------------
 *
 *  - Metal: Q1.
 *  - The mesh twin (vkCmdDrawMeshTasksIndirectCountEXT, a DISPATCH_MESH
 *    signature with a count buffer): waits on the plain mesh indirect call
 *    (card S54), stopped on Metal's Apple9 rule (carrottus/CLAUDE.md,
 *    "Indirect dispatch"); Q3.
 *  - A count read back to the CPU for the caller: the caller's copy.
 *  - D3D12's richer signatures (root constants or vertex buffer views
 *    changed per command, D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT and
 *    _VERTEX_BUFFER_VIEW): Vulkan core has nothing like them
 *    (VK_EXT_device_generated_commands is its own card if ever).
 *
 * ---------------------------------------------------------------------------
 * Questions (each with options and a recommendation)
 * ---------------------------------------------------------------------------
 *
 * Q1. METAL.
 *     (a) RECOMMENDED. An extension: reported on Vulkan (drawIndirectCount)
 *         and D3D12 (every adapter), never on Metal; a caller with Metal
 *         in its targets keeps its own fallback (the maximum drawn with
 *         zeroed entries, or a read-back count). Nothing hidden, and the
 *         call means the same wherever it exists.
 *     (b) Metal later by a caller-owned object: a crgpu_indirect_draw_set
 *         (an MTLIndirectCommandBuffer of a size the caller chooses), and
 *         a call outside the pass that encodes the count's draws into it by
 *         a compute kernel, then the draw inside the pass executes the set
 *         over the range the kernel wrote. Vulkan and D3D12 would make the
 *         set a no-op holder. A new handle and two calls, every choice the
 *         caller's; a card of its own when a caller asks for it on Metal.
 *     (c) The call on all three, Metal's backend owning the ICBs and the
 *         kernel: the backend would split the caller's render pass to run
 *         a compute pass before it, choose the ICBs' sizes and keep a pool
 *         of them. Hidden policy (carrottus/CLAUDE.md: "no hidden policy");
 *         not recommended.
 *     (d) The call on all three, Metal drawing `max_draw_count` entries in
 *         its CPU loop and ignoring the count: the same call meaning
 *         different draws per backend. Not recommended.
 *
 * Q2. THE CALLS IN A METAL BUILD.
 *     (a) RECOMMENDED. Declared only where CRGPU_EXT_DRAW_INDIRECT_COUNT is
 *         1, as the bindless calls are: a Metal can't compile a call that is always refused.
 *         The feature bit stays defined in every build.
 *     (b) Declared everywhere, refused at run time by the feature: one
 *         fewer #if for a cross-platform caller, against the pattern every
 *         Metal-never extension follows.
 *
 * Q3. THE MESH TWIN.
 *     (a) RECOMMENDED. Not here: it follows the plain mesh indirect call
 *         (card S54) and lands with it, under both features (MESH_SHADING
 *         and DRAW_INDIRECT_COUNT).
 *     (b) Here, as a third call: it would be the only mesh indirect call
 *         there is, ahead of S54's settled shape.
 *
 * Q4. MULTI_DRAW_INDIRECT AND THE MAXIMUM.
 *     (a) RECOMMENDED. The plain draws' rule: `max_draw_count` above 1 needs
 *         CRGPU_FEATURE_MULTI_DRAW_INDIRECT, and is at most
 *         max_draw_indirect_count. One rule for every indirect draw; the
 *         maximum's bound is what keeps Vulkan's GPU-time -02717.
 *     (b) No MULTI_DRAW_INDIRECT requirement (if validusage.json has none
 *         for the count draws): one adapter in a thousand differs, and the
 *         rule would differ between twin calls.
 *
 * Q5. THE REFUSAL WITHOUT THE FEATURE.
 *     (a) RECOMMENDED. CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED,
 *         the pair carrottus/CLAUDE.md asks of every EXT whose support
 *         varies by GPU (mesh shading, ray queries, bindless have theirs).
 *     (b) CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, as the plain feature bits
 *         without an EXT (dual-source blending, the BC and ASTC families)
 *         refuse: no new code, against the EXT rule.
 *
 * ---------------------------------------------------------------------------
 * Tests
 * ---------------------------------------------------------------------------
 *
 * Written and seen failing before the code that passes them.
 *
 * crgpu_device_test:
 *  1. The feature: reported on every D3D12 adapter, on a Vulkan adapter
 *     exactly when drawIndirectCount is (RADV: yes), never on Metal; a
 *     device created without it refuses both calls with
 *     CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED, recording
 *     nothing.
 *
 * crgpu_objects_test (every backend with the feature; the first adapter,
 * a 4 x 1 target, one entry a pixel, each draw's instance written to its
 * pixel; each case submitted and read back):
 *  2. A count written by a compute shader (2 of a maximum of 4): pixels 0
 *     and 1 drawn, 2 and 3 keep the clear sentinel.
 *  3. A count above the maximum (9, maximum 3): pixels 0 to 2 drawn, 3
 *     not: the GPU's clamp.
 *  4. A count of 0: nothing drawn. A maximum of 0: CR_SUCCESS, nothing
 *     recorded.
 *  5. The count in the same buffer as the entries, after them; a stride
 *     of 32 with the caller's data between entries.
 *  6. The indexed call, cases 2 and 3 again.
 *  7. Every refusal in the contract's order, each with the arguments before
 *     it valid: NULL cmd, NULL buffer, NULL count buffer, a COPY and a
 *     COMPUTE list, no feature, outside a pass, no pipeline, a mesh
 *     pipeline (where mesh shading is), no index buffer (indexed), each
 *     buffer without INDIRECT usage, each offset off 4, a stride of 12 and
 *     of 18, a maximum of max_draw_indirect_count + 1, the entries one byte
 *     past the buffer, the count at size - 2 and at UINT64_MAX - 1 (no
 *     wrap). Each refused case leaves the target's sentinel.
 *  8. In a bundle (where CRGPU_EXT_BUNDLES is 1), case 2, executed in a
 *     pass.
 *
 * Under carrottus/tests/run_validated.sh in validation and synchronization
 * modes: the layer silent for cases 2 to 8 (the count buffer's barrier from
 * the compute write to INDIRECT_ARGUMENT exercised).
 *
 * cr_misuse_tests: regenerated from abi.txt (two new calls).
 * cr_noalloc_tests: one draw_indirect_count a frame on its hot path, 0
 * allocations of ours.
 *
 * Video: n/a (no queue, format, sampler, sync or presentation change).
 */
