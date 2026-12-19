/*
 * crgpu_swap_chain_frames_draft.h - a swap chain's frames in flight are the
 * caller's number on every backend, and a swap chain's present mode is
 * taken exactly or refused, with a query of the modes a surface offers
 * (card S95).
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S95), every
 * question as recommended. Not built.
 *
 * Found by a caller porting work onto Carrottus GPU (2026-11-30 and
 * 12-01): its frames in flight never overlapped on the GPU over Vulkan,
 * and a run that asked for MAILBOX could not tell whether it got it.
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * break below is listed against the ABI snapshot (./check.sh --update-abi
 * carrottus) when built.
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (CRGPU_PRESENT_MODE, 3910 to 3957;
 * CRGPU_PRESENT_SCALING, 3974 to 4027; crgpu_swap_chain_desc, 4029 to 4115;
 * crgpu_surface_get_present_scalings(), 4117 to 4155;
 * crgpu_swap_chain_create(), 4157 to 4192; _get_desc(), 4202 to 4222;
 * _acquire_next_image(), 4224 to 4235; _present(), 4237 to 4250; the two
 * semaphore getters, 4268 to 4297; crgpu_command_queue_submit_lists_synced()
 * and crgpu_submit_desc::swap_chain, 1548 to 1630), the three backends'
 * swap chain files (crgpuvulkanswapchain.c: the present mode fallback 187
 * to 206, the image count 325, the one frame slot 411 to 470, acquire 816
 * to 853, present 855 to 887; crgpud3d12swapchain.cpp: the DXGI desc 95 to
 * 113, the frame fence 215 and acquire 249 to 271, Present 274 to 285;
 * crgpud3d12command.cpp 799, its signal; crgpumetalswapchain.m: create 185
 * to 230, acquire 375 to 418; crgpumetalcommand.m 1357 to 1408, the
 * in-flight event signalled and never waited on), the approved
 * crgpu_room_before_1_0_draft.h ((c) and (d): built on, not contradicted),
 * and CRGPU_DEVICE_TODO.md's card S13 (decided 2026-11-12, its draft not
 * written: section C below carries it, the draft's Q6).
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. Not compilable: it names types crgpu.h and
 * crcore.h declare. Result codes and any struct type are named here and
 * numbered when built.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * (A) Frames in flight. crgpu_swap_chain_acquire_next_image() "blocks while
 *     the GPU is still working on the frame slot being reused", and how
 *     many slots there are is decided by each backend, differently, and
 *     said nowhere:
 *
 *       - Vulkan: one (`max_frames = 1`, crgpuvulkanswapchain.c, 424).
 *         Acquire waits on a VkFence the previous synced submission
 *         signals, so a frame's GPU work never overlaps the next frame's
 *         CPU recording past the acquire, whatever the caller keeps per
 *         frame. The comment there says why: an old caller recorded into
 *         one allocator a frame and relied on the wait.
 *       - D3D12: one too. Acquire waits on `_frame_fence` for the value
 *         the last synced submission signalled (crgpud3d12swapchain.cpp,
 *         260).
 *       - Metal: none of Carrottus GPU's own. The in-flight MTLSharedEvent
 *         is signalled by each synced submission and never waited on;
 *         acquire blocks only in -nextDrawable, so up to the layer's
 *         maximumDrawableCount (Core Animation's default 3, never set)
 *         frames are in flight.
 *
 *     So a caller that keeps two or three frames' resources (an allocator
 *     and a fence value a frame, as Microsoft's samples do) gets no
 *     overlap on Vulkan and D3D12, and one that keeps one is unsafe on
 *     Metal. The number is a choice with a cost either way (latency
 *     against throughput), and the caller's: Carrottus' first rule.
 *
 * (B) Present modes. crgpu_swap_chain_desc::present_mode names one
 *     CRGPU_PRESENT_MODE, and what a backend does with it is decided for
 *     the caller, silently, on all three:
 *
 *       - Vulkan: a mode the surface doesn't offer becomes FIFO
 *         (crgpuvulkan___choose_present_mode_internal), and an unknown
 *         value is FIFO (`default:` in the translation).
 *       - D3D12: IMMEDIATE is Present(0, 0), which on a flip-model swap
 *         chain without DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING never tears (it
 *         replaces a queued frame: MAILBOX's behaviour); MAILBOX is
 *         Present(1, 0), FIFO's. The two are swapped in effect.
 *       - Metal: MAILBOX is refused with CR_RESULT_DESC_INVALID_PARAMETERS;
 *         IMMEDIATE is taken and presented as FIFO (displaySyncEnabled is
 *         never set: the file says "not distinguished").
 *
 *     No call says which modes a surface offers, so a caller can't choose
 *     between them, nor know what it got. And CRGPU_PRESENT_MODE_IMMEDIATE
 *     is 0: a zeroed desc has chosen tearing without saying so, the
 *     "zero is a choice" problem CRGPU_PRESENT_SCALING_NONE fixed for
 *     scaling (2026-10-23).
 *
 * (C) The image count (card S13, decided 2026-11-12 (b), its draft owed):
 *     `buffer_count` the caller's on every backend, refused outside the
 *     surface's range, with a query. It changes the same desc's contract
 *     and its callers, so it is carried here (Q6).
 *
 * ---------------------------------------------------------------------------
 * The three APIs compared
 * ---------------------------------------------------------------------------
 *
 * Frames in flight:
 *   - Vulkan has no such object: the application keeps N fences and N
 *     acquire semaphores and waits on the fence of the slot it reuses
 *     (the specification's swap chain examples, and every engine's frame
 *     loop). A binary acquire semaphore may be reused only once the
 *     submission that waited on it has completed, which a fence per slot
 *     guarantees.
 *   - D3D12/DXGI: IDXGISwapChain2::SetMaximumFrameLatency (1 to
 *     DXGI_MAX_SWAP_CHAIN_BUFFERS, 16) with
 *     DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT bounds presents
 *     queued ahead of the display (its waitable object); GPU completion
 *     is the application's fence, as Microsoft's samples' MoveToNextFrame
 *     waits on the fence value of the frame it reuses.
 *   - Metal: CAMetalLayer.maximumDrawableCount (2 or 3) bounds drawables
 *     held; -nextDrawable blocks when all are in use. GPU completion per
 *     frame is the application's (Apple's samples: a dispatch semaphore of
 *     N signalled from the command buffer's completed handler).
 *   So every API leaves the count to the application; the narrowest rule
 *   every backend can keep is "acquire waits for the synced submission N
 *   acquires back", N the caller's.
 *
 * Present modes:
 *   - Vulkan: vkGetPhysicalDeviceSurfacePresentModesKHR lists what the
 *     surface offers; FIFO is always among them (the specification).
 *     IMMEDIATE may tear; MAILBOX replaces a queued image.
 *   - D3D12/DXGI flip model: SyncInterval 1 is FIFO; SyncInterval 0
 *     without tearing replaces a frame not yet shown with a newer one
 *     (MAILBOX's behaviour; to confirm at build on the Windows port pass,
 *     in a window and in borderless and exclusive full screen); tearing
 *     needs IDXGIFactory5::CheckFeatureSupport(
 *     DXGI_FEATURE_PRESENT_ALLOW_TEARING) TRUE, the swap chain made with
 *     DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING and Present(0,
 *     DXGI_PRESENT_ALLOW_TEARING), and tears only where the window is
 *     presented independently (full screen, or an overlay plane); in a
 *     composed window it behaves as MAILBOX. Hence IMMEDIATE's contract
 *     is "may tear", which Vulkan's is too.
 *   - Metal: CAMetalLayer.displaySyncEnabled (macOS 10.13 and later) YES
 *     is FIFO, NO lets a drawable be shown at once (may tear); no MAILBOX.
 *     iOS and iPadOS have no displaySyncEnabled: FIFO only.
 *
 * ---------------------------------------------------------------------------
 * (A) and (B): crgpu.h, crcore.h
 * ---------------------------------------------------------------------------
 */

/* [CHANGED] the CRGPU_PRESENT_MODE values: 0 is no longer a mode (Q3).
 * IMMEDIATE moves from 0 to 3, appended; FIFO and MAILBOX keep 1 and 2.
 * A break: every caller naming IMMEDIATE is rebuilt (source unchanged). */
enum {
	/** Refused with CR_RESULT_GPU_INVALID_PRESENT_MODE: a zeroed desc has
	 *  not chosen. [ADDED] */
	CRGPU_PRESENT_MODE_NONE = 0,

	/**
	 * @brief Every presented image is shown, in order, each for at least
	 * one refresh of the display; a present waits while the queue of
	 * images is full. Never tears. Offered by every surface.
	 *
	 * Maps to: VK_PRESENT_MODE_FIFO_KHR (Vulkan); Present(1, 0) (D3D12);
	 * displaySyncEnabled YES (Metal, macOS; the only mode on iOS).
	 */
	CRGPU_PRESENT_MODE_FIFO = 1,

	/**
	 * @brief Shown at a refresh, never tearing; a present never waits for
	 * the display: an image presented while another waits to be shown
	 * replaces it, and the one replaced is never shown.
	 *
	 * Maps to: VK_PRESENT_MODE_MAILBOX_KHR (Vulkan); Present(0, 0) on a
	 * flip-model swap chain made without ALLOW_TEARING (D3D12); never
	 * offered on Metal.
	 */
	CRGPU_PRESENT_MODE_MAILBOX = 2,

	/**
	 * @brief Shown as soon as possible, without waiting for a refresh: it
	 * may tear. Whether it does is the presentation engine's (a composed
	 * window may show it at the next refresh).
	 *
	 * Maps to: VK_PRESENT_MODE_IMMEDIATE_KHR (Vulkan); the swap chain made
	 * with DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING and Present(0,
	 * DXGI_PRESENT_ALLOW_TEARING) (D3D12); displaySyncEnabled NO (Metal,
	 * macOS only). [CHANGED] was 0.
	 */
	CRGPU_PRESENT_MODE_IMMEDIATE = 3,
};

/* [ADDED] */
/**
 * @brief A set of present modes, one bit each: bit `1u << m` for
 * CRGPU_PRESENT_MODE `m`. Reported by crgpu_surface_get_present_modes().
 * @see CRGPU_PRESENT_MODES_Constants
 */
typedef uint32_t CRGPU_PRESENT_MODES;

/* [ADDED] */
/**
 * @name Present mode bits
 * @anchor CRGPU_PRESENT_MODES_Constants
 * Each bit is `1u <<` its CRGPU_PRESENT_MODE value, so a mode found in a
 * set is `(modes >> mode) & 1`. A mode appended later takes the bit of its
 * value.
 */
/** @{ */
enum {
	/** CRGPU_PRESENT_MODE_FIFO. Always set. */
	CRGPU_PRESENT_MODES_FIFO      = 1u << 1,
	/** CRGPU_PRESENT_MODE_MAILBOX. */
	CRGPU_PRESENT_MODES_MAILBOX   = 1u << 2,
	/** CRGPU_PRESENT_MODE_IMMEDIATE. */
	CRGPU_PRESENT_MODES_IMMEDIATE = 1u << 3,
};
/** @} */

/* [ADDED], beside crgpu_surface_get_present_scalings() and of its shape. */
/**
 * @brief Reports which present modes a swap chain on a surface may name.
 *
 * Per surface and per device, as crgpu_surface_get_present_scalings() is;
 * ask again for a surface made again. A mode reported is taken by
 * crgpu_swap_chain_create() with any `present_scaling` the scaling query
 * reports and any `fullscreen_mode`.
 *
 * - Vulkan: what vkGetPhysicalDeviceSurfacePresentModesKHR lists among
 *   the three (FIFO always). Others it lists (FIFO_RELAXED, the shared
 *   modes) are not reported: no CRGPU_PRESENT_MODE names them.
 * - D3D12: FIFO and MAILBOX always; IMMEDIATE where
 *   IDXGIFactory5::CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING)
 *   reports TRUE.
 * - Metal: FIFO; on macOS also IMMEDIATE.
 *
 * @param[in]  device    Device a swap chain would be created on.
 * @param[in]  surface   Surface it would present to.
 * @param[out] out_modes Receives the CRGPU_PRESENT_MODES bits the surface
 *                       takes; never 0 on success (FIFO is always set).
 *
 * @retval CR_SUCCESS `out_modes` was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SURFACE `surface` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_modes` is NULL.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED The device was created without
 *         CRGPU_FEATURE_PRESENT.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails, or
 *         CR_RESULT_OUT_OF_MEMORY.
 */
CR_RESULT crgpu_surface_get_present_modes(
    crgpu_device device,
    crgpu_surface surface,
    CRGPU_PRESENT_MODES *out_modes);

/* [CHANGED] crgpu_swap_chain_desc: `present_mode`'s comment, and one field
 * added after `usage` (Q1: a required field, not a chained struct; the
 * struct is based and unreleased, and it already grows by a required
 * field in crgpu_room_before_1_0_draft.h (c), `color_space`). A break:
 * the struct grows 4 bytes, and every caller sets the field. */
typedef struct crgpu_swap_chain_desc {
	/* base, surface, queue, width, height, buffer_count, format: unchanged
	 * here (buffer_count's comment: section C; color_space: the room
	 * draft's (c)). */

	/**
	 * [CHANGED] comment.
	 * @brief The present mode: exactly one CRGPU_PRESENT_MODE, and one the
	 * surface offers (crgpu_surface_get_present_modes()). Required: NONE
	 * is refused. Taken exactly or refused, on every backend.
	 */
	CRGPU_PRESENT_MODE present_mode;

	/* present_scaling, fullscreen_mode, usage: unchanged. */

	/**
	 * [ADDED]
	 * @brief How many frames may be in flight on the GPU: what
	 * crgpu_swap_chain_acquire_next_image() waits for.
	 *
	 * 1 to 16. Acquire returns only once the submission synchronized with
	 * this swap chain (crgpu_command_queue_submit_lists_synced(), or
	 * crgpu_submit_desc::swap_chain) `max_frames_in_flight` presents back
	 * has completed on the GPU: with 1, the previous frame's; with 2, the
	 * one before it. Resources the caller rewrites every frame are safe to
	 * rewrite after acquire if it keeps `max_frames_in_flight` copies, one
	 * a frame slot, the slot advancing at every crgpu_swap_chain_present().
	 * Required: 0 is refused. Independent of `buffer_count`: a count above
	 * it makes acquire wait for an image instead (the presentation
	 * engine's, not Carrottus GPU's).
	 *
	 * Maps to: that many VkFences and acquire semaphores, the fence of the
	 * slot reused waited on (Vulkan); a wait on the swap chain's frame
	 * fence for the value signalled `max_frames_in_flight` submissions
	 * back, and SetMaximumFrameLatency with the same number through
	 * DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT, its waitable
	 * object waited on in acquire (D3D12); a CPU wait on the in-flight
	 * MTLSharedEvent for the value signalled that many submissions back,
	 * and CAMetalLayer.maximumDrawableCount set to the smaller of 3 and
	 * `max_frames_in_flight` + 1 (Metal; Q5).
	 */
	uint32_t max_frames_in_flight;
} crgpu_swap_chain_desc;

/* [CHANGED] crgpu_swap_chain_create()'s refusals, in the order checked.
 * After CR_RESULT_GPU_INVALID_PRESENT_SCALING (and the room draft's
 * CR_RESULT_GPU_INVALID_COLOR_SPACE), before the surface is read, written
 * once in crgpu___internal_check_swap_chain_desc():
 *
 * @retval CR_RESULT_GPU_INVALID_PRESENT_MODE `desc->present_mode` is
 *         CRGPU_PRESENT_MODE_NONE or no CRGPU_PRESENT_MODE value. [ADDED]
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS `desc->max_frames_in_flight` is
 *         0 or above 16. [ADDED]
 *
 * Then, after CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED:
 *
 * @retval CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED The surface doesn't take
 *         `desc->present_mode`: it is not among what
 *         crgpu_surface_get_present_modes() reports. [ADDED]
 *
 * [REMOVED] from CR_RESULT_DESC_INVALID_PARAMETERS's backend refusals:
 * "Metal: CRGPU_PRESENT_MODE_MAILBOX" (now the line above, as on every
 * backend for a mode not offered).
 */

/* [ADDED] crcore.h, after the last result when built (numbered then): */
	/** A swap chain desc's present_mode is CRGPU_PRESENT_MODE_NONE or not
	 * one CRGPU_PRESENT_MODE. */
	CR_RESULT_GPU_INVALID_PRESENT_MODE,
	/** The surface doesn't take the desc's present mode: it is not among
	 * what crgpu_surface_get_present_modes() reports. */
	CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED,

/* [CHANGED] crgpu_swap_chain_get_desc(): reports `max_frames_in_flight` and
 * `present_mode` as created (each the caller's, since neither is changed
 * any more). */

/* [CHANGED] crgpu_swap_chain_acquire_next_image()'s first paragraph, was
 * "Blocks while the GPU is still working on the frame slot being reused.":
 *
 * Blocks until the submission synchronized with this swap chain
 * crgpu_swap_chain_desc::max_frames_in_flight presents back has completed
 * on the GPU (nothing to wait for before that many have been made), then
 * until the presentation engine hands over an image. The frame slot
 * advances at every crgpu_swap_chain_present(), not at acquire: an acquire
 * that fails (CR_UINT32_MAX) leaves it where it was, and the caller
 * presents nothing for it.
 */

/* [CHANGED] crgpu_swap_chain_get_image_available_semaphore() and
 * _get_render_finished_semaphore(): "of the current frame slot", one of
 * `max_frames_in_flight` (the first), one an image (the second, as
 * today). Both go with crgpu_room_before_1_0_draft.h (f) when it is built;
 * the slots stay inside the swap chain then. */

/* [REMOVED] behaviour:
 * - Vulkan: crgpuvulkan___choose_present_mode_internal()'s FIFO fallback
 *   and the translation's `default:` FIFO; the fixed `max_frames = 1`.
 * - D3D12: IMMEDIATE as Present(0, 0) and MAILBOX as Present(1, 0); the
 *   single frame fence value waited on.
 * - Metal: IMMEDIATE taken and shown as FIFO; maximumDrawableCount left at
 *   Core Animation's default; the in-flight event never waited on.
 */

/*
 * ---------------------------------------------------------------------------
 * (C) The image count (card S13, decided 2026-11-12 (b)): crgpu.h
 * ---------------------------------------------------------------------------
 */

/* [ADDED], beside crgpu_surface_get_present_modes(). */
/**
 * @brief Reports how many back buffers a swap chain on a surface may have.
 *
 * Per surface and per device; ask again for a surface made again. A count
 * in [*out_min, *out_max] is taken by crgpu_swap_chain_create() with any
 * present mode and scaling the surface reports.
 *
 * - Vulkan: VkSurfaceCapabilitiesKHR::minImageCount and maxImageCount
 *   (0, no limit, reported as CR_UINT32_MAX).
 * - D3D12: 2 to DXGI_MAX_SWAP_CHAIN_BUFFERS (16), the flip model's.
 * - Metal: 1 to 1: the backend addresses one drawable at a time
 *   (maximumDrawableCount is crgpu_swap_chain_desc::max_frames_in_flight's).
 *
 * @param[in]  device  Device a swap chain would be created on.
 * @param[in]  surface Surface it would present to.
 * @param[out] out_min Receives the fewest back buffers; at least 1.
 * @param[out] out_max Receives the most; at least *out_min.
 *
 * @retval CR_SUCCESS Both were written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SURFACE `surface` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_min` or `out_max` is NULL.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED The device was created without
 *         CRGPU_FEATURE_PRESENT.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails.
 */
CR_RESULT crgpu_surface_get_image_count_range(
    crgpu_device device,
    crgpu_surface surface,
    uint32_t *out_min,
    uint32_t *out_max);

/* [CHANGED] crgpu_swap_chain_desc::buffer_count's comment, was "Typically
 * configured as 2 ... or 3":
 *
 *	The number of back buffers, within what
 *	crgpu_surface_get_image_count_range() reports. The presentation engine
 *	may make more (Vulkan's rule); crgpu_swap_chain_get_desc() reports how
 *	many were made.
 *
 * crgpu_swap_chain_create() gains, after CR_RESULT_GPU_PRESENT_MODE_NOT_
 * SUPPORTED: CR_RESULT_DESC_INVALID_PARAMETERS where `buffer_count` is
 * outside the surface's range (Metal's "buffer_count other than 1" line
 * folded into it). Vulkan asks for exactly `buffer_count`
 * (VkSwapchainCreateInfoKHR::minImageCount), not minImageCount + 1. A
 * break in behaviour: a caller asking for fewer than its surface's minimum
 * now fails. */

/*
 * ---------------------------------------------------------------------------
 * ABI breaks (listed in carrottus' .git/COMMIT_DRAFT when built)
 * ---------------------------------------------------------------------------
 *
 * - CRGPU_PRESENT_MODE_IMMEDIATE's value 0 -> 3; 0 is NONE, refused.
 * - crgpu_swap_chain_desc grows by `max_frames_in_flight` (4 bytes), a
 *   required field every caller sets (with the room draft's color_space,
 *   when that is built: one rebuild for both if built together).
 * - Behaviour: a present mode a surface doesn't offer is refused, not
 *   FIFO (Vulkan); D3D12's two modes are no longer swapped; Metal's
 *   IMMEDIATE tears where it used to vsync; buffer_count is taken exactly
 *   (Vulkan) and refused outside the surface's range.
 * Additions: crgpu_surface_get_present_modes(),
 * crgpu_surface_get_image_count_range(), CRGPU_PRESENT_MODES and its bits,
 * CRGPU_PRESENT_MODE_NONE, two result codes.
 *
 * Every caller in the workspace that makes a swap chain sets the field
 * and asks the two queries before choosing (each a decision it makes and
 * records in its own repository).
 *
 * ---------------------------------------------------------------------------
 * Tests (carrottus' own suites, each seen failing first)
 * ---------------------------------------------------------------------------
 *
 * crgpu_objects_test, on the PRESENT device and a hidden window's surface
 * it already makes (a windowless CAMetalLayer on Metal):
 *   - crgpu_surface_get_present_modes(): FIFO set, no bit outside the
 *     three; each refusal in order (NULL device, NULL surface, NULL out,
 *     a device without PRESENT). Seen failing: the call unlinked.
 *   - A swap chain of every reported mode made and its desc read back
 *     equal; a mode not reported (where one isn't: MAILBOX on Metal,
 *     IMMEDIATE where tearing isn't offered) refused with
 *     CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED. Seen failing on Vulkan
 *     against today's FIFO fallback (a surface on RADV under Wayland
 *     offers FIFO and MAILBOX: IMMEDIATE is the mode refused there, to
 *     confirm at build).
 *   - NONE and 4 refused with CR_RESULT_GPU_INVALID_PRESENT_MODE, before
 *     the surface is read (also on a device whose surface would refuse).
 *   - `max_frames_in_flight` 0 and 17 refused; 1, 2, 3 and 16 made and
 *     read back.
 *   - The overlap itself: a synced submission held on the GPU by a wait
 *     on a semaphore a second queue signals only when the test says so
 *     (the room draft's fence waits once (f) is built). With
 *     max_frames_in_flight 2, the next acquire returns while it is held
 *     (timed against a watchdog of 2 s); with 1, acquire returns only
 *     after the release. Seen failing on Vulkan and D3D12 today (one
 *     slot) for 2, and on Metal for 1 (no wait).
 *   - The image count range: min at least 1 and max at least min; a swap
 *     chain at min and at max (where max is finite) made and its count
 *     read back at least the request; min - 1 (where min is above 1) and
 *     max + 1 refused.
 * cr_misuse_tests: regenerated after ./check.sh --update-abi carrottus
 *   (two new calls; no new handle type).
 * cr_noalloc_tests: its present loop at max_frames_in_flight 1, 2 and 3,
 *   none of ours (no per-frame call is added, but acquire's wait changes).
 * carrottus/tests/run_validated.sh, both modes: synchronization validation
 *   over the present loop at 3 frames in flight (the acquire semaphores'
 *   reuse is the hazard a wrong slot count gives).
 *
 * ---------------------------------------------------------------------------
 * What each backend does
 * ---------------------------------------------------------------------------
 *
 * Vulkan: `_max_frames_in_flight` from the desc; that many acquire
 *   semaphores and fences (render-finished stays one an image). The
 *   query is vkGetPhysicalDeviceSurfacePresentModesKHR (the helper the
 *   scaling query already has). The mode is translated exactly; a value
 *   not offered never reaches it.
 * D3D12: the query reads the factory's ALLOW_TEARING support once per
 *   call. FIFO Present(1, 0); MAILBOX Present(0, 0); IMMEDIATE the swap
 *   chain made with DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING and Present(0,
 *   DXGI_PRESENT_ALLOW_TEARING) (not allowed in exclusive full screen:
 *   there Present(0, 0) tears by itself; to confirm at build). Every swap
 *   chain made with FRAME_LATENCY_WAITABLE_OBJECT and SetMaximumFrameLatency
 *   (`max_frames_in_flight`); acquire waits on the waitable object, then on
 *   the frame fence for the value `max_frames_in_flight` back.
 * Metal: displaySyncEnabled from the mode on macOS (YES for FIFO, NO for
 *   IMMEDIATE); on iOS only FIFO is reported, so nothing is set.
 *   maximumDrawableCount as above (Q5). Acquire waits on the in-flight
 *   MTLSharedEvent (-waitUntilSignaledValue:timeoutMS: where the system
 *   has it, else a notification listener the backend waits on; to confirm
 *   at build), then -nextDrawable.
 *
 * ---------------------------------------------------------------------------
 * Video
 * ---------------------------------------------------------------------------
 *
 * Video: keeps video open after 1.0. A player paces frames by the display
 * (FIFO) at low latency (max_frames_in_flight 1 or 2) and needs to know
 * what it got, which this gives; presentation timing (a time to present
 * at, when a frame was shown: VK_KHR_present_id and present_wait, DXGI's
 * frame statistics, CAMetalDrawable's presentedTime) chains onto the room
 * draft's crgpu_present_desc, untouched here. A mode appended later
 * (Vulkan's FIFO_RELAXED, say) takes the bit of its value.
 *
 * ---------------------------------------------------------------------------
 * Questions
 * ---------------------------------------------------------------------------
 *
 * Q1. WHERE THE FRAMES-IN-FLIGHT COUNT LIVES.
 *   (a) A required field of crgpu_swap_chain_desc, 0 refused.
 *   (b) A struct chained onto the desc; left out, today's behaviour. But
 *       today's behaviour differs per backend (1, 1, unbounded), so its
 *       absence would mean a default that hides a choice (rule 7).
 *   (c) No throttling in the swap chain at all: acquire waits for an
 *       image only, and the caller paces frames with its own fences. Vulkan
 *       then can't know when its acquire semaphores are free to reuse
 *       without VK_KHR_swapchain_maintenance1's present fences.
 *   Recommendation: (a). Every caller states the number it keeps
 *   resources for; the desc is unreleased and already gains a required
 *   field (the room draft's color_space).
 *
 * Q2. ITS RANGE.
 *   (a) 1 to 16, DXGI's SetMaximumFrameLatency range; Vulkan and Metal
 *       take any number (Metal's drawables limit what is held, not what
 *       is in flight).
 *   (b) 1 to 3, what any caller uses.
 *   (c) A per-surface query.
 *   Recommendation: (a): the narrowest range every API takes, no
 *   invented limit, and no query for what never varies.
 *
 * Q3. CRGPU_PRESENT_MODE_IMMEDIATE IS 0.
 *   (a) 0 becomes NONE, refused; IMMEDIATE takes 3 (a value break, every
 *       caller rebuilt, no source change).
 *   (b) Keep 0 as IMMEDIATE: a zeroed desc tears.
 *   Recommendation: (a), as CRGPU_PRESENT_SCALING_NONE was; it breaks
 *   nothing a caller writes, only its compiled value, and only before 1.0.
 *
 * Q4. THE REFUSAL CODES.
 *   (a) Two new codes, CR_RESULT_GPU_INVALID_PRESENT_MODE and
 *       CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED, as present scaling has.
 *   (b) CR_RESULT_DESC_INVALID_PARAMETERS for both, as Metal's MAILBOX
 *       refusal is today.
 *   Recommendation: (a). A caller branches on "not offered" (it chooses
 *   another mode) and on nothing else that DESC_INVALID_PARAMETERS
 *   covers; the scaling pair is the precedent.
 *
 * Q5. METAL'S DRAWABLE COUNT.
 *   (a) maximumDrawableCount = min(3, max_frames_in_flight + 1): one
 *       drawable shown, the rest in flight, from the caller's number.
 *   (b) Leave Core Animation's default (3) and say so in the contract.
 *   Recommendation: (a): every value the layer takes comes from the
 *   caller's desc; (b) is a default that hides a choice of latency.
 *
 * Q6. CARD S13 HERE.
 *   (a) Section C carries S13's decided shape (the image count query and
 *       buffer_count taken exactly or refused), one approval and one
 *       rebuild of every caller for the swap chain desc.
 *   (b) S13 keeps a draft of its own.
 *   Recommendation: (a): the same struct's contract, the same callers,
 *   and its shape already decided.
 */
