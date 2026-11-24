/* SPDX-License-Identifier: MIT
 * Private peer server interface. Never installed in the SDK. */
#ifndef CIUKI_NETSHARE_H
#define CIUKI_NETSHARE_H
#include <stddef.h>
#include <stdint.h>
#define NS_SHARES 16
#define NS_HANDLES 32
#define NS_TREES 8
#define NS_SEARCHES 8
#define NS_PEERS 64
#define NS_LOCKS 64
#define NS_PACKET 16384
#define NS_PATH 512
#define NS_CONFIG "/system/settings/sharing.cfg"
#ifndef NS_CACHE
#define NS_CACHE "/system/settings/browse.cache"
#endif
enum { NS_READ, NS_FULL, NS_PASSWORD };
enum { NS_DISK, NS_PRINTER };
enum { NS_META_CREATED=1,NS_META_ACCESSED=2,NS_META_MODIFIED=4,NS_META_ATTRIBUTES=8 };
struct ns_metadata { int64_t created,accessed,modified; uint32_t attributes; };
struct ns_share {
    char name[13];
    char path[NS_PATH];
    char comment[43];
    uint8_t present, type, access, printer;
    uint8_t read_set, full_set;
    uint8_t read_hash[16], full_hash[16];
};
struct ns_config {
    uint32_t magic, version, generation;
    uint32_t owner;
    uint32_t wins[2];
    uint8_t files, printers, browse;
    char computer[16], workgroup[16], comment[43];
    struct ns_share shares[NS_SHARES];
};
struct ns_tree { uint16_t id; uint8_t share, write; };
struct ns_handle {
    uint16_t id, tree;
    int fd;
    /* Granted specific rights and printer identity are independent.
     * Never serialize runtime handles. Pending disposition is mirrored on
     * every open of the canonical link; delete_on_close is per-open. */
    uint32_t access, sharing;
    /* Suppress automatic updates by this open; never cache timestamps here,
     * since another open may explicitly update the same file. */
    uint8_t directory, print, printer, delete_pending, delete_on_close, suppress;
    char path[NS_PATH];
    char title[96];
};
struct ns_search { uint16_t id, tree, level, flags; void *dir; char path[NS_PATH], pattern[256], pending[256]; };
struct ns_lock { uint64_t offset, length; uint32_t pid; uint16_t fid; uint8_t shared, used; };
struct ns_transaction {
    uint8_t *packet, *seen;
    size_t prefix, pn, dn, got;
    uint16_t uid, tid, mid;
    uint32_t pid;
    unsigned cmd;
};
struct ns_session {
    uint8_t negotiated, logged, unicode, challenge[8];
    uint16_t uid, serial;
    uint64_t lock_deadline;
    struct ns_tree trees[NS_TREES];
    struct ns_handle handles[NS_HANDLES];
    struct ns_search searches[NS_SEARCHES];
    struct ns_lock locks[NS_LOCKS];
    struct ns_transaction transaction;
    uint8_t scratch[NS_PACKET];
    struct ns_session **peers;
    unsigned peer_count;
};
struct ns_peer { char name[16], comment[43]; uint32_t address, types, reserved; char group[16]; uint64_t expires; };
struct ns_browser { struct ns_peer peers[NS_PEERS]; struct ns_peer groups[NS_PEERS]; char selected[16]; };
struct ns_election { uint64_t started,next; uint32_t criteria; unsigned rounds; int master; };
/* fx-netshare-io: the browse list lives in the daemon's memory, as the
 * Windows 98 browser keeps it (MS-BRWS); the cache file is only a published
 * view for the Sharing window. A published entry carries NS_HELD instead of
 * its in-memory expiry: the daemon owns expiry and republishes when an entry
 * is removed, so a re-announcement (expiry refresh only) changes nothing on
 * disk. The view is written only when it differs from the last one written,
 * at most once per NS_PUBLISH_DELAY_MS coalescing window (one 2 s refresh
 * period, so removals found by consecutive refreshes share a write), and
 * never fsynced (runtime state, rebuilt from announcements after a restart). */
#define NS_HELD UINT64_MAX
#define NS_PUBLISH_DELAY_MS 2000u
#define NS_PUBLISH_RETRY_MS 30000u
struct ns_publish { struct ns_browser shown, view; uint64_t due; unsigned valid, pending, writes; };
void ns_browser_view(const struct ns_browser *, struct ns_browser *);
void ns_publish_init(struct ns_publish *, const struct ns_browser *);
void ns_publish_mark(struct ns_publish *, uint64_t);
const struct ns_browser *ns_publish_due(struct ns_publish *, const struct ns_browser *, uint64_t);
void ns_publish_done(struct ns_publish *, int, uint64_t);
_Static_assert(sizeof(struct ns_share)==606,"private share storage layout");
_Static_assert(sizeof(struct ns_config)==9800,"private sharing storage layout");
_Static_assert(offsetof(struct ns_config,owner)==12,"private password-list owner offset");
_Static_assert(offsetof(struct ns_config,wins)==16,"private WINS offset");
_Static_assert(sizeof(struct ns_peer)==96,"private browser storage layout");
_Static_assert(offsetof(struct ns_peer,expires)==88,"private browser expiry offset");
void ns_defaults(struct ns_config *);
int ns_config_valid(const struct ns_config *);
int ns_load(const char *, struct ns_config *);
int ns_save(const char *, struct ns_config *);
int ns_secrets(const struct ns_config *, struct ns_config *, int);
void ns_wipe(void *,size_t);
void ns_secrets_prune(const struct ns_config *);
int ns_name_valid(const char *, size_t);
int ns_equal(const char *, const char *);
int ns_share_find(const struct ns_config *, const char *);
int ns_resolve(const struct ns_share *, const char *, char [NS_PATH], int);
int ns_metadata_get(const char *,struct ns_metadata *);
int ns_metadata_set(const char *,unsigned,const struct ns_metadata *);
int ns_lm_hash(const char *, uint8_t [16]);
void ns_lm_response(const uint8_t [16], const uint8_t [8], uint8_t [24]);
int ns_password(const uint8_t [16], const uint8_t [8], const uint8_t *, size_t);
int ns_lock_conflict(const struct ns_session *,const struct ns_handle *,uint64_t,uint64_t,int);
uint32_t ns_lock_apply(struct ns_session *,const struct ns_handle *,const struct ns_lock *,unsigned,unsigned);
void ns_locks_close(struct ns_session *,uint16_t);
void ns_session_init(struct ns_session *, const uint8_t [8]);
void ns_session_close(struct ns_session *);
/* SMB bytes only (transport framing is owned by daemon.c). Returns length,
 * or -1 for an invalid transport packet; protocol errors are SMB replies. */
int ns_dispatch(const struct ns_config *, struct ns_browser *, struct ns_session *,
                const uint8_t *, size_t, uint8_t *, size_t);
size_t ns_nb_name(uint8_t [34], const char *, unsigned);
int ns_nb_decode(const uint8_t *, size_t, char [17]);
/* RFC 1002 4.3 session answer for a decoded called name (16 bytes, suffix
 * last). The server's <20> name or *SMBSERVER: positive (4 bytes, *good).
 * Any other name: SESSION RETARGET (4.3.5) to the kernel NetBIOS engine's
 * port on the accepting address, where NCB programs listen (10 bytes); a
 * negative 0x82 answer (5 bytes) when no address is known. */
/* = CIUKI_NETBIOS_RETARGET_PORT (abi.h), the engine's session listener. */
#define NS_RETARGET_PORT 7139u
size_t ns_session_reply(const struct ns_config *, const char called[16], uint32_t local, uint8_t out[10], int *good);
size_t ns_nb_register(const struct ns_config *, uint32_t, unsigned, uint16_t, uint8_t [80]);
int ns_nb_reply(const struct ns_config *, uint32_t, int, const uint8_t *, size_t, uint8_t *, size_t);
int ns_announcement(struct ns_browser *, const struct ns_config *, const uint8_t *, size_t, uint32_t, uint64_t);
size_t ns_announce(const struct ns_config *, uint32_t, uint16_t, uint8_t *, size_t, int);
/* Returns the number of entries removed. */
int ns_browser_expire(struct ns_browser *, uint64_t);
int ns_browser_data(const struct ns_config *,const uint8_t *,size_t,uint32_t,const uint8_t **,size_t *,char [17]);
size_t ns_browser_emit(const struct ns_config *,uint32_t,uint16_t,const char *,unsigned,const uint8_t *,size_t,uint8_t *,size_t,int);
/* fx-gap61 round 3 NW-6/NW-12: the domain master browser, <domain>[0x1B] (MS-BRWS 2.1.1.1, KB Q150800; found
 * through WINS or an LMHOSTS "domain         \0x1b" #PRE entry, the Browser half of #DOM). Windows 98 uses it
 * (1) as a segment master browser, which sends MasterAnnouncement to the PDC and merges the domain-wide list
 * (MS-BRWS 3.3.6, 12-minute timers) and (2) to browse a domain no local master announces (MS-BRWS 3.1.6). */
enum { NS_DMB_NONE, NS_DMB_SEGMENT, NS_DMB_REMOTE };
#define NS_DMB_PERIOD 720000u           /* MasterAnnouncement and NetServerEnum2 timers: 12 minutes */
#define NS_DMB_RETRY 30000u             /* remote browse: GetBackupListRequest again after 30 s */
/* Which domain to ask, from the selected Network Neighborhood group: NS_DMB_REMOTE when it is not this
 * workgroup and no local master announced it with an address; NS_DMB_SEGMENT for this workgroup while this
 * computer is its local master; else NS_DMB_NONE. group receives the domain name. */
int ns_dmb_target(const struct ns_browser *,const struct ns_config *,const char *selected,int local_master,char group[16]);
/* GetBackupListRequest (MS-BRWS 2.2.4): opcode 9, RequestedCount, Token; directed (unique) datagram to group[0x1B]. */
size_t ns_backup_request(const struct ns_config *,uint32_t address,uint16_t id,const char *group,uint32_t token,uint8_t *out,size_t cap);
/* GetBackupListResponse (MS-BRWS 2.2.5): 1 and the server to ask in chosen when the frame is well formed and carries
 * token: the responder itself when listed (the domain master browser holds the domain-wide list), else the first
 * listed name; 0 otherwise. */
int ns_backup_response(const uint8_t *payload,size_t bytes,uint32_t token,const char *source,char chosen[16]);
/* MasterAnnouncement (MS-BRWS 2.2.8): opcode 0x0D and this computer's name, to <PDCName>[0x00]. */
size_t ns_master_announcement(const struct ns_config *,uint32_t address,uint16_t id,const char *pdc,uint8_t *out,size_t cap);
void ns_election_init(struct ns_election *,uint64_t);
int ns_election_receive(struct ns_election *,const struct ns_config *,const uint8_t *,size_t,uint64_t);
size_t ns_election_tick(struct ns_election *,const struct ns_config *,uint64_t,uint8_t [80]);
struct ns_registration {
    uint32_t address, broadcast, destination;
    uint64_t next;
    uint16_t id;
    uint8_t suffix, attempts, server, registered, conflict, multihomed;
    /* fx-peerqual: the name is held by a WINS server (a unicast answer
     * accepted it); otherwise a later period registers it there again. */
    uint8_t wins;
};
void ns_registration_init(struct ns_registration *,uint32_t,uint32_t,unsigned,uint64_t);
size_t ns_registration_tick(struct ns_registration *,const struct ns_config *,uint64_t,uint16_t,uint8_t [80]);
int ns_registration_reply(struct ns_registration *,const struct ns_config *,const uint8_t *,size_t,uint32_t,uint64_t);
size_t ns_registration_release(const struct ns_registration *,const struct ns_config *,uint16_t,uint8_t [80]);
const char *ns_cache_path(void);
int ns_rap_print(const struct ns_config *,const struct ns_session *,unsigned,const char *,const char *,const uint8_t *,size_t,const uint8_t *,size_t,uint8_t *,size_t,uint8_t [8],size_t *,size_t *);
int ns_daemon(const char *);
#endif
