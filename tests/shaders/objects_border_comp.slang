// crgpu_objects_test's border colour (card S90): a 2 x 2 texture read with
// a nearest filter at u = -0.5 and 1.5, outside it, where an address mode
// of CLAMP_TO_BORDER reads the sampler's border colour, then at u = 0.45,
// inside, each result stored as raw bits from byte 0. The sampler is a
// written one or the layout's own (an immutable sampler), the same shader.

[[vk::binding(0, 0)]] Texture2D<float4> tex : register(t0, space0);
[[vk::binding(1, 0)]] RWByteAddressBuffer dst : register(u1, space0);
[[vk::binding(2, 0)]] SamplerState smp : register(s2, space0);

[shader("compute")]
[numthreads(1, 1, 1)]
void objects_border_comp(uint3 id : SV_DispatchThreadID) {
	dst.Store4(0u, asuint(tex.SampleLevel(smp, float2(-0.5, 0.5), 0.0)));
	dst.Store4(16u, asuint(tex.SampleLevel(smp, float2(1.5, 0.5), 0.0)));
	dst.Store4(32u, asuint(tex.SampleLevel(smp, float2(0.45, 0.5), 0.0)));
}
