/*
 * crgpu_vertex_index_bind_draft.h - vertex and index buffers bound by
 * buffer, byte offset and size, with the index width stated (card A84).
 *
 * DRAFT, 2026-12-02, for the user's approval (card S97). Not built.
 * Not compilable: it names types crgpu.h and crcore.h declare. Every
 * declaration below is marked [ADDED], [CHANGED] or [REMOVED]; nothing
 * unmarked changes. Once approved it is the contract; where building finds
 * it wrong or incomplete, a card says so and this file is not edited to
 * match.
 *
 * Shape decided 2026-12-02 with the user (card A84, a; then "buffer +
 * offset" over "view + offset" and over new calls beside the old ones).
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * break below is listed against the ABI snapshot (./check.sh --update-abi
 * carrottus).
 *
 * Written on Fedora 43 (AMD Radeon RX 7800 XT, RADV) against
 * include/crgpu.h (crgpu_buffer_view_desc 2336, crgpu_buffer_view_create()
 * 2385, CRGPU_BUFFER_USAGE_VERTEX and _INDEX 2139 and 2145,
 * crgpu_vertex_binding_desc 5413, crgpu_command_list_set_vertex_buffers()
 * 6351, crgpu_command_list_set_index_buffer() 6363, the acceleration
 * structure geometry's index_format 6946) and the three backends' binds:
 * crgpuvulkancommand.c 346 to 390, crgpud3d12command.cpp 320 to 350,
 * crgpumetalcommand.m 640 to 690 and its indexed draws (798, 867, 1223).
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * 1. A bind needs a view, and a view is an object. Both calls take
 *    crgpu_buffer_view handles, so a caller that suballocates one buffer
 *    into many spans (a per-frame transient ring, a mesh pool) needs a
 *    view per (buffer, offset, stride) it binds, and creates one, an
 *    allocation, whenever a span falls at an offset it hasn't seen. Found
 *    by a caller's no-allocation test on RADV, 2026-12-01: views created
 *    inside a frame every run in Release (card A84). Keeping more views
 *    only makes it rarer.
 *
 * 2. No API underneath binds a view. Each takes a buffer and an offset:
 *      - Vulkan: vkCmdBindVertexBuffers2 (core in 1.3, which Carrottus
 *        requires): buffers, offsets, sizes (strides only under dynamic
 *        state; otherwise the pipeline's); vkCmdBindIndexBuffer: buffer,
 *        offset, VkIndexType.
 *      - D3D12: D3D12_VERTEX_BUFFER_VIEW {BufferLocation (a GPU address),
 *        SizeInBytes, StrideInBytes} and D3D12_INDEX_BUFFER_VIEW
 *        {BufferLocation, SizeInBytes, Format}: plain structs filled per
 *        bind, not objects.
 *      - Metal: setVertexBuffer:offset:atIndex: (and setVertexBufferOffset:
 *        for the same buffer); the index buffer, its offset and its type
 *        are arguments of the indexed draw.
 *      - WebGPU, as industry practice: setVertexBuffer(slot, buffer,
 *        offset, size) and setIndexBuffer(buffer, format, offset, size);
 *        the stride is the pipeline's.
 *    Carrottus is a translation layer: the view is an object of its own
 *    between the caller and what every platform takes directly.
 *
 * 3. The index width is guessed. set_index_buffer reads the view's stride:
 *    2 is 16-bit, anything else 32-bit (crgpuvulkancommand.c 382), so a
 *    stride of 0 or 8 silently binds 32-bit indices. Carrottus makes no
 *    hidden choice for its caller: the width is stated, as the acceleration
 *    structure geometry already states it (index_format, a CRGPU_FORMAT,
 *    crgpu.h 6946).
 *
 * ---------------------------------------------------------------------------
 * The shape
 * ---------------------------------------------------------------------------
 */

/* [ADDED] One vertex buffer slot's binding: a range of a buffer. Its
 * stride is the bound graphics pipeline's for that slot
 * (crgpu_vertex_binding_desc::stride), as on Vulkan, Metal and WebGPU.
 *
 * Why it earns its place: the array element of the vertex bind, the three
 * values every API takes per slot (Q2: the stride is not here). Frozen, as
 * the pipeline desc's array elements are: no CR_STRUCT_BASE.
 */
/* Frozen: an array element of crgpu_command_list_set_vertex_buffers(). It never changes; a new need gets a new type. */
typedef struct crgpu_vertex_buffer_binding {
	/** The buffer, created with CRGPU_BUFFER_USAGE_VERTEX. Not NULL. */
	crgpu_buffer buffer;
	/** Byte offset of the slot's first vertex in `buffer`. No alignment
	 * beyond each attribute's own (Q4). */
	uint64_t offset;
	/** Bytes from `offset` the slot may read. Not 0 (Q1); `offset + size`
	 * at most the buffer's size. */
	uint64_t size;
} crgpu_vertex_buffer_binding;

/**
 * [CHANGED] Binds ranges of buffers to consecutive vertex buffer slots.
 *
 * Was: (cmd, start_slot, view_count, crgpu_buffer_view *buffer_views).
 * Now each slot takes a buffer, an offset and a size; the array is const
 * (which card S96's draft asked of the old signature, so S96 drops this
 * call from its list).
 *
 * The bindings stay bound for later draws in the list until replaced,
 * across pipeline binds. Each slot's stride is that of the graphics
 * pipeline bound when a draw is recorded: on D3D12, whose view takes a
 * stride, the backend fills the slots' views when the next draw is recorded
 * from the pipeline then bound (Q2), so the order of the two binds doesn't
 * matter, on every backend.
 *
 * Nothing is recorded, and the message callback names why in Debug (Q3),
 * when: `cmd` is NULL; `bindings` is NULL or `binding_count` is 0;
 * `start_slot + binding_count` is past the device's vertex buffer slots;
 * a binding's buffer is NULL, wasn't created with
 * CRGPU_BUFFER_USAGE_VERTEX, or has `size` 0 or `offset + size` past its
 * end.
 *
 * @param[in] cmd           Command list being recorded.
 * @param[in] start_slot    First vertex buffer slot to set.
 * @param[in] binding_count Number of elements in `bindings`.
 * @param[in] bindings      One binding per slot from `start_slot`.
 */
void crgpu_command_list_set_vertex_buffers(
    crgpu_command_list cmd,
    uint32_t start_slot,
    uint32_t binding_count,
    const crgpu_vertex_buffer_binding *bindings);

/**
 * [CHANGED] Binds the index buffer indexed draws read: a range of a buffer
 * and the indices' width.
 *
 * Was: (cmd, crgpu_buffer_view buffer_view), the width read from the
 * view's stride.
 *
 * Stays bound for later indexed draws in the list until replaced. Indexed
 * draws (direct and indirect) read their first index relative to `offset`.
 *
 * Nothing is recorded, and the message callback names why in Debug (Q3),
 * when: `cmd` or `buffer` is NULL; `buffer` wasn't created with
 * CRGPU_BUFFER_USAGE_INDEX; `format` is not CRGPU_FORMAT_R16_UINT or
 * CRGPU_FORMAT_R32_UINT; `offset` is not a multiple of the index size (2
 * or 4; Q4); `size` is 0 or `offset + size` is past the buffer's end.
 *
 * @param[in] cmd    Command list being recorded.
 * @param[in] buffer Buffer holding the indices.
 * @param[in] offset Byte offset of the first index.
 * @param[in] size   Bytes from `offset` indexed draws may read. Not 0.
 * @param[in] format CRGPU_FORMAT_R16_UINT or CRGPU_FORMAT_R32_UINT.
 */
void crgpu_command_list_set_index_buffer(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    CRGPU_FORMAT format);

/*
 * Unchanged: crgpu_buffer_view and crgpu_buffer_view_desc stay, for what
 * still takes a view (descriptors' texel and structured buffers). Their
 * docs stop saying "vertex inputs": crgpu_buffer_view_desc::stride's
 * comment loses its vertex example. On D3D12 a view no longer builds a
 * D3D12_VERTEX_BUFFER_VIEW or _INDEX_BUFFER_VIEW at creation.
 *
 * ---------------------------------------------------------------------------
 * The backends
 * ---------------------------------------------------------------------------
 *
 * - Vulkan: vkCmdBindVertexBuffers2 with the sizes (strides NULL: the
 *   pipeline's); vkCmdBindIndexBuffer with VK_INDEX_TYPE_UINT16 or _UINT32
 *   (its size checked by Carrottus only: vkCmdBindIndexBuffer2 is
 *   VK_KHR_maintenance5, not core 1.3). The arrays from the command list's
 *   scratch, as today: no allocation.
 * - D3D12: the slots kept on the command list (buffer address + offset,
 *   size) with a dirty mask; at each draw, direct or indirect, the dirty
 *   slots' D3D12_VERTEX_BUFFER_VIEWs are filled with the bound pipeline's
 *   strides and set by one IASetVertexBuffers, and again when a pipeline
 *   with other strides is bound. The index buffer: a
 *   D3D12_INDEX_BUFFER_VIEW at once (address + offset, size, DXGI_FORMAT_
 *   R16_UINT or _R32_UINT).
 * - Metal: setVertexBuffer:offset:atIndex: (setVertexBufferOffset: when
 *   the slot's buffer is unchanged, as today); the index buffer, offset and
 *   type kept and passed to each indexed draw, as today from the view.
 *
 * ---------------------------------------------------------------------------
 * ABI breaks (listed by ./check.sh abi)
 * ---------------------------------------------------------------------------
 *
 * - crgpu_command_list_set_vertex_buffers: its fourth parameter's type,
 *   crgpu_buffer_view * to const crgpu_vertex_buffer_binding *.
 * - crgpu_command_list_set_index_buffer: two parameters to five.
 * - crgpu_vertex_buffer_binding: added (24 bytes).
 * Every caller in the workspace moves in the same change (one renderer's
 * two calls, sixteen samples, a legacy app's two files), Carrottus' own
 * tests likewise.
 *
 * ---------------------------------------------------------------------------
 * Tests (crgpu_objects_test, on every backend, under validation)
 * ---------------------------------------------------------------------------
 *
 * - Two draws from one vertex buffer at two offsets, with no view, read
 *   back: each draws its own span.
 * - Indexed draws with 16- and 32-bit indices at non-zero offsets, direct
 *   and indirect, read back.
 * - The binds before and after the pipeline's, and two pipelines of
 *   different strides over the same bound buffers: each draw reads with
 *   its pipeline's stride (D3D12's deferred fill).
 * - Each "nothing is recorded" case above: the list stays valid, the draw
 *   after it draws nothing from the refused binding, Debug's message names
 *   the check.
 * - cr_noalloc_tests: binding a new offset every frame allocates nothing.
 *
 * ---------------------------------------------------------------------------
 * Questions (recommendation first)
 * ---------------------------------------------------------------------------
 *
 * Q1. Size. (a) Required, not 0: the caller states the range, as D3D12
 *     needs and Carrottus checks. (b) 0 for "the rest of the buffer", as
 *     WebGPU's default: a hidden choice. Recommended (a).
 * Q2. The vertex stride. (a) The pipeline's, for every backend, D3D12
 *     filling its views at the draw: one source of the stride, as Vulkan,
 *     Metal and WebGPU have it. (b) A stride in each binding, which must
 *     match the pipeline's: a second place to get it wrong, checked only
 *     against the next draw anyway. Recommended (a).
 * Q3. A refused bind. (a) The call stays void, records nothing, and Debug
 *     reports it through the message callback, as the draw checks' draft
 *     does for draws. (b) A CR_RESULT on a per-command call, which no
 *     other recording call returns. Recommended (a).
 * Q4. Offsets' alignment. (a) Index offsets a multiple of the index size
 *     (Vulkan's VUID-vkCmdBindIndexBuffer-offset-08783, D3D12's and
 *     Metal's documented rule); vertex offsets unchecked beyond what the
 *     attributes' formats need. To confirm on the Mac before approval:
 *     Metal's documented alignment for vertex buffer offsets (a multiple
 *     of 4 for some formats on macOS); if it has one, it is checked on
 *     every backend so the rule is one, not Metal's alone. Recommended
 *     (a), with that confirmation.
 * Q5. Views' D3D12 vertex and index structs. (a) Removed from view
 *     creation, since nothing binds them. (b) Kept for later use.
 *     Recommended (a): nothing reads them.
 *
 * Video: n/a (vertex and index input only).
 */
