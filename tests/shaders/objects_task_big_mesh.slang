// crgpu_objects_test's largest payload (card S93, test 6): one quad over
// cell 0 of the 16 x 8 grid, green when the payload's first and last words
// are what objects_task_big_task.slang wrote (w * 3 + 7), red otherwise.

struct BigPayload {
	uint words[4096];
};

struct VertexOutput {
	[[vk::location(0)]] float4 color : COLOR0;
	float4 position : SV_Position;
};

[shader("mesh")]
[numthreads(1, 1, 1)]
[outputtopology("triangle")]
void objects_task_big_mesh(
	in payload BigPayload payload,
	OutputVertices<VertexOutput, 4> out_vertices,
	OutputIndices<uint3, 2> out_triangles) {
	SetMeshOutputCounts(4, 2);
	bool ok      = payload.words[4095] == 4095u * 3u + 7u && payload.words[0] == 7u;
	float4 color = ok ? float4(0.0, 1.0, 0.0, 1.0) : float4(1.0, 0.0, 0.0, 1.0);
	for (int i = 0; i < 4; ++i) {
		float2 c   = float2(float(i & 1), float(i >> 1));
		float2 p   = c / float2(16.0, 8.0);
		float2 ndc = p * 2.0 - 1.0;
		VertexOutput v;
		v.position      = float4(ndc.x, -ndc.y, 0.5, 1.0);
		v.color         = color;
		out_vertices[i] = v;
	}
	out_triangles[0] = uint3(0, 1, 2);
	out_triangles[1] = uint3(2, 1, 3);
}
