
#if CARROTTUS_PLATFORM_APPLE

/*
 * Carrottus Net HTTP and WebSocket on NSURLSession.
 *
 * Foundation and Security only, so the same file serves macOS, iOS and
 * watchOS - the last without its WebSocket half, which the system doesn't
 * let an ordinary application use there (CRNET_EXT_WEBSOCKET).
 * NSURLSession is callback-driven; each call here starts one task and waits
 * for its callback, which is what makes the API blocking. The callbacks run
 * on the session's own queue, never on the caller's thread.
 *
 * Time limits are kept here, by how long a call waits for its callback, and
 * NSURLSession's own are set out of the way: its request limit counts idle
 * time rather than the whole call, which is not what crnet.h promises.
 * Running out of time, cancel and abort all end the task the same way, by
 * cancelling it, and NSURLSession then calls back as it would for any
 * other failure.
 *
 * TLS: NSURLSession asks its delegate about each server certificate, and
 * that question is where a crnet_tls_desc is applied, with Security's
 * SecTrust doing the evaluating. A desc that asks for nothing is answered
 * "do what you would have done".
 *
 * Plain Objective-C with manual retain/release, like the Metal backend.
 */

#if __has_feature(objc_arc)
#error "crneturlsession.m is written for manual retain/release; compile it without -fobjc-arc."
#endif

#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <CommonCrypto/CommonDigest.h>

#include "../../crnetshared.h"
#include "../../crnetaddressclass.h"
#include "crnet.h"

#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "../../../crstructbase.h"

// NSURLSession has no "no limit" value; a year stands in for one.
#define CRNET_APPLE_NO_LIMIT_SECONDS (365.0 * 24.0 * 60.0 * 60.0)

// --------------------------------------------------------------------------
// Instance
// --------------------------------------------------------------------------

/* Neither NSURLSession nor BSD sockets (../posix/crnetsockets.c) has
 * anything to start or stop, so an instance here is only the handle: it
 * exists so callers write one code path across platforms (Winsock needs
 * WSAStartup, libcurl its global init), and so a wait set can tell which
 * objects were made together. */
CR_RESULT crnet_instance_create(
    const crnet_instance_desc *desc,
    crnet_instance *out_instance,
    crnet_error *out_error) {
	crnet_error_clear(out_error);
	const CR_RESULT desc_result = crnet_instance_desc_check(desc, out_instance);
	if (desc_result != CR_SUCCESS)
		return desc_result;

	struct crnet_instance_t *instance = CR_NEW_ZEROED(desc->allocator, struct crnet_instance_t);
	if (!instance)
		return CR_RESULT_OUT_OF_MEMORY;
	instance->head.allocator = *desc->allocator;
	CR_BIRTH(instance);
	CR_QUARANTINE_INIT(&instance->quarantine, &instance->head.allocator);
	*out_instance            = instance;
	return CR_SUCCESS;
}

void crnet_instance_destroy(crnet_instance instance) {
	if (!instance)
		return;
	if (CR_STALE(instance, "crnet_instance_destroy", "instance"))
		return;
	CR_KILL(instance);
	const CR_ALLOCATOR allocator = instance->head.allocator;
	CR_QUARANTINE_RELEASE(&instance->quarantine);
	cr_string_free(&allocator, instance->head.debug_name);
	CR_DELETE(&allocator, struct crnet_instance_t, instance);
}

// --------------------------------------------------------------------------
// Shared by HTTP and WebSocket
// --------------------------------------------------------------------------

/* When a wait that starts now runs out. Autoreleased. */
static NSDate *crnet_apple_date_limit(uint32_t timeout_ms) {
	if (timeout_ms == CRNET_WAIT_FOREVER)
		return [NSDate distantFuture];
	return [NSDate dateWithTimeIntervalSinceNow:(NSTimeInterval)timeout_ms / 1000.0];
}

static CR_RESULT crnet_apple_result(NSError *error, CR_RESULT otherwise) {
	// A proxy that can't be reached is reported from CFNetwork's own
	// domain rather than NSURLSession's: 306 and 310 are its "connection to
	// the HTTP / HTTPS proxy failed" (kCFErrorHTTPProxyConnectionFailure,
	// kCFErrorHTTPSProxyConnectionFailure).
	if (error && [error.domain isEqualToString:@"kCFErrorDomainCFNetwork"] && (error.code == 306 || error.code == 310))
		return CR_RESULT_NET_CONNECT_FAILED;
	if (!error || ![error.domain isEqualToString:NSURLErrorDomain])
		return otherwise;
	switch (error.code) {
	case NSURLErrorTimedOut:
		// NSURLSession's own limits are set out of reach, so this is the
		// system's passed up; every wait this file keeps for the caller is
		// ended by its own clock, not by this.
		return CR_RESULT_NET_STACK_TIMED_OUT;
	case NSURLErrorCannotFindHost:
	case NSURLErrorDNSLookupFailed:
		return CR_RESULT_NET_RESOLVE_FAILED;
	case NSURLErrorCannotConnectToHost:
	case NSURLErrorNotConnectedToInternet:
		return CR_RESULT_NET_CONNECT_FAILED;
	// NSURLErrorNetworkConnectionLost is a connection that was made and then
	// broke, which is the calling part's catch-all, not a failure to connect.
	case NSURLErrorSecureConnectionFailed:
	case NSURLErrorServerCertificateHasBadDate:
	case NSURLErrorServerCertificateUntrusted:
	case NSURLErrorServerCertificateHasUnknownRoot:
	case NSURLErrorServerCertificateNotYetValid:
	case NSURLErrorClientCertificateRejected:
	case NSURLErrorClientCertificateRequired:
		return CR_RESULT_NET_TLS_FAILED;
	case NSURLErrorBadURL:
	case NSURLErrorUnsupportedURL:
		return CR_RESULT_NET_INVALID_URL;
	default:
		return otherwise;
	}
}

/* An NSError as a record: its domain decides the source, its code is kept
 * as it is, and its description is the text - led by the domain's name
 * where the domain has no source of its own. Returns `result`. Takes a nil
 * error, which records the result with no source. */
static CR_RESULT crnet_apple_record(crnet_error *record, CR_RESULT result, NSError *error) {
	if (!error)
		return crnet_error_record(record, result, CR_PLATFORM_ERROR_SOURCE_NONE, 0, NULL);

	CR_PLATFORM_ERROR_SOURCE source      = CR_PLATFORM_ERROR_SOURCE_OTHER;
	NSString            *description = error.localizedDescription;
	if ([error.domain isEqualToString:NSURLErrorDomain])
		source = CR_PLATFORM_ERROR_SOURCE_NSURL;
	else if ([error.domain isEqualToString:NSPOSIXErrorDomain])
		source = CR_PLATFORM_ERROR_SOURCE_ERRNO;
	else if ([error.domain isEqualToString:NSOSStatusErrorDomain])
		source = CR_PLATFORM_ERROR_SOURCE_OSSTATUS;
	else
		description = [NSString stringWithFormat:@"%@: %@", error.domain, description];
	return crnet_error_record(record, result, source, (int64_t)error.code, description.UTF8String);
}

/* Everything NSURLSession would otherwise keep or decide between requests,
 * switched off: cookies, stored credentials, the response cache, and its
 * own 60 second / 7 day limits (each call keeps the caller's instead) -
 * and the route `proxy` asks for. Autoreleased; nil when the proxy's host
 * isn't UTF-8. */
/* `floor` is the TLS floor (card S107), CRNET_TLS_VERSION_NONE for none:
 * TLSMinimumSupportedProtocolVersion (macOS 10.15, iOS 13, watchOS 6, all
 * below the deployment targets), whose numbers are the wire's, as
 * CRNET_TLS_VERSION's are. It raises: App Transport Security, which
 * already asks for 1.2 unless the application's Info.plist lowers it,
 * stays a further gate. Written, not compiled. */
static NSURLSessionConfiguration *crnet_apple_configuration(const struct crnet_proxy *proxy, CRNET_TLS_VERSION floor) {
	NSURLSessionConfiguration *configuration = [NSURLSessionConfiguration ephemeralSessionConfiguration];
	if (floor == CRNET_TLS_VERSION_1_2)
		configuration.TLSMinimumSupportedProtocolVersion = tls_protocol_version_TLSv12;
	else if (floor == CRNET_TLS_VERSION_1_3)
		configuration.TLSMinimumSupportedProtocolVersion = tls_protocol_version_TLSv13;
	configuration.HTTPCookieStorage          = nil;
	configuration.HTTPShouldSetCookies       = NO;
	configuration.HTTPCookieAcceptPolicy     = NSHTTPCookieAcceptPolicyNever;
	configuration.URLCredentialStorage       = nil;
	configuration.URLCache                   = nil;
	configuration.requestCachePolicy         = NSURLRequestReloadIgnoringLocalCacheData;
	configuration.timeoutIntervalForRequest  = CRNET_APPLE_NO_LIMIT_SECONDS;
	configuration.timeoutIntervalForResource = CRNET_APPLE_NO_LIMIT_SECONDS;

	// Left alone, the configuration uses the system's proxies. An empty
	// dictionary is no proxy at all; one that names a proxy is that proxy,
	// for plain and TLS connections alike. The keys are CFNetwork's, given
	// by their text because the TLS ones are only declared for macOS.
	if (proxy->mode == CRNET_PROXY_NONE) {
		configuration.connectionProxyDictionary = @{};
	} else if (proxy->mode == CRNET_PROXY_EXPLICIT) {
		NSString *host = [NSString stringWithUTF8String:proxy->host];
		if (!host)
			return nil;
		NSNumber *port                          = @(proxy->port);
		configuration.connectionProxyDictionary = @{
			@"HTTPEnable" : @1,
			@"HTTPProxy" : host,
			@"HTTPPort" : port,
			@"HTTPSEnable" : @1,
			@"HTTPSProxy" : host,
			@"HTTPSPort" : port,
		};
	}
	return configuration;
}

/* A URL that isn't valid UTF-8 or doesn't parse is
 * CR_RESULT_NET_INVALID_URL; a header with no name or value, or one
 * that isn't valid UTF-8, is CR_RESULT_DESC_INVALID_PARAMETERS.
 * `*out_request` is nil after either, and autoreleased otherwise. The
 * request's own limit is set out of the way; see the top of the file. */
static CR_RESULT crnet_apple_request(
    const char *url,
    const crnet_header *headers,
    uint32_t header_count,
    NSMutableURLRequest **out_request) {
	*out_request     = nil;
	NSString *string = [NSString stringWithUTF8String:url];
	if (!string)
		return CR_RESULT_NET_INVALID_URL;
	NSURL *parsed = [NSURL URLWithString:string];
	if (!parsed || !parsed.host)
		return CR_RESULT_NET_INVALID_URL;

	NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:parsed];
	request.timeoutInterval      = CRNET_APPLE_NO_LIMIT_SECONDS;
	for (uint32_t i = 0; i < header_count; ++i) {
		if (!headers[i].name || !headers[i].value)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		NSString *name  = [NSString stringWithUTF8String:headers[i].name];
		NSString *value = [NSString stringWithUTF8String:headers[i].value];
		if (!name || !value)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		[request addValue:value forHTTPHeaderField:name];
	}
	*out_request = request;
	return CR_SUCCESS;
}

// --------------------------------------------------------------------------
// The address policy (card S101): what a task's metrics say
// --------------------------------------------------------------------------

/* No delegate call names the address before a request is sent. A task's
 * metrics do, one transaction per request: for a data task before
 * didCompleteWithError, for a WebSocket task before didOpenWithProtocol
 * (both seen on macOS 27; W2, W3). So NSURLSession's earliest check is
 * BEFORE_END: a transfer's end, and a WebSocket connect's success, are
 * judged on the metrics. */

#define CRNET_APPLE_HOP_CAPACITY 32

struct crnet_apple_hop {
	bool          has_address;
	crnet_address address;
	bool          proxy;     // isProxyConnection: the address is the relay's
	bool          cache;     // resourceFetchType isn't NetworkLoad
	bool          multipath; // isMultipath: the address is the first subflow's
};

struct crnet_apple_metrics {
	bool                   in; // didFinishCollectingMetrics has come
	uint32_t               count;
	bool                   overflow;
	NSInteger              redirect_count;
	struct crnet_apple_hop hops[CRNET_APPLE_HOP_CAPACITY];
};

/* The Debug seam's edits (crnet_urlsession___testing_edit_metrics), applied
 * to the parsed records: a test can't make the system relay, cache or drop
 * a transaction on demand. The test declares the same values. */
#define CRNET_APPLE_EDIT_DROP_ALL                1u
#define CRNET_APPLE_EDIT_NIL_ADDRESS_LAST        2u
#define CRNET_APPLE_EDIT_PROXY_LAST              4u
#define CRNET_APPLE_EDIT_CACHE_LAST              8u
#define CRNET_APPLE_EDIT_MULTIPATH_LAST          16u
#define CRNET_APPLE_EDIT_DROP_LAST_TRANSACTION   32u
#define CRNET_APPLE_EDIT_REDIRECT_COUNT_PLUS_ONE 64u
#define CRNET_APPLE_EDIT_HOLD_COMPLETION         128u

/* A transaction's remoteAddress ("127.0.0.1", "::1", "fe80::1%lo0") and
 * remotePort as a crnet_address: inet_pton after any "%zone" is cut, the
 * zone an interface's name (if_nametoindex) or its number. False for nil
 * or anything that doesn't parse. */
static bool crnet_apple_parse_address(NSString *text, NSNumber *port, crnet_address *out) {
	memset(out, 0, sizeof(*out));
	const char *utf8 = text.UTF8String;
	if (!utf8 || !port)
		return false;
	char        host[128];
	const char *zone   = strchr(utf8, '%');
	size_t      length = zone ? (size_t)(zone - utf8) : strlen(utf8);
	if (length == 0 || length >= sizeof(host))
		return false;
	memcpy(host, utf8, length);
	host[length] = '\0';
	if (inet_pton(AF_INET, host, out->bytes) == 1) {
		if (zone)
			return false;
		out->family = CRNET_ADDRESS_FAMILY_IPV4;
	} else if (inet_pton(AF_INET6, host, out->bytes) == 1) {
		out->family = CRNET_ADDRESS_FAMILY_IPV6;
		if (zone && zone[1]) {
			unsigned index = if_nametoindex(zone + 1);
			if (index == 0) {
				char         *end    = NULL;
				unsigned long number = strtoul(zone + 1, &end, 10);
				if (!end || *end != '\0' || number == 0 || number > UINT32_MAX)
					return false;
				index = (unsigned)number;
			}
			out->scope_id = index;
		}
	} else {
		return false;
	}
	const NSInteger number = port.integerValue;
	if (number < 0 || number > 65535)
		return false;
	out->port = (uint16_t)number;
	return true;
}

/* Every transaction of `metrics` read into `out`, `edits` applied. */
static void crnet_apple_metrics_read(NSURLSessionTaskMetrics *metrics, uint32_t edits, struct crnet_apple_metrics *out) {
	memset(out, 0, sizeof(*out));
	for (NSURLSessionTaskTransactionMetrics *transaction in metrics.transactionMetrics) {
		if (out->count == CRNET_APPLE_HOP_CAPACITY) {
			out->overflow = true;
			break;
		}
		struct crnet_apple_hop *hop = &out->hops[out->count++];
		hop->has_address            = crnet_apple_parse_address(transaction.remoteAddress, transaction.remotePort, &hop->address);
		hop->proxy                  = transaction.proxyConnection ? true : false;
		hop->cache                  = transaction.resourceFetchType != NSURLSessionTaskMetricsResourceFetchTypeNetworkLoad;
		hop->multipath              = transaction.multipath ? true : false;
	}
	out->redirect_count = (NSInteger)metrics.redirectCount;
	if (out->count > 0) {
		struct crnet_apple_hop *last = &out->hops[out->count - 1];
		if (edits & CRNET_APPLE_EDIT_NIL_ADDRESS_LAST)
			last->has_address = false;
		if (edits & CRNET_APPLE_EDIT_PROXY_LAST)
			last->proxy = true;
		if (edits & CRNET_APPLE_EDIT_CACHE_LAST)
			last->cache = true;
		if (edits & CRNET_APPLE_EDIT_MULTIPATH_LAST)
			last->multipath = true;
		if (edits & CRNET_APPLE_EDIT_DROP_LAST_TRANSACTION)
			out->count--;
	}
	if (edits & CRNET_APPLE_EDIT_REDIRECT_COUNT_PLUS_ONE)
		out->redirect_count++;
	out->in = (edits & CRNET_APPLE_EDIT_DROP_ALL) == 0;
}

/* The record's peer: the most recent transaction that has an address. */
static void crnet_apple_metrics_peer(const struct crnet_apple_metrics *metrics, struct crnet_peer_record *record) {
	if (!metrics->in)
		return;
	for (uint32_t i = metrics->count; i > 0; --i) {
		if (metrics->hops[i - 1].has_address) {
			record->peer_known = true;
			record->peer       = metrics->hops[i - 1].address;
			return;
		}
	}
}

/* Whether a transaction's address is refused: the record failed with it.
 * A task that failed keeps its own failure unless this is so. */
static bool crnet_apple_refused_hop(const struct crnet_address_policy *policy, const struct crnet_apple_metrics *metrics, struct crnet_peer_record *record) {
	if (!policy || !metrics->in)
		return false;
	for (uint32_t i = 0; i < metrics->count; ++i) {
		struct crnet_address_verdict verdict;
		if (metrics->hops[i].has_address && crnet_address_policy_judge(policy, &metrics->hops[i].address, &verdict)) {
			crnet_peer_record_fail(record, &verdict, &metrics->hops[i].address);
			return true;
		}
	}
	return false;
}

static void crnet_apple_unverified(struct crnet_peer_record *record, CRNET_ADDRESS_REFUSAL reason, const struct crnet_apple_hop *hop) {
	struct crnet_address_verdict verdict;
	verdict.reason       = reason;
	verdict.prefix_index = UINT32_MAX;
	verdict.classes      = 0;
	crnet_peer_record_fail(record, &verdict, hop && hop->has_address ? &hop->address : NULL);
}

/* The policy's verdict on a task that ended well (crnet.h,
 * crnet_address_policy_desc; the draft's "Each stack", NSURLSession):
 * REFUSED for any transaction's refused address; then UNVERIFIED for
 * metrics that didn't come, a transaction through a proxy, from a cache,
 * without an address or multipath, fewer network transactions than the
 * hops this backend let through, or a redirect count that differs; else
 * CR_SUCCESS. The record says why. */
static CR_RESULT crnet_apple_judge(const struct crnet_address_policy *policy, const struct crnet_apple_metrics *metrics, uint32_t redirects,
                                    struct crnet_peer_record *record) {
	if (!policy)
		return CR_SUCCESS;
	if (crnet_apple_refused_hop(policy, metrics, record))
		return CR_RESULT_NET_ADDRESS_REFUSED;
	if (!metrics->in || metrics->overflow) {
		crnet_apple_unverified(record, CRNET_ADDRESS_REFUSAL_HOP_UNCHECKED, NULL);
		return CR_RESULT_NET_ADDRESS_UNVERIFIED;
	}
	uint32_t network = 0;
	for (uint32_t i = 0; i < metrics->count; ++i) {
		const struct crnet_apple_hop *hop = &metrics->hops[i];
		if (hop->proxy) {
			crnet_apple_unverified(record, CRNET_ADDRESS_REFUSAL_THROUGH_SYSTEM_PROXY, hop);
			return CR_RESULT_NET_ADDRESS_UNVERIFIED;
		}
		if (hop->cache) {
			crnet_apple_unverified(record, CRNET_ADDRESS_REFUSAL_FROM_CACHE, hop);
			return CR_RESULT_NET_ADDRESS_UNVERIFIED;
		}
		if (!hop->has_address || hop->multipath) {
			crnet_apple_unverified(record, CRNET_ADDRESS_REFUSAL_NO_ADDRESS, hop);
			return CR_RESULT_NET_ADDRESS_UNVERIFIED;
		}
		network++;
	}
	if (network < 1 + redirects || metrics->redirect_count != (NSInteger)redirects) {
		crnet_apple_unverified(record, CRNET_ADDRESS_REFUSAL_HOP_UNCHECKED, NULL);
		// The last hop's address stays the peer where the stack gave one.
		crnet_apple_metrics_peer(metrics, record);
		return CR_RESULT_NET_ADDRESS_UNVERIFIED;
	}
	return CR_SUCCESS;
}

/* A redirect's new request is followed only to these schemes (crnet.h,
 * follow_redirects): http(s), and for a WebSocket ws(s) as well. */
static BOOL crnet_apple_redirect_allowed(NSURL *url, BOOL websocket) {
	NSString *scheme = url.scheme.lowercaseString;
	if ([scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"])
		return YES;
	return websocket && ([scheme isEqualToString:@"ws"] || [scheme isEqualToString:@"wss"]);
}

// --------------------------------------------------------------------------
// TLS
// --------------------------------------------------------------------------

/* A crnet_tls_desc in the forms Security takes it, made once and held by
 * the session's delegate. Not changed after it is made, so the session's
 * queue reads it without a lock. */
@interface CrNetTLS : NSObject {
@public
	CRNET_TLS_TRUST trust;
	BOOL              skip_host_name_check;
	NSArray          *roots; // of SecCertificateRef, or nil
	NSData           *pins;  // CRNET_TLS_PIN_SIZE bytes each, or nil
	// The TLS floor (card S107), NONE for none; read once, into the
	// session's configuration.
	CRNET_TLS_VERSION floor;
}
@end

@implementation CrNetTLS

- (void)dealloc {
	[roots release];
	[pins release];
	[super dealloc];
}

@end

/* `*out_tls` is the caller's to release. */
static CR_RESULT crnet_apple_tls_create(const crnet_tls_desc *desc, CrNetTLS **out_tls) {
	*out_tls          = nil;
	CR_RESULT result = crnet_tls_desc_check(desc);
	if (CR_FAILED(result))
		return result;

	CrNetTLS *tls = [[CrNetTLS alloc] init];
	if (!tls)
		return CR_RESULT_OUT_OF_MEMORY;
	tls->trust                = desc->trust;
	tls->skip_host_name_check = desc->skip_host_name_check ? YES : NO;

	if (desc->root_count > 0) {
		NSMutableArray *roots = [[NSMutableArray alloc] initWithCapacity:desc->root_count];
		tls->roots            = roots;
		for (uint32_t i = 0; i < desc->root_count && !CR_FAILED(result); ++i) {
			// NULL for bytes that aren't a DER certificate.
			CFDataRef der = NULL;
			if (desc->roots[i].size <= (uint64_t)LONG_MAX)
				der = CFDataCreate(NULL, (const UInt8 *)desc->roots[i].data, (CFIndex)desc->roots[i].size);
			SecCertificateRef certificate = der ? SecCertificateCreateWithData(NULL, der) : NULL;
			if (certificate)
				[roots addObject:(id)certificate];
			else
				result = CR_RESULT_DESC_INVALID_PARAMETERS;
			if (certificate)
				CFRelease(certificate);
			if (der)
				CFRelease(der);
		}
	}
	if (!CR_FAILED(result) && desc->pin_count > 0) {
		tls->pins = [[NSData alloc] initWithBytes:desc->pins length:(NSUInteger)desc->pin_count * sizeof(crnet_tls_pin)];
		if (!tls->pins)
			result = CR_RESULT_OUT_OF_MEMORY;
	}

	if (CR_FAILED(result)) {
		[tls release];
		return result;
	}
	*out_tls = tls;
	return CR_SUCCESS;
}

/* Whether the server's own certificate - the first of the chain it sent -
 * has a public key that is one of the pins. */
static BOOL crnet_apple_pin_matches(CrNetTLS *tls, SecTrustRef trust) {
	BOOL       matches = NO;
	CFArrayRef chain   = SecTrustCopyCertificateChain(trust);
	CFDataRef  der     = NULL;
	if (chain && CFArrayGetCount(chain) > 0)
		der = SecCertificateCopyData((SecCertificateRef)CFArrayGetValueAtIndex(chain, 0));

	const uint8_t *info      = NULL;
	size_t         info_size = 0;
	if (der && crnet_certificate_public_key_info(CFDataGetBytePtr(der), (size_t)CFDataGetLength(der), &info, &info_size) && info_size <= UINT32_MAX) {
		uint8_t digest[CC_SHA256_DIGEST_LENGTH];
		CC_SHA256(info, (CC_LONG)info_size, digest);
		const uint8_t *pins  = (const uint8_t *)tls->pins.bytes;
		NSUInteger     count = tls->pins.length / CRNET_TLS_PIN_SIZE;
		for (NSUInteger i = 0; i < count && !matches; ++i)
			matches = memcmp(digest, pins + i * CRNET_TLS_PIN_SIZE, CRNET_TLS_PIN_SIZE) == 0;
	}

	if (der)
		CFRelease(der);
	if (chain)
		CFRelease(chain);
	return matches;
}

/* Answers one of the session's authentication questions. Only the one about
 * the server's certificate is Carrottus Net's; the rest go back to the stack
 * unanswered. NO when the certificate was turned away - the task then ends
 * as cancelled, which says nothing of why, so the delegate keeps this and
 * `out_reason`, the record of what Security or the pins had against it. */
static BOOL crnet_apple_answer_challenge(
    CrNetTLS *tls,
    NSURLAuthenticationChallenge *challenge,
    crnet_error *out_reason,
    void (^completionHandler)(NSURLSessionAuthChallengeDisposition, NSURLCredential *)) {
	SecTrustRef trust = challenge.protectionSpace.serverTrust;
	// A desc that asks for nothing leaves the stack's own check exactly as it is.
	bool plain = tls->trust == CRNET_TLS_TRUST_SYSTEM && !tls->skip_host_name_check && !tls->pins;
	if (plain || !trust || ![challenge.protectionSpace.authenticationMethod isEqualToString:NSURLAuthenticationMethodServerTrust]) {
		completionHandler(NSURLSessionAuthChallengePerformDefaultHandling, nil);
		return YES;
	}

	BOOL accepted = YES;
	if (tls->trust != CRNET_TLS_TRUST_ANY) {
		if (tls->skip_host_name_check) {
			// The trust arrives with the policy for a TLS server of this
			// host; the same policy for no host in particular replaces it.
			SecPolicyRef policy = SecPolicyCreateSSL(true, NULL);
			accepted            = policy && SecTrustSetPolicies(trust, policy) == errSecSuccess;
			if (policy)
				CFRelease(policy);
		}
		if (accepted && tls->roots) {
			accepted = SecTrustSetAnchorCertificates(trust, (CFArrayRef)tls->roots) == errSecSuccess &&
			           SecTrustSetAnchorCertificatesOnly(trust, tls->trust == CRNET_TLS_TRUST_ROOTS) == errSecSuccess;
		}
		if (!accepted) {
			// Security wouldn't take the policy or the roots; it gives no
			// more than that it failed.
			crnet_error_record(out_reason, CR_RESULT_NET_TLS_FAILED, CR_PLATFORM_ERROR_SOURCE_OSSTATUS, errSecInternalError, NULL);
		} else {
			CFErrorRef why = NULL;
			accepted       = SecTrustEvaluateWithError(trust, &why) ? YES : NO;
			if (!accepted)
				crnet_apple_record(out_reason, CR_RESULT_NET_TLS_FAILED, (NSError *)why);
			if (why)
				CFRelease(why);
		}
	}
	if (accepted && tls->pins && !crnet_apple_pin_matches(tls, trust)) {
		crnet_error_record(out_reason, CR_RESULT_NET_TLS_FAILED, CR_PLATFORM_ERROR_SOURCE_TLS_PIN, 0, NULL);
		accepted = NO;
	}

	if (accepted)
		completionHandler(NSURLSessionAuthChallengeUseCredential, [NSURLCredential credentialForTrust:trust]);
	else
		completionHandler(NSURLSessionAuthChallengeCancelAuthenticationChallenge, nil);
	return accepted;
}

// --------------------------------------------------------------------------
// HTTP
// --------------------------------------------------------------------------

/* NSURLSession moves a body by calling back, on the session's own queue,
 * and crnet.h has the caller ask for it in pieces instead. The two are
 * joined differently in each direction.
 *
 * A request body goes in through a pair of bound streams: NSURLSession
 * reads the request's body from one end as fast as the network takes it,
 * and crnet_http_transfer_send writes into the other, which has room for
 * a fixed amount and says when there is room again.
 *
 * A response body comes out one piece at a time. NSURLSession hands each
 * piece to the delegate, and the delegate does not return until the caller
 * has taken all of it - which is what holds NSURLSession back from reading
 * on ahead of a caller that isn't receiving. The cost is that the
 * session's queue stands still meanwhile, and with it every other callback
 * of that session; a client has one transfer at a time, so there is none
 * that could be kept waiting.
 *
 * Everything the callbacks write and the caller's thread reads is in one
 * object per transfer, behind one NSCondition. */

// How much request body the bound streams hold between the caller's write
// and NSURLSession's read.
#define CRNET_APPLE_BODY_STREAM_SIZE (64 * 1024)

@interface CrNetTransferState : NSObject <NSStreamDelegate> {
@public
	NSCondition *condition;

	NSURLSessionDataTask *task; // retained; nil until start
	BOOL                  follow_redirects;
	// crnet_http_transfer_abort was called. Never cleared.
	BOOL aborted;
	// The transfer is being destroyed: a delegate holding a piece for the
	// caller lets go of it.
	BOOL discarding;

	// The caller's end of the request body, or nil for a request that has
	// none to send. Its events come on `stream_queue`.
	NSOutputStream  *output; // retained
	dispatch_queue_t stream_queue;
	BOOL             output_closed;
	BOOL             output_failed;

	// The response, once its status and headers are in.
	NSHTTPURLResponse *response; // retained
	// The piece of body the delegate is holding for the caller, and how
	// much of it has been taken.
	NSData    *piece; // retained
	NSUInteger piece_offset;
	// The task's last callback has been made, and what it ended with.
	BOOL     completed;
	NSError *failure; // retained

	// A server certificate was turned away during this transfer, and why.
	BOOL          tls_refused;
	crnet_error tls_reason;

	// The wait set the transfer is in, or NULL. Told, with the condition
	// held, whenever what a call on the transfer would find has changed.
	struct crnet_wait_set_t *wait_set;

	// The address policy (card S101): the client's, which outlives the
	// transfer, or NULL. Under one the body's end is judged on the
	// metrics; without one they are only recorded, for the peer address.
	const struct crnet_address_policy *policy;
	uint32_t                           edits; // the Debug seam's, at start
	BOOL                               hold_completion;
	struct crnet_apple_metrics         metrics;
	uint32_t                           redirects; // let through
	BOOL                               redirect_refused;
	struct crnet_peer_record           record;
}
@end

@implementation CrNetTransferState

- (instancetype)init {
	self = [super init];
	if (self)
		condition = [[NSCondition alloc] init];
	return self;
}

- (void)dealloc {
	[condition release];
	[task release];
	[output release];
	if (stream_queue)
		dispatch_release(stream_queue);
	[response release];
	[piece release];
	[failure release];
	[super dealloc];
}

// The request body's stream has room again, or has failed. Either is
// something a send may be waiting to hear.
- (void)stream:(NSStream *)stream handleEvent:(NSStreamEvent)event {
	[condition lock];
	if (event & NSStreamEventErrorOccurred)
		output_failed = YES;
	[condition broadcast];
	crnet_wait_set_notify(wait_set);
	[condition unlock];
}

@end

/* The session's delegate. It knows the one transfer its client has under
 * way and passes each callback on to that transfer's state - or drops it,
 * when it is for a task that has since been destroyed and replaced. */
@interface CrNetHTTPDelegate : NSObject <NSURLSessionDataDelegate> {
@public
	// The client's, for as long as the client lasts.
	CrNetTLS *tls; // retained
	// Guards `current`.
	NSLock               *lock;
	CrNetTransferState *current; // retained, or nil
}
@end

@implementation CrNetHTTPDelegate

- (instancetype)init {
	self = [super init];
	if (self)
		lock = [[NSLock alloc] init];
	return self;
}

- (void)dealloc {
	[tls release];
	[lock release];
	[current release];
	[super dealloc];
}

// The state `task` belongs to, kept alive for the callback that asked, or
// nil for a task that is no longer the client's transfer.
- (CrNetTransferState *)stateForTask:(NSURLSessionTask *)task {
	[lock lock];
	CrNetTransferState *state = (current && current->task == task) ? [[current retain] autorelease] : nil;
	[lock unlock];
	return state;
}

- (void)URLSession:(NSURLSession *)session
    didReceiveChallenge:(NSURLAuthenticationChallenge *)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential *))completionHandler {
	// A challenge comes for a connection, not for a task, so it is the
	// transfer under way that it is answered for.
	[lock lock];
	CrNetTransferState *state = [[current retain] autorelease];
	[lock unlock];

	crnet_error reason;
	crnet_error_clear(&reason);
	if (!crnet_apple_answer_challenge(tls, challenge, &reason, completionHandler) && state) {
		[state->condition lock];
		state->tls_refused = YES;
		state->tls_reason  = reason;
		[state->condition unlock];
	}
}

- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)redirection
                    newRequest:(NSURLRequest *)request
             completionHandler:(void (^)(NSURLRequest *))completionHandler {
	// nil ends the task with the 3xx itself as its response. A redirect to
	// a scheme other than http(s) is not followed: the task is cancelled and
	// its end is CR_RESULT_NET_UNSUPPORTED.
	CrNetTransferState *state = [self stateForTask:task];
	if (!state || !state->follow_redirects) {
		completionHandler(nil);
		return;
	}
	if (!crnet_apple_redirect_allowed(request.URL, NO)) {
		[state->condition lock];
		state->redirect_refused = YES;
		[state->condition unlock];
		[task cancel];
		completionHandler(nil);
		return;
	}
	[state->condition lock];
	state->redirects++;
	[state->condition unlock];
	completionHandler(request);
}

- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    didFinishCollectingMetrics:(NSURLSessionTaskMetrics *)metrics {
	CrNetTransferState *state = [self stateForTask:task];
	if (!state)
		return;
	[state->condition lock];
	crnet_apple_metrics_read(metrics, state->edits, &state->metrics);
	crnet_apple_metrics_peer(&state->metrics, &state->record);
	[state->condition broadcast];
	crnet_wait_set_notify(state->wait_set);
	[state->condition unlock];
}

- (void)URLSession:(NSURLSession *)session
                 task:(NSURLSessionTask *)task
    needNewBodyStream:(void (^)(NSInputStream *))completionHandler {
	// NSURLSession wants the request body from its beginning again. It has
	// passed through and is not here to give.
	completionHandler(nil);
}

- (void)URLSession:(NSURLSession *)session
              dataTask:(NSURLSessionDataTask *)dataTask
    didReceiveResponse:(NSURLResponse *)answer
     completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
	CrNetTransferState *state = [self stateForTask:dataTask];
	if (!state) {
		completionHandler(NSURLSessionResponseCancel);
		return;
	}
	[state->condition lock];
	if ([answer isKindOfClass:[NSHTTPURLResponse class]]) {
		// A redirect NSURLSession didn't offer to follow because its scheme
		// isn't one it carries: not followed, as one it offered isn't.
		NSHTTPURLResponse *http     = (NSHTTPURLResponse *)answer;
		NSString          *location = [http valueForHTTPHeaderField:@"Location"];
		if (state->follow_redirects && http.statusCode >= 300 && http.statusCode < 400 && location) {
			NSURL *to = [NSURL URLWithString:location relativeToURL:http.URL];
			if (to && !crnet_apple_redirect_allowed(to, NO)) {
				state->redirect_refused = YES;
				[state->condition broadcast];
				crnet_wait_set_notify(state->wait_set);
				[state->condition unlock];
				completionHandler(NSURLSessionResponseCancel);
				return;
			}
		}
		[state->response release];
		state->response = (NSHTTPURLResponse *)[answer retain];
	}
	[state->condition broadcast];
	crnet_wait_set_notify(state->wait_set);
	[state->condition unlock];
	completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession *)session
          dataTask:(NSURLSessionDataTask *)dataTask
    didReceiveData:(NSData *)data {
	CrNetTransferState *state = [self stateForTask:dataTask];
	if (!state || data.length == 0)
		return;

	// NSURLSession hands the body over already decoded. This doesn't
	// return until the caller has taken the whole piece, or has shown it
	// never will.
	[state->condition lock];
	if (!state->aborted && !state->discarding) {
		state->piece        = [data retain];
		state->piece_offset = 0;
		[state->condition broadcast];
		crnet_wait_set_notify(state->wait_set);
		while (state->piece && !state->aborted && !state->discarding)
			[state->condition wait];
		[state->piece release];
		state->piece = nil;
	}
	[state->condition unlock];
}

- (void)URLSession:(NSURLSession *)session
                    task:(NSURLSessionTask *)task
    didCompleteWithError:(NSError *)error {
	// Always the task's last callback, cancelled or not.
	CrNetTransferState *state = [self stateForTask:task];
	if (!state)
		return;
	[state->condition lock];
	state->completed = YES;
	state->failure   = [error retain];
	[state->condition broadcast];
	crnet_wait_set_notify(state->wait_set);
	[state->condition unlock];
}

@end

struct crnet_http_client_t {
	cr_object_head     head; // first: crnethttp.c reaches the allocator through it
	crnet_instance     instance; // for a wait set, to tell its members' instances apart
	NSURLSession        *session;
	CrNetHTTPDelegate *delegate;
	// The address policy's copy (card S101), NULL for none.
	struct crnet_address_policy *policy;
	// The Debug seam's edits for the next transfer's metrics.
	uint32_t testing_edits;
};

CRNET_ADDRESS_CHECK crnet_http_backend_address_check(crnet_instance instance) {
	(void)instance;
	return CRNET_ADDRESS_CHECK_BEFORE_END;
}

#if CRNET_EXT_WEBSOCKET
CRNET_ADDRESS_CHECK crnet_websocket_backend_address_check(crnet_instance instance) {
	(void)instance;
	return CRNET_ADDRESS_CHECK_BEFORE_END;
}
#endif

#if _DEBUG
/* The test seam (Debug only, in no public header; the test declares it):
 * the client's next transfer's parsed metrics are edited before they are
 * judged (CRNET_APPLE_EDIT_*). */
void crnet_urlsession___testing_edit_metrics(crnet_http_client client, uint32_t edits);
void crnet_urlsession___testing_edit_metrics(crnet_http_client client, uint32_t edits) {
	if (client)
		client->testing_edits = edits;
}
#endif

crnet_instance crnet_http_client_instance(crnet_http_client client) { return client ? client->instance : NULL; }

/* The backend's side of a crnet_http_transfer_t. */
struct crnet_apple_http {
	struct crnet_http_client_t *client;
	CrNetTransferState         *state;
};

CR_RESULT crnet_http_client_create(
    crnet_instance instance,
    const crnet_http_client_desc *desc,
    crnet_http_client *out_client) {
	if (!out_client)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_client = NULL;
	if (!instance)
		return CR_RESULT_NET_INVALID_INSTANCE;
	if (CR_STALE(instance, "crnet_http_client_create", "instance"))
		return CR_RESULT_NET_INVALID_INSTANCE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crnet_address_policy_desc *policy_desc = NULL;
	const crnet_tls_floor_desc      *floor_desc  = NULL;
	const CR_RESULT                  base_sr     = crnet_desc_chain_find(&desc->base, CR_STRUCT_TYPE_NET_HTTP_CLIENT_DESC, &policy_desc, &floor_desc);
	if (base_sr != CR_SUCCESS)
		return base_sr;

	CrNetTLS *tls    = nil;
	CR_RESULT  result = crnet_apple_tls_create(&desc->tls, &tls);
	if (CR_FAILED(result))
		return result;
	// The floor's value (card S107), right after the TLS desc's checks.
	result = crnet_tls_floor_check(floor_desc);
	if (CR_FAILED(result)) {
		[tls release];
		return result;
	}
	tls->floor = crnet_tls_floor_version(floor_desc);
	const CR_ALLOCATOR *allocator = &instance->head.allocator;
	struct crnet_proxy  proxy;
	result = crnet_proxy_parse(allocator, &desc->proxy, &proxy);
	if (!CR_FAILED(result) && policy_desc)
		result = crnet_address_policy_check(policy_desc, desc->proxy.mode);
	if (CR_FAILED(result)) {
		crnet_proxy_free(allocator, &proxy);
		[tls release];
		return result;
	}

	struct crnet_http_client_t *client = CR_NEW_ZEROED(allocator, struct crnet_http_client_t);
	if (!client) {
		crnet_proxy_free(allocator, &proxy);
		[tls release];
		return CR_RESULT_OUT_OF_MEMORY;
	}
	// The policy's copy, then whether this stack can check by its latest
	// point: NSURLSession's earliest is the end.
	result = crnet_address_policy_take(allocator, policy_desc, desc->proxy.mode, crnet_http_backend_address_check(instance), &client->policy);
	if (CR_FAILED(result)) {
		crnet_proxy_free(allocator, &proxy);
		[tls release];
		CR_DELETE(allocator, struct crnet_http_client_t, client);
		return result;
	}
	client->head.allocator = *allocator;
	CR_BIRTH_IN(client, &instance->quarantine);
	client->instance = instance;

	@autoreleasepool {
		NSURLSessionConfiguration *configuration = crnet_apple_configuration(&proxy, tls->floor);
		client->delegate                         = [[CrNetHTTPDelegate alloc] init];
		// The delegate's from here, or nobody's.
		if (client->delegate)
			client->delegate->tls = tls;
		else
			[tls release];
		// A serial queue of the session's own making carries the callbacks.
		if (configuration && client->delegate)
			client->session = [[NSURLSession sessionWithConfiguration:configuration delegate:client->delegate delegateQueue:nil] retain];
	}
	crnet_proxy_free(allocator, &proxy);
	if (!client->delegate || !client->session) {
		[client->session invalidateAndCancel];
		[client->session release];
		[client->delegate release];
		crnet_address_policy_free(allocator, client->policy);
		CR_DELETE(allocator, struct crnet_http_client_t, client);
		return CR_RESULT_GENERAL_FAILURE;
	}

	*out_client = client;
	return CR_SUCCESS;
}

void crnet_http_client_destroy(crnet_http_client client) {
	if (!client)
		return;
	if (CR_STALE(client, "crnet_http_client_destroy", "client"))
		return;
	// The session holds its delegate until it is invalidated.
	[client->session invalidateAndCancel];
	[client->session release];
	[client->delegate release];
	CR_KILL(client);
	const CR_ALLOCATOR allocator = client->head.allocator;
	crnet_address_policy_free(&allocator, client->policy);
	cr_string_free(&allocator, client->head.debug_name);
	CR_RETIRE(CR_QUARANTINE_OF(client), &allocator, struct crnet_http_client_t, client);
}

/* The record and the result for a transfer NSURLSession ended with
 * `error`. A certificate the delegate turned away ends the task as
 * cancelled, which says nothing of why, so that is told apart by what was
 * done. Called with the state's condition held. */
static CR_RESULT crnet_apple_http_failed(struct crnet_http_transfer_t *transfer, CrNetTransferState *state, NSError *error, CR_RESULT otherwise) {
	// Carrottus Net's own doings record nothing: a redirect to another
	// scheme, and a policy's refusal of an address the task reached.
	if (state->redirect_refused)
		return CR_RESULT_NET_UNSUPPORTED;
	if (crnet_apple_refused_hop(state->policy, &state->metrics, &state->record))
		return CR_RESULT_NET_ADDRESS_REFUSED;
	if (state->tls_refused) {
		transfer->error = state->tls_reason;
		return CR_RESULT_NET_TLS_FAILED;
	}
	return crnet_apple_record(&transfer->error, crnet_apple_result(error, otherwise), error);
}

CR_RESULT crnet_http_backend_create(struct crnet_http_transfer_t *transfer) {
	struct crnet_apple_http *http = CR_NEW_ZEROED(&transfer->head.allocator, struct crnet_apple_http);
	if (!http)
		return CR_RESULT_OUT_OF_MEMORY;
	http->client = transfer->client;
	http->state  = [[CrNetTransferState alloc] init];
	if (!http->state || !http->state->condition) {
		[http->state release];
		CR_DELETE(&transfer->head.allocator, struct crnet_apple_http, http);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	transfer->backend = http;
	return CR_SUCCESS;
}

/* Run by dispatch_sync_f() on a queue only to wait for what is queued
 * before it. */
static void crnet_apple_drained(void *context) { (void)context; }

void crnet_http_backend_destroy(struct crnet_http_transfer_t *transfer) {
	struct crnet_apple_http *http = (struct crnet_apple_http *)transfer->backend;
	if (!http)
		return;
	CrNetTransferState *state = http->state;

	// A delegate holding a piece for the caller is let go first: it is
	// standing on the queue everything else here has to get through.
	[state->condition lock];
	state->discarding = YES;
	BOOL completed    = state->completed;
	[state->condition broadcast];
	[state->condition unlock];

	// A task that ran to its end has left its connection with the session.
	// Cancelling one that didn't is what drops its connection.
	if (!completed)
		[state->task cancel];

	if (state->output) {
		// In this order. An event CoreFoundation queued on stream_queue
		// before the queue is unset still runs after it, and holds the
		// wrapper Foundation keeps for the delegate, not the delegate:
		// setting the delegate to nil first frees that wrapper under the
		// queued event (EXC_BAD_ACCESS in _signalEventSync). So the queue
		// is unset, then drained, while the delegate (this state, held
		// here) still stands; only then is the delegate let go and the
		// stream closed, with no queue left to signal.
		CFWriteStreamSetDispatchQueue((CFWriteStreamRef)state->output, NULL);
		dispatch_sync_f(state->stream_queue, NULL, crnet_apple_drained);
		state->output.delegate = nil;
		[state->output close];
	}

	// From here the delegate passes nothing more on to this state; a
	// callback already on its way holds the state itself until it is done.
	CrNetHTTPDelegate *delegate = http->client->delegate;
	[delegate->lock lock];
	if (delegate->current == state) {
		[delegate->current release];
		delegate->current = nil;
	}
	[delegate->lock unlock];

	[state release];
	CR_DELETE(&transfer->head.allocator, struct crnet_apple_http, http);
	transfer->backend = NULL;
}

void crnet_http_backend_abort(struct crnet_http_transfer_t *transfer) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;
	[state->condition lock];
	state->aborted = YES;
	// Cancelling ends the task, which wakes whoever was waiting on it, and
	// the broadcast wakes a delegate that was holding a piece.
	[state->task cancel];
	[state->condition broadcast];
	crnet_wait_set_notify(state->wait_set);
	[state->condition unlock];
}

bool crnet_http_backend_aborted(struct crnet_http_transfer_t *transfer) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;
	[state->condition lock];
	bool aborted = state->aborted;
	[state->condition unlock];
	return aborted;
}

CR_RESULT crnet_http_backend_start(
    struct crnet_http_transfer_t *transfer,
    const crnet_http_transfer_desc *desc,
    enum crnet_accept_encoding encoding) {
	// NSURLSession sends a caller's Accept-Encoding in place of its own and
	// needs no telling.
	(void)encoding;
	struct crnet_apple_http *http     = (struct crnet_apple_http *)transfer->backend;
	CrNetTransferState      *state    = http->state;
	CrNetHTTPDelegate       *delegate = http->client->delegate;

	@autoreleasepool {
		NSMutableURLRequest *request        = nil;
		CR_RESULT           request_result = crnet_apple_request(desc->url, desc->headers, desc->header_count, &request);
		if (CR_FAILED(request_result))
			return request_result;
		NSString *method = [NSString stringWithUTF8String:desc->method];
		if (!method)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		// The method as given. NSURLSession itself knows a HEAD's response
		// has no body, by the same exact name crnet.h goes by.
		request.HTTPMethod = method;

		// What the request says of its body comes from the desc. A sized
		// body is announced here; one that is there and empty is given as
		// just that; one with bytes to come, sized or not, is read by
		// NSURLSession from the stream the caller's sends write into.
		BOOL streams = NO;
		if (transfer->body == CRNET_HTTP_BODY_SIZED) {
			[request setValue:[NSString stringWithFormat:@"%llu", (unsigned long long)transfer->body_size] forHTTPHeaderField:@"Content-Length"];
			if (transfer->body_size == 0)
				request.HTTPBody = [NSData data];
			else
				streams = YES;
		} else if (transfer->body == CRNET_HTTP_BODY_UNSIZED) {
			streams = YES;
		}
		if (streams) {
			NSInputStream  *input  = nil;
			NSOutputStream *output = nil;
			[NSStream getBoundStreamsWithBufferSize:CRNET_APPLE_BODY_STREAM_SIZE inputStream:&input outputStream:&output];
			if (!input || !output)
				return CR_RESULT_OUT_OF_MEMORY;
			request.HTTPBodyStream = input;
			state->output          = [output retain];
			state->stream_queue    = dispatch_queue_create("crnet.http.body", DISPATCH_QUEUE_SERIAL);
			// The stream's events - room again, or an error - come on a
			// queue of its own, not on a run loop the caller would have to
			// be running.
			output.delegate = state;
			CFWriteStreamSetDispatchQueue((CFWriteStreamRef)output, state->stream_queue);
			[output open];
		}

		// One transfer on a client at a time: the delegate passes its
		// callbacks to one state.
		[delegate->lock lock];
		if (delegate->current) {
			[delegate->lock unlock];
			return CR_RESULT_NET_INVALID_HTTP_TRANSFER;
		}
		// Under both locks, so that an abort lands either before the task
		// exists (and the first wait sees it) or on a task it can cancel.
		[state->condition lock];
		state->follow_redirects     = desc->follow_redirects ? YES : NO;
		state->policy               = http->client->policy;
		state->edits                = http->client->testing_edits;
		state->hold_completion      = (state->edits & CRNET_APPLE_EDIT_HOLD_COMPLETION) != 0;
		http->client->testing_edits = 0;
		state->task                 = [[http->client->session dataTaskWithRequest:request] retain];
		BOOL made               = state->task != nil;
		BOOL aborted            = state->aborted;
		if (made)
			delegate->current = [state retain];
		[state->condition unlock];
		[delegate->lock unlock];
		if (!made)
			return CR_RESULT_NET_HTTP_FAILED;
		if (aborted)
			return CR_RESULT_NET_ABORTED;

		// NSURLSession connects when it is ready to and says nothing of it,
		// so there is nothing here to wait for, whatever the limit
		// (CRNET_NO_WAIT included): a server that can't be reached is
		// reported by the first call that needs it, as crnet.h allows, and
		// there is never a start under way for send or receive_response to
		// carry on.
		[state->task resume];
	}
	return CR_SUCCESS;
}

CR_RESULT crnet_http_backend_send(
    struct crnet_http_transfer_t *transfer,
    const void *data,
    size_t size,
    uint32_t timeout_ms,
    size_t *out_sent) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;

	@autoreleasepool {
		NSDate    *limit  = crnet_apple_date_limit(timeout_ms);
		CR_RESULT result = CR_SUCCESS;

		[state->condition lock];
		// With CRNET_NO_WAIT the limit has already passed and this only
		// looks at whether there is room.
		while (!state->aborted && !state->completed && !state->response && !state->output_failed && !state->output.hasSpaceAvailable) {
			if (![state->condition waitUntilDate:limit])
				break;
		}

		if (state->aborted) {
			result = CR_RESULT_NET_ABORTED;
		} else if (state->completed && state->failure) {
			// The task ended while the body was still going in.
			result = crnet_apple_http_failed(transfer, state, state->failure, CR_RESULT_NET_SEND_FAILED);
		} else if (state->completed || state->response) {
			// The server has answered without waiting for the rest of the
			// body - a refusal, usually. NSURLSession stops reading the
			// body once it has the answer, so the stream would never have
			// room again; there is nowhere for the bytes to go and a
			// response for the caller to read, and they are let through as
			// sent.
			*out_sent = size;
		} else if (state->output_failed) {
			result = crnet_apple_http_failed(transfer, state, state->output.streamError, CR_RESULT_NET_SEND_FAILED);
		} else if (!state->output.hasSpaceAvailable) {
			result = CR_RESULT_NET_TIMED_OUT;
		} else {
			// With room there, this takes what fits and returns.
			NSInteger written = [state->output write:(const uint8_t *)data maxLength:(NSUInteger)size];
			if (written > 0)
				*out_sent = (size_t)written;
			else
				result = crnet_apple_http_failed(transfer, state, state->output.streamError, CR_RESULT_NET_SEND_FAILED);
		}
		[state->condition unlock];
		return result;
	}
}

CR_RESULT crnet_http_backend_receive_response(
    struct crnet_http_transfer_t *transfer,
    uint32_t timeout_ms) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;

	@autoreleasepool {
		NSDate *limit = crnet_apple_date_limit(timeout_ms);

		[state->condition lock];
		// Said once: closing the caller's end is how NSURLSession, reading
		// the other, comes to the body's end.
		if (state->output && !state->output_closed) {
			state->output_closed = YES;
			[state->output close];
		}
		while (!state->aborted && !state->completed && !state->response) {
			if (![state->condition waitUntilDate:limit])
				break;
		}

		CR_RESULT result = CR_SUCCESS;
		if (state->aborted) {
			result = CR_RESULT_NET_ABORTED;
		} else if (state->redirect_refused) {
			result = CR_RESULT_NET_UNSUPPORTED;
		} else if (state->response) {
			// NSURLSession gives the headers with a repeated name already
			// joined into one value, which is the form crnet.h promises.
			transfer->response.status = (uint32_t)state->response.statusCode;
			__block bool stored       = true;
			[state->response.allHeaderFields enumerateKeysAndObjectsUsingBlock:^(id key, id object, BOOL *stop) {
				if (![key isKindOfClass:[NSString class]] || ![object isKindOfClass:[NSString class]])
					return;
				const char *name  = [(NSString *)key UTF8String];
				const char *value = [(NSString *)object UTF8String];
				if (!name || !value)
					return;
				// On the caller's thread: enumerating runs the block here.
				if (!crnet_head_add_header(&transfer->head.allocator, &transfer->response, name, strlen(name), value, strlen(value))) {
					stored = false;
					*stop  = YES;
				}
			}];
			if (!stored)
				result = CR_RESULT_OUT_OF_MEMORY;
		} else if (state->completed) {
			// Ended with no response.
			result = crnet_apple_http_failed(transfer, state, state->failure, CR_RESULT_NET_HTTP_FAILED);
		} else {
			result = CR_RESULT_NET_TIMED_OUT;
		}
		[state->condition unlock];
		return result;
	}
}

void crnet_http_backend_peer_record(struct crnet_http_transfer_t *transfer, struct crnet_peer_record *out_record) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;
	[state->condition lock];
	*out_record = state->record;
	[state->condition unlock];
}

// For a wait set (see the end of crnetshared.h). NSURLSession reports
// through callbacks, so there is no socket to poll: the transfer's state
// keeps its set, tells it above whenever a call would find something new,
// and is asked here.

void crnet_http_backend_wait_attach(struct crnet_http_transfer_t *transfer, struct crnet_wait_set_t *set) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;
	[state->condition lock];
	state->wait_set = set;
	[state->condition unlock];
}

void crnet_http_backend_wait_detach(struct crnet_http_transfer_t *transfer) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;
	// Every notification is made with the condition held, so none is under
	// way once this has it.
	[state->condition lock];
	state->wait_set = NULL;
	[state->condition unlock];
}

uint32_t crnet_http_backend_wait_prepare(struct crnet_http_transfer_t *transfer, uint32_t wait_for, struct crnet_wait_poll *poll) {
	(void)wait_for;
	(void)poll;
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;
	[state->condition lock];
	const BOOL ended = state->aborted || state->completed;
	uint32_t   ready = 0;
	switch (transfer->phase) {
	case CRNET_HTTP_PHASE_SENDING:
		// receive_response comes next once the body is in; send, until then,
		// takes bytes when the stream has room - or lets them through once
		// the server has answered (see crnet_http_backend_send).
		if (ended || state->response)
			ready |= CRNET_WAIT_FOR_INCOMING;
		if (ended || state->response || state->output_failed || !state->output || state->output.hasSpaceAvailable)
			ready |= CRNET_WAIT_FOR_ROOM;
		break;
	case CRNET_HTTP_PHASE_AWAITING:
		if (ended || state->response)
			ready |= CRNET_WAIT_FOR_INCOMING;
		ready |= CRNET_WAIT_FOR_ROOM; // send returns at once, out of order
		break;
	case CRNET_HTTP_PHASE_RESPONDED:
		if (ended || state->piece)
			ready |= CRNET_WAIT_FOR_INCOMING;
		ready |= CRNET_WAIT_FOR_ROOM;
		break;
	default:
		ready = CRNET_WAIT_FOR_INCOMING | CRNET_WAIT_FOR_ROOM;
		break;
	}
	[state->condition unlock];
	return ready;
}

CR_RESULT crnet_http_backend_recv(
    struct crnet_http_transfer_t *transfer,
    void *data,
    size_t size,
    uint32_t timeout_ms,
    size_t *out_received) {
	CrNetTransferState *state = ((struct crnet_apple_http *)transfer->backend)->state;

	@autoreleasepool {
		NSDate *limit = crnet_apple_date_limit(timeout_ms);

		[state->condition lock];
		// With CRNET_NO_WAIT the limit has already passed and this only
		// looks at what is there. The Debug seam may hold the completion
		// back from one wait, to show a time-out there leaves the transfer
		// usable.
		while (!state->aborted && !(state->completed && !state->hold_completion) && !state->piece) {
			if (![state->condition waitUntilDate:limit])
				break;
		}

		CR_RESULT result = CR_SUCCESS;
		if (state->aborted) {
			result = CR_RESULT_NET_ABORTED;
		} else if (state->redirect_refused) {
			result = CR_RESULT_NET_UNSUPPORTED;
		} else if (!state->piece && state->completed && state->hold_completion) {
			state->hold_completion = NO;
			result                 = CR_RESULT_NET_TIMED_OUT;
		} else if (state->piece) {
			NSUInteger left  = state->piece.length - state->piece_offset;
			NSUInteger bytes = size < (size_t)left ? (NSUInteger)size : left;
			// A piece need not be one stretch of memory; this copies across
			// whatever it is made of.
			[state->piece getBytes:data range:NSMakeRange(state->piece_offset, bytes)];
			state->piece_offset += bytes;
			*out_received        = (size_t)bytes;
			if (state->piece_offset == state->piece.length) {
				// All taken: the delegate holding it can go back for more.
				[state->piece release];
				state->piece = nil;
				[state->condition broadcast];
			}
		} else if (state->completed) {
			// The body's end, or under a policy the verdict on the metrics
			// in its place (they come before the completion).
			if (state->failure)
				result = crnet_apple_http_failed(transfer, state, state->failure, CR_RESULT_NET_RECV_FAILED);
			else
				result = crnet_apple_judge(state->policy, &state->metrics, state->redirects, &state->record);
			if (!CR_FAILED(result))
				*out_received = 0;
		} else {
			result = CR_RESULT_NET_TIMED_OUT;
		}
		[state->condition unlock];
		return result;
	}
}

#if CRNET_EXT_WEBSOCKET

// --------------------------------------------------------------------------
// WebSocket
// --------------------------------------------------------------------------

/* Everything the session's callbacks write and the caller's threads read,
 * behind one NSCondition. It is the session's delegate and is also retained
 * by each receive block, so it outlives a socket that was destroyed with a
 * callback still on its way. */
@interface CrNetWebSocketState : NSObject <NSURLSessionWebSocketDelegate> {
@public
	NSCondition *condition;

	// crnet_websocket_abort was called. Never cleared.
	BOOL aborted;

	// The opening request: 0 not started or still waiting, 1 open, 2 failed.
	// `outcome_taken` once connect or connect_continue has returned the
	// outcome: until then the socket counts as not connected, whatever
	// open_state says (crnet.h, "Steps").
	BOOL      connect_called;
	int       open_state;
	BOOL      outcome_taken;
	uint32_t  http_status;
	NSError  *open_error;
	// Set by connect before the session exists. A server certificate it
	// turned away is recorded for connect to report.
	CrNetTLS   *tls;
	BOOL          tls_refused;
	crnet_error tls_reason;
	// What the receive that ended the connection failed with.
	crnet_error receive_error;

	// The wait set this socket is in, or NULL. Told, with the condition
	// held, whenever what a call would find has changed: the opening's
	// outcome, a receive's answer, the message in flight gone.
	struct crnet_wait_set_t *wait_set;

	// One message in flight at a time (crnet.h, crnet_websocket_send()):
	// taken by a send and not yet reported gone by NSURLSession, whose
	// NSData holds the copy. Written by the send's completion, which
	// captures this state (never the socket) and so may land after
	// destroy; read by send, flush and close. A failure is kept for the
	// sending call that finds it, and every later one.
	BOOL          send_in_flight;
	BOOL          send_failed;
	crnet_error send_failure;

	// From the connect desc: what becomes of an opening request the server
	// answers with a redirect.
	BOOL follow_redirects;

	// A receive has been asked of the task and hasn't called back yet.
	BOOL receive_pending;
	// The message being handed to the caller, and how much of it has gone.
	BOOL                      has_message;
	NSData                   *message;
	NSUInteger                message_offset;
	CRNET_WEBSOCKET_MESSAGE message_type;

	// The address policy (card S101): the socket's copy, set by connect, or
	// NULL. The opening's success is judged on the metrics, which come
	// before didOpenWithProtocol (W2).
	struct crnet_address_policy *policy;
	struct crnet_apple_metrics   metrics;
	uint32_t                     redirects; // let through
	BOOL                         redirect_refused;
	struct crnet_peer_record     record;

	// Nothing more will arrive: a receive failed, or this side closed.
	BOOL finished;
	BOOL too_big;
	// The peer's close frame arrived / this side sent one.
	BOOL     peer_closed;
	uint16_t close_code;
	BOOL     close_requested;

	// The subprotocol the server chose (card S111): the opening response's
	// Sec-WebSocket-Protocol, lines joined by Foundation, retained by
	// didOpenWithProtocol under the condition, nil for none. Connect or
	// continue copies it out on the caller's thread, so the caller's
	// allocator is never called from the session's queue.
	NSString *protocol_answer;
}
@end

@implementation CrNetWebSocketState

- (instancetype)init {
	self = [super init];
	if (self)
		condition = [[NSCondition alloc] init];
	return self;
}

- (void)dealloc {
	[condition release];
	[open_error release];
	[message release];
	[tls release];
	[protocol_answer release];
	[super dealloc];
}

- (void)URLSession:(NSURLSession *)session
    didReceiveChallenge:(NSURLAuthenticationChallenge *)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential *))completionHandler {
	crnet_error reason;
	crnet_error_clear(&reason);
	if (!crnet_apple_answer_challenge(tls, challenge, &reason, completionHandler)) {
		[condition lock];
		tls_refused = YES;
		tls_reason  = reason;
		[condition unlock];
	}
}

- (void)URLSession:(NSURLSession *)session
          webSocketTask:(NSURLSessionWebSocketTask *)webSocketTask
    didOpenWithProtocol:(NSString *)protocol {
	[condition lock];
	if (open_state == 0) {
		open_state  = 1;
		http_status = 101;
		// The header, not `protocol`: the wire's value, which the argument
		// may filter. That `response` is set here rests on WebKit's use
		// (WebSocketTaskCocoa.mm), not on Apple's documentation: the Mac's
		// pass records whether it ever isn't (card S111, test 1).
		NSURLResponse *response = webSocketTask.response;
		if ([response isKindOfClass:[NSHTTPURLResponse class]])
			protocol_answer = [[(NSHTTPURLResponse *)response valueForHTTPHeaderField:@"Sec-WebSocket-Protocol"] copy];
	}
	[condition broadcast];
	crnet_wait_set_notify(wait_set);
	[condition unlock];
}

- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)redirection
                    newRequest:(NSURLRequest *)request
             completionHandler:(void (^)(NSURLRequest *))completionHandler {
	// Answered either way, so that it is the desc and not NSURLSession's
	// default that decides. nil ends the task with the 3xx as its
	// response, which connect then reports as the server's refusal. A
	// redirect to a scheme other than ws(s) or http(s) is not followed:
	// connect returns CR_RESULT_NET_UNSUPPORTED.
	if (follow_redirects && !crnet_apple_redirect_allowed(request.URL, YES)) {
		[condition lock];
		redirect_refused = YES;
		[condition unlock];
		[task cancel];
		completionHandler(nil);
		return;
	}
	if (follow_redirects) {
		[condition lock];
		redirects++;
		[condition unlock];
	}
	completionHandler(follow_redirects ? request : nil);
}

- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    didFinishCollectingMetrics:(NSURLSessionTaskMetrics *)collected {
	[condition lock];
	// Read once: a WebSocket task's metrics come before its open and not
	// again at its end (W2).
	if (!metrics.in) {
		crnet_apple_metrics_read(collected, 0, &metrics);
		crnet_apple_metrics_peer(&metrics, &record);
	}
	[condition broadcast];
	crnet_wait_set_notify(wait_set);
	[condition unlock];
}

- (void)URLSession:(NSURLSession *)session
       webSocketTask:(NSURLSessionWebSocketTask *)webSocketTask
    didCloseWithCode:(NSURLSessionWebSocketCloseCode)closeCode
              reason:(NSData *)reason {
	// Only recorded: messages that arrived ahead of the close frame are
	// still handed over, and the receive that follows them is what fails.
	[condition lock];
	peer_closed = YES;
	close_code  = (uint16_t)closeCode;
	[condition broadcast];
	[condition unlock];
}

- (void)URLSession:(NSURLSession *)session
                    task:(NSURLSessionTask *)task
    didCompleteWithError:(NSError *)error {
	[condition lock];
	if (open_state == 0) {
		open_state = 2;
		open_error = [error retain];
		if ([task.response isKindOfClass:[NSHTTPURLResponse class]])
			http_status = (uint32_t)((NSHTTPURLResponse *)task.response).statusCode;
	}
	[condition broadcast];
	crnet_wait_set_notify(wait_set);
	[condition unlock];
}

@end

struct crnet_websocket_t {
	cr_object_head       head;
	crnet_instance       instance;
	CrNetWebSocketState *state;
	// Made by connect, under the state's condition; nil until then.
	NSURLSession              *session;
	NSURLSessionWebSocketTask *task;

	// By CRNET_ERROR_SIDE; each is written only by its side's caller.
	crnet_error errors[CRNET_ERROR_SIDE_COUNT];

	// The copy of the subprotocol's answer (card S111), made by connect or
	// continue on the caller's thread before they return the opening's
	// success, which `protocol_ready` marks; only read after, with no lock
	// (crnet.h, crnet_websocket_get_protocol()).
	bool     protocol_ready;
	char    *protocol;
	uint32_t protocol_length;
	size_t   protocol_capacity;
};

crnet_instance crnet_websocket_instance(crnet_websocket socket) { return socket ? socket->instance : NULL; }

CR_RESULT crnet_websocket_create(
    crnet_instance instance,
    crnet_websocket *out_socket) {
	if (!out_socket)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_socket = NULL;
	if (!instance)
		return CR_RESULT_NET_INVALID_INSTANCE;
	if (CR_STALE(instance, "crnet_websocket_create", "instance"))
		return CR_RESULT_NET_INVALID_INSTANCE;

	struct crnet_websocket_t *socket = CR_NEW_ZEROED(&instance->head.allocator, struct crnet_websocket_t);
	if (!socket)
		return CR_RESULT_OUT_OF_MEMORY;
	socket->head.allocator = instance->head.allocator;
	CR_BIRTH_IN(socket, &instance->quarantine);
	socket->instance       = instance;
	socket->state          = [[CrNetWebSocketState alloc] init];
	if (!socket->state || !socket->state->condition) {
		[socket->state release];
		CR_DELETE(&instance->head.allocator, struct crnet_websocket_t, socket);
		return CR_RESULT_OUT_OF_MEMORY;
	}

	*out_socket = socket;
	return CR_SUCCESS;
}

void crnet_websocket_destroy(crnet_websocket socket) {
	if (!socket)
		return;
	if (CR_STALE(socket, "crnet_websocket_destroy", "socket"))
		return;
	// The state outlives the socket while a callback is on its way; it must
	// not outlive the socket's place in a wait set.
	[socket->state->condition lock];
	socket->state->wait_set = NULL;
	[socket->state->condition unlock];
	[socket->task cancel];
	[socket->session invalidateAndCancel];
	[socket->task release];
	[socket->session release];
	// The policy is read under the condition by the state's callbacks; none
	// reads it once the session is invalidated and the state let go of it.
	[socket->state->condition lock];
	struct crnet_address_policy *policy = socket->state->policy;
	socket->state->policy               = NULL;
	[socket->state->condition unlock];
	[socket->state release];
	CR_KILL(socket);
	const CR_ALLOCATOR allocator = socket->head.allocator;
	crnet_address_policy_free(&allocator, policy);
	if (socket->protocol)
		cr_free(&allocator, socket->protocol, socket->protocol_capacity, 1);
	cr_string_free(&allocator, socket->head.debug_name);
	CR_RETIRE(CR_QUARANTINE_OF(socket), &allocator, struct crnet_websocket_t, socket);
}

void crnet_websocket_get_error(
    crnet_websocket socket,
    CRNET_ERROR_SIDE side,
    crnet_error *out_error) {
	if (!socket) {
		crnet_error_get(NULL, out_error);
		return;
	}
	if (CR_STALE(socket, "crnet_websocket_get_error", "socket")) {
		crnet_error_get(NULL, out_error);
		return;
	}
	bool known = side == CRNET_ERROR_SIDE_RECEIVING || side == CRNET_ERROR_SIDE_SENDING;
	crnet_error_get(known ? &socket->errors[side] : NULL, out_error);
}

void crnet_websocket_abort(crnet_websocket socket) {
	if (!socket)
		return;
	if (CR_STALE(socket, "crnet_websocket_abort", "socket"))
		return;
	CrNetWebSocketState *state = socket->state;
	[state->condition lock];
	state->aborted = YES;
	// Cancelling fails whatever the task has outstanding - the opening
	// request, a receive, a send - and each of those wakes its waiter.
	[socket->task cancel];
	[state->condition broadcast];
	crnet_wait_set_notify(state->wait_set);
	[state->condition unlock];
}

/* Foundation's answer, joined already, as the one line crnet_header_join
 * takes: UTF-8 from -UTF8String, measured with strlen. */
static CR_RESULT crnet_apple_protocol_line(void *user, uint32_t index, char *out, size_t *io_length) {
	(void)index;
	const char *utf8 = (const char *)user;
	if (!out) {
		*io_length = strlen(utf8);
		return CR_SUCCESS;
	}
	memcpy(out, utf8, *io_length);
	return CR_SUCCESS;
}

/* Copies the answer into the socket at the opening's success, on the
 * caller's thread. -UTF8String's bytes are the system's, freed by the
 * pool around the call. */
static CR_RESULT crnet_apple_websocket_protocol(struct crnet_websocket_t *socket, NSString *answer) {
	if (!answer)
		return CR_SUCCESS; // none
	const char *utf8 = answer.UTF8String;
	if (!utf8)
		return CR_RESULT_OUT_OF_MEMORY; // Foundation couldn't make the bytes
	return crnet_header_join(&socket->head.allocator, 1, crnet_apple_protocol_line, (void *)utf8, &socket->protocol, &socket->protocol_length,
	                         &socket->protocol_capacity);
}

/* Waits until `limit` for the opening under way to have an outcome, and
 * returns what connect returns. Called with the condition held, which it
 * lets go. CR_RESULT_NET_TIMED_OUT leaves the opening going; an outcome is
 * returned once, and a failed one ends the task. */
static CR_RESULT crnet_apple_websocket_await_open(struct crnet_websocket_t *socket, NSDate *limit, uint32_t *out_http_status) {
	CrNetWebSocketState *state = socket->state;
	while (state->open_state == 0 && !state->aborted) {
		if (![state->condition waitUntilDate:limit])
			break;
	}
	BOOL          aborted    = state->aborted;
	int           open_state = state->open_state;
	uint32_t      status     = state->http_status;
	NSError      *error      = [[state->open_error retain] autorelease];
	BOOL          refused    = state->tls_refused;
	crnet_error reason     = state->tls_reason;
	// The policy's verdict on the opening (card S101): on a success, the
	// metrics judged in its place; on a failure, any transaction's refused
	// address. Either one fails the opening with status 0.
	CR_RESULT verdict = CR_SUCCESS;
	if (!aborted && open_state != 0 && state->redirect_refused)
		verdict = CR_RESULT_NET_UNSUPPORTED;
	else if (!aborted && open_state == 1)
		verdict = crnet_apple_judge(state->policy, &state->metrics, state->redirects, &state->record);
	else if (!aborted && open_state == 2 && crnet_apple_refused_hop(state->policy, &state->metrics, &state->record))
		verdict = CR_RESULT_NET_ADDRESS_REFUSED;
	if (CR_FAILED(verdict)) {
		open_state        = 2;
		state->open_state = 2; // spent: no send or receive takes it
	}
	// Taken under the condition, copied after it (card S111).
	NSString *answer = (!aborted && open_state == 1) ? [[state->protocol_answer retain] autorelease] : nil;
	if (!aborted && open_state != 0) {
		state->outcome_taken = YES;
		if (open_state != 1) {
			// Refused or failed: this socket is spent.
			state->finished = YES;
			[socket->task cancel];
		}
	}
	[state->condition unlock];

	if (aborted)
		return CR_RESULT_NET_ABORTED;
	if (open_state == 0)
		return CR_RESULT_NET_TIMED_OUT; // the opening goes on; status stays 0
	// Carrottus Net's own doings record nothing and leave the status 0.
	if (CR_FAILED(verdict))
		return verdict;
	if (out_http_status)
		*out_http_status = status;
	if (open_state == 1) {
		CR_RESULT copied = crnet_apple_websocket_protocol(socket, answer);
		if (CR_FAILED(copied)) {
			// The opening's last step failed: this socket is spent.
			[state->condition lock];
			state->open_state = 2;
			state->finished   = YES;
			[socket->task cancel];
			[state->condition broadcast];
			crnet_wait_set_notify(state->wait_set);
			[state->condition unlock];
			return copied;
		}
		socket->protocol_ready = true;
		return CR_SUCCESS;
	}
	crnet_error *record = &socket->errors[CRNET_ERROR_SIDE_RECEIVING];
	if (refused) {
		*record = reason;
		return CR_RESULT_NET_TLS_FAILED;
	}
	if (status != 0 && status != 101)
		return CR_RESULT_NET_WS_UPGRADE_REFUSED;
	return crnet_apple_record(record, crnet_apple_result(error, CR_RESULT_NET_CONNECT_FAILED), error);
}

CR_RESULT crnet_websocket_connect(
    crnet_websocket socket,
    const crnet_websocket_connect_desc *desc,
    uint32_t *out_http_status) {
	if (out_http_status)
		*out_http_status = 0;
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_connect", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crnet_address_policy_desc *policy_desc = NULL;
	const crnet_tls_floor_desc      *floor_desc  = NULL;
	const CR_RESULT                  base_sr     = crnet_desc_chain_find(&desc->base, CR_STRUCT_TYPE_NET_WEBSOCKET_CONNECT_DESC, &policy_desc, &floor_desc);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!desc->url || desc->max_message_size == 0 || (desc->header_count > 0 && !desc->headers))
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (!crnet_url_has_scheme(desc->url, "ws") && !crnet_url_has_scheme(desc->url, "wss"))
		return CR_RESULT_NET_INVALID_URL;

	@autoreleasepool {
		NSMutableURLRequest *request        = nil;
		CR_RESULT           request_result = crnet_apple_request(desc->url, desc->headers, desc->header_count, &request);
		if (CR_FAILED(request_result))
			return request_result;

		CrNetTLS *tls        = nil;
		CR_RESULT  tls_result = crnet_apple_tls_create(&desc->tls, &tls);
		if (CR_FAILED(tls_result))
			return tls_result;
		// The floor's value (card S107), right after the TLS desc's checks.
		if (crnet_tls_floor_check(floor_desc) != CR_SUCCESS) {
			[tls release];
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		}
		tls->floor = crnet_tls_floor_version(floor_desc);
		// The proxy is only needed for as long as it takes to put it in a
		// configuration, which is made here, ahead of the lock.
		struct crnet_proxy proxy;
		CR_RESULT           proxy_result = crnet_proxy_parse(&socket->head.allocator, &desc->proxy, &proxy);
		NSURLSessionConfiguration *configuration = CR_FAILED(proxy_result) ? nil : crnet_apple_configuration(&proxy, tls->floor);
		crnet_proxy_free(&socket->head.allocator, &proxy);
		if (!configuration) {
			[tls release];
			return CR_FAILED(proxy_result) ? proxy_result : CR_RESULT_DESC_INVALID_PARAMETERS;
		}
		// The policy's rules, its copy, and whether this stack checks by its
		// latest point (card S101).
		struct crnet_address_policy *policy        = NULL;
		const CR_RESULT              policy_result = crnet_address_policy_take(&socket->head.allocator, policy_desc, desc->proxy.mode,
		                                                                       crnet_websocket_backend_address_check(socket->instance), &policy);
		if (CR_FAILED(policy_result)) {
			[tls release];
			return policy_result;
		}

		CrNetWebSocketState *state = socket->state;
		[state->condition lock];
		if (state->aborted || state->connect_called) {
			const bool aborted = state->aborted;
			[state->condition unlock];
			[tls release];
			crnet_address_policy_free(&socket->head.allocator, policy);
			return aborted ? CR_RESULT_NET_ABORTED : CR_RESULT_NET_INVALID_WEBSOCKET;
		}
		// Begun whatever the limit, CRNET_NO_WAIT included (crnet.h, "Steps").
		state->connect_called   = YES;
		state->tls              = tls;    // the state's from here
		state->policy           = policy; // the socket's: freed by destroy
		state->follow_redirects = desc->follow_redirects ? YES : NO;

		// Made under the condition, so an abort lands either before this
		// (and was seen above) or on a task it can cancel.
		socket->session = [[NSURLSession sessionWithConfiguration:configuration delegate:state delegateQueue:nil] retain];
		socket->task    = [[socket->session webSocketTaskWithRequest:request] retain];
		if (!socket->session || !socket->task) {
			state->open_state    = 2;
			state->outcome_taken = YES;
			[state->condition unlock];
			return CR_RESULT_GENERAL_FAILURE;
		}
		socket->task.maximumMessageSize = desc->max_message_size > (uint64_t)NSIntegerMax ? NSIntegerMax : (NSInteger)desc->max_message_size;
		[socket->task resume];
		return crnet_apple_websocket_await_open(socket, crnet_apple_date_limit(desc->timeout_ms), out_http_status);
	}
}

CR_RESULT crnet_websocket_connect_continue(
    crnet_websocket socket,
    uint32_t timeout_ms,
    uint32_t *out_http_status) {
	if (out_http_status)
		*out_http_status = 0;
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_connect_continue", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;

	@autoreleasepool {
		CrNetWebSocketState *state = socket->state;
		[state->condition lock];
		if (state->aborted) {
			[state->condition unlock];
			return CR_RESULT_NET_ABORTED;
		}
		if (!state->connect_called || state->outcome_taken) {
			[state->condition unlock];
			return CR_RESULT_NET_INVALID_WEBSOCKET;
		}
		return crnet_apple_websocket_await_open(socket, crnet_apple_date_limit(timeout_ms), out_http_status);
	}
}

/* What a call on a socket that can't carry it returns, or CR_SUCCESS for
 * one that can. Called with the condition held. */
static CR_RESULT crnet_apple_websocket_usable(CrNetWebSocketState *state) {
	if (state->aborted)
		return CR_RESULT_NET_ABORTED;
	if (!state->outcome_taken || state->open_state != 1)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	return CR_SUCCESS;
}

/* What a sending call on a usable socket returns before anything else: the
 * failure of a message that failed on its way, put in the sending side's
 * record, or an ended connection's; CR_SUCCESS where it can go on. Called
 * with the condition held. */
static CR_RESULT crnet_apple_websocket_sending(struct crnet_websocket_t *socket) {
	CrNetWebSocketState *state = socket->state;
	if (state->send_failed) {
		socket->errors[CRNET_ERROR_SIDE_SENDING] = state->send_failure;
		return CR_RESULT_NET_SEND_FAILED;
	}
	if (state->finished)
		return CR_RESULT_NET_SEND_FAILED;
	return CR_SUCCESS;
}

/* Waits until `limit` for the message in flight to have gone, and says
 * where it has got to: CR_SUCCESS for none in flight. Called with the
 * condition held, which it keeps. */
static CR_RESULT crnet_apple_websocket_carry_on(struct crnet_websocket_t *socket, NSDate *limit) {
	CrNetWebSocketState *state = socket->state;
	while (state->send_in_flight && !state->aborted && !state->send_failed) {
		if (![state->condition waitUntilDate:limit])
			break;
	}
	if (state->aborted)
		return CR_RESULT_NET_ABORTED;
	if (state->send_failed)
		return crnet_apple_websocket_sending(socket);
	if (state->send_in_flight)
		return CR_RESULT_NET_TIMED_OUT;
	return crnet_apple_websocket_sending(socket);
}

CR_RESULT crnet_websocket_send(
    crnet_websocket socket,
    CRNET_WEBSOCKET_MESSAGE type,
    const void *data,
    uint64_t size,
    uint32_t timeout_ms) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_send", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if ((size > 0 && !data) || size > NSUIntegerMax)
		return CR_RESULT_NET_SEND_FAILED;

	@autoreleasepool {
		CrNetWebSocketState *state = socket->state;
		[state->condition lock];
		CR_RESULT result = crnet_apple_websocket_usable(state);
		if (!CR_FAILED(result))
			result = crnet_apple_websocket_sending(socket);
		[state->condition unlock];
		if (CR_FAILED(result))
			return result;
		// Refused before anything is taken, and before the message in
		// flight is waited for: it is no business of this one's.
		if (type == CRNET_WEBSOCKET_MESSAGE_TEXT && !crnet_utf8_valid((const uint8_t *)(size > 0 ? data : ""), (size_t)size))
			return CR_RESULT_NET_SEND_FAILED;

		// The message before first, out of this call's limit.
		[state->condition lock];
		result = crnet_apple_websocket_carry_on(socket, crnet_apple_date_limit(timeout_ms));
		[state->condition unlock];
		if (CR_FAILED(result))
			return result;

		// Nothing is in flight, and nothing else sends (one sending call
		// at a time), so the copy is made without the condition held.
		// NSURLSession's message keeps it with the system's allocator.
		NSURLSessionWebSocketMessage *message = nil;
		if (type == CRNET_WEBSOCKET_MESSAGE_TEXT) {
			NSString *text = [[[NSString alloc] initWithBytes:(size > 0 ? data : "") length:(NSUInteger)size encoding:NSUTF8StringEncoding] autorelease];
			if (text)
				message = [[[NSURLSessionWebSocketMessage alloc] initWithString:text] autorelease];
		} else {
			NSData *bytes = [NSData dataWithBytes:(size > 0 ? data : "") length:(NSUInteger)size];
			if (bytes)
				message = [[[NSURLSessionWebSocketMessage alloc] initWithData:bytes] autorelease];
		}
		if (!message)
			return CR_RESULT_OUT_OF_MEMORY;

		[state->condition lock];
		if (state->aborted) {
			[state->condition unlock];
			return CR_RESULT_NET_ABORTED;
		}
		state->send_in_flight = YES;
		[state->condition unlock];

		// The block keeps the state, not the socket: a completion after
		// destroy writes into memory that is still there and is let go
		// with the block. An abort cancels the task, which fails the
		// message with NSURLErrorCancelled; every call reports the abort
		// first.
		[socket->task sendMessage:message
		        completionHandler:^(NSError *error) {
			        [state->condition lock];
			        state->send_in_flight = NO;
			        if (error && !state->send_failed) {
				        state->send_failed = YES;
				        crnet_apple_record(&state->send_failure, CR_RESULT_NET_SEND_FAILED, error);
			        }
			        [state->condition broadcast];
			        crnet_wait_set_notify(state->wait_set);
			        [state->condition unlock];
		        }];
		return CR_SUCCESS;
	}
}

CR_RESULT crnet_websocket_flush(
    crnet_websocket socket,
    uint32_t timeout_ms) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_flush", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;

	@autoreleasepool {
		CrNetWebSocketState *state = socket->state;
		[state->condition lock];
		CR_RESULT result = crnet_apple_websocket_usable(state);
		if (!CR_FAILED(result))
			result = crnet_apple_websocket_carry_on(socket, crnet_apple_date_limit(timeout_ms));
		[state->condition unlock];
		return result;
	}
}

/* Whether a failed receive failed because the message was over the task's
 * maximumMessageSize. NSURLSession has no error of its own for that; what
 * it reports is the POSIX "message too long" from the layer under it, and
 * like any error from down there it may come wrapped in another, so the
 * errors underneath are looked at too. */
static BOOL crnet_apple_is_message_too_long(NSError *error) {
	// No real chain is this deep; the bound is against one that loops.
	for (int depth = 0; error && depth < 8; ++depth) {
		if ([error.domain isEqualToString:NSPOSIXErrorDomain] && error.code == EMSGSIZE)
			return YES;
		id underneath = error.userInfo[NSUnderlyingErrorKey];
		error         = [underneath isKindOfClass:[NSError class]] ? (NSError *)underneath : nil;
	}
	return NO;
}

/* Asks the task for its next message. Called with the condition held; the
 * answer comes later on the session's queue. NSURLSession hands over whole
 * messages only, so one answer is one message. */
static void crnet_apple_websocket_start_receive(struct crnet_websocket_t *socket) {
	CrNetWebSocketState *state = socket->state;
	state->receive_pending       = YES;
	[socket->task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage *received, NSError *error) {
		[state->condition lock];
		state->receive_pending = NO;
		// After this side's close nothing more is handed over, a message
		// that was already on its way included.
		if (error || !received || state->close_requested) {
			state->finished = YES;
			state->too_big  = crnet_apple_is_message_too_long(error);
			// Kept whatever the ending turns out to be called; recv sets
			// the result it reports.
			crnet_apple_record(&state->receive_error, CR_RESULT_NET_RECV_FAILED, error);
		} else {
			if (received.type == NSURLSessionWebSocketMessageTypeString) {
				state->message      = [[received.string dataUsingEncoding:NSUTF8StringEncoding] retain];
				state->message_type = CRNET_WEBSOCKET_MESSAGE_TEXT;
			} else {
				state->message      = [received.data retain];
				state->message_type = CRNET_WEBSOCKET_MESSAGE_BINARY;
			}
			state->message_offset = 0;
			state->has_message    = YES;
		}
		[state->condition broadcast];
		crnet_wait_set_notify(state->wait_set);
		[state->condition unlock];
	}];
}

// For a wait set (see the end of crnetshared.h). NSURLSession reports
// through callbacks, so there is no socket to poll: the socket keeps its
// set, tells it above whenever a receive has an answer, and is asked here.

CR_RESULT crnet_websocket_get_peer_address(
    crnet_websocket socket,
    crnet_address *out_address) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_get_peer_address", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!out_address)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	[socket->state->condition lock];
	struct crnet_peer_record record = socket->state->record;
	[socket->state->condition unlock];
	return crnet_peer_record_get_address(&record, out_address);
}

CR_RESULT crnet_websocket_get_address_refusal(
    crnet_websocket socket,
    crnet_address_refusal *out_refusal) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_get_address_refusal", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!out_refusal)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	const CR_RESULT base_sr = cr_struct_out_check(&out_refusal->base, CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	[socket->state->condition lock];
	struct crnet_peer_record record = socket->state->record;
	[socket->state->condition unlock];
	return crnet_peer_record_get_refusal(&record, out_refusal);
}

CR_RESULT crnet_websocket_wait_attach(crnet_websocket socket, struct crnet_wait_set_t *set) {
	CrNetWebSocketState *state = socket->state;
	[state->condition lock];
	CR_RESULT result = CR_SUCCESS;
	// Connected or connecting; never connected, failed or aborted is
	// refused.
	if (state->aborted || !state->connect_called || (state->outcome_taken && state->open_state != 1))
		result = CR_RESULT_NET_INVALID_WEBSOCKET;
	else if (state->wait_set)
		result = CR_RESULT_NET_ALREADY_IN_WAIT_SET;
	else
		state->wait_set = set;
	[state->condition unlock];
	return result;
}

void crnet_websocket_wait_detach(crnet_websocket socket) {
	CrNetWebSocketState *state = socket->state;
	// Every notification is made with the condition held, so none is under
	// way once this has it.
	[state->condition lock];
	state->wait_set = NULL;
	[state->condition unlock];
}

uint32_t crnet_websocket_wait_prepare(crnet_websocket socket, uint32_t wait_for, struct crnet_wait_poll *poll) {
	(void)poll;
	CrNetWebSocketState *state = socket->state;
	[state->condition lock];
	uint32_t ready = 0;
	if (state->aborted) {
		ready = wait_for;
	} else if (!state->outcome_taken) {
		// Opening: named once it has an outcome, for whatever was asked.
		if (state->open_state != 0)
			ready = wait_for;
	} else {
		if (wait_for & CRNET_WAIT_FOR_INCOMING) {
			if (state->has_message || state->finished)
				ready |= CRNET_WAIT_FOR_INCOMING;
			// NSURLSession only says a message has arrived to a receive
			// that was asked for; without one the set would never hear of
			// it. A receive left waiting is the one that will answer.
			else if (!state->receive_pending && state->open_state == 1)
				crnet_apple_websocket_start_receive(socket);
		}
		if ((wait_for & CRNET_WAIT_FOR_ROOM) && (!state->send_in_flight || state->send_failed || state->finished))
			ready |= CRNET_WAIT_FOR_ROOM;
	}
	[state->condition unlock];
	return ready;
}

CR_RESULT crnet_websocket_recv(
    crnet_websocket socket,
    void *data,
    uint64_t size,
    uint32_t timeout_ms,
    uint64_t *out_received,
    CRNET_WEBSOCKET_MESSAGE *out_type,
    bool *out_message_complete) {
	if (!out_received || !out_type || !out_message_complete)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_received         = 0;
	*out_type             = CRNET_WEBSOCKET_MESSAGE_BINARY;
	*out_message_complete = false;
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_recv", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!data || size == 0)
		return CR_RESULT_ZERO_SIZE;

	@autoreleasepool {
		CrNetWebSocketState *state = socket->state;
		NSDate                *limit = crnet_apple_date_limit(timeout_ms);

		[state->condition lock];
		CR_RESULT result = crnet_apple_websocket_usable(state);
		if (CR_FAILED(result)) {
			[state->condition unlock];
			return result;
		}

		// A receive left waiting by a call that timed out is still the one
		// that will answer; a second would take the message after it.
		if (!state->has_message && !state->finished && !state->receive_pending)
			crnet_apple_websocket_start_receive(socket);
		// With CRNET_NO_WAIT the limit has already passed and this only
		// looks at what is there.
		while (!state->has_message && !state->finished && !state->aborted) {
			if (![state->condition waitUntilDate:limit])
				break;
		}

		if (state->aborted) {
			result = CR_RESULT_NET_ABORTED;
		} else if (state->has_message) {
			NSUInteger length = state->message.length;
			NSUInteger left   = length - state->message_offset;
			NSUInteger count  = size < (uint64_t)left ? (NSUInteger)size : left;
			if (count > 0)
				memcpy(data, (const uint8_t *)state->message.bytes + state->message_offset, count);
			state->message_offset += count;
			*out_received          = count;
			*out_type              = state->message_type;
			if (state->message_offset == length) {
				*out_message_complete = true;
				[state->message release];
				state->message     = nil;
				state->has_message = NO;
			}
		} else if (!state->finished) {
			result = CR_RESULT_NET_TIMED_OUT;
		} else if (state->close_requested) {
			// This side's close, whatever the task's last receive then
			// failed with.
			result = CR_RESULT_NET_WS_CLOSED;
		} else if (state->too_big || (!state->peer_closed && socket->task.closeCode == NSURLSessionWebSocketCloseCodeMessageTooBig)) {
			// Two signs of a message over the limit, either of which will
			// do: the receive's own error, and the task having closed the
			// connection with "message too big" (1009) of its own accord.
			// The same code in a close the peer sent means this side's
			// message was too big for it, which is an ordinary close and
			// falls through to the next case.
			result = CR_RESULT_NET_WS_MESSAGE_TOO_BIG;
		} else if (state->peer_closed || state->close_requested || socket->task.closeCode != NSURLSessionWebSocketCloseCodeInvalid) {
			result = CR_RESULT_NET_WS_CLOSED;
		} else {
			result = CR_RESULT_NET_RECV_FAILED;
		}
		// What NSURLSession reported is kept for both: for a message too
		// big it is the evidence the verdict rests on.
		if ((result == CR_RESULT_NET_RECV_FAILED || result == CR_RESULT_NET_WS_MESSAGE_TOO_BIG) && state->receive_error.source != CR_PLATFORM_ERROR_SOURCE_NONE) {
			socket->errors[CRNET_ERROR_SIDE_RECEIVING]        = state->receive_error;
			socket->errors[CRNET_ERROR_SIDE_RECEIVING].result = result;
		}
		[state->condition unlock];

		return result;
	}
}

CR_RESULT crnet_websocket_close(
    crnet_websocket socket,
    uint16_t code,
    const char *reason) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_close", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	size_t reason_length = reason ? strlen(reason) : 0;
	if (reason_length > 123)
		return CR_RESULT_NET_SEND_FAILED;

	@autoreleasepool {
		CrNetWebSocketState *state = socket->state;
		[state->condition lock];
		CR_RESULT usable = crnet_apple_websocket_usable(state);
		// A message that failed, or an ended connection: no connection to
		// send a frame on.
		if (!CR_FAILED(usable))
			usable = crnet_apple_websocket_sending(socket);
		// A close frame goes after the message in flight, never into it, and
		// close takes no limit to wait for it with (crnet.h).
		if (!CR_FAILED(usable) && state->send_in_flight)
			usable = CR_RESULT_NET_TIMED_OUT;
		if (!CR_FAILED(usable)) {
			// The end of the connection for this side, whatever the task
			// still reports afterwards: a message that arrived and wasn't
			// received yet is dropped, and a receive that is waiting is
			// woken to find the socket closed.
			state->close_requested = YES;
			state->finished        = YES;
			[state->message release];
			state->message     = nil;
			state->has_message = NO;
			[state->condition broadcast];
			crnet_wait_set_notify(state->wait_set);
		}
		[state->condition unlock];
		if (CR_FAILED(usable))
			return usable;

		// Queues the close frame and returns; nothing here waits. It is
		// also the end of the task's receiving, which is what every stack's
		// close here is made to match.
		[socket->task cancelWithCloseCode:(NSURLSessionWebSocketCloseCode)code
		                           reason:(reason_length > 0 ? [NSData dataWithBytes:reason length:reason_length] : nil)];
	}
	return CR_SUCCESS;
}

uint16_t crnet_websocket_get_close_code(crnet_websocket socket) {
	if (!socket)
		return 0;
	if (CR_STALE(socket, "crnet_websocket_get_close_code", "socket"))
		return 0;
	CrNetWebSocketState *state = socket->state;
	[state->condition lock];
	// Only a close the peer made has a code to report. (The task's own
	// closeCode also holds the code this side sent, which is not one.)
	uint16_t code = 0;
	if (state->close_requested)
		code = 0;
	else if (state->peer_closed)
		code = state->close_code;
	else if (socket->task.closeCode != NSURLSessionWebSocketCloseCodeInvalid)
		code = (uint16_t)socket->task.closeCode;
	[state->condition unlock];
	return code;
}

CR_RESULT crnet_websocket_get_protocol(
    crnet_websocket socket,
    char *out_protocol,
    uint32_t protocol_size,
    uint32_t *out_length) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_get_protocol", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if ((!out_protocol && protocol_size > 0) || !out_length)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_length = 0;
	crnet_string_out(NULL, 0, out_protocol, protocol_size);
	// No CR_RESULT_NET_UNSUPPORTED here: Foundation always has the
	// response's headers. No lock: only what the opening wrote before its
	// success.
	if (!socket->protocol_ready)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	*out_length = socket->protocol_length;
	crnet_string_out(socket->protocol, socket->protocol_length, out_protocol, protocol_size);
	return CR_SUCCESS;
}

#endif // CRNET_EXT_WEBSOCKET

#endif // CARROTTUS_PLATFORM_APPLE
