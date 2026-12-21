// crgpu_objects_test's task stage (card S93): the colour the mesh shader
// put on each vertex, unchanged.

[shader("fragment")]
float4 objects_task_color_frag([[vk::location(0)]] float4 color : COLOR0) : SV_Target0 {
	return color;
}
