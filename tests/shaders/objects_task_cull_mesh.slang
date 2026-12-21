// crgpu_objects_test's task stage culling (card S93, test 4): one quad per
// mesh workgroup, at the cell and in the colour the task workgroup put in
// the payload for this workgroup (the layout objects_task_cull_task.slang
// writes). A 16 x 8 grid over the target; clip space is +Y up, so y is
// negated to keep cell 0 at the top left.

struct CullPayload {
	uint cells[16];
	float4 colors[16];
};

struct VertexOutput {
	[[vk::location(0)]] float4 color : COLOR0;
	float4 position : SV_Position;
};

[shader("mesh")]
[numthreads(1, 1, 1)]
[outputtopology("triangle")]
void objects_task_cull_mesh(
	uint3 group_id : SV_GroupID,
	in payload CullPayload payload,
	OutputVertices<VertexOutput, 4> out_vertices,
	OutputIndices<uint3, 2> out_triangles) {
	SetMeshOutputCounts(4, 2);
	uint cell   = payload.cells[group_id.x];
	float2 base = float2(float(cell & 15u), float(cell >> 4));
	for (int i = 0; i < 4; ++i) {
		float2 c   = float2(float(i & 1), float(i >> 1));
		float2 p   = (base + c) / float2(16.0, 8.0);
		float2 ndc = p * 2.0 - 1.0;
		VertexOutput v;
		v.position      = float4(ndc.x, -ndc.y, 0.5, 1.0);
		v.color         = payload.colors[group_id.x];
		out_vertices[i] = v;
	}
	out_triangles[0] = uint3(0, 1, 2);
	out_triangles[1] = uint3(2, 1, 3);
}
