// crgpu_objects_test's dynamic uniform offsets (card A3): three dynamic
// uniform buffers, two in set 0 (bindings 1 and 3, which its layout lists
// out of order) and one in set 1, each read at the offset the bind gave.
// Writes what it read into slot pc.slot of the output: one uint4 a slot.

struct Value {
	uint4 v;
};

[[vk::binding(0, 0)]] RWByteAddressBuffer output : register(u0, space0);
[[vk::binding(1, 0)]] ConstantBuffer<Value> a : register(b1, space0);
[[vk::binding(3, 0)]] ConstantBuffer<Value> b : register(b3, space0);
[[vk::binding(0, 1)]] ConstantBuffer<Value> c : register(b0, space1);

struct Push {
	uint slot;
};

[[vk::push_constant]] ConstantBuffer<Push> pc : register(b0, space4);

[shader("compute")]
[numthreads(1, 1, 1)]
void objects_dynamic_comp() {
	output.Store4(pc.slot * 16u, uint4(a.v.x, b.v.x, c.v.x, 0xD1u));
}
