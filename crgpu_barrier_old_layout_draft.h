/*
 * crgpu_barrier_old_layout_draft.h - Carrottus GPU: every backend takes an
 * image barrier's old layout from the caller; D3D12's image barriers move to
 * enhanced barriers and its layout tracking is removed (card S108, decided
 * 2026-12-16 with the user: a).
 *
 * DRAFT, not approved. Not built, not in any target.
 *   Version 1: the first. Version 2, lens 1 (D3D12's enhanced barrier rules);
 *   3, lens 2 (the tracking's every reader); 4, lens 3 (the tests, and the whole);
 *   5, lens 4 (Vulkan and Metal, and the whole: the early stop met).
 *   Findings: the workspace's prompts/owed_drafts_05_s108_record.md.
 * No declaration, type or value changes: text in crgpu.h and
 * crgpu_d3d12_natives.h, and D3D12's backend; no version raise (carrottus
 * 0.7.0, untagged, card X2).
 *
 * Written against include/crgpu.h, include/crgpu_d3d12_natives.h and
 * include/crcore.h as read on 2026-12-16 (carrottus 0.7.0, untagged; commit
 * e9a0ffd with the working tree's uncommitted S78 comment on
 * crgpu_rendering_begin_desc, which this draft doesn't touch), D3D12's
 * backend (src/gpu/backends/d3d12/: crgpud3d12.hpp, crgpud3d12renderpass.cpp,
 * crgpud3d12command.cpp, crgpud3d12image.cpp, crgpud3d12heap.cpp,
 * crgpud3d12swapchain.cpp, crgpud3d12context.cpp, crgpud3d12raytracing.cpp),
 * Vulkan's barriers (src/gpu/backends/vulkan/crgpuvulkanrenderpass.c,
 * crgpuvulkancommand.c), Metal's (src/gpu/backends/metal/
 * crgpumetalrenderpass.m) and abi.txt; the APIs' own documentation as listed
 * under "What was compared".
 *
 * Every item below is marked [ADDED], [CHANGED] or [REMOVED]; nothing
 * unmarked changes. Every public item is [CHANGED] text on a declaration
 * the headers already make, so each is a comment here (the form of
 * drafts/built/crnet_http_address_policy_draft.h, lines 25 to 39: a
 * [CHANGED] declaration the header already makes isn't repeated); the
 * backend's items are the design the build follows. The file compiles
 * after crgpu.h, with
 *   clang/gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang/g++ -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * with -DCRGPU_COMPILE_VULKAN_API=1 -DCARROTTUS_PLATFORM_LINUX=1, with
 * -DCRGPU_COMPILE_D3D12_API=1 -DCARROTTUS_PLATFORM_WIN32=1, and with
 * -DCRGPU_COMPILE_METAL_API=1 -DCARROTTUS_PLATFORM_APPLE=1 (a stub
 * TargetConditionals.h). crgpu_d3d12_natives.h needs <d3d12.h>, absent
 * here: left out, "Not verified yet".
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * crgpu.h says an image barrier's `old_layout` is "the layout the image is
 * in, or CRGPU_IMAGE_LAYOUT_UNDEFINED to say its contents need not be
 * kept". Vulkan's backend takes it as given. D3D12's ignores it
 * (`(void)old_layout`, crgpud3d12renderpass.cpp) and names as the state
 * before the state it tracked for the image (`_current_state`, or
 * `_subresource_states` once part of it moved), moved as each barrier is
 * recorded. A recording is not an execution: a list recorded and dropped
 * without a submit (legal since card S53; crgpu_objects_test's
 * begun_again_without_submit()), or lists submitted in another order than
 * they were recorded in, leave the tracked state wrong, and the next
 * barrier names a state the image isn't in: the debug layer's [527]
 * (BEFORE_AFTER_MISMATCH) and [538], four a run of crgpu_objects_test and
 * 16 to 23 a run of a caller's GPU tests, on the Iris Xe, the RTX A2000
 * and WARP (the workspace's DECISIONS.md, card S108, and the port pass it
 * names). The tracking also misses what crgpu_command_list_pipeline_barrier()
 * does to an image (its image entries name the caller's state_before and
 * never move the tracked state), so a caller mixing the two calls on one
 * image already gets a wrong state before on D3D12.
 *
 * D3D12's legacy barriers (ResourceBarrier) can't take the caller's word
 * for UNDEFINED: a transition names a real state before, and there is no
 * "whatever it is" state. Enhanced barriers
 * (ID3D12GraphicsCommandList7::Barrier) can: a texture barrier names its
 * LayoutBefore, and D3D12_BARRIER_LAYOUT_UNDEFINED with
 * D3D12_TEXTURE_BARRIER_FLAG_DISCARD says exactly what
 * CRGPU_IMAGE_LAYOUT_UNDEFINED says. So the card's (a): every image barrier
 * D3D12's backend records becomes an enhanced texture barrier translated
 * from the caller's layouts (or states) as Vulkan's backend translates
 * them, and the tracking is deleted, not repaired. (b), legacy states from
 * old_layout with UNDEFINED resolved from the tracking, leaves UNDEFINED
 * (the case S53's test hits) as wrong as today; (c), states resolved at
 * submit, adds state per queue and a barrier list per submission, and is
 * kept only for an adapter without enhanced barriers, drafted then.
 *
 * Signatures don't change. The header changes in text only: the rule
 * Vulkan already relies on and D3D12 will, that the layout a barrier names
 * as old is the layout the image is in *when the barrier executes* (in the
 * order the queue runs the lists), is written for the caller, once.
 *
 * ---------------------------------------------------------------------------
 * The header's text (crgpu.h)
 * ---------------------------------------------------------------------------
 *
 * [CHANGED] CRGPU_IMAGE_LAYOUT_UNDEFINED's comment. Was:
 *   "No layout: what a new image is in. As the old layout of a barrier, it
 *   says the image's contents need not be kept."
 * Now:
 *   "No layout: what a new image is in. As the old layout of a barrier, it
 *   says the contents of what the barrier moves need not be kept: after the
 *   barrier they are undefined, whatever layout they were in. Never a new
 *   layout."
 * Why: D3D12's discard makes "need not be kept" a real loss on every
 * backend that has one; a caller reading "need not" as "may" kept pixels it
 * now loses. "Never a new layout" is what Vulkan already requires
 * (VUID-VkImageMemoryBarrier-newLayout-01198) and no backend states.
 *
 * [CHANGED] crgpu_command_list_image_barrier()'s second rule. Was:
 *   "- `old_layout` is the layout the image is in, or
 *     CRGPU_IMAGE_LAYOUT_UNDEFINED to say its contents need not be kept."
 * Now:
 *   "- `old_layout` is the layout the image is in when the barrier
 *     executes, or CRGPU_IMAGE_LAYOUT_UNDEFINED to say its contents need
 *     not be kept. That is the layout the barrier before it left it in, in
 *     the order the GPU runs them: recording order within a list, the
 *     lists' order within a submission, the submissions' order on the
 *     queue, and across queues the order the caller's semaphores and
 *     fences make. A list recorded and never submitted moves nothing. Every
 *     backend takes `old_layout` as given and keeps no layout of its own;
 *     a barrier naming a layout the image isn't in (other than UNDEFINED)
 *     is undefined, not corrected."
 * Why: the rule each backend now keeps, D3D12's included, written where
 * the caller reads it; "not corrected" because D3D12's backend corrected it
 * until now, wrongly whenever a recording and its execution disagreed.
 * "Undefined" is the API's own word for a wrong LayoutBefore (D3D12's
 * debug layer and Vulkan's validation report it where they can see it).
 *
 * [CHANGED] crgpu_command_list_image_barrier_view()'s brief gains:
 *   "The three rules of crgpu_command_list_image_barrier() hold."
 * [CHANGED] crgpu_command_list_image_barrier_subresource()'s
 * `old_layout` @param. Was: "Layout the range is in now." Now: "Layout
 * every subresource in the range is in when the barrier executes (see
 * crgpu_command_list_image_barrier()), or CRGPU_IMAGE_LAYOUT_UNDEFINED."
 * Why: "now" meant the recording's now, which is the bug's own reading.
 * [CHANGED] The same @param of the other two calls: "Layout the image is
 * in when the barrier executes, or CRGPU_IMAGE_LAYOUT_UNDEFINED."
 *
 * [CHANGED] crgpu_image_barrier's brief gains:
 *   "`state_before` is the state the image is in when the barrier
 *   executes, as crgpu_command_list_image_barrier()'s `old_layout` is. An
 *   image's state and its layout are one: an image moved to a state here
 *   is in that state's layout for the next image barrier, and an image in
 *   one of the layouts named here is in its state.
 *   CRGPU_RESOURCE_STATE_RENDER_TARGET is
 *   CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; DEPTH_WRITE,
 *   DEPTH_STENCIL_ATTACHMENT_OPTIMAL; DEPTH_READ, DEPTH_STENCIL_READ_ONLY;
 *   SHADER_RESOURCE, SHADER_READ_ONLY; UNORDERED_ACCESS, GENERAL;
 *   COPY_SOURCE, TRANSFER_SRC; COPY_DEST, TRANSFER_DST; PRESENT,
 *   PRESENT_SRC. COMMON, or any state not named here, as `state_before`
 *   is UNDEFINED (the image's contents need not be kept); neither is ever
 *   a `state_after`, and an entry from one to itself is not the equal
 *   states' "does nothing" but outside the contract."
 * Why: the two calls move the same images (a caller's tests mix them on
 * one depth image), and Vulkan's backend has always read states this way
 * (crgpu_vk___resource_state_to_image_layout(), crgpuvulkancommand.c);
 * D3D12's must now read them the same way, so the correspondence is the
 * caller's rule, not one backend's table. COMMON is Vulkan's UNDEFINED
 * already; as a state after it would be VK_IMAGE_LAYOUT_UNDEFINED, which
 * Vulkan forbids.
 *
 * [CHANGED] crgpu_image_create()'s first-use rule keeps its words; its
 * D3D12 reason becomes "(D3D12 requires a render target or depth/stencil
 * resource whose memory isn't zeroed to be initialized by a clear, a full
 * copy or a discard, which a barrier from UNDEFINED records on a direct
 * or compute list, before any
 * other use.)" Whether the rule can relax now is outside S108's scope.
 * carrottus/CLAUDE.md's heap line ("without a discard command") changes
 * with the build.
 *
 * Not changed, and why:
 * - The GENERAL to GENERAL rule and "any other two equal layouts do
 *   nothing": kept; D3D12's ordering barrier becomes the enhanced
 *   UNORDERED_ACCESS to UNORDERED_ACCESS barrier below.
 * - crgpu_rendering_resolve_desc's rules: its resolve view is already in
 *   the attachment's layout when the pass begins, so D3D12's resolve reads
 *   that layout instead of the tracking.
 *
 * [CHANGED] D3D12's "Maps to" text, legacy states made layouts:
 * CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY's "D3D12_RESOURCE_STATE_
 * DEPTH_READ with PIXEL_SHADER_RESOURCE and NON_PIXEL_SHADER_RESOURCE"
 * becomes "D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ"; the two mixed
 * layouts' plane states become that layout and DEPTH_STENCIL_WRITE;
 * CRGPU_RESOURCE_STATE_DEPTH_READ's the same; pipeline_barrier's "Maps
 * to" says images by ID3D12GraphicsCommandList7::Barrier (a texture
 * barrier; the UAV barrier as UNORDERED_ACCESS to UNORDERED_ACCESS),
 * buffers by ResourceBarrier as now; crgpu_rendering_resolve_desc's
 * "moved to D3D12_RESOURCE_STATE_RESOLVE_DEST" becomes
 * "D3D12_BARRIER_LAYOUT_RESOLVE_DEST". Why: D3D12's DEPTH_STENCIL_READ
 * layout can't be sampled; the rest would be false after the build.
 * - The buffer rules (crgpu_buffer_barrier): buffers have no layout and
 *   their barriers stay legacy on D3D12 here (card S109 decides theirs).
 *
 * [CHANGED], proposed by Q3 (the card names no interim), the build
 * waiting on its answer: crgpu_adapter_enumerate()'s listing rule. Was: "D3D12: a
 * device of feature level 12_0 can be created on it". Now: "D3D12: a
 * device of feature level 12_0 can be created on it, and it supports
 * enhanced barriers (`D3D12_FEATURE_DATA_D3D12_OPTIONS12::
 * EnhancedBarriersSupported`)".
 * Why: the interim for an adapter without them, until the card's (c) is
 * drafted for one (only if a Windows pass finds one: Q3). Listing what a
 * device can't be made on fully is how the backend already treats an
 * adapter below 12_0 (crgpu_d3d12___read_adapter_facts()); a device that
 * records barriers no driver of its adapter takes would be worse.
 *
 * [CHANGED] crgpu_d3d12_natives.h, crgpu_get_d3d12_image()'s brief gains:
 *   "Carrottus GPU moves images with enhanced barriers
 *   (ID3D12GraphicsCommandList7::Barrier) and D3D12 layouts only, never a
 *   legacy ResourceBarrier, and keeps no record of its layout. A caller
 *   moving it through crgpu_get_d3d12_graphics_command_list() does the
 *   same, and leaves it, before Carrottus GPU's next barrier of it, in the
 *   D3D12 layout that barrier's `old_layout` translates to."
 * Why: the tracking's old comment said a native barrier would desync it;
 * with no tracking the escape hatch is safe on one condition, which is the
 * caller's to know (the D3D12 specification's advice against mixing legacy
 * and enhanced barriers on one subresource, not a Carrottus rule; buffers
 * stay legacy). Not in abi.txt (the natives header isn't
 * snapshot); text only.
 *
 * ---------------------------------------------------------------------------
 * D3D12's backend (written, not compiled: card X64; built at a Windows
 * pass at the user's call, X65)
 * ---------------------------------------------------------------------------
 *
 * Every file is under src/gpu/backends/d3d12/ (the prompt's
 * "src/gpu/d3d12/" is this folder).
 *
 * The translation, one table in crgpud3d12renderpass.cpp, for a list of
 * each type (D3D12's queue-type layout tables; a list's queue is its
 * allocator's type). Each row is the D3D12 layout, its access, its sync:
 *
 *   CRGPU layout               DIRECT list                 COMPUTE list        COPY list
 *   UNDEFINED (old only)       UNDEFINED, NO_ACCESS, (a)   the same            COMMON, NO_ACCESS,
 *                                                                              ALL, no DISCARD (e)
 *   GENERAL, storage image     UNORDERED_ACCESS, UA,       UNORDERED_ACCESS,   (b)
 *                              ALL_SHADING                 UA, COMPUTE_SHADING
 *   GENERAL, any other image   COMMON, (c), ALL            the same            COMMON, COPY_SOURCE |
 *                                                                              COPY_DEST, COPY
 *   COLOR_ATTACHMENT_OPTIMAL   RENDER_TARGET, RT,          (b)                 (b)
 *                              RENDER_TARGET
 *   DEPTH_STENCIL_ATTACHMENT_  DEPTH_STENCIL_WRITE, DS     (b)                 (b)
 *   OPTIMAL                    WRITE | DS READ, DEPTH_STENCIL
 *   SHADER_READ_ONLY           SHADER_RESOURCE, SR,        SHADER_RESOURCE,    (b)
 *                              ALL_SHADING                 SR, COMPUTE_SHADING
 *   TRANSFER_SRC               COMMON, COPY_SOURCE, COPY   the same            the same (f)
 *   TRANSFER_DST               COMMON, COPY_DEST, COPY     the same            the same (f)
 *   PRESENT_SRC                COMMON (D3D12's PRESENT     (b)                 (b)
 *                              alias), (d)
 *   DEPTH_STENCIL_READ_ONLY    DIRECT_QUEUE_GENERIC_READ,  (b)                 (b)
 *                              DS READ | SR,
 *                              DEPTH_STENCIL | ALL_SHADING
 *   DEPTH_READ_ONLY_STENCIL_   plane 0 as DEPTH_STENCIL_READ_ONLY, plane 1 as  (b)
 *   ATTACHMENT                 DEPTH_STENCIL_ATTACHMENT_OPTIMAL: two barriers
 *   DEPTH_ATTACHMENT_STENCIL_  the reverse                                     (b)
 *   READ_ONLY
 *
 *   (a) SyncBefore ALL: a wait with no flush. The spec: a barrier's
 *       SyncBefore "must ... fully-contain" the SyncAfter of the barrier
 *       before it on that subresource in the same ExecuteCommandLists, and
 *       UNDEFINED says nothing of which that was (Vulkan's backend chains
 *       its source stage to the destination's, a hazard: Q6). AccessBefore NO_ACCESS, which the
 *       spec requires with LayoutBefore UNDEFINED; Flags
 *       D3D12_TEXTURE_BARRIER_FLAG_DISCARD (allowed only with UNDEFINED
 *       before; it initialises a render target's, depth's or storage
 *       image's compression metadata, which a transition out of UNDEFINED
 *       without it leaves undefined).
 *   (b) A layout no list of this type can hold (D3D12's queue-type
 *       tables: a copy queue holds COMMON alone; a compute queue no render
 *       target, depth or present layout). Nothing is recorded: D3D12
 *       removes a list that records it. Vulkan's rule differs; Q2.
 *   (c) SHADER_RESOURCE | COPY_SOURCE | COPY_DEST: the accesses COMMON
 *       allows without a barrier, all of which a barrier out of it must
 *       wait for. ACCESS_COMMON is not used (the spec: "avoid ... as
 *       AccessBefore").
 *   (d) As old: AccessBefore NO_ACCESS, SyncBefore ALL (contains (d)'s
 *       own SyncAfter, as (a) says why). As new: SyncAfter ALL with
 *       AccessAfter NO_ACCESS, not NONE: NONE forbids any later barrier or
 *       access in the same ExecuteCommandLists, which crgpu allows.
 *   (e) A copy queue makes no layout transition (the spec, "Copy
 *       Queues"): every image on it is COMMON, so out of UNDEFINED is
 *       COMMON to COMMON, and no copy-list barrier carries DISCARD.
 *   (f) COMMON on every list type, not COPY_SOURCE or COPY_DEST: a copy
 *       queue holds COMMON alone, so an image moved to TRANSFER_DST on a
 *       copy list and then from TRANSFER_DST on a direct list (which the
 *       header allows, and today's legacy states keep) names its real
 *       layout only if both are COMMON. The cost, a possible decompression
 *       of a compressed texture moved to a copy layout, is measured at the
 *       pass. TRANSFER_SRC to TRANSFER_DST is then a COMMON to COMMON
 *       barrier, ordering the copies.
 *
 * Each call records one group of one D3D12_TEXTURE_BARRIER (two for a
 * mixed depth layout): Subresources the moved range (the view call's:
 * the parent image whole, as Vulkan's and the header's) (IndexOrFirstMipLevel the first mip, NumMipLevels, FirstArraySlice,
 * NumArraySlices, FirstPlane 0, NumPlanes the format's: 2 for a depth and
 * stencil format, plane 0 depth and plane 1 stencil, as D3D12's planar
 * depth formats number them), Flags DISCARD only out of UNDEFINED. A mixed
 * depth layout's are plane 0 and plane 1, each with its plane's row.
 * Recorded with one ID3D12GraphicsCommandList7::Barrier(1, &group),
 * the group D3D12_BARRIER_TYPE_TEXTURE (the list is already an
 * ID3D12GraphicsCommandList10, crgpud3d12.hpp).
 *
 * Equal layouts: GENERAL to GENERAL of a storage image is the ordering
 * barrier, UNORDERED_ACCESS to UNORDERED_ACCESS with access UA to UA and
 * the row's sync both sides (the spec's UAV barrier); any other two equal
 * CRGPU layouts record nothing, as now. Two different CRGPU layouts that
 * translate to one D3D12 layout (TRANSFER_SRC to TRANSFER_DST on a copy
 * list, both COMMON) record the barrier anyway, LayoutBefore equal to
 * LayoutAfter: it still orders the accesses.
 *
 * Per file:
 * - crgpud3d12.hpp: [REMOVED] crgpu_image_d3d12::_current_state and
 *   _subresource_states with their comments, and
 *   crgpu_d3d12_get_initial_image_state(); the resolve record's
 *   src_state and dst_state become D3D12_BARRIER_LAYOUTs (src_layout,
 *   dst_layout); [ADDED] crgpu_command_list_d3d12::_scratch_texture_barriers
 *   (eq::array<D3D12_TEXTURE_BARRIER>, on the device's _eq_allocator, made
 *   with the list as _scratch_barriers is), for
 *   crgpu_command_list_pipeline_barrier()'s image entries only. The image
 *   record shrinks by a state and an array header.
 * - crgpud3d12renderpass.cpp: [REMOVED] crgpu_d3d12_layout_to_state(),
 *   crgpu_d3d12_image_layout_state(), crgpu_d3d12_image_plane_state(),
 *   crgpu_d3d12_transition(), crgpu_d3d12_track_subresources(),
 *   crgpu_d3d12_untrack_if_uniform(), crgpu_d3d12_move_subresources(),
 *   crgpu_d3d12_uav_barrier() and the "before state always comes from
 *   _current_state" comment; [ADDED] the table above as one function
 *   (layout, plane, list type, image's storage usage) -> {layout, access,
 *   sync, recordable}, and one that fills a D3D12_TEXTURE_BARRIER for a
 *   range from the old and new CRGPU layouts. The three calls read
 *   `old_layout` (no more `(void)old_layout`); the subresource call keeps
 *   its range checks, records nothing for a mip or layer count of 0 (as
 *   today: D3D12 reads NumMipLevels 0 as "IndexOrFirstMipLevel is a
 *   subresource index", another subresource; Q4), and builds one or two
 *   barriers on the stack, so
 *   none of the three allocates any more, and its out-of-memory path goes.
 *   The resolves: begin_rendering moves each destination from the layout
 *   crgpu_rendering_resolve_desc promises (RENDER_TARGET, or
 *   DEPTH_STENCIL_WRITE for depth) to RESOLVE_DEST, subresource
 *   dstIndex's mip, layer and plane 0, and end_rendering back; without a
 *   render pass the source from RENDER_TARGET or DEPTH_STENCIL_WRITE to
 *   RESOLVE_SOURCE and back; each sync RESOLVE on the resolve side and
 *   the attachment's on the other, as enhanced texture barriers
 *   (crgpu_d3d12_image_plane_state() and the tracked dst_state reads go).
 *   The pass's own begin and end record no barrier, as now.
 * - crgpud3d12command.cpp: crgpu_command_list_pipeline_barrier()'s image
 *   entries become enhanced texture barriers through the same table,
 *   each state read as its layout (crgpu_image_barrier's new text; COMMON
 *   before as UNDEFINED with DISCARD; COMMON, VERTEX_BUFFER, INDEX_BUFFER,
 *   INDIRECT_ARGUMENT and the three acceleration structure states after
 *   record nothing for an image, as they name no layout), both arrays
 *   reserved before either is recorded (out of memory: nothing, as now);
 *   the image UAV barrier becomes the enhanced one. Buffer entries stay
 *   legacy ResourceBarrier (D3D12's interop allows both in one list; the
 *   resources differ). The list's creation makes
 *   _scratch_texture_barriers.
 * - crgpud3d12image.cpp and crgpud3d12heap.cpp: images are created with
 *   ID3D12Device10::CreateCommittedResource3 and CreatePlacedResource2,
 *   InitialLayout D3D12_BARRIER_LAYOUT_COMMON, no castable formats, the
 *   desc as a D3D12_RESOURCE_DESC1 (SamplerFeedbackMipRegion zero), the
 *   optimized clear value as now; [REMOVED] the _current_state and
 *   _subresource_states set-up. Why COMMON, not UNDEFINED: the spec names
 *   UNDEFINED as InitialLayout for buffers only, and a legacy initial
 *   state would put a texture in a LEGACY_* layout that the spec advises
 *   against barriering with enhanced barriers; COMMON is valid for every
 *   texture and still allows copies and sampling with no barrier; the
 *   caller's first barrier is from UNDEFINED anyway (crgpu.h: "what a new
 *   image is in"). Placement is sized with GetResourceAllocationInfo3 over
 *   the same D3D12_RESOURCE_DESC1 (heap.cpp's GetResourceAllocationInfo
 *   today), and image.cpp's failure printf loses the initial state. The device is an ID3D12Device14
 *   already.
 * - crgpud3d12swapchain.cpp: [REMOVED] each back buffer's _current_state
 *   and _subresource_states set-up; back buffers are COMMON (D3D12's
 *   PRESENT), which present requires.
 * - crgpud3d12context.cpp: crgpu_d3d12___read_adapter_facts() reads
 *   D3D12_FEATURE_D3D12_OPTIONS12 on the probe and returns false (the
 *   adapter not listed) when the read fails or EnhancedBarriersSupported is
 *   FALSE; crgpu_device_create() needs no check of its own, since it takes
 *   only a listed adapter.
 * - crgpud3d12native.cpp, raytracing.cpp, buffer.cpp, descriptors.cpp,
 *   query.cpp, sync.cpp, shader.cpp: unchanged (no image state; the
 *   raytracing UAV barriers are on buffers and stay legacy).
 * - The resolves' barriers go through cmd->_d3d_cmd_list (List10), not
 *   the ID3D12GraphicsCommandList4 pointer renderpass.cpp holds there,
 *   which has no Barrier().
 * - crgpu_d3d12___state_on_list() (crgpud3d12.hpp) stays, for buffers; its
 *   comment loses "the tracked state an image keeps included".
 *
 * Cost: per barrier call, the table's lookups and one Barrier call, no
 * allocation for the three layout calls (the subresource call allocated
 * a scratch array before); pipeline_barrier as before. Narrower sync than
 * a legacy transition's implied all-stages wait where the table names one
 * (CONVENTIONS.md, "The GPU's own costs": each barrier no wider than its
 * next use); out of UNDEFINED and PRESENT_SRC a full wait, no flush (a).
 * The generic SHADER_RESOURCE and COMMON layouts, not the spec's
 * recommended DIRECT_QUEUE_* ones: those can't cross to a compute list. Not measured: nothing builds here; the Windows pass times
 * a caller's frame against today's.
 *
 * Vulkan and Metal: unchanged. Vulkan's backend already takes `old_layout`
 * and `state_before` as given (crgpuvulkanrenderpass.c,
 * crgpuvulkancommand.c), and its state-to-layout table is the one the new
 * crgpu_image_barrier text states. Metal records no barriers and has no
 * layouts. Neither keeps an image layout of its own. One difference stays:
 * Vulkan's three layout calls record a barrier between equal layouts too,
 * where the header says one does nothing (card S109's ground; its
 * COPY to COPY ordering then joins the D3D12 table's equal rows).
 *
 * ---------------------------------------------------------------------------
 * Open questions (the record's "For the user")
 * ---------------------------------------------------------------------------
 *
 * Q1. An image used on two queue types: on D3D12, (f) keeps the
 *     TRANSFER layouts and GENERAL and SHADER_READ_ONLY the same on every
 *     list type; Vulkan's exclusive images change queue family only by an
 *     ownership transfer, which Carrottus never records, so the cross-queue
 *     rule is Vulkan's gap, not this draft's. Recommended: a card of its own
 *     (with queues and video, kept open here).
 * Q2. A layout a list's type can't hold ((b) above): nothing recorded on
 *     D3D12, recorded on Vulkan. Recommended: a header rule (a compute list
 *     moves images between UNDEFINED, GENERAL, SHADER_READ_ONLY and the two
 *     TRANSFER layouts only; a copy list between UNDEFINED and the TRANSFER
 *     layouts), written with Q1's card.
 * Q3. An adapter without enhanced barriers: not listed (the [CHANGED] item
 *     above), until a Windows pass finds one and the card's (c) is drafted
 *     for it. Reach: the backend already needs an ID3D12Device14 runtime
 *     (Windows 11 24H2's), which has enhanced barriers; what drops out is a
 *     driver there that doesn't report them. Recommended: yes; (b), list it
 *     and refuse crgpu_device_create(), hides less from a caller enumerating
 *     but leaves an adapter nothing can use.
 * Q4. A subresource range with a mip or layer count of 0: nothing on
 *     D3D12 (today's and the draft's), invalid on Vulkan. Recommended: the
 *     header says it records nothing on every backend, Vulkan's check
 *     added, with Q2's card.
 * Q5. pipeline_barrier's image entries, and the state-to-layout text
 *     (crgpu_image_barrier above). The card moves "D3D12's image barriers";
 *     the entries are image barriers too, and left legacy they would mix
 *     legacy and enhanced barriers on one image (a caller's tests do), so
 *     the draft moves them and writes Vulkan's correspondence as the rule.
 *     It is a new caller contract: COMMON as an image's state before now
 *     discards on D3D12 too. Recommended: yes, as drafted.
 * Q6. Vulkan's barrier out of UNDEFINED, PRESENT_SRC and (pipeline_barrier)
 *     PRESENT and COMMON chains its source stage to the destination's
 *     (crgpuvulkanrenderpass.c, crgpuvulkancommand.c), so UNDEFINED to
 *     TRANSFER_DST doesn't wait for an earlier shader read or attachment
 *     write: a write-after-read hazard against the header's "dependent
 *     stages need to wait correctly", and unlike D3D12's SYNC_ALL here.
 *     Outside S108's card (Vulkan unchanged). Recommended: a card of its
 *     own, ALL_COMMANDS as the source stage with no source access, a test
 *     under synchronization validation; built here, on the build machine.
 *
 * ---------------------------------------------------------------------------
 * ABI
 * ---------------------------------------------------------------------------
 *
 * None. Read against carrottus/abi.txt: the three image barrier calls (its
 * lines 1053 to 1055), crgpu_command_list_pipeline_barrier(),
 * crgpu_image_barrier, CRGPU_IMAGE_LAYOUT and crgpu_adapter_enumerate()
 * keep every signature, field and value; crgpu_d3d12_natives.h isn't in
 * the snapshot and changes in text only. No version raise (carrottus
 * 0.7.0, untagged, card X2). Behaviour, D3D12 only: a wrong `old_layout`
 * was corrected and now isn't (the header always said it was the
 * caller's), UNDEFINED now discards on D3D12 as it may on Vulkan, an
 * adapter without enhanced barriers drops out of the list, and a new image
 * is COMMON, not its usage's state (rendering, clearing or dispatching
 * into one with no barrier from UNDEFINED, which the header never allowed,
 * stops working; lens 2 found no caller doing it), and COMMON as an
 * image's `state_before` discards (Q5): listed in the
 * build's commit as behaviour breaks before 1.0.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each at the Windows pass, on the Iris Xe, the RTX
 * A2000 and WARP)
 * ---------------------------------------------------------------------------
 *
 * How a D3D12 run fails: today crgpu_d3d12_debug_message() only prints, so
 * nothing fails on the layer. The build adds a D3D12 mode to
 * tests/run_validated.sh: it captures the output and fails on "D3D12
 * ERROR", "CORRUPTION" or "WARNING", a provoked message listed in
 * tests/validated_expect.txt as Vulkan's are (until card S10's callback
 * reaches Carrottus GPU and a test counts them). GPU-based validation is
 * turned on from outside the process (D3DConfig), never by the backend;
 * the pass runs with and without it.
 *
 * Seen failing first on today's D3D12 backend (by that mode):
 * - T1, crgpu_objects_test's begun_again_without_submit() (both uses):
 *   today four [527]/[538] a run on every adapter; after, no message.
 * - T2, a caller's GPU tests that compile lists and never submit them
 *   (card S108 names them): today 16 to 23 [527] a run; after, none.
 * - T3, new, crgpu_objects_test: an image of SAMPLED and TRANSFER_DST
 *   usage (tracked today from COPY_DEST); one allocator; list B (it from
 *   TRANSFER_DST to SHADER_READ_ONLY, then sampled) recorded and ended
 *   first, list A (it from UNDEFINED to TRANSFER_DST, then copied into)
 *   second; one submit of {A, B}. Today A's barrier is recorded from B's
 *   SHADER_RESOURCE while the image is COPY_DEST: [527] on A's; after,
 *   silent, and the pixels read back right on all three backends.
 * - T4, new: pipeline_barrier DEPTH_WRITE to DEPTH_READ, then
 *   image_barrier DEPTH_STENCIL_READ_ONLY to SHADER_READ_ONLY on one depth
 *   image: today the tracking never saw the first, so the second names
 *   DEPTH_WRITE ([527]); after, silent.
 * - T6, new, provoked: a barrier naming a wrong `old_layout`, listed in
 *   validated_expect.txt: it proves the layer still sees a wrong
 *   LayoutBefore on the new path (with GPU-based validation if only it
 *   does), so "silent" above means something.
 * - T7, new: image barriers on a copy list (UNDEFINED to TRANSFER_DST, a
 *   copy, then to SHADER_READ_ONLY on a direct list: (e) and (f)) and on a
 *   compute list (GENERAL, SHADER_READ_ONLY); pipeline_barrier with COMMON
 *   as an image's state before; a subresource barrier with a count of 0
 *   (nothing recorded, silent).
 * - cr_noalloc_tests' pipeline_barrier gains an image entry (the new
 *   scratch array grows once, then never), and an injected out-of-memory
 *   through crtest_allocator records nothing.
 * Regression guards (silent today, silent after): T5, new, an image of
 * each attachment and storage usage, committed and placed in an
 * attachment-images heap, moved from UNDEFINED with DISCARD and used;
 * crgpu_objects_test's mips by subresource, the DS_MIXED cases (two
 * planes), the MS_CASE and bundle resolves, storage ordering, the swap
 * chain test and cr_noalloc_tests' present (PRESENT_SRC both ways; a
 * window), and the samples. Not testable: what a discard leaves, and
 * drawing into a new image with no barrier (undefined both).
 * The adapter interim: crgpu_objects_test prints each adapter's OPTIONS12
 * reading; one missing is Q3's trigger.
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - D3D12: Microsoft's Enhanced Barriers specification
 *   (microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html,
 *   read 2026-12-16): UNDEFINED as LayoutBefore needs AccessBefore
 *   NO_ACCESS; DISCARD only with LayoutBefore UNDEFINED, initialising
 *   compression metadata; the queue-type layout tables (copy: COMMON
 *   alone); DEPTH_STENCIL_READ's access DEPTH_STENCIL_READ alone and
 *   DIRECT_QUEUE_GENERIC_READ's taking shader reads too; PRESENT an alias of
 *   COMMON, which present requires; interop with legacy barriers allowed,
 *   mixing on one subresource advised against; InitialLayout UNDEFINED
 *   named for buffers; the debug layer resolving an assumed layout at
 *   execution. Learn's D3D12_FEATURE_DATA_D3D12_OPTIONS12: optional,
 *   checked through EnhancedBarriersSupported (Windows 11 22H2, or Agility
 *   SDK 1.6; CreateCommittedResource3 needs Agility SDK 1.7 or a runtime
 *   with it: the backend pins none, so the pass reads its runtime's). Not stated there, and so open to the pass: WARP's support,
 *   a render pass's resolve layouts (RESOLVE_DEST checked at the pass,
 *   render-pass tier 0's emulation too), a whole-image barrier over
 *   subresources in different layouts (never recorded: the header's first
 *   rule makes it the caller's error), and a placed attachment image whose
 *   first barrier is UNDEFINED with DISCARD after an InitialLayout COMMON.
 * - Vulkan: the backend's own translation (crgpuvulkanrenderpass.c's
 *   layout_to_access and layout_to_stage, UNDEFINED's chained source
 *   stage; crgpuvulkancommand.c's state-to-layout table), which this draft
 *   follows; VUID-VkImageMemoryBarrier-newLayout-01198 (no UNDEFINED new
 *   layout).
 * - Metal: no barriers, no layouts (crgpumetalrenderpass.m's barrier
 *   calls and pipeline_barrier record nothing; its heaps are tracked).
 * - "Not verified yet" for D3D12 (X64, X65): written against the
 *   documentation only.
 */

#ifndef CARROTTUS_CRGPU_BARRIER_OLD_LAYOUT_DRAFT_H
#define CARROTTUS_CRGPU_BARRIER_OLD_LAYOUT_DRAFT_H

#include "crgpu.h"

#endif /* CARROTTUS_CRGPU_BARRIER_OLD_LAYOUT_DRAFT_H */
