/*
 * crnet_address_class_test - an address policy's classes and check from
 * inside (src/net/crnetaddressclass.c), card S101,
 * crnet_http_address_policy_draft.h "Tests", T1:
 *
 * - every row an address and its bits, written here by hand as
 *   CRNET_ADDRESS_CLASS names and never computed from the classifier's
 *   table: each prefix's first and last address and the address just
 *   outside each end;
 * - every IPv4 row again inside each form embedded in IPv6 (mapped,
 *   compatible, translated, NAT64's well-known prefix, 6to4, Teredo,
 *   ISATAP), built by this file's own encoders from the RFCs' layouts;
 * - the local-use NAT64 prefix's union of lengths, the near misses;
 * - crnet_address_refused(): refused prefixes of each family, length 0
 *   included, an IPv4 prefix matching each embedded form, the caller's
 *   NAT64 prefixes at each length, allowed prefixes;
 * - THIS_MACHINE and ON_LINK against a made table (the seam).
 *
 * Seen failing: a row's bits differ, printed with the address and both
 * values. No network: a ctest on every platform.
 */

#include "net/crnetaddressclass.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int g_passed, g_failed;

static void check(bool ok, const char *format, ...) {
	va_list arguments;
	va_start(arguments, format);
	if (!ok) {
		printf("  FAIL  ");
		vprintf(format, arguments);
		printf("\n");
	}
	va_end(arguments);
	if (ok)
		g_passed++;
	else
		g_failed++;
}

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

static crnet_address make(const char *text) {
	crnet_address address;
	memset(&address, 0, sizeof(address));
	if (crnet_address_from_string(text, 0, 0, &address) != CR_SUCCESS)
		check(false, "the test's own row \"%s\" isn't an address", text);
	return address;
}

static crnet_address make6(const uint8_t bytes[16]) {
	crnet_address address;
	memset(&address, 0, sizeof(address));
	address.family = CRNET_ADDRESS_FAMILY_IPV6;
	memcpy(address.bytes, bytes, 16);
	return address;
}

static void text_of(const crnet_address *address, char *out) {
	if (crnet_address_to_string(address, out) != CR_SUCCESS)
		snprintf(out, CRNET_MAX_ADDRESS_STRING_LEN, "(no text)");
}

/* The classes with no table and no NAT64 prefix, and again with a port and
 * a scope: the same answer. */
static void expect_bits(const crnet_address *address, uint32_t want, const char *form) {
	char text[CRNET_MAX_ADDRESS_STRING_LEN];
	text_of(address, text);
	uint32_t got = crnet_address_classes(address, NULL, 0, NULL, 0);
	check(got == want, "%s %s: classes 0x%x, written 0x%x", form, text, got, want);
	crnet_address varied = *address;
	varied.port          = 443;
	varied.scope_id      = 7;
	got                  = crnet_address_classes(&varied, NULL, 0, NULL, 0);
	check(got == want, "%s %s with port 443 and scope 7: classes 0x%x, written 0x%x", form, text, got, want);
}

struct row {
	const char *text;
	uint32_t    bits;
};

/* IPv4: each class's prefix's first and last address and the one just
 * outside each end. */
static const struct row g_v4[] = {
    {"0.0.0.0", Z | L},
    {"0.0.0.1", Z},
    {"0.255.255.255", Z},
    {"1.0.0.0", 0},
    {"8.8.8.8", 0},
    {"9.255.255.255", 0},
    {"10.0.0.0", P},
    {"10.255.255.255", P},
    {"11.0.0.0", 0},
    {"100.63.255.255", 0},
    {"100.64.0.0", S},
    {"100.127.255.255", S},
    {"100.128.0.0", 0},
    {"126.255.255.255", 0},
    {"127.0.0.0", L},
    {"127.0.0.1", L},
    {"127.255.255.255", L},
    {"128.0.0.0", 0},
    {"169.253.255.255", 0},
    {"169.254.0.0", K},
    {"169.254.255.255", K},
    {"169.255.0.0", 0},
    {"172.15.255.255", 0},
    {"172.16.0.0", P},
    {"172.31.255.255", P},
    {"172.32.0.0", 0},
    {"191.255.255.255", 0},
    {"192.0.0.0", N},
    {"192.0.0.2", N},
    {"192.0.0.255", N},
    {"192.0.1.0", 0},
    {"192.0.1.255", 0},
    {"192.0.2.0", N},
    {"192.0.2.255", N},
    {"192.0.3.0", 0},
    {"192.167.255.255", 0},
    {"192.168.0.0", P},
    {"192.168.255.255", P},
    {"192.169.0.0", 0},
    {"198.17.255.255", 0},
    {"198.18.0.0", N},
    {"198.19.255.255", N},
    {"198.20.0.0", 0},
    {"198.51.99.255", 0},
    {"198.51.100.0", N},
    {"198.51.100.255", N},
    {"198.51.101.0", 0},
    {"203.0.112.255", 0},
    {"203.0.113.0", N},
    {"203.0.113.255", N},
    {"203.0.114.0", 0},
    {"223.255.255.255", 0},
    {"224.0.0.0", M},
    {"239.255.255.255", M},
    {"240.0.0.0", R},
    {"255.255.255.254", R},
    {"255.255.255.255", B},
};

/* IPv6, the forms' own bounds among them. */
static const struct row g_v6[] = {
    {"::", L | Z},
    {"::1", L},
    {"::2", Z}, // IPv4-compatible, 0.0.0.2
    {"1fff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"2000::", 0},
    {"2606:4700::1111", 0},
    {"3ffd:ffff:ffff:ffff:ffff:ffff:ffff:ffff", 0},
    {"3ffe::", N},
    {"3ffe:ffff:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"3fff::", N},
    {"3fff:fff:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"3fff:1000::", 0},
    {"3fff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", 0},
    {"4000::", N},
    {"100::", N},
    {"100::ffff:ffff:ffff:ffff", N},
    {"fbff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"fc00::", U},
    {"fdff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", U},
    {"fe00::", N},
    {"fe7f:ffff:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"fe80::", K},
    {"febf:ffff:ffff:ffff:ffff:ffff:ffff:ffff", K},
    {"fec0::", SL},
    {"feff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", SL},
    {"ff00::", M},
    {"ff02::1", M},
    {"ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", M},
    // 2001::/23's blocks, Teredo's /32 at its start.
    {"2000:ffff:ffff:ffff:ffff:ffff:ffff:ffff", 0},
    {"2001::", Z | L | B},                         // Teredo: server 0.0.0.0, client ~0 = 255.255.255.255
    {"2001:0:ffff:ffff:ffff:ffff:ffff:ffff", B | Z | L}, // server 255.255.255.255, client ~ffffffff = 0.0.0.0
    {"2001:1::", 0},
    {"2001:1:ffff:ffff:ffff:ffff:ffff:ffff", 0},
    {"2001:2::", N},
    {"2001:2:0:ffff:ffff:ffff:ffff:ffff", N},
    {"2001:2:1::", 0},
    {"2001:f:ffff:ffff:ffff:ffff:ffff:ffff", 0},
    {"2001:10::", N},
    {"2001:1f:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"2001:20::", N},
    {"2001:2f:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"2001:30::", 0},
    {"2001:db7:ffff:ffff:ffff:ffff:ffff:ffff", 0},
    {"2001:db8::", N},
    {"2001:db8:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"2001:db9::", 0},
    // 6to4's /16.
    {"2001:ffff:ffff:ffff:ffff:ffff:ffff:ffff", 0},
    {"2002::", Z | L},
    {"2002:ffff:ffff:ffff:ffff:ffff:ffff:ffff", B},
    {"2003::", 0},
    {"2002:7f00:1::", L},
    // Teredo's server 127.0.0.1; its client field 0, inverted, is
    // 255.255.255.255: both classed.
    {"2001:0:7f00:1::", L | B},
    // NAT64's well-known /96 and its edges.
    {"64:ff9a:ffff:ffff:ffff:ffff:ffff:ffff", N},
    {"64:ff9b::", Z | L},
    {"64:ff9b::ffff:ffff", B},
    {"64:ff9b::1:0:0", N},
    {"64:ff9b::1:7f00:1", N},
    {"64:ff9b:2::7f00:1", N},
    // Near misses of the mapped, compatible and translated forms.
    {"::fffe:7f00:1", N},
    {"::1:ffff:7f00:1", N},
    {"::ffff:1:7f00:1", N},
    {"0:0:0:1::ffff:7f00:1", N},
    {"::ffff:0.0.0.0", Z | L},
    {"::ffff:255.255.255.255", B},
    {"::ffff:0:0.0.0.0", Z | L},
    // ISATAP: added to the prefix's own.
    {"fe80::5efe:7f00:1", K | L},
    {"fe80::200:5efe:7f00:1", K | L},
    {"fe80::5eff:7f00:1", K},
    {"fe80::300:5efe:7f00:1", K},
    {"2001:db9::5efe:a00:1", P},
    {"2001:db8::5efe:a00:1", N | P},
};

static uint32_t v4_of(const char *text) {
	crnet_address address = make(text);
	return ((uint32_t)address.bytes[0] << 24) | ((uint32_t)address.bytes[1] << 16) | ((uint32_t)address.bytes[2] << 8) | address.bytes[3];
}

static void put_v4(uint8_t *at, uint32_t v4) {
	at[0] = (uint8_t)(v4 >> 24);
	at[1] = (uint8_t)(v4 >> 16);
	at[2] = (uint8_t)(v4 >> 8);
	at[3] = (uint8_t)v4;
}

/* Each IPv4 row inside each embedded form, built here (RFC 4291 2.5.5.1
 * and .2, RFC 2765 2.1, RFC 6052 2.1, RFC 3056 2, RFC 4380 4, RFC 5214
 * 6.1): each classed as the row. */
static void embedded_rows(void) {
	for (size_t i = 0; i < sizeof(g_v4) / sizeof(g_v4[0]); ++i) {
		const uint32_t v4   = v4_of(g_v4[i].text);
		const uint32_t want = g_v4[i].bits;
		char           form[96];
		uint8_t        b[16];

		memset(b, 0, 16);
		b[10] = b[11] = 0xff;
		put_v4(b + 12, v4);
		snprintf(form, sizeof(form), "mapped(%s)", g_v4[i].text);
		crnet_address a = make6(b);
		expect_bits(&a, want, form);

		// ::/128 and ::1/128 aren't the compatible form.
		if (v4 > 1) {
			memset(b, 0, 16);
			put_v4(b + 12, v4);
			snprintf(form, sizeof(form), "compatible(%s)", g_v4[i].text);
			a = make6(b);
			expect_bits(&a, want, form);
		}

		memset(b, 0, 16);
		b[8] = b[9] = 0xff;
		put_v4(b + 12, v4);
		snprintf(form, sizeof(form), "translated(%s)", g_v4[i].text);
		a = make6(b);
		expect_bits(&a, want, form);

		memset(b, 0, 16);
		b[1] = 0x64;
		b[2] = 0xff;
		b[3] = 0x9b;
		put_v4(b + 12, v4);
		snprintf(form, sizeof(form), "nat64(%s)", g_v4[i].text);
		a = make6(b);
		expect_bits(&a, want, form);

		memset(b, 0, 16);
		b[0] = 0x20;
		b[1] = 0x02;
		put_v4(b + 2, v4);
		b[15] = 1;
		snprintf(form, sizeof(form), "6to4(%s)", g_v4[i].text);
		a = make6(b);
		expect_bits(&a, want, form);

		// Teredo: the row as the server and, inverted, as the client.
		memset(b, 0, 16);
		b[0] = 0x20;
		b[1] = 0x01;
		put_v4(b + 4, v4);
		put_v4(b + 12, ~v4);
		snprintf(form, sizeof(form), "teredo(%s)", g_v4[i].text);
		a = make6(b);
		expect_bits(&a, want, form);

		// ISATAP under a global prefix (2001:db9::/32, in no class): the
		// row's classes alone.
		memset(b, 0, 16);
		b[0] = 0x20;
		b[1] = 0x01;
		b[2] = 0x0d;
		b[3] = 0xb9;
		b[10] = 0x5e;
		b[11] = 0xfe;
		put_v4(b + 12, v4);
		snprintf(form, sizeof(form), "isatap(%s)", g_v4[i].text);
		a = make6(b);
		expect_bits(&a, want, form);
		b[8] = 0x02;
		snprintf(form, sizeof(form), "isatap-u(%s)", g_v4[i].text);
		a = make6(b);
		expect_bits(&a, want, form);
	}
}

/* 64:ff9b:1::/48 decoded at /48, /56, /64 and /96 (RFC 6052 2.2, byte 8
 * the u octet, ignored), the union classed. */
static void local_use_nat64(void) {
	for (uint8_t u = 0; u < 2; ++u) {
		uint8_t b[16] = {0x00, 0x64, 0xff, 0x9b, 0x00, 0x01};
		// Every length 8.8.8.8.
		for (int i = 6; i < 16; ++i)
			b[i] = 8;
		b[8]          = u;
		crnet_address a = make6(b);
		expect_bits(&a, 0, u ? "local-use NAT64, all four global, u 1" : "local-use NAT64, all four global, u 0");
		// /48's first byte 127: 127.8.8.8 there, 8.8.8.8 at the others.
		b[6] = 127;
		a    = make6(b);
		expect_bits(&a, L, u ? "local-use NAT64, /48 inner 127.x, u 1" : "local-use NAT64, /48 inner 127.x, u 0");
		b[6] = 8;
		// /96 alone 10.0.0.1: bytes 12 to 15; byte 12 is /64's last too.
		b[12] = 10;
		b[13] = 0;
		b[14] = 0;
		b[15] = 1;
		a     = make6(b);
		expect_bits(&a, P, "local-use NAT64, /96 inner 10.0.0.1, /64 inner 8.8.8.10");
		// /56 alone: its first byte is byte 7, which /48 shares as its
		// second; 224 there is 8.224.8.8 at /48 (global) and 224.8.8.8 at /56.
		for (int i = 6; i < 16; ++i)
			b[i] = 8;
		b[8] = u;
		b[7] = 224;
		a    = make6(b);
		expect_bits(&a, M, "local-use NAT64, /56 inner 224.x");
	}
	// The /48's last address, and just outside it.
	uint8_t b[16];
	memset(b, 0xff, 16);
	b[0] = 0x00;
	b[1] = 0x64;
	b[2] = 0xff;
	b[3] = 0x9b;
	b[4] = 0x00;
	b[5] = 0x02;
	memset(b + 6, 8, 10);
	crnet_address a = make6(b);
	expect_bits(&a, N, "64:ff9b:2:: (outside the local-use /48)");
}

/* A policy over arrays on the stack. */
static struct crnet_address_policy policy_of(uint32_t refused, crnet_address_prefix *refused_prefixes, uint32_t refused_count, crnet_address_prefix *nat64,
                                             uint32_t nat64_count, crnet_address_prefix *allowed, uint32_t allowed_count) {
	struct crnet_address_policy policy;
	memset(&policy, 0, sizeof(policy));
	policy.refused              = refused;
	policy.latest_check         = CRNET_ADDRESS_CHECK_BEFORE_END;
	policy.refused_prefixes     = refused_prefixes;
	policy.refused_prefix_count = refused_count;
	policy.nat64_prefixes       = nat64;
	policy.nat64_prefix_count   = nat64_count;
	policy.allowed_prefixes     = allowed;
	policy.allowed_prefix_count = allowed_count;
	return policy;
}

static crnet_address_prefix prefix_of(const char *text, uint8_t length) {
	crnet_address        address = make(text);
	crnet_address_prefix prefix;
	memset(&prefix, 0, sizeof(prefix));
	prefix.family = address.family;
	memcpy(prefix.bytes, address.bytes, 16);
	prefix.length = length;
	return prefix;
}

static void expect_judged(const struct crnet_address_policy *policy, const crnet_address *address, bool refused, CRNET_ADDRESS_REFUSAL reason,
                          uint32_t prefix_index, const char *what) {
	struct crnet_address_verdict verdict;
	memset(&verdict, 0xab, sizeof(verdict));
	const bool got = crnet_address_refused(policy, address, NULL, 0, &verdict);
	char       text[CRNET_MAX_ADDRESS_STRING_LEN];
	text_of(address, text);
	check(got == refused && verdict.reason == reason && verdict.prefix_index == prefix_index,
	      "%s (%s): refused %d reason %d prefix %u, expected %d, %d, %u", what, text, got, (int)verdict.reason, verdict.prefix_index, refused, (int)reason,
	      prefix_index);
	check(verdict.classes == crnet_address_classes(address, policy->nat64_prefixes, policy->nat64_prefix_count, NULL, 0), "%s: the verdict's classes are the address's",
	      what);
}

static void refused_rows(void) {
	// Length 0 of each family: everything of that family, and IPv4's every
	// embedded IPv4 address too; never the other family's own addresses.
	crnet_address_prefix any4 = prefix_of("0.0.0.0", 0);
	crnet_address_prefix any6 = prefix_of("::", 0);
	struct crnet_address_policy policy = policy_of(0, &any4, 1, NULL, 0, NULL, 0);
	crnet_address a = make("8.8.8.8");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_PREFIX, 0, "0.0.0.0/0, an IPv4 address");
	a = make("::ffff:8.8.8.8");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_PREFIX, 0, "0.0.0.0/0, a mapped address");
	a = make("2606:4700::1111");
	expect_judged(&policy, &a, false, CRNET_ADDRESS_REFUSAL_NONE, UINT32_MAX, "0.0.0.0/0, an IPv6 address with none embedded");
	policy = policy_of(0, &any6, 1, NULL, 0, NULL, 0);
	a      = make("2606:4700::1111");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_PREFIX, 0, "::/0, an IPv6 address");
	a = make("8.8.8.8");
	expect_judged(&policy, &a, false, CRNET_ADDRESS_REFUSAL_NONE, UINT32_MAX, "::/0, an IPv4 address");

	// The second of two prefixes, of each family, and its edges.
	crnet_address_prefix two[2] = {prefix_of("2001:db8:aa::", 48), prefix_of("93.184.0.0", 16)};
	policy                      = policy_of(0, two, 2, NULL, 0, NULL, 0);
	a                           = make("93.184.215.14");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_PREFIX, 1, "93.184.0.0/16");
	a = make("93.185.0.0");
	expect_judged(&policy, &a, false, CRNET_ADDRESS_REFUSAL_NONE, UINT32_MAX, "93.184.0.0/16, just outside");
	a = make("2001:db8:aa:ffff:ffff:ffff:ffff:ffff");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_PREFIX, 0, "2001:db8:aa::/48, its last");
	a = make("2001:db8:ab::");
	expect_judged(&policy, &a, false, CRNET_ADDRESS_REFUSAL_NONE, UINT32_MAX, "2001:db8:aa::/48, just outside");

	// An IPv4 prefix matching each embedded form.
	crnet_address_prefix google = prefix_of("8.8.8.0", 24);
	policy                      = policy_of(0, &google, 1, NULL, 0, NULL, 0);
	const char *forms[]         = {"::ffff:8.8.8.8", "::8.8.8.8", "::ffff:0:8.8.8.8", "64:ff9b::8.8.8.8", "2002:808:808::1", "2001:0:808:808::f7f7:f7f7",
	                               "2001:0:101:101::f7f7:f7f7", "2001:db9::5efe:808:808", "fe80::200:5efe:808:808", "64:ff9b:1::808:808"};
	for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); ++i) {
		a = make(forms[i]);
		expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_PREFIX, 0, "8.8.8.0/24 embedded");
	}
	a = make("2001:4860::8888");
	expect_judged(&policy, &a, false, CRNET_ADDRESS_REFUSAL_NONE, UINT32_MAX, "8.8.8.0/24, an IPv6 address with no form");

	// The caller's NAT64 prefix at each length, u octet 1 below /96: the
	// inner 127.0.0.1 classed LOOPBACK alone (2001:db8::/32 is NOT_GLOBAL
	// without the prefix).
	const uint8_t lengths[] = {32, 40, 48, 56, 64, 96};
	for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
		const uint8_t        length = lengths[i];
		crnet_address_prefix nat64  = prefix_of("2001:db8::", length);
		nat64.bytes[4]              = 0x64; // bits within every length from 40 on
		if (length == 32)
			nat64.bytes[4] = 0;
		uint8_t b[16];
		memcpy(b, nat64.bytes, 16);
		const uint8_t v4[4] = {127, 0, 0, 1};
		static const int at[6][4] = {{4, 5, 6, 7}, {5, 6, 7, 9}, {6, 7, 9, 10}, {7, 9, 10, 11}, {9, 10, 11, 12}, {12, 13, 14, 15}};
		for (int k = 0; k < 4; ++k)
			b[at[i][k]] = v4[k];
		if (length < 96)
			b[8] = 1;
		b[15] = length == 96 ? 1 : 0x5a; // the suffix past the address, anything
		a     = make6(b);
		char what[64];
		snprintf(what, sizeof(what), "the caller's NAT64 /%u, 127.0.0.1 inside", length);
		policy = policy_of(L, NULL, 0, &nat64, 1, NULL, 0);
		uint32_t classes = crnet_address_classes(&a, &nat64, 1, NULL, 0);
		check(classes == L, "%s: classes 0x%x, written 0x%x", what, classes, L);
		expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_CLASS, UINT32_MAX, what);
		policy = policy_of(L, NULL, 0, NULL, 0, NULL, 0);
		snprintf(what, sizeof(what), "/%u without the NAT64 prefix", length);
		expect_judged(&policy, &a, false, CRNET_ADDRESS_REFUSAL_NONE, UINT32_MAX, what);
	}

	// Allowed prefixes.
	crnet_address_prefix allowed = prefix_of("10.20.0.5", 32);
	policy                       = policy_of(P, NULL, 0, NULL, 0, &allowed, 1);
	a                            = make("10.20.0.5");
	expect_judged(&policy, &a, false, CRNET_ADDRESS_REFUSAL_NONE, UINT32_MAX, "10.20.0.5/32 allowed under PRIVATE");
	a = make("10.20.0.6");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_CLASS, UINT32_MAX, "10.20.0.6 beside an allowed /32 under PRIVATE");
	crnet_address_prefix ten = prefix_of("10.0.0.0", 8);
	policy                   = policy_of(L, NULL, 0, NULL, 0, &ten, 1);
	a                        = make("::1");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_CLASS, UINT32_MAX, "::1 under LOOPBACK with 10/8 allowed");
	crnet_address_prefix inner = prefix_of("10.20.0.0", 16);
	policy                     = policy_of(0, &ten, 1, NULL, 0, &inner, 1);
	a                          = make("10.20.0.5");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_PREFIX, 0, "an allowed /16 inside a refused /8");
	// Both a class and a prefix: CLASS, the prefix named.
	policy = policy_of(P, &ten, 1, NULL, 0, NULL, 0);
	a      = make("10.1.2.3");
	expect_judged(&policy, &a, true, CRNET_ADDRESS_REFUSAL_CLASS, 0, "PRIVATE and 10/8 both");
}

/* THIS_MACHINE and ON_LINK against a made table. */
static void local_rows(void) {
	struct crnet_local_address table[3];
	memset(table, 0, sizeof(table));
	crnet_address one = make("192.168.1.20");
	table[0].family    = one.family;
	memcpy(table[0].bytes, one.bytes, 16);
	table[0].prefix_length = 24;
	crnet_address two      = make("2001:db8:1::5");
	table[1].family        = two.family;
	memcpy(table[1].bytes, two.bytes, 16);
	table[1].prefix_length = 64;
	crnet_address three    = make("10.0.0.7");
	table[2].family        = three.family;
	memcpy(table[2].bytes, three.bytes, 16);
	table[2].prefix_length = CRNET_ADDRESS_PREFIX_LENGTH_UNKNOWN;

	const struct row rows[] = {
	    {"192.168.1.20", P | TM | OL},
	    {"192.168.1.99", P | OL},
	    {"192.168.2.1", P},
	    {"2001:db8:1::5", N | TM | OL},
	    {"2001:db8:1::99", N | OL},
	    {"2001:db8:2::5", N},
	    {"10.0.0.7", P | TM},
	    {"10.0.0.8", P},
	    {"::ffff:192.168.1.20", P | TM | OL},
	    {"8.8.8.8", 0},
	};
	for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
		crnet_address  a   = make(rows[i].text);
		const uint32_t got = crnet_address_classes(&a, NULL, 0, table, 3);
		check(got == rows[i].bits, "table, %s: classes 0x%x, written 0x%x", rows[i].text, got, rows[i].bits);
	}
	struct crnet_address_policy  policy = policy_of(TM, NULL, 0, NULL, 0, NULL, 0);
	struct crnet_address_verdict verdict;
	crnet_address                a = make("192.168.1.20");
	check(crnet_address_refused(&policy, &a, table, 3, &verdict) && verdict.reason == CRNET_ADDRESS_REFUSAL_CLASS, "THIS_MACHINE refuses the table's address");
	a = make("192.168.1.99");
	check(!crnet_address_refused(&policy, &a, table, 3, &verdict), "THIS_MACHINE leaves its neighbour");
	policy = policy_of(OL, NULL, 0, NULL, 0, NULL, 0);
	check(crnet_address_refused(&policy, &a, table, 3, &verdict) && verdict.reason == CRNET_ADDRESS_REFUSAL_CLASS, "ON_LINK refuses the neighbour");
}

/* The prefix rules crnet_address_policy_check() applies. */
static void prefix_validity(void) {
	crnet_address_prefix p = prefix_of("10.0.0.0", 8);
	check(crnet_address_prefix_valid(&p, false), "10.0.0.0/8 valid");
	check(!crnet_address_prefix_valid(&p, true), "10.0.0.0/8 no NAT64 prefix");
	p.length = 33;
	check(!crnet_address_prefix_valid(&p, false), "an IPv4 length of 33 refused");
	p        = prefix_of("10.0.0.1", 8);
	check(!crnet_address_prefix_valid(&p, false), "a bit past the length refused");
	p             = prefix_of("10.0.0.0", 8);
	p.reserved[1] = 1;
	check(!crnet_address_prefix_valid(&p, false), "reserved set refused");
	p        = prefix_of("10.0.0.0", 8);
	p.family = CRNET_ADDRESS_FAMILY_ANY;
	check(!crnet_address_prefix_valid(&p, false), "family ANY refused");
	p = prefix_of("64:ff9b:1::", 48);
	check(crnet_address_prefix_valid(&p, true), "a NAT64 /48 valid");
	p = prefix_of("64:ff9b::", 44);
	check(crnet_address_prefix_valid(&p, false) && !crnet_address_prefix_valid(&p, true), "a /44 a prefix, not a NAT64 one");
	p = prefix_of("::", 128);
	check(crnet_address_prefix_valid(&p, false), "::/128 valid");
	p.length = 129;
	check(!crnet_address_prefix_valid(&p, false), "an IPv6 length of 129 refused");
}

int main(void) {
	printf("crnet_address_class_test\n");
	for (size_t i = 0; i < sizeof(g_v4) / sizeof(g_v4[0]); ++i) {
		crnet_address a = make(g_v4[i].text);
		expect_bits(&a, g_v4[i].bits, "IPv4");
	}
	for (size_t i = 0; i < sizeof(g_v6) / sizeof(g_v6[0]); ++i) {
		crnet_address a = make(g_v6[i].text);
		expect_bits(&a, g_v6[i].bits, "IPv6");
	}
	embedded_rows();
	local_use_nat64();
	refused_rows();
	local_rows();
	prefix_validity();
	printf("\n%d passed, %d failed\n", g_passed, g_failed);
	return g_failed ? 1 : 0;
}
