/*
 * crgpu_clear_value_draft.h - Carrottus GPU: a clear value whose format is
 * CRGPU_FORMAT_UNKNOWN names none, and D3D12 then creates the image with no
 * optimized clear value (card A100, part c, decided 2026-12-16 with the
 * user; its premise corrected by card S117, answered a the same day).
 *
 * DRAFT, not approved. Not built, not in any target.
 *   Version 1: the first. Version 2, lens 1 (D3D12's optimized clear value
 *   rules); 3, lens 2 (Vulkan and Metal); 4, lens 3 (the tests, and the
 *   whole); 5, lens 4 (every caller, and the whole: the early stop met).
 *   Findings: the workspace's prompts/owed_drafts_07_a100c_record.md.
 * No declaration, type, value or layout changes: text in crgpu.h on two
 * members, and D3D12's backend; no version raise (carrottus 0.7.0,
 * untagged, card X2).
 *
 * Written against include/crgpu.h and include/crcore.h as read on
 * 2026-12-16 (carrottus 0.7.0, untagged; commit e9a0ffd with the working
 * tree's uncommitted S78 comment on crgpu_rendering_begin_desc, which this
 * draft doesn't touch), D3D12's backend (src/gpu/backends/d3d12/:
 * crgpud3d12image.cpp, crgpud3d12heap.cpp, crgpud3d12renderpass.cpp,
 * crgpud3d12context.cpp), Vulkan's and Metal's image creation
 * (src/gpu/backends/vulkan/crgpuvulkanimage.c,
 * src/gpu/backends/metal/crgpumetalimage.m) and abi.txt; the APIs' own
 * documentation as listed under "What was compared".
 *
 * Every item below is marked [ADDED], [CHANGED] or [REMOVED]; nothing
 * unmarked changes. Every public item is [CHANGED] text on a declaration
 * the header already makes, so each is a comment here (the form of
 * drafts/built/crnet_http_address_policy_draft.h, lines 25 to 39: a
 * [CHANGED] declaration the header already makes isn't repeated); the
 * backend's item is the design the build follows. The file compiles after
 * crgpu.h, with
 *   clang/gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang/g++ -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * with -DCRGPU_COMPILE_VULKAN_API=1 -DCARROTTUS_PLATFORM_LINUX=1, with
 * -DCRGPU_COMPILE_D3D12_API=1 -DCARROTTUS_PLATFORM_WIN32=1, and with
 * -DCRGPU_COMPILE_METAL_API=1 -DCARROTTUS_PLATFORM_APPLE=1 (a stub
 * TargetConditionals.h). No natives header is touched.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * crgpu_image_desc::clear_value is D3D12's optimized clear value
 * (pOptimizedClearValue) for every image with a colour or depth/stencil
 * attachment usage: crgpu_d3d12_get_image_clear_value() hands one to
 * CreateCommittedResource1 and CreatePlacedResource whenever the usage has
 * either bit, its format forced to the image's and CRGPU_CLEAR_VALUE::format
 * never read. So a zeroed desc means "optimised for (0, 0, 0, 0)", or depth
 * 0 and stencil 0, though the caller chose nothing; a default hiding a
 * choice, which Carrottus has none of (carrottus/CLAUDE.md, "The one rule
 * everything else follows"). The choice is the caller's, and today it
 * can't be made: there is no way to say "no value".
 *
 * What naming none costs, on D3D12, and what it doesn't remove (card S117):
 * an image created with no optimized clear value clears at D3D12's ordinary
 * rate, and D3D12's debug layer is expected to warn when it is cleared, as
 * it warns of a clear to another value than the optimized one. The
 * expectation rests on one debug-layer line quoted in a public engine's
 * issue ("The application did not pass any clear value to resource
 * creation. The clear operation is typically slower as a result."), under
 * the ID of the mismatch, [820] for a render target and [821] for a depth
 * target; Microsoft's pages don't list the messages. Not verified yet
 * (X64, X65): the message, its ID, and whether a render pass's CLEAR
 * access (BeginRenderPass) reports it as ClearRenderTargetView and
 * ClearDepthStencilView do, are read at the next Windows pass, at the
 * user's call. So naming none moves the warning, it doesn't silence it:
 * the warnings fall only where the caller names the value it clears to.
 * A caller that clears an image to more than one value warns under every
 * choice, named or not.
 *
 * Neither Vulkan nor Metal has an optimized clear value; neither reads the
 * field, before or after.
 *
 * ---------------------------------------------------------------------------
 * The header's text (crgpu.h)
 * ---------------------------------------------------------------------------
 *
 * [CHANGED] CRGPU_CLEAR_VALUE's @brief. Was: "The value an image is
 * expected to be cleared to: a color, or a depth/stencil pair, depending
 * on `format`." Now: "... a color, or a depth/stencil pair, depending on
 * the format it is taken in; a `format` of CRGPU_FORMAT_UNKNOWN names
 * none." Why: `format` is now the "none" tag too, and the kind is the
 * image's (below).
 *
 * [CHANGED] CRGPU_CLEAR_VALUE::format's comment. Was:
 *   "The format the value is for."
 * Now:
 *   "The format the value is for, or CRGPU_FORMAT_UNKNOWN to name no value.
 *   Where a call takes the value as optional (crgpu_image_desc::clear_value),
 *   UNKNOWN is how none is named, so a zeroed CRGPU_CLEAR_VALUE names none."
 * Why: the field is the struct's tag (A79's named exception keeps the tag
 * first); UNKNOWN is the zero of CRGPU_FORMAT, which a zeroed desc has, and
 * the enum's "not chosen" (CONVENTIONS.md, "A clean, industry-standard C
 * API", Enums). No new field or flag is needed to say "none": the tag
 * already has a value that can't be a real format.
 *
 * [CHANGED] crgpu_image_desc::clear_value's comment. Was:
 *   "The value an attachment will most often be cleared to. D3D12 creates
 *   a color or depth/stencil attachment with it as the optimized clear
 *   value, taking the format from #format and not from
 *   CRGPU_CLEAR_VALUE::format. Vulkan and Metal do not read it."
 * Now:
 *   "A hint of speed: the value an attachment will most often be cleared
 *   to, or none. Never a value any clear uses, and it changes no result:
 *   what an image is cleared to is the pass's
 *   (crgpu_color_attachment_desc::clear_color,
 *   crgpu_depth_attachment_desc::clear_depth and ::clear_stencil) or the
 *   clear call's (crgpu_command_list_clear_color_attachment(),
 *   crgpu_command_list_clear_depth_attachment()), on every backend.
 *   - A CRGPU_CLEAR_VALUE::format of CRGPU_FORMAT_UNKNOWN names none: a
 *     zeroed desc names none.
 *   - Any other format names a value, the color for a color #format and
 *     the depth and stencil for a depth/stencil one, taken in #format
 *     (the value's own format is not otherwise read).
 *   - Read only for an image whose usage has
 *     CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT or
 *     CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT. No backend refuses a
 *     desc for it.
 *   Today only D3D12 takes the hint, as the image's optimized clear value:
 *   it may clear faster to exactly the value named, and a clear to another
 *   value, or of an image with none named, may be slower, and D3D12's
 *   debug layer may warn of it. Vulkan and Metal have no such hint."
 * Why: the card's (b): the choice made visible, a zeroed desc choosing
 * nothing. "May clear faster", not "is fastest": D3D12 says only that
 * other values clear less efficiently, and which clears are fast is the
 * driver's (some hardware fast-clears 0 and 1 whatever was named;
 * recalled). "May warn", not "warns": the debug layer is D3D12's and
 * optional, and the message for the no-value case is not verified yet
 * (Why, above); the header states the rule a caller follows (name the
 * value you clear to), not a note on one layer's output. The rule leads,
 * backend-neutral, so a backend or extension that later takes the hint
 * needs no change of contract; the first sentence says what a caller
 * reading "clear value" might wrongly assume: no backend clears to it.
 *
 * Nothing else in crgpu.h changes: crgpu_image_get_desc() hands back the
 * desc as given (the format of UNKNOWN included); the frozen
 * CRGPU_CLEAR_VALUE and CRGPU_DEPTH_STENCIL_VALUE keep their layout.
 *
 * ---------------------------------------------------------------------------
 * D3D12's backend (the build follows this; no public declaration)
 * ---------------------------------------------------------------------------
 *
 * [CHANGED] crgpu_d3d12_get_image_clear_value() (crgpud3d12image.cpp):
 *   returns false, and the caller passes pOptimizedClearValue = nullptr,
 *   when desc->clear_value.format is CRGPU_FORMAT_UNKNOWN, after the usage
 *   test it makes today and before it fills the value. Otherwise
 *   unchanged: the value's Format is the DXGI format of desc->format, not
 *   of clear_value.format. Both its callers take it as they are
 *   (crgpu_image_create()'s CreateCommittedResource1 and
 *   crgpu_image_create_placed()'s CreatePlacedResource), so committed and
 *   placed images agree.
 * Why the Format stays desc->format's, typeless included: a depth image a
 *   shader also reads is created in its family's typeless format
 *   (crgpu_d3d12_depth_typeless_format()), and D3D12 requires a typeless
 *   resource's optimized clear value to carry the format of the view that
 *   clears it, the depth format, which is desc->format; a colour image is
 *   never created typeless here. A named format other than the image's is
 *   not refused (no backend checks the field; see "For the user" in the
 *   record, Q2), and its value is read as the image's format's kind.
 *
 * Nothing else in the backend changes: the render pass's CLEAR access and
 * the bundle pass's ClearRenderTargetView / ClearDepthStencilView already
 * take the caller's value (crgpud3d12renderpass.cpp), never the image's;
 * a swap chain's images are DXGI's, made with no optimized clear value
 * today and still.
 *
 * ---------------------------------------------------------------------------
 * ABI and versions
 * ---------------------------------------------------------------------------
 *
 * No ABI break: abi.txt's `struct CRGPU_CLEAR_VALUE size=20 align=4` and
 * `struct crgpu_image_desc size=80 align=8`, their fields and every
 * function, are unchanged; ./check.sh abi stays clean and --update-abi has
 * nothing to write. A behaviour change on D3D12 only, before 1.0, under
 * 0.7.0 untagged: a caller whose desc leaves clear_value.format UNKNOWN on
 * an attachment image gets no optimized clear value where it got (0, 0, 0,
 * 0), or depth 0 and stencil 0, before. So such an image cleared to zero
 * goes from D3D12's fast, silent clear to its ordinary one with the
 * expected warning (Not verified yet), every frame it is cleared; one
 * cleared to another value only changes its warning's text. The commit
 * lists it as a behaviour change, not an ABI break.
 * What 1.0 freezes: the meaning of UNKNOWN here, with the layout already
 * frozen. Built in the same change as card A100's (a) and every caller's
 * naming of the values it clears to (S117 a; the sites are in the
 * workspace's record, lens 4), so no zero clear starts warning in between.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each is built with the draft)
 * ---------------------------------------------------------------------------
 *
 * In tests/crgpu_objects_test.c, on every adapter, over images of 16 by
 * 16 whose clear value names what the test clears them to ((0.2, 0.4, 0.6,
 * 1.0); depth 0.5, stencil 0x5A) or names none (clear_value.format
 * UNKNOWN, the rest zeroed). Formats: R8G8B8A8_UNORM as COLOR_ATTACHMENT;
 * D32_FLOAT as DEPTH_STENCIL_ATTACHMENT, and with SAMPLED (D3D12's typeless
 * branch); D24_UNORM_S8_UINT, else D32_FLOAT_S8X24_UINT (Metal maps no
 * D24S8), as the adapter's capabilities allow (skipped, and said, if
 * neither). TRANSFER_SRC, and a copy back, only where the format has
 * CRGPU_FORMAT_CAPABILITY_COPY (never the stencil formats). Each image
 * committed and once placed in an attachment-images heap (both callers of
 * crgpu_d3d12_get_image_clear_value()), each placed one first cleared
 * whole, every aspect. Each cleared by a pass's CRGPU_LOAD_OP_CLEAR (on
 * D3D12, BeginRenderPass, crgpud3d12renderpass.cpp 862) and by
 * crgpu_command_list_clear_color_attachment() /
 * _clear_depth_attachment() (ClearRenderTargetView / ClearDepthStencilView,
 * 925 to 1015).
 * 1. clear_value_named(), in the main run: the named images; every create
 *    succeeds (a wrong Format on a typeless resource fails D3D12's), every
 *    texel copied back is the cleared value, and every backend is silent
 *    (D3D12: no [820] or [821]).
 * 2. --provoke-clear-without-value, a ctest of its own (the form of
 *    crgpu_read_only_depth_misuse; the main run stays silent, its warnings
 *    fatal): the unnamed images, cleared; texels as in 1;
 *    crgpu_image_get_desc() hands back UNKNOWN. On D3D12 (#if
 *    CRGPU_COMPILE_D3D12_API; the first C caller of d3d12.h's C interface,
 *    with COBJMACROS and the info queue's IID from dxguid, written, not
 *    compiled), with an ID3D12InfoQueue from crgpu_get_d3d12_device() (the
 *    debug layer on; else said and skipped): storage cleared before each
 *    clear and read after its submit and wait. Each Clear*View stores
 *    [820] / [821], text not the mismatch's (expected "did not pass any
 *    clear value"); through BeginRenderPass, what it stores is recorded,
 *    not asserted. Both Not verified yet. Vulkan and Metal only draw.
 * Seen failing: steps 1 and 2 pass before and after on Vulkan and Metal
 * (the field is unread there); they hold that nothing else moves. Only
 * step 2 on D3D12 tells the change apart (before it, an optimized value of
 * 0 against clears to 0.2 and 0.5 stores the mismatch's text), and it runs
 * only at a Windows pass at the user's call (X65): there, once on the
 * parent commit, then on the change; Not verified yet. The build machine
 * (Fedora, RADV) runs the Vulkan half; Metal's runs at the Mac's port
 * pass.
 * The misuse harness and cr_noalloc_tests need nothing new: no call, check
 * or allocation changes.
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - D3D12: ID3D12Device::CreateCommittedResource and CreatePlacedResource
 *   (pOptimizedClearValue: set to nullptr for a buffer, and for a texture
 *   with ALLOW_RENDER_TARGET or ALLOW_DEPTH_STENCIL the value most often
 *   cleared to; a texture without either flag refusing one is recalled,
 *   and the backend never passes one there: both come from the usage);
 *   D3D12_CLEAR_VALUE (Format must match the view the clear uses, a typed
 *   format for a typeless resource); ClearRenderTargetView and
 *   ClearDepthStencilView ("optimized clear values" and the slow path).
 *   The debug layer's message for a resource with none: one public quote
 *   (DingoEngine issue #236 and its fix, PR #264), not Microsoft's; Not
 *   verified yet.
 * - Vulkan: no optimized clear value in VkImageCreateInfo (nor in
 *   VK_EXT_image_compression_control, which picks a compression, not a
 *   value; recalled); a clear's value is VkRenderingAttachmentInfo's
 *   clearValue or vkCmdClearAttachments'. The backend doesn't read it.
 * - Metal: no optimized clear value in MTLTextureDescriptor; a clear's
 *   value is the pass's (clearColor, clearDepth, clearStencil; the nearest
 *   option, allowGPUOptimizedContents, takes no value; recalled).
 *   The backend doesn't read clear_value.
 */

#ifndef CRGPU_CLEAR_VALUE_DRAFT_H
#define CRGPU_CLEAR_VALUE_DRAFT_H

#include "crgpu.h"

/* Nothing to declare: every item above is [CHANGED] text on a declaration
 * crgpu.h already makes, or D3D12's backend. */

#endif /* CRGPU_CLEAR_VALUE_DRAFT_H */
