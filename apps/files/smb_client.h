/* Private SMB1 client interface. SPDX-License-Identifier: MIT */
#ifndef CIUKI_FILES_SMB_CLIENT_H
#define CIUKI_FILES_SMB_CLIENT_H
#include <stddef.h>
#include <stdint.h>
#define SMB_PATH 1040
#define SMB_WIRE 32768
#define SMB_CHUNK 16384
#define SMB_OPEN_SHARE_VALID 0x10000000u
#define SMB_OPEN_SHARE_SHIFT 24u
#define SMB_OPEN_DELETE_ON_CLOSE 0x20000000u
struct smb_path { char server[256], share[256], path[SMB_PATH]; };
/* Callbacks return a short byte count or negative errno; zero means EOF.
 * The owner supplies deadlines/cancellation and serializes the whole request. */
struct smb_io {
    void *ctx;
    int (*send)(void *, const void *, size_t);
    int (*recv)(void *, void *, size_t);
};
struct smb_client {
    struct smb_io io;
    uint16_t uid, tid, mid, flags2;
    uint32_t caps, session_key, max_buffer;
    uint8_t security, challenge[8];
    /* Classic CIFS MAC key is session key followed by the NT response. */
    unsigned char signing_key[576];
    unsigned signing_bytes;
    uint32_t signing_next, signing_reply;
    int dead, connected, ipc, printer;
    /* fx-gap61 NW-12: the tree is a DFS root or link (SMB_SHARE_IS_IN_DFS on a CAP_DFS server): requests carry
     * SMB_FLAGS2_DFS and every path is the full \\server\share\path form (MS-DFSC 3.1.4.1 step 8, MS-SMB 2.2.3.1). */
    int dfs;
    char dfs_prefix[520];
    /* fx-bc-nw4: NEGOTIATE ServerTimeZone (MS-CIFS 2.2.4.52.2), minutes
     * from UTC with the Windows bias sign: UTC = server local + zone. Core
     * UTIME and SMB_DATE/SMB_TIME fields are server local time. */
    int time_zone;
    size_t length, data, bytes;
    unsigned char wire[SMB_WIRE];
};
/* Times are UTC seconds since 1970; 0 means unknown. fx-bc-nw4 adds the
 * creation and last-access times NT servers report (FILETIME fields) and
 * the creation milliseconds (FAT keeps 10 ms of creation time). */
struct smb_info { uint64_t size, allocated; int64_t modified; uint32_t attributes; char alias[40];
    int64_t created, accessed; uint32_t created_ms; };
typedef int (*smb_emit)(void *, const char *, const struct smb_info *);
int smb_parse_unc(const char *, struct smb_path *);
/* Normalize only a relative path within a share; .. cannot escape its root. */
int smb_normalize(const char *, char [SMB_PATH]);
int smb_change_password(struct smb_client *,const char *,const char *,const char *);
/* fx-gap61 NW-12, Windows 98 Distributed File System client (MS-DFSC): STATUS_PATH_NOT_COVERED
 * (0xC0000257), a link of a DFS root served by another machine, is reported as -EXDEV. The caller then asks
 * smb_dfs_referral() (TRANS2_GET_DFS_REFERRAL 0x0010 over an IPC$ session of the same server) to resolve the
 * full path and retries against a returned target. */
#define SMB_DFS_TARGETS 4
#define SMB_DFS_UNC (SMB_PATH+520)
struct smb_dfs_target { char unc[SMB_DFS_UNC]; };      /* \\server\share\path, the unconsumed rest of the request appended */
struct smb_dfs {
    unsigned version, count, flags, ttl, root;              /* referral version, entries kept, header flags, seconds, ServerType==1 */
    unsigned consumed, rest;                                /* UTF-8 bytes of the request path matched by the link / appended to each target */
    struct smb_dfs_target target[SMB_DFS_TARGETS];
    unsigned char raw[8192];
};
int smb_dfs_referral(struct smb_client *,const char *dfs_path,struct smb_dfs *);
/* fx-gap61 round 3 NW-12: further trees on the authenticated session (a DFS link on the same server, the IPC$ tree
 * the referral request travels on; MS-DFSC 3.1.4.1). User-level security only: the tree connect carries no
 * password (MS-CIFS 2.2.4.55.1), so no secret is reused. smb_tree_swap exchanges the active tree with *t; calling it
 * twice restores the original. */
struct smb_tree { uint16_t tid; int ipc, dfs; char dfs_prefix[520]; };
int smb_tree_connect(struct smb_client *, const char *server, const char *share, struct smb_tree *);
void smb_tree_swap(struct smb_client *, struct smb_tree *);
int smb_tree_disconnect(struct smb_client *, struct smb_tree *);
/* fx-gap61 round 3 NW-12: RAP NetWkstaUserLogon (opcode 132, level 1; descriptors "OOWb54WrLh" and
 * "WB21BWDWWDDDDDDDzzzD"), the call a Windows 9x client makes on the domain controller's IPC$ after the session
 * setup to learn its logon record, including the logon script path relative to the controller's NETLOGON share.
 * Wire layout cross-checked with Samba's api_WWkstaUserLogon (source3/smbd/lanman.c); no Samba code is used. */
struct smb_logon_info {
    unsigned code, privilege;               /* usrlog1_code (0 = validated), USER_PRIV_GUEST/USER/ADMIN = 0/1/2 */
    uint32_t flags, password_age;
    char name[22], computer[64], domain[64], script[260];
};
int smb_wksta_user_logon(struct smb_client *, const char *user, const char *workstation, struct smb_logon_info *);
/* \\controller\NETLOGON\<script> for a script path from the record; -EACCES for anything that is not a relative
 * path below NETLOGON (drive letters, UNC, "." or ".." components, control characters), -ENOENT when empty. */
int smb_logon_script_unc(const char *controller, const char *script, char *out, size_t cap);
/* NEGOTIATE only: *user_level = 1 for user-level security servers (SecurityMode bit 0), 0 for share level. The
 * client is dead afterwards; no credential is sent. */
int smb_server_security(struct smb_client *, struct smb_io, unsigned *user_level);
int smb_session(struct smb_client *, struct smb_io, const struct smb_path *, const char *, const char *, const char *);
/* random fills the requested bytes or returns negative errno. With a callback,
 * encrypted user authentication uses NTLMv2; there is no downgrade on failure. */
int smb_session_random(struct smb_client *, struct smb_io, const struct smb_path *, const char *, const char *, const char *,
                       int (*random)(void *,void *,size_t),void *);
/* Printer tree connect: service "LPT1:" (MS-CIFS 2.2.4.55.1). Disk trees use
 * "A:" and IPC$ uses "IPC"; a server rejects a mismatch with
 * STATUS_BAD_DEVICE_TYPE, reported as -ENODEV. */
int smb_session_printer(struct smb_client *, struct smb_io, const struct smb_path *, const char *, const char *, const char *,
                        int (*random)(void *,void *,size_t),void *);
/* SMB_COM_OPEN_PRINT_FILE (MS-CIFS 2.2.4.67), binary mode, no setup bytes.
 * Data goes through smb_write (WRITE_ANDX); smb_close queues the job
 * (MS-CIFS 2.2.4.69: clients SHOULD close a spool file with SMB_COM_CLOSE). */
int smb_print_open(struct smb_client *, const char *identifier, uint16_t *);
int smb_disconnect(struct smb_client *);
int smb_open(struct smb_client *, const char *, int flags, uint16_t *, struct smb_info *);
int smb_close(struct smb_client *, uint16_t);
int smb_flush(struct smb_client *, uint16_t);
int smb_read(struct smb_client *, uint16_t, uint64_t, void *, unsigned);
int smb_write(struct smb_client *, uint16_t, uint64_t, const void *, unsigned);
int smb_truncate(struct smb_client *, uint16_t, uint64_t);
int smb_stat(struct smb_client *, const char *, struct smb_info *);
/* fx-pointprint: inspect an already held disk file, never a pathname.
 * Last-write is returned in its raw server encoding (FILETIME on NT,
 * packed SMB_DATE/SMB_TIME on LANMAN). It is a consistency token, not an
 * authenticated generation. No fallback to path stat on unsupported peers.
 * Outputs are cleared on error. Access times deliberately do not affect it. */
int smb_file_snapshot(struct smb_client *, uint16_t fid, uint64_t *bytes,
                      uint64_t *last_write, uint32_t *attributes);
int smb_list(struct smb_client *, const char *, smb_emit, void *);
int smb_shares(struct smb_client *,smb_emit,void *);
/* fx-pointprint: typed RAP DosPrintQGetInfo level 52 on an existing IPC$
 * session. No tree change, password or arbitrary RAP opcode. Response status
 * remains in the six RAP parameter bytes for the print metadata decoder.
 * *bytes is capacity (1..65535) on entry and actual data size on success;
 * both outputs are cleared on transport/framing failure. */
int smb_print_driver52(struct smb_client *, const char *queue, unsigned char reply[6], void *data, unsigned *bytes);
/* Open only \\spoolss on IPC$, then explicitly select byte read mode and
 * blocking operation (MS-CIFS TRANS_SET_NMPIPE_STATE). Caller owns *fid on
 * success. Uses the same session/signature checks; no tree/credential change. */
int smb_spoolss_open(struct smb_client *, uint16_t *fid);
int smb_mkdir(struct smb_client *, const char *);
int smb_unlink(struct smb_client *, const char *);
int smb_rmdir(struct smb_client *, const char *);
int smb_rename(struct smb_client *, const char *, const char *);
int smb_set_info(struct smb_client *, const char *, const struct smb_info *);
/* fx-bc-nw4: set the fields named by mask (MS-CIFS 3.2.4.13). An open file
 * (fid >= 0) uses TRANS2_SET_FILE_INFORMATION, otherwise
 * TRANS2_SET_PATH_INFORMATION, at SMB_SET_FILE_BASIC_INFO (0x101) on a
 * CAP_NT_SMBS server; zero FILETIMEs leave a time unchanged and attributes 0
 * are sent as FILE_ATTRIBUTE_NORMAL (Wine SetFileAttributesW). A server
 * without NT levels, or one refusing 0x101, gets SMB_INFO_STANDARD (level 1:
 * SMB_DATE/SMB_TIME in its time zone, zero unchanged) and the attributes
 * through SMB_COM_SET_INFORMATION by path, as a Windows 9x server expects.
 * path is always required (the Windows 9x attribute command is by name). */
#define SMB_SET_ATTRIBUTES 1u
#define SMB_SET_CREATED 2u
#define SMB_SET_ACCESSED 4u
#define SMB_SET_MODIFIED 8u
int smb_set_basic(struct smb_client *, const char *path, int fid, const struct smb_info *, unsigned mask);
/* Exposed for the host test: UTC seconds to SMB_DATE (high) / SMB_TIME (low)
 * in a server time zone; 0 when the local time is outside 1980-2107. */
uint32_t smb_dos_datetime(int64_t utc, int zone_minutes);
int smb_lock_ex(struct smb_client *, uint16_t, uint64_t, uint64_t, int exclusive, int unlock);
int smb_lock(struct smb_client *, uint16_t, uint64_t, uint64_t, int unlock);
/* fx-bc-nw3: TRANS2_QUERY_FS_INFORMATION (MS-CIFS 2.2.6.4). NT servers
 * (CAP_NT_SMBS): SMB_QUERY_FS_SIZE_INFO, _VOLUME_INFO and _ATTRIBUTE_INFO;
 * otherwise, and when an NT level is refused, the LANMAN2.0
 * SMB_INFO_ALLOCATION and SMB_INFO_VOLUME levels a Windows 9x server
 * answers. Sizes are bytes; available is what the caller may use. */
struct smb_volume {
    uint64_t total, free_bytes, available;
    uint32_t sector_bytes, cluster_bytes, serial, max_component, flags;
    char label[64], filesystem[16];
};
int smb_volume(struct smb_client *, struct smb_volume *);
/* Exposed only to the private known-answer host test. */
int smb_password_responses(const char *, const uint8_t [8], uint8_t [24], uint8_t [24]);
int smb_ntlmv2(const char *,const char *,const char *,const uint8_t [8],const uint8_t [8],uint64_t,
               const void *,size_t,uint8_t [24],uint8_t *,size_t,size_t *,uint8_t [16]);
#endif
