
#if CRGPU_COMPILE_D3D12_API

#include "../../../crallocator.h"
#include "../../crgpushared.h"
#include "d3dx12.h"
#include "eqstd.hpp"
#include "crgpu.h"
#include "crgpu_d3d12_natives.h"
#include <array>
#include <atomic>
#include <cstdlib>
#include <dxgi1_6.h>
#include <mutex>
#include <new>
#include <wrl/client.h>

#define D3D12_GPU_VIRTUAL_ADDRESS_NULL ((D3D12_GPU_VIRTUAL_ADDRESS)0)
#define D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN ((D3D12_GPU_VIRTUAL_ADDRESS) - 1)


inline D3D12_COMMAND_LIST_TYPE
crgpu_d3d12_get_command_list_type(CRGPU_COMMAND_LIST_TYPE t) {
	switch (t) {
	case CRGPU_COMMAND_LIST_TYPE_DIRECT:
		return D3D12_COMMAND_LIST_TYPE_DIRECT;
	case CRGPU_COMMAND_LIST_TYPE_COPY:
		return D3D12_COMMAND_LIST_TYPE_COPY;
	case CRGPU_COMMAND_LIST_TYPE_COMPUTE:
		return D3D12_COMMAND_LIST_TYPE_COMPUTE;
	case CRGPU_COMMAND_LIST_TYPE_BUNDLE:
		return D3D12_COMMAND_LIST_TYPE_BUNDLE;
	default:
		return D3D12_COMMAND_LIST_TYPE_NONE;
	}
}

// The heap flags of every buffer and image. crgpu.h declares a new
// resource's contents undefined until written, so D3D12 is never asked to
// zero one.
inline D3D12_HEAP_FLAGS crgpu_d3d12_get_heap_flags() {
	return D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
}
inline D3D12_RESOURCE_FLAGS crgpu_d3d12_get_buffer_resource_flags(
    CRGPU_BUFFER_USAGE usage) {
	D3D12_RESOURCE_FLAGS result = D3D12_RESOURCE_FLAG_NONE;
	// CRGPU_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT needs nothing:
	// a build reads its inputs in NON_PIXEL_SHADER_RESOURCE, or an upload
	// heap's GENERIC_READ.
	if (usage & CRGPU_BUFFER_USAGE_STORAGE)
		result |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
	return result;
}
inline D3D12_RESOURCE_FLAGS crgpu_d3d12_get_image_resource_flags(
    CRGPU_IMAGE_USAGE usage) {
	D3D12_RESOURCE_FLAGS result = D3D12_RESOURCE_FLAG_NONE;
	if (usage & CRGPU_IMAGE_USAGE_COLOR_ATTACHMENT)
		result |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
	if (usage & CRGPU_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT)
		result |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
	if (usage & CRGPU_IMAGE_USAGE_STORAGE)
		result |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
	return result;
}
// CRGPU_FORMAT is DXGI_FORMAT's number below 1000. A value from 1000 on is
// one of Carrottus's own (ASTC), which DXGI lacks: DXGI_FORMAT_UNKNOWN, so
// no path hands DXGI a number it may one day mean something else by. The
// creates' feature check refuses every ASTC image before this is reached;
// this is the guard behind it.
inline DXGI_FORMAT crgpu_d3d12_get_dxgi_format(CRGPU_FORMAT fmt) {
	if (fmt >= CRGPU_FORMAT_ASTC_4X4_UNORM)
		return DXGI_FORMAT_UNKNOWN;
	return static_cast<DXGI_FORMAT>(fmt);
}

// The format a shader reads [aspect_mask] of an image of [format] in. A
// depth format is not a shader resource format: each has a readable one in
// its family, and a second for the stencil. Shared by the image views and
// the adapter's format capabilities (card S51).
inline DXGI_FORMAT crgpu_d3d12_srv_format(CRGPU_FORMAT format, uint64_t aspect_mask) {
	const bool stencil = aspect_mask == CRGPU_IMAGE_ASPECT_STENCIL;
	switch (format) {
	case CRGPU_FORMAT_D16_UNORM:
		return DXGI_FORMAT_R16_UNORM;
	case CRGPU_FORMAT_D32_FLOAT:
		return DXGI_FORMAT_R32_FLOAT;
	case CRGPU_FORMAT_D24_UNORM_S8_UINT:
		return stencil ? DXGI_FORMAT_X24_TYPELESS_G8_UINT : DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
	case CRGPU_FORMAT_D32_FLOAT_S8X24_UINT:
		return stencil ? DXGI_FORMAT_X32_TYPELESS_G8X24_UINT : DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
	default:
		return crgpu_d3d12_get_dxgi_format(format);
	}
}

// The heap a buffer of [kind] is created in: what each CRGPU_MEMORY_KIND
// documents in crgpu.h. crgpu_buffer_create has already refused a value
// that is not a kind.
inline D3D12_HEAP_PROPERTIES
crgpu_d3d12_get_heap_properties_from_memory_kind(CRGPU_MEMORY_KIND kind) {
	D3D12_HEAP_PROPERTIES props = {};
	switch (kind) {
	case CRGPU_MEMORY_KIND_UPLOAD:
		props.Type = D3D12_HEAP_TYPE_UPLOAD;
		break;
	case CRGPU_MEMORY_KIND_READBACK:
		props.Type = D3D12_HEAP_TYPE_READBACK;
		break;
	case CRGPU_MEMORY_KIND_DEVICE_MAPPABLE:
		// A custom heap is held to neither the upload heap's rule (always
		// GENERIC_READ, no unordered access) nor the readback heap's (always
		// COPY_DEST). L0 is the only pool a UMA adapter has, and
		// crgpu_buffer_create only gets here on one.
		props.Type                 = D3D12_HEAP_TYPE_CUSTOM;
		props.CPUPageProperty      = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
		props.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
		break;
	default:
		props.Type = D3D12_HEAP_TYPE_DEFAULT;
		break;
	}
	return props;
}
// Every buffer, of every kind, is created in D3D12_BARRIER_LAYOUT_UNDEFINED
// (CreateCommittedResource3, CreatePlacedResource2), the only initial
// layout D3D12 allows a buffer, and moved by enhanced buffer barriers only
// (card S109): an enhanced barrier may not name a buffer a legacy state put
// anywhere but COMMON. Not verified yet (card X64): written on Fedora, not
// compiled.

typedef struct crgpu_instance_t {
	cr_object_head head;
	const char *application_name;
	uint32_t application_version;
	const char *engine_name;
	uint32_t engine_version;
	Microsoft::WRL::ComPtr<IDXGIFactory7> _dxgi_factory;
	// The adapters listed when the instance was made, which never change,
	// freed with it.
	crgpu_adapter *_adapters;
	uint32_t _adapter_count;
#if _DEBUG
	// Its destroyed devices' and surfaces' blocks, freed with it
	// (crstale.h, card X27).
	cr_quarantine _quarantine;
#endif
} crgpu_instance_d3d12;

typedef struct crgpu_adapter_t {
	cr_object_head head;
	// The instance that listed the adapter, which outlives it and every
	// device made on it; its DXGI factory makes swap chains.
	crgpu_instance_d3d12 *_instance;
	Microsoft::WRL::ComPtr<IDXGIAdapter4> _dxgi_adapter;
	// Read when the instance was made, through a probe device released at
	// once (crgpud3d12context.cpp), and never changed.
	crgpu___adapter_facts _facts;
	// Whether a device exists on the adapter: one at a time, claimed with an
	// exchange by crgpu_device_create and given back by
	// crgpu_device_destroy. D3D12 hands back the one live device to a
	// second D3D12CreateDevice, so a second crgpu_device would be the same
	// native device.
	std::atomic<bool> _in_use{false};
} crgpu_adapter_d3d12;

#define CRGPU_BINDLESS_MAX_SLOTS_PER_CLASS 4096

// Forward declaration -- crgpu_bindless_state_d3d12 below stores a pointer
// to this before its full definition (with the rest of the descriptor-set
// types) appears further down this file.
typedef struct crgpu_descriptor_set_layout_t crgpu_descriptor_set_layout_d3d12;

// One unused range of a crgpu_d3d12_shader_heap: descriptors
// [offset, offset + count).
typedef struct crgpu_d3d12_heap_range {
	uint32_t offset;
	uint32_t count;
} crgpu_d3d12_heap_range;

// One of the device's two shader-visible descriptor heaps, which every
// descriptor pool and the bindless state take a range of. D3D12 lets a
// command list have one shader-visible CBV_SRV_UAV heap and one sampler heap
// set at a time, so sets from different pools, and bindless beside them,
// can only be bound for one draw if they are all in the same two heaps.
// Each is made with the device, as large as the device's descriptor budget
// (crgpu_device_desc::max_descriptors, ::max_samplers), and not made at all
// for a budget of 0 (crgpud3d12descriptors.cpp).
typedef EQ_ARRAY(crgpu_d3d12_heap_range) crgpu_d3d12_heap_ranges;

typedef struct crgpu_d3d12_shader_heap {
	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
	uint32_t increment = 0;
	// The unused ranges, sorted by offset, with touching neighbours merged,
	// grown through the device's _eq_allocator. The device frees them when
	// it is destroyed (crgpud3d12context.cpp): a destructor has no
	// allocator to free them through.
	crgpu_d3d12_heap_ranges free_ranges = {};
} crgpu_d3d12_shader_heap;

// A root-signature-less command signature describing one DRAW (or
// DRAW_INDEXED) argument every `stride` bytes.
typedef struct crgpu_d3d12_indirect_signature {
	ID3D12CommandSignature *signature;
	uint32_t stride;
	bool indexed;
} crgpu_d3d12_indirect_signature;

// The device's indirect draw signatures, grown through the device's
// _eq_allocator. Each signature is released, and the array freed, when the
// device is destroyed (crgpud3d12context.cpp): a destructor has no
// allocator to free it through.
typedef EQ_ARRAY(crgpu_d3d12_indirect_signature) crgpu_d3d12_indirect_signatures;

typedef struct crgpu_bindless_state_d3d12 {
	// A range of the device's shader-visible CBV_SRV_UAV heap
	// (crgpu_device_d3d12::_csv_heap) starting at `offset`, in 3
	// fixed-size parts back-to-back: [0, MAX) sampled images, [MAX, 2*MAX)
	// storage images, [2*MAX, 3*MAX) storage buffers.
	// crgpu_d3d12_build_root_signature (crgpud3d12shader.cpp) already
	// builds exactly this shape from layout->_desc.bindings[] with no
	// changes needed — see `layout` below.
	uint32_t offset = 0;

	// Sentinel crgpu_descriptor_set_layout_d3d12 carrying only the 3
	// bindings' shape (binding_count/bindings[]) needed to generate the
	// matching root-signature ranges when a caller includes this handle in
	// their own descriptor_set_layouts[]. Its _slots[]/_cbv_srv_uav_count
	// bookkeeping (used by the classic pool/set allocator) is left zeroed —
	// bindless never goes through crgpu_descriptor_set_create.
	crgpu_descriptor_set_layout_d3d12 *layout = nullptr;

	uint32_t sampled_image_next_unused  = 0;
	uint32_t storage_image_next_unused  = 0;
	uint32_t storage_buffer_next_unused = 0;

	// Stacks of freed indices, reused before drawing from *_next_unused, on
	// the device's _eq_allocator (given when the state is made).
	eq::array<uint32_t> sampled_image_free_stack;
	eq::array<uint32_t> storage_image_free_stack;
	eq::array<uint32_t> storage_buffer_free_stack;

	// Guards the counters and stacks above: registering and unregistering
	// may be done from any thread, and the bindless table is Carrottus GPU's, not
	// the caller's, to keep. The descriptor writes themselves are made
	// outside it: D3D12's Create*View calls may be made from any thread, and
	// no two threads hold the same slot.
	std::mutex lock;
} crgpu_bindless_state_d3d12;

typedef struct crgpu_device_t {
	cr_object_head head;
	// eqstd's view of head.allocator (cr_eq_allocator), which the device's
	// arrays point at: the heaps' free ranges and the indirect signatures.
	EQ_ALLOCATOR _eq_allocator;
	crgpu_adapter_d3d12 *_adapter;
	Microsoft::WRL::ComPtr<ID3D12Device14> _d3d_device;
	// crgpu_device_desc::required_features: what every call checks.
	CRGPU_FEATURES _features;
	// The queues the desc asked for, by kind, each array as long as its
	// count (NULL for 0).
	crgpu_command_queue *_cmd_queues_direct;
	uint32_t _cmd_queue_count_direct;
	crgpu_command_queue *_cmd_queues_compute;
	uint32_t _cmd_queue_count_compute;
	crgpu_command_queue *_cmd_queues_copy;
	uint32_t _cmd_queue_count_copy;

	// Made with the device when CRGPU_FEATURE_BINDLESS is asked for, and
	// NULL exactly when it is not; never replaced. Released with the device.
	crgpu_bindless_state_d3d12 *_bindless;

	// The shader-visible descriptor heaps every descriptor pool and the
	// bindless state take ranges of (crgpu_d3d12_shader_heap), made with
	// the device and sized by its descriptor budget: the budget is these
	// heaps. Their free lists are guarded by _shader_heap_mutex, as pools may
	// be made and destroyed on any thread; the heaps themselves are never
	// replaced.
	crgpu_d3d12_shader_heap _csv_heap;
	crgpu_d3d12_shader_heap _sampler_heap;
	std::mutex _shader_heap_mutex;

	// The command signatures crgpu_command_list_draw_indirect / _indexed_indirect
	// use, one for each stride and kind (a signature fixes its ByteStride).
	// The two for tightly packed arguments are made with the device, so the
	// common case takes no lock: _tight_draw_signature and
	// _tight_draw_indexed_signature. A signature for any other stride is
	// keyed by the caller's stride, so it is made by the first draw that
	// uses it, under _indirect_signature_mutex: lists may be recorded on
	// several threads.
	ID3D12CommandSignature *_tight_draw_signature;
	ID3D12CommandSignature *_tight_draw_indexed_signature;
	// The one crgpu_command_list_dispatch_indirect executes with (one
	// DISPATCH, tightly packed), made with the device and read with no lock.
	ID3D12CommandSignature *_dispatch_signature;
	crgpu_d3d12_indirect_signatures _indirect_signatures;
	std::mutex _indirect_signature_mutex;

	// Held around D3D12SerializeRootSignature alone, which pipeline creates
	// on several threads reach at once (crgpu.h, "Threads"): a free function
	// whose documentation says nothing of threads. Never held around a
	// compile or a call of the caller's allocator.
	std::mutex _serialize_mutex;

#if _DEBUG
	// The debug layer's message callback (crgpu_d3d12_debug_message),
	// registered when the device is made and unregistered when it is
	// destroyed. 0 if none was registered: the debug layer is off, or the
	// runtime has no ID3D12InfoQueue1 (before Windows 11).
	DWORD _debug_callback_cookie;
	// The callback's context: a copy of the name the device was made with,
	// or NULL for none. Written before the callback is registered and freed
	// after it is unregistered, never between, so the callback may read it on
	// any thread while the device is renamed.
	const char *_debug_callback_name;
	// Objects made from the device and not yet destroyed, by kind;
	// crgpu_device_destroy reports and asserts on any left.
	crgpu___live_objects _live;
	// The blocks of the objects made from it and destroyed, freed with it
	// (crstale.h, card X27).
	cr_quarantine _quarantine;
#endif
} crgpu_device_d3d12;

// The largest draw_count one indirect draw on [device] takes:
// CRGPU_ADAPTER_PROPERTIES::max_draw_indirect_count with
// CRGPU_FEATURE_MULTI_DRAW_INDIRECT, else 1.
inline uint32_t crgpu_d3d12___max_draw_indirect_count(const crgpu_device_d3d12 *device) {
	return (device->_features & CRGPU_FEATURE_MULTI_DRAW_INDIRECT) ? device->_adapter->_facts.properties.max_draw_indirect_count : 1;
}

typedef struct crgpu_command_queue_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	Microsoft::WRL::ComPtr<ID3D12CommandQueue> _d3d_cmd_queue;
	// The lists of a submission, as D3D12 takes them: kept with its
	// capacity from submission to submission, on the device's
	// _eq_allocator, so a steady stream of submissions allocates nothing.
	// A queue is used by one caller at a time (crgpu.h).
	eq::array<ID3D12CommandList *> _scratch_lists;
#if _DEBUG
	// How many threads are in a call that uses the queue: a debug build
	// asserts it is never more than one (crgpu_d3d12___queue_enter).
	std::atomic<int> _debug_users{0};
#endif
} crgpu_command_queue_d3d12;

// Brackets every Carrottus GPU call that uses a queue (a submit, a present, a
// wait-idle). D3D12 itself would allow two threads at once, but crgpu.h
// makes a queue the caller's to synchronize on every backend, since Vulkan
// requires it; a debug build asserts here so that code that breaks the rule
// is caught on D3D12 too. Nothing in a release build.
#if _DEBUG
inline void crgpu_d3d12___queue_enter(crgpu_command_queue_d3d12 *queue) {
	const int others = queue->_debug_users.fetch_add(1);
	assert(others == 0 && "crgpu: two threads used one command queue at once; the caller synchronizes a queue");
	(void)others;
}
inline void crgpu_d3d12___queue_leave(crgpu_command_queue_d3d12 *queue) { queue->_debug_users.fetch_sub(1); }
#else
inline void crgpu_d3d12___queue_enter(crgpu_command_queue_d3d12 *) {}
inline void crgpu_d3d12___queue_leave(crgpu_command_queue_d3d12 *) {}
#endif

typedef struct crgpu_command_allocator_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	Microsoft::WRL::ComPtr<ID3D12CommandAllocator> _d3d_cmd_allocator;
	D3D12_COMMAND_LIST_TYPE _d3d_cmd_list_type;
	// The type it was made with, which the checks read.
	CRGPU_COMMAND_LIST_TYPE _type;
#if _DEBUG
	// The list of this allocator that is open for recording, or null. One
	// at a time (crgpu_command_list_begin); a debug build asserts it
	// before D3D12 refuses the Reset and leaves the list closed. Not atomic:
	// an allocator is used from one thread at a time.
	crgpu_command_list _open_list;
#endif
} crgpu_command_allocator_d3d12;

typedef struct crgpu_command_list_t {
	cr_object_head head;
	crgpu_command_allocator_d3d12 *_allocator;
	Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList10> _d3d_cmd_list;
	// What a draw or dispatch reads (crgpushared.h, cards S55 and S56),
	// beside the list every draw already loads.
	crgpu___bound_state _bound;

	// Persistent RTV/DSV heaps reused across crgpu_command_list_begin_rendering
	// calls instead of allocating a new descriptor heap every render pass.
	// _rtv_heap grows (and is recreated) if a pass needs more color
	// attachments than it currently holds; _dsv_heap only ever needs one
	// descriptor and is created once on first use.
	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _rtv_heap;
	UINT _rtv_heap_capacity;
	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _dsv_heap;

	// Set by crgpu_command_list_begin_rendering, read by crgpu_command_list_end_rendering:
	// true if BeginRenderPass/EndRenderPass was used for this pass, false if
	// the classic OMSetRenderTargets/Clear*View path was used instead (see
	// crgpu_command_list_begin_rendering's will_execute_bundles handling) -- the two
	// don't mix, so end_rendering must match whichever begin_rendering chose.
	bool _using_render_pass;
	// Whether a rendering pass is open: set by crgpu_command_list_begin_rendering,
	// cleared by crgpu_command_list_end_rendering. Read by the calls a pass can't
	// hold (an acceleration structure build, copy or size write).
	bool _rendering_active;
	// The timestamp the open pass writes at crgpu_command_list_end_rendering
	// (crgpu_rendering_begin_desc::timestamp_set); nullptr for none.
	ID3D12QueryHeap *_end_timestamp_heap;
	UINT _end_timestamp_index;
	// The open pass's resolves (crgpu_rendering_resolve_desc, card A4), its
	// colour attachments' in order then its depth's, kept from
	// crgpu_command_list_begin_rendering to crgpu_command_list_end_rendering:
	// each destination subresource (its mip, layer and plane 0) was moved
	// from [dst_layout], the attachment's layout the resolve desc promises,
	// to RESOLVE_DEST at the begin and goes back after the pass. A pass
	// through BeginRenderPass resolves in its ending accesses, whose
	// subresource parameters are [_resolve_regions]; one through
	// OMSetRenderTargets (a pass that executes bundles) resolves here at the
	// end, the source moved from [src_layout] to RESOLVE_SOURCE and back.
	// [depth]: the depth attachment's, whose layouts' access and sync are
	// depth-stencil's, not a render target's (card S108).
	struct resolve {
		ID3D12Resource *src;
		ID3D12Resource *dst;
		UINT dst_mip;
		UINT dst_layer;
		UINT dst_subresource;
		D3D12_BARRIER_LAYOUT src_layout;
		D3D12_BARRIER_LAYOUT dst_layout;
		bool depth;
		// The destination is a simultaneous-access image (card S94): its
		// barriers keep COMMON.
		bool dst_simultaneous;
		DXGI_FORMAT format;
		D3D12_RESOLVE_MODE mode;
	} _resolves[CRGPU_MAX_COLOR_ATTACHMENTS + 1];
	UINT _resolve_count;
	D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS _resolve_regions[CRGPU_MAX_COLOR_ATTACHMENTS + 1];

	// The vertex buffer slots (card S97): what crgpu_command_list_set_vertex_buffers
	// bound in each (an address and a size; 0 and 0 for none), and the
	// strides of the graphics pipeline bound last (0 for a slot it reads
	// nothing from, or with none bound). D3D12's view takes a stride the
	// bind doesn't have, so the views are made at the next draw
	// (crgpu_d3d12___flush_vertex_buffers) for the slots in _vb_dirty: those
	// bound since, and those a pipeline of another stride was bound over.
	// _vb_set_strides is the stride each slot's view was last set with.
	// Cleared by crgpu_command_list_begin. Not verified yet (card X64):
	// written on Fedora, not compiled.
	struct vb_slot {
		D3D12_GPU_VIRTUAL_ADDRESS address;
		UINT size;
	} _vb_slots[CRGPU_MAX_VERTEX_BINDINGS];
	UINT _vb_pipeline_strides[CRGPU_MAX_VERTEX_BINDINGS];
	UINT _vb_set_strides[CRGPU_MAX_VERTEX_BINDINGS];
	uint32_t _vb_bound;
	uint32_t _vb_dirty;

	// What a recording call converts the caller's array into before D3D12
	// takes it: barriers, scissor rectangles. Each
	// keeps its capacity from call to call, on the device's _eq_allocator,
	// so recording allocates only until the largest call has been seen.
	// Cleared by each call that uses it; nothing is kept between calls.
	// crgpu_command_list_pipeline_barrier()'s buffer entries and
	// crgpu_command_list_acceleration_structure_barrier()'s structures, as
	// enhanced buffer barriers (card S109).
	eq::array<D3D12_BUFFER_BARRIER> _scratch_buffer_barriers;
	// crgpu_command_list_pipeline_barrier()'s image entries, as enhanced
	// texture barriers (card S108); the three layout calls build theirs on
	// the stack.
	eq::array<D3D12_TEXTURE_BARRIER> _scratch_texture_barriers;
	eq::array<D3D12_RECT> _scratch_rects;
	// An acceleration structure build's geometries and a size write's
	// addresses (crgpud3d12raytracing.cpp), the same way.
	eq::array<D3D12_RAYTRACING_GEOMETRY_DESC> _scratch_geometries;
	eq::array<D3D12_GPU_VIRTUAL_ADDRESS> _scratch_addresses;
} crgpu_command_list_d3d12;

// Defined in crgpud3d12command.cpp, inside its extern "C" block, so C
// linkage here as there (crgpud3d12shader.cpp calls the second).
extern "C" {
// Sets the dirty vertex buffer slots' views (crgpu_command_list_d3d12::_vb_dirty)
// with the bound pipeline's strides, by one IASetVertexBuffers over the
// slots from the lowest dirty one to the highest; called by every draw
// before it is recorded. No allocation.
void crgpu_d3d12___flush_vertex_buffers(crgpu_command_list_d3d12 *cmd);

// Takes [strides], the graphics pipeline just bound's per slot, marking
// dirty each bound slot whose view was set with another stride.
void crgpu_d3d12___vertex_strides_bound(crgpu_command_list_d3d12 *cmd, const UINT *strides);
}

// Buffers move by enhanced buffer barriers (card S109), each side's
// accesses and sync from one table per list type
// (crgpu_d3d12_buffer_side_of() in crgpud3d12command.cpp), which keeps a
// compute list's syncs off the vertex and pixel stages and a copy list's to
// COPY. Images move by enhanced texture barriers (below).

// Images move by enhanced texture barriers (ID3D12GraphicsCommandList7::
// Barrier), each side translated from the caller's CRGPU_IMAGE_LAYOUT by
// one table (crgpud3d12renderpass.cpp, card S108). Not verified yet (card
// X64): written on Fedora, not compiled.
//
// The texture barriers that move mips [mip0, mip0 + mips) of layers
// [layer0, layer0 + layers) of [image], every plane, from [old_layout] to
// [new_layout] on [cmd]'s list type, written to [out]: one, or two for a
// mixed depth layout of a depth and stencil format (a plane each). 0 when
// nothing is recorded: two equal layouts other than a storage image's
// GENERAL and TRANSFER_DST (card S109), or a layout the list's type can't
// hold, or UNDEFINED as the new layout. No allocation.
UINT crgpu_d3d12___texture_barriers(
    const crgpu_command_list_d3d12 *cmd,
    const crgpu_image_d3d12 *image,
    UINT mip0,
    UINT mips,
    UINT layer0,
    UINT layers,
    CRGPU_IMAGE_LAYOUT old_layout,
    CRGPU_IMAGE_LAYOUT new_layout,
    D3D12_TEXTURE_BARRIER out[2]);

// Records [count] texture barriers by one Barrier call; nothing for 0.
void crgpu_d3d12___record_texture_barriers(crgpu_command_list_d3d12 *cmd, const D3D12_TEXTURE_BARRIER *barriers, UINT count);

typedef struct crgpu_timestamp_set_t {
	cr_object_head head;
	Microsoft::WRL::ComPtr<ID3D12QueryHeap> _d3d_query_heap;
	// What crgpu_command_list_resolve_timestamps copies the ticks into, entry i at
	// byte i * 8, and crgpu_timestamp_set_get maps.
	Microsoft::WRL::ComPtr<ID3D12Resource> _d3d_readback;
	uint32_t _count;
	// The queue's GetTimestampFrequency: ticks a second.
	uint64_t _frequency;
	crgpu_device_d3d12 *_device;
} crgpu_timestamp_set_d3d12;

typedef struct crgpu_buffer_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	crgpu_buffer_desc _desc;
	Microsoft::WRL::ComPtr<ID3D12Resource2> _d3d_resource;
	D3D12_RESOURCE_DESC _d3d_resource_desc;
	D3D12_GPU_VIRTUAL_ADDRESS _d3d_gpu_address;
	// nullptr for a committed buffer; the heap it was placed in otherwise
	// (crgpu_buffer_create_placed).
	crgpu_heap _heap;
} crgpu_buffer_d3d12;

typedef struct crgpu_buffer_view_t {
	cr_object_head head;
	crgpu_buffer_d3d12 *_buffer;
	crgpu_buffer_view_desc _desc;
	CRGPU_D3D12_BUFFER_VIEW _d3d_view;
	// The buffer's device, kept here because a view may be destroyed after
	// its buffer (its live count is the device's).
	crgpu_device_d3d12 *_device;
} crgpu_buffer_view_d3d12;

typedef struct crgpu_image_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	crgpu_image_desc _desc;
	// Samples a pixel (crgpu_image_multisample_desc, card A4; 1 without one,
	// and for a swap chain's back buffer).
	uint32_t _sample_count = 1;
	// Created with D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS, for a
	// crgpu_resource_queue_kinds_desc (card S94): its layout is COMMON for
	// its whole life (the enhanced barriers' rule), so its barriers name
	// COMMON on both sides (crgpud3d12renderpass.cpp).
	bool _simultaneous = false;
	Microsoft::WRL::ComPtr<ID3D12Resource2> _d3d_resource;
	D3D12_RESOURCE_DESC _d3d_resource_desc;
	// No layout of its own (card S108): every barrier takes the caller's
	// old layout (crgpud3d12renderpass.cpp). A new image is created in
	// D3D12_BARRIER_LAYOUT_COMMON, a back buffer is COMMON (D3D12's
	// PRESENT); the caller's first barrier is from UNDEFINED.
	// nullptr for a committed image; the heap it was placed in otherwise
	// (crgpu_image_create_placed).
	crgpu_heap _heap;
} crgpu_image_d3d12;

// An acceleration structure (crgpud3d12raytracing.cpp): a buffer in
// RAYTRACING_ACCELERATION_STRUCTURE state for its whole life, committed or
// placed. Its first two members are crgpu___acceleration_structure_common's
// (crgpushared.h), which the shared checks read. Plain: no constructor
// beyond the ComPtr's, which is made in place.
typedef struct crgpu_acceleration_structure_t {
	cr_object_head head;
	crgpu___acceleration_structure_state _state;
	// GetGPUVirtualAddress: what a build, a copy, a descriptor and an
	// instance name it by.
	D3D12_GPU_VIRTUAL_ADDRESS _d3d_gpu_address;
	Microsoft::WRL::ComPtr<ID3D12Resource> _d3d_resource;
	crgpu_device_d3d12 *_device;
	// nullptr for a committed structure; its heap otherwise.
	crgpu_heap _heap;
} crgpu_acceleration_structure_d3d12;

typedef struct crgpu_heap_t {
	cr_object_head head;
#if _DEBUG
	// Buffers and images placed in the heap and not yet destroyed.
	// crgpu_heap_destroy asserts it is 0. Atomic, because resources in
	// one heap may be placed and destroyed on several threads at once.
	std::atomic<uint64_t> _placed_count;
#endif
	crgpu_device_d3d12 *_device;
	crgpu_heap_desc _desc;
	Microsoft::WRL::ComPtr<ID3D12Heap> _d3d_heap;
} crgpu_heap_d3d12;

// Shared by crgpu_buffer_create / crgpu_image_create and the heap calls
// (crgpud3d12heap.cpp), so a buffer or image is checked and described the
// same way whether it is committed or placed.

// crgpu_buffer_create's desc checks, in its order, after its argument
// checks: size, usage, memory kind, usage against kind, device.
CR_RESULT crgpu_d3d12_check_buffer_desc(
    CRGPU_FEATURES features,
    const crgpu_buffer_desc *desc);
CD3DX12_RESOURCE_DESC crgpu_d3d12_create_resource_desc_from_buffer(
    const crgpu_buffer_desc *desc);
// crgpu_image_create's desc checks, in its order, after its argument
// checks; the block-format ones against the device's [features], the
// multisample ones (card A4) last, for [sample_count] against [adapter]'s
// formats.
CR_RESULT crgpu_d3d12_check_image_desc(
    CRGPU_FEATURES features,
    const crgpu___adapter_facts *adapter,
    const crgpu_image_desc *desc,
    uint32_t sample_count);
// The D3D12_RESOURCE_DESC of an image of [desc] of [sample_count] samples,
// with D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS where [simultaneous]
// (a crgpu_resource_queue_kinds_desc chained, card S94; never a depth or
// multisampled image, which the shared checks refuse first).
CR_RESULT crgpu_d3d12_create_resource_desc_from_image(
    const crgpu_image_desc *desc,
    uint32_t sample_count,
    bool simultaneous,
    D3D12_RESOURCE_DESC *out_d3d_resource_desc);
// [desc] as the D3D12_RESOURCE_DESC1 that CreateCommittedResource3,
// CreatePlacedResource2 and GetResourceAllocationInfo3 take (card S108: an
// image is created with an initial layout, not a state): the same fields,
// no sampler feedback mip region.
inline D3D12_RESOURCE_DESC1 crgpu_d3d12_resource_desc1(const D3D12_RESOURCE_DESC &desc) {
	D3D12_RESOURCE_DESC1 d    = {};
	d.Dimension                = desc.Dimension;
	d.Alignment                = desc.Alignment;
	d.Width                    = desc.Width;
	d.Height                   = desc.Height;
	d.DepthOrArraySize         = desc.DepthOrArraySize;
	d.MipLevels                = desc.MipLevels;
	d.Format                   = desc.Format;
	d.SampleDesc               = desc.SampleDesc;
	d.Layout                   = desc.Layout;
	d.Flags                    = desc.Flags;
	d.SamplerFeedbackMipRegion = {};
	return d;
}
// The optimized clear value an image of [desc] is created with, or false if
// it has none (it is not an attachment, or its clear value's format is
// CRGPU_FORMAT_UNKNOWN, naming none).
bool crgpu_d3d12_get_image_clear_value(
    const crgpu_image_desc *desc,
    D3D12_CLEAR_VALUE *out_clear_value);

typedef struct crgpu_image_view_t {
	cr_object_head head;
	crgpu_image_d3d12 *_image;
	crgpu_image_view_desc _desc;
	// What a render pass reads (_rtv, _dsv), and what
	// crgpu_get_d3d12_image_view hands out: one desc, the first of depth
	// stencil, render target, unordered access and shader resource that the
	// image's usage allows.
	CRGPU_D3D12_IMAGE_VIEW _d3d_view_desc;
	// What a descriptor write reads, whatever else the image is used for.
	D3D12_SHADER_RESOURCE_VIEW_DESC _d3d_srv;
	D3D12_UNORDERED_ACCESS_VIEW_DESC _d3d_uav;
	// The image's device, kept here because a view may be destroyed after
	// its image (its live count is the device's). NULL for a swap chain's
	// own views, which the swap chain frees.
	crgpu_device_d3d12 *_device;
} crgpu_image_view_d3d12;

// A root parameter index that no table or constant block was given.
#define CRGPU_D3D12_NO_ROOT_PARAMETER UINT32_MAX

// Where crgpu_d3d12_build_root_signature (crgpud3d12shader.cpp) put each
// descriptor set's tables and the push constants among a root signature's
// parameters. A D3D12 descriptor table reads from one heap, so a set with
// both CBV/SRV/UAV and sampler descriptors takes two tables, one per heap;
// a set's index is therefore not its root parameter index, and every call
// that sets a root parameter looks it up here.
typedef struct crgpu_d3d12_root_layout {
	// Indexed by set number; CRGPU_D3D12_NO_ROOT_PARAMETER where the set
	// has no descriptor of that heap.
	uint32_t cbv_srv_uav_param[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS];
	uint32_t sampler_param[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS];
	// CRGPU_D3D12_NO_ROOT_PARAMETER with no push constant range.
	uint32_t push_constant_param;
	// Card A3: set s's dynamic uniform buffers are root constant buffer
	// views at dynamic_param[s] and the parameters after it, in increasing
	// binding number; CRGPU_D3D12_NO_ROOT_PARAMETER for a set with none.
	uint32_t dynamic_param[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS];
} crgpu_d3d12_root_layout;

typedef struct crgpu_shader_module_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	// The desc, its code and entry point pointing at the module's own
	// copies (allocated through head.allocator; the code at 4-byte
	// alignment), which pipelines take as their bytecode.
	crgpu_shader_module_desc _desc;
} crgpu_shader_module_d3d12;

typedef struct crgpu_graphics_pipeline_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	crgpu_graphics_pipeline_desc _desc;
	Microsoft::WRL::ComPtr<ID3D12PipelineState> _d3d_pipeline_state;
	Microsoft::WRL::ComPtr<ID3D12RootSignature> _d3d_root_signature;
	crgpu_d3d12_root_layout _root_layout;
	D3D_PRIMITIVE_TOPOLOGY _d3d_primitive_topology;
	// True when built from desc->mesh_module (CRGPU_EXT_MESH_SHADING) via
	// the D3D12_PIPELINE_STATE_STREAM_DESC path instead of the classic
	// CreateGraphicsPipelineState path - see crgpud3d12shader.cpp. Mesh
	// pipelines have no input-assembler stage, so _d3d_primitive_topology
	// is meaningless for them and IASetPrimitiveTopology must be skipped.
	bool _is_mesh_pipeline;
} crgpu_shader_pipeline_d3d12;

typedef struct crgpu_compute_pipeline_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	crgpu_compute_pipeline_desc _desc;
	Microsoft::WRL::ComPtr<ID3D12PipelineState> _d3d_pipeline_state;
	Microsoft::WRL::ComPtr<ID3D12RootSignature> _d3d_root_signature;
	crgpu_d3d12_root_layout _root_layout;
} crgpu_compute_pipeline_d3d12;

typedef struct crgpu_fence_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	CRGPU_FENCE_FLAGS flags;
	// The fence's value is the ID3D12Fence's own. Nothing is counted here:
	// the value a submission signals is the caller's
	// (crgpu_submit_desc::signal_fence_value).
	Microsoft::WRL::ComPtr<ID3D12Fence1> _d3d_fence;
} crgpu_fence_d3d12;

// Per-binding heap offsets pre-computed at layout creation time.
typedef struct crgpu_d3d12_binding_slot {
	uint32_t cbv_srv_uav_offset; // from set base in the CBV/SRV/UAV heap
	uint32_t sampler_offset;     // from set base in the sampler heap
	bool     is_sampler;         // true if this binding lives in the sampler heap
} crgpu_d3d12_binding_slot;

// D3D12 samplers are descriptor-heap entries, not standalone device objects
// the way VkSampler/id<MTLSamplerState> are — this just stores the
// translated desc, written into a sampler heap slot on demand by
// crgpu_device_update_descriptor_sets (crgpud3d12descriptors.cpp).
typedef struct crgpu_sampler_t {
	cr_object_head head;
	D3D12_SAMPLER_DESC _d3d_desc;
	crgpu_device_d3d12 *_device;
} crgpu_sampler_d3d12;

typedef struct crgpu_descriptor_set_layout_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	crgpu_descriptor_set_layout_desc _desc;
	// Offsets into a set's allocated heap range, indexed by binding desc order.
	crgpu_d3d12_binding_slot _slots[CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
	uint32_t _cbv_srv_uav_count; // CBV/SRV/UAV descriptors needed per set
	uint32_t _sampler_count;     // sampler descriptors needed per set
	// Its CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC bindings (card A3):
	// root constant buffer views, no slot in a heap.
	crgpu___dynamic_layout _dynamic;
	// Its bindings with immutable samplers (card S90), which take no
	// sampler slot in a heap, and their static samplers, every listed
	// binding's elements in turn, RegisterSpace 0 here: the root signature
	// builder sets each to its set's index. nullptr and 0 when it has none;
	// freed with the layout.
	crgpu___immutable_bindings _immutable;
	D3D12_STATIC_SAMPLER_DESC *_static_samplers;
	uint32_t _static_sampler_count;
} crgpu_descriptor_set_layout_d3d12;

typedef struct crgpu_descriptor_pool_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	crgpu_descriptor_pool_desc _desc;
	// The pool's ranges of the device's shader-visible heaps
	// (crgpu_device_d3d12::_csv_heap / _sampler_heap): descriptors
	// [offset, offset + capacity) of each, returned when the pool is
	// destroyed. A set's slots are indices into these ranges.
	uint32_t _cbv_srv_uav_offset;
	uint32_t _sampler_offset;
	uint32_t _cbv_srv_uav_capacity;
	uint32_t _sampler_capacity;
	uint32_t _cbv_srv_uav_cursor; // next free slot index
	uint32_t _sampler_cursor;
	// Head of the list of every set allocated from this pool, linked through
	// crgpu_descriptor_set_d3d12::_next. There is no per-set destroy call,
	// so the pool is what releases them, on reset and on destroy.
	struct crgpu_descriptor_set_t *_sets;
} crgpu_descriptor_pool_d3d12;

typedef struct crgpu_descriptor_set_t {
	cr_object_head head;
	crgpu_descriptor_pool_d3d12 *_pool;
	crgpu_descriptor_set_layout_d3d12 *_layout;
	uint32_t _cbv_srv_uav_base; // base slot index in pool's CBV/SRV/UAV range
	uint32_t _sampler_base;     // base slot index in pool's sampler range
	struct crgpu_descriptor_set_t *_next; // next set in _pool's _sets list
	// Its layout's dynamic uniform buffers and their writes (card A3): the
	// buffer and base offset each root view is set from at a bind.
	crgpu___dynamic_set _dynamic;
} crgpu_descriptor_set_d3d12;

typedef struct crgpu_surface_t {
	cr_object_head head;
	HWND _hwnd;
	crgpu_instance_d3d12 *_instance;
} crgpu_surface_d3d12;

typedef struct crgpu_swap_chain_t {
	cr_object_head head;
	crgpu_device_d3d12 *_device;
	crgpu_swap_chain_desc _desc;
	Microsoft::WRL::ComPtr<IDXGISwapChain4> _dxgi_swap_chain;
	crgpu_image_d3d12 *_back_buffer_images;
	crgpu_image_view_d3d12 *_back_buffer_image_views;

	// The frames in flight (card S95): every submission synchronized with
	// the swap chain signals _frame_fence to the next value, kept in the
	// current frame slot's _slot_values; present advances the slot
	// (_current_frame, 0 to _desc.max_frames_in_flight - 1); acquire waits
	// for the value of the slot it reuses, the submission
	// max_frames_in_flight presents back (0, nothing to wait for, before
	// that many). No image-available wait is needed: a flip-model swap
	// chain hands back its buffer index at once, and Present() is queued on
	// the queue the frame was submitted to, so it follows that work.
	Microsoft::WRL::ComPtr<ID3D12Fence1> _frame_fence;
	uint64_t _frame_fence_next_value;
	uint64_t _slot_values[CRGPU___MAX_FRAMES_IN_FLIGHT];
	uint32_t _current_frame;
	// Made with the swap chain, so that acquire makes nothing: the event
	// _frame_fence's wait sets, and the swap chain's frame latency
	// waitable object (SetMaximumFrameLatency(max_frames_in_flight)),
	// waited on in acquire before the fence. Both closed by the release.
	HANDLE _frame_event;
	HANDLE _latency_waitable;
	// Whether the swap chain was made with DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING
	// (IMMEDIATE), which every ResizeBuffers and Present must name again.
	bool _allow_tearing;
} crgpu_swap_chain_d3d12;

// Made with the device by crgpu_device_create (crgpud3d12context.cpp).
// Defined in crgpud3d12descriptors.cpp: the shader-visible heaps, sized by
// the descriptor budget (a budget of 0 makes no heap), both or neither; and
// the bindless table, when CRGPU_FEATURE_BINDLESS is asked for, after the
// heaps. C linkage, as the definitions sit inside the files' extern "C"
// blocks.
extern "C" {
CR_RESULT crgpu_d3d12___create_shader_heaps(
    crgpu_device_d3d12 *device,
    uint32_t max_descriptors,
    uint32_t max_samplers);
CR_RESULT crgpu_d3d12___create_bindless_state(crgpu_device_d3d12 *device);
// Defined in crgpud3d12command.cpp: a root-signature-less command
// signature of one argument of [type] (DRAW, DRAW_INDEXED or DISPATCH)
// every [stride] bytes, or null.
ID3D12CommandSignature *crgpu_d3d12___create_indirect_signature(
    ID3D12Device *d3d_device, D3D12_INDIRECT_ARGUMENT_TYPE type, uint32_t stride);
}

#endif // CRGPU_COMPILE_D3D12_API
