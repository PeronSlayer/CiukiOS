/* Session network filesystem router. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETWORK_PROVIDER_H
#define CIUKI_NETWORK_PROVIDER_H
#include "fs_port.h"
#define NP_PATH 1040u
#define NP_PROVIDERS 4u
#define NP_CONNECTIONS 26u
#define NP_HANDLES 128u
#define NP_REMEMBER 1u
#define NP_RESTORE 2u
/* fx-bc-nw6: the values of CIUKI_NETWORK_LOGON_CLIENT and _DOMAIN (abi.h). */
#define NP_LOGON_CLIENT 1u
#define NP_LOGON_DOMAIN 1u
#define NP_LOGONS 16u
#define NP_FORCE 4u
/* A device-less printer connection (Windows 98 RESOURCETYPE_PRINT): its
 * tree uses the printer service and its root is one print-file object.
 * Same value as the public CIUKI_NETWORK_PRINT flag. */
#define NP_PRINT 8u
/* fx-bc-nw3: after a successful connection, keep its password in the
 * user's password list (Windows 98 "Save this password in your password
 * list"). Same value as CIUKI_NETWORK_SAVE_PASSWORD. */
#define NP_SAVE_PASSWORD 16u
/* Windows 9x password cache (MPR WNetCachePassword family; the .PWL file):
 * entries keyed by resource name and type byte. The redirector keeps share
 * passwords under NP_CACHE_NETWORK with the account. Loaded when the
 * session is restored at logon, wiped from memory at logoff. */
#define NP_CACHE 32u
#define NP_CACHE_NETWORK 6u
#define NP_CACHE_ANY 256u
/* fx-pointprint c22: modifier bit of the type given to np_cache_set (the devctl flag CIUKI_NETWORK_CACHE_SESSION sets it). The entry
 * lives in this logon session only: it is never written to the stored list and dies at logoff, like a Windows 98 connection whose password was not saved. */
#define NP_CACHE_SESSION_ONLY 0x200u
struct np_cached {
    uint32_t uid, session;
    unsigned type;
    char resource[260], user[128], domain[128], password[128];
};
#define NP_OPEN_SHARE_VALID 0x10000000u
#define NP_OPEN_SHARE_SHIFT 24u
#define NP_OPEN_DELETE_ON_CLOSE 0x20000000u
/* Private native calldown only, never accepted as a public open(2) flag. */
#define NP_OPEN_SOURCE 0x40000000u
struct np_snapshot { uint64_t bytes, last_write; uint32_t attributes; };
struct np_identity { uint32_t uid, session; };
struct np_mapping {
    unsigned letter, flags;
    unsigned dos_data;
    char target[NP_PATH], user[128], domain[128];
};
/* Times are UTC seconds since 1970 (0 unknown). fx-bc-nw4: creation and
 * last-access times, creation milliseconds, and for metadata changes (op 4,
 * np_handle_metadata) the NP_SET_* fields to change; set 0 keeps the older
 * meaning "attributes and write time". */
struct np_info { uint64_t size, allocated; int64_t modified; uint32_t attributes; char alias[40];
    int64_t created, accessed; uint32_t created_ms, set; };
#define NP_SET_ATTRIBUTES 1u
#define NP_SET_CREATED 2u
#define NP_SET_ACCESSED 4u
#define NP_SET_MODIFIED 8u
typedef int (*np_emit)(void *,const char *,const struct np_info *);
/* fx-bc-nw3: the remote volume behind a connection (GetDiskFreeSpace(Ex),
 * GetVolumeInformation, INT 21h AH=36h/7303h). Sizes in bytes. */
struct np_volume {
    uint64_t total, free_bytes, available;
    uint32_t sector_bytes, cluster_bytes, serial, max_component, flags;
    char label[64], filesystem[16];
};
/* Callbacks run WITHOUT the VFS namespace lock and, since fx-pointprint c23, WITHOUT the router lock: calls on one connection are serialized by that
 * connection's own io lock (a context is used by one call at a time), calls on different connections and different providers' contexts may overlap, so a
 * provider keeps no unprotected state shared between its connections. connect returns an owned context; failure must release all partial state.
 * disconnect always releases the context, including after a wire failure; it is never called while a call on that context is running.
 * A callback may call only np_target_credentials/np_auth_refused of the router (they take the router lock themselves). Never replay a mutating request. */
struct np_ops {
    const char *name;
    int (*accepts)(const char *unc);
    int (*connect)(void *,const struct np_mapping *,const char *,void **);
    void (*disconnect)(void *);
    int (*stat)(void *,const char *,struct np_info *);
    int (*list)(void *,const char *,np_emit,void *);
    int (*open)(void *,const char *,unsigned,uint32_t *,struct np_info *);
    int (*close)(void *,uint32_t);
    int (*io)(void *,uint32_t,uint64_t,void *,unsigned,bool);
    int (*flush)(void *,uint32_t);
    int (*truncate)(void *,uint32_t,uint64_t);
    int (*mutate)(void *,unsigned,const char *,const char *,const struct np_info *);
    int (*lock)(void *,uint32_t,uint64_t,uint64_t,bool exclusive,bool unlock);
    /* Appended (positional layout preserved); NULL: -EOPNOTSUPP. */
    int (*volume)(void *,struct np_volume *);
    /* fx-bc-nw4: metadata of an open file (fid) or of a path (fid NULL),
     * the fields named by info->set. NULL: op 4 of mutate, by path. */
    int (*metadata)(void *,const uint32_t *fid,const char *path,const struct np_info *);
};
/* Atomic replacement of the complete remembered mapping set for this user.
 * No passwords are passed to storage. Failure leaves published maps intact.
 * occupied includes empty physical drive slots, not just inserted media. */
struct np_host {
    void *ctx;
    uint32_t (*occupied)(void *);
    int (*save)(void *,struct np_identity,const struct np_mapping *,unsigned);
    /* Atomic replacement of the user's password list (may be NULL: the
     * list then lives for the session only). */
    int (*save_cache)(void *,struct np_identity,const struct np_cached *,unsigned);
};
struct np_connection;
struct np_handle;
struct np_domain_logon;
struct np_logon;
struct pp_metadata;
struct np_router {
    fs_lock lock;
    /* fx-pointprint c24: serializes np_logon_prepare (taken before, never under, the router lock) so the domain-logon callback runs without the router lock. */
    fs_lock logon_gate;
    struct np_host host;
    const struct np_ops *providers[NP_PROVIDERS];
    void *provider_context[NP_PROVIDERS];
    struct np_connection *connections[NP_CONNECTIONS];
    struct np_logon *logons[NP_LOGONS];
    uint32_t logon_fence[NP_LOGONS], logon_deadline[NP_LOGONS];
    struct np_handle *handles[NP_HANDLES];
    uint32_t serial;
    uint32_t epoch;
    uint32_t installed,bindings,configuration_generation,wins_mode,wins[2];
    char scope[64];
    /* fx-bc-nw6: File and printer sharing bindings, Primary Network Logon
     * and Client for Microsoft Networks logon options (ciuki_network_admin2). */
    uint32_t sharing,primary_logon,logon_flags;
    char logon_domain[16];
    int (*password_callbacks[NP_PROVIDERS])(void *,const char *,const char *,const char *,const char *);
    /* fx-gap61 round 3: RAP NetWkstaUserLogon on server\IPC$ (CIUKI_NETWORK_DOMAIN_LOGON). */
    int (*logon_callbacks[NP_PROVIDERS])(void *,const struct np_domain_logon *);
    struct np_cached *cache[NP_CACHE];
    void (*identity_callbacks[NP_PROVIDERS])(void *,struct np_router *,struct np_identity);
    /* fx-gap61 w32r4: directory change notification for changes this machine
     * makes through the router (the Windows 9x IFS manager signals the changes
     * that pass through it). Called after a successful mutation, with the
     * router lock held: it must not block, do I/O or reenter the router.
     * root[0..root_bytes) is the share root (\\server\share), path the
     * provider-relative changed entry, classes FILE_NOTIFY_CHANGE_* bits. */
    void (*changed)(void *,const char *root,unsigned root_bytes,const char *path,uint32_t classes);
    void *changed_ctx;
    /* Fixed Point and Print discovery, private inert metadata only. */
    int (*print_callbacks[NP_PROVIDERS])(void *,const char *queue,unsigned kind,struct pp_metadata *);
    int (*snapshot_callbacks[NP_PROVIDERS])(void *,uint32_t,struct np_snapshot *);
    /* NEGOTIATE-only server security level probe (Windows 98 password prompt shape). */
    int (*security_callbacks[NP_PROVIDERS])(void *provider,const char *target,unsigned *user_level);
};
#define NP_CHANGE_FILE_NAME 0x001u
#define NP_CHANGE_DIR_NAME 0x002u
#define NP_CHANGE_ATTRIBUTES 0x004u
#define NP_CHANGE_SIZE 0x008u
#define NP_CHANGE_LAST_WRITE 0x010u
#define NP_CHANGE_LAST_ACCESS 0x020u
#define NP_CHANGE_CREATION 0x040u
void np_init(struct np_router *,struct np_host);
void np_destroy(struct np_router *);
int np_register(struct np_router *,const struct np_ops *,void *);
int np_password_register(struct np_router *,const char *,int (*)(void *,const char *,const char *,const char *,const char *));
int np_identity_register(struct np_router *,const char *,void (*)(void *,struct np_router *,struct np_identity));
/* Router-locked calldown only. Target-server credentials never cross identities.
 * Returns an active server connection or an unlocked password-list entry. */
struct np_credentials;
int np_target_credentials_locked(struct np_router *,struct np_identity,const char *,struct np_credentials *);
void np_auth_refused_locked(struct np_router *,struct np_identity,const char *);
struct np_credentials { char user[128], domain[128], password[512]; };
/* The same two calls for a provider callback, which runs outside the router lock (c23): they take it. */
int np_target_credentials(struct np_router *,struct np_identity,const char *,struct np_credentials *);
void np_auth_refused(struct np_router *,struct np_identity,const char *);
struct ciuki_network_logon;
/* Trusted runtime checks roles/session/attempt binding before these calls. */
int np_logon_prepare(struct np_router *,struct ciuki_network_logon *);
int np_logon_bind(struct np_router *,struct np_identity,struct ciuki_network_logon *);
int np_logon_control(struct np_router *,struct np_identity,struct ciuki_network_logon *);
void np_logon_reap(struct np_router *);
bool np_logon_allows_restore(struct np_router *,struct np_identity);
bool np_logon_ready(struct np_router *,uint32_t session);
/* fx-pointprint c23: the per-session key store (CIUKI_NETWORK_LOGON_KEY). np_logon_key stores the key of a prepared, not yet bound logon; np_session_key
 * reads it for the bound session (-ENOENT when none). Only the kernel's own password list persistence reads it; no call returns it to a program. */
int np_logon_key(struct np_router *,struct ciuki_network_logon *);
int np_session_key(struct np_router *,struct np_identity,uint8_t out[32]);
int np_session_key_locked(struct np_router *,struct np_identity,uint8_t out[32]);
/* fx-pointprint c24 (CIUKI_NETWORK_LOGON_REKEY): with the router lock held, move every logon record of the uid from the old key to the new one. */
unsigned np_logon_rekey_locked(struct np_router *,uint32_t uid,const uint8_t old[32],const uint8_t next[32]);
int np_password_change(struct np_router *,struct np_identity,const char *,const char *,const char *,const char *);
/* fx-gap61 round 3 NW-12: the Windows 9x domain logon record (RAP NetWkstaUserLogon). The provider connects to
 * \\server\IPC$ with the caller's credentials, asks, disconnects, and returns script (the NETLOGON UNC of the
 * logon script, or empty) and the account privilege. */
#define NP_PRIVILEGE_UNKNOWN 0xffffffffu
struct np_domain_logon {
    const char *server, *user, *domain, *password, *workstation;
    char *script; unsigned script_bytes; unsigned *privilege;
    /* Optional interactive job: download from NETLOGON on the validating
     * SMB session. Script failure does not undo password validation. */
    unsigned char *data;
    unsigned capacity;
    unsigned *bytes;
    int *script_error;
};
int np_logon_register(struct np_router *,const char *,int (*)(void *,const struct np_domain_logon *));
int np_domain_logon(struct np_router *,struct np_identity,const struct np_domain_logon *);
int np_print_register(struct np_router *,const char *,int (*)(void *,const char *,unsigned,struct pp_metadata *));
/* Windows 98 chooses the \"Enter Network Password\" fields from the server's security mode: user-level servers
 * (user name and password) or share-level servers (password only). The provider only negotiates with the exact
 * \\server of an exact \\server\share target; no credential is sent, no connection or mapping is kept. *user_level is
 * 1 for user level. The caller checks its retained subject and supplies the filesystem request context. */
int np_security_register(struct np_router *,const char *,int (*)(void *,const char *,unsigned *));
int np_server_security(struct np_router *,struct np_identity,const char *target,unsigned *user_level);
/* Private IPC$ connection, target-server credentials, no mapping changes.
 * Caller checks its retained subject before/after and supplies the ordinary
 * bounded filesystem request context. Every outcome releases this connection. */
int np_print_discover(struct np_router *,struct np_identity,const char *target,unsigned kind,struct pp_metadata *);
/* Serialized native callback; save is durable and runs before publication.
 * Refuse a binding/component change while any connection owns resources. */
int np_configure(struct np_router *,uint32_t,uint32_t,uint32_t,int (*)(void *,uint32_t,uint32_t,uint32_t),void *);
void np_configuration(struct np_router *,uint32_t *,uint32_t *,uint32_t *);
int np_map(struct np_router *,struct np_identity,const struct np_mapping *,const char *password);
int np_disconnect(struct np_router *,struct np_identity,unsigned letter,unsigned flags);
int np_cancel_name(struct np_router *,struct np_identity,const char *unc,unsigned flags);
int np_reconnect(struct np_router *,struct np_identity,unsigned letter,const char *password);
/* fx-bc-nw4: flags NP_SAVE_PASSWORD keeps an accepted password in the
 * user's password list (the MPR password box's "Save this password"). */
int np_reconnect_ex(struct np_router *,struct np_identity,unsigned letter,const char *password,unsigned flags);
int np_query(struct np_router *,struct np_identity,unsigned index,struct np_mapping *,bool *connected);
int np_query_resource(struct np_router *,struct np_identity,unsigned index,struct np_mapping *,bool *connected);
void np_logoff(struct np_router *,struct np_identity);
void np_restore_reset(struct np_router *,struct np_identity);
/* fx-bc-nw6: connect this logon's remembered letters now; returns how many. */
unsigned np_verify(struct np_router *,struct np_identity);
/* Password list: unlock replaces this session's entries with the stored
 * list (logon); set/forget persist through save_cache; get refuses the
 * redirector's own entries (NP_CACHE_NETWORK); query never returns them. */
int np_cache_unlock(struct np_router *,struct np_identity,const struct np_cached *,unsigned);
int np_cache_set(struct np_router *,struct np_identity,const char *resource,unsigned type,const char *user,const char *domain,const char *password);
int np_cache_get(struct np_router *,struct np_identity,const char *resource,unsigned type,char password[128]);
int np_cache_forget(struct np_router *,struct np_identity,const char *resource,unsigned type);
int np_cache_query(struct np_router *,struct np_identity,unsigned index,unsigned type,struct np_cached *);
/* 1 means a network path, 0 a local path, negative means a network-path error.
 * Accepts UNC, X:\\path and /mnt/x/path. A bare mapped drive means its root. */
int np_resolve(struct np_router *,struct np_identity,const char *,char out[NP_PATH]);
int np_stat(struct np_router *,struct np_identity,const char *,struct np_info *);
/* Volume of the share that holds a UNC or mapped path. */
int np_volume(struct np_router *,struct np_identity,const char *,struct np_volume *);
int np_search_start(struct np_router *,struct np_identity,const char *,uint32_t *);
int np_search_list(struct np_router *,struct np_identity,uint32_t,const char *,np_emit,void *);
int np_list(struct np_router *,struct np_identity,const char *,np_emit,void *);
int np_open(struct np_router *,struct np_identity,const char *,unsigned flags,struct np_info *);
/* True when an open is a print request: a literal UNC share root
 * (\\server\printer) opened write-only. np_open then uses a printer
 * connection, and frontends must not stat the root first. */
bool np_print_request(const char *path,unsigned flags);
int np_open_directory(struct np_router *,struct np_identity,const char *,struct np_info *);
int np_handle_list(struct np_router *,struct np_identity,int,np_emit,void *);
/* All sessions, including disconnected remembered letters. Snapshot only;
 * call without the VFS namespace lock (router -> namespace is map order). */
uint32_t np_mapped_drive_mask(struct np_router *);
/* No namespace held on entry. Callback runs with router locked and may take
 * namespace to publish a local slot, but must not reserve drives or do I/O. */
int np_with_mapped_drive_mask(struct np_router *,int (*)(void *,uint32_t),void *);
uint32_t np_drive_mask(struct np_router *,struct np_identity);
int np_lock_ex(struct np_router *,struct np_identity,int,uint64_t,uint64_t,bool,bool);
int np_close(struct np_router *,struct np_identity,int);
/* Each source token owns its private read-only connection, never a mapping.
 * Closing the token retires that connection even after remote close failure. */
int np_source_open(struct np_router *,struct np_identity,const char *,struct np_info *);
int np_snapshot_register(struct np_router *,const char *,int (*)(void *,uint32_t,struct np_snapshot *));
int np_handle_snapshot(struct np_router *,struct np_identity,int,struct np_snapshot *);
int np_handle_check(struct np_router *,struct np_identity,int);
int np_io(struct np_router *,struct np_identity,int,uint64_t,void *,unsigned,bool);
int np_flush(struct np_router *,struct np_identity,int);
int np_truncate(struct np_router *,struct np_identity,int,uint64_t);
int np_lock(struct np_router *,struct np_identity,int,uint64_t,uint64_t,bool);
/* fx-bc-nw4: SetFileTime, DOS 5701h/5705h/5707h: metadata through an open
 * handle (the provider's handle, MS-CIFS TRANS2_SET_FILE_INFORMATION). */
int np_handle_metadata(struct np_router *,struct np_identity,int,const struct np_info *);
/* 0 mkdir, 1 unlink, 2 rmdir, 3 rename, 4 metadata. */
int np_mutate(struct np_router *,struct np_identity,unsigned,const char *,const char *,const struct np_info *);
#endif
