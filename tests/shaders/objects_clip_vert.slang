// crgpu_objects_test's clip volume (card S84): the clip-space position
// given as it is, a float4 at location 0, so a test can place a vertex
// anywhere in clip space, outside the clip volume included.

[shader("vertex")]
float4 objects_clip_vert([[vk::location(0)]] float4 position : TEXCOORD0) : SV_Position {
	return position;
}
