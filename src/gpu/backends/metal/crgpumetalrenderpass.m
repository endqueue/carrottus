//
// Carrottus GPU Metal backend - render pass / render pipeline descriptors.
// crgpu_command_list_begin_rendering/end_rendering and the buffer/image copy
// functions below (via MTLBlitCommandEncoder) are implemented against real
// Apple hardware. crgpu_command_list_blit_image implements only a blit that is a
// copy (same size, orientation and pixel format); a scaling, flipping or
// format-converting one is reported and records nothing.
//

#if CRGPU_COMPILE_METAL_API

#include "crgpu.h"
#include "crcore.h"
#include "crgpumetal.h"
#include "../../crgpushared.h"
#include <Metal/Metal.h>
#include <assert.h>
#include <stdio.h>
#include "../../../crstructbase.h"

// CRGPU_IMAGE_LAYOUT is a Vulkan/D3D12-shaped state machine (UNDEFINED,
// COLOR_ATTACHMENT_OPTIMAL, SHADER_READ_ONLY, ...) that Metal has no
// equivalent to at all - a texture is usable as a render target,
// shader-read resource, or blit source/destination interchangeably with no
// transition call, ever. The three barrier functions below make no
// transition for any recognized layout value (TRANSFER_DST to itself ends
// the open blit encoder, card S109: crgpumetal___internal_order_transfers);
// this only rejects (silently, with
// a diagnostic) a value outside the defined enum range, which is a caller
// bug (garbage/uninitialized input) on every backend, not a Metal
// limitation - there is nothing in the recognized range Metal "doesn't
// support," since none of it does anything here regardless.
static bool crgpumetal___internal_layout_recognized(CRGPU_IMAGE_LAYOUT layout) {
	// The read-only depth layouts (card A11, 0.7.0) are the enum's last.
	return layout <= CRGPU_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY;
}

// TRANSFER_DST to TRANSFER_DST orders copies and blits (card S109, Q5): it
// ends the list's open blit encoder, so the next copy or blit opens
// another. Metal's hazard tracking orders a tracked resource's accesses
// between encoders; whether it orders two blits of one encoder writing the
// same bytes Apple doesn't say. Any other pair records nothing. Not verified
// yet (card X64): written on Fedora, not compiled.
static void crgpumetal___internal_order_transfers(crgpu_command_list_metal *cmd_list_metal, CRGPU_IMAGE_LAYOUT old_layout,
                                                  CRGPU_IMAGE_LAYOUT new_layout) {
	if (old_layout == CRGPU_IMAGE_LAYOUT_TRANSFER_DST && new_layout == CRGPU_IMAGE_LAYOUT_TRANSFER_DST)
		crgpumetal___internal_end_active_blit_encoder(cmd_list_metal);
}

void crgpu_command_list_image_barrier(
    crgpu_command_list cmd,
    crgpu_image image,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout) {
	if (!cmd || !image)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_image_barrier", "cmd"))
		return;
	if (CR_STALE(image, "crgpu_command_list_image_barrier", "image"))
		return;
	if (!crgpumetal___internal_layout_recognized(old_layout) ||
	    !crgpumetal___internal_layout_recognized(new_layout)) {
		printf("crgpu: crgpu_command_list_image_barrier - unrecognized CRGPU_IMAGE_LAYOUT value\n");
		return;
	}

	// Nothing else - see the note above crgpumetal___internal_layout_recognized.
	crgpumetal___internal_order_transfers((crgpu_command_list_metal *)cmd, old_layout, new_layout);
}

void crgpu_command_list_image_barrier_view(
    crgpu_command_list cmd,
    crgpu_image_view image_view,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout) {
	if (!cmd || !image_view)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_image_barrier_view", "cmd"))
		return;
	if (CR_STALE(image_view, "crgpu_command_list_image_barrier_view", "image_view"))
		return;
	if (!crgpumetal___internal_layout_recognized(old_layout) ||
	    !crgpumetal___internal_layout_recognized(new_layout)) {
		printf("crgpu: crgpu_command_list_image_barrier_view - unrecognized CRGPU_IMAGE_LAYOUT value\n");
		return;
	}

	// Nothing else - see the note above crgpumetal___internal_layout_recognized.
	crgpumetal___internal_order_transfers((crgpu_command_list_metal *)cmd, old_layout, new_layout);
}

void crgpu_command_list_image_barrier_subresource(
    crgpu_command_list cmd,
    crgpu_image image,
    const crgpu_image_view_desc_subresource_range *range,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout) {
	if (!cmd || !image || !range)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_image_barrier_subresource", "cmd"))
		return;
	if (CR_STALE(image, "crgpu_command_list_image_barrier_subresource", "image"))
		return;
	if (!crgpumetal___internal_layout_recognized(old_layout) ||
	    !crgpumetal___internal_layout_recognized(new_layout)) {
		printf("crgpu: crgpu_command_list_image_barrier_subresource - unrecognized CRGPU_IMAGE_LAYOUT value\n");
		return;
	}

	// Nothing else - see the note above crgpumetal___internal_layout_recognized.
	crgpumetal___internal_order_transfers((crgpu_command_list_metal *)cmd, old_layout, new_layout);
}

// Ends and releases _active_blit_encoder if one is active. Shared with
// crgpu_command_list_begin_rendering below and
// crgpumetal___internal_ensure_compute_encoder (crgpumetalcommand.m) -
// see this function's declaration in crgpumetal.h.
void crgpumetal___internal_end_active_blit_encoder(crgpu_command_list_metal *cmd_list_metal) {
	if (!cmd_list_metal || !cmd_list_metal->_active_blit_encoder)
		return;
	[cmd_list_metal->_active_blit_encoder endEncoding];
	[cmd_list_metal->_active_blit_encoder release];
	cmd_list_metal->_active_blit_encoder = nil;
}

// Returns the active blit encoder, lazily opening one (ending any active
// render/compute encoder first - Metal disallows two live encoders of
// different kinds on one command buffer at once, see _active_blit_encoder's
// comment in crgpumetal.h) if none exists yet.
static id<MTLBlitCommandEncoder> crgpumetal___internal_ensure_blit_encoder(
    crgpu_command_list_metal *cmd_list_metal) {
	// Every caller is a copy or a blit, an event of the record: the compute
	// pipeline ends, whichever encoder was open (a compute encoder is opened
	// only by a dispatch, so one bound since this blit encoder opened may
	// have none).
	crgpu___bound_compute_break(&cmd_list_metal->_bound);
	if (cmd_list_metal->_active_blit_encoder)
		return cmd_list_metal->_active_blit_encoder;

	if (cmd_list_metal->_active_render_encoder) {
		[cmd_list_metal->_active_render_encoder endEncoding];
		[cmd_list_metal->_active_render_encoder release];
		cmd_list_metal->_active_render_encoder = nil;
	}
	crgpumetal___internal_end_active_compute_encoder(cmd_list_metal);

	// In a pool of its own, as crgpumetal___internal_ensure_compute_encoder
	// makes its encoder.
	@autoreleasepool {
		cmd_list_metal->_active_blit_encoder = [[cmd_list_metal->_command_buffer_mtl blitCommandEncoder] retain];
	}
	return cmd_list_metal->_active_blit_encoder;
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

	crgpu_command_list_metal *cmd_metal = (crgpu_command_list_metal *)cmd;
	crgpu_buffer_metal *src_metal       = (crgpu_buffer_metal *)src_buffer;
	crgpu_buffer_metal *dst_metal       = (crgpu_buffer_metal *)dst_buffer;

	id<MTLBlitCommandEncoder> encoder = crgpumetal___internal_ensure_blit_encoder(cmd_metal);
	[encoder copyFromBuffer:src_metal->_buffer_mtl
	            sourceOffset:src_offset
	                toBuffer:dst_metal->_buffer_mtl
	       destinationOffset:dst_offset
	                    size:size];
}

// The blit encoder's sourceOffset/destinationOffset: a multiple of the
// pixel size, or of the block size for a compressed format. Its bytes per
// row need no more than whole blocks. Both 0 for a format with no block,
// which the copies' checks refuse before reading them.
static uint64_t crgpumetal___copy_offset_alignment(crgpu___texel_block block) { return block.bytes; }

static uint64_t crgpumetal___copy_row_pitch_alignment(crgpu___texel_block block) { return block.bytes; }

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

	crgpu_command_list_metal *cmd_metal = (crgpu_command_list_metal *)cmd;
	crgpu_image_metal *src_metal        = (crgpu_image_metal *)src_image;
	crgpu_buffer_metal *dst_metal       = (crgpu_buffer_metal *)dst_buffer;
	const crgpu___texel_block block     = crgpu___internal_texel_block(src_metal->_desc.format);
	crgpu___copy_layout layout;
	const CR_RESULT checked = crgpu___internal_check_buffer_image_copy(
	    &src_metal->_desc, &dst_metal->_desc, false, crgpumetal___copy_offset_alignment(block), crgpumetal___copy_row_pitch_alignment(block), desc, &layout);
	if (checked != CR_SUCCESS)
		return checked;

	// Bytes per row are a row of blocks and bytes per image a slice of them;
	// the size is in texels, stopping at the level's edge where the region
	// does (Metal's rule for a compressed texture).
	id<MTLBlitCommandEncoder> encoder = crgpumetal___internal_ensure_blit_encoder(cmd_metal);
	for (uint32_t layer = 0; layer < desc->array_layer_count; layer++) {
		[encoder copyFromTexture:src_metal->_texture_mtl
		                 sourceSlice:desc->base_array_layer + layer
		                 sourceLevel:desc->mip_level
		                sourceOrigin:MTLOriginMake(desc->image_x, desc->image_y, desc->image_z)
		                  sourceSize:MTLSizeMake(desc->width, desc->height, desc->depth)
		                    toBuffer:dst_metal->_buffer_mtl
		           destinationOffset:desc->buffer_offset + layer * layout.layer_bytes
		      destinationBytesPerRow:layout.row_pitch
		    destinationBytesPerImage:layout.slice_bytes];
	}
	return CR_SUCCESS;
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

	crgpu_command_list_metal *cmd_metal = (crgpu_command_list_metal *)cmd;
	crgpu_buffer_metal *src_metal       = (crgpu_buffer_metal *)src_buffer;
	crgpu_image_metal *dst_metal        = (crgpu_image_metal *)dst_image;
	const crgpu___texel_block block     = crgpu___internal_texel_block(dst_metal->_desc.format);
	crgpu___copy_layout layout;
	const CR_RESULT checked = crgpu___internal_check_buffer_image_copy(
	    &dst_metal->_desc, &src_metal->_desc, true, crgpumetal___copy_offset_alignment(block), crgpumetal___copy_row_pitch_alignment(block), desc, &layout);
	if (checked != CR_SUCCESS)
		return checked;

	id<MTLBlitCommandEncoder> encoder = crgpumetal___internal_ensure_blit_encoder(cmd_metal);
	for (uint32_t layer = 0; layer < desc->array_layer_count; layer++) {
		[encoder copyFromBuffer:src_metal->_buffer_mtl
		           sourceOffset:desc->buffer_offset + layer * layout.layer_bytes
		      sourceBytesPerRow:layout.row_pitch
		    sourceBytesPerImage:layout.slice_bytes
		             sourceSize:MTLSizeMake(desc->width, desc->height, desc->depth)
		              toTexture:dst_metal->_texture_mtl
		       destinationSlice:desc->base_array_layer + layer
		       destinationLevel:desc->mip_level
		      destinationOrigin:MTLOriginMake(desc->image_x, desc->image_y, desc->image_z)];
	}
	return CR_SUCCESS;
}

// Metal has no row-pitch alignment requirement for buffer<->texture copies
// beyond whole blocks (unlike D3D12's 256-byte footprint alignment): this
// reports the tightly packed size of the level, in rows of blocks, as the
// Vulkan backend does.
void crgpu_image_get_buffer_copy_size(
    crgpu_image image,
    uint32_t mip_level,
    uint64_t *out_row_pitch,
    uint64_t *out_total_size) {
	if (!image)
		return;
	if (CR_STALE(image, "crgpu_image_get_buffer_copy_size", "image"))
		return;
	crgpu___internal_tight_copy_size(&((crgpu_image_metal *)image)->_desc, mip_level, out_row_pitch, out_total_size);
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
	const crgpu___texel_block block = crgpu___internal_texel_block(((crgpu_image_metal *)image)->_desc.format);
	if (block.bytes == 0)
		return CR_RESULT_GPU_INVALID_FORMAT;
	*out_alignment = crgpumetal___copy_offset_alignment(block);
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
	const crgpu___texel_block block = crgpu___internal_texel_block(((crgpu_image_metal *)image)->_desc.format);
	if (block.bytes == 0)
		return CR_RESULT_GPU_INVALID_FORMAT;
	*out_alignment = crgpumetal___copy_row_pitch_alignment(block);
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

	crgpu_command_list_metal *cmd_metal = (crgpu_command_list_metal *)cmd;
	crgpu_image_metal *src_metal        = (crgpu_image_metal *)src_image;
	crgpu_image_metal *dst_metal        = (crgpu_image_metal *)dst_image;
	if (!src_metal->_texture_mtl || !dst_metal->_texture_mtl)
		return;

	// Only a blit that is really a copy is implemented: regions of the same
	// size and orientation, between textures of one pixel format, which
	// MTLBlitCommandEncoder copies directly (desc->filter never applies).
	// Resampling or converting needs the shader-based pass crgpu.h
	// describes for this backend, which doesn't exist yet - such a blit is
	// reported and records nothing.
	bool same_size = desc->src_x1 > desc->src_x0 && desc->src_y1 > desc->src_y0 && desc->src_z1 > desc->src_z0 &&
	                 desc->src_x1 - desc->src_x0 == desc->dst_x1 - desc->dst_x0 &&
	                 desc->src_y1 - desc->src_y0 == desc->dst_y1 - desc->dst_y0 &&
	                 desc->src_z1 - desc->src_z0 == desc->dst_z1 - desc->dst_z0 &&
	                 desc->dst_x1 > desc->dst_x0 && desc->dst_y1 > desc->dst_y0 && desc->dst_z1 > desc->dst_z0 &&
	                 desc->src_array_layer_count == desc->dst_array_layer_count;
	if (!same_size || src_metal->_texture_mtl.pixelFormat != dst_metal->_texture_mtl.pixelFormat) {
		printf("crgpu: crgpu_command_list_blit_image - scaling, flipping and format-converting blits aren't implemented on Metal\n");
		return;
	}

	id<MTLBlitCommandEncoder> encoder = crgpumetal___internal_ensure_blit_encoder(cmd_metal);
	for (uint32_t layer = 0; layer < desc->src_array_layer_count; layer++) {
		[encoder copyFromTexture:src_metal->_texture_mtl
		             sourceSlice:desc->src_base_array_layer + layer
		             sourceLevel:desc->src_mip_level
		            sourceOrigin:MTLOriginMake(desc->src_x0, desc->src_y0, desc->src_z0)
		              sourceSize:MTLSizeMake(desc->src_x1 - desc->src_x0, desc->src_y1 - desc->src_y0, desc->src_z1 - desc->src_z0)
		               toTexture:dst_metal->_texture_mtl
		        destinationSlice:desc->dst_base_array_layer + layer
		        destinationLevel:desc->dst_mip_level
		       destinationOrigin:MTLOriginMake(desc->dst_x0, desc->dst_y0, desc->dst_z0)];
	}
}

static MTLLoadAction crgpumetal___internal_load_action(CRGPU_LOAD_OP op) {
	switch (op) {
	case CRGPU_LOAD_OP_LOAD:  return MTLLoadActionLoad;
	case CRGPU_LOAD_OP_CLEAR: return MTLLoadActionClear;
	default:                    return MTLLoadActionDontCare;
	}
}

static MTLStoreAction crgpumetal___internal_store_action(CRGPU_STORE_OP op) {
	switch (op) {
	case CRGPU_STORE_OP_STORE: return MTLStoreActionStore;
	default:                     return MTLStoreActionDontCare;
	}
}

void crgpu_command_list_begin_rendering(
    crgpu_command_list cmd,
    const crgpu_rendering_begin_desc *desc) {
	if (!cmd || !desc)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_begin_rendering", "cmd"))
		return;
	// The base, its chain and a read-only depth attachment's rules (card
	// A11), written once (crgpushared.c). Metal has no layouts: a read-only
	// aspect is loaded and stored (checked) like any other, and what makes
	// it read-only is the pipelines' depth-stencil states, which don't
	// write it (crgpu.h).
	const crgpu_image_view_metal *checked_depth_view = (const crgpu_image_view_metal *)desc->depth_attachment.image_view;
	CRGPU_IMAGE_LAYOUT depth_layout                  = CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	const crgpu_rendering_resolve_desc *resolve       = NULL;
	uint32_t sample_count                            = 1; // read by the checks only
	if (!crgpu___internal_check_rendering_begin(desc, checked_depth_view ? checked_depth_view->_parent_image->_desc.format : CRGPU_FORMAT_UNKNOWN,
	                                            &((crgpu_command_list_metal *)cmd)->_parent_allocator->_parent_device->_adapter->_facts,
	                                            &depth_layout, &resolve, &sample_count))
		return;
	(void)depth_layout;
	(void)sample_count;

	crgpu_command_list_metal *cmd_metal = (crgpu_command_list_metal *)cmd;

	// Metal disallows two live encoders of different kinds on one command
	// buffer at once - end any compute or blit encoder left active by
	// crgpu_command_list_bind_compute_pipeline/crgpu_command_list_dispatch or
	// crgpu_command_list_copy_buffer/_copy_buffer_to_image/_copy_image_to_buffer
	// before opening the render encoder below (crgpumetalcommand.m).
	crgpumetal___internal_end_active_compute_encoder(cmd_metal);
	crgpumetal___internal_end_active_blit_encoder(cmd_metal);
	// A new render encoder starts with no pipeline; the compute one ended.
	crgpu___bound_pass_begin(&cmd_metal->_bound);
	cmd_metal->_bound_pipeline         = NULL;
	cmd_metal->_bound_compute_pipeline = NULL;

	// The list's own descriptor, every field this call sets cleared first:
	// an attachment a pass doesn't name has no texture, and no sample buffer
	// is attached unless the pass asks for timestamps.
	MTLRenderPassDescriptor *pass_desc = cmd_metal->_pass_desc_mtl;
	for (uint32_t i = 0; i < CRGPU_MAX_COLOR_ATTACHMENTS; i++) {
		pass_desc.colorAttachments[i].texture        = nil;
		pass_desc.colorAttachments[i].resolveTexture = nil;
	}
	pass_desc.depthAttachment.texture                  = nil;
	pass_desc.depthAttachment.resolveTexture           = nil;
	pass_desc.stencilAttachment.texture                = nil;
	pass_desc.sampleBufferAttachments[0].sampleBuffer = nil;
	// The actions too: Metal validates the depth and stencil store actions
	// together (a resolve beside a plain store is refused) even with no
	// stencil texture, so an earlier pass's are never left behind.
	pass_desc.depthAttachment.loadAction    = MTLLoadActionDontCare;
	pass_desc.depthAttachment.storeAction   = MTLStoreActionDontCare;
	pass_desc.stencilAttachment.loadAction  = MTLLoadActionDontCare;
	pass_desc.stencilAttachment.storeAction = MTLStoreActionDontCare;

	uint32_t color_count = desc->color_attachment_count;
	if (color_count > CRGPU_MAX_COLOR_ATTACHMENTS)
		color_count = CRGPU_MAX_COLOR_ATTACHMENTS;

	for (uint32_t i = 0; i < color_count; i++) {
		const crgpu_color_attachment_desc *src = &desc->color_attachments[i];
		crgpu_image_view_metal *view           = (crgpu_image_view_metal *)src->image_view;
		if (!view || !view->_texture_view_mtl)
			continue;

		MTLRenderPassColorAttachmentDescriptor *attach = pass_desc.colorAttachments[i];
		attach.texture                                 = view->_texture_view_mtl;
		attach.loadAction                              = crgpumetal___internal_load_action(src->load_op);
		attach.storeAction                             = crgpumetal___internal_store_action(src->store_op);
		attach.clearColor = MTLClearColorMake(src->clear_color[0], src->clear_color[1], src->clear_color[2], src->clear_color[3]);
		// A colour resolve (card A4): averaged into the resolve view, the
		// samples kept or not by the attachment's own store operation.
		if (resolve && resolve->color_resolve_views[i]) {
			attach.resolveTexture = ((const crgpu_image_view_metal *)resolve->color_resolve_views[i])->_texture_view_mtl;
			attach.storeAction    = src->store_op == CRGPU_STORE_OP_STORE ? MTLStoreActionStoreAndMultisampleResolve
			                                                              : MTLStoreActionMultisampleResolve;
		}
	}

	if (desc->depth_attachment.image_view) {
		crgpu_image_view_metal *view = (crgpu_image_view_metal *)desc->depth_attachment.image_view;
		if (view->_texture_view_mtl) {
			pass_desc.depthAttachment.texture     = view->_texture_view_mtl;
			pass_desc.depthAttachment.loadAction  = crgpumetal___internal_load_action(desc->depth_attachment.depth_load_op);
			pass_desc.depthAttachment.storeAction = crgpumetal___internal_store_action(desc->depth_attachment.depth_store_op);
			pass_desc.depthAttachment.clearDepth  = desc->depth_attachment.clear_depth;
			// A depth resolve (card A4): a depth format with no stencil
			// (checked), by the mode's filter.
			if (resolve && resolve->depth_resolve_view) {
				pass_desc.depthAttachment.resolveTexture =
				    ((const crgpu_image_view_metal *)resolve->depth_resolve_view)->_texture_view_mtl;
				pass_desc.depthAttachment.depthResolveFilter =
				    resolve->depth_resolve_mode == CRGPU_RESOLVE_MODE_SAMPLE_ZERO ? MTLMultisampleDepthResolveFilterSample0
				    : resolve->depth_resolve_mode == CRGPU_RESOLVE_MODE_MIN       ? MTLMultisampleDepthResolveFilterMin
				                                                                  : MTLMultisampleDepthResolveFilterMax;
				pass_desc.depthAttachment.storeAction = desc->depth_attachment.depth_store_op == CRGPU_STORE_OP_STORE
				                                            ? MTLStoreActionStoreAndMultisampleResolve
				                                            : MTLStoreActionMultisampleResolve;
			}

			// A view of a depth and stencil texture in its own format is the
			// stencil attachment too: the format table's stencil aspect
			// (Depth32Float_Stencil8, the only such format it has). A view of
			// the stencil alone is in another format and isn't.
			const crgpumetal_format_info *depth_info = crgpumetal___format_info(view->_parent_image->_desc.format);
			if ((depth_info->aspects & CRGPU_IMAGE_ASPECT_STENCIL) && view->_texture_view_mtl.pixelFormat == depth_info->pixel) {
				pass_desc.stencilAttachment.texture      = view->_texture_view_mtl;
				pass_desc.stencilAttachment.loadAction   = crgpumetal___internal_load_action(desc->depth_attachment.stencil_load_op);
				pass_desc.stencilAttachment.storeAction  = crgpumetal___internal_store_action(desc->depth_attachment.stencil_store_op);
				pass_desc.stencilAttachment.clearStencil = desc->depth_attachment.clear_stencil;
			}
		}
	}

	pass_desc.renderTargetWidth  = desc->width;
	pass_desc.renderTargetHeight = desc->height;
	// 0 is Metal's own value for a pass that is not layered. A layered pass
	// needs a device created with CRGPU_FEATURE_LAYERED_RENDERING, on every
	// backend (crgpu.h, crgpu_rendering_begin_desc::layer_count).
	assert((desc->layer_count == 0 ||
	        (cmd_metal->_parent_allocator->_parent_device->_features & CRGPU_FEATURE_LAYERED_RENDERING)) &&
	       "crgpu_command_list_begin_rendering: a layered pass on a device created without CRGPU_FEATURE_LAYERED_RENDERING");
	pass_desc.renderTargetArrayLength = desc->layer_count;

	// The pass's start and end are the boundaries of its stages: the
	// vertex stage's start and the fragment stage's end, which Apple GPUs
	// sample and nothing in between (crgpu.h, "Timestamps").
	if (desc->timestamp_set) {
		MTLRenderPassSampleBufferAttachmentDescriptor *sample = pass_desc.sampleBufferAttachments[0];
		sample.sampleBuffer               = desc->timestamp_set->_sample_buffer_mtl;
		sample.startOfVertexSampleIndex   = desc->timestamp_begin_index;
		sample.endOfVertexSampleIndex     = MTLCounterDontSample;
		sample.startOfFragmentSampleIndex = MTLCounterDontSample;
		sample.endOfFragmentSampleIndex   = desc->timestamp_end_index;
	}

	// -renderCommandEncoderWithDescriptor: returns an autoreleased encoder
	// (same as -nextDrawable in crgpumetalswapchain.m), which keeps its
	// command buffer. It is made in a pool of its own and retained inside
	// it, so the retain is its only reference when this returns, whether or
	// not the caller has a pool that ever drains; released in
	// crgpu_command_list_end_rendering (crgpumetal___internal_drop_recording
	// for a pass never ended).
	@autoreleasepool {
		cmd_metal->_active_render_encoder = [[cmd_metal->_command_buffer_mtl renderCommandEncoderWithDescriptor:pass_desc] retain];
	}
	// What lies outside the clip volume's depth (z < 0 or z > w) is
	// clipped, as D3D12 and Vulkan clip it: Carrottus GPU has no depth
	// clamp option, so clipping is what every backend does. Metal's default
	// is the same, but it is set here rather than left to a default
	// (card S84; crgpu_objects_test's "the clip volume's depth").
	[cmd_metal->_active_render_encoder setDepthClipMode:MTLDepthClipModeClip];
	// The encoder has what it needs; the kept descriptor holds no texture
	// past the pass.
	for (uint32_t i = 0; i < color_count; i++) {
		pass_desc.colorAttachments[i].texture        = nil;
		pass_desc.colorAttachments[i].resolveTexture = nil;
	}
	pass_desc.depthAttachment.texture                  = nil;
	pass_desc.depthAttachment.resolveTexture           = nil;
	pass_desc.stencilAttachment.texture                = nil;
	pass_desc.sampleBufferAttachments[0].sampleBuffer = nil;
	cmd_metal->_encoder_pipeline_state_mtl      = nil;
	cmd_metal->_encoder_depth_stencil_state_mtl = nil;
	cmd_metal->_encoder_rasterizer_set          = false;
	cmd_metal->_encoder_depth_bounds[0]         = 0.0f;
	cmd_metal->_encoder_depth_bounds[1]         = 1.0f;
	cmd_metal->_encoder_stencil_reference       = 0;
	cmd_metal->_encoder_viewport_count          = 0;
	cmd_metal->_encoder_scissor_rect_count      = 0;
	memset(cmd_metal->_encoder_vertex_buffers, 0, sizeof(cmd_metal->_encoder_vertex_buffers));
	memset(cmd_metal->_encoder_vertex_sets, 0, sizeof(cmd_metal->_encoder_vertex_sets));
	memset(cmd_metal->_encoder_object_sets, 0, sizeof(cmd_metal->_encoder_object_sets));
	memset(cmd_metal->_encoder_mesh_sets, 0, sizeof(cmd_metal->_encoder_mesh_sets));
	memset(cmd_metal->_encoder_fragment_sets, 0, sizeof(cmd_metal->_encoder_fragment_sets));
}

void crgpu_command_list_end_rendering(crgpu_command_list cmd) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_end_rendering", "cmd"))
		return;

	crgpu_command_list_metal *cmd_metal = (crgpu_command_list_metal *)cmd;
	if (!cmd_metal->_active_render_encoder)
		return;

	[cmd_metal->_active_render_encoder endEncoding];
	[cmd_metal->_active_render_encoder release];
	cmd_metal->_active_render_encoder = nil;
}

// crgpu_command_list_clear_color_attachment / crgpu_command_list_clear_depth_attachment —
// Metal's native idiom for clearing an attachment already *is*
// MTLRenderPassDescriptor.colorAttachments[i].loadAction = .clear, which is
// exactly what begin/end-with-LOAD_OP_CLEAR expresses; there is no separate
// Metal clear command to call instead the way D3D12/Vulkan have. This is
// pure composition of the two functions above (no new Metal API surface),
// so it's correct today even though begin/end_rendering are still stubs —
// nothing here needs revisiting once those are implemented for real.
void crgpu_command_list_clear_color_attachment(
    crgpu_command_list cmd,
    crgpu_image_view attachment,
    float r,
    float g,
    float b,
    float a,
    uint32_t width,
    uint32_t height) {
	if (!cmd || !attachment)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_clear_color_attachment", "cmd"))
		return;
	if (CR_STALE(attachment, "crgpu_command_list_clear_color_attachment", "attachment"))
		return;

	crgpu_color_attachment_desc color = {0};
	color.image_view     = attachment;
	color.load_op        = CRGPU_LOAD_OP_CLEAR;
	color.store_op       = CRGPU_STORE_OP_STORE;
	color.clear_color[0] = r;
	color.clear_color[1] = g;
	color.clear_color[2] = b;
	color.clear_color[3] = a;

	crgpu_rendering_begin_desc desc = {0};
	desc.base.type = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	desc.color_attachments[0]   = color;
	desc.color_attachment_count = 1;
	desc.width                  = width;
	desc.height                 = height;

	crgpu_command_list_begin_rendering(cmd, &desc);
	crgpu_command_list_end_rendering(cmd);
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
	if (!cmd || !attachment)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_clear_depth_attachment", "cmd"))
		return;
	if (CR_STALE(attachment, "crgpu_command_list_clear_depth_attachment", "attachment"))
		return;
	if (!clear_depth && !clear_stencil)
		return;

	crgpu_rendering_begin_desc desc = {0};
	desc.base.type = CR_STRUCT_TYPE_GPU_RENDERING_BEGIN_DESC;
	desc.depth_attachment.image_view       = attachment;
	desc.depth_attachment.depth_load_op    = clear_depth ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
	desc.depth_attachment.depth_store_op   = CRGPU_STORE_OP_STORE;
	desc.depth_attachment.stencil_load_op  = clear_stencil ? CRGPU_LOAD_OP_CLEAR : CRGPU_LOAD_OP_LOAD;
	desc.depth_attachment.stencil_store_op = CRGPU_STORE_OP_STORE;
	desc.depth_attachment.clear_depth      = depth;
	desc.depth_attachment.clear_stencil    = stencil;
	desc.width  = width;
	desc.height = height;

	crgpu_command_list_begin_rendering(cmd, &desc);
	crgpu_command_list_end_rendering(cmd);
}

void crgpu_command_list_pipeline_barrier(
    crgpu_command_list cmd,
    const crgpu_buffer_barrier *buffer_barriers,
    uint32_t buffer_barrier_count,
    const crgpu_image_barrier *image_barriers,
    uint32_t image_barrier_count) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_pipeline_barrier", "cmd"))
		return;
	if (buffer_barrier_count > 0 && !buffer_barriers)
		return;
	for (uint32_t buffer_barriers_i = 0; buffer_barriers_i < buffer_barrier_count; ++buffer_barriers_i)
		if (cr_struct_check(&buffer_barriers[buffer_barriers_i].base, CR_STRUCT_TYPE_GPU_BUFFER_BARRIER) != CR_SUCCESS)
			return;
	if (image_barrier_count > 0 && !image_barriers)
		return;
	for (uint32_t image_barriers_i = 0; image_barriers_i < image_barrier_count; ++image_barriers_i)
		if (cr_struct_check(&image_barriers[image_barriers_i].base, CR_STRUCT_TYPE_GPU_IMAGE_BARRIER) != CR_SUCCESS)
			return;

	// An entry from COPY_DEST to COPY_DEST orders copies and blits (card
	// S109, Q5): it ends the list's open blit encoder, as
	// crgpumetal___internal_order_transfers() does for the layout calls.
	for (uint32_t i = 0; i < buffer_barrier_count; ++i)
		if (buffer_barriers[i].state_before == CRGPU_RESOURCE_STATE_COPY_DEST && buffer_barriers[i].state_after == CRGPU_RESOURCE_STATE_COPY_DEST)
			crgpumetal___internal_end_active_blit_encoder((crgpu_command_list_metal *)cmd);
	for (uint32_t i = 0; i < image_barrier_count; ++i)
		if (image_barriers[i].state_before == CRGPU_RESOURCE_STATE_COPY_DEST && image_barriers[i].state_after == CRGPU_RESOURCE_STATE_COPY_DEST)
			crgpumetal___internal_end_active_blit_encoder((crgpu_command_list_metal *)cmd);

	// Nothing else, deliberately - same underlying reason as the image_barrier
	// functions above (crgpumetal___internal_layout_recognized): resources
	// created against a device (not a heap, which is the only way to opt out
	// via MTLHazardTrackingModeUntracked - see crgpumetalbuffer.m/
	// crgpumetalimage.m, neither of which does) are automatically
	// hazard-tracked by Metal, which inserts the required execution
	// dependency between encoders on the same command buffer that
	// read/write the same resource (Write-After-Write, Write-After-Read,
	// Read-After-Write) with no explicit call needed - this is what makes
	// "compute writes a buffer, then a later render pass on the same command
	// buffer reads it as an indirect-draw argument buffer" correct with zero
	// code here.
	//
	// This does NOT cover a dependency spanning two different command
	// buffers or queues, where automatic tracking can't reach - that case
	// needs an explicit id<MTLFence> (update on the writer's encoder before
	// it ends, wait on the reader's encoder after it begins - see
	// ../../../CLAUDE.md's note on MTLFence belonging here, not in fence/
	// semaphore). Left unimplemented until a caller actually needs
	// cross-command-buffer buffer/image synchronization; this call's single
	// (cmd, before, after) shape has no active encoder to attach
	// update/waitForFence calls to at the point it's invoked, so it can't be
	// expressed generically for that case without a bigger signature change.
}

#endif // CRGPU_COMPILE_METAL_API
