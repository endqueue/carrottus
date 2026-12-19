// crgpu_objects_test's pass viewport and scissor (card S110): one quad
// over the whole clip volume at depth 0.5, so only the viewport and the
// scissor rectangle bound what it draws. It writes the position alone, as
// objects_clip_vert does, for objects_clip_frag.

struct VertexOutput {
	float4 position : SV_Position;
};

[shader("mesh")]
[numthreads(1, 1, 1)]
[outputtopology("triangle")]
void objects_clip_mesh(
	OutputVertices<VertexOutput, 4> out_vertices,
	OutputIndices<uint3, 2> out_triangles) {
	SetMeshOutputCounts(4, 2);
	for (int i = 0; i < 4; ++i) {
		VertexOutput v;
		v.position      = float4(float(i & 1) * 2.0 - 1.0, float(i >> 1) * 2.0 - 1.0, 0.5, 1.0);
		out_vertices[i] = v;
	}
	out_triangles[0] = uint3(0, 1, 2);
	out_triangles[1] = uint3(2, 1, 3);
}
