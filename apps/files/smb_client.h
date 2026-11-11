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
    size_t length, data, bytes;
    unsigned char wire[SMB_WIRE];
};
struct smb_info { uint64_t size, allocated; int64_t modified; uint32_t attributes; char alias[40]; };
typedef int (*smb_emit)(void *, const char *, const struct smb_info *);
int smb_parse_unc(const char *, struct smb_path *);
/* Normalize only a relative path within a share; .. cannot escape its root. */
int smb_normalize(const char *, char [SMB_PATH]);
int smb_change_password(struct smb_client *,const char *,const char *,const char *);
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
int smb_list(struct smb_client *, const char *, smb_emit, void *);
int smb_shares(struct smb_client *,smb_emit,void *);
int smb_mkdir(struct smb_client *, const char *);
int smb_unlink(struct smb_client *, const char *);
int smb_rmdir(struct smb_client *, const char *);
int smb_rename(struct smb_client *, const char *, const char *);
int smb_set_info(struct smb_client *, const char *, const struct smb_info *);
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
