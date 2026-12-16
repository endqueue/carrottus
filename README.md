# Carrottus

Carrottus is the bottom layer of the stack: one C interface to the
parts of a computer a program needs (the graphics card, files, memory, the
network, sound and game controllers) that works the same on Windows, Linux,
macOS and iOS.

It translates and does nothing more. Every platform does things its own way;
Carrottus gives them one shape and leaves every choice to the program using
it. It lists the graphics cards, and the program picks one. It never guesses,
never fills in a setting it wasn't given, and keeps no hidden state.

```
Your program            ← makes every decision
     ↓
Carrottus               ← one C interface
     ↓
The platform            ← Vulkan, Direct3D 12, Metal; Windows, Linux, macOS, iOS
```

## What's in it

| Part | Header | What it does |
|---|---|---|
| GPU | `crgpu.h` | Graphics and compute on Vulkan, Direct3D 12 and Metal. By far the largest part |
| Files | `crfiles.h` | Files and folders, listings, locks, loading libraries |
| Memory | `crmemory.h` | Reserving and releasing memory a page at a time (not an allocator) |
| Net | `crnet.h` | TCP and UDP, HTTP, WebSocket, and finding devices on the local network |
| Audio | `craudio.h` | Sending sound to a speaker and reading it from a microphone (no mixing) |
| Input | `crinput.h` | Game controllers: buttons, sticks, rumble, battery |
| Perf | `crperf.h` | The system clocks, waiting until a time, and how much memory the process uses |
| Random | `crrandom.h` | Secure random bytes from the operating system |
| Core | `crcore.h` | What every part shares: result codes, version, the allocator |

Every call that can fail returns a `CR_RESULT`. Memory always comes from an
allocator the program hands in.

## A first look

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
programs (triangles, textures, mesh shaders, bindless and more) are in
[`crgpusamples`](https://github.com/endqueue/crgpusamples).

Shaders are handed over already compiled, in each graphics API's own
format: SPIR-V for Vulkan, DXIL for Direct3D 12, a metallib for Metal.
Carrottus compiles nothing while running.

## Where it stands

Version 0.7 (`crcore.h`). Before 1.0 a minor version may change the API.
All three graphics backends have run a full renderer on real hardware.
What is built and run on which platform, and what is missing, is in
[`STATUS.md`](https://github.com/endqueue/carrottus/blob/master/STATUS.md); each part's plan is in its `*_TODO.md`.

## Building

You need CMake 3.30 or later and a C compiler (C++ for the Direct3D 12
backend). Per platform:
- **Windows:** Visual Studio; the Vulkan SDK for the Vulkan build.
- **Linux:** the Vulkan SDK, and the development packages for libcurl,
  ALSA, libudev and Avahi.
- **macOS and iOS:** Xcode.

Each build uses one graphics API, chosen by its preset:

```sh
cmake --preset linux-vulkan        # or macos-metal, windows-d3d12, windows-vulkan, ios-metal, iossimulator-metal
cmake --build --preset linux-vulkan-debug
ctest --test-dir build-linux-vulkan -C Debug
```

Presets ending in `-asan` and `-tsan` build and test under the sanitizers.
Inside the eqdev workspace on Windows, build from the workspace root.
`Doxyfile` builds the API reference from the headers.

## Tests

`ctest` runs each part's tests. None opens a window, and the GPU tests
skip themselves on a machine without a graphics card. The network test
needs a local server and runs through `tests/run_crnet_test.sh`. Most of
the GPU part is exercised by `crgpusamples`.

## Contributing

Read [`CLAUDE.md`](https://github.com/endqueue/carrottus/blob/master/CLAUDE.md) before changing anything. It holds the rules
every change follows, with the workspace's `CONVENTIONS.md`. Format with
the repository's `.clang-format`.

## License

[Apache License 2.0](LICENSE).
