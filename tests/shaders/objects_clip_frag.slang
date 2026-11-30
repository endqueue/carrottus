// crgpu_objects_test's clip volume (card S84): the draw's colour, from
// push constants, and nothing else.

struct Push {
	float4 color;
};

[[vk::push_constant]] ConstantBuffer<Push> pc : register(b0, space4);

[shader("fragment")]
float4 objects_clip_frag() : SV_Target0 {
	return pc.color;
}
