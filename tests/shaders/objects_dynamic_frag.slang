// The fragment half of objects_dynamic_vert: the rectangle's colour, from
// the same dynamic uniform buffer at the same offset.

struct Rect {
	float4 rect;
	float4 color;
};

[[vk::binding(0, 0)]] ConstantBuffer<Rect> rect : register(b0, space0);

[shader("fragment")]
float4 objects_dynamic_frag(float4 position : SV_Position) : SV_Target0 {
	return rect.color;
}
