/*
 * crgpu_pass_viewport_scissor_draft.h - Carrottus GPU: the viewport and
 * scissor rectangle a rendering pass starts with, one rule for every
 * backend (card S110, Carrottus' half, decided 2026-12-16 with the user: a).
 *
 * DRAFT, not approved. Not built, not in any target.
 *   Version 1: the first. Version 2, lens 1 (each API); 3, lens 2 (the
 *   rule as the caller's); 4, lens 3 (the tests); 5, lens 4 (every call
 *   that draws, and the whole against the card).
 *   Findings: the workspace's prompts/owed_drafts_03_s110c_record.md.
 * Text only: no declaration, type or value changes, so no version raise
 * (carrottus 0.7.0, untagged, card X2).
 *
 * Written against include/crgpu.h and include/crcore.h as read on
 * 2026-12-16 (carrottus 0.7.0, untagged; commit e9a0ffd with the working
 * tree's uncommitted S78 comment on crgpu_rendering_begin_desc, which this
 * draft doesn't touch), each backend's recording of the calls named
 * (src/gpu/backends/vulkan/crgpuvulkancommand.c, crgpuvulkanshader.c,
 * crgpuvulkanrenderpass.c; d3d12/crgpud3d12command.cpp,
 * crgpud3d12renderpass.cpp; metal/crgpumetalcommand.m,
 * crgpumetalrenderpass.m, crgpumetal.h) and abi.txt; the APIs' own
 * documentation as listed under "What was compared".
 *
 * Every item below is marked [ADDED], [CHANGED] or [REMOVED]; nothing
 * unmarked changes. Every item is [CHANGED] text on a declaration crgpu.h
 * already makes, so each is a comment here (the form of
 * drafts/built/crnet_http_address_policy_draft.h, lines 25 to 39: a
 * [CHANGED] declaration the header already makes isn't repeated). The file
 * compiles after crgpu.h, with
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
 * crgpu.h says crgpu_command_list_set_viewports() and
 * crgpu_command_list_set_scissor_rects() set state "for subsequent draws",
 * and says nothing of what a pass starts with. The three APIs start it
 * differently, and Carrottus GPU sets neither at
 * crgpu_command_list_begin_rendering() on any backend (Vulkan's and D3D12's
 * begin record no viewport; Metal's makes a new render encoder and sends
 * nothing until the caller sets one):
 *
 * - Vulkan: every pipeline declares both dynamic (crgpuvulkanshader.c,
 *   VK_DYNAMIC_STATE_VIEWPORT and _SCISSOR, viewportCount 1). A draw with
 *   either never set in the command buffer is invalid
 *   (VUID-vkCmdDraw-None-07831 and -07832, and the same pair on every draw
 *   command, indirect and mesh included): undefined, and on one driver a
 *   crash (the workspace's DECISIONS.md, card S110, and the run it
 *   names: Intel Iris Xe, 0xC0000005). State set in an earlier pass of the same
 *   command buffer is still set.
 * - D3D12: a command list starts with no viewport and no scissor
 *   rectangle, and scissor testing is always on, so a draw with neither
 *   rasterizes nothing and the debug layer says nothing (the same run: 22
 *   pixel checks failed silently). State set in an earlier pass of the
 *   same list is still set.
 * - Metal: each pass is a new MTLRenderCommandEncoder, whose viewport and
 *   scissor start over the whole attachment, so a draw with neither set
 *   draws over the target, and nothing set in an earlier pass reaches it.
 *
 * So the same commands drew three ways, and a caller that leaned on one
 * API's start (Metal's, where its tests passed) failed on the others. The
 * narrowest contract all three keep is Metal's encoder: what is set since
 * the pass began. By carrottus/CLAUDE.md's rule for such a difference
 * ("the header states one rule that holds on all of them"), what one API
 * keeps and another doesn't is undefined for the caller, written as the
 * caller's rule; no default viewport is set at begin (card S110's b),
 * which would hide the choice the caller has to make on two backends.
 *
 * Nothing refuses the breach: a draw is `void`, checks nothing it can't
 * see, and the breach is the caller's to catch (the card: "a caller's own
 * refusal of the breach is its own").
 *
 * ---------------------------------------------------------------------------
 * The rule
 * ---------------------------------------------------------------------------
 *
 * Written once, on crgpu_command_list_set_viewports(); every other call
 * named below points to it with the same words: "set at index 0 since its
 * pass began", "not set", "is undefined". The reasons stay here, in the
 * draft (Why, above), not in the header: the header states the rule
 * without naming an API (carrottus/CLAUDE.md's push-constants example).
 *
 * [CHANGED] crgpu_command_list_set_viewports(): the brief, and a paragraph
 * added after the coordinate paragraph, before @param:
 *
 *   @brief Sets viewports for the draws that follow it in the same
 *   rendering pass.
 *
 *   (the paragraph on (x, y) and +Y, unchanged)
 *
 *   One rule holds on every backend, whatever the graphics API underneath
 *   keeps from one pass to the next. A rendering pass starts with no
 *   viewport and no scissor rectangle. A draw reads the viewport last set
 *   by this call and the scissor rectangle last set by
 *   crgpu_command_list_set_scissor_rects(), each at index 0, since its
 *   pass began: since the later of the crgpu_command_list_begin_rendering()
 *   that began the pass and the last crgpu_command_list_execute_bundle() in
 *   it before that draw. A draw with either not set since then is
 *   undefined, not only in what it draws; nothing set in an earlier pass,
 *   or outside a pass, is carried into this one. So set both after
 *   crgpu_command_list_begin_rendering() and before the pass's first draw,
 *   and again after each crgpu_command_list_execute_bundle(). A pipeline
 *   bind leaves both as set. A set outside a pass is allowed, and no draw may
 *   rely on it.
 *
 *   "A draw" here is each of crgpu_command_list_draw(),
 *   crgpu_command_list_draw_indexed(), crgpu_command_list_draw_instanced(),
 *   crgpu_command_list_draw_indexed_instanced(),
 *   crgpu_command_list_draw_indirect(),
 *   crgpu_command_list_draw_indexed_indirect(),
 *   crgpu_command_list_dispatch_mesh() (CRGPU_EXT_MESH_SHADING) and
 *   crgpu_command_list_execute_bundle() (CRGPU_EXT_BUNDLES), whose bundle's
 *   draws use the pair the direct list has set
 *   (crgpu_bundle_inheritance_desc names the same).
 *
 * [CHANGED] crgpu_command_list_set_scissor_rects(): the brief, and a
 * paragraph before @param:
 *
 *   @brief Sets scissor rectangles for the draws that follow it in the
 *   same rendering pass.
 *
 *   A draw with no scissor rectangle set at index 0 since its pass began is
 *   undefined (the rule on crgpu_command_list_set_viewports()).
 *
 * [CHANGED] crgpu_command_list_begin_rendering(): a sentence added to the
 * paragraph after the brief ("Must be matched with ..."):
 *
 *   The pass starts with no viewport and no scissor rectangle: set both
 *   after this call and before the pass's first draw (the rule on
 *   crgpu_command_list_set_viewports()).
 *
 * [CHANGED] crgpu_command_list_draw(), crgpu_command_list_draw_indexed(),
 * crgpu_command_list_draw_instanced(),
 * crgpu_command_list_draw_indexed_instanced(),
 * crgpu_command_list_draw_indirect() and
 * crgpu_command_list_draw_indexed_indirect(): one sentence each after the
 * brief, and a @see:
 *
 *   Reads the viewport and scissor rectangle set at index 0 since its pass
 *   began; a draw with either not set since then is undefined.
 *   @see crgpu_command_list_set_viewports()
 *
 * [CHANGED] crgpu_command_list_dispatch_mesh(): its second rule,
 *   was:  "A mesh dispatch reads the graphics pipeline and state bound in
 *          the pass, as a draw does."
 *   now:  "A mesh dispatch reads the graphics pipeline and state bound in
 *          the pass, as a draw does, the viewport and scissor rectangle
 *          set at index 0 since its pass began included
 *          (crgpu_command_list_set_viewports())."
 *
 * [CHANGED] The "Bundles" group's comment (CRGPU_EXT_BUNDLES), its first
 * rule,
 *   was:  "... and the direct list has set the same two, at index 0, when
 *          it executes the bundle."
 *   now:  "... and the direct list has set the same two at index 0 since
 *          its pass began (crgpu_command_list_set_viewports()) when it
 *          executes the bundle."
 * and its second rule's list gains the two (Q1 in the record):
 *   was:  "After crgpu_command_list_execute_bundle(), the direct list's
 *          pipeline, vertex and index buffers, descriptor sets and push
 *          constants are undefined until set again"
 *   now:  "After crgpu_command_list_execute_bundle(), the direct list's
 *          pipeline, vertex and index buffers, descriptor sets, push
 *          constants, viewport and scissor rectangle are undefined until
 *          set again"
 * Why the two join the list: 07831/07832 ask for a set "not subsequently
 * invalidated", and Vulkan's specification ("Command Buffers") says "all
 * state of the primary command buffer is undefined after an execute
 * secondary command buffer command is recorded" (save render pass state and
 * VK_NV_inherited_viewport_scissor, which Carrottus doesn't use), while
 * D3D12 leaves the direct list's two as they were (a bundle can set
 * neither); the narrower is Vulkan's, held on both. The rule's anchor
 * ("since its pass began", read as the later of the begin and the last
 * execute_bundle) follows from it.
 *
 * [CHANGED] crgpu_command_list_execute_bundle(): the same two edits,
 *   was:  "... and with its viewport and scissor rectangle set at index 0.
 *          Afterwards, the direct list's pipeline, vertex and index
 *          buffers, descriptor sets and push constants are undefined until
 *          set again."
 *   now:  "... and with `cmd`'s viewport and scissor rectangle set at index
 *          0 since its pass began (crgpu_command_list_set_viewports()).
 *          Afterwards, the direct list's pipeline, vertex and index
 *          buffers, descriptor sets, push constants, viewport and scissor
 *          rectangle are undefined until set again."
 *
 * [CHANGED] crgpu_bundle_inheritance_desc: its brief's last sentence,
 *   was:  "... and the viewport and scissor it has set, when the bundle is
 *          executed."
 *   now:  "... and the viewport and scissor it has set at index 0 since its
 *          pass began, when the bundle is executed."
 * and ::viewport,
 *   was:  "the one the direct list has set at index 0 when it executes the
 *          bundle."
 *   now:  "the one the direct list has set at index 0 since its pass began
 *          when it executes the bundle."
 * (::scissor_rect says "with the same rule as #viewport", unchanged.)
 *
 * Not changed, and why:
 * - crgpu_command_list_clear_color_attachment() and
 *   _clear_depth_attachment(): each reads neither on any backend: outside
 *   a pass it is a pass of its own, and Vulkan's in-pass path
 *   (vkCmdClearAttachments) and D3D12's Clear*View ignore both, so neither
 *   changes what a later draw reads (Metal's in-pass case: Q4).
 * - CRGPU_VIEWPORT and CRGPU_SCISSOR_RECT: frozen values; their comments
 *   say nothing of when they are read.
 * - crgpu_command_list_bind_graphics_pipeline(): a pipeline bind leaves
 *   both as set on every backend (dynamic on Vulkan, list state on D3D12,
 *   encoder state on Metal); the rule says so once, since the depth bounds
 *   and stencil reference rules make a bind clear theirs.
 *
 * ---------------------------------------------------------------------------
 * What each backend does under the rule (no code changes)
 * ---------------------------------------------------------------------------
 *
 * Every backend already keeps it: the rule only takes away what two of them
 * would have carried over. Nothing is built; no backend changes:
 * - Vulkan: records vkCmdSetViewport/vkCmdSetScissor where called; a set in
 *   an earlier pass is still in the command buffer, which the rule doesn't
 *   promise. Its bundles set both from crgpu_bundle_inheritance_desc at
 *   crgpu_command_list_begin_bundle() (crgpuvulkanrenderpass.c).
 * - D3D12: records RSSetViewports/RSSetScissorRects where called; the same.
 *   Its bundles take the direct list's. It drops the first index
 *   (crgpud3d12command.cpp, set_viewports and set_scissor_rects write from
 *   slot 0), which is why the rule names index 0 only: what an index past
 *   0 means differs by backend today (Q2 in the record), outside this card.
 * - Metal: a set keeps the slots on the list and sends them to the active
 *   render encoder only; a set outside a pass reaches no encoder, and
 *   begin_rendering forgets what the last encoder was sent
 *   (crgpumetalrenderpass.m, `_encoder_viewport_count = 0`) and sends
 *   nothing, so the new encoder keeps Metal's start until the caller sets
 *   one. A set in the pass resends every slot kept so far (`-setViewports:
 *   count:` has no first index), stale slots from earlier passes and
 *   recordings included (the kept count only grows):
 *   undefined under the rule unless set since the pass began, as above.
 *
 * ---------------------------------------------------------------------------
 * ABI
 * ---------------------------------------------------------------------------
 *
 * None. Read against carrottus/abi.txt: the calls named
 * (crgpu_command_list_set_viewports, _set_scissor_rects, _begin_rendering,
 * _draw, _draw_indexed, _draw_instanced, _draw_indexed_instanced,
 * _draw_indirect, _draw_indexed_indirect, _dispatch_mesh,
 * _execute_bundle) keep their lines, and CRGPU_VIEWPORT,
 * CRGPU_SCISSOR_RECT and crgpu_bundle_inheritance_desc their layouts; only
 * comments change. `./check.sh abi` reads the same after the build, and
 * no --update-abi is owed. What it does change is the contract: a caller
 * that drew with no viewport or scissor set since begin, or with ones set
 * in an earlier pass, was already undefined on Vulkan and blank on D3D12,
 * and is now outside the contract on Metal too. That is a contract break
 * for such a caller (none in carrottus' tests or the crgpusamples
 * samples: lens 3's audit, in the record; a caller's own refusal is the
 * card's other half), allowed before 1.0 and named in the build's commit;
 * from 1.0 the rule is frozen with the text.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each on the build machine first, Vulkan on RADV
 * and llvmpipe, through tests/run_validated.sh: modes val and sync, the
 * latter with VK_LAYER_REPORT_FLAGS=error,warn,perf)
 * ---------------------------------------------------------------------------
 *
 * The kept side, in crgpu_objects_test (the GPU test that reads pixels), a
 * part "a pass's viewport and scissor". Each draw is a full-target quad, so
 * only the viewport and scissor bound it. Regression guards: they can't
 * fail on Vulkan or D3D12, which keep both across passes; Metal's new
 * encoder per pass is what they guard ("Not verified yet" until the Mac's
 * port pass; D3D12's half until a Windows run, X65).
 * - T1a: pass 1 sets the left half and draws colour A; pass 2 sets the
 *   right half and draws colour B. Expect A | B.
 * - T1b: pass 2 sets the same left half as pass 1 and draws B. Expect
 *   B | clear: a set dropped as unchanged across a new encoder fails it.
 * - T1c: a full-target set outside any pass before pass 2's begin, then
 *   the right half set inside it. Expect clear | B.
 * - Pass 2 of T1a also issues one crgpu_command_list_draw_indexed_indirect()
 *   and, where CRGPU_EXT_MESH_SHADING is supported (RADV reports
 *   meshShader), one crgpu_command_list_dispatch_mesh(), each into its own
 *   column; the single-pass forms are already in record_frame.
 * - T2 (CRGPU_EXT_BUNDLES), beside record_multisample_draw's bundle: one
 *   pass with will_execute_bundles, two bundles recorded with the left and
 *   right halves as their inherited pair. The direct list sets the left
 *   pair, executes bundle 1, sets the right pair, executes bundle 2. Expect
 *   each half its own colour, no validation message. A direct draw in that
 *   pass isn't tested: Vulkan's backend begins it with only
 *   VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT, which makes a
 *   direct draw invalid (VUID-vkCmdDraw-flags-10582; Q3 in the record).
 *
 * The undefined side, where Vulkan's layer can see it, as provoking tests
 * named in tests/validated_expect.txt (one id a test, as that file takes):
 * - T3, crgpu_viewport_unset_misuse: one pass, the scissor set and no
 *   viewport, one draw, the list recorded and dropped without a submit
 *   (a GPU fault risked otherwise); expects VUID-vkCmdDraw-None-07831.
 * - T4, crgpu_scissor_unset_misuse: the same with the viewport set and no
 *   scissor; expects VUID-vkCmdDraw-None-07832.
 * A draw leaning on an earlier pass's set is reported by no layer (Vulkan
 * keeps it "in the current command buffer"), and no test holds it.
 *
 * Audited (lens 3): every draw, mesh dispatch and execute_bundle in
 * tests/crgpu_objects_test.c and the crgpusamples samples has both set
 * since its pass began; none to fix.
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - Vulkan: the registry's validusage.json (SDK 1.4.363.1,
 *   /usr/share/vulkan/registry): VUID-vkCmdDraw-None-07831 and -07832
 *   ("must have been called and not subsequently invalidated in the current
 *   command buffer prior to this drawing command"), the same text on
 *   vkCmdDrawIndexed, vkCmdDrawIndirect, vkCmdDrawIndexedIndirect and
 *   vkCmdDrawMeshTasksEXT; the backend's pipelines (viewportCount 1, both
 *   dynamic).
 * - D3D12: RSSetViewports and RSSetScissorRects (a command list starts
 *   with none; a bundle inherits the direct list's and may set neither),
 *   seen on the ThinkPad P1 (card S110's run). Written
 *   against the documentation; "Not verified yet" here (X65).
 * - Metal: MTLRenderCommandEncoder (a new encoder's viewport and scissor
 *   cover its attachments), seen on the Mac (card S110's run). "Not
 *   verified yet" here.
 * - Carrottus' own: crgpu_command_list_push_compute_constants() and the
 *   bundles' two rules, the form this rule follows (carrottus/CLAUDE.md,
 *   "the header states one rule").
 */

#ifndef CARROTTUS_CRGPU_PASS_VIEWPORT_SCISSOR_DRAFT_H
#define CARROTTUS_CRGPU_PASS_VIEWPORT_SCISSOR_DRAFT_H

#include "crgpu.h"

#endif /* CARROTTUS_CRGPU_PASS_VIEWPORT_SCISSOR_DRAFT_H */
