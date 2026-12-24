/*
 * crgpu_objects_test — Carrottus GPU calls nothing else in the workspace makes.
 *
 * On a device of the adapter asked for (0 by default), with nothing drawn:
 * a format looked up by name; a fence signalled from the CPU and waited on; a semaphore made
 * and destroyed; a buffer's desc and GPU address read back; a buffer view's
 * desc; a heap's desc; and a descriptor pool reset and allocated from again.
 * Each with its argument checks. Every block of the instance goes through a
 * counting allocator, checked at the end.
 *
 * Then, on a second device of the same adapter made with
 * CRGPU_FEATURE_PRESENT where it has it: the present scaling checks of
 * crgpu_surface_get_present_scalings and crgpu_swap_chain_create that
 * come before a surface is read, given a surface handle that is only a
 * head (not_a_surface). On Metal, where a surface is a CAMetalLayer and needs no
 * window, also the query's answer, a swap chain of each scaling, the gravity
 * each sets on the layer (a flipped layer's included) and the scaling read
 * back from the swap chain's desc.
 *
 * Then, on a third device with the optional features the adapter has of
 * those a frame can use, a frame drawn into an image and read back: every
 * draw call, the descriptor, push constant, copy, blit, barrier, clear,
 * placed-resource and timestamp calls, a mesh shader and the depth bounds
 * where the device has them, each call's work checked by the pixels it left
 * (record_frame, below, says which cell is whose). Then a compute shader
 * doubling a buffer, and its pipeline's desc read back. The shaders are
 * shaders built from tests/shaders/ (tests/crgpu_test_shaders.h).
 *
 * And, on the device made with CRGPU_FEATURE_PRESENT, three frames
 * presented through a swap chain on a real surface that nobody sees: a
 * hidden window on Windows, a CAMetalLayer with no window on Metal; on
 * Vulkan on Windows also a surface made by
 * crgpu_surface_create_from_callback with a callback that calls
 * vkCreateWin32SurfaceKHR. Linux has no surface without a display here, and
 * skips the frames.
 *
 * And the block-compressed formats (card S48): every format's texel block;
 * on the first device, made without either block-format bit, a BC and an
 * ASTC image refused, and a block format refused as a pipeline's attachment
 * or vertex attribute; on a device made with the bits the adapter has,
 * every BC (but TYPELESS) and ASTC format it samples made as a 2D image, a
 * 2D array and a cube with full chains, every level of every layer written
 * from known bytes and read back in another shape (a row of blocks at a
 * time, and a sub-region), compared byte for byte; what a block image may
 * be; and the copies' argument checks, each refused with nothing recorded
 * (test_block_formats).
 *
 * And task shaders (card S93): a task stage culling on the GPU, one
 * launching no mesh workgroup and one a 2 x 2 grid, the largest payload,
 * each read back cell by cell; and every refusal in the contract's order
 * (test_task_shaders).
 *
 * And the format capabilities (card S51): a pipeline blending into a
 * format without CRGPU_FORMAT_CAPABILITY_BLEND refused, every format tried,
 * in order with the blend checks; then each capability the adapter reports
 * of each format used once under the API's validation (a Load, a linear
 * sample, a storage write and read, a draw, a blend, a depth test, a vertex
 * fetch, a copy up and back), read back and compared where the value is
 * exact; and a B5G6R5_UNORM texel's layout where the adapter renders it
 * (test_format_capabilities).
 *
 * And a copy's buffer rows and images against its region (card S52): a row
 * length or image height shorter than the region, and a 3D copy's taller
 * slice pitch, each refused both ways with nothing recorded; the accepted
 * neighbours round-tripped byte for byte; a 2 GiB row pitch refused; and
 * the order behind the usages and before the offset (test_copy_rows).
 *
 * And indirect dispatch (card A15): a compute shader's group IDs and an
 * atomic counter read back after a dispatch whose counts the CPU wrote,
 * the same as a direct one's; counts written by a dispatch, on a DIRECT
 * and a COMPUTE list; offsets; zeros; 65535 groups; and every refusal of
 * crgpu_command_list_dispatch_indirect(), in order, each submitted and
 * read back with nothing run (test_dispatch_indirect).
 *
 * And, on every adapter, every ray query call (CRGPU_EXT_RAY_QUERY) refused
 * on the first device, made without CRGPU_FEATURE_RAY_QUERY; on an adapter
 * with it, a device made with it: bottom levels of a triangle and of an
 * AABB, a top level of both, rq_trace.slang's grid of rays read back against
 * the hits worked out here, a refit, compaction, a clone, instances written
 * by the CPU call and by a compute shader, rq_shadow.slang drawn, a placed
 * structure, and each call's refusals in order (test_ray_queries).
 *
 * And a clear value (card A100 c, S118): R8G8B8A8, D32 (and sampled, D3D12's
 * typeless branch) and a stencil format the adapter has, each committed and
 * placed, naming the value it is cleared to, cleared by a pass and by the
 * clear calls and read back where it copies; D3D12 silent
 * (test_clear_value). --provoke-clear-without-value runs the same images
 * naming none, its own ctest: on D3D12 each clear call is expected to store
 * [820] / [821] (Not verified yet, card S117); elsewhere it only draws.
 *
 * Not here, because they can't run on every backend: the storage-buffer and
 * storage-image bindless calls and crgpu_command_list_bind_compute_bindless_resources
 * (CRGPU_EXT_BINDLESS, 0 on Metal).
 *
 *   crgpu_objects_test [--adapter N] [--provoke-clear-without-value]
 *
 * --adapter picks the adapter, by its index in crgpu_adapter_enumerate();
 * 0 by default. Exits 0 when every check passes, 1 when one fails, 77
 * (skipped) with no adapter.
 */

#include <crgpu.h>
#include <crperf.h>

#include "../src/crallocator.h"
#include "crgpu_test_shaders.h"
#include "crtest_allocator.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#if CRGPU_COMPILE_METAL_API
#include "crgpu_test_metal_layer.h"
#include "crgpu_test_metal_objects.h"
#endif

#if defined(CRGPU_PLATFORM_WAYLAND)
#include <wayland-client.h>
#elif defined(CRGPU_PLATFORM_XLIB)
#include <X11/Xlib.h>
#endif

#define SKIPPED 77

static int failures = 0;

// --without-transfer-order (card S109): the tests of two copies into the
// same bytes leave out the barrier between them and check no bytes, for a
// run by hand under synchronization validation that must report each
// write after write. See "Equal transfer states order transfers".
static bool transfer_unordered = false;

#define CHECK(cond)                                                              \
	do {                                                                         \
		if (!(cond)) {                                                           \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			++failures;                                                          \
		}                                                                        \
	} while (0)

static void test_format_from_string(void) {
	CHECK(crgpu_format_from_string(NULL) == CRGPU_FORMAT_UNKNOWN);
	CHECK(crgpu_format_from_string("") == CRGPU_FORMAT_UNKNOWN);
	CHECK(crgpu_format_from_string("not a format") == CRGPU_FORMAT_UNKNOWN);
	/* A name is the enumerator's without its CRGPU_FORMAT_ prefix. */
	CHECK(crgpu_format_from_string("R8G8B8A8_UNORM") == CRGPU_FORMAT_R8G8B8A8_UNORM);
	CHECK(crgpu_format_from_string("B8G8R8A8_UNORM") == CRGPU_FORMAT_B8G8R8A8_UNORM);
	CHECK(crgpu_format_from_string("D32_FLOAT") == CRGPU_FORMAT_D32_FLOAT);
	CHECK(crgpu_format_from_string("CRGPU_FORMAT_R8G8B8A8_UNORM") == CRGPU_FORMAT_UNKNOWN);
	CHECK(crgpu_format_from_string("r8g8b8a8_unorm") == CRGPU_FORMAT_UNKNOWN);
}

static void test_fence_signal(crgpu_device device) {
	crgpu_fence fence = NULL;
	CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 3, &fence) == CR_SUCCESS);
	if (!fence)
		return;
	CHECK(crgpu_fence_get_value(fence) == 3);
	CHECK(crgpu_fence_signal(NULL, fence, 4) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_fence_signal(device, NULL, 4) == CR_RESULT_GPU_INVALID_FENCE);
	CHECK(crgpu_fence_signal(device, fence, 7) == CR_SUCCESS);
	CHECK(crgpu_fence_get_value(fence) == 7);
	/* A wait for the signalled value returns at once; a higher one times out. */
	uint64_t value = 7;
	CHECK(crgpu_fence_wait(device, &fence, &value, 1, true, 0) == CR_SUCCESS);
	value = 8;
	CHECK(crgpu_fence_wait(device, &fence, &value, 1, true, 0) == CR_RESULT_GPU_FENCE_WAIT_TIMED_OUT);
	CHECK(crgpu_fence_signal(device, fence, 8) == CR_SUCCESS);
	CHECK(crgpu_fence_wait(device, &fence, &value, 1, true, 1000000000ull) == CR_SUCCESS);
	crgpu_fence_destroy(fence);
}


static void test_buffer_and_view(crgpu_device device) {
	char name[32];
	strcpy(name, "objects buffer");
	crgpu_buffer_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type   = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	desc.usage       = CRGPU_BUFFER_USAGE_UNIFORM | CRGPU_BUFFER_USAGE_TRANSFER_SRC;
	desc.memory_kind = CRGPU_MEMORY_KIND_UPLOAD;
	desc.size        = 4096;
	desc.debug_name  = name;
	crgpu_buffer buffer = NULL;
	CHECK(crgpu_buffer_create(device, &desc, &buffer) == CR_SUCCESS);
	if (!buffer)
		return;
	strcpy(name, "changed");

	crgpu_buffer_desc read;
	memset(&read, 0xA5, sizeof(read));
	CHECK(crgpu_buffer_get_desc(NULL, &read) == CR_RESULT_GPU_INVALID_BUFFER);
	CHECK(crgpu_buffer_get_desc(buffer, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_buffer_get_desc(buffer, &read) == CR_SUCCESS);
	CHECK(read.base.type == CR_STRUCT_TYPE_GPU_BUFFER_DESC);
	CHECK(read.usage == desc.usage);
	CHECK(read.memory_kind == desc.memory_kind);
	CHECK(read.size == desc.size);
	/* The buffer's own copy of its name, not the caller's string. */
	CHECK(read.debug_name != NULL && read.debug_name != name && strcmp(read.debug_name, "objects buffer") == 0);

	uint64_t address = 0;
	CHECK(crgpu_buffer_get_gpu_address(NULL, &address) == CR_RESULT_GPU_INVALID_BUFFER);
	CHECK(crgpu_buffer_get_gpu_address(buffer, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_buffer_get_gpu_address(buffer, &address) == CR_SUCCESS);
	CHECK(address != 0);
	uint64_t again = 0;
	CHECK(crgpu_buffer_get_gpu_address(buffer, &again) == CR_SUCCESS);
	CHECK(again == address);

	crgpu_buffer_view_desc view_desc;
	memset(&view_desc, 0, sizeof(view_desc));
	view_desc.base.type                 = CR_STRUCT_TYPE_GPU_BUFFER_VIEW_DESC;
	view_desc.parent_buffer             = buffer;
	view_desc.offset_from_parent_buffer = 256;
	view_desc.stride                    = 16;
	view_desc.size                      = 512;
	crgpu_buffer_view view            = NULL;
	CHECK(crgpu_buffer_view_create(buffer, &view_desc, &view) == CR_SUCCESS);
	if (view) {
		crgpu_buffer_view_desc view_read;
		memset(&view_read, 0xA5, sizeof(view_read));
		CHECK(crgpu_buffer_view_get_desc(NULL, &view_read) == CR_RESULT_GPU_INVALID_BUFFER_VIEW);
		CHECK(crgpu_buffer_view_get_desc(view, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
		CHECK(crgpu_buffer_view_get_desc(view, &view_read) == CR_SUCCESS);
		CHECK(view_read.parent_buffer == buffer);
		CHECK(view_read.offset_from_parent_buffer == 256);
		CHECK(view_read.stride == 16);
		CHECK(view_read.size == 512);
		crgpu_buffer_view_destroy(view);
	}
	crgpu_buffer_destroy(buffer);
}

/* Card X27 (src/crstale.h): in a Debug build a destroyed buffer's memory
 * stays its device's until the device is destroyed, so the destroyed-handle
 * check reads CR_DEAD however many buffers of the same size are made after
 * it; the device frees every one when it goes, and its own block stays its
 * instance's. Debug only: Release has no check, and frees at once. */
static void test_quarantine(crgpu_adapter adapter, const crtest_allocator *tracker) {
#if defined(_DEBUG) && _DEBUG
	enum { ROUNDS = 256 };
	const size_t before = tracker->live_blocks;
	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.direct_queue_count = 1;
	crgpu_device device          = NULL;
	CHECK(crgpu_device_create(adapter, &device_desc, &device) == CR_SUCCESS);
	if (!device)
		return;

	crgpu_buffer_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type        = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	desc.usage            = CRGPU_BUFFER_USAGE_UNIFORM;
	desc.memory_kind      = CRGPU_MEMORY_KIND_UPLOAD;
	desc.size             = 256;
	crgpu_buffer dead   = NULL;
	CHECK(crgpu_buffer_create(device, &desc, &dead) == CR_SUCCESS);
	if (!dead) {
		crgpu_device_destroy(device);
		return;
	}
	crgpu_buffer_destroy(dead);
	const size_t held = tracker->live_blocks;
	for (int i = 0; i < ROUNDS; ++i) {
		crgpu_buffer buffer = NULL;
		CHECK(crgpu_buffer_create(device, &desc, &buffer) == CR_SUCCESS);
		CHECK(buffer != dead);
		crgpu_buffer_destroy(buffer);
	}
	crgpu_buffer_desc read;
	memset(&read, 0, sizeof(read));
	CHECK(crgpu_buffer_get_desc(dead, &read) == CR_RESULT_GPU_INVALID_BUFFER);
	/* Every destroyed buffer's block is still the device's. */
	CHECK(tracker->live_blocks >= held + ROUNDS);
	crgpu_device_destroy(device);
	/* All of them freed with it; the device's own block is the instance's. */
	CHECK(tracker->live_blocks == before + 1);
#else
	(void)adapter;
	(void)tracker;
#endif
}

static void test_heap_desc(crgpu_device device) {
	crgpu_heap_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type      = CR_STRUCT_TYPE_GPU_HEAP_DESC;
	desc.memory_kind    = CRGPU_MEMORY_KIND_DEVICE;
	desc.resource_class = CRGPU_HEAP_RESOURCE_CLASS_BUFFERS;
	desc.size           = CRGPU_HEAP_SIZE_GRANULARITY * 4;
	desc.debug_name     = "objects heap";
	crgpu_heap heap   = NULL;
	CHECK(crgpu_heap_create(device, &desc, &heap) == CR_SUCCESS);
	if (!heap)
		return;
	crgpu_heap_desc read;
	memset(&read, 0xA5, sizeof(read));
	CHECK(crgpu_heap_get_desc(NULL, &read) == CR_RESULT_GPU_INVALID_HEAP);
	CHECK(crgpu_heap_get_desc(heap, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_heap_get_desc(heap, &read) == CR_SUCCESS);
	CHECK(read.memory_kind == desc.memory_kind);
	CHECK(read.resource_class == desc.resource_class);
	CHECK(read.size == desc.size);
	CHECK(read.debug_name != NULL && strcmp(read.debug_name, "objects heap") == 0);
	crgpu_heap_destroy(heap);
}

static void test_descriptor_pool_reset(crgpu_device device) {
	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].binding         = 0;
	layout_desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	layout_desc.bindings[0].count           = 1;
	layout_desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
	layout_desc.binding_count               = 1;
	crgpu_descriptor_set_layout layout    = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &layout) == CR_SUCCESS);
	if (!layout)
		return;

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 2;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	pool_desc.pool_sizes[0].count           = 2;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	if (pool) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_layouts[1] = layout;
		set_desc.set_count      = 2;
		/* The pool's whole capacity, three times over: a reset gives it all
		 * back each time. */
		for (int round = 0; round < 3; ++round) {
			crgpu_descriptor_set sets[2] = {NULL, NULL};
			CHECK(crgpu_descriptor_set_create(device, &set_desc, sets) == CR_SUCCESS);
			CHECK(sets[0] != NULL && sets[1] != NULL && sets[0] != sets[1]);
			crgpu_descriptor_pool_reset(pool);
		}
		crgpu_descriptor_pool_reset(NULL);
		crgpu_descriptor_pool_destroy(pool);
	}
	crgpu_descriptor_set_layout_destroy(layout);
}

// A swap chain desc with every field but the scaling set to what any
// backend takes; the queue is the device's first direct one. The buffer
// count is the fewest the surface takes (card S95 c) where the surface is
// a real one ([real]); 1 otherwise, for the checks that come before a
// surface is read.
static crgpu_swap_chain_desc swap_chain_desc_of(crgpu_device device, crgpu_surface surface, CRGPU_PRESENT_SCALING scaling, bool real) {
	crgpu_swap_chain_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC;
	desc.surface   = surface;
	crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &desc.queue);
	desc.width        = 64;
	desc.height       = 64;
	desc.buffer_count = 1;
	if (real) {
		uint32_t most = 0;
		CHECK(crgpu_surface_get_image_count_range(device, surface, &desc.buffer_count, &most) == CR_SUCCESS);
	}
	desc.format               = CRGPU_FORMAT_B8G8R8A8_UNORM;
	desc.color_space          = CRGPU_COLOR_SPACE_SRGB_NONLINEAR;
	desc.present_mode         = CRGPU_PRESENT_MODE_FIFO;
	desc.present_scaling      = scaling;
	desc.fullscreen_mode      = CRGPU_FULLSCREEN_MODE_WINDOWED;
	desc.max_frames_in_flight = 1;
	return desc;
}

// swap_chain_desc_of() for a surface Carrottus GPU may not read.
static crgpu_swap_chain_desc swap_chain_desc_for(crgpu_device device, crgpu_surface surface, CRGPU_PRESENT_SCALING scaling) {
	return swap_chain_desc_of(device, surface, scaling, false);
}

// swap_chain_desc_of() for a real surface.
static crgpu_swap_chain_desc real_swap_chain_desc(crgpu_device device, crgpu_surface surface, CRGPU_PRESENT_SCALING scaling) {
	return swap_chain_desc_of(device, surface, scaling, true);
}

// A surface Carrottus GPU never made, for the checks that come before a surface
// is read: a handle's head and nothing else, marked live so that a Debug
// build's check for a destroyed handle (src/crstale.h) lets it through to
// them.
static crgpu_surface not_a_surface(void) {
	static cr_object_head head;
	CR_BIRTH(&head);
	return (crgpu_surface)(void *)&head;
}

// A device made without CRGPU_FEATURE_PRESENT: both calls refuse it, after
// their argument checks.
static void test_present_scaling_without_present(crgpu_device device) {
	crgpu_surface surface = not_a_surface();
	uint32_t scalings       = 0;
	CHECK(crgpu_surface_get_present_scalings(device, surface, &scalings) == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED);
	uint32_t count = 7;
	CHECK(crgpu_surface_get_formats(device, surface, 0, NULL, &count) == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED);
	CHECK(count == 7);
	CRGPU_PRESENT_MODES modes = 7;
	CHECK(crgpu_surface_get_present_modes(device, surface, &modes) == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED);
	CHECK(modes == 7);
	uint32_t least = 7, most = 7;
	CHECK(crgpu_surface_get_image_count_range(device, surface, &least, &most) == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED);
	CHECK(least == 7 && most == 7);
	crgpu_swap_chain_desc desc = swap_chain_desc_for(device, surface, CRGPU_PRESENT_SCALING_NONE);
	crgpu_swap_chain swap_chain = NULL;
	// The feature is checked before the scaling.
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED);
	CHECK(swap_chain == NULL);
}

// [device] has CRGPU_FEATURE_PRESENT. Every check here comes before the
// surface is read, so the surface handle is a pointer to nothing Carrottus GPU
// knows but a live head (not_a_surface).
static void test_present_scaling_checks(crgpu_device device) {
	crgpu_surface surface = not_a_surface();
	uint32_t scalings       = 0xdeadu;
	CHECK(crgpu_surface_get_present_scalings(NULL, surface, &scalings) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_surface_get_present_scalings(device, NULL, &scalings) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(crgpu_surface_get_present_scalings(device, surface, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_surface_get_present_scalings(device, NULL, NULL) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(scalings == 0xdeadu);

	crgpu_swap_chain swap_chain = NULL;
	crgpu_swap_chain_desc desc  = swap_chain_desc_for(device, surface, CRGPU_PRESENT_SCALING_NONE);
	CHECK(desc.queue != NULL);
	CHECK(crgpu_swap_chain_create(NULL, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_DEVICE);
	// A zeroed desc has not chosen.
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_SCALING);
	// Exactly one value, and only a value the enum has.
	desc.present_scaling = CRGPU_PRESENT_SCALING_ONE_TO_ONE | CRGPU_PRESENT_SCALING_STRETCH;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_SCALING);
	desc.present_scaling = CRGPU_PRESENT_SCALING_ASPECT_FIT << 1;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_SCALING);
	desc.present_scaling = 0xffffffffu;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_SCALING);
	// The checks before it come first: the output, the surface, the queue.
	desc.present_scaling = CRGPU_PRESENT_SCALING_NONE;
	CHECK(crgpu_swap_chain_create(device, &desc, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	desc.surface = NULL;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_SURFACE);
	desc.surface = surface;
	desc.queue   = NULL;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_COMMAND_QUEUE);
	CHECK(swap_chain == NULL);

	// The colour space (card S11 c): required, exactly one value, checked
	// after the scaling and before the surface is read.
	desc               = swap_chain_desc_for(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	desc.color_space   = CRGPU_COLOR_SPACE_NONE;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_COLOR_SPACE);
	desc.color_space = CRGPU_COLOR_SPACE_HDR10_ST2084 + 1;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_COLOR_SPACE);
	desc.color_space = 0xffffffffu;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_COLOR_SPACE);
	desc.present_scaling = CRGPU_PRESENT_SCALING_NONE;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_SCALING);
	CHECK(swap_chain == NULL);

	// crgpu_surface_get_formats' checks, none of which reads the surface.
	CRGPU_SURFACE_FORMAT formats[2];
	memset(formats, 0xab, sizeof(formats));
	uint32_t count = 0xdeadu;
	CHECK(crgpu_surface_get_formats(NULL, surface, 0, NULL, &count) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_surface_get_formats(device, NULL, 0, NULL, &count) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(crgpu_surface_get_formats(device, surface, 0, NULL, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_surface_get_formats(device, surface, 2, NULL, &count) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_surface_get_formats(device, NULL, 2, NULL, NULL) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(count == 0xdeadu);
	CHECK(formats[0].format == 0xababababu);

	// The present mode and the frames in flight (card S95): required,
	// checked after the colour space and before the surface is read.
	desc              = swap_chain_desc_for(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	desc.present_mode = CRGPU_PRESENT_MODE_NONE;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_MODE);
	desc.present_mode = CRGPU_PRESENT_MODE_IMMEDIATE + 1;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_MODE);
	desc.present_mode = 0xffffffffu;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_MODE);
	desc.color_space = CRGPU_COLOR_SPACE_NONE;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_COLOR_SPACE);
	desc                      = swap_chain_desc_for(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	desc.max_frames_in_flight = 0;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_DESC_INVALID_PARAMETERS);
	desc.max_frames_in_flight = 17;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_DESC_INVALID_PARAMETERS);
	desc.present_mode = CRGPU_PRESENT_MODE_NONE;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_INVALID_PRESENT_MODE);
	CHECK(swap_chain == NULL);
	CHECK(CRGPU_PRESENT_MODES_FIFO == (1u << CRGPU_PRESENT_MODE_FIFO));
	CHECK(CRGPU_PRESENT_MODES_MAILBOX == (1u << CRGPU_PRESENT_MODE_MAILBOX));
	CHECK(CRGPU_PRESENT_MODES_IMMEDIATE == (1u << CRGPU_PRESENT_MODE_IMMEDIATE));

	// The two queries' checks (card S95), none of which reads the surface.
	CRGPU_PRESENT_MODES modes = 0xdeadu;
	CHECK(crgpu_surface_get_present_modes(NULL, surface, &modes) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_surface_get_present_modes(device, NULL, &modes) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(crgpu_surface_get_present_modes(device, surface, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_surface_get_present_modes(device, NULL, NULL) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(modes == 0xdeadu);
	uint32_t least = 0xdeadu, most = 0xdeadu;
	CHECK(crgpu_surface_get_image_count_range(NULL, surface, &least, &most) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_surface_get_image_count_range(device, NULL, &least, &most) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(crgpu_surface_get_image_count_range(device, surface, NULL, &most) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_surface_get_image_count_range(device, surface, &least, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_surface_get_image_count_range(device, NULL, NULL, NULL) == CR_RESULT_GPU_INVALID_SURFACE);
	CHECK(least == 0xdeadu && most == 0xdeadu);

	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_INVALID_PRESENT_MODE), "CR_RESULT_GPU_INVALID_PRESENT_MODE") == 0);
	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED), "CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED") == 0);
	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_INVALID_PRESENT_SCALING), "CR_RESULT_GPU_INVALID_PRESENT_SCALING") == 0);
	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED), "CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED") == 0);
	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_INVALID_COLOR_SPACE), "CR_RESULT_GPU_INVALID_COLOR_SPACE") == 0);
	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED), "CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED") == 0);
	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE), "CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE") == 0);
	CHECK(strcmp(cr_result_str(CR_RESULT_GPU_SURFACE_LOST), "CR_RESULT_GPU_SURFACE_LOST") == 0);
	CHECK(crgpu_swap_chain_present(NULL, NULL) == CR_RESULT_GPU_INVALID_SWAP_CHAIN);
}

#if CRGPU_COMPILE_METAL_API
// A swap chain of [scaling] on a layer, which sets the layer's gravity to
// [gravity] and reads its scaling back.
static void check_metal_swap_chain(crgpu_device device, crgpu_surface surface, void *layer, CRGPU_PRESENT_SCALING scaling, const char *gravity) {
	crgpu_test_metal_layer_set_gravity_other(layer);
	crgpu_swap_chain_desc desc  = real_swap_chain_desc(device, surface, scaling);
	crgpu_swap_chain swap_chain = NULL;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
	CHECK(swap_chain != NULL);
	CHECK(strcmp(crgpu_test_metal_layer_gravity(layer), gravity) == 0);
	crgpu_swap_chain_desc read;
	memset(&read, 0, sizeof(read));
	CHECK(crgpu_swap_chain_get_desc(swap_chain, &read) == CR_SUCCESS);
	CHECK(read.present_scaling == scaling);
	crgpu_swap_chain_destroy(swap_chain);
}

static void test_present_scaling_metal(crgpu_instance instance, crgpu_device device) {
	for (int flipped = 0; flipped < 2; ++flipped) {
		void *layer             = crgpu_test_metal_layer_create(flipped != 0);
		crgpu_surface surface = NULL;
		CHECK(crgpu_surface_create(instance, layer, NULL, &surface) == CR_SUCCESS);
		if (surface) {
			uint32_t scalings = 0;
			CHECK(crgpu_surface_get_present_scalings(device, surface, &scalings) == CR_SUCCESS);
			CHECK(scalings == (CRGPU_PRESENT_SCALING_ONE_TO_ONE | CRGPU_PRESENT_SCALING_STRETCH | CRGPU_PRESENT_SCALING_ASPECT_FIT));
			// Top left on screen: a flipped layer's contents put the y axis
			// the other way up.
			check_metal_swap_chain(device, surface, layer, CRGPU_PRESENT_SCALING_ONE_TO_ONE, flipped ? "bottomLeft" : "topLeft");
			check_metal_swap_chain(device, surface, layer, CRGPU_PRESENT_SCALING_STRETCH, "resize");
			check_metal_swap_chain(device, surface, layer, CRGPU_PRESENT_SCALING_ASPECT_FIT, "resizeAspect");
			crgpu_surface_destroy(surface);
		}
		crgpu_test_metal_layer_destroy(layer);
	}
}
#endif

// ---- A frame drawn and read back ------------------------------------------
//
// One pass into a 64 x 64 image seen as an 8 x 8 grid of cells, each draw
// call covering cells of its own in a colour of its own, then the image
// copied to a second one by a blit and both read back, so that what each
// call drew is checked by its pixels. The frame takes the Carrottus GPU calls
// nothing else in this test runs: shader modules and pipelines, a uniform
// buffer, a texture and a sampler through a descriptor set, push constants,
// vertex, index and indirect buffers, every draw call, a colour and a depth
// clear before the pass, the depth bounds and a mesh shader where the device
// has them, timestamps where it has them, buffer and image copies and
// barriers, a placed buffer and a placed image, debug labels, a plain submit
// and a wait for the queue. A compute shader doubles a buffer after it.

#define DRAW_GRID 8
#define DRAW_CELL 8
#define DRAW_SIZE (DRAW_GRID * DRAW_CELL)

typedef struct draw_push {
	float color[4];
	// x: depth; y: how much of the texture to add; zw: the mesh shader's
	// first cell.
	float params[4];
} draw_push;

typedef struct cell {
	float x, y;
} cell;

// The format the test's adapter takes (its shader_formats), set in main()
// before any module is made.
static CRGPU_SHADER_FORMAT test_shader_format = CRGPU_SHADER_FORMAT_NONE;

static crgpu_shader_module make_module(crgpu_device device, const crgpu_test_shader *shader, const char *name) {
	const crgpu_shader_module_desc desc = crgpu_test_module_desc(shader, test_shader_format, name);
	crgpu_shader_module module          = NULL;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_SUCCESS);
	return module;
}

// Each refusal of crgpu_shader_module_create() after the base checks, in
// the header's order, and that a refused call leaves out_module alone; then
// the module made right. The same on every backend.
static void test_shader_module_checks(crgpu_device device) {
	const crgpu_test_shader *vert = &crgpu_test_objects_draw_vert;
	const crgpu_test_shader *comp = &crgpu_test_objects_double_comp;
	crgpu_shader_module_desc desc;
	crgpu_shader_module module = NULL;
	crgpu_shader_module marker = (crgpu_shader_module)(uintptr_t)1;

	desc       = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.stage = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_INVALID_SHADER_STAGE);
	desc        = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.format = CRGPU_SHADER_FORMAT_NONE;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED);
	for (CRGPU_SHADER_FORMAT other = CRGPU_SHADER_FORMAT_SPIRV; other <= CRGPU_SHADER_FORMAT_METALLIB; ++other) {
		if (other == test_shader_format)
			continue;
		desc        = crgpu_test_module_desc(vert, test_shader_format, "checks");
		desc.format = other;
		CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED);
	}
	desc      = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.code = NULL;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_NULL_SHADER_CODE);
	desc           = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.code_size = 0;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_NULL_SHADER_CODE);
	desc      = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.code = (const uint8_t *)desc.code + 1;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_INVALID_SHADER_CODE_ALIGNMENT);
	if (test_shader_format != CRGPU_SHADER_FORMAT_METALLIB) {
		desc           = crgpu_test_module_desc(vert, test_shader_format, "checks");
		desc.code_size = desc.code_size - 2;
		CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_INVALID_SHADER_CODE_ALIGNMENT);
	}
	desc             = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.entry_point = NULL;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_NULL_ENTRY_POINT);
	desc.entry_point = "";
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_NULL_ENTRY_POINT);
	desc                   = crgpu_test_module_desc(comp, test_shader_format, "checks");
	desc.workgroup_size[1] = 0;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_INVALID_WORKGROUP_SIZE);
	desc                   = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.workgroup_size[0] = 1;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_INVALID_WORKGROUP_SIZE);

	// Bytes that aren't the format: its first word broken.
	uint32_t broken[64];
	memset(broken, 0, sizeof(broken));
	broken[0]      = 0x12345678u;
	desc           = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.code      = broken;
	desc.code_size = sizeof(broken);
	module         = marker;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_INVALID_SHADER_CODE);
	CHECK(module == marker);

	// An entry point the module lacks, and the right name for another stage.
	desc             = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.entry_point = "no_such_entry";
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_SHADER_ENTRY_POINT_NOT_FOUND);
	desc       = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.stage = CRGPU_SHADER_STAGE_FRAGMENT;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_SHADER_ENTRY_POINT_NOT_FOUND);
	CHECK(module == marker);

	// The caller's entry point string is copied: changed after the call, the
	// module still makes a pipeline (test_drawing) and is destroyed cleanly.
	char entry[64];
	snprintf(entry, sizeof(entry), "%s", vert->entry_point);
	desc             = crgpu_test_module_desc(vert, test_shader_format, "checks");
	desc.entry_point = entry;
	module           = NULL;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_SUCCESS);
	memset(entry, 'x', sizeof(entry) - 1);
	CHECK(module != NULL);
	crgpu_shader_module_destroy(module);
}

// Geometry and tessellation behind their EXTs, on [device], created with
// no feature: a module of either stage and a pipeline naming one are
// refused, the same on every backend. [supported] is the adapter's: D3D12
// has both bits on every adapter, Metal neither (its EXTs are 0); Vulkan
// says what the GPU has.
static void test_geometry_tessellation_refusals(crgpu_device device, CRGPU_FEATURES supported) {
	printf("crgpu_objects_test: geometry shaders %s, tessellation %s\n",
	    (supported & CRGPU_FEATURE_GEOMETRY_SHADER) ? "yes" : "no",
	    (supported & CRGPU_FEATURE_TESSELLATION) ? "yes" : "no");
	if (test_shader_format == CRGPU_SHADER_FORMAT_DXIL) {
		CHECK((supported & CRGPU_FEATURE_GEOMETRY_SHADER) != 0);
		CHECK((supported & CRGPU_FEATURE_TESSELLATION) != 0);
	}
	if (test_shader_format == CRGPU_SHADER_FORMAT_METALLIB) {
		CHECK((supported & CRGPU_FEATURE_GEOMETRY_SHADER) == 0);
		CHECK((supported & CRGPU_FEATURE_TESSELLATION) == 0);
	}
	CHECK((crgpu_device_get_features(device) & (CRGPU_FEATURE_GEOMETRY_SHADER | CRGPU_FEATURE_TESSELLATION)) == 0);

	// A module of each stage: refused after the checks every module has, so
	// the vertex shader's code stands in.
	crgpu_shader_module_desc desc = crgpu_test_module_desc(&crgpu_test_objects_draw_vert, test_shader_format, "stage ext");
	crgpu_shader_module module    = NULL;
	desc.stage                      = CRGPU_SHADER_STAGE_GEOMETRY;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED);
	desc.stage = CRGPU_SHADER_STAGE_TESSELLATION_CONTROL;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED);
	desc.stage = CRGPU_SHADER_STAGE_TESSELLATION_EVALUATION;
	CHECK(crgpu_shader_module_create(device, &desc, &module) == CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED);
	CHECK(module == NULL);

	// A pipeline naming one: refused after the mesh check, before anything
	// reads the module, so the vertex module stands in for each stage.
	crgpu_shader_module vert = make_module(device, &crgpu_test_objects_draw_vert, "stage ext vertex");
	crgpu_shader_module frag = make_module(device, &crgpu_test_objects_draw_frag, "stage ext fragment");
	if (vert && frag) {
		crgpu_graphics_pipeline_desc pd;
		memset(&pd, 0, sizeof(pd));
		pd.base.type                     = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
		pd.vertex_module                 = vert;
		pd.fragment_module               = frag;
		pd.color_attachment_count        = 1;
		pd.color_attachment_formats[0]   = CRGPU_FORMAT_R8G8B8A8_UNORM;
		crgpu_graphics_pipeline pipeline = NULL;
		pd.geometry_module               = vert;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED);
		pd.geometry_module     = NULL;
		pd.tess_control_module = vert;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED);
		pd.tess_control_module = NULL;
		pd.tess_eval_module    = vert;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED);
		CHECK(pipeline == NULL);
	}
	crgpu_shader_module_destroy(frag);
	crgpu_shader_module_destroy(vert);
}

static crgpu_buffer make_buffer(crgpu_device device, CRGPU_MEMORY_KIND kind, CRGPU_BUFFER_USAGE usage, uint64_t size, const void *contents) {
	crgpu_buffer_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type        = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	desc.usage            = usage;
	desc.memory_kind      = kind;
	desc.size             = size;
	crgpu_buffer buffer = NULL;
	CHECK(crgpu_buffer_create(device, &desc, &buffer) == CR_SUCCESS);
	if (buffer && contents) {
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(buffer, 0, size, &mapped) == CR_SUCCESS);
		if (mapped) {
			memcpy(mapped, contents, (size_t)size);
			CHECK(crgpu_buffer_flush(buffer, 0, size) == CR_SUCCESS);
			crgpu_buffer_unmap(buffer);
		}
	}
	return buffer;
}

static crgpu_buffer_view make_view(crgpu_buffer buffer, uint64_t offset, uint64_t stride, uint64_t size) {
	crgpu_buffer_view_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                 = CR_STRUCT_TYPE_GPU_BUFFER_VIEW_DESC;
	desc.parent_buffer             = buffer;
	desc.offset_from_parent_buffer = offset;
	desc.stride                    = stride;
	desc.size                      = size;
	crgpu_buffer_view view       = NULL;
	if (buffer)
		CHECK(crgpu_buffer_view_create(buffer, &desc, &view) == CR_SUCCESS);
	return view;
}

// A vertex buffer slot's binding of [size] bytes of [buffer] from [offset]:
// no view (card S97).
static crgpu_vertex_buffer_binding make_binding(crgpu_buffer buffer, uint64_t offset, uint64_t size) {
	crgpu_vertex_buffer_binding binding;
	binding.buffer = buffer;
	binding.offset = offset;
	binding.size   = size;
	return binding;
}

static crgpu_image make_image(crgpu_device device, crgpu_heap heap, CRGPU_IMAGE_USAGE usage, CRGPU_FORMAT format, uint32_t width, uint32_t height,
                                const char *name) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = usage;
	desc.type               = CRGPU_IMAGE_TYPE_2D;
	desc.format             = format;
	desc.clear_value.format = format;
	// The values the frame clears the attachments to, which D3D12 clears
	// fastest when told at creation.
	if (format == CRGPU_FORMAT_D32_FLOAT) {
		desc.clear_value.depth_stencil.depth = 0.25f;
	} else {
		desc.clear_value.color[0] = 0.4f;
		desc.clear_value.color[1] = 0.4f;
		desc.clear_value.color[2] = 0.4f;
		desc.clear_value.color[3] = 1.0f;
	}
	desc.width          = width;
	desc.height         = height;
	desc.depth          = 1;
	desc.array_layers   = 1;
	desc.mip_levels     = 1;
	desc.debug_name     = name;
	crgpu_image image = NULL;
	if (heap) {
		crgpu_placement_requirements needs;
		memset(&needs, 0, sizeof(needs));
		needs.base.type = CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS;
		CHECK(crgpu_heap_get_image_placement_requirements(heap, &desc, &needs) == CR_SUCCESS);
		CHECK(needs.size >= (uint64_t)width * height * 4 && needs.alignment > 0);
		CHECK(crgpu_image_create_placed(heap, 0, &desc, &image) == CR_SUCCESS);
	} else {
		CHECK(crgpu_image_create(device, &desc, &image) == CR_SUCCESS);
	}
	return image;
}

static crgpu_image_view make_image_view(crgpu_image image, uint64_t aspect) {
	crgpu_image_view_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                           = CR_STRUCT_TYPE_GPU_IMAGE_VIEW_DESC;
	desc.parent_image                        = image;
	desc.type                                = CRGPU_IMAGE_VIEW_TYPE_2D;
	desc.subresource_range.aspect_mask       = aspect;
	desc.subresource_range.mip_level_count   = 1;
	desc.subresource_range.array_layer_count = 1;
	crgpu_image_view view                  = NULL;
	if (image)
		CHECK(crgpu_image_view_create(image, &desc, &view) == CR_SUCCESS);
	return view;
}

static crgpu_heap make_heap(crgpu_device device, CRGPU_HEAP_RESOURCE_CLASS resource_class, const char *name) {
	crgpu_heap_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type      = CR_STRUCT_TYPE_GPU_HEAP_DESC;
	desc.memory_kind    = CRGPU_MEMORY_KIND_DEVICE;
	desc.resource_class = resource_class;
	desc.size           = CRGPU_HEAP_SIZE_GRANULARITY * 16;
	desc.debug_name     = name;
	crgpu_heap heap   = NULL;
	CHECK(crgpu_heap_create(device, &desc, &heap) == CR_SUCCESS);
	return heap;
}

// An image desc of [type], sampled R8, one mip; the size and layers the
// caller's.
static crgpu_image_desc sized_image_desc(CRGPU_IMAGE_TYPE type, uint32_t width, uint32_t height, uint32_t depth, uint32_t layers, bool cube) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = CRGPU_IMAGE_USAGE_SAMPLED;
	desc.type               = type;
	desc.format             = CRGPU_FORMAT_R8_UNORM;
	desc.clear_value.format = CRGPU_FORMAT_R8_UNORM;
	desc.width              = width;
	desc.height             = height;
	desc.depth              = depth;
	desc.array_layers       = layers;
	desc.mip_levels         = 1;
	desc.cube_capable       = cube;
	desc.debug_name         = "crgpu_objects_test sized";
	return desc;
}

// One case of test_image_size_limits: [desc] refused by both creates with
// CR_RESULT_GPU_IMAGE_TOO_LARGE, nothing handed out. Refused before any
// memory is asked for, so the placed create's heap needs no room for it.
static void expect_too_large(crgpu_device device, crgpu_heap heap, const crgpu_image_desc *desc, const char *what) {
	crgpu_image image = (crgpu_image)(uintptr_t)1;
	const CR_RESULT committed = crgpu_image_create(device, desc, &image);
	if (committed != CR_RESULT_GPU_IMAGE_TOO_LARGE)
		fprintf(stderr, "crgpu_objects_test: %s: crgpu_image_create returned %s\n", what, cr_result_str(committed));
	CHECK(committed == CR_RESULT_GPU_IMAGE_TOO_LARGE);
	CHECK(image == (crgpu_image)(uintptr_t)1 || image == NULL);
	if (committed == CR_SUCCESS)
		crgpu_image_destroy(image);
	if (heap) {
		image                  = (crgpu_image)(uintptr_t)1;
		const CR_RESULT placed = crgpu_image_create_placed(heap, 0, desc, &image);
		if (placed != CR_RESULT_GPU_IMAGE_TOO_LARGE)
			fprintf(stderr, "crgpu_objects_test: %s: crgpu_image_create_placed returned %s\n", what, cr_result_str(placed));
		CHECK(placed == CR_RESULT_GPU_IMAGE_TOO_LARGE);
		if (placed == CR_SUCCESS)
			crgpu_image_destroy(image);
	}
}

// A small image of [desc] still made, committed and placed.
static void expect_made(crgpu_device device, crgpu_heap heap, const crgpu_image_desc *desc, const char *what) {
	crgpu_image image         = NULL;
	const CR_RESULT committed = crgpu_image_create(device, desc, &image);
	if (committed != CR_SUCCESS)
		fprintf(stderr, "crgpu_objects_test: %s: crgpu_image_create returned %s\n", what, cr_result_str(committed));
	CHECK(committed == CR_SUCCESS);
	crgpu_image_destroy(image);
	if (heap) {
		image                  = NULL;
		const CR_RESULT placed = crgpu_image_create_placed(heap, 0, desc, &image);
		if (placed != CR_SUCCESS)
			fprintf(stderr, "crgpu_objects_test: %s: crgpu_image_create_placed returned %s\n", what, cr_result_str(placed));
		CHECK(placed == CR_SUCCESS);
		crgpu_image_destroy(image);
	}
}

// The largest image sizes (card S33): both creates refuse an image one
// texel or layer past each of the adapter's limits, each case on its own,
// with CR_RESULT_GPU_IMAGE_TOO_LARGE. On Metal, before the refusal, each of
// these ended the process inside newTextureWithDescriptor (exit 134).
static void test_image_size_limits(crgpu_device device, const CRGPU_ADAPTER_PROPERTIES *limits) {
	const uint32_t w1     = limits->max_image_width_1d;
	const uint32_t s2     = limits->max_image_size_2d;
	const uint32_t s3     = limits->max_image_size_3d;
	const uint32_t cube   = limits->max_image_size_cube;
	const uint32_t layers = limits->max_image_array_layers;
	// The fewest layers past the limit that are whole cubes.
	const uint32_t cube_layers = (layers / 6 + 1) * 6;
	crgpu_heap heap            = make_heap(device, CRGPU_HEAP_RESOURCE_CLASS_IMAGES, "crgpu_objects_test sized");

	crgpu_image_desc desc;
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_1D, w1 + 1, 1, 1, 1, false);
	expect_too_large(device, heap, &desc, "1D width");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, s2 + 1, 1, 1, 1, false);
	expect_too_large(device, heap, &desc, "2D width");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, 1, s2 + 1, 1, 1, false);
	expect_too_large(device, heap, &desc, "2D height");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_3D, s3 + 1, 1, 1, 1, false);
	expect_too_large(device, heap, &desc, "3D width");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_3D, 1, s3 + 1, 1, 1, false);
	expect_too_large(device, heap, &desc, "3D height");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_3D, 1, 1, s3 + 1, 1, false);
	expect_too_large(device, heap, &desc, "3D depth");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, cube + 1, cube + 1, 1, 6, true);
	expect_too_large(device, heap, &desc, "cube width");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, 4, 4, 1, layers + 1, false);
	expect_too_large(device, heap, &desc, "2D array layers");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, 4, 4, 1, cube_layers, true);
	expect_too_large(device, heap, &desc, "cube array layers");

	// A small one of each type is still made.
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_1D, 16, 1, 1, 1, false);
	expect_made(device, heap, &desc, "small 1D");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, 16, 16, 1, 1, false);
	expect_made(device, heap, &desc, "small 2D");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, 16, 16, 1, 4, false);
	expect_made(device, heap, &desc, "small 2D array");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_3D, 16, 16, 16, 1, false);
	expect_made(device, heap, &desc, "small 3D");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, 16, 16, 1, 6, true);
	expect_made(device, heap, &desc, "small cube");
	desc = sized_image_desc(CRGPU_IMAGE_TYPE_2D, 16, 16, 1, 12, true);
	expect_made(device, heap, &desc, "small cube array");
	crgpu_heap_destroy(heap);
}

// A graphics pipeline over the test's shaders: [mesh] in place of the
// vertex shader where given; depth as asked.
static crgpu_graphics_pipeline make_pipeline(crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module mesh, crgpu_shader_module fragment,
                                             crgpu_descriptor_set_layout layout, bool depth_test, CRGPU_COMPARE_OP compare, bool depth_bounds,
                                             const char *name) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type       = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name      = name;
	desc.fragment_module = fragment;
	if (mesh) {
		desc.mesh_module = mesh;
	} else {
		desc.vertex_module                   = vertex;
		desc.vertex_attributes[0].location   = 0;
		desc.vertex_attributes[0].binding    = 0;
		desc.vertex_attributes[0].format     = CRGPU_FORMAT_R32G32_FLOAT;
		desc.vertex_attributes[1].location   = 1;
		desc.vertex_attributes[1].binding    = 1;
		desc.vertex_attributes[1].format     = CRGPU_FORMAT_R32G32_FLOAT;
		desc.vertex_attribute_count          = 2;
		desc.vertex_bindings[0].binding      = 0;
		desc.vertex_bindings[0].stride       = sizeof(cell);
		desc.vertex_bindings[1].binding      = 1;
		desc.vertex_bindings[1].stride       = sizeof(cell);
		desc.vertex_bindings[1].per_instance = true;
		desc.vertex_binding_count            = 2;
	}
	desc.primitive_topology          = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                   = CRGPU_CULL_MODE_NONE;
	desc.depth_test_enable           = depth_test;
	desc.depth_write_enable          = depth_test && !depth_bounds;
	desc.depth_compare_op            = compare;
	desc.depth_bounds_test_enable    = depth_bounds;
	desc.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count      = 1;
	desc.depth_format                = CRGPU_FORMAT_D32_FLOAT;
	desc.descriptor_set_layouts[0]   = layout;
	desc.descriptor_set_layout_count = 1;
	desc.push_constant_ranges[0].stage_flags = (mesh ? CRGPU_SHADER_STAGE_MESH : CRGPU_SHADER_STAGE_VERTEX) | CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = sizeof(draw_push);
	desc.push_constant_range_count           = 1;
	crgpu_graphics_pipeline pipeline         = NULL;
	CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

static void push_draw(crgpu_command_list cmd, crgpu_graphics_pipeline pipeline, float r, float g, float b, float a, float depth, float texture) {
	draw_push push = {{r, g, b, a}, {depth, texture, 0.0f, 0.0f}};
	crgpu_command_list_push_graphics_constants(cmd, pipeline, 0, sizeof(push), &push);
}

// Each byte of a pixel, to within 2.
static bool pixel_is(const uint8_t *pixels, uint32_t row_pitch, uint32_t x, uint32_t y, int r, int g, int b, int a) {
	const uint8_t *p  = pixels + (size_t)y * row_pitch + (size_t)x * 4;
	const int want[4] = {r, g, b, a};
	for (int i = 0; i < 4; ++i) {
		const int d = (int)p[i] - want[i];
		if (d < -2 || d > 2) {
			fprintf(stderr, "  pixel (%u, %u) is (%u, %u, %u, %u), expected (%d, %d, %d, %d)\n", x, y, p[0], p[1], p[2], p[3], r, g, b, a);
			return false;
		}
	}
	return true;
}

// The middle of cell (cx, cy) is (r, g, b, a).
static bool cell_is(const uint8_t *pixels, uint32_t row_pitch, uint32_t cx, uint32_t cy, int r, int g, int b, int a) {
	return pixel_is(pixels, row_pitch, cx * DRAW_CELL + DRAW_CELL / 2, cy * DRAW_CELL + DRAW_CELL / 2, r, g, b, a);
}

// Records with [record], submits with crgpu_command_queue_submit_lists() and
// waits for the queue to be idle.
typedef void (*record_fn)(crgpu_command_list cmd, void *context);
static void run_once(crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd, record_fn record, void *context) {
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
	crgpu_command_list_begin(cmd);
	record(cmd, context);
	crgpu_command_list_end(cmd);
	CHECK(crgpu_command_queue_submit_lists(queue, &cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(queue);
}

// Card S108: crgpu_command_list_pipeline_barrier() out of memory records
// nothing. A new list's barrier scratch is empty, so its first image entry
// asks for memory, which the allocator refuses. The entry names a state the
// image isn't in (it is in TRANSFER_DST, the entry says SHADER_RESOURCE):
// recorded, the layer would report it; nothing is, so it is silent. The
// list is dropped without a submit.
static void test_pipeline_barrier_out_of_memory(crgpu_adapter adapter, crtest_allocator *tracker) {
	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.direct_queue_count = 1;
	device_desc.debug_name         = "crgpu_objects_test barrier out of memory";
	crgpu_device device            = NULL;
	CHECK(crgpu_device_create(adapter, &device_desc, &device) == CR_SUCCESS);
	if (!device)
		return;
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type          = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type               = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	crgpu_image image = make_image(device, NULL, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST, CRGPU_FORMAT_R8G8B8A8_UNORM, 4, 4,
	                               "barrier out of memory");
	if (cmd && image) {
		crgpu_command_list_begin(cmd);
		crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		crgpu_image_barrier entry;
		memset(&entry, 0, sizeof(entry));
		entry.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_BARRIER;
		entry.image        = image;
		entry.state_before = CRGPU_RESOURCE_STATE_SHADER_RESOURCE;
		entry.state_after  = CRGPU_RESOURCE_STATE_COPY_DEST;
		const size_t asked_before = tracker->asked;
		tracker->refuse_after     = tracker->given;
		crgpu_command_list_pipeline_barrier(cmd, NULL, 0, &entry, 1);
		tracker->refuse_after = SIZE_MAX;
#if CRGPU_COMPILE_METAL_API
		// Metal's barrier keeps no scratch (crgpumetalrenderpass.m): it asks
		// for nothing, so there is nothing to refuse.
		CHECK(tracker->asked == asked_before);
#else
		// The barrier asked for its scratch and was refused.
		CHECK(tracker->asked > asked_before);
#endif
		crgpu_command_list_end(cmd);
		printf("crgpu_objects_test: a pipeline barrier's image entry refused its memory, nothing recorded (card S108)\n");
	}
	// Card S109: a new list's first entry, COPY_DEST to COPY_DEST on a
	// READBACK buffer that was never copied into (no write to order),
	// refused its memory: nothing recorded.
	crgpu_command_list second = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &second) == CR_SUCCESS);
	crgpu_buffer back = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, 256, NULL);
	if (second && back) {
		crgpu_command_list_begin(second);
		crgpu_buffer_barrier entry;
		memset(&entry, 0, sizeof(entry));
		entry.base.type           = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
		entry.buffer              = back;
		entry.state_before        = CRGPU_RESOURCE_STATE_COPY_DEST;
		entry.state_after         = CRGPU_RESOURCE_STATE_COPY_DEST;
		const size_t asked_before = tracker->asked;
		tracker->refuse_after     = tracker->given;
		crgpu_command_list_pipeline_barrier(second, &entry, 1, NULL, 0);
		tracker->refuse_after = SIZE_MAX;
#if CRGPU_COMPILE_METAL_API
		// Metal only ends the open blit encoder, asking for nothing.
		CHECK(tracker->asked == asked_before);
#else
		CHECK(tracker->asked > asked_before);
#endif
		crgpu_command_list_end(second);
		printf("crgpu_objects_test: a pipeline barrier's buffer entry, COPY_DEST to COPY_DEST, refused its memory, nothing recorded (card S109)\n");
	}
	crgpu_buffer_destroy(back);
	crgpu_command_list_destroy(second);
	crgpu_image_destroy(image);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
}

// ---- A list begun again without a submit (card S53) ------------------------

// A recording that is never submitted is dropped when its list is begun
// again, its allocator reset or the list destroyed (crgpu_command_list_begin:
// what is recorded is submitted once, or not at all). On Metal a command
// buffer that is never committed keeps its place in its queue for as long
// as anything references it, and a queue hands out a fixed number at once
// (64 by default), after which the next recording's buffer is never given:
// the call blocks for good. Each way of dropping a recording is run more
// than three times that many times; a watchdog thread fails the test after
// BEGUN_AGAIN_SECONDS rather than leave it blocked.
#define BEGUN_AGAIN_ROUNDS 200u
#define BEGUN_AGAIN_SECONDS 60u

// Written by the test's thread and read by the watchdog's: an atomic, as
// any flag two threads share is.
typedef struct begun_again_watch {
	const char *what;
	atomic_int done;
} begun_again_watch;

#if defined(_WIN32)
static DWORD WINAPI begun_again_watchdog(LPVOID context) {
#else
static void *begun_again_watchdog(void *context) {
#endif
	begun_again_watch *watch = (begun_again_watch *)context;
	for (uint32_t tick = 0; tick < BEGUN_AGAIN_SECONDS * 100u; ++tick) {
		if (atomic_load_explicit(&watch->done, memory_order_acquire))
			return 0;
#if defined(_WIN32)
		Sleep(10);
#else
		usleep(10000);
#endif
	}
	fprintf(stderr, "crgpu_objects_test: %s: still blocked after %u s: a list held on to a command buffer it had no use for\n",
	        watch->what, BEGUN_AGAIN_SECONDS);
	fflush(stderr);
	_Exit(1);
}

// [record] records a whole recording; [record_open] (or [record] when
// NULL) one stopped partway, as a refused recording is, which a list
// destroyed open drops.
static void begun_again_without_submit(crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd, record_fn record,
                                       record_fn record_open,
                                       void *context, const char *what) {
	begun_again_watch watch;
	watch.what = what;
	atomic_init(&watch.done, 0);
#if defined(_WIN32)
	HANDLE thread = CreateThread(NULL, 0, begun_again_watchdog, &watch, 0, NULL);
	CHECK(thread != NULL);
#else
	pthread_t thread;
	const bool started = pthread_create(&thread, NULL, begun_again_watchdog, &watch) == 0;
	CHECK(started);
#endif
	// Begun again after each end.
	for (uint32_t i = 0; i < BEGUN_AGAIN_ROUNDS; ++i) {
		crgpu_command_list_begin(cmd);
		record(cmd, context);
		crgpu_command_list_end(cmd);
	}
	// The allocator reset after each end.
	for (uint32_t i = 0; i < BEGUN_AGAIN_ROUNDS; ++i) {
		CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
		crgpu_command_list_begin(cmd);
		record(cmd, context);
		crgpu_command_list_end(cmd);
	}
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
	// A list of the allocator destroyed after each end.
	for (uint32_t i = 0; i < BEGUN_AGAIN_ROUNDS; ++i) {
		crgpu_command_list other = NULL;
		CHECK(crgpu_command_list_create(allocator, &other) == CR_SUCCESS);
		if (!other)
			break;
		crgpu_command_list_begin(other);
		record(other, context);
		crgpu_command_list_end(other);
		crgpu_command_list_destroy(other);
	}
	// Many lists of the allocator alive at once, more than a Metal queue
	// hands out: each submitted and waited for, the allocator reset, then
	// each begun again and submitted. A list holds a command buffer only
	// while it holds a recording, none for being created or reset.
	{
		crgpu_command_list *lists = (crgpu_command_list *)calloc(BEGUN_AGAIN_ROUNDS, sizeof(crgpu_command_list));
		CHECK(lists != NULL);
		uint32_t made = 0;
		while (lists && made < BEGUN_AGAIN_ROUNDS && crgpu_command_list_create(allocator, &lists[made]) == CR_SUCCESS)
			++made;
		CHECK(made == BEGUN_AGAIN_ROUNDS);
		for (uint32_t round = 0; round < 2; ++round) {
			for (uint32_t i = 0; i < made; ++i) {
				crgpu_command_list_begin(lists[i]);
				record(lists[i], context);
				crgpu_command_list_end(lists[i]);
				CHECK(crgpu_command_queue_submit_lists(queue, &lists[i], 1) == CR_SUCCESS);
				crgpu_command_queue_wait_idle(queue);
			}
			CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
		}
		for (uint32_t i = 0; i < made; ++i)
			crgpu_command_list_destroy(lists[i]);
		free(lists);
	}
	// A list of the allocator destroyed open, its recording stopped partway.
	for (uint32_t i = 0; i < BEGUN_AGAIN_ROUNDS; ++i) {
		crgpu_command_list other = NULL;
		CHECK(crgpu_command_list_create(allocator, &other) == CR_SUCCESS);
		if (!other)
			break;
		crgpu_command_list_begin(other);
		(record_open ? record_open : record)(other, context);
		crgpu_command_list_destroy(other);
	}
	atomic_store_explicit(&watch.done, 1, memory_order_release);
#if defined(_WIN32)
	if (thread) {
		WaitForSingleObject(thread, INFINITE);
		CloseHandle(thread);
	}
#else
	if (started)
		pthread_join(thread, NULL);
#endif
	printf("crgpu_objects_test: %s: begun again, reset, destroyed and destroyed open %u times each without a submit; %u lists alive at once\n", what,
	       BEGUN_AGAIN_ROUNDS, BEGUN_AGAIN_ROUNDS);
}

typedef struct draw_frame {
	CRGPU_FEATURES features;
	crgpu_graphics_pipeline plain, depth_tested, depth_bounded, meshed;
	crgpu_descriptor_set set;
	crgpu_image target, copy, depth, texture;
	crgpu_image_view target_view, depth_view;
	crgpu_buffer vertex_upload, vertices, texel_upload, indirect, readback_target, readback_copy;
	// The texels with their rows swapped, which the out-of-order run (card
	// S108, T3) uploads, and whether the texture holds them.
	crgpu_buffer texel_upload_swapped;
	bool texels_swapped;
	crgpu_vertex_buffer_binding corners, instances[8];
	crgpu_buffer indices;
	uint64_t texel_row_pitch, row_pitch;
	crgpu_timestamp_set timestamps;
} draw_frame;

// The vertices to the device buffer, the texels to the texture: before the
// frame, each copy between its barriers.
static void record_uploads(crgpu_command_list cmd, void *context) {
	draw_frame *f = (draw_frame *)context;
	crgpu_command_list_begin_debug_label(cmd, "uploads");
	crgpu_buffer_barrier to_copy;
	memset(&to_copy, 0, sizeof(to_copy));
	to_copy.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	to_copy.buffer       = f->vertices;
	to_copy.state_before = CRGPU_RESOURCE_STATE_COMMON;
	to_copy.state_after  = CRGPU_RESOURCE_STATE_COPY_DEST;
	crgpu_command_list_pipeline_barrier(cmd, &to_copy, 1, NULL, 0);
	// In two copies, so that the offsets count: the first six corners, then
	// the four after them.
	crgpu_command_list_copy_buffer(cmd, f->vertex_upload, f->vertices, 0, 0, 6 * sizeof(cell));
	crgpu_command_list_copy_buffer(cmd, f->vertex_upload, f->vertices, 6 * sizeof(cell), 6 * sizeof(cell), 4 * sizeof(cell));
	crgpu_buffer_barrier to_vertices = to_copy;
	to_vertices.state_before           = CRGPU_RESOURCE_STATE_COPY_DEST;
	to_vertices.state_after            = CRGPU_RESOURCE_STATE_VERTEX_BUFFER;
	crgpu_command_list_pipeline_barrier(cmd, &to_vertices, 1, NULL, 0);

	crgpu_command_list_image_barrier(cmd, f->texture, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(f->texel_row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = 2;
	copy.height            = 2;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_buffer_to_image(cmd, f->texel_upload, f->texture, &copy) == CR_SUCCESS);
	crgpu_command_list_image_barrier(cmd, f->texture, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
	crgpu_command_list_end_debug_label(cmd);
}

static void record_frame(crgpu_command_list cmd, void *context) {
	draw_frame *f = (draw_frame *)context;
	if (f->timestamps)
		crgpu_command_list_reset_timestamps(cmd, f->timestamps, 0, 2);
	crgpu_command_list_begin_debug_label(cmd, "frame");
	crgpu_command_list_image_barrier_view(cmd, f->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_command_list_image_barrier_view(cmd, f->depth_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	// Both attachments cleared before the pass, which loads them: what no
	// draw covers is grey only if the colour clear ran, and the depth tests
	// below pass and fail against the depth clear's 0.25.
	crgpu_command_list_clear_color_attachment(cmd, f->target_view, 0.4f, 0.4f, 0.4f, 1.0f, DRAW_SIZE, DRAW_SIZE);
	crgpu_command_list_clear_depth_attachment(cmd, f->depth_view, true, false, 0.25f, 0, DRAW_SIZE, DRAW_SIZE);

	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view   = f->target_view;
	pass.color_attachments[0].load_op      = CRGPU_LOAD_OP_LOAD;
	pass.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count            = 1;
	pass.depth_attachment.image_view       = f->depth_view;
	pass.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_LOAD;
	pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
	pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_DONT_CARE;
	pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_DONT_CARE;
	pass.width                             = DRAW_SIZE;
	pass.height                            = DRAW_SIZE;
	if (f->timestamps) {
		pass.timestamp_set         = f->timestamps;
		pass.timestamp_begin_index = 0;
		pass.timestamp_end_index   = 1;
	}
	crgpu_command_list_begin_rendering(cmd, &pass);

	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)DRAW_SIZE, (float)DRAW_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)DRAW_SIZE, (float)DRAW_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);

	crgpu_command_list_bind_graphics_pipeline(cmd, f->plain);
	crgpu_command_list_bind_graphics_descriptor_sets(cmd, f->plain, 0, &f->set, 1);
	crgpu_command_list_set_index_buffer(cmd, f->indices, 0, 12 * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
	crgpu_vertex_buffer_binding views[2] = {f->corners, f->instances[0]};

	// Row 0, each call in its own colour.
	// (0, 0): a plain draw of six corners.
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->plain, 1.0f, 0.0f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw(cmd, 6, 0);
	// (1, 0) and (2, 0): two instances from the second.
	views[1] = f->instances[1];
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->plain, 0.0f, 1.0f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 2, 0, 1);
	// (3, 0): indexed, the four corners after the first six.
	views[1] = f->instances[2];
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->plain, 1.0f, 1.0f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed(cmd, 6, 0, 6);
	// (4, 0) and (5, 0): indexed and instanced, from the second six indices
	// and the second instance.
	views[1] = f->instances[3];
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->plain, 1.0f, 0.0f, 1.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed_instanced(cmd, 6, 2, 6, 6, 1);
	// (6, 0), then (6, 0) and (7, 0): two indirect draws, 32 bytes apart;
	// in one call where the device draws several.
	views[1] = f->instances[4];
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->plain, 0.0f, 1.0f, 1.0f, 1.0f, 0.5f, 0.0f);
	const uint32_t draws = (f->features & CRGPU_FEATURE_MULTI_DRAW_INDIRECT) ? 2 : 1;
	crgpu_command_list_draw_indirect(cmd, f->indirect, 0, draws, 32);
	if (draws == 1)
		crgpu_command_list_draw_indirect(cmd, f->indirect, 32, 1, 32);
	// Row 1. (0, 1), then (0, 1) and (1, 1): two indexed indirect draws,
	// 20 bytes apart.
	views[1] = f->instances[5];
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->plain, 0.6f, 0.2f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed_indirect(cmd, f->indirect, 64, draws, 20);
	if (draws == 1)
		crgpu_command_list_draw_indexed_indirect(cmd, f->indirect, 84, 1, 20);
	// (2, 1): the texture alone, one texel a quarter of the cell.
	views[1] = f->instances[6];
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->plain, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 1.0f);
	crgpu_command_list_draw(cmd, 6, 0);

	// Depth, less than the cleared 0.25 to pass: (3, 1) at 0.2 passes and
	// writes 0.2, (4, 1) at 0.5 fails, (5, 1) at 0.1 passes.
	crgpu_command_list_bind_graphics_pipeline(cmd, f->depth_tested);
	crgpu_command_list_bind_graphics_descriptor_sets(cmd, f->depth_tested, 0, &f->set, 1);
	views[1] = f->instances[7];
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
	push_draw(cmd, f->depth_tested, 0.2f, 0.2f, 0.8f, 1.0f, 0.2f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 1, 0, 0);
	push_draw(cmd, f->depth_tested, 0.2f, 0.2f, 0.8f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 1, 0, 1);
	push_draw(cmd, f->depth_tested, 0.8f, 0.2f, 0.2f, 1.0f, 0.1f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 1, 0, 2);

	// Depth bounds of 0.15 to 0.22 over (3, 1), whose depth is 0.2, and
	// (6, 1), whose depth is 0.25: only the first is drawn.
	if (f->depth_bounded) {
		crgpu_command_list_bind_graphics_pipeline(cmd, f->depth_bounded);
		crgpu_command_list_bind_graphics_descriptor_sets(cmd, f->depth_bounded, 0, &f->set, 1);
		crgpu_command_list_set_depth_bounds(cmd, 0.15f, 0.22f);
		push_draw(cmd, f->depth_bounded, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f);
		crgpu_command_list_draw_instanced(cmd, 6, 2, 0, 3);
	}
	// Row 2. (0, 2) and (1, 2): a mesh shader's two workgroups.
	if (f->meshed) {
		crgpu_command_list_bind_graphics_pipeline(cmd, f->meshed);
		crgpu_command_list_bind_graphics_descriptor_sets(cmd, f->meshed, 0, &f->set, 1);
		draw_push push = {{1.0f, 0.6f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 2.0f}};
		crgpu_command_list_push_graphics_constants(cmd, f->meshed, 0, sizeof(push), &push);
		crgpu_command_list_dispatch_mesh(cmd, 2, 1, 1);
	}
	crgpu_command_list_end_rendering(cmd);
	if (f->timestamps)
		crgpu_command_list_resolve_timestamps(cmd, f->timestamps, 0, 2);

	// The target to the copy by a blit, then both to buffers.
	crgpu_command_list_image_barrier_view(cmd, f->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_view_desc_subresource_range whole;
	memset(&whole, 0, sizeof(whole));
	whole.aspect_mask       = CRGPU_IMAGE_ASPECT_COLOR;
	whole.mip_level_count   = 1;
	whole.array_layer_count = 1;
	crgpu_command_list_image_barrier_subresource(cmd, f->copy, &whole, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
	crgpu_image_blit_desc blit;
	memset(&blit, 0, sizeof(blit));
	blit.src_array_layer_count = 1;
	blit.src_x1                = DRAW_SIZE;
	blit.src_y1                = DRAW_SIZE;
	blit.src_z1                = 1;
	blit.dst_array_layer_count = 1;
	blit.dst_x1                = DRAW_SIZE;
	blit.dst_y1                = DRAW_SIZE;
	blit.dst_z1                = 1;
	blit.filter                = CRGPU_FILTER_NEAREST;
	crgpu_command_list_blit_image(cmd, f->target, f->copy, &blit);
	crgpu_command_list_image_barrier_subresource(cmd, f->copy, &whole, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(f->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = DRAW_SIZE;
	copy.height            = DRAW_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, f->target, f->readback_target, &copy) == CR_SUCCESS);
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, f->copy, f->readback_copy, &copy) == CR_SUCCESS);
	crgpu_command_list_end_debug_label(cmd);
}

// The frame stopped inside its pass, its viewport and scissor set: no
// crgpu_command_list_end_rendering() and no crgpu_command_list_end(), as a
// recording refused partway is left, for a list destroyed open.
static void record_pass_left_open(crgpu_command_list cmd, void *context) {
	draw_frame *f = (draw_frame *)context;
	crgpu_command_list_image_barrier_view(cmd, f->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = f->target_view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count          = 1;
	pass.width                           = DRAW_SIZE;
	pass.height                          = DRAW_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)DRAW_SIZE, (float)DRAW_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)DRAW_SIZE, (float)DRAW_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
}

// Card S108, T3: list A, the texture from UNDEFINED to TRANSFER_DST and the
// swapped texels copied in. Recorded after list B and submitted before it.
static void record_texture_upload(crgpu_command_list cmd, void *context) {
	draw_frame *f = (draw_frame *)context;
	crgpu_command_list_image_barrier(cmd, f->texture, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(f->texel_row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = 2;
	copy.height            = 2;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_buffer_to_image(cmd, f->texel_upload_swapped, f->texture, &copy) == CR_SUCCESS);
}

// List B: the texture from TRANSFER_DST to SHADER_READ_ONLY, then the frame
// that samples it. Recorded first: when it is recorded the texture was
// last moved, by the frame before, to SHADER_READ_ONLY, and only list A,
// recorded after it and run before it, leaves it in TRANSFER_DST.
static void record_texture_then_frame(crgpu_command_list cmd, void *context) {
	draw_frame *f = (draw_frame *)context;
	crgpu_command_list_image_barrier(cmd, f->texture, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
	record_frame(cmd, context);
}

static void check_frame(const draw_frame *f, const uint8_t *pixels, const char *which) {
	const uint32_t pitch = (uint32_t)f->row_pitch;
	const int tint       = 51; // the uniform buffer's blue, added to every draw
	printf("crgpu_objects_test: checking the %s\n", which);
	CHECK(cell_is(pixels, pitch, 0, 0, 255, 0, tint, 255));   // draw
	CHECK(cell_is(pixels, pitch, 1, 0, 0, 255, tint, 255));   // draw_instanced, first instance 1
	CHECK(cell_is(pixels, pitch, 2, 0, 0, 255, tint, 255));
	CHECK(cell_is(pixels, pitch, 3, 0, 255, 255, tint, 255)); // draw_indexed, base vertex 6
	CHECK(cell_is(pixels, pitch, 4, 0, 255, 0, 255, 255));    // draw_indexed_instanced
	CHECK(cell_is(pixels, pitch, 5, 0, 255, 0, 255, 255));
	CHECK(cell_is(pixels, pitch, 6, 0, 0, 255, 255, 255));    // draw_indirect, both draws
	CHECK(cell_is(pixels, pitch, 7, 0, 0, 255, 255, 255));
	CHECK(cell_is(pixels, pitch, 0, 1, 153, 51, tint, 255));  // draw_indexed_indirect, both draws
	CHECK(cell_is(pixels, pitch, 1, 1, 153, 51, tint, 255));
	// The texture: red, green above; blue, white below; nearest texels
	// (the rows the other way round once the swapped texels are uploaded).
	const uint32_t above = f->texels_swapped ? 6 : 2, below = f->texels_swapped ? 2 : 6;
	CHECK(pixel_is(pixels, pitch, 2 * DRAW_CELL + 2, 1 * DRAW_CELL + above, 255, 0, tint, 255));
	CHECK(pixel_is(pixels, pitch, 2 * DRAW_CELL + 6, 1 * DRAW_CELL + above, 0, 255, tint, 255));
	CHECK(pixel_is(pixels, pitch, 2 * DRAW_CELL + 2, 1 * DRAW_CELL + below, 0, 0, 255, 255));
	CHECK(pixel_is(pixels, pitch, 2 * DRAW_CELL + 6, 1 * DRAW_CELL + below, 255, 255, 255, 255));
	// Depth: (3, 1) drawn, then drawn over within the bounds where they are
	// tested; (4, 1) not drawn; (5, 1) drawn; (6, 1) outside the bounds.
	if (f->depth_bounded)
		CHECK(cell_is(pixels, pitch, 3, 1, 255, 255, 255, 255));
	else
		CHECK(cell_is(pixels, pitch, 3, 1, 51, 51, 255, 255));
	CHECK(cell_is(pixels, pitch, 4, 1, 102, 102, 102, 255));
	CHECK(cell_is(pixels, pitch, 5, 1, 204, 51, 102, 255));
	CHECK(cell_is(pixels, pitch, 6, 1, 102, 102, 102, 255));
	if (f->meshed) {
		CHECK(cell_is(pixels, pitch, 0, 2, 255, 153, tint, 255));
		CHECK(cell_is(pixels, pitch, 1, 2, 255, 153, tint, 255));
	}
	// What nothing drew: the grey of the clear before the pass.
	CHECK(cell_is(pixels, pitch, 7, 7, 102, 102, 102, 255));
	CHECK(cell_is(pixels, pitch, 2, 2, 102, 102, 102, 255));
}

static void read_back(const draw_frame *f, crgpu_buffer buffer, uint64_t size, const char *which) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(buffer, 0, size, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	CHECK(crgpu_buffer_invalidate(buffer, 0, size) == CR_SUCCESS);
	check_frame(f, (const uint8_t *)mapped, which);
	crgpu_buffer_unmap(buffer);
}

// Card S108, T3: two lists of one allocator, B recorded and ended before A,
// submitted together as {A, B}. Each barrier names the layout the texture is
// in when the GPU runs it, not when it was recorded: B's names TRANSFER_DST,
// which only A, run before it, leaves. A backend that took the layout from
// the order of recording named SHADER_READ_ONLY in A's barrier (D3D12's
// debug layer: [527]). Silent under the layer, and the swapped texels drawn.
static void test_frame_out_of_order(draw_frame *f, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd) {
	crgpu_command_list first = NULL;
	CHECK(crgpu_command_list_create(allocator, &first) == CR_SUCCESS);
	if (!first || !f->texel_upload_swapped)
		return;
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
	crgpu_command_list_begin(cmd);
	record_texture_then_frame(cmd, f);
	crgpu_command_list_end(cmd);
	crgpu_command_list_begin(first);
	record_texture_upload(first, f);
	crgpu_command_list_end(first);
	crgpu_command_list lists[2] = {first, cmd};
	CHECK(crgpu_command_queue_submit_lists(queue, lists, 2) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(queue);
	f->texels_swapped = true;
	crgpu_command_list_destroy(first);
	printf("crgpu_objects_test: a texture's upload and its sampling recorded in the other order from their run (card S108)\n");
}

static void test_draw_frame(crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd) {
	draw_frame f;
	memset(&f, 0, sizeof(f));
	f.features = crgpu_device_get_features(device);

	// Shaders, a set of a tint, a texture and a sampler, and the pipelines.
	crgpu_shader_module vertex =
	    make_module(device, &crgpu_test_objects_draw_vert, "draw vertex");
	crgpu_shader_module fragment =
	    make_module(device, &crgpu_test_objects_draw_frag, "draw fragment");
	crgpu_shader_module mesh = NULL;
	if (f.features & CRGPU_FEATURE_MESH_SHADING)
		mesh = make_module(device, &crgpu_test_objects_draw_mesh, "draw mesh");
	else
		printf("crgpu_objects_test: the device has no mesh shading, crgpu_command_list_dispatch_mesh not run\n");
	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].binding         = 0;
	layout_desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	layout_desc.bindings[0].count           = 1;
	layout_desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_FRAGMENT;
	layout_desc.bindings[1].binding         = 1;
	layout_desc.bindings[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	layout_desc.bindings[1].count           = 1;
	layout_desc.bindings[1].stage_flags     = CRGPU_SHADER_STAGE_FRAGMENT;
	layout_desc.bindings[2].binding         = 2;
	layout_desc.bindings[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
	layout_desc.bindings[2].count           = 1;
	layout_desc.bindings[2].stage_flags     = CRGPU_SHADER_STAGE_FRAGMENT;
	layout_desc.binding_count               = 3;
	crgpu_descriptor_set_layout layout    = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &layout) == CR_SUCCESS);
	if (vertex && fragment && layout) {
		f.plain        = make_pipeline(device, vertex, NULL, fragment, layout, false, CRGPU_COMPARE_OP_ALWAYS, false, "draw plain");
		f.depth_tested = make_pipeline(device, vertex, NULL, fragment, layout, true, CRGPU_COMPARE_OP_LESS, false, "draw depth");
		if (f.features & CRGPU_FEATURE_DEPTH_BOUNDS_TEST)
			f.depth_bounded = make_pipeline(device, vertex, NULL, fragment, layout, true, CRGPU_COMPARE_OP_ALWAYS, true, "draw bounds");
		else
			printf("crgpu_objects_test: the device has no depth bounds test, crgpu_command_list_set_depth_bounds not run\n");
		if (mesh)
			f.meshed = make_pipeline(device, NULL, mesh, fragment, layout, false, CRGPU_COMPARE_OP_ALWAYS, false, "draw meshed");
	}

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	pool_desc.pool_sizes[0].count           = 1;
	pool_desc.pool_sizes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	pool_desc.pool_sizes[1].count           = 1;
	pool_desc.pool_sizes[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
	pool_desc.pool_sizes[2].count           = 1;
	pool_desc.pool_size_count               = 3;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &f.set) == CR_SUCCESS);
	}

	// The corners: a unit quad as six (two triangles), then as four for the
	// index buffer's two triangles; uploaded to a buffer placed in a heap.
	static const cell corners[10] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}, {0, 0}, {1, 0}, {0, 1}, {1, 1}};
	f.vertex_upload               = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, sizeof(corners), corners);
	crgpu_heap buffer_heap      = make_heap(device, CRGPU_HEAP_RESOURCE_CLASS_BUFFERS, "draw buffers");
	if (buffer_heap) {
		crgpu_buffer_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type   = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
		desc.usage       = CRGPU_BUFFER_USAGE_VERTEX | CRGPU_BUFFER_USAGE_TRANSFER_DST;
		desc.memory_kind = CRGPU_MEMORY_KIND_DEVICE;
		desc.size        = sizeof(corners);
		crgpu_placement_requirements needs;
		memset(&needs, 0, sizeof(needs));
		needs.base.type = CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS;
		CHECK(crgpu_heap_get_buffer_placement_requirements(buffer_heap, &desc, &needs) == CR_SUCCESS);
		CHECK(needs.size >= sizeof(corners) && needs.alignment > 0);
		// Past the heap's start, at the alignment asked for.
		CHECK(crgpu_buffer_create_placed(buffer_heap, needs.alignment, &desc, &f.vertices) == CR_SUCCESS);
	}
	f.corners = make_binding(f.vertices, 0, sizeof(corners));
	// The instances: one list per draw call, a cell each. (-1, -1) is off
	// the target: what a draw that ignored its first instance would draw.
	static const cell instances[8][3] = {
	    {{0, 0}},
	    {{-1, -1}, {1, 0}, {2, 0}},
	    {{3, 0}},
	    {{-1, -1}, {4, 0}, {5, 0}},
	    {{6, 0}, {7, 0}},
	    {{0, 1}, {1, 1}},
	    {{2, 1}},
	    {{3, 1}, {4, 1}, {5, 1}},
	};
	// After the last list: the depth bounds' two cells.
	static const cell bounded[3] = {{3, 1}, {6, 1}};
	cell instance_data[8 * 3 + 3];
	memcpy(instance_data, instances, sizeof(instances));
	memcpy(instance_data + 8 * 3, bounded, sizeof(bounded));
	crgpu_buffer instance_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(instance_data), instance_data);
	for (int i = 0; i < 8; ++i)
		f.instances[i] = make_binding(instance_buffer, (uint64_t)i * 3 * sizeof(cell), (i == 7 ? 6 : 3) * sizeof(cell));
	static const uint16_t indices[12] = {0, 1, 2, 2, 1, 3, 0, 1, 2, 2, 1, 3};
	crgpu_buffer index_buffer       = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDEX, sizeof(indices), indices);
	f.indices                         = index_buffer;
	// Indirect arguments: two draws 32 bytes apart at 0, two indexed draws
	// 20 bytes apart at 64.
	uint8_t indirect[104];
	memset(indirect, 0, sizeof(indirect));
	const crgpu_draw_indirect_args draws[2]                 = {{6, 1, 0, 0}, {6, 2, 0, 0}};
	const crgpu_draw_indexed_indirect_args indexed_draws[2] = {{6, 1, 0, 6, 0}, {6, 2, 6, 6, 0}};
	memcpy(indirect, &draws[0], sizeof(draws[0]));
	memcpy(indirect + 32, &draws[1], sizeof(draws[1]));
	memcpy(indirect + 64, &indexed_draws[0], sizeof(indexed_draws[0]));
	memcpy(indirect + 84, &indexed_draws[1], sizeof(indexed_draws[1]));
	f.indirect = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDIRECT, sizeof(indirect), indirect);
	// The tint, written through a mapping of part of the buffer.
	const float tint[4]    = {0.0f, 0.0f, 0.2f, 0.0f};
	crgpu_buffer uniform = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_UNIFORM, 256, NULL);
	if (uniform) {
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(uniform, 0, 256, &mapped) == CR_SUCCESS);
		if (mapped) {
			memcpy(mapped, tint, sizeof(tint));
			CHECK(crgpu_buffer_flush(uniform, 0, sizeof(tint)) == CR_SUCCESS);
			crgpu_buffer_unmap(uniform);
		}
	}

	// The images: the target placed in a heap, a copy, depth, and a 2 x 2
	// texture with its sampler.
	crgpu_heap image_heap = make_heap(device, CRGPU_HEAP_RESOURCE_CLASS_ATTACHMENT_IMAGES, "draw attachments");
	if (image_heap)
		f.target = make_image(device, image_heap, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM, DRAW_SIZE,
		                      DRAW_SIZE, "draw target");
	f.copy = make_image(device, NULL, CRGPU_IMAGE_USAGE_TRANSFER_DST | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM, DRAW_SIZE, DRAW_SIZE,
	                    "draw copy");
	f.depth   = make_image(device, NULL, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, CRGPU_FORMAT_D32_FLOAT, DRAW_SIZE, DRAW_SIZE, "draw depth");
	f.texture = make_image(device, NULL, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST, CRGPU_FORMAT_R8G8B8A8_UNORM, 2, 2, "draw texture");
	f.target_view                   = make_image_view(f.target, CRGPU_IMAGE_ASPECT_COLOR);
	f.depth_view                    = make_image_view(f.depth, CRGPU_IMAGE_ASPECT_DEPTH);
	crgpu_image_view texture_view = make_image_view(f.texture, CRGPU_IMAGE_ASPECT_COLOR);
	if (f.target && f.target_view) {
		crgpu_image_desc read;
		memset(&read, 0xA5, sizeof(read));
		CHECK(crgpu_image_get_desc(NULL, &read) == CR_RESULT_GPU_INVALID_IMAGE);
		CHECK(crgpu_image_get_desc(f.target, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
		CHECK(crgpu_image_get_desc(f.target, &read) == CR_SUCCESS);
		CHECK(read.width == DRAW_SIZE && read.height == DRAW_SIZE && read.format == CRGPU_FORMAT_R8G8B8A8_UNORM && read.mip_levels == 1);
		CHECK(read.debug_name != NULL && strcmp(read.debug_name, "draw target") == 0);
		crgpu_image_view_desc view_read;
		memset(&view_read, 0xA5, sizeof(view_read));
		CHECK(crgpu_image_view_get_desc(NULL, &view_read) == CR_RESULT_GPU_INVALID_IMAGE_VIEW);
		CHECK(crgpu_image_view_get_desc(f.target_view, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
		CHECK(crgpu_image_view_get_desc(f.target_view, &view_read) == CR_SUCCESS);
		CHECK(view_read.parent_image == f.target && view_read.type == CRGPU_IMAGE_VIEW_TYPE_2D);
		CHECK(view_read.subresource_range.aspect_mask == CRGPU_IMAGE_ASPECT_COLOR && view_read.subresource_range.mip_level_count == 1);
	}
	crgpu_sampler_desc sampler_desc;
	memset(&sampler_desc, 0, sizeof(sampler_desc));
	sampler_desc.base.type      = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	sampler_desc.mag_filter     = CRGPU_FILTER_NEAREST;
	sampler_desc.min_filter     = CRGPU_FILTER_NEAREST;
	sampler_desc.mipmap_filter  = CRGPU_FILTER_NEAREST;
	sampler_desc.address_mode_u = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_v = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_w = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.max_lod        = 0.0f;
	sampler_desc.max_anisotropy = 1.0f;
	sampler_desc.debug_name     = "draw sampler";
	crgpu_sampler sampler     = NULL;
	CHECK(crgpu_sampler_create(device, &sampler_desc, &sampler) == CR_SUCCESS);

	// The texels, each row at the pitch a copy wants.
	uint64_t texel_total = 0;
	crgpu_image_get_buffer_copy_size(f.texture, 0, &f.texel_row_pitch, &texel_total);
	CHECK(f.texel_row_pitch >= 8 && texel_total >= f.texel_row_pitch + 8);
	uint64_t alignment = 0;
	CHECK(crgpu_image_get_buffer_copy_offset_alignment(NULL, &alignment) == CR_RESULT_GPU_INVALID_IMAGE);
	if (f.texture) {
		CHECK(crgpu_image_get_buffer_copy_offset_alignment(f.texture, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
		CHECK(crgpu_image_get_buffer_copy_offset_alignment(f.texture, &alignment) == CR_SUCCESS);
		CHECK(alignment >= 4 && alignment % 4 == 0);
	}
	uint8_t texels[2048];
	memset(texels, 0, sizeof(texels));
	if (texel_total <= sizeof(texels)) {
		const uint8_t top[8]    = {255, 0, 0, 255, 0, 255, 0, 255};
		const uint8_t bottom[8] = {0, 0, 255, 255, 255, 255, 255, 255};
		memcpy(texels, top, 8);
		memcpy(texels + f.texel_row_pitch, bottom, 8);
		f.texel_upload = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, texel_total, texels);
		memcpy(texels, bottom, 8);
		memcpy(texels + f.texel_row_pitch, top, 8);
		f.texel_upload_swapped = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, texel_total, texels);
	}
	uint64_t total = 0;
	crgpu_image_get_buffer_copy_size(f.target, 0, &f.row_pitch, &total);
	CHECK(f.row_pitch >= DRAW_SIZE * 4 && total >= f.row_pitch * (DRAW_SIZE - 1) + DRAW_SIZE * 4);
	f.readback_target = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);
	f.readback_copy   = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);

	if (f.set && uniform && texture_view && sampler) {
		crgpu_descriptor_buffer_info uniform_info = {uniform, 0, 256};
		crgpu_descriptor_image_info texture_info  = {texture_view, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY};
		crgpu_write_descriptor_set writes[3];
		memset(writes, 0, sizeof(writes));
		for (int i = 0; i < 3; ++i) {
			writes[i].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			writes[i].dst_set          = f.set;
			writes[i].dst_binding      = (uint32_t)i;
			writes[i].descriptor_count = 1;
		}
		writes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		writes[0].buffer_info     = &uniform_info;
		writes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
		writes[1].image_info      = &texture_info;
		writes[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
		writes[2].sampler         = sampler;
		crgpu_device_update_descriptor_sets(device, writes, 3);
	}

	if (f.features & CRGPU_FEATURE_PASS_TIMESTAMPS)
		CHECK(crgpu_timestamp_set_create(device, queue, 2, &f.timestamps) == CR_SUCCESS);
	else
		printf("crgpu_objects_test: the device has no pass timestamps, they are not run\n");

	const bool ready = f.plain && f.depth_tested && f.set && f.vertex_upload && f.vertices && f.indices && f.indirect && f.texel_upload &&
	                   f.target_view && f.depth_view && f.copy && f.readback_target && f.readback_copy && instance_buffer;
	CHECK(ready);
	if (ready) {
		run_once(queue, allocator, cmd, record_uploads, &f);
		// A frame's recordings dropped many times first (card S53); the
		// frame submitted after them is still drawn and read back right.
		begun_again_without_submit(queue, allocator, cmd, record_frame, record_pass_left_open, &f, "a frame");
		run_once(queue, allocator, cmd, record_frame, &f);
		read_back(&f, f.readback_target, total, "target");
		read_back(&f, f.readback_copy, total, "blitted copy");
		if (f.timestamps) {
			uint64_t ns[2] = {0, 0};
			CHECK(crgpu_timestamp_set_get(f.timestamps, 0, 2, ns) == CR_SUCCESS);
			CHECK(ns[1] >= ns[0]);
			printf("crgpu_objects_test: the pass took %llu ns on the GPU\n", (unsigned long long)(ns[1] - ns[0]));
		}
		test_frame_out_of_order(&f, queue, allocator, cmd);
		read_back(&f, f.readback_target, total, "target, its lists recorded out of order");
	}

	crgpu_timestamp_set_destroy(f.timestamps);
	crgpu_sampler_destroy(sampler);
	crgpu_image_view_destroy(texture_view);
	crgpu_image_view_destroy(f.depth_view);
	crgpu_image_view_destroy(f.target_view);
	crgpu_image_destroy(f.texture);
	crgpu_image_destroy(f.depth);
	crgpu_image_destroy(f.copy);
	crgpu_image_destroy(f.target);
	crgpu_heap_destroy(image_heap);
	crgpu_buffer_destroy(f.readback_copy);
	crgpu_buffer_destroy(f.readback_target);
	crgpu_buffer_destroy(f.texel_upload_swapped);
	crgpu_buffer_destroy(f.texel_upload);
	crgpu_buffer_destroy(uniform);
	crgpu_buffer_destroy(f.indirect);
	crgpu_buffer_destroy(index_buffer);
	crgpu_buffer_destroy(instance_buffer);
	crgpu_buffer_destroy(f.vertices);
	crgpu_heap_destroy(buffer_heap);
	crgpu_buffer_destroy(f.vertex_upload);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_graphics_pipeline_destroy(f.meshed);
	crgpu_graphics_pipeline_destroy(f.depth_bounded);
	crgpu_graphics_pipeline_destroy(f.depth_tested);
	crgpu_graphics_pipeline_destroy(f.plain);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(mesh);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
}

// ---- Compute -------------------------------------------------------------------

typedef struct compute_run {
	crgpu_compute_pipeline pipeline;
	crgpu_descriptor_set set;
	crgpu_buffer upload, source, destination, readback;
} compute_run;

#define COMPUTE_COUNT 100u
#define COMPUTE_ADD 7u

static void record_compute(crgpu_command_list cmd, void *context) {
	compute_run *c       = (compute_run *)context;
	const uint64_t bytes = COMPUTE_COUNT * sizeof(uint32_t);
	crgpu_buffer_barrier barriers[2];
	memset(barriers, 0, sizeof(barriers));
	barriers[0].base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	barriers[0].buffer       = c->source;
	barriers[0].state_before = CRGPU_RESOURCE_STATE_COMMON;
	barriers[0].state_after  = CRGPU_RESOURCE_STATE_COPY_DEST;
	crgpu_command_list_pipeline_barrier(cmd, barriers, 1, NULL, 0);
	crgpu_command_list_copy_buffer(cmd, c->upload, c->source, 0, 0, bytes);
	barriers[0].state_before = CRGPU_RESOURCE_STATE_COPY_DEST;
	barriers[0].state_after  = CRGPU_RESOURCE_STATE_UNORDERED_ACCESS;
	barriers[1]              = barriers[0];
	barriers[1].buffer       = c->destination;
	barriers[1].state_before = CRGPU_RESOURCE_STATE_COMMON;
	crgpu_command_list_pipeline_barrier(cmd, barriers, 2, NULL, 0);
	crgpu_command_list_bind_compute_pipeline(cmd, c->pipeline);
	crgpu_command_list_bind_compute_descriptor_sets(cmd, c->pipeline, 0, &c->set, 1);
	const uint32_t push[2] = {COMPUTE_ADD, COMPUTE_COUNT};
	crgpu_command_list_push_compute_constants(cmd, c->pipeline, 0, sizeof(push), push);
	crgpu_command_list_dispatch(cmd, (COMPUTE_COUNT + 63) / 64, 1, 1);
	barriers[0].buffer       = c->destination;
	barriers[0].state_before = CRGPU_RESOURCE_STATE_UNORDERED_ACCESS;
	barriers[0].state_after  = CRGPU_RESOURCE_STATE_COPY_SOURCE;
	crgpu_command_list_pipeline_barrier(cmd, barriers, 1, NULL, 0);
	crgpu_command_list_copy_buffer(cmd, c->destination, c->readback, 0, 0, bytes);
}

static void test_compute(crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd) {
	compute_run c;
	memset(&c, 0, sizeof(c));
	crgpu_shader_module module =
	    make_module(device, &crgpu_test_objects_double_comp, "double");
	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	for (uint32_t i = 0; i < 2; ++i) {
		layout_desc.bindings[i].binding         = i;
		layout_desc.bindings[i].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		layout_desc.bindings[i].count           = 1;
		layout_desc.bindings[i].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	}
	layout_desc.binding_count            = 2;
	crgpu_descriptor_set_layout layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &layout) == CR_SUCCESS);

	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                           = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.compute_module                      = module;
	desc.descriptor_set_layouts[0]           = layout;
	desc.descriptor_set_layout_count         = 1;
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_COMPUTE;
	desc.push_constant_ranges[0].size        = 2 * sizeof(uint32_t);
	desc.push_constant_range_count           = 1;
	desc.debug_name                          = "double";
	if (module && layout)
		CHECK(crgpu_compute_pipeline_create(device, &desc, &c.pipeline) == CR_SUCCESS);
	if (c.pipeline) {
		crgpu_compute_pipeline_desc read;
		memset(&read, 0xA5, sizeof(read));
		CHECK(crgpu_compute_pipeline_get_desc(NULL, &read) == CR_RESULT_GPU_INVALID_COMPUTE_PIPELINE);
		CHECK(crgpu_compute_pipeline_get_desc(c.pipeline, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
		CHECK(crgpu_compute_pipeline_get_desc(c.pipeline, &read) == CR_SUCCESS);
		CHECK(read.base.type == CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC);
		CHECK(read.compute_module == module);
		CHECK(read.descriptor_set_layout_count == 1 && read.descriptor_set_layouts[0] == (void *)layout);
		CHECK(read.push_constant_range_count == 1 && read.push_constant_ranges[0].size == 8 &&
		      read.push_constant_ranges[0].stage_flags == CRGPU_SHADER_STAGE_COMPUTE);
		CHECK(read.debug_name != NULL && strcmp(read.debug_name, "double") == 0);
	}

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[0].count           = 2;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &c.set) == CR_SUCCESS);
	}
	uint32_t values[COMPUTE_COUNT];
	for (uint32_t i = 0; i < COMPUTE_COUNT; ++i)
		values[i] = i * 3u + 1u;
	const uint64_t bytes = sizeof(values);
	c.upload             = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, bytes, values);
	c.source             = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_DST, bytes, NULL);
	c.destination        = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC, bytes, NULL);
	c.readback           = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, bytes, NULL);
	if (c.pipeline && c.set && c.upload && c.source && c.destination && c.readback) {
		crgpu_descriptor_buffer_info infos[2] = {{c.source, 0, bytes}, {c.destination, 0, bytes}};
		crgpu_write_descriptor_set writes[2];
		memset(writes, 0, sizeof(writes));
		for (int i = 0; i < 2; ++i) {
			writes[i].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			writes[i].dst_set          = c.set;
			writes[i].dst_binding      = (uint32_t)i;
			writes[i].descriptor_count = 1;
			writes[i].descriptor_type  = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			writes[i].buffer_info      = &infos[i];
		}
		crgpu_device_update_descriptor_sets(device, writes, 2);
		// Submitted with crgpu_command_queue_submit(), signalling a fence to 5,
		// and waited for through the fence rather than the queue.
		crgpu_fence fence = NULL;
		CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 0, &fence) == CR_SUCCESS);
		// Copies and a dispatch dropped many times first (card S53).
		begun_again_without_submit(queue, allocator, cmd, record_compute, NULL, &c, "copies and a dispatch");
		CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
		crgpu_command_list_begin(cmd);
		record_compute(cmd, &c);
		crgpu_command_list_end(cmd);
		crgpu_submit_desc submit;
		memset(&submit, 0, sizeof(submit));
		submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
		submit.cmd_lists          = &cmd;
		submit.cmd_list_count     = 1;
		submit.signal_fence       = fence;
		submit.signal_fence_value = 5;
		CHECK(crgpu_command_queue_submit(NULL, &submit) == CR_RESULT_GPU_INVALID_COMMAND_QUEUE);
		CHECK(crgpu_command_queue_submit(queue, &submit) == CR_SUCCESS);
		if (fence) {
			uint64_t value = 5;
			CHECK(crgpu_fence_wait(device, &fence, &value, 1, true, 10000000000ull) == CR_SUCCESS);
			CHECK(crgpu_fence_get_value(fence) == 5);
		}
		crgpu_fence_destroy(fence);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(c.readback, 0, bytes, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(c.readback, 0, bytes) == CR_SUCCESS);
			const uint32_t *out = (const uint32_t *)mapped;
			uint32_t wrong      = 0;
			for (uint32_t i = 0; i < COMPUTE_COUNT; ++i)
				wrong += out[i] != values[i] * 2u + COMPUTE_ADD;
			CHECK(wrong == 0);
			printf("crgpu_objects_test: the compute shader doubled %u values, %u wrong\n", COMPUTE_COUNT, wrong);
			crgpu_buffer_unmap(c.readback);
		}
	}
	crgpu_buffer_destroy(c.readback);
	crgpu_buffer_destroy(c.destination);
	crgpu_buffer_destroy(c.source);
	crgpu_buffer_destroy(c.upload);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_compute_pipeline_destroy(c.pipeline);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(module);
}

// ---- The first use of an attachment image (card S38) ------------------------

// A committed image with color attachment and storage usage, first cleared
// over the whole image (crgpu_image_create(), "the first use of an
// attachment image"), then written by a compute shader through a storage
// view and read back: the left half the shader's values, the right half the
// clear. Under D3D12's debug layer, a not-zeroed render target written first
// by compute is message 1422; cleared first, nothing.
#define FIRST_USE_SIZE 8u

typedef struct first_use_run {
	crgpu_compute_pipeline pipeline;
	crgpu_descriptor_set set;
	crgpu_image image;
	crgpu_image_view view;
	crgpu_buffer readback;
	uint64_t row_pitch;
} first_use_run;

static void record_first_use(crgpu_command_list cmd, void *context) {
	first_use_run *r = (first_use_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	// The image's own clear value (make_image()), so D3D12 has no mismatch to warn of.
	crgpu_command_list_clear_color_attachment(cmd, r->view, 0.4f, 0.4f, 0.4f, 1.0f, FIRST_USE_SIZE, FIRST_USE_SIZE);
	crgpu_command_list_image_barrier_view(cmd, r->view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_GENERAL);
	crgpu_command_list_bind_compute_pipeline(cmd, r->pipeline);
	crgpu_command_list_bind_compute_descriptor_sets(cmd, r->pipeline, 0, &r->set, 1);
	crgpu_command_list_dispatch(cmd, 1, 1, 1);
	crgpu_command_list_image_barrier_view(cmd, r->view, CRGPU_IMAGE_LAYOUT_GENERAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = FIRST_USE_SIZE;
	copy.height            = FIRST_USE_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->image, r->readback, &copy) == CR_SUCCESS);
}

static void test_attachment_first_use(crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                                      crgpu_command_list cmd) {
	first_use_run r;
	memset(&r, 0, sizeof(r));
	crgpu_shader_module module = make_module(device, &crgpu_test_objects_first_use_comp, "first use");
	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].binding         = 0;
	layout_desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	layout_desc.bindings[0].count           = 1;
	layout_desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	layout_desc.binding_count               = 1;
	crgpu_descriptor_set_layout layout    = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &layout) == CR_SUCCESS);
	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.compute_module              = module;
	desc.descriptor_set_layouts[0]   = layout;
	desc.descriptor_set_layout_count = 1;
	desc.debug_name                  = "first use";
	if (module && layout)
		CHECK(crgpu_compute_pipeline_create(device, &desc, &r.pipeline) == CR_SUCCESS);

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	pool_desc.pool_sizes[0].count           = 1;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &r.set) == CR_SUCCESS);
	}
	r.image = make_image(device, NULL,
	                     CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_STORAGE | CRGPU_IMAGE_USAGE_TRANSFER_SRC,
	                     CRGPU_FORMAT_R32_FLOAT, FIRST_USE_SIZE, FIRST_USE_SIZE, "first use");
	r.view  = make_image_view(r.image, CRGPU_IMAGE_ASPECT_COLOR);
	uint64_t total = 0;
	if (r.image) {
		crgpu_image_get_buffer_copy_size(r.image, 0, &r.row_pitch, &total);
		CHECK(r.row_pitch >= FIRST_USE_SIZE * 4 && total >= r.row_pitch * (FIRST_USE_SIZE - 1) + FIRST_USE_SIZE * 4);
		r.readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);
	}
	if (r.pipeline && r.set && r.view && r.readback) {
		crgpu_descriptor_image_info info = {r.view, CRGPU_IMAGE_LAYOUT_GENERAL};
		crgpu_write_descriptor_set write;
		memset(&write, 0, sizeof(write));
		write.base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
		write.dst_set          = r.set;
		write.dst_binding      = 0;
		write.descriptor_count = 1;
		write.descriptor_type  = CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		write.image_info       = &info;
		crgpu_device_update_descriptor_sets(device, &write, 1);
		run_once(queue, allocator, cmd, record_first_use, &r);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(r.readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(r.readback, 0, total) == CR_SUCCESS);
			uint32_t wrong = 0;
			for (uint32_t y = 0; y < FIRST_USE_SIZE; ++y)
				for (uint32_t x = 0; x < FIRST_USE_SIZE; ++x) {
					float texel;
					memcpy(&texel, (const uint8_t *)mapped + y * r.row_pitch + x * 4, sizeof(texel));
					const float expected = x < FIRST_USE_SIZE / 2 ? (float)(x + y * FIRST_USE_SIZE + 1) : 0.4f;
					wrong += texel != expected;
				}
			CHECK(wrong == 0);
			printf("crgpu_objects_test: an attachment image cleared, then written by compute: %u texels wrong\n", wrong);
			crgpu_buffer_unmap(r.readback);
		}
	}
	crgpu_buffer_destroy(r.readback);
	crgpu_image_view_destroy(r.view);
	crgpu_image_destroy(r.image);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_compute_pipeline_destroy(r.pipeline);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(module);
}

// ---- Every binding of a set (card S27) ----------------------------------------

// Set 0 is a uniform buffer at 0, a sampled image at 5 and a sampler at 8;
// set 1, for the compute modules, a storage buffer at 0. The whole module
// declares set 0 whole and reads 5 and 8; the others are what Metal
// refuses (crgpu_shader_module_desc, "Every binding of a set").
#define SET_BINDINGS_SIZE 4u

typedef struct set_bindings_run {
	crgpu_graphics_pipeline pipeline;
	crgpu_descriptor_set set;
	crgpu_image texture, target;
	crgpu_image_view target_view;
	crgpu_buffer texel_upload, readback;
	uint64_t texel_row_pitch, row_pitch;
} set_bindings_run;

static void record_set_bindings(crgpu_command_list cmd, void *context) {
	set_bindings_run *r = (set_bindings_run *)context;
	crgpu_command_list_image_barrier(cmd, r->texture, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->texel_row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = 1;
	copy.height            = 1;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_buffer_to_image(cmd, r->texel_upload, r->texture, &copy) == CR_SUCCESS);
	crgpu_command_list_image_barrier(cmd, r->texture, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = r->target_view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count          = 1;
	pass.width                           = SET_BINDINGS_SIZE;
	pass.height                          = SET_BINDINGS_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)SET_BINDINGS_SIZE, (float)SET_BINDINGS_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)SET_BINDINGS_SIZE, (float)SET_BINDINGS_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->pipeline);
	crgpu_command_list_bind_graphics_descriptor_sets(cmd, r->pipeline, 0, &r->set, 1);
	crgpu_command_list_draw(cmd, 3, 0);
	crgpu_command_list_end_rendering(cmd);

	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = SET_BINDINGS_SIZE;
	copy.height            = SET_BINDINGS_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->readback, &copy) == CR_SUCCESS);
}

// A graphics pipeline of [fragment] over the vertex module with the set's
// layout, no vertex input and no depth. Returns what the create returned.
static CR_RESULT set_bindings_pipeline(crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment,
                                        crgpu_descriptor_set_layout layout, crgpu_graphics_pipeline *out_pipeline) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.vertex_module               = vertex;
	desc.fragment_module             = fragment;
	desc.primitive_topology          = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                   = CRGPU_CULL_MODE_NONE;
	desc.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count      = 1;
	desc.descriptor_set_layouts[0]   = layout;
	desc.descriptor_set_layout_count = 1;
	desc.debug_name                  = "set bindings";
	*out_pipeline                    = NULL;
	return crgpu_graphics_pipeline_create(device, &desc, out_pipeline);
}

// A compute pipeline of [module] with both layouts. Returns what the create
// returned.
static CR_RESULT set_bindings_compute(crgpu_device device, crgpu_shader_module module, crgpu_descriptor_set_layout layout,
                                       crgpu_descriptor_set_layout result_layout, crgpu_compute_pipeline *out_pipeline) {
	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.compute_module              = module;
	desc.descriptor_set_layouts[0]   = layout;
	desc.descriptor_set_layouts[1]   = result_layout;
	desc.descriptor_set_layout_count = 2;
	desc.debug_name                  = "set bindings compute";
	*out_pipeline                    = NULL;
	return crgpu_compute_pipeline_create(device, &desc, out_pipeline);
}

static void test_set_bindings(crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd) {
	// Metal sees a module's bindings and refuses one that isn't its set's
	// layout. Vulkan and D3D12 don't check (card S27): there a module that
	// breaks the rule is the caller's error, which their runtimes may refuse
	// or accept, and their validation reports - so only the modules that keep
	// the rule are made there (D3D12's runtime refused two that don't on
	// 2026-11-02, the ThinkPad).
	const bool checked        = test_shader_format == CRGPU_SHADER_FORMAT_METALLIB;
	const CR_RESULT refused  = CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH;
	set_bindings_run r;
	memset(&r, 0, sizeof(r));

	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	const uint32_t bindings[3]              = {0, 5, 8};
	const CRGPU_DESCRIPTOR_TYPE types[3] = {CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
	                                          CRGPU_DESCRIPTOR_TYPE_SAMPLER};
	for (uint32_t i = 0; i < 3; ++i) {
		layout_desc.bindings[i].binding         = bindings[i];
		layout_desc.bindings[i].descriptor_type = types[i];
		layout_desc.bindings[i].count           = 1;
		layout_desc.bindings[i].stage_flags     = CRGPU_SHADER_STAGE_FRAGMENT | CRGPU_SHADER_STAGE_COMPUTE;
	}
	layout_desc.binding_count            = 3;
	crgpu_descriptor_set_layout layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &layout) == CR_SUCCESS);
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	layout_desc.bindings[0].count           = 1;
	layout_desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	layout_desc.binding_count               = 1;
	crgpu_descriptor_set_layout result_layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &result_layout) == CR_SUCCESS);

	crgpu_shader_module vertex = make_module(device, &crgpu_test_bindings_vert, "bindings vertex");
	const crgpu_test_shader *fragments[5] = {&crgpu_test_bindings_whole_frag, &crgpu_test_bindings_part_frag, &crgpu_test_bindings_extra_frag,
	                                           &crgpu_test_bindings_type_frag, &crgpu_test_bindings_count_frag};
	const crgpu_test_shader *computes[5]  = {&crgpu_test_bindings_whole_comp, &crgpu_test_bindings_none_comp, &crgpu_test_bindings_part_comp,
                                              &crgpu_test_bindings_extra_comp, &crgpu_test_bindings_type_comp};
	crgpu_shader_module fragment_modules[5] = {NULL, NULL, NULL, NULL, NULL};
	if (vertex && layout && result_layout) {
		for (int i = 0; i < 5; ++i) {
			if (i != 0 && !checked)
				continue;
			fragment_modules[i]              = make_module(device, fragments[i], fragments[i]->entry_point);
			crgpu_graphics_pipeline pipeline = NULL;
			if (fragment_modules[i]) {
				const CR_RESULT sr = set_bindings_pipeline(device, vertex, fragment_modules[i], layout, &pipeline);
				// The whole set made; part of it, a binding past it, one of
				// another type and one of another count refused (on Metal,
				// the one backend that makes them), leaving no pipeline.
				CHECK(sr == (i == 0 ? CR_SUCCESS : refused));
				CHECK((sr == CR_SUCCESS) == (pipeline != NULL));
				if (i == 0)
					r.pipeline = pipeline;
				else
					crgpu_graphics_pipeline_destroy(pipeline);
			}
		}
		for (int i = 0; i < 5; ++i) {
			if (i >= 2 && !checked)
				continue;
			crgpu_shader_module module      = make_module(device, computes[i], computes[i]->entry_point);
			crgpu_compute_pipeline pipeline = NULL;
			if (module) {
				const CR_RESULT sr = set_bindings_compute(device, module, layout, result_layout, &pipeline);
				// The whole set, and none of set 0, made; the rest refused
				// (made on Metal only).
				CHECK(sr == (i < 2 ? CR_SUCCESS : refused));
				CHECK((sr == CR_SUCCESS) == (pipeline != NULL));
			}
			crgpu_compute_pipeline_destroy(pipeline);
			crgpu_shader_module_destroy(module);
		}
	}

	// The whole module's draw reads the image's texel, not another member
	// of the argument buffer (the case that read wrong on Metal before).
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets  = 1;
	for (uint32_t i = 0; i < 3; ++i) {
		pool_desc.pool_sizes[i].descriptor_type = types[i];
		pool_desc.pool_sizes[i].count           = 1;
	}
	pool_desc.pool_size_count    = 3;
	crgpu_descriptor_pool pool = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &r.set) == CR_SUCCESS);
	}
	r.texture = make_image(device, NULL, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST, CRGPU_FORMAT_R8G8B8A8_UNORM, 1, 1,
	                       "set bindings texture");
	r.target  = make_image(device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM,
	                       SET_BINDINGS_SIZE, SET_BINDINGS_SIZE, "set bindings target");
	crgpu_image_view texture_view = make_image_view(r.texture, CRGPU_IMAGE_ASPECT_COLOR);
	r.target_view                   = make_image_view(r.target, CRGPU_IMAGE_ASPECT_COLOR);
	// The uniform buffer the module doesn't read, filled with what reading
	// it in the image's place would show.
	const float unread[4]  = {1.0f, 0.0f, 1.0f, 1.0f};
	crgpu_buffer uniform = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_UNIFORM, 256, NULL);
	if (uniform) {
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(uniform, 0, 256, &mapped) == CR_SUCCESS);
		if (mapped) {
			memcpy(mapped, unread, sizeof(unread));
			CHECK(crgpu_buffer_flush(uniform, 0, sizeof(unread)) == CR_SUCCESS);
			crgpu_buffer_unmap(uniform);
		}
	}
	crgpu_sampler_desc sampler_desc;
	memset(&sampler_desc, 0, sizeof(sampler_desc));
	sampler_desc.base.type      = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	sampler_desc.mag_filter     = CRGPU_FILTER_NEAREST;
	sampler_desc.min_filter     = CRGPU_FILTER_NEAREST;
	sampler_desc.mipmap_filter  = CRGPU_FILTER_NEAREST;
	sampler_desc.address_mode_u = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_v = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_w = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.max_anisotropy = 1.0f;
	sampler_desc.debug_name     = "set bindings sampler";
	crgpu_sampler sampler     = NULL;
	CHECK(crgpu_sampler_create(device, &sampler_desc, &sampler) == CR_SUCCESS);
	uint64_t texel_total = 0;
	crgpu_image_get_buffer_copy_size(r.texture, 0, &r.texel_row_pitch, &texel_total);
	uint8_t texels[512];
	memset(texels, 0, sizeof(texels));
	const uint8_t texel[4] = {64, 128, 192, 255};
	memcpy(texels, texel, sizeof(texel));
	if (texel_total >= sizeof(texel) && texel_total <= sizeof(texels))
		r.texel_upload = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, texel_total, texels);
	uint64_t total = 0;
	crgpu_image_get_buffer_copy_size(r.target, 0, &r.row_pitch, &total);
	r.readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);

	if (r.set && uniform && texture_view && sampler) {
		crgpu_descriptor_buffer_info uniform_info = {uniform, 0, 256};
		crgpu_descriptor_image_info texture_info  = {texture_view, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY};
		crgpu_write_descriptor_set writes[3];
		memset(writes, 0, sizeof(writes));
		for (int i = 0; i < 3; ++i) {
			writes[i].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			writes[i].dst_set          = r.set;
			writes[i].dst_binding      = bindings[i];
			writes[i].descriptor_count = 1;
			writes[i].descriptor_type  = types[i];
		}
		writes[0].buffer_info = &uniform_info;
		writes[1].image_info  = &texture_info;
		writes[2].sampler     = sampler;
		crgpu_device_update_descriptor_sets(device, writes, 3);
	}
	const bool ready = r.pipeline && r.set && r.texel_upload && r.target_view && r.readback;
	CHECK(ready);
	if (ready) {
		run_once(queue, allocator, cmd, record_set_bindings, &r);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(r.readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(r.readback, 0, total) == CR_SUCCESS);
			const uint8_t *pixels = (const uint8_t *)mapped;
			CHECK(pixel_is(pixels, (uint32_t)r.row_pitch, 0, 0, 64, 128, 192, 255));
			CHECK(pixel_is(pixels, (uint32_t)r.row_pitch, SET_BINDINGS_SIZE - 1, SET_BINDINGS_SIZE - 1, 64, 128, 192, 255));
			printf("crgpu_objects_test: the set's padded module read its image's texel\n");
			crgpu_buffer_unmap(r.readback);
		}
	}

	crgpu_buffer_destroy(r.readback);
	crgpu_buffer_destroy(r.texel_upload);
	crgpu_sampler_destroy(sampler);
	crgpu_buffer_destroy(uniform);
	crgpu_image_view_destroy(r.target_view);
	crgpu_image_view_destroy(texture_view);
	crgpu_image_destroy(r.target);
	crgpu_image_destroy(r.texture);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_graphics_pipeline_destroy(r.pipeline);
	for (int i = 0; i < 5; ++i)
		crgpu_shader_module_destroy(fragment_modules[i]);
	crgpu_shader_module_destroy(vertex);
	crgpu_descriptor_set_layout_destroy(result_layout);
	crgpu_descriptor_set_layout_destroy(layout);
}

// A device with the features the frame can use that [adapter] has, and the
// frame and the compute shader on it.
// ---- The clip volume's depth (card S84) -------------------------------------

// A primitive is clipped to 0 <= z <= w on every backend: Carrottus GPU
// has no depth clamp, so what lies outside that range is never drawn,
// whether or not a depth test runs. Each case is a quad covering the
// target's middle, its four corners at one clip z and w. "Wide" quads put
// x and y thousands of times past w, as a face a hair in front of a
// perspective eye does (a reversed-depth, infinite far projection puts
// clip z = near and w = distance, so z > w once the face is nearer than
// the near plane); "small" ones stay inside the viewport.
#define CLIP_SIZE 16u
#define CLIP_CASES 6u

typedef struct clip_case {
	const char *what;
	float z, w, reach; // the corners at (+-reach, +-reach, z, w)
	bool drawn;
} clip_case;

static const clip_case clip_cases[CLIP_CASES] = {
    {"inside, small (z 0.5, w 1)", 0.5f, 1.0f, 0.5f, true},
    {"inside, wide (z 1e-4, w 2e-4)", 1e-4f, 2e-4f, 1.0f, true},
    {"z > w, small (z 1.5, w 1)", 1.5f, 1.0f, 0.5f, false},
    {"z > w, wide (z 1e-4, w 5e-5: nearer than a near plane of 1e-4)", 1e-4f, 5e-5f, 1.0f, false},
    {"z < 0, small (z -0.5, w 1)", -0.5f, 1.0f, 0.5f, false},
    {"z < 0, wide (z -1e-4, w 5e-5)", -1e-4f, 5e-5f, 1.0f, false},
};

typedef struct clip_run {
	crgpu_graphics_pipeline pipeline;
	crgpu_image target, depth;
	crgpu_image_view target_view, depth_view;
	crgpu_vertex_buffer_binding vertices;
	crgpu_buffer readback;
	uint64_t row_pitch;
	uint32_t which;
	uint32_t mode;
} clip_run;

static void record_clip(crgpu_command_list cmd, void *context) {
	clip_run *r = (clip_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_command_list_image_barrier_view(cmd, r->depth_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view   = r->target_view;
	pass.color_attachments[0].load_op      = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
	pass.color_attachments[0].clear_color[0] = 0.4f;
	pass.color_attachments[0].clear_color[1] = 0.4f;
	pass.color_attachments[0].clear_color[2] = 0.4f;
	pass.color_attachments[0].clear_color[3] = 1.0f;
	pass.color_attachment_count            = 1;
	pass.depth_attachment.image_view       = r->depth_view;
	pass.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_DONT_CARE;
	// The image's own clear value (make_image()); both inside cases' depth
	// (0.5) is greater.
	pass.depth_attachment.clear_depth      = 0.25f;
	pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_DONT_CARE;
	pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_DONT_CARE;
	pass.width                             = CLIP_SIZE;
	pass.height                            = CLIP_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)CLIP_SIZE, (float)CLIP_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)CLIP_SIZE, (float)CLIP_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->pipeline);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->vertices);
	const float color[4] = {0.0f, 0.8f, 0.2f, 1.0f};
	crgpu_command_list_push_graphics_constants(cmd, r->pipeline, 0, sizeof(color), color);
	crgpu_command_list_draw(cmd, 6, r->which * 6);
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = CLIP_SIZE;
	copy.height            = CLIP_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->readback, &copy) == CR_SUCCESS);
}

// Mode 0 draws with no depth test; 1 with reversed depth's test; 2 with it
// and a slope-scaled bias away from the eye (reversed depth's: negative).
static crgpu_graphics_pipeline clip_pipeline(crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment, uint32_t mode) {
	const bool depth_tested = mode > 0;
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                         = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name                        = mode == 2 ? "clip depth biased" : depth_tested ? "clip depth tested" : "clip";
	desc.vertex_module                     = vertex;
	desc.fragment_module                   = fragment;
	desc.vertex_attributes[0].location     = 0;
	desc.vertex_attributes[0].binding      = 0;
	desc.vertex_attributes[0].format       = CRGPU_FORMAT_R32G32B32A32_FLOAT;
	desc.vertex_attribute_count            = 1;
	desc.vertex_bindings[0].binding        = 0;
	desc.vertex_bindings[0].stride         = 4 * sizeof(float);
	desc.vertex_binding_count              = 1;
	desc.primitive_topology                = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                         = CRGPU_CULL_MODE_NONE;
	// Reversed depth's test: nearer is greater.
	desc.depth_test_enable                 = depth_tested;
	desc.depth_write_enable                = depth_tested;
	desc.depth_compare_op                  = depth_tested ? CRGPU_COMPARE_OP_GREATER : CRGPU_COMPARE_OP_ALWAYS;
	if (mode == 2) {
		desc.depth_bias_constant = -4;
		desc.depth_bias_slope    = -2.0f;
	}
	desc.color_attachment_formats[0]       = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count            = 1;
	desc.depth_format                      = CRGPU_FORMAT_D32_FLOAT;
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = 4 * sizeof(float);
	desc.push_constant_range_count           = 1;
	crgpu_graphics_pipeline pipeline       = NULL;
	CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

static void test_clip_depth(crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd) {
	clip_run r;
	memset(&r, 0, sizeof(r));
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_clip_vert, "clip vertex");
	crgpu_shader_module fragment = make_module(device, &crgpu_test_objects_clip_frag, "clip fragment");
	float corners[CLIP_CASES * 6][4];
	static const float signs[6][2] = {{-1, -1}, {1, -1}, {-1, 1}, {-1, 1}, {1, -1}, {1, 1}};
	for (uint32_t c = 0; c < CLIP_CASES; ++c)
		for (uint32_t v = 0; v < 6; ++v) {
			// A small quad's x and y are reach times w (half the viewport's
			// width across); a wide one's are reach itself, thousands of
			// times w.
			const clip_case *k = &clip_cases[c];
			const float scale  = k->reach < 1.0f ? k->reach * k->w : k->reach;
			corners[c * 6 + v][0] = signs[v][0] * scale;
			corners[c * 6 + v][1] = signs[v][1] * scale;
			corners[c * 6 + v][2] = k->z;
			corners[c * 6 + v][3] = k->w;
		}
	crgpu_buffer vertex_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(corners), corners);
	r.vertices                   = make_binding(vertex_buffer, 0, sizeof(corners));
	r.target = make_image(device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM, CLIP_SIZE,
	                      CLIP_SIZE, "clip target");
	r.depth       = make_image(device, NULL, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, CRGPU_FORMAT_D32_FLOAT, CLIP_SIZE, CLIP_SIZE, "clip depth");
	r.target_view = make_image_view(r.target, CRGPU_IMAGE_ASPECT_COLOR);
	r.depth_view  = make_image_view(r.depth, CRGPU_IMAGE_ASPECT_DEPTH);
	uint64_t total = 0;
	if (r.target) {
		crgpu_image_get_buffer_copy_size(r.target, 0, &r.row_pitch, &total);
		r.readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);
	}
	crgpu_graphics_pipeline pipelines[3] = {NULL, NULL, NULL};
	if (vertex && fragment)
		for (uint32_t m = 0; m < 3; ++m)
			pipelines[m] = clip_pipeline(device, vertex, fragment, m);
	uint32_t wrong = 0;
	if (pipelines[0] && pipelines[1] && pipelines[2] && r.vertices.buffer && r.target_view && r.depth_view && r.readback) {
		for (uint32_t p = 0; p < 3; ++p)
			for (uint32_t c = 0; c < CLIP_CASES; ++c) {
				r.pipeline     = pipelines[p];
				r.which        = c;
				r.mode         = p;
				run_once(queue, allocator, cmd, record_clip, &r);
				void *mapped = NULL;
				CHECK(crgpu_buffer_map(r.readback, 0, total, &mapped) == CR_SUCCESS);
				if (!mapped)
					continue;
				CHECK(crgpu_buffer_invalidate(r.readback, 0, total) == CR_SUCCESS);
				const uint8_t *middle = (const uint8_t *)mapped + (size_t)(CLIP_SIZE / 2) * r.row_pitch + (size_t)(CLIP_SIZE / 2) * 4;
				const bool drawn      = middle[0] == 0 && middle[1] == 204 && middle[2] == 51;
				const bool clear      = middle[0] == 102 && middle[1] == 102 && middle[2] == 102;
				if (drawn != clip_cases[c].drawn || (!drawn && !clear)) {
					fprintf(stderr, "  %s%s: the middle is (%u, %u, %u), %s\n", clip_cases[c].what,
					        r.mode == 2 ? ", depth tested and biased" : r.mode == 1 ? ", depth tested" : "",
					        middle[0], middle[1], middle[2], clip_cases[c].drawn ? "expected drawn" : "expected clipped, nothing drawn");
					++wrong;
				}
				crgpu_buffer_unmap(r.readback);
			}
	}
	CHECK(wrong == 0);
	printf("crgpu_objects_test: the clip volume's depth: %u cases, with no depth test, with one and with one and a bias, %u wrong\n",
	       CLIP_CASES, wrong);
	crgpu_graphics_pipeline_destroy(pipelines[2]);
	crgpu_graphics_pipeline_destroy(pipelines[1]);
	crgpu_graphics_pipeline_destroy(pipelines[0]);
	crgpu_buffer_destroy(r.readback);
	crgpu_image_view_destroy(r.depth_view);
	crgpu_image_view_destroy(r.target_view);
	crgpu_image_destroy(r.depth);
	crgpu_image_destroy(r.target);
	crgpu_buffer_destroy(vertex_buffer);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
}

// ---- A pass's viewport and scissor (card S110) ------------------------------

// A pass starts with no viewport and no scissor rectangle, and nothing set in
// an earlier pass, or outside one, is carried into it
// (crgpu_command_list_set_viewports()). A target of VS_COLUMNS columns,
// VS_CELL pixels each; every draw is a quad over the whole clip volume, so
// only the viewport and the scissor rectangle bound it, and both are set to
// the same columns. Vulkan and D3D12 keep both across passes, so these can't
// fail there: they guard Metal's new encoder per pass.
#define VS_CELL 8u
#define VS_COLUMNS 8u
#define VS_WIDTH (VS_CELL * VS_COLUMNS)

enum {
	VS_ACROSS,      // T1a: pass 1 the left half, pass 2 the right half (and the indexed indirect draw and the mesh dispatch)
	VS_SAME,        // T1b: pass 2 sets the same left half as pass 1
	VS_OUTSIDE,     // T1c: the whole target set outside any pass, the right half inside pass 2
	VS_BUNDLES,     // T2: two bundles, each executed after its half is set
	VS_NO_VIEWPORT, // the provoked misuse: the scissor set, no viewport
	VS_NO_SCISSOR,  // the provoked misuse: the viewport set, no scissor
};

typedef struct vs_run {
	crgpu_graphics_pipeline pipeline, meshed;
	crgpu_image target;
	crgpu_image_view target_view;
	crgpu_vertex_buffer_binding vertices;
	crgpu_buffer vertex_buffer, indices, indirect, readback;
	uint64_t row_pitch, total;
	crgpu_command_allocator bundle_allocator;
	crgpu_command_list bundles[2];
	uint32_t which;
} vs_run;

// The colours: A, B, C (the indexed indirect draw), D (the mesh dispatch).
static const float vs_colors[4][4] = {{1.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}};

static void vs_set(crgpu_command_list cmd, uint32_t first_column, uint32_t columns, bool viewport, bool scissor) {
	if (viewport) {
		CRGPU_VIEWPORT v = {(float)(first_column * VS_CELL), 0.0f, (float)(columns * VS_CELL), (float)VS_CELL, 0.0f, 1.0f};
		crgpu_command_list_set_viewports(cmd, 0, 1, &v);
	}
	if (scissor) {
		CRGPU_SCISSOR_RECT s = {(float)(first_column * VS_CELL), 0.0f, (float)(columns * VS_CELL), (float)VS_CELL};
		crgpu_command_list_set_scissor_rects(cmd, 0, 1, &s);
	}
}

static void vs_draw(vs_run *r, crgpu_command_list cmd, uint32_t color) {
	crgpu_command_list_bind_graphics_pipeline(cmd, r->pipeline);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->vertices);
	crgpu_command_list_push_graphics_constants(cmd, r->pipeline, 0, sizeof(vs_colors[color]), vs_colors[color]);
	crgpu_command_list_draw(cmd, 6, 0);
}

static void vs_begin(vs_run *r, crgpu_command_list cmd, bool clear, bool bundles) {
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                           = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view     = r->target_view;
	pass.color_attachments[0].load_op        = clear ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
	pass.color_attachments[0].store_op       = CRGPU_STORE_OP_STORE;
	pass.color_attachments[0].clear_color[0] = 0.4f;
	pass.color_attachments[0].clear_color[1] = 0.4f;
	pass.color_attachments[0].clear_color[2] = 0.4f;
	pass.color_attachments[0].clear_color[3] = 1.0f;
	pass.color_attachment_count              = 1;
	pass.width                               = VS_WIDTH;
	pass.height                              = VS_CELL;
	pass.will_execute_bundles                = bundles;
	crgpu_command_list_begin_rendering(cmd, &pass);
}

static void record_viewport_scissor(crgpu_command_list cmd, void *context) {
	vs_run *r = (vs_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	switch (r->which) {
	case VS_ACROSS:
		vs_begin(r, cmd, true, false);
		vs_set(cmd, 0, VS_COLUMNS / 2, true, true);
		vs_draw(r, cmd, 0);
		crgpu_command_list_end_rendering(cmd);
		vs_begin(r, cmd, false, false);
		vs_set(cmd, VS_COLUMNS / 2, VS_COLUMNS / 2, true, true);
		vs_draw(r, cmd, 1);
		// Column 6: an indexed indirect draw; column 7: a mesh dispatch.
		vs_set(cmd, 6, 1, true, true);
		crgpu_command_list_set_index_buffer(cmd, r->indices, 0, 6 * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
		crgpu_command_list_push_graphics_constants(cmd, r->pipeline, 0, sizeof(vs_colors[2]), vs_colors[2]);
		crgpu_command_list_draw_indexed_indirect(cmd, r->indirect, 0, 1, sizeof(crgpu_draw_indexed_indirect_args));
		if (r->meshed) {
			vs_set(cmd, 7, 1, true, true);
			crgpu_command_list_bind_graphics_pipeline(cmd, r->meshed);
			crgpu_command_list_push_graphics_constants(cmd, r->meshed, 0, sizeof(vs_colors[3]), vs_colors[3]);
			crgpu_command_list_dispatch_mesh(cmd, 1, 1, 1);
		}
		crgpu_command_list_end_rendering(cmd);
		break;
	case VS_SAME:
		vs_begin(r, cmd, true, false);
		vs_set(cmd, 0, VS_COLUMNS / 2, true, true);
		vs_draw(r, cmd, 0);
		crgpu_command_list_end_rendering(cmd);
		vs_begin(r, cmd, false, false);
		vs_set(cmd, 0, VS_COLUMNS / 2, true, true);
		vs_draw(r, cmd, 1);
		crgpu_command_list_end_rendering(cmd);
		break;
	case VS_OUTSIDE:
		vs_begin(r, cmd, true, false);
		crgpu_command_list_end_rendering(cmd);
		vs_set(cmd, 0, VS_COLUMNS, true, true);
		vs_begin(r, cmd, false, false);
		vs_set(cmd, VS_COLUMNS / 2, VS_COLUMNS / 2, true, true);
		vs_draw(r, cmd, 1);
		crgpu_command_list_end_rendering(cmd);
		break;
	case VS_BUNDLES:
#if CRGPU_EXT_BUNDLES
		vs_begin(r, cmd, true, true);
		vs_set(cmd, 0, VS_COLUMNS / 2, true, true);
		crgpu_command_list_execute_bundle(cmd, r->bundles[0]);
		vs_set(cmd, VS_COLUMNS / 2, VS_COLUMNS / 2, true, true);
		crgpu_command_list_execute_bundle(cmd, r->bundles[1]);
		crgpu_command_list_end_rendering(cmd);
#endif
		break;
	case VS_NO_VIEWPORT:
	case VS_NO_SCISSOR:
		vs_begin(r, cmd, true, false);
		vs_set(cmd, 0, VS_COLUMNS, r->which == VS_NO_SCISSOR, r->which == VS_NO_VIEWPORT);
		vs_draw(r, cmd, 0);
		crgpu_command_list_end_rendering(cmd);
		return; // never submitted: nothing to copy out
	}
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = VS_WIDTH;
	copy.height            = VS_CELL;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->readback, &copy) == CR_SUCCESS);
}

static crgpu_graphics_pipeline vs_pipeline(crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module mesh, crgpu_shader_module fragment) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type       = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name      = mesh ? "viewport scissor meshed" : "viewport scissor";
	desc.fragment_module = fragment;
	if (mesh) {
		desc.mesh_module = mesh;
	} else {
		desc.vertex_module                 = vertex;
		desc.vertex_attributes[0].location = 0;
		desc.vertex_attributes[0].binding  = 0;
		desc.vertex_attributes[0].format   = CRGPU_FORMAT_R32G32B32A32_FLOAT;
		desc.vertex_attribute_count        = 1;
		desc.vertex_bindings[0].binding    = 0;
		desc.vertex_bindings[0].stride     = 4 * sizeof(float);
		desc.vertex_binding_count          = 1;
	}
	desc.primitive_topology                  = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                           = CRGPU_CULL_MODE_NONE;
	desc.depth_compare_op                    = CRGPU_COMPARE_OP_ALWAYS;
	desc.color_attachment_formats[0]         = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count              = 1;
	desc.depth_format                        = CRGPU_FORMAT_UNKNOWN;
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = 4 * sizeof(float);
	desc.push_constant_range_count           = 1;
	crgpu_graphics_pipeline pipeline         = NULL;
	CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

// Everything but the mesh pipeline and the bundles; true when all of it was
// made.
static bool vs_setup(vs_run *r, crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment) {
	// A quad over the whole clip volume, at depth 0.5, as six corners, then
	// the six indices of its two triangles.
	static const float corners[6][4] = {{-1, -1, 0.5f, 1}, {1, -1, 0.5f, 1}, {-1, 1, 0.5f, 1}, {-1, 1, 0.5f, 1}, {1, -1, 0.5f, 1}, {1, 1, 0.5f, 1}};
	static const uint16_t indices[6] = {0, 1, 2, 3, 4, 5};
	const crgpu_draw_indexed_indirect_args indexed = {6, 1, 0, 0, 0};
	r->vertex_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(corners), corners);
	r->vertices      = make_binding(r->vertex_buffer, 0, sizeof(corners));
	r->indices       = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDEX, sizeof(indices), indices);
	r->indirect      = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDIRECT, sizeof(indexed), &indexed);
	r->target        = make_image(device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM,
	                              VS_WIDTH, VS_CELL, "viewport scissor target");
	r->target_view   = make_image_view(r->target, CRGPU_IMAGE_ASPECT_COLOR);
	if (r->target) {
		crgpu_image_get_buffer_copy_size(r->target, 0, &r->row_pitch, &r->total);
		r->readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->total, NULL);
	}
	if (vertex && fragment)
		r->pipeline = vs_pipeline(device, vertex, NULL, fragment);
	return r->vertex_buffer && r->indices && r->indirect && r->target_view && r->readback && r->pipeline;
}

static void vs_teardown(vs_run *r) {
	crgpu_command_list_destroy(r->bundles[1]);
	crgpu_command_list_destroy(r->bundles[0]);
	crgpu_command_allocator_destroy(r->bundle_allocator);
	crgpu_graphics_pipeline_destroy(r->meshed);
	crgpu_graphics_pipeline_destroy(r->pipeline);
	crgpu_buffer_destroy(r->readback);
	crgpu_image_view_destroy(r->target_view);
	crgpu_image_destroy(r->target);
	crgpu_buffer_destroy(r->indirect);
	crgpu_buffer_destroy(r->indices);
	crgpu_buffer_destroy(r->vertex_buffer);
}

#if CRGPU_EXT_BUNDLES
// Bundle i draws colour i, recorded under the half it will be executed in.
static bool vs_record_bundles(vs_run *r, crgpu_device device) {
	crgpu_command_allocator_desc ad;
	memset(&ad, 0, sizeof(ad));
	ad.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	ad.type      = CRGPU_COMMAND_LIST_TYPE_BUNDLE;
	CHECK(crgpu_command_allocator_create(device, &ad, &r->bundle_allocator) == CR_SUCCESS);
	if (!r->bundle_allocator)
		return false;
	for (uint32_t i = 0; i < 2; ++i) {
		CHECK(crgpu_command_list_create(r->bundle_allocator, &r->bundles[i]) == CR_SUCCESS);
		if (!r->bundles[i])
			return false;
		const float x = (float)(i * (VS_COLUMNS / 2) * VS_CELL);
		const float w = (float)((VS_COLUMNS / 2) * VS_CELL);
		crgpu_bundle_inheritance_desc inherit;
		memset(&inherit, 0, sizeof(inherit));
		inherit.base.type                   = CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC;
		inherit.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
		inherit.color_attachment_count      = 1;
		inherit.depth_format                = CRGPU_FORMAT_UNKNOWN;
		inherit.viewport                    = (CRGPU_VIEWPORT){x, 0.0f, w, (float)VS_CELL, 0.0f, 1.0f};
		inherit.scissor_rect                = (CRGPU_SCISSOR_RECT){x, 0.0f, w, (float)VS_CELL};
		crgpu_command_list_begin_bundle(r->bundles[i], &inherit);
		vs_draw(r, r->bundles[i], i);
		crgpu_command_list_end(r->bundles[i]);
	}
	return true;
}
#endif

// Each column's middle is its expected colour: 0 to 3 a colour of
// vs_colors, -1 the clear grey.
static uint32_t vs_check(vs_run *r, const int want[VS_COLUMNS], const char *what) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->readback, 0, r->total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return 1;
	CHECK(crgpu_buffer_invalidate(r->readback, 0, r->total) == CR_SUCCESS);
	uint32_t wrong = 0;
	for (uint32_t c = 0; c < VS_COLUMNS; ++c) {
		const int k = want[c];
		const int red = k < 0 ? 102 : (int)(vs_colors[k][0] * 255.0f), green = k < 0 ? 102 : (int)(vs_colors[k][1] * 255.0f);
		const int blue = k < 0 ? 102 : (int)(vs_colors[k][2] * 255.0f);
		if (!pixel_is((const uint8_t *)mapped, (uint32_t)r->row_pitch, c * VS_CELL + VS_CELL / 2, VS_CELL / 2, red, green, blue, 255)) {
			fprintf(stderr, "  %s: column %u wrong\n", what, c);
			++wrong;
		}
	}
	crgpu_buffer_unmap(r->readback);
	return wrong;
}

static void test_viewport_scissor(crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd) {
	vs_run r;
	memset(&r, 0, sizeof(r));
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_clip_vert, "viewport scissor vertex");
	crgpu_shader_module fragment = make_module(device, &crgpu_test_objects_clip_frag, "viewport scissor fragment");
	crgpu_shader_module mesh     = NULL;
	if (crgpu_device_get_features(device) & CRGPU_FEATURE_MESH_SHADING)
		mesh = make_module(device, &crgpu_test_objects_clip_mesh, "viewport scissor mesh");
	else
		printf("crgpu_objects_test: a pass's viewport and scissor: no mesh shading, its mesh dispatch not run\n");
	if (vs_setup(&r, device, vertex, fragment)) {
		if (mesh && fragment)
			r.meshed = vs_pipeline(device, NULL, mesh, fragment);
		uint32_t wrong = 0;
		// T1a: A | B, then C in column 6 and D in column 7 (B where no mesh
		// dispatch ran).
		const int across[VS_COLUMNS] = {0, 0, 0, 0, 1, 1, 2, r.meshed ? 3 : 1};
		r.which = VS_ACROSS;
		run_once(queue, allocator, cmd, record_viewport_scissor, &r);
		wrong += vs_check(&r, across, "T1a, each pass its own half");
		// T1b: B | clear.
		const int same[VS_COLUMNS] = {1, 1, 1, 1, -1, -1, -1, -1};
		r.which = VS_SAME;
		run_once(queue, allocator, cmd, record_viewport_scissor, &r);
		wrong += vs_check(&r, same, "T1b, the same half set again in pass 2");
		// T1c: clear | B.
		const int outside[VS_COLUMNS] = {-1, -1, -1, -1, 1, 1, 1, 1};
		r.which = VS_OUTSIDE;
		run_once(queue, allocator, cmd, record_viewport_scissor, &r);
		wrong += vs_check(&r, outside, "T1c, the whole target set outside a pass");
#if CRGPU_EXT_BUNDLES
		// T2: A | B, each from its bundle.
		if (vs_record_bundles(&r, device)) {
			const int bundled[VS_COLUMNS] = {0, 0, 0, 0, 1, 1, 1, 1};
			r.which = VS_BUNDLES;
			run_once(queue, allocator, cmd, record_viewport_scissor, &r);
			wrong += vs_check(&r, bundled, "T2, two bundles, each half set before it");
		} else {
			CHECK(!"the viewport and scissor bundles were recorded");
		}
#else
		printf("crgpu_objects_test: a pass's viewport and scissor: no bundles in this build, T2 not run\n");
#endif
		CHECK(wrong == 0);
		printf("crgpu_objects_test: a pass's viewport and scissor: T1a (indexed indirect%s), T1b, T1c%s, %u columns wrong\n",
		       r.meshed ? " and mesh" : "", CRGPU_EXT_BUNDLES ? ", T2" : "", wrong);
	} else {
		CHECK(!"the viewport and scissor tests' objects were made");
	}
	vs_teardown(&r);
	crgpu_shader_module_destroy(mesh);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
}

// ---- Read-only depth (card A11) and the stencil test (card A5) --------------

// A 16 x 16 target and a depth and stencil image (or depth alone, where the
// adapter samples no depth and stencil format), the left half and the right
// half drawn apart. Every quad is two triangles of clip positions with w 1
// (objects_clip_vert): its z is its depth.
#define DS_SIZE 16u

enum {
	DS_QUAD_LEFT,       // the left half, z 0.25
	DS_QUAD_RIGHT,      // the right half, z 0.75
	DS_QUAD_FULL,       // everything, z 0.5
	DS_QUAD_TOP,        // the top half, z 0.5
	DS_QUAD_PROBE,      // everything, z 0.4
	DS_QUAD_FRONT,      // the left half, counter-clockwise (front)
	DS_QUAD_BACK,       // the right half, clockwise (back)
	DS_QUADS
};

// How the read-only pass is reached and what is read-only in it.
enum {
	DS_RO_IMAGE_BARRIER,    // DEPTH_STENCIL_READ_ONLY by crgpu_command_list_image_barrier()
	DS_RO_PIPELINE_BARRIER, // the same by crgpu_command_list_pipeline_barrier()'s DEPTH_READ
	DS_MIXED_DEPTH_RO,      // DEPTH_READ_ONLY_STENCIL_ATTACHMENT: depth sampled, stencil written
	DS_MIXED_STENCIL_RO,    // DEPTH_ATTACHMENT_STENCIL_READ_ONLY: depth written, stencil tested
	DS_CASES
};

static const char *const ds_case_names[DS_CASES] = {
    "read-only depth by an image barrier",
    "read-only depth by a pipeline barrier (DEPTH_READ)",
    "depth read-only, stencil written",
    "depth written, stencil read-only",
};

typedef struct ds_run {
	CRGPU_FORMAT format;
	bool stencil; // the format has a stencil aspect
	crgpu_image target, depth;
	crgpu_image_view target_view, depth_view, depth_sampled_view;
	crgpu_buffer vertex_buffer;
	crgpu_vertex_buffer_binding vertices;
	crgpu_buffer readback;
	uint64_t row_pitch, readback_size;      // the copy size query's: D3D12's last row is tight
	crgpu_descriptor_set set;
	crgpu_graphics_pipeline write;          // depth ALWAYS, written; stencil REPLACE where stencil
	crgpu_graphics_pipeline read;           // depth LESS, not written; samples depth
	crgpu_graphics_pipeline read_stencil;   // read, and stencil REPLACE wherever depth passes
	crgpu_graphics_pipeline stencil_equal;  // no depth test; stencil EQUAL, nothing written
	crgpu_graphics_pipeline depth_write_eq; // depth ALWAYS, written; stencil EQUAL, nothing written
	crgpu_graphics_pipeline probe;          // depth GREATER, not written
	uint32_t which;
	bool provoke; // draw with the depth-writing pipeline in the read-only pass
	bool depth_only; // D32_FLOAT whatever the adapter samples
} ds_run;

static void ds_quad(float out[6][4], float x0, float y0, float x1, float y1, float z, bool clockwise) {
	// Clip space is +Y up; counter-clockwise as seen is (x0,y0) (x1,y0) (x1,y1).
	const float ccw[6][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y0}, {x1, y1}, {x0, y1}};
	for (int v = 0; v < 6; ++v) {
		const int k  = clockwise ? 5 - v : v;
		out[v][0]    = ccw[k][0];
		out[v][1]    = ccw[k][1];
		out[v][2]    = z;
		out[v][3]    = 1.0f;
	}
}

static crgpu_stencil_face_desc ds_face(CRGPU_STENCIL_OP fail, CRGPU_STENCIL_OP pass, CRGPU_STENCIL_OP depth_fail, CRGPU_COMPARE_OP compare) {
	crgpu_stencil_face_desc face;
	face.fail_op       = fail;
	face.pass_op       = pass;
	face.depth_fail_op = depth_fail;
	face.compare_op    = compare;
	return face;
}

static crgpu_graphics_pipeline_stencil_desc ds_stencil(crgpu_stencil_face_desc front, crgpu_stencil_face_desc back, uint8_t read_mask,
                                                       uint8_t write_mask) {
	crgpu_graphics_pipeline_stencil_desc s;
	memset(&s, 0, sizeof(s));
	s.base.type  = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_STENCIL_DESC;
	s.front      = front;
	s.back       = back;
	s.read_mask  = read_mask;
	s.write_mask = write_mask;
	return s;
}

// The clip shaders' pipeline over [format]: [fragment] with [layout] where
// given, the depth test as asked, and [stencil] chained where given.
static crgpu_graphics_pipeline_desc ds_pipeline_desc(crgpu_shader_module vertex, crgpu_shader_module fragment, crgpu_descriptor_set_layout layout,
                                                     CRGPU_FORMAT format, bool depth_test, bool depth_write, CRGPU_COMPARE_OP compare,
                                                     const crgpu_graphics_pipeline_stencil_desc *stencil, const char *name) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                     = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.base.next                     = stencil ? &stencil->base : NULL;
	desc.debug_name                    = name;
	desc.vertex_module                 = vertex;
	desc.fragment_module               = fragment;
	desc.vertex_attributes[0].location = 0;
	desc.vertex_attributes[0].binding  = 0;
	desc.vertex_attributes[0].format   = CRGPU_FORMAT_R32G32B32A32_FLOAT;
	desc.vertex_attribute_count        = 1;
	desc.vertex_bindings[0].binding    = 0;
	desc.vertex_bindings[0].stride     = 4 * sizeof(float);
	desc.vertex_binding_count          = 1;
	desc.primitive_topology            = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                     = CRGPU_CULL_MODE_NONE;
	desc.front_face_ccw                = true;
	desc.depth_test_enable             = depth_test;
	desc.depth_write_enable            = depth_write;
	desc.depth_compare_op              = compare;
	desc.color_attachment_formats[0]   = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count        = 1;
	desc.depth_format                  = format;
	if (layout) {
		desc.descriptor_set_layouts[0]   = layout;
		desc.descriptor_set_layout_count = 1;
	}
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = 4 * sizeof(float);
	desc.push_constant_range_count           = 1;
	return desc;
}

static crgpu_graphics_pipeline ds_pipeline(crgpu_device device, const crgpu_graphics_pipeline_desc *desc) {
	crgpu_graphics_pipeline pipeline = NULL;
	const CR_RESULT sr               = crgpu_graphics_pipeline_create(device, desc, &pipeline);
	if (sr != CR_SUCCESS)
		fprintf(stderr, "  pipeline %s: %s\n", desc->debug_name, cr_result_str(sr));
	CHECK(sr == CR_SUCCESS);
	return pipeline;
}

static void ds_color(crgpu_command_list cmd, crgpu_graphics_pipeline pipeline, float r, float g, float b) {
	const float color[4] = {r, g, b, 1.0f};
	crgpu_command_list_push_graphics_constants(cmd, pipeline, 0, sizeof(color), color);
}

static void ds_draw(crgpu_command_list cmd, uint32_t quad) { crgpu_command_list_draw(cmd, 6, quad * 6); }

// A pass over the target (loaded unless [clear]) and the depth attachment,
// read-only in [layout] where it isn't 0.
static void ds_begin(ds_run *r, crgpu_command_list cmd, bool clear, CRGPU_IMAGE_LAYOUT layout) {
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	crgpu_rendering_depth_read_only_desc read_only;
	memset(&read_only, 0, sizeof(read_only));
	read_only.base.type               = CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC;
	read_only.depth_attachment_layout = layout;
	pass.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.base.next                         = layout ? &read_only.base : NULL;
	pass.color_attachments[0].image_view   = r->target_view;
	pass.color_attachments[0].load_op      = clear ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
	pass.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
	pass.color_attachments[0].clear_color[0] = 0.4f;
	pass.color_attachments[0].clear_color[1] = 0.4f;
	pass.color_attachments[0].clear_color[2] = 0.4f;
	pass.color_attachments[0].clear_color[3] = 1.0f;
	pass.color_attachment_count            = 1;
	pass.depth_attachment.image_view       = r->depth_view;
	pass.depth_attachment.depth_load_op    = clear ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
	pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
	pass.depth_attachment.stencil_load_op  = clear ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
	pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_STORE;
	pass.depth_attachment.clear_depth      = 1.0f;
	pass.depth_attachment.clear_stencil    = 0;
	pass.width                             = DS_SIZE;
	pass.height                            = DS_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)DS_SIZE, (float)DS_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)DS_SIZE, (float)DS_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->vertices);
}

static void ds_copy_out(ds_run *r, crgpu_command_list cmd) {
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = DS_SIZE;
	copy.height            = DS_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->readback, &copy) == CR_SUCCESS);
}

static const CRGPU_IMAGE_LAYOUT ds_case_layouts[DS_CASES] = {
    CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY,
    CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY,
    CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT,
    CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY,
};

static void ds_depth_state(crgpu_command_list cmd, crgpu_image image, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_image_barrier barrier;
	memset(&barrier, 0, sizeof(barrier));
	barrier.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_BARRIER;
	barrier.image        = image;
	barrier.state_before = before;
	barrier.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, NULL, 0, &barrier, 1);
}

// Pass 1 writes depth (and stencil 7 on the left, 9 on the right) and
// paints everything black; pass 2 is the case's read-only pass; pass 3,
// for the mixed cases, reads back what pass 2 wrote.
static void record_read_only_depth(crgpu_command_list cmd, void *context) {
	ds_run *r                     = (ds_run *)context;
	const CRGPU_IMAGE_LAYOUT ro = ds_case_layouts[r->which];
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);

	ds_begin(r, cmd, true, 0);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->write);
	ds_color(cmd, r->write, 0.0f, 0.0f, 0.0f);
	if (r->stencil)
		crgpu_command_list_set_stencil_reference(cmd, 7);
	ds_draw(cmd, DS_QUAD_LEFT);
	if (r->stencil)
		crgpu_command_list_set_stencil_reference(cmd, 9);
	ds_draw(cmd, DS_QUAD_RIGHT);
	crgpu_command_list_end_rendering(cmd);

	if (r->which == DS_RO_PIPELINE_BARRIER)
		ds_depth_state(cmd, r->depth, CRGPU_RESOURCE_STATE_DEPTH_WRITE, CRGPU_RESOURCE_STATE_DEPTH_READ);
	else
		crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, ro);

	ds_begin(r, cmd, false, ro);
	if (r->which == DS_MIXED_STENCIL_RO) {
		// Depth written where the stencil is 7 (the left half): green.
		crgpu_command_list_bind_graphics_pipeline(cmd, r->depth_write_eq);
		crgpu_command_list_set_stencil_reference(cmd, 7);
		ds_color(cmd, r->depth_write_eq, 0.0f, 1.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_FULL);
	} else {
		// z 0.5 passes LESS on the right (0.75) and not on the left (0.25);
		// where it passes, the depth it samples there is the red.
		crgpu_graphics_pipeline p = r->provoke ? r->write : r->which == DS_MIXED_DEPTH_RO ? r->read_stencil : r->read;
		crgpu_command_list_bind_graphics_pipeline(cmd, p);
		if (!r->provoke)
			crgpu_command_list_bind_graphics_descriptor_sets(cmd, p, 0, &r->set, 1);
		if (r->which == DS_MIXED_DEPTH_RO || (r->provoke && r->stencil))
			crgpu_command_list_set_stencil_reference(cmd, 3);
		ds_color(cmd, p, 0.0f, 0.2f, 0.8f);
		ds_draw(cmd, DS_QUAD_FULL);
	}
	crgpu_command_list_end_rendering(cmd);

	// The provoked misuse leaves the image as it is: a barrier out of the
	// read-only layout would order nothing against the draw's write, which
	// synchronization validation reports as a second message.
	if (r->provoke) {
		ds_copy_out(r, cmd);
		return;
	}
	if (r->which == DS_RO_PIPELINE_BARRIER)
		ds_depth_state(cmd, r->depth, CRGPU_RESOURCE_STATE_DEPTH_READ, CRGPU_RESOURCE_STATE_DEPTH_WRITE);
	else
		crgpu_command_list_image_barrier(cmd, r->depth, ro, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);

	if (r->which == DS_MIXED_DEPTH_RO) {
		// The stencil pass 2 wrote: 3 on the right only. The top half drawn
		// blue where it is 3.
		ds_begin(r, cmd, false, 0);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->stencil_equal);
		crgpu_command_list_set_stencil_reference(cmd, 3);
		ds_color(cmd, r->stencil_equal, 0.0f, 0.0f, 1.0f);
		ds_draw(cmd, DS_QUAD_TOP);
		crgpu_command_list_end_rendering(cmd);
	} else if (r->which == DS_MIXED_STENCIL_RO) {
		// The depth pass 2 wrote: 0.5 on the left. z 0.4 passes GREATER
		// nowhere (0.5 left, 0.75 right); over 0.25, unwritten, it would.
		ds_begin(r, cmd, false, 0);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->probe);
		ds_color(cmd, r->probe, 1.0f, 0.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_PROBE);
		crgpu_command_list_end_rendering(cmd);
	}
	ds_copy_out(r, cmd);
}

// The format test_read_only_depth renders and samples: the first depth and
// stencil format the adapter takes as an attachment and samples, else
// D32_FLOAT (depth alone: the mixed cases and the stencil test skipped).
static CRGPU_FORMAT ds_choose_format(crgpu_adapter adapter, bool *out_stencil) {
	const CRGPU_FORMAT candidates[2] = {CRGPU_FORMAT_D32_FLOAT_S8X24_UINT, CRGPU_FORMAT_D24_UNORM_S8_UINT};
	const CRGPU_FORMAT_CAPABILITIES need = CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT | CRGPU_FORMAT_CAPABILITY_SAMPLED;
	for (int i = 0; i < 2; ++i) {
		CRGPU_FORMAT_CAPABILITIES caps = 0;
		if (crgpu_adapter_get_format_capabilities(adapter, candidates[i], &caps) == CR_SUCCESS && (caps & need) == need) {
			*out_stencil = true;
			return candidates[i];
		}
	}
	*out_stencil = false;
	return CRGPU_FORMAT_D32_FLOAT;
}

static crgpu_image ds_make_depth(crgpu_device device, CRGPU_FORMAT format) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                       = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage                           = CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT | CRGPU_IMAGE_USAGE_SAMPLED;
	desc.type                            = CRGPU_IMAGE_TYPE_2D;
	desc.format                          = format;
	desc.clear_value.format              = format;
	desc.clear_value.depth_stencil.depth = 1.0f;
	desc.width                           = DS_SIZE;
	desc.height                          = DS_SIZE;
	desc.depth                           = 1;
	desc.array_layers                    = 1;
	desc.mip_levels                      = 1;
	desc.debug_name                      = "read-only depth image";
	crgpu_image image                    = NULL;
	CHECK(crgpu_image_create(device, &desc, &image) == CR_SUCCESS);
	return image;
}

// Everything test_read_only_depth and test_stencil draw with, made once.
static bool ds_setup(ds_run *r, crgpu_device device, crgpu_adapter adapter, crgpu_shader_module vertex, crgpu_shader_module clip_fragment,
                     crgpu_shader_module read_fragment, crgpu_descriptor_set_layout layout, crgpu_descriptor_pool pool) {
	if (r->depth_only) {
		r->format  = CRGPU_FORMAT_D32_FLOAT;
		r->stencil = false;
	} else {
		r->format = ds_choose_format(adapter, &r->stencil);
	}
	float quads[DS_QUADS][6][4];
	ds_quad(quads[DS_QUAD_LEFT], -1.0f, -1.0f, 0.0f, 1.0f, 0.25f, false);
	ds_quad(quads[DS_QUAD_RIGHT], 0.0f, -1.0f, 1.0f, 1.0f, 0.75f, false);
	ds_quad(quads[DS_QUAD_FULL], -1.0f, -1.0f, 1.0f, 1.0f, 0.5f, false);
	ds_quad(quads[DS_QUAD_TOP], -1.0f, 0.0f, 1.0f, 1.0f, 0.5f, false);
	ds_quad(quads[DS_QUAD_PROBE], -1.0f, -1.0f, 1.0f, 1.0f, 0.4f, false);
	ds_quad(quads[DS_QUAD_FRONT], -1.0f, -1.0f, 0.0f, 1.0f, 0.5f, false);
	ds_quad(quads[DS_QUAD_BACK], 0.0f, -1.0f, 1.0f, 1.0f, 0.5f, true);
	r->vertex_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(quads), quads);
	r->vertices      = make_binding(r->vertex_buffer, 0, sizeof(quads));
	r->target = make_image(device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM, DS_SIZE,
	                       DS_SIZE, "read-only depth target");
	r->depth  = ds_make_depth(device, r->format);
	r->target_view        = make_image_view(r->target, CRGPU_IMAGE_ASPECT_COLOR);
	r->depth_view         = make_image_view(r->depth, CRGPU_IMAGE_ASPECT_DEPTH | (r->stencil ? CRGPU_IMAGE_ASPECT_STENCIL : 0));
	r->depth_sampled_view = make_image_view(r->depth, CRGPU_IMAGE_ASPECT_DEPTH);
	uint64_t total        = 0;
	if (r->target) {
		crgpu_image_get_buffer_copy_size(r->target, 0, &r->row_pitch, &total);
		r->readback_size = total;
		r->readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);
	}
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &r->set) == CR_SUCCESS);
	}
	const crgpu_stencil_face_desc replace = ds_face(CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_REPLACE, CRGPU_STENCIL_OP_KEEP, CRGPU_COMPARE_OP_ALWAYS);
	const crgpu_stencil_face_desc equal   = ds_face(CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_COMPARE_OP_EQUAL);
	const crgpu_graphics_pipeline_stencil_desc s_replace = ds_stencil(replace, replace, 0xFF, 0xFF);
	const crgpu_graphics_pipeline_stencil_desc s_equal   = ds_stencil(equal, equal, 0xFF, 0x00);
	const crgpu_graphics_pipeline_stencil_desc *maybe_replace = r->stencil ? &s_replace : NULL;
	crgpu_graphics_pipeline_desc d;
	d        = ds_pipeline_desc(vertex, clip_fragment, NULL, r->format, true, true, CRGPU_COMPARE_OP_ALWAYS, maybe_replace, "ds write");
	r->write = ds_pipeline(device, &d);
	d        = ds_pipeline_desc(vertex, read_fragment, layout, r->format, true, false, CRGPU_COMPARE_OP_LESS, NULL, "ds read");
	r->read  = ds_pipeline(device, &d);
	d        = ds_pipeline_desc(vertex, clip_fragment, NULL, r->format, true, false, CRGPU_COMPARE_OP_GREATER, NULL, "ds probe");
	r->probe = ds_pipeline(device, &d);
	if (r->stencil) {
		d                 = ds_pipeline_desc(vertex, read_fragment, layout, r->format, true, false, CRGPU_COMPARE_OP_LESS, &s_replace, "ds read stencil");
		r->read_stencil   = ds_pipeline(device, &d);
		d                 = ds_pipeline_desc(vertex, clip_fragment, NULL, r->format, false, false, CRGPU_COMPARE_OP_ALWAYS, &s_equal, "ds stencil equal");
		r->stencil_equal  = ds_pipeline(device, &d);
		d                 = ds_pipeline_desc(vertex, clip_fragment, NULL, r->format, true, true, CRGPU_COMPARE_OP_ALWAYS, &s_equal, "ds depth write eq");
		r->depth_write_eq = ds_pipeline(device, &d);
	}
	return r->vertices.buffer && r->target_view && r->depth_view && r->depth_sampled_view && r->readback && r->write && r->read && r->probe &&
	       (!layout || r->set) && (!r->stencil || (r->read_stencil && r->stencil_equal && r->depth_write_eq));
}

static void ds_teardown(ds_run *r) {
	crgpu_graphics_pipeline_destroy(r->depth_write_eq);
	crgpu_graphics_pipeline_destroy(r->stencil_equal);
	crgpu_graphics_pipeline_destroy(r->read_stencil);
	crgpu_graphics_pipeline_destroy(r->probe);
	crgpu_graphics_pipeline_destroy(r->read);
	crgpu_graphics_pipeline_destroy(r->write);
	crgpu_buffer_destroy(r->readback);
	crgpu_image_view_destroy(r->depth_sampled_view);
	crgpu_image_view_destroy(r->depth_view);
	crgpu_image_view_destroy(r->target_view);
	crgpu_image_destroy(r->depth);
	crgpu_image_destroy(r->target);
	crgpu_buffer_destroy(r->vertex_buffer);
}

// The four quadrants' middles: top left, top right, bottom left, bottom
// right, each against its expected colour.
static bool ds_quadrants_are(ds_run *r, const int want[4][3], const char *what) {
	uint64_t total = r->readback_size;
	void *mapped   = NULL;
	CHECK(crgpu_buffer_map(r->readback, 0, total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return false;
	CHECK(crgpu_buffer_invalidate(r->readback, 0, total) == CR_SUCCESS);
	const uint32_t xs[4] = {DS_SIZE / 4, DS_SIZE * 3 / 4, DS_SIZE / 4, DS_SIZE * 3 / 4};
	const uint32_t ys[4] = {DS_SIZE / 4, DS_SIZE / 4, DS_SIZE * 3 / 4, DS_SIZE * 3 / 4};
	bool all             = true;
	for (int q = 0; q < 4; ++q)
		if (!pixel_is((const uint8_t *)mapped, (uint32_t)r->row_pitch, xs[q], ys[q], want[q][0], want[q][1], want[q][2], 255)) {
			fprintf(stderr, "  %s: quadrant %d\n", what, q);
			all = false;
		}
	crgpu_buffer_unmap(r->readback);
	return all;
}

// The depth sampled through the read-only view in the pass that tests
// against it: 0.75, as 8 bits.
#define DS_SAMPLED_75 191

static void ds_write_set(crgpu_device device, ds_run *r, CRGPU_IMAGE_LAYOUT layout) {
	crgpu_descriptor_image_info info;
	info.image_view   = r->depth_sampled_view;
	info.image_layout = layout;
	crgpu_write_descriptor_set write;
	memset(&write, 0, sizeof(write));
	write.base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
	write.dst_set          = r->set;
	write.dst_binding      = 0;
	write.descriptor_count = 1;
	write.descriptor_type  = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	write.image_info       = &info;
	crgpu_device_update_descriptor_sets(device, &write, 1);
}

static crgpu_descriptor_set_layout ds_make_layout(crgpu_device device) {
	crgpu_descriptor_set_layout_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	desc.bindings[0].binding         = 0;
	desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	desc.bindings[0].count           = 1;
	desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_FRAGMENT;
	desc.binding_count               = 1;
	crgpu_descriptor_set_layout layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &desc, &layout) == CR_SUCCESS);
	return layout;
}

static crgpu_descriptor_pool ds_make_pool(crgpu_device device) {
	crgpu_descriptor_pool_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	desc.max_sets                      = 1;
	desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	desc.pool_sizes[0].count           = 1;
	desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool         = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &desc, &pool) == CR_SUCCESS);
	return pool;
}

// ---- The begin call's refusals with the read-only chain (card A11) ---------

// Whether a pass is open on [cmd]: crgpu_command_list_dispatch_indirect()
// refuses inside one before it reads the bound pipeline or the buffer's
// usage, and [probe] has no INDIRECT usage, so no answer records anything.
static bool ds_pass_open(crgpu_command_list cmd, crgpu_buffer probe) {
	const CR_RESULT sr = crgpu_command_list_dispatch_indirect(cmd, probe, 0);
	CHECK(sr == CR_RESULT_GPU_COMMAND_INSIDE_RENDERING || sr == CR_RESULT_GPU_NO_COMPUTE_PIPELINE || sr == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
	return sr == CR_RESULT_GPU_COMMAND_INSIDE_RENDERING;
}

typedef struct ds_refusal {
	const char *what;
	bool chained;
	bool no_view;
	bool twice;
	bool foreign;
	CRGPU_IMAGE_LAYOUT layout;
	CRGPU_LOAD_OP depth_load;
	CRGPU_STORE_OP depth_store;
	CRGPU_LOAD_OP stencil_load;
	CRGPU_STORE_OP stencil_store;
	bool needs_stencil; // only on a format with stencil
	bool needs_depth_only; // only on a format without stencil
} ds_refusal;

typedef struct ds_refusal_run {
	ds_run *r;
	crgpu_buffer probe;
	const ds_refusal *cases;
	uint32_t count;
	uint32_t refused, opened;
} ds_refusal_run;

static void record_read_only_refusals(crgpu_command_list cmd, void *context) {
	ds_refusal_run *rr = (ds_refusal_run *)context;
	ds_run *r          = rr->r;
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	// crgpu_image_create()'s first-use rule: both attachments are cleared
	// whole before the accepted pass below loads them (D3D12's [1422]
	// otherwise).
	ds_begin(r, cmd, true, 0);
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY);
	for (uint32_t i = 0; i < rr->count; ++i) {
		const ds_refusal *c = &rr->cases[i];
		if ((c->needs_stencil && !r->stencil) || (c->needs_depth_only && r->stencil))
			continue;
		crgpu_rendering_depth_read_only_desc read_only[2];
		memset(read_only, 0, sizeof(read_only));
		read_only[0].base.type               = CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC;
		read_only[0].depth_attachment_layout = c->layout;
		read_only[1]                         = read_only[0];
		if (c->twice)
			read_only[0].base.next = &read_only[1].base;
		if (c->foreign)
			read_only[0].base.type = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_STENCIL_DESC;
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.base.next                         = c->chained ? &read_only[0].base : NULL;
		pass.color_attachments[0].image_view   = r->target_view;
		pass.color_attachments[0].load_op      = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
		pass.color_attachments[0].clear_color[0] = 1.0f;
		pass.color_attachments[0].clear_color[3] = 1.0f;
		pass.color_attachment_count            = 1;
		pass.depth_attachment.image_view       = c->no_view ? NULL : r->depth_view;
		pass.depth_attachment.depth_load_op    = c->depth_load;
		pass.depth_attachment.depth_store_op   = c->depth_store;
		pass.depth_attachment.stencil_load_op  = c->stencil_load;
		pass.depth_attachment.stencil_store_op = c->stencil_store;
		pass.width                             = DS_SIZE;
		pass.height                            = DS_SIZE;
		crgpu_command_list_begin_rendering(cmd, &pass);
		if (ds_pass_open(cmd, rr->probe)) {
			fprintf(stderr, "  begin with %s: a pass was begun\n", c->what);
			crgpu_command_list_end_rendering(cmd);
			++rr->opened;
		} else {
			++rr->refused;
		}
	}
	// The accepted form, so the probe is seen to tell the two apart.
	crgpu_rendering_depth_read_only_desc ok;
	memset(&ok, 0, sizeof(ok));
	ok.base.type               = CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC;
	ok.depth_attachment_layout = CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY;
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.base.next                         = &ok.base;
	pass.color_attachments[0].image_view   = r->target_view;
	pass.color_attachments[0].load_op      = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
	pass.color_attachments[0].clear_color[0] = 0.4f;
	pass.color_attachments[0].clear_color[1] = 0.4f;
	pass.color_attachments[0].clear_color[2] = 0.4f;
	pass.color_attachments[0].clear_color[3] = 1.0f;
	pass.color_attachment_count            = 1;
	pass.depth_attachment.image_view       = r->depth_view;
	pass.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_LOAD;
	pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
	pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_LOAD;
	pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_STORE;
	pass.width                             = DS_SIZE;
	pass.height                            = DS_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CHECK(ds_pass_open(cmd, rr->probe));
	crgpu_command_list_end_rendering(cmd);
	ds_copy_out(r, cmd);
}

static void test_read_only_refusals(ds_run *r, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                                    crgpu_command_list cmd) {
	const CRGPU_LOAD_OP L = CRGPU_LOAD_OP_LOAD, C = CRGPU_LOAD_OP_CLEAR, LD = CRGPU_LOAD_OP_DONT_CARE;
	const CRGPU_STORE_OP S = CRGPU_STORE_OP_STORE, SD = CRGPU_STORE_OP_DONT_CARE;
	const CRGPU_IMAGE_LAYOUT RO = CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY;
	const ds_refusal cases[] = {
	    // what                                         chained no_view twice  foreign layout                                               dl dst sl sst  stencil depth-only
	    {"another type in the chain", true, false, false, true, RO, L, S, L, S, false, false},
	    {"the read-only struct twice", true, false, true, false, RO, L, S, L, S, false, false},
	    {"no depth attachment", true, true, false, false, RO, L, S, L, S, false, false},
	    {"layout 0 (UNDEFINED)", true, false, false, false, CRGPU_IMAGE_LAYOUT_UNDEFINED, L, S, L, S, false, false},
	    {"layout DEPTH_STENCIL_ATTACHMENT_OPTIMAL", true, false, false, false, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, L, S, L, S, false, false},
	    {"layout SHADER_READ_ONLY", true, false, false, false, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, L, S, L, S, false, false},
	    {"layout 11, past the last", true, false, false, false, 11, L, S, L, S, false, false},
	    {"a mixed layout on a depth format", true, false, false, false, CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT, L, S, L, S, false, true},
	    {"the other mixed layout on a depth format", true, false, false, false, CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY, L, S, L, S, false, true},
	    {"read-only depth cleared", true, false, false, false, RO, C, S, L, S, false, false},
	    {"read-only depth loaded don't-care", true, false, false, false, RO, LD, S, L, S, false, false},
	    {"read-only depth stored don't-care", true, false, false, false, RO, L, SD, L, S, false, false},
	    {"read-only stencil cleared", true, false, false, false, RO, L, S, C, S, true, false},
	    {"read-only stencil stored don't-care", true, false, false, false, RO, L, S, L, SD, true, false},
	    {"mixed: read-only depth cleared", true, false, false, false, CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT, C, S, C, S, true, false},
	    {"mixed: read-only stencil stored don't-care", true, false, false, false, CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY, C, S, L, SD, true,
	     false},
	};
	ds_refusal_run rr;
	memset(&rr, 0, sizeof(rr));
	rr.r     = r;
	rr.cases = cases;
	rr.count = (uint32_t)(sizeof(cases) / sizeof(cases[0]));
	rr.probe = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE, 64, NULL);
	if (!rr.probe)
		return;
	run_once(queue, allocator, cmd, record_read_only_refusals, &rr);
	CHECK(rr.opened == 0);
	CHECK(rr.refused > 0);
	// The last pass cleared to the image's 0.4 grey; a refused begin cleared
	// nothing and drew nothing.
	const int grey[4][3] = {{102, 102, 102}, {102, 102, 102}, {102, 102, 102}, {102, 102, 102}};
	CHECK(ds_quadrants_are(r, grey, "after the refused begins"));
	printf("crgpu_objects_test: read-only depth: %u begins refused, nothing recorded for any (%s)\n", rr.refused,
	       r->stencil ? "depth and stencil" : "depth only");
	crgpu_buffer_destroy(rr.probe);
}

// ---- Read-only depth (card A11) ---------------------------------------------

static void test_read_only_depth(ds_run *r, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                                 crgpu_command_list cmd) {
	uint32_t run = 0, wrong = 0;
	for (uint32_t c = 0; c < DS_CASES; ++c) {
		if ((c == DS_MIXED_DEPTH_RO || c == DS_MIXED_STENCIL_RO) && !r->stencil)
			continue;
		r->which = c;
		if (c != DS_MIXED_STENCIL_RO)
			ds_write_set(device, r, ds_case_layouts[c]);
		run_once(queue, allocator, cmd, record_read_only_depth, r);
		++run;
		const int black[3]   = {0, 0, 0};
		const int sampled[3] = {DS_SAMPLED_75, 51, 204};
		int want[4][3];
		switch (c) {
		case DS_MIXED_DEPTH_RO: {
			// The right's stencil written 3 in the read-only-depth pass: its
			// top drawn blue by pass 3, its bottom still the sampled depth.
			const int w[4][3] = {{0, 0, 0}, {0, 0, 255}, {0, 0, 0}, {DS_SAMPLED_75, 51, 204}};
			memcpy(want, w, sizeof(want));
			break;
		}
		case DS_MIXED_STENCIL_RO: {
			// Green where the stencil (7, left) passed EQUAL; the depth it
			// wrote there (0.5) keeps pass 3's z 0.4 out.
			const int w[4][3] = {{0, 255, 0}, {0, 0, 0}, {0, 255, 0}, {0, 0, 0}};
			memcpy(want, w, sizeof(want));
			break;
		}
		default:
			memcpy(want[0], black, sizeof(black));
			memcpy(want[1], sampled, sizeof(sampled));
			memcpy(want[2], black, sizeof(black));
			memcpy(want[3], sampled, sizeof(sampled));
			break;
		}
		if (!ds_quadrants_are(r, (const int(*)[3])want, ds_case_names[c]))
			++wrong;
	}
	CHECK(wrong == 0);
	printf("crgpu_objects_test: read-only depth (%s): %u cases tested against and sampled in one pass, %u wrong\n",
	       r->stencil ? "depth and stencil" : "depth only", run, wrong);
}

// ---- The stencil test (card A5) ---------------------------------------------

typedef struct stencil_run {
	ds_run *r;
	crgpu_graphics_pipeline writer;   // ALWAYS; front REPLACE, back INVERT
	crgpu_graphics_pipeline tester;   // EQUAL, nothing written
	crgpu_graphics_pipeline masked_writer; // ALWAYS REPLACE, write mask 0x0F
	crgpu_graphics_pipeline low_tester;    // EQUAL, read mask 0x03
	uint32_t which;
} stencil_run;

static void record_stencil(crgpu_command_list cmd, void *context) {
	stencil_run *s = (stencil_run *)context;
	ds_run *r      = s->r;
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	ds_begin(r, cmd, true, 0);
	if (s->which == 0) {
		// Faces: the front (left) REPLACEs with 5, the back (right) INVERTs
		// 0 to 255. Then, in the same pass, the reference changed between
		// two draws: red where the stencil is 5, green where it is 255.
		crgpu_command_list_bind_graphics_pipeline(cmd, s->writer);
		crgpu_command_list_set_stencil_reference(cmd, 5);
		ds_color(cmd, s->writer, 0.0f, 0.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_FRONT);
		ds_draw(cmd, DS_QUAD_BACK);
		crgpu_command_list_bind_graphics_pipeline(cmd, s->tester);
		crgpu_command_list_set_stencil_reference(cmd, 5);
		ds_color(cmd, s->tester, 1.0f, 0.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_FULL);
		crgpu_command_list_set_stencil_reference(cmd, 255);
		ds_color(cmd, s->tester, 0.0f, 1.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_FULL);
	} else {
		// The masks: 0xFF REPLACEd through a write mask of 0x0F leaves 0x0F
		// (left only; the right stays 0). Red where the full read finds
		// 0x0F (the left: 0xFF there would be black); then over the top
		// half, green where 0x0F read through a mask of 0x03 equals 0x03
		// (the left's top; read whole, 0x0F would not).
		crgpu_command_list_bind_graphics_pipeline(cmd, s->masked_writer);
		crgpu_command_list_set_stencil_reference(cmd, 0xFF);
		ds_color(cmd, s->masked_writer, 0.0f, 0.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_LEFT);
		crgpu_command_list_bind_graphics_pipeline(cmd, s->tester);
		crgpu_command_list_set_stencil_reference(cmd, 0x0F);
		ds_color(cmd, s->tester, 1.0f, 0.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_FULL);
		crgpu_command_list_bind_graphics_pipeline(cmd, s->low_tester);
		crgpu_command_list_set_stencil_reference(cmd, 0x03);
		ds_color(cmd, s->low_tester, 0.0f, 1.0f, 0.0f);
		ds_draw(cmd, DS_QUAD_TOP);
	}
	crgpu_command_list_end_rendering(cmd);
	ds_copy_out(r, cmd);
}

static void test_stencil(ds_run *r, crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment, crgpu_command_queue queue,
                         crgpu_command_allocator allocator, crgpu_command_list cmd) {
	if (!r->stencil) {
		printf("crgpu_objects_test: stencil: no depth and stencil format sampled and rendered to, skipped\n");
		return;
	}
	stencil_run s;
	memset(&s, 0, sizeof(s));
	s.r = r;
	const crgpu_graphics_pipeline_stencil_desc faces = ds_stencil(
	    ds_face(CRGPU_STENCIL_OP_ZERO, CRGPU_STENCIL_OP_REPLACE, CRGPU_STENCIL_OP_ZERO, CRGPU_COMPARE_OP_ALWAYS),
	    ds_face(CRGPU_STENCIL_OP_ZERO, CRGPU_STENCIL_OP_INVERT, CRGPU_STENCIL_OP_ZERO, CRGPU_COMPARE_OP_ALWAYS), 0xFF, 0xFF);
	const crgpu_stencil_face_desc equal = ds_face(CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_COMPARE_OP_EQUAL);
	const crgpu_stencil_face_desc replace = ds_face(CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_REPLACE, CRGPU_STENCIL_OP_KEEP, CRGPU_COMPARE_OP_ALWAYS);
	const crgpu_graphics_pipeline_stencil_desc tested = ds_stencil(equal, equal, 0xFF, 0x00);
	const crgpu_graphics_pipeline_stencil_desc masked = ds_stencil(replace, replace, 0xFF, 0x0F);
	const crgpu_graphics_pipeline_stencil_desc low    = ds_stencil(equal, equal, 0x03, 0x00);
	crgpu_graphics_pipeline_desc d;
	d = ds_pipeline_desc(vertex, fragment, NULL, r->format, false, false, CRGPU_COMPARE_OP_ALWAYS, &faces, "stencil faces");
	s.writer = ds_pipeline(device, &d);
	d = ds_pipeline_desc(vertex, fragment, NULL, r->format, false, false, CRGPU_COMPARE_OP_ALWAYS, &tested, "stencil tested");
	s.tester = ds_pipeline(device, &d);
	d = ds_pipeline_desc(vertex, fragment, NULL, r->format, false, false, CRGPU_COMPARE_OP_ALWAYS, &masked, "stencil write mask");
	s.masked_writer = ds_pipeline(device, &d);
	d = ds_pipeline_desc(vertex, fragment, NULL, r->format, false, false, CRGPU_COMPARE_OP_ALWAYS, &low, "stencil read mask");
	s.low_tester = ds_pipeline(device, &d);
	uint32_t wrong = 0;
	if (s.writer && s.tester && s.masked_writer && s.low_tester) {
		s.which = 0;
		run_once(queue, allocator, cmd, record_stencil, &s);
		// Front (left) 5: red; back (right) 255: green.
		const int faces_want[4][3] = {{255, 0, 0}, {0, 255, 0}, {255, 0, 0}, {0, 255, 0}};
		if (!ds_quadrants_are(r, faces_want, "front REPLACE, back INVERT, two references in one pass"))
			++wrong;
		s.which = 1;
		run_once(queue, allocator, cmd, record_stencil, &s);
		// Left: 0x0F (red, then green on top through the 0x03 read mask);
		// right: 0x00, never written or matched (the clear's grey).
		const int masks_want[4][3] = {{0, 255, 0}, {102, 102, 102}, {255, 0, 0}, {102, 102, 102}};
		if (!ds_quadrants_are(r, masks_want, "write mask 0x0F, read mask 0x03"))
			++wrong;
	}
	CHECK(wrong == 0);
	printf("crgpu_objects_test: stencil (%s): faces, references and both masks read back, %u wrong\n",
	       r->format == CRGPU_FORMAT_D24_UNORM_S8_UINT ? "D24_UNORM_S8_UINT" : "D32_FLOAT_S8X24_UINT", wrong);
	crgpu_graphics_pipeline_destroy(s.low_tester);
	crgpu_graphics_pipeline_destroy(s.masked_writer);
	crgpu_graphics_pipeline_destroy(s.tester);
	crgpu_graphics_pipeline_destroy(s.writer);
}

// Every refusal of a stencil state, in the contract's order.
static void expect_pipeline(crgpu_device device, const crgpu_graphics_pipeline_desc *desc, CR_RESULT want, const char *what) {
	crgpu_graphics_pipeline pipeline = NULL;
	const CR_RESULT sr               = crgpu_graphics_pipeline_create(device, desc, &pipeline);
	if (sr != want)
		fprintf(stderr, "  %s: %s, expected %s\n", what, cr_result_str(sr), cr_result_str(want));
	CHECK(sr == want);
	CHECK((sr == CR_SUCCESS) == (pipeline != NULL));
	crgpu_graphics_pipeline_destroy(pipeline);
}

static void test_stencil_refusals(ds_run *r, crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment) {
	const crgpu_stencil_face_desc keep = ds_face(CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_COMPARE_OP_ALWAYS);
	crgpu_graphics_pipeline_stencil_desc s = ds_stencil(keep, keep, 0xFF, 0xFF);
	const CRGPU_FORMAT ds = r->stencil ? r->format : CRGPU_FORMAT_D32_FLOAT_S8X24_UINT;
	crgpu_graphics_pipeline_desc d;
	uint32_t n = 0;

	// The chain: another type, the stencil struct twice; and a chain read
	// before out_pipeline's null check.
	crgpu_graphics_pipeline_stencil_desc second = s;
	d = ds_pipeline_desc(vertex, fragment, NULL, ds, false, false, CRGPU_COMPARE_OP_ALWAYS, &s, "refused");
	s.base.type = CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC;
	expect_pipeline(device, &d, CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, "another type chained");
	++n;
	CHECK(crgpu_graphics_pipeline_create(device, &d, NULL) == CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN);
	++n;
	s.base.type = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_STENCIL_DESC;
	s.base.next = &second.base;
	expect_pipeline(device, &d, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "the stencil struct twice");
	++n;
	s.base.next = NULL;

	// The format: no stencil aspect, then UNKNOWN; after the earlier checks
	// (no fragment module wins).
	d = ds_pipeline_desc(vertex, fragment, NULL, CRGPU_FORMAT_D32_FLOAT, false, false, CRGPU_COMPARE_OP_ALWAYS, &s, "refused");
	expect_pipeline(device, &d, CR_RESULT_GPU_INVALID_FORMAT, "stencil on D32_FLOAT");
	++n;
	d.depth_format = CRGPU_FORMAT_D16_UNORM;
	expect_pipeline(device, &d, CR_RESULT_GPU_INVALID_FORMAT, "stencil on D16_UNORM");
	++n;
	d.depth_format = CRGPU_FORMAT_UNKNOWN;
	expect_pipeline(device, &d, CR_RESULT_GPU_INVALID_FORMAT, "stencil with no depth attachment");
	++n;
	d.fragment_module = NULL;
	expect_pipeline(device, &d, CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED, "no fragment module before the stencil checks");
	++n;

	// Each operation and comparison, front then back, in field order: each
	// case breaks one field and every later one, so the first is reported.
	d = ds_pipeline_desc(vertex, fragment, NULL, ds, false, false, CRGPU_COMPARE_OP_ALWAYS, &s, "refused");
	crgpu_stencil_face_desc *faces[2] = {&s.front, &s.back};
	for (int f = 0; f < 2; ++f) {
		for (int field = 0; field < 4; ++field) {
			s.front = keep;
			s.back  = keep;
			// Every field from this one on, in this face and the back's.
			for (int g = f; g < 2; ++g) {
				for (int k = (g == f ? field : 0); k < 4; ++k) {
					if (k == 0)
						faces[g]->fail_op = 0;
					if (k == 1)
						faces[g]->pass_op = 9;
					if (k == 2)
						faces[g]->depth_fail_op = 0;
					if (k == 3)
						faces[g]->compare_op = 8;
				}
			}
			const CR_RESULT want = field == 3 ? CR_RESULT_GPU_INVALID_COMPARE_OP : CR_RESULT_GPU_INVALID_STENCIL_OP;
			expect_pipeline(device, &d, want, f == 0 ? "a front field" : "a back field");
	++n;
		}
	}
	// With every field valid it is made, where the adapter renders to a
	// depth and stencil format.
	s.front = keep;
	s.back  = keep;
	if (r->stencil) {
		expect_pipeline(device, &d, CR_SUCCESS, "a valid stencil state");
		++n;
	}
	printf("crgpu_objects_test: stencil: %u pipeline refusals in the contract's order\n", n);
}

// The read-only depth and stencil tests on the drawing device.
static void test_depth_stencil(crgpu_adapter adapter, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                               crgpu_command_list cmd) {
	crgpu_shader_module vertex    = make_module(device, &crgpu_test_objects_clip_vert, "ds vertex");
	crgpu_shader_module fragment  = make_module(device, &crgpu_test_objects_clip_frag, "ds fragment");
	crgpu_shader_module read      = make_module(device, &crgpu_test_objects_depth_read_frag, "ds depth read fragment");
	crgpu_descriptor_set_layout layout = ds_make_layout(device);
	crgpu_descriptor_pool pool    = ds_make_pool(device);
	ds_run r;
	memset(&r, 0, sizeof(r));
	if (vertex && fragment && read && layout && pool && ds_setup(&r, device, adapter, vertex, fragment, read, layout, pool)) {
		test_stencil_refusals(&r, device, vertex, fragment);
		test_read_only_refusals(&r, device, queue, allocator, cmd);
		test_read_only_depth(&r, device, queue, allocator, cmd);
		test_stencil(&r, device, vertex, fragment, queue, allocator, cmd);
	} else {
		CHECK(!"the depth and stencil tests' objects were made");
	}
	ds_teardown(&r);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(read);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
}

// ---- Multisampling and resolve (card A4) ------------------------------------

#define MS_SIZE 16

typedef struct ms_run {
	crgpu_device device;
	crgpu_adapter adapter;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	crgpu_shader_module vertex, fragment;
	crgpu_buffer vertex_buffer;
	crgpu_vertex_buffer_binding vertices;
	crgpu_buffer probe; // ds_pass_open()'s
	CRGPU_RESOLVE_MODES depth_modes;
	CRGPU_FORMAT_CAPABILITIES color_caps, depth_caps;
} ms_run;

static uint32_t ms_sample_bit(uint32_t samples) {
	return samples == 2 ? CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2 : samples == 4 ? CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4
	                                                          : samples == 8   ? CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8
	                                                                           : 0;
}

// The triangle every draw here is: a shallow edge from the bottom right to
// the left side, across pixels at no sample pattern's angle, so edge pixels
// are partly covered at any count. z 0.25. Then a quad over the whole target.
static const float ms_vertices[9][4] = {
    {-1.0f, -1.0f, 0.25f, 1.0f}, {0.9f, -1.0f, 0.25f, 1.0f}, {-1.0f, 0.37f, 0.25f, 1.0f},
    {-1.0f, -1.0f, 0.5f, 1.0f},  {1.0f, -1.0f, 0.5f, 1.0f},  {1.0f, 1.0f, 0.5f, 1.0f},
    {-1.0f, -1.0f, 0.5f, 1.0f},  {1.0f, 1.0f, 0.5f, 1.0f},   {-1.0f, 1.0f, 0.5f, 1.0f},
};

static crgpu_image ms_image(ms_run *m, CRGPU_IMAGE_USAGE usage, CRGPU_FORMAT format, uint32_t samples, uint32_t size, const char *name) {
	crgpu_image_multisample_desc ms;
	memset(&ms, 0, sizeof(ms));
	ms.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_MULTISAMPLE_DESC;
	ms.sample_count = samples;
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.base.next          = &ms.base;
	desc.usage              = usage;
	desc.type               = CRGPU_IMAGE_TYPE_2D;
	desc.format             = format;
	desc.clear_value.format = format;
	// The draws clear colour to opaque black: the same value, so D3D12's
	// bundle pass (ClearRenderTargetView) doesn't warn [820].
	if (usage & CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT)
		desc.clear_value.color[3] = 1.0f;
	desc.width              = size;
	desc.height             = size;
	desc.depth              = 1;
	desc.array_layers       = 1;
	desc.mip_levels         = 1;
	desc.debug_name         = name;
	crgpu_image image       = NULL;
	const CR_RESULT sr      = crgpu_image_create(m->device, &desc, &image);
	if (sr != CR_SUCCESS)
		fprintf(stderr, "  image %s: %s\n", name, cr_result_str(sr));
	CHECK(sr == CR_SUCCESS);
	return image;
}

static crgpu_graphics_pipeline_desc ms_pipeline_desc(ms_run *m, CRGPU_FORMAT depth_format, crgpu_graphics_pipeline_multisample_desc *ms,
                                                     const char *name) {
	crgpu_graphics_pipeline_desc d =
	    ds_pipeline_desc(m->vertex, m->fragment, NULL, depth_format, depth_format != CRGPU_FORMAT_UNKNOWN, depth_format != CRGPU_FORMAT_UNKNOWN,
	                     CRGPU_COMPARE_OP_ALWAYS, NULL, name);
	d.base.next = ms ? &ms->base : NULL;
	return d;
}

static crgpu_graphics_pipeline_multisample_desc ms_state(uint32_t samples, bool alpha_to_coverage) {
	crgpu_graphics_pipeline_multisample_desc ms;
	memset(&ms, 0, sizeof(ms));
	ms.base.type         = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_MULTISAMPLE_DESC;
	ms.sample_count      = samples;
	ms.alpha_to_coverage = alpha_to_coverage;
	return ms;
}

static void ms_expect_image(ms_run *m, const crgpu_image_desc *desc, CR_RESULT want, const char *what) {
	crgpu_image image  = NULL;
	const CR_RESULT sr = crgpu_image_create(m->device, desc, &image);
	if (sr != want)
		fprintf(stderr, "  image %s: %s, expected %s\n", what, cr_result_str(sr), cr_result_str(want));
	CHECK(sr == want);
	CHECK((sr == CR_SUCCESS) == (image != NULL));
	crgpu_image_destroy(image);
}

// The first sample count of 2, 4, 8 a format with [caps] lacks, or 0.
static uint32_t ms_missing_count(CRGPU_FORMAT_CAPABILITIES caps) {
	const uint32_t counts[3] = {2, 4, 8};
	const CRGPU_FORMAT_CAPABILITIES bits[3] = {CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2, CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4,
	                                           CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8};
	for (int i = 0; i < 3; ++i)
		if (!(caps & bits[i]))
			return counts[i];
	return 0;
}

// A colour attachment format the adapter takes with fewer than all three
// counts, and the count it lacks; UNKNOWN when every one has all three.
static CRGPU_FORMAT ms_format_missing_a_count(crgpu_adapter adapter, uint32_t *out_count) {
	const CRGPU_FORMAT candidates[] = {CRGPU_FORMAT_R32G32B32A32_FLOAT, CRGPU_FORMAT_R32G32B32A32_UINT, CRGPU_FORMAT_R16G16B16A16_FLOAT,
	                                   CRGPU_FORMAT_R32G32_FLOAT,       CRGPU_FORMAT_R8G8B8A8_UNORM,    CRGPU_FORMAT_R32_FLOAT};
	for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
		CRGPU_FORMAT_CAPABILITIES caps = 0;
		if (crgpu_adapter_get_format_capabilities(adapter, candidates[i], &caps) != CR_SUCCESS)
			continue;
		if (!(caps & CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT))
			continue;
		const uint32_t missing = ms_missing_count(caps);
		if (missing) {
			*out_count = missing;
			return candidates[i];
		}
	}
	return CRGPU_FORMAT_UNKNOWN;
}

static void test_multisample_image_refusals(ms_run *m) {
	uint32_t n = 0;
	crgpu_image_multisample_desc ms, ms2;
	memset(&ms, 0, sizeof(ms));
	ms.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_MULTISAMPLE_DESC;
	ms.sample_count = 4;
	ms2             = ms;
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.base.next    = &ms.base;
	desc.usage        = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT;
	desc.type         = CRGPU_IMAGE_TYPE_2D;
	desc.format       = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.width        = MS_SIZE;
	desc.height       = MS_SIZE;
	desc.depth        = 1;
	desc.array_layers = 1;
	desc.mip_levels   = 1;
	const crgpu_image_desc good = desc;

	// The chain.
	ms.base.next = &ms2.base;
	ms_expect_image(m, &desc, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "the multisample struct twice");
	++n;
	ms.base.next = NULL;
	ms.base.type = CR_STRUCT_TYPE_GPU_RENDERING_RESOLVE_DESC;
	ms_expect_image(m, &desc, CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, "another type in the chain");
	++n;
	ms.base.type = CR_STRUCT_TYPE_GPU_IMAGE_MULTISAMPLE_DESC;
	// The count, before everything else it decides.
	const uint32_t bad_counts[5] = {0, 3, 5, 16, 32};
	for (int i = 0; i < 5; ++i) {
		ms.sample_count = bad_counts[i];
		desc.type       = CRGPU_IMAGE_TYPE_3D; // also wrong: the count comes first
		ms_expect_image(m, &desc, CR_RESULT_GPU_INVALID_SAMPLE_COUNT, "a sample count not 1, 2, 4 or 8");
		++n;
		desc.type = CRGPU_IMAGE_TYPE_2D;
	}
	ms.sample_count = 4;
	// The type, then the usage, then levels, layers and cubes.
	desc.type  = CRGPU_IMAGE_TYPE_3D;
	desc.usage = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_SAMPLED;
	ms_expect_image(m, &desc, CR_RESULT_GPU_INVALID_IMAGE_TYPE, "a 3D multisampled image (usage wrong too)");
	++n;
	desc.type = CRGPU_IMAGE_TYPE_1D;
	desc.height = 1;
	ms_expect_image(m, &desc, CR_RESULT_GPU_INVALID_IMAGE_TYPE, "a 1D multisampled image");
	++n;
	desc        = good;
	const CRGPU_IMAGE_USAGE bad_usages[4] = {CRGPU_IMAGE_USAGE_SAMPLED, CRGPU_IMAGE_USAGE_STORAGE, CRGPU_IMAGE_USAGE_TRANSFER_SRC,
	                                         CRGPU_IMAGE_USAGE_TRANSFER_DST};
	for (int i = 0; i < 4; ++i) {
		desc.usage      = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | bad_usages[i];
		desc.mip_levels = 2; // also wrong: the usage comes first
		ms_expect_image(m, &desc, CR_RESULT_GPU_INVALID_IMAGE_USAGE, "a multisampled image with a usage but the attachments'");
		++n;
	}
	desc            = good;
	desc.mip_levels = 2;
	ms_expect_image(m, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, "a multisampled image of two levels");
	++n;
	desc              = good;
	desc.array_layers = 2;
	ms_expect_image(m, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, "a multisampled image of two layers");
	++n;
	desc              = good;
	desc.array_layers = 6;
	desc.cube_capable = true;
	ms_expect_image(m, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, "a cube-capable multisampled image");
	++n;
	// A count the format lacks, where some format lacks one.
	uint32_t missing           = 0;
	const CRGPU_FORMAT lacking = ms_format_missing_a_count(m->adapter, &missing);
	if (lacking != CRGPU_FORMAT_UNKNOWN) {
		desc            = good;
		desc.format     = lacking;
		ms.sample_count = missing;
		ms_expect_image(m, &desc, CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED, "a count the format lacks");
		++n;
		ms.sample_count = 4;
	} else {
		printf("crgpu_objects_test: multisample: every colour format tried takes 2, 4 and 8 (SAMPLE_COUNT_NOT_SUPPORTED not reached)\n");
	}
	// A format that is no attachment: the usage is checked first, so a
	// sampled-only format refuses on its count's bit.
	desc        = good;
	desc.format = CRGPU_FORMAT_R9G9B9E5_SHAREDEXP;
	CRGPU_FORMAT_CAPABILITIES e5 = 0;
	CHECK(crgpu_adapter_get_format_capabilities(m->adapter, desc.format, &e5) == CR_SUCCESS);
	CHECK(!(e5 & (CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2 | CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4 | CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8)) ||
	      (e5 & (CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT | CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT)));
	// Only where the adapter has the format at all (Metal's table makes no
	// image of it, so any image of it is CR_RESULT_GPU_INVALID_FORMAT there).
	if ((e5 & CRGPU_FORMAT_CAPABILITY_SAMPLED) && !(e5 & CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT)) {
		ms_expect_image(m, &desc, CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED, "a multisampled image of a format no attachment takes");
		++n;
	} else if (!e5) {
		ms_expect_image(m, &desc, CR_RESULT_GPU_INVALID_FORMAT, "a multisampled image of a format the adapter lacks");
		++n;
	}
	// One sample is an ordinary image, any usage.
	desc            = good;
	desc.usage      = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST;
	desc.mip_levels = 2;
	ms.sample_count = 1;
	ms_expect_image(m, &desc, CR_SUCCESS, "a sample count of 1");
	++n;
	ms.sample_count = 4;
	if (m->color_caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4) {
		desc       = good;
		desc.usage = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT;
		ms_expect_image(m, &desc, CR_SUCCESS, "a transient 4x attachment");
		++n;
		// A view of it: 2D only.
		crgpu_image image = ms_image(m, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, CRGPU_FORMAT_R8G8B8A8_UNORM, 4, MS_SIZE, "4x for its views");
		if (image) {
			crgpu_image_view_desc vd;
			memset(&vd, 0, sizeof(vd));
			vd.base.type                           = CR_STRUCT_TYPE_GPU_IMAGE_VIEW_DESC;
			vd.parent_image                        = image;
			vd.type                                = CRGPU_IMAGE_VIEW_TYPE_2D_ARRAY;
			vd.subresource_range.aspect_mask       = CRGPU_IMAGE_ASPECT_COLOR;
			vd.subresource_range.mip_level_count   = 1;
			vd.subresource_range.array_layer_count = 1;
			crgpu_image_view view                  = NULL;
			CHECK(crgpu_image_view_create(image, &vd, &view) == CR_RESULT_GPU_INVALID_IMAGE_VIEW_TYPE);
			CHECK(view == NULL);
			++n;
			vd.type = CRGPU_IMAGE_VIEW_TYPE_2D;
			CHECK(crgpu_image_view_create(image, &vd, &view) == CR_SUCCESS);
			crgpu_image_view_destroy(view);
			crgpu_image_destroy(image);
		}
	}
	printf("crgpu_objects_test: multisample: %u image and view checks in the contract's order\n", n);
}

static void test_multisample_pipeline_refusals(ms_run *m) {
	uint32_t n                                     = 0;
	crgpu_graphics_pipeline_multisample_desc ms    = ms_state(4, false);
	crgpu_graphics_pipeline_multisample_desc twice = ms_state(4, false);
	crgpu_graphics_pipeline_desc d                 = ms_pipeline_desc(m, CRGPU_FORMAT_D32_FLOAT, &ms, "ms refused");
	ms.base.next                                   = &twice.base;
	expect_pipeline(m->device, &d, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "the multisample struct twice");
	++n;
	ms.base.next = NULL;
	ms.base.type = CR_STRUCT_TYPE_GPU_IMAGE_MULTISAMPLE_DESC;
	expect_pipeline(m->device, &d, CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, "the image's multisample struct on a pipeline");
	++n;
	ms.base.type = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_MULTISAMPLE_DESC;
	// With a stencil state beside it, both in one chain.
	const crgpu_stencil_face_desc keep = ds_face(CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_STENCIL_OP_KEEP, CRGPU_COMPARE_OP_ALWAYS);
	crgpu_graphics_pipeline_stencil_desc s = ds_stencil(keep, keep, 0xFF, 0xFF);
	s.base.next                            = &ms.base;
	d.base.next                            = &s.base;
	ms.sample_count                        = 3;
	// D32_FLOAT has no stencil: the stencil state's refusal comes first.
	expect_pipeline(m->device, &d, CR_RESULT_GPU_INVALID_FORMAT, "a stencil state on D32_FLOAT before the count");
	++n;
	d.base.next = &ms.base;
	const uint32_t bad_counts[4] = {0, 3, 6, 16};
	for (int i = 0; i < 4; ++i) {
		ms.sample_count = bad_counts[i];
		expect_pipeline(m->device, &d, CR_RESULT_GPU_INVALID_SAMPLE_COUNT, "a pipeline's count not 1, 2, 4 or 8");
		++n;
	}
	uint32_t missing           = 0;
	const CRGPU_FORMAT lacking = ms_format_missing_a_count(m->adapter, &missing);
	if (lacking != CRGPU_FORMAT_UNKNOWN) {
		d.color_attachment_formats[0] = lacking;
		ms.sample_count               = missing;
		expect_pipeline(m->device, &d, CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED, "a colour format lacking the count");
		++n;
		d.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
	}
	const uint32_t depth_missing = ms_missing_count(m->depth_caps);
	if (depth_missing) {
		ms.sample_count = depth_missing;
		expect_pipeline(m->device, &d, CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED, "D32_FLOAT (or the colour format) lacking the count");
		++n;
	}
	ms.sample_count = 1;
	ms.alpha_to_coverage = true;
	expect_pipeline(m->device, &d, CR_SUCCESS, "one sample with alpha to coverage");
	++n;
	printf("crgpu_objects_test: multisample: %u pipeline checks in the contract's order\n", n);
}

// ---- The begin call's refusals with multisampled attachments and resolves ---

typedef struct ms_begin_case {
	const char *what;
	crgpu_image_view color, depth;
	crgpu_image_view color_resolve, depth_resolve;
	CRGPU_RESOLVE_MODES mode;
	bool resolve_chained, read_only, layered, open;
} ms_begin_case;

typedef struct ms_begin_run {
	ms_run *m;
	const ms_begin_case *cases;
	uint32_t count;
	uint32_t wrong;
	crgpu_image_view barrier_views[16];
	uint32_t barrier_count;
	crgpu_image depth_images[4];
	uint32_t depth_count;
	// The single-sampled colour and depth the accepted resolves write,
	// cleared whole first (crgpu_image_create()'s first-use rule).
	crgpu_image_view first_color, first_depth;
} ms_begin_run;

static void record_multisample_begins(crgpu_command_list cmd, void *context) {
	ms_begin_run *br = (ms_begin_run *)context;
	for (uint32_t i = 0; i < br->barrier_count; ++i)
		crgpu_command_list_image_barrier_view(cmd, br->barrier_views[i], CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	for (uint32_t i = 0; i < br->depth_count; ++i)
		crgpu_command_list_image_barrier(cmd, br->depth_images[i], CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc first;
	memset(&first, 0, sizeof(first));
	first.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	first.color_attachments[0].image_view   = br->first_color;
	first.color_attachments[0].load_op      = CRGPU_LOAD_OP_CLEAR;
	first.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
	first.color_attachment_count            = 1;
	first.depth_attachment.image_view       = br->first_depth;
	first.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_CLEAR;
	first.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
	first.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_DONT_CARE;
	first.depth_attachment.stencil_store_op = CRGPU_STORE_OP_DONT_CARE;
	first.depth_attachment.clear_depth      = 1.0f;
	first.width                             = MS_SIZE;
	first.height                            = MS_SIZE;
	crgpu_command_list_begin_rendering(cmd, &first);
	crgpu_command_list_end_rendering(cmd);
	for (uint32_t i = 0; i < br->count; ++i) {
		const ms_begin_case *c = &br->cases[i];
		crgpu_rendering_resolve_desc resolve;
		memset(&resolve, 0, sizeof(resolve));
		resolve.base.type              = CR_STRUCT_TYPE_GPU_RENDERING_RESOLVE_DESC;
		resolve.color_resolve_views[0] = c->color_resolve;
		resolve.depth_resolve_view     = c->depth_resolve;
		resolve.depth_resolve_mode     = c->mode;
		crgpu_rendering_depth_read_only_desc read_only;
		memset(&read_only, 0, sizeof(read_only));
		read_only.base.type               = CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC;
		read_only.depth_attachment_layout = CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY;
		read_only.base.next               = c->resolve_chained ? &resolve.base : NULL;
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.base.next = c->read_only ? &read_only.base : c->resolve_chained ? &resolve.base : NULL;
		if (c->color) {
			pass.color_attachments[0].image_view = c->color;
			pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
			pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
			pass.color_attachment_count          = 1;
		}
		pass.depth_attachment.image_view       = c->depth;
		pass.depth_attachment.depth_load_op    = c->read_only ? CRGPU_LOAD_OP_LOAD : CRGPU_LOAD_OP_CLEAR;
		pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_LOAD;
		pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.clear_depth      = 1.0f;
		pass.width                             = MS_SIZE;
		pass.height                            = MS_SIZE;
		pass.layer_count                       = c->layered ? 1 : 0;
		crgpu_command_list_begin_rendering(cmd, &pass);
		const bool open = ds_pass_open(cmd, br->m->probe);
		if (open)
			crgpu_command_list_end_rendering(cmd);
		if (open != c->open) {
			fprintf(stderr, "  begin with %s: %s\n", c->what, open ? "a pass was begun" : "refused");
			++br->wrong;
		}
	}
}

static crgpu_image ms_plain_image(ms_run *m, CRGPU_IMAGE_USAGE usage, CRGPU_FORMAT format, uint32_t size, const char *name) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = usage;
	desc.type               = CRGPU_IMAGE_TYPE_2D;
	desc.format             = format;
	desc.clear_value.format = format;
	desc.width              = size;
	desc.height             = size;
	desc.depth              = 1;
	desc.array_layers       = 1;
	desc.mip_levels         = 1;
	desc.debug_name         = name;
	crgpu_image image       = NULL;
	CHECK(crgpu_image_create(m->device, &desc, &image) == CR_SUCCESS);
	return image;
}

static void test_multisample_begin_refusals(ms_run *m, uint32_t samples) {
	const CRGPU_FORMAT C = CRGPU_FORMAT_R8G8B8A8_UNORM, D = CRGPU_FORMAT_D32_FLOAT;
	const CRGPU_IMAGE_USAGE CA = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, DA = CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT;
	enum { MS_C, MS_D, ONE_C, ONE_D, ONE_C_SMALL, ONE_BGRA, ONE_C_NO_ATTACH, ONE_D_SMALL, MS_UINT, ONE_UINT, MS_DS, ONE_DS, MS_C_OTHER, IMAGES };
	crgpu_image images[IMAGES] = {0};
	crgpu_image_view views[IMAGES] = {0};
	images[MS_C]            = ms_image(m, CA, C, samples, MS_SIZE, "begin: ms colour");
	images[MS_D]            = ms_image(m, DA, D, samples, MS_SIZE, "begin: ms depth");
	images[ONE_C]           = ms_plain_image(m, CA, C, MS_SIZE, "begin: colour");
	images[ONE_D]           = ms_plain_image(m, DA, D, MS_SIZE, "begin: depth");
	images[ONE_C_SMALL]     = ms_plain_image(m, CA, C, MS_SIZE / 2, "begin: small colour");
	images[ONE_BGRA]        = ms_plain_image(m, CA, CRGPU_FORMAT_B8G8R8A8_UNORM, MS_SIZE, "begin: bgra");
	images[ONE_C_NO_ATTACH] = ms_plain_image(m, CRGPU_IMAGE_USAGE_SAMPLED, C, MS_SIZE, "begin: sampled colour");
	images[ONE_D_SMALL]     = ms_plain_image(m, DA, D, MS_SIZE / 2, "begin: small depth");
	CRGPU_FORMAT_CAPABILITIES uint_caps = 0, ds_caps = 0;
	CHECK(crgpu_adapter_get_format_capabilities(m->adapter, CRGPU_FORMAT_R8G8B8A8_UINT, &uint_caps) == CR_SUCCESS);
	CHECK(!(uint_caps & CRGPU_FORMAT_CAPABILITY_RESOLVE));
	if (uint_caps & ms_sample_bit(samples)) {
		images[MS_UINT]  = ms_image(m, CA, CRGPU_FORMAT_R8G8B8A8_UINT, samples, MS_SIZE, "begin: ms uint");
		images[ONE_UINT] = ms_plain_image(m, CA, CRGPU_FORMAT_R8G8B8A8_UINT, MS_SIZE, "begin: uint");
	}
	CHECK(crgpu_adapter_get_format_capabilities(m->adapter, CRGPU_FORMAT_D32_FLOAT_S8X24_UINT, &ds_caps) == CR_SUCCESS);
	if (ds_caps & ms_sample_bit(samples)) {
		images[MS_DS] = ms_image(m, DA, CRGPU_FORMAT_D32_FLOAT_S8X24_UINT, samples, MS_SIZE, "begin: ms depth-stencil");
		images[ONE_DS] = ms_plain_image(m, DA, CRGPU_FORMAT_D32_FLOAT_S8X24_UINT, MS_SIZE, "begin: depth-stencil");
	}
	const uint32_t other = samples == 2 ? 4 : 2;
	if (m->color_caps & ms_sample_bit(other))
		images[MS_C_OTHER] = ms_image(m, CA, C, other, MS_SIZE, "begin: ms colour, another count");
	for (int i = 0; i < IMAGES; ++i) {
		if (!images[i])
			continue;
		const bool depth = i == MS_D || i == ONE_D || i == ONE_D_SMALL || i == MS_DS || i == ONE_DS;
		const bool ds    = i == MS_DS || i == ONE_DS;
		views[i]         = make_image_view(images[i], depth ? CRGPU_IMAGE_ASPECT_DEPTH | (ds ? CRGPU_IMAGE_ASPECT_STENCIL : 0) : CRGPU_IMAGE_ASPECT_COLOR);
	}
	// A depth mode the adapter lacks, if any.
	CRGPU_RESOLVE_MODES unreported = 0;
	const CRGPU_RESOLVE_MODES all[3] = {CRGPU_RESOLVE_MODE_SAMPLE_ZERO, CRGPU_RESOLVE_MODE_MIN, CRGPU_RESOLVE_MODE_MAX};
	CRGPU_RESOLVE_MODES reported = 0;
	for (int i = 0; i < 3; ++i) {
		if (!(m->depth_modes & all[i]) && !unreported)
			unreported = all[i];
		if ((m->depth_modes & all[i]) && !reported)
			reported = all[i];
	}
	const CRGPU_RESOLVE_MODES two = CRGPU_RESOLVE_MODE_MIN | CRGPU_RESOLVE_MODE_MAX;
	const crgpu_image_view *v = views;
	// what  colour depth  c-resolve d-resolve mode  chained read-only layered open
	ms_begin_case cases[32];
	uint32_t count = 0;
#define MS_CASE(w, c, d, cr, dr, md, ch, ro, ly, op) cases[count++] = (ms_begin_case){w, c, d, cr, dr, md, ch, ro, ly, op}
	MS_CASE("a multisampled colour and depth, no resolve", v[MS_C], v[MS_D], NULL, NULL, 0, false, false, false, true);
	MS_CASE("a multisampled colour and a single-sampled depth", v[MS_C], v[ONE_D], NULL, NULL, 0, false, false, false, false);
	MS_CASE("a single-sampled colour and a multisampled depth", v[ONE_C], v[MS_D], NULL, NULL, 0, false, false, false, false);
	if (v[MS_C_OTHER])
		MS_CASE("colour and depth of two counts", v[MS_C_OTHER], v[MS_D], NULL, NULL, 0, false, false, false, false);
	MS_CASE("a resolve chained, nothing to resolve", v[MS_C], v[MS_D], NULL, NULL, 0, true, false, false, true);
	MS_CASE("a colour resolve", v[MS_C], NULL, v[ONE_C], NULL, 0, true, false, false, true);
	MS_CASE("a colour resolve in a layered pass", v[MS_C], NULL, v[ONE_C], NULL, 0, true, false, true, false);
	MS_CASE("a colour resolve from a single-sampled attachment", v[ONE_C], NULL, v[ONE_C_SMALL], NULL, 0, true, false, false, false);
	MS_CASE("a colour resolve into a multisampled image", v[MS_C], NULL, v[MS_C], NULL, 0, true, false, false, false);
	MS_CASE("a colour resolve into another format", v[MS_C], NULL, v[ONE_BGRA], NULL, 0, true, false, false, false);
	MS_CASE("a colour resolve into another size", v[MS_C], NULL, v[ONE_C_SMALL], NULL, 0, true, false, false, false);
	MS_CASE("a colour resolve into an image with no attachment usage", v[MS_C], NULL, v[ONE_C_NO_ATTACH], NULL, 0, true, false, false, false);
	if (v[MS_UINT])
		MS_CASE("a colour resolve of an integer format", v[MS_UINT], NULL, v[ONE_UINT], NULL, 0, true, false, false, false);
	if (reported) {
		MS_CASE("a depth resolve", v[MS_C], v[MS_D], v[ONE_C], v[ONE_D], reported, true, false, false, true);
		MS_CASE("a depth resolve with no depth attachment", v[MS_C], NULL, NULL, v[ONE_D], reported, true, false, false, false);
		MS_CASE("a depth resolve with the depth read-only", NULL, v[MS_D], NULL, v[ONE_D], reported, true, true, false, false);
		if (v[MS_DS])
			MS_CASE("a depth resolve of a format with stencil", NULL, v[MS_DS], NULL, v[ONE_DS], reported, true, false, false, false);
		MS_CASE("a depth resolve of mode 0", NULL, v[MS_D], NULL, v[ONE_D], 0, true, false, false, false);
		MS_CASE("a depth resolve of two modes", NULL, v[MS_D], NULL, v[ONE_D], two, true, false, false, false);
		MS_CASE("a depth resolve of a mode past the three", NULL, v[MS_D], NULL, v[ONE_D], 1u << 3, true, false, false, false);
		if (unreported)
			MS_CASE("a depth resolve of a mode the adapter lacks", NULL, v[MS_D], NULL, v[ONE_D], unreported, true, false, false, false);
		MS_CASE("a depth resolve into a multisampled image", NULL, v[MS_D], NULL, v[MS_D], reported, true, false, false, false);
		MS_CASE("a depth resolve into another size", NULL, v[MS_D], NULL, v[ONE_D_SMALL], reported, true, false, false, false);
		MS_CASE("a depth resolve into a colour image", NULL, v[MS_D], NULL, v[ONE_C], reported, true, false, false, false);
	} else {
		printf("crgpu_objects_test: multisample: the adapter reports no depth resolve mode (its refusals not reached)\n");
	}
	// No depth here: the depth resolve case wrote ONE_D, and a pass clearing
	// it again would need a barrier between the two.
	MS_CASE("the plain single-sampled pass", v[ONE_C], NULL, NULL, NULL, 0, false, false, false, true);
#undef MS_CASE
	ms_begin_run br;
	memset(&br, 0, sizeof(br));
	br.m     = m;
	br.cases = cases;
	br.count = count;
	br.first_color = views[ONE_C];
	br.first_depth = views[ONE_D];
	const int colour_views[] = {MS_C, ONE_C, ONE_C_SMALL, ONE_BGRA, MS_UINT, ONE_UINT, MS_C_OTHER};
	for (size_t i = 0; i < sizeof(colour_views) / sizeof(colour_views[0]); ++i)
		if (views[colour_views[i]])
			br.barrier_views[br.barrier_count++] = views[colour_views[i]];
	const int depth_images[] = {MS_D, ONE_D, ONE_D_SMALL, MS_DS};
	for (size_t i = 0; i < sizeof(depth_images) / sizeof(depth_images[0]); ++i)
		if (images[depth_images[i]])
			br.depth_images[br.depth_count++] = images[depth_images[i]];
	if (images[ONE_DS] && br.depth_count < 4)
		br.depth_images[br.depth_count++] = images[ONE_DS];
	bool made = true;
	for (int i = 0; i < ONE_D_SMALL + 1; ++i)
		made = made && views[i];
	CHECK(made);
	if (made) {
		run_once(m->queue, m->allocator, m->cmd, record_multisample_begins, &br);
		CHECK(br.wrong == 0);
		printf("crgpu_objects_test: multisample %ux: %u begins, each begun or refused as the contract says\n", samples, count);
	}
	for (int i = 0; i < IMAGES; ++i) {
		crgpu_image_view_destroy(views[i]);
		crgpu_image_destroy(images[i]);
	}
}

// ---- Drawn and resolved, read back -------------------------------------------

typedef struct ms_draw {
	ms_run *m;
	uint32_t samples;
	bool transient;          // the multisampled colour is transient, not stored
	bool alpha_to_coverage;  // the full quad at alpha 0.5, not the triangle
	bool bundle;             // the draw is a bundle's
	bool mismatch;           // the pipeline is of one sample: the provoked misuse
	CRGPU_RESOLVE_MODES depth_mode; // 0: no depth attachment
	crgpu_image ms_color, ms_depth, color, depth;
	crgpu_image_view ms_color_view, ms_depth_view, color_view, depth_view;
	crgpu_graphics_pipeline pipeline;
	crgpu_command_allocator bundle_allocator;
	crgpu_command_list bundle_list;
	crgpu_buffer color_readback, depth_readback;
	uint64_t color_pitch, depth_pitch;
	uint64_t color_total, depth_total; // the copy size query's: D3D12's last row is tight
} ms_draw;

static void ms_copy_out(crgpu_command_list cmd, crgpu_image_view view, crgpu_image image, crgpu_buffer readback, uint64_t pitch, bool depth) {
	if (depth)
		crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	else
		crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = MS_SIZE;
	copy.height            = MS_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, image, readback, &copy) == CR_SUCCESS);
}

static void ms_draw_commands(ms_draw *d, crgpu_command_list cmd) {
	crgpu_command_list_bind_graphics_pipeline(cmd, d->pipeline);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &d->m->vertices);
	const float color[4] = {1.0f, 1.0f, 1.0f, d->alpha_to_coverage ? 0.5f : 1.0f};
	crgpu_command_list_push_graphics_constants(cmd, d->pipeline, 0, sizeof(color), color);
	if (d->alpha_to_coverage)
		crgpu_command_list_draw(cmd, 6, 3);
	else
		crgpu_command_list_draw(cmd, 3, 0);
}

static void record_multisample_draw(crgpu_command_list cmd, void *context) {
	ms_draw *d = (ms_draw *)context;
	crgpu_command_list_image_barrier_view(cmd, d->ms_color_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_command_list_image_barrier_view(cmd, d->color_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	if (d->depth_mode) {
		crgpu_command_list_image_barrier(cmd, d->ms_depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
		crgpu_command_list_image_barrier(cmd, d->depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	}
	// The resolve images have attachment usage, so crgpu_image_create()'s
	// first-use rule is theirs: a pass clears them whole before the resolve
	// writes them (D3D12's [1422] otherwise).
	crgpu_rendering_begin_desc first;
	memset(&first, 0, sizeof(first));
	first.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	first.color_attachments[0].image_view   = d->color_view;
	first.color_attachments[0].load_op      = CRGPU_LOAD_OP_CLEAR;
	first.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
	first.color_attachment_count            = 1;
	if (d->depth_mode) {
		first.depth_attachment.image_view       = d->depth_view;
		first.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_CLEAR;
		first.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
		first.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_DONT_CARE;
		first.depth_attachment.stencil_store_op = CRGPU_STORE_OP_DONT_CARE;
		first.depth_attachment.clear_depth      = 1.0f;
	}
	first.width  = MS_SIZE;
	first.height = MS_SIZE;
	crgpu_command_list_begin_rendering(cmd, &first);
	crgpu_command_list_end_rendering(cmd);
	crgpu_rendering_resolve_desc resolve;
	memset(&resolve, 0, sizeof(resolve));
	resolve.base.type              = CR_STRUCT_TYPE_GPU_RENDERING_RESOLVE_DESC;
	resolve.color_resolve_views[0] = d->color_view;
	resolve.depth_resolve_view     = d->depth_mode ? d->depth_view : NULL;
	resolve.depth_resolve_mode     = d->depth_mode;
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                           = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.base.next                           = &resolve.base;
	pass.color_attachments[0].image_view     = d->ms_color_view;
	pass.color_attachments[0].load_op        = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op       = d->transient ? CRGPU_STORE_OP_DONT_CARE : CRGPU_STORE_OP_STORE;
	pass.color_attachments[0].clear_color[3] = 1.0f;
	pass.color_attachment_count              = 1;
	if (d->depth_mode) {
		pass.depth_attachment.image_view       = d->ms_depth_view;
		pass.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_DONT_CARE;
		pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_DONT_CARE;
		pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_DONT_CARE;
		pass.depth_attachment.clear_depth      = 1.0f;
	}
	pass.width                = MS_SIZE;
	pass.height               = MS_SIZE;
	pass.will_execute_bundles = d->bundle;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)MS_SIZE, (float)MS_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)MS_SIZE, (float)MS_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
#if CRGPU_EXT_BUNDLES
	if (d->bundle)
		crgpu_command_list_execute_bundle(cmd, d->bundle_list);
	else
#endif
		ms_draw_commands(d, cmd);
	crgpu_command_list_end_rendering(cmd);
	ms_copy_out(cmd, d->color_view, d->color, d->color_readback, d->color_pitch, false);
	if (d->depth_mode)
		ms_copy_out(cmd, d->depth_view, d->depth, d->depth_readback, d->depth_pitch, true);
}

static bool ms_draw_setup(ms_draw *d) {
	ms_run *m              = d->m;
	CRGPU_IMAGE_USAGE usage = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | (d->transient ? CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT : 0);
	d->ms_color             = ms_image(m, usage, CRGPU_FORMAT_R8G8B8A8_UNORM, d->samples, MS_SIZE, "ms colour");
	d->color      = ms_plain_image(m, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM, MS_SIZE,
	                               "ms resolved colour");
	d->ms_color_view = make_image_view(d->ms_color, CRGPU_IMAGE_ASPECT_COLOR);
	d->color_view    = make_image_view(d->color, CRGPU_IMAGE_ASPECT_COLOR);
	uint64_t total   = 0;
	if (d->color)
		crgpu_image_get_buffer_copy_size(d->color, 0, &d->color_pitch, &total);
	d->color_total    = total;
	d->color_readback = make_buffer(m->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total ? total : 4, NULL);
	if (d->depth_mode) {
		d->ms_depth = ms_image(m, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, CRGPU_FORMAT_D32_FLOAT, d->samples, MS_SIZE, "ms depth");
		d->depth    = ms_plain_image(m, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_D32_FLOAT, MS_SIZE,
		                             "ms resolved depth");
		d->ms_depth_view = make_image_view(d->ms_depth, CRGPU_IMAGE_ASPECT_DEPTH);
		d->depth_view    = make_image_view(d->depth, CRGPU_IMAGE_ASPECT_DEPTH);
		total            = 0;
		if (d->depth)
			crgpu_image_get_buffer_copy_size(d->depth, 0, &d->depth_pitch, &total);
		d->depth_total    = total;
		d->depth_readback = make_buffer(m->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total ? total : 4, NULL);
	}
	crgpu_graphics_pipeline_multisample_desc ms = ms_state(d->mismatch ? 1 : d->samples, d->alpha_to_coverage);
	crgpu_graphics_pipeline_desc pd = ms_pipeline_desc(m, d->depth_mode ? CRGPU_FORMAT_D32_FLOAT : CRGPU_FORMAT_UNKNOWN, &ms, "ms draw");
	d->pipeline = ds_pipeline(m->device, &pd);
#if CRGPU_EXT_BUNDLES
	if (d->bundle && d->pipeline) {
		crgpu_command_allocator_desc ad;
		memset(&ad, 0, sizeof(ad));
		ad.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
		ad.type      = CRGPU_COMMAND_LIST_TYPE_BUNDLE;
		CHECK(crgpu_command_allocator_create(m->device, &ad, &d->bundle_allocator) == CR_SUCCESS);
		if (d->bundle_allocator)
			CHECK(crgpu_command_list_create(d->bundle_allocator, &d->bundle_list) == CR_SUCCESS);
		if (d->bundle_list) {
			crgpu_bundle_multisample_desc bms;
			memset(&bms, 0, sizeof(bms));
			bms.base.type    = CR_STRUCT_TYPE_GPU_BUNDLE_MULTISAMPLE_DESC;
			bms.sample_count = d->samples;
			crgpu_bundle_inheritance_desc inherit;
			memset(&inherit, 0, sizeof(inherit));
			inherit.base.type                   = CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC;
			inherit.base.next                   = &bms.base;
			inherit.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
			inherit.color_attachment_count      = 1;
			inherit.depth_format                = CRGPU_FORMAT_UNKNOWN;
			inherit.viewport                    = (CRGPU_VIEWPORT){0.0f, 0.0f, (float)MS_SIZE, (float)MS_SIZE, 0.0f, 1.0f};
			inherit.scissor_rect                = (CRGPU_SCISSOR_RECT){0.0f, 0.0f, (float)MS_SIZE, (float)MS_SIZE};
			crgpu_command_list_begin_bundle(d->bundle_list, &inherit);
			ms_draw_commands(d, d->bundle_list);
			crgpu_command_list_end(d->bundle_list);
		}
	}
#endif
	return d->ms_color_view && d->color_view && d->color_readback && d->pipeline && (!d->bundle || d->bundle_list) &&
	       (!d->depth_mode || (d->ms_depth_view && d->depth_view && d->depth_readback));
}

static void ms_draw_teardown(ms_draw *d) {
	crgpu_command_list_destroy(d->bundle_list);
	crgpu_command_allocator_destroy(d->bundle_allocator);
	crgpu_graphics_pipeline_destroy(d->pipeline);
	crgpu_buffer_destroy(d->depth_readback);
	crgpu_buffer_destroy(d->color_readback);
	crgpu_image_view_destroy(d->depth_view);
	crgpu_image_view_destroy(d->ms_depth_view);
	crgpu_image_view_destroy(d->color_view);
	crgpu_image_view_destroy(d->ms_color_view);
	crgpu_image_destroy(d->depth);
	crgpu_image_destroy(d->ms_depth);
	crgpu_image_destroy(d->color);
	crgpu_image_destroy(d->ms_color);
}

// The resolved triangle: inside white, outside black, and edge pixels at k
// of [samples] covered (red k * 255 / samples, within 2), at least 2 of
// them (2x leaves few on this edge). [edge] marks the partly covered pixels for the depth check.
static bool ms_check_edges(ms_draw *d, const uint8_t *pixels, bool edge[MS_SIZE][MS_SIZE], const char *what) {
	uint32_t partial = 0, bad = 0;
	for (uint32_t y = 0; y < MS_SIZE; ++y) {
		for (uint32_t x = 0; x < MS_SIZE; ++x) {
			const uint8_t r = pixels[(size_t)y * d->color_pitch + (size_t)x * 4];
			edge[y][x]      = r != 0 && r != 255;
			if (!edge[y][x])
				continue;
			++partial;
			bool step = false;
			for (uint32_t k = 1; k < d->samples; ++k) {
				const int want = (int)((k * 255u + d->samples / 2) / d->samples);
				if (r >= want - 2 && r <= want + 2)
					step = true;
			}
			if (!step) {
				if (bad < 4)
					fprintf(stderr, "  %s: pixel %u,%u red %u is no step of %u samples\n", what, x, y, r, d->samples);
				++bad;
			}
		}
	}
	// The far corners: bottom left inside, top right outside.
	const uint8_t inside  = pixels[(size_t)(MS_SIZE - 1) * d->color_pitch];
	const uint8_t outside = pixels[(size_t)(MS_SIZE - 1) * 4];
	if (inside != 255 || outside != 0)
		fprintf(stderr, "  %s: bottom left %u (255), top right %u (0)\n", what, inside, outside);
	if (partial < 2)
		fprintf(stderr, "  %s: %u partly covered pixels (2 at least)\n", what, partial);
	return bad == 0 && partial >= 2 && inside == 255 && outside == 0;
}

static void ms_draw_run(ms_draw *d, const char *what) {
	ms_run *m = d->m;
	if (!ms_draw_setup(d)) {
		CHECK(!"the multisample draw's objects were made");
		ms_draw_teardown(d);
		return;
	}
	run_once(m->queue, m->allocator, m->cmd, record_multisample_draw, d);
	if (d->mismatch) {
		// Undefined: nothing to check but that the run ends.
		ms_draw_teardown(d);
		return;
	}
	const uint64_t total = d->color_total;
	void *mapped         = NULL;
	CHECK(crgpu_buffer_map(d->color_readback, 0, total, &mapped) == CR_SUCCESS);
	if (mapped) {
		CHECK(crgpu_buffer_invalidate(d->color_readback, 0, total) == CR_SUCCESS);
		const uint8_t *pixels = (const uint8_t *)mapped;
		static bool edge[MS_SIZE][MS_SIZE];
		if (d->alpha_to_coverage) {
			// Alpha 0.5 covers about half of each pixel's samples.
			uint64_t sum = 0;
			for (uint32_t y = 0; y < MS_SIZE; ++y)
				for (uint32_t x = 0; x < MS_SIZE; ++x)
					sum += pixels[(size_t)y * d->color_pitch + (size_t)x * 4];
			const double mean = (double)sum / (MS_SIZE * MS_SIZE);
			printf("crgpu_objects_test: multisample %ux: alpha to coverage at 0.5 resolves to %.1f of 255\n", d->samples, mean);
			if (!(mean > 255.0 * 0.3 && mean < 255.0 * 0.7))
				fprintf(stderr, "  %s: mean %.1f, not about half\n", what, mean);
			CHECK(mean > 255.0 * 0.3 && mean < 255.0 * 0.7);
		} else {
			CHECK(ms_check_edges(d, pixels, edge, what));
		}
		crgpu_buffer_unmap(d->color_readback);
		if (d->depth_mode && !d->alpha_to_coverage) {
			const uint64_t depth_total = d->depth_total;
			void *depth_mapped         = NULL;
			CHECK(crgpu_buffer_map(d->depth_readback, 0, depth_total, &depth_mapped) == CR_SUCCESS);
			if (depth_mapped) {
				CHECK(crgpu_buffer_invalidate(d->depth_readback, 0, depth_total) == CR_SUCCESS);
				uint32_t wrong = 0, edges = 0;
				for (uint32_t y = 0; y < MS_SIZE; ++y) {
					for (uint32_t x = 0; x < MS_SIZE; ++x) {
						float z;
						memcpy(&z, (const uint8_t *)depth_mapped + (size_t)y * d->depth_pitch + (size_t)x * 4, sizeof(z));
						// Inside 0.25, outside the clear's 1; an edge pixel's
						// samples are both, so MIN 0.25, MAX 1, SAMPLE_ZERO one of them.
						bool ok;
						if (edge[y][x]) {
							++edges;
							ok = d->depth_mode == CRGPU_RESOLVE_MODE_MIN   ? z == 0.25f
							     : d->depth_mode == CRGPU_RESOLVE_MODE_MAX ? z == 1.0f
							                                               : (z == 0.25f || z == 1.0f);
						} else {
							ok = z == 0.25f || z == 1.0f;
						}
						if (!ok) {
							if (wrong < 4)
								fprintf(stderr, "  %s: depth at %u,%u is %f\n", what, x, y, (double)z);
							++wrong;
						}
					}
				}
				CHECK(wrong == 0 && edges >= 2);
				crgpu_buffer_unmap(d->depth_readback);
			}
		}
	}
	ms_draw_teardown(d);
}


static void test_multisample(crgpu_adapter adapter, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                             crgpu_command_list cmd) {
	ms_run m;
	memset(&m, 0, sizeof(m));
	m.device    = device;
	m.adapter   = adapter;
	m.queue     = queue;
	m.allocator = allocator;
	m.cmd       = cmd;
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	m.depth_modes = properties.depth_resolve_modes;
	CHECK((m.depth_modes & ~(CRGPU_RESOLVE_MODES)(CRGPU_RESOLVE_MODE_SAMPLE_ZERO | CRGPU_RESOLVE_MODE_MIN | CRGPU_RESOLVE_MODE_MAX)) == 0);
	CHECK(crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_R8G8B8A8_UNORM, &m.color_caps) == CR_SUCCESS);
	CHECK(crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_D32_FLOAT, &m.depth_caps) == CR_SUCCESS);
	printf("crgpu_objects_test: multisample: R8G8B8A8_UNORM takes%s%s%s%s, D32_FLOAT%s%s%s; depth resolve modes 0x%x\n",
	       (m.color_caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2) ? " 2" : "", (m.color_caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4) ? " 4" : "",
	       (m.color_caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8) ? " 8" : "", (m.color_caps & CRGPU_FORMAT_CAPABILITY_RESOLVE) ? ", resolved" : "",
	       (m.depth_caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2) ? " 2" : "", (m.depth_caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4) ? " 4" : "",
	       (m.depth_caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8) ? " 8" : "", (unsigned)m.depth_modes);
	// A sample count bit never without an attachment bit; resolve never
	// without a count, or for an integer format.
	CHECK(!(m.color_caps & CRGPU_FORMAT_CAPABILITY_RESOLVE) ||
	      (m.color_caps & (CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2 | CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4 | CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8)));
	CHECK(!(m.depth_caps & CRGPU_FORMAT_CAPABILITY_RESOLVE));
	m.vertex   = make_module(device, &crgpu_test_objects_clip_vert, "ms vertex");
	m.fragment = make_module(device, &crgpu_test_objects_clip_frag, "ms fragment");
	m.vertex_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(ms_vertices), ms_vertices);
	m.vertices      = make_binding(m.vertex_buffer, 0, sizeof(ms_vertices));
	m.probe         = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE, 64, NULL);
	if (m.vertex && m.fragment && m.vertices.buffer && m.probe) {
		test_multisample_image_refusals(&m);
		test_multisample_pipeline_refusals(&m);
		const uint32_t counts[3] = {2, 4, 8};
		uint32_t drawn           = 0;
		for (int i = 0; i < 3; ++i) {
			const uint32_t s = counts[i];
			if (!(m.color_caps & ms_sample_bit(s)) || !(m.color_caps & CRGPU_FORMAT_CAPABILITY_RESOLVE))
				continue;
			if (s == 4 && (m.depth_caps & ms_sample_bit(s)))
				test_multisample_begin_refusals(&m, s);
			ms_draw d;
			memset(&d, 0, sizeof(d));
			d.m       = &m;
			d.samples = s;
			ms_draw_run(&d, "a triangle edge resolved");
			++drawn;
			memset(&d, 0, sizeof(d));
			d.m                 = &m;
			d.samples           = s;
			d.alpha_to_coverage = true;
			ms_draw_run(&d, "alpha to coverage at 0.5");
			if (s == 4) {
				memset(&d, 0, sizeof(d));
				d.m         = &m;
				d.samples   = s;
				d.transient = true;
				ms_draw_run(&d, "a transient attachment resolved");
#if CRGPU_EXT_BUNDLES
				memset(&d, 0, sizeof(d));
				d.m       = &m;
				d.samples = s;
				d.bundle  = true;
				ms_draw_run(&d, "a bundle in a 4x pass");
#endif
			}
			if (m.depth_caps & ms_sample_bit(s)) {
				const CRGPU_RESOLVE_MODES modes[3] = {CRGPU_RESOLVE_MODE_SAMPLE_ZERO, CRGPU_RESOLVE_MODE_MIN, CRGPU_RESOLVE_MODE_MAX};
				for (int k = 0; k < 3; ++k) {
					if (!(m.depth_modes & modes[k]))
						continue;
					memset(&d, 0, sizeof(d));
					d.m          = &m;
					d.samples    = s;
					d.depth_mode = modes[k];
					ms_draw_run(&d, k == 0 ? "depth resolved by sample zero" : k == 1 ? "depth resolved by min" : "depth resolved by max");
				}
			}
		}
		printf("crgpu_objects_test: multisample: %u sample counts drawn, resolved and read back\n", drawn);
	} else {
		CHECK(!"the multisample tests' objects were made");
	}
	crgpu_buffer_destroy(m.probe);
	crgpu_buffer_destroy(m.vertex_buffer);
	crgpu_shader_module_destroy(m.fragment);
	crgpu_shader_module_destroy(m.vertex);
}

// ---- Image barriers from the caller's old layout (card S108) ----------------

// Each barrier names the layout the image is in when the GPU runs it, and no
// backend keeps a layout of its own (crgpu_command_list_image_barrier()). On
// Vulkan these pass already: its backend always took the caller's layouts.
// They were written for D3D12's backend, which tracked its own until card
// S108, and are its guards from then on (silent under its debug layer).
#define OL_SIZE 8u

typedef struct ol_run {
	crgpu_device device;
	crgpu_command_queue direct, compute, copy;
	crgpu_command_allocator direct_allocator, compute_allocator, copy_allocator;
	crgpu_command_list direct_cmd, compute_cmd, copy_cmd;
	crgpu_buffer upload, readback;
	uint64_t row_pitch, total;
	CRGPU_FORMAT_CAPABILITIES color_caps;
} ol_run;

// [cmd] ended, submitted on [queue] and waited for.
static void ol_submit(crgpu_command_queue queue, crgpu_command_list cmd) {
	crgpu_command_list_end(cmd);
	CHECK(crgpu_command_queue_submit_lists(queue, &cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(queue);
}

static crgpu_image_buffer_copy_desc ol_copy_desc(const ol_run *r) {
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = OL_SIZE;
	copy.height            = OL_SIZE;
	copy.depth             = 1;
	return copy;
}

// Every texel of the readback is (r, g, b, a).
static bool ol_read_back_is(const ol_run *r, int red, int green, int blue, int alpha, const char *what) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->readback, 0, r->total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return false;
	CHECK(crgpu_buffer_invalidate(r->readback, 0, r->total) == CR_SUCCESS);
	bool all = true;
	for (uint32_t y = 0; y < OL_SIZE && all; ++y)
		for (uint32_t x = 0; x < OL_SIZE && all; ++x)
			all = pixel_is((const uint8_t *)mapped, (uint32_t)r->row_pitch, x, y, red, green, blue, alpha);
	crgpu_buffer_unmap(r->readback);
	if (!all)
		fprintf(stderr, "crgpu_objects_test: %s: read back wrong\n", what);
	return all;
}

// A pass over [color] (cleared to make_image's 0.4 grey) or [depth] (cleared
// to its 0.25), or both, with no draw.
static void ol_clear_pass(crgpu_command_list cmd, crgpu_image_view color, crgpu_image_view depth) {
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	if (color) {
		pass.color_attachments[0].image_view     = color;
		pass.color_attachments[0].load_op        = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op       = CRGPU_STORE_OP_STORE;
		pass.color_attachments[0].clear_color[0] = 0.4f;
		pass.color_attachments[0].clear_color[1] = 0.4f;
		pass.color_attachments[0].clear_color[2] = 0.4f;
		pass.color_attachments[0].clear_color[3] = 1.0f;
		pass.color_attachment_count              = 1;
	}
	if (depth) {
		pass.depth_attachment.image_view       = depth;
		pass.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_DONT_CARE;
		pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_DONT_CARE;
		pass.depth_attachment.clear_depth      = 0.25f;
	}
	pass.width  = OL_SIZE;
	pass.height = OL_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	crgpu_command_list_end_rendering(cmd);
}

// T4: a depth image moved by crgpu_command_list_pipeline_barrier() from
// DEPTH_WRITE to DEPTH_READ, then by crgpu_command_list_image_barrier() from
// that state's layout, DEPTH_STENCIL_READ_ONLY (crgpu_image_barrier): the
// two calls move one image, and each takes the other's word. D3D12's
// tracking never saw the first and named DEPTH_WRITE in the second ([527]).
static void test_state_then_layout(ol_run *r) {
	crgpu_image depth      = make_image(r->device, NULL, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT | CRGPU_IMAGE_USAGE_SAMPLED, CRGPU_FORMAT_D32_FLOAT,
	                                    OL_SIZE, OL_SIZE, "old layout depth");
	crgpu_image_view view  = make_image_view(depth, CRGPU_IMAGE_ASPECT_DEPTH);
	if (view) {
		crgpu_command_list cmd = r->direct_cmd;
		CHECK(crgpu_command_allocator_reset(r->direct_allocator) == CR_SUCCESS);
		crgpu_command_list_begin(cmd);
		crgpu_command_list_image_barrier(cmd, depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
		ol_clear_pass(cmd, NULL, view);
		crgpu_image_barrier state;
		memset(&state, 0, sizeof(state));
		state.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_BARRIER;
		state.image        = depth;
		state.state_before = CRGPU_RESOURCE_STATE_DEPTH_WRITE;
		state.state_after  = CRGPU_RESOURCE_STATE_DEPTH_READ;
		crgpu_command_list_pipeline_barrier(cmd, NULL, 0, &state, 1);
		crgpu_command_list_image_barrier(cmd, depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
		crgpu_command_list_image_barrier(cmd, depth, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
		ol_submit(r->direct, cmd);
		printf("crgpu_objects_test: a depth image moved by a state, then from that state's layout (card S108)\n");
	}
	crgpu_image_view_destroy(view);
	crgpu_image_destroy(depth);
}

// T5, a guard: an image of each attachment usage, and a storage image,
// committed and then placed in an attachment-images heap (one at a time, at
// its start), each moved from UNDEFINED and used: the colour images cleared
// by a pass and read back, the depth image cleared. D3D12 discards out of
// UNDEFINED, which initialises an attachment's or storage image's
// compression metadata (card S108).
static void test_first_use_from_undefined(ol_run *r) {
	crgpu_heap heap = make_heap(r->device, CRGPU_HEAP_RESOURCE_CLASS_ATTACHMENT_IMAGES, "old layout attachments");
	const bool storage = (r->color_caps & CRGPU_FORMAT_CAPABILITY_STORAGE) != 0;
	if (!storage)
		printf("crgpu_objects_test: R8G8B8A8_UNORM isn't a storage format here, the storage image's first use not run\n");
	crgpu_command_list cmd = r->direct_cmd;
	for (int placed = 0; placed < 2; ++placed) {
		crgpu_heap where = placed ? heap : NULL;
		if (placed && !heap)
			break;
		for (int kind = 0; kind < 3; ++kind) {
			if (kind == 2 && !storage)
				continue;
			const bool depth_kind = kind == 1;
			const CRGPU_IMAGE_USAGE usage =
			    depth_kind ? CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT
			               : (CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC | (kind == 2 ? CRGPU_IMAGE_USAGE_STORAGE : 0));
			crgpu_image image     = make_image(r->device, where, usage, depth_kind ? CRGPU_FORMAT_D32_FLOAT : CRGPU_FORMAT_R8G8B8A8_UNORM, OL_SIZE,
			                                   OL_SIZE, "old layout first use");
			crgpu_image_view view = make_image_view(image, depth_kind ? CRGPU_IMAGE_ASPECT_DEPTH : CRGPU_IMAGE_ASPECT_COLOR);
			if (view) {
				CHECK(crgpu_command_allocator_reset(r->direct_allocator) == CR_SUCCESS);
				crgpu_command_list_begin(cmd);
				if (depth_kind) {
					crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
					ol_clear_pass(cmd, NULL, view);
				} else {
					if (kind == 2) {
						// The storage layout first, and its ordering barrier.
						crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_GENERAL);
						crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_GENERAL, CRGPU_IMAGE_LAYOUT_GENERAL);
						crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_GENERAL, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
					} else {
						crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
					}
					ol_clear_pass(cmd, view, NULL);
					crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
					const crgpu_image_buffer_copy_desc copy = ol_copy_desc(r);
					CHECK(crgpu_command_list_copy_image_to_buffer(cmd, image, r->readback, &copy) == CR_SUCCESS);
				}
				ol_submit(r->direct, cmd);
				if (!depth_kind)
					CHECK(ol_read_back_is(r, 102, 102, 102, 255, placed ? "a placed image's first use" : "an image's first use"));
			}
			crgpu_image_view_destroy(view);
			crgpu_image_destroy(image);
		}
	}
	crgpu_heap_destroy(heap);
	printf("crgpu_objects_test: attachment and storage images, committed and placed, first moved from UNDEFINED (card S108)\n");
}

// T7: image barriers on a copy list (UNDEFINED to TRANSFER_DST, a copy in,
// TRANSFER_DST to TRANSFER_SRC, a copy out, read back), the image then moved
// from TRANSFER_SRC on a direct list; on a compute list (GENERAL, its
// ordering barrier, SHADER_READ_ONLY and back); crgpu_command_list_pipeline_barrier()
// with COMMON as an image's state before. Each queue type the device has.
static void test_barriers_on_list_types(ol_run *r) {
	crgpu_image image = make_image(r->device, NULL, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST | CRGPU_IMAGE_USAGE_TRANSFER_SRC,
	                               CRGPU_FORMAT_R8G8B8A8_UNORM, OL_SIZE, OL_SIZE, "old layout list types");
	if (!image)
		return;
	const crgpu_image_buffer_copy_desc copy = ol_copy_desc(r);
	if (r->copy_cmd) {
		CHECK(crgpu_command_allocator_reset(r->copy_allocator) == CR_SUCCESS);
		crgpu_command_list_begin(r->copy_cmd);
		crgpu_command_list_image_barrier(r->copy_cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->copy_cmd, r->upload, image, &copy) == CR_SUCCESS);
		crgpu_command_list_image_barrier(r->copy_cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->copy_cmd, image, r->readback, &copy) == CR_SUCCESS);
		ol_submit(r->copy, r->copy_cmd);
		CHECK(ol_read_back_is(r, 10, 20, 30, 40, "a copy list's copies"));
		CHECK(crgpu_command_allocator_reset(r->direct_allocator) == CR_SUCCESS);
		crgpu_command_list_begin(r->direct_cmd);
		crgpu_command_list_image_barrier(r->direct_cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
		ol_submit(r->direct, r->direct_cmd);
		printf("crgpu_objects_test: image barriers on a copy list, the image then moved on a direct list (card S108)\n");
	} else {
		printf("crgpu_objects_test: the device has no copy queue, image barriers on a copy list not run\n");
	}

	crgpu_image storage = NULL;
	if (r->color_caps & CRGPU_FORMAT_CAPABILITY_STORAGE)
		storage = make_image(r->device, NULL, CRGPU_IMAGE_USAGE_STORAGE | CRGPU_IMAGE_USAGE_SAMPLED, CRGPU_FORMAT_R8G8B8A8_UNORM, OL_SIZE, OL_SIZE,
		                     "old layout compute");
	if (r->compute_cmd && storage) {
		CHECK(crgpu_command_allocator_reset(r->compute_allocator) == CR_SUCCESS);
		crgpu_command_list_begin(r->compute_cmd);
		crgpu_command_list_image_barrier(r->compute_cmd, storage, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_GENERAL);
		crgpu_command_list_image_barrier(r->compute_cmd, storage, CRGPU_IMAGE_LAYOUT_GENERAL, CRGPU_IMAGE_LAYOUT_GENERAL);
		crgpu_command_list_image_barrier(r->compute_cmd, storage, CRGPU_IMAGE_LAYOUT_GENERAL, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
		crgpu_command_list_image_barrier(r->compute_cmd, storage, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, CRGPU_IMAGE_LAYOUT_GENERAL);
		ol_submit(r->compute, r->compute_cmd);
		printf("crgpu_objects_test: image barriers on a compute list (card S108)\n");
	} else {
		printf("crgpu_objects_test: no compute queue or no storage format, image barriers on a compute list not run\n");
	}
	crgpu_image_destroy(storage);

	// COMMON as an image's state before: its contents need not be kept
	// (crgpu_image_barrier), then the copy in, then sampled.
	CHECK(crgpu_command_allocator_reset(r->direct_allocator) == CR_SUCCESS);
	crgpu_command_list_begin(r->direct_cmd);
	crgpu_image_barrier entry;
	memset(&entry, 0, sizeof(entry));
	entry.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_BARRIER;
	entry.image        = image;
	entry.state_before = CRGPU_RESOURCE_STATE_COMMON;
	entry.state_after  = CRGPU_RESOURCE_STATE_COPY_DEST;
	crgpu_command_list_pipeline_barrier(r->direct_cmd, NULL, 0, &entry, 1);
	CHECK(crgpu_command_list_copy_buffer_to_image(r->direct_cmd, r->upload, image, &copy) == CR_SUCCESS);
	entry.state_before = CRGPU_RESOURCE_STATE_COPY_DEST;
	entry.state_after  = CRGPU_RESOURCE_STATE_SHADER_RESOURCE;
	crgpu_command_list_pipeline_barrier(r->direct_cmd, NULL, 0, &entry, 1);
#if CRGPU_COMPILE_D3D12_API
	// A range of no mip levels records nothing on D3D12. Vulkan's backend
	// records it (an invalid VkImageSubresourceRange): card S115's Q4,
	// answered for a later card with Q2's, which adds Vulkan's check.
	crgpu_image_view_desc_subresource_range none;
	memset(&none, 0, sizeof(none));
	none.aspect_mask       = CRGPU_IMAGE_ASPECT_COLOR;
	none.mip_level_count   = 0;
	none.array_layer_count = 1;
	crgpu_command_list_image_barrier_subresource(r->direct_cmd, image, &none, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
#endif
	ol_submit(r->direct, r->direct_cmd);
	printf("crgpu_objects_test: an image moved from COMMON by a state (card S108)\n");
	crgpu_image_destroy(image);
}

// A device of a direct queue and, where it can have them, a compute and a
// copy queue; NULL for neither.
static crgpu_device ol_device(crgpu_adapter adapter, uint32_t compute, uint32_t copy) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type           = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count  = 1;
	desc.compute_queue_count = compute;
	desc.copy_queue_count    = copy;
	desc.max_descriptors     = 4;
	desc.max_samplers        = 1;
	desc.debug_name          = "crgpu_objects_test old layout";
	crgpu_device device      = NULL;
	if (crgpu_device_create(adapter, &desc, &device) != CR_SUCCESS)
		return NULL;
	return device;
}

static void ol_list(crgpu_device device, CRGPU_COMMAND_LIST_TYPE type, crgpu_command_queue *queue, crgpu_command_allocator *allocator,
                    crgpu_command_list *cmd) {
	CHECK(crgpu_command_queue_get(device, type, 0, queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = type;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, allocator) == CR_SUCCESS);
	if (*allocator)
		CHECK(crgpu_command_list_create(*allocator, cmd) == CR_SUCCESS);
}

static void test_barrier_old_layout(crgpu_adapter adapter) {
	ol_run r;
	memset(&r, 0, sizeof(r));
	uint32_t compute = 1, copy = 1;
	r.device = ol_device(adapter, 1, 1);
	if (!r.device) {
		copy     = 0;
		r.device = ol_device(adapter, 1, 0);
	}
	if (!r.device) {
		compute  = 0;
		r.device = ol_device(adapter, 0, 0);
	}
	CHECK(r.device != NULL);
	if (!r.device)
		return;
	printf("crgpu_objects_test: old layout: a device of a direct queue%s%s\n", compute ? ", a compute queue" : "", copy ? ", a copy queue" : "");
	ol_list(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, &r.direct, &r.direct_allocator, &r.direct_cmd);
	if (compute)
		ol_list(r.device, CRGPU_COMMAND_LIST_TYPE_COMPUTE, &r.compute, &r.compute_allocator, &r.compute_cmd);
	if (copy)
		ol_list(r.device, CRGPU_COMMAND_LIST_TYPE_COPY, &r.copy, &r.copy_allocator, &r.copy_cmd);
	CHECK(crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_R8G8B8A8_UNORM, &r.color_caps) == CR_SUCCESS);

	// The upload's texels are (10, 20, 30, 40), every row at a copy's pitch.
	crgpu_image probe = make_image(r.device, NULL, CRGPU_IMAGE_USAGE_TRANSFER_DST, CRGPU_FORMAT_R8G8B8A8_UNORM, OL_SIZE, OL_SIZE, "old layout probe");
	if (probe)
		crgpu_image_get_buffer_copy_size(probe, 0, &r.row_pitch, &r.total);
	crgpu_image_destroy(probe);
	uint8_t texels[OL_SIZE * 256];
	if (r.total && r.total <= sizeof(texels)) {
		memset(texels, 0, sizeof(texels));
		for (uint32_t y = 0; y < OL_SIZE; ++y)
			for (uint32_t x = 0; x < OL_SIZE; ++x) {
				uint8_t *p = texels + y * r.row_pitch + x * 4;
				p[0]       = 10;
				p[1]       = 20;
				p[2]       = 30;
				p[3]       = 40;
			}
		r.upload   = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, r.total, texels);
		r.readback = make_buffer(r.device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r.total, NULL);
	}
	CHECK(r.direct_cmd && r.upload && r.readback);
	if (r.direct_cmd && r.upload && r.readback) {
		test_state_then_layout(&r);
		test_first_use_from_undefined(&r);
		test_barriers_on_list_types(&r);
	}
	crgpu_buffer_destroy(r.readback);
	crgpu_buffer_destroy(r.upload);
	crgpu_command_list_destroy(r.copy_cmd);
	crgpu_command_allocator_destroy(r.copy_allocator);
	crgpu_command_list_destroy(r.compute_cmd);
	crgpu_command_allocator_destroy(r.compute_allocator);
	crgpu_command_list_destroy(r.direct_cmd);
	crgpu_command_allocator_destroy(r.direct_allocator);
	crgpu_device_destroy(r.device);
}

// A misuse made on purpose for tests/run_validated.sh (card S108, T6): a
// barrier naming an old layout the image isn't in (it is in TRANSFER_DST;
// the barrier says SHADER_READ_ONLY), which crgpu.h leaves undefined
// (crgpu_command_list_image_barrier()). It proves the layer still sees a
// wrong old layout, so that the other tests' silence means something. The
// list is recorded and dropped without a submit: a GPU fault is risked
// otherwise.
static int provoke_wrong_old_layout(crgpu_adapter adapter) {
	crgpu_device device = ol_device(adapter, 0, 0);
	CHECK(device != NULL);
	if (!device)
		return 1;
	crgpu_command_queue queue         = NULL;
	crgpu_command_allocator allocator = NULL;
	crgpu_command_list cmd            = NULL;
	ol_list(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, &queue, &allocator, &cmd);
	crgpu_image image = make_image(device, NULL, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST | CRGPU_IMAGE_USAGE_TRANSFER_SRC,
	                               CRGPU_FORMAT_R8G8B8A8_UNORM, OL_SIZE, OL_SIZE, "provoke old layout");
	if (cmd && image) {
		crgpu_command_list_begin(cmd);
		crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_command_list_end(cmd);
		printf("crgpu_objects_test: provoked: a barrier from a layout the image isn't in, recorded and not submitted\n");
	}
	crgpu_image_destroy(image);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
	return failures ? 1 : 0;
}

// ---- Equal transfer states order transfers (card S109) ----------------------

// Two copies or blits writing the same bytes are ordered only by the barrier
// the caller records between them (crgpu_command_list_pipeline_barrier():
// COPY_DEST to COPY_DEST; crgpu_command_list_image_barrier(): TRANSFER_DST to
// TRANSFER_DST), unless the caller waited for the first. Vulkan's backend has
// always recorded that barrier, so these pass there at once; what is seen
// failing is each test's variant without it (--without-transfer-order, run
// by hand under tests/run_validated.sh's environment with
// VK_LAYER_VALIDATE_SYNC=1): the layer's SYNC-HAZARD-WRITE-AFTER-WRITE. That
// variant checks no bytes, which are undefined without the barrier. On D3D12
// (enhanced barriers, COPY to COPY) and Metal (the blit encoder ended) they
// are the half's guards.
#define TO_UPLOAD 4096u
#define TO_BYTES  256u
#define TO_A      0xA1u
#define TO_B      0xB2u

typedef struct to_run {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd, second;
	crgpu_buffer a, b; // UPLOAD, TO_UPLOAD bytes each of TO_A and TO_B
	uint64_t row_pitch, total; // an OL_SIZE square R8G8B8A8 image's copy
	const char *list;
} to_run;

static void to_buffer_state(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier entry;
	memset(&entry, 0, sizeof(entry));
	entry.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	entry.buffer       = buffer;
	entry.state_before = before;
	entry.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &entry, 1, NULL, 0);
}

static void to_image_state(crgpu_command_list cmd, crgpu_image image, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_image_barrier entry;
	memset(&entry, 0, sizeof(entry));
	entry.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_BARRIER;
	entry.image        = image;
	entry.state_before = before;
	entry.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, NULL, 0, &entry, 1);
}

// The barrier under test, left out by the variant without it.
static void to_order_buffer(crgpu_command_list cmd, crgpu_buffer buffer) {
	if (!transfer_unordered)
		to_buffer_state(cmd, buffer, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_DEST);
}

static void to_order_image_by_state(crgpu_command_list cmd, crgpu_image image) {
	if (!transfer_unordered)
		to_image_state(cmd, image, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_DEST);
}

static void to_order_image(crgpu_command_list cmd, crgpu_image image) {
	if (!transfer_unordered)
		crgpu_command_list_image_barrier(cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
}

// [cmd] begun; the allocator is reset only by to_fresh(), after a wait.
static void to_begin(crgpu_command_list cmd) { crgpu_command_list_begin(cmd); }

static void to_fresh(to_run *r) { CHECK(crgpu_command_allocator_reset(r->allocator) == CR_SUCCESS); }

// [cmd] ended and submitted, with no wait; [fence] signalled to [value]
// where given.
static void to_submit(to_run *r, crgpu_command_list cmd, crgpu_fence fence, uint64_t value) {
	crgpu_command_list_end(cmd);
	crgpu_submit_desc submit;
	memset(&submit, 0, sizeof(submit));
	submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	submit.cmd_lists          = &cmd;
	submit.cmd_list_count     = 1;
	submit.signal_fence       = fence;
	submit.signal_fence_value = value;
	CHECK(crgpu_command_queue_submit(r->queue, &submit) == CR_SUCCESS);
}

static void to_wait(to_run *r) { crgpu_command_queue_wait_idle(r->queue); }

// [buffer]'s first [size] bytes are [first], but [from, to), which are
// [second]. Checked only in the run with the barriers.
static void to_bytes_are(crgpu_buffer buffer, uint64_t size, uint8_t first, uint64_t from, uint64_t to, uint8_t second, const char *what) {
	if (transfer_unordered)
		return;
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(buffer, 0, size, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	CHECK(crgpu_buffer_invalidate(buffer, 0, size) == CR_SUCCESS);
	uint64_t wrong = 0;
	for (uint64_t i = 0; i < size; ++i)
		wrong += ((const uint8_t *)mapped)[i] != (i >= from && i < to ? second : first);
	crgpu_buffer_unmap(buffer);
	if (wrong)
		fprintf(stderr, "crgpu_objects_test: %s: %llu bytes wrong\n", what, (unsigned long long)wrong);
	CHECK(wrong == 0);
}

// An OL_SIZE square image read back at [r]'s pitch: its first [rows_b] rows
// TO_B, the rest TO_A.
static void to_image_rows_are(to_run *r, crgpu_buffer readback, uint32_t rows_b, const char *what) {
	if (transfer_unordered)
		return;
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(readback, 0, r->total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	CHECK(crgpu_buffer_invalidate(readback, 0, r->total) == CR_SUCCESS);
	bool all = true;
	for (uint32_t y = 0; y < OL_SIZE && all; ++y) {
		const int v = y < rows_b ? (int)TO_B : (int)TO_A;
		for (uint32_t x = 0; x < OL_SIZE && all; ++x)
			all = pixel_is((const uint8_t *)mapped, (uint32_t)r->row_pitch, x, y, v, v, v, v);
	}
	crgpu_buffer_unmap(readback);
	if (!all)
		fprintf(stderr, "crgpu_objects_test: %s: read back wrong\n", what);
	CHECK(all);
}

static crgpu_image_buffer_copy_desc to_rows(const to_run *r, uint32_t height) {
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = OL_SIZE;
	copy.height            = height;
	copy.depth             = 1;
	return copy;
}

static crgpu_image to_image(to_run *r, uint32_t size, uint32_t levels, const char *name) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	desc.type               = CRGPU_IMAGE_TYPE_2D;
	desc.format             = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.clear_value.format = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.width              = size;
	desc.height             = size;
	desc.depth              = 1;
	desc.array_layers       = 1;
	desc.mip_levels         = levels;
	desc.debug_name         = name;
	crgpu_image image       = NULL;
	CHECK(crgpu_image_create(r->device, &desc, &image) == CR_SUCCESS);
	return image;
}

// T2 (and T6 on a copy list): two copy_buffer calls into overlapping bytes
// of a DEVICE buffer, the entry between.
static void test_buffer_copies_ordered(to_run *r) {
	crgpu_buffer target = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_TRANSFER_DST | CRGPU_BUFFER_USAGE_TRANSFER_SRC,
	                                  TO_BYTES, NULL);
	crgpu_buffer back   = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, TO_BYTES, NULL);
	if (target && back) {
		to_fresh(r);
		to_begin(r->cmd);
		to_buffer_state(r->cmd, target, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(r->cmd, r->a, target, 0, 0, TO_BYTES);
		to_order_buffer(r->cmd, target);
		crgpu_command_list_copy_buffer(r->cmd, r->b, target, 0, 64, 128);
		to_buffer_state(r->cmd, target, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(r->cmd, target, back, 0, 0, TO_BYTES);
		to_submit(r, r->cmd, NULL, 0);
		to_wait(r);
		to_bytes_are(back, TO_BYTES, TO_A, 64, 192, TO_B, "T2, a DEVICE buffer copied into twice");
		printf("crgpu_objects_test: two copies into one DEVICE buffer on %s, COPY_DEST to COPY_DEST between (card S109)\n", r->list);
	}
	crgpu_buffer_destroy(back);
	crgpu_buffer_destroy(target);
}

// T3: two readbacks into one READBACK buffer: in one submission; in two,
// with no wait, the entry at the second's start; and in two with a fence
// waited for between them, no entry (silent in both runs).
static void test_readback_copies_ordered(to_run *r) {
	crgpu_buffer back = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, TO_BYTES, NULL);
	crgpu_fence fence = NULL;
	CHECK(crgpu_fence_create(r->device, CRGPU_FENCE_FLAG_NONE, 0, &fence) == CR_SUCCESS);
	if (back && fence) {
		to_fresh(r);
		to_begin(r->cmd);
		crgpu_command_list_copy_buffer(r->cmd, r->a, back, 0, 0, TO_BYTES);
		to_order_buffer(r->cmd, back);
		crgpu_command_list_copy_buffer(r->cmd, r->b, back, 0, 64, 128);
		to_submit(r, r->cmd, NULL, 0);
		to_wait(r);
		to_bytes_are(back, TO_BYTES, TO_A, 64, 192, TO_B, "T3, two readbacks in one submission");

		to_fresh(r);
		to_begin(r->cmd);
		crgpu_command_list_copy_buffer(r->cmd, r->a, back, 0, 0, TO_BYTES);
		to_submit(r, r->cmd, NULL, 0);
		to_begin(r->second);
		to_order_buffer(r->second, back);
		crgpu_command_list_copy_buffer(r->second, r->b, back, 0, 0, 128);
		to_submit(r, r->second, NULL, 0);
		to_wait(r);
		to_bytes_are(back, TO_BYTES, TO_A, 0, 128, TO_B, "T3, two readbacks in two submissions, not waited for");

		to_fresh(r);
		to_begin(r->cmd);
		crgpu_command_list_copy_buffer(r->cmd, r->b, back, 0, 0, TO_BYTES);
		to_submit(r, r->cmd, fence, 1);
		uint64_t value = 1;
		CHECK(crgpu_fence_wait(r->device, &fence, &value, 1, true, 10000000000ull) == CR_SUCCESS);
		to_begin(r->second);
		crgpu_command_list_copy_buffer(r->second, r->a, back, 0, 128, 128);
		to_submit(r, r->second, NULL, 0);
		to_wait(r);
		to_bytes_are(back, TO_BYTES, TO_B, 128, 256, TO_A, "T3, two readbacks, the first waited for");
		printf("crgpu_objects_test: two readbacks into one READBACK buffer, in one submission, in two, and waited for (card S109)\n");
	}
	crgpu_fence_destroy(fence);
	crgpu_buffer_destroy(back);
}

#if CRGPU_COMPILE_VULKAN_API
// T4, Vulkan only (no blit on Metal; D3D12 refuses scaling): two blits into
// level 1 of a mip chain, the subresource call between, over that level.
static void test_blits_ordered(to_run *r) {
	crgpu_image from_a = to_image(r, OL_SIZE, 1, "transfer order blit a");
	crgpu_image from_b = to_image(r, OL_SIZE, 1, "transfer order blit b");
	crgpu_image chain  = to_image(r, OL_SIZE * 2, 2, "transfer order chain");
	crgpu_buffer back  = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->total, NULL);
	if (from_a && from_b && chain && back) {
		const crgpu_image_buffer_copy_desc whole = to_rows(r, OL_SIZE);
		to_fresh(r);
		to_begin(r->cmd);
		crgpu_command_list_image_barrier(r->cmd, from_a, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		crgpu_command_list_image_barrier(r->cmd, from_b, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		crgpu_command_list_image_barrier(r->cmd, chain, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, r->a, from_a, &whole) == CR_SUCCESS);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, r->b, from_b, &whole) == CR_SUCCESS);
		crgpu_command_list_image_barrier(r->cmd, from_a, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_command_list_image_barrier(r->cmd, from_b, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_blit_desc blit;
		memset(&blit, 0, sizeof(blit));
		blit.src_array_layer_count = 1;
		blit.src_x1                = OL_SIZE;
		blit.src_y1                = OL_SIZE;
		blit.src_z1                = 1;
		blit.dst_mip_level         = 1;
		blit.dst_array_layer_count = 1;
		blit.dst_x1                = OL_SIZE;
		blit.dst_y1                = OL_SIZE;
		blit.dst_z1                = 1;
		blit.filter                = CRGPU_FILTER_NEAREST;
		crgpu_command_list_blit_image(r->cmd, from_a, chain, &blit);
		crgpu_image_view_desc_subresource_range level1;
		memset(&level1, 0, sizeof(level1));
		level1.aspect_mask       = CRGPU_IMAGE_ASPECT_COLOR;
		level1.base_mip_level    = 1;
		level1.mip_level_count   = 1;
		level1.array_layer_count = 1;
		if (!transfer_unordered)
			crgpu_command_list_image_barrier_subresource(r->cmd, chain, &level1, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		blit.src_y1 = OL_SIZE / 2;
		blit.dst_y1 = OL_SIZE / 2;
		crgpu_command_list_blit_image(r->cmd, from_b, chain, &blit);
		crgpu_command_list_image_barrier_subresource(r->cmd, chain, &level1, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc out = whole;
		out.mip_level                    = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, chain, back, &out) == CR_SUCCESS);
		to_submit(r, r->cmd, NULL, 0);
		to_wait(r);
		to_image_rows_are(r, back, OL_SIZE / 2, "T4, two blits into one level");
		printf("crgpu_objects_test: two blits into one mip level, TRANSFER_DST to TRANSFER_DST over it between (card S109)\n");
	}
	crgpu_buffer_destroy(back);
	crgpu_image_destroy(chain);
	crgpu_image_destroy(from_b);
	crgpu_image_destroy(from_a);
}
#endif

// T5 (and T6 on a copy list): an image ordered by state, a COPY_DEST to
// COPY_DEST image entry between two copies into its top rows.
static void test_image_by_state_ordered(to_run *r) {
	crgpu_image image = to_image(r, OL_SIZE, 1, "transfer order by state");
	crgpu_buffer back = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->total, NULL);
	if (image && back) {
		const crgpu_image_buffer_copy_desc whole = to_rows(r, OL_SIZE);
		const crgpu_image_buffer_copy_desc top   = to_rows(r, OL_SIZE / 2);
		to_fresh(r);
		to_begin(r->cmd);
		to_image_state(r->cmd, image, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, r->a, image, &whole) == CR_SUCCESS);
		to_order_image_by_state(r->cmd, image);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, r->b, image, &top) == CR_SUCCESS);
		to_image_state(r->cmd, image, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, back, &whole) == CR_SUCCESS);
		to_submit(r, r->cmd, NULL, 0);
		to_wait(r);
		to_image_rows_are(r, back, OL_SIZE / 2, "T5, an image ordered by state");
		printf("crgpu_objects_test: two copies into one image on %s, a COPY_DEST to COPY_DEST image entry between (card S109)\n", r->list);
	}
	crgpu_buffer_destroy(back);
	crgpu_image_destroy(image);
}

// T7: a copy into a buffer left in COMMON, then the next submission's move
// out of COMMON and a copy over it, not waited for; the move orders it. The
// twin, run only without the barriers: the first copy in COPY_DEST, the
// second in COMMON with no barrier at all.
static void test_common_copy_ordered(to_run *r) {
	crgpu_buffer target = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_TRANSFER_DST | CRGPU_BUFFER_USAGE_TRANSFER_SRC,
	                                  TO_BYTES, NULL);
	crgpu_buffer back   = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, TO_BYTES, NULL);
	if (target && back) {
		to_fresh(r);
		to_begin(r->cmd);
		crgpu_command_list_copy_buffer(r->cmd, r->a, target, 0, 0, TO_BYTES);
		to_submit(r, r->cmd, NULL, 0);
		to_begin(r->second);
		to_buffer_state(r->second, target, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(r->second, r->b, target, 0, 64, 128);
		to_buffer_state(r->second, target, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(r->second, target, back, 0, 0, TO_BYTES);
		to_submit(r, r->second, NULL, 0);
		to_wait(r);
		to_bytes_are(back, TO_BYTES, TO_A, 64, 192, TO_B, "T7, a copy in COMMON, then one after the move out");
		if (transfer_unordered) {
			to_fresh(r);
			to_begin(r->cmd);
			to_buffer_state(r->cmd, target, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
			crgpu_command_list_copy_buffer(r->cmd, r->a, target, 0, 0, TO_BYTES);
			to_submit(r, r->cmd, NULL, 0);
			to_begin(r->second);
			crgpu_command_list_copy_buffer(r->second, r->b, target, 0, 64, 128);
			to_submit(r, r->second, NULL, 0);
			to_wait(r);
		}
		printf("crgpu_objects_test: a copy into a buffer in COMMON, then a later submission's move out and copy over it (card S109)\n");
	}
	crgpu_buffer_destroy(back);
	crgpu_buffer_destroy(target);
}

// T8: an image written in two submissions, not waited for, TRANSFER_DST to
// TRANSFER_DST at the second's start.
static void test_image_submissions_ordered(to_run *r) {
	crgpu_image image = to_image(r, OL_SIZE, 1, "transfer order submissions");
	crgpu_buffer back = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->total, NULL);
	if (image && back) {
		const crgpu_image_buffer_copy_desc whole = to_rows(r, OL_SIZE);
		const crgpu_image_buffer_copy_desc top   = to_rows(r, OL_SIZE / 2);
		to_fresh(r);
		to_begin(r->cmd);
		crgpu_command_list_image_barrier(r->cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, r->a, image, &whole) == CR_SUCCESS);
		to_submit(r, r->cmd, NULL, 0);
		to_begin(r->second);
		to_order_image(r->second, image);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->second, r->b, image, &top) == CR_SUCCESS);
		crgpu_command_list_image_barrier(r->second, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->second, image, back, &whole) == CR_SUCCESS);
		to_submit(r, r->second, NULL, 0);
		to_wait(r);
		to_image_rows_are(r, back, OL_SIZE / 2, "T8, an image written in two submissions");
		printf("crgpu_objects_test: an image written in two submissions not waited for, TRANSFER_DST to TRANSFER_DST between (card S109)\n");
	}
	crgpu_buffer_destroy(back);
	crgpu_image_destroy(image);
}

// [r]'s queue, allocator and two lists of [type] on its device.
static bool to_lists(to_run *r, CRGPU_COMMAND_LIST_TYPE type, const char *list) {
	r->list = list;
	ol_list(r->device, type, &r->queue, &r->allocator, &r->cmd);
	if (r->allocator)
		CHECK(crgpu_command_list_create(r->allocator, &r->second) == CR_SUCCESS);
	return r->cmd && r->second;
}

static void to_lists_destroy(to_run *r) {
	crgpu_command_list_destroy(r->second);
	crgpu_command_list_destroy(r->cmd);
	crgpu_command_allocator_destroy(r->allocator);
	r->second    = NULL;
	r->cmd       = NULL;
	r->allocator = NULL;
}

static void test_transfer_order(crgpu_adapter adapter) {
	to_run r;
	memset(&r, 0, sizeof(r));
	bool copy = true;
	r.device  = ol_device(adapter, 0, 1);
	if (!r.device) {
		copy     = false;
		r.device = ol_device(adapter, 0, 0);
	}
	CHECK(r.device != NULL);
	if (!r.device)
		return;
	crgpu_image probe = to_image(&r, OL_SIZE, 1, "transfer order probe");
	if (probe)
		crgpu_image_get_buffer_copy_size(probe, 0, &r.row_pitch, &r.total);
	crgpu_image_destroy(probe);
	CHECK(r.total > 0 && r.total <= TO_UPLOAD);
	uint8_t *bytes = (uint8_t *)malloc(TO_UPLOAD);
	if (bytes && r.total > 0 && r.total <= TO_UPLOAD) {
		memset(bytes, TO_A, TO_UPLOAD);
		r.a = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, TO_UPLOAD, bytes);
		memset(bytes, TO_B, TO_UPLOAD);
		r.b = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, TO_UPLOAD, bytes);
	}
	free(bytes);
	if (r.a && r.b) {
		if (to_lists(&r, CRGPU_COMMAND_LIST_TYPE_DIRECT, "a direct list")) {
			test_buffer_copies_ordered(&r);
			test_readback_copies_ordered(&r);
#if CRGPU_COMPILE_VULKAN_API
			test_blits_ordered(&r);
#endif
			test_image_by_state_ordered(&r);
			test_common_copy_ordered(&r);
			test_image_submissions_ordered(&r);
		}
		to_lists_destroy(&r);
		// T6: T2 and T5 on a copy list.
		if (copy && to_lists(&r, CRGPU_COMMAND_LIST_TYPE_COPY, "a copy list")) {
			test_buffer_copies_ordered(&r);
			test_image_by_state_ordered(&r);
		} else {
			printf("crgpu_objects_test: the device has no copy queue, transfer order on a copy list not run\n");
		}
		to_lists_destroy(&r);
	}
	if (transfer_unordered)
		printf("crgpu_objects_test: transfer order: the variant without the barriers, bytes not checked\n");
	crgpu_buffer_destroy(r.b);
	crgpu_buffer_destroy(r.a);
	crgpu_device_destroy(r.device);
}

// A misuse made on purpose for tests/run_validated.sh (card S109): two
// copies into the same bytes of a buffer in one list with nothing between
// them, which crgpu.h leaves undefined (crgpu_command_list_pipeline_barrier()).
// Synchronization validation reports the write after the write when the
// second copy is recorded, so the other tests' silence in that mode means
// something. Recorded and dropped without a submit.
static int provoke_unordered_copies(crgpu_adapter adapter) {
	crgpu_device device = ol_device(adapter, 0, 0);
	CHECK(device != NULL);
	if (!device)
		return 1;
	crgpu_command_queue queue         = NULL;
	crgpu_command_allocator allocator = NULL;
	crgpu_command_list cmd            = NULL;
	ol_list(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, &queue, &allocator, &cmd);
	uint8_t bytes[TO_BYTES];
	memset(bytes, TO_A, sizeof(bytes));
	crgpu_buffer source = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, TO_BYTES, bytes);
	crgpu_buffer target = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_TRANSFER_DST, TO_BYTES, NULL);
	if (cmd && source && target) {
		crgpu_command_list_begin(cmd);
		to_buffer_state(cmd, target, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(cmd, source, target, 0, 0, TO_BYTES);
		crgpu_command_list_copy_buffer(cmd, source, target, 0, 64, 128);
		crgpu_command_list_end(cmd);
		printf("crgpu_objects_test: provoked: two copies into one buffer's bytes with no barrier, recorded and not submitted\n");
	}
	crgpu_buffer_destroy(target);
	crgpu_buffer_destroy(source);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
	return failures ? 1 : 0;
}

// ---- A clear value named, or none (card A100 c, S118) ------------------------

// Images of 16 by 16 whose clear value names what they are cleared to,
// (0.2, 0.4, 0.6, 1.0) or depth 0.5 and stencil 0x5A, or names none
// (clear_value.format UNKNOWN, the rest zeroed). Each is made committed and
// once placed in an attachment-images heap (both of D3D12's callers of
// crgpu_d3d12_get_image_clear_value()), first cleared whole by a pass's
// CRGPU_LOAD_OP_CLEAR (D3D12's BeginRenderPass), then by the clear call
// (ClearRenderTargetView / ClearDepthStencilView), each its own submission,
// and copied back where the format has CRGPU_FORMAT_CAPABILITY_COPY.
// Vulkan and Metal don't read the field, so they draw the same either way;
// only D3D12's info queue tells the two apart (provoke_clear_without_value).
#define CV_SIZE 16u
#define CV_STENCIL 0x5Au

typedef struct cv_run {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	crgpu_heap heap;
	bool named;          // the images name the value they are cleared to
	bool info_queue;     // D3D12: the debug layer's messages are read
	uint32_t mismatches; // D3D12: [820] / [821] stored by the clear calls
	uint32_t pass_messages; // D3D12: messages stored by the passes' clears, recorded only
} cv_run;

typedef struct cv_image {
	crgpu_image image;
	crgpu_image_view view;
	crgpu_buffer readback;
	CRGPU_FORMAT format;
	bool depth, stencil, copy;
	uint64_t row_pitch, total;
} cv_image;

#if CRGPU_COMPILE_D3D12_API
// The first C caller of d3d12.h's C interface: written, not compiled (X64,
// X65); Not verified yet until a Windows pass. COBJMACROS gives the
// ID3D12InfoQueue_* calls; IID_ID3D12InfoQueue comes from dxguid.
#define COBJMACROS
#include <crgpu_d3d12_natives.h>

static ID3D12InfoQueue *cv_info_queue(crgpu_device device) {
	ID3D12Device14 *native = crgpu_get_d3d12_device(device);
	ID3D12InfoQueue *queue = NULL;
	if (!native || FAILED(ID3D12Device14_QueryInterface(native, &IID_ID3D12InfoQueue, (void **)&queue)))
		return NULL;
	return queue;
}

// The messages stored since the last clear: how many carry [820] / [821],
// each printed, and whether one says no clear value was passed.
static uint32_t cv_read_messages(crgpu_device device, const char *what, bool *out_no_value_text) {
	ID3D12InfoQueue *queue = cv_info_queue(device);
	if (!queue)
		return 0;
	uint32_t found   = 0;
	const UINT64 n   = ID3D12InfoQueue_GetNumStoredMessages(queue);
	for (UINT64 i = 0; i < n; ++i) {
		SIZE_T length = 0;
		if (FAILED(ID3D12InfoQueue_GetMessage(queue, i, NULL, &length)) || length == 0)
			continue;
		D3D12_MESSAGE *message = (D3D12_MESSAGE *)malloc(length);
		if (!message)
			continue;
		if (SUCCEEDED(ID3D12InfoQueue_GetMessage(queue, i, message, &length))) {
			printf("crgpu_objects_test: clear value: %s: D3D12 message [%d] %s\n", what, (int)message->ID, message->pDescription);
			if (message->ID == D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE ||
			    message->ID == D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE) {
				++found;
				if (out_no_value_text && strstr(message->pDescription, "did not pass any clear value"))
					*out_no_value_text = true;
			}
		}
		free(message);
	}
	ID3D12InfoQueue_ClearStoredMessages(queue);
	ID3D12InfoQueue_Release(queue);
	return found;
}

static void cv_clear_messages(crgpu_device device) {
	ID3D12InfoQueue *queue = cv_info_queue(device);
	if (!queue)
		return;
	ID3D12InfoQueue_ClearStoredMessages(queue);
	ID3D12InfoQueue_Release(queue);
}
#endif

static void cv_image_make(cv_run *r, cv_image *out, CRGPU_FORMAT format, CRGPU_IMAGE_USAGE usage, bool placed, const char *name) {
	memset(out, 0, sizeof(*out));
	out->format  = format;
	out->depth   = (usage & CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT) != 0;
	out->stencil = format == CRGPU_FORMAT_D24_UNORM_S8_UINT || format == CRGPU_FORMAT_D32_FLOAT_S8X24_UINT;
	CRGPU_FORMAT_CAPABILITIES caps = 0;
	CHECK(crgpu_adapter_get_format_capabilities(crgpu_device_get_adapter(r->device), format, &caps) == CR_SUCCESS);
	out->copy = !out->stencil && (caps & CRGPU_FORMAT_CAPABILITY_COPY) != 0;
	if (out->copy)
		usage |= CRGPU_IMAGE_USAGE_TRANSFER_SRC;

	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage        = usage;
	desc.type         = CRGPU_IMAGE_TYPE_2D;
	desc.format       = format;
	desc.width        = CV_SIZE;
	desc.height       = CV_SIZE;
	desc.depth        = 1;
	desc.array_layers = 1;
	desc.mip_levels   = 1;
	desc.debug_name   = name;
	if (r->named) {
		desc.clear_value.format = format;
		if (out->depth) {
			desc.clear_value.depth_stencil.depth   = 0.5f;
			desc.clear_value.depth_stencil.stencil = CV_STENCIL;
		} else {
			desc.clear_value.color[0] = 0.2f;
			desc.clear_value.color[1] = 0.4f;
			desc.clear_value.color[2] = 0.6f;
			desc.clear_value.color[3] = 1.0f;
		}
	}
	// Every create succeeds: on D3D12 a wrong Format in the optimized clear
	// value of a typeless resource (a sampled depth image) fails it.
	if (placed) {
		CHECK(crgpu_image_create_placed(r->heap, 0, &desc, &out->image) == CR_SUCCESS);
	} else {
		CHECK(crgpu_image_create(r->device, &desc, &out->image) == CR_SUCCESS);
	}
	if (!out->image)
		return;
	// The desc comes back as given: UNKNOWN where none was named.
	crgpu_image_desc back;
	memset(&back, 0, sizeof(back));
	CHECK(crgpu_image_get_desc(out->image, &back) == CR_SUCCESS);
	CHECK(back.clear_value.format == (r->named ? format : CRGPU_FORMAT_UNKNOWN));
	out->view = make_image_view(out->image, out->depth ? CRGPU_IMAGE_ASPECT_DEPTH | (out->stencil ? CRGPU_IMAGE_ASPECT_STENCIL : 0)
	                                                    : CRGPU_IMAGE_ASPECT_COLOR);
	if (out->copy) {
		crgpu_image_get_buffer_copy_size(out->image, 0, &out->row_pitch, &out->total);
		out->readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, out->total, NULL);
	}
}

static void cv_image_destroy(cv_image *image) {
	crgpu_buffer_destroy(image->readback);
	crgpu_image_view_destroy(image->view);
	crgpu_image_destroy(image->image);
}

// The pass's clear: the whole image, every aspect, from UNDEFINED.
static void record_cv_pass(crgpu_command_list cmd, void *context) {
	const cv_image *image = (const cv_image *)context;
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.width     = CV_SIZE;
	pass.height    = CV_SIZE;
	if (image->depth) {
		crgpu_command_list_image_barrier_view(cmd, image->view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
		pass.depth_attachment.image_view       = image->view;
		pass.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_CLEAR;
		pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.clear_depth      = 0.5f;
		pass.depth_attachment.clear_stencil    = CV_STENCIL;
	} else {
		crgpu_command_list_image_barrier_view(cmd, image->view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		pass.color_attachments[0].image_view     = image->view;
		pass.color_attachments[0].load_op        = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op       = CRGPU_STORE_OP_STORE;
		pass.color_attachments[0].clear_color[0] = 0.2f;
		pass.color_attachments[0].clear_color[1] = 0.4f;
		pass.color_attachments[0].clear_color[2] = 0.6f;
		pass.color_attachments[0].clear_color[3] = 1.0f;
		pass.color_attachment_count              = 1;
	}
	crgpu_command_list_begin_rendering(cmd, &pass);
	crgpu_command_list_end_rendering(cmd);
}

// The clear call, then the copy back where the format copies.
static void record_cv_call(crgpu_command_list cmd, void *context) {
	const cv_image *image = (const cv_image *)context;
	CRGPU_IMAGE_LAYOUT layout;
	if (image->depth) {
		layout = CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
		crgpu_command_list_clear_depth_attachment(cmd, image->view, true, image->stencil, 0.5f, CV_STENCIL, CV_SIZE, CV_SIZE);
	} else {
		layout = CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		crgpu_command_list_clear_color_attachment(cmd, image->view, 0.2f, 0.4f, 0.6f, 1.0f, CV_SIZE, CV_SIZE);
	}
	if (!image->copy)
		return;
	crgpu_command_list_image_barrier_view(cmd, image->view, layout, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(image->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = CV_SIZE;
	copy.height            = CV_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, image->image, image->readback, &copy) == CR_SUCCESS);
}

// Every texel copied back is the cleared value: (51, 102, 153, 255) to
// within 2 for RGBA8, 0.5 exactly for D32_FLOAT.
static uint32_t cv_wrong_texels(const cv_image *image) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(image->readback, 0, image->total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return CV_SIZE * CV_SIZE;
	CHECK(crgpu_buffer_invalidate(image->readback, 0, image->total) == CR_SUCCESS);
	uint32_t wrong = 0;
	for (uint32_t y = 0; y < CV_SIZE; ++y)
		for (uint32_t x = 0; x < CV_SIZE; ++x) {
			const uint8_t *p = (const uint8_t *)mapped + y * image->row_pitch + x * 4;
			if (image->depth) {
				float depth;
				memcpy(&depth, p, sizeof(depth));
				wrong += depth != 0.5f;
			} else {
				const int want[4] = {51, 102, 153, 255};
				for (int i = 0; i < 4; ++i) {
					const int d = (int)p[i] - want[i];
					if (d < -2 || d > 2) {
						++wrong;
						break;
					}
				}
			}
		}
	crgpu_buffer_unmap(image->readback);
	return wrong;
}

// One image: made, cleared by the pass, cleared by the call, copied back.
static void cv_one(cv_run *r, CRGPU_FORMAT format, CRGPU_IMAGE_USAGE usage, bool placed, const char *name) {
	cv_image image;
	cv_image_make(r, &image, format, usage, placed, name);
	CHECK(image.image && image.view && (!image.copy || image.readback));
	if (image.image && image.view && (!image.copy || image.readback)) {
#if CRGPU_COMPILE_D3D12_API
		if (r->info_queue)
			cv_clear_messages(r->device);
#endif
		run_once(r->queue, r->allocator, r->cmd, record_cv_pass, &image);
#if CRGPU_COMPILE_D3D12_API
		// Through BeginRenderPass what is stored is recorded, not asserted.
		if (r->info_queue)
			r->pass_messages += cv_read_messages(r->device, name, NULL);
#endif
		run_once(r->queue, r->allocator, r->cmd, record_cv_call, &image);
#if CRGPU_COMPILE_D3D12_API
		if (r->info_queue) {
			bool no_value_text  = false;
			const uint32_t found = cv_read_messages(r->device, name, &no_value_text);
			r->mismatches += found;
			// Named: silent. None named: [820] / [821], its text not the
			// mismatch's (expected "did not pass any clear value"; Not
			// verified yet, card S117).
			if (r->named) {
				CHECK(found == 0);
			} else {
				CHECK(found > 0);
				CHECK(no_value_text);
			}
		}
#endif
		if (image.copy) {
			const uint32_t wrong = cv_wrong_texels(&image);
			if (wrong)
				fprintf(stderr, "crgpu_objects_test: clear value: %s: %u texels not the cleared value\n", name, wrong);
			CHECK(wrong == 0);
		}
	}
	cv_image_destroy(&image);
}

static void test_clear_value(crgpu_adapter adapter, bool named) {
	cv_run r;
	memset(&r, 0, sizeof(r));
	r.named  = named;
	r.device = ol_device(adapter, 0, 0);
	CHECK(r.device != NULL);
	if (!r.device)
		return;
	ol_list(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, &r.queue, &r.allocator, &r.cmd);
	r.heap = make_heap(r.device, CRGPU_HEAP_RESOURCE_CLASS_ATTACHMENT_IMAGES, "clear value attachments");
#if CRGPU_COMPILE_D3D12_API
	{
		ID3D12InfoQueue *queue = cv_info_queue(r.device);
		r.info_queue           = queue != NULL;
		if (queue)
			ID3D12InfoQueue_Release(queue);
		if (!r.info_queue)
			printf("crgpu_objects_test: clear value: no D3D12 info queue (the debug layer is off), its messages not read\n");
	}
#endif
	// D24S8, else D32S8 (Metal maps no D24S8, RADV has none), by capability.
	CRGPU_FORMAT stencil_format = CRGPU_FORMAT_UNKNOWN;
	CRGPU_FORMAT_CAPABILITIES caps = 0;
	if (crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_D24_UNORM_S8_UINT, &caps) == CR_SUCCESS &&
	    (caps & CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT))
		stencil_format = CRGPU_FORMAT_D24_UNORM_S8_UINT;
	caps = 0;
	if (!stencil_format && crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_D32_FLOAT_S8X24_UINT, &caps) == CR_SUCCESS &&
	    (caps & CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT))
		stencil_format = CRGPU_FORMAT_D32_FLOAT_S8X24_UINT;

	CHECK(r.cmd && r.heap);
	if (r.cmd && r.heap) {
		for (int placed = 0; placed < 2; ++placed) {
			cv_one(&r, CRGPU_FORMAT_R8G8B8A8_UNORM, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, placed, placed ? "clear value colour placed" : "clear value colour");
			cv_one(&r, CRGPU_FORMAT_D32_FLOAT, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, placed, placed ? "clear value depth placed" : "clear value depth");
			cv_one(&r, CRGPU_FORMAT_D32_FLOAT, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT | CRGPU_IMAGE_USAGE_SAMPLED, placed,
			       placed ? "clear value sampled depth placed" : "clear value sampled depth");
			if (stencil_format)
				cv_one(&r, stencil_format, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, placed,
				       placed ? "clear value stencil placed" : "clear value stencil");
		}
		if (!stencil_format)
			printf("crgpu_objects_test: clear value: no D24S8 or D32S8 depth attachment on this adapter, the stencil images skipped\n");
		printf("crgpu_objects_test: clear value: images %s, cleared by a pass and by the clear calls, read back\n",
		       named ? "naming the value they are cleared to" : "naming none");
		if (r.info_queue)
			printf("crgpu_objects_test: clear value: D3D12: %u [820]/[821] by the clear calls, %u by the passes\n", r.mismatches, r.pass_messages);
	}
	crgpu_heap_destroy(r.heap);
	crgpu_command_list_destroy(r.cmd);
	crgpu_command_allocator_destroy(r.allocator);
	crgpu_device_destroy(r.device);
}

// The images naming none (card S118, T2), a ctest of its own: on D3D12 the
// debug layer is expected to warn of each clear (Not verified yet, card
// S117), which the main run's warnings-fatal silence can't hold. Vulkan and
// Metal only draw.
static int provoke_clear_without_value(crgpu_adapter adapter) {
	test_clear_value(adapter, false);
	return failures ? 1 : 0;
}

// A misuse made on purpose for tests/run_validated.sh (card A11): a
// depth-writing pipeline drawn in a read-only pass, which crgpu.h leaves
// undefined (crgpu_rendering_depth_read_only_desc) until card S2's message
// callback, and Vulkan's validation layer reports. Its ctest passes only
// if the layer's log names the VUID tests/validated_expect.txt gives it.
static int provoke_depth_write_in_read_only_pass(crgpu_adapter adapter) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 4;
	desc.max_samplers       = 1;
	desc.debug_name         = "crgpu_objects_test provoke";
	crgpu_device device     = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	if (!device)
		return 1;
	crgpu_command_queue queue = NULL;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type          = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type               = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_clip_vert, "provoke vertex");
	crgpu_shader_module fragment = make_module(device, &crgpu_test_objects_clip_frag, "provoke fragment");
	ds_run r;
	memset(&r, 0, sizeof(r));
	// Depth alone, so the one message is depth's (VUID-vkCmdDraw-None-06886);
	// a stencil-writing pipeline in a read-only stencil pass is 06887.
	r.depth_only = true;
	if (queue && cmd && vertex && fragment && ds_setup(&r, device, adapter, vertex, fragment, fragment, NULL, NULL)) {
		r.which   = DS_RO_IMAGE_BARRIER;
		r.provoke = true;
		run_once(queue, allocator, cmd, record_read_only_depth, &r);
		printf("crgpu_objects_test: provoked: a depth-writing pipeline drawn in a read-only pass\n");
	}
	ds_teardown(&r);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
	return failures ? 1 : 0;
}

// A misuse made on purpose for tests/run_validated.sh (card A4): a
// pipeline of one sample drawn in a pass of four, which crgpu.h leaves
// undefined (crgpu_graphics_pipeline_multisample_desc) until card S2's
// message callback, and Vulkan's validation layer reports.
static int provoke_sample_count_mismatch(crgpu_adapter adapter) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 4;
	desc.max_samplers       = 1;
	desc.debug_name         = "crgpu_objects_test provoke samples";
	crgpu_device device     = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	if (!device)
		return 1;
	CRGPU_FORMAT_CAPABILITIES caps = 0;
	CHECK(crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_R8G8B8A8_UNORM, &caps) == CR_SUCCESS);
	if (!(caps & CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4) || !(caps & CRGPU_FORMAT_CAPABILITY_RESOLVE)) {
		printf("crgpu_objects_test: no 4x resolve on this adapter, the provoked misuse skipped\n");
		crgpu_device_destroy(device);
		return SKIPPED;
	}
	ms_run m;
	memset(&m, 0, sizeof(m));
	m.device  = device;
	m.adapter = adapter;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &m.queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &m.allocator) == CR_SUCCESS);
	if (m.allocator)
		CHECK(crgpu_command_list_create(m.allocator, &m.cmd) == CR_SUCCESS);
	m.vertex        = make_module(device, &crgpu_test_objects_clip_vert, "provoke vertex");
	m.fragment      = make_module(device, &crgpu_test_objects_clip_frag, "provoke fragment");
	m.vertex_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(ms_vertices), ms_vertices);
	m.vertices      = make_binding(m.vertex_buffer, 0, sizeof(ms_vertices));
	if (m.queue && m.cmd && m.vertex && m.fragment && m.vertices.buffer) {
		ms_draw d;
		memset(&d, 0, sizeof(d));
		d.m        = &m;
		d.samples  = 4;
		d.mismatch = true;
		ms_draw_run(&d, "provoked");
		printf("crgpu_objects_test: provoked: a pipeline of one sample drawn in a pass of four\n");
	}
	crgpu_buffer_destroy(m.vertex_buffer);
	crgpu_shader_module_destroy(m.fragment);
	crgpu_shader_module_destroy(m.vertex);
	crgpu_command_list_destroy(m.cmd);
	crgpu_command_allocator_destroy(m.allocator);
	crgpu_device_destroy(device);
	return failures ? 1 : 0;
}

// A misuse made on purpose for tests/run_validated.sh (card S110): a draw
// with no viewport set since its pass began ([which] VS_NO_VIEWPORT), or no
// scissor rectangle (VS_NO_SCISSOR), which crgpu.h leaves undefined
// (crgpu_command_list_set_viewports()) and Vulkan's validation layer reports
// at the draw. The list is recorded and dropped without a submit: a GPU
// fault is risked otherwise.
static int provoke_viewport_scissor_unset(crgpu_adapter adapter, uint32_t which) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 4;
	desc.max_samplers       = 1;
	desc.debug_name         = "crgpu_objects_test provoke viewport scissor";
	crgpu_device device     = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	if (!device)
		return 1;
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type          = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type               = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_clip_vert, "provoke vertex");
	crgpu_shader_module fragment = make_module(device, &crgpu_test_objects_clip_frag, "provoke fragment");
	vs_run r;
	memset(&r, 0, sizeof(r));
	if (cmd && vs_setup(&r, device, vertex, fragment)) {
		r.which = which;
		crgpu_command_list_begin(cmd);
		record_viewport_scissor(cmd, &r);
		crgpu_command_list_end(cmd);
		printf("crgpu_objects_test: provoked: a draw with no %s set since its pass began, recorded and not submitted\n",
		       which == VS_NO_VIEWPORT ? "viewport" : "scissor rectangle");
	}
	vs_teardown(&r);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
	return failures ? 1 : 0;
}

// ---- A lost device (card S85) -----------------------------------------------

#if CRGPU_COMPILE_METAL_API && _DEBUG
// The Metal backend's test seam (crgpumetal.h; Debug only, in no public
// header): the next command buffer committed on [device] is read as having
// ended with Metal's device-removed error. No real GPU fault can be made on
// demand. D3D12 and Vulkan have no such seam, so this is Metal's only.
void crgpumetal___testing_fail_next_commit(crgpu_device device);

#define LOST_WAIT_NS 10000000000ull // 10 s: a wait the loss must end first

// One round on a new device: a submission lost through the seam, then a
// wait for a value nothing will signal, which the loss ends (all of the
// fences or any of them); every later submission and wait refused; the
// device destroyed and another made on the adapter, which works.
static void lost_round(crgpu_adapter adapter, bool wait_all) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count = 1;
	desc.debug_name         = "crgpu_objects_test lost";
	crgpu_device device   = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	if (!device)
		return;
	crgpu_command_queue queue = NULL;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type            = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                 = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	crgpu_fence fences[2] = {NULL, NULL};
	CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 0, &fences[0]) == CR_SUCCESS);
	CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 0, &fences[1]) == CR_SUCCESS);
	if (queue && cmd && fences[0] && fences[1]) {
		crgpu_command_list_begin(cmd);
		crgpu_command_list_end(cmd);
		crgpu_submit_desc submit;
		memset(&submit, 0, sizeof(submit));
		submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
		submit.cmd_lists          = &cmd;
		submit.cmd_list_count     = 1;
		submit.signal_fence       = fences[0];
		submit.signal_fence_value = 1;
		crgpumetal___testing_fail_next_commit(device);
		CHECK(crgpu_command_queue_submit(queue, &submit) == CR_SUCCESS);
		// Values nothing will signal: only the loss ends the wait.
		const uint64_t never[2] = {2, 1};
		const uint64_t started  = crperf_get_monotonic_time_ns();
		const CR_RESULT waited  = crgpu_fence_wait(device, fences, never, 2, wait_all, LOST_WAIT_NS);
		const uint64_t took     = crperf_get_monotonic_time_ns() - started;
		if (waited != CR_RESULT_GPU_DEVICE_LOST)
			fprintf(stderr, "  a wait (%s) on a lost device returned %s after %.3f s\n", wait_all ? "all" : "any", cr_result_str(waited),
			        (double)took / 1e9);
		CHECK(waited == CR_RESULT_GPU_DEVICE_LOST);
		CHECK(took < LOST_WAIT_NS);
		// Lost for good: every submission and wait after it, a wait for a
		// value already reached and one that only checks included.
		const uint64_t reached[1] = {0};
		CHECK(crgpu_fence_wait(device, fences, reached, 1, true, UINT64_MAX) == CR_RESULT_GPU_DEVICE_LOST);
		CHECK(crgpu_fence_wait(device, fences, never, 2, false, 0) == CR_RESULT_GPU_DEVICE_LOST);
		// Only once the device is known lost: a submission accepted again
		// would commit the list's buffer twice.
		if (waited == CR_RESULT_GPU_DEVICE_LOST) {
			CHECK(crgpu_command_queue_submit(queue, &submit) == CR_RESULT_GPU_DEVICE_LOST);
			CHECK(crgpu_command_queue_submit_lists(queue, &cmd, 1) == CR_RESULT_GPU_DEVICE_LOST);
		}
		// Argument checks still come first.
		CHECK(crgpu_command_queue_submit_lists(queue, NULL, 1) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
		CHECK(crgpu_fence_wait(device, fences, NULL, 1, true, 0) == CR_RESULT_NULL_OBJECT);
		printf("crgpu_objects_test: a lost device: a wait (%s) for a value never signaled ended after %.1f ms, every later call refused\n",
		       wait_all ? "all" : "any", (double)took / 1e6);
	}
	crgpu_fence_destroy(fences[1]);
	crgpu_fence_destroy(fences[0]);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);

	// The way back (crgpu_device_destroy): a device made again on the
	// adapter submits and waits.
	device = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	if (!device)
		return;
	queue = NULL;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &queue) == CR_SUCCESS);
	allocator = NULL;
	cmd       = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	crgpu_fence fence = NULL;
	CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 0, &fence) == CR_SUCCESS);
	if (queue && cmd && fence) {
		crgpu_command_list_begin(cmd);
		crgpu_command_list_end(cmd);
		crgpu_submit_desc submit;
		memset(&submit, 0, sizeof(submit));
		submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
		submit.cmd_lists          = &cmd;
		submit.cmd_list_count     = 1;
		submit.signal_fence       = fence;
		submit.signal_fence_value = 1;
		CHECK(crgpu_command_queue_submit(queue, &submit) == CR_SUCCESS);
		const uint64_t one[1] = {1};
		CHECK(crgpu_fence_wait(device, &fence, one, 1, wait_all, LOST_WAIT_NS) == CR_SUCCESS);
	}
	crgpu_fence_destroy(fence);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
}

static void test_lost_device(crgpu_adapter adapter) {
	lost_round(adapter, true);
	lost_round(adapter, false);
}
#endif

// Card A3's dynamic uniform offsets, below.
static void test_dynamic_offsets(crgpu_adapter adapter, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                                 crgpu_command_list cmd);
// Card S96's buffer ranges, below.
static void test_buffer_ranges(crgpu_adapter adapter, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                               crgpu_command_list cmd);

static void test_drawing(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.required_features  = supported & (CRGPU_FEATURE_PASS_TIMESTAMPS | CRGPU_FEATURE_DEPTH_BOUNDS_TEST | CRGPU_FEATURE_MESH_SHADING |
                                          CRGPU_FEATURE_MULTI_DRAW_INDIRECT);
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 16;
	desc.max_samplers       = 4;
	desc.debug_name         = "crgpu_objects_test drawing";
	crgpu_device device   = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	if (!device)
		return;
	CHECK(crgpu_device_get_features(device) == desc.required_features);
	crgpu_command_queue queue = NULL;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type            = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                 = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	if (queue && cmd) {
		test_draw_frame(device, queue, allocator, cmd);
		test_compute(device, queue, allocator, cmd);
		test_attachment_first_use(device, queue, allocator, cmd);
		test_set_bindings(device, queue, allocator, cmd);
		test_clip_depth(device, queue, allocator, cmd);
		test_viewport_scissor(device, queue, allocator, cmd);
		test_depth_stencil(adapter, device, queue, allocator, cmd);
		test_dynamic_offsets(adapter, device, queue, allocator, cmd);
		test_buffer_ranges(adapter, device, queue, allocator, cmd);
		test_multisample(adapter, device, queue, allocator, cmd);
	}
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
}

// ---- Dynamic uniform offsets (card A3) --------------------------------------

// One upload buffer of DYN_SLOTS slots, `stride` apart (the adapter's
// uniform offset alignment, at least 32), slot k holding uint4(100 + k, ...)
// for the compute shader and a rectangle and colour for the draws.
#define DYN_SLOTS 8u
#define DYN_SIZE 16u
#define DYN_DISPATCHES 4u

typedef struct dyn_run {
	crgpu_compute_pipeline compute;
	crgpu_graphics_pipeline graphics;
	crgpu_descriptor_set sets[2];  // the compute pipeline's set 0 and 1
	crgpu_descriptor_set draw_set; // the draws' set 0
	crgpu_buffer uniform, output, readback, pixels;
	crgpu_descriptor_set fresh; // a set of set 0's layout never written
	uint32_t alignment;
	crgpu_image target;
	crgpu_image_view target_view;
	uint64_t row_pitch;
	uint32_t stride;
} dyn_run;

static crgpu_descriptor_set_layout dyn_layout(crgpu_device device, const uint32_t *bindings, const CRGPU_DESCRIPTOR_TYPE *types,
                                              const uint32_t *counts, uint32_t n, CRGPU_SHADER_STAGE stages, CR_RESULT want) {
	crgpu_descriptor_set_layout_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	for (uint32_t i = 0; i < n; ++i) {
		desc.bindings[i].binding         = bindings[i];
		desc.bindings[i].descriptor_type = types[i];
		desc.bindings[i].count           = counts ? counts[i] : 1;
		desc.bindings[i].stage_flags     = stages;
	}
	desc.binding_count                 = n;
	crgpu_descriptor_set_layout layout = NULL;
	const CR_RESULT sr                 = crgpu_descriptor_set_layout_create(device, &desc, &layout);
	if (sr != want)
		fprintf(stderr, "  layout of %u bindings: %s, expected %s\n", n, cr_result_str(sr), cr_result_str(want));
	CHECK(sr == want);
	CHECK((sr == CR_SUCCESS) == (layout != NULL));
	return layout;
}

// [n] dynamic uniform buffers at bindings 0 to n - 1.
static crgpu_descriptor_set_layout dyn_layout_of(crgpu_device device, uint32_t n, CR_RESULT want) {
	uint32_t bindings[CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
	CRGPU_DESCRIPTOR_TYPE types[CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
	for (uint32_t i = 0; i < n; ++i) {
		bindings[i] = i;
		types[i]    = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
	}
	return dyn_layout(device, bindings, types, NULL, n, CRGPU_SHADER_STAGE_COMPUTE, want);
}

static void dyn_write(crgpu_device device, crgpu_descriptor_set set, uint32_t binding, CRGPU_DESCRIPTOR_TYPE type, crgpu_buffer buffer,
                      uint64_t offset, uint64_t range, uint32_t count) {
	crgpu_descriptor_buffer_info info[2] = {{buffer, offset, range}, {buffer, offset, range}};
	crgpu_write_descriptor_set write;
	memset(&write, 0, sizeof(write));
	write.base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
	write.dst_set          = set;
	write.dst_binding      = binding;
	write.descriptor_count = count;
	write.descriptor_type  = type;
	write.buffer_info      = info;
	crgpu_device_update_descriptor_sets(device, &write, 1);
}

static void dyn_buffer_barrier(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier barrier;
	memset(&barrier, 0, sizeof(barrier));
	barrier.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	barrier.buffer       = buffer;
	barrier.state_before = before;
	barrier.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &barrier, 1, NULL, 0);
}

// Four dispatches, each writing what it read into its slot of the output:
// both sets with offsets (twice), set 1 alone at first_set 1 (set 0's kept),
// and a bind without offsets, which records nothing (the last offsets kept).
static void record_dynamic_compute(crgpu_command_list cmd, void *context) {
	dyn_run *r       = (dyn_run *)context;
	const uint32_t s = r->stride;
	dyn_buffer_barrier(cmd, r->output, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_bind_compute_pipeline(cmd, r->compute);
	// Set 0's offsets in binding order (1, then 3), whatever its layout's
	// order (3, 0, 1); then set 1's.
	const uint32_t first[3]  = {0, 2 * s, 3 * s};
	const uint32_t second[3] = {s, 0, 5 * s};
	const uint32_t third[1]  = {7 * s};
	for (uint32_t d = 0; d < DYN_DISPATCHES; ++d) {
		if (d == 0)
			CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, r->compute, 0, r->sets, 2, first, 3) == CR_SUCCESS);
		else if (d == 1)
			CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, r->compute, 0, r->sets, 2, second, 3) == CR_SUCCESS);
		else if (d == 2)
			CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, r->compute, 1, &r->sets[1], 1, third, 1) == CR_SUCCESS);
		else
			crgpu_command_list_bind_compute_descriptor_sets(cmd, r->compute, 0, r->sets, 2);
		crgpu_command_list_push_compute_constants(cmd, r->compute, 0, sizeof(d), &d);
		crgpu_command_list_dispatch(cmd, 1, 1, 1);
		dyn_buffer_barrier(cmd, r->output, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	}
	dyn_buffer_barrier(cmd, r->output, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_copy_buffer(cmd, r->output, r->readback, 0, 0, DYN_DISPATCHES * DYN_SIZE);
}

// Two draws of one pipeline and one set, each a rectangle in its own colour
// from its own slot: the left half red, the right half green.
#define DYN_WIDTH 16u
#define DYN_HEIGHT 8u
static void record_dynamic_draws(crgpu_command_list cmd, void *context) {
	dyn_run *r = (dyn_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = r->target_view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count          = 1;
	pass.width                           = DYN_WIDTH;
	pass.height                          = DYN_HEIGHT;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)DYN_WIDTH, (float)DYN_HEIGHT, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)DYN_WIDTH, (float)DYN_HEIGHT};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->graphics);
	for (uint32_t i = 0; i < 2; ++i) {
		const uint32_t offset = i * r->stride;
		CHECK(crgpu_command_list_bind_graphics_descriptor_sets_dynamic(cmd, r->graphics, 0, &r->draw_set, 1, &offset, 1) == CR_SUCCESS);
		crgpu_command_list_draw(cmd, 6, 0);
	}
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = DYN_WIDTH;
	copy.height            = DYN_HEIGHT;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->pixels, &copy) == CR_SUCCESS);
}

// Each bind refusal, in the contract's order, on the list being recorded;
// a refusal records nothing (the layer would report a bind without its
// offsets, and the list is ended and never submitted).
static void record_dynamic_refusals(crgpu_command_list cmd, void *context) {
	dyn_run *r                   = (dyn_run *)context;
	const uint32_t s             = r->stride;
	const uint32_t zero[4]       = {0, 0, 0, 0};
	crgpu_descriptor_set null2[2] = {r->sets[0], NULL};
	crgpu_compute_pipeline p     = r->compute;
	// crgpu.h: sets are bound after their pipeline (D3D12 sets a table only
	// under the root signature the pipeline's bind set, [708]).
	crgpu_command_list_bind_compute_pipeline(cmd, p);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(NULL, p, 0, r->sets, 2, zero, 3) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, NULL, 0, r->sets, 2, zero, 3) == CR_RESULT_GPU_INVALID_COMPUTE_PIPELINE);
	CHECK(crgpu_command_list_bind_graphics_descriptor_sets_dynamic(cmd, NULL, 0, &r->draw_set, 1, zero, 1) ==
	      CR_RESULT_GPU_INVALID_GRAPHICS_PIPELINE);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, NULL, 2, zero, 3) == CR_RESULT_GPU_INVALID_DESCRIPTOR_SET);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 0, zero, 3) == CR_RESULT_ZERO_SIZE);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 3, r->sets, 2, zero, 3) ==
	      CR_RESULT_GPU_TOO_MANY_DESCRIPTOR_SET_LAYOUTS);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, null2, 2, zero, 3) == CR_RESULT_GPU_INVALID_DESCRIPTOR_SET);
	// Too few, too many, and none given for three.
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, zero, 2) == CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, zero, 4) == CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, NULL, 3) == CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, &r->sets[1], 1, zero, 0) == CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT);
	// The buffer is DYN_SLOTS slots. Set 0's binding 1 has base offset s
	// and range DYN_SIZE, so its last offset in range leaves DYN_SIZE bytes
	// at the end; one alignment more runs past it.
	const uint32_t last = ((DYN_SLOTS - 1) * s - DYN_SIZE) / r->alignment * r->alignment;
	const uint32_t fits[3] = {last, 0, 0};
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, fits, 3) == CR_SUCCESS);
	const uint32_t past[3] = {last + r->alignment, 0, 0};
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, past, 3) == CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE);
	// Set 1's binding, last in the order, past its end alone.
	const uint32_t past_last[3] = {0, 0, DYN_SLOTS * s};
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, past_last, 3) == CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE);
	// Misaligned by half the reported alignment (never a constant); an
	// alignment of 1 has no misaligned offset.
	if (r->alignment > 1) {
		const uint32_t half = r->alignment / 2;
		const uint32_t misaligned[3] = {0, half, 0};
		CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, misaligned, 3) ==
		      CR_RESULT_GPU_DYNAMIC_OFFSET_ALIGNMENT);
		// The offsets in order: a misaligned one after one past the end is
		// the range's, and one before it the alignment's.
		const uint32_t range_first[3] = {last + r->alignment, half, 0};
		CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, range_first, 3) ==
		      CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE);
		const uint32_t alignment_first[3] = {half, 0, DYN_SLOTS * s};
		CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, r->sets, 2, alignment_first, 3) ==
		      CR_RESULT_GPU_DYNAMIC_OFFSET_ALIGNMENT);
	}
	// A set whose dynamic bindings were never written.
	crgpu_descriptor_set unwritten[2] = {r->fresh, r->sets[1]};
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, p, 0, unwritten, 2, zero, 3) == CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE);
}

// Each write refusal leaves the binding as it was, which the bind then
// shows: still unwritten (a range refusal), until a good write.
static void dyn_write_refusals(dyn_run *r, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                               crgpu_command_list cmd) {
	const uint32_t s = r->stride;
	(void)queue;
	// [fresh]'s bindings: 3 (dynamic), 0 (storage), 1 (dynamic).
	dyn_write(device, r->fresh, 1, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r->uniform, 0, 0, 1);                      // range 0
	dyn_write(device, r->fresh, 1, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r->uniform, 0, DYN_SIZE, 2);               // two
	dyn_write(device, r->fresh, 1, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, NULL, 0, DYN_SIZE, 1);                     // no buffer
	dyn_write(device, r->fresh, 1, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r->uniform, DYN_SLOTS * s, DYN_SIZE, 1);   // past the end
	if (r->alignment > 1)
		dyn_write(device, r->fresh, 1, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r->uniform, r->alignment / 2, DYN_SIZE, 1);
	dyn_write(device, r->fresh, 3, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r->uniform, 0, DYN_SIZE, 1);
	const uint32_t zero[3] = {0, 0, 0};
	crgpu_descriptor_set both[2] = {r->fresh, r->sets[1]};
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
	crgpu_command_list_begin(cmd);
	crgpu_command_list_bind_compute_pipeline(cmd, r->compute);
	// Binding 1 still unwritten after each refused write.
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, r->compute, 0, both, 2, zero, 3) == CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE);
	dyn_write(device, r->fresh, 1, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r->uniform, (DYN_SLOTS - 1) * s, DYN_SIZE, 1);
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, r->compute, 0, both, 2, zero, 3) == CR_SUCCESS);
	const uint32_t one[3] = {s, 0, 0};
	CHECK(crgpu_command_list_bind_compute_descriptor_sets_dynamic(cmd, r->compute, 0, both, 2, one, 3) == CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE);
	crgpu_command_list_end(cmd);
}

// Layout and pipeline refusals: a dynamic array, more than the adapter's
// most in a layout and across a pipeline's layouts.
static void dyn_layout_refusals(crgpu_device device, crgpu_shader_module module, crgpu_shader_module vertex, crgpu_shader_module fragment,
                                uint32_t max) {
	const uint32_t bindings[2]           = {0, 1};
	const uint32_t two_one[2]            = {2, 1};
	const uint32_t one_one[2]            = {1, 1};
	const CRGPU_DESCRIPTOR_TYPE dyn_bad[2] = {CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 99};
	const CRGPU_DESCRIPTOR_TYPE bad_dyn[2] = {99, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC};
	const uint32_t one_two[2]            = {1, 2};
	// The bindings in order, each for its type and then its count.
	dyn_layout(device, bindings, dyn_bad, two_one, 2, CRGPU_SHADER_STAGE_COMPUTE, CR_RESULT_GPU_DYNAMIC_UNIFORM_BUFFER_ARRAY);
	dyn_layout(device, bindings, bad_dyn, one_two, 2, CRGPU_SHADER_STAGE_COMPUTE, CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE);
	const uint32_t zero_one[2] = {0, 1};
	const CRGPU_DESCRIPTOR_TYPE dyn_dyn[2] = {CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC};
	dyn_layout(device, bindings, dyn_dyn, zero_one, 2, CRGPU_SHADER_STAGE_COMPUTE, CR_RESULT_GPU_DYNAMIC_UNIFORM_BUFFER_ARRAY);
	crgpu_descriptor_set_layout_destroy(dyn_layout(device, bindings, dyn_dyn, one_one, 2, CRGPU_SHADER_STAGE_COMPUTE, CR_SUCCESS));
	// One layout over the most: only where the most is below a set's
	// bindings (16).
	if (max < CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET) {
		dyn_layout_of(device, max + 1, CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS);
	} else {
		printf("crgpu_objects_test: a layout can't hold more than the adapter's %u dynamic uniform buffers (16 bindings a set)\n", max);
	}
	crgpu_descriptor_set_layout_destroy(dyn_layout_of(device, max < CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET ? max : CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET,
	                                                  CR_SUCCESS));
	// Across a pipeline's layouts: two that are one over together (fewer
	// are taken by the pipelines below, which have three and one).
	const uint32_t half_up   = (max + 2) / 2;
	const uint32_t half_down = max + 1 - half_up;
	if (half_up <= CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET && module) {
		crgpu_descriptor_set_layout a = dyn_layout_of(device, half_up, CR_SUCCESS);
		crgpu_descriptor_set_layout b = dyn_layout_of(device, half_down, CR_SUCCESS);
		crgpu_compute_pipeline_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type                   = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
		desc.compute_module              = module;
		desc.descriptor_set_layouts[0]   = a;
		desc.descriptor_set_layouts[1]   = b;
		desc.descriptor_set_layout_count = 2;
		crgpu_compute_pipeline pipeline  = NULL;
		CHECK(crgpu_compute_pipeline_create(device, &desc, &pipeline) == CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS);
		CHECK(pipeline == NULL);
		if (vertex && fragment) {
			crgpu_graphics_pipeline_desc gdesc;
			memset(&gdesc, 0, sizeof(gdesc));
			gdesc.base.type                   = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
			gdesc.vertex_module               = vertex;
			gdesc.fragment_module             = fragment;
			gdesc.primitive_topology          = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
			gdesc.cull_mode                   = CRGPU_CULL_MODE_NONE;
			gdesc.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
			gdesc.color_attachment_count      = 1;
			gdesc.descriptor_set_layouts[0]   = a;
			gdesc.descriptor_set_layouts[1]   = b;
			gdesc.descriptor_set_layout_count = 2;
			crgpu_graphics_pipeline graphics  = NULL;
			CHECK(crgpu_graphics_pipeline_create(device, &gdesc, &graphics) == CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS);
			CHECK(graphics == NULL);
		}
		crgpu_descriptor_set_layout_destroy(a);
		crgpu_descriptor_set_layout_destroy(b);
	}
}

static void test_dynamic_offsets(crgpu_adapter adapter, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                                 crgpu_command_list cmd) {
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	CHECK(properties.max_dynamic_uniform_buffers >= 8);
	printf("crgpu_objects_test: dynamic uniform buffers: at most %u a pipeline, offsets a multiple of %u\n",
	       properties.max_dynamic_uniform_buffers, properties.uniform_buffer_offset_alignment);
	dyn_run r;
	memset(&r, 0, sizeof(r));
	r.alignment = properties.uniform_buffer_offset_alignment;
	r.stride    = r.alignment < 32 ? 32 : r.alignment;
	crgpu_shader_module module   = make_module(device, &crgpu_test_objects_dynamic_comp, "dynamic");
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_dynamic_vert, "dynamic vertex");
	crgpu_shader_module fragment = make_module(device, &crgpu_test_objects_dynamic_frag, "dynamic fragment");
	dyn_layout_refusals(device, module, vertex, fragment, properties.max_dynamic_uniform_buffers);

	// Set 0 lists its bindings out of order: 3 (dynamic), 0 (the output), 1
	// (dynamic). Set 1 is one dynamic binding.
	const uint32_t bindings0[3]                = {3, 0, 1};
	const CRGPU_DESCRIPTOR_TYPE types0[3]      = {CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER,
	                                              CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC};
	crgpu_descriptor_set_layout layout0        = dyn_layout(device, bindings0, types0, NULL, 3, CRGPU_SHADER_STAGE_COMPUTE, CR_SUCCESS);
	crgpu_descriptor_set_layout layout1        = dyn_layout_of(device, 1, CR_SUCCESS);
	const uint32_t draw_binding[1]             = {0};
	const CRGPU_DESCRIPTOR_TYPE draw_type[1]   = {CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC};
	crgpu_descriptor_set_layout draw_layout    = dyn_layout(device, draw_binding, draw_type, NULL, 1,
	                                                        CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT, CR_SUCCESS);
	if (module && layout0 && layout1) {
		crgpu_compute_pipeline_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type                           = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
		desc.compute_module                      = module;
		desc.descriptor_set_layouts[0]           = layout0;
		desc.descriptor_set_layouts[1]           = layout1;
		desc.descriptor_set_layout_count         = 2;
		desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_COMPUTE;
		desc.push_constant_ranges[0].size        = sizeof(uint32_t);
		desc.push_constant_range_count           = 1;
		desc.debug_name                          = "dynamic";
		CHECK(crgpu_compute_pipeline_create(device, &desc, &r.compute) == CR_SUCCESS);
	}
	if (vertex && fragment && draw_layout) {
		crgpu_graphics_pipeline_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type                   = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
		desc.vertex_module               = vertex;
		desc.fragment_module             = fragment;
		desc.primitive_topology          = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
		desc.cull_mode                   = CRGPU_CULL_MODE_NONE;
		desc.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
		desc.color_attachment_count      = 1;
		desc.descriptor_set_layouts[0]   = draw_layout;
		desc.descriptor_set_layout_count = 1;
		desc.debug_name                  = "dynamic draws";
		CHECK(crgpu_graphics_pipeline_create(device, &desc, &r.graphics) == CR_SUCCESS);
	}

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 4;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
	pool_desc.pool_sizes[0].count           = 6;
	pool_desc.pool_sizes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[1].count           = 2;
	pool_desc.pool_size_count               = 2;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	if (pool && layout0 && layout1 && draw_layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type          = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool               = pool;
		set_desc.set_layouts[0]     = layout0;
		set_desc.set_layouts[1]     = layout1;
		set_desc.set_layouts[2]     = draw_layout;
		set_desc.set_layouts[3]     = layout0;
		set_desc.set_count          = 4;
		crgpu_descriptor_set sets[4] = {NULL, NULL, NULL, NULL};
		CHECK(crgpu_descriptor_set_create(device, &set_desc, sets) == CR_SUCCESS);
		r.sets[0]  = sets[0];
		r.sets[1]  = sets[1];
		r.draw_set = sets[2];
		r.fresh    = sets[3];
	}

	// Slot k: uint4(100 + k, ...) for the compute shader; slots 0 and 1 are
	// also the draws' rectangles and colours (a float4 rect, a float4 colour),
	// which the compute dispatches never read past their first uint.
	const uint64_t size = (uint64_t)DYN_SLOTS * r.stride;
	uint8_t contents[DYN_SLOTS * 256];
	memset(contents, 0, sizeof(contents));
	for (uint32_t k = 0; k < DYN_SLOTS; ++k) {
		const uint32_t v[4] = {100 + k, 200 + k, 300 + k, 400 + k};
		memcpy(contents + (size_t)k * r.stride, v, sizeof(v));
	}
	uint8_t draws[2 * 256];
	memset(draws, 0, sizeof(draws));
	const float left[8]  = {-1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f};
	const float right[8] = {0.0f, -1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f};
	memcpy(draws, left, sizeof(left));
	memcpy(draws + r.stride, right, sizeof(right));
	if (r.stride <= 256) {
		r.uniform                = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_UNIFORM, size, contents);
		crgpu_buffer draw_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_UNIFORM, 2 * (uint64_t)r.stride, draws);
		r.output   = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC,
		                         DYN_DISPATCHES * DYN_SIZE, NULL);
		r.readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, DYN_DISPATCHES * DYN_SIZE, NULL);
		r.target   = make_image(device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM,
		                        DYN_WIDTH, DYN_HEIGHT, "dynamic target");
		r.target_view = make_image_view(r.target, CRGPU_IMAGE_ASPECT_COLOR);
		uint64_t total = 0;
		if (r.target)
			crgpu_image_get_buffer_copy_size(r.target, 0, &r.row_pitch, &total);
		r.pixels = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total ? total : 4, NULL);

		if (r.compute && r.sets[0] && r.sets[1] && r.uniform && r.output && r.readback) {
			// Binding 1's base offset is a slot in, so its reads are one slot
			// past its offsets; 3's and set 1's start at 0.
			dyn_write(device, r.sets[0], 1, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r.uniform, r.stride, DYN_SIZE, 1);
			dyn_write(device, r.sets[0], 3, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r.uniform, 0, DYN_SIZE, 1);
			dyn_write(device, r.sets[0], 0, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, r.output, 0, DYN_DISPATCHES * DYN_SIZE, 1);
			dyn_write(device, r.sets[1], 0, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, r.uniform, 0, DYN_SIZE, 1);
			run_once(queue, allocator, cmd, record_dynamic_compute, &r);
			void *mapped = NULL;
			CHECK(crgpu_buffer_map(r.readback, 0, DYN_DISPATCHES * DYN_SIZE, &mapped) == CR_SUCCESS);
			if (mapped) {
				CHECK(crgpu_buffer_invalidate(r.readback, 0, DYN_DISPATCHES * DYN_SIZE) == CR_SUCCESS);
				const uint32_t *out = (const uint32_t *)mapped;
				// (a, b, c) each dispatch read: a = slot 1 + its offset's.
				const uint32_t want[DYN_DISPATCHES][3] = {{101, 102, 103}, {102, 100, 105}, {102, 100, 107}, {102, 100, 107}};
				for (uint32_t d = 0; d < DYN_DISPATCHES; ++d) {
					const bool right_values = out[d * 4] == want[d][0] && out[d * 4 + 1] == want[d][1] && out[d * 4 + 2] == want[d][2] &&
					                          out[d * 4 + 3] == 0xD1u;
					if (!right_values)
						fprintf(stderr, "  dispatch %u read (%u, %u, %u, %#x), expected (%u, %u, %u, 0xd1)\n", d, out[d * 4], out[d * 4 + 1],
						        out[d * 4 + 2], out[d * 4 + 3], want[d][0], want[d][1], want[d][2]);
					CHECK(right_values);
				}
				printf("crgpu_objects_test: four dispatches read their dynamic offsets (%u, %u, %u / %u, %u, %u / %u, %u, %u / %u, %u, %u)\n",
				       out[0], out[1], out[2], out[4], out[5], out[6], out[8], out[9], out[10], out[12], out[13], out[14]);
				crgpu_buffer_unmap(r.readback);
			}
			CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
			crgpu_command_list_begin(cmd);
			record_dynamic_refusals(cmd, &r);
			crgpu_command_list_end(cmd);
			if (r.fresh)
				dyn_write_refusals(&r, device, queue, allocator, cmd);
		}
		if (r.graphics && r.draw_set && draw_buffer && r.target_view && r.pixels) {
			dyn_write(device, r.draw_set, 0, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, draw_buffer, 0, 32, 1);
			run_once(queue, allocator, cmd, record_dynamic_draws, &r);
			void *mapped = NULL;
			CHECK(crgpu_buffer_map(r.pixels, 0, total, &mapped) == CR_SUCCESS);
			if (mapped) {
				CHECK(crgpu_buffer_invalidate(r.pixels, 0, total) == CR_SUCCESS);
				const uint8_t *p = (const uint8_t *)mapped;
				CHECK(pixel_is(p, (uint32_t)r.row_pitch, 3, 4, 255, 0, 0, 255));
				CHECK(pixel_is(p, (uint32_t)r.row_pitch, 12, 4, 0, 255, 0, 255));
				printf("crgpu_objects_test: two draws, one set, each its own offset: left (%u, %u, %u), right (%u, %u, %u)\n", p[4 * r.row_pitch + 12],
				       p[4 * r.row_pitch + 13], p[4 * r.row_pitch + 14], p[4 * r.row_pitch + 48], p[4 * r.row_pitch + 49], p[4 * r.row_pitch + 50]);
				crgpu_buffer_unmap(r.pixels);
			}
		}
		crgpu_buffer_destroy(draw_buffer);
	} else {
		printf("crgpu_objects_test: a uniform offset alignment of %u is past the test's slots: not run\n", r.alignment);
	}
	crgpu_buffer_destroy(r.pixels);
	crgpu_image_view_destroy(r.target_view);
	crgpu_image_destroy(r.target);
	crgpu_buffer_destroy(r.readback);
	crgpu_buffer_destroy(r.output);
	crgpu_buffer_destroy(r.uniform);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_graphics_pipeline_destroy(r.graphics);
	crgpu_compute_pipeline_destroy(r.compute);
	crgpu_descriptor_set_layout_destroy(draw_layout);
	crgpu_descriptor_set_layout_destroy(layout1);
	crgpu_descriptor_set_layout_destroy(layout0);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
	crgpu_shader_module_destroy(module);
}

// ---- A uniform or storage write's range (card S96) ---------------------------

// The most bytes the cases taken at a limit allocate (the limit itself
// where it is smaller), and the largest buffer made to pass a limit by one
// alignment step: past it the case is skipped and said so.
#define RANGE_AT_LIMIT_MOST ((uint64_t)1 << 20)
#define RANGE_OVER_MOST ((uint64_t)256 << 20)
// objects_range_comp's uniform buffer at binding 1: 4096 uint4.
#define RANGE_BIG_BYTES 65536u
#define RANGE_SLOT_BYTES 48u

typedef struct range_run {
	crgpu_compute_pipeline pipeline;
	crgpu_descriptor_set set;
	crgpu_buffer output, readback;
	crgpu_buffer storage; // the buffer bound at 2, moved to UNORDERED_ACCESS
	uint32_t push[3];     // slot 0, the element read at 1, the byte read at 2
	crgpu_buffer copy_src, copy_dst;
	uint64_t copy_size;
} range_run;

// Each 16-byte element i of a buffer of [tag] holds (tag, i, 0xC0DE, 0).
static uint8_t *range_tagged(uint64_t size, uint32_t tag) {
	uint8_t *bytes = (uint8_t *)malloc((size_t)size);
	if (!bytes)
		return NULL;
	memset(bytes, 0, (size_t)size);
	for (uint64_t i = 0; i + 16 <= size; i += 16) {
		const uint32_t v[4] = {tag, (uint32_t)(i / 16), 0xC0DEu, 0};
		memcpy(bytes + i, v, sizeof(v));
	}
	return bytes;
}

static crgpu_buffer range_uniform(crgpu_device device, uint64_t size, uint32_t tag) {
	uint8_t *bytes      = tag ? range_tagged(size, tag) : NULL;
	crgpu_buffer buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_UNIFORM, size, bytes);
	free(bytes);
	return buffer;
}

static void record_range_copy(crgpu_command_list cmd, void *context) {
	range_run *r = (range_run *)context;
	dyn_buffer_barrier(cmd, r->copy_dst, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	crgpu_command_list_copy_buffer(cmd, r->copy_src, r->copy_dst, 0, 0, r->copy_size);
}

// A storage buffer of the device's memory, tagged by a copy when [tag] isn't 0.
static crgpu_buffer range_storage(range_run *r, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                                  crgpu_command_list cmd, uint64_t size, uint32_t tag) {
	crgpu_buffer buffer = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_DST, size, NULL);
	if (!buffer || !tag)
		return buffer;
	uint8_t *bytes   = range_tagged(size, tag);
	crgpu_buffer src = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, size, bytes);
	free(bytes);
	if (src) {
		r->copy_src  = src;
		r->copy_dst  = buffer;
		r->copy_size = size;
		run_once(queue, allocator, cmd, record_range_copy, r);
		crgpu_buffer_destroy(src);
	}
	return buffer;
}

static void record_range(crgpu_command_list cmd, void *context) {
	range_run *r = (range_run *)context;
	dyn_buffer_barrier(cmd, r->output, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	dyn_buffer_barrier(cmd, r->storage, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_bind_compute_pipeline(cmd, r->pipeline);
	crgpu_command_list_bind_compute_descriptor_sets(cmd, r->pipeline, 0, &r->set, 1);
	crgpu_command_list_push_compute_constants(cmd, r->pipeline, 0, sizeof(r->push), r->push);
	CHECK(crgpu_command_list_dispatch(cmd, 1, 1, 1) == CR_SUCCESS);
	dyn_buffer_barrier(cmd, r->output, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_copy_buffer(cmd, r->output, r->readback, 0, 0, RANGE_SLOT_BYTES);
}

// One dispatch reading [big_index] at 1 and [storage_byte] at 2 (bound to
// [storage]), each binding's (tag, element) compared with the three wanted.
static void range_expect(range_run *r, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd,
                         crgpu_buffer storage, uint32_t big_index, uint32_t storage_byte, const uint32_t want[3][2], const char *what) {
	r->storage = storage;
	r->push[0] = 0;
	r->push[1] = big_index;
	r->push[2] = storage_byte;
	run_once(queue, allocator, cmd, record_range, r);
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->readback, 0, RANGE_SLOT_BYTES, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	CHECK(crgpu_buffer_invalidate(r->readback, 0, RANGE_SLOT_BYTES) == CR_SUCCESS);
	const uint32_t *out = (const uint32_t *)mapped;
	static const char *const names[3] = {"uniform at 1", "storage at 2", "uniform at 3"};
	for (uint32_t k = 0; k < 3; ++k) {
		const bool right = out[k * 4] == want[k][0] && out[k * 4 + 1] == want[k][1] && out[k * 4 + 2] == 0xC0DEu;
		if (!right)
			fprintf(stderr, "  buffer ranges, %s: the %s read (%u, %u), expected (%u, %u)\n", what, names[k], out[k * 4], out[k * 4 + 1],
			        want[k][0], want[k][1]);
		CHECK(right);
	}
	crgpu_buffer_unmap(r->readback);
}

// Each write refused leaves its binding as it was, which a dispatch then
// reads; each taken is read at its window's last 16 bytes where the shader
// reaches them. The tags: 1 the uniform buffer at the limit, 2 the 64 KiB
// one, 3 the storage buffer at the limit, 4 the 64 KiB one, 5 the small
// uniform, 6 the uniform the rounding takes, 7 the one it refuses.
static void test_buffer_ranges(crgpu_adapter adapter, crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator,
                               crgpu_command_list cmd) {
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	const uint64_t max_u = properties.max_uniform_buffer_range;
	const uint64_t max_s = properties.max_storage_buffer_range;
	const uint64_t a     = properties.uniform_buffer_offset_alignment;
	const uint64_t sa    = properties.storage_buffer_offset_alignment;
	printf("crgpu_objects_test: buffer ranges: uniform at most %llu, storage at most %llu, alignments %llu and %llu\n", (unsigned long long)max_u,
	       (unsigned long long)max_s, (unsigned long long)a, (unsigned long long)sa);
	if (max_u < RANGE_BIG_BYTES || max_s < RANGE_BIG_BYTES || a == 0 || sa == 0 || a > 256) {
		printf("crgpu_objects_test: buffer ranges skipped: a range below 64 KiB is less than objects_range_comp reads\n");
		CHECK(max_u >= 16384 && max_s > 0);
		return;
	}
	const uint64_t wu = max_u < RANGE_AT_LIMIT_MOST ? max_u : RANGE_AT_LIMIT_MOST;
	const uint64_t ws = max_s < RANGE_AT_LIMIT_MOST ? max_s : RANGE_AT_LIMIT_MOST;
	const uint64_t m  = a < 32 ? 32 : a;

	range_run r;
	memset(&r, 0, sizeof(r));
	crgpu_shader_module module          = make_module(device, &crgpu_test_objects_range_comp, "range");
	const uint32_t bindings[4]          = {0, 1, 2, 3};
	const CRGPU_DESCRIPTOR_TYPE types[4] = {CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
	                                        CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
	crgpu_descriptor_set_layout layout  = dyn_layout(device, bindings, types, NULL, 4, CRGPU_SHADER_STAGE_COMPUTE, CR_SUCCESS);
	if (module && layout) {
		crgpu_compute_pipeline_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type                           = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
		desc.compute_module                      = module;
		desc.descriptor_set_layouts[0]           = layout;
		desc.descriptor_set_layout_count         = 1;
		desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_COMPUTE;
		desc.push_constant_ranges[0].size        = sizeof(r.push);
		desc.push_constant_range_count           = 1;
		desc.debug_name                          = "range";
		CHECK(crgpu_compute_pipeline_create(device, &desc, &r.pipeline) == CR_SUCCESS);
	}
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	pool_desc.pool_sizes[0].count           = 2;
	pool_desc.pool_sizes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[1].count           = 2;
	pool_desc.pool_size_count               = 2;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &r.set) == CR_SUCCESS);
	}
	r.output   = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC, RANGE_SLOT_BYTES, NULL);
	r.readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, RANGE_SLOT_BYTES, NULL);
	crgpu_buffer big_u   = range_uniform(device, wu, 1);
	crgpu_buffer prev_u  = range_uniform(device, RANGE_BIG_BYTES, 2);
	crgpu_buffer small_u = range_uniform(device, m, 5);
	crgpu_buffer take_u  = range_uniform(device, 3 * m, 6);
	crgpu_buffer ref_u   = range_uniform(device, m + 16 + a / 2, 7);
	crgpu_buffer big_s   = range_storage(&r, device, queue, allocator, cmd, ws, 3);
	crgpu_buffer prev_s  = range_storage(&r, device, queue, allocator, cmd, RANGE_BIG_BYTES, 4);
	const bool ready     = r.pipeline && r.set && r.output && r.readback && big_u && prev_u && small_u && take_u && ref_u && big_s && prev_s;
	CHECK(ready);
	if (ready) {
		const crgpu_descriptor_set set = r.set;
		const CRGPU_DESCRIPTOR_TYPE U  = CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		const CRGPU_DESCRIPTOR_TYPE S  = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		const uint32_t last64          = RANGE_BIG_BYTES / 16 - 1;
		dyn_write(device, set, 0, S, r.output, 0, RANGE_SLOT_BYTES, 1);
		dyn_write(device, set, 1, U, prev_u, 0, RANGE_BIG_BYTES, 1);
		dyn_write(device, set, 2, S, prev_s, 0, RANGE_BIG_BYTES, 1);
		dyn_write(device, set, 3, U, small_u, 0, 16, 1);
		// Test 5 at D3D12's limit: 64 KiB read at its last 16 bytes.
		const uint32_t first[3][2] = {{2, last64}, {4, last64}, {5, 0}};
		range_expect(&r, queue, allocator, cmd, prev_s, last64, RANGE_BIG_BYTES - 16, first, "the first writes");

		// Test 2: offset plus range within the buffer, rounded up to the
		// alignment past it. Reachable where the alignment is 2 or more.
		if (a >= 2)
			dyn_write(device, set, 3, U, ref_u, m, 16 + a / 2, 1);
		else
			printf("crgpu_objects_test: buffer ranges: a uniform alignment of 1 rounds nothing; the rounding refusal skipped\n");
		// Test 3: past the end, uniform and storage, a range of 0 too.
		dyn_write(device, set, 3, U, take_u, m, 2 * m + 16, 1);
		dyn_write(device, set, 3, U, take_u, 4 * m, 0, 1);
		dyn_write(device, set, 1, U, prev_u, 0, RANGE_BIG_BYTES + a, 1);
		dyn_write(device, set, 2, S, prev_s, 0, RANGE_BIG_BYTES + sa, 1);
		dyn_write(device, set, 2, S, prev_s, RANGE_BIG_BYTES + sa, 0, 1);
		// Test 4: one past each limit, and a range of 0 over a buffer past
		// it, where a buffer that large is made.
		crgpu_buffer over_u = NULL, over_s = NULL;
		if (max_u + a <= RANGE_OVER_MOST) {
			over_u = range_uniform(device, max_u + a, 0);
			CHECK(over_u != NULL);
			if (over_u) {
				dyn_write(device, set, 1, U, over_u, 0, max_u + 1, 1);
				dyn_write(device, set, 1, U, over_u, 0, 0, 1);
			}
		} else {
			printf("crgpu_objects_test: buffer ranges: a uniform buffer past the limit (%llu bytes) is past what the test makes; "
			       "the refusal over the limit not run here\n",
			       (unsigned long long)max_u);
		}
		if (max_s + sa <= RANGE_OVER_MOST) {
			over_s = range_storage(&r, device, queue, allocator, cmd, max_s + sa, 0);
			CHECK(over_s != NULL);
			if (over_s) {
				dyn_write(device, set, 2, S, over_s, 0, max_s + 1, 1);
				dyn_write(device, set, 2, S, over_s, 0, 0, 1);
			}
		} else {
			printf("crgpu_objects_test: buffer ranges: a storage buffer past the limit (%llu bytes) is past what the test makes; "
			       "the refusal over the limit not run here\n",
			       (unsigned long long)max_s);
		}
		range_expect(&r, queue, allocator, cmd, prev_s, last64, RANGE_BIG_BYTES - 16, first, "the refused writes");
		crgpu_buffer_destroy(over_u);
		crgpu_buffer_destroy(over_s);

		// Test 5: a write at each limit (at most 1 MiB) taken, the storage
		// read at its last 16 bytes; and test 2's rounding taken where the
		// buffer holds the rounded end.
		const uint32_t small_at = (uint32_t)(m / 16);
		dyn_write(device, set, 1, U, big_u, 0, wu, 1);
		dyn_write(device, set, 2, S, big_s, 0, ws, 1);
		dyn_write(device, set, 3, U, take_u, m, a >= 2 ? 16 + a / 2 : 16, 1);
		const uint32_t taken[3][2] = {{1, last64}, {3, (uint32_t)(ws / 16 - 1)}, {6, small_at}};
		range_expect(&r, queue, allocator, cmd, big_s, last64, (uint32_t)(ws - 16), taken, "the writes at the limits");

		// A range of 0 at each limit (the rest of the buffer), and the
		// uniform buffer's last 16 bytes through a 64 KiB window at its end.
		dyn_write(device, set, 1, U, prev_u, 0, RANGE_BIG_BYTES, 1);
		dyn_write(device, set, 2, S, prev_s, 0, RANGE_BIG_BYTES, 1);
		dyn_write(device, set, 1, U, big_u, 0, 0, 1);
		dyn_write(device, set, 2, S, big_s, 0, 0, 1);
		dyn_write(device, set, 3, U, take_u, 0, 0, 1);
		const uint32_t whole[3][2] = {{1, last64}, {3, (uint32_t)(ws / 16 - 1)}, {6, 0}};
		range_expect(&r, queue, allocator, cmd, big_s, last64, (uint32_t)(ws - 16), whole, "the ranges of 0 at the limits");
		const uint64_t end_window = wu - RANGE_BIG_BYTES;
		if (end_window % a == 0) {
			dyn_write(device, set, 1, U, big_u, end_window, RANGE_BIG_BYTES, 1);
			const uint32_t end[3][2] = {{1, (uint32_t)(wu / 16 - 1)}, {3, (uint32_t)(ws / 16 - 1)}, {6, 0}};
			range_expect(&r, queue, allocator, cmd, big_s, last64, (uint32_t)(ws - 16), end, "the uniform buffer's end");
		} else {
			printf("crgpu_objects_test: buffer ranges: the last 64 KiB of %llu bytes start off the alignment; not read\n", (unsigned long long)wu);
		}
	}
	crgpu_buffer_destroy(prev_s);
	crgpu_buffer_destroy(big_s);
	crgpu_buffer_destroy(ref_u);
	crgpu_buffer_destroy(take_u);
	crgpu_buffer_destroy(small_u);
	crgpu_buffer_destroy(prev_u);
	crgpu_buffer_destroy(big_u);
	crgpu_buffer_destroy(r.readback);
	crgpu_buffer_destroy(r.output);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_compute_pipeline_destroy(r.pipeline);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(module);
}

// Test 6 (card S96): every input array Carrottus GPU only reads is taken
// `const`, so `static const` arrays pass with no cast. Passing a `const`
// array where the parameter isn't is made an error here on each compiler
// (the C tests aren't built with -Werror), so this fails by the compile
// until the header's parameters are `const`. Each call is refused at its
// NULL first argument.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic error "-Wincompatible-pointer-types-discards-qualifiers"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wdiscarded-qualifiers"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(error : 4090)
#endif
static void test_const_arrays(void) {
	static const crgpu_command_list lists[1] = {NULL};
	static const crgpu_fence fences[1]       = {NULL};
	static const uint64_t values[1]          = {1};
	static const crgpu_vertex_buffer_binding views[1];
	CHECK(crgpu_command_queue_submit_lists(NULL, lists, 1) == CR_RESULT_GPU_INVALID_COMMAND_QUEUE);
	CHECK(crgpu_command_queue_submit_lists_synced(NULL, lists, 1, NULL) == CR_RESULT_GPU_INVALID_COMMAND_QUEUE);
	CHECK(crgpu_fence_wait(NULL, fences, values, 1, true, 0) == CR_RESULT_GPU_INVALID_DEVICE);
	crgpu_submit_desc submit;
	memset(&submit, 0, sizeof(submit));
	submit.base.type         = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	submit.cmd_lists         = lists;
	submit.cmd_list_count    = 1;
	submit.wait_fences       = fences;
	submit.wait_fence_values = values;
	submit.wait_fence_count  = 1;
	CHECK(crgpu_command_queue_submit(NULL, &submit) == CR_RESULT_GPU_INVALID_COMMAND_QUEUE);
	crgpu_command_list_set_vertex_buffers(NULL, 0, 1, views);
}
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

// ---- Dual-source blending (card S50) ---------------------------------------

// An 8 x 8 R16G16B16A16_FLOAT target, a cell a pixel (the draw vertex
// shader's grid), cleared to D. Every value below is a half exactly, so
// the readback is compared bit for bit.
#define DUAL_SIZE 8u
#define DUAL_DRAWS 4u

typedef struct dual_run {
	crgpu_graphics_pipeline pipelines[DUAL_DRAWS];
	draw_push pushes[DUAL_DRAWS];
	crgpu_image target;
	crgpu_image_view target_view;
	crgpu_buffer readback;
	crgpu_vertex_buffer_binding corners, cells[DUAL_DRAWS];
	uint64_t row_pitch;
} dual_run;

static const float dual_clear[4] = {0.5f, 0.25f, 1.0f, 0.5f};

// The half of one of the few values the test uses; 0xFFFF for any other.
static uint16_t dual_half(float v) {
	if (v == 0.0f)
		return 0x0000;
	if (v == 0.125f)
		return 0x3000;
	if (v == 0.25f)
		return 0x3400;
	if (v == 0.5f)
		return 0x3800;
	if (v == 0.75f)
		return 0x3A00;
	if (v == 1.0f)
		return 0x3C00;
	return 0xFFFF;
}

static crgpu_blend_attachment_desc dual_blend(CRGPU_BLEND_FACTOR src_color, CRGPU_BLEND_FACTOR dst_color, CRGPU_BLEND_FACTOR src_alpha,
                                              CRGPU_BLEND_FACTOR dst_alpha) {
	crgpu_blend_attachment_desc blend;
	memset(&blend, 0, sizeof(blend));
	blend.blend_enable           = true;
	blend.src_color_blend_factor = src_color;
	blend.dst_color_blend_factor = dst_color;
	blend.color_blend_op         = CRGPU_BLEND_OP_ADD;
	blend.src_alpha_blend_factor = src_alpha;
	blend.dst_alpha_blend_factor = dst_alpha;
	blend.alpha_blend_op         = CRGPU_BLEND_OP_ADD;
	return blend;
}

// A pipeline over the draw vertex shader and [fragment], [count] colour
// attachments of R16G16B16A16_FLOAT blended as [blends], with [layout] (or
// none) and the draw push block. Returns what the create returned.
static CR_RESULT dual_pipeline(crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment, crgpu_descriptor_set_layout layout,
                               uint32_t count, const crgpu_blend_attachment_desc *blends, crgpu_graphics_pipeline *out_pipeline) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                       = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name                      = "dual source";
	desc.vertex_module                   = vertex;
	desc.fragment_module                 = fragment;
	desc.vertex_attributes[0].location   = 0;
	desc.vertex_attributes[0].binding    = 0;
	desc.vertex_attributes[0].format     = CRGPU_FORMAT_R32G32_FLOAT;
	desc.vertex_attributes[1].location   = 1;
	desc.vertex_attributes[1].binding    = 1;
	desc.vertex_attributes[1].format     = CRGPU_FORMAT_R32G32_FLOAT;
	desc.vertex_attribute_count          = 2;
	desc.vertex_bindings[0].binding      = 0;
	desc.vertex_bindings[0].stride       = sizeof(cell);
	desc.vertex_bindings[1].binding      = 1;
	desc.vertex_bindings[1].stride       = sizeof(cell);
	desc.vertex_bindings[1].per_instance = true;
	desc.vertex_binding_count            = 2;
	desc.primitive_topology              = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                       = CRGPU_CULL_MODE_NONE;
	for (uint32_t i = 0; i < count; ++i) {
		desc.color_attachment_formats[i] = CRGPU_FORMAT_R16G16B16A16_FLOAT;
		desc.blend_attachments[i]        = blends[i];
	}
	desc.color_attachment_count = count;
	if (layout) {
		desc.descriptor_set_layouts[0]   = layout;
		desc.descriptor_set_layout_count = 1;
	}
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = sizeof(draw_push);
	desc.push_constant_range_count           = 1;
	*out_pipeline                            = NULL;
	return crgpu_graphics_pipeline_create(device, &desc, out_pipeline);
}

// The draw fragment shader's set: a uniform buffer, a sampled image and a
// sampler, as test_draw_frame() makes it.
static crgpu_descriptor_set_layout dual_draw_layout(crgpu_device device) {
	crgpu_descriptor_set_layout_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	const CRGPU_DESCRIPTOR_TYPE types[3] = {CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, CRGPU_DESCRIPTOR_TYPE_SAMPLER};
	for (uint32_t i = 0; i < 3; ++i) {
		desc.bindings[i].binding         = i;
		desc.bindings[i].descriptor_type = types[i];
		desc.bindings[i].count           = 1;
		desc.bindings[i].stage_flags     = CRGPU_SHADER_STAGE_FRAGMENT;
	}
	desc.binding_count                 = 3;
	crgpu_descriptor_set_layout layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &desc, &layout) == CR_SUCCESS);
	return layout;
}

static void record_dual_source(crgpu_command_list cmd, void *context) {
	dual_run *r = (dual_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = r->target_view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	memcpy(pass.color_attachments[0].clear_color, dual_clear, sizeof(dual_clear));
	pass.color_attachment_count = 1;
	pass.width                  = DUAL_SIZE;
	pass.height                 = DUAL_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)DUAL_SIZE, (float)DUAL_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)DUAL_SIZE, (float)DUAL_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	for (uint32_t i = 0; i < DUAL_DRAWS; ++i) {
		crgpu_command_list_bind_graphics_pipeline(cmd, r->pipelines[i]);
		crgpu_vertex_buffer_binding views[2] = {r->corners, r->cells[i]};
		crgpu_command_list_set_vertex_buffers(cmd, 0, 2, views);
		crgpu_command_list_push_graphics_constants(cmd, r->pipelines[i], 0, sizeof(draw_push), &r->pushes[i]);
		crgpu_command_list_draw(cmd, 6, 0);
	}
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 8);
	copy.array_layer_count = 1;
	copy.width             = DUAL_SIZE;
	copy.height            = DUAL_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->readback, &copy) == CR_SUCCESS);
}

// The four blends of the draft's tests, A to D, a cell each in row 0, read
// back bit for bit; the cells left undrawn keep D.
static void test_dual_source_draws(crgpu_device device) {
	crgpu_command_queue queue = NULL;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type          = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type               = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);

	dual_run r;
	memset(&r, 0, sizeof(r));
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_draw_vert, "dual source vertex");
	crgpu_shader_module fragment = make_module(device, &crgpu_test_objects_dual_source_frag, "dual source fragment");
	// A to D: the factors, X (the first output) and T (the second).
	const crgpu_blend_attachment_desc blends[DUAL_DRAWS] = {
	    dual_blend(CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_SRC1_COLOR, CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_SRC1_ALPHA),
	    dual_blend(CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR, CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA),
	    dual_blend(CRGPU_BLEND_FACTOR_SRC1_ALPHA, CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_SRC1_COLOR),
	    dual_blend(CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_SRC1_COLOR, CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_SRC_COLOR),
	};
	const draw_push pushes[DUAL_DRAWS] = {
	    {{0.25f, 0.5f, 0.0f, 0.0f}, {0.5f, 1.0f, 0.25f, 0.5f}},
	    {{0.25f, 0.5f, 0.0f, 0.0f}, {0.5f, 1.0f, 0.25f, 0.5f}},
	    {{1.0f, 1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f, 0.25f}},
	    {{0.0f, 0.0f, 0.0f, 0.5f}, {1.0f, 1.0f, 1.0f, 1.0f}},
	};
	const float expected[DUAL_DRAWS][4] = {
	    {0.5f, 0.75f, 0.25f, 0.25f},
	    {0.25f, 0.0f, 0.75f, 0.25f},
	    {0.25f, 0.25f, 0.25f, 0.125f},
	    {0.5f, 0.25f, 1.0f, 0.25f},
	};
	memcpy(r.pushes, pushes, sizeof(pushes));
	bool made = vertex && fragment;
	for (uint32_t i = 0; i < DUAL_DRAWS && made; ++i) {
		CHECK(dual_pipeline(device, vertex, fragment, NULL, 1, &blends[i], &r.pipelines[i]) == CR_SUCCESS);
		made = r.pipelines[i] != NULL;
	}

	static const cell corners[6] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
	static const cell cells[DUAL_DRAWS] = {{0, 0}, {1, 0}, {2, 0}, {3, 0}};
	crgpu_buffer corner_buffer = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(corners), corners);
	crgpu_buffer cell_buffer   = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(cells), cells);
	r.corners                  = make_binding(corner_buffer, 0, sizeof(corners));
	for (uint32_t i = 0; i < DUAL_DRAWS; ++i)
		r.cells[i] = make_binding(cell_buffer, (uint64_t)i * sizeof(cell), sizeof(cell));

	crgpu_image_desc image_desc;
	memset(&image_desc, 0, sizeof(image_desc));
	image_desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	image_desc.usage              = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	image_desc.type               = CRGPU_IMAGE_TYPE_2D;
	image_desc.format             = CRGPU_FORMAT_R16G16B16A16_FLOAT;
	image_desc.clear_value.format = CRGPU_FORMAT_R16G16B16A16_FLOAT;
	memcpy(image_desc.clear_value.color, dual_clear, sizeof(dual_clear));
	image_desc.width        = DUAL_SIZE;
	image_desc.height       = DUAL_SIZE;
	image_desc.depth        = 1;
	image_desc.array_layers = 1;
	image_desc.mip_levels   = 1;
	image_desc.debug_name   = "dual source target";
	CHECK(crgpu_image_create(device, &image_desc, &r.target) == CR_SUCCESS);
	r.target_view  = make_image_view(r.target, CRGPU_IMAGE_ASPECT_COLOR);
	uint64_t total = 0;
	if (r.target) {
		crgpu_image_get_buffer_copy_size(r.target, 0, &r.row_pitch, &total);
		r.readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);
	}
	if (made && queue && cmd && r.target_view && r.readback && corner_buffer && cell_buffer) {
		run_once(queue, allocator, cmd, record_dual_source, &r);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(r.readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(r.readback, 0, total) == CR_SUCCESS);
			uint32_t wrong = 0;
			for (uint32_t y = 0; y < DUAL_SIZE; ++y)
				for (uint32_t x = 0; x < DUAL_SIZE; ++x) {
					const float *want = (y == 0 && x < DUAL_DRAWS) ? expected[x] : dual_clear;
					uint16_t texel[4];
					memcpy(texel, (const uint8_t *)mapped + y * r.row_pitch + x * 8, sizeof(texel));
					for (uint32_t c = 0; c < 4; ++c)
						if (texel[c] != dual_half(want[c])) {
							if (wrong < 8)
								fprintf(stderr, "  dual source (%u, %u) channel %u is 0x%04x, expected 0x%04x\n", x, y, c, texel[c],
								        dual_half(want[c]));
							++wrong;
						}
				}
			CHECK(wrong == 0);
			printf("crgpu_objects_test: dual-source blending, four blends drawn: %u values wrong\n", wrong);
			crgpu_buffer_unmap(r.readback);
		}
	}
	crgpu_buffer_destroy(r.readback);
	crgpu_image_view_destroy(r.target_view);
	crgpu_image_destroy(r.target);
	crgpu_buffer_destroy(cell_buffer);
	crgpu_buffer_destroy(corner_buffer);
	for (uint32_t i = 0; i < DUAL_DRAWS; ++i)
		crgpu_graphics_pipeline_destroy(r.pipelines[i]);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
}

// The refusals, each with its result and nothing made, and the order.
// [device] was created with [features] (the dual-source bit or not, the
// independent-blend bit or not).
static void test_dual_source_refusals(crgpu_device device, CRGPU_FEATURES features) {
	crgpu_shader_module vertex           = make_module(device, &crgpu_test_objects_draw_vert, "dual refusals vertex");
	crgpu_shader_module dual             = make_module(device, &crgpu_test_objects_dual_source_frag, "dual refusals fragment");
	crgpu_shader_module plain            = make_module(device, &crgpu_test_objects_draw_frag, "dual refusals plain");
	crgpu_descriptor_set_layout layout   = dual_draw_layout(device);
	const bool dual_bit                  = (features & CRGPU_FEATURE_DUAL_SOURCE_BLEND) != 0;
	const bool independent               = (features & CRGPU_FEATURE_INDEPENDENT_BLEND) != 0;
	const CRGPU_BLEND_FACTOR src1[4]     = {CRGPU_BLEND_FACTOR_SRC1_COLOR, CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR, CRGPU_BLEND_FACTOR_SRC1_ALPHA,
	                                        CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA};
	crgpu_graphics_pipeline pipeline     = NULL;
	crgpu_blend_attachment_desc blend[2];
	if (!vertex || !dual || !plain || !layout) {
		CHECK(false);
		goto done;
	}

	if (!dual_bit) {
		// Each SRC1 factor in each factor field of attachment 0.
		uint32_t refused = 0;
		for (uint32_t f = 0; f < 4; ++f)
			for (uint32_t field = 0; field < 4; ++field) {
				blend[0]           = dual_blend(CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO);
				CRGPU_BLEND_FACTOR *fields[4] = {&blend[0].src_color_blend_factor, &blend[0].dst_color_blend_factor,
				                                 &blend[0].src_alpha_blend_factor, &blend[0].dst_alpha_blend_factor};
				*fields[field]                = src1[f];
				pipeline                      = (crgpu_graphics_pipeline)(uintptr_t)1;
				const CR_RESULT result        = dual_pipeline(device, vertex, dual, NULL, 1, blend, &pipeline);
				CHECK(result == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED);
				CHECK(pipeline == NULL);
				refused += result == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED && pipeline == NULL;
			}
		printf("crgpu_objects_test: dual-source blending without the feature: %u of 16 refused\n", refused);
		// The order: a garbage factor beside an SRC1 one is the garbage's.
		blend[0]                        = dual_blend(CRGPU_BLEND_FACTOR_SRC1_COLOR, 14u, CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO);
		CHECK(dual_pipeline(device, vertex, dual, NULL, 1, blend, &pipeline) == CR_RESULT_GPU_INVALID_BLEND_FACTOR);
		CHECK(pipeline == NULL);
	} else {
		// One attachment of two names SRC1: the count. Equal blends first,
		// which pass the independent-blend check on any device.
		blend[0] = dual_blend(CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_SRC1_COLOR, CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_SRC1_ALPHA);
		blend[1] = blend[0];
		CHECK(dual_pipeline(device, vertex, dual, NULL, 2, blend, &pipeline) == CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS);
		CHECK(pipeline == NULL);
		// Differing: with independent blend the count, without the difference.
		memset(&blend[1], 0, sizeof(blend[1]));
		CHECK(dual_pipeline(device, vertex, dual, NULL, 2, blend, &pipeline) ==
		      (independent ? CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS : CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED));
		CHECK(pipeline == NULL);
	}

	// An SRC1 factor, and garbage, on a disabled attachment: ignored.
	memset(&blend[0], 0, sizeof(blend[0]));
	blend[0].src_color_blend_factor = CRGPU_BLEND_FACTOR_SRC1_COLOR;
	blend[0].dst_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
	CHECK(dual_pipeline(device, vertex, plain, layout, 1, blend, &pipeline) == CR_SUCCESS);
	CHECK(pipeline != NULL);
	crgpu_graphics_pipeline_destroy(pipeline);
	blend[0].src_color_blend_factor = 14u;
	blend[0].dst_color_blend_factor = UINT32_MAX;
	blend[0].color_blend_op         = 5u;
	blend[0].alpha_blend_op         = UINT32_MAX;
	CHECK(dual_pipeline(device, vertex, plain, layout, 1, blend, &pipeline) == CR_SUCCESS);
	CHECK(pipeline != NULL);
	crgpu_graphics_pipeline_destroy(pipeline);

	// Garbage on an enabled attachment, in each field.
	for (uint32_t field = 0; field < 6; ++field) {
		blend[0]                = dual_blend(CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO);
		CR_RESULT want          = CR_RESULT_GPU_INVALID_BLEND_FACTOR;
		const uint32_t garbage  = field % 2 ? UINT32_MAX : 14u;
		switch (field) {
		case 0: blend[0].src_color_blend_factor = garbage; break;
		case 1: blend[0].dst_color_blend_factor = garbage; break;
		case 2: blend[0].src_alpha_blend_factor = garbage; break;
		case 3: blend[0].dst_alpha_blend_factor = garbage; break;
		case 4: blend[0].color_blend_op = 5u; want = CR_RESULT_GPU_INVALID_BLEND_OP; break;
		default: blend[0].alpha_blend_op = UINT32_MAX; want = CR_RESULT_GPU_INVALID_BLEND_OP; break;
		}
		pipeline = (crgpu_graphics_pipeline)(uintptr_t)1;
		CHECK(dual_pipeline(device, vertex, plain, layout, 1, blend, &pipeline) == want);
		CHECK(pipeline == NULL);
	}
	// A garbage op and a garbage factor in one attachment: fields in
	// declaration order, so the colour op's, ahead of the alpha factor's.
	blend[0]                        = dual_blend(CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO, 14u, CRGPU_BLEND_FACTOR_ZERO);
	blend[0].color_blend_op         = 5u;
	CHECK(dual_pipeline(device, vertex, plain, layout, 1, blend, &pipeline) == CR_RESULT_GPU_INVALID_BLEND_OP);
	CHECK(pipeline == NULL);

	// Two attachments differing only by a garbage factor, without
	// independent blend: the garbage, not the difference.
	if (!independent) {
		blend[0] = dual_blend(CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO, CRGPU_BLEND_FACTOR_ONE, CRGPU_BLEND_FACTOR_ZERO);
		blend[1] = blend[0];
		blend[1].dst_color_blend_factor = 14u;
		CHECK(dual_pipeline(device, vertex, plain, layout, 2, blend, &pipeline) == CR_RESULT_GPU_INVALID_BLEND_FACTOR);
		CHECK(pipeline == NULL);
	}

done:
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(plain);
	crgpu_shader_module_destroy(dual);
	crgpu_shader_module_destroy(vertex);
}

// Card S50 on one adapter: the refusals on a device without the bit (and
// without independent blend), then on one with it (with and without
// independent blend where the adapter has it), and the draws on the one
// with it.
static void test_dual_source(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	CRGPU_FEATURES sets[3] = {0, CRGPU_FEATURE_DUAL_SOURCE_BLEND, CRGPU_FEATURE_DUAL_SOURCE_BLEND | CRGPU_FEATURE_INDEPENDENT_BLEND};
	for (uint32_t s = 0; s < 3; ++s) {
		if ((sets[s] & supported) != sets[s]) {
			printf("crgpu_objects_test: the adapter lacks features 0x%llx, dual-source case %u skipped\n", (unsigned long long)sets[s], s);
			continue;
		}
		crgpu_device_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
		desc.required_features  = sets[s];
		desc.direct_queue_count = 1;
		desc.max_descriptors    = 16;
		desc.max_samplers       = 4;
		desc.debug_name         = "crgpu_objects_test dual source";
		crgpu_device device     = NULL;
		CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
		if (!device)
			continue;
		CHECK(crgpu_device_get_features(device) == sets[s]);
		test_dual_source_refusals(device, sets[s]);
		if (s == 1)
			test_dual_source_draws(device);
		crgpu_device_destroy(device);
	}
}

// ---- A pipeline with no fragment stage, and the colour write mask (card S89)

// A 16 x 16 pass. The depth-only draws write D32_FLOAT (cleared to 1.0),
// read back; the stencil-only draw writes a depth and stencil format's
// stencil, read back through a second pass that draws a colour where it
// holds the reference; the masks draw into R8G8B8A8_UNORM targets cleared
// to do_clear, (51, 102, 153, 204).
#define DO_SIZE 16u

enum {
	DO_QUAD_LEFT, // x -1 to 0, z 0.25
	DO_QUAD_FULL, // the whole pass, z 0.5
	DO_QUAD_TL,   // the four quadrants, z 0.5 (clip +Y is the top rows)
	DO_QUAD_TR,
	DO_QUAD_BL,
	DO_QUAD_BR,
	DO_QUADS
};

enum {
	DO_DEPTH,           // test 1: a depth-only draw
	DO_DEPTH_READ_ONLY, // test 4: test 1, then a depth-only draw in a read-only pass
	DO_MESH,            // test 3: a mesh pipeline with no fragment stage
	DO_STENCIL,         // test 2: a stencil-only draw, then a colour pass testing it
	DO_MASKS,           // test 5: four masks, a quadrant each
	DO_MASK_BLEND,      // test 5: an additive blend through mask R|B
	DO_TWO_TARGETS      // test 6: two attachments, two masks
};

typedef struct do_run {
	crgpu_device device;
	CRGPU_FEATURES features;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	crgpu_shader_module vertex, fragment, two_targets, mesh;
	crgpu_buffer vertex_buffer;
	crgpu_vertex_buffer_binding vertices;
	CRGPU_FORMAT stencil_format; // UNKNOWN where the adapter renders to no depth and stencil format
	crgpu_image depth, stencil, targets[2];
	crgpu_image_view depth_view, stencil_view, target_views[2];
	crgpu_buffer depth_readback, target_readbacks[2];
	uint64_t depth_pitch, depth_total, target_pitch, target_total;
	crgpu_graphics_pipeline pipelines[4]; // the case's
	uint32_t which;
} do_run;

static const float do_clear[4] = {0.2f, 0.4f, 0.6f, 0.8f}; // (51, 102, 153, 204)

static crgpu_image do_image(crgpu_device device, CRGPU_IMAGE_USAGE usage, CRGPU_FORMAT format, const char *name) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = usage;
	desc.type               = CRGPU_IMAGE_TYPE_2D;
	desc.format             = format;
	desc.clear_value.format = format;
	if (usage & CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT)
		desc.clear_value.depth_stencil.depth = 1.0f;
	else
		memcpy(desc.clear_value.color, do_clear, sizeof(do_clear));
	desc.width        = DO_SIZE;
	desc.height       = DO_SIZE;
	desc.depth        = 1;
	desc.array_layers = 1;
	desc.mip_levels   = 1;
	desc.debug_name   = name;
	crgpu_image image = NULL;
	CHECK(crgpu_image_create(device, &desc, &image) == CR_SUCCESS);
	return image;
}

// A pipeline over the clip shaders: [fragment] may be NULL, [mesh] replaces
// the vertex stage where set; [color_count] R8G8B8A8_UNORM attachments, the
// depth test as asked, and [next] chained.
static crgpu_graphics_pipeline_desc do_desc(const do_run *r, crgpu_shader_module mesh, crgpu_shader_module fragment, uint32_t color_count,
                                            CRGPU_FORMAT depth_format, bool depth_test, bool depth_write, CRGPU_COMPARE_OP compare,
                                            const void *next, const char *name) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type  = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.base.next  = next;
	desc.debug_name = name;
	if (mesh) {
		desc.mesh_module = mesh;
	} else {
		desc.vertex_module                 = r->vertex;
		desc.vertex_attributes[0].location = 0;
		desc.vertex_attributes[0].binding  = 0;
		desc.vertex_attributes[0].format   = CRGPU_FORMAT_R32G32B32A32_FLOAT;
		desc.vertex_attribute_count        = 1;
		desc.vertex_bindings[0].binding    = 0;
		desc.vertex_bindings[0].stride     = 4 * sizeof(float);
		desc.vertex_binding_count          = 1;
	}
	desc.fragment_module    = fragment;
	desc.primitive_topology = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode          = CRGPU_CULL_MODE_NONE;
	desc.front_face_ccw     = true;
	desc.depth_test_enable  = depth_test;
	desc.depth_write_enable = depth_write;
	desc.depth_compare_op   = compare;
	for (uint32_t i = 0; i < color_count && i < CRGPU_MAX_COLOR_ATTACHMENTS; ++i)
		desc.color_attachment_formats[i] = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count = color_count;
	desc.depth_format           = depth_format;
	if (fragment) {
		desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_FRAGMENT;
		desc.push_constant_ranges[0].size        = 4 * sizeof(float);
		desc.push_constant_range_count           = 1;
	}
	return desc;
}

static crgpu_graphics_pipeline_color_write_desc do_masks(CRGPU_COLOR_WRITE_MASK first, CRGPU_COLOR_WRITE_MASK second) {
	crgpu_graphics_pipeline_color_write_desc masks;
	memset(&masks, 0, sizeof(masks));
	masks.base.type      = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_COLOR_WRITE_DESC;
	masks.write_masks[0] = first;
	masks.write_masks[1] = second;
	return masks;
}

static crgpu_graphics_pipeline do_pipeline(crgpu_device device, const crgpu_graphics_pipeline_desc *desc) {
	crgpu_graphics_pipeline pipeline = NULL;
	const CR_RESULT sr               = crgpu_graphics_pipeline_create(device, desc, &pipeline);
	if (sr != CR_SUCCESS)
		fprintf(stderr, "  pipeline %s: %s\n", desc->debug_name, cr_result_str(sr));
	CHECK(sr == CR_SUCCESS);
	return pipeline;
}

// The pass: [color_count] targets, cleared or loaded, and the depth view
// [depth] where given, cleared or loaded, read-only in [read_only] where
// that isn't 0.
static void do_begin(do_run *r, crgpu_command_list cmd, uint32_t color_count, bool clear_color, crgpu_image_view depth, bool clear_depth,
                     CRGPU_IMAGE_LAYOUT read_only) {
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	crgpu_rendering_depth_read_only_desc ro;
	memset(&ro, 0, sizeof(ro));
	ro.base.type               = CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC;
	ro.depth_attachment_layout = read_only;
	pass.base.type             = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.base.next             = read_only ? &ro.base : NULL;
	for (uint32_t i = 0; i < color_count; ++i) {
		pass.color_attachments[i].image_view = r->target_views[i];
		pass.color_attachments[i].load_op    = clear_color ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
		pass.color_attachments[i].store_op   = CRGPU_STORE_OP_STORE;
		memcpy(pass.color_attachments[i].clear_color, do_clear, sizeof(do_clear));
	}
	pass.color_attachment_count = color_count;
	if (depth) {
		const CRGPU_LOAD_OP load               = clear_depth ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
		const bool stencil                     = depth == r->stencil_view;
		pass.depth_attachment.image_view       = depth;
		pass.depth_attachment.depth_load_op    = load;
		pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.stencil_load_op  = stencil ? load : CRGPU_LOAD_OP_DONT_CARE;
		pass.depth_attachment.stencil_store_op = stencil ? CRGPU_STORE_OP_STORE : CRGPU_STORE_OP_DONT_CARE;
		pass.depth_attachment.clear_depth      = 1.0f;
		pass.depth_attachment.clear_stencil    = 0;
	}
	pass.width  = DO_SIZE;
	pass.height = DO_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)DO_SIZE, (float)DO_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)DO_SIZE, (float)DO_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->vertices);
}

static void do_color(crgpu_command_list cmd, crgpu_graphics_pipeline pipeline, float red, float green, float blue, float alpha) {
	const float color[4] = {red, green, blue, alpha};
	crgpu_command_list_push_graphics_constants(cmd, pipeline, 0, sizeof(color), color);
}

static void do_draw(crgpu_command_list cmd, uint32_t quad) { CHECK(crgpu_command_list_draw(cmd, 6, quad * 6) == CR_SUCCESS); }

static void do_copy_out(crgpu_command_list cmd, crgpu_image image, crgpu_buffer readback, uint64_t pitch) {
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = DO_SIZE;
	copy.height            = DO_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, image, readback, &copy) == CR_SUCCESS);
}

static void do_targets_out(do_run *r, crgpu_command_list cmd, uint32_t count) {
	for (uint32_t i = 0; i < count; ++i) {
		crgpu_command_list_image_barrier_view(cmd, r->target_views[i], CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		do_copy_out(cmd, r->targets[i], r->target_readbacks[i], r->target_pitch);
	}
}

static void record_depth_only(crgpu_command_list cmd, void *context) {
	do_run *r = (do_run *)context;
	switch (r->which) {
	case DO_DEPTH:
	case DO_DEPTH_READ_ONLY:
	case DO_MESH:
		crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
		do_begin(r, cmd, 0, false, r->depth_view, true, 0);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->pipelines[0]);
		if (r->which == DO_MESH)
			CHECK(crgpu_command_list_dispatch_mesh(cmd, 1, 1, 1) == CR_SUCCESS);
		else
			do_draw(cmd, DO_QUAD_LEFT);
		crgpu_command_list_end_rendering(cmd);
		if (r->which == DO_DEPTH_READ_ONLY) {
			// A shadow test's pass: the depth read-only, tested LESS, nothing
			// written and no fragment stage. z 0.5 passes on the right (1.0)
			// and writes nothing there either.
			crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
			                                 CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY);
			do_begin(r, cmd, 0, false, r->depth_view, false, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY);
			crgpu_command_list_bind_graphics_pipeline(cmd, r->pipelines[1]);
			do_draw(cmd, DO_QUAD_FULL);
			crgpu_command_list_end_rendering(cmd);
			crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		} else {
			crgpu_command_list_image_barrier(cmd, r->depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		}
		do_copy_out(cmd, r->depth, r->depth_readback, r->depth_pitch);
		return;
	case DO_STENCIL: {
		// Stencil 7 written on the left with no fragment stage and no
		// colour; then red drawn over the whole target where it is 7.
		crgpu_command_list_image_barrier(cmd, r->stencil, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
		crgpu_command_list_image_barrier_view(cmd, r->target_views[0], CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		do_begin(r, cmd, 0, false, r->stencil_view, true, 0);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->pipelines[0]);
		crgpu_command_list_set_stencil_reference(cmd, 7);
		do_draw(cmd, DO_QUAD_LEFT);
		crgpu_command_list_end_rendering(cmd);
		// The second pass loads what the first stored.
		crgpu_image_barrier barrier;
		memset(&barrier, 0, sizeof(barrier));
		barrier.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_BARRIER;
		barrier.image        = r->stencil;
		barrier.state_before = CRGPU_RESOURCE_STATE_DEPTH_WRITE;
		barrier.state_after  = CRGPU_RESOURCE_STATE_DEPTH_WRITE;
		crgpu_command_list_pipeline_barrier(cmd, NULL, 0, &barrier, 1);
		do_begin(r, cmd, 1, true, r->stencil_view, false, 0);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->pipelines[1]);
		crgpu_command_list_set_stencil_reference(cmd, 7);
		do_color(cmd, r->pipelines[1], 1.0f, 0.0f, 0.0f, 1.0f);
		do_draw(cmd, DO_QUAD_FULL);
		crgpu_command_list_end_rendering(cmd);
		do_targets_out(r, cmd, 1);
		return;
	}
	case DO_MASKS:
	case DO_MASK_BLEND:
	case DO_TWO_TARGETS: {
		const uint32_t count = r->which == DO_TWO_TARGETS ? 2 : 1;
		for (uint32_t i = 0; i < count; ++i)
			crgpu_command_list_image_barrier_view(cmd, r->target_views[i], CRGPU_IMAGE_LAYOUT_UNDEFINED,
			                                      CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		do_begin(r, cmd, count, true, NULL, false, 0);
		if (r->which == DO_MASKS) {
			// Opaque white through masks R, G|A, 0 and ALL, a quadrant each.
			for (uint32_t q = 0; q < 4; ++q) {
				crgpu_command_list_bind_graphics_pipeline(cmd, r->pipelines[q]);
				do_color(cmd, r->pipelines[q], 1.0f, 1.0f, 1.0f, 1.0f);
				do_draw(cmd, DO_QUAD_TL + q);
			}
		} else {
			// 0.2 added (ONE, ONE) through R|B; or white to two targets.
			const float v = r->which == DO_MASK_BLEND ? 0.2f : 1.0f;
			crgpu_command_list_bind_graphics_pipeline(cmd, r->pipelines[0]);
			do_color(cmd, r->pipelines[0], v, v, v, v);
			do_draw(cmd, DO_QUAD_FULL);
		}
		crgpu_command_list_end_rendering(cmd);
		do_targets_out(r, cmd, count);
		return;
	}
	default:
		return;
	}
}

// Every texel of the depth read back: [left] for x below the middle,
// [right] from it.
static bool do_depth_is(do_run *r, float left, float right, const char *what) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->depth_readback, 0, r->depth_total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return false;
	CHECK(crgpu_buffer_invalidate(r->depth_readback, 0, r->depth_total) == CR_SUCCESS);
	uint32_t wrong = 0;
	for (uint32_t y = 0; y < DO_SIZE; ++y)
		for (uint32_t x = 0; x < DO_SIZE; ++x) {
			float value;
			memcpy(&value, (const uint8_t *)mapped + (size_t)y * r->depth_pitch + (size_t)x * 4, sizeof(value));
			const float want = x < DO_SIZE / 2 ? left : right;
			if (value < want - 1e-6f || value > want + 1e-6f) {
				if (wrong == 0)
					fprintf(stderr, "  %s: depth at (%u, %u) is %f, expected %f\n", what, x, y, (double)value, (double)want);
				++wrong;
			}
		}
	crgpu_buffer_unmap(r->depth_readback);
	return wrong == 0;
}

// The four quadrants' middles of target [t]: top left, top right, bottom
// left, bottom right.
static bool do_quadrants_are(do_run *r, uint32_t t, const int want[4][4], const char *what) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->target_readbacks[t], 0, r->target_total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return false;
	CHECK(crgpu_buffer_invalidate(r->target_readbacks[t], 0, r->target_total) == CR_SUCCESS);
	const uint32_t xs[4] = {DO_SIZE / 4, DO_SIZE * 3 / 4, DO_SIZE / 4, DO_SIZE * 3 / 4};
	const uint32_t ys[4] = {DO_SIZE / 4, DO_SIZE / 4, DO_SIZE * 3 / 4, DO_SIZE * 3 / 4};
	bool all             = true;
	for (int q = 0; q < 4; ++q)
		if (!pixel_is((const uint8_t *)mapped, (uint32_t)r->target_pitch, xs[q], ys[q], want[q][0], want[q][1], want[q][2], want[q][3])) {
			fprintf(stderr, "  %s: target %u, quadrant %d\n", what, t, q);
			all = false;
		}
	crgpu_buffer_unmap(r->target_readbacks[t]);
	return all;
}

static void do_destroy_pipelines(do_run *r) {
	for (uint32_t i = 0; i < 4; ++i) {
		crgpu_graphics_pipeline_destroy(r->pipelines[i]);
		r->pipelines[i] = NULL;
	}
}

static bool do_pipelines_made(const do_run *r, uint32_t count) {
	for (uint32_t i = 0; i < count; ++i)
		if (!r->pipelines[i])
			return false;
	return true;
}

// Tests 1 to 4: depth and stencil written with no fragment stage.
static uint32_t do_depth_draws(do_run *r) {
	uint32_t wrong = 0;
	crgpu_graphics_pipeline_desc d;

	// 1: depth written ALWAYS, no fragment stage, no colour attachment.
	d               = do_desc(r, NULL, NULL, 0, CRGPU_FORMAT_D32_FLOAT, true, true, CRGPU_COMPARE_OP_ALWAYS, NULL, "depth only");
	r->pipelines[0] = do_pipeline(r->device, &d);
	// 4: the shadow test's, LESS and not written.
	d               = do_desc(r, NULL, NULL, 0, CRGPU_FORMAT_D32_FLOAT, true, false, CRGPU_COMPARE_OP_LESS, NULL, "depth only test");
	r->pipelines[1] = do_pipeline(r->device, &d);
	if (do_pipelines_made(r, 2)) {
		r->which = DO_DEPTH;
		run_once(r->queue, r->allocator, r->cmd, record_depth_only, r);
		wrong += !do_depth_is(r, 0.25f, 1.0f, "a depth-only draw");
		r->which = DO_DEPTH_READ_ONLY;
		run_once(r->queue, r->allocator, r->cmd, record_depth_only, r);
		wrong += !do_depth_is(r, 0.25f, 1.0f, "a depth-only draw in a read-only pass");
	} else {
		++wrong;
	}
	do_destroy_pipelines(r);

	// 3: a mesh stage and no fragment stage, z 0.5 everywhere.
	if (r->mesh) {
		d               = do_desc(r, r->mesh, NULL, 0, CRGPU_FORMAT_D32_FLOAT, true, true, CRGPU_COMPARE_OP_ALWAYS, NULL, "mesh depth only");
		r->pipelines[0] = do_pipeline(r->device, &d);
		if (r->pipelines[0]) {
			r->which = DO_MESH;
			run_once(r->queue, r->allocator, r->cmd, record_depth_only, r);
			wrong += !do_depth_is(r, 0.5f, 0.5f, "a mesh pipeline with no fragment stage");
		} else {
			++wrong;
		}
		do_destroy_pipelines(r);
	} else {
		printf("crgpu_objects_test: depth only: the device has no mesh shading, the mesh case not run\n");
	}

	// 2: stencil REPLACEd with no fragment stage and the depth test off,
	// then tested EQUAL by a colour pass.
	if (r->stencil_format != CRGPU_FORMAT_UNKNOWN) {
		crgpu_graphics_pipeline_stencil_desc replace;
		memset(&replace, 0, sizeof(replace));
		replace.base.type             = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_STENCIL_DESC;
		replace.front.fail_op         = CRGPU_STENCIL_OP_KEEP;
		replace.front.pass_op         = CRGPU_STENCIL_OP_REPLACE;
		replace.front.depth_fail_op   = CRGPU_STENCIL_OP_KEEP;
		replace.front.compare_op      = CRGPU_COMPARE_OP_ALWAYS;
		replace.back                  = replace.front;
		replace.read_mask             = 0xFF;
		replace.write_mask            = 0xFF;
		crgpu_graphics_pipeline_stencil_desc equal = replace;
		equal.front.pass_op           = CRGPU_STENCIL_OP_KEEP;
		equal.front.compare_op        = CRGPU_COMPARE_OP_EQUAL;
		equal.back                    = equal.front;
		equal.write_mask              = 0;
		d = do_desc(r, NULL, NULL, 0, r->stencil_format, false, false, CRGPU_COMPARE_OP_ALWAYS, &replace, "stencil only");
		r->pipelines[0] = do_pipeline(r->device, &d);
		d = do_desc(r, NULL, r->fragment, 1, r->stencil_format, false, false, CRGPU_COMPARE_OP_ALWAYS, &equal, "stencil tested");
		r->pipelines[1] = do_pipeline(r->device, &d);
		if (do_pipelines_made(r, 2)) {
			r->which                = DO_STENCIL;
			run_once(r->queue, r->allocator, r->cmd, record_depth_only, r);
			const int want[4][4] = {{255, 0, 0, 255}, {51, 102, 153, 204}, {255, 0, 0, 255}, {51, 102, 153, 204}};
			wrong += !do_quadrants_are(r, 0, want, "stencil written with no fragment stage");
		} else {
			++wrong;
		}
		do_destroy_pipelines(r);
	} else {
		printf("crgpu_objects_test: depth only: the adapter renders to no depth and stencil format, the stencil case not run\n");
	}
	return wrong;
}

// Tests 5 and 6: the colour write mask.
static uint32_t do_mask_draws(do_run *r) {
	uint32_t wrong = 0;
	crgpu_graphics_pipeline_desc d;
	const CRGPU_COLOR_WRITE_MASK masks[4] = {CRGPU_COLOR_WRITE_R, CRGPU_COLOR_WRITE_G | CRGPU_COLOR_WRITE_A, 0, CRGPU_COLOR_WRITE_ALL};
	crgpu_graphics_pipeline_color_write_desc chained[4];
	for (uint32_t q = 0; q < 4; ++q) {
		chained[q]      = do_masks(masks[q], 0);
		d               = do_desc(r, NULL, r->fragment, 1, CRGPU_FORMAT_UNKNOWN, false, false, CRGPU_COMPARE_OP_ALWAYS, &chained[q], "write mask");
		r->pipelines[q] = do_pipeline(r->device, &d);
	}
	if (do_pipelines_made(r, 4)) {
		r->which             = DO_MASKS;
		run_once(r->queue, r->allocator, r->cmd, record_depth_only, r);
		const int want[4][4] = {{255, 102, 153, 204}, {51, 255, 153, 255}, {51, 102, 153, 204}, {255, 255, 255, 255}};
		wrong += !do_quadrants_are(r, 0, want, "masks R, G|A, 0 and ALL");
	} else {
		++wrong;
	}
	do_destroy_pipelines(r);

	crgpu_graphics_pipeline_color_write_desc rb = do_masks(CRGPU_COLOR_WRITE_R | CRGPU_COLOR_WRITE_B, 0);
	d = do_desc(r, NULL, r->fragment, 1, CRGPU_FORMAT_UNKNOWN, false, false, CRGPU_COMPARE_OP_ALWAYS, &rb, "write mask blended");
	d.blend_attachments[0].blend_enable           = true;
	d.blend_attachments[0].src_color_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	d.blend_attachments[0].dst_color_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	d.blend_attachments[0].color_blend_op         = CRGPU_BLEND_OP_ADD;
	d.blend_attachments[0].src_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	d.blend_attachments[0].dst_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	d.blend_attachments[0].alpha_blend_op         = CRGPU_BLEND_OP_ADD;
	r->pipelines[0] = do_pipeline(r->device, &d);
	if (r->pipelines[0]) {
		r->which             = DO_MASK_BLEND;
		run_once(r->queue, r->allocator, r->cmd, record_depth_only, r);
		const int want[4][4] = {{102, 102, 204, 204}, {102, 102, 204, 204}, {102, 102, 204, 204}, {102, 102, 204, 204}};
		wrong += !do_quadrants_are(r, 0, want, "a blend through mask R|B");
	} else {
		++wrong;
	}
	do_destroy_pipelines(r);

	if (r->features & CRGPU_FEATURE_INDEPENDENT_BLEND) {
		crgpu_graphics_pipeline_color_write_desc two = do_masks(CRGPU_COLOR_WRITE_R, CRGPU_COLOR_WRITE_B | CRGPU_COLOR_WRITE_A);
		d               = do_desc(r, NULL, r->two_targets, 2, CRGPU_FORMAT_UNKNOWN, false, false, CRGPU_COMPARE_OP_ALWAYS, &two, "two masks");
		r->pipelines[0] = do_pipeline(r->device, &d);
		if (r->pipelines[0]) {
			r->which              = DO_TWO_TARGETS;
			run_once(r->queue, r->allocator, r->cmd, record_depth_only, r);
			const int first[4][4] = {{255, 102, 153, 204}, {255, 102, 153, 204}, {255, 102, 153, 204}, {255, 102, 153, 204}};
			const int second[4][4] = {{51, 102, 255, 255}, {51, 102, 255, 255}, {51, 102, 255, 255}, {51, 102, 255, 255}};
			wrong += !do_quadrants_are(r, 0, first, "two masks, attachment 0's R");
			wrong += !do_quadrants_are(r, 1, second, "two masks, attachment 1's B|A");
		} else {
			++wrong;
		}
		do_destroy_pipelines(r);
	} else {
		printf("crgpu_objects_test: depth only: the adapter has no independent blend, two differing masks not drawn\n");
	}
	return wrong;
}

static void do_expect(crgpu_device device, const crgpu_graphics_pipeline_desc *desc, CR_RESULT want, const char *what, uint32_t *n) {
	crgpu_graphics_pipeline pipeline = NULL;
	const CR_RESULT sr               = crgpu_graphics_pipeline_create(device, desc, &pipeline);
	if (sr != want)
		fprintf(stderr, "  %s: %s, expected %s\n", what, cr_result_str(sr), cr_result_str(want));
	CHECK(sr == want);
	CHECK((sr == CR_SUCCESS) == (pipeline != NULL));
	if (sr == CR_SUCCESS)
		crgpu_graphics_pipeline_destroy(pipeline);
	*n += sr == want;
}

// Test 7: every refusal in the contract's order, and what is accepted, on
// [r]'s device (independent blend or not, as it was made).
static void do_refusals(do_run *r) {
	const bool independent = (r->features & CRGPU_FEATURE_INDEPENDENT_BLEND) != 0;
	uint32_t n             = 0;
	crgpu_graphics_pipeline_desc d;

	// No fragment stage with a colour attachment; with none, accepted, and
	// with no depth attachment either.
	d = do_desc(r, NULL, NULL, 1, CRGPU_FORMAT_D32_FLOAT, true, true, CRGPU_COMPARE_OP_ALWAYS, NULL, "refused");
	do_expect(r->device, &d, CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED, "no fragment stage, one colour attachment", &n);
	d.vertex_module = NULL;
	do_expect(r->device, &d, CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED, "no stage at all", &n);
	d = do_desc(r, NULL, NULL, 0, CRGPU_FORMAT_D32_FLOAT, true, true, CRGPU_COMPARE_OP_ALWAYS, NULL, "depth only");
	do_expect(r->device, &d, CR_SUCCESS, "no fragment stage, no colour attachment", &n);
	d.depth_format = CRGPU_FORMAT_UNKNOWN;
	do_expect(r->device, &d, CR_SUCCESS, "no fragment stage, no attachment at all", &n);

	// Alpha to coverage with no fragment stage: refused, after the sample
	// count's own check.
	crgpu_graphics_pipeline_multisample_desc ms;
	memset(&ms, 0, sizeof(ms));
	ms.base.type         = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_MULTISAMPLE_DESC;
	ms.sample_count      = 1;
	ms.alpha_to_coverage = true;
	d = do_desc(r, NULL, NULL, 0, CRGPU_FORMAT_D32_FLOAT, true, true, CRGPU_COMPARE_OP_ALWAYS, &ms, "refused");
	do_expect(r->device, &d, CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED, "no fragment stage, alpha to coverage", &n);
	ms.sample_count = 3;
	do_expect(r->device, &d, CR_RESULT_GPU_INVALID_SAMPLE_COUNT, "a bad sample count before alpha to coverage", &n);
	ms.sample_count      = 1;
	ms.alpha_to_coverage = false;
	do_expect(r->device, &d, CR_SUCCESS, "no fragment stage, one sample, no alpha to coverage", &n);

	// A mask with a fifth bit, in entry 0; in entry 1 with entry 0 valid
	// (masks that also differ: the bit is reported, not the difference).
	crgpu_graphics_pipeline_color_write_desc masks = do_masks(0x10, 0);
	d = do_desc(r, NULL, r->fragment, 1, CRGPU_FORMAT_UNKNOWN, false, false, CRGPU_COMPARE_OP_ALWAYS, &masks, "refused");
	do_expect(r->device, &d, CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK, "mask 0x10 in entry 0", &n);
	// A bad blend op is reported before a bad mask.
	d.blend_attachments[0].blend_enable   = true;
	d.blend_attachments[0].color_blend_op = 5u;
	do_expect(r->device, &d, CR_RESULT_GPU_INVALID_BLEND_OP, "a bad blend op before a bad mask", &n);
	memset(&d.blend_attachments[0], 0, sizeof(d.blend_attachments[0]));
	masks = do_masks(CRGPU_COLOR_WRITE_ALL, 0x10);
	d     = do_desc(r, NULL, r->two_targets, 2, CRGPU_FORMAT_UNKNOWN, false, false, CRGPU_COMPARE_OP_ALWAYS, &masks, "refused");
	do_expect(r->device, &d, CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK, "mask 0x10 in entry 1, entry 0 valid", &n);
	// Differing valid masks: independent blend's.
	masks = do_masks(CRGPU_COLOR_WRITE_R, CRGPU_COLOR_WRITE_G);
	do_expect(r->device, &d, independent ? CR_SUCCESS : CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED, "two differing masks", &n);
	// Equal masks need no independent blend.
	masks = do_masks(CRGPU_COLOR_WRITE_G, CRGPU_COLOR_WRITE_G);
	do_expect(r->device, &d, CR_SUCCESS, "two equal masks", &n);

	// The struct twice in the chain; and before out_pipeline's null check.
	crgpu_graphics_pipeline_color_write_desc second = do_masks(CRGPU_COLOR_WRITE_ALL, 0);
	masks           = do_masks(CRGPU_COLOR_WRITE_ALL, 0);
	masks.base.next = &second.base;
	d = do_desc(r, NULL, r->fragment, 1, CRGPU_FORMAT_UNKNOWN, false, false, CRGPU_COMPARE_OP_ALWAYS, &masks, "refused");
	do_expect(r->device, &d, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "the colour write struct twice", &n);
	CHECK(crgpu_graphics_pipeline_create(r->device, &d, NULL) == CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN);
	++n;

	// Past color_attachment_count a mask is never read: 0xFF in entry 1 of
	// a one-attachment pipeline; and on a pipeline with no fragment stage
	// and no colour attachment, every entry (Q3).
	masks = do_masks(CRGPU_COLOR_WRITE_ALL, 0xFF);
	d     = do_desc(r, NULL, r->fragment, 1, CRGPU_FORMAT_UNKNOWN, false, false, CRGPU_COMPARE_OP_ALWAYS, &masks, "mask unread");
	do_expect(r->device, &d, CR_SUCCESS, "0xFF past color_attachment_count", &n);
	masks = do_masks(0xFF, 0xFF);
	d     = do_desc(r, NULL, NULL, 0, CRGPU_FORMAT_D32_FLOAT, true, true, CRGPU_COMPARE_OP_ALWAYS, &masks, "mask on depth only");
	do_expect(r->device, &d, CR_SUCCESS, "masks chained on a pipeline with no colour attachment", &n);
	printf("crgpu_objects_test: depth only and write masks (%s independent blend): %u refusals and acceptances as the contract orders\n",
	       independent ? "with" : "without", n);
}

static CRGPU_FORMAT do_stencil_format(crgpu_adapter adapter) {
	const CRGPU_FORMAT candidates[2] = {CRGPU_FORMAT_D32_FLOAT_S8X24_UINT, CRGPU_FORMAT_D24_UNORM_S8_UINT};
	for (int i = 0; i < 2; ++i) {
		CRGPU_FORMAT_CAPABILITIES caps = 0;
		if (crgpu_adapter_get_format_capabilities(adapter, candidates[i], &caps) == CR_SUCCESS &&
		    (caps & CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT))
			return candidates[i];
	}
	return CRGPU_FORMAT_UNKNOWN;
}

static bool do_setup(do_run *r, crgpu_adapter adapter, CRGPU_FEATURES features, bool draws) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.required_features  = features;
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 16;
	desc.max_samplers       = 4;
	desc.debug_name         = "crgpu_objects_test depth only";
	CHECK(crgpu_device_create(adapter, &desc, &r->device) == CR_SUCCESS);
	if (!r->device)
		return false;
	r->features    = features;
	r->vertex      = make_module(r->device, &crgpu_test_objects_clip_vert, "depth only vertex");
	r->fragment    = make_module(r->device, &crgpu_test_objects_clip_frag, "depth only fragment");
	r->two_targets = make_module(r->device, &crgpu_test_objects_two_targets_frag, "depth only two targets");
	if (features & CRGPU_FEATURE_MESH_SHADING)
		r->mesh = make_module(r->device, &crgpu_test_objects_clip_mesh, "depth only mesh");
	if (!r->vertex || !r->fragment || !r->two_targets)
		return false;
	if (!draws)
		return true;
	CHECK(crgpu_command_queue_get(r->device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r->queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(r->device, &allocator_desc, &r->allocator) == CR_SUCCESS);
	if (r->allocator)
		CHECK(crgpu_command_list_create(r->allocator, &r->cmd) == CR_SUCCESS);

	float quads[DO_QUADS][6][4];
	ds_quad(quads[DO_QUAD_LEFT], -1.0f, -1.0f, 0.0f, 1.0f, 0.25f, false);
	ds_quad(quads[DO_QUAD_FULL], -1.0f, -1.0f, 1.0f, 1.0f, 0.5f, false);
	ds_quad(quads[DO_QUAD_TL], -1.0f, 0.0f, 0.0f, 1.0f, 0.5f, false);
	ds_quad(quads[DO_QUAD_TR], 0.0f, 0.0f, 1.0f, 1.0f, 0.5f, false);
	ds_quad(quads[DO_QUAD_BL], -1.0f, -1.0f, 0.0f, 0.0f, 0.5f, false);
	ds_quad(quads[DO_QUAD_BR], 0.0f, -1.0f, 1.0f, 0.0f, 0.5f, false);
	r->vertex_buffer = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(quads), quads);
	r->vertices      = make_binding(r->vertex_buffer, 0, sizeof(quads));
	const CRGPU_IMAGE_USAGE depth_usage = CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	r->depth      = do_image(r->device, depth_usage, CRGPU_FORMAT_D32_FLOAT, "depth only depth");
	r->depth_view = make_image_view(r->depth, CRGPU_IMAGE_ASPECT_DEPTH);
	r->stencil_format = do_stencil_format(adapter);
	if (r->stencil_format != CRGPU_FORMAT_UNKNOWN) {
		r->stencil      = do_image(r->device, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, r->stencil_format, "depth only stencil");
		r->stencil_view = make_image_view(r->stencil, CRGPU_IMAGE_ASPECT_DEPTH | CRGPU_IMAGE_ASPECT_STENCIL);
	}
	for (int i = 0; i < 2; ++i) {
		r->targets[i] = do_image(r->device, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM,
		                         i ? "depth only target 1" : "depth only target 0");
		r->target_views[i] = make_image_view(r->targets[i], CRGPU_IMAGE_ASPECT_COLOR);
	}
	if (!r->depth || !r->targets[0] || !r->targets[1])
		return false;
	crgpu_image_get_buffer_copy_size(r->depth, 0, &r->depth_pitch, &r->depth_total);
	crgpu_image_get_buffer_copy_size(r->targets[0], 0, &r->target_pitch, &r->target_total);
	r->depth_readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->depth_total, NULL);
	for (int i = 0; i < 2; ++i)
		r->target_readbacks[i] = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->target_total, NULL);
	return r->cmd && r->vertices.buffer && r->depth_view && r->target_views[0] && r->target_views[1] && r->depth_readback &&
	       r->target_readbacks[0] && r->target_readbacks[1] && (r->stencil_format == CRGPU_FORMAT_UNKNOWN || r->stencil_view) &&
	       (!(features & CRGPU_FEATURE_MESH_SHADING) || r->mesh);
}

static void do_teardown(do_run *r) {
	do_destroy_pipelines(r);
	for (int i = 0; i < 2; ++i) {
		crgpu_buffer_destroy(r->target_readbacks[i]);
		crgpu_image_view_destroy(r->target_views[i]);
		crgpu_image_destroy(r->targets[i]);
	}
	crgpu_buffer_destroy(r->depth_readback);
	crgpu_image_view_destroy(r->stencil_view);
	crgpu_image_destroy(r->stencil);
	crgpu_image_view_destroy(r->depth_view);
	crgpu_image_destroy(r->depth);
	crgpu_buffer_destroy(r->vertex_buffer);
	crgpu_command_list_destroy(r->cmd);
	crgpu_command_allocator_destroy(r->allocator);
	crgpu_shader_module_destroy(r->mesh);
	crgpu_shader_module_destroy(r->two_targets);
	crgpu_shader_module_destroy(r->fragment);
	crgpu_shader_module_destroy(r->vertex);
	crgpu_device_destroy(r->device);
	memset(r, 0, sizeof(*r));
}

// Card S89 on one adapter: the draws and the refusals on a device with mesh
// shading and independent blend where the adapter has them; the refusals
// again on one with neither.
static void test_depth_only(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	do_run r;
	memset(&r, 0, sizeof(r));
	if (do_setup(&r, adapter, supported & (CRGPU_FEATURE_MESH_SHADING | CRGPU_FEATURE_INDEPENDENT_BLEND), true)) {
		const uint32_t depth_wrong = do_depth_draws(&r);
		const uint32_t mask_wrong  = do_mask_draws(&r);
		CHECK(depth_wrong == 0);
		CHECK(mask_wrong == 0);
		printf("crgpu_objects_test: depth only: depth and stencil with no fragment stage, %u wrong; write masks, %u wrong\n", depth_wrong,
		       mask_wrong);
		do_refusals(&r);
	} else {
		CHECK(!"the depth-only tests' objects were made");
	}
	do_teardown(&r);
	if (supported & CRGPU_FEATURE_INDEPENDENT_BLEND) {
		if (do_setup(&r, adapter, 0, false))
			do_refusals(&r);
		else
			CHECK(!"the depth-only refusals' device was made");
		do_teardown(&r);
	}
}

// ---- Task shaders (card S93) -----------------------------------------------
//
// A 128 x 128 R8G8B8A8_UNORM target of 16 x 8 cells (8 x 16 pixels each),
// cleared to 0, drawn by a task stage and a mesh stage, read back. Cell c,
// where drawn, is ((c % 16) * 17, (c / 16) * 36, 255, 255), the colour the
// shaders give it. Tests 4 to 7 of the draft; test 8 is the build's.
#define TS_SIZE 128u
#define TS_COLUMNS 16u
#define TS_ROWS 8u
#define TS_CELLS (TS_COLUMNS * TS_ROWS)
// The payloads' bytes, as the task shaders declare them: CullPayload's 16
// words and 16 float4s, GridPayload's one word, BigPayload's 4096 words.
#define TS_CULL_PAYLOAD 320u
#define TS_GRID_PAYLOAD 4u
#define TS_BIG_PAYLOAD 16384u

typedef struct ts_run {
	crgpu_device device;
	CRGPU_TASK_SHADING_LIMITS limits;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	crgpu_shader_module fragment, cull_task, cull_mesh, grid_task, grid_mesh, big_task, big_mesh;
	crgpu_image target;
	crgpu_image_view view;
	crgpu_buffer readback;
	uint64_t pitch, total;
	crgpu_graphics_pipeline pipeline; // the case's
	uint32_t groups;                  // task workgroups the case dispatches, along x
} ts_run;

// A module of [shader], a task one with [payload] chained.
static crgpu_shader_module ts_module(crgpu_device device, const crgpu_test_shader *shader, uint32_t payload, const char *name) {
	crgpu_shader_module_desc desc = crgpu_test_module_desc(shader, test_shader_format, name);
	crgpu_shader_module_task_desc task;
	memset(&task, 0, sizeof(task));
	task.base.type    = CR_STRUCT_TYPE_GPU_SHADER_MODULE_TASK_DESC;
	task.payload_size = payload;
	if (shader->stage == CRGPU_SHADER_STAGE_TASK)
		desc.base.next = &task.base;
	crgpu_shader_module module = NULL;
	const CR_RESULT sr         = crgpu_shader_module_create(device, &desc, &module);
	if (sr != CR_SUCCESS)
		fprintf(stderr, "  module %s: %s\n", name, cr_result_str(sr));
	CHECK(sr == CR_SUCCESS);
	return module;
}

static crgpu_graphics_pipeline_desc ts_desc(crgpu_shader_module task, crgpu_shader_module mesh, crgpu_shader_module fragment, const char *name) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name                  = name;
	desc.task_module                 = task;
	desc.mesh_module                 = mesh;
	desc.fragment_module             = fragment;
	desc.primitive_topology          = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                   = CRGPU_CULL_MODE_NONE;
	desc.front_face_ccw              = true;
	desc.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count      = 1;
	return desc;
}

static void record_task_draw(crgpu_command_list cmd, void *context) {
	ts_run *r = (ts_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view   = r->view;
	pass.color_attachments[0].load_op      = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op     = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count            = 1;
	pass.width                             = TS_SIZE;
	pass.height                            = TS_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)TS_SIZE, (float)TS_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)TS_SIZE, (float)TS_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->pipeline);
	CHECK(crgpu_command_list_dispatch_mesh(cmd, r->groups, 1, 1) == CR_SUCCESS);
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier_view(cmd, r->view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = TS_SIZE;
	copy.height            = TS_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->readback, &copy) == CR_SUCCESS);
}

// Draws with [task] and [mesh] over [groups] task workgroups, then reads
// every cell's middle: cell c drawn in its colour where [drawn] says, or
// [green] for cell 0 alone; the clear colour elsewhere. 1 when any is
// wrong.
static uint32_t ts_draw(ts_run *r, crgpu_shader_module task, crgpu_shader_module mesh, uint32_t groups, bool (*drawn)(uint32_t cell), bool green,
                        const char *what) {
	if (!task || !mesh || !r->fragment)
		return 1;
	const crgpu_graphics_pipeline_desc desc = ts_desc(task, mesh, r->fragment, what);
	r->pipeline                             = NULL;
	const CR_RESULT sr                      = crgpu_graphics_pipeline_create(r->device, &desc, &r->pipeline);
	if (sr != CR_SUCCESS)
		fprintf(stderr, "  %s: pipeline %s\n", what, cr_result_str(sr));
	CHECK(sr == CR_SUCCESS);
	if (!r->pipeline)
		return 1;
	r->groups = groups;
	run_once(r->queue, r->allocator, r->cmd, record_task_draw, r);
	crgpu_graphics_pipeline_destroy(r->pipeline);
	r->pipeline = NULL;

	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->readback, 0, r->total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return 1;
	CHECK(crgpu_buffer_invalidate(r->readback, 0, r->total) == CR_SUCCESS);
	uint32_t wrong = 0;
	for (uint32_t c = 0; c < TS_CELLS; ++c) {
		const uint32_t x = (c % TS_COLUMNS) * (TS_SIZE / TS_COLUMNS) + TS_SIZE / TS_COLUMNS / 2;
		const uint32_t y = (c / TS_COLUMNS) * (TS_SIZE / TS_ROWS) + TS_SIZE / TS_ROWS / 2;
		const uint8_t *p = (const uint8_t *)mapped + (size_t)y * r->pitch + (size_t)x * 4;
		int want[4]      = {0, 0, 0, 0};
		if (green && c == 0) {
			want[1] = 255;
			want[3] = 255;
		} else if (drawn && drawn(c)) {
			want[0] = (int)((c % TS_COLUMNS) * 17);
			want[1] = (int)((c / TS_COLUMNS) * 36);
			want[2] = 255;
			want[3] = 255;
		}
		if (p[0] != want[0] || p[1] != want[1] || p[2] != want[2] || p[3] != want[3]) {
			if (wrong == 0)
				fprintf(stderr, "  %s: cell %u is (%u, %u, %u, %u), expected (%d, %d, %d, %d)\n", what, c, p[0], p[1], p[2], p[3], want[0], want[1],
				        want[2], want[3]);
			++wrong;
		}
	}
	crgpu_buffer_unmap(r->readback);
	if (wrong)
		fprintf(stderr, "  %s: %u of %u cells wrong\n", what, wrong, TS_CELLS);
	return wrong != 0;
}

static bool ts_odd(uint32_t cell) { return (cell & 1u) != 0; }
static bool ts_square(uint32_t cell) { return cell == 34 || cell == 35 || cell == 50 || cell == 51; }

static bool ts_setup(ts_run *r, crgpu_adapter adapter) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.required_features  = CRGPU_FEATURE_MESH_SHADING | CRGPU_FEATURE_TASK_SHADING;
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 16;
	desc.max_samplers       = 4;
	desc.debug_name         = "crgpu_objects_test task shaders";
	CHECK(crgpu_device_create(adapter, &desc, &r->device) == CR_SUCCESS);
	if (!r->device)
		return false;
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type   = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	memset(&r->limits, 0, sizeof(r->limits));
	r->limits.base.type    = CR_STRUCT_TYPE_GPU_TASK_SHADING_LIMITS;
	properties.base.next   = &r->limits.base;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	r->fragment  = make_module(r->device, &crgpu_test_objects_task_color_frag, "task colour fragment");
	r->cull_task = ts_module(r->device, &crgpu_test_objects_task_cull_task, TS_CULL_PAYLOAD, "task cull task");
	r->cull_mesh = ts_module(r->device, &crgpu_test_objects_task_cull_mesh, 0, "task cull mesh");
	r->grid_task = ts_module(r->device, &crgpu_test_objects_task_grid_task, TS_GRID_PAYLOAD, "task grid task");
	r->grid_mesh = ts_module(r->device, &crgpu_test_objects_task_grid_mesh, 0, "task grid mesh");
	r->big_task  = ts_module(r->device, &crgpu_test_objects_task_big_task, TS_BIG_PAYLOAD, "task big task");
	r->big_mesh  = ts_module(r->device, &crgpu_test_objects_task_big_mesh, 0, "task big mesh");
	CHECK(crgpu_command_queue_get(r->device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r->queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(r->device, &allocator_desc, &r->allocator) == CR_SUCCESS);
	if (r->allocator)
		CHECK(crgpu_command_list_create(r->allocator, &r->cmd) == CR_SUCCESS);
	crgpu_image_desc image;
	memset(&image, 0, sizeof(image));
	image.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	image.usage              = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	image.type               = CRGPU_IMAGE_TYPE_2D;
	image.format             = CRGPU_FORMAT_R8G8B8A8_UNORM;
	image.clear_value.format = CRGPU_FORMAT_R8G8B8A8_UNORM;
	image.width              = TS_SIZE;
	image.height             = TS_SIZE;
	image.depth              = 1;
	image.array_layers       = 1;
	image.mip_levels         = 1;
	image.debug_name         = "task shaders target";
	CHECK(crgpu_image_create(r->device, &image, &r->target) == CR_SUCCESS);
	if (!r->target || !r->cmd)
		return false;
	r->view = make_image_view(r->target, CRGPU_IMAGE_ASPECT_COLOR);
	crgpu_image_get_buffer_copy_size(r->target, 0, &r->pitch, &r->total);
	r->readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->total, NULL);
	return r->view && r->readback;
}

static void ts_teardown(ts_run *r) {
	crgpu_buffer_destroy(r->readback);
	crgpu_image_view_destroy(r->view);
	crgpu_image_destroy(r->target);
	crgpu_command_list_destroy(r->cmd);
	crgpu_command_allocator_destroy(r->allocator);
	crgpu_shader_module_destroy(r->big_mesh);
	crgpu_shader_module_destroy(r->big_task);
	crgpu_shader_module_destroy(r->grid_mesh);
	crgpu_shader_module_destroy(r->grid_task);
	crgpu_shader_module_destroy(r->cull_mesh);
	crgpu_shader_module_destroy(r->cull_task);
	crgpu_shader_module_destroy(r->fragment);
	crgpu_device_destroy(r->device);
	memset(r, 0, sizeof(*r));
}

// One crgpu_shader_module_create() refusal of test 7: [desc] refused with
// [want], out_module left alone.
static void ts_module_is(crgpu_device device, const crgpu_shader_module_desc *desc, CR_RESULT want, const char *what, uint32_t *n) {
	crgpu_shader_module marker = (crgpu_shader_module)(uintptr_t)1;
	const CR_RESULT sr         = crgpu_shader_module_create(device, desc, &marker);
	if (sr != want)
		fprintf(stderr, "  task module, %s: %s, expected %s\n", what, cr_result_str(sr), cr_result_str(want));
	CHECK(sr == want);
	CHECK(marker == (crgpu_shader_module)(uintptr_t)1);
	*n += sr == want;
}

static void ts_pipeline_is(crgpu_device device, const crgpu_graphics_pipeline_desc *desc, CR_RESULT want, const char *what, uint32_t *n) {
	crgpu_graphics_pipeline pipeline = NULL;
	const CR_RESULT sr               = crgpu_graphics_pipeline_create(device, desc, &pipeline);
	if (sr != want)
		fprintf(stderr, "  task pipeline, %s: %s, expected %s\n", what, cr_result_str(sr), cr_result_str(want));
	CHECK(sr == want);
	CHECK((sr == CR_SUCCESS) == (pipeline != NULL));
	crgpu_graphics_pipeline_destroy(pipeline);
	*n += sr == want;
}

static void record_task_counts(crgpu_command_list cmd, void *context) {
	ts_run *r = (ts_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = r->view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count          = 1;
	pass.width                           = TS_SIZE;
	pass.height                          = TS_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)TS_SIZE, (float)TS_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)TS_SIZE, (float)TS_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->pipeline);
	// The approved draw and dispatch checks' rule, a task pipeline bound:
	// each count at most 65535, their product at most 1024; a 0 records
	// nothing, after every check.
	CHECK(crgpu_command_list_dispatch_mesh(cmd, 65536, 1, 1) == CR_RESULT_GPU_DISPATCH_GROUP_COUNT);
	CHECK(crgpu_command_list_dispatch_mesh(cmd, 1, 1, 65536) == CR_RESULT_GPU_DISPATCH_GROUP_COUNT);
	CHECK(crgpu_command_list_dispatch_mesh(cmd, 1025, 1, 1) == CR_RESULT_GPU_DISPATCH_GROUP_COUNT);
	CHECK(crgpu_command_list_dispatch_mesh(cmd, 32, 32, 2) == CR_RESULT_GPU_DISPATCH_GROUP_COUNT);
	CHECK(crgpu_command_list_dispatch_mesh(cmd, 0, 65536, 1) == CR_RESULT_GPU_DISPATCH_GROUP_COUNT);
	CHECK(crgpu_command_list_dispatch_mesh(cmd, 0, 1, 1) == CR_SUCCESS);
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier_view(cmd, r->view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
}

// Test 7 on a device without task shading: a task module refused, with
// its desc or without, by the mesh code on [device] without mesh shading
// ([mesh] false) and by the task code with it. A 0 in the workgroup size is
// the workgroup check's, before either.
static uint32_t ts_feature_refusals(crgpu_device device, bool mesh) {
	uint32_t n = 0;
	crgpu_shader_module_task_desc task;
	memset(&task, 0, sizeof(task));
	task.base.type                = CR_STRUCT_TYPE_GPU_SHADER_MODULE_TASK_DESC;
	task.payload_size             = TS_CULL_PAYLOAD;
	const CR_RESULT want          = mesh ? CR_RESULT_GPU_FEATURE_NOT_SUPPORTED : CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED;
	crgpu_shader_module_desc desc = crgpu_test_module_desc(&crgpu_test_objects_task_cull_task, test_shader_format, "refused");
	desc.base.next                = &task.base;
	ts_module_is(device, &desc, want, mesh ? "a device with mesh shading alone" : "a device with no mesh shading", &n);
	desc.base.next = NULL;
	ts_module_is(device, &desc, want, mesh ? "a device with mesh shading alone, no desc" : "a device with no mesh shading, no desc", &n);
	desc.base.next         = &task.base;
	desc.workgroup_size[1] = 0;
	ts_module_is(device, &desc, CR_RESULT_GPU_INVALID_WORKGROUP_SIZE, "a 0 in the workgroup size", &n);
	return n;
}

// Test 7 on the task device: each refusal in the contract's order.
static uint32_t ts_refusals(ts_run *r) {
	uint32_t n = 0;
	crgpu_shader_module_desc desc;
	crgpu_shader_module_task_desc task, second;
	memset(&task, 0, sizeof(task));
	task.base.type                     = CR_STRUCT_TYPE_GPU_SHADER_MODULE_TASK_DESC;
	task.payload_size                  = TS_CULL_PAYLOAD;
	second                             = task;
	const crgpu_test_shader *cull_task = &crgpu_test_objects_task_cull_task;

	// The chain: another struct, the desc on a mesh module, the desc twice;
	// each before out_module's own check.
	crgpu_graphics_pipeline_color_write_desc stranger;
	memset(&stranger, 0, sizeof(stranger));
	stranger.base.type = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_COLOR_WRITE_DESC;
	desc               = crgpu_test_module_desc(cull_task, test_shader_format, "refused");
	desc.base.next     = &stranger.base;
	ts_module_is(r->device, &desc, CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, "another struct chained", &n);
	desc           = crgpu_test_module_desc(&crgpu_test_objects_task_cull_mesh, test_shader_format, "refused");
	desc.base.next = &task.base;
	ts_module_is(r->device, &desc, CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, "its desc on a mesh module", &n);
	desc           = crgpu_test_module_desc(cull_task, test_shader_format, "refused");
	desc.base.next = &task.base;
	task.base.next = &second.base;
	ts_module_is(r->device, &desc, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "its desc twice", &n);
	CHECK(crgpu_shader_module_create(r->device, &desc, NULL) == CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN);
	++n;
	task.base.next = NULL;

	// No desc; its payload above the limit, and not a multiple of 4; the
	// workgroup over the invocations, and one whose product overflows 32
	// bits.
	desc = crgpu_test_module_desc(cull_task, test_shader_format, "refused");
	ts_module_is(r->device, &desc, CR_RESULT_NULL_DESC, "no desc chained", &n);
	desc.base.next    = &task.base;
	task.payload_size = r->limits.max_task_payload_size + 4;
	ts_module_is(r->device, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, "a payload above the limit", &n);
	task.payload_size = 6;
	ts_module_is(r->device, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, "a payload not a multiple of 4", &n);
	task.payload_size      = TS_CULL_PAYLOAD;
	desc.workgroup_size[0] = r->limits.max_task_workgroup_invocations;
	desc.workgroup_size[1] = 2;
	ts_module_is(r->device, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, "a workgroup over the invocations", &n);
	desc.workgroup_size[0] = UINT32_MAX;
	desc.workgroup_size[1] = UINT32_MAX;
	desc.workgroup_size[2] = UINT32_MAX;
	ts_module_is(r->device, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, "a workgroup whose product overflows 32 bits", &n);
	// The largest payload and workgroup, and no payload, are taken. The
	// code declares neither size (a size other than the shader's is
	// undefined), so these modules go in no pipeline.
	desc                        = crgpu_test_module_desc(cull_task, test_shader_format, "largest");
	desc.base.next              = &task.base;
	desc.workgroup_size[0]      = r->limits.max_task_workgroup_invocations;
	task.payload_size           = r->limits.max_task_payload_size;
	crgpu_shader_module largest = NULL;
	CHECK(crgpu_shader_module_create(r->device, &desc, &largest) == CR_SUCCESS);
	n += largest != NULL;
	crgpu_shader_module_destroy(largest);
	largest                = NULL;
	task.payload_size      = 0;
	desc.workgroup_size[0] = 32;
	CHECK(crgpu_shader_module_create(r->device, &desc, &largest) == CR_SUCCESS);
	n += largest != NULL;
	crgpu_shader_module_destroy(largest);

	// The pipeline: task_module without mesh_module (a vertex pipeline); a
	// task_module of the mesh stage; then made.
	crgpu_shader_module vertex     = make_module(r->device, &crgpu_test_objects_clip_vert, "task refusals vertex");
	crgpu_graphics_pipeline_desc d = ts_desc(r->cull_task, NULL, r->fragment, "refused");
	d.vertex_module                = vertex;
	ts_pipeline_is(r->device, &d, CR_RESULT_GPU_INVALID_SHADER_STAGE, "task_module without mesh_module", &n);
	d = ts_desc(r->cull_mesh, r->cull_mesh, r->fragment, "refused");
	ts_pipeline_is(r->device, &d, CR_RESULT_GPU_INVALID_SHADER_STAGE, "a task_module of the mesh stage", &n);
	d = ts_desc(r->cull_task, r->cull_mesh, r->fragment, "made");
	ts_pipeline_is(r->device, &d, CR_SUCCESS, "a task pipeline", &n);
	crgpu_shader_module_destroy(vertex);

	// dispatch_mesh's counts, a task pipeline bound.
	r->pipeline = NULL;
	CHECK(crgpu_graphics_pipeline_create(r->device, &d, &r->pipeline) == CR_SUCCESS);
	if (r->pipeline) {
		run_once(r->queue, r->allocator, r->cmd, record_task_counts, r);
		crgpu_graphics_pipeline_destroy(r->pipeline);
		r->pipeline = NULL;
		n += 6;
	}
	return n;
}

// A device of [features] on [adapter], for the refusals.
static crgpu_device ts_device(crgpu_adapter adapter, CRGPU_FEATURES features, const char *name) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.required_features  = features;
	desc.direct_queue_count = 1;
	desc.debug_name         = name;
	crgpu_device device     = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	return device;
}

// Card S93 on one adapter: tests 4 to 7 where it has task shading; on a
// device with neither feature and on one with mesh shading alone, the
// task stage refused.
static void test_task_shaders(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	uint32_t n          = 0;
	crgpu_device device = ts_device(adapter, 0, "crgpu_objects_test task shaders, no feature");
	if (device)
		n += ts_feature_refusals(device, false);
	crgpu_device_destroy(device);
	if (supported & CRGPU_FEATURE_MESH_SHADING) {
		device = ts_device(adapter, CRGPU_FEATURE_MESH_SHADING, "crgpu_objects_test task shaders, mesh alone");
		if (device)
			n += ts_feature_refusals(device, true);
		crgpu_device_destroy(device);
	}
	if (!(supported & CRGPU_FEATURE_TASK_SHADING)) {
		printf("crgpu_objects_test: the adapter has no task shading: tests 4 to 6 not run; %u refusals as the contract orders\n", n);
		return;
	}
	ts_run r;
	memset(&r, 0, sizeof(r));
	if (ts_setup(&r, adapter)) {
		uint32_t wrong = 0;
		// 4: four task workgroups of 32, each launching a mesh workgroup per
		// odd invocation, in the payload's colour.
		wrong += ts_draw(&r, r.cull_task, r.cull_mesh, 4, ts_odd, false, "a task stage culling");
		// 5: a task workgroup launching none, one launching 2 x 2 x 1.
		wrong += ts_draw(&r, r.grid_task, r.grid_mesh, 2, ts_square, false, "none and a 2 x 2 grid");
		// 6: the largest payload, its first and last words read. The shader
		// declares 16384 bytes, every API's floor; an adapter reporting more
		// is told so.
		if (r.limits.max_task_payload_size != TS_BIG_PAYLOAD)
			printf("crgpu_objects_test: the adapter's payload limit is %u bytes; the payload test runs %u, every API's floor\n",
			       (unsigned)r.limits.max_task_payload_size, TS_BIG_PAYLOAD);
		wrong += ts_draw(&r, r.big_task, r.big_mesh, 1, NULL, true, "the largest payload");
		CHECK(wrong == 0);
		printf("crgpu_objects_test: task shaders: culling, none and a grid, a %u-byte payload: %u wrong\n", TS_BIG_PAYLOAD, wrong);
		n += ts_refusals(&r);
		printf("crgpu_objects_test: task shaders: %u refusals and acceptances as the contract orders\n", n);
	} else {
		CHECK(!"the task shader tests' objects were made");
	}
	ts_teardown(&r);
}

// ---- Immutable samplers and the border colour (card S90) -------------------

// A 2 x 2 R8G8B8A8_UNORM texture whose left column is 0.2 in every channel
// and right column 0.6 (51 and 153), and a 2 x 2 D32_FLOAT one cleared to
// 0.25, read by compute dispatches through samplers written into a set and
// through a layout's own. What each read gives is in its shader's comment.
#define IS_LEFT 0.2f
#define IS_LINEAR (0.2f + 0.4f * (0.6f - 0.2f)) // u = 0.45, between the columns
#define IS_OUT_BYTES 64u

typedef struct is_run {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	crgpu_shader_module border, compare, immutable, set1;
	crgpu_image texture, depth;
	crgpu_image_view texture_view, depth_view;
	// [out] the dispatches write; [other] a write a refused call must not
	// make points at; [zeros] what [out] is filled with before each.
	crgpu_buffer out, other, zeros, readback;
	crgpu_descriptor_pool pool;
	crgpu_descriptor_set_layout written; // texture, buffer, a written sampler
	uint32_t wrong;
} is_run;

static const float is_colours[4][4] = {
    {0.0f, 0.0f, 0.0f, 0.0f}, // (not a colour)
    {0.0f, 0.0f, 0.0f, 0.0f}, // CRGPU_BORDER_COLOR_TRANSPARENT_BLACK
    {0.0f, 0.0f, 0.0f, 1.0f}, // CRGPU_BORDER_COLOR_OPAQUE_BLACK
    {1.0f, 1.0f, 1.0f, 1.0f}, // CRGPU_BORDER_COLOR_OPAQUE_WHITE
};

static crgpu_sampler_desc is_sampler_desc(CRGPU_FILTER filter, CRGPU_ADDRESS_MODE mode, CRGPU_BORDER_COLOR colour) {
	crgpu_sampler_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type      = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	desc.mag_filter     = filter;
	desc.min_filter     = filter;
	desc.mipmap_filter  = CRGPU_FILTER_NEAREST;
	desc.address_mode_u = mode;
	desc.address_mode_v = mode;
	desc.address_mode_w = mode;
	desc.max_lod        = 0.0f;
	desc.max_anisotropy = 1.0f;
	desc.border_color   = colour;
	return desc;
}

static crgpu_descriptor_binding_desc is_binding(uint32_t binding, CRGPU_DESCRIPTOR_TYPE type, uint32_t count) {
	crgpu_descriptor_binding_desc b;
	b.binding         = binding;
	b.descriptor_type = type;
	b.count           = count;
	b.stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	return b;
}

// A layout of [bindings], [chain] on its base, made or refused as [want]; a
// refused one leaves the output as it was (NULL).
static crgpu_descriptor_set_layout is_layout(crgpu_device device, const crgpu_descriptor_binding_desc *bindings, uint32_t count,
                                             const CR_STRUCT_BASE *chain, CR_RESULT want, const char *what) {
	crgpu_descriptor_set_layout_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	desc.base.next = chain;
	for (uint32_t i = 0; i < count && i < CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET; ++i)
		desc.bindings[i] = bindings[i];
	desc.binding_count                 = count;
	desc.debug_name                    = what;
	crgpu_descriptor_set_layout layout = NULL;
	const CR_RESULT got                = crgpu_descriptor_set_layout_create(device, &desc, &layout);
	if (got != want) {
		fprintf(stderr, "  %s: %s, expected %s\n", what, cr_result_str(got), cr_result_str(want));
		++failures;
	}
	if (want != CR_SUCCESS) {
		CHECK(layout == NULL);
		crgpu_descriptor_set_layout_destroy(layout);
		layout = NULL;
	}
	return layout;
}

// The written layout's bindings: the texture, the buffer, a sampler.
static void is_written_bindings(crgpu_descriptor_binding_desc out[3]) {
	out[0] = is_binding(0, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1);
	out[1] = is_binding(1, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
	out[2] = is_binding(2, CRGPU_DESCRIPTOR_TYPE_SAMPLER, 1);
}

// objects_border_comp's layout with binding 2's sampler the layout's own.
static crgpu_descriptor_set_layout is_border_layout(crgpu_device device, const crgpu_sampler_desc *sampler, const char *what) {
	crgpu_descriptor_binding_desc bindings[3];
	is_written_bindings(bindings);
	crgpu_immutable_sampler_binding entry = {2, sampler};
	crgpu_descriptor_set_layout_immutable_samplers_desc immutable;
	memset(&immutable, 0, sizeof(immutable));
	immutable.base.type   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_IMMUTABLE_SAMPLERS_DESC;
	immutable.entry_count = 1;
	immutable.entries     = &entry;
	return is_layout(device, bindings, 3, &immutable.base, CR_SUCCESS, what);
}

static crgpu_compute_pipeline is_pipeline(crgpu_device device, crgpu_shader_module module, const crgpu_descriptor_set_layout *layouts, uint32_t count,
                                          const char *what) {
	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type      = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.compute_module = module;
	for (uint32_t i = 0; i < count; ++i)
		desc.descriptor_set_layouts[i] = layouts[i];
	desc.descriptor_set_layout_count = count;
	desc.debug_name                  = what;
	crgpu_compute_pipeline pipeline  = NULL;
	if (module && layouts[count - 1])
		CHECK(crgpu_compute_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

static crgpu_descriptor_set is_set(is_run *r, crgpu_descriptor_set_layout layout) {
	crgpu_descriptor_set_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type           = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
	desc.pool                = r->pool;
	desc.set_layouts[0]      = layout;
	desc.set_count           = 1;
	crgpu_descriptor_set set = NULL;
	if (layout)
		CHECK(crgpu_descriptor_set_create(r->device, &desc, &set) == CR_SUCCESS);
	return set;
}

static crgpu_write_descriptor_set is_write(crgpu_descriptor_set set, uint32_t binding, CRGPU_DESCRIPTOR_TYPE type) {
	crgpu_write_descriptor_set w;
	memset(&w, 0, sizeof(w));
	w.base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
	w.dst_set          = set;
	w.dst_binding      = binding;
	w.descriptor_count = 1;
	w.descriptor_type  = type;
	return w;
}

// The texture at binding 0 ([view] in [layout]), the run's output buffer at
// 1, and [sampler] at 2 unless it is NULL.
static void is_fill(is_run *r, crgpu_descriptor_set set, crgpu_image_view view, crgpu_sampler sampler) {
	if (!set)
		return;
	static const crgpu_descriptor_image_info none = {NULL, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY};
	crgpu_descriptor_image_info image             = none;
	image.image_view                              = view;
	crgpu_descriptor_buffer_info buffer           = {r->out, 0, IS_OUT_BYTES};
	crgpu_write_descriptor_set writes[3];
	writes[0]             = is_write(set, 0, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	writes[0].image_info  = &image;
	writes[1]             = is_write(set, 1, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	writes[1].buffer_info = &buffer;
	writes[2]             = is_write(set, 2, CRGPU_DESCRIPTOR_TYPE_SAMPLER);
	writes[2].sampler     = sampler;
	crgpu_device_update_descriptor_sets(r->device, writes, sampler ? 3 : 2);
}

static void is_buffer_barrier(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier barrier;
	memset(&barrier, 0, sizeof(barrier));
	barrier.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	barrier.buffer       = buffer;
	barrier.state_before = before;
	barrier.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &barrier, 1, NULL, 0);
}

// [out] filled with zeros, [pipeline] over [sets] dispatched once, and
// [out] read back into [got] (IS_OUT_BYTES); [other] read back into
// [got_other] too when that isn't NULL.
static void is_dispatch(is_run *r, crgpu_compute_pipeline pipeline, const crgpu_descriptor_set *sets, uint32_t set_count, float got[16],
                        float got_other[16]) {
	memset(got, 0xff, IS_OUT_BYTES);
	if (!pipeline)
		return;
	for (uint32_t i = 0; i < set_count; ++i)
		if (!sets[i])
			return;
	CHECK(crgpu_command_allocator_reset(r->allocator) == CR_SUCCESS);
	crgpu_command_list_begin(r->cmd);
	is_buffer_barrier(r->cmd, r->out, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	crgpu_command_list_copy_buffer(r->cmd, r->zeros, r->out, 0, 0, IS_OUT_BYTES);
	is_buffer_barrier(r->cmd, r->out, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_bind_compute_pipeline(r->cmd, pipeline);
	crgpu_command_list_bind_compute_descriptor_sets(r->cmd, pipeline, 0, sets, set_count);
	CHECK(crgpu_command_list_dispatch(r->cmd, 1, 1, 1) == CR_SUCCESS);
	is_buffer_barrier(r->cmd, r->out, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_copy_buffer(r->cmd, r->out, r->readback, 0, 0, IS_OUT_BYTES);
	if (got_other) {
		is_buffer_barrier(r->cmd, r->other, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(r->cmd, r->other, r->readback, 0, IS_OUT_BYTES, IS_OUT_BYTES);
	}
	crgpu_command_list_end(r->cmd);
	CHECK(crgpu_command_queue_submit_lists(r->queue, &r->cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(r->queue);
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->readback, 0, 2 * IS_OUT_BYTES, &mapped) == CR_SUCCESS);
	if (mapped) {
		CHECK(crgpu_buffer_invalidate(r->readback, 0, 2 * IS_OUT_BYTES) == CR_SUCCESS);
		memcpy(got, mapped, IS_OUT_BYTES);
		if (got_other)
			memcpy(got_other, (const uint8_t *)mapped + IS_OUT_BYTES, IS_OUT_BYTES);
		crgpu_buffer_unmap(r->readback);
	}
}

// Four floats of [got] from [at] against [want], within 0.02.
static void is_expect(is_run *r, const float *got, uint32_t at, const float want[4], const char *what) {
	for (uint32_t i = 0; i < 4; ++i)
		if (!(fabsf(got[at + i] - want[i]) <= 0.02f)) {
			fprintf(stderr, "  %s: component %u is %g, expected %g\n", what, i, (double)got[at + i], (double)want[i]);
			++r->wrong;
			return;
		}
}

static void is_expect_value(is_run *r, const float *got, uint32_t at, float want, const char *what) {
	const float four[4] = {want, want, want, want};
	is_expect(r, got, at, four, what);
}

// Test 1: each colour read outside the texture, through a sampler made
// alone and through a layout's own; inside it the nearest texel.
static void is_test_border_colours(is_run *r) {
	const crgpu_descriptor_set_layout written[1] = {r->written};
	crgpu_compute_pipeline alone                 = is_pipeline(r->device, r->border, written, 1, "border, a written sampler");
	for (CRGPU_BORDER_COLOR c = CRGPU_BORDER_COLOR_TRANSPARENT_BLACK; c <= CRGPU_BORDER_COLOR_OPAQUE_WHITE; ++c) {
		const crgpu_sampler_desc desc = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER, c);
		char what[64];
		snprintf(what, sizeof(what), "border colour %u, sampler alone", (unsigned)c);
		crgpu_sampler sampler = NULL;
		CHECK(crgpu_sampler_create(r->device, &desc, &sampler) == CR_SUCCESS);
		crgpu_descriptor_pool_reset(r->pool);
		crgpu_descriptor_set set = is_set(r, r->written);
		is_fill(r, set, r->texture_view, sampler);
		float got[16];
		is_dispatch(r, alone, &set, 1, got, NULL);
		is_expect(r, got, 0, is_colours[c], what);
		is_expect(r, got, 4, is_colours[c], what);
		is_expect_value(r, got, 8, IS_LEFT, what);

		snprintf(what, sizeof(what), "border colour %u, immutable", (unsigned)c);
		crgpu_descriptor_set_layout layout = is_border_layout(r->device, &desc, what);
		crgpu_compute_pipeline own         = is_pipeline(r->device, r->border, &layout, 1, what);
		crgpu_descriptor_pool_reset(r->pool);
		set = is_set(r, layout);
		is_fill(r, set, r->texture_view, NULL);
		is_dispatch(r, own, &set, 1, got, NULL);
		is_expect(r, got, 0, is_colours[c], what);
		is_expect(r, got, 4, is_colours[c], what);
		is_expect_value(r, got, 8, IS_LEFT, what);
		crgpu_descriptor_pool_reset(r->pool);
		crgpu_compute_pipeline_destroy(own);
		crgpu_descriptor_set_layout_destroy(layout);
		crgpu_sampler_destroy(sampler);
	}
	crgpu_compute_pipeline_destroy(alone);
}

// Test 2: a comparison sampler reads the border as a depth: 1 (opaque
// white) passes 0.5 <= 1, 0 (transparent black) fails; inside the cleared
// 0.25 fails. Alone and as the layout's own.
static void is_test_border_compare(is_run *r) {
	const crgpu_descriptor_set_layout written[1] = {r->written};
	crgpu_compute_pipeline alone                 = is_pipeline(r->device, r->compare, written, 1, "border compare, a written sampler");
	const CRGPU_BORDER_COLOR colours[2]          = {CRGPU_BORDER_COLOR_OPAQUE_WHITE, CRGPU_BORDER_COLOR_TRANSPARENT_BLACK};
	for (uint32_t i = 0; i < 2; ++i) {
		crgpu_sampler_desc desc = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER, colours[i]);
		desc.compare_enable     = true;
		desc.compare_op         = CRGPU_COMPARE_OP_LESS_OR_EQUAL;
		const float want        = colours[i] == CRGPU_BORDER_COLOR_OPAQUE_WHITE ? 1.0f : 0.0f;
		char what[64];
		snprintf(what, sizeof(what), "compared border %u, sampler alone", (unsigned)colours[i]);
		crgpu_sampler sampler = NULL;
		CHECK(crgpu_sampler_create(r->device, &desc, &sampler) == CR_SUCCESS);
		crgpu_descriptor_pool_reset(r->pool);
		crgpu_descriptor_set set = is_set(r, r->written);
		is_fill(r, set, r->depth_view, sampler);
		float got[16];
		is_dispatch(r, alone, &set, 1, got, NULL);
		if (!(fabsf(got[0] - want) <= 1e-3f && fabsf(got[1]) <= 1e-3f)) {
			fprintf(stderr, "  %s: %g outside and %g inside, expected %g and 0\n", what, (double)got[0], (double)got[1], (double)want);
			++r->wrong;
		}

		snprintf(what, sizeof(what), "compared border %u, immutable", (unsigned)colours[i]);
		crgpu_descriptor_set_layout layout = is_border_layout(r->device, &desc, what);
		crgpu_compute_pipeline own         = is_pipeline(r->device, r->compare, &layout, 1, what);
		crgpu_descriptor_pool_reset(r->pool);
		set = is_set(r, layout);
		is_fill(r, set, r->depth_view, NULL);
		is_dispatch(r, own, &set, 1, got, NULL);
		if (!(fabsf(got[0] - want) <= 1e-3f && fabsf(got[1]) <= 1e-3f)) {
			fprintf(stderr, "  %s: %g outside and %g inside, expected %g and 0\n", what, (double)got[0], (double)got[1], (double)want);
			++r->wrong;
		}
		crgpu_descriptor_pool_reset(r->pool);
		crgpu_compute_pipeline_destroy(own);
		crgpu_descriptor_set_layout_destroy(layout);
		crgpu_sampler_destroy(sampler);
	}
	crgpu_compute_pipeline_destroy(alone);
}

// objects_immutable_comp's layout: declared out of binding order, both
// sampler bindings listed (the combined one first): binding 2 point and
// linear, clamped to the edge; binding 4 point, opaque white outside.
typedef struct is_immutable {
	crgpu_descriptor_binding_desc bindings[4];
	crgpu_sampler_desc samplers[2], combined;
	crgpu_immutable_sampler_binding entries[2];
	crgpu_descriptor_set_layout_immutable_samplers_desc desc;
} is_immutable;

static void is_immutable_init(is_immutable *m) {
	memset(m, 0, sizeof(*m));
	m->bindings[0]         = is_binding(4, CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
	m->bindings[1]         = is_binding(1, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
	m->bindings[2]         = is_binding(2, CRGPU_DESCRIPTOR_TYPE_SAMPLER, 2);
	m->bindings[3]         = is_binding(0, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1);
	m->samplers[0]         = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE, 0);
	m->samplers[1]         = is_sampler_desc(CRGPU_FILTER_LINEAR, CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE, 0);
	m->combined            = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER, CRGPU_BORDER_COLOR_OPAQUE_WHITE);
	m->entries[0].binding  = 4;
	m->entries[0].samplers = &m->combined;
	m->entries[1].binding  = 2;
	m->entries[1].samplers = m->samplers;
	m->desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_IMMUTABLE_SAMPLERS_DESC;
	m->desc.entry_count    = 2;
	m->desc.entries        = m->entries;
}

// Only the images and the buffer written: the combined write's sampler
// NULL.
static void is_fill_immutable(is_run *r, crgpu_descriptor_set set) {
	if (!set)
		return;
	crgpu_descriptor_image_info image   = {r->texture_view, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY};
	crgpu_descriptor_buffer_info buffer = {r->out, 0, IS_OUT_BYTES};
	crgpu_write_descriptor_set writes[3];
	writes[0]             = is_write(set, 0, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	writes[0].image_info  = &image;
	writes[1]             = is_write(set, 1, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	writes[1].buffer_info = &buffer;
	writes[2]             = is_write(set, 4, CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
	writes[2].image_info  = &image;
	crgpu_device_update_descriptor_sets(r->device, writes, 3);
}

static void is_expect_immutable(is_run *r, const float got[16], const char *what) {
	is_expect_value(r, got, 0, IS_LEFT, what);
	is_expect_value(r, got, 4, IS_LINEAR, what);
	is_expect(r, got, 8, is_colours[CRGPU_BORDER_COLOR_OPAQUE_WHITE], what);
}

// Tests 3 and 4: the layout's samplers read back through two pipelines,
// a set made again, then in set 1 beside a set 0 with a sampler written;
// last, a SAMPLER write to the listed binding refused with the valid write
// after it.
static void is_test_immutable(is_run *r) {
	is_immutable m;
	is_immutable_init(&m);
	crgpu_descriptor_set_layout layout = is_layout(r->device, m.bindings, 4, &m.desc.base, CR_SUCCESS, "immutable samplers");
	// The descs are read during the call only.
	memset(&m, 0xcd, sizeof(m));
	crgpu_compute_pipeline first  = is_pipeline(r->device, r->immutable, &layout, 1, "immutable samplers, first");
	crgpu_compute_pipeline second = is_pipeline(r->device, r->immutable, &layout, 1, "immutable samplers, second");
	float got[16], other[16];

	crgpu_descriptor_pool_reset(r->pool);
	crgpu_descriptor_set set = is_set(r, layout);
	is_fill_immutable(r, set);
	is_dispatch(r, first, &set, 1, got, NULL);
	is_expect_immutable(r, got, "immutable samplers, first pipeline");
	is_dispatch(r, second, &set, 1, got, NULL);
	is_expect_immutable(r, got, "immutable samplers, second pipeline");
	crgpu_descriptor_pool_reset(r->pool);
	set = is_set(r, layout);
	is_fill_immutable(r, set);
	is_dispatch(r, first, &set, 1, got, NULL);
	is_expect_immutable(r, got, "immutable samplers, a set made again");

	// Set 1, beside a set 0 whose point sampler is written.
	crgpu_sampler_desc point_desc = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE, 0);
	crgpu_sampler point           = NULL;
	CHECK(crgpu_sampler_create(r->device, &point_desc, &point) == CR_SUCCESS);
	const crgpu_descriptor_set_layout both[2] = {r->written, layout};
	crgpu_compute_pipeline in_set1            = is_pipeline(r->device, r->set1, both, 2, "immutable samplers in set 1");
	crgpu_descriptor_pool_reset(r->pool);
	crgpu_descriptor_set sets[2] = {is_set(r, r->written), is_set(r, layout)};
	is_fill(r, sets[0], r->texture_view, point);
	is_fill_immutable(r, sets[1]);
	is_dispatch(r, in_set1, sets, 2, got, NULL);
	is_expect_value(r, got, 0, IS_LEFT, "set 0's written sampler beside set 1's");
	is_expect_value(r, got, 4, IS_LINEAR, "set 1's linear sampler");
	is_expect(r, got, 8, is_colours[CRGPU_BORDER_COLOR_OPAQUE_WHITE], "set 1's combined sampler");
	is_expect_value(r, got, 12, IS_LEFT, "set 1's point sampler");

	// A SAMPLER write to binding 2, then a valid write of the buffer to
	// [other]: neither made, so the dispatch still writes [out] and
	// [other] keeps the zeros is_prepare_images() wrote.
	crgpu_descriptor_pool_reset(r->pool);
	set = is_set(r, layout);
	is_fill_immutable(r, set);
	crgpu_descriptor_buffer_info to_other = {r->other, 0, IS_OUT_BYTES};
	crgpu_write_descriptor_set refused[2];
	refused[0]             = is_write(set, 2, CRGPU_DESCRIPTOR_TYPE_SAMPLER);
	refused[0].sampler     = point;
	refused[1]             = is_write(set, 1, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	refused[1].buffer_info = &to_other;
	crgpu_device_update_descriptor_sets(r->device, refused, 2);
	memset(other, 0xff, sizeof(other));
	is_dispatch(r, first, &set, 1, got, other);
	is_expect_immutable(r, got, "after a refused SAMPLER write");
	is_expect_value(r, other, 0, 0.0f, "the write after a refused SAMPLER write");
	is_expect_value(r, other, 8, 0.0f, "the write after a refused SAMPLER write");

	crgpu_descriptor_pool_reset(r->pool);
	crgpu_compute_pipeline_destroy(in_set1);
	crgpu_sampler_destroy(point);
	crgpu_compute_pipeline_destroy(second);
	crgpu_compute_pipeline_destroy(first);
	crgpu_descriptor_set_layout_destroy(layout);
}

static void is_expect_sampler(crgpu_device device, const crgpu_sampler_desc *desc, bool with_out, CR_RESULT want, const char *what) {
	crgpu_sampler sampler = NULL;
	const CR_RESULT got   = crgpu_sampler_create(device, desc, with_out ? &sampler : NULL);
	if (got != want) {
		fprintf(stderr, "  %s: %s, expected %s\n", what, cr_result_str(got), cr_result_str(want));
		++failures;
	}
	if (want != CR_SUCCESS)
		CHECK(sampler == NULL);
	crgpu_sampler_destroy(sampler);
}

// Test 5: the refusals, each in the header's order, nothing made.
static void is_test_refusals(is_run *r) {
	const uint32_t failures_before = (uint32_t)failures;
	is_immutable m;
	is_immutable_init(&m);
	crgpu_device device = r->device;

	// The chain.
	crgpu_sampler_desc stray = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE, 0);
	m.desc.base.next         = &stray.base;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, "a sampler desc chained after the immutable desc");
	crgpu_descriptor_set_layout_immutable_samplers_desc twice = m.desc;
	twice.base.next                                           = NULL;
	m.desc.base.next                                          = &twice.base;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "the immutable desc twice");
	m.desc.base.next = NULL;

	// Earlier checks first: the output, the binding count, a binding's type.
	{
		crgpu_descriptor_set_layout_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
		desc.base.next     = &m.desc.base;
		desc.binding_count = 4;
		for (uint32_t i = 0; i < 4; ++i)
			desc.bindings[i] = m.bindings[i];
		m.desc.entry_count = 0;
		if (crgpu_descriptor_set_layout_create(device, &desc, NULL) != CR_RESULT_NULL_OUTPUT_PARAMETER)
			CHECK(!"a NULL out_layout before entry_count 0");
		m.desc.entry_count = 2;
	}
	crgpu_descriptor_binding_desc bad_type[4];
	memcpy(bad_type, m.bindings, sizeof(bad_type));
	bad_type[3].descriptor_type = 99;
	m.entries[1].samplers       = NULL;
	is_layout(device, bad_type, 4, &m.desc.base, CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE, "a bad binding type before the entries");
	m.entries[1].samplers = m.samplers;

	// The desc's own fields.
	m.desc.entry_count = 0;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_DESC_INVALID_PARAMETERS, "entry_count 0");
	m.desc.entry_count = 5;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_DESC_INVALID_PARAMETERS, "entry_count past binding_count");
	m.desc.entry_count = 2;
	m.desc.entries     = NULL;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_DESC_INVALID_PARAMETERS, "entries NULL");
	m.desc.entries = m.entries;

	// Each entry's binding, in order, before any sampler desc.
	m.entries[0].binding = 3;
	m.combined.border_color = 0;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING, "a binding not declared");
	m.combined.border_color = CRGPU_BORDER_COLOR_OPAQUE_WHITE;
	crgpu_descriptor_binding_desc with_uniform[5];
	memcpy(with_uniform, m.bindings, sizeof(m.bindings));
	with_uniform[4]      = is_binding(3, CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1);
	is_layout(device, with_uniform, 5, &m.desc.base, CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING, "a UNIFORM_BUFFER binding");
	m.entries[0].binding = 0;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING, "a SAMPLED_IMAGE binding");
	m.entries[0].binding = 2;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING, "a binding listed twice");
	m.entries[0].binding  = 4;
	m.entries[0].samplers = NULL;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING, "samplers NULL");
	m.entries[0].samplers = &m.combined;

	// Each sampler desc, entry by entry and element by element: its base,
	// then its fields.
	m.samplers[1].base.type = 0;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_STRUCT_WRONG_TYPE, "a sampler desc of type 0");
	m.samplers[1].base.type = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	m.samplers[1].base.next = &stray.base;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN, "a sampler desc with a chain");
	m.samplers[1].base.next = NULL;
	m.combined.border_color = 0;
	m.samplers[1].base.type = 0;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_GPU_INVALID_BORDER_COLOR, "border colour 0 in entry 0 before entry 1's type");
	m.samplers[1].base.type = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	m.combined.border_color = 4;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_GPU_INVALID_BORDER_COLOR, "border colour 4");
	m.combined.border_color = CRGPU_BORDER_COLOR_OPAQUE_WHITE;
	m.samplers[0].address_mode_w = CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER;
	is_layout(device, m.bindings, 4, &m.desc.base, CR_RESULT_GPU_INVALID_BORDER_COLOR, "the border along W alone, colour 0");
	m.samplers[0].address_mode_w = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	// And the layout made right, so each refusal above was its own.
	crgpu_descriptor_set_layout made = is_layout(device, m.bindings, 4, &m.desc.base, CR_SUCCESS, "the refusals' layout made right");
	crgpu_descriptor_set_layout_destroy(made);

	// crgpu_sampler_create(): the output first, then the colour where an
	// address mode asks for the border, and only there.
	crgpu_sampler_desc s = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER, 0);
	is_expect_sampler(device, &s, false, CR_RESULT_NULL_OUTPUT_PARAMETER, "a NULL out_sampler before border colour 0");
	is_expect_sampler(device, &s, true, CR_RESULT_GPU_INVALID_BORDER_COLOR, "a sampler, border colour 0");
	s.border_color = 4;
	is_expect_sampler(device, &s, true, CR_RESULT_GPU_INVALID_BORDER_COLOR, "a sampler, border colour 4");
	s = is_sampler_desc(CRGPU_FILTER_NEAREST, CRGPU_ADDRESS_MODE_REPEAT, 0);
	s.address_mode_v = CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER;
	is_expect_sampler(device, &s, true, CR_RESULT_GPU_INVALID_BORDER_COLOR, "a sampler, the border along V alone, colour 0");
	s.address_mode_v = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	s.border_color   = 99;
	is_expect_sampler(device, &s, true, CR_SUCCESS, "a sampler with no border, its colour not read");
	printf("crgpu_objects_test: immutable samplers: refusals, %u wrong\n", (unsigned)failures - failures_before);
}

static crgpu_image is_make_depth(crgpu_device device) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                       = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage                           = CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT | CRGPU_IMAGE_USAGE_SAMPLED;
	desc.type                            = CRGPU_IMAGE_TYPE_2D;
	desc.format                          = CRGPU_FORMAT_D32_FLOAT;
	desc.clear_value.format              = CRGPU_FORMAT_D32_FLOAT;
	desc.clear_value.depth_stencil.depth = 0.25f;
	desc.width                           = 2;
	desc.height                          = 2;
	desc.depth                           = 1;
	desc.array_layers                    = 1;
	desc.mip_levels                      = 1;
	desc.debug_name                      = "immutable samplers' depth";
	crgpu_image image                    = NULL;
	CHECK(crgpu_image_create(device, &desc, &image) == CR_SUCCESS);
	return image;
}

// The texture's texels uploaded and the depth cleared, both left in
// SHADER_READ_ONLY; [other] filled with zeros (a new buffer's contents are
// undefined).
static void is_prepare_images(is_run *r) {
	uint64_t row_pitch = 0, total = 0;
	crgpu_image_get_buffer_copy_size(r->texture, 0, &row_pitch, &total);
	uint8_t texels[1024];
	if (!row_pitch || total > sizeof(texels)) {
		CHECK(!"the immutable samplers' texture fits its upload");
		return;
	}
	memset(texels, 0, sizeof(texels));
	for (uint32_t y = 0; y < 2; ++y)
		for (uint32_t x = 0; x < 2; ++x)
			memset(texels + y * row_pitch + x * 4, x == 0 ? 51 : 153, 4);
	crgpu_buffer upload = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, total, texels);
	if (!upload)
		return;
	CHECK(crgpu_command_allocator_reset(r->allocator) == CR_SUCCESS);
	crgpu_command_list_begin(r->cmd);
	crgpu_command_list_image_barrier(r->cmd, r->texture, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = 2;
	copy.height            = 2;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, upload, r->texture, &copy) == CR_SUCCESS);
	crgpu_command_list_image_barrier(r->cmd, r->texture, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
	crgpu_command_list_image_barrier(r->cmd, r->depth, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                         = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.depth_attachment.image_view       = r->depth_view;
	pass.depth_attachment.depth_load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
	pass.depth_attachment.stencil_load_op  = CRGPU_LOAD_OP_DONT_CARE;
	pass.depth_attachment.stencil_store_op = CRGPU_STORE_OP_DONT_CARE;
	pass.depth_attachment.clear_depth      = 0.25f;
	pass.width                             = 2;
	pass.height                            = 2;
	crgpu_command_list_begin_rendering(r->cmd, &pass);
	crgpu_command_list_end_rendering(r->cmd);
	crgpu_command_list_image_barrier(r->cmd, r->depth, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
	is_buffer_barrier(r->cmd, r->other, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	crgpu_command_list_copy_buffer(r->cmd, r->zeros, r->other, 0, 0, IS_OUT_BYTES);
	is_buffer_barrier(r->cmd, r->other, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COMMON);
	crgpu_command_list_end(r->cmd);
	CHECK(crgpu_command_queue_submit_lists(r->queue, &r->cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(r->queue);
	crgpu_buffer_destroy(upload);
}

// Card S90 on one adapter: the border colours, a comparison at the border,
// a layout's own samplers in set 0 and set 1, and the refusals.
static void test_immutable_samplers(crgpu_adapter adapter) {
	is_run r;
	memset(&r, 0, sizeof(r));
	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.direct_queue_count = 1;
	device_desc.max_descriptors    = 64;
	device_desc.max_samplers       = 32;
	device_desc.debug_name         = "crgpu_objects_test immutable samplers";
	CHECK(crgpu_device_create(adapter, &device_desc, &r.device) == CR_SUCCESS);
	if (!r.device)
		return;
	CHECK(crgpu_command_queue_get(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r.queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(r.device, &allocator_desc, &r.allocator) == CR_SUCCESS);
	if (r.allocator)
		CHECK(crgpu_command_list_create(r.allocator, &r.cmd) == CR_SUCCESS);
	r.border    = make_module(r.device, &crgpu_test_objects_border_comp, "border");
	r.compare   = make_module(r.device, &crgpu_test_objects_border_compare_comp, "border compare");
	r.immutable = make_module(r.device, &crgpu_test_objects_immutable_comp, "immutable samplers");
	r.set1      = make_module(r.device, &crgpu_test_objects_immutable_set1_comp, "immutable samplers in set 1");
	r.texture   = make_image(r.device, NULL, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST, CRGPU_FORMAT_R8G8B8A8_UNORM, 2, 2,
	                         "immutable samplers' texture");
	r.texture_view = make_image_view(r.texture, CRGPU_IMAGE_ASPECT_COLOR);
	r.depth        = is_make_depth(r.device);
	r.depth_view   = make_image_view(r.depth, CRGPU_IMAGE_ASPECT_DEPTH);
	static const uint8_t zeros[2 * IS_OUT_BYTES] = {0};
	r.out      = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST,
	                         IS_OUT_BYTES, NULL);
	r.other    = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST,
	                         IS_OUT_BYTES, NULL);
	r.zeros    = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, IS_OUT_BYTES, zeros);
	r.readback = make_buffer(r.device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, 2 * IS_OUT_BYTES, NULL);
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 2;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	pool_desc.pool_sizes[0].count           = 2;
	pool_desc.pool_sizes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[1].count           = 2;
	pool_desc.pool_sizes[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
	pool_desc.pool_sizes[2].count           = 3;
	pool_desc.pool_sizes[3].descriptor_type = CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	pool_desc.pool_sizes[3].count           = 1;
	pool_desc.pool_size_count               = 4;
	pool_desc.debug_name                    = "immutable samplers";
	CHECK(crgpu_descriptor_pool_create(r.device, &pool_desc, &r.pool) == CR_SUCCESS);
	crgpu_descriptor_binding_desc written[3];
	is_written_bindings(written);
	r.written = is_layout(r.device, written, 3, NULL, CR_SUCCESS, "a written sampler");

	if (r.cmd && r.border && r.compare && r.immutable && r.set1 && r.texture_view && r.depth_view && r.out && r.other && r.zeros && r.readback &&
	    r.pool && r.written) {
		is_prepare_images(&r);
		is_test_border_colours(&r);
		is_test_border_compare(&r);
		is_test_immutable(&r);
		CHECK(r.wrong == 0);
		printf("crgpu_objects_test: immutable samplers: border colours, a comparison at the border, a layout's own samplers in set 0 and 1, "
		       "%u wrong\n",
		       r.wrong);
		is_test_refusals(&r);
	} else {
		CHECK(!"the immutable samplers' objects were made");
	}

	crgpu_descriptor_set_layout_destroy(r.written);
	crgpu_descriptor_pool_destroy(r.pool);
	crgpu_buffer_destroy(r.readback);
	crgpu_buffer_destroy(r.zeros);
	crgpu_buffer_destroy(r.other);
	crgpu_buffer_destroy(r.out);
	crgpu_image_view_destroy(r.depth_view);
	crgpu_image_destroy(r.depth);
	crgpu_image_view_destroy(r.texture_view);
	crgpu_image_destroy(r.texture);
	crgpu_shader_module_destroy(r.set1);
	crgpu_shader_module_destroy(r.immutable);
	crgpu_shader_module_destroy(r.compare);
	crgpu_shader_module_destroy(r.border);
	crgpu_command_list_destroy(r.cmd);
	crgpu_command_allocator_destroy(r.allocator);
	crgpu_device_destroy(r.device);
}

#if CRGPU_COMPILE_METAL_API
// A sampler's destroy lets go of every reference it held to its
// MTLSamplerState (card S138: the create once retained the state
// newSamplerStateWithDescriptor: had already handed over owned, leaking
// one). Each desc differs from every other this test makes, so no state
// Metal shares between equal descriptors is read.
static void test_metal_sampler_release(crgpu_adapter adapter) {
	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.direct_queue_count = 1;
	device_desc.max_samplers       = 4;
	device_desc.debug_name         = "crgpu_objects_test sampler release";
	crgpu_device device            = NULL;
	CHECK(crgpu_device_create(adapter, &device_desc, &device) == CR_SUCCESS);
	if (!device)
		return;
	unsigned long left = 0;
	for (uint32_t i = 0; i < 4; ++i) {
		crgpu_sampler_desc desc;
		memset(&desc, 0, sizeof(desc));
		desc.base.type        = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
		desc.mag_filter       = CRGPU_FILTER_LINEAR;
		desc.min_filter       = CRGPU_FILTER_LINEAR;
		desc.address_mode_u   = CRGPU_ADDRESS_MODE_MIRRORED_REPEAT;
		desc.address_mode_v   = CRGPU_ADDRESS_MODE_MIRRORED_REPEAT;
		desc.address_mode_w   = CRGPU_ADDRESS_MODE_MIRRORED_REPEAT;
		desc.min_lod          = 0.125f * (float)(i + 1);
		desc.max_lod          = 7.0f;
		desc.max_anisotropy   = 1.0f;
		desc.debug_name       = "crgpu_objects_test sampler release";
		crgpu_sampler sampler = NULL;
		CHECK(crgpu_sampler_create(device, &desc, &sampler) == CR_SUCCESS);
		if (sampler)
			left += crgpu_test_metal_sampler_destroy_references(sampler);
	}
	CHECK(left == 0);
	printf("crgpu_objects_test: 4 samplers destroyed, %lu references to their Metal sampler states left (card S138)\n", left);
	crgpu_device_destroy(device);
}
#endif

// ---- Vertex and index binds by buffer, offset and size (card S97) ----------

// An 8 x 8 R8G8B8A8_UNORM target, a cell a pixel (the draw vertex shader's
// grid), cleared to black. Every draw takes its corners and cells from
// ranges of two buffers, with no view: offsets past the start, a cell
// buffer read at three offsets, a second pipeline of another stride over
// the same bound slot, 16- and 32-bit indices at offsets, direct and
// indirect, and the refused binds leaving the last good one bound.
#define BIND_SIZE 8u

typedef struct bind_run {
	crgpu_graphics_pipeline narrow, wide; // slot 1's stride: a cell, two cells
	crgpu_buffer vertices, cells, indices, indirect;
	crgpu_image target;
	crgpu_image_view target_view;
	crgpu_buffer readback;
	uint64_t row_pitch;
} bind_run;

// The vertex buffer: two cells of padding, the six corners of a quad, then
// its four corners for the indexed draws.
#define BIND_SIX_AT (2 * sizeof(cell))
#define BIND_FOUR_AT (BIND_SIX_AT + 6 * sizeof(cell))
// The index buffer: six 16-bit indices at byte 6, six 32-bit ones at 20.
#define BIND_INDEX16_AT 6u
#define BIND_INDEX32_AT 20u
#define BIND_INDEX_BYTES 48u

static crgpu_graphics_pipeline bind_pipeline(crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment, uint32_t cell_stride) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                           = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name                          = "bind ranges";
	desc.vertex_module                       = vertex;
	desc.fragment_module                     = fragment;
	desc.vertex_attributes[0].location       = 0;
	desc.vertex_attributes[0].binding        = 0;
	desc.vertex_attributes[0].format         = CRGPU_FORMAT_R32G32_FLOAT;
	desc.vertex_attributes[1].location       = 1;
	desc.vertex_attributes[1].binding        = 1;
	desc.vertex_attributes[1].format         = CRGPU_FORMAT_R32G32_FLOAT;
	desc.vertex_attribute_count              = 2;
	desc.vertex_bindings[0].binding          = 0;
	desc.vertex_bindings[0].stride           = sizeof(cell);
	desc.vertex_bindings[1].binding          = 1;
	desc.vertex_bindings[1].stride           = cell_stride;
	desc.vertex_bindings[1].per_instance     = true;
	desc.vertex_binding_count                = 2;
	desc.primitive_topology                  = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                           = CRGPU_CULL_MODE_NONE;
	desc.color_attachment_formats[0]         = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count              = 1;
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = sizeof(draw_push);
	desc.push_constant_range_count           = 1;
	crgpu_graphics_pipeline pipeline         = NULL;
	CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

// Slot 0 the six corners or the four, slot 1 the cells from cell [first].
static void bind_slots(crgpu_command_list cmd, const bind_run *r, bool four, uint32_t first) {
	crgpu_vertex_buffer_binding bindings[2];
	bindings[0] = make_binding(r->vertices, four ? BIND_FOUR_AT : BIND_SIX_AT, (four ? 4 : 6) * sizeof(cell));
	bindings[1] = make_binding(r->cells, (uint64_t)first * sizeof(cell), (12u - first) * sizeof(cell));
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, bindings);
}

static void record_bind_ranges(crgpu_command_list cmd, void *context) {
	bind_run *r = (bind_run *)context;
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	// Bound before the pass and any pipeline (the bindings stay bound for
	// later draws in the list): (0, 0) and (1, 0) red.
	bind_slots(cmd, r, false, 0);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = r->target_view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	pass.color_attachments[0].clear_color[3] = 1.0f;
	pass.color_attachment_count = 1;
	pass.width                  = BIND_SIZE;
	pass.height                 = BIND_SIZE;
	crgpu_command_list_begin_rendering(cmd, &pass);
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)BIND_SIZE, (float)BIND_SIZE, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)BIND_SIZE, (float)BIND_SIZE};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);

	crgpu_command_list_bind_graphics_pipeline(cmd, r->narrow);
	push_draw(cmd, r->narrow, 1.0f, 0.0f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 2, 0, 0);
	// The same cell buffer two cells on: (2, 0) green.
	bind_slots(cmd, r, false, 2);
	push_draw(cmd, r->narrow, 0.0f, 1.0f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 1, 0, 0);
	// Cells 4 and 5 with a cell's stride, (0, 2) and (1, 2) blue; then the
	// wide pipeline over the same bound slot, cells 4 and 6, (0, 2) and
	// (2, 2) yellow.
	bind_slots(cmd, r, false, 4);
	push_draw(cmd, r->narrow, 0.0f, 0.0f, 1.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 2, 0, 0);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->wide);
	push_draw(cmd, r->wide, 1.0f, 1.0f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 2, 0, 0);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->narrow);

	// 16-bit indices at byte 6: (0, 4) magenta.
	crgpu_command_list_set_index_buffer(cmd, r->indices, BIND_INDEX16_AT, 6 * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
	bind_slots(cmd, r, true, 7);
	push_draw(cmd, r->narrow, 1.0f, 0.0f, 1.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed_instanced(cmd, 6, 1, 0, 0, 0);
	// The same, indirect: (2, 4) white.
	bind_slots(cmd, r, true, 9);
	push_draw(cmd, r->narrow, 1.0f, 1.0f, 1.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed_indirect(cmd, r->indirect, 0, 1, sizeof(crgpu_draw_indexed_indirect_args));
	// 32-bit indices at byte 20: (1, 4) cyan.
	crgpu_command_list_set_index_buffer(cmd, r->indices, BIND_INDEX32_AT, 6 * sizeof(uint32_t), CRGPU_FORMAT_R32_UINT);
	bind_slots(cmd, r, true, 8);
	push_draw(cmd, r->narrow, 0.0f, 1.0f, 1.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed_instanced(cmd, 6, 1, 0, 0, 0);

	// Refused vertex binds after a good one: (3, 4) orange, nothing at
	// (0, 0) or (4, 4), which the refused ones name.
	bind_slots(cmd, r, false, 10);
	crgpu_vertex_buffer_binding refused[2];
	refused[0] = make_binding(r->vertices, BIND_SIX_AT, 6 * sizeof(cell));
	refused[1] = make_binding(r->cells, 0, 0);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, refused); // a size of 0
	refused[1] = make_binding(r->cells, 0, 13 * sizeof(cell));
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, refused); // past the end
	refused[1] = make_binding(r->indices, 0, sizeof(cell));
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, refused); // not VERTEX
	refused[1] = make_binding(NULL, 0, sizeof(cell));
	crgpu_command_list_set_vertex_buffers(cmd, 0, 2, refused); // NULL
	refused[0] = make_binding(r->cells, 11 * sizeof(cell), sizeof(cell));
	crgpu_command_list_set_vertex_buffers(cmd, CRGPU_MAX_VERTEX_BINDINGS - 1, 2, refused); // past the slots
	crgpu_command_list_set_vertex_buffers(cmd, 0, 0, refused);                              // no binding
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, NULL);                                 // NULL
	push_draw(cmd, r->narrow, 1.0f, 0.5f, 0.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_instanced(cmd, 6, 1, 0, 0);

	// Refused index binds after a good 32-bit one: (5, 4) grey drawn by it.
	crgpu_command_list_set_index_buffer(cmd, r->indices, BIND_INDEX32_AT, 6 * sizeof(uint32_t), CRGPU_FORMAT_R32_UINT);
	crgpu_command_list_set_index_buffer(cmd, r->indices, BIND_INDEX16_AT + 1, 6 * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT); // misaligned
	crgpu_command_list_set_index_buffer(cmd, r->indices, BIND_INDEX32_AT + 2, 6 * sizeof(uint16_t), CRGPU_FORMAT_R32_UINT); // misaligned
	crgpu_command_list_set_index_buffer(cmd, r->indices, 0, 4, CRGPU_FORMAT_R8_UINT);                                      // the format
	crgpu_command_list_set_index_buffer(cmd, r->indices, BIND_INDEX16_AT, 0, CRGPU_FORMAT_R16_UINT);                       // a size of 0
	crgpu_command_list_set_index_buffer(cmd, r->indices, BIND_INDEX16_AT, BIND_INDEX_BYTES, CRGPU_FORMAT_R16_UINT);        // past the end
	crgpu_command_list_set_index_buffer(cmd, NULL, 0, 4, CRGPU_FORMAT_R16_UINT);                                           // NULL
	crgpu_command_list_set_index_buffer(cmd, r->vertices, 0, 12, CRGPU_FORMAT_R16_UINT);                                   // not INDEX
	bind_slots(cmd, r, true, 11);
	push_draw(cmd, r->narrow, 0.5f, 0.5f, 0.5f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed_instanced(cmd, 6, 1, 0, 0, 0);
	crgpu_command_list_end_rendering(cmd);

	// A second pass, loading the first's pixels, draws with the vertex and
	// index buffers the first bound, bound again by neither: (5, 4)
	// azure over the grey. The pipeline ends with the pass.
	pass.color_attachments[0].load_op = CRGPU_LOAD_OP_LOAD;
	crgpu_command_list_begin_rendering(cmd, &pass);
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->narrow);
	push_draw(cmd, r->narrow, 0.0f, 0.5f, 1.0f, 1.0f, 0.5f, 0.0f);
	crgpu_command_list_draw_indexed_instanced(cmd, 6, 1, 0, 0, 0);
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
	crgpu_image_buffer_copy_desc copy;
	memset(&copy, 0, sizeof(copy));
	copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
	copy.array_layer_count = 1;
	copy.width             = BIND_SIZE;
	copy.height            = BIND_SIZE;
	copy.depth             = 1;
	CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->readback, &copy) == CR_SUCCESS);
}

static void test_bind_ranges(crgpu_adapter adapter) {
	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.direct_queue_count = 1;
	device_desc.debug_name         = "crgpu_objects_test bind ranges";
	crgpu_device device            = NULL;
	CHECK(crgpu_device_create(adapter, &device_desc, &device) == CR_SUCCESS);
	if (!device)
		return;
	crgpu_command_queue queue = NULL;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type          = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type               = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);

	bind_run r;
	memset(&r, 0, sizeof(r));
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_draw_vert, "bind ranges vertex");
	crgpu_shader_module fragment = make_module(device, &crgpu_test_objects_clip_frag, "bind ranges fragment");
	if (vertex && fragment) {
		r.narrow = bind_pipeline(device, vertex, fragment, sizeof(cell));
		r.wide   = bind_pipeline(device, vertex, fragment, 2 * sizeof(cell));
	}

	static const cell vertices[12] = {{-9, -9}, {-9, -9}, {0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}, {0, 0}, {1, 0}, {0, 1}, {1, 1}};
	static const cell cells[12]    = {{0, 0}, {1, 0}, {2, 0}, {7, 7}, {0, 2}, {1, 2}, {2, 2}, {0, 4}, {1, 4}, {2, 4}, {3, 4}, {5, 4}};
	uint8_t indices[BIND_INDEX_BYTES];
	memset(indices, 0xFF, sizeof(indices));
	static const uint16_t quad16[6] = {0, 1, 2, 2, 1, 3};
	static const uint32_t quad32[6] = {0, 1, 2, 2, 1, 3};
	memcpy(indices + BIND_INDEX16_AT, quad16, sizeof(quad16));
	memcpy(indices + BIND_INDEX32_AT, quad32, sizeof(quad32));
	crgpu_draw_indexed_indirect_args args;
	memset(&args, 0, sizeof(args));
	args.index_count    = 6;
	args.instance_count = 1;
	r.vertices = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(vertices), vertices);
	r.cells    = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(cells), cells);
	r.indices  = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDEX, sizeof(indices), indices);
	r.indirect = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDIRECT, sizeof(args), &args);

	crgpu_image_desc image_desc;
	memset(&image_desc, 0, sizeof(image_desc));
	image_desc.base.type             = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	image_desc.usage                 = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	image_desc.type                  = CRGPU_IMAGE_TYPE_2D;
	image_desc.format                = CRGPU_FORMAT_R8G8B8A8_UNORM;
	image_desc.clear_value.format    = CRGPU_FORMAT_R8G8B8A8_UNORM;
	image_desc.clear_value.color[3]  = 1.0f;
	image_desc.width                 = BIND_SIZE;
	image_desc.height                = BIND_SIZE;
	image_desc.depth                 = 1;
	image_desc.array_layers          = 1;
	image_desc.mip_levels            = 1;
	image_desc.debug_name            = "bind ranges target";
	CHECK(crgpu_image_create(device, &image_desc, &r.target) == CR_SUCCESS);
	r.target_view  = make_image_view(r.target, CRGPU_IMAGE_ASPECT_COLOR);
	uint64_t total = 0;
	if (r.target) {
		crgpu_image_get_buffer_copy_size(r.target, 0, &r.row_pitch, &total);
		r.readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);
	}
	if (queue && cmd && r.narrow && r.wide && r.vertices && r.cells && r.indices && r.indirect && r.target_view && r.readback) {
		run_once(queue, allocator, cmd, record_bind_ranges, &r);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(r.readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(r.readback, 0, total) == CR_SUCCESS);
			// Each cell drawn, by (x, y), and its colour; every other is black.
			static const struct {
				uint32_t x, y;
				int r, g, b;
			} drawn[] = {
			    {0, 0, 255, 0, 0},   {1, 0, 255, 0, 0},   {2, 0, 0, 255, 0},     {0, 2, 255, 255, 0}, {1, 2, 0, 0, 255},   {2, 2, 255, 255, 0},
			    {0, 4, 255, 0, 255}, {1, 4, 0, 255, 255}, {2, 4, 255, 255, 255}, {3, 4, 255, 128, 0}, {5, 4, 0, 128, 255},
			};
			uint32_t wrong = 0;
			for (uint32_t y = 0; y < BIND_SIZE; ++y)
				for (uint32_t x = 0; x < BIND_SIZE; ++x) {
					int want[3] = {0, 0, 0};
					for (size_t i = 0; i < sizeof(drawn) / sizeof(drawn[0]); ++i)
						if (drawn[i].x == x && drawn[i].y == y) {
							want[0] = drawn[i].r;
							want[1] = drawn[i].g;
							want[2] = drawn[i].b;
						}
					if (!pixel_is((const uint8_t *)mapped, (uint32_t)r.row_pitch, x, y, want[0], want[1], want[2], 255))
						++wrong;
				}
			CHECK(wrong == 0);
			printf(
			    "crgpu_objects_test: vertex and index binds by range, 11 cells drawn and every refused bind left out, binds made before a pass and kept "
			    "across one: %u pixels wrong\n",
			    wrong);
			crgpu_buffer_unmap(r.readback);
		}
	}
	crgpu_buffer_destroy(r.readback);
	crgpu_image_view_destroy(r.target_view);
	crgpu_image_destroy(r.target);
	crgpu_buffer_destroy(r.indirect);
	crgpu_buffer_destroy(r.indices);
	crgpu_buffer_destroy(r.cells);
	crgpu_buffer_destroy(r.vertices);
	crgpu_graphics_pipeline_destroy(r.wide);
	crgpu_graphics_pipeline_destroy(r.narrow);
	crgpu_shader_module_destroy(fragment);
	crgpu_shader_module_destroy(vertex);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_device_destroy(device);
}

// ---- Format capabilities (card S51) -------------------------------------------

// Every format CRGPU_FORMAT names, by name.
typedef struct caps_named_format {
	const char *name;
	CRGPU_FORMAT format;
} caps_named_format;

#define F(x) {#x, CRGPU_FORMAT_##x}
static const caps_named_format caps_formats[] = {
    F(R32G32B32A32_TYPELESS), F(R32G32B32A32_FLOAT), F(R32G32B32A32_UINT), F(R32G32B32A32_SINT), F(R32G32B32_TYPELESS),
    F(R32G32B32_FLOAT), F(R32G32B32_UINT), F(R32G32B32_SINT), F(R16G16B16A16_TYPELESS), F(R16G16B16A16_FLOAT),
    F(R16G16B16A16_UNORM), F(R16G16B16A16_UINT), F(R16G16B16A16_SNORM), F(R16G16B16A16_SINT), F(R32G32_TYPELESS),
    F(R32G32_FLOAT), F(R32G32_UINT), F(R32G32_SINT), F(R32G8X24_TYPELESS), F(D32_FLOAT_S8X24_UINT),
    F(R32_FLOAT_X8X24_TYPELESS), F(X32_TYPELESS_G8X24_UINT), F(R10G10B10A2_TYPELESS), F(R10G10B10A2_UNORM),
    F(R10G10B10A2_UINT), F(R11G11B10_FLOAT), F(R8G8B8A8_TYPELESS), F(R8G8B8A8_UNORM), F(R8G8B8A8_UNORM_SRGB),
    F(R8G8B8A8_UINT), F(R8G8B8A8_SNORM), F(R8G8B8A8_SINT), F(R16G16_TYPELESS), F(R16G16_FLOAT), F(R16G16_UNORM),
    F(R16G16_UINT), F(R16G16_SNORM), F(R16G16_SINT), F(R32_TYPELESS), F(D32_FLOAT), F(R32_FLOAT), F(R32_UINT),
    F(R32_SINT), F(R24G8_TYPELESS), F(D24_UNORM_S8_UINT), F(R24_UNORM_X8_TYPELESS), F(X24_TYPELESS_G8_UINT),
    F(R8G8_TYPELESS), F(R8G8_UNORM), F(R8G8_UINT), F(R8G8_SNORM), F(R8G8_SINT), F(R16_TYPELESS), F(R16_FLOAT),
    F(D16_UNORM), F(R16_UNORM), F(R16_UINT), F(R16_SNORM), F(R16_SINT), F(R8_TYPELESS), F(R8_UNORM), F(R8_UINT),
    F(R8_SNORM), F(R8_SINT), F(A8_UNORM), F(R1_UNORM), F(R9G9B9E5_SHAREDEXP), F(R8G8_B8G8_UNORM), F(G8R8_G8B8_UNORM),
    F(BC1_TYPELESS), F(BC1_UNORM), F(BC1_UNORM_SRGB), F(BC2_TYPELESS), F(BC2_UNORM), F(BC2_UNORM_SRGB), F(BC3_TYPELESS),
    F(BC3_UNORM), F(BC3_UNORM_SRGB), F(BC4_TYPELESS), F(BC4_UNORM), F(BC4_SNORM), F(BC5_TYPELESS), F(BC5_UNORM),
    F(BC5_SNORM), F(B5G6R5_UNORM), F(B5G5R5A1_UNORM), F(B8G8R8A8_UNORM), F(B8G8R8X8_UNORM),
    F(R10G10B10_XR_BIAS_A2_UNORM), F(B8G8R8A8_TYPELESS), F(B8G8R8A8_UNORM_SRGB), F(B8G8R8X8_TYPELESS),
    F(B8G8R8X8_UNORM_SRGB), F(BC6H_TYPELESS), F(BC6H_UF16), F(BC6H_SF16), F(BC7_TYPELESS), F(BC7_UNORM),
    F(BC7_UNORM_SRGB), F(AYUV), F(Y410), F(Y416), F(NV12), F(P010), F(P016), F(420_OPAQUE), F(YUY2), F(Y210), F(Y216),
    F(NV11), F(AI44), F(IA44), F(P8), F(A8P8), F(B4G4R4A4_UNORM), F(P208), F(V208), F(V408), F(ASTC_4X4_UNORM),
    F(ASTC_4X4_UNORM_SRGB), F(ASTC_5X4_UNORM), F(ASTC_5X4_UNORM_SRGB), F(ASTC_5X5_UNORM), F(ASTC_5X5_UNORM_SRGB),
    F(ASTC_6X5_UNORM), F(ASTC_6X5_UNORM_SRGB), F(ASTC_6X6_UNORM), F(ASTC_6X6_UNORM_SRGB), F(ASTC_8X5_UNORM),
    F(ASTC_8X5_UNORM_SRGB), F(ASTC_8X6_UNORM), F(ASTC_8X6_UNORM_SRGB), F(ASTC_8X8_UNORM), F(ASTC_8X8_UNORM_SRGB),
    F(ASTC_10X5_UNORM), F(ASTC_10X5_UNORM_SRGB), F(ASTC_10X6_UNORM), F(ASTC_10X6_UNORM_SRGB), F(ASTC_10X8_UNORM),
    F(ASTC_10X8_UNORM_SRGB), F(ASTC_10X10_UNORM), F(ASTC_10X10_UNORM_SRGB), F(ASTC_12X10_UNORM),
    F(ASTC_12X10_UNORM_SRGB), F(ASTC_12X12_UNORM), F(ASTC_12X12_UNORM_SRGB),
};
#undef F
#define CAPS_FORMAT_COUNT (sizeof(caps_formats) / sizeof(caps_formats[0]))

#define CAPS_SIZE 4u

typedef enum caps_class {
	CAPS_FLOAT = 0,
	CAPS_UINT  = 1,
	CAPS_SINT  = 2,
} caps_class;

// A colour format's component class, by its name: _UINT and _SINT are
// integers (the depth formats, whose names may end so, are not).
static caps_class caps_class_of(const char *name) {
	const size_t n = strlen(name);
	if (name[0] != 'D' && n > 5 && strcmp(name + n - 5, "_UINT") == 0)
		return CAPS_UINT;
	if (name[0] != 'D' && n > 5 && strcmp(name + n - 5, "_SINT") == 0)
		return CAPS_SINT;
	return CAPS_FLOAT;
}

// The components a format's name lists before its first '_', each with its
// bits, in the order the name gives them (the lowest bits first, DXGI's
// order): R, G, B and A as 0 to 3, X (unused bits) as 4. False for a name
// that isn't of that shape, or whose bits come to more than 128.
typedef struct caps_layout {
	uint32_t count;
	uint32_t channel[4];
	uint32_t bits[4];
	uint32_t total_bits;
} caps_layout;

static bool caps_parse(const char *name, caps_layout *out) {
	memset(out, 0, sizeof(*out));
	const char *p = name;
	while (*p && *p != '_') {
		uint32_t channel = 0;
		switch (*p) {
		case 'R': channel = 0; break;
		case 'G': channel = 1; break;
		case 'B': channel = 2; break;
		case 'A': channel = 3; break;
		case 'X': channel = 4; break;
		default: return false;
		}
		++p;
		uint32_t bits = 0;
		while (*p >= '0' && *p <= '9')
			bits = bits * 10 + (uint32_t)(*p++ - '0');
		if (bits == 0 || out->count == 4)
			return false;
		out->channel[out->count] = channel;
		out->bits[out->count]    = bits;
		out->total_bits += bits;
		++out->count;
	}
	return out->count > 0 && out->total_bits <= 128;
}

// Whether a format's components can be compared after a load: one of the
// plain formats the parser reads (R, G, B and A of 8, 16 or 32 bits; the
// packed 10/10/10/2, 11/11/10 and 5/6/5 kinds), not a block, depth, shared
// exponent or extended-range format.
static bool caps_comparable(const char *name, caps_layout *layout) {
	if (strstr(name, "XR_BIAS") || strstr(name, "SHAREDEXP") || name[0] == 'D' || strncmp(name, "BC", 2) == 0 ||
	    strncmp(name, "ASTC", 4) == 0)
		return false;
	return caps_parse(name, layout);
}

// The test's two values: V, written by draws and storage, and K, the clear;
// as raw bits of float4, uint4 or int4. V + K is what blending them gives.
static void caps_values(caps_class c, uint32_t v[4], uint32_t k[4]) {
	if (c == CAPS_FLOAT) {
		const float fv[4] = {1.0f, 0.0f, 1.0f, 0.0f};
		const float fk[4] = {0.0f, 1.0f, 0.0f, 0.0f};
		memcpy(v, fv, sizeof(fv));
		memcpy(k, fk, sizeof(fk));
	} else {
		const uint32_t iv[4] = {3u, 0u, 2u, 1u};
		memcpy(v, iv, sizeof(iv));
		memset(k, 0, 4 * sizeof(uint32_t));
	}
}

// What a load of a texel holding [value] reads, for a format with
// [layout]'s components: each listed one as written, a missing one 0 and a
// missing alpha 1 (of the class's type).
static void caps_expected(caps_class c, const caps_layout *layout, const uint32_t value[4], uint32_t out[4]) {
	const float one_f = 1.0f;
	uint32_t one      = 1u;
	if (c == CAPS_FLOAT)
		memcpy(&one, &one_f, sizeof(one));
	out[0] = out[1] = out[2] = 0;
	out[3]                   = one;
	for (uint32_t i = 0; i < layout->count; ++i)
		if (layout->channel[i] < 4)
			out[layout->channel[i]] = value[layout->channel[i]];
}

static bool caps_component_is(caps_class c, uint32_t got, uint32_t want, float tolerance) {
	if (c != CAPS_FLOAT)
		return got == want;
	float g, w;
	memcpy(&g, &got, sizeof(g));
	memcpy(&w, &want, sizeof(w));
	return fabsf(g - w) <= tolerance;
}

// One half of IEEE 754 binary16, for the few values the encoder writes.
static uint32_t caps_half(float v) {
	return v == 1.0f ? 0x3C00u : 0u;
}

// [value]'s components packed as a vertex attribute of a format with
// [layout] and kind [kind] (UNORM, SNORM, UINT, SINT or FLOAT), each
// component's bits in the name's order from the lowest bit, into [bytes]
// (16 of them). False for a kind the encoder doesn't write.
static bool caps_encode(const caps_layout *layout, const char *kind, caps_class c, const uint32_t value[4], uint8_t bytes[16]) {
	memset(bytes, 0, 16);
	uint32_t at = 0;
	for (uint32_t i = 0; i < layout->count; ++i) {
		const uint32_t bits = layout->bits[i];
		uint64_t field      = 0;
		if (layout->channel[i] < 4) {
			const uint32_t v = value[layout->channel[i]];
			float fv         = 0.0f;
			memcpy(&fv, &v, sizeof(fv));
			if (strcmp(kind, "UNORM") == 0 && c == CAPS_FLOAT)
				field = fv == 1.0f ? ((1ull << bits) - 1) : 0;
			else if (strcmp(kind, "SNORM") == 0 && c == CAPS_FLOAT)
				field = fv == 1.0f ? ((1ull << (bits - 1)) - 1) : 0;
			else if ((strcmp(kind, "UINT") == 0 || strcmp(kind, "SINT") == 0) && c != CAPS_FLOAT)
				field = v;
			else if (strcmp(kind, "FLOAT") == 0 && bits == 32)
				field = v;
			else if (strcmp(kind, "FLOAT") == 0 && bits == 16)
				field = caps_half(fv);
			else
				return false;
		}
		for (uint32_t b = 0; b < bits; ++b)
			if (field & (1ull << b))
				bytes[(at + b) / 8] |= (uint8_t)(1u << ((at + b) % 8));
		at += bits;
	}
	return true;
}

typedef struct caps_run {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	crgpu_shader_module load[3], store[3], rw[3], sample, vert, color[3], vertex_vert[3], vertex_frag[3];
	crgpu_descriptor_set_layout load_layout, sample_layout, store_layout, rw_layout;
	crgpu_compute_pipeline load_pipeline[3], store_pipeline[3], rw_pipeline[3], sample_pipeline;
	crgpu_descriptor_pool pool;
	crgpu_sampler sampler;
	crgpu_buffer out, out_readback;
	// What each use did, for the summary.
	uint32_t formats, uses, compared;
} caps_run;

static void caps_begin(caps_run *r) {
	CHECK(crgpu_command_allocator_reset(r->allocator) == CR_SUCCESS);
	crgpu_command_list_begin(r->cmd);
}

static void caps_submit(caps_run *r) {
	crgpu_command_list_end(r->cmd);
	CHECK(crgpu_command_queue_submit_lists(r->queue, &r->cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(r->queue);
}

static crgpu_descriptor_set_layout caps_layout_of(crgpu_device device, const CRGPU_DESCRIPTOR_TYPE *types, uint32_t count) {
	crgpu_descriptor_set_layout_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	for (uint32_t i = 0; i < count; ++i) {
		desc.bindings[i].binding         = i;
		desc.bindings[i].descriptor_type = types[i];
		desc.bindings[i].count           = 1;
		desc.bindings[i].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	}
	desc.binding_count                 = count;
	crgpu_descriptor_set_layout layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &desc, &layout) == CR_SUCCESS);
	return layout;
}

static crgpu_compute_pipeline caps_compute(crgpu_device device, crgpu_shader_module module, crgpu_descriptor_set_layout layout, uint32_t push,
                                           const char *name) {
	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.compute_module              = module;
	desc.descriptor_set_layouts[0]   = layout;
	desc.descriptor_set_layout_count = 1;
	if (push) {
		desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_COMPUTE;
		desc.push_constant_ranges[0].size        = push;
		desc.push_constant_range_count           = 1;
	}
	desc.debug_name                   = name;
	crgpu_compute_pipeline pipeline = NULL;
	if (module && layout)
		CHECK(crgpu_compute_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

// A set of [layout] from the run's pool (reset first), with [view] at
// binding 0 as [type] in [image_layout], then the sampler at 1 when
// [with_sampler], then the output buffer next when [with_out].
static crgpu_descriptor_set caps_set(caps_run *r, crgpu_descriptor_set_layout layout, crgpu_image_view view, CRGPU_DESCRIPTOR_TYPE type,
                                     CRGPU_IMAGE_LAYOUT image_layout, bool with_sampler, bool with_out) {
	crgpu_descriptor_pool_reset(r->pool);
	crgpu_descriptor_set_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type             = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
	desc.pool                  = r->pool;
	desc.set_layouts[0]        = layout;
	desc.set_count             = 1;
	crgpu_descriptor_set set = NULL;
	CHECK(crgpu_descriptor_set_create(r->device, &desc, &set) == CR_SUCCESS);
	if (!set)
		return NULL;
	crgpu_descriptor_image_info image  = {view, image_layout};
	crgpu_descriptor_buffer_info out   = {r->out, 0, 256};
	crgpu_write_descriptor_set writes[3];
	memset(writes, 0, sizeof(writes));
	uint32_t count = 0;
	writes[count].descriptor_type = type;
	writes[count].image_info      = &image;
	++count;
	if (with_sampler) {
		writes[count].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
		writes[count].sampler         = r->sampler;
		++count;
	}
	if (with_out) {
		writes[count].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		writes[count].buffer_info     = &out;
		++count;
	}
	for (uint32_t i = 0; i < count; ++i) {
		writes[i].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
		writes[i].dst_set          = set;
		writes[i].dst_binding      = i;
		writes[i].descriptor_count = 1;
	}
	crgpu_device_update_descriptor_sets(r->device, writes, count);
	return set;
}

static void caps_buffer_barrier(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier barrier;
	memset(&barrier, 0, sizeof(barrier));
	barrier.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	barrier.buffer       = buffer;
	barrier.state_before = before;
	barrier.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &barrier, 1, NULL, 0);
}

// One image under test and the layout it is in now.
typedef struct caps_image {
	crgpu_image image;
	crgpu_image_view view;   // every aspect: barriers, attachments, storage
	crgpu_image_view sample; // what a shader reads (the depth of a depth format)
	CRGPU_IMAGE_LAYOUT layout;
	uint32_t width, height;
} caps_image;

static void caps_to(crgpu_command_list cmd, caps_image *image, CRGPU_IMAGE_LAYOUT layout) {
	crgpu_command_list_image_barrier_view(cmd, image->view, image->layout, layout);
	image->layout = layout;
}

// Dispatches [pipeline] over [set] (one 4 x 4 group, or one thread for
// [single]) with [push], and reads the run's output buffer back into
// [out] (256 bytes). The image is already in the layout the set names.
static void caps_dispatch(caps_run *r, caps_image *image, CRGPU_IMAGE_LAYOUT layout, crgpu_compute_pipeline pipeline, crgpu_descriptor_set set,
                          const void *push, uint32_t push_size, bool reads_back, uint8_t out[256]) {
	caps_begin(r);
	caps_to(r->cmd, image, layout);
	if (reads_back)
		caps_buffer_barrier(r->cmd, r->out, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_bind_compute_pipeline(r->cmd, pipeline);
	crgpu_command_list_bind_compute_descriptor_sets(r->cmd, pipeline, 0, &set, 1);
	if (push_size)
		crgpu_command_list_push_compute_constants(r->cmd, pipeline, 0, push_size, push);
	crgpu_command_list_dispatch(r->cmd, 1, 1, 1);
	if (reads_back) {
		caps_buffer_barrier(r->cmd, r->out, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(r->cmd, r->out, r->out_readback, 0, 0, 256);
	}
	caps_submit(r);
	if (reads_back) {
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(r->out_readback, 0, 256, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(r->out_readback, 0, 256) == CR_SUCCESS);
			memcpy(out, mapped, 256);
			crgpu_buffer_unmap(r->out_readback);
		}
	}
}

// What the image holds where the test knows it: the left two columns and
// the right two, as raw bits of the class's type; or, for a depth format,
// the depth of the left two columns and of the right two (the depth test's
// one depth, or what a storage write left).
typedef struct caps_content {
	bool known;
	uint32_t left[4], right[4];
	bool depth_known;
	float depth_left, depth_right;
} caps_content;

// Every texel read by Load (SAMPLED) and, where the content is known,
// compared.
static void caps_check_load(caps_run *r, caps_image *image, caps_class c, const char *name, const caps_content *content) {
	crgpu_descriptor_set set =
	    caps_set(r, r->load_layout, image->sample, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, false, true);
	if (!set || !r->load_pipeline[c])
		return;
	uint8_t out[256];
	memset(out, 0, sizeof(out));
	caps_dispatch(r, image, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, r->load_pipeline[c], set, NULL, 0, true, out);
	++r->uses;
	caps_layout layout;
	if (content->depth_known) {
		uint32_t wrong = 0;
		float first = 0.0f;
		for (uint32_t t = 0; t < 16; ++t) {
			float d;
			memcpy(&d, out + t * 16, sizeof(d));
			if (t == 0)
				first = d;
			wrong += fabsf(d - ((t % 4) < 2 ? content->depth_left : content->depth_right)) > 1e-3f;
		}
		if (wrong)
			fprintf(stderr, "  %s: %u depths loaded wrong (texel 0 %g, expected %g)\n", name, wrong, (double)first, (double)content->depth_left);
		CHECK(wrong == 0);
		++r->compared;
		return;
	}
	if (!content->known || !caps_comparable(name, &layout))
		return;
	uint32_t wrong = 0;
	for (uint32_t y = 0; y < CAPS_SIZE; ++y)
		for (uint32_t x = 0; x < CAPS_SIZE; ++x) {
			uint32_t want[4], got[4];
			caps_expected(c, &layout, x < 2 ? content->left : content->right, want);
			memcpy(got, out + (y * 4 + x) * 16, sizeof(got));
			for (uint32_t i = 0; i < 4; ++i)
				if (!caps_component_is(c, got[i], want[i], 1e-3f)) {
					if (wrong < 4)
						fprintf(stderr, "  %s: texel (%u, %u) component %u is 0x%08x, expected 0x%08x\n", name, x, y, i, got[i], want[i]);
					++wrong;
				}
		}
	CHECK(wrong == 0);
	++r->compared;
}

// Stage COPY: known bytes up to the whole image and back, byte for byte.
static void caps_copy(caps_run *r, caps_image *image, CRGPU_FORMAT format, const char *name) {
	uint32_t block_w = 0, block_h = 0, block_bytes = 0;
	CHECK(crgpu_format_get_texel_block(format, &block_w, &block_h, &block_bytes) == CR_SUCCESS);
	uint64_t row_pitch = 0, total = 0;
	crgpu_image_get_buffer_copy_size(image->image, 0, &row_pitch, &total);
	if (!block_bytes || !row_pitch || !total) {
		CHECK(false);
		return;
	}
	const uint32_t blocks_wide = (image->width + block_w - 1) / block_w;
	const uint32_t blocks_high = (image->height + block_h - 1) / block_h;
	uint8_t *bytes             = (uint8_t *)calloc(1, (size_t)total);
	if (!bytes)
		return;
	for (uint32_t by = 0; by < blocks_high; ++by)
		for (uint32_t b = 0; b < blocks_wide * block_bytes; ++b) {
			uint8_t v = (uint8_t)(by * 61u + b * 7u + 1u);
			// A depth format holds depths: float ones in [0, 1].
			if (format == CRGPU_FORMAT_D32_FLOAT && b % 4 == 3)
				v = 0x3E;
			bytes[(size_t)by * row_pitch + b] = v;
		}
	crgpu_buffer upload   = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, total, bytes);
	crgpu_buffer readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);
	if (upload && readback) {
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		copy.buffer_row_length = (uint32_t)(row_pitch / block_bytes * block_w);
		copy.array_layer_count = 1;
		copy.width             = image->width;
		copy.height            = image->height;
		copy.depth             = 1;
		caps_begin(r);
		caps_to(r->cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, upload, image->image, &copy) == CR_SUCCESS);
		caps_to(r->cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image->image, readback, &copy) == CR_SUCCESS);
		caps_submit(r);
		++r->uses;
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, total) == CR_SUCCESS);
			uint32_t wrong = 0;
			for (uint32_t by = 0; by < blocks_high; ++by)
				wrong += memcmp((const uint8_t *)mapped + (size_t)by * row_pitch, bytes + (size_t)by * row_pitch,
				                (size_t)blocks_wide * block_bytes) != 0;
			if (wrong)
				fprintf(stderr, "  %s: %u rows of the copy came back wrong\n", name, wrong);
			CHECK(wrong == 0);
			++r->compared;
			crgpu_buffer_unmap(readback);
		}
	}
	crgpu_buffer_destroy(readback);
	crgpu_buffer_destroy(upload);
	free(bytes);
}

// A graphics pipeline over [vertex] and [fragment] with one colour
// attachment of [format] (blended ONE / ONE where [blend]) or none, and a
// depth attachment of [depth_format] or none.
static CR_RESULT caps_graphics(crgpu_device device, crgpu_shader_module vertex, crgpu_shader_module fragment, CRGPU_FORMAT format, bool blend,
                               CRGPU_FORMAT depth_format, bool push, crgpu_graphics_pipeline *out_pipeline) {
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name         = "format capabilities";
	desc.vertex_module      = vertex;
	desc.fragment_module    = fragment;
	desc.primitive_topology = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode          = CRGPU_CULL_MODE_NONE;
	if (format != CRGPU_FORMAT_UNKNOWN) {
		desc.color_attachment_formats[0] = format;
		desc.color_attachment_count      = 1;
		if (blend) {
			desc.blend_attachments[0].blend_enable           = true;
			desc.blend_attachments[0].src_color_blend_factor = CRGPU_BLEND_FACTOR_ONE;
			desc.blend_attachments[0].dst_color_blend_factor = CRGPU_BLEND_FACTOR_ONE;
			desc.blend_attachments[0].color_blend_op         = CRGPU_BLEND_OP_ADD;
			desc.blend_attachments[0].src_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
			desc.blend_attachments[0].dst_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
			desc.blend_attachments[0].alpha_blend_op         = CRGPU_BLEND_OP_ADD;
		}
	}
	if (depth_format != CRGPU_FORMAT_UNKNOWN) {
		desc.depth_format       = depth_format;
		desc.depth_test_enable  = true;
		desc.depth_write_enable = true;
		desc.depth_compare_op   = CRGPU_COMPARE_OP_LESS;
	}
	if (push) {
		desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
		desc.push_constant_ranges[0].size        = 32;
		desc.push_constant_range_count           = 1;
	}
	*out_pipeline = NULL;
	return crgpu_graphics_pipeline_create(device, &desc, out_pipeline);
}

static void caps_viewport(crgpu_command_list cmd, uint32_t width, uint32_t height, uint32_t scissor_x) {
	CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f};
	crgpu_command_list_set_viewports(cmd, 0, 1, &viewport);
	CRGPU_SCISSOR_RECT scissor = {(float)scissor_x, 0.0f, (float)(width - scissor_x), (float)height};
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &scissor);
}

// Stage COLOR_ATTACHMENT (and BLEND): cleared to K, then V drawn over the
// right two columns, ONE / ONE where the format blends.
static void caps_color(caps_run *r, caps_image *image, CRGPU_FORMAT format, caps_class c, bool blend, caps_content *content) {
	crgpu_graphics_pipeline pipeline = NULL;
	CHECK(caps_graphics(r->device, r->vert, r->color[c], format, blend, CRGPU_FORMAT_UNKNOWN, true, &pipeline) == CR_SUCCESS);
	if (!pipeline)
		return;
	uint32_t v[4], k[4];
	caps_values(c, v, k);
	caps_begin(r);
	caps_to(r->cmd, image, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = image->view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	if (c == CAPS_FLOAT)
		memcpy(pass.color_attachments[0].clear_color, k, sizeof(k));
	pass.color_attachment_count = 1;
	pass.width                  = image->width;
	pass.height                 = image->height;
	crgpu_command_list_begin_rendering(r->cmd, &pass);
	caps_viewport(r->cmd, image->width, image->height, 2);
	crgpu_command_list_bind_graphics_pipeline(r->cmd, pipeline);
	uint32_t push[8] = {v[0], v[1], v[2], v[3], 0, 0, 0, 0};
	crgpu_command_list_push_graphics_constants(r->cmd, pipeline, 0, sizeof(push), push);
	crgpu_command_list_draw(r->cmd, 3, 0);
	crgpu_command_list_end_rendering(r->cmd);
	caps_submit(r);
	r->uses += blend ? 2 : 1;
	content->known = true;
	memcpy(content->left, k, sizeof(k));
	for (uint32_t i = 0; i < 4; ++i) {
		float fv, fk, sum;
		memcpy(&fv, &v[i], sizeof(fv));
		memcpy(&fk, &k[i], sizeof(fk));
		sum                = fv + fk;
		content->right[i] = v[i];
		if (blend)
			memcpy(&content->right[i], &sum, sizeof(sum));
	}
	crgpu_graphics_pipeline_destroy(pipeline);
}

// Stage STORAGE: V written to the left two columns, K to the right, by a
// compute shader that doesn't name the format.
static void caps_store(caps_run *r, caps_image *image, caps_class c, caps_content *content) {
	crgpu_descriptor_set set =
	    caps_set(r, r->store_layout, image->view, CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE, CRGPU_IMAGE_LAYOUT_GENERAL, false, false);
	if (!set || !r->store_pipeline[c])
		return;
	uint32_t push[8];
	caps_values(c, push, push + 4);
	caps_dispatch(r, image, CRGPU_IMAGE_LAYOUT_GENERAL, r->store_pipeline[c], set, push, sizeof(push), false, NULL);
	++r->uses;
	content->known = true;
	memcpy(content->left, push, 16);
	memcpy(content->right, push + 4, 16);
	// A depth format the adapter can store into: its depth is now V's
	// first component on the left and K's on the right, not what the
	// depth test left.
	if (content->depth_known) {
		memcpy(&content->depth_left, push, sizeof(float));
		memcpy(&content->depth_right, push + 4, sizeof(float));
	}
}

// Stage STORAGE_READ: every texel read through the storage binding (and
// written back as it was), compared with what the store left.
static void caps_storage_read(caps_run *r, caps_image *image, caps_class c, const char *name, const caps_content *content) {
	crgpu_descriptor_set set =
	    caps_set(r, r->rw_layout, image->view, CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE, CRGPU_IMAGE_LAYOUT_GENERAL, false, true);
	if (!set || !r->rw_pipeline[c])
		return;
	uint8_t out[256];
	memset(out, 0, sizeof(out));
	caps_dispatch(r, image, CRGPU_IMAGE_LAYOUT_GENERAL, r->rw_pipeline[c], set, NULL, 0, true, out);
	++r->uses;
	caps_layout layout;
	if (!content->known || !caps_comparable(name, &layout))
		return;
	uint32_t wrong = 0;
	for (uint32_t t = 0; t < 16; ++t) {
		uint32_t want[4], got[4];
		caps_expected(c, &layout, (t % 4) < 2 ? content->left : content->right, want);
		memcpy(got, out + t * 16, sizeof(got));
		for (uint32_t i = 0; i < 4; ++i)
			wrong += !caps_component_is(c, got[i], want[i], 1e-3f);
	}
	if (wrong)
		fprintf(stderr, "  %s: %u components read through storage wrong\n", name, wrong);
	CHECK(wrong == 0);
	++r->compared;
}

// Stage FILTERED: sampled linearly halfway between columns 1 and 2, which
// is the mean of the left and right values.
static void caps_filter(caps_run *r, caps_image *image, const char *name, const caps_content *content) {
	crgpu_descriptor_set set =
	    caps_set(r, r->sample_layout, image->sample, CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, true, true);
	if (!set || !r->sample_pipeline)
		return;
	uint8_t out[256];
	memset(out, 0, sizeof(out));
	caps_dispatch(r, image, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY, r->sample_pipeline, set, NULL, 0, true, out);
	++r->uses;
	float got[4];
	memcpy(got, out, sizeof(got));
	if (content->depth_known) {
		const float want = (content->depth_left + content->depth_right) * 0.5f;
		if (fabsf(got[0] - want) > 1e-3f)
			fprintf(stderr, "  %s: filtered depth %f, expected %f\n", name, got[0], want);
		CHECK(fabsf(got[0] - want) <= 1e-3f);
		++r->compared;
		return;
	}
	caps_layout layout;
	if (!content->known || !caps_comparable(name, &layout))
		return;
	uint32_t left[4], right[4];
	caps_expected(CAPS_FLOAT, &layout, content->left, left);
	caps_expected(CAPS_FLOAT, &layout, content->right, right);
	for (uint32_t i = 0; i < 4; ++i) {
		float l, rr;
		memcpy(&l, &left[i], sizeof(l));
		memcpy(&rr, &right[i], sizeof(rr));
		const float want = (l + rr) * 0.5f;
		if (fabsf(got[i] - want) > 0.02f)
			fprintf(stderr, "  %s: filtered component %u is %f, expected %f\n", name, i, got[i], want);
		CHECK(fabsf(got[i] - want) <= 0.02f);
	}
	++r->compared;
}

// Stage DEPTH_STENCIL_ATTACHMENT: cleared to 1, a draw at 0.5 passes
// LESS and writes its colour, one at 0.75 fails and doesn't; the colour
// read back is the first draw's everywhere, and the depth is 0.5.
static void caps_depth(caps_run *r, caps_image *image, CRGPU_FORMAT format, const char *name, caps_content *content) {
	crgpu_graphics_pipeline pipeline = NULL;
	CHECK(caps_graphics(r->device, r->vert, r->color[CAPS_FLOAT], CRGPU_FORMAT_R8G8B8A8_UNORM, false, format, true, &pipeline) == CR_SUCCESS);
	caps_image color;
	memset(&color, 0, sizeof(color));
	color.image  = make_image(r->device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM,
	                          image->width, image->height, "format capabilities depth colour");
	color.view   = make_image_view(color.image, CRGPU_IMAGE_ASPECT_COLOR);
	color.width  = image->width;
	color.height = image->height;
	uint64_t row_pitch = 0, total = 0;
	if (color.image)
		crgpu_image_get_buffer_copy_size(color.image, 0, &row_pitch, &total);
	crgpu_buffer readback = total ? make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL) : NULL;
	if (pipeline && color.view && readback) {
		caps_begin(r);
		caps_to(r->cmd, &color, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		caps_to(r->cmd, image, CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view = color.view;
		pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
		// make_image()'s clear value, which D3D12 was told of.
		pass.color_attachments[0].clear_color[0] = 0.4f;
		pass.color_attachments[0].clear_color[1] = 0.4f;
		pass.color_attachments[0].clear_color[2] = 0.4f;
		pass.color_attachments[0].clear_color[3] = 1.0f;
		pass.color_attachment_count              = 1;
		pass.depth_attachment.image_view         = image->view;
		pass.depth_attachment.depth_load_op      = CRGPU_LOAD_OP_CLEAR;
		pass.depth_attachment.depth_store_op     = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.stencil_load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.depth_attachment.stencil_store_op   = CRGPU_STORE_OP_STORE;
		pass.depth_attachment.clear_depth        = 1.0f;
		pass.width                               = image->width;
		pass.height                              = image->height;
		crgpu_command_list_begin_rendering(r->cmd, &pass);
		caps_viewport(r->cmd, image->width, image->height, 0);
		crgpu_command_list_bind_graphics_pipeline(r->cmd, pipeline);
		const float first[8]  = {1.0f, 0.0f, 0.0f, 1.0f, 0.5f, 0.0f, 0.0f, 0.0f};
		const float second[8] = {0.0f, 0.0f, 1.0f, 1.0f, 0.75f, 0.0f, 0.0f, 0.0f};
		crgpu_command_list_push_graphics_constants(r->cmd, pipeline, 0, sizeof(first), first);
		crgpu_command_list_draw(r->cmd, 3, 0);
		crgpu_command_list_push_graphics_constants(r->cmd, pipeline, 0, sizeof(second), second);
		crgpu_command_list_draw(r->cmd, 3, 0);
		crgpu_command_list_end_rendering(r->cmd);
		caps_to(r->cmd, &color, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		copy.buffer_row_length = (uint32_t)(row_pitch / 4);
		copy.array_layer_count = 1;
		copy.width             = image->width;
		copy.height            = image->height;
		copy.depth             = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, color.image, readback, &copy) == CR_SUCCESS);
		caps_submit(r);
		++r->uses;
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, total) == CR_SUCCESS);
			uint32_t wrong = 0;
			for (uint32_t y = 0; y < image->height; ++y)
				for (uint32_t x = 0; x < image->width; ++x)
					wrong += !pixel_is((const uint8_t *)mapped, (uint32_t)row_pitch, x, y, 255, 0, 0, 255);
			if (wrong)
				fprintf(stderr, "  %s: %u pixels of the depth-tested draws wrong\n", name, wrong);
			CHECK(wrong == 0);
			++r->compared;
			crgpu_buffer_unmap(readback);
		}
		content->depth_known = true;
		content->depth_left  = 0.5f;
		content->depth_right = 0.5f;
	}
	crgpu_buffer_destroy(readback);
	crgpu_image_view_destroy(color.view);
	crgpu_image_destroy(color.image);
	crgpu_graphics_pipeline_destroy(pipeline);
}

// Stage VERTEX: three vertices whose attribute at location 0 is V in
// [format], fetched and drawn into one texel of a four-component target of
// the class, read back.
static void caps_vertex(caps_run *r, CRGPU_FORMAT format, const char *name) {
	const caps_class c = caps_class_of(name);
	const CRGPU_FORMAT target_formats[3] = {CRGPU_FORMAT_R32G32B32A32_FLOAT, CRGPU_FORMAT_R32G32B32A32_UINT, CRGPU_FORMAT_R32G32B32A32_SINT};
	uint32_t v[4], k[4];
	caps_values(c, v, k);
	caps_layout layout;
	uint8_t attribute[16];
	memset(attribute, 0, sizeof(attribute));
	const char *kind = strrchr(name, '_');
	bool known       = caps_comparable(name, &layout) && kind && caps_encode(&layout, kind + 1, c, v, attribute);
	if (!known)
		memset(attribute, 0, sizeof(attribute));

	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                       = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name                      = "format capabilities vertex";
	desc.vertex_module                   = r->vertex_vert[c];
	desc.fragment_module                 = r->vertex_frag[c];
	desc.vertex_attributes[0].location   = 0;
	desc.vertex_attributes[0].binding    = 0;
	desc.vertex_attributes[0].format     = format;
	desc.vertex_attribute_count          = 1;
	desc.vertex_bindings[0].binding      = 0;
	desc.vertex_bindings[0].stride       = 16;
	desc.vertex_binding_count            = 1;
	desc.primitive_topology              = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                       = CRGPU_CULL_MODE_NONE;
	desc.color_attachment_formats[0]     = target_formats[c];
	desc.color_attachment_count          = 1;
	crgpu_graphics_pipeline pipeline   = NULL;
	CHECK(crgpu_graphics_pipeline_create(r->device, &desc, &pipeline) == CR_SUCCESS);

	uint8_t vertices[48];
	for (uint32_t i = 0; i < 3; ++i)
		memcpy(vertices + i * 16, attribute, 16);
	crgpu_buffer buffer    = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(vertices), vertices);
	crgpu_vertex_buffer_binding view = make_binding(buffer, 0, sizeof(vertices));
	caps_image target;
	memset(&target, 0, sizeof(target));
	crgpu_image_desc image_desc;
	memset(&image_desc, 0, sizeof(image_desc));
	image_desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	image_desc.usage              = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	image_desc.type               = CRGPU_IMAGE_TYPE_2D;
	image_desc.format             = target_formats[c];
	image_desc.clear_value.format = target_formats[c];
	image_desc.width              = 1;
	image_desc.height             = 1;
	image_desc.depth              = 1;
	image_desc.array_layers       = 1;
	image_desc.mip_levels         = 1;
	image_desc.debug_name         = "format capabilities vertex target";
	CHECK(crgpu_image_create(r->device, &image_desc, &target.image) == CR_SUCCESS);
	target.view   = make_image_view(target.image, CRGPU_IMAGE_ASPECT_COLOR);
	target.width  = 1;
	target.height = 1;
	uint64_t row_pitch = 0, total = 0;
	if (target.image)
		crgpu_image_get_buffer_copy_size(target.image, 0, &row_pitch, &total);
	crgpu_buffer readback = total ? make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL) : NULL;
	if (pipeline && buffer && target.view && readback) {
		caps_begin(r);
		caps_to(r->cmd, &target, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view = target.view;
		pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
		pass.color_attachment_count          = 1;
		pass.width                           = 1;
		pass.height                          = 1;
		crgpu_command_list_begin_rendering(r->cmd, &pass);
		caps_viewport(r->cmd, 1, 1, 0);
		crgpu_command_list_bind_graphics_pipeline(r->cmd, pipeline);
		crgpu_command_list_set_vertex_buffers(r->cmd, 0, 1, &view);
		crgpu_command_list_draw(r->cmd, 3, 0);
		crgpu_command_list_end_rendering(r->cmd);
		caps_to(r->cmd, &target, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		copy.buffer_row_length = (uint32_t)(row_pitch / 16);
		copy.array_layer_count = 1;
		copy.width             = 1;
		copy.height            = 1;
		copy.depth             = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, target.image, readback, &copy) == CR_SUCCESS);
		caps_submit(r);
		++r->uses;
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped && known) {
			CHECK(crgpu_buffer_invalidate(readback, 0, total) == CR_SUCCESS);
			uint32_t want[4], got[4];
			caps_expected(c, &layout, v, want);
			memcpy(got, mapped, sizeof(got));
			uint32_t wrong = 0;
			for (uint32_t i = 0; i < 4; ++i)
				wrong += !caps_component_is(c, got[i], want[i], 1e-3f);
			if (wrong)
				fprintf(stderr, "  %s: the vertex attribute fetched (0x%08x, 0x%08x, 0x%08x, 0x%08x), expected (0x%08x, 0x%08x, 0x%08x, 0x%08x)\n",
				        name, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
			CHECK(wrong == 0);
			++r->compared;
		}
		if (mapped)
			crgpu_buffer_unmap(readback);
	}
	crgpu_buffer_destroy(readback);
	crgpu_image_view_destroy(target.view);
	crgpu_image_destroy(target.image);
	crgpu_buffer_destroy(buffer);
	crgpu_graphics_pipeline_destroy(pipeline);
}

// Every use [caps] reports of [format], on the run's device.
static void caps_use_format(caps_run *r, CRGPU_FORMAT format, const char *name, CRGPU_FORMAT_CAPABILITIES caps) {
	const caps_class c = caps_class_of(name);
	if (caps & CRGPU_FORMAT_CAPABILITY_VERTEX)
		caps_vertex(r, format, name);
	CRGPU_IMAGE_USAGE usage = 0;
	if (caps & CRGPU_FORMAT_CAPABILITY_SAMPLED)
		usage |= CRGPU_IMAGE_USAGE_SAMPLED;
	if (caps & CRGPU_FORMAT_CAPABILITY_STORAGE)
		usage |= CRGPU_IMAGE_USAGE_STORAGE;
	if (caps & CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT)
		usage |= CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT;
	if (caps & CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT)
		usage |= CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT;
	if (caps & CRGPU_FORMAT_CAPABILITY_COPY)
		usage |= CRGPU_IMAGE_USAGE_TRANSFER_SRC | CRGPU_IMAGE_USAGE_TRANSFER_DST;
	if (!usage)
		return;

	// 4 x 4, or one block where a block is bigger.
	uint32_t block_w = 1, block_h = 1, block_bytes = 0;
	crgpu_format_get_texel_block(format, &block_w, &block_h, &block_bytes);
	caps_image image;
	memset(&image, 0, sizeof(image));
	image.width  = block_w > CAPS_SIZE ? block_w : CAPS_SIZE;
	image.height = block_h > CAPS_SIZE ? block_h : CAPS_SIZE;
	const bool depth = (caps & CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT) != 0;
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = usage;
	desc.type               = CRGPU_IMAGE_TYPE_2D;
	desc.format             = format;
	desc.clear_value.format = format;
	if (depth)
		desc.clear_value.depth_stencil.depth = 1.0f;
	else if (c == CAPS_FLOAT)
		desc.clear_value.color[1] = 1.0f;
	desc.width        = image.width;
	desc.height       = image.height;
	desc.depth        = 1;
	desc.array_layers = 1;
	desc.mip_levels   = 1;
	desc.debug_name   = name;
	CHECK(crgpu_image_create(r->device, &desc, &image.image) == CR_SUCCESS);
	if (!image.image) {
		fprintf(stderr, "  %s: no image of usage 0x%x\n", name, (unsigned)usage);
		return;
	}
	const bool stencil = format == CRGPU_FORMAT_D24_UNORM_S8_UINT || format == CRGPU_FORMAT_D32_FLOAT_S8X24_UINT;
	image.view   = make_image_view(image.image, depth ? (CRGPU_IMAGE_ASPECT_DEPTH | (stencil ? CRGPU_IMAGE_ASPECT_STENCIL : 0))
	                                                  : CRGPU_IMAGE_ASPECT_COLOR);
	image.sample = depth ? make_image_view(image.image, CRGPU_IMAGE_ASPECT_DEPTH) : NULL;
	if (!depth)
		image.sample = image.view;
	image.layout = CRGPU_IMAGE_LAYOUT_UNDEFINED;
	caps_content content;
	memset(&content, 0, sizeof(content));
	if (image.view && image.sample) {
		if (caps & CRGPU_FORMAT_CAPABILITY_COPY)
			caps_copy(r, &image, format, name);
		if (depth)
			caps_depth(r, &image, format, name, &content);
		if (caps & CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT) {
			caps_color(r, &image, format, c, (caps & CRGPU_FORMAT_CAPABILITY_BLEND) != 0, &content);
			if (caps & CRGPU_FORMAT_CAPABILITY_SAMPLED)
				caps_check_load(r, &image, c, name, &content);
		}
		if (caps & CRGPU_FORMAT_CAPABILITY_STORAGE) {
			caps_store(r, &image, c, &content);
			if (caps & CRGPU_FORMAT_CAPABILITY_SAMPLED)
				caps_check_load(r, &image, c, name, &content);
			if (caps & CRGPU_FORMAT_CAPABILITY_STORAGE_READ)
				caps_storage_read(r, &image, c, name, &content);
		}
		// A format only copied and sampled (a block format), or a depth
		// format: loaded once all the same.
		if ((caps & CRGPU_FORMAT_CAPABILITY_SAMPLED) && !(caps & (CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT | CRGPU_FORMAT_CAPABILITY_STORAGE)))
			caps_check_load(r, &image, c, name, &content);
		if (caps & CRGPU_FORMAT_CAPABILITY_FILTERED)
			caps_filter(r, &image, name, &content);
	}
	if (image.sample != image.view)
		crgpu_image_view_destroy(image.sample);
	crgpu_image_view_destroy(image.view);
	crgpu_image_destroy(image.image);
}

// Fault 1 of the draft: a B5G6R5_UNORM texel cleared to red reads 0xF800
// as a 16-bit word (red in the high bits, as DXGI lays it out), where the
// adapter renders to and copies the format.
static void caps_b5g6r5(caps_run *r, CRGPU_FORMAT_CAPABILITIES caps) {
	const CRGPU_FORMAT_CAPABILITIES needed = CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT | CRGPU_FORMAT_CAPABILITY_COPY;
	if ((caps & needed) != needed) {
		printf("crgpu_objects_test: the adapter doesn't render to and copy B5G6R5_UNORM (0x%03x), its layout not checked\n", (unsigned)caps);
		return;
	}
	caps_image image;
	memset(&image, 0, sizeof(image));
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	desc.type               = CRGPU_IMAGE_TYPE_2D;
	desc.format             = CRGPU_FORMAT_B5G6R5_UNORM;
	desc.clear_value.format = CRGPU_FORMAT_B5G6R5_UNORM;
	desc.clear_value.color[0] = 1.0f;
	desc.clear_value.color[3] = 1.0f;
	desc.width = desc.height = desc.depth = desc.array_layers = desc.mip_levels = 1;
	desc.debug_name                                                            = "B5G6R5";
	CHECK(crgpu_image_create(r->device, &desc, &image.image) == CR_SUCCESS);
	image.view  = make_image_view(image.image, CRGPU_IMAGE_ASPECT_COLOR);
	image.width = image.height = 1;
	uint64_t row_pitch = 0, total = 0;
	if (image.image)
		crgpu_image_get_buffer_copy_size(image.image, 0, &row_pitch, &total);
	crgpu_buffer readback = total ? make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL) : NULL;
	if (image.view && readback) {
		caps_begin(r);
		caps_to(r->cmd, &image, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_command_list_clear_color_attachment(r->cmd, image.view, 1.0f, 0.0f, 0.0f, 1.0f, 1, 1);
		caps_to(r->cmd, &image, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		// The row length from the size query's pitch (crgpu.h): a tight
		// 2-byte row (0) is refused where the pitch is 256-aligned (D3D12).
		copy.buffer_row_length = (uint32_t)(row_pitch / 2);
		copy.array_layer_count = 1;
		copy.width = copy.height = copy.depth = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image.image, readback, &copy) == CR_SUCCESS);
		caps_submit(r);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, total) == CR_SUCCESS);
			uint16_t word = 0;
			memcpy(&word, mapped, sizeof(word));
			printf("crgpu_objects_test: a B5G6R5_UNORM texel cleared to red reads 0x%04x\n", word);
			CHECK(word == 0xF800);
			crgpu_buffer_unmap(readback);
		}
	}
	crgpu_buffer_destroy(readback);
	crgpu_image_view_destroy(image.view);
	crgpu_image_destroy(image.image);
}

// The blend refusal on [device] (made with independent blend where the
// adapter has it, never dual-source): the draft's cases, then every format
// blended, accepted exactly where it has BLEND.
static void caps_refusals(crgpu_device device, crgpu_adapter adapter, bool independent) {
	crgpu_shader_module vertex   = make_module(device, &crgpu_test_objects_caps_vert, "caps refusals vertex");
	crgpu_shader_module floats   = make_module(device, &crgpu_test_objects_caps_color_float_frag, "caps refusals float");
	crgpu_shader_module uints    = make_module(device, &crgpu_test_objects_caps_color_uint_frag, "caps refusals uint");
	crgpu_graphics_pipeline pipe = NULL;
	if (!vertex || !floats || !uints) {
		CHECK(false);
		goto done;
	}
	// One R32_UINT attachment blended: no API blends an integer format.
	pipe = NULL;
	CHECK(caps_graphics(device, vertex, uints, CRGPU_FORMAT_R32_UINT, true, CRGPU_FORMAT_UNKNOWN, true, &pipe) == CR_RESULT_GPU_INVALID_FORMAT);
	CHECK(pipe == NULL);
	CHECK(caps_graphics(device, vertex, uints, CRGPU_FORMAT_R32_UINT, false, CRGPU_FORMAT_UNKNOWN, true, &pipe) == CR_SUCCESS);
	CHECK(pipe != NULL);
	crgpu_graphics_pipeline_destroy(pipe);

	// UNKNOWN blended.
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                                   = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.vertex_module                               = vertex;
	desc.fragment_module                             = floats;
	desc.primitive_topology                          = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.color_attachment_formats[0]                 = CRGPU_FORMAT_UNKNOWN;
	desc.color_attachment_count                      = 1;
	desc.blend_attachments[0].blend_enable           = true;
	desc.blend_attachments[0].src_color_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	desc.blend_attachments[0].dst_color_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	desc.blend_attachments[0].src_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	desc.blend_attachments[0].dst_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	desc.push_constant_ranges[0].stage_flags         = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size                = 32;
	desc.push_constant_range_count                   = 1;
	pipe                                             = NULL;
	CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipe) == CR_RESULT_GPU_INVALID_FORMAT);
	CHECK(pipe == NULL);

	// Two attachments, R8G8B8A8_UNORM blended and R32_UINT not: accepted
	// (independent blend, where the adapter has it).
	if (independent) {
		desc.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
		desc.color_attachment_formats[1] = CRGPU_FORMAT_R32_UINT;
		desc.color_attachment_count      = 2;
		CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipe) == CR_SUCCESS);
		CHECK(pipe != NULL);
		crgpu_graphics_pipeline_destroy(pipe);
		// And the other way round: attachment 1 blended, R32_UINT.
		desc.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
		desc.blend_attachments[1]        = desc.blend_attachments[0];
		memset(&desc.blend_attachments[0], 0, sizeof(desc.blend_attachments[0]));
		pipe = NULL;
		CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipe) == CR_RESULT_GPU_INVALID_FORMAT);
		CHECK(pipe == NULL);
	} else {
		printf("crgpu_objects_test: no independent blend, the two-attachment blend cases skipped\n");
	}

	// The order: the blend checks before the format's.
	memset(&desc.blend_attachments, 0, sizeof(desc.blend_attachments));
	desc.fragment_module                             = uints;
	desc.color_attachment_formats[0]                 = CRGPU_FORMAT_R32_UINT;
	desc.color_attachment_count                      = 1;
	desc.blend_attachments[0].blend_enable           = true;
	desc.blend_attachments[0].src_color_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	desc.blend_attachments[0].dst_color_blend_factor = 14u;
	desc.blend_attachments[0].src_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	desc.blend_attachments[0].dst_alpha_blend_factor = CRGPU_BLEND_FACTOR_ONE;
	pipe                                             = NULL;
	CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipe) == CR_RESULT_GPU_INVALID_BLEND_FACTOR);
	CHECK(pipe == NULL);
	desc.blend_attachments[0].dst_color_blend_factor = CRGPU_BLEND_FACTOR_SRC1_COLOR;
	pipe                                             = NULL;
	CHECK(crgpu_graphics_pipeline_create(device, &desc, &pipe) == CR_RESULT_GPU_FEATURE_NOT_SUPPORTED);
	CHECK(pipe == NULL);

	// Every format blended into: made exactly where the adapter blends it.
	uint32_t made = 0, refused = 0;
	for (size_t i = 0; i < CAPS_FORMAT_COUNT; ++i) {
		CRGPU_FORMAT_CAPABILITIES caps = 0;
		CHECK(crgpu_adapter_get_format_capabilities(adapter, caps_formats[i].format, &caps) == CR_SUCCESS);
		const bool blends = (caps & CRGPU_FORMAT_CAPABILITY_BLEND) != 0;
		pipe              = (crgpu_graphics_pipeline)(uintptr_t)1;
		const CR_RESULT r = caps_graphics(device, vertex, floats, caps_formats[i].format, true, CRGPU_FORMAT_UNKNOWN, true, &pipe);
		if ((r == CR_SUCCESS) != blends || (!blends && r != CR_RESULT_GPU_INVALID_FORMAT))
			fprintf(stderr, "  %s blended: %s (BLEND %s)\n", caps_formats[i].name, cr_result_str(r), blends ? "yes" : "no");
		CHECK(blends ? r == CR_SUCCESS : r == CR_RESULT_GPU_INVALID_FORMAT);
		CHECK(blends ? pipe != NULL : pipe == NULL);
		made += r == CR_SUCCESS;
		refused += r == CR_RESULT_GPU_INVALID_FORMAT;
		if (r == CR_SUCCESS)
			crgpu_graphics_pipeline_destroy(pipe);
	}
	printf("crgpu_objects_test: a pipeline blending into each format: %u made, %u refused\n", made, refused);

done:
	crgpu_shader_module_destroy(uints);
	crgpu_shader_module_destroy(floats);
	crgpu_shader_module_destroy(vertex);
}

// Card S51 on one adapter: the blend refusal, then every capability each
// format reports used once, under the API's validation, on a device made
// with the block-format bits the adapter has.
static void test_format_capabilities(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	caps_run r;
	memset(&r, 0, sizeof(r));
	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.required_features  = supported & (CRGPU_FEATURE_TEXTURE_COMPRESSION_BC | CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR |
	                                             CRGPU_FEATURE_INDEPENDENT_BLEND);
	device_desc.direct_queue_count = 1;
	device_desc.max_descriptors    = 16;
	device_desc.max_samplers       = 4;
	device_desc.debug_name         = "crgpu_objects_test format capabilities";
	CHECK(crgpu_device_create(adapter, &device_desc, &r.device) == CR_SUCCESS);
	if (!r.device)
		return;
	caps_refusals(r.device, adapter, (supported & CRGPU_FEATURE_INDEPENDENT_BLEND) != 0);

	CHECK(crgpu_command_queue_get(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r.queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(r.device, &allocator_desc, &r.allocator) == CR_SUCCESS);
	if (r.allocator)
		CHECK(crgpu_command_list_create(r.allocator, &r.cmd) == CR_SUCCESS);

	const crgpu_test_shader *loads[3]    = {&crgpu_test_objects_caps_load_float_comp, &crgpu_test_objects_caps_load_uint_comp,
	                                        &crgpu_test_objects_caps_load_sint_comp};
	const crgpu_test_shader *stores[3]   = {&crgpu_test_objects_caps_store_float_comp, &crgpu_test_objects_caps_store_uint_comp,
	                                        &crgpu_test_objects_caps_store_sint_comp};
	const crgpu_test_shader *rws[3]      = {&crgpu_test_objects_caps_rw_float_comp, &crgpu_test_objects_caps_rw_uint_comp,
	                                        &crgpu_test_objects_caps_rw_sint_comp};
	const crgpu_test_shader *colors[3]   = {&crgpu_test_objects_caps_color_float_frag, &crgpu_test_objects_caps_color_uint_frag,
	                                        &crgpu_test_objects_caps_color_sint_frag};
	const crgpu_test_shader *vverts[3]   = {&crgpu_test_objects_caps_vertex_float_vert, &crgpu_test_objects_caps_vertex_uint_vert,
	                                        &crgpu_test_objects_caps_vertex_sint_vert};
	const crgpu_test_shader *vfrags[3]   = {&crgpu_test_objects_caps_vertex_float_frag, &crgpu_test_objects_caps_vertex_uint_frag,
	                                        &crgpu_test_objects_caps_vertex_sint_frag};
	const CRGPU_DESCRIPTOR_TYPE load_types[2]   = {CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	const CRGPU_DESCRIPTOR_TYPE sample_types[3] = {CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, CRGPU_DESCRIPTOR_TYPE_SAMPLER,
	                                               CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	const CRGPU_DESCRIPTOR_TYPE store_types[1]  = {CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE};
	const CRGPU_DESCRIPTOR_TYPE rw_types[2]     = {CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	r.load_layout   = caps_layout_of(r.device, load_types, 2);
	r.sample_layout = caps_layout_of(r.device, sample_types, 3);
	r.store_layout  = caps_layout_of(r.device, store_types, 1);
	r.rw_layout     = caps_layout_of(r.device, rw_types, 2);
	for (uint32_t c = 0; c < 3; ++c) {
		r.load[c]              = make_module(r.device, loads[c], "caps load");
		r.store[c]             = make_module(r.device, stores[c], "caps store");
		r.rw[c]                = make_module(r.device, rws[c], "caps read-write");
		r.color[c]             = make_module(r.device, colors[c], "caps colour");
		r.vertex_vert[c]       = make_module(r.device, vverts[c], "caps vertex");
		r.vertex_frag[c]       = make_module(r.device, vfrags[c], "caps vertex fragment");
		r.load_pipeline[c]     = caps_compute(r.device, r.load[c], r.load_layout, 0, "caps load");
		r.store_pipeline[c]    = caps_compute(r.device, r.store[c], r.store_layout, 32, "caps store");
		r.rw_pipeline[c]       = caps_compute(r.device, r.rw[c], r.rw_layout, 0, "caps read-write");
	}
	r.sample          = make_module(r.device, &crgpu_test_objects_caps_sample_comp, "caps sample");
	r.vert            = make_module(r.device, &crgpu_test_objects_caps_vert, "caps vertex");
	r.sample_pipeline = caps_compute(r.device, r.sample, r.sample_layout, 0, "caps sample");

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	pool_desc.pool_sizes[0].count           = 1;
	pool_desc.pool_sizes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
	pool_desc.pool_sizes[1].count           = 1;
	pool_desc.pool_sizes[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[2].count           = 1;
	pool_desc.pool_sizes[3].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	pool_desc.pool_sizes[3].count           = 1;
	pool_desc.pool_size_count               = 4;
	CHECK(crgpu_descriptor_pool_create(r.device, &pool_desc, &r.pool) == CR_SUCCESS);
	crgpu_sampler_desc sampler_desc;
	memset(&sampler_desc, 0, sizeof(sampler_desc));
	sampler_desc.base.type      = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	sampler_desc.mag_filter     = CRGPU_FILTER_LINEAR;
	sampler_desc.min_filter     = CRGPU_FILTER_LINEAR;
	sampler_desc.mipmap_filter  = CRGPU_FILTER_NEAREST;
	sampler_desc.address_mode_u = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_v = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_w = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.max_lod        = 0.0f;
	sampler_desc.max_anisotropy = 1.0f;
	sampler_desc.debug_name     = "caps linear";
	CHECK(crgpu_sampler_create(r.device, &sampler_desc, &r.sampler) == CR_SUCCESS);
	r.out          = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC, 256, NULL);
	r.out_readback = make_buffer(r.device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, 256, NULL);

	if (r.cmd && r.pool && r.sampler && r.out && r.out_readback && r.vert && r.sample_pipeline) {
		for (size_t i = 0; i < CAPS_FORMAT_COUNT; ++i) {
			CRGPU_FORMAT_CAPABILITIES caps = 0;
			CHECK(crgpu_adapter_get_format_capabilities(adapter, caps_formats[i].format, &caps) == CR_SUCCESS);
			if (!caps)
				continue;
			const uint32_t failures_before = (uint32_t)failures;
			caps_use_format(&r, caps_formats[i].format, caps_formats[i].name, caps);
			++r.formats;
			if ((uint32_t)failures != failures_before)
				fprintf(stderr, "  %s (0x%03x): a use failed\n", caps_formats[i].name, (unsigned)caps);
		}
		CRGPU_FORMAT_CAPABILITIES b5g6r5 = 0;
		CHECK(crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_B5G6R5_UNORM, &b5g6r5) == CR_SUCCESS);
		caps_b5g6r5(&r, b5g6r5);
		printf("crgpu_objects_test: format capabilities: %u formats with a use, %u uses made, %u compared\n", r.formats, r.uses, r.compared);
	}

	crgpu_buffer_destroy(r.out_readback);
	crgpu_buffer_destroy(r.out);
	crgpu_sampler_destroy(r.sampler);
	crgpu_descriptor_pool_destroy(r.pool);
	crgpu_compute_pipeline_destroy(r.sample_pipeline);
	crgpu_shader_module_destroy(r.vert);
	crgpu_shader_module_destroy(r.sample);
	for (uint32_t c = 0; c < 3; ++c) {
		crgpu_compute_pipeline_destroy(r.rw_pipeline[c]);
		crgpu_compute_pipeline_destroy(r.store_pipeline[c]);
		crgpu_compute_pipeline_destroy(r.load_pipeline[c]);
		crgpu_shader_module_destroy(r.vertex_frag[c]);
		crgpu_shader_module_destroy(r.vertex_vert[c]);
		crgpu_shader_module_destroy(r.color[c]);
		crgpu_shader_module_destroy(r.rw[c]);
		crgpu_shader_module_destroy(r.store[c]);
		crgpu_shader_module_destroy(r.load[c]);
	}
	crgpu_descriptor_set_layout_destroy(r.rw_layout);
	crgpu_descriptor_set_layout_destroy(r.store_layout);
	crgpu_descriptor_set_layout_destroy(r.sample_layout);
	crgpu_descriptor_set_layout_destroy(r.load_layout);
	crgpu_command_list_destroy(r.cmd);
	crgpu_command_allocator_destroy(r.allocator);
	crgpu_device_destroy(r.device);
}

// ---- Block formats (card S48) ---------------------------------------------

// The texel block the test expects of [format], worked out here rather than
// read from the library: BC's and ASTC's from their specifications, the
// packed 4:2:2 formats' as Vulkan's matching _422 formats have them (2 x 1),
// and every other named format a texel of crgpu_format_get_bit_count()'s
// whole bytes. False for a format with no block: UNKNOWN, R1_UNORM, the
// planar formats and any value CRGPU_FORMAT doesn't name.
static bool expected_texel_block(
    uint32_t format,
    uint32_t *out_width,
    uint32_t *out_height,
    uint32_t *out_bytes) {
	static const uint8_t astc[14][2] = {{4, 4}, {5, 4},  {5, 5},  {6, 5},  {6, 6},   {8, 5},   {8, 6},
	                                    {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}};
	*out_width                       = 1;
	*out_height                      = 1;
	*out_bytes                       = 0;
	if (format >= CRGPU_FORMAT_ASTC_4X4_UNORM && format <= CRGPU_FORMAT_ASTC_12X12_UNORM_SRGB) {
		const uint32_t size = (format - CRGPU_FORMAT_ASTC_4X4_UNORM) / 2;
		*out_width          = astc[size][0];
		*out_height         = astc[size][1];
		*out_bytes          = 16;
		return true;
	}
	switch (format) {
	case CRGPU_FORMAT_BC1_TYPELESS:
	case CRGPU_FORMAT_BC1_UNORM:
	case CRGPU_FORMAT_BC1_UNORM_SRGB:
	case CRGPU_FORMAT_BC4_TYPELESS:
	case CRGPU_FORMAT_BC4_UNORM:
	case CRGPU_FORMAT_BC4_SNORM:
		*out_width  = 4;
		*out_height = 4;
		*out_bytes  = 8;
		return true;
	case CRGPU_FORMAT_BC2_TYPELESS:
	case CRGPU_FORMAT_BC2_UNORM:
	case CRGPU_FORMAT_BC2_UNORM_SRGB:
	case CRGPU_FORMAT_BC3_TYPELESS:
	case CRGPU_FORMAT_BC3_UNORM:
	case CRGPU_FORMAT_BC3_UNORM_SRGB:
	case CRGPU_FORMAT_BC5_TYPELESS:
	case CRGPU_FORMAT_BC5_UNORM:
	case CRGPU_FORMAT_BC5_SNORM:
	case CRGPU_FORMAT_BC6H_TYPELESS:
	case CRGPU_FORMAT_BC6H_UF16:
	case CRGPU_FORMAT_BC6H_SF16:
	case CRGPU_FORMAT_BC7_TYPELESS:
	case CRGPU_FORMAT_BC7_UNORM:
	case CRGPU_FORMAT_BC7_UNORM_SRGB:
		*out_width  = 4;
		*out_height = 4;
		*out_bytes  = 16;
		return true;
	case CRGPU_FORMAT_R8G8_B8G8_UNORM:
	case CRGPU_FORMAT_G8R8_G8B8_UNORM:
	case CRGPU_FORMAT_YUY2:
		*out_width = 2;
		*out_bytes = 4;
		return true;
	case CRGPU_FORMAT_Y210:
	case CRGPU_FORMAT_Y216:
		*out_width = 2;
		*out_bytes = 8;
		return true;
	case CRGPU_FORMAT_UNKNOWN:
	case CRGPU_FORMAT_R1_UNORM:
	case CRGPU_FORMAT_NV12:
	case CRGPU_FORMAT_P010:
	case CRGPU_FORMAT_P016:
	case CRGPU_FORMAT_420_OPAQUE:
	case CRGPU_FORMAT_NV11:
	case CRGPU_FORMAT_P208:
	case CRGPU_FORMAT_V208:
	case CRGPU_FORMAT_V408:
		return false;
	default:
		break;
	}
	if (format > CRGPU_FORMAT_V408)
		return false;
	const uint32_t bits = crgpu_format_get_bit_count(format);
	if (bits == 0 || bits % 8 != 0)
		return false;
	*out_bytes = bits / 8;
	return true;
}

// One value of crgpu_format_get_texel_block(): its block as expected, or
// CR_RESULT_GPU_INVALID_FORMAT with nothing written. False on a mismatch.
static bool texel_block_is_expected(uint32_t format) {
	uint32_t want_w = 0, want_h = 0, want_bytes = 0;
	const bool has = expected_texel_block(format, &want_w, &want_h, &want_bytes);
	uint32_t w = 0xA5A5u, h = 0xA5A5u, bytes = 0xA5A5u;
	const CR_RESULT result = crgpu_format_get_texel_block((CRGPU_FORMAT)format, &w, &h, &bytes);
	if (has)
		return result == CR_SUCCESS && w == want_w && h == want_h && bytes == want_bytes;
	return result == CR_RESULT_GPU_INVALID_FORMAT && w == 0xA5A5u && h == 0xA5A5u && bytes == 0xA5A5u;
}

static void test_texel_blocks(void) {
	uint32_t wrong = 0;
	for (uint32_t format = 0; format <= 1100; ++format) {
		if (!texel_block_is_expected(format)) {
			if (wrong < 8)
				fprintf(stderr, "crgpu_objects_test: crgpu_format_get_texel_block(%u) isn't as expected\n", format);
			++wrong;
		}
	}
	CHECK(wrong == 0);
	CHECK(texel_block_is_expected(0x7FFFFFFFu));
	CHECK(texel_block_is_expected(UINT32_MAX));

	// The draft's named cases, spelled out.
	uint32_t w = 0, h = 0, bytes = 0;
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_B4G4R4A4_UNORM, &w, &h, &bytes) == CR_SUCCESS && w == 1 && h == 1 && bytes == 2);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_YUY2, &w, &h, &bytes) == CR_SUCCESS && w == 2 && h == 1 && bytes == 4);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_Y216, &w, &h, &bytes) == CR_SUCCESS && w == 2 && h == 1 && bytes == 8);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_AYUV, &w, &h, &bytes) == CR_SUCCESS && w == 1 && h == 1 && bytes == 4);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_BC1_UNORM, &w, &h, &bytes) == CR_SUCCESS && w == 4 && h == 4 && bytes == 8);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_BC7_UNORM_SRGB, &w, &h, &bytes) == CR_SUCCESS && w == 4 && h == 4 && bytes == 16);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_ASTC_5X4_UNORM, &w, &h, &bytes) == CR_SUCCESS && w == 5 && h == 4 && bytes == 16);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_ASTC_12X10_UNORM_SRGB, &w, &h, &bytes) == CR_SUCCESS && w == 12 && h == 10 && bytes == 16);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_R8G8B8A8_UNORM, &w, &h, &bytes) == CR_SUCCESS && w == 1 && h == 1 && bytes == 4);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_NV12, &w, &h, &bytes) == CR_RESULT_GPU_INVALID_FORMAT);
	CHECK(crgpu_format_get_texel_block((CRGPU_FORMAT)116, &w, &h, &bytes) == CR_RESULT_GPU_INVALID_FORMAT);
	CHECK(crgpu_format_get_texel_block((CRGPU_FORMAT)133, &w, &h, &bytes) == CR_RESULT_GPU_INVALID_FORMAT);
	CHECK(crgpu_format_get_texel_block((CRGPU_FORMAT)1028, &w, &h, &bytes) == CR_RESULT_GPU_INVALID_FORMAT);

	// The format first, then each output in order; nothing written on a
	// refusal.
	w = h = bytes = 7;
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_UNKNOWN, NULL, NULL, NULL) == CR_RESULT_GPU_INVALID_FORMAT);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_BC7_UNORM, NULL, &h, &bytes) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_BC7_UNORM, &w, NULL, &bytes) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_format_get_texel_block(CRGPU_FORMAT_BC7_UNORM, &w, &h, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(w == 7 && h == 7 && bytes == 7);

	// Q8: ASTC has no whole number of bits a texel; BC keeps its averages.
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_ASTC_4X4_UNORM) == 0);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_ASTC_12X12_UNORM_SRGB) == 0);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_BC1_UNORM) == 4);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_BC7_UNORM) == 8);

	// The 28 names.
	CHECK(crgpu_format_from_string("ASTC_4X4_UNORM") == CRGPU_FORMAT_ASTC_4X4_UNORM);
	CHECK(crgpu_format_from_string("ASTC_4X4_UNORM_SRGB") == CRGPU_FORMAT_ASTC_4X4_UNORM_SRGB);
	CHECK(crgpu_format_from_string("ASTC_10X5_UNORM") == CRGPU_FORMAT_ASTC_10X5_UNORM);
	CHECK(crgpu_format_from_string("ASTC_12X12_UNORM_SRGB") == CRGPU_FORMAT_ASTC_12X12_UNORM_SRGB);
}

// The BC formats an image is made of: every one but the TYPELESS ones.
static const CRGPU_FORMAT block_bc_formats[] = {
    CRGPU_FORMAT_BC1_UNORM,      CRGPU_FORMAT_BC1_UNORM_SRGB, CRGPU_FORMAT_BC2_UNORM, CRGPU_FORMAT_BC2_UNORM_SRGB, CRGPU_FORMAT_BC3_UNORM,
    CRGPU_FORMAT_BC3_UNORM_SRGB, CRGPU_FORMAT_BC4_UNORM,      CRGPU_FORMAT_BC4_SNORM, CRGPU_FORMAT_BC5_UNORM,      CRGPU_FORMAT_BC5_SNORM,
    CRGPU_FORMAT_BC6H_UF16,      CRGPU_FORMAT_BC6H_SF16,      CRGPU_FORMAT_BC7_UNORM, CRGPU_FORMAT_BC7_UNORM_SRGB,
};

static crgpu_image_desc block_image_desc(
    CRGPU_FORMAT format,
    uint32_t width,
    uint32_t height,
    uint32_t layers,
    uint32_t mips,
    bool cube) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage        = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_SRC | CRGPU_IMAGE_USAGE_TRANSFER_DST;
	desc.type         = CRGPU_IMAGE_TYPE_2D;
	desc.format       = format;
	desc.width        = width;
	desc.height       = height;
	desc.depth        = 1;
	desc.array_layers = layers;
	desc.mip_levels   = mips;
	desc.cube_capable = cube;
	desc.debug_name   = "crgpu_objects_test block";
	return desc;
}

// [desc] given to crgpu_image_create(), and where [heap] is given to
// crgpu_heap_get_image_placement_requirements() and
// crgpu_image_create_placed(): each returns [expected], and a refusal hands
// nothing out.
static void expect_image_result(
    crgpu_device device,
    crgpu_heap heap,
    const crgpu_image_desc *desc,
    CR_RESULT expected,
    const char *what) {
	crgpu_image image         = NULL;
	const CR_RESULT committed = crgpu_image_create(device, desc, &image);
	if (committed != expected)
		fprintf(stderr, "crgpu_objects_test: %s: crgpu_image_create returned %s, not %s\n", what, cr_result_str(committed), cr_result_str(expected));
	CHECK(committed == expected);
	CHECK((committed == CR_SUCCESS) == (image != NULL));
	crgpu_image_destroy(image);
	if (!heap)
		return;
	// The requirements are asked of the graphics API with no size check
	// (Metal ends the process for an image past its limits): not asked for
	// one the creates refuse as too large.
	if (expected != CR_RESULT_GPU_IMAGE_TOO_LARGE) {
		crgpu_placement_requirements needs;
		memset(&needs, 0, sizeof(needs));
		needs.base.type       = CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS;
		const CR_RESULT asked = crgpu_heap_get_image_placement_requirements(heap, desc, &needs);
		if (asked != expected)
			fprintf(
			    stderr, "crgpu_objects_test: %s: crgpu_heap_get_image_placement_requirements returned %s, not %s\n", what, cr_result_str(asked),
			    cr_result_str(expected));
		CHECK(asked == expected);
	}
	image                  = NULL;
	const CR_RESULT placed = crgpu_image_create_placed(heap, 0, desc, &image);
	if (placed != expected)
		fprintf(stderr, "crgpu_objects_test: %s: crgpu_image_create_placed returned %s, not %s\n", what, cr_result_str(placed), cr_result_str(expected));
	CHECK(placed == expected);
	CHECK((placed == CR_SUCCESS) == (image != NULL));
	crgpu_image_destroy(image);
}

// On a device made without either block-format bit: a BC and an ASTC image
// refused with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, every adapter (the bits
// are asked for, not given), before the usage is read.
static void test_block_images_without_bits(crgpu_device device) {
	CHECK((crgpu_device_get_features(device) & (CRGPU_FEATURE_TEXTURE_COMPRESSION_BC | CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR)) == 0);
	crgpu_heap heap       = make_heap(device, CRGPU_HEAP_RESOURCE_CLASS_IMAGES, "crgpu_objects_test block images");
	crgpu_image_desc desc = block_image_desc(CRGPU_FORMAT_BC7_UNORM, 16, 16, 1, 1, false);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, "BC7 without the BC bit");
	desc = block_image_desc(CRGPU_FORMAT_BC1_TYPELESS, 16, 16, 1, 1, false);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, "BC1 TYPELESS without the BC bit");
	desc = block_image_desc(CRGPU_FORMAT_ASTC_4X4_UNORM, 16, 16, 1, 1, false);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, "ASTC 4x4 without the ASTC bit");
	desc = block_image_desc(CRGPU_FORMAT_ASTC_12X12_UNORM_SRGB, 12, 12, 1, 1, false);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, "ASTC 12x12 without the ASTC bit");
	// The feature before the usage, type and size.
	desc       = block_image_desc(CRGPU_FORMAT_BC7_UNORM, 6, 8, 1, 1, false);
	desc.usage = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT;
	desc.type  = CRGPU_IMAGE_TYPE_3D;
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, "BC7 attachment without the BC bit");
	crgpu_heap_destroy(heap);
}

// On a device made with [bit]: what a block-format image of [format] may
// be, each refusal in the header's order, before the size limits.
static void test_block_image_rules(
    crgpu_device device,
    const CRGPU_ADAPTER_PROPERTIES *limits,
    CRGPU_FORMAT format,
    CRGPU_FORMAT misfit_format,
    uint32_t misfit_w,
    uint32_t misfit_h,
    const char *name) {
	char what[128];
	crgpu_heap heap = make_heap(device, CRGPU_HEAP_RESOURCE_CLASS_IMAGES, "crgpu_objects_test block rules");
	uint32_t bw = 0, bh = 0, bytes = 0;
	CHECK(crgpu_format_get_texel_block(format, &bw, &bh, &bytes) == CR_SUCCESS);

	crgpu_image_desc desc = block_image_desc(format, bw * 2, bh * 2, 1, 2, false);
	snprintf(what, sizeof(what), "%s, sampled and copied", name);
	expect_image_result(device, heap, &desc, CR_SUCCESS, what);

	const CRGPU_IMAGE_USAGE refused[3] = {CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, CRGPU_IMAGE_USAGE_STORAGE};
	for (uint32_t i = 0; i < 3; ++i) {
		desc       = block_image_desc(format, bw * 2, bh * 2, 1, 1, false);
		desc.usage = CRGPU_IMAGE_USAGE_SAMPLED | refused[i];
		snprintf(what, sizeof(what), "%s with usage %u", name, (unsigned)refused[i]);
		expect_image_result(device, heap, &desc, CR_RESULT_GPU_INVALID_IMAGE_USAGE, what);
	}
	// The usage before the type.
	desc       = block_image_desc(format, bw * 2, bh * 2, 1, 1, false);
	desc.usage = CRGPU_IMAGE_USAGE_STORAGE;
	desc.type  = CRGPU_IMAGE_TYPE_3D;
	snprintf(what, sizeof(what), "%s, 3D storage", name);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_INVALID_IMAGE_USAGE, what);

	desc      = block_image_desc(format, bw * 4, 1, 1, 1, false);
	desc.type = CRGPU_IMAGE_TYPE_1D;
	snprintf(what, sizeof(what), "%s, 1D", name);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_INVALID_IMAGE_TYPE, what);
	desc       = block_image_desc(format, bw * 2, bh * 2, 1, 1, false);
	desc.type  = CRGPU_IMAGE_TYPE_3D;
	desc.depth = 4;
	snprintf(what, sizeof(what), "%s, 3D", name);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_INVALID_IMAGE_TYPE, what);

	// Level 0 whole blocks (Q5): the draft's 6 x 8 BC7 and 4 x 4 ASTC 5x5.
	desc = block_image_desc(misfit_format, misfit_w, misfit_h, 1, 1, false);
	snprintf(what, sizeof(what), "%s, %u x %u", name, misfit_w, misfit_h);
	expect_image_result(device, heap, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, what);
	// Whole blocks before the size limits: a width past the limit and not
	// whole blocks is the second, one past it and whole the first.
	desc = block_image_desc(format, limits->max_image_size_2d + 1, bh, 1, 1, false);
	snprintf(what, sizeof(what), "%s, one texel past the 2D limit", name);
	expect_image_result(device, heap, &desc, CR_RESULT_DESC_INVALID_PARAMETERS, what);
	desc = block_image_desc(format, (limits->max_image_size_2d / bw + 1) * bw, bh, 1, 1, false);
	snprintf(what, sizeof(what), "%s, a block past the 2D limit", name);
	expect_image_result(device, heap, &desc, CR_RESULT_GPU_IMAGE_TOO_LARGE, what);

	// An array and a cube, square in whole blocks.
	const uint32_t side = bw * bh * 2;
	desc                = block_image_desc(format, side, side, 6, 3, true);
	snprintf(what, sizeof(what), "%s cube", name);
	expect_image_result(device, heap, &desc, CR_SUCCESS, what);
	desc = block_image_desc(format, bw * 3, bh * 5, 3, 1, false);
	snprintf(what, sizeof(what), "%s array", name);
	expect_image_result(device, heap, &desc, CR_SUCCESS, what);
	crgpu_heap_destroy(heap);
}

// A block format as a pipeline's colour or depth attachment or a vertex
// attribute: refused with CR_RESULT_GPU_INVALID_FORMAT on every backend,
// before any backend translates it.
static void test_block_format_pipelines(crgpu_device device) {
	crgpu_shader_module vert = make_module(device, &crgpu_test_objects_draw_vert, "block pipeline vertex");
	crgpu_shader_module frag = make_module(device, &crgpu_test_objects_draw_frag, "block pipeline fragment");
	if (vert && frag) {
		crgpu_graphics_pipeline_desc pd;
		memset(&pd, 0, sizeof(pd));
		pd.base.type                     = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
		pd.vertex_module                 = vert;
		pd.fragment_module               = frag;
		pd.color_attachment_count        = 1;
		pd.color_attachment_formats[0]   = CRGPU_FORMAT_BC7_UNORM;
		crgpu_graphics_pipeline pipeline = NULL;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_INVALID_FORMAT);
		pd.color_attachment_formats[0] = CRGPU_FORMAT_ASTC_4X4_UNORM;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_INVALID_FORMAT);
		// The second attachment too.
		pd.color_attachment_count      = 2;
		pd.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
		pd.color_attachment_formats[1] = CRGPU_FORMAT_BC1_UNORM;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_INVALID_FORMAT);
		pd.color_attachment_count = 1;
		pd.depth_format           = CRGPU_FORMAT_BC4_UNORM;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_INVALID_FORMAT);
		pd.depth_format                  = CRGPU_FORMAT_UNKNOWN;
		pd.vertex_attributes[0].format   = CRGPU_FORMAT_R32G32_FLOAT;
		pd.vertex_attributes[1].location = 1;
		pd.vertex_attributes[1].format   = CRGPU_FORMAT_BC1_UNORM;
		pd.vertex_attribute_count        = 2;
		pd.vertex_bindings[0].stride     = 16;
		pd.vertex_binding_count          = 1;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_INVALID_FORMAT);
		pd.vertex_attributes[1].format = CRGPU_FORMAT_ASTC_6X6_UNORM_SRGB;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_INVALID_FORMAT);
		// Beside the colour attachment checks: too many attachments is still
		// the first.
		pd.color_attachment_count = CRGPU_MAX_COLOR_ATTACHMENTS + 1;
		CHECK(crgpu_graphics_pipeline_create(device, &pd, &pipeline) == CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS);
		CHECK(pipeline == NULL);
	}
	crgpu_shader_module_destroy(frag);
	crgpu_shader_module_destroy(vert);
}

typedef struct block_run {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	// What the round trips did, for the summary.
	uint32_t images;
	uint32_t copies;
	uint64_t blocks_compared;
} block_run;

static void block_begin(block_run *r) {
	CHECK(crgpu_command_allocator_reset(r->allocator) == CR_SUCCESS);
	crgpu_command_list_begin(r->cmd);
}

static void block_submit(block_run *r) {
	crgpu_command_list_end(r->cmd);
	CHECK(crgpu_command_queue_submit_lists(r->queue, &r->cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(r->queue);
}

static uint64_t block_align(
    uint64_t value,
    uint64_t alignment) {
	return (value + alignment - 1) / alignment * alignment;
}

// Byte [k] of the block at row [by], column [bx] of [level] and [layer] of
// an image of [format]: a function of all five, so a block moved anywhere
// else, or a row laid out at the wrong pitch, reads back wrong.
static uint8_t block_byte(
    CRGPU_FORMAT format,
    uint32_t level,
    uint32_t layer,
    uint32_t by,
    uint32_t bx,
    uint32_t k) {
	uint32_t h = (uint32_t)format * 2654435761u;
	h ^= (level + 1) * 0x9E3779B9u;
	h = (h << 7) | (h >> 25);
	h ^= (layer + 1) * 0x85EBCA6Bu;
	h = (h << 11) | (h >> 21);
	h ^= (by + 1) * 0xC2B2AE35u;
	h ^= (bx + 1) * 0x27D4EB2Fu;
	h ^= (k + 1) * 0x165667B1u;
	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	return (uint8_t)h;
}

// One copy between a buffer and an image, as planned: what it is, and what
// it puts where in the buffer (in blocks), so the bytes can be written
// before an upload and compared after a read.
typedef struct block_copy_plan {
	bool upload;
	crgpu_image_buffer_copy_desc copy;
	uint32_t block_x, block_y;
	uint32_t blocks_wide, blocks_high;
	uint64_t row_pitch, layer_step;
} block_copy_plan;

#define BLOCK_MAX_PLANS 512

typedef struct block_image_case {
	CRGPU_FORMAT format;
	uint32_t bw, bh, bytes;
	uint32_t width, height, layers, mips;
	uint64_t offset_alignment, row_pitch_alignment;
	block_copy_plan plans[BLOCK_MAX_PLANS];
	uint32_t plan_count;
	uint64_t upload_size, readback_size;
} block_image_case;

static uint32_t block_level_size(
    uint32_t size,
    uint32_t level) {
	const uint32_t s = size >> level;
	return s ? s : 1;
}

// Plans the copies of one region of [level], in blocks from (bx, by), bxn
// wide and byn high, of [layer_count] layers from [first_layer]: rows
// [row_pitch] apart and layers [image_rows] rows of blocks apart in the
// buffer. All the layers in one copy where the layer step is a multiple of
// the offset alignment, a copy a layer where it isn't; each copy at the
// next offset the alignment allows.
static void plan_region(
    block_image_case *c,
    bool upload,
    uint32_t level,
    uint32_t first_layer,
    uint32_t layer_count,
    uint32_t bx,
    uint32_t by,
    uint32_t bxn,
    uint32_t byn,
    uint64_t row_pitch,
    uint32_t image_rows) {
	const uint32_t lw         = block_level_size(c->width, level);
	const uint32_t lh         = block_level_size(c->height, level);
	const uint64_t layer_step = row_pitch * image_rows;
	const bool one_copy       = layer_count == 1 || layer_step % c->offset_alignment == 0;
	uint64_t *cursor          = upload ? &c->upload_size : &c->readback_size;
	for (uint32_t i = 0; i < (one_copy ? 1u : layer_count); ++i) {
		CHECK(c->plan_count < BLOCK_MAX_PLANS);
		if (c->plan_count >= BLOCK_MAX_PLANS)
			return;
		block_copy_plan *p = &c->plans[c->plan_count++];
		memset(p, 0, sizeof(*p));
		p->upload                   = upload;
		p->block_x                  = bx;
		p->block_y                  = by;
		p->blocks_wide              = bxn;
		p->blocks_high              = byn;
		p->row_pitch                = row_pitch;
		p->layer_step               = layer_step;
		p->copy.buffer_offset       = block_align(*cursor, c->offset_alignment);
		p->copy.buffer_row_length   = row_pitch == (uint64_t)bxn * c->bytes ? 0 : (uint32_t)(row_pitch / c->bytes * c->bw);
		p->copy.buffer_image_height = image_rows == byn ? 0 : image_rows * c->bh;
		p->copy.mip_level           = level;
		p->copy.base_array_layer    = first_layer + (one_copy ? 0 : i);
		p->copy.array_layer_count   = one_copy ? layer_count : 1;
		p->copy.image_x             = bx * c->bw;
		p->copy.image_y             = by * c->bh;
		p->copy.width               = bxn * c->bw < lw - p->copy.image_x ? bxn * c->bw : lw - p->copy.image_x;
		p->copy.height              = byn * c->bh < lh - p->copy.image_y ? byn * c->bh : lh - p->copy.image_y;
		p->copy.depth               = 1;
		*cursor                     = p->copy.buffer_offset + layer_step * p->copy.array_layer_count;
	}
}

// Every level of every layer copied in whole with padded rows and layers,
// then read back a row of blocks at a time (tight, or at the row pitch
// alignment) and as the sub-region from its second block on each axis.
static void plan_block_image(block_image_case *c) {
	c->plan_count    = 0;
	c->upload_size   = 0;
	c->readback_size = 0;
	for (uint32_t level = 0; level < c->mips; ++level) {
		const uint32_t bxn = (block_level_size(c->width, level) + c->bw - 1) / c->bw;
		const uint32_t byn = (block_level_size(c->height, level) + c->bh - 1) / c->bh;
		plan_region(c, true, level, 0, c->layers, 0, 0, bxn, byn, block_align((uint64_t)(bxn + 2) * c->bytes, c->row_pitch_alignment), byn + 1);
	}
	for (uint32_t level = 0; level < c->mips; ++level) {
		const uint32_t bxn = (block_level_size(c->width, level) + c->bw - 1) / c->bw;
		const uint32_t byn = (block_level_size(c->height, level) + c->bh - 1) / c->bh;
		const uint64_t row = block_align((uint64_t)bxn * c->bytes, c->row_pitch_alignment);
		for (uint32_t layer = 0; layer < c->layers; ++layer)
			for (uint32_t by = 0; by < byn; ++by)
				plan_region(c, false, level, layer, 1, 0, by, bxn, 1, row, 1);
		if (bxn >= 2 && byn >= 2)
			plan_region(c, false, level, 0, c->layers, 1, 1, bxn - 1, byn - 1, block_align((uint64_t)(bxn - 1) * c->bytes, c->row_pitch_alignment), byn - 1);
	}
}

// Writes an upload's blocks into [mapped], or compares a read's; returns
// how many blocks differ.
static uint32_t block_plan_bytes(
    const block_image_case *c,
    const block_copy_plan *p,
    uint8_t *mapped) {
	uint32_t wrong = 0;
	for (uint32_t i = 0; i < p->copy.array_layer_count; ++i)
		for (uint32_t r = 0; r < p->blocks_high; ++r)
			for (uint32_t col = 0; col < p->blocks_wide; ++col) {
				uint8_t *block = mapped + p->copy.buffer_offset + i * p->layer_step + r * p->row_pitch + (uint64_t)col * c->bytes;
				bool same      = true;
				for (uint32_t k = 0; k < c->bytes; ++k) {
					const uint8_t want = block_byte(c->format, p->copy.mip_level, p->copy.base_array_layer + i, p->block_y + r, p->block_x + col, k);
					if (p->upload)
						block[k] = want;
					else if (block[k] != want)
						same = false;
				}
				if (!same)
					++wrong;
			}
	return wrong;
}

// One image of [format] made with the full chain, every level of every layer
// written and read back in another shape (block_image_case), compared byte
// for byte. False when the image couldn't be made, for the caller to count.
static bool block_round_trip(
    block_run *r,
    block_image_case *c,
    CRGPU_FORMAT format,
    uint32_t width,
    uint32_t height,
    uint32_t layers,
    bool cube,
    const char *kind) {
	memset(c, 0, sizeof(*c));
	c->format = format;
	CHECK(crgpu_format_get_texel_block(format, &c->bw, &c->bh, &c->bytes) == CR_SUCCESS);
	c->width  = width;
	c->height = height;
	c->layers = layers;
	for (uint32_t s = width > height ? width : height; s; s >>= 1)
		++c->mips;
	crgpu_image_desc desc = block_image_desc(format, width, height, layers, c->mips, cube);
	crgpu_image image     = NULL;
	const CR_RESULT made  = crgpu_image_create(r->device, &desc, &image);
	if (made != CR_SUCCESS) {
		fprintf(stderr, "crgpu_objects_test: block format %u, %s: crgpu_image_create returned %s\n", (unsigned)format, kind, cr_result_str(made));
		CHECK(made == CR_SUCCESS);
		return false;
	}
	CHECK(crgpu_image_get_buffer_copy_offset_alignment(image, &c->offset_alignment) == CR_SUCCESS);
	CHECK(crgpu_image_get_buffer_copy_row_pitch_alignment(image, &c->row_pitch_alignment) == CR_SUCCESS);
#if CRGPU_COMPILE_D3D12_API
	CHECK(c->offset_alignment == 512);
	CHECK(c->row_pitch_alignment == 256);
#else
	CHECK(c->offset_alignment == c->bytes);
	CHECK(c->row_pitch_alignment == c->bytes);
#endif
	// The copy size: a row of blocks, tight on Vulkan and Metal, 256-byte
	// aligned on D3D12.
	for (uint32_t level = 0; level < c->mips; ++level) {
		const uint64_t bxn = (block_level_size(width, level) + c->bw - 1) / c->bw;
		const uint64_t byn = (block_level_size(height, level) + c->bh - 1) / c->bh;
		uint64_t pitch = 0, total = 0;
		crgpu_image_get_buffer_copy_size(image, level, &pitch, &total);
		CHECK(pitch % c->row_pitch_alignment == 0);
#if CRGPU_COMPILE_D3D12_API
		CHECK(pitch >= bxn * c->bytes);
		CHECK(total >= pitch * (byn - 1) + bxn * c->bytes);
#else
		CHECK(pitch == bxn * c->bytes);
		CHECK(total == pitch * byn);
#endif
	}

	plan_block_image(c);
	crgpu_buffer upload   = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, c->upload_size, NULL);
	crgpu_buffer readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, c->readback_size, NULL);
	bool ok               = upload && readback;
	if (ok) {
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(upload, 0, c->upload_size, &mapped) == CR_SUCCESS);
		if (mapped) {
			memset(mapped, 0xEE, (size_t)c->upload_size);
			for (uint32_t i = 0; i < c->plan_count; ++i)
				if (c->plans[i].upload)
					block_plan_bytes(c, &c->plans[i], (uint8_t *)mapped);
			CHECK(crgpu_buffer_flush(upload, 0, c->upload_size) == CR_SUCCESS);
			crgpu_buffer_unmap(upload);
		}
		block_begin(r);
		crgpu_command_list_image_barrier(r->cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		for (uint32_t i = 0; i < c->plan_count; ++i)
			if (c->plans[i].upload)
				CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, upload, image, &c->plans[i].copy) == CR_SUCCESS);
		crgpu_command_list_image_barrier(r->cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		for (uint32_t i = 0; i < c->plan_count; ++i)
			if (!c->plans[i].upload)
				CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, &c->plans[i].copy) == CR_SUCCESS);
		block_submit(r);

		mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, c->readback_size, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, c->readback_size) == CR_SUCCESS);
			uint32_t wrong = 0;
			for (uint32_t i = 0; i < c->plan_count; ++i) {
				if (c->plans[i].upload)
					continue;
				const uint32_t w = block_plan_bytes(c, &c->plans[i], (uint8_t *)mapped);
				r->blocks_compared += (uint64_t)c->plans[i].copy.array_layer_count * c->plans[i].blocks_wide * c->plans[i].blocks_high;
				if (w && !wrong)
					fprintf(
					    stderr, "crgpu_objects_test: block format %u, %s: level %u layer %u, blocks (%u, %u) on: %u wrong\n", (unsigned)format, kind,
					    c->plans[i].copy.mip_level, c->plans[i].copy.base_array_layer, c->plans[i].block_x, c->plans[i].block_y, w);
				wrong += w;
			}
			CHECK(wrong == 0);
			crgpu_buffer_unmap(readback);
		}
		++r->images;
		r->copies += c->plan_count;
	}
	crgpu_buffer_destroy(readback);
	crgpu_buffer_destroy(upload);
	crgpu_image_destroy(image);
	return ok;
}

// Each kind of image of [format]: a 2D image of 3 x 2 blocks, a 2D array of
// three such layers, and a cube square in whole blocks, each with its full
// chain, so its smallest levels (2 x 2 and 1 x 1 texels) are one block.
static void test_block_format_round_trips(
    block_run *r,
    CRGPU_FORMAT format) {
	block_image_case *c = (block_image_case *)malloc(sizeof(block_image_case));
	if (!c)
		return;
	uint32_t bw = 0, bh = 0, bytes = 0;
	CHECK(crgpu_format_get_texel_block(format, &bw, &bh, &bytes) == CR_SUCCESS);
	if (bw && bh) {
		uint32_t a = bw, b = bh;
		while (b) {
			const uint32_t t = a % b;
			a                = b;
			b                = t;
		}
		const uint32_t side = bw / a * bh * 2;
		block_round_trip(r, c, format, bw * 3, bh * 2, 1, false, "2D");
		block_round_trip(r, c, format, bw * 3, bh * 2, 3, false, "2D array");
		block_round_trip(r, c, format, side, side, 6, true, "cube");
	}
	free(c);
}

// The copies' argument checks on an image of [format]: each refusal in the
// header's order with nothing recorded (an image written beforehand reads
// back unchanged, and a buffer the refused reads would have written keeps
// its bytes), and the copies D3D12 alone refuses taken elsewhere.
static void test_block_copy_rules(
    block_run *r,
    CRGPU_FORMAT format) {
	uint32_t bw = 0, bh = 0, bytes = 0;
	CHECK(crgpu_format_get_texel_block(format, &bw, &bh, &bytes) == CR_SUCCESS);
	const uint32_t W = bw * 4, H = bh * 4;
	crgpu_image_desc desc = block_image_desc(format, W, H, 3, 3, false);
	crgpu_image image = NULL, no_dst = NULL, no_src = NULL;
	CHECK(crgpu_image_create(r->device, &desc, &image) == CR_SUCCESS);
	desc.usage = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	CHECK(crgpu_image_create(r->device, &desc, &no_dst) == CR_SUCCESS);
	desc.usage = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST;
	CHECK(crgpu_image_create(r->device, &desc, &no_src) == CR_SUCCESS);
	if (!image || !no_dst || !no_src) {
		crgpu_image_destroy(no_src);
		crgpu_image_destroy(no_dst);
		crgpu_image_destroy(image);
		return;
	}

	uint64_t oa = 0, ra = 0;
	CHECK(crgpu_image_get_buffer_copy_row_pitch_alignment(NULL, &ra) == CR_RESULT_GPU_INVALID_IMAGE);
	CHECK(crgpu_image_get_buffer_copy_row_pitch_alignment(image, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_image_get_buffer_copy_row_pitch_alignment(image, &ra) == CR_SUCCESS);
	CHECK(crgpu_image_get_buffer_copy_offset_alignment(image, &oa) == CR_SUCCESS);
#if CRGPU_COMPILE_D3D12_API
	CHECK(ra == 256);
	CHECK(oa == 512);
#elif CRGPU_COMPILE_VULKAN_API
	// The least common multiple of the block's bytes and 4.
	CHECK(ra == bytes);
	CHECK(oa == (bytes % 4 == 0 ? bytes : bytes % 2 == 0 ? bytes * 2 : bytes * 4));
#else
	CHECK(ra == bytes);
	CHECK(oa == bytes);
#endif

	// Level 0, every layer, whole: rows at the alignment's pitch.
	const uint64_t tight0 = (uint64_t)4 * bytes;
	const uint64_t pitch0 = block_align(tight0, ra);
	crgpu_image_buffer_copy_desc whole;
	memset(&whole, 0, sizeof(whole));
	whole.buffer_row_length = pitch0 == tight0 ? 0 : (uint32_t)(pitch0 / bytes * bw);
	whole.array_layer_count = 1;
	whole.width             = W;
	whole.height            = H;
	whole.depth             = 1;
	const uint64_t layer0   = pitch0 * 4;
	const uint64_t step0    = block_align(layer0, oa);
	const uint64_t size     = step0 * 3;

	// The image's data, and a poison that a refused upload would write.
	uint8_t *data       = (uint8_t *)malloc((size_t)size);
	crgpu_buffer upload = NULL, poison = NULL, sentinel = NULL, readback = NULL, check = NULL, taken = NULL;
	crgpu_buffer short_upload = NULL, short_readback = NULL, uniform = NULL;
	if (data) {
		memset(data, 0, (size_t)size);
		for (uint32_t layer = 0; layer < 3; ++layer)
			for (uint32_t by = 0; by < 4; ++by)
				for (uint32_t bx = 0; bx < 4; ++bx)
					for (uint32_t k = 0; k < bytes; ++k)
						data[layer * step0 + by * pitch0 + bx * bytes + k] = block_byte(format, 0, layer, by, bx, k);
		upload = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, size, data);
		memset(data, 0x5A, (size_t)size);
		poison = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, size, data);
		memset(data, 0xC3, (size_t)size);
		sentinel = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, size, data);
	}
	readback       = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, size, NULL);
	check          = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, size, NULL);
	taken          = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, size, NULL);
	short_upload   = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, pitch0 * 3, NULL);
	short_readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, pitch0 * 3, NULL);
	uniform        = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_UNIFORM, size, NULL);
	if (!upload || !poison || !sentinel || !readback || !check || !taken || !short_upload || !short_readback || !uniform)
		goto done;

	{
		crgpu_image_buffer_copy_desc all = whole;
		all.array_layer_count            = 3;
		const bool layers_in_one         = layer0 % oa == 0;

		// The image written: in one copy where the layers' step allows it.
		block_begin(r);
		crgpu_command_list_image_barrier(r->cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		for (uint32_t layer = 0; layer < (layers_in_one ? 1u : 3u); ++layer) {
			crgpu_image_buffer_copy_desc one = layers_in_one ? all : whole;
			one.buffer_offset                = layer * step0;
			one.base_array_layer             = layer;
			CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, upload, image, &one) == CR_SUCCESS);
		}

		// The handles and desc, each in parameter order.
		crgpu_image_buffer_copy_desc c = whole;
		CHECK(crgpu_command_list_copy_buffer_to_image(NULL, NULL, NULL, NULL) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, NULL, NULL, NULL) == CR_RESULT_GPU_INVALID_BUFFER);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, poison, NULL, NULL) == CR_RESULT_GPU_INVALID_IMAGE);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, poison, image, NULL) == CR_RESULT_NULL_DESC);
		// The usages: the buffer's, then the image's.
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, readback, no_dst, &c) == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, uniform, image, &c) == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, poison, no_dst, &c) == CR_RESULT_GPU_INVALID_IMAGE_USAGE);

		// The region, each rule once.
		const struct {
			const char *what;
			int field;
			uint64_t value;
			bool needs_block;
		} region[] = {
		    {"mip_level past the levels", 0, 3, false},
		    {"base_array_layer past the layers", 1, 3, false},
		    {"layers past the layers", 2, 0, false},
		    {"array_layer_count 0", 3, 0, false},
		    {"width 0", 4, 0, false},
		    {"height 0", 5, 0, false},
		    {"depth 0", 6, 0, false},
		    {"past the level's right edge", 7, 0, false},
		    {"image_z past the depth", 8, 0, false},
		    {"depth 2", 9, 0, false},
		    {"image_x not whole blocks", 10, 0, true},
		    {"image_y not whole blocks", 11, 0, true},
		    {"width neither whole blocks nor to the edge", 12, 0, true},
		    {"height neither whole blocks nor to the edge", 13, 0, true},
		    {"buffer_row_length not whole blocks", 14, 0, true},
		    {"buffer_image_height not whole blocks", 15, 0, true},
		    {"buffer_offset misaligned", 16, 0, false},
		    {"a pitch past 64 bits", 17, 0, false},
		    {"a region past the buffer", 18, 0, false},
		};
		for (uint32_t i = 0; i < sizeof(region) / sizeof(region[0]); ++i) {
			if (region[i].needs_block && (bw == 1 || bh == 1))
				continue;
			if (region[i].field == 16 && oa == 1)
				continue;
			c                   = whole;
			crgpu_buffer source = poison;
			switch (region[i].field) {
			case 0:
				c.mip_level = 3;
				break;
			case 1:
				c.base_array_layer = 3;
				break;
			case 2:
				c.base_array_layer  = 2;
				c.array_layer_count = 2;
				break;
			case 3:
				c.array_layer_count = 0;
				break;
			case 4:
				c.width = 0;
				break;
			case 5:
				c.height = 0;
				break;
			case 6:
				c.depth = 0;
				break;
			case 7:
				c.image_x = bw;
				break;
			case 8:
				c.image_z = 1;
				break;
			case 9:
				c.depth = 2;
				break;
			case 10:
				c.image_x = bw / 2;
				c.width   = bw;
				break;
			case 11:
				c.image_y = bh / 2;
				c.height  = bh;
				break;
			case 12:
				c.width = bw + 1;
				break;
			case 13:
				c.height = bh + 1;
				break;
			case 14:
				c.buffer_row_length = W + 1;
				break;
			case 15:
				c.buffer_image_height = H + 1;
				break;
			case 16:
				c.buffer_offset = oa / 2;
				break;
			case 17:
				c.buffer_row_length   = UINT32_MAX / bw * bw;
				c.buffer_image_height = UINT32_MAX / bh * bh;
				c.array_layer_count   = 3;
				break;
			case 18:
				source = short_upload;
				break;
			}
			const CR_RESULT got = crgpu_command_list_copy_buffer_to_image(r->cmd, source, image, &c);
			if (got != CR_RESULT_DESC_INVALID_PARAMETERS)
				fprintf(stderr, "crgpu_objects_test: block copy, %s: %s\n", region[i].what, cr_result_str(got));
			CHECK(got == CR_RESULT_DESC_INVALID_PARAMETERS);
		}

		crgpu_command_list_image_barrier(r->cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		// The sentinel into the buffer refused reads would write.
		crgpu_command_list_copy_buffer(r->cmd, sentinel, readback, 0, 0, size);

		// The reads: handles, the usages (the image's, then the buffer's),
		// and a few regions.
		c = whole;
		CHECK(crgpu_command_list_copy_image_to_buffer(NULL, NULL, NULL, NULL) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, NULL, NULL, NULL) == CR_RESULT_GPU_INVALID_IMAGE);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, NULL, NULL) == CR_RESULT_GPU_INVALID_BUFFER);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, NULL) == CR_RESULT_NULL_DESC);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, no_src, poison, &c) == CR_RESULT_GPU_INVALID_IMAGE_USAGE);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, poison, &c) == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
		c.mip_level = 3;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, &c) == CR_RESULT_DESC_INVALID_PARAMETERS);
		c                   = whole;
		c.array_layer_count = 0;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, &c) == CR_RESULT_DESC_INVALID_PARAMETERS);
		c       = whole;
		c.depth = 0;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, &c) == CR_RESULT_DESC_INVALID_PARAMETERS);
		if (bw > 1) {
			c         = whole;
			c.image_x = bw / 2;
			c.width   = bw;
			CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, &c) == CR_RESULT_DESC_INVALID_PARAMETERS);
		}
		if (oa > 1) {
			c               = whole;
			c.buffer_offset = oa / 2;
			CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, &c) == CR_RESULT_DESC_INVALID_PARAMETERS);
		}
		c = whole;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, short_readback, &c) == CR_RESULT_DESC_INVALID_PARAMETERS);

		// What D3D12 alone refuses (its 256-byte row pitch and 512-byte
		// layer placement), taken on Vulkan and Metal: a tight row of 4
		// blocks (64 bytes for BC7), and three layers of a 1-block level a
		// row's pitch apart.
		c                     = whole;
		c.buffer_row_length   = 0;
		const CR_RESULT tight = crgpu_command_list_copy_image_to_buffer(r->cmd, image, taken, &c);
		CHECK(tight == (tight0 % ra == 0 ? CR_SUCCESS : CR_RESULT_DESC_INVALID_PARAMETERS));
#if CRGPU_COMPILE_D3D12_API
		CHECK(tight == CR_RESULT_DESC_INVALID_PARAMETERS);
#else
		CHECK(tight == CR_SUCCESS);
#endif
		const uint64_t pitch2 = block_align(bytes, ra);
		memset(&c, 0, sizeof(c));
		c.buffer_row_length   = pitch2 == bytes ? 0 : (uint32_t)(pitch2 / bytes * bw);
		c.mip_level           = 2;
		c.array_layer_count   = 3;
		c.width               = bw;
		c.height              = bh;
		c.depth               = 1;
		// Over the tight copy's bytes, at offset 0, the COPY_DEST to
		// COPY_DEST entry between (card S109, T1; it was moved a layer's
		// step past them before S109, when no barrier ordered two copies
		// into one buffer).
		c.buffer_offset       = 0;
		if (!transfer_unordered)
			caps_buffer_barrier(r->cmd, taken, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_DEST);
		const CR_RESULT three = crgpu_command_list_copy_image_to_buffer(r->cmd, image, taken, &c);
		CHECK(three == (pitch2 % oa == 0 ? CR_SUCCESS : CR_RESULT_DESC_INVALID_PARAMETERS));
#if CRGPU_COMPILE_D3D12_API
		CHECK(three == CR_RESULT_DESC_INVALID_PARAMETERS);
#else
		CHECK(three == CR_SUCCESS);
#endif
		// Three rows of blocks into a buffer of three rows: taken; the
		// fourth row is one row past it (refused above).
		c        = whole;
		c.height = bh * 3;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, short_readback, &c) == CR_SUCCESS);

		// The image as written, read back.
		for (uint32_t layer = 0; layer < (layers_in_one ? 1u : 3u); ++layer) {
			crgpu_image_buffer_copy_desc one = layers_in_one ? all : whole;
			one.buffer_offset                = layer * step0;
			one.base_array_layer             = layer;
			CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, check, &one) == CR_SUCCESS);
		}
		block_submit(r);

		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, size, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, size) == CR_SUCCESS);
			uint64_t changed = 0;
			for (uint64_t i = 0; i < size; ++i)
				changed += ((const uint8_t *)mapped)[i] != 0xC3;
			CHECK(changed == 0);
			crgpu_buffer_unmap(readback);
		}
		mapped = NULL;
		CHECK(crgpu_buffer_map(check, 0, size, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(check, 0, size) == CR_SUCCESS);
			uint32_t wrong = 0;
			for (uint32_t layer = 0; layer < 3; ++layer)
				for (uint32_t by = 0; by < 4; ++by)
					for (uint32_t bx = 0; bx < 4; ++bx)
						for (uint32_t k = 0; k < bytes; ++k)
							wrong += ((const uint8_t *)mapped)[layer * step0 + by * pitch0 + bx * bytes + k] != block_byte(format, 0, layer, by, bx, k);
			CHECK(wrong == 0);
			crgpu_buffer_unmap(check);
		}
	}

	// The copy size and both alignments of an image whose format has no
	// texel block, where the backend makes one (a planar format).
	{
		crgpu_image_desc planar = block_image_desc(CRGPU_FORMAT_NV12, 16, 16, 1, 1, false);
		planar.usage            = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_SRC | CRGPU_IMAGE_USAGE_TRANSFER_DST;
		crgpu_image nv12        = NULL;
		if (crgpu_image_create(r->device, &planar, &nv12) == CR_SUCCESS) {
			uint64_t pitch = 1, total = 1, alignment = 1;
			crgpu_image_get_buffer_copy_size(nv12, 0, &pitch, &total);
			CHECK(pitch == 0 && total == 0);
			CHECK(crgpu_image_get_buffer_copy_row_pitch_alignment(nv12, &alignment) == CR_RESULT_GPU_INVALID_FORMAT);
			CHECK(crgpu_image_get_buffer_copy_offset_alignment(nv12, &alignment) == CR_RESULT_GPU_INVALID_FORMAT);
			CHECK(alignment == 1);
			crgpu_image_buffer_copy_desc c = whole;
			c.width = c.height = 16;
			block_begin(r);
			CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, upload, nv12, &c) == CR_RESULT_GPU_INVALID_FORMAT);
			// The format before the usages.
			CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, readback, nv12, &c) == CR_RESULT_GPU_INVALID_FORMAT);
			CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, nv12, readback, &c) == CR_RESULT_GPU_INVALID_FORMAT);
			block_submit(r);
			crgpu_image_destroy(nv12);
		} else {
			printf("crgpu_objects_test: no NV12 image on this backend: the copies' format refusal not reached\n");
		}
	}

done:
	crgpu_buffer_destroy(uniform);
	crgpu_buffer_destroy(short_readback);
	crgpu_buffer_destroy(short_upload);
	crgpu_buffer_destroy(taken);
	crgpu_buffer_destroy(check);
	crgpu_buffer_destroy(readback);
	crgpu_buffer_destroy(sentinel);
	crgpu_buffer_destroy(poison);
	crgpu_buffer_destroy(upload);
	free(data);
	crgpu_image_destroy(no_src);
	crgpu_image_destroy(no_dst);
	crgpu_image_destroy(image);
}

// The block formats on a device made with every block-format bit the
// adapter has: each image kind of every format it samples written and read
// back, what a block image may be, and the copies' rules on one of them (or
// on an RGBA8 image, for the rules every format has, where it has neither).
static void test_block_formats(
    crgpu_adapter adapter,
    CRGPU_FEATURES supported,
    const CRGPU_ADAPTER_PROPERTIES *properties) {
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.required_features  = supported & (CRGPU_FEATURE_TEXTURE_COMPRESSION_BC | CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR);
	desc.direct_queue_count = 1;
	desc.max_descriptors    = 16;
	desc.max_samplers       = 4;
	desc.debug_name         = "crgpu_objects_test block formats";
	block_run r;
	memset(&r, 0, sizeof(r));
	CHECK(crgpu_device_create(adapter, &desc, &r.device) == CR_SUCCESS);
	if (!r.device)
		return;
	CHECK(crgpu_device_get_features(r.device) == desc.required_features);
	CHECK(crgpu_command_queue_get(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r.queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(r.device, &allocator_desc, &r.allocator) == CR_SUCCESS);
	if (r.allocator)
		CHECK(crgpu_command_list_create(r.allocator, &r.cmd) == CR_SUCCESS);
	if (r.queue && r.cmd) {
		const bool bc   = (desc.required_features & CRGPU_FEATURE_TEXTURE_COMPRESSION_BC) != 0;
		const bool astc = (desc.required_features & CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR) != 0;
		printf("crgpu_objects_test: block formats: BC %s, ASTC LDR %s\n", bc ? "yes" : "no", astc ? "yes" : "no");
		if (bc) {
			test_block_image_rules(r.device, properties, CRGPU_FORMAT_BC7_UNORM, CRGPU_FORMAT_BC7_UNORM, 6, 8, "BC7");
			for (uint32_t i = 0; i < sizeof(block_bc_formats) / sizeof(block_bc_formats[0]); ++i)
				test_block_format_round_trips(&r, block_bc_formats[i]);
#if CRGPU_COMPILE_METAL_API
			// Metal has no typeless texture: refused after the block checks.
			crgpu_image_desc typeless = block_image_desc(CRGPU_FORMAT_BC7_TYPELESS, 8, 8, 1, 1, false);
			expect_image_result(r.device, NULL, &typeless, CR_RESULT_GPU_INVALID_FORMAT, "BC7 TYPELESS on Metal");
#endif
		}
		if (astc) {
			test_block_image_rules(r.device, properties, CRGPU_FORMAT_ASTC_4X4_UNORM, CRGPU_FORMAT_ASTC_5X5_UNORM, 4, 4, "ASTC 4x4");
			test_block_image_rules(r.device, properties, CRGPU_FORMAT_ASTC_10X6_UNORM_SRGB, CRGPU_FORMAT_ASTC_10X6_UNORM_SRGB, 12, 6, "ASTC 10x6");
			for (uint32_t f = CRGPU_FORMAT_ASTC_4X4_UNORM; f <= CRGPU_FORMAT_ASTC_12X12_UNORM_SRGB; ++f)
				test_block_format_round_trips(&r, (CRGPU_FORMAT)f);
		}
		if (bc)
			test_block_copy_rules(&r, CRGPU_FORMAT_BC7_UNORM);
		if (astc)
			test_block_copy_rules(&r, CRGPU_FORMAT_ASTC_5X4_UNORM);
		// An uncompressed format's copies take the same rules, its block one
		// texel.
		test_block_copy_rules(&r, CRGPU_FORMAT_R8G8B8A8_UNORM);
		printf(
		    "crgpu_objects_test: block formats: %u images written and read back in %u copies, %llu blocks compared\n", r.images, r.copies,
		    (unsigned long long)r.blocks_compared);
		CHECK(r.images == (bc ? 3u * 14u : 0u) + (astc ? 3u * 28u : 0u));
	}
	crgpu_command_list_destroy(r.cmd);
	crgpu_command_allocator_destroy(r.allocator);
	crgpu_device_destroy(r.device);
}

// ---- A copy's buffer rows and images against its region (card S52) ----------

typedef struct rows_run {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	uint32_t cases, refused, round_trips;
} rows_run;

// One image under test, the layout it is in, and its format's block.
typedef struct rows_image {
	crgpu_image image;
	CRGPU_IMAGE_LAYOUT layout;
	uint32_t bw, bh, bytes;
	uint64_t row_alignment, offset_alignment;
} rows_image;

static bool rows_image_make(rows_run *r, rows_image *out, CRGPU_FORMAT format, CRGPU_IMAGE_TYPE type, uint32_t width, uint32_t height,
                            uint32_t depth, uint32_t layers, uint32_t levels, CRGPU_IMAGE_USAGE usage, CR_RESULT *out_result) {
	memset(out, 0, sizeof(*out));
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.usage              = usage;
	desc.type               = type;
	desc.format             = format;
	desc.clear_value.format = format;
	desc.width              = width;
	desc.height             = height;
	desc.depth              = depth;
	desc.array_layers       = layers;
	desc.mip_levels         = levels;
	desc.debug_name         = "copy rows";
	const CR_RESULT result  = crgpu_image_create(r->device, &desc, &out->image);
	if (out_result)
		*out_result = result;
	if (result != CR_SUCCESS)
		return false;
	out->layout = CRGPU_IMAGE_LAYOUT_UNDEFINED;
	CHECK(crgpu_format_get_texel_block(format, &out->bw, &out->bh, &out->bytes) == CR_SUCCESS);
	CHECK(crgpu_image_get_buffer_copy_row_pitch_alignment(out->image, &out->row_alignment) == CR_SUCCESS);
	CHECK(crgpu_image_get_buffer_copy_offset_alignment(out->image, &out->offset_alignment) == CR_SUCCESS);
	return true;
}

static void rows_to(rows_run *r, rows_image *image, CRGPU_IMAGE_LAYOUT layout) {
	crgpu_command_list_image_barrier(r->cmd, image->image, image->layout, layout);
	image->layout = layout;
}

// Where a copy of [c] puts its bytes in the buffer, as the checks lay it
// out: the row pitch, the bytes a slice and a layer take, and the region in
// blocks.
typedef struct rows_layout {
	uint64_t pitch, slice, layer, end;
	uint32_t blocks_wide, blocks_high;
} rows_layout;

static rows_layout rows_layout_of(const rows_image *image, const crgpu_image_buffer_copy_desc *c) {
	rows_layout l;
	const uint32_t row_length   = c->buffer_row_length ? c->buffer_row_length : c->width;
	const uint32_t image_height = c->buffer_image_height ? c->buffer_image_height : c->height;
	l.pitch       = ((uint64_t)row_length + image->bw - 1) / image->bw * image->bytes;
	l.slice       = l.pitch * (((uint64_t)image_height + image->bh - 1) / image->bh);
	l.layer       = l.slice * c->depth;
	l.blocks_wide = (c->width + image->bw - 1) / image->bw;
	l.blocks_high = (c->height + image->bh - 1) / image->bh;
	l.end = c->buffer_offset + (uint64_t)(c->array_layer_count - 1) * l.layer + (uint64_t)(c->depth - 1) * l.slice +
	        (uint64_t)(l.blocks_high - 1) * l.pitch + (uint64_t)l.blocks_wide * image->bytes;
	return l;
}

// The byte of block-row [y], byte [x] of a row, of slice [z] of layer [a]
// at [l]'s layout from [offset].
static uint64_t rows_at(const rows_layout *l, uint64_t offset, uint32_t a, uint32_t z, uint32_t y, uint64_t x) {
	return offset + a * l->layer + z * l->slice + y * l->pitch + x;
}

static uint8_t rows_byte(uint64_t i, uint32_t seed) {
	return (uint8_t)(i * 31u + seed * 101u + 7u);
}

// One case of [c] on [image], both ways. The region is first written from
// a layout every backend takes ([image]'s pitch alignment, no image
// height); then the copy into the image from a buffer laid out as [c], and
// the copy out of it into a buffer filled with a sentinel, each expected to
// return [want]; then the region read back in the first layout. Accepted:
// the image holds the second buffer's bytes, and the copy out wrote them
// at [c]'s layout, the gaps between its rows keeping the sentinel.
// Refused: the image holds the first bytes and the sentinel is untouched,
// nothing recorded either way.
static void rows_case(rows_run *r, rows_image *image, crgpu_image_buffer_copy_desc c, CR_RESULT want, const char *what) {
	crgpu_image_buffer_copy_desc plain = c;
	const uint64_t tight              = (uint64_t)((c.width + image->bw - 1) / image->bw) * image->bytes;
	const uint64_t pitch              = (tight + image->row_alignment - 1) / image->row_alignment * image->row_alignment;
	plain.buffer_offset               = 0;
	plain.buffer_row_length           = (uint32_t)(pitch / image->bytes * image->bw);
	plain.buffer_image_height         = 0;
	const rows_layout lp              = rows_layout_of(image, &plain);
	const rows_layout lc              = rows_layout_of(image, &c);
	const uint64_t case_size          = want == CR_SUCCESS ? lc.end : 65536;
	uint8_t *first = (uint8_t *)malloc((size_t)lp.end), *second = (uint8_t *)malloc((size_t)case_size);
	uint8_t *sentinel = (uint8_t *)malloc((size_t)case_size);
	if (!first || !second || !sentinel) {
		free(first);
		free(second);
		free(sentinel);
		return;
	}
	for (uint64_t i = 0; i < lp.end; ++i)
		first[i] = rows_byte(i, 1);
	for (uint64_t i = 0; i < case_size; ++i)
		second[i] = rows_byte(i, 2);
	memset(sentinel, 0xC3, (size_t)case_size);
	crgpu_buffer first_buffer  = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, lp.end, first);
	crgpu_buffer second_buffer = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, case_size, second);
	crgpu_buffer sentinel_up   = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, case_size, sentinel);
	crgpu_buffer out_case      = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, case_size, NULL);
	crgpu_buffer out_plain     = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, lp.end, NULL);
	if (first_buffer && second_buffer && sentinel_up && out_case && out_plain) {
		// Three submissions, each waited for (block_submit()). A: the plain
		// region in. B: the case's region over it, then the move to
		// TRANSFER_SRC. C (card S109, T1): the sentinel into the buffer the
		// copy out writes, a COPY_DEST to COPY_DEST entry on it (a READBACK
		// buffer, always in COPY_DEST), then both copies out. A and B were to
		// be one list with a TRANSFER_DST to TRANSFER_DST barrier between
		// (S109's draft, T1), and stay apart: in one list, Vulkan's
		// synchronization validation reports a write after write (before
		// S109, with no barrier and B joined to C, a read after write on the
		// copy out) on the case's copy of a BC7 edge block alone (x 4, width
		// 2, level 1 of 6 x 6) though the barrier covers every level and
		// layer, and nothing for a region at x 0 of the same block: the
		// layer's tracking of a block-format region at an offset, not a
		// missing barrier (seen again on RADV 2026-12-18, SDK 1.4.363.1). The
		// wait orders them; the barrier is tested in one list by T4 and T5,
		// and across submissions by T8.
		block_run run = {r->device, r->queue, r->allocator, r->cmd, 0, 0, 0};
		block_begin(&run);
		rows_to(r, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		CHECK(crgpu_command_list_copy_buffer_to_image(r->cmd, first_buffer, image->image, &plain) == CR_SUCCESS);
		block_submit(&run);

		block_begin(&run);
		const CR_RESULT up = crgpu_command_list_copy_buffer_to_image(r->cmd, second_buffer, image->image, &c);
		rows_to(r, image, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		block_submit(&run);

		block_begin(&run);
		crgpu_command_list_copy_buffer(r->cmd, sentinel_up, out_case, 0, 0, case_size);
		if (!transfer_unordered)
			caps_buffer_barrier(r->cmd, out_case, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_DEST);
		const CR_RESULT down = crgpu_command_list_copy_image_to_buffer(r->cmd, image->image, out_case, &c);
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image->image, out_plain, &plain) == CR_SUCCESS);
		block_submit(&run);
		if (up != want || down != want)
			fprintf(stderr, "  copy rows, %s: into the image %s, out of it %s, expected %s\n", what, cr_result_str(up), cr_result_str(down),
			        cr_result_str(want));
		CHECK(up == want);
		CHECK(down == want);
		++r->cases;
		r->refused += want != CR_SUCCESS;

		void *mapped_case = NULL, *mapped_plain = NULL;
		if (!transfer_unordered)
			CHECK(crgpu_buffer_map(out_case, 0, case_size, &mapped_case) == CR_SUCCESS);
		if (!transfer_unordered)
			CHECK(crgpu_buffer_map(out_plain, 0, lp.end, &mapped_plain) == CR_SUCCESS);
		if (mapped_case && mapped_plain) {
			CHECK(crgpu_buffer_invalidate(out_case, 0, case_size) == CR_SUCCESS);
			CHECK(crgpu_buffer_invalidate(out_plain, 0, lp.end) == CR_SUCCESS);
			const uint8_t *got_case  = (const uint8_t *)mapped_case;
			const uint8_t *got_plain = (const uint8_t *)mapped_plain;
			uint64_t wrong           = 0;
			// The image's region, read back in the plain layout.
			for (uint32_t a = 0; a < c.array_layer_count; ++a)
				for (uint32_t z = 0; z < c.depth; ++z)
					for (uint32_t y = 0; y < lp.blocks_high; ++y)
						for (uint64_t x = 0; x < (uint64_t)lp.blocks_wide * image->bytes; ++x) {
							const uint8_t was = want == CR_SUCCESS ? second[rows_at(&lc, c.buffer_offset, a, z, y, x)]
							                                       : first[rows_at(&lp, 0, a, z, y, x)];
							wrong += got_plain[rows_at(&lp, 0, a, z, y, x)] != was;
						}
			// The copy out: the region's bytes at [c]'s layout and the
			// sentinel elsewhere, or the sentinel everywhere.
			uint8_t *expected = (uint8_t *)malloc((size_t)case_size);
			if (expected) {
				memset(expected, 0xC3, (size_t)case_size);
				if (want == CR_SUCCESS)
					for (uint32_t a = 0; a < c.array_layer_count; ++a)
						for (uint32_t z = 0; z < c.depth; ++z)
							for (uint32_t y = 0; y < lc.blocks_high; ++y)
								for (uint64_t x = 0; x < (uint64_t)lc.blocks_wide * image->bytes; ++x) {
									const uint64_t at = rows_at(&lc, c.buffer_offset, a, z, y, x);
									expected[at]      = second[at];
								}
				for (uint64_t i = 0; i < case_size; ++i)
					wrong += got_case[i] != expected[i];
				free(expected);
			}
			if (wrong)
				fprintf(stderr, "  copy rows, %s: %llu bytes wrong\n", what, (unsigned long long)wrong);
			CHECK(wrong == 0);
			r->round_trips += want == CR_SUCCESS && wrong == 0;
		}
		if (mapped_case)
			crgpu_buffer_unmap(out_case);
		if (mapped_plain)
			crgpu_buffer_unmap(out_plain);
	}
	crgpu_buffer_destroy(out_plain);
	crgpu_buffer_destroy(out_case);
	crgpu_buffer_destroy(sentinel_up);
	crgpu_buffer_destroy(second_buffer);
	crgpu_buffer_destroy(first_buffer);
	free(sentinel);
	free(second);
	free(first);
}

static crgpu_image_buffer_copy_desc rows_region(uint32_t x, uint32_t y, uint32_t z, uint32_t width, uint32_t height, uint32_t depth,
                                                uint32_t layers, uint32_t level, uint32_t row_length, uint32_t image_height) {
	crgpu_image_buffer_copy_desc c;
	memset(&c, 0, sizeof(c));
	c.buffer_row_length   = row_length;
	c.buffer_image_height = image_height;
	c.mip_level           = level;
	c.array_layer_count   = layers;
	c.image_x             = x;
	c.image_y             = y;
	c.image_z             = z;
	c.width               = width;
	c.height              = height;
	c.depth               = depth;
	return c;
}

// A row length of [texels] where its pitch meets [image]'s alignment (an
// accepted case uses it only then: D3D12's 256 bytes takes 64 texels of
// R8G8B8A8_UNORM or BC7_UNORM, not 8).
static bool rows_pitch_ok(const rows_image *image, uint32_t texels) {
	const uint64_t pitch = (uint64_t)(texels ? texels : 0) / image->bw * image->bytes;
	return texels == 0 || pitch % image->row_alignment == 0;
}

// Q3: a row pitch of 2^31 bytes, one row of R8G8B8A8_UNORM, where a buffer
// of 2^31 + 256 bytes can be made; the copy out refused, the buffer's first
// bytes keeping their sentinel.
static void rows_huge_pitch(rows_run *r, rows_image *image) {
	const uint64_t size = (1ull << 31) + 256;
	crgpu_buffer_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	desc.usage        = CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST;
	desc.memory_kind  = CRGPU_MEMORY_KIND_DEVICE;
	desc.size         = size;
	crgpu_buffer big  = NULL;
	if (crgpu_buffer_create(r->device, &desc, &big) != CR_SUCCESS || !big) {
		printf("crgpu_objects_test: copy rows: no device buffer of 2^31 + 256 bytes here, the 2 GiB row pitch skipped\n");
		return;
	}
	uint8_t sentinel[256];
	memset(sentinel, 0xC3, sizeof(sentinel));
	crgpu_buffer up   = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, sizeof(sentinel), sentinel);
	crgpu_buffer back = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, sizeof(sentinel), NULL);
	if (up && back) {
		block_run run = {r->device, r->queue, r->allocator, r->cmd, 0, 0, 0};
		block_begin(&run);
		crgpu_command_list_copy_buffer(r->cmd, up, big, 0, 0, sizeof(sentinel));
		block_submit(&run);
		// 2^29 texels of 4 bytes: a pitch of 2^31, a multiple of every
		// backend's alignment, the region one row.
		crgpu_image_buffer_copy_desc c = rows_region(0, 0, 0, 8, 1, 1, 1, 0, 1u << 29, 0);
		block_begin(&run);
		rows_to(r, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		const CR_RESULT up = crgpu_command_list_copy_buffer_to_image(r->cmd, big, image->image, &c);
		rows_to(r, image, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		const CR_RESULT down = crgpu_command_list_copy_image_to_buffer(r->cmd, image->image, big, &c);
		CHECK(up == CR_RESULT_DESC_INVALID_PARAMETERS);
		CHECK(down == CR_RESULT_DESC_INVALID_PARAMETERS);
		caps_buffer_barrier(r->cmd, big, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(r->cmd, big, back, 0, 0, sizeof(sentinel));
		block_submit(&run);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(back, 0, sizeof(sentinel), &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(back, 0, sizeof(sentinel)) == CR_SUCCESS);
			CHECK(memcmp(mapped, sentinel, sizeof(sentinel)) == 0);
			crgpu_buffer_unmap(back);
		}
		printf("crgpu_objects_test: copy rows: a row pitch of 2^31 bytes: into the image %s, out of it %s\n", cr_result_str(up),
		       cr_result_str(down));
		++r->cases;
		++r->refused;
	}
	crgpu_buffer_destroy(back);
	crgpu_buffer_destroy(up);
	crgpu_buffer_destroy(big);
}

// Card S52 on one adapter: each refusal both ways with nothing recorded,
// each accepted neighbour round-tripped byte for byte, and the order.
static void test_copy_rows(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	rows_run r;
	memset(&r, 0, sizeof(r));
	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.required_features  = supported & CRGPU_FEATURE_TEXTURE_COMPRESSION_BC;
	device_desc.direct_queue_count = 1;
	device_desc.max_descriptors    = 16;
	device_desc.max_samplers       = 4;
	device_desc.debug_name         = "crgpu_objects_test copy rows";
	CHECK(crgpu_device_create(adapter, &device_desc, &r.device) == CR_SUCCESS);
	if (!r.device)
		return;
	CHECK(crgpu_command_queue_get(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r.queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(r.device, &allocator_desc, &r.allocator) == CR_SUCCESS);
	if (r.allocator)
		CHECK(crgpu_command_list_create(r.allocator, &r.cmd) == CR_SUCCESS);
	if (!r.cmd)
		goto done;

	const CRGPU_IMAGE_USAGE copies = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_SRC | CRGPU_IMAGE_USAGE_TRANSFER_DST;
	{
		// One texel: R8G8B8A8_UNORM 8 x 8.
		rows_image rgba;
		if (rows_image_make(&r, &rgba, CRGPU_FORMAT_R8G8B8A8_UNORM, CRGPU_IMAGE_TYPE_2D, 8, 8, 1, 1, 1, copies, NULL)) {
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 4, 0), CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT, "row length 4 of 8");
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 7, 0), CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT, "row length 7 of 8");
			if (rows_pitch_ok(&rgba, 8))
				rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 8, 0), CR_SUCCESS, "row length 8 of 8");
			if (rows_pitch_ok(&rgba, 8))
				rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 0, 0), CR_SUCCESS, "row length 0");
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 64, 0), CR_SUCCESS, "row length 64");
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 64, 4), CR_RESULT_GPU_COPY_IMAGE_HEIGHT_TOO_SHORT, "image height 4 of 8");
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 64, 8), CR_SUCCESS, "image height 8");
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 64, 0), CR_SUCCESS, "image height 0");
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 64, 12), CR_SUCCESS, "image height 12");
			// The order: a short row length before a misaligned offset; two
			// short, the row length's.
			crgpu_image_buffer_copy_desc c = rows_region(0, 0, 0, 8, 8, 1, 1, 0, 4, 0);
			if (rgba.offset_alignment > 1) {
				c.buffer_offset = 1;
				rows_case(&r, &rgba, c, CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT, "a short row length and a misaligned offset");
			}
			rows_case(&r, &rgba, rows_region(0, 0, 0, 8, 8, 1, 1, 0, 4, 4), CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT,
			          "a short row length and a short image height");
			rows_huge_pitch(&r, &rgba);
			crgpu_image_destroy(rgba.image);
		}
		// The usage before the region: an image without the transfer usage
		// the copy needs, with a short row length.
		rows_image no_dst, no_src;
		if (rows_image_make(&r, &no_dst, CRGPU_FORMAT_R8G8B8A8_UNORM, CRGPU_IMAGE_TYPE_2D, 8, 8, 1, 1, 1,
		                    CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_SRC, NULL) &&
		    rows_image_make(&r, &no_src, CRGPU_FORMAT_R8G8B8A8_UNORM, CRGPU_IMAGE_TYPE_2D, 8, 8, 1, 1, 1,
		                    CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST, NULL)) {
			crgpu_buffer up   = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, 4096, NULL);
			crgpu_buffer down = make_buffer(r.device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, 4096, NULL);
			const crgpu_image_buffer_copy_desc c = rows_region(0, 0, 0, 8, 8, 1, 1, 0, 4, 0);
			if (up && down) {
				block_run run = {r.device, r.queue, r.allocator, r.cmd, 0, 0, 0};
				block_begin(&run);
				CHECK(crgpu_command_list_copy_buffer_to_image(r.cmd, up, no_dst.image, &c) == CR_RESULT_GPU_INVALID_IMAGE_USAGE);
				CHECK(crgpu_command_list_copy_image_to_buffer(r.cmd, no_src.image, down, &c) == CR_RESULT_GPU_INVALID_IMAGE_USAGE);
				block_submit(&run);
				r.cases += 2;
				r.refused += 2;
			}
			crgpu_buffer_destroy(down);
			crgpu_buffer_destroy(up);
		}
		crgpu_image_destroy(no_src.image);
		crgpu_image_destroy(no_dst.image);
	}
	if (supported & CRGPU_FEATURE_TEXTURE_COMPRESSION_BC) {
		// A BC block: BC7_UNORM 12 x 12, 2 levels; level 1 is 6 x 6, two
		// blocks each way, the second partly past the edge.
		rows_image bc;
		if (rows_image_make(&r, &bc, CRGPU_FORMAT_BC7_UNORM, CRGPU_IMAGE_TYPE_2D, 12, 12, 1, 1, 2, copies, NULL)) {
			rows_case(&r, &bc, rows_region(0, 0, 0, 6, 6, 1, 1, 1, 4, 0), CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT, "BC7, row length 4 of 6");
			rows_case(&r, &bc, rows_region(0, 0, 0, 6, 6, 1, 1, 1, 6, 0), CR_RESULT_DESC_INVALID_PARAMETERS, "BC7, row length 6 (not whole blocks)");
			if (rows_pitch_ok(&bc, 8))
				rows_case(&r, &bc, rows_region(0, 0, 0, 6, 6, 1, 1, 1, 8, 0), CR_SUCCESS, "BC7, row length 8");
			rows_case(&r, &bc, rows_region(0, 0, 0, 6, 6, 1, 1, 1, 64, 0), CR_SUCCESS, "BC7, row length 64");
			rows_case(&r, &bc, rows_region(0, 0, 0, 6, 6, 1, 1, 1, 64, 4), CR_RESULT_GPU_COPY_IMAGE_HEIGHT_TOO_SHORT, "BC7, image height 4 of 6");
			rows_case(&r, &bc, rows_region(0, 0, 0, 6, 6, 1, 1, 1, 64, 8), CR_SUCCESS, "BC7, image height 8");
			if (rows_pitch_ok(&bc, 4))
				rows_case(&r, &bc, rows_region(4, 0, 0, 2, 6, 1, 1, 1, 4, 0), CR_SUCCESS, "BC7, the edge block alone, row length 4");
			rows_case(&r, &bc, rows_region(4, 0, 0, 2, 6, 1, 1, 1, 64, 0), CR_SUCCESS, "BC7, the edge block alone, row length 64");
			crgpu_image_destroy(bc.image);
		}
	} else {
		printf("crgpu_objects_test: copy rows: no BC on the adapter, the BC7 cases skipped\n");
	}
	{
		// A packed 2 x 1 block, where the adapter copies the format (card
		// S51's COPY): making an image a device can't make is the caller's
		// fault, which Vulkan's validation reports and a driver may answer
		// with an image it can't bind (the Iris Xe's, 2026-11-29).
		rows_image pair;
		CR_RESULT made = CR_RESULT_GPU_INVALID_FORMAT;
		CRGPU_FORMAT_CAPABILITIES packed = 0;
		CHECK(crgpu_adapter_get_format_capabilities(adapter, CRGPU_FORMAT_G8R8_G8B8_UNORM, &packed) == CR_SUCCESS);
		if ((packed & CRGPU_FORMAT_CAPABILITY_COPY) &&
		    rows_image_make(&r, &pair, CRGPU_FORMAT_G8R8_G8B8_UNORM, CRGPU_IMAGE_TYPE_2D, 4, 4, 1, 1, 1,
		                    CRGPU_IMAGE_USAGE_TRANSFER_SRC | CRGPU_IMAGE_USAGE_TRANSFER_DST, &made)) {
			rows_case(&r, &pair, rows_region(0, 0, 0, 4, 4, 1, 1, 0, 2, 0), CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT, "G8R8_G8B8, row length 2 of 4");
			crgpu_image_destroy(pair.image);
		} else {
			printf("crgpu_objects_test: copy rows: no G8R8_G8B8_UNORM image here (COPY 0x%03x, %s), the packed 2 x 1 case skipped\n", (unsigned)packed,
			       cr_result_str(made));
		}
	}
	{
		// The slice pitch: R8G8B8A8_UNORM 3D 4 x 4 x 4.
		rows_image volume;
		if (rows_image_make(&r, &volume, CRGPU_FORMAT_R8G8B8A8_UNORM, CRGPU_IMAGE_TYPE_3D, 4, 4, 4, 1, 1, copies, NULL)) {
			const uint32_t row = rows_pitch_ok(&volume, 4) ? 4 : 64;
			rows_case(&r, &volume, rows_region(0, 0, 0, 4, 4, 4, 1, 0, row, 8), CR_RESULT_GPU_COPY_SLICE_PITCH_NOT_SUPPORTED,
			          "3D, depth 4, image height 8");
			rows_case(&r, &volume, rows_region(0, 0, 0, 4, 4, 4, 1, 0, row, 4), CR_SUCCESS, "3D, depth 4, image height 4");
			rows_case(&r, &volume, rows_region(0, 0, 0, 4, 4, 4, 1, 0, row, 0), CR_SUCCESS, "3D, depth 4, image height 0");
			rows_case(&r, &volume, rows_region(0, 0, 2, 4, 4, 1, 1, 0, row, 8), CR_SUCCESS, "3D, depth 1 at z 2, image height 8");
			rows_case(&r, &volume, rows_region(0, 0, 0, 4, 4, 4, 1, 0, row, 2), CR_RESULT_GPU_COPY_IMAGE_HEIGHT_TOO_SHORT,
			          "3D, depth 4, image height 2 (short, not taller)");
			crgpu_image_destroy(volume.image);
		}
		// A 2D array of 3 layers 4 x 4, image height 8, every layer.
		rows_image array;
		if (rows_image_make(&r, &array, CRGPU_FORMAT_R8G8B8A8_UNORM, CRGPU_IMAGE_TYPE_2D, 4, 4, 1, 3, 1, copies, NULL)) {
			const uint32_t row = rows_pitch_ok(&array, 4) ? 4 : 64;
			rows_case(&r, &array, rows_region(0, 0, 0, 4, 4, 1, 3, 0, row, 8), CR_SUCCESS, "2D array of 3, image height 8");
			crgpu_image_destroy(array.image);
		}
	}
	printf("crgpu_objects_test: copy rows: %u cases, %u refused with nothing recorded, %u round trips byte for byte\n", r.cases, r.refused,
	       r.round_trips);

done:
	crgpu_command_list_destroy(r.cmd);
	crgpu_command_allocator_destroy(r.allocator);
	crgpu_device_destroy(r.device);
}

// ---- Indirect dispatch (card A15) -------------------------------------------

// The words a dispatch writes: word 0 the counter, words 1 to 16 a slot
// each (objects_dispatch_ids_comp.slang). Each run starts them at
// di_start: the counter 0, every slot DI_SENTINEL.
#define DI_SLOTS 16u
#define DI_WORDS (1u + DI_SLOTS)
#define DI_BYTES ((uint64_t)DI_WORDS * sizeof(uint32_t))
#define DI_SENTINEL 0xFFFFFFFFu
#define DI_ARGS_BYTES 64u
#define DI_TARGET 4u

typedef struct di_run {
	crgpu_device device;
	crgpu_command_queue queue, compute_queue;
	crgpu_command_allocator allocator, compute_allocator, copy_allocator;
	crgpu_command_list cmd, compute_cmd, copy_cmd;
	crgpu_compute_pipeline ids, writer, count;
	crgpu_descriptor_set sets[3]; // words[0], words[1], gpu_args
	// start: UPLOAD, the words' starting values. words: DEVICE, written by
	// the dispatches. args: UPLOAD of usage INDIRECT, written by the CPU.
	// gpu_args: DEVICE of usage STORAGE | INDIRECT, written by a dispatch.
	// storage: DEVICE of usage STORAGE alone, never an argument buffer.
	crgpu_buffer start, words[2], readback[2], args, gpu_args, storage;
	crgpu_image target;
	crgpu_image_view target_view;
} di_run;

static void di_write_args(di_run *r, const uint32_t *values, uint32_t count) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->args, 0, DI_ARGS_BYTES, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	memcpy(mapped, values, (size_t)count * sizeof(uint32_t));
	CHECK(crgpu_buffer_flush(r->args, 0, DI_ARGS_BYTES) == CR_SUCCESS);
	crgpu_buffer_unmap(r->args);
}

static void di_buffer_barrier(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier barrier;
	memset(&barrier, 0, sizeof(barrier));
	barrier.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	barrier.buffer       = buffer;
	barrier.state_before = before;
	barrier.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &barrier, 1, NULL, 0);
}

// words[i] to its starting values, ready for the dispatches.
static void di_begin_words(di_run *r, crgpu_command_list cmd, uint32_t i) {
	di_buffer_barrier(cmd, r->words[i], CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	crgpu_command_list_copy_buffer(cmd, r->start, r->words[i], 0, 0, DI_BYTES);
	di_buffer_barrier(cmd, r->words[i], CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
}

// words[i] after the dispatches, to its readback.
static void di_end_words(di_run *r, crgpu_command_list cmd, uint32_t i) {
	di_buffer_barrier(cmd, r->words[i], CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_copy_buffer(cmd, r->words[i], r->readback[i], 0, 0, DI_BYTES);
}

// [pipeline] with set [set], and for the ids shader the grid's X and Y.
static void di_bind(crgpu_command_list cmd, crgpu_compute_pipeline pipeline, crgpu_descriptor_set set, uint32_t x, uint32_t y) {
	crgpu_command_list_bind_compute_pipeline(cmd, pipeline);
	crgpu_command_list_bind_compute_descriptor_sets(cmd, pipeline, 0, &set, 1);
	if (x) {
		const uint32_t push[2] = {x, y};
		crgpu_command_list_push_compute_constants(cmd, pipeline, 0, sizeof(push), push);
	}
}

static void di_submit(di_run *r, crgpu_command_queue queue, crgpu_command_list cmd) {
	crgpu_command_list_end(cmd);
	CHECK(crgpu_command_queue_submit_lists(queue, &cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(queue);
}

static crgpu_command_list di_begin(crgpu_command_allocator allocator, crgpu_command_list cmd) {
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
	crgpu_command_list_begin(cmd);
	return cmd;
}

static void di_read(di_run *r, uint32_t i, uint32_t out[DI_WORDS]) {
	memset(out, 0xA5, DI_BYTES);
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->readback[i], 0, DI_BYTES, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	CHECK(crgpu_buffer_invalidate(r->readback[i], 0, DI_BYTES) == CR_SUCCESS);
	memcpy(out, mapped, (size_t)DI_BYTES);
	crgpu_buffer_unmap(r->readback[i]);
}

// The value the ids shader writes for group (x, y, z).
static uint32_t di_id(uint32_t x, uint32_t y, uint32_t z) {
	return (x | y << 8 | z << 16) + 1u;
}

// The words after a grid of X x Y x Z groups of the ids shader: the counter
// X * Y * Z, each group's slot its value, every slot after them the
// sentinel. Prints the first difference.
static bool di_words_are_grid(const uint32_t words[DI_WORDS], uint32_t gx, uint32_t gy, uint32_t gz, const char *what) {
	if (words[0] != gx * gy * gz) {
		fprintf(stderr, "  %s: the counter is %u, expected %u\n", what, words[0], gx * gy * gz);
		return false;
	}
	for (uint32_t slot = 1; slot < DI_WORDS; ++slot) {
		const uint32_t i = slot - 1;
		uint32_t want    = DI_SENTINEL;
		if (i < gx * gy * gz)
			want = di_id(i % gx, (i / gx) % gy, i / (gx * gy));
		if (words[slot] != want) {
			fprintf(stderr, "  %s: slot %u is 0x%08X, expected 0x%08X\n", what, slot, words[slot], want);
			return false;
		}
	}
	return true;
}

// The words after the counter shader: the counter [count], every slot the
// sentinel. Prints the first difference.
static bool di_words_are_count(const uint32_t words[DI_WORDS], uint32_t count, const char *what) {
	if (words[0] != count) {
		fprintf(stderr, "  %s: the counter is %u, expected %u\n", what, words[0], count);
		return false;
	}
	for (uint32_t slot = 1; slot < DI_WORDS; ++slot) {
		if (words[slot] != DI_SENTINEL) {
			fprintf(stderr, "  %s: slot %u is 0x%08X, expected the sentinel\n", what, slot, words[slot]);
			return false;
		}
	}
	return true;
}

// Test 1: the ids shader's grid {3, 2, 2} read from an UPLOAD buffer the CPU
// wrote, and the same grid dispatched directly into the second words, both
// read back, equal byte for byte.
static void di_test_group_ids(di_run *r) {
	const uint32_t values[3] = {3, 2, 2};
	di_write_args(r, values, 3);
	crgpu_command_list cmd = di_begin(r->allocator, r->cmd);
	di_begin_words(r, cmd, 0);
	di_begin_words(r, cmd, 1);
	di_bind(cmd, r->ids, r->sets[0], 3, 2);
	CHECK(crgpu_command_list_dispatch_indirect(cmd, r->args, 0) == CR_SUCCESS);
	di_bind(cmd, r->ids, r->sets[1], 3, 2);
	crgpu_command_list_dispatch(cmd, 3, 2, 2);
	di_end_words(r, cmd, 0);
	di_end_words(r, cmd, 1);
	di_submit(r, r->queue, cmd);
	uint32_t indirect[DI_WORDS], direct[DI_WORDS];
	di_read(r, 0, indirect);
	di_read(r, 1, direct);
	CHECK(di_words_are_grid(indirect, 3, 2, 2, "indirect {3, 2, 2}"));
	CHECK(indirect[1] == 1u && indirect[12] == 65795u && indirect[13] == DI_SENTINEL);
	CHECK(memcmp(indirect, direct, sizeof(direct)) == 0);
	printf("crgpu_objects_test: indirect dispatch: {3, 2, 2} from the CPU ran 12 groups, each once, as the direct dispatch did\n");
}

// Test 2: the counts written by a dispatch, then read by the next one.
static void di_test_gpu_written(di_run *r, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list list, const char *which) {
	crgpu_command_list cmd = di_begin(allocator, list);
	di_buffer_barrier(cmd, r->gpu_args, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	di_begin_words(r, cmd, 0);
	di_bind(cmd, r->writer, r->sets[2], 0, 0);
	crgpu_command_list_dispatch(cmd, 1, 1, 1);
	di_buffer_barrier(cmd, r->gpu_args, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT);
	di_bind(cmd, r->ids, r->sets[0], 4, 1);
	CHECK(crgpu_command_list_dispatch_indirect(cmd, r->gpu_args, 0) == CR_SUCCESS);
	di_end_words(r, cmd, 0);
	di_submit(r, queue, cmd);
	uint32_t words[DI_WORDS];
	di_read(r, 0, words);
	CHECK(di_words_are_grid(words, 4, 1, 1, which));
	printf("crgpu_objects_test: indirect dispatch: {4, 1, 1} written by a dispatch ran 4 groups (%s)\n", which);
}

// One submission of the counter shader dispatched from the CPU's arguments
// at [offset]; the counter it leaves.
static uint32_t di_count_at(di_run *r, uint64_t offset) {
	crgpu_command_list cmd = di_begin(r->allocator, r->cmd);
	di_begin_words(r, cmd, 0);
	di_bind(cmd, r->count, r->sets[0], 0, 0);
	CHECK(crgpu_command_list_dispatch_indirect(cmd, r->args, offset) == CR_SUCCESS);
	di_end_words(r, cmd, 0);
	di_submit(r, r->queue, cmd);
	uint32_t words[DI_WORDS];
	di_read(r, 0, words);
	return words[0];
}

// Test 3: the offset. {1000, 1000, 1000} at 0, {2, 1, 1} at 16, {1, 1, 1}
// in the last 12 bytes (52).
static void di_test_offsets(di_run *r) {
	uint32_t values[DI_ARGS_BYTES / 4];
	memset(values, 0, sizeof(values));
	values[0]  = 1000;
	values[1]  = 1000;
	values[2]  = 1000;
	values[4]  = 2;
	values[5]  = 1;
	values[6]  = 1;
	values[13] = 1;
	values[14] = 1;
	values[15] = 1;
	di_write_args(r, values, DI_ARGS_BYTES / 4);
	CHECK(di_count_at(r, 16) == 2);
	CHECK(di_count_at(r, 52) == 1);
	printf("crgpu_objects_test: indirect dispatch: the arguments at offsets 16 and 52 read\n");
}

// Test 4: a 0 in any count dispatches nothing.
static void di_test_zeros(di_run *r) {
	const uint32_t values[9] = {0, 5, 5, 5, 0, 5, 5, 5, 0};
	di_write_args(r, values, 9);
	crgpu_command_list cmd = di_begin(r->allocator, r->cmd);
	di_begin_words(r, cmd, 0);
	di_bind(cmd, r->ids, r->sets[0], 5, 5);
	for (uint64_t i = 0; i < 3; ++i)
		CHECK(crgpu_command_list_dispatch_indirect(cmd, r->args, i * 12) == CR_SUCCESS);
	di_end_words(r, cmd, 0);
	di_submit(r, r->queue, cmd);
	uint32_t words[DI_WORDS];
	di_read(r, 0, words);
	CHECK(di_words_are_grid(words, 0, 0, 0, "{0, 5, 5}, {5, 0, 5}, {5, 5, 0}"));
	printf("crgpu_objects_test: indirect dispatch: {0, 5, 5}, {5, 0, 5} and {5, 5, 0} ran nothing\n");
}

// Test 5: the largest count the contract allows, 65535.
static void di_test_limit(di_run *r) {
	const uint32_t values[3] = {65535, 1, 1};
	di_write_args(r, values, 3);
	const uint32_t counted = di_count_at(r, 0);
	CHECK(counted == 65535);
	printf("crgpu_objects_test: indirect dispatch: {65535, 1, 1} ran %u groups\n", counted);
}

// Where a refused call is made.
typedef enum di_where {
	DI_DIRECT,      // a DIRECT list, outside a pass
	DI_IN_PASS,     // a DIRECT list, inside a pass
	DI_NULL_LIST,   // NULL in place of the list, the DIRECT list recording
	DI_COPY,        // a COPY list
} di_where;

// One refused call, recorded where [where] says between the words' start
// and their readback, with the counter shader bound where a list can bind
// it (inside a pass, the pass's graphics state only), and after it a direct dispatch of one group of that shader (bound
// again after a pass), which uses what was bound: submitted and read back,
// the counter 1 (0 on a COPY list, which dispatches nothing) and every slot
// the sentinel. A call that wasn't refused would add the {2, 1, 1} groups
// its arguments hold.
static void di_refused(di_run *r, di_where where, crgpu_buffer buffer, uint64_t offset, CR_RESULT want, const char *what) {
	const bool copy                   = where == DI_COPY;
	crgpu_command_allocator allocator = copy ? r->copy_allocator : r->allocator;
	crgpu_command_list list           = copy ? r->copy_cmd : r->cmd;
	crgpu_command_queue queue         = r->queue;
	if (copy)
		CHECK(crgpu_command_queue_get(r->device, CRGPU_COMMAND_LIST_TYPE_COPY, 0, &queue) == CR_SUCCESS);
	crgpu_command_list cmd = di_begin(allocator, list);
	di_buffer_barrier(cmd, r->words[0], CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	crgpu_command_list_copy_buffer(cmd, r->start, r->words[0], 0, 0, DI_BYTES);
	if (!copy) {
		di_buffer_barrier(cmd, r->words[0], CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
		// Bound after the pass instead (Metal's validation refuses a compute
		// encoder ended by the pass with no work in it).
		if (where != DI_IN_PASS)
			di_bind(cmd, r->count, r->sets[0], 0, 0);
	}
	if (where == DI_IN_PASS) {
		crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view = r->target_view;
		pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
		pass.color_attachment_count          = 1;
		pass.width                           = DI_TARGET;
		pass.height                          = DI_TARGET;
		crgpu_command_list_begin_rendering(cmd, &pass);
	}
	const CR_RESULT got = crgpu_command_list_dispatch_indirect(where == DI_NULL_LIST ? NULL : cmd, buffer, offset);
	if (got != want)
		fprintf(stderr, "  %s: %s, expected %s\n", what, cr_result_str(got), cr_result_str(want));
	CHECK(got == want);
	if (where == DI_IN_PASS) {
		crgpu_command_list_end_rendering(cmd);
		di_bind(cmd, r->count, r->sets[0], 0, 0);
	}
	if (!copy)
		crgpu_command_list_dispatch(cmd, 1, 1, 1);
	if (copy) {
		di_buffer_barrier(cmd, r->words[0], CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(cmd, r->words[0], r->readback[0], 0, 0, DI_BYTES);
	} else {
		di_end_words(r, cmd, 0);
	}
	di_submit(r, queue, cmd);
	uint32_t words[DI_WORDS];
	di_read(r, 0, words);
	CHECK(di_words_are_count(words, copy ? 0u : 1u, what));
}

// Tests 6 and 7: every refusal with its code, then two wrong at once, the
// earlier check's code. The CPU's arguments are {2, 1, 1} at every offset
// a refused call names that the buffer holds, so a call that wasn't refused
// would show in the counter.
static void di_test_refusals(di_run *r) {
	uint32_t values[DI_ARGS_BYTES / 4];
	for (uint32_t i = 0; i < DI_ARGS_BYTES / 4; ++i)
		values[i] = i % 3 == 0 ? 2u : 1u;
	di_write_args(r, values, DI_ARGS_BYTES / 4);
	di_refused(r, DI_NULL_LIST, r->args, 0, CR_RESULT_GPU_INVALID_COMMAND_LIST, "cmd NULL");
	di_refused(r, DI_DIRECT, NULL, 0, CR_RESULT_GPU_INVALID_BUFFER, "buffer NULL");
	if (r->copy_cmd)
		di_refused(r, DI_COPY, r->args, 0, CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE, "a COPY list");
	di_refused(r, DI_IN_PASS, r->args, 0, CR_RESULT_GPU_COMMAND_INSIDE_RENDERING, "inside a pass");
	di_refused(r, DI_DIRECT, r->storage, 0, CR_RESULT_GPU_INVALID_BUFFER_USAGE, "a buffer of usage STORAGE alone");
	di_refused(r, DI_DIRECT, r->args, 2, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, "offset 2");
	di_refused(r, DI_DIRECT, r->args, 6, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, "offset 6");
	di_refused(r, DI_DIRECT, r->args, 56, CR_RESULT_GPU_INDIRECT_RANGE, "offset 56");
	di_refused(r, DI_DIRECT, r->args, 64, CR_RESULT_GPU_INDIRECT_RANGE, "offset 64");
	di_refused(r, DI_DIRECT, r->args, 68, CR_RESULT_GPU_INDIRECT_RANGE, "offset 68");
	di_refused(r, DI_DIRECT, r->args, UINT64_MAX - 3, CR_RESULT_GPU_INDIRECT_RANGE, "offset UINT64_MAX - 3");
#if _DEBUG
	// A destroyed buffer, as a NULL one (the misuse harness destroys the
	// list, the first handle, only).
	crgpu_buffer destroyed = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDIRECT, DI_ARGS_BYTES, NULL);
	crgpu_buffer_destroy(destroyed);
	if (destroyed)
		di_refused(r, DI_DIRECT, destroyed, 0, CR_RESULT_GPU_INVALID_BUFFER, "a destroyed buffer (Debug)");
#endif
	// The order.
	di_refused(r, DI_NULL_LIST, NULL, 2, CR_RESULT_GPU_INVALID_COMMAND_LIST, "cmd and buffer NULL");
	di_refused(r, DI_IN_PASS, r->args, 2, CR_RESULT_GPU_COMMAND_INSIDE_RENDERING, "inside a pass, offset 2");
	di_refused(r, DI_DIRECT, r->storage, 2, CR_RESULT_GPU_INVALID_BUFFER_USAGE, "usage missing, offset 2");
	di_refused(r, DI_DIRECT, r->args, 62, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, "offset 62, past the end");
	if (r->copy_cmd) {
		di_refused(r, DI_COPY, NULL, 0, CR_RESULT_GPU_INVALID_BUFFER, "a COPY list, buffer NULL");
		di_refused(r, DI_COPY, r->storage, 2, CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE, "a COPY list, usage missing");
	} else {
		printf("crgpu_objects_test: indirect dispatch: the adapter has no room for a copy queue, the COPY list's refusals skipped\n");
	}
#if CRGPU_EXT_BUNDLES
	// A bundle refuses before anything is recorded; it is never submitted,
	// so nothing is read back.
	crgpu_command_allocator_desc d;
	memset(&d, 0, sizeof(d));
	d.base.type                         = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	d.type                              = CRGPU_COMMAND_LIST_TYPE_BUNDLE;
	crgpu_command_allocator bundles   = NULL;
	crgpu_command_list bundle         = NULL;
	CHECK(crgpu_command_allocator_create(r->device, &d, &bundles) == CR_SUCCESS);
	if (bundles)
		CHECK(crgpu_command_list_create(bundles, &bundle) == CR_SUCCESS);
	if (bundle)
		CHECK(crgpu_command_list_dispatch_indirect(bundle, r->args, 0) == CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE);
	crgpu_command_list_destroy(bundle);
	crgpu_command_allocator_destroy(bundles);
#endif
	printf("crgpu_objects_test: indirect dispatch: every refusal recorded nothing, in order\n");
}

static crgpu_compute_pipeline di_pipeline(crgpu_device device, crgpu_shader_module module, crgpu_descriptor_set_layout layout, uint32_t push,
                                          const char *name) {
	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                   = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.compute_module              = module;
	desc.descriptor_set_layouts[0]   = layout;
	desc.descriptor_set_layout_count = 1;
	if (push) {
		desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_COMPUTE;
		desc.push_constant_ranges[0].size        = push;
		desc.push_constant_range_count           = 1;
	}
	desc.debug_name                = name;
	crgpu_compute_pipeline pipeline = NULL;
	if (module && layout)
		CHECK(crgpu_compute_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

static void di_make_list(crgpu_device device, CRGPU_COMMAND_LIST_TYPE type, crgpu_command_allocator *allocator, crgpu_command_list *cmd) {
	crgpu_command_allocator_desc d;
	memset(&d, 0, sizeof(d));
	d.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	d.type      = type;
	CHECK(crgpu_command_allocator_create(device, &d, allocator) == CR_SUCCESS);
	if (*allocator)
		CHECK(crgpu_command_list_create(*allocator, cmd) == CR_SUCCESS);
}

/* crgpu_command_list_dispatch_indirect() (card A15,
 * crgpu_dispatch_indirect_draft.h's tests 1 to 7): on a device of one
 * direct queue and, where the adapter's pools hold them, a compute and a
 * copy queue. */
static void test_dispatch_indirect(crgpu_adapter adapter) {
	di_run r;
	memset(&r, 0, sizeof(r));
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	// A compute queue and a copy queue where each pool serving them holds
	// one more.
	bool fits = true;
	for (uint32_t i = 0; i < properties.queue_pool_count; ++i) {
		const CRGPU_QUEUE_POOL *pool = &properties.queue_pools[i];
		uint64_t asked               = 0;
		if (pool->kinds & CRGPU_QUEUE_KIND_DIRECT)
			asked += 1;
		if (pool->kinds & CRGPU_QUEUE_KIND_COMPUTE)
			asked += 1;
		if (pool->kinds & CRGPU_QUEUE_KIND_COPY)
			asked += 1;
		fits = fits && asked <= pool->max_queues;
	}
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type           = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count  = 1;
	desc.compute_queue_count = fits ? 1 : 0;
	desc.copy_queue_count    = fits ? 1 : 0;
	desc.max_descriptors     = 16;
	desc.max_samplers        = 4;
	desc.debug_name          = "crgpu_objects_test indirect dispatch";
	CHECK(crgpu_device_create(adapter, &desc, &r.device) == CR_SUCCESS);
	if (!r.device)
		return;
	CHECK(crgpu_command_queue_get(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r.queue) == CR_SUCCESS);
	di_make_list(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, &r.allocator, &r.cmd);
	if (fits) {
		CHECK(crgpu_command_queue_get(r.device, CRGPU_COMMAND_LIST_TYPE_COMPUTE, 0, &r.compute_queue) == CR_SUCCESS);
		di_make_list(r.device, CRGPU_COMMAND_LIST_TYPE_COMPUTE, &r.compute_allocator, &r.compute_cmd);
		di_make_list(r.device, CRGPU_COMMAND_LIST_TYPE_COPY, &r.copy_allocator, &r.copy_cmd);
	}

	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].binding            = 0;
	layout_desc.bindings[0].descriptor_type    = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	layout_desc.bindings[0].count              = 1;
	layout_desc.bindings[0].stage_flags        = CRGPU_SHADER_STAGE_COMPUTE;
	layout_desc.binding_count                  = 1;
	crgpu_descriptor_set_layout layout       = NULL;
	CHECK(crgpu_descriptor_set_layout_create(r.device, &layout_desc, &layout) == CR_SUCCESS);
	crgpu_shader_module ids   = make_module(r.device, &crgpu_test_objects_dispatch_ids_comp, "dispatch ids");
	crgpu_shader_module args  = make_module(r.device, &crgpu_test_objects_dispatch_args_comp, "dispatch args");
	crgpu_shader_module count = make_module(r.device, &crgpu_test_objects_dispatch_count_comp, "dispatch count");
	r.ids    = di_pipeline(r.device, ids, layout, 2 * sizeof(uint32_t), "dispatch ids");
	r.writer = di_pipeline(r.device, args, layout, 0, "dispatch args");
	r.count  = di_pipeline(r.device, count, layout, 0, "dispatch count");

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 3;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[0].count           = 3;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(r.device, &pool_desc, &pool) == CR_SUCCESS);

	uint32_t start[DI_WORDS];
	start[0] = 0;
	for (uint32_t i = 1; i < DI_WORDS; ++i)
		start[i] = DI_SENTINEL;
	r.start = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, DI_BYTES, start);
	for (uint32_t i = 0; i < 2; ++i) {
		r.words[i] = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE,
		                         CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST, DI_BYTES, NULL);
		r.readback[i] = make_buffer(r.device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, DI_BYTES, NULL);
	}
	r.args        = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDIRECT, DI_ARGS_BYTES, NULL);
	r.gpu_args    = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_INDIRECT, 16, NULL);
	r.storage     = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE, DI_ARGS_BYTES, NULL);
	r.target      = make_image(r.device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, CRGPU_FORMAT_R8G8B8A8_UNORM, DI_TARGET, DI_TARGET, "dispatch target");
	r.target_view = make_image_view(r.target, CRGPU_IMAGE_ASPECT_COLOR);

	crgpu_buffer set_buffers[3] = {r.words[0], r.words[1], r.gpu_args};
	const uint64_t set_sizes[3] = {DI_BYTES, DI_BYTES, 16};
	for (uint32_t i = 0; i < 3 && pool && layout; ++i) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(r.device, &set_desc, &r.sets[i]) == CR_SUCCESS);
		if (!r.sets[i] || !set_buffers[i])
			continue;
		crgpu_descriptor_buffer_info info = {set_buffers[i], 0, set_sizes[i]};
		crgpu_write_descriptor_set write;
		memset(&write, 0, sizeof(write));
		write.base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
		write.dst_set          = r.sets[i];
		write.dst_binding      = 0;
		write.descriptor_count = 1;
		write.descriptor_type  = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		write.buffer_info      = &info;
		crgpu_device_update_descriptor_sets(r.device, &write, 1);
	}

	if (r.cmd && r.ids && r.writer && r.count && r.sets[0] && r.sets[1] && r.sets[2] && r.start && r.words[0] && r.words[1] && r.readback[0] &&
	    r.readback[1] && r.args && r.gpu_args && r.storage && r.target_view) {
		di_test_group_ids(&r);
		di_test_gpu_written(&r, r.queue, r.allocator, r.cmd, "a DIRECT list");
		if (r.compute_cmd)
			di_test_gpu_written(&r, r.compute_queue, r.compute_allocator, r.compute_cmd, "a COMPUTE list");
		else
			printf("crgpu_objects_test: indirect dispatch: the adapter has no room for a compute queue, the COMPUTE list's run skipped\n");
		di_test_offsets(&r);
		di_test_zeros(&r);
		di_test_limit(&r);
		di_test_refusals(&r);
	}

	crgpu_image_view_destroy(r.target_view);
	crgpu_image_destroy(r.target);
	crgpu_buffer_destroy(r.storage);
	crgpu_buffer_destroy(r.gpu_args);
	crgpu_buffer_destroy(r.args);
	for (uint32_t i = 0; i < 2; ++i) {
		crgpu_buffer_destroy(r.readback[i]);
		crgpu_buffer_destroy(r.words[i]);
	}
	crgpu_buffer_destroy(r.start);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_compute_pipeline_destroy(r.count);
	crgpu_compute_pipeline_destroy(r.writer);
	crgpu_compute_pipeline_destroy(r.ids);
	crgpu_shader_module_destroy(count);
	crgpu_shader_module_destroy(args);
	crgpu_shader_module_destroy(ids);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_command_list_destroy(r.copy_cmd);
	crgpu_command_allocator_destroy(r.copy_allocator);
	crgpu_command_list_destroy(r.compute_cmd);
	crgpu_command_allocator_destroy(r.compute_allocator);
	crgpu_command_list_destroy(r.cmd);
	crgpu_command_allocator_destroy(r.allocator);
	crgpu_device_destroy(r.device);
}

// ---- Ray queries (CRGPU_EXT_RAY_QUERY) --------------------------------------

#if CRGPU_EXT_RAY_QUERY


static crgpu_acceleration_structure_geometry rq_triangles(crgpu_buffer vertices) {
	crgpu_acceleration_structure_geometry g;
	memset(&g, 0, sizeof(g));
	g.kind        = CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES;
	g.flags       = CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE;
	g.data        = vertices;
	g.data_stride = 12;
	g.data_count  = 3;
	return g;
}

static crgpu_acceleration_structure_geometry rq_boxes(crgpu_buffer boxes) {
	crgpu_acceleration_structure_geometry g;
	memset(&g, 0, sizeof(g));
	g.kind        = CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_AABBS;
	g.data        = boxes;
	g.data_stride = 24;
	g.data_count  = 1;
	return g;
}

static crgpu_acceleration_structure_inputs rq_bottom_inputs(const crgpu_acceleration_structure_geometry *geometry,
                                                              CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS flags) {
	crgpu_acceleration_structure_inputs inputs;
	memset(&inputs, 0, sizeof(inputs));
	inputs.base.type      = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_INPUTS;
	inputs.level          = CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM;
	inputs.flags          = flags;
	inputs.geometries     = geometry;
	inputs.geometry_count = 1;
	return inputs;
}

static crgpu_acceleration_structure_inputs rq_top_inputs(crgpu_buffer instances, uint64_t offset, uint32_t count,
                                                           const crgpu_acceleration_structure *bottoms, uint32_t bottom_count,
                                                           CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS flags) {
	crgpu_acceleration_structure_inputs inputs;
	memset(&inputs, 0, sizeof(inputs));
	inputs.base.type          = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_INPUTS;
	inputs.level              = CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP;
	inputs.flags              = flags;
	inputs.instances          = instances;
	inputs.instance_offset    = offset;
	inputs.instance_count     = count;
	inputs.bottom_levels      = bottoms;
	inputs.bottom_level_count = bottom_count;
	return inputs;
}

static crgpu_acceleration_structure_desc rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL level, uint64_t size, uint32_t max_bottom_levels,
                                                   bool allow_compaction, const char *name) {
	crgpu_acceleration_structure_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type         = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_DESC;
	desc.level             = level;
	desc.size              = size;
	desc.max_bottom_levels = max_bottom_levels;
	desc.allow_compaction  = allow_compaction;
	desc.debug_name        = name;
	return desc;
}

static crgpu_acceleration_structure_sizes rq_sizes_out(void) {
	crgpu_acceleration_structure_sizes sizes;
	memset(&sizes, 0, sizeof(sizes));
	sizes.base.type = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_SIZES;
	return sizes;
}

static crgpu_acceleration_structure_instance rq_instance(float x, float y, float z, uint32_t user_index, uint8_t mask, uint64_t reference) {
	crgpu_acceleration_structure_instance instance;
	memset(&instance, 0, sizeof(instance));
	instance.transform[0]           = 1.0f;
	instance.transform[3]           = x;
	instance.transform[5]           = 1.0f;
	instance.transform[7]           = y;
	instance.transform[10]          = 1.0f;
	instance.transform[11]          = z;
	instance.user_index             = user_index;
	instance.mask                   = mask;
	instance.bottom_level_reference = reference;
	return instance;
}

/* On a device created without CRGPU_FEATURE_RAY_QUERY: every call of the
 * extension refused with its result, a heap of acceleration structures and
 * a descriptor of one refused, and a buffer of build inputs made. On every
 * adapter, so the Iris Xe's refusals and a ray tracing GPU's are the same
 * test. */
static void test_ray_query_without_feature(crgpu_device device) {
	CHECK(!(crgpu_device_get_features(device) & CRGPU_FEATURE_RAY_QUERY));
	const float vertices[9]        = {0, 0, 0, 1, 0, 0, 0, 1, 0};
	crgpu_buffer input           = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT,
	                                             sizeof(vertices), vertices);
	crgpu_acceleration_structure_geometry geometry = rq_triangles(input);
	crgpu_acceleration_structure_inputs inputs     = rq_bottom_inputs(&geometry, 0);
	crgpu_acceleration_structure_sizes sizes       = rq_sizes_out();
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(device, &inputs, &sizes) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	crgpu_acceleration_structure_desc desc = rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, 4096, 0, false, "refused");
	crgpu_acceleration_structure structure = NULL;
	CHECK(crgpu_acceleration_structure_create(device, &desc, &structure) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	CHECK(structure == NULL);

	crgpu_heap_desc heap_desc;
	memset(&heap_desc, 0, sizeof(heap_desc));
	heap_desc.base.type      = CR_STRUCT_TYPE_GPU_HEAP_DESC;
	heap_desc.memory_kind    = CRGPU_MEMORY_KIND_DEVICE;
	heap_desc.resource_class = CRGPU_HEAP_RESOURCE_CLASS_ACCELERATION_STRUCTURES;
	heap_desc.size           = CRGPU_HEAP_SIZE_GRANULARITY;
	crgpu_heap heap        = NULL;
	CHECK(crgpu_heap_create(device, &heap_desc, &heap) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	CHECK(heap == NULL);
	// A heap of buffers: the feature is checked before the heap's class.
	heap_desc.resource_class = CRGPU_HEAP_RESOURCE_CLASS_BUFFERS;
	CHECK(crgpu_heap_create(device, &heap_desc, &heap) == CR_SUCCESS);
	if (heap)
		CHECK(crgpu_acceleration_structure_create_placed(heap, 0, &desc, &structure) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	crgpu_heap_destroy(heap);

	crgpu_acceleration_structure_instance_layout layout;
	CHECK(crgpu_device_get_acceleration_structure_instance_layout(device, &layout) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	const crgpu_acceleration_structure_instance instance = rq_instance(0, 0, 0, 1, 0xFF, 0);
	uint8_t bytes[72];
	CHECK(crgpu_device_write_acceleration_structure_instances(device, &instance, 1, bytes) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	CHECK(crgpu_acceleration_structure_get_reference(NULL, NULL) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	crgpu_acceleration_structure_destroy(NULL);

	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type            = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                 = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	if (cmd) {
		crgpu_command_list_begin(cmd);
		crgpu_acceleration_structure_build build;
		memset(&build, 0, sizeof(build));
		build.base.type = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BUILD;
		build.mode      = CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD;
		build.inputs    = &inputs;
		CHECK(crgpu_command_list_build_acceleration_structures(NULL, &build, 1) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
		CHECK(crgpu_command_list_build_acceleration_structures(cmd, &build, 1) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
		CHECK(crgpu_command_list_copy_acceleration_structure(cmd, NULL, NULL, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE) ==
		      CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
		CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(cmd, NULL, 0, NULL, 0) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
		crgpu_command_list_acceleration_structure_barrier(cmd, NULL, 0);
		crgpu_command_list_end(cmd);
	}
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);

	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
	layout_desc.bindings[0].count           = 1;
	layout_desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	layout_desc.binding_count               = 1;
	crgpu_descriptor_set_layout set_layout = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &set_layout) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
	pool_desc.pool_sizes[0].count           = 1;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED);
	// A type that is none, the same refusal on every backend.
	layout_desc.bindings[0].descriptor_type = 99;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, &set_layout) == CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE);
	pool_desc.pool_sizes[0].descriptor_type = 99;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE);
	crgpu_buffer_destroy(input);
	printf("crgpu_objects_test: ray queries: every call refused on a device without CRGPU_FEATURE_RAY_QUERY\n");
}

// The grid rq_trace.slang traces: RQ_W x RQ_H rays along +z from z = -1,
// RQ_STEP apart, the first at (RQ_X0 + RQ_STEP / 2, RQ_Y0 + RQ_STEP / 2),
// off every edge of the scene by more than RQ_EDGE.
#define RQ_W 16u
#define RQ_H 8u
#define RQ_STEP 0.25f
#define RQ_X0 0.03f
#define RQ_Y0 0.01f
#define RQ_EDGE 0.01f
#define RQ_TRIANGLE_ID 7u
#define RQ_BOX_ID 11u

/* rq_trace.slang's RqHit, as it stores it. */
typedef struct rq_hit {
	float t;
	uint32_t instance_index;
	uint32_t instance_id;
	uint32_t geometry_index;
	uint32_t primitive_index;
	uint32_t kind;
	float barycentrics[2];
} rq_hit;

/* rq_trace.slang's RqParams. */
typedef struct rq_trace_params {
	float origin[4];
	float step_and_tmax[4];
	uint32_t width;
	uint32_t height;
	uint32_t cull_mask;
	uint32_t ray_flags;
} rq_trace_params;

/* The hit rq_trace makes at pixel (x, y) of a scene of instance 0 (the
 * triangle (0,0,0) (1,0,0) (0,1,0), moved by [triangle]) and instance 1 (the
 * sphere in the box [0,1]^3, moved by [box]), seen through [mask]. *skip is
 * set where the ray passes within RQ_EDGE of an edge. */
static rq_hit rq_expected(uint32_t x, uint32_t y, const float triangle[3], const float box[3], uint32_t mask, bool *skip) {
	const float px = RQ_X0 + ((float)x + 0.5f) * RQ_STEP;
	const float py = RQ_Y0 + ((float)y + 0.5f) * RQ_STEP;
	rq_hit hit;
	memset(&hit, 0, sizeof(hit));
	hit.t = -1.0f;
	*skip = false;
	if (mask & 0x01u) {
		const float u = px - triangle[0], v = py - triangle[1];
		const float edge = fminf(fminf(fabsf(u), fabsf(v)), fabsf(u + v - 1.0f));
		if (edge < RQ_EDGE)
			*skip = true;
		if (u > 0.0f && v > 0.0f && u + v < 1.0f) {
			hit.t               = triangle[2] + 1.0f;
			hit.instance_index  = 0;
			hit.instance_id     = RQ_TRIANGLE_ID;
			hit.kind            = 1;
			hit.barycentrics[0] = u;
			hit.barycentrics[1] = v;
		}
	}
	if (mask & 0x02u) {
		const float dx = px - (box[0] + 0.5f), dy = py - (box[1] + 0.5f);
		const float d2 = dx * dx + dy * dy;
		if (fabsf(sqrtf(d2) - 0.5f) < RQ_EDGE)
			*skip = true;
		if (d2 < 0.25f) {
			const float t = box[2] + 0.5f - sqrtf(0.25f - d2) + 1.0f;
			if (hit.kind == 0 || t < hit.t) {
				memset(&hit, 0, sizeof(hit));
				hit.t              = t;
				hit.instance_index = 1;
				hit.instance_id    = RQ_BOX_ID;
				hit.kind           = 2;
			}
		}
	}
	return hit;
}

/* Every ray's hit against rq_expected; returns how many differ. */
static uint32_t rq_check_hits(const rq_hit *hits, const float triangle[3], const float box[3], uint32_t mask, uint32_t *out_hit_count) {
	uint32_t wrong = 0, hit_count = 0;
	for (uint32_t y = 0; y < RQ_H; ++y)
		for (uint32_t x = 0; x < RQ_W; ++x) {
			bool skip         = false;
			const rq_hit want = rq_expected(x, y, triangle, box, mask, &skip);
			const rq_hit *got = &hits[y * RQ_W + x];
			if (got->kind != 0)
				++hit_count;
			if (skip)
				continue;
			bool same = got->kind == want.kind;
			if (same && want.kind != 0) {
				same = fabsf(got->t - want.t) < 1e-3f && got->instance_index == want.instance_index && got->instance_id == want.instance_id &&
				       got->geometry_index == 0 && got->primitive_index == 0;
				if (want.kind == 1)
					same = same && fabsf(got->barycentrics[0] - want.barycentrics[0]) < 1e-3f &&
					       fabsf(got->barycentrics[1] - want.barycentrics[1]) < 1e-3f;
			}
			if (!same) {
				if (wrong < 4)
					fprintf(stderr, "  ray (%u, %u): kind %u t %f instance %u id %u, expected kind %u t %f instance %u id %u\n", x, y, got->kind,
					        got->t, got->instance_index, got->instance_id, want.kind, want.t, want.instance_index, want.instance_id);
				++wrong;
			}
		}
	*out_hit_count = hit_count;
	return wrong;
}

/* What the ray query tests share on one device. */
typedef struct rq_run {
	crgpu_device device;
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
	CRGPU_RAY_QUERY_LIMITS limits;
	crgpu_acceleration_structure_instance_layout layout;
	// UPLOAD, build inputs: the triangle's vertices, the box, the
	// instances (written by the CPU call).
	crgpu_buffer vertices, boxes, instances;
	// DEVICE, storage: every build's scratch, each at its own offset.
	crgpu_buffer scratch;
	uint64_t scratch_bottom[2], scratch_top, scratch_update;
	// The hits, and their copy for the CPU.
	crgpu_buffer hits, hits_readback;
	crgpu_acceleration_structure triangle, box, top;
	crgpu_acceleration_structure_sizes triangle_sizes, box_sizes, top_sizes;
	crgpu_shader_module trace_module;
	crgpu_descriptor_set_layout set_layout;
	crgpu_descriptor_pool pool;
	crgpu_descriptor_set set;
	crgpu_compute_pipeline trace;
} rq_run;

static uint64_t rq_align(uint64_t value, uint64_t alignment) {
	return (value + alignment - 1) / alignment * alignment;
}

static crgpu_buffer_barrier rq_buffer_barrier(crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier b;
	memset(&b, 0, sizeof(b));
	b.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	b.buffer       = buffer;
	b.state_before = before;
	b.state_after  = after;
	return b;
}

static void rq_barrier(crgpu_command_list cmd, crgpu_acceleration_structure structure, CRGPU_ACCELERATION_STRUCTURE_ACCESS before,
                       CRGPU_ACCELERATION_STRUCTURE_ACCESS after) {
	crgpu_acceleration_structure_barrier b;
	memset(&b, 0, sizeof(b));
	b.base.type     = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BARRIER;
	b.structure     = structure;
	b.access_before = before;
	b.access_after  = after;
	crgpu_command_list_acceleration_structure_barrier(cmd, &b, 1);
}

static crgpu_acceleration_structure_build rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE mode, const crgpu_acceleration_structure_inputs *inputs,
                                                     crgpu_acceleration_structure source, crgpu_acceleration_structure destination,
                                                     crgpu_buffer scratch, uint64_t scratch_offset) {
	crgpu_acceleration_structure_build build;
	memset(&build, 0, sizeof(build));
	build.base.type      = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BUILD;
	build.mode           = mode;
	build.inputs         = inputs;
	build.source         = source;
	build.destination    = destination;
	build.scratch        = scratch;
	build.scratch_offset = scratch_offset;
	return build;
}

/* Binds rq_trace, its set and [mask]'s push constants, and dispatches it:
 * the hits written into the set's buffer, in UNORDERED_ACCESS. */
static void rq_dispatch_trace(rq_run *r, crgpu_command_list cmd, uint32_t mask) {
	crgpu_command_list_bind_compute_pipeline(cmd, r->trace);
	crgpu_command_list_bind_compute_descriptor_sets(cmd, r->trace, 0, &r->set, 1);
	rq_trace_params params;
	memset(&params, 0, sizeof(params));
	params.origin[0]        = RQ_X0;
	params.origin[1]        = RQ_Y0;
	params.origin[2]        = -1.0f;
	params.origin[3]        = 0.0f;
	params.step_and_tmax[0] = RQ_STEP;
	params.step_and_tmax[1] = RQ_STEP;
	params.step_and_tmax[2] = 100.0f;
	params.width            = RQ_W;
	params.height           = RQ_H;
	params.cull_mask        = mask;
	params.ray_flags        = 0;
	crgpu_command_list_push_compute_constants(cmd, r->trace, 0, sizeof(params), &params);
	crgpu_command_list_dispatch(cmd, (RQ_W + 7) / 8, (RQ_H + 7) / 8, 1);
}

/* Records rq_trace over [r]'s set (its top level, the hits) with [mask],
 * and the hits' copy for the CPU. The top level has had its barrier to
 * TRACE. Binds everything it uses, as it must after a build
 * (crgpu_command_list_build_acceleration_structures()). */
static void rq_record_trace(rq_run *r, crgpu_command_list cmd, uint32_t mask) {
	crgpu_buffer_barrier b = rq_buffer_barrier(r->hits, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_pipeline_barrier(cmd, &b, 1, NULL, 0);
	rq_dispatch_trace(r, cmd, mask);
	b = rq_buffer_barrier(r->hits, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_pipeline_barrier(cmd, &b, 1, NULL, 0);
	crgpu_command_list_copy_buffer(cmd, r->hits, r->hits_readback, 0, 0, sizeof(rq_hit) * RQ_W * RQ_H);
}

static void rq_submit(rq_run *r) {
	crgpu_command_list_end(r->cmd);
	CHECK(crgpu_command_queue_submit_lists(r->queue, &r->cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(r->queue);
}

static void rq_begin(rq_run *r) {
	CHECK(crgpu_command_allocator_reset(r->allocator) == CR_SUCCESS);
	crgpu_command_list_begin(r->cmd);
}

/* The hits read back, checked against the scene with the triangle at
 * [triangle] and the box at [box], through [mask]. */
static void rq_check(rq_run *r, const float triangle[3], const float box[3], uint32_t mask, const char *what) {
	void *mapped        = NULL;
	const uint64_t size = sizeof(rq_hit) * RQ_W * RQ_H;
	CHECK(crgpu_buffer_map(r->hits_readback, 0, size, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	CHECK(crgpu_buffer_invalidate(r->hits_readback, 0, size) == CR_SUCCESS);
	uint32_t hit_count   = 0;
	const uint32_t wrong = rq_check_hits((const rq_hit *)mapped, triangle, box, mask, &hit_count);
	crgpu_buffer_unmap(r->hits_readback);
	CHECK(wrong == 0);
	CHECK(hit_count > 0 || mask == 0);
	printf("crgpu_objects_test: ray queries: %s: %u rays, %u hits, %u wrong\n", what, RQ_W * RQ_H, hit_count, wrong);
}

/* Writes [count] instances through the CPU call into [r]'s mapped
 * instance buffer at [offset]. */
static void rq_write_instances(rq_run *r, const crgpu_acceleration_structure_instance *instances, uint32_t count, uint64_t offset) {
	void *mapped        = NULL;
	const uint64_t size = (uint64_t)r->layout.size * count;
	CHECK(crgpu_buffer_map(r->instances, offset, size, &mapped) == CR_SUCCESS);
	if (!mapped)
		return;
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, instances, count, mapped) == CR_SUCCESS);
	CHECK(crgpu_buffer_flush(r->instances, offset, size) == CR_SUCCESS);
	crgpu_buffer_unmap(r->instances);
}

/* The write call: its refusals in order, and the bytes it writes in the
 * device's layout, checked against the layout crgpu.h states. */
static void rq_test_write_instances(rq_run *r) {
	crgpu_acceleration_structure_instance instances[2];
	instances[0]              = rq_instance(1.5f, -2.0f, 3.25f, 0x123456u, 0xA5, UINT64_C(0x1122334455667788));
	instances[0].transform[1] = 0.5f;
	instances[0].transform[4] = -0.5f;
	instances[0].table_offset = 0x654321u;
	instances[0].flags        = CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_OPAQUE | CRGPU_ACCELERATION_STRUCTURE_INSTANCE_DISABLE_TRIANGLE_CULLING;
	instances[1]              = rq_instance(0, 0, 0, 0, 0xFF, 0);
	uint8_t bytes[2 * 72];
	memset(bytes, 0xCD, sizeof(bytes));
	CHECK(crgpu_device_write_acceleration_structure_instances(NULL, instances, 2, bytes) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, NULL, 2, bytes) == CR_RESULT_NULL_DESC);
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, instances, 0, bytes) == CR_RESULT_ZERO_SIZE);
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, instances, 2, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	crgpu_acceleration_structure_instance bad[2] = {instances[0], instances[1]};
	bad[1].user_index                              = 1u << 24;
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, bad, 2, bytes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	bad[1]              = instances[1];
	bad[1].table_offset = 1u << 24;
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, bad, 2, bytes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	bad[1]       = instances[1];
	bad[1].flags = 1u << 4;
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, bad, 2, bytes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	bad[1].flags = CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_OPAQUE | CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_NON_OPAQUE;
	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, bad, 2, bytes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	// Nothing written by a refusal, the first instance's bytes included.
	bool untouched = true;
	for (size_t i = 0; i < sizeof(bytes); ++i)
		untouched = untouched && bytes[i] == 0xCD;
	CHECK(untouched);

	CHECK(crgpu_device_write_acceleration_structure_instances(r->device, instances, 2, bytes) == CR_SUCCESS);
	const crgpu_acceleration_structure_instance *in = &instances[0];
	uint32_t words[18];
	memcpy(words, bytes, sizeof(words));
	uint64_t reference = 0;
	bool right         = true;
	if (r->layout.kind == CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_ROW_MAJOR_64) {
		right = right && memcmp(bytes, in->transform, 48) == 0;
		right = right && words[12] == (0x123456u | (0xA5u << 24));
		right = right && words[13] == (0x654321u | ((uint32_t)in->flags << 24));
		memcpy(&reference, bytes + 56, 8);
	} else {
		for (uint32_t c = 0; c < 4; ++c)
			for (uint32_t row = 0; row < 3; ++row) {
				float f = 0.0f;
				memcpy(&f, bytes + (c * 3 + row) * 4, 4);
				right = right && f == in->transform[row * 4 + c];
			}
		right = right && words[12] == in->flags && words[13] == 0xA5u && words[14] == 0x654321u && words[15] == 0x123456u;
		memcpy(&reference, bytes + 64, 8);
	}
	right = right && reference == UINT64_C(0x1122334455667788);
	CHECK(right);
	printf("crgpu_objects_test: ray queries: instances written in layout %u (%u bytes, aligned %u): %s\n", r->layout.kind, r->layout.size,
	       r->layout.alignment, right ? "as the layout states" : "WRONG");
}

/* The size query's refusals, in its order. */
static void rq_test_size_refusals(rq_run *r) {
	crgpu_acceleration_structure_geometry geometry = rq_triangles(r->vertices);
	crgpu_acceleration_structure_inputs inputs     = rq_bottom_inputs(&geometry, 0);
	crgpu_acceleration_structure_sizes sizes       = rq_sizes_out();
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(NULL, &inputs, &sizes) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, NULL, &sizes) == CR_RESULT_NULL_DESC);
	inputs.base.type = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_STRUCT_WRONG_TYPE);
	inputs.base.type = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_INPUTS;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	sizes.base.type = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_INPUTS;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_STRUCT_WRONG_TYPE);
	sizes = rq_sizes_out();
	// The inputs, field by field.
	inputs.level = CRGPU_ACCELERATION_STRUCTURE_LEVEL_NONE;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	inputs.level = CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM;
	inputs.flags = CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_TRACE | CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	inputs.flags = 1u << 7;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	inputs.flags          = 0;
	inputs.instance_count = 1;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	inputs.instance_count = 0;
	inputs.geometries     = NULL;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_NULL_DESC);
	inputs.geometries     = &geometry;
	inputs.geometry_count = 0;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_ZERO_SIZE);
	inputs.geometry_count = 1;
	geometry.kind         = CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_NONE;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	geometry       = rq_triangles(r->vertices);
	geometry.flags = 1u << 5;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	geometry      = rq_triangles(NULL);
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_INVALID_BUFFER);
	geometry      = rq_triangles(r->scratch);
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
	geometry             = rq_triangles(r->vertices);
	geometry.data_offset = 2;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT);
	geometry.data_offset = 0;
	geometry.data_stride = 8;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT);
	geometry.data_stride = 12;
	geometry.data_count  = 0;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_ZERO_SIZE);
	geometry.data_count = 6;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE);
	geometry.data_count   = 3;
	geometry.index_format = CRGPU_FORMAT_R8_UINT;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	geometry.index_format = CRGPU_FORMAT_UNKNOWN;
	geometry.indices      = r->vertices;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	geometry.index_format = CRGPU_FORMAT_R32_UINT;
	geometry.indices      = NULL;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_INVALID_BUFFER);
	geometry.indices      = r->vertices;
	geometry.index_offset = 2;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT);
	geometry.index_offset = 0;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_ZERO_SIZE);
	geometry.index_count = 2;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	geometry.index_count = 12;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE);
	geometry            = rq_triangles(r->vertices);
	geometry.data_count = 2;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	// AABBs: their own alignment and stride.
	geometry             = rq_boxes(r->boxes);
	geometry.data_stride = 16;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT);
	geometry.data_stride  = 24;
	geometry.index_format = CRGPU_FORMAT_R16_UINT;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	// Two geometries of two kinds.
	crgpu_acceleration_structure_geometry mixed[2] = {rq_triangles(r->vertices), rq_boxes(r->boxes)};
	inputs.geometries                                = mixed;
	inputs.geometry_count                            = 2;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	inputs.geometry_count = (uint32_t)(r->limits.max_geometries > UINT32_MAX ? UINT32_MAX : r->limits.max_geometries + 1);
	if (r->limits.max_geometries < UINT32_MAX)
		CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT);

	// A top level.
	inputs = rq_top_inputs(r->instances, 0, 2, NULL, 0, 0);
	inputs.geometry_count = 1;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_DESC_INVALID_PARAMETERS);
	inputs.geometry_count = 0;
	inputs.instances      = NULL;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_INVALID_BUFFER);
	inputs.instances = r->scratch;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
	inputs.instances       = r->instances;
	inputs.instance_offset = r->layout.alignment / 2;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT);
	inputs.instance_offset = 0;
	if (r->limits.max_instances < UINT32_MAX) {
		inputs.instance_count = (uint32_t)r->limits.max_instances + 1;
		CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT);
	}
	inputs.instance_count = 100;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE);
	inputs.instance_count     = 2;
	inputs.bottom_level_count = 1;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_NULL_DESC);
	crgpu_acceleration_structure none = NULL;
	inputs.bottom_levels                = &none;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	// Nothing was written by a refusal.
	CHECK(sizes.storage_size == 0 && sizes.build_scratch_size == 0);
}

/* The create calls' refusals, in order. */
static void rq_test_create_refusals(rq_run *r) {
	crgpu_acceleration_structure_desc desc = rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, 4096, 0, false, NULL);
	crgpu_acceleration_structure structure = NULL;
	CHECK(crgpu_acceleration_structure_create(NULL, &desc, &structure) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_acceleration_structure_create(r->device, NULL, &structure) == CR_RESULT_NULL_DESC);
	desc.base.type = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	CHECK(crgpu_acceleration_structure_create(r->device, &desc, &structure) == CR_RESULT_STRUCT_WRONG_TYPE);
	desc.base.type = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_DESC;
	CHECK(crgpu_acceleration_structure_create(r->device, &desc, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	desc.level = CRGPU_ACCELERATION_STRUCTURE_LEVEL_NONE;
	CHECK(crgpu_acceleration_structure_create(r->device, &desc, &structure) == CR_RESULT_DESC_INVALID_PARAMETERS);
	desc.level             = CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM;
	desc.max_bottom_levels = 1;
	CHECK(crgpu_acceleration_structure_create(r->device, &desc, &structure) == CR_RESULT_DESC_INVALID_PARAMETERS);
	desc.max_bottom_levels = 0;
	desc.size              = 0;
	CHECK(crgpu_acceleration_structure_create(r->device, &desc, &structure) == CR_RESULT_ZERO_SIZE);
	CHECK(structure == NULL);

	// Placed: in a heap of acceleration structures, at the device's
	// alignment, inside the heap.
	crgpu_heap_desc heap_desc;
	memset(&heap_desc, 0, sizeof(heap_desc));
	heap_desc.base.type      = CR_STRUCT_TYPE_GPU_HEAP_DESC;
	heap_desc.memory_kind    = CRGPU_MEMORY_KIND_UPLOAD;
	heap_desc.resource_class = CRGPU_HEAP_RESOURCE_CLASS_ACCELERATION_STRUCTURES;
	heap_desc.size           = CRGPU_HEAP_SIZE_GRANULARITY * 4;
	heap_desc.debug_name     = "rq heap";
	crgpu_heap heap        = NULL;
	CHECK(crgpu_heap_create(r->device, &heap_desc, &heap) == CR_RESULT_GPU_INVALID_MEMORY_KIND);
	heap_desc.memory_kind = CRGPU_MEMORY_KIND_DEVICE;
	CHECK(crgpu_heap_create(r->device, &heap_desc, &heap) == CR_SUCCESS);
	heap_desc.resource_class = CRGPU_HEAP_RESOURCE_CLASS_BUFFERS;
	crgpu_heap buffers     = NULL;
	CHECK(crgpu_heap_create(r->device, &heap_desc, &buffers) == CR_SUCCESS);
	desc                         = rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, r->triangle_sizes.storage_size, 0, false, "placed");
	const uint64_t alignment     = r->limits.placement_alignment;
	if (heap && buffers) {
		CHECK(crgpu_acceleration_structure_create_placed(NULL, 0, &desc, &structure) == CR_RESULT_GPU_INVALID_HEAP);
		CHECK(crgpu_acceleration_structure_create_placed(heap, 0, NULL, &structure) == CR_RESULT_NULL_DESC);
		CHECK(crgpu_acceleration_structure_create_placed(heap, 0, &desc, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
		CHECK(crgpu_acceleration_structure_create_placed(buffers, 0, &desc, &structure) == CR_RESULT_GPU_HEAP_MISMATCH);
		CHECK(crgpu_acceleration_structure_create_placed(heap, alignment / 2, &desc, &structure) == CR_RESULT_GPU_PLACEMENT_MISALIGNED);
		CHECK(crgpu_acceleration_structure_create_placed(heap, heap_desc.size, &desc, &structure) == CR_RESULT_GPU_PLACEMENT_OUT_OF_RANGE);
		CHECK(structure == NULL);
		CHECK(crgpu_acceleration_structure_create_placed(heap, alignment, &desc, &structure) == CR_SUCCESS);
		if (structure) {
			// A build into the placed structure, submitted.
			crgpu_acceleration_structure_geometry geometry = rq_triangles(r->vertices);
			crgpu_acceleration_structure_inputs inputs     = rq_bottom_inputs(&geometry, CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_TRACE |
			                                                                                   CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_COMPACTION);
			crgpu_acceleration_structure_build build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &inputs, NULL, structure,
			                                                      r->scratch, r->scratch_bottom[0]);
			rq_begin(r);
			crgpu_buffer_barrier b = rq_buffer_barrier(r->scratch, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
			crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
			rq_barrier(r->cmd, structure, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
			CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);
			rq_submit(r);
			crgpu_acceleration_structure_destroy(structure);
		}
		printf("crgpu_objects_test: ray queries: a bottom level placed at %llu of a heap of acceleration structures, built\n",
		       (unsigned long long)alignment);
	}
	crgpu_heap_destroy(buffers);
	crgpu_heap_destroy(heap);
}

/* The build call's refusals, in order: recorded into an open list, which is
 * then ended unsubmitted (nothing was recorded). */
static void rq_test_build_refusals(rq_run *r, const crgpu_acceleration_structure_inputs *triangle_inputs,
                                   const crgpu_acceleration_structure_inputs *top_inputs) {
	rq_begin(r);
	crgpu_acceleration_structure_build build =
	    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, triangle_inputs, NULL, r->triangle, r->scratch, r->scratch_bottom[0]);
	CHECK(crgpu_command_list_build_acceleration_structures(NULL, &build, 1) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, NULL, 1) == CR_RESULT_NULL_DESC);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 0) == CR_RESULT_ZERO_SIZE);
	crgpu_acceleration_structure_build bad = build;
	bad.base.type                            = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_STRUCT_WRONG_TYPE);
	bad      = build;
	bad.mode = 0;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_DESC_INVALID_PARAMETERS);
	bad        = build;
	bad.inputs = NULL;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_NULL_DESC);
	bad        = build;
	bad.source = r->box;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_DESC_INVALID_PARAMETERS);
	bad      = build;
	bad.mode = CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	bad.source = r->top;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	bad.source = r->triangle;
	// Never built yet.
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
	bad             = build;
	bad.destination = NULL;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	bad.destination = r->top;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	// A bottom level too small for the triangle: the box's, if it is.
	if (r->box_sizes.storage_size < r->triangle_sizes.storage_size) {
		bad.destination = r->box;
		CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_TOO_SMALL);
	}
	bad         = build;
	bad.scratch = NULL;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_INVALID_BUFFER);
	bad.scratch = r->vertices;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
	bad.scratch = r->scratch;
	if (r->limits.scratch_offset_alignment > 1) {
		bad.scratch_offset = r->limits.scratch_offset_alignment / 2;
		CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT);
	}
	crgpu_buffer_desc scratch_desc;
	CHECK(crgpu_buffer_get_desc(r->scratch, &scratch_desc) == CR_SUCCESS);
	bad.scratch_offset = rq_align(scratch_desc.size, r->limits.scratch_offset_alignment);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_SCRATCH_TOO_SMALL);
	// A top level naming more bottom levels than its destination holds.
	crgpu_acceleration_structure three[3]       = {r->triangle, r->box, r->triangle};
	crgpu_acceleration_structure_inputs too_many = *top_inputs;
	too_many.bottom_levels                         = three;
	too_many.bottom_level_count                    = 3;
	bad = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &too_many, NULL, r->top, r->scratch, r->scratch_top);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &bad, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT);
	// The second of two builds refused: neither is recorded, the first's
	// destination keeps having no build.
	crgpu_acceleration_structure_build two[2] = {build, build};
	two[1].mode                                 = 0;
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, two, 2) == CR_RESULT_DESC_INVALID_PARAMETERS);
	crgpu_command_list_end(r->cmd);
	// Copies and size writes of structures never built.
	rq_begin(r);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, r->triangle, r->box, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE) ==
	      CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->triangle, 1, r->scratch, 0) ==
	      CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMPACTION_REFUSED);
	crgpu_command_list_end(r->cmd);
}

/* A compute pipeline of [module] over a set layout of [binding_count]
 * bindings 0..n-1 of [types], with [push_bytes] of push constants. */
static crgpu_compute_pipeline rq_compute_pipeline(crgpu_device device, crgpu_shader_module module, const CRGPU_DESCRIPTOR_TYPE *types,
                                                    uint32_t binding_count, uint32_t push_bytes, crgpu_descriptor_set_layout *out_layout) {
	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	for (uint32_t i = 0; i < binding_count; ++i) {
		layout_desc.bindings[i].binding         = i;
		layout_desc.bindings[i].descriptor_type = types[i];
		layout_desc.bindings[i].count           = 1;
		layout_desc.bindings[i].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	}
	layout_desc.binding_count = binding_count;
	*out_layout               = NULL;
	CHECK(crgpu_descriptor_set_layout_create(device, &layout_desc, out_layout) == CR_SUCCESS);
	crgpu_compute_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                           = CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC;
	desc.compute_module                      = module;
	desc.descriptor_set_layouts[0]           = *out_layout;
	desc.descriptor_set_layout_count         = 1;
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_COMPUTE;
	desc.push_constant_ranges[0].size        = push_bytes;
	desc.push_constant_range_count           = 1;
	crgpu_compute_pipeline pipeline        = NULL;
	if (module && *out_layout)
		CHECK(crgpu_compute_pipeline_create(device, &desc, &pipeline) == CR_SUCCESS);
	return pipeline;
}

/* Points [r]'s set at [top] and the hits. */
static void rq_write_set(rq_run *r, crgpu_acceleration_structure top) {
	crgpu_write_descriptor_set writes[2];
	memset(writes, 0, sizeof(writes));
	writes[0].base.type               = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
	writes[0].dst_set                 = r->set;
	writes[0].dst_binding             = 0;
	writes[0].descriptor_count        = 1;
	writes[0].descriptor_type         = CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
	writes[0].acceleration_structures = &top;
	const crgpu_descriptor_buffer_info hits = {r->hits, 0, sizeof(rq_hit) * RQ_W * RQ_H};
	writes[1].base.type                       = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
	writes[1].dst_set                         = r->set;
	writes[1].dst_binding                     = 1;
	writes[1].descriptor_count                = 1;
	writes[1].descriptor_type                 = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	writes[1].buffer_info                     = &hits;
	crgpu_device_update_descriptor_sets(r->device, writes, 2);
}

/* The compacted triangle: its size written and read back, a structure of
 * that size made, the copy, and the top level rebuilt over it; the same
 * hits. Returns the compacted structure, which [r]'s top level now names. */
static crgpu_acceleration_structure rq_test_compaction(rq_run *r, crgpu_acceleration_structure_inputs *top_inputs,
                                                         crgpu_acceleration_structure *bottoms, uint64_t box_reference,
                                                         const float triangle_at[3], const float box_at[3]) {
	crgpu_buffer sizes = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE,
	                                   CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_DST | CRGPU_BUFFER_USAGE_TRANSFER_SRC, 64, NULL);
	crgpu_buffer readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, 64, NULL);
	if (!sizes || !readback) {
		crgpu_buffer_destroy(sizes);
		crgpu_buffer_destroy(readback);
		return NULL;
	}
	rq_begin(r);
	// Refusals first, in order, then the write.
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(NULL, &r->triangle, 1, sizes, 0) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, NULL, 1, sizes, 0) == CR_RESULT_NULL_DESC);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->triangle, 0, sizes, 0) == CR_RESULT_ZERO_SIZE);
	crgpu_acceleration_structure none = NULL;
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &none, 1, sizes, 0) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->box, 1, sizes, 0) ==
	      CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMPACTION_REFUSED);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->triangle, 1, NULL, 0) == CR_RESULT_GPU_INVALID_BUFFER);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->triangle, 1, readback, 0) == CR_RESULT_GPU_INVALID_BUFFER_USAGE);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->triangle, 1, sizes, 4) ==
	      CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->triangle, 1, sizes, 64) ==
	      CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE);
	rq_barrier(r->cmd, r->triangle, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
	crgpu_buffer_barrier b = rq_buffer_barrier(sizes, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, &r->triangle, 1, sizes, 8) == CR_SUCCESS);
	b = rq_buffer_barrier(sizes, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	crgpu_command_list_copy_buffer(r->cmd, sizes, readback, 8, 0, 8);
	rq_submit(r);
	uint64_t compacted = 0;
	void *mapped       = NULL;
	CHECK(crgpu_buffer_map(readback, 0, 8, &mapped) == CR_SUCCESS);
	if (mapped) {
		CHECK(crgpu_buffer_invalidate(readback, 0, 8) == CR_SUCCESS);
		memcpy(&compacted, mapped, 8);
		crgpu_buffer_unmap(readback);
	}
	crgpu_buffer_destroy(readback);
	crgpu_buffer_destroy(sizes);
	CHECK(compacted > 0 && compacted <= r->triangle_sizes.storage_size);
	printf("crgpu_objects_test: ray queries: the triangle's bottom level is %llu bytes, %llu compacted\n",
	       (unsigned long long)r->triangle_sizes.storage_size, (unsigned long long)compacted);
	if (compacted == 0)
		return NULL;

	crgpu_acceleration_structure_desc desc = rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, compacted, 0, false, "compacted triangle");
	crgpu_acceleration_structure compact    = NULL;
	CHECK(crgpu_acceleration_structure_create(r->device, &desc, &compact) == CR_SUCCESS);
	if (!compact)
		return NULL;
	uint64_t reference = 0;
	CHECK(crgpu_acceleration_structure_get_reference(compact, &reference) == CR_SUCCESS);
	const crgpu_acceleration_structure_instance instances[2] = {
	    rq_instance(triangle_at[0], triangle_at[1], triangle_at[2], RQ_TRIANGLE_ID, 0x01, reference),
	    rq_instance(box_at[0], box_at[1], box_at[2], RQ_BOX_ID, 0x02, box_reference)};
	rq_write_instances(r, instances, 2, 0);
	bottoms[0] = compact;

	rq_begin(r);
	CHECK(crgpu_command_list_copy_acceleration_structure(NULL, r->triangle, compact, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT) ==
	      CR_RESULT_GPU_INVALID_COMMAND_LIST);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, NULL, compact, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT) ==
	      CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, r->triangle, r->triangle, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT) ==
	      CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, r->triangle, r->top, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT) ==
	      CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, r->triangle, compact, 0) == CR_RESULT_DESC_INVALID_PARAMETERS);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, r->box, compact, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT) ==
	      CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMPACTION_REFUSED);
	if (compacted < r->triangle_sizes.storage_size)
		CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, r->triangle, compact, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE) ==
		      CR_RESULT_GPU_ACCELERATION_STRUCTURE_TOO_SMALL);
	rq_barrier(r->cmd, r->triangle, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
	rq_barrier(r->cmd, compact, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, r->triangle, compact, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT) == CR_SUCCESS);
	rq_barrier(r->cmd, compact, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
	rq_barrier(r->cmd, r->box, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
	b = rq_buffer_barrier(r->scratch, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
	crgpu_acceleration_structure_build build =
	    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, top_inputs, NULL, r->top, r->scratch, r->scratch_top);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);
	rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
	rq_record_trace(r, r->cmd, 0xFF);
	rq_submit(r);
	rq_check(r, triangle_at, box_at, 0xFF, "over the compacted triangle");
	return compact;
}

/* The caller's GPU writer for the device's layout kind: the instances
 * written by a compute shader, compared byte for byte with the CPU call's,
 * then a top level built from them and traced. */
static void rq_test_gpu_writer(rq_run *r, const crgpu_acceleration_structure_inputs *top_inputs_cpu, const uint64_t references[2],
                               const float triangle_at[3], const float box_at[3]) {
	const crgpu_test_shader *shader = r->layout.kind == CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_COLUMN_MAJOR_72
	                                        ? &crgpu_test_rq_instances_col72
	                                        : &crgpu_test_rq_instances_row64;
	crgpu_shader_module module = make_module(r->device, shader, "rq instance writer");
	const CRGPU_DESCRIPTOR_TYPE types[2]  = {CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	crgpu_descriptor_set_layout layout = NULL;
	crgpu_compute_pipeline pipeline    = rq_compute_pipeline(r->device, module, types, 2, 8, &layout);

	// The writer's input: 20 words an instance.
	uint32_t words[2][20];
	memset(words, 0, sizeof(words));
	const crgpu_acceleration_structure_instance instances[2] = {
	    rq_instance(triangle_at[0], triangle_at[1], triangle_at[2], RQ_TRIANGLE_ID, 0x01, references[0]),
	    rq_instance(box_at[0], box_at[1], box_at[2], RQ_BOX_ID, 0x02, references[1])};
	for (uint32_t i = 0; i < 2; ++i) {
		memcpy(words[i], instances[i].transform, 48);
		words[i][12] = instances[i].user_index;
		words[i][13] = instances[i].mask;
		words[i][14] = instances[i].table_offset;
		words[i][15] = instances[i].flags;
		words[i][16] = (uint32_t)instances[i].bottom_level_reference;
		words[i][17] = (uint32_t)(instances[i].bottom_level_reference >> 32);
	}
	const uint64_t out_bytes = (uint64_t)r->layout.size * 2;
	crgpu_buffer upload    = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, sizeof(words), words);
	crgpu_buffer input     = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_DST,
	                                       sizeof(words), NULL);
	crgpu_buffer output = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE,
	                                    CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT | CRGPU_BUFFER_USAGE_TRANSFER_SRC,
	                                    out_bytes, NULL);
	crgpu_buffer readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, out_bytes, NULL);
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[0].count           = 2;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(r->device, &pool_desc, &pool) == CR_SUCCESS);
	crgpu_descriptor_set set = NULL;
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(r->device, &set_desc, &set) == CR_SUCCESS);
	}
	if (pipeline && set && upload && input && output && readback) {
		const crgpu_descriptor_buffer_info infos[2] = {{input, 0, sizeof(words)}, {output, 0, out_bytes}};
		crgpu_write_descriptor_set writes[2];
		memset(writes, 0, sizeof(writes));
		for (uint32_t i = 0; i < 2; ++i) {
			writes[i].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			writes[i].dst_set          = set;
			writes[i].dst_binding      = i;
			writes[i].descriptor_count = 1;
			writes[i].descriptor_type  = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			writes[i].buffer_info      = &infos[i];
		}
		crgpu_device_update_descriptor_sets(r->device, writes, 2);

		rq_begin(r);
		crgpu_buffer_barrier b[2] = {rq_buffer_barrier(input, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST),
		                               rq_buffer_barrier(output, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS)};
		crgpu_command_list_pipeline_barrier(r->cmd, b, 2, NULL, 0);
		crgpu_command_list_copy_buffer(r->cmd, upload, input, 0, 0, sizeof(words));
		b[0] = rq_buffer_barrier(input, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
		crgpu_command_list_pipeline_barrier(r->cmd, b, 1, NULL, 0);
		crgpu_command_list_bind_compute_pipeline(r->cmd, pipeline);
		crgpu_command_list_bind_compute_descriptor_sets(r->cmd, pipeline, 0, &set, 1);
		const uint32_t push[2] = {2, 0};
		crgpu_command_list_push_compute_constants(r->cmd, pipeline, 0, sizeof(push), push);
		crgpu_command_list_dispatch(r->cmd, 1, 1, 1);
		b[0] = rq_buffer_barrier(output, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_pipeline_barrier(r->cmd, b, 1, NULL, 0);
		crgpu_command_list_copy_buffer(r->cmd, output, readback, 0, 0, out_bytes);
		// The top level, built from what the GPU wrote.
		b[0] = rq_buffer_barrier(output, CRGPU_RESOURCE_STATE_COPY_SOURCE, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_BUILD_INPUT);
		b[1] = rq_buffer_barrier(r->scratch, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
		crgpu_command_list_pipeline_barrier(r->cmd, b, 2, NULL, 0);
		crgpu_acceleration_structure_inputs inputs = *top_inputs_cpu;
		inputs.instances                             = output;
		inputs.instance_offset                       = 0;
		for (uint32_t i = 0; i < inputs.bottom_level_count; ++i)
			rq_barrier(r->cmd, inputs.bottom_levels[i], CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
		rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
		crgpu_acceleration_structure_build build =
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &inputs, NULL, r->top, r->scratch, r->scratch_top);
		CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);
		rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
		rq_record_trace(r, r->cmd, 0xFF);
		rq_submit(r);

		uint8_t cpu_bytes[2 * 72];
		CHECK(crgpu_device_write_acceleration_structure_instances(r->device, instances, 2, cpu_bytes) == CR_SUCCESS);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, out_bytes, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, out_bytes) == CR_SUCCESS);
			const bool same = memcmp(mapped, cpu_bytes, (size_t)out_bytes) == 0;
			CHECK(same);
			printf("crgpu_objects_test: ray queries: %s wrote the same %llu bytes as the CPU call: %s\n", shader->entry_point,
			       (unsigned long long)out_bytes, same ? "yes" : "NO");
			crgpu_buffer_unmap(readback);
		}
		rq_check(r, triangle_at, box_at, 0xFF, "a top level of GPU-written instances");
	}
	crgpu_descriptor_pool_destroy(pool);
	crgpu_buffer_destroy(readback);
	crgpu_buffer_destroy(output);
	crgpu_buffer_destroy(input);
	crgpu_buffer_destroy(upload);
	crgpu_compute_pipeline_destroy(pipeline);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(module);
}

#define RQ_SHADOW_W 32u
#define RQ_SHADOW_H 16u

/* rq_shadow.slang drawn over a ground plane under the scene, its rays going
 * up: shadowed (0) under the triangle, lit (1) elsewhere. The box's sphere
 * casts none: the shader commits no procedural candidate (its loop is
 * empty, and an AABB is the shader's to decide even when forced opaque). */
static void rq_test_shadow(rq_run *r, const float triangle_at[3]) {
	crgpu_shader_module vert = make_module(r->device, &crgpu_test_rq_shadow_vert, "rq shadow vertex");
	crgpu_shader_module frag = make_module(r->device, &crgpu_test_rq_shadow, "rq shadow fragment");
	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].binding         = 0;
	layout_desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
	layout_desc.bindings[0].count           = 1;
	layout_desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_FRAGMENT;
	layout_desc.binding_count               = 1;
	crgpu_descriptor_set_layout layout    = NULL;
	CHECK(crgpu_descriptor_set_layout_create(r->device, &layout_desc, &layout) == CR_SUCCESS);
	crgpu_graphics_pipeline_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type                           = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	desc.debug_name                          = "rq shadow";
	desc.vertex_module                       = vert;
	desc.fragment_module                     = frag;
	desc.primitive_topology                  = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	desc.cull_mode                           = CRGPU_CULL_MODE_NONE;
	desc.color_attachment_formats[0]         = CRGPU_FORMAT_R8G8B8A8_UNORM;
	desc.color_attachment_count              = 1;
	desc.depth_format                        = CRGPU_FORMAT_UNKNOWN;
	desc.descriptor_set_layouts[0]           = layout;
	desc.descriptor_set_layout_count         = 1;
	desc.push_constant_ranges[0].stage_flags = CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT;
	desc.push_constant_ranges[0].size        = 48;
	desc.push_constant_range_count           = 1;
	crgpu_graphics_pipeline pipeline         = NULL;
	if (vert && frag && layout)
		CHECK(crgpu_graphics_pipeline_create(r->device, &desc, &pipeline) == CR_SUCCESS);
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
	pool_desc.pool_sizes[0].count           = 1;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool            = NULL;
	CHECK(crgpu_descriptor_pool_create(r->device, &pool_desc, &pool) == CR_SUCCESS);
	crgpu_descriptor_set set = NULL;
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(r->device, &set_desc, &set) == CR_SUCCESS);
	}
	crgpu_image_desc image_desc;
	memset(&image_desc, 0, sizeof(image_desc));
	image_desc.base.type          = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	image_desc.usage              = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	image_desc.type               = CRGPU_IMAGE_TYPE_2D;
	image_desc.format             = CRGPU_FORMAT_R8G8B8A8_UNORM;
	image_desc.clear_value.format = CRGPU_FORMAT_R8G8B8A8_UNORM;
	image_desc.clear_value.color[1] = 0.5f;
	image_desc.clear_value.color[3] = 1.0f;
	image_desc.width              = RQ_SHADOW_W;
	image_desc.height             = RQ_SHADOW_H;
	image_desc.depth              = 1;
	image_desc.array_layers       = 1;
	image_desc.mip_levels         = 1;
	image_desc.debug_name         = "rq shadow target";
	crgpu_image image           = NULL;
	CHECK(crgpu_image_create(r->device, &image_desc, &image) == CR_SUCCESS);
	crgpu_image_view view = make_image_view(image, CRGPU_IMAGE_ASPECT_COLOR);
	uint64_t row_pitch = 0, total = 0;
	if (image)
		crgpu_image_get_buffer_copy_size(image, 0, &row_pitch, &total);
	crgpu_buffer readback = total ? make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL) : NULL;

	if (pipeline && set && view && readback) {
		crgpu_write_descriptor_set write;
		memset(&write, 0, sizeof(write));
		write.base.type               = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
		write.dst_set                 = set;
		write.descriptor_count        = 1;
		write.descriptor_type         = CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
		write.acceleration_structures = &r->top;
		crgpu_device_update_descriptor_sets(r->device, &write, 1);

		rq_begin(r);
		rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
		crgpu_command_list_image_barrier_view(r->cmd, view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                           = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view     = view;
		pass.color_attachments[0].load_op        = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op       = CRGPU_STORE_OP_STORE;
		pass.color_attachments[0].clear_color[1] = 0.5f;
		pass.color_attachments[0].clear_color[3] = 1.0f;
		pass.color_attachment_count              = 1;
		pass.width                               = RQ_SHADOW_W;
		pass.height                              = RQ_SHADOW_H;
		crgpu_command_list_begin_rendering(r->cmd, &pass);
		CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)RQ_SHADOW_W, (float)RQ_SHADOW_H, 0.0f, 1.0f};
		crgpu_command_list_set_viewports(r->cmd, 0, 1, &viewport);
		CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)RQ_SHADOW_W, (float)RQ_SHADOW_H};
		crgpu_command_list_set_scissor_rects(r->cmd, 0, 1, &scissor);
		crgpu_command_list_bind_graphics_pipeline(r->cmd, pipeline);
		crgpu_command_list_bind_graphics_descriptor_sets(r->cmd, pipeline, 0, &set, 1);
		// rq_shadow's 32 bytes (toward +z, t from 0.001 to 100, every
		// instance), then the plane: 4 x 2 at z = -0.5.
		const float push[12] = {0.0f, 0.0f, 1.0f, 0.001f, 100.0f, 0.0f, 0.0f, 0.0f, 4.0f, 2.0f, -0.5f, 0.0f};
		uint32_t mask_word   = 0xFFu;
		float pushed[12];
		memcpy(pushed, push, sizeof(push));
		memcpy(&pushed[5], &mask_word, 4);
		crgpu_command_list_push_graphics_constants(r->cmd, pipeline, 0, sizeof(pushed), pushed);
		crgpu_command_list_draw(r->cmd, 6, 0);
		// Inside the pass, every build, copy and size write is refused
		// (card S26), before its other arguments are read, and the pass
		// goes on.
		CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, NULL, 0) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING);
		CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, NULL, NULL, 0) ==
		      CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING);
		CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(r->cmd, NULL, 0, NULL, 0) ==
		      CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING);
		crgpu_command_list_end_rendering(r->cmd);
		crgpu_command_list_image_barrier_view(r->cmd, view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		copy.buffer_row_length = (uint32_t)(row_pitch / 4);
		copy.array_layer_count = 1;
		copy.width             = RQ_SHADOW_W;
		copy.height            = RQ_SHADOW_H;
		copy.depth             = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(r->cmd, image, readback, &copy) == CR_SUCCESS);
		rq_submit(r);

		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, total) == CR_SUCCESS);
			const uint8_t *pixels = (const uint8_t *)mapped;
			uint32_t wrong = 0, shadowed = 0;
			for (uint32_t y = 0; y < RQ_SHADOW_H; ++y)
				for (uint32_t x = 0; x < RQ_SHADOW_W; ++x) {
					const float wx = ((float)x + 0.5f) / (float)RQ_SHADOW_W * 4.0f;
					const float wy = ((float)y + 0.5f) / (float)RQ_SHADOW_H * 2.0f;
					const float u = wx - triangle_at[0], v = wy - triangle_at[1];
					if (fminf(fminf(fabsf(u), fabsf(v)), fabsf(u + v - 1.0f)) < 0.05f)
						continue;
					const bool under = u > 0.0f && v > 0.0f && u + v < 1.0f;
					shadowed += under;
					if (!pixel_is(pixels, (uint32_t)row_pitch, x, y, under ? 0 : 255, under ? 0 : 255, under ? 0 : 255, 255))
						++wrong;
				}
			CHECK(wrong == 0);
			CHECK(shadowed > 0);
			printf("crgpu_objects_test: ray queries: rq_shadow over %u x %u pixels, %u in the triangle's shadow, %u wrong\n", RQ_SHADOW_W,
			       RQ_SHADOW_H, shadowed, wrong);
			crgpu_buffer_unmap(readback);
		}
	}
	crgpu_buffer_destroy(readback);
	crgpu_image_view_destroy(view);
	crgpu_image_destroy(image);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_graphics_pipeline_destroy(pipeline);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(frag);
	crgpu_shader_module_destroy(vert);
}

/* On a device created with CRGPU_FEATURE_RAY_QUERY: a bottom level of one
 * triangle and one of an AABB, a top level of both, rq_trace.slang's grid
 * read back against hits worked out here (t, instance index and id,
 * geometry, primitive, barycentrics, kind) through three cull masks; the
 * triangle's instance moved and the top level refitted, the grid's hits
 * moved; compaction; a clone; the instances written by the CPU call and by
 * a compute shader, the same bytes; rq_shadow.slang; a placed structure;
 * and every refusal of every call on the way. */
/* A list of a copy queue refuses every build, copy and size write (card
 * S26), before its other arguments are read. */
static void rq_test_list_refusals(rq_run *r) {
	crgpu_command_allocator_desc d;
	memset(&d, 0, sizeof(d));
	d.base.type                         = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	d.type                              = CRGPU_COMMAND_LIST_TYPE_COPY;
	crgpu_command_allocator allocator = NULL;
	crgpu_command_list cmd            = NULL;
	CHECK(crgpu_command_allocator_create(r->device, &d, &allocator) == CR_SUCCESS);
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	if (cmd) {
		crgpu_command_list_begin(cmd);
		const crgpu_acceleration_structure_build build =
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, NULL, NULL, r->triangle, r->scratch, 0);
		CHECK(crgpu_command_list_build_acceleration_structures(cmd, &build, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE);
		CHECK(crgpu_command_list_build_acceleration_structures(cmd, NULL, 0) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE);
		CHECK(crgpu_command_list_copy_acceleration_structure(cmd, NULL, NULL, 0) ==
		      CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE);
		CHECK(crgpu_command_list_write_acceleration_structure_compacted_sizes(cmd, NULL, 0, NULL, 0) ==
		      CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE);
		crgpu_command_list_end(cmd);
	}
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	printf("crgpu_objects_test: ray queries: a copy list's build, copy and size write refused\n");
}

/* An update is taken only of exactly its source's last layout (fix 6 of the
 * review: the values themselves, compared one by one). A bottom level built
 * with ALLOW_UPDATE is updated in place; updates with another geometry
 * count, another geometry's flags or other build flags are refused; a
 * clone takes its source's layout and is updated in turn; the top level
 * refuses an update of another instance count. */
static void rq_test_layout_updates(rq_run *r, const crgpu_acceleration_structure_inputs *top_inputs) {
	crgpu_acceleration_structure_geometry geometries[2] = {rq_triangles(r->vertices), rq_triangles(r->vertices)};
	crgpu_acceleration_structure_inputs inputs = rq_bottom_inputs(geometries, CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE);
	inputs.geometry_count                        = 2;
	crgpu_acceleration_structure_sizes sizes = rq_sizes_out();
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &inputs, &sizes) == CR_SUCCESS);
	CHECK(sizes.storage_size > 0);
	const uint64_t scratch_size =
	    sizes.build_scratch_size > sizes.update_scratch_size ? sizes.build_scratch_size : sizes.update_scratch_size;
	crgpu_buffer scratch = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE, scratch_size, NULL);
	crgpu_acceleration_structure_desc d = rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, sizes.storage_size, 0, false, "updated");
	crgpu_acceleration_structure updated = NULL, clone = NULL;
	CHECK(crgpu_acceleration_structure_create(r->device, &d, &updated) == CR_SUCCESS);
	d.debug_name = "updated clone";
	CHECK(crgpu_acceleration_structure_create(r->device, &d, &clone) == CR_SUCCESS);
	if (!scratch || !updated || !clone) {
		crgpu_acceleration_structure_destroy(clone);
		crgpu_acceleration_structure_destroy(updated);
		crgpu_buffer_destroy(scratch);
		return;
	}

	rq_begin(r);
	crgpu_buffer_barrier b = rq_buffer_barrier(scratch, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	rq_barrier(r->cmd, updated, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
	crgpu_acceleration_structure_build build =
	    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &inputs, NULL, updated, scratch, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);
	rq_barrier(r->cmd, updated, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
	b = rq_buffer_barrier(scratch, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);

	// Refused: one geometry fewer, a geometry's flags, the build's flags.
	crgpu_acceleration_structure_inputs other = inputs;
	other.geometry_count                        = 1;
	build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &other, updated, updated, scratch, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
	crgpu_acceleration_structure_geometry other_geometries[2] = {geometries[0], geometries[1]};
	other_geometries[1].flags = CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_NO_DUPLICATE_CANDIDATES;
	other            = inputs;
	other.geometries = other_geometries;
	build            = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &other, updated, updated, scratch, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
	other = inputs;
	other.flags |= CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD;
	build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &other, updated, updated, scratch, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
	// The same layout, in place.
	build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &inputs, updated, updated, scratch, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);

	// A clone takes the layout, and is updated as its source would be.
	rq_barrier(r->cmd, updated, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
	rq_barrier(r->cmd, clone, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
	CHECK(crgpu_command_list_copy_acceleration_structure(r->cmd, updated, clone, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE) == CR_SUCCESS);
	rq_barrier(r->cmd, clone, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	other                = inputs;
	other.geometry_count = 1;
	build                = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &other, clone, clone, scratch, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
	build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &inputs, clone, clone, scratch, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);

	// The top level, built over two instances: an update over one refused.
	crgpu_acceleration_structure_inputs top_other = *top_inputs;
	top_other.instance_count                        = 1;
	build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &top_other, r->top, r->top, r->scratch, r->scratch_update);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
	rq_submit(r);
	crgpu_acceleration_structure_destroy(clone);
	crgpu_acceleration_structure_destroy(updated);
	crgpu_buffer_destroy(scratch);
	printf("crgpu_objects_test: ray queries: updates taken of exactly the last layout, by a structure and its clone\n");
}

/* One storage buffer written by a dispatch, then the scratch of three
 * builds in turn at one range, then written by a dispatch again, a barrier
 * between each use (card S25, and every pair of states that are both
 * D3D12's UNORDERED_ACCESS): the dispatch's writes before the first build's
 * (UNORDERED_ACCESS to SCRATCH), each build's before the next's (SCRATCH to
 * SCRATCH), the last build's before the dispatch (SCRATCH to
 * UNORDERED_ACCESS). The top level built there is traced into the same
 * buffer and checked. Vulkan's synchronization validation reports any
 * missing order. */
static void rq_test_shared_scratch(rq_run *r, const crgpu_acceleration_structure_inputs *triangle_inputs,
                                   const crgpu_acceleration_structure_inputs *box_inputs,
                                   const crgpu_acceleration_structure_inputs *top_inputs, const float triangle_at[3],
                                   const float box_at[3]) {
	uint64_t size = sizeof(rq_hit) * RQ_W * RQ_H;
	if (r->triangle_sizes.build_scratch_size > size)
		size = r->triangle_sizes.build_scratch_size;
	if (r->box_sizes.build_scratch_size > size)
		size = r->box_sizes.build_scratch_size;
	if (r->top_sizes.build_scratch_size > size)
		size = r->top_sizes.build_scratch_size;
	crgpu_buffer shared =
	    make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC, size, NULL);
	if (!shared)
		return;
	crgpu_buffer hits = r->hits;
	r->hits             = shared;
	rq_write_set(r, r->top);

	rq_begin(r);
	crgpu_acceleration_structure bottoms[2] = {r->triangle, r->box};
	crgpu_acceleration_structure_barrier ab[2];
	memset(ab, 0, sizeof(ab));
	for (int i = 0; i < 2; ++i) {
		ab[i].base.type     = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BARRIER;
		ab[i].structure     = bottoms[i];
		ab[i].access_before = CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE;
		ab[i].access_after  = CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE;
	}
	crgpu_command_list_acceleration_structure_barrier(r->cmd, ab, 2);
	rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
	crgpu_buffer_barrier b = rq_buffer_barrier(shared, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	rq_dispatch_trace(r, r->cmd, 0xFF);

	// The traced structures rebuilt, as they were, each build's scratch at
	// the buffer's start.
	for (int i = 0; i < 2; ++i) {
		ab[i].access_before = CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE;
		ab[i].access_after  = CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE;
	}
	crgpu_command_list_acceleration_structure_barrier(r->cmd, ab, 2);
	rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
	b = rq_buffer_barrier(shared, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	crgpu_acceleration_structure_build build =
	    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, triangle_inputs, NULL, r->triangle, shared, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);
	b = rq_buffer_barrier(shared, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, box_inputs, NULL, r->box, shared, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);
	for (int i = 0; i < 2; ++i) {
		ab[i].access_before = CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE;
		ab[i].access_after  = CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ;
	}
	crgpu_command_list_acceleration_structure_barrier(r->cmd, ab, 2);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	build = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, top_inputs, NULL, r->top, shared, 0);
	CHECK(crgpu_command_list_build_acceleration_structures(r->cmd, &build, 1) == CR_SUCCESS);
	rq_barrier(r->cmd, r->top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
	for (int i = 0; i < 2; ++i) {
		ab[i].access_before = CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ;
		ab[i].access_after  = CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE;
	}
	crgpu_command_list_acceleration_structure_barrier(r->cmd, ab, 2);

	// The hits traced into the buffer the builds used, after the last
	// build's writes. Everything the dispatch uses bound again.
	b = rq_buffer_barrier(shared, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	rq_dispatch_trace(r, r->cmd, 0xFF);
	b = rq_buffer_barrier(shared, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_pipeline_barrier(r->cmd, &b, 1, NULL, 0);
	crgpu_command_list_copy_buffer(r->cmd, shared, r->hits_readback, 0, 0, sizeof(rq_hit) * RQ_W * RQ_H);
	rq_submit(r);
	rq_check(r, triangle_at, box_at, 0xFF, "three builds sharing one scratch range with a storage buffer's dispatches");

	r->hits = hits;
	rq_write_set(r, r->top);
	crgpu_buffer_destroy(shared);
}

static void test_ray_queries(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	if (!(supported & CRGPU_FEATURE_RAY_QUERY)) {
		printf("crgpu_objects_test: ray queries: the adapter has no CRGPU_FEATURE_RAY_QUERY, the device tests skipped (its refusals ran)\n");
		return;
	}
	rq_run r;
	memset(&r, 0, sizeof(r));
	memset(&r.limits, 0, sizeof(r.limits));
	r.limits.base.type = CR_STRUCT_TYPE_GPU_RAY_QUERY_LIMITS;
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	properties.base.next = &r.limits.base;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	CHECK(r.limits.max_geometries > 0 && r.limits.max_instances > 0 && r.limits.max_primitives > 0);
	CHECK(r.limits.scratch_offset_alignment > 0 && (r.limits.scratch_offset_alignment & (r.limits.scratch_offset_alignment - 1)) == 0);
	CHECK(r.limits.placement_alignment > 0 && (r.limits.placement_alignment & (r.limits.placement_alignment - 1)) == 0);
	printf("crgpu_objects_test: ray queries: limits: %llu geometries, %llu instances, %llu primitives, scratch at %u, placed at %u\n",
	       (unsigned long long)r.limits.max_geometries, (unsigned long long)r.limits.max_instances, (unsigned long long)r.limits.max_primitives,
	       r.limits.scratch_offset_alignment, r.limits.placement_alignment);

	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.required_features  = CRGPU_FEATURE_RAY_QUERY;
	desc.direct_queue_count = 1;
	// A copy queue, whose lists every build, copy and size write refuses
	// (rq_test_list_refusals), where the adapter's pools hold one beside the
	// direct queue: a pool shared by both kinds needs room for two
	// (llvmpipe's one family has one queue).
	bool copy_fits = true;
	for (uint32_t i = 0; i < properties.queue_pool_count; ++i) {
		const CRGPU_QUEUE_POOL *pool = &properties.queue_pools[i];
		uint64_t asked               = 0;
		if (pool->kinds & CRGPU_QUEUE_KIND_DIRECT)
			asked += 1;
		if (pool->kinds & CRGPU_QUEUE_KIND_COPY)
			asked += 1;
		copy_fits = copy_fits && asked <= pool->max_queues;
	}
	if (!copy_fits)
		printf("crgpu_objects_test: ray queries: the adapter's pools can't hold a direct and a copy queue; the copy list's refusals skipped\n");
	desc.copy_queue_count = copy_fits ? 1 : 0;
	desc.max_descriptors  = 16;
	desc.max_samplers     = 4;
	desc.debug_name       = "crgpu_objects_test ray queries";
	CHECK(crgpu_device_create(adapter, &desc, &r.device) == CR_SUCCESS);
	if (!r.device)
		return;
	CHECK(crgpu_command_queue_get(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r.queue) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type      = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	CHECK(crgpu_command_allocator_create(r.device, &allocator_desc, &r.allocator) == CR_SUCCESS);
	if (r.allocator)
		CHECK(crgpu_command_list_create(r.allocator, &r.cmd) == CR_SUCCESS);

	const CR_RESULT layout_sr = crgpu_device_get_acceleration_structure_instance_layout(r.device, &r.layout);
	if (!r.cmd) {
		crgpu_command_list_destroy(r.cmd);
		crgpu_command_allocator_destroy(r.allocator);
		crgpu_device_destroy(r.device);
		return;
	}
	CHECK(layout_sr == CR_SUCCESS);
	CHECK(crgpu_device_get_acceleration_structure_instance_layout(NULL, &r.layout) == CR_RESULT_GPU_INVALID_DEVICE);
	CHECK(crgpu_device_get_acceleration_structure_instance_layout(r.device, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
#if CRGPU_COMPILE_METAL_API
	CHECK(r.layout.kind == CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_COLUMN_MAJOR_72 && r.layout.size == 72);
#else
	CHECK(r.layout.kind == CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_ROW_MAJOR_64 && r.layout.size == 64);
#endif
	rq_test_write_instances(&r);

	// The scene's buffers. The vertices of the triangle (0,0,0) (1,0,0)
	// (0,1,0), and the box [0,1]^3: the sphere rq_trace intersects in it.
	const float vertices[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
	const float box[6]      = {0, 0, 0, 1, 1, 1};
	const CRGPU_BUFFER_USAGE input_usage = CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT;
	r.vertices      = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, input_usage, sizeof(vertices), vertices);
	r.boxes         = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, input_usage, sizeof(box), box);
	r.instances     = make_buffer(r.device, CRGPU_MEMORY_KIND_UPLOAD, input_usage, (uint64_t)r.layout.size * 4, NULL);
	r.hits          = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC,
	                              sizeof(rq_hit) * RQ_W * RQ_H, NULL);
	r.hits_readback = make_buffer(r.device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, sizeof(rq_hit) * RQ_W * RQ_H, NULL);

	crgpu_acceleration_structure_geometry triangle_geometry = rq_triangles(r.vertices);
	crgpu_acceleration_structure_geometry box_geometry      = rq_boxes(r.boxes);
	crgpu_acceleration_structure_inputs triangle_inputs     = rq_bottom_inputs(
	    &triangle_geometry, CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_TRACE | CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_COMPACTION);
	crgpu_acceleration_structure_inputs box_inputs = rq_bottom_inputs(&box_geometry, CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD);
	crgpu_acceleration_structure bottoms[2]        = {NULL, NULL};
	crgpu_acceleration_structure_inputs top_inputs =
	    rq_top_inputs(r.instances, 0, 2, bottoms, 2, CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE);

	r.triangle_sizes = rq_sizes_out();
	r.box_sizes      = rq_sizes_out();
	r.top_sizes      = rq_sizes_out();
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r.device, &triangle_inputs, &r.triangle_sizes) == CR_SUCCESS);
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r.device, &box_inputs, &r.box_sizes) == CR_SUCCESS);
	CHECK(r.triangle_sizes.storage_size > 0 && r.triangle_sizes.build_scratch_size > 0 && r.triangle_sizes.update_scratch_size == 0);
	CHECK(r.box_sizes.storage_size > 0);

	// Every build's scratch at its own offset of one buffer.
	const uint64_t a  = r.limits.scratch_offset_alignment;
	r.scratch_bottom[0] = 0;
	r.scratch_bottom[1] = rq_align(r.triangle_sizes.build_scratch_size, a);
	r.scratch_top       = r.scratch_bottom[1] + rq_align(r.box_sizes.build_scratch_size, a);
	// The top level's sizes need its instance buffer, so the scratch's
	// rest is sized once it exists (below).
	r.scratch = make_buffer(r.device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE, r.scratch_top + 1024 * 1024, NULL);
	if (!r.vertices || !r.boxes || !r.instances || !r.hits || !r.hits_readback || !r.scratch)
		goto done;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r.device, &top_inputs, &r.top_sizes) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	rq_test_size_refusals(&r);

	{
		crgpu_acceleration_structure_desc d =
		    rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, r.triangle_sizes.storage_size, 0, true, "triangle");
		CHECK(crgpu_acceleration_structure_create(r.device, &d, &r.triangle) == CR_SUCCESS);
		d = rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, r.box_sizes.storage_size, 0, false, "box");
		CHECK(crgpu_acceleration_structure_create(r.device, &d, &r.box) == CR_SUCCESS);
	}
	if (!r.triangle || !r.box)
		goto done;
	bottoms[0] = r.triangle;
	bottoms[1] = r.box;
	CHECK(crgpu_device_get_acceleration_structure_build_sizes(r.device, &top_inputs, &r.top_sizes) == CR_SUCCESS);
	// An update may need no scratch at all (WARP asks for none).
	CHECK(r.top_sizes.storage_size > 0);
	r.scratch_update = r.scratch_top + rq_align(r.top_sizes.build_scratch_size, a);
	if (r.scratch_update + r.top_sizes.update_scratch_size > r.scratch_top + 1024 * 1024) {
		printf("crgpu_objects_test: ray queries: the top level's scratch is larger than the test's buffer\n");
		CHECK(false);
		goto done;
	}
	{
		crgpu_acceleration_structure_desc d =
		    rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP, r.top_sizes.storage_size, 2, false, "top");
		CHECK(crgpu_acceleration_structure_create(r.device, &d, &r.top) == CR_SUCCESS);
	}
	if (!r.top)
		goto done;
	rq_test_create_refusals(&r);

	uint64_t references[2] = {0, 0};
	CHECK(crgpu_acceleration_structure_get_reference(NULL, &references[0]) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	CHECK(crgpu_acceleration_structure_get_reference(r.top, &references[0]) == CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE);
	CHECK(crgpu_acceleration_structure_get_reference(r.triangle, NULL) == CR_RESULT_NULL_OUTPUT_PARAMETER);
	CHECK(crgpu_acceleration_structure_get_reference(r.triangle, &references[0]) == CR_SUCCESS);
	CHECK(crgpu_acceleration_structure_get_reference(r.box, &references[1]) == CR_SUCCESS);
	CHECK(references[0] != 0 && references[1] != 0 && references[0] != references[1]);

	{
		const float triangle_at[3] = {0.0f, 0.0f, 2.0f};
		const float box_at[3]      = {2.0f, 0.0f, 0.0f};
		const crgpu_acceleration_structure_instance instances[2] = {
		    rq_instance(triangle_at[0], triangle_at[1], triangle_at[2], RQ_TRIANGLE_ID, 0x01, references[0]),
		    rq_instance(box_at[0], box_at[1], box_at[2], RQ_BOX_ID, 0x02, references[1])};
		rq_write_instances(&r, instances, 2, 0);
		rq_test_build_refusals(&r, &triangle_inputs, &top_inputs);

		// The trace pipeline and its set.
		r.trace_module = make_module(r.device, &crgpu_test_rq_trace, "rq_trace");
		const CRGPU_DESCRIPTOR_TYPE types[2] = {CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER};
		r.trace = rq_compute_pipeline(r.device, r.trace_module, types, 2, sizeof(rq_trace_params), &r.set_layout);
		crgpu_descriptor_pool_desc pool_desc;
		memset(&pool_desc, 0, sizeof(pool_desc));
		pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
		pool_desc.max_sets                      = 1;
		pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE;
		pool_desc.pool_sizes[0].count           = 1;
		pool_desc.pool_sizes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		pool_desc.pool_sizes[1].count           = 1;
		pool_desc.pool_size_count               = 2;
		CHECK(crgpu_descriptor_pool_create(r.device, &pool_desc, &r.pool) == CR_SUCCESS);
		if (r.pool && r.set_layout) {
			crgpu_descriptor_set_desc set_desc;
			memset(&set_desc, 0, sizeof(set_desc));
			set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
			set_desc.pool           = r.pool;
			set_desc.set_layouts[0] = r.set_layout;
			set_desc.set_count      = 1;
			CHECK(crgpu_descriptor_set_create(r.device, &set_desc, &r.set) == CR_SUCCESS);
		}
		if (!r.trace || !r.set)
			goto done;
		rq_write_set(&r, r.top);

		// The two bottom levels in one call, then the top level over them,
		// then the grid.
		rq_begin(&r);
		crgpu_buffer_barrier b = rq_buffer_barrier(r.scratch, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
		crgpu_command_list_pipeline_barrier(r.cmd, &b, 1, NULL, 0);
		crgpu_acceleration_structure_build builds[2] = {
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &triangle_inputs, NULL, r.triangle, r.scratch, r.scratch_bottom[0]),
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &box_inputs, NULL, r.box, r.scratch, r.scratch_bottom[1])};
		CHECK(crgpu_command_list_build_acceleration_structures(r.cmd, builds, 2) == CR_SUCCESS);
		crgpu_acceleration_structure_barrier ab[2];
		memset(ab, 0, sizeof(ab));
		for (int i = 0; i < 2; ++i) {
			ab[i].base.type     = CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BARRIER;
			ab[i].structure     = bottoms[i];
			ab[i].access_before = CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE;
			ab[i].access_after  = CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ;
		}
		crgpu_command_list_acceleration_structure_barrier(r.cmd, ab, 2);
		rq_barrier(r.cmd, r.top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
		crgpu_acceleration_structure_build top_build =
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &top_inputs, NULL, r.top, r.scratch, r.scratch_top);
		CHECK(crgpu_command_list_build_acceleration_structures(r.cmd, &top_build, 1) == CR_SUCCESS);
		rq_barrier(r.cmd, r.top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
		rq_record_trace(&r, r.cmd, 0xFF);
		rq_submit(&r);
		rq_check(&r, triangle_at, box_at, 0xFF, "rq_trace's grid, both instances");
		if (copy_fits)
			rq_test_list_refusals(&r);
		rq_test_layout_updates(&r, &top_inputs);
		rq_test_shared_scratch(&r, &triangle_inputs, &box_inputs, &top_inputs, triangle_at, box_at);

		// Each instance alone, through the cull mask.
		const uint32_t masks[2] = {0x01, 0x02};
		for (int m = 0; m < 2; ++m) {
			rq_begin(&r);
			rq_barrier(r.cmd, r.top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
			rq_record_trace(&r, r.cmd, masks[m]);
			rq_submit(&r);
			rq_check(&r, triangle_at, box_at, masks[m], m == 0 ? "cull mask 0x01, the triangle alone" : "cull mask 0x02, the sphere alone");
		}

		// The triangle moved up and further, and the top level refitted in
		// place: an update from itself.
		const float moved_at[3] = {0.0f, 1.0f, 3.0f};
		const crgpu_acceleration_structure_instance moved[2] = {
		    rq_instance(moved_at[0], moved_at[1], moved_at[2], RQ_TRIANGLE_ID, 0x01, references[0]), instances[1]};
		rq_write_instances(&r, moved, 2, 0);
		rq_begin(&r);
		// Updates that are refused: of a bottom level built without
		// ALLOW_UPDATE, and of the top level with other flags.
		crgpu_acceleration_structure_build refused =
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &box_inputs, r.box, r.box, r.scratch, r.scratch_bottom[1]);
		CHECK(crgpu_command_list_build_acceleration_structures(r.cmd, &refused, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
		crgpu_acceleration_structure_inputs other_flags = top_inputs;
		other_flags.flags |= CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD;
		refused = rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &other_flags, r.top, r.top, r.scratch, r.scratch_update);
		CHECK(crgpu_command_list_build_acceleration_structures(r.cmd, &refused, 1) == CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED);
		b = rq_buffer_barrier(r.scratch, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH);
		crgpu_command_list_pipeline_barrier(r.cmd, &b, 1, NULL, 0);
		for (int i = 0; i < 2; ++i) {
			ab[i].access_before = CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE;
			ab[i].access_after  = CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ;
		}
		crgpu_command_list_acceleration_structure_barrier(r.cmd, ab, 2);
		// In place: the top level is read and written by its update.
		rq_barrier(r.cmd, r.top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
		crgpu_acceleration_structure_build refit =
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE, &top_inputs, r.top, r.top, r.scratch, r.scratch_update);
		CHECK(crgpu_command_list_build_acceleration_structures(r.cmd, &refit, 1) == CR_SUCCESS);
		rq_barrier(r.cmd, r.top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
		rq_record_trace(&r, r.cmd, 0xFF);
		rq_submit(&r);
		rq_check(&r, moved_at, box_at, 0xFF, "the triangle moved, the top level refitted");

		// A clone of the top level, traced through.
		crgpu_acceleration_structure_desc clone_desc =
		    rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP, r.top_sizes.storage_size, 2, false, "top clone");
		crgpu_acceleration_structure clone = NULL;
		CHECK(crgpu_acceleration_structure_create(r.device, &clone_desc, &clone) == CR_SUCCESS);
		if (clone) {
			rq_begin(&r);
			rq_barrier(r.cmd, r.top, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ);
			rq_barrier(r.cmd, clone, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE);
			CHECK(crgpu_command_list_copy_acceleration_structure(r.cmd, r.top, clone, CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE) == CR_SUCCESS);
			rq_barrier(r.cmd, clone, CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
			crgpu_command_list_end(r.cmd);
			CHECK(crgpu_command_queue_submit_lists(r.queue, &r.cmd, 1) == CR_SUCCESS);
			crgpu_command_queue_wait_idle(r.queue);
			rq_write_set(&r, clone);
			rq_begin(&r);
			rq_barrier(r.cmd, clone, CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE, CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE);
			rq_record_trace(&r, r.cmd, 0xFF);
			rq_submit(&r);
			rq_check(&r, moved_at, box_at, 0xFF, "a clone of the refitted top level");
			rq_write_set(&r, r.top);
			crgpu_acceleration_structure_destroy(clone);
		}

		// Compaction, the top level rebuilt over the compacted triangle.
		crgpu_acceleration_structure compact = rq_test_compaction(&r, &top_inputs, bottoms, references[1], triangle_at, box_at);
		// The GPU writer, over the compacted triangle when there is one.
		uint64_t gpu_references[2] = {references[0], references[1]};
		if (compact)
			CHECK(crgpu_acceleration_structure_get_reference(compact, &gpu_references[0]) == CR_SUCCESS);
		rq_test_gpu_writer(&r, &top_inputs, gpu_references, triangle_at, box_at);
		rq_test_shadow(&r, triangle_at);
		// The top level names the compacted triangle: it goes first.
		crgpu_acceleration_structure_destroy(r.top);
		r.top = NULL;
		crgpu_acceleration_structure_destroy(compact);
	}

done:
	crgpu_descriptor_pool_destroy(r.pool);
	crgpu_compute_pipeline_destroy(r.trace);
	crgpu_descriptor_set_layout_destroy(r.set_layout);
	crgpu_shader_module_destroy(r.trace_module);
	crgpu_acceleration_structure_destroy(r.top);
	crgpu_acceleration_structure_destroy(r.box);
	crgpu_acceleration_structure_destroy(r.triangle);
	crgpu_buffer_destroy(r.scratch);
	crgpu_buffer_destroy(r.hits_readback);
	crgpu_buffer_destroy(r.hits);
	crgpu_buffer_destroy(r.instances);
	crgpu_buffer_destroy(r.boxes);
	crgpu_buffer_destroy(r.vertices);
	crgpu_command_list_destroy(r.cmd);
	crgpu_command_allocator_destroy(r.allocator);
	crgpu_device_destroy(r.device);
}

#endif // CRGPU_EXT_RAY_QUERY

// ---- Draws and dispatches checked (cards S55 and S56) -----------------------
//
// crgpu_draw_dispatch_checks_draft.h's tests 1 to 8 and 12, each case by the
// draft's name: objects_draw_refusals, objects_draw_events,
// objects_dispatch_refusals, objects_dispatch_events,
// objects_dispatch_indirect_pipeline, objects_mesh_refusals,
// objects_draw_indirect_refusals, objects_zero_counts and
// objects_clear_record (test 10, objects_record_measure, is
// tests/crgpu_record_measure.c, by hand). A 4 x 4 target cleared to 0 in
// every pass; a refused draw is the full quad, which would cover every
// pixel, and what a case draws after it to show the list still records is
// pixel 0's quad alone. A refused dispatch is the group counter's (2, 1, 1),
// and what follows it one group, so the counter reads 1. A call that isn't
// refused as the case expects leaves its list unsubmitted: what it recorded
// is invalid, and the case has already failed.

#define DD_SIZE 4u
#define DD_PIXELS (DD_SIZE * DD_SIZE)
#define DD_QUAD 6u
#define DD_ALL 0xFFFFu
#define DD_ARGS_BYTES 64u
#define DD_BIG_ARGS_BYTES 128u
#define DD_VERTICES_FLOATS (DD_QUAD * (1u + DD_PIXELS) * 4u)

typedef enum dd_kind {
	DD_DRAW,
	DD_DRAW_INDEXED,
	DD_DRAW_INSTANCED,
	DD_DRAW_INDEXED_INSTANCED,
	DD_DRAW_INDIRECT,
	DD_DRAW_INDEXED_INDIRECT,
	DD_KINDS,
} dd_kind;

static const char *const dd_kind_names[DD_KINDS] = {"draw", "draw_indexed", "draw_instanced", "draw_indexed_instanced", "draw_indirect",
                                                    "draw_indexed_indirect"};

static bool dd_indexed(dd_kind kind) {
	return kind == DD_DRAW_INDEXED || kind == DD_DRAW_INDEXED_INSTANCED || kind == DD_DRAW_INDEXED_INDIRECT;
}

typedef struct dd_run {
	crgpu_device device;
	CRGPU_FEATURES features;
	uint32_t max_draw_count; // 1 without CRGPU_FEATURE_MULTI_DRAW_INDIRECT
	crgpu_command_queue queue;
	crgpu_command_allocator allocator, compute_allocator, copy_allocator, bundle_allocator;
	crgpu_command_list cmd, compute_cmd, copy_cmd, bundle;
	crgpu_graphics_pipeline vertex, meshed;
	crgpu_compute_pipeline count;
	crgpu_descriptor_set_layout layout;
	crgpu_descriptor_pool pool;
	crgpu_descriptor_set set;
	crgpu_shader_module modules[4]; // clip vertex, clip fragment, clip mesh, the counter
	// vertices: the full quad, then pixel k's quad at 6 + 6k. indices: 0 to
	// 5. args: four full-quad draws at 0, 16, 32, 48. iargs: three indexed
	// full-quad draws at 0, 20, 40. big_args: pixels 1, 6 and 11 at
	// stride 32. dargs: dispatches {2, 1, 1} at 0, {0, 1, 1} at 12.
	// storage: of usage STORAGE alone. start: the counter's 0.
	crgpu_buffer vertices, indices, args, iargs, big_args, dargs, storage, start, words, words_readback, pixels_readback, copy_src,
	    copy_dst;
	// The count draws' (card S91). cargs: pixels 0 to 3 at stride 16.
	// icargs: the same, indexed, at stride 20. cargs32: pixels 0 to 3 at
	// stride 32, the caller's bytes between, then a count of 3 at 128.
	// counts: 9 at 0, 0 at 4, 2 at 8, in 14 bytes. words (above) also
	// takes CRGPU_BUFFER_USAGE_INDIRECT, the counter read as a count.
	crgpu_buffer cargs, icargs, cargs32, counts;
	crgpu_image target, blit_src;
	crgpu_image_view target_view, blit_src_view;
	crgpu_vertex_buffer_binding binding;
	uint64_t row_pitch, total;
#if CRGPU_EXT_RAY_QUERY
	crgpu_buffer rq_vertices, rq_scratch;
	crgpu_acceleration_structure rq_bottom;
	crgpu_acceleration_structure_geometry rq_geometry;
	crgpu_acceleration_structure_inputs rq_inputs;
#endif
	const char *name;
	uint32_t cases;
} dd_run;

static const float dd_white[4] = {1.0f, 1.0f, 1.0f, 1.0f};

// Begins [list] after resetting [allocator]; the counter's word to 0 and in
// UNORDERED_ACCESS, the target in COLOR_ATTACHMENT_OPTIMAL.
static crgpu_command_list dd_open(dd_run *r, crgpu_command_allocator allocator, crgpu_command_list list) {
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
	crgpu_command_list_begin(list);
	di_buffer_barrier(list, r->words, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	crgpu_command_list_copy_buffer(list, r->start, r->words, 0, 0, sizeof(uint32_t));
	di_buffer_barrier(list, r->words, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	crgpu_command_list_image_barrier_view(list, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	return list;
}

static void dd_viewport(crgpu_command_list cmd) {
	CRGPU_VIEWPORT v     = {0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE, 0.0f, 1.0f};
	CRGPU_SCISSOR_RECT s = {0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE};
	crgpu_command_list_set_viewports(cmd, 0, 1, &v);
	crgpu_command_list_set_scissor_rects(cmd, 0, 1, &s);
}

// A pass over the target, cleared to 0 or loaded, its viewport and scissor
// rectangle set unless it executes bundles (the caller sets them then).
static void dd_pass(dd_run *r, crgpu_command_list cmd, bool clear, bool bundles) {
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = r->target_view;
	pass.color_attachments[0].load_op    = clear ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count          = 1;
	pass.width                           = DD_SIZE;
	pass.height                          = DD_SIZE;
	pass.will_execute_bundles            = bundles;
	crgpu_command_list_begin_rendering(cmd, &pass);
	dd_viewport(cmd);
}

// The vertex pipeline, its vertices and its colour.
static void dd_bind(dd_run *r, crgpu_command_list cmd) {
	crgpu_command_list_bind_graphics_pipeline(cmd, r->vertex);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->binding);
	crgpu_command_list_push_graphics_constants(cmd, r->vertex, 0, sizeof(dd_white), dd_white);
}

static void dd_bind_count(dd_run *r, crgpu_command_list cmd) {
	crgpu_command_list_bind_compute_pipeline(cmd, r->count);
	crgpu_command_list_bind_compute_descriptor_sets(cmd, r->count, 0, &r->set, 1);
}

// Pixel 0's quad, by a direct draw: accepted.
static void dd_draw_pixel0(crgpu_command_list cmd) { CHECK(crgpu_command_list_draw(cmd, DD_QUAD, DD_QUAD) == CR_SUCCESS); }

// One draw of [kind] over the full quad: the arguments at 0 for an indirect
// kind, one draw at the tight stride.
static CR_RESULT dd_draw(dd_run *r, crgpu_command_list cmd, dd_kind kind) {
	switch (kind) {
	case DD_DRAW:
		return crgpu_command_list_draw(cmd, DD_QUAD, 0);
	case DD_DRAW_INDEXED:
		return crgpu_command_list_draw_indexed(cmd, DD_QUAD, 0, 0);
	case DD_DRAW_INSTANCED:
		return crgpu_command_list_draw_instanced(cmd, DD_QUAD, 1, 0, 0);
	case DD_DRAW_INDEXED_INSTANCED:
		return crgpu_command_list_draw_indexed_instanced(cmd, DD_QUAD, 1, 0, 0, 0);
	case DD_DRAW_INDIRECT:
		return crgpu_command_list_draw_indirect(cmd, r->args, 0, 1, sizeof(crgpu_draw_indirect_args));
	case DD_DRAW_INDEXED_INDIRECT:
		return crgpu_command_list_draw_indexed_indirect(cmd, r->iargs, 0, 1, sizeof(crgpu_draw_indexed_indirect_args));
	default:
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	}
}

// Ends [cmd], submits it on [queue] and waits; the counter and the target's
// pixels copied out first ([pixels]: only after a pass cleared it).
static void dd_close(dd_run *r, crgpu_command_list cmd, bool pixels) {
	di_buffer_barrier(cmd, r->words, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	crgpu_command_list_copy_buffer(cmd, r->words, r->words_readback, 0, 0, sizeof(uint32_t));
	if (pixels) {
		crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		copy.buffer_row_length = (uint32_t)(r->row_pitch / 4);
		copy.array_layer_count = 1;
		copy.width             = DD_SIZE;
		copy.height            = DD_SIZE;
		copy.depth             = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(cmd, r->target, r->pixels_readback, &copy) == CR_SUCCESS);
	}
	crgpu_command_list_end(cmd);
	CHECK(crgpu_command_queue_submit_lists(r->queue, &cmd, 1) == CR_SUCCESS);
	crgpu_command_queue_wait_idle(r->queue);
}

// A list left unsubmitted: what it recorded is not to be run.
static void dd_drop(crgpu_command_list cmd) { crgpu_command_list_end(cmd); }

// The pixels drawn, a bit each (pixel k at (k % 4, k / 4)).
static uint32_t dd_mask(dd_run *r) {
	void *mapped = NULL;
	CHECK(crgpu_buffer_map(r->pixels_readback, 0, r->total, &mapped) == CR_SUCCESS);
	if (!mapped)
		return 0xFFFFFFFFu;
	CHECK(crgpu_buffer_invalidate(r->pixels_readback, 0, r->total) == CR_SUCCESS);
	uint32_t mask = 0;
	for (uint32_t k = 0; k < DD_PIXELS; ++k) {
		const uint8_t *p = (const uint8_t *)mapped + (size_t)(k / DD_SIZE) * r->row_pitch + (size_t)(k % DD_SIZE) * 4;
		if (p[3] >= 128)
			mask |= 1u << k;
	}
	crgpu_buffer_unmap(r->pixels_readback);
	return mask;
}

static uint32_t dd_counter(dd_run *r) {
	void *mapped   = NULL;
	uint32_t value = 0xFFFFFFFFu;
	CHECK(crgpu_buffer_map(r->words_readback, 0, sizeof(uint32_t), &mapped) == CR_SUCCESS);
	if (!mapped)
		return value;
	CHECK(crgpu_buffer_invalidate(r->words_readback, 0, sizeof(uint32_t)) == CR_SUCCESS);
	memcpy(&value, mapped, sizeof(value));
	crgpu_buffer_unmap(r->words_readback);
	return value;
}

// [got] is [want]; false (and said) when it isn't.
static bool dd_is(CR_RESULT got, CR_RESULT want, const char *test, const char *what) {
	if (got == want)
		return true;
	fprintf(stderr, "  %s: %s: %s, expected %s\n", test, what, cr_result_str(got), cr_result_str(want));
	++failures;
	return false;
}

static bool dd_mask_is(dd_run *r, uint32_t want, const char *test, const char *what) {
	const uint32_t got = dd_mask(r);
	if (got == want)
		return true;
	fprintf(stderr, "  %s: %s: pixels 0x%04X drawn, expected 0x%04X\n", test, what, got, want);
	++failures;
	return false;
}

static bool dd_counter_is(dd_run *r, uint32_t want, const char *test, const char *what) {
	const uint32_t got = dd_counter(r);
	if (got == want)
		return true;
	fprintf(stderr, "  %s: %s: the counter is %u, expected %u\n", test, what, got, want);
	++failures;
	return false;
}

// What a refused draw finds bound.
typedef enum dd_bound {
	DD_NULL_LIST,   // all bound, the call given NULL
	DD_OUTSIDE,     // all bound in a pass, then the pass ended
	DD_NO_PIPELINE, // vertices, index buffer, no pipeline
	DD_MESH,        // the mesh pipeline bound
	DD_NO_INDEX,    // the pipeline, no index buffer since the list began
	DD_BAD_INDEX,   // the pipeline, an index buffer call that recorded nothing (R8_UINT)
	DD_ALL_BOUND,   // everything: accepted
} dd_bound;

// One draw of [kind] in the DIRECT list with what [setup] leaves bound.
static void dd_draw_case(dd_run *r, dd_kind kind, dd_bound setup, CR_RESULT want, const char *what) {
	const char *test       = "objects_draw_refusals";
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	if (setup != DD_NO_INDEX && setup != DD_BAD_INDEX)
		crgpu_command_list_set_index_buffer(cmd, r->indices, 0, DD_QUAD * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
	if (setup == DD_BAD_INDEX)
		crgpu_command_list_set_index_buffer(cmd, r->indices, 0, DD_QUAD * sizeof(uint16_t), CRGPU_FORMAT_R8_UINT);
	dd_pass(r, cmd, true, false);
	if (setup == DD_MESH) {
		crgpu_command_list_bind_graphics_pipeline(cmd, r->meshed);
	} else if (setup == DD_NO_PIPELINE) {
		crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->binding);
	} else {
		dd_bind(r, cmd);
	}
	if (setup == DD_OUTSIDE)
		crgpu_command_list_end_rendering(cmd);
	const CR_RESULT got = dd_draw(r, setup == DD_NULL_LIST ? NULL : cmd, kind);
	if (setup != DD_OUTSIDE)
		crgpu_command_list_end_rendering(cmd);
	++r->cases;
	char label[160];
	snprintf(label, sizeof(label), "%s, %s (%s)", dd_kind_names[kind], what, r->name);
	if (!dd_is(got, want, test, label)) {
		dd_drop(cmd);
		return;
	}
	dd_close(r, cmd, true);
	dd_mask_is(r, want == CR_SUCCESS ? DD_ALL : 0u, test, label);
}

// A call on a list of the wrong type, its code alone: nothing there can draw
// or dispatch, so there is nothing to read back.
static void dd_list_type(dd_run *r, crgpu_command_allocator allocator, crgpu_command_list list, bool bundle, const char *what) {
	if (!list)
		return;
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
#if CRGPU_EXT_BUNDLES
	if (bundle) {
		crgpu_bundle_inheritance_desc inherit;
		memset(&inherit, 0, sizeof(inherit));
		inherit.base.type                   = CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC;
		inherit.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
		inherit.color_attachment_count      = 1;
		inherit.depth_format                = CRGPU_FORMAT_UNKNOWN;
		inherit.viewport                    = (CRGPU_VIEWPORT){0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE, 0.0f, 1.0f};
		inherit.scissor_rect                = (CRGPU_SCISSOR_RECT){0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE};
		crgpu_command_list_begin_bundle(list, &inherit);
	} else {
		crgpu_command_list_begin(list);
	}
#else
	// No bundle without CRGPU_EXT_BUNDLES: its callers pass bundle false.
	crgpu_command_list_begin(list);
#endif
	const CR_RESULT type = CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	char label[160];
	if (!bundle) {
		for (uint32_t k = 0; k < DD_KINDS; ++k) {
			snprintf(label, sizeof(label), "%s on %s (%s)", dd_kind_names[k], what, r->name);
			dd_is(dd_draw(r, list, (dd_kind)k), type, "objects_draw_refusals", label);
			++r->cases;
		}
	}
	if (allocator != r->compute_allocator) {
		snprintf(label, sizeof(label), "dispatch on %s (%s)", what, r->name);
		dd_is(crgpu_command_list_dispatch(list, 2, 1, 1), type, "objects_dispatch_refusals", label);
		++r->cases;
	}
#if CRGPU_EXT_MESH_SHADING
	if (r->features & CRGPU_FEATURE_MESH_SHADING) {
		snprintf(label, sizeof(label), "dispatch_mesh on %s (%s)", what, r->name);
		dd_is(crgpu_command_list_dispatch_mesh(list, 1, 1, 1), type, "objects_mesh_refusals", label);
		++r->cases;
	}
#endif
	crgpu_command_list_end(list);
}

// Test 1.
static void dd_test_draw_refusals(dd_run *r) {
	for (uint32_t k = 0; k < DD_KINDS; ++k) {
		const dd_kind kind = (dd_kind)k;
		dd_draw_case(r, kind, DD_NULL_LIST, CR_RESULT_GPU_INVALID_COMMAND_LIST, "cmd NULL");
		dd_draw_case(r, kind, DD_OUTSIDE, CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING, "outside a pass");
		dd_draw_case(r, kind, DD_NO_PIPELINE, CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, "no pipeline");
		if (r->meshed)
			dd_draw_case(r, kind, DD_MESH, CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND, "a mesh pipeline bound");
		if (dd_indexed(kind)) {
			dd_draw_case(r, kind, DD_NO_INDEX, CR_RESULT_GPU_NO_INDEX_BUFFER, "no index buffer");
			dd_draw_case(r, kind, DD_BAD_INDEX, CR_RESULT_GPU_NO_INDEX_BUFFER, "an R8_UINT index buffer, which records nothing");
		}
		dd_draw_case(r, kind, DD_ALL_BOUND, CR_SUCCESS, "everything bound");
	}
	dd_list_type(r, r->copy_allocator, r->copy_cmd, false, "a COPY list");
	dd_list_type(r, r->compute_allocator, r->compute_cmd, false, "a COMPUTE list");
	if (!r->copy_cmd)
		printf("crgpu_objects_test: draw checks: no room for a compute and a copy queue, their list types' cases skipped (%s)\n", r->name);
	printf("crgpu_objects_test: objects_draw_refusals: every draw refused in order, nothing drawn, and accepted with all bound (%s)\n", r->name);
}

// Test 2: the events a draw's state ends at.
static void dd_test_draw_events(dd_run *r) {
	const char *test = "objects_draw_events";
	char label[160];
	// A pipeline bound in an earlier pass.
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	dd_pass(r, cmd, true, false);
	dd_bind(r, cmd);
	crgpu_command_list_end_rendering(cmd);
	dd_pass(r, cmd, true, false);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->binding);
	snprintf(label, sizeof(label), "a pipeline bound in an earlier pass (%s)", r->name);
	if (dd_is(crgpu_command_list_draw(cmd, DD_QUAD, 0), CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, test, label)) {
		dd_bind(r, cmd);
		dd_draw_pixel0(cmd);
		crgpu_command_list_end_rendering(cmd);
		dd_close(r, cmd, true);
		dd_mask_is(r, 1u, test, label);
	} else {
		crgpu_command_list_end_rendering(cmd);
		dd_drop(cmd);
	}
	// A pipeline bound outside any pass, then a pass.
	cmd = dd_open(r, r->allocator, r->cmd);
	crgpu_command_list_bind_graphics_pipeline(cmd, r->vertex);
	dd_pass(r, cmd, true, false);
	crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->binding);
	snprintf(label, sizeof(label), "a pipeline bound outside any pass (%s)", r->name);
	if (dd_is(crgpu_command_list_draw(cmd, DD_QUAD, 0), CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, test, label)) {
		dd_bind(r, cmd);
		dd_draw_pixel0(cmd);
		crgpu_command_list_end_rendering(cmd);
		dd_close(r, cmd, true);
		dd_mask_is(r, 1u, test, label);
	} else {
		crgpu_command_list_end_rendering(cmd);
		dd_drop(cmd);
	}
	// A compute bind inside the pass records nothing: the draw after it is
	// accepted and draws with the graphics pipeline.
	cmd = dd_open(r, r->allocator, r->cmd);
	dd_pass(r, cmd, true, false);
	dd_bind(r, cmd);
	crgpu_command_list_bind_compute_pipeline(cmd, r->count);
	snprintf(label, sizeof(label), "a compute bind inside the pass (%s)", r->name);
	if (dd_is(crgpu_command_list_draw(cmd, DD_QUAD, 0), CR_SUCCESS, test, label)) {
		crgpu_command_list_end_rendering(cmd);
		dd_close(r, cmd, true);
		dd_mask_is(r, DD_ALL, test, label);
	} else {
		crgpu_command_list_end_rendering(cmd);
		dd_drop(cmd);
	}
#if CRGPU_EXT_BUNDLES
	// A bundle executed: the pipeline and the index buffer end. The bundle
	// draws pixel 15; the refused draws would cover every pixel; a later
	// pass draws pixel 0 by index once both are bound again.
	if (r->bundle) {
		CHECK(crgpu_command_allocator_reset(r->bundle_allocator) == CR_SUCCESS);
		crgpu_bundle_inheritance_desc inherit;
		memset(&inherit, 0, sizeof(inherit));
		inherit.base.type                   = CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC;
		inherit.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
		inherit.color_attachment_count      = 1;
		inherit.depth_format                = CRGPU_FORMAT_UNKNOWN;
		inherit.viewport                    = (CRGPU_VIEWPORT){0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE, 0.0f, 1.0f};
		inherit.scissor_rect                = (CRGPU_SCISSOR_RECT){0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE};
		crgpu_command_list_begin_bundle(r->bundle, &inherit);
		dd_bind(r, r->bundle);
		CHECK(crgpu_command_list_draw(r->bundle, DD_QUAD, DD_QUAD * (1 + 15)) == CR_SUCCESS);
		crgpu_command_list_end(r->bundle);
		cmd = dd_open(r, r->allocator, r->cmd);
		crgpu_command_list_set_index_buffer(cmd, r->indices, 0, DD_QUAD * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
		dd_pass(r, cmd, true, true);
		dd_bind(r, cmd);
		crgpu_command_list_execute_bundle(cmd, r->bundle);
		snprintf(label, sizeof(label), "a draw after a bundle (%s)", r->name);
		bool refused = dd_is(crgpu_command_list_draw(cmd, DD_QUAD, 0), CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, test, label);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->vertex);
		snprintf(label, sizeof(label), "an indexed draw after a bundle, the pipeline bound again (%s)", r->name);
		refused = dd_is(crgpu_command_list_draw_indexed(cmd, DD_QUAD, 0, 0), CR_RESULT_GPU_NO_INDEX_BUFFER, test, label) && refused;
		crgpu_command_list_end_rendering(cmd);
		if (refused) {
			dd_pass(r, cmd, false, false);
			dd_bind(r, cmd);
			snprintf(label, sizeof(label), "an indexed draw in the next pass, the index buffer not bound again (%s)", r->name);
			refused = dd_is(crgpu_command_list_draw_indexed(cmd, DD_QUAD, 0, 0), CR_RESULT_GPU_NO_INDEX_BUFFER, test, label);
			crgpu_command_list_set_index_buffer(cmd, r->indices, 0, DD_QUAD * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
			CHECK(crgpu_command_list_draw_indexed(cmd, DD_QUAD, 0, (int32_t)DD_QUAD) == CR_SUCCESS);
			crgpu_command_list_end_rendering(cmd);
		}
		if (refused) {
			dd_close(r, cmd, true);
			dd_mask_is(r, 1u | 1u << 15, test, "a bundle executed");
		} else {
			dd_drop(cmd);
		}
	}
#endif
	printf("crgpu_objects_test: objects_draw_events: an earlier pass, a bind outside a pass, a compute bind in the pass%s (%s)\n",
	       CRGPU_EXT_BUNDLES ? ", a bundle" : "", r->name);
}

// Test 3.
typedef enum dd_where {
	DD_LIST,      // the DIRECT list, the counter bound
	DD_NULL,      // NULL for the list, the counter bound
	DD_IN_PASS,   // the counter bound, then inside a pass
	DD_UNBOUND,   // nothing bound
} dd_where;

static void dd_dispatch_case(dd_run *r, dd_where where, uint32_t x, uint32_t y, uint32_t z, CR_RESULT want, const char *what) {
	const char *test       = "objects_dispatch_refusals";
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	if (where != DD_UNBOUND)
		dd_bind_count(r, cmd);
	if (where == DD_IN_PASS)
		dd_pass(r, cmd, true, false);
	const CR_RESULT got = crgpu_command_list_dispatch(where == DD_NULL ? NULL : cmd, x, y, z);
	if (where == DD_IN_PASS)
		crgpu_command_list_end_rendering(cmd);
	++r->cases;
	char label[160];
	snprintf(label, sizeof(label), "%s (%s)", what, r->name);
	if (!dd_is(got, want, test, label)) {
		dd_drop(cmd);
		return;
	}
	dd_bind_count(r, cmd);
	CHECK(crgpu_command_list_dispatch(cmd, 1, 1, 1) == CR_SUCCESS);
	dd_close(r, cmd, false);
	dd_counter_is(r, want == CR_SUCCESS ? x * y * z + 1u : 1u, test, label);
}

static void dd_test_dispatch_refusals(dd_run *r) {
	dd_dispatch_case(r, DD_NULL, 2, 1, 1, CR_RESULT_GPU_INVALID_COMMAND_LIST, "cmd NULL");
	dd_dispatch_case(r, DD_IN_PASS, 2, 1, 1, CR_RESULT_GPU_COMMAND_INSIDE_RENDERING, "inside a pass");
	dd_dispatch_case(r, DD_UNBOUND, 2, 1, 1, CR_RESULT_GPU_NO_COMPUTE_PIPELINE, "no compute pipeline");
	dd_dispatch_case(r, DD_LIST, 65536, 1, 1, CR_RESULT_GPU_DISPATCH_GROUP_COUNT, "x 65536");
	dd_dispatch_case(r, DD_LIST, 1, 65536, 1, CR_RESULT_GPU_DISPATCH_GROUP_COUNT, "y 65536");
	dd_dispatch_case(r, DD_LIST, 1, 1, 65536, CR_RESULT_GPU_DISPATCH_GROUP_COUNT, "z 65536");
	dd_dispatch_case(r, DD_LIST, 65535, 1, 1, CR_SUCCESS, "x 65535");
	// Two wrong at once: the earlier check's code.
	dd_dispatch_case(r, DD_IN_PASS, 65536, 1, 1, CR_RESULT_GPU_COMMAND_INSIDE_RENDERING, "inside a pass, x 65536");
	dd_dispatch_case(r, DD_UNBOUND, 65536, 1, 1, CR_RESULT_GPU_NO_COMPUTE_PIPELINE, "no pipeline, x 65536");
	dd_list_type(r, r->copy_allocator, r->copy_cmd, false, "a COPY list");
#if CRGPU_EXT_BUNDLES
	dd_list_type(r, r->bundle_allocator, r->bundle, true, "a bundle");
#endif
	printf("crgpu_objects_test: objects_dispatch_refusals: every dispatch refused in order, nothing counted; 65535 accepted (%s)\n", r->name);
}

// Test 4 (and 12): what ends a compute pipeline's binding.
typedef enum dd_event {
	DD_EVENT_COPY,
	DD_EVENT_BLIT,
	DD_EVENT_CLEAR,
	DD_EVENT_LABEL_BEGUN,
	DD_EVENT_LABEL_ENDED,
	DD_EVENT_BUILD,
	DD_EVENT_PASS,
	DD_EVENT_GRAPHICS_BIND,
	DD_EVENT_BEGIN,
	DD_EVENTS,
} dd_event;

static const char *const dd_event_names[DD_EVENTS] = {"a copy", "a blit", "a clear outside a pass", "a label begun", "a label ended",
                                                      "an acceleration structure build", "a pass", "a graphics bind in a pass",
                                                      "crgpu_command_list_begin()"};

static void dd_event_case(dd_run *r, dd_event event, const char *test) {
	crgpu_command_list cmd = r->cmd;
	if (event == DD_EVENT_BEGIN) {
		// Bound in a recording begun again: the second begin drops it.
		CHECK(crgpu_command_allocator_reset(r->allocator) == CR_SUCCESS);
		crgpu_command_list_begin(cmd);
		dd_bind_count(r, cmd);
		crgpu_command_list_end(cmd);
		crgpu_command_list_begin(cmd);
		di_buffer_barrier(cmd, r->words, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(cmd, r->start, r->words, 0, 0, sizeof(uint32_t));
		di_buffer_barrier(cmd, r->words, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
		crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	} else {
		cmd = dd_open(r, r->allocator, r->cmd);
		if (event == DD_EVENT_LABEL_ENDED)
			crgpu_command_list_begin_debug_label(cmd, "draw dispatch checks");
		dd_bind_count(r, cmd);
	}
	switch (event) {
	case DD_EVENT_COPY:
		crgpu_command_list_copy_buffer(cmd, r->copy_src, r->copy_dst, 0, 0, 16);
		break;
	case DD_EVENT_BLIT: {
		crgpu_command_list_image_barrier_view(cmd, r->blit_src_view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		crgpu_image_blit_desc blit;
		memset(&blit, 0, sizeof(blit));
		blit.src_array_layer_count = 1;
		blit.src_x1                = DD_SIZE;
		blit.src_y1                = DD_SIZE;
		blit.src_z1                = 1;
		blit.dst_array_layer_count = 1;
		blit.dst_x1                = DD_SIZE;
		blit.dst_y1                = DD_SIZE;
		blit.dst_z1                = 1;
		blit.filter                = CRGPU_FILTER_NEAREST;
		crgpu_command_list_blit_image(cmd, r->blit_src, r->target, &blit);
		crgpu_command_list_image_barrier_view(cmd, r->target_view, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		break;
	}
	case DD_EVENT_CLEAR:
		crgpu_command_list_clear_color_attachment(cmd, r->target_view, 0.0f, 0.0f, 0.0f, 0.0f, DD_SIZE, DD_SIZE);
		break;
	case DD_EVENT_LABEL_BEGUN:
		crgpu_command_list_begin_debug_label(cmd, "draw dispatch checks");
		break;
	case DD_EVENT_LABEL_ENDED:
		crgpu_command_list_end_debug_label(cmd);
		break;
	case DD_EVENT_BUILD: {
#if CRGPU_EXT_RAY_QUERY
		const crgpu_acceleration_structure_build build =
		    rq_build(CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD, &r->rq_inputs, NULL, r->rq_bottom, r->rq_scratch, 0);
		CHECK(crgpu_command_list_build_acceleration_structures(cmd, &build, 1) == CR_SUCCESS);
#endif
		break;
	}
	case DD_EVENT_PASS:
		dd_pass(r, cmd, true, false);
		crgpu_command_list_end_rendering(cmd);
		break;
	case DD_EVENT_GRAPHICS_BIND:
		dd_pass(r, cmd, true, false);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->vertex);
		crgpu_command_list_end_rendering(cmd);
		break;
	default:
		break;
	}
	char label[160];
	snprintf(label, sizeof(label), "a dispatch after %s (%s)", dd_event_names[event], r->name);
	const CR_RESULT got = crgpu_command_list_dispatch(cmd, 2, 1, 1);
	if (event == DD_EVENT_LABEL_BEGUN)
		crgpu_command_list_end_debug_label(cmd);
	++r->cases;
	if (!dd_is(got, CR_RESULT_GPU_NO_COMPUTE_PIPELINE, test, label)) {
		dd_drop(cmd);
		return;
	}
	dd_bind_count(r, cmd);
	CHECK(crgpu_command_list_dispatch(cmd, 1, 1, 1) == CR_SUCCESS);
	dd_close(r, cmd, false);
	dd_counter_is(r, 1u, test, label);
}

static void dd_test_dispatch_events(dd_run *r) {
	for (uint32_t e = 0; e < DD_EVENTS; ++e) {
		if (e == DD_EVENT_BUILD) {
#if CRGPU_EXT_RAY_QUERY
			if (!r->rq_bottom)
				continue;
#else
			continue;
#endif
		}
		dd_event_case(r, (dd_event)e, "objects_dispatch_events");
	}
	printf("crgpu_objects_test: objects_dispatch_events: each event ended the compute pipeline's binding%s (%s)\n",
	       (r->features & CRGPU_FEATURE_RAY_QUERY) ? ", a build included" : "; no ray queries, the build's case skipped", r->name);
}

// Test 12.
static void dd_test_clear_record(dd_run *r) {
	dd_event_case(r, DD_EVENT_CLEAR, "objects_clear_record");
	printf("crgpu_objects_test: objects_clear_record: a clear outside a pass ended the compute pipeline's binding (%s)\n", r->name);
}

// Test 5: the indirect dispatch's pipeline check, in its place.
static void dd_indirect_dispatch_case(dd_run *r, dd_where where, crgpu_buffer buffer, CR_RESULT want, const char *what) {
	const char *test       = "objects_dispatch_indirect_pipeline";
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	if (where != DD_UNBOUND)
		dd_bind_count(r, cmd);
	if (where == DD_IN_PASS)
		dd_pass(r, cmd, true, false);
	const CR_RESULT got = crgpu_command_list_dispatch_indirect(cmd, buffer, 0);
	if (where == DD_IN_PASS)
		crgpu_command_list_end_rendering(cmd);
	++r->cases;
	char label[160];
	snprintf(label, sizeof(label), "%s (%s)", what, r->name);
	if (!dd_is(got, want, test, label)) {
		dd_drop(cmd);
		return;
	}
	dd_bind_count(r, cmd);
	CHECK(crgpu_command_list_dispatch(cmd, 1, 1, 1) == CR_SUCCESS);
	dd_close(r, cmd, false);
	dd_counter_is(r, want == CR_SUCCESS ? 3u : 1u, test, label);
}

static void dd_test_dispatch_indirect_pipeline(dd_run *r) {
	dd_indirect_dispatch_case(r, DD_UNBOUND, r->dargs, CR_RESULT_GPU_NO_COMPUTE_PIPELINE, "no compute pipeline");
	dd_indirect_dispatch_case(r, DD_IN_PASS, r->dargs, CR_RESULT_GPU_COMMAND_INSIDE_RENDERING, "inside a pass, before the pipeline");
	dd_indirect_dispatch_case(r, DD_UNBOUND, r->storage, CR_RESULT_GPU_NO_COMPUTE_PIPELINE, "no pipeline, before the usage");
	dd_indirect_dispatch_case(r, DD_LIST, r->dargs, CR_SUCCESS, "the counter bound: {2, 1, 1}");
	printf("crgpu_objects_test: objects_dispatch_indirect_pipeline: no compute pipeline refused after the pass, before the usage (%s)\n",
	       r->name);
}

#if CRGPU_EXT_MESH_SHADING
// Test 6.
static void dd_mesh_case(dd_run *r, dd_bound setup, bool pass, uint32_t x, uint32_t y, uint32_t z, CR_RESULT want, const char *what) {
	const char *test       = "objects_mesh_refusals";
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	dd_pass(r, cmd, true, false);
	if (setup == DD_MESH) {
		crgpu_command_list_bind_graphics_pipeline(cmd, r->meshed);
		crgpu_command_list_push_graphics_constants(cmd, r->meshed, 0, sizeof(dd_white), dd_white);
	} else if (setup == DD_ALL_BOUND) {
		dd_bind(r, cmd);
	}
	if (!pass)
		crgpu_command_list_end_rendering(cmd);
	const CR_RESULT got = crgpu_command_list_dispatch_mesh(cmd, x, y, z);
	if (pass)
		crgpu_command_list_end_rendering(cmd);
	++r->cases;
	char label[160];
	snprintf(label, sizeof(label), "%s (%s)", what, r->name);
	if (!dd_is(got, want, test, label)) {
		dd_drop(cmd);
		return;
	}
	dd_close(r, cmd, true);
	dd_mask_is(r, want == CR_SUCCESS && x * y * z ? DD_ALL : 0u, test, label);
}

static void dd_test_mesh_refusals(dd_run *r) {
	if (!(r->features & CRGPU_FEATURE_MESH_SHADING)) {
		crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
		dd_pass(r, cmd, true, false);
		dd_bind(r, cmd);
		char label[160];
		snprintf(label, sizeof(label), "a device without mesh shading (%s)", r->name);
		dd_is(crgpu_command_list_dispatch_mesh(cmd, 1, 1, 1), CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED, "objects_mesh_refusals", label);
		crgpu_command_list_end_rendering(cmd);
		dd_drop(cmd);
		++r->cases;
		printf("crgpu_objects_test: objects_mesh_refusals: refused on a device without mesh shading (%s)\n", r->name);
		return;
	}
	if (!r->meshed)
		return;
	dd_mesh_case(r, DD_MESH, false, 1, 1, 1, CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING, "outside a pass");
	dd_mesh_case(r, DD_NO_PIPELINE, true, 1, 1, 1, CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, "no pipeline");
	dd_mesh_case(r, DD_ALL_BOUND, true, 1, 1, 1, CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND, "a vertex pipeline bound");
	dd_mesh_case(r, DD_MESH, true, 65536, 1, 1, CR_RESULT_GPU_DISPATCH_GROUP_COUNT, "x 65536");
	dd_mesh_case(r, DD_MESH, true, 1, 1, 65536, CR_RESULT_GPU_DISPATCH_GROUP_COUNT, "z 65536");
	dd_mesh_case(r, DD_MESH, true, 1025, 1, 1, CR_RESULT_GPU_DISPATCH_GROUP_COUNT, "a product of 1025");
	dd_mesh_case(r, DD_MESH, true, 5, 205, 1, CR_RESULT_GPU_DISPATCH_GROUP_COUNT, "5 x 205, a product of 1025");
	dd_mesh_case(r, DD_MESH, true, 1024, 1, 1, CR_SUCCESS, "a product of 1024");
	dd_mesh_case(r, DD_NO_PIPELINE, false, 65536, 1, 1, CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING, "outside a pass, x 65536");
	dd_list_type(r, r->compute_allocator, r->compute_cmd, false, "a COMPUTE list");
#if CRGPU_EXT_BUNDLES
	dd_list_type(r, r->bundle_allocator, r->bundle, true, "a bundle");
#endif
	printf("crgpu_objects_test: objects_mesh_refusals: every mesh dispatch refused in order, nothing drawn; 1024 accepted (%s)\n", r->name);
}
#endif

// Test 7: one indirect draw of [kind] in a pass with everything bound
// (unless [setup] says otherwise), from [buffer] at [offset].
static void dd_indirect_case(dd_run *r, dd_kind kind, dd_bound setup, crgpu_buffer buffer, uint64_t offset, uint32_t count, uint32_t stride,
                             CR_RESULT want, uint32_t drawn, const char *what) {
	const char *test       = "objects_draw_indirect_refusals";
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	if (setup != DD_NO_INDEX)
		crgpu_command_list_set_index_buffer(cmd, r->indices, 0, DD_QUAD * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
	dd_pass(r, cmd, true, false);
	if (setup == DD_NO_PIPELINE)
		crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->binding);
	else
		dd_bind(r, cmd);
	if (setup == DD_OUTSIDE)
		crgpu_command_list_end_rendering(cmd);
	crgpu_command_list list = setup == DD_NULL_LIST ? NULL : cmd;
	const CR_RESULT got     = kind == DD_DRAW_INDIRECT ? crgpu_command_list_draw_indirect(list, buffer, offset, count, stride)
	                                                   : crgpu_command_list_draw_indexed_indirect(list, buffer, offset, count, stride);
	if (setup != DD_OUTSIDE)
		crgpu_command_list_end_rendering(cmd);
	++r->cases;
	char label[200];
	snprintf(label, sizeof(label), "%s, %s (%s)", dd_kind_names[kind], what, r->name);
	if (!dd_is(got, want, test, label)) {
		dd_drop(cmd);
		return;
	}
	dd_close(r, cmd, true);
	dd_mask_is(r, want == CR_SUCCESS ? drawn : 0u, test, label);
}

static void dd_test_draw_indirect_refusals(dd_run *r) {
	const CR_RESULT stride_code = CR_RESULT_GPU_INDIRECT_STRIDE, range = CR_RESULT_GPU_INDIRECT_RANGE;
	for (uint32_t k = DD_DRAW_INDIRECT; k <= DD_DRAW_INDEXED_INDIRECT; ++k) {
		const dd_kind kind      = (dd_kind)k;
		const bool indexed      = kind == DD_DRAW_INDEXED_INDIRECT;
		crgpu_buffer args       = indexed ? r->iargs : r->args;
		const uint32_t entry    = indexed ? (uint32_t)sizeof(crgpu_draw_indexed_indirect_args) : (uint32_t)sizeof(crgpu_draw_indirect_args);
		dd_indirect_case(r, kind, DD_NULL_LIST, args, 0, 1, entry, CR_RESULT_GPU_INVALID_COMMAND_LIST, 0, "cmd NULL");
		dd_indirect_case(r, kind, DD_ALL_BOUND, NULL, 0, 1, entry, CR_RESULT_GPU_INVALID_BUFFER, 0, "buffer NULL");
		dd_indirect_case(r, kind, DD_OUTSIDE, args, 0, 1, entry, CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING, 0, "outside a pass");
		dd_indirect_case(r, kind, DD_NO_PIPELINE, args, 0, 1, entry, CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, 0, "no pipeline");
		if (indexed)
			dd_indirect_case(r, kind, DD_NO_INDEX, args, 0, 1, entry, CR_RESULT_GPU_NO_INDEX_BUFFER, 0, "no index buffer");
		dd_indirect_case(r, kind, DD_ALL_BOUND, r->storage, 0, 1, entry, CR_RESULT_GPU_INVALID_BUFFER_USAGE, 0, "usage STORAGE alone");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 2, 1, entry, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, 0, "offset 2");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 6, 1, entry, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, 0, "offset 6");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 1, 0, stride_code, 0, "stride 0");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 1, 2, stride_code, 0, "stride 2");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 1, 12, stride_code, 0, "stride 12");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 1, entry + 2, stride_code, 0, "stride the entry + 2");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 1, entry, CR_SUCCESS, DD_ALL, "the tight stride");
		if (r->max_draw_count == 1) {
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 2, entry, CR_RESULT_GPU_INDIRECT_DRAW_COUNT, 0,
			                 "2 draws without CRGPU_FEATURE_MULTI_DRAW_INDIRECT");
		} else if (r->max_draw_count != UINT32_MAX) {
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, r->max_draw_count + 1, entry, CR_RESULT_GPU_INDIRECT_DRAW_COUNT, 0,
			                 "max_draw_indirect_count + 1");
		} else {
			printf("crgpu_objects_test: objects_draw_indirect_refusals: max_draw_indirect_count is UINT32_MAX, its + 1 not run (%s)\n", r->name);
		}
		// The range: a 64-byte buffer.
		if (indexed) {
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 40, 1, entry, CR_SUCCESS, DD_ALL, "offset 40, the last whole entry");
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 48, 1, entry, range, 0, "offset 48, 4 bytes past the end");
		} else {
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 48, 1, entry, CR_SUCCESS, DD_ALL, "offset 48, the last whole entry");
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 52, 1, entry, range, 0, "offset 52, 4 bytes past the end");
		}
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 64, 1, entry, range, 0, "offset 64");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, UINT64_MAX - 3, 1, entry, range, 0, "offset UINT64_MAX - 3, no wrap");
		if (r->max_draw_count >= 3) {
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 3, 32, range, 0, "3 draws at stride 32 from 0, past 64 bytes");
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, 3, UINT32_MAX - 3, range, 0, "3 draws at stride 2^32 - 4, no wrap");
		}
		// Two wrong at once, each adjacent pair: the earlier check's code.
		dd_indirect_case(r, kind, DD_NULL_LIST, NULL, 0, 1, entry, CR_RESULT_GPU_INVALID_COMMAND_LIST, 0, "cmd and buffer NULL");
		dd_indirect_case(r, kind, DD_OUTSIDE, NULL, 0, 1, entry, CR_RESULT_GPU_INVALID_BUFFER, 0, "buffer NULL, outside a pass");
		dd_indirect_case(r, kind, DD_OUTSIDE, args, 0, 1, entry, CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING, 0, "outside a pass");
		dd_indirect_case(r, kind, DD_NO_PIPELINE, r->storage, 0, 1, entry, CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, 0, "no pipeline, usage missing");
		if (indexed)
			dd_indirect_case(r, kind, DD_NO_INDEX, r->storage, 0, 1, entry, CR_RESULT_GPU_NO_INDEX_BUFFER, 0, "no index buffer, usage missing");
		dd_indirect_case(r, kind, DD_ALL_BOUND, r->storage, 2, 1, entry, CR_RESULT_GPU_INVALID_BUFFER_USAGE, 0, "usage missing, offset 2");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 2, 1, 2, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, 0, "offset 2, stride 2");
		dd_indirect_case(r, kind, DD_ALL_BOUND, args, 0, r->max_draw_count == 1 ? 2 : 1, 2, stride_code, 0, "stride 2, the count too");
		if (r->max_draw_count == 1)
			dd_indirect_case(r, kind, DD_ALL_BOUND, args, 64, 2, entry, CR_RESULT_GPU_INDIRECT_DRAW_COUNT, 0, "2 draws, past the end");
	}
	if (r->max_draw_count >= 3) {
		// Accepted: three draws at stride 32 writing pixels 1, 6 and 11.
		dd_indirect_case(r, DD_DRAW_INDIRECT, DD_ALL_BOUND, r->big_args, 0, 3, 32, CR_SUCCESS, 1u << 1 | 1u << 6 | 1u << 11,
		                 "3 draws at stride 32");
	} else {
		printf("crgpu_objects_test: objects_draw_indirect_refusals: one draw a call on this device, the three at stride 32 not run (%s)\n",
		       r->name);
	}
	printf("crgpu_objects_test: objects_draw_indirect_refusals: both indirect draws refused in the header's order, nothing drawn (%s)\n",
	       r->name);
}

// Test 8: a count of 0 in each call.
static void dd_test_zero_counts(dd_run *r) {
	const char *test       = "objects_zero_counts";
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	crgpu_command_list_set_index_buffer(cmd, r->indices, 0, DD_QUAD * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
	dd_pass(r, cmd, true, false);
	dd_bind(r, cmd);
	CHECK(crgpu_command_list_draw(cmd, 0, 0) == CR_SUCCESS);
	CHECK(crgpu_command_list_draw_indexed(cmd, 0, 0, 0) == CR_SUCCESS);
	CHECK(crgpu_command_list_draw_instanced(cmd, 0, 1, 0, 0) == CR_SUCCESS);
	CHECK(crgpu_command_list_draw_instanced(cmd, DD_QUAD, 0, 0, 0) == CR_SUCCESS);
	CHECK(crgpu_command_list_draw_indexed_instanced(cmd, 0, 1, 0, 0, 0) == CR_SUCCESS);
	CHECK(crgpu_command_list_draw_indexed_instanced(cmd, DD_QUAD, 0, 0, 0, 0) == CR_SUCCESS);
	CHECK(crgpu_command_list_draw_indirect(cmd, r->args, 0, 0, sizeof(crgpu_draw_indirect_args)) == CR_SUCCESS);
	CHECK(crgpu_command_list_draw_indexed_indirect(cmd, r->iargs, 0, 0, sizeof(crgpu_draw_indexed_indirect_args)) == CR_SUCCESS);
	// Every check still runs at 0: a bad stride with no draws is refused.
	CHECK(crgpu_command_list_draw_indirect(cmd, r->args, 0, 0, 2) == CR_RESULT_GPU_INDIRECT_STRIDE);
	crgpu_command_list_end_rendering(cmd);
#if CRGPU_EXT_MESH_SHADING
	if (r->meshed) {
		// Cleared again, to the value the first pass cleared to: a pass
		// whose calls all record nothing still has its clear to do (Metal's
		// validation, with warnings fatal, stops at a render encoder with no
		// work).
		dd_pass(r, cmd, true, false);
		crgpu_command_list_bind_graphics_pipeline(cmd, r->meshed);
		crgpu_command_list_push_graphics_constants(cmd, r->meshed, 0, sizeof(dd_white), dd_white);
		CHECK(crgpu_command_list_dispatch_mesh(cmd, 0, 1, 1) == CR_SUCCESS);
		CHECK(crgpu_command_list_dispatch_mesh(cmd, 1, 0, 1) == CR_SUCCESS);
		CHECK(crgpu_command_list_dispatch_mesh(cmd, 1, 1, 0) == CR_SUCCESS);
		CHECK(crgpu_command_list_dispatch_mesh(cmd, 0, 65536, 1) == CR_RESULT_GPU_DISPATCH_GROUP_COUNT);
		crgpu_command_list_end_rendering(cmd);
	}
#endif
	dd_bind_count(r, cmd);
	CHECK(crgpu_command_list_dispatch(cmd, 0, 1, 1) == CR_SUCCESS);
	CHECK(crgpu_command_list_dispatch(cmd, 1, 0, 1) == CR_SUCCESS);
	CHECK(crgpu_command_list_dispatch(cmd, 1, 1, 0) == CR_SUCCESS);
	CHECK(crgpu_command_list_dispatch(cmd, 0, 65536, 1) == CR_RESULT_GPU_DISPATCH_GROUP_COUNT);
	CHECK(crgpu_command_list_dispatch_indirect(cmd, r->dargs, 12) == CR_SUCCESS);
	dd_close(r, cmd, true);
	r->cases += 14;
	char label[160];
	snprintf(label, sizeof(label), "a 0 in each call (%s)", r->name);
	dd_mask_is(r, 0u, test, label);
	dd_counter_is(r, 0u, test, label);
	printf("crgpu_objects_test: objects_zero_counts: a 0 in each of the calls recorded nothing and succeeded (%s)\n", r->name);
}

#if CRGPU_EXT_DRAW_INDIRECT_COUNT
// ---- Indirect draws with a count from the GPU (card S91) --------------------
//
// crgpu_draw_indirect_count_draft.h's tests 2 to 8, on the draw checks'
// device and target: entry i draws pixel i's quad (pixels 0 to 3, the top
// row), so the pixels drawn say how many draws ran. A count the compute
// pass writes is the group counter's word (r->words), moved to
// INDIRECT_ARGUMENT before the pass and back after it.

typedef struct dc_call {
	bool indexed;
	crgpu_buffer buffer;
	uint64_t offset;
	crgpu_buffer count_buffer;
	uint64_t count_offset;
	uint32_t max;
	uint32_t stride;
} dc_call;

static CR_RESULT dc_record(crgpu_command_list cmd, const dc_call *c) {
	if (c->indexed)
		return crgpu_command_list_draw_indexed_indirect_count(cmd, c->buffer, c->offset, c->count_buffer, c->count_offset, c->max, c->stride);
	return crgpu_command_list_draw_indirect_count(cmd, c->buffer, c->offset, c->count_buffer, c->count_offset, c->max, c->stride);
}

// The tight entries of [indexed]'s kind from 0, the count at [count_offset]
// in [count_buffer], at most [max].
static dc_call dc_tight(dd_run *r, bool indexed, crgpu_buffer count_buffer, uint64_t count_offset, uint32_t max) {
	dc_call c = {indexed,
	             indexed ? r->icargs : r->cargs,
	             0,
	             count_buffer,
	             count_offset,
	             max,
	             indexed ? (uint32_t)sizeof(crgpu_draw_indexed_indirect_args) : (uint32_t)sizeof(crgpu_draw_indirect_args)};
	return c;
}

// Pixels 0 to n - 1, n the smaller of [count] and [max].
static uint32_t dc_first(uint32_t count, uint32_t max) {
	const uint32_t n = count < max ? count : max;
	return n >= 4 ? 0xFu : (1u << n) - 1u;
}

static uint32_t dc_max(dd_run *r, uint32_t want) { return want < r->max_draw_count ? want : r->max_draw_count; }

// One count draw in the DIRECT list with what [setup] leaves bound, the
// counter first counted to [groups] by the compute pass.
static void dc_case(dd_run *r, dd_bound setup, const dc_call *call, uint32_t groups, CR_RESULT want, uint32_t drawn, const char *what) {
	const char *test       = "objects_draw_indirect_count";
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	if (groups) {
		dd_bind_count(r, cmd);
		CHECK(crgpu_command_list_dispatch(cmd, groups, 1, 1) == CR_SUCCESS);
	}
	di_buffer_barrier(cmd, r->words, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT);
	if (setup != DD_NO_INDEX)
		crgpu_command_list_set_index_buffer(cmd, r->indices, 0, DD_QUAD * sizeof(uint16_t), CRGPU_FORMAT_R16_UINT);
	dd_pass(r, cmd, true, false);
	if (setup == DD_MESH)
		crgpu_command_list_bind_graphics_pipeline(cmd, r->meshed);
	else if (setup == DD_NO_PIPELINE)
		crgpu_command_list_set_vertex_buffers(cmd, 0, 1, &r->binding);
	else
		dd_bind(r, cmd);
	if (setup == DD_OUTSIDE)
		crgpu_command_list_end_rendering(cmd);
	const CR_RESULT got = dc_record(setup == DD_NULL_LIST ? NULL : cmd, call);
	if (setup != DD_OUTSIDE)
		crgpu_command_list_end_rendering(cmd);
	di_buffer_barrier(cmd, r->words, CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	++r->cases;
	char label[200];
	snprintf(label, sizeof(label), "%s, %s (%s)", call->indexed ? "draw_indexed_indirect_count" : "draw_indirect_count", what, r->name);
	if (!dd_is(got, want, test, label)) {
		dd_drop(cmd);
		return;
	}
	dd_close(r, cmd, true);
	dd_mask_is(r, want == CR_SUCCESS ? drawn : 0u, test, label);
	if (groups)
		dd_counter_is(r, groups, test, label);
}

// Both calls on a COPY and a COMPUTE list: the type's code, and a NULL
// buffer's before it.
static void dc_list_types(dd_run *r) {
	crgpu_command_allocator allocators[2] = {r->copy_allocator, r->compute_allocator};
	crgpu_command_list lists[2]           = {r->copy_cmd, r->compute_cmd};
	static const char *const names[2]     = {"a COPY list", "a COMPUTE list"};
	char label[200];
	for (uint32_t l = 0; l < 2; ++l) {
		if (!lists[l])
			continue;
		CHECK(crgpu_command_allocator_reset(allocators[l]) == CR_SUCCESS);
		crgpu_command_list_begin(lists[l]);
		for (uint32_t k = 0; k < 2; ++k) {
			dc_call c = dc_tight(r, k == 1, r->counts, 0, 1);
			snprintf(label, sizeof(label), "%s on %s (%s)", k ? "draw_indexed_indirect_count" : "draw_indirect_count", names[l], r->name);
			dd_is(dc_record(lists[l], &c), CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE, "objects_draw_indirect_count", label);
			c.count_buffer = NULL;
			snprintf(label, sizeof(label), "%s on %s, the count buffer NULL (%s)", k ? "draw_indexed_indirect_count" : "draw_indirect_count",
			         names[l], r->name);
			dd_is(dc_record(lists[l], &c), CR_RESULT_GPU_INVALID_BUFFER, "objects_draw_indirect_count", label);
			r->cases += 2;
		}
		crgpu_command_list_end(lists[l]);
	}
}

// Test 1's refusal, on a device created without the feature: after the
// handles and the list's type, before the pass.
static void dc_test_no_feature(dd_run *r) {
	const CR_RESULT none = CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED;
	for (uint32_t k = 0; k < 2; ++k) {
		const dc_call c = dc_tight(r, k == 1, r->counts, 8, 1);
		dc_case(r, DD_ALL_BOUND, &c, 0, none, 0, "a device without CRGPU_FEATURE_DRAW_INDIRECT_COUNT");
		dc_case(r, DD_OUTSIDE, &c, 0, none, 0, "no feature, outside a pass");
		dc_case(r, DD_NO_PIPELINE, &c, 0, none, 0, "no feature, no pipeline");
		dc_call n = c;
		n.count_buffer = NULL;
		dc_case(r, DD_ALL_BOUND, &n, 0, CR_RESULT_GPU_INVALID_BUFFER, 0, "no feature, the count buffer NULL");
	}
	dc_list_types(r);
	printf("crgpu_objects_test: objects_draw_indirect_count: both count draws refused without the feature, nothing drawn (%s)\n", r->name);
}

static void dc_test_draws(dd_run *r) {
	for (uint32_t k = 0; k < 2; ++k) {
		const bool indexed = k == 1;
		// Test 2: a count of 2 from the compute pass, at most 4.
		dc_call c = dc_tight(r, indexed, r->words, 0, dc_max(r, 4));
		dc_case(r, DD_ALL_BOUND, &c, 2, CR_SUCCESS, dc_first(2, c.max), "a count of 2 from a compute pass, at most 4");
		// Test 3: a count of 9, at most 3: the GPU's clamp.
		c = dc_tight(r, indexed, r->counts, 0, dc_max(r, 3));
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_SUCCESS, dc_first(9, c.max), "a count of 9, at most 3");
		if (indexed)
			continue;
		// Test 4: a count of 0; a maximum of 0.
		c = dc_tight(r, false, r->counts, 4, dc_max(r, 4));
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_SUCCESS, 0, "a count of 0");
		c = dc_tight(r, false, r->counts, 0, 0);
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_SUCCESS, 0, "a maximum of 0");
		c.offset = 64;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_SUCCESS, 0, "a maximum of 0, no entry within the buffer");
		c.offset       = 0;
		c.count_offset = 12;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INDIRECT_RANGE, 0, "a maximum of 0, the count at size - 2");
		c.count_offset = 2;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, 0, "a maximum of 0, the count at 2");
		// Test 5: the count in the entries' buffer after them, stride 32.
		const dc_call shared = {false, r->cargs32, 0, r->cargs32, 128, dc_max(r, 4), 32};
		dc_case(r, DD_ALL_BOUND, &shared, 0, CR_SUCCESS, dc_first(3, shared.max), "the count after the entries, stride 32");
	}
	printf("crgpu_objects_test: objects_draw_indirect_count: counts from a compute pass and from the CPU, clamped to the maximum (%s)\n",
	       r->name);
}

// Test 7: every refusal in the contract's order, the arguments before each
// valid.
static void dc_test_refusals(dd_run *r) {
	const CR_RESULT range = CR_RESULT_GPU_INDIRECT_RANGE, stride_code = CR_RESULT_GPU_INDIRECT_STRIDE;
	for (uint32_t k = 0; k < 2; ++k) {
		const bool indexed    = k == 1;
		const dc_call good    = dc_tight(r, indexed, r->counts, 8, 1);
		const uint64_t size   = indexed ? 80 : 64;
		dc_call c             = good;
		dc_case(r, DD_NULL_LIST, &c, 0, CR_RESULT_GPU_INVALID_COMMAND_LIST, 0, "cmd NULL");
		c.buffer = NULL;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INVALID_BUFFER, 0, "buffer NULL");
		c              = good;
		c.count_buffer = NULL;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INVALID_BUFFER, 0, "count buffer NULL");
		c = good;
		dc_case(r, DD_OUTSIDE, &c, 0, CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING, 0, "outside a pass");
		dc_case(r, DD_NO_PIPELINE, &c, 0, CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, 0, "no pipeline");
		if (r->meshed)
			dc_case(r, DD_MESH, &c, 0, CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND, 0, "a mesh pipeline bound");
		if (indexed)
			dc_case(r, DD_NO_INDEX, &c, 0, CR_RESULT_GPU_NO_INDEX_BUFFER, 0, "no index buffer");
		c.buffer = r->storage;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INVALID_BUFFER_USAGE, 0, "the entries' buffer of usage STORAGE alone");
		c              = good;
		c.count_buffer = r->storage;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INVALID_BUFFER_USAGE, 0, "the count buffer of usage STORAGE alone");
		c        = good;
		c.offset = 2;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, 0, "offset 2");
		c              = good;
		c.count_offset = 2;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, 0, "count offset 2");
		c        = good;
		c.stride = 12;
		dc_case(r, DD_ALL_BOUND, &c, 0, stride_code, 0, "stride 12");
		c.stride = 18;
		dc_case(r, DD_ALL_BOUND, &c, 0, stride_code, 0, "stride 18");
		c = good;
		if (r->max_draw_count == 1) {
			c.max = 2;
			dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INDIRECT_DRAW_COUNT, 0, "at most 2 without CRGPU_FEATURE_MULTI_DRAW_INDIRECT");
		} else if (r->max_draw_count != UINT32_MAX) {
			c.max = r->max_draw_count + 1;
			dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INDIRECT_DRAW_COUNT, 0, "at most max_draw_indirect_count + 1");
		} else {
			printf("crgpu_objects_test: objects_draw_indirect_count: max_draw_indirect_count is UINT32_MAX, its + 1 not run (%s)\n", r->name);
		}
		// The entries' range.
		c        = good;
		c.offset = size;
		dc_case(r, DD_ALL_BOUND, &c, 0, range, 0, "the entry at the buffer's end");
		c.offset = size - c.stride;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_SUCCESS, 1u << 3, "the last whole entry, pixel 3");
		c.offset = UINT64_MAX - 3;
		dc_case(r, DD_ALL_BOUND, &c, 0, range, 0, "offset UINT64_MAX - 3, no wrap");
		if (r->max_draw_count >= 4) {
			c        = good;
			c.offset = 4;
			c.max    = 4;
			dc_case(r, DD_ALL_BOUND, &c, 0, range, 0, "4 entries from 4, 4 bytes past the end");
		}
		// The count's range: a 14-byte buffer.
		c              = good;
		c.count_offset = 12;
		dc_case(r, DD_ALL_BOUND, &c, 0, range, 0, "the count at size - 2");
		c.count_offset = 16;
		dc_case(r, DD_ALL_BOUND, &c, 0, range, 0, "the count past the end");
		c.count_offset = UINT64_MAX - 3;
		dc_case(r, DD_ALL_BOUND, &c, 0, range, 0, "the count at UINT64_MAX - 3, no wrap");
		// Two wrong at once: the earlier check's code.
		c              = good;
		c.buffer       = NULL;
		c.count_buffer = r->storage;
		dc_case(r, DD_OUTSIDE, &c, 0, CR_RESULT_GPU_INVALID_BUFFER, 0, "buffer NULL, outside a pass");
		c              = good;
		c.count_buffer = r->storage;
		dc_case(r, DD_NO_PIPELINE, &c, 0, CR_RESULT_GPU_NO_GRAPHICS_PIPELINE, 0, "no pipeline, count usage missing");
		c.count_offset = 2;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INVALID_BUFFER_USAGE, 0, "count usage missing, count offset 2");
		c              = good;
		c.count_offset = 2;
		c.stride       = 2;
		dc_case(r, DD_ALL_BOUND, &c, 0, CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT, 0, "count offset 2, stride 2");
		c              = good;
		c.stride       = 2;
		c.count_offset = 16;
		dc_case(r, DD_ALL_BOUND, &c, 0, stride_code, 0, "stride 2, the count past the end");
	}
	dc_list_types(r);
	printf("crgpu_objects_test: objects_draw_indirect_count: both count draws refused in the header's order, nothing drawn (%s)\n", r->name);
}

#if CRGPU_EXT_BUNDLES
// Test 8: test 2 recorded in a bundle, executed in a pass.
static void dc_test_bundle(dd_run *r) {
	if (!r->bundle)
		return;
	const char *test = "objects_draw_indirect_count";
	CHECK(crgpu_command_allocator_reset(r->bundle_allocator) == CR_SUCCESS);
	crgpu_bundle_inheritance_desc inherit;
	memset(&inherit, 0, sizeof(inherit));
	inherit.base.type                   = CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC;
	inherit.color_attachment_formats[0] = CRGPU_FORMAT_R8G8B8A8_UNORM;
	inherit.color_attachment_count      = 1;
	inherit.depth_format                = CRGPU_FORMAT_UNKNOWN;
	inherit.viewport                    = (CRGPU_VIEWPORT){0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE, 0.0f, 1.0f};
	inherit.scissor_rect                = (CRGPU_SCISSOR_RECT){0.0f, 0.0f, (float)DD_SIZE, (float)DD_SIZE};
	crgpu_command_list_begin_bundle(r->bundle, &inherit);
	dd_bind(r, r->bundle);
	const dc_call c = dc_tight(r, false, r->words, 0, dc_max(r, 4));
	char label[200];
	snprintf(label, sizeof(label), "draw_indirect_count in a bundle, a count of 2 from a compute pass (%s)", r->name);
	const bool recorded = dd_is(dc_record(r->bundle, &c), CR_SUCCESS, test, label);
	crgpu_command_list_end(r->bundle);
	++r->cases;
	if (!recorded)
		return;
	crgpu_command_list cmd = dd_open(r, r->allocator, r->cmd);
	dd_bind_count(r, cmd);
	CHECK(crgpu_command_list_dispatch(cmd, 2, 1, 1) == CR_SUCCESS);
	di_buffer_barrier(cmd, r->words, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT);
	dd_pass(r, cmd, true, true);
	crgpu_command_list_execute_bundle(cmd, r->bundle);
	crgpu_command_list_end_rendering(cmd);
	di_buffer_barrier(cmd, r->words, CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
	dd_close(r, cmd, true);
	dd_mask_is(r, dc_first(2, c.max), test, label);
	printf("crgpu_objects_test: objects_draw_indirect_count: a count draw in a bundle (%s)\n", r->name);
}
#endif

static void dc_run_all(dd_run *r) {
	if (!(r->features & CRGPU_FEATURE_DRAW_INDIRECT_COUNT)) {
		dc_test_no_feature(r);
		return;
	}
	dc_test_draws(r);
	dc_test_refusals(r);
#if CRGPU_EXT_BUNDLES
	dc_test_bundle(r);
#endif
}
#endif // CRGPU_EXT_DRAW_INDIRECT_COUNT

static void dd_teardown(dd_run *r) {
#if CRGPU_EXT_RAY_QUERY
	crgpu_acceleration_structure_destroy(r->rq_bottom);
	crgpu_buffer_destroy(r->rq_scratch);
	crgpu_buffer_destroy(r->rq_vertices);
#endif
	crgpu_image_view_destroy(r->blit_src_view);
	crgpu_image_destroy(r->blit_src);
	crgpu_image_view_destroy(r->target_view);
	crgpu_image_destroy(r->target);
	crgpu_buffer *buffers[] = {&r->vertices, &r->indices, &r->args, &r->iargs, &r->big_args, &r->dargs, &r->storage, &r->start,
	                           &r->words, &r->words_readback, &r->pixels_readback, &r->copy_src, &r->copy_dst, &r->cargs, &r->icargs,
	                           &r->cargs32, &r->counts};
	for (size_t i = 0; i < sizeof(buffers) / sizeof(buffers[0]); ++i)
		crgpu_buffer_destroy(*buffers[i]);
	crgpu_descriptor_pool_destroy(r->pool);
	crgpu_compute_pipeline_destroy(r->count);
	crgpu_graphics_pipeline_destroy(r->meshed);
	crgpu_graphics_pipeline_destroy(r->vertex);
	crgpu_descriptor_set_layout_destroy(r->layout);
	for (uint32_t i = 0; i < 4; ++i)
		crgpu_shader_module_destroy(r->modules[i]);
	crgpu_command_list_destroy(r->bundle);
	crgpu_command_allocator_destroy(r->bundle_allocator);
	crgpu_command_list_destroy(r->copy_cmd);
	crgpu_command_allocator_destroy(r->copy_allocator);
	crgpu_command_list_destroy(r->compute_cmd);
	crgpu_command_allocator_destroy(r->compute_allocator);
	crgpu_command_list_destroy(r->cmd);
	crgpu_command_allocator_destroy(r->allocator);
	crgpu_device_destroy(r->device);
}

// Everything a run needs on a device of [features]; true when all of it
// was made.
static bool dd_setup(dd_run *r, crgpu_adapter adapter, CRGPU_FEATURES features, const char *name) {
	memset(r, 0, sizeof(*r));
	r->name = name;
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	bool fits = true;
	for (uint32_t i = 0; i < properties.queue_pool_count; ++i) {
		const CRGPU_QUEUE_POOL *pool = &properties.queue_pools[i];
		uint64_t asked               = 0;
		if (pool->kinds & CRGPU_QUEUE_KIND_DIRECT)
			asked += 1;
		if (pool->kinds & CRGPU_QUEUE_KIND_COMPUTE)
			asked += 1;
		if (pool->kinds & CRGPU_QUEUE_KIND_COPY)
			asked += 1;
		fits = fits && asked <= pool->max_queues;
	}
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type           = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count  = 1;
	desc.compute_queue_count = fits ? 1 : 0;
	desc.copy_queue_count    = fits ? 1 : 0;
	desc.max_descriptors     = 16;
	desc.max_samplers        = 4;
	desc.required_features   = features;
	desc.debug_name          = name;
	CHECK(crgpu_device_create(adapter, &desc, &r->device) == CR_SUCCESS);
	if (!r->device)
		return false;
	r->features       = crgpu_device_get_features(r->device);
	r->max_draw_count = (r->features & CRGPU_FEATURE_MULTI_DRAW_INDIRECT) ? properties.max_draw_indirect_count : 1u;
	CHECK(crgpu_command_queue_get(r->device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &r->queue) == CR_SUCCESS);
	di_make_list(r->device, CRGPU_COMMAND_LIST_TYPE_DIRECT, &r->allocator, &r->cmd);
	if (fits) {
		di_make_list(r->device, CRGPU_COMMAND_LIST_TYPE_COMPUTE, &r->compute_allocator, &r->compute_cmd);
		di_make_list(r->device, CRGPU_COMMAND_LIST_TYPE_COPY, &r->copy_allocator, &r->copy_cmd);
	}
#if CRGPU_EXT_BUNDLES
	di_make_list(r->device, CRGPU_COMMAND_LIST_TYPE_BUNDLE, &r->bundle_allocator, &r->bundle);
#endif

	r->modules[0] = make_module(r->device, &crgpu_test_objects_clip_vert, "draw checks vertex");
	r->modules[1] = make_module(r->device, &crgpu_test_objects_clip_frag, "draw checks fragment");
#if CRGPU_EXT_MESH_SHADING
	if (r->features & CRGPU_FEATURE_MESH_SHADING)
		r->modules[2] = make_module(r->device, &crgpu_test_objects_clip_mesh, "draw checks mesh");
#endif
	r->modules[3] = make_module(r->device, &crgpu_test_objects_dispatch_count_comp, "draw checks counter");
	if (r->modules[0] && r->modules[1])
		r->vertex = vs_pipeline(r->device, r->modules[0], NULL, r->modules[1]);
	if (r->modules[2] && r->modules[1])
		r->meshed = vs_pipeline(r->device, NULL, r->modules[2], r->modules[1]);

	crgpu_descriptor_set_layout_desc layout_desc;
	memset(&layout_desc, 0, sizeof(layout_desc));
	layout_desc.base.type                   = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC;
	layout_desc.bindings[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	layout_desc.bindings[0].count           = 1;
	layout_desc.bindings[0].stage_flags     = CRGPU_SHADER_STAGE_COMPUTE;
	layout_desc.binding_count               = 1;
	CHECK(crgpu_descriptor_set_layout_create(r->device, &layout_desc, &r->layout) == CR_SUCCESS);
	r->count = di_pipeline(r->device, r->modules[3], r->layout, 0, "draw checks counter");
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[0].count           = 1;
	pool_desc.pool_size_count               = 1;
	CHECK(crgpu_descriptor_pool_create(r->device, &pool_desc, &r->pool) == CR_SUCCESS);

	// The full quad, then each pixel's (clip space +Y up, pixel row 0 at the
	// top).
	float vertices[DD_VERTICES_FLOATS];
	static const float corners[DD_QUAD][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
	for (uint32_t q = 0; q < 1 + DD_PIXELS; ++q) {
		const float x0 = q == 0 ? -1.0f : -1.0f + 0.5f * (float)((q - 1) % DD_SIZE);
		const float y0 = q == 0 ? -1.0f : 1.0f - 0.5f * (float)((q - 1) / DD_SIZE + 1);
		const float w  = q == 0 ? 2.0f : 0.5f;
		for (uint32_t c = 0; c < DD_QUAD; ++c) {
			float *v = vertices + (q * DD_QUAD + c) * 4;
			v[0]     = x0 + corners[c][0] * w;
			v[1]     = y0 + corners[c][1] * w;
			v[2]     = 0.5f;
			v[3]     = 1.0f;
		}
	}
	static const uint16_t indices[DD_QUAD] = {0, 1, 2, 3, 4, 5};
	uint32_t args[DD_ARGS_BYTES / 4], iargs[DD_ARGS_BYTES / 4], big_args[DD_BIG_ARGS_BYTES / 4];
	memset(args, 0, sizeof(args));
	memset(iargs, 0, sizeof(iargs));
	memset(big_args, 0, sizeof(big_args));
	for (uint32_t i = 0; i < 4; ++i) {
		args[i * 4]     = DD_QUAD;
		args[i * 4 + 1] = 1;
	}
	for (uint32_t i = 0; i < 3; ++i) {
		iargs[i * 5]     = DD_QUAD;
		iargs[i * 5 + 1] = 1;
	}
	static const uint32_t pixels[3] = {1, 6, 11};
	for (uint32_t i = 0; i < 3; ++i) {
		big_args[i * 8]     = DD_QUAD;
		big_args[i * 8 + 1] = 1;
		big_args[i * 8 + 2] = DD_QUAD * (1 + pixels[i]);
	}
	static const uint32_t dargs[6] = {2, 1, 1, 0, 1, 1};
	const uint32_t zero            = 0;
	const CRGPU_BUFFER_USAGE indirect = CRGPU_BUFFER_USAGE_INDIRECT;
	r->vertices        = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_VERTEX, sizeof(vertices), vertices);
	r->binding         = make_binding(r->vertices, 0, sizeof(vertices));
	r->indices         = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_INDEX, sizeof(indices), indices);
	r->args            = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, sizeof(args), args);
	r->iargs           = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, sizeof(iargs), iargs);
	r->big_args        = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, sizeof(big_args), big_args);
	r->dargs           = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, sizeof(dargs), dargs);
	r->storage         = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE, DD_ARGS_BYTES, NULL);
	r->start           = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, sizeof(zero), &zero);
	r->words           = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE,
	                                 CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST | indirect, 16,
	                                 NULL);
	uint32_t cargs[16], icargs[20], cargs32[33];
	memset(cargs, 0, sizeof(cargs));
	memset(icargs, 0, sizeof(icargs));
	for (uint32_t i = 0; i < 33; ++i)
		cargs32[i] = 0xA5A5A5A5u; // the caller's own bytes between entries
	for (uint32_t i = 0; i < 4; ++i) {
		cargs[i * 4]          = DD_QUAD;
		cargs[i * 4 + 1]      = 1;
		cargs[i * 4 + 2]      = DD_QUAD * (1 + i);
		icargs[i * 5]         = DD_QUAD;
		icargs[i * 5 + 1]     = 1;
		icargs[i * 5 + 3]     = DD_QUAD * (1 + i);
		cargs32[i * 8]        = DD_QUAD;
		cargs32[i * 8 + 1]    = 1;
		cargs32[i * 8 + 2]    = DD_QUAD * (1 + i);
		cargs32[i * 8 + 3]    = 0;
	}
	cargs32[32]                   = 3;
	static const uint32_t counts[4] = {9, 0, 2, 0};
	r->cargs           = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, sizeof(cargs), cargs);
	r->icargs          = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, sizeof(icargs), icargs);
	r->cargs32         = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, sizeof(cargs32), cargs32);
	r->counts          = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, indirect, 14, counts);
	r->words_readback  = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, 16, NULL);
	r->copy_src        = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, 16, NULL);
	r->copy_dst        = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_TRANSFER_DST, 16, NULL);
	r->target          = make_image(r->device, NULL,
	                                CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC | CRGPU_IMAGE_USAGE_TRANSFER_DST,
	                                CRGPU_FORMAT_R8G8B8A8_UNORM, DD_SIZE, DD_SIZE, "draw checks target");
	r->target_view     = make_image_view(r->target, CRGPU_IMAGE_ASPECT_COLOR);
	r->blit_src        = make_image(r->device, NULL, CRGPU_IMAGE_USAGE_TRANSFER_SRC, CRGPU_FORMAT_R8G8B8A8_UNORM, DD_SIZE, DD_SIZE,
	                                "draw checks blit source");
	r->blit_src_view   = make_image_view(r->blit_src, CRGPU_IMAGE_ASPECT_COLOR);
	if (r->target) {
		crgpu_image_get_buffer_copy_size(r->target, 0, &r->row_pitch, &r->total);
		r->pixels_readback = make_buffer(r->device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, r->total, NULL);
	}
	if (r->pool && r->layout && r->words) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = r->pool;
		set_desc.set_layouts[0] = r->layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(r->device, &set_desc, &r->set) == CR_SUCCESS);
		if (r->set) {
			crgpu_descriptor_buffer_info info = {r->words, 0, 16};
			crgpu_write_descriptor_set write;
			memset(&write, 0, sizeof(write));
			write.base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			write.dst_set          = r->set;
			write.descriptor_count = 1;
			write.descriptor_type  = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			write.buffer_info      = &info;
			crgpu_device_update_descriptor_sets(r->device, &write, 1);
		}
	}
#if CRGPU_EXT_RAY_QUERY
	if (r->features & CRGPU_FEATURE_RAY_QUERY) {
		static const float triangle[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
		r->rq_vertices = make_buffer(r->device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT, sizeof(triangle),
		                             triangle);
		r->rq_geometry = rq_triangles(r->rq_vertices);
		r->rq_inputs   = rq_bottom_inputs(&r->rq_geometry, CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD);
		crgpu_acceleration_structure_sizes sizes = rq_sizes_out();
		CHECK(crgpu_device_get_acceleration_structure_build_sizes(r->device, &r->rq_inputs, &sizes) == CR_SUCCESS);
		const crgpu_acceleration_structure_desc as_desc =
		    rq_desc(CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM, sizes.storage_size, 0, false, "draw checks bottom level");
		if (sizes.storage_size)
			CHECK(crgpu_acceleration_structure_create(r->device, &as_desc, &r->rq_bottom) == CR_SUCCESS);
		r->rq_scratch = make_buffer(r->device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE, sizes.build_scratch_size + 256, NULL);
		if (!r->rq_scratch) {
			crgpu_acceleration_structure_destroy(r->rq_bottom);
			r->rq_bottom = NULL;
		}
	}
#endif
	return r->cmd && r->vertex && r->count && r->set && r->vertices && r->indices && r->args && r->iargs && r->big_args && r->dargs &&
	       r->storage && r->start && r->words && r->words_readback && r->pixels_readback && r->copy_src && r->copy_dst && r->target_view &&
	       r->blit_src_view && r->cargs && r->icargs && r->cargs32 && r->counts;
}

static void dd_run_all(dd_run *r, bool every) {
	if (every) {
		dd_test_draw_refusals(r);
		dd_test_draw_events(r);
		dd_test_dispatch_refusals(r);
		dd_test_dispatch_events(r);
		dd_test_dispatch_indirect_pipeline(r);
		dd_test_clear_record(r);
	}
#if CRGPU_EXT_MESH_SHADING
	dd_test_mesh_refusals(r);
#endif
	dd_test_draw_indirect_refusals(r);
	dd_test_zero_counts(r);
#if CRGPU_EXT_DRAW_INDIRECT_COUNT
	dc_run_all(r);
#endif
	printf("crgpu_objects_test: draw and dispatch checks: %u cases (%s)\n", r->cases, r->name);
}

/* crgpu_draw_dispatch_checks_draft.h's tests (cards S55 and S56): every case
 * on a device with no features, then the mesh, indirect-draw and zero-count
 * cases again, with the events' acceleration structure build, on one with
 * every feature of mesh shading, multi-draw indirect, ray queries and draw
 * indirect count the adapter has. crgpu_draw_indirect_count_draft.h's
 * (card S91) run on each of those, and on a device with draw indirect
 * count alone (one draw a call at most). */
static void test_draw_dispatch_checks(crgpu_adapter adapter, CRGPU_FEATURES supported) {
	dd_run r;
	if (dd_setup(&r, adapter, 0, "no features"))
		dd_run_all(&r, true);
	dd_teardown(&r);
#if CRGPU_EXT_DRAW_INDIRECT_COUNT
	// The count draws (card S91) with one draw a call at most: the maximum's
	// refusal without CRGPU_FEATURE_MULTI_DRAW_INDIRECT.
	if (supported & CRGPU_FEATURE_DRAW_INDIRECT_COUNT) {
		if (dd_setup(&r, adapter, CRGPU_FEATURE_DRAW_INDIRECT_COUNT, "draw indirect count without multi-draw indirect")) {
			dc_run_all(&r);
			printf("crgpu_objects_test: draw and dispatch checks: %u cases (%s)\n", r.cases, r.name);
		}
		dd_teardown(&r);
	} else {
		printf("crgpu_objects_test: objects_draw_indirect_count: the adapter has no CRGPU_FEATURE_DRAW_INDIRECT_COUNT\n");
	}
#endif
	const CRGPU_FEATURES wanted = supported & (CRGPU_FEATURE_MESH_SHADING | CRGPU_FEATURE_MULTI_DRAW_INDIRECT | CRGPU_FEATURE_RAY_QUERY |
	                                           CRGPU_FEATURE_DRAW_INDIRECT_COUNT);
	if (!wanted) {
		printf("crgpu_objects_test: draw and dispatch checks: the adapter has neither mesh shading, multi-draw indirect nor ray queries\n");
		return;
	}
	if (dd_setup(&r, adapter, wanted, "mesh shading, multi-draw indirect, ray queries and draw indirect count where the adapter has them")) {
		dd_run_all(&r, false);
		if (r.features & CRGPU_FEATURE_RAY_QUERY)
			dd_event_case(&r, DD_EVENT_BUILD, "objects_dispatch_events");
	}
	dd_teardown(&r);
}

// ---- Fence waits between queues (card S11 f) ------------------------------
//
// A submission waits on fence values: a copy queue's submission writes a
// large buffer and signals a fence to 1, a direct queue's submission waits
// on it at 1 and copies what the copy wrote into a readback buffer. The
// copy is long (64 MiB), so a wait that held nothing back would read the
// zeros written before. Then the wait's argument checks, in order.

#define FW_BYTES (UINT64_C(64) << 20)

static uint8_t fw_byte(uint64_t i) { return (uint8_t)((i * UINT64_C(2654435761)) >> 13) | 1u; }

static void fw_buffer_state(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier entry;
	memset(&entry, 0, sizeof(entry));
	entry.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	entry.buffer       = buffer;
	entry.state_before = before;
	entry.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &entry, 1, NULL, 0);
}

// The wait's checks, after the lists' and before anything is submitted.
static void fw_checks(crgpu_command_queue queue, crgpu_command_list cmd, crgpu_fence fence) {
	const uint64_t value = 1;
	crgpu_fence none     = NULL;
	crgpu_submit_desc submit;
	memset(&submit, 0, sizeof(submit));
	submit.base.type        = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	submit.cmd_lists        = &cmd;
	submit.cmd_list_count   = 1;
	submit.wait_fence_count = 1;
	CHECK(crgpu_command_queue_submit(queue, &submit) == CR_RESULT_GPU_INVALID_FENCE);
	submit.wait_fences = &fence;
	CHECK(crgpu_command_queue_submit(queue, &submit) == CR_RESULT_GPU_INVALID_FENCE);
	submit.wait_fence_values = &value;
	submit.wait_fences       = &none;
	CHECK(crgpu_command_queue_submit(queue, &submit) == CR_RESULT_GPU_INVALID_FENCE);
	// The lists' checks come first.
	submit.cmd_list_count = 0;
	CHECK(crgpu_command_queue_submit(queue, &submit) == CR_RESULT_ZERO_SIZE);
	submit.cmd_lists = NULL;
	CHECK(crgpu_command_queue_submit(queue, &submit) == CR_RESULT_GPU_INVALID_COMMAND_LIST);
	// No wait asked: the arrays aren't read.
	submit.cmd_lists        = &cmd;
	submit.cmd_list_count   = 1;
	submit.wait_fence_count = 0;
	submit.wait_fences      = NULL;
	(void)submit;
}

static void test_fence_waits(crgpu_adapter adapter) {
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	bool fits = properties.queue_pools != NULL;
	for (uint32_t i = 0; fits && i < properties.queue_pool_count; ++i) {
		const CRGPU_QUEUE_POOL *pool = &properties.queue_pools[i];
		uint64_t asked               = 0;
		if (pool->kinds & CRGPU_QUEUE_KIND_DIRECT)
			asked += 1;
		if (pool->kinds & CRGPU_QUEUE_KIND_COPY)
			asked += 1;
		fits = asked <= pool->max_queues;
	}
	if (!fits) {
		printf("crgpu_objects_test: fence waits: the adapter's pools can't hold a direct and a copy queue, skipped\n");
		return;
	}

	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count = 1;
	desc.copy_queue_count   = 1;
	desc.max_descriptors    = 16;
	desc.max_samplers       = 4;
	desc.debug_name         = "crgpu_objects_test fence waits";
	crgpu_device device     = NULL;
	CHECK(crgpu_device_create(adapter, &desc, &device) == CR_SUCCESS);
	if (!device)
		return;
	crgpu_command_queue direct = NULL, copy = NULL;
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &direct) == CR_SUCCESS);
	CHECK(crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_COPY, 0, &copy) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type               = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                    = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator direct_alloc = NULL, copy_alloc = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &direct_alloc) == CR_SUCCESS);
	allocator_desc.type = CRGPU_COMMAND_LIST_TYPE_COPY;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &copy_alloc) == CR_SUCCESS);
	crgpu_command_list direct_cmd = NULL, copy_cmd = NULL;
	if (direct_alloc)
		CHECK(crgpu_command_list_create(direct_alloc, &direct_cmd) == CR_SUCCESS);
	if (copy_alloc)
		CHECK(crgpu_command_list_create(copy_alloc, &copy_cmd) == CR_SUCCESS);
	crgpu_fence fence = NULL;
	CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 0, &fence) == CR_SUCCESS);

	uint8_t *pattern = (uint8_t *)malloc((size_t)FW_BYTES);
	uint8_t *zeros   = (uint8_t *)calloc(1, (size_t)FW_BYTES);
	for (uint64_t i = 0; pattern && i < FW_BYTES; ++i)
		pattern[i] = fw_byte(i);
	crgpu_buffer source = pattern ? make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, FW_BYTES, pattern) : NULL;
	crgpu_buffer cleared = zeros ? make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, FW_BYTES, zeros) : NULL;
	// Written on the copy queue, read on the direct one: shared between the
	// two kinds (card S94).
	crgpu_resource_queue_kinds_desc kinds;
	memset(&kinds, 0, sizeof(kinds));
	kinds.base.type = CR_STRUCT_TYPE_GPU_RESOURCE_QUEUE_KINDS_DESC;
	kinds.kinds     = CRGPU_QUEUE_KIND_DIRECT | CRGPU_QUEUE_KIND_COPY;
	crgpu_buffer_desc target_desc;
	memset(&target_desc, 0, sizeof(target_desc));
	target_desc.base.type   = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	target_desc.base.next   = &kinds.base;
	target_desc.usage       = CRGPU_BUFFER_USAGE_TRANSFER_DST | CRGPU_BUFFER_USAGE_TRANSFER_SRC;
	target_desc.memory_kind = CRGPU_MEMORY_KIND_DEVICE;
	target_desc.size        = FW_BYTES;
	crgpu_buffer target     = NULL;
	CHECK(crgpu_buffer_create(device, &target_desc, &target) == CR_SUCCESS);
	crgpu_buffer back = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, FW_BYTES, NULL);

	if (direct && copy && direct_cmd && copy_cmd && fence && source && cleared && target && back) {
		fw_checks(direct, direct_cmd, fence);

		// The target zeroed on the direct queue, and waited for.
		crgpu_command_list_begin(direct_cmd);
		fw_buffer_state(direct_cmd, target, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(direct_cmd, cleared, target, 0, 0, FW_BYTES);
		crgpu_command_list_end(direct_cmd);
		CHECK(crgpu_command_queue_submit_lists(direct, &direct_cmd, 1) == CR_SUCCESS);
		crgpu_command_queue_wait_idle(direct);

		// The copy queue writes the pattern and signals 1.
		crgpu_command_list_begin(copy_cmd);
		fw_buffer_state(copy_cmd, target, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(copy_cmd, source, target, 0, 0, FW_BYTES);
		crgpu_command_list_end(copy_cmd);
		crgpu_submit_desc submit;
		memset(&submit, 0, sizeof(submit));
		submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
		submit.cmd_lists          = &copy_cmd;
		submit.cmd_list_count     = 1;
		submit.signal_fence       = fence;
		submit.signal_fence_value = 1;
		CHECK(crgpu_command_queue_submit(copy, &submit) == CR_SUCCESS);

		// The direct queue waits on 1, then reads the target back.
		CHECK(crgpu_command_allocator_reset(direct_alloc) == CR_SUCCESS);
		crgpu_command_list_begin(direct_cmd);
		fw_buffer_state(direct_cmd, target, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(direct_cmd, target, back, 0, 0, FW_BYTES);
		crgpu_command_list_end(direct_cmd);
		const uint64_t wait_value = 1;
		memset(&submit, 0, sizeof(submit));
		submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
		submit.cmd_lists          = &direct_cmd;
		submit.cmd_list_count     = 1;
		submit.wait_fences        = &fence;
		submit.wait_fence_values  = &wait_value;
		submit.wait_fence_count   = 1;
		submit.signal_fence       = fence;
		submit.signal_fence_value = 2;
		CHECK(crgpu_command_queue_submit(direct, &submit) == CR_SUCCESS);
		const uint64_t done = 2;
		CHECK(crgpu_fence_wait(device, &fence, &done, 1, true, UINT64_C(10000000000)) == CR_SUCCESS);

		void *mapped = NULL;
		CHECK(crgpu_buffer_map(back, 0, FW_BYTES, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(back, 0, FW_BYTES) == CR_SUCCESS);
			uint64_t wrong = 0;
			for (uint64_t i = 0; i < FW_BYTES; ++i)
				wrong += ((const uint8_t *)mapped)[i] != pattern[i];
			crgpu_buffer_unmap(back);
			if (wrong)
				fprintf(stderr, "crgpu_objects_test: fence waits: %llu of %llu bytes read before the copy queue wrote them\n",
				    (unsigned long long)wrong, (unsigned long long)FW_BYTES);
			CHECK(wrong == 0);
		}
		printf("crgpu_objects_test: a direct queue's submission waited on a copy queue's fence value (card S11 f)\n");
	}
	crgpu_command_queue_wait_idle(direct);
	crgpu_command_queue_wait_idle(copy);
	crgpu_buffer_destroy(back);
	crgpu_buffer_destroy(target);
	crgpu_buffer_destroy(cleared);
	crgpu_buffer_destroy(source);
	free(zeros);
	free(pattern);
	crgpu_fence_destroy(fence);
	crgpu_command_list_destroy(copy_cmd);
	crgpu_command_list_destroy(direct_cmd);
	crgpu_command_allocator_destroy(copy_alloc);
	crgpu_command_allocator_destroy(direct_alloc);
	crgpu_device_destroy(device);
}

// ---- A resource shared between queue kinds (card S94) ------------------------
//
// crgpu_resource_queue_kinds_desc on the buffer and image creates and the
// heap's placement queries: the refusals in the contract's order, then the
// use it exists for, on a device of a DIRECT, a COMPUTE and a COPY queue
// where the adapter's pools hold them: (1) a storage buffer written by a
// dispatch on COMPUTE and drawn from as vertices on DIRECT; (2) an image
// filled by a copy on COPY and sampled on DIRECT; (3) a buffer written on
// DIRECT and read back by a copy on COPY. Each later submission waits on a
// fence value the earlier one signals.
#define QS_SIZE 16u     // the draw's target, square
#define QS_TEXELS 4u    // the sampled image, square
#define QS_BYTES 4096u  // case (3)'s buffer

typedef struct qs_run {
	crgpu_device device;
	CRGPU_QUEUE_KINDS has; // the kinds the device has a queue of
	crgpu_heap buffers, images, attachments;
	uint32_t n; // refusals and acceptances seen as the contract orders
} qs_run;

static crgpu_resource_queue_kinds_desc qs_kinds(CRGPU_QUEUE_KINDS kinds) {
	crgpu_resource_queue_kinds_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_RESOURCE_QUEUE_KINDS_DESC;
	desc.kinds     = kinds;
	return desc;
}

static crgpu_buffer_desc qs_buffer_desc(const void *next, CRGPU_BUFFER_USAGE usage, uint64_t size) {
	crgpu_buffer_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type   = CR_STRUCT_TYPE_GPU_BUFFER_DESC;
	desc.base.next   = (const CR_STRUCT_BASE *)next;
	desc.usage       = usage;
	desc.memory_kind = CRGPU_MEMORY_KIND_DEVICE;
	desc.size        = size;
	desc.debug_name  = "crgpu_objects_test shared buffer";
	return desc;
}

static crgpu_image_desc qs_image_desc(const void *next, CRGPU_IMAGE_USAGE usage, CRGPU_FORMAT format, uint32_t size) {
	crgpu_image_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_DESC;
	desc.base.next    = (const CR_STRUCT_BASE *)next;
	desc.usage        = usage;
	desc.type         = CRGPU_IMAGE_TYPE_2D;
	desc.format       = format;
	desc.width        = size;
	desc.height       = size;
	desc.depth        = 1;
	desc.array_layers = 1;
	desc.mip_levels   = 1;
	desc.debug_name   = "crgpu_objects_test shared image";
	return desc;
}

static void qs_seen(qs_run *r, CR_RESULT got, CR_RESULT want, const char *call, const char *what) {
	if (got != want)
		fprintf(stderr, "  %s, %s: %s, expected %s\n", call, what, cr_result_str(got), cr_result_str(want));
	CHECK(got == want);
	r->n += got == want;
}

// [desc] through the three buffer calls: each returns [want], and where it
// is CR_SUCCESS the buffer's desc comes back without its chain (Q4).
static void qs_buffer_expect(qs_run *r, const crgpu_buffer_desc *desc, CR_RESULT want, const char *what) {
	crgpu_buffer buffer = NULL;
	qs_seen(r, crgpu_buffer_create(r->device, desc, &buffer), want, "crgpu_buffer_create", what);
	CHECK((buffer != NULL) == (want == CR_SUCCESS));
	if (buffer) {
		crgpu_buffer_desc read;
		memset(&read, 0xA5, sizeof(read));
		CHECK(crgpu_buffer_get_desc(buffer, &read) == CR_SUCCESS);
		CHECK(read.base.type == CR_STRUCT_TYPE_GPU_BUFFER_DESC && read.base.next == NULL);
		CHECK(read.size == desc->size && read.usage == desc->usage);
		crgpu_buffer_destroy(buffer);
	}
	if (!r->buffers)
		return;
	crgpu_placement_requirements needs;
	memset(&needs, 0, sizeof(needs));
	needs.base.type = CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS;
	qs_seen(r, crgpu_heap_get_buffer_placement_requirements(r->buffers, desc, &needs), want, "crgpu_heap_get_buffer_placement_requirements", what);
	buffer = NULL;
	qs_seen(r, crgpu_buffer_create_placed(r->buffers, 0, desc, &buffer), want, "crgpu_buffer_create_placed", what);
	CHECK((buffer != NULL) == (want == CR_SUCCESS));
	crgpu_buffer_destroy(buffer);
}

// The same for the three image calls; placed in the heap of the image's
// class.
static void qs_image_expect(qs_run *r, const crgpu_image_desc *desc, CR_RESULT want, const char *what) {
	crgpu_image image = NULL;
	qs_seen(r, crgpu_image_create(r->device, desc, &image), want, "crgpu_image_create", what);
	CHECK((image != NULL) == (want == CR_SUCCESS));
	if (image) {
		crgpu_image_desc read;
		memset(&read, 0xA5, sizeof(read));
		CHECK(crgpu_image_get_desc(image, &read) == CR_SUCCESS);
		CHECK(read.base.type == CR_STRUCT_TYPE_GPU_IMAGE_DESC && read.base.next == NULL);
		CHECK(read.width == desc->width && read.usage == desc->usage);
		crgpu_image_destroy(image);
	}
	const crgpu_heap heap =
	    (desc->usage & (CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT)) ? r->attachments : r->images;
	if (!heap)
		return;
	crgpu_placement_requirements needs;
	memset(&needs, 0, sizeof(needs));
	needs.base.type = CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS;
	qs_seen(r, crgpu_heap_get_image_placement_requirements(heap, desc, &needs), want, "crgpu_heap_get_image_placement_requirements", what);
	image = NULL;
	qs_seen(r, crgpu_image_create_placed(heap, 0, desc, &image), want, "crgpu_image_create_placed", what);
	CHECK((image != NULL) == (want == CR_SUCCESS));
	crgpu_image_destroy(image);
}

// A kind of [r]'s device's, and one it has no queue of; 0 where there is
// none.
static CRGPU_QUEUE_KINDS qs_first(CRGPU_QUEUE_KINDS kinds) { return kinds & (~kinds + 1u); }

// The refusals and acceptances on [r]'s device, in the contract's order.
static void qs_refusals(qs_run *r) {
	const CRGPU_QUEUE_KINDS all     = CRGPU_QUEUE_KIND_DIRECT | CRGPU_QUEUE_KIND_COMPUTE | CRGPU_QUEUE_KIND_COPY;
	const CRGPU_QUEUE_KINDS one     = qs_first(r->has);
	const CRGPU_QUEUE_KINDS missing = qs_first(all & ~r->has);
	const CRGPU_QUEUE_KINDS two     = (r->has & ~one) ? one | qs_first(r->has & ~one) : 0;
	const CRGPU_BUFFER_USAGE bu     = CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST;
	const CRGPU_IMAGE_USAGE iu      = CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST;
	crgpu_resource_queue_kinds_desc k, k2;
	crgpu_buffer_desc b;
	crgpu_image_desc i;

	// The struct's own field: 0, one kind, a bit past COPY; each before the
	// buffer's size and the image's usage are read.
	k = qs_kinds(0);
	b = qs_buffer_desc(&k, bu, 256);
	qs_buffer_expect(r, &b, CR_RESULT_GPU_INVALID_QUEUE_KINDS, "kinds 0");
	b.size = 0;
	qs_buffer_expect(r, &b, CR_RESULT_GPU_INVALID_QUEUE_KINDS, "kinds 0 before a size of 0");
	k = qs_kinds(one);
	b = qs_buffer_desc(&k, bu, 256);
	qs_buffer_expect(r, &b, CR_RESULT_GPU_INVALID_QUEUE_KINDS, "one kind");
	k = qs_kinds(r->has | (CRGPU_QUEUE_KIND_COPY << 1));
	b = qs_buffer_desc(&k, bu, 256);
	qs_buffer_expect(r, &b, CR_RESULT_GPU_INVALID_QUEUE_KINDS, "a bit past COPY");
	k = qs_kinds(0);
	i = qs_image_desc(&k, iu, CRGPU_FORMAT_R8G8B8A8_UNORM, QS_TEXELS);
	qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_QUEUE_KINDS, "kinds 0");
	i.usage = CRGPU_IMAGE_USAGE_NONE;
	qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_QUEUE_KINDS, "kinds 0 before no usage");
	k = qs_kinds(one);
	i = qs_image_desc(&k, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, CRGPU_FORMAT_D32_FLOAT, QS_TEXELS);
	qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_QUEUE_KINDS, "one kind, on a depth image");

	// A kind the device has no queue of, before the image's own refusal.
	if (missing) {
		k = qs_kinds(one | missing);
		b = qs_buffer_desc(&k, bu, 256);
		qs_buffer_expect(r, &b, CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE, "a kind with no queue");
		i = qs_image_desc(&k, iu, CRGPU_FORMAT_R8G8B8A8_UNORM, QS_TEXELS);
		qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE, "a kind with no queue");
		i = qs_image_desc(&k, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, CRGPU_FORMAT_D32_FLOAT, QS_TEXELS);
		qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE, "a kind with no queue, on a depth image");
	}

	// The struct twice in the chain.
	k  = qs_kinds(two ? two : all);
	k2 = qs_kinds(two ? two : all);
	k.base.next = &k2.base;
	b = qs_buffer_desc(&k, bu, 256);
	qs_buffer_expect(r, &b, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "the struct twice");
	i = qs_image_desc(&k, iu, CRGPU_FORMAT_R8G8B8A8_UNORM, QS_TEXELS);
	qs_image_expect(r, &i, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN, "the struct twice");

	if (!two) {
		printf("crgpu_objects_test: queue kinds: the device has one kind of queue, nothing to share; %u refusals as the contract orders\n", r->n);
		return;
	}

	// Two kinds the device has: accepted.
	k = qs_kinds(two);
	b = qs_buffer_desc(&k, bu, 256);
	qs_buffer_expect(r, &b, CR_SUCCESS, "two kinds");
	if (r->has == all) {
		k = qs_kinds(all);
		b = qs_buffer_desc(&k, bu, 256);
		qs_buffer_expect(r, &b, CR_SUCCESS, "three kinds");
	}
	k = qs_kinds(two);
	i = qs_image_desc(&k, iu, CRGPU_FORMAT_R8G8B8A8_UNORM, QS_TEXELS);
	qs_image_expect(r, &i, CR_SUCCESS, "two kinds");

	// Images that can't be shared (Q3): a depth-stencil attachment, and a
	// 4x multisampled one.
	i = qs_image_desc(&k, CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, CRGPU_FORMAT_D32_FLOAT, QS_TEXELS);
	qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_IMAGE_USAGE, "a depth-stencil attachment");
	crgpu_image_multisample_desc ms;
	memset(&ms, 0, sizeof(ms));
	ms.base.type    = CR_STRUCT_TYPE_GPU_IMAGE_MULTISAMPLE_DESC;
	ms.sample_count = 4;
	k               = qs_kinds(two);
	k.base.next     = &ms.base;
	i = qs_image_desc(&k, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, CRGPU_FORMAT_R8G8B8A8_UNORM, QS_TEXELS);
	qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_IMAGE_USAGE, "4x multisampled, the kinds first");
	// Beside a multisample desc of count 1, in either order: accepted.
	ms.sample_count = 1;
	qs_image_expect(r, &i, CR_SUCCESS, "beside a count of 1, the kinds first");
	k           = qs_kinds(two);
	ms.base.next = &k.base;
	i = qs_image_desc(&ms, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, CRGPU_FORMAT_R8G8B8A8_UNORM, QS_TEXELS);
	qs_image_expect(r, &i, CR_SUCCESS, "beside a count of 1, the count first");
	ms.sample_count = 4;
	qs_image_expect(r, &i, CR_RESULT_GPU_INVALID_IMAGE_USAGE, "4x multisampled, the count first");
	ms.base.next = NULL;
	printf("crgpu_objects_test: queue kinds: %u refusals and acceptances as the contract orders\n", r->n);
}

// A device of a DIRECT queue and, where given, a COMPUTE and a COPY queue,
// with the heaps the placement calls need.
static bool qs_setup(qs_run *r, crgpu_adapter adapter, uint32_t compute, uint32_t copy) {
	memset(r, 0, sizeof(*r));
	crgpu_device_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type           = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	desc.direct_queue_count  = 1;
	desc.compute_queue_count = compute;
	desc.copy_queue_count    = copy;
	desc.max_descriptors     = 16;
	desc.max_samplers        = 4;
	desc.debug_name          = "crgpu_objects_test queue kinds";
	CHECK(crgpu_device_create(adapter, &desc, &r->device) == CR_SUCCESS);
	if (!r->device)
		return false;
	r->has         = CRGPU_QUEUE_KIND_DIRECT | (compute ? CRGPU_QUEUE_KIND_COMPUTE : 0) | (copy ? CRGPU_QUEUE_KIND_COPY : 0);
	r->buffers     = make_heap(r->device, CRGPU_HEAP_RESOURCE_CLASS_BUFFERS, "queue kinds buffers");
	r->images      = make_heap(r->device, CRGPU_HEAP_RESOURCE_CLASS_IMAGES, "queue kinds images");
	r->attachments = make_heap(r->device, CRGPU_HEAP_RESOURCE_CLASS_ATTACHMENT_IMAGES, "queue kinds attachments");
	return r->buffers && r->images && r->attachments;
}

static void qs_teardown(qs_run *r) {
	crgpu_heap_destroy(r->attachments);
	crgpu_heap_destroy(r->images);
	crgpu_heap_destroy(r->buffers);
	crgpu_device_destroy(r->device);
	memset(r, 0, sizeof(*r));
}

// One queue's list, its allocator and the queue.
typedef struct qs_lane {
	crgpu_command_queue queue;
	crgpu_command_allocator allocator;
	crgpu_command_list cmd;
} qs_lane;

static bool qs_lane_make(crgpu_device device, CRGPU_COMMAND_LIST_TYPE type, qs_lane *lane) {
	memset(lane, 0, sizeof(*lane));
	CHECK(crgpu_command_queue_get(device, type, 0, &lane->queue) == CR_SUCCESS);
	crgpu_command_allocator_desc desc;
	memset(&desc, 0, sizeof(desc));
	desc.base.type = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	desc.type      = type;
	CHECK(crgpu_command_allocator_create(device, &desc, &lane->allocator) == CR_SUCCESS);
	if (lane->allocator)
		CHECK(crgpu_command_list_create(lane->allocator, &lane->cmd) == CR_SUCCESS);
	return lane->queue && lane->cmd;
}

static void qs_lane_destroy(qs_lane *lane) {
	if (lane->queue)
		crgpu_command_queue_wait_idle(lane->queue);
	crgpu_command_list_destroy(lane->cmd);
	crgpu_command_allocator_destroy(lane->allocator);
}

static void qs_begin(qs_lane *lane) {
	CHECK(crgpu_command_allocator_reset(lane->allocator) == CR_SUCCESS);
	crgpu_command_list_begin(lane->cmd);
}

// [lane]'s list ended and submitted, waiting on [fence] at [wait] where that
// isn't 0, signalling it to [signal].
static void qs_submit(qs_lane *lane, crgpu_fence fence, uint64_t wait, uint64_t signal) {
	crgpu_command_list_end(lane->cmd);
	crgpu_submit_desc submit;
	memset(&submit, 0, sizeof(submit));
	submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	submit.cmd_lists          = &lane->cmd;
	submit.cmd_list_count     = 1;
	submit.wait_fences        = wait ? &fence : NULL;
	submit.wait_fence_values  = wait ? &wait : NULL;
	submit.wait_fence_count   = wait ? 1 : 0;
	submit.signal_fence       = fence;
	submit.signal_fence_value = signal;
	CHECK(crgpu_command_queue_submit(lane->queue, &submit) == CR_SUCCESS);
}

static void qs_fence_reaches(crgpu_device device, crgpu_fence fence, uint64_t value) {
	CHECK(crgpu_fence_wait(device, &fence, &value, 1, true, UINT64_C(10000000000)) == CR_SUCCESS);
}

static crgpu_buffer qs_shared_buffer(crgpu_device device, CRGPU_QUEUE_KINDS kinds, CRGPU_BUFFER_USAGE usage, uint64_t size) {
	crgpu_resource_queue_kinds_desc k = qs_kinds(kinds);
	crgpu_buffer_desc desc            = qs_buffer_desc(&k, usage, size);
	crgpu_buffer buffer               = NULL;
	CHECK(crgpu_buffer_create(device, &desc, &buffer) == CR_SUCCESS);
	return buffer;
}

static void qs_buffer_state(crgpu_command_list cmd, crgpu_buffer buffer, CRGPU_RESOURCE_STATE before, CRGPU_RESOURCE_STATE after) {
	crgpu_buffer_barrier barrier;
	memset(&barrier, 0, sizeof(barrier));
	barrier.base.type    = CR_STRUCT_TYPE_GPU_BUFFER_BARRIER;
	barrier.buffer       = buffer;
	barrier.state_before = before;
	barrier.state_after  = after;
	crgpu_command_list_pipeline_barrier(cmd, &barrier, 1, NULL, 0);
}

// (1) Six vertices of a quad over the target's left half, as float bits
// halved, doubled by objects_double_comp on COMPUTE into a buffer shared
// with DIRECT, which draws them. Returns the pixels wrong.
static uint32_t qs_compute_to_vertices(crgpu_device device, qs_lane *compute, qs_lane *direct, crgpu_fence fence) {
	uint32_t wrong = 0;
	float quad[6][4];
	ds_quad(quad, -1.0f, -1.0f, 0.0f, 1.0f, 0.5f, false);
	uint32_t halves[24];
	memcpy(halves, quad, sizeof(halves));
	for (int v = 0; v < 24; ++v)
		halves[v] /= 2u; // every bit pattern here is even: -1, 0, 0.5 and 1
	const uint64_t bytes = sizeof(halves);

	crgpu_shader_module module = make_module(device, &crgpu_test_objects_double_comp, "queue kinds double");
	crgpu_shader_module vertex = make_module(device, &crgpu_test_objects_clip_vert, "queue kinds vertex");
	crgpu_shader_module frag   = make_module(device, &crgpu_test_objects_clip_frag, "queue kinds fragment");
	const CRGPU_DESCRIPTOR_TYPE types[2] = {CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER, CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	crgpu_descriptor_set_layout layout   = caps_layout_of(device, types, 2);
	crgpu_compute_pipeline doubler       = caps_compute(device, module, layout, 2 * sizeof(uint32_t), "queue kinds double");

	crgpu_graphics_pipeline_desc gd;
	memset(&gd, 0, sizeof(gd));
	gd.base.type                             = CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC;
	gd.vertex_module                         = vertex;
	gd.fragment_module                       = frag;
	gd.vertex_attributes[0].format           = CRGPU_FORMAT_R32G32B32A32_FLOAT;
	gd.vertex_attribute_count                = 1;
	gd.vertex_bindings[0].stride             = 4 * sizeof(float);
	gd.vertex_binding_count                  = 1;
	gd.primitive_topology                    = CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	gd.cull_mode                             = CRGPU_CULL_MODE_NONE;
	gd.front_face_ccw                        = true;
	gd.color_attachment_formats[0]           = CRGPU_FORMAT_R8G8B8A8_UNORM;
	gd.color_attachment_count                = 1;
	gd.push_constant_ranges[0].stage_flags   = CRGPU_SHADER_STAGE_FRAGMENT;
	gd.push_constant_ranges[0].size          = 4 * sizeof(float);
	gd.push_constant_range_count             = 1;
	gd.debug_name                            = "queue kinds draw";
	crgpu_graphics_pipeline draw             = NULL;
	if (vertex && frag)
		CHECK(crgpu_graphics_pipeline_create(device, &gd, &draw) == CR_SUCCESS);

	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type                     = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets                      = 1;
	pool_desc.pool_sizes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	pool_desc.pool_sizes[0].count           = 2;
	pool_desc.pool_size_count               = 1;
	crgpu_descriptor_pool pool              = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	crgpu_descriptor_set set = NULL;
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &set) == CR_SUCCESS);
	}

	crgpu_buffer upload = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, bytes, halves);
	crgpu_buffer source = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_DST, bytes, NULL);
	crgpu_buffer shared = qs_shared_buffer(device, CRGPU_QUEUE_KIND_COMPUTE | CRGPU_QUEUE_KIND_DIRECT,
	                                       CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_VERTEX, bytes);
	crgpu_image target  = make_image(device, NULL, CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | CRGPU_IMAGE_USAGE_TRANSFER_SRC,
	                                 CRGPU_FORMAT_R8G8B8A8_UNORM, QS_SIZE, QS_SIZE, "queue kinds target");
	crgpu_image_view view = make_image_view(target, CRGPU_IMAGE_ASPECT_COLOR);
	uint64_t pitch = 0, total = 0;
	crgpu_image_get_buffer_copy_size(target, 0, &pitch, &total);
	crgpu_buffer readback = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL);

	if (!(doubler && draw && set && upload && source && shared && view && readback)) {
		CHECK(!"case (1)'s objects were made");
		++wrong;
	} else {
		crgpu_descriptor_buffer_info infos[2] = {{source, 0, bytes}, {shared, 0, bytes}};
		crgpu_write_descriptor_set writes[2];
		memset(writes, 0, sizeof(writes));
		for (uint32_t w = 0; w < 2; ++w) {
			writes[w].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			writes[w].dst_set          = set;
			writes[w].dst_binding      = w;
			writes[w].descriptor_count = 1;
			writes[w].descriptor_type  = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			writes[w].buffer_info      = &infos[w];
		}
		crgpu_device_update_descriptor_sets(device, writes, 2);

		// COMPUTE: the halves copied in, doubled into the shared buffer;
		// signals 1.
		qs_begin(compute);
		qs_buffer_state(compute->cmd, source, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(compute->cmd, upload, source, 0, 0, bytes);
		qs_buffer_state(compute->cmd, source, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
		qs_buffer_state(compute->cmd, shared, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
		crgpu_command_list_bind_compute_pipeline(compute->cmd, doubler);
		crgpu_command_list_bind_compute_descriptor_sets(compute->cmd, doubler, 0, &set, 1);
		const uint32_t push[2] = {0u, 24u};
		crgpu_command_list_push_compute_constants(compute->cmd, doubler, 0, sizeof(push), push);
		CHECK(crgpu_command_list_dispatch(compute->cmd, 1, 1, 1) == CR_SUCCESS);
		qs_submit(compute, fence, 0, 1);

		// DIRECT: waits on 1, draws from the shared buffer from COMMON (the
		// rule for every buffer at a submission's start), reads back; 2.
		qs_begin(direct);
		qs_buffer_state(direct->cmd, shared, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_VERTEX_BUFFER);
		crgpu_command_list_image_barrier(direct->cmd, target, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                        = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view  = view;
		pass.color_attachments[0].load_op     = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op    = CRGPU_STORE_OP_STORE;
		pass.color_attachments[0].clear_color[0] = 0.4f;
		pass.color_attachments[0].clear_color[1] = 0.4f;
		pass.color_attachments[0].clear_color[2] = 0.4f;
		pass.color_attachments[0].clear_color[3] = 1.0f;
		pass.color_attachment_count           = 1;
		pass.width                            = QS_SIZE;
		pass.height                           = QS_SIZE;
		crgpu_command_list_begin_rendering(direct->cmd, &pass);
		CRGPU_VIEWPORT viewport = {0.0f, 0.0f, (float)QS_SIZE, (float)QS_SIZE, 0.0f, 1.0f};
		crgpu_command_list_set_viewports(direct->cmd, 0, 1, &viewport);
		CRGPU_SCISSOR_RECT scissor = {0.0f, 0.0f, (float)QS_SIZE, (float)QS_SIZE};
		crgpu_command_list_set_scissor_rects(direct->cmd, 0, 1, &scissor);
		const crgpu_vertex_buffer_binding vertices = make_binding(shared, 0, bytes);
		crgpu_command_list_set_vertex_buffers(direct->cmd, 0, 1, &vertices);
		crgpu_command_list_bind_graphics_pipeline(direct->cmd, draw);
		const float color[4] = {0.0f, 1.0f, 0.0f, 1.0f};
		crgpu_command_list_push_graphics_constants(direct->cmd, draw, 0, sizeof(color), color);
		CHECK(crgpu_command_list_draw(direct->cmd, 6, 0) == CR_SUCCESS);
		crgpu_command_list_end_rendering(direct->cmd);
		crgpu_command_list_image_barrier(direct->cmd, target, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		copy.buffer_row_length = (uint32_t)(pitch / 4);
		copy.array_layer_count = 1;
		copy.width             = QS_SIZE;
		copy.height            = QS_SIZE;
		copy.depth             = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(direct->cmd, target, readback, &copy) == CR_SUCCESS);
		qs_submit(direct, fence, 1, 2);
		qs_fence_reaches(device, fence, 2);

		void *mapped = NULL;
		CHECK(crgpu_buffer_map(readback, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(readback, 0, total) == CR_SUCCESS);
			for (uint32_t y = 0; y < QS_SIZE; ++y)
				for (uint32_t x = 0; x < QS_SIZE; ++x)
					wrong += x < QS_SIZE / 2 ? !pixel_is((const uint8_t *)mapped, (uint32_t)pitch, x, y, 0, 255, 0, 255)
					                         : !pixel_is((const uint8_t *)mapped, (uint32_t)pitch, x, y, 102, 102, 102, 255);
			crgpu_buffer_unmap(readback);
		} else {
			++wrong;
		}
	}
	crgpu_buffer_destroy(readback);
	crgpu_image_view_destroy(view);
	crgpu_image_destroy(target);
	crgpu_buffer_destroy(shared);
	crgpu_buffer_destroy(source);
	crgpu_buffer_destroy(upload);
	crgpu_descriptor_pool_destroy(pool);
	crgpu_graphics_pipeline_destroy(draw);
	crgpu_compute_pipeline_destroy(doubler);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(frag);
	crgpu_shader_module_destroy(vertex);
	crgpu_shader_module_destroy(module);
	return wrong;
}

// (2) A 4 x 4 image filled with (51, 102, 153, 204) by a copy on COPY,
// moved to SHADER_READ_ONLY on DIRECT and sampled there at its middle by
// objects_caps_sample_comp. Returns the channels wrong.
static uint32_t qs_copy_to_sampled(crgpu_device device, qs_lane *copy, qs_lane *direct, crgpu_fence fence) {
	uint32_t wrong = 0;
	crgpu_resource_queue_kinds_desc k = qs_kinds(CRGPU_QUEUE_KIND_COPY | CRGPU_QUEUE_KIND_DIRECT);
	crgpu_image_desc desc = qs_image_desc(&k, CRGPU_IMAGE_USAGE_SAMPLED | CRGPU_IMAGE_USAGE_TRANSFER_DST, CRGPU_FORMAT_R8G8B8A8_UNORM, QS_TEXELS);
	crgpu_image image     = NULL;
	CHECK(crgpu_image_create(device, &desc, &image) == CR_SUCCESS);
	crgpu_image_view view = make_image_view(image, CRGPU_IMAGE_ASPECT_COLOR);
	uint64_t pitch = 0, total = 0;
	crgpu_image_get_buffer_copy_size(image, 0, &pitch, &total);
	uint8_t *texels = (uint8_t *)calloc(1, (size_t)(total ? total : 1));
	for (uint32_t y = 0; texels && y < QS_TEXELS; ++y)
		for (uint32_t x = 0; x < QS_TEXELS; ++x) {
			uint8_t *p = texels + y * pitch + x * 4;
			p[0]       = 51;
			p[1]       = 102;
			p[2]       = 153;
			p[3]       = 204;
		}
	crgpu_buffer upload  = texels ? make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, total, texels) : NULL;
	crgpu_buffer out     = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, CRGPU_BUFFER_USAGE_STORAGE | CRGPU_BUFFER_USAGE_TRANSFER_SRC, 256, NULL);
	crgpu_buffer back    = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, 256, NULL);
	crgpu_shader_module module = make_module(device, &crgpu_test_objects_caps_sample_comp, "queue kinds sample");
	const CRGPU_DESCRIPTOR_TYPE types[3] = {CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE, CRGPU_DESCRIPTOR_TYPE_SAMPLER,
	                                        CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	crgpu_descriptor_set_layout layout = caps_layout_of(device, types, 3);
	crgpu_compute_pipeline sampler_pipeline = caps_compute(device, module, layout, 0, "queue kinds sample");
	crgpu_descriptor_pool_desc pool_desc;
	memset(&pool_desc, 0, sizeof(pool_desc));
	pool_desc.base.type = CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC;
	pool_desc.max_sets  = 1;
	for (uint32_t t = 0; t < 3; ++t) {
		pool_desc.pool_sizes[t].descriptor_type = types[t];
		pool_desc.pool_sizes[t].count           = 1;
	}
	pool_desc.pool_size_count  = 3;
	crgpu_descriptor_pool pool = NULL;
	CHECK(crgpu_descriptor_pool_create(device, &pool_desc, &pool) == CR_SUCCESS);
	crgpu_sampler_desc sampler_desc;
	memset(&sampler_desc, 0, sizeof(sampler_desc));
	sampler_desc.base.type      = CR_STRUCT_TYPE_GPU_SAMPLER_DESC;
	sampler_desc.mag_filter     = CRGPU_FILTER_LINEAR;
	sampler_desc.min_filter     = CRGPU_FILTER_LINEAR;
	sampler_desc.mipmap_filter  = CRGPU_FILTER_NEAREST;
	sampler_desc.address_mode_u = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_v = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.address_mode_w = CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler_desc.max_anisotropy = 1.0f;
	crgpu_sampler sampler       = NULL;
	CHECK(crgpu_sampler_create(device, &sampler_desc, &sampler) == CR_SUCCESS);
	crgpu_descriptor_set set = NULL;
	if (pool && layout) {
		crgpu_descriptor_set_desc set_desc;
		memset(&set_desc, 0, sizeof(set_desc));
		set_desc.base.type      = CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC;
		set_desc.pool           = pool;
		set_desc.set_layouts[0] = layout;
		set_desc.set_count      = 1;
		CHECK(crgpu_descriptor_set_create(device, &set_desc, &set) == CR_SUCCESS);
	}

	if (!(view && upload && out && back && sampler_pipeline && sampler && set)) {
		CHECK(!"case (2)'s objects were made");
		++wrong;
	} else {
		crgpu_descriptor_image_info image_info = {view, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY};
		crgpu_descriptor_buffer_info out_info  = {out, 0, 256};
		crgpu_write_descriptor_set writes[3];
		memset(writes, 0, sizeof(writes));
		writes[0].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
		writes[0].image_info      = &image_info;
		writes[1].descriptor_type = CRGPU_DESCRIPTOR_TYPE_SAMPLER;
		writes[1].sampler         = sampler;
		writes[2].descriptor_type = CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		writes[2].buffer_info     = &out_info;
		for (uint32_t w = 0; w < 3; ++w) {
			writes[w].base.type        = CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET;
			writes[w].dst_set          = set;
			writes[w].dst_binding      = w;
			writes[w].descriptor_count = 1;
		}
		crgpu_device_update_descriptor_sets(device, writes, 3);

		// COPY: the texels copied in, left in TRANSFER_DST; signals 3.
		qs_begin(copy);
		crgpu_command_list_image_barrier(copy->cmd, image, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_TRANSFER_DST);
		crgpu_image_buffer_copy_desc region;
		memset(&region, 0, sizeof(region));
		region.buffer_row_length = (uint32_t)(pitch / 4);
		region.array_layer_count = 1;
		region.width             = QS_TEXELS;
		region.height            = QS_TEXELS;
		region.depth             = 1;
		CHECK(crgpu_command_list_copy_buffer_to_image(copy->cmd, upload, image, &region) == CR_SUCCESS);
		qs_submit(copy, fence, 0, 3);

		// DIRECT: waits on 3; the image's first barrier here is from the
		// layout COPY left it in.
		qs_begin(direct);
		crgpu_command_list_image_barrier(direct->cmd, image, CRGPU_IMAGE_LAYOUT_TRANSFER_DST, CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY);
		qs_buffer_state(direct->cmd, out, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS);
		crgpu_command_list_bind_compute_pipeline(direct->cmd, sampler_pipeline);
		crgpu_command_list_bind_compute_descriptor_sets(direct->cmd, sampler_pipeline, 0, &set, 1);
		CHECK(crgpu_command_list_dispatch(direct->cmd, 1, 1, 1) == CR_SUCCESS);
		qs_buffer_state(direct->cmd, out, CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(direct->cmd, out, back, 0, 0, 16);
		qs_submit(direct, fence, 3, 4);
		qs_fence_reaches(device, fence, 4);

		void *mapped = NULL;
		CHECK(crgpu_buffer_map(back, 0, 16, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(back, 0, 16) == CR_SUCCESS);
			float got[4];
			memcpy(got, mapped, sizeof(got));
			const float want[4] = {0.2f, 0.4f, 0.6f, 0.8f};
			for (int c = 0; c < 4; ++c) {
				const float d = got[c] - want[c];
				if (d < -0.01f || d > 0.01f) {
					fprintf(stderr, "  case (2): channel %d is %f, expected %f\n", c, (double)got[c], (double)want[c]);
					++wrong;
				}
			}
			crgpu_buffer_unmap(back);
		} else {
			++wrong;
		}
	}
	crgpu_descriptor_pool_destroy(pool);
	crgpu_sampler_destroy(sampler);
	crgpu_compute_pipeline_destroy(sampler_pipeline);
	crgpu_descriptor_set_layout_destroy(layout);
	crgpu_shader_module_destroy(module);
	crgpu_buffer_destroy(back);
	crgpu_buffer_destroy(out);
	crgpu_buffer_destroy(upload);
	free(texels);
	crgpu_image_view_destroy(view);
	crgpu_image_destroy(image);
	return wrong;
}

// (3) A buffer written by a copy on DIRECT and read back by a copy on COPY.
// Returns the bytes wrong.
static uint32_t qs_direct_to_copy(crgpu_device device, qs_lane *direct, qs_lane *copy, crgpu_fence fence) {
	uint32_t wrong = 0;
	uint8_t pattern[QS_BYTES];
	for (uint32_t b = 0; b < QS_BYTES; ++b)
		pattern[b] = (uint8_t)(b * 7u + 3u);
	crgpu_buffer upload = make_buffer(device, CRGPU_MEMORY_KIND_UPLOAD, CRGPU_BUFFER_USAGE_TRANSFER_SRC, QS_BYTES, pattern);
	crgpu_buffer shared = qs_shared_buffer(device, CRGPU_QUEUE_KIND_DIRECT | CRGPU_QUEUE_KIND_COPY,
	                                       CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST, QS_BYTES);
	crgpu_buffer back   = make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, QS_BYTES, NULL);
	if (!(upload && shared && back)) {
		CHECK(!"case (3)'s objects were made");
		++wrong;
	} else {
		qs_begin(direct);
		qs_buffer_state(direct->cmd, shared, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(direct->cmd, upload, shared, 0, 0, QS_BYTES);
		qs_submit(direct, fence, 0, 5);
		qs_begin(copy);
		qs_buffer_state(copy->cmd, shared, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_SOURCE);
		crgpu_command_list_copy_buffer(copy->cmd, shared, back, 0, 0, QS_BYTES);
		qs_submit(copy, fence, 5, 6);
		qs_fence_reaches(device, fence, 6);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(back, 0, QS_BYTES, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(back, 0, QS_BYTES) == CR_SUCCESS);
			for (uint32_t b = 0; b < QS_BYTES; ++b)
				wrong += ((const uint8_t *)mapped)[b] != pattern[b];
			crgpu_buffer_unmap(back);
		} else {
			++wrong;
		}
	}
	crgpu_buffer_destroy(back);
	crgpu_buffer_destroy(shared);
	crgpu_buffer_destroy(upload);
	return wrong;
}

// Whether the adapter's pools hold a DIRECT, a COMPUTE and a COPY queue
// together.
static bool qs_pools_fit(crgpu_adapter adapter) {
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	bool fits = properties.queue_pools != NULL;
	for (uint32_t p = 0; fits && p < properties.queue_pool_count; ++p) {
		const CRGPU_QUEUE_POOL *pool = &properties.queue_pools[p];
		uint32_t asked               = 0;
		for (CRGPU_QUEUE_KINDS kind = CRGPU_QUEUE_KIND_DIRECT; kind <= CRGPU_QUEUE_KIND_COPY; kind <<= 1)
			asked += (pool->kinds & kind) != 0;
		fits = asked <= pool->max_queues;
	}
	return fits;
}

static void test_queue_kinds(crgpu_adapter adapter) {
	qs_run r;
	const bool fits = qs_pools_fit(adapter);
	// Refusals on a device without a COPY queue (with a COMPUTE one where
	// it fits beside DIRECT), then on one with all three.
	if (qs_setup(&r, adapter, fits ? 1 : 0, 0))
		qs_refusals(&r);
	else
		CHECK(!"the queue kinds' first device was made");
	qs_teardown(&r);
	if (!fits) {
		printf("crgpu_objects_test: queue kinds: the adapter's pools can't hold a direct, a compute and a copy queue, the uses skipped\n");
		return;
	}
	if (!qs_setup(&r, adapter, 1, 1)) {
		CHECK(!"the queue kinds' second device was made");
		qs_teardown(&r);
		return;
	}
	qs_refusals(&r);
	qs_lane direct, compute, copy;
	const bool lanes = qs_lane_make(r.device, CRGPU_COMMAND_LIST_TYPE_DIRECT, &direct) &
	                   qs_lane_make(r.device, CRGPU_COMMAND_LIST_TYPE_COMPUTE, &compute) &
	                   qs_lane_make(r.device, CRGPU_COMMAND_LIST_TYPE_COPY, &copy);
	crgpu_fence fence = NULL;
	CHECK(crgpu_fence_create(r.device, CRGPU_FENCE_FLAG_NONE, 0, &fence) == CR_SUCCESS);
	if (lanes && fence) {
		const uint32_t one   = qs_compute_to_vertices(r.device, &compute, &direct, fence);
		const uint32_t two   = qs_copy_to_sampled(r.device, &copy, &direct, fence);
		const uint32_t three = qs_direct_to_copy(r.device, &direct, &copy, fence);
		CHECK(one == 0);
		CHECK(two == 0);
		CHECK(three == 0);
		printf("crgpu_objects_test: queue kinds: compute to vertices %u pixels wrong, copy to sampled %u channels wrong, "
		       "direct to copy %u bytes wrong\n",
		       one, two, three);
	} else {
		CHECK(!"the queue kinds' lanes were made");
	}
	crgpu_fence_destroy(fence);
	qs_lane_destroy(&copy);
	qs_lane_destroy(&compute);
	qs_lane_destroy(&direct);
	qs_teardown(&r);
}

// ---- A swap chain's frames -----------------------------------------------------

#if defined(_WIN32)
static LRESULT CALLBACK hidden_window_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
	return DefWindowProcW(window, message, w, l);
}

// A window that is never shown: a surface needs one, nobody needs to see it.
static HWND hidden_window_create(void) {
	WNDCLASSEXW window_class;
	memset(&window_class, 0, sizeof(window_class));
	window_class.cbSize        = sizeof(window_class);
	window_class.lpfnWndProc   = hidden_window_proc;
	window_class.hInstance     = GetModuleHandleW(NULL);
	window_class.lpszClassName = L"crgpu_objects_test";
	RegisterClassExW(&window_class);
	RECT rect = {0, 0, 64, 64};
	AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
	return CreateWindowExW(0, L"crgpu_objects_test", L"crgpu_objects_test", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
	                       rect.bottom - rect.top, NULL, NULL, GetModuleHandleW(NULL), NULL);
}

static void hidden_window_destroy(HWND window) {
	DestroyWindow(window);
	MSG message;
	while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
		TranslateMessage(&message);
		DispatchMessageW(&message);
	}
	UnregisterClassW(L"crgpu_objects_test", GetModuleHandleW(NULL));
}
#endif

static bool callback_refuses(void *vk_instance, void *user_data, void *out_surface) {
	(void)vk_instance;
	(void)out_surface;
	++*(int *)user_data;
	return false;
}

#if CRGPU_COMPILE_VULKAN_API && defined(_WIN32)
// What the callback needs of Vulkan, declared here so that the test needs no
// Vulkan headers: vkCreateWin32SurfaceKHR, found through the loader.
typedef struct test_win32_surface_info {
	uint32_t type; // VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR
	const void *next;
	uint32_t flags;
	HINSTANCE instance;
	HWND window;
} test_win32_surface_info;
typedef void (*test_vk_void_fn)(void);
typedef test_vk_void_fn (*test_get_instance_proc_fn)(void *instance, const char *name);
typedef int32_t (*test_create_win32_surface_fn)(void *instance, const test_win32_surface_info *info, const void *allocator, uint64_t *surface);

typedef struct callback_window {
	HWND window;
	int calls;
	void *instance_seen;
} callback_window;

static bool callback_makes_win32_surface(void *vk_instance, void *user_data, void *out_surface) {
	callback_window *w = (callback_window *)user_data;
	++w->calls;
	w->instance_seen = vk_instance;
	HMODULE loader   = GetModuleHandleW(L"vulkan-1.dll");
	if (!loader)
		return false;
	test_get_instance_proc_fn get = (test_get_instance_proc_fn)(void *)GetProcAddress(loader, "vkGetInstanceProcAddr");
	if (!get)
		return false;
	test_create_win32_surface_fn create = (test_create_win32_surface_fn)(void *)get(vk_instance, "vkCreateWin32SurfaceKHR");
	if (!create)
		return false;
	test_win32_surface_info info = {1000009000u, NULL, 0, GetModuleHandleW(NULL), w->window};
	return create(vk_instance, &info, NULL, (uint64_t *)out_surface) == 0;
}
#endif

// [surface]'s format and colour space pairs (card S11 c): the count, then
// the pairs, then a capacity of 1; every pair makes a swap chain and reads
// back its colour space; a pair not reported is refused; SRGB_NONLINEAR
// with B8G8R8A8_UNORM and B8G8R8A8_UNORM_SRGB is among them on every
// surface. Fills [srgb] with whether the second is.
static void check_surface_formats(crgpu_device device, crgpu_surface surface, const char *what) {
	uint32_t count = 0;
	CHECK(crgpu_surface_get_formats(device, surface, 0, NULL, &count) == CR_SUCCESS);
	CHECK(count > 0);
	CRGPU_SURFACE_FORMAT *pairs = (CRGPU_SURFACE_FORMAT *)calloc(count ? count : 1, sizeof(CRGPU_SURFACE_FORMAT));
	if (!pairs)
		return;
	uint32_t again = 0;
	CHECK(crgpu_surface_get_formats(device, surface, count, pairs, &again) == CR_SUCCESS);
	CHECK(again == count);
	CRGPU_SURFACE_FORMAT one[2];
	memset(one, 0xab, sizeof(one));
	uint32_t total = 0;
	CHECK(crgpu_surface_get_formats(device, surface, 1, one, &total) == CR_SUCCESS);
	CHECK(total == count);
	CHECK(one[0].format == pairs[0].format && one[0].color_space == pairs[0].color_space);
	CHECK(one[1].format == 0xababababu);

	bool unorm = false, srgb = false;
	for (uint32_t i = 0; i < count; ++i) {
		CHECK(pairs[i].format != CRGPU_FORMAT_UNKNOWN);
		CHECK(pairs[i].color_space >= CRGPU_COLOR_SPACE_SRGB_NONLINEAR && pairs[i].color_space <= CRGPU_COLOR_SPACE_HDR10_ST2084);
		if (pairs[i].color_space == CRGPU_COLOR_SPACE_SRGB_NONLINEAR) {
			unorm = unorm || pairs[i].format == CRGPU_FORMAT_B8G8R8A8_UNORM;
			srgb  = srgb || pairs[i].format == CRGPU_FORMAT_B8G8R8A8_UNORM_SRGB;
		}
		crgpu_swap_chain_desc desc = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
		desc.format                = pairs[i].format;
		desc.color_space           = pairs[i].color_space;
		crgpu_swap_chain swap_chain = NULL;
		const CR_RESULT made        = crgpu_swap_chain_create(device, &desc, &swap_chain);
		if (made != CR_SUCCESS)
			fprintf(stderr, "crgpu_objects_test: %s: format %u in colour space %u reported and refused (%s)\n", what, (unsigned)pairs[i].format,
			    (unsigned)pairs[i].color_space, cr_result_str(made));
		CHECK(made == CR_SUCCESS);
		if (swap_chain) {
			crgpu_swap_chain_desc read;
			memset(&read, 0, sizeof(read));
			CHECK(crgpu_swap_chain_get_desc(swap_chain, &read) == CR_SUCCESS);
			CHECK(read.format == pairs[i].format && read.color_space == pairs[i].color_space);
			crgpu_swap_chain_destroy(swap_chain);
		}
	}
	CHECK(unorm);
	CHECK(srgb);

	// Refused: a format no surface presents, and a reported format in a
	// colour space not reported with it (where there is one). Vulkan once
	// made such a swap chain in B8G8R8A8_SRGB instead.
	crgpu_swap_chain_desc desc  = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	crgpu_swap_chain swap_chain = NULL;
	desc.format                 = CRGPU_FORMAT_R32_FLOAT;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED);
	CHECK(swap_chain == NULL);
	for (CRGPU_COLOR_SPACE space = CRGPU_COLOR_SPACE_SRGB_NONLINEAR; space <= CRGPU_COLOR_SPACE_HDR10_ST2084; ++space) {
		bool reported = false;
		for (uint32_t i = 0; i < count; ++i)
			reported = reported || (pairs[i].format == CRGPU_FORMAT_B8G8R8A8_UNORM && pairs[i].color_space == space);
		if (reported)
			continue;
		desc             = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
		desc.color_space = space;
		CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED);
		CHECK(swap_chain == NULL);
	}
	printf("crgpu_objects_test: %u format and colour space pairs on %s, each made into a swap chain (card S11 c)\n", (unsigned)count, what);
	free(pairs);
}

// An _SRGB swap chain's back buffer holds encoded values: a linear 0.5
// cleared into B8G8R8A8_UNORM_SRGB reads back about 188 (card S11 c; D3D12
// makes its buffers UNORM and its views _SRGB to keep this).
static void check_srgb_back_buffer(crgpu_device device, crgpu_surface surface, const char *what) {
	crgpu_swap_chain_desc desc = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	desc.format                 = CRGPU_FORMAT_B8G8R8A8_UNORM_SRGB;
	desc.usage                  = CRGPU_IMAGE_USAGE_TRANSFER_SRC;
	crgpu_swap_chain swap_chain = NULL;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
	if (!swap_chain)
		return;
	crgpu_swap_chain_desc created;
	memset(&created, 0, sizeof(created));
	CHECK(crgpu_swap_chain_get_desc(swap_chain, &created) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type            = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                 = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	const uint32_t index = crgpu_swap_chain_acquire_next_image(swap_chain);
	crgpu_image_view view = crgpu_swap_chain_get_image_view(swap_chain, index);
	crgpu_image_view_desc view_desc;
	memset(&view_desc, 0, sizeof(view_desc));
	view_desc.base.type = CR_STRUCT_TYPE_GPU_IMAGE_VIEW_DESC;
	if (view)
		CHECK(crgpu_image_view_get_desc(view, &view_desc) == CR_SUCCESS);
	uint64_t row_pitch = 0, total = 0;
	if (view_desc.parent_image)
		crgpu_image_get_buffer_copy_size(view_desc.parent_image, 0, &row_pitch, &total);
	crgpu_buffer back = total ? make_buffer(device, CRGPU_MEMORY_KIND_READBACK, CRGPU_BUFFER_USAGE_TRANSFER_DST, total, NULL) : NULL;
	CHECK(back != NULL);
	if (cmd && view && back) {
		crgpu_command_list_begin(cmd);
		crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view = view;
		pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
		for (int c = 0; c < 4; ++c)
			pass.color_attachments[0].clear_color[c] = 0.5f;
		pass.color_attachment_count = 1;
		pass.width                  = created.width;
		pass.height                 = created.height;
		crgpu_command_list_begin_rendering(cmd, &pass);
		crgpu_command_list_end_rendering(cmd);
		crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC);
		crgpu_image_buffer_copy_desc copy;
		memset(&copy, 0, sizeof(copy));
		copy.buffer_row_length = (uint32_t)(row_pitch / 4);
		copy.array_layer_count = 1;
		copy.width             = created.width;
		copy.height            = created.height;
		copy.depth             = 1;
		CHECK(crgpu_command_list_copy_image_to_buffer(cmd, view_desc.parent_image, back, &copy) == CR_SUCCESS);
		crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_TRANSFER_SRC, CRGPU_IMAGE_LAYOUT_PRESENT_SRC);
		crgpu_command_list_end(cmd);
		CHECK(crgpu_command_queue_submit_lists_synced(desc.queue, &cmd, 1, swap_chain) == CR_SUCCESS);
		const crgpu_present_desc present = {.base = {CR_STRUCT_TYPE_GPU_PRESENT_DESC, NULL}};
		CHECK(crgpu_swap_chain_present(swap_chain, &present) == CR_SUCCESS);
		crgpu_command_queue_wait_idle(desc.queue);
		void *mapped = NULL;
		CHECK(crgpu_buffer_map(back, 0, total, &mapped) == CR_SUCCESS);
		if (mapped) {
			CHECK(crgpu_buffer_invalidate(back, 0, total) == CR_SUCCESS);
			const uint8_t *texel = (const uint8_t *)mapped + row_pitch * (created.height / 2) + 4u * (created.width / 2);
			// sRGB's curve at 0.5 is 0.7354, 187.5 of 255; the alpha is linear.
			const bool encoded = texel[0] >= 186 && texel[0] <= 189 && texel[1] >= 186 && texel[1] <= 189 && texel[2] >= 186 && texel[2] <= 189 &&
			                     texel[3] >= 127 && texel[3] <= 128;
			if (!encoded)
				fprintf(stderr, "crgpu_objects_test: %s: an _SRGB back buffer cleared to 0.5 reads %u %u %u %u\n", what, texel[0], texel[1], texel[2],
				    texel[3]);
			CHECK(encoded);
			crgpu_buffer_unmap(back);
		}
		printf("crgpu_objects_test: an _SRGB swap chain on %s holds encoded values (card S11 c)\n", what);
	}
	crgpu_buffer_destroy(back);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_swap_chain_destroy(swap_chain);
}

// Three frames into a swap chain on [surface]: acquired, cleared, submitted
// with crgpu_command_queue_submit_lists_synced() and presented with a desc,
// each present returning CR_SUCCESS (card S11 d); a present's desc of the
// wrong type, or with a chain, refused.
static void present_frames(crgpu_device device, crgpu_surface surface, const char *what) {
	crgpu_swap_chain_desc desc = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	crgpu_swap_chain swap_chain = NULL;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
	if (!swap_chain)
		return;
	crgpu_swap_chain_desc created;
	memset(&created, 0, sizeof(created));
	created.base.type = CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC;
	CHECK(crgpu_swap_chain_get_desc(swap_chain, &created) == CR_SUCCESS);
	CHECK(created.color_space == CRGPU_COLOR_SPACE_SRGB_NONLINEAR);

	crgpu_present_desc present = {.base = {CR_STRUCT_TYPE_GPU_PRESENT_DESC, NULL}};
	crgpu_present_desc wrong   = {.base = {CR_STRUCT_TYPE_GPU_SUBMIT_DESC, NULL}};
	crgpu_present_desc chained = {.base = {CR_STRUCT_TYPE_GPU_PRESENT_DESC, &wrong.base}};
	CHECK(crgpu_swap_chain_present(NULL, &present) == CR_RESULT_GPU_INVALID_SWAP_CHAIN);
	CHECK(crgpu_swap_chain_present(swap_chain, NULL) == CR_RESULT_NULL_DESC);
	CHECK(crgpu_swap_chain_present(swap_chain, &wrong) == CR_RESULT_STRUCT_WRONG_TYPE);
	CHECK(crgpu_swap_chain_present(swap_chain, &chained) == CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN);

	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type            = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                 = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	CHECK(crgpu_swap_chain_get_image_view(NULL, 0) == NULL);
	CHECK(crgpu_swap_chain_get_image_view(swap_chain, created.buffer_count) == NULL);
	int presented = 0;
	for (int frame = 0; cmd && frame < 3; ++frame) {
		const uint32_t index = crgpu_swap_chain_acquire_next_image(swap_chain);
		CHECK(index < created.buffer_count);
		crgpu_image_view view = crgpu_swap_chain_get_image_view(swap_chain, index);
		CHECK(view != NULL);
		if (!view)
			break;
		CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
		crgpu_command_list_begin(cmd);
		crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		crgpu_rendering_begin_desc pass;
		memset(&pass, 0, sizeof(pass));
		pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
		pass.color_attachments[0].image_view = view;
		pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
		pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
		pass.color_attachment_count          = 1;
		pass.width                           = created.width;
		pass.height                          = created.height;
		crgpu_command_list_begin_rendering(cmd, &pass);
		crgpu_command_list_end_rendering(cmd);
		crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_PRESENT_SRC);
		crgpu_command_list_end(cmd);
		CHECK(crgpu_command_queue_submit_lists_synced(NULL, &cmd, 1, swap_chain) == CR_RESULT_GPU_INVALID_COMMAND_QUEUE);
		CHECK(crgpu_command_queue_submit_lists_synced(desc.queue, &cmd, 1, NULL) == CR_RESULT_GPU_INVALID_SWAP_CHAIN);
		CHECK(crgpu_command_queue_submit_lists_synced(desc.queue, &cmd, 1, swap_chain) == CR_SUCCESS);
		const CR_RESULT shown = crgpu_swap_chain_present(swap_chain, &present);
		if (shown != CR_SUCCESS)
			fprintf(stderr, "crgpu_objects_test: %s: present returned %s\n", what, cr_result_str(shown));
		CHECK(shown == CR_SUCCESS);
		presented += shown == CR_SUCCESS;
	}
	CHECK(presented == 3);
	printf("crgpu_objects_test: %d frames presented to %s\n", presented, what);
	crgpu_command_queue_wait_idle(desc.queue);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_swap_chain_destroy(swap_chain);
}

// [surface]'s present modes (card S95): FIFO among them and nothing
// outside the three; each one reported made into a swap chain and read back
// as created; each one not reported refused with
// CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED. Vulkan once made FIFO of a mode
// the surface didn't offer.
static void check_present_modes(crgpu_device device, crgpu_surface surface, const char *what) {
	CRGPU_PRESENT_MODES modes = 0;
	CHECK(crgpu_surface_get_present_modes(device, surface, &modes) == CR_SUCCESS);
	CHECK(modes & CRGPU_PRESENT_MODES_FIFO);
	CHECK((modes & ~(CRGPU_PRESENT_MODES_FIFO | CRGPU_PRESENT_MODES_MAILBOX | CRGPU_PRESENT_MODES_IMMEDIATE)) == 0);
	int refused = 0;
	for (CRGPU_PRESENT_MODE mode = CRGPU_PRESENT_MODE_FIFO; mode <= CRGPU_PRESENT_MODE_IMMEDIATE; ++mode) {
		crgpu_swap_chain_desc desc  = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
		desc.present_mode           = mode;
		crgpu_swap_chain swap_chain = NULL;
		const CR_RESULT made        = crgpu_swap_chain_create(device, &desc, &swap_chain);
		if ((modes >> mode) & 1u) {
			if (made != CR_SUCCESS)
				fprintf(stderr, "crgpu_objects_test: %s: present mode %u reported and refused (%s)\n", what, (unsigned)mode, cr_result_str(made));
			CHECK(made == CR_SUCCESS);
			if (swap_chain) {
				crgpu_swap_chain_desc read;
				memset(&read, 0, sizeof(read));
				CHECK(crgpu_swap_chain_get_desc(swap_chain, &read) == CR_SUCCESS);
				CHECK(read.present_mode == mode);
			}
		} else {
			if (made != CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED)
				fprintf(stderr, "crgpu_objects_test: %s: present mode %u not reported, and made (%s)\n", what, (unsigned)mode, cr_result_str(made));
			CHECK(made == CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED);
			CHECK(swap_chain == NULL);
			++refused;
		}
		crgpu_swap_chain_destroy(swap_chain);
	}
	printf("crgpu_objects_test: present modes on %s: FIFO%s%s; each made, %d not reported refused (card S95)\n", what,
	    (modes & CRGPU_PRESENT_MODES_MAILBOX) ? ", MAILBOX" : "", (modes & CRGPU_PRESENT_MODES_IMMEDIATE) ? ", IMMEDIATE" : "", refused);
}

// [surface]'s image count range (card S95 c): a swap chain at the fewest
// and, where there is a most, at the most, each with at least that many
// back buffers; one fewer than the fewest and one more than the most
// refused. And max_frames_in_flight 1, 2, 3 and 16 made and read back.
static void check_image_counts(crgpu_device device, crgpu_surface surface, const char *what) {
	uint32_t least = 0, most = 0;
	CHECK(crgpu_surface_get_image_count_range(device, surface, &least, &most) == CR_SUCCESS);
	CHECK(least >= 1);
	CHECK(most >= least);
	const uint32_t asks[2] = {least, most};
	for (int i = 0; i < 2; ++i) {
		if (asks[i] == CR_UINT32_MAX)
			continue;
		crgpu_swap_chain_desc desc  = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
		desc.buffer_count           = asks[i];
		crgpu_swap_chain swap_chain = NULL;
		CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
		if (swap_chain) {
			crgpu_swap_chain_desc read;
			memset(&read, 0, sizeof(read));
			CHECK(crgpu_swap_chain_get_desc(swap_chain, &read) == CR_SUCCESS);
			CHECK(read.buffer_count >= asks[i]);
			crgpu_swap_chain_destroy(swap_chain);
		}
	}
	crgpu_swap_chain_desc desc  = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	crgpu_swap_chain swap_chain = NULL;
	if (least > 1) {
		desc.buffer_count = least - 1;
		CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_DESC_INVALID_PARAMETERS);
		CHECK(swap_chain == NULL);
		crgpu_swap_chain_destroy(swap_chain);
		swap_chain = NULL;
	}
	if (most != CR_UINT32_MAX) {
		desc.buffer_count = most + 1;
		CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_RESULT_DESC_INVALID_PARAMETERS);
		CHECK(swap_chain == NULL);
		crgpu_swap_chain_destroy(swap_chain);
		swap_chain = NULL;
	}
	const uint32_t frames[4] = {1, 2, 3, 16};
	for (int i = 0; i < 4; ++i) {
		desc                      = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
		desc.max_frames_in_flight = frames[i];
		swap_chain                = NULL;
		CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
		if (swap_chain) {
			crgpu_swap_chain_desc read;
			memset(&read, 0, sizeof(read));
			CHECK(crgpu_swap_chain_get_desc(swap_chain, &read) == CR_SUCCESS);
			CHECK(read.max_frames_in_flight == frames[i]);
			crgpu_swap_chain_destroy(swap_chain);
		}
	}
	if (most == CR_UINT32_MAX)
		printf("crgpu_objects_test: image counts on %s: %u and up, the fewest made, one fewer refused (card S95 c)\n", what, (unsigned)least);
	else
		printf("crgpu_objects_test: image counts on %s: %u to %u, both ends made, past each refused (card S95 c)\n", what, (unsigned)least,
		    (unsigned)most);
}

// How long a held frame's GPU work is meant to take.
#define OVERLAP_HOLD_MS 600u
// The bytes each copy of the held work moves.
#define OVERLAP_COPY_BYTES (UINT64_C(32) << 20)

// [copies] copies of OVERLAP_COPY_BYTES from [src] to [dst], each ordered
// after the last by a COPY_DEST to COPY_DEST entry; both buffers COMMON
// before and after.
static void record_held_work(crgpu_command_list cmd, crgpu_buffer src, crgpu_buffer dst, uint32_t copies) {
	fw_buffer_state(cmd, src, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_SOURCE);
	fw_buffer_state(cmd, dst, CRGPU_RESOURCE_STATE_COMMON, CRGPU_RESOURCE_STATE_COPY_DEST);
	for (uint32_t i = 0; i < copies; ++i) {
		if (i)
			fw_buffer_state(cmd, dst, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COPY_DEST);
		crgpu_command_list_copy_buffer(cmd, src, dst, 0, 0, OVERLAP_COPY_BYTES);
	}
	fw_buffer_state(cmd, dst, CRGPU_RESOURCE_STATE_COPY_DEST, CRGPU_RESOURCE_STATE_COMMON);
	fw_buffer_state(cmd, src, CRGPU_RESOURCE_STATE_COPY_SOURCE, CRGPU_RESOURCE_STATE_COMMON);
}

// How many copies make about OVERLAP_HOLD_MS of GPU work on [queue]: one
// list of a few timed, scaled. 0 if the run failed.
static uint32_t calibrate_held_work(crgpu_device device, crgpu_command_queue queue, crgpu_command_allocator allocator, crgpu_command_list cmd,
    crgpu_buffer src, crgpu_buffer dst, crgpu_fence fence, uint64_t *fence_value) {
	uint32_t copies = 4;
	for (int round = 0; round < 8; ++round) {
		CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
		crgpu_command_list_begin(cmd);
		record_held_work(cmd, src, dst, copies);
		crgpu_command_list_end(cmd);
		crgpu_submit_desc submit;
		memset(&submit, 0, sizeof(submit));
		submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
		submit.cmd_lists          = &cmd;
		submit.cmd_list_count     = 1;
		submit.signal_fence       = fence;
		submit.signal_fence_value = ++*fence_value;
		const uint64_t begun      = crperf_get_monotonic_time_ns();
		if (crgpu_command_queue_submit(queue, &submit) != CR_SUCCESS)
			return 0;
		if (crgpu_fence_wait(device, &fence, fence_value, 1, true, CR_UINT64_MAX) != CR_SUCCESS)
			return 0;
		const uint64_t took_ms = (crperf_get_monotonic_time_ns() - begun) / 1000000u;
		// Scaled once the run is long enough to time.
		if (took_ms >= 50) {
			const uint64_t scaled = (uint64_t)copies * OVERLAP_HOLD_MS / took_ms;
			return scaled < 1 ? 1 : scaled > 100000 ? 100000 : (uint32_t)scaled;
		}
		copies *= 4;
	}
	return copies;
}

// One frame into [swap_chain]: [copies] copies of held work where it isn't
// 0, then a clear of the back buffer, submitted synchronized with the swap
// chain and presented.
static void overlap_frame(crgpu_command_queue queue, crgpu_swap_chain swap_chain, crgpu_command_allocator allocator, crgpu_command_list cmd,
    uint32_t index, crgpu_buffer src, crgpu_buffer dst, uint32_t copies, crgpu_fence done, uint64_t done_value) {
	crgpu_swap_chain_desc created;
	memset(&created, 0, sizeof(created));
	CHECK(crgpu_swap_chain_get_desc(swap_chain, &created) == CR_SUCCESS);
	crgpu_image_view view = crgpu_swap_chain_get_image_view(swap_chain, index);
	CHECK(view != NULL);
	if (!view)
		return;
	CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
	crgpu_command_list_begin(cmd);
	if (copies)
		record_held_work(cmd, src, dst, copies);
	crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	crgpu_rendering_begin_desc pass;
	memset(&pass, 0, sizeof(pass));
	pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	pass.color_attachments[0].image_view = view;
	pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
	pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
	pass.color_attachment_count          = 1;
	pass.width                           = created.width;
	pass.height                          = created.height;
	crgpu_command_list_begin_rendering(cmd, &pass);
	crgpu_command_list_end_rendering(cmd);
	crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_PRESENT_SRC);
	crgpu_command_list_end(cmd);
	// Synchronized with the swap chain, signalling [done] to [done_value]
	// where it is given: what the test reads the frame's completion by.
	crgpu_submit_desc submit;
	memset(&submit, 0, sizeof(submit));
	submit.base.type          = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	submit.cmd_lists          = &cmd;
	submit.cmd_list_count     = 1;
	submit.signal_fence       = done;
	submit.signal_fence_value = done_value;
	submit.swap_chain         = swap_chain;
	CHECK(crgpu_command_queue_submit(queue, &submit) == CR_SUCCESS);
	const crgpu_present_desc present = {.base = {CR_STRUCT_TYPE_GPU_PRESENT_DESC, NULL}};
	CHECK(crgpu_swap_chain_present(swap_chain, &present) == CR_SUCCESS);
}

// The frames in flight themselves (card S95): a frame whose GPU work takes
// about OVERLAP_HOLD_MS, presented, its completion read by a fence it
// signals. With max_frames_in_flight 1 the next acquire returns only once
// that work is done. With 2, where the work is still running when the next
// acquire is called, the acquire returns while it still runs. Where present
// itself waited for the frame (llvmpipe's X11 WSI copies the image out in
// present), the overlap can't be seen and is said so. (A frame held by a
// fence wait no submission has signalled yet is no test of it: Mesa
// resolves such a wait on the CPU inside present, so present itself
// waits.)
static void check_frames_overlap(crgpu_device device, crgpu_surface surface, const char *what) {
	crgpu_fence fence = NULL;
	CHECK(crgpu_fence_create(device, CRGPU_FENCE_FLAG_NONE, 0, &fence) == CR_SUCCESS);
	uint64_t fence_value = 0;
	const CRGPU_BUFFER_USAGE usage = CRGPU_BUFFER_USAGE_TRANSFER_SRC | CRGPU_BUFFER_USAGE_TRANSFER_DST;
	crgpu_buffer src = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, usage, OVERLAP_COPY_BYTES, NULL);
	crgpu_buffer dst = make_buffer(device, CRGPU_MEMORY_KIND_DEVICE, usage, OVERLAP_COPY_BYTES, NULL);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type              = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                   = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocators[2] = {NULL, NULL};
	crgpu_command_list lists[2]           = {NULL, NULL};
	for (int i = 0; i < 2; ++i) {
		CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocators[i]) == CR_SUCCESS);
		if (allocators[i])
			CHECK(crgpu_command_list_create(allocators[i], &lists[i]) == CR_SUCCESS);
	}
	crgpu_command_queue queue = NULL;
	crgpu_command_queue_get(device, CRGPU_COMMAND_LIST_TYPE_DIRECT, 0, &queue);
	const bool ready     = fence && src && dst && lists[0] && lists[1] && queue;
	const uint32_t copies = ready ? calibrate_held_work(device, queue, allocators[0], lists[0], src, dst, fence, &fence_value) : 0;
	CHECK(!ready || copies != 0);
	for (uint32_t frames = 1; copies && frames <= 2; ++frames) {
		crgpu_swap_chain_desc desc = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
		uint32_t least = 0, most = 0;
		CHECK(crgpu_surface_get_image_count_range(device, surface, &least, &most) == CR_SUCCESS);
		// Room for a frame shown, one in flight and one acquired, where the
		// surface takes it.
		desc.buffer_count           = least < 3 && most >= 3 ? 3 : least;
		desc.max_frames_in_flight   = frames;
		crgpu_swap_chain swap_chain = NULL;
		CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
		if (!swap_chain)
			break;
		uint32_t index = crgpu_swap_chain_acquire_next_image(swap_chain);
		CHECK(index != CR_UINT32_MAX);
		const uint64_t held = ++fence_value;
		if (index != CR_UINT32_MAX)
			overlap_frame(queue, swap_chain, allocators[0], lists[0], index, src, dst, copies, fence, held);
		const bool running   = crgpu_fence_get_value(fence) < held;
		const uint64_t begun = crperf_get_monotonic_time_ns();
		index                = crgpu_swap_chain_acquire_next_image(swap_chain);
		const uint64_t took_ms = (crperf_get_monotonic_time_ns() - begun) / 1000000u;
		const bool done_after  = crgpu_fence_get_value(fence) >= held;
		CHECK(index != CR_UINT32_MAX);
		const char *seen = NULL;
		if (frames == 1) {
			// The frame one present back: done, however long present took.
			if (!done_after)
				fprintf(stderr, "crgpu_objects_test: %s: with 1 frame in flight, acquire returned before the frame before it was done\n", what);
			CHECK(done_after);
			seen = running ? "waited for the frame before" : "found the frame before done (present had waited for it)";
		} else if (running) {
			// Two back: the frame just presented may still run.
			if (done_after)
				fprintf(stderr, "crgpu_objects_test: %s: with 2 frames in flight, acquire waited %llu ms for the frame before\n", what,
				    (unsigned long long)took_ms);
			CHECK(!done_after);
			seen = "returned while the frame before still ran";
		} else {
			seen = "found the frame before done (present had waited for it): the overlap can't be seen here";
		}
		if (index != CR_UINT32_MAX)
			overlap_frame(queue, swap_chain, allocators[1], lists[1], index, NULL, NULL, 0, NULL, 0);
		crgpu_command_queue_wait_idle(queue);
		crgpu_swap_chain_destroy(swap_chain);
		printf("crgpu_objects_test: %s: with %u frame%s in flight, the acquire after a frame of about %u ms on the GPU took %llu ms and %s (card S95)\n",
		    what, (unsigned)frames, frames == 1 ? "" : "s", OVERLAP_HOLD_MS, (unsigned long long)took_ms, seen);
	}
	for (int i = 0; i < 2; ++i) {
		crgpu_command_list_destroy(lists[i]);
		crgpu_command_allocator_destroy(allocators[i]);
	}
	crgpu_buffer_destroy(dst);
	crgpu_buffer_destroy(src);
	crgpu_fence_destroy(fence);
}

// Every check of a real surface: its pairs, its present modes, its image
// counts, an _SRGB back buffer, frames, and frames in flight.
static void check_real_surface(crgpu_device device, crgpu_surface surface, const char *what) {
	check_surface_formats(device, surface, what);
	check_present_modes(device, surface, what);
	check_image_counts(device, surface, what);
	check_srgb_back_buffer(device, surface, what);
	present_frames(device, surface, what);
	check_frames_overlap(device, surface, what);
}

#if CRGPU_COMPILE_VULKAN_API && (defined(_WIN32) || defined(CRGPU_PLATFORM_XLIB))
// The window resized under a swap chain until a present returns
// CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE (card S11 d), where the platform
// gives one on Vulkan ([resize] makes the window 200 x 150). The swap chain
// is then made again at the new size and presents. [required]: Win32 gives
// one; Mesa's X11 WSI on the Fedora desktop (XWayland) reports the resize
// as VK_SUBOPTIMAL_KHR, a success, so there every present succeeds instead.
static void resize_until_out_of_date(crgpu_device device, crgpu_surface surface, void (*resize)(void *), void *window, const char *what,
    bool required) {
	crgpu_swap_chain_desc desc = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
	crgpu_swap_chain swap_chain = NULL;
	CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
	crgpu_command_allocator_desc allocator_desc;
	memset(&allocator_desc, 0, sizeof(allocator_desc));
	allocator_desc.base.type            = CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC;
	allocator_desc.type                 = CRGPU_COMMAND_LIST_TYPE_DIRECT;
	crgpu_command_allocator allocator = NULL;
	CHECK(crgpu_command_allocator_create(device, &allocator_desc, &allocator) == CR_SUCCESS);
	crgpu_command_list cmd = NULL;
	if (allocator)
		CHECK(crgpu_command_list_create(allocator, &cmd) == CR_SUCCESS);
	const crgpu_present_desc present = {.base = {CR_STRUCT_TYPE_GPU_PRESENT_DESC, NULL}};
	bool out_of_date                 = false;
	int after                        = 0;
	for (int frame = 0; swap_chain && cmd && frame < 16 && after < 2; ++frame) {
		if (frame == 2)
			resize(window);
		const uint32_t index  = crgpu_swap_chain_acquire_next_image(swap_chain);
		crgpu_image_view view = index == CR_UINT32_MAX ? NULL : crgpu_swap_chain_get_image_view(swap_chain, index);
		CR_RESULT shown       = CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE;

		if (view) {
			crgpu_swap_chain_desc created;
			memset(&created, 0, sizeof(created));
			CHECK(crgpu_swap_chain_get_desc(swap_chain, &created) == CR_SUCCESS);
			CHECK(crgpu_command_allocator_reset(allocator) == CR_SUCCESS);
			crgpu_command_list_begin(cmd);
			crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_UNDEFINED, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
			crgpu_rendering_begin_desc pass;
			memset(&pass, 0, sizeof(pass));
			pass.base.type                       = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
			pass.color_attachments[0].image_view = view;
			pass.color_attachments[0].load_op    = CRGPU_LOAD_OP_CLEAR;
			pass.color_attachments[0].store_op   = CRGPU_STORE_OP_STORE;
			pass.color_attachment_count          = 1;
			pass.width                           = created.width;
			pass.height                          = created.height;
			crgpu_command_list_begin_rendering(cmd, &pass);
			crgpu_command_list_end_rendering(cmd);
			crgpu_command_list_image_barrier_view(cmd, view, CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, CRGPU_IMAGE_LAYOUT_PRESENT_SRC);
			crgpu_command_list_end(cmd);
			CHECK(crgpu_command_queue_submit_lists_synced(desc.queue, &cmd, 1, swap_chain) == CR_SUCCESS);
			shown = crgpu_swap_chain_present(swap_chain, &present);

			CHECK(shown == CR_SUCCESS || shown == CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE);
			out_of_date = out_of_date || shown == CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE;
			after += out_of_date && shown == CR_SUCCESS;
		}
		if (shown == CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE) {
			crgpu_command_queue_wait_idle(desc.queue);
			crgpu_swap_chain_destroy(swap_chain);
			swap_chain   = NULL;
			desc.width  = 200;
			desc.height = 150;
			CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
		}
	}
	if (required || out_of_date) {
		CHECK(out_of_date);
		CHECK(after == 2);
		printf("crgpu_objects_test: %s resized: a present returned OUT_OF_DATE, and a swap chain made again presented (card S11 d)\n", what);
	} else {
		printf("crgpu_objects_test: %s resized: every present succeeded, no OUT_OF_DATE given here (card S11 d)\n", what);
	}
	crgpu_command_queue_wait_idle(desc.queue);
	crgpu_command_list_destroy(cmd);
	crgpu_command_allocator_destroy(allocator);
	crgpu_swap_chain_destroy(swap_chain);
}
#endif

#if CRGPU_COMPILE_METAL_API
// The layer's colorspace as each pair the surface reports sets it (card
// S11 c): sRGB untagged no longer; the HDR pairs with EDR, where the
// screen has it.
static void check_metal_color_spaces(crgpu_device device, crgpu_surface surface, void *layer) {
	CRGPU_SURFACE_FORMAT pairs[16];
	uint32_t count = 0;
	CHECK(crgpu_surface_get_formats(device, surface, 16, pairs, &count) == CR_SUCCESS);
	for (uint32_t i = 0; i < count && i < 16; ++i) {
		crgpu_swap_chain_desc desc  = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
		desc.format                 = pairs[i].format;
		desc.color_space            = pairs[i].color_space;
		crgpu_swap_chain swap_chain = NULL;
		CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
		const char *name = crgpu_test_metal_layer_colorspace(layer);
		switch (pairs[i].color_space) {
		case CRGPU_COLOR_SPACE_SRGB_NONLINEAR:
			CHECK(strcmp(name, "sRGB") == 0);
			CHECK(!crgpu_test_metal_layer_wants_edr(layer));
			break;
		case CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR:
			CHECK(strcmp(name, "extendedLinearSRGB") == 0);
			CHECK(crgpu_test_metal_layer_wants_edr(layer));
			break;
		case CRGPU_COLOR_SPACE_HDR10_ST2084:
			CHECK(strcmp(name, "PQ") == 0);
			CHECK(crgpu_test_metal_layer_wants_edr(layer));
			break;
		default:
			CHECK(false);
		}
		crgpu_swap_chain_destroy(swap_chain);
	}
}

// The layer's drawables and display sync as a swap chain sets them (card
// S95): one shown and the frames in flight, at most Core Animation's 3; the
// display waited for in FIFO only.
static void check_metal_layer_frames(
    crgpu_device device,
    crgpu_surface surface,
    void *layer) {
	CRGPU_PRESENT_MODES modes = 0;
	CHECK(crgpu_surface_get_present_modes(device, surface, &modes) == CR_SUCCESS);
	uint32_t made = 0;
	for (uint32_t frames = 1; frames <= 4; ++frames)
		for (CRGPU_PRESENT_MODE mode = CRGPU_PRESENT_MODE_FIFO; mode <= CRGPU_PRESENT_MODE_IMMEDIATE; ++mode) {
			if (!((modes >> mode) & 1u))
				continue;
			crgpu_swap_chain_desc desc  = real_swap_chain_desc(device, surface, CRGPU_PRESENT_SCALING_ONE_TO_ONE);
			desc.max_frames_in_flight   = frames;
			desc.present_mode           = mode;
			crgpu_swap_chain swap_chain = NULL;
			CHECK(crgpu_swap_chain_create(device, &desc, &swap_chain) == CR_SUCCESS);
			if (!swap_chain)
				continue;
			const unsigned want = frames + 1 < 3 ? frames + 1 : 3;
			const unsigned got  = crgpu_test_metal_layer_drawable_count(layer);
			if (got != want)
				fprintf(stderr, "crgpu_objects_test: %u frames in flight: %u drawables, expected %u\n", frames, got, want);
			CHECK(got == want);
			CHECK(crgpu_test_metal_layer_display_sync(layer) == (mode == CRGPU_PRESENT_MODE_FIFO));
			crgpu_swap_chain_destroy(swap_chain);
			++made;
		}
	printf("crgpu_objects_test: a CAMetalLayer's drawables min(3, frames + 1) and display sync in FIFO alone, %u swap chains (card S95)\n", made);
}
#endif

#if defined(_WIN32) && CRGPU_COMPILE_VULKAN_API
static void resize_hidden_window(void *window) {
	SetWindowPos((HWND)window, NULL, 0, 0, 200, 150, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}
#endif

#if defined(CRGPU_PLATFORM_XLIB)
typedef struct x11_window {
	Display *display;
	Window window;
} x11_window;

static void resize_x11_window(void *window) {
	x11_window *w = (x11_window *)window;
	XResizeWindow(w->display, w->window, 200, 150);
	XSync(w->display, False);
}
#endif

#if defined(CRGPU_PLATFORM_WAYLAND)
typedef struct wl_globals {
	struct wl_compositor *compositor;
} wl_globals;

static void wl_global_added(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
	(void)version;
	wl_globals *globals = (wl_globals *)data;
	if (!globals->compositor && strcmp(interface, wl_compositor_interface.name) == 0)
		globals->compositor = (struct wl_compositor *)wl_registry_bind(registry, name, &wl_compositor_interface, 1);
}

static void wl_global_removed(void *data, struct wl_registry *registry, uint32_t name) {
	(void)data;
	(void)registry;
	(void)name;
}

static const struct wl_registry_listener wl_registry_watch = {wl_global_added, wl_global_removed};
#endif

// A swap chain's frames on a real surface, where this test can make one
// without showing anything; and crgpu_surface_create_from_callback().
static void test_swap_chain_frames(crgpu_instance instance, crgpu_device device) {
	int refusals = 0;
	CHECK(crgpu_surface_create_from_callback(NULL, &refusals, callback_refuses) == NULL);
	CHECK(crgpu_surface_create_from_callback(instance, &refusals, NULL) == NULL);
	CHECK(crgpu_surface_create_from_callback(instance, &refusals, callback_refuses) == NULL);
#if CRGPU_COMPILE_VULKAN_API
	CHECK(refusals == 1); // called once, and its refusal is the call's
#else
	CHECK(refusals == 0); // not implemented: the callback is never called
#endif
#if defined(_WIN32)
	HWND window = hidden_window_create();
	CHECK(window != NULL);
	if (!window)
		return;
	crgpu_surface surface = NULL;
	CHECK(crgpu_surface_create(instance, window, NULL, &surface) == CR_SUCCESS);
	if (surface) {
		check_real_surface(device, surface, "a hidden window");
#if CRGPU_COMPILE_VULKAN_API
		resize_until_out_of_date(device, surface, resize_hidden_window, window, "a hidden window", true);
#endif
		crgpu_surface_destroy(surface);
	}
#if CRGPU_COMPILE_VULKAN_API
	callback_window w             = {window, 0, NULL};
	crgpu_surface from_callback = crgpu_surface_create_from_callback(instance, &w, callback_makes_win32_surface);
	CHECK(from_callback != NULL);
	CHECK(w.calls == 1 && w.instance_seen != NULL);
	if (from_callback) {
		present_frames(device, from_callback, "a surface the callback made");
		crgpu_surface_destroy(from_callback);
	}
#endif
	hidden_window_destroy(window);
#elif CRGPU_COMPILE_METAL_API
	void *layer             = crgpu_test_metal_layer_create(false);
	crgpu_surface surface = NULL;
	CHECK(crgpu_surface_create(instance, layer, NULL, &surface) == CR_SUCCESS);
	if (surface) {
		check_real_surface(device, surface, "a CAMetalLayer");
		check_metal_color_spaces(device, surface, layer);
		check_metal_layer_frames(device, surface, layer);
		crgpu_surface_destroy(surface);
	}
	crgpu_test_metal_layer_destroy(layer);
#elif defined(CRGPU_PLATFORM_XLIB)
	// An X11 window never mapped is never shown, and is a surface Vulkan
	// presents to: the hidden window's counterpart, where a display is.
	Display *display = XOpenDisplay(NULL);
	if (!display) {
		printf("crgpu_objects_test: no X display here, no swap chain frames\n");
		return;
	}
	Window window = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 64, 64, 0, 0, 0);
	XFlush(display);
	crgpu_surface surface = NULL;
	CHECK(crgpu_surface_create(instance, (void *)(uintptr_t)window, display, &surface) == CR_SUCCESS);
	if (surface) {
		check_real_surface(device, surface, "an X11 window never mapped");
		x11_window w = {display, window};
		resize_until_out_of_date(device, surface, resize_x11_window, &w, "an X11 window never mapped", false);
		crgpu_surface_destroy(surface);
	}
	XDestroyWindow(display, window);
	XCloseDisplay(display);
#elif defined(CRGPU_PLATFORM_WAYLAND)
	// A wl_surface with no role is never shown, and is a surface Vulkan
	// presents to: the hidden window's counterpart, where a display is.
	wl_globals globals;
	memset(&globals, 0, sizeof(globals));
	struct wl_display *display = wl_display_connect(NULL);
	if (!display) {
		printf("crgpu_objects_test: no Wayland display here, no swap chain frames\n");
		return;
	}
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &wl_registry_watch, &globals);
	wl_display_roundtrip(display);
	struct wl_surface *window = globals.compositor ? wl_compositor_create_surface(globals.compositor) : NULL;
	CHECK(window != NULL);
	if (window) {
		crgpu_surface surface = NULL;
		CHECK(crgpu_surface_create(instance, window, display, &surface) == CR_SUCCESS);
		if (surface) {
			check_real_surface(device, surface, "a Wayland surface with no role");
			crgpu_surface_destroy(surface);
		}
		wl_surface_destroy(window);
	}
	if (globals.compositor)
		wl_compositor_destroy(globals.compositor);
	wl_registry_destroy(registry);
	wl_display_disconnect(display);
#else
	(void)device;
	printf("crgpu_objects_test: no surface without a display here, no swap chain frames\n");
#endif
}

static void test_queries(crgpu_instance instance) {
	CHECK(crgpu_instance_get_native_gpu_api(NULL) == CRGPU_NATIVE_API_NONE);
#if CRGPU_COMPILE_VULKAN_API
	CHECK(crgpu_instance_get_native_gpu_api(instance) == CRGPU_NATIVE_API_VULKAN);
#elif CRGPU_COMPILE_D3D12_API
	CHECK(crgpu_instance_get_native_gpu_api(instance) == CRGPU_NATIVE_API_D3D12);
#elif CRGPU_COMPILE_METAL_API
	CHECK(crgpu_instance_get_native_gpu_api(instance) == CRGPU_NATIVE_API_METAL);
#endif
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_UNKNOWN) == 0);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_R8G8B8A8_UNORM) == 32);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_B8G8R8A8_UNORM) == 32);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_R32G32_FLOAT) == 64);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_R32G32B32A32_FLOAT) == 128);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_R16_UINT) == 16);
	CHECK(crgpu_format_get_bit_count(CRGPU_FORMAT_D32_FLOAT) == 32);
}

int main(int argc, char **argv) {
	uint32_t adapter_index = 0;
	bool provoke             = false;
	bool provoke_samples     = false;
	uint32_t provoke_unset   = 0; // VS_NO_VIEWPORT or VS_NO_SCISSOR, 0 for neither
	bool provoke_old_layout  = false;
	bool provoke_unordered   = false;
	bool provoke_no_clear    = false;
	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--adapter") == 0 && i + 1 < argc) {
			adapter_index = (uint32_t)strtoul(argv[++i], NULL, 10);
		} else if (strcmp(argv[i], "--provoke-depth-write-in-read-only-pass") == 0) {
			// For tests/run_validated.sh alone: see the function.
			provoke = true;
		} else if (strcmp(argv[i], "--provoke-sample-count-mismatch") == 0) {
			// For tests/run_validated.sh alone: see the function.
			provoke_samples = true;
		} else if (strcmp(argv[i], "--provoke-viewport-unset") == 0) {
			// For tests/run_validated.sh alone: see the function.
			provoke_unset = VS_NO_VIEWPORT;
		} else if (strcmp(argv[i], "--provoke-scissor-unset") == 0) {
			// For tests/run_validated.sh alone: see the function.
			provoke_unset = VS_NO_SCISSOR;
		} else if (strcmp(argv[i], "--provoke-wrong-old-layout") == 0) {
			// For tests/run_validated.sh alone: see the function.
			provoke_old_layout = true;
		} else if (strcmp(argv[i], "--provoke-unordered-copies") == 0) {
			// For tests/run_validated.sh alone: see the function.
			provoke_unordered = true;
		} else if (strcmp(argv[i], "--provoke-clear-without-value") == 0) {
			provoke_no_clear = true;
		} else if (strcmp(argv[i], "--without-transfer-order") == 0) {
			// By hand, under synchronization validation (card S109).
			transfer_unordered = true;
		} else {
			fprintf(stderr, "usage: crgpu_objects_test [--adapter N] [--provoke-depth-write-in-read-only-pass] [--provoke-sample-count-mismatch]\n"
			                "       [--provoke-viewport-unset] [--provoke-scissor-unset] [--provoke-wrong-old-layout]\n"
			                "       [--provoke-unordered-copies] [--provoke-clear-without-value] [--without-transfer-order]\n");
			return 2;
		}
	}
	test_format_from_string();
	test_texel_blocks();
	test_const_arrays();

	crtest_allocator tracker;
	CR_ALLOCATOR allocator = crtest_allocator_make(&tracker);
	crgpu_instance_desc instance_desc;
	memset(&instance_desc, 0, sizeof(instance_desc));
	instance_desc.base.type        = CR_STRUCT_TYPE_GPU_INSTANCE_DESC;
	instance_desc.allocator        = &allocator;
	instance_desc.application_name = "crgpu_objects_test";
	instance_desc.engine_name      = "crgpu_objects_test";
	crgpu_instance instance      = NULL;
	if (crgpu_instance_create(&instance_desc, &instance) != CR_SUCCESS) {
		fprintf(stderr, "crgpu_objects_test: no instance\n");
		return 1;
	}
	const crgpu_adapter *adapters = NULL;
	uint32_t adapter_count          = 0;
	crgpu_adapter_enumerate(instance, &adapters, &adapter_count);
	if (adapter_count == 0) {
		printf("crgpu_objects_test: no adapter, skipped\n");
		crgpu_instance_destroy(instance);
		return SKIPPED;
	}
	if (adapter_index >= adapter_count) {
		fprintf(stderr, "crgpu_objects_test: no adapter %u (%u listed)\n", adapter_index, adapter_count);
		crgpu_instance_destroy(instance);
		return 2;
	}
	const crgpu_adapter adapter = adapters[adapter_index];
	test_queries(instance);

	crgpu_device_desc device_desc;
	memset(&device_desc, 0, sizeof(device_desc));
	device_desc.base.type          = CR_STRUCT_TYPE_GPU_DEVICE_DESC;
	device_desc.direct_queue_count = 1;
	device_desc.max_descriptors    = 16;
	device_desc.max_samplers       = 4;
	device_desc.debug_name         = "crgpu_objects_test";
	crgpu_device device          = NULL;
	CRGPU_ADAPTER_PROPERTIES properties;
	memset(&properties, 0, sizeof(properties));
	properties.base.type = CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES;
	CHECK(crgpu_adapter_get_properties(adapter, &properties) == CR_SUCCESS);
	printf("crgpu_objects_test: adapter %u: %s\n", adapter_index, properties.description);
	// Exactly one format, the backend's own.
	test_shader_format = crgpu_test_shader_format(properties.shader_formats);
	CHECK(test_shader_format != CRGPU_SHADER_FORMAT_NONE);
	CHECK(properties.shader_formats == (1u << test_shader_format));
	if (provoke_samples) {
		const int code = provoke_sample_count_mismatch(adapter);
		crgpu_instance_destroy(instance);
		return code;
	}
	if (provoke_unset) {
		const int code = provoke_viewport_scissor_unset(adapter, provoke_unset);
		crgpu_instance_destroy(instance);
		return code;
	}
	if (provoke_old_layout) {
		const int code = provoke_wrong_old_layout(adapter);
		crgpu_instance_destroy(instance);
		return code;
	}
	if (provoke_unordered) {
		const int code = provoke_unordered_copies(adapter);
		crgpu_instance_destroy(instance);
		return code;
	}
	if (provoke_no_clear) {
		const int code = provoke_clear_without_value(adapter);
		crgpu_instance_destroy(instance);
		return code;
	}
	if (provoke) {
		const int code = provoke_depth_write_in_read_only_pass(adapter);
		crgpu_instance_destroy(instance);
		return code;
	}

	CHECK(crgpu_device_create(adapter, &device_desc, &device) == CR_SUCCESS);
	if (device) {
		test_shader_module_checks(device);
		test_geometry_tessellation_refusals(device, properties.supported_features);
		test_fence_signal(device);
		test_buffer_and_view(device);
		test_heap_desc(device);
		test_image_size_limits(device, &properties);
		test_block_images_without_bits(device);
		test_block_format_pipelines(device);
		test_descriptor_pool_reset(device);
		test_present_scaling_without_present(device);
#if CRGPU_EXT_RAY_QUERY
		test_ray_query_without_feature(device);
#endif
		crgpu_device_destroy(device);
	}

	test_quarantine(adapter, &tracker);
	test_pipeline_barrier_out_of_memory(adapter, &tracker);
	test_drawing(adapter, properties.supported_features);
	test_block_formats(adapter, properties.supported_features, &properties);
	test_dual_source(adapter, properties.supported_features);
	test_depth_only(adapter, properties.supported_features);
	test_task_shaders(adapter, properties.supported_features);
	test_immutable_samplers(adapter);
#if CRGPU_COMPILE_METAL_API
	test_metal_sampler_release(adapter);
#endif
	test_bind_ranges(adapter);
	test_format_capabilities(adapter, properties.supported_features);
	test_copy_rows(adapter, properties.supported_features);
	test_dispatch_indirect(adapter);
	test_draw_dispatch_checks(adapter, properties.supported_features);
	test_barrier_old_layout(adapter);
	test_transfer_order(adapter);
	test_clear_value(adapter, true);
	test_fence_waits(adapter);
	test_queue_kinds(adapter);
#if CRGPU_COMPILE_METAL_API && _DEBUG
	test_lost_device(adapter);
#else
	printf("crgpu_objects_test: a lost device not run: only the Metal backend's Debug build has a seam to lose one (card S85)\n");
#endif
#if CRGPU_EXT_RAY_QUERY
	test_ray_queries(adapter, properties.supported_features);
#endif
	if (properties.supported_features & CRGPU_FEATURE_PRESENT) {
		device_desc.required_features = CRGPU_FEATURE_PRESENT;
		device_desc.debug_name        = "crgpu_objects_test present";
		crgpu_device present_device = NULL;
		CHECK(crgpu_device_create(adapter, &device_desc, &present_device) == CR_SUCCESS);
		if (present_device) {
			test_present_scaling_checks(present_device);
#if CRGPU_COMPILE_METAL_API
			test_present_scaling_metal(instance, present_device);
#endif
			test_swap_chain_frames(instance, present_device);
			crgpu_device_destroy(present_device);
		}
	} else {
		printf("crgpu_objects_test: the adapter can't present, present scaling checks and swap chain frames skipped\n");
	}
	crgpu_instance_destroy(instance);
	CHECK(crtest_allocator_clean(&tracker));

	if (failures) {
		fprintf(stderr, "crgpu_objects_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("crgpu_objects_test: all passed\n");
	return 0;
}
