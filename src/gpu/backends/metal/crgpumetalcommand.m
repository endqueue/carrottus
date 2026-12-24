//
// Carrottus GPU Metal backend - command queues/buffers and submission.
// crgpu_command_queue, crgpu_command_allocator, and crgpu_command_list
// are implemented and verified against real Apple hardware. Command list
// encoding (viewports, draws, pipeline binds, ...) below is still a
// placeholder pending its own pass - see the remaining METAL API CODE markers.
//

#if CRGPU_COMPILE_METAL_API

#include "crgpu.h"
#include "crcore.h"
#include "crgpumetal.h"
#include <Metal/Metal.h>
#include <assert.h>
#include <string.h>
#include "../../../crstructbase.h"

CR_RESULT crgpu_command_queue_get(
    crgpu_device device,
    CRGPU_COMMAND_LIST_TYPE type,
    uint32_t index,
    crgpu_command_queue *out_queue) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_command_queue_get", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	crgpu_command_queue *queues = NULL;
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

// Metal's MTLCommandBufferErrorDeviceRemoved, by its value: the macOS 27
// SDK deprecates the name ("cannot occur on Apple Silicon") and the iOS
// SDKs don't declare it, but a Mac with a removable GPU reports it.
#define CRGPUMETAL___ERROR_DEVICE_REMOVED ((NSInteger)11)

// Whether a command buffer's error leaves its device unusable to the
// process (card S85): removed, its GPU access revoked (after repeated
// faults), or not permitted (GPU work from an app in the background on
// iOS). Every other error - a timeout, a page fault, out of memory, an
// invalid resource - fails that buffer alone, and the device goes on, as
// crcore.h says of CR_RESULT_GPU_DEVICE_LOST.
static bool crgpumetal___internal_loses_device(NSInteger code) {
	return code == CRGPUMETAL___ERROR_DEVICE_REMOVED || code == MTLCommandBufferErrorAccessRevoked ||
	       code == MTLCommandBufferErrorNotPermitted;
}

void crgpumetal___internal_watch_commit(crgpu_device_metal *device, id<MTLCommandBuffer> buffer) {
	bool fail = false;
#if _DEBUG
	fail = atomic_exchange(&device->_testing_fail_next, false);
#endif
	dispatch_group_t completions = device->_completions;
	dispatch_group_enter(completions);
	atomic_fetch_add_explicit(&device->_commits, 1, memory_order_release);
	// Runs on a thread of Metal's once the buffer has run or failed. It
	// only reads the buffer's status and error and stores a flag the
	// device's calls read; it calls nothing of the caller's. The NSError
	// goes to Carrottus GPU's message callback once it has one (card S10);
	// until then nothing prints it.
	[buffer addCompletedHandler:^(id<MTLCommandBuffer> done) {
		(void)atomic_load_explicit(&device->_commits, memory_order_acquire);
		NSInteger code = 0;
		if (done.status == MTLCommandBufferStatusError && [done.error.domain isEqualToString:MTLCommandBufferErrorDomain])
			code = done.error.code;
		if (fail)
			code = CRGPUMETAL___ERROR_DEVICE_REMOVED;
		if (crgpumetal___internal_loses_device(code))
			atomic_store(&device->_lost, true);
		dispatch_group_leave(completions);
	}];
}

#if _DEBUG
void crgpumetal___testing_fail_next_commit(crgpu_device device) {
	if (device)
		atomic_store(&((crgpu_device_metal *)device)->_testing_fail_next, true);
}
#endif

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
	crgpu_device_metal *device = ((crgpu_command_queue_metal *)queue)->_parent_device;
	if (atomic_load(&device->_lost))
		return CR_RESULT_GPU_DEVICE_LOST;

	// Metal command buffers are bound to the queue they were created from
	// (see crgpu_command_list_create) rather than submitted to an arbitrary
	// queue at commit time the way Vulkan/D3D12 command lists are - there is
	// no per-submit queue selection to make here beyond committing each buffer.
	crgpumetal___queue_enter((crgpu_command_queue_metal *)queue);
	for (uint32_t i = 0; i < cmd_list_count; i++) {
		crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd_lists[i];
		if (cmd_list_metal && cmd_list_metal->_command_buffer_mtl) {
			crgpumetal___internal_watch_commit(device, cmd_list_metal->_command_buffer_mtl);
			[cmd_list_metal->_command_buffer_mtl commit];
		}
	}
	crgpumetal___queue_leave((crgpu_command_queue_metal *)queue);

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
	crgpu_submit_desc desc = {0};
	desc.base.type = CR_STRUCT_TYPE_GPU_SUBMIT_DESC;
	desc.cmd_lists           = cmd_lists;
	desc.cmd_list_count      = cmd_list_count;
	desc.swap_chain          = swap_chain;
	return crgpu_command_queue_submit(queue, &desc);
}

// The queue a command allocator's lists pull their command buffers from:
// the first of its type the device has, a bundle's the first direct one
// (Metal has no bundle, let alone a bundle queue). NULL when the device has
// none of that type, which crgpu_command_allocator_create refuses.
static crgpu_command_queue_metal *crgpumetal___internal_resolve_allocator_queue(
    crgpu_device_metal *device,
    CRGPU_COMMAND_LIST_TYPE type) {
	switch (type) {
	case CRGPU_COMMAND_LIST_TYPE_COPY:
		return device->_cmd_queue_count_copy ? (crgpu_command_queue_metal *)device->_cmd_queues_copy[0] : NULL;
	case CRGPU_COMMAND_LIST_TYPE_COMPUTE:
		return device->_cmd_queue_count_compute ? (crgpu_command_queue_metal *)device->_cmd_queues_compute[0] : NULL;
	case CRGPU_COMMAND_LIST_TYPE_DIRECT:
	case CRGPU_COMMAND_LIST_TYPE_BUNDLE:
		return device->_cmd_queue_count_direct ? (crgpu_command_queue_metal *)device->_cmd_queues_direct[0] : NULL;
	default:
		return NULL;
	}
}

// Lets go of cmd_list_metal's recording: ends whichever encoder is open
// and releases it, then releases the command buffer, never committing it
// (that would run what was recorded). Called when the list is begun (it
// takes a new buffer), its allocator reset and the list destroyed, so a
// list holds a buffer only from its begin to the next of those: none for
// being created or reset. A command buffer that is
// never committed gives its place in the queue back only when it is
// deallocated, and a queue hands out a fixed number at once
// (maxCommandBufferCount, 64 by default), after which -commandBuffer blocks
// for good; so nothing may keep a dropped recording's buffer: no encoder
// left open (each holds its buffer) and no autoreleased reference (each
// encoder is made in a pool of its own, as the buffer is in
// crgpumetal___internal_acquire_command_buffer). Releasing a committed
// buffer is safe too: Metal keeps it until it has run.
static void crgpumetal___internal_drop_recording(crgpu_command_list_metal *cmd_list_metal) {
	if (cmd_list_metal->_active_render_encoder) {
		[cmd_list_metal->_active_render_encoder endEncoding];
		[cmd_list_metal->_active_render_encoder release];
		cmd_list_metal->_active_render_encoder = nil;
	}
	crgpumetal___internal_end_active_compute_encoder(cmd_list_metal);
	crgpumetal___internal_end_active_blit_encoder(cmd_list_metal);
	[cmd_list_metal->_command_buffer_mtl release];
	cmd_list_metal->_command_buffer_mtl = nil;
}

// Pulls a fresh id<MTLCommandBuffer> for cmd_list_metal from its allocator's
// queue at crgpu_command_list_begin; the list holds none
// (crgpumetal___internal_drop_recording). Metal command buffers are
// single-use - once committed they can't be reset and re-recorded the way
// a VkCommandBuffer or ID3D12GraphicsCommandList can. Taken at the begin,
// not at the list's creation: an uncommitted buffer holds its place in the
// queue, so a list that held one while idle would count against the
// queue's fixed number for as long as it lived. -commandBuffer returns an
// autoreleased object (unlike -newCommandQueue), so it is retained.
//
// The pool here is drained before this returns, which leaves the retain
// as the buffer's only reference. Without it the autoreleased reference
// waits for a pool of the caller's, and a caller that is plain C with no
// run loop has none that ever drains: a buffer released without being
// committed would then never be deallocated, and so never give its place
// in the queue back (crgpumetal___internal_drop_recording).
static void crgpumetal___internal_acquire_command_buffer(
    crgpu_command_list_metal *cmd_list_metal) {
	crgpu_command_allocator_metal *allocator_metal = cmd_list_metal->_parent_allocator;
	if (!allocator_metal || !allocator_metal->_parent_queue)
		return;
	id<MTLCommandQueue> queue_mtl = allocator_metal->_parent_queue->_command_queue_mtl;
	if (!queue_mtl)
		return;

	@autoreleasepool {
		cmd_list_metal->_command_buffer_mtl = [[queue_mtl commandBuffer] retain];
	}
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
	crgpu_command_queue_metal *queue = crgpumetal___internal_resolve_allocator_queue(device, desc->type);
	if (!queue)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST_TYPE;

	crgpu_command_allocator_metal *allocator_metal =
	    CR_NEW_ZEROED(&device->head.allocator, crgpu_command_allocator_metal);
	if (!allocator_metal)
		return CR_RESULT_OUT_OF_MEMORY;
	allocator_metal->head.allocator = device->head.allocator;
	CR_BIRTH_IN(allocator_metal, &device->_quarantine);
	allocator_metal->_parent_device = (crgpu_device_metal *)device;
	allocator_metal->_desc          = *desc;
	allocator_metal->_parent_queue  = queue;

	CRGPU___LIVE_ADD(&allocator_metal->_parent_device->_live, CRGPU___OBJECT_COMMAND_ALLOCATOR);
	*out_allocator = (crgpu_command_allocator)allocator_metal;
	return CR_SUCCESS;
}

void crgpu_command_allocator_destroy(crgpu_command_allocator allocator) {
	crgpu_command_allocator_metal *allocator_metal = (crgpu_command_allocator_metal *)allocator;
	if (allocator_metal) {
		if (CR_STALE(allocator, "crgpu_command_allocator_destroy", "allocator"))
			return;
		// _parent_queue is borrowed from the device, which releases it.
		CRGPU___LIVE_REMOVE(&allocator_metal->_parent_device->_live, CRGPU___OBJECT_COMMAND_ALLOCATOR);
		CR_KILL(allocator);
		const CR_ALLOCATOR memory_allocator = allocator_metal->head.allocator;
		cr_string_free(&memory_allocator, allocator_metal->head.debug_name);
		CR_RETIRE(CR_QUARANTINE_OF(allocator_metal), &memory_allocator, crgpu_command_allocator_metal, allocator_metal);
	}
}

CR_RESULT crgpu_command_allocator_reset(crgpu_command_allocator allocator) {
	if (!allocator)
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
	if (CR_STALE(allocator, "crgpu_command_allocator_reset", "allocator"))
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
#if _DEBUG
	// crgpu.h: no list of the allocator is open when it is reset.
	assert(!((crgpu_command_allocator_metal *)allocator)->_open_list &&
	       "crgpu_command_allocator_reset: a list of this allocator is still open");
#endif

	// This allocator holds no pooled Metal object of its own (see
	// crgpu_command_allocator_metal in crgpumetal.h). A recording made
	// before the reset is never submitted after it (crgpu.h), so each of
	// its lists lets go of its buffer, committed or not; its next begin
	// takes a new one.
	for (crgpu_command_list_metal *list = ((crgpu_command_allocator_metal *)allocator)->_first_list; list;
	     list = list->_next_in_allocator)
		crgpumetal___internal_drop_recording(list);

	return CR_SUCCESS;
}

CR_RESULT crgpu_command_list_create(
    crgpu_command_allocator allocator,
    crgpu_command_list *out_cmd_list) {
	if (!allocator)
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
	if (CR_STALE(allocator, "crgpu_command_list_create", "allocator"))
		return CR_RESULT_GPU_INVALID_COMMAND_ALLOCATOR;
	if (!out_cmd_list)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;

	CR_RESULT sr = CR_SUCCESS;

	crgpu_command_list_metal *cmd_list_metal =
	    CR_NEW_ZEROED(&allocator->head.allocator, crgpu_command_list_metal);
	if (!cmd_list_metal) {
		sr = CR_RESULT_GENERAL_FAILURE;
		goto failedattempt;
	}
	cmd_list_metal->head.allocator    = allocator->head.allocator;
	CR_BIRTH_IN(cmd_list_metal, &allocator->_parent_device->_quarantine);
	cmd_list_metal->_parent_allocator = (crgpu_command_allocator_metal *)allocator;

	cmd_list_metal->_pass_desc_mtl = [[MTLRenderPassDescriptor alloc] init];
	bool made                      = cmd_list_metal->_pass_desc_mtl != nil;
	if (made && (cmd_list_metal->_parent_allocator->_parent_device->_features & CRGPU_FEATURE_RAY_QUERY)) {
		cmd_list_metal->_rq_top_desc_mtl    = [[MTLInstanceAccelerationStructureDescriptor alloc] init];
		cmd_list_metal->_rq_bottom_desc_mtl = [[MTLPrimitiveAccelerationStructureDescriptor alloc] init];
		cmd_list_metal->_rq_geometries_mtl  = [[NSMutableArray alloc] init];
		cmd_list_metal->_rq_triangles_mtl   = [[NSMutableArray alloc] init];
		cmd_list_metal->_rq_boxes_mtl       = [[NSMutableArray alloc] init];
		made = cmd_list_metal->_rq_top_desc_mtl && cmd_list_metal->_rq_bottom_desc_mtl && cmd_list_metal->_rq_geometries_mtl &&
		       cmd_list_metal->_rq_triangles_mtl && cmd_list_metal->_rq_boxes_mtl;
		if (made)
			cmd_list_metal->_rq_bottom_desc_mtl.geometryDescriptors = cmd_list_metal->_rq_geometries_mtl;
	}
	if (!made) {
		[cmd_list_metal->_pass_desc_mtl release];
		[cmd_list_metal->_rq_top_desc_mtl release];
		[cmd_list_metal->_rq_bottom_desc_mtl release];
		[cmd_list_metal->_rq_geometries_mtl release];
		[cmd_list_metal->_rq_triangles_mtl release];
		[cmd_list_metal->_rq_boxes_mtl release];
		const CR_ALLOCATOR list_allocator = cmd_list_metal->head.allocator;
		CR_KILL(cmd_list_metal);
		CR_DELETE(&list_allocator, crgpu_command_list_metal, cmd_list_metal);
		sr = CR_RESULT_OUT_OF_MEMORY;
		goto failedattempt;
	}
	// No command buffer until the list is begun.
	{
		crgpu_command_allocator_metal *allocator_metal = cmd_list_metal->_parent_allocator;
		cmd_list_metal->_next_in_allocator = allocator_metal->_first_list;
		if (allocator_metal->_first_list)
			allocator_metal->_first_list->_prev_in_allocator = cmd_list_metal;
		allocator_metal->_first_list = cmd_list_metal;
	}

	CRGPU___LIVE_ADD(&cmd_list_metal->_parent_allocator->_parent_device->_live, CRGPU___OBJECT_COMMAND_LIST);
	*out_cmd_list = (crgpu_command_list)cmd_list_metal;

	return sr;

failedattempt:
	return sr;
}

void crgpu_command_list_destroy(crgpu_command_list cmd) {
	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	if (cmd_list_metal) {
		if (CR_STALE(cmd, "crgpu_command_list_destroy", "cmd"))
			return;
		crgpumetal___internal_drop_recording(cmd_list_metal);
		{
			crgpu_command_allocator_metal *allocator_metal = cmd_list_metal->_parent_allocator;
			if (cmd_list_metal->_prev_in_allocator)
				cmd_list_metal->_prev_in_allocator->_next_in_allocator = cmd_list_metal->_next_in_allocator;
			else
				allocator_metal->_first_list = cmd_list_metal->_next_in_allocator;
			if (cmd_list_metal->_next_in_allocator)
				cmd_list_metal->_next_in_allocator->_prev_in_allocator = cmd_list_metal->_prev_in_allocator;
		}
		[cmd_list_metal->_pass_desc_mtl release];
		[cmd_list_metal->_rq_top_desc_mtl release];
		[cmd_list_metal->_rq_bottom_desc_mtl release];
		[cmd_list_metal->_rq_geometries_mtl release];
		[cmd_list_metal->_rq_triangles_mtl release];
		[cmd_list_metal->_rq_boxes_mtl release];
#if _DEBUG
		// A list destroyed open is not open any more.
		if (cmd_list_metal->_parent_allocator->_open_list == cmd)
			cmd_list_metal->_parent_allocator->_open_list = NULL;
#endif
		CRGPU___LIVE_REMOVE(&cmd_list_metal->_parent_allocator->_parent_device->_live, CRGPU___OBJECT_COMMAND_LIST);
		CR_KILL(cmd);
		const CR_ALLOCATOR allocator = cmd_list_metal->head.allocator;
		cr_string_free(&allocator, cmd_list_metal->head.debug_name);
		CR_RETIRE(CR_QUARANTINE_OF(cmd_list_metal), &allocator, crgpu_command_list_metal, cmd_list_metal);
	}
}

void crgpu_command_list_begin(crgpu_command_list cmd) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_begin", "cmd"))
		return;

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
#if _DEBUG
	// crgpu.h: one list of an allocator open at a time. Metal would
	// allow this; D3D12 would refuse it.
	assert(!cmd_list_metal->_parent_allocator->_open_list &&
	       "crgpu_command_list_begin: a list of this allocator is already open; end it first");
	cmd_list_metal->_parent_allocator->_open_list = cmd;
#endif
	// A recording starts with nothing pushed, as a Vulkan command buffer does.
	cmd_list_metal->_push_constants_pending_stages = 0;
	// The last recording, submitted or not, is let go of, and a new
	// buffer taken.
	crgpumetal___internal_drop_recording(cmd_list_metal);
	crgpumetal___internal_acquire_command_buffer(cmd_list_metal);
	crgpu___bound_begin(&cmd_list_metal->_bound);
	cmd_list_metal->_bound_pipeline         = NULL;
	cmd_list_metal->_bound_compute_pipeline = NULL;
	cmd_list_metal->_bound_index_buffer     = NULL;
	memset(cmd_list_metal->_vertex_buffers, 0, sizeof(cmd_list_metal->_vertex_buffers));
	memset(cmd_list_metal->_compute_sets, 0, sizeof(cmd_list_metal->_compute_sets));
	cmd_list_metal->_compute_offsets_dirty = false;
	cmd_list_metal->_compute_push_dirty    = false;
}

void crgpu_command_list_end(crgpu_command_list cmd) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_end", "cmd"))
		return;
#if _DEBUG
	{
		crgpu_command_allocator_metal *allocator_metal = ((crgpu_command_list_metal *)cmd)->_parent_allocator;
		if (allocator_metal->_open_list == cmd)
			allocator_metal->_open_list = NULL;
	}
#endif

	// Metal command buffers have no vkEndCommandBuffer/Close() equivalent -
	// encoding simply stops once the last active encoder is ended, and the
	// buffer is submittable as-is. Rendering already requires the caller to
	// end it explicitly via crgpu_command_list_end_rendering (there's no equivalent
	// "end dispatch"/"end copy" call in the public API for compute or blit
	// encoders, so this is the one place that's guaranteed to run before
	// every commit - see crgpu_command_list_dispatch/crgpu_command_list_bind_compute_pipeline
	// below and crgpu_command_list_copy_buffer/etc in crgpumetalrenderpass.m).
	crgpumetal___internal_end_active_compute_encoder((crgpu_command_list_metal *)cmd);
	crgpumetal___internal_end_active_blit_encoder((crgpu_command_list_metal *)cmd);
}

// A label inside a pass goes on the render encoder; one outside every pass
// on the command buffer, which takes a debug group only while no encoder is
// open, so an open compute or blit encoder is ended first.
void crgpu_command_list_begin_debug_label(crgpu_command_list cmd, const char *label) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_begin_debug_label", "cmd"))
		return;
	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	// Allocated and released here rather than autoreleased: a caller in
	// plain C may have no autorelease pool.
	NSString *text = [[NSString alloc] initWithUTF8String:label ? label : ""];
	if (!text)
		text = [[NSString alloc] initWithUTF8String:""];
	// An event outside a pass (the compute encoder ends below); inside one
	// no compute pipeline is bound.
	crgpu___bound_compute_break(&cmd_list_metal->_bound);
	if (cmd_list_metal->_active_render_encoder) {
		[cmd_list_metal->_active_render_encoder pushDebugGroup:text];
	} else {
		crgpumetal___internal_end_active_compute_encoder(cmd_list_metal);
		crgpumetal___internal_end_active_blit_encoder(cmd_list_metal);
		[cmd_list_metal->_command_buffer_mtl pushDebugGroup:text];
	}
	[text release];
}

void crgpu_command_list_end_debug_label(crgpu_command_list cmd) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_end_debug_label", "cmd"))
		return;
	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	crgpu___bound_compute_break(&cmd_list_metal->_bound);
	if (cmd_list_metal->_active_render_encoder) {
		[cmd_list_metal->_active_render_encoder popDebugGroup];
	} else {
		crgpumetal___internal_end_active_compute_encoder(cmd_list_metal);
		crgpumetal___internal_end_active_blit_encoder(cmd_list_metal);
		[cmd_list_metal->_command_buffer_mtl popDebugGroup];
	}
}

// Ends and releases _active_compute_encoder if one is active. Shared with
// crgpu_command_list_begin_rendering (crgpumetalrenderpass.m) - see this
// function's declaration in crgpumetal.h.
void crgpumetal___internal_end_active_compute_encoder(crgpu_command_list_metal *cmd_list_metal) {
	if (!cmd_list_metal || !cmd_list_metal->_active_compute_encoder)
		return;
	[cmd_list_metal->_active_compute_encoder endEncoding];
	[cmd_list_metal->_active_compute_encoder release];
	cmd_list_metal->_active_compute_encoder         = nil;
	cmd_list_metal->_encoder_compute_pipeline_state = nil;
	for (uint32_t i = 0; i < CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS; i++)
		cmd_list_metal->_encoder_compute_sets[i] = nil;
	// A new encoder starts with none of the list's compute state.
	cmd_list_metal->_compute_offsets_dirty = true;
	cmd_list_metal->_compute_push_dirty    = true;
}

// Returns the active compute encoder, opening one (ending any active render
// or blit encoder first - Metal disallows two live encoders of different
// kinds on one command buffer at once, see _active_compute_encoder's comment
// in crgpumetal.h) if none exists yet. Called only by a dispatch, through
// crgpumetal___internal_send_compute_state.
static id<MTLComputeCommandEncoder> crgpumetal___internal_ensure_compute_encoder(
    crgpu_command_list_metal *cmd_list_metal) {
	if (cmd_list_metal->_active_compute_encoder)
		return cmd_list_metal->_active_compute_encoder;

	if (cmd_list_metal->_active_render_encoder) {
		[cmd_list_metal->_active_render_encoder endEncoding];
		[cmd_list_metal->_active_render_encoder release];
		cmd_list_metal->_active_render_encoder = nil;
	}
	crgpumetal___internal_end_active_blit_encoder(cmd_list_metal);

	// Made in a pool of its own and retained inside it: the autoreleased
	// reference (which keeps the encoder, and the encoder its command
	// buffer) is gone when this returns, whether or not the caller has a
	// pool that ever drains (crgpumetal___internal_drop_recording).
	@autoreleasepool {
		cmd_list_metal->_active_compute_encoder = [[cmd_list_metal->_command_buffer_mtl computeCommandEncoder] retain];
	}
	return cmd_list_metal->_active_compute_encoder;
}

void crgpu_command_list_set_viewports(
    crgpu_command_list cmd,
    uint32_t first_viewport,
    uint32_t viewport_count,
    const CRGPU_VIEWPORT *viewports) {
	if (!cmd || !viewports || viewport_count == 0)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_viewports", "cmd"))
		return;

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	if (first_viewport + viewport_count > CRGPU_METAL_MAX_VIEWPORTS)
		return;

	// -setViewports:count: always sets from slot 0 with no first_viewport-
	// style offset, unlike vkCmdSetViewport - patch the persistent array in
	// the requested sub-range and resend everything set so far.
	for (uint32_t i = 0; i < viewport_count; i++) {
		cmd_list_metal->_viewports[first_viewport + i] = viewports[i];
	}
	uint32_t new_high_water = first_viewport + viewport_count;
	if (new_high_water > cmd_list_metal->_viewport_count)
		cmd_list_metal->_viewport_count = new_high_water;

	if (!cmd_list_metal->_active_render_encoder)
		return;

	MTLViewport mtl_viewports[CRGPU_METAL_MAX_VIEWPORTS];
	for (uint32_t i = 0; i < cmd_list_metal->_viewport_count; i++) {
		const CRGPU_VIEWPORT *v = &cmd_list_metal->_viewports[i];
		mtl_viewports[i] = (MTLViewport){
		    .originX = v->x,
		    .originY = v->y,
		    .width   = v->width,
		    .height  = v->height,
		    .znear   = v->minDepth,
		    .zfar    = v->maxDepth,
		};
	}
	const uint32_t count = cmd_list_metal->_viewport_count;
	if (count == cmd_list_metal->_encoder_viewport_count &&
	    memcmp(mtl_viewports, cmd_list_metal->_encoder_viewports, sizeof(MTLViewport) * count) == 0)
		return;
	[cmd_list_metal->_active_render_encoder setViewports:mtl_viewports count:count];
	memcpy(cmd_list_metal->_encoder_viewports, mtl_viewports, sizeof(MTLViewport) * count);
	cmd_list_metal->_encoder_viewport_count = count;
}

void crgpu_command_list_set_scissor_rects(
    crgpu_command_list cmd,
    uint32_t first_scissor_rect,
    uint32_t scissor_rect_count,
    const CRGPU_SCISSOR_RECT *scissor_rects) {
	if (!cmd || !scissor_rects || scissor_rect_count == 0)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_scissor_rects", "cmd"))
		return;

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	if (first_scissor_rect + scissor_rect_count > CRGPU_METAL_MAX_VIEWPORTS)
		return;

	// Same reasoning as crgpu_command_list_set_viewports above -
	// -setScissorRects:count: has no offset either.
	for (uint32_t i = 0; i < scissor_rect_count; i++) {
		cmd_list_metal->_scissor_rects[first_scissor_rect + i] = scissor_rects[i];
	}
	uint32_t new_high_water = first_scissor_rect + scissor_rect_count;
	if (new_high_water > cmd_list_metal->_scissor_rect_count)
		cmd_list_metal->_scissor_rect_count = new_high_water;

	if (!cmd_list_metal->_active_render_encoder)
		return;

	MTLScissorRect mtl_rects[CRGPU_METAL_MAX_VIEWPORTS];
	for (uint32_t i = 0; i < cmd_list_metal->_scissor_rect_count; i++) {
		const CRGPU_SCISSOR_RECT *r = &cmd_list_metal->_scissor_rects[i];
		mtl_rects[i] = (MTLScissorRect){
		    .x      = (NSUInteger)r->x,
		    .y      = (NSUInteger)r->y,
		    .width  = (NSUInteger)r->width,
		    .height = (NSUInteger)r->height,
		};
	}
	const uint32_t count = cmd_list_metal->_scissor_rect_count;
	if (count == cmd_list_metal->_encoder_scissor_rect_count &&
	    memcmp(mtl_rects, cmd_list_metal->_encoder_scissor_rects, sizeof(MTLScissorRect) * count) == 0)
		return;
	[cmd_list_metal->_active_render_encoder setScissorRects:mtl_rects count:count];
	memcpy(cmd_list_metal->_encoder_scissor_rects, mtl_rects, sizeof(MTLScissorRect) * count);
	cmd_list_metal->_encoder_scissor_rect_count = count;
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

	// Kept on the list, in or out of a pass, and sent by the draws
	// (crgpumetal___internal_send_vertex_buffers). The size has no Metal
	// argument: Carrottus checks it, and the pipeline's stride is the
	// shader's. The checks keep every slot below CRGPU_MAX_VERTEX_BINDINGS.
	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	for (uint32_t i = 0; i < binding_count; i++) {
		const uint32_t slot                   = start_slot + i;
		cmd_list_metal->_vertex_buffers[slot] = ((crgpu_buffer_metal *)bindings[i].buffer)->_buffer_mtl;
		cmd_list_metal->_vertex_offsets[slot] = (NSUInteger)bindings[i].offset;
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

	// Metal has no bind-ahead-of-time index buffer state the way Vulkan's
	// vkCmdBindIndexBuffer/D3D12's IASetIndexBuffer do - the index buffer,
	// its offset, and its element type are all passed directly as arguments
	// to -drawIndexedPrimitives:... itself (see crgpu_command_list_draw_indexed/
	// _instanced below). This just remembers them for that call to use.
	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	cmd_list_metal->_bound_index_buffer = (crgpu_buffer_metal *)buffer;
	cmd_list_metal->_bound_index_offset = (NSUInteger)offset;
	cmd_list_metal->_bound_index_type   = format == CRGPU_FORMAT_R16_UINT ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32;
	crgpu___bound_index(&cmd_list_metal->_bound);
}

// CRGPU_PRIMITIVE_TOPOLOGY_PATCH_LIST has no MTLPrimitiveType: Metal has no
// primitive type for tessellation patches at all - post-tessellation
// drawing goes through -drawPatches:.../-drawIndexedPatches:..., an
// entirely different call this backend doesn't implement yet. Falls back to
// Triangle rather than silently misinterpreting patch data as points.
static MTLPrimitiveType crgpumetal___internal_primitive_type(CRGPU_PRIMITIVE_TOPOLOGY topology) {
	switch (topology) {
	case CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST:  return MTLPrimitiveTypeTriangle;
	case CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP: return MTLPrimitiveTypeTriangleStrip;
	case CRGPU_PRIMITIVE_TOPOLOGY_LINE_LIST:      return MTLPrimitiveTypeLine;
	case CRGPU_PRIMITIVE_TOPOLOGY_LINE_STRIP:     return MTLPrimitiveTypeLineStrip;
	case CRGPU_PRIMITIVE_TOPOLOGY_POINT_LIST:     return MTLPrimitiveTypePoint;
	default:                                        return MTLPrimitiveTypeTriangle;
	}
}

// The push constant block, to the stages crgpu_command_list_push_graphics_constants has
// written for since the last draw: what Vulkan's and D3D12's command
// state hold until a draw reads it. Sent at the draw, not at the push, so a
// render encoder never carries bytes no draw of it used (Metal's
// validation, with warnings fatal, stops at such an encoder's end); and a
// block pushed before the encoder opened reaches its first draw, as it
// would on Vulkan. Called by every draw after its encoder check.
static void crgpumetal___internal_send_push_constants(crgpu_command_list_metal *cmd_list_metal) {
	uint32_t stages = cmd_list_metal->_push_constants_pending_stages;
	if (!stages)
		return;
	cmd_list_metal->_push_constants_pending_stages = 0;
	// Only to the stages whose function in the bound pipeline reads them
	// (its reflection, crgpu_shader_pipeline_metal::_non_fragment_set_mask).
	const crgpu_shader_pipeline_metal *pipeline = (const crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;
	if (pipeline) {
		if (!(pipeline->_non_fragment_set_mask & CRGPU_METAL_PUSH_CONSTANTS_MASK_BIT))
			stages &= ~(uint32_t)(CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_MESH);
		if (!(pipeline->_object_set_mask & CRGPU_METAL_PUSH_CONSTANTS_MASK_BIT))
			stages &= ~(uint32_t)CRGPU_SHADER_STAGE_TASK;
		if (!(pipeline->_fragment_set_mask & CRGPU_METAL_PUSH_CONSTANTS_MASK_BIT))
			stages &= ~(uint32_t)CRGPU_SHADER_STAGE_FRAGMENT;
	}
	if (stages & CRGPU_SHADER_STAGE_VERTEX) {
		[cmd_list_metal->_active_render_encoder setVertexBytes:cmd_list_metal->_push_constants_scratch
		                                                 length:cmd_list_metal->_push_constants_extent
		                                                atIndex:CRGPU_METAL_PUSH_CONSTANTS_BUFFER_INDEX];
	}
	if (stages & CRGPU_SHADER_STAGE_FRAGMENT) {
		[cmd_list_metal->_active_render_encoder setFragmentBytes:cmd_list_metal->_push_constants_scratch
		                                                   length:cmd_list_metal->_push_constants_extent
		                                                  atIndex:CRGPU_METAL_PUSH_CONSTANTS_BUFFER_INDEX];
	}
#if CRGPU_EXT_MESH_SHADING
	if (stages & CRGPU_SHADER_STAGE_TASK) {
		[cmd_list_metal->_active_render_encoder setObjectBytes:cmd_list_metal->_push_constants_scratch
		                                                 length:cmd_list_metal->_push_constants_extent
		                                                atIndex:CRGPU_METAL_PUSH_CONSTANTS_BUFFER_INDEX];
	}
	if (stages & CRGPU_SHADER_STAGE_MESH) {
		[cmd_list_metal->_active_render_encoder setMeshBytes:cmd_list_metal->_push_constants_scratch
		                                               length:cmd_list_metal->_push_constants_extent
		                                              atIndex:CRGPU_METAL_PUSH_CONSTANTS_BUFFER_INDEX];
	}
#endif
}

// The list's vertex buffer bindings, to the slots the bound pipeline reads
// (its vertex_bindings): what Vulkan's and D3D12's command state hold until
// a draw reads it, as for the push constants above. Sent at the draw, so a
// bind made before the pass, or in an earlier pass, reaches the draw, and a
// render encoder never carries a binding no draw of it used. Each slot is
// set only where it changes (Metal's validation refuses setting a buffer the
// encoder already has at that index, and a caller rebinding the same buffer
// between draws is ordinary). A slot the pipeline reads with nothing bound
// is the caller's undefined draw, and is left unset. Called by every draw of
// a vertex input pipeline after its encoder check.
static void crgpumetal___internal_send_vertex_buffers(crgpu_command_list_metal *cmd_list_metal) {
	const crgpu_shader_pipeline_metal *pipeline = (const crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;
	id<MTLRenderCommandEncoder> encoder         = cmd_list_metal->_active_render_encoder;
	for (uint32_t i = 0; i < pipeline->_desc.vertex_binding_count; i++) {
		const uint32_t slot  = pipeline->_desc.vertex_bindings[i].binding;
		id<MTLBuffer> buffer = cmd_list_metal->_vertex_buffers[slot];
		NSUInteger offset    = cmd_list_metal->_vertex_offsets[slot];
		if (!buffer)
			continue;
		if (buffer == cmd_list_metal->_encoder_vertex_buffers[slot]) {
			if (offset == cmd_list_metal->_encoder_vertex_offsets[slot])
				continue;
			[encoder setVertexBufferOffset:offset atIndex:slot];
		} else {
			[encoder setVertexBuffer:buffer offset:offset atIndex:slot];
		}
		cmd_list_metal->_encoder_vertex_buffers[slot] = buffer;
		cmd_list_metal->_encoder_vertex_offsets[slot] = offset;
	}
}

CR_RESULT crgpu_command_list_draw(
    crgpu_command_list cmd,
    uint32_t vertex_count,
    uint32_t start_vertex_location) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_draw", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	const CR_RESULT checked                  = crgpu___internal_check_draw(
	    cmd_list_metal->_parent_allocator->_desc.type, cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound, false);
	if (checked != CR_SUCCESS)
		return checked;
	if (vertex_count == 0)
		return CR_SUCCESS;
	// What the record guarantees: a pass's encoder and a pipeline bound in it.
	assert(cmd_list_metal->_active_render_encoder && cmd_list_metal->_bound_pipeline);
	crgpumetal___internal_send_push_constants(cmd_list_metal);
	crgpumetal___internal_send_vertex_buffers(cmd_list_metal);
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;

	[cmd_list_metal->_active_render_encoder
	    drawPrimitives:crgpumetal___internal_primitive_type(pipeline_metal->_desc.primitive_topology)
	       vertexStart:start_vertex_location
	       vertexCount:vertex_count];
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

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	const CR_RESULT checked                  = crgpu___internal_check_draw(
	    cmd_list_metal->_parent_allocator->_desc.type, cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound, true);
	if (checked != CR_SUCCESS)
		return checked;
	if (index_count == 0)
		return CR_SUCCESS;
	// What the record guarantees: a pass's encoder and a pipeline bound in it.
	assert(cmd_list_metal->_active_render_encoder && cmd_list_metal->_bound_pipeline);
	crgpumetal___internal_send_push_constants(cmd_list_metal);
	crgpumetal___internal_send_vertex_buffers(cmd_list_metal);
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;
	crgpu_buffer_metal *index_buffer_metal      = cmd_list_metal->_bound_index_buffer;
	assert(index_buffer_metal);

	MTLIndexType index_type  = cmd_list_metal->_bound_index_type;
	NSUInteger index_size    = (index_type == MTLIndexTypeUInt32) ? 4 : 2;
	NSUInteger buffer_offset = cmd_list_metal->_bound_index_offset +
	                           (NSUInteger)start_index_location * index_size;

	[cmd_list_metal->_active_render_encoder
	    drawIndexedPrimitives:crgpumetal___internal_primitive_type(pipeline_metal->_desc.primitive_topology)
	               indexCount:index_count
	                indexType:index_type
	              indexBuffer:index_buffer_metal->_buffer_mtl
	        indexBufferOffset:buffer_offset
	            instanceCount:1
	               baseVertex:base_vertex_location
	             baseInstance:0];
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

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	const CR_RESULT checked                  = crgpu___internal_check_draw(
	    cmd_list_metal->_parent_allocator->_desc.type, cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound, false);
	if (checked != CR_SUCCESS)
		return checked;
	if (vertex_count_per_instance == 0 || instance_count == 0)
		return CR_SUCCESS;
	// What the record guarantees: a pass's encoder and a pipeline bound in it.
	assert(cmd_list_metal->_active_render_encoder && cmd_list_metal->_bound_pipeline);
	crgpumetal___internal_send_push_constants(cmd_list_metal);
	crgpumetal___internal_send_vertex_buffers(cmd_list_metal);
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;

	[cmd_list_metal->_active_render_encoder
	    drawPrimitives:crgpumetal___internal_primitive_type(pipeline_metal->_desc.primitive_topology)
	       vertexStart:start_vertex_location
	       vertexCount:vertex_count_per_instance
	     instanceCount:instance_count
	      baseInstance:start_instance_location];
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

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	const CR_RESULT checked                  = crgpu___internal_check_draw(
	    cmd_list_metal->_parent_allocator->_desc.type, cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound, true);
	if (checked != CR_SUCCESS)
		return checked;
	if (index_count_per_instance == 0 || instance_count == 0)
		return CR_SUCCESS;
	// What the record guarantees: a pass's encoder and a pipeline bound in it.
	assert(cmd_list_metal->_active_render_encoder && cmd_list_metal->_bound_pipeline);
	crgpumetal___internal_send_push_constants(cmd_list_metal);
	crgpumetal___internal_send_vertex_buffers(cmd_list_metal);
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;
	crgpu_buffer_metal *index_buffer_metal      = cmd_list_metal->_bound_index_buffer;
	assert(index_buffer_metal);

	MTLIndexType index_type  = cmd_list_metal->_bound_index_type;
	NSUInteger index_size    = (index_type == MTLIndexTypeUInt32) ? 4 : 2;
	NSUInteger buffer_offset = cmd_list_metal->_bound_index_offset +
	                           (NSUInteger)start_index_location * index_size;

	[cmd_list_metal->_active_render_encoder
	    drawIndexedPrimitives:crgpumetal___internal_primitive_type(pipeline_metal->_desc.primitive_topology)
	               indexCount:index_count_per_instance
	                indexType:index_type
	              indexBuffer:index_buffer_metal->_buffer_mtl
	        indexBufferOffset:buffer_offset
	            instanceCount:instance_count
	               baseVertex:base_vertex_location
	             baseInstance:start_instance_location];
	return CR_SUCCESS;
}

static MTLCullMode crgpumetal___internal_cull_mode(CRGPU_CULL_MODE mode) {
	switch (mode) {
	case CRGPU_CULL_MODE_FRONT: return MTLCullModeFront;
	case CRGPU_CULL_MODE_BACK:  return MTLCullModeBack;
	default:                      return MTLCullModeNone;
	}
}

#if CRGPU_EXT_DEPTH_BOUNDS_TEST
// Sets the render encoder's depth bounds to [min, max] where they differ
// from what it has, on a device created with the test.
static void crgpumetal___internal_set_encoder_depth_bounds(crgpu_command_list_metal *cmd_list_metal, float min_bound, float max_bound) {
	if ((cmd_list_metal->_parent_allocator->_parent_device->_features & CRGPU_FEATURE_DEPTH_BOUNDS_TEST) == 0)
		return;
	if (cmd_list_metal->_encoder_depth_bounds[0] == min_bound && cmd_list_metal->_encoder_depth_bounds[1] == max_bound)
		return;
	if (@available(macOS 26.0, iOS 26.0, *)) {
		[cmd_list_metal->_active_render_encoder setDepthTestMinBound:min_bound maxBound:max_bound];
		cmd_list_metal->_encoder_depth_bounds[0] = min_bound;
		cmd_list_metal->_encoder_depth_bounds[1] = max_bound;
	}
}
#endif

void crgpu_command_list_bind_graphics_pipeline(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline) {
	if (!cmd || !pipeline)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_bind_graphics_pipeline", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_bind_graphics_pipeline", "pipeline"))
		return;

	crgpu_command_list_metal *cmd_list_metal    = (crgpu_command_list_metal *)cmd;
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)pipeline;
	// Inside a pass only, on every backend (crgpu.h): Metal has no bundles,
	// and outside a pass no encoder would ever take it (the next pass's
	// encoder starts with none).
	if (!crgpu___bound_graphics_bind_records(cmd_list_metal->_parent_allocator->_desc.type, cmd_list_metal->_active_render_encoder != nil))
		return;
	cmd_list_metal->_bound_pipeline = (struct crgpu_graphics_pipeline_t *)pipeline_metal;
	crgpu___bound_graphics(&cmd_list_metal->_bound, pipeline_metal->_is_mesh_pipeline);

	if (cmd_list_metal->_active_render_encoder) {
		// Each state is set only if the encoder doesn't have it already;
		// see _encoder_depth_stencil_state_mtl.
		if (cmd_list_metal->_encoder_pipeline_state_mtl != pipeline_metal->_render_pipeline_state_mtl) {
			[cmd_list_metal->_active_render_encoder setRenderPipelineState:pipeline_metal->_render_pipeline_state_mtl];
			cmd_list_metal->_encoder_pipeline_state_mtl = pipeline_metal->_render_pipeline_state_mtl;
		}
		// Vulkan/D3D12 bake depth/stencil test config into the same
		// monolithic pipeline object as everything else; Metal keeps it as
		// a wholly separate native object (see crgpu_graphics_pipeline_create
		// in crgpumetalshader.m), bound alongside the render pipeline
		// state rather than as part of binding it.
		if (cmd_list_metal->_encoder_depth_stencil_state_mtl != pipeline_metal->_depth_stencil_state_mtl) {
			[cmd_list_metal->_active_render_encoder setDepthStencilState:pipeline_metal->_depth_stencil_state_mtl];
			cmd_list_metal->_encoder_depth_stencil_state_mtl = pipeline_metal->_depth_stencil_state_mtl;
		}
		// Likewise the rasterizer state Vulkan/D3D12 bake into the pipeline
		// (crgpu_graphics_pipeline_desc::cull_mode, front_face_ccw,
		// wireframe): Metal has it on the encoder, and an encoder starts
		// with no culling, clockwise fronts and filled triangles whatever
		// the pipeline was created with. So it is set with every bind.
		// Each only when it differs from what the encoder has.
		MTLCullMode cull_mode   = crgpumetal___internal_cull_mode(pipeline_metal->_desc.cull_mode);
		MTLWinding winding      = pipeline_metal->_desc.front_face_ccw ? MTLWindingCounterClockwise : MTLWindingClockwise;
		MTLTriangleFillMode fill = pipeline_metal->_desc.wireframe ? MTLTriangleFillModeLines : MTLTriangleFillModeFill;
		bool known              = cmd_list_metal->_encoder_rasterizer_set;
		if (!known || cmd_list_metal->_encoder_cull_mode != cull_mode)
			[cmd_list_metal->_active_render_encoder setCullMode:cull_mode];
		if (!known || cmd_list_metal->_encoder_winding != winding)
			[cmd_list_metal->_active_render_encoder setFrontFacingWinding:winding];
		if (!known || cmd_list_metal->_encoder_fill_mode != fill)
			[cmd_list_metal->_active_render_encoder setTriangleFillMode:fill];
		// The depth bias too, so a pipeline without one doesn't keep the
		// last pipeline's.
		float depth_bias[3] = {(float)pipeline_metal->_desc.depth_bias_constant, pipeline_metal->_desc.depth_bias_slope,
		                       pipeline_metal->_desc.depth_bias_clamp};
		if (!known || memcmp(cmd_list_metal->_encoder_depth_bias, depth_bias, sizeof(depth_bias)) != 0)
			[cmd_list_metal->_active_render_encoder setDepthBias:depth_bias[0] slopeScale:depth_bias[1] clamp:depth_bias[2]];
		cmd_list_metal->_encoder_rasterizer_set = true;
#if CRGPU_EXT_DEPTH_BOUNDS_TEST
		// No pipeline switch for the depth bounds test on Metal: a pipeline
		// without it gets the whole range, so the last one's bounds don't
		// clip its draws. One with it gets its range from
		// crgpu_command_list_set_depth_bounds after this bind (crgpu.h).
		if (!pipeline_metal->_desc.depth_bounds_test_enable)
			crgpumetal___internal_set_encoder_depth_bounds(cmd_list_metal, 0.0f, 1.0f);
#endif
		cmd_list_metal->_encoder_cull_mode      = cull_mode;
		cmd_list_metal->_encoder_winding        = winding;
		cmd_list_metal->_encoder_fill_mode      = fill;
		memcpy(cmd_list_metal->_encoder_depth_bias, depth_bias, sizeof(depth_bias));
	}
}

void crgpu_command_list_bind_compute_pipeline(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline) {
	if (!cmd || !pipeline)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_bind_compute_pipeline", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_bind_compute_pipeline", "pipeline"))
		return;

	crgpu_command_list_metal *cmd_list_metal      = (crgpu_command_list_metal *)cmd;
	crgpu_compute_pipeline_metal *pipeline_metal  = (crgpu_compute_pipeline_metal *)pipeline;
	// Outside a pass only, on every backend (crgpu.h): opening a compute
	// encoder here would end the pass.
	if (cmd_list_metal->_active_render_encoder)
		return;
	// Kept, and set on the compute encoder by the next dispatch
	// (crgpumetal___internal_send_compute_state).
	cmd_list_metal->_bound_compute_pipeline = (struct crgpu_compute_pipeline_t *)pipeline_metal;
	crgpu___bound_compute(&cmd_list_metal->_bound);
}

// What a dispatch reads, to the compute encoder it opens or finds: the
// bound pipeline's state, the sets its layout names and their dynamic
// offsets (crgpumetal___send_compute_sets), and the push constant block,
// each only where the encoder hasn't it already (Metal's validation refuses
// setting the same state or buffer again). What Vulkan's and D3D12's
// command state hold until a dispatch reads it, as the draws' push
// constants and vertex buffers are; sent here so a compute encoder is
// opened only for work. Called by every dispatch after its checks, with a
// compute pipeline bound and no render encoder open.
static id<MTLComputeCommandEncoder> crgpumetal___internal_send_compute_state(crgpu_command_list_metal *cmd_list_metal) {
	const crgpu_compute_pipeline_metal *pipeline_metal = (const crgpu_compute_pipeline_metal *)cmd_list_metal->_bound_compute_pipeline;
	id<MTLComputeCommandEncoder> encoder               = crgpumetal___internal_ensure_compute_encoder(cmd_list_metal);
	if (cmd_list_metal->_encoder_compute_pipeline_state != pipeline_metal->_compute_pipeline_state_mtl) {
		[encoder setComputePipelineState:pipeline_metal->_compute_pipeline_state_mtl];
		cmd_list_metal->_encoder_compute_pipeline_state = pipeline_metal->_compute_pipeline_state_mtl;
	}
	crgpumetal___send_compute_sets(cmd_list_metal, cmd_list_metal->_bound_compute_pipeline);
	// The compute shader's push constant block is cross-compiled to the same
	// fixed buffer index as a graphics stage's (crgpumetalshader.m); only to
	// a pipeline that has one.
	if (cmd_list_metal->_compute_push_dirty && cmd_list_metal->_compute_push_constants_extent && pipeline_metal->_desc.push_constant_range_count) {
		[encoder setBytes:cmd_list_metal->_compute_push_constants_scratch
		           length:cmd_list_metal->_compute_push_constants_extent
		          atIndex:CRGPU_METAL_PUSH_CONSTANTS_BUFFER_INDEX];
		cmd_list_metal->_compute_push_dirty = false;
	}
	return encoder;
}

CR_RESULT crgpu_command_list_dispatch(
    crgpu_command_list cmd,
    uint32_t group_count_x,
    uint32_t group_count_y,
    uint32_t group_count_z) {
	if (!cmd)
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;
	if (CR_STALE(cmd, "crgpu_command_list_dispatch", "cmd"))
		return CR_RESULT_GPU_INVALID_COMMAND_LIST;

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	const CR_RESULT checked                  = crgpu___internal_check_dispatch(cmd_list_metal->_parent_allocator->_desc.type,
	                                                                           cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound,
	                                                                           group_count_x, group_count_y, group_count_z);
	if (checked != CR_SUCCESS)
		return checked;
	if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0)
		return CR_SUCCESS;
	// What the record guarantees: a compute pipeline bound, no pass open.
	crgpu_compute_pipeline_metal *pipeline_metal =
	    (crgpu_compute_pipeline_metal *)cmd_list_metal->_bound_compute_pipeline;
	assert(!cmd_list_metal->_active_render_encoder && pipeline_metal);
	id<MTLComputeCommandEncoder> encoder = crgpumetal___internal_send_compute_state(cmd_list_metal);

	// See crgpu_shader_module_metal::_local_size_x/y/z in crgpumetal.h -
	// Metal has no way to read this back out of the bound pipeline the way
	// vkCmdDispatch/Dispatch do, so it travels with the pipeline instead: the
	// module's workgroup_size, which module creation refuses as 0.
	MTLSize threads_per_threadgroup =
	    MTLSizeMake(pipeline_metal->_local_size_x, pipeline_metal->_local_size_y, pipeline_metal->_local_size_z);
	MTLSize threadgroups_per_grid = MTLSizeMake(group_count_x, group_count_y, group_count_z);

	[encoder dispatchThreadgroups:threadgroups_per_grid threadsPerThreadgroup:threads_per_threadgroup];
	return CR_SUCCESS;
}

// MTLDispatchThreadgroupsIndirectArguments is the 12 bytes the call reads.
static_assert(sizeof(MTLDispatchThreadgroupsIndirectArguments) == sizeof(crgpu_dispatch_indirect_args),
              "crgpu_dispatch_indirect_args is MTLDispatchThreadgroupsIndirectArguments");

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
	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	crgpu_buffer_metal *buffer_metal         = (crgpu_buffer_metal *)buffer;
	const CR_RESULT checked                  = crgpu___internal_check_dispatch_indirect(cmd_list_metal->_parent_allocator->_desc.type,
	                                                                                    cmd_list_metal->_active_render_encoder != nil,
	                                                                                    &cmd_list_metal->_bound, &buffer_metal->_desc, offset);
	if (checked != CR_SUCCESS)
		return checked;

	// What the record guarantees (crgpu_command_list_dispatch()'s rule,
	// checked): a compute pipeline bound, no pass open.
	crgpu_compute_pipeline_metal *pipeline_metal =
	    (crgpu_compute_pipeline_metal *)cmd_list_metal->_bound_compute_pipeline;
	assert(!cmd_list_metal->_active_render_encoder && pipeline_metal);
	id<MTLComputeCommandEncoder> encoder = crgpumetal___internal_send_compute_state(cmd_list_metal);
	// Metal takes the threadgroup's size at the call: the module's
	// workgroup_size, which module creation refuses as 0.
	const MTLSize threads_per_threadgroup =
	    MTLSizeMake(pipeline_metal->_local_size_x, pipeline_metal->_local_size_y, pipeline_metal->_local_size_z);
	[encoder dispatchThreadgroupsWithIndirectBuffer:buffer_metal->_buffer_mtl indirectBufferOffset:offset threadsPerThreadgroup:threads_per_threadgroup];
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

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	if (!(cmd_list_metal->_parent_allocator->_parent_device->_features & CRGPU_FEATURE_MESH_SHADING))
		return CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED;
	const CR_RESULT checked = crgpu___internal_check_dispatch_mesh(cmd_list_metal->_parent_allocator->_desc.type,
	                                                               cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound,
	                                                               group_count_x, group_count_y, group_count_z);
	if (checked != CR_SUCCESS)
		return checked;
	if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0)
		return CR_SUCCESS;
	// What the record guarantees: a pass's encoder and a mesh pipeline.
	crgpu_shader_pipeline_metal *pipeline_metal =
	    (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;
	assert(cmd_list_metal->_active_render_encoder && pipeline_metal && pipeline_metal->_is_mesh_pipeline);
	crgpumetal___internal_send_push_constants(cmd_list_metal);

	// See crgpu_shader_pipeline_metal::_mesh_local_size_x/y/z in
	// crgpumetal.h - same "no equivalent of reading this out of the bound
	// pipeline at dispatch time" reasoning as crgpu_command_list_dispatch
	// above: the mesh module's workgroup_size, which module creation
	// refuses as 0.
	MTLSize threads_per_mesh_threadgroup = MTLSizeMake(
	    pipeline_metal->_mesh_local_size_x, pipeline_metal->_mesh_local_size_y, pipeline_metal->_mesh_local_size_z);
	MTLSize threadgroups_per_grid = MTLSizeMake(group_count_x, group_count_y, group_count_z);

	// With a task stage (card S93) the grid counts object threadgroups of
	// the task module's workgroup size; without one Metal ignores
	// threadsPerObjectThreadgroup, which is then {1,1,1}.
	const bool has_object                 = pipeline_metal->_object_local_size_x != 0;
	MTLSize threads_per_object_threadgroup = has_object ? MTLSizeMake(pipeline_metal->_object_local_size_x, pipeline_metal->_object_local_size_y,
	                                                                  pipeline_metal->_object_local_size_z)
	                                                    : MTLSizeMake(1, 1, 1);
	[cmd_list_metal->_active_render_encoder drawMeshThreadgroups:threadgroups_per_grid
	                                   threadsPerObjectThreadgroup:threads_per_object_threadgroup
	                                     threadsPerMeshThreadgroup:threads_per_mesh_threadgroup];
	return CR_SUCCESS;
}
#endif // CRGPU_EXT_MESH_SHADING

// One reference for both faces (card A5), on the render encoder; outside
// a pass there is none, and nothing is recorded.
void crgpu_command_list_set_stencil_reference(crgpu_command_list cmd, uint8_t reference) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_stencil_reference", "cmd"))
		return;
	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	if (!cmd_list_metal->_active_render_encoder)
		return;
	if (reference == cmd_list_metal->_encoder_stencil_reference)
		return;
	[cmd_list_metal->_active_render_encoder setStencilReferenceValue:reference];
	cmd_list_metal->_encoder_stencil_reference = reference;
}

#if CRGPU_EXT_DEPTH_BOUNDS_TEST
void crgpu_command_list_set_depth_bounds(
    crgpu_command_list cmd,
    float min_depth_bounds,
    float max_depth_bounds) {
	if (!cmd)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_set_depth_bounds", "cmd"))
		return;

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	if (!cmd_list_metal->_active_render_encoder)
		return;

	// Without the feature, setDepthTestMinBound:maxBound: may be invalid on
	// this GPU (MTLGPUFamilyApple10 only).
	const bool enabled = (cmd_list_metal->_parent_allocator->_parent_device->_features & CRGPU_FEATURE_DEPTH_BOUNDS_TEST) != 0;
	assert(enabled && "crgpu_command_list_set_depth_bounds: the device was created without CRGPU_FEATURE_DEPTH_BOUNDS_TEST");
	if (!enabled)
		return;

	// A pipeline created without the test isn't tested (crgpu.h).
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;
	if (!pipeline_metal || !pipeline_metal->_desc.depth_bounds_test_enable)
		return;
	crgpumetal___internal_set_encoder_depth_bounds(cmd_list_metal, min_depth_bounds, max_depth_bounds);
}
#endif // CRGPU_EXT_DEPTH_BOUNDS_TEST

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

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	crgpu_buffer_metal *buffer_metal         = (crgpu_buffer_metal *)buffer;
	const CR_RESULT checked                  = crgpu___internal_check_draw_indirect(
	    cmd_list_metal->_parent_allocator->_desc.type, cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound, false,
	    &buffer_metal->_desc, offset, draw_count, stride, (uint32_t)sizeof(crgpu_draw_indirect_args),
	    crgpumetal___max_draw_indirect_count(cmd_list_metal->_parent_allocator->_parent_device));
	if (checked != CR_SUCCESS)
		return checked;
	if (draw_count == 0)
		return CR_SUCCESS;
	// What the record guarantees: a pass's encoder and a pipeline bound in it.
	assert(cmd_list_metal->_active_render_encoder && cmd_list_metal->_bound_pipeline);
	crgpumetal___internal_send_push_constants(cmd_list_metal);
	crgpumetal___internal_send_vertex_buffers(cmd_list_metal);
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;

	MTLPrimitiveType primitive_type =
	    crgpumetal___internal_primitive_type(pipeline_metal->_desc.primitive_topology);

	// -drawPrimitives:indirectBuffer:indirectBufferOffset: issues exactly one
	// draw per call, reading its args from one offset in the buffer - unlike
	// vkCmdDrawIndirect/ExecuteIndirect, Metal has no native "draw_count
	// consecutive structs, one call" primitive, so this loops internally.
	// Purely a mechanical backend difference; the public call signature is
	// identical across all three backends.
	for (uint32_t i = 0; i < draw_count; i++) {
		[cmd_list_metal->_active_render_encoder
		    drawPrimitives:primitive_type
		    indirectBuffer:buffer_metal->_buffer_mtl
		    indirectBufferOffset:offset + (uint64_t)i * stride];
	}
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

	crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)cmd;
	crgpu_buffer_metal *buffer_metal         = (crgpu_buffer_metal *)buffer;
	const CR_RESULT checked                  = crgpu___internal_check_draw_indirect(
	    cmd_list_metal->_parent_allocator->_desc.type, cmd_list_metal->_active_render_encoder != nil, &cmd_list_metal->_bound, true,
	    &buffer_metal->_desc, offset, draw_count, stride, (uint32_t)sizeof(crgpu_draw_indexed_indirect_args),
	    crgpumetal___max_draw_indirect_count(cmd_list_metal->_parent_allocator->_parent_device));
	if (checked != CR_SUCCESS)
		return checked;
	if (draw_count == 0)
		return CR_SUCCESS;
	// What the record guarantees: a pass's encoder and a pipeline bound in it.
	assert(cmd_list_metal->_active_render_encoder && cmd_list_metal->_bound_pipeline);
	crgpumetal___internal_send_push_constants(cmd_list_metal);
	crgpumetal___internal_send_vertex_buffers(cmd_list_metal);
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)cmd_list_metal->_bound_pipeline;
	crgpu_buffer_metal *index_buffer_metal      = cmd_list_metal->_bound_index_buffer;
	assert(index_buffer_metal);
	MTLIndexType index_type = cmd_list_metal->_bound_index_type;

	MTLPrimitiveType primitive_type =
	    crgpumetal___internal_primitive_type(pipeline_metal->_desc.primitive_topology);

	for (uint32_t i = 0; i < draw_count; i++) {
		[cmd_list_metal->_active_render_encoder
		    drawIndexedPrimitives:primitive_type
		               indexType:index_type
		             indexBuffer:index_buffer_metal->_buffer_mtl
		       indexBufferOffset:cmd_list_metal->_bound_index_offset
		          indirectBuffer:buffer_metal->_buffer_mtl
		    indirectBufferOffset:offset + (uint64_t)i * stride];
	}
	return CR_SUCCESS;
}

void crgpu_command_list_push_graphics_constants(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t offset,
    uint32_t size,
    const void *data) {
	if (!cmd || !pipeline || !data || size == 0)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_push_graphics_constants", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_push_graphics_constants", "pipeline"))
		return;
	if (offset + size > CRGPU_METAL_PUSH_CONSTANTS_SIZE)
		return;

	crgpu_command_list_metal *cmd_list_metal    = (crgpu_command_list_metal *)cmd;
	crgpu_shader_pipeline_metal *pipeline_metal = (crgpu_shader_pipeline_metal *)pipeline;

	// Metal has no persistent push-constant-block state to patch a
	// sub-range of - see CRGPU_METAL_PUSH_CONSTANTS_SIZE - so this always
	// writes into the command list's own scratch copy of the whole block,
	// which the next draw sends.
	memcpy(cmd_list_metal->_push_constants_scratch + offset, data, size);
	uint32_t new_extent = offset + size;
	if (new_extent > cmd_list_metal->_push_constants_extent)
		cmd_list_metal->_push_constants_extent = new_extent;

	// Metal has no per-call stage selection the way Vulkan's stage_flags
	// does - -setVertexBytes:/-setFragmentBytes: are separate calls - so
	// collect which stages any range overlapping [offset, offset+size)
	// actually declares (same overlap test the Vulkan backend uses); the
	// next draw sends the block to each of those.
	uint32_t range_count = pipeline_metal->_desc.push_constant_range_count;
	for (uint32_t i = 0; i < range_count; i++) {
		const crgpu_push_constant_range_desc *r = &pipeline_metal->_desc.push_constant_ranges[i];
		if (r->offset < offset + size && r->offset + r->size > offset)
			cmd_list_metal->_push_constants_pending_stages |=
			    r->stage_flags & (CRGPU_SHADER_STAGE_VERTEX | CRGPU_SHADER_STAGE_FRAGMENT | CRGPU_SHADER_STAGE_MESH | CRGPU_SHADER_STAGE_TASK);
	}
}

void crgpu_command_list_push_compute_constants(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t offset,
    uint32_t size,
    const void *data) {
	if (!cmd || !pipeline || !data || size == 0)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_push_compute_constants", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_push_compute_constants", "pipeline"))
		return;

	crgpu_command_list_metal *cmd_list_metal     = (crgpu_command_list_metal *)cmd;
	crgpu_compute_pipeline_metal *pipeline_metal = (crgpu_compute_pipeline_metal *)pipeline;
	if (!pipeline_metal->_desc.push_constant_range_count)
		return;
	if (offset + size > CRGPU_METAL_PUSH_CONSTANTS_SIZE)
		return;

	// As crgpu_command_list_push_graphics_constants: a sub-range can't be patched in place,
	// so the write goes into the command list's scratch copy of the compute
	// block and the whole of it is sent again.
	memcpy(cmd_list_metal->_compute_push_constants_scratch + offset, data, size);
	uint32_t new_extent = offset + size;
	if (new_extent > cmd_list_metal->_compute_push_constants_extent)
		cmd_list_metal->_compute_push_constants_extent = new_extent;

	// Sent by the next dispatch (crgpumetal___internal_send_compute_state).
	cmd_list_metal->_compute_push_dirty = true;
}

CR_RESULT crgpu_command_queue_submit(
    crgpu_command_queue queue,
    const crgpu_submit_desc *desc) {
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
	crgpu_device_metal *device = ((crgpu_command_queue_metal *)queue)->_parent_device;
	if (atomic_load(&device->_lost))
		return CR_RESULT_GPU_DEVICE_LOST;
	crgpu_command_queue_metal *queue_metal = (crgpu_command_queue_metal *)queue;

	// With a swap chain, its in-flight fence is signaled too, counting its
	// own submissions, the value kept in its current frame slot for acquire
	// to wait on; nextDrawable waits for an image itself, and present is
	// ordered by the queue.
	crgpu_swap_chain_metal *swap_chain_metal = (crgpu_swap_chain_metal *)desc->swap_chain;
	crgpu_fence_metal *in_flight             = swap_chain_metal ? swap_chain_metal->_in_flight_fence : NULL;

	// There is no single batch submit call spanning multiple command buffers
	// on Metal. The fence waits (card S11 f) go in a command buffer of their
	// own, holding nothing else, committed ahead of the lists' on the same
	// queue: a list's buffer holds its commands from the moment they were
	// recorded, and encodeWaitForEvent:value: holds back only what is
	// encoded after it. The signals go on the last list's buffer: they fire
	// only once every buffer in the batch has run, since a queue executes
	// committed buffers in commit order, to match Vulkan/D3D12's
	// single-submit semantics. Whether Metal holds a queue's later buffers
	// behind a waiting one is confirmed by crgpu_objects_test's fence waits
	// on the Mac (the draft's fallback: each list's buffer waits at its
	// start).
	//
	// The batch's commits are one use of the queue (crgpu.h).
	crgpumetal___queue_enter(queue_metal);
	if (desc->wait_fence_count) {
		// The buffer is autoreleased: a pool of its own frees it here.
		@autoreleasepool {
			id<MTLCommandBuffer> waits = [queue_metal->_command_queue_mtl commandBuffer];
			for (uint32_t w = 0; w < desc->wait_fence_count; w++) {
				const crgpu_fence_metal *fence = (const crgpu_fence_metal *)desc->wait_fences[w];
				[waits encodeWaitForEvent:fence->_shared_event_mtl value:desc->wait_fence_values[w]];
			}
			crgpumetal___internal_watch_commit(device, waits);
			[waits commit];
		}
	}
	for (uint32_t i = 0; i < desc->cmd_list_count; i++) {
		crgpu_command_list_metal *cmd_list_metal = (crgpu_command_list_metal *)desc->cmd_lists[i];
		if (!cmd_list_metal || !cmd_list_metal->_command_buffer_mtl)
			continue;
		id<MTLCommandBuffer> cmd_buffer = cmd_list_metal->_command_buffer_mtl;

		if (i == desc->cmd_list_count - 1) {
			if (in_flight && in_flight->_shared_event_mtl) {
				in_flight->_signal_value += 1;
				[cmd_buffer encodeSignalEvent:in_flight->_shared_event_mtl
				                         value:in_flight->_signal_value];
				// The current frame slot's value, which the acquire reusing
				// the slot waits for (card S95).
				swap_chain_metal->_slot_values[swap_chain_metal->_current_frame] = in_flight->_signal_value;
			}
			if (desc->signal_fence) {
				// The caller's fence, signaled to the caller's value.
				crgpu_fence_metal *fence = (crgpu_fence_metal *)desc->signal_fence;
				[cmd_buffer encodeSignalEvent:fence->_shared_event_mtl value:desc->signal_fence_value];
			}
		}

		crgpumetal___internal_watch_commit(device, cmd_buffer);
		[cmd_buffer commit];
	}
	crgpumetal___queue_leave(queue_metal);

	return CR_SUCCESS;
}

void crgpu_command_queue_wait_idle(crgpu_command_queue queue) {
	if (!queue)
		return;
	if (CR_STALE(queue, "crgpu_command_queue_wait_idle", "queue"))
		return;

	crgpu_command_queue_metal *queue_metal = (crgpu_command_queue_metal *)queue;

	// Metal has no direct wait-idle call on MTLCommandQueue (unlike
	// vkQueueWaitIdle / a fence-wait loop on ID3D12CommandQueue) - commit an
	// empty buffer and block on it. Buffers committed to one queue execute in
	// commit order, so this buffer's completion implies every buffer
	// committed before it on this queue has also completed.
	// The buffer is autoreleased; a pool of its own frees it here, as
	// crgpumetal___internal_acquire_command_buffer's does.
	crgpumetal___queue_enter(queue_metal);
	@autoreleasepool {
		id<MTLCommandBuffer> idle_buffer = [queue_metal->_command_queue_mtl commandBuffer];
		[idle_buffer commit];
		[idle_buffer waitUntilCompleted];
	}
	crgpumetal___queue_leave(queue_metal);
}

#endif // CRGPU_COMPILE_METAL_API
