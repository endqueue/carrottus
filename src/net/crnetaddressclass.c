/*
 * Carrottus Net: an address policy's classes and its check (card S101;
 * crnet.h, "Address policy"; crnetaddressclass.h says what each function
 * promises).
 *
 * The classes are a table of prefixes and nothing else, and the IPv4
 * forms embedded in IPv6 are decoded by their RFCs' layouts: no platform
 * call, no state. tests/crnet_address_class_test.c holds every row by hand
 * and tests/fuzz/crnet_fuzz_address_class.c a second, plainer reading.
 */

#include "crnetaddressclass.h"
#include "../crstructbase.h"

#include <string.h>

#if __cplusplus
extern "C" {
#endif

// --------------------------------------------------------------------------
// Prefixes
// --------------------------------------------------------------------------

/* Whether the first `bits` bits of `a` and `b` are the same. */
static bool crnet_bits_equal(const uint8_t *a, const uint8_t *b, uint32_t bits) {
	const uint32_t whole = bits / 8;
	if (memcmp(a, b, whole) != 0)
		return false;
	const uint32_t rest = bits % 8;
	if (rest == 0)
		return true;
	const uint8_t mask = (uint8_t)(0xFFu << (8 - rest));
	return (a[whole] & mask) == (b[whole] & mask);
}

bool crnet_address_prefix_valid(const crnet_address_prefix *prefix, bool nat64) {
	uint32_t full = 0;
	if (prefix->family == CRNET_ADDRESS_FAMILY_IPV4)
		full = 32;
	else if (prefix->family == CRNET_ADDRESS_FAMILY_IPV6)
		full = 128;
	else
		return false;
	if (prefix->length > full)
		return false;
	for (uint32_t i = prefix->length; i < 128; ++i)
		if (prefix->bytes[i / 8] & (0x80u >> (i % 8)))
			return false;
	if (prefix->reserved[0] || prefix->reserved[1] || prefix->reserved[2])
		return false;
	if (nat64) {
		const uint8_t l = prefix->length;
		if (prefix->family != CRNET_ADDRESS_FAMILY_IPV6 || !(l == 32 || l == 40 || l == 48 || l == 56 || l == 64 || l == 96))
			return false;
	}
	return true;
}

bool crnet_address_in_prefix(const crnet_address *address, const crnet_address_prefix *prefix) {
	return address->family == prefix->family && crnet_bits_equal(address->bytes, prefix->bytes, prefix->length);
}

// --------------------------------------------------------------------------
// The table of classes
// --------------------------------------------------------------------------

struct crnet_class_row {
	uint8_t  bytes[16];
	uint8_t  length;
	uint32_t classes;
};

// IPv4, every prefix crnet.h names (an address may be in several rows).
static const struct crnet_class_row crnet_v4_rows[] = {
    {{0, 0, 0, 0}, 32, CRNET_ADDRESS_CLASS_LOOPBACK},
    {{0}, 8, CRNET_ADDRESS_CLASS_UNSPECIFIED},
    {{10}, 8, CRNET_ADDRESS_CLASS_PRIVATE},
    {{100, 64}, 10, CRNET_ADDRESS_CLASS_SHARED},
    {{127}, 8, CRNET_ADDRESS_CLASS_LOOPBACK},
    {{169, 254}, 16, CRNET_ADDRESS_CLASS_LINK_LOCAL},
    {{172, 16}, 12, CRNET_ADDRESS_CLASS_PRIVATE},
    {{192, 0, 0}, 24, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{192, 0, 2}, 24, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{192, 168}, 16, CRNET_ADDRESS_CLASS_PRIVATE},
    {{198, 18}, 15, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{198, 51, 100}, 24, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{203, 0, 113}, 24, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{224}, 4, CRNET_ADDRESS_CLASS_MULTICAST},
};

// IPv6 outside the embedded forms. Outside 2000::/3 an address in none of
// these is NOT_GLOBAL as well (below).
static const struct crnet_class_row crnet_v6_rows[] = {
    {{0}, 128, CRNET_ADDRESS_CLASS_LOOPBACK | CRNET_ADDRESS_CLASS_UNSPECIFIED},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 128, CRNET_ADDRESS_CLASS_LOOPBACK},
    {{0xfc}, 7, CRNET_ADDRESS_CLASS_UNIQUE_LOCAL},
    {{0xfe, 0x80}, 10, CRNET_ADDRESS_CLASS_LINK_LOCAL},
    {{0xfe, 0xc0}, 10, CRNET_ADDRESS_CLASS_SITE_LOCAL},
    {{0xff}, 8, CRNET_ADDRESS_CLASS_MULTICAST},
    {{0x20, 0x01, 0x0d, 0xb8}, 32, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{0x3f, 0xff}, 20, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{0x20, 0x01, 0x00, 0x02, 0x00, 0x00}, 48, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{0x20, 0x01, 0x00, 0x10}, 28, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{0x20, 0x01, 0x00, 0x20}, 28, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{0x01, 0x00}, 64, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
    {{0x3f, 0xfe}, 16, CRNET_ADDRESS_CLASS_NOT_GLOBAL},
};

/* The classes that put an IPv6 address outside 2000::/3 in "another
 * class", so NOT_GLOBAL isn't added for being outside it. */
#define CRNET_CLASSES_NAMED_V6 \
	(CRNET_ADDRESS_CLASS_LOOPBACK | CRNET_ADDRESS_CLASS_UNSPECIFIED | CRNET_ADDRESS_CLASS_UNIQUE_LOCAL | CRNET_ADDRESS_CLASS_LINK_LOCAL | \
	 CRNET_ADDRESS_CLASS_SITE_LOCAL | CRNET_ADDRESS_CLASS_MULTICAST)

static uint32_t crnet_rows_classes(const struct crnet_class_row *rows, size_t count, const uint8_t *bytes) {
	uint32_t classes = 0;
	for (size_t i = 0; i < count; ++i)
		if (crnet_bits_equal(bytes, rows[i].bytes, rows[i].length))
			classes |= rows[i].classes;
	return classes;
}

/* THIS_MACHINE and ON_LINK of `bytes` (4 or 16 of them, by `family`). */
static uint32_t crnet_local_classes(CRNET_ADDRESS_FAMILY family, const uint8_t *bytes, const struct crnet_local_address *local, uint32_t local_count) {
	const uint32_t full    = family == CRNET_ADDRESS_FAMILY_IPV4 ? 32 : 128;
	uint32_t       classes = 0;
	for (uint32_t i = 0; i < local_count; ++i) {
		if (local[i].family != family)
			continue;
		if (crnet_bits_equal(bytes, local[i].bytes, full))
			classes |= CRNET_ADDRESS_CLASS_THIS_MACHINE;
		if (local[i].prefix_length <= full && crnet_bits_equal(bytes, local[i].bytes, local[i].prefix_length))
			classes |= CRNET_ADDRESS_CLASS_ON_LINK;
	}
	return classes;
}

static uint32_t crnet_v4_classes(const uint8_t v4[4], const struct crnet_local_address *local, uint32_t local_count) {
	uint8_t bytes[16] = {v4[0], v4[1], v4[2], v4[3]};
	uint32_t classes  = crnet_rows_classes(crnet_v4_rows, sizeof(crnet_v4_rows) / sizeof(crnet_v4_rows[0]), bytes);
	if (v4[0] >= 240)
		classes |= (v4[0] == 255 && v4[1] == 255 && v4[2] == 255 && v4[3] == 255) ? CRNET_ADDRESS_CLASS_BROADCAST : CRNET_ADDRESS_CLASS_RESERVED;
	return classes | crnet_local_classes(CRNET_ADDRESS_FAMILY_IPV4, bytes, local, local_count);
}

// --------------------------------------------------------------------------
// The forms embedded in IPv6
// --------------------------------------------------------------------------

/* Where RFC 6052 2.2 puts the IPv4 address under a prefix of `length`. */
static void crnet_nat64_decode(const uint8_t *b, uint32_t length, uint8_t out[4]) {
	static const uint8_t at[6][4] = {{4, 5, 6, 7}, {5, 6, 7, 9}, {6, 7, 9, 10}, {7, 9, 10, 11}, {9, 10, 11, 12}, {12, 13, 14, 15}};
	size_t               row      = length == 32 ? 0 : length == 40 ? 1 : length == 48 ? 2 : length == 56 ? 3 : length == 64 ? 4 : 5;
	for (int i = 0; i < 4; ++i)
		out[i] = b[at[row][i]];
}

static bool crnet_zero(const uint8_t *b, size_t from, size_t to) {
	for (size_t i = from; i < to; ++i)
		if (b[i])
			return false;
	return true;
}

/* Calls `visit` with every IPv4 address `b` (an IPv6 address) embeds, by
 * crnet.h's table and `nat64`. Returns whether any form other than ISATAP
 * matched: those addresses are classed by their inner addresses alone. */
typedef void (*crnet_inner_visit)(void *context, const uint8_t v4[4]);

static bool crnet_embedded(const uint8_t *b, const crnet_address_prefix *nat64, uint32_t nat64_count, crnet_inner_visit visit, void *context, bool *out_isatap) {
	bool    alone = false;
	uint8_t v4[4];

	// IPv4-mapped, ::ffff:0:0/96.
	if (crnet_zero(b, 0, 10) && b[10] == 0xff && b[11] == 0xff) {
		visit(context, b + 12);
		alone = true;
	}
	// IPv4-compatible, ::/96 but ::/128 and ::1/128.
	if (crnet_zero(b, 0, 12) && !(crnet_zero(b, 12, 15) && b[15] <= 1)) {
		visit(context, b + 12);
		alone = true;
	}
	// IPv4-translated, ::ffff:0:0:0/96.
	if (crnet_zero(b, 0, 8) && b[8] == 0xff && b[9] == 0xff && b[10] == 0 && b[11] == 0) {
		visit(context, b + 12);
		alone = true;
	}
	// NAT64's well-known prefix, 64:ff9b::/96.
	if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b && crnet_zero(b, 4, 12)) {
		visit(context, b + 12);
		alone = true;
	}
	// NAT64 for local use, 64:ff9b:1::/48: every length that fits.
	if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b && b[4] == 0x00 && b[5] == 0x01) {
		static const uint32_t lengths[4] = {48, 56, 64, 96};
		for (int i = 0; i < 4; ++i) {
			crnet_nat64_decode(b, lengths[i], v4);
			visit(context, v4);
		}
		alone = true;
	}
	// The caller's NAT64 prefixes.
	for (uint32_t i = 0; i < nat64_count; ++i) {
		if (crnet_bits_equal(b, nat64[i].bytes, nat64[i].length)) {
			crnet_nat64_decode(b, nat64[i].length, v4);
			visit(context, v4);
			alone = true;
		}
	}
	// 6to4, 2002::/16.
	if (b[0] == 0x20 && b[1] == 0x02) {
		visit(context, b + 2);
		alone = true;
	}
	// Teredo, 2001::/32: the server, and the client with every bit inverted.
	if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x00 && b[3] == 0x00) {
		visit(context, b + 4);
		for (int i = 0; i < 4; ++i)
			v4[i] = (uint8_t)~b[12 + i];
		visit(context, v4);
		alone = true;
	}
	// ISATAP's interface identifier, under any prefix: added to the rest.
	*out_isatap = (b[8] == 0x00 || b[8] == 0x02) && b[9] == 0x00 && b[10] == 0x5e && b[11] == 0xfe;
	if (*out_isatap)
		visit(context, b + 12);
	return alone;
}

struct crnet_class_visit {
	const struct crnet_local_address *local;
	uint32_t                          local_count;
	uint32_t                          classes;
};

static void crnet_class_visit(void *context, const uint8_t v4[4]) {
	struct crnet_class_visit *visit = (struct crnet_class_visit *)context;
	visit->classes |= crnet_v4_classes(v4, visit->local, visit->local_count);
}

uint32_t crnet_address_classes(
    const crnet_address *address,
    const crnet_address_prefix *nat64,
    uint32_t nat64_count,
    const struct crnet_local_address *local,
    uint32_t local_count) {
	if (address->family == CRNET_ADDRESS_FAMILY_IPV4)
		return crnet_v4_classes(address->bytes, local, local_count);
	if (address->family != CRNET_ADDRESS_FAMILY_IPV6)
		return 0;

	const uint8_t           *b     = address->bytes;
	struct crnet_class_visit inner = {local, local_count, 0};
	bool                     isatap = false;
	if (crnet_embedded(b, nat64, nat64_count, crnet_class_visit, &inner, &isatap))
		return inner.classes;

	uint32_t classes = crnet_rows_classes(crnet_v6_rows, sizeof(crnet_v6_rows) / sizeof(crnet_v6_rows[0]), b);
	if ((b[0] & 0xe0) != 0x20 && !(classes & CRNET_CLASSES_NAMED_V6))
		classes |= CRNET_ADDRESS_CLASS_NOT_GLOBAL;
	classes |= crnet_local_classes(CRNET_ADDRESS_FAMILY_IPV6, b, local, local_count);
	// ISATAP's inner address (already in inner.classes) is added to the
	// prefix's own.
	return classes | inner.classes;
}

// --------------------------------------------------------------------------
// The check
// --------------------------------------------------------------------------

struct crnet_prefix_visit {
	const crnet_address_prefix *prefixes;
	uint32_t                    count;
	uint32_t                    first; // the lowest index matched
};

static void crnet_prefix_visit(void *context, const uint8_t v4[4]) {
	struct crnet_prefix_visit *visit = (struct crnet_prefix_visit *)context;
	crnet_address              inner;
	memset(&inner, 0, sizeof(inner));
	inner.family = CRNET_ADDRESS_FAMILY_IPV4;
	memcpy(inner.bytes, v4, 4);
	for (uint32_t i = 0; i < visit->count && i < visit->first; ++i)
		if (crnet_address_in_prefix(&inner, &visit->prefixes[i]))
			visit->first = i;
}

/* The first refused prefix `address` is inside, an IPv4 prefix matching
 * IPv4 embedded in IPv6 too; UINT32_MAX for none. */
static uint32_t crnet_refused_prefix(const struct crnet_address_policy *policy, const crnet_address *address) {
	struct crnet_prefix_visit visit = {policy->refused_prefixes, policy->refused_prefix_count, UINT32_MAX};
	for (uint32_t i = 0; i < policy->refused_prefix_count; ++i) {
		if (crnet_address_in_prefix(address, &policy->refused_prefixes[i])) {
			visit.first = i;
			break;
		}
	}
	if (address->family == CRNET_ADDRESS_FAMILY_IPV6) {
		bool isatap = false;
		crnet_embedded(address->bytes, policy->nat64_prefixes, policy->nat64_prefix_count, crnet_prefix_visit, &visit, &isatap);
	}
	return visit.first;
}

bool crnet_address_refused(
    const struct crnet_address_policy *policy,
    const crnet_address *address,
    const struct crnet_local_address *local,
    uint32_t local_count,
    struct crnet_address_verdict *out_verdict) {
	out_verdict->classes      = crnet_address_classes(address, policy->nat64_prefixes, policy->nat64_prefix_count, local, local_count);
	out_verdict->prefix_index = crnet_refused_prefix(policy, address);
	out_verdict->reason       = CRNET_ADDRESS_REFUSAL_NONE;

	bool allowed = false;
	for (uint32_t i = 0; i < policy->allowed_prefix_count && !allowed; ++i)
		allowed = crnet_address_in_prefix(address, &policy->allowed_prefixes[i]);
	if (!allowed && (out_verdict->classes & policy->refused))
		out_verdict->reason = CRNET_ADDRESS_REFUSAL_CLASS;
	else if (out_verdict->prefix_index != UINT32_MAX)
		out_verdict->reason = CRNET_ADDRESS_REFUSAL_PREFIX;
	return out_verdict->reason != CRNET_ADDRESS_REFUSAL_NONE;
}

// --------------------------------------------------------------------------
// The policy desc, the object's copy
// --------------------------------------------------------------------------

CR_RESULT crnet_desc_chain_find(const CR_STRUCT_BASE *desc_base, CR_STRUCT_TYPE desc_type, const crnet_address_policy_desc **out_policy,
                                const crnet_tls_floor_desc **out_floor) {
	static const CR_STRUCT_TYPE accepted[2] = {CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC, CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC};
	const CR_STRUCT_BASE       *found[2]    = {NULL, NULL};
	*out_policy                             = NULL;
	*out_floor                              = NULL;
	const CR_RESULT result                  = cr_struct_check_chain(desc_base, desc_type, accepted, found, 2);
	if (result != CR_SUCCESS)
		return result;
	*out_policy = (const crnet_address_policy_desc *)found[0];
	*out_floor  = (const crnet_tls_floor_desc *)found[1];
	return CR_SUCCESS;
}

static bool crnet_prefix_array_valid(const crnet_address_prefix *prefixes, uint32_t count, bool nat64) {
	if ((prefixes == NULL) != (count == 0))
		return false;
	for (uint32_t i = 0; i < count; ++i)
		if (!crnet_address_prefix_valid(&prefixes[i], nat64))
			return false;
	return true;
}

CR_RESULT crnet_address_policy_check(const crnet_address_policy_desc *desc, CRNET_PROXY proxy_mode) {
	if ((desc->refused & ~(uint32_t)CRNET_ADDRESS_CLASS_ALL) != 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->refused == 0 && desc->refused_prefix_count == 0)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (!crnet_prefix_array_valid(desc->refused_prefixes, desc->refused_prefix_count, false) ||
	    !crnet_prefix_array_valid(desc->nat64_prefixes, desc->nat64_prefix_count, true) ||
	    !crnet_prefix_array_valid(desc->allowed_prefixes, desc->allowed_prefix_count, false))
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (desc->latest_check < CRNET_ADDRESS_CHECK_BEFORE_CONNECT || desc->latest_check > CRNET_ADDRESS_CHECK_BEFORE_END)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (proxy_mode != CRNET_PROXY_NONE)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	return CR_SUCCESS;
}

void crnet_address_policy_free(const CR_ALLOCATOR *allocator, struct crnet_address_policy *policy) {
	if (!policy)
		return;
	CR_DELETE_ARRAY(allocator, crnet_address_prefix, policy->refused_prefixes, policy->refused_prefix_count);
	CR_DELETE_ARRAY(allocator, crnet_address_prefix, policy->nat64_prefixes, policy->nat64_prefix_count);
	CR_DELETE_ARRAY(allocator, crnet_address_prefix, policy->allowed_prefixes, policy->allowed_prefix_count);
	CR_DELETE(allocator, struct crnet_address_policy, policy);
}

/* `count` prefixes copied into `*out`, NULL for 0; false when out of
 * memory. */
static bool crnet_prefix_array_copy(const CR_ALLOCATOR *allocator, const crnet_address_prefix *from, uint32_t count, crnet_address_prefix **out) {
	*out = NULL;
	if (count == 0)
		return true;
	*out = CR_NEW_ARRAY(allocator, crnet_address_prefix, count);
	if (!*out)
		return false;
	memcpy(*out, from, count * sizeof(*from));
	return true;
}

CR_RESULT crnet_address_policy_copy(const CR_ALLOCATOR *allocator, const crnet_address_policy_desc *desc, struct crnet_address_policy **out_policy) {
	*out_policy                         = NULL;
	struct crnet_address_policy *policy = CR_NEW_ZEROED(allocator, struct crnet_address_policy);
	if (!policy)
		return CR_RESULT_OUT_OF_MEMORY;
	policy->allocator    = *allocator;
	policy->refused      = desc->refused;
	policy->latest_check = desc->latest_check;
	// A count is set only with its array, so a failed copy frees what was made.
	if (crnet_prefix_array_copy(allocator, desc->refused_prefixes, desc->refused_prefix_count, &policy->refused_prefixes))
		policy->refused_prefix_count = desc->refused_prefix_count;
	else
		goto fail;
	if (crnet_prefix_array_copy(allocator, desc->nat64_prefixes, desc->nat64_prefix_count, &policy->nat64_prefixes))
		policy->nat64_prefix_count = desc->nat64_prefix_count;
	else
		goto fail;
	if (crnet_prefix_array_copy(allocator, desc->allowed_prefixes, desc->allowed_prefix_count, &policy->allowed_prefixes))
		policy->allowed_prefix_count = desc->allowed_prefix_count;
	else
		goto fail;
	*out_policy = policy;
	return CR_SUCCESS;
fail:
	crnet_address_policy_free(allocator, policy);
	return CR_RESULT_OUT_OF_MEMORY;
}

CR_RESULT crnet_address_policy_take(
    const CR_ALLOCATOR *allocator,
    const crnet_address_policy_desc *desc,
    CRNET_PROXY proxy_mode,
    CRNET_ADDRESS_CHECK earliest,
    struct crnet_address_policy **out_policy) {
	*out_policy = NULL;
	if (!desc)
		return CR_SUCCESS;
	CR_RESULT result = crnet_address_policy_check(desc, proxy_mode);
	if (result != CR_SUCCESS)
		return result;
	result = crnet_address_policy_copy(allocator, desc, out_policy);
	if (result != CR_SUCCESS)
		return result;
	// A stack that can't check by the latest point accepted refuses it here.
	if (earliest == CRNET_ADDRESS_CHECK_NONE || desc->latest_check < earliest) {
		crnet_address_policy_free(allocator, *out_policy);
		*out_policy = NULL;
		return CR_RESULT_NET_UNSUPPORTED;
	}
	return CR_SUCCESS;
}

bool crnet_address_policy_needs_local(const struct crnet_address_policy *policy) {
	return (policy->refused & (CRNET_ADDRESS_CLASS_THIS_MACHINE | CRNET_ADDRESS_CLASS_ON_LINK)) != 0;
}

bool crnet_address_policy_judge(const struct crnet_address_policy *policy, const crnet_address *address, struct crnet_address_verdict *out_verdict) {
	struct crnet_local_address local[CRNET_ADDRESS_LOCAL_CAPACITY];
	uint32_t                   local_count = 0;
	if (crnet_address_policy_needs_local(policy))
		local_count = crnet_address_local_read(&policy->allocator, local, CRNET_ADDRESS_LOCAL_CAPACITY);
	return crnet_address_refused(policy, address, local, local_count, out_verdict);
}

// --------------------------------------------------------------------------
// The getters' record
// --------------------------------------------------------------------------

CR_RESULT crnet_peer_record_get_address(const struct crnet_peer_record *record, crnet_address *out_address) {
	memset(out_address, 0, sizeof(*out_address));
	if (!record->peer_known)
		return CR_RESULT_NET_ADDRESS_NOT_AVAILABLE;
	*out_address = record->peer;
	return CR_SUCCESS;
}

CR_RESULT crnet_peer_record_get_refusal(const struct crnet_peer_record *record, crnet_address_refusal *out_refusal) {
	out_refusal->reason       = CRNET_ADDRESS_REFUSAL_NONE;
	out_refusal->classes      = 0;
	out_refusal->prefix_index = 0;
	memset(&out_refusal->address, 0, sizeof(out_refusal->address));
	if (!record->failed)
		return CR_RESULT_NET_ADDRESS_NOT_AVAILABLE;
	out_refusal->reason       = record->verdict.reason;
	out_refusal->classes      = record->verdict.classes;
	out_refusal->prefix_index = record->verdict.prefix_index;
	if (record->failed_has_address)
		out_refusal->address = record->failed_address;
	return CR_SUCCESS;
}

void crnet_peer_record_fail(struct crnet_peer_record *record, const struct crnet_address_verdict *verdict, const crnet_address *address) {
	record->failed             = true;
	record->verdict            = *verdict;
	record->failed_has_address = address != NULL;
	record->peer_known         = address != NULL;
	if (address) {
		record->failed_address = *address;
		record->peer           = *address;
	}
}

#if __cplusplus
}
#endif
