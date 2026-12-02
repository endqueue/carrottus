// crgpu_objects_test's read-only depth (card A11): the value of the depth
// image the pass tests against, loaded at this pixel through a view of its
// depth aspect, as red; the push block's green and blue.

struct Push {
	float4 color;
};

[[vk::push_constant]] ConstantBuffer<Push> pc : register(b0, space4);

[[vk::binding(0, 0)]] Texture2D<float> depth_image : register(t0, space0);

[shader("fragment")]
float4 objects_depth_read_frag(float4 position : SV_Position) : SV_Target0 {
	const float depth = depth_image.Load(int3(int2(position.xy), 0));
	return float4(depth, pc.color.g, pc.color.b, 1.0);
}
