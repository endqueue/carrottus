# Carrottus

Hardware Abstraction Layer (HAL). This is a from-scratch
translation layer over GPU, file system, memory, network, and audio primitives — a general HAL,
not a GPU library with utilities bolted on. See `../CLAUDE.md` (the `eqdev` workspace
root) for how this repo fits into the workspace; this file covers
conventions specific to working inside `carrottus` itself. `STATUS.md`
says what is built and run where, and what is missing; `MATURITY_TODO.md`
is the plan for bringing the parts written before these rules up to them.

**Conventions:** @../CONVENTIONS.md (imported whole: this repository's
public API is tier 1 work; the workspace `CLAUDE.md`, "Tooling", says how
it is enforced).

## The one rule everything else follows

**Carrottus is pure mechanism, no hidden policy.** It translates a platform/GPU API into a
consistent C interface and stops there. Every choice is visible and the caller's
(card S2): where a behaviour must exist at all, such as
where validation messages go, the caller supplies it. It never makes a decision on
the caller's behalf, never has a default that hides a choice, and holds no global state.

- Expose enumeration/query functions so the caller can inspect and
  decide — `crgpu_adapter_enumerate`, not `crgpu_select_best_device`.
- No "convenience" fallback that picks something for the caller. If a change feels
  like it wants one, that decision belongs to the caller, not here.
- If a bug turns out to be Carrottus silently defaulting instead of translating a
  caller-supplied parameter (e.g. `crgpu_image_view_create` once hardcoded
  `VK_IMAGE_ASPECT_COLOR_BIT` regardless of what the caller asked for), that's a
  design-principle violation, not just a bug — fix it by passing the real parameter
  through, not by adding a special case.
- Handles the caller owns, a change made on both sides of a layer, and
  never naming the caller: the workspace `CLAUDE.md`, "Architecture".

## Module map

Every module returns the shared `CR_RESULT` enum (`crcore.h`) rather than
inventing its own error convention.

| Module | Header | Prefix | Backends |
|---|---|---|---|
| Carrottus GPU | `crgpu.h` | `crgpu_` | Vulkan, D3D12, Metal |
| Carrottus Files | `crfiles.h` | `crfiles_` | Windows, Linux, macOS |
| Carrottus Memory | `crmemory.h` | `crmem_` | Windows, POSIX (Linux + Apple, one file) |
| Carrottus Net | `crnet.h` | `crnet_` | TCP and UDP sockets: Winsock2, BSD sockets (Linux + Apple, one file). HTTP + WebSocket: WinHTTP, libcurl, NSURLSession. The interface listing: getifaddrs (Linux + Apple), GetAdaptersAddresses. Service discovery: dns_sd (Apple), Avahi (Linux), Windows' DNS-SD calls; 0 on Android and watchOS |
| Carrottus Audio | `craudio.h` | `craudio_` / `CR_RESULT_SAUD_*` | WASAPI (Windows), ALSA (Linux), CoreAudio (macOS), RemoteIO (iOS and iPadOS: `craudioremoteio.c` and the session half `craudiosession.m`); an argument-checking stub where no API is compiled in (watchOS) |
| Carrottus Input | `crinput.h` | `crinput_` / `CR_RESULT_CRINPUT_*` | GameController (macOS, iOS, iPadOS), evdev (Linux), GameInput (Windows). With no API built in, no instance can be made |
| Carrottus Core | `crcore.h` | `cr_` / `CR_RESULT` | platform-agnostic |
| Carrottus Perf | `crperf.h` | `crperf_` | Windows, Linux, Apple |
| Carrottus Random | `crrandom.h` | `crrandom_` | `BCryptGenRandom` (Windows), `getrandom` (Linux), `SecRandomCopyBytes` (Apple). The operating system's secure random bytes, one call, no state: Carrottus has no generator of its own |

Carrottus GPU dominates the codebase and is where most work happens. The
others are small, focused translation shims — don't let their API surface
grow beyond what they are.

**Carrottus Net** is "move bytes," not a networking framework (message
framing, snapshot/delta semantics, host authority are all the caller's
problem). All its parts share one shape, set out at the top of `crnet.h` -
`crnet_<object>_<verb>` names, `_create`/`_destroy`, desc structs with no
defaults, one meaning for `timeout_ms` (`CRNET_NO_WAIT` stands in for a
non-blocking mode), `_abort` from any thread, and `CR_RESULT_CRNET_*`
results - so a new call follows it rather than the platform API it wraps.
- TCP addresses are `crnet_address` values, a link-local one with its
  interface (card N26). Name lookup is its own object (`crnet_resolver`,
  handing over `crnet_address` values too) because the system's lookup
  can't be time-limited or interrupted: `crnet_resolver_run` blocks in it
  on a thread the caller supplies, `crnet_resolver_wait` waits for the
  answer on another. Carrottus Net itself starts no thread, anywhere.
- The HTTP and WebSocket clients translate the platform's own client stack
  (TLS, proxies and framing are the stack's) and carry one request or one
  message, with every call blocking on the caller's thread for no longer
  than its limit.
- A connect, an HTTP start and a WebSocket send begin their step whatever
  the limit, `CRNET_NO_WAIT` included, and a later call carries it on
  (`_connect_continue`, the transfer's next call, `crnet_websocket_flush`;
  resumable starts, `crnet_resumable_draft.h`): `CR_RESULT_NET_TIMED_OUT`
  always leaves the object usable, and HTTP transfers and connecting
  sockets go in a wait set, so a caller that makes no thread drives
  everything from its own update.
- HTTP is a streaming transfer (`crnet_http_transfer`: start, send the body
  in pieces, receive the response, recv its body in pieces) - nothing of
  the caller's is buffered in Carrottus Net, and there is no one-shot
  request to add back.
- Each backend keeps the caller's time limit itself, as the whole call's
  allowance, with the stack's own timers switched off - don't hand a limit
  to WinHTTP/NSURLSession/libcurl, they each mean something different by
  it - and each blocking call can be ended from another thread
  (`crnet_http_transfer_abort`, `crnet_websocket_abort`).
- Which server certificates are accepted is the caller's, in a
  `crnet_tls_desc` (trust mode, DER roots, host-name switch, SHA-256
  public-key pins) given per HTTP client and per WebSocket connect; a
  zeroed one is the stack's own check.
- A failure's `CR_RESULT` is portable and the platform's own number behind
  it is not, so each object keeps the latter in a `crnet_error` for its
  `_get_error` - for logs, never for deciding what to do - and a backend
  records it at the point it returns the failure (`crnet_error_record`).
- Waiting on several objects at once is a `crnet_wait_set`
  (`src/net/crnetwaitset.c`, one `poll()`-based file for every platform):
  it only says which objects are worth calling, and the caller still makes
  the ordinary calls with `CRNET_NO_WAIT`.
- No retry, no reconnect, no cookies, no keep-alive pings, and nothing that
  knows what a status code or a message means.
- What is the same on every stack is written once: the HTTP transfer's
  order of use, checks and header storage in `src/net/crnethttp.c`, with
  each stack behind the `crnet_http_backend_*` functions of
  `src/net/crnetshared.h`; the interface listing, UDP and discovery each
  have a front end holding every check once (`src/net/crnetinterfaces.c`,
  `crnetudp.c`, `crnetdiscovery.c`) with each platform behind its verbs in
  `crnetshared.h`. A new rule about a transfer goes in the front end, not
  in three backends.
- Parts a platform doesn't allow are compiled out by `CRNET_EXT_TCP` /
  `CRNET_EXT_WEBSOCKET` (both 0 on watchOS) - test those, never a
  platform's name.

**Carrottus Memory** is the platform's virtual memory a page at a time
(reserve, commit, decommit, release), not an allocator: alignment, growth
and zeroing are the caller's (`MATURITY_TODO.md`, item 3). Nothing is
rounded - a size or address that isn't a page multiple is refused - and a
committed page reads zero on every backend, after a decommit too (POSIX
decommits by mapping fresh pages over the range, since Apple's
`MADV_DONTNEED` keeps contents). The checks are in the front end,
`src/crmemory.c`, and each backend only implements
`src/memory/crmemoryshared.h`.

**Carrottus Files**' checks are all in the front end (`src/crfiles.c`);
the backends implement `src/files/crfilesshared.h` (one POSIX file for
Linux and Apple, and Windows). Paths are UTF-8 (Windows reads each as
WTF-8 and calls only the W functions). The design: `CRFILES_TODO.md`.

**Carrottus Audio** is "move PCM frames to and from an endpoint," not an audio engine: no
mixer, decoder, resampler, voices, spatialisation or volume policy (those are
the caller's). It never picks a device - the OS defaults
are reported as a property - and never silently converts a format: a stream the
endpoint can't take fails with `CR_RESULT_AUDIO_FORMAT_NOT_SUPPORTED` unless the
caller set `CRAUDIO_STREAM_FLAG_ALLOW_OS_CONVERSION`. Which native APIs are built
in is decided in `CMakeLists.txt` and published as PUBLIC
`CRAUDIO_PLATFORM_*` / `CRAUDIO_COMPILE_*` definitions, so a caller tests those
at compile time; the table is at the top of `craudio.h`.

**Carrottus Input** is "what devices are connected and what state they are in," read with
no window: gamepads only so far. Nothing that arrives as a window's event (keys,
the pointer, typed text) belongs in it, since Carrottus owns no window.
- It never picks a device or numbers players, applies no dead zone or
  curve, lists only what the platform itself presents as a gamepad (no
  table of other devices' layouts), and starts no thread: the caller
  polls. A gamepad is named by a `crinput_gamepad_id` value, not a handle,
  so that one unplugged is told apart from one still there.
- What a gamepad has beyond buttons and axes (rumble motors, battery,
  motion sensors, touch surfaces, lights, labels) is a per-device feature
  bit, and asking for one it lacks is `CR_RESULT_INPUT_FEATURE_NOT_PRESENT`,
  never a silent no-op. Outputs are set and held, with no durations or
  patterns; motion is every sample between two polls, raw, in one stated
  frame, with no orientation worked out; labels are only the platform's
  own words, and no table of devices or button art lives here. A
  platform's own button code is passed on as the platform names it.
- The public API is one front end, `src/crinput.c`: every argument check
  and the table of gamepads and ids are there, once, and a backend only
  finds devices and reads them into the front end's records through the
  verbs listed in `src/input/crinputshared.h`. A new rule about a call
  goes in the front end, not in each backend.
- Any number of native APIs may be built into one build, and the caller's
  `native_api` chooses between them, so the front end dispatches on it
  with one `switch` per verb, never a function-pointer table. The backends
  are part of the front end's translation unit: `src/crinput.c` includes
  each one built in (CMake compiles none of them alone, and the front end
  is compiled as Objective-C where GameController is in), and each defines
  its verbs as `crinput_<api>_<verb>` with `CRINPUT_BACKEND_FUNCTION`,
  static and forced inline into its case. A dispatched call is then a
  compare and a branch, with no call. A function the compiler can't
  inline fails the build (always_inline on clang and GCC, C4714 as an
  error on MSVC), except that MSVC inlines nothing at `/Ob0`, its Debug
  default.

## Carrottus GPU conventions

- **Opaque handles only.** Every resource type (`crgpu_instance`, `crgpu_device`,
  `crgpu_buffer`, `crgpu_command_list`, ...) is a forward-declared pointer with no
  caller-visible fields. Backend-private struct layout lives in an internal header per
  backend (`crgpuvulkan.h`, `crgpud3d12.hpp`) — never in the public `crgpu.h`.
- **Dynamic rendering, not render-pass objects, as the default path.**
  `crgpu_command_list_begin_rendering`/`cmd_end_rendering` replaced the
  renderpass concept. Don't reintroduce a `VkRenderPass`/`VkFramebuffer`-style object
  into the public API as the default — D3D12's backend already emulates this begin/end
  shape on top of its native render-target-view binding, not the other way around.
  **Decided, not built (card S78, below):** a device without dynamic
  rendering (Vulkan below 1.3 without `VK_KHR_dynamic_rendering`: older
  Android phones, watches) is a run-time fact, reported as
  `CRGPU_FEATURE_DYNAMIC_RENDERING`'s absence, never a build switch. On such
  a device the caller hands over two objects of its own on every backend, a
  render-pass layout and a framebuffer, and the begin/end calls keep their
  shape. Those objects need a real owner for their lifetime (creation,
  caching, rebuilding on a resize): a private Carrottus-side cache keyed on
  attachment sets would be exactly the hidden global state and hidden
  decision the zero-policy rule above forbids, so the owner is the caller.
- **`CRGPU_EXT_*` gates a capability gap between backends; `CRGPU_LEGACY_*`
  is reserved for a real legacy backend (OpenGL, below; card S78 Q6), and
  gates nothing today.**
  Both are compile-time macros in `crgpu.h`, computed once and gated on everywhere
  else — never scatter a raw `#if !CRGPU_COMPILE_<BACKEND>` check across call
  sites; if a second backend later lacks the same thing, that should be a one-line
  edit to the macro's own definition, not an audit of every use site. They answer
  different questions and must not be conflated:
  - `CRGPU_EXT_<NAME>` gates a capability that some `GRAPHICS_BACKEND` choices
    don't implement at all (bindless is the reference example —
    Metal needs a `MTLHeap`-backed allocator it doesn't have yet). Define it `1` only
    when a backend that implements it is the one compiled in
    (`CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API`-style), `0` otherwise,
    and wrap the entire public function/type group in `#if CRGPU_EXT_<NAME>` so
    calling it against a build that lacks it is a compile/link error, not a silent
    no-op or a runtime NULL surprise discovered on the wrong platform.
  - An `EXT` macro says what the backend in this build implements and
    nothing about any GPU, and every one's comment says so. Where support
    also varies by GPU it pairs with a `CRGPU_FEATURE_<NAME>` bit in an
    adapter's `supported_features` (and the device's features when the
    device was created with it), and with a
    `CR_RESULT_GPU_EXT_<NAME>_NOT_SUPPORTED` in `crcore.h`, meaning "the
    device wasn't created with the feature". The bits are always defined,
    never inside an `#if`; a bit whose macro is 0 is never in any adapter's
    supported features. Don't assume `CRGPU_EXT_<NAME> == 1` means a given
    device can use it. Two exceptions:
    `CR_RESULT_GPU_EXT_DEPTH_BOUNDS_TEST_NOT_SUPPORTED` exists and is
    returned nowhere, since a pipeline's `depth_bounds_test_enable` is
    masked on a device without the feature (the pipeline behaves as if it
    is false, as `crgpu.h` states); and `CRGPU_EXT_BUNDLES` has no bit or
    paired result, since every GPU of a backend that implements bundles
    records them.
  - A macro may be 1 on every backend and still need the full `EXT`
    treatment for per-GPU support: `CRGPU_EXT_MESH_SHADING` and
    `CRGPU_EXT_RAY_QUERY` are this flavour. Each backend reads the
    feature when the instance lists its adapters (Vulkan probes the
    extension and its feature struct, D3D12 its `OPTIONS` tier, Metal its
    family) and enables it at device creation only for a device created
    with the bit.
  - An `EXT` has to stay a narrow, self-contained island (a handful of
    types/functions) — if gating a capability would mean wrapping most of
    `crgpu_command_list_*` or another load-bearing chunk of the header, that's a sign the
    backend needs its own `GRAPHICS_BACKEND` entry instead of an `EXT` flag draped
    over nearly everything. `CRGPU_EXT_DESCRIPTOR_SETS`/`CRGPU_EXT_SUBPASS_MERGING`
    (see the OpenGL note below) are the next likely candidates whenever their
    real API surface gets built.
  - **An `EXT` is named for its capability, never for a platform or an API**
    (card S15): `CRGPU_EXT_BUNDLES`, not `D3D12_BUNDLES`, even where one
    backend is the only one that has it today. Another backend that gains
    the capability turns the macro to 1, with no rename and no caller
    change. So S12's Apple ray tracing sibling is
    `CRGPU_EXT_RAY_FUNCTION_TABLES`, and tile shading and framebuffer
    fetch, if built (card S16), `CRGPU_EXT_TILE_SHADING` and
    `CRGPU_EXT_FRAMEBUFFER_FETCH`.
  - `CRGPU_LEGACY_<NAME>` is reserved for a real legacy backend (card S78,
    Q6 a): OpenGL, below. A device of an existing backend that lacks a
    capability (dynamic rendering on older Vulkan hardware, the motivating
    case) is not a legacy backend: the same compiled backend runs on old
    and new hardware, so the gap is a run-time device fact, reported as a
    `CRGPU_FEATURE_<NAME>` bit and chosen per device by the caller, and
    Carrottus does the mechanical work for whichever path the caller
    takes. What a build may leave out is a minimum version set by the
    caller's preset (S78 Q2, below), which only removes internal paths
    below it: the public header is the same at every floor.
- **OpenGL/OpenGL ES, if ever needed, is a fourth `GRAPHICS_BACKEND`
  (`CRGPU_COMPILE_OPENGL_API`), and `CRGPU_LEGACY_*` is kept for it** (card
  S78, Q6 a). Its gap from Vulkan/D3D12/Metal isn't one narrow fallback
  object — no true deferred command-list recording, no descriptor-set
  object, different synchronization primitives — which is a structural,
  broad difference, not a hardware-SKU fact within an existing backend.
  Express the capabilities it lacks the same way Metal's missing bindless
  is expressed today: `CRGPU_EXT_<NAME>` macros going to `0` for it
  (`CRGPU_EXT_DESCRIPTOR_SETS` is the clearest candidate), computed
  alongside Vulkan/D3D12/Metal as a genuine fourth backend choice. What
  `CRGPU_LEGACY_*` would then gate is designed with that backend; nothing
  uses the prefix before it.
- **Decided 2026-11-30 with you (card S78): version floors, and a path for
  devices without dynamic rendering.** The shape is decided; nothing is
  built. The draft and its build are owed (`CRGPU_DEVICE_TODO.md`, "A
  render-pass layout and a framebuffer for devices without dynamic
  rendering").
  - Q1 a: the shape decided now; built when Android drawing starts, after
    card S47's wait (the iPad and iPhone hosts' Step 1).
  - Q2 a: a minimum-version build option per backend, set by the caller's
    preset with no default: `CRGPU_VULKAN_MIN_VERSION` (1.1 or 1.3), the
    Apple deployment target (already set), a D3D12 minimum feature level.
    The floor only removes internal paths below it; the public header is
    the same at every floor; within it the device decides at run time.
  - Q3 a: capabilities, not versions: `CRGPU_FEATURE_DYNAMIC_RENDERING` in
    `supported_features`, enabled at device creation; the native API
    version, driver version, D3D12 feature level and shader model as new
    adapter properties, "for logs and bug reports; branch on features". A
    desktop device created without the feature runs the 1.1 path on every
    CI GPU.
  - Q4 a: two caller-owned objects on every backend, required only on a
    device without the feature: a render-pass layout (formats, samples,
    load and store ops; given at pipeline and framebuffer creation) and a
    framebuffer (views and size; given to
    `crgpu_command_list_begin_rendering`). The caller creates them and
    rebuilds them on a resize.
  - Q5: synchronization2 translated down to `vkCmdPipelineBarrier`;
    formats from `VkFormatProperties` (a bit it can't express reported
    absent, never guessed); timeline semaphores and buffer device address
    by their KHR extensions. No API change.
  - Q6 a: `CRGPU_LEGACY_*` stays reserved for a real legacy backend
    (above).
- **Backend file split mirrors the header, not guessed.** Each backend (Vulkan, D3D12,
  Metal) uses the same twelve-file-per-concern layout: `context`, `buffer`, `heap`,
  `image`, `shader`, `swapchain`, `descriptors`, `command`, `renderpass`, `native`,
  `sync`, `query`; a feature of its own may add one (each backend's
  `*raytracing` file). If `crgpu.h` grows a new
  concern, split a new file for it in every backend rather than dumping new
  functions into an existing one. What every backend checks the same way is
  written once in `src/gpu/crgpushared.c` (`crgpushared.h`), as Carrottus Net and
  Carrottus Input keep their front ends: the pipeline's output checks
  (`crgpu___internal_check_pipeline_outputs`), image sizes and blocks, copies,
  indirect dispatch, the swap chain desc and the ray tracing checks are there,
  each run before anything is recorded, in every backend's desc check.
- **A fence is a counter that only goes up, on every backend.** A submission
  signals it to a value the caller chooses
  (`crgpu_submit_desc::signal_fence_value`), `crgpu_fence_wait` waits
  for a value per fence, and there is no reset: a fence is reused by
  signaling it higher. That is `ID3D12Fence` and `MTLSharedEvent` as they
  are, and a timeline `VkSemaphore` on Vulkan - not a `VkFence`, which is one
  bit that has to be reset by hand and would make the same call behave
  differently per backend. Carrottus GPU keeps no counter of its own for a caller's
  fence; don't add one. The swap chain's own per-frame fences are internal to
  each backend (plain `VkFence`s on Vulkan, since acquire can't take a
  timeline semaphore) and are not `crgpu_fence`s: a submission reaches them
  through `crgpu_submit_desc::swap_chain`, which is also all that
  `crgpu_command_queue_submit_lists_synced` is.
- **One list of an allocator is open at a time, on every backend.** D3D12
  refuses a second (`COMMAND_ALLOCATOR_CONTENTION`, and the list stays
  closed); Vulkan and Metal would allow it, so `crgpu.h` states D3D12's
  rule for all three. A debug build keeps the open list in the allocator's
  `_open_list` and asserts in begin (bundle begin too) and in
  `crgpu_command_allocator_reset`; end and destroy clear it. Vulkan's list
  holds its allocator by value, so it keeps `_debug_allocator` for this.
- **A buffer's memory is one `CRGPU_MEMORY_KIND`, a contract and not a
  set of Vulkan property bits.** `DEVICE`, `UPLOAD`, `READBACK` and
  `DEVICE_MAPPABLE` each say what the CPU and the GPU may do with the buffer
  and which usages it may have (the table is on the enum in `crgpu.h`);
  each backend picks whatever memory keeps that contract, and the checks
  that enforce it are the same in all three. `CRGPU_MEMORY_KIND_NONE` is
  refused: a zeroed desc has not chosen. Don't add a kind, or a flag beside
  the kind, that only one API can tell apart (coherent, cached, write
  combined): the caller always calls `crgpu_buffer_flush` after a mapped
  write and `crgpu_buffer_invalidate` before a mapped read, and a backend
  that has nothing to do for one does the checks and returns. An image has
  no kind at all: it is in the device's memory and never mapped.
  `DEVICE_MAPPABLE` is the one kind a device may lack: it needs a device
  created with `CRGPU_FEATURE_DEVICE_MAPPABLE_MEMORY` and is refused with
  `CR_RESULT_GPU_MEMORY_KIND_NOT_SUPPORTED` otherwise; it has no `CRGPU_EXT_*`
  macro because every backend implements it.
- **A buffer or image desc carries no flag only one API acts on.** Don't
  bring a heap or resource flag back onto the desc (D3D12's were removed:
  Vulkan read neither, Metal ignored both). Sharing a resource across
  processes or APIs, if it is ever needed, is an `CRGPU_EXT_*` group with
  its export and import calls, which all three APIs can back. Zeroing is
  settled by rule instead of by flag: a new buffer's or image's contents are
  undefined until written, on every backend, so the D3D12 backend always
  passes `D3D12_HEAP_FLAG_CREATE_NOT_ZEROED`.
- **A heap is one device allocation; Carrottus GPU places, the caller decides where.**
  `crgpu_heap_create` makes a heap of one `CRGPU_MEMORY_KIND` and one
  `CRGPU_HEAP_RESOURCE_CLASS` (buffers, images, attachment images,
  acceleration structures);
  `crgpu_get_buffer/image_placement_requirements` ask the heap for a
  resource's size and alignment; `crgpu_buffer_create_placed/image` make an
  ordinary handle at the caller's offset, destroyed with the ordinary destroy
  call. Carrottus GPU keeps no record of what is placed where and checks no
  overlap - which heap, which offset, when to make or drop a heap are the
  caller's. Settled; don't reopen without a reason:
  - One class per heap on every backend, D3D12 tier 2 included (D3D12 tier 1
    made the rule; Vulkan never has buffers and images in one allocation).
  - The requirement queries take the heap, not the device: Vulkan folds
    `nonCoherentAtomSize` into a mappable heap's answer there, so a flush of
    one placed buffer never reaches the next.
  - Vulkan chooses a heap's memory type when it is made, from probe
    resources (`crgpuvulkanheap.c` explains which), and maps a mappable
    heap once for its life: Vulkan allows one mapping of a `VkDeviceMemory`.
  - Metal heaps are `MTLHeapTypePlacement` and hazard **tracked**, because
    this backend's barriers do nothing and rely on tracking. Metal may then
    order work on unrelated resources of one heap. Untracked heaps wait for
    real Metal barriers.
  - An image in an attachment-images heap is first written whole (a pass
    that clears it, depth and stencil both, or copies into all of it):
    D3D12's rule for placed render targets. A barrier from UNDEFINED
    records D3D12's discard on a direct or compute list since card S108;
    whether the rule relaxes for it is outside that card.
  - A debug build counts live placements per heap (atomically) and
    `crgpu_heap_destroy` asserts the count is 0.
- **Acceleration structures** (`CRGPU_EXT_RAY_QUERY`, card S12; the
  approved `crgpu_raytracing_draft.h`, R1-R8) are a handle, committed or
  placed in a heap of `CRGPU_HEAP_RESOURCE_CLASS_ACCELERATION_STRUCTURES`,
  sized by `crgpu_device_get_acceleration_structure_build_sizes()`, built
  and updated many to a call (nothing recorded on a refusal), copied,
  compacted (the size written into the caller's buffer) and ordered by a
  barrier call of their own. Carrottus GPU keeps no scratch, pool or cache
  and sets no build flag. Instances are in the device's own layout (card
  S14): a query (`crgpu_device_get_acceleration_structure_instance_layout()`)
  and a stateless CPU write of many at once; a GPU writer is the caller's,
  one per layout kind. Metal makes resident the bottom levels a top level's
  last build named (R5) wherever it is built or its set bound. An update
  is taken only of exactly its source's last layout, kept on the handle as
  values, and a build call's checks make all the room it needs, so its
  recording can't fail. The rest settled while building (cards S23-S26):
  `CRGPU_DEVICE_TODO.md`, "Hardware ray tracing".
- **Formats.** CRGPU_FORMAT is DXGI's number; ASTC LDR is numbered from
  1000, past anything DXGI numbers (card S48). Every format's layout in a
  copy is its texel block (`crgpu_format_get_texel_block()`, one table in
  `crgpuformat.c`); never size a copy from `crgpu_format_get_bit_count()`
  (0 for ASTC). What an adapter can do with each format
  (`crgpu_adapter_get_format_capabilities()`, card S51) is each API's own
  answer, read once when the instance lists its adapters, with what every
  backend masks the same way in `crgpushared.c`; Metal's is transcribed
  from Apple's "Metal Feature Set Tables" in `crgpumetalformat.m`, by
  family. Vulkan's 16-bit packed formats are DXGI's layout.
- **Dispatch, indirect.** The group counts are the caller's to keep;
  Carrottus GPU never reads, clamps or rewrites them (card A15). What a
  dispatch reads is stated once on `crgpu_command_list_dispatch()`.
- **Draws and dispatches are checked against what is bound** (cards S55
  and S56; `drafts/built/crgpu_draw_dispatch_checks_draft.h`). Every list
  keeps one 4-byte record (`crgpu___bound_state`, `crgpushared.h`: the
  graphics pipeline's kind, a compute pipeline, an index buffer), written
  by the same events at the same point of the same call on every backend:
  the union of what any API loses (Metal's ended encoders, D3D12's one
  pipeline slot), so a caller rebinds where Metal needs it on all three.
  The eight draws and dispatches return `CR_RESULT` and refuse with
  nothing valid bound, each its own code, the checks written once in
  `crgpushared.c`; a count of 0 records nothing and succeeds, after every
  check. A compute bind inside a pass and a graphics bind outside one
  (but on a bundle) record nothing. A new call that ends a Metal encoder,
  or a new bind, is an event of the record, written in every backend.
- **Native escape hatches are interop-only.** `crgpu_vulkan_natives.h` /
  `_d3d12_natives.h` / `_metal_natives.h` unwrap a handle back to its raw native type
  (`VkInstance`, `ID3D12Device14`, ...) for third-party libraries Carrottus doesn't wrap
  itself (ImGui, RenderDoc). Carrottus has no visibility into what the caller does with
  the handle afterward — that's the point, don't add tracking/validation around it.
- **Metal's natives header is not a 1:1 mirror of Vulkan/D3D12** — these asymmetries
  are deliberate, don't "fix" them thinking they're gaps:
  - No instance-equivalent accessor (`MTLCopyAllDevices()` replaces it)
  - No physical/logical device split (`id<MTLDevice>` covers both)
  - No queue-family-index accessor (Metal queues aren't partitioned into families)
  - No command-allocator accessor (command buffers come fresh from the queue each time)
  - Buffer/image views aren't distinct native types (raw offset/stride binding; a
    texture view is just another `id<MTLTexture>`)
  - No root-signature accessor (binding indices come from `[[buffer(n)]]`/
    `[[texture(n)]]` shader attributes)
  - Fences map to `id<MTLSharedEvent>` (needs CPU wait/signal/read plus
    cross-process sharing, and a submission waits on its values: card S11
    f, which removed `crgpu_semaphore`). It doesn't use `MTLFence` — that
    can't be waited on from the CPU or across command queues, and belongs in
    `crgpu_command_list_pipeline_barrier`'s implementation instead.
- **Metal: nothing the backend autoreleases may outlive the call that made
  it, and a recording that is not submitted is let go of** (card S53). A
  command buffer never committed holds its place in its queue (64 at once)
  until it is deallocated, so every encoder is made inside a pool of the
  backend's own and retained there, a list takes its buffer at each begin
  (none when created), and a list's recording (any open encoder ended,
  then the buffer released, never committed) is dropped when the list is
  begun again, its allocator reset or the list destroyed. Any new
  Objective-C call that returns an autoreleased object (an encoder above
  all) goes inside an `@autoreleasepool` of its own.
- **Metal: encoder state is set only when it changes.** Metal's validation
  refuses setting a state again, so the encoders keep what they last set
  (pipeline state, depth-stencil and rasterizer state, viewports and
  scissors, vertex buffer slots, each stage's argument buffer per set,
  depth bounds) and set only what differs. A new piece of encoder state
  does the same.
- **Metal: a set's argument buffer is laid out from every binding of its
  layout**, so a module must declare the set's whole layout: the shader
  step pads each set from Slang's reflection (`tools/crgpu_msl`), and
  Metal's pipeline creation refuses a module that differs
  (`CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH`; card S27). A combined image
  sampler's sampler sits at `CRGPU_METAL_COMBINED_SAMPLER_INDEX_BASE`
  (1024) past its texture's binding, so a layout with a combined binding
  refuses a binding at or past 1024.

### Threads in Carrottus GPU

**Carrottus locks what it hides; the caller synchronizes the handles it
holds.** State the caller can't see is Carrottus GPU's to guard, on every
backend: the bindless slot table, an adapter's one-device claim (an atomic
exchange), a device's descriptor budget, D3D12's shared descriptor heaps
and indirect signatures. Handles the caller holds are the caller's: a
queue, like a command list, allocator or swap chain, is used by one thread
at a time, on every backend, and Carrottus GPU takes no lock for it
(`crgpu.h`, `crgpu_command_queue_submit_lists`). A lock there would be a
decision made for the caller, and a hidden stall: a present or wait-idle
holding it blocks every other thread's submit.
- Submit, `crgpu_command_queue_submit` (which the synced submit goes
  through), wait-idle and present bracket their use of the queue with a
  debug-build counter (`crgpuvulkan___queue_enter`,
  `crgpu_d3d12___queue_enter`, `crgpumetal___queue_enter`) that asserts
  when two threads are in one queue at once; nothing in release. Metal
  also uses its queue on its own when a swap chain is made and when a list
  takes its command buffer; Metal's queue allows that from any thread.
- Nothing is made later: the instance lists its adapters when it is
  created and never changes the list, so every adapter call is lock-free;
  a device's queues and bindless table are made by `crgpu_device_create`,
  before the device is handed out, and read with no lock after.
- The device's pipeline-making calls (shader modules, set layouts,
  samplers and pipelines, made and destroyed; card S100) may overlap any
  call on the device but its destroy, a rename included. So a Vulkan object
  copies its device through `crgpuvulkan___device_copy()`, never
  `= *device`, which reads the name; D3D12's message callback reads a copy
  of the name made with the device; D3D12's root signature serializer has
  a lock of its own; and no lock is held around a compile or the caller's
  allocator.
- Bindless registering and unregistering hold the bindless state's lock
  (Vulkan's `cr_mutex` across the `vkUpdateDescriptorSets` too, since the
  set is externally synchronized; D3D12's around its slot stacks, with the
  `Create*View` writes outside it, as D3D12 allows).
- D3D12's indirect command signatures: the two tightly packed ones are
  made with the device (so the common case takes no lock); any other
  stride's in `_indirect_signatures`, mutex-guarded, made at first use;
  all released with the device.

## Code conventions

What CONVENTIONS.md's "Each library's own names" lists for carrottus is
spelled out here.

- **The version is written once, in `crcore.h`** (`CARROTTUS_VERSION_MAJOR`/
  `_MINOR`/`_PATCH`). `CMakeLists.txt` reads
  those three lines for `project(VERSION)`, and `cr_get_version()` returns
  what the library was built with. One version for the whole library;
  what each part promises is the table in the header's "Version" group.
  A chained struct's comment says "Since X.Y.Z". carrottus refuses no caller
  for its version: comparing is the caller's.

- **Every struct that may grow starts with a `base`** (`CR_STRUCT_BASE`,
  or `CR_STRUCT_BASE_OUT` for one Carrottus fills in; `crcore.h`). Every
  other public struct has a `/* Frozen: ... */` line above its `typedef`.
  A released layout never changes: a new field is a new struct chained on.
  A call checks a based argument with `cr_struct_check` /
  `cr_struct_out_check` (`src/crstructbase.h`) right after its null
  check, in every backend. The plan and the rules are in
  `STRUCT_BASE_TODO.md`; `check.sh struct-bases` checks the headers' side.

- **Argument checks are one `if` per distinct return.** They sit at the top of
  the function, in parameter order, before any allocation or platform call, and
  each returns the `CR_RESULT` that names exactly what was wrong:

  ```c
  if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
  if (!desc) return CR_RESULT_NULL_DESC;
  ```

  Conditions that would return different values are never joined. A joined check
  can only return one code, so the caller can't tell which argument failed, and
  Carrottus's job is to report the fact, not a summary of it.
- **Conditions may be joined with `||` when every one of them leads to the same
  return** - the same `CR_RESULT`, or the same `bool`, null or plain `return`
  from a `void` function:

  ```c
  // device null: stops at !device, device->_bindless is never read.
  if (!device || !device->_bindless) return;
  // path null: stops at !path, path[0] is never read.
  if (!path || !path[0]) return false;
  ```

  `||` evaluates left to right and stops at the first true condition, in every C
  and C++ standard, so a later condition may rely on an earlier one: put the
  pointer check before the check that dereferences it.
- **Conditions may be joined with `&&` when the branch needs all of them to
  hold.** `&&` evaluates left to right as well and stops at the first false
  condition, so each condition guards the ones after it:

  ```cpp
  // result null: stops at result, GetErrorBuffer is never called.
  // GetErrorBuffer fails: stops there, errors is never read.
  // errors null: stops at errors, GetBufferSize is never called.
  if (result && SUCCEEDED(result->GetErrorBuffer(&errors)) && errors && errors->GetBufferSize())
  	printf("crgpu: DXC compile failed (%ls): %s\n", profile,
  	    (const char *)errors->GetBufferPointer());
  else
  	printf("crgpu: DXC compile failed (%ls): hr=0x%08lx\n", profile, (unsigned long)hr);
  ```

  Any condition being false takes the same `else`, which is what makes joining
  them correct. If two of them need different handling, they are separate `if`s.
- The shared return must be the right one for each condition on its own. Don't
  choose a vaguer code so that two checks can share a line; if one of them later
  earns a more specific code, split the line then.
- Some existing code joins checks that should return different codes. Split one
  only when you are already changing that function.
- **A function returns the same value for the same condition in every backend.**
  The header declares it once and the caller cannot see which backend is linked,
  so a null argument, a zero count or an out-of-range index gets the same result
  from all of them. That means the same checks, returning the same codes, in the
  same order - order matters, because it decides which code comes back when two
  arguments are wrong at once.

  ```c
  // crgpu_command_queue_submit_lists_synced, identical in Vulkan, D3D12 and Metal.
  if (!queue) return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
  if (!cmd_lists) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
  if (cmd_list_count == 0) return CR_RESULT_ZERO_SIZE;
  if (!swap_chain) return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
  ```

  This covers every kind of return, not only `CR_RESULT`: where one backend
  returns `false`, null or 0 for a condition, the others do too, and a `void`
  function that returns early in one returns early in all. Where the
  backends still differ is listed in `STATUS.md`.
- A check is changed in every backend in the same change. If the backends
  already disagree, decide which answer is correct and move all of them to it;
  the reference backend is the one to build against first, not the one that wins
  a disagreement.
- **Where the graphics APIs behave differently underneath, the header states
  one rule that holds on all of them, and every backend is held to it.** The
  rule is the narrowest contract every API can keep: what one API preserves
  and another doesn't is declared undefined for the caller, not exposed as a
  per-backend difference and not papered over with emulation. It is written
  in the function's comment as a rule the caller follows, not as a note on
  what each API happens to do.

  `crgpu_command_list_push_compute_constants` is the example. Vulkan keeps one push
  constant state for a command list, D3D12 keeps one for graphics and one for
  compute, and Metal has none and resends the block to an encoder. The header
  says none of that. It says:

  ```c
  /* Two rules hold on every backend, whatever the graphics API underneath
   * keeps or shares:
   *
   * - Push after crgpu_command_list_bind_compute_pipeline() and before the
   *   crgpu_command_list_dispatch() that reads the data. What a dispatch reads from a
   *   byte that has not been pushed since the compute pipeline was last bound
   *   is undefined.
   * - Graphics and compute pipelines do not have a push constant block each:
   *   after this call, what a draw reads from the block is undefined until it
   *   is pushed again with crgpu_command_list_push_graphics_constants(), and the other way
   *   round.
   */
  ```

  This is the preferred way to handle such a case. A caller that follows the
  rule gets the same result on every backend; one that leans on what a single
  API preserves is outside the contract. Reach for an `CRGPU_EXT_*` macro or
  a capability query only when a backend can't do the thing at all, not when
  the APIs merely keep different state. The fence model (a counter on every
  backend), the depth bounds range (undefined after a pipeline bind), the
  stages matched by location (declare every output from location 0 up to
  the last one read) and present scaling (one `CRGPU_PRESENT_SCALING`, with
  a query of what a surface takes) are the same idea.
- What may differ is what only one platform can produce: a failed platform call
  (`CR_RESULT_API_SPECIFIC_FAILURE`), or a feature a backend doesn't have,
  which is reported through the result code or capability query the header
  documents for it.
- **Check the handle, not what is inside it.** A create call either returns a
  fully formed object or fails and returns none: every native object the handle
  needs is created, and its result checked, before the handle is handed out. A
  function that takes a handle checks the handle argument and then uses its
  members directly.

  ```cpp
  if (!cmd) return;
  cmd->_d3d_cmd_list->SetGraphicsRoot32BitConstants(...);
  ```

  Don't add `if (!cmd->_d3d_cmd_list)` at the point of use. It can only be null
  if the create call let a half-built object out, and a check there hides that
  bug instead of reporting it. Fix the create call.
- Where it helps to state the invariant, assert it:
  `assert(cmd->_d3d_cmd_list);`. An assert documents what create guarantees and
  compiles out of release builds; it is not a substitute for checking the handle
  argument.
- The exception is a member that is created lazily, after the handle exists:
  what is keyed by a value the caller passes at a call, or belongs to an object
  the caller synchronizes (in the D3D12 backend: a command list's `_rtv_heap`
  and `_dsv_heap`, and the device's indirect command signatures of strides
  other than the tightly packed ones). Null is a valid state for those, so the
  function that uses one checks it and creates it there. Everything else a
  device needs (its queues, its bindless table, D3D12's shader-visible heaps
  and tightly packed signatures) is made by `crgpu_device_create`.
- **All of Carrottus's own memory comes from the caller's allocator** (`CR_ALLOCATOR`,
  `crcore.h`). A module's instance desc takes it, the
  instance keeps a copy, and every object made from the instance keeps a copy of
  its parent's in its head, so it frees through its own copy and no destroy call
  takes an allocator. Never `malloc`, `calloc`, `realloc`, `free` or `strdup`
  Carrottus's own memory, and no allocating `new` or `delete` in the C++ backends.
  The helpers are in `src/crallocator.h`: `CR_NEW`, `CR_NEW_ZEROED`,
  `CR_DELETE`, `CR_NEW_ARRAY`, `CR_NEW_ARRAY_ZEROED`, `CR_DELETE_ARRAY`,
  `CR_RESIZE_ARRAY`, `cr_string_copy`/`cr_string_free`, and
  `cr_allocate`/`cr_free` for an untyped blob. A size of 0 is asked for and
  freed as 1 by the helpers, so a count that may be 0 needs no case of its
  own. The allowed exceptions to `check.sh conventions` (the system
  allocator a caller may choose, memory the platform hands out,
  `d3dx12.h`) are in `check.baseline` with reasons;
  `tests/crtest_allocator.h` checks the allocator's use in a test.
- **A block is freed with the size and alignment it was allocated with.** The
  allocator is told both, so that a pool or an arena needs no header. Keep a
  capacity beside every array whose length isn't otherwise known when it is
  freed, and free it with that capacity. Two arrays that share one capacity
  are grown both or neither.
- **An array that grows is an `EQ_ARRAY` (eqstd), not a pointer, a count and
  a capacity grown by hand** (`eq::array` in the C++ backends). eqstd is a
  PRIVATE dependency of `carrottus`: no public header includes it. The
  object that owns the array keeps an `EQ_ALLOCATOR` made by
  `cr_eq_allocator(&head.allocator)` (`src/crallocator.h`) beside it, since
  the array keeps a pointer to it; every eqstd call that grows returns an
  `EQ_RESULT`, and anything but `EQ_SUCCESS` becomes `CR_RESULT_OUT_OF_MEMORY`
  (or the caller's false), the array unchanged. eqstd keeps
  `CR_ALLOCATOR`'s contract (never 0 bytes, each block freed with its size
  and alignment; an array's alignment is `EQ_ARRAY_ALIGNMENT` of the
  element's size, a multiple of its alignment). Where a growth pattern
  matters (a table sized from the capacity, a count that must fit a
  `uint32_t`), the capacity is chosen here and given to `eq_array_reserve`,
  which allocates exactly that; otherwise `eq_array_push` grows by doubling
  from 4. What still uses `CR_RESIZE_ARRAY` or a standard container is in
  `STATUS.md`; it converts when its file is next built on its platform.
- **A destroyed handle is refused in Debug** (card X16; `src/crstale.h`).
  A Debug build's `cr_object_head` holds a tag:
  `CR_BIRTH` sets it where a create fills the head, `CR_KILL` writes
  it dead at every destroy and owner release, before the allocator is
  copied out, and every public call checks each handle right after its
  null check, its own `if`, refusing as the null check does
  (`if (CR_STALE(x, "call", "x")) return ...;`, one line printed), the
  same checks in the same order in every backend. Release has no tag.
  A new handle type gets a factory in
  `tests/misuse/make_misuse_tests.py`. **A Debug destroy keeps the
  handle's block** (card X27) in its owner's quarantine (a
  list linked through the dead blocks themselves, no allocation, lock-free
  push) until the owner is destroyed, which frees each block through the
  same allocator with its size and alignment; so the tag stays dead and no
  new object is made in that memory. The owner is named at the create,
  `CR_BIRTH_IN(obj, &owner->quarantine)`, and the destroy frees with
  `CR_RETIRE` where it used `CR_DELETE` (`src/crallocator.h`; the
  owner per kind is in `src/crstale.h`): a device for what is made on
  it, the instance for devices, surfaces, files, listings, mappings and
  Carrottus Net's objects. Freed at once: roots, what an owner
  releases in its own destroy, a resolver, and a Carrottus Audio stream (the
  header doesn't say a stream goes before its instance). Still
  best effort for a handle with no owner: the misuse harness keeps its
  own block-keeping allocator for those.
- **Every handle starts with a `cr_object_head`** (`src/crallocator.h`): its
  debug name, then its copy of the allocator. A handle is freed by copying the
  allocator out of its head first, since the head is inside the memory being
  freed:

  ```c
  	const CR_ALLOCATOR allocator = buffer->head.allocator;
  	cr_string_free(&allocator, buffer->head.debug_name);
  	CR_DELETE(&allocator, crgpu_buffer_vulkan, buffer);
  ```
- **Memory the platform allocates stays the platform's.** What `realpath`,
  CoreFoundation, COM, libcurl, ALSA's `snd_*_malloc` or `getaddrinfo` give is
  freed the way the platform says; Objective-C and COM reference counts are left
  alone. So is memory a graphics driver allocates: Carrottus GPU passes Vulkan no
  `VkAllocationCallbacks`, and D3D12 and Metal take none.
- **A C++ type with a constructor:** `CR_NEW`, check the pointer, then
  construct the object in place in that memory. `CR_NEW`, not
  `CR_NEW_ZEROED`, because the constructor is what initialises it. The
  in-place form needs `<new>`.

  ```cpp
  crgpu_buffer_d3d12 *object = CR_NEW(&device->head.allocator, crgpu_buffer_d3d12);
  if (!object) return CR_RESULT_OUT_OF_MEMORY;
  object = new (object) crgpu_buffer_d3d12();
  ```

  It is destroyed the same two steps in reverse: the destructor called explicitly,
  then `CR_DELETE`, with the allocator copied out first.
- **A type with no constructor:** `CR_NEW_ZEROED`, check the pointer, and that
  is all. The zeroed memory is its initial state, and nothing is constructed. It
  is destroyed with `CR_DELETE` alone.
- "Has a constructor" includes a type that only has members which do: a struct
  holding an `eq::array` or a `ComPtr` must be constructed in place and have its
  destructor called, or those members are never set up or released. In the D3D12
  backend that is most handle structs (instance, device, queue, allocator, command
  list, buffer, image, shader module, both pipelines, fence, descriptor
  pool, swap chain). The plain ones are the buffer view, image view, sampler,
  descriptor set layout, descriptor set and surface.
- Every allocation has exactly one matching release, on every failure path as well
  as in the destroy call.
- A failed allocation is then a null pointer the function turns into a
  `CR_RESULT_OUT_OF_MEMORY`, where an allocating `new` would throw, and no
  exception may cross Carrottus's C boundary.
- Objects with no destroy call of their own are released by their owner: the
  adapters by `crgpu_instance_destroy`; a device's command queues and its
  bindless state by `crgpu_device_destroy`;
  descriptor sets by their pool, on reset and on destroy; a swap chain's back
  buffer images and views by the swap chain.
- **A debug name is copied, never kept as the caller's pointer, in every
  build.** `debug_name` fields and the name member of a handle exist in
  Debug and Release alike. Every handle that carries a name has it in its head
  (`head.debug_name`), and that member is either null or a copy Carrottus made
  through the handle's allocator. The caller may free or reuse its own string
  as soon as the call that took it returns. Storing the pointer
  (`pResult->head.debug_name = desc->debug_name;`) ties the object to memory
  Carrottus does not own.
- **`cr_debug_name_set` (`crcore.c`) is the one place a name is copied.**
  It frees the name the object had, stores a copy of the new one made through
  the head's allocator, and returns `CR_RESULT_OUT_OF_MEMORY` if the copy
  fails. A create call whose desc has a `debug_name` calls it, after the head's
  allocator is set; so does a caller renaming an object later.

  ```c
  	if (cr_debug_name_set(pResult, desc->debug_name) != CR_SUCCESS) {
  		crgpu_buffer_destroy(pResult);
  		return CR_RESULT_OUT_OF_MEMORY;
  	}
  	pResult->_desc.debug_name = pResult->head.debug_name;
  ```
- A null `debug_name` stays null: there is nothing to copy and it is not an
  error.
- The copy is the last step of the create call, after every native object
  exists, so a failed copy releases the finished object through its own destroy
  call and returns `CR_RESULT_OUT_OF_MEMORY`.
- A handle that also keeps the caller's desc (`_desc = *desc`) points
  `_desc.debug_name` at the handle's copy. The struct copy alone still carries
  the caller's pointer, and a `crgpu_get_*_desc` call would hand it back.
- **Because the setter frees the old name, a handle's name must be null from
  the moment the handle exists.** Allocate with `CR_NEW_ZEROED`, or copy from
  a zeroed struct, or value-initialise (`new (p) T()`); a handle from a bare
  `CR_NEW` sets it to null itself.
- **Whatever frees a handle frees its name first:** the destroy call, or the
  owner for a handle with no destroy call of its own (a device and its queues,
  descriptor sets, a swap chain's images, views and its own sync objects). In C++
  the name is freed before the destructor is called.
- A name that is only passed to a platform call during the create call, and not
  stored, needs no copy.

## Build system

- **Backends' languages:** Vulkan plain C23 (the reference backend: build
  against it first; D3D12 and Metal follow its shape), D3D12 C++26, Metal
  Objective-C. D3D12 pulls in Microsoft's vendored `d3dx12.h` (not
  authored here — don't "clean up" or reformat it as if it were project code).
- **eqstd** is linked PRIVATE. `CMakeLists.txt`'s `cr_add_workspace_or_fetch`
  adds the workspace's `../eqstd` checkout, edits included, when it is there
  (in its own binary dir, and only if no `eqstd` target exists yet), and
  otherwise fetches `endqueue/eqstd` at the commit pinned there (a hash,
  never a branch), so a clone of carrottus alone still builds. eqstd's own
  tests are built only when it is the top-level project. Moving the pin:
  change the hash in the call, with the code that needs the newer eqstd.
- **The shader step is `cmake/cr_shaders.cmake`, written once for every
  caller** (card X18): `cr_add_shader()` makes SPIR-V,
  Slang's reflection, DXIL on Windows, and Metal source and a .metallib
  where a .metallib is made (elsewhere Metal source only under
  `CR_SHADERS_CHECK_METAL`). `CR_SHADERS_CMAKE` names it for a
  caller's build, which wraps it and never copies it. `tools/crgpu_msl` is a program of its own for the
  build machine (ExternalProject, or `CRGPU_MSL_EXECUTABLE`), never a
  target here and never in the library; every shader step runs
  `${CRGPU_MSL_EXECUTABLE}` and names the build's own SDK and deployment
  target. Anything the file decides is read
  inside the function, not from a variable it set: it is read once, in the
  first directory that includes it.
- `GRAPHICS_BACKEND` is a single-choice CMake cache variable (`Vulkan` / `D3D12` /
  `Metal`) — there is no multi-backend build. The source list is assembled per-platform
  and per-backend *before* `add_library`, so only one backend's translation units ever
  compile in.
- `CMAKE_MSVC_RUNTIME_LIBRARY` is **not** set here (the workspace
  `CLAUDE.md`, "Build"). If you're building `carrottus` standalone rather
  than through the workspace root, set it yourself before configuring,
  matching whatever it will be linked with uses, or Debug builds will fail
  to link once combined.
- SDL3 integration is header-only glue (`crgpu_sdl3.h`) — one inline
  `crgpu_create_surface_from_sdl3` per backend (wraps `SDL_Vulkan_CreateSurface` on
  Vulkan, reads the raw `HWND` off SDL's window properties on D3D12). Don't grow this
  into a real SDL abstraction; it exists only to bridge surface creation.
- `.clang-format` is LLVM-based with tab indentation (`UseTab: ForIndentation`,
  `TabWidth`/`IndentWidth` 4), always-one-param-per-line, 160-column limit, and aligned
  consecutive assignments. Run it before committing.

### Decided 2026-11-30 with you (card X63): private backends for platforms under NDA

The shape is decided; nothing is built. A platform whose SDK is under NDA
gets a private backend, never a public one.
- Q1 a: the shape decided now; Q5's ranges reserved before 1.0; the hooks
  (Q3, Q4) built only with the first private backend, from its SDK.
- Q2 a: one private repository per platform (`platform_<name>`, cloned by
  the workspace's `sync.sh` only where its manifest lists it), a folder per
  layer inside (`carrottus/`, and the callers' own), each held to its
  layer's rules.
- Q3 a: a cache variable per layer with no default; Carrottus's is
  `CARROTTUS_PLATFORM_DIR`. `CMakeLists.txt` `include()`s a file the folder
  provides (sources, the same PUBLIC `*_COMPILE_*` definitions, toolchain
  and presets); `cmake/cr_shaders.cmake` takes a shader step from it. This
  repository names no console and holds no stub.
- Q4 a: one generic case per dispatching front end (Carrottus Input's
  `switch`es) for the private range, under `CRINPUT_COMPILE_PLATFORM`,
  calling `crinput_platform_<verb>` defined with `CRINPUT_BACKEND_FUNCTION`
  in a file `src/crinput.c` includes by a path CMake hands it.
  Single-backend front ends need only Q3; Carrottus Audio is checked when
  the draft is written.
- Q5 a: a documented range in each native-API enum a backend reports, from
  `0x10000` ("a platform's own API, named by its private build"); the
  private folder names its value in a header of its own. No public result
  codes. **Owed:** a draft reserving the ranges (tier 1), approved and
  built before 1.0. Draft: `prompts/owed_drafts_11_x63_platform_ranges.md`,
  in `prompts/owed_drafts.steps`.
  Drafted as `cr_platform_ranges_draft.h`, version 4, and approved by
  you 2026-12-17 (card S120), Q1 to Q3 as recommended; SHA-256 with
  carriage returns removed:
  `778a90bd3baa02fcdb27fd22f1aa4ce1f76022788065ebada21d1637a25ca607`.
- Q6 a: the workspace's `check.sh` reads a platform repository when it is
  checked out (layering, conventions, no writable statics; its platform
  code allowed as in this repository's backends); its `deps.lock` names the
  public commits; no public repository names a private one; built and
  tested only on a machine holding the dev kit, never a GitHub-hosted
  runner.

## Tests

- `ctest` runs the module tests, `cr_misuse_tests` and `cr_noalloc_tests`;
  the GPU tests need a GPU and no window and exit 77 (skipped) without
  one (`STATUS.md`, "Tests", names them); `crgpu_objects_test --adapter N` picks the adapter.
  Carrottus GPU's tests draw little: the rest of it is verified by the
  `crgpusamples` samples, and a call nothing above Carrottus uses is only
  as verified as its sample there.
- `crnet_test` needs a local server: run it with
  `tests/run_crnet_test.sh build-<preset>/Debug/crnet_test` (Python 3 and
  `openssl`; on Windows from Git Bash). Its `internet` part runs only by
  name. In the iOS simulator: `CRNET_TEST_LAUNCHER="xcrun simctl spawn
  booted" tests/run_crnet_test.sh build-iossimulator-metal/Debug/crnet_test`.
  `crnet_test - <part>` runs one part; the parts that need no server are
  ctests with a time limit.
- Carrottus Net's parsers of network bytes have libFuzzer targets in
  `tests/fuzz/` (the `macos-fuzz`, `linux-fuzz` and `windows-fuzz`
  presets); each also runs as a plain ctest, `<target>_replay`, over its
  seeds and every input kept in `tests/fuzz/regressions/<target>`, which
  is where a crashing input goes once fixed (`tests/fuzz/README.md`).
- `tests/` also holds hardware tests built behind `CARROTTUS_BUILD_TESTS`
  and not registered with ctest, because each needs something real:
  `craudio_sine` (an audio device and someone listening).
- Linux sanitizer suppressions are `tests/sanitizers/linux-tsan.supp`
  (`../DECISIONS.md` card S37).

## Working with in-progress changes

- If a fix/edit request touches a file that already has uncommitted work in
  progress (yours from an earlier session, or the user's own local changes),
  check `git diff` first. If the new fix's lines don't overlap that WIP, apply
  it directly to the working tree rather than isolating it on a separate
  branch/PR — that's extra ceremony for something that's going to land in the
  same working copy anyway. Only fall back to a standalone branch/PR when the
  tree is clean, or ask before proceeding if the fix's lines genuinely
  conflict with the WIP. Never discard or clobber the existing uncommitted
  work to make room for a fix.
