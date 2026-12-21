// crgpu_objects_test's task stage culling on the GPU (card S93, test 4):
// four workgroups of 32 invocations, one per cell of a 16 x 8 grid
// (cell = group * 32 + invocation). Each odd invocation keeps its cell and
// writes the cell's colour into the payload; each workgroup then launches
// one mesh workgroup per kept cell, 16 in all
// (objects_task_cull_mesh.slang reads the same payload layout).

struct CullPayload {
	uint cells[16];
	float4 colors[16];
};

groupshared CullPayload payload;

[shader("amplification")]
[numthreads(32, 1, 1)]
void objects_task_cull_task(uint3 group_id : SV_GroupID, uint3 thread_id : SV_GroupThreadID) {
	uint i = thread_id.x;
	if ((i & 1u) != 0u) {
		uint cell = group_id.x * 32u + i;
		// Each channel a multiple of 17 or 36 of 255: exact in UNORM8.
		payload.cells[i >> 1]  = cell;
		payload.colors[i >> 1] = float4(float((cell & 15u) * 17u) / 255.0, float((cell >> 4) * 36u) / 255.0, 1.0, 1.0);
	}
	GroupMemoryBarrierWithGroupSync();
	DispatchMesh(16, 1, 1, payload);
}
