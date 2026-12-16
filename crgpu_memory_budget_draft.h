/*
 * crgpu_memory_budget_draft.h - Carrottus GPU reports how much memory the
 * graphics API offers the process on a device, and how much the process is
 * using, so that a caller can size what it streams and caches before the
 * system starts paging or refusing allocations (card S92).
 *
 * DRAFT, 2026-12-01. APPROVED 2026-12-16 by the user (card S92), every
 * question as recommended. Not built.
 *
 * Found by a caller porting work to Carrottus GPU (2026-12-01): every
 * streaming design (textures by mip, geometry by distance, a cache of baked
 * results) needs the number all three graphics APIs give and Carrottus GPU
 * doesn't. CRGPU_ADAPTER_PROPERTIES has the adapter's sizes
 * (dedicated_video_memory, shared_system_memory), read once when the
 * instance is created; those are totals, not what the OS lets this process
 * use now, and not what it uses. A caller today estimates, and an estimate
 * is wrong on every GPU shared with a compositor, a browser or another
 * application.
 *
 * Written unattended on Fedora 43 (AMD Radeon RX 7800 XT, RADV, Mesa
 * 25.3.6) against include/crgpu.h (the library's threading rule, lines 17
 * to 25; CRGPU_FEATURES and its bits, 503 to 668; CRGPU_ADAPTER_PROPERTIES,
 * 783 to 1014, its memory sizes and unified_memory 866 to 914;
 * crgpu_adapter_get_properties(), 1100 to 1125; crgpu_device_get_adapter()
 * and crgpu_device_get_features(), 1445 to 1463; CRGPU_MEMORY_KIND,
 * 2025 to 2107), include/crcore.h (CR_STRUCT_BASE_OUT; codes 201, 212,
 * 253, CR_RESULT_API_SPECIFIC_FAILURE and the struct codes), STRUCT_BASE_TODO.md (rules 1 to 8), and the
 * backends: crgpuvulkanbuffer.c (crgpuvulkan___memory_type_for_kind(),
 * which reads vkGetPhysicalDeviceMemoryProperties at each allocation and
 * chooses a type by its property flags; nothing reads a heap's budget),
 * crgpuvulkancontext.c (the device's extensions: VK_EXT_memory_budget is
 * never asked for), crgpud3d12context.cpp and crgpud3d12.hpp (the adapter
 * kept as IDXGIAdapter4, which has QueryVideoMemoryInfo; never called),
 * crgpumetalcontext.m (recommendedMaxWorkingSetSize read once, at line 54,
 * into the adapter's properties; currentAllocatedSize never read).
 *
 * No version raise while carrottus' 0.7.0 is untagged (card X2).
 * Additions only. Not compilable: it names types crgpu.h and crcore.h
 * declare. Every declaration below is marked [ADDED], [CHANGED] or
 * [REMOVED]; nothing unmarked changes. Numbers (the feature bit, the struct
 * type) are named here and numbered when built, since other drafts are
 * written beside this one.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * Memory is the one GPU resource whose limit moves while a program runs:
 * the OS gives each process a share of each memory segment and changes it
 * as other processes come and go. Past its share a process is demoted
 * (D3D12 moves its resources to system memory, a Vulkan driver evicts or
 * fails an allocation, Metal pages), and frame times fall off a cliff with
 * nothing reported. All three APIs say what the share is and what the
 * process uses; a caller that streams reads both every few frames and
 * frees before it is over. Carrottus GPU's job is to pass the two numbers
 * through, nothing more: it never evicts, never refuses an allocation for
 * being over the budget, and never estimates a number the API doesn't give.
 *
 * ---------------------------------------------------------------------------
 * The three APIs compared
 * ---------------------------------------------------------------------------
 *
 * Vulkan: VK_EXT_memory_budget (a device extension; its query is
 *   physical-device-level functionality, usable where the physical device
 *   lists it). VkPhysicalDeviceMemoryBudgetPropertiesEXT chained onto
 *   VkPhysicalDeviceMemoryProperties2 in
 *   vkGetPhysicalDeviceMemoryProperties2: heapBudget[VK_MAX_MEMORY_HEAPS]
 *   and heapUsage[VK_MAX_MEMORY_HEAPS], one entry per VkMemoryHeap, in
 *   bytes. heapUsage is this process's; heapBudget is what the
 *   implementation estimates the process can use before allocations fail or
 *   perform badly, and "may be updated periodically" (the spec's wording),
 *   read fresh at each query. Heaps are flagged
 *   VK_MEMORY_HEAP_DEVICE_LOCAL_BIT or not; a discrete GPU with resizable
 *   BAR shows a second, small device-local heap. No notification. Without
 *   the extension Vulkan core has only each heap's size.
 *   Thread: the query needs no external synchronization.
 * D3D12: IDXGIAdapter3::QueryVideoMemoryInfo(NodeIndex,
 *   MemorySegmentGroup, DXGI_QUERY_VIDEO_MEMORY_INFO *): Budget,
 *   CurrentUsage, AvailableForReservation, CurrentReservation, for
 *   DXGI_MEMORY_SEGMENT_GROUP_LOCAL (the GPU's own memory; on a UMA adapter,
 *   all of it) and DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL (system memory the
 *   GPU reaches over the bus; 0 on UMA, as Microsoft's documentation
 *   describes it - to confirm at build on a UMA adapter). Per adapter and
 *   node, for this process. IDXGIAdapter3::
 *   RegisterVideoMemoryBudgetChangeNotificationEvent(HANDLE, DWORD *) signals
 *   an event when the budget changes; SetVideoMemoryReservation asks the OS
 *   to keep a minimum resident. Every Windows 10 and 11 adapter has
 *   IDXGIAdapter3 (the backend already holds IDXGIAdapter4).
 * Metal: MTLDevice.recommendedMaxWorkingSetSize ("an approximation of how
 *   much memory, in bytes, this GPU device can allocate without affecting
 *   its runtime performance"), and MTLDevice.currentAllocatedSize (the
 *   bytes this MTLDevice object has allocated in the process). One number
 *   each: on Apple silicon all memory is one segment. On a Mac with a
 *   discrete GPU (MTLGPUFamilyMetal3 includes some), recommendedMaxWorkingSetSize
 *   describes the GPU's own memory and nothing describes the system memory
 *   it reaches. No notification (the OS's memory pressure notices are
 *   process-wide, not the GPU's).
 * Others, as remembered of each project's public API (none is on this
 *   machine; to confirm at build): D3D12 Memory Allocator's GetBudget() and
 *   Vulkan Memory Allocator's vmaGetHeapBudgets() wrap the two native
 *   queries above per segment or heap, VMA estimating from its own
 *   allocations where VK_EXT_memory_budget is absent; NVRHI and SDL_GPU
 *   report no budget. Carrottus GPU follows the native queries and, by its
 *   rule, does not estimate where VMA does.
 *
 * The common shape: per GPU, two numbers (a budget and a usage) for the
 * GPU's own memory and for system memory it reaches, read on demand.
 * Usage is always the process's own, not the device object's: on Vulkan
 * and D3D12 it counts every device the process made on that GPU, and
 * memory a driver allocated for the process (command buffers, descriptor
 * pools). Metal's alone is the MTLDevice object's.
 *
 * ---------------------------------------------------------------------------
 * The shape chosen
 * ---------------------------------------------------------------------------
 *
 * - On the device, not the adapter (Q1): the call reads what the process
 *   uses, and a feature bit asked for at device creation governs it, as
 *   every other optional capability in Carrottus GPU (CRGPU_FEATURES:
 *   "a device has exactly the features in its required_features"). Carrottus
 *   GPU allows one device per adapter, so "the device's GPU" and "the
 *   adapter" name the same memory.
 * - Two segments by name, local and non-local, in one call (Q2), each a
 *   budget and a usage: D3D12's two groups as they are; Vulkan's heaps
 *   summed by their DEVICE_LOCAL flag; Metal's one number in local.
 * - The output a based struct the caller passes (Q3), so that D3D12's
 *   reservation figures, or a per-heap breakdown, can be chained on later
 *   without a new call. Nothing allocated.
 * - A feature, CRGPU_FEATURE_MEMORY_BUDGET (Q4): absent where Vulkan's
 *   extension is, and then the call refuses; never an estimate.
 * - Polled; no notification (Q5).
 * - May overlap other calls on the device (Q6): a read, as a progress read
 *   is in the library's threading rule.
 */

/* ======================================================================== */
/* include/crcore.h                                                          */
/* ======================================================================== */

/* [ADDED] In CR_STRUCT_TYPE's Carrottus GPU block, numbered when built:
 * the next free number after the block's last (1041 today; 1036 and 1037
 * are also claimed by crgpu_format_uses_draft.h, which takes new numbers
 * when next revised). Why: the budget's output is a based struct (Q3). */
	/** CRGPU_MEMORY_BUDGET (CR_STRUCT_BASE_OUT). Since 0.8.0. */
	CR_STRUCT_TYPE_GPU_MEMORY_BUDGET = /* numbered when built */,

/* No new result code: every refusal below has one already (Q7). */

/* ======================================================================== */
/* include/crgpu.h                                                           */
/* ======================================================================== */

/* [ADDED] After the last CRGPU_FEATURE_* bit, at the next free bit when
 * built. Why: VK_EXT_memory_budget is an extension not every Vulkan driver
 * lists (most desktop drivers do; some mobile and older ones don't), so
 * whether the call answers is a fact about the adapter that some call
 * refuses without: by crgpu.h's own definition, a feature. */

/** crgpu_device_get_memory_budget(); refused with
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED on a device created without it.
 * Vulkan: the physical device lists `VK_EXT_memory_budget`, which is enabled
 * with it. D3D12: every adapter (`IDXGIAdapter3::QueryVideoMemoryInfo`).
 * Metal: every adapter (`MTLDevice.recommendedMaxWorkingSetSize` and
 * `currentAllocatedSize`). Since 0.8.0. */
#define CRGPU_FEATURE_MEMORY_BUDGET (UINT64_C(1) << /* numbered when built */)

/* [ADDED] Beside crgpu_device_get_features(). Why: the output of the one
 * new call. Based (CR_STRUCT_BASE_OUT), not frozen, so that what one API
 * alone reports (D3D12's reservation; Vulkan's heaps one by one) can be a
 * struct chained on later, as CRGPU_ADAPTER_PROPERTIES grows (Q3). */

/**
 * @brief How much memory the graphics API offers the process on a device's
 * GPU, and how much the process uses, for each of the two segments.
 *
 * Filled in by crgpu_device_get_memory_budget(). Facts only, read from the
 * graphics API at the call: Carrottus GPU computes nothing but the sums
 * named below, keeps nothing between calls, and acts on none of it. An
 * allocation over the budget is not refused by Carrottus GPU; what the
 * graphics API then does (demote, page, fail) is the graphics API's.
 *
 * **Local** is the GPU's own memory: what a CRGPU_MEMORY_KIND_DEVICE buffer
 * or image is allocated from. **Non-local** is system memory the GPU reaches
 * across the bus: where CRGPU_MEMORY_KIND_UPLOAD and _READBACK live on an
 * adapter with memory of its own.
 *
 * On an adapter with CRGPU_ADAPTER_PROPERTIES::unified_memory both segments
 * are system memory, and how the two are split is the graphics API's: D3D12
 * and Metal report all of it as local, with non-local 0; Vulkan reports its
 * heaps as the driver flags them, which may put part in each. A caller on
 * such an adapter budgets against the sum.
 *
 * A usage may be above its budget: the budget moves as other processes use
 * the GPU, and the process may already be over it when it shrinks.
 *
 * Every value is in bytes. A segment the graphics API reports nothing for
 * is 0 in both its fields, never estimated: non-local on D3D12 and Metal
 * over unified memory, and non-local on Metal over a GPU with memory of its
 * own (Metal has no query for it; Q2).
 */
typedef struct CRGPU_MEMORY_BUDGET {
	/** `type` is CR_STRUCT_TYPE_GPU_MEMORY_BUDGET; `next` is NULL (no
	 * struct is chained onto it yet; anything there is refused). The caller
	 * sets the type; Carrottus GPU fills in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** Bytes of local memory the process may use before the graphics API
	 * starts demoting or failing its allocations, as the API estimates it
	 * now. Vulkan: the sum of `heapBudget` over the heaps flagged
	 * `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT`. D3D12: `Budget` of
	 * `DXGI_MEMORY_SEGMENT_GROUP_LOCAL`. Metal:
	 * `recommendedMaxWorkingSetSize`. */
	uint64_t local_budget;
	/** Bytes of local memory the process uses now. Vulkan: the sum of
	 * `heapUsage` over the same heaps (the process's, every device on the
	 * GPU included). D3D12: `CurrentUsage` of the local group (the
	 * process's). Metal: `currentAllocatedSize` (this device's MTLDevice
	 * object's, in the process). */
	uint64_t local_usage;
	/** Bytes of non-local memory the process may use. Vulkan: the sum of
	 * `heapBudget` over the heaps not flagged
	 * `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT`. D3D12: `Budget` of
	 * `DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL`. Metal: 0 (not reported). */
	uint64_t non_local_budget;
	/** Bytes of non-local memory the process uses now. Vulkan: the sum of
	 * `heapUsage` over those heaps. D3D12: `CurrentUsage` of the non-local
	 * group. Metal: 0 (not reported). */
	uint64_t non_local_usage;
} CRGPU_MEMORY_BUDGET;

/* [ADDED] After crgpu_device_get_features(). Why: the one call; on the
 * device because the feature that governs it is the device's (Q1). Takes
 * no segment argument: both are read together, as a caller always wants
 * both and D3D12's two queries and Vulkan's one read them that cheaply
 * (Q2). */

/**
 * @brief Reads how much memory the graphics API offers the process on the
 * device's GPU, and how much it uses (CRGPU_MEMORY_BUDGET).
 *
 * Asks the graphics API at each call; nothing is cached, so two calls may
 * differ with nothing done between them (another process allocated, the OS
 * moved the budget). Cheap enough to call once a frame: no allocation, no
 * GPU work, no wait. Nothing tells the caller when the budget changes; the
 * caller reads it as often as it needs to (Q5).
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it, except crgpu_device_destroy(). It only reads, and each graphics
 * API's query needs no lock of the caller's (Vulkan's physical-device query
 * is not externally synchronized; DXGI's and Metal's properties are safe
 * from any thread) (Q6).
 *
 * Maps to: `vkGetPhysicalDeviceMemoryProperties2` with
 * `VkPhysicalDeviceMemoryBudgetPropertiesEXT` chained, its heaps summed by
 * their `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT` (Vulkan); two calls of
 * `IDXGIAdapter3::QueryVideoMemoryInfo` on node 0, local then non-local
 * (D3D12); `recommendedMaxWorkingSetSize` and `currentAllocatedSize`
 * (Metal).
 *
 * @param[in]  device     Device whose GPU to ask about. Must have been
 *                        created with CRGPU_FEATURE_MEMORY_BUDGET.
 * @param[out] out_budget Receives the four values. `base.type` must be
 *                        CR_STRUCT_TYPE_GPU_MEMORY_BUDGET and `base.next`
 *                        NULL. Left unchanged on any refusal.
 *
 * @retval CR_SUCCESS `out_budget` was filled in.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_budget` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `out_budget->base.type` is not
 *         CR_STRUCT_TYPE_GPU_MEMORY_BUDGET.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `out_budget->base.next` is not
 *         NULL: no struct may be chained onto it in this version.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED The device was created
 *         without CRGPU_FEATURE_MEMORY_BUDGET (whether or not the adapter
 *         has it).
 * @retval CR_RESULT_GPU_DEVICE_LOST D3D12 only: `QueryVideoMemoryInfo`
 *         returned `DXGI_ERROR_DEVICE_REMOVED` (the GPU was removed or
 *         reset). `out_budget` is unchanged.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE D3D12 only: `QueryVideoMemoryInfo`
 *         failed otherwise (no such failure is documented for valid
 *         arguments). `out_budget` is unchanged.
 *
 * Since 0.8.0.
 */
CR_RESULT crgpu_device_get_memory_budget(
    crgpu_device device,
    CRGPU_MEMORY_BUDGET *out_budget);

/* [CHANGED] (comment only) CRGPU_ADAPTER_PROPERTIES::dedicated_video_memory
 * and ::shared_system_memory each gain one sentence, so a reader finds the
 * new call from the old fields:
 *
 *   "A size, read once when the instance was created: not what the process
 *    may use now, which crgpu_device_get_memory_budget() reports."
 *
 * Why: the two fields are the nearest thing a caller has today, and a
 * caller sizing a cache from them is the mistake this draft removes. */

/* ======================================================================== */
/* ABI breaks                                                                */
/* ======================================================================== */
/*
 * None: additions only (a feature bit, a struct type, a struct, a call).
 * ./check.sh --update-abi carrottus lists the four additions and no break.
 * No existing struct grows.
 */

/* ======================================================================== */
/* What each backend does                                                    */
/* ======================================================================== */
/*
 * Shared (crgpushared.c): the checks in the @retval order, before the
 *   backend is called: NULL device, NULL output, the struct's type, its
 *   chain, then the device's features (crgpu_device_get_features() has the
 *   bit). The backend fills a local CRGPU_MEMORY_BUDGET and the shared code
 *   copies it out on success, so a refusal leaves the caller's unchanged.
 *
 * Vulkan (crgpuvulkancontext.c, a new crgpuvulkanmemory.c or beside the
 *   memory type choice in crgpuvulkanbuffer.c):
 *   - Adapter properties: CRGPU_FEATURE_MEMORY_BUDGET in supported_features
 *     when crgpuvulkan___extension_listed(&extensions,
 *     VK_EXT_MEMORY_BUDGET_EXTENSION_NAME).
 *   - Device creation: the extension added to the device's extensions when
 *     the feature is asked for. (Its query is physical-device-level and
 *     needs no enabled extension by the spec's rule for such functionality;
 *     enabling it costs nothing and keeps the validation layer's extension
 *     checks quiet. To confirm at build against the layer of the day.)
 *   - The call: VkPhysicalDeviceMemoryBudgetPropertiesEXT chained onto a
 *     VkPhysicalDeviceMemoryProperties2, both on the stack; for i below
 *     memoryHeapCount, heapBudget[i] and heapUsage[i] added to local or
 *     non-local by memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT,
 *     in uint64_t (no overflow below 2^64 bytes). Cannot fail.
 *   - Today's memory type choice (crgpuvulkan___memory_type_for_kind())
 *     is unchanged: Carrottus GPU still never chooses a heap by its budget.
 *
 * D3D12 (crgpud3d12context.cpp, the device's IDXGIAdapter4):
 *   - Adapter properties: the bit on every adapter.
 *   - The call: QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL,
 *     &info) then _NON_LOCAL, Budget and CurrentUsage of each. Node 0: the
 *     backend makes every device with one node mask (linked adapters are
 *     not exposed). DXGI_ERROR_DEVICE_REMOVED maps to
 *     CR_RESULT_GPU_DEVICE_LOST; any other failing HRESULT (none is
 *     documented for valid arguments) to CR_RESULT_API_SPECIFIC_FAILURE,
 *     Carrottus' code for a failed platform call, its HRESULT for S10's
 *     message callback once built (Q7).
 *     Written, not compiled here.
 *
 * Metal (crgpumetalcontext.m):
 *   - Adapter properties: the bit on every adapter.
 *   - The call: device.recommendedMaxWorkingSetSize and
 *     device.currentAllocatedSize into local; non-local 0. Cannot fail.
 *     Written, not compiled here.
 */

/* ======================================================================== */
/* Tests (written first and seen failing, as every Carrottus addition)       */
/* ======================================================================== */
/*
 * crgpu_device_test (what a device reports):
 *  1. The refusals in the contract's order, each with every earlier
 *     argument valid: a NULL device; a NULL output; a wrong base.type; a
 *     non-NULL base.next (a CRGPU_RAY_QUERY_LIMITS chained on); a device
 *     created without the feature on an adapter that has it. Each leaves a
 *     pre-filled output byte for byte unchanged.
 *  2. On every adapter: the bit is in supported_features on D3D12 and Metal
 *     always, and on Vulkan exactly when the physical device lists
 *     VK_EXT_memory_budget (the test reads the list itself).
 *  3. With the feature: local_budget above 0; local_usage above 0 (the
 *     device's own allocations, its queues and descriptor heaps, already
 *     count); on an adapter without unified_memory, non_local_budget above
 *     0 on Vulkan and D3D12.
 *  4. A 64 MiB CRGPU_MEMORY_KIND_DEVICE buffer created and bound: local
 *     usage (plus non-local on a unified-memory adapter, where the split is
 *     the API's) at least 64 MiB above the reading before it; destroyed:
 *     back within 64 MiB of the first reading. Whether each driver's
 *     heapUsage follows an allocation at once is the one thing to confirm
 *     per backend at build (RADV here; the port passes for the others); a
 *     driver that updates later is waited for by at most 10 readings a
 *     frame apart, never by a sleep.
 *  Seen failing first: the call missing (unlinked), then the Vulkan sums
 *  withheld by a one-off patch (all zeros), reverted.
 *
 * cr_noalloc_tests: the call once in each frame of its hot path: 0
 *  allocations of ours (the Vulkan structs are on the stack).
 *
 * cr_misuse_tests: regenerated from abi.txt after ./check.sh --update-abi
 *  carrottus (the new call with a NULL and a destroyed device); no new
 *  handle type, so no hand-written factory.
 *
 * crgpu_objects_test: nothing (no object is made or recorded).
 *
 * Under tests/run_validated.sh in both modes: the layer silent with the
 *  extension enabled and the query made.
 */

/* ======================================================================== */
/* Questions                                                                 */
/* ======================================================================== */
/*
 * Q1. ON THE DEVICE OR THE ADAPTER.
 *   (a) crgpu_device_get_memory_budget(device, ...), governed by the
 *       device's CRGPU_FEATURE_MEMORY_BUDGET like every optional capability.
 *   (b) crgpu_adapter_get_memory_budget(adapter, ...), with no feature to
 *       ask for: Vulkan's and DXGI's queries need only the physical device
 *       or adapter, and an adapter can be asked before a device exists.
 *   Recommendation: a. The usage is the process's on that GPU, which is
 *   only meaningful once the process has a device there; a budget read
 *   before choosing an adapter is the adapter properties' sizes' job.
 *   Metal's usage is the MTLDevice object's, which the device holds; and
 *   (a) keeps the rule that a capability used is one asked for. (b) would
 *   be the one optional query in Carrottus GPU outside that rule.
 *
 * Q2. THE SEGMENTS.
 *   (a) Two named segments, local and non-local, in one struct, Vulkan's
 *       heaps summed by their DEVICE_LOCAL flag; 0 where an API reports
 *       nothing.
 *   (b) Vulkan's heaps one by one (a count and an array), D3D12 reporting
 *       two "heaps" and Metal one.
 *   (c) A segment argument (one call per segment), refusing a segment the
 *       backend doesn't report with a new code.
 *   Recommendation: a. It is D3D12's shape and what a caller decides with
 *   (how much it may put in the GPU's memory, and how much in staging);
 *   Vulkan's second device-local heap on a resizable-BAR GPU is the GPU's
 *   own memory, rightly summed into local. (b) leaks Vulkan's heap list
 *   into a portable call, and its heap count is unbounded by the API's
 *   rules (VK_MAX_MEMORY_HEAPS is 16, an array size, not a promise); if a
 *   caller ever needs it, it is a struct chained onto this one (Q3). (c)
 *   is two calls for what is always read together, and a refusal where a
 *   documented 0 says the same.
 *
 * Q3. THE OUTPUT: BASED OR FROZEN.
 *   (a) A based struct (CR_STRUCT_BASE_OUT), nothing chained yet.
 *   (b) A frozen value struct of four uint64_t.
 *   Recommendation: a. D3D12's AvailableForReservation and
 *   CurrentReservation, and Vulkan's per-heap figures, are the obvious
 *   additions, and each would be a struct chained on; with (b) each would
 *   be a new call. The cost of (a) is one type field set by the caller.
 *
 * Q4. A FEATURE, OR ALWAYS ANSWERED.
 *   (a) CRGPU_FEATURE_MEMORY_BUDGET; without VK_EXT_memory_budget the call
 *       is refused with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED.
 *   (b) Always answered: without the extension, Vulkan reports each heap's
 *       size as its budget and 0 as its usage (or Carrottus GPU's own
 *       allocations, as VMA estimates).
 *   Recommendation: a. (b) is an estimate presented as the API's answer:
 *   a heap's size is not a budget on any GPU shared with another process,
 *   and Carrottus GPU's own count misses the driver's allocations and
 *   every other device. Carrottus never decides or estimates for its
 *   caller; a caller without the feature makes its own estimate, knowing
 *   it is one.
 *
 * Q5. A NOTIFICATION WHEN THE BUDGET CHANGES.
 *   (a) Poll only: the caller reads the budget as often as it needs.
 *   (b) A call returning whether the budget changed since the last read,
 *       backed on D3D12 by RegisterVideoMemoryBudgetChangeNotificationEvent
 *       (an event the backend registers and tests without waiting), and on
 *       Vulkan and Metal by comparing with the previous reading.
 *   Recommendation: a. Only D3D12 has an event; on the other two (b) is
 *   polling done by Carrottus GPU with a remembered previous value (state
 *   kept for the caller), and the read is cheap enough to make every
 *   frame. A caller that wants D3D12's event can be offered it later as an
 *   extension without changing this call.
 *
 * Q6. THREADS.
 *   (a) "Thread: may overlap any call on the same device ... except
 *       crgpu_device_destroy()", stated on the call.
 *   (b) The library's rule: one caller at a time on the device, so a
 *       streaming thread reading the budget is serialized with every other
 *       device call (buffer and image creation among them).
 *   Recommendation: a. The read changes nothing Carrottus GPU keeps, all
 *   three queries are safe from any thread, and the caller most likely to
 *   read it (a streaming or loading thread) is not the one creating
 *   resources at that moment. It is the kind of exception the workspace's
 *   threading rule names: a value read from another thread.
 *
 * Q7. THE CODES.
 *   Every refusal uses an existing code: 201, the null output, the two
 *   struct codes, 212 (the feature, as CRGPU_FEATURE_PASS_TIMESTAMPS and
 *   others are refused), 253 (DEVICE_LOST, D3D12's device removed) and
 *   CR_RESULT_API_SPECIFIC_FAILURE for any other failing HRESULT.
 *   (a) As written: the generic platform failure, its HRESULT for S10's
 *       message callback when Carrottus GPU has it.
 *   (b) A new code of its own for "the budget query failed".
 *   Recommendation: a; a new code for a failure no documentation
 *   describes earns nothing until one is seen.
 *
 * Video: no layout here limits video work after 1.0. Decoded frames and
 * their surfaces are allocated like any other image and counted in the
 * same segments by every API, so a player sizing its frame pool reads the
 * same budget. If D3D12's or Vulkan's video queues ever allocate from a
 * memory the two segments don't describe, Q3's chained struct carries it.
 */
