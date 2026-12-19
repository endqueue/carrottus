/*
 * crgpu_transfer_order_draft.h - Carrottus GPU: an entry between two equal
 * transfer-destination states orders transfers (card S109, decided
 * 2026-12-16 with the user: a).
 *
 * DRAFT, not approved. Not built, not in any target.
 *   Version 1: the first. Version 2, lens 1 (each API's documentation);
 *   3, lens 2 (the rule beside the other equal states); 4, lens 3 (tests);
 *   5, lens 4 (the callers); 6, lens 5 (ABI, the whole: the early stop).
 *   Findings: the workspace's prompts/owed_drafts_06_s109_record.md.
 * No declaration, type or value changes: crgpu.h's and
 * crgpu_d3d12_natives.h's text, D3D12's backend (and Metal's under Q5); no
 * version raise (carrottus 0.7.0, untagged, card X2).
 *
 * Written against include/crgpu.h and include/crcore.h as read on
 * 2026-12-16 (carrottus 0.7.0, untagged; commit e9a0ffd with the working
 * tree's uncommitted S78 comment, which this draft doesn't touch), the
 * barrier calls of each backend (src/gpu/backends/vulkan/
 * crgpuvulkancommand.c and crgpuvulkanrenderpass.c; d3d12/
 * crgpud3d12command.cpp and crgpud3d12renderpass.cpp; metal/
 * crgpumetalrenderpass.m), tests/crgpu_objects_test.c, abi.txt, and card
 * S108's draft (crgpu_barrier_old_layout_draft.h, version 5, not yet
 * approved), whose D3D12 image barriers this draft's D3D12 half extends.
 *
 * Every item is marked [ADDED], [CHANGED] or [REMOVED]; nothing unmarked
 * changes. Every public item is [CHANGED] text on a declaration crgpu.h
 * already makes, so a comment (the form of drafts/built/
 * crnet_http_address_policy_draft.h, lines 25 to 39). Compiles after
 * crgpu.h, with
 *   clang/gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang/g++ -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * with -DCRGPU_COMPILE_VULKAN_API=1 -DCARROTTUS_PLATFORM_LINUX=1, with
 * -DCRGPU_COMPILE_D3D12_API=1 -DCARROTTUS_PLATFORM_WIN32=1, and with
 * -DCRGPU_COMPILE_METAL_API=1 -DCARROTTUS_PLATFORM_APPLE=1 (a stub
 * TargetConditionals.h).
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * Two copies writing the same bytes (a region of an image written twice,
 * a buffer copied into twice) have nothing a caller can put between them:
 * an equal pair of states or layouts does nothing but UNORDERED_ACCESS's,
 * ACCELERATION_STRUCTURE_SCRATCH's and GENERAL's, a copy writes in
 * COPY_DEST or TRANSFER_DST (or a buffer's COMMON, when only a later
 * submission uses it), and a READBACK buffer may not be given
 * to the barrier call at all. Vulkan's synchronization validation reports
 * the write after the write: 10 a run of crgpu_objects_test (S52's round
 * trips and test_block_copy_rules' two copies at offset 0) on the Windows
 * pass's GPUs and on RADV (2026-11-30, carrottus 438616a and b28744e;
 * DECISIONS.md, card S109). Its 4 reads after writes were the layer's own
 * BC7 edge-block reports (438616a), not this card's. The tests were split
 * into submissions, or moved to other offsets, to keep them apart.
 *
 * The card's (a): the rule a caller knows (equal UNORDERED_ACCESS states
 * order shader writes) extended to the one other state a list writes in.
 * (b), a call of its own, adds what the existing call can say; (c) forbids
 * writes that are meant (a region overwritten, two readbacks into one
 * buffer).
 *
 * ---------------------------------------------------------------------------
 * The header's text (crgpu.h)
 * ---------------------------------------------------------------------------
 *
 * [CHANGED] crgpu_command_list_pipeline_barrier()'s rules. A rule added
 * after the ACCELERATION_STRUCTURE_SCRATCH one, before "An entry whose two
 * states are equal and are anything else does nothing":
 *   "- An entry whose `state_before` and `state_after` are both
 *     CRGPU_RESOURCE_STATE_COPY_DEST is not a no-op either. It moves the
 *     resource nowhere, and orders its copies and blits: every write a
 *     copy or blit made to it before the barrier (into a buffer:
 *     crgpu_command_list_copy_buffer(), _copy_image_to_buffer(); into an
 *     image: _copy_buffer_to_image(), _blit_image()) is complete before
 *     any copy or blit writes it after. A copy reading what a copy wrote
 *     follows a move to COPY_SOURCE (the state it is used in after,
 *     crgpu_command_list_copy_buffer()), which orders it.
 *     An image entry orders the whole image, which is then in COPY_DEST
 *     whole; a range is ordered by
 *     crgpu_command_list_image_barrier_subresource().
 *   - That barrier is the caller's to record between two such writes to
 *     the same bytes; without it, what those bytes hold is undefined.
 *     Across submissions, a buffer's barrier out of COMMON orders it after
 *     every earlier one (crgpu_buffer_barrier): a later submission
 *     copying into bytes an earlier one wrote, which the caller hasn't
 *     waited for, first moves the buffer out of COMMON to COPY_DEST, even
 *     where crgpu_command_list_copy_buffer() would allow the copy in
 *     COMMON. An image or a READBACK
 *     buffer needs this barrier whenever the second write runs after the
 *     first on the same queue (recording order within a list, the lists'
 *     order in a submission, the submissions' order), in the same
 *     submission or a later one the caller hasn't waited for. Waited for:
 *     the caller saw the fence reach a value the first write's submission
 *     signals (crgpu_fence_wait() returned CR_SUCCESS, or
 *     crgpu_fence_get_value() returned that value or more), or the queue's
 *     wait-idle returned. A write on another queue is ordered by the
 *     caller's semaphore wait, its stage mask including
 *     CRGPU_PIPELINE_STAGE_TRANSFER (with S108's Q1, a card of its own, for
 *     Vulkan's ownership); this entry orders its own queue's writes only. It is never recorded on the
 *     caller's behalf: writes to bytes that don't overlap need none, and
 *     only the caller knows which they are."
 * Why: the card's rule, in the words of the UNORDERED_ACCESS rule beside
 * it, in its two bullets. Writes only, where the card says "any later
 * transfer access" (Q6): a read follows a move out, and a wider barrier
 * would cost every caller (CONVENTIONS.md, "The GPU's own costs"). The
 * image's rule is the same on every backend (Q2). The COMMON sentence:
 * copy_buffer() allows a copy into a buffer in COMMON when only a later
 * submission uses it, and the barrier out of COMMON (Vulkan: every
 * earlier command, every write; D3D12 under Q4: SyncBefore ALL) orders it;
 * without it nothing does. "Waited for" is the one phrase every text here
 * uses (a semaphore between queues: Q2).
 * The call's "Three rules hold on every backend" (already four) becomes
 * "These rules hold on every backend": [CHANGED].
 *
 * [CHANGED] The same call's last rule. Was "An entry whose two states are
 * equal and are anything else does nothing." Now "An entry whose two
 * states are equal and are none of UNORDERED_ACCESS,
 * ACCELERATION_STRUCTURE_SCRATCH and COPY_DEST moves nothing and orders
 * nothing; for an image, COMMON and the states with no layout are outside
 * the contract (crgpu_image_barrier), and for a buffer DEPTH_READ
 * (CRGPU_RESOURCE_STATE_DEPTH_READ)." SIZE_DEST to itself stays the gap
 * named under "Not changed": "Maps to" keeps its UAV barrier.
 * [CHANGED] Its "Maps to", D3D12's part (true after Q4; S108 had "buffers
 * by ResourceBarrier as now"): "ID3D12GraphicsCommandList7::Barrier: a
 * buffer barrier per buffer entry, each state its access and sync, equal
 * states that are both D3D12's UNORDERED_ACCESS (UNORDERED_ACCESS, SCRATCH
 * and SIZE_DEST, equal or not) an UNORDERED_ACCESS to UNORDERED_ACCESS
 * barrier, as today, COPY_DEST to itself a COPY to COPY one; a texture barrier per
 * image entry (S108's), COPY_DEST to itself in COMMON both sides." Vulkan's
 * part gains "COPY_DEST to itself: transfer writes to transfer writes".
 * crgpu_buffer_barrier's "Maps to: D3D12's buffer state decay" becomes
 * "on D3D12, a barrier out of COMMON waits on every earlier command
 * (SyncBefore ALL)"; the acceleration structure barrier's D3D12 text "a
 * buffer barrier on each structure's buffer, BUILD_RAYTRACING_
 * ACCELERATION_STRUCTURE sync, RAYTRACING_ACCELERATION_STRUCTURE_WRITE to
 * _READ access" (the spec's access list, checked at the Windows pass). All
 * three [CHANGED], with Q4. crgpu_d3d12_natives.h's crgpu_get_d3d12_buffer()
 * gains, as S108's image text: "Carrottus GPU moves buffers with enhanced
 * barriers only and keeps no state; a caller's own barrier on it is an
 * enhanced one." [CHANGED] (not in abi.txt).
 * [CHANGED] Enum comments, as GENERAL's: CRGPU_IMAGE_LAYOUT_TRANSFER_DST
 * gains "A barrier whose old and new layouts are both this is not a no-op:
 * see crgpu_command_list_image_barrier()"; CRGPU_RESOURCE_STATE_COPY_DEST
 * becomes "Written by a copy or blit; an entry from it to itself orders
 * those writes (crgpu_command_list_pipeline_barrier())".
 *
 * [CHANGED] crgpu_command_list_image_barrier()'s third rule. After the
 * GENERAL to GENERAL rule, before "A barrier between any other two equal
 * layouts does nothing":
 *   "A barrier from CRGPU_IMAGE_LAYOUT_TRANSFER_DST to
 *   CRGPU_IMAGE_LAYOUT_TRANSFER_DST is not a no-op either: it orders the
 *   image's copies and blits, as an entry from CRGPU_RESOURCE_STATE_COPY_DEST to
 *   COPY_DEST does (crgpu_command_list_pipeline_barrier()), for the mip
 *   levels and array layers the call moves."
 * Why: the card's "TRANSFER_DST (an image)", the layout a copy into an
 * image names, by layout as pipeline_barrier names it by state (S108: one
 * and the same). The subresource call orders its range only (Q3).
 *
 * [CHANGED] CRGPU_MEMORY_KIND_READBACK's comment. Was: "The buffer is
 * never given to crgpu_command_list_pipeline_barrier(): it is a copy
 * destination from creation on." Now: "It is a copy destination from
 * creation on, and is given to crgpu_command_list_pipeline_barrier() only
 * in an entry from CRGPU_RESOURCE_STATE_COPY_DEST to COPY_DEST, between
 * two copies into the same bytes of it: in one submission, or in a later
 * one the caller hasn't waited for. It is never in COMMON:
 * crgpu_buffer_barrier's rules for a submission's first barrier don't
 * apply to it, and an entry naming COMMON for it is outside the
 * contract" (Q1). crgpu_buffer_barrier::buffer becomes "Never an UPLOAD
 * buffer, which stays in the state it is created in; a READBACK buffer
 * only in an entry from COPY_DEST to COPY_DEST." The struct's "At the
 * start of each submission every buffer is in COMMON" becomes "...every
 * buffer but a READBACK one is in COMMON (a READBACK buffer is always in
 * COPY_DEST)"; "so the first barrier a submission records for a buffer
 * has `state_before` COMMON" and `state_before`'s "COMMON for the first
 * barrier of a buffer in a submission" each gain "(COPY_DEST for a
 * READBACK buffer)"; CRGPU_RESOURCE_STATE_COMMON's "what every buffer is
 * in at the start of each submission" gains "but a READBACK one".
 * Why: the card names two readbacks into one buffer as a write it must
 * keep possible; without this exception the rule doesn't reach them (Q1).
 * Every backend can record it (D3D12's spec: "Readback Heap resources may
 * require barriers to manage write-after-write hazards").
 *
 * [CHANGED] crgpu_command_list_copy_buffer()'s "this call does no
 * synchronization beyond ordering the copy within the command list"
 * becomes, and crgpu_command_list_copy_image_to_buffer() gains: "This
 * call orders nothing. Two writes into the same bytes of `dst_buffer` need
 * an entry from CRGPU_RESOURCE_STATE_COPY_DEST to COPY_DEST between them
 * unless the caller waited for the first: crgpu_command_list_pipeline_barrier()
 * says when." [CHANGED] crgpu_command_list_copy_buffer_to_image() and
 * _blit_image() gain the same, for the same texels of `dst_image`, with a
 * barrier from CRGPU_IMAGE_LAYOUT_TRANSFER_DST to TRANSFER_DST over their
 * mip level and layers (crgpu_command_list_image_barrier_subresource()).
 * Why: each copy call is where a caller looks, and "ordering the copy"
 * there reads as the order the card says doesn't exist.
 *
 * Not changed, and why:
 * - Every other pair of equal states or layouts: still does nothing. The
 *   card names the transfer destination only. ACCELERATION_STRUCTURE_
 *   SIZE_DEST to itself, a UAV barrier on D3D12 by "Maps to" while the
 *   rules call it a no-op, is the header's own gap, outside this card.
 * - COPY_SOURCE to COPY_SOURCE and TRANSFER_SRC to TRANSFER_SRC: two reads
 *   need no order.
 * - No new call, state, layout or result: the card's (a). A blit is a copy
 *   on D3D12 (CopyTextureRegion, no scaling), so COPY sync holds it; a
 *   resampling blit there would have to keep it.
 *
 * ---------------------------------------------------------------------------
 * The backends
 * ---------------------------------------------------------------------------
 *
 * Vulkan (built and run here, X64): no code change. Both COPY_DEST to
 * COPY_DEST (crgpuvulkancommand.c) and TRANSFER_DST to TRANSFER_DST
 * (crgpuvulkan___cmd_image_barrier_raw()) already record stage TRANSFER,
 * access TRANSFER_WRITE, both sides, kept on a copy list (crgpuvulkan.h's
 * masks); equal layouts make no layout transition. The build is the
 * header text and the tests.
 *
 * D3D12 (written, not compiled: X64; built at a Windows pass at the
 * user's call, X65). Rests on card S108's draft: images by enhanced
 * barriers, and every listed adapter with them (S108's Q3).
 * - Buffers move to enhanced barriers too (lens 1, P1.1; Q4). The
 *   spec: a legacy state other than COMMON "must be transitioned to
 *   D3D12_RESOURCE_STATE_COMMON before being referenced using an enhanced
 *   Barrier", and every buffer this barrier names is in legacy COPY_DEST.
 *   So [CHANGED] every buffer entry of pipeline_barrier is a
 *   D3D12_BUFFER_BARRIER (Offset 0, Size UINT64_MAX) from a table per list
 *   type, as S108's texture table: each state's access and sync on a
 *   DIRECT, a COMPUTE and a COPY list (a compute list's syncs without
 *   VERTEX_SHADING and PIXEL_SHADING, a copy list's COPY alone, the
 *   masking crgpu_d3d12___state_on_list() did, which the table replaces;
 *   a state a list can't hold records nothing). COMMON as state before:
 *   SyncBefore ALL, AccessBefore every buffer access the list type takes,
 *   not ACCESS_COMMON (S108's (c)): DIRECT VERTEX_BUFFER | CONSTANT_BUFFER
 *   | INDEX_BUFFER | UNORDERED_ACCESS | SHADER_RESOURCE |
 *   INDIRECT_ARGUMENT | COPY_DEST | COPY_SOURCE; COMPUTE the same without
 *   VERTEX_BUFFER and INDEX_BUFFER; COPY COPY_DEST | COPY_SOURCE. The
 *   D3D12-UNORDERED_ACCESS pairs (SIZE_DEST's too) UNORDERED_ACCESS both
 *   sides. A state a list can't hold, masked and recorded today, records
 *   nothing (a behaviour change, S108's Q2 for buffers too). Buffers are
 *   created with CreateCommittedResource3 and CreatePlacedResource2,
 *   InitialLayout UNDEFINED, the only one the spec allows a buffer
 *   (crgpud3d12buffer.cpp, crgpud3d12heap.cpp), a structure's with
 *   D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE
 *   (crgpud3d12raytracing.cpp), whose barriers move too. No legacy barrier
 *   names a buffer; D3D12's buffer scratch is a D3D12_BUFFER_BARRIER
 *   array replacing `_scratch_barriers` (crgpud3d12.hpp). The timestamp
 *   readback buffer (crgpud3d12query.cpp) stays legacy: never barriered,
 *   which the interop rule allows.
 * - crgpud3d12command.cpp, pipeline_barrier: [CHANGED] a buffer entry
 *   from COPY_DEST to COPY_DEST: SyncBefore COPY, AccessBefore COPY_DEST,
 *   SyncAfter COPY, AccessAfter COPY_DEST (COPY_SOURCE is refused on a
 *   READBACK heap: P1.2), not skipped as today's `before == after`. An
 *   image entry from COPY_DEST to COPY_DEST is S108's TRANSFER_DST row both
 *   sides: LayoutBefore and LayoutAfter COMMON, SyncBefore and SyncAfter
 *   COPY, AccessBefore and AccessAfter COPY_DEST, no DISCARD (P2.4: S108
 *   reads the spec as requiring NO_ACCESS with UNDEFINED before, and
 *   COMMON is the one layout a copy queue holds). S108's draft records
 *   nothing between equal layouts: [CHANGED] it records this one, its
 *   "COPY to COPY ordering then joins the D3D12 table's equal rows".
 * - crgpud3d12renderpass.cpp, the three layout calls: [CHANGED]
 *   TRANSFER_DST to TRANSFER_DST records the same texture barrier for the
 *   moved range.
 * - Needed with enhanced barriers: "barriers MUST be used to flush
 *   sequential writes to the same resource" (the spec; P1.3).
 * - Without enhanced barriers (none listed, S108's Q3): nothing, as today:
 *   legacy copies run "with an implicit sync and flush after each command".
 * - A copy list: SYNC_COPY, COPY_DEST and COMMON are a copy queue's (the
 *   spec's tables), so the same barrier.
 * - S108's sentences this supersedes (Q4, Q7), seven: buffers "by
 *   ResourceBarrier as now", "stay legacy" (four places), state_on_list()
 *   "stays", and buffer.cpp, raytracing.cpp and native.cpp "unchanged".
 *
 * Metal: records nothing (the card). Its resources are tracked, a list's
 * copies share one blit encoder, and whether Apple orders two blits of
 * one encoder writing one resource is unstated (Q5).
 *
 * Cost: one barrier where the caller records one. No steady-state
 * allocation: D3D12's buffer barriers take a scratch array beside S108's,
 * reserved for the call's count before recording, as now. The transfer
 * stage and its writes alone ("The GPU's own costs").
 *
 * ---------------------------------------------------------------------------
 * Open questions (the record's "For the user")
 * ---------------------------------------------------------------------------
 *
 * Q1. READBACK buffers in the barrier, which the header forbids today:
 *     the card's two readbacks. Recommended: COPY_DEST to itself only.
 * Q2. Images and READBACK buffers across submissions have no barrier out
 *     of COMMON, and no API's own order is cited for all three (Metal's
 *     tracking stops at the command buffer, its backend says).
 *     Recommended: the barrier unless the caller waited for the first, on
 *     every backend; across queues, the caller's semaphore, as drafted.
 * Q3. The subresource call orders its range only. Recommended: yes.
 * Q4. D3D12's buffers move to enhanced barriers (P1.1), past S108's
 *     images: the barrier can't be recorded otherwise. The alternative,
 *     buffers left legacy and nothing recorded, leans on the legacy
 *     copies' implicit flush, which the enhanced model doesn't promise.
 *     Recommended: move them, as drafted, approved with S108's Q3 as
 *     recommended; a later (c) for adapters without them includes
 *     buffers' legacy path.
 * Q5. Metal within one blit encoder: Apple's MTLHazardTrackingMode.tracked
 *     says Metal will "Prevent subsequent commands from running until
 *     write operations finish" (commands, which favours order within an
 *     encoder); the backend's comment claims order between encoders only.
 *     Recommended: such a barrier ends the open blit encoder
 *     (crgpumetal___internal_end_active_blit_encoder()), so the next copy
 *     opens another: cheap, and certain by the backend's own rule; it
 *     changes the card's "Metal nothing", and the "Records nothing on Metal"
 *     texts of both barrier calls.
 * Q6. The rule orders later writes, where the card says "any later
 *     transfer access": the same where the caller follows copy_buffer()'s
 *     "the state it is used in after" (a read in COPY_SOURCE or
 *     TRANSFER_SRC, ordered by that move). Recommended: writes, as drafted.
 * Q7. S108 and S109 describe one D3D12 table, S109 superseding seven of
 *     S108's sentences. Recommended: approve them together. Builds now,
 *     on Vulkan: every crgpu.h text but the D3D12 "Maps to" items, the
 *     natives text and the last rule's "for an image, COMMON ... outside
 *     the contract" clause (S108's crgpu_image_barrier text), which build
 *     with S108; and the tests. Until each half is built, STATUS.md lists
 *     D3D12's skipped equal pair (and Metal's, under Q5) as a difference.
 *     S108's other stale texts (its lines 166-168, 298-299, 345-346,
 *     381-383, 391-395, 452) are amended with its approval.
 * Q8. Past the card's words, besides Q1, Q2 and Q4 to Q6: an image ordered by
 *     state (pipeline_barrier's COPY_DEST entry, S108's "one and the
 *     same"), and the COMMON-copy rule, a new obligation in a case the
 *     card doesn't name. Recommended: both, as drafted.
 *
 * ---------------------------------------------------------------------------
 * ABI
 * ---------------------------------------------------------------------------
 *
 * None. Read against carrottus/abi.txt: crgpu_command_list_pipeline_barrier()
 * (line 1056), the three image barrier calls (1053 to 1055),
 * crgpu_buffer_barrier (1752) and crgpu_image_barrier (1909) keep every
 * signature, field and value; CRGPU_RESOURCE_STATE and CRGPU_IMAGE_LAYOUT
 * gain nothing. No version raise (carrottus 0.7.0, untagged, card X2).
 * The text of crgpu_command_list_acceleration_structure_barrier() (1017)
 * and the four copy calls changes too, no signature. Behaviour: an entry
 * the header called a no-op now records a barrier on D3D12, in
 * pipeline_barrier and the layout calls (Vulkan's already did); a READBACK
 * buffer may be named in one; D3D12's buffers are created and moved by
 * the enhanced model, and a caller's own native barrier on one must be
 * enhanced (Q4); copy_buffer's "ordering the copy within the command
 * list" is withdrawn: two copies into overlapping bytes in one list are
 * undefined without the entry, which a caller relying on that order now
 * records; a buffer copied into in COMMON is moved to COPY_DEST before a
 * later unwaited copy; Metal ends its blit encoder (Q5). Texts changed
 * without a signature: also READBACK's, crgpu_buffer_barrier's and its
 * field's, the two enum comments, and crgpu_d3d12_natives.h (not in
 * abi.txt). Listed in the build's commit as behaviour changes before 1.0.
 * At 1.0 these rules freeze; each choice is the narrow side a 1.x can
 * relax without a break (writes may widen to accesses, ways to wait and
 * the READBACK exception may grow, Q2's and Q8's obligations may lift),
 * and the withdrawn copy_buffer order must land before 1.0.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now)
 * ---------------------------------------------------------------------------
 *
 * Vulkan's backend already records the barrier, so a test with it passes
 * at once: "failing first" is each test's variant without it, run once on
 * RADV under tests/run_validated.sh --mode sync (VK_LAYER_VALIDATE_SYNC,
 * which checks across submissions at submit) and recorded in the build's
 * record with its SYNC-HAZARD-WRITE-AFTER-WRITE; the bytes are checked in
 * the run with it only. One variant stays a ctest, provoked, listed in
 * tests/validated_expect.txt (as S108's T6), so "silent" means something.
 * - T1, crgpu_objects_test's S52 round trips in two submissions, not
 *   three: A, the plain region in, TRANSFER_DST to TRANSFER_DST, the
 *   case's region over it, to TRANSFER_SRC; B, the sentinel into
 *   `out_case`, COPY_DEST to COPY_DEST on it, both copies out. The third
 *   submission was for the layer's own BC7 edge-block reports (the test's
 *   comment), which may come back in A: the failing run decides, and the
 *   comment stays. `out_case`'s COMMON to COPY_DEST, outside the READBACK
 *   rule, goes. test_block_copy_rules' second copy back at offset 0, the
 *   entry between.
 * - T2: two copy_buffer calls into overlapping bytes of a DEVICE buffer.
 * - T3: two readbacks into one READBACK buffer, in one submission, then
 *   in two submissions without a wait (the entry at the second's start),
 *   and with a fence wait (none needed: silent).
 * - T4, Vulkan only (blit_image is absent on Metal and refuses scaling on
 *   D3D12): a mip chain, two blits into one level, the subresource call
 *   between.
 * - T5: an image by state, pipeline_barrier's COPY_DEST to COPY_DEST.
 * - T6: T2 and T5 on a COPY list.
 * - T7: a copy into a buffer left in COMMON, then the next submission's
 *   COMMON to COPY_DEST and a copy over it; and its twin, the first copy
 *   in COPY_DEST, the second in COMMON with no barrier (the failing run).
 * - T8: an image written in two submissions without a wait.
 * D3D12 (Windows pass, S108's D3D12 mode of run_validated.sh): its layers
 * report no write-after-write, so T1 to T8 are regression guards there
 * (bytes, and the layer silent), with Q4's: every GPU test with buffer
 * barriers on compute and copy lists, the ray-query scenarios
 * (crgpu_objects_test, cr_noalloc_tests), the readback paths, a provoked
 * wrong buffer barrier in validated_expect.txt, and an injected
 * out-of-memory that records nothing. Metal (the Mac's pass): the bytes
 * only, which can't show a race (Q5). cr_noalloc_tests: the indirect
 * dispatch scenario gains a small DEVICE buffer of its own, moved COMMON
 * to COPY_DEST, copied into, COPY_DEST to COPY_DEST, copied into again;
 * a D3D12 regression guard (the buffer scratch grows once), with an
 * injected out-of-memory.
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - D3D12: the Enhanced Barriers specification
 *   (microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html,
 *   read whole 2026-12-16): the legacy copies' implicit flush; the
 *   interop rule; D3D12_BUFFER_BARRIER (no layout, Offset 0, Size
 *   UINT64_MAX), buffers' InitialLayout UNDEFINED only; a readback heap's
 *   accesses COPY_DEST and RESOLVE_DEST; "barriers MUST be used to flush
 *   sequential writes"; a copy queue's
 *   COMMON, SYNC_COPY and COPY accesses. Learn's "Using Resource
 *   Barriers": a readback buffer starts in COPY_DEST; a UAV barrier orders
 *   UAV accesses only.
 * - Vulkan: docs.vulkan.org's synchronization chapter: two transfers'
 *   writes are unordered without a memory dependency; the transfer stage
 *   covers copies and blits on any queue type; equal layouts make no
 *   transition. The backend's own tables (above).
 * - Metal: Apple's pages read through their .json form
 *   (developer.apple.com/tutorials/data/documentation/metal/<page>.json):
 *   MTLHazardTrackingMode.tracked, "Resource synchronization",
 *   MTLBlitCommandEncoder; none says whether one encoder's blits are
 *   ordered (Q5).
 * - "Not verified yet" for D3D12 and Metal (X64, X65).
 */

#ifndef CARROTTUS_CRGPU_TRANSFER_ORDER_DRAFT_H
#define CARROTTUS_CRGPU_TRANSFER_ORDER_DRAFT_H

#include "crgpu.h"

#endif /* CARROTTUS_CRGPU_TRANSFER_ORDER_DRAFT_H */
