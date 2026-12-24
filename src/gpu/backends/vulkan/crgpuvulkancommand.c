
#if CRGPU_COMPILE_VULKAN_API

#include "crgpuvulkan.h"
#include "stdio.h"
#include "stdlib.h"
#include <assert.h>
#include "../../../crstructbase.h"

#if __cplusplus
extern "C" {



#endif

// The device's own queues, made with it (crgpu_device_create): the same
// kind and index always hand out the same one, as on D3D12 and Metal, so the
// caller can tell two uses of one VkQueue apart from uses of two.
CR_RESULT crgpu_command_queue_get(
    crgpu_device device,
    CRGPU_COMMAND_LIST_TYPE type,
    uint32_t index,
    crgpu_command_queue *out_queue) {
    if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
    if (CR_STALE(device, "crgpu_command_queue_get", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
    struct crgpu_command_queue_t **queues = NULL;
    uint32_t count = 0;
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
    if (index >= count) return CR_RESULT_INDEX_OUT_OF_RANGE;
    if (!out_queue) return CR_RESULT_NULL_OUTPUT_PARAMETER;
    *out_queue = queues[index];
    return CR_SUCCESS;
}

CR_RESULT crgpu_command_queue_submit_lists(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count) {
    if (!queue) return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
    if (CR_STALE(queue, "crgpu_command_queue_submit_lists", "queue")) return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
    if (!cmd_lists) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (cmd_list_count == 0) return CR_RESULT_ZERO_SIZE;
    
    VkCommandBuffer *buffers =
        (VkCommandBuffer *) crgpuvulkan___scratch_take(&queue->_scratch, sizeof(VkCommandBuffer) * cmd_list_count);
    if (!buffers) return CR_RESULT_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < cmd_list_count; i++) {
        crgpu_command_list_vulkan *cl = (crgpu_command_list_vulkan *) cmd_lists[i];
        buffers[i] = cl->_command_buffer_vk;
    }

    VkSubmitInfo submit = {0};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = cmd_list_count;
    submit.pCommandBuffers = buffers;

    crgpuvulkan___queue_enter(queue);
    VkResult r = vkQueueSubmit(queue->_queue_vk, 1, &submit, VK_NULL_HANDLE);
    crgpuvulkan___queue_leave(queue);
    if (r != VK_SUCCESS) {
        printf("crgpu: vkQueueSubmit failed (%d)\n", r);
        return r == VK_ERROR_DEVICE_LOST ? CR_RESULT_GPU_DEVICE_LOST : CR_RESULT_API_SPECIFIC_FAILURE;
    }
    return CR_SUCCESS;
}

// crgpu_command_queue_submit with only the command lists and the swap chain set.
CR_RESULT crgpu_command_queue_submit_lists_synced(
    crgpu_command_queue queue,
    const crgpu_command_list *cmd_lists,
    uint32_t cmd_list_count,
    crgpu_swap_chain swap_chain) {
    if (!queue) return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
    if (CR_STALE(queue, "crgpu_command_queue_submit_lists_synced", "queue")) return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
    if (!cmd_lists) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (cmd_list_count == 0) return CR_RESULT_ZERO_SIZE;
    if (!swap_chain) return CR_RESULT_GPU_INVALID_SWAP_CHAIN;
    if (CR_STALE(swap_chain, "crgpu_command_queue_submit_lists_synced", "swap_chain")) return CR_RESULT_GPU_INVALID_SWAP_CHAIN;

    crgpu_submit_desc desc = {0};
    desc.base.type = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
    desc.cmd_lists      = cmd_lists;
    desc.cmd_list_count = cmd_list_count;
    desc.swap_chain     = swap_chain;
    return crgpu_command_queue_submit(queue, &desc);
}

CR_RESULT crgpu_command_allocator_create(
    crgpu_device device,
	const crgpu_command_allocator_desc *desc,
	crgpu_command_allocator *out_allocator) {
    if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
    if (CR_STALE(device, "crgpu_command_allocator_create", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
    if (!desc) return CR_RESULT_NULL_DESC;
    const CR_RESULT base_sr = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_COMMAND_ALLOCATOR_DESC);
    if (base_sr != CR_SUCCESS) return base_sr;
    if (!out_allocator) return CR_RESULT_NULL_OUTPUT_PARAMETER;

    // The lists of an allocator are submitted to a queue of its kind, a
    // bundle's run inside a direct list: the device must have one, and the
    // pool is of that kind's family (Vulkan allows a pool only of a family
    // the device has queues of).
    uint32_t queues = 0;
    switch (desc->type) {
    case CRGPU_COMMAND_LIST_TYPE_DIRECT:
    case CRGPU_COMMAND_LIST_TYPE_BUNDLE: queues = device->_cmd_queue_count_direct; break;
    case CRGPU_COMMAND_LIST_TYPE_COMPUTE: queues = device->_cmd_queue_count_compute; break;
    case CRGPU_COMMAND_LIST_TYPE_COPY: queues = device->_cmd_queue_count_copy; break;
    default: break;
    }
    if (queues == 0) return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;
    const CR_ALLOCATOR *allocator = &device->head.allocator;
    const uint32_t graphics_family  = crgpuvulkan___family_of(device->_adapter, desc->type);

    VkCommandPoolCreateInfo pool_info = {0};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.queueFamilyIndex = graphics_family;
    // RESET_COMMAND_BUFFER_BIT lets you reset individual command buffers
    // instead of the whole pool — useful for multi-threaded recording.
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

    crgpu_command_allocator_vulkan *alloc = CR_NEW_ZEROED(allocator, crgpu_command_allocator_vulkan);
    if (!alloc) return CR_RESULT_OUT_OF_MEMORY;
    alloc->head.allocator = device->head.allocator;
    CR_BIRTH_IN(alloc, &device->_shared->quarantine);
    crgpuvulkan___device_copy(&alloc->_device, device);
    alloc->_queue_family_index = graphics_family;
    alloc->_type = desc->type;

    VkResult r = vkCreateCommandPool(
        device->_logical_device_vk, &pool_info, NULL, &alloc->_command_pool_vk);
    if (r != VK_SUCCESS) {
        printf("crgpu: vkCreateCommandPool failed (%d)\n", r);
        CR_DELETE(allocator, crgpu_command_allocator_vulkan, alloc);
        return CR_RESULT_API_SPECIFIC_FAILURE;
    }

    CRGPU___LIVE_ADD(&device->_shared->live, CRGPU___OBJECT_COMMAND_ALLOCATOR);
    *out_allocator = alloc;
    return CR_SUCCESS;
}

CR_RESULT crgpu_command_allocator_reset(crgpu_command_allocator allocator) {
    if (!allocator) return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
    if (CR_STALE(allocator, "crgpu_command_allocator_reset", "allocator")) return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
#if _DEBUG
    // crgpu.h: no list of the allocator is open when it is reset.
    assert(!allocator->_open_list && "crgpu_command_allocator_reset: a list of this allocator is still open");
#endif
    VkResult r = vkResetCommandPool(
        allocator->_device._logical_device_vk, allocator->_command_pool_vk, 0);
    return (r == VK_SUCCESS) ? CR_SUCCESS : CR_RESULT_API_SPECIFIC_FAILURE;
}

void crgpu_command_allocator_destroy(crgpu_command_allocator allocator) {
    if (!allocator) return;
    if (CR_STALE(allocator, "crgpu_command_allocator_destroy", "allocator")) return;
    vkDestroyCommandPool(allocator->_device._logical_device_vk, allocator->_command_pool_vk, NULL);
    CRGPU___LIVE_REMOVE(&allocator->_device._shared->live, CRGPU___OBJECT_COMMAND_ALLOCATOR);
    CR_KILL(allocator);
    const CR_ALLOCATOR memory_allocator = allocator->head.allocator;
    cr_string_free(&memory_allocator, allocator->head.debug_name);
    CR_RETIRE(CR_QUARANTINE_OF(allocator), &memory_allocator, crgpu_command_allocator_vulkan, allocator);
}

CR_RESULT crgpu_command_list_create(
    crgpu_command_allocator allocator, crgpu_command_list *out_cmd_list) {
    if (!allocator) return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
    if (CR_STALE(allocator, "crgpu_command_list_create", "allocator")) return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
    if (!out_cmd_list) return CR_RESULT_NULL_OUTPUT_PARAMETER;
    
    VkCommandBufferAllocateInfo alloc_info = {0};
    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.commandPool = allocator->_command_pool_vk;
    alloc_info.level = (allocator->_type == CRGPU_COMMAND_LIST_TYPE_BUNDLE)
        ? VK_COMMAND_BUFFER_LEVEL_SECONDARY
        : VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = 1;

    crgpu_command_list_vulkan *cl = CR_NEW_ZEROED(&allocator->head.allocator, crgpu_command_list_vulkan);
    if (!cl) return CR_RESULT_OUT_OF_MEMORY;
    cl->head.allocator = allocator->head.allocator;
    CR_BIRTH_IN(cl, &allocator->_device._shared->quarantine);
    cl->_allocator = *allocator;
    cl->_eq_allocator = cr_eq_allocator(&cl->head.allocator);
    eq_array_init(&cl->_scratch, &cl->_eq_allocator);
#if _DEBUG
    cl->_debug_allocator = allocator;
#endif

    VkResult r = vkAllocateCommandBuffers(
        allocator->_device._logical_device_vk, &alloc_info, &cl->_command_buffer_vk);
    if (r != VK_SUCCESS) {
        printf("crgpu: vkAllocateCommandBuffers failed (%d)\n", r);
        CR_DELETE(&allocator->head.allocator, crgpu_command_list_vulkan, cl);
        return CR_RESULT_API_SPECIFIC_FAILURE;
    }

    CRGPU___LIVE_ADD(&allocator->_device._shared->live, CRGPU___OBJECT_COMMAND_LIST);
	*out_cmd_list = cl;
    return CR_SUCCESS;
}

void crgpu_command_list_destroy(crgpu_command_list cmd) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_destroy", "cmd")) return;
    vkFreeCommandBuffers(
        cmd->_allocator._device._logical_device_vk,
        cmd->_allocator._command_pool_vk,
        1, &cmd->_command_buffer_vk);
#if _DEBUG
    // A list destroyed open is not open any more.
    crgpuvulkan___debug_list_closed(cmd);
#endif
    CRGPU___LIVE_REMOVE(&cmd->_allocator._device._shared->live, CRGPU___OBJECT_COMMAND_LIST);
    eq_array_free(&cmd->_scratch);
    CR_KILL(cmd);
    const CR_ALLOCATOR allocator = cmd->head.allocator;
    cr_string_free(&allocator, cmd->head.debug_name);
    CR_RETIRE(CR_QUARANTINE_OF(cmd), &allocator, crgpu_command_list_vulkan, cmd);
}

#if _DEBUG
void crgpuvulkan___debug_list_opened(crgpu_command_list cmd) {
    // crgpu.h: one list of an allocator open at a time. Vulkan would
    // allow this; D3D12 would refuse it.
    assert(!cmd->_debug_allocator->_open_list && "crgpu_command_list_begin: a list of this allocator is already open; end it first");
    cmd->_debug_allocator->_open_list = cmd;
}

void crgpuvulkan___debug_list_closed(crgpu_command_list cmd) {
    if (cmd->_debug_allocator->_open_list == cmd)
        cmd->_debug_allocator->_open_list = NULL;
}
#endif

void crgpu_command_list_begin(crgpu_command_list cmd) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_begin", "cmd")) return;
#if _DEBUG
    crgpuvulkan___debug_list_opened(cmd);
#endif

    // Reset so this buffer can be re-recorded this frame.
    vkResetCommandBuffer(cmd->_command_buffer_vk, 0);

    // ONE_TIME_SUBMIT_BIT is a hint that this buffer is re-recorded each frame.
    // Remove it if you plan to record once and submit many times.
    VkCommandBufferBeginInfo begin = {0};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd->_command_buffer_vk, &begin);
    crgpu___bound_begin(&cmd->_bound);
}

void crgpu_command_list_end(crgpu_command_list cmd) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_end", "cmd")) return;
    vkEndCommandBuffer(cmd->_command_buffer_vk);
#if _DEBUG
    crgpuvulkan___debug_list_closed(cmd);
#endif
}

void crgpu_command_list_begin_debug_label(crgpu_command_list cmd, const char *label) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_begin_debug_label", "cmd")) return;
    // An event whether or not the label reaches Vulkan (crgpu_command_list_dispatch()).
    crgpu___bound_compute_break(&cmd->_bound);
    PFN_vkCmdBeginDebugUtilsLabelEXT begin = cmd->_allocator._device._vkCmdBeginDebugUtilsLabelEXT;
    if (!begin) return;
    VkDebugUtilsLabelEXT info = {0};
    info.sType      = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
    info.pLabelName = label ? label : "";
    begin(cmd->_command_buffer_vk, &info);
}

void crgpu_command_list_end_debug_label(crgpu_command_list cmd) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_end_debug_label", "cmd")) return;
    crgpu___bound_compute_break(&cmd->_bound);
    PFN_vkCmdEndDebugUtilsLabelEXT end = cmd->_allocator._device._vkCmdEndDebugUtilsLabelEXT;
    if (!end) return;
    end(cmd->_command_buffer_vk);
}

void crgpu_command_list_set_viewports(
    crgpu_command_list cmd,
    uint32_t first_viewport,
    uint32_t viewport_count,
    const CRGPU_VIEWPORT *viewports) {
    if (!cmd || !viewports || viewport_count == 0) return;
    if (CR_STALE(cmd, "crgpu_command_list_set_viewports", "cmd")) return;

    VkViewport *vk_viewports = (VkViewport *) crgpuvulkan___scratch_take(&cmd->_scratch, sizeof(VkViewport) * viewport_count);
    if (!vk_viewports) return;
    // Carrottus GPU's clip space is +Y up on every backend (crgpu.h,
    // crgpu_shader_module_desc), Vulkan's +Y down: a negative height
    // (core since Vulkan 1.1) from the viewport's bottom edge flips it, and
    // keeps winding as D3D12 and Metal decide it.
    for (uint32_t i = 0; i < viewport_count; i++) {
        vk_viewports[i].x = viewports[i].x;
        vk_viewports[i].y = viewports[i].y + viewports[i].height;
        vk_viewports[i].width = viewports[i].width;
        vk_viewports[i].height = -viewports[i].height;
        vk_viewports[i].minDepth = viewports[i].minDepth;
        vk_viewports[i].maxDepth = viewports[i].maxDepth;
    }

    vkCmdSetViewport(cmd->_command_buffer_vk, first_viewport, viewport_count, vk_viewports);
}

void crgpu_command_list_set_scissor_rects(
    crgpu_command_list cmd,
    uint32_t first_scissor_rect,
    uint32_t scissor_rect_count,
    const CRGPU_SCISSOR_RECT *scissor_rects) {
    if (!cmd || !scissor_rects || scissor_rect_count == 0) return;
    if (CR_STALE(cmd, "crgpu_command_list_set_scissor_rects", "cmd")) return;

    VkRect2D *vk_scissors = (VkRect2D *) crgpuvulkan___scratch_take(&cmd->_scratch, sizeof(VkRect2D) * scissor_rect_count);
    if (!vk_scissors) return;
    for (uint32_t i = 0; i < scissor_rect_count; i++) {
        vk_scissors[i].offset.x = (int32_t) scissor_rects[i].x;
        vk_scissors[i].offset.y = (int32_t) scissor_rects[i].y;
        vk_scissors[i].extent.width = (uint32_t) scissor_rects[i].width;
        vk_scissors[i].extent.height = (uint32_t) scissor_rects[i].height;
    }

    vkCmdSetScissor(cmd->_command_buffer_vk, first_scissor_rect, scissor_rect_count, vk_scissors);
}

void crgpu_command_list_set_vertex_buffers(
    crgpu_command_list cmd,
    uint32_t start_slot,
    uint32_t binding_count,
    const crgpu_vertex_buffer_binding *bindings) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_set_vertex_buffers", "cmd")) return;
    // The refusal's words wait for Carrottus GPU's message channel (card S10).
    if (crgpu___internal_check_vertex_buffer_bindings(start_slot, binding_count, bindings)) return;

    // The three arrays, from one block. Strides NULL: the pipeline's.
    const size_t offsets_at = CRGPUVULKAN___SCRATCH_ROUND(sizeof(VkBuffer) * binding_count);
    const size_t sizes_at = offsets_at + CRGPUVULKAN___SCRATCH_ROUND(sizeof(VkDeviceSize) * binding_count);
    uint8_t *block = (uint8_t *) crgpuvulkan___scratch_take(&cmd->_scratch, sizes_at + sizeof(VkDeviceSize) * binding_count);
    if (!block) return;
    VkBuffer *vk_buffers = (VkBuffer *) block;
    VkDeviceSize *vk_offsets = (VkDeviceSize *) (block + offsets_at);
    VkDeviceSize *vk_sizes = (VkDeviceSize *) (block + sizes_at);

    for (uint32_t i = 0; i < binding_count; i++) {
        vk_buffers[i] = bindings[i].buffer->_buffer_vk;
        vk_offsets[i] = (VkDeviceSize) bindings[i].offset;
        vk_sizes[i] = (VkDeviceSize) bindings[i].size;
    }

    vkCmdBindVertexBuffers2(
        cmd->_command_buffer_vk,
        start_slot,
        binding_count,
        vk_buffers,
        vk_offsets,
        vk_sizes,
        NULL);
}

void crgpu_command_list_set_index_buffer(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint64_t size,
    CRGPU_FORMAT format) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_set_index_buffer", "cmd")) return;
    // The refusal's words wait for Carrottus GPU's message channel (card S10).
    if (crgpu___internal_check_index_buffer_binding(buffer, offset, size, format)) return;
    // The size is checked by Carrottus only: vkCmdBindIndexBuffer2 is
    // VK_KHR_maintenance5, not core 1.3.
    vkCmdBindIndexBuffer(
        cmd->_command_buffer_vk,
        buffer->_buffer_vk,
        (VkDeviceSize) offset,
        format == CRGPU_FORMAT_R16_UINT ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
    crgpu___bound_index(&cmd->_bound);
}

CR_RESULT crgpu_command_list_draw(
    crgpu_command_list cmd,
    uint32_t vertex_count,
    uint32_t start_vertex_location) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, false);
    if (checked != CR_SUCCESS) return checked;
    if (vertex_count == 0) return CR_SUCCESS;
    vkCmdDraw(
        cmd->_command_buffer_vk,
        vertex_count,
        1,
        start_vertex_location,
        0);
    return CR_SUCCESS;
}

void crgpu_command_list_bind_graphics_pipeline(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline) {
    if (!cmd || !pipeline) return;
    if (CR_STALE(cmd, "crgpu_command_list_bind_graphics_pipeline", "cmd")) return;
    if (CR_STALE(pipeline, "crgpu_command_list_bind_graphics_pipeline", "pipeline")) return;
    // Inside a pass or on a bundle only, on every backend (crgpu.h).
    if (!crgpu___bound_graphics_bind_records(cmd->_allocator._type, cmd->_rendering_active)) return;

    vkCmdBindPipeline(
        cmd->_command_buffer_vk,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline->_pipeline_vk);
    crgpu___bound_graphics(&cmd->_bound, pipeline->_desc.mesh_module != NULL);
}

CR_RESULT crgpu_command_list_draw_indexed(
    crgpu_command_list cmd,
    uint32_t index_count,
    uint32_t start_index_location,
    int32_t base_vertex_location) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw_indexed", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, true);
    if (checked != CR_SUCCESS) return checked;
    if (index_count == 0) return CR_SUCCESS;
    vkCmdDrawIndexed(
        cmd->_command_buffer_vk,
        index_count,
        1,
        start_index_location,
        base_vertex_location,
        0);
    return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_draw_instanced(
    crgpu_command_list cmd,
    uint32_t vertex_count_per_instance,
    uint32_t instance_count,
    uint32_t start_vertex_location,
    uint32_t start_instance_location) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw_instanced", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, false);
    if (checked != CR_SUCCESS) return checked;
    if (vertex_count_per_instance == 0 || instance_count == 0) return CR_SUCCESS;
    vkCmdDraw(
        cmd->_command_buffer_vk,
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
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw_indexed_instanced", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    const CR_RESULT checked = crgpu___internal_check_draw(cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, true);
    if (checked != CR_SUCCESS) return checked;
    if (index_count_per_instance == 0 || instance_count == 0) return CR_SUCCESS;
    vkCmdDrawIndexed(
        cmd->_command_buffer_vk,
        index_count_per_instance,
        instance_count,
        start_index_location,
        base_vertex_location,
        start_instance_location);
    return CR_SUCCESS;
}

// One vkQueueSubmit carrying everything the desc asks for:
// - the caller's fence waits: each fence a timeline semaphore, waited on at
//   its value at every stage (card S11 f);
// - with a swap chain: a wait on its image_available semaphore, a signal of
//   its render_finished semaphore, and its in-flight VkFence, which is the
//   one VkFence a submit can take;
// - the caller's fence, which is a timeline semaphore and so goes in the
//   signal semaphore list with its value in a VkTimelineSemaphoreSubmitInfo.
CR_RESULT crgpu_command_queue_submit(crgpu_command_queue queue, const crgpu_submit_desc *desc) {
    if (!queue) return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
    if (CR_STALE(queue, "crgpu_command_queue_submit", "queue")) return CR_RESULT_GPU_INVALID_COMMAND_QUEUE;
    if (!desc) return CR_RESULT_NULL_DESC;
    const CR_RESULT base_sr = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_SUBMIT_DESC);
    if (base_sr != CR_SUCCESS) return base_sr;
    if (!desc->cmd_lists) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (desc->cmd_list_count == 0) return CR_RESULT_ZERO_SIZE;
    const CR_RESULT waits_sr = crgpu___internal_check_submit_waits(desc);
    if (waits_sr != CR_SUCCESS) return waits_sr;

    crgpu_swap_chain_vulkan *swap_chain = (crgpu_swap_chain_vulkan *) desc->swap_chain;
    crgpu_fence_vulkan *fence           = (crgpu_fence_vulkan *) desc->signal_fence;

    uint32_t wait_count   = desc->wait_fence_count + (swap_chain ? 1 : 0);
    uint32_t signal_count = (swap_chain ? 1 : 0) + (fence ? 1 : 0);

    // The six arrays, carved from the queue's block, zeroed; a count may be
    // 0. A binary semaphore's value entry is ignored.
    const size_t cmd_bufs_at      = 0;
    const size_t wait_sems_at     = cmd_bufs_at + CRGPUVULKAN___SCRATCH_ROUND(sizeof(VkCommandBuffer) * desc->cmd_list_count);
    const size_t wait_stages_at   = wait_sems_at + CRGPUVULKAN___SCRATCH_ROUND(sizeof(VkSemaphore) * wait_count);
    const size_t wait_values_at   = wait_stages_at + CRGPUVULKAN___SCRATCH_ROUND(sizeof(VkPipelineStageFlags) * wait_count);
    const size_t signal_sems_at   = wait_values_at + CRGPUVULKAN___SCRATCH_ROUND(sizeof(uint64_t) * wait_count);
    const size_t signal_values_at = signal_sems_at + CRGPUVULKAN___SCRATCH_ROUND(sizeof(VkSemaphore) * signal_count);
    const size_t total            = signal_values_at + sizeof(uint64_t) * signal_count;
    uint8_t *block = (uint8_t *) crgpuvulkan___scratch_take(&queue->_scratch, total);
    if (!block) return CR_RESULT_OUT_OF_MEMORY;
    VkCommandBuffer      *cmd_bufs      = (VkCommandBuffer *) (block + cmd_bufs_at);
    VkSemaphore          *wait_sems     = (VkSemaphore *) (block + wait_sems_at);
    VkPipelineStageFlags *wait_stages   = (VkPipelineStageFlags *) (block + wait_stages_at);
    uint64_t             *wait_values   = (uint64_t *) (block + wait_values_at);
    VkSemaphore          *signal_sems   = (VkSemaphore *) (block + signal_sems_at);
    uint64_t             *signal_values = (uint64_t *) (block + signal_values_at);

    for (uint32_t i = 0; i < desc->cmd_list_count; i++) {
        crgpu_command_list_vulkan *cl = (crgpu_command_list_vulkan *) desc->cmd_lists[i];
        cmd_bufs[i] = cl->_command_buffer_vk;
    }

    uint32_t wait_index = 0;
    for (uint32_t i = 0; i < desc->wait_fence_count; i++) {
        const crgpu_fence_vulkan *wait = (const crgpu_fence_vulkan *) desc->wait_fences[i];
        wait_sems[wait_index]   = wait->_semaphore_vk;
        wait_stages[wait_index] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        wait_values[wait_index] = desc->wait_fence_values[i];
        wait_index++;
    }
    uint32_t signal_index = 0;

    VkFence in_flight_fence = VK_NULL_HANDLE;
    if (swap_chain) {
        uint32_t frame = swap_chain->_current_frame;
        wait_sems[wait_index]   = swap_chain->_image_available_semaphores[frame];
        wait_stages[wait_index] = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        wait_index++;
        // render_finished_semaphores is indexed by swapchain IMAGE index, not
        // by the frame-in-flight slot (see
        // crgpuvulkan___fences_semaphores_swapchain_creation_internal and
        // crgpu_swap_chain_present, which waits on this same array using
        // _current_image_index).
        signal_sems[signal_index++] =
            swap_chain->_render_finished_semaphores[swap_chain->_current_image_index];
        in_flight_fence = swap_chain->_in_flight_fences_vk[frame];
    }
    if (fence) {
        signal_sems[signal_index]   = fence->_semaphore_vk;
        signal_values[signal_index] = desc->signal_fence_value;
        signal_index++;
    }

    VkTimelineSemaphoreSubmitInfo timeline = {0};
    timeline.sType                     = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timeline.waitSemaphoreValueCount   = wait_count;
    timeline.pWaitSemaphoreValues      = wait_values;
    timeline.signalSemaphoreValueCount = signal_count;
    timeline.pSignalSemaphoreValues    = signal_values;

    VkSubmitInfo submit = {0};
    submit.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    // A binary semaphore's value entry is ignored; the struct is chained
    // wherever a timeline semaphore is waited on or signaled.
    submit.pNext                = (fence || desc->wait_fence_count) ? &timeline : NULL;
    submit.waitSemaphoreCount   = wait_count;
    submit.pWaitSemaphores      = wait_sems;
    submit.pWaitDstStageMask    = wait_stages;
    submit.commandBufferCount   = desc->cmd_list_count;
    submit.pCommandBuffers      = cmd_bufs;
    submit.signalSemaphoreCount = signal_count;
    submit.pSignalSemaphores    = signal_sems;

    crgpuvulkan___queue_enter(queue);
    VkResult r = vkQueueSubmit(queue->_queue_vk, 1, &submit, in_flight_fence);
    crgpuvulkan___queue_leave(queue);
    if (r != VK_SUCCESS) {
        printf("crgpu: vkQueueSubmit failed (%d)\n", r);
    }
    if (r == VK_ERROR_DEVICE_LOST)
        return CR_RESULT_GPU_DEVICE_LOST;
    return r == VK_SUCCESS ? CR_SUCCESS : CR_RESULT_API_SPECIFIC_FAILURE;
}

void crgpu_command_queue_wait_idle(crgpu_command_queue queue) {
    if (!queue) return;
    if (CR_STALE(queue, "crgpu_command_queue_wait_idle", "queue")) return;
    crgpuvulkan___queue_enter(queue);
    vkQueueWaitIdle(queue->_queue_vk);
    crgpuvulkan___queue_leave(queue);
}

void crgpu_command_list_push_graphics_constants(
    crgpu_command_list    cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t                offset,
    uint32_t                size,
    const void             *data) {
    if (!cmd || !pipeline || !data || size == 0) return;
    if (CR_STALE(cmd, "crgpu_command_list_push_graphics_constants", "cmd")) return;
    if (CR_STALE(pipeline, "crgpu_command_list_push_graphics_constants", "pipeline")) return;

    /* Collect stage flags from all push constant ranges that overlap [offset, offset+size). */
    VkShaderStageFlags stages = 0;
    uint32_t range_count = pipeline->_desc.push_constant_range_count;
    for (uint32_t i = 0; i < range_count; i++) {
        const crgpu_push_constant_range_desc *r = &pipeline->_desc.push_constant_ranges[i];
        // Every stage, through the one translation the pipeline layout was
        // made with: a mesh- or task-only range used to give no stages here,
        // and the push was dropped.
        if (r->offset < offset + size && r->offset + r->size > offset)
            stages |= crgpuvulkan___shader_stages(r->stage_flags);
    }
    if (!stages) return;

    vkCmdPushConstants(
        cmd->_command_buffer_vk,
        pipeline->_pipeline_layout_vk,
        stages, offset, size, data);
}

void crgpu_command_list_push_compute_constants(
    crgpu_command_list     cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t                 offset,
    uint32_t                 size,
    const void              *data) {
    if (!cmd || !pipeline || !data || size == 0) return;
    if (CR_STALE(cmd, "crgpu_command_list_push_compute_constants", "cmd")) return;
    if (CR_STALE(pipeline, "crgpu_command_list_push_compute_constants", "pipeline")) return;
    if (!pipeline->_desc.push_constant_range_count) return;

    /* Every range of a compute pipeline's layout is created with the compute
     * stage alone (crgpu_compute_pipeline_create), so there are no stage
     * flags to collect from the ranges. */
    vkCmdPushConstants(
        cmd->_command_buffer_vk,
        pipeline->_pipeline_layout_vk,
        VK_SHADER_STAGE_COMPUTE_BIT, offset, size, data);
}

void crgpu_command_list_bind_graphics_bindless_resources(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t set_index) {
    if (!cmd || !pipeline) return;
    if (CR_STALE(cmd, "crgpu_command_list_bind_graphics_bindless_resources", "cmd")) return;
    if (CR_STALE(pipeline, "crgpu_command_list_bind_graphics_bindless_resources", "pipeline")) return;
    if (set_index >= CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS) return;
    crgpu_device_vulkan *device = &cmd->_allocator._device;
    if (!device->_bindless) return;

    vkCmdBindDescriptorSets(
        cmd->_command_buffer_vk,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline->_pipeline_layout_vk,
        set_index,
        1, &device->_bindless->set_vk,
        0, NULL);
}

void crgpu_command_list_bind_compute_bindless_resources(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t set_index) {
    if (!cmd || !pipeline) return;
    if (CR_STALE(cmd, "crgpu_command_list_bind_compute_bindless_resources", "cmd")) return;
    if (CR_STALE(pipeline, "crgpu_command_list_bind_compute_bindless_resources", "pipeline")) return;
    if (set_index >= CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS) return;
    crgpu_device_vulkan *device = &cmd->_allocator._device;
    if (!device->_bindless) return;

    vkCmdBindDescriptorSets(
        cmd->_command_buffer_vk,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        pipeline->_pipeline_layout_vk,
        set_index,
        1, &device->_bindless->set_vk,
        0, NULL);
}

void crgpu_command_list_bind_compute_pipeline(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline) {
    if (!cmd || !pipeline) return;
    if (CR_STALE(cmd, "crgpu_command_list_bind_compute_pipeline", "cmd")) return;
    if (CR_STALE(pipeline, "crgpu_command_list_bind_compute_pipeline", "pipeline")) return;
    // Outside a pass only, on every backend (crgpu.h): Vulkan would take it.
    if (cmd->_rendering_active) return;

    vkCmdBindPipeline(
        cmd->_command_buffer_vk,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        pipeline->_pipeline_vk);
    crgpu___bound_compute(&cmd->_bound);
}

CR_RESULT crgpu_command_list_dispatch(
    crgpu_command_list cmd,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_dispatch", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    const CR_RESULT checked = crgpu___internal_check_dispatch(
        cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, group_count_x, group_count_y, group_count_z);
    if (checked != CR_SUCCESS) return checked;
    if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0) return CR_SUCCESS;
    vkCmdDispatch(cmd->_command_buffer_vk, group_count_x, group_count_y, group_count_z);
    return CR_SUCCESS;
}

// VkDispatchIndirectCommand is the 12 bytes the call reads.
static_assert(sizeof(VkDispatchIndirectCommand) == sizeof(crgpu_dispatch_indirect_args),
              "crgpu_dispatch_indirect_args is VkDispatchIndirectCommand");

CR_RESULT crgpu_command_list_dispatch_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_dispatch_indirect", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (!buffer) return CR_RESULT_GPU_INVALID_BUFFER;
    if (CR_STALE(buffer, "crgpu_command_list_dispatch_indirect", "buffer")) return CR_RESULT_GPU_INVALID_BUFFER;
    const CR_RESULT checked =
        crgpu___internal_check_dispatch_indirect(cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, &buffer->_desc, offset);
    if (checked != CR_SUCCESS) return checked;
    vkCmdDispatchIndirect(cmd->_command_buffer_vk, buffer->_buffer_vk, (VkDeviceSize) offset);
    return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_draw_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw_indirect", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (!buffer) return CR_RESULT_GPU_INVALID_BUFFER;
    if (CR_STALE(buffer, "crgpu_command_list_draw_indirect", "buffer")) return CR_RESULT_GPU_INVALID_BUFFER;
    const CR_RESULT checked = crgpu___internal_check_draw_indirect(
        cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, false, &buffer->_desc, offset, draw_count, stride,
        (uint32_t) sizeof(crgpu_draw_indirect_args), crgpuvulkan___max_draw_indirect_count(&cmd->_allocator._device));
    if (checked != CR_SUCCESS) return checked;
    if (draw_count == 0) return CR_SUCCESS;
    vkCmdDrawIndirect(
        cmd->_command_buffer_vk,
        buffer->_buffer_vk,
        (VkDeviceSize) offset,
        draw_count,
        stride);
    return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_draw_indexed_indirect(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw_indexed_indirect", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (!buffer) return CR_RESULT_GPU_INVALID_BUFFER;
    if (CR_STALE(buffer, "crgpu_command_list_draw_indexed_indirect", "buffer")) return CR_RESULT_GPU_INVALID_BUFFER;
    const CR_RESULT checked = crgpu___internal_check_draw_indirect(
        cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, true, &buffer->_desc, offset, draw_count, stride,
        (uint32_t) sizeof(crgpu_draw_indexed_indirect_args), crgpuvulkan___max_draw_indirect_count(&cmd->_allocator._device));
    if (checked != CR_SUCCESS) return checked;
    if (draw_count == 0) return CR_SUCCESS;
    vkCmdDrawIndexedIndirect(
        cmd->_command_buffer_vk,
        buffer->_buffer_vk,
        (VkDeviceSize) offset,
        draw_count,
        stride);
    return CR_SUCCESS;
}

// The count draws (card S91): the device's feature, then the shared checks.
CR_RESULT crgpu_command_list_draw_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw_indirect_count", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (!buffer) return CR_RESULT_GPU_INVALID_BUFFER;
    if (CR_STALE(buffer, "crgpu_command_list_draw_indirect_count", "buffer")) return CR_RESULT_GPU_INVALID_BUFFER;
    if (!count_buffer) return CR_RESULT_GPU_INVALID_BUFFER;
    if (CR_STALE(count_buffer, "crgpu_command_list_draw_indirect_count", "count_buffer")) return CR_RESULT_GPU_INVALID_BUFFER;
    const crgpu_device_vulkan *device = &cmd->_allocator._device;
    const CR_RESULT checked           = crgpu___internal_check_draw_indirect_count(
        cmd->_allocator._type, (device->_features & CRGPU_FEATURE_DRAW_INDIRECT_COUNT) != 0, cmd->_rendering_active, &cmd->_bound, false,
        &buffer->_desc, offset, &count_buffer->_desc, count_offset, max_draw_count, stride, (uint32_t) sizeof(crgpu_draw_indirect_args),
        crgpuvulkan___max_draw_indirect_count(device));
    if (checked != CR_SUCCESS) return checked;
    if (max_draw_count == 0) return CR_SUCCESS;
    vkCmdDrawIndirectCount(
        cmd->_command_buffer_vk,
        buffer->_buffer_vk,
        (VkDeviceSize) offset,
        count_buffer->_buffer_vk,
        (VkDeviceSize) count_offset,
        max_draw_count,
        stride);
    return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_draw_indexed_indirect_count(
    crgpu_command_list cmd,
    crgpu_buffer buffer,
    uint64_t offset,
    crgpu_buffer count_buffer,
    uint64_t count_offset,
    uint32_t max_draw_count,
    uint32_t stride) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_draw_indexed_indirect_count", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (!buffer) return CR_RESULT_GPU_INVALID_BUFFER;
    if (CR_STALE(buffer, "crgpu_command_list_draw_indexed_indirect_count", "buffer")) return CR_RESULT_GPU_INVALID_BUFFER;
    if (!count_buffer) return CR_RESULT_GPU_INVALID_BUFFER;
    if (CR_STALE(count_buffer, "crgpu_command_list_draw_indexed_indirect_count", "count_buffer")) return CR_RESULT_GPU_INVALID_BUFFER;
    const crgpu_device_vulkan *device = &cmd->_allocator._device;
    const CR_RESULT checked           = crgpu___internal_check_draw_indirect_count(
        cmd->_allocator._type, (device->_features & CRGPU_FEATURE_DRAW_INDIRECT_COUNT) != 0, cmd->_rendering_active, &cmd->_bound, true,
        &buffer->_desc, offset, &count_buffer->_desc, count_offset, max_draw_count, stride,
        (uint32_t) sizeof(crgpu_draw_indexed_indirect_args), crgpuvulkan___max_draw_indirect_count(device));
    if (checked != CR_SUCCESS) return checked;
    if (max_draw_count == 0) return CR_SUCCESS;
    vkCmdDrawIndexedIndirectCount(
        cmd->_command_buffer_vk,
        buffer->_buffer_vk,
        (VkDeviceSize) offset,
        count_buffer->_buffer_vk,
        (VkDeviceSize) count_offset,
        max_draw_count,
        stride);
    return CR_SUCCESS;
}

#if CRGPU_EXT_MESH_SHADING
CR_RESULT crgpu_command_list_dispatch_mesh(
    crgpu_command_list cmd,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z) {
    if (!cmd) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (CR_STALE(cmd, "crgpu_command_list_dispatch_mesh", "cmd")) return CR_RESULT_GPU_INVALID_COMMAND_LIST;
    if (!(cmd->_allocator._device._features & CRGPU_FEATURE_MESH_SHADING)) return CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED;
    const CR_RESULT checked = crgpu___internal_check_dispatch_mesh(
        cmd->_allocator._type, cmd->_rendering_active, &cmd->_bound, group_count_x, group_count_y, group_count_z);
    if (checked != CR_SUCCESS) return checked;
    if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0) return CR_SUCCESS;
    // Loaded once at device creation via vkGetDeviceProcAddr (see
    // crgpuvulkancontext.c), on a device created with
    // CRGPU_FEATURE_MESH_SHADING, which the check above holds.
    PFN_vkCmdDrawMeshTasksEXT draw_mesh_tasks = cmd->_allocator._device._vkCmdDrawMeshTasksEXT;
    assert(draw_mesh_tasks);
    draw_mesh_tasks(cmd->_command_buffer_vk, group_count_x, group_count_y, group_count_z);
    return CR_SUCCESS;
}
#endif

#if CRGPU_EXT_DEPTH_BOUNDS_TEST
void crgpu_command_list_set_depth_bounds(
    crgpu_command_list cmd,
    float min_depth_bounds,
    float max_depth_bounds) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_set_depth_bounds", "cmd")) return;
    // Without the feature depthBounds was never switched on for this device,
    // so vkCmdSetDepthBounds would be invalid to call at all.
    const bool enabled = (cmd->_allocator._device._features & CRGPU_FEATURE_DEPTH_BOUNDS_TEST) != 0;
    assert(enabled && "crgpu_command_list_set_depth_bounds: the device was created without CRGPU_FEATURE_DEPTH_BOUNDS_TEST");
    if (!enabled) return;
    vkCmdSetDepthBounds(cmd->_command_buffer_vk, min_depth_bounds, max_depth_bounds);
}
#endif

// One reference for both faces (crgpu.h): VK_STENCIL_FACE_FRONT_AND_BACK.
// A pipeline with stencil state has VK_DYNAMIC_STATE_STENCIL_REFERENCE
// (crgpuvulkanshader.c); one without ignores the value.
void crgpu_command_list_set_stencil_reference(crgpu_command_list cmd, uint8_t reference) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_set_stencil_reference", "cmd")) return;
    vkCmdSetStencilReference(cmd->_command_buffer_vk, VK_STENCIL_FACE_FRONT_AND_BACK, reference);
}

// ---------------------------------------------------------------------------
// crgpu_command_list_pipeline_barrier — CRGPU_RESOURCE_STATE -> VkAccessFlags /
// VkPipelineStageFlags / VkImageLayout. Distinct from the CRGPU_IMAGE_LAYOUT
// mechanism crgpu_command_list_image_barrier already uses (crgpuvulkanrenderpass.c)
// — that path stays the one used for swap chain/render target transitions;
// this one exists for the more general resource-state model (buffers, plus
// images expressed the same way) declared alongside CRGPU_RESOURCE_STATE.
// ---------------------------------------------------------------------------

static VkAccessFlags crgpu_vk___resource_state_to_access(CRGPU_RESOURCE_STATE state) {
    switch (state) {
    // A vertex or a uniform buffer, as crgpu.h has it (D3D12's
    // VERTEX_AND_CONSTANT_BUFFER): read by vertex input and by shaders.
    case CRGPU_RESOURCE_STATE_VERTEX_BUFFER:
        return VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT;
    case CRGPU_RESOURCE_STATE_INDEX_BUFFER:
        return VK_ACCESS_INDEX_READ_BIT;
    // Read as well as written (a load op of LOAD, blending, the depth test),
    // as layout_to_access in crgpuvulkanrenderpass.c.
    case CRGPU_RESOURCE_STATE_RENDER_TARGET:
        return VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    // A depth resolve's target too (card A4): Vulkan writes it as a colour
    // attachment write, as layout_to_access has it.
    case CRGPU_RESOURCE_STATE_DEPTH_WRITE:
        return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    // Card A11: tested against and sampled, never written.
    case CRGPU_RESOURCE_STATE_DEPTH_READ:
        return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
    case CRGPU_RESOURCE_STATE_SHADER_RESOURCE:
        return VK_ACCESS_SHADER_READ_BIT;
    case CRGPU_RESOURCE_STATE_UNORDERED_ACCESS:
        return VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    case CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT:
        return VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    case CRGPU_RESOURCE_STATE_COPY_SOURCE:
        return VK_ACCESS_TRANSFER_READ_BIT;
    case CRGPU_RESOURCE_STATE_COPY_DEST:
        return VK_ACCESS_TRANSFER_WRITE_BIT;
    // A build reads its vertices, indices, AABBs and instances as shader
    // reads, and its scratch as acceleration structure reads and writes;
    // a compacted size is copied out of its query by a transfer.
    case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_BUILD_INPUT:
        return VK_ACCESS_SHADER_READ_BIT;
    case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH:
        return VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST:
        return VK_ACCESS_TRANSFER_WRITE_BIT;
    case CRGPU_RESOURCE_STATE_PRESENT:
    case CRGPU_RESOURCE_STATE_COMMON:
    default:
        return 0;
    }
}

static VkPipelineStageFlags crgpu_vk___resource_state_to_stage(CRGPU_RESOURCE_STATE state) {
    switch (state) {
    case CRGPU_RESOURCE_STATE_VERTEX_BUFFER:
        return VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    case CRGPU_RESOURCE_STATE_INDEX_BUFFER:
        return VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    case CRGPU_RESOURCE_STATE_RENDER_TARGET:
        return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    case CRGPU_RESOURCE_STATE_DEPTH_WRITE:
        return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    case CRGPU_RESOURCE_STATE_DEPTH_READ:
        return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    case CRGPU_RESOURCE_STATE_SHADER_RESOURCE:
    case CRGPU_RESOURCE_STATE_UNORDERED_ACCESS:
        return VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    case CRGPU_RESOURCE_STATE_INDIRECT_ARGUMENT:
        return VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    case CRGPU_RESOURCE_STATE_COPY_SOURCE:
    case CRGPU_RESOURCE_STATE_COPY_DEST:
    case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SIZE_DEST:
        return VK_PIPELINE_STAGE_TRANSFER_BIT;
    case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_BUILD_INPUT:
    case CRGPU_RESOURCE_STATE_ACCELERATION_STRUCTURE_SCRATCH:
        return VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    case CRGPU_RESOURCE_STATE_PRESENT:
        return VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    case CRGPU_RESOURCE_STATE_COMMON:
    default:
        return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    }
}

static VkImageLayout crgpu_vk___resource_state_to_image_layout(CRGPU_RESOURCE_STATE state) {
    switch (state) {
    case CRGPU_RESOURCE_STATE_RENDER_TARGET:
        return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    case CRGPU_RESOURCE_STATE_DEPTH_WRITE:
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    case CRGPU_RESOURCE_STATE_DEPTH_READ:
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    case CRGPU_RESOURCE_STATE_SHADER_RESOURCE:
        return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case CRGPU_RESOURCE_STATE_UNORDERED_ACCESS:
        return VK_IMAGE_LAYOUT_GENERAL;
    case CRGPU_RESOURCE_STATE_COPY_SOURCE:
        return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case CRGPU_RESOURCE_STATE_COPY_DEST:
        return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    case CRGPU_RESOURCE_STATE_PRESENT:
        return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    case CRGPU_RESOURCE_STATE_COMMON:
    default:
        return VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

void crgpu_command_list_pipeline_barrier(
    crgpu_command_list cmd,
    const crgpu_buffer_barrier *buffer_barriers,
    uint32_t buffer_barrier_count,
    const crgpu_image_barrier *image_barriers,
    uint32_t image_barrier_count) {
    if (!cmd) return;
    if (CR_STALE(cmd, "crgpu_command_list_pipeline_barrier", "cmd")) return;
    if (buffer_barrier_count > 0 && !buffer_barriers) return;
    for (uint32_t buffer_barriers_i = 0; buffer_barriers_i < buffer_barrier_count; ++buffer_barriers_i)
        if (cr_struct_check(&buffer_barriers[buffer_barriers_i].base, CR_STRUCT_TYPE_GPU_BUFFER_BARRIER) != CR_SUCCESS)
            return;
    if (image_barrier_count > 0 && !image_barriers) return;
    for (uint32_t image_barriers_i = 0; image_barriers_i < image_barrier_count; ++image_barriers_i)
        if (cr_struct_check(&image_barriers[image_barriers_i].base, CR_STRUCT_TYPE_GPU_IMAGE_BARRIER) != CR_SUCCESS)
            return;
    if (buffer_barrier_count == 0 && image_barrier_count == 0) return;

    VkPipelineStageFlags src_stage = 0;
    VkPipelineStageFlags dst_stage = 0;

    // Both arrays, from one block; nothing is recorded if it can't be made.
    const size_t images_at = CRGPUVULKAN___SCRATCH_ROUND(sizeof(VkBufferMemoryBarrier) * buffer_barrier_count);
    uint8_t *block = (uint8_t *) crgpuvulkan___scratch_take(
        &cmd->_scratch, images_at + sizeof(VkImageMemoryBarrier) * image_barrier_count);
    if (!block) return;
    VkBufferMemoryBarrier *vk_buffer_barriers = buffer_barrier_count ? (VkBufferMemoryBarrier *) block : NULL;
    VkImageMemoryBarrier *vk_image_barriers = image_barrier_count ? (VkImageMemoryBarrier *) (block + images_at) : NULL;
    for (uint32_t i = 0; i < buffer_barrier_count; i++) {
        const crgpu_buffer_barrier *b = &buffer_barriers[i];
        vk_buffer_barriers[i].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        vk_buffer_barriers[i].srcAccessMask = crgpu_vk___resource_state_to_access(b->state_before);
        vk_buffer_barriers[i].dstAccessMask = crgpu_vk___resource_state_to_access(b->state_after);
        vk_buffer_barriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk_buffer_barriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk_buffer_barriers[i].buffer = b->buffer->_buffer_vk;
        vk_buffer_barriers[i].offset = 0;
        vk_buffer_barriers[i].size = VK_WHOLE_SIZE;

        // Out of COMMON, a buffer may have been used in any way before, in
        // an earlier submission (crgpu_buffer_barrier). Vulkan doesn't order
        // a submission after the one before it, so the barrier waits for
        // every earlier command and makes every write available, as D3D12's
        // does (SyncBefore ALL, card S109); a buffer copied into in COMMON
        // is then ordered before a later submission's copy over it.
        if (b->state_before == CRGPU_RESOURCE_STATE_COMMON) {
            vk_buffer_barriers[i].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            src_stage |= VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        } else {
            src_stage |= crgpu_vk___resource_state_to_stage(b->state_before);
        }
        dst_stage |= crgpu_vk___resource_state_to_stage(b->state_after);
    }

    for (uint32_t i = 0; i < image_barrier_count; i++) {
        const crgpu_image_barrier *b = &image_barriers[i];
        // Every aspect of the image's format, as the layout barriers take
        // them: Vulkan wants depth and stencil together for a format with
        // both (VUID-VkImageMemoryBarrier-image-03320), and a depth image
        // moved between two states that aren't DEPTH_WRITE is still depth.
        // Chosen by the states before 0.7.0, which named the depth aspect
        // alone for a depth and stencil image and colour for any depth
        // image out of DEPTH_WRITE's pairs.
        const VkImageAspectFlags aspect = cr_format_aspect(b->image->_format_vk);

        vk_image_barriers[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        vk_image_barriers[i].srcAccessMask = crgpu_vk___resource_state_to_access(b->state_before);
        vk_image_barriers[i].dstAccessMask = crgpu_vk___resource_state_to_access(b->state_after);
        vk_image_barriers[i].oldLayout = crgpu_vk___resource_state_to_image_layout(b->state_before);
        vk_image_barriers[i].newLayout = crgpu_vk___resource_state_to_image_layout(b->state_after);
        vk_image_barriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk_image_barriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk_image_barriers[i].image = b->image->_image_vk;
        vk_image_barriers[i].subresourceRange.aspectMask = aspect;
        vk_image_barriers[i].subresourceRange.baseMipLevel = 0;
        vk_image_barriers[i].subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
        vk_image_barriers[i].subresourceRange.baseArrayLayer = 0;
        vk_image_barriers[i].subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

        // Out of PRESENT or COMMON (UNDEFINED) the layout transition waits at
        // the destination stage, so that it chains to a swap chain image's
        // acquire semaphore and to earlier work, as
        // crgpuvulkan___cmd_image_barrier_raw explains.
        const VkPipelineStageFlags after_stage = crgpu_vk___resource_state_to_stage(b->state_after);
        if (b->state_before == CRGPU_RESOURCE_STATE_PRESENT || b->state_before == CRGPU_RESOURCE_STATE_COMMON)
            src_stage |= after_stage;
        else
            src_stage |= crgpu_vk___resource_state_to_stage(b->state_before);
        dst_stage |= after_stage;
    }

    // Only what the list's queue runs (crgpuvulkan.h): a compute or copy
    // list records no graphics work for a graphics stage or access to
    // order, and Vulkan refuses one there (VUID-vkCmdPipelineBarrier-
    // srcStageMask-06461 and dstStageMask-06462).
    const CRGPU_COMMAND_LIST_TYPE type = cmd->_allocator._type;
    const VkAccessFlags accesses = crgpuvulkan___list_accesses(type);
    for (uint32_t i = 0; i < buffer_barrier_count; i++) {
        vk_buffer_barriers[i].srcAccessMask &= accesses;
        vk_buffer_barriers[i].dstAccessMask &= accesses;
    }
    for (uint32_t i = 0; i < image_barrier_count; i++) {
        vk_image_barriers[i].srcAccessMask &= accesses;
        vk_image_barriers[i].dstAccessMask &= accesses;
    }
    src_stage &= crgpuvulkan___list_stages(type);
    dst_stage &= crgpuvulkan___list_stages(type);
    if (!src_stage) src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (!dst_stage) dst_stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;

    vkCmdPipelineBarrier(
        cmd->_command_buffer_vk,
        src_stage, dst_stage,
        0,
        0, NULL,
        buffer_barrier_count, vk_buffer_barriers,
        image_barrier_count, vk_image_barriers);
}

#if __cplusplus
}
#endif

#endif // CRGPU_COMPILE_VULKAN_API

