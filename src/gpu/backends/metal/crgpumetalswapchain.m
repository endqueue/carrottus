//
// Carrottus GPU Metal backend - swap chain (CAMetalLayer/drawables).
// crgpu_surface_create takes a CAMetalLayer already attached to the
// platform view by the caller (see crgpu_sdl3.h's Metal branch) and
// stores it directly - it does not create or attach one itself.
// crgpu_surface_create_from_callback stays unimplemented: it is a Vulkan-
// only interop escape hatch (VkInstance-typed callback) Metal has no
// equivalent for. The swap chain itself is implemented and verified against
// real Apple hardware.
//

#if CRGPU_COMPILE_METAL_API

#include "crgpu.h"
#include "crcore.h"
#include "crgpumetal.h"
#include <Metal/Metal.h>
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#include <AppKit/AppKit.h>
#else
#include <UIKit/UIKit.h>
#endif
#include "../../../crstructbase.h"

// How far past SDR white the screen [layer] is on can show (EDR): above 1
// on an HDR screen. The window's screen where the layer is a view's on
// macOS, else the main screen; read when asked, since it is the display's.
static CGFloat crgpumetal___edr_headroom(CAMetalLayer *layer) {
#if TARGET_OS_OSX
	NSScreen *screen = nil;
	id delegate      = layer.delegate;
	if ([delegate isKindOfClass:[NSView class]])
		screen = ((NSView *)delegate).window.screen;
	if (!screen)
		screen = [NSScreen mainScreen];
	return screen ? screen.maximumPotentialExtendedDynamicRangeColorComponentValue : 1.0;
#else
	UIScreen *screen = nil;
	id delegate      = layer.delegate;
	if ([delegate isKindOfClass:[UIView class]])
		screen = ((UIView *)delegate).window.windowScene.screen;
	// A layer in no window has no screen of its own: the main screen, as on
	// macOS. UIKit deprecated mainScreen in iOS 26 for the view's screen,
	// read first above, and offers nothing in its place without a view.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (!screen)
		screen = UIScreen.mainScreen;
#pragma clang diagnostic pop
	return screen ? screen.potentialEDRHeadroom : 1.0;
#endif
}

// The most pairs crgpumetal___surface_formats writes.
#define CRGPUMETAL___MAX_SURFACE_FORMATS 6

// The pairs a CAMetalLayer takes (crgpu.h, crgpu_surface_get_formats):
// three with SRGB_NONLINEAR, and the HDR three where the screen's EDR
// headroom is above 1. Writes [out] and returns the count.
static uint32_t crgpumetal___surface_formats(CAMetalLayer *layer, CRGPU_SURFACE_FORMAT *out) {
	uint32_t count = 0;
	out[count++]   = (CRGPU_SURFACE_FORMAT){CRGPU_FORMAT_B8G8R8A8_UNORM, CRGPU_COLOR_SPACE_SRGB_NONLINEAR};
	out[count++]   = (CRGPU_SURFACE_FORMAT){CRGPU_FORMAT_B8G8R8A8_UNORM_SRGB, CRGPU_COLOR_SPACE_SRGB_NONLINEAR};
	out[count++]   = (CRGPU_SURFACE_FORMAT){CRGPU_FORMAT_R16G16B16A16_FLOAT, CRGPU_COLOR_SPACE_SRGB_NONLINEAR};
	if (crgpumetal___edr_headroom(layer) > 1.0) {
		out[count++] = (CRGPU_SURFACE_FORMAT){CRGPU_FORMAT_R16G16B16A16_FLOAT, CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR};
		out[count++] = (CRGPU_SURFACE_FORMAT){CRGPU_FORMAT_R10G10B10A2_UNORM, CRGPU_COLOR_SPACE_HDR10_ST2084};
		out[count++] = (CRGPU_SURFACE_FORMAT){CRGPU_FORMAT_R16G16B16A16_FLOAT, CRGPU_COLOR_SPACE_HDR10_ST2084};
	}
	return count;
}

// The present modes a CAMetalLayer takes (crgpu.h,
// crgpu_surface_get_present_modes): FIFO, and IMMEDIATE where the layer
// has displaySyncEnabled (macOS). No MAILBOX.
static CRGPU_PRESENT_MODES crgpumetal___present_modes(void) {
#if TARGET_OS_OSX
	return CRGPU_PRESENT_MODES_FIFO | CRGPU_PRESENT_MODES_IMMEDIATE;
#else
	return CRGPU_PRESENT_MODES_FIFO;
#endif
}

// The back buffer counts a CAMetalLayer takes (crgpu.h,
// crgpu_surface_get_image_count_range): one drawable addressed at a time.
#define CRGPUMETAL___MIN_BUFFERS 1u
#define CRGPUMETAL___MAX_BUFFERS 1u

// The most drawables Core Animation lets a layer hold
// (CAMetalLayer.maximumDrawableCount: 2 or 3).
#define CRGPUMETAL___MAX_DRAWABLES 3u

// The layer's colorspace for [space], which has passed the desc's checks; a
// new reference the caller releases.
static CGColorSpaceRef crgpumetal___color_space(CRGPU_COLOR_SPACE space) {
	switch (space) {
	case CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR:
		return CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
	case CRGPU_COLOR_SPACE_HDR10_ST2084:
		return CGColorSpaceCreateWithName(kCGColorSpaceITUR_2100_PQ);
	case CRGPU_COLOR_SPACE_SRGB_NONLINEAR:
	default:
		return CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	}
}

// The layer's contentsGravity for [scaling], which has passed
// crgpu___internal_check_swap_chain_desc. Core Animation names the
// vertical gravities by the layer's own y axis: where its contents are
// flipped (an iOS layer, or one in a flipped view), kCAGravityBottomLeft is
// the top-left corner on screen. Read once, here: a layer moved later into
// a hierarchy that flips it keeps the gravity set now.
static CALayerContentsGravity crgpumetal___contents_gravity(CAMetalLayer *layer, CRGPU_PRESENT_SCALING scaling) {
	switch (scaling) {
	case CRGPU_PRESENT_SCALING_ONE_TO_ONE:
		return [layer contentsAreFlipped] ? kCAGravityBottomLeft : kCAGravityTopLeft;
	case CRGPU_PRESENT_SCALING_ASPECT_FIT:
		return kCAGravityResizeAspect;
	case CRGPU_PRESENT_SCALING_STRETCH:
	default:
		return kCAGravityResize;
	}
}

static void crgpumetal___internal_destroy_swap_chain(crgpu_swap_chain_metal *swap_chain_metal) {
	if (!swap_chain_metal)
		return;
	// Everything below was made through the swap chain's allocator.
	const CR_ALLOCATOR allocator = swap_chain_metal->head.allocator;
	// A destroyed swap chain's fence, images and views go to its
	// device's quarantine with it (crstale.h); NULL on a create's failure
	// path, which frees them at once.
	CR_QUARANTINE_KEEP(quarantine, swap_chain_metal);
	if (swap_chain_metal->_current_drawable) {
		[swap_chain_metal->_current_drawable release];
	}
	if (swap_chain_metal->_in_flight_fence) {
		CR_KILL(swap_chain_metal->_in_flight_fence);
		if (swap_chain_metal->_in_flight_fence->_shared_event_mtl) {
			[swap_chain_metal->_in_flight_fence->_shared_event_mtl release];
		}
		cr_string_free(&allocator, swap_chain_metal->_in_flight_fence->head.debug_name);
		CR_RETIRE(quarantine, &allocator, crgpu_fence_metal, swap_chain_metal->_in_flight_fence);
	}
	if (swap_chain_metal->_back_buffer_images) {
		CR_KILL(swap_chain_metal->_back_buffer_images);
		cr_string_free(&allocator, swap_chain_metal->_back_buffer_images->head.debug_name);
	}
	if (swap_chain_metal->_back_buffer_image_views) {
		CR_KILL(swap_chain_metal->_back_buffer_image_views);
		cr_string_free(&allocator, swap_chain_metal->_back_buffer_image_views->head.debug_name);
	}
	CR_RETIRE_ARRAY(
	    quarantine, &allocator, crgpu_image_metal, swap_chain_metal->_back_buffer_images, swap_chain_metal->_desc.buffer_count);
	CR_RETIRE_ARRAY(
	    quarantine, &allocator, crgpu_image_view_metal, swap_chain_metal->_back_buffer_image_views,
	    swap_chain_metal->_desc.buffer_count);
	cr_string_free(&allocator, swap_chain_metal->head.debug_name);
	CR_RETIRE(quarantine, &allocator, crgpu_swap_chain_metal, swap_chain_metal);
}

CR_RESULT crgpu_surface_create(
    crgpu_instance instance,
    void *window_handle,
    void *display_handle,
    crgpu_surface *out_surface) {
	if (!instance)
		return CR_RESULT_GPU_INVALID_INSTANCE;
	if (CR_STALE(instance, "crgpu_surface_create", "instance"))
		return CR_RESULT_GPU_INVALID_INSTANCE;
	if (!window_handle)
		return CR_RESULT_GPU_INVALID_WINDOW_HANDLE;
	if (!out_surface)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;

	CR_RESULT sr = CR_SUCCESS;

	crgpu_surface_metal *surface_metal = CR_NEW_ZEROED(&instance->head.allocator, crgpu_surface_metal);
	if (!surface_metal) {
		sr = CR_RESULT_GENERAL_FAILURE;
		goto failedattempt;
	}
	surface_metal->head.allocator   = instance->head.allocator;
	CR_BIRTH_IN(surface_metal, &instance->_quarantine);
	surface_metal->_parent_instance = (crgpu_instance_metal *)instance;
	surface_metal->_window_handle   = window_handle;
	surface_metal->_display_handle  = display_handle;

	// window_handle is the CAMetalLayer itself (display_handle is unused on
	// Apple platforms) - crgpu_sdl3.h's Metal branch gets one from SDL via
	// SDL_Metal_GetLayer() and passes it straight through.
	surface_metal->_metal_layer = (CAMetalLayer *)window_handle;

	*out_surface = (crgpu_surface)surface_metal;

	return sr;

failedattempt:
	CR_DELETE(&instance->head.allocator, crgpu_surface_metal, surface_metal);
	return sr;
}

void crgpu_surface_destroy(crgpu_surface surface) {
	crgpu_surface_metal *surface_metal = (crgpu_surface_metal *)surface;
	if (surface_metal) {
		if (CR_STALE(surface, "crgpu_surface_destroy", "surface"))
			return;
		CR_KILL(surface);
		const CR_ALLOCATOR allocator = surface_metal->head.allocator;
		cr_string_free(&allocator, surface_metal->head.debug_name);
		CR_RETIRE(CR_QUARANTINE_OF(surface_metal), &allocator, crgpu_surface_metal, surface_metal);
	}
}

crgpu_surface crgpu_surface_create_from_callback(
    crgpu_instance instance,
    void *user_data,
    crgpu_surface_create_fn create_fn) {
	if (!instance || !create_fn)
		return NULL;
	if (CR_STALE(instance, "crgpu_surface_create_from_callback", "instance"))
		return NULL;

	// METAL API CODE
	// This callback shape (create_fn receiving a VkInstance-typed void*) is a
	// Vulkan interop escape hatch - Metal has no equivalent instance object to
	// hand back (see crgpu_metal_natives.h), so this stays unimplemented on
	// this backend rather than fabricating an unused parameter.

	return NULL;
}

CR_RESULT crgpu_surface_get_present_scalings(
    crgpu_device device,
    crgpu_surface surface,
    uint32_t *out_scalings) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_present_scalings", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_present_scalings(device->_features, surface, out_scalings);
	if (sr != CR_SUCCESS)
		return sr;
	// contentsGravity has all three on every CAMetalLayer.
	*out_scalings = CRGPU_PRESENT_SCALING_ONE_TO_ONE | CRGPU_PRESENT_SCALING_STRETCH | CRGPU_PRESENT_SCALING_ASPECT_FIT;
	return CR_SUCCESS;
}

CR_RESULT crgpu_surface_get_present_modes(
    crgpu_device device,
    crgpu_surface surface,
    CRGPU_PRESENT_MODES *out_modes) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_present_modes", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_present_modes(device->_features, surface, out_modes);
	if (sr != CR_SUCCESS)
		return sr;
	*out_modes = crgpumetal___present_modes();
	return CR_SUCCESS;
}

CR_RESULT crgpu_surface_get_image_count_range(
    crgpu_device device,
    crgpu_surface surface,
    uint32_t *out_min,
    uint32_t *out_max) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_image_count_range", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_image_count_range(device->_features, surface, out_min, out_max);
	if (sr != CR_SUCCESS)
		return sr;
	*out_min = CRGPUMETAL___MIN_BUFFERS;
	*out_max = CRGPUMETAL___MAX_BUFFERS;
	return CR_SUCCESS;
}

CR_RESULT crgpu_surface_get_formats(
    crgpu_device device,
    crgpu_surface surface,
    uint32_t capacity,
    CRGPU_SURFACE_FORMAT *out_formats,
    uint32_t *out_count) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_formats", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_formats(device->_features, surface, capacity, out_formats, out_count);
	if (sr != CR_SUCCESS)
		return sr;
	CAMetalLayer *layer = ((crgpu_surface_metal *)surface)->_metal_layer;
	if (!layer)
		return CR_RESULT_GPU_INVALID_SURFACE;
	CRGPU_SURFACE_FORMAT pairs[CRGPUMETAL___MAX_SURFACE_FORMATS];
	uint32_t count = 0;
	@autoreleasepool {
		count = crgpumetal___surface_formats(layer, pairs);
	}
	crgpu___internal_write_surface_formats(pairs, count, capacity, out_formats, out_count);
	return CR_SUCCESS;
}

CR_RESULT crgpu_swap_chain_create(
    crgpu_device device,
    const crgpu_swap_chain_desc *desc,
    crgpu_swap_chain *out_swap_chain) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_swap_chain_create", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT desc_sr = crgpu___internal_check_swap_chain_desc(device->_features, desc, out_swap_chain);
	if (desc_sr != CR_SUCCESS)
		return desc_sr;
	crgpu_surface_metal *surface_metal = (crgpu_surface_metal *)desc->surface;
	if (!surface_metal->_metal_layer)
		return CR_RESULT_GPU_INVALID_SURFACE;
	// Every layer takes all three (crgpu_surface_get_present_scalings), so
	// none is refused with CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED here.

	// The pair, as crgpu_surface_get_formats reports the layer's (card
	// S11 c): taken exactly or refused.
	{
		CRGPU_SURFACE_FORMAT pairs[CRGPUMETAL___MAX_SURFACE_FORMATS];
		uint32_t count = 0;
		@autoreleasepool {
			count = crgpumetal___surface_formats(surface_metal->_metal_layer, pairs);
		}
		if (!crgpu___internal_surface_formats_have(pairs, count, desc->format, desc->color_space))
			return CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED;
	}
	// The mode as the layer takes it (card S95): no MAILBOX, and IMMEDIATE
	// on macOS only.
	if (!((crgpumetal___present_modes() >> desc->present_mode) & 1u))
		return CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED;
	// Metal has no stable, enumerable N-image array the way Vulkan/D3D12
	// do - CAMetalLayer hands out one drawable at a time from an internal
	// pool, so there is exactly one addressable image at any moment
	// (crgpu_surface_get_image_count_range).
	{
		const CR_RESULT count_sr =
		    crgpu___internal_check_swap_chain_image_count(desc->buffer_count, CRGPUMETAL___MIN_BUFFERS, CRGPUMETAL___MAX_BUFFERS);
		if (count_sr != CR_SUCCESS)
			return count_sr;
	}
	const crgpumetal_format_info *format_info = crgpumetal___format_info(desc->format);
	MTLPixelFormat pixel_format               = format_info->pixel;

	CR_RESULT sr = CR_SUCCESS;

	crgpu_swap_chain_metal *swap_chain_metal = CR_NEW_ZEROED(&device->head.allocator, crgpu_swap_chain_metal);
	if (!swap_chain_metal) {
		sr = CR_RESULT_GENERAL_FAILURE;
		goto failedattempt;
	}
	swap_chain_metal->head.allocator    = device->head.allocator;
	CR_BIRTH_IN(swap_chain_metal, &device->_quarantine);
	swap_chain_metal->_parent_device    = (crgpu_device_metal *)device;
	swap_chain_metal->_desc             = *desc;
	swap_chain_metal->_metal_layer      = surface_metal->_metal_layer;
	swap_chain_metal->_present_queue    = (crgpu_command_queue_metal *)desc->queue;

	swap_chain_metal->_metal_layer.device          = swap_chain_metal->_parent_device->_device_mtl;
	swap_chain_metal->_metal_layer.pixelFormat     = pixel_format;
	swap_chain_metal->_metal_layer.drawableSize    = CGSizeMake(desc->width, desc->height);
	// framebufferOnly drawables can only be rendered into; any other usage
	// (blit source/destination, sampling, storage) needs it off.
	swap_chain_metal->_metal_layer.framebufferOnly = desc->usage == 0 ? YES : NO;
	// The frames in flight (card S95, Q5 a): one drawable shown, the rest in
	// flight, from the caller's number, at most Core Animation's 3.
	{
		const uint32_t drawables = desc->max_frames_in_flight + 1u;
		swap_chain_metal->_metal_layer.maximumDrawableCount =
		    drawables < CRGPUMETAL___MAX_DRAWABLES ? drawables : CRGPUMETAL___MAX_DRAWABLES;
	}
#if TARGET_OS_OSX
	// FIFO waits for the display; IMMEDIATE shows a drawable at once and may
	// tear (card S95). iOS has FIFO only, and no such property.
	swap_chain_metal->_metal_layer.displaySyncEnabled = desc->present_mode == CRGPU_PRESENT_MODE_FIFO ? YES : NO;
#endif
	// How a drawable of another size than the layer's bounds is shown. No
	// magnificationFilter: no filter is promised on any backend.
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	swap_chain_metal->_metal_layer.contentsGravity =
	    crgpumetal___contents_gravity(swap_chain_metal->_metal_layer, desc->present_scaling);
	// The colour space, tagged (card S11 c): no colour matching before, so
	// sRGB content showed over-saturated on a P3 display. EDR for the two
	// past SDR.
	{
		CGColorSpaceRef color_space = crgpumetal___color_space(desc->color_space);
		swap_chain_metal->_metal_layer.colorspace = color_space;
		CGColorSpaceRelease(color_space);
		swap_chain_metal->_metal_layer.wantsExtendedDynamicRangeContent =
		    desc->color_space == CRGPU_COLOR_SPACE_SRGB_NONLINEAR ? NO : YES;
	}
	[CATransaction commit];

	// _desc.buffer_count (1) long each, the count they are freed with.
	swap_chain_metal->_back_buffer_images =
	    CR_NEW_ARRAY_ZEROED(&swap_chain_metal->head.allocator, crgpu_image_metal, swap_chain_metal->_desc.buffer_count);
	swap_chain_metal->_back_buffer_image_views = CR_NEW_ARRAY_ZEROED(
	    &swap_chain_metal->head.allocator, crgpu_image_view_metal, swap_chain_metal->_desc.buffer_count);
	if (!swap_chain_metal->_back_buffer_images || !swap_chain_metal->_back_buffer_image_views) {
		sr = CR_RESULT_GENERAL_FAILURE;
		goto failedattempt;
	}
	swap_chain_metal->_back_buffer_images[0].head.allocator      = swap_chain_metal->head.allocator;
	CR_BIRTH(&swap_chain_metal->_back_buffer_images[0]);
	swap_chain_metal->_back_buffer_image_views[0].head.allocator = swap_chain_metal->head.allocator;
	CR_BIRTH(&swap_chain_metal->_back_buffer_image_views[0]);
	swap_chain_metal->_back_buffer_images[0]._parent_device      = swap_chain_metal->_parent_device;
	swap_chain_metal->_back_buffer_images[0]._desc.usage          = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | desc->usage;
	swap_chain_metal->_back_buffer_images[0]._sample_count        = 1;
	swap_chain_metal->_back_buffer_images[0]._desc.format          = desc->format;
	swap_chain_metal->_back_buffer_images[0]._desc.width           = desc->width;
	swap_chain_metal->_back_buffer_images[0]._desc.height          = desc->height;
	swap_chain_metal->_back_buffer_images[0]._desc.array_layers    = 1;
	swap_chain_metal->_back_buffer_images[0]._desc.mip_levels      = 1;
	swap_chain_metal->_back_buffer_image_views[0]._parent_image   = &swap_chain_metal->_back_buffer_images[0];
	swap_chain_metal->_back_buffer_image_views[0]._parent_device  = swap_chain_metal->_parent_device;
	// What crgpu_image_view_get_desc reports for the back buffer's view -
	// the same as the D3D12 backend's, so a caller can get from the view to
	// the image it copies into.
	swap_chain_metal->_back_buffer_image_views[0]._desc.type         = CRGPU_IMAGE_VIEW_TYPE_2D;
	swap_chain_metal->_back_buffer_image_views[0]._desc.parent_image = (crgpu_image)&swap_chain_metal->_back_buffer_images[0];

	// in_flight: signaled by each submission made with the swap chain
	// (crgpumetalcommand.m); crgpu_swap_chain_present itself consumes
	// nothing - see crgpu_swap_chain_metal's struct comment.
	swap_chain_metal->_in_flight_fence = CR_NEW_ZEROED(&swap_chain_metal->head.allocator, crgpu_fence_metal);
	if (!swap_chain_metal->_in_flight_fence) {
		sr = CR_RESULT_GENERAL_FAILURE;
		goto failedattempt;
	}
	swap_chain_metal->_in_flight_fence->head.allocator = swap_chain_metal->head.allocator;
	CR_BIRTH(swap_chain_metal->_in_flight_fence);
	swap_chain_metal->_in_flight_fence->_parent_device = swap_chain_metal->_parent_device;
	swap_chain_metal->_in_flight_fence->_shared_event_mtl =
	    [swap_chain_metal->_parent_device->_device_mtl newSharedEvent];
	if (!swap_chain_metal->_in_flight_fence->_shared_event_mtl) {
		sr = CR_RESULT_API_SPECIFIC_FAILURE;
		goto failedattempt;
	}

	CRGPU___LIVE_ADD(&swap_chain_metal->_parent_device->_live, CRGPU___OBJECT_SWAP_CHAIN);
	*out_swap_chain = (crgpu_swap_chain)swap_chain_metal;

	return sr;

failedattempt:
	crgpumetal___internal_destroy_swap_chain(swap_chain_metal);
	return sr;
}

void crgpu_swap_chain_destroy(crgpu_swap_chain swap_chain) {
	if (!swap_chain)
		return;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_destroy", "swap_chain"))
		return;
	CRGPU___LIVE_REMOVE(&((crgpu_swap_chain_metal *)swap_chain)->_parent_device->_live, CRGPU___OBJECT_SWAP_CHAIN);
	CR_KILL(swap_chain);
	crgpumetal___internal_destroy_swap_chain((crgpu_swap_chain_metal *)swap_chain);
}

CR_RESULT crgpu_swap_chain_get_desc(
    crgpu_swap_chain swap_chain,
    crgpu_swap_chain_desc *out_desc) {
	crgpu_swap_chain_metal *swap_chain_metal = (crgpu_swap_chain_metal *)swap_chain;
	if (!swap_chain_metal)
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_get_desc", "swap_chain"))
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (!out_desc)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_desc = swap_chain_metal->_desc;
	out_desc->base = cr_struct_base(CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC);
	return CR_SUCCESS;
}

uint32_t crgpu_swap_chain_acquire_next_image(crgpu_swap_chain swap_chain) {
	crgpu_swap_chain_metal *swap_chain_metal = (crgpu_swap_chain_metal *)swap_chain;
	if (!swap_chain_metal)
		return CR_UINT32_MAX;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_acquire_next_image", "swap_chain"))
		return CR_UINT32_MAX;

	// The submission max_frames_in_flight presents back: the value of the
	// slot this frame reuses, waited for on the CPU (card S95). 0 is
	// nothing yet.
	const uint64_t pending = swap_chain_metal->_slot_values[swap_chain_metal->_current_frame];
	if (pending != 0 &&
	    ![swap_chain_metal->_in_flight_fence->_shared_event_mtl waitUntilSignaledValue:pending timeoutMS:CR_UINT64_MAX])
		return CR_UINT32_MAX;

	// Blocks until a drawable is genuinely available, so a submission needs
	// no image-available wait on this backend.
	id<CAMetalDrawable> drawable = [swap_chain_metal->_metal_layer nextDrawable];
	if (!drawable)
		return 0;

	// -nextDrawable returns an autoreleased object (unlike -newCommandQueue/
	// -newEvent elsewhere in this backend) - retain it to hold it past
	// acquire, and drop whatever the previous frame was holding.
	if (swap_chain_metal->_current_drawable) {
		[swap_chain_metal->_current_drawable release];
	}
	swap_chain_metal->_current_drawable = [drawable retain];

	id<MTLTexture> texture                                       = drawable.texture;
	swap_chain_metal->_back_buffer_images[0]._texture_mtl         = texture;
	swap_chain_metal->_back_buffer_image_views[0]._texture_view_mtl = texture;

	// The size this drawable really is, which crgpu_swap_chain_get_desc
	// reports (as on Vulkan, where the surface can dictate it): the layer
	// sizes its drawables to its bounds when those change, which can be
	// before the caller has recreated the swap chain at the new size.
	swap_chain_metal->_desc.width                         = (uint32_t)texture.width;
	swap_chain_metal->_desc.height                        = (uint32_t)texture.height;
	swap_chain_metal->_back_buffer_images[0]._desc.width  = (uint32_t)texture.width;
	swap_chain_metal->_back_buffer_images[0]._desc.height = (uint32_t)texture.height;

	// Always 0: there is exactly one addressable image at a time on Metal,
	// not a stable N-image array to index into - see
	// crgpu_swap_chain_metal's struct comment.
	return 0;
}

CR_RESULT crgpu_swap_chain_present(crgpu_swap_chain swap_chain, const crgpu_present_desc *desc) {
	crgpu_swap_chain_metal *swap_chain_metal = (crgpu_swap_chain_metal *)swap_chain;
	if (!swap_chain_metal)
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_present", "swap_chain"))
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	const CR_RESULT desc_sr = crgpu___internal_check_present_desc(desc);
	if (desc_sr != CR_SUCCESS)
		return desc_sr;
	if (atomic_load(&swap_chain_metal->_parent_device->_lost))
		return CR_RESULT_GPU_DEVICE_LOST;
	// No drawable: nextDrawable gave none at the acquire. Metal has no
	// out-of-date swap chain (crgpu.h).
	if (!swap_chain_metal->_current_drawable)
		return CR_RESULT_API_SPECIFIC_FAILURE;

	// No explicit wait needed: this buffer is committed to
	// _desc.queue - the same queue the caller was required to render this
	// frame's work on - and Metal executes command buffers on one queue
	// strictly in commit order (the same guarantee crgpu_command_queue_wait_idle
	// relies on). So this buffer, and the presentDrawable: it carries,
	// cannot begin executing until the caller's rendering has completed.
	// Mirrors the D3D12 backend, which also does zero explicit
	// synchronization in its own present() for the same reason.
	// A use of the swap chain's queue (crgpu.h).
	// The buffer is autoreleased, and so freed by a pool of its own, as the
	// one at creation is.
	crgpumetal___queue_enter(swap_chain_metal->_present_queue);
	@autoreleasepool {
		id<MTLCommandBuffer> present_buffer =
		    [swap_chain_metal->_present_queue->_command_queue_mtl commandBuffer];
		[present_buffer presentDrawable:swap_chain_metal->_current_drawable];
		[present_buffer commit];
	}
	crgpumetal___queue_leave(swap_chain_metal->_present_queue);
	// The frame slot advances at every present (card S95).
	swap_chain_metal->_current_frame = (swap_chain_metal->_current_frame + 1) % swap_chain_metal->_desc.max_frames_in_flight;
	return CR_SUCCESS;
}

crgpu_image_view crgpu_swap_chain_get_image_view(
    crgpu_swap_chain swap_chain,
    uint32_t image_index) {
	crgpu_swap_chain_metal *swap_chain_metal = (crgpu_swap_chain_metal *)swap_chain;
	if (!swap_chain_metal)
		return NULL;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_get_image_view", "swap_chain"))
		return NULL;
	if (image_index >= swap_chain_metal->_desc.buffer_count)
		return NULL;
	if (!swap_chain_metal->_back_buffer_image_views)
		return NULL;
	return (crgpu_image_view)&swap_chain_metal->_back_buffer_image_views[image_index];
}

#endif // CRGPU_COMPILE_METAL_API
