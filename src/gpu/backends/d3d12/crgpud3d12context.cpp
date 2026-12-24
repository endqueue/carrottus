
#if CRGPU_COMPILE_D3D12_API

#include "crgpud3d12.hpp"
#include <cstring>
#include "../../../crstructbase.h"
#include "../../crgpushared.h"

#if _DEBUG
static const char *crgpu_d3d12_severity_name(D3D12_MESSAGE_SEVERITY severity) {
	switch (severity) {
	case D3D12_MESSAGE_SEVERITY_CORRUPTION:
		return "CORRUPTION";
	case D3D12_MESSAGE_SEVERITY_ERROR:
		return "ERROR";
	case D3D12_MESSAGE_SEVERITY_WARNING:
		return "WARNING";
	case D3D12_MESSAGE_SEVERITY_INFO:
		return "INFO";
	default:
		return "MESSAGE";
	}
}

// Prints the debug layer's corruptions, errors and warnings to stdout, as
// Vulkan's validation layer does with no messenger registered, so a Debug run
// shows them without a debugger attached. Info and plain messages are left
// to the debugger. Called on whichever thread made the D3D12 call that
// raised the message, or on one of the layer's own, so it reads nothing that
// changes while it is registered: [context] is the name the device was made
// with (_debug_callback_name), or null, and a device renamed later keeps
// that one on these lines.
static void CALLBACK crgpu_d3d12_debug_message(
    D3D12_MESSAGE_CATEGORY category,
    D3D12_MESSAGE_SEVERITY severity,
    D3D12_MESSAGE_ID id,
    LPCSTR description,
    void *context) {
	(void)category;
	if (severity == D3D12_MESSAGE_SEVERITY_INFO || severity == D3D12_MESSAGE_SEVERITY_MESSAGE)
		return;
	const char *name = context ? (const char *)context : "";
	printf("D3D12 %s: [ %u ] %s%s%s\n",
	    crgpu_d3d12_severity_name(severity),
	    (unsigned)id,
	    description,
	    name[0] ? " | device " : "",
	    name);
}

// Registers crgpu_d3d12_debug_message on [device], whose
// _debug_callback_name is already made. Nothing to do when the debug layer
// is off (no info queue) or the runtime predates ID3D12InfoQueue1; the
// device works the same either way, so neither is a failure.
static void crgpu_d3d12_register_debug_callback(crgpu_device_d3d12 *device) {
	Microsoft::WRL::ComPtr<ID3D12InfoQueue1> info_queue;
	if (FAILED(device->_d3d_device.As(&info_queue)))
		return;
	DWORD cookie = 0;
	if (FAILED(info_queue->RegisterMessageCallback(
	        crgpu_d3d12_debug_message, D3D12_MESSAGE_CALLBACK_FLAG_NONE, (void *)device->_debug_callback_name, &cookie)))
		return;
	device->_debug_callback_cookie = cookie;
}

// Unregisters it, before the name it was given as context goes: the
// unregister returns once every callback still running has (Microsoft's
// D3D12 Message Callback specification).
static void crgpu_d3d12_unregister_debug_callback(crgpu_device_d3d12 *device) {
	if (device->_debug_callback_cookie == 0)
		return;
	Microsoft::WRL::ComPtr<ID3D12InfoQueue1> info_queue;
	if (SUCCEEDED(device->_d3d_device.As(&info_queue)))
		info_queue->UnregisterMessageCallback(device->_debug_callback_cookie);
	device->_debug_callback_cookie = 0;
}
#endif

// ---------------------------------------------------------------------------
// Adapters
// ---------------------------------------------------------------------------

// What the backend needs of every device: 12_0 guarantees resource binding
// tier 2, without which a descriptor table may hold only 128 SRVs per stage
// and Carrottus GPU's descriptor sets have no such limit. Everything past it is a
// feature an adapter has or lacks.
static const D3D_FEATURE_LEVEL crgpu_d3d12___minimum_feature_level = D3D_FEATURE_LEVEL_12_0;

// D3D12's support of [format] on [probe]: Support1 and Support2, both 0
// where CheckFeatureSupport fails, which it does (E_FAIL) for a format the
// adapter supports in no way at all: an answer, not a failed instance.
static D3D12_FEATURE_DATA_FORMAT_SUPPORT crgpu_d3d12___format_support(ID3D12Device *probe, DXGI_FORMAT format) {
	D3D12_FEATURE_DATA_FORMAT_SUPPORT support = {};
	support.Format                            = format;
	if (format == DXGI_FORMAT_UNKNOWN || FAILED(probe->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support)))) {
		support.Support1 = D3D12_FORMAT_SUPPORT1_NONE;
		support.Support2 = D3D12_FORMAT_SUPPORT2_NONE;
	}
	return support;
}

// [format]'s CRGPU_FORMAT_CAPABILITIES on [probe] (card S51), each asked of
// the DXGI format D3D12 is handed for that use: the image's own, and for
// SAMPLED and FILTERED the one a shader reads it in (a depth format's
// readable twin, crgpu_d3d12_srv_format()). D3D12 has no copy bit: COPY is
// a texture of any dimension. Not settled, owed to the Windows run: whether
// D3D12 copies a region smaller than a D16_UNORM or D32_FLOAT subresource
// (D3D11's CopySubresourceRegion didn't). Unmasked (crgpushared.c masks
// what every backend masks).
static CRGPU_FORMAT_CAPABILITIES crgpu_d3d12___format_capabilities(ID3D12Device *probe, CRGPU_FORMAT format) {
	const DXGI_FORMAT image = crgpu_d3d12_get_dxgi_format(format);
	if (image == DXGI_FORMAT_UNKNOWN)
		return 0;
	const D3D12_FEATURE_DATA_FORMAT_SUPPORT own = crgpu_d3d12___format_support(probe, image);
	const DXGI_FORMAT read                      = crgpu_d3d12_srv_format(format, CRGPU_IMAGE_ASPECT_DEPTH);
	const D3D12_FEATURE_DATA_FORMAT_SUPPORT srv = read == image ? own : crgpu_d3d12___format_support(probe, read);
	CRGPU_FORMAT_CAPABILITIES caps              = 0;
	if (srv.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_LOAD) {
		caps |= CRGPU_FORMAT_CAPABILITY_SAMPLED;
		if (srv.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE)
			caps |= CRGPU_FORMAT_CAPABILITY_FILTERED;
	}
	if ((own.Support1 & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW) && (own.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE)) {
		caps |= CRGPU_FORMAT_CAPABILITY_STORAGE;
		if (own.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD)
			caps |= CRGPU_FORMAT_CAPABILITY_STORAGE_READ;
	}
	if (own.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) {
		caps |= CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT;
		if (own.Support1 & D3D12_FORMAT_SUPPORT1_BLENDABLE)
			caps |= CRGPU_FORMAT_CAPABILITY_BLEND;
	}
	if (own.Support1 & D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL)
		caps |= CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT;
	if (own.Support1 & D3D12_FORMAT_SUPPORT1_IA_VERTEX_BUFFER)
		caps |= CRGPU_FORMAT_CAPABILITY_VERTEX;
	// Card A4: the sample counts an attachment of the format takes
	// (MULTISAMPLE_RENDERTARGET, and a quality level for the count), and a
	// colour resolve (MULTISAMPLE_RESOLVE, never for an integer format).
	if ((caps & (CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT | CRGPU_FORMAT_CAPABILITY_DEPTH_STENCIL_ATTACHMENT)) &&
	    (own.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RENDERTARGET)) {
		const UINT counts[3]                         = {2, 4, 8};
		const CRGPU_FORMAT_CAPABILITIES bits[3]      = {CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2, CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4,
		                                                CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8};
		for (uint32_t i = 0; i < 3; ++i) {
			D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels = {};
			levels.Format                                        = image;
			levels.SampleCount                                   = counts[i];
			levels.Flags                                         = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
			if (SUCCEEDED(probe->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels, sizeof(levels))) &&
			    levels.NumQualityLevels > 0)
				caps |= bits[i];
		}
		const CRGPU_FORMAT_CAPABILITIES any =
		    CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_2 | CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_4 | CRGPU_FORMAT_CAPABILITY_SAMPLE_COUNT_8;
		if ((caps & CRGPU_FORMAT_CAPABILITY_COLOR_ATTACHMENT) && (caps & any) &&
		    (own.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RESOLVE) && !crgpu___internal_format_is_integer(format))
			caps |= CRGPU_FORMAT_CAPABILITY_RESOLVE;
	}
	if (own.Support1 & (D3D12_FORMAT_SUPPORT1_TEXTURE1D | D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_TEXTURE3D))
		caps |= CRGPU_FORMAT_CAPABILITY_COPY;
	return caps;
}

// Fills in what [adapter] is and can do. D3D12 answers the features only
// through a device (CheckFeatureSupport is a device method), so this creates
// a probe device on the adapter and releases it before returning: D3D12
// hands back the one live device per adapter, and a probe still held would
// become the caller's device later. Returns false when no device of the
// minimum feature level can be made on the adapter, which is then not
// listed.
static bool crgpu_d3d12___read_adapter_facts(crgpu_adapter_d3d12 *adapter) {
	crgpu___adapter_facts *facts         = &adapter->_facts;
	CRGPU_ADAPTER_PROPERTIES *properties = &facts->properties;
	properties->base                       = cr_struct_base_out(CR_STRUCT_TYPE_GPU_ADAPTER_PROPERTIES);

	DXGI_ADAPTER_DESC3 desc = {};
	if (FAILED(adapter->_dxgi_adapter->GetDesc3(&desc)))
		return false;

	Microsoft::WRL::ComPtr<ID3D12Device> probe;
	if (FAILED(D3D12CreateDevice(adapter->_dxgi_adapter.Get(), crgpu_d3d12___minimum_feature_level, IID_PPV_ARGS(&probe))))
		return false;
	// Image barriers are enhanced barriers (card S108): an adapter whose
	// driver doesn't take them isn't listed, as one below 12_0 isn't, until
	// the card's (c) is drafted for one. Not verified yet (card X64).
	D3D12_FEATURE_DATA_D3D12_OPTIONS12 options12 = {};
	if (FAILED(probe->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options12, sizeof(options12))) || !options12.EnhancedBarriersSupported)
		return false;

	WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, properties->description, (int)sizeof(properties->description), NULL, NULL);
	properties->description[sizeof(properties->description) - 1] = '\0';
	properties->vendor_id                                         = desc.VendorId;
	properties->device_id                                         = desc.DeviceId;
	properties->subsystem_id                                      = desc.SubSysId;
	properties->revision                                          = desc.Revision;
	properties->dedicated_video_memory                            = desc.DedicatedVideoMemory;
	properties->dedicated_system_memory                           = desc.DedicatedSystemMemory;
	properties->shared_system_memory                              = desc.SharedSystemMemory;

	// The LUID names the GPU until a restart or a driver restart, and is
	// what interop names an adapter by.
	static_assert(sizeof(desc.AdapterLuid) == 8, "a LUID is 8 bytes");
	memset(properties->adapter_id, 0, sizeof(properties->adapter_id));
	memcpy(properties->adapter_id, &desc.AdapterLuid, sizeof(desc.AdapterLuid));
	memcpy(properties->luid, &desc.AdapterLuid, sizeof(desc.AdapterLuid));
	properties->luid_valid = true;

	D3D12_FEATURE_DATA_ARCHITECTURE1 architecture = {};
	architecture.NodeIndex                        = 0;
	const bool uma = SUCCEEDED(probe->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE1, &architecture, sizeof(architecture))) &&
	                 architecture.UMA;
	properties->unified_memory = uma;
	if (desc.Flags & DXGI_ADAPTER_FLAG3_SOFTWARE)
		properties->adapter_type = CRGPU_ADAPTER_TYPE_SOFTWARE;
	else if (uma)
		properties->adapter_type = CRGPU_ADAPTER_TYPE_INTEGRATED;
	else
		properties->adapter_type = CRGPU_ADAPTER_TYPE_DISCRETE;

	// A CBV's BufferLocation, and a raw buffer view's first byte, on every
	// device.
	properties->uniform_buffer_offset_alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
	properties->storage_buffer_offset_alignment = D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT;
	// ExecuteIndirect takes any MaxCommandCount.
	properties->max_draw_indirect_count = UINT32_MAX;
	// The largest shader-visible heaps every device allows (tier 3 may allow
	// a larger CBV/SRV/UAV heap; one limit is kept for every tier).
	properties->max_descriptors = D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1;
	properties->max_samplers    = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;
	// The largest image of each kind, fixed for feature level 11_0 and up,
	// for every format (d3d12.h's D3D12_REQ_* constants).
	properties->max_image_width_1d     = D3D12_REQ_TEXTURE1D_U_DIMENSION;
	properties->max_image_size_2d      = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
	properties->max_image_size_3d      = D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION;
	properties->max_image_size_cube    = D3D12_REQ_TEXTURECUBE_DIMENSION;
	properties->max_image_array_layers = D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION;
	// Root constant buffer views of two words each, within the root
	// signature's 64 beside the sets' tables and the push constants (card A3).
	properties->max_dynamic_uniform_buffers = 8;
	// One binding's most bytes (card S96): a CBV's 4096 constants of 16
	// bytes, and a raw view's 2^27 elements of 4 bytes.
	properties->max_uniform_buffer_range = (uint64_t)D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16u;
	properties->max_storage_buffer_range = (uint64_t)4u << D3D12_REQ_BUFFER_RESOURCE_TEXEL_COUNT_2_TO_EXP;
	// Card A4: set from OPTIONS2 on the probe, below.
	properties->depth_resolve_modes = 0;

	// A device makes as many queues of each type as asked, and D3D12 says
	// nothing about where they run.
	// Into the adapter's own array, which the properties point at (card
	// S11 a).
	properties->queue_pool_count  = 3;
	facts->queue_pools[0].kinds = CRGPU_QUEUE_KIND_DIRECT;
	facts->queue_pools[1].kinds = CRGPU_QUEUE_KIND_COMPUTE;
	facts->queue_pools[2].kinds = CRGPU_QUEUE_KIND_COPY;
	for (uint32_t i = 0; i < 3; ++i) {
		facts->queue_pools[i].max_queues = UINT32_MAX;
		facts->queue_pools[i].engine     = CRGPU_QUEUE_POOL_ENGINE_UNKNOWN;
	}

	CRGPU_FEATURES features = 0;
	// A layered pass needs the vertex shader to write
	// SV_RenderTargetArrayIndex, which is this capability.
	D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
	const bool have_options = SUCCEEDED(probe->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options)));
	if (have_options && options.VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation)
		features |= CRGPU_FEATURE_LAYERED_RENDERING;
	// DepthBiasClamp, IndependentBlendEnable, any ExecuteIndirect count and
	// StartInstanceLocation, TEXTURECUBEARRAY views, a direct queue's
	// timestamps, heaps of every kind, presenting, and geometry and
	// tessellation shaders: on every device of the minimum level.
	features |= CRGPU_FEATURE_DEPTH_BIAS_CLAMP | CRGPU_FEATURE_INDEPENDENT_BLEND | CRGPU_FEATURE_MULTI_DRAW_INDIRECT |
	            CRGPU_FEATURE_CUBE_ARRAY_VIEWS | CRGPU_FEATURE_PASS_TIMESTAMPS | CRGPU_FEATURE_MAPPABLE_HEAPS |
	            CRGPU_FEATURE_PRESENT | CRGPU_FEATURE_DRAW_INDIRECT_FIRST_INSTANCE |
	            CRGPU_FEATURE_GEOMETRY_SHADER | CRGPU_FEATURE_TESSELLATION;
	// The SRC1 blend factors, at every feature level (card S50).
	features |= CRGPU_FEATURE_DUAL_SOURCE_BLEND;
	// ExecuteIndirect's count buffer, in the base feature set (card S91).
	features |= CRGPU_FEATURE_DRAW_INDIRECT_COUNT;
	// IDXGIAdapter3::QueryVideoMemoryInfo, on every adapter (card S92).
	features |= CRGPU_FEATURE_MEMORY_BUDGET;
	// CRGPU_MEMORY_KIND_DEVICE_MAPPABLE is a custom heap in pool L0 that
	// the CPU can map, which holds a resource in any state only on a UMA
	// adapter.
	if (uma)
		features |= CRGPU_FEATURE_DEVICE_MAPPABLE_MEMORY;
	// Bindless binds CRGPU_BINDLESS_MAX_SLOTS_PER_CLASS storage images and
	// as many storage buffers in one table, more UAVs than tier 2 allows a
	// stage (64).
	if (have_options && options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3) {
		features |= CRGPU_FEATURE_BINDLESS;
		facts->bindless_max_sampled_images  = CRGPU_BINDLESS_MAX_SLOTS_PER_CLASS;
		facts->bindless_max_storage_images  = CRGPU_BINDLESS_MAX_SLOTS_PER_CLASS;
		facts->bindless_max_storage_buffers = CRGPU_BINDLESS_MAX_SLOTS_PER_CLASS;
	}
	D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
	if (SUCCEEDED(probe->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))) &&
	    options7.MeshShaderTier != D3D12_MESH_SHADER_TIER_NOT_SUPPORTED) {
		features |= CRGPU_FEATURE_MESH_SHADING;
		// D3D12 has no query for these: Shader Model 6.5 guarantees them on
		// every mesh shader tier.
		facts->mesh_max_output_vertices       = 256;
		facts->mesh_max_output_primitives     = 256;
		facts->mesh_max_workgroup_invocations = 128;
		// Amplification shaders come with every mesh shader tier (card
		// S93), their limits Shader Model 6.5's: a 16384-byte payload,
		// [numthreads] of at most 128, DispatchMesh's 2^22 groups.
		features |= CRGPU_FEATURE_TASK_SHADING;
		facts->task_max_payload_size          = 16384;
		facts->task_max_workgroup_invocations = 128;
		facts->task_max_mesh_workgroups       = 1u << 22;
	}
	D3D12_FEATURE_DATA_D3D12_OPTIONS2 options2 = {};
	const bool hasOptions2 = SUCCEEDED(probe->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS2, &options2, sizeof(options2)));
	if (hasOptions2 && options2.DepthBoundsTestSupported)
		features |= CRGPU_FEATURE_DEPTH_BOUNDS_TEST;
	// A depth resolve (card A4) by MIN or MAX: ResolveSubresourceRegion's
	// modes other than AVERAGE need programmable sample positions tier 2.
	// D3D12 has no sample-zero mode.
	if (hasOptions2 && options2.ProgrammableSamplePositionsTier >= D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_2)
		properties->depth_resolve_modes = CRGPU_RESOLVE_MODE_MIN | CRGPU_RESOLVE_MODE_MAX;
	// BC1 to BC7 are required at every feature level this backend lists
	// (12_0 and up, and 11_0 before them). D3D12 has no ASTC: DXGI_FORMAT
	// names none, so CRGPU_FEATURE_TEXTURE_COMPRESSION_ASTC_LDR is never set
	// and every ASTC image is refused by the create's feature check, before
	// the format reaches crgpu_d3d12_get_dxgi_format.
	features |= CRGPU_FEATURE_TEXTURE_COMPRESSION_BC;
	// Ray queries are DXR 1.1's inline tracing: raytracing tier 1.1. The
	// limits are D3D12's constants, which it has no query for.
	D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5 = {};
	if (SUCCEEDED(probe->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5))) &&
	    options5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1) {
		features |= CRGPU_FEATURE_RAY_QUERY;
		facts->ray_query_max_geometries           = D3D12_RAYTRACING_MAX_GEOMETRIES_PER_BOTTOM_LEVEL_ACCELERATION_STRUCTURE;
		facts->ray_query_max_instances            = D3D12_RAYTRACING_MAX_INSTANCES_PER_TOP_LEVEL_ACCELERATION_STRUCTURE;
		facts->ray_query_max_primitives           = D3D12_RAYTRACING_MAX_PRIMITIVES_PER_BOTTOM_LEVEL_ACCELERATION_STRUCTURE;
		facts->ray_query_scratch_offset_alignment = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
		// A placed structure is a placed buffer, which D3D12 places at
		// 64 KiB and covers in multiples of it.
		facts->ray_query_placement_alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
	}
	properties->supported_features = features;
	// Each named format's capabilities (card S51), on the probe.
	for (uint32_t value = 0; value <= CRGPU_FORMAT_ASTC_12X12_UNORM_SRGB; ++value) {
		const int32_t slot = crgpu___internal_format_index((CRGPU_FORMAT)value);
		if (slot >= 0)
			facts->format_capabilities[slot] = (uint16_t)crgpu_d3d12___format_capabilities(probe.Get(), (CRGPU_FORMAT)value);
	}
	// The probe is released here, as the ComPtr goes.
	return true;
}

static void crgpu_d3d12___destroy_adapters(crgpu_instance_d3d12 *instance) {
	for (uint32_t i = 0; i < instance->_adapter_count; ++i) {
		crgpu_adapter_d3d12 *adapter = instance->_adapters[i];
		if (!adapter)
			continue;
		CR_KILL(adapter);
		const CR_ALLOCATOR allocator = adapter->head.allocator;
		cr_string_free(&allocator, adapter->head.debug_name);
		adapter->~crgpu_adapter_d3d12();
		CR_DELETE(&allocator, crgpu_adapter_d3d12, adapter);
	}
	CR_DELETE_ARRAY(&instance->head.allocator, crgpu_adapter, instance->_adapters, instance->_adapter_count);
	instance->_adapters      = nullptr;
	instance->_adapter_count = 0;
}

// Lists the adapters DXGI gives, in its order, that a device of the minimum
// level can be made on: one probe device at a time, each released before
// the next. Software adapters (WARP) are listed too, marked.
static CR_RESULT crgpu_d3d12___list_adapters(crgpu_instance_d3d12 *instance) {
	const EQ_ALLOCATOR eq_allocator = cr_eq_allocator(&instance->head.allocator);
	eq::array<crgpu_adapter_d3d12 *> listed(&eq_allocator);
	Microsoft::WRL::ComPtr<IDXGIAdapter1> dxgi_adapter1;
	for (UINT index = 0; instance->_dxgi_factory->EnumAdapters1(index, &dxgi_adapter1) != DXGI_ERROR_NOT_FOUND; ++index) {
		Microsoft::WRL::ComPtr<IDXGIAdapter4> dxgi_adapter;
		if (!dxgi_adapter1 || FAILED(dxgi_adapter1.As(&dxgi_adapter)))
			continue;
		crgpu_adapter_d3d12 *adapter = CR_NEW(&instance->head.allocator, crgpu_adapter_d3d12);
		if (!adapter) {
			for (crgpu_adapter_d3d12 *made : listed) {
				made->~crgpu_adapter_d3d12();
				CR_DELETE(&instance->head.allocator, crgpu_adapter_d3d12, made);
			}
			return CR_RESULT_OUT_OF_MEMORY;
		}
		adapter                 = new (adapter) crgpu_adapter_d3d12();
		adapter->head.allocator = instance->head.allocator;
		CR_BIRTH(adapter);
		adapter->_instance      = instance;
		adapter->_dxgi_adapter  = dxgi_adapter;
		if (!crgpu_d3d12___read_adapter_facts(adapter)) {
			adapter->~crgpu_adapter_d3d12();
			CR_DELETE(&instance->head.allocator, crgpu_adapter_d3d12, adapter);
			continue;
		}
		if (listed.push(adapter) != EQ_SUCCESS) {
			adapter->~crgpu_adapter_d3d12();
			CR_DELETE(&instance->head.allocator, crgpu_adapter_d3d12, adapter);
			for (crgpu_adapter_d3d12 *made : listed) {
				made->~crgpu_adapter_d3d12();
				CR_DELETE(&instance->head.allocator, crgpu_adapter_d3d12, made);
			}
			return CR_RESULT_OUT_OF_MEMORY;
		}
	}
	if (listed.empty())
		return CR_SUCCESS;
	instance->_adapters = CR_NEW_ARRAY(&instance->head.allocator, crgpu_adapter, listed.size());
	if (!instance->_adapters) {
		for (crgpu_adapter_d3d12 *made : listed) {
			made->~crgpu_adapter_d3d12();
			CR_DELETE(&instance->head.allocator, crgpu_adapter_d3d12, made);
		}
		return CR_RESULT_OUT_OF_MEMORY;
	}
	for (size_t i = 0; i < listed.size(); ++i)
		instance->_adapters[i] = listed.data[i];
	instance->_adapter_count = (uint32_t)listed.size();
	return CR_SUCCESS;
}

extern "C" {

CR_RESULT crgpu_instance_create(
    const crgpu_instance_desc *desc,
    crgpu_instance *out_instance) {
	// NULL desc, its base, NULL out_instance (and *out_instance = NULL from
	// here on), its allocator.
	const CR_RESULT check_sr = crgpu___internal_check_instance_desc(desc, out_instance);
	if (check_sr != CR_SUCCESS)
		return check_sr;

	crgpu_instance_d3d12 *pResult = CR_NEW(desc->allocator, crgpu_instance_d3d12);
	if (!pResult)
		return CR_RESULT_OUT_OF_MEMORY;
	pResult                      = new (pResult) crgpu_instance_d3d12();
	pResult->head.allocator      = *desc->allocator;
	CR_BIRTH(pResult);
	CR_QUARANTINE_INIT(&pResult->_quarantine, &pResult->head.allocator);
	pResult->application_name    = desc->application_name;
	pResult->application_version = desc->application_version;
	pResult->engine_name         = desc->engine_name;
	pResult->engine_version      = desc->engine_version;
	pResult->_adapters           = nullptr;
	pResult->_adapter_count      = 0;

#ifdef _DEBUG
	// Before any device of the process, the adapters' probe devices included:
	// switching the layer on removes every device that already exists.
	Microsoft::WRL::ComPtr<ID3D12Debug1> d3dDebugController;
	if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&d3dDebugController)))) {
		d3dDebugController->EnableDebugLayer();
		printf("Enabled D3D12 Debug Interface Layer\r\n");
	}
#endif

	UINT dxgiFlags = 0;
#ifdef _DEBUG
	//dxgiFlags |= DXGI_CREATE_FACTORY_DEBUG;
#endif
	HRESULT hr = CreateDXGIFactory2(dxgiFlags, IID_PPV_ARGS(&pResult->_dxgi_factory));
	if (FAILED(hr)) {
		pResult->~crgpu_instance_d3d12();
		CR_DELETE(desc->allocator, crgpu_instance_d3d12, pResult);
		return CR_RESULT_GPU_DEVICE_ENUMERATION_FAILURE;
	}

	const CR_RESULT list_sr = crgpu_d3d12___list_adapters(pResult);
	if (list_sr != CR_SUCCESS) {
		pResult->~crgpu_instance_d3d12();
		CR_DELETE(desc->allocator, crgpu_instance_d3d12, pResult);
		return list_sr;
	}

	*out_instance = pResult;
	return CR_SUCCESS;
}

CR_RESULT crgpu_instance_destroy(crgpu_instance instance) {
	if (!instance)
		return CR_SUCCESS;
	if (CR_STALE(instance, "crgpu_instance_destroy", "instance"))
		return CR_SUCCESS;
	CR_KILL(instance);
	const CR_ALLOCATOR allocator = instance->head.allocator;
	crgpu_d3d12___destroy_adapters(instance);
	CR_QUARANTINE_RELEASE(&instance->_quarantine);
	cr_string_free(&allocator, instance->head.debug_name);
	instance->~crgpu_instance_d3d12();
	CR_DELETE(&allocator, crgpu_instance_d3d12, instance);
	return CR_SUCCESS;
}

CR_RESULT crgpu_adapter_enumerate(
    crgpu_instance instance,
    const crgpu_adapter **out_adapters,
    uint32_t *out_adapters_count) {
	if (!instance)
		return CR_RESULT_GPU_INVALID_INSTANCE;
	if (CR_STALE(instance, "crgpu_adapter_enumerate", "instance"))
		return CR_RESULT_GPU_INVALID_INSTANCE;
	if (!out_adapters)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!out_adapters_count)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_adapters       = instance->_adapters;
	*out_adapters_count = instance->_adapter_count;
	return CR_SUCCESS;
}

CR_RESULT crgpu_adapter_get_properties(
    crgpu_adapter adapter,
    CRGPU_ADAPTER_PROPERTIES *out_properties) {
	if (!adapter)
		return CR_RESULT_GPU_INVALID_ADAPTER;
	if (CR_STALE(adapter, "crgpu_adapter_get_properties", "adapter"))
		return CR_RESULT_GPU_INVALID_ADAPTER;
	return crgpu___internal_get_adapter_properties(&adapter->_facts, out_properties);
}

CR_RESULT crgpu_adapter_get_format_capabilities(
    crgpu_adapter adapter,
    CRGPU_FORMAT format,
    CRGPU_FORMAT_CAPABILITIES *out_flags) {
	if (!adapter)
		return CR_RESULT_GPU_INVALID_ADAPTER;
	if (CR_STALE(adapter, "crgpu_adapter_get_format_capabilities", "adapter"))
		return CR_RESULT_GPU_INVALID_ADAPTER;
	return crgpu___internal_get_format_capabilities(&adapter->_facts, format, out_flags);
}

CR_RESULT crgpu_adapter_supports_surface(
    crgpu_adapter adapter,
    crgpu_surface surface,
    bool *out_supported) {
	if (!adapter)
		return CR_RESULT_GPU_INVALID_ADAPTER;
	if (CR_STALE(adapter, "crgpu_adapter_supports_surface", "adapter"))
		return CR_RESULT_GPU_INVALID_ADAPTER;
	if (!surface)
		return CR_RESULT_GPU_INVALID_SURFACE;
	if (CR_STALE(surface, "crgpu_adapter_supports_surface", "surface"))
		return CR_RESULT_GPU_INVALID_SURFACE;
	if (!out_supported)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	// A DXGI swap chain presents a window from any adapter.
	*out_supported = (adapter->_facts.properties.supported_features & CRGPU_FEATURE_PRESENT) != 0;
	return CR_SUCCESS;
}

} // extern "C"

// ---------------------------------------------------------------------------
// Devices
// ---------------------------------------------------------------------------

static void crgpu_d3d12___destroy_queues(crgpu_device_d3d12 *device, crgpu_command_queue *queues, uint32_t count) {
	if (!queues)
		return;
	for (uint32_t i = 0; i < count; ++i) {
		crgpu_command_queue_d3d12 *queue = queues[i];
		if (!queue)
			continue;
		CR_KILL(queue);
		const CR_ALLOCATOR allocator = queue->head.allocator;
		cr_string_free(&allocator, queue->head.debug_name);
		queue->~crgpu_command_queue_d3d12();
		CR_DELETE(&allocator, crgpu_command_queue_d3d12, queue);
	}
	CR_DELETE_ARRAY(&device->head.allocator, crgpu_command_queue, queues, count);
}

// Makes [count] queues of [type] into a new array at [*out_queues]: all or
// none. Carrottus GPU sets no priority (crgpu.h): NORMAL, D3D12's own none.
static CR_RESULT crgpu_d3d12___create_queues(
    crgpu_device_d3d12 *device,
    D3D12_COMMAND_LIST_TYPE type,
    uint32_t count,
    crgpu_command_queue **out_queues) {
	*out_queues = nullptr;
	if (count == 0)
		return CR_SUCCESS;
	crgpu_command_queue *queues = CR_NEW_ARRAY_ZEROED(&device->head.allocator, crgpu_command_queue, count);
	if (!queues)
		return CR_RESULT_OUT_OF_MEMORY;
	D3D12_COMMAND_QUEUE_DESC desc = {};
	desc.Type                     = type;
	desc.Flags                    = D3D12_COMMAND_QUEUE_FLAG_NONE;
	desc.NodeMask                 = 1;
	desc.Priority                 = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
	for (uint32_t i = 0; i < count; ++i) {
		crgpu_command_queue_d3d12 *queue = CR_NEW(&device->head.allocator, crgpu_command_queue_d3d12);
		if (!queue) {
			crgpu_d3d12___destroy_queues(device, queues, count);
			return CR_RESULT_OUT_OF_MEMORY;
		}
		queue                 = new (queue) crgpu_command_queue_d3d12();
		queue->head.allocator = device->head.allocator;
		CR_BIRTH(queue);
		queue->_device        = device;
		queue->_scratch_lists = eq::array<ID3D12CommandList *>(&device->_eq_allocator);
		queues[i]             = queue;
		if (FAILED(device->_d3d_device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue->_d3d_cmd_queue)))) {
			crgpu_d3d12___destroy_queues(device, queues, count);
			return CR_RESULT_API_SPECIFIC_FAILURE;
		}
	}
	*out_queues = queues;
	return CR_SUCCESS;
}

// Releases [device] and everything it owns, and gives its adapter back.
// Every member is made or empty, so a device that failed part way is
// released too.
static void crgpu_d3d12___free_device(crgpu_device_d3d12 *device) {
#if _DEBUG
	// First: the callback's context is this name.
	crgpu_d3d12_unregister_debug_callback(device);
	cr_string_free(&device->head.allocator, device->_debug_callback_name);
	device->_debug_callback_name = nullptr;
#endif
	const CR_ALLOCATOR allocator = device->head.allocator;
	crgpu_d3d12___destroy_queues(device, device->_cmd_queues_direct, device->_cmd_queue_count_direct);
	crgpu_d3d12___destroy_queues(device, device->_cmd_queues_compute, device->_cmd_queue_count_compute);
	crgpu_d3d12___destroy_queues(device, device->_cmd_queues_copy, device->_cmd_queue_count_copy);
	if (crgpu_bindless_state_d3d12 *bindless = device->_bindless) {
		if (bindless->layout) {
			CR_KILL(bindless->layout);
			cr_string_free(&allocator, bindless->layout->head.debug_name);
		}
		CR_DELETE(&allocator, crgpu_descriptor_set_layout_d3d12, bindless->layout);
		bindless->~crgpu_bindless_state_d3d12();
		CR_DELETE(&allocator, crgpu_bindless_state_d3d12, bindless);
		device->_bindless = nullptr;
	}
	// Freed here rather than in their structs' destructors, which have no
	// allocator.
	eq_array_free(&device->_csv_heap.free_ranges);
	eq_array_free(&device->_sampler_heap.free_ranges);
	if (device->_tight_draw_signature)
		device->_tight_draw_signature->Release();
	if (device->_tight_draw_indexed_signature)
		device->_tight_draw_indexed_signature->Release();
	if (device->_dispatch_signature)
		device->_dispatch_signature->Release();
	for (size_t i = 0; i < device->_indirect_signatures.count; ++i)
		device->_indirect_signatures.data[i].signature->Release();
	eq_array_free(&device->_indirect_signatures);
	CR_QUARANTINE_RELEASE(&device->_quarantine);
	crgpu_adapter_d3d12 *adapter = device->_adapter;
	cr_string_free(&allocator, device->head.debug_name);
	CR_QUARANTINE_KEEP(quarantine, device);
	// The native device goes with the destructor, before the adapter is
	// free for another: D3D12 hands back a device still alive.
	device->~crgpu_device_d3d12();
	CR_RETIRE(quarantine, &allocator, crgpu_device_d3d12, device);
	adapter->_in_use.store(false);
}

extern "C" {

CR_RESULT crgpu_device_create(
    crgpu_adapter adapter,
    const crgpu_device_desc *desc,
    crgpu_device *out_device) {
	if (!adapter)
		return CR_RESULT_GPU_INVALID_ADAPTER;
	if (CR_STALE(adapter, "crgpu_device_create", "adapter"))
		return CR_RESULT_GPU_INVALID_ADAPTER;
	const CR_RESULT check_sr = crgpu___internal_check_device_desc(&adapter->_facts, desc, out_device);
	if (check_sr != CR_SUCCESS)
		return check_sr;
	// Last: one device per adapter at a time.
	if (adapter->_in_use.exchange(true))
		return CR_RESULT_GPU_ADAPTER_IN_USE;

	crgpu_device_d3d12 *device = CR_NEW(&adapter->head.allocator, crgpu_device_d3d12);
	if (!device) {
		adapter->_in_use.store(false);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	device                 = new (device) crgpu_device_d3d12();
	device->head.allocator = adapter->head.allocator;
	CR_BIRTH_IN(device, &adapter->_instance->_quarantine);
	CR_QUARANTINE_INIT(&device->_quarantine, &device->head.allocator);
	device->_eq_allocator  = cr_eq_allocator(&device->head.allocator);
	eq_array_init(&device->_csv_heap.free_ranges, &device->_eq_allocator);
	eq_array_init(&device->_sampler_heap.free_ranges, &device->_eq_allocator);
	eq_array_init(&device->_indirect_signatures, &device->_eq_allocator);
	device->_adapter = adapter;
	device->_features      = desc->required_features;
#if _DEBUG
	if (!crgpu___internal_live_init(&device->_live)) {
		crgpu_d3d12___free_device(device);
		return CR_RESULT_GENERAL_FAILURE;
	}
#endif

	CR_RESULT sr = CR_SUCCESS;
	if (FAILED(D3D12CreateDevice(adapter->_dxgi_adapter.Get(), crgpu_d3d12___minimum_feature_level, IID_PPV_ARGS(&device->_d3d_device))))
		sr = CR_RESULT_API_SPECIFIC_FAILURE;
#if _DEBUG
	if (sr == CR_SUCCESS && desc->debug_name) {
		device->_debug_callback_name = cr_string_copy(&device->head.allocator, desc->debug_name);
		if (!device->_debug_callback_name)
			sr = CR_RESULT_OUT_OF_MEMORY;
	}
	if (sr == CR_SUCCESS)
		crgpu_d3d12_register_debug_callback(device);
#endif
	if (sr == CR_SUCCESS)
		sr = crgpu_d3d12___create_queues(device, D3D12_COMMAND_LIST_TYPE_DIRECT, desc->direct_queue_count, &device->_cmd_queues_direct);
	if (sr == CR_SUCCESS) {
		device->_cmd_queue_count_direct = desc->direct_queue_count;
		sr = crgpu_d3d12___create_queues(device, D3D12_COMMAND_LIST_TYPE_COMPUTE, desc->compute_queue_count, &device->_cmd_queues_compute);
	}
	if (sr == CR_SUCCESS) {
		device->_cmd_queue_count_compute = desc->compute_queue_count;
		sr = crgpu_d3d12___create_queues(device, D3D12_COMMAND_LIST_TYPE_COPY, desc->copy_queue_count, &device->_cmd_queues_copy);
	}
	if (sr == CR_SUCCESS) {
		device->_cmd_queue_count_copy = desc->copy_queue_count;
		sr = crgpu_d3d12___create_shader_heaps(device, desc->max_descriptors, desc->max_samplers);
	}
	if (sr == CR_SUCCESS && (desc->required_features & CRGPU_FEATURE_BINDLESS))
		sr = crgpu_d3d12___create_bindless_state(device);
	if (sr == CR_SUCCESS) {
		device->_tight_draw_signature = crgpu_d3d12___create_indirect_signature(
		    device->_d3d_device.Get(), D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, sizeof(crgpu_draw_indirect_args));
		device->_tight_draw_indexed_signature = crgpu_d3d12___create_indirect_signature(
		    device->_d3d_device.Get(), D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED, sizeof(crgpu_draw_indexed_indirect_args));
		device->_dispatch_signature = crgpu_d3d12___create_indirect_signature(
		    device->_d3d_device.Get(), D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH, sizeof(crgpu_dispatch_indirect_args));
		if (!device->_tight_draw_signature || !device->_tight_draw_indexed_signature || !device->_dispatch_signature)
			sr = CR_RESULT_API_SPECIFIC_FAILURE;
	}
	if (sr == CR_SUCCESS && cr_debug_name_set(device, desc->debug_name) != CR_SUCCESS)
		sr = CR_RESULT_OUT_OF_MEMORY;
	if (sr != CR_SUCCESS) {
#if _DEBUG
		crgpu___internal_live_destroy(&device->_live);
#endif
		crgpu_d3d12___free_device(device);
		return sr;
	}

	*out_device = device;
	return CR_SUCCESS;
}

void crgpu_device_destroy(crgpu_device device) {
	if (!device)
		return;
	if (CR_STALE(device, "crgpu_device_destroy", "device"))
		return;
#if _DEBUG
	crgpu___internal_live_check_none(&device->_live, device->head.debug_name);
	crgpu___internal_live_destroy(&device->_live);
#endif
	CR_KILL(device);
	crgpu_d3d12___free_device(device);
}

crgpu_adapter crgpu_device_get_adapter(crgpu_device device) {
	if (!device) return nullptr;
	if (CR_STALE(device, "crgpu_device_get_adapter", "device")) return nullptr;
	return device->_adapter;
}

CRGPU_FEATURES crgpu_device_get_features(crgpu_device device) {
	if (!device) return 0;
	if (CR_STALE(device, "crgpu_device_get_features", "device")) return 0;
	return device->_features;
}

CR_RESULT crgpu_device_get_memory_budget(
    crgpu_device device,
    CRGPU_MEMORY_BUDGET *out_budget) {
	if (!device) return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_device_get_memory_budget", "device")) return CR_RESULT_GPU_INVALID_DEVICE;
	const CR_RESULT check = crgpu___internal_check_memory_budget(device->_features, out_budget);
	if (check != CR_SUCCESS) return check;
	// Node 0: every device is made with one node mask (linked adapters are
	// not exposed). Each group read into the stack, local then non-local;
	// DXGI's adapter calls are safe from any thread (the header's Thread:
	// line). The HRESULT of a failure goes to S10's message callback once
	// Carrottus GPU has it.
	DXGI_QUERY_VIDEO_MEMORY_INFO local     = {};
	DXGI_QUERY_VIDEO_MEMORY_INFO non_local = {};
	IDXGIAdapter4 *adapter                 = device->_adapter->_dxgi_adapter.Get();
	HRESULT hr                             = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local);
	if (SUCCEEDED(hr))
		hr = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &non_local);
	if (hr == DXGI_ERROR_DEVICE_REMOVED) return CR_RESULT_GPU_DEVICE_LOST;
	if (FAILED(hr)) return CR_RESULT_API_SPECIFIC_FAILURE;
	CRGPU_MEMORY_BUDGET read = {};
	read.local_budget        = local.Budget;
	read.local_usage         = local.CurrentUsage;
	read.non_local_budget    = non_local.Budget;
	read.non_local_usage     = non_local.CurrentUsage;
	crgpu___internal_put_memory_budget(out_budget, &read);
	return CR_SUCCESS;
}

CRGPU_NATIVE_API crgpu_instance_get_native_gpu_api(crgpu_instance instance) {
	if (!instance) return CRGPU_NATIVE_API_NONE;
	if (CR_STALE(instance, "crgpu_instance_get_native_gpu_api", "instance")) return CRGPU_NATIVE_API_NONE;
	return CRGPU_NATIVE_API_D3D12;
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
	crgpu_surface_d3d12 *pResult =
	    CR_NEW_ZEROED(&instance->head.allocator, crgpu_surface_d3d12);
	if (!pResult)
		return CR_RESULT_OUT_OF_MEMORY;
	pResult->head.allocator = instance->head.allocator;
	CR_BIRTH_IN(pResult, &instance->_quarantine);
	pResult->_hwnd          = (HWND)window_handle;
	pResult->_instance      = instance;
	*out_surface            = pResult;
	return CR_SUCCESS;
}
void crgpu_surface_destroy(crgpu_surface surface) {
	if (!surface)
		return;
	if (CR_STALE(surface, "crgpu_surface_destroy", "surface"))
		return;
	CR_KILL(surface);
	const CR_ALLOCATOR allocator = surface->head.allocator;
	cr_string_free(&allocator, surface->head.debug_name);
	CR_RETIRE(CR_QUARANTINE_OF(surface), &allocator, crgpu_surface_d3d12, surface);
}
}

#endif
