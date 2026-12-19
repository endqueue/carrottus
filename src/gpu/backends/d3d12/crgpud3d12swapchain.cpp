
#if CRGPU_COMPILE_D3D12_API

#include "crgpud3d12.hpp"
#include "../../../crstructbase.h"

// Releases a swap chain and its back buffer arrays, each of
// _desc.buffer_count elements. Either array may still be null, which is how
// a swap chain that failed part-way through creation arrives here.
static void crgpu_d3d12___release_swap_chain(crgpu_swap_chain_d3d12 *swap_chain) {
	const CR_ALLOCATOR allocator = swap_chain->head.allocator;
	const uint32_t count           = swap_chain->_desc.buffer_count;
	// A destroyed swap chain's block and its back buffers' arrays go to its
	// device's quarantine (crstale.h); NULL on a create's failure path.
	CR_QUARANTINE_KEEP(quarantine, swap_chain);
	if (swap_chain->_back_buffer_images) {
		for (uint32_t i = 0; i < count; ++i) {
			CR_KILL(&swap_chain->_back_buffer_images[i]);
			cr_string_free(&allocator, swap_chain->_back_buffer_images[i].head.debug_name);
			swap_chain->_back_buffer_images[i].~crgpu_image_d3d12();
		}
		CR_RETIRE_ARRAY(quarantine, &allocator, crgpu_image_d3d12, swap_chain->_back_buffer_images, count);
	}
	if (swap_chain->_back_buffer_image_views) {
		for (uint32_t i = 0; i < count; ++i) {
			CR_KILL(&swap_chain->_back_buffer_image_views[i]);
			cr_string_free(&allocator, swap_chain->_back_buffer_image_views[i].head.debug_name);
		}
	}
	CR_RETIRE_ARRAY(quarantine, &allocator, crgpu_image_view_d3d12, swap_chain->_back_buffer_image_views, count);
	if (swap_chain->_latency_waitable)
		CloseHandle(swap_chain->_latency_waitable);
	if (swap_chain->_frame_event)
		CloseHandle(swap_chain->_frame_event);
	cr_string_free(&allocator, swap_chain->head.debug_name);
	swap_chain->~crgpu_swap_chain_d3d12();
	CR_RETIRE(quarantine, &allocator, crgpu_swap_chain_d3d12, swap_chain);
}

// The present scalings a flip model swap chain on [hwnd] keeps the header's
// rule for. DXGI_SCALING_ASPECT_RATIO_STRETCH is never one: on a window's
// swap chain it acts as DXGI_SCALING_STRETCH (DXGI_SCALING's docs). Nor is
// DXGI_SCALING_NONE on a WS_EX_LAYOUTRTL window, which it aligns by the
// right edges, not the left.
static uint32_t crgpu_d3d12___present_scalings(HWND hwnd) {
	uint32_t scalings = CRGPU_PRESENT_SCALING_STRETCH;
	if (!(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYOUTRTL))
		scalings |= CRGPU_PRESENT_SCALING_ONE_TO_ONE;
	return scalings;
}

// Whether the output [hwnd] is mostly on reports an HDR colour space
// (IDXGIOutput6::GetDesc1), among [device]'s adapter's outputs. An output
// of another adapter (a hybrid laptop's) is not found: no HDR pairs then.
static bool crgpu_d3d12___output_in_hdr(crgpu_device_d3d12 *device, HWND hwnd) {
	const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
	Microsoft::WRL::ComPtr<IDXGIOutput> output;
	for (UINT i = 0; SUCCEEDED(device->_adapter->_dxgi_adapter->EnumOutputs(i, &output)); ++i) {
		Microsoft::WRL::ComPtr<IDXGIOutput6> output6;
		DXGI_OUTPUT_DESC1 desc = {};
		if (SUCCEEDED(output.As(&output6)) && SUCCEEDED(output6->GetDesc1(&desc)) && desc.Monitor == monitor)
			return desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
		output.Reset();
	}
	return false;
}

// The present modes a flip model swap chain takes (crgpu.h,
// crgpu_surface_get_present_modes): FIFO and MAILBOX always, IMMEDIATE
// where the factory reports tearing (DXGI_FEATURE_PRESENT_ALLOW_TEARING),
// read at each call.
static CRGPU_PRESENT_MODES crgpu_d3d12___present_modes(crgpu_device_d3d12 *device) {
	CRGPU_PRESENT_MODES modes = CRGPU_PRESENT_MODES_FIFO | CRGPU_PRESENT_MODES_MAILBOX;
	BOOL tearing              = FALSE;
	if (SUCCEEDED(device->_adapter->_instance->_dxgi_factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing,
	        sizeof(tearing))) &&
	    tearing)
		modes |= CRGPU_PRESENT_MODES_IMMEDIATE;
	return modes;
}

// The flip model's back buffer counts (crgpu.h,
// crgpu_surface_get_image_count_range).
#define CRGPU_D3D12___MIN_BUFFERS 2u
#define CRGPU_D3D12___MAX_BUFFERS DXGI_MAX_SWAP_CHAIN_BUFFERS

// The most pairs crgpu_d3d12___surface_formats writes.
#define CRGPU_D3D12___MAX_SURFACE_FORMATS 8

// The pairs a flip model swap chain on [hwnd] takes (crgpu.h,
// crgpu_surface_get_formats): six with SRGB_NONLINEAR, and the HDR two
// where the window's output is in HDR. Writes [out] and returns the count.
static uint32_t crgpu_d3d12___surface_formats(crgpu_device_d3d12 *device, HWND hwnd, CRGPU_SURFACE_FORMAT *out) {
	static const CRGPU_FORMAT sdr[] = {
	    CRGPU_FORMAT_B8G8R8A8_UNORM, CRGPU_FORMAT_B8G8R8A8_UNORM_SRGB, CRGPU_FORMAT_R8G8B8A8_UNORM,
	    CRGPU_FORMAT_R8G8B8A8_UNORM_SRGB, CRGPU_FORMAT_R10G10B10A2_UNORM, CRGPU_FORMAT_R16G16B16A16_FLOAT,
	};
	uint32_t count = 0;
	for (CRGPU_FORMAT format : sdr)
		out[count++] = {format, CRGPU_COLOR_SPACE_SRGB_NONLINEAR};
	if (crgpu_d3d12___output_in_hdr(device, hwnd)) {
		out[count++] = {CRGPU_FORMAT_R16G16B16A16_FLOAT, CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR};
		out[count++] = {CRGPU_FORMAT_R10G10B10A2_UNORM, CRGPU_COLOR_SPACE_HDR10_ST2084};
	}
	return count;
}

// The flip model refuses an _SRGB buffer format: an _SRGB swap chain's
// buffers are made in the UNORM format, its views in the _SRGB one.
static DXGI_FORMAT crgpu_d3d12___buffer_format(CRGPU_FORMAT format) {
	switch (format) {
	case CRGPU_FORMAT_B8G8R8A8_UNORM_SRGB:
		return DXGI_FORMAT_B8G8R8A8_UNORM;
	case CRGPU_FORMAT_R8G8B8A8_UNORM_SRGB:
		return DXGI_FORMAT_R8G8B8A8_UNORM;
	default:
		return crgpu_d3d12_get_dxgi_format(format);
	}
}

// The colour space's DXGI value; [space] has passed the desc's checks.
static DXGI_COLOR_SPACE_TYPE crgpu_d3d12___color_space(CRGPU_COLOR_SPACE space) {
	switch (space) {
	case CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR:
		return DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
	case CRGPU_COLOR_SPACE_HDR10_ST2084:
		return DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
	case CRGPU_COLOR_SPACE_SRGB_NONLINEAR:
	default:
		return DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
	}
}

extern "C" {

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
	CRGPU_SURFACE_FORMAT pairs[CRGPU_D3D12___MAX_SURFACE_FORMATS];
	const uint32_t count = crgpu_d3d12___surface_formats(device, surface->_hwnd, pairs);
	crgpu___internal_write_surface_formats(pairs, count, capacity, out_formats, out_count);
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
	*out_modes = crgpu_d3d12___present_modes(device);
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
	*out_min = CRGPU_D3D12___MIN_BUFFERS;
	*out_max = CRGPU_D3D12___MAX_BUFFERS;
	return CR_SUCCESS;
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
	*out_scalings = crgpu_d3d12___present_scalings(surface->_hwnd);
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
	if (!(crgpu_d3d12___present_scalings(desc->surface->_hwnd) & desc->present_scaling))
		return CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED;
	{
		CRGPU_SURFACE_FORMAT pairs[CRGPU_D3D12___MAX_SURFACE_FORMATS];
		const uint32_t count = crgpu_d3d12___surface_formats(device, desc->surface->_hwnd, pairs);
		if (!crgpu___internal_surface_formats_have(pairs, count, desc->format, desc->color_space))
			return CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED;
	}
	if (!((crgpu_d3d12___present_modes(device) >> desc->present_mode) & 1u))
		return CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED;
	{
		const CR_RESULT count_sr =
		    crgpu___internal_check_swap_chain_image_count(desc->buffer_count, CRGPU_D3D12___MIN_BUFFERS, CRGPU_D3D12___MAX_BUFFERS);
		if (count_sr != CR_SUCCESS)
			return count_sr;
	}

	crgpu_swap_chain_d3d12 *pResult =
	    CR_NEW(&device->head.allocator, crgpu_swap_chain_d3d12);
	if (!pResult)
		return CR_RESULT_OUT_OF_MEMORY;
	pResult                 = new (pResult) crgpu_swap_chain_d3d12();
	pResult->head.allocator = device->head.allocator;
	CR_BIRTH_IN(pResult, &device->_quarantine);
	pResult->_device        = device;
	pResult->_desc          = *desc;

	HWND hwnd = desc->surface->_hwnd;
	// The DXGI swap chain is bound to this specific queue for its lifetime -
	// crgpu_swap_chain_desc::queue, not a hardcoded "the graphics queue"
	// guess, since DXGI can't rebind a swap chain to a different queue later.
	ID3D12CommandQueue *cmdQueue = desc->queue->_d3d_cmd_queue.Get();

	DXGI_SWAP_CHAIN_DESC1 scDesc = {};
	scDesc.Width                 = desc->width;
	scDesc.Height                = desc->height;
	scDesc.Format                = crgpu_d3d12___buffer_format(desc->format);
	scDesc.Stereo                = FALSE;
	scDesc.SampleDesc            = {1, 0};
	scDesc.BufferUsage           = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	// Copy source/destination needs no DXGI flag; D3D12 back buffers allow
	// CopyTextureRegion either way.
	if (desc->usage & CRGPU_IMAGE_USAGE_SAMPLED)
		scDesc.BufferUsage |= DXGI_USAGE_SHADER_INPUT;
	if (desc->usage & CRGPU_IMAGE_USAGE_STORAGE)
		scDesc.BufferUsage |= DXGI_USAGE_UNORDERED_ACCESS;
	scDesc.BufferCount           = desc->buffer_count;
	// ONE_TO_ONE or STRETCH, the two crgpu_d3d12___present_scalings offers.
	scDesc.Scaling = desc->present_scaling == CRGPU_PRESENT_SCALING_ONE_TO_ONE ? DXGI_SCALING_NONE : DXGI_SCALING_STRETCH;
	scDesc.SwapEffect            = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	scDesc.AlphaMode             = DXGI_ALPHA_MODE_UNSPECIFIED;
	// Every swap chain's frame latency is the caller's (card S95): its
	// waitable object is waited on in acquire. IMMEDIATE tears only on a
	// swap chain made with ALLOW_TEARING.
	pResult->_allow_tearing = desc->present_mode == CRGPU_PRESENT_MODE_IMMEDIATE;
	scDesc.Flags            = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
	if (pResult->_allow_tearing)
		scDesc.Flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

	bool isExclusiveFullscreen =
	    (desc->fullscreen_mode == CRGPU_FULLSCREEN_MODE_FULLSCREEN);
	DXGI_SWAP_CHAIN_FULLSCREEN_DESC fsDesc = {};
	fsDesc.RefreshRate                     = {0, 1};
	fsDesc.ScanlineOrdering = DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED;
	fsDesc.Scaling          = DXGI_MODE_SCALING_UNSPECIFIED;
	fsDesc.Windowed         = FALSE;

	Microsoft::WRL::ComPtr<IDXGISwapChain1> dxgiSwapChain1;
	HRESULT hr = device->_adapter->_instance->_dxgi_factory->CreateSwapChainForHwnd(
	    cmdQueue, hwnd, &scDesc, isExclusiveFullscreen ? &fsDesc : nullptr,
	    nullptr, &dxgiSwapChain1);
	if (FAILED(hr)) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	hr = dxgiSwapChain1.As(&pResult->_dxgi_swap_chain);
	if (FAILED(hr)) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	// DXGI checks a colour space only on a swap chain: checked again here,
	// and refused as the pair is (card S11 c).
	{
		const DXGI_COLOR_SPACE_TYPE space = crgpu_d3d12___color_space(desc->color_space);
		UINT support                      = 0;
		if (FAILED(pResult->_dxgi_swap_chain->CheckColorSpaceSupport(space, &support)) ||
		    !(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) {
			crgpu_d3d12___release_swap_chain(pResult);
			return CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED;
		}
		if (FAILED(pResult->_dxgi_swap_chain->SetColorSpace1(space))) {
			crgpu_d3d12___release_swap_chain(pResult);
			return CR_RESULT_API_SPECIFIC_FAILURE;
		}
	}

	// The image holds a ComPtr, so each element is constructed in place; the
	// image view is plain and zeroed memory is its initial state. Every
	// image is constructed before the first GetBuffer so that a failure
	// below always finds buffer_count constructed images to release. Both
	// arrays are of buffer_count, which is what they are freed with; each
	// element's allocator is the swap chain's, which frees the names a
	// caller gives them.
	crgpu_image_d3d12 *images = CR_NEW_ARRAY(
	    &pResult->head.allocator, crgpu_image_d3d12, desc->buffer_count);
	if (!images) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	for (uint32_t i = 0; i < desc->buffer_count; ++i) {
		new (&images[i]) crgpu_image_d3d12();
		images[i].head.allocator      = pResult->head.allocator;
		CR_BIRTH(&images[i]);
	}
	pResult->_back_buffer_images = images;

	pResult->_back_buffer_image_views = CR_NEW_ARRAY_ZEROED(
	    &pResult->head.allocator, crgpu_image_view_d3d12, desc->buffer_count);
	if (!pResult->_back_buffer_image_views) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	for (uint32_t i = 0; i < desc->buffer_count; ++i) {
		pResult->_back_buffer_image_views[i].head.allocator = pResult->head.allocator;
		CR_BIRTH(&pResult->_back_buffer_image_views[i]);
	}

	// The views take the desc's format, _SRGB included, over the buffers'
	// UNORM one.
	DXGI_FORMAT fmt = crgpu_d3d12_get_dxgi_format(desc->format);

	for (uint32_t i = 0; i < desc->buffer_count; ++i) {
		Microsoft::WRL::ComPtr<ID3D12Resource> resource;
		hr = pResult->_dxgi_swap_chain->GetBuffer(i, IID_PPV_ARGS(&resource));
		if (FAILED(hr)) {
			crgpu_d3d12___release_swap_chain(pResult);
			return CR_RESULT_API_SPECIFIC_FAILURE;
		}

		crgpu_image_d3d12 &img = pResult->_back_buffer_images[i];
		hr = resource.As(&img._d3d_resource);
		if (FAILED(hr)) {
			crgpu_d3d12___release_swap_chain(pResult);
			return CR_RESULT_API_SPECIFIC_FAILURE;
		}
		img._device            = device;
		img._desc.format       = desc->format;
		img._desc.width        = desc->width;
		img._desc.height       = desc->height;
		img._desc.depth        = 1;
		img._desc.mip_levels   = 1;
		img._desc.array_layers = 1;
		img._desc.type         = CRGPU_IMAGE_TYPE_2D;
		img._desc.usage        = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | desc->usage;
		img._d3d_resource_desc = img._d3d_resource->GetDesc();
		// A back buffer is created in COMMON (D3D12's PRESENT), which
		// present requires; nothing of its layout is kept (card S108).

		crgpu_image_view_d3d12 &view = pResult->_back_buffer_image_views[i];
		view._image                    = &img;
		view._desc.type                = CRGPU_IMAGE_VIEW_TYPE_2D;
		view._desc.parent_image        = &img;
		// view._desc.format                             = desc->format;
		view._d3d_view_desc._rtv.Format        = fmt;
		view._d3d_view_desc._rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
		view._d3d_view_desc._rtv.Texture2D.MipSlice   = 0;
		view._d3d_view_desc._rtv.Texture2D.PlaneSlice = 0;
	}

	if (FAILED(device->_d3d_device->CreateFence(
	        0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&pResult->_frame_fence)))) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	pResult->_frame_fence_next_value = 0;
	pResult->_current_frame          = 0;
	for (uint32_t i = 0; i < CRGPU___MAX_FRAMES_IN_FLIGHT; ++i)
		pResult->_slot_values[i] = 0;
	pResult->_frame_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	if (!pResult->_frame_event) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	if (FAILED(pResult->_dxgi_swap_chain->SetMaximumFrameLatency(desc->max_frames_in_flight))) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	pResult->_latency_waitable = pResult->_dxgi_swap_chain->GetFrameLatencyWaitableObject();
	if (!pResult->_latency_waitable) {
		crgpu_d3d12___release_swap_chain(pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}

	CRGPU___LIVE_ADD(&device->_live, CRGPU___OBJECT_SWAP_CHAIN);
	*out_swap_chain = pResult;
	return CR_SUCCESS;
}

void crgpu_swap_chain_destroy(crgpu_swap_chain swap_chain) {
	if (!swap_chain)
		return;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_destroy", "swap_chain"))
		return;
	CRGPU___LIVE_REMOVE(&swap_chain->_device->_live, CRGPU___OBJECT_SWAP_CHAIN);
	CR_KILL(swap_chain);
	crgpu_d3d12___release_swap_chain(swap_chain);
}

CR_RESULT crgpu_swap_chain_get_desc(
    crgpu_swap_chain swap_chain, crgpu_swap_chain_desc *out_desc) {
	if (!swap_chain)
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_get_desc", "swap_chain"))
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (!out_desc)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_desc = swap_chain->_desc;
	out_desc->base = cr_struct_base(CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC);
	return CR_SUCCESS;
}

uint32_t crgpu_swap_chain_acquire_next_image(crgpu_swap_chain swap_chain) {
	if (!swap_chain)
		return CR_UINT32_MAX;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_acquire_next_image", "swap_chain"))
		return CR_UINT32_MAX;

	// The frame latency DXGI keeps (SetMaximumFrameLatency), then the
	// submission max_frames_in_flight presents back: the value of the slot
	// this frame reuses (crgpu_swap_chain_d3d12, crgpud3d12.hpp; card S95).
	if (WaitForSingleObjectEx(swap_chain->_latency_waitable, INFINITE, FALSE) != WAIT_OBJECT_0)
		return CR_UINT32_MAX;
	const uint64_t pending = swap_chain->_slot_values[swap_chain->_current_frame];
	if (pending != 0 && swap_chain->_frame_fence->GetCompletedValue() < pending) {
		if (FAILED(swap_chain->_frame_fence->SetEventOnCompletion(pending, swap_chain->_frame_event)))
			return CR_UINT32_MAX;
		if (WaitForSingleObject(swap_chain->_frame_event, INFINITE) != WAIT_OBJECT_0)
			return CR_UINT32_MAX;
	}

	return swap_chain->_dxgi_swap_chain->GetCurrentBackBufferIndex();
}

CR_RESULT crgpu_swap_chain_present(crgpu_swap_chain swap_chain, const crgpu_present_desc *desc) {
	if (!swap_chain)
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_present", "swap_chain"))
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	const CR_RESULT desc_sr = crgpu___internal_check_present_desc(desc);
	if (desc_sr != CR_SUCCESS)
		return desc_sr;
	// The mode as created (card S95): FIFO Present(1, 0); MAILBOX
	// Present(0, 0), which on a flip-model swap chain without ALLOW_TEARING
	// replaces a frame not yet shown; IMMEDIATE Present(0, ALLOW_TEARING),
	// which DXGI refuses in exclusive full screen, where Present(0, 0)
	// tears by itself.
	UINT syncInterval = 1;
	UINT flags        = 0;
	switch (swap_chain->_desc.present_mode) {
	case CRGPU_PRESENT_MODE_MAILBOX:
		syncInterval = 0;
		break;
	case CRGPU_PRESENT_MODE_IMMEDIATE: {
		syncInterval    = 0;
		BOOL fullscreen = FALSE;
		if (SUCCEEDED(swap_chain->_dxgi_swap_chain->GetFullscreenState(&fullscreen, nullptr)) && !fullscreen)
			flags = DXGI_PRESENT_ALLOW_TEARING;
		break;
	}
	case CRGPU_PRESENT_MODE_FIFO:
	default:
		break;
	}
	// Present queues work on the swap chain's queue: a use of it (crgpu.h).
	crgpu_d3d12___queue_enter(swap_chain->_desc.queue);
	const HRESULT hr = swap_chain->_dxgi_swap_chain->Present(syncInterval, flags);
	crgpu_d3d12___queue_leave(swap_chain->_desc.queue);
	// The frame slot advances whatever the result, as on Vulkan.
	swap_chain->_current_frame = (swap_chain->_current_frame + 1) % swap_chain->_desc.max_frames_in_flight;
	// Present's HRESULT, translated (card S11 d). DXGI_STATUS_OCCLUDED is a
	// success code: the image was queued. DXGI has no out-of-date swap chain.
	if (SUCCEEDED(hr))
		return CR_SUCCESS;
	if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
		return CR_RESULT_GPU_DEVICE_LOST;
	return CR_RESULT_API_SPECIFIC_FAILURE;
}

crgpu_image_view crgpu_swap_chain_get_image_view(
    crgpu_swap_chain swap_chain, uint32_t image_index) {
	if (!swap_chain)
		return nullptr;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_get_image_view", "swap_chain"))
		return nullptr;
	if (image_index >= swap_chain->_desc.buffer_count)
		return nullptr;
	return &swap_chain->_back_buffer_image_views[image_index];
}

// The call below is declared for every backend and not implemented by this
// one (crgpu.h says so). It is defined, refusing as its header says, so
// that a caller naming it links on D3D12 as on the others.

crgpu_surface crgpu_surface_create_from_callback(
    crgpu_instance instance,
    void *user_data,
    crgpu_surface_create_fn create_fn) {
	(void)user_data;
	if (!instance || !create_fn)
		return nullptr;
	if (CR_STALE(instance, "crgpu_surface_create_from_callback", "instance"))
		return nullptr;
	return nullptr;
}

}

#endif // CRGPU_COMPILE_D3D12_API
