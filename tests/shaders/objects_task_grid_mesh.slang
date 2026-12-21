// crgpu_objects_test's task stage (card S93, test 5): one quad per mesh
// workgroup, at the payload's cell plus the workgroup's own id
// (x along a row, y down a row of the 16 x 8 grid), in that cell's colour
// (objects_task_cull_task.slang's rule). The payload's layout is
// objects_task_grid_task.slang's.

struct GridPayload {
	uint base;
};

struct VertexOutput {
	[[vk::location(0)]] float4 color : COLOR0;
	float4 position : SV_Position;
};

[shader("mesh")]
[numthreads(1, 1, 1)]
[outputtopology("triangle")]
void objects_task_grid_mesh(
	uint3 group_id : SV_GroupID,
	in payload GridPayload payload,
	OutputVertices<VertexOutput, 4> out_vertices,
	OutputIndices<uint3, 2> out_triangles) {
	SetMeshOutputCounts(4, 2);
	uint cell    = payload.base + group_id.x + group_id.y * 16u;
	float2 base  = float2(float(cell & 15u), float(cell >> 4));
	float4 color = float4(float((cell & 15u) * 17u) / 255.0, float((cell >> 4) * 36u) / 255.0, 1.0, 1.0);
	for (int i = 0; i < 4; ++i) {
		float2 c   = float2(float(i & 1), float(i >> 1));
		float2 p   = (base + c) / float2(16.0, 8.0);
		float2 ndc = p * 2.0 - 1.0;
		VertexOutput v;
		v.position      = float4(ndc.x, -ndc.y, 0.5, 1.0);
		v.color         = color;
		out_vertices[i] = v;
	}
	out_triangles[0] = uint3(0, 1, 2);
	out_triangles[1] = uint3(2, 1, 3);
}
