# Carrottus

Carrottus is one C interface to the parts of a computer a program needs:
the graphics card, files, memory, the network, sound and game controllers.
It works the same way on Windows, Linux, macOS, iPadOS and iOS.

It translates and does nothing more. Each platform does things its own way,
and Carrottus gives them all one shape. Every choice stays with the program
using it. Carrottus lists the graphics cards, and the program picks one. It
never guesses, never fills in a setting it wasn't given, and keeps no hidden
state.

```
Your program            ← makes every decision
     ↓
Carrottus               ← one C interface
     ↓
The platform            ← Vulkan, Direct3D 12, Metal; Windows, Linux, macOS, iPadOS, iOS
```

Carrottus is free and open source under the Apache License 2.0, made by
Endqueue Labs.

## What's in it

| Part | What it does |
|---|---|
| GPU | Graphics and compute on Vulkan, Direct3D 12 and Metal: mesh and task shaders, ray queries, bindless resources, indirect drawing. By far the largest part |
| Files | Files and folders, listings, locks, loading libraries |
| Memory | Reserving and releasing memory a page at a time (not an allocator) |
| Net | TCP and UDP, HTTP, WebSocket, and finding devices on the local network |
| Audio | Sending sound to a speaker and reading it from a microphone (no mixing) |
| Input | Game controllers: buttons, sticks, rumble, battery, motion |
| Perf | The system clocks, waiting until a time, and how much memory the process uses |
| Random | Secure random bytes from the operating system |
| Core | What every part shares: result codes, the version, the allocator |

## Where it stands

Version 0.7. Before 1.0 a minor version may change the API.

- All three graphics backends have run a full renderer on real hardware:
  Vulkan on Linux, Direct3D 12 on Windows, Metal on macOS. Vulkan is the
  reference backend.
- Every part has its tests; most of the GPU part is also exercised by the
  [Carrottus GPU samples](https://github.com/endqueue/crgpusamples).
- Android is planned, not written.

What is built and run on which platform, and what is missing, is in
[`STATUS.md`](https://github.com/endqueue/carrottus/blob/main/STATUS.md); each part's plan is in its `*_TODO.md`.

## A first look

Every call that can fail returns a `CR_RESULT`. Every bit of memory
Carrottus uses comes from an allocator the program hands in.

```c
#include <crgpu.h>
#include <stdio.h>
#include <string.h>

int main(void) {
	CR_ALLOCATOR allocator = cr_allocator_system();

	crgpu_instance_desc instance_desc;
	memset(&instance_desc, 0, sizeof(instance_desc));
	instance_desc.base.type        = CR_STRUCT_TYPE_GPU_INSTANCE_DESC;
	instance_desc.allocator        = &allocator;
	instance_desc.application_name = "hello";
	instance_desc.engine_name      = "hello";

	crgpu_instance instance;
	if (crgpu_instance_create(&instance_desc, &instance) != CR_SUCCESS)
		return 1;

	/* Carrottus lists the graphics cards; choosing one is yours. */
	const crgpu_adapter *adapters;
	uint32_t count;
	crgpu_adapter_enumerate(instance, &adapters, &count);
	for (uint32_t i = 0; i < count; i++) {
		CRGPU_ADAPTER_PROPERTIES properties;
		memset(&properties, 0, sizeof(properties));
		properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
		if (crgpu_adapter_get_properties(adapters[i], &properties) == CR_SUCCESS)
			printf("%u: %s\n", i, properties.description);
	}

	crgpu_instance_destroy(instance);
	return 0;
}
```

From there, `crgpu_device_create` opens the card you chose. Complete
programs (triangles, textures, mesh shaders, bindless, ray tracing and more)
are in [`crgpusamples`](https://github.com/endqueue/crgpusamples).

## The headers

| Part | Header | Prefix |
|---|---|---|
| GPU | `crgpu.h` | `crgpu_` |
| Files | `crfiles.h` | `crfiles_` |
| Memory | `crmemory.h` | `crmem_` |
| Net | `crnet.h` | `crnet_` |
| Audio | `craudio.h` | `craudio_` |
| Input | `crinput.h` | `crinput_` |
| Perf | `crperf.h` | `crperf_` |
| Random | `crrandom.h` | `crrandom_` |
| Core | `crcore.h` | `cr_` |

Beside them: `crgpu_sdl3.h` makes a surface from an SDL3 window, and
`crgpu_vulkan_natives.h`, `crgpu_d3d12_natives.h` and
`crgpu_metal_natives.h` hand back a handle's native object, for libraries
Carrottus doesn't wrap (ImGui, RenderDoc).

The contract is in the headers' Doxygen comments; `Doxyfile` builds the
API reference from them.

Some rules hold across every part:
- **No defaults.** A field left at zero is refused, unless its comment says
  what zero means.
- **Growth by chained structs.** Every struct that may grow starts with a
  `base` naming its type, and later additions are chained on.
- **One caller at a time.** Every object is used by one thread at a time;
  calls that may overlap are marked `Thread:`. Carrottus starts no threads,
  except the audio thread where the platform has none of its own.
- **The same answer everywhere.** A call returns the same result for the
  same mistake on every backend.

## Shaders

Shaders are handed over already compiled, in each graphics API's own
format: SPIR-V for Vulkan, DXIL for Direct3D 12, a metallib for Metal.
Carrottus compiles nothing while running.

For a program's own build, `cmake/cr_shaders.cmake` provides
`cr_add_shader()`, which compiles Slang to every format the build needs
and embeds the results. Clip space is +Y up on every backend.

## Building

You need CMake 3.30 or later and a C compiler (C++ for the Direct3D 12
backend). Per platform:
- **Windows:** Visual Studio; the Vulkan SDK for the Vulkan build.
- **Linux:** the Vulkan SDK, and the development packages for libcurl,
  ALSA, libudev and Avahi.
- **macOS, iPadOS and iOS:** Xcode.

Each build uses one graphics API, chosen by its preset:

```sh
cmake --preset linux-vulkan        # or macos-metal, windows-d3d12, windows-vulkan, ios-metal, iossimulator-metal
cmake --build --preset linux-vulkan-debug
ctest --test-dir build-linux-vulkan -C Debug
```

Every preset is multi-config: choose the configuration when building
(`-debug`, `-release` and `-relwithdebinfo` build presets). Presets ending
in `-asan` and `-tsan` build and test under the sanitizers; `-fuzz` builds
the fuzz targets.

**Using it in a larger build.** `add_subdirectory` the repository and link
the `carrottus` target. Carrottus uses
[eqstd](https://github.com/endqueue/eqstd) internally: a checkout beside
it (`../eqstd`) is used when present, otherwise a pinned commit is
fetched. On Windows, every library in one program must use the same C
runtime: Carrottus's presets choose the static one (`MultiThreaded`), and
when it is built inside another project, set `CMAKE_MSVC_RUNTIME_LIBRARY`
once there, before adding Carrottus.

## Tests

`ctest` runs each part's tests, plus two that cover the whole API: one
calls every function with bad arguments and destroyed handles, the other
checks the steady state allocates nothing. None opens a window, and the
GPU tests skip themselves on a machine without a graphics card.

The network test needs a local server and runs through
`tests/run_crnet_test.sh build-<preset>/Debug/crnet_test` (Python 3 and
`openssl`). The parsers of network bytes have libFuzzer targets in
`tests/fuzz/`, and each also runs as an ordinary test over its saved inputs.

## Contributing

Read [`CLAUDE.md`](https://github.com/endqueue/carrottus/blob/main/CLAUDE.md) before changing anything: it holds the rules
every change follows. Format with the repository's `.clang-format`.

## License

[Apache License 2.0](LICENSE).
