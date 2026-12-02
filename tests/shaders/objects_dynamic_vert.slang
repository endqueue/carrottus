// crgpu_objects_test's per-draw dynamic offsets (card A3): a rectangle in
// clip space and its colour, from one dynamic uniform buffer the vertex and
// fragment stages both read. Six vertices, two triangles, no vertex input.

struct Rect {
	float4 rect; // x0, y0, x1, y1
	float4 color;
};

[[vk::binding(0, 0)]] ConstantBuffer<Rect> rect : register(b0, space0);

struct VertexOut {
	float4 position : SV_Position;
};

[shader("vertex")]
VertexOut objects_dynamic_vert(uint id : SV_VertexID) {
	const uint corner_x[6] = { 0, 1, 0, 0, 1, 1 };
	const uint corner_y[6] = { 0, 0, 1, 1, 0, 1 };
	VertexOut o;
	o.position = float4(corner_x[id] != 0 ? rect.rect.z : rect.rect.x, corner_y[id] != 0 ? rect.rect.w : rect.rect.y, 0.5, 1.0);
	return o;
}
