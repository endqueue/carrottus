# Carrottus: what is built, what has run, what is missing

One current-state file (moved out of `CLAUDE.md` on 2026-12-16, brought up
to date from the later records the same day). Each line is the latest
state and where it ran; the module TODOs (`CRGPU_DEVICE_TODO.md`,
`CRNET_TODO.md`, `CRFILES_TODO.md`, `CRINPUT_TODO.md`, `MATURITY_TODO.md`,
`STRUCT_BASE_TODO.md`) and the session records in `../prompts/` hold each
card's own runs. Replace a line when it changes; this file is not a log
(the history is in git).

The machines: the **Mac** (Apple M5 Pro, Metal); the **ThinkPad** (P1
Gen 5: Windows 11 with an Iris Xe, an RTX A2000 and WARP, and Fedora 44
with ANV, NVK and llvmpipe); the **Fedora desktop** (Fedora 43, RX 7800
XT on RADV), the build machine (card X64).

**The latest whole run:** every carrottus ctest on the Fedora desktop
inside a caller's suite, through 2026-12-16 (the workspace's port
passes, `../prompts/*_port_m1_fedora_record.md` to `_m3_`): none failing,
the two `crnet_discovery_library_*` cases skipped (they need `sudo -n`).
On Windows, 35 of 36 on the ThinkPad 2026-12-10 to 12 (`1b32b8d`;
`../prompts/windows_sync_followups_record.md`), `cr_noalloc_tests` the
one failing.

## Carrottus GPU's backends

- **Vulkan:** the reference backend, plain C23, complete.
- **D3D12:** complete, C++26. Takes DXIL and compiles nothing at run time
  (card A9, revised): no SPIRV-Cross and no DXC in the library since
  2026-10-31 (SPIRV-Cross is named only in comments in `src/`; it runs
  at build time for Metal's shaders, `cmake/cr_shaders.cmake`). Lists
  adapters of feature level 12_0 and up; WARP is listed as
  `CRGPU_ADAPTER_TYPE_SOFTWARE`. The tier-2 resource binding path has
  not run on any device. A Debug build registers an `ID3D12InfoQueue1`
  callback per device (`crgpu_d3d12_debug_message`) that prints the debug
  layer's corruptions, errors and warnings to stdout, as Vulkan's
  validation layer does with no messenger (until card S10's callback).
- **Metal:** all twelve backend files; 0.7.0 compiled and run on the Mac
  2026-12-04 (`cf8cf11`; `../prompts/*_m2_sync_record.md`, section 3):
  every ctest in Debug, Release, ASan and TSan, the objects and device
  tests clean under `MTL_DEBUG_LAYER`, 17 of 20 samples. The clip mode
  and a lost device (S84, S85) built 2026-11-30 (`ed72cd9`); S84's clip
  test also passes on Windows and RADV. `crgpu_command_list_blit_image`
  does only a blit that is a copy (same size, orientation and format); a
  scaling, flipping or converting one is reported and records nothing.
  `CRGPU_CULL_MODE_FRONT`, clockwise fronts and wireframe are written,
  not run.
- All three have run a caller's full renderer on real hardware (D3D12 on
  Windows, Vulkan on Linux, Metal on macOS), and callers' GPU tests and
  every `crgpusamples` sample have run under each API's validation. A
  call nothing above Carrottus uses is only as verified as its sample in
  `crgpusamples`.

### Cards by platform

| What | Mac (Metal) | Windows (D3D12, Vulkan) | Linux (Vulkan) |
|---|---|---|---|
| Ray query, `CRGPU_EXT_RAY_QUERY` (S12, S23-S26) | run 2026-11-01 | run 2026-12-10 to 12 on the A2000 (`1b32b8d`); refused on the Iris Xe | run on llvmpipe 2026-11-17 (ThinkPad, `2041c37`) and RADV 2026-11-30 (the Raytracing sample's three modes, `../prompts/crgpusamples_01_record.md`, Part 2a); ANV and NVK offer none; llvmpipe's procedural mode crashes in its JIT |
| Native shader formats (A9, S17-S22) | run 2026-11-01 | run 2026-10-31 | SPIR-V on every Fedora run since 2026-10-25; latest the desktop, 2026-12-16 |
| Shader bindings padded, Metal's mismatch refused (S27) | run 2026-11-01 | run 2026-11-02 (`test_set_bindings` on the Iris Xe, A2000 and WARP; `2b45fa3`) | `test_set_bindings` passes in the objects test (the refused modules are Metal's alone) |
| Largest image sizes (S33) | built 2026-11-15 | run 2026-11-16, 17 | run on ANV, NVK, llvmpipe 2026-11-17 and RADV 2026-11-30 (`../prompts/fedora_nightly_triage_2026-11-29_record.md`, section 8) |
| Block-compressed formats (S48) | built 2026-11-17 | D3D12 run 2026-11-29, BC on every adapter; rerun 2026-12-10 to 12 (`1b32b8d`); ASTC not drawn | BC run on RADV 2026-12-02 (`../prompts/*_fedora_desktop_record.md`, Part 1); RADV has no ASTC; ANV, NVK owed. ASTC has run on no Vulkan device |
| Dual-source blending (S50) | built 2026-11-17 | run 2026-11-29, every adapter (`2d4f7e2`) | run on RADV 2026-12-02; ANV, NVK owed |
| Per-format capabilities (S51) | built 2026-11-18 | run 2026-11-29, two fixes (`2d4f7e2`) | run on RADV 2026-12-02; ANV, NVK owed |
| Copy row length (S52) | built 2026-11-18 | run 2026-11-29 (the 12-byte texel pitch fixed, `2d4f7e2`) | run on RADV 2026-12-02 (the packed 2x1 case skipped: RADV can't make the image) |
| Indirect dispatch (A15, compute half) | built 2026-11-18 | run 2026-11-29, every adapter | run on RADV 2026-12-02, the compute-only queue family included |
| Read-only depth, stencil, dynamic uniforms, multisampling (A11, A5, A3, A4, A13) | run 2026-12-04 (`cf8cf11`, five Metal fixes; Multisample and StencilOutline checked by eye) | run 2026-12-10 to 12 (`1b32b8d`); WARP removes its device at the first depth resolve | run on RADV 2026-11-30, 12-01; rerun through 2026-12-16 |
| A pass's viewport and scissor, one rule (S110; text only) | not run: T1a to T1c owed to the Mac's pass (T2 compiled out) | not run (D3D12 owed at your call) | run on RADV and llvmpipe 2026-12-17, two provoked misuses included |
| Image barriers from the caller's old layout (S108; D3D12's enhanced barriers, the tracking removed) | unchanged backend; T3 to T7 not run (the Mac's pass) | written 2026-12-17, not compiled: built, `OPTIONS12` read and T1 to T7 run at a Windows pass (at your call) | unchanged backend; T3 to T7 run on RADV and llvmpipe 2026-12-18, one provoked misuse included |
| Equal transfer states order transfers (S109; COPY_DEST and TRANSFER_DST to themselves, D3D12's buffers on enhanced barriers) | Metal ends its blit encoder: written 2026-12-18, not compiled; T1 to T8 not run (the Mac's pass) | written 2026-12-18, not compiled: built and T1 to T8 run at a Windows pass (at your call) | Vulkan unchanged; T1 to T8 run on RADV and llvmpipe 2026-12-18, each seen failing first without its barrier, one provoked misuse included |
| A clear value of format UNKNOWN names none (S118, card A100 c; text, D3D12 passes no optimized clear value) | unchanged backend (the value is unread); the clear value tests not run (the Mac's pass) | written 2026-12-18, not compiled: built, and `crgpu_clear_without_value`'s [820] / [821] read, at a Windows pass (at your call) | unchanged backend; the clear value tests run on RADV and llvmpipe 2026-12-18 (named in the main run, none named in `crgpu_clear_without_value`), silent |
| Vertex and index binds by buffer, offset, size (A84, S97) | run 2026-12-04 (`cf8cf11`); Q4's offset alignment not confirmed, and a bind made before `crgpu_command_list_begin_rendering` is dropped (`crgpumetalcommand.m`, no render encoder yet) | run 2026-12-10 to 12 (`1b32b8d`) | run on RADV 2026-12-02, 03 (`e67fa3f`); ANV, NVK owed |

`../prompts/crgpusamples_01_not_verified.md` lists Metal's unverified
items from before 2026-12-04; it has not been worked through line by line
since that run.

### Not built, or not run

- `CRGPU_LEGACY_*`, `crgpu_framebuffer` and
  `crgpu_command_list_begin_rendering_legacy`: designed, not built
  (`CLAUDE.md`, "Carrottus GPU conventions").
- Ray tracing pipelines (`CRGPU_EXT_RAY_TRACING_PIPELINE`,
  `CRGPU_EXT_RAY_FUNCTION_TABLES`, card S12) and the indirect mesh
  dispatch (`crgpu_command_list_dispatch_mesh_indirect()`: Metal has
  indirect mesh draws from Apple9 only) are not built.
- Immutable samplers and the border colour (cards S7 and S90, built
  2026-12-19): run on Vulkan only; D3D12's static samplers and Metal's
  sampler states encoded at set creation written, not verified yet
  (`CRGPU_DEVICE_TODO.md`, S90's entry).
- A swap chain's frames in flight, present mode and image count (cards
  S95 and S13, 2026-12-18): the caller's on every backend, each queried
  and taken exactly or refused. Vulkan built and run here; D3D12's
  waitable object and tearing, and Metal's drawable count, displaySync and
  in-flight wait, are written, not yet compiled.
- One sync object since card S11 f (2026-12-18): a submission waits on
  fence values; `crgpu_semaphore` is gone. Metal's waits, a command buffer
  of their own ahead of the lists', are written, not yet run on the Mac.
- Lazily allocated transient memory (A4): Metal's memoryless attachments
  run (2026-12-04); Vulkan's not run (RADV offers none).
- Placed resources: D3D12 places every texture at 64 KiB alignment (4 KiB
  needs each format's tile shape; not done).
  `crgpu_heap_get_image_placement_requirements` aborts on Metal for an
  image past the largest size (`CRGPU_DEVICE_TODO.md`, S33; not rerun).
- A pipeline with no fragment stage, and the colour write mask (card
  S89, built 2026-12-19): run on Vulkan only; D3D12 and Metal written,
  not verified yet (`CRGPU_DEVICE_TODO.md`, S89's entry).
- Indirect draws with a count from the GPU (card S91, built 2026-12-19):
  run on Vulkan only; D3D12 written, not verified yet; Metal has none
  (`CRGPU_DEVICE_TODO.md`, S91's entry).
- The memory budget (card S92, built 2026-12-20): run on Vulkan only
  (RADV, llvmpipe); D3D12 and Metal written, not verified yet
  (`CRGPU_DEVICE_TODO.md`, S92's entry).
- Task shaders (card S93, built 2026-12-20): run on Vulkan only (RADV,
  llvmpipe); D3D12 and Metal written, not verified yet; their shaders
  through both Metal routes' source, never compiled by Metal
  (`CRGPU_DEVICE_TODO.md`, S93's entry).
- A uniform or storage write's range (card S96, built 2026-12-20): run on
  Vulkan only (RADV, llvmpipe; the over-limit refusals on llvmpipe only,
  RADV's limits 4 GiB - 1); D3D12 and Metal written, not verified yet
  (`CRGPU_DEVICE_TODO.md`, S96's entry).
- A resource shared between queue kinds (card S94, built 2026-12-20): run
  on Vulkan only (RADV's DIRECT and COMPUTE families, CONCURRENT;
  llvmpipe's one family); D3D12's simultaneous access and Metal written,
  not verified yet (`CRGPU_DEVICE_TODO.md`, S94's entry).
- Draws and dispatches checked against what is bound (cards S55 and
  S56, built 2026-12-19): run on Vulkan only; D3D12 and Metal written, not
  verified yet (`CRGPU_DEVICE_TODO.md`, S56's entry). On Metal a clear
  inside a pass still ends the pass (card S61), so a draw after it is
  refused there alone.
- Present scaling: Vulkan's swapchain_maintenance1 path runs only on a
  real surface of a device that has it (the RTX A2000); Linux (Wayland's
  free extent, X11) and D3D12's `WS_EX_LAYOUTRTL` case have not run.
- Calls no test makes: the storage-buffer and storage-image bindless
  calls and `crgpu_command_list_bind_compute_bindless_resources` (only
  `cr_misuse_tests` calls them, and no caller uses them).

### Where the backends still differ (each a gap in one backend, not a choice)

- Metal has no `crgpu_get_shader_pipeline_desc`, bundle or bindless calls.
- D3D12 returns `CR_RESULT_GPU_INVALID_IMAGE_TYPE` for an image desc
  whose `type` is not an image type (after every other check, and after
  `CR_RESULT_GPU_HEAP_MISMATCH` for a placed image); Vulkan and Metal
  don't check it.
- Geometry and tessellation (`CRGPU_EXT_GEOMETRY_SHADER`,
  `CRGPU_EXT_TESSELLATION`) are 0 on Metal.
- The draws whose count the GPU reads (`CRGPU_EXT_DRAW_INDIRECT_COUNT`,
  card S91) are 0 on Metal, which has no draw taking a count from a
  buffer.
- A shader declaring a `Texture2D` handed a 2D view of a layer past the
  first gets, on D3D12, a one-slice `TEXTURE2DARRAY` view, which D3D12
  leaves undefined (the drivers tried read it right). A caller sampling
  one layer of an array declares an array texture and passes a one-layer
  2D array view. D3D12's GPU-based validation doesn't check view
  dimensions, so a clean run doesn't settle this. A storage cube's
  `imageSize()` on D3D12 (made a 2D array) has not run.

## The other modules

- **Carrottus Net:** every part (TCP, the resolver, HTTP, WebSocket, the
  wait set, resumable starts, UDP, the interface listing, discovery,
  `crnet_address`) built and run on macOS, Windows and Fedora, and in the
  iOS simulator; on an iOS device only built, never run (a bare
  executable can't run there). An HTTP client's and a WebSocket's address
  policy and peer address (card S101): run on the Mac and in the iOS
  simulator 2026-12-08 (`7a887d7`); compiled on Fedora (2026-12-14 to 16)
  and Windows (2026-12-10 to 12), where only `crnet_address_class_test`
  ran; `crnet_test`'s `address_policy` part is owed there
  (`CRNET_TODO.md`). Discovery is 0 on Android and watchOS. On Linux,
  WebSocket needs libcurl 8.11+ (older ones return
  `CR_RESULT_NET_UNSUPPORTED`). The subprotocol the server chose
  (`crnet_websocket_get_protocol()`, card S111): built and run on Fedora
  2026-12-17 (libcurl); WinHTTP and NSURLSession written, not compiled
  (`CRNET_TODO.md`, "Missing pieces"). The TLS floor
  (`crnet_tls_floor_desc`, card S107): built and run on Fedora 2026-12-17
  (libcurl over OpenSSL); WinHTTP and NSURLSession written, not compiled
  (the same section). What each platform showed:
  `CRNET_TODO.md`, and `crnet.h`'s known problems.
- **Carrottus Files:** built and run on macOS, the iOS simulator, Windows
  and Linux. Listing and locks (S39), directory remove and rename (S41),
  mode copy (S42) and dynamic libraries (S44): the POSIX halves run on the
  Mac and the iOS simulator 2026-11-10 (`171d1f1`) and on Fedora 44 from
  2026-11-12 (the ThinkPad; `../ROADMAP.md`, "The rename on Linux"),
  latest the desktop 2026-12-16; Windows' run on NTFS only, no symbolic
  link made. The rename to a free name (`crfiles_path_rename_new()`, card
  S130): built and run on Fedora 2026-12-23; the Apple, Windows and Android
  halves not verified yet (`CRFILES_TODO.md`, its section).
- **Carrottus Audio:** WASAPI run (`craudio_test` and `craudio_sine`
  heard on Windows); CoreAudio run on macOS; ALSA run on Fedora since
  2026-10-25 (`603ceb2`), latest the desktop 2026-12-16; the iOS stub
  builds. The audio backends still free a handle at once in Debug (no
  quarantine, card X27). `craudio_sine` on Bluetooth measured its
  callbacks' `host_time_ns` 6% slow over the first seconds (not looked
  into; wired speakers not run).
- **Carrottus Input:** GameController read by a person on macOS (both
  sticks, both triggers, the left stick's press); not run: the other
  buttons one by one, a press and release between polls, battery, touch,
  motion, lights, labels and CoreHaptics rumble; approximate there: a
  touch at a surface's exact middle reads as none, a motion sample's time
  is its arrival, the motion frame and acceleration's sign unchecked.
  GameInput: found a wired Xbox Series X|S controller with four motors
  and no battery; buttons, sticks and rumble not checked by hand; no
  motion, touch, lights or labels. evdev: all buttons, sticks, triggers
  and both grip motors checked by hand on Fedora (xpad, 2026-11-12);
  battery and lights run only against fake sysfs trees; motion and touch
  not written; writing an LED usually returns
  `CR_RESULT_INPUT_ACCESS_DENIED` without a udev rule. XInput not
  written; evdev's gamepads are still a `CR_RESIZE_ARRAY`, to convert when
  it is next built. The rest: `CRINPUT_TODO.md`.
- **Carrottus Memory, Carrottus Perf, Carrottus Random:** run on macOS,
  the iOS simulator, Windows and Linux (Perf's Windows sleep in
  `crperf_test` since 2026-11-04, its Linux sleep since 2026-10-25;
  Random's Linux half since 2026-11-04); latest Windows 2026-12-10 to 12,
  Linux the desktop 2026-12-16.
- **Debug quarantine (card X27):** built and run on Windows (D3D12,
  Vulkan, WinHTTP, Winsock, files), on the Mac (Metal, URLSession, POSIX
  sockets; 2026-11-10, 11) and on Linux (libcurl 2026-11-12; the POSIX
  sockets compiled 2026-11-15). Only Files and GPU have a test aimed at
  it; Net's halves run under `crnet_test` alone.
- **D3D12's standard containers:** none left. No `std::vector` or
  `std::string` in `src/` but in Microsoft's vendored `d3dx12.h`; the
  backend's arrays are eqstd's.

## Tests

`ctest` runs what `CMakeLists.txt` and `tests/` register with `add_test`:
each module's test, `cr_misuse_tests`, `cr_noalloc_tests`, the misuse
cases of single cards, the fuzz targets' `_replay` tests, and the
Carrottus Net parts that need no server (`crnet_test`'s `interfaces`,
`tcp_addresses`, `udp` and `discovery`, and `crnet_discovery_*`). Ten
GPU tests need a GPU and exit 77 (skipped) without one:
`crgpu_device_test`, `crgpu_objects_test`,
`crgpu_read_only_depth_misuse`, `crgpu_sample_count_misuse`,
`crgpu_viewport_unset_misuse`, `crgpu_scissor_unset_misuse`,
`crgpu_wrong_old_layout_misuse`, `crgpu_unordered_copies_misuse`,
`crgpu_clear_without_value` and `crgpu_concurrent_pipelines_test` (card S100:
run on Fedora 2026-12-24; on D3D12, with `crgpu_device_rename_message`, and
on Metal not verified yet);
`crfiles_test` skips with no temporary directory, and Linux's
`crnet_discovery_library_*` cases without `sudo -n`. `crnet_test` whole
needs the local server (`tests/run_crnet_test.sh`; an opt-in `internet`
part runs only by name). `craudio_sine` (needs a device and a listener)
and `crgpu_rq_measure` are built, not registered. Carrottus GPU's tests
draw little; the rest of it is verified by `crgpusamples`.
`crgpu_objects_test` takes the first adapter unless told `--adapter N`.
