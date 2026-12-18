#ifndef CRNETADDRESSCLASS_H
#define CRNETADDRESSCLASS_H

/*
 * An address policy's classes and its check (card S101; crnet.h,
 * "Address policy"). Not a public header.
 *
 * The classifier is pure: a table of (family, prefix, length, class) and
 * the decoders of the IPv4 forms embedded in IPv6 (crnet.h,
 * CRNET_ADDRESS_CLASS), with no platform call. THIS_MACHINE and ON_LINK
 * are read against a table of the machine's addresses the caller of these
 * functions hands in: crnet_address_policy_local_read() fills one from the
 * system's interface table, and a test hands a made one (the seam).
 *
 * Every HTTP and WebSocket backend keeps its object's copy of the policy
 * (crnet_address_policy_copy(), through the object's allocator) and checks
 * each address its stack connects to with crnet_address_policy_judge().
 */

#include "crnet.h"
#include "../crallocator.h"

#include <stdbool.h>
#include <stdint.h>

#if __cplusplus
extern "C" {
#endif

/* An object's copy of a crnet_address_policy_desc: its two words and its
 * three prefix arrays, each NULL with a count of 0; and the object's
 * allocator, which the machine's table is read through where a platform
 * needs memory for it. */
struct crnet_address_policy {
	CR_ALLOCATOR          allocator;
	uint32_t              refused;
	CRNET_ADDRESS_CHECK   latest_check;
	crnet_address_prefix *refused_prefixes;
	crnet_address_prefix *nat64_prefixes;
	crnet_address_prefix *allowed_prefixes;
	uint32_t              refused_prefix_count;
	uint32_t              nat64_prefix_count;
	uint32_t              allowed_prefix_count;
};

/* One address an interface of this machine holds, with the length of its
 * prefix where the system gives one (CRNET_ADDRESS_PREFIX_LENGTH_UNKNOWN
 * where it doesn't). */
struct crnet_local_address {
	CRNET_ADDRESS_FAMILY family;
	uint8_t              bytes[16];
	uint32_t             prefix_length;
};
#define CRNET_ADDRESS_PREFIX_LENGTH_UNKNOWN UINT32_MAX

/* What a check found: crnet_address_refusal's fields after `base`, but the
 * address, which the backend has. */
struct crnet_address_verdict {
	CRNET_ADDRESS_REFUSAL reason; // NONE: not refused
	uint32_t              classes;
	uint32_t              prefix_index; // UINT32_MAX for none
};

/* Every CRNET_ADDRESS_CLASS bit `address` has (family IPv4 or IPv6; its
 * port and scope_id play no part), the forms embedded in IPv6 decoded as
 * crnet.h's table says, `nat64` (`nat64_count` valid NAT64 prefixes) among
 * them; THIS_MACHINE and ON_LINK from `local` (`local_count` entries, NULL
 * with 0 for none). 0 for an address of any other family. */
uint32_t crnet_address_classes(
    const crnet_address *address,
    const crnet_address_prefix *nat64,
    uint32_t nat64_count,
    const struct crnet_local_address *local,
    uint32_t local_count);

/* True when `policy` refuses `address` (crnet.h, crnet_address_policy_desc's
 * rules), with `*out_verdict` filled either way: its classes always, the
 * first refused prefix it is inside, and the reason (CLASS before PREFIX
 * where both hold). `local` as for crnet_address_classes(). */
bool crnet_address_refused(
    const struct crnet_address_policy *policy,
    const crnet_address *address,
    const struct crnet_local_address *local,
    uint32_t local_count,
    struct crnet_address_verdict *out_verdict);

/* True for a prefix crnet.h takes: family IPv4 or IPv6, a length the family
 * takes, the bits past it and `reserved` 0; with `nat64`, IPv6 of length 32,
 * 40, 48, 56, 64 or 96 as well. */
bool crnet_address_prefix_valid(const crnet_address_prefix *prefix, bool nat64);

/* True when `address` (IPv4 or IPv6) is inside `prefix`, same family only. */
bool crnet_address_in_prefix(const crnet_address *address, const crnet_address_prefix *prefix);

/* An HTTP client's or a WebSocket connect's desc's base checked as
 * cr_struct_check_chain does (its own type `desc_type`, then the chain), in
 * one walk for both types it takes, the policy and the TLS floor chained on
 * returned (card S107): CR_SUCCESS with each NULL for none, or
 * CR_RESULT_STRUCT_WRONG_TYPE, _UNKNOWN_IN_CHAIN, _DUPLICATE_IN_CHAIN. */
CR_RESULT crnet_desc_chain_find(const CR_STRUCT_BASE *desc_base, CR_STRUCT_TYPE desc_type, const crnet_address_policy_desc **out_policy,
                                const crnet_tls_floor_desc **out_floor);

/* The policy's rules (crnet.h): CR_SUCCESS or
 * CR_RESULT_DESC_INVALID_PARAMETERS, `proxy_mode` (the desc's proxy.mode)
 * checked last. */
CR_RESULT crnet_address_policy_check(const crnet_address_policy_desc *desc, CRNET_PROXY proxy_mode);

/* The object's copy, its arrays through `allocator`: CR_SUCCESS or
 * CR_RESULT_OUT_OF_MEMORY with nothing left made. */
CR_RESULT crnet_address_policy_copy(const CR_ALLOCATOR *allocator, const crnet_address_policy_desc *desc, struct crnet_address_policy **out_policy);
void      crnet_address_policy_free(const CR_ALLOCATOR *allocator, struct crnet_address_policy *policy);

/* What a create or connect does with the policy it found, after the
 * desc's TLS and proxy: its rules (CR_RESULT_DESC_INVALID_PARAMETERS),
 * the copy (CR_RESULT_OUT_OF_MEMORY), then CR_RESULT_NET_UNSUPPORTED where
 * `earliest`, the stack's earliest check point, is NONE or later than its
 * latest_check. CR_SUCCESS with `*out_policy` NULL for a NULL `desc`. */
CR_RESULT crnet_address_policy_take(
    const CR_ALLOCATOR *allocator,
    const crnet_address_policy_desc *desc,
    CRNET_PROXY proxy_mode,
    CRNET_ADDRESS_CHECK earliest,
    struct crnet_address_policy **out_policy);

/* Whether the policy names THIS_MACHINE or ON_LINK, so that a check needs
 * the machine's table. */
bool crnet_address_policy_needs_local(const struct crnet_address_policy *policy);

/* The machine's addresses, read from the system's interface table
 * (getifaddrs, GetAdaptersAddresses, its buffer through `allocator`) into
 * `out` (`capacity` entries); returns how many, or 0 where it can't be
 * read. Defined by each platform's listing file. */
uint32_t crnet_address_local_read(const CR_ALLOCATOR *allocator, struct crnet_local_address *out, uint32_t capacity);

/* How many entries a check's table holds at most; more are left out. */
#define CRNET_ADDRESS_LOCAL_CAPACITY 128

/* A whole check of one address a backend's stack connected to, or was
 * about to: the machine's table read where the policy needs it (at most
 * once per call), then crnet_address_refused(). */
bool crnet_address_policy_judge(const struct crnet_address_policy *policy, const crnet_address *address, struct crnet_address_verdict *out_verdict);

/* What an HTTP transfer's or a WebSocket's getters read: written by the
 * backend (under the object's lock where its stack's threads write it),
 * copied out whole by the getter. */
struct crnet_peer_record {
	// The most recent connection's address, once the stack has said it.
	bool          peer_known;
	crnet_address peer;
	// The policy failed the object (CR_RESULT_NET_ADDRESS_REFUSED or
	// _UNVERIFIED), why, and the address where the stack gave one.
	bool                         failed;
	struct crnet_address_verdict verdict;
	bool                         failed_has_address;
	crnet_address                failed_address;
};

/* A record's peer for a getter whose arguments are checked:
 * `*out_address` zeroed, then CR_SUCCESS with it filled or
 * CR_RESULT_NET_ADDRESS_NOT_AVAILABLE. */
CR_RESULT crnet_peer_record_get_address(const struct crnet_peer_record *record, crnet_address *out_address);

/* A record's refusal for a getter whose `out_refusal` passed its struct
 * checks: the fields after `base` zeroed, then CR_SUCCESS with them filled
 * or CR_RESULT_NET_ADDRESS_NOT_AVAILABLE. */
CR_RESULT crnet_peer_record_get_refusal(const struct crnet_peer_record *record, crnet_address_refusal *out_refusal);

/* Records a policy's failure of the object on `record`: the verdict, the
 * address (NULL where the stack gave none), which is the object's peer
 * address from then on (NOT_AVAILABLE without one). */
void crnet_peer_record_fail(struct crnet_peer_record *record, const struct crnet_address_verdict *verdict, const crnet_address *address);

#if __cplusplus
}
#endif

#endif // CRNETADDRESSCLASS_H
