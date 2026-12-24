//
// Created by nathanmoore on 5/16/26.
//

/**
 * @file crgpu.h
 * @brief Carrottus GPU: one C interface over the Vulkan, Direct3D 12 and Metal
 * graphics APIs.
 *
 * Every object is an opaque handle the caller creates, owns and destroys.
 * Functions that can fail return a CR_RESULT (see crcore.h); the
 * `crgpu_command_list_*` functions record into a command list and most
 * return nothing; the few whose arguments a check can refuse (the copies
 * between buffers and images, the acceleration structures' builds and
 * copies) return a CR_RESULT and record nothing on a refusal.
 *
 * @par Threads
 * The library rule holds (@ref cr_threads "Threads", crcore.h): every
 * handle - an instance, a device, a queue, a command allocator, a command
 * list, a swap chain - is used by one caller at a time, on every backend,
 * whatever the graphics API underneath would allow. A `crgpu_command_list_*` call
 * is a use of the command list it records into. What Carrottus GPU keeps behind
 * the handles (an adapter's one device, a device's descriptor budget, the
 * bindless table, D3D12's shared descriptor heaps) it guards itself. The
 * calls that may overlap others on one object say so with `Thread:`.
 *
 * The device's pipeline-making calls are such an exception (since 0.7.0,
 * card S100): crgpu_shader_module_create(),
 * crgpu_descriptor_set_layout_create(), crgpu_sampler_create(),
 * crgpu_graphics_pipeline_create(), crgpu_compute_pipeline_create() and
 * their five destroys. Each may overlap any call on the same device, and on
 * any object made from it, except crgpu_device_destroy(): the others of
 * these calls on any number of threads, a recording, a submission, a wait, a
 * present, cr_debug_name_set() on the device, every other device call. So a
 * driver's compile may run on a thread of the caller's while another records
 * and submits. Three rules go with it, on every backend:
 * - The objects a call reads are the caller's to keep alive and unchanged
 *   until it returns (the caller orders the return before a destroy: a
 *   fence, a lock, a join): `desc` and what it points to, and for a
 *   pipeline the modules and layouts it names. Any number of calls may
 *   read one module or layout at once (two pipelines made from one vertex
 *   module). A pipeline create naming a layout may overlap
 *   crgpu_descriptor_set_create() and crgpu_device_update_descriptor_sets()
 *   with sets of that layout, and any other call on its modules and
 *   layouts but their destroys; those two stay ordered with each other as
 *   device calls. A destroy of an object a call is reading is undefined and
 *   not checked, as any use of a destroyed handle is. A pipeline needs no
 *   module once made, so a module may be destroyed after the pipelines made
 *   from it; a layout keeps its own rule
 *   (crgpu_descriptor_set_layout_destroy()).
 * - Each object such a call makes or destroys is still used by one caller
 *   at a time: the handle a create returns, and the handle a destroy
 *   takes, which no other call may be using.
 * - What the calls share behind the handles is Carrottus GPU's to guard
 *   (a Debug build's count of live objects and its quarantine of destroyed
 *   blocks), and no lock of Carrottus GPU's is held while the graphics API
 *   compiles or while the caller's allocator is called. A failure on one
 *   thread changes nothing another thread sees: the failed call leaves no
 *   handle and nothing taken, as every create's.
 *
 * The caller's CR_ALLOCATOR is then called from several threads at once, as
 * crcore.h already allows; an allocator that can't take it is kept to one
 * thread by the caller (crcore.h, the allocator's rules). These calls never
 * return CR_RESULT_GPU_DEVICE_LOST: on a lost device a create may succeed,
 * or fail with a result it lists (CR_RESULT_API_SPECIFIC_FAILURE,
 * CR_RESULT_OUT_OF_MEMORY; on Metal a module's
 * CR_RESULT_GPU_INVALID_SHADER_CODE), and the loss is reported by the calls
 * that list it. Carrottus GPU keeps nothing one create writes and another
 * reads; but a device the graphics API loses during one thread's call (a
 * driver's fault in a compile among the causes) is lost for every thread. A
 * Debug build's overlap check (today a queue's only) never opens on these
 * calls, as on any call marked `Thread:`.
 */

#ifndef CARROTTUS_CRGPU_H
#define CARROTTUS_CRGPU_H

#include "crcore.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {

#endif // __cplusplus

#if CRGPU_COMPILE_VULKAN_API
#endif

#if CRGPU_COMPILE_D3D12_API
#endif

#if CRGPU_COMPILE_METAL_API
#endif

/**
 * @brief Pixel and vertex-attribute data format.
 *
 * Numbered like DXGI_FORMAT, where DXGI has the format; a format DXGI lacks
 * is numbered from 1000 (ASTC), past any value DXGI uses. Only appended to.
 */
typedef uint32_t CRGPU_FORMAT;
enum {
	CRGPU_FORMAT_UNKNOWN                    = 0, /**< No format. */
	CRGPU_FORMAT_R32G32B32A32_TYPELESS      = 1, /**< DXGI_FORMAT_R32G32B32A32_TYPELESS. */
	CRGPU_FORMAT_R32G32B32A32_FLOAT         = 2, /**< DXGI_FORMAT_R32G32B32A32_FLOAT. */
	CRGPU_FORMAT_R32G32B32A32_UINT          = 3, /**< DXGI_FORMAT_R32G32B32A32_UINT. */
	CRGPU_FORMAT_R32G32B32A32_SINT          = 4, /**< DXGI_FORMAT_R32G32B32A32_SINT. */
	CRGPU_FORMAT_R32G32B32_TYPELESS         = 5, /**< DXGI_FORMAT_R32G32B32_TYPELESS. */
	CRGPU_FORMAT_R32G32B32_FLOAT            = 6, /**< DXGI_FORMAT_R32G32B32_FLOAT. */
	CRGPU_FORMAT_R32G32B32_UINT             = 7, /**< DXGI_FORMAT_R32G32B32_UINT. */
	CRGPU_FORMAT_R32G32B32_SINT             = 8, /**< DXGI_FORMAT_R32G32B32_SINT. */
	CRGPU_FORMAT_R16G16B16A16_TYPELESS      = 9, /**< DXGI_FORMAT_R16G16B16A16_TYPELESS. */
	CRGPU_FORMAT_R16G16B16A16_FLOAT         = 10, /**< DXGI_FORMAT_R16G16B16A16_FLOAT. */
	CRGPU_FORMAT_R16G16B16A16_UNORM         = 11, /**< DXGI_FORMAT_R16G16B16A16_UNORM. */
	CRGPU_FORMAT_R16G16B16A16_UINT          = 12, /**< DXGI_FORMAT_R16G16B16A16_UINT. */
	CRGPU_FORMAT_R16G16B16A16_SNORM         = 13, /**< DXGI_FORMAT_R16G16B16A16_SNORM. */
	CRGPU_FORMAT_R16G16B16A16_SINT          = 14, /**< DXGI_FORMAT_R16G16B16A16_SINT. */
	CRGPU_FORMAT_R32G32_TYPELESS            = 15, /**< DXGI_FORMAT_R32G32_TYPELESS. */
	CRGPU_FORMAT_R32G32_FLOAT               = 16, /**< DXGI_FORMAT_R32G32_FLOAT. */
	CRGPU_FORMAT_R32G32_UINT                = 17, /**< DXGI_FORMAT_R32G32_UINT. */
	CRGPU_FORMAT_R32G32_SINT                = 18, /**< DXGI_FORMAT_R32G32_SINT. */
	CRGPU_FORMAT_R32G8X24_TYPELESS          = 19, /**< DXGI_FORMAT_R32G8X24_TYPELESS. */
	CRGPU_FORMAT_D32_FLOAT_S8X24_UINT       = 20, /**< DXGI_FORMAT_D32_FLOAT_S8X24_UINT. */
	CRGPU_FORMAT_R32_FLOAT_X8X24_TYPELESS   = 21, /**< DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS. */
	CRGPU_FORMAT_X32_TYPELESS_G8X24_UINT    = 22, /**< DXGI_FORMAT_X32_TYPELESS_G8X24_UINT. */
	CRGPU_FORMAT_R10G10B10A2_TYPELESS       = 23, /**< DXGI_FORMAT_R10G10B10A2_TYPELESS. */
	CRGPU_FORMAT_R10G10B10A2_UNORM          = 24, /**< DXGI_FORMAT_R10G10B10A2_UNORM. */
	CRGPU_FORMAT_R10G10B10A2_UINT           = 25, /**< DXGI_FORMAT_R10G10B10A2_UINT. */
	CRGPU_FORMAT_R11G11B10_FLOAT            = 26, /**< DXGI_FORMAT_R11G11B10_FLOAT. */
	CRGPU_FORMAT_R8G8B8A8_TYPELESS          = 27, /**< DXGI_FORMAT_R8G8B8A8_TYPELESS. */
	CRGPU_FORMAT_R8G8B8A8_UNORM             = 28, /**< DXGI_FORMAT_R8G8B8A8_UNORM. */
	CRGPU_FORMAT_R8G8B8A8_UNORM_SRGB        = 29, /**< DXGI_FORMAT_R8G8B8A8_UNORM_SRGB. */
	CRGPU_FORMAT_R8G8B8A8_UINT              = 30, /**< DXGI_FORMAT_R8G8B8A8_UINT. */
	CRGPU_FORMAT_R8G8B8A8_SNORM             = 31, /**< DXGI_FORMAT_R8G8B8A8_SNORM. */
	CRGPU_FORMAT_R8G8B8A8_SINT              = 32, /**< DXGI_FORMAT_R8G8B8A8_SINT. */
	CRGPU_FORMAT_R16G16_TYPELESS            = 33, /**< DXGI_FORMAT_R16G16_TYPELESS. */
	CRGPU_FORMAT_R16G16_FLOAT               = 34, /**< DXGI_FORMAT_R16G16_FLOAT. */
	CRGPU_FORMAT_R16G16_UNORM               = 35, /**< DXGI_FORMAT_R16G16_UNORM. */
	CRGPU_FORMAT_R16G16_UINT                = 36, /**< DXGI_FORMAT_R16G16_UINT. */
	CRGPU_FORMAT_R16G16_SNORM               = 37, /**< DXGI_FORMAT_R16G16_SNORM. */
	CRGPU_FORMAT_R16G16_SINT                = 38, /**< DXGI_FORMAT_R16G16_SINT. */
	CRGPU_FORMAT_R32_TYPELESS               = 39, /**< DXGI_FORMAT_R32_TYPELESS. */
	CRGPU_FORMAT_D32_FLOAT                  = 40, /**< DXGI_FORMAT_D32_FLOAT. */
	CRGPU_FORMAT_R32_FLOAT                  = 41, /**< DXGI_FORMAT_R32_FLOAT. */
	CRGPU_FORMAT_R32_UINT                   = 42, /**< DXGI_FORMAT_R32_UINT. */
	CRGPU_FORMAT_R32_SINT                   = 43, /**< DXGI_FORMAT_R32_SINT. */
	CRGPU_FORMAT_R24G8_TYPELESS             = 44, /**< DXGI_FORMAT_R24G8_TYPELESS. */
	CRGPU_FORMAT_D24_UNORM_S8_UINT          = 45, /**< DXGI_FORMAT_D24_UNORM_S8_UINT. */
	CRGPU_FORMAT_R24_UNORM_X8_TYPELESS      = 46, /**< DXGI_FORMAT_R24_UNORM_X8_TYPELESS. */
	CRGPU_FORMAT_X24_TYPELESS_G8_UINT       = 47, /**< DXGI_FORMAT_X24_TYPELESS_G8_UINT. */
	CRGPU_FORMAT_R8G8_TYPELESS              = 48, /**< DXGI_FORMAT_R8G8_TYPELESS. */
	CRGPU_FORMAT_R8G8_UNORM                 = 49, /**< DXGI_FORMAT_R8G8_UNORM. */
	CRGPU_FORMAT_R8G8_UINT                  = 50, /**< DXGI_FORMAT_R8G8_UINT. */
	CRGPU_FORMAT_R8G8_SNORM                 = 51, /**< DXGI_FORMAT_R8G8_SNORM. */
	CRGPU_FORMAT_R8G8_SINT                  = 52, /**< DXGI_FORMAT_R8G8_SINT. */
	CRGPU_FORMAT_R16_TYPELESS               = 53, /**< DXGI_FORMAT_R16_TYPELESS. */
	CRGPU_FORMAT_R16_FLOAT                  = 54, /**< DXGI_FORMAT_R16_FLOAT. */
	CRGPU_FORMAT_D16_UNORM                  = 55, /**< DXGI_FORMAT_D16_UNORM. */
	CRGPU_FORMAT_R16_UNORM                  = 56, /**< DXGI_FORMAT_R16_UNORM. */
	CRGPU_FORMAT_R16_UINT                   = 57, /**< DXGI_FORMAT_R16_UINT. */
	CRGPU_FORMAT_R16_SNORM                  = 58, /**< DXGI_FORMAT_R16_SNORM. */
	CRGPU_FORMAT_R16_SINT                   = 59, /**< DXGI_FORMAT_R16_SINT. */
	CRGPU_FORMAT_R8_TYPELESS                = 60, /**< DXGI_FORMAT_R8_TYPELESS. */
	CRGPU_FORMAT_R8_UNORM                   = 61, /**< DXGI_FORMAT_R8_UNORM. */
	CRGPU_FORMAT_R8_UINT                    = 62, /**< DXGI_FORMAT_R8_UINT. */
	CRGPU_FORMAT_R8_SNORM                   = 63, /**< DXGI_FORMAT_R8_SNORM. */
	CRGPU_FORMAT_R8_SINT                    = 64, /**< DXGI_FORMAT_R8_SINT. */
	CRGPU_FORMAT_A8_UNORM                   = 65, /**< DXGI_FORMAT_A8_UNORM. */
	CRGPU_FORMAT_R1_UNORM                   = 66, /**< DXGI_FORMAT_R1_UNORM. */
	CRGPU_FORMAT_R9G9B9E5_SHAREDEXP         = 67, /**< DXGI_FORMAT_R9G9B9E5_SHAREDEXP. */
	CRGPU_FORMAT_R8G8_B8G8_UNORM            = 68, /**< DXGI_FORMAT_R8G8_B8G8_UNORM. */
	CRGPU_FORMAT_G8R8_G8B8_UNORM            = 69, /**< DXGI_FORMAT_G8R8_G8B8_UNORM. */
	CRGPU_FORMAT_BC1_TYPELESS               = 70, /**< DXGI_FORMAT_BC1_TYPELESS. */
	CRGPU_FORMAT_BC1_UNORM                  = 71, /**< DXGI_FORMAT_BC1_UNORM. */
	CRGPU_FORMAT_BC1_UNORM_SRGB             = 72, /**< DXGI_FORMAT_BC1_UNORM_SRGB. */
	CRGPU_FORMAT_BC2_TYPELESS               = 73, /**< DXGI_FORMAT_BC2_TYPELESS. */
	CRGPU_FORMAT_BC2_UNORM                  = 74, /**< DXGI_FORMAT_BC2_UNORM. */
	CRGPU_FORMAT_BC2_UNORM_SRGB             = 75, /**< DXGI_FORMAT_BC2_UNORM_SRGB. */
	CRGPU_FORMAT_BC3_TYPELESS               = 76, /**< DXGI_FORMAT_BC3_TYPELESS. */
	CRGPU_FORMAT_BC3_UNORM                  = 77, /**< DXGI_FORMAT_BC3_UNORM. */
	CRGPU_FORMAT_BC3_UNORM_SRGB             = 78, /**< DXGI_FORMAT_BC3_UNORM_SRGB. */
	CRGPU_FORMAT_BC4_TYPELESS               = 79, /**< DXGI_FORMAT_BC4_TYPELESS. */
	CRGPU_FORMAT_BC4_UNORM                  = 80, /**< DXGI_FORMAT_BC4_UNORM. */
	CRGPU_FORMAT_BC4_SNORM                  = 81, /**< DXGI_FORMAT_BC4_SNORM. */
	CRGPU_FORMAT_BC5_TYPELESS               = 82, /**< DXGI_FORMAT_BC5_TYPELESS. */
	CRGPU_FORMAT_BC5_UNORM                  = 83, /**< DXGI_FORMAT_BC5_UNORM. */
	CRGPU_FORMAT_BC5_SNORM                  = 84, /**< DXGI_FORMAT_BC5_SNORM. */
	CRGPU_FORMAT_B5G6R5_UNORM               = 85, /**< DXGI_FORMAT_B5G6R5_UNORM. */
	CRGPU_FORMAT_B5G5R5A1_UNORM             = 86, /**< DXGI_FORMAT_B5G5R5A1_UNORM. */
	CRGPU_FORMAT_B8G8R8A8_UNORM             = 87, /**< DXGI_FORMAT_B8G8R8A8_UNORM. */
	CRGPU_FORMAT_B8G8R8X8_UNORM             = 88, /**< DXGI_FORMAT_B8G8R8X8_UNORM. */
	CRGPU_FORMAT_R10G10B10_XR_BIAS_A2_UNORM = 89, /**< DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM. */
	CRGPU_FORMAT_B8G8R8A8_TYPELESS          = 90, /**< DXGI_FORMAT_B8G8R8A8_TYPELESS. */
	CRGPU_FORMAT_B8G8R8A8_UNORM_SRGB        = 91, /**< DXGI_FORMAT_B8G8R8A8_UNORM_SRGB. */
	CRGPU_FORMAT_B8G8R8X8_TYPELESS          = 92, /**< DXGI_FORMAT_B8G8R8X8_TYPELESS. */
	CRGPU_FORMAT_B8G8R8X8_UNORM_SRGB        = 93, /**< DXGI_FORMAT_B8G8R8X8_UNORM_SRGB. */
	CRGPU_FORMAT_BC6H_TYPELESS              = 94, /**< DXGI_FORMAT_BC6H_TYPELESS. */
	CRGPU_FORMAT_BC6H_UF16                  = 95, /**< DXGI_FORMAT_BC6H_UF16. */
	CRGPU_FORMAT_BC6H_SF16                  = 96, /**< DXGI_FORMAT_BC6H_SF16. */
	CRGPU_FORMAT_BC7_TYPELESS               = 97, /**< DXGI_FORMAT_BC7_TYPELESS. */
	CRGPU_FORMAT_BC7_UNORM                  = 98, /**< DXGI_FORMAT_BC7_UNORM. */
	CRGPU_FORMAT_BC7_UNORM_SRGB             = 99, /**< DXGI_FORMAT_BC7_UNORM_SRGB. */
	CRGPU_FORMAT_AYUV                       = 100, /**< DXGI_FORMAT_AYUV. */
	CRGPU_FORMAT_Y410                       = 101, /**< DXGI_FORMAT_Y410. */
	CRGPU_FORMAT_Y416                       = 102, /**< DXGI_FORMAT_Y416. */
	CRGPU_FORMAT_NV12                       = 103, /**< DXGI_FORMAT_NV12. */
	CRGPU_FORMAT_P010                       = 104, /**< DXGI_FORMAT_P010. */
	CRGPU_FORMAT_P016                       = 105, /**< DXGI_FORMAT_P016. */
	CRGPU_FORMAT_420_OPAQUE                 = 106, /**< DXGI_FORMAT_420_OPAQUE. */
	CRGPU_FORMAT_YUY2                       = 107, /**< DXGI_FORMAT_YUY2. */
	CRGPU_FORMAT_Y210                       = 108, /**< DXGI_FORMAT_Y210. */
	CRGPU_FORMAT_Y216                       = 109, /**< DXGI_FORMAT_Y216. */
	CRGPU_FORMAT_NV11                       = 110, /**< DXGI_FORMAT_NV11. */
	CRGPU_FORMAT_AI44                       = 111, /**< DXGI_FORMAT_AI44. */
	CRGPU_FORMAT_IA44                       = 112, /**< DXGI_FORMAT_IA44. */
	CRGPU_FORMAT_P8                         = 113, /**< DXGI_FORMAT_P8. */
	CRGPU_FORMAT_A8P8                       = 114, /**< DXGI_FORMAT_A8P8. */
	CRGPU_FORMAT_B4G4R4A4_UNORM             = 115, /**< DXGI_FORMAT_B4G4R4A4_UNORM. */

	CRGPU_FORMAT_P208 = 130, /**< DXGI_FORMAT_P208. */
	CRGPU_FORMAT_V208 = 131, /**< DXGI_FORMAT_V208. */
	CRGPU_FORMAT_V408 = 132, /**< DXGI_FORMAT_V408. */

	/*
	 * ASTC LDR: every 2D block size, each UNORM and sRGB, in Vulkan's order.
	 * A block is 16 bytes whatever its size. Sampled on a device created
	 * with CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR; never on D3D12, which
	 * has no ASTC. Metal: MTLPixelFormatASTC_<w>x<h>_LDR and _sRGB. Vulkan:
	 * VK_FORMAT_ASTC_<w>x<h>_UNORM_BLOCK and _SRGB_BLOCK. Since 0.4.0.
	 */
	CRGPU_FORMAT_ASTC_4X4_UNORM        = 1000, /**< ASTC LDR, 4x4 texels a block, linear. */
	CRGPU_FORMAT_ASTC_4X4_UNORM_SRGB   = 1001, /**< ASTC LDR, 4x4, sRGB-encoded colour. */
	CRGPU_FORMAT_ASTC_5X4_UNORM        = 1002, /**< ASTC LDR, 5x4 (5 wide, 4 tall), linear. */
	CRGPU_FORMAT_ASTC_5X4_UNORM_SRGB   = 1003, /**< ASTC LDR, 5x4, sRGB. */
	CRGPU_FORMAT_ASTC_5X5_UNORM        = 1004, /**< ASTC LDR, 5x5, linear. */
	CRGPU_FORMAT_ASTC_5X5_UNORM_SRGB   = 1005, /**< ASTC LDR, 5x5, sRGB. */
	CRGPU_FORMAT_ASTC_6X5_UNORM        = 1006, /**< ASTC LDR, 6x5, linear. */
	CRGPU_FORMAT_ASTC_6X5_UNORM_SRGB   = 1007, /**< ASTC LDR, 6x5, sRGB. */
	CRGPU_FORMAT_ASTC_6X6_UNORM        = 1008, /**< ASTC LDR, 6x6, linear. */
	CRGPU_FORMAT_ASTC_6X6_UNORM_SRGB   = 1009, /**< ASTC LDR, 6x6, sRGB. */
	CRGPU_FORMAT_ASTC_8X5_UNORM        = 1010, /**< ASTC LDR, 8x5, linear. */
	CRGPU_FORMAT_ASTC_8X5_UNORM_SRGB   = 1011, /**< ASTC LDR, 8x5, sRGB. */
	CRGPU_FORMAT_ASTC_8X6_UNORM        = 1012, /**< ASTC LDR, 8x6, linear. */
	CRGPU_FORMAT_ASTC_8X6_UNORM_SRGB   = 1013, /**< ASTC LDR, 8x6, sRGB. */
	CRGPU_FORMAT_ASTC_8X8_UNORM        = 1014, /**< ASTC LDR, 8x8, linear. */
	CRGPU_FORMAT_ASTC_8X8_UNORM_SRGB   = 1015, /**< ASTC LDR, 8x8, sRGB. */
	CRGPU_FORMAT_ASTC_10X5_UNORM       = 1016, /**< ASTC LDR, 10x5, linear. */
	CRGPU_FORMAT_ASTC_10X5_UNORM_SRGB  = 1017, /**< ASTC LDR, 10x5, sRGB. */
	CRGPU_FORMAT_ASTC_10X6_UNORM       = 1018, /**< ASTC LDR, 10x6, linear. */
	CRGPU_FORMAT_ASTC_10X6_UNORM_SRGB  = 1019, /**< ASTC LDR, 10x6, sRGB. */
	CRGPU_FORMAT_ASTC_10X8_UNORM       = 1020, /**< ASTC LDR, 10x8, linear. */
	CRGPU_FORMAT_ASTC_10X8_UNORM_SRGB  = 1021, /**< ASTC LDR, 10x8, sRGB. */
	CRGPU_FORMAT_ASTC_10X10_UNORM      = 1022, /**< ASTC LDR, 10x10, linear. */
	CRGPU_FORMAT_ASTC_10X10_UNORM_SRGB = 1023, /**< ASTC LDR, 10x10, sRGB. */
	CRGPU_FORMAT_ASTC_12X10_UNORM      = 1024, /**< ASTC LDR, 12x10, linear. */
	CRGPU_FORMAT_ASTC_12X10_UNORM_SRGB = 1025, /**< ASTC LDR, 12x10, sRGB. */
	CRGPU_FORMAT_ASTC_12X12_UNORM      = 1026, /**< ASTC LDR, 12x12, linear. */
	CRGPU_FORMAT_ASTC_12X12_UNORM_SRGB = 1027, /**< ASTC LDR, 12x12, sRGB. */

	CRGPU_FORMAT_FORCE_UINT = -1 /**< 0xffffffff */
};

/**
 * @brief Returns the size of one pixel of a format, in bits.
 *
 * Divide the result by 8 for the size in bytes. A block-compressed BC
 * format gives its average over the block's 16 texels (4 or 8); an ASTC
 * format gives 0, having no whole number of bits to a texel in general (a
 * 5x4 block is 6.4). crgpu_format_get_texel_block() describes a block, and
 * is what a copy's layout is worked out from.
 *
 * @param[in] fmt Format to query.
 *
 * @return Bits per pixel, or 0 if `fmt` is not a format with a known whole
 *         pixel size.
 */
uint32_t crgpu_format_get_bit_count(CRGPU_FORMAT fmt);

/**
 * @brief Says how a format's data is laid out in blocks of texels: the
 * smallest unit an image of it is copied in.
 *
 * A block-compressed format's block is its compression block (BC: 4 x 4
 * texels in 8 or 16 bytes; ASTC: its size, in 16 bytes). An uncompressed
 * format's block is one texel, of its bytes. A row of an image's level in a
 * copy is a row of blocks: ceil(width / block width) blocks of `bytes`
 * each; a level has ceil(height / block height) such rows. Vulkan's "texel
 * block": its size and extent.
 *
 * Checks `format` first, then each output in order; nothing is written on a
 * refusal.
 *
 * Thread: any, at any time; it reads nothing but `format`. Since 0.4.0.
 *
 * @param[in]  format     Format to describe.
 * @param[out] out_width  Receives the block's width in texels: 1 for a
 *                        single-texel format, 2 for a packed 4:2:2 one, 4
 *                        for BC, the size's first number for ASTC.
 * @param[out] out_height Receives the block's height in texels.
 * @param[out] out_bytes  Receives a block's bytes: the texel's for an
 *                        uncompressed format, 8 (BC1, BC4) or 16 (the
 *                        other BC formats, every ASTC format).
 *
 * @retval CR_SUCCESS The three outputs were written. Every named format but
 *         those below has a block: a texel of whole bytes is a 1 x 1 block
 *         (CRGPU_FORMAT_B4G4R4A4_UNORM 2 bytes, CRGPU_FORMAT_AYUV and _Y410
 *         4, _Y416 8, _AI44, _IA44 and _P8 1, _A8P8 2), and a packed 4:2:2
 *         format a 2 x 1 block, Vulkan's texel block of the matching _422
 *         format: CRGPU_FORMAT_R8G8_B8G8_UNORM, _G8R8_G8B8_UNORM and _YUY2
 *         of 4 bytes, _Y210 and _Y216 of 8.
 * @retval CR_RESULT_GPU_INVALID_FORMAT `format` is CRGPU_FORMAT_UNKNOWN, a
 *         value CRGPU_FORMAT doesn't name, CRGPU_FORMAT_R1_UNORM (a texel of
 *         one bit), or a planar format (CRGPU_FORMAT_NV12, _P010, _P016,
 *         _420_OPAQUE, _NV11, _P208, _V208, _V408), whose planes no one block
 *         describes. Nothing is written.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER An output is NULL. Nothing is
 *         written.
 */
CR_RESULT crgpu_format_get_texel_block(
    CRGPU_FORMAT format,
    uint32_t *out_width,
    uint32_t *out_height,
    uint32_t *out_bytes);

/**
 * @brief Looks up a format by its name.
 *
 * @param[in] fmt_str Null-terminated format name.
 *
 * @return The matching CRGPU_FORMAT, or CRGPU_FORMAT_UNKNOWN if `fmt_str`
 *         is NULL or does not match a known format name.
 */
CRGPU_FORMAT crgpu_format_from_string(const char *fmt_str);

/** Opaque handle to a Carrottus GPU instance: one connection to the compiled-in graphics API. */
typedef struct crgpu_instance_t *crgpu_instance;
/** Opaque handle to a GPU the graphics API lists: what it is and what it can
 * do. Owned by the instance; listing one creates nothing on it. */
typedef struct crgpu_adapter_t *crgpu_adapter;
/** Opaque handle to a device: the caller's connection to one adapter, with
 * the features and queues it asked for. */
typedef struct crgpu_device_t *crgpu_device;
/** Opaque handle to a GPU buffer. */
typedef struct crgpu_buffer_t *crgpu_buffer;
/** Opaque handle to a view of a range of a buffer. */
typedef struct crgpu_buffer_view_t *crgpu_buffer_view;
/** Opaque handle to a GPU image (texture). */
typedef struct crgpu_image_t *crgpu_image;
/** Opaque handle to a view of an image's subresources. */
typedef struct crgpu_image_view_t *crgpu_image_view;
/** Opaque handle to a heap: one device allocation buffers and images are placed in. */
typedef struct crgpu_heap_t *crgpu_heap;
/** Opaque handle to a graphics pipeline. */
typedef struct crgpu_graphics_pipeline_t *crgpu_graphics_pipeline;
/** Opaque handle to a command list. */
typedef struct crgpu_command_list_t *crgpu_command_list;
/** Opaque handle to a command allocator, the memory command lists record into. */
typedef struct crgpu_command_allocator_t *crgpu_command_allocator;
/** Opaque handle to a command queue. */
typedef struct crgpu_command_queue_t *crgpu_command_queue;
/** Opaque handle to a swap chain. */
typedef struct crgpu_swap_chain_t *crgpu_swap_chain;
/** Opaque handle to a shader module. */
typedef struct crgpu_shader_module_t *crgpu_shader_module;
/** Opaque handle to a compute pipeline. */
typedef struct crgpu_compute_pipeline_t *crgpu_compute_pipeline;
/** Opaque handle to a window surface a swap chain presents to. */
typedef struct crgpu_surface_t *crgpu_surface;
/** Opaque handle to a fence, for CPU-to-GPU synchronization. */
typedef struct crgpu_fence_t *crgpu_fence;
/** Opaque handle to a set of GPU timestamps, written as rendering passes start and end. */
typedef struct crgpu_timestamp_set_t *crgpu_timestamp_set;
/** Opaque handle to a descriptor set layout. */
typedef struct crgpu_descriptor_set_layout_t *crgpu_descriptor_set_layout;
/** Opaque handle to a descriptor pool. */
typedef struct crgpu_descriptor_pool_t *crgpu_descriptor_pool;
/** Opaque handle to a descriptor set. */
typedef struct crgpu_descriptor_set_t *crgpu_descriptor_set;
/** Opaque handle to a pipeline layout. */
typedef struct crgpu_pipeline_layout_t *crgpu_pipeline_layout;
/** Opaque handle to an acceleration structure: a bottom level (triangles or
 * AABBs) or a top level (instances of bottom levels). Declared on every
 * backend, so a struct can name it; its calls exist only with
 * CRGPU_EXT_RAY_QUERY. */
typedef struct crgpu_acceleration_structure_t *crgpu_acceleration_structure;

/**
 * @brief The graphics API a build of Carrottus GPU runs on.
 *
 * A build compiles in exactly one backend; crgpu_instance_get_native_gpu_api()
 * reports which.
 */
typedef uint32_t CRGPU_NATIVE_API;

/**
 * @name Supported Graphics APIs
 * @anchor CRGPU_API_Constants
 *
 * The graphics APIs Carrottus GPU has a backend for.
 */
/** @{ */
enum {
	/**
	 * Placeholder representing an uninitialized, unsupported, or invalid
	 * graphics API.
	 */
	CRGPU_NATIVE_API_NONE = 0,

	/** Vulkan. */
	CRGPU_NATIVE_API_VULKAN = 1,

	/** Direct3D 12. */
	CRGPU_NATIVE_API_D3D12 = 2,

	/** Metal. */
	CRGPU_NATIVE_API_METAL = 3
};

/** @} */

/**
 * @brief What the caller decides when creating a Carrottus GPU instance. No field
 * has a default: a zeroed desc is refused, for its `base`, and one with only
 * its `base` set is refused for its `allocator`.
 */
typedef struct crgpu_instance_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_INSTANCE_DESC; `next` is NULL (nothing
	 * is chained onto this struct yet). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Where the memory of the instance, and of every object made from it,
	 * comes from (CR_ALLOCATOR). Copied, so the struct need not outlive
	 * the call; its functions and `user_data` must outlive the instance and
	 * every object made from it. */
	const CR_ALLOCATOR *allocator;
	/** Null-terminated name of the application. */
	const char *application_name;
	/** Packed 32-bit application version. */
	uint32_t application_version;
	/** Null-terminated name of the engine. */
	const char *engine_name;
	/** Packed 32-bit engine version. */
	uint32_t engine_version;
} crgpu_instance_desc;

/**
 * @brief Creates a Carrottus GPU instance on the graphics API this build was
 * compiled for.
 *
 * Call this before any other Carrottus GPU function. The instance lists the
 * graphics API's adapters as it is created (crgpu_adapter_enumerate()); the
 * caller then creates a device on the one it chooses
 * (crgpu_device_create()).
 *
 * @param[in]  desc         What the caller decides.
 * @param[out] out_instance Receives the new instance on success; NULL on
 *                          failure.
 *
 * @retval CR_SUCCESS The instance was created.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_INSTANCE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_instance` is NULL.
 * @retval CR_RESULT_NULL_ALLOCATOR `desc->allocator` is NULL.
 * @retval CR_RESULT_INVALID_ALLOCATOR `desc->allocator` lacks a function.
 * @retval CR_RESULT_GPU_DEVICE_ENUMERATION_FAILURE The graphics API could
 *         not list its GPUs. No GPU is not a failure: it is an instance with
 *         no adapters.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_instance_destroy()
 */
CR_RESULT crgpu_instance_create(
    const crgpu_instance_desc *desc,
    crgpu_instance *out_instance);

/**
 * @brief Destroys a Carrottus GPU instance.
 *
 * @warning Every device created on one of its adapters must be destroyed
 * first (crgpu_device_destroy()), and so must every surface created from
 * it.
 *
 * @param[in] instance Instance to destroy.
 *
 * @return CR_SUCCESS, including when `instance` is NULL.
 */
CR_RESULT crgpu_instance_destroy(crgpu_instance instance);

/**
 * @name GPU vendor IDs
 * PCI vendor IDs, for comparing against CRGPU_ADAPTER_PROPERTIES::vendor_id.
 */
/** @{ */
#define CRGPU_VENDOR_INTEL 0x8086 /**< Intel. */
#define CRGPU_VENDOR_AMD_ATI 0x1002 /**< AMD (formerly ATI). */
#define CRGPU_VENDOR_NVIDIA 0X10DE /**< NVIDIA. */
#define CRGPU_VENDOR_ARM 0x13B5 /**< Arm. */
#define CRGPU_VENDOR_QUALCOMM 0x5143 /**< Qualcomm. */
#define CRGPU_VENDOR_IMGTEC 0x1010 /**< Imagination Technologies. */
#define CRGPU_VENDOR_APPLE 0x106B /**< Apple. */
#define CRGPU_VENDOR_VMWARE 0x15AD /**< VMware. */
/** @} */

/**
 * @brief Returns the graphics API an instance runs on.
 *
 * @param[in] instance Instance to query.
 *
 * @return The CRGPU_NATIVE_API of the compiled-in backend, or
 *         CRGPU_NATIVE_API_NONE if `instance` is NULL.
 */
CRGPU_NATIVE_API crgpu_instance_get_native_gpu_api(crgpu_instance instance);

// ============================================================================
//  Adapters and devices
// ============================================================================

/**
 * @brief What kind of GPU an adapter is, as the graphics API reports it.
 */
typedef uint32_t CRGPU_ADAPTER_TYPE;
enum {
	/** The API reports no kind, or one not listed here. */
	CRGPU_ADAPTER_TYPE_OTHER = 0,
	/** A GPU sharing the system's memory and package (Vulkan
	 * `VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU`; D3D12
	 * `D3D12_FEATURE_DATA_ARCHITECTURE1::UMA`; Metal `hasUnifiedMemory`). */
	CRGPU_ADAPTER_TYPE_INTEGRATED = 1,
	/** A GPU with memory of its own (Vulkan
	 * `VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU`; D3D12 not UMA; Metal not
	 * `hasUnifiedMemory`). */
	CRGPU_ADAPTER_TYPE_DISCRETE = 2,
	/** A GPU a hypervisor presents (Vulkan
	 * `VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU`). */
	CRGPU_ADAPTER_TYPE_VIRTUAL = 3,
	/** A renderer that runs on the CPU (Vulkan
	 * `VK_PHYSICAL_DEVICE_TYPE_CPU`, such as lavapipe or SwiftShader; D3D12
	 * `DXGI_ADAPTER_FLAG3_SOFTWARE`, WARP). Listed like any other: whether to
	 * use one is the caller's. */
	CRGPU_ADAPTER_TYPE_SOFTWARE = 4
};

/**
 * @brief Capabilities an adapter may or may not have, which a device has only
 * when it was created with them.
 *
 * A bit set in CRGPU_ADAPTER_PROPERTIES::supported_features says the
 * adapter has it. A device has exactly the features in its
 * crgpu_device_desc::required_features, on every backend: using one the
 * device was not created with is refused with that feature's result, as if
 * the adapter lacked it, even where the graphics API underneath would allow
 * it. Vulkan switches most of these on when its device is created; D3D12 and
 * Metal have nothing to switch on, and hold the device to the same rule. So a
 * feature used without being asked for fails on the machine the code was
 * written on, not only on a GPU that lacks it.
 *
 * A capability that some call refuses without it is a feature. A fact that
 * makes no call refuse (CRGPU_ADAPTER_PROPERTIES::unified_memory) is a
 * property, which the caller reads and nothing switches on.
 *
 * The bits are always defined, whatever the build. A feature whose
 * CRGPU_EXT_* macro is 0 in this build is never in any adapter's
 * supported features, so code that asks for it compiles on every backend and
 * asks for nothing there. New features are new bits; a bit's meaning never
 * changes. They are macros, not an enum: before C23 an enumerator can't go
 * past an int, and the set may grow past 32.
 */
typedef uint64_t CRGPU_FEATURES;

/** crgpu_rendering_begin_desc::layer_count above 0, with the vertex shader
 * choosing each primitive's layer, in SPIR-V of any version (before 1.5 a
 * vertex shader's `gl_Layer` is the `ShaderViewportIndexLayerEXT`
 * capability, from 1.5 `ShaderLayer`). Vulkan:
 * `VkPhysicalDeviceVulkan12Features::shaderOutputLayer` and
 * `::shaderOutputViewportIndex`, and `VK_EXT_shader_viewport_index_layer`,
 * all enabled with it. D3D12:
 * `D3D12_FEATURE_DATA_D3D12_OPTIONS::VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation`.
 * Metal: `MTLGPUFamilyApple5` or `MTLGPUFamilyMac2`. */
#define CRGPU_FEATURE_LAYERED_RENDERING (UINT64_C(1) << 0)
/** crgpu_graphics_pipeline_desc::depth_bias_clamp other than 0; refused with
 * CR_RESULT_GPU_DEPTH_BIAS_CLAMP_NOT_SUPPORTED. Vulkan:
 * `VkPhysicalDeviceFeatures::depthBiasClamp`. D3D12 and Metal: every
 * adapter. */
#define CRGPU_FEATURE_DEPTH_BIAS_CLAMP (UINT64_C(1) << 1)
/** Color attachments of one pipeline that blend differently from each other;
 * refused with CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED. Vulkan:
 * `VkPhysicalDeviceFeatures::independentBlend`. D3D12 and Metal: every
 * adapter. */
#define CRGPU_FEATURE_INDEPENDENT_BLEND (UINT64_C(1) << 2)
/** An indirect draw of more than one entry per call, up to
 * CRGPU_ADAPTER_PROPERTIES::max_draw_indirect_count. Without it a call takes
 * 1 entry at most. Vulkan: `VkPhysicalDeviceFeatures::multiDrawIndirect`.
 * D3D12 and Metal: every adapter. */
#define CRGPU_FEATURE_MULTI_DRAW_INDIRECT (UINT64_C(1) << 3)
/** CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY views, and shaders that declare a cube
 * array; such a view is refused with CR_RESULT_GPU_INVALID_IMAGE_VIEW_TYPE.
 * Vulkan: `VkPhysicalDeviceFeatures::imageCubeArray`. D3D12 and Metal: every
 * adapter. */
#define CRGPU_FEATURE_CUBE_ARRAY_VIEWS (UINT64_C(1) << 4)
/** crgpu_timestamp_set_create(); refused with
 * CR_RESULT_GPU_TIMESTAMPS_NOT_SUPPORTED. Vulkan: the direct queues'
 * family has `timestampValidBits` above 0. D3D12: every adapter. Metal: the
 * device has the timestamp counter set and
 * `supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary`. */
#define CRGPU_FEATURE_PASS_TIMESTAMPS (UINT64_C(1) << 5)
/** Buffers of CRGPU_MEMORY_KIND_DEVICE_MAPPABLE; refused with
 * CR_RESULT_GPU_MEMORY_KIND_NOT_SUPPORTED. Only ever on an adapter with
 * CRGPU_ADAPTER_PROPERTIES::unified_memory, and not implied by it. Vulkan: a
 * memory type that is both `DEVICE_LOCAL` and `HOST_VISIBLE`. D3D12 and Metal:
 * every unified-memory adapter. */
#define CRGPU_FEATURE_DEVICE_MAPPABLE_MEMORY (UINT64_C(1) << 6)
/** Heaps (crgpu_heap_create()) of CRGPU_MEMORY_KIND_UPLOAD, _READBACK or
 * _DEVICE_MAPPABLE (the last also needs CRGPU_FEATURE_DEVICE_MAPPABLE_MEMORY);
 * refused with CR_RESULT_GPU_MEMORY_KIND_NOT_SUPPORTED, and buffers of those
 * kinds are then created with crgpu_buffer_create(). Vulkan and D3D12:
 * every adapter. Metal: an adapter in an `MTLGPUFamilyApple` family. */
#define CRGPU_FEATURE_MAPPABLE_HEAPS (UINT64_C(1) << 7)
/** The device's bindless table and every bindless call (CRGPU_EXT_BINDLESS);
 * refused with CR_RESULT_GPU_EXT_BINDLESS_NOT_SUPPORTED. The table is made
 * with the device, only when this is asked for, and its size comes out of the
 * device's descriptor budget. Vulkan: the descriptor indexing features the
 * table needs, which are switched on only with this. D3D12: resource binding
 * tier 3. Metal: never (CRGPU_EXT_BINDLESS is 0). */
#define CRGPU_FEATURE_BINDLESS (UINT64_C(1) << 8)
/** Mesh-shader pipelines and crgpu_command_list_dispatch_mesh()
 * (CRGPU_EXT_MESH_SHADING); a pipeline, and a mesh shader module, is
 * refused with CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED (on Vulkan the
 * module's SPIR-V is itself outside the rules without the extension). The
 * task stage is CRGPU_FEATURE_TASK_SHADING's.
 * Vulkan: `VK_EXT_mesh_shader` with `meshShader`. D3D12:
 * `D3D12_FEATURE_DATA_D3D12_OPTIONS7::MeshShaderTier`.
 * Metal: every adapter. */
#define CRGPU_FEATURE_MESH_SHADING (UINT64_C(1) << 9)
/** The depth bounds test (CRGPU_EXT_DEPTH_BOUNDS_TEST). Vulkan:
 * `VkPhysicalDeviceFeatures::depthBounds`. D3D12:
 * `D3D12_FEATURE_DATA_D3D12_OPTIONS2::DepthBoundsTestSupported`. Metal:
 * `MTLGPUFamilyApple10`. */
#define CRGPU_FEATURE_DEPTH_BOUNDS_TEST (UINT64_C(1) << 10)
/** crgpu_swap_chain_create() and crgpu_surface_get_present_scalings(),
 * each refused with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED, and
 * crgpu_adapter_supports_surface() answering true. Vulkan:
 * `VK_KHR_swapchain`, and `VK_KHR_swapchain_maintenance1` (or its EXT
 * original) too where the adapter has it, for the present scalings it
 * offers. D3D12 and Metal: every adapter. A device that never presents
 * (tests, an offline render) need not ask, and a GPU with no display is
 * still listed for compute. */
#define CRGPU_FEATURE_PRESENT (UINT64_C(1) << 11)
/** An indirect draw whose arguments' first_instance is other than 0
 * (crgpu_draw_indirect_args, crgpu_draw_indexed_indirect_args). Without
 * it every first_instance an indirect draw reads must be 0; what a draw with
 * another value does is undefined, on every backend, since the arguments are
 * the GPU's to read and no call can refuse them. Vulkan:
 * `VkPhysicalDeviceFeatures::drawIndirectFirstInstance`. D3D12 and Metal:
 * every adapter. */
#define CRGPU_FEATURE_DRAW_INDIRECT_FIRST_INSTANCE (UINT64_C(1) << 12)
/** The adapter can build acceleration structures and run ray queries in
 * compute and fragment shaders (CRGPU_EXT_RAY_QUERY); every call of the
 * extension on a device created without it is refused with
 * CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED. Vulkan:
 * `VK_KHR_acceleration_structure` and `VK_KHR_ray_query` (with
 * `VK_KHR_deferred_host_operations`, which the first requires and Carrottus GPU
 * never uses) and their `accelerationStructure` and `rayQuery` features, all
 * enabled with it. D3D12: `D3D12_FEATURE_DATA_D3D12_OPTIONS5::RaytracingTier`
 * 1.1 or later. Metal: `supportsRaytracing` and `supportsRaytracingFromRender`
 * (macOS 14, iOS 17 or later; never set on an earlier system) on an
 * `MTLGPUFamilyApple7` or later GPU.
 *
 * A shader module whose code makes ray queries, used on a device created
 * without it, is the caller's error: no backend reads a module's code for
 * it, and what the pipeline does is undefined. */
#define CRGPU_FEATURE_RAY_QUERY (UINT64_C(1) << 13)
/** The adapter runs geometry shaders (CRGPU_EXT_GEOMETRY_SHADER). Vulkan:
 * the geometryShader feature. D3D12: every adapter. Metal: never (the EXT
 * is 0). A geometry module, or a pipeline naming one, on a device created
 * without it is refused with
 * CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED. */
#define CRGPU_FEATURE_GEOMETRY_SHADER (UINT64_C(1) << 14)
/** The adapter runs tessellation control and evaluation shaders
 * (CRGPU_EXT_TESSELLATION). Vulkan: the tessellationShader feature. D3D12:
 * every adapter. Metal: never (the EXT is 0). A tessellation module, or a
 * pipeline naming one, on a device created without it is refused with
 * CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED. */
#define CRGPU_FEATURE_TESSELLATION (UINT64_C(1) << 15)
/** The adapter samples the BC formats (CRGPU_FORMAT_BC1_* to
 * CRGPU_FORMAT_BC7_*): an image of one, on a device created without it, is
 * refused with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. Vulkan:
 * `VkPhysicalDeviceFeatures::textureCompressionBC`, enabled with it. D3D12:
 * every adapter (BC is required at feature level 11_0 and up). Metal:
 * `MTLDevice.supportsBCTextureCompression` (every Apple Silicon Mac, iPads
 * from the M1; no iPhone). Since 0.4.0. */
#define CRGPU_FEATURE_TEXTURE_COMPRESSION_BC (UINT64_C(1) << 16)
/** The adapter samples the ASTC LDR formats (CRGPU_FORMAT_ASTC_*): an image
 * of one, on a device created without it, is refused with
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. Vulkan:
 * `VkPhysicalDeviceFeatures::textureCompressionASTC_LDR`, enabled with it.
 * D3D12: never (D3D12 has no ASTC). Metal: an adapter in
 * `MTLGPUFamilyApple2` or later (every Apple GPU; never a GPU in
 * MTLGPUFamilyMac2 alone, an Intel or AMD Mac's). "_LDR" because ASTC HDR
 * is a separate capability on every API that has it. Since 0.4.0. */
#define CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR (UINT64_C(1) << 17)
/** The adapter blends with the fragment shader's second output: a graphics
 * pipeline with an enabled blend attachment naming
 * CRGPU_BLEND_FACTOR_SRC1_COLOR, _ONE_MINUS_SRC1_COLOR, _SRC1_ALPHA or
 * _ONE_MINUS_SRC1_ALPHA is refused with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED
 * on a device created without it. Vulkan:
 * `VkPhysicalDeviceFeatures::dualSrcBlend` with
 * `VkPhysicalDeviceLimits::maxFragmentDualSrcAttachments` 1 or more, enabled
 * with it. D3D12 and Metal: every adapter. Since 0.4.0. */
#define CRGPU_FEATURE_DUAL_SOURCE_BLEND (UINT64_C(1) << 19)
/** The two indirect draws whose number of draws the GPU reads from a count
 * buffer (CRGPU_EXT_DRAW_INDIRECT_COUNT):
 * crgpu_command_list_draw_indirect_count() and
 * crgpu_command_list_draw_indexed_indirect_count(), each refused with
 * CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED on a device created
 * without it. Vulkan: `VkPhysicalDeviceVulkan12Features::drawIndirectCount`,
 * enabled with it. D3D12: every adapter. Metal: never (the EXT is 0).
 * Since 0.7.0. */
#define CRGPU_FEATURE_DRAW_INDIRECT_COUNT (UINT64_C(1) << 20)
/** crgpu_device_get_memory_budget(); refused with
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED on a device created without it.
 * Vulkan: the physical device lists `VK_EXT_memory_budget`, which is enabled
 * with it. D3D12: every adapter (`IDXGIAdapter3::QueryVideoMemoryInfo`).
 * Metal: every adapter (`MTLDevice.recommendedMaxWorkingSetSize` and
 * `currentAllocatedSize`). Since 0.7.0. */
#define CRGPU_FEATURE_MEMORY_BUDGET (UINT64_C(1) << 21)
/** Task shaders (D3D12's amplification shaders, Metal's object shaders):
 * crgpu_graphics_pipeline_desc::task_module and a module of
 * CRGPU_SHADER_STAGE_TASK, each refused with CR_RESULT_GPU_FEATURE_NOT_SUPPORTED
 * on a device created without it. Reported only beside
 * CRGPU_FEATURE_MESH_SHADING, and a device desc asking for it without
 * CRGPU_FEATURE_MESH_SHADING is refused with
 * CR_RESULT_GPU_FEATURE_NOT_SUPPORTED. Its limits are
 * CRGPU_TASK_SHADING_LIMITS. Since 0.7.0.
 * Vulkan: `VK_EXT_mesh_shader` with `taskShader` (enabled with
 * `meshShader`). D3D12: every adapter with CRGPU_FEATURE_MESH_SHADING
 * (mesh shader tier 1 includes amplification shaders). Metal: every
 * adapter with CRGPU_FEATURE_MESH_SHADING (an object function). */
#define CRGPU_FEATURE_TASK_SHADING (UINT64_C(1) << 22)

/** @brief The kinds of queue, as bits, for CRGPU_QUEUE_POOL. */
typedef uint32_t CRGPU_QUEUE_KINDS;
/** Queues of CRGPU_COMMAND_LIST_TYPE_DIRECT. */
#define CRGPU_QUEUE_KIND_DIRECT (1u << 0)
/** Queues of CRGPU_COMMAND_LIST_TYPE_COMPUTE. */
#define CRGPU_QUEUE_KIND_COMPUTE (1u << 1)
/** Queues of CRGPU_COMMAND_LIST_TYPE_COPY. */
#define CRGPU_QUEUE_KIND_COPY (1u << 2)

/**
 * @brief What the graphics API says about where a pool's queues run.
 *
 * No value promises that work on the pool runs at the same time as graphics
 * work: no API promises that.
 */
typedef uint32_t CRGPU_QUEUE_POOL_ENGINE;
enum {
	/** The API doesn't say. D3D12 and Metal: every pool. */
	CRGPU_QUEUE_POOL_ENGINE_UNKNOWN = 0,
	/** The family graphics work runs on (Vulkan: a family with
	 * `VK_QUEUE_GRAPHICS_BIT`). Always the pool with DIRECT in it. */
	CRGPU_QUEUE_POOL_ENGINE_GRAPHICS = 1,
	/** A family the driver presents as separate from graphics (Vulkan: a
	 * family without `VK_QUEUE_GRAPHICS_BIT`). */
	CRGPU_QUEUE_POOL_ENGINE_SEPARATE = 2
};

/**
 * @brief One pool of queues, as CRGPU_ADAPTER_PROPERTIES lists them.
 *
 * A resource is used on queues of one kind unless it was created with a
 * crgpu_resource_queue_kinds_desc; kinds in one pool share a Vulkan family,
 * and sharing among them costs nothing (card S94).
 */
/* Frozen: an array element, an element of the adapter's array CRGPU_ADAPTER_PROPERTIES points to. It never changes; a new need gets a new type. */
typedef struct CRGPU_QUEUE_POOL {
	/** The kinds made from this pool. Every kind is in exactly one pool. */
	CRGPU_QUEUE_KINDS kinds;
	/** The most queues of those kinds, together, one device may have: the
	 * desc's counts for them add up to at most this. Vulkan: the family's
	 * `queueCount`. D3D12 and Metal: UINT32_MAX. */
	uint32_t max_queues;
	/** What the API says about where this pool's queues run. */
	CRGPU_QUEUE_POOL_ENGINE engine;
} CRGPU_QUEUE_POOL;

/**
 * @brief The encoding of a shader module's code.
 *
 * Each backend takes exactly one: SPIR-V on Vulkan, DXIL on D3D12, a
 * .metallib on Metal, reported per adapter in
 * CRGPU_ADAPTER_PROPERTIES::shader_formats. Carrottus GPU compiles and
 * translates none of them.
 */
typedef uint32_t CRGPU_SHADER_FORMAT;
enum {
	/** Not a format: a zeroed desc has not chosen, and is refused. */
	CRGPU_SHADER_FORMAT_NONE = 0,
	/** SPIR-V words (Vulkan). 1.0 to the device's Vulkan version's
	 * highest; a module using an extension or capability needs the device
	 * feature that enables it (a mesh shader, CRGPU_FEATURE_MESH_SHADING). */
	CRGPU_SHADER_FORMAT_SPIRV = 1,
	/** A DXIL container as DXC writes it, validated and signed (D3D12).
	 * Its shader model must be one the device runs. */
	CRGPU_SHADER_FORMAT_DXIL = 2,
	/** A .metallib: a Metal library as Apple's metallib tool writes it
	 * (Metal). Its Metal language version must be one the device runs. */
	CRGPU_SHADER_FORMAT_METALLIB = 3
};

/** @brief A set of CRGPU_SHADER_FORMAT values: bit (1 << format). */
typedef uint32_t CRGPU_SHADER_FORMATS;

/**
 * @brief A set of CRGPU_RESOLVE_MODE_* values: how a multisampled depth
 * attachment may be resolved (crgpu_rendering_resolve_desc). Card A4. Since
 * 0.7.0.
 * @see CRGPU_RESOLVE_MODE_Constants
 */
typedef uint32_t CRGPU_RESOLVE_MODES;

/**
 * @name Resolve Modes
 * @anchor CRGPU_RESOLVE_MODE_Constants
 *
 * How a depth resolve makes one value of a pixel's samples. A colour
 * resolve always averages, and takes no mode. Values are bits, so a set of
 * them (CRGPU_ADAPTER_PROPERTIES::depth_resolve_modes) is their OR; a
 * resolve names exactly one. Since 0.7.0.
 */
/** @{ */
enum {
	/** The value of sample 0. Vulkan: `VK_RESOLVE_MODE_SAMPLE_ZERO_BIT`.
	 * D3D12: none (its resolve modes have no sample zero). Metal:
	 * `MTLMultisampleDepthResolveFilterSample0`. */
	CRGPU_RESOLVE_MODE_SAMPLE_ZERO = 1 << 0,
	/** The smallest of the samples. Vulkan: `VK_RESOLVE_MODE_MIN_BIT`.
	 * D3D12: `D3D12_RESOLVE_MODE_MIN`. Metal:
	 * `MTLMultisampleDepthResolveFilterMin`. */
	CRGPU_RESOLVE_MODE_MIN         = 1 << 1,
	/** The largest of the samples. Vulkan: `VK_RESOLVE_MODE_MAX_BIT`.
	 * D3D12: `D3D12_RESOLVE_MODE_MAX`. Metal:
	 * `MTLMultisampleDepthResolveFilterMax`. */
	CRGPU_RESOLVE_MODE_MAX         = 1 << 2
};
/** @} */

/**
 * @brief What an adapter is and what it can do, as the graphics API reports
 * it.
 *
 * Facts only: nothing here is chosen. Limits that only matter with a feature
 * are in structs chained onto `base.next` (CRGPU_MESH_SHADING_LIMITS,
 * CRGPU_TASK_SHADING_LIMITS, CRGPU_BINDLESS_LIMITS), each declared only where its CRGPU_EXT_* macro
 * is 1, and all 0 when the adapter lacks the feature. A limit counts only on
 * a device created with its feature.
 */
typedef struct CRGPU_ADAPTER_PROPERTIES {
	/** `type` is CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES; `next` may chain
	 * CRGPU_MESH_SHADING_LIMITS, CRGPU_TASK_SHADING_LIMITS (since 0.7.0),
	 * CRGPU_BINDLESS_LIMITS and CRGPU_RAY_QUERY_LIMITS, each at most once,
	 * in any order. The caller builds the chain and sets each type;
	 * Carrottus GPU fills in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** The adapter's name, null-terminated. */
	char description[128];
	/** PCI vendor ID, e.g. CRGPU_VENDOR_NVIDIA. Metal: CRGPU_VENDOR_APPLE
	 * (an Apple GPU is the only kind it lists on the platforms Carrottus GPU
	 * builds for). */
	uint32_t vendor_id;
	/** PCI device ID. 0 on Metal, which does not report one. */
	uint32_t device_id;
	/** PCI subsystem ID. D3D12 only; 0 on Vulkan and Metal. */
	uint32_t subsystem_id;
	/** PCI revision. D3D12 only; 0 on Vulkan and Metal. */
	uint32_t revision;
	/** Names this adapter's GPU: two adapters with equal ids, from any
	 * instances in any processes, are the same GPU. The reverse does not
	 * hold: a GPU may get a new id when the system restarts, when its driver
	 * is restarted (updated, reinstalled, or reset by the OS), or when it is
	 * plugged in again. Never store one; a choice saved across runs is
	 * matched by the hardware IDs and #description. Opaque: compare all 16
	 * bytes. Vulkan: `VkPhysicalDeviceIDProperties::deviceUUID`. D3D12:
	 * `DXGI_ADAPTER_DESC3::AdapterLuid`, then zeros. Metal: `registryID`,
	 * then zeros. */
	uint8_t adapter_id[16];
	/** The adapter's Windows LUID, for interop that names an adapter by one
	 * (DXGI, OpenXR's D3D12 binding). Valid only when #luid_valid is true.
	 * D3D12: `AdapterLuid`. Vulkan: `deviceLUID`. Metal: never valid. */
	uint8_t luid[8];
	/** D3D12: always true. Vulkan: `deviceLUIDValid`. Metal: false. */
	bool luid_valid;
	/** What kind of GPU it is. */
	CRGPU_ADAPTER_TYPE adapter_type;
	/** Every CRGPU_FEATURE_* the adapter has. */
	CRGPU_FEATURES supported_features;
	/** The shader formats a device of this adapter takes, as
	 * (1u << CRGPU_SHADER_FORMAT_*): exactly one bit, the backend's own
	 * (SPIR-V on Vulkan, DXIL on D3D12, a .metallib on Metal). */
	CRGPU_SHADER_FORMATS shader_formats;

	/**
	 * Bytes of memory that are the GPU's own.
	 *
	 * D3D12: `DXGI_ADAPTER_DESC3::DedicatedVideoMemory`. Vulkan: the sum of
	 * the heaps flagged `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT`, which is nonzero
	 * on an integrated GPU too. Metal: `recommendedMaxWorkingSetSize` on a
	 * GPU without unified memory, 0 on one with it.
	 *
	 * A size, read once when the instance was created: not what the process
	 * may use now, which crgpu_device_get_memory_budget() reports.
	 */
	uint64_t dedicated_video_memory;
	/**
	 * Bytes of system memory reserved for the GPU.
	 *
	 * D3D12: `DXGI_ADAPTER_DESC3::DedicatedSystemMemory`. 0 on Vulkan and
	 * Metal, which do not report one.
	 */
	uint64_t dedicated_system_memory;
	/**
	 * Bytes of system memory the GPU may share with the CPU.
	 *
	 * D3D12: `DXGI_ADAPTER_DESC3::SharedSystemMemory`. Vulkan: the sum of the
	 * heaps not flagged `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT`. Metal:
	 * `recommendedMaxWorkingSetSize` on a GPU with unified memory, 0 on one
	 * without.
	 *
	 * A size, read once when the instance was created: not what the process
	 * may use now, which crgpu_device_get_memory_budget() reports.
	 */
	uint64_t shared_system_memory;
	/**
	 * Whether the GPU has no memory of its own and uses the system's, as the
	 * graphics API reports it. A fact about this adapter, not about the
	 * platform or the backend: one machine can have one of each. A property,
	 * not a feature: nothing is switched on by it, and it only says which
	 * path is faster.
	 *
	 * Metal: `MTLDevice.hasUnifiedMemory`. D3D12:
	 * `D3D12_FEATURE_DATA_ARCHITECTURE1::UMA`. Vulkan has no such query:
	 * true when the GPU's type is `VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU`.
	 */
	bool unified_memory;

	/**
	 * What the offset of a uniform buffer range in a descriptor write
	 * (crgpu_descriptor_buffer_info::offset, for
	 * CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER and _UNIFORM_BUFFER_DYNAMIC), and
	 * each offset crgpu_command_list_bind_graphics_descriptor_sets_dynamic()
	 * takes, is a multiple of. Any other offset is outside the graphics
	 * API's rules (a dynamic one is refused). A power of two.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::minUniformBufferOffsetAlignment`.
	 * D3D12: 256 (`D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT`). Metal has
	 * no query: 256, the largest any Metal GPU family asks of a constant
	 * buffer's offset.
	 */
	uint32_t uniform_buffer_offset_alignment;
	/**
	 * The same for a storage buffer range
	 * (CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER). A power of two.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::minStorageBufferOffsetAlignment`.
	 * D3D12: 16 (`D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT`: a storage buffer is a
	 * raw view). Metal has no query: 256, as for a uniform buffer.
	 */
	uint32_t storage_buffer_offset_alignment;
	/**
	 * The largest `draw_count` crgpu_command_list_draw_indirect() and
	 * crgpu_command_list_draw_indexed_indirect() take in one call, and the
	 * largest `max_draw_count` crgpu_command_list_draw_indirect_count() and
	 * crgpu_command_list_draw_indexed_indirect_count() take, on a device
	 * created with CRGPU_FEATURE_MULTI_DRAW_INDIRECT; 1 on one without,
	 * whatever this says. A call with a larger count records nothing; split
	 * it into calls at advancing offsets. A count draw's maximum held to it
	 * keeps the count the GPU reads within Vulkan's limit too.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxDrawIndirectCount`. D3D12 and
	 * Metal: UINT32_MAX.
	 */
	uint32_t max_draw_indirect_count;
	/**
	 * The most a device's crgpu_device_desc::max_descriptors may be.
	 *
	 * D3D12: 1,000,000, the shader-visible CBV/SRV/UAV heap's limit below
	 * resource binding tier 3, kept on tier 3 too. Vulkan and Metal:
	 * UINT32_MAX (neither has a device-wide limit).
	 */
	uint32_t max_descriptors;
	/**
	 * The most a device's crgpu_device_desc::max_samplers may be.
	 *
	 * D3D12: 2048 (`D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE`). Vulkan and
	 * Metal: UINT32_MAX.
	 */
	uint32_t max_samplers;

	/** The pools a device's queues come from, #queue_pool_count of them:
	 * the adapter's own array, made when the instance listed its adapters
	 * and never changed (as crgpu_adapter_enumerate() hands out the
	 * instance's), valid until the instance is destroyed; do not free it.
	 * Every queue kind the backend makes is in exactly one pool. How many
	 * there are is the API's: Vulkan one per queue family the device desc's
	 * rule takes kinds from; D3D12 and Metal three, one kind each. A kind
	 * added later adds pools here, with no change to the struct.
	 * @warning A copy of the properties kept past the instance's life
	 * points at freed memory. Since 0.7.0 a pointer (card S11 a). */
	const CRGPU_QUEUE_POOL *queue_pools;
	/** The number of entries of #queue_pools, 1 or more. */
	uint32_t queue_pool_count;

	/*
	 * Every field below is an upper bound for its kind of image, whatever
	 * its format, usage or mip levels: no image past it is created on the
	 * adapter, and crgpu_image_create() and crgpu_image_create_placed()
	 * refuse one with CR_RESULT_GPU_IMAGE_TOO_LARGE on every backend.
	 * Vulkan may allow less for a given format, usage and tiling
	 * (vkGetPhysicalDeviceImageFormatProperties' maxExtent and
	 * maxArrayLayers, the specification's "Image Creation Limits"), which
	 * Carrottus GPU doesn't report; such a create fails. D3D12's and Metal's
	 * hold for every format. Within the bound, memory may still refuse
	 * (16384 x 16384 RGBA8 is 1 GiB; a 32768 cube of R8 6.2 GiB).
	 * Since 0.4.0.
	 */
	/**
	 * The largest width of a CRGPU_IMAGE_TYPE_1D image the adapter creates,
	 * in texels: an upper bound (above).
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxImageDimension1D`. D3D12: 16384
	 * (`D3D12_REQ_TEXTURE1D_U_DIMENSION`). Metal: 32768 on a GPU in
	 * `MTLGPUFamilyApple10`, 16384 on every other it lists (Apple's Metal
	 * feature set tables, "Maximum 1D texture width").
	 */
	uint32_t max_image_width_1d;
	/**
	 * The largest width or height of a CRGPU_IMAGE_TYPE_2D image the
	 * adapter creates, in texels, for an image that isn't cube-capable: an
	 * upper bound (above).
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxImageDimension2D`. D3D12: 16384
	 * (`D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION`). Metal: 32768 on a GPU in
	 * `MTLGPUFamilyApple10`, 16384 on every other it lists ("Maximum 2D
	 * texture width and height").
	 */
	uint32_t max_image_size_2d;
	/**
	 * The largest width, height or depth of a CRGPU_IMAGE_TYPE_3D image the
	 * adapter creates, in texels: an upper bound (above).
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxImageDimension3D`. D3D12: 2048
	 * (`D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION`). Metal: 2048 ("Maximum 3D
	 * texture width, height, and depth").
	 */
	uint32_t max_image_size_3d;
	/**
	 * The largest width (equal to its height) of a cube-capable image
	 * (crgpu_image_desc::cube_capable), in texels: an upper bound (above).
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxImageDimensionCube`. D3D12: 16384
	 * (`D3D12_REQ_TEXTURECUBE_DIMENSION`). Metal: 32768 on a GPU in
	 * `MTLGPUFamilyApple10`, 16384 on every other it lists ("Maximum cube
	 * map texture width and height").
	 */
	uint32_t max_image_size_cube;
	/**
	 * The most array layers (crgpu_image_desc::array_layers) an image of
	 * CRGPU_IMAGE_TYPE_1D or CRGPU_IMAGE_TYPE_2D has: an upper bound
	 * (above). A cube-capable image's faces count, six layers a cube, and
	 * its layers are a multiple of six, so at 2048 it holds 341 cubes (2046
	 * layers).
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxImageArrayLayers`. D3D12: 2048
	 * (`D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION`, the 1D array's the
	 * same). Metal: 2048 ("Maximum number of layers per 1D texture array,
	 * 2D texture array, or 3D texture array").
	 */
	uint32_t max_image_array_layers;
	/**
	 * The most CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC bindings one
	 * descriptor set layout may have, and a pipeline's layouts together
	 * (crgpu_descriptor_set_layout_create() and the pipeline creations
	 * refuse more with CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS).
	 * Card A3. Since 0.7.0.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxDescriptorSetUniformBuffersDynamic`
	 * (per pipeline layout; at least 8). D3D12: 8, each a root constant
	 * buffer view of two of the root signature's 64 words, beside a table
	 * or two a set and the push constants. Metal: 8, the offsets one
	 * buffer of 4 bytes each (setVertexBytes: and its kin).
	 */
	uint32_t max_dynamic_uniform_buffers;
	/**
	 * The ways a multisampled depth attachment may be resolved in a pass
	 * (crgpu_rendering_resolve_desc::depth_resolve_mode), a set of
	 * CRGPU_RESOLVE_MODE_* bits; 0 when none may. Card A4. Since 0.7.0.
	 *
	 * Vulkan: `VkPhysicalDeviceDepthStencilResolveProperties::supportedDepthResolveModes`
	 * (Vulkan 1.2), the three bits it shares with these. D3D12: MIN and
	 * MAX where `D3D12_FEATURE_DATA_D3D12_OPTIONS2::ProgrammableSamplePositionsTier`
	 * is 2 (what `ResolveSubresourceRegion` needs for a mode other than
	 * AVERAGE), else 0; never SAMPLE_ZERO. Metal: all three (every Metal 3
	 * GPU has the three depth resolve filters).
	 */
	CRGPU_RESOLVE_MODES depth_resolve_modes;
	/**
	 * The most bytes one uniform buffer binding may cover: the effective
	 * range of a CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER or
	 * _UNIFORM_BUFFER_DYNAMIC write (crgpu_descriptor_buffer_info::range,
	 * or, for a range of 0, the buffer's size less the offset).
	 * crgpu_device_update_descriptor_sets() refuses a larger one. At least
	 * 16384 on every adapter Carrottus GPU lists.
	 *
	 * The one limit on a uniform binding that differs by an order of
	 * magnitude between drivers (64 KiB on D3D12 and many Vulkan drivers,
	 * 4 GiB on others), which a caller sizing one buffer for many objects
	 * reads.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxUniformBufferRange`. D3D12: 65536
	 * (`D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT` x 16). Metal:
	 * `MTLDevice.maxBufferLength` (no smaller limit on a `constant`
	 * buffer). Card S96. Since 0.7.0.
	 */
	uint64_t max_uniform_buffer_range;
	/**
	 * The most bytes one storage buffer binding may cover: the effective
	 * range of a CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER write (its `range`,
	 * or, for a range of 0, the buffer's size less the offset).
	 * crgpu_device_update_descriptor_sets() refuses a larger one.
	 *
	 * Vulkan: `VkPhysicalDeviceLimits::maxStorageBufferRange`. D3D12: a raw
	 * view's element limit, 2^27 elements of 4 bytes (512 MiB). Metal:
	 * `MTLDevice.maxBufferLength`. Card S96. Since 0.7.0.
	 */
	uint64_t max_storage_buffer_range;
} CRGPU_ADAPTER_PROPERTIES;

/**
 * @brief The device's ray query limits, chained onto
 * CRGPU_ADAPTER_PROPERTIES. All 0 on an adapter without
 * CRGPU_FEATURE_RAY_QUERY.
 *
 * Declared on every backend, as the feature bit is, so that a chain naming
 * it compiles everywhere. Each count is a limit of one build; every
 * alignment is a power of two.
 */
typedef struct CRGPU_RAY_QUERY_LIMITS {
	/** `type` is CR_STRUCT_TYPE_GPU_RAY_QUERY_LIMITS; `next` is the rest of
	 * the adapter properties' chain. The caller sets the type; Carrottus GPU fills
	 * in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** Most geometries in one bottom level
	 * (crgpu_acceleration_structure_inputs::geometry_count). Vulkan
	 * `maxGeometryCount`; D3D12 2^24; Metal 2^24 - 1 (the narrower of
	 * Apple's documented limits). */
	uint64_t max_geometries;
	/** Most instances in one top level
	 * (crgpu_acceleration_structure_inputs::instance_count). Vulkan
	 * `maxInstanceCount`; D3D12 2^24; Metal 2^24 - 1. */
	uint64_t max_instances;
	/** Most triangles and AABBs in one bottom level, every geometry's
	 * summed. Vulkan `maxPrimitiveCount`; D3D12 2^29; Metal 2^28 - 1. */
	uint64_t max_primitives;
	/** What a build's scratch address (the scratch buffer's GPU address plus
	 * crgpu_acceleration_structure_build::scratch_offset) is a multiple of.
	 * Vulkan `minAccelerationStructureScratchOffsetAlignment`; D3D12 256;
	 * Metal 256. */
	uint32_t scratch_offset_alignment;
	/** What a placed structure's offset in its heap is a multiple of
	 * (crgpu_acceleration_structure_create_placed()), and what its size is
	 * rounded up to for the range it covers there. Vulkan 256; D3D12 65536
	 * (`D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT`: a placed buffer's); Metal
	 * the alignment `heapAccelerationStructureSizeAndAlignWithSize:` gives
	 * the smallest structure (1024 on an Apple M5 Pro). Where a graphics API asks more of one structure
	 * than this rule, the create refuses it rather than cover more than the
	 * rounded range (crgpu_acceleration_structure_create_placed()). */
	uint32_t placement_alignment;
} CRGPU_RAY_QUERY_LIMITS;

/**
 * @brief Lists the adapters an instance can create devices on.
 *
 * The list is read when the instance is created and never changes. It is
 * in the order the graphics API gives
 * (Vulkan's loader, DXGI's `EnumAdapters1`, `MTLCopyAllDevices`): Carrottus GPU
 * neither sorts nor filters it by preference. An adapter is listed only if a
 * device can be created on it (Vulkan: the physical device's `apiVersion`
 * is 1.3 or later; D3D12: a device of feature level 12_0 can be created on
 * it, and it supports enhanced barriers
 * (`D3D12_FEATURE_DATA_D3D12_OPTIONS12::EnhancedBarriersSupported`); Metal: the GPU is in `MTLGPUFamilyMetal3`). Software adapters are
 * listed, with CRGPU_ADAPTER_TYPE_SOFTWARE. No adapter is a count of 0, not
 * a failure.
 *
 * A GPU added after the instance was created is not listed, and one removed
 * stays listed with no device creatable on it; a new instance lists the
 * system as it is then. Listing keeps nothing on an adapter. D3D12 answers an
 * adapter's features only through a device, so on D3D12
 * crgpu_instance_create() creates a device on each adapter in turn and
 * releases it before the next: a discrete GPU may wake briefly then.
 *
 * The adapters and the array belong to the instance and are released by
 * crgpu_instance_destroy(); the caller frees neither.
 *
 * Thread: may overlap any call on the same instance, and on its adapters,
 * except crgpu_instance_destroy(). It only reads the list.
 *
 * @param[in]  instance           Instance to list adapters of.
 * @param[out] out_adapters       Receives a pointer to the instance's array,
 *                                or NULL when there are none.
 * @param[out] out_adapters_count Receives the number of adapters in it.
 *
 * @retval CR_SUCCESS Both outputs were written.
 * @retval CR_RESULT_GPU_INVALID_INSTANCE `instance` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_adapters` or
 *         `out_adapters_count` is NULL.
 */
CR_RESULT crgpu_adapter_enumerate(
    crgpu_instance instance,
    const crgpu_adapter **out_adapters,
    uint32_t *out_adapters_count);

/**
 * @brief Reads what an adapter is and can do.
 *
 * Creates nothing on the adapter.
 *
 * Thread: may overlap any call on the same adapter or its instance,
 * crgpu_device_create() on it included, except
 * crgpu_instance_destroy(). The properties were read when the instance
 * was created.
 *
 * @param[in]  adapter        Adapter to query.
 * @param[out] out_properties Receives its properties, and those of every
 *                            struct chained onto it.
 *
 * @retval CR_SUCCESS `out_properties` and its chain were filled in.
 * @retval CR_RESULT_GPU_INVALID_ADAPTER `adapter` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_properties` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `out_properties->base.type` is not
 *         CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in the chain is not one
 *         of the limits structs this build declares.
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN One limits struct is in the
 *         chain twice.
 */
CR_RESULT crgpu_adapter_get_properties(
    crgpu_adapter adapter,
    CRGPU_ADAPTER_PROPERTIES *out_properties);

/**
 * @brief What an adapter can do with a format: a bitmask of
 * CRGPU_FORMAT_CAPABILITY_* values, from crgpu_adapter_get_format_capabilities().
 *
 * Each bit is the graphics API's own answer for the format the backend
 * makes for that use, read when the instance lists its adapters. A bit's
 * meaning never changes; new uses are new bits. Since 0.4.0.
 *
 * @see CRGPU_FORMAT_CAPABILITY_Constants
 */
typedef uint32_t CRGPU_FORMAT_CAPABILITIES;

/**
 * @name Format Capability Flags
 * @anchor CRGPU_FORMAT_CAPABILITY_Constants
 *
 * The uses crgpu_adapter_get_format_capabilities() reports, each the
 * graphics API's answer for the native format the backend makes for it.
 */
/** @{ */
enum {
	/** Read by a shader through a sampled image binding
	 * (CRGPU_IMAGE_USAGE_SAMPLED): loaded, or sampled with nearest
	 * filtering. Vulkan: `SAMPLED_IMAGE`. D3D12: `SHADER_LOAD` of the
	 * format a shader reads it in (a depth format's readable twin). Metal:
	 * every pixel format the backend maps. */
	CRGPU_FORMAT_CAPABILITY_SAMPLED                  = 1 << 0,
	/** Sampled with linear filtering. Never without SAMPLED.
	 * Vulkan: `SAMPLED_IMAGE_FILTER_LINEAR`. D3D12: `SHADER_SAMPLE`. Metal:
	 * the feature set tables' "Filter", and for the 32-bit float formats
	 * `supports32BitFloatFiltering`. */
	CRGPU_FORMAT_CAPABILITY_FILTERED                 = 1 << 1,
	/** Written by a shader through a storage image binding
	 * (CRGPU_IMAGE_USAGE_STORAGE), whether or not the shader declares the
	 * format. Vulkan: `STORAGE_IMAGE` and `STORAGE_WRITE_WITHOUT_FORMAT`.
	 * D3D12: `TYPED_UNORDERED_ACCESS_VIEW` and `UAV_TYPED_STORE`. Metal:
	 * "Write". */
	CRGPU_FORMAT_CAPABILITY_STORAGE                  = 1 << 2,
	/** Rendered into as a colour attachment
	 * (CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT). Vulkan: `COLOR_ATTACHMENT`.
	 * D3D12: `RENDER_TARGET`. Metal: "Color". */
	CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT         = 1 << 3,
	/** Blended into as a colour attachment: a graphics pipeline
	 * whose enabled blend attachment has a format without it is refused
	 * with CR_RESULT_GPU_INVALID_FORMAT. Never without COLOR_ATTACHMENT.
	 * Vulkan: `COLOR_ATTACHMENT_BLEND`. D3D12: `BLENDABLE`. Metal:
	 * "Blend". */
	CRGPU_FORMAT_CAPABILITY_BLEND                    = 1 << 4,
	/** Rendered into as the depth/stencil attachment
	 * (CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT). Vulkan:
	 * `DEPTH_STENCIL_ATTACHMENT`. D3D12: `DEPTH_STENCIL`. Metal: the
	 * depth formats it maps (D16_UNORM, D32_FLOAT, D32_FLOAT_S8X24_UINT). */
	CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT = 1 << 5,
	/** A vertex attribute's format
	 * (crgpu_vertex_attribute_desc::format). Vulkan: the buffer features'
	 * `VERTEX_BUFFER`. D3D12: `IA_VERTEX_BUFFER`. Metal: an MTLVertexFormat
	 * the backend maps. */
	CRGPU_FORMAT_CAPABILITY_VERTEX                   = 1 << 6,
	/** Copied both ways between a buffer and an image by
	 * crgpu_command_list_copy_buffer_to_image() and _copy_image_to_buffer():
	 * the format has a texel block and one aspect (never a combined
	 * depth-stencil format, whose aspect no copy desc names), and Vulkan
	 * `TRANSFER_SRC` and `TRANSFER_DST`; D3D12 a texture format; Metal a
	 * pixel format it maps. */
	CRGPU_FORMAT_CAPABILITY_COPY                     = 1 << 7,
	/** Read, as well as written, by a shader through a
	 * storage image binding, whether or not the shader declares the format.
	 * Never without STORAGE. Vulkan: `STORAGE_IMAGE` and
	 * `STORAGE_READ_WITHOUT_FORMAT`. D3D12: `UAV_TYPED_LOAD` with
	 * STORAGE's bits. Metal: the format is in the device's
	 * `readWriteTextureSupport` tier. */
	CRGPU_FORMAT_CAPABILITY_STORAGE_READ             = 1 << 8,
	/** An image of 2 samples a pixel (crgpu_image_multisample_desc) as an
	 * attachment of the kind the format has (COLOR_ATTACHMENT or
	 * DEPTH_STENCIL_ATTACHMENT), and a pipeline of 2 samples drawing into
	 * it. Never without one of those two bits. Vulkan: 2 in
	 * `vkGetPhysicalDeviceImageFormatProperties`' `sampleCounts` for a 2D,
	 * optimally tiled image of that attachment usage, and in the device's
	 * `framebufferColorSampleCounts` (colour) or both
	 * `framebufferDepthSampleCounts` and `framebufferStencilSampleCounts`
	 * (a depth format, the stencil one only with stencil). D3D12:
	 * `MULTISAMPLE_RENDERTARGET` in `FORMAT_SUPPORT1` and
	 * `CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS)`
	 * reporting at least one quality level for that count. Metal: the
	 * device's `supportsTextureSampleCount:` for the count, for a format
	 * Apple's tables give MSAA. Card A4. Since 0.7.0. */
	CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2           = 1 << 9,
	/** The same for 4 samples a pixel. Since 0.7.0. */
	CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4           = 1 << 10,
	/** The same for 8 samples a pixel. Since 0.7.0. */
	CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8           = 1 << 11,
	/** A multisampled colour attachment of the format may be resolved, by
	 * averaging, into a single-sampled image of the same format in a pass
	 * (crgpu_rendering_resolve_desc). Never without COLOR_ATTACHMENT and a
	 * SAMPLE_COUNT bit; never for an integer format. Vulkan: a colour
	 * attachment format that is not an integer one (`VK_RESOLVE_MODE_AVERAGE_BIT`
	 * takes only float and normalized formats). D3D12:
	 * `MULTISAMPLE_RESOLVE` in `FORMAT_SUPPORT1`. Metal: Apple's tables'
	 * resolve column for the family. Card A4. Since 0.7.0. */
	CRGPU_FORMAT_CAPABILITY_RESOLVE                  = 1 << 12
};
/** @} */

/**
 * @brief Reports what an adapter can do with a format.
 *
 * Each bit is the graphics API's answer for the native format this backend
 * makes for that use, read when the instance was created: Vulkan's format
 * properties, D3D12's `CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT)`,
 * and on Metal, which has no such query, Apple's feature set tables by GPU
 * family with the device's own properties where it has one
 * (CRGPU_FORMAT_CAPABILITIES). A format the backend makes nothing of
 * reports 0. A TYPELESS format, a format a backend makes as another, and a
 * video or palette format report CRGPU_FORMAT_CAPABILITY_COPY at most: what
 * the rest would mean differs by backend.
 *
 * The answer is the adapter's: an image of a block-compressed format still
 * needs a device created with its family's feature bit. Two adapters, or
 * two backends, may answer differently; that is what the call is for.
 *
 * Checks `adapter`, then `format`, then `out_flags`; nothing is written on a
 * refusal. A destroyed adapter's instance is refused as a NULL one in
 * Debug.
 *
 * Thread: may overlap any call on the same adapter or its instance,
 * crgpu_device_create() on it included, except crgpu_instance_destroy().
 * It reads what the instance recorded. Since 0.4.0.
 *
 * @param[in]  adapter   Adapter to ask about.
 * @param[in]  format    Format to ask about: any value CRGPU_FORMAT names
 *                       but CRGPU_FORMAT_UNKNOWN.
 * @param[out] out_flags Receives its CRGPU_FORMAT_CAPABILITIES; 0 is an
 *                       answer, not a failure.
 *
 * @retval CR_SUCCESS `out_flags` was written.
 * @retval CR_RESULT_GPU_INVALID_ADAPTER `adapter` is NULL.
 * @retval CR_RESULT_GPU_INVALID_FORMAT `format` is CRGPU_FORMAT_UNKNOWN or a
 *         value CRGPU_FORMAT doesn't name (116 to 129, 133 to 999, past
 *         1027). Nothing is written.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_flags` is NULL.
 */
CR_RESULT crgpu_adapter_get_format_capabilities(
    crgpu_adapter adapter,
    CRGPU_FORMAT format,
    CRGPU_FORMAT_CAPABILITIES *out_flags);

/**
 * @brief Reports whether a device on an adapter can present to a surface.
 *
 * Vulkan: `vkGetPhysicalDeviceSurfaceSupportKHR` for the family direct
 * queues are made from. D3D12 and Metal: true. False on every backend for an
 * adapter without CRGPU_FEATURE_PRESENT.
 *
 * @param[in]  adapter       Adapter to ask about.
 * @param[in]  surface       Surface to present to.
 * @param[out] out_supported Receives the answer. False is an answer, not a
 *                           failure.
 *
 * @retval CR_SUCCESS `out_supported` was written.
 * @retval CR_RESULT_GPU_INVALID_ADAPTER `adapter` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SURFACE `surface` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_supported` is NULL.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails.
 */
CR_RESULT crgpu_adapter_supports_surface(
    crgpu_adapter adapter,
    crgpu_surface surface,
    bool *out_supported);

/**
 * @brief What the caller decides when creating a device. No field has a
 * default: a zeroed desc asks for no features and no queues, which is
 * refused.
 */
typedef struct crgpu_device_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_DEVICE_DESC; `next` is NULL (nothing is
	 * chained onto this struct yet). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The features the device has (CRGPU_FEATURE_*), each of which the
	 * adapter must support. Anything not asked for here the device lacks. */
	CRGPU_FEATURES required_features;
	/**
	 * How many queues of each kind the device has. For each of the adapter's
	 * CRGPU_ADAPTER_PROPERTIES::queue_pools, the counts of the kinds it
	 * serves add up to at most its `max_queues`. Their sum is at least 1.
	 * Vulkan makes each kind from one queue family: direct queues from the
	 * first family with graphics; compute queues from the first family with
	 * compute and without graphics, else the direct family; copy queues from
	 * the first family with transfer and neither graphics nor compute, else
	 * the compute family. That rule is what the adapter's pools report.
	 *
	 * Carrottus GPU sets no queue priority: Vulkan gets the same value for every
	 * queue, D3D12 `D3D12_COMMAND_QUEUE_PRIORITY_NORMAL`. The order work on
	 * different queues runs in is the driver's. No kind promises hardware of
	 * its own: see CRGPU_QUEUE_POOL_ENGINE.
	 */
	uint32_t direct_queue_count;
	/** As #direct_queue_count, for CRGPU_COMMAND_LIST_TYPE_COMPUTE. */
	uint32_t compute_queue_count;
	/** As #direct_queue_count, for CRGPU_COMMAND_LIST_TYPE_COPY. */
	uint32_t copy_queue_count;
	/**
	 * The most descriptors other than samplers (sampled and storage images,
	 * uniform and storage buffers, texel buffer views) the device's
	 * descriptor pools and bindless table hold at once, together. At most the
	 * adapter's CRGPU_ADAPTER_PROPERTIES::max_descriptors. A pool's share
	 * is the sum of its crgpu_descriptor_pool_desc::pool_sizes counts, a
	 * SAMPLER count going to #max_samplers instead and a
	 * COMBINED_IMAGE_SAMPLER count to both. A pool that would go past it is
	 * refused with CR_RESULT_GPU_OUT_OF_DESCRIPTORS, on every backend; what a
	 * pool's destroy gives back may be fragmented, so a pool can be refused
	 * even when the count left would hold it. 0 is a device with no
	 * descriptors: every pool is refused. With CRGPU_FEATURE_BINDLESS, the
	 * table's size (the three counts of CRGPU_BINDLESS_LIMITS) comes out of
	 * it when the device is created.
	 *
	 * D3D12: the size of the shader-visible CBV/SRV/UAV heap, made with the
	 * device. Vulkan and Metal: a count the device keeps.
	 */
	uint32_t max_descriptors;
	/** As #max_descriptors, for samplers, against
	 * CRGPU_ADAPTER_PROPERTIES::max_samplers. D3D12: the size of the
	 * shader-visible sampler heap. */
	uint32_t max_samplers;
	/** Name for debuggers and validation messages, or NULL. Copied, in every
	 * build; see cr_debug_name_set(). */
	const char *debug_name;
} crgpu_device_desc;

/**
 * @brief Creates a device on an adapter, with the features, queues and
 * descriptor budget the caller asks for.
 *
 * One device per adapter at a time, on every backend: D3D12 hands back the
 * same device to a second `D3D12CreateDevice` on one adapter, and Metal has
 * one `MTLDevice` per GPU, so a second device would not be a separate one
 * there.
 *
 * Thread: may overlap any call on the same adapter, this one included,
 * except crgpu_instance_destroy(). Of two creates on one adapter at once,
 * one gets the device and the other CR_RESULT_GPU_ADAPTER_IN_USE (the
 * claim is an atomic exchange on the adapter).
 *
 * The rule is one device per GPU in the process, across instances too, and
 * that part is the caller's: two instances list two adapters for one GPU,
 * which Carrottus GPU does not compare. On D3D12 a device made through each would
 * be one native device under two handles. Compare
 * CRGPU_ADAPTER_PROPERTIES::adapter_id.
 *
 * Everything the device needs is made here, not on first use: its queues,
 * its bindless table when CRGPU_FEATURE_BINDLESS is asked for, and on D3D12
 * its shader-visible descriptor heaps, sized by the budget.
 *
 * Vulkan: `vkCreateDevice` with the base set Carrottus GPU relies on
 * (`dynamicRendering`, `synchronization2`, `timelineSemaphore`,
 * `bufferDeviceAddress`, all required by Vulkan 1.3) and the extensions and
 * feature bits `required_features` needs, and nothing else. D3D12:
 * `D3D12CreateDevice` at feature level 12_0. Metal: the queues on the
 * adapter's `MTLDevice`.
 *
 * @param[in]  adapter    Adapter to create the device on.
 * @param[in]  desc       What the caller decides.
 * @param[out] out_device Receives the new device on success; NULL on
 *                        failure.
 *
 * @retval CR_SUCCESS The device was created.
 * @retval CR_RESULT_GPU_INVALID_ADAPTER `adapter` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_DEVICE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_device` is NULL.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED A bit of
 *         `desc->required_features` is not in the adapter's
 *         `supported_features`; or CRGPU_FEATURE_TASK_SHADING is asked for
 *         without CRGPU_FEATURE_MESH_SHADING (since 0.7.0).
 * @retval CR_RESULT_ZERO_SIZE The three queue counts are all 0.
 * @retval CR_RESULT_GPU_TOO_MANY_QUEUES The counts of the kinds one of the
 *         adapter's pools serves add up to more than its `max_queues`.
 * @retval CR_RESULT_GPU_DESCRIPTOR_BUDGET_TOO_LARGE `desc->max_descriptors`
 *         or `desc->max_samplers` is above the adapter's limit.
 * @retval CR_RESULT_GPU_OUT_OF_DESCRIPTORS CRGPU_FEATURE_BINDLESS is asked
 *         for and the bindless table doesn't fit in the budget.
 * @retval CR_RESULT_GPU_ADAPTER_IN_USE The adapter already has a device.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_device_destroy()
 */
CR_RESULT crgpu_device_create(
    crgpu_adapter adapter,
    const crgpu_device_desc *desc,
    crgpu_device *out_device);

/**
 * @brief Destroys a device and its queues, and frees its adapter for
 * another.
 *
 * Also the way back from a lost device (a GPU hang or reset, a driver update,
 * an unplugged GPU):
 *
 * 1. Destroy everything made from the lost device, then the device.
 * 2. Create a device on the same adapter.
 * 3. If that fails, whatever the result, destroy the instance and create a
 *    new one; find the GPU there by CRGPU_ADAPTER_PROPERTIES::adapter_id,
 *    else by its hardware IDs, else choose again. A driver update or an
 *    unplugged GPU leaves the old adapter unusable; a hang or reset usually
 *    does not.
 *
 * @warning Every object created from the device must be destroyed first, and
 * every submission to its queues must have finished (or the device be lost).
 * Nothing else may be using the device or its queues: no call on either is
 * in progress. A debug build checks the first: it prints the kinds of
 * object still alive, with their counts, and asserts.
 *
 * @param[in] device Device to destroy. NULL does nothing.
 */
void crgpu_device_destroy(crgpu_device device);

/**
 * @brief Returns the adapter a device was created on.
 *
 * @param[in] device Device to query.
 *
 * @return The adapter, or NULL if `device` is NULL.
 */
crgpu_adapter crgpu_device_get_adapter(crgpu_device device);

/**
 * @brief Returns the features a device was created with: its
 * crgpu_device_desc::required_features.
 *
 * @param[in] device Device to query.
 *
 * @return The features, or 0 if `device` is NULL.
 */
CRGPU_FEATURES crgpu_device_get_features(crgpu_device device);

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
 * own (Metal has no query for it).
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

/**
 * @brief Reads how much memory the graphics API offers the process on the
 * device's GPU, and how much it uses (CRGPU_MEMORY_BUDGET).
 *
 * Asks the graphics API at each call; nothing is cached, so two calls may
 * differ with nothing done between them (another process allocated, the OS
 * moved the budget). Cheap enough to call once a frame: no allocation, no
 * GPU work, no wait. Nothing tells the caller when the budget changes; the
 * caller reads it as often as it needs to.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it, except crgpu_device_destroy(). It only reads, and each graphics
 * API's query needs no lock of the caller's (Vulkan's physical-device query
 * is not externally synchronized; DXGI's and Metal's properties are safe
 * from any thread).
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
 * Since 0.7.0.
 */
CR_RESULT crgpu_device_get_memory_budget(
    crgpu_device device,
    CRGPU_MEMORY_BUDGET *out_budget);

/**
 * @brief The kind of work a command list, allocator or queue carries.
 */
typedef uint32_t CRGPU_COMMAND_LIST_TYPE;
enum {
	/** Graphics, compute and copy commands. */
	CRGPU_COMMAND_LIST_TYPE_DIRECT = 0,
	/** Copy commands only. */
	CRGPU_COMMAND_LIST_TYPE_COPY = 1,
	/**
	 * A bundle: draw state recorded once and replayed inside a direct
	 * command list. @see CRGPU_EXT_BUNDLES
	 */
	CRGPU_COMMAND_LIST_TYPE_BUNDLE = 2,
	/** Compute and copy commands. */
	CRGPU_COMMAND_LIST_TYPE_COMPUTE = 3
};

/**
 * @brief Returns one of the queues a device was created with.
 *
 * The device owns the queue; it is not destroyed by the caller. The same kind
 * and index always give the same queue.
 *
 * A resource is used on queues of one kind unless it was created with a
 * crgpu_resource_queue_kinds_desc; kinds in one pool (CRGPU_QUEUE_POOL)
 * share a Vulkan family, and sharing among them costs nothing (card S94).
 *
 * @param[in]  device    Device to get the queue from.
 * @param[in]  type      Kind of queue: DIRECT, COMPUTE or COPY.
 * @param[in]  index     Which queue of that kind, below the count the device
 *                       was created with.
 * @param[out] out_queue Receives the queue on success.
 *
 * @retval CR_SUCCESS `out_queue` was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `type` is BUNDLE, or not a
 *         kind of command list.
 * @retval CR_RESULT_INDEX_OUT_OF_RANGE `index` is not below the count the
 *         device was created with for `type`.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_queue` is NULL.
 */
CR_RESULT crgpu_command_queue_get(
    crgpu_device device,
    CRGPU_COMMAND_LIST_TYPE type,
    uint32_t index,
    crgpu_command_queue *out_queue);

/**
 * @brief Submits closed command lists to a queue for execution.
 *
 * Performs no synchronization with a swap chain; use
 * crgpu_command_queue_submit_lists_synced() when rendering to one, or
 * crgpu_command_queue_submit() to wait on fences and signal one yourself.
 *
 * A queue is an object of its own, used by one caller at a time on every
 * backend (@ref cr_threads "Threads"), and independent of its device and
 * of the other queues. This, crgpu_command_queue_submit_lists_synced(),
 * crgpu_command_queue_submit(), crgpu_command_queue_wait_idle() and
 * crgpu_swap_chain_present() on the swap chain's queue are each a use of
 * the queue, and so is any use of its native queue. Vulkan requires this
 * (its queue is externally synchronized) and Carrottus GPU takes no lock for it;
 * D3D12 and Metal would allow more, but the rule is the same everywhere so
 * that code written on one runs on all. Two different queues may be used
 * at once. A debug build asserts on every backend when two uses of one
 * queue overlap.
 *
 * @param[in] queue          Queue to submit to.
 * @param[in] cmd_lists      Array of command lists, each closed with
 *                           crgpu_command_list_end().
 * @param[in] cmd_list_count Number of elements in `cmd_lists`.
 *
 * @retval CR_SUCCESS The command lists were submitted.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_QUEUE `queue` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd_lists` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `cmd_list_count` is 0.
 * @retval CR_RESULT_GPU_DEVICE_LOST The device was lost: nothing is
 *         submitted.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_command_queue_submit_lists(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count);

/**
 * @brief Submits command lists synchronized with a swap chain.
 *
 * Waits for the swap chain's acquired image and signals what
 * crgpu_swap_chain_present() and the next
 * crgpu_swap_chain_acquire_next_image() wait on. Call this instead of
 * crgpu_command_queue_submit_lists() when rendering to a swap chain. It is
 * crgpu_command_queue_submit() with only the command lists and
 * crgpu_submit_desc::swap_chain set; use that to signal a fence as well.
 *
 * @param[in] queue          Queue to submit to.
 * @param[in] cmd_lists      Array of closed command lists.
 * @param[in] cmd_list_count Number of elements in `cmd_lists`.
 * @param[in] swap_chain     Swap chain to synchronize with.
 *
 * @retval CR_SUCCESS The command lists were submitted.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_QUEUE `queue` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd_lists` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `cmd_list_count` is 0.
 * @retval CR_RESULT_GPU_INVALID_SWAP_CHAIN `swap_chain` is NULL.
 * @retval CR_RESULT_GPU_DEVICE_LOST The device was lost: nothing is
 *         submitted.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_command_queue_submit_lists_synced(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count,
    crgpu_swap_chain swap_chain);

/**
 * @brief What crgpu_command_queue_submit() submits and how it is synchronized.
 */
typedef struct crgpu_submit_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_SUBMIT_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Array of closed command lists to submit, read during the call
	 * only. */
	const crgpu_command_list *cmd_lists;
	/** Number of elements in cmd_lists. */
	uint32_t cmd_list_count;

	/**
	 * GPU-to-GPU sync: fences this submission waits on, each until it
	 * reaches its value in #wait_fence_values, before any of its commands
	 * runs. A fence may be waited on by any queue of its device. The
	 * submission that signals a value is submitted before any submission
	 * that waits on it: waiting on a value nothing has been asked to signal
	 * is outside the contract (Vulkan, D3D12 and Metal each allow it, with
	 * rules that differ; a value never signaled stops the queue for good).
	 * Vulkan: a timeline semaphore wait at
	 * VK_PIPELINE_STAGE_ALL_COMMANDS_BIT (the backend submits with
	 * vkQueueSubmit); D3D12: ID3D12CommandQueue::Wait; Metal: the waits
	 * encoded in a command buffer of their own, holding nothing else,
	 * committed ahead of the lists' buffers on the same queue. Borrowed for
	 * the call. Since 0.7.0 (card S11 f, in place of the semaphores).
	 */
	const crgpu_fence *wait_fences;
	/** One value per entry of #wait_fences. Borrowed for the call. */
	const uint64_t *wait_fence_values;
	/** Number of entries of #wait_fences and #wait_fence_values. */
	uint32_t wait_fence_count;

	/**
	 * CPU-to-GPU sync: fence to signal when execution completes. Optional,
	 * can be NULL.
	 */
	crgpu_fence signal_fence;

	/**
	 * The value #signal_fence is signaled to once every command list of
	 * this submission has run. Ignored if #signal_fence is NULL. It is the
	 * caller's to choose, and must be greater than every value the fence has
	 * been signaled to or has been asked to be signaled to by a submission
	 * that hasn't finished: a fence's value only goes up.
	 */
	uint64_t signal_fence_value;

	/**
	 * Swap chain the submission renders to. Optional, can be NULL. When set,
	 * the submission is synchronized with it as
	 * crgpu_command_queue_submit_lists_synced() does - it waits for the acquired
	 * image and signals what crgpu_swap_chain_present() and the next
	 * crgpu_swap_chain_acquire_next_image() wait on - in addition to the
	 * fence waits and the fence above. The swap chain's own sync stays
	 * inside it.
	 */
	crgpu_swap_chain swap_chain;
} crgpu_submit_desc;

/**
 * @brief Submits command lists with caller-chosen synchronization.
 *
 * @param[in] queue Queue to submit to.
 * @param[in] desc  Command lists to submit, the fences and values to wait
 *                  on, the fence to signal and the value to signal it to,
 *                  and the swap chain to synchronize with.
 *
 * @retval CR_SUCCESS The command lists were submitted.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_QUEUE `queue` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_SUBMIT_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `desc->cmd_lists` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `desc->cmd_list_count` is 0.
 * @retval CR_RESULT_GPU_INVALID_FENCE `desc->wait_fence_count` is not 0 and
 *         `desc->wait_fences` or `desc->wait_fence_values` is NULL, or an
 *         entry of `desc->wait_fences` is NULL (or, in a Debug build,
 *         destroyed). A fence of another device is outside the contract, as
 *         `signal_fence` of another device is (no check, no result).
 * @retval CR_RESULT_GPU_DEVICE_LOST The device was lost: nothing is
 *         submitted.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_command_queue_submit(
    crgpu_command_queue queue,
    const crgpu_submit_desc *desc);

/**
 * @brief Blocks the calling thread until all work submitted to a queue has
 * completed.
 *
 * Equivalent to vkQueueWaitIdle. Prefer fence-based synchronization in hot
 * paths.
 *
 * A use of the queue: nothing else may use the queue until this returns
 * (see crgpu_command_queue_submit_lists()).
 *
 * @param[in] queue Queue to wait on.
 */
void crgpu_command_queue_wait_idle(crgpu_command_queue queue);

/**
 * @brief Configuration descriptor for a command allocator.
 */
typedef struct crgpu_command_allocator_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/**
	 * The kind of command list recorded into the allocator.
	 * @see CRGPU_COMMAND_LIST_TYPE
	 */
	CRGPU_COMMAND_LIST_TYPE type;
	/** Reserved: no backend reads it. Set to 0. */
	uint32_t flags;
	// uint32_t queue_family_index;
} crgpu_command_allocator_desc;

/**
 * @brief Creates a command allocator on a device.
 *
 * @param[in]  device        Device to create the allocator on.
 * @param[in]  desc          Allocator configuration.
 * @param[out] out_allocator Receives the new allocator on success.
 *
 * @retval CR_SUCCESS The allocator was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_allocator` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `desc->type` is not a kind
 *         of command list, or the device was created with no queue of that
 *         kind (crgpu_device_desc): its lists would have nowhere to be
 *         submitted. A BUNDLE allocator needs a DIRECT queue.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_command_allocator_destroy()
 */
CR_RESULT crgpu_command_allocator_create(
    crgpu_device device,
    const crgpu_command_allocator_desc *desc,
    crgpu_command_allocator *out_allocator);

/**
 * @brief Destroys a command allocator.
 *
 * @param[in] allocator Allocator to destroy.
 */
void crgpu_command_allocator_destroy(crgpu_command_allocator allocator);

/**
 * @brief Resets a command allocator so its memory can be recorded into
 * again.
 *
 * Until an allocator is reset, every recording made into it keeps the
 * memory it took, on a backend that pools command memory in the allocator
 * (D3D12; Vulkan's pool with its buffers reset one at a time). Opening a
 * command list again does not give that memory back. A caller that records
 * every frame resets each allocator once the GPU is done with it, or memory
 * grows for as long as the allocator lives.
 *
 * Two rules hold on every backend:
 *
 * - Reset only when no recording made into the allocator is still
 *   executing on the GPU, and no command list of the allocator is open for
 *   recording.
 * - A recording made into the allocator before the reset must not be
 *   submitted after it. Open the list and record again.
 *
 * @param[in] allocator Allocator to reset.
 *
 * @retval CR_SUCCESS The allocator was reset.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR `allocator` is NULL.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The graphics API failed to reset
 *         it.
 */
CR_RESULT crgpu_command_allocator_reset(crgpu_command_allocator allocator);

/**
 * @brief Creates a command list that records into a command allocator.
 *
 * @param[in]  allocator    Allocator the command list records into.
 * @param[out] out_cmd_list Receives the new command list on success.
 *
 * @retval CR_SUCCESS The command list was created.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR `allocator` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_cmd_list` is NULL.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_command_list_destroy()
 */
CR_RESULT crgpu_command_list_create(
    crgpu_command_allocator allocator,
    crgpu_command_list *out_cmd_list);

/**
 * @brief Destroys a command list.
 *
 * @param[in] cmd Command list to destroy.
 */
void crgpu_command_list_destroy(crgpu_command_list cmd);

/**
 * @brief Opens a command list for recording.
 *
 * Resets the command list's state tracking and puts it in recording mode.
 *
 * What is recorded between this and crgpu_command_list_end() is submitted
 * once. To run the same commands again, open the list and record them
 * again: a Metal command buffer is committed once, and Vulkan's is begun as
 * a one-time submit.
 *
 * @warning A command list is recorded by one caller at a time: no two calls
 * on it, this one and every `crgpu_command_list_*` call included, overlap
 * (@ref cr_threads "Threads").
 *
 * @warning Submitting one recording a second time is undefined behavior.
 *
 * @warning Recording a crgpu_command_list_*() call into a list that is not open
 * (before this call, or after crgpu_command_list_end()) is undefined
 * behavior: Vulkan and D3D12 both refuse it, and a driver may fault.
 *
 * @warning Do not open a list while its last recording may still be
 * executing on the GPU: Vulkan cannot reset a command buffer that is
 * pending. To record while that one runs, record into another list.
 *
 * @warning At most one command list of an allocator is open at a time: end
 * it before opening another list of the same allocator. D3D12 refuses to
 * open a second list on an allocator another open list is recording into,
 * and the list is left closed, so what is then recorded into it is
 * undefined. To keep two lists open at once, make them from two
 * allocators. A debug build asserts this on every backend, and asserts in
 * crgpu_command_allocator_reset() that no list of the allocator is open.
 *
 * @param[in] cmd Command list to open.
 */
void crgpu_command_list_begin(crgpu_command_list cmd);

/**
 * @brief Closes a command list, making it ready to submit to a queue.
 *
 * @param[in] cmd Command list to close.
 */
void crgpu_command_list_end(crgpu_command_list cmd);

/**
 * @brief Bitmask of fence creation flags.
 */
typedef uint32_t CRGPU_FENCE_FLAGS;
enum {
	/** No flags. */
	CRGPU_FENCE_FLAG_NONE = 0,
	/**
	 * The fence can be shared with another process or graphics API. D3D12:
	 * `D3D12_FENCE_FLAG_SHARED`. Vulkan and Metal have nothing to select at
	 * creation and ignore it.
	 */
	CRGPU_FENCE_FLAG_SHARED = 1 << 0
};

/**
 * @brief Creates a fence: a counter the GPU raises as submitted work
 * finishes, and the CPU reads and waits on.
 *
 * A fence holds one 64-bit value that only goes up. A submission raises it
 * to a value the caller chooses (crgpu_submit_desc::signal_fence_value)
 * once its command lists have run; crgpu_fence_signal() raises it from the
 * CPU. crgpu_fence_get_value() reads it and crgpu_fence_wait()
 * blocks until it reaches a value. There is nothing to reset: a fence is
 * reused by signaling it to a higher value.
 *
 * Maps to: a timeline VkSemaphore (Vulkan), ID3D12Fence (D3D12),
 * MTLSharedEvent (Metal).
 *
 * @param[in]  device        Device that owns the fence.
 * @param[in]  flags         Fence creation flags.
 * @param[in]  initial_value Value the fence starts at.
 * @param[out] out_fence     Receives the new fence on success.
 *
 * @retval CR_SUCCESS The fence was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_fence` is NULL.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_fence_destroy()
 */
CR_RESULT crgpu_fence_create(
    crgpu_device device,
    CRGPU_FENCE_FLAGS flags,
    uint64_t initial_value,
    crgpu_fence *out_fence);

/**
 * @brief Destroys a fence.
 *
 * @warning Every submission that signals the fence must have finished, and
 * no crgpu_fence_wait() may be waiting on it.
 *
 * @param[in] fence Fence to destroy.
 */
void crgpu_fence_destroy(crgpu_fence fence);

/**
 * @brief Reads the value a fence has reached.
 *
 * It is the highest value signaled so far by work that has finished or by
 * crgpu_fence_signal(), not a value a submission still running has been
 * asked to signal.
 *
 * Thread: may overlap any call on the fence and its device except
 * crgpu_fence_destroy() and destroying the device.
 *
 * @param[in] fence Fence to read.
 *
 * @return The fence's value, or 0 if `fence` is NULL or the graphics API
 *         fails to read it.
 */
uint64_t crgpu_fence_get_value(crgpu_fence fence);

/**
 * @brief Signals a fence to a value from the CPU.
 *
 * Thread: may overlap crgpu_fence_wait() and
 * crgpu_fence_get_value() on the same fence, and any call on the device
 * except destroying it. Two signals of one fence at once are the caller's
 * to prevent.
 *
 * @param[in] device Device that owns the fence.
 * @param[in] fence  Fence to signal.
 * @param[in] value  Value to signal the fence to. Greater than its current
 *                   value and than every value a submission that hasn't
 *                   finished has been asked to signal it to.
 *
 * @retval CR_SUCCESS The fence was signaled.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_FENCE `fence` is NULL.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The graphics API failed to signal
 *         it.
 */
CR_RESULT crgpu_fence_signal(
    crgpu_device device,
    crgpu_fence fence,
    uint64_t value);

/**
 * @brief Blocks the calling thread until one or all of the given fences have
 * reached the given values.
 *
 * `fences[i]` is waited on until its value is at least `values[i]`. A fence
 * already there counts at once, so a wait for a value of 0 never blocks.
 *
 * Thread: may overlap any call on the device and on the fences - another
 * wait, crgpu_fence_get_value(), crgpu_fence_signal(), a submission
 * that signals them - except destroying the device or one of the fences.
 * Each wait has its own native wait object.
 *
 * @param[in] device      Device that owns the fences.
 * @param[in] fences      Array of fences to wait on. No entry may be NULL.
 * @param[in] values      Array of the value to wait for on each fence.
 * @param[in] fence_count Number of elements in `fences` and in `values`. At
 *                        most 64.
 * @param[in] wait_all    If true, waits for every fence; if false, for at
 *                        least one.
 * @param[in] timeout_ns  Longest time to wait, in nanoseconds. UINT64_MAX waits
 *                        without limit; 0 only checks.
 *
 * @retval CR_SUCCESS The fences reached their values within the timeout.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_FENCE `fences` is NULL, or one of its
 *         entries is.
 * @retval CR_RESULT_NULL_OBJECT `values` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `fence_count` is 0.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS `fence_count` is above 64.
 * @retval CR_RESULT_GPU_FENCE_WAIT_TIMED_OUT The timeout ran out first.
 * @retval CR_RESULT_GPU_DEVICE_LOST The device was lost, before the wait or
 *         during it: the fences will never reach their values. A wait with
 *         no limit still ends then.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_fence_wait(
    crgpu_device device,
    const crgpu_fence *fences,
    const uint64_t *values,
    uint32_t fence_count,
    bool wait_all,
    uint64_t timeout_ns);

/**
 * @brief The kind of memory a buffer is allocated in.
 *
 * One value, not a bitmask. Each kind is a contract that holds on every
 * backend: what the CPU may do with the buffer, what the GPU may do with it,
 * and which usages it may be created with. Where the memory physically is
 * follows from the kind and the device, and is not part of the contract.
 *
 * | Kind            | Map | CPU writes | CPU reads | GPU reads | GPU writes |
 * |-----------------|-----|------------|-----------|-----------|------------|
 * | DEVICE          | no  | -          | -         | yes       | yes        |
 * | UPLOAD          | yes | yes        | no        | yes       | no         |
 * | READBACK        | yes | no         | yes       | no        | copies in  |
 * | DEVICE_MAPPABLE | yes | yes        | yes       | yes       | yes        |
 *
 * Two rules hold for a mapped buffer on every backend, whatever the memory
 * underneath does by itself:
 *
 * - After writing through a mapping, call crgpu_buffer_flush() over the
 *   bytes written, while the buffer is still mapped and before submitting
 *   work that reads them. What the GPU reads from a byte written and not
 *   flushed is undefined.
 * - Before reading through a mapping, call crgpu_buffer_invalidate() over
 *   the bytes to read, while the buffer is mapped and after the work that
 *   wrote them has finished. What the CPU reads from a byte the GPU wrote and
 *   that was not invalidated since is undefined.
 *
 * No kind and no device makes either call optional.
 *
 * Images have no memory kind. An image is always in the device's memory, is
 * never mapped, and is written and read with crgpu_command_list_copy_buffer_to_image()
 * and crgpu_command_list_copy_image_to_buffer().
 *
 * @see CRGPU_MEMORY_KIND_Constants
 */
typedef uint32_t CRGPU_MEMORY_KIND;

/**
 * @name Memory Kinds
 * @anchor CRGPU_MEMORY_KIND_Constants
 */
/** @{ */
enum {
	/**
	 * Not a kind. crgpu_buffer_create() returns
	 * CR_RESULT_GPU_INVALID_MEMORY_KIND for it, as for any value not listed
	 * here: a zeroed desc has not chosen its memory.
	 */
	CRGPU_MEMORY_KIND_NONE = 0,

	/**
	 * @brief The device's memory. Never mapped.
	 *
	 * Valid with every usage. The GPU reads and writes it; the CPU reaches
	 * it only through copies (crgpu_command_list_copy_buffer() from an UPLOAD
	 * buffer, or into a READBACK one). crgpu_buffer_map() returns
	 * CR_RESULT_GPU_INVALID_MEMORY_KIND.
	 *
	 * Vulkan: a memory type with `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT`.
	 * D3D12: `D3D12_HEAP_TYPE_DEFAULT`. Metal: `MTLStorageModePrivate`.
	 */
	CRGPU_MEMORY_KIND_DEVICE = 1,

	/**
	 * @brief Memory the CPU writes and the GPU reads.
	 *
	 * Mappable. The CPU writes through the mapping and flushes; reading
	 * through the mapping is outside the contract. The GPU only reads: the
	 * usage must not include CRGPU_BUFFER_USAGE_STORAGE or
	 * CRGPU_BUFFER_USAGE_TRANSFER_DST, and the buffer is never given to
	 * crgpu_command_list_pipeline_barrier(): it is readable in every way its usage
	 * allows from creation on (CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT
	 * included: a build reads it as it is).
	 *
	 * Vulkan: a memory type with `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT`.
	 * D3D12: `D3D12_HEAP_TYPE_UPLOAD`. Metal: `MTLStorageModeShared` with
	 * `MTLCPUCacheModeWriteCombined`.
	 */
	CRGPU_MEMORY_KIND_UPLOAD = 2,

	/**
	 * @brief Memory the GPU copies into and the CPU reads.
	 *
	 * Mappable. Its usage is exactly CRGPU_BUFFER_USAGE_TRANSFER_DST: the
	 * only thing the GPU does with it is copy into it
	 * (crgpu_command_list_copy_buffer(), crgpu_command_list_copy_image_to_buffer()). The
	 * CPU invalidates and reads through the mapping; writing through it is
	 * outside the contract. It is a copy destination from creation on, and
	 * is given to crgpu_command_list_pipeline_barrier() only in an entry
	 * from CRGPU_RESOURCE_STATE_COPY_DEST to COPY_DEST, between two copies
	 * into the same bytes of it: in one submission, or in a later one the
	 * caller hasn't waited for. It is never in COMMON: crgpu_buffer_barrier's
	 * rules for a submission's first barrier don't apply to it, and an entry
	 * naming COMMON for it is outside the contract.
	 *
	 * Vulkan: a memory type with `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT`, one
	 * that is also `VK_MEMORY_PROPERTY_HOST_CACHED_BIT` if the buffer can
	 * use one. D3D12: `D3D12_HEAP_TYPE_READBACK`. Metal:
	 * `MTLStorageModeShared` with `MTLCPUCacheModeDefaultCache`.
	 */
	CRGPU_MEMORY_KIND_READBACK = 3,

	/**
	 * @brief The device's memory, mapped: everything
	 * CRGPU_MEMORY_KIND_DEVICE allows, and the CPU reads and writes it
	 * too.
	 *
	 * Valid with every usage, shader-writable ones included, and moved
	 * between resource states like a DEVICE buffer. The flush and invalidate
	 * rules apply as to any mapped buffer. Nothing orders a CPU access
	 * against GPU work that is still running: that is the caller's to do.
	 *
	 * Exists only on a device created with
	 * CRGPU_FEATURE_DEVICE_MAPPABLE_MEMORY, which only an adapter without
	 * memory of its own supports. On any other device
	 * crgpu_buffer_create() returns
	 * CR_RESULT_GPU_MEMORY_KIND_NOT_SUPPORTED, and the same data goes in a
	 * DEVICE buffer written through an UPLOAD one.
	 *
	 * Vulkan: a memory type with both `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT`
	 * and `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT`. D3D12:
	 * `D3D12_HEAP_TYPE_CUSTOM` with `D3D12_MEMORY_POOL_L0` and
	 * `D3D12_CPU_PAGE_PROPERTY_WRITE_BACK`. Metal: `MTLStorageModeShared`
	 * with `MTLCPUCacheModeDefaultCache`.
	 */
	CRGPU_MEMORY_KIND_DEVICE_MAPPABLE = 4
};

/** @} */

/**
 * @brief Bitmask defining the intended pipeline binding targets for a GPU
 * buffer.
 *
 * Informs the driver how the memory will be bound within hardware command
 * buffers to allow internal optimization.
 *
 * @see CRGPU_BUFFER_USAGE_Constants
 */
typedef uint32_t CRGPU_BUFFER_USAGE;

/**
 * @name Buffer Pipeline Usage Flags
 * @anchor CRGPU_BUFFER_USAGE_Constants
 *
 * Bitmask flags denoting buffer compatibility. A single buffer can fulfill
 * multiple roles by combining flags via bitwise OR (`|`).
 */
/** @{ */
enum {
	/** No hardware binding target specified. */
	CRGPU_BUFFER_USAGE_NONE = 0,

	/**
	 * Buffer is compatible for binding as a Input Assembler Vertex Stream
	 * (Vertex Buffer).
	 */
	CRGPU_BUFFER_USAGE_VERTEX = 1 << 0,

	/**
	 * Buffer contains index arrays (16-bit or 32-bit indices) for indexed draw
	 * calls (Index Buffer).
	 */
	CRGPU_BUFFER_USAGE_INDEX = 1 << 1,

	/**
	 * @brief Buffer acts as a Uniform/Constant Buffer block (Uniform Buffer
	 * or Constant Buffer).
	 *
	 * Optimized for uniform, read-only shader data accessed globally across
	 * shader stages.
	 */
	CRGPU_BUFFER_USAGE_UNIFORM = 1 << 2,

	/**
	 * @brief Buffer acts as a Shader Storage Buffer Object (SSBO) /
	 * Structured Buffer.
	 *
	 * Typically used for large, variable-sized data structures requiring
	 * read/write capabilities within compute or graphics shaders.
	 */
	CRGPU_BUFFER_USAGE_STORAGE = 1 << 3,

	/**
	 * Buffer can be used as the source of a copy operation (e.g. a staging
	 * buffer read by crgpu_command_list_copy_buffer_to_image).
	 */
	CRGPU_BUFFER_USAGE_TRANSFER_SRC = 1 << 4,

	/**
	 * Buffer can be used as the destination of a copy operation (e.g. a
	 * readback buffer written by crgpu_command_list_copy_image_to_buffer).
	 */
	CRGPU_BUFFER_USAGE_TRANSFER_DST = 1 << 5,

	/**
	 * @brief The buffer holds what an acceleration structure build reads:
	 * vertices, indices, AABBs or instances (CRGPU_EXT_RAY_QUERY).
	 *
	 * A structure's own storage is its handle's
	 * (crgpu_acceleration_structure_create()), and a build's scratch is a
	 * CRGPU_BUFFER_USAGE_STORAGE buffer. Vulkan:
	 * `VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR`,
	 * on a device created with CRGPU_FEATURE_RAY_QUERY (on any other device
	 * the bit is kept and no build can read the buffer). D3D12 and Metal have
	 * nothing to set.
	 */
	CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT = 1 << 6,

	/**
	 * @brief Buffer holds crgpu_draw_indirect_args,
	 * crgpu_draw_indexed_indirect_args or crgpu_dispatch_indirect_args read by
	 * crgpu_command_list_draw_indirect(), _draw_indexed_indirect() and
	 * _dispatch_indirect(), or the uint32_t draw count read by
	 * crgpu_command_list_draw_indirect_count() and
	 * _draw_indexed_indirect_count(). Each of them refuses a buffer without
	 * it (CR_RESULT_GPU_INVALID_BUFFER_USAGE).
	 *
	 * Vulkan-specific creation-time fact (maps to
	 * VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT) — D3D12/Metal have no equivalent
	 * creation-time bit for indirect-argument buffers (D3D12 only cares about
	 * the resource *state* at draw time; Metal takes any id<MTLBuffer>), so
	 * this is a no-op on those two backends.
	 */
	CRGPU_BUFFER_USAGE_INDIRECT = 1 << 7
};

/** @} */

/**
 * @brief Descriptor used for a physical GPU buffer.
 */
typedef struct crgpu_buffer_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_BUFFER_DESC; `next` is NULL or a
	 * crgpu_resource_queue_kinds_desc (since 0.7.0). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/**
	 * Every way the buffer will be bound or copied, as a bitmask. Which
	 * usages are allowed depends on #memory_kind.
	 * @see CRGPU_BUFFER_USAGE
	 */
	CRGPU_BUFFER_USAGE usage;

	/**
	 * The kind of memory the buffer is allocated in. Decides whether it can
	 * be mapped and which usages it may have.
	 * @see CRGPU_MEMORY_KIND
	 */
	CRGPU_MEMORY_KIND memory_kind;

	/** Total allocated size of the buffer resource in bytes. */
	uint64_t size;

	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
} crgpu_buffer_desc;

/**
 * @brief Allocates a GPU buffer.
 *
 * The buffer's contents are undefined until written, on every backend: what
 * the CPU or the GPU reads from a byte nothing has written is not zero or
 * any other value the caller can rely on.
 *
 * @param[in]  device     Device the buffer is allocated on.
 * @param[in]  desc       Buffer configuration.
 * @param[out] out_buffer Receives the new buffer on success.
 *
 * @retval CR_SUCCESS The buffer was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_BUFFER_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in `desc->base.next`'s
 *         chain is not a crgpu_resource_queue_kinds_desc (any struct at all
 *         before 0.7.0).
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN The chain holds two
 *         crgpu_resource_queue_kinds_desc. Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_buffer` is NULL.
 * @retval CR_RESULT_GPU_INVALID_QUEUE_KINDS A chained
 *         crgpu_resource_queue_kinds_desc's `kinds` has fewer than two
 *         CRGPU_QUEUE_KIND_* bits, or a bit that is no kind. Since 0.7.0
 *         (card S94).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE A kind in its `kinds` is
 *         one the device has no queue of (crgpu_device_desc's counts).
 *         Since 0.7.0 (card S94).
 * @retval CR_RESULT_GPU_ZERO_BUFFER_SIZE `desc->size` is 0.
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `desc->usage` is
 *         CRGPU_BUFFER_USAGE_NONE, or is one `desc->memory_kind` does not
 *         allow (see CRGPU_MEMORY_KIND).
 * @retval CR_RESULT_GPU_INVALID_MEMORY_KIND `desc->memory_kind` is
 *         CRGPU_MEMORY_KIND_NONE or not a CRGPU_MEMORY_KIND.
 * @retval CR_RESULT_GPU_MEMORY_KIND_NOT_SUPPORTED `desc->memory_kind` is
 *         CRGPU_MEMORY_KIND_DEVICE_MAPPABLE and the device wasn't created
 *         with CRGPU_FEATURE_DEVICE_MAPPABLE_MEMORY.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * The checks run in the order listed: CRGPU_BUFFER_USAGE_NONE, then the
 * memory kind, then the usage against the kind, then the device. A chained
 * crgpu_resource_queue_kinds_desc's two checks come before all of them,
 * right after `out_buffer`'s: the struct's own field, then what it means
 * against the device.
 *
 * @see crgpu_buffer_destroy()
 */
CR_RESULT crgpu_buffer_create(
    crgpu_device device,
    const crgpu_buffer_desc *desc,
    crgpu_buffer *out_buffer);

/**
 * @brief Destroys a GPU buffer and frees its memory.
 *
 * A buffer placed in a heap (crgpu_buffer_create_placed()) frees nothing
 * to the device: its bytes stay the heap's.
 *
 * @warning Views of the buffer must be destroyed first, and command lists that
 * reference it must have finished executing.
 *
 * @param[in] buffer Buffer to destroy.
 */
void crgpu_buffer_destroy(crgpu_buffer buffer);

/**
 * @brief Reads the descriptor a buffer was created with.
 *
 * `out_desc->debug_name` is the buffer's own copy of its name (see
 * cr_debug_name_set()): valid until the buffer is renamed or destroyed,
 * and NULL if it has none.
 *
 * @param[in]  buffer   Buffer to query.
 * @param[out] out_desc Receives the buffer's descriptor.
 *
 * @retval CR_SUCCESS `out_desc` was filled in.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_desc` is NULL.
 */
CR_RESULT crgpu_buffer_get_desc(
    crgpu_buffer buffer,
    crgpu_buffer_desc *out_desc);

/**
 * @brief Reads a buffer's GPU virtual address.
 *
 * Every buffer has one, on every backend, from the moment it is created
 * until it is destroyed: D3D12's GetGPUVirtualAddress, Vulkan's
 * vkGetBufferDeviceAddress, Metal's gpuAddress. A buffer placed in a heap
 * has one too.
 *
 * @param[in]  buffer      Buffer to query.
 * @param[out] out_address Receives the address.
 *
 * @retval CR_SUCCESS `out_address` was filled in.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_address` is NULL.
 */
CR_RESULT crgpu_buffer_get_gpu_address(
    crgpu_buffer buffer,
    uint64_t *out_address);

/**
 * @brief Configuration descriptor defining a sub-allocated window (view) into
 * an existing buffer.
 *
 * Buffer views are lightweight abstractions allowing you to reinterpret
 * specific segments of a parent buffer without duplicating or allocating
 * additional physical device memory.
 */
typedef struct crgpu_buffer_view_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_BUFFER_VIEW_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Handle to the GPU buffer that this view window reads from or writes to. */
	crgpu_buffer parent_buffer;

	/**
	 * The byte offset to where this specific view window begins inside the
	 * parent buffer.
	 */
	uint64_t offset_from_parent_buffer;

	/**
	 * @brief The data structure element stride in bytes.
	 *
	 * The byte size of one element of a structured buffer. Pass `0` for raw,
	 * unformatted buffers.
	 */
	uint64_t stride;

	/** The span/length of this specific buffer view window in bytes. */
	uint64_t size;
} crgpu_buffer_view_desc;

/**
 * @brief Creates a view of a range of an existing GPU buffer.
 *
 * @param[in]  buffer          Buffer the view looks into.
 * @param[in]  desc            View configuration.
 * @param[out] out_buffer_view Receives the new view on success.
 *
 * @retval CR_SUCCESS The view was created.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_BUFFER_VIEW_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_buffer_view` is NULL.
 * @retval CR_RESULT_GPU_ZERO_BUFFER_SIZE `desc->size` is 0.
 * @retval CR_RESULT_GPU_BUFFER_OR_IMAGE_VIEW_RANGE_OUT_OF_SCOPE
 *         `desc->offset_from_parent_buffer + desc->size` runs past the end of
 *         the buffer.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_buffer_view_destroy()
 */
CR_RESULT crgpu_buffer_view_create(
    crgpu_buffer buffer,
    const crgpu_buffer_view_desc *desc,
    crgpu_buffer_view *out_buffer_view);

/**
 * @brief Destroys a GPU buffer view.
 *
 * The parent buffer and its contents are not affected.
 *
 * @param[in] buffer_view View to destroy.
 */
void crgpu_buffer_view_destroy(crgpu_buffer_view buffer_view);

/**
 * @brief Reads the descriptor a buffer view was created with.
 *
 * @param[in]  view     Buffer view to query.
 * @param[out] out_desc Receives the view's descriptor.
 *
 * @retval CR_SUCCESS `out_desc` was filled in.
 * @retval CR_RESULT_GPU_INVALID_BUFFER_VIEW `view` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_desc` is NULL.
 */
CR_RESULT crgpu_buffer_view_get_desc(
    crgpu_buffer_view view,
    crgpu_buffer_view_desc *out_desc);

/**
 * @brief Maps a buffer's memory into CPU-accessible address space.
 *
 * Valid on a buffer of every CRGPU_MEMORY_KIND except
 * CRGPU_MEMORY_KIND_DEVICE. The kind decides what may be done through the
 * pointer: see CRGPU_MEMORY_KIND.
 *
 * A buffer has one mapping at a time: it is unmapped before it is mapped
 * again. It may stay mapped for as long as it exists, including while the GPU
 * uses it. Bytes no unfinished GPU work reads may be written and flushed
 * (crgpu_buffer_flush()) while other bytes of the buffer are in use; which
 * bytes those are, and when the work reading them has finished (a fence's
 * value), is the caller's to know.
 *
 * @param[in]  buffer Buffer to map.
 * @param[in]  offset Byte offset into the buffer where the mapped region
 *                    begins.
 * @param[in]  size   Number of bytes to map. Pass 0 to map the entire buffer.
 * @param[out] ppData Receives the CPU address of the byte at `offset`.
 *
 * @retval CR_SUCCESS The buffer was mapped.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL.
 * @retval CR_RESULT_GPU_MAP_OUT_OF_RANGE `offset + size` runs past the end of
 *         the buffer.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `ppData` is NULL.
 * @retval CR_RESULT_GPU_INVALID_MEMORY_KIND The buffer is of
 *         CRGPU_MEMORY_KIND_DEVICE.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The graphics API failed to map it.
 *
 * @see crgpu_buffer_unmap()
 */
CR_RESULT crgpu_buffer_map(
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    void **ppData);

/**
 * @brief Unmaps a mapped buffer; the pointer from crgpu_buffer_map() is no
 * longer valid.
 *
 * Unmapping flushes nothing: bytes written through the mapping are flushed
 * with crgpu_buffer_flush() first.
 *
 * @param[in] buffer Buffer to unmap.
 */
void crgpu_buffer_unmap(crgpu_buffer buffer);

/**
 * @brief Makes bytes written through a mapping visible to the GPU.
 *
 * Called after every write through a mapping, on every backend and every
 * device, over the bytes written: while the buffer is still mapped, and
 * before submitting work that reads them. `offset` is from the start of the
 * buffer, not of the mapping, and the range lies inside what was mapped.
 *
 * Valid on a buffer of CRGPU_MEMORY_KIND_UPLOAD or
 * CRGPU_MEMORY_KIND_DEVICE_MAPPABLE, the kinds the CPU writes.
 *
 * @param[in] buffer Buffer whose writes need flushing.
 * @param[in] offset Byte offset of the written region.
 * @param[in] size   Byte length of the written region. Pass 0 for everything
 *                   from `offset` to the end of the buffer.
 *
 * @retval CR_SUCCESS The range was flushed.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL.
 * @retval CR_RESULT_GPU_INVALID_MEMORY_KIND The buffer is of
 *         CRGPU_MEMORY_KIND_DEVICE or CRGPU_MEMORY_KIND_READBACK.
 * @retval CR_RESULT_GPU_MAP_OUT_OF_RANGE `offset + size` runs past the end of
 *         the buffer.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The graphics API failed to flush
 *         it.
 */
CR_RESULT crgpu_buffer_flush(
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size);

/**
 * @brief Makes bytes the GPU wrote visible through a mapping.
 *
 * Called before every read through a mapping of bytes the GPU has written
 * since they were last invalidated, on every backend and every device: while
 * the buffer is mapped, and after the work that wrote them has finished.
 * `offset` is from the start of the buffer, not of the mapping, and the
 * range lies inside what was mapped.
 *
 * Valid on a buffer of CRGPU_MEMORY_KIND_READBACK or
 * CRGPU_MEMORY_KIND_DEVICE_MAPPABLE, the kinds the CPU reads.
 *
 * @param[in] buffer Buffer to invalidate.
 * @param[in] offset Byte offset of the region to invalidate.
 * @param[in] size   Byte length of the region. Pass 0 for everything from
 *                   `offset` to the end of the buffer.
 *
 * @retval CR_SUCCESS The range was invalidated.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL.
 * @retval CR_RESULT_GPU_INVALID_MEMORY_KIND The buffer is of
 *         CRGPU_MEMORY_KIND_DEVICE or CRGPU_MEMORY_KIND_UPLOAD.
 * @retval CR_RESULT_GPU_MAP_OUT_OF_RANGE `offset + size` runs past the end of
 *         the buffer.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The graphics API failed to
 *         invalidate it.
 */
CR_RESULT crgpu_buffer_invalidate(
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size);

/**
 * @brief Dimensionality of an image.
 *
 * One value: the constants are numbered as bits, and are not combined.
 */
typedef uint32_t CRGPU_IMAGE_TYPE;

enum {
	/** Not a type. */
	CRGPU_IMAGE_TYPE_NONE = 0,
	/** One dimension: `height` and `depth` are 1. */
	CRGPU_IMAGE_TYPE_1D   = 1 << 0,
	/**
	 * Two dimensions: `depth` is 1. Also the type of a cube's image: a cube
	 * is not an image type but a way of viewing six layers of a 2D image
	 * created with crgpu_image_desc::cube_capable.
	 */
	CRGPU_IMAGE_TYPE_2D   = 1 << 1,
	/** Three dimensions. */
	CRGPU_IMAGE_TYPE_3D   = 1 << 2
};

/**
 * @brief Bitmask determining the type and capabilities of a GPU image object.
 *
 * @see CRGPU_IMAGE_USAGE_Constants
 */
typedef uint32_t CRGPU_IMAGE_USAGE;

/**
 * @name Image Usage Flags
 * @anchor CRGPU_IMAGE_USAGE_Constants
 *
 * Bitmask configurations dictating how the GPU image object is structured and
 * sampled.
 */
/** @{ */
enum {
	/** No usage target specified. Uninitialized configuration state. */
	CRGPU_IMAGE_USAGE_NONE = 0,

	/** Read by a shader through a sampled image binding. */
	CRGPU_IMAGE_USAGE_SAMPLED = 1 << 0,

	/** Rendered into as a color attachment. */
	CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT         = 1 << 1,
	/** Rendered into as the depth/stencil attachment. */
	CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT = 1 << 2,
	/** Written by a shader through a storage image binding, and read there
	 * where the format has CRGPU_FORMAT_CAPABILITY_STORAGE_READ on the
	 * device's adapter; what a shader reads from a storage image of
	 * another format is undefined. */
	CRGPU_IMAGE_USAGE_STORAGE                  = 1 << 3,
	/** Read by a copy or blit. */
	CRGPU_IMAGE_USAGE_TRANSFER_SRC             = 1 << 4,
	/** Written by a copy or blit. */
	CRGPU_IMAGE_USAGE_TRANSFER_DST             = 1 << 5,

	/**
	 * Image is compatible with being presented to a swap chain surface.
	 * Reserved for future callers creating a presentable image outside of
	 * crgpu_swap_chain's own internally-owned backbuffers — no current
	 * caller in this workspace sets it.
	 */
	CRGPU_IMAGE_USAGE_PRESENTABLE               = 1 << 6,

	/**
	 * @brief Marks a render-pass attachment as transient: written and
	 * read only within the render pass that produces it, never sampled,
	 * read back, or persisted afterward.
	 *
	 * On tile-based GPUs (all Metal devices, and mobile Vulkan hardware such
	 * as Mali/Adreno) this lets the implementation back the image with
	 * on-chip tile memory instead of a real allocation, entirely skipping
	 * device-memory traffic — the standard technique for a multisampled
	 * render target that only exists to be resolved, or a deferred-shading
	 * G-buffer read back via programmable blending within the same pass.
	 * Maps to Metal's `MTLStorageModeMemoryless` and Vulkan's
	 * `VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT` +
	 * `VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT`; D3D12 has no equivalent and
	 * treats it as a no-op hint.
	 *
	 * Must be combined with `CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT` and/or
	 * `CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT`, and must not be
	 * combined with `CRGPU_IMAGE_USAGE_SAMPLED`, `_STORAGE`,
	 * `_TRANSFER_SRC`, `_TRANSFER_DST`, or `_PRESENTABLE` — all of those
	 * require the image to be readable/writable outside the render pass
	 * that produced it,
	 * which a transient attachment structurally cannot be. Enforced at
	 * creation on every backend, not just the ones that act on it, so a
	 * desc that's invalid here doesn't silently behave differently
	 * depending on which backend happens to be compiled in.
	 */
	CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT      = 1 << 7
};


/**
 * @brief A depth value and a stencil value, used together as a clear value.
 */
/* Frozen: a value, held by value in CRGPU_CLEAR_VALUE. It never changes; a new need gets a new type. */
typedef struct CRGPU_DEPTH_STENCIL_VALUE {
	/** Depth, 0 to 1. */
	float depth;
	/** Stencil. */
	uint8_t stencil;
} CRGPU_DEPTH_STENCIL_VALUE;

/**
 * @brief The value an image is expected to be cleared to: a color, or a
 * depth/stencil pair, depending on the format it is taken in; a `format` of
 * CRGPU_FORMAT_UNKNOWN names none.
 */
/* Frozen: a value, held by value in crgpu_image_desc. It never changes; a new need gets a new type. */
typedef struct CRGPU_CLEAR_VALUE {
	/**
	 * The format the value is for, or CRGPU_FORMAT_UNKNOWN to name no value.
	 * Where a call takes the value as optional (crgpu_image_desc::clear_value),
	 * UNKNOWN is how none is named, so a zeroed CRGPU_CLEAR_VALUE names none.
	 */
	CRGPU_FORMAT format;
	union {
		/** RGBA, for a color format. */
		float color[4];
		/** For a depth/stencil format. */
		CRGPU_DEPTH_STENCIL_VALUE depth_stencil;
	};
} CRGPU_CLEAR_VALUE;

/** @} */

/**
 * @brief Configuration descriptor used to allocate a physical GPU image
 * resource (texture/surface).
 *
 * There is no memory kind to choose: an image is always in the device's
 * memory and is never mapped (see CRGPU_MEMORY_KIND).
 */
typedef struct crgpu_image_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_IMAGE_DESC; `next` is NULL, a
	 * crgpu_image_multisample_desc (since 0.7.0), a
	 * crgpu_resource_queue_kinds_desc (since 0.7.0, card S94), or both, in
	 * either order. Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/**
	 * Every way the image will be used, as a bitmask.
	 * @see CRGPU_IMAGE_USAGE
	 */
	CRGPU_IMAGE_USAGE usage;

	/**
	 * The image's dimensionality.
	 * @see CRGPU_IMAGE_TYPE
	 */
	CRGPU_IMAGE_TYPE type;

	/**
	 * A hint of speed: the value an attachment will most often be cleared
	 * to, or none. Never a value any clear uses, and it changes no result:
	 * what an image is cleared to is the pass's
	 * (crgpu_color_attachment_desc::clear_color,
	 * crgpu_depth_attachment_desc::clear_depth and ::clear_stencil) or the
	 * clear call's (crgpu_command_list_clear_color_attachment(),
	 * crgpu_command_list_clear_depth_attachment()), on every backend.
	 * - A CRGPU_CLEAR_VALUE::format of CRGPU_FORMAT_UNKNOWN names none: a
	 *   zeroed desc names none.
	 * - Any other format names a value, the color for a color #format and
	 *   the depth and stencil for a depth/stencil one, taken in #format
	 *   (the value's own format is not otherwise read).
	 * - Read only for an image whose usage has
	 *   CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT or
	 *   CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT. No backend refuses a
	 *   desc for it.
	 *
	 * Today only D3D12 takes the hint, as the image's optimized clear value:
	 * it may clear faster to exactly the value named, and a clear to another
	 * value, or of an image with none named, may be slower, and D3D12's
	 * debug layer may warn of it. Vulkan and Metal have no such hint.
	 */
	CRGPU_CLEAR_VALUE clear_value;

	/**
	 * The texel data layout and channel bit-depth configuration (e.g.,
	 * RGBA8_UNORM, R32_SFLOAT).
	 * @see CRGPU_FORMAT
	 */
	CRGPU_FORMAT format;

	/** The horizontal width the image base layer in texels/pixels. */
	uint32_t width;

	/** The vertical height of the image base layer in texels/pixels. */
	uint32_t height;

	/**
	 * @brief The volumetric depth of the image in texels.
	 *
	 * Must be set to `1` for 1D and 2D images. The third axis of a
	 * CRGPU_IMAGE_TYPE_3D image.
	 */
	uint32_t depth;

	/**
	 * @brief Number of layers inside a texture array allocation.
	 *
	 * Allows for texture arrays (e.g., a series of 2D textures grouped into a
	 * single bindable allocation). Must be set to at least `1` for standard
	 * standalone textures.
	 */
	uint32_t array_layers;

	/**
	 * @brief Total number of downsampled mipmap resolution steps allocated
	 * for this texture.
	 *
	 * Pass `1` for no mipmaps. Level [0] represents the original
	 * full-resolution image data.
	 */
	uint32_t mip_levels;
	/**
	 * @brief Whether the image's layers can be viewed as the faces of cubes.
	 *
	 * Required for a view of CRGPU_IMAGE_VIEW_TYPE_CUBE or
	 * CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY, and it is the same rule on every
	 * backend, though only one graphics API has to be told when the image is
	 * created: a cube view of an image created without it is refused
	 * everywhere. Such an image is CRGPU_IMAGE_TYPE_2D, has `width` equal
	 * to `height`, and has `array_layers` a multiple of six, each six in a
	 * row being the +X, -X, +Y, -Y, +Z and -Z faces of one cube. It is
	 * otherwise an ordinary layered 2D image: one layer can still be viewed
	 * as CRGPU_IMAGE_VIEW_TYPE_2D, to render a face, and several as
	 * CRGPU_IMAGE_VIEW_TYPE_2D_ARRAY.
	 */
	bool cube_capable;
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
} crgpu_image_desc;

/**
 * @brief Chained onto crgpu_image_desc: the image has more than one sample
 * a pixel, a multisampled attachment (card A4). Since 0.7.0.
 *
 * Without it an image has one sample a pixel, as before 0.7.0. Taken by
 * crgpu_image_create(), crgpu_image_create_placed() and
 * crgpu_heap_get_image_placement_requirements() alike. These rules hold on
 * every backend for an image of more than one sample:
 *
 * - It is CRGPU_IMAGE_TYPE_2D, of one mip level and one array layer, and not
 *   cube capable.
 * - Its usage is CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT or
 *   CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, with
 *   CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT or without it, and nothing else:
 *   it is drawn into and resolved, never sampled, written by a shader or
 *   copied (sampled multisample images are a later addition).
 * - Its format has the count's CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit on
 *   the device's adapter.
 * - Its views are CRGPU_IMAGE_VIEW_TYPE_2D (crgpu_image_view_create()).
 *
 * A sample count of 1 is an ordinary image, as with no struct chained.
 *
 * Maps to `VkImageCreateInfo::samples` (Vulkan), `D3D12_RESOURCE_DESC::SampleDesc`
 * with the count and quality 0 (D3D12), and a texture of
 * `MTLTextureType2DMultisample` with its `sampleCount` (Metal).
 */
typedef struct crgpu_image_multisample_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_IMAGE_MULTISAMPLE_DESC; `next` is the
	 * rest of crgpu_image_desc's chain. Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Samples a pixel: 1, 2, 4 or 8. */
	uint32_t sample_count;
} crgpu_image_multisample_desc;

/**
 * @brief Chained onto crgpu_buffer_desc or crgpu_image_desc: the kinds of
 * queue that will use the resource, when more than one will (card S94).
 * Since 0.7.0.
 *
 * Without it, a buffer or image is used on queues of one kind only: every
 * command that reads or writes it is in command lists submitted to queues of
 * the kind of the first queue that uses it. Using it on a queue of another
 * kind is undefined: on Vulkan its contents there are undefined when the two
 * kinds come from different queue families (CRGPU_ADAPTER_PROPERTIES::
 * queue_pools: different pools), and nothing reports it.
 *
 * With it, the resource may be used on queues of any kind in `kinds`, one
 * queue at a time, under these rules on every backend:
 *
 * - **Order.** Work on a queue that uses the resource after another queue
 *   used it waits for that work, by a fence value the earlier submission
 *   signals and the later one waits on (crgpu_submit_desc::wait_fences,
 *   which hold back every command of the submission). Two queues never use
 *   it at once, read or write, unless both only read it.
 * - **Buffers.** The later submission's first barrier for the buffer is
 *   from CRGPU_RESOURCE_STATE_COMMON, as for every submission
 *   (crgpu_buffer_barrier): nothing more is needed.
 * - **Images.** An image keeps the layout the earlier queue left it in. The
 *   later queue's first barrier for it is from that layout, and is recorded
 *   on the later queue, in a layout the later queue's kind can use (a COPY
 *   queue: TRANSFER_SRC and TRANSFER_DST only; a COMPUTE queue: no
 *   attachment layout). To discard its contents instead, the barrier is
 *   from CRGPU_IMAGE_LAYOUT_UNDEFINED.
 * - **Not for images that are attachments of depth or stencil, or
 *   multisampled** (Q3): crgpu_image_create() refuses `kinds` on an image
 *   whose usage has CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT or that has a
 *   crgpu_image_multisample_desc with a count above 1.
 *
 * A kind in `kinds` that the device has no queue of is refused, so the
 * struct says only what the device can do.
 *
 * Taken by crgpu_buffer_create(), crgpu_buffer_create_placed(),
 * crgpu_image_create(), crgpu_image_create_placed() and the heap's
 * placement-requirement queries alike (sharing may change a resource's
 * memory requirements on Vulkan). crgpu_buffer_get_desc() and
 * crgpu_image_get_desc() return the desc without its chain, as for
 * crgpu_image_multisample_desc (Q4).
 *
 * The swap chain's images never take it: they are used on
 * crgpu_swap_chain_desc::queue only, rendered to and presented there (see
 * crgpu_swap_chain_desc::queue).
 *
 * Maps to: Vulkan's VkBufferCreateInfo / VkImageCreateInfo `sharingMode`
 * VK_SHARING_MODE_CONCURRENT with `pQueueFamilyIndices` the distinct
 * families `kinds`' queues come from (crgpu_device_desc's rule), or
 * VK_SHARING_MODE_EXCLUSIVE when they are one family, so an adapter whose
 * kinds share a family pays nothing; D3D12's
 * D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS on an image (a buffer
 * already decays and is promoted on every queue: nothing set); Metal:
 * nothing (a resource belongs to no queue; the fence is the order).
 */
typedef struct crgpu_resource_queue_kinds_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_RESOURCE_QUEUE_KINDS_DESC; `next` is the
	 * rest of the chain it is in. Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The kinds of queue that will use the resource: two or more
	 * CRGPU_QUEUE_KIND_* bits, each a kind the device has at least one
	 * queue of. A kind added later (a decode or encode queue) is a new bit
	 * here, nothing else. */
	CRGPU_QUEUE_KINDS kinds;
} crgpu_resource_queue_kinds_desc;

/**
 * @brief Allocates a GPU image (texture).
 *
 * The image's contents are undefined until written or cleared, on every
 * backend: what is read from a texel nothing has written is not zero or any
 * other value the caller can rely on.
 *
 * An image whose `desc->usage` has CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT or
 * CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT has one rule more, on every
 * backend: the first thing done with it writes all of every subresource, by
 * a rendering pass that clears each attachment over the whole image (depth
 * and stencil both, for a format with the two) or by copies into all of
 * every subresource. What anything else done first (a write through a
 * storage view, a draw that loads, a copy out, a read in a shader) reads or
 * leaves behind is undefined. (D3D12 requires a render target or
 * depth/stencil resource whose memory isn't zeroed to be initialized by a
 * clear, a full copy or a discard, which a barrier from UNDEFINED records on
 * a direct or compute list, before any other use.)
 *
 * @param[in]  device    Device the image is allocated on.
 * @param[in]  desc      Image configuration.
 * @param[out] out_image Receives the new image on success.
 *
 * @retval CR_SUCCESS The image was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_IMAGE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in `desc->base.next`'s
 *         chain is neither a crgpu_image_multisample_desc nor a
 *         crgpu_resource_queue_kinds_desc (any struct at all before 0.7.0).
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN The chain holds two
 *         crgpu_image_multisample_desc, or two
 *         crgpu_resource_queue_kinds_desc. Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_image` is NULL.
 * @retval CR_RESULT_GPU_INVALID_QUEUE_KINDS A chained
 *         crgpu_resource_queue_kinds_desc's `kinds` has fewer than two
 *         CRGPU_QUEUE_KIND_* bits, or a bit that is no kind. Since 0.7.0
 *         (card S94).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE A kind in its `kinds` is
 *         one the device has no queue of (crgpu_device_desc's counts).
 *         Since 0.7.0 (card S94).
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS `desc->width`, `height`, `depth`,
 *         `array_layers` or `mip_levels` is 0; or, checked after the usage
 *         and type checks below, `desc->cube_capable` is set and
 *         `desc->width` is not `desc->height`, or `desc->array_layers` is not
 *         a multiple of six; or, last of the block-format checks (since
 *         0.4.0), `desc->width` or `desc->height` isn't a whole number of a
 *         block-compressed (BC or ASTC) format's blocks
 *         (crgpu_format_get_texel_block()), on every backend; smaller levels
 *         are whatever the halving gives.
 * @retval CR_RESULT_GPU_INVALID_IMAGE_USAGE `desc->usage` is
 *         CRGPU_IMAGE_USAGE_NONE, or combines
 *         CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT with usages it does not
 *         allow; or, for a block-compressed format (since 0.4.0), has
 *         anything but CRGPU_IMAGE_USAGE_SAMPLED, _TRANSFER_SRC and
 *         _TRANSFER_DST: a block format is never rendered to or written by a
 *         shader, on any API. Or, checked right after the
 *         crgpu_resource_queue_kinds_desc's two checks above and before
 *         every other check of the desc (since 0.7.0, card S94): it is
 *         chained on an image whose usage has
 *         CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT, or with a
 *         crgpu_image_multisample_desc whose count is above 1 (Q3).
 * @retval CR_RESULT_GPU_INVALID_IMAGE_TYPE `desc->cube_capable` is set and
 *         `desc->type` is not CRGPU_IMAGE_TYPE_2D; or `desc->type` isn't
 *         CRGPU_IMAGE_TYPE_2D for a block-compressed format (arrays and
 *         cubes are 2D images; since 0.4.0).
 * @retval CR_RESULT_GPU_INVALID_FORMAT `desc->format` is
 *         CRGPU_FORMAT_UNKNOWN; or, on Metal and after the block-format
 *         checks, a format Metal has no texture of (every TYPELESS one, BC's
 *         included).
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED `desc->format` is a BC format
 *         and the device wasn't created with
 *         CRGPU_FEATURE_TEXTURE_COMPRESSION_BC, or an ASTC format and it
 *         wasn't created with CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR (on
 *         D3D12, every ASTC format). Since 0.4.0.
 *
 * The block-format checks (since 0.4.0) come after the format's
 * CRGPU_FORMAT_UNKNOWN check, for a BC or ASTC format only, in this order:
 * the feature, the usage, the type, whole blocks; each before the graphics
 * API sees the format.
 *
 * With a crgpu_image_multisample_desc chained (card A4, since 0.7.0), after
 * the block-format checks and before CR_RESULT_GPU_IMAGE_TOO_LARGE, in this
 * order (all but the first only for a count above 1):
 * CR_RESULT_GPU_INVALID_SAMPLE_COUNT; CR_RESULT_GPU_INVALID_IMAGE_TYPE
 * (`desc->type` not CRGPU_IMAGE_TYPE_2D); CR_RESULT_GPU_INVALID_IMAGE_USAGE
 * (a usage but CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT,
 * CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT and
 * CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT); CR_RESULT_DESC_INVALID_PARAMETERS
 * (`desc->mip_levels` or `desc->array_layers` not 1, or
 * `desc->cube_capable` set); CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED.
 * @retval CR_RESULT_GPU_INVALID_SAMPLE_COUNT The chained `sample_count` is
 *         not 1, 2, 4 or 8. Since 0.7.0.
 * @retval CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED `desc->format` lacks the
 *         count's CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit on the
 *         device's adapter. Since 0.7.0.
 * @retval CR_RESULT_GPU_IMAGE_TOO_LARGE A dimension or the layer count is
 *         past the device's adapter's limit for the image's type
 *         (CRGPU_ADAPTER_PROPERTIES): for CRGPU_IMAGE_TYPE_1D, `width`
 *         past max_image_width_1d; for CRGPU_IMAGE_TYPE_2D, `width` or
 *         `height` past max_image_size_2d, or, with `cube_capable`, past
 *         max_image_size_cube; for CRGPU_IMAGE_TYPE_3D, `width`, `height`
 *         or `depth` past max_image_size_3d; for any type, `array_layers`
 *         past max_image_array_layers. Checked after every result above,
 *         in that order, before the backend makes anything; nothing is
 *         made. A size within the limit may still fail for memory, or on
 *         Vulkan for a format that allows less. Since 0.4.0.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_image_destroy()
 */
CR_RESULT crgpu_image_create(
    crgpu_device device,
    const crgpu_image_desc *desc,
    crgpu_image *out_image);

/**
 * @brief Destroys a GPU image and frees its memory.
 *
 * An image placed in a heap (crgpu_image_create_placed()) frees nothing
 * to the device: its bytes stay the heap's.
 *
 * @warning Views of the image must be destroyed first, and command lists that
 * reference it must have finished executing.
 *
 * @param[in] image Image to destroy.
 */
void crgpu_image_destroy(crgpu_image image);

/**
 * @brief Reads the descriptor an image was created with.
 *
 * `out_desc->debug_name` is the image's own copy of its name (see
 * cr_debug_name_set()): valid until the image is renamed or destroyed,
 * and NULL if it has none.
 *
 * @param[in]  image    Image to query.
 * @param[out] out_desc Receives the image's descriptor.
 *
 * @retval CR_SUCCESS `out_desc` was filled in.
 * @retval CR_RESULT_GPU_INVALID_IMAGE `image` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_desc` is NULL.
 */
CR_RESULT crgpu_image_get_desc(
    crgpu_image image,
    crgpu_image_desc *out_desc);

/**
 * @brief How an image view presents its image to shaders.
 *
 * One value: the constants are numbered as bits, and are not combined.
 */
typedef uint32_t CRGPU_IMAGE_VIEW_TYPE;

enum {
	/** Not a type. */
	CRGPU_IMAGE_VIEW_TYPE_NONE       = 0,
	/** One layer of a 1D image. */
	CRGPU_IMAGE_VIEW_TYPE_1D         = 1 << 0,
	/** One layer of a 2D image. */
	CRGPU_IMAGE_VIEW_TYPE_2D         = 1 << 1,
	/** A 3D image. */
	CRGPU_IMAGE_VIEW_TYPE_3D         = 1 << 2,
	/**
	 * Six layers of a 2D image, as the faces of a cube. The image is
	 * crgpu_image_desc::cube_capable, and the view's range is exactly
	 * layers 0 to 5: `base_array_layer` 0 and `array_layer_count` 6. One
	 * cube out of several is reached with CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY,
	 * since not every graphics API can start a single cube's view at
	 * another layer.
	 */
	CRGPU_IMAGE_VIEW_TYPE_CUBE       = 1 << 3,
	/** Several layers of a 1D image. */
	CRGPU_IMAGE_VIEW_TYPE_1D_ARRAY   = 1 << 4,
	/** Several layers of a 2D image. */
	CRGPU_IMAGE_VIEW_TYPE_2D_ARRAY   = 1 << 5,
	/**
	 * A multiple of six layers of a 2D image, as an array of cubes. The
	 * image is crgpu_image_desc::cube_capable, and `array_layer_count` is
	 * a multiple of six and not 0.
	 */
	CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY = 1 << 6
};

/**
 * @brief The aspects an image's format can have, for
 * crgpu_image_view_desc_subresource_range::aspect_mask.
 *
 * The values are `VkImageAspectFlagBits`' (Vulkan). D3D12 reaches the
 * stencil as plane 1 of the resource through a view format of its own, and
 * Metal through a view in a stencil pixel format.
 */
typedef uint64_t CRGPU_IMAGE_ASPECT;
enum {
	/** No aspect. Refused wherever an aspect mask is taken. */
	CRGPU_IMAGE_ASPECT_NONE    = 0,
	/** The color of a color format. */
	CRGPU_IMAGE_ASPECT_COLOR   = 1,
	/** The depth of a depth format, or of a depth and stencil format. */
	CRGPU_IMAGE_ASPECT_DEPTH   = 2,
	/** The stencil of a depth and stencil format. */
	CRGPU_IMAGE_ASPECT_STENCIL = 4
};

/**
 * @brief Defines a specific subsection (slice) of a multi-layered or mipmapped
 * texture.
 *
 * Allows a pipeline stage to isolate and bind specific layers or mip levels
 * of a parent image rather than the entire allocation.
 */
/* Frozen: held by value in crgpu_image_view_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_image_view_desc_subresource_range {
	/**
	 * @brief Which aspects of the image the range covers, as
	 * CRGPU_IMAGE_ASPECT bits.
	 *
	 * For a view (crgpu_image_view_create()) these rules hold on every
	 * backend, whatever the graphics API underneath would also accept:
	 *
	 * - Never 0, and never an aspect the image's format lacks: a color
	 *   format has CRGPU_IMAGE_ASPECT_COLOR alone, a depth format
	 *   CRGPU_IMAGE_ASPECT_DEPTH alone, and a depth and stencil format
	 *   CRGPU_IMAGE_ASPECT_DEPTH and CRGPU_IMAGE_ASPECT_STENCIL. A view
	 *   that breaks this is refused.
	 * - A view given to crgpu_command_list_begin_rendering() as the depth/stencil
	 *   attachment covers every aspect of its format.
	 * - A view written into a descriptor set covers exactly one aspect. Of
	 *   a depth and stencil format that is the depth, read as a float in
	 *   the first component, or the stencil, read as an unsigned integer
	 *   in the first component. What a shader reads through a view of both
	 *   aspects is undefined.
	 * - What a shader reads from the components after the first, through a
	 *   depth or a stencil view, is undefined.
	 *
	 * So a depth and stencil image that is rendered to and sampled has a
	 * view for each use.
	 */
	uint64_t aspect_mask;

	/**
	 * The starting mipmap level index for this view window (0 being the
	 * highest resolution).
	 */
	uint64_t base_mip_level;

	/**
	 * The total number of downsampled mipmap levels to include in this view
	 * range.
	 */
	uint64_t mip_level_count;

	/**
	 * The starting array layer index for this view window (used for texture
	 * arrays/cubemaps).
	 */
	uint64_t base_array_layer;

	/** The total number of layers to include in this view range. */
	uint64_t array_layer_count;
} crgpu_image_view_desc_subresource_range;

/**
 * @brief Configuration descriptor defining a read/write window (view) into an
 * existing GPU image.
 *
 * Like buffer views, image views do not allocate raw VRAM; they wrap existing
 * physical images to declare how shader stages should interpret their
 * boundaries and contents.
 *
 * @todo Component swizzle is not exposed: a view reads its image's channels
 * in their own order.
 */
typedef struct crgpu_image_view_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_IMAGE_VIEW_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Handle to the physical GPU image containing the pixel data. */
	crgpu_image parent_image;

	/**
	 * The image view type
	 * @see CRGPU_IMAGE_VIEW_TYPE
	 */
	uint32_t type;

	/**
	 * The isolated subresource layer and mip boundary definitions for this
	 * view.
	 */
	crgpu_image_view_desc_subresource_range subresource_range;
} crgpu_image_view_desc;

/**
 * @brief Creates a view of a subresource range of a GPU image.
 *
 * @param[in]  image          Image the view looks into.
 * @param[in]  desc           View configuration.
 * @param[out] out_image_view Receives the new view on success.
 *
 * @retval CR_SUCCESS The view was created.
 * @retval CR_RESULT_GPU_INVALID_IMAGE `image` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_IMAGE_VIEW_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_image_view` is NULL.
 * @retval CR_RESULT_GPU_INVALID_IMAGE_VIEW_TYPE `desc->type` is
 *         CRGPU_IMAGE_VIEW_TYPE_CUBE or CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY
 *         and the image was not created with
 *         crgpu_image_desc::cube_capable, or it is
 *         CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY on a device created without
 *         CRGPU_FEATURE_CUBE_ARRAY_VIEWS; or, checked after those, the
 *         image has more than one sample a pixel
 *         (crgpu_image_multisample_desc) and `desc->type` is not
 *         CRGPU_IMAGE_VIEW_TYPE_2D (since 0.7.0). Maps to a
 *         `TEXTURE2DMS` render target or depth-stencil view (D3D12) and a
 *         texture view of `MTLTextureType2DMultisample` (Metal).
 * @retval CR_RESULT_GPU_BUFFER_OR_IMAGE_VIEW_RANGE_OUT_OF_SCOPE `desc->type`
 *         is CRGPU_IMAGE_VIEW_TYPE_CUBE and the range is not layers 0 to
 *         5, or it is CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY and
 *         `array_layer_count` is 0 or not a multiple of six.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS
 *         `desc->subresource_range.aspect_mask` is 0 or names an aspect the
 *         image's format lacks.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_image_view_destroy()
 */
CR_RESULT crgpu_image_view_create(
    crgpu_image image,
    const crgpu_image_view_desc *desc,
    crgpu_image_view *out_image_view);

/**
 * @brief Destroys a GPU image view.
 *
 * The parent image and its contents are not affected.
 *
 * @param[in] image_view View to destroy.
 */
void crgpu_image_view_destroy(crgpu_image_view image_view);

/**
 * @brief Reads the descriptor an image view was created with.
 *
 * @param[in]  image_view Image view to query.
 * @param[out] out_desc   Receives the view's descriptor.
 *
 * @retval CR_SUCCESS `out_desc` was filled in.
 * @retval CR_RESULT_GPU_INVALID_IMAGE_VIEW `image_view` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_desc` is NULL.
 */
CR_RESULT crgpu_image_view_get_desc(
    crgpu_image_view image_view,
    crgpu_image_view_desc *out_desc);

// ============================================================================
//  Heaps and placed resources
//  Maps to: VkDeviceMemory (Vulkan), ID3D12Heap (D3D12), MTLHeap (Metal)
// ============================================================================

/**
 * @brief What a heap holds: buffers, images that are never attachments, or
 * images that are.
 *
 * A heap holds one class and nothing else, on every backend. That is D3D12's
 * resource heap tier 1 made the rule (D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
 * _ALLOW_ONLY_NON_RT_DS_TEXTURES, _ALLOW_ONLY_RT_DS_TEXTURES, set on every
 * D3D12 device, tier 2 included). Vulkan picks a heap's memory type by its
 * class, and never has buffers and images in one allocation.
 *
 * Which class an image is in follows from its usage, not a choice: one with
 * CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT or
 * CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT goes in an
 * CRGPU_HEAP_RESOURCE_CLASS_ATTACHMENT_IMAGES heap, any other in an
 * CRGPU_HEAP_RESOURCE_CLASS_IMAGES heap.
 *
 * @see CRGPU_HEAP_RESOURCE_CLASS_Constants
 */
typedef uint32_t CRGPU_HEAP_RESOURCE_CLASS;

/**
 * @name Heap Resource Classes
 * @anchor CRGPU_HEAP_RESOURCE_CLASS_Constants
 */
/** @{ */
enum {
	/**
	 * Not a class. crgpu_heap_create() returns
	 * CR_RESULT_GPU_INVALID_HEAP_RESOURCE_CLASS for it, as for any value
	 * not listed here: a zeroed desc has not chosen.
	 */
	CRGPU_HEAP_RESOURCE_CLASS_NONE = 0,
	/** Buffers of the heap's memory kind. */
	CRGPU_HEAP_RESOURCE_CLASS_BUFFERS = 1,
	/** Images with neither attachment usage. The heap's kind is
	 *  CRGPU_MEMORY_KIND_DEVICE. */
	CRGPU_HEAP_RESOURCE_CLASS_IMAGES = 2,
	/** Images with a color or depth/stencil attachment usage. The heap's
	 *  kind is CRGPU_MEMORY_KIND_DEVICE. */
	CRGPU_HEAP_RESOURCE_CLASS_ATTACHMENT_IMAGES = 3,
	/** Acceleration structures (crgpu_acceleration_structure_create_placed(),
	 *  CRGPU_EXT_RAY_QUERY). The heap's kind is CRGPU_MEMORY_KIND_DEVICE,
	 *  and crgpu_heap_create() refuses the class with
	 *  CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED on a device created without
	 *  CRGPU_FEATURE_RAY_QUERY. */
	CRGPU_HEAP_RESOURCE_CLASS_ACCELERATION_STRUCTURES = 4
};
/** @} */

/**
 * Every heap's size is a multiple of this many bytes. It is D3D12's heap
 * alignment (`D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT`) made the rule.
 */
#define CRGPU_HEAP_SIZE_GRANULARITY 65536u

/**
 * @brief Describes a heap: one device allocation that buffers and images are
 * placed in at offsets the caller chooses.
 *
 * Carrottus GPU keeps no record of what is placed where in a heap. Which heap a
 * resource goes in, at which offset, and when a heap is created or destroyed
 * are the caller's.
 */
typedef struct crgpu_heap_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_HEAP_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/**
	 * The memory every resource placed in the heap is in, with the contract
	 * CRGPU_MEMORY_KIND states for a buffer of that kind. An image heap's
	 * is CRGPU_MEMORY_KIND_DEVICE: images have no other.
	 * @see CRGPU_MEMORY_KIND
	 */
	CRGPU_MEMORY_KIND memory_kind;

	/** What the heap holds. @see CRGPU_HEAP_RESOURCE_CLASS */
	CRGPU_HEAP_RESOURCE_CLASS resource_class;

	/** Bytes. A multiple of CRGPU_HEAP_SIZE_GRANULARITY, not 0. */
	uint64_t size;
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
} crgpu_heap_desc;

/**
 * @brief Allocates a heap.
 *
 * Its contents are undefined, as a new buffer's are: placing a resource in it
 * does not clear the bytes the resource covers.
 *
 * @param[in]  device   Device the heap is allocated on.
 * @param[in]  desc     Heap configuration.
 * @param[out] out_heap Receives the new heap on success.
 *
 * @retval CR_SUCCESS The heap was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_HEAP_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_heap` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `desc->size` is 0.
 * @retval CR_RESULT_GPU_INVALID_HEAP_SIZE `desc->size` is not a multiple of
 *         CRGPU_HEAP_SIZE_GRANULARITY.
 * @retval CR_RESULT_GPU_INVALID_HEAP_RESOURCE_CLASS `desc->resource_class`
 *         is CRGPU_HEAP_RESOURCE_CLASS_NONE or not a class.
 * @retval CR_RESULT_GPU_INVALID_MEMORY_KIND `desc->memory_kind` is
 *         CRGPU_MEMORY_KIND_NONE or not a kind, or the class is not
 *         CRGPU_HEAP_RESOURCE_CLASS_BUFFERS and the kind is not
 *         CRGPU_MEMORY_KIND_DEVICE.
 * @retval CR_RESULT_GPU_MEMORY_KIND_NOT_SUPPORTED The kind is
 *         CRGPU_MEMORY_KIND_UPLOAD, CRGPU_MEMORY_KIND_READBACK or
 *         CRGPU_MEMORY_KIND_DEVICE_MAPPABLE and the device wasn't created
 *         with CRGPU_FEATURE_MAPPABLE_HEAPS, or it is
 *         CRGPU_MEMORY_KIND_DEVICE_MAPPABLE and the device wasn't created
 *         with CRGPU_FEATURE_DEVICE_MAPPABLE_MEMORY.
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The class is
 *         CRGPU_HEAP_RESOURCE_CLASS_ACCELERATION_STRUCTURES and the device
 *         wasn't created with CRGPU_FEATURE_RAY_QUERY.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE (the
 *         device having no room for a heap that size is the usual one).
 *
 * The checks run in the order listed.
 *
 * @see crgpu_heap_destroy()
 */
CR_RESULT crgpu_heap_create(
    crgpu_device device,
    const crgpu_heap_desc *desc,
    crgpu_heap *out_heap);

/**
 * @brief Frees a heap's memory.
 *
 * @warning Every buffer and image placed in the heap must be destroyed first,
 * which means the command lists that reference them have finished. A debug
 * build asserts that none is left.
 *
 * @param[in] heap Heap to destroy. NULL does nothing.
 */
void crgpu_heap_destroy(crgpu_heap heap);

/**
 * @brief Reads the descriptor a heap was created with.
 *
 * @param[in]  heap     Heap to query.
 * @param[out] out_desc Receives the heap's descriptor.
 *
 * @retval CR_SUCCESS `out_desc` was filled in.
 * @retval CR_RESULT_GPU_INVALID_HEAP `heap` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_desc` is NULL.
 */
CR_RESULT crgpu_heap_get_desc(
    crgpu_heap heap,
    crgpu_heap_desc *out_desc);

/**
 * @brief What a resource needs from a heap: how many bytes from its offset,
 * and what its offset is a multiple of.
 */
typedef struct crgpu_placement_requirements {
	/** `type` is CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS; `next` is NULL (nothing is chained onto
	 * this struct yet). The caller builds the chain and sets each type; Carrottus GPU fills in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/**
	 * Bytes the resource covers from its offset. Never less than a buffer's
	 * size, and often more: on D3D12 every buffer covers a multiple of
	 * 64 KiB.
	 */
	uint64_t size;
	/** A power of two the offset is a multiple of. */
	uint64_t alignment;
} crgpu_placement_requirements;

/**
 * @brief Reports what a buffer of `desc` needs to be placed in `heap`.
 *
 * The heap is asked, not the device, because the answer is its memory's. In
 * a heap of a mappable kind, the size and alignment are both multiples of
 * what the device flushes and invalidates in, so crgpu_buffer_flush() and
 * crgpu_buffer_invalidate() on one placed buffer never touch a byte of
 * another.
 *
 * The same `desc` and heap give the same answer for as long as the heap
 * exists. Nothing is allocated in the heap.
 *
 * @param[in]  heap             Heap the buffer would be placed in.
 * @param[in]  desc             The buffer, as crgpu_buffer_create_placed()
 *                              would be given it.
 * @param[out] out_requirements Receives the size and alignment.
 *
 * @retval CR_SUCCESS `out_requirements` was filled in.
 * @retval CR_RESULT_GPU_INVALID_HEAP `heap` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_BUFFER_DESC; or, checked after
 *         `out_requirements` is found not NULL, `out_requirements->base.type`
 *         is not CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in `desc->base.next`'s
 *         chain is not a crgpu_resource_queue_kinds_desc (any struct at all
 *         before 0.7.0), or it holds two
 *         (CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN); or, checked after
 *         `out_requirements->base.type`,
 *         `out_requirements->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_requirements` is NULL.
 * @retval CR_RESULT_GPU_INVALID_QUEUE_KINDS As for crgpu_buffer_create(),
 *         checked after `out_requirements->base`. Since 0.7.0 (card S94).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE As for
 *         crgpu_buffer_create(): a kind the heap's device has no queue of.
 *         Since 0.7.0 (card S94).
 * @retval CR_RESULT_GPU_ZERO_BUFFER_SIZE `desc->size` is 0.
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `desc->usage` is
 *         CRGPU_BUFFER_USAGE_NONE, or is one `desc->memory_kind` does not
 *         allow.
 * @retval CR_RESULT_GPU_INVALID_MEMORY_KIND `desc->memory_kind` is
 *         CRGPU_MEMORY_KIND_NONE or not a kind.
 * @retval CR_RESULT_GPU_MEMORY_KIND_NOT_SUPPORTED As for
 *         crgpu_buffer_create().
 * @retval CR_RESULT_GPU_HEAP_MISMATCH The heap is not a
 *         CRGPU_HEAP_RESOURCE_CLASS_BUFFERS heap, or `desc->memory_kind`
 *         is not the heap's.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API's query fails.
 *
 * The desc checks are crgpu_buffer_create()'s, in its order; the heap
 * checks come after them.
 */
CR_RESULT crgpu_heap_get_buffer_placement_requirements(
    crgpu_heap heap,
    const crgpu_buffer_desc *desc,
    crgpu_placement_requirements *out_requirements);

/**
 * @brief Reports what an image of `desc` needs to be placed in `heap`.
 *
 * The same `desc` and heap give the same answer for as long as the heap
 * exists. Nothing is allocated in the heap.
 *
 * @param[in]  heap             Heap the image would be placed in.
 * @param[in]  desc             The image, as crgpu_image_create_placed()
 *                              would be given it.
 * @param[out] out_requirements Receives the size and alignment.
 *
 * @retval CR_SUCCESS `out_requirements` was filled in.
 * @retval CR_RESULT_GPU_INVALID_HEAP `heap` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_IMAGE_DESC; or, checked after
 *         `out_requirements` is found not NULL, `out_requirements->base.type`
 *         is not CR_STRUCT_TYPE_GPU_PLACEMENT_REQUIREMENTS.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in `desc->base.next`'s
 *         chain is neither a crgpu_image_multisample_desc nor a
 *         crgpu_resource_queue_kinds_desc, or it holds two of either
 *         (CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN), as for crgpu_image_create();
 *         or, checked after `out_requirements->base.type`,
 *         `out_requirements->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_requirements` is NULL.
 * @retval (each result of crgpu_image_create()'s desc checks, in its
 *         order, the crgpu_resource_queue_kinds_desc's first, after
 *         `out_requirements->base`; a kind is checked against the heap's
 *         device's queues.)
 * @retval CR_RESULT_GPU_INVALID_IMAGE_USAGE `desc->usage` has
 *         CRGPU_IMAGE_USAGE_TRANSIENT_ATTACHMENT or
 *         CRGPU_IMAGE_USAGE_PRESENTABLE. A transient attachment's memory
 *         is the tile's or lazily allocated and a presentable image's is the
 *         swap chain's, never a heap's.
 * @retval CR_RESULT_GPU_HEAP_MISMATCH The heap's class is not the image's
 *         (see CRGPU_HEAP_RESOURCE_CLASS).
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API's query fails.
 */
CR_RESULT crgpu_heap_get_image_placement_requirements(
    crgpu_heap heap,
    const crgpu_image_desc *desc,
    crgpu_placement_requirements *out_requirements);

/**
 * @brief Creates a buffer in `heap`'s memory at `offset`.
 *
 * The result is a crgpu_buffer like any other: its views, binding, copies,
 * barriers, crgpu_buffer_get_desc() and crgpu_buffer_destroy() are
 * unchanged, and crgpu_buffer_get_gpu_address() gives its address. Destroying it frees
 * nothing to the device; the bytes stay the heap's, and once the buffer is
 * destroyed another resource may be placed over them. Its contents are
 * undefined until written, as any new buffer's are, whatever was in those
 * bytes before.
 *
 * Mapping keeps its contract: a placed buffer has one mapping at a time and
 * may stay mapped for as long as it exists. Several buffers of one heap may
 * be mapped at once.
 *
 * Nothing checks that the bytes are free. Two live resources placed over one
 * byte is undefined, on every backend.
 *
 * @param[in]  heap       Heap to place the buffer in.
 * @param[in]  offset     Byte offset in the heap: a multiple of the
 *                        alignment crgpu_heap_get_buffer_placement_requirements()
 *                        reports for `desc`.
 * @param[in]  desc       Buffer configuration. `memory_kind` is the heap's.
 * @param[out] out_buffer Receives the new buffer on success.
 *
 * @retval CR_SUCCESS The buffer was created.
 * @retval (each result of crgpu_heap_get_buffer_placement_requirements(), in
 *         its order, with `out_buffer` in place of `out_requirements`, and
 *         without the two about `out_requirements->base`.)
 * @retval CR_RESULT_GPU_PLACEMENT_MISALIGNED `offset` is not a multiple of
 *         the reported alignment.
 * @retval CR_RESULT_GPU_PLACEMENT_OUT_OF_RANGE `offset` plus the reported
 *         size runs past the end of the heap.
 * @return Another CR_RESULT if the backend fails.
 *
 * @see crgpu_buffer_destroy()
 */
CR_RESULT crgpu_buffer_create_placed(
    crgpu_heap heap,
    uint64_t offset,
    const crgpu_buffer_desc *desc,
    crgpu_buffer *out_buffer);

/**
 * @brief Creates an image in `heap`'s memory at `offset`.
 *
 * The result is a crgpu_image like any other, destroyed with
 * crgpu_image_destroy(), with a placed buffer's rules for what destroying
 * it frees and what overlapping placements are, and crgpu_image_create()'s
 * rules for its contents and for the first use of an attachment image. An
 * image in a CRGPU_HEAP_RESOURCE_CLASS_ATTACHMENT_IMAGES heap has an
 * attachment usage, so that first-use rule is always its.
 *
 * @param[in]  heap      Heap to place the image in.
 * @param[in]  offset    Byte offset in the heap: a multiple of the alignment
 *                       crgpu_heap_get_image_placement_requirements() reports
 *                       for `desc`.
 * @param[in]  desc      Image configuration.
 * @param[out] out_image Receives the new image on success.
 *
 * @retval CR_SUCCESS The image was created.
 * @retval (each result of crgpu_heap_get_image_placement_requirements(), in
 *         its order, with `out_image` in place of `out_requirements`, and
 *         without the two about `out_requirements->base`.)
 * @retval CR_RESULT_GPU_IMAGE_TOO_LARGE A dimension or the layer count is
 *         past the heap's device's adapter's limit, as crgpu_image_create()
 *         has it; checked before the size and alignment the offset is
 *         held to are asked of the graphics API, which on Metal ends the
 *         process for an image past the limit. Nothing is made. Since
 *         0.4.0.
 * @retval CR_RESULT_GPU_PLACEMENT_MISALIGNED `offset` is not a multiple of
 *         the reported alignment.
 * @retval CR_RESULT_GPU_PLACEMENT_OUT_OF_RANGE `offset` plus the reported
 *         size runs past the end of the heap.
 * @return Another CR_RESULT if the backend fails.
 *
 * @see crgpu_image_destroy()
 */
CR_RESULT crgpu_image_create_placed(
    crgpu_heap heap,
    uint64_t offset,
    const crgpu_image_desc *desc,
    crgpu_image *out_image);

// ============================================================================
//  Image Layout
//  Maps to: VkImageLayout (Vulkan)
// ============================================================================

/**
 * @brief The layout an image is in, which decides what it may be used for.
 *
 * Maps to VkImageLayout on Vulkan.
 */
typedef uint32_t CRGPU_IMAGE_LAYOUT;

enum {
	/**
	 * No layout: what a new image is in. As the old layout of a barrier, it
	 * says the contents of what the barrier moves need not be kept: after the
	 * barrier they are undefined, whatever layout they were in. Never a new
	 * layout.
	 */
	CRGPU_IMAGE_LAYOUT_UNDEFINED                        = 0,
	/**
	 * What a storage image is read and written in through a storage slot.
	 * That is all it promises: one graphics API lets an image in this layout
	 * be used for anything, and another has no such state, so a caller that
	 * samples it, renders to it or copies it moves it to the layout for
	 * that first. For an image created without CRGPU_IMAGE_USAGE_STORAGE
	 * it is only a layout with nothing in particular allowed.
	 *
	 * A barrier whose old and new layouts are both this is not a no-op: see
	 * crgpu_command_list_image_barrier().
	 */
	CRGPU_IMAGE_LAYOUT_GENERAL                          = 1,
	/** Rendered into as a color attachment. */
	CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL         = 2,
	/** Rendered into as the depth/stencil attachment. */
	CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL = 3,
	/** Sampled by a shader. */
	CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY                 = 4,
	/** The source of a copy or blit. */
	CRGPU_IMAGE_LAYOUT_TRANSFER_SRC                     = 5,
	/**
	 * The destination of a copy or blit.
	 *
	 * A barrier whose old and new layouts are both this is not a no-op: see
	 * crgpu_command_list_image_barrier().
	 */
	CRGPU_IMAGE_LAYOUT_TRANSFER_DST                     = 6,
	/** Ready to present: what a swap chain image is handed back in. */
	CRGPU_IMAGE_LAYOUT_PRESENT_SRC                      = 7,
	/**
	 * The depth/stencil attachment read and never written: tested against
	 * as a pass's read-only depth attachment
	 * (crgpu_rendering_depth_read_only_desc) and sampled by shaders, at
	 * once. Every aspect the image's format has is read-only: depth alone
	 * for a depth format, depth and stencil for a depth and stencil
	 * format. Only for an image created with
	 * CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT; sampling it needs
	 * CRGPU_IMAGE_USAGE_SAMPLED too, and a descriptor write of a view of it
	 * names this layout (crgpu_descriptor_image_info::image_layout).
	 *
	 * Maps to: VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL (Vulkan);
	 * D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ (D3D12); nothing on
	 * Metal, which has no layouts. Since 0.7.0 (card A11).
	 */
	CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY          = 8,
	/**
	 * A depth and stencil image's depth read-only (tested against and
	 * sampled, as #CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY) while its
	 * stencil is tested and written as an attachment. Only for an image of
	 * a format with both aspects, created with
	 * CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT.
	 *
	 * Maps to: VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT_OPTIMAL
	 * (Vulkan); the depth plane in D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ
	 * and the stencil plane in D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE
	 * (D3D12); nothing on Metal. Since 0.7.0 (card A11).
	 */
	CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT = 9,
	/**
	 * The reverse: depth tested and written as an attachment, stencil
	 * read-only (tested against and sampled through a stencil view). Only
	 * for an image of a format with both aspects, created with
	 * CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT.
	 *
	 * Maps to: VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY_OPTIMAL
	 * (Vulkan); the depth plane in D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE
	 * and the stencil plane in D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ
	 * (D3D12); nothing on Metal. Since 0.7.0 (card A11).
	 */
	CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY = 10,
};

// ============================================================================
//  Image Barrier
//  Maps to: vkCmdPipelineBarrier (Vulkan)
// ============================================================================

/**
 * @brief Transitions an image from one layout to another, inserting the
 * pipeline barrier dependent stages need to wait correctly.
 *
 * Call before crgpu_command_list_begin_rendering() to move a swap chain image from
 * UNDEFINED/PRESENT_SRC to COLOR_ATTACHMENT_OPTIMAL, and after
 * crgpu_command_list_end_rendering() to move it back to PRESENT_SRC.
 *
 * Three rules hold on every backend, for this call and its two variants:
 *
 * - It moves every mip level and array layer of the image. To move some of
 *   them, use crgpu_command_list_image_barrier_subresource(); once that has left
 *   them in different layouts, this call's `old_layout` can no longer be
 *   true of all of them, and the caller moves each range from its own.
 * - `old_layout` is the layout the image is in when the barrier
 *   executes, or CRGPU_IMAGE_LAYOUT_UNDEFINED to say its contents need
 *   not be kept. That is the layout the barrier before it left it in, in
 *   the order the GPU runs them: recording order within a list, the
 *   lists' order within a submission, the submissions' order on the
 *   queue, and across queues the order the caller's fence waits make.
 *   A list recorded and never submitted moves nothing. Every
 *   backend takes `old_layout` as given and keeps no layout of its own;
 *   a barrier naming a layout the image isn't in (other than UNDEFINED)
 *   is undefined, not corrected.
 * - A barrier from CRGPU_IMAGE_LAYOUT_GENERAL to
 *   CRGPU_IMAGE_LAYOUT_GENERAL is not a no-op. It moves the image
 *   nowhere and orders its accesses: every write a shader made to it
 *   through a storage slot before the barrier is complete before any read
 *   or write after it. It is the caller's to record between two draws or
 *   dispatches when the second reads or overwrites what the first wrote.
 *   A barrier from CRGPU_IMAGE_LAYOUT_TRANSFER_DST to
 *   CRGPU_IMAGE_LAYOUT_TRANSFER_DST is not a no-op either: it orders the
 *   image's copies and blits, as an entry from CRGPU_RESOURCE_STATE_COPY_DEST to
 *   COPY_DEST does (crgpu_command_list_pipeline_barrier()), for the mip
 *   levels and array layers the call moves.
 *   A barrier between any other two equal layouts does nothing.
 *
 * An image created with a crgpu_resource_queue_kinds_desc keeps its layout
 * from one queue to the next; the first barrier on the next queue is
 * recorded there, from that layout (crgpu_resource_queue_kinds_desc).
 *
 * @param[in] cmd        Command list being recorded.
 * @param[in] image      Image whose layout is changed.
 * @param[in] old_layout Layout the image is in when the barrier executes,
 *                       or CRGPU_IMAGE_LAYOUT_UNDEFINED.
 * @param[in] new_layout Layout to transition into.
 */
void crgpu_command_list_image_barrier(
    crgpu_command_list cmd,
    crgpu_image image,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout);

/**
 * @brief Variant of crgpu_command_list_image_barrier() that takes an image view.
 *
 * For swap chain images, which are not created through crgpu_image_create()
 * and so have no crgpu_image handle. The three rules of
 * crgpu_command_list_image_barrier() hold.
 *
 * @param[in] cmd        Command list being recorded.
 * @param[in] image_view View whose parent image is transitioned.
 * @param[in] old_layout Layout the image is in when the barrier executes,
 *                       or CRGPU_IMAGE_LAYOUT_UNDEFINED.
 * @param[in] new_layout Layout to transition into.
 */
void crgpu_command_list_image_barrier_view(
    crgpu_command_list cmd,
    crgpu_image_view image_view,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout);

/**
 * @brief Transitions one mip/layer range of an image, leaving its other
 * subresources in the layout they were already in.
 *
 * Needed whenever subresources of one image must be in different layouts at
 * once, most notably mip chain generation with crgpu_command_list_blit_image(), where
 * mip level N is CRGPU_IMAGE_LAYOUT_TRANSFER_SRC while level N+1 is
 * CRGPU_IMAGE_LAYOUT_TRANSFER_DST. crgpu_command_list_image_barrier() transitions
 * the whole image and cannot express this.
 *
 * An image created with a crgpu_resource_queue_kinds_desc keeps its layout
 * from one queue to the next; the first barrier on the next queue is
 * recorded there, from that layout (crgpu_resource_queue_kinds_desc).
 *
 * @param[in] cmd        Command list being recorded.
 * @param[in] image      Image whose subresource range is changed.
 * @param[in] range      Mip levels and array layers to transition.
 * @param[in] old_layout Layout every subresource in the range is in when the
 *                       barrier executes (see
 *                       crgpu_command_list_image_barrier()), or
 *                       CRGPU_IMAGE_LAYOUT_UNDEFINED.
 * @param[in] new_layout Layout to transition into.
 */
void crgpu_command_list_image_barrier_subresource(
    crgpu_command_list cmd,
    crgpu_image image,
    const crgpu_image_view_desc_subresource_range *range,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout);
/**
 * @brief What a buffer or image is being used as, for
 * crgpu_command_list_pipeline_barrier().
 */
typedef uint32_t CRGPU_RESOURCE_STATE;
enum {
	CRGPU_RESOURCE_STATE_COMMON = 0,       /**< No particular use; what a new CRGPU_MEMORY_KIND_DEVICE buffer is in, and what every buffer but a READBACK one is in at the start of each submission (see crgpu_buffer_barrier) */
	CRGPU_RESOURCE_STATE_VERTEX_BUFFER,    /**< Bound as a vertex or uniform buffer */
	CRGPU_RESOURCE_STATE_INDEX_BUFFER,     /**< Bound as an index buffer */
	CRGPU_RESOURCE_STATE_RENDER_TARGET,    /**< Rendered into as a color attachment */
	CRGPU_RESOURCE_STATE_DEPTH_WRITE,      /**< Rendered into as the depth/stencil attachment */
	CRGPU_RESOURCE_STATE_SHADER_RESOURCE,  /**< Read-only in shader */
	CRGPU_RESOURCE_STATE_UNORDERED_ACCESS, /**< Read/Write (SSBO/UAV) */
	CRGPU_RESOURCE_STATE_PRESENT,          /**< Ready to present */
	CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT, /**< Read by an indirect draw or dispatch (crgpu_command_list_draw_indirect(), _draw_indexed_indirect(), _dispatch_indirect()), or as the count of crgpu_command_list_draw_indirect_count() and _draw_indexed_indirect_count() */
	CRGPU_RESOURCE_STATE_COPY_SOURCE,       /**< Read by a copy command */
	CRGPU_RESOURCE_STATE_COPY_DEST,         /**< Written by a copy or blit; an entry from it to itself orders those writes (crgpu_command_list_pipeline_barrier()) */
	/** Read by an acceleration structure build: its vertices, indices,
	 * AABBs or instances (CRGPU_EXT_RAY_QUERY). D3D12
	 * `NON_PIXEL_SHADER_RESOURCE`; Vulkan a shader read at the build stage. */
	CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_BUILD_INPUT,
	/** A build's scratch, read and written by the build
	 * (CRGPU_EXT_RAY_QUERY). D3D12 `UNORDERED_ACCESS`; Vulkan the build
	 * stage's acceleration structure reads and writes. */
	CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH,
	/** Written by crgpu_command_list_write_acceleration_structure_compacted_sizes()
	 * (CRGPU_EXT_RAY_QUERY). D3D12 `UNORDERED_ACCESS`; Vulkan a transfer
	 * write. */
	CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST,
	/**
	 * The depth/stencil attachment read and never written: tested against
	 * in a read-only pass and sampled by shaders at once, as
	 * CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY. An image's state only:
	 * what a buffer barrier naming it does is undefined. The two mixed layouts
	 * (CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT and its
	 * reverse) have no state here: this call moves every aspect of an
	 * image together, so they are reached through
	 * crgpu_command_list_image_barrier() alone. Vulkan
	 * `DEPTH_STENCIL_READ_ONLY_OPTIMAL`, read at the fragment tests and by
	 * shaders; D3D12 `D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ`. Since
	 * 0.7.0 (card A11).
	 */
	CRGPU_RESOURCE_STATE_DEPTH_READ = 14
};

/**
 * @brief Pipeline stage flags, bit-compatible with VkPipelineStageFlagBits
 * and OR'd together.
 *
 * No call takes them since a submission waits on fence values at every
 * stage (card S11 f, crgpu_submit_desc::wait_fences); kept, unchanged.
 */
typedef uint32_t CRGPU_PIPELINE_STAGE;
enum {
	CRGPU_PIPELINE_STAGE_TOP_OF_PIPE             = 0x00000001, /**< Before any stage: wait for nothing */
	CRGPU_PIPELINE_STAGE_DRAW_INDIRECT           = 0x00000002, /**< Where indirect draw and dispatch arguments are read */
	CRGPU_PIPELINE_STAGE_VERTEX_INPUT            = 0x00000004, /**< Where vertex and index buffers are read */
	CRGPU_PIPELINE_STAGE_VERTEX_SHADER           = 0x00000008, /**< The vertex shader */
	CRGPU_PIPELINE_STAGE_TESSELLATION_CONTROL    = 0x00000010, /**< The tessellation control shader */
	CRGPU_PIPELINE_STAGE_TESSELLATION_EVALUATION = 0x00000020, /**< The tessellation evaluation shader */
	CRGPU_PIPELINE_STAGE_GEOMETRY_SHADER         = 0x00000040, /**< The geometry shader */
	CRGPU_PIPELINE_STAGE_FRAGMENT_SHADER         = 0x00000080, /**< The fragment shader */
	CRGPU_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS    = 0x00000100, /**< Depth and stencil tests before the fragment shader */
	CRGPU_PIPELINE_STAGE_LATE_FRAGMENT_TESTS     = 0x00000200, /**< Depth and stencil tests after the fragment shader */
	CRGPU_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT = 0x00000400, /**< Where color attachments are written; the stage to wait at for a swap chain image */
	CRGPU_PIPELINE_STAGE_COMPUTE_SHADER          = 0x00000800, /**< The compute shader */
	CRGPU_PIPELINE_STAGE_TRANSFER                = 0x00001000, /**< Copies and blits */
	CRGPU_PIPELINE_STAGE_BOTTOM_OF_PIPE          = 0x00002000, /**< After every stage */
	CRGPU_PIPELINE_STAGE_ALL_GRAPHICS            = 0x00008000, /**< Every graphics stage */
	CRGPU_PIPELINE_STAGE_ALL_COMMANDS            = 0x00010000, /**< Every stage of every command */
};

/**
 * @brief One buffer state transition for crgpu_command_list_pipeline_barrier().
 *
 * A buffer's state lasts until the end of the submission that moved it,
 * and no further. A submission is one call of
 * crgpu_command_queue_submit_lists(), crgpu_command_queue_submit_lists_synced() or
 * crgpu_command_queue_submit(): within it, a state set by one command list is the
 * state the next list in the call starts in. At the start of each
 * submission every buffer but a READBACK one is in
 * CRGPU_RESOURCE_STATE_COMMON (a READBACK buffer is always in COPY_DEST),
 * whatever an earlier submission left it in, so the first barrier a
 * submission records for a buffer has `state_before` COMMON (COPY_DEST for
 * a READBACK buffer).
 *
 * A barrier out of COMMON is ordered after everything earlier submissions
 * on the queue did with the buffer: their writes are complete and visible,
 * and their reads are finished, before the barrier's `state_after` use
 * begins. Nothing more is needed to overwrite a buffer the last submission
 * read or wrote. That holds across queues too, for a buffer created with a
 * crgpu_resource_queue_kinds_desc naming both queues' kinds, once the later
 * submission waits on a fence value the earlier one signals. A buffer
 * created without one is used on queues of one kind only.
 *
 * The rule is buffers only. An image stays in the state or layout it was
 * last moved to, across submissions, until the caller moves it again.
 *
 * Maps to: on D3D12, a barrier out of COMMON waits on every earlier
 * command (SyncBefore ALL); on Vulkan, a barrier out of COMMON waits on every
 * earlier command and makes every earlier write available. Metal records no
 * barriers.
 */
typedef struct crgpu_buffer_barrier {
	/** `type` is CR_STRUCT_TYPE_GPU_BUFFER_BARRIER; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/**
	 * The buffer to move. Never a CRGPU_MEMORY_KIND_UPLOAD buffer, which
	 * stays in the state it is created in; a CRGPU_MEMORY_KIND_READBACK
	 * buffer only in an entry from COPY_DEST to COPY_DEST.
	 */
	crgpu_buffer buffer;
	/** The state the buffer is in when the barrier executes: COMMON for the
	 * first barrier of a buffer in a submission (COPY_DEST for a READBACK
	 * buffer; see above). */
	CRGPU_RESOURCE_STATE state_before;
	/** The state the buffer is in after it. */
	CRGPU_RESOURCE_STATE state_after;
} crgpu_buffer_barrier;

/**
 * @brief One image state transition for crgpu_command_list_pipeline_barrier().
 *
 * The whole image is moved: there is no range of mip levels or array layers
 * here. crgpu_command_list_image_barrier_subresource() moves a range between
 * layouts.
 *
 * `state_before` is the state the image is in when the barrier executes, as
 * crgpu_command_list_image_barrier()'s `old_layout` is. An image's state and
 * its layout are one: an image moved to a state here is in that state's
 * layout for the next image barrier, and an image in one of the layouts
 * named here is in its state. CRGPU_RESOURCE_STATE_RENDER_TARGET is
 * CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; DEPTH_WRITE,
 * DEPTH_STENCIL_ATTACHMENT_OPTIMAL; DEPTH_READ, DEPTH_STENCIL_READ_ONLY;
 * SHADER_RESOURCE, SHADER_READ_ONLY; UNORDERED_ACCESS, GENERAL;
 * COPY_SOURCE, TRANSFER_SRC; COPY_DEST, TRANSFER_DST; PRESENT,
 * PRESENT_SRC. COMMON, or any state not named here, as `state_before` is
 * UNDEFINED (the image's contents need not be kept); neither is ever a
 * `state_after`, and an entry from one to itself is not the equal states'
 * "does nothing" but outside the contract.
 *
 * An image created with a crgpu_resource_queue_kinds_desc keeps its layout
 * from one queue to the next; the first barrier on the next queue is
 * recorded there, from that layout (crgpu_resource_queue_kinds_desc).
 */
typedef struct crgpu_image_barrier {
	/** `type` is CR_STRUCT_TYPE_GPU_IMAGE_BARRIER; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The image to move. */
	crgpu_image image;
	/** The state the image is in when the barrier executes. */
	CRGPU_RESOURCE_STATE state_before;
	/** The state the image is in after it. */
	CRGPU_RESOURCE_STATE state_after;
} crgpu_image_barrier;

/**
 * @brief Records an execution and memory barrier moving buffers and images
 * between resource states.
 *
 * These rules hold on every backend, whatever the graphics API underneath
 * does with a given pair of states:
 *
 * - An entry whose `state_before` and `state_after` are both
 *   CRGPU_RESOURCE_STATE_UNORDERED_ACCESS is not a no-op. It moves the
 *   resource nowhere, and orders its accesses: every write made through a
 *   storage slot before the barrier is complete before any read or write
 *   after it.
 * - That barrier is the caller's to record between two draws or dispatches
 *   when the second reads or overwrites what the first wrote to the resource
 *   through a storage slot. Without it, what the second sees is undefined.
 *   It is never recorded on the caller's behalf: two writes that don't depend
 *   on each other need none, and only the caller knows which they are.
 * - A buffer entry whose `state_before` and `state_after` are both
 *   CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH (CRGPU_EXT_RAY_QUERY)
 *   is not a no-op either: it orders two builds that share a scratch range,
 *   every write of the build before it complete before any read or write of
 *   the build after it (card S25). Two builds in one
 *   crgpu_command_list_build_acceleration_structures() call never share a range
 *   (the caller's to keep apart; nothing checks it); two calls that do need
 *   this barrier between them.
 * - An entry whose `state_before` and `state_after` are both
 *   CRGPU_RESOURCE_STATE_COPY_DEST is not a no-op either. It moves the
 *   resource nowhere, and orders its copies and blits: every write a copy
 *   or blit made to it before the barrier (into a buffer:
 *   crgpu_command_list_copy_buffer(), _copy_image_to_buffer(); into an
 *   image: _copy_buffer_to_image(), _blit_image()) is complete before any
 *   copy or blit writes it after. A copy reading what a copy wrote follows
 *   a move to COPY_SOURCE (the state it is used in after,
 *   crgpu_command_list_copy_buffer()), which orders it. An image entry
 *   orders the whole image, which is then in COPY_DEST whole; a range is
 *   ordered by crgpu_command_list_image_barrier_subresource().
 * - That barrier is the caller's to record between two such writes to the
 *   same bytes; without it, what those bytes hold is undefined. Across
 *   submissions, a buffer's barrier out of COMMON orders it after every
 *   earlier one (crgpu_buffer_barrier): a later submission copying into
 *   bytes an earlier one wrote, which the caller hasn't waited for, first
 *   moves the buffer out of COMMON to COPY_DEST, even where
 *   crgpu_command_list_copy_buffer() would allow the copy in COMMON. An
 *   image or a READBACK buffer needs this barrier whenever the second write
 *   runs after the first on the same queue (recording order within a list,
 *   the lists' order in a submission, the submissions' order), in the same
 *   submission or a later one the caller hasn't waited for. Waited for: the
 *   caller saw the fence reach a value the first write's submission signals
 *   (crgpu_fence_wait() returned CR_SUCCESS, or crgpu_fence_get_value()
 *   returned that value or more), or the queue's wait-idle returned. A
 *   write on another queue is ordered by the caller's fence wait
 *   (crgpu_submit_desc::wait_fences); this entry orders its own queue's
 *   writes only. It is never recorded on the caller's
 *   behalf: writes to bytes that don't overlap need none, and only the
 *   caller knows which they are.
 * - An entry whose two states are equal and are none of UNORDERED_ACCESS,
 *   ACCELERATION_STRUCTURE_SCRATCH and COPY_DEST moves nothing and orders
 *   nothing; for an image, COMMON and the states with no layout are outside
 *   the contract (crgpu_image_barrier), and for a buffer DEPTH_READ
 *   (CRGPU_RESOURCE_STATE_DEPTH_READ).
 *
 * Maps to: vkCmdPipelineBarrier (Vulkan; COPY_DEST to itself: transfer
 * writes to transfer writes). ID3D12GraphicsCommandList7::Barrier (D3D12): a
 * buffer barrier per buffer entry, each state its access and sync, equal
 * states that are both D3D12's UNORDERED_ACCESS (UNORDERED_ACCESS,
 * ACCELERATION_STRUCTURE_SCRATCH and ACCELERATION_STRUCTURE_SIZE_DEST, equal
 * or not) an UNORDERED_ACCESS to UNORDERED_ACCESS barrier, COPY_DEST to
 * itself a COPY to COPY one; a texture barrier per image entry, between the
 * two states' layouts (crgpu_image_barrier; UNORDERED_ACCESS to
 * UNORDERED_ACCESS as an UNORDERED_ACCESS to UNORDERED_ACCESS texture
 * barrier), COPY_DEST to itself in COMMON both sides. Metal orders access to
 * a resource itself, and records nothing but for an entry from COPY_DEST to
 * COPY_DEST, which ends the list's open blit encoder, so that the next copy
 * opens another.
 *
 * Nothing is recorded if an element of `buffer_barriers` has a `base` other than {CR_STRUCT_TYPE_GPU_BUFFER_BARRIER, NULL} or an element of `image_barriers` has a `base` other than {CR_STRUCT_TYPE_GPU_IMAGE_BARRIER, NULL}
 * (see CR_STRUCT_BASE).
 *
 * @param[in] cmd                  Command list being recorded.
 * @param[in] buffer_barriers      Array of buffer state transitions. May be
 *                                 NULL when `buffer_barrier_count` is 0.
 * @param[in] buffer_barrier_count Number of elements in `buffer_barriers`.
 * @param[in] image_barriers       Array of image state transitions. May be
 *                                 NULL when `image_barrier_count` is 0.
 * @param[in] image_barrier_count  Number of elements in `image_barriers`.
 */
void crgpu_command_list_pipeline_barrier(
    crgpu_command_list cmd,
    const crgpu_buffer_barrier *buffer_barriers,
    uint32_t buffer_barrier_count,
    const crgpu_image_barrier *image_barriers,
    uint32_t image_barrier_count);

/**
 * @brief Creates a surface for a native window, for a swap chain to present
 * to.
 *
 * @param[in]  instance       Instance to create the surface on.
 * @param[in]  window_handle  The platform's native window object:
 *                            - Windows (Win32): `HWND`.
 *                            - macOS (AppKit): `NSWindow*` or `CAMetalLayer*`.
 *                            - Linux (X11 / Wayland): `Window` or
 *                              `wl_surface*`.
 * @param[in]  display_handle The platform's display connection:
 *                            - Linux Wayland: `wl_display*`.
 *                            - Linux X11: `Display*`.
 *                            - Windows: unused, pass NULL.
 * @param[out] out_surface    Receives the new surface on success.
 *
 * @retval CR_SUCCESS The surface was created.
 * @retval CR_RESULT_GPU_INVALID_INSTANCE `instance` is NULL.
 * @retval CR_RESULT_GPU_INVALID_WINDOW_HANDLE `window_handle` is NULL.
 * @retval CR_RESULT_GPU_INVALID_DISPLAY_HANDLE `display_handle` is NULL where
 *         the platform needs one (Vulkan, other than on Windows).
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_surface` is NULL.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_surface_destroy()
 */
CR_RESULT crgpu_surface_create(
    crgpu_instance instance,
    void *window_handle,
    void *display_handle,
    crgpu_surface *out_surface);

/**
 * @brief Destroys a surface.
 *
 * @warning Destroy any swap chain created on the surface first.
 *
 * @param[in] surface Surface to destroy.
 */
void crgpu_surface_destroy(crgpu_surface surface);

/**
 * @brief Callback that creates the native surface for
 * crgpu_surface_create_from_callback().
 *
 * The native types are passed as `void *` to keep this header free of Vulkan
 * types.
 *
 * @param[in]  vk_instance The instance's `VkInstance`.
 * @param[in]  user_data   The `user_data` given to
 *                         crgpu_surface_create_from_callback().
 * @param[out] out_surface A `VkSurfaceKHR *` that receives the created
 *                         surface.
 *
 * @return true if the surface was created and written to `out_surface`,
 *         false otherwise.
 */
typedef bool (*crgpu_surface_create_fn)(
    void *vk_instance,
    void *user_data,
    void *out_surface);

/**
 * @brief Creates a surface by having the caller make the native surface
 * object.
 *
 * For windowing libraries that create the native surface themselves: `create_fn`
 * is called once, during this call, with the instance's native handle.
 *
 * @note Not implemented by the D3D12 backend, where it returns NULL.
 *
 * @param[in] instance  Instance to create the surface on.
 * @param[in] user_data Passed through to `create_fn` unchanged.
 * @param[in] create_fn Callback that creates the native surface.
 *
 * @return The new surface, or NULL if `instance` or `create_fn` is NULL, the
 *         surface could not be allocated, or `create_fn` returned false.
 */
crgpu_surface crgpu_surface_create_from_callback(
    crgpu_instance instance,
    void *user_data,
    crgpu_surface_create_fn create_fn);

/**
 * @brief When a presented image is shown, against the display's refresh.
 *
 * A swap chain names exactly one (crgpu_swap_chain_desc::present_mode), and
 * one its surface offers (crgpu_surface_get_present_modes()): taken exactly
 * or refused, on every backend. There is no default.
 *
 * @see CRGPU_PRESENT_MODE_Constants
 */
typedef uint32_t CRGPU_PRESENT_MODE;

/**
 * @name Present Modes
 * @anchor CRGPU_PRESENT_MODE_Constants
 *
 * Since 0.7.0, 0 is NONE and IMMEDIATE is 3 (card S95; IMMEDIATE was 0, so
 * that a zeroed desc had chosen tearing). A value appended later takes the
 * CRGPU_PRESENT_MODES bit of its value.
 */
/** @{ */
enum {
	/** Refused with CR_RESULT_GPU_INVALID_PRESENT_MODE: a zeroed desc has
	 *  not chosen. Since 0.7.0 (card S95). */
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
	 * macOS only). Was 0 before 0.7.0 (card S95).
	 */
	CRGPU_PRESENT_MODE_IMMEDIATE = 3,
};
/** @} */

/**
 * @brief A set of present modes, one bit each: bit `1u << m` for
 * CRGPU_PRESENT_MODE `m`. Reported by crgpu_surface_get_present_modes().
 * Since 0.7.0 (card S95).
 * @see CRGPU_PRESENT_MODES_Constants
 */
typedef uint32_t CRGPU_PRESENT_MODES;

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

/**
 * @brief How a swap chain's window occupies the display.
 */
typedef uint8_t CRGPU_FULLSCREEN_MODE;
enum {
	/** An ordinary window. */
	CRGPU_FULLSCREEN_MODE_WINDOWED   = 0,
	/** Exclusive fullscreen: the swap chain owns the display. */
	CRGPU_FULLSCREEN_MODE_FULLSCREEN = 1,
	/** A borderless window covering the display. */
	CRGPU_FULLSCREEN_MODE_BORDERLESS = 2,
};

/**
 * @brief How the compositor shows a back buffer whose size isn't the
 * surface's.
 *
 * A swap chain names exactly one (crgpu_swap_chain_desc::present_scaling),
 * and there is no default. Each value is the narrowest rule all three graphics
 * APIs keep, and holds whenever the back buffer and the surface differ in
 * size, as during a resize before the caller has made a new swap chain at the
 * new size. When they match, all three show the back buffer as it is.
 *
 * Neither the filter the compositor scales with nor the color of what the
 * back buffer leaves uncovered is promised: neither can be chosen on every
 * backend. A caller that needs either does its own scaling with a draw into
 * back buffers of the surface's size and names ONE_TO_ONE.
 *
 * Which values a surface takes is per surface:
 * crgpu_surface_get_present_scalings(). A pixel of the surface is the
 * window's own: on Metal, the layer's `contentsScale` says how many of the
 * display's it covers.
 *
 * @see CRGPU_PRESENT_SCALING_Constants
 */
typedef uint32_t CRGPU_PRESENT_SCALING;

/**
 * @name Present Scalings
 * @anchor CRGPU_PRESENT_SCALING_Constants
 *
 * One bit each, so that crgpu_surface_get_present_scalings() can report a
 * set; a swap chain names exactly one.
 *
 * | Value      | D3D12 (flip model, HWND) | Vulkan (`VK_KHR_swapchain_maintenance1`) | Metal (`CAMetalLayer`) |
 * |------------|--------------------------|------------------------------------------|------------------------|
 * | ONE_TO_ONE | `DXGI_SCALING_NONE`      | `ONE_TO_ONE`, gravity `MIN` on X and Y, or no scaling with the surface's size | `contentsGravity` top left |
 * | STRETCH    | `DXGI_SCALING_STRETCH`   | `STRETCH`                                | `kCAGravityResize` |
 * | ASPECT_FIT | not offered              | `ASPECT_RATIO_STRETCH`, gravity `CENTERED`; not offered on Win32 | `kCAGravityResizeAspect` |
 */
/** @{ */
enum {
	/** Refused with CR_RESULT_GPU_INVALID_PRESENT_SCALING: a zeroed desc
	 *  has not chosen. */
	CRGPU_PRESENT_SCALING_NONE       = 0,
	/** Pixel for pixel, the back buffer's top-left pixel at the surface's
	 *  top-left. What of the surface the back buffer doesn't cover, and what
	 *  of the back buffer falls outside the surface, is unspecified. */
	CRGPU_PRESENT_SCALING_ONE_TO_ONE = 1u << 0,
	/** Scaled to fill the surface, each axis on its own: the aspect ratio is
	 *  not kept. */
	CRGPU_PRESENT_SCALING_STRETCH    = 1u << 1,
	/** Scaled to fit inside the surface with the aspect ratio kept, and
	 *  centred. The bars beside or above and below it are unspecified. */
	CRGPU_PRESENT_SCALING_ASPECT_FIT = 1u << 2,
};
/** @} */

/**
 * @brief How the display reads a swap chain's pixel values: the colour
 * primaries, the transfer function and the range together.
 *
 * Not the format's business, and the two never stand in for each other:
 * - CRGPU_FORMAT says how a pixel is laid out and what the GPU does to a
 *   value as a shader reads or writes it. An `_SRGB` format has the GPU
 *   apply the sRGB curve itself (a shader writes linear values, memory
 *   holds encoded ones); it says nothing of what colour the numbers are.
 * - CRGPU_COLOR_SPACE says what the compositor and the display take the
 *   numbers in memory to mean: which red 1.0 is (Rec.709 or Rec.2020), how a
 *   number becomes light (the sRGB curve, linear, PQ), and whether values
 *   past 1.0 count.
 *
 * So B8G8R8A8_UNORM and B8G8R8A8_UNORM_SRGB are both SRGB_NONLINEAR: in the
 * first the shader writes encoded values, in the second the GPU encodes
 * them. A surface takes some pairs and not others, which
 * crgpu_surface_get_formats() reports.
 *
 * Exactly one value; NONE is refused (a zeroed desc has not chosen). The
 * names are Vulkan's:
 * - SRGB_NONLINEAR: Rec.709 primaries, the sRGB curve. Vulkan
 *   `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`; DXGI
 *   `DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709`; Metal `kCGColorSpaceSRGB`.
 * - EXTENDED_SRGB_LINEAR: Rec.709 primaries, linear, values outside [0, 1]
 *   kept (1.0 the SDR white). Vulkan
 *   `VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT`; DXGI
 *   `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`; Metal
 *   `kCGColorSpaceExtendedLinearSRGB` with `wantsExtendedDynamicRangeContent`.
 * - HDR10_ST2084: Rec.2020 primaries, the PQ curve (SMPTE ST 2084). Vulkan
 *   `VK_COLOR_SPACE_HDR10_ST2084_EXT`; DXGI
 *   `DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`; Metal
 *   `kCGColorSpaceITUR_2100_PQ` with `wantsExtendedDynamicRangeContent`.
 *
 * Vulkan's last two need the instance extension
 * `VK_EXT_swapchain_colorspace`, enabled where the loader has it; without it
 * a surface reports SRGB_NONLINEAR only. A value appended later (HLG,
 * Display P3) breaks nothing.
 *
 * Metal tags its layer with the colour space (it set none before 0.7.0, so
 * sRGB content showed over-saturated on a P3 display); a little less
 * saturated there now, as the other backends already were.
 *
 * Since 0.7.0 (card S11 c).
 */
typedef uint32_t CRGPU_COLOR_SPACE;
enum {
	/** Refused with CR_RESULT_GPU_INVALID_COLOR_SPACE: a zeroed desc has not
	 *  chosen. */
	CRGPU_COLOR_SPACE_NONE                 = 0,
	/** Rec.709 primaries, the sRGB curve. */
	CRGPU_COLOR_SPACE_SRGB_NONLINEAR       = 1,
	/** Rec.709 primaries, linear, values outside [0, 1] kept. */
	CRGPU_COLOR_SPACE_EXTENDED_SRGB_LINEAR = 2,
	/** Rec.2020 primaries, the PQ curve (SMPTE ST 2084). */
	CRGPU_COLOR_SPACE_HDR10_ST2084         = 3,
};

/**
 * @brief A back buffer format and the colour space a surface takes it in,
 * as crgpu_surface_get_formats() reports them. Since 0.7.0 (card S11 c).
 */
/* Frozen: an array element, filled in by crgpu_surface_get_formats(). It never changes; a new need gets a new type. */
typedef struct CRGPU_SURFACE_FORMAT {
	/** A back buffer format the surface takes with #color_space. */
	CRGPU_FORMAT format;
	/** The colour space the surface takes it in. */
	CRGPU_COLOR_SPACE color_space;
} CRGPU_SURFACE_FORMAT;

/**
 * @brief Configuration descriptor used to initialize a rendering surface target
 * linked to the OS windowing system.
 *
 * Handled by the driver to allocate a ring buffer of textures (back buffers)
 * that flip onto the screen.
 */
typedef struct crgpu_swap_chain_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The window surface the swap chain presents to. */
	crgpu_surface surface;

	/**
	 * @brief The queue this swap chain's presentation is ordered against.
	 *
	 * Required on every backend, not just a hint: D3D12 must bind the
	 * DXGI swap chain to a specific ID3D12CommandQueue at creation time and
	 * cannot rebind it later, so this is where that queue comes from instead
	 * of a backend silently assuming "the graphics queue." Render all work
	 * destined for this swap chain's images on this same queue before
	 * calling crgpu_swap_chain_present - presentation is ordered relative
	 * to it, not to whichever queue you happen to submit on.
	 *
	 * The swap chain's images are used on this queue only: rendered to,
	 * copied and presented here. Vulkan creates them
	 * VK_SHARING_MODE_EXCLUSIVE on this queue's family, which
	 * crgpu_adapter_supports_surface() has said can present (card S94;
	 * they never take a crgpu_resource_queue_kinds_desc).
	 */
	crgpu_command_queue queue;

	/**
	 * Requested back-buffer width in pixels. Usually matches the window client
	 * area width.
	 */
	uint32_t width;

	/**
	 * Requested back-buffer height in pixels. Usually matches the window
	 * client area height.
	 */
	uint32_t height;

	/**
	 * @brief The number of back buffers, within what
	 * crgpu_surface_get_image_count_range() reports: taken exactly or
	 * refused (since 0.7.0, card S95 c). The presentation engine may make
	 * more (Vulkan's rule); crgpu_swap_chain_get_desc() reports how many
	 * were made.
	 */
	uint32_t buffer_count;

	/**
	 * The color and pixel format schema requested for the surface (e.g.,
	 * BGRA8_UNORM or RGBA16_SFLOAT).
	 */
	CRGPU_FORMAT format;

	/**
	 * How the display reads the back buffers: exactly one
	 * CRGPU_COLOR_SPACE, and with #format a pair
	 * crgpu_surface_get_formats() reports. Required: NONE is refused.
	 * HDR metadata (mastering display, content light levels) is a struct
	 * chained later. Since 0.7.0 (card S11 c).
	 */
	CRGPU_COLOR_SPACE color_space;

	/**
	 * @brief The present mode: exactly one CRGPU_PRESENT_MODE, and one the
	 * surface offers (crgpu_surface_get_present_modes()). Required: NONE
	 * is refused. Taken exactly or refused, on every backend (card S95).
	 * @see CRGPU_PRESENT_MODE
	 */
	CRGPU_PRESENT_MODE present_mode;

	/**
	 * @brief How the compositor shows a back buffer of another size than the
	 * surface: exactly one CRGPU_PRESENT_SCALING, and one the surface takes
	 * (crgpu_surface_get_present_scalings()). Required: NONE is refused.
	 * @see CRGPU_PRESENT_SCALING
	 */
	CRGPU_PRESENT_SCALING present_scaling;

	/**
	 * @brief Toggles whether the graphics device initializes in exclusive
	 * fullscreen monitor mode or stays bounded inside a standard desktop window
	 * framework.
	 */
	CRGPU_FULLSCREEN_MODE fullscreen_mode;

	/**
	 * @brief Usages the back buffers need beyond being rendered into.
	 *
	 * Back buffers are always usable as a color attachment; this adds to
	 * that, e.g. CRGPU_IMAGE_USAGE_TRANSFER_DST to copy/blit a finished
	 * image into them with crgpu_command_list_blit_image. Leave 0 for none.
	 * crgpu_swap_chain_create fails if the surface can't support a
	 * requested usage.
	 * @see CRGPU_IMAGE_USAGE
	 */
	CRGPU_IMAGE_USAGE usage;

	/**
	 * @brief How many frames may be in flight on the GPU: what
	 * crgpu_swap_chain_acquire_next_image() waits for.
	 *
	 * 1 to 16 (DXGI's SetMaximumFrameLatency range, the narrowest every API
	 * takes). Acquire returns only once the
	 * submission synchronized with this swap chain
	 * (crgpu_command_queue_submit_lists_synced(), or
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
	 * fence for the value signalled `max_frames_in_flight` presents back,
	 * and SetMaximumFrameLatency with the same number through
	 * DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT, its waitable
	 * object waited on in acquire (D3D12); a CPU wait on the in-flight
	 * MTLSharedEvent for the value signalled that many presents back, and
	 * CAMetalLayer.maximumDrawableCount set to the smaller of 3 and
	 * `max_frames_in_flight` + 1 (Metal).
	 *
	 * Since 0.7.0 (card S95).
	 */
	uint32_t max_frames_in_flight;
} crgpu_swap_chain_desc;

/**
 * @brief Reports which present scalings a swap chain on a surface may name.
 *
 * The answer is per surface and per device, and is the same for every
 * present mode: a scaling it reports is taken by crgpu_swap_chain_create()
 * whatever `present_mode` the desc names. Ask again for a surface made again.
 *
 * - D3D12: ONE_TO_ONE and STRETCH. ASPECT_FIT is never offered:
 *   `DXGI_SCALING_ASPECT_RATIO_STRETCH` acts as a stretch on a window's swap
 *   chain. ONE_TO_ONE is not offered for a window with `WS_EX_LAYOUTRTL`,
 *   where `DXGI_SCALING_NONE` aligns the right edges; the window's style is
 *   read at this call and at crgpu_swap_chain_create().
 * - Vulkan: ONE_TO_ONE always. Where the device has
 *   `VK_KHR_swapchain_maintenance1`, also what the surface's
 *   `VkSurfacePresentScalingCapabilitiesKHR` offers for every present mode
 *   the surface has (STRETCH; ASPECT_FIT with centred gravity on both axes,
 *   but never on a Win32 surface, where a driver offering it was seen to
 *   stretch, as DXGI does). Without it, ONE_TO_ONE alone: the back buffers are then the surface's own
 *   size where the surface fixes one, and nothing is ever scaled.
 * - Metal: all three.
 *
 * @param[in]  device       Device a swap chain would be created on.
 * @param[in]  surface      Surface it would present to.
 * @param[out] out_scalings Receives the CRGPU_PRESENT_SCALING bits the
 *                          surface takes; never 0 on success.
 *
 * @retval CR_SUCCESS `out_scalings` was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SURFACE `surface` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_scalings` is NULL.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED The device was created without
 *         CRGPU_FEATURE_PRESENT.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails, or
 *         CR_RESULT_OUT_OF_MEMORY.
 */
CR_RESULT crgpu_surface_get_present_scalings(
    crgpu_device device,
    crgpu_surface surface,
    uint32_t *out_scalings);

/**
 * @brief Reports the format and colour space pairs a swap chain on a
 * surface may name.
 *
 * Per surface and per device, as crgpu_surface_get_present_scalings() is;
 * ask again for a surface made again, and after the window moves to another
 * display (whether a display shows HDR is the display's). Writes at most
 * `capacity` pairs and always sets `*out_count` to how many there are, so
 * a call with `capacity` 0 and `out_formats` NULL asks the count. The order
 * is the API's, and means nothing. A pair whose format has no
 * CRGPU_FORMAT is left out.
 * - Vulkan: vkGetPhysicalDeviceSurfaceFormatsKHR, translated.
 * - D3D12: with SRGB_NONLINEAR, B8G8R8A8_UNORM, B8G8R8A8_UNORM_SRGB,
 *   R8G8B8A8_UNORM, R8G8B8A8_UNORM_SRGB, R10G10B10A2_UNORM and
 *   R16G16B16A16_FLOAT; with EXTENDED_SRGB_LINEAR, R16G16B16A16_FLOAT; with
 *   HDR10_ST2084, R10G10B10A2_UNORM, where the window's output reports an
 *   HDR colour space (IDXGIOutput6::GetDesc1). The flip model refuses an
 *   `_SRGB` buffer format, so an `_SRGB` swap chain's buffers are made in
 *   the UNORM format and its back buffer views in the `_SRGB` one (DXGI's
 *   own practice): the same pairs as Vulkan and Metal. DXGI checks a colour
 *   space only on a swap chain (CheckColorSpaceSupport): creation checks
 *   again, and refuses what DXGI refuses.
 * - Metal: with SRGB_NONLINEAR, BGRA8_UNORM, BGRA8_UNORM_SRGB and
 *   RGBA16_FLOAT; with EXTENDED_SRGB_LINEAR, RGBA16_FLOAT; with
 *   HDR10_ST2084, RGB10A2_UNORM and RGBA16_FLOAT, where the screen's
 *   maximum EDR value is above 1.
 *
 * Since 0.7.0 (card S11 c).
 *
 * @param[in]  device      Device a swap chain would be created on.
 * @param[in]  surface     Surface it would present to.
 * @param[in]  capacity    The number of entries of `out_formats`.
 * @param[out] out_formats Receives up to `capacity` pairs; may be NULL when
 *                         `capacity` is 0.
 * @param[out] out_count   Receives the number of pairs the surface takes.
 *
 * @retval CR_SUCCESS `*out_count` was written, and `min(capacity,
 *         *out_count)` pairs.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SURFACE `surface` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_count` is NULL, or
 *         `out_formats` is NULL and `capacity` isn't 0.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED The device was created without
 *         CRGPU_FEATURE_PRESENT.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails, or
 *         CR_RESULT_OUT_OF_MEMORY.
 */
CR_RESULT crgpu_surface_get_formats(
    crgpu_device device,
    crgpu_surface surface,
    uint32_t capacity,
    CRGPU_SURFACE_FORMAT *out_formats,
    uint32_t *out_count);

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
 * Since 0.7.0 (card S95).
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
 * Since 0.7.0 (card S95 c).
 *
 * @param[in]  device  Device a swap chain would be created on.
 * @param[in]  surface Surface it would present to.
 * @param[out] out_min Receives the fewest back buffers; at least 1.
 * @param[out] out_max Receives the most; at least *out_min, CR_UINT32_MAX
 *                     where there is no limit.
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

/**
 * @brief Creates a swap chain for rendering to a surface.
 *
 * @param[in]  device         Device to create the swap chain on.
 * @param[in]  desc           Swap chain configuration.
 * @param[out] out_swap_chain Receives the new swap chain on success.
 *
 * @retval CR_SUCCESS The swap chain was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_SWAP_CHAIN_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_swap_chain` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SURFACE `desc->surface` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_QUEUE `desc->queue` is NULL.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED The device was created without
 *         CRGPU_FEATURE_PRESENT.
 * @retval CR_RESULT_GPU_INVALID_PRESENT_SCALING `desc->present_scaling` is
 *         CRGPU_PRESENT_SCALING_NONE or not exactly one
 *         CRGPU_PRESENT_SCALING. Checked before the surface is read.
 * @retval CR_RESULT_GPU_INVALID_COLOR_SPACE `desc->color_space` is
 *         CRGPU_COLOR_SPACE_NONE or not one CRGPU_COLOR_SPACE. Checked
 *         before the surface is read.
 * @retval CR_RESULT_GPU_INVALID_PRESENT_MODE `desc->present_mode` is
 *         CRGPU_PRESENT_MODE_NONE or not one CRGPU_PRESENT_MODE. Checked
 *         before the surface is read. Since 0.7.0 (card S95).
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS `desc->max_frames_in_flight` is
 *         0 or above 16, checked here, before the surface is read; or,
 *         checked last, after CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED,
 *         `desc->buffer_count` is outside what
 *         crgpu_surface_get_image_count_range() reports. Since 0.7.0 (card
 *         S95, S95 c).
 * @retval CR_RESULT_GPU_PRESENT_SCALING_NOT_SUPPORTED The surface doesn't
 *         take `desc->present_scaling`: it is not among what
 *         crgpu_surface_get_present_scalings() reports.
 * @retval CR_RESULT_GPU_SURFACE_FORMAT_NOT_SUPPORTED The surface doesn't
 *         take `desc->format` in `desc->color_space`: the pair is not among
 *         what crgpu_surface_get_formats() reports (D3D12: or DXGI's
 *         CheckColorSpaceSupport refuses it). The pair is taken exactly or
 *         refused; no other format is chosen.
 * @retval CR_RESULT_GPU_PRESENT_MODE_NOT_SUPPORTED The surface doesn't take
 *         `desc->present_mode`: it is not among what
 *         crgpu_surface_get_present_modes() reports. No other mode is
 *         chosen. Since 0.7.0 (card S95).
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_swap_chain_destroy()
 */
CR_RESULT crgpu_swap_chain_create(
    crgpu_device device,
    const crgpu_swap_chain_desc *desc,
    crgpu_swap_chain *out_swap_chain);

/**
 * @brief Destroys a swap chain with its back buffer images and views and
 * its own sync objects.
 *
 * @param[in] swap_chain Swap chain to destroy.
 */
void crgpu_swap_chain_destroy(crgpu_swap_chain swap_chain);

/**
 * @brief Reads a swap chain's configuration as actually created.
 *
 * This can differ from what was requested: `width`/`height` are the real
 * back-buffer size (on Vulkan the surface can dictate it, e.g. a window still
 * 1x1 before layout: its size where a ONE_TO_ONE swap chain has no
 * `VK_KHR_swapchain_maintenance1` scaling, otherwise the request clamped to
 * the range the surface takes; on Metal the size of the drawable last
 * acquired), and `buffer_count` the real image count where a backend
 * reports it. `color_space`, `present_mode` and `max_frames_in_flight` are
 * the caller's, as created: none is changed.
 *
 * @param[in]  swap_chain Swap chain to query.
 * @param[out] out_desc   Receives the swap chain's descriptor.
 *
 * @retval CR_SUCCESS `out_desc` was filled in.
 * @retval CR_RESULT_GPU_INVALID_SWAP_CHAIN `swap_chain` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_desc` is NULL.
 */
CR_RESULT crgpu_swap_chain_get_desc(
    crgpu_swap_chain swap_chain,
    crgpu_swap_chain_desc *out_desc);

/**
 * @brief Acquires the next back buffer image to render into.
 *
 * Blocks until the submission synchronized with this swap chain
 * crgpu_swap_chain_desc::max_frames_in_flight presents back has completed
 * on the GPU (nothing to wait for before that many have been made), then
 * until the presentation engine hands over an image. The frame slot
 * advances at every crgpu_swap_chain_present(), not at acquire: an acquire
 * that fails (CR_UINT32_MAX) leaves it where it was, and the caller
 * presents nothing for it. Since 0.7.0 (card S95).
 *
 * @param[in] swap_chain Swap chain to acquire from.
 *
 * @return The index of the acquired back buffer, for
 *         crgpu_swap_chain_get_image_view(), or CR_UINT32_MAX if
 *         `swap_chain` is NULL or no image could be acquired.
 */
uint32_t crgpu_swap_chain_acquire_next_image(crgpu_swap_chain swap_chain);

/**
 * @brief What a present asks beyond the swap chain's current image.
 *
 * Nothing of its own yet: the struct exists so that what a present may later
 * take is chained onto it (a time to present at, when a frame was shown,
 * per-frame HDR metadata). Since 0.7.0 (card S11 d).
 */
typedef struct crgpu_present_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_PRESENT_DESC; `next` is NULL (nothing
	 * is chained onto this struct yet). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
} crgpu_present_desc;

/**
 * @brief Presents the current back buffer to the screen.
 *
 * Call after recording and submitting the frame's commands to the queue given
 * as crgpu_swap_chain_desc::queue. Presentation is ordered against that
 * queue's work, not against whichever queue was submitted on.
 *
 * A use of that queue like a submit, under the same rule (see
 * crgpu_command_queue_submit_lists()). The swap chain itself is used by one
 * caller at a time, as every object is. Since 0.7.0 it takes a desc and
 * returns the API's result, translated (card S11 d).
 *
 * @param[in] swap_chain Swap chain holding the image to display.
 * @param[in] desc       What the present asks beyond it; required.
 *
 * @retval CR_SUCCESS The image was queued for presentation. Vulkan's
 *         VK_SUBOPTIMAL_KHR is a success: the image is presented.
 * @retval CR_RESULT_GPU_INVALID_SWAP_CHAIN `swap_chain` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_PRESENT_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_GPU_SWAP_CHAIN_OUT_OF_DATE The surface changed so that
 *         the swap chain can no longer present to it (Vulkan's
 *         VK_ERROR_OUT_OF_DATE_KHR; D3D12 and Metal never return it). Make
 *         the swap chain again.
 * @retval CR_RESULT_GPU_SURFACE_LOST The surface is gone (Vulkan's
 *         VK_ERROR_SURFACE_LOST_KHR).
 * @retval CR_RESULT_GPU_DEVICE_LOST The device was lost.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails.
 */
CR_RESULT crgpu_swap_chain_present(
    crgpu_swap_chain swap_chain,
    const crgpu_present_desc *desc);

/**
 * @brief Returns the image view of one of a swap chain's back buffers.
 *
 * The swap chain owns the view; do not destroy it.
 *
 * @param[in] swap_chain  Swap chain to get the view from.
 * @param[in] image_index Back buffer index, as returned by
 *                        crgpu_swap_chain_acquire_next_image().
 *
 * @return The image view, or NULL if `swap_chain` is NULL or `image_index` is
 *         not one of its back buffers.
 */
crgpu_image_view crgpu_swap_chain_get_image_view(
    crgpu_swap_chain swap_chain,
    uint32_t image_index);


// ============================================================================
//  Descriptor Set Layout
//  Maps to: VkDescriptorSetLayout (Vulkan) / MTLArgumentEncoder schema (Metal)
// ============================================================================


/**
 * @brief Enumerates the kinds of resources a shader binding slot can hold.
 *
 * Maps directly to VkDescriptorType on Vulkan and the corresponding
 * MTLArgumentEncoder argument kinds on Metal.
 */
typedef uint32_t CRGPU_DESCRIPTOR_TYPE;

enum {
	/** Read-only structured constant block (UBO / constant buffer). */
	CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER = 0,

	/** Read/write large data array (SSBO / structured buffer). */
	CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER = 1,

	/** Combined image + sampler in a single binding (texture2D + sampler). */
	CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER = 2,

	/** Sampled image without a sampler (use alongside SAMPLER binding). */
	CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE = 3,

	/** Standalone sampler object. */
	CRGPU_DESCRIPTOR_TYPE_SAMPLER = 4,

	/** Image the shader can both read and write (compute UAV / storage image). */
	CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE = 5,

	/** A top level acceleration structure, read by ray queries
	 * (CRGPU_EXT_RAY_QUERY). D3D12 an SRV (`t<b>`), Metal an argument
	 * buffer member, Vulkan `VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR`.
	 * A layout or pool naming it on a device created without
	 * CRGPU_FEATURE_RAY_QUERY is refused with
	 * CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED (card S23). */
	CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE = 6,

	/**
	 * A uniform buffer read at a byte offset given when its set is bound
	 * (card A3), so one buffer holds every draw's data and each draw is
	 * pointed at its part. Written as a UNIFORM_BUFFER is, its
	 * crgpu_descriptor_buffer_info naming the buffer, a base offset and the
	 * range a draw reads (never 0); each bind adds its offset to the base.
	 * A shader declares it as a uniform buffer. Carrottus GPU keeps no ring
	 * and hands out no offsets: which part of the buffer a draw reads, and
	 * when a part may be written again, are the caller's.
	 *
	 * - A binding of this type has a `count` of 1 (D3D12's root views are
	 *   not arrays); a layout holds at most
	 *   CRGPU_ADAPTER_PROPERTIES::max_dynamic_uniform_buffers of them, and so
	 *   do a pipeline's layouts together.
	 * - A set with one is bound only by
	 *   crgpu_command_list_bind_graphics_descriptor_sets_dynamic() or
	 *   crgpu_command_list_bind_compute_descriptor_sets_dynamic(); the
	 *   calls without offsets record nothing for it.
	 *
	 * Vulkan: `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC`. D3D12: a root
	 * constant buffer view (`b<binding>`, space `<set>`), outside the set's
	 * tables, set to the buffer's address plus both offsets at each bind;
	 * it takes no descriptor in a heap. Metal: the set's argument buffer
	 * member, as a uniform buffer's, and the offsets in a buffer of their
	 * own at index 25 (SPIRV-Cross's dynamic buffers: a module reading one
	 * is made with `METAL_DYNAMIC_UNIFORMS`, cmake/cr_shaders.cmake). A
	 * pool counts it as a descriptor, as every type but SAMPLER. Since 0.7.0.
	 */
	CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC = 7,
};

/**
 * @brief Bitmask of shader stages.
 */
typedef uint32_t CRGPU_SHADER_STAGE;

enum {
	/** No stage. */
	CRGPU_SHADER_STAGE_NONE                    = 0,
	/** Vertex shader. */
	CRGPU_SHADER_STAGE_VERTEX                  = 1 << 0,
	/** Fragment (pixel) shader. */
	CRGPU_SHADER_STAGE_FRAGMENT                = 1 << 1,
	/** Compute shader. */
	CRGPU_SHADER_STAGE_COMPUTE                 = 1 << 2,
	/** Geometry shader. */
	CRGPU_SHADER_STAGE_GEOMETRY                = 1 << 3,
	/** Tessellation control (hull) shader. */
	CRGPU_SHADER_STAGE_TESSELLATION_CONTROL    = 1 << 4,
	/** Tessellation evaluation (domain) shader. */
	CRGPU_SHADER_STAGE_TESSELLATION_EVALUATION = 1 << 5,

	/** Mesh shader. @see CRGPU_EXT_MESH_SHADING */
	CRGPU_SHADER_STAGE_MESH                    = 1 << 6,
	/**
	 * Task shader (D3D12's amplification shader, Metal's object shader),
	 * upstream of a mesh shader: it launches the mesh workgroups and hands
	 * them a payload. Needs CRGPU_FEATURE_TASK_SHADING.
	 */
	CRGPU_SHADER_STAGE_TASK                    = 1 << 7
};

/**
 * @brief Describes a single binding slot within a descriptor set layout.
 *
 * Each entry corresponds to one `layout(set=N, binding=M)` declaration in GLSL.
 */
/* Frozen: an array element, held by value in crgpu_descriptor_set_layout_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_descriptor_binding_desc {
	/**
	 * Slot index matching `layout(binding = N)` in GLSL. Must be unique within
	 * a layout.
	 */
	uint32_t binding;

	/**
	 * Resource type expected at this binding slot.
	 * @see CRGPU_DESCRIPTOR_TYPE
	 */
	CRGPU_DESCRIPTOR_TYPE descriptor_type;

	/**
	 * Number of resources in this binding. Use 1 for a single resource,
	 * or N for a fixed-size array (e.g. `uniform sampler2D textures[8]`).
	 */
	uint32_t count;

	/**
	 * Bitmask of shader stages that can access this binding.
	 * @see CRGPU_SHADER_STAGE
	 */
	CRGPU_SHADER_STAGE stage_flags;
} crgpu_descriptor_binding_desc;

/**
 * @brief Capacity of crgpu_descriptor_set_layout_desc::bindings.
 */
#define CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET 16

/**
 * @brief Configuration descriptor for a descriptor set layout.
 *
 * Describes the binding slots that make up one set. Pass this to
 * crgpu_descriptor_set_layout_create(), then hand the resulting
 * handle into crgpu_graphics_pipeline_desc::descriptor_set_layouts[].
 */
typedef struct crgpu_descriptor_set_layout_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC; `next` is
	 * NULL or a crgpu_descriptor_set_layout_immutable_samplers_desc (since
	 * 0.7.0, card S90), at most once. Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;

	/** The set's binding slots. Only the first #binding_count are read. */
	crgpu_descriptor_binding_desc bindings[CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
	/** Number of valid entries in #bindings. */
	uint32_t binding_count;
} crgpu_descriptor_set_layout_desc;

/**
 * @brief Creates a descriptor set layout: the fixed list of binding slots a
 * descriptor set exposes to shaders.
 *
 * The layout cannot be changed after creation. Pass it to a pipeline desc to
 * declare the binding shape the pipeline expects. The caller owns the returned
 * layout and releases it with crgpu_descriptor_set_layout_destroy().
 *
 * Backend mapping:
 * - Vulkan: creates a VkDescriptorSetLayout.
 * - Metal: creates an MTLArgumentEncoder describing the bindings.
 * - D3D12: creates no native object; records each binding's offset into the
 *   set's CBV/SRV/UAV and sampler heap ranges.
 *
 * A crgpu_descriptor_set_layout_immutable_samplers_desc chained on
 * `desc->base.next` gives some SAMPLER and COMBINED_IMAGE_SAMPLER bindings
 * samplers fixed for the layout's life (immutable samplers, card S90). The
 * layout makes those samplers from their descs and destroys them in
 * crgpu_descriptor_set_layout_destroy(), whose rule (every set and pipeline
 * made with the layout destroyed first) keeps them valid while used.
 *
 * @note On Metal every texture binding is declared as a 2D texture.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"). `desc` and what it
 * points to are read until the call returns.
 *
 * @param[in]  device     Device the layout is created on.
 * @param[in]  desc       Binding slots to declare. The struct, its chain,
 *                        its `debug_name` string and every sampler desc an
 *                        immutable samplers desc points to are read during
 *                        the call only; none needs to outlive it.
 * @param[out] out_layout Receives the new layout on success. Not written on
 *                        failure.
 *
 * @retval CR_SUCCESS The layout was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_DESC; or, checked with
 *         the immutable samplers' own (below), a sampler desc's type is not
 *         CR_STRUCT_TYPE_GPU_SAMPLER_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` holds a
 *         struct other than crgpu_descriptor_set_layout_immutable_samplers_desc
 *         (since 0.7.0); or, checked with the immutable samplers' own, a
 *         sampler desc's `base.next` is not NULL.
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN The immutable samplers desc
 *         appears twice in the chain. Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_layout` is NULL.
 * @retval CR_RESULT_GPU_TOO_MANY_DESCRIPTOR_BINDINGS `desc->binding_count`
 *         exceeds CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET.
 * @retval CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE A
 *         binding's `descriptor_type` is not a CRGPU_DESCRIPTOR_TYPE
 *         (every backend).
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED A binding's
 *         `descriptor_type` is CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE
 *         and the device wasn't created with CRGPU_FEATURE_RAY_QUERY.
 * @retval CR_RESULT_GPU_DYNAMIC_UNIFORM_BUFFER_ARRAY A binding's
 *         `descriptor_type` is CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
 *         and its `count` is not 1. The bindings are checked in order, each
 *         for the three results above. Since 0.7.0.
 * @retval CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS More bindings are
 *         CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC than the adapter's
 *         CRGPU_ADAPTER_PROPERTIES::max_dynamic_uniform_buffers. Since 0.7.0.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS The immutable samplers desc's
 *         `entry_count` is 0 or more than `desc->binding_count`, or its
 *         `entries` is NULL. Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_IMMUTABLE_SAMPLER_BINDING An entry names a
 *         binding the layout doesn't declare, a binding whose type is
 *         neither SAMPLER nor COMBINED_IMAGE_SAMPLER, or a binding an
 *         earlier entry named, or has a NULL `samplers`. Every entry is
 *         checked for this, in order, before any sampler desc is read.
 *         Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_BORDER_COLOR A sampler desc's, as
 *         crgpu_sampler_create() refuses it. Each sampler desc is checked
 *         as crgpu_sampler_create() checks its desc (its base, then its
 *         fields), entry by entry and element by element, before anything
 *         native is made. Since 0.7.0.
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The native API failed to create the
 *         layout or one of its samplers (Vulkan and Metal only); nothing is
 *         kept.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY.
 *
 * @see crgpu_descriptor_set_layout_destroy()
 */
CR_RESULT crgpu_descriptor_set_layout_create(
    crgpu_device device,
    const crgpu_descriptor_set_layout_desc *desc,
    crgpu_descriptor_set_layout *out_layout);

/**
 * @brief Destroys a descriptor set layout.
 *
 * @warning All descriptor sets allocated from this layout, and all pipelines
 * referencing it, must be destroyed before calling this.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"), but no call using this
 * object: no pipeline create or descriptor set create naming it (and, by the
 * @warning above, no set made from it still alive).
 *
 * @param[in] layout Layout to destroy.
 */
void crgpu_descriptor_set_layout_destroy(crgpu_descriptor_set_layout layout);
// ============================================================================
//  Descriptor Pool
//  Maps to: VkDescriptorPool (Vulkan) / heap of argument buffers (Metal)
// ============================================================================

/**
 * @brief Declares how many descriptors of each type a pool should pre-allocate.
 *
 * Vulkan requires knowing the total capacity up front. Size your pool to cover
 * the worst-case count across all frames-in-flight.
 */
/* Frozen: an array element, held by value in crgpu_descriptor_pool_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_descriptor_pool_size {
	/** The type of descriptor counted. */
	CRGPU_DESCRIPTOR_TYPE descriptor_type;
	/** How many descriptors of that type the pool holds, across all its sets. */
	uint32_t count;
} crgpu_descriptor_pool_size;

/**
 * @brief Capacity of crgpu_descriptor_pool_desc::pool_sizes.
 */
#define CRGPU_MAX_DESCRIPTOR_POOL_SIZES 8

/**
 * @brief Configuration descriptor for a descriptor pool.
 */
typedef struct crgpu_descriptor_pool_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;

	/** Maximum number of descriptor sets that can be allocated from this pool. */
	uint32_t max_sets;

	/** Capacity per descriptor type. Only the first #pool_size_count are read. */
	crgpu_descriptor_pool_size pool_sizes[CRGPU_MAX_DESCRIPTOR_POOL_SIZES];
	/** Number of valid entries in #pool_sizes. */
	uint32_t pool_size_count;
} crgpu_descriptor_pool_desc;

/**
 * @brief Creates a descriptor pool, the backing memory for descriptor sets.
 *
 * Create one pool per frame-in-flight (or one large shared pool) and reset it
 * each frame rather than allocating and freeing individual sets every frame.
 *
 * @param[in]  device   Device to create the pool on.
 * @param[in]  desc     Pool capacity.
 * @param[out] out_pool Receives the new pool on success.
 *
 * @retval CR_SUCCESS The pool was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_DESCRIPTOR_POOL_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_pool` is NULL.
 * @retval CR_RESULT_GPU_TOO_MANY_DESCRIPTOR_POOLS `desc->pool_size_count`
 *         exceeds CRGPU_MAX_DESCRIPTOR_POOL_SIZES.
 * @retval CR_RESULT_GPU_CANNOT_RESOLVE_API_SPECIFIC_DESCRIPTOR_TYPE A pool
 *         size's `descriptor_type` is not a CRGPU_DESCRIPTOR_TYPE (every
 *         backend).
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED A pool size's
 *         `descriptor_type` is CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE
 *         and the device wasn't created with CRGPU_FEATURE_RAY_QUERY. The
 *         pool sizes are checked in order, each for both.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_descriptor_pool_destroy()
 */
CR_RESULT crgpu_descriptor_pool_create(
    crgpu_device device,
    const crgpu_descriptor_pool_desc *desc,
    crgpu_descriptor_pool *out_pool);

/**
 * @brief Resets a pool, freeing every set allocated from it at once.
 *
 * Cheaper than freeing sets individually. Call once per frame before writing
 * new descriptors.
 *
 * @param[in] pool Pool to reset.
 */
void crgpu_descriptor_pool_reset(crgpu_descriptor_pool pool);

/**
 * @brief Destroys a descriptor pool and all sets allocated from it.
 *
 * @warning Command lists using sets from this pool must have finished
 * executing before calling this.
 *
 * @param[in] pool Pool to destroy.
 */
void crgpu_descriptor_pool_destroy(crgpu_descriptor_pool pool);
// ============================================================================
//  Descriptor Set
//  Maps to: VkDescriptorSet (Vulkan) / MTLBuffer argument buffer (Metal)
// ============================================================================

/**
 * @brief Most descriptor set layouts a pipeline can declare, and most sets one
 * crgpu_descriptor_set_create() call can allocate.
 */
#define CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS 4

/**
 * @brief Allocation descriptor for one or more descriptor sets.
 *
 * All sets in a single call are allocated from the same pool in one
 * driver round-trip (matches vkAllocateDescriptorSets semantics).
 */
typedef struct crgpu_descriptor_set_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The pool the sets are allocated from, and released by. */
	crgpu_descriptor_pool pool;

	/** Each element describes the layout for one set being allocated. */
	crgpu_descriptor_set_layout set_layouts[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS];
	/** Number of sets to allocate: the valid entries in #set_layouts. */
	uint32_t set_count;
} crgpu_descriptor_set_desc;

/**
 * @brief Allocates descriptor sets from a pool.
 *
 * The sets are released by their pool, when it is reset or destroyed.
 *
 * @param[in]  device   Device that owns the pool.
 * @param[in]  desc     Pool to allocate from and the layout of each set.
 * @param[out] out_sets Caller-supplied array of at least `desc->set_count`
 *                      elements that receives the set handles.
 *
 * @retval CR_SUCCESS The sets were allocated.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_sets` is NULL.
 * @retval CR_RESULT_GPU_INVALID_DESCRIPTOR_POOL `desc->pool` is NULL.
 * @retval CR_RESULT_GPU_ZERO_DESCRIPTOR_SET_LAYOUTS `desc->set_count` is 0.
 * @retval CR_RESULT_GPU_TOO_MANY_DESCRIPTOR_SET_LAYOUTS `desc->set_count`
 *         exceeds CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS.
 * @retval CR_RESULT_GPU_INVALID_DESCRIPTOR_SET_LAYOUT An entry of
 *         `desc->set_layouts` is NULL.
 * @retval CR_RESULT_GPU_INTERNAL_DESCRIPTOR_SET_ALLOCATION_FAIL The sets
 *         could not be allocated, e.g. the pool is out of capacity.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_descriptor_set_create(
    crgpu_device device,
    const crgpu_descriptor_set_desc *desc,
    crgpu_descriptor_set *out_sets);

// ============================================================================
//  Sampler
//  Maps to: VkSampler (Vulkan) / a D3D12_SAMPLER_DESC written into a sampler
//  descriptor heap slot at write time, not a standalone device object
//  (D3D12) / id<MTLSamplerState> (Metal).
// ============================================================================

/**
 * @brief Opaque handle to a texture sampler.
 */
typedef struct crgpu_sampler_t *crgpu_sampler;

/**
 * @brief Sampling filter used when a blit's source and destination regions
 * differ in size, or (see crgpu_sampler_desc below) when a shader samples
 * a texture between texels/mip levels.
 */
typedef uint32_t CRGPU_FILTER;
enum {
	/** The nearest texel, or mip level. */
	CRGPU_FILTER_NEAREST = 0,
	/** A linear blend of the neighbouring texels, or mip levels. */
	CRGPU_FILTER_LINEAR = 1
};

/**
 * @brief How a sampler handles texture coordinates outside [0, 1].
 */
typedef uint32_t CRGPU_ADDRESS_MODE;
enum {
	/** The texture repeats. */
	CRGPU_ADDRESS_MODE_REPEAT          = 0,
	/** The texture repeats, mirrored every other time. */
	CRGPU_ADDRESS_MODE_MIRRORED_REPEAT = 1,
	/** The edge texel extends outwards. */
	CRGPU_ADDRESS_MODE_CLAMP_TO_EDGE   = 2,
	/** The sampler's border colour (crgpu_sampler_desc::border_color) is
	 * read outside the texture. */
	CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER = 3,
};

/**
 * @brief The colour a sampler reads outside its texture, where an address
 * mode is CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER (card S90).
 *
 * The three colours every backend has, for a sampler made alone and for an
 * immutable one (a D3D12 static sampler takes no other). Read by float,
 * normalized and depth formats: each component is 0 or 1 in the format's
 * own channels (a depth comparison reads 0 or 1 as the depth). What an
 * integer format reads at the border is undefined. Starts at 1: 0 is not a
 * colour, so a zeroed desc that asks for the border is refused.
 *
 * Maps to: VK_BORDER_COLOR_FLOAT_* (Vulkan); D3D12_SAMPLER_DESC::BorderColor
 * {0,0,0,0}, {0,0,0,1} or {1,1,1,1}, or D3D12_STATIC_BORDER_COLOR_* (D3D12);
 * MTLSamplerBorderColor* (Metal).
 *
 * Why: the address mode existed and its colour was a hidden default.
 * Values are appended with explicit numbers, never inserted. Since 0.7.0.
 */
typedef uint32_t CRGPU_BORDER_COLOR;
enum {
	/** (0, 0, 0, 0). */
	CRGPU_BORDER_COLOR_TRANSPARENT_BLACK = 1,
	/** (0, 0, 0, 1). */
	CRGPU_BORDER_COLOR_OPAQUE_BLACK      = 2,
	/** (1, 1, 1, 1). */
	CRGPU_BORDER_COLOR_OPAQUE_WHITE      = 3
};

/**
 * @brief Comparison function, used by the depth test and by a comparison
 * sampler (crgpu_sampler_desc::compare_enable).
 *
 * Each compares the incoming value against the stored one and passes when
 * the comparison holds.
 */
typedef uint32_t CRGPU_COMPARE_OP;

enum {
	CRGPU_COMPARE_OP_NEVER            = 0, /**< Never passes */
	CRGPU_COMPARE_OP_LESS             = 1, /**< Passes when incoming < stored */
	CRGPU_COMPARE_OP_EQUAL            = 2, /**< Passes when incoming == stored */
	CRGPU_COMPARE_OP_LESS_OR_EQUAL    = 3, /**< Passes when incoming <= stored */
	CRGPU_COMPARE_OP_GREATER          = 4, /**< Passes when incoming > stored */
	CRGPU_COMPARE_OP_NOT_EQUAL        = 5, /**< Passes when incoming != stored */
	CRGPU_COMPARE_OP_GREATER_OR_EQUAL = 6, /**< Passes when incoming >= stored */
	CRGPU_COMPARE_OP_ALWAYS           = 7  /**< Always passes */
};

/**
 * @brief Configuration descriptor for a texture sampler.
 *
 * The same desc describes an immutable sampler
 * (crgpu_immutable_sampler_binding::samplers), so its fields' rules are an
 * immutable sampler's too.
 */
typedef struct crgpu_sampler_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_SAMPLER_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Filter when a texel covers more than one pixel (magnification). */
	CRGPU_FILTER mag_filter;
	/** Filter when a pixel covers more than one texel (minification). */
	CRGPU_FILTER min_filter;
	/** Filter between mip levels. */
	CRGPU_FILTER mipmap_filter;

	/** Addressing outside [0, 1] along U. */
	CRGPU_ADDRESS_MODE address_mode_u;
	/** Addressing outside [0, 1] along V. */
	CRGPU_ADDRESS_MODE address_mode_v;
	/** Addressing outside [0, 1] along W. */
	CRGPU_ADDRESS_MODE address_mode_w;

	/** Added to the computed level of detail before the mip level is chosen. */
	float mip_lod_bias;
	/** Lowest level of detail sampled: 0 is the full-size mip. */
	float min_lod;
	/** Highest level of detail sampled. */
	float max_lod;

	/** 1.0 disables anisotropic filtering. */
	float max_anisotropy;

	/**
	 * A comparison sampler: each texel read is compared with a reference
	 * the shader gives (GLSL's `sampler2DShadow` family, `texture()` with a
	 * depth to compare), and the read returns 1 where #compare_op holds and
	 * 0 where it doesn't, filtered as the texels would be - so a linear
	 * filter gives the share of four texels that pass. For depth textures.
	 * false for an ordinary sampler, whose #compare_op is not read.
	 */
	bool compare_enable;
	/** What the reference is compared with the texel by, the reference first: CRGPU_COMPARE_OP_LESS_OR_EQUAL passes where reference <= texel. */
	CRGPU_COMPARE_OP compare_op;
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). Not read for an immutable sampler. */
	const char *debug_name;

	/**
	 * The colour read outside the texture, a CRGPU_BORDER_COLOR. Read only
	 * when one of #address_mode_u, #address_mode_v or #address_mode_w is
	 * CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER, and then required: 0 or any other
	 * value is refused (CR_RESULT_GPU_INVALID_BORDER_COLOR). Not read
	 * otherwise, as #compare_op isn't without #compare_enable. Since 0.7.0
	 * (card S90).
	 */
	CRGPU_BORDER_COLOR border_color;
} crgpu_sampler_desc;

/**
 * @brief Creates a sampler.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"). `desc` and what it
 * points to are read until the call returns.
 *
 * @param[in]  device      Device to create the sampler on.
 * @param[in]  desc        Sampler configuration.
 * @param[out] out_sampler Receives the new sampler on success.
 *
 * @retval CR_SUCCESS The sampler was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_SAMPLER_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_sampler` is NULL.
 * @retval CR_RESULT_GPU_INVALID_BORDER_COLOR An address mode is
 *         CRGPU_ADDRESS_MODE_CLAMP_TO_BORDER and `desc->border_color` is not
 *         a CRGPU_BORDER_COLOR. Since 0.7.0 (card S90).
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * Maps to: VkSamplerCreateInfo::borderColor, VK_BORDER_COLOR_FLOAT_<colour>
 * (Vulkan); D3D12_SAMPLER_DESC::BorderColor as four floats (D3D12);
 * MTLSamplerDescriptor::borderColor (Metal).
 *
 * @see crgpu_sampler_destroy()
 */
CR_RESULT crgpu_sampler_create(
    crgpu_device device,
    const crgpu_sampler_desc *desc,
    crgpu_sampler *out_sampler);

/**
 * @brief Destroys a sampler.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"), but no call using this
 * object.
 *
 * @param[in] sampler Sampler to destroy.
 */
void crgpu_sampler_destroy(crgpu_sampler sampler);

/**
 * @brief One binding's immutable samplers: an array element of
 * crgpu_descriptor_set_layout_immutable_samplers_desc::entries (card S90).
 */
/* Frozen: an array element of crgpu_descriptor_set_layout_immutable_samplers_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_immutable_sampler_binding {
	/**
	 * The binding the samplers belong to: one of the layout's
	 * crgpu_descriptor_binding_desc::binding values, whose descriptor_type
	 * is CRGPU_DESCRIPTOR_TYPE_SAMPLER or
	 * CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER.
	 */
	uint32_t binding;

	/**
	 * The binding's samplers, one desc for each of its
	 * crgpu_descriptor_binding_desc::count elements, in array order. Each
	 * is a crgpu_sampler_desc with the rules crgpu_sampler_create() checks,
	 * its own chain included (where a YCbCr conversion would chain, card
	 * S7). Read during the call only: the layout makes and owns its
	 * samplers. Not NULL.
	 */
	const crgpu_sampler_desc *samplers;
} crgpu_immutable_sampler_binding;

/**
 * @brief Gives some of a set layout's sampler bindings samplers fixed for
 * the layout's life (immutable samplers, card S90).
 *
 * Chained onto crgpu_descriptor_set_layout_desc::base: the binding desc is
 * frozen, so the samplers can't go in it, and a chained struct leaves every
 * other layout as it is. Left out, no binding has immutable samplers. Since
 * 0.7.0.
 *
 * A binding listed here:
 *  - is never written: crgpu_device_update_descriptor_sets() writes nothing
 *    for a SAMPLER binding listed here, and writes only the image of a
 *    COMBINED_IMAGE_SAMPLER binding listed here, its `sampler` not read;
 *  - is already filled in every set made from the layout
 *    (crgpu_descriptor_set_create());
 *  - takes no sampler from a pool or heap on D3D12, and still counts
 *    against the pool's sampler count on Vulkan (its descriptors exist
 *    there), so a pool is sized the same either way.
 *
 * Maps to: VkDescriptorSetLayoutBinding::pImmutableSamplers, the layout
 * creating one VkSampler per desc and destroying them with itself
 * (Vulkan); a D3D12_STATIC_SAMPLER_DESC per element in the root signature
 * of every pipeline made with the layout, ShaderRegister the binding plus
 * the element, RegisterSpace the layout's set index, ShaderVisibility from
 * the binding's stage_flags (ALL for more than one stage), the binding
 * taken out of its set's sampler table (D3D12); one MTLSamplerState per
 * desc, made with the layout, encoded into each set's argument buffer at
 * crgpu_descriptor_set_create() (Metal).
 */
typedef struct crgpu_descriptor_set_layout_immutable_samplers_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_DESCRIPTOR_SET_LAYOUT_IMMUTABLE_SAMPLERS_DESC;
	 * `next` is NULL (nothing is chained onto this struct yet). Set by the
	 * caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Number of elements in #entries: 1 to the layout's binding_count. */
	uint32_t entry_count;
	/** The bindings with immutable samplers, each named once, in any order.
	 * Read during the call only. */
	const crgpu_immutable_sampler_binding *entries;
} crgpu_descriptor_set_layout_immutable_samplers_desc;

// ============================================================================
//  Descriptor Writes
//  Wires actual GPU resources into the allocated binding slots.
// ============================================================================

/**
 * @brief Describes a buffer range to write into a binding slot.
 */
/* Frozen: an array element of crgpu_write_descriptor_set. It never changes; a new need gets a new type. */
typedef struct crgpu_descriptor_buffer_info {
	/** The buffer to bind. */
	crgpu_buffer buffer;

	/** Byte offset from the start of the buffer to begin the binding window. */
	uint64_t offset;

	/** Byte size of the binding window, or 0 for the rest of the buffer
	 * from `offset`. Either way at most the adapter's
	 * CRGPU_ADAPTER_PROPERTIES::max_uniform_buffer_range for a uniform
	 * buffer and CRGPU_ADAPTER_PROPERTIES::max_storage_buffer_range for a
	 * storage buffer, and for a uniform buffer `offset` plus the range,
	 * rounded up to a multiple of
	 * CRGPU_ADAPTER_PROPERTIES::uniform_buffer_offset_alignment, within the
	 * buffer: crgpu_device_update_descriptor_sets() refuses anything else
	 * (card S96). */
	uint64_t range;
} crgpu_descriptor_buffer_info;

/**
 * @brief Describes an image view + sampler to write into a binding slot.
 */
/* Frozen: an array element of crgpu_write_descriptor_set. It never changes; a new need gets a new type. */
typedef struct crgpu_descriptor_image_info {
	/** The image view to bind. */
	crgpu_image_view image_view;

	/**
	 * @brief The layout the image is expected to be in when shaders access it.
	 *
	 * A CRGPU_IMAGE_LAYOUT value, never a native one. Common values:
	 *   - CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY for sampled textures.
	 *   - CRGPU_IMAGE_LAYOUT_GENERAL for storage images (read/write).
	 *
	 * @see CRGPU_IMAGE_LAYOUT
	 */
	CRGPU_IMAGE_LAYOUT image_layout;
} crgpu_descriptor_image_info;

/**
 * @brief A single write operation targeting one binding slot in a descriptor
 * set.
 *
 * Fill either buffer_info or image_info depending on the descriptor_type.
 * The unused field is ignored by the backend.
 */
typedef struct crgpu_write_descriptor_set {
	/** `type` is CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The descriptor set to write into. */
	crgpu_descriptor_set dst_set;

	/**
	 * The binding slot index to update (matches
	 * crgpu_descriptor_binding_desc::binding).
	 */
	uint32_t dst_binding;

	/** First array element to update. Use 0 for non-array bindings. */
	uint32_t dst_array_element;

	/** Number of descriptors to update starting at dst_array_element. */
	uint32_t descriptor_count;

	/**
	 * The type of descriptor being written. Must match the layout's declared
	 * type.
	 */
	CRGPU_DESCRIPTOR_TYPE descriptor_type;

	/** Set when writing UNIFORM_BUFFER or STORAGE_BUFFER descriptors. */
	const crgpu_descriptor_buffer_info *buffer_info;

	/**
	 * Set when writing SAMPLED_IMAGE, STORAGE_IMAGE, or COMBINED_IMAGE_SAMPLER
	 * descriptors.
	 */
	const crgpu_descriptor_image_info *image_info;

	/** Set when writing SAMPLER or COMBINED_IMAGE_SAMPLER descriptors. Not
	 * read, and may be NULL, for a COMBINED_IMAGE_SAMPLER binding with
	 * immutable samplers (crgpu_descriptor_set_layout_immutable_samplers_desc). */
	crgpu_sampler sampler;

	/** Set when writing CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE
	 * descriptors: `descriptor_count` top levels
	 * (CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP), none NULL. Borrowed for the
	 * call. */
	const crgpu_acceleration_structure *acceleration_structures;
} crgpu_write_descriptor_set;

/**
 * @brief Writes resource handles into one or more descriptor sets.
 *
 * The equivalent of vkUpdateDescriptorSets. Call after allocating sets and
 * before binding them to a command list.
 *
 * Nothing is recorded if an element of `writes` has a `base` other than {CR_STRUCT_TYPE_GPU_WRITE_DESCRIPTOR_SET, NULL}
 * (see CR_STRUCT_BASE).
 *
 * Nothing is written either if a write puts an image view of type
 * CRGPU_IMAGE_VIEW_TYPE_CUBE or CRGPU_IMAGE_VIEW_TYPE_CUBE_ARRAY in a
 * CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE descriptor: a storage view of a
 * cube is a CRGPU_IMAGE_VIEW_TYPE_2D_ARRAY view of its faces, on every
 * backend (D3D12 has no storage cube), and a shader declares it as a 2D
 * array image whose layer is face + 6 x cube. Every write is checked before
 * the first is made.
 *
 * Nor if a CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE write is made on a
 * device created without CRGPU_FEATURE_RAY_QUERY, or has a NULL
 * `acceleration_structures` or an element of it that is NULL (or, in a
 * Debug build, destroyed) or not a top level.
 *
 * Nor if a CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC write (card A3,
 * since 0.7.0) has a `descriptor_count` other than 1, a NULL `buffer_info`
 * or buffer, a `range` of 0, an `offset` not a multiple of
 * CRGPU_ADAPTER_PROPERTIES::uniform_buffer_offset_alignment, or an `offset`
 * plus `range` past the buffer's end.
 *
 * Nor if a CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER, _UNIFORM_BUFFER_DYNAMIC or
 * _STORAGE_BUFFER write's `offset` is not inside its buffer, or its
 * `offset` plus `range` is past the buffer's end; nor if a uniform or
 * dynamic uniform write's effective range (its `range`, or for 0 the
 * buffer's size less `offset`) is more than
 * CRGPU_ADAPTER_PROPERTIES::max_uniform_buffer_range, or its `offset` plus
 * that range, rounded up to a multiple of
 * CRGPU_ADAPTER_PROPERTIES::uniform_buffer_offset_alignment, is past the
 * buffer's end (D3D12 reads a constant buffer view in 256-byte units); nor
 * if a storage write's effective range is more than
 * CRGPU_ADAPTER_PROPERTIES::max_storage_buffer_range. Each element of
 * `buffer_info` is checked. Card S96. Since 0.7.0.
 * Maps to: the limits checked on the CPU, every backend alike, before the
 * backend's write (vkUpdateDescriptorSets on Vulkan;
 * CreateConstantBufferView, whose SizeInBytes is then the checked range
 * rounded up to 256 and never more than 65536, and
 * CreateShaderResourceView / CreateUnorderedAccessView on D3D12; the
 * argument buffer's entries on Metal).
 *
 * Nor if a CRGPU_DESCRIPTOR_TYPE_SAMPLER write is made to a binding with
 * immutable samplers (crgpu_descriptor_set_layout_immutable_samplers_desc,
 * card S90, since 0.7.0). A COMBINED_IMAGE_SAMPLER write to such a binding
 * is made, its image only: its `sampler` is not read and may be NULL.
 * Maps to: Vulkan's write of such a combined binding, which ignores its
 * sampler; D3D12 writes the SRV and no sampler slot; Metal encodes the
 * texture and leaves the sampler the set was made with.
 *
 * @param[in] device      Device that owns the sets.
 * @param[in] writes      Array of write operations.
 * @param[in] write_count Number of elements in `writes`.
 */
void crgpu_device_update_descriptor_sets(
    crgpu_device device,
    const crgpu_write_descriptor_set *writes,
    uint32_t write_count);

// ============================================================================
//  Command list binding
// ============================================================================

/**
 * @brief Binds descriptor sets for subsequent draws with a graphics pipeline.
 *
 * Maps to vkCmdBindDescriptorSets. Call after binding the pipeline and before
 * the draw.
 *
 * A set with a CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC binding is
 * bound only by crgpu_command_list_bind_graphics_descriptor_sets_dynamic(),
 * which takes its offsets: given one here, the call records nothing.
 *
 * @param[in] cmd       Command list being recorded.
 * @param[in] pipeline  Graphics pipeline whose layout defines the set slots.
 * @param[in] first_set Set index of the first element of `sets` (usually 0).
 * @param[in] sets      Array of descriptor sets to bind.
 * @param[in] set_count Number of elements in `sets`.
 */
void crgpu_command_list_bind_graphics_descriptor_sets(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t first_set,
    const crgpu_descriptor_set *sets,
    uint32_t set_count);

/**
 * @brief Compute-pipeline variant of crgpu_command_list_bind_graphics_descriptor_sets().
 *
 * A set with a CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC binding records
 * nothing here, as there: crgpu_command_list_bind_compute_descriptor_sets_dynamic().
 *
 * @param[in] cmd       Command list being recorded.
 * @param[in] pipeline  Compute pipeline whose layout defines the set slots.
 * @param[in] first_set Set index of the first element of `sets` (usually 0).
 * @param[in] sets      Array of descriptor sets to bind.
 * @param[in] set_count Number of elements in `sets`.
 */
void crgpu_command_list_bind_compute_descriptor_sets(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t first_set,
    const crgpu_descriptor_set *sets,
    uint32_t set_count);

/**
 * @brief Binds descriptor sets for subsequent draws with a graphics
 * pipeline, with an offset for each CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
 * binding they have (card A3). Since 0.7.0.
 *
 * As crgpu_command_list_bind_graphics_descriptor_sets(), and each dynamic
 * binding reads its buffer at the base offset its write gave plus its
 * offset here, for the draws recorded until its set is bound again.
 * `dynamic_offsets` holds one offset for each dynamic binding of `sets`, in
 * set order and, within a set, in increasing binding number, whatever
 * order its layout listed them in (Vulkan's order). Sets with none take
 * none, and a call whose sets have none takes a count of 0. Carrottus GPU
 * reads the offsets during the call and keeps nothing of the array.
 *
 * Vulkan: vkCmdBindDescriptorSets with the offsets. D3D12: the tables as
 * without offsets, and SetGraphicsRootConstantBufferView for each dynamic
 * binding. Metal: the argument buffers as without offsets, and the
 * pipeline's offsets, all of its sets' kept on the command list, by
 * setVertexBytes: and setFragmentBytes: (setMeshBytes: for a mesh
 * pipeline) at buffer index 25, to every stage the pipeline has.
 *
 * A refusal records nothing; the checks run in the order of the results below.
 *
 * @param[in] cmd                  Command list being recorded.
 * @param[in] pipeline             Graphics pipeline whose layout defines the
 *                                 set slots.
 * @param[in] first_set            Set index of the first element of `sets`.
 * @param[in] sets                 Descriptor sets to bind, `set_count` of
 *                                 them, none NULL.
 * @param[in] set_count            1 to CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS
 *                                 minus `first_set`.
 * @param[in] dynamic_offsets      The offsets, in bytes, each a multiple of
 *                                 CRGPU_ADAPTER_PROPERTIES::uniform_buffer_offset_alignment.
 *                                 Borrowed for the call. NULL only with a
 *                                 count of 0.
 * @param[in] dynamic_offset_count The number of dynamic bindings `sets`
 *                                 have together.
 *
 * @retval CR_SUCCESS The sets were bound.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in a Debug
 *         build, destroyed).
 * @retval CR_RESULT_GPU_INVALID_GRAPHICS_PIPELINE `pipeline` is NULL (or
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_DESCRIPTOR_SET `sets` is NULL; or, checked
 *         after the next two results, an element of `sets` is NULL (or
 *         destroyed).
 * @retval CR_RESULT_ZERO_SIZE `set_count` is 0.
 * @retval CR_RESULT_GPU_TOO_MANY_DESCRIPTOR_SET_LAYOUTS `first_set` plus
 *         `set_count` is above CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS.
 * @retval CR_RESULT_GPU_DYNAMIC_OFFSET_COUNT `dynamic_offset_count` is not
 *         the number of dynamic bindings `sets` have, or `dynamic_offsets`
 *         is NULL and the count above 0.
 * @retval CR_RESULT_GPU_DYNAMIC_OFFSET_ALIGNMENT An offset is not a multiple
 *         of `uniform_buffer_offset_alignment`. The offsets are checked in
 *         order, each for this and the next.
 * @retval CR_RESULT_GPU_DYNAMIC_OFFSET_RANGE A binding's base offset plus
 *         its range plus its offset runs past its buffer's end, or the
 *         binding has not been written.
 */
CR_RESULT crgpu_command_list_bind_graphics_descriptor_sets_dynamic(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t first_set,
    const crgpu_descriptor_set *sets,
    uint32_t set_count,
    const uint32_t *dynamic_offsets,
    uint32_t dynamic_offset_count);

/**
 * @brief Compute-pipeline variant of
 * crgpu_command_list_bind_graphics_descriptor_sets_dynamic(), for
 * subsequent dispatches (card A3). Since 0.7.0.
 *
 * The same offsets, order and checks, `pipeline` refused with
 * CR_RESULT_GPU_INVALID_COMPUTE_PIPELINE. D3D12:
 * SetComputeRootConstantBufferView. Metal: setBytes: on the compute
 * encoder at buffer index 25.
 *
 * @param[in] cmd                  Command list being recorded.
 * @param[in] pipeline             Compute pipeline whose layout defines the
 *                                 set slots.
 * @param[in] first_set            Set index of the first element of `sets`.
 * @param[in] sets                 Descriptor sets to bind.
 * @param[in] set_count            Number of elements in `sets`.
 * @param[in] dynamic_offsets      The offsets, as for graphics.
 * @param[in] dynamic_offset_count The number of dynamic bindings `sets`
 *                                 have together.
 *
 * @return The results of crgpu_command_list_bind_graphics_descriptor_sets_dynamic(),
 *         in its order.
 */
CR_RESULT crgpu_command_list_bind_compute_descriptor_sets_dynamic(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t first_set,
    const crgpu_descriptor_set *sets,
    uint32_t set_count,
    const uint32_t *dynamic_offsets,
    uint32_t dynamic_offset_count);

// ============================================================================
//  Bindless / Descriptor Indexing
// ============================================================================

/**
 * @brief 1 when the backend compiled into this build implements bindless (Vulkan,
 * D3D12), 0 otherwise (Metal). It says nothing about any GPU: whether one has
 * bindless is CRGPU_FEATURE_BINDLESS in its adapter's supported_features,
 * and whether a device may use it is that bit in the device's features.
 *
 * Where a descriptor set has one schema per shader and is bound per draw,
 * bindless is one table per resource class, per device, that every pipeline
 * reads by a plain integer index.
 *
 * The classes are kept apart (sampled image, storage image, storage buffer)
 * and each has its own index space: Vulkan's descriptors are typed per
 * binding and cannot mix types in one array, so a single shared index space
 * could not be kept on every backend. Samplers are not part of it: a
 * crgpu_sampler is bound the ordinary way, through a descriptor set. Every
 * class uses a plain 0-based index.
 *
 * Maps to update-after-bind descriptor arrays (Vulkan 1.2 descriptor
 * indexing) and to descriptor tables under resource binding tier 3 (D3D12).
 * D3D12 uses large descriptor tables, one per class, and not Shader Model
 * 6.6's `ResourceDescriptorHeap[]`: its backend cross-compiles the same SPIR-V
 * the Vulkan backend runs, through SPIRV-Cross, which emits a table for a
 * GLSL runtime-sized binding array. The Metal counterpart, Argument Buffers
 * Tier 2 with `MTLResourceID`, is not implemented: it needs an
 * `MTLHeap`-backed resource allocator Carrottus GPU does not have.
 *
 * Where the macro is 0 nothing in the section is declared, and calling one of
 * its functions is a compile error and not a silent no-op. Where it is 1, the
 * calls return CR_RESULT_GPU_EXT_BINDLESS_NOT_SUPPORTED on a device created
 * without CRGPU_FEATURE_BINDLESS. The table is made with the device, when
 * the feature is asked for, and takes the three counts of
 * CRGPU_BINDLESS_LIMITS out of the device's descriptor budget.
 */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API
#define CRGPU_EXT_BINDLESS 1
#else
#define CRGPU_EXT_BINDLESS 0
#endif

#if CRGPU_EXT_BINDLESS

/** An index that never names a registered bindless slot. */
#define CRGPU_BINDLESS_INVALID_INDEX 0xFFFFFFFFu

/**
 * @brief The size of the bindless table, chained onto
 * CRGPU_ADAPTER_PROPERTIES. All 0 when the adapter lacks
 * CRGPU_FEATURE_BINDLESS.
 */
typedef struct CRGPU_BINDLESS_LIMITS {
	/** `type` is CR_STRUCT_TYPE_GPU_BINDLESS_LIMITS; `next` is the rest of
	 * the adapter properties' chain. The caller sets the type; Carrottus GPU fills
	 * in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** Number of slots in the sampled image table. */
	uint32_t max_sampled_images;
	/** Number of slots in the storage image table. */
	uint32_t max_storage_images;
	/** Number of slots in the storage buffer table. */
	uint32_t max_storage_buffers;
} CRGPU_BINDLESS_LIMITS;

/**
 * @brief Returns the device's single global bindless descriptor set layout.
 *
 * Include this handle in crgpu_graphics_pipeline_desc::descriptor_set_layouts
 * (or crgpu_compute_pipeline_desc's) at whichever set index the shaders
 * declare the unbounded arrays at (binding 0 = sampled images, binding 1 =
 * storage images, binding 2 = storage buffers), then pass that same index as
 * `set_index` to crgpu_command_list_bind_graphics_bindless_resources().
 *
 * D3D12: the handle describes three large descriptor-table ranges (one per
 * resource class) rather than SM6.6 ResourceDescriptorHeap[] dynamic
 * resources; see CRGPU_EXT_BINDLESS for why.
 *
 * @warning Do not pass the returned handle to
 * crgpu_descriptor_set_layout_destroy(); the device owns it for its
 * lifetime.
 *
 * @param[in] device Device to get the layout from.
 *
 * @return The layout, or NULL if `device` is NULL or was created without
 *         CRGPU_FEATURE_BINDLESS.
 */
crgpu_descriptor_set_layout crgpu_device_get_bindless_descriptor_set_layout(crgpu_device device);

/**
 * @brief Registers a sampled-image view in the device's global bindless
 * table and returns a stable index for it.
 *
 * The index, and the underlying image and view, must stay valid until
 * crgpu_bindless_unregister_sampled_image() is called. Registration uses
 * update-after-bind writes, so it is safe to call between frames, or while
 * command lists referencing *other* indices are in flight; do not rewrite an
 * index that a submitted but not yet completed command list is reading.
 *
 * @param[in]  device    Device whose bindless table is written.
 * @param[in]  view      Image view to register.
 * @param[out] out_index Receives the index shaders use to reach the view.
 *
 * @retval CR_SUCCESS `out_index` was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_IMAGE_VIEW `view` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_index` is NULL.
 * @retval CR_RESULT_GPU_EXT_BINDLESS_NOT_SUPPORTED The device was created
 *         without CRGPU_FEATURE_BINDLESS.
 * @retval CR_RESULT_GPU_BINDLESS_OUT_OF_SLOTS Every slot of this resource
 *         class is registered.
 */
CR_RESULT crgpu_bindless_register_sampled_image(
    crgpu_device device,
    crgpu_image_view view,
    uint32_t *out_index);

/**
 * @brief Frees a registered sampled-image slot for reuse.
 *
 * @param[in] device Device whose bindless table is written.
 * @param[in] index  Index returned by
 *                   crgpu_bindless_register_sampled_image().
 */
void crgpu_bindless_unregister_sampled_image(
    crgpu_device device,
    uint32_t index);

/**
 * @brief Registers a storage-image view in the device's global bindless
 * table and returns a stable index for it.
 *
 * Same rules as crgpu_bindless_register_sampled_image().
 *
 * @param[in]  device    Device whose bindless table is written.
 * @param[in]  view      Image view to register.
 * @param[out] out_index Receives the index shaders use to reach the view.
 *
 * @retval CR_SUCCESS `out_index` was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_IMAGE_VIEW `view` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_index` is NULL.
 * @retval CR_RESULT_GPU_EXT_BINDLESS_NOT_SUPPORTED The device was created
 *         without CRGPU_FEATURE_BINDLESS.
 * @retval CR_RESULT_GPU_BINDLESS_OUT_OF_SLOTS Every slot of this resource
 *         class is registered.
 */
CR_RESULT crgpu_bindless_register_storage_image(
    crgpu_device device,
    crgpu_image_view view,
    uint32_t *out_index);

/**
 * @brief Frees a registered storage-image slot for reuse.
 *
 * @param[in] device Device whose bindless table is written.
 * @param[in] index  Index returned by
 *                   crgpu_bindless_register_storage_image().
 */
void crgpu_bindless_unregister_storage_image(
    crgpu_device device,
    uint32_t index);

/**
 * @brief Registers a storage-buffer view in the device's global bindless
 * table and returns a stable index for it.
 *
 * Same rules as crgpu_bindless_register_sampled_image().
 *
 * @param[in]  device    Device whose bindless table is written.
 * @param[in]  view      Buffer view to register.
 * @param[out] out_index Receives the index shaders use to reach the view.
 *
 * @retval CR_SUCCESS `out_index` was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_BUFFER_VIEW `view` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_index` is NULL.
 * @retval CR_RESULT_GPU_EXT_BINDLESS_NOT_SUPPORTED The device was created
 *         without CRGPU_FEATURE_BINDLESS.
 * @retval CR_RESULT_GPU_BINDLESS_OUT_OF_SLOTS Every slot of this resource
 *         class is registered.
 */
CR_RESULT crgpu_bindless_register_storage_buffer(
    crgpu_device device,
    crgpu_buffer_view view,
    uint32_t *out_index);

/**
 * @brief Frees a registered storage-buffer slot for reuse.
 *
 * @param[in] device Device whose bindless table is written.
 * @param[in] index  Index returned by
 *                   crgpu_bindless_register_storage_buffer().
 */
void crgpu_bindless_unregister_storage_buffer(
    crgpu_device device,
    uint32_t index);

/**
 * @brief Makes the device's global bindless resource tables visible to
 * subsequent draws on a command list.
 *
 * - Vulkan: vkCmdBindDescriptorSets against the global set at `set_index`.
 * - D3D12: ID3D12GraphicsCommandList::SetDescriptorHeaps with the device's
 *   global CBV/SRV/UAV heap; `set_index` is ignored.
 * - Metal: marks every currently-registered resource resident on this command
 *   buffer (useResource:usage:); `set_index` is ignored.
 *
 * Call once per command list before the first bindless-indexed draw.
 *
 * @param[in] cmd       Command list being recorded.
 * @param[in] pipeline  The bound graphics pipeline.
 * @param[in] set_index Slot in the pipeline's `descriptor_set_layouts` that
 *                      holds the handle from
 *                      crgpu_device_get_bindless_descriptor_set_layout().
 */
void crgpu_command_list_bind_graphics_bindless_resources(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t set_index);

/**
 * @brief Compute-pipeline variant of crgpu_command_list_bind_graphics_bindless_resources().
 *
 * @param[in] cmd       Command list being recorded.
 * @param[in] pipeline  The bound compute pipeline.
 * @param[in] set_index Slot in the pipeline's `descriptor_set_layouts` that
 *                      holds the handle from
 *                      crgpu_device_get_bindless_descriptor_set_layout().
 */
void crgpu_command_list_bind_compute_bindless_resources(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t set_index);

#endif // CRGPU_EXT_BINDLESS

/**
 * @brief How vertices are assembled into primitives.
 */
typedef uint32_t CRGPU_PRIMITIVE_TOPOLOGY;

enum {
	CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST  = 0, /**< Every three vertices are a triangle */
	CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP = 1, /**< Each vertex after the second makes a triangle with the two before it */
	CRGPU_PRIMITIVE_TOPOLOGY_LINE_LIST      = 2, /**< Every two vertices are a line */
	CRGPU_PRIMITIVE_TOPOLOGY_LINE_STRIP     = 3, /**< Each vertex after the first makes a line with the one before it */
	CRGPU_PRIMITIVE_TOPOLOGY_POINT_LIST     = 4, /**< Every vertex is a point */
	CRGPU_PRIMITIVE_TOPOLOGY_PATCH_LIST     = 5  /**< Tessellation patches of crgpu_graphics_pipeline_desc::patch_control_points vertices */
};

/**
 * @brief Which triangle faces are discarded before rasterization.
 */
typedef uint32_t CRGPU_CULL_MODE;

enum {
	CRGPU_CULL_MODE_NONE  = 0, /**< No face is discarded */
	CRGPU_CULL_MODE_FRONT = 1, /**< Front faces are discarded */
	CRGPU_CULL_MODE_BACK  = 2  /**< Back faces are discarded */
};


/**
 * @brief Capacity of crgpu_graphics_pipeline_desc::vertex_attributes.
 */
#define CRGPU_MAX_VERTEX_ATTRIBUTES 16

/**
 * @brief Capacity of crgpu_graphics_pipeline_desc::vertex_bindings.
 */
#define CRGPU_MAX_VERTEX_BINDINGS 8

/**
 * @brief Capacity of a pipeline descriptor's push_constant_ranges array.
 */
#define CRGPU_MAX_PUSH_CONSTANT_RANGES 4

/**
 * @brief Upper bound on simultaneous color attachments: in one rendering
 * pass, and in one pipeline's crgpu_graphics_pipeline_desc.
 */
#define CRGPU_MAX_COLOR_ATTACHMENTS 8

/**
 * @brief One vertex attribute: where it sits in a vertex and which shader
 * input it feeds.
 */
/* Frozen: an array element of crgpu_graphics_pipeline_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_vertex_attribute_desc {
	/**
	 * Which shader location slot this attribute binds to (layout(location =
	 * N)).
	 */
	uint32_t location;

	/** Which vertex buffer binding slot this attribute is sourced from. */
	uint32_t binding;

	/**
	 * The data layout and channel bit-depth of this attribute (e.g.,
	 * CRGPU_FORMAT_R32G32B32_FLOAT).
	 */
	CRGPU_FORMAT format;

	/** Byte offset of this attribute from the start of a single vertex element. */
	uint32_t offset;
} crgpu_vertex_attribute_desc;

/**
 * @brief One vertex buffer binding slot: its stride and whether it advances
 * per vertex or per instance.
 */
/* Frozen: an array element of crgpu_graphics_pipeline_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_vertex_binding_desc {
	/** The binding slot index this entry targets. */
	uint32_t binding;

	/**
	 * Byte distance between consecutive elements in the buffer (sizeof your
	 * vertex struct).
	 */
	uint32_t stride;

	/**
	 * When true, advances per-instance rather than per-vertex (instanced
	 * rendering).
	 */
	bool per_instance;
} crgpu_vertex_binding_desc;

/**
 * @brief A byte range of the push constant block and the shader stages that
 * read it.
 */
/* Frozen: an array element of the pipeline descs. It never changes; a new need gets a new type. */
typedef struct crgpu_push_constant_range_desc {
	/**
	 * Bitmask of shader stages that can read this push constant range.
	 * @see CRGPU_SHADER_STAGE
	 */
	CRGPU_SHADER_STAGE stage_flags;

	/** Byte offset within the push constant block. */
	uint32_t offset;

	/** Byte size of this push constant range. */
	uint32_t size;
} crgpu_push_constant_range_desc;

/**
 * @brief Factor a source or destination color or alpha is multiplied by when
 * blending.
 *
 * A *_COLOR factor in an alpha slot (src_alpha_blend_factor,
 * dst_alpha_blend_factor) is that colour's alpha, on every backend:
 * SRC_COLOR there is the source's alpha, as SRC_ALPHA is. A value that is
 * none of these is refused by crgpu_graphics_pipeline_create() with
 * CR_RESULT_GPU_INVALID_BLEND_FACTOR. Only appended to.
 */
typedef uint32_t CRGPU_BLEND_FACTOR;

enum {
	CRGPU_BLEND_FACTOR_ZERO                = 0, /**< 0 */
	CRGPU_BLEND_FACTOR_ONE                 = 1, /**< 1 */
	CRGPU_BLEND_FACTOR_SRC_ALPHA           = 2, /**< Source alpha */
	CRGPU_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA = 3, /**< 1 - source alpha */
	CRGPU_BLEND_FACTOR_DST_ALPHA           = 4, /**< Destination alpha */
	CRGPU_BLEND_FACTOR_ONE_MINUS_DST_ALPHA = 5, /**< 1 - destination alpha */
	CRGPU_BLEND_FACTOR_SRC_COLOR           = 6, /**< Source color, per channel */
	CRGPU_BLEND_FACTOR_ONE_MINUS_SRC_COLOR = 7, /**< 1 - source color, per channel */
	CRGPU_BLEND_FACTOR_DST_COLOR           = 8, /**< Destination color, per channel */
	CRGPU_BLEND_FACTOR_ONE_MINUS_DST_COLOR = 9, /**< 1 - destination color, per channel */
	/*
	 * The fragment shader's second output, source 1: the output at location
	 * 0 index 1 (SPIR-V `Location 0, Index 1`; HLSL SV_Target1; MSL
	 * `[[color(0), index(1)]]`), which the blender reads and no attachment
	 * receives. Named by a pipeline only on a device created with
	 * CRGPU_FEATURE_DUAL_SOURCE_BLEND, and only with one colour attachment.
	 * A pipeline naming one whose fragment shader writes no second output, or
	 * one not naming one whose shader writes a second output, is the caller's
	 * error, and what it blends is undefined. Vulkan:
	 * VK_BLEND_FACTOR_SRC1_COLOR and on. D3D12: D3D12_BLEND_SRC1_COLOR and on.
	 * Metal: MTLBlendFactorSource1Color and on. Since 0.4.0.
	 */
	CRGPU_BLEND_FACTOR_SRC1_COLOR           = 10, /**< Source 1's color, per channel */
	CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR = 11, /**< 1 - source 1's color, per channel */
	CRGPU_BLEND_FACTOR_SRC1_ALPHA           = 12, /**< Source 1's alpha */
	CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA = 13  /**< 1 - source 1's alpha */
};

/**
 * @brief How the weighted source and destination values are combined when
 * blending.
 */
typedef uint32_t CRGPU_BLEND_OP;

enum {
	CRGPU_BLEND_OP_ADD              = 0, /**< source + destination */
	CRGPU_BLEND_OP_SUBTRACT         = 1, /**< source - destination */
	CRGPU_BLEND_OP_REVERSE_SUBTRACT = 2, /**< destination - source */
	CRGPU_BLEND_OP_MIN              = 3, /**< The smaller of the two, factors ignored */
	CRGPU_BLEND_OP_MAX              = 4  /**< The larger of the two, factors ignored */
};

/**
 * @brief Per-attachment blend configuration.
 * Ignored entirely when blend_enable is false: a disabled attachment's
 * factors and ops are never refused and never reach the graphics API,
 * whatever they hold. On an enabled one each factor is a CRGPU_BLEND_FACTOR
 * and each op a CRGPU_BLEND_OP, or the pipeline is refused. An SRC1 factor
 * in any of its four factor fields, whatever its ops, makes the pipeline
 * dual-source (CRGPU_FEATURE_DUAL_SOURCE_BLEND).
 */
/* Frozen: an array element of crgpu_graphics_pipeline_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_blend_attachment_desc {
	/** When false the fragment's color replaces the attachment's. */
	bool blend_enable;

	/** What the fragment's RGB is multiplied by. */
	CRGPU_BLEND_FACTOR src_color_blend_factor;
	/** What the attachment's RGB is multiplied by. */
	CRGPU_BLEND_FACTOR dst_color_blend_factor;
	/** How the two weighted RGB values are combined. */
	CRGPU_BLEND_OP color_blend_op;

	/** What the fragment's alpha is multiplied by. */
	CRGPU_BLEND_FACTOR src_alpha_blend_factor;
	/** What the attachment's alpha is multiplied by. */
	CRGPU_BLEND_FACTOR dst_alpha_blend_factor;
	/** How the two weighted alpha values are combined. */
	CRGPU_BLEND_OP alpha_blend_op;
} crgpu_blend_attachment_desc;

/**
 * @brief Describes a shader module: one entry point, in the device's own
 * shader format.
 *
 * **Where a module's bindings are.** Carrottus GPU builds each pipeline's binding
 * layout from its descriptor set layouts and push constant ranges, never
 * from the module, so the module must put each resource where its backend
 * looks. For a binding @c b of set @c s (crgpu_descriptor_set_layout_binding::binding,
 * and the set's index in the pipeline desc's descriptor_set_layouts):
 *
 * - **Vulkan (SPIR-V):** DescriptorSet @c s, Binding @c b. The push
 *   constants are the module's push constant block.
 * - **D3D12 (DXIL):** register @c b of space @c s, of the class its
 *   descriptor type takes: a uniform buffer `b<b>` (a dynamic one too,
 *   as a root view); a sampled image `t<b>`;
 *   a storage buffer or storage image `u<b>` (never an SRV, even read
 *   only); a sampler `s<b>`; a combined image sampler both `t<b>` and
 *   `s<b>` (and, with CRGPU_EXT_RAY_QUERY, an acceleration structure
 *   `t<b>`). The push constants are a
 *   constant buffer at @c b0 of space CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS
 *   (4). A vertex input at location @c n has the semantic @c TEXCOORD<n>.
 * - **Metal (.metallib):** set @c s is an argument buffer (tier 1, members
 *   in binding order) at buffer index 26 + @c s, each binding at
 *   @c [[id(b)]], an array of @c n at @c b to @c b + @c n - 1, and a
 *   combined image sampler's sampler at @c [[id(1024 + b)]] (so no binding
 *   of such a set reaches 1024). The push constants are a constant buffer
 *   at buffer index 30. A pipeline's dynamic uniform buffers' offsets are
 *   a buffer of uint at buffer index 25, one a binding in set then binding
 *   order (card A3; cmake/cr_shaders.cmake's METAL_DYNAMIC_UNIFORMS). A
 *   vertex buffer binding @c v is at buffer index @c v, so vertex
 *   bindings stay below 25.
 *
 * A compiler writes the first two from per-resource bindings (in Slang,
 * `[[vk::binding(b, s)]]` with `register(<class><b>, space<s>)`); SPIR-V
 * cross-compiled with SPIRV-Cross under these remaps gives the third.
 *
 * **Every binding of a set.** A module that reads any binding of set @c s
 * declares every binding of set @c s's layout, each with the layout's
 * descriptor type and count, and no other binding in that set, whether or
 * not its entry point reads them. Metal needs it: a set's argument buffer
 * is written from the whole layout, and a module's argument buffer struct
 * is laid out from what the module declares, so a module that leaves one
 * out reads the wrong members. Vulkan and D3D12 don't need it, and their
 * backends don't check it; a module kept to it runs on all three. Metal's
 * backend checks it when a pipeline is created
 * (CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH).
 *
 * **Clip space** is +Y up on every backend: a vertex or mesh shader's
 * position (x, y) = (-1, +1) is the viewport's top left. The Vulkan backend
 * keeps it by viewport (crgpu_command_list_set_viewports()); no backend changes a
 * shader.
 *
 * **A vertex shader's vertex and instance index** (SV_VertexID and
 * SV_InstanceID) are defined only for draws whose first vertex (an indexed
 * draw's vertex offset too) and first instance are 0: Vulkan and Metal
 * count them from the buffers' start, D3D12 from the draw's first. Every
 * Vulkan device has what a module reading them needs (shaderDrawParameters).
 *
 * **Stages' outputs and inputs** are matched by location on Vulkan and
 * Metal and by register in order on D3D12: declare every output from
 * location 0 up to the last one read (the rule crgpu_graphics_pipeline_create()
 * already states).
 */
typedef struct crgpu_shader_module_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_SHADER_MODULE_DESC; `next` is NULL, or
	 * a crgpu_shader_module_task_desc for CRGPU_SHADER_STAGE_TASK (since
	 * 0.7.0). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The stage the entry point is for. */
	CRGPU_SHADER_STAGE stage;
	/** What #code is: the format the device takes
	 * (CRGPU_ADAPTER_PROPERTIES::shader_formats). */
	CRGPU_SHADER_FORMAT format;
	/** The module's bytes, 4-byte aligned. Borrowed for the call: the
	 * module keeps a copy. */
	const void *code;
	/** Bytes in #code, not 0; a multiple of 4 for SPIR-V and DXIL. */
	uint64_t code_size;
	/** The entry point's name, null-terminated: the module must have one
	 * of that name for #stage. Required. Copied. */
	const char *entry_point;
	/** The entry point's workgroup size (x, y, z), as the shader declares
	 * it: each 1 or more for CRGPU_SHADER_STAGE_COMPUTE, _MESH
	 * and _TASK, all 0 for every other stage; for _TASK, their product at
	 * most CRGPU_TASK_SHADING_LIMITS::max_task_workgroup_invocations. A size
	 * other than the shader's is undefined (Metal can't check it, so no
	 * backend does). */
	uint32_t workgroup_size[3];
	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
} crgpu_shader_module_desc;

/**
 * @brief A task module's payload, chained onto crgpu_shader_module_desc.
 * Required when the module's stage is CRGPU_SHADER_STAGE_TASK, refused
 * otherwise. Since 0.7.0.
 *
 * Maps to: MTLMeshRenderPipelineDescriptor::payloadMemoryLength (Metal), set
 * from it when a pipeline is made with the module. Vulkan and D3D12 read the
 * payload's size from the shader and use this only for the check below.
 */
typedef struct crgpu_shader_module_task_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_SHADER_MODULE_TASK_DESC; `next` is NULL.
	 * Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The bytes of the payload the task shader writes for its mesh
	 * workgroups, as the shader declares it: 0 (no payload) to
	 * CRGPU_TASK_SHADING_LIMITS::max_task_payload_size, a multiple of 4. A
	 * size other than the shader's is undefined (Metal can't check it, so
	 * no backend does, as for workgroup_size). */
	uint32_t payload_size;
} crgpu_shader_module_task_desc;

/**
 * @brief Creates a shader module from code in the device's own shader
 * format. Translates and compiles nothing.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"). `desc` and what it
 * points to are read until the call returns.
 *
 * @param[in]  device     Device to create the module on.
 * @param[in]  desc       The stage, format, code, entry point and workgroup
 *                        size.
 * @param[out] out_module Receives the module; untouched on failure.
 *
 * Checked in this order, on every backend:
 * @retval CR_SUCCESS The module was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_NULL_DESC `desc` is NULL. Or, checked after
 *         CR_RESULT_GPU_FEATURE_NOT_SUPPORTED below (since 0.7.0), a task
 *         stage with no crgpu_shader_module_task_desc chained.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_SHADER_MODULE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` holds a
 *         struct other than a crgpu_shader_module_task_desc, or one with a
 *         stage other than CRGPU_SHADER_STAGE_TASK (since 0.7.0).
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN two of it. Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_module` is NULL.
 * @retval CR_RESULT_GPU_INVALID_SHADER_STAGE `desc->stage` is not one
 *         known stage.
 * @retval CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED `desc->format`
 *         is not in the device's shader_formats (CRGPU_SHADER_FORMAT_NONE
 *         included).
 * @retval CR_RESULT_GPU_NULL_SHADER_CODE `desc->code` is NULL or
 *         `desc->code_size` is 0.
 * @retval CR_RESULT_GPU_INVALID_SHADER_CODE_ALIGNMENT
 *         `desc->code` is not 4-byte aligned, or `desc->code_size` is not a
 *         multiple of 4 for SPIR-V or DXIL.
 * @retval CR_RESULT_GPU_NULL_ENTRY_POINT `desc->entry_point` is
 *         NULL or empty.
 * @retval CR_RESULT_GPU_INVALID_WORKGROUP_SIZE a compute, mesh or
 *         task stage with a 0 in `desc->workgroup_size`, or another stage
 *         with anything but 0.
 * @retval CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED a mesh or task
 *         stage on a device created without CRGPU_FEATURE_MESH_SHADING (a
 *         task stage needs mesh shading first).
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED a task stage on a device
 *         created without CRGPU_FEATURE_TASK_SHADING. Since 0.7.0.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS its payload_size above
 *         CRGPU_TASK_SHADING_LIMITS::max_task_payload_size, or not a
 *         multiple of 4; or a task stage's workgroup_size whose product is
 *         above max_task_workgroup_invocations (worked out in 64 bits).
 *         Since 0.7.0.
 * @retval CR_RESULT_GPU_EXT_GEOMETRY_SHADER_NOT_SUPPORTED a geometry stage
 *         on a device created without CRGPU_FEATURE_GEOMETRY_SHADER.
 * @retval CR_RESULT_GPU_EXT_TESSELLATION_NOT_SUPPORTED a tessellation
 *         control or evaluation stage on a device created without
 *         CRGPU_FEATURE_TESSELLATION.
 * @retval CR_RESULT_GPU_INVALID_SHADER_CODE the code isn't the format
 *         (SPIR-V's magic word, a DXIL container's 'DXBC' and its PSV0 part, a
 *         library Metal refuses).
 * @retval CR_RESULT_GPU_SHADER_ENTRY_POINT_NOT_FOUND the module has
 *         no entry point named `desc->entry_point` for `desc->stage`.
 * @retval CR_RESULT_OUT_OF_MEMORY the copy or the module couldn't be
 *         allocated.
 * @return CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails
 *         otherwise.
 */
CR_RESULT crgpu_shader_module_create(
    crgpu_device device,
    const crgpu_shader_module_desc *desc,
    crgpu_shader_module *out_module);

/**
 * @brief Destroys a shader module.
 *
 * A pipeline made from the module keeps nothing of it: the module
 * may be destroyed once the pipelines that name it are made.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"), but no call using this
 * object: no pipeline create naming it.
 *
 * @param[in] shader_module Module to destroy.
 */
void crgpu_shader_module_destroy(crgpu_shader_module shader_module);

/**
 * @brief Complete configuration descriptor for creating a graphics shader
 * pipeline.
 *
 * Fill in the stage modules you need, leave optional ones NULL.
 * All arrays are inline and fixed-capacity; use the corresponding _count
 * field to indicate how many entries are valid.
 */
typedef struct crgpu_graphics_pipeline_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC; `next` is NULL
	 * or a chain of a crgpu_graphics_pipeline_stencil_desc, a
	 * crgpu_graphics_pipeline_multisample_desc and a
	 * crgpu_graphics_pipeline_color_write_desc, each at most once (since
	 * 0.7.0). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;

	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;

	// -----------------------------------------------------------------------
	// Shader stages
	// -----------------------------------------------------------------------

	/**
	 * Compiled vertex shader module. Required unless mesh_module is set —
	 * a pipeline is either vertex-fetch-based (vertex_module +
	 * vertex_attributes/vertex_bindings below) or mesh-shader-based
	 * (mesh_module, which supplies its own geometry with no vertex input
	 * state at all), never both. @see CRGPU_EXT_MESH_SHADING
	 */
	crgpu_shader_module vertex_module;

	/**
	 * Compiled mesh shader module. Mutually exclusive with vertex_module —
	 * set this instead to build a mesh-shader pipeline (no vertex input
	 * layout/input-assembly stage). Optional — leave NULL for a classic
	 * vertex-fetch pipeline. @see CRGPU_EXT_MESH_SHADING
	 */
	crgpu_shader_module mesh_module;

	/**
	 * Compiled task shader module (CRGPU_SHADER_STAGE_TASK), upstream of
	 * mesh_module, or NULL for a mesh pipeline with no task stage. With it,
	 * crgpu_command_list_dispatch_mesh() counts task workgroups, and each
	 * launches the mesh workgroups it chooses on the GPU. Needs
	 * mesh_module set and CRGPU_FEATURE_TASK_SHADING on the device.
	 * Maps to: VkPipelineShaderStageCreateInfo with VK_SHADER_STAGE_TASK_BIT_EXT
	 * (Vulkan), the AS subobject (D3D12), objectFunction and
	 * payloadMemoryLength from its crgpu_shader_module_task_desc (Metal).
	 */
	crgpu_shader_module task_module;

	/**
	 * Compiled fragment shader module, or NULL for a pipeline with no
	 * fragment stage, which writes depth and stencil only (a shadow map, a
	 * depth pre-pass). With NULL, on every backend:
	 * - #color_attachment_count is 0 (refused otherwise,
	 *   CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED), and the pass it
	 *   draws in has no colour attachments either (a pass's count and
	 *   formats are the pipeline's);
	 * - no chained crgpu_graphics_pipeline_multisample_desc has
	 *   alpha_to_coverage (refused, the same code);
	 * - the depth and stencil tests and writes run as with a fragment
	 *   stage, the depth being the rasterized position's (no shader can
	 *   change it);
	 * - #depth_format may be CRGPU_FORMAT_UNKNOWN: such a pipeline writes
	 *   nothing a pass keeps (its only effect is a vertex or mesh stage's
	 *   own storage writes, where the device allows them).
	 *
	 * Maps to: VkGraphicsPipelineCreateInfo::pStages without a
	 * VK_SHADER_STAGE_FRAGMENT_BIT stage (Vulkan);
	 * D3D12_GRAPHICS_PIPELINE_STATE_DESC::PS, or the mesh stream's PS
	 * subobject, left empty (D3D12); MTLRenderPipelineDescriptor's or
	 * MTLMeshRenderPipelineDescriptor's fragmentFunction nil (Metal). NULL
	 * since 0.7.0 (card S89); required before.
	 */
	crgpu_shader_module fragment_module;

	/** Compiled geometry shader module. Optional — leave NULL to skip. A
	 * device created without CRGPU_FEATURE_GEOMETRY_SHADER refuses one
	 * (CRGPU_EXT_GEOMETRY_SHADER). */
	crgpu_shader_module geometry_module;

	/**
	 * Compiled tessellation control shader module. Optional — leave NULL to
	 * skip.
	 */
	crgpu_shader_module tess_control_module;

	/**
	 * Compiled tessellation evaluation shader module. Optional — leave NULL to
	 * skip.
	 */
	crgpu_shader_module tess_eval_module;

	// -----------------------------------------------------------------------
	// Vertex input layout
	// -----------------------------------------------------------------------

	/**
	 * The vertex shader's inputs. Only the first #vertex_attribute_count are
	 * read. Unused by a mesh-shader pipeline.
	 */
	crgpu_vertex_attribute_desc vertex_attributes[CRGPU_MAX_VERTEX_ATTRIBUTES];
	/** Number of valid entries in #vertex_attributes. */
	uint32_t vertex_attribute_count;

	/**
	 * The vertex buffer slots the attributes read from. Only the first
	 * #vertex_binding_count are read. Unused by a mesh-shader pipeline.
	 */
	crgpu_vertex_binding_desc vertex_bindings[CRGPU_MAX_VERTEX_BINDINGS];
	/** Number of valid entries in #vertex_bindings. */
	uint32_t vertex_binding_count;

	// -----------------------------------------------------------------------
	// Input assembly
	// -----------------------------------------------------------------------

	/**
	 * How raw vertices are assembled into primitives before rasterization.
	 * @see CRGPU_PRIMITIVE_TOPOLOGY
	 */
	CRGPU_PRIMITIVE_TOPOLOGY primitive_topology;

	// -----------------------------------------------------------------------
	// Rasterizer
	// -----------------------------------------------------------------------

	/**
	 * Which triangle faces to discard before fragment shading.
	 * @see CRGPU_CULL_MODE
	 */
	CRGPU_CULL_MODE cull_mode;

	/**
	 * When true, triangles with counter-clockwise winding are treated as
	 * front-facing.
	 */
	bool front_face_ccw;

	/**
	 * When true, geometry is rasterized as wireframe lines instead of filled
	 * triangles.
	 */
	bool wireframe;

	/**
	 * Depth bias, added to each fragment's depth before the depth test and
	 * the depth write: what keeps a shadow map's surfaces from shadowing
	 * themselves. The bias is
	 *
	 *     depth_bias_constant * r + depth_bias_slope * m
	 *
	 * clamped to #depth_bias_clamp, where m is the triangle's greatest depth
	 * slope and r the smallest difference the depth format resolves. All
	 * three 0 is no bias. One rule holds on every backend: for a UNORM depth
	 * format r is 1 / 2^bits; for a float format each graphics API derives
	 * it from the triangle's exponent in its own way, so the same constant
	 * may move a float depth by a different amount per backend. What a
	 * bias does to line and point primitives differs between the APIs and
	 * is undefined here: bias triangles.
	 *
	 * An integer because D3D12's constant is one. Vulkan:
	 * `VkPipelineRasterizationStateCreateInfo::depthBias*`. D3D12:
	 * `D3D12_RASTERIZER_DESC::DepthBias`, `SlopeScaledDepthBias`,
	 * `DepthBiasClamp`. Metal: `setDepthBias:slopeScale:clamp:` on the
	 * encoder, set by crgpu_command_list_bind_graphics_pipeline().
	 */
	int32_t depth_bias_constant;
	/** The depth slope's factor in the bias. See #depth_bias_constant. */
	float depth_bias_slope;
	/**
	 * The largest bias, if positive, or the smallest, if negative; 0 for no
	 * clamp. Anything but 0 needs a device created with
	 * CRGPU_FEATURE_DEPTH_BIAS_CLAMP. See
	 * #depth_bias_constant.
	 */
	float depth_bias_clamp;

	// -----------------------------------------------------------------------
	// Depth / stencil
	// -----------------------------------------------------------------------

	/** Enable depth testing against the depth attachment. */
	bool depth_test_enable;

	/** Allow the depth test to write new values into the depth attachment. */
	bool depth_write_enable;

	/**
	 * The comparison function used when depth testing a fragment.
	 * @see CRGPU_COMPARE_OP
	 */
	CRGPU_COMPARE_OP depth_compare_op;

	/**
	 * Discards a fragment whose depth attachment value (already primed by
	 * an earlier draw, not this fragment's own depth) falls outside
	 * crgpu_command_list_set_depth_bounds' [min, max] range. Independent of
	 * depth_test_enable/depth_compare_op above — the two mechanisms compose
	 * (both run when both are enabled) rather than one replacing the other.
	 * The range is set by crgpu_command_list_set_depth_bounds after the pipeline
	 * is bound; only a draw with a pipeline created with this true is
	 * tested, on every backend. On a device
	 * created without CRGPU_FEATURE_DEPTH_BOUNDS_TEST (see
	 * CRGPU_EXT_DEPTH_BOUNDS_TEST) the pipeline behaves as if this is
	 * false.
	 */
	bool depth_bounds_test_enable;

	/*
	 * The stencil test has no field here: a
	 * crgpu_graphics_pipeline_stencil_desc chained onto #base turns it on
	 * and holds its state (since 0.7.0, card A5). Without one the pipeline
	 * neither tests nor writes stencil.
	 */

	// -----------------------------------------------------------------------
	// Blend state
	// -----------------------------------------------------------------------

	/**
	 * Blend configuration for each color attachment: entry i for
	 * #color_attachment_formats[i]. Only the first #color_attachment_count
	 * are read, and of those only the ones with blend_enable. Entries that
	 * differ from entry 0 need a device created with
	 * CRGPU_FEATURE_INDEPENDENT_BLEND. An entry naming an SRC1 factor needs a
	 * device created with CRGPU_FEATURE_DUAL_SOURCE_BLEND and a
	 * #color_attachment_count of 1: dual-source blending writes attachment 0
	 * alone, on every backend. An entry with blend_enable needs its format
	 * (#color_attachment_formats[i]) to have CRGPU_FORMAT_CAPABILITY_BLEND
	 * on the device's adapter (crgpu_adapter_get_format_capabilities()).
	 * @see crgpu_blend_attachment_desc
	 */
	crgpu_blend_attachment_desc blend_attachments[CRGPU_MAX_COLOR_ATTACHMENTS];

	// -----------------------------------------------------------------------
	// Attachment formats
	// -----------------------------------------------------------------------

	/**
	 * Pixel format of each color attachment the pipeline writes, in the
	 * order of the fragment shader's outputs (location i writes attachment
	 * i) and of crgpu_rendering_begin_desc::color_attachments in a pass
	 * that draws with it, which has the same count and formats. Only the
	 * first #color_attachment_count are read.
	 * @see CRGPU_FORMAT
	 */
	CRGPU_FORMAT color_attachment_formats[CRGPU_MAX_COLOR_ATTACHMENTS];
	/**
	 * Number of valid entries in #color_attachment_formats and
	 * #blend_attachments. 0 for a pipeline that writes depth only, and 0
	 * when #fragment_module is NULL. At most CRGPU_MAX_COLOR_ATTACHMENTS.
	 */
	uint32_t color_attachment_count;

	/**
	 * Pixel format of the depth attachment. Set to CRGPU_FORMAT_UNKNOWN for
	 * no depth.
	 * @see CRGPU_FORMAT
	 */
	CRGPU_FORMAT depth_format;

	// -----------------------------------------------------------------------
	// Pipeline layout
	// -----------------------------------------------------------------------

	/**
	 * Opaque crgpu_descriptor_set_layout handles, from
	 * crgpu_descriptor_set_layout_create() - declared as void* here
	 * rather than the proper typedef, but each backend casts entries back
	 * to its own internal descriptor-set-layout type, the same as every
	 * other opaque handle in this header. Not a raw native handle of any
	 * specific backend's API.
	 */
	void *descriptor_set_layouts[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS];
	/** Number of valid entries in #descriptor_set_layouts. */
	uint32_t descriptor_set_layout_count;

	/**
	 * The ranges of the push constant block the pipeline's stages read. Only
	 * the first #push_constant_range_count are read.
	 */
	crgpu_push_constant_range_desc push_constant_ranges[CRGPU_MAX_PUSH_CONSTANT_RANGES];
	/** Number of valid entries in #push_constant_ranges. */
	uint32_t push_constant_range_count;

	// -----------------------------------------------------------------------
	// Tessellation
	// -----------------------------------------------------------------------

	/**
	 * Number of control points per patch. Only used when both tess stages are
	 * present. Defaults to 3 when set to 0.
	 */
	uint32_t patch_control_points;
} crgpu_graphics_pipeline_desc;

/**
 * @brief What the stencil test does to a stencil value. Since 0.7.0
 * (card A5).
 *
 * D3D12_STENCIL_OP's numbering; Vulkan's VkStencilOp and Metal's
 * MTLStencilOperation are one less. 0 is no operation and is refused.
 */
typedef uint32_t CRGPU_STENCIL_OP;
enum {
	CRGPU_STENCIL_OP_KEEP                = 1, /**< Keep the value */
	CRGPU_STENCIL_OP_ZERO                = 2, /**< Write 0 */
	CRGPU_STENCIL_OP_REPLACE             = 3, /**< Write the reference (crgpu_command_list_set_stencil_reference()) */
	CRGPU_STENCIL_OP_INCREMENT_AND_CLAMP = 4, /**< Add 1, staying at 255 */
	CRGPU_STENCIL_OP_DECREMENT_AND_CLAMP = 5, /**< Subtract 1, staying at 0 */
	CRGPU_STENCIL_OP_INVERT              = 6, /**< Invert every bit */
	CRGPU_STENCIL_OP_INCREMENT_AND_WRAP  = 7, /**< Add 1, 255 wrapping to 0 */
	CRGPU_STENCIL_OP_DECREMENT_AND_WRAP  = 8  /**< Subtract 1, 0 wrapping to 255 */
};

/**
 * @brief The stencil test of one face: how it compares, and what it writes
 * in each outcome. Since 0.7.0 (card A5).
 *
 * The test compares the reference and the stored value, each ANDed with
 * crgpu_graphics_pipeline_stencil_desc::read_mask: it passes when
 * `reference compare_op stored`. What an operation writes is ANDed with
 * the write mask.
 */
/* Frozen: held by value in crgpu_graphics_pipeline_stencil_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_stencil_face_desc {
	/** Written when the stencil test fails. */
	CRGPU_STENCIL_OP fail_op;
	/** Written when the stencil test and the depth test both pass (or the
	 * stencil test passes and no depth test runs). */
	CRGPU_STENCIL_OP pass_op;
	/** Written when the stencil test passes and the depth test fails. */
	CRGPU_STENCIL_OP depth_fail_op;
	/** The stencil test's comparison. @see CRGPU_COMPARE_OP */
	CRGPU_COMPARE_OP compare_op;
} crgpu_stencil_face_desc;

/**
 * @brief Chained onto crgpu_graphics_pipeline_desc: the pipeline tests and
 * writes stencil (card A5). Since 0.7.0.
 *
 * Its presence turns the stencil test on; without it the pipeline neither
 * tests nor writes stencil. The pipeline's depth_format has a stencil
 * aspect (CRGPU_FORMAT_D24_UNORM_S8_UINT, CRGPU_FORMAT_D32_FLOAT_S8X24_UINT;
 * which one an adapter renders to is
 * CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT,
 * crgpu_adapter_get_format_capabilities()).
 *
 * The faces differ in their operations and comparison; the masks and the
 * reference are one for both, on every backend: D3D12 has one read mask,
 * one write mask and one reference for both faces (per-face masks only in
 * `D3D12_DEPTH_STENCIL_DESC2`, which not every D3D12 device takes), while
 * Vulkan and Metal have them per face and are given the same value for
 * each. The reference is set per draw by
 * crgpu_command_list_set_stencil_reference().
 *
 * A face is front or back by crgpu_graphics_pipeline_desc::front_face_ccw;
 * a culled face draws nothing and runs no test.
 *
 * Maps to: `VkPipelineDepthStencilStateCreateInfo::stencilTestEnable`,
 * `front` and `back` (`compareMask` and `writeMask` from the masks), with
 * `VK_DYNAMIC_STATE_STENCIL_REFERENCE` (Vulkan); `StencilEnable`,
 * `StencilReadMask`, `StencilWriteMask`, `FrontFace` and `BackFace` of the
 * pipeline's `D3D12_DEPTH_STENCIL_DESC1` (D3D12); the pipeline's
 * `MTLDepthStencilDescriptor` with a `frontFaceStencil` and
 * `backFaceStencil` (Metal).
 */
typedef struct crgpu_graphics_pipeline_stencil_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_STENCIL_DESC; `next`
	 * is the rest of crgpu_graphics_pipeline_desc's chain. Set by the
	 * caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The test for front faces (and for points and lines). */
	crgpu_stencil_face_desc front;
	/** The test for back faces. */
	crgpu_stencil_face_desc back;
	/** The bits the test compares, of the reference and the stored value,
	 * for both faces. */
	uint8_t read_mask;
	/** The bits an operation may write, for both faces. 0 writes nothing. */
	uint8_t write_mask;
} crgpu_graphics_pipeline_stencil_desc;

/**
 * @brief Chained onto crgpu_graphics_pipeline_desc: the pipeline draws with
 * more than one sample a pixel, and may turn alpha into coverage (card A4).
 * Since 0.7.0.
 *
 * Without it the pipeline draws with one sample a pixel and no alpha to
 * coverage, as before 0.7.0. These rules hold on every backend:
 *
 * - The pipeline's sample count is the count of every attachment of the
 *   pass it draws in (crgpu_image_multisample_desc; 1 for an image with
 *   none). A draw with a pipeline of another count draws something
 *   undefined: Carrottus GPU doesn't check it at the bind (a `void` call,
 *   with no message callback yet, card S2), and Vulkan's validation layer
 *   reports it.
 * - Each colour attachment format and the depth format
 *   (CRGPU_FORMAT_UNKNOWN aside) has the count's
 *   CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit on the device's adapter,
 *   for a count above 1.
 * - With crgpu_graphics_pipeline_multisample_desc::alpha_to_coverage, a fragment covers a share of its pixel's
 *   samples set by its first colour output's alpha (0 none, 1 all); which
 *   samples, and how a share between them rounds, is the device's.
 *
 * Maps to `VkPipelineMultisampleStateCreateInfo::rasterizationSamples` and
 * `alphaToCoverageEnable` (Vulkan); `D3D12_GRAPHICS_PIPELINE_STATE_DESC::SampleDesc`
 * (quality 0) and `BlendState.AlphaToCoverageEnable` (D3D12);
 * `MTLRenderPipelineDescriptor.rasterSampleCount` and
 * `alphaToCoverageEnabled` (Metal).
 */
typedef struct crgpu_graphics_pipeline_multisample_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_MULTISAMPLE_DESC;
	 * `next` is the rest of crgpu_graphics_pipeline_desc's chain. Set by
	 * the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Samples a pixel: 1, 2, 4 or 8. */
	uint32_t sample_count;
	/** Whether the first colour output's alpha sets the fragment's sample
	 * coverage. */
	bool alpha_to_coverage;
} crgpu_graphics_pipeline_multisample_desc;

/**
 * @brief Which channels of a colour attachment a pipeline writes. Since
 * 0.7.0 (card S89).
 *
 * A combination of CRGPU_COLOR_WRITE_* bits; 0 writes none. A bit for a
 * channel the attachment's format doesn't have is ignored, on every
 * backend. Bits other than the four below are refused
 * (CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK).
 *
 * Maps to: VkColorComponentFlags (Vulkan, the same bits);
 * D3D12_COLOR_WRITE_ENABLE (D3D12, the same bits); MTLColorWriteMask
 * (Metal, the bits reversed: the backend translates each).
 */
typedef uint32_t CRGPU_COLOR_WRITE_MASK;

enum {
	CRGPU_COLOR_WRITE_R   = 0x1, /**< Red. */
	CRGPU_COLOR_WRITE_G   = 0x2, /**< Green. */
	CRGPU_COLOR_WRITE_B   = 0x4, /**< Blue. */
	CRGPU_COLOR_WRITE_A   = 0x8, /**< Alpha. */
	CRGPU_COLOR_WRITE_ALL = 0xF  /**< All four; what a pipeline without a
	                              *   chained
	                              *   crgpu_graphics_pipeline_color_write_desc
	                              *   writes, as before 0.7.0. */
};

/**
 * @brief Chained onto crgpu_graphics_pipeline_desc: the channels each colour
 * attachment is written in. Since 0.7.0 (card S89).
 *
 * Without it every channel of every colour attachment is written, as before
 * 0.7.0. These rules hold on every backend:
 * - Entry i is for crgpu_graphics_pipeline_desc::color_attachment_formats[i];
 *   only the first color_attachment_count are read.
 * - Each is a combination of CRGPU_COLOR_WRITE_* bits, or refused.
 * - Two of the first color_attachment_count that differ need a device
 *   created with CRGPU_FEATURE_INDEPENDENT_BLEND, as differing blend
 *   attachments do.
 * - The mask applies whether blending is enabled or not: with blending, the
 *   blended value is written in the masked channels only.
 * - Chained onto a pipeline with no fragment stage (and so no colour
 *   attachments) it is accepted and nothing of it is read.
 *
 * Maps to: VkPipelineColorBlendAttachmentState::colorWriteMask (Vulkan);
 * D3D12_RENDER_TARGET_BLEND_DESC::RenderTargetWriteMask (D3D12);
 * MTLRenderPipelineColorAttachmentDescriptor::writeMask, bits reversed
 * (Metal).
 */
typedef struct crgpu_graphics_pipeline_color_write_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_COLOR_WRITE_DESC;
	 * `next` is the rest of crgpu_graphics_pipeline_desc's chain. Set by
	 * the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The channels written in each colour attachment, entry i for
	 * attachment i. Each 0 to CRGPU_COLOR_WRITE_ALL. */
	CRGPU_COLOR_WRITE_MASK write_masks[CRGPU_MAX_COLOR_ATTACHMENTS];
} crgpu_graphics_pipeline_color_write_desc;

/**
 * @brief Creates a graphics pipeline.
 *
 * One rule links the stages on every backend, whatever the graphics API
 * underneath matches by: the fragment shader declares the inputs the vertex
 * (or mesh) shader outputs from location 0 up to the last one it reads, each
 * at the same location with the same type and interpolation, whether it
 * reads it or not. It may leave out only the outputs after that. Vulkan and
 * Metal match inputs to outputs by location, but D3D12 matches them by
 * hardware register, in order, so a fragment shader that skips a lower
 * location doesn't link there, and the pipeline fails with
 * CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"), other pipeline creates
 * naming the same modules and layouts included. `desc`, its chain and the
 * modules and layouts it names are read until the call returns, and none of
 * them is destroyed meanwhile. The pipeline needs none of its modules once
 * made (crgpu_shader_module_destroy()); a layout keeps its own rule
 * (crgpu_descriptor_set_layout_destroy()).
 *
 * @param[in]  device       Device to create the pipeline on.
 * @param[in]  desc         Pipeline configuration.
 * @param[out] out_pipeline Receives the new pipeline on success.
 *
 * @retval CR_SUCCESS The pipeline was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct in `desc->base.next`'s
 *         chain is none of crgpu_graphics_pipeline_stencil_desc,
 *         crgpu_graphics_pipeline_multisample_desc and
 *         crgpu_graphics_pipeline_color_write_desc (any struct at all
 *         before 0.7.0).
 * @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN The chain holds two of any.
 *         Since 0.7.0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_pipeline` is NULL.
 * @retval CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED
 *         Both `desc->vertex_module` and `desc->mesh_module` are NULL; or
 *         `desc->fragment_module` is NULL and `desc->color_attachment_count`
 *         is above 0. Or, checked after CR_RESULT_GPU_INVALID_SAMPLE_COUNT
 *         below, `desc->fragment_module` is NULL and a chained
 *         crgpu_graphics_pipeline_multisample_desc has alpha_to_coverage.
 *         Before 0.7.0 (card S89), any NULL `desc->fragment_module`.
 * @retval CR_RESULT_GPU_INVALID_SHADER_STAGE `desc->vertex_module` and
 *         `desc->mesh_module` are both set. Or, checked after
 *         CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED below (since 0.7.0),
 *         `desc->task_module` is set and `desc->mesh_module` isn't, or
 *         `desc->task_module`'s stage is not CRGPU_SHADER_STAGE_TASK.
 * @retval CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED `desc->mesh_module`
 *         is set and the device wasn't created with
 *         CRGPU_FEATURE_MESH_SHADING.
 * @retval CR_RESULT_GPU_TOO_MANY_COLOR_ATTACHMENTS
 *         `desc->color_attachment_count` is above
 *         CRGPU_MAX_COLOR_ATTACHMENTS; or, checked last of the blend
 *         checks (after CR_RESULT_GPU_FEATURE_NOT_SUPPORTED below), an
 *         enabled blend attachment names an SRC1 factor and
 *         `desc->color_attachment_count` is above 1 (since 0.4.0).
 * @retval CR_RESULT_GPU_INVALID_FORMAT A block-compressed (BC or ASTC)
 *         format in the first `desc->color_attachment_count`
 *         `desc->color_attachment_formats`, as `desc->depth_format`, or, with
 *         `desc->vertex_module` set, as the format of one of the first
 *         `desc->vertex_attribute_count` `desc->vertex_attributes`: no API
 *         renders to or fetches vertices from one. Checked in that order,
 *         before any backend translates a format. Since 0.4.0. Or, checked
 *         after every blend check below (the dual-source count included),
 *         the format of one of the first `desc->color_attachment_count`
 *         attachments with blend_enable lacks CRGPU_FORMAT_CAPABILITY_BLEND
 *         on the device's adapter, attachments in index order. Since 0.4.0.
 *         Or, since 0.7.0, a crgpu_graphics_pipeline_stencil_desc is
 *         chained and `desc->depth_format` has no stencil aspect
 *         (CRGPU_FORMAT_UNKNOWN included): checked after
 *         CR_RESULT_GPU_FEATURE_NOT_SUPPORTED below and before
 *         CR_RESULT_GPU_INVALID_STENCIL_OP.
 * @retval CR_RESULT_GPU_DEPTH_BIAS_CLAMP_NOT_SUPPORTED
 *         `desc->depth_bias_clamp` is not 0 and the device wasn't created
 *         with CRGPU_FEATURE_DEPTH_BIAS_CLAMP.
 * @retval CR_RESULT_GPU_INVALID_BLEND_FACTOR A factor of one of the first
 *         `desc->color_attachment_count` blend attachments with
 *         blend_enable is no CRGPU_BLEND_FACTOR. Attachments in index order,
 *         each one's fields in declaration order with its ops. Since 0.4.0.
 * @retval CR_RESULT_GPU_INVALID_BLEND_OP An op of such an attachment is no
 *         CRGPU_BLEND_OP. Since 0.4.0.
 * @retval CR_RESULT_GPU_INVALID_COLOR_WRITE_MASK A
 *         crgpu_graphics_pipeline_color_write_desc is chained and one of its
 *         first `desc->color_attachment_count` masks, in index order, holds
 *         a bit outside CRGPU_COLOR_WRITE_ALL. Since 0.7.0 (card S89).
 * @retval CR_RESULT_GPU_INDEPENDENT_BLEND_NOT_SUPPORTED Two of the first
 *         `desc->color_attachment_count` blend attachments differ, or two of
 *         a chained crgpu_graphics_pipeline_color_write_desc's first
 *         `desc->color_attachment_count` masks differ (since 0.7.0, card
 *         S89), and the device wasn't created with
 *         CRGPU_FEATURE_INDEPENDENT_BLEND.
 * @retval CR_RESULT_GPU_FEATURE_NOT_SUPPORTED Such an attachment names an
 *         SRC1 factor and the device wasn't created with
 *         CRGPU_FEATURE_DUAL_SOURCE_BLEND. Since 0.4.0. Or, checked right
 *         after `desc->task_module`'s stage (CR_RESULT_GPU_INVALID_SHADER_STAGE
 *         above), `desc->task_module` is set and the device wasn't created
 *         with CRGPU_FEATURE_TASK_SHADING (unreachable through a module made
 *         on the same device, which was refused; kept for a module of
 *         another device, which is already undefined). Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_STENCIL_OP An operation of the stencil
 *         state is no CRGPU_STENCIL_OP: the front face's then the back's,
 *         each in fail_op, pass_op, depth_fail_op order, its compare_op
 *         checked after its operations. Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_COMPARE_OP A face's compare_op is no
 *         CRGPU_COMPARE_OP, in the order above. Since 0.7.0.
 * @retval CR_RESULT_GPU_INVALID_SAMPLE_COUNT A
 *         crgpu_graphics_pipeline_multisample_desc is chained and its
 *         `sample_count` is not 1, 2, 4 or 8. Checked after the stencil
 *         state, and before its alpha_to_coverage with no fragment stage
 *         (CR_RESULT_GPU_VERTEX_AND_FRAGMENT_SHADER_REQUIRED, above). Since
 *         0.7.0 (card A4).
 * @retval CR_RESULT_GPU_SAMPLE_COUNT_NOT_SUPPORTED Its `sample_count` is
 *         above 1 and one of the first `desc->color_attachment_count`
 *         colour attachment formats, in index order, then
 *         `desc->depth_format` (unless CRGPU_FORMAT_UNKNOWN), lacks the
 *         count's CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_* bit on the
 *         device's adapter. Since 0.7.0 (card A4).
 * @retval CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS The first
 *         `desc->descriptor_set_layout_count` layouts have more
 *         CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC bindings together
 *         than CRGPU_ADAPTER_PROPERTIES::max_dynamic_uniform_buffers.
 *         Since 0.7.0 (card A3).
 * @retval CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH On Metal, a module's
 *         argument buffer for a set it reads isn't that set's layout
 *         (crgpu_shader_module_desc, "Every binding of a set"): a binding
 *         of the layout left out, one it doesn't hold, or one of another
 *         type or count. Checked for each stage's module and each of its
 *         sets. Not returned by Vulkan or D3D12.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_graphics_pipeline_destroy()
 */
CR_RESULT crgpu_graphics_pipeline_create(
    crgpu_device device,
    const crgpu_graphics_pipeline_desc *desc,
    crgpu_graphics_pipeline *out_pipeline);

/**
 * @brief Destroys a graphics pipeline.
 *
 * @warning Command lists that bind the pipeline must have finished executing.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"), but no call using this
 * object.
 *
 * @param[in] pipeline Pipeline to destroy.
 */
void crgpu_graphics_pipeline_destroy(crgpu_graphics_pipeline pipeline);

/**
 * @brief Binds a graphics pipeline for subsequent draws.
 *
 * Call inside a rendering pass, after crgpu_command_list_begin_rendering(),
 * or on a bundle. Outside a pass on any other list it records nothing, on
 * every backend. What a draw reads is stated once, on
 * crgpu_command_list_draw(); this bind ends any compute pipeline's binding
 * (graphics and compute share one pipeline slot on some backends).
 *
 * @param[in] cmd      Command list being recorded.
 * @param[in] pipeline Graphics pipeline to bind.
 */
void crgpu_command_list_bind_graphics_pipeline(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline);

/**
 * @brief Pushes constant data to the shader stages declared in the pipeline
 * layout.
 *
 * Stage flags are derived from the pipeline's push constant ranges: any range
 * that overlaps [offset, offset+size) contributes its stages.
 *
 * Graphics and compute pipelines do not have a push constant block each:
 * after crgpu_command_list_push_compute_constants(), what a draw reads from the
 * block is undefined until it is pushed again with this call.
 *
 * @param[in] cmd      Command list being recorded.
 * @param[in] pipeline The bound pipeline, used to look up the layout.
 * @param[in] offset   Byte offset within the push constant block.
 * @param[in] size     Number of bytes to update. Must be a non-zero multiple
 *                     of 4.
 * @param[in] data     Pointer to `size` bytes of data to push.
 *
 * @see crgpu_command_list_push_compute_constants()
 */
void crgpu_command_list_push_graphics_constants(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t offset,
    uint32_t size,
    const void *data);

/**
 * @brief Defines the normalized window transformation dimensions for rendering
 * output coordinates.
 *
 * Maps normalized device coordinates (NDC) ranging [-1, 1] horizontally and
 * vertically directly into a target render target screen pixel domain.
 *
 * Clip space is the same on every backend: NDC +1 in Y is the viewport's top
 * edge and -1 its bottom (+Y points up, as D3D12 and Metal have it), and
 * depth runs 0 to 1. The Vulkan backend keeps it by viewport
 * (crgpu_command_list_set_viewports()), so the same shader and the same vertices
 * give the same picture, the same way up, on all three; no backend changes
 * a shader.
 */
/* Frozen: a value. It never changes; a new need gets a new type. */
typedef struct CRGPU_VIEWPORT {
	/** X-coordinate of the upper-left corner of the viewport region in pixels. */
	float x;

	/** Y-coordinate of the upper-left corner of the viewport region in pixels. */
	float y;

	/** Total width of the targeted viewport frame in pixels. */
	float width;

	/** Total height of the targeted viewport frame in pixels. */
	float height;

	/**
	 * Minimum depth boundary slice. Usually maps to `0.0f` (near clipping
	 * plane).
	 */
	float minDepth;

	/**
	 * Maximum depth boundary slice. Usually maps to `1.0f` (far clipping
	 * plane).
	 */
	float maxDepth;
} CRGPU_VIEWPORT;

/**
 * @brief Sets viewports for the draws that follow it in the same rendering
 * pass.
 *
 * A viewport's (x, y) is its top-left corner in framebuffer coordinates,
 * which run right and down from the target's top left, on every backend;
 * clip space's +Y is toward the viewport's top (crgpu_shader_module_desc).
 * The Vulkan backend gives Vulkan y + height and -height to keep that.
 *
 * One rule holds on every backend, whatever the graphics API underneath
 * keeps from one pass to the next. A rendering pass starts with no viewport
 * and no scissor rectangle. A draw reads the viewport last set by this call
 * and the scissor rectangle last set by
 * crgpu_command_list_set_scissor_rects(), each at index 0, since its pass
 * began: since the later of the crgpu_command_list_begin_rendering() that
 * began the pass and the last crgpu_command_list_execute_bundle() in it
 * before that draw. A draw with either not set since then is undefined, not
 * only in what it draws; nothing set in an earlier pass, or outside a pass,
 * is carried into this one. So set both after
 * crgpu_command_list_begin_rendering() and before the pass's first draw, and
 * again after each crgpu_command_list_execute_bundle(). A pipeline bind
 * leaves both as set. A set outside a pass is allowed, and no draw may rely
 * on it.
 *
 * "A draw" here is each of crgpu_command_list_draw(),
 * crgpu_command_list_draw_indexed(), crgpu_command_list_draw_instanced(),
 * crgpu_command_list_draw_indexed_instanced(),
 * crgpu_command_list_draw_indirect(),
 * crgpu_command_list_draw_indexed_indirect(),
 * crgpu_command_list_dispatch_mesh() (CRGPU_EXT_MESH_SHADING) and
 * crgpu_command_list_execute_bundle() (CRGPU_EXT_BUNDLES), whose bundle's
 * draws use the pair the direct list has set
 * (crgpu_bundle_inheritance_desc names the same).
 *
 * @param[in] cmd            Command list being recorded.
 * @param[in] first_viewport Index of the first viewport slot to set.
 * @param[in] viewport_count Number of elements in `viewports`.
 * @param[in] viewports      Array of viewports.
 */
void crgpu_command_list_set_viewports(
    crgpu_command_list cmd,
    uint32_t first_viewport,
    uint32_t viewport_count,
    const CRGPU_VIEWPORT *viewports);

/**
 * @brief Defines a dynamic screen space bounding box for rasterization
 * discarding.
 *
 * Pixels falling outside the scissor rectangle bounds are completely dropped
 * by the rasterizer, optimizing rendering execution for partial UI elements or
 * UI windows.
 */
/* Frozen: a value. It never changes; a new need gets a new type. */
typedef struct CRGPU_SCISSOR_RECT {
	/** Leftmost X coordinate of the scissor bounding box in pixels. */
	float x;

	/** Topmost Y coordinate of the scissor bounding box in pixels. */
	float y;

	/** Total horizontal layout width of the box in pixels. */
	float width;

	/** Total vertical layout height of the box in pixels. */
	float height;
} CRGPU_SCISSOR_RECT;

/**
 * @brief Sets scissor rectangles for the draws that follow it in the same
 * rendering pass.
 *
 * A draw with no scissor rectangle set at index 0 since its pass began is
 * undefined (the rule on crgpu_command_list_set_viewports()).
 *
 * @param[in] cmd                Command list being recorded.
 * @param[in] first_scissor_rect Index of the first scissor slot to set.
 * @param[in] scissor_rect_count Number of elements in `scissor_rects`.
 * @param[in] scissor_rects      Array of scissor rectangles.
 */
void crgpu_command_list_set_scissor_rects(
    crgpu_command_list cmd,
    uint32_t first_scissor_rect,
    uint32_t scissor_rect_count,
    const CRGPU_SCISSOR_RECT *scissor_rects);

/**
 * @brief One vertex buffer slot's binding: a range of a buffer.
 *
 * Its stride is the bound graphics pipeline's for that slot
 * (crgpu_vertex_binding_desc::stride).
 */
/* Frozen: an array element of crgpu_command_list_set_vertex_buffers(). It never changes; a new need gets a new type. */
typedef struct crgpu_vertex_buffer_binding {
	/** The buffer, created with CRGPU_BUFFER_USAGE_VERTEX. Not NULL. */
	crgpu_buffer buffer;
	/** Byte offset of the slot's first vertex in `buffer`. No alignment
	 * beyond each attribute's own. */
	uint64_t offset;
	/** Bytes from `offset` the slot may read. Not 0; `offset + size` at
	 * most the buffer's size. */
	uint64_t size;
} crgpu_vertex_buffer_binding;

/**
 * @brief Binds ranges of buffers to consecutive vertex buffer slots.
 *
 * The bindings stay bound for later draws in the list until replaced,
 * across pipeline binds. Each slot's stride is that of the graphics
 * pipeline bound when a draw is recorded, so the order of this call and the
 * pipeline's bind doesn't matter, on every backend.
 *
 * Nothing is recorded when: `cmd` is NULL; `bindings` is NULL or
 * `binding_count` is 0; `start_slot + binding_count` is past
 * CRGPU_MAX_VERTEX_BINDINGS, the vertex buffer slots every device has; a
 * binding's buffer is NULL, wasn't created with CRGPU_BUFFER_USAGE_VERTEX,
 * or has `size` 0 or `offset + size` past its end.
 *
 * @param[in] cmd           Command list being recorded.
 * @param[in] start_slot    First vertex buffer slot to set.
 * @param[in] binding_count Number of elements in `bindings`.
 * @param[in] bindings      One binding per slot from `start_slot`.
 */
void crgpu_command_list_set_vertex_buffers(
    crgpu_command_list cmd,
    uint32_t start_slot,
    uint32_t binding_count,
    const crgpu_vertex_buffer_binding *bindings);

/**
 * @brief Binds the index buffer indexed draws read: a range of a buffer and
 * the indices' width.
 *
 * Stays bound for later indexed draws in the list, across passes, until
 * replaced, or until crgpu_command_list_begin(), _begin_bundle() or
 * _execute_bundle(); an indexed draw with none bound by that rule is
 * refused (crgpu_command_list_draw()). Indexed draws (direct and indirect)
 * read their first index relative to `offset`. A call that records nothing
 * leaves what was bound before it.
 *
 * Nothing is recorded when: `cmd` or `buffer` is NULL; `buffer` wasn't
 * created with CRGPU_BUFFER_USAGE_INDEX; `format` is not
 * CRGPU_FORMAT_R16_UINT or CRGPU_FORMAT_R32_UINT; `offset` is not a
 * multiple of the index size (2 or 4); `size` is 0 or `offset + size` is
 * past the buffer's end.
 *
 * @param[in] cmd    Command list being recorded.
 * @param[in] buffer Buffer holding the indices.
 * @param[in] offset Byte offset of the first index.
 * @param[in] size   Bytes from `offset` indexed draws may read. Not 0.
 * @param[in] format CRGPU_FORMAT_R16_UINT or CRGPU_FORMAT_R32_UINT.
 */
void crgpu_command_list_set_index_buffer(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    CRGPU_FORMAT format);

/**
 * @brief Records a non-indexed, non-instanced draw.
 *
 * What every draw reads, on every backend, whatever the graphics API
 * underneath keeps:
 * - the graphics pipeline bound since the pass began (or since the
 *   bundle's begin), not ended by crgpu_command_list_execute_bundle() or a
 *   compute bind;
 * - for an indexed draw, the index buffer bound since
 *   crgpu_command_list_begin() (or the bundle's begin, or the last
 *   crgpu_command_list_execute_bundle());
 * - the viewport and scissor rectangle set at index 0 since its pass began
 *   (crgpu_command_list_set_viewports());
 * - the descriptor sets, push constants and vertex buffers bound since
 *   the pipeline.
 * The first two are checked; a draw without them records nothing and
 * returns its code. Without the others what the draw does is undefined.
 * A count of 0 records nothing and returns CR_SUCCESS, after every check.
 *
 * "A draw" here is each of crgpu_command_list_draw(), _draw_indexed(),
 * _draw_instanced(), _draw_indexed_instanced(), _draw_indirect() and
 * _draw_indexed_indirect(); crgpu_command_list_dispatch_mesh() reads the
 * graphics pipeline by the same rule.
 *
 * Maps to: vkCmdDraw (Vulkan); DrawInstanced with one instance (D3D12);
 * drawPrimitives:vertexStart:vertexCount: (Metal).
 *
 * @param[in] cmd                   Command list being recorded: of a DIRECT
 *                                  allocator inside a rendering pass, or a
 *                                  BUNDLE allocator.
 * @param[in] vertex_count          Number of vertices to draw.
 * @param[in] start_vertex_location Index of the first vertex.
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS The draw was recorded, or a count is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         COMPUTE allocator.
 * @retval CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING `cmd` is of a DIRECT
 *         allocator and no rendering pass is open on it.
 * @retval CR_RESULT_GPU_NO_GRAPHICS_PIPELINE No graphics pipeline is bound
 *         by the rule above.
 * @retval CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND The bound pipeline is a mesh
 *         pipeline (crgpu_graphics_pipeline_desc::mesh_module).
 */
CR_RESULT crgpu_command_list_draw(
    crgpu_command_list cmd,
    uint32_t vertex_count,
    uint32_t start_vertex_location);

/**
 * @brief Records an indexed, non-instanced draw.
 *
 * The rule of crgpu_command_list_draw() holds. Maps to: vkCmdDrawIndexed
 * (Vulkan); DrawIndexedInstanced with one instance (D3D12);
 * drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:
 * instanceCount:baseVertex:baseInstance: (Metal).
 *
 * @param[in] cmd                  Command list being recorded, as for
 *                                 crgpu_command_list_draw().
 * @param[in] index_count          Number of indices to read from the bound
 *                                 index buffer.
 * @param[in] start_index_location Index of the first index to read.
 * @param[in] base_vertex_location Value added to each index before it selects
 *                                 a vertex.
 *
 * @return As crgpu_command_list_draw(), then:
 * @retval CR_RESULT_GPU_NO_INDEX_BUFFER No index buffer is bound by the
 *         rule.
 */
CR_RESULT crgpu_command_list_draw_indexed(
    crgpu_command_list cmd,
    uint32_t index_count,
    uint32_t start_index_location,
    int32_t base_vertex_location);

/**
 * @brief Records a non-indexed, instanced draw.
 *
 * The rule and results of crgpu_command_list_draw(); a 0 `instance_count`
 * records nothing too.
 *
 * @param[in] cmd                       Command list being recorded, as for
 *                                      crgpu_command_list_draw().
 * @param[in] vertex_count_per_instance Number of vertices to draw per
 *                                      instance.
 * @param[in] instance_count            Number of instances to draw.
 * @param[in] start_vertex_location     Index of the first vertex.
 * @param[in] start_instance_location   Value added to each instance index
 *                                      before per-instance data is read.
 *
 * @return As crgpu_command_list_draw().
 */
CR_RESULT crgpu_command_list_draw_instanced(
    crgpu_command_list cmd,
    uint32_t vertex_count_per_instance,
    uint32_t instance_count,
    uint32_t start_vertex_location,
    uint32_t start_instance_location);

/**
 * @brief Records an indexed, instanced draw.
 *
 * The rule and results of crgpu_command_list_draw_indexed(); a 0
 * `instance_count` records nothing too.
 *
 * @param[in] cmd                      Command list being recorded, as for
 *                                     crgpu_command_list_draw().
 * @param[in] index_count_per_instance Number of indices to read per instance.
 * @param[in] instance_count           Number of instances to draw.
 * @param[in] start_index_location     Index of the first index to read.
 * @param[in] base_vertex_location     Value added to each index before it
 *                                     selects a vertex.
 * @param[in] start_instance_location  Value added to each instance index
 *                                     before per-instance data is read.
 *
 * @return As crgpu_command_list_draw_indexed().
 */
CR_RESULT crgpu_command_list_draw_indexed_instanced(
    crgpu_command_list cmd,
    uint32_t index_count_per_instance,
    uint32_t instance_count,
    uint32_t start_index_location,
    int32_t base_vertex_location,
    uint32_t start_instance_location);

/**
 * @brief Per-draw argument layout consumed by crgpu_command_list_draw_indirect.
 *
 * Bit-for-bit identical to VkDrawIndirectCommand / D3D12_DRAW_ARGUMENTS /
 * MTLDrawPrimitivesIndirectArguments — a buffer of these can be written
 * directly by a compute shader and consumed by any of the three backends
 * with no repacking.
 */
/* Frozen: read by the GPU, so its layout is the GPU's. It never changes; a new need gets a new type. */
typedef struct crgpu_draw_indirect_args {
	/** Number of vertices to draw. */
	uint32_t vertex_count;
	/** Number of instances to draw. */
	uint32_t instance_count;
	/** Index of the first vertex. */
	uint32_t first_vertex;
	/** Index of the first instance. 0 unless the device was created with
	 * CRGPU_FEATURE_DRAW_INDIRECT_FIRST_INSTANCE. */
	uint32_t first_instance;
} crgpu_draw_indirect_args;

/**
 * @brief Per-draw argument layout consumed by
 * crgpu_command_list_draw_indexed_indirect.
 *
 * Bit-for-bit identical to VkDrawIndexedIndirectCommand /
 * D3D12_DRAW_INDEXED_ARGUMENTS / MTLDrawIndexedPrimitivesIndirectArguments.
 */
/* Frozen: read by the GPU, so its layout is the GPU's. It never changes; a new need gets a new type. */
typedef struct crgpu_draw_indexed_indirect_args {
	/** Number of indices to draw. */
	uint32_t index_count;
	/** Number of instances to draw. */
	uint32_t instance_count;
	/** Position of the first index in the index buffer. */
	uint32_t first_index;
	/** Added to each index before it selects a vertex. */
	int32_t base_vertex;
	/** Index of the first instance. 0 unless the device was created with
	 * CRGPU_FEATURE_DRAW_INDIRECT_FIRST_INSTANCE. */
	uint32_t first_instance;
} crgpu_draw_indexed_indirect_args;

/**
 * @brief Records `draw_count` non-indexed draws, each reading its arguments
 * from a consecutive crgpu_draw_indirect_args entry in a buffer.
 *
 * The rule of crgpu_command_list_draw() holds for what is bound. The
 * caller writes the entries before the draws run and moves the buffer to
 * CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT (crgpu_command_list_pipeline_barrier())
 * after a GPU write (a buffer of CRGPU_MEMORY_KIND_UPLOAD is readable so
 * from creation). The counts the GPU reads are the caller's to keep;
 * Carrottus GPU never reads, clamps or rewrites them. A `draw_count` of 0
 * records nothing and returns CR_SUCCESS, after every check.
 *
 * Maps to: vkCmdDrawIndirect (Vulkan); ExecuteIndirect with a draw
 * signature of `stride` (made with the device for the tight stride, on
 * first use for any other) (D3D12); drawPrimitives:indirectBuffer:
 * indirectBufferOffset: once per entry (Metal, which has no native
 * multi-draw from a buffer).
 *
 * @param[in] cmd        Command list being recorded: of a DIRECT allocator
 *                       inside a rendering pass, or a BUNDLE allocator.
 * @param[in] buffer     Buffer holding the entries, created with
 *                       CRGPU_BUFFER_USAGE_INDIRECT. Borrowed until the
 *                       list's submission has finished.
 * @param[in] offset     Byte offset of the first entry: a multiple of 4.
 * @param[in] draw_count Number of draws: at most 1 on a device created
 *                       without CRGPU_FEATURE_MULTI_DRAW_INDIRECT, else at
 *                       most CRGPU_ADAPTER_PROPERTIES::max_draw_indirect_count.
 * @param[in] stride     Byte stride between entries: a multiple of 4 and at
 *                       least sizeof(crgpu_draw_indirect_args), whatever
 *                       `draw_count` is. Pass that size for a tightly packed
 *                       buffer; a larger stride skips the caller's own data
 *                       between entries, on every backend.
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS The draws were recorded, or `draw_count` is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         COMPUTE allocator.
 * @retval CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING `cmd` is of a DIRECT
 *         allocator and no rendering pass is open on it.
 * @retval CR_RESULT_GPU_NO_GRAPHICS_PIPELINE As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `buffer` wasn't created with
 *         CRGPU_BUFFER_USAGE_INDIRECT.
 * @retval CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT `offset` is not a multiple
 *         of 4.
 * @retval CR_RESULT_GPU_INDIRECT_STRIDE `stride` is not a multiple of 4, or
 *         is less than sizeof(crgpu_draw_indirect_args).
 * @retval CR_RESULT_GPU_INDIRECT_DRAW_COUNT `draw_count` is above 1 on a
 *         device created without CRGPU_FEATURE_MULTI_DRAW_INDIRECT, or above
 *         max_draw_indirect_count.
 * @retval CR_RESULT_GPU_INDIRECT_RANGE `draw_count` is 1 or more and
 *         `offset` + `stride` x (`draw_count` - 1) +
 *         sizeof(crgpu_draw_indirect_args) is past the buffer's size
 *         (worked out with no wrap).
 * @return CR_RESULT_API_SPECIFIC_FAILURE or CR_RESULT_OUT_OF_MEMORY where
 *         D3D12 makes the signature for a stride other than the tight one
 *         and fails, after every check; nothing is recorded.
 */
CR_RESULT crgpu_command_list_draw_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride);

/**
 * @brief Indexed variant of crgpu_command_list_draw_indirect().
 *
 * Reads crgpu_draw_indexed_indirect_args entries and draws with the index
 * buffer bound by crgpu_command_list_set_index_buffer(), by
 * crgpu_command_list_draw()'s rule.
 *
 * @param[in] cmd        As crgpu_command_list_draw_indirect().
 * @param[in] buffer     Buffer holding the crgpu_draw_indexed_indirect_args
 *                       entries, as crgpu_command_list_draw_indirect().
 * @param[in] offset     As crgpu_command_list_draw_indirect().
 * @param[in] draw_count As crgpu_command_list_draw_indirect().
 * @param[in] stride     Byte stride between entries: a multiple of 4 and at
 *                       least sizeof(crgpu_draw_indexed_indirect_args)
 *                       (20 bytes), whatever `draw_count` is.
 *
 * @return As crgpu_command_list_draw_indirect(), with
 *         CR_RESULT_GPU_NO_INDEX_BUFFER after
 *         CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND, and the stride and range
 *         against sizeof(crgpu_draw_indexed_indirect_args).
 */
CR_RESULT crgpu_command_list_draw_indexed_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride);

/**
 * @brief Indirect draws whose number the GPU reads from a count buffer: 1
 * where the backend in this build implements them, Vulkan and D3D12. 0 on
 * Metal, which has no draw taking a count from a buffer. Says nothing about
 * a GPU: it pairs with CRGPU_FEATURE_DRAW_INDIRECT_COUNT, which a GPU of a
 * backend where the macro is 0 never has. Where it is 0 the calls below
 * aren't declared.
 */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API
#define CRGPU_EXT_DRAW_INDIRECT_COUNT 1
#else
#define CRGPU_EXT_DRAW_INDIRECT_COUNT 0
#endif

#if CRGPU_EXT_DRAW_INDIRECT_COUNT

/**
 * @brief Records up to `max_draw_count` non-indexed draws, each reading its
 * arguments from a consecutive crgpu_draw_indirect_args entry in `buffer`;
 * how many is the 32-bit unsigned count at `count_offset` in
 * `count_buffer`, read by the GPU when the draws run.
 *
 * The draws issued are the smaller of the count read and `max_draw_count`,
 * clamped by the GPU on every backend that has the call; a count of 0 draws
 * nothing. Carrottus GPU never reads, clamps or rewrites the count or the
 * entries: they are the caller's to write before the draws run. Everything
 * else is crgpu_command_list_draw_indirect()'s: the rule of
 * crgpu_command_list_draw() for what is bound, the entries' layout,
 * CRGPU_FEATURE_DRAW_INDIRECT_FIRST_INSTANCE for a first_instance other
 * than 0.
 *
 * Both buffers are in CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT when the draws
 * run: the caller moves them there after a GPU write
 * (crgpu_command_list_pipeline_barrier()); a buffer of
 * CRGPU_MEMORY_KIND_UPLOAD is readable so from creation. They may be the
 * same buffer, the count's 4 bytes beside the entries; the call doesn't
 * check that the count overlaps no entry (the caller's layout).
 *
 * A `max_draw_count` of 0 records nothing and returns CR_SUCCESS, after
 * every check.
 *
 * Maps to: vkCmdDrawIndirectCount (Vulkan); ExecuteIndirect with the draw
 * signature of `stride` (the one crgpu_command_list_draw_indirect() uses),
 * MaxCommandCount `max_draw_count`, and the count buffer and offset
 * (D3D12). Metal: not declared (CRGPU_EXT_DRAW_INDIRECT_COUNT is 0).
 *
 * Thread: the library's rule (a list is used by one caller at a time).
 *
 * @param[in] cmd            Command list being recorded: of a DIRECT
 *                           allocator inside a rendering pass, or a BUNDLE
 *                           allocator.
 * @param[in] buffer         Buffer holding the entries, created with
 *                           CRGPU_BUFFER_USAGE_INDIRECT. Borrowed until the
 *                           list's submission has finished.
 * @param[in] offset         Byte offset of the first entry: a multiple of 4.
 * @param[in] count_buffer   Buffer holding the count, a uint32_t, created
 *                           with CRGPU_BUFFER_USAGE_INDIRECT; may be
 *                           `buffer`. Borrowed until the list's submission
 *                           has finished.
 * @param[in] count_offset   Byte offset of the count: a multiple of 4, with
 *                           its 4 bytes within `count_buffer`'s size.
 * @param[in] max_draw_count The most draws issued, whatever the count:
 *                           0 to 1 on a device created without
 *                           CRGPU_FEATURE_MULTI_DRAW_INDIRECT, else 0 to
 *                           CRGPU_ADAPTER_PROPERTIES::max_draw_indirect_count.
 *                           The entries for all of them must be within
 *                           `buffer`, whatever the count turns out to be.
 * @param[in] stride         Byte stride between entries: a multiple of 4 and
 *                           at least sizeof(crgpu_draw_indirect_args),
 *                           whatever `max_draw_count` is.
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS The draws were recorded, or `max_draw_count` is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` or `count_buffer` is NULL
 *         (or, in Debug, destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         COMPUTE allocator.
 * @retval CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED The device
 *         was created without CRGPU_FEATURE_DRAW_INDIRECT_COUNT.
 * @retval CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING `cmd` is of a DIRECT
 *         allocator and no rendering pass is open on it.
 * @retval CR_RESULT_GPU_NO_GRAPHICS_PIPELINE As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `buffer` or `count_buffer`
 *         wasn't created with CRGPU_BUFFER_USAGE_INDIRECT.
 * @retval CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT `offset` or
 *         `count_offset` is not a multiple of 4.
 * @retval CR_RESULT_GPU_INDIRECT_STRIDE `stride` is not a multiple of 4, or
 *         is less than sizeof(crgpu_draw_indirect_args).
 * @retval CR_RESULT_GPU_INDIRECT_DRAW_COUNT `max_draw_count` is above 1 on
 *         a device created without CRGPU_FEATURE_MULTI_DRAW_INDIRECT, or
 *         above max_draw_indirect_count.
 * @retval CR_RESULT_GPU_INDIRECT_RANGE `max_draw_count` is 1 or more and
 *         `offset` + `stride` x (`max_draw_count` - 1) +
 *         sizeof(crgpu_draw_indirect_args) is past `buffer`'s size, or
 *         `count_offset` is past `count_buffer`'s size or fewer than 4 bytes
 *         of it follow (each worked out with no wrap).
 * @return CR_RESULT_API_SPECIFIC_FAILURE or CR_RESULT_OUT_OF_MEMORY where
 *         D3D12 makes the signature for a stride other than the tight one
 *         and fails, after every check; nothing is recorded.
 */
CR_RESULT crgpu_command_list_draw_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride);

/**
 * @brief Indexed variant of crgpu_command_list_draw_indirect_count(): reads
 * crgpu_draw_indexed_indirect_args entries and draws with the index buffer
 * bound by crgpu_command_list_set_index_buffer().
 *
 * Every rule of crgpu_command_list_draw_indirect_count() holds, the
 * entries' size being sizeof(crgpu_draw_indexed_indirect_args).
 *
 * Maps to: vkCmdDrawIndexedIndirectCount (Vulkan); ExecuteIndirect with the
 * indexed draw signature of `stride`, MaxCommandCount `max_draw_count` and
 * the count buffer (D3D12). Metal: not declared.
 *
 * Thread: the library's rule (a list is used by one caller at a time).
 *
 * @param[in] cmd            As crgpu_command_list_draw_indirect_count().
 * @param[in] buffer         Buffer holding crgpu_draw_indexed_indirect_args
 *                           entries, created with CRGPU_BUFFER_USAGE_INDIRECT.
 * @param[in] offset         Byte offset of the first entry: a multiple of 4.
 * @param[in] count_buffer   As crgpu_command_list_draw_indirect_count().
 * @param[in] count_offset   As crgpu_command_list_draw_indirect_count().
 * @param[in] max_draw_count As crgpu_command_list_draw_indirect_count().
 * @param[in] stride         Byte stride between entries: a multiple of 4 and
 *                           at least sizeof(crgpu_draw_indexed_indirect_args).
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS The draws were recorded, or `max_draw_count` is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` or `count_buffer` is NULL
 *         (or, in Debug, destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         COMPUTE allocator.
 * @retval CR_RESULT_GPU_EXT_DRAW_INDIRECT_COUNT_NOT_SUPPORTED The device
 *         was created without CRGPU_FEATURE_DRAW_INDIRECT_COUNT.
 * @retval CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING `cmd` is of a DIRECT
 *         allocator and no rendering pass is open on it.
 * @retval CR_RESULT_GPU_NO_GRAPHICS_PIPELINE As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND As crgpu_command_list_draw().
 * @retval CR_RESULT_GPU_NO_INDEX_BUFFER As
 *         crgpu_command_list_draw_indexed().
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `buffer` or `count_buffer`
 *         wasn't created with CRGPU_BUFFER_USAGE_INDIRECT.
 * @retval CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT `offset` or
 *         `count_offset` is not a multiple of 4.
 * @retval CR_RESULT_GPU_INDIRECT_STRIDE `stride` is not a multiple of 4, or
 *         is less than sizeof(crgpu_draw_indexed_indirect_args).
 * @retval CR_RESULT_GPU_INDIRECT_DRAW_COUNT As
 *         crgpu_command_list_draw_indirect_count().
 * @retval CR_RESULT_GPU_INDIRECT_RANGE As
 *         crgpu_command_list_draw_indirect_count(), with
 *         sizeof(crgpu_draw_indexed_indirect_args).
 * @return CR_RESULT_API_SPECIFIC_FAILURE or CR_RESULT_OUT_OF_MEMORY As
 *         crgpu_command_list_draw_indirect_count().
 */
CR_RESULT crgpu_command_list_draw_indexed_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride);

#endif /* CRGPU_EXT_DRAW_INDIRECT_COUNT */

// ============================================================================
//  Mesh Shading
// ============================================================================

/**
 * @brief Geometry shaders and tessellation (control and evaluation
 * shaders, patches): 1 where the backend in this build implements them,
 * Vulkan and D3D12. 0 on Metal, which has no geometry stage and whose
 * tessellation is a compute kernel and a post-tessellation vertex function,
 * not these stages. Says nothing about a GPU: each pairs with its feature
 * bit (CRGPU_FEATURE_GEOMETRY_SHADER, CRGPU_FEATURE_TESSELLATION), which
 * a GPU of a backend where the macro is 0 never has. The desc fields
 * (crgpu_graphics_pipeline_desc::geometry_module, ::tess_control_module,
 * ::tess_eval_module, ::patch_control_points) are declared on every
 * backend; naming one without the device's bit is refused.
 */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API
#define CRGPU_EXT_GEOMETRY_SHADER 1
/** @brief Tessellation (control and evaluation shaders, patches): 1 where
 * the backend in this build implements it, as CRGPU_EXT_GEOMETRY_SHADER
 * says. */
#define CRGPU_EXT_TESSELLATION 1
#else
#define CRGPU_EXT_GEOMETRY_SHADER 0
#define CRGPU_EXT_TESSELLATION 0
#endif

/**
 * @brief 1 when the compiled-in backend implements mesh shading and this
 * section is declared, 0 when it is compiled out.
 *
 * A mesh-shader pipeline replaces vertex fetch and input assembly with a
 * compute-like stage (crgpu_graphics_pipeline_desc::mesh_module) that emits
 * meshlet geometry itself. It has no vertex attributes or bindings and no
 * bound vertex or index buffer: the mesh shader reads what it needs from
 * descriptor-bound buffers by index, as a compute shader would.
 *
 * Maps to `VK_EXT_mesh_shader` (Vulkan), mesh-shader pipeline state objects
 * with Shader Model 6.5 and up (D3D12), and `MTLMeshRenderPipelineDescriptor`
 * in Metal 3 (Metal).
 *
 * 1 when the backend compiled into this build implements mesh shading, 0
 * otherwise; it is 1 on all three backends today. It says nothing about any
 * GPU: whether one has mesh shading is CRGPU_FEATURE_MESH_SHADING in its
 * adapter's supported_features, and whether a device may use it is that bit
 * in the device's features. A mesh-shader pipeline on a device created
 * without it is refused with CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED.
 */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API || CRGPU_COMPILE_METAL_API
#define CRGPU_EXT_MESH_SHADING 1
#else
#define CRGPU_EXT_MESH_SHADING 0
#endif

#if CRGPU_EXT_MESH_SHADING

/**
 * @brief Mesh shading's limits, chained onto CRGPU_ADAPTER_PROPERTIES. All 0
 * when the adapter lacks CRGPU_FEATURE_MESH_SHADING.
 *
 * Vulkan: VkPhysicalDeviceMeshShaderPropertiesEXT. D3D12: the limits Shader
 * Model 6.5 guarantees on every mesh shader tier (it has no query). Metal:
 * the limits of Metal 3's mesh shaders on every Apple GPU.
 */
typedef struct CRGPU_MESH_SHADING_LIMITS {
	/** `type` is CR_STRUCT_TYPE_GPU_MESH_SHADING_LIMITS; `next` is the rest
	 * of the adapter properties' chain. The caller sets the type; Carrottus GPU
	 * fills in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** Most vertices one mesh shader workgroup may emit. */
	uint32_t max_mesh_output_vertices;
	/** Most primitives one mesh shader workgroup may emit. */
	uint32_t max_mesh_output_primitives;
	/** Most invocations in one mesh shader workgroup. */
	uint32_t max_mesh_workgroup_invocations;
} CRGPU_MESH_SHADING_LIMITS;

/**
 * @brief Task shading's limits, chained onto CRGPU_ADAPTER_PROPERTIES. All 0
 * when the adapter lacks CRGPU_FEATURE_TASK_SHADING. Since 0.7.0.
 *
 * Vulkan: VkPhysicalDeviceMeshShaderPropertiesEXT. D3D12: the limits Shader
 * Model 6.5 fixes for amplification shaders (it has no query). Metal: the
 * limits of Metal 3's object shaders on every Apple GPU (Apple's "Metal
 * Feature Set Tables").
 */
typedef struct CRGPU_TASK_SHADING_LIMITS {
	/** `type` is CR_STRUCT_TYPE_GPU_TASK_SHADING_LIMITS; `next` is the rest
	 * of the adapter properties' chain. The caller sets the type; Carrottus
	 * GPU fills in the rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** Most bytes in one task workgroup's payload: the most a task module's
	 * crgpu_shader_module_task_desc::payload_size may be. Vulkan:
	 * maxTaskPayloadSize. D3D12: 16384. Metal: 16384. */
	uint32_t max_task_payload_size;
	/** Most invocations in one task workgroup. Vulkan:
	 * maxTaskWorkGroupInvocations. D3D12: 128. Metal: 1024, an object
	 * threadgroup's threads. */
	uint32_t max_task_workgroup_invocations;
	/** Most mesh workgroups one task workgroup may launch, all three
	 * counts multiplied. Vulkan: maxMeshWorkGroupTotalCount. D3D12: 2^22.
	 * Metal: 1024 (a mesh grid's threadgroups). A task workgroup that
	 * launches more is undefined: the count is the GPU's, so nothing on
	 * the CPU can check it. */
	uint32_t max_mesh_workgroups_per_task_workgroup;
} CRGPU_TASK_SHADING_LIMITS;

/**
 * @brief Records a mesh-shader dispatch against the bound mesh-shader
 * pipeline.
 *
 * Callable only inside a rendering pass (between crgpu_command_list_begin_rendering()
 * and crgpu_command_list_end_rendering()), unlike crgpu_command_list_dispatch(), which
 * targets a compute pipeline outside one.
 *
 * Maps to: vkCmdDrawMeshTasksEXT (Vulkan); ID3D12GraphicsCommandList6::
 * DispatchMesh (D3D12); drawMeshThreadgroups:threadsPerObjectThreadgroup:
 * threadsPerMeshThreadgroup: (Metal), threadsPerObjectThreadgroup from the
 * task module's workgroup_size when the pipeline has one, {1,1,1} (which
 * Metal ignores) when it hasn't.
 *
 * The group counts are in workgroups, not threads: they match the
 * [numthreads]/local_size the pipeline's mesh module declares, the same
 * convention crgpu_command_list_dispatch() uses for compute.
 *
 * With a task stage in the bound pipeline, the group counts are task
 * workgroups (the task module's workgroup_size), and each task workgroup
 * launches the mesh workgroups it chooses, at most
 * CRGPU_TASK_SHADING_LIMITS::max_mesh_workgroups_per_task_workgroup in all
 * (undefined past it). Without one, as before, they are mesh workgroups.
 * The counts' rule below is the same either way.
 *
 * Two rules hold on every backend, whatever the graphics API underneath
 * keeps:
 *
 * - Each group count is at most 65535, and their product at most 1024.
 *   Vulkan and D3D12 guarantee 2^22 in all; a mesh grid holds 1024
 *   threadgroups on every Metal 3 GPU (Apple's "Metal Feature Set Tables",
 *   the Apple7 column), the smaller. Checked; a 0 in any records nothing
 *   and returns CR_SUCCESS, after every check.
 * - A mesh dispatch reads the graphics pipeline and state bound in the
 *   pass by crgpu_command_list_draw()'s rule, the viewport and scissor
 *   rectangle set at index 0 since its pass began included
 *   (crgpu_command_list_set_viewports()). The pipeline is checked.
 *
 * @param[in] cmd           Command list being recorded: of a DIRECT
 *                          allocator, inside a rendering pass.
 * @param[in] group_count_x Workgroups in X, mesh or task (above).
 * @param[in] group_count_y Workgroups in Y, mesh or task (above).
 * @param[in] group_count_z Workgroups in Z, mesh or task (above).
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS Recorded, or a count is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED The device was
 *         created without CRGPU_FEATURE_MESH_SHADING.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY,
 *         COMPUTE or BUNDLE allocator.
 * @retval CR_RESULT_GPU_COMMAND_OUTSIDE_RENDERING No pass is open on `cmd`.
 * @retval CR_RESULT_GPU_NO_GRAPHICS_PIPELINE No graphics pipeline is bound
 *         by crgpu_command_list_draw()'s rule.
 * @retval CR_RESULT_GPU_GRAPHICS_PIPELINE_KIND The bound pipeline is not a
 *         mesh pipeline.
 * @retval CR_RESULT_GPU_DISPATCH_GROUP_COUNT A count is above 65535, or
 *         their product above 1024 (worked out in 64 bits).
 */
CR_RESULT crgpu_command_list_dispatch_mesh(
    crgpu_command_list cmd,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z);

#endif // CRGPU_EXT_MESH_SHADING

// ============================================================================
//  Depth Bounds Test
// ============================================================================

/**
 * @brief 1 when the compiled-in backend implements the depth bounds test and
 * this section is declared, 0 when it is compiled out.
 *
 * The test discards a fragment by the value the depth attachment already
 * holds at that pixel, written by an earlier draw: it passes when that value
 * is inside a [min, max] range the caller sets. It is independent of the
 * ordinary depth test (crgpu_graphics_pipeline_desc::depth_test_enable and
 * ::depth_compare_op) and runs alongside it. The usual shape is a depth-only
 * pass that primes the attachment, then a pass whose visible region the
 * range clips.
 *
 * Maps to `vkCmdSetDepthBounds` with
 * `VkPipelineDepthStencilStateCreateInfo::depthBoundsTestEnable` (Vulkan),
 * `ID3D12GraphicsCommandList1::OMSetDepthBounds` with
 * `D3D12_DEPTH_STENCIL_DESC1::DepthBoundsTestEnable` (D3D12), and
 * `-[MTLRenderCommandEncoder setDepthTestMinBound:maxBound:]` (Metal).
 *
 * 1 when the backend compiled into this build implements the test, 0
 * otherwise; it is 1 on all three backends today. It says nothing about any
 * GPU: whether one has the test is CRGPU_FEATURE_DEPTH_BOUNDS_TEST in its
 * adapter's supported_features (from `VkPhysicalDeviceFeatures::depthBounds`,
 * `D3D12_FEATURE_DATA_D3D12_OPTIONS2::DepthBoundsTestSupported`, or
 * `MTLGPUFamilyApple10`), and whether a device may use it is that bit in the
 * device's features.
 *
 * crgpu_graphics_pipeline_desc::depth_bounds_test_enable is declared whether
 * or not this macro is 1: a draw with a pipeline created with it is tested
 * against the range crgpu_command_list_set_depth_bounds() set after the pipeline was
 * bound, and a draw with one created without it is not, on every backend.
 */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API || CRGPU_COMPILE_METAL_API
#define CRGPU_EXT_DEPTH_BOUNDS_TEST 1
#else
#define CRGPU_EXT_DEPTH_BOUNDS_TEST 0
#endif

#if CRGPU_EXT_DEPTH_BOUNDS_TEST

/**
 * @brief Sets the [min, max] depth-attachment-value range the depth bounds
 * test clips against for subsequent draws.
 *
 * Two rules hold on every backend, whatever the graphics API underneath
 * keeps:
 *
 * - Call after crgpu_command_list_bind_graphics_pipeline() of a pipeline created with
 *   crgpu_graphics_pipeline_desc::depth_bounds_test_enable, and before the
 *   draws it should clip. A pipeline bind leaves the range undefined until
 *   this is called again.
 * - A draw with a pipeline created without depth_bounds_test_enable is not
 *   tested, whatever range was set; calling this while one is bound has no
 *   effect on its draws.
 *
 * Does nothing on a device created without CRGPU_FEATURE_DEPTH_BOUNDS_TEST
 * (and a debug build asserts then).
 *
 * Maps to: vkCmdSetDepthBounds (Vulkan), ID3D12GraphicsCommandList1::
 * OMSetDepthBounds (D3D12), [MTLRenderCommandEncoder setDepthTestMinBound:
 * maxBound:] (Metal).
 *
 * @param[in] cmd              Command list being recorded.
 * @param[in] min_depth_bounds Lower bound, in [0, 1], no greater than
 *                             `max_depth_bounds`.
 * @param[in] max_depth_bounds Upper bound, in [0, 1].
 */
void crgpu_command_list_set_depth_bounds(
    crgpu_command_list cmd,
    float min_depth_bounds,
    float max_depth_bounds);

#endif // CRGPU_EXT_DEPTH_BOUNDS_TEST

/**
 * @brief Sets the stencil reference the stencil test compares with and
 * CRGPU_STENCIL_OP_REPLACE writes, for both faces, for subsequent draws.
 * Since 0.7.0 (card A5).
 *
 * Three rules hold on every backend, whatever the graphics API underneath
 * keeps:
 *
 * - Call inside a rendering pass, after
 *   crgpu_command_list_bind_graphics_pipeline() of a pipeline created with a
 *   crgpu_graphics_pipeline_stencil_desc, and before the draws that test
 *   against it. A pipeline bind leaves the reference undefined until this
 *   is called again; a draw with such a pipeline and no reference set
 *   since its bind compares with an undefined value.
 * - A draw with a pipeline created without stencil state runs no stencil
 *   test, whatever reference was set.
 * - A bundle (CRGPU_EXT_BUNDLES) neither sets nor inherits it: what a
 *   bundle's draw with stencil state compares with is undefined (D3D12's
 *   bundles inherit the executing list's reference, Vulkan's secondary
 *   command buffers inherit none).
 *
 * Records nothing for a NULL or destroyed `cmd`. The reference is a
 * `uint8_t`: every stencil format Carrottus GPU has is 8 bits.
 *
 * Maps to: vkCmdSetStencilReference with VK_STENCIL_FACE_FRONT_AND_BACK
 * (Vulkan), ID3D12GraphicsCommandList::OMSetStencilRef (D3D12),
 * -[MTLRenderCommandEncoder setStencilReferenceValue:] (Metal).
 *
 * @param[in] cmd       Command list being recorded.
 * @param[in] reference The reference, 0 to 255.
 */
void crgpu_command_list_set_stencil_reference(
    crgpu_command_list cmd,
    uint8_t reference);

// ============================================================================
//  Ray queries: acceleration structures
// ============================================================================

/**
 * @brief 1 when the compiled-in backend implements acceleration structures
 * and inline ray queries and this section is declared, 0 when it is compiled
 * out. 1 on Vulkan, D3D12 and Metal.
 *
 * It says nothing about any GPU: whether one can build acceleration
 * structures and trace is CRGPU_FEATURE_RAY_QUERY in its adapter's
 * supported_features, and whether a device may is that bit in the device's
 * features. Every call below returns
 * CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED on a device created without it
 * (the void barrier call records nothing).
 *
 * **The shape.** An acceleration structure is a handle: a bottom level over
 * triangles or AABBs, or a top level over instances of bottom levels. The
 * caller asks how large one must be and how much scratch its build needs
 * (crgpu_device_get_acceleration_structure_build_sizes()), creates it at that
 * size, committed or placed in a heap of its own, and records builds and
 * updates in a command list, many in one call, with scratch from a buffer of
 * its own. Instances are written in the device's own layout: the caller asks
 * for the layout (crgpu_device_get_acceleration_structure_instance_layout()) and
 * either writes instances with crgpu_device_write_acceleration_structure_instances()
 * or writes the bytes on the GPU itself. A top level is bound as a
 * CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE descriptor; shaders query it
 * with inline ray queries (SPIR-V `SPV_KHR_ray_query`, DXIL shader model 6.5
 * `RayQuery`, Metal `intersection_query`) in compute and fragment shaders.
 * Carrottus GPU keeps no pool, no cache and no scratch of its own, and chooses no
 * build flag: storage, scratch, instance and geometry buffers are all the
 * caller's, sized from the size query.
 *
 * **The rules every backend is held to**, whatever the graphics API
 * underneath allows:
 *
 * - Alignments are the device's, reported in CRGPU_RAY_QUERY_LIMITS: a
 *   build's scratch address, a placed structure's offset, and the instance
 *   buffer's offset (crgpu_acceleration_structure_instance_layout::alignment).
 *   AABB data: offset and stride multiples of 8, stride at least 24. Vertex
 *   data: offset and stride multiples of 4, stride at least 12. Index data:
 *   offset a multiple of the index size. Every stride below 2^32.
 * - Every range is inside its buffer, and every count within its limit,
 *   checked with overflow-safe arithmetic before anything is recorded. What
 *   the GPU reads from the buffers is not checked: an index past its
 *   geometry's vertices, or an instance whose reference is not a live bottom
 *   level's, is undefined.
 * - A build's input buffers (vertices, indices, AABBs, instances) and its
 *   scratch live, unchanged, until the build's submission completes.
 * - A bottom level outlives every use of every top level whose last build
 *   named it, and every top level built over it is destroyed or rebuilt
 *   without it before it is destroyed.
 * - An update keeps the last build's geometry kinds, counts, flags and index
 *   layout; only positions, AABBs and instance contents change; the source
 *   was built with CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE. It is
 *   made in place (source = destination) or into another structure of at
 *   least the update's size.
 * - A structure is used in a trace only after a barrier from BUILD_WRITE to
 *   TRACE; a build, copy or size write that reads one (a top level over
 *   bottom levels, an update's source, a copy's source) only after a barrier
 *   from BUILD_WRITE to BUILD_READ
 *   (crgpu_command_list_acceleration_structure_barrier()). Input buffers move to
 *   CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_BUILD_INPUT and scratch to
 *   CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH with
 *   crgpu_command_list_pipeline_barrier(), as other buffers move.
 * - Ray queries run in compute and fragment shaders. A module whose code
 *   queries is created only on a device with CRGPU_FEATURE_RAY_QUERY.
 *
 * Every structure is used like a buffer, by one caller at a time, through
 * the command lists that build it and the passes that read it (@ref
 * cr_threads "Threads"). Builds are recorded on the GPU, never run on the
 * host: Vulkan's deferred host operations are not used.
 *
 * Maps to `VK_KHR_acceleration_structure` and `VK_KHR_ray_query` (Vulkan),
 * DXR 1.1's inline ray tracing (D3D12), and Metal 3's acceleration
 * structures with indirect instances (Metal).
 */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API || CRGPU_COMPILE_METAL_API
#define CRGPU_EXT_RAY_QUERY 1
#else
#define CRGPU_EXT_RAY_QUERY 0
#endif

#if CRGPU_EXT_RAY_QUERY

/** @brief A bottom or a top level. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_LEVEL;
enum {
	/** Not a level: a zeroed desc has not chosen, and is refused. */
	CRGPU_ACCELERATION_STRUCTURE_LEVEL_NONE   = 0,
	/** Triangles or AABBs. */
	CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM = 1,
	/** Instances of bottom levels. */
	CRGPU_ACCELERATION_STRUCTURE_LEVEL_TOP    = 2
};

/**
 * @brief A build's flags: only those Vulkan, D3D12 and Metal all keep.
 *
 * None is set for the caller. Metal has no fast-trace flag (it is Metal's
 * default) and can always compact; the rules below hold on every backend
 * all the same. There is no minimize-memory flag, which Metal lacks.
 */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS;
enum {
	/** Trace fast at the cost of build time. Not with PREFER_FAST_BUILD. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_TRACE = 1u << 0,
	/** Build fast at the cost of trace time. Not with PREFER_FAST_TRACE. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_PREFER_FAST_BUILD = 1u << 1,
	/** The structure may be updated (refitted) from this build:
	 * CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE. Metal's refit usage. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE      = 1u << 2,
	/** The structure's compacted size may be written and a compacted copy
	 * made from this build. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_COMPACTION  = 1u << 3
};

/** @brief A geometry's flags: the two all three APIs have. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_FLAGS;
enum {
	/** Its hits are committed without the shader's say, unless an instance
	 * or the query forces otherwise. */
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE                  = 1u << 0,
	/** A primitive is a candidate at most once per query. */
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_NO_DUPLICATE_CANDIDATES = 1u << 1
};

/** @brief What a geometry is. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_KIND;
enum {
	/** Not a kind: refused. */
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_NONE      = 0,
	/** Triangles: positions, and indices or none. */
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES = 1,
	/** Procedural: each box a candidate the shader decides. */
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_AABBS     = 2
};

/**
 * @brief One geometry of a bottom level.
 *
 * Geometry has no transform of its own: Vulkan's and D3D12's 3x4 transform
 * buffer and Metal's packed 4x3 one differ in layout, and instances carry
 * transforms on all three. Vertex positions are three 32-bit floats
 * (CRGPU_FORMAT_R32G32B32_FLOAT, the one format all three take on every
 * device).
 */
/* Frozen: an array element of crgpu_acceleration_structure_inputs. It never changes; a new need gets a new type. */
typedef struct crgpu_acceleration_structure_geometry {
	/** Triangles or AABBs. Every geometry of one bottom level is of one
	 * kind. */
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_KIND kind;
	/** CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_FLAGS; no other bit. */
	CRGPU_ACCELERATION_STRUCTURE_GEOMETRY_FLAGS flags;
	/** Triangles: float3 positions. AABBs: boxes of six floats, (min x,
	 * min y, min z, max x, max y, max z). A buffer with
	 * CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT. Borrowed until
	 * the build's submission completes. */
	crgpu_buffer data;
	/** Byte offset of the first vertex or box: a multiple of 4 for
	 * triangles, 8 for AABBs. */
	uint64_t data_offset;
	/** Bytes from one vertex or box to the next: a multiple of 4 and at
	 * least 12 for triangles, a multiple of 8 and at least 24 for AABBs;
	 * below 2^32. */
	uint64_t data_stride;
	/** Triangles: vertices (with no indices, a multiple of 3, the triangles
	 * being every three in order). AABBs: boxes, the primitives. Not 0. */
	uint32_t data_count;
	/** Triangles: CRGPU_FORMAT_R16_UINT or CRGPU_FORMAT_R32_UINT with an
	 * index buffer, as crgpu_command_list_set_index_buffer() states it, or
	 * CRGPU_FORMAT_UNKNOWN for three vertices per triangle. AABBs:
	 * CRGPU_FORMAT_UNKNOWN. */
	CRGPU_FORMAT index_format;
	/** The index buffer (with
	 * CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT), or NULL with
	 * CRGPU_FORMAT_UNKNOWN. Every index is below #data_count. Borrowed until
	 * the build's submission completes. */
	crgpu_buffer indices;
	/** Byte offset of the first index: a multiple of the index size. 0
	 * without indices. */
	uint64_t index_offset;
	/** Triangles, with indices: a non-zero multiple of 3, index_count / 3
	 * being the triangle count. 0 without indices. */
	uint32_t index_count;
} crgpu_acceleration_structure_geometry;

/**
 * @brief What a build reads: a bottom level's geometries or a top level's
 * instances. The same inputs give the size query and the build.
 *
 * The fields of the other level are 0 and NULL.
 */
typedef struct crgpu_acceleration_structure_inputs {
	/** `type` is CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_INPUTS; `next` is
	 * NULL (nothing is chained onto this struct yet). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The level built: CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM or _TOP. */
	CRGPU_ACCELERATION_STRUCTURE_LEVEL level;
	/** CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS; at most one of the two
	 * PREFER flags, no other bit. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_FLAGS flags;
	/** Bottom level: its geometries, all of one kind, #geometry_count of
	 * them. Borrowed for the call. */
	const crgpu_acceleration_structure_geometry *geometries;
	/** Bottom level: 1 to CRGPU_RAY_QUERY_LIMITS::max_geometries, with at
	 * most CRGPU_RAY_QUERY_LIMITS::max_primitives triangles and boxes in
	 * all. */
	uint32_t geometry_count;
	/** Top level: instances in the device's layout
	 * (crgpu_device_get_acceleration_structure_instance_layout()), in a buffer
	 * with CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT. Borrowed
	 * until the build's submission completes. */
	crgpu_buffer instances;
	/** Top level: byte offset of the first instance, a multiple of the
	 * layout's alignment. */
	uint64_t instance_offset;
	/** Top level: 0 to CRGPU_RAY_QUERY_LIMITS::max_instances, the layout's
	 * size apart, inside #instances. */
	uint32_t instance_count;
	/** Top level: every bottom level its instances reference, each a bottom
	 * level, #bottom_level_count of them: at most the destination's
	 * crgpu_acceleration_structure_desc::max_bottom_levels. Copied into
	 * the destination by the build (with no allocation); the size query
	 * reads only the levels. Metal makes them resident wherever the top
	 * level is built or traced, which nothing in the instance bytes could
	 * tell it; Vulkan and D3D12 check them and read them no further. */
	const crgpu_acceleration_structure *bottom_levels;
	/** Top level: the number of entries of #bottom_levels. */
	uint32_t bottom_level_count;
} crgpu_acceleration_structure_inputs;

/** @brief What a structure and its builds need. */
typedef struct crgpu_acceleration_structure_sizes {
	/** `type` is CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_SIZES; `next` is
	 * NULL. The caller sets the type; Carrottus GPU fills in the rest. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** Bytes the structure is created with, at least. */
	uint64_t storage_size;
	/** Scratch bytes a build (CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD)
	 * needs. */
	uint64_t build_scratch_size;
	/** Scratch bytes an update needs; 0 without
	 * CRGPU_ACCELERATION_STRUCTURE_BUILD_ALLOW_UPDATE. */
	uint64_t update_scratch_size;
} crgpu_acceleration_structure_sizes;

/**
 * @brief Reports the sizes a build of `inputs` needs.
 *
 * Records nothing and creates nothing. May allocate temporary memory
 * through the device's allocator, freed before it returns. Maps to
 * vkGetAccelerationStructureBuildSizesKHR (Vulkan),
 * GetRaytracingAccelerationStructurePrebuildInfo (D3D12) and
 * accelerationStructureSizesWithDescriptor: (Metal).
 *
 * @param[in]  device    Device the structure would be built on.
 * @param[in]  inputs    What the build would read.
 * @param[out] out_sizes Receives the sizes; untouched on failure.
 *
 * @return One of these, checked in this order on every backend:
 * - CR_SUCCESS `out_sizes` was filled in.
 * - CR_RESULT_GPU_INVALID_DEVICE `device` is NULL (or, in Debug,
 *         destroyed).
 * - CR_RESULT_NULL_DESC `inputs` is NULL.
 * - CR_RESULT_STRUCT_WRONG_TYPE / CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN
 *         `inputs->base` is wrong.
 * - CR_RESULT_NULL_OUTPUT_PARAMETER `out_sizes` is NULL.
 * - CR_RESULT_STRUCT_WRONG_TYPE / CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN
 *         `out_sizes->base` is wrong.
 * - CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The device wasn't
 *         created with CRGPU_FEATURE_RAY_QUERY.
 * - (the inputs' checks, in field order:)
 * - CR_RESULT_DESC_INVALID_PARAMETERS `inputs->level` is not a
 *         level; `inputs->flags` has an unknown bit or both PREFER flags.
 * - (a bottom level, then each geometry in order:)
 * - CR_RESULT_DESC_INVALID_PARAMETERS The top level's fields are not
 *         0 and NULL.
 * - CR_RESULT_NULL_DESC `geometries` is NULL.
 * - CR_RESULT_ZERO_SIZE `geometry_count` is 0.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT `geometry_count` is
 *         past max_geometries.
 * - CR_RESULT_DESC_INVALID_PARAMETERS A geometry's kind is not a
 *         kind, or not the first geometry's; its flags have an unknown bit.
 * - CR_RESULT_GPU_INVALID_BUFFER `data` is NULL (or destroyed).
 * - CR_RESULT_GPU_INVALID_BUFFER_USAGE `data` lacks
 *         CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT `data_offset` or
 *         `data_stride` breaks the rule above.
 * - CR_RESULT_ZERO_SIZE `data_count` is 0.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE The data runs past
 *         the end of its buffer.
 * - CR_RESULT_DESC_INVALID_PARAMETERS `index_format` is not one the
 *         kind takes; `indices` is not NULL without an index format.
 * - CR_RESULT_GPU_INVALID_BUFFER `indices` is NULL (or destroyed)
 *         with an index format.
 * - CR_RESULT_GPU_INVALID_BUFFER_USAGE `indices` lacks
 *         CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT `index_offset` is
 *         not a multiple of the index size.
 * - CR_RESULT_ZERO_SIZE `index_count` is 0 with indices.
 * - CR_RESULT_DESC_INVALID_PARAMETERS `index_count` (with indices)
 *         or `data_count` (triangles without) is not a multiple of 3, or
 *         `index_offset` or `index_count` is not 0 without indices.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE The indices run past
 *         the end of their buffer.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT The primitives so far
 *         are past max_primitives.
 * - (a top level:)
 * - CR_RESULT_DESC_INVALID_PARAMETERS The bottom level's fields are
 *         not 0 and NULL.
 * - CR_RESULT_GPU_INVALID_BUFFER `instances` is NULL (or destroyed).
 * - CR_RESULT_GPU_INVALID_BUFFER_USAGE `instances` lacks
 *         CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT `instance_offset`
 *         is not a multiple of the instance layout's alignment.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT `instance_count` is
 *         past max_instances.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE The instances run
 *         past the end of their buffer.
 * - CR_RESULT_NULL_DESC `bottom_levels` is NULL with a count.
 * - CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE An entry of
 *         `bottom_levels` is NULL (or destroyed) or not a bottom level.
 * - CR_RESULT_OUT_OF_MEMORY The temporary memory couldn't be
 *         allocated.
 * - CR_RESULT_API_SPECIFIC_FAILURE if the graphics API fails.
 */
CR_RESULT crgpu_device_get_acceleration_structure_build_sizes(
    crgpu_device device,
    const crgpu_acceleration_structure_inputs *inputs,
    crgpu_acceleration_structure_sizes *out_sizes);

/** @brief Describes an acceleration structure to create. */
typedef struct crgpu_acceleration_structure_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_DESC; `next` is
	 * NULL. Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** CRGPU_ACCELERATION_STRUCTURE_LEVEL_BOTTOM or _TOP: what every build
	 * into it builds. */
	CRGPU_ACCELERATION_STRUCTURE_LEVEL level;
	/** Bytes, not 0: a size query's storage_size, or a compacted size read
	 * back (crgpu_command_list_write_acceleration_structure_compacted_sizes()). */
	uint64_t size;
	/** Top level: the most bottom levels one build may name
	 * (crgpu_acceleration_structure_inputs::bottom_levels); the list is
	 * kept with the structure, made with it. 0 for a bottom level. */
	uint32_t max_bottom_levels;
	/** Whether a compacted size may be written for it. Vulkan makes the one
	 * query that holds the size with it, freed with it. */
	bool allow_compaction;
	/** A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
} crgpu_acceleration_structure_desc;

/**
 * @brief Creates an acceleration structure with storage of its own.
 *
 * Its contents are undefined until a build or copy writes it. Allocates the
 * handle, a top level's list of max_bottom_levels entries, and the debug
 * name, through the device's allocator. Vulkan: a buffer of the size, its
 * own memory, and the `VkAccelerationStructureKHR` over it. D3D12: a
 * committed buffer in `RAYTRACING_ACCELERATION_STRUCTURE` state. Metal:
 * newAccelerationStructureWithSize:.
 *
 * @param[in]  device        Device to create it on.
 * @param[in]  desc          Its level, size, limit and name.
 * @param[out] out_structure Receives the structure; untouched on failure.
 *
 * @return One of these, checked in this order on every backend:
 * - CR_SUCCESS The structure was created.
 * - CR_RESULT_GPU_INVALID_DEVICE `device` is NULL (or, in Debug,
 *         destroyed).
 * - CR_RESULT_NULL_DESC `desc` is NULL.
 * - CR_RESULT_STRUCT_WRONG_TYPE / CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN
 *         `desc->base` is wrong.
 * - CR_RESULT_NULL_OUTPUT_PARAMETER `out_structure` is NULL.
 * - CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The device wasn't
 *         created with CRGPU_FEATURE_RAY_QUERY.
 * - CR_RESULT_DESC_INVALID_PARAMETERS `desc->level` is not a level,
 *         or a bottom level has a max_bottom_levels.
 * - CR_RESULT_ZERO_SIZE `desc->size` is 0.
 * - CR_RESULT_OUT_OF_MEMORY The handle or list couldn't be
 *         allocated.
 * - CR_RESULT_API_SPECIFIC_FAILURE The graphics API fails (the
 *         device having no room for it is the usual one).
 * - CR_RESULT_OUT_OF_MEMORY The name couldn't be copied.
 *
 * @see crgpu_acceleration_structure_destroy()
 */
CR_RESULT crgpu_acceleration_structure_create(
    crgpu_device device,
    const crgpu_acceleration_structure_desc *desc,
    crgpu_acceleration_structure *out_structure);

/**
 * @brief Creates an acceleration structure placed at `offset` in `heap`, for
 * a caller whose allocator places everything.
 *
 * The structure covers `desc->size` rounded up to
 * CRGPU_RAY_QUERY_LIMITS::placement_alignment bytes from `offset`.
 * Carrottus GPU checks no overlap, as for placed buffers: two live resources over
 * one byte are undefined. Destroying it frees nothing to the device. Vulkan:
 * a buffer bound at the offset of the heap's memory. D3D12: a placed buffer.
 * Metal: newAccelerationStructureWithSize:offset:.
 *
 * @param[in]  heap          A heap of
 *                           CRGPU_HEAP_RESOURCE_CLASS_ACCELERATION_STRUCTURES.
 * @param[in]  offset        Byte offset in the heap: a multiple of
 *                           placement_alignment.
 * @param[in]  desc          As for crgpu_acceleration_structure_create().
 * @param[out] out_structure Receives the structure; untouched on failure.
 *
 * @return One of these, checked in this order on every backend:
 * - CR_SUCCESS The structure was created.
 * - CR_RESULT_GPU_INVALID_HEAP `heap` is NULL (or, in Debug,
 *         destroyed).
 * - (each result of crgpu_acceleration_structure_create() from
 *         CR_RESULT_NULL_DESC on, in its order, for the heap's device.)
 * - CR_RESULT_GPU_HEAP_MISMATCH The heap is not of
 *         CRGPU_HEAP_RESOURCE_CLASS_ACCELERATION_STRUCTURES.
 * - CR_RESULT_GPU_PLACEMENT_MISALIGNED `offset` is not a multiple of
 *         placement_alignment.
 * - CR_RESULT_GPU_PLACEMENT_OUT_OF_RANGE The range it covers runs
 *         past the end of the heap.
 * - CR_RESULT_OUT_OF_MEMORY The handle or its list couldn't be
 *         allocated.
 * - CR_RESULT_GPU_PLACEMENT_MISALIGNED The graphics API asks a larger
 *         alignment of this structure than placement_alignment, and `offset`
 *         is not a multiple of it (none has, on the GPUs tested).
 * - CR_RESULT_GPU_PLACEMENT_OUT_OF_RANGE The graphics API's own size
 *         for this structure is larger than `desc->size` rounded up to
 *         placement_alignment, the range the caller placed it over (none
 *         has, on the GPUs tested): it is refused rather than cover bytes
 *         past that range.
 * - CR_RESULT_API_SPECIFIC_FAILURE The graphics API fails.
 * - CR_RESULT_OUT_OF_MEMORY The name couldn't be copied.
 */
CR_RESULT crgpu_acceleration_structure_create_placed(
    crgpu_heap heap,
    uint64_t offset,
    const crgpu_acceleration_structure_desc *desc,
    crgpu_acceleration_structure *out_structure);

/**
 * @brief Destroys an acceleration structure.
 *
 * The caller has waited for every submission that builds, copies or traces
 * it, and every top level built over it is destroyed or rebuilt without it
 * first. A placed structure's bytes stay the heap's.
 *
 * @param[in] structure Structure to destroy. NULL does nothing.
 */
void crgpu_acceleration_structure_destroy(crgpu_acceleration_structure structure);

/**
 * @brief Reads a bottom level's reference, what an instance names it by.
 *
 * Vulkan its device address (vkGetAccelerationStructureDeviceAddressKHR),
 * D3D12 its GPU virtual address, Metal its `gpuResourceID`. Constant for the
 * structure's life, built or not, so a caller writing instances on the GPU
 * reads it once.
 *
 * @param[in]  bottom_level  A bottom level.
 * @param[out] out_reference Receives the reference.
 *
 * @retval CR_SUCCESS `out_reference` was written.
 * @retval CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE `bottom_level` is
 *         NULL (or, in Debug, destroyed) or a top level.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_reference` is NULL.
 */
CR_RESULT crgpu_acceleration_structure_get_reference(
    crgpu_acceleration_structure bottom_level,
    uint64_t *out_reference);

/** @brief How the device lays an instance out. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT;
enum {
	/** Not a layout. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_NONE           = 0,
	/** 64 bytes (Vulkan, D3D12): a row-major 3x4 float transform (48
	 * bytes); a 32-bit word of the 24-bit user index (low bits) and the
	 * 8-bit mask; a 32-bit word of the 24-bit table offset (low bits) and 8
	 * bits of flags; the 64-bit reference. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_ROW_MAJOR_64    = 1,
	/** 72 bytes (Metal's indirect instance descriptor): a column-major
	 * packed 4x3 float transform (48 bytes, four columns of three floats);
	 * 32-bit options (the flags), mask, table offset and user index; the
	 * 64-bit reference. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_COLUMN_MAJOR_72 = 2
};

/** @brief An instance's layout on a device. */
/* Frozen: a value read back. It never changes; a new need gets a new type. */
typedef struct crgpu_acceleration_structure_instance_layout {
	/** Which layout. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT kind;
	/** Bytes per instance, and the stride between them. */
	uint32_t size;
	/** What the instance buffer's offset is a multiple of
	 * (crgpu_acceleration_structure_inputs::instance_offset). */
	uint32_t alignment;
} crgpu_acceleration_structure_instance_layout;

/**
 * @brief Reads how `device` lays an instance out, for a caller that writes
 * instance bytes on the GPU, one writer per layout kind.
 *
 * @param[in]  device     Device to ask.
 * @param[out] out_layout Receives the layout.
 *
 * Checked in this order, on every backend:
 * @retval CR_SUCCESS `out_layout` was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_layout` is NULL.
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The device wasn't
 *         created with CRGPU_FEATURE_RAY_QUERY.
 */
CR_RESULT crgpu_device_get_acceleration_structure_instance_layout(
    crgpu_device device,
    crgpu_acceleration_structure_instance_layout *out_layout);

/** @brief The flags an instance has on all three APIs. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FLAGS;
enum {
	/** Its triangles are not culled by facing. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_DISABLE_TRIANGLE_CULLING = 1u << 0,
	/** Its triangles' front faces are counter-clockwise. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FRONT_COUNTERCLOCKWISE   = 1u << 1,
	/** Every geometry of it is opaque. Not with FORCE_NON_OPAQUE. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_OPAQUE             = 1u << 2,
	/** No geometry of it is opaque. Not with FORCE_OPAQUE. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FORCE_NON_OPAQUE         = 1u << 3
};

/** @brief One instance, portable: what
 * crgpu_device_write_acceleration_structure_instances() writes in the device's
 * layout. The narrowest contract: an 8-bit mask, a 24-bit user index and
 * table offset, and the flags all three share. */
/* Frozen: an array element of crgpu_device_write_acceleration_structure_instances(). It never changes; a new need gets a new type. */
typedef struct crgpu_acceleration_structure_instance {
	/** Object to world, row-major 3x4: rows of (x, y, z, translation). */
	float transform[12];
	/** Below 2^24: the shader's committed instance id
	 * (`CommittedInstanceID`). */
	uint32_t user_index;
	/** Tested against a query's cull mask: the instance is skipped where
	 * the two have no bit in common. */
	uint8_t mask;
	/** Below 2^24. Unused by ray queries; kept for a ray tracing pipeline,
	 * which this extension doesn't have. */
	uint32_t table_offset;
	/** CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FLAGS; no other bit. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_FLAGS flags;
	/** crgpu_acceleration_structure_get_reference() of its bottom level. */
	uint64_t bottom_level_reference;
} crgpu_acceleration_structure_instance;

/**
 * @brief Writes `count` instances in `device`'s layout into `out_bytes`: a
 * CPU translation, with no state and nothing recorded.
 *
 * Batch shaped: a caller writes a top level's instances in one call, into a
 * mapped instance buffer or any memory it copies from, never one call per
 * instance. Every instance is checked before the first byte is written.
 *
 * @param[in]  device    Device whose layout is written.
 * @param[in]  instances `count` instances. Borrowed for the call.
 * @param[in]  count     1 or more.
 * @param[out] out_bytes `count` x the layout's size bytes, at the layout's
 *                       alignment; written whole, or not at all on failure.
 *
 * Checked in this order, on every backend:
 * @retval CR_SUCCESS Every instance was written.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The device wasn't
 *         created with CRGPU_FEATURE_RAY_QUERY.
 * @retval CR_RESULT_NULL_DESC `instances` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `count` is 0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_bytes` is NULL.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS An instance, the first in
 *         order, has a user index or table offset of 2^24 or more, an
 *         unknown flag, or both opacity flags.
 */
CR_RESULT crgpu_device_write_acceleration_structure_instances(
    crgpu_device device,
    const crgpu_acceleration_structure_instance *instances,
    uint32_t count,
    void *out_bytes);

/** @brief Build or update. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE;
enum {
	/** Built from nothing; `source` is NULL. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_BUILD  = 1,
	/** Updated (refitted) from `source`, last built with ALLOW_UPDATE and
	 * the same layout of inputs. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE_UPDATE = 2
};

/** @brief One build in crgpu_command_list_build_acceleration_structures(). */
typedef struct crgpu_acceleration_structure_build {
	/** `type` is CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BUILD; `next` is
	 * NULL. Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Build or update. */
	CRGPU_ACCELERATION_STRUCTURE_BUILD_MODE mode;
	/** What it reads. Borrowed for the call; the buffers it names until
	 * the build's submission completes. */
	const crgpu_acceleration_structure_inputs *inputs;
	/** UPDATE: the structure updated from, of the inputs' level (may be
	 * #destination). BUILD: NULL. */
	crgpu_acceleration_structure source;
	/** The structure written, of the inputs' level, at least storage_size
	 * bytes. */
	crgpu_acceleration_structure destination;
	/** Scratch: a CRGPU_BUFFER_USAGE_STORAGE buffer, in
	 * CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH. */
	crgpu_buffer scratch;
	/** Byte offset of the scratch range: its address a multiple of
	 * scratch_offset_alignment, the mode's scratch size inside the buffer. */
	uint64_t scratch_offset;
} crgpu_acceleration_structure_build;

/**
 * @brief Records `count` builds and updates.
 *
 * Builds in one call may run at once: no two of them write the same
 * structure or scratch range, and none reads what another writes. Every
 * build is checked before the first is recorded, and a refused call records
 * nothing. A top level's build copies its bottom_levels into the
 * destination as it is recorded. Vulkan one
 * vkCmdBuildAccelerationStructuresKHR; D3D12 one
 * BuildRaytracingAccelerationStructure each; Metal one acceleration
 * structure command encoder.
 *
 * After it, the list's compute pipeline, descriptor sets and push constants
 * are undefined until bound again (Metal ends the compute encoder they were
 * set on); a dispatch recorded next binds them first. The same holds after
 * crgpu_command_list_copy_acceleration_structure() and
 * crgpu_command_list_write_acceleration_structure_compacted_sizes().
 *
 * A bottom level built with ALLOW_UPDATE keeps each geometry's kind, flags,
 * counts and index format on its handle, for an update to compare exactly:
 * an array grown through the structure's allocator the first time a build
 * or copy records more geometries than it holds, and never again for the
 * same layout.
 *
 * @param[in] cmd    Command list being recorded, of a direct or compute
 *                   queue, outside a rendering pass.
 * @param[in] builds `count` builds. Borrowed for the call.
 * @param[in] count  1 or more.
 *
 * @return One of these, checked in this order on every backend:
 * - CR_SUCCESS Every build was recorded.
 * - CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * - CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The device wasn't
 *         created with CRGPU_FEATURE_RAY_QUERY.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE `cmd` is
 *         of a copy queue or a bundle (card S26).
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING `cmd` is
 *         between crgpu_command_list_begin_rendering() and
 *         crgpu_command_list_end_rendering() (card S26).
 * - CR_RESULT_NULL_DESC `builds` is NULL.
 * - CR_RESULT_ZERO_SIZE `count` is 0.
 * - (then each build in order, its fields in order:)
 * - CR_RESULT_STRUCT_WRONG_TYPE / CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN
 *         its `base` is wrong.
 * - CR_RESULT_DESC_INVALID_PARAMETERS `mode` is not a mode.
 * - CR_RESULT_NULL_DESC `inputs` is NULL.
 * - (the base and every check of
 *         crgpu_device_get_acceleration_structure_build_sizes() on `inputs`, in
 *         its order.)
 * - CR_RESULT_OUT_OF_MEMORY The command list's arrays couldn't grow
 *         to ask this build's sizes and record the builds so far (Vulkan
 *         and D3D12; Metal keeps none).
 * - CR_RESULT_DESC_INVALID_PARAMETERS `source` is not NULL for a
 *         BUILD.
 * - CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE `source` is NULL
 *         (or destroyed) or not of the inputs' level for an UPDATE.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_UPDATE_REFUSED An UPDATE's
 *         source was never built, was last built without ALLOW_UPDATE, or
 *         with other flags or another layout of inputs.
 * - CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE `destination` is
 *         NULL (or destroyed) or not of the inputs' level.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_TOO_SMALL `destination` is
 *         smaller than storage_size.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT A top level names
 *         more bottom levels than the destination's max_bottom_levels.
 * - CR_RESULT_GPU_INVALID_BUFFER `scratch` is NULL (or destroyed).
 * - CR_RESULT_GPU_INVALID_BUFFER_USAGE `scratch` lacks
 *         CRGPU_BUFFER_USAGE_STORAGE.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT The scratch
 *         address is not a multiple of scratch_offset_alignment.
 * - CR_RESULT_GPU_ACCELERATION_STRUCTURE_SCRATCH_TOO_SMALL The
 *         scratch range is smaller than the mode's scratch size.
 * - CR_RESULT_OUT_OF_MEMORY A bottom level built with ALLOW_UPDATE:
 *         the destination's kept layout couldn't grow to its geometries.
 *
 * Once every build has passed, the call records them and can't fail.
 */
CR_RESULT crgpu_command_list_build_acceleration_structures(
    crgpu_command_list cmd,
    const crgpu_acceleration_structure_build *builds,
    uint32_t count);

/** @brief What a copy makes. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_COPY_MODE;
enum {
	/** The same structure, into one of at least the source's size. */
	CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_CLONE   = 1,
	/** A compacted copy, into one of at least the compacted size the
	 * source's last build has (read back, not checked); the source built with
	 * ALLOW_COMPACTION. */
	CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT = 2
};

/**
 * @brief Records a copy of one acceleration structure into another.
 *
 * The destination takes the source's last build as its own: it can be
 * updated, compacted or copied as the source could. A top level's
 * bottom-level list is copied with it. Vulkan
 * vkCmdCopyAccelerationStructureKHR; D3D12
 * CopyRaytracingAccelerationStructure; Metal copy or copyAndCompact.
 *
 * After it, the list's compute pipeline, descriptor sets and push constants
 * are undefined until bound again, as after
 * crgpu_command_list_build_acceleration_structures().
 *
 * @param[in] cmd         Command list being recorded, of a direct or
 *                        compute queue, outside a rendering pass.
 * @param[in] source      The structure read, built, after a barrier to
 *                        BUILD_READ.
 * @param[in] destination The structure written, of the source's level.
 * @param[in] mode        Clone or compact.
 *
 * Checked in this order, on every backend:
 * @retval CR_SUCCESS The copy was recorded.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The device wasn't
 *         created with CRGPU_FEATURE_RAY_QUERY.
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE `cmd` is
 *         of a copy queue or a bundle (card S26).
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING `cmd` is
 *         between crgpu_command_list_begin_rendering() and
 *         crgpu_command_list_end_rendering() (card S26).
 * @retval CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE `source` is NULL (or
 *         destroyed) or has no build recorded; `destination` is NULL (or
 *         destroyed), `source` itself, or of another level.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS `mode` is not a mode.
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMPACTION_REFUSED A
 *         COMPACT whose source was last built without ALLOW_COMPACTION.
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_TOO_SMALL A CLONE into a
 *         destination smaller than the source.
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_LIMIT A top level's source
 *         names more bottom levels than the destination's
 *         max_bottom_levels.
 * @retval CR_RESULT_OUT_OF_MEMORY The source keeps a layout (a bottom
 *         level built with ALLOW_UPDATE) and the destination's couldn't grow
 *         to it.
 */
CR_RESULT crgpu_command_list_copy_acceleration_structure(
    crgpu_command_list cmd,
    crgpu_acceleration_structure source,
    crgpu_acceleration_structure destination,
    CRGPU_ACCELERATION_STRUCTURE_COPY_MODE mode);

/**
 * @brief Records writing each structure's compacted size, a uint64_t, into
 * `buffer` from `offset`, in the order of `structures`.
 *
 * The caller reads the sizes back and creates each compacted structure at
 * its size, then copies into it (CRGPU_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT).
 * D3D12 EmitRaytracingAccelerationStructurePostbuildInfo; Metal
 * writeCompactedAccelerationStructureSize:toBuffer:offset:sizeDataType:;
 * Vulkan the structure's own query, reset, written and copied into the
 * buffer.
 *
 * After it, the list's compute pipeline, descriptor sets and push constants
 * are undefined until bound again, as after
 * crgpu_command_list_build_acceleration_structures().
 *
 * @param[in] cmd        Command list being recorded, of a direct or
 *                       compute queue, outside a rendering pass.
 * @param[in] structures `count` structures, each created with
 *                       allow_compaction and last built with
 *                       ALLOW_COMPACTION, after a barrier to BUILD_READ.
 *                       Borrowed for the call.
 * @param[in] count      1 or more.
 * @param[in] buffer     A buffer with CRGPU_BUFFER_USAGE_STORAGE and
 *                       CRGPU_BUFFER_USAGE_TRANSFER_DST, in
 *                       CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST.
 * @param[in] offset     Byte offset: a multiple of 8, with `count` x 8 bytes
 *                       inside the buffer.
 *
 * Checked in this order, on every backend:
 * @retval CR_SUCCESS The writes were recorded.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_EXT_RAY_QUERY_NOT_SUPPORTED The device wasn't
 *         created with CRGPU_FEATURE_RAY_QUERY.
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMMAND_LIST_TYPE `cmd` is
 *         of a copy queue or a bundle (card S26).
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_INSIDE_RENDERING `cmd` is
 *         between crgpu_command_list_begin_rendering() and
 *         crgpu_command_list_end_rendering() (card S26).
 * @retval CR_RESULT_NULL_DESC `structures` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `count` is 0.
 * @retval CR_RESULT_GPU_INVALID_ACCELERATION_STRUCTURE An entry is NULL (or
 *         destroyed).
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_COMPACTION_REFUSED An entry
 *         wasn't created with allow_compaction or last built with
 *         ALLOW_COMPACTION.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL (or destroyed).
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `buffer` lacks STORAGE or
 *         TRANSFER_DST.
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_ALIGNMENT `offset` is not a
 *         multiple of 8.
 * @retval CR_RESULT_GPU_ACCELERATION_STRUCTURE_RANGE The sizes run past
 *         the end of the buffer.
 * @retval CR_RESULT_OUT_OF_MEMORY The command list's array of addresses
 *         couldn't grow to `count` (D3D12; Vulkan and Metal keep none).
 */
CR_RESULT crgpu_command_list_write_acceleration_structure_compacted_sizes(
    crgpu_command_list cmd,
    const crgpu_acceleration_structure *structures,
    uint32_t count,
    crgpu_buffer buffer,
    uint64_t offset);

/** @brief How a structure is being used, for its barriers. */
typedef uint32_t CRGPU_ACCELERATION_STRUCTURE_ACCESS;
enum {
	/** Not yet used in this submission. A barrier out of it is ordered
	 * after everything earlier submissions on the queue did with the
	 * structure, as a buffer's out of CRGPU_RESOURCE_STATE_COMMON is. */
	CRGPU_ACCELERATION_STRUCTURE_ACCESS_NONE        = 0,
	/** Built, updated, or copied into. */
	CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_WRITE = 1,
	/** Read by a build (a top level's bottom levels, an update's source), a
	 * copy or a size write. */
	CRGPU_ACCELERATION_STRUCTURE_ACCESS_BUILD_READ  = 2,
	/** Read by ray queries in compute and fragment shaders. */
	CRGPU_ACCELERATION_STRUCTURE_ACCESS_TRACE       = 3
};

/** @brief One structure's barrier. */
typedef struct crgpu_acceleration_structure_barrier {
	/** `type` is CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BARRIER; `next`
	 * is NULL. Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The structure. */
	crgpu_acceleration_structure structure;
	/** How it was used before the barrier. */
	CRGPU_ACCELERATION_STRUCTURE_ACCESS access_before;
	/** How it is used after it. */
	CRGPU_ACCELERATION_STRUCTURE_ACCESS access_after;
} crgpu_acceleration_structure_barrier;

/**
 * @brief Records barriers between structures' accesses.
 *
 * Kept apart from crgpu_command_list_pipeline_barrier(): a structure moves between
 * accesses no resource state names. Vulkan one memory barrier from the
 * stages before (the build stage, or compute and fragment shaders) to the
 * stages after; D3D12 a buffer barrier on each structure's buffer,
 * BUILD_RAYTRACING_ACCELERATION_STRUCTURE sync (with a copy's and a size
 * write's; a trace's the shading's), RAYTRACING_ACCELERATION_STRUCTURE_WRITE
 * to _READ access; Metal nothing beyond its own tracking. Void, as crgpu_command_list_pipeline_barrier()
 * is: nothing is recorded if `cmd` is NULL (or destroyed), the device wasn't
 * created with CRGPU_FEATURE_RAY_QUERY, `barriers` is NULL with a count,
 * or an element has a `base` other than
 * {CR_STRUCT_TYPE_GPU_ACCELERATION_STRUCTURE_BARRIER, NULL}, a NULL (or
 * destroyed) structure, or an access that is not one.
 *
 * @param[in] cmd      Command list being recorded, outside a rendering
 *                     pass.
 * @param[in] barriers `count` barriers. Borrowed for the call.
 * @param[in] count    Number of elements of `barriers`; 0 records nothing.
 */
void crgpu_command_list_acceleration_structure_barrier(
    crgpu_command_list cmd,
    const crgpu_acceleration_structure_barrier *barriers,
    uint32_t count);

#endif // CRGPU_EXT_RAY_QUERY

/**
 * @brief Complete configuration descriptor for creating a compute shader
 * pipeline.
 *
 * Simpler than the graphics pipeline desc — no vertex input, rasterizer,
 * blend state, or render pass. Just a single compute stage and its layout.
 */
typedef struct crgpu_compute_pipeline_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC; `next` is NULL (nothing is chained onto
	 * this struct yet). Set by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Compiled compute shader module. Required. */
	crgpu_shader_module compute_module;

	// -----------------------------------------------------------------------
	// Pipeline layout
	// -----------------------------------------------------------------------

	/**
	 * Opaque crgpu_descriptor_set_layout handles, from
	 * crgpu_descriptor_set_layout_create() - declared as void* here
	 * rather than the proper typedef, but each backend casts entries back
	 * to its own internal descriptor-set-layout type, the same as every
	 * other opaque handle in this header. Not a raw native handle of any
	 * specific backend's API.
	 */
	void *descriptor_set_layouts[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS];
	/** Number of valid entries in #descriptor_set_layouts. */
	uint32_t descriptor_set_layout_count;

	/**
	 * The ranges of the push constant block the pipeline's stages read. Only
	 * the first #push_constant_range_count are read.
	 */
	crgpu_push_constant_range_desc push_constant_ranges[CRGPU_MAX_PUSH_CONSTANT_RANGES];
	/** Number of valid entries in #push_constant_ranges. */
	uint32_t push_constant_range_count;

	/** @brief A name for diagnostics, or NULL. Copied, in every build; see
	 * cr_debug_name_set(). */
	const char *debug_name;
} crgpu_compute_pipeline_desc;

/**
 * @brief Creates a compute pipeline.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"), other pipeline creates
 * naming the same modules and layouts included. `desc`, its chain and the
 * modules and layouts it names are read until the call returns, and none of
 * them is destroyed meanwhile. The pipeline needs none of its modules once
 * made (crgpu_shader_module_destroy()); a layout keeps its own rule
 * (crgpu_descriptor_set_layout_destroy()).
 *
 * @param[in]  device       Device to create the pipeline on.
 * @param[in]  desc         Pipeline configuration.
 * @param[out] out_pipeline Receives the new pipeline on success.
 *
 * @retval CR_SUCCESS The pipeline was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `desc->base.type` is not
 *         CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `desc->base.next` is not NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_pipeline` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMPUTE_MODULE `desc->compute_module` is
 *         NULL.
 * @retval CR_RESULT_GPU_TOO_MANY_DYNAMIC_UNIFORM_BUFFERS The first
 *         `desc->descriptor_set_layout_count` layouts have more
 *         CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC bindings together
 *         than CRGPU_ADAPTER_PROPERTIES::max_dynamic_uniform_buffers.
 *         Since 0.7.0 (card A3).
 * @retval CR_RESULT_GPU_SHADER_LAYOUT_MISMATCH On Metal, the module's
 *         argument buffer for a set it reads isn't that set's layout
 *         (crgpu_shader_module_desc, "Every binding of a set"): a binding
 *         of the layout left out, one it doesn't hold, or one of another
 *         type or count. Checked for each of its sets. Not returned by
 *         Vulkan or D3D12.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 *
 * @see crgpu_compute_pipeline_destroy()
 */
CR_RESULT crgpu_compute_pipeline_create(
    crgpu_device device,
    const crgpu_compute_pipeline_desc *desc,
    crgpu_compute_pipeline *out_pipeline);

/**
 * @brief Destroys a compute pipeline.
 *
 * @warning Command lists that dispatch against the pipeline must have
 * finished executing.
 *
 * Thread: may overlap any call on the same device and on the objects made
 * from it except crgpu_device_destroy() (since 0.7.0, card S100; the file's
 * @par Threads, "the device's pipeline-making calls"), but no call using this
 * object.
 *
 * @param[in] pipeline Pipeline to destroy.
 */
void crgpu_compute_pipeline_destroy(crgpu_compute_pipeline pipeline);

/**
 * @brief Reads the descriptor a compute pipeline was created with.
 *
 * @param[in]  pipeline Compute pipeline to query.
 * @param[out] out_desc Receives the pipeline's descriptor.
 *
 * @retval CR_SUCCESS `out_desc` was filled in.
 * @retval CR_RESULT_GPU_INVALID_COMPUTE_PIPELINE `pipeline` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_desc` is NULL.
 */
CR_RESULT crgpu_compute_pipeline_get_desc(
    crgpu_compute_pipeline pipeline,
    crgpu_compute_pipeline_desc *out_desc);

/**
 * @brief Binds a compute pipeline for subsequent crgpu_command_list_dispatch()
 * calls.
 *
 * Compute counterpart of crgpu_command_list_bind_graphics_pipeline(). Bind descriptor sets
 * (crgpu_command_list_bind_compute_descriptor_sets()) or bindless resources after
 * this, then dispatch.
 *
 * Call outside a rendering pass; inside one it records nothing, on every
 * backend. This bind ends any graphics pipeline's binding. What a dispatch
 * reads is stated once, on crgpu_command_list_dispatch().
 *
 * @param[in] cmd      Command list being recorded.
 * @param[in] pipeline Compute pipeline to bind.
 */
void crgpu_command_list_bind_compute_pipeline(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline);

/**
 * @brief Compute-pipeline variant of crgpu_command_list_push_graphics_constants(): pushes
 * constant data to the compute shader of a compute pipeline.
 *
 * Two rules hold on every backend, whatever the graphics API underneath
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
 *
 * Does nothing if `cmd`, `pipeline` or `data` is NULL, `size` is 0, or the
 * pipeline declares no push constant ranges.
 *
 * Maps to: vkCmdPushConstants (Vulkan),
 * ID3D12GraphicsCommandList::SetComputeRoot32BitConstants (D3D12),
 * setBytes:length:atIndex: on the compute encoder (Metal).
 *
 * @param[in] cmd      Command list being recorded.
 * @param[in] pipeline The bound compute pipeline, used to look up the layout.
 * @param[in] offset   Byte offset within the push constant block. A multiple
 *                     of 4.
 * @param[in] size     Number of bytes to update. Must be a non-zero multiple
 *                     of 4, and `offset + size` must lie inside the ranges
 *                     the pipeline declares
 *                     (crgpu_compute_pipeline_desc::push_constant_ranges).
 * @param[in] data     Pointer to `size` bytes of data to push.
 */
void crgpu_command_list_push_compute_constants(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t offset,
    uint32_t size,
    const void *data);

/**
 * @brief Records a compute dispatch against the bound compute pipeline.
 *
 * Maps to: vkCmdDispatch (Vulkan), ID3D12GraphicsCommandList::Dispatch
 * (D3D12), dispatchThreadgroups:threadsPerThreadgroup: (Metal).
 *
 * The group counts are in workgroups, not threads: they match the
 * [numthreads]/local_size declared in the compute shader.
 *
 * What every dispatch reads, on every backend, whatever the graphics API
 * underneath keeps: the compute pipeline, the compute descriptor sets and
 * the compute push constants recorded since the last of
 * crgpu_command_list_begin(), a rendering pass
 * (crgpu_command_list_begin_rendering() to _end_rendering()), a copy, blit
 * or clear outside a pass, a debug label begun or ended outside a pass, an
 * acceleration structure build, copy or compacted-size write, and
 * crgpu_command_list_bind_graphics_pipeline(). The pipeline is checked; a
 * dispatch with none records nothing and returns its code. The sets and
 * push constants are not checked: without them what the dispatch does is
 * undefined. So after any of those events, bind again (a cost on backends
 * that would have kept the state, paid for one behaviour everywhere).
 *
 * Each group count is at most 65535, checked; a 0 in any records nothing
 * and returns CR_SUCCESS, after every check.
 *
 * @param[in] cmd           Command list being recorded: of a DIRECT or
 *                          COMPUTE allocator, outside a rendering pass.
 * @param[in] group_count_x Number of workgroups in X, at most 65535.
 * @param[in] group_count_y Number of workgroups in Y, at most 65535.
 * @param[in] group_count_z Number of workgroups in Z, at most 65535.
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS Recorded, or a count is 0.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         BUNDLE allocator.
 * @retval CR_RESULT_GPU_COMMAND_INSIDE_RENDERING A pass is open on `cmd`.
 * @retval CR_RESULT_GPU_NO_COMPUTE_PIPELINE No compute pipeline is bound by
 *         the rule above.
 * @retval CR_RESULT_GPU_DISPATCH_GROUP_COUNT A count is above 65535.
 */
CR_RESULT crgpu_command_list_dispatch(
    crgpu_command_list cmd,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z);

/**
 * @brief The three group counts an indirect dispatch reads
 * (crgpu_command_list_dispatch_indirect()).
 *
 * Bit for bit VkDispatchIndirectCommand, D3D12_DISPATCH_ARGUMENTS and
 * MTLDispatchThreadgroupsIndirectArguments: a shader writes these 12 bytes
 * and any backend reads them as they are. Counts in workgroups, as
 * crgpu_command_list_dispatch() takes them: each at most 65535, and a 0 in
 * any dispatches nothing.
 */
/* Frozen: read by the GPU, so its layout is the GPU's. It never changes; a new need gets a new type. */
typedef struct crgpu_dispatch_indirect_args {
	/** Workgroups in X. */
	uint32_t group_count_x;
	/** Workgroups in Y. */
	uint32_t group_count_y;
	/** Workgroups in Z. */
	uint32_t group_count_z;
} crgpu_dispatch_indirect_args;

/**
 * @brief Records a compute dispatch against the bound compute pipeline
 * whose group counts the GPU reads, when the dispatch runs, from a
 * crgpu_dispatch_indirect_args in a buffer.
 *
 * The rules of crgpu_command_list_dispatch() hold for the counts read
 * (each at most 65535, a 0 dispatching nothing; not checked, being the
 * GPU's to read) and for the bound state (the pipeline checked).
 * The caller writes the arguments before the dispatch runs and moves the
 * buffer to CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT
 * (crgpu_command_list_pipeline_barrier()) after a GPU write; a buffer of
 * CRGPU_MEMORY_KIND_UPLOAD is readable so from creation. The threadgroup's
 * size is the bound pipeline's compute module's
 * (crgpu_shader_module_desc::workgroup_size), as for a direct dispatch.
 * Carrottus GPU never reads, clamps or rewrites the counts.
 *
 * Maps to: vkCmdDispatchIndirect (Vulkan); ExecuteIndirect with a command
 * signature of one D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH, made with the
 * device (D3D12); dispatchThreadgroupsWithIndirectBuffer:
 * indirectBufferOffset:threadsPerThreadgroup: (Metal).
 *
 * @param[in] cmd    Command list being recorded: of a DIRECT or COMPUTE
 *                   allocator, outside a rendering pass.
 * @param[in] buffer The buffer holding the arguments, created with
 *                   CRGPU_BUFFER_USAGE_INDIRECT. Borrowed: it lives until
 *                   the list's submission has finished.
 * @param[in] offset Byte offset of the arguments: a multiple of 4, with the
 *                   12 bytes from it within the buffer's size.
 *
 * Checked in this order, on every backend; a refused call records nothing:
 * @retval CR_SUCCESS The dispatch was recorded.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_BUFFER `buffer` is NULL (or, in Debug,
 *         destroyed).
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE `cmd` is of a COPY or
 *         BUNDLE allocator.
 * @retval CR_RESULT_GPU_COMMAND_INSIDE_RENDERING A rendering pass is open
 *         on `cmd`.
 * @retval CR_RESULT_GPU_NO_COMPUTE_PIPELINE No compute pipeline is bound
 *         by crgpu_command_list_dispatch()'s rule.
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `buffer` wasn't created with
 *         CRGPU_BUFFER_USAGE_INDIRECT.
 * @retval CR_RESULT_GPU_INDIRECT_OFFSET_ALIGNMENT `offset` is not a
 *         multiple of 4.
 * @retval CR_RESULT_GPU_INDIRECT_RANGE `offset` is past the buffer's size,
 *         or fewer than 12 bytes of it follow `offset`.
 */
CR_RESULT crgpu_command_list_dispatch_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset);

// ============================================================================
//  Image <-> Buffer Copies
//  Maps to: vkCmdCopyImageToBuffer / vkCmdCopyBufferToImage (Vulkan)
// ============================================================================

/**
 * @brief Describes a rectangular texel region and target mip/layer used for a
 * copy between an image and a buffer.
 *
 * Maps to Vulkan's VkBufferImageCopy / D3D12's PlacedFootprint region.
 *
 * Every texel count is in texels, as VkBufferImageCopy has them, and the
 * buffer is laid out in the format's texel blocks
 * (crgpu_format_get_texel_block(); one texel for an uncompressed format).
 * For a format whose block is larger than one texel (block-compressed, or a
 * packed 4:2:2 one):
 *  - `image_x` and `image_y` are multiples of the block's width and height;
 *  - `width` is a multiple of the block's width, or reaches the level's right
 *    edge (`image_x` + `width` is the level's width); `height` the same with
 *    the block's height and the bottom edge. So the last level of a chain, 1
 *    x 1 texels, is copied as its one block with a `width` and `height` of 1;
 *  - `buffer_row_length`, when not 0, is a multiple of the block's width, and
 *    `buffer_image_height`, when not 0, of its height.
 *
 * In the buffer, a row is a row of blocks, ceil(width / block width) blocks
 * of the block's bytes (the row length `buffer_row_length`, or `width` when it
 * is 0), and an image is ceil(height / block height) such rows (`buffer_image_height`,
 * or `height` when it is 0), from `buffer_offset`. `depth` is 1 and `image_z` 0
 * for a block-compressed format, whose images are 2D.
 *
 * For every format, the rules each backend's API needs, stated once and
 * checked by both copies:
 *  - `array_layer_count` and `depth` are at least 1;
 *  - `buffer_row_length`, when not 0, is at least the region's width in
 *    whole blocks (ceil(width / block width) blocks), and
 *    `buffer_image_height`, when not 0, at least its height in whole rows of
 *    blocks: a buffer's rows and images never overlap (since 0.4.0);
 *  - with `depth` above 1, `buffer_image_height` is 0 or the region's
 *    height: a 3D copy's slices follow each other with no rows between
 *    them, the one layout every backend lays out the same way (D3D12 has no
 *    slice pitch of its own). A 2D array's layers, and a 3D copy of one
 *    slice, take any image height at least the region's (since 0.4.0);
 *  - the row pitch the copy implies is a multiple of
 *    crgpu_image_get_buffer_copy_row_pitch_alignment(), and at most
 *    2^31 - 1 bytes (since 0.4.0), and the pitch
 *    crgpu_image_get_buffer_copy_size() gives always is;
 *  - with `array_layer_count` above 1, layer i starts at `buffer_offset` plus
 *    i times the layer's bytes (the row pitch times the image's rows of
 *    blocks times `depth`), and each such start is a multiple of
 *    crgpu_image_get_buffer_copy_offset_alignment(), as `buffer_offset` is
 *    (D3D12 places each layer's footprint at its own 512-byte-aligned
 *    offset; one copy per layer meets it whatever the layer's size);
 *  - the bytes the region covers, from `buffer_offset` to the end of its last
 *    row of its last layer, lie within the buffer's size.
 */
/* Frozen: a copy region, passed in arrays. It never changes; a new need gets a new type. */
typedef struct crgpu_image_buffer_copy_desc {
	/** Byte offset into the buffer where this region starts (or is read
	 * from): a multiple of crgpu_image_get_buffer_copy_offset_alignment(). */
	uint64_t buffer_offset;

	/**
	 * Row length in texels, used to interpret the buffer's layout. Pass 0
	 * for tightly packed rows (== region width, rounded up to whole blocks
	 * for a block format); otherwise a multiple of the block's width, at
	 * least the region's width rounded up to whole blocks.
	 */
	uint32_t buffer_row_length;

	/**
	 * Image height in texels, used to interpret the buffer's 2D/3D layout:
	 * the rows from one layer's start (or one 3D slice's) to the next. Pass
	 * 0 for tightly packed rows (== region height, rounded up to whole
	 * blocks for a block format); otherwise a multiple of the block's
	 * height, at least the region's height rounded up to whole blocks, and
	 * with `depth` above 1 exactly the region's height.
	 */
	uint32_t buffer_image_height;

	/** Mip level of the image being copied. */
	uint32_t mip_level;

	/** Starting array layer of the image being copied. */
	uint32_t base_array_layer;

	/** Number of array layers to copy. */
	uint32_t array_layer_count;

	/** Texel-space offset into the image where the region begins: x. */
	uint32_t image_x, /** y. */ image_y, /** z. */ image_z;

	/** Texel-space size of the copied region: width. */
	uint32_t width, /** Height. */ height, /** Depth. */ depth;
} crgpu_image_buffer_copy_desc;

/**
 * @brief Records a copy of `size` bytes from one buffer to another.
 *
 * `src_buffer` must have been created with CRGPU_BUFFER_USAGE_TRANSFER_SRC,
 * `dst_buffer` with CRGPU_BUFFER_USAGE_TRANSFER_DST. The caller is
 * responsible for any pipeline barrier `dst_buffer` needs after the copy
 * before a later stage reads or writes it (see crgpu_command_list_pipeline_barrier()).
 * This call orders nothing. Two writes into the same bytes of `dst_buffer`
 * need an entry from CRGPU_RESOURCE_STATE_COPY_DEST to COPY_DEST between
 * them unless the caller waited for the first:
 * crgpu_command_list_pipeline_barrier() says when. To use `dst_buffer` in
 * the same submission as the copy, move it into
 * CRGPU_RESOURCE_STATE_COPY_DEST before the copy and into the state it is
 * used in after.
 *
 * The primary use is writing data into a CRGPU_MEMORY_KIND_DEVICE buffer,
 * which is never mapped: create a CRGPU_MEMORY_KIND_UPLOAD staging buffer
 * with CRGPU_BUFFER_USAGE_TRANSFER_SRC, map it, write the data, flush and
 * unmap, then copy from the staging buffer into the device buffer with this
 * call. Reading one back is the same the other way, into a
 * CRGPU_MEMORY_KIND_READBACK buffer.
 *
 * Maps to: vkCmdCopyBuffer (Vulkan), CopyBufferRegion (D3D12),
 * copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size: (Metal).
 *
 * @param[in] cmd        Command list being recorded.
 * @param[in] src_buffer Buffer to read bytes from.
 * @param[in] dst_buffer Buffer to write bytes into.
 * @param[in] src_offset Byte offset into `src_buffer` to start reading at.
 * @param[in] dst_offset Byte offset into `dst_buffer` to start writing at.
 * @param[in] size       Number of bytes to copy.
 */
void crgpu_command_list_copy_buffer(
    crgpu_command_list cmd,
    crgpu_buffer src_buffer,
    crgpu_buffer dst_buffer,
    uint64_t src_offset,
    uint64_t dst_offset,
    uint64_t size);

/**
 * @brief Records a copy from an image subresource region into a buffer.
 *
 * Checks its arguments before it records anything, in parameter order; a
 * refused call records nothing. A destroyed handle is refused as a null one.
 * `desc` is read during the call only. The image must be in
 * CRGPU_IMAGE_LAYOUT_TRANSFER_SRC (not checked: the layout is the caller's
 * to track). Use crgpu_image_get_buffer_copy_size() to size the destination
 * buffer first.
 *
 * This call orders nothing. Two writes into the same bytes of `dst_buffer`
 * need an entry from CRGPU_RESOURCE_STATE_COPY_DEST to COPY_DEST between
 * them unless the caller waited for the first:
 * crgpu_command_list_pipeline_barrier() says when.
 *
 * Maps to: vkCmdCopyImageToBuffer (Vulkan), CopyTextureRegion (D3D12),
 * copyFromTexture:toBuffer: (Metal).
 *
 * @param[in] cmd        Command list being recorded.
 * @param[in] src_image  Image to read texel data from.
 * @param[in] dst_buffer Buffer that receives the copied bytes.
 * @param[in] desc       Region, offset and subresource to copy.
 *
 * @retval CR_SUCCESS The copy was recorded.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_LIST `cmd` is NULL.
 * @retval CR_RESULT_GPU_INVALID_IMAGE `src_image` is NULL.
 * @retval CR_RESULT_GPU_INVALID_BUFFER `dst_buffer` is NULL.
 * @retval CR_RESULT_NULL_DESC `desc` is NULL.
 * @retval CR_RESULT_GPU_INVALID_FORMAT The image's format has no texel
 *         block (crgpu_format_get_texel_block()), so no copy of it has a
 *         known layout.
 * @retval CR_RESULT_GPU_INVALID_IMAGE_USAGE `src_image` wasn't created with
 *         CRGPU_IMAGE_USAGE_TRANSFER_SRC.
 * @retval CR_RESULT_GPU_INVALID_BUFFER_USAGE `dst_buffer` wasn't created
 *         with CRGPU_BUFFER_USAGE_TRANSFER_DST.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS The region isn't within the
 *         image: `mip_level` past its levels, the layers past its layers or
 *         `array_layer_count` 0, a size of 0 (`depth` included), or the
 *         region past the level's width, height or depth; or it breaks the
 *         block's rules (crgpu_image_buffer_copy_desc). Then, after the
 *         three results below: `buffer_offset` isn't a multiple of the copy
 *         offset alignment; or the row pitch isn't a multiple of the row
 *         pitch alignment, or is above 2^31 - 1 bytes (since 0.4.0); or a
 *         later layer's start isn't a multiple of the offset alignment; or
 *         the bytes the region covers run past the buffer's size. Checked
 *         in that order, each its own check.
 * @retval CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT
 *         `desc->buffer_row_length` is not 0 and is fewer blocks than the
 *         region's width in whole blocks. Since 0.4.0.
 * @retval CR_RESULT_GPU_COPY_IMAGE_HEIGHT_TOO_SHORT
 *         `desc->buffer_image_height` is not 0 and is fewer rows of blocks
 *         than the region's height in whole blocks. Since 0.4.0.
 * @retval CR_RESULT_GPU_COPY_SLICE_PITCH_NOT_SUPPORTED
 *         `desc->depth` is above 1 and `desc->buffer_image_height` is above
 *         `desc->height`: slices with rows between them, which not every
 *         backend can lay out. Checked after the region's checks and before
 *         the offset's. Since 0.4.0.
 *
 * Since 0.4.0 it returns a result (it returned nothing before).
 */
CR_RESULT crgpu_command_list_copy_image_to_buffer(
    crgpu_command_list cmd,
    crgpu_image src_image,
    crgpu_buffer dst_buffer,
    const crgpu_image_buffer_copy_desc *desc);

/**
 * @brief Records a copy of buffer bytes into an image subresource region.
 * Used for texture uploads.
 *
 * As crgpu_command_list_copy_image_to_buffer(): checks first, records
 * nothing on a refusal. The image must be in
 * CRGPU_IMAGE_LAYOUT_TRANSFER_DST. Use crgpu_image_get_buffer_copy_size()
 * for the expected source row pitch and total size.
 *
 * This call orders nothing. Two writes into the same texels of `dst_image`
 * need a barrier from CRGPU_IMAGE_LAYOUT_TRANSFER_DST to TRANSFER_DST over
 * their mip level and layers between them
 * (crgpu_command_list_image_barrier_subresource()) unless the caller waited
 * for the first: crgpu_command_list_pipeline_barrier() says when.
 *
 * Maps to: vkCmdCopyBufferToImage (Vulkan), CopyTextureRegion (D3D12),
 * copyFromBuffer:toTexture: (Metal).
 *
 * @param[in] cmd        Command list being recorded.
 * @param[in] src_buffer Buffer to read bytes from.
 * @param[in] dst_image  Image to write texel data into.
 * @param[in] desc       Region, offset and subresource to copy.
 *
 * @return As crgpu_command_list_copy_image_to_buffer(), with
 *         CR_RESULT_GPU_INVALID_BUFFER for `src_buffer`,
 *         CR_RESULT_GPU_INVALID_IMAGE for `dst_image`, and the usages
 *         CRGPU_BUFFER_USAGE_TRANSFER_SRC on `src_buffer` and
 *         CRGPU_IMAGE_USAGE_TRANSFER_DST on `dst_image`: after the handles
 *         and `desc`, the image's format, then the usages in parameter order
 *         (the buffer's, then the image's), then the region as listed there,
 *         CR_RESULT_GPU_COPY_ROW_LENGTH_TOO_SHORT,
 *         CR_RESULT_GPU_COPY_IMAGE_HEIGHT_TOO_SHORT and
 *         CR_RESULT_GPU_COPY_SLICE_PITCH_NOT_SUPPORTED included in the same
 *         place. Since 0.4.0 it returns a result (it returned nothing
 *         before).
 */
CR_RESULT crgpu_command_list_copy_buffer_to_image(
    crgpu_command_list cmd,
    crgpu_buffer src_buffer,
    crgpu_image dst_image,
    const crgpu_image_buffer_copy_desc *desc);

/**
 * @brief Computes the buffer row pitch and total size needed to receive (or
 * supply) a copy of an image mip level.
 *
 * A row is a row of blocks (crgpu_format_get_texel_block()), so the row
 * pitch is at least ceil(level width / block width) times the block's
 * bytes, and the total covers ceil(level height / block height) rows a
 * layer of depth 1. D3D12's row pitch is that rounded up to a multiple of
 * 256 bytes that is also whole blocks (a multiple of 256 for a block of 1,
 * 2, 4, 8 or 16 bytes; of 768 for a 12-byte texel, R32G32B32); Vulkan's and Metal's is that,
 * tight. Either is a multiple of
 * crgpu_image_get_buffer_copy_row_pitch_alignment(), so the caller can
 * allocate a correctly sized staging buffer without hardcoding backend
 * rules. The row length a copy then takes, in texels, is
 * `row_pitch / block bytes * block width`.
 *
 * Does nothing if `image` is NULL. Writes 0 to both outputs for an image
 * whose format has no texel block (a planar format), which no copy takes.
 *
 * @param[in]  image          Image the copy targets.
 * @param[in]  mip_level      Mip level being copied.
 * @param[out] out_row_pitch  Receives the aligned row pitch, in bytes: one
 *                            row of blocks.
 * @param[out] out_total_size Receives the required buffer size, in bytes,
 *                            for one layer of the level.
 */
void crgpu_image_get_buffer_copy_size(
    crgpu_image image,
    uint32_t mip_level,
    uint64_t *out_row_pitch,
    uint64_t *out_total_size);

/**
 * @brief Gives the alignment the buffer offset of a copy between a buffer
 * and an image must have.
 *
 * crgpu_image_buffer_copy_desc::buffer_offset of a copy to or from `image`
 * must be a multiple of the value returned, so a caller that places several
 * copies in one buffer knows where each may start. The value is the
 * requirement and no more: an offset of 0 always meets it.
 *
 * With several layers in one copy, each layer's start is a multiple of it
 * too (crgpu_image_buffer_copy_desc).
 *
 * It depends on the image's format and the graphics API, and is not always a
 * power of two (a 12-byte texel can give 12): the texel block's bytes on
 * Metal, the least common multiple of the block's bytes and 4 on Vulkan,
 * 512 on D3D12.
 *
 * @param[in]  image         Image the copy reads or writes.
 * @param[out] out_alignment Receives the alignment, in bytes.
 *
 * @retval CR_SUCCESS `out_alignment` was written.
 * @retval CR_RESULT_GPU_INVALID_IMAGE `image` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_alignment` is NULL.
 * @retval CR_RESULT_GPU_INVALID_FORMAT The image's format has no texel
 *         block (crgpu_format_get_texel_block()), so no copy of it has a
 *         known layout.
 */
CR_RESULT crgpu_image_get_buffer_copy_offset_alignment(
    crgpu_image image,
    uint64_t *out_alignment);

/**
 * @brief Gives the multiple a copy's buffer row pitch must be, between a
 * buffer and `image`.
 *
 * A copy's row pitch, in bytes, is ceil(row length / block width) times the
 * block's bytes (crgpu_image_buffer_copy_desc), and must be a multiple of
 * the value returned: 256 on D3D12 (D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
 * the block's bytes on Vulkan and Metal, which any whole number of blocks
 * meets, so a tight row is always taken there. The row pitch
 * crgpu_image_get_buffer_copy_size() gives is always a multiple of it.
 *
 * Thread: as the image's other queries. Since 0.4.0.
 *
 * @param[in]  image         Image the copy reads or writes.
 * @param[out] out_alignment Receives the alignment, in bytes.
 *
 * @retval CR_SUCCESS `out_alignment` was written.
 * @retval CR_RESULT_GPU_INVALID_IMAGE `image` is NULL or destroyed.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_alignment` is NULL.
 * @retval CR_RESULT_GPU_INVALID_FORMAT The image's format has no texel
 *         block, so no copy of it has a known layout.
 */
CR_RESULT crgpu_image_get_buffer_copy_row_pitch_alignment(
    crgpu_image image,
    uint64_t *out_alignment);

// ============================================================================
//  Image Blit
//  Maps to: vkCmdBlitImage (Vulkan)
// ============================================================================

/**
 * @brief Describes a source and destination subresource/region pair for an
 * image blit.
 *
 * Each region is given as two opposite corners (x0,y0,z0)-(x1,y1,z1) rather
 * than an offset+extent, matching Vulkan's VkImageBlit. This is what allows
 * the source and destination regions to be different sizes (the whole point
 * of a blit vs. a plain copy) — most commonly src = mip N at full size, dst =
 * mip N+1 at half size, when generating a mip chain.
 */
/* Frozen: a blit region, passed in arrays. It never changes; a new need gets a new type. */
typedef struct crgpu_image_blit_desc {
	/** Mip level read from. */
	uint32_t src_mip_level;
	/** First array layer read from. */
	uint32_t src_base_array_layer;
	/** Number of array layers read. */
	uint32_t src_array_layer_count;
	/** One corner of the source region, in texels of #src_mip_level: x. */
	uint32_t src_x0, /** y. */ src_y0, /** z. */ src_z0;
	/** The opposite corner of the source region: x. */
	uint32_t src_x1, /** y. */ src_y1, /** z. */ src_z1;

	/** Mip level written to. */
	uint32_t dst_mip_level;
	/** First array layer written to. */
	uint32_t dst_base_array_layer;
	/** Number of array layers written. */
	uint32_t dst_array_layer_count;
	/** One corner of the destination region, in texels of #dst_mip_level: x. */
	uint32_t dst_x0, /** y. */ dst_y0, /** z. */ dst_z0;
	/** The opposite corner of the destination region: x. */
	uint32_t dst_x1, /** y. */ dst_y1, /** z. */ dst_z1;

	/** Filter applied when src and dst region sizes differ. */
	CRGPU_FILTER filter;
} crgpu_image_blit_desc;

/**
 * @brief Records a (possibly scaling) copy between two image regions.
 *
 * Unlike crgpu_command_list_copy_image_to_buffer(), source and destination regions
 * may differ in size; the driver resamples using `desc->filter`. The primary
 * use is mip chain generation: blit mip level N (full size) into mip level
 * N+1 (half size) of the same image, one level pair at a time.
 *
 * `src_image` must be in CRGPU_IMAGE_LAYOUT_TRANSFER_SRC and `dst_image` in
 * CRGPU_IMAGE_LAYOUT_TRANSFER_DST. They may be the same image. Neither image
 * may be in a block-compressed format: no API blits into one, and Vulkan's
 * blit from one depends on format features Carrottus GPU doesn't report.
 *
 * This call orders nothing. Two writes into the same texels of `dst_image`
 * need a barrier from CRGPU_IMAGE_LAYOUT_TRANSFER_DST to TRANSFER_DST over
 * their mip level and layers between them
 * (crgpu_command_list_image_barrier_subresource()) unless the caller waited
 * for the first: crgpu_command_list_pipeline_barrier() says when.
 *
 * Maps to: vkCmdBlitImage (Vulkan). Neither D3D12 nor Metal exposes a direct
 * blit command with filtering equivalent to Vulkan's.
 *
 * @note Not yet implemented by the Metal backend.
 *
 * @param[in] cmd       Command list being recorded.
 * @param[in] src_image Image to read from.
 * @param[in] dst_image Image to write into.
 * @param[in] desc      Source and destination subresources, regions and
 *                      filter.
 */
void crgpu_command_list_blit_image(
    crgpu_command_list cmd,
    crgpu_image src_image,
    crgpu_image dst_image,
    const crgpu_image_blit_desc *desc);

// ============================================================================
//  Rendering
// ============================================================================

/**
 * @brief What happens to an attachment's contents when a rendering pass
 * begins.
 */
typedef uint32_t CRGPU_LOAD_OP;
enum {
	/** Keep the attachment's existing contents. */
	CRGPU_LOAD_OP_LOAD = 0,
	/** Clear to the attachment's clear value before drawing. */
	CRGPU_LOAD_OP_CLEAR,
	/** Contents are undefined; the driver may skip the load entirely. */
	CRGPU_LOAD_OP_DONT_CARE,
};

/**
 * @brief What happens to an attachment's contents when a rendering pass ends.
 */
typedef uint32_t CRGPU_STORE_OP;
enum {
	/** Write the render result back to the attachment. */
	CRGPU_STORE_OP_STORE = 0,
	/** Discard the result; the driver may skip the writeback. */
	CRGPU_STORE_OP_DONT_CARE,
};

/**
 * @brief One color attachment bound for a rendering pass.
 */
/* Frozen: an array element, held by value in crgpu_rendering_begin_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_color_attachment_desc {
	/** The view to render into. */
	crgpu_image_view image_view;

	/** @see CRGPU_LOAD_OP */
	CRGPU_LOAD_OP load_op;
	/** @see CRGPU_STORE_OP */
	CRGPU_STORE_OP store_op;

	/** RGBA clear color; only read when load_op == CRGPU_LOAD_OP_CLEAR. */
	float clear_color[4];
} crgpu_color_attachment_desc;

/**
 * @brief The depth/stencil attachment bound for a rendering pass.
 */
/* Frozen: held by value in crgpu_rendering_begin_desc. It never changes; a new need gets a new type. */
typedef struct crgpu_depth_attachment_desc {
	/** NULL for no depth/stencil attachment. */
	crgpu_image_view image_view;

	/** What happens to the depth values when the pass begins. */
	CRGPU_LOAD_OP depth_load_op;
	/** What happens to the depth values when the pass ends. */
	CRGPU_STORE_OP depth_store_op;
	/** What happens to the stencil values when the pass begins. Ignored
	 *  when the view's format has no stencil. */
	CRGPU_LOAD_OP stencil_load_op;
	/** What happens to the stencil values when the pass ends. Ignored when
	 *  the view's format has no stencil. */
	CRGPU_STORE_OP stencil_store_op;

	/** Only read when depth_load_op == CRGPU_LOAD_OP_CLEAR. */
	float clear_depth;
	/** Only read when stencil_load_op == CRGPU_LOAD_OP_CLEAR. */
	uint32_t clear_stencil;
} crgpu_depth_attachment_desc;

/**
 * @brief Describes the attachments and render area for one rendering pass.
 *
 * Rendering is dynamic: there is no render pass or framebuffer object, and
 * a pipeline is not created against one. The attachments and their load and
 * store operations are given per call, here.
 *
 * Carries no pipeline reference — pipelines are bound mid-pass with
 * crgpu_command_list_bind_graphics_pipeline like any other draw-time state, not tied to a
 * specific render pass object.
 *
 * Maps to `vkCmdBeginRendering` / `vkCmdEndRendering` (Vulkan 1.3, or
 * `VK_KHR_dynamic_rendering`), `ID3D12GraphicsCommandList4::BeginRenderPass`
 * / `EndRenderPass` (D3D12), and a render command encoder made from an
 * `MTLRenderPassDescriptor` (Metal).
 *
 * @todo A Vulkan device without Vulkan 1.3 or `VK_KHR_dynamic_rendering` is
 * not supported: there is no `VkRenderPass` / `VkFramebuffer` path. Card S78
 * (decided 2026-11-30) gives such a device's shape, a render-pass layout and
 * a framebuffer the caller owns, to be drafted for approval; nothing of it
 * is built.
 */
typedef struct crgpu_rendering_begin_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC; `next` is NULL
	 * or a chain of a crgpu_rendering_depth_read_only_desc and a
	 * crgpu_rendering_resolve_desc, each at most once (since 0.7.0). Set
	 * by the caller. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** The color attachments. Only the first #color_attachment_count are read. */
	crgpu_color_attachment_desc color_attachments[CRGPU_MAX_COLOR_ATTACHMENTS];
	/** Number of valid entries in #color_attachments. */
	uint32_t color_attachment_count;

	/** depth_attachment.image_view == NULL means no depth/stencil attachment. */
	crgpu_depth_attachment_desc depth_attachment;

	/**
	 * Left edge of the render area, in pixels. Not read by any backend
	 * yet: the render area starts at 0. Set to 0.
	 */
	int32_t x;
	/**
	 * Top edge of the render area, in pixels. Not read by any backend yet:
	 * the render area starts at 0. Set to 0.
	 */
	int32_t y;

	/** Render area width in pixels. Usually the attachments' width. */
	uint32_t width;

	/** Render area height in pixels. Usually the attachments' height. */
	uint32_t height;

	/**
	 * Number of layers the pass renders to, or 0 for a pass that is not
	 * layered.
	 *
	 * These rules hold on every backend, whatever the graphics API
	 * underneath would also accept:
	 *
	 * - 0: every attachment's view covers one array layer, and every
	 *   primitive is drawn to it. What a shader's layer output does is
	 *   undefined.
	 * - Not 0: the device was created with
	 *   CRGPU_FEATURE_LAYERED_RENDERING, and every attachment's view,
	 *   depth/stencil included, is
	 *   CRGPU_IMAGE_VIEW_TYPE_2D_ARRAY over one mip level and exactly
	 *   this many array layers. 1 is a layered pass of one layer, not the
	 *   same as 0.
	 * - In a layered pass the vertex shader (or the mesh shader, per
	 *   primitive) writes the layer a primitive is drawn to, counted from
	 *   the view's first layer. A primitive whose layer is not written is
	 *   drawn to layer 0; one written as this count or more is undefined.
	 *   No other stage chooses the layer.
	 * - A load operation of CRGPU_LOAD_OP_CLEAR clears every layer, and
	 *   the store operation applies to every layer.
	 * - The image layout each attachment must be in applies to every layer
	 *   its view covers.
	 *
	 * Maps to `VkRenderingInfo::layerCount` (1 for a pass that is not
	 * layered) and the `Layer` built-in (Vulkan), the array size of the
	 * render target and depth stencil views and
	 * `SV_RenderTargetArrayIndex` (D3D12), and
	 * `MTLRenderPassDescriptor.renderTargetArrayLength` and
	 * `[[render_target_array_index]]` (Metal).
	 */
	uint32_t layer_count;

	/**
	 * Set true only if a bundle (CRGPU_COMMAND_LIST_TYPE_BUNDLE, see
	 * CRGPU_EXT_BUNDLES) will be executed via crgpu_command_list_execute_bundle
	 * inside this rendering pass. Required on Vulkan, where secondary
	 * command buffers may only be recorded into a scope that was opened
	 * with VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT — Carrottus
	 * never infers this from whether a bundle happens to get executed
	 * later, since the caller always knows this decision up front and
	 * Carrottus does not guess on the caller's behalf. No-op on backends
	 * without a bundle/secondary-command-buffer distinction.
	 */
	bool will_execute_bundles;

	/**
	 * A timestamp set the pass writes two timestamps into: one as its
	 * first work starts and one as its last work ends, or NULL for none.
	 * The set was created for the queue the command list is submitted on,
	 * and both entries were reset since they were last written
	 * (crgpu_command_list_reset_timestamps()). See "Timestamps".
	 */
	crgpu_timestamp_set timestamp_set;
	/** The entry written as the pass starts. Read only with #timestamp_set. */
	uint32_t timestamp_begin_index;
	/**
	 * The entry written as the pass ends, at crgpu_command_list_end_rendering().
	 * Not #timestamp_begin_index. Read only with #timestamp_set.
	 */
	uint32_t timestamp_end_index;
} crgpu_rendering_begin_desc;

/**
 * @brief Chained onto crgpu_rendering_begin_desc: the pass's depth/stencil
 * attachment is read-only, in depth, stencil or both, so a shader may
 * sample what the pass tests against (card A11). Since 0.7.0.
 *
 * Without it the depth/stencil attachment is tested and written, in
 * CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, as before 0.7.0.
 * With it, these rules hold on every backend:
 *
 * - The attachment's image is in `depth_attachment_layout` when the pass
 *   begins (the caller's barrier), and stays in it for the pass.
 * - A read-only aspect's contents are kept: its load operation is
 *   CRGPU_LOAD_OP_LOAD and its store operation CRGPU_STORE_OP_STORE
 *   (crgpu_rendering_begin_desc::depth_attachment).
 * - A draw whose pipeline writes a read-only aspect (depth_write_enable
 *   with the depth read-only; a stencil state
 *   (crgpu_graphics_pipeline_stencil_desc) whose write mask is not 0 and
 *   one of whose operations is not CRGPU_STENCIL_OP_KEEP, with the
 *   stencil read-only) draws something undefined. Carrottus GPU doesn't
 *   check it at the draw (a `void` call, with no message callback yet,
 *   card S2); Vulkan's validation layer reports it.
 * - A shader samples the aspect through a view of the image written into
 *   its set with `depth_attachment_layout` as the descriptor's image
 *   layout (CRGPU_IMAGE_USAGE_SAMPLED needed, as for any sampled image).
 *
 * Maps to: `VkRenderingAttachmentInfo::imageLayout` of the depth and
 * stencil attachments, a read-only aspect's store as
 * `VK_ATTACHMENT_STORE_OP_NONE` (nothing written, contents kept) (Vulkan);
 * a depth-stencil view made with `D3D12_DSV_FLAG_READ_ONLY_DEPTH` and/or
 * `_READ_ONLY_STENCIL` and the read-only aspect's beginning and ending
 * access `PRESERVE` (D3D12); the attachment as in any pass, its load
 * action `MTLLoadActionLoad` and store action `MTLStoreActionStore`
 * (Metal, which samples a texture its pass doesn't write).
 */
typedef struct crgpu_rendering_depth_read_only_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC; `next`
	 * is the rest of crgpu_rendering_begin_desc's chain. Set by the caller.
	 * See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/**
	 * The layout the depth/stencil attachment is in for the pass:
	 * - CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY: every aspect read-only.
	 * - CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT: depth
	 *   read-only, stencil tested and written. A format with both aspects.
	 * - CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY: depth tested
	 *   and written, stencil read-only. A format with both aspects.
	 * No other value.
	 */
	CRGPU_IMAGE_LAYOUT depth_attachment_layout;
} crgpu_rendering_depth_read_only_desc;

/**
 * @brief Chained onto crgpu_rendering_begin_desc: the pass's multisampled
 * attachments are resolved, at its end, into single-sampled images (card
 * A4). Since 0.7.0.
 *
 * Without it nothing is resolved. With it, these rules hold on every
 * backend:
 *
 * - A colour attachment with a resolve view is averaged into it at the end
 *   of the pass. Its own store operation still decides whether its samples
 *   are kept (CRGPU_STORE_OP_STORE) or discarded
 *   (CRGPU_STORE_OP_DONT_CARE, which a transient attachment uses).
 * - The depth attachment with a resolve view has its depth resolved into
 *   it by crgpu_rendering_resolve_desc::depth_resolve_mode. Only a depth format with no stencil aspect
 *   is resolved.
 * - A resolve view's image is single sampled, of the attachment's view's
 *   format and size, and made with the attachment's usage
 *   (CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, or
 *   CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT for depth); it is in the
 *   attachment's layout (CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, or
 *   CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) when the pass
 *   begins, and its contents in the pass's render area are the resolve's
 *   when it ends. What a shader of the pass reads of it is undefined.
 * - The pass is not layered (crgpu_rendering_begin_desc::layer_count 0).
 *
 * Maps to `VkRenderingAttachmentInfo::resolveMode`, `resolveImageView` and
 * `resolveImageLayout` (`VK_RESOLVE_MODE_AVERAGE_BIT` for colour) (Vulkan);
 * an ending access of `D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE`, its
 * `PreserveResolveSource` from the store operation, the resolve image
 * moved to `D3D12_BARRIER_LAYOUT_RESOLVE_DEST` for the pass and back after
 * it (D3D12); `resolveTexture` with `MTLStoreActionMultisampleResolve` or
 * `MTLStoreActionStoreAndMultisampleResolve`, and for depth the
 * `depthResolveFilter` (Metal).
 */
typedef struct crgpu_rendering_resolve_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_RENDERING_RESOLVE_DESC; `next` is the
	 * rest of crgpu_rendering_begin_desc's chain. Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** For each colour attachment, in its order, the view it resolves
	 * into, or NULL for none. Only the first
	 * crgpu_rendering_begin_desc::color_attachment_count are read. */
	crgpu_image_view color_resolve_views[CRGPU_MAX_COLOR_ATTACHMENTS];
	/** The view the depth attachment resolves into, or NULL for none. */
	crgpu_image_view depth_resolve_view;
	/** How depth is resolved: exactly one CRGPU_RESOLVE_MODE_* bit, one of
	 * the adapter's CRGPU_ADAPTER_PROPERTIES::depth_resolve_modes. Read
	 * only with #depth_resolve_view. */
	CRGPU_RESOLVE_MODES depth_resolve_mode;
} crgpu_rendering_resolve_desc;

/**
 * @brief Begins a rendering pass, binding the color and optional
 * depth/stencil attachments and issuing their load operations.
 *
 * Must be matched with crgpu_command_list_end_rendering() before submitting. Bind a
 * pipeline with crgpu_command_list_bind_graphics_pipeline() after this call, not before.
 * The pass starts with no viewport and no scissor rectangle: set both after
 * this call and before the pass's first draw (the rule on
 * crgpu_command_list_set_viewports()).
 *
 * Nothing is recorded if, checked in this order:
 * - `desc->base.type` is not CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC, or
 *   its chain holds a struct of any type but
 *   CR_STRUCT_TYPE_GPU_RENDERING_DEPTH_READ_ONLY_DESC and (since 0.7.0)
 *   CR_STRUCT_TYPE_GPU_RENDERING_RESOLVE_DESC, or one of them twice (see
 *   CR_STRUCT_BASE);
 * - since 0.7.0, with a crgpu_rendering_depth_read_only_desc chained: the
 *   pass has no depth/stencil attachment
 *   (`desc->depth_attachment.image_view` is NULL); its
 *   `depth_attachment_layout` is none of the three it names; it is one of
 *   the two mixed layouts and the view's image's format has no stencil;
 *   or a read-only aspect's load operation is not CRGPU_LOAD_OP_LOAD or
 *   its store operation not CRGPU_STORE_OP_STORE (depth's first, then
 *   stencil's, which is read only for a format with stencil);
 * - since 0.7.0 (card A4), the attachments' images (colour in order, then
 *   depth) don't all have one sample count (crgpu_image_multisample_desc);
 * - since 0.7.0, with a crgpu_rendering_resolve_desc chained, in this
 *   order: `desc->layer_count` is not 0; then for each of the first
 *   `desc->color_attachment_count` colour attachments with a resolve view,
 *   in order: the attachment's image has one sample, the resolve view's
 *   image more than one, the two views' formats differ, the two images'
 *   sizes at the views' mip levels differ, the resolve image lacks
 *   CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT, or the format lacks
 *   CRGPU_FORMAT_CAPABILITY_RESOLVE on the device's adapter; then with a
 *   depth resolve view: the pass has no depth attachment, a
 *   crgpu_rendering_depth_read_only_desc is chained, the depth format has
 *   a stencil aspect, `depth_resolve_mode` is not exactly one bit of the
 *   adapter's CRGPU_ADAPTER_PROPERTIES::depth_resolve_modes, then the
 *   sample counts, formats, sizes and usage
 *   (CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT) as for colour.
 *
 * @param[in] cmd  Command list being recorded.
 * @param[in] desc Attachments and render area.
 */
void crgpu_command_list_begin_rendering(
    crgpu_command_list cmd,
    const crgpu_rendering_begin_desc *desc);

/**
 * @brief Ends the current rendering pass, issuing the attachments' store
 * operations.
 *
 * @param[in] cmd Command list being recorded.
 */
void crgpu_command_list_end_rendering(crgpu_command_list cmd);

/**
 * @brief Clears a single color attachment to a solid color.
 *
 * Wraps crgpu_command_list_begin_rendering() / crgpu_command_list_end_rendering() with
 * load_op == CLEAR and no draws; no pipeline is required. The attachment must
 * already be in CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL (see
 * crgpu_command_list_image_barrier()).
 *
 * @param[in] cmd        Command list being recorded.
 * @param[in] attachment View to clear.
 * @param[in] r          Red component of the clear color.
 * @param[in] g          Green component of the clear color.
 * @param[in] b          Blue component of the clear color.
 * @param[in] a          Alpha component of the clear color.
 * @param[in] width      Attachment width in pixels.
 * @param[in] height     Attachment height in pixels.
 */
void crgpu_command_list_clear_color_attachment(
    crgpu_command_list cmd,
    crgpu_image_view attachment,
    float r,
    float g,
    float b,
    float a,
    uint32_t width,
    uint32_t height);

/**
 * @brief Clears a depth/stencil attachment.
 *
 * Wraps crgpu_command_list_begin_rendering() / crgpu_command_list_end_rendering() with no
 * draws; no pipeline is required. The attachment must already be in
 * CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL (see
 * crgpu_command_list_image_barrier()).
 *
 * @param[in] cmd           Command list being recorded.
 * @param[in] attachment    Depth/stencil view to clear.
 * @param[in] clear_depth   Whether to clear the depth aspect.
 * @param[in] clear_stencil Whether to clear the stencil aspect.
 * @param[in] depth         Depth clear value (typically 1.0f).
 * @param[in] stencil       Stencil clear value (typically 0).
 * @param[in] width         Attachment width in pixels.
 * @param[in] height        Attachment height in pixels.
 */
void crgpu_command_list_clear_depth_attachment(
    crgpu_command_list cmd,
    crgpu_image_view attachment,
    bool clear_depth,
    bool clear_stencil,
    float depth,
    uint32_t stencil,
    uint32_t width,
    uint32_t height);

// ============================================================================
//  Bundles
// ============================================================================

/**
 * @brief 1 when the compiled-in backend implements bundles and this section
 * is declared, 0 when it is compiled out.
 *
 * A bundle is a command list made from a CRGPU_COMMAND_LIST_TYPE_BUNDLE
 * allocator (crgpu_command_allocator_desc::type). It records a fixed
 * sequence of pipeline, descriptor and draw state once, and is replayed
 * unchanged from inside a crgpu_command_list_begin_rendering() /
 * crgpu_command_list_end_rendering() scope of a direct command list, as often as
 * wanted, with nothing recorded again. It draws into the attachments of the
 * direct list's pass and never begins or ends rendering itself.
 *
 * Two rules hold on every backend, whatever the graphics API inherits:
 *
 * - A bundle draws with one viewport and one scissor rectangle, named when
 *   it is recorded (crgpu_bundle_inheritance_desc), and the direct list
 *   has set the same two at index 0 since its pass began
 *   (crgpu_command_list_set_viewports()) when it executes the bundle. A bundle
 *   never calls crgpu_command_list_set_viewports() or
 *   crgpu_command_list_set_scissor_rects(): D3D12 refuses both in a bundle and
 *   takes them from the direct list; a Vulkan secondary command buffer
 *   inherits neither and is given them when its recording begins.
 * - After crgpu_command_list_execute_bundle(), the direct list's pipeline, vertex
 *   and index buffers, descriptor sets, push constants, viewport and scissor
 *   rectangle are undefined until set again: D3D12 leaves the bundle's in
 *   place and Vulkan leaves none.
 *
 * Maps to `ID3D12GraphicsCommandList::ExecuteBundle` (D3D12) and to
 * `vkCmdExecuteCommands` over a secondary command buffer (Vulkan).
 *
 * 1 when the backend compiled into this build implements bundles, 0
 * otherwise. It says nothing about any GPU, and needs no feature bit: every
 * Vulkan and D3D12 GPU records bundles. It is 0 on Metal, which has nothing to
 * record once and replay: a command buffer and its encoders are used once.
 * That is a gap in what the API can do, so the section is compiled out there
 * and not emulated.
 */
#if CRGPU_COMPILE_VULKAN_API || CRGPU_COMPILE_D3D12_API
#define CRGPU_EXT_BUNDLES 1
#else
#define CRGPU_EXT_BUNDLES 0
#endif

// ============================================================================
//  Debug labels
// ============================================================================

/**
 * @brief Opens a labelled region of a command list, for a capture or
 * profiling tool to show.
 *
 * A label changes nothing the GPU does. Where no tool reads it, or the
 * graphics API offers no way to record it, the call does nothing.
 *
 * Two rules hold on every backend:
 *
 * - Regions nest. crgpu_command_list_end_debug_label() closes the region opened
 *   last, and every region opened in a command list is closed in it.
 * - A region opened inside a rendering pass closes inside the same pass,
 *   and one opened outside every pass closes outside every pass, with any
 *   pass inside it wholly inside it.
 *
 * Vulkan: `vkCmdBeginDebugUtilsLabelEXT`, when the instance has
 * `VK_EXT_debug_utils` (crgpu_instance_create() enables it wherever the
 * Vulkan loader offers it). D3D12: `BeginEvent` in PIX's ANSI encoding.
 * Metal: `pushDebugGroup:` on the render encoder inside a pass and on the
 * command buffer outside one.
 *
 * @param[in] cmd   Command list being recorded.
 * @param[in] label Null-terminated text. Only read during the call. NULL is
 *                  taken as an empty label, so the region still opens.
 */
void crgpu_command_list_begin_debug_label(
    crgpu_command_list cmd,
    const char *label);

/**
 * @brief Closes the region crgpu_command_list_begin_debug_label() opened last.
 *
 * @param[in] cmd Command list being recorded.
 */
void crgpu_command_list_end_debug_label(crgpu_command_list cmd);

// ============================================================================
//  Timestamps
// ============================================================================

/**
 * @brief Creates a set of GPU timestamps, written as rendering passes start
 * and end.
 *
 * A timestamp is written only at the start and the end of a rendering pass
 * (crgpu_rendering_begin_desc::timestamp_set), because that is what every
 * backend can do: Apple GPUs sample their counters at the boundaries of a
 * pass's stages and nowhere in between. One entry is one timestamp. The
 * entries are used in this order on every backend:
 *
 * 1. crgpu_command_list_reset_timestamps(), outside every pass, before a pass
 *    writes them.
 * 2. A pass writes them.
 * 3. crgpu_command_list_resolve_timestamps(), outside every pass, after the pass,
 *    in the same command list or a later one on the same queue.
 * 4. Once the submission that resolved them has finished, which is the
 *    caller's to know (a fence), crgpu_timestamp_set_get() reads them.
 *
 * An entry read without having been through those steps since it was last
 * reset holds an undefined value.
 *
 * Vulkan: a `VK_QUERY_TYPE_TIMESTAMP` query pool. D3D12: a timestamp query
 * heap and a readback buffer the resolve copies into. Metal: an
 * `MTLCounterSampleBuffer` of the timestamp counter set, sampled at stage
 * boundaries.
 *
 * @param[in]  device  Device to create the set on.
 * @param[in]  queue   The queue the command lists that write and resolve
 *                     the set are submitted on. D3D12 counts time per
 *                     queue.
 * @param[in]  count   Number of entries. Not 0.
 * @param[out] out_set Receives the new set on success.
 *
 * @retval CR_SUCCESS The set was created.
 * @retval CR_RESULT_GPU_INVALID_DEVICE `device` is NULL.
 * @retval CR_RESULT_GPU_INVALID_COMMAND_QUEUE `queue` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `count` is 0.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_set` is NULL.
 * @retval CR_RESULT_GPU_TIMESTAMPS_NOT_SUPPORTED The device wasn't created
 *         with CRGPU_FEATURE_PASS_TIMESTAMPS.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_OUT_OF_MEMORY or CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_timestamp_set_create(
    crgpu_device device,
    crgpu_command_queue queue,
    uint32_t count,
    crgpu_timestamp_set *out_set);

/**
 * @brief Destroys a timestamp set.
 *
 * @warning Command lists that write or resolve it must have finished
 * executing.
 *
 * @param[in] set Set to destroy. NULL does nothing.
 */
void crgpu_timestamp_set_destroy(crgpu_timestamp_set set);

/**
 * @brief Records the reset of entries of a timestamp set, before a pass
 * writes them.
 *
 * Outside every rendering pass. Vulkan: `vkCmdResetQueryPool`. D3D12 and
 * Metal have nothing to reset, and record nothing.
 *
 * @param[in] cmd   Command list being recorded.
 * @param[in] set   Timestamp set.
 * @param[in] first First entry.
 * @param[in] count Number of entries, all below the set's count.
 */
void crgpu_command_list_reset_timestamps(
    crgpu_command_list cmd,
    crgpu_timestamp_set set,
    uint32_t first,
    uint32_t count);

/**
 * @brief Records what makes written entries of a timestamp set readable by
 * crgpu_timestamp_set_get().
 *
 * Outside every rendering pass, after the passes that wrote them. D3D12:
 * `ResolveQueryData` into the set's readback buffer. Vulkan and Metal read
 * the results where they were written, and record nothing.
 *
 * @param[in] cmd   Command list being recorded.
 * @param[in] set   Timestamp set.
 * @param[in] first First entry.
 * @param[in] count Number of entries, all below the set's count.
 */
void crgpu_command_list_resolve_timestamps(
    crgpu_command_list cmd,
    crgpu_timestamp_set set,
    uint32_t first,
    uint32_t count);

/**
 * @brief Reads resolved entries of a timestamp set, in nanoseconds.
 *
 * Call once the submission that resolved them has finished. The values are
 * nanoseconds from an origin of the backend's: only the difference between
 * two entries of one set means anything, such as a pass's end less its
 * start. Vulkan: the ticks times `VkPhysicalDeviceLimits::timestampPeriod`.
 * D3D12: the ticks over the queue's `GetTimestampFrequency`. Metal: the
 * GPU's ticks set against the CPU's clock with `sampleTimestamps:` at the
 * set's creation and at this call, as Apple describes for converting GPU
 * timestamps.
 *
 * @param[in]  set     Timestamp set.
 * @param[in]  first   First entry.
 * @param[in]  count   Number of entries, all below the set's count.
 * @param[out] out_ns  Receives `count` values.
 *
 * @retval CR_SUCCESS `out_ns` was written.
 * @retval CR_RESULT_GPU_INVALID_TIMESTAMP_SET `set` is NULL.
 * @retval CR_RESULT_ZERO_SIZE `count` is 0.
 * @retval CR_RESULT_INDEX_OUT_OF_RANGE An entry is at or past the set's
 *         count.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_ns` is NULL.
 * @return Another CR_RESULT if the backend fails, such as
 *         CR_RESULT_API_SPECIFIC_FAILURE.
 */
CR_RESULT crgpu_timestamp_set_get(
    crgpu_timestamp_set set,
    uint32_t first,
    uint32_t count,
    uint64_t *out_ns);

#if CRGPU_EXT_BUNDLES

/**
 * @brief Describes the attachments, viewport and scissor rectangle a bundle
 * will be replayed under.
 *
 * Required up front on Vulkan, where a bundle is a secondary command buffer
 * and VK_KHR_dynamic_rendering requires attachment formats at recording
 * time via VkCommandBufferInheritanceRenderingInfo — there is no
 * attachment/framebuffer object to inherit them from implicitly — and where
 * a secondary command buffer inherits no viewport or scissor. Mirrors
 * the attachment format fields on crgpu_graphics_pipeline_desc; must match
 * whatever the direct command list's crgpu_command_list_begin_rendering call
 * actually binds, and the viewport and scissor it has set at index 0 since
 * its pass began, when the bundle is executed.
 */
typedef struct crgpu_bundle_inheritance_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC; `next` is NULL
	 * or a crgpu_bundle_multisample_desc (since 0.7.0). Set by the caller.
	 * See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/**
	 * The pass's color attachment formats, in its order. Only the first
	 * #color_attachment_count are read.
	 * @see CRGPU_FORMAT
	 */
	CRGPU_FORMAT color_attachment_formats[CRGPU_MAX_COLOR_ATTACHMENTS];
	/** Number of valid entries in #color_attachment_formats. */
	uint32_t color_attachment_count;

	/**
	 * CRGPU_FORMAT_UNKNOWN for no depth/stencil attachment.
	 * @see CRGPU_FORMAT
	 */
	CRGPU_FORMAT depth_format;

	/**
	 * The viewport the bundle's draws use: the one the direct list has set
	 * at index 0 since its pass began when it executes the bundle. Vulkan
	 * records it into the bundle; D3D12 takes it from the direct list.
	 */
	CRGPU_VIEWPORT viewport;
	/**
	 * The scissor rectangle the bundle's draws use, with the same rule as
	 * #viewport.
	 */
	CRGPU_SCISSOR_RECT scissor_rect;
} crgpu_bundle_inheritance_desc;

/**
 * @brief Chained onto crgpu_bundle_inheritance_desc: the pass the bundle is
 * executed in has more than one sample a pixel (card A4). Since 0.7.0.
 *
 * Without it the bundle is executed in passes of one sample a pixel, as
 * before 0.7.0. A bundle executed in a pass of another sample count than
 * its inheritance names draws something undefined (Vulkan's validation
 * layer reports it). Maps to
 * `VkCommandBufferInheritanceRenderingInfo::rasterizationSamples` (Vulkan);
 * D3D12 reads nothing of it, its bundles taking the direct list's pass.
 */
typedef struct crgpu_bundle_multisample_desc {
	/** `type` is CR_STRUCT_TYPE_GPU_BUNDLE_MULTISAMPLE_DESC; `next` is the
	 * rest of crgpu_bundle_inheritance_desc's chain. Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Samples a pixel of the pass: 1, 2, 4 or 8. */
	uint32_t sample_count;
} crgpu_bundle_multisample_desc;

/**
 * @brief Begins recording a bundle command list (one created against a
 * CRGPU_COMMAND_LIST_TYPE_BUNDLE allocator).
 *
 * Use this instead of crgpu_command_list_begin() for a bundle. It is the
 * same operation on D3D12 (`desc` is ignored there; a bundle needs no
 * attachment info up front and takes its viewport and scissor from the
 * direct list), but Vulkan needs `desc` to fill in a secondary command
 * buffer's inheritance info and to set its viewport and scissor. Close the
 * bundle with the shared crgpu_command_list_end(); there is no separate
 * "end bundle" call.
 *
 * Nothing is recorded if `desc->base.type` is not
 * CR_STRUCT_TYPE_GPU_BUNDLE_INHERITANCE_DESC, or its chain holds a struct
 * of any type but CR_STRUCT_TYPE_GPU_BUNDLE_MULTISAMPLE_DESC (since
 * 0.7.0; any struct before), or that one twice (see CR_STRUCT_BASE); or, since
 * 0.7.0, a chained crgpu_bundle_multisample_desc's `sample_count` is not
 * 1, 2, 4 or 8.
 *
 * @param[in] bundle Command list created against an allocator of type
 *                   CRGPU_COMMAND_LIST_TYPE_BUNDLE.
 * @param[in] desc   Attachment formats, viewport and scissor rectangle the
 *                   bundle will be executed under.
 */
void crgpu_command_list_begin_bundle(
    crgpu_command_list bundle,
    const crgpu_bundle_inheritance_desc *desc);

/**
 * @brief Replays a recorded, closed bundle into a direct command list that
 * is recording.
 *
 * Must be called between crgpu_command_list_begin_rendering() (with
 * will_execute_bundles set true) and crgpu_command_list_end_rendering() on `cmd`,
 * with attachment formats matching the bundle's
 * crgpu_bundle_inheritance_desc, and with `cmd`'s viewport and scissor
 * rectangle set at index 0 since its pass began
 * (crgpu_command_list_set_viewports()). Afterwards, the direct list's
 * pipeline, vertex and index buffers, descriptor sets, push constants,
 * viewport and scissor rectangle are undefined until set again; a draw
 * before the pipeline and (indexed) the index buffer are bound again is
 * refused (crgpu_command_list_draw()). The bundle
 * must already be closed (crgpu_command_list_end() called on it) and must
 * not be re-recorded while a submission that references it is in flight.
 *
 * Maps to: ID3D12GraphicsCommandList::ExecuteBundle (D3D12),
 * vkCmdExecuteCommands (Vulkan).
 *
 * @param[in] cmd    Direct command list being recorded.
 * @param[in] bundle Closed bundle to replay.
 */
void crgpu_command_list_execute_bundle(
    crgpu_command_list cmd,
    crgpu_command_list bundle);

#endif // CRGPU_EXT_BUNDLES

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // CARROTTUS_CRGPU_H
