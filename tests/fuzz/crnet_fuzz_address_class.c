/*
 * crnet_fuzz_address_class - an address policy's classifier
 * (src/net/crnetaddressclass.c, card S101, T1) over any address, against
 * a second, plainer implementation here: one if per prefix, each embedded
 * form decoded by hand, written from crnet.h's CRNET_ADDRESS_CLASS and not
 * from the classifier's table.
 *
 * The input is: byte 0, the family (bit 0: IPv6), a caller's NAT64 prefix
 * length (bits 1 to 3: none, /32, /40, /48, /56, /64, /96) and a table
 * entry (bit 4: one, bit 5: its family IPv6); then 16 bytes of address, 16
 * of the NAT64 prefix, 16 of the table entry's address and one of its
 * prefix length.
 */

#include "crfuzz.h"

#include "net/crnetaddressclass.h"

#include <stdbool.h>
#include <string.h>

enum {
	L  = CRNET_ADDRESS_CLASS_LOOPBACK,
	P  = CRNET_ADDRESS_CLASS_PRIVATE,
	S  = CRNET_ADDRESS_CLASS_SHARED,
	U  = CRNET_ADDRESS_CLASS_UNIQUE_LOCAL,
	K  = CRNET_ADDRESS_CLASS_LINK_LOCAL,
	SL = CRNET_ADDRESS_CLASS_SITE_LOCAL,
	Z  = CRNET_ADDRESS_CLASS_UNSPECIFIED,
	M  = CRNET_ADDRESS_CLASS_MULTICAST,
	B  = CRNET_ADDRESS_CLASS_BROADCAST,
	R  = CRNET_ADDRESS_CLASS_RESERVED,
	N  = CRNET_ADDRESS_CLASS_NOT_GLOBAL,
	TM = CRNET_ADDRESS_CLASS_THIS_MACHINE,
	OL = CRNET_ADDRESS_CLASS_ON_LINK,
};

struct plain_table {
	bool     present, six;
	uint8_t  bytes[16];
	uint32_t length;
};

static bool bits_equal(const uint8_t *a, const uint8_t *b, uint32_t bits) {
	for (uint32_t i = 0; i < bits; ++i) {
		const uint8_t mask = (uint8_t)(0x80u >> (i % 8));
		if ((a[i / 8] & mask) != (b[i / 8] & mask))
			return false;
	}
	return true;
}

static uint32_t plain_table(const uint8_t *bytes, bool six, const struct plain_table *t) {
	if (!t->present || t->six != six)
		return 0;
	uint32_t       c    = 0;
	const uint32_t full = six ? 128 : 32;
	if (bits_equal(bytes, t->bytes, full))
		c |= TM;
	if (t->length <= full && bits_equal(bytes, t->bytes, t->length))
		c |= OL;
	return c;
}

static uint32_t plain_v4(uint32_t a, const struct plain_table *t) {
	uint8_t bytes[16] = {(uint8_t)(a >> 24), (uint8_t)(a >> 16), (uint8_t)(a >> 8), (uint8_t)a};
	uint32_t c        = plain_table(bytes, false, t);
	if (a == 0)
		c |= L;
	if ((a >> 24) == 0)
		c |= Z;
	if ((a >> 24) == 10)
		c |= P;
	if ((a >> 22) == ((100u << 2) | 1u)) // 100.64/10
		c |= S;
	if ((a >> 24) == 127)
		c |= L;
	if ((a >> 16) == ((169u << 8) | 254u))
		c |= K;
	if ((a >> 20) == ((172u << 4) | 1u)) // 172.16/12
		c |= P;
	if ((a >> 16) == ((192u << 8) | 168u))
		c |= P;
	if ((a >> 28) == 14)
		c |= M;
	if ((a >> 28) == 15 && a != 0xffffffffu)
		c |= R;
	if (a == 0xffffffffu)
		c |= B;
	if ((a >> 8) == 0xc00000u) // 192.0.0/24
		c |= N;
	if ((a >> 8) == 0xc00002u) // 192.0.2/24
		c |= N;
	if ((a >> 17) == (0xc612u >> 1)) // 198.18/15
		c |= N;
	if ((a >> 8) == 0xc63364u) // 198.51.100/24
		c |= N;
	if ((a >> 8) == 0xcb0071u) // 203.0.113/24
		c |= N;
	return c;
}

static uint32_t v4_at(const uint8_t *b, int i0, int i1, int i2, int i3) {
	return ((uint32_t)b[i0] << 24) | ((uint32_t)b[i1] << 16) | ((uint32_t)b[i2] << 8) | b[i3];
}

static bool all_zero(const uint8_t *b, int from, int to) {
	for (int i = from; i < to; ++i)
		if (b[i])
			return false;
	return true;
}

/* Where a NAT64 prefix of `length` puts its IPv4 address (RFC 6052 2.2). */
static uint32_t nat64_decode(const uint8_t *b, int length) {
	switch (length) {
	case 32: return v4_at(b, 4, 5, 6, 7);
	case 40: return v4_at(b, 5, 6, 7, 9);
	case 48: return v4_at(b, 6, 7, 9, 10);
	case 56: return v4_at(b, 7, 9, 10, 11);
	case 64: return v4_at(b, 9, 10, 11, 12);
	default: return v4_at(b, 12, 13, 14, 15);
	}
}

static uint32_t plain_v6(const uint8_t *b, const uint8_t *nat64, int nat64_length, const struct plain_table *t) {
	uint32_t inner   = 0;
	bool     decoded = false;
	const uint16_t w0 = (uint16_t)((b[0] << 8) | b[1]);
	const uint16_t w1 = (uint16_t)((b[2] << 8) | b[3]);
	// Mapped.
	if (all_zero(b, 0, 10) && b[10] == 0xff && b[11] == 0xff) {
		inner |= plain_v4(v4_at(b, 12, 13, 14, 15), t);
		decoded = true;
	}
	// Compatible, but :: and ::1.
	if (all_zero(b, 0, 12) && !(all_zero(b, 12, 15) && b[15] <= 1)) {
		inner |= plain_v4(v4_at(b, 12, 13, 14, 15), t);
		decoded = true;
	}
	// Translated.
	if (all_zero(b, 0, 8) && b[8] == 0xff && b[9] == 0xff && b[10] == 0 && b[11] == 0) {
		inner |= plain_v4(v4_at(b, 12, 13, 14, 15), t);
		decoded = true;
	}
	// NAT64 well-known.
	if (w0 == 0x0064 && w1 == 0xff9b && all_zero(b, 4, 12)) {
		inner |= plain_v4(v4_at(b, 12, 13, 14, 15), t);
		decoded = true;
	}
	// NAT64 local use, every length.
	if (w0 == 0x0064 && w1 == 0xff9b && b[4] == 0 && b[5] == 1) {
		inner |= plain_v4(nat64_decode(b, 48), t) | plain_v4(nat64_decode(b, 56), t) | plain_v4(nat64_decode(b, 64), t) | plain_v4(nat64_decode(b, 96), t);
		decoded = true;
	}
	// The caller's.
	if (nat64_length && bits_equal(b, nat64, (uint32_t)nat64_length)) {
		inner |= plain_v4(nat64_decode(b, nat64_length), t);
		decoded = true;
	}
	// 6to4.
	if (w0 == 0x2002) {
		inner |= plain_v4(v4_at(b, 2, 3, 4, 5), t);
		decoded = true;
	}
	// Teredo: server, and client inverted.
	if (w0 == 0x2001 && w1 == 0) {
		inner |= plain_v4(v4_at(b, 4, 5, 6, 7), t) | plain_v4(~v4_at(b, 12, 13, 14, 15), t);
		decoded = true;
	}

	uint32_t c = 0;
	if (decoded) {
		c = inner;
	} else {
		c = plain_table(b, true, t);
		if (all_zero(b, 0, 16))
			c |= L | Z;
		else if (all_zero(b, 0, 15) && b[15] == 1)
			c |= L;
		if (b[0] == 0xff)
			c |= M;
		if ((b[0] & 0xfe) == 0xfc)
			c |= U;
		if (b[0] == 0xfe && (b[1] & 0xc0) == 0x80)
			c |= K;
		if (b[0] == 0xfe && (b[1] & 0xc0) == 0xc0)
			c |= SL;
		const bool global = (b[0] & 0xe0) == 0x20;
		if (w0 == 0x2001 && w1 == 0x0db8)
			c |= N;
		if (w0 == 0x3fff && (b[2] & 0xf0) == 0)
			c |= N;
		if (w0 == 0x2001 && w1 == 0x0002 && b[4] == 0 && b[5] == 0)
			c |= N;
		if (w0 == 0x2001 && (w1 & 0xfff0) == 0x0010)
			c |= N;
		if (w0 == 0x2001 && (w1 & 0xfff0) == 0x0020)
			c |= N;
		if (w0 == 0x0100 && all_zero(b, 2, 8))
			c |= N;
		if (w0 == 0x3ffe)
			c |= N;
		const uint32_t named = L | Z | M | U | K | SL;
		if (!global && !(c & named))
			c |= N;
	}
	// ISATAP, added.
	if (b[9] == 0 && b[10] == 0x5e && b[11] == 0xfe && (b[8] == 0 || b[8] == 2))
		c |= plain_v4(v4_at(b, 12, 13, 14, 15), t);
	return c;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	crfuzz_reader reader = {data, size};
	const uint8_t shape  = crfuzz_byte(&reader);
	const bool    six    = (shape & 1) != 0;
	static const int lengths[8] = {0, 32, 40, 48, 56, 64, 96, 0};
	const int     nat64_length  = lengths[(shape >> 1) & 7];

	crnet_address address;
	memset(&address, 0, sizeof(address));
	address.family = six ? CRNET_ADDRESS_FAMILY_IPV6 : CRNET_ADDRESS_FAMILY_IPV4;
	for (int i = 0; i < 16; ++i)
		address.bytes[i] = crfuzz_byte(&reader);
	if (!six)
		memset(address.bytes + 4, 0, 12);

	crnet_address_prefix nat64;
	memset(&nat64, 0, sizeof(nat64));
	nat64.family = CRNET_ADDRESS_FAMILY_IPV6;
	nat64.length = (uint8_t)nat64_length;
	for (int i = 0; i < 16; ++i)
		nat64.bytes[i] = crfuzz_byte(&reader);
	for (int i = 0; i < 128; ++i)
		if (i >= nat64_length)
			nat64.bytes[i / 8] &= (uint8_t)~(0x80u >> (i % 8));

	struct plain_table          table;
	struct crnet_local_address local;
	memset(&table, 0, sizeof(table));
	memset(&local, 0, sizeof(local));
	table.present = (shape & 0x10) != 0;
	table.six     = (shape & 0x20) != 0;
	for (int i = 0; i < 16; ++i)
		table.bytes[i] = crfuzz_byte(&reader);
	if (!table.six)
		memset(table.bytes + 4, 0, 12);
	const uint8_t length_byte = crfuzz_byte(&reader);
	table.length              = length_byte == 0xff ? CRNET_ADDRESS_PREFIX_LENGTH_UNKNOWN : (uint32_t)length_byte % (table.six ? 129u : 33u);
	local.family              = table.six ? CRNET_ADDRESS_FAMILY_IPV6 : CRNET_ADDRESS_FAMILY_IPV4;
	memcpy(local.bytes, table.bytes, 16);
	local.prefix_length = table.length;

	const uint32_t got  = crnet_address_classes(&address, nat64_length ? &nat64 : NULL, nat64_length ? 1 : 0, table.present ? &local : NULL, table.present ? 1 : 0);
	const uint32_t want = six ? plain_v6(address.bytes, nat64.bytes, nat64_length, &table) : plain_v4(v4_at(address.bytes, 0, 1, 2, 3), &table);
	if (got != want)
		fprintf(stderr, "classes 0x%x, the plain reading 0x%x\n", got, want);
	CRFUZZ_CHECK(got == want);
	return 0;
}
