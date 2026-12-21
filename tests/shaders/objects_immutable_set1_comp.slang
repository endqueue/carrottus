// crgpu_objects_test's immutable samplers (card S90): the layout of
// objects_immutable_comp in set 1, beside a set 0 whose sampler is
// written, so set 0 has a sampler table of its own (D3D12's register
// spaces). Set 0's sampler (point) at u = 0.45 to byte 0 through set 0's
// buffer; set 1's linear one at u = 0.45 to byte 16 and its combined one
// at u = -0.5 to byte 32, through set 1's buffer.

[[vk::binding(0, 0)]] Texture2D<float4> tex0 : register(t0, space0);
[[vk::binding(1, 0)]] RWByteAddressBuffer dst0 : register(u1, space0);
[[vk::binding(2, 0)]] SamplerState smp0 : register(s2, space0);

[[vk::binding(0, 1)]] Texture2D<float4> tex1 : register(t0, space1);
[[vk::binding(1, 1)]] RWByteAddressBuffer dst1 : register(u1, space1);
[[vk::binding(2, 1)]] SamplerState smps1[2] : register(s2, space1);
[[vk::binding(4, 1)]] Sampler2D<float4> combined1 : register(t4, space1) : register(s4, space1);

[shader("compute")]
[numthreads(1, 1, 1)]
void objects_immutable_set1_comp(uint3 id : SV_DispatchThreadID) {
	dst0.Store4(0u, asuint(tex0.SampleLevel(smp0, float2(0.45, 0.5), 0.0)));
	dst1.Store4(16u, asuint(tex1.SampleLevel(smps1[1], float2(0.45, 0.5), 0.0)));
	dst1.Store4(32u, asuint(combined1.SampleLevel(float2(-0.5, 0.5), 0.0)));
	dst1.Store4(48u, asuint(tex1.SampleLevel(smps1[0], float2(0.45, 0.5), 0.0)));
}
