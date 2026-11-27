/* f3-57 live native backend of the unified CiukiDOS binding: the FreeDOS
 * fork's redirector callouts (INT 2Fh/11xxh at the seven int2f.asm sites)
 * for the drives this VMM owns, over the production VFS. The fork keeps
 * FreeDOS's SFT/JFT/CDS/SDA bookkeeping; this file owns only the native
 * descriptions (one per SFT slot), search cursors and the activation
 * transaction that publishes local CDS entries and query DPBs.
 * Decisions and sources: docs/validation/f3-57-unified-file-channel.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_UNIFIED_IFS_H
#define CIUKI_DOS_UNIFIED_IFS_H
#include "dos_unified.h"
#include "dos_host_gate.h"
#define DFV2_IFS_SEARCHES 32u
/* FreeDOS K2043 SDA offsets (kernel.asm:584-760), all inside 78Ch bytes. */
#define DFV2_SDA_DTA 0x0cu
#define DFV2_SDA_PSP 0x10u
#define DFV2_SDA_FN1 0x9eu
#define DFV2_SDA_FN2 0x11eu
#define DFV2_SDA_SDB 0x19eu
#define DFV2_SDA_ATTR 0x24du
#define DFV2_SDA_EXT_ACTION 0x2ddu
#define DFV2_SDA_EXT_ATTR 0x2dfu
#define DFV2_SDA_EXT_MODE 0x2e1u
#define DFV2_CDS_IFS 0x4000u        /* local physical identity; CDS +51h = 2 routes IFS */

/* sec-k05: a host view (D:, E:) carries the VM identity's gate; the
 * private C: provider has none. */
struct dfv2_ifs_view { struct vfs_table *table; uint8_t drive; bool readonly; uint32_t generation;
    const struct dos_host_gate *gate; bool network; };
struct dfv2_ifs_file { bool used,dirty,unbuffered; uint8_t guest; int handle; uint32_t nonce,generation; struct vfs_table *table;
    void *object; /* gated view: the authorized object, rechecked per transfer */
    uint8_t pipe; /* fx-bc-dospipe: 0 a native file; DFV2_STDIO_IN+1 or DFV2_STDIO_OUT+1, no VFS handle */ };
/* fx-bc-dospipe (AX-17): the VM owner's standard input and output, bound at
 * CREATE (CIUKI_DOSVM_BOOT_STDIO) to two reserved names on an owned drive,
 * which COMMAND.COM opens for "PROG <C:\CIUKI$\IN >C:\CIUKI$\OUT". Windows 98
 * IFSMgr likewise backs a DOS SFT with a ring-0 handle of the parent's pipe.
 * rw moves at most n bytes through the kernel buffer: the count (0 at the end
 * of input or when the reader has gone), or a negative errno; it returns
 * -VFS_ECANCELLED when stop(stop_arg) becomes true while it waits. */
#define DFV2_STDIO_IN 0u
#define DFV2_STDIO_OUT 1u
#define DFV2_STDIO_NAME_IN "\\CIUKI$\\IN"
#define DFV2_STDIO_NAME_OUT "\\CIUKI$\\OUT"
struct dfv2_ifs_stdio {
    int (*rw)(void *arg,unsigned which,void *buffer,uint32_t n,bool write,bool (*stop)(void *),void *stop_arg);
    void *arg;
    uint8_t bound; /* bit DFV2_STDIO_IN / DFV2_STDIO_OUT */
};
struct dfv2_ifs_search { bool used,lfn,device; uint8_t guest,required; uint16_t psp,handle; uint32_t stamp,nonce; struct vfs_table *table; struct vfs_find find;
    void *directory; /* gated view: the held, authorized directory whose entries are filtered */ };
struct dfv2_ifs_stats {
    uint32_t requests,owned,chained,failed,critical,retries,expired,forged,reclaimed;
    uint32_t opens,closes,reads,writes,finds,activations,refusals;
    uint32_t denied,hidden; /* sec-k05: host-view gate denials, entries not listed */
    uint32_t slow,reattempts; /* fx-dosvm-beta1: requests over 2 s or replayed; internal wait expiries replayed */
    uint64_t read_bytes,written_bytes;
    uint32_t fast_reads,fast_seeks,fast_declined; /* fx-t34-dos: INT 21h 3Fh/42h answered by the monitor */
    uint64_t fast_bytes;
    uint32_t pipe_opens,pipe_reads,pipe_writes; uint64_t pipe_bytes; /* fx-bc-dospipe */
};
/* f3-61c: the first owned requests that ended in a DOS error, for evidence
 * records: original function (11xxh or direct call, including 71xxh), DOS
 * error and an OEM leaf preview (at most 12 bytes). Redirector paths use
 * FN1; LFN paths use their original DS:DX/DS:SI, handles use the SFT name,
 * LFN find-next uses its retained pattern. Nameless calls keep an empty name. */
#define DFV2_IFS_FAILURES 8u
struct dfv2_ifs_failure { uint16_t fn,error; char name[13]; };
struct dfv2_ifs;
/* Host side of the activation barrier (production: dos_file_vm.c mounts the
 * VM's logical FAT16 view through f3-47; tests: an in-memory provider).
 * mount maps views with dfv2_ifs_map and fails without leaving anything;
 * unmount undoes a successful mount (failed later step or VM stop). */
struct dfv2_ifs_host {
    int (*mount)(void *,struct dfv2_ifs *);
    void (*unmount)(void *,struct dfv2_ifs *);
    void *arg;
};
struct dfv2_ifs {
    struct dos_unified *unified;
    struct dos_file_ops ops;
    struct dfv2_ifs_host host;
    int (*write_ready)(void *); /* journal capacity wait, before any VFS lock */
    struct dfv2_ifs_stdio stdio;  /* fx-bc-dospipe: set by the host before activation */
    uint32_t (*write_progress)(void *,uint64_t *); /* journal commits completed (ifs-slow evidence) */
    uint32_t vm,generation,stamp,nonce;
    /* 26 is the UNC pseudo-view. It consumes no CDS or drive letter. */
    struct dfv2_ifs_view view[27];
    uint32_t owned;               /* drives whose CDS this binding converted */
    struct dos_file_far dpb_chain[26],disk_device;
    unsigned dpb_count;
    bool mounted,active;
    struct dfv2_ifs_file file[DFV2_SFT_MAX];
    struct dfv2_ifs_search search[DFV2_IFS_SEARCHES];
    struct vfs_request request; struct vfs_wait_info wait; int cleanup_status;
    struct { bool armed; struct dfv2_call call; } retry; /* INT 24h Retry of a device error */
    /* fx-dosclose: this request's close (1106h) released its slot and SFT
     * count and reports a write error Retry cannot change: INT 24h with
     * Fail/Abort only, write fault (or no INT 24h for an O_NOCRIT SFT). */
    bool close_report;
    uint64_t started;
    struct dfv2_ifs_stats stats;
    struct dfv2_ifs_failure failure[DFV2_IFS_FAILURES];   /* first stats.failed entries */
    uint64_t failure_log_next; /* first eight failures, then at most one/second */
    uint64_t slow_log_next;    /* ifs-slow: first eight, then at most one/second */
    const char *why;
    uint8_t io[4096];
    char oem_short[35]; /* transient uppercase Unicode 8.3 presentation */
    char oem_pattern[FS_NAME_BYTES]; /* original DOS mask during native enumeration */
    /* Serialized session-alias resolution/collision walks, off kernel stack.
     * No persistent alias cache: the native entry index is the numeric tail. */
    struct {
        char walk[FS_PATH_BYTES],component[FS_NAME_BYTES];
        struct vfs_find find,collision_find;
        struct fat_entry entry,collision;
    } oem;
    /* Serialized direct-call scratch, kept off the bounded kernel stack.
     * Paths are transient resolver input/output, never a second name store. */
    struct {
        char path[2][FS_PATH_BYTES],normalized[FS_PATH_BYTES],resolved[FS_PATH_BYTES],walk[FS_PATH_BYTES],root[FS_PATH_BYTES];
        uint16_t unicode[261];
        uint8_t raw[522],record[318];
        struct fat_entry entry;
        uint16_t next_search;
        unsigned drive,logical;
        bool absolute,drive_only,subst;
    } lfn;
};
void dfv2_ifs_init(struct dfv2_ifs *,struct dos_unified *,const struct dos_file_ops *,
                   const struct dfv2_ifs_host *,uint32_t vm,uint32_t generation);
/* During host.mount only: guest drive -> native VFS drive of a table. */
int dfv2_ifs_map(struct dfv2_ifs *,unsigned guest,struct vfs_table *,unsigned native,bool readonly);
/* sec-k05/fx-dosrebase: a host view (D:/E:) whose every path, enumeration and
 * transfer is authorized through gate as the VM's retained subject. A host
 * view without a gate is refused. */
int dfv2_ifs_map_host(struct dfv2_ifs *,unsigned guest,struct vfs_table *,unsigned native,
                      const struct dos_host_gate *gate);
/* Fill the DFV2 backend; prepare/commit of event 0 phase 1 is the barrier. */
void dfv2_ifs_backend(struct dfv2_ifs *,struct dfv2_backend *);
/* fx-t34-dos: INT 21h AH=3Fh (read count bytes into the guest linear
 * buffer; count may exceed 64 KiB for a DPMI client) or AH=42h (AL mode,
 * offset = CX:DX) on handle, answered from the monitor with the result the
 * bound kernel would produce. 1 served (result = bytes read or the new
 * position), 0 declined: the caller runs the kernel's own INT 21h. */
struct dfv2_fast { uint8_t ah,al; uint16_t handle; uint32_t buffer,count,offset,result; };
int dfv2_ifs_handle_fast(struct dfv2_ifs *,struct dfv2_fast *);
/* Number of native descriptions/searches still held (ledger checks). */
unsigned dfv2_ifs_held(const struct dfv2_ifs *);
#endif
