/* sec-sysvc: the call-99 adapter of the SYSTEM services (fs/sysvc.h;
 * records and rules in abi.h, CIUKI_RECOVERY_BOOT_CONFIG/LOG/DRIVER_PACK).
 * It copies the caller's record and data into kernel memory, hands the
 * retained subject to the service and copies the result back. Package files
 * are read through the caller's own namespace and subject (driver snapshots
 * or a write/delete-denied stream for updates); device observations are the NDIS gate's.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/security.h>
#include <ciuki/elf.h>
#include <ciuki/registry.h>
#include <ciuki/files.h>
#include <ciuki/sha256.h>
#include "../fs/vfs.h"
#include "../fs/sysvc.h"
#include <ciuki/folder_path.h>
#include "../ndis/package.h"
#include "../../../sdk/private/ndis_store.h"
/* Weak: the NDIS gate is optional in host harnesses (no NIC: busy, unqualified). */
extern bool ndis_qualified_package(const uint8_t hash[32], const struct pci_func *, const uint8_t seal[32]) __attribute__((weak));
extern bool ndis_package_busy(const struct pci_func *) __attribute__((weak));
extern void ndis_installed_schedule(void) __attribute__((weak));
/* fx-ndis round 12 (lead decision 1): the mediated driver-host stop. */
extern int ndis_installed_service_stop(const struct pci_func *) __attribute__((weak));

static void *buffer_alloc(size_t bytes) { return bytes <= 2040 ? kzalloc(bytes ? bytes : 1) : fs_contig_alloc(bytes); }
static void buffer_free(void *p, size_t bytes) { if (!p) return; if (bytes <= 2040) kfree(p); else fs_contig_free(p, bytes); }

static int boot_config(struct security_subject *s, struct trap_frame *tf)
{
    struct ciuki_boot_config r;
    if (tf->edx != sizeof(r)) return -EINVAL;
    int e = copy_from_user(&r, tf->ecx, sizeof(r));
    if (e) return e;
    if (r.version != CIUKI_BOOT_CONFIG_VERSION || r.size != sizeof(r) || r.action != CIUKI_BOOT_CONFIG_SET ||
        r.length > CIUKI_BOOT_CONFIG_MAX) return -EINVAL;
    return sysvc_boot_config_set(s, r.text, r.length);
}

static int system_log(struct security_subject *s, struct trap_frame *tf)
{
    struct ciuki_system_log r;
    if (tf->edx != sizeof(r)) return -EINVAL;
    int e = copy_from_user(&r, tf->ecx, sizeof(r));
    if (e) return e;
    if (r.version != CIUKI_SYSTEM_LOG_VERSION || r.size != sizeof(r) || r.reserved[0] || r.reserved[1] ||
        (r.scope != CIUKI_SYSTEM_LOG_MACHINE && r.scope != CIUKI_SYSTEM_LOG_USER) ||
        r.bytes > CIUKI_SYSTEM_LOG_DATA_MAX) return -EINVAL;
    r.name[sizeof(r.name) - 1] = 0;
    if (r.action == CIUKI_SYSTEM_LOG_LIST) {
        if (r.bytes || r.buffer || r.offset || r.limit) return -EINVAL;
        char name[CIUKI_SYSTEM_LOG_NAME_MAX] = { 0 };
        e = sysvc_log_list(s, r.scope, r.index, name, &r.total);
        if (e) return e;
        memcpy(r.name, name, sizeof(r.name));
        return copy_to_user(tf->ecx, &r, sizeof(r));
    }
    if (r.index || (r.bytes && !r.buffer)) return -EINVAL;
    const uint32_t allocated = r.bytes; /* READ rewrites r.bytes with the count read */
    void *data = buffer_alloc(allocated);
    if (!data) return -ENOMEM;
    if (r.action == CIUKI_SYSTEM_LOG_READ) {
        size_t done = 0;
        if (r.limit) e = -EINVAL;
        if (!e) e = sysvc_log_read(s, r.scope, r.name, r.offset, data, r.bytes, &done, &r.total);
        if (!e && done) e = copy_to_user(r.buffer, data, (uint32_t)done);
        if (!e) { r.bytes = (uint32_t)done; e = copy_to_user(tf->ecx, &r, sizeof(r)); }
    } else if (r.action == CIUKI_SYSTEM_LOG_APPEND || r.action == CIUKI_SYSTEM_LOG_REPLACE) {
        if (r.offset || (r.action == CIUKI_SYSTEM_LOG_REPLACE && r.limit)) e = -EINVAL;
        if (!e && r.bytes) e = copy_from_user(data, r.buffer, r.bytes);
        if (!e) e = sysvc_log_write(s, r.scope, r.name, r.action == CIUKI_SYSTEM_LOG_REPLACE, r.limit, data, r.bytes, &r.total);
        if (!e) e = copy_to_user(tf->ecx, &r, sizeof(r));
    } else e = -EINVAL;
    buffer_free(data, allocated);
    return e;
}

/* ---- driver packs ---- */
struct pack_caller {
    struct process *p;
    struct security_subject *s;
    const char *root;
    void *cwd; /* retained namespace for an authenticated endpoint's initiator */
};
/* fx-ndis round 27: any PCI function with the package's exact identity. A
 * WDM bus package installs on a function of any class (the nForce
 * networking functions are 06/80) and a child package on the same one;
 * the per-kind rules (a miniport only on an Ethernet function) stay with
 * the kernel's admission (package_kernel.c match_device). */
static const struct pci_func *adapter(const struct ndp_device *d)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (f && f->bus == d->bus && f->dev == d->slot && f->fn == d->function &&
            f->vendor == d->vendor && f->device == d->device && f->sub_vendor == d->sub_vendor &&
            f->sub_device == d->sub_device && f->revision == d->revision) return f;
    }
    return 0;
}
static int pack_open(void *ctx, const char *relative, struct ciuki_file *out)
{
    struct pack_caller *c = ctx;
    void *cwd=c->cwd?c->cwd:c->p?c->p->cwd:0;
    if (!cwd) return -EACCES;
    char *path = kmalloc(CIUKI_DRIVER_PACK_SOURCE_BYTES + 260);
    if (!path) return -ENOMEM;
    size_t a = strlen(c->root), b = strlen(relative);
    int e = a + b + 2 > CIUKI_DRIVER_PACK_SOURCE_BYTES + 260 ? -ENAMETOOLONG : 0;
    if (!e) {
        memcpy(path, c->root, a);
        size_t at = a;
        if (!a || path[a - 1] != '/') path[at++] = '/';
        for (size_t i = 0; i <= b; i++) path[at + i] = relative[i] == '\\' ? '/' : relative[i];
        /* Read as the caller: the same namespace, cwd and retained subject. */
        e = file_image_open_as(cwd, c->s, path, true, out);
        /* Setup's compressed spelling is a media-source lookup only. Never
         * fall back after a denial, unsafe path, I/O error or type failure. */
        if(e==-ENOENT && b && path[at+b-1]!='_') {
            path[at+b-1]='_';e=file_image_open_as(cwd,c->s,path,true,out);
        }
    }
    kfree(path);
    return e;
}
/* fx-ndis round 30 (Intel ANS stage (b)): a network component installed
 * without a device (package.h NDP_KIND_PROTOCOL/VIRTUAL) names the all-zero
 * device: it is root-enumerated, so present; no device evidence applies.
 * Round 32 (hot binding): it is busy only while a component is in
 * transition in an NDIS host (loading, DriverEntry, leaving); a loaded
 * protocol that the transaction removes, disables or replaces leaves its
 * running hosts right after it (unbinds, ProtocolUnload, DriverUnload:
 * installed.c), and a new one is loaded into them, without a restart. */
static bool component_device(const struct ndp_device *d)
{ static const struct ndp_device none; return d && !memcmp(d, &none, sizeof(none)); }
extern bool ndis_installed_components_busy(void) __attribute__((weak));
extern int ndis_installed_nonpci(const struct ndp_device *,bool *) __attribute__((weak));
extern int ndis_installed_nonpci_stop(const struct ndp_device *) __attribute__((weak));
static int pack_present(void *ctx, const struct ndp_device *d)
{
    (void)ctx;
    if(ndp_device_nonpci(d)) return ndis_installed_nonpci?ndis_installed_nonpci(d,NULL):0;
    return component_device(d) || adapter(d) ? 1 : 0;
}
static int pack_busy(void *ctx, const struct ndp_device *d)
{
    (void)ctx;
    if (component_device(d)) return !ndis_installed_components_busy ? 0 : ndis_installed_components_busy() ? 1 : 0;
    if(ndp_device_nonpci(d)) { bool busy=true;return ndis_installed_nonpci && ndis_installed_nonpci(d,&busy)?busy:1; }
    const struct pci_func *f = adapter(d);
    /* Fail closed: an unobservable host counts as busy. */
    return !f || !ndis_package_busy ? 1 : ndis_package_busy(f) ? 1 : 0;
}
/* fx-ndis round 32 (agent H, F's decision 1): a bus package on a devnode
 * below the function is busy only for its own devnode (installed.c
 * ndis_installed_devnode_busy); without the NDIS host, the function's answer. */
extern int ndis_installed_devnode_busy(const struct pci_func *, const char *) __attribute__((weak));
static int pack_busy_devnode(void *ctx, const struct ndp_device *d, const char *devnode)
{
    if(ndp_device_nonpci(d)) return pack_busy(ctx,d);
    const struct pci_func *f = adapter(d);
    if (!f) return 1;                                                    /* fail closed */
    return ndis_installed_devnode_busy ? (ndis_installed_devnode_busy(f, devnode) ? 1 : 0) : pack_busy(ctx, d);
}
/* ControlService(SERVICE_CONTROL_STOP) for a DelService STOPSERVICE: an
 * absent adapter or no NDIS host is ERROR_SERVICE_NOT_ACTIVE (1). */
static int pack_stop(void *ctx, const struct ndp_device *d)
{
    if(ndp_device_nonpci(d)) return ndis_installed_nonpci_stop?ndis_installed_nonpci_stop(d):1;
    (void)ctx; const struct pci_func *f = adapter(d);
    return !f || !ndis_installed_service_stop ? 1 : ndis_installed_service_stop(f);
}
/* fx-ndis round 33 (lead decision 2): a removed or replaced network
 * component leaves the running NDIS hosts before its files are deleted
 * (sysvc.h release; installed.c). The comparison of the hosts' components
 * with the installed packages, held off meanwhile, runs after the
 * transaction (pack_release_end), whatever its outcome: a refused or
 * rolled-back transaction leaves the package installed and it loads again. */
extern int ndis_installed_component_release(const struct ndp_manifest *, const struct ndp_manifest *,
                                            int (*)(void *, const void *, size_t), void *) __attribute__((weak));
extern void ndis_installed_release_end(void) __attribute__((weak));
static int pack_release_hosts(void *ctx, const struct ndp_manifest *leaving, const struct ndp_manifest *arriving,
                              int (*keep)(void *, const void *, size_t), void *kctx)
{
    (void)ctx;
    return ndis_installed_component_release ? ndis_installed_component_release(leaving, arriving, keep, kctx) : 0;
}
static void pack_release_end(void) { if (ndis_installed_release_end) ndis_installed_release_end(); }
static int pack_qualified(void *ctx, const struct ndp_device *d, const uint8_t hash[32], const uint8_t seal[32])
{
    (void)ctx;
    if (component_device(d)) return 1;
    if(ndp_device_nonpci(d)) return ndis_installed_nonpci?ndis_installed_nonpci(d,NULL):0;
    const struct pci_func *f = adapter(d);
    return f && ndis_qualified_package && ndis_qualified_package(hash, f, seal) ? 1 : 0;
}
static int driver_snapshot(struct process *p,struct security_subject *service,struct trap_frame *tf)
{
    if(!security_system(p) || security_role(p)!=CIUKI_SECURITY_ROLE_REGISTRY) return -EPERM;
    struct nds_request r;
    int e=copy_from_user(&r,tf->ecx,sizeof(r));if(e) return e;
    if(r.version!=1 || r.size!=sizeof(r) || r.reserved0 || r.uid || r.reserved[0] || r.reserved[1] ||
       r.reserved[2] || r.reserved[3]) return -EINVAL;
    if(NDS_RECOVERY_ACTION(r.action)) {
        if(r.endpoint || r.generation || r.flags || r.manifest || r.manifest_bytes || r.sources ||
           r.source_bytes || r.root || r.root_bytes || r.which || r.name[0] ||
           (r.action==NDS_RECOVER_OPEN && (r.token_lo || r.token_hi)) ||
           (r.action!=NDS_RECOVER_READ && (r.offset || r.buffer || r.bytes))) return -EINVAL;
        uint32_t bytes=r.bytes;void *data=0;bool opened=false;
        if(r.action==NDS_RECOVER_READ) {
            if(!bytes || bytes>NDS_PAGE) return -EINVAL;
            data=buffer_alloc(bytes);if(!data) return -ENOMEM;
        }
        e=sysvc_pack_registry_recovery(service,&r,data);opened=!e && r.action==NDS_RECOVER_OPEN;
        if(!e && r.action==NDS_RECOVER_FINISH && ndis_installed_schedule) ndis_installed_schedule();
        if(r.action==NDS_RECOVER_FINISH || r.action==NDS_RECOVER_CLOSE) pack_release_end();
        if(!e && data && r.bytes) e=copy_to_user(r.buffer,data,r.bytes);
        if(!e) e=copy_to_user(tf->ecx,&r,sizeof(r));
        if(e && opened) { r.action=NDS_RECOVER_CLOSE;(void)sysvc_pack_registry_recovery(service,&r,0); }
        buffer_free(data,bytes);return e;
    }
    if(!r.generation) return -EINVAL;
    struct security_subject *peer=0;
    e=security_subject_acquire_endpoint(p,r.endpoint,r.generation,&peer);if(e) return e;
    e=security_subject_check(peer,(CIUKI_SECURITY_SERVICE_REGISTRY<<16)|1,0);
    if(!e && !sysvc_admin(peer)) e=-EPERM;
    struct ndp_manifest *m=0;char (*sources)[192]=0;void *data=0;size_t record=0;
    uint32_t allocated=r.bytes;bool opened=false;
    if(!e && r.action==NDS_OPEN) {
        if(r.token_lo || r.token_hi || r.which || r.offset || r.buffer || r.bytes || r.name[0] ||
           (r.flags!=0 && r.flags!=NDS_REMOVE)) e=-EINVAL;
        char root[256];struct ndp_removal_v2 device;
        memset(root,0,sizeof(root));memset(&device,0,sizeof(device));
        /* fx-ndis round 28: a removal names the devnode (function + kind).
         * Round 32: or, as struct ndp_removal_v2, the package itself; a v1
         * record is carried as version 1 with both names empty. */
        if(!e && r.flags==NDS_REMOVE) {
            if(r.root || r.root_bytes || r.sources || r.source_bytes ||
               (r.manifest_bytes!=sizeof(device.devnode) && r.manifest_bytes!=sizeof(device))) e=-EINVAL;
            else if(r.manifest_bytes==sizeof(device.devnode)) {
                e=copy_from_user(&device.devnode,r.manifest,sizeof(device.devnode));
                device.version=1;device.size=sizeof(device);
            } else e=copy_from_user(&device,r.manifest,sizeof(device));
            if(!e && (!ndp_removal_kind(device.devnode.kind) || device.size!=sizeof(device) ||
                      (device.version!=1 && !ndp_removal_v2_valid(&device)) ||
                      (device.version==1 && r.manifest_bytes!=sizeof(device.devnode)))) e=-EINVAL;
        } else if(!e) {
            if(!ndp_manifest_extent(r.manifest_bytes) ||
               !r.source_bytes || r.source_bytes%192 || r.source_bytes>NDP_FILES*192 ||
               r.root_bytes<2 || r.root_bytes>sizeof(root)) e=-EINVAL;
            /* fx-ndis round 14/15: a record of its own length (NDP v9). */
            if(!e) { record=r.manifest_bytes<sizeof(*m)?sizeof(*m):r.manifest_bytes;
                     m=fs_contig_alloc(record);sources=fs_contig_alloc(r.source_bytes);if(!m || !sources) e=-ENOMEM; }
            if(!e) { memset(m,0,sizeof(*m));e=copy_from_user(m,r.manifest,r.manifest_bytes); }
            if(!e && (!ndp_manifest_valid(m) || m->size!=r.manifest_bytes || r.source_bytes!=m->file_count*192)) e=-EINVAL;
            if(!e) e=copy_from_user(sources,r.sources,r.source_bytes);
            if(!e) e=copy_from_user(root,r.root,r.root_bytes);
            if(!e && (root[0]!='/' || root[r.root_bytes-1] || strlen(root)+1!=r.root_bytes)) e=-EINVAL;
        }
        /* Pin the initiating process's own namespace before any source read can
         * sleep. Neither REGISTRY's cwd nor a caller-supplied uid is authority. */
        void *cwd=0;void (*release)(void *)=0;
        if(!e && m) {
            struct process *origin=proc_find(security_subject_pid(peer));
            if(!origin || !security_process_live(origin) || !security_subject_matches(peer,origin) ||
               security_process_generation(origin)!=security_subject_process_generation(peer) ||
               !origin->cwd || !origin->cwd_retain || !origin->cwd_release) e=-ESRCH;
            else { cwd=origin->cwd;release=origin->cwd_release;origin->cwd_retain(cwd); }
        }
        struct pack_caller caller={.s=peer,.root=root,.cwd=cwd};
        struct sysvc_pack_ops ops={&caller,pack_open,pack_present,pack_busy,pack_qualified,pack_stop,pack_busy_devnode,0};   /* round 33: OPEN releases nothing */
        if(!e) { e=sysvc_pack_snapshot_open(service,peer,&ops,m,m?0:&device,(const char (*)[192])sources,&r);opened=!e; }
        if(cwd) release(cwd);
    } else if(!e && r.action==NDS_COMPANION) {
        /* fx-ndis round 33 (agent D, lead decision 5): the companion package
         * of the open installation snapshot, read as OPEN reads a package. */
        char root[256];memset(root,0,sizeof(root));
        if((r.flags && r.flags!=NDS_OLD2) || r.which || r.offset || r.buffer || r.bytes || r.name[0] || !ndp_manifest_extent(r.manifest_bytes) ||
           !r.source_bytes || r.source_bytes%192 || r.source_bytes>NDP_FILES*192 || r.root_bytes<2 || r.root_bytes>sizeof(root)) e=-EINVAL;
        if(!e) { record=r.manifest_bytes<sizeof(*m)?sizeof(*m):r.manifest_bytes;
                 m=fs_contig_alloc(record);sources=fs_contig_alloc(r.source_bytes);if(!m || !sources) e=-ENOMEM; }
        if(!e) { memset(m,0,sizeof(*m));e=copy_from_user(m,r.manifest,r.manifest_bytes); }
        if(!e && (!ndp_manifest_valid(m) || m->size!=r.manifest_bytes || r.source_bytes!=m->file_count*192)) e=-EINVAL;
        if(!e) e=copy_from_user(sources,r.sources,r.source_bytes);
        if(!e) e=copy_from_user(root,r.root,r.root_bytes);
        if(!e && (root[0]!='/' || root[r.root_bytes-1] || strlen(root)+1!=r.root_bytes)) e=-EINVAL;
        void *cwd=0;void (*release)(void *)=0;
        if(!e) {
            struct process *origin=proc_find(security_subject_pid(peer));
            if(!origin || !security_process_live(origin) || !security_subject_matches(peer,origin) ||
               security_process_generation(origin)!=security_subject_process_generation(peer) ||
               !origin->cwd || !origin->cwd_retain || !origin->cwd_release) e=-ESRCH;
            else { cwd=origin->cwd;release=origin->cwd_release;origin->cwd_retain(cwd); }
        }
        struct pack_caller caller={.s=peer,.root=root,.cwd=cwd};
        struct sysvc_pack_ops ops={&caller,pack_open,pack_present,pack_busy,pack_qualified,pack_stop,pack_busy_devnode,0};
        if(!e) e=sysvc_pack_snapshot_companion(service,peer,&ops,m,(const char (*)[192])sources,&r);
        if(cwd) release(cwd);
    } else if(!e && (r.action==NDS_CHECKPOINT || r.action==NDS_SEAL)) {
        if((r.action==NDS_SEAL?(r.flags&~(NDS_LIVE|NDS_CLASS)):r.flags) || r.manifest || r.sources || r.source_bytes || r.root || r.root_bytes || r.which || r.name[0] ||
           (r.action==NDS_SEAL && (r.manifest_bytes || r.offset || r.buffer || r.bytes))) e=-EINVAL;
        if(!e && r.action==NDS_CHECKPOINT) {
            if(!r.bytes || r.bytes>NDS_PAGE) e=-EINVAL;
            if(!e) { data=buffer_alloc(r.bytes);if(!data) e=-ENOMEM; }
            if(!e) e=copy_from_user(data,r.buffer,r.bytes);
            if(!e) e=sysvc_pack_checkpoint(service,peer,&r,data);
        } else if(!e) e=sysvc_pack_checkpoint_seal(service,peer,&r);
    } else if(!e && (r.action==NDS_APPLY || r.action==NDS_COMMIT || r.action==NDS_FINISH)) {
        if(r.flags || r.manifest || r.manifest_bytes || r.sources || r.source_bytes || r.root || r.root_bytes ||
           r.which || r.offset || r.buffer || r.bytes || r.name[0]) e=-EINVAL;
        struct sysvc_pack_ops ops={0,0,pack_present,pack_busy,pack_qualified,pack_stop,pack_busy_devnode,pack_release_hosts};
        if(!e) e=sysvc_pack_live(service,peer,&ops,&r);
        if(!e && r.action==NDS_FINISH && ndis_installed_schedule) ndis_installed_schedule();
        if(e || r.action==NDS_FINISH) pack_release_end();   /* round 33: the transaction ended (or will be recovered) */
    } else if(!e && (r.action==NDS_READ || r.action==NDS_CLOSE)) {
        if(r.flags || r.manifest || r.manifest_bytes || r.sources || r.source_bytes || r.root || r.root_bytes ||
           (r.action==NDS_CLOSE && (r.which || r.offset || r.buffer || r.bytes || r.name[0]))) e=-EINVAL;
        if(!e && r.action==NDS_READ) {
            if(!r.bytes || r.bytes>NDS_PAGE) e=-EINVAL;
            if(!e) { data=buffer_alloc(r.bytes);if(!data) e=-ENOMEM; }
            if(!e) e=sysvc_pack_snapshot_read(service,peer,&r,data);
            if(!e && r.bytes) e=copy_to_user(r.buffer,data,r.bytes);
        } else if(!e) { e=sysvc_pack_snapshot_close(service,peer,&r);pack_release_end(); }
    } else if(!e) e=-EINVAL;
    if(!e) e=copy_to_user(tf->ecx,&r,sizeof(r));
    if(e && opened) (void)sysvc_pack_snapshot_close(service,peer,&r);
    buffer_free(data,allocated);if(m) fs_contig_free(m,record);
    if(sources) fs_contig_free(sources,r.source_bytes);
    security_subject_put(peer);return e;
}
static int driver_pack(struct process *p, struct security_subject *s, struct trap_frame *tf)
{
    if(tf->edx==sizeof(struct nds_request)) return driver_snapshot(p,s,tf);
    struct ciuki_driver_pack_job *r = kzalloc(sizeof(*r));
    if (!r) return -ENOMEM;
    int e = tf->edx != sizeof(*r) ? -EINVAL : copy_from_user(r, tf->ecx, sizeof(*r));
    if (!e && (r->version != CIUKI_DRIVER_PACK_JOB_VERSION || r->size != sizeof(*r) || r->reserved)) e = -EINVAL;
    r->root[sizeof(r->root) - 1] = 0;
    struct pack_caller caller = { .p=p, .s=s, .root=r->root };
    struct sysvc_pack_ops ops = { &caller, pack_open, pack_present, pack_busy, pack_qualified, pack_stop, pack_busy_devnode, pack_release_hosts };
    struct ndp_manifest *m = 0; char (*sources)[192] = 0; size_t record = 0;
    if (!e && r->action == CIUKI_DRIVER_PACK_INSTALL) {
        if (!ndp_manifest_extent(r->manifest_bytes) || !r->source_bytes || r->source_bytes % CIUKI_DRIVER_PACK_SOURCE_BYTES ||
            r->source_bytes > CIUKI_DRIVER_PACK_FILES * CIUKI_DRIVER_PACK_SOURCE_BYTES || r->root[0] != '/') e = -EINVAL;
        if (!e) { record = r->manifest_bytes < sizeof(*m) ? sizeof(*m) : r->manifest_bytes;
                  m = fs_contig_alloc(record); sources = fs_contig_alloc(r->source_bytes); if (!m || !sources) e = -ENOMEM; }
        if (!e) { memset(m, 0, sizeof(*m)); e = copy_from_user(m, r->manifest, r->manifest_bytes); }
        if (!e && m->size != r->manifest_bytes) e = -EINVAL;
        if (!e) e = copy_from_user(sources, r->sources, r->source_bytes);
        if (!e && r->source_bytes != m->file_count * CIUKI_DRIVER_PACK_SOURCE_BYTES) e = -EINVAL;
        if (!e) {
            e = sysvc_pack_install(s, &ops, m, (const char (*)[192])sources, r->reason);
            if(!e && m->enabled && ndis_installed_schedule) ndis_installed_schedule();
        }
        else memcpy(r->reason, "Invalid or unauthorized package plan.", 38);
    } else if (!e && r->action == CIUKI_DRIVER_PACK_REMOVE) {
        if (r->manifest || r->manifest_bytes || r->sources || r->source_bytes || r->root[0]) e = -EINVAL;
        struct ndp_device d = { r->bus, r->slot, r->function, r->vendor, r->device, r->sub_vendor, r->sub_device, r->revision };
        if (!e) e = sysvc_pack_remove(s, &ops, &d, r->reason);
    } else if (!e) e = -EINVAL;
    pack_release_end();   /* fx-ndis round 33: the hosts compare their components with what is installed now */
    if (m) fs_contig_free(m, record);
    if (sources) fs_contig_free(sources, r->source_bytes);
    /* The reason travels with a failure too; the result is the call's. */
    if (e != -EFAULT && tf->edx == sizeof(*r)) {
        int copied = copy_to_user(tf->ecx + __builtin_offsetof(struct ciuki_driver_pack_job, reason), r->reason, sizeof(r->reason));
        if (!e) e = copied;
    }
    kfree(r);
    return e;
}

/* ---- System File Checker restore (Win98 Sfc.exe "Restore file") ---- */
struct sfc_work {
    struct vfs_table t;
    unsigned drive;
    bool table;
    char target[FS_PATH_BYTES], temp[FS_PATH_BYTES], backup[FS_PATH_BYTES], scratch[FS_PATH_BYTES];
    char line[400];
    uint8_t buffer[4096];
};
static int hex_digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static bool fold_equal(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y) return false;
        a++; b++;
    }
    return !*a && !*b;
}
/* "sha256 size path" (sfc.c's format): a later line replaces an earlier one. */
static bool sfc_line(const char *line, const char *path, uint8_t hash[32], uint32_t *size)
{
    if (line[0] == ';' || !line[0]) return false;
    for (unsigned i = 0; i < 64; i++) if (hex_digit(line[i]) < 0) return false;
    if (line[64] != ' ') return false;
    uint64_t n = 0; const char *p = line + 65;
    if (*p < '0' || *p > '9') return false;
    while (*p >= '0' && *p <= '9') { n = n * 10 + (uint64_t)(*p - '0'); if (n > UINT32_MAX) return false; p++; }
    if (*p != ' ' || !fold_equal(p + 1, path)) return false;
    for (unsigned i = 0; i < 32; i++) hash[i] = (uint8_t)(hex_digit(line[2 * i]) << 4 | hex_digit(line[2 * i + 1]));
    *size = (uint32_t)n;
    return true;
}
static int sfc_baseline(struct sfc_work *w, const char *path, uint8_t hash[32], uint32_t *size)
{
    int e = sysvc_folder_path(w->scratch, w->drive, FOLDER_ID_SYSTEM, "SFC.LST", 0);
    int fd = e ? e : vfs_open(&w->t, w->scratch, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd == -FS_ENOTDIR ? -ENOENT : sysvc_error(fd);
    bool found = false, overlong = false; size_t used = 0;
    for (;;) {
        size_t got = 0;
        e = sysvc_error(vfs_read(&w->t, fd, w->buffer, sizeof(w->buffer), &got));
        if (e) break;
        for (size_t i = 0; i <= got; i++) {
            bool end = i == got;
            if (end && got) break;            /* more to read */
            char c = end ? '\n' : (char)w->buffer[i];
            if (c == '\r') continue;
            if (c != '\n') { if (used + 1 < sizeof(w->line)) w->line[used++] = c; else overlong = true; continue; }
            w->line[used] = 0;
            if (!overlong && sfc_line(w->line, path, hash, size)) found = true;
            used = 0; overlong = false;
        }
        if (!got) break;
    }
    int closed = sysvc_error(vfs_close(&w->t, fd));
    if (!e) e = closed;
    return e ? e : found ? 0 : -ENOENT;
}
static int sfc_copy(struct sfc_work *w, const char *from, const char *to)
{
    int in = vfs_open(&w->t, from, VFS_READ, VFS_DENY_WRITE, 0);
    if (in < 0) return sysvc_error(in);
    int out = vfs_open(&w->t, to, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0), e = out < 0 ? sysvc_error(out) : 0;
    while (!e) {
        size_t got = 0, done = 0;
        e = sysvc_error(vfs_read(&w->t, in, w->buffer, sizeof(w->buffer), &got));
        if (e || !got) break;
        e = sysvc_error(vfs_write(&w->t, out, w->buffer, got, &done));
        if (!e && done != got) e = -EIO;
    }
    if (out >= 0) { if (!e) e = sysvc_error(vfs_commit(&w->t, out)); int c = sysvc_error(vfs_close(&w->t, out)); if (!e) e = c; }
    int c = sysvc_error(vfs_close(&w->t, in));
    return e ? e : c;
}
static bool sfc_path_valid(const char *path, size_t cap)
{
    size_t n = 0;
    while (n < cap && path[n]) n++;
    if (n == cap || n < 2 || path[0] != '/' || path[n - 1] == '/') return false;
    for (size_t i = 0; i < n; i++) {
        if (path[i] == '\\' || (unsigned char)path[i] < 32) return false;
        if (path[i] == '/' && (path[i + 1] == '/' || (path[i + 1] == '.' && (path[i + 2] == '/' || !path[i + 2] ||
            (path[i + 2] == '.' && (path[i + 3] == '/' || !path[i + 3])))))) return false;
    }
    return true;
}
static int sfc_restore(struct process *p, struct security_subject *s, const struct ciuki_sfc_restore *r)
{
    const struct ciuki_credential *c = security_subject_credential(s);
    if (!sysvc_admin(s)) return -EPERM;
    size_t source = 0;
    while (source < sizeof(r->source) && r->source[source]) source++;
    if (!sfc_path_valid(r->path, sizeof(r->path)) || r->source[0] != '/' || source == sizeof(r->source) ||
        !p || !p->cwd) return -EINVAL;
    struct sfc_work *w = fs_contig_alloc(sizeof(*w));
    if (!w) return -ENOMEM;
    uint8_t expected[32], digest[32]; uint32_t size = 0;
    int e = sysvc_table(&w->t, 0, &w->drive);
    if (!e) { w->table = true; e = sfc_baseline(w, r->path, expected, &size); }
    /* The original, read as the caller from its folder (a CD, a share). */
    struct ciuki_file f = { 0 }; bool open = false;
    if (!e) {
        size_t a = strlen(r->source), b = strlen(r->path);
        if (a + b + 1 > sizeof(w->scratch)) e = -ENAMETOOLONG;
        else {
            memcpy(w->scratch, r->source, a);
            if (a == 1) a = 0; /* "/" + "/System/..." */
            memcpy(w->scratch + a, r->path, b + 1);
            e = file_image_open_as(p->cwd, s, w->scratch, true, &f);
            open = !e;
        }
    }
    if (!e && f.bytes != size) e = -EILSEQ;
    if (!e) {
        struct sha256_ctx hash; sha256_init(&hash);
        for (uint32_t at = 0; !e && at < f.bytes;) {
            uint32_t want = f.bytes - at < sizeof(w->buffer) ? f.bytes - at : (uint32_t)sizeof(w->buffer);
            e = f.read(f.cookie, at, w->buffer, want);
            if (!e) { sha256_update(&hash, w->buffer, want); at += want; }
        }
        sha256_final(&hash, digest);
        if (!e && memcmp(digest, expected, 32)) e = -EILSEQ;
    }
    if (!e) e = sysvc_path(w->target, w->drive, r->path, 0, 0);
    /* The current file goes to Helpdesk\SFC first (Win98 SFC's backup). */
    struct fat_entry entry;
    if (!e && !vfs_stat(&w->t, w->target, &entry)) {
        const char *base = r->path;
        for (const char *q = r->path; *q; q++) if (*q == '/') base = q + 1;
        /* fx-folderids: Helpdesk is a child of the SYSTEM folder (ID 45). */
        static const char *const folders[] = { "Helpdesk", "Helpdesk/SFC" };
        for (unsigned i = 0; !e && i < 2; i++) {
            e = sysvc_folder_path(w->scratch, w->drive, FOLDER_ID_SYSTEM, folders[i], 0);
            if (!e) { int m = vfs_mkdir(&w->t, w->scratch, 0); if (m && m != -FS_EEXIST) e = sysvc_error(m); }
        }
        if (!e) e = sysvc_folder_path(w->backup, w->drive, FOLDER_ID_SYSTEM, "Helpdesk/SFC", base);
        if (!e) { int d = vfs_delete(&w->t, w->backup); if (d && d != -FS_ENOENT) e = sysvc_error(d); }
        if (!e) e = sfc_copy(w, w->target, w->backup);
    }
    /* The verified bytes into <path>.sfn, then one replacing rename. */
    if (!e) {
        size_t n = strlen(w->target);
        if (n + 5 > sizeof(w->temp)) e = -ENAMETOOLONG;
        else { memcpy(w->temp, w->target, n); memcpy(w->temp + n, ".sfn", 5); }
    }
    int fd = e ? e : vfs_open(&w->t, w->temp, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0);
    if (!e && fd < 0) e = sysvc_error(fd);
    if (fd >= 0) {
        for (uint32_t at = 0; !e && at < f.bytes;) {
            uint32_t want = f.bytes - at < sizeof(w->buffer) ? f.bytes - at : (uint32_t)sizeof(w->buffer);
            size_t done = 0;
            e = f.read(f.cookie, at, w->buffer, want);
            if (!e) e = sysvc_error(vfs_write(&w->t, fd, w->buffer, want, &done));
            if (!e && done != want) e = -EIO;
            at += want;
        }
        if (!e) e = sysvc_error(vfs_commit(&w->t, fd));
        int closed = sysvc_error(vfs_close(&w->t, fd));
        if (!e) e = closed;
        if (!e) {
            struct px_namespace *space = ((struct px_node *)p->cwd)->space;
            size_t n = strlen(r->path);
            memcpy(w->scratch, r->path, n); memcpy(w->scratch + n, ".sfn", 5);
            vfs_lock(space->vfs, 0);
            e = px_rename_locked(space, space->root, w->scratch, r->path);
            vfs_unlock(space->vfs);
        }
        if (e) (void)vfs_delete(&w->t, w->temp);
        else (void)vfs_flush_drive(&w->t, w->drive);
    }
    if (open && f.close) f.close(f.cookie);
    if (w->table) vfs_table_destroy(&w->t);
    fs_contig_free(w, sizeof(*w));
    klog("[sysvc] sfc restore uid=%u path=%s result=%d", c ? c->uid : 0, r->path, e);
    return e;
}
static int sfc_call(struct process *p, struct security_subject *s, struct trap_frame *tf)
{
    struct ciuki_sfc_restore *r = kzalloc(sizeof(*r));
    if (!r) return -ENOMEM;
    int e = tf->edx != sizeof(*r) ? -EINVAL : copy_from_user(r, tf->ecx, sizeof(*r));
    if (!e && (r->version != CIUKI_SFC_RESTORE_VERSION || r->size != sizeof(*r) || r->reserved[0] || r->reserved[1])) e = -EINVAL;
    if (!e) e = sfc_restore(p, s, r);
    kfree(r);
    return e;
}

#include "syscalls_components.inc"

/* ---- fx-ota: CiukiOS update packages (fs/update.c, fs/update_boot.c) ---- */
#include <ciuki/update.h>
#include <ciuki/update_feed.h>
#include <ciuki/bootstat.h>
#include <ciuki/clock.h>   /* fx-updatedist round 3: the feed's expiry against the kernel clock */
#include "../fs/native_executor.h"
#pragma weak nl_exec_trial
#pragma weak nl_exec_request_write
/* fx-layout-exec: a migrated volume whose journal is kept (the trial). */
static int layout_request(struct vfs_table *t, unsigned drive, unsigned action)
{
    struct nl_exec_request q = { .action = action };
    return nl_exec_request_write ? nl_exec_request_write(t, drive, &q) : -ENOSYS;
}
static int package_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{
    struct ciuki_file *f = ctx;
    if (at > f->bytes || n > f->bytes - at) return -EINVAL;
    return f->read(f->cookie, at, buf, n);
}
static void update_say(struct ciuki_update_job *r, const char *text)
{
    size_t n = strlen(text); if (n >= sizeof(r->reason)) n = sizeof(r->reason) - 1;
    memcpy(r->reason, text, n); r->reason[n] = 0;
}
static struct ciuki_update_job update_view;
static bool update_busy, update_cached;
/* fx-updatedist round 7 (review r6 finding 4): op UPDATE_CACHE INFO and
 * READ only read, so they take this reader flag, which op UPDATE STATUS
 * never reports as busy; one reader at a time, never beside a writer (an
 * action holding update_busy waits for the reader, update_readers_gone). */
static bool update_reading;
#ifndef update_flag_sleep
#define update_flag_sleep task_sleep_ms     /* the host test counts the sleeps */
#endif
#define UPDATE_INFO_WAIT_MS 2000u
/* A writer that took update_busy waits up to ms for the reader to finish
 * (10 ms sleeps): true when no reader holds the files. The reader sets its
 * flag before it looks at update_busy and the writer the reverse, both
 * sequentially consistent, so at least one of them sees the other. */
static bool update_readers_gone(unsigned ms)
{
    for (unsigned waited = 0; __atomic_load_n(&update_reading, __ATOMIC_SEQ_CST); waited += 10u) {
        if (waited >= ms) return false;
        update_flag_sleep(10u);
    }
    return true;
}
/* The writer's flag: taken at once or EBUSY (false); then the reader, if
 * any, finishes first (up to ms), or the flag is given back (false). */
static bool update_write_take(unsigned ms)
{
    if (__atomic_exchange_n(&update_busy, true, __ATOMIC_SEQ_CST)) return false;
    if (update_readers_gone(ms)) return true;
    __atomic_store_n(&update_busy, false, __ATOMIC_RELEASE);
    return false;
}
static void update_view_progress(unsigned phase,unsigned done,unsigned total)
{
    update_view.phase=phase;
    update_view.progress=total ? (uint32_t)((uint64_t)done*100u/total) : 0;
}
static void update_view_metadata(const struct update_header *h)
{
    memcpy(update_view.title,h->title,sizeof(update_view.title));
    memcpy(update_view.components,h->components,sizeof(update_view.components));
    memcpy(update_view.pending_version,h->version,sizeof(update_view.pending_version));
    memcpy(update_view.target,h->target_identity,sizeof(h->target_identity));
    update_view.pending_files=h->files; update_view.restart_files=h->restart_files;
}
static int update_try_live(struct vfs_table *t,unsigned drive,struct ciuki_update_job *r)
{
    struct update_result result;
    int e=update_live_apply(t,drive,&result,update_view.in_use);
    if(e==-EBUSY) {
        update_view.phase=CIUKI_UPDATE_PHASE_PENDING;
        update_say(r,update_view.in_use[0] ? "close the listed programs and retry, or restart later" :
                   "waiting for the user's restart decision");
        return 0;
    }
    if(!e) {
        /* A live-only set does not need a trial boot. Count the installation
         * and retain its rollback set as the known-good current version. */
        int status=bootstat_update_arm(BOOTSTAT_UPDATE_DEFAULT_LIMIT,true,true);
        if(!status)status=bootstat_update_settle(true);
        update_view.flags|=CIUKI_UPDATE_FLAG_LIVE;
        update_view.phase=CIUKI_UPDATE_PHASE_DONE; update_view.progress=100;
        update_say(r,status ? "applied live; boot-status bookkeeping could not be saved" : "applied live; no restart is needed");
    } else update_say(r,result.rolled_back ? "installation failed; the previous version was restored" :
                         "installation failed; startup recovery may be needed");
    return sysvc_error(e);
}
/* fx-updatedist round 3: the opened package lies inside the update download
 * cache (px_update_cache_member, by resolved object). */
static bool update_cache_file(struct process *p, const struct ciuki_file *f)
{
    const struct file_description *d = f ? f->cookie : 0;
    const struct px_node *cwd = p ? p->cwd : 0;
    if (!d || !d->node || !cwd || !cwd->space) return false;
    struct vfs *v = cwd->space->vfs;
    vfs_lock(v, 0);
    bool inside = px_update_cache_member(d->node);
    vfs_unlock(v);
    return inside;
}
/* fx-updatedist round 7: the admitted download read through the kernel's
 * own table (t, which outlives the staging), deny-write as the caller's
 * stream (file_stream_open_as) is: no writer changes it during the checks. */
struct cached_package { struct vfs_table *t; int fd; uint32_t bytes; };
static int cached_package_read(void *cookie, uint32_t at, void *buf, uint32_t n)
{
    struct cached_package *c = cookie;
    if (at > c->bytes || n > c->bytes - at) return -EINVAL;
    uint64_t position = 0; size_t got = 0;
    int e = vfs_seek(c->t, c->fd, at, VFS_SEEK_SET, &position);
    if (!e && position != at) e = -EIO;
    if (!e) e = vfs_read(c->t, c->fd, buf, n, &got);
    if (!e && got != n) e = -EIO;
    return sysvc_error(e);
}
static void cached_package_close(void *cookie)
{
    struct cached_package *c = cookie;
    (void)vfs_close(c->t, c->fd);
    kfree(c);
}
static int cached_package_open(struct vfs_table *t, unsigned drive, struct ciuki_file *out)
{
    *out = (struct ciuki_file){0};
    char path[FS_PATH_BYTES];
    size_t n = strlen(UPDATE_CACHE_PACKAGE);
    if (n + 3 > sizeof(path)) return -ENAMETOOLONG;
    path[0] = (char)('A' + drive); path[1] = ':'; memcpy(path + 2, UPDATE_CACHE_PACKAGE, n + 1);
    struct cached_package *c = kzalloc(sizeof(*c));
    if (!c) return -ENOMEM;
    c->t = t;
    /* Opened first (deny-write), then measured: the size is the held file's. */
    c->fd = vfs_open(t, path, VFS_READ, VFS_DENY_WRITE, 0);
    int e = c->fd < 0 ? (c->fd == -EISDIR ? -EIO : c->fd) : 0;
    struct fat_entry ent;
    if (!e) e = vfs_stat(t, path, &ent);
    if (!e && (ent.attr & FAT_ATTR_DIR)) e = -EIO;
    if (e) { if (c->fd >= 0) (void)vfs_close(t, c->fd); kfree(c); return sysvc_error(e); }
    c->bytes = ent.size;
    *out = (struct ciuki_file){ c, c->bytes, cached_package_read, cached_package_close };
    return 0;
}
/* cached: op UPDATE_CACHE STAGE of the download (update_cache_stage), after
 * its admission; op UPDATE STAGE (13) refuses any package inside the cache. */
static int update_job(struct process *p, struct security_subject *s, struct ciuki_update_job *r, bool cached)
{
    const struct ciuki_credential *c = security_subject_credential(s);
    if (r->action!=CIUKI_UPDATE_STATUS && !sysvc_admin(s)) return -EPERM;
    if(r->action==CIUKI_UPDATE_STATUS && (__atomic_load_n(&update_busy,__ATOMIC_ACQUIRE) || update_cached)) {
        *r=update_view;
        if(__atomic_load_n(&update_busy,__ATOMIC_ACQUIRE))r->flags|=CIUKI_UPDATE_FLAG_BUSY;
        else {
            struct bootstat_record state; bootstat_update_get(&state);
            r->state=state.update_state; r->fails=state.update_fails; r->generation=state.update_generation;
            const struct update_trial *settings=update_trial_settings ? update_trial_settings() : 0;
            r->flags &= ~CIUKI_UPDATE_FLAG_HELD;
            if(settings && settings->confirm_manual && state.update_state==BOOTSTAT_UPDATE_ARMED)r->flags|=CIUKI_UPDATE_FLAG_HELD;
        }
        r->version=CIUKI_UPDATE_VERSION; r->size=sizeof(*r); r->action=CIUKI_UPDATE_STATUS;
        return 0;
    }
    struct vfs_table *t = fs_contig_alloc(sizeof(*t));
    if (!t) return -ENOMEM;
    unsigned drive = 2;
    int e = sysvc_table(t, 0, &drive);
    bool table = e == 0;                                 /* M1: destroy only what was initialized */
    struct update_status st; memset(&st, 0, sizeof(st));
    struct bootstat_record b; bootstat_update_get(&b);
    if (!e) e = sysvc_error(update_status(t, drive, &st));
    if(!e && r->action!=CIUKI_UPDATE_STATUS) {
        memcpy(update_view.identity,st.identity,sizeof(st.identity));memcpy(update_view.base,st.base,sizeof(st.base));
        if(r->action==CIUKI_UPDATE_RETRY) {
            memcpy(update_view.title,st.title,sizeof(st.title));memcpy(update_view.components,st.components,sizeof(st.components));
            memcpy(update_view.pending_version,st.version,sizeof(st.version));memcpy(update_view.target,st.target,sizeof(st.target));
            update_view.pending_files=st.pending_files;update_view.restart_files=st.restart_files;
        }
    }
    if (!e) switch (r->action) {
    case CIUKI_UPDATE_STATUS:
        update_say(r,update_view.reason[0] ? update_view.reason : st.pending ? "an update is staged for the next start" : "no update staged"); break;
    case CIUKI_UPDATE_STAGE: {
        size_t n = 0;
        while (n < sizeof(r->path) && r->path[n]) n++;
        if (!n || n == sizeof(r->path) || r->path[0] != '/' || !p || !p->cwd) { e = -EINVAL; update_say(r, "the package path must be a native absolute path"); break; }
        struct ciuki_file f = { 0 };
        /* fx-updatedist round 7 (review r6 finding 3): the download cache is
         * POLICY_SECRET (no session opens it), so op UPDATE_CACHE STAGE reads
         * its admitted download through the kernel's table, as SYSTEM; any
         * other package is opened as the caller. */
        e = cached ? cached_package_open(t, drive, &f) : file_stream_open_as(p->cwd, s, r->path, &f);
        if (e) { update_say(r, cached ? "the downloaded update could not be read" : "cannot read the package file as the caller"); break; }
        /* Round 3: the download is staged only through op UPDATE_CACHE STAGE,
         * which first checks that the accepted feed offers it. */
        if (!cached && update_cache_file(p, &f)) {
            if (f.close) f.close(f.cookie);
            e = -EACCES; update_say(r, "the downloaded update is installed from CiukiOS Update, not from its cache folder");
            break;
        }
        struct update_source src = { .ctx = &f, .bytes = f.bytes, .read = package_read };
        char reason[96];
        e = update_stage(t, drive, &src, st.identity, b.update_state == BOOTSTAT_UPDATE_ARMED, reason);
        e = sysvc_error(e);
        update_say(r, reason);
        /* The next version is installed on a settled layout: the journal of
         * a migrated volume is retired at the next start, before the apply. */
        if (!e && nl_exec_trial && nl_exec_trial(t, drive) == 1) (void)layout_request(t, drive, NL_EXEC_FINALIZE);
        if (f.close) f.close(f.cookie);
        if(!e) {
            struct update_status staged;
            e=sysvc_error(update_status(t,drive,&staged));
            if(!e && !staged.layout_migration && (!nl_exec_trial || nl_exec_trial(t,drive)!=1))e=update_try_live(t,drive,r);
            else if(!e) { update_view.phase=CIUKI_UPDATE_PHASE_PENDING; update_say(r,"layout migration pending; restart required"); }
        }
        break;
    }
    case CIUKI_UPDATE_RETRY:
        if(!st.pending) { e=-ENOENT; update_say(r,"no update is pending"); }
        else if(nl_exec_trial && nl_exec_trial(t,drive)==1) { update_say(r,"layout migration pending; restart required"); }
        else e=update_try_live(t,drive,r);
        break;
    case CIUKI_UPDATE_CONFIRM:
        if (b.update_state != BOOTSTAT_UPDATE_ARMED) { update_say(r, "no update is waiting for confirmation"); break; }
        bootstat_hold_completion(false);
        e = sysvc_error(bootstat_update_settle(st.rollback_set));
        update_say(r, e ? "cannot write the boot status" : "confirmed: this version is the known-good one");
        break;
    case CIUKI_UPDATE_CANCEL:
        e = st.recovering ? -EBUSY : sysvc_error(update_cancel(t, drive));
        update_say(r, e ? "cannot remove the staged package" : "the staged package was removed");
        break;
    case CIUKI_UPDATE_ROLLBACK:
        if (nl_exec_trial && nl_exec_trial(t, drive) == 1) {
            /* The previous version cannot read the native layout: the next
             * start first returns every object to its old place (files made
             * since then included), then restores the previous version. */
            e = st.pending ? -EBUSY : sysvc_error(layout_request(t, drive, NL_EXEC_ROLLBACK));
            update_say(r, e == -EBUSY ? "remove the staged package first" : e ? "cannot write the layout request" :
                       "the previous layout and version are restored at the next start");
            break;
        }
        if (!st.rollback_set) { e = -ENOENT; update_say(r, "no previous version is kept"); break; }
        e = sysvc_error(bootstat_update_request_fallback());
        update_say(r, e ? "cannot write the boot status" : "the previous version is restored at the next start");
        break;
    default: e = -EINVAL; update_say(r, "unknown action");
    }
    if (table) { /* refresh the out fields after the action */
        if (!sysvc_error(update_status(t, drive, &st))) {
            memcpy(r->identity, st.identity, sizeof(st.identity)); memcpy(r->base, st.base, sizeof(st.base));
            memcpy(r->target, st.target, sizeof(st.target)); memcpy(r->pending_version, st.version, sizeof(r->pending_version));
            r->pending_files = st.pending_files;
            r->restart_files = st.restart_files;
            memcpy(r->title,st.title,sizeof(r->title)); memcpy(r->components,st.components,sizeof(r->components));
            r->flags = (st.pending || st.recovering ? CIUKI_UPDATE_FLAG_PENDING : 0) | (st.rollback_set ? CIUKI_UPDATE_FLAG_ROLLBACK_SET : 0);
        }
        bootstat_update_get(&b);
        r->state = b.update_state; r->fails = b.update_fails; r->limit = b.update_limit ? b.update_limit : BOOTSTAT_UPDATE_DEFAULT_LIMIT;
        r->generation = b.update_generation;
        if (b.update_flags & BOOTSTAT_UPF_TRIAL) r->flags |= CIUKI_UPDATE_FLAG_TRIAL;
        const struct update_trial *trial = update_trial_settings ? update_trial_settings() : 0;
        if (trial && trial->confirm_manual && b.update_state == BOOTSTAT_UPDATE_ARMED) r->flags |= CIUKI_UPDATE_FLAG_HELD;
        r->sequence=update_view.sequence; r->phase=update_view.phase; r->progress=update_view.progress;
        r->error=update_view.error;
        if(!r->phase && st.rollback_set && !st.pending && !strncmp(st.identity,st.target,UPDATE_HEX))r->phase=CIUKI_UPDATE_PHASE_DONE;
        memcpy(r->in_use,update_view.in_use,sizeof(r->in_use));
        if(r->flags & CIUKI_UPDATE_FLAG_PENDING) {
            r->flags|=CIUKI_UPDATE_FLAG_RESTART;
            if(r->phase!=CIUKI_UPDATE_PHASE_FAILED)r->phase=CIUKI_UPDATE_PHASE_PENDING;
        } else if(update_view.flags & CIUKI_UPDATE_FLAG_LIVE)r->flags|=CIUKI_UPDATE_FLAG_LIVE;
        if(r->action==CIUKI_UPDATE_CANCEL) { r->phase=CIUKI_UPDATE_PHASE_IDLE; r->in_use[0]=0; }
        vfs_table_destroy(t);
    }
    fs_contig_free(t, sizeof(*t));
    klog("[sysvc] update action=%u uid=%u result=%d %s", r->action, c ? c->uid : 0, e, r->reason);
    return e;
}
/* fx-updatedist round 2: the cached download's admission (fs/update_cache.c
 * update_cache_admit), checked while the update flag is held so no cache call
 * can change the download between the check and the staging. */
struct cached_admission { const char *channel, *expected; };
static int64_t update_feed_clock(void);
static int cached_admit(const struct cached_admission *a, struct ciuki_update_job *r)
{
    struct vfs_table *t = fs_contig_alloc(sizeof(*t));
    if (!t) return -ENOMEM;
    unsigned drive = 2;
    int e = sysvc_table(t, 0, &drive);
    bool table = !e;
    struct update_cache_state st; char reason[96]; reason[0] = 0;
    /* Round 4: the accepted feed's expiry by the kernel's clock, as FEED. */
    if (!e) e = sysvc_error(update_cache_admit(t, drive, a->channel, a->expected, update_feed_clock(), &st, reason));
    if (e) update_say(r, reason[0] ? reason : "the downloaded update cannot be installed");
    if (table) vfs_table_destroy(t);
    fs_contig_free(t, sizeof(*t));
    return e;
}
/* One decoded op UPDATE job: administrator check, the update flag, the view
 * the desktop polls, the job and its result. admit (STAGE of the cached
 * download through op UPDATE_CACHE STAGE) runs first, under the flag and
 * before the view is reset: a refusal leaves the view as it was. */
static int update_locked(struct process *p, struct security_subject *s, struct ciuki_update_job *r,
                         const struct cached_admission *admit)
{
    int e = 0;
    bool mutating=r->action!=CIUKI_UPDATE_STATUS;
    if(mutating && !sysvc_admin(s)) { e=-EPERM; update_say(r,"administrator authority required"); }
    bool acquired=false, refused=false;
    if(mutating && !e) {
        acquired=update_write_take(UPDATE_INFO_WAIT_MS);   /* round 7: after the reader, if any */
        if(!acquired) { e=-EBUSY; update_say(r,"another update operation is in progress"); }
        /* A refused admission installs nothing: the view keeps the last
         * installation (the window and STATUS still show it). */
        else if(admit && (e=cached_admit(admit,r))) refused=true;
        else {
            if(r->action==CIUKI_UPDATE_STAGE || r->action==CIUKI_UPDATE_RETRY) {
                uint32_t sequence=update_view.sequence+1;
                memset(&update_view,0,sizeof(update_view)); update_view.sequence=sequence ? sequence : 1;
                memcpy(update_view.title,"CiukiOS Update",14); update_view.phase=CIUKI_UPDATE_PHASE_VERIFY;
            }
            update_progress_observer=update_view_progress;
            update_metadata_observer=update_view_metadata;
        }
    }
    if(!e)e=update_job(p,s,r,admit!=0);
    if(refused) __atomic_store_n(&update_busy,false,__ATOMIC_RELEASE);
    else if(acquired) {
        if(e && !(r->flags & CIUKI_UPDATE_FLAG_PENDING) && update_view.pending_version[0]) {
            memcpy(r->title,update_view.title,sizeof(r->title));memcpy(r->components,update_view.components,sizeof(r->components));
            memcpy(r->pending_version,update_view.pending_version,sizeof(r->pending_version));memcpy(r->target,update_view.target,sizeof(r->target));
        }
        r->sequence=update_view.sequence;
        if(!r->title[0])memcpy(r->title,update_view.title,sizeof(r->title));
        if(!r->components[0])memcpy(r->components,update_view.components,sizeof(r->components));
        if(!r->pending_version[0])memcpy(r->pending_version,update_view.pending_version,sizeof(r->pending_version));
        if(e && !r->reason[0])update_say(r,e==-EPERM ? "administrator authority required" : "update refused");
        if(e) { r->phase=CIUKI_UPDATE_PHASE_FAILED; r->error=e; }
        update_view=*r; update_cached=r->identity[0]!=0;   /* a refused admission: STATUS reads the disk */
        update_progress_observer=0; update_metadata_observer=0;
        __atomic_store_n(&update_busy,false,__ATOMIC_RELEASE);
    }
    if(!mutating && !e && !__atomic_load_n(&update_busy,__ATOMIC_ACQUIRE)) { update_view=*r; update_cached=true; }
    return e;
}
static int update_call(struct process *p, struct security_subject *s, struct trap_frame *tf)
{
    struct ciuki_update_job *r = kzalloc(sizeof(*r));
    if (!r) return -ENOMEM;
    uint32_t bytes=tf->edx;
    int e = bytes!=sizeof(*r) && bytes!=640 ? -EINVAL : copy_from_user(r,tf->ecx,bytes);
    if(!e && !((r->version==CIUKI_UPDATE_VERSION && r->size==sizeof(*r) && bytes==sizeof(*r)) ||
               (r->version==1 && r->size==640 && bytes==640))) e=-EINVAL;
    bool decoded=!e;
    if(decoded) { r->flags=0; memset(r->identity,0,sizeof(*r)-__builtin_offsetof(struct ciuki_update_job,identity)); }
    if(!e)e=update_locked(p,s,r,0);
    if(decoded) {
        if(r->action==CIUKI_UPDATE_STATUS)memset(r->path,0,sizeof(r->path));
        r->version=bytes==640 ? 1u : CIUKI_UPDATE_VERSION; r->size=bytes;
        int back=copy_to_user(tf->ecx,r,bytes); if(!e)e=back;
    }
    kfree(r);
    return e;
}

/* fx-updatedist: the download cache (fs/update_cache.c; abi.h UPDATE_CACHE).
 * Downloads run for every logged-on administrator or standard user (Windows
 * XP's Automatic Updates downloads as the system for every user). The cache
 * functions admit only the configured channel, feeds signed with the update
 * key (no lower sequence), and at BEGIN only the package (SHA-256, size,
 * name) that the channel's accepted feed offers to this computer, verified
 * when it is complete. Installing stays administrator-only: STAGE checks the
 * subject here and, under the update flag, that the complete download is the
 * expected package the accepted feed still offers (update_cache_admit), then
 * stages it as op UPDATE STAGE. */
static bool cache_subject(const struct security_subject *s)
{
    if (sysvc_admin(s)) return true;
    const struct ciuki_credential *c = s ? security_subject_credential(s) : 0;
    /* A logged-on session's agent (sysvc_job_run's rule): a service subject
     * without a session has no Automatic Updates of its own. */
    if (!c || !security_subject_live(s) || !c->session_id || c->group_count > CIUKI_SECURITY_GROUP_MAX) return false;
    bool user = false;
    for (unsigned i = 0; i < c->group_count; i++) {
        if (c->groups[i] == CIUKI_GID_GUESTS) return false;
        if (c->groups[i] == CIUKI_GID_USERS) user = true;
    }
    return user;
}
/* Round 3: the kernel's UTC seconds for a feed's expiry, or -1 when its
 * clock is not valid: the TLS layer's rule (sdk/netsurf/port/tls.c
 * ciuki_tls_clock), a qualified real-time source (proc/clock.c source 1:
 * the RTC sample or a time set by an administrator) reading after
 * 2026-01-01. */
static int64_t update_feed_clock(void)
{
    struct clock_seed seed; file_clock_snapshot(&seed);
    struct ciuki_timespec now;
    if (seed.source != 1 || file_clock_now(CLOCK_REALTIME, 0, &now) || now.tv_sec < 1767225600LL || now.tv_sec > 253402300799LL)
        return -1;
    return now.tv_sec;
}
static void cache_say(struct ciuki_update_cache *r, const char *text)
{
    size_t n = strlen(text); if (n >= sizeof(r->reason)) n = sizeof(r->reason) - 1;
    memcpy(r->reason, text, n); r->reason[n] = 0;
}
/* Round 6 (finding 4): INFO reads the cache under the update flag as well,
 * so it never reads a file a cache action is replacing, and may remember a
 * verified FEED.TXT (finding 7). A cache action holds the flag for one
 * call (a 32 KB WRITE, a FEED with its ECDSA check), so INFO waits up to
 * two seconds for it in 10 ms sleeps; an installation holds it longer, and
 * INFO then answers EBUSY ("try again later"). Round 7 (finding 4): INFO
 * and READ take the reader flag (update_reading) instead, so op UPDATE
 * STATUS does not report a read as a busy update; a reader waits while a
 * writer holds update_busy, and a writer waits for the reader. */
static bool update_read_take(unsigned ms)
{
    for (unsigned waited = 0;; waited += 10u) {
        if (!__atomic_load_n(&update_busy, __ATOMIC_SEQ_CST) && !__atomic_exchange_n(&update_reading, true, __ATOMIC_SEQ_CST)) {
            if (!__atomic_load_n(&update_busy, __ATOMIC_SEQ_CST)) return true;
            __atomic_store_n(&update_reading, false, __ATOMIC_RELEASE);
        }
        if (waited >= ms) return false;
        update_flag_sleep(10u);
    }
}
static int update_cache_stage(struct process *p, struct security_subject *s, struct ciuki_update_cache *r)
{
    if (!sysvc_admin(s)) { cache_say(r, "administrator authority required"); return -EPERM; }
    struct ciuki_update_job *job = kzalloc(sizeof(*job));
    if (!job) return -ENOMEM;
    job->version = CIUKI_UPDATE_VERSION; job->size = sizeof(*job); job->action = CIUKI_UPDATE_STAGE;
    memcpy(job->path, UPDATE_CACHE_PACKAGE, sizeof(UPDATE_CACHE_PACKAGE));
    const struct cached_admission admit = { .channel = r->channel, .expected = r->sha256 };
    int e = update_locked(p, s, job, &admit);
    cache_say(r, job->reason[0] ? job->reason : e ? "the downloaded update cannot be installed" : "installed");
    kfree(job);
    return e;
}
static int update_cache_call(struct process *p, struct security_subject *s, struct trap_frame *tf)
{
    struct ciuki_update_cache *r = kzalloc(sizeof(*r));
    if (!r) return -ENOMEM;
    int e = tf->edx != sizeof(*r) ? -EINVAL : copy_from_user(r, tf->ecx, sizeof(*r));
    bool decoded = !e;
    if (!e && (r->version != CIUKI_UPDATE_CACHE_VERSION || r->size != sizeof(*r) || r->action > CIUKI_UPDATE_CACHE_READ)) e = -EINVAL;
    uint32_t given = decoded ? r->sequence : 0;      /* round 4: REPAIR's input, the administrator's sequence; round 6: RESET's floor */
    if (decoded) {
        r->sha256[sizeof(r->sha256) - 1] = 0; r->name[sizeof(r->name) - 1] = 0; r->channel[sizeof(r->channel) - 1] = 0;
        r->flags = 0; r->held = 0; r->sequence = 0; r->error = 0; memset(r->reason, 0, sizeof(r->reason));
    }
    /* Round 7: READ (FEED.TXT, APPLIED.TXT or BASE.TXT for the session that
     * can no longer open them) only reads, like INFO. */
    bool reading = !e && (r->action == CIUKI_UPDATE_CACHE_INFO || r->action == CIUKI_UPDATE_CACHE_READ);
    bool mutating = !e && !reading;
    uint32_t user_data = decoded ? r->data : 0;      /* round 7: READ's destination */
    if (mutating && !cache_subject(s)) { e = -EPERM; cache_say(r, "a logged-on administrator or standard user is required"); }
    /* Round 3: REPAIR gives a damaged record's channel its floor (round 4:
     * recovered, or the administrator's sequence): administrators and SYSTEM
     * only; round 6: so does RESET, which sets it exactly. */
    if (!e && (r->action == CIUKI_UPDATE_CACHE_REPAIR || r->action == CIUKI_UPDATE_CACHE_RESET) && !sysvc_admin(s)) {
        e = -EPERM; cache_say(r, "administrator authority required");
    }
    if (!e && r->action == CIUKI_UPDATE_CACHE_STAGE) {
        /* Round 2: staging takes the update flag itself (update_locked). */
        e = update_cache_stage(p, s, r);
        r->flags = 0; r->total = 0; r->data = 0; r->length = 0; r->error = e;
        const struct ciuki_credential *c = security_subject_credential(s);
        klog("[update] cache action=%u uid=%u result=%d %s", r->action, c ? c->uid : 0, e, r->reason);
        int back = copy_to_user(tf->ecx, r, sizeof(*r));
        kfree(r);
        return e ? e : back;
    }
    if (!e && r->action == CIUKI_UPDATE_CACHE_FEED &&
        (!r->length || r->length > CIUKI_UPDATE_CACHE_FEED_MAX || !r->data || !r->signature_bytes ||
         r->signature_bytes > CIUKI_UPDATE_CACHE_SIGNATURE_MAX)) e = -EINVAL;
    if (!e && r->action == CIUKI_UPDATE_CACHE_WRITE && (r->length > CIUKI_UPDATE_CACHE_DATA_MAX || (r->length && !r->data))) e = -EINVAL;
    if (!e && r->action == CIUKI_UPDATE_CACHE_READ && (!r->length || r->length > CIUKI_UPDATE_CACHE_FEED_MAX || !r->data)) e = -EINVAL;
    bool acquired = false;
    if (mutating && !e) {
        acquired = update_write_take(UPDATE_INFO_WAIT_MS);    /* round 7: after the reader, if any */
        if (!acquired) { e = -EBUSY; cache_say(r, "an update operation is in progress; try again later"); }
    } else if (!e) {
        acquired = update_read_take(UPDATE_INFO_WAIT_MS);     /* round 6: INFO too; round 7: the reader flag */
        if (!acquired) { e = -EBUSY; cache_say(r, "an update operation is in progress; try again later"); }
    }
    uint8_t *data = 0; size_t data_bytes = 0;
    if (!e && r->action == CIUKI_UPDATE_CACHE_FEED) {
        /* The signed message: the domain prefix, then the caller's feed text. */
        data_bytes = UPDATE_FEED_DOMAIN_BYTES + r->length;
        data = buffer_alloc(data_bytes);
        if (!data) e = -ENOMEM;
        else { memcpy(data, UPDATE_FEED_DOMAIN, UPDATE_FEED_DOMAIN_BYTES); e = copy_from_user(data + UPDATE_FEED_DOMAIN_BYTES, r->data, r->length); }
    } else if (!e && r->action == CIUKI_UPDATE_CACHE_WRITE && r->length) {
        data_bytes = r->length;
        data = buffer_alloc(data_bytes);
        e = data ? copy_from_user(data, r->data, r->length) : -ENOMEM;
    } else if (!e && r->action == CIUKI_UPDATE_CACHE_READ) {
        data_bytes = r->length;                        /* round 7: the caller's buffer, filled below */
        data = buffer_alloc(data_bytes);
        if (!data) e = -ENOMEM;
    }
    struct vfs_table *t = e ? 0 : fs_contig_alloc(sizeof(*t));
    if (!e && !t) e = -ENOMEM;
    unsigned drive = 2;
    bool table = false;
    if (!e) { e = sysvc_table(t, 0, &drive); table = !e; }
    struct update_cache_state st; memset(&st, 0, sizeof(st));
    char reason[96]; reason[0] = 0;
    uint32_t read_total = 0; size_t read_got = 0; uint16_t read_date = 0, read_time = 0;
    if (!e) {
        uint32_t sequence = 0;
        switch (r->action) {
        case CIUKI_UPDATE_CACHE_INFO: e = update_cache_info(t, drive, r->channel, &st); break;
        case CIUKI_UPDATE_CACHE_READ:                          /* round 7 (finding 3) */
            e = update_cache_read(t, drive, r->name, data, data_bytes, &read_total, &read_got, &read_date, &read_time);
            break;
        case CIUKI_UPDATE_CACHE_FEED:
            e = update_cache_feed(t, drive, data, data_bytes, r->signature, r->signature_bytes, r->channel, update_feed_clock(),
                                  &sequence, reason);
            (void)update_cache_info(t, drive, r->channel, &st);
            break;
        case CIUKI_UPDATE_CACHE_BEGIN: e = update_cache_begin(t, drive, r->channel, r->sha256, r->total, r->name, &st, reason); break;
        case CIUKI_UPDATE_CACHE_WRITE: e = update_cache_write(t, drive, r->offset, data, r->length, &st, reason); break;
        case CIUKI_UPDATE_CACHE_REPAIR:
            e = update_cache_repair(t, drive, r->channel, given, reason);
            (void)update_cache_info(t, drive, r->channel, &st);
            break;
        case CIUKI_UPDATE_CACHE_RESET:                         /* round 6 (finding 2) */
            e = update_cache_reset(t, drive, r->channel, given, reason);
            (void)update_cache_info(t, drive, r->channel, &st);
            break;
        default:
            e = update_cache_clear(t, drive, sysvc_admin(s), reason);
            (void)update_cache_info(t, drive, r->channel, &st);
            break;
        }
        e = sysvc_error(e);
    }
    if (table) vfs_table_destroy(t);
    if (t) fs_contig_free(t, sizeof(*t));
    /* Round 7: READ's bytes go to the caller's buffer (never more than it gave). */
    if (!e && r->action == CIUKI_UPDATE_CACHE_READ && read_got) e = copy_to_user(user_data, data, (uint32_t)read_got);
    buffer_free(data, data_bytes);
    if (acquired && reading) __atomic_store_n(&update_reading, false, __ATOMIC_RELEASE);
    else if (acquired) __atomic_store_n(&update_busy, false, __ATOMIC_RELEASE);
    if (decoded) {
        if (reason[0]) cache_say(r, reason);
        r->flags = (st.selected ? CIUKI_UPDATE_CACHE_SELECTED : 0u) | (st.complete ? CIUKI_UPDATE_CACHE_COMPLETE : 0u) |
                   (st.damaged ? CIUKI_UPDATE_CACHE_DAMAGED : 0u) | (st.floor_unknown ? CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN : 0u);
        r->held = st.held; r->sequence = st.sequence;
        if (r->action != CIUKI_UPDATE_CACHE_READ && (st.selected || r->action != CIUKI_UPDATE_CACHE_BEGIN)) {
            r->total = st.total;
            memset(r->sha256, 0, sizeof(r->sha256)); memcpy(r->sha256, st.sha256, sizeof(st.sha256));
            memset(r->name, 0, sizeof(r->name)); memcpy(r->name, st.name, sizeof(st.name));
        }
        if (r->action == CIUKI_UPDATE_CACHE_INFO && !r->channel[0]) memcpy(r->channel, st.channel, sizeof(r->channel));
        if (r->action == CIUKI_UPDATE_CACHE_READ) {
            /* Round 7: total = the file's bytes, held = those copied (at most
             * length), offset = its modification time in UTC seconds (0:
             * unknown; FAT keeps local time, converted as stat() does). */
            int64_t when = 0;
            r->total = e ? 0 : read_total; r->held = e ? 0 : (uint32_t)read_got; r->offset = 0;
            if (!e && (read_date || read_time) && clock_fat_utc(read_date, read_time, &when) && when > 0 && when <= (int64_t)UINT32_MAX)
                r->offset = (uint32_t)when;
        }
        r->error = e;
        r->data = 0; r->length = 0;
        /* One record per feed, selection, clear, refusal and finished
         * download; not one per appended block. */
        if (mutating && (r->action != CIUKI_UPDATE_CACHE_WRITE || e || (r->flags & CIUKI_UPDATE_CACHE_COMPLETE))) {
            const struct ciuki_credential *c = security_subject_credential(s);
            klog("[update] cache action=%u uid=%u result=%d %s", r->action, c ? c->uid : 0, e, r->reason);
        }
        int back = copy_to_user(tf->ecx, r, sizeof(*r));
        if (!e) e = back;
    }
    kfree(r);
    return e;
}


/* ---- sec-sysvc2: SYSTEM jobs and sealed boot settings (fs/sysvc_jobs.c) ---- */
static int system_job(struct security_subject *s, struct trap_frame *tf)
{
    struct ciuki_system_job r;
    if (tf->edx != sizeof(r)) return -EINVAL;
    int e = copy_from_user(&r, tf->ecx, sizeof(r));
    if (e) return e;
    if (r.version != CIUKI_SYSTEM_JOB_VERSION || r.size != sizeof(r) || r.done ||
        r.reserved[0] || r.reserved[1] || r.reserved[2] || r.reserved[3]) return -EINVAL;
    e = sysvc_job_run(s, r.job, &r.done);
    int copied = copy_to_user(tf->ecx, &r, sizeof(r));
    return e ? e : copied;
}
static int system_setting(struct security_subject *s, struct trap_frame *tf)
{
    struct ciuki_system_setting r;
    if (tf->edx != sizeof(r)) return -EINVAL;
    int e = copy_from_user(&r, tf->ecx, sizeof(r));
    if (e) return e;
    if (r.version != CIUKI_SYSTEM_SETTING_VERSION || r.size != sizeof(r) || r.action != CIUKI_SYSTEM_SETTING_SET ||
        r.reserved[0] || r.reserved[1] || r.length > CIUKI_SYSTEM_SETTING_MAX || (r.length && !r.buffer)) return -EINVAL;
    /* The administrator check comes before the caller's text is copied. */
    if (!sysvc_admin(s)) return -EPERM;
    char *text = buffer_alloc(r.length);
    if (!text) return -ENOMEM;
    if (r.length) e = copy_from_user(text, r.buffer, r.length);
    if (!e) e = sysvc_setting_set(s, r.setting, text, r.length);
    buffer_free(text, r.length);
    return e;
}
/* ---- end sec-sysvc2 ---- */

/* fx-shell-gaps3 C: Fonts-folder SYSTEM file service. */
extern void w32_fonts_changed(void) __attribute__((weak));
static uint32_t font_be32(const uint8_t *p)
{ return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3]; }
/* Check directory bounds before the userspace FreeType parser sees the copy. */
static int font_snapshot(const struct ciuki_file *f)
{
    uint8_t header[12], row[16];
    if (f->bytes<12 || f->bytes>CIUKI_SYSTEM_FONT_MAX) return -EINVAL;
    int e=f->read(f->cookie,0,header,sizeof(header)); if(e)return e;
    uint32_t tag=font_be32(header); unsigned count=(unsigned)header[4]*256+header[5];
    if ((tag!=0x10000 && tag!=0x74727565) || !count || count>64 || 12+16*count>f->bytes) return -EINVAL;
    unsigned found=0;
    static const char required[][5]={"head","hhea","maxp","hmtx","cmap","glyf","loca","name"};
    for(unsigned i=0;i<count;i++) {
        e=f->read(f->cookie,12+16*i,row,sizeof(row)); if(e)return e;
        uint32_t at=font_be32(row+8),bytes=font_be32(row+12);
        if(at<12+16*count || at>f->bytes || bytes>f->bytes-at)return -EINVAL;
        for(unsigned k=0;k<8;k++)if(!memcmp(row,required[k],4))found|=1u<<k;
    }
    return found==255 ? 0 : -EINVAL;
}
static bool font_leaf(const char *s)
{
    size_t n=strlen(s); if(n<5 || n>=128 || s[0]=='.' || s[n-1]==' ')return false;
    for(size_t i=0;i<n;i++)if((uint8_t)s[i]<32 || s[i]=='/' || s[i]=='\\' || s[i]==':' ||
        s[i]=='*' || s[i]=='?' || s[i]=='"' || s[i]=='<' || s[i]=='>' || s[i]=='|')return false;
    return s[n-4]=='.' && (s[n-3]|32)=='t' && (s[n-2]|32)=='t' && (s[n-1]|32)=='f';
}
static bool font_terminated(const char *s,size_t capacity)
{ for(size_t i=0;i<capacity;i++)if(!s[i])return true;return false; }
static int system_font(struct process *p,struct security_subject *s,struct trap_frame *tf)
{
    if(tf->edx!=sizeof(struct ciuki_system_font))return -EINVAL;
    if(!sysvc_admin(s))return -EPERM;
    struct ciuki_system_font *r=kzalloc(sizeof(*r)); if(!r)return -ENOMEM;
    int e=copy_from_user(r,tf->ecx,sizeof(*r));
    if(!e && (r->version!=CIUKI_SYSTEM_FONT_VERSION || r->size!=sizeof(*r) || r->reserved ||
        !font_terminated(r->source,sizeof(r->source)) || !font_terminated(r->leaf,sizeof(r->leaf))))e=-EINVAL;
    if(!e && (r->action==CIUKI_SYSTEM_FONT_NOTIFY || r->action==CIUKI_SYSTEM_FONT_AUTHORIZE)) {
        if(r->source[0] || r->leaf[0])e=-EINVAL;
        else if(r->action==CIUKI_SYSTEM_FONT_AUTHORIZE) { /* authority check only */ }
        else if(!w32_fonts_changed)e=-ENOSYS;
        else w32_fonts_changed();
        kfree(r); return e;
    }
    bool install=r->action==CIUKI_SYSTEM_FONT_INSTALL,check=r->action==CIUKI_SYSTEM_FONT_CHECK;
    if(!e && !install && !check && r->action!=CIUKI_SYSTEM_FONT_REMOVE)e=-EINVAL;
    if(!e && ((!check && !font_leaf(r->leaf)) || (check && r->leaf[0]) ||
        ((install || check) ? r->source[0]!='/' : r->source[0]!=0)))e=-EINVAL;
    struct ciuki_file source={0};
    if(!e && (install || check)) {
        if(!p || !p->cwd)e=-EACCES;
        else e=file_image_open_as(p->cwd,s,r->source,true,&source);
        if(!e)e=font_snapshot(&source);
        if(!e && !sysvc_admin(s))e=-EPERM;
    }
    struct sfc_work *w=NULL;
    if(!e && !check) {
        w=fs_contig_alloc(sizeof(*w));
        if(!w)e=-ENOMEM;
        else { memset(w,0,sizeof(*w)); e=sysvc_table(&w->t,0,&w->drive); w->table=!e; }
        if(!e)e=sysvc_path(w->target,w->drive,"/WINDOWS/FONTS",r->leaf,0);
        if(!e && install) {
            e=sysvc_path(w->scratch,w->drive,"/WINDOWS",0,0);
            if(!e) { e=sysvc_error(vfs_mkdir(&w->t,w->scratch,0)); if(e==-EEXIST)e=0; }
            if(!e)e=sysvc_path(w->scratch,w->drive,"/WINDOWS/FONTS",0,0);
            if(!e) { e=sysvc_error(vfs_mkdir(&w->t,w->scratch,0)); if(e==-EEXIST)e=0; }
            int fd=e ? e : vfs_open(&w->t,w->target,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
            if(!e && fd<0)e=sysvc_error(fd);
            if(fd>=0) {
                for(uint32_t at=0;!e && at<source.bytes;) {
                    if(!sysvc_admin(s)) { e=-EPERM;break; }
                    uint32_t want=source.bytes-at; if(want>sizeof(w->buffer))want=sizeof(w->buffer);
                    size_t done=0; e=source.read(source.cookie,at,w->buffer,want);
                    if(!e)e=sysvc_error(vfs_write(&w->t,fd,w->buffer,want,&done));
                    if(!e && done!=want)e=-EIO;
                    at+=want;
                }
                if(!e)e=sysvc_error(vfs_commit(&w->t,fd));
                int closed=sysvc_error(vfs_close(&w->t,fd)); if(!e)e=closed;
                if(e)(void)vfs_delete(&w->t,w->target);
            }
        } else if(!e) e=sysvc_error(vfs_delete(&w->t,w->target));
        if(!e)e=sysvc_error(vfs_flush_drive(&w->t,w->drive));
    }
    if(source.close)source.close(source.cookie);
    if(w) { if(w->table)vfs_table_destroy(&w->t); fs_contig_free(w,sizeof(*w)); }
    kfree(r); return e;
}
/* Returns 1 when op is one of these services (result in *out). */
int sysvc_syscall(struct process *p, struct security_subject *s, struct trap_frame *tf, int32_t *out)
{
    switch (tf->ebx) {
    case CIUKI_RECOVERY_FONT: *out = system_font(p,s,tf); return 1;
    case CIUKI_RECOVERY_JOB: *out = system_job(s, tf); return 1;          /* sec-sysvc2 */
    case CIUKI_RECOVERY_SETTING: *out = system_setting(s, tf); return 1;  /* sec-sysvc2 */
    case CIUKI_RECOVERY_BOOT_CONFIG: *out = boot_config(s, tf); return 1;
    case CIUKI_RECOVERY_LOG: *out = system_log(s, tf); return 1;
    case CIUKI_RECOVERY_DRIVER_PACK: *out = driver_pack(p, s, tf); return 1;
    case CIUKI_RECOVERY_COMPONENT: *out = component_call(p, s, tf); return 1;
    case CIUKI_RECOVERY_SFC_RESTORE: *out = sfc_call(p, s, tf); return 1;
    case CIUKI_RECOVERY_UPDATE: *out = update_call(p, s, tf); return 1;   /* fx-ota */
    case CIUKI_RECOVERY_UPDATE_CACHE: *out = update_cache_call(p, s, tf); return 1;   /* fx-updatedist */
    default: return 0;
    }
}
