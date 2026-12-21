// crgpu_objects_test's task stage (card S93, test 5): two workgroups.
// Workgroup 0 launches no mesh workgroup; workgroup 1 launches a 2 x 2 x 1
// grid at cell 34 of the 16 x 8 grid (objects_task_grid_mesh.slang reads
// the same payload layout). One DispatchMesh with the counts worked out,
// once per workgroup as HLSL asks: with a call in each branch of an if,
// Mesa 25.3.6's llvmpipe launched workgroup 0's mesh workgroups as 2 x 2.

struct GridPayload {
	uint base;
};

groupshared GridPayload payload;

[shader("amplification")]
[numthreads(1, 1, 1)]
void objects_task_grid_task(uint3 group_id : SV_GroupID) {
	payload.base = group_id.x == 0u ? 0u : 34u;
	uint n       = group_id.x == 0u ? 0u : 2u;
	DispatchMesh(n, n, 1, payload);
}
