// crgpu_objects_test's border colour (card S90): a depth texture read by a
// comparison sampler against a reference of 0.5, outside it (u = -0.5,
// where CLAMP_TO_BORDER reads the border colour as the depth) and inside
// it, each result stored as raw bits: at byte 0 and byte 4.

[[vk::binding(0, 0)]] Texture2D<float> depth_image : register(t0, space0);
[[vk::binding(1, 0)]] RWByteAddressBuffer dst : register(u1, space0);
[[vk::binding(2, 0)]] SamplerComparisonState smp : register(s2, space0);

[shader("compute")]
[numthreads(1, 1, 1)]
void objects_border_compare_comp(uint3 id : SV_DispatchThreadID) {
	dst.Store(0u, asuint(depth_image.SampleCmpLevelZero(smp, float2(-0.5, 0.5), 0.5)));
	dst.Store(4u, asuint(depth_image.SampleCmpLevelZero(smp, float2(0.5, 0.5), 0.5)));
}
