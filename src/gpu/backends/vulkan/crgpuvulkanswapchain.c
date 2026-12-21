//
// Created by Nathan on 5/13/2026.
//

#if CRGPU_COMPILE_VULKAN_API

#include "crgpuvulkan.h"
#include "crgpu.h"

#if defined(CARROTTUS_PLATFORM_WIN32)
#include <windows.h>
#include <vulkan/vulkan_win32.h>

#elif defined(CRGPU_PLATFORM_WAYLAND)
#include <wayland-client.h>
#include <vulkan/vulkan_wayland.h>

#elif defined(CRGPU_PLATFORM_XLIB)
#include <vulkan/vulkan_xlib.h>
#include <X11/Xlib.h>
#endif

#include <stdlib.h>
#include <string.h>
#include "../../../crstructbase.h"


#if __cplusplus
extern "C" {
#endif

// [surface]'s present modes, made through [allocator]: *ppOutput holds
// *pOutputCount of them in an array of *pOutputCapacity, the count it is
// freed with. False if the array can't be made.
static bool crgpuvulkan___get_available_present_modes_internal(
	const CR_ALLOCATOR *allocator,
	VkPhysicalDevice physicalDevice,
	VkSurfaceKHR surface,
	VkPresentModeKHR **ppOutput,
	uint32_t *pOutputCount,
	uint32_t *pOutputCapacity) {
	uint32_t presentModeCount = 0;
	vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &presentModeCount, NULL);
	*ppOutput = CR_NEW_ARRAY(allocator, VkPresentModeKHR, presentModeCount);
	if (!*ppOutput) return false;
	*pOutputCapacity = presentModeCount;
	vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &presentModeCount, *ppOutput);
	*pOutputCount = presentModeCount;
	return true;
}

// What [surface] offers for scaling a swap chain of [presentMode]
// (VK_KHR_surface_maintenance1). Only for a device with
// _swapchain_maintenance1, whose adapter has the call loaded.
static CR_RESULT crgpuvulkan___scaling_capabilities_internal(
	const crgpu_device_vulkan *device,
	VkSurfaceKHR surface,
	VkPresentModeKHR presentMode,
	VkSurfacePresentScalingCapabilitiesKHR *pOutput) {
	VkSurfacePresentModeKHR mode = {0};
	mode.sType = VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_KHR;
	mode.presentMode = presentMode;
	VkPhysicalDeviceSurfaceInfo2KHR info = {0};
	info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR;
	info.pNext = &mode;
	info.surface = surface;
	memset(pOutput, 0, sizeof(*pOutput));
	pOutput->sType = VK_STRUCTURE_TYPE_SURFACE_PRESENT_SCALING_CAPABILITIES_KHR;
	VkSurfaceCapabilities2KHR capabilities = {0};
	capabilities.sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR;
	capabilities.pNext = pOutput;
	if (device->_adapter->_vkGetPhysicalDeviceSurfaceCapabilities2KHR(device->_physical_device_vk, &info, &capabilities) != VK_SUCCESS)
		return CR_RESULT_API_SPECIFIC_FAILURE;
	return CR_SUCCESS;
}

// Whether [capabilities] scale one to one from the top left: the
// ONE_TO_ONE scaling with MIN gravity on both axes.
static bool crgpuvulkan___one_to_one_offered_internal(const VkSurfacePresentScalingCapabilitiesKHR *capabilities) {
	return (capabilities->supportedPresentScaling & VK_PRESENT_SCALING_ONE_TO_ONE_BIT_KHR) &&
	       (capabilities->supportedPresentGravityX & VK_PRESENT_GRAVITY_MIN_BIT_KHR) &&
	       (capabilities->supportedPresentGravityY & VK_PRESENT_GRAVITY_MIN_BIT_KHR);
}

// The CRGPU_PRESENT_SCALING bits besides ONE_TO_ONE that [capabilities]
// keep the header's rule for. STRETCH takes no gravity; ASPECT_FIT is
// centred on both axes, and never on a Win32 surface: there the NVIDIA
// driver offers ASPECT_RATIO_STRETCH with centred gravity and shows a
// stretch (RTX A2000, 2026-10-23), as DXGI_SCALING_ASPECT_RATIO_STRETCH
// does on a window's swap chain, the reason D3D12 doesn't offer it either.
static uint32_t crgpuvulkan___scalings_offered_internal(const VkSurfacePresentScalingCapabilitiesKHR *capabilities) {
	uint32_t scalings = 0;
	if (capabilities->supportedPresentScaling & VK_PRESENT_SCALING_STRETCH_BIT_KHR)
		scalings |= CRGPU_PRESENT_SCALING_STRETCH;
#if !defined(CARROTTUS_PLATFORM_WIN32)
	if ((capabilities->supportedPresentScaling & VK_PRESENT_SCALING_ASPECT_RATIO_STRETCH_BIT_KHR) &&
	    (capabilities->supportedPresentGravityX & VK_PRESENT_GRAVITY_CENTERED_BIT_KHR) &&
	    (capabilities->supportedPresentGravityY & VK_PRESENT_GRAVITY_CENTERED_BIT_KHR))
		scalings |= CRGPU_PRESENT_SCALING_ASPECT_FIT;
#endif
	return scalings;
}

// crgpu_surface_get_present_scalings' answer for [surface] on [device],
// which crgpu_swap_chain_create refuses a scaling outside of.
// ONE_TO_ONE is always in it: where the surface offers no one-to-one
// scaling, or the device has no swapchain_maintenance1, a ONE_TO_ONE swap
// chain names no scaling and takes the surface's own size where the
// surface fixes one, so that nothing is scaled. The rest is what the
// surface offers for every present mode Carrottus GPU names that it has, so that
// any present_mode a desc names keeps it.
static CR_RESULT crgpuvulkan___surface_present_scalings_internal(
	const crgpu_device_vulkan *device,
	VkSurfaceKHR surface,
	uint32_t *pOutput) {
	*pOutput = CRGPU_PRESENT_SCALING_ONE_TO_ONE;
	if (!device->_swapchain_maintenance1) return CR_SUCCESS;

	VkPresentModeKHR *pPresentModes = NULL;
	uint32_t presentModeCount = 0;
	uint32_t presentModeCapacity = 0;
	if (!crgpuvulkan___get_available_present_modes_internal(&device->head.allocator, device->_physical_device_vk, surface,
	                                                          &pPresentModes, &presentModeCount, &presentModeCapacity))
		return CR_RESULT_OUT_OF_MEMORY;
	uint32_t common = CRGPU_PRESENT_SCALING_STRETCH | CRGPU_PRESENT_SCALING_ASPECT_FIT;
	bool anyMode = false;
	CR_RESULT sr = CR_SUCCESS;
	for (uint32_t i = 0; i < presentModeCount && sr == CR_SUCCESS; i++) {
		const VkPresentModeKHR mode = pPresentModes[i];
		if (mode != VK_PRESENT_MODE_IMMEDIATE_KHR && mode != VK_PRESENT_MODE_FIFO_KHR && mode != VK_PRESENT_MODE_MAILBOX_KHR)
			continue;
		VkSurfacePresentScalingCapabilitiesKHR capabilities;
		sr = crgpuvulkan___scaling_capabilities_internal(device, surface, mode, &capabilities);
		if (sr == CR_SUCCESS) {
			common &= crgpuvulkan___scalings_offered_internal(&capabilities);
			anyMode = true;
		}
	}
	CR_DELETE_ARRAY(&device->head.allocator, VkPresentModeKHR, pPresentModes, presentModeCapacity);
	if (sr != CR_SUCCESS) return sr;
	if (anyMode) *pOutput |= common;
	return CR_SUCCESS;
}

// The CRGPU_FORMATs a surface may report as a back buffer format, each the
// one CRGPU_FORMAT whose Vulkan format it is (a TYPELESS format shares its
// Vulkan format with these and is never a back buffer). A surface format
// outside it has no CRGPU_FORMAT and is left out (crgpu.h).
static const CRGPU_FORMAT crgpuvulkan___back_buffer_formats[] = {
	CRGPU_FORMAT_B8G8R8A8_UNORM,
	CRGPU_FORMAT_B8G8R8A8_UNORM_SRGB,
	CRGPU_FORMAT_R8G8B8A8_UNORM,
	CRGPU_FORMAT_R8G8B8A8_UNORM_SRGB,
	CRGPU_FORMAT_R10G10B10A2_UNORM,
	CRGPU_FORMAT_R16G16B16A16_FLOAT,
	CRGPU_FORMAT_R16G16B16A16_UNORM,
	CRGPU_FORMAT_B5G6R5_UNORM,
	CRGPU_FORMAT_B5G5R5A1_UNORM,
	CRGPU_FORMAT_B4G4R4A4_UNORM,
};

static CRGPU_FORMAT crgpuvulkan___back_buffer_format_of(VkFormat format) {
	for (size_t i = 0; i < sizeof(crgpuvulkan___back_buffer_formats) / sizeof(crgpuvulkan___back_buffer_formats[0]); i++)
		if (convert_cr_to_vulkan_format(crgpuvulkan___back_buffer_formats[i]) == format)
			return crgpuvulkan___back_buffer_formats[i];
	return CRGPU_FORMAT_UNKNOWN;
}

// The colour space's Vulkan value; [space] has passed the desc's checks.
static VkColorSpaceKHR crgpuvulkan___color_space_to_vk(CRGPU_COLOR_SPACE space) {
	switch (space) {
		case CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR: return VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT;
		case CRGPU_COLOR_SPACE_HDR10_ST2084: return VK_COLOR_SPACE_HDR10_ST2084_EXT;
		case CRGPU_COLOR_SPACE_SRGB_NONLINEAR:
		default: return VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	}
}

// CRGPU_COLOR_SPACE_NONE for a Vulkan colour space Carrottus GPU doesn't name.
static CRGPU_COLOR_SPACE crgpuvulkan___color_space_of(VkColorSpaceKHR space) {
	switch (space) {
		case VK_COLOR_SPACE_SRGB_NONLINEAR_KHR: return CRGPU_COLOR_SPACE_SRGB_NONLINEAR;
		case VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT: return CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR;
		case VK_COLOR_SPACE_HDR10_ST2084_EXT: return CRGPU_COLOR_SPACE_HDR10_ST2084;
		default: return CRGPU_COLOR_SPACE_NONE;
	}
}

// crgpu_surface_get_formats' answer for [surface] on [device], made through
// the device's allocator: *ppOutput holds *pOutputCount pairs in an array
// of *pOutputCapacity, the count it is freed with. A pair whose format or
// colour space has no Carrottus GPU name is left out.
static CR_RESULT crgpuvulkan___surface_formats_internal(
	const crgpu_device_vulkan *device,
	VkSurfaceKHR surface,
	CRGPU_SURFACE_FORMAT **ppOutput,
	uint32_t *pOutputCount,
	uint32_t *pOutputCapacity) {
	*ppOutput = NULL;
	*pOutputCount = 0;
	*pOutputCapacity = 0;
	uint32_t count = 0;
	if (vkGetPhysicalDeviceSurfaceFormatsKHR(device->_physical_device_vk, surface, &count, NULL) != VK_SUCCESS)
		return CR_RESULT_API_SPECIFIC_FAILURE;
	const uint32_t capacity = count;
	VkSurfaceFormatKHR *formats = CR_NEW_ARRAY(&device->head.allocator, VkSurfaceFormatKHR, capacity);
	CRGPU_SURFACE_FORMAT *pairs = CR_NEW_ARRAY(&device->head.allocator, CRGPU_SURFACE_FORMAT, capacity);
	if (!formats || !pairs) {
		CR_DELETE_ARRAY(&device->head.allocator, VkSurfaceFormatKHR, formats, capacity);
		CR_DELETE_ARRAY(&device->head.allocator, CRGPU_SURFACE_FORMAT, pairs, capacity);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	const VkResult r = vkGetPhysicalDeviceSurfaceFormatsKHR(device->_physical_device_vk, surface, &count, formats);
	// VK_INCOMPLETE: the list grew between the two calls; what was read is
	// the surface's, as far as it goes.
	const bool read = r == VK_SUCCESS || r == VK_INCOMPLETE;
	uint32_t kept = 0;
	for (uint32_t i = 0; read && i < count && i < capacity; i++) {
		const CRGPU_FORMAT format = crgpuvulkan___back_buffer_format_of(formats[i].format);
		const CRGPU_COLOR_SPACE space = crgpuvulkan___color_space_of(formats[i].colorSpace);
		if (format == CRGPU_FORMAT_UNKNOWN || space == CRGPU_COLOR_SPACE_NONE) continue;
		if (crgpu___internal_surface_formats_have(pairs, kept, format, space)) continue;
		pairs[kept].format = format;
		pairs[kept].color_space = space;
		kept++;
	}
	CR_DELETE_ARRAY(&device->head.allocator, VkSurfaceFormatKHR, formats, capacity);
	if (!read) {
		CR_DELETE_ARRAY(&device->head.allocator, CRGPU_SURFACE_FORMAT, pairs, capacity);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	*ppOutput = pairs;
	*pOutputCount = kept;
	*pOutputCapacity = capacity;
	return CR_SUCCESS;
}

// crgpu_surface_get_present_modes' answer for [surface] on [device]: the
// CRGPU_PRESENT_MODES bits of the modes the surface lists among the three
// Carrottus GPU names, FIFO always (the specification's).
static CR_RESULT crgpuvulkan___surface_present_modes_internal(
	const crgpu_device_vulkan *device,
	VkSurfaceKHR surface,
	CRGPU_PRESENT_MODES *pOutput) {
	VkPresentModeKHR *pPresentModes = NULL;
	uint32_t presentModeCount = 0;
	uint32_t presentModeCapacity = 0;
	if (!crgpuvulkan___get_available_present_modes_internal(&device->head.allocator, device->_physical_device_vk, surface,
	                                                          &pPresentModes, &presentModeCount, &presentModeCapacity))
		return CR_RESULT_OUT_OF_MEMORY;
	CRGPU_PRESENT_MODES modes = CRGPU_PRESENT_MODES_FIFO;
	for (uint32_t i = 0; i < presentModeCount; i++) {
		if (pPresentModes[i] == VK_PRESENT_MODE_MAILBOX_KHR) modes |= CRGPU_PRESENT_MODES_MAILBOX;
		if (pPresentModes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) modes |= CRGPU_PRESENT_MODES_IMMEDIATE;
	}
	CR_DELETE_ARRAY(&device->head.allocator, VkPresentModeKHR, pPresentModes, presentModeCapacity);
	*pOutput = modes;
	return CR_SUCCESS;
}

// [range]'s counts narrowed to those [capabilities] take as well: the
// larger minimum, the smaller maximum (0, no limit, as CR_UINT32_MAX).
static void crgpuvulkan___narrow_image_counts_internal(const VkSurfaceCapabilitiesKHR *capabilities, uint32_t *pMin, uint32_t *pMax) {
	const uint32_t most = capabilities->maxImageCount == 0 ? CR_UINT32_MAX : capabilities->maxImageCount;
	if (capabilities->minImageCount > *pMin) *pMin = capabilities->minImageCount;
	if (most < *pMax) *pMax = most;
}

// crgpu_surface_get_image_count_range's answer for [surface] on [device]:
// the surface's minImageCount and maxImageCount, 0 (no limit) as
// CR_UINT32_MAX. Where the device has swapchain_maintenance1 (its adapter
// then has VK_KHR_surface_maintenance1's query), a surface may ask more of
// one present mode than the plain query says (Mesa's X11 WSI: 4 images for
// MAILBOX, 3 for FIFO), so the range is narrowed to what every present
// mode Carrottus GPU reports takes, as crgpu.h promises a count in it is
// taken with any of them.
static CR_RESULT crgpuvulkan___surface_image_count_range_internal(
	const crgpu_device_vulkan *device,
	VkSurfaceKHR surface,
	uint32_t *pOutputMin,
	uint32_t *pOutputMax) {
	VkSurfaceCapabilitiesKHR capabilities;
	if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device->_physical_device_vk, surface, &capabilities) != VK_SUCCESS)
		return CR_RESULT_API_SPECIFIC_FAILURE;
	uint32_t least = 0, most = CR_UINT32_MAX;
	crgpuvulkan___narrow_image_counts_internal(&capabilities, &least, &most);
	if (device->_swapchain_maintenance1) {
		CRGPU_PRESENT_MODES modes = 0;
		const CR_RESULT sr = crgpuvulkan___surface_present_modes_internal(device, surface, &modes);
		if (sr != CR_SUCCESS) return sr;
		static const VkPresentModeKHR named[3] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};
		static const CRGPU_PRESENT_MODES bits[3] = {CRGPU_PRESENT_MODES_FIFO, CRGPU_PRESENT_MODES_MAILBOX, CRGPU_PRESENT_MODES_IMMEDIATE};
		for (uint32_t i = 0; i < 3; i++) {
			if (!(modes & bits[i])) continue;
			VkSurfacePresentModeKHR mode = {0};
			mode.sType = VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_KHR;
			mode.presentMode = named[i];
			VkPhysicalDeviceSurfaceInfo2KHR info = {0};
			info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR;
			info.pNext = &mode;
			info.surface = surface;
			VkSurfaceCapabilities2KHR perMode = {0};
			perMode.sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR;
			if (device->_adapter->_vkGetPhysicalDeviceSurfaceCapabilities2KHR(device->_physical_device_vk, &info, &perMode) != VK_SUCCESS)
				return CR_RESULT_API_SPECIFIC_FAILURE;
			crgpuvulkan___narrow_image_counts_internal(&perMode.surfaceCapabilities, &least, &most);
		}
	}
	*pOutputMin = least;
	*pOutputMax = most;
	return CR_SUCCESS;
}

// The mode's Vulkan value, taken exactly (card S95): [mode] has passed the
// desc's checks, and crgpu_swap_chain_create has refused one the surface
// doesn't list.
static VkPresentModeKHR crgpuvulkan___translate_present_mode_internal(
	CRGPU_PRESENT_MODE mode) {
	switch (mode) {
		case CRGPU_PRESENT_MODE_IMMEDIATE: return VK_PRESENT_MODE_IMMEDIATE_KHR;
		case CRGPU_PRESENT_MODE_MAILBOX: return VK_PRESENT_MODE_MAILBOX_KHR;
		case CRGPU_PRESENT_MODE_FIFO:
		default: return VK_PRESENT_MODE_FIFO_KHR;
	}
}

VkExtent2D crgpuvulkan___choose_extent_internal(
	VkSurfaceCapabilitiesKHR capabilities,
	uint32_t width,
	uint32_t height) {
	// If currentExtent is NOT set to the max value of uint32_t,
	// it means the surface size is determined by the window manager.
	if (capabilities.currentExtent.width != CR_UINT32_MAX) return capabilities.currentExtent;
	VkExtent2D actualExtent = {width, height};
	if (actualExtent.width < capabilities.minImageExtent.width)
		actualExtent.width = capabilities.minImageExtent.width;
	if (actualExtent.width > capabilities.maxImageExtent.width)
		actualExtent.width = capabilities.maxImageExtent.width;
	if (actualExtent.height < capabilities.minImageExtent.height)
		actualExtent.height = capabilities.minImageExtent.height;
	if (actualExtent.height > capabilities.maxImageExtent.height)
		actualExtent.height = capabilities.maxImageExtent.height;
	return actualExtent;
}


// CR_SUCCESS, CR_RESULT_OUT_OF_MEMORY when an array of Carrottus GPU's own
// can't be made, CR_RESULT_API_SPECIFIC_FAILURE when Vulkan fails. What it
// made before failing stays in [pSwapChain], for
// crgpuvulkan___release_swap_chain_internal.
CR_RESULT crgpuvulkan___create_swapchain_internal(
	crgpu_swap_chain_vulkan *pSwapChain,
	uint32_t width,
	uint32_t height,
	VkSwapchainKHR oldHandle) {
	VkResult result = VK_SUCCESS;
	const CR_ALLOCATOR *allocator = &pSwapChain->head.allocator;
	VkPhysicalDevice physicalDevice = pSwapChain->_device._physical_device_vk;
	VkDevice logicalDevice = pSwapChain->_device._logical_device_vk;
	// Query capabilities
	VkSurfaceCapabilitiesKHR capabilities;
	VkSurfaceFormatKHR surfaceFormat;
	VkPresentModeKHR presentMode;
	// Chained only when it names a scaling (scalingBehavior not 0).
	VkSwapchainPresentScalingCreateInfoKHR scalingInfo = {0};
	scalingInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_SCALING_CREATE_INFO_KHR;
	{
		result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, pSwapChain->_surface_vk, &capabilities);
		if (result != VK_SUCCESS) return CR_RESULT_API_SPECIFIC_FAILURE;

		// The pair as the desc names it, which crgpu_swap_chain_create has
		// checked against the surface's (card S11 c): taken exactly, never
		// replaced by another format.
		surfaceFormat.format = convert_cr_to_vulkan_format(pSwapChain->_desc.format);
		surfaceFormat.colorSpace = crgpuvulkan___color_space_to_vk(pSwapChain->_desc.color_space);

		presentMode = crgpuvulkan___translate_present_mode_internal(pSwapChain->_desc.present_mode);

		// The extents the swap chain's size is chosen within: the surface's,
		// unless a scaling below says otherwise.
		VkSurfaceCapabilitiesKHR extentLimits = capabilities;
		// The present scaling, which crgpu_swap_chain_create has checked
		// against crgpu_surface_get_present_scalings' answer: STRETCH and
		// ASPECT_FIT are only in it where the surface offers them for
		// presentMode. ONE_TO_ONE goes through the extension where the
		// surface offers it, and is otherwise no scaling at the surface's
		// size (crgpuvulkan___surface_present_scalings_internal).
		if (pSwapChain->_device._swapchain_maintenance1) {
			VkSurfacePresentScalingCapabilitiesKHR scalingCapabilities;
			CR_RESULT sr = crgpuvulkan___scaling_capabilities_internal(&pSwapChain->_device, pSwapChain->_surface_vk, presentMode,
			                                                              &scalingCapabilities);
			if (sr != CR_SUCCESS) return sr;
			switch (pSwapChain->_desc.present_scaling) {
				case CRGPU_PRESENT_SCALING_ONE_TO_ONE:
					if (crgpuvulkan___one_to_one_offered_internal(&scalingCapabilities)) {
						scalingInfo.scalingBehavior = VK_PRESENT_SCALING_ONE_TO_ONE_BIT_KHR;
						scalingInfo.presentGravityX = VK_PRESENT_GRAVITY_MIN_BIT_KHR;
						scalingInfo.presentGravityY = VK_PRESENT_GRAVITY_MIN_BIT_KHR;
					}
					break;
				case CRGPU_PRESENT_SCALING_STRETCH:
					scalingInfo.scalingBehavior = VK_PRESENT_SCALING_STRETCH_BIT_KHR;
					break;
				case CRGPU_PRESENT_SCALING_ASPECT_FIT:
					scalingInfo.scalingBehavior = VK_PRESENT_SCALING_ASPECT_RATIO_STRETCH_BIT_KHR;
					scalingInfo.presentGravityX = VK_PRESENT_GRAVITY_CENTERED_BIT_KHR;
					scalingInfo.presentGravityY = VK_PRESENT_GRAVITY_CENTERED_BIT_KHR;
					break;
				default:
					break;
			}
			// A scaled swap chain's extent is the caller's, within the scaled
			// range, rather than the surface's currentExtent
			// (VUID-VkSwapchainCreateInfoKHR-pNext-07782). The special value
			// (0xFFFFFFFF) means the surface takes the swap chain's size, as
			// an unscaled one with no currentExtent does.
			if (scalingInfo.scalingBehavior != 0 && scalingCapabilities.minScaledImageExtent.width != CR_UINT32_MAX) {
				extentLimits.currentExtent.width  = CR_UINT32_MAX;
				extentLimits.currentExtent.height = CR_UINT32_MAX;
				extentLimits.minImageExtent       = scalingCapabilities.minScaledImageExtent;
				extentLimits.maxImageExtent       = scalingCapabilities.maxScaledImageExtent;
			}
		}
		pSwapChain->_extent_vk = crgpuvulkan___choose_extent_internal(extentLimits, width, height);
		// The surface can dictate the extent (currentExtent), overriding the
		// requested size - report what the back buffers really are.
		pSwapChain->_desc.width  = pSwapChain->_extent_vk.width;
		pSwapChain->_desc.height = pSwapChain->_extent_vk.height;
		pSwapChain->_format_vk = surfaceFormat.format;
	}

	// The image count as the desc asks it, which crgpu_swap_chain_create has
	// checked against the surface's range (card S95 c). The driver may make
	// more; the count made is read back below.
	uint32_t imageCount = pSwapChain->_desc.buffer_count;

	// Pick the best supported composite alpha mode — prefer OPAQUE (the
	// window isn't meant to be blended with what's behind it), falling back
	// to whatever the surface actually supports if OPAQUE isn't available.
	static const VkCompositeAlphaFlagBitsKHR compositeAlphaCandidates[] = {
		VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
		VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
		VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
		VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
	};
	VkCompositeAlphaFlagBitsKHR compositeAlpha = compositeAlphaCandidates[0];
	for (size_t i = 0; i < sizeof(compositeAlphaCandidates) / sizeof(compositeAlphaCandidates[0]); i++) {
		if (capabilities.supportedCompositeAlpha & compositeAlphaCandidates[i]) {
			compositeAlpha = compositeAlphaCandidates[i];
			break;
		}
	}

	// Populate Creation Info
	VkSwapchainCreateInfoKHR createInfo = {0};
	createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
	createInfo.pNext = scalingInfo.scalingBehavior != 0 ? &scalingInfo : NULL;
	createInfo.surface = pSwapChain->_surface_vk;
	createInfo.minImageCount = imageCount;
	createInfo.imageFormat = surfaceFormat.format;
	createInfo.imageColorSpace = surfaceFormat.colorSpace;
	createInfo.imageExtent = pSwapChain->_extent_vk;
	createInfo.imageArrayLayers = 1;
	createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	{
		CRGPU_IMAGE_USAGE usage = pSwapChain->_desc.usage;
		if (usage & CRGPU_IMAGE_USAGE_TRANSFER_SRC)
			createInfo.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		if (usage & CRGPU_IMAGE_USAGE_TRANSFER_DST)
			createInfo.imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		if (usage & CRGPU_IMAGE_USAGE_SAMPLED)
			createInfo.imageUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;
		if (usage & CRGPU_IMAGE_USAGE_STORAGE)
			createInfo.imageUsage |= VK_IMAGE_USAGE_STORAGE_BIT;
		// The caller asked for these; fail rather than silently drop one.
		if ((createInfo.imageUsage & capabilities.supportedUsageFlags) != createInfo.imageUsage)
			return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	createInfo.preTransform = capabilities.currentTransform;
	createInfo.compositeAlpha = compositeAlpha;
	createInfo.presentMode = presentMode;
	createInfo.clipped = VK_TRUE;

	// Pass the old swap chain handle when this function is called inside of recreate()
	// This is for Vulkan optimization
	createInfo.oldSwapchain = oldHandle;

	// The images are used on crgpu_swap_chain_desc::queue only, rendered to
	// and presented there (crgpu.h, card S94): EXCLUSIVE on that queue's
	// family, which crgpu_adapter_supports_surface() has said can present.
	createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;

	result = vkCreateSwapchainKHR(logicalDevice, &createInfo, NULL, &pSwapChain->_swapchain_vk);
	if (result != VK_SUCCESS) {
		//throw std::runtime_error("failed to create swap chain!");
		pSwapChain->_swapchain_vk = VK_NULL_HANDLE;
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}

	// Retrieve handles to the images
	result = vkGetSwapchainImagesKHR(logicalDevice, pSwapChain->_swapchain_vk, &imageCount, NULL);
	if (result != VK_SUCCESS) return CR_RESULT_API_SPECIFIC_FAILURE;

	// The count the array is made and freed with; the images past what the
	// second call fills, if any, are never read.
	pSwapChain->_swapchain_images_vk = CR_NEW_ARRAY_ZEROED(allocator, VkImage, imageCount);
	if (!pSwapChain->_swapchain_images_vk) return CR_RESULT_OUT_OF_MEMORY;
	pSwapChain->_swapchain_images_count = imageCount; // Set once the array exists
	result = vkGetSwapchainImagesKHR(
		logicalDevice, pSwapChain->_swapchain_vk, &imageCount,
		pSwapChain->_swapchain_images_vk);
	if (result != VK_SUCCESS) return CR_RESULT_API_SPECIFIC_FAILURE;
	// The images there really are, which an acquire may name any of: the
	// count crgpu_swap_chain_get_desc() reports, as crgpu.h says.
	pSwapChain->_desc.buffer_count = imageCount;

	return CR_SUCCESS;
}

// CR_SUCCESS; CR_RESULT_OUT_OF_MEMORY with nothing of its own left made; or
// CR_RESULT_API_SPECIFIC_FAILURE with what it made in [pSwapChain] (the rest
// VK_NULL_HANDLE), for crgpuvulkan___release_swap_chain_internal.
CR_RESULT crgpuvulkan___fences_semaphores_swapchain_creation_internal(
	crgpu_swap_chain_vulkan *pSwapChain) {
	// The frames in flight, the caller's (card S95): that many acquire
	// semaphores and fences, the fence of the slot reused waited on in
	// acquire. Independent of the image count.
	const uint32_t max_frames = pSwapChain->_desc.max_frames_in_flight;
	pSwapChain->_current_frame = 0;

	// render_finished_semaphores is sized/indexed by swapchain IMAGE index
	// (_current_image_index), not by _current_frame — it's waited on by
	// vkQueuePresentKHR, and the presentation engine can hold a semaphore in
	// use past the point where our fence signals GPU completion. With only
	// max_frames_in_flight of them shared across more images,
	// present("image 0", sem) followed by acquire+submit+present
	// for image 1 re-signals that same semaphore while the engine may still
	// be consuming it for image 0 (VUID-vkQueueSubmit-pSignalSemaphores-00067).
	uint32_t image_count = pSwapChain->_swapchain_images_count > 0 ? pSwapChain->_swapchain_images_count : max_frames;

	// All three arrays or none; the counts are set once all three exist, and
	// are what they are freed with.
	const CR_ALLOCATOR *allocator = &pSwapChain->head.allocator;
	VkSemaphore *image_available = CR_NEW_ARRAY_ZEROED(allocator, VkSemaphore, max_frames);
	VkSemaphore *render_finished = CR_NEW_ARRAY_ZEROED(allocator, VkSemaphore, image_count);
	VkFence *in_flight           = CR_NEW_ARRAY_ZEROED(allocator, VkFence, max_frames);
	if (!image_available || !render_finished || !in_flight) {
		CR_DELETE_ARRAY(allocator, VkSemaphore, image_available, max_frames);
		CR_DELETE_ARRAY(allocator, VkSemaphore, render_finished, image_count);
		CR_DELETE_ARRAY(allocator, VkFence, in_flight, max_frames);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	pSwapChain->_image_available_semaphores       = image_available;
	pSwapChain->_render_finished_semaphores       = render_finished;
	pSwapChain->_in_flight_fences_vk              = in_flight;
	pSwapChain->_max_frames_in_flight             = max_frames;
	pSwapChain->_render_finished_semaphores_count = image_count;

	VkDevice vk_device = pSwapChain->_device._logical_device_vk;

	VkSemaphoreCreateInfo semInfo = {0};
	semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

	VkFenceCreateInfo fenceInfo = {0};
	fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
	fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT; // <-- CRITICAL: first frame must not block

	// The swap chain's own binary semaphores, which acquire and present need:
	// internal to it, never handed to the caller (card S11 f).
	VkResult made = VK_SUCCESS;
	for (uint32_t i = 0; i < max_frames; i++) {
		if (made == VK_SUCCESS)
			made = vkCreateSemaphore(vk_device, &semInfo, NULL, &pSwapChain->_image_available_semaphores[i]);
		if (made == VK_SUCCESS)
			made = vkCreateFence(vk_device, &fenceInfo, NULL, &pSwapChain->_in_flight_fences_vk[i]);
	}
	for (uint32_t i = 0; i < image_count; i++)
		if (made == VK_SUCCESS)
			made = vkCreateSemaphore(vk_device, &semInfo, NULL, &pSwapChain->_render_finished_semaphores[i]);
	return made == VK_SUCCESS ? CR_SUCCESS : CR_RESULT_API_SPECIFIC_FAILURE;
}

/*
VkExtent2D swap_chain_vulkan::choose_extent(const VkSurfaceCapabilitiesKHR& capabilities, uint32_t width,
                                            uint32_t height) {
	// If currentExtent is NOT set to the max value of uint32_t,
	// it means the surface size is determined by the window manager.
	if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
		return capabilities.currentExtent;
	} else {
		// Otherwise, we manually clamp our window dimensions to the
		// min/max supported by the GPU surface.
		VkExtent2D actualExtent = {width, height};

		actualExtent.width = std::clamp(actualExtent.width,
		                                capabilities.minImageExtent.width,
		                                capabilities.maxImageExtent.width);

		actualExtent.height = std::clamp(actualExtent.height,
		                                 capabilities.minImageExtent.height,
		                                 capabilities.maxImageExtent.height);

		return actualExtent;
	}
}*/

// As crgpuvulkan___create_swapchain_internal: what it made before failing
// stays in [pSwapChain].
CR_RESULT crgpuvulkan_create_image_views_internal(
	crgpu_swap_chain_vulkan *pSwapChain,
	uint32_t swap_chain_image_view_count) {
	const CR_ALLOCATOR *allocator = &pSwapChain->head.allocator;
	pSwapChain->_swapchain_image_views_vk = CR_NEW_ARRAY_ZEROED(allocator, crgpu_image_view_vulkan,
	                                                              swap_chain_image_view_count);
	if (!pSwapChain->_swapchain_image_views_vk) return CR_RESULT_OUT_OF_MEMORY;
	pSwapChain->_swapchain_image_views_count = swap_chain_image_view_count; // Set once the array exists

	VkResult result = VK_SUCCESS;
	for (size_t i = 0; i < pSwapChain->_swapchain_images_count; i++) {
		VkImageViewCreateInfo createInfo = {0};
		createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
		createInfo.image = pSwapChain->_swapchain_images_vk[i];

		// Treat the image as a standard 2D texture
		createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
		createInfo.format = pSwapChain->_format_vk; // Use the format chosen in chooseSurfaceFormat

		// Components allow you to remap color channels (swizzling)
		// VK_COMPONENT_SWIZZLE_IDENTITY means use the default mapping
		createInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
		createInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
		createInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
		createInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;

		// SubresourceRange describes what the image's purpose is
		// and which parts of the image should be accessed
		createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		createInfo.subresourceRange.baseMipLevel = 0;
		createInfo.subresourceRange.levelCount = 1;
		createInfo.subresourceRange.baseArrayLayer = 0;
		createInfo.subresourceRange.layerCount = 1;

		crgpu_image_view_vulkan *view = &pSwapChain->_swapchain_image_views_vk[i];
		// The view and its image are handles the caller can name, so each
		// has the swap chain's allocator.
		view->head.allocator = pSwapChain->head.allocator;
		CR_BIRTH(view);
		crgpu_image_vulkan *img = CR_NEW_ZEROED(allocator, crgpu_image_vulkan);
		if (!img) return CR_RESULT_OUT_OF_MEMORY;
		img->head.allocator = pSwapChain->head.allocator;
		CR_BIRTH(img);
		img->_device = pSwapChain->_device;
		img->_image_vk = pSwapChain->_swapchain_images_vk[i];
		img->_format_vk = pSwapChain->_format_vk;
		// What the image is, as D3D12's and Metal's back buffers say: the
		// copies' checks read it (format, levels, layers, usage), and
		// crgpu_image_get_desc reports it.
		img->_desc.base          = cr_struct_base(CR_STRUCT_TYPE_GPU_IMAGE_DESC);
		img->_sample_count       = 1;
		img->_desc.format        = pSwapChain->_desc.format;
		img->_desc.width         = pSwapChain->_desc.width;
		img->_desc.height        = pSwapChain->_desc.height;
		img->_desc.depth         = 1;
		img->_desc.mip_levels    = 1;
		img->_desc.array_layers  = 1;
		img->_desc.type          = CRGPU_IMAGE_TYPE_2D;
		img->_desc.usage         = CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT | pSwapChain->_desc.usage;
		view->_desc.parent_image = (crgpu_image) img;
		result = vkCreateImageView(pSwapChain->_device._logical_device_vk, &createInfo, NULL,
		                           &pSwapChain->_swapchain_image_views_vk[i]._image_view_vk);
		if (result != VK_SUCCESS) {
			//throw std::runtime_error("failed to create image views!");
			pSwapChain->_swapchain_image_views_vk[i]._image_view_vk = VK_NULL_HANDLE;
			return CR_RESULT_API_SPECIFIC_FAILURE;
		}


	}
	return CR_SUCCESS;
}


// Releases everything [swap_chain] holds but itself and its name: what a
// failed creation made so far, or all of it. Arrays not yet made are NULL
// with a count of 0, and Vulkan objects not made are VK_NULL_HANDLE, which
// Vulkan's destroy calls take.
static void crgpuvulkan___release_swap_chain_internal(crgpu_swap_chain_vulkan *swap_chain) {
	const CR_ALLOCATOR *allocator = &swap_chain->head.allocator;
	VkDevice dev = swap_chain->_device._logical_device_vk;
	// A destroyed swap chain's images and views go to its device's
	// quarantine with it (crstale.h); NULL on a create's failure path.
	CR_QUARANTINE_KEEP(quarantine, swap_chain);

	for (uint32_t i = 0; i < swap_chain->_max_frames_in_flight; i++) {
		vkDestroySemaphore(dev, swap_chain->_image_available_semaphores[i], NULL);
		vkDestroyFence(dev, swap_chain->_in_flight_fences_vk[i], NULL);
	}
	// render_finished_semaphores is sized/indexed by swapchain image count, not
	// _max_frames_in_flight — see crgpuvulkan___fences_semaphores_swapchain_creation_internal.
	for (uint32_t i = 0; i < swap_chain->_render_finished_semaphores_count; i++)
		vkDestroySemaphore(dev, swap_chain->_render_finished_semaphores[i], NULL);
	CR_DELETE_ARRAY(allocator, VkSemaphore, swap_chain->_image_available_semaphores, swap_chain->_max_frames_in_flight);
	CR_DELETE_ARRAY(allocator, VkSemaphore, swap_chain->_render_finished_semaphores, swap_chain->_render_finished_semaphores_count);
	CR_DELETE_ARRAY(allocator, VkFence, swap_chain->_in_flight_fences_vk, swap_chain->_max_frames_in_flight);

	for (uint32_t i = 0; i < swap_chain->_swapchain_image_views_count; i++) {
		crgpu_image_vulkan *image = swap_chain->_swapchain_image_views_vk[i]._desc.parent_image;
		if (image) {
			CR_KILL(image);
			cr_string_free(allocator, image->head.debug_name);
			CR_RETIRE(quarantine, allocator, crgpu_image_vulkan, image);
		}
		CR_KILL(&swap_chain->_swapchain_image_views_vk[i]);
		cr_string_free(allocator, swap_chain->_swapchain_image_views_vk[i].head.debug_name);
		vkDestroyImageView(dev, swap_chain->_swapchain_image_views_vk[i]._image_view_vk, NULL);
	}
	CR_RETIRE_ARRAY(quarantine, allocator, crgpu_image_view_vulkan, swap_chain->_swapchain_image_views_vk, swap_chain->_swapchain_image_views_count);
	CR_DELETE_ARRAY(allocator, VkImage, swap_chain->_swapchain_images_vk, swap_chain->_swapchain_images_count);

	// The surface is owned by the caller — do not destroy it here.
	// The caller is responsible for calling crgpu_surface_destroy separately.
	if (swap_chain->_swapchain_vk != VK_NULL_HANDLE)
		vkDestroySwapchainKHR(dev, swap_chain->_swapchain_vk, NULL);
}


CR_RESULT crgpu_surface_create(
	crgpu_instance instance,
	void *window_handle,
	void *display_handle,
	crgpu_surface *out_surface) {
	if (!instance) return CR_RESULT_GPU_INVALID_INSTANCE;
	if (CR_STALE(instance, "crgpu_surface_create", "instance")) return CR_RESULT_GPU_INVALID_INSTANCE;
	if (!window_handle) return CR_RESULT_GPU_INVALID_WINDOW_HANDLE;
#if !defined(CARROTTUS_PLATFORM_WIN32)
	// Only Wayland/X11 surfaces need the display connection; Win32 has none
	// (crgpu.h: "Windows: unused (set to NULL)").
	if (!display_handle) return CR_RESULT_GPU_INVALID_DISPLAY_HANDLE;
#endif
	if (!out_surface) return CR_RESULT_NULL_OUTPUT_PARAMETER;

	crgpu_surface_vulkan result = {0};
	result.head.allocator = instance->head.allocator;
	CR_BIRTH_IN(&result, &instance->_quarantine);
	result._instance = *instance;

	VkResult r = VK_SUCCESS;

#if defined(CARROTTUS_PLATFORM_WIN32)
	VkWin32SurfaceCreateInfoKHR ci = {0};
	ci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
	ci.hwnd = (HWND) window_handle;
	ci.hinstance = GetModuleHandle(NULL);
	r = vkCreateWin32SurfaceKHR(instance->_instance_vk, &ci, NULL, &result._surface_vk);

#elif defined(CRGPU_PLATFORM_WAYLAND)
	VkWaylandSurfaceCreateInfoKHR ci = {0};
	ci.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
	ci.display = (struct wl_display *) display_handle;
	ci.surface = (struct wl_surface *) window_handle;
	r = vkCreateWaylandSurfaceKHR(instance->_instance_vk, &ci, NULL, &result._surface_vk);

#elif defined(CRGPU_PLATFORM_XLIB)
	VkXlibSurfaceCreateInfoKHR ci = {0};
	ci.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
	ci.dpy = (Display *) display_handle;
	ci.window = (Window)(uintptr_t) window_handle;
	r = vkCreateXlibSurfaceKHR(instance->_instance_vk, &ci, NULL, &result._surface_vk);

#else
#error "No platform defined."
#endif

	if (r != VK_SUCCESS) return CR_RESULT_API_SPECIFIC_FAILURE;

	crgpu_surface_vulkan *pResult = CR_NEW(&result.head.allocator, crgpu_surface_vulkan);
	if (!pResult) {
		vkDestroySurfaceKHR(instance->_instance_vk, result._surface_vk, NULL);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	memcpy(pResult, &result, sizeof(crgpu_surface_vulkan));
	*out_surface = pResult;
	return CR_SUCCESS;
}

void crgpu_surface_destroy(crgpu_surface surface) {
	if (!surface) return;
	if (CR_STALE(surface, "crgpu_surface_destroy", "surface")) return;
	vkDestroySurfaceKHR(
		surface->_instance._instance_vk,
		surface->_surface_vk, NULL);
	CR_KILL(surface);
	const CR_ALLOCATOR allocator = surface->head.allocator;
	cr_string_free(&allocator, surface->head.debug_name);
	CR_RETIRE(CR_QUARANTINE_OF(surface), &allocator, crgpu_surface_vulkan, surface);
}

crgpu_surface crgpu_surface_create_from_callback(
	crgpu_instance instance,
	void *user_data,
	crgpu_surface_create_fn create_fn) {
	if (!instance || !create_fn) return NULL;
	if (CR_STALE(instance, "crgpu_surface_create_from_callback", "instance")) return NULL;

	crgpu_surface_vulkan *result = CR_NEW_ZEROED(&instance->head.allocator, crgpu_surface_vulkan);
	if (!result) return NULL;

	result->head.allocator = instance->head.allocator;
	CR_BIRTH_IN(result, &instance->_quarantine);
	result->_instance = *instance;

	bool ok = create_fn(
		(void *) instance->_instance_vk,
		user_data,
		(void *) &result->_surface_vk);

	if (!ok) {
		CR_DELETE(&instance->head.allocator, crgpu_surface_vulkan, result);
		return NULL;
	}

	return result;
}


CR_RESULT crgpu_surface_get_present_scalings(
	crgpu_device device,
	crgpu_surface surface,
	uint32_t *out_scalings) {
	if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_present_scalings", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_present_scalings(device->_features, surface, out_scalings);
	if (sr != CR_SUCCESS) return sr;
	return crgpuvulkan___surface_present_scalings_internal(device, surface->_surface_vk, out_scalings);
}

CR_RESULT crgpu_surface_get_formats(
	crgpu_device device,
	crgpu_surface surface,
	uint32_t capacity,
	CRGPU_SURFACE_FORMAT *out_formats,
	uint32_t *out_count) {
	if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_formats", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_formats(device->_features, surface, capacity, out_formats, out_count);
	if (sr != CR_SUCCESS) return sr;
	CRGPU_SURFACE_FORMAT *pairs = NULL;
	uint32_t count = 0, pairsCapacity = 0;
	const CR_RESULT read = crgpuvulkan___surface_formats_internal(device, surface->_surface_vk, &pairs, &count, &pairsCapacity);
	if (read != CR_SUCCESS) return read;
	crgpu___internal_write_surface_formats(pairs, count, capacity, out_formats, out_count);
	CR_DELETE_ARRAY(&device->head.allocator, CRGPU_SURFACE_FORMAT, pairs, pairsCapacity);
	return CR_SUCCESS;
}

CR_RESULT crgpu_surface_get_present_modes(
	crgpu_device device,
	crgpu_surface surface,
	CRGPU_PRESENT_MODES *out_modes) {
	if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_present_modes", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_present_modes(device->_features, surface, out_modes);
	if (sr != CR_SUCCESS) return sr;
	return crgpuvulkan___surface_present_modes_internal(device, surface->_surface_vk, out_modes);
}

CR_RESULT crgpu_surface_get_image_count_range(
	crgpu_device device,
	crgpu_surface surface,
	uint32_t *out_min,
	uint32_t *out_max) {
	if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_surface_get_image_count_range", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT sr = crgpu___internal_check_surface_image_count_range(device->_features, surface, out_min, out_max);
	if (sr != CR_SUCCESS) return sr;
	return crgpuvulkan___surface_image_count_range_internal(device, surface->_surface_vk, out_min, out_max);
}

CR_RESULT crgpu_swap_chain_create(
	crgpu_device device,
	const crgpu_swap_chain_desc *desc,
	crgpu_swap_chain *out_swap_chain) {
	if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_swap_chain_create", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT desc_sr = crgpu___internal_check_swap_chain_desc(device->_features, desc, out_swap_chain);
	if (desc_sr != CR_SUCCESS) return desc_sr;
	uint32_t scalings = 0;
	const CR_RESULT scalings_sr = crgpuvulkan___surface_present_scalings_internal(device, desc->surface->_surface_vk, &scalings);
	if (scalings_sr != CR_SUCCESS) return scalings_sr;
	if (!(scalings & desc->present_scaling)) return CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED;
	{
		CRGPU_SURFACE_FORMAT *pairs = NULL;
		uint32_t count = 0, pairsCapacity = 0;
		const CR_RESULT read = crgpuvulkan___surface_formats_internal(device, desc->surface->_surface_vk, &pairs, &count, &pairsCapacity);
		if (read != CR_SUCCESS) return read;
		const bool taken = crgpu___internal_surface_formats_have(pairs, count, desc->format, desc->color_space);
		CR_DELETE_ARRAY(&device->head.allocator, CRGPU_SURFACE_FORMAT, pairs, pairsCapacity);
		if (!taken) return CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED;
	}
	{
		// Taken exactly or refused (card S95): no other mode is chosen.
		CRGPU_PRESENT_MODES modes = 0;
		const CR_RESULT modes_sr = crgpuvulkan___surface_present_modes_internal(device, desc->surface->_surface_vk, &modes);
		if (modes_sr != CR_SUCCESS) return modes_sr;
		if (!((modes >> desc->present_mode) & 1u)) return CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED;
	}
	{
		uint32_t least = 0, most = 0;
		const CR_RESULT range_sr = crgpuvulkan___surface_image_count_range_internal(device, desc->surface->_surface_vk, &least, &most);
		if (range_sr != CR_SUCCESS) return range_sr;
		const CR_RESULT count_sr = crgpu___internal_check_swap_chain_image_count(desc->buffer_count, least, most);
		if (count_sr != CR_SUCCESS) return count_sr;
	}

	crgpu_swap_chain_vulkan result = {0};
	result.head.allocator = device->head.allocator;
	CR_BIRTH_IN(&result, &device->_shared->quarantine);
	result._device = *((crgpu_device_vulkan *) device);
	memcpy(&result._desc, desc, sizeof(crgpu_swap_chain_desc));
	result._present_queue = (crgpu_command_queue_vulkan *) desc->queue;

	if (desc->surface) {
		result._surface_vk = desc->surface->_surface_vk;
	}

	VkResult r = VK_SUCCESS;
	if (r != VK_SUCCESS) return CR_RESULT_API_SPECIFIC_FAILURE;

	//result._desc = desc; Can't do this because of 'const'
	CR_RESULT sr = crgpuvulkan___create_swapchain_internal(&result, desc->width, desc->height, NULL);
	if (sr == CR_SUCCESS)
		sr = crgpuvulkan_create_image_views_internal(&result, result._swapchain_images_count);
	if (sr == CR_SUCCESS)
		sr = crgpuvulkan___fences_semaphores_swapchain_creation_internal(&result);
	if (sr != CR_SUCCESS) {
		crgpuvulkan___release_swap_chain_internal(&result);
		return sr;
	}

	crgpu_swap_chain_vulkan *pResult = CR_NEW(&result.head.allocator, crgpu_swap_chain_vulkan);
	if (!pResult) {
		crgpuvulkan___release_swap_chain_internal(&result);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	memcpy(pResult, &result, sizeof(crgpu_swap_chain_vulkan));
	CRGPU___LIVE_ADD(&pResult->_device._shared->live, CRGPU___OBJECT_SWAP_CHAIN);
	*out_swap_chain = pResult;
	return CR_SUCCESS;
}

void crgpu_swap_chain_destroy(crgpu_swap_chain swap_chain) {
	if (!swap_chain) return;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_destroy", "swap_chain")) return;
	CRGPU___LIVE_REMOVE(&swap_chain->_device._shared->live, CRGPU___OBJECT_SWAP_CHAIN);
	// Dead first: what it releases goes to the quarantine with it.
	CR_KILL(swap_chain);
	crgpuvulkan___release_swap_chain_internal(swap_chain);
	const CR_ALLOCATOR allocator = swap_chain->head.allocator;
	cr_string_free(&allocator, swap_chain->head.debug_name);
	CR_RETIRE(CR_QUARANTINE_OF(swap_chain), &allocator, crgpu_swap_chain_vulkan, swap_chain);
}


CR_RESULT crgpu_swap_chain_get_desc(
	crgpu_swap_chain swap_chain,
	crgpu_swap_chain_desc *out_desc) {
	if (!swap_chain) return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_get_desc", "swap_chain")) return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (!out_desc) return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_desc = ((crgpu_swap_chain_vulkan *) swap_chain)->_desc;
	out_desc->base = cr_struct_base(CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC);
	return CR_SUCCESS;
}

uint32_t crgpu_swap_chain_acquire_next_image(crgpu_swap_chain swap_chain) {
	if (!swap_chain) return CR_UINT32_MAX;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_acquire_next_image", "swap_chain")) return CR_UINT32_MAX;
	VkDevice device = swap_chain->_device._logical_device_vk;

	// Wait for the fence of the current frame slot, so we don't overwrite
	// GPU resources that are still in flight.
	vkWaitForFences(device, 1, &swap_chain->_in_flight_fences_vk[swap_chain->_current_frame],
	                VK_TRUE, CR_UINT64_MAX);

	// Ask the driver for the next available swapchain image.
	// Signals _image_available_semaphores[_current_frame] when the image is ready.
	VkResult result = vkAcquireNextImageKHR(
		device,
		swap_chain->_swapchain_vk,
		CR_UINT64_MAX, // No timeout — block until an image is available
		swap_chain->_image_available_semaphores[swap_chain->_current_frame],
		VK_NULL_HANDLE,
		&swap_chain->_current_image_index);

	if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
		// Caller should handle swap chain recreation on VK_ERROR_OUT_OF_DATE_KHR.
		// Do NOT reset the fence here: _current_frame only advances on a
		// successful present (see below), so a caller that bails out on a
		// failed acquire submits nothing that
		// would ever re-signal this fence. Resetting it unconditionally,
		// before knowing the acquire would succeed, left it permanently
		// unsignaled the moment a resize made the swap chain go out of
		// date — and the very next acquire's wait above would then block
		// forever on that same fence, freezing the render thread.
		return CR_UINT32_MAX;
	}

	// Only reset now that we know real work is about to be submitted for
	// this frame, which will eventually re-signal the fence.
	vkResetFences(device, 1, &swap_chain->_in_flight_fences_vk[swap_chain->_current_frame]);

	return swap_chain->_current_image_index;
}

CR_RESULT crgpu_swap_chain_present(crgpu_swap_chain swap_chain, const crgpu_present_desc *desc) {
	if (!swap_chain) return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_present", "swap_chain")) return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	const CR_RESULT desc_sr = crgpu___internal_check_present_desc(desc);
	if (desc_sr != CR_SUCCESS) return desc_sr;

	// Tell the presentation engine to display _current_image_index.
	// Wait on _render_finished_semaphores[_current_image_index] — indexed by
	// swapchain image, not frame-in-flight slot, since this semaphore is
	// specifically what the present engine consumes for this image.
	VkSemaphore waitSemaphores[] = {
		swap_chain->_render_finished_semaphores[swap_chain->_current_image_index]
	};

	VkPresentInfoKHR presentInfo = {0};
	presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
	presentInfo.waitSemaphoreCount = 1;
	presentInfo.pWaitSemaphores = waitSemaphores;
	presentInfo.swapchainCount = 1;
	presentInfo.pSwapchains = &swap_chain->_swapchain_vk;
	presentInfo.pImageIndices = &swap_chain->_current_image_index;
	presentInfo.pResults = NULL; // Optional per-swapchain result

	// Present against the queue given as crgpu_swap_chain_desc::queue at
	// creation, not a freshly re-derived "the graphics queue" guess - the
	// caller is required to have submitted this frame's rendering there too.
	// A use of the queue like a submit: the caller's to synchronize.
	crgpuvulkan___queue_enter(swap_chain->_present_queue);
	const VkResult r = vkQueuePresentKHR(swap_chain->_present_queue->_queue_vk, &presentInfo);
	crgpuvulkan___queue_leave(swap_chain->_present_queue);

	// Advance the frame-in-flight cursor: the frame's semaphore waits were
	// consumed whatever the result (VK_KHR_swapchain), short of a lost device.
	swap_chain->_current_frame = (swap_chain->_current_frame + 1) % swap_chain->_max_frames_in_flight;

	// Vulkan's present result, translated (card S11 d); SUBOPTIMAL presented.
	switch (r) {
		case VK_SUCCESS:
		case VK_SUBOPTIMAL_KHR: return CR_SUCCESS;
		case VK_ERROR_OUT_OF_DATE_KHR: return CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE;
		case VK_ERROR_SURFACE_LOST_KHR: return CR_RESULT_GPU_SURFACE_LOST;
		case VK_ERROR_DEVICE_LOST: return CR_RESULT_GPU_DEVICE_LOST;
		default: return CR_RESULT_API_SPECIFIC_FAILURE;
	}
}

crgpu_image_view crgpu_swap_chain_get_image_view(
	crgpu_swap_chain swap_chain,
	uint32_t image_index) {
	if (!swap_chain) return NULL;
	if (CR_STALE(swap_chain, "crgpu_swap_chain_get_image_view", "swap_chain")) return NULL;
	if (image_index >= swap_chain->_swapchain_image_views_count) return NULL;
	return &swap_chain->_swapchain_image_views_vk[image_index];
}

#if __cplusplus
}
#endif

#endif // CRGPU_COMPILE_VULKAN_API
