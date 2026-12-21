
#if CRGPU_COMPILE_D3D12_API

#include "crgpud3d12.hpp"
#include <cassert>
#include <cstring>
#include "../../../crstructbase.h"

extern "C" {

CR_RESULT crgpu_command_queue_get(
    crgpu_device device,
    CRGPU_COMMAND_LIST_TYPE type,
    uint32_t index,
    crgpu_command_queue *out_queue) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_command_queue_get", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	crgpu_command_queue *queues = nullptr;
	uint32_t count                = 0;
	switch (type) {
	case CRGPU_COMMAND_LIST_TYPE_DIRECT:
		queues = device->_cmd_queues_direct;
		count  = device->_cmd_queue_count_direct;
		break;
	case CRGPU_COMMAND_LIST_TYPE_COMPUTE:
		queues = device->_cmd_queues_compute;
		count  = device->_cmd_queue_count_compute;
		break;
	case CRGPU_COMMAND_LIST_TYPE_COPY:
		queues = device->_cmd_queues_copy;
		count  = device->_cmd_queue_count_copy;
		break;
	default:
		// Bundles aren't submitted to a queue, on any backend.
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	}
	if (index >= count)
		return CR_RESULT_INDEX_OUT_OF_RANGE;
	if (!out_queue)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_queue = queues[index];
	return CR_SUCCESS;
}

CR_RESULT crgpu_command_queue_submit_lists(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count) {
	if (!queue)
		return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
	if (CR_STALE(queue, "crgpu_command_queue_submit_lists", "queue"))
		return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
	if (!cmd_lists)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (cmd_list_count == 0)
		return CR_RESULT_ZERO_SIZE;
	if (FAILED(queue->_device->_d3d_device->GetDeviceRemovedReason()))
		return CR_RESULT_GPU_DEVICE_LOST;
	crgpu_d3d12___queue_enter(queue);
	queue->_scratch_lists.clear();
	if (queue->_scratch_lists.reserve(cmd_list_count) != EQ_SUCCESS) {
		crgpu_d3d12___queue_leave(queue);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	for (uint32_t i = 0; i < cmd_list_count; ++i)
		(void)queue->_scratch_lists.push(cmd_lists[i]->_d3d_cmd_list.Get());
	queue->_d3d_cmd_queue->ExecuteCommandLists(
	    static_cast<UINT>(cmd_list_count), queue->_scratch_lists.data);
	crgpu_d3d12___queue_leave(queue);
	return CR_SUCCESS;
}

CR_RESULT crgpu_command_queue_submit_lists_synced(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count,
    crgpu_swap_chain swap_chain) {
	if (!queue)
		return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
	if (CR_STALE(queue, "crgpu_command_queue_submit_lists_synced", "queue"))
		return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
	if (!cmd_lists)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (cmd_list_count == 0)
		return CR_RESULT_ZERO_SIZE;
	if (!swap_chain)
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
	if (CR_STALE(swap_chain, "crgpu_command_queue_submit_lists_synced", "swap_chain"))
		return CR_RESULT_GPU_INVALID_SWAP_CHAIN;

	// crgpu_command_queue_submit with only the command lists and the swap chain set.
	crgpu_submit_desc desc = {};
	desc.base.type = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	desc.cmd_lists           = cmd_lists;
	desc.cmd_list_count      = cmd_list_count;
	desc.swap_chain          = swap_chain;
	return crgpu_command_queue_submit(queue, &desc);
}

CR_RESULT crgpu_command_allocator_create(
    crgpu_device device,
    const crgpu_command_allocator_desc *desc,
    crgpu_command_allocator *out_allocator) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_command_allocator_create", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const CR_RESULT base_sr = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!out_allocator)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	// The lists of an allocator are submitted to a queue of its kind, a
	// bundle's run inside a direct list: the device must have one.
	uint32_t queues = 0;
	switch (desc->type) {
	case CRGPU_COMMAND_LIST_TYPE_DIRECT:
	case CRGPU_COMMAND_LIST_TYPE_BUNDLE:
		queues = device->_cmd_queue_count_direct;
		break;
	case CRGPU_COMMAND_LIST_TYPE_COMPUTE:
		queues = device->_cmd_queue_count_compute;
		break;
	case CRGPU_COMMAND_LIST_TYPE_COPY:
		queues = device->_cmd_queue_count_copy;
		break;
	default:
		break;
	}
	if (queues == 0)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
	crgpu_command_allocator_d3d12 *pResult =
	    CR_NEW(&device->head.allocator, crgpu_command_allocator_d3d12);
	if (!pResult)
		return CR_RESULT_OUT_OF_MEMORY;
	pResult                 = new (pResult) crgpu_command_allocator_d3d12();
	pResult->head.allocator = device->head.allocator;
	CR_BIRTH_IN(pResult, &device->_quarantine);
	pResult->_device        = device;
    pResult->_d3d_cmd_list_type = crgpu_d3d12_get_command_list_type(desc->type);
    pResult->_type = desc->type;
	if (FAILED(device->_d3d_device->CreateCommandAllocator(
	        pResult->_d3d_cmd_list_type,
	        IID_PPV_ARGS(&pResult->_d3d_cmd_allocator)))) {
		pResult->~crgpu_command_allocator_d3d12();
		CR_DELETE(&device->head.allocator, crgpu_command_allocator_d3d12, pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}
	CRGPU___LIVE_ADD(&device->_live, CRGPU___OBJECT_COMMAND_ALLOCATOR);
	*out_allocator = pResult;
	return CR_SUCCESS;
}

void crgpu_command_allocator_destroy(crgpu_command_allocator allocator) {
	if (!allocator)
		return;
	if (CR_STALE(allocator, "crgpu_command_allocator_destroy", "allocator"))
		return;
	CRGPU___LIVE_REMOVE(&allocator->_device->_live, CRGPU___OBJECT_COMMAND_ALLOCATOR);
	CR_KILL(allocator);
	const CR_ALLOCATOR memory_allocator = allocator->head.allocator;
	cr_string_free(&memory_allocator, allocator->head.debug_name);
	CR_QUARANTINE_KEEP(quarantine, allocator);
	allocator->~crgpu_command_allocator_d3d12();
	CR_RETIRE(quarantine, &memory_allocator, crgpu_command_allocator_d3d12, allocator);
}

CR_RESULT
crgpu_command_allocator_reset(crgpu_command_allocator allocator) {
	if (!allocator)
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
	if (CR_STALE(allocator, "crgpu_command_allocator_reset", "allocator"))
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
#if _DEBUG
	// crgpu.h: no list of the allocator is open when it is reset.
	assert(!allocator->_open_list && "crgpu_command_allocator_reset: a list of this allocator is still open");
#endif
	if (FAILED(allocator->_d3d_cmd_allocator->Reset()))
		return CR_RESULT_API_SPECIFIC_FAILURE;
	return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_create(
    crgpu_command_allocator allocator, crgpu_command_list *out_cmd_list) {
	if (!allocator)
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
	if (CR_STALE(allocator, "crgpu_command_list_create", "allocator"))
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
    if (!out_cmd_list)
        return CR_RESULT_NULL_OUTPUT_PARAMETER;
    crgpu_command_list_d3d12 *pResult = CR_NEW(&allocator->_device->head.allocator, crgpu_command_list_d3d12);
    if (!pResult)
        return CR_RESULT_OUT_OF_MEMORY;
    pResult = new (pResult) crgpu_command_list_d3d12();
    pResult->head.allocator = allocator->_device->head.allocator;
    CR_BIRTH_IN(pResult, &allocator->_device->_quarantine);
    pResult->_allocator = allocator;
    pResult->_scratch_buffer_barriers = eq::array<D3D12_BUFFER_BARRIER>(&allocator->_device->_eq_allocator);
    pResult->_scratch_texture_barriers = eq::array<D3D12_TEXTURE_BARRIER>(&allocator->_device->_eq_allocator);
    pResult->_scratch_rects = eq::array<D3D12_RECT>(&allocator->_device->_eq_allocator);
    pResult->_scratch_geometries = eq::array<D3D12_RAYTRACING_GEOMETRY_DESC>(&allocator->_device->_eq_allocator);
    pResult->_scratch_addresses = eq::array<D3D12_GPU_VIRTUAL_ADDRESS>(&allocator->_device->_eq_allocator);
    if (FAILED(pResult->_allocator->_device->_d3d_device->CreateCommandList1(
        1, allocator->_d3d_cmd_list_type, D3D12_COMMAND_LIST_FLAG_NONE,
        IID_PPV_ARGS(&pResult->_d3d_cmd_list)
    ))) {
        pResult->~crgpu_command_list_d3d12();
        CR_DELETE(&allocator->_device->head.allocator, crgpu_command_list_d3d12, pResult);
        return CR_RESULT_API_SPECIFIC_FAILURE;
    }
	CRGPU___LIVE_ADD(&allocator->_device->_live, CRGPU___OBJECT_COMMAND_LIST);
	*out_cmd_list = pResult;
    return CR_SUCCESS;
}
void crgpu_command_list_destroy(crgpu_command_list cmd) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_destroy", "cmd")) return;
#if _DEBUG
    // A list destroyed open is not open any more.
    if (cmd->_allocator->_open_list == cmd)
        cmd->_allocator->_open_list = nullptr;
#endif
    CRGPU___LIVE_REMOVE(&cmd->_allocator->_device->_live, CRGPU___OBJECT_COMMAND_LIST);
    CR_KILL(cmd);
    const CR_ALLOCATOR allocator = cmd->head.allocator;
    cr_string_free(&allocator, cmd->head.debug_name);
    CR_QUARANTINE_KEEP(quarantine, cmd);
    cmd->~crgpu_command_list_d3d12();
    CR_RETIRE(quarantine, &allocator, crgpu_command_list_d3d12, cmd);
}
void crgpu_command_list_begin(crgpu_command_list cmd)
{
	if (!cmd) return;
	if (CR_STALE(cmd, "crgpu_command_list_begin", "cmd")) return;
#if _DEBUG
	// crgpu.h: one list of an allocator open at a time. D3D12 would
	// refuse the Reset below and leave the list closed.
	assert(!cmd->_allocator->_open_list && "crgpu_command_list_begin: a list of this allocator is already open; end it first");
	cmd->_allocator->_open_list = cmd;
#endif
	cmd->_d3d_cmd_list->Reset(
	    cmd->_allocator->_d3d_cmd_allocator.Get(), nullptr);
	// A list begins with no vertex buffer bound and no pipeline.
	memset(cmd->_vb_slots, 0, sizeof(cmd->_vb_slots));
	memset(cmd->_vb_pipeline_strides, 0, sizeof(cmd->_vb_pipeline_strides));
	memset(cmd->_vb_set_strides, 0, sizeof(cmd->_vb_set_strides));
	cmd->_vb_bound = 0;
	cmd->_vb_dirty = 0;
	crgpu___bound_begin(&cmd->_bound);
}
void crgpu_command_list_end(crgpu_command_list cmd)
{
	if (!cmd) return;
	if (CR_STALE(cmd, "crgpu_command_list_end", "cmd")) return;
	cmd->_d3d_cmd_list->Close();
#if _DEBUG
	if (cmd->_allocator->_open_list == cmd)
		cmd->_allocator->_open_list = nullptr;
#endif
}

// PIX's encoding of an event's text: metadata 1 is a null-terminated ANSI
// string (PIX_EVENT_ANSI_VERSION in pix3.h), which PIX and the debug layer
// read without WinPixEventRuntime.
static const UINT crgpu_d3d12_pix_event_ansi = 1;

void crgpu_command_list_begin_debug_label(crgpu_command_list cmd, const char *label) {
	if (!cmd) return;
	if (CR_STALE(cmd, "crgpu_command_list_begin_debug_label", "cmd")) return;
	crgpu___bound_compute_break(&cmd->_bound);
	const char *text = label ? label : "";
	cmd->_d3d_cmd_list->BeginEvent(crgpu_d3d12_pix_event_ansi, text, (UINT)(strlen(text) + 1));
}

void crgpu_command_list_end_debug_label(crgpu_command_list cmd) {
	if (!cmd) return;
	if (CR_STALE(cmd, "crgpu_command_list_end_debug_label", "cmd")) return;
	crgpu___bound_compute_break(&cmd->_bound);
	cmd->_d3d_cmd_list->EndEvent();
}
void crgpu_command_list_set_viewports(
    crgpu_command_list cmd,
    uint32_t first_viewport,
    uint32_t viewport_count,
    const CRGPU_VIEWPORT *viewports) {
	if (!cmd || !viewports || !viewport_count)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_viewports", "cmd"))
		return;
	//D3D12_VIEWPORT *d3dViewports;
	cmd->_d3d_cmd_list->RSSetViewports(
	    static_cast<UINT>(viewport_count),
	    reinterpret_cast<D3D12_VIEWPORT *>(
	        const_cast<CRGPU_VIEWPORT *>(viewports)));
}
void crgpu_command_list_set_scissor_rects(
    crgpu_command_list cmd,
    uint32_t first_scissor_rect,
    uint32_t scissor_rect_count,
    const CRGPU_SCISSOR_RECT *scissor_rects) {
	if (!cmd || !scissor_rects || !scissor_rect_count)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_scissor_rects", "cmd"))
		return;
	// CRGPU_SCISSOR_RECT is {x, y, width, height} floats; D3D12_RECT is
	// {left, top, right, bottom} LONGs -- not layout-compatible, needs a
	// real per-rect conversion rather than a reinterpret_cast.
	cmd->_scratch_rects.clear();
	if (cmd->_scratch_rects.resize(scissor_rect_count) != EQ_SUCCESS)
		return;
	D3D12_RECT *d3dRects = cmd->_scratch_rects.data;
	for (uint32_t i = 0; i < scissor_rect_count; ++i) {
		d3dRects[i].left   = (LONG)scissor_rects[i].x;
		d3dRects[i].top    = (LONG)scissor_rects[i].y;
		d3dRects[i].right  = (LONG)(scissor_rects[i].x + scissor_rects[i].width);
		d3dRects[i].bottom = (LONG)(scissor_rects[i].y + scissor_rects[i].height);
	}
	cmd->_d3d_cmd_list->RSSetScissorRects(
	    static_cast<UINT>(scissor_rect_count), d3dRects);
}
void crgpu_d3d12___flush_vertex_buffers(crgpu_command_list_d3d12 *cmd) {
	if (!cmd->_vb_dirty)
		return;
	uint32_t first = 0;
	while (!(cmd->_vb_dirty & (1u << first)))
		++first;
	uint32_t last = CRGPU_MAX_VERTEX_BINDINGS - 1;
	while (!(cmd->_vb_dirty & (1u << last)))
		--last;
	D3D12_VERTEX_BUFFER_VIEW views[CRGPU_MAX_VERTEX_BINDINGS];
	for (uint32_t slot = first; slot <= last; ++slot) {
		views[slot - first].BufferLocation = cmd->_vb_slots[slot].address;
		views[slot - first].SizeInBytes    = cmd->_vb_slots[slot].size;
		views[slot - first].StrideInBytes  = cmd->_vb_pipeline_strides[slot];
		cmd->_vb_set_strides[slot]         = cmd->_vb_pipeline_strides[slot];
	}
	cmd->_d3d_cmd_list->IASetVertexBuffers(first, last - first + 1, views);
	cmd->_vb_dirty = 0;
}

void crgpu_d3d12___vertex_strides_bound(crgpu_command_list_d3d12 *cmd, const UINT *strides) {
	for (uint32_t slot = 0; slot < CRGPU_MAX_VERTEX_BINDINGS; ++slot) {
		cmd->_vb_pipeline_strides[slot] = strides[slot];
		if ((cmd->_vb_bound & (1u << slot)) && cmd->_vb_set_strides[slot] != strides[slot])
			cmd->_vb_dirty |= 1u << slot;
	}
}

void crgpu_command_list_set_vertex_buffers(
    crgpu_command_list cmd,
    uint32_t start_slot,
    uint32_t binding_count,
    const crgpu_vertex_buffer_binding *bindings) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_vertex_buffers", "cmd"))
		return;
	// The refusal's words wait for Carrottus GPU's message channel (card S10).
	if (crgpu___internal_check_vertex_buffer_bindings(start_slot, binding_count, bindings))
		return;
	for (uint32_t i = 0; i < binding_count; ++i) {
		const uint32_t slot = start_slot + i;
		// D3D12's SizeInBytes is a UINT: a larger range is bound as the
		// most it can name, which no draw reads past anyway.
		const uint64_t size = bindings[i].size;
		cmd->_vb_slots[slot].address = bindings[i].buffer->_d3d_gpu_address + bindings[i].offset;
		cmd->_vb_slots[slot].size    = size > UINT32_MAX ? UINT32_MAX : (UINT)size;
		cmd->_vb_bound |= 1u << slot;
		cmd->_vb_dirty |= 1u << slot;
	}
}
void crgpu_command_list_set_index_buffer(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    CRGPU_FORMAT format) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_index_buffer", "cmd"))
		return;
	// The refusal's words wait for Carrottus GPU's message channel (card S10).
	if (crgpu___internal_check_index_buffer_binding(buffer, offset, size, format))
		return;
	D3D12_INDEX_BUFFER_VIEW view = {};
	view.BufferLocation = buffer->_d3d_gpu_address + offset;
	view.SizeInBytes    = size > UINT32_MAX ? UINT32_MAX : (UINT)size;
	view.Format         = format == CRGPU_FORMAT_R16_UINT ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
	cmd->_d3d_cmd_list->IASetIndexBuffer(&view);
	crgpu___bound_index(&cmd->_bound);
}
CR_RESULT crgpu_command_list_draw(
    crgpu_command_list cmd,
    uint32_t vertex_count,
    uint32_t start_vertex_location) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_draw", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, false);
	if (checked != CR_SUCCESS)
		return checked;
	if (vertex_count == 0)
		return CR_SUCCESS;
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->DrawInstanced(
	    vertex_count, 1, start_vertex_location, 0);
	return CR_SUCCESS;
}
CR_RESULT crgpu_command_list_draw_indexed(
    crgpu_command_list cmd,
    uint32_t index_count,
    uint32_t start_index_location,
    int32_t base_vertex_location) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_draw_indexed", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, true);
	if (checked != CR_SUCCESS)
		return checked;
	if (index_count == 0)
		return CR_SUCCESS;
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->DrawIndexedInstanced(
		index_count, 1, start_index_location, base_vertex_location, 0);
	return CR_SUCCESS;
}
CR_RESULT crgpu_command_list_draw_instanced(
    crgpu_command_list cmd,
    uint32_t vertex_count_per_instance,
    uint32_t instance_count,
    uint32_t start_vertex_location,
    uint32_t start_instance_location) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_draw_instanced", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, false);
	if (checked != CR_SUCCESS)
		return checked;
	if (vertex_count_per_instance == 0 || instance_count == 0)
		return CR_SUCCESS;
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->DrawInstanced(
		vertex_count_per_instance,
		instance_count,
		start_vertex_location,
		start_instance_location);
	return CR_SUCCESS;
}
CR_RESULT crgpu_command_list_draw_indexed_instanced(
    crgpu_command_list cmd,
    uint32_t index_count_per_instance,
    uint32_t instance_count,
    uint32_t start_index_location,
    int32_t base_vertex_location,
    uint32_t start_instance_location) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_draw_indexed_instanced", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, true);
	if (checked != CR_SUCCESS)
		return checked;
	if (index_count_per_instance == 0 || instance_count == 0)
		return CR_SUCCESS;
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->DrawIndexedInstanced(
		index_count_per_instance,
		instance_count,
		start_index_location,
		base_vertex_location,
		start_instance_location);
	return CR_SUCCESS;
}
/*
void crgpu_command_list_bind_graphics_pipeline(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline) {
	if (!cmd || !pipeline)
		return;
	ID3D12GraphicsCommandList *cmdList = cmd->_d3d_cmd_list.Get();
	cmdList->SetPipelineState(pipeline->_d3d_pipeline_state.Get());
	cmdList->SetGraphicsRootSignature(pipeline->_d3d_root_signature.Get());
	cmdList->IASetPrimitiveTopology(pipeline->_d3d_primitive_topology);
}
void crgpu_command_list_push_graphics_constants(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t offset,
    uint32_t size,
    const void *data) {
	if (!cmd || !pipeline || !data || size == 0)
		return;
	cmd->_d3d_cmd_list->SetGraphicsRoot32BitConstants(
	    0,
	    size / sizeof(uint32_t),
	    data,
	    offset / sizeof(uint32_t));
}*/

CR_RESULT crgpu_command_list_dispatch(
    crgpu_command_list cmd,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_dispatch", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	const CR_RESULT checked = crgpu___internal_check_dispatch(
	    cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, group_count_x, group_count_y, group_count_z);
	if (checked != CR_SUCCESS)
		return checked;
	if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0)
		return CR_SUCCESS;
	cmd->_d3d_cmd_list->Dispatch(group_count_x, group_count_y, group_count_z);
	return CR_SUCCESS;
}

#if CRGPU_EXT_MESH_SHADING
CR_RESULT crgpu_command_list_dispatch_mesh(
    crgpu_command_list cmd,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_dispatch_mesh", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (!(cmd->_allocator->_device->_features & CRGPU_FEATURE_MESH_SHADING))
		return CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED;
	const CR_RESULT checked = crgpu___internal_check_dispatch_mesh(
	    cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, group_count_x, group_count_y, group_count_z);
	if (checked != CR_SUCCESS)
		return checked;
	if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0)
		return CR_SUCCESS;
	// DispatchMesh is declared on ID3D12GraphicsCommandList6 - _d3d_cmd_list
	// is stored as the newer ID3D12GraphicsCommandList10 (crgpud3d12.hpp),
	// which already inherits it, so no QueryInterface is needed here.
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->DispatchMesh(group_count_x, group_count_y, group_count_z);
	return CR_SUCCESS;
}
#endif

#if CRGPU_EXT_DEPTH_BOUNDS_TEST
void crgpu_command_list_set_depth_bounds(
    crgpu_command_list cmd,
    float min_depth_bounds,
    float max_depth_bounds) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_depth_bounds", "cmd"))
		return;
	// Without the feature the device may not have the test (OPTIONS2), and
	// the device has exactly what it was created with.
	const bool enabled = (cmd->_allocator->_device->_features & CRGPU_FEATURE_DEPTH_BOUNDS_TEST) != 0;
	assert(enabled && "crgpu_command_list_set_depth_bounds: the device was created without CRGPU_FEATURE_DEPTH_BOUNDS_TEST");
	if (!enabled)
		return;
	// OMSetDepthBounds is declared on ID3D12GraphicsCommandList1 - _d3d_cmd_list
	// is stored as the newer ID3D12GraphicsCommandList10 (crgpud3d12.hpp),
	// which already inherits it, so no QueryInterface is needed here.
	cmd->_d3d_cmd_list->OMSetDepthBounds(min_depth_bounds, max_depth_bounds);
}
#endif

// One reference for both faces (card A5), as D3D12 has it.
void crgpu_command_list_set_stencil_reference(crgpu_command_list cmd, uint8_t reference) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_stencil_reference", "cmd"))
		return;
	cmd->_d3d_cmd_list->OMSetStencilRef(reference);
}

} // extern "C"

ID3D12CommandSignature *crgpu_d3d12___create_indirect_signature(
    ID3D12Device *d3d_device, D3D12_INDIRECT_ARGUMENT_TYPE type, uint32_t stride) {
	D3D12_INDIRECT_ARGUMENT_DESC argument_desc = {};
	argument_desc.Type = type;

	D3D12_COMMAND_SIGNATURE_DESC signature_desc = {};
	signature_desc.pArgumentDescs = &argument_desc;
	signature_desc.NumArgumentDescs = 1;
	signature_desc.ByteStride       = stride;

	// rootSignature is nullptr: only valid (and required) when every argument
	// in the signature is DRAW/DRAW_INDEXED/DISPATCH — no root-parameter
	// update arguments, which Carrottus GPU's indirect draws and dispatch never
	// use.
	ID3D12CommandSignature *signature = nullptr;
	if (FAILED(d3d_device->CreateCommandSignature(&signature_desc, nullptr, IID_PPV_ARGS(&signature))))
		return nullptr;
	return signature;
}

// The root-signature-less command signature crgpu_command_list_draw_indirect /
// _indexed_indirect execute with, for one kind of draw and one stride.
// Mechanical translation, not a policy choice: D3D12 needs this object for
// any ExecuteIndirect call, and its ByteStride is where the caller's stride
// goes - ExecuteIndirect takes no stride of its own. The tightly packed pair
// is made with the device and read with no lock; any other stride is made
// and kept on the device the first time it is asked for:
// CR_RESULT_OUT_OF_MEMORY where the array can't grow,
// CR_RESULT_API_SPECIFIC_FAILURE where CreateCommandSignature fails, and
// [out_signature] null for either.
static CR_RESULT crgpu_d3d12___get_draw_indirect_signature(
    crgpu_device_d3d12 *device, bool indexed, uint32_t stride, ID3D12CommandSignature **out_signature) {
	*out_signature = nullptr;
	if (!indexed && stride == sizeof(crgpu_draw_indirect_args)) {
		*out_signature = device->_tight_draw_signature;
		return CR_SUCCESS;
	}
	if (indexed && stride == sizeof(crgpu_draw_indexed_indirect_args)) {
		*out_signature = device->_tight_draw_indexed_signature;
		return CR_SUCCESS;
	}
	std::lock_guard<std::mutex> lock(device->_indirect_signature_mutex);
	crgpu_d3d12_indirect_signatures &kept = device->_indirect_signatures;
	for (size_t i = 0; i < kept.count; ++i) {
		if (kept.data[i].indexed == indexed && kept.data[i].stride == stride) {
			*out_signature = kept.data[i].signature;
			return CR_SUCCESS;
		}
	}

	// Room first, doubling from 4, so that a signature made is never one the
	// array can't hold. Out of memory: the array is untouched and still the
	// device's.
	if (kept.count == kept.capacity && eq_array_reserve(&kept, kept.capacity ? kept.capacity * 2 : 4) != EQ_SUCCESS)
		return CR_RESULT_OUT_OF_MEMORY;
	// CreateCommandSignature's HRESULT goes to the instance's message
	// callback once card S10 reaches Carrottus GPU; the code says it failed.
	ID3D12CommandSignature *signature = crgpu_d3d12___create_indirect_signature(
	    device->_d3d_device.Get(), indexed ? D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED : D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, stride);
	if (!signature)
		return CR_RESULT_API_SPECIFIC_FAILURE;
	const crgpu_d3d12_indirect_signature added = {signature, stride, indexed};
	// Room was made above, so the push can't fail; it is still checked.
	if (eq_array_push(&kept, &added) != EQ_SUCCESS) {
		signature->Release();
		return CR_RESULT_OUT_OF_MEMORY;
	}
	*out_signature = signature;
	return CR_SUCCESS;
}

// D3D12_DISPATCH_ARGUMENTS is the 12 bytes the DISPATCH argument reads.
static_assert(sizeof(D3D12_DISPATCH_ARGUMENTS) == sizeof(crgpu_dispatch_indirect_args),
              "crgpu_dispatch_indirect_args is D3D12_DISPATCH_ARGUMENTS");

extern "C" {

CR_RESULT crgpu_command_list_dispatch_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_dispatch_indirect", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (!buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (CR_STALE(buffer, "crgpu_command_list_dispatch_indirect", "buffer"))
		return CR_RESULT_GPU_INVALID_BUFFER;
	const CR_RESULT checked =
	    crgpu___internal_check_dispatch_indirect(cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, &buffer->_desc, offset);
	if (checked != CR_SUCCESS)
		return checked;
	// The signature is made with the device (crgpu_device_create), so it is
	// never null here.
	cmd->_d3d_cmd_list->ExecuteIndirect(
	    cmd->_allocator->_device->_dispatch_signature, 1, buffer->_d3d_resource.Get(), offset, nullptr, 0);
	return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_draw_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_draw_indirect", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (!buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (CR_STALE(buffer, "crgpu_command_list_draw_indirect", "buffer"))
		return CR_RESULT_GPU_INVALID_BUFFER;
	const CR_RESULT checked = crgpu___internal_check_draw_indirect(
	    cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, false, &buffer->_desc, offset, draw_count, stride,
	    (uint32_t)sizeof(crgpu_draw_indirect_args), crgpu_d3d12___max_draw_indirect_count(cmd->_allocator->_device));
	if (checked != CR_SUCCESS)
		return checked;
	if (draw_count == 0)
		return CR_SUCCESS;
	// After every check (crgpu.h): a stride other than the tight one may
	// make its signature here, and a failure records nothing.
	ID3D12CommandSignature *signature = nullptr;
	const CR_RESULT made = crgpu_d3d12___get_draw_indirect_signature(cmd->_allocator->_device, false, stride, &signature);
	if (made != CR_SUCCESS)
		return made;
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->ExecuteIndirect(
	    signature, draw_count, buffer->_d3d_resource.Get(), offset, nullptr, 0);
	return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_draw_indexed_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_draw_indexed_indirect", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (!buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (CR_STALE(buffer, "crgpu_command_list_draw_indexed_indirect", "buffer"))
		return CR_RESULT_GPU_INVALID_BUFFER;
	const CR_RESULT checked = crgpu___internal_check_draw_indirect(
	    cmd->_allocator->_type, cmd->_rendering_active, &cmd->_bound, true, &buffer->_desc, offset, draw_count, stride,
	    (uint32_t)sizeof(crgpu_draw_indexed_indirect_args), crgpu_d3d12___max_draw_indirect_count(cmd->_allocator->_device));
	if (checked != CR_SUCCESS)
		return checked;
	if (draw_count == 0)
		return CR_SUCCESS;
	// After every check (crgpu.h): a stride other than the tight one may
	// make its signature here, and a failure records nothing.
	ID3D12CommandSignature *signature = nullptr;
	const CR_RESULT made = crgpu_d3d12___get_draw_indirect_signature(cmd->_allocator->_device, true, stride, &signature);
	if (made != CR_SUCCESS)
		return made;
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->ExecuteIndirect(
	    signature, draw_count, buffer->_d3d_resource.Get(), offset, nullptr, 0);
	return CR_SUCCESS;
}

// The count draws (card S91): ExecuteIndirect with the plain draws'
// signature for the stride, MaxCommandCount the caller's maximum, and the
// count buffer, so the GPU draws the smaller of the two. Not verified yet
// (card X64): written on Fedora, not compiled.
static CR_RESULT crgpu_d3d12___draw_indirect_count(
    const char *call,
    bool indexed,
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, call, "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (!buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (CR_STALE(buffer, call, "buffer"))
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (!count_buffer)
		return CR_RESULT_GPU_INVALID_BUFFER;
	if (CR_STALE(count_buffer, call, "count_buffer"))
		return CR_RESULT_GPU_INVALID_BUFFER;
	crgpu_device_d3d12 *device = cmd->_allocator->_device;
	const uint32_t entry_size  = indexed ? (uint32_t)sizeof(crgpu_draw_indexed_indirect_args) : (uint32_t)sizeof(crgpu_draw_indirect_args);
	const CR_RESULT checked    = crgpu___internal_check_draw_indirect_count(
	    cmd->_allocator->_type, (device->_features & CRGPU_FEATURE_DRAW_INDIRECT_COUNT) != 0, cmd->_rendering_active, &cmd->_bound, indexed,
	    &buffer->_desc, offset, &count_buffer->_desc, count_offset, max_draw_count, stride, entry_size,
	    crgpu_d3d12___max_draw_indirect_count(device));
	if (checked != CR_SUCCESS)
		return checked;
	if (max_draw_count == 0)
		return CR_SUCCESS;
	// After every check (crgpu.h): a stride other than the tight one may
	// make its signature here, and a failure records nothing.
	ID3D12CommandSignature *signature = nullptr;
	const CR_RESULT made              = crgpu_d3d12___get_draw_indirect_signature(device, indexed, stride, &signature);
	if (made != CR_SUCCESS)
		return made;
	crgpu_d3d12___flush_vertex_buffers(cmd);
	cmd->_d3d_cmd_list->ExecuteIndirect(
	    signature, max_draw_count, buffer->_d3d_resource.Get(), offset, count_buffer->_d3d_resource.Get(), count_offset);
	return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_draw_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride) {
	return crgpu_d3d12___draw_indirect_count(
	    "crgpu_command_list_draw_indirect_count", false, cmd, buffer, offset, count_buffer, count_offset, max_draw_count, stride);
}

CR_RESULT crgpu_command_list_draw_indexed_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride) {
	return crgpu_d3d12___draw_indirect_count(
	    "crgpu_command_list_draw_indexed_indirect_count", true, cmd, buffer, offset, count_buffer, count_offset, max_draw_count, stride);
}

// ---------------------------------------------------------------------------
// crgpu_command_list_pipeline_barrier — enhanced barriers
// (ID3D12GraphicsCommandList7::Barrier) for buffers (card S109) and images
// (card S108). Not verified yet (card X64): written on Fedora, not compiled.
// ---------------------------------------------------------------------------

// One side of a buffer barrier: the accesses, and the work it waits for
// (before) or that waits for it (after). [recordable] false: a list of this
// type can't hold the state, or the state is no buffer's (an attachment's,
// PRESENT), and the entry records nothing.
typedef struct crgpu_d3d12_buffer_side {
	D3D12_BARRIER_ACCESS access;
	D3D12_BARRIER_SYNC sync;
	bool recordable;
} crgpu_d3d12_buffer_side;

static crgpu_d3d12_buffer_side crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS access, D3D12_BARRIER_SYNC sync) {
	crgpu_d3d12_buffer_side side = {access, sync, true};
	return side;
}

// The table: [state] of a buffer on a list of [type] (a bundle records no
// barrier). A compute list's syncs leave out VERTEX_SHADING and
// PIXEL_SHADING, a copy list's are COPY alone (D3D12's per-queue sync and
// access tables), where crgpu_d3d12___state_on_list() masked legacy states
// before.
// - COMMON, either side: SYNC_ALL, and every buffer access the list's type
//   takes rather than ACCESS_COMMON (card S108's (c)): out of COMMON the
//   barrier waits on every earlier command, which orders a buffer copied
//   into in COMMON before a later submission's copy (crgpu.h,
//   crgpu_command_list_pipeline_barrier()).
// - The three states that were D3D12's UNORDERED_ACCESS (UNORDERED_ACCESS,
//   a build's scratch, a size write's destination) are UNORDERED_ACCESS,
//   each with its own sync, so any pair of them orders writes before
//   against accesses after.
// - COPY_DEST is COPY_DEST at SYNC_COPY on every list, both sides of the
//   COPY to COPY barrier that orders two copies into one buffer (a READBACK
//   one included: a readback heap takes COPY_DEST access; COPY_SOURCE is
//   refused there, so it is never named for one).
static crgpu_d3d12_buffer_side crgpu_d3d12_buffer_side_of(CRGPU_RESOURCE_STATE state, CRGPU_COMMAND_LIST_TYPE type) {
	const bool copy    = type == CRGPU_COMMAND_LIST_TYPE_COPY;
	const bool compute = type == CRGPU_COMMAND_LIST_TYPE_COMPUTE;
	const D3D12_BARRIER_SYNC shading = compute ? D3D12_BARRIER_SYNC_COMPUTE_SHADING : D3D12_BARRIER_SYNC_ALL_SHADING;
	const crgpu_d3d12_buffer_side none = {D3D12_BARRIER_ACCESS_NO_ACCESS, D3D12_BARRIER_SYNC_NONE, false};
	switch (state) {
	case CRGPU_RESOURCE_STATE_COMMON:
		if (copy)
			return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_COPY_DEST | D3D12_BARRIER_ACCESS_COPY_SOURCE, D3D12_BARRIER_SYNC_ALL);
		if (compute)
			return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_CONSTANT_BUFFER | D3D12_BARRIER_ACCESS_UNORDERED_ACCESS |
			                                        D3D12_BARRIER_ACCESS_SHADER_RESOURCE | D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT |
			                                        D3D12_BARRIER_ACCESS_COPY_DEST | D3D12_BARRIER_ACCESS_COPY_SOURCE,
			                                    D3D12_BARRIER_SYNC_ALL);
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_VERTEX_BUFFER | D3D12_BARRIER_ACCESS_CONSTANT_BUFFER |
		                                        D3D12_BARRIER_ACCESS_INDEX_BUFFER | D3D12_BARRIER_ACCESS_UNORDERED_ACCESS |
		                                        D3D12_BARRIER_ACCESS_SHADER_RESOURCE | D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT |
		                                        D3D12_BARRIER_ACCESS_COPY_DEST | D3D12_BARRIER_ACCESS_COPY_SOURCE,
		                                    D3D12_BARRIER_SYNC_ALL);
	// A vertex or a uniform buffer, as crgpu.h has it (D3D12's
	// VERTEX_AND_CONSTANT_BUFFER); a compute list reads only the uniform.
	case CRGPU_RESOURCE_STATE_VERTEX_BUFFER:
		if (copy)
			return none;
		if (compute)
			return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_CONSTANT_BUFFER, D3D12_BARRIER_SYNC_COMPUTE_SHADING);
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_VERTEX_BUFFER | D3D12_BARRIER_ACCESS_CONSTANT_BUFFER, D3D12_BARRIER_SYNC_ALL_SHADING);
	case CRGPU_RESOURCE_STATE_INDEX_BUFFER:
		if (copy || compute)
			return none;
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_INDEX_BUFFER, D3D12_BARRIER_SYNC_INDEX_INPUT);
	case CRGPU_RESOURCE_STATE_SHADER_RESOURCE:
		if (copy)
			return none;
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_SHADER_RESOURCE, shading);
	case CRGPU_RESOURCE_STATE_UNORDERED_ACCESS:
		if (copy)
			return none;
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, shading);
	case CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT:
		if (copy)
			return none;
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT, D3D12_BARRIER_SYNC_EXECUTE_INDIRECT);
	case CRGPU_RESOURCE_STATE_COPY_SOURCE:
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_COPY_SOURCE, D3D12_BARRIER_SYNC_COPY);
	case CRGPU_RESOURCE_STATE_COPY_DEST:
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_COPY_DEST, D3D12_BARRIER_SYNC_COPY);
	// A build reads its inputs as a shader resource and uses its scratch as
	// unordered access; a size write writes its destination as one.
	case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_BUILD_INPUT:
		if (copy)
			return none;
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_SHADER_RESOURCE, D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE);
	case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH:
		if (copy)
			return none;
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE);
	case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST:
		if (copy)
			return none;
		return crgpu_d3d12_buffer_side_make(D3D12_BARRIER_ACCESS_UNORDERED_ACCESS,
		                                    D3D12_BARRIER_SYNC_EMIT_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO);
	// No buffer is an attachment or presented (DEPTH_READ: undefined for a
	// buffer by crgpu.h).
	case CRGPU_RESOURCE_STATE_RENDER_TARGET:
	case CRGPU_RESOURCE_STATE_DEPTH_WRITE:
	case CRGPU_RESOURCE_STATE_DEPTH_READ:
	case CRGPU_RESOURCE_STATE_PRESENT:
	default:
		return none;
	}
}

// Whether two equal states of a buffer order anything: the three that were
// D3D12's UNORDERED_ACCESS, and COPY_DEST (crgpu.h's rules). Any other
// equal pair moves nothing and orders nothing.
static bool crgpu_d3d12_buffer_orders(CRGPU_RESOURCE_STATE state) {
	return state == CRGPU_RESOURCE_STATE_UNORDERED_ACCESS || state == CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH ||
	       state == CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST || state == CRGPU_RESOURCE_STATE_COPY_DEST;
}

// The layout an image is in in [state] (crgpu_image_barrier, card S108):
// what Vulkan's backend has always read. A state that names no layout
// (COMMON, the buffer and acceleration structure states) is UNDEFINED, which
// is never a new layout.
static CRGPU_IMAGE_LAYOUT crgpu_d3d12___state_layout(CRGPU_RESOURCE_STATE state) {
	switch (state) {
	case CRGPU_RESOURCE_STATE_RENDER_TARGET:
		return CRGPU_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	case CRGPU_RESOURCE_STATE_DEPTH_WRITE:
		return CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	case CRGPU_RESOURCE_STATE_DEPTH_READ:
		return CRGPU_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY;
	case CRGPU_RESOURCE_STATE_SHADER_RESOURCE:
		return CRGPU_IMAGE_LAYOUT_SHADER_READ_ONLY;
	case CRGPU_RESOURCE_STATE_UNORDERED_ACCESS:
		return CRGPU_IMAGE_LAYOUT_GENERAL;
	case CRGPU_RESOURCE_STATE_COPY_SOURCE:
		return CRGPU_IMAGE_LAYOUT_TRANSFER_SRC;
	case CRGPU_RESOURCE_STATE_COPY_DEST:
		return CRGPU_IMAGE_LAYOUT_TRANSFER_DST;
	case CRGPU_RESOURCE_STATE_PRESENT:
		return CRGPU_IMAGE_LAYOUT_PRESENT_SRC;
	case CRGPU_RESOURCE_STATE_COMMON:
	default:
		return CRGPU_IMAGE_LAYOUT_UNDEFINED;
	}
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
	if (buffer_barrier_count == 0 && image_barrier_count == 0)
		return;

	// Room for every barrier first, in both arrays, so that none of the
	// pushes below can fail: a buffer barrier an entry (card S109), and up
	// to two texture barriers an image entry (card S108; a mixed depth
	// layout never comes from a state, so one in practice). Out of memory:
	// nothing is recorded.
	eq::array<D3D12_BUFFER_BARRIER> &buffers   = cmd->_scratch_buffer_barriers;
	eq::array<D3D12_TEXTURE_BARRIER> &textures = cmd->_scratch_texture_barriers;
	buffers.clear();
	textures.clear();
	if (buffers.reserve(buffer_barrier_count) != EQ_SUCCESS || textures.reserve((size_t)image_barrier_count * 2) != EQ_SUCCESS) {
		printf("crgpu: crgpu_command_list_pipeline_barrier - out of memory building barriers; nothing recorded\n");
		return;
	}

	// Each buffer entry through the table, the whole buffer (Offset 0, Size
	// UINT64_MAX, as D3D12 requires). Two equal states record only where
	// they order (crgpu_d3d12_buffer_orders()): UNORDERED_ACCESS to
	// UNORDERED_ACCESS (and SCRATCH's, card S25), COPY_DEST to COPY_DEST a
	// COPY to COPY barrier (card S109). A side the list can't hold records
	// nothing for the entry.
	const CRGPU_COMMAND_LIST_TYPE type = cmd->_allocator->_type;
	for (uint32_t i = 0; i < buffer_barrier_count; i++) {
		const crgpu_buffer_barrier &b = buffer_barriers[i];
		if (b.state_before == b.state_after && !crgpu_d3d12_buffer_orders(b.state_before))
			continue;
		const crgpu_d3d12_buffer_side before = crgpu_d3d12_buffer_side_of(b.state_before, type);
		const crgpu_d3d12_buffer_side after  = crgpu_d3d12_buffer_side_of(b.state_after, type);
		if (!before.recordable || !after.recordable)
			continue;
		D3D12_BUFFER_BARRIER d = {};
		d.SyncBefore           = before.sync;
		d.SyncAfter            = after.sync;
		d.AccessBefore         = before.access;
		d.AccessAfter          = after.access;
		d.pResource            = b.buffer->_d3d_resource.Get();
		d.Offset               = 0;
		d.Size                 = UINT64_MAX;
		// Room was made above, so the push can't fail.
		(void)buffers.push(d);
	}
	// Each image entry through the layout calls' table, its states read as
	// their layouts: COMMON before is UNDEFINED (a discard), and a state
	// after that names no layout records nothing. UNORDERED_ACCESS to
	// UNORDERED_ACCESS of a storage image is GENERAL to GENERAL, the
	// ordering barrier; COPY_DEST to COPY_DEST is TRANSFER_DST to
	// TRANSFER_DST, COPY to COPY in COMMON (card S109).
	for (uint32_t i = 0; i < image_barrier_count; i++) {
		const crgpu_image_barrier &b         = image_barriers[i];
		const CRGPU_IMAGE_LAYOUT after_layout = crgpu_d3d12___state_layout(b.state_after);
		if (after_layout == CRGPU_IMAGE_LAYOUT_UNDEFINED)
			continue;
		D3D12_TEXTURE_BARRIER made[2];
		const UINT count = crgpu_d3d12___texture_barriers(cmd, b.image, 0, b.image->_desc.mip_levels, 0, b.image->_desc.array_layers,
		                                                  crgpu_d3d12___state_layout(b.state_before), after_layout, made);
		// Room was made above, so the pushes can't fail.
		for (UINT k = 0; k < count; ++k)
			(void)textures.push(made[k]);
	}

	// One Barrier call, a group for each kind that has barriers.
	D3D12_BARRIER_GROUP groups[2] = {};
	UINT group_count              = 0;
	if (!buffers.empty()) {
		groups[group_count].Type            = D3D12_BARRIER_TYPE_BUFFER;
		groups[group_count].NumBarriers     = (UINT)buffers.size();
		groups[group_count].pBufferBarriers = buffers.data;
		++group_count;
	}
	if (!textures.empty()) {
		groups[group_count].Type             = D3D12_BARRIER_TYPE_TEXTURE;
		groups[group_count].NumBarriers      = (UINT)textures.size();
		groups[group_count].pTextureBarriers = textures.data;
		++group_count;
	}
	if (group_count)
		cmd->_d3d_cmd_list->Barrier(group_count, groups);
}
CR_RESULT crgpu_command_queue_submit(
    crgpu_command_queue queue, const crgpu_submit_desc *desc) {
	if (!queue)
		return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
	if (CR_STALE(queue, "crgpu_command_queue_submit", "queue"))
		return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const CR_RESULT base_sr = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_SUBMIT_DESC);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!desc->cmd_lists)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (desc->cmd_list_count == 0)
		return CR_RESULT_ZERO_SIZE;
	const CR_RESULT waits_sr = crgpu___internal_check_submit_waits(desc);
	if (waits_sr != CR_SUCCESS)
		return waits_sr;
	if (FAILED(queue->_device->_d3d_device->GetDeviceRemovedReason()))
		return CR_RESULT_GPU_DEVICE_LOST;
	// The waits, the lists and the signals are queued by separate calls, so
	// the whole of this is one use of the queue (crgpu.h).
	crgpu_d3d12___queue_enter(queue);
	// Room for the lists before the waits are queued, so a failed
	// allocation leaves the queue untouched.
	queue->_scratch_lists.clear();
	if (queue->_scratch_lists.reserve(desc->cmd_list_count) != EQ_SUCCESS) {
		crgpu_d3d12___queue_leave(queue);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	// The caller's fence waits (card S11 f): the queue waits on each value
	// before the lists queued after it run.
	for (uint32_t i = 0; i < desc->wait_fence_count; ++i) {
		if (FAILED(queue->_d3d_cmd_queue->Wait(desc->wait_fences[i]->_d3d_fence.Get(), desc->wait_fence_values[i]))) {
			crgpu_d3d12___queue_leave(queue);
			return FAILED(queue->_device->_d3d_device->GetDeviceRemovedReason()) ? CR_RESULT_GPU_DEVICE_LOST
			                                                                      : CR_RESULT_API_SPECIFIC_FAILURE;
		}
	}
	for (uint32_t i = 0; i < desc->cmd_list_count; ++i)
		(void)queue->_scratch_lists.push(desc->cmd_lists[i]->_d3d_cmd_list.Get());
	queue->_d3d_cmd_queue->ExecuteCommandLists(
	    static_cast<UINT>(desc->cmd_list_count), queue->_scratch_lists.data);

	// Everything below is queued behind the command lists, so it is
	// signaled once they have run.
	CR_RESULT result = CR_SUCCESS;
	if (desc->swap_chain) {
		// The current frame slot's value, which the acquire reusing the
		// slot waits for (crgpu_swap_chain_d3d12, crgpud3d12.hpp; card S95).
		crgpu_swap_chain_d3d12 *swap_chain = desc->swap_chain;
		const uint64_t value               = ++swap_chain->_frame_fence_next_value;
		if (FAILED(queue->_d3d_cmd_queue->Signal(swap_chain->_frame_fence.Get(), value)))
			result = CR_RESULT_API_SPECIFIC_FAILURE;
		else
			swap_chain->_slot_values[swap_chain->_current_frame] = value;
	}
	if (desc->signal_fence) {
		if (FAILED(queue->_d3d_cmd_queue->Signal(
		        desc->signal_fence->_d3d_fence.Get(), desc->signal_fence_value)))
			result = CR_RESULT_API_SPECIFIC_FAILURE;
	}
	crgpu_d3d12___queue_leave(queue);
	// A signal refused because the device was removed meanwhile.
	if (result != CR_SUCCESS && FAILED(queue->_device->_d3d_device->GetDeviceRemovedReason()))
		return CR_RESULT_GPU_DEVICE_LOST;
	return result;
}
void crgpu_command_queue_wait_idle(crgpu_command_queue queue) {
	if (!queue)
		return;
	if (CR_STALE(queue, "crgpu_command_queue_wait_idle", "queue"))
		return;
	Microsoft::WRL::ComPtr<ID3D12Fence> fence;
	if (FAILED(queue->_device->_d3d_device->CreateFence(
	        0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
		return;
	// The whole wait is a use of the queue (crgpu.h).
	crgpu_d3d12___queue_enter(queue);
	queue->_d3d_cmd_queue->Signal(fence.Get(), 1);
	if (fence->GetCompletedValue() < 1) {
		HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		fence->SetEventOnCompletion(1, event);
		WaitForSingleObject(event, INFINITE);
		CloseHandle(event);
	}
	crgpu_d3d12___queue_leave(queue);
}

#if CRGPU_EXT_BUNDLES
void crgpu_command_list_begin_bundle(
    crgpu_command_list bundle, const crgpu_bundle_inheritance_desc *desc) {
	// D3D12 bundles need no attachment info up front - they inherit whatever
	// render targets are bound on the direct list that executes them, and its
	// viewport and scissor, which a bundle may not set. desc's viewport and
	// scissor_rect are for Vulkan, whose secondary buffers inherit neither.
	if (!bundle || !desc)
		return;
	if (CR_STALE(bundle, "crgpu_command_list_begin_bundle", "bundle"))
		return;
	// The base, its chain and a chained sample count (card A4), which
	// D3D12 reads nothing of: its bundle takes the direct list's pass.
	uint32_t sampleCount = 1;
	if (!crgpu___internal_bundle_chain(desc, &sampleCount))
		return;
	crgpu_command_list_begin(bundle);
}

void crgpu_command_list_execute_bundle(
    crgpu_command_list cmd, crgpu_command_list bundle) {
	if (!cmd || !bundle)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_execute_bundle", "cmd"))
		return;
	if (CR_STALE(bundle, "crgpu_command_list_execute_bundle", "bundle"))
		return;
	cmd->_d3d_cmd_list->ExecuteBundle(bundle->_d3d_cmd_list.Get());
	crgpu___bound_bundle_executed(&cmd->_bound);
	// What the bundle bound stays bound after it on D3D12: the list's own
	// vertex buffers are set again at its next draw.
	cmd->_vb_dirty |= cmd->_vb_bound;
}
#endif // CRGPU_EXT_BUNDLES
}

#endif // CRGPU_COMPILE_D3D12_API
