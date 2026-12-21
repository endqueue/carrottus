// crgpu_objects_test's immutable samplers (card S90): a layout whose
// SAMPLER binding (2, two samplers: point, then linear) and
// COMBINED_IMAGE_SAMPLER binding (4) have their samplers fixed in the
// layout. The 2 x 2 texture read at u = 0.45 through each of binding 2's,
// and the combined one at u = -0.5, outside its texture; each result
// stored as raw bits from byte 0. A sampler array takes as many registers
// as it has elements on D3D12 (s2 and s3), so the combined binding is 4.

[[vk::binding(0, 0)]] Texture2D<float4> tex : register(t0, space0);
[[vk::binding(1, 0)]] RWByteAddressBuffer dst : register(u1, space0);
[[vk::binding(2, 0)]] SamplerState smps[2] : register(s2, space0);
[[vk::binding(4, 0)]] Sampler2D<float4> combined : register(t4, space0) : register(s4, space0);

[shader("compute")]
[numthreads(1, 1, 1)]
void objects_immutable_comp(uint3 id : SV_DispatchThreadID) {
	dst.Store4(0u, asuint(tex.SampleLevel(smps[0], float2(0.45, 0.5), 0.0)));
	dst.Store4(16u, asuint(tex.SampleLevel(smps[1], float2(0.45, 0.5), 0.0)));
	dst.Store4(32u, asuint(combined.SampleLevel(float2(-0.5, 0.5), 0.0)));
}
