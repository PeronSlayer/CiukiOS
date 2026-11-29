/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-pointprint continuation 22: the first slice of NetWare Directory Services (NDS) for the print provider: finding out that a server is a directory server and which tree
 * it belongs to (NCP 104 subfunction 1), the NDS fragment transport (subfunction 2) and the "resolve name" verb that turns a distinguished name into the entry ID the
 * server keeps. The message layouts are ncpfs 2.2.6 (GPL-2.0-or-later; owner decision 2026-10-22, all licences allowed): lib/ndslib.c NWIsDSServer, lib/ncplib.c
 * ncp_send_nds_frag, lib/nwnet.c __NWDSResolvePrep/NWDSMapNameToID, lib/nwnet_i.h DS_RESOLVE_*, include/ncp/nwnet.h.in DSV_RESOLVE_NAME; see
 * docs/design/printing-point-and-print.md, "Continuation 22". Not here: the RSA authentication of an NDS login (nds_login_auth), reading attributes (the queue's host
 * server and volume), and the Windows 98 Service for NDS configuration UI; until they exist a NetWare 4.x server is used through its bindery emulation, as Microsoft Client
 * for NetWare Networks does. */
#ifndef CIUKI_LIBPRINT_NDS_H
#define CIUKI_LIBPRINT_NDS_H
#include "pointprint_ncp_ipx.h"
#include <stddef.h>
#include <stdint.h>

#define PP_NDS_FUNCTION 104u              /* NCP function 0x68: the NDS verbs */
#define PP_NDS_PING 1u
#define PP_NDS_FRAGMENT 2u
#define PP_NDS_VERB_RESOLVE_NAME 1u
#define PP_NDS_TREE_MAX 32u               /* MAX_TREE_NAME_CHARS */
#define PP_NDS_NAME_MAX 256u              /* MAX_DN_CHARS: a distinguished name, with its NUL */
#define PP_NDS_FRAGMENT_PACKET 514u       /* the data a request packet carries (ncpfs maxdatasize) */
#define PP_NDS_RESOLVE_ENTRY_ID 0x0001u
#define PP_NDS_RESOLVE_CREATE_ID 0x0010u
#define PP_NDS_REPLY_LOCAL_ENTRY 1u
#define PP_NDS_REPLY_REMOTE_ENTRY 2u
#define PP_NDS_REPLY_ALIAS 3u
#define PP_NDS_REPLY_REFERRAL 4u
#define PP_NDS_REPLY_REFERRAL_AND_ENTRY 6u
#define PP_NDS_TRANSPORT_IPX 0u           /* NT_IPX */
#define PP_NDS_ERR_NO_SUCH_ENTRY (-601)
#define PP_NDS_ERR_NO_ACCESS (-672)
#define PP_NDS_ERR_FAILED_AUTHENTICATION (-669)

/* A name as the user types it. `context` is the current name context (NameContext of [NWRedir4] in Windows 98 Service for NDS; empty: the tree root). Novell's naming
 * rules: a name with a leading period is complete; any other is relative and the context follows it; each trailing period removes one object from the left of the
 * context ("Queue.Dept." in the context ".OU=Sales.O=Acme" is ".Queue.O=Acme"). The result is a complete name without the leading period, typed or typeless as given.
 * 0 or -EINVAL (empty, over PP_NDS_NAME_MAX, characters outside printable ASCII, empty components, more trailing periods than the context has objects). */
int pp_nds_name_complete(const char *context, const char *name, char out[PP_NDS_NAME_MAX]);   /* pointprint_nds_name.c */
/* 1 when the first n characters of s are printable ASCII (32..126), as NDS names are here. */
int pp_nds_name_printable(const char *s, size_t n);
/* The ping body (after the function code) and its reply: 0 and the tree name, or -ENOENT when the reply is not a directory server's (ncpfs NWIsDSServer's rules). */
int pp_nds_ping_body(uint8_t out[4]);
int pp_nds_parse_ping(const uint8_t *reply, size_t n, char tree[PP_NDS_TREE_MAX + 1]);
/* The resolve-name message (version 0, flags, confidence 0, the name as a counted UTF-16LE string padded to four bytes, the transport list twice) and its reply. */
int pp_nds_resolve_message(uint8_t *out, size_t cap, const char *complete_name, uint32_t flags);
struct pp_nds_entry { uint32_t kind; uint32_t id; };
int pp_nds_parse_resolve(const uint8_t *reply, size_t n, struct pp_nds_entry *out);   /* 0, -EPROTO; kind is PP_NDS_REPLY_*; id is valid for LOCAL/REMOTE (big-endian on the wire) */
/* Round c26 (lead decision 3): following what a directory server answers when the entry is not (only) its own, as Windows 98's NDS client follows referrals. The reply layouts and the rules are
 * ncpfs 2.2.6-9 lib/nwnet.c NWDSResolveName99 / __NWDSResolveName2 / NWDSFindConnection2 (GPL-2.0-or-later):
 *   LOCAL_ENTRY (1)  the entry ID, valid on the server that answered;
 *   REMOTE_ENTRY (2) the entry ID (big-endian), a reserved word, then the addresses (a count, then per address a transport type, a length and the data padded to four bytes) of the server
 *                    on which the ID is valid;
 *   ALIAS (3)        the counted UTF-16 name of the object the alias stands for: resolve that name instead (ncpfs allows 64 levels: ERR_ALIAS_OF_AN_ALIAS after that);
 *   REFERRAL (4)     a depth, a server count, then per server a count of addresses (as above): the servers to ask, in order, until one answers;
 *   REFERRAL_AND_ENTRY (6) a reserved word, an entry ID and, when the ID is 0xffffffff, a server count and the servers as REFERRAL (without the depth) - the ID is the answer otherwise.
 * Only IPX addresses (transport 0, 12 bytes: network, node, socket big-endian) are used: the client speaks IPX to NetWare servers here. */
#define PP_NDS_REFERRAL_SERVERS 8u         /* candidates kept per reply (the IPX address of each server entry, in order) */
#define PP_NDS_REFERRAL_MAX_LISTED 1024u   /* ncpfs: more servers than this in a reply are not read */
#define PP_NDS_ALIAS_LIMIT 64u
#define PP_NDS_REFERRAL_HOPS 8u            /* servers followed for one name (the lane's bound; ncpfs has none beyond the alias limit) */
struct pp_nds_resolved {
    uint32_t kind;                         /* PP_NDS_REPLY_* */
    uint32_t id;                           /* the entry ID, when have_id or remote */
    unsigned have_id;                      /* id is an entry of the server that answered (LOCAL, or REFERRAL_AND_ENTRY with an ID) */
    unsigned remote;                       /* REMOTE_ENTRY: id is valid on `server[0..servers)`, which hold the entry (any one of them) */
    unsigned servers;                      /* candidate servers: REMOTE (the addresses of that one server), REFERRAL (one per server entry, at most PP_NDS_REFERRAL_SERVERS) */
    struct pp_ipx_addr server[PP_NDS_REFERRAL_SERVERS];
    char alias[PP_NDS_NAME_MAX];           /* ALIAS: the complete name of the aliased object (ASCII) */
};
/* 0, or -EPROTO for a reply that is cut short, counts what it cannot hold, an odd or unterminated alias name or one that is not printable ASCII. `out` is cleared first. */
int pp_nds_parse_resolve_full(const uint8_t *reply, size_t n, struct pp_nds_resolved *out);
/* The resolve verb and the full parse (the caller follows the answer). */
int pp_nds_resolve_full(struct pp_ncpc *, const char *complete_name, struct pp_nds_resolved *out, int32_t *nds_code);
/* NDS error code to errno (601 no such entry: ENOENT; 672 no access and 669 failed authentication: EACCES; others EIO). */
int pp_nds_errno(int32_t nds_code);
/* On a connection: ping, and one NDS verb through the fragment transport (the request is cut into packets of PP_NDS_FRAGMENT_PACKET, the reply reassembled up to
 * reply_cap). *nds_code gets the directory's own result. 0, a negative errno of the transport, or pp_nds_errno() of a non-zero directory result. */
int pp_nds_ping(struct pp_ncpc *, char tree[PP_NDS_TREE_MAX + 1]);
int pp_nds_request(struct pp_ncpc *, uint32_t verb, const void *message, size_t n, uint8_t *reply, size_t reply_cap, size_t *reply_len, int32_t *nds_code);
/* Resolve a complete name on a connection to a directory server. */
int pp_nds_resolve(struct pp_ncpc *, const char *complete_name, struct pp_nds_entry *out, int32_t *nds_code);
#endif
