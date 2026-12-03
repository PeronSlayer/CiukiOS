/* sec-sysvc: SYSTEM services for administrator operations (K-Q4) and the
 * system/per-user log model (user-security-kernel.md "SYSTEM services and
 * logs"). Kernel-internal; proc/syscalls_sysvc.c is the call-99 adapter that
 * copies user records and supplies the caller's source reader and the NDIS
 * device observations. Every entry checks the retained subject first; the
 * work then runs on a kernel table (SYSTEM) for the fixed SYSTEM targets, or
 * on a table bound to the caller's subject for the caller's own data.
 * Results are 0 or a negative errno. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FS_SYSVC_H
#define CIUKI_FS_SYSVC_H
#include "fs_port.h"
#include "../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include "path.h"
struct vfs;
struct security_subject;
struct ndp_manifest;
struct ndp_device;
struct ndp_removal;
struct ndp_removal_v2;
struct ciuki_file;

/* fx-folderids: the machine folders are named by their folder IDs
 * (ciuki/folder_path.h; sysvc_folder_path below): the machine logs are the
 * LOGS folder (ID 64), their hold folder for profile-less sessions its
 * "Users" child (SYSVC_HOLD_DIR), the driver packs the DRIVERS folder (ID
 * 49), the sealed settings files below the SETTINGS folder (ID 50) and the
 * DOS configuration below the DOS folder (ID 70). BOOT.CFG and HWPROF.CFG
 * are the loader's pinned inputs: they keep their physical spelling. */
#define SYSVC_HOLD_DIR "Users"
#define SYSVC_USER_LOGS "/Local Settings/Application Data/CiukiOS/Logs"
#define SYSVC_BOOT_CONFIG "/System/BOOT.CFG"
#define SYSVC_REASON 160u

/* The system volume. Host harnesses attach their VFS; the kernel uses the
 * storage's C: when nothing is attached (not in Setup mode). */
void sysvc_attach(struct vfs *, unsigned drive);
/* A live administrator, or SYSTEM outside any session. */
bool sysvc_admin(const struct security_subject *);

int sysvc_boot_config_set(struct security_subject *, const char *text, size_t length);

/* scope: CIUKI_SYSTEM_LOG_MACHINE or _USER (abi.h). name[48] for LIST. */
int sysvc_log_list(struct security_subject *, unsigned scope, unsigned index, char name[48], uint32_t *total);
int sysvc_log_read(struct security_subject *, unsigned scope, const char *name, uint32_t offset,
                   void *out, size_t capacity, size_t *done, uint32_t *total);
int sysvc_log_write(struct security_subject *, unsigned scope, const char *name, bool replace,
                    uint32_t limit, const void *data, size_t bytes, uint32_t *total);

/* Driver packs (sysvc_drivers.c). The adapter supplies the caller-side
 * reader (relative path below the package folder, read as the caller, the
 * whole file frozen) and the device observations; reason gets the outcome. */
struct sysvc_pack_ops {
    void *ctx;
    int (*open)(void *ctx, const char *relative, struct ciuki_file *out);
    /* 1: the adapter is present and not quarantined, 0: not, <0: unknown. */
    int (*present)(void *ctx, const struct ndp_device *);
    /* 1: an imported host is active or quarantined (unknown counts as busy). */
    int (*busy)(void *ctx, const struct ndp_device *);
    /* 1: the lead qualification record admits this binary and seal. */
    int (*qualified)(void *ctx, const struct ndp_device *, const uint8_t hash[32], const uint8_t seal[32]);
    /* fx-ndis round 12 (lead decision 1): ControlService(SERVICE_CONTROL_STOP)
     * for the adapter's running driver host, mediated by the kernel: the
     * miniport is halted (MiniportHalt) and its host stopped. 0 stopped,
     * 1 not active (ERROR_SERVICE_NOT_ACTIVE), <0 the stop failed. NULL:
     * no host can run (the stop is reported as not active). */
    int (*stop)(void *ctx, const struct ndp_device *);
    /* fx-ndis round 32 (agent H, F's decision 1), optional: a bus package
     * installed on a devnode below the function (package.h ndp_child_bus)
     * is busy only when that devnode's own driver is in transition or must
     * be replaced while it drives the devnode; the function's other
     * devnodes (its network child) keep running, as Windows changes one
     * devnode's driver without stopping its siblings. NULL: busy above. */
    int (*busy_devnode)(void *ctx, const struct ndp_device *, const char *devnode_id);
    /* fx-ndis round 33 (lead decision 2), optional: a network component
     * (package.h ndp_root_kind) leaves the running NDIS hosts before the
     * transaction deletes its files, as Windows stops a network component
     * (unbind, SERVICE_CONTROL_STOP: DelService SPSVCINST_STOPSERVICE)
     * before its INF's remove section deletes them. leaving: the installed
     * package that goes (removal or replacing update; NULL for a fresh
     * installation); arriving: the package that comes (NULL for a removal).
     * Synchronous: each host's ProtocolUnbindAdapter calls, its virtual
     * miniports halted, ProtocolUnload, DriverUnload, the DllUnload walk and
     * the image unload have run (a hang there is contained: that host stops
     * with its attempt record). keep(kctx, record, bytes) receives the
     * leaving component's last NdisWriteConfiguration record (sealed for
     * leaving) while the transaction holds the store. 0 released or nothing
     * ran; SYSVC_PACK_RESTART: released, but an image of the leaving or
     * arriving package stays held by device objects, so the change completes
     * after a restart (NETCFG_S_REBOOT); <0 refused before any change
     * (-EBUSY: a component is in transition). NULL: no NDIS host. */
    int (*release)(void *ctx, const struct ndp_manifest *leaving, const struct ndp_manifest *arriving,
                   int (*keep)(void *kctx, const void *record, size_t bytes), void *kctx);
};
#define SYSVC_PACK_RESTART 1
int sysvc_pack_install(struct security_subject *, const struct sysvc_pack_ops *, const struct ndp_manifest *,
                       const char (*sources)[192], char reason[SYSVC_REASON]);
int sysvc_pack_remove(struct security_subject *, const struct sysvc_pack_ops *, const struct ndp_device *,
                      char reason[SYSVC_REASON]);
/* Internal SYSTEM recovery, before installed miniports can be started. The
 * store lock serializes it with install/remove. Failure keeps admission shut. */
int sysvc_pack_recover(char reason[SYSVC_REASON]);
/* fx-ndis round 21: a package's sealed NdisWriteConfiguration record
 * (ndis/config_store.h). Store: -EBUSY during a package transaction or
 * while a reader holds the store, -ESTALE when the seal names no installed
 * package. Load: -ENOENT when no valid record exists. */
int sysvc_pack_config_store(const char *package, const uint8_t seal[32], const void *record, size_t bytes);
int sysvc_pack_config_load(const char *package, const uint8_t seal[32], void *out, size_t cap, size_t *bytes);
/* Private REGISTRY binding: caller and initiator are retained kernel subjects.
 * A token selects frozen inventories, never a path or a caller-owned plan. */
struct nds_request;
int sysvc_pack_snapshot_open(struct security_subject *service,struct security_subject *initiator,
                             const struct sysvc_pack_ops *,const struct ndp_manifest *,
                             const struct ndp_removal_v2 *,const char (*)[192],struct nds_request *);
/* fx-ndis round 33 (agent D, lead decision 5): NDS_COMPANION, the second
 * package of a two-package transaction (a component package: the
 * reconfiguration of an installed one with the same files, or a fresh one
 * without file effects; -EXDEV otherwise), staged into the open
 * installation snapshot; r->flags gains NDS_NEXT2 (and NDS_OLD2). */
int sysvc_pack_snapshot_companion(struct security_subject *service,struct security_subject *initiator,
                                  const struct sysvc_pack_ops *,const struct ndp_manifest *,const char (*)[192],struct nds_request *);
int sysvc_pack_snapshot_read(struct security_subject *,struct security_subject *,struct nds_request *,void *);
int sysvc_pack_snapshot_close(struct security_subject *,struct security_subject *,const struct nds_request *);
int sysvc_pack_checkpoint(struct security_subject *,struct security_subject *,struct nds_request *,const void *);
int sysvc_pack_checkpoint_seal(struct security_subject *,struct security_subject *,struct nds_request *);
int sysvc_pack_live(struct security_subject *,struct security_subject *,const struct sysvc_pack_ops *,struct nds_request *);
int sysvc_pack_registry_recovery(struct security_subject *,struct nds_request *,void *);

/* ---- sec-sysvc2 (sysvc_jobs.c, abi.h "sec-sysvc2"): the SYSTEM jobs and
 * the sealed boot settings of call 99, and the sysvc.c pieces they share. */
#define SYSVC_HWPROFILES "/System/HWPROF.CFG"
#define SYSVC_PERFORMANCE_LEAF "performance.cfg"
#define SYSVC_ACCEL_RETRY_LEAF "accel-retry.cfg"
/* Any live session subject, or SYSTEM: *done counts the work this call did. */
int sysvc_job_run(struct security_subject *, unsigned job, uint32_t *done);
/* Administrators or SYSTEM: CIUKI_SYSTEM_SETTING_* becomes text (validated). */
int sysvc_setting_set(struct security_subject *, unsigned setting, const char *text, size_t length);
/* Printable ASCII, tab, CR, LF. */
bool sysvc_printable(const char *, size_t);
/* SYSTEM rewrites a small file (folder made), restoring up to keep bytes of
 * its previous text after a failed write. No subject check. */
int sysvc_system_rewrite(const char *path, const char *text, size_t length, size_t keep);
/* fx-q3cpu round 7: the same rewrite, its text computed by edit from the
 * file's current text, read under the same deny-write handle (no writer can
 * land between the read and the write). edit gets the current text
 * (NUL-terminated, length bytes; readable false, with "", when the file is
 * larger than keep or could not be read; a missing file is created and reads
 * as empty) and writes the new text to out (size bytes), returning its
 * length; 0 writes nothing (-EINVAL; a file just created stays empty). */
typedef size_t (*sysvc_edit_fn)(void *ctx, const char *current, size_t length, bool readable, char *out, size_t size);
CKM_EXPORT int sysvc_system_edit(const char *path, size_t keep, sysvc_edit_fn edit, void *ctx, char *out, size_t size);
/* SYSTEM appends to C:\SYSTEM\LOGS\name (limit 0: the default). */
int sysvc_log_system_append(const char *name, const void *data, size_t bytes, uint32_t limit, uint32_t *total);
/* ---- end sec-sysvc2 ---- */
/* ---- sec-k08: sealed clock.cfg (S2-5) and machine power buttons (U4-6). */
#define SYSVC_CLOCK_LEAF "clock.cfg"
#define SYSVC_POWER_LEAF "power.cfg"
/* ---- end sec-k08 ---- */

/* Shared by sysvc.c and sysvc_drivers.c. */
struct vfs_table;
int sysvc_table(struct vfs_table *, struct security_subject *bound, unsigned *drive);
int sysvc_path(char out[FS_PATH_BYTES], unsigned drive, const char *a, const char *b, const char *c);
int sysvc_error(int);
/* "X:" + the machine folder of the ID (ciuki/folder_path.h) + b + c, as
 * sysvc_path: -ENOENT for an ID without a machine location. */
int sysvc_folder_path(char out[FS_PATH_BYTES], unsigned drive, uint32_t folder_id, const char *b, const char *c);
#endif
