// crgpu_objects_test's colour write mask on two attachments (card S89):
// the push block's colour written to both, so only each attachment's mask
// tells them apart.

struct Push {
	float4 color;
};

[[vk::push_constant]] ConstantBuffer<Push> pc : register(b0, space4);

struct FragmentOut {
	float4 first : SV_Target0;
	float4 second : SV_Target1;
};

[shader("fragment")]
FragmentOut objects_two_targets_frag() {
	FragmentOut fout;
	fout.first  = pc.color;
	fout.second = pc.color;
	return fout;
}
