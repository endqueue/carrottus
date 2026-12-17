/*
 * crnet_address_kinds_draft.h - Carrottus Net: each listed address's kind,
 * as the system's own flags say it (card N39, decided 2026-11-29 with the
 * user: c).
 *
 * DRAFT, not approved. Not built, not in any target.
 *   Version 1: the first. Version 2, lens 1 (each platform's flags); 3,
 *   lens 2 (unknown, never a guess); 4, lens 3 (the tests); 5, lens 4
 *   (privacy), where the critique stopped early.
 *   Findings, and the questions Q1 to Q5 cited below with their options:
 *   the workspace's prompts/owed_drafts_10_n39_record.md, "For the user".
 *
 * Written against include/crnet.h and include/crcore.h as read on
 * 2026-12-17 (carrottus 0.7.0, untagged; commit e9a0ffd), the listing's
 * front end (src/net/crnetinterfaces.c, src/net/crnetshared.h), its two
 * backends (src/net/backends/posix/crnetifaddrs.c,
 * src/net/backends/windows/crnetwinifaces.c) and abi.txt; the systems' own
 * documentation as listed under "Each system" below. No "Since" raise while
 * carrottus' 0.7.0 is untagged (card X2): "Since 0.7.0" below is what
 * CARROTTUS_VERSION reads when it is built, 0.8.0 if v0.7.0 is tagged
 * first; the build writes it.
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. It compiles after today's crnet.h: an [ADDED]
 * struct type is a macro here only so the file compiles (the form of
 * crnet_udp_draft.h); the [ADDED] types are declared under CRNET_EXT_TCP, as
 * the listing is; text that changes without a declaration is a comment
 * marked [CHANGED]. Checked with
 *   clang and gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang and gcc -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * after crnet.h, with -DCARROTTUS_PLATFORM_APPLE=1 (a stub
 * TargetConditionals.h), with that and -DCARROTTUS_PLATFORM_WATCHOS=1,
 * with -DCARROTTUS_PLATFORM_WIN32=1 and with -DCARROTTUS_PLATFORM_LINUX=1.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * The interface listing (crnet_interface_enumerate()) gives every address
 * this machine holds, and nothing about what kind of address each is. A
 * caller that shows or hands out its addresses (printed, in a code a
 * person scans, sent to a peer) may want to leave some out: an IPv6
 * address whose interface identifier is made from the hardware address
 * (EUI-64, RFC 4291 appendix A) carries the MAC, the same on every network,
 * and so follows the machine across them (RFC 7721, 3; RFC 8064); a
 * temporary one (RFC 8981) is meant for outgoing connections and goes
 * away; a deprecated one is on its way out. Today a caller can only guess
 * from the bytes (ff fe in bytes 11 and 12, from 0, of an EUI-64 address), which
 * a random identifier also holds once in 65,536 times, and which says
 * nothing of the rest.
 *
 * Each system already marks some of its addresses: Linux's IFA_F_* on an
 * RTM_NEWADDR, Apple's IN6_IFF_* through SIOCGIFAFLAG_IN6, Windows'
 * prefix and suffix origins and DAD state on every unicast address. Handing
 * those marks over translates what is there and decides nothing: which
 * addresses to use, show or leave out stays the caller's (crnet.h,
 * "Interfaces": "Which interface to use, advertise on or show is the
 * caller's").
 *
 * ---------------------------------------------------------------------------
 * The rule
 * ---------------------------------------------------------------------------
 *
 * - Five kinds, the card's: temporary, deprecated, stable privacy,
 *   derived from the hardware address (EUI-64), assigned by DHCP. Bits,
 *   since one address may be several (a deprecated temporary one).
 * - Each address has two masks: `kinds`, what the system says the address
 *   is, and `known`, the kinds the system answered for it, yes or no. A
 *   kind in `kinds` is in `known`. A kind not in `known` is unknown: the
 *   system said nothing, and nothing is worked out in its place (not from
 *   the bytes, not from a lifetime, not from another kind). So "not
 *   EUI-64" is only ever `known` with the bit and `kinds` without it. A
 *   backend reads only the marks named below (never IFA_CACHEINFO or
 *   Windows' PreferredLifetime: DEPRECATED is the system's own flag).
 * - A kind is answered "no" only where every address carries the system's
 *   answer (Windows' named origins, for DHCP; every system's deprecated state, worked
 *   out by the kernel from the preferred lifetime). Where a mark is only there if
 *   its maker put it there, the kind is known when it is and unknown when it
 *   isn't: Linux's IFA_F_TEMPORARY and IFA_F_STABLE_PRIVACY, which only the
 *   kernel sets (user space can't: inet6_rtm_newaddr masks its flags), so an
 *   address a daemon made (NetworkManager's stable-privacy ones, on the
 *   build machine; the record's "Probe") has none and may still be one; and
 *   Apple's IN6_IFF_TEMPORARY, _SECURED and _DYNAMIC, which whoever adds the
 *   address declares (XNU's in6_update_ifa takes the adder's flags as
 *   given), so an absent mark is no "no".
 * - Read when the listing is taken, into the snapshot, as everything in it
 *   is; the listing's other contents don't change. A system that can't be
 *   asked (Linux's dump refused, Apple's ioctl failing for one address)
 *   leaves `known` 0 for what it couldn't answer, and the listing is made:
 *   the kinds are an addition, and their absence is what "unknown" says;
 *   nothing tells the caller the read failed until S10 (Q3). Once card S10
 *   is built the platform's error goes to the instance's message callback, inside crnet_interface_enumerate(), as
 *   every platform failure does there.
 * - Read at every enumerate, whether or not a caller asks (the call has no
 *   desc to ask with; its cost is under crnet_interface_enumerate(),
 *   below); reported only through a crnet_interface_address_kinds chained
 *   onto the crnet_interface_address handed to
 *   crnet_interface_list_get_address(). Unchained, that call is today's.
 *
 * ---------------------------------------------------------------------------
 * Each system
 * ---------------------------------------------------------------------------
 *
 * Which kinds each system answers ("yes/no": the system answers no as
 * well as yes, with the gaps each part below names; "yes": known only when
 * marked; "-": never known):
 *
 *                     Linux (IPv4, IPv6)   Apple (IPv6 only)    Windows (IPv4, IPv6)
 *   TEMPORARY         yes (6)              yes                  -   (Q2)
 *   DEPRECATED        yes/no               yes/no               yes/no
 *   STABLE_PRIVACY    yes (6, IFA_FLAGS)   yes (SECURED; Q1)    -
 *   EUI64             -                    -                    yes (6; Q2)
 *   DHCP              -                    yes (DYNAMIC)        yes/no
 *
 * Linux (rtnetlink(7); include/uapi/linux/if_addr.h; the kernel's
 * net/ipv6/addrconf.c and net/ipv4/devinet.c). Seen on this machine
 * (Fedora 43, kernel 7.0.8, NetworkManager): the record's "Probe".
 * - getifaddrs reads the kernel's addresses over netlink itself and drops
 *   their flags (glibc's ifaddrs.c keeps only the interface's IFF_*). So
 *   after getifaddrs, as today, one RTM_GETADDR dump (NLM_F_DUMP,
 *   AF_UNSPEC) on a NETLINK_ROUTE socket of its own (SOCK_CLOEXEC),
 *   closed before the call returns. Each RTM_NEWADDR is matched to the
 *   listing's addresses by its ifa_index, family, address (IFA_LOCAL
 *   where the message has it, else IFA_ADDRESS: glibc's rule for ifa_addr)
 *   and prefix length (IPv4 allows one address twice on an interface with
 *   two prefixes). The socket is never bound (the kernel binds it at the
 *   first send): Android forbids apps bind() on NETLINK_ROUTE. The flags
 *   are IFA_FLAGS (u32, Linux 3.14) where present, else ifaddrmsg's ifa_flags (u8, which lacks IFA_F_STABLE_PRIVACY,
 *   0x800: STABLE_PRIVACY is then not known even when made).
 * - TEMPORARY and STABLE_PRIVACY are read from AF_INET6 messages only:
 *   0x01 is IFA_F_SECONDARY on IPv4 (a secondary address), and IPv4's flags
 *   are taken from user space unmasked (devinet.c), so 0x800 may be there.
 * - TEMPORARY is IFA_F_TEMPORARY (0x01, IPv6: RFC 8981 addresses the
 *   kernel makes, NetworkManager's included, which asks the kernel through
 *   IFA_F_MANAGETEMPADDR); DEPRECATED is IFA_F_DEPRECATED (0x20, set by
 *   the kernel when the preferred lifetime runs out, both families);
 *   STABLE_PRIVACY is IFA_F_STABLE_PRIVACY (0x800, IPv6, RFC 7217
 *   addresses the kernel makes under addr_gen_mode 2 or 3).
 * - EUI64 is never known: no mark says it. The kernel makes EUI-64
 *   addresses under addr_gen_mode 0 and marks them nothing; reading the
 *   interface's mode beside the address would be working it out, and the
 *   mode is today's, not the one the address was made under.
 * - DHCP is never known: the kernel doesn't know who added an address.
 *   IFA_PROTO (Linux 5.18; IFAPROT_KERNEL_LO, _RA, _LL) names the
 *   kernel's own and takes any other value from user space, none of them
 *   DHCP; and IFAPROT_KERNEL_RA without a mark still isn't EUI-64 (the
 *   kernel's tokenized identifiers carry none).
 * - Read through the kernel's bytes: every nlmsghdr's length checked
 *   against what was received (NLMSG_OK), every rtattr against its
 *   message (RTA_OK), the address's length against its family; a message
 *   of another sequence, or a datagram not from the kernel (nl_pid not
 *   0), skipped. One dump, never retried: each RTM_NEWADDR is the kernel's
 *   whole answer for its address, and NLM_F_DUMP_INTR (the table changed
 *   during the dump) only means one may be missing (then unknown) or twice
 *   (kept where both agree, else unknown). NLMSG_ERROR, a short read or
 *   MSG_TRUNC in msg_flags end the read: what earlier whole datagrams
 *   answered is kept, the rest unknown; the listing is made. The receive buffer is the instance's allocator's, its size a
 *   named constant (CRNET_NETLINK_BUFFER_SIZE, 32 KiB: the kernel's
 *   netlink guide recommends 32 KiB for dumps, and the kernel caps a dump's
 *   datagram at SKB_WITH_OVERHEAD(32768), so it never truncates), freed
 *   before the call returns.
 * - An address added between getifaddrs and the dump isn't in the
 *   listing; one removed in between isn't in the dump and stays unknown.
 *   Two moments of the table, as two listings are.
 * - Android uses this backend. Android 11 refuses RTM_GETLINK to apps (the
 *   listing's known problem), not RTM_GETADDR: Not verified yet.
 *
 * Apple (XNU's bsd/netinet6/in6_var.h; ifconfig(8)'s source,
 * network_cmds' ifconfig.c, af_inet6.c's in6_status). Not verified yet:
 * written on the Fedora desktop, for the Mac's port pass (X64).
 * - IPv6 only: for each IPv6 address of the listing, one
 *   ioctl(SIOCGIFAFLAG_IN6) on an AF_INET6 datagram socket of its own,
 *   with an in6_ifreq holding the interface's name and the address's
 *   sockaddr verbatim as getifaddrs gave it, closed before the call
 *   returns. Verbatim because XNU reads a link-local address's scope from
 *   bytes 2 and 3 or from sin6_scope_id, by its in6_embedded_scope mode,
 *   and the sockaddr getifaddrs gave suits both; the listing's own address
 *   has had bytes 2 and 3 cleared (crnet_address_from_sockaddr), so the
 *   backend keeps the raw sockaddr for the ioctl. ifru_flags6 is read; the
 *   ioctl failing (the address gone meanwhile) leaves that address unknown.
 * - TEMPORARY is IN6_IFF_TEMPORARY (0x80), DEPRECATED IN6_IFF_DEPRECATED
 *   (0x10), STABLE_PRIVACY IN6_IFF_SECURED (0x400, "cryptographically
 *   generated", Apple's stable opaque identifier; Q1), DHCP
 *   IN6_IFF_DYNAMIC (0x100, "assigned by DHCPv6 service"; ifconfig prints
 *   it "dynamic"). IN6_IFF_AUTOCONF says an
 *   address came from a router advertisement and not how its identifier
 *   was made: EUI64 is never known.
 * - IPv4: Apple's kernel marks no IPv4 address's kind; DHCPv4 is
 *   configd's, behind SystemConfiguration, not the kernel's table the
 *   listing reads. Every kind is unknown.
 * - SIOCGIFAFLAG_IN6 and in6_ifreq come from <netinet6/in6_var.h>, which
 *   the macOS SDK carries; whether the iOS and iPadOS SDKs do is Not
 *   verified yet. Where the SDK lacks it, every kind is unknown there
 *   (Q4): nothing of the SDK's is defined by hand.
 *
 * Windows (IP_ADAPTER_UNICAST_ADDRESS_LH; NL_PREFIX_ORIGIN,
 * NL_SUFFIX_ORIGIN, NL_DAD_STATE in nldef.h). Not verified yet: no
 * Windows run (X65).
 * - Nothing more is called: PrefixOrigin, SuffixOrigin and DadState are
 *   in every unicast address GetAdaptersAddresses already gives.
 * - DEPRECATED: known for DadState IpDadStatePreferred (no) and
 *   IpDadStateDeprecated (yes); Tentative, Duplicate and Invalid say nothing
 *   of the lifetime, so unknown.
 * - DHCP: yes when either origin is Dhcp; no when both are named and
 *   neither is (Manual, WellKnown, RouterAdvertisement, LinkLayerAddress,
 *   Random); unknown when either is Other ("a source other than those
 *   defined", no answer) or Unchanged (16, a value for setting, never
 *   expected in a read).
 * - EUI64: IPv6 only, yes for SuffixOrigin IpSuffixOriginLinkLayerAddress
 *   ("obtained from the link-layer address"), never no: Manual, WellKnown
 *   and Other say who set the address, not how its identifier was made (a
 *   hand-typed EUI-64 address is Manual), and Windows also says link-layer
 *   for IPv4's 169.254/16.
 * - Windows marks no temporary address as such: neither
 *   IP_ADAPTER_UNICAST_ADDRESS_LH nor MIB_UNICASTIPADDRESS_ROW has a field
 *   for it, and SuffixOrigin IpSuffixOriginRandom says only "random".
 *   TEMPORARY and STABLE_PRIVACY are never known (Q2).
 * - IpSuffixOriginLinkLayerAddress is "obtained from the link-layer
 *   address", which isn't always a MAC: a 6to4 or ISATAP tunnel's comes
 *   from an IPv4 address. And Windows randomizes the identifiers of its
 *   public and link-local addresses by default (randomizeidentifiers, on
 *   since Windows Vista), and may still name their origin "link-layer":
 *   Not verified yet. If so, EUI64 is a "yes" for an address that isn't
 *   EUI-64. That is Windows' word, reported as it is (Q2).
 *
 * ---------------------------------------------------------------------------
 * What a caller does with them
 * ---------------------------------------------------------------------------
 *
 * Nothing here hides an address, sorts by kind or chooses one. The kinds
 * carry no hardware address and read none (the listing has no link-layer
 * address and gains none). No system answers "not EUI-64": EUI64 is a
 * "yes" on Windows only and never a "no", so a caller keeping
 * hardware-derived addresses out of what it shows keeps its own test of
 * the bytes, or leaves such addresses out, by its own choice, whatever the kinds
 * say (Q5). A temporary or deprecated address is still listed, as today.
 */

#ifndef CRNET_ADDRESS_KINDS_DRAFT_H
#define CRNET_ADDRESS_KINDS_DRAFT_H

#include "crnet.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * crcore.h, CR_STRUCT_TYPE:
 *
 * [ADDED] CR_STRUCT_TYPE_NET_INTERFACE_ADDRESS_KINDS = 3020, after
 * CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL (3018; 3016 is held by the approved
 * wait set draft, 3019 by the TLS floor draft, crnet_tls_floor_draft.h, not
 * approved; if that draft is dropped, this value stays 3020 and 3019 is
 * left unused rather than renumbered after approval). Why: the chained
 * struct's type. In crcore.h:
 *
 *	/ ** crnet_interface_address_kinds (CR_STRUCT_BASE_OUT), chained onto
 *	 * crnet_interface_address. Since 0.7.0. * /
 *	CR_STRUCT_TYPE_NET_INTERFACE_ADDRESS_KINDS    = 3020,
 */
#define CR_STRUCT_TYPE_NET_INTERFACE_ADDRESS_KINDS ((CR_STRUCT_TYPE)3020)

#if CRNET_EXT_TCP

/*
 * [CHANGED] crnet.h, the group "Interfaces" (crnet_interfaces): one
 * paragraph added after "Nothing is left out, sorted or folded: ...", so a
 * reader of the group finds the kinds. Why: the group says what a listing
 * holds.
 *
 *   Each address may also say what kind of address it is, as far as the
 *   system marks it (crnet_interface_address_kinds, chained onto the
 *   crnet_interface_address a read fills): temporary, deprecated, stable
 *   privacy, derived from the hardware address, assigned by DHCP. A kind
 *   the system doesn't answer for an address is unknown (not in `known`),
 *   never worked out. What range an address is in (private, link-local,
 *   unique local) is its class (CRNET_ADDRESS_CLASS_*), not a kind.
 *
 * [CHANGED] crnet_interface_address::base's comment: "`next` is NULL
 * (nothing is chained onto this struct yet)" becomes "`next` is NULL, or
 * one crnet_interface_address_kinds; the caller builds the chain and sets
 * each type, Carrottus Net fills in the rest. See CR_STRUCT_BASE." Why: the
 * struct now takes a chain. Its layout doesn't change.
 */

/**
 * @brief [ADDED] Bits of crnet_interface_address_kinds::kinds and
 * ::known: what kind of address the system says one is. Since 0.7.0.
 *
 * Why: the card's five kinds, one bit each, because an address may be
 * several. Each is the system's own mark, and the comment on each says
 * which mark on which system; where a system has none for a kind, the kind
 * is never known there.
 */
enum {
	/** A temporary address, for outgoing connections, replaced on a
	 * schedule (RFC 8981): Linux's IFA_F_TEMPORARY, Apple's
	 * IN6_IFF_TEMPORARY, IPv6 only. Never known on Windows. */
	CRNET_INTERFACE_ADDRESS_KIND_TEMPORARY      = 0x01,
	/** Deprecated: its preferred lifetime has run out, so the system
	 * doesn't choose it for new connections, though it is still held
	 * (RFC 4862, 5.5.4): Linux's IFA_F_DEPRECATED, Apple's
	 * IN6_IFF_DEPRECATED (IPv6), Windows' DadState IpDadStateDeprecated
	 * (known only as Preferred or Deprecated). Never known on Apple's
	 * IPv4. */
	CRNET_INTERFACE_ADDRESS_KIND_DEPRECATED     = 0x02,
	/** The system marks its interface identifier as stable and opaque,
	 * not made from the hardware address: the same each time on one
	 * network, different between networks, so trackable within one: Linux's IFA_F_STABLE_PRIVACY (RFC
	 * 7217), Apple's IN6_IFF_SECURED ("cryptographically generated"), IPv6
	 * only. Never known on Windows. */
	CRNET_INTERFACE_ADDRESS_KIND_STABLE_PRIVACY = 0x04,
	/** The system says its interface identifier came from the link-layer
	 * address (modified EUI-64, RFC 4291 appendix A, carries the MAC; this
	 * bit promises no MAC): Windows' SuffixOrigin
	 * IpSuffixOriginLinkLayerAddress, IPv6, Windows' word even where it
	 * randomized the identifier or the link is a tunnel. Known only as
	 * "yes": no system answers "no", so on every system an address may carry
	 * the hardware address with this bit clear. Never known on Linux or
	 * Apple. */
	CRNET_INTERFACE_ADDRESS_KIND_EUI64          = 0x08,
	/** Assigned by DHCP or DHCPv6: Windows' PrefixOrigin
	 * IpPrefixOriginDhcp or SuffixOrigin IpSuffixOriginDhcp (unknown where
	 * either is Other); Apple's IN6_IFF_DYNAMIC (IPv6, "yes" only). Never
	 * known on Linux or on Apple's IPv4. */
	CRNET_INTERFACE_ADDRESS_KIND_DHCP           = 0x10,
};

/**
 * @brief [ADDED] What kind of address one address of a listing is, as the
 * system marks it, filled by crnet_interface_list_get_address() when
 * chained onto its crnet_interface_address. Since 0.7.0.
 *
 * Why: the card's draft. A chained struct rather than two fields on
 * crnet_interface_address, so that a caller reading only addresses is
 * unchanged and the address struct's layout (abi.txt: 48 bytes) stays as
 * released; the kinds were read into the snapshot either way.
 *
 * Read both masks: `kinds` alone can't tell "not that kind" from "the
 * system didn't say". The system says it is X: `kinds & X`; says it is not
 * X: `(known & X) && !(kinds & X)`; anything else is unknown. A kind is the system's answer for this address at
 * the moment the listing was taken; nothing here is worked out from the
 * address's bytes or from another kind.
 */
typedef struct crnet_interface_address_kinds {
	/** `type` is CR_STRUCT_TYPE_NET_INTERFACE_ADDRESS_KINDS; `next` is
	 * NULL. The caller sets the type and chains it onto a
	 * crnet_interface_address's `base.next`; Carrottus Net fills in the
	 * rest. See CR_STRUCT_BASE. */
	CR_STRUCT_BASE_OUT base;
	/** CRNET_INTERFACE_ADDRESS_KIND_* bits the system says this address
	 * is. Always a subset of `known`. */
	uint32_t kinds;
	/** CRNET_INTERFACE_ADDRESS_KIND_* bits the system answered for this
	 * address, yes or no: a bit here and not in `kinds` is the system's
	 * "no"; a bit in neither is unknown. 0 is no signal of failure: the
	 * family or system answers nothing (Apple's IPv4), the read was refused,
	 * the address came after the system was asked, or the SDK lacks the
	 * call. Bits this header doesn't name may be set by a later version;
	 * ignore them. */
	uint32_t known;
} crnet_interface_address_kinds;

/*
 * [CHANGED] crnet_interface_list_get_address(): the signature is today's;
 * its `out_address` may chain one crnet_interface_address_kinds. Why: the
 * read is where a caller asks for them. Text changes, in its Doxygen:
 *
 *   @param[out] out_address  Receives the address; its `base.type` set by
 *                            the caller, and its `base.next` NULL or one
 *                            crnet_interface_address_kinds (its type set),
 *                            which receives the address's kinds.
 *
 *   @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `out_address->base.next`
 *           holds a struct of another type.
 *   @retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN the chain holds two
 *           crnet_interface_address_kinds.
 *
 * Checked in the front end (crnetinterfaces.c), after `base.type` and
 * before anything is written: a refused chain writes nothing, neither the
 * address nor the kinds. A chain that loops comes back to a type it has
 * passed and is refused as a duplicate, as cr_struct_check_chain() does
 * for a caller's struct (an out-chain walk of the same shape,
 * crstructbase.h). Thread: unchanged, a read.
 */

/*
 * [CHANGED] crnet_interface_enumerate(): text added after "Never blocks on
 * the network." Why: what it now reads, and what a refusal of that read
 * does.
 *
 *   It also reads what kind of address each one is, as far as the system
 *   marks it: on Linux one RTM_GETADDR dump over netlink, on Apple one
 *   SIOCGIFAFLAG_IN6 per IPv6 address, on Windows the origins the adapters
 *   already carry. A system that refuses that read leaves the kinds unknown
 *   and the listing is still made (crnet_interface_address_kinds).
 *
 * The [ADDED] memory: on Linux a 32 KiB receive buffer from the instance's
 * allocator, freed before the call returns; on Apple each IPv6 address's
 * raw sockaddr kept until its ioctl, from the same allocator; in the
 * list's block, 8 bytes per address for the two masks (the internal
 * crnet_interface_address_entry gains `kinds` and `known`; nothing else
 * of the dump or the ioctl is kept). Any of these
 * refused is CR_RESULT_OUT_OF_MEMORY with no list made and all freed, as
 * the block refused is today: memory refused is no system's answer.
 * Results and failures are otherwise today's.
 */

#endif /* CRNET_EXT_TCP */

/*
 * ---------------------------------------------------------------------------
 * ABI (read against abi.txt, 2026-12-17)
 * ---------------------------------------------------------------------------
 *
 * Added only; no break. abi.txt today has crnet_interface_address at 48
 * bytes (base @0, address @16, prefix_length @44) and
 * crnet_interface_list_get_address's signature; neither changes. `--update-abi`
 * should write: CR_STRUCT_TYPE_NET_INTERFACE_ADDRESS_KINDS = 3020; the five
 * CRNET_INTERFACE_ADDRESS_KIND_* constants (1, 2, 4, 8, 16); struct
 * crnet_interface_address_kinds size=24 align=8 (base @0, kinds @16,
 * known @20); its typedef. What changes in behaviour: a chain on
 * get_address that was refused (STRUCT_UNKNOWN_IN_CHAIN) is now taken
 * when it is the new type; a caller of today never chains, so sees none.
 * The struct is under CRNET_EXT_TCP, as the listing is (none on watchOS).
 * From 1.0 the layout freezes; a sixth kind is a new bit (the masks are
 * uint32_t, 27 bits free), a new fact about an address a new chained
 * struct. The misuse generator is rerun at the build.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each first fails to compile on Linux, the build
 * machine; "catches" names the wrong backend each catches once it compiles)
 * ---------------------------------------------------------------------------
 *
 * In crnet_test's interface part (C, public API), every platform; the
 * kinds struct filled with 0xA5 before every read; an address that came or
 * went meanwhile is checked on a listing taken again, as
 * interfaces_check_listing() does:
 * - K1 every address, read with the kinds chained: CR_SUCCESS, the address
 *   as read unchained, `base.next` still the kinds struct, `kinds & ~known`
 *   0, no bit past 0x10 (this version only); Windows: EUI64 never known
 *   without being set, DEPRECATED known where DadState is Preferred or
 *   Deprecated; Linux: DEPRECATED known for every address; Apple, where
 *   in6_var.h is in the SDK: DEPRECATED known for every IPv6 address but
 *   one whose ioctl failed, `known` 0 for IPv4. Catches the 0xA5 left
 *   (nothing written) and a mask out of order.
 * - K2 refusals, nothing written (address and kinds byte for byte):
 *   another type chained, UNKNOWN_IN_CHAIN; two kinds structs and
 *   kinds.next = &kinds, DUPLICATE_IN_CHAIN; address.next = &address,
 *   UNKNOWN_IN_CHAIN; a bad chain at a position past the last,
 *   INDEX_OUT_OF_RANGE (the order). Catches the address written first.
 * - K3 loopback: 127.0.0.1 and ::1 `kinds` 0; Linux and Windows
 *   DEPRECATED known; Windows DHCP known (WellKnown). Catches the stub
 *   that writes 0 to both masks.
 * - K8 every allocation of crnet_interface_enumerate refused in turn (the
 *   refusing tracker, as the listing's test at crnet_test.c:3774):
 *   OUT_OF_MEMORY, no list, nothing leaked. Catches a refused buffer read
 *   as "unknown".
 *
 * Against the system, Linux (`crnet_test - interface-kinds`, a ctest
 * crnet_test_interface_kinds of its own, so the -asan sweep runs it):
 * - K4 in a network namespace (`unshare -rn`, no root; 77 where user
 *   namespaces or the dummy module are missing): d0, a dummy, given a
 *   stable_secret first (which sets addr_gen_mode; mode 2 alone is EINVAL)
 *   and brought up; once its fe80:: shows (polled), STABLE_PRIVACY known
 *   and set; 2001:db8::1/64 preferred_lft 0, DEPRECATED set;
 *   2001:db8::2/64, DEPRECATED known, not set, TEMPORARY and STABLE_PRIVACY
 *   unknown; 192.0.2.1/24 preferred_lft 0, DEPRECATED set; 192.0.2.2/24
 *   (IFA_F_SECONDARY, 0x01), TEMPORARY unknown. All tried by lens 3 in a
 *   throwaway namespace. And the host's addresses against `ip -j addr`.
 *   Catches a dump that isn't read, a mis-matched address, 0x01 on IPv4.
 * - K5 the reader of the kernel's bytes, an internal C test (as the fuzz
 *   targets include src/) over its seam, crnet_netlink_read_kinds() in
 *   crnetshared.h (a received datagram, its msg_flags, the list), canned:
 *   NLMSG_ERROR, short, an rtattr past its message, a wrong address
 *   length, another sequence, nl_pid not 0, MSG_TRUNC (earlier datagrams
 *   kept), NLM_F_DUMP_INTR (a missing address unknown, a twice answered one
 *   kept where both agree), ifa_prefered 0 with no flag (DEPRECATED no),
 *   IPv4 with 0x801 (neither kind), no IFA_FLAGS (STABLE_PRIVACY unknown).
 *   A fuzz target, tests/fuzz/crnet_fuzz_netlink.c, its row in the README,
 *   built (and its _replay) only where CARROTTUS_PLATFORM_LINUX, seeds
 *   from `ip -6 addr` dumps captured with the command recorded there.
 * - K6 Apple and K7 Windows, internal C tests over each backend's pure
 *   mapping (ifru_flags6 and an ioctl errno; a hand-built
 *   IP_ADAPTER_UNICAST_ADDRESS_LH's origins, DadState and family), one case
 *   per cell of "Each system" (Other, Unchanged, Tentative, Duplicate,
 *   Invalid, IPv4's 169.254/16 Link); then the Mac's ifconfig -L
 *   (temporary, deprecated, secured, dynamic) and the SDK check `xcrun
 *   --sdk iphoneos` for netinet6/in6_var.h (Q4), and Windows'
 *   Get-NetIPAddress, its fe80:: and tunnel addresses by hand (Q2). Not
 *   verified yet.
 * - Untested, read in the diff: a refused netlink socket(), EINTR on its
 *   recv, Apple's socket() refused (no seam injects them).
 * - The misuse generator builds no chain and the build adds no function:
 *   rerun, it adds nothing; the chain's refusals are K2's. The
 *   no-allocation test is unchanged (a listing is not in it).
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - Linux: rtnetlink(7), netlink(7) and the kernel's netlink guide
 *   (Documentation/userspace-api/netlink/intro.rst: the 32 KiB dump
 *   buffer); include/uapi/linux/if_addr.h (IFA_F_*, IFA_FLAGS, IFAPROT_*);
 *   net/ipv6/addrconf.c (inet6_rtm_newaddr's mask), net/ipv4/devinet.c;
 *   ip-address(8); glibc's sysdeps/unix/sysv/linux/ifaddrs.c (what
 *   getifaddrs keeps; its retry on NLM_F_DUMP_INTR, not followed); this
 *   machine's `ip -d addr` and addr_gen_mode (the record's "Probe").
 * - Apple: XNU's bsd/netinet6/in6_var.h (SIOCGIFAFLAG_IN6, in6_ifreq,
 *   IN6_IFF_*), bsd/netinet6/in6.c (in6_update_ifa), its Makefile's
 *   exports; network_cmds' ifconfig (how it reads and sets the flags). Not
 *   verified on a Mac.
 * - Windows: Microsoft Learn's IP_ADAPTER_UNICAST_ADDRESS_LH,
 *   NL_PREFIX_ORIGIN, NL_SUFFIX_ORIGIN, NL_DAD_STATE; netsh interface ipv6
 *   set global randomizeidentifiers. Not verified on Windows.
 * - RFC 4291 appendix A, 4862, 7217, 7721, 8064, 8981.
 * - The other backends of the listing (crnetifaddrs.c, crnetwinifaces.c):
 *   both read the same table the kinds come from, so a kind is of the
 *   address the listing holds, read in the same call.
 */

#ifdef __cplusplus
}
#endif

#endif /* CRNET_ADDRESS_KINDS_DRAFT_H */
