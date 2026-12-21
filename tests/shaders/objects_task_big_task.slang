// crgpu_objects_test's largest payload (card S93, test 6): 16384 bytes,
// every API's floor for CRGPU_TASK_SHADING_LIMITS::max_task_payload_size.
// 128 invocations write 32 words each, word w holding w * 3 + 7; one mesh
// workgroup is launched (objects_task_big_mesh.slang reads the same
// layout).

struct BigPayload {
	uint words[4096];
};

groupshared BigPayload payload;

[shader("amplification")]
[numthreads(128, 1, 1)]
void objects_task_big_task(uint3 thread_id : SV_GroupThreadID) {
	for (uint k = 0u; k < 32u; ++k) {
		uint w            = thread_id.x * 32u + k;
		payload.words[w]  = w * 3u + 7u;
	}
	GroupMemoryBarrierWithGroupSync();
	DispatchMesh(1, 1, 1, payload);
}
