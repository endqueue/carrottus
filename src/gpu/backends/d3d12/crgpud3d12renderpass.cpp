
#if CRGPU_COMPILE_D3D12_API

#include "crgpud3d12.hpp"
#include "../../crgpushared.h"
#include <cassert>
#include <cstdio>
#include "../../../crstructbase.h"

// Maps CRGPU_IMAGE_LAYOUT to D3D12_RESOURCE_STATES.
static D3D12_RESOURCE_STATES crgpu_d3d12_layout_to_state(CRGPU_IMAGE_LAYOUT layout) {
	switch (layout) {
	case CRGPU_IMAGE_LAYOUT_UNDEFINED:
	case CRGPU_IMAGE_LAYOUT_GENERAL:
		return D3D12_RESOURCE_STATE_COMMON;
	case CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
		return D3D12_RESOURCE_STATE_RENDER_TARGET;
	case CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
		return D3D12_RESOURCE_STATE_DEPTH_WRITE;
	case CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY:
		return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
		       D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	case CRGPU_IMAGE_LAYOUT_TRANSFER_SRC:
		return D3D12_RESOURCE_STATE_COPY_SOURCE;
	case CRGPU_IMAGE_LAYOUT_TRANSFER_DST:
		return D3D12_RESOURCE_STATE_COPY_DEST;
	case CRGPU_IMAGE_LAYOUT_PRESENT_SRC:
		return D3D12_RESOURCE_STATE_PRESENT;
	default:
		return D3D12_RESOURCE_STATE_COMMON;
	}
}

// The "before" state always comes from the image's own tracked
// _current_state (crgpud3d12.hpp), never from old_layout. old_layout
// follows the Vulkan convention where CRGPU_IMAGE_LAYOUT_UNDEFINED means
// "whatever it is right now, don't care" -- Vulkan can express that directly
// (VK_IMAGE_LAYOUT_UNDEFINED), but D3D12's strict before/after state
// tracking has no "don't care" transition, so the declared "before" state
// has to be the resource's real current state or the debug layer flags a
// BEFORE_AFTER_MISMATCH (and the bad transition can corrupt driver-side
// state badly enough to crash, not just warn). A static usage-based guess
// only gets this right for the first transition after creation; a resource
// that's cycled through several transitions already (a swap chain back
// buffer, every frame) needs the real current value, which is exactly what
// _current_state holds. Trusting our own tracking over a caller-supplied
// old_layout is strictly more robust, not a policy decision -- every state
// change on a crgpu_image goes through these functions, so the tracked
// value is always accurate as long as the caller doesn't also mutate the
// resource state via the native escape hatch (crgpu_d3d12_natives.h).
//
// The tracked state is one value for the whole image until
// crgpu_command_list_image_barrier_subresource moves part of it, and one for each
// (mip, layer) from then until they agree again: see
// crgpu_image_d3d12::_subresource_states.

// The state [layout] is for [image]. GENERAL is the storage image layout
// (crgpu.h): for an image that can be a storage image that is
// UNORDERED_ACCESS, the one state a shader can write a texture in. For any
// other image GENERAL allows nothing in particular, and stays COMMON.
static D3D12_RESOURCE_STATES crgpu_d3d12_image_layout_state(
    const crgpu_image_d3d12 *image,
    CRGPU_IMAGE_LAYOUT layout) {
	if (layout == CRGPU_IMAGE_LAYOUT_GENERAL && (image->_desc.usage & CRGPU_IMAGE_USAGE_STORAGE))
		return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	return crgpu_d3d12_layout_to_state(layout);
}

// The header's ordering barrier for a storage image: nothing to transition,
// and writes before it must be complete before accesses after it. D3D12's
// UAV barrier is for the resource, not for one subresource of it.
static D3D12_RESOURCE_BARRIER crgpu_d3d12_uav_barrier(crgpu_image_d3d12 *image) {
	D3D12_RESOURCE_BARRIER barrier = {};
	barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_UAV;
	barrier.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;
	barrier.UAV.pResource          = image->_d3d_resource.Get();
	return barrier;
}

// How many planes each (mip, layer) of [format] has: a depth format with
// stencil keeps the two in separate planes, and so in separate subresources.
static UINT crgpu_d3d12_format_plane_count(DXGI_FORMAT format) {
	switch (format) {
	case DXGI_FORMAT_D24_UNORM_S8_UINT:
	case DXGI_FORMAT_R24G8_TYPELESS:
	case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
	case DXGI_FORMAT_R32G8X24_TYPELESS:
		return 2;
	default:
		return 1;
	}
}

// The state [layout] puts plane [plane] of [image] in. The mixed depth
// layouts (card A11) put the depth plane (0) and the stencil plane (1) in
// different states; every other layout puts each plane in the same one.
static D3D12_RESOURCE_STATES crgpu_d3d12_image_plane_state(
    const crgpu_image_d3d12 *image,
    CRGPU_IMAGE_LAYOUT layout,
    UINT plane) {
	const D3D12_RESOURCE_STATES read =
	    D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	switch (layout) {
	case CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY:
		return read;
	case CRGPU_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT:
		return plane == 0 ? read : D3D12_RESOURCE_STATE_DEPTH_WRITE;
	case CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY:
		return plane == 0 ? D3D12_RESOURCE_STATE_DEPTH_WRITE : read;
	default:
		return crgpu_d3d12_image_layout_state(image, layout);
	}
}

// One transition barrier for subresource [index] of [image].
static D3D12_RESOURCE_BARRIER crgpu_d3d12_transition(
    crgpu_image_d3d12 *image,
    UINT index,
    D3D12_RESOURCE_STATES stateBefore,
    D3D12_RESOURCE_STATES stateAfter) {
	D3D12_RESOURCE_BARRIER barrier = {};
	barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	barrier.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;
	barrier.Transition.pResource   = image->_d3d_resource.Get();
	barrier.Transition.StateBefore = stateBefore;
	barrier.Transition.StateAfter  = stateAfter;
	barrier.Transition.Subresource = index;
	return barrier;
}

// The image's states, one a subresource (D3D12CalcSubresource's numbering,
// planes included), from its one state; false, nothing changed, if there
// is no memory for them. Already tracked that way: true.
static bool crgpu_d3d12_track_subresources(crgpu_image_d3d12 *image) {
	if (!image->_subresource_states.empty())
		return true;
	const size_t count = (size_t)image->_desc.mip_levels * image->_desc.array_layers *
	                     crgpu_d3d12_format_plane_count(image->_d3d_resource_desc.Format);
	if (image->_subresource_states.resize(count) != EQ_SUCCESS)
		return false;
	for (D3D12_RESOURCE_STATES &state : image->_subresource_states)
		state = image->_current_state;
	return true;
}

// Back to one state for the whole image where every subresource agrees.
static void crgpu_d3d12_untrack_if_uniform(crgpu_image_d3d12 *image) {
	const D3D12_RESOURCE_STATES first = image->_subresource_states.data[0];
	for (D3D12_RESOURCE_STATES state : image->_subresource_states)
		if (state != first)
			return;
	image->_subresource_states.clear();
	image->_current_state = first;
}

// Moves mips [mip0, mip0 + mips) of layers [layer0, layer0 + layers) of
// [image], every plane, to [new_layout], from the states tracked for them
// (never old_layout: see above). Room for every barrier is made before any
// tracked state changes; out of memory, nothing is recorded and the
// tracked states stay as they were.
static void crgpu_d3d12_move_subresources(
    crgpu_command_list_d3d12 *cmd,
    crgpu_image_d3d12 *image,
    UINT mip0,
    UINT mips,
    UINT layer0,
    UINT layers,
    CRGPU_IMAGE_LAYOUT new_layout,
    const char *call) {
	const UINT mipLevels = image->_desc.mip_levels;
	const UINT arraySize = image->_desc.array_layers;
	const UINT planes    = crgpu_d3d12_format_plane_count(image->_d3d_resource_desc.Format);
	D3D12_RESOURCE_STATES after[2];
	for (UINT plane = 0; plane < planes; ++plane)
		after[plane] = crgpu_d3d12___state_on_list(cmd, crgpu_d3d12_image_plane_state(image, new_layout, plane));
	const bool whole = mip0 == 0 && mips == mipLevels && layer0 == 0 && layers == arraySize;
	const bool split = planes == 2 && after[0] != after[1];

	// The whole image, every plane alike, and nothing of it out of step:
	// one barrier for all of it.
	if (image->_subresource_states.empty() && whole && !split) {
		if (image->_current_state == after[0]) {
			// Already there: for the storage state that is the ordering
			// barrier, for any other state it is nothing.
			if (after[0] == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
				D3D12_RESOURCE_BARRIER barrier = crgpu_d3d12_uav_barrier(image);
				cmd->_d3d_cmd_list->ResourceBarrier(1, &barrier);
			}
			return;
		}
		D3D12_RESOURCE_BARRIER barrier =
		    crgpu_d3d12_transition(image, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, image->_current_state, after[0]);
		cmd->_d3d_cmd_list->ResourceBarrier(1, &barrier);
		image->_current_state = after[0];
		return;
	}

	eq::array<D3D12_RESOURCE_BARRIER> &barriers = cmd->_scratch_barriers;
	barriers.clear();
	// One more than the transitions, for the ordering barrier below.
	if (barriers.reserve((size_t)mips * layers * planes + 1) != EQ_SUCCESS || !crgpu_d3d12_track_subresources(image)) {
		printf("crgpu: %s - out of memory building barriers; nothing recorded\n", call);
		return;
	}
	for (UINT plane = 0; plane < planes; ++plane) {
		for (UINT layer = layer0; layer < layer0 + layers; ++layer) {
			for (UINT mip = mip0; mip < mip0 + mips; ++mip) {
				const UINT index               = D3D12CalcSubresource(mip, layer, plane, mipLevels, arraySize);
				D3D12_RESOURCE_STATES &tracked = image->_subresource_states.data[index];
				if (tracked == after[plane])
					continue;
				// Room was made above, so the push can't fail.
				(void)barriers.push(crgpu_d3d12_transition(image, index, tracked, after[plane]));
				tracked = after[plane];
			}
		}
	}
	// Nothing had to move and it is in the storage state: the header's
	// ordering barrier.
	if (barriers.empty() && !split && after[0] == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
		(void)barriers.push(crgpu_d3d12_uav_barrier(image));
	if (!barriers.empty())
		cmd->_d3d_cmd_list->ResourceBarrier((UINT)barriers.size(), barriers.data);
	crgpu_d3d12_untrack_if_uniform(image);
}

static void crgpu_d3d12_resource_barrier(
    crgpu_command_list_d3d12 *cmd,
    crgpu_image_d3d12 *image,
    CRGPU_IMAGE_LAYOUT new_layout) {
	crgpu_d3d12_move_subresources(cmd, image, 0, image->_desc.mip_levels, 0, image->_desc.array_layers, new_layout,
	                              "crgpu_command_list_image_barrier");
}

extern "C" {

void crgpu_command_list_image_barrier(
    crgpu_command_list cmd,
    crgpu_image image,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout) {
	(void)old_layout;
	if (!cmd || !image)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_image_barrier", "cmd"))
		return;
	if (CR_STALE(image, "crgpu_command_list_image_barrier", "image"))
		return;
	crgpu_d3d12_resource_barrier(cmd, image, new_layout);
}

void crgpu_command_list_image_barrier_view(
    crgpu_command_list cmd,
    crgpu_image_view image_view,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout) {
	(void)old_layout;
	if (!cmd || !image_view)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_image_barrier_view", "cmd"))
		return;
	if (CR_STALE(image_view, "crgpu_command_list_image_barrier_view", "image_view"))
		return;
	if (!image_view->_image)
		return;
	crgpu_d3d12_resource_barrier(cmd, image_view->_image, new_layout);
}

void crgpu_command_list_image_barrier_subresource(
    crgpu_command_list cmd,
    crgpu_image image,
    const crgpu_image_view_desc_subresource_range *range,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout) {
	(void)old_layout;
	if (!cmd || !image || !range)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_image_barrier_subresource", "cmd"))
		return;
	if (CR_STALE(image, "crgpu_command_list_image_barrier_subresource", "image"))
		return;

	const UINT mipLevels = image->_desc.mip_levels;
	const UINT arraySize = image->_desc.array_layers;

	// A range past the end of the image has nothing to move. Checked before
	// any arithmetic, so an oversized count can't wrap.
	if (range->base_mip_level >= mipLevels || range->base_array_layer >= arraySize)
		return;
	if (range->mip_level_count > mipLevels - range->base_mip_level)
		return;
	if (range->array_layer_count > arraySize - range->base_array_layer)
		return;

	crgpu_d3d12_move_subresources(cmd, image, (UINT)range->base_mip_level, (UINT)range->mip_level_count, (UINT)range->base_array_layer,
	                              (UINT)range->array_layer_count, new_layout, "crgpu_command_list_image_barrier_subresource");
}

// A copy's buffer offset is a placed footprint's Offset, whatever the
// format (D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, 512), and its row pitch a
// footprint's RowPitch (D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, 256). Both 0
// for a format with no block, which the copies' checks refuse before
// reading them.
static uint64_t crgpu_d3d12_copy_offset_alignment(crgpu___texel_block block) { return block.bytes ? D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT : 0; }

static uint64_t crgpu_d3d12_copy_row_pitch_alignment(crgpu___texel_block block) { return block.bytes ? D3D12_TEXTURE_DATA_PITCH_ALIGNMENT : 0; }

// The D3D12_PLACED_SUBRESOURCE_FOOTPRINT of the first layer of a checked
// copy between a buffer and an image ([layout], from the copies' checks): a
// row pitch of whole rows of blocks (it was the bit count's bytes a texel,
// wrong for every block format), and a width and height of whole blocks,
// rounded up where the region stops at the level's edge (D3D12's rule for a
// block-compressed footprint). Each later layer's footprint is
// layout->layer_bytes on: a slice of rows of blocks, which it stepped
// before in texel rows.
static D3D12_PLACED_SUBRESOURCE_FOOTPRINT crgpu_d3d12_make_footprint(
    CRGPU_FORMAT format,
    const crgpu_image_buffer_copy_desc *desc,
    const crgpu___copy_layout *layout) {
	D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
	footprint.Offset                             = desc->buffer_offset;
	footprint.Footprint.Format                   = crgpu_d3d12_get_dxgi_format(format);
	footprint.Footprint.Width                    = layout->region_blocks_wide * layout->block.width;
	footprint.Footprint.Height                   = layout->region_blocks_high * layout->block.height;
	footprint.Footprint.Depth                    = desc->depth;
	footprint.Footprint.RowPitch                 = (UINT)layout->row_pitch;
	return footprint;
}

void crgpu_command_list_copy_buffer(
    crgpu_command_list cmd,
    crgpu_buffer src_buffer,
    crgpu_buffer dst_buffer,
    uint64_t src_offset,
    uint64_t dst_offset,
    uint64_t size) {
	if (!cmd || !src_buffer || !dst_buffer)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_copy_buffer", "cmd"))
		return;
	if (CR_STALE(src_buffer, "crgpu_command_list_copy_buffer", "src_buffer"))
		return;
	if (CR_STALE(dst_buffer, "crgpu_command_list_copy_buffer", "dst_buffer"))
		return;
	cmd->_d3d_cmd_list->CopyBufferRegion(
	    dst_buffer->_d3d_resource.Get(), dst_offset,
	    src_buffer->_d3d_resource.Get(), src_offset, size);
}

CR_RESULT crgpu_command_list_copy_buffer_to_image(
    crgpu_command_list cmd,
    crgpu_buffer src_buffer,
    crgpu_image dst_image,
    const crgpu_image_buffer_copy_desc *desc) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_copy_buffer_to_image", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (!src_buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (CR_STALE(src_buffer, "crgpu_command_list_copy_buffer_to_image", "src_buffer"))
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (!dst_image)
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (CR_STALE(dst_image, "crgpu_command_list_copy_buffer_to_image", "dst_image"))
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crgpu___texel_block block = crgpu___internal_texel_block(dst_image->_desc.format);
	crgpu___copy_layout layout;
	const CR_RESULT checked = crgpu___internal_check_buffer_image_copy(
	    &dst_image->_desc, &src_buffer->_desc, true, crgpu_d3d12_copy_offset_alignment(block), crgpu_d3d12_copy_row_pitch_alignment(block), desc, &layout);
	if (checked != CR_SUCCESS)
		return checked;

	const D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = crgpu_d3d12_make_footprint(dst_image->_desc.format, desc, &layout);
	for (UINT layer = 0; layer < desc->array_layer_count; ++layer) {
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT layerFootprint = footprint;
		layerFootprint.Offset += (UINT64)layer * layout.layer_bytes;

		UINT dstSubresource = D3D12CalcSubresource(
		    desc->mip_level, desc->base_array_layer + layer, 0,
		    dst_image->_desc.mip_levels, dst_image->_desc.array_layers);

		CD3DX12_TEXTURE_COPY_LOCATION srcLoc(src_buffer->_d3d_resource.Get(), layerFootprint);
		CD3DX12_TEXTURE_COPY_LOCATION dstLoc(dst_image->_d3d_resource.Get(), dstSubresource);

		// The whole footprint: whole blocks, which may reach past a level
		// smaller than a block into the block's own texels.
		cmd->_d3d_cmd_list->CopyTextureRegion(
		    &dstLoc, desc->image_x, desc->image_y, desc->image_z, &srcLoc, nullptr);
	}
	return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_copy_image_to_buffer(
    crgpu_command_list cmd,
    crgpu_image src_image,
    crgpu_buffer dst_buffer,
    const crgpu_image_buffer_copy_desc *desc) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_copy_image_to_buffer", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (!src_image)
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (CR_STALE(src_image, "crgpu_command_list_copy_image_to_buffer", "src_image"))
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (!dst_buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (CR_STALE(dst_buffer, "crgpu_command_list_copy_image_to_buffer", "dst_buffer"))
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crgpu___texel_block block = crgpu___internal_texel_block(src_image->_desc.format);
	crgpu___copy_layout layout;
	const CR_RESULT checked = crgpu___internal_check_buffer_image_copy(
	    &src_image->_desc, &dst_buffer->_desc, false, crgpu_d3d12_copy_offset_alignment(block), crgpu_d3d12_copy_row_pitch_alignment(block), desc, &layout);
	if (checked != CR_SUCCESS)
		return checked;

	const D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = crgpu_d3d12_make_footprint(src_image->_desc.format, desc, &layout);

	// The source box in texels, whole blocks as the footprint is: its right
	// and bottom rounded up to the block where the region stops at the
	// level's edge (a 1 x 1 BC level is read as its one 4 x 4 block).
	D3D12_BOX srcBox;
	srcBox.left   = desc->image_x;
	srcBox.top    = desc->image_y;
	srcBox.front  = desc->image_z;
	srcBox.right  = desc->image_x + footprint.Footprint.Width;
	srcBox.bottom = desc->image_y + footprint.Footprint.Height;
	srcBox.back   = desc->image_z + desc->depth;

	for (UINT layer = 0; layer < desc->array_layer_count; ++layer) {
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT layerFootprint = footprint;
		layerFootprint.Offset += (UINT64)layer * layout.layer_bytes;

		UINT srcSubresource = D3D12CalcSubresource(
		    desc->mip_level, desc->base_array_layer + layer, 0,
		    src_image->_desc.mip_levels, src_image->_desc.array_layers);

		CD3DX12_TEXTURE_COPY_LOCATION srcLoc(src_image->_d3d_resource.Get(), srcSubresource);
		CD3DX12_TEXTURE_COPY_LOCATION dstLoc(dst_buffer->_d3d_resource.Get(), layerFootprint);

		cmd->_d3d_cmd_list->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, &srcBox);
	}
	return CR_SUCCESS;
}

// A row of blocks rounded up to a multiple of both D3D12's 256-byte pitch
// and the block's bytes, so the copy desc's row length in texels
// (row_pitch / block bytes * block width, crgpu.h) is whole and gives this
// pitch back. For a block of 1, 2, 4, 8 or 16 bytes that is GetCopyableFootprints'
// RowPitch; for a 12-byte texel (R32G32B32) GetCopyableFootprints' 256 is
// 21.3 texels, which no copy desc can name, and this is 768. The total is
// D3D12's shape: every row of every slice at the pitch, the last row tight.
static uint64_t crgpu_d3d12_gcd(uint64_t a, uint64_t b) {
	while (b) {
		const uint64_t t = a % b;
		a                = b;
		b                = t;
	}
	return a;
}

void crgpu_image_get_buffer_copy_size(
    crgpu_image image,
    uint32_t mip_level,
    uint64_t *out_row_pitch,
    uint64_t *out_total_size) {
	if (!image)
		return;
	if (CR_STALE(image, "crgpu_image_get_buffer_copy_size", "image"))
		return;
	// A planar format has no one texel block: no copy takes it, and the
	// layout is 0, as on Vulkan and Metal.
	const crgpu___texel_block block = crgpu___internal_texel_block(image->_desc.format);
	if (block.bytes == 0) {
		if (out_row_pitch)
			*out_row_pitch = 0;
		if (out_total_size)
			*out_total_size = 0;
		return;
	}

	uint64_t tight_row = 0, tight_total = 0;
	crgpu___internal_tight_copy_size(&image->_desc, mip_level, &tight_row, &tight_total);
	const uint64_t multiple = (uint64_t)D3D12_TEXTURE_DATA_PITCH_ALIGNMENT / crgpu_d3d12_gcd(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, block.bytes) * block.bytes;
	const uint64_t row_pitch = (tight_row + multiple - 1) / multiple * multiple;
	const uint64_t rows      = tight_total / tight_row; // rows of blocks times slices

	if (out_row_pitch)
		*out_row_pitch = row_pitch;
	if (out_total_size)
		*out_total_size = row_pitch * (rows - 1) + tight_row;
}

CR_RESULT crgpu_image_get_buffer_copy_offset_alignment(
    crgpu_image image,
    uint64_t *out_alignment) {
	if (!image)
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (CR_STALE(image, "crgpu_image_get_buffer_copy_offset_alignment", "image"))
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (!out_alignment)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	const crgpu___texel_block block = crgpu___internal_texel_block(image->_desc.format);
	if (block.bytes == 0)
		return CR_RESULT_GPU_INVALID_FORMAT;
	*out_alignment = crgpu_d3d12_copy_offset_alignment(block);
	return CR_SUCCESS;
}

CR_RESULT crgpu_image_get_buffer_copy_row_pitch_alignment(
    crgpu_image image,
    uint64_t *out_alignment) {
	if (!image)
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (CR_STALE(image, "crgpu_image_get_buffer_copy_row_pitch_alignment", "image"))
		return CR_RESULT_GPU_INVALID_IMAGE;
	if (!out_alignment)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	const crgpu___texel_block block = crgpu___internal_texel_block(image->_desc.format);
	if (block.bytes == 0)
		return CR_RESULT_GPU_INVALID_FORMAT;
	*out_alignment = crgpu_d3d12_copy_row_pitch_alignment(block);
	return CR_SUCCESS;
}

void crgpu_command_list_blit_image(
    crgpu_command_list cmd,
    crgpu_image src_image,
    crgpu_image dst_image,
    const crgpu_image_blit_desc *desc) {
	if (!cmd || !src_image || !dst_image || !desc)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_blit_image", "cmd"))
		return;
	if (CR_STALE(src_image, "crgpu_command_list_blit_image", "src_image"))
		return;
	if (CR_STALE(dst_image, "crgpu_command_list_blit_image", "dst_image"))
		return;

	UINT srcWidth  = desc->src_x1 - desc->src_x0;
	UINT srcHeight = desc->src_y1 - desc->src_y0;
	UINT srcDepth  = desc->src_z1 - desc->src_z0;
	UINT dstWidth  = desc->dst_x1 - desc->dst_x0;
	UINT dstHeight = desc->dst_y1 - desc->dst_y0;
	UINT dstDepth  = desc->dst_z1 - desc->dst_z0;

	if (srcWidth != dstWidth || srcHeight != dstHeight || srcDepth != dstDepth) {
		// D3D12 has no native filtered/scaling blit equivalent to vkCmdBlitImage
		// — CopyTextureRegion requires matching src/dst extents. A scaling blit
		// would need a shader-based resample pass, which isn't implemented here.
		printf("crgpu: crgpu_command_list_blit_image with differing src/dst extents is not supported on D3D12 (needs a shader-based resample pass)\n");
		return;
	}

	D3D12_BOX srcBox;
	srcBox.left   = desc->src_x0;
	srcBox.top    = desc->src_y0;
	srcBox.front  = desc->src_z0;
	srcBox.right  = desc->src_x1;
	srcBox.bottom = desc->src_y1;
	srcBox.back   = desc->src_z1;

	UINT layerCount = desc->src_array_layer_count ? desc->src_array_layer_count : 1;
	for (UINT layer = 0; layer < layerCount; ++layer) {
		UINT srcSubresource = D3D12CalcSubresource(
		    desc->src_mip_level, desc->src_base_array_layer + layer, 0,
		    src_image->_desc.mip_levels, src_image->_desc.array_layers);
		UINT dstSubresource = D3D12CalcSubresource(
		    desc->dst_mip_level, desc->dst_base_array_layer + layer, 0,
		    dst_image->_desc.mip_levels, dst_image->_desc.array_layers);

		CD3DX12_TEXTURE_COPY_LOCATION srcLoc(src_image->_d3d_resource.Get(), srcSubresource);
		CD3DX12_TEXTURE_COPY_LOCATION dstLoc(dst_image->_d3d_resource.Get(), dstSubresource);

		cmd->_d3d_cmd_list->CopyTextureRegion(
		    &dstLoc, desc->dst_x0, desc->dst_y0, desc->dst_z0, &srcLoc, &srcBox);
	}
}

static D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE crgpu_d3d12_load_op_to_beginning_access(CRGPU_LOAD_OP op) {
	switch (op) {
	case CRGPU_LOAD_OP_CLEAR:
		return D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR;
	case CRGPU_LOAD_OP_DONT_CARE:
		return D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_DISCARD;
	case CRGPU_LOAD_OP_LOAD:
	default:
		return D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE;
	}
}

static D3D12_RENDER_PASS_ENDING_ACCESS_TYPE crgpu_d3d12_store_op_to_ending_access(CRGPU_STORE_OP op) {
	switch (op) {
	case CRGPU_STORE_OP_DONT_CARE:
		return D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_DISCARD;
	case CRGPU_STORE_OP_STORE:
	default:
		return D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
	}
}

// crgpu_command_list_begin_rendering / crgpu_command_list_end_rendering — dynamic
// rendering. D3D12's BeginRenderPass/EndRenderPass never needed a
// precompiled render-pass object or pipeline-compatibility contract to begin
// with (unlike classic Vulkan render passes), so this maps onto it directly:
// per-attachment beginning/ending access is passed inline, and the pipeline
// is bound separately at draw time via crgpu_command_list_bind_graphics_pipeline. Viewport/
// scissor are not touched here — like Vulkan (VK_DYNAMIC_STATE_VIEWPORT/
// SCISSOR), that's the caller's job via crgpu_set_viewports/
// crgpu_set_scissor_rects, called after begin_rendering.
void crgpu_command_list_begin_rendering(
    crgpu_command_list cmd,
    const crgpu_rendering_begin_desc *desc) {
	if (!cmd || !desc)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_begin_rendering", "cmd"))
		return;
	// The base, its chain and a read-only depth attachment's rules (card
	// A11), written once (crgpushared.c): the layout the attachment is in.
	const crgpu_image_view_d3d12 *checkedDepthView = (const crgpu_image_view_d3d12 *)desc->depth_attachment.image_view;
	CRGPU_IMAGE_LAYOUT depthLayout                 = CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	const crgpu_rendering_resolve_desc *resolve    = nullptr;
	uint32_t sampleCount                           = 1; // read by the checks only
	if (!crgpu___internal_check_rendering_begin(desc, checkedDepthView ? checkedDepthView->_image->_desc.format : CRGPU_FORMAT_UNKNOWN,
	                                            &cmd->_allocator->_device->_adapter->_facts, &depthLayout, &resolve, &sampleCount))
		return;
	// A layered pass needs a device created with
	// CRGPU_FEATURE_LAYERED_RENDERING, on every backend (crgpu.h,
	// crgpu_rendering_begin_desc::layer_count).
	assert((desc->layer_count == 0 || (cmd->_allocator->_device->_features & CRGPU_FEATURE_LAYERED_RENDERING)) &&
	       "crgpu_command_list_begin_rendering: a layered pass on a device created without CRGPU_FEATURE_LAYERED_RENDERING");
	// Color attachments, a depth attachment, or both: a depth-only pass (a
	// shadow map, a depth pre-pass) has no color attachment at all, as on
	// Vulkan and Metal.
	UINT colorCount = desc->color_attachment_count;
	if (colorCount > CRGPU_MAX_COLOR_ATTACHMENTS)
		colorCount = CRGPU_MAX_COLOR_ATTACHMENTS;
	if (colorCount > 0 && !desc->color_attachments[0].image_view)
		return;
	if (colorCount == 0 && !desc->depth_attachment.image_view)
		return;

	crgpu_image_view_d3d12 *firstView =
	    (crgpu_image_view_d3d12 *)(colorCount > 0 ? desc->color_attachments[0].image_view : desc->depth_attachment.image_view);
	ID3D12Device *device = firstView->_image->_device->_d3d_device.Get();
	ID3D12GraphicsCommandList4 *cmdList = cmd->_d3d_cmd_list.Get();

	// Reuse this command list's persistent RTV heap, growing (recreating)
	// it only if this pass needs more color attachments than it currently
	// holds. CPU descriptor handles are cheap to overwrite in place every
	// call; it's the heap object itself that's expensive to keep
	// recreating every render pass.
	if (colorCount > 0 && colorCount > cmd->_rtv_heap_capacity) {
		D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
		heapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		heapDesc.NumDescriptors = colorCount;
		heapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&cmd->_rtv_heap))))
			return;
		cmd->_rtv_heap_capacity = colorCount;
	}
	UINT rtvInc = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	D3D12_CPU_DESCRIPTOR_HANDLE rtvStart = {};
	if (colorCount > 0)
		rtvStart = cmd->_rtv_heap->GetCPUDescriptorHandleForHeapStart();

	D3D12_RENDER_PASS_RENDER_TARGET_DESC rtDescs[CRGPU_MAX_COLOR_ATTACHMENTS] = {};
	for (UINT i = 0; i < colorCount; ++i) {
		const crgpu_color_attachment_desc &src = desc->color_attachments[i];
		crgpu_image_view_d3d12 *colorView = (crgpu_image_view_d3d12 *)src.image_view;

		D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvStart;
		rtvHandle.ptr += (SIZE_T)i * rtvInc;
		device->CreateRenderTargetView(
		    colorView->_image->_d3d_resource.Get(),
		    &colorView->_d3d_view_desc._rtv,
		    rtvHandle);

		rtDescs[i].cpuDescriptor                              = rtvHandle;
		rtDescs[i].BeginningAccess.Type                       = crgpu_d3d12_load_op_to_beginning_access(src.load_op);
		rtDescs[i].BeginningAccess.Clear.ClearValue.Format    = colorView->_d3d_view_desc._rtv.Format;
		rtDescs[i].BeginningAccess.Clear.ClearValue.Color[0]  = src.clear_color[0];
		rtDescs[i].BeginningAccess.Clear.ClearValue.Color[1]  = src.clear_color[1];
		rtDescs[i].BeginningAccess.Clear.ClearValue.Color[2]  = src.clear_color[2];
		rtDescs[i].BeginningAccess.Clear.ClearValue.Color[3]  = src.clear_color[3];
		rtDescs[i].EndingAccess.Type                          = crgpu_d3d12_store_op_to_ending_access(src.store_op);
	}

	// Optional depth/stencil attachment. cmd->_dsv_heap only ever needs one
	// descriptor, so it's created once on first use and reused thereafter.
	D3D12_RENDER_PASS_DEPTH_STENCIL_DESC dsDesc = {};
	bool hasDepth = (desc->depth_attachment.image_view != nullptr);
	// The pass's flags name each read-only aspect the view has: D3D12
	// refuses a read-only view in a pass that doesn't say so ([1377]).
	D3D12_RENDER_PASS_FLAGS passFlags = D3D12_RENDER_PASS_FLAG_NONE;

	if (hasDepth) {
		crgpu_image_view_d3d12 *depthView =
		    (crgpu_image_view_d3d12 *)desc->depth_attachment.image_view;

		if (!cmd->_dsv_heap) {
			D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
			heapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
			heapDesc.NumDescriptors = 1;
			heapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
			if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&cmd->_dsv_heap))))
				return;
		}

		// A read-only aspect (card A11) is bound through a view made
		// read-only in it, which lets the pass test against the plane
		// while a shader reads it in DEPTH_READ with the shader-resource
		// states; its contents are preserved (the load and store ops were
		// checked to be LOAD and STORE).
		D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = depthView->_d3d_view_desc._dsv;
		if (crgpu___internal_layout_depth_read_only(depthLayout)) {
			dsvDesc.Flags |= D3D12_DSV_FLAG_READ_ONLY_DEPTH;
			passFlags |= D3D12_RENDER_PASS_FLAG_BIND_READ_ONLY_DEPTH;
		}
		if (crgpu___internal_layout_stencil_read_only(depthLayout) &&
		    crgpu_d3d12_format_plane_count(depthView->_d3d_view_desc._dsv.Format) == 2) {
			dsvDesc.Flags |= D3D12_DSV_FLAG_READ_ONLY_STENCIL;
			passFlags |= D3D12_RENDER_PASS_FLAG_BIND_READ_ONLY_STENCIL;
		}
		D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle =
		    cmd->_dsv_heap->GetCPUDescriptorHandleForHeapStart();
		device->CreateDepthStencilView(
		    depthView->_image->_d3d_resource.Get(),
		    &dsvDesc,
		    dsvHandle);

		DXGI_FORMAT depthFmt = depthView->_d3d_view_desc._dsv.Format;

		dsDesc.cpuDescriptor                                                = dsvHandle;
		dsDesc.DepthBeginningAccess.Type                                    =
		    crgpu_d3d12_load_op_to_beginning_access(desc->depth_attachment.depth_load_op);
		dsDesc.DepthBeginningAccess.Clear.ClearValue.Format                 = depthFmt;
		dsDesc.DepthBeginningAccess.Clear.ClearValue.DepthStencil.Depth     = desc->depth_attachment.clear_depth;
		dsDesc.StencilBeginningAccess.Type                                  =
		    crgpu_d3d12_load_op_to_beginning_access(desc->depth_attachment.stencil_load_op);
		dsDesc.StencilBeginningAccess.Clear.ClearValue.Format               = depthFmt;
		dsDesc.StencilBeginningAccess.Clear.ClearValue.DepthStencil.Stencil =
		    (UINT8)desc->depth_attachment.clear_stencil;
		dsDesc.DepthEndingAccess.Type                                       =
		    crgpu_d3d12_store_op_to_ending_access(desc->depth_attachment.depth_store_op);
		dsDesc.StencilEndingAccess.Type                                     =
		    crgpu_d3d12_store_op_to_ending_access(desc->depth_attachment.stencil_store_op);
		// A format with no stencil has no stencil to load or store, and
		// D3D12 refuses any access to it but none. The stencil ops are
		// ignored there, as Vulkan ignores them.
		if (crgpu_d3d12_format_plane_count(depthFmt) == 1) {
			dsDesc.StencilBeginningAccess.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS;
			dsDesc.StencilEndingAccess.Type    = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_NO_ACCESS;
		}
	}

	// The resolves (card A4): each destination subresource from its tracked
	// state (the attachment's, by the contract) to RESOLVE_DEST, back after
	// the pass. A pass through BeginRenderPass resolves in the ending access
	// (AVERAGE for colour, the mode for depth); the source stays in its
	// attachment state, and its own contents are kept only with STORE.
	cmd->_resolve_count = 0;
	if (resolve) {
		D3D12_RESOURCE_BARRIER barriers[CRGPU_MAX_COLOR_ATTACHMENTS + 1];
		for (UINT i = 0; i <= colorCount; ++i) {
			const bool depth = i == colorCount;
			const crgpu_image_view_d3d12 *src =
			    (const crgpu_image_view_d3d12 *)(depth ? desc->depth_attachment.image_view : desc->color_attachments[i].image_view);
			const crgpu_image_view_d3d12 *dst =
			    (const crgpu_image_view_d3d12 *)(depth ? resolve->depth_resolve_view : resolve->color_resolve_views[i]);
			if (!dst)
				continue;
			crgpu_image_d3d12 *dstImage = dst->_image;
			const UINT dstIndex = D3D12CalcSubresource(dst->_desc.subresource_range.base_mip_level, dst->_desc.subresource_range.base_array_layer, 0,
			                                           dstImage->_desc.mip_levels, dstImage->_desc.array_layers);
			const UINT n                                   = cmd->_resolve_count++;
			crgpu_command_list_d3d12::resolve &r           = cmd->_resolves[n];
			r.src                                          = src->_image->_d3d_resource.Get();
			r.dst                                          = dstImage->_d3d_resource.Get();
			r.dst_subresource                              = dstIndex;
			r.src_state                                    = depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;
			r.dst_state = dstImage->_subresource_states.empty() ? dstImage->_current_state : dstImage->_subresource_states.data[dstIndex];
			r.format    = depth ? src->_d3d_view_desc._dsv.Format : src->_d3d_view_desc._rtv.Format;
			r.mode      = !depth                                                      ? D3D12_RESOLVE_MODE_AVERAGE
			              : resolve->depth_resolve_mode == CRGPU_RESOLVE_MODE_MIN ? D3D12_RESOLVE_MODE_MIN
			                                                                      : D3D12_RESOLVE_MODE_MAX;
			barriers[n] = crgpu_d3d12_transition(dstImage, dstIndex, r.dst_state, D3D12_RESOURCE_STATE_RESOLVE_DEST);

			D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS &region = cmd->_resolve_regions[n];
			region.SrcSubresource                                                = 0;
			region.DstSubresource                                                = dstIndex;
			region.DstX                                                          = 0;
			region.DstY                                                          = 0;
			region.SrcRect                                                       = {0, 0, (LONG)desc->width, (LONG)desc->height};
			D3D12_RENDER_PASS_ENDING_ACCESS *ending =
			    depth ? &dsDesc.DepthEndingAccess : &rtDescs[i].EndingAccess;
			const bool keep = depth ? desc->depth_attachment.depth_store_op == CRGPU_STORE_OP_STORE
			                        : desc->color_attachments[i].store_op == CRGPU_STORE_OP_STORE;
			ending->Type                            = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE;
			ending->Resolve.pSrcResource            = r.src;
			ending->Resolve.pDstResource            = r.dst;
			ending->Resolve.SubresourceCount        = 1;
			ending->Resolve.pSubresourceParameters  = &cmd->_resolve_regions[n];
			ending->Resolve.Format                  = r.format;
			ending->Resolve.ResolveMode             = r.mode;
			ending->Resolve.PreserveResolveSource   = keep ? TRUE : FALSE;
		}
		if (cmd->_resolve_count)
			cmdList->ResourceBarrier(cmd->_resolve_count, barriers);
	}

	// The pass's start, written before it begins; its end after it ends.
	cmd->_end_timestamp_heap = nullptr;
	if (desc->timestamp_set) {
		cmdList->EndQuery(desc->timestamp_set->_d3d_query_heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, desc->timestamp_begin_index);
		cmd->_end_timestamp_heap  = desc->timestamp_set->_d3d_query_heap.Get();
		cmd->_end_timestamp_index = desc->timestamp_end_index;
	}

	// D3D12 disallows ExecuteBundle (and several other calls) between
	// BeginRenderPass/EndRenderPass -- it's a documented, hard restriction of
	// the render-pass API, not a policy choice. A pass that's going to
	// execute a bundle has to fall back to the classic OMSetRenderTargets +
	// ClearRenderTargetView/ClearDepthStencilView path instead, which has no
	// such restriction. will_execute_bundles is exactly the signal Vulkan
	// already uses for its own equivalent requirement (VK_SUBPASS_CONTENTS_
	// SECONDARY_COMMAND_BUFFERS, see crgpuvulkanrenderpass.c) -- this is
	// D3D12's side of honoring the same caller-supplied fact.
	if (desc->will_execute_bundles) {
		cmdList->OMSetRenderTargets(colorCount, colorCount > 0 ? &rtvStart : nullptr, TRUE, hasDepth ? &dsDesc.cpuDescriptor : nullptr);
		for (UINT i = 0; i < colorCount; ++i) {
			if (rtDescs[i].BeginningAccess.Type != D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR)
				continue;
			D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvStart;
			rtvHandle.ptr += (SIZE_T)i * rtvInc;
			cmdList->ClearRenderTargetView(rtvHandle, rtDescs[i].BeginningAccess.Clear.ClearValue.Color, 0, nullptr);
		}
		if (hasDepth) {
			UINT clearFlags = 0;
			if (dsDesc.DepthBeginningAccess.Type == D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR)
				clearFlags |= D3D12_CLEAR_FLAG_DEPTH;
			if (dsDesc.StencilBeginningAccess.Type == D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR)
				clearFlags |= D3D12_CLEAR_FLAG_STENCIL;
			if (clearFlags) {
				cmdList->ClearDepthStencilView(
				    dsDesc.cpuDescriptor, (D3D12_CLEAR_FLAGS)clearFlags,
				    dsDesc.DepthBeginningAccess.Clear.ClearValue.DepthStencil.Depth,
				    dsDesc.StencilBeginningAccess.Clear.ClearValue.DepthStencil.Stencil,
				    0, nullptr);
			}
		}
		cmd->_using_render_pass = false;
		cmd->_rendering_active  = true;
		return;
	}

	cmdList->BeginRenderPass(
	    colorCount, colorCount > 0 ? rtDescs : nullptr,
	    hasDepth ? &dsDesc : nullptr,
	    passFlags);
	cmd->_using_render_pass = true;
	cmd->_rendering_active  = true;
}

void crgpu_command_list_end_rendering(crgpu_command_list cmd) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_end_rendering", "cmd"))
		return;
	if (cmd->_using_render_pass)
		cmd->_d3d_cmd_list->EndRenderPass();
	cmd->_rendering_active = false;
	// The pass's resolves (card A4). Without a render pass (one that
	// executed bundles) they are made here, the source moved to
	// RESOLVE_SOURCE for them; then every destination goes back to the state
	// it was in at the begin.
	if (cmd->_resolve_count) {
		ID3D12GraphicsCommandList4 *cmdList = cmd->_d3d_cmd_list.Get();
		D3D12_RESOURCE_BARRIER barriers[CRGPU_MAX_COLOR_ATTACHMENTS + 1];
		if (!cmd->_using_render_pass) {
			for (UINT n = 0; n < cmd->_resolve_count; ++n) {
				D3D12_RESOURCE_BARRIER &b = barriers[n];
				b                         = {};
				b.Type                    = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
				b.Transition.pResource    = cmd->_resolves[n].src;
				b.Transition.StateBefore  = cmd->_resolves[n].src_state;
				b.Transition.StateAfter   = D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
				b.Transition.Subresource  = 0;
			}
			cmdList->ResourceBarrier(cmd->_resolve_count, barriers);
			for (UINT n = 0; n < cmd->_resolve_count; ++n) {
				const crgpu_command_list_d3d12::resolve &r = cmd->_resolves[n];
				D3D12_RECT rect                            = cmd->_resolve_regions[n].SrcRect;
				cmdList->ResolveSubresourceRegion(r.dst, r.dst_subresource, 0, 0, r.src, 0, &rect, r.format, r.mode);
			}
			for (UINT n = 0; n < cmd->_resolve_count; ++n) {
				barriers[n].Transition.StateBefore = D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
				barriers[n].Transition.StateAfter  = cmd->_resolves[n].src_state;
			}
			cmdList->ResourceBarrier(cmd->_resolve_count, barriers);
		}
		for (UINT n = 0; n < cmd->_resolve_count; ++n) {
			D3D12_RESOURCE_BARRIER &b = barriers[n];
			b                         = {};
			b.Type                    = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			b.Transition.pResource    = cmd->_resolves[n].dst;
			b.Transition.StateBefore  = D3D12_RESOURCE_STATE_RESOLVE_DEST;
			b.Transition.StateAfter   = cmd->_resolves[n].dst_state;
			b.Transition.Subresource  = cmd->_resolves[n].dst_subresource;
		}
		cmdList->ResourceBarrier(cmd->_resolve_count, barriers);
		cmd->_resolve_count = 0;
	}
	if (cmd->_end_timestamp_heap) {
		cmd->_d3d_cmd_list->EndQuery(cmd->_end_timestamp_heap, D3D12_QUERY_TYPE_TIMESTAMP, cmd->_end_timestamp_index);
		cmd->_end_timestamp_heap = nullptr;
	}
}

// crgpu_command_list_clear_color_attachment / crgpu_command_list_clear_depth_attachment —
// D3D12's own implementation (every backend implements this pair natively;
// there is no shared cross-backend fallback). ClearRenderTargetView/
// ClearDepthStencilView need no active render pass at all, so a standalone
// clear here skips BeginRenderPass/EndRenderPass entirely instead of paying
// for a full (if transient) render-pass setup just to clear one view.
void crgpu_command_list_clear_color_attachment(
    crgpu_command_list cmd,
    crgpu_image_view attachment,
    float r,
    float g,
    float b,
    float a,
    uint32_t width,
    uint32_t height) {
	(void)width;
	(void)height; // ClearRenderTargetView clears the view's full extent.
	if (!cmd || !attachment)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_clear_color_attachment", "cmd"))
		return;
	if (CR_STALE(attachment, "crgpu_command_list_clear_color_attachment", "attachment"))
		return;

	crgpu_image_view_d3d12 *view = (crgpu_image_view_d3d12 *)attachment;
	ID3D12Device *device = view->_image->_device->_d3d_device.Get();
	ID3D12GraphicsCommandList *cmdList = cmd->_d3d_cmd_list.Get();

	D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
	heapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
	heapDesc.NumDescriptors = 1;
	heapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap;
	if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&rtvHeap))))
		return;

	D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvHeap->GetCPUDescriptorHandleForHeapStart();
	device->CreateRenderTargetView(
	    view->_image->_d3d_resource.Get(), &view->_d3d_view_desc._rtv, rtvHandle);

	float clearColor[4] = {r, g, b, a};
	cmdList->ClearRenderTargetView(rtvHandle, clearColor, 0, nullptr);
	// rtvHeap released here — safe: ClearRenderTargetView records the CPU
	// descriptor's contents by value, same as BeginRenderPass above.
}

void crgpu_command_list_clear_depth_attachment(
    crgpu_command_list cmd,
    crgpu_image_view attachment,
    bool clear_depth,
    bool clear_stencil,
    float depth,
    uint32_t stencil,
    uint32_t width,
    uint32_t height) {
	(void)width;
	(void)height; // ClearDepthStencilView clears the view's full extent.
	if (!cmd || !attachment)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_clear_depth_attachment", "cmd"))
		return;
	if (CR_STALE(attachment, "crgpu_command_list_clear_depth_attachment", "attachment"))
		return;
	if (!clear_depth && !clear_stencil)
		return;

	crgpu_image_view_d3d12 *view = (crgpu_image_view_d3d12 *)attachment;
	ID3D12Device *device = view->_image->_device->_d3d_device.Get();
	ID3D12GraphicsCommandList *cmdList = cmd->_d3d_cmd_list.Get();

	D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
	heapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
	heapDesc.NumDescriptors = 1;
	heapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> dsvHeap;
	if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&dsvHeap))))
		return;

	D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dsvHeap->GetCPUDescriptorHandleForHeapStart();
	device->CreateDepthStencilView(
	    view->_image->_d3d_resource.Get(), &view->_d3d_view_desc._dsv, dsvHandle);

	UINT flags = 0;
	if (clear_depth)
		flags |= D3D12_CLEAR_FLAG_DEPTH;
	if (clear_stencil)
		flags |= D3D12_CLEAR_FLAG_STENCIL;

	cmdList->ClearDepthStencilView(
	    dsvHandle, (D3D12_CLEAR_FLAGS)flags, depth, (UINT8)stencil, 0, nullptr);
}

} // extern "C"

#endif // CRGPU_COMPILE_D3D12_API
