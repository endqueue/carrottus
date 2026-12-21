// crgpu_objects_test's buffer ranges (card S96): set 0 is the output at 0
// (storage), a uniform buffer of 64 KiB at 1 (the most D3D12 reads of one,
// so the same declaration builds for every backend), a storage buffer at 2
// read at any byte, and a uniform buffer of 16 bytes at 3. Slot pc.slot of
// the output gets, 48 bytes a slot: the uniform at 1's element
// pc.big_index, the storage's 16 bytes at pc.storage_byte, the uniform at 3.

struct Big {
	uint4 v[4096];
};

struct Small {
	uint4 v;
};

[[vk::binding(0, 0)]] RWByteAddressBuffer output : register(u0, space0);
[[vk::binding(1, 0)]] ConstantBuffer<Big> big : register(b1, space0);
[[vk::binding(2, 0)]] RWByteAddressBuffer storage : register(u2, space0);
[[vk::binding(3, 0)]] ConstantBuffer<Small> small : register(b3, space0);

struct Push {
	uint slot;
	uint big_index;
	uint storage_byte;
};

[[vk::push_constant]] ConstantBuffer<Push> pc : register(b0, space4);

[shader("compute")]
[numthreads(1, 1, 1)]
void objects_range_comp() {
	const uint at = pc.slot * 48u;
	output.Store4(at, big.v[pc.big_index]);
	output.Store4(at + 16u, storage.Load4(pc.storage_byte));
	output.Store4(at + 32u, small.v);
}
