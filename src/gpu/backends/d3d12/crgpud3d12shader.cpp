
#if CRGPU_COMPILE_D3D12_API

#include "crgpu_d3d12_natives.h"
#include "crgpud3d12.hpp"
#include "../../crgpushared.h"

#include "../../../crstructbase.h"

#include <cassert>

// CRGPU_BLEND_FACTOR as D3D12_BLEND. In an alpha slot (SrcBlendAlpha,
// DestBlendAlpha), where D3D12 takes no *_COLOR factor, a *_COLOR factor is
// written as its *_ALPHA twin: the factor Vulkan and Metal apply to alpha
// for the same value (card S50, Q4 a), so one value means one thing on
// every backend.
static D3D12_BLEND crgpu_d3d12_blend_factor(CRGPU_BLEND_FACTOR f, bool alpha_slot) {
	switch (f) {
	case CRGPU_BLEND_FACTOR_ZERO:
		return D3D12_BLEND_ZERO;
	case CRGPU_BLEND_FACTOR_ONE:
		return D3D12_BLEND_ONE;
	case CRGPU_BLEND_FACTOR_SRC_ALPHA:
		return D3D12_BLEND_SRC_ALPHA;
	case CRGPU_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:
		return D3D12_BLEND_INV_SRC_ALPHA;
	case CRGPU_BLEND_FACTOR_DST_ALPHA:
		return D3D12_BLEND_DEST_ALPHA;
	case CRGPU_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:
		return D3D12_BLEND_INV_DEST_ALPHA;
	case CRGPU_BLEND_FACTOR_SRC_COLOR:
		return alpha_slot ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_SRC_COLOR;
	case CRGPU_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:
		return alpha_slot ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_INV_SRC_COLOR;
	case CRGPU_BLEND_FACTOR_DST_COLOR:
		return alpha_slot ? D3D12_BLEND_DEST_ALPHA : D3D12_BLEND_DEST_COLOR;
	case CRGPU_BLEND_FACTOR_ONE_MINUS_DST_COLOR:
		return alpha_slot ? D3D12_BLEND_INV_DEST_ALPHA : D3D12_BLEND_INV_DEST_COLOR;
	case CRGPU_BLEND_FACTOR_SRC1_COLOR:
		return alpha_slot ? D3D12_BLEND_SRC1_ALPHA : D3D12_BLEND_SRC1_COLOR;
	case CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR:
		return alpha_slot ? D3D12_BLEND_INV_SRC1_ALPHA : D3D12_BLEND_INV_SRC1_COLOR;
	case CRGPU_BLEND_FACTOR_SRC1_ALPHA:
		return D3D12_BLEND_SRC1_ALPHA;
	case CRGPU_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA:
		return D3D12_BLEND_INV_SRC1_ALPHA;
	default:
		// crgpu___internal_check_pipeline_outputs() refused every other value.
		assert(!"crgpud3d12: a blend factor the checks let through");
		return D3D12_BLEND_ZERO;
	}
}

// The blend state of [desc]: a render target for each colour attachment.
// IndependentBlendEnable only when they differ, which every D3D12 device
// allows (CRGPU_DEVICE_PROPERTIES::independent_blend). A disabled
// attachment's factors and ops are ignored (crgpu_blend_attachment_desc),
// so its target, and target 0 with no colour attachment, is written as
// D3D12's own default blend state (BlendEnable FALSE, ONE, ZERO, ADD), a
// value the API ignores: nothing the caller left there reaches D3D12.
// The pipeline's depth and stencil state. CRGPU_COMPARE_OP plus one is
// D3D12_COMPARISON_FUNC, CRGPU_STENCIL_OP is D3D12_STENCIL_OP (card A5); one
// read mask, one write mask and one reference (OMSetStencilRef) for both
// faces, as crgpu.h has it. [desc] is the caller's, its chain checked.
static D3D12_DEPTH_STENCIL_DESC crgpu_d3d12___depth_stencil_desc(const crgpu_graphics_pipeline_desc *desc) {
	const crgpu_graphics_pipeline_stencil_desc *stencil         = nullptr;
	const crgpu_graphics_pipeline_multisample_desc *multisample = nullptr;
	const crgpu_graphics_pipeline_color_write_desc *color_write = nullptr;
	(void)crgpu___internal_graphics_pipeline_chain(desc, &stencil, &multisample, &color_write);
	D3D12_DEPTH_STENCILOP_DESC noOp = {
	    D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
	    D3D12_COMPARISON_FUNC_ALWAYS};
	D3D12_DEPTH_STENCIL_DESC dsDesc = {};
	dsDesc.DepthEnable              = desc->depth_test_enable ? TRUE : FALSE;
	dsDesc.DepthWriteMask           = desc->depth_write_enable
	                                      ? D3D12_DEPTH_WRITE_MASK_ALL
	                                      : D3D12_DEPTH_WRITE_MASK_ZERO;
	dsDesc.DepthFunc                = (D3D12_COMPARISON_FUNC)(desc->depth_compare_op + 1);
	dsDesc.StencilEnable            = stencil ? TRUE : FALSE;
	dsDesc.StencilReadMask          = stencil ? stencil->read_mask : D3D12_DEFAULT_STENCIL_READ_MASK;
	dsDesc.StencilWriteMask         = stencil ? stencil->write_mask : D3D12_DEFAULT_STENCIL_WRITE_MASK;
	dsDesc.FrontFace                = noOp;
	dsDesc.BackFace                 = noOp;
	if (stencil) {
		const crgpu_stencil_face_desc *faces[2] = {&stencil->front, &stencil->back};
		D3D12_DEPTH_STENCILOP_DESC *out[2]      = {&dsDesc.FrontFace, &dsDesc.BackFace};
		for (int f = 0; f < 2; ++f) {
			out[f]->StencilFailOp      = (D3D12_STENCIL_OP)faces[f]->fail_op;
			out[f]->StencilDepthFailOp = (D3D12_STENCIL_OP)faces[f]->depth_fail_op;
			out[f]->StencilPassOp      = (D3D12_STENCIL_OP)faces[f]->pass_op;
			out[f]->StencilFunc        = (D3D12_COMPARISON_FUNC)(faces[f]->compare_op + 1);
		}
	}
	return dsDesc;
}

// The pipeline's chained crgpu_graphics_pipeline_multisample_desc (card
// A4), or nullptr. [desc]'s chain has been checked.
static const crgpu_graphics_pipeline_multisample_desc *crgpu_d3d12___multisample(const crgpu_graphics_pipeline_desc *desc) {
	const crgpu_graphics_pipeline_stencil_desc *stencil         = nullptr;
	const crgpu_graphics_pipeline_multisample_desc *multisample = nullptr;
	const crgpu_graphics_pipeline_color_write_desc *color_write = nullptr;
	(void)crgpu___internal_graphics_pipeline_chain(desc, &stencil, &multisample, &color_write);
	return multisample;
}

// The pipeline's chained crgpu_graphics_pipeline_color_write_desc (card
// S89), or nullptr. [desc]'s chain has been checked.
static const crgpu_graphics_pipeline_color_write_desc *crgpu_d3d12___color_write(const crgpu_graphics_pipeline_desc *desc) {
	const crgpu_graphics_pipeline_stencil_desc *stencil         = nullptr;
	const crgpu_graphics_pipeline_multisample_desc *multisample = nullptr;
	const crgpu_graphics_pipeline_color_write_desc *color_write = nullptr;
	(void)crgpu___internal_graphics_pipeline_chain(desc, &stencil, &multisample, &color_write);
	return color_write;
}

// The pipeline's sample count, quality 0 (card A4): 1 without a chained
// multisample desc.
static DXGI_SAMPLE_DESC crgpu_d3d12___sample_desc(const crgpu_graphics_pipeline_desc *desc) {
	const crgpu_graphics_pipeline_multisample_desc *multisample = crgpu_d3d12___multisample(desc);
	DXGI_SAMPLE_DESC sampleDesc                                 = {1, 0};
	if (multisample)
		sampleDesc.Count = (UINT)multisample->sample_count;
	return sampleDesc;
}

static D3D12_BLEND_DESC crgpu_d3d12___blend_desc(const crgpu_graphics_pipeline_desc *desc) {
	const crgpu_graphics_pipeline_multisample_desc *multisample = crgpu_d3d12___multisample(desc);
	const crgpu_graphics_pipeline_color_write_desc *color_write = crgpu_d3d12___color_write(desc);
	D3D12_BLEND_DESC blendDesc       = {};
	blendDesc.AlphaToCoverageEnable  = multisample && multisample->alpha_to_coverage ? TRUE : FALSE;
	blendDesc.IndependentBlendEnable = FALSE;
	// The write masks too (card S89): with IndependentBlendEnable FALSE only
	// RenderTarget[0], its mask included, is read for every target.
	for (uint32_t i = 1; i < desc->color_attachment_count; ++i)
		if (!crgpu___internal_blend_attachments_equal(&desc->blend_attachments[0], &desc->blend_attachments[i]) ||
		    crgpu___internal_color_write_mask(color_write, 0) != crgpu___internal_color_write_mask(color_write, i))
			blendDesc.IndependentBlendEnable = TRUE;
	// With none, target 0 still has a valid state, unused.
	const uint32_t count = desc->color_attachment_count ? desc->color_attachment_count : 1;
	for (uint32_t i = 0; i < count; ++i) {
		const crgpu_blend_attachment_desc &ba = desc->blend_attachments[i];
		D3D12_RENDER_TARGET_BLEND_DESC &rt      = blendDesc.RenderTarget[i];
		const bool enabled                      = i < desc->color_attachment_count && ba.blend_enable;
		rt.BlendEnable                          = enabled ? TRUE : FALSE;
		rt.LogicOpEnable                        = FALSE;
		rt.SrcBlend                             = D3D12_BLEND_ONE;
		rt.DestBlend                            = D3D12_BLEND_ZERO;
		rt.BlendOp                              = D3D12_BLEND_OP_ADD;
		rt.SrcBlendAlpha                        = D3D12_BLEND_ONE;
		rt.DestBlendAlpha                       = D3D12_BLEND_ZERO;
		rt.BlendOpAlpha                         = D3D12_BLEND_OP_ADD;
		if (enabled) {
			// CRGPU blend op + 1 == D3D12_BLEND_OP; every op was checked.
			rt.SrcBlend       = crgpu_d3d12_blend_factor(ba.src_color_blend_factor, false);
			rt.DestBlend      = crgpu_d3d12_blend_factor(ba.dst_color_blend_factor, false);
			rt.BlendOp        = (D3D12_BLEND_OP)(ba.color_blend_op + 1);
			rt.SrcBlendAlpha  = crgpu_d3d12_blend_factor(ba.src_alpha_blend_factor, true);
			rt.DestBlendAlpha = crgpu_d3d12_blend_factor(ba.dst_alpha_blend_factor, true);
			rt.BlendOpAlpha   = (D3D12_BLEND_OP)(ba.alpha_blend_op + 1);
		}
		rt.LogicOp               = D3D12_LOGIC_OP_NOOP;
		// CRGPU_COLOR_WRITE_* is D3D12_COLOR_WRITE_ENABLE's bits (card S89);
		// target 0 with no colour attachment keeps every channel, unused.
		rt.RenderTargetWriteMask = i < desc->color_attachment_count ? (UINT8)crgpu___internal_color_write_mask(color_write, i)
		                                                            : (UINT8)D3D12_COLOR_WRITE_ENABLE_ALL;
	}
	return blendDesc;
}

static D3D_PRIMITIVE_TOPOLOGY crgpu_d3d12_primitive_topology(
    CRGPU_PRIMITIVE_TOPOLOGY t, uint32_t patch_points) {
	switch (t) {
	case CRGPU_PRIMITIVE_TOPOLOGY_POINT_LIST:
		return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
	case CRGPU_PRIMITIVE_TOPOLOGY_LINE_LIST:
		return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
	case CRGPU_PRIMITIVE_TOPOLOGY_LINE_STRIP:
		return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
	case CRGPU_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP:
		return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
	case CRGPU_PRIMITIVE_TOPOLOGY_PATCH_LIST: {
		uint32_t n = patch_points ? patch_points : 3;
		return (
		    D3D_PRIMITIVE_TOPOLOGY)(D3D_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST -
		                            1 + n);
	}
	default:
		return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	}
}

static D3D12_PRIMITIVE_TOPOLOGY_TYPE
crgpu_d3d12_primitive_topology_type(CRGPU_PRIMITIVE_TOPOLOGY t) {
	switch (t) {
	case CRGPU_PRIMITIVE_TOPOLOGY_POINT_LIST:
		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
	case CRGPU_PRIMITIVE_TOPOLOGY_LINE_LIST:
	case CRGPU_PRIMITIVE_TOPOLOGY_LINE_STRIP:
		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
	case CRGPU_PRIMITIVE_TOPOLOGY_PATCH_LIST:
		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
	default:
		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	}
}

// Builds and creates a root signature from descriptor set layouts and push
// constant ranges, and says in [out_layout] where each set's tables and the
// push constants were put. Push constants are mapped to b0 in a space past
// every set's (see below).
//
// A descriptor table reads from one descriptor heap, and CBV/SRV/UAV
// descriptors and samplers live in heaps of different types, so a set gets
// one table per heap it uses: CBV/SRV/UAV first, then samplers, in set
// order. A COMBINED_IMAGE_SAMPLER binding is in both: its SRV range and its
// sampler range have the same register number (SPIRV-Cross emits t<n> and
// s<n> for it). A set with no descriptors gets no table.
//
// A binding with immutable samplers (card S90) has no sampler range: its
// samplers are static samplers, the layout's descs with RegisterSpace the
// set's index, gathered into an array from [allocator] for the call
// (E_OUTOFMEMORY if it can't be had). Version 1 root signatures, as for
// everything else here: the three border colours are its own.
static HRESULT crgpu_d3d12_build_root_signature(
    crgpu_device_d3d12 *owner,
    uint32_t set_count,
    void *const *set_layouts,
    uint32_t pc_range_count,
    const crgpu_push_constant_range_desc *pc_ranges,
    D3D12_ROOT_SIGNATURE_FLAGS flags,
    ID3D12RootSignature **out_sig,
    crgpu_d3d12_root_layout *out_layout) {
	const CR_ALLOCATOR *allocator = &owner->head.allocator;
	ID3D12Device *device          = owner->_d3d_device.Get();
	if (set_count > CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS)
		return E_INVALIDARG;

	D3D12_DESCRIPTOR_RANGE
	csv_ranges[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS]
	          [CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
	D3D12_DESCRIPTOR_RANGE
	sampler_ranges[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS]
	              [CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET];
	uint32_t csv_counts[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS]     = {};
	uint32_t sampler_counts[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS] = {};

	for (uint32_t s = 0; s < set_count; ++s) {
		auto *layout = (crgpu_descriptor_set_layout_d3d12 *)set_layouts[s];
		if (!layout)
			continue;
		for (uint32_t b = 0; b < layout->_desc.binding_count; ++b) {
			const auto &bind = layout->_desc.bindings[b];
			bool has_csv     = true;
			bool has_sampler = false;
			D3D12_DESCRIPTOR_RANGE_TYPE rt;
			switch (bind.descriptor_type) {
			case CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
				rt = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
				break;
			case CRGPU_DESCRIPTOR_TYPE_STORAGE_BUFFER:
			case CRGPU_DESCRIPTOR_TYPE_STORAGE_IMAGE:
				rt = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
				break;
			case CRGPU_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
			case CRGPU_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE:
				rt = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
				break;
			case CRGPU_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
				rt          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
				has_sampler = !crgpu___internal_is_immutable(&layout->_immutable, bind.binding);
				break;
			case CRGPU_DESCRIPTOR_TYPE_SAMPLER:
				// Static samplers, below, for a binding with immutable ones.
				if (crgpu___internal_is_immutable(&layout->_immutable, bind.binding))
					continue;
				rt          = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
				has_csv     = false;
				has_sampler = true;
				break;
			case CRGPU_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
				// A root constant buffer view of its own, below (card A3).
				continue;
			default:
				continue;
			}

			// Ranges are appended in binding order, the same order
			// crgpu_descriptor_set_layout_create lays out each heap's
			// slots in, so OFFSET_APPEND lands on the same slots.
			D3D12_DESCRIPTOR_RANGE range;
			range.NumDescriptors                    = bind.count ? bind.count : 1;
			range.BaseShaderRegister                = bind.binding;
			range.RegisterSpace                     = s;
			range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
			if (has_csv) {
				range.RangeType                = rt;
				csv_ranges[s][csv_counts[s]++] = range;
			}
			if (has_sampler) {
				range.RangeType                        = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
				sampler_ranges[s][sampler_counts[s]++] = range;
			}
		}
	}

	// At most two tables per set, a root view for each dynamic uniform
	// buffer, and the push constants.
	D3D12_ROOT_PARAMETER params[2 * CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS + CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS * CRGPU_MAX_DESCRIPTOR_BINDINGS_PER_SET + 1];
	uint32_t param_count = 0;
	crgpu_d3d12_root_layout root_layout;
	for (uint32_t s = 0; s < CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS; ++s) {
		root_layout.cbv_srv_uav_param[s] = CRGPU_D3D12_NO_ROOT_PARAMETER;
		root_layout.sampler_param[s]     = CRGPU_D3D12_NO_ROOT_PARAMETER;
		root_layout.dynamic_param[s]     = CRGPU_D3D12_NO_ROOT_PARAMETER;
	}
	root_layout.push_constant_param = CRGPU_D3D12_NO_ROOT_PARAMETER;

	for (uint32_t s = 0; s < set_count; ++s) {
		if (csv_counts[s]) {
			root_layout.cbv_srv_uav_param[s]                        = param_count;
			params[param_count].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			params[param_count].DescriptorTable.NumDescriptorRanges = csv_counts[s];
			params[param_count].DescriptorTable.pDescriptorRanges   = csv_ranges[s];
			params[param_count].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_ALL;
			++param_count;
		}
		if (sampler_counts[s]) {
			root_layout.sampler_param[s]                            = param_count;
			params[param_count].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			params[param_count].DescriptorTable.NumDescriptorRanges = sampler_counts[s];
			params[param_count].DescriptorTable.pDescriptorRanges   = sampler_ranges[s];
			params[param_count].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_ALL;
			++param_count;
		}
	}

	// Each set's dynamic uniform buffers (card A3): a root constant buffer
	// view each, b<binding> of space <set>, in increasing binding number, so
	// a bind sets them from dynamic_param[s] on.
	for (uint32_t s = 0; s < set_count; ++s) {
		auto *layout = (crgpu_descriptor_set_layout_d3d12 *)set_layouts[s];
		if (!layout || !layout->_dynamic.count)
			continue;
		root_layout.dynamic_param[s] = param_count;
		for (uint32_t k = 0; k < layout->_dynamic.count; ++k) {
			params[param_count].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
			params[param_count].Descriptor.ShaderRegister = layout->_dynamic.bindings[k];
			params[param_count].Descriptor.RegisterSpace  = s;
			params[param_count].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;
			++param_count;
		}
	}

	uint32_t total_pc_words = 0;
	for (uint32_t p = 0; p < pc_range_count; ++p) {
		uint32_t end = (pc_ranges[p].offset + pc_ranges[p].size + 3) / 4;
		if (end > total_pc_words)
			total_pc_words = end;
	}

	if (total_pc_words > 0) {
		root_layout.push_constant_param = param_count;
		params[param_count].ParameterType =
		    D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		params[param_count].Constants.ShaderRegister = 0; // b0
		// Descriptor sets occupy space0..space(set_count-1) (RegisterSpace = s
		// above), so a hardcoded space1 only avoided collision when a
		// pipeline used exactly one descriptor set -- with two or more (the
		// first real case: a mesh shader's data in set 0 and its globals
		// in set 1), push constants at space1 collided directly with set 1's
		// own bindings. CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS is always at
		// least one past the highest space any actual set can use, so it's
		// collision-free regardless of set_count -- this has to match
		// set_root_constant_layouts' rc.space in crgpu_shader_module_create
		// exactly, since that's what the cross-compiled HLSL actually
		// expects.
		params[param_count].Constants.RegisterSpace = CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS;
		params[param_count].Constants.Num32BitValues = total_pc_words;
		params[param_count].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
		++param_count;
	}

	// Every set's static samplers (card S90), its index their space. More
	// than D3D12 takes in one root signature is the serializer's failure.
	uint32_t static_count = 0;
	for (uint32_t s = 0; s < set_count; ++s) {
		auto *layout = (crgpu_descriptor_set_layout_d3d12 *)set_layouts[s];
		if (layout)
			static_count += layout->_static_sampler_count;
	}
	D3D12_STATIC_SAMPLER_DESC *static_samplers = nullptr;
	if (static_count) {
		static_samplers = CR_NEW_ARRAY(allocator, D3D12_STATIC_SAMPLER_DESC, static_count);
		if (!static_samplers)
			return E_OUTOFMEMORY;
		uint32_t at = 0;
		for (uint32_t s = 0; s < set_count; ++s) {
			auto *layout = (crgpu_descriptor_set_layout_d3d12 *)set_layouts[s];
			if (!layout)
				continue;
			for (uint32_t k = 0; k < layout->_static_sampler_count; ++k, ++at) {
				static_samplers[at]               = layout->_static_samplers[k];
				static_samplers[at].RegisterSpace = s;
			}
		}
	}

	D3D12_ROOT_SIGNATURE_DESC sigDesc = {};
	sigDesc.NumParameters             = param_count;
	sigDesc.pParameters               = params;
	sigDesc.NumStaticSamplers         = static_count;
	sigDesc.pStaticSamplers           = static_samplers;
	sigDesc.Flags                     = flags;

	Microsoft::WRL::ComPtr<ID3DBlob> sig_blob;
	Microsoft::WRL::ComPtr<ID3DBlob> error_blob;
	HRESULT hr;
	{
		std::lock_guard<std::mutex> serializing(owner->_serialize_mutex);
		hr = D3D12SerializeRootSignature(
		    &sigDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sig_blob, &error_blob);
	}
	if (static_samplers)
		CR_DELETE_ARRAY(allocator, D3D12_STATIC_SAMPLER_DESC, static_samplers, static_count);
	if (FAILED(hr)) {
		// D3D12SerializeRootSignature reports the actual reason through
		// error_blob, not the D3D12 debug layer/ID3D12InfoQueue -- without
		// printing it, a failure here is silent (no debug-layer message at
		// all), unlike every other failure path in this file.
		if (error_blob)
			printf("crgpu: D3D12SerializeRootSignature failed: %s\n",
			    (const char *)error_blob->GetBufferPointer());
		else
			printf("crgpu: D3D12SerializeRootSignature failed: hr=0x%08lx\n", (unsigned long)hr);
		return hr;
	}

	hr = device->CreateRootSignature(
	    0, sig_blob->GetBufferPointer(), sig_blob->GetBufferSize(),
	    IID_PPV_ARGS(out_sig));
	if (SUCCEEDED(hr))
		*out_layout = root_layout;
	return hr;
}

// ---------------------------------------------------------------------------
// CRGPU_EXT_MESH_SHADING - mesh pipeline creation.
//
// A mesh pipeline has no input-assembler/vertex-fetch stage at all, so it
// can't go through CreateGraphicsPipelineState's D3D12_GRAPHICS_PIPELINE_STATE_DESC
// (which hard-requires an InputLayout/PrimitiveTopologyType shaped around
// IA). It must go through CreatePipelineState's generic
// D3D12_PIPELINE_STATE_STREAM_DESC instead. The vendored d3dx12.h predates
// Microsoft's own CD3DX12_PIPELINE_STATE_STREAM_MS/_AS typedefs and
// CD3DX12_MESH_SHADER_PIPELINE_STATE_DESC helper (see carrottus/CLAUDE.md's
// D3D12 backend-status note) - rather than patch that vendored, third-party
// file, the two missing subobject typedefs are built here from its
// already-present generic CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT template,
// the exact mechanism Microsoft's own typedefs use internally. Every other
// subobject below (BLEND_DESC, RASTERIZER, DEPTH_STENCIL, ...) already
// exists in the vendored file and is reused as-is.
// ---------------------------------------------------------------------------

typedef CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT<
    D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS>
    CD3DX12_PIPELINE_STATE_STREAM_AS;
typedef CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT<
    D3D12_SHADER_BYTECODE, D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS>
    CD3DX12_PIPELINE_STATE_STREAM_MS;

struct crgpu_d3d12_mesh_pipeline_stream {
	CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE pRootSignature;
	CD3DX12_PIPELINE_STATE_STREAM_AS AS;
	CD3DX12_PIPELINE_STATE_STREAM_MS MS;
	CD3DX12_PIPELINE_STATE_STREAM_PS PS;
	CD3DX12_PIPELINE_STATE_STREAM_BLEND_DESC BlendState;
	CD3DX12_PIPELINE_STATE_STREAM_SAMPLE_MASK SampleMask;
	CD3DX12_PIPELINE_STATE_STREAM_RASTERIZER RasterizerState;
	CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL1 DepthStencilState;
	CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL_FORMAT DSVFormat;
	CD3DX12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS RTVFormats;
	CD3DX12_PIPELINE_STATE_STREAM_SAMPLE_DESC SampleDesc;
	CD3DX12_PIPELINE_STATE_STREAM_PRIMITIVE_TOPOLOGY PrimitiveTopologyType;
};

// Takes ownership of pResult on both success and failure (releases it on
// failure, hands it to *out_pipeline on success) - matches every other
// pipeline-creation path in this file. Called only after
// crgpu_graphics_pipeline_create has already built pResult's root
// signature with the mesh-appropriate flags.
static CR_RESULT crgpu_d3d12___create_mesh_shader_pipeline(
    crgpu_device device,
    const crgpu_graphics_pipeline_desc *desc,
    crgpu_shader_pipeline_d3d12 *pResult,
    crgpu_graphics_pipeline *out_pipeline) {

	D3D12_RASTERIZER_DESC rastDesc = {};
	rastDesc.FillMode =
	    desc->wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
	rastDesc.CullMode              = (D3D12_CULL_MODE)(desc->cull_mode + 1);
	rastDesc.FrontCounterClockwise = desc->front_face_ccw ? TRUE : FALSE;
	rastDesc.DepthBias             = desc->depth_bias_constant;
	rastDesc.DepthBiasClamp        = desc->depth_bias_clamp;
	rastDesc.SlopeScaledDepthBias  = desc->depth_bias_slope;
	rastDesc.DepthClipEnable       = TRUE;
	rastDesc.MultisampleEnable     = FALSE;
	rastDesc.AntialiasedLineEnable = FALSE;
	rastDesc.ForcedSampleCount     = 0;
	rastDesc.ConservativeRaster    = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

	const D3D12_DEPTH_STENCIL_DESC dsDesc = crgpu_d3d12___depth_stencil_desc(desc);

	// Blend, one target for each colour attachment.
	const D3D12_BLEND_DESC blendDesc = crgpu_d3d12___blend_desc(desc);

	D3D12_RT_FORMAT_ARRAY rtvFormats = {};
	rtvFormats.NumRenderTargets = desc->color_attachment_count;
	for (uint32_t i = 0; i < desc->color_attachment_count; ++i)
		rtvFormats.RTFormats[i] = crgpu_d3d12_get_dxgi_format(desc->color_attachment_formats[i]);

	crgpu_d3d12_mesh_pipeline_stream stream = {};
	stream.pRootSignature = pResult->_d3d_root_signature.Get();
	if (desc->task_module) {
		stream.AS = D3D12_SHADER_BYTECODE{
		    desc->task_module->_desc.code,
		    (SIZE_T)desc->task_module->_desc.code_size};
	}
	stream.MS = D3D12_SHADER_BYTECODE{
	    desc->mesh_module->_desc.code,
	    (SIZE_T)desc->mesh_module->_desc.code_size};
	if (desc->fragment_module) {
		stream.PS = D3D12_SHADER_BYTECODE{
		    desc->fragment_module->_desc.code,
		    (SIZE_T)desc->fragment_module->_desc.code_size};
	}
	stream.BlendState        = CD3DX12_BLEND_DESC(blendDesc);
	stream.SampleMask        = UINT_MAX;
	stream.RasterizerState   = CD3DX12_RASTERIZER_DESC(rastDesc);
	CD3DX12_DEPTH_STENCIL_DESC1 meshDsDesc1(dsDesc);
	// Only on a device created with the feature: without it the pipeline
	// behaves as if the test were off (crgpu.h).
	meshDsDesc1.DepthBoundsTestEnable =
	    desc->depth_bounds_test_enable && (pResult->_device->_features & CRGPU_FEATURE_DEPTH_BOUNDS_TEST) ? TRUE : FALSE;
	stream.DepthStencilState = meshDsDesc1;
	stream.DSVFormat         = (desc->depth_format != CRGPU_FORMAT_UNKNOWN)
	                               ? crgpu_d3d12_get_dxgi_format(desc->depth_format)
	                               : DXGI_FORMAT_UNKNOWN;
	stream.RTVFormats             = rtvFormats;
	stream.SampleDesc             = crgpu_d3d12___sample_desc(desc);
	stream.PrimitiveTopologyType =
	    crgpu_d3d12_primitive_topology_type(desc->primitive_topology);

	D3D12_PIPELINE_STATE_STREAM_DESC streamDesc = {};
	streamDesc.SizeInBytes                  = sizeof(stream);
	streamDesc.pPipelineStateSubobjectStream = &stream;

	HRESULT hr = device->_d3d_device->CreatePipelineState(
	    &streamDesc, IID_PPV_ARGS(&pResult->_d3d_pipeline_state));
	if (FAILED(hr)) {
		pResult->~crgpu_shader_pipeline_d3d12();
		CR_DELETE(&device->head.allocator, crgpu_shader_pipeline_d3d12, pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}

	// Unused by mesh draws (crgpu_command_list_bind_graphics_pipeline skips
	// IASetPrimitiveTopology when _is_mesh_pipeline is set - a mesh
	// pipeline's output topology comes from the mesh shader's own
	// [outputtopology(...)] attribute, not the input assembler) - left at
	// its zero-initialized value.

	// From here crgpu_graphics_pipeline_destroy frees it, and takes the
	// count back.
	CRGPU___LIVE_ADD(&pResult->_device->_live, CRGPU___OBJECT_SHADER_PIPELINE);
	if (cr_debug_name_set(pResult, desc->debug_name) != CR_SUCCESS) {
		crgpu_graphics_pipeline_destroy(pResult);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	pResult->_desc.debug_name = pResult->head.debug_name;

	*out_pipeline = pResult;
	return CR_SUCCESS;
}

// The DXIL container's own record of its entry point: whether [code]
// ([size] bytes) is a DXIL container ('DXBC', its parts inside it) whose PSV0
// part (pipeline state validation, version 3: written by DXC since 1.8)
// names [name] as its entry function, for a shader of [stage]'s kind.
// CR_RESULT_GPU_INVALID_SHADER_CODE for anything else in the container's
// shape, or a PSV0 too old to name its entry point;
// CR_RESULT_GPU_SHADER_ENTRY_POINT_NOT_FOUND for another name or kind.
static bool crgpu_d3d12___read32(const uint8_t *code, size_t end, size_t at, uint32_t *out) {
	if (at > end || end - at < 4)
		return false;
	memcpy(out, code + at, 4);
	return true;
}

static CR_RESULT crgpu_d3d12___find_entry_point(
    const uint8_t *code,
    size_t size,
    CRGPU_SHADER_STAGE stage,
    const char *name) {
	// The container: 'DXBC', a 16-byte digest, a version, its size, its part
	// count, then each part's offset; a part is its fourcc, its size, data.
	uint32_t fourcc     = 0;
	uint32_t part_count = 0;
	if (!crgpu_d3d12___read32(code, size, 0, &fourcc) || fourcc != 0x43425844u) // 'DXBC'
		return CR_RESULT_GPU_INVALID_SHADER_CODE;
	if (!crgpu_d3d12___read32(code, size, 28, &part_count))
		return CR_RESULT_GPU_INVALID_SHADER_CODE;
	size_t psv      = 0;
	size_t psv_size = 0;
	for (uint32_t i = 0; i < part_count; ++i) {
		uint32_t offset      = 0;
		uint32_t part_fourcc = 0;
		uint32_t part_size   = 0;
		if (!crgpu_d3d12___read32(code, size, 32 + 4 * (size_t)i, &offset))
			return CR_RESULT_GPU_INVALID_SHADER_CODE;
		if (!crgpu_d3d12___read32(code, size, offset, &part_fourcc))
			return CR_RESULT_GPU_INVALID_SHADER_CODE;
		if (!crgpu_d3d12___read32(code, size, (size_t)offset + 4, &part_size))
			return CR_RESULT_GPU_INVALID_SHADER_CODE;
		if (size - ((size_t)offset + 8) < part_size)
			return CR_RESULT_GPU_INVALID_SHADER_CODE;
		if (part_fourcc == 0x30565350u) { // 'PSV0'
			psv      = (size_t)offset + 8;
			psv_size = part_size;
		}
	}
	if (!psv)
		return CR_RESULT_GPU_INVALID_SHADER_CODE;

	// PSV0: the runtime info's size and the info; the resources' count and,
	// with any, their record size and records; then the string table, its
	// size and its bytes. The info's byte 24 is the shader kind, and at 48
	// (version 3, 52 bytes) the entry function's offset in the string table.
	const size_t end    = psv + psv_size;
	uint32_t info_size  = 0;
	uint32_t name_offset = 0;
	uint32_t resources  = 0;
	uint32_t resource_size = 0;
	uint32_t strings_size  = 0;
	if (!crgpu_d3d12___read32(code, end, psv, &info_size) || info_size < 52 || info_size > psv_size - 4)
		return CR_RESULT_GPU_INVALID_SHADER_CODE;
	const size_t info = psv + 4;
	const uint8_t kind = code[info + 24];
	if (!crgpu_d3d12___read32(code, end, info + 48, &name_offset))
		return CR_RESULT_GPU_INVALID_SHADER_CODE;
	size_t at = info + info_size;
	if (!crgpu_d3d12___read32(code, end, at, &resources))
		return CR_RESULT_GPU_INVALID_SHADER_CODE;
	at += 4;
	if (resources) {
		if (!crgpu_d3d12___read32(code, end, at, &resource_size))
			return CR_RESULT_GPU_INVALID_SHADER_CODE;
		at += 4;
		if ((uint64_t)resources * resource_size > end - at)
			return CR_RESULT_GPU_INVALID_SHADER_CODE;
		at += (size_t)resources * resource_size;
	}
	if (!crgpu_d3d12___read32(code, end, at, &strings_size))
		return CR_RESULT_GPU_INVALID_SHADER_CODE;
	at += 4;
	if (strings_size > end - at || name_offset >= strings_size)
		return CR_RESULT_GPU_INVALID_SHADER_CODE;

	// PSV's shader kinds (DXIL's): pixel 0, vertex 1, geometry 2, hull 3,
	// domain 4, compute 5, mesh 13, amplification 14.
	uint8_t want;
	switch (stage) {
	case CRGPU_SHADER_STAGE_FRAGMENT:
		want = 0;
		break;
	case CRGPU_SHADER_STAGE_VERTEX:
		want = 1;
		break;
	case CRGPU_SHADER_STAGE_GEOMETRY:
		want = 2;
		break;
	case CRGPU_SHADER_STAGE_TESSELLATION_CONTROL:
		want = 3;
		break;
	case CRGPU_SHADER_STAGE_TESSELLATION_EVALUATION:
		want = 4;
		break;
	case CRGPU_SHADER_STAGE_COMPUTE:
		want = 5;
		break;
	case CRGPU_SHADER_STAGE_MESH:
		want = 13;
		break;
	default:
		want = 14;
		break;
	}
	const char *entry        = (const char *)code + at + name_offset;
	const size_t entry_room  = strings_size - name_offset;
	const size_t name_length = strlen(name);
	if (kind != want)
		return CR_RESULT_GPU_SHADER_ENTRY_POINT_NOT_FOUND;
	if (name_length >= entry_room || memcmp(entry, name, name_length + 1) != 0)
		return CR_RESULT_GPU_SHADER_ENTRY_POINT_NOT_FOUND;
	return CR_SUCCESS;
}

extern "C" {

CR_RESULT crgpu_shader_module_create(
    crgpu_device device,
    const crgpu_shader_module_desc *desc,
    crgpu_shader_module *out_module) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_shader_module_create", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crgpu_shader_module_task_desc *task = nullptr;
	const CR_RESULT base_sr                   = crgpu___internal_shader_module_chain(desc, &task);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!out_module)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	const CR_RESULT desc_sr = crgpu___internal_check_shader_module_desc(desc, task, device->_features, &device->_adapter->_facts);
	if (desc_sr != CR_SUCCESS)
		return desc_sr;
	if (desc->code_size > SIZE_MAX)
		return CR_RESULT_OUT_OF_MEMORY;
	const size_t code_size = (size_t)desc->code_size;
	const CR_RESULT entry_sr =
	    crgpu_d3d12___find_entry_point((const uint8_t *)desc->code, code_size, desc->stage, desc->entry_point);
	if (entry_sr != CR_SUCCESS)
		return entry_sr;

	auto *pDev = (crgpu_device_d3d12 *)device;
	// A pipeline takes the bytecode when it is created, after this call has
	// returned the caller's bytes: the module keeps its own copy.
	void *code = cr_allocate(&pDev->head.allocator, code_size, 4);
	if (!code)
		return CR_RESULT_OUT_OF_MEMORY;
	memcpy(code, desc->code, code_size);
	char *entry_point = cr_string_copy(&pDev->head.allocator, desc->entry_point);
	if (!entry_point) {
		cr_free(&pDev->head.allocator, code, code_size, 4);
		return CR_RESULT_OUT_OF_MEMORY;
	}

	crgpu_shader_module_d3d12 *pResult = CR_NEW(&pDev->head.allocator, crgpu_shader_module_d3d12);
	if (!pResult) {
		cr_string_free(&pDev->head.allocator, entry_point);
		cr_free(&pDev->head.allocator, code, code_size, 4);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	pResult                 = new (pResult) crgpu_shader_module_d3d12();
	pResult->head.allocator = pDev->head.allocator;
	CR_BIRTH_IN(pResult, &pDev->_quarantine);

	pResult->_desc             = *desc;
	// The caller's chain is not kept: its structs are the caller's, gone
	// once this call returns (the payload's size is Metal's alone).
	pResult->_desc.base.next   = nullptr;
	pResult->_desc.code        = code;
	pResult->_desc.entry_point = entry_point;
	pResult->_device           = pDev;

	CRGPU___LIVE_ADD(&pDev->_live, CRGPU___OBJECT_SHADER_MODULE);
	if (cr_debug_name_set(pResult, desc->debug_name) != CR_SUCCESS) {
		crgpu_shader_module_destroy(pResult);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	pResult->_desc.debug_name = pResult->head.debug_name;

	*out_module = (crgpu_shader_module)pResult;
	return CR_SUCCESS;
}

void crgpu_shader_module_destroy(crgpu_shader_module shader_module) {
	if (!shader_module)
		return;
	if (CR_STALE(shader_module, "crgpu_shader_module_destroy", "shader_module"))
		return;
	CRGPU___LIVE_REMOVE(&shader_module->_device->_live, CRGPU___OBJECT_SHADER_MODULE);
	CR_KILL(shader_module);
	const CR_ALLOCATOR allocator = shader_module->head.allocator;
	cr_string_free(&allocator, shader_module->head.debug_name);
	cr_string_free(&allocator, shader_module->_desc.entry_point);
	cr_free(&allocator, shader_module->_desc.code, (size_t)shader_module->_desc.code_size, 4);
	CR_QUARANTINE_KEEP(quarantine, shader_module);
	shader_module->~crgpu_shader_module_d3d12();
	CR_RETIRE(quarantine, &allocator, crgpu_shader_module_d3d12, shader_module);
}

CR_RESULT crgpu_graphics_pipeline_create(
    crgpu_device device,
    const crgpu_graphics_pipeline_desc *desc,
    crgpu_graphics_pipeline *out_pipeline) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_graphics_pipeline_create", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crgpu_graphics_pipeline_stencil_desc *stencil         = nullptr;
	const crgpu_graphics_pipeline_multisample_desc *multisample = nullptr;
	const crgpu_graphics_pipeline_color_write_desc *color_write = nullptr;
	const CR_RESULT base_sr = crgpu___internal_graphics_pipeline_chain(desc, &stencil, &multisample, &color_write);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!out_pipeline)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;

	// Either a vertex module or a mesh module, never both; a fragment module
	// wherever the pipeline has a colour attachment (card S89: PS is left
	// empty without one, D3D12's depth-only pipeline).
	const CR_RESULT stages_sr = crgpu___internal_check_pipeline_stages(desc);
	if (stages_sr != CR_SUCCESS)
		return stages_sr;
	if (desc->vertex_module && desc->mesh_module)
		return CR_RESULT_GPU_INVALID_SHADER_STAGE;
	if (desc->mesh_module && !(device->_features & CRGPU_FEATURE_MESH_SHADING))
		return CR_RESULT_GPU_EXT_MESH_SHADING_NOT_SUPPORTED;
	// The task stage (card S93): the AS subobject below, with a mesh stage.
	const CRGPU_SHADER_STAGE task_stage = desc->task_module ? desc->task_module->_desc.stage : CRGPU_SHADER_STAGE_NONE;
	const CR_RESULT task_sr             = crgpu___internal_check_pipeline_task(desc, task_stage, device->_features);
	if (task_sr != CR_SUCCESS)
		return task_sr;
	CR_RESULT outputs = crgpu___internal_check_pipeline_outputs(desc, color_write, device->_features, &device->_adapter->_facts);
	if (outputs != CR_SUCCESS)
		return outputs;
	if (stencil) {
		const CR_RESULT stencil_sr = crgpu___internal_check_pipeline_stencil(stencil, desc->depth_format);
		if (stencil_sr != CR_SUCCESS)
			return stencil_sr;
	}
	// The sample count against the attachments' formats (card A4).
	const CR_RESULT multisample_sr = crgpu___internal_check_pipeline_multisample(&device->_adapter->_facts, desc, multisample);
	if (multisample_sr != CR_SUCCESS)
		return multisample_sr;
	// The layouts' dynamic uniform buffers together (card A3).
	const crgpu___dynamic_layout *dynamic[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS] = {};
	for (uint32_t i = 0; i < desc->descriptor_set_layout_count && i < CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS; ++i)
		if (desc->descriptor_set_layouts[i])
			dynamic[i] = &((const crgpu_descriptor_set_layout_d3d12 *)desc->descriptor_set_layouts[i])->_dynamic;
	const CR_RESULT dynamic_sr =
	    crgpu___internal_check_pipeline_dynamic(dynamic, desc->descriptor_set_layout_count, device->_adapter->_facts.properties.max_dynamic_uniform_buffers);
	if (dynamic_sr != CR_SUCCESS)
		return dynamic_sr;

	crgpu_shader_pipeline_d3d12 *pResult =
	    CR_NEW(&device->head.allocator, crgpu_shader_pipeline_d3d12);
	if (!pResult)
		return CR_RESULT_OUT_OF_MEMORY;
	pResult                   = new (pResult) crgpu_shader_pipeline_d3d12();
	pResult->head.allocator   = device->head.allocator;
	CR_BIRTH_IN(pResult, &device->_quarantine);
	pResult->_device          = device;
	pResult->_desc            = *desc;
	// The caller's chain is not kept: its structs are gone once this returns.
	pResult->_desc.base.next  = nullptr;
	pResult->_is_mesh_pipeline = desc->mesh_module != nullptr;

	// Root signature. A mesh pipeline has no input-assembler stage at all,
	// so D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT must
	// not be set for it - D3D12 validation rejects that combination.
	HRESULT hr = crgpu_d3d12_build_root_signature(
	    device, desc->descriptor_set_layout_count,
	    (void *const *)desc->descriptor_set_layouts,
	    desc->push_constant_range_count, desc->push_constant_ranges,
	    pResult->_is_mesh_pipeline
	        ? D3D12_ROOT_SIGNATURE_FLAG_NONE
	        : D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT,
	    &pResult->_d3d_root_signature, &pResult->_root_layout);
	if (FAILED(hr)) {
		pResult->~crgpu_shader_pipeline_d3d12();
		CR_DELETE(&device->head.allocator, crgpu_shader_pipeline_d3d12, pResult);
		return hr == E_OUTOFMEMORY ? CR_RESULT_OUT_OF_MEMORY : CR_RESULT_API_SPECIFIC_FAILURE;
	}

	if (pResult->_is_mesh_pipeline) {
		return crgpu_d3d12___create_mesh_shader_pipeline(device, desc, pResult, out_pipeline);
	}

	// Vertex input layout (SPIRV-Cross HLSL emits TEXCOORD<location> semantics)
	D3D12_INPUT_ELEMENT_DESC inputElements[CRGPU_MAX_VERTEX_ATTRIBUTES];
	for (uint32_t i = 0; i < desc->vertex_attribute_count; ++i) {
		const auto &attr = desc->vertex_attributes[i];
		D3D12_INPUT_CLASSIFICATION cls =
		    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
		UINT stepRate = 0;
		for (uint32_t b = 0; b < desc->vertex_binding_count; ++b) {
			if (desc->vertex_bindings[b].binding == attr.binding) {
				if (desc->vertex_bindings[b].per_instance) {
					cls      = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
					stepRate = 1;
				}
				break;
			}
		}
		inputElements[i].SemanticName  = "TEXCOORD";
		inputElements[i].SemanticIndex = attr.location;
		inputElements[i].Format    = crgpu_d3d12_get_dxgi_format(attr.format);
		inputElements[i].InputSlot = attr.binding;
		inputElements[i].AlignedByteOffset    = attr.offset;
		inputElements[i].InputSlotClass       = cls;
		inputElements[i].InstanceDataStepRate = stepRate;
	}

	// Rasterizer
	D3D12_RASTERIZER_DESC rastDesc = {};
	rastDesc.FillMode =
	    desc->wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
	rastDesc.CullMode              = (D3D12_CULL_MODE)(desc->cull_mode + 1);
	rastDesc.FrontCounterClockwise = desc->front_face_ccw ? TRUE : FALSE;
	rastDesc.DepthBias             = desc->depth_bias_constant;
	rastDesc.DepthBiasClamp        = desc->depth_bias_clamp;
	rastDesc.SlopeScaledDepthBias  = desc->depth_bias_slope;
	rastDesc.DepthClipEnable       = TRUE;
	rastDesc.MultisampleEnable     = FALSE;
	rastDesc.AntialiasedLineEnable = FALSE;
	rastDesc.ForcedSampleCount     = 0;
	rastDesc.ConservativeRaster    = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

	// Depth/stencil, the stencil state's included (card A5).
	const D3D12_DEPTH_STENCIL_DESC dsDesc = crgpu_d3d12___depth_stencil_desc(desc);

	// Blend, one target for each colour attachment.
	const D3D12_BLEND_DESC blendDesc = crgpu_d3d12___blend_desc(desc);

	D3D_PRIMITIVE_TOPOLOGY topology = crgpu_d3d12_primitive_topology(
	    desc->primitive_topology, desc->patch_control_points);

	D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
	psoDesc.pRootSignature = pResult->_d3d_root_signature.Get();
	if (desc->vertex_module) {
		psoDesc.VS = {
		    desc->vertex_module->_desc.code,
		    (SIZE_T)desc->vertex_module->_desc.code_size};
	}
	if (desc->fragment_module) {
		psoDesc.PS = {
		    desc->fragment_module->_desc.code,
		    (SIZE_T)desc->fragment_module->_desc.code_size};
	}
	if (desc->geometry_module) {
		psoDesc.GS = {
		    desc->geometry_module->_desc.code,
		    (SIZE_T)desc->geometry_module->_desc.code_size};
	}
	if (desc->tess_control_module) {
		psoDesc.HS = {
		    desc->tess_control_module->_desc.code,
		    (SIZE_T)desc->tess_control_module->_desc.code_size};
	}
	if (desc->tess_eval_module) {
		psoDesc.DS = {
		    desc->tess_eval_module->_desc.code,
		    (SIZE_T)desc->tess_eval_module->_desc.code_size};
	}
	psoDesc.StreamOutput      = {};
	psoDesc.BlendState        = blendDesc;
	psoDesc.SampleMask        = UINT_MAX;
	psoDesc.RasterizerState   = rastDesc;
	psoDesc.DepthStencilState = dsDesc;
	psoDesc.InputLayout       = {inputElements, desc->vertex_attribute_count};
	psoDesc.IBStripCutValue   = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
	psoDesc.PrimitiveTopologyType =
	    crgpu_d3d12_primitive_topology_type(desc->primitive_topology);
	psoDesc.NumRenderTargets = desc->color_attachment_count;
	for (uint32_t i = 0; i < desc->color_attachment_count; ++i)
		psoDesc.RTVFormats[i] = crgpu_d3d12_get_dxgi_format(desc->color_attachment_formats[i]);
	psoDesc.DSVFormat  = (desc->depth_format != CRGPU_FORMAT_UNKNOWN)
	                         ? crgpu_d3d12_get_dxgi_format(desc->depth_format)
	                         : DXGI_FORMAT_UNKNOWN;
	psoDesc.SampleDesc = crgpu_d3d12___sample_desc(desc);
	psoDesc.NodeMask   = 0;
	psoDesc.Flags      = D3D12_PIPELINE_STATE_FLAG_NONE;

	// CreateGraphicsPipelineState's D3D12_GRAPHICS_PIPELINE_STATE_DESC only
	// carries a D3D12_DEPTH_STENCIL_DESC (no DepthBoundsTestEnable - that
	// field only exists on D3D12_DEPTH_STENCIL_DESC1). CD3DX12_PIPELINE_
	// STATE_STREAM1 round-trips psoDesc losslessly (see its
	// D3D12_GRAPHICS_PIPELINE_STATE_DESC constructor in d3dx12.h) while
	// upgrading DepthStencilState to the "1" variant, so every pipeline
	// created here goes through CreatePipelineState instead - not just the
	// ones that ask for depth_bounds_test_enable - to avoid two divergent
	// creation paths for what should behave identically otherwise.
	CD3DX12_PIPELINE_STATE_STREAM1 pipelineStateStream(psoDesc);
	CD3DX12_DEPTH_STENCIL_DESC1 dsDesc1(dsDesc);
	dsDesc1.DepthBoundsTestEnable =
	    desc->depth_bounds_test_enable && (device->_features & CRGPU_FEATURE_DEPTH_BOUNDS_TEST) ? TRUE : FALSE;
	pipelineStateStream.DepthStencilState = dsDesc1;

	D3D12_PIPELINE_STATE_STREAM_DESC streamDesc = {};
	streamDesc.SizeInBytes                   = sizeof(pipelineStateStream);
	streamDesc.pPipelineStateSubobjectStream = &pipelineStateStream;

	hr = device->_d3d_device->CreatePipelineState(
	    &streamDesc, IID_PPV_ARGS(&pResult->_d3d_pipeline_state));
	if (FAILED(hr)) {
		pResult->~crgpu_shader_pipeline_d3d12();
		CR_DELETE(&device->head.allocator, crgpu_shader_pipeline_d3d12, pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}

	pResult->_d3d_primitive_topology = topology;

	// From here crgpu_graphics_pipeline_destroy frees it, and takes the
	// count back.
	CRGPU___LIVE_ADD(&pResult->_device->_live, CRGPU___OBJECT_SHADER_PIPELINE);
	if (cr_debug_name_set(pResult, desc->debug_name) != CR_SUCCESS) {
		crgpu_graphics_pipeline_destroy(pResult);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	pResult->_desc.debug_name = pResult->head.debug_name;

	*out_pipeline = pResult;
	return CR_SUCCESS;
}

void crgpu_graphics_pipeline_destroy(crgpu_graphics_pipeline pipeline) {
	if (!pipeline)
		return;
	if (CR_STALE(pipeline, "crgpu_graphics_pipeline_destroy", "pipeline"))
		return;
	CRGPU___LIVE_REMOVE(&pipeline->_device->_live, CRGPU___OBJECT_SHADER_PIPELINE);
	CR_KILL(pipeline);
	const CR_ALLOCATOR allocator = pipeline->head.allocator;
	cr_string_free(&allocator, pipeline->head.debug_name);
	CR_QUARANTINE_KEEP(quarantine, pipeline);
	pipeline->~crgpu_shader_pipeline_d3d12();
	CR_RETIRE(quarantine, &allocator, crgpu_shader_pipeline_d3d12, pipeline);
}

CR_RESULT crgpu_get_shader_pipeline_desc(
    crgpu_graphics_pipeline pipeline, crgpu_graphics_pipeline_desc *out_desc) {
	if (!pipeline)
		return CR_RESULT_GPU_INVALID_GRAPHICS_PIPELINE;
	if (!out_desc)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_desc = pipeline->_desc;
	out_desc->base = cr_struct_base(CR_STRUCT_TYPE_GPU_GRAPHICS_PIPELINE_DESC);
	return CR_SUCCESS;
}

void crgpu_command_list_bind_graphics_pipeline(
    crgpu_command_list cmd, crgpu_graphics_pipeline pipeline) {
	if (!cmd || !pipeline)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_bind_graphics_pipeline", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_bind_graphics_pipeline", "pipeline"))
		return;
	// Inside a pass or on a bundle only, on every backend (crgpu.h).
	if (!crgpu___bound_graphics_bind_records(cmd->_allocator->_type, cmd->_rendering_active))
		return;
	ID3D12GraphicsCommandList *cmdList = cmd->_d3d_cmd_list.Get();
	cmdList->SetPipelineState(pipeline->_d3d_pipeline_state.Get());
	cmdList->SetGraphicsRootSignature(pipeline->_d3d_root_signature.Get());
	// A mesh pipeline has no input-assembler stage - its output topology
	// comes from the mesh shader's own [outputtopology(...)] attribute, not
	// IASetPrimitiveTopology, and _d3d_primitive_topology was never set to
	// anything meaningful for it (see crgpu_d3d12___create_mesh_shader_pipeline).
	if (!pipeline->_is_mesh_pipeline)
		cmdList->IASetPrimitiveTopology(pipeline->_d3d_primitive_topology);
	// Each slot's stride is the bound pipeline's (card S97, Q2): a mesh
	// pipeline reads no slot.
	UINT strides[CRGPU_MAX_VERTEX_BINDINGS] = {};
	if (!pipeline->_is_mesh_pipeline)
		for (uint32_t i = 0; i < pipeline->_desc.vertex_binding_count && i < CRGPU_MAX_VERTEX_BINDINGS; ++i)
			if (pipeline->_desc.vertex_bindings[i].binding < CRGPU_MAX_VERTEX_BINDINGS)
				strides[pipeline->_desc.vertex_bindings[i].binding] = pipeline->_desc.vertex_bindings[i].stride;
	crgpu_d3d12___vertex_strides_bound(cmd, strides);
	crgpu___bound_graphics(&cmd->_bound, pipeline->_is_mesh_pipeline);
}

void crgpu_command_list_bind_compute_pipeline(
    crgpu_command_list cmd, crgpu_compute_pipeline pipeline) {
	if (!cmd || !pipeline)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_bind_compute_pipeline", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_bind_compute_pipeline", "pipeline"))
		return;
	// Outside a pass only, on every backend (crgpu.h).
	if (cmd->_rendering_active)
		return;
	ID3D12GraphicsCommandList *cmdList = cmd->_d3d_cmd_list.Get();
	cmdList->SetPipelineState(pipeline->_d3d_pipeline_state.Get());
	cmdList->SetComputeRootSignature(pipeline->_d3d_root_signature.Get());
	crgpu___bound_compute(&cmd->_bound);
}

void crgpu_command_list_push_graphics_constants(
    crgpu_command_list cmd,
    crgpu_graphics_pipeline pipeline,
    uint32_t offset,
    uint32_t size,
    const void *data) {
	if (!cmd || !pipeline || !data || !size)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_push_graphics_constants", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_push_graphics_constants", "pipeline"))
		return;
	if (pipeline->_root_layout.push_constant_param == CRGPU_D3D12_NO_ROOT_PARAMETER)
		return;
	// [data] is the bytes to write, starting at its first byte; [offset] is
	// only where in the block they go.
	uint32_t rootIdx  = pipeline->_root_layout.push_constant_param;
	uint32_t offset32 = offset / 4;
	uint32_t count32  = (size + 3) / 4;
	cmd->_d3d_cmd_list->SetGraphicsRoot32BitConstants(
	    rootIdx, count32, data, offset32);
}

void crgpu_command_list_push_compute_constants(
    crgpu_command_list cmd,
    crgpu_compute_pipeline pipeline,
    uint32_t offset,
    uint32_t size,
    const void *data) {
	if (!cmd || !pipeline || !data || !size)
		return;
	if (CR_STALE(cmd, "crgpu_command_list_push_compute_constants", "cmd"))
		return;
	if (CR_STALE(pipeline, "crgpu_command_list_push_compute_constants", "pipeline"))
		return;
	if (pipeline->_root_layout.push_constant_param == CRGPU_D3D12_NO_ROOT_PARAMETER)
		return;
	uint32_t rootIdx  = pipeline->_root_layout.push_constant_param;
	uint32_t offset32 = offset / 4;
	uint32_t count32  = (size + 3) / 4;
	cmd->_d3d_cmd_list->SetComputeRoot32BitConstants(
	    rootIdx, count32, data, offset32);
}

CR_RESULT crgpu_compute_pipeline_create(
    crgpu_device device,
    const crgpu_compute_pipeline_desc *desc,
    crgpu_compute_pipeline *out_pipeline) {
	if (!device)
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (CR_STALE(device, "crgpu_compute_pipeline_create", "device"))
		return CR_RESULT_GPU_INVALID_DEVICE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const CR_RESULT base_sr = cr_struct_check(&desc->base, CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!out_pipeline)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	if (!desc->compute_module)
		return CR_RESULT_GPU_INVALID_COMPUTE_MODULE;
	// The layouts' dynamic uniform buffers together (card A3).
	const crgpu___dynamic_layout *dynamic[CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS] = {};
	for (uint32_t i = 0; i < desc->descriptor_set_layout_count && i < CRGPU_MAX_DESCRIPTOR_SET_LAYOUTS; ++i)
		if (desc->descriptor_set_layouts[i])
			dynamic[i] = &((const crgpu_descriptor_set_layout_d3d12 *)desc->descriptor_set_layouts[i])->_dynamic;
	const CR_RESULT dynamic_sr =
	    crgpu___internal_check_pipeline_dynamic(dynamic, desc->descriptor_set_layout_count, device->_adapter->_facts.properties.max_dynamic_uniform_buffers);
	if (dynamic_sr != CR_SUCCESS)
		return dynamic_sr;

	crgpu_compute_pipeline_d3d12 *pResult =
	    CR_NEW(&device->head.allocator, crgpu_compute_pipeline_d3d12);
	if (!pResult)
		return CR_RESULT_OUT_OF_MEMORY;
	pResult                 = new (pResult) crgpu_compute_pipeline_d3d12();
	pResult->head.allocator = device->head.allocator;
	CR_BIRTH_IN(pResult, &device->_quarantine);
	pResult->_device        = device;
	pResult->_desc          = *desc;

	HRESULT hr = crgpu_d3d12_build_root_signature(
	    device, desc->descriptor_set_layout_count,
	    (void *const *)desc->descriptor_set_layouts,
	    desc->push_constant_range_count, desc->push_constant_ranges,
	    D3D12_ROOT_SIGNATURE_FLAG_NONE, &pResult->_d3d_root_signature,
	    &pResult->_root_layout);
	if (FAILED(hr)) {
		pResult->~crgpu_compute_pipeline_d3d12();
		CR_DELETE(&device->head.allocator, crgpu_compute_pipeline_d3d12, pResult);
		return hr == E_OUTOFMEMORY ? CR_RESULT_OUT_OF_MEMORY : CR_RESULT_API_SPECIFIC_FAILURE;
	}

	D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
	psoDesc.pRootSignature = pResult->_d3d_root_signature.Get();
	if (desc->compute_module) {
		psoDesc.CS = {
		    desc->compute_module->_desc.code,
		    (SIZE_T)desc->compute_module->_desc.code_size};
	}
	psoDesc.NodeMask = 0;
	psoDesc.Flags    = D3D12_PIPELINE_STATE_FLAG_NONE;

	hr = device->_d3d_device->CreateComputePipelineState(
	    &psoDesc, IID_PPV_ARGS(&pResult->_d3d_pipeline_state));
	if (FAILED(hr)) {
		pResult->~crgpu_compute_pipeline_d3d12();
		CR_DELETE(&device->head.allocator, crgpu_compute_pipeline_d3d12, pResult);
		return CR_RESULT_API_SPECIFIC_FAILURE;
	}

	CRGPU___LIVE_ADD(&device->_live, CRGPU___OBJECT_COMPUTE_PIPELINE);
	if (cr_debug_name_set(pResult, desc->debug_name) != CR_SUCCESS) {
		crgpu_compute_pipeline_destroy(pResult);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	pResult->_desc.debug_name = pResult->head.debug_name;

	*out_pipeline = pResult;
	return CR_SUCCESS;
}

void crgpu_compute_pipeline_destroy(crgpu_compute_pipeline pipeline) {
	if (!pipeline)
		return;
	if (CR_STALE(pipeline, "crgpu_compute_pipeline_destroy", "pipeline"))
		return;
	CRGPU___LIVE_REMOVE(&pipeline->_device->_live, CRGPU___OBJECT_COMPUTE_PIPELINE);
	CR_KILL(pipeline);
	const CR_ALLOCATOR allocator = pipeline->head.allocator;
	cr_string_free(&allocator, pipeline->head.debug_name);
	CR_QUARANTINE_KEEP(quarantine, pipeline);
	pipeline->~crgpu_compute_pipeline_d3d12();
	CR_RETIRE(quarantine, &allocator, crgpu_compute_pipeline_d3d12, pipeline);
}

CR_RESULT crgpu_compute_pipeline_get_desc(
    crgpu_compute_pipeline pipeline,
    crgpu_compute_pipeline_desc *out_desc) {
	if (!pipeline)
		return CR_RESULT_GPU_INVALID_COMPUTE_PIPELINE;
	if (CR_STALE(pipeline, "crgpu_compute_pipeline_get_desc", "pipeline"))
		return CR_RESULT_GPU_INVALID_COMPUTE_PIPELINE;
	if (!out_desc)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_desc = pipeline->_desc;
	out_desc->base = cr_struct_base(CR_STRUCT_TYPE_GPU_COMPUTE_PIPELINE_DESC);
	return CR_SUCCESS;
}

} // extern "C"

#endif // CRGPU_COMPILE_D3D12_API
