/* Kernel side of the module loader's platform hooks (kmod.h section 8):
 * VFS, PMM/VMM, the ledger, the black box, the boot-status and CKA1 stores,
 * policy, and the `kmod` worker task. Each hook is a thin adapter so that
 * core/kmod.c stays the same code the host fixtures run.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/commit.h>
#include <ciuki/kpages.h>
#include <ciuki/kmod.h>
#include <ciuki/keyed_attempt.h>
#include <ciuki/blackbox.h>
#include <ciuki/bootstat.h>
#include <ciuki/folder_path.h>
#include <ciuki/system_settings.h>
#include <ciuki/registry.h>
#include <ciuki/storage.h>
#include <ciuki/update.h>
#include <ciuki/sync.h>
#include <ciuki/task.h>

extern const uint8_t __kmod_manifest_start[], __kmod_manifest_end[];

/* ---- files (KM9 step 4, KM16) ---- */
int kmod_plat_read(const char *name, uint32_t expect_size, const uint8_t sha[32],
                   uint8_t **buf, uint32_t *size, enum kmod_reason *why)
{
    struct storage *s = storage_get();
    /* Y/Modules first, then the rollback set's copy: hash-addressed, so a
     * Previous-version kernel takes its own generation from either place. */
    static char primary[FS_PATH_BYTES], rollback[FS_PATH_BYTES];
    /* Update packages name modules by the folder's compatibility path, and
     * the apply keeps the replaced copy under UPDATE_ROLLBACK_DIR + that path. */
    const char *package = nl_name_machine_path(FOLDER_ID_MODULES, false);
    primary[0] = rollback[0] = 0;
    if (!folder_path(primary, sizeof(primary), "C:", FOLDER_ID_MODULES, name)) { *why = KMOD_R_FILE_OPEN; return -ENAMETOOLONG; }
    if (package) ksnprintf(rollback, sizeof(rollback), "C:%s%s/%s", UPDATE_ROLLBACK_DIR, package, name);
    const char *const paths[] = { primary, rollback };
    return kmod_read_candidates(s ? &s->vfs : 0, paths, 2, expect_size, sha, buf, size, why);
}
void kmod_plat_buffer_free(uint8_t *buf, uint32_t size) { kpages_free_owner(buf, size, MM_MODULE); }

/* ---- memory (KM6) ---- */
/* fx-commitwait: the shared admission, so a load may wait for the pagefile
 * instead of failing. Round 2 (review F1): the waiting form runs before
 * kmod_bind takes kmod_lock (the manifest's page counts are known there);
 * under the lock only the non-sleeping form is used. */
bool kmod_plat_commit(uint32_t pages, bool wait) { return ledger_admit(MM_MODULE, pages, wait); }
void kmod_plat_uncommit(uint32_t pages) { if (ledger_promise && pages) ledger_promise(MM_MODULE, 0, -(int32_t)pages); }
static uint32_t claim_run(uint32_t phys, uint32_t pages)
{
    if (!phys) return 0;
    mm_claim(phys, pages, MM_MODULE);
    memset(P2V(phys), 0, (size_t)pages * PAGE_SIZE);
    return (uint32_t)(uintptr_t)P2V(phys);
}
uint32_t kmod_plat_band_alloc(uint32_t pages) { return claim_run(pmm_alloc_band_run(pages), pages); }
uint32_t kmod_plat_rw_alloc(uint32_t pages) { return claim_run(pmm_alloc_normal_run(pages), pages); }
void kmod_plat_pages_free(uint32_t va, uint32_t pages)
{
    for (uint32_t i = 0; i < pages; i++) mm_free(V2P(va) + i * PAGE_SIZE, MM_MODULE);
}
void kmod_plat_protect(uint32_t va, uint32_t pages, bool writable)
{ vmm_kernel_protect((void *)(uintptr_t)va, pages, writable); }
uint8_t *kmod_plat_bytes(uint32_t va) { return (uint8_t *)(uintptr_t)va; }

/* ---- durability, policy, attempts (KM8, KM9, KM11) ---- */
int kmod_plat_checkpoint(void) { return blackbox_checkpoint(); }
bool kmod_plat_store_writable(void) { return bootstat_bound() && kattempt_bound(); }
bool kmod_plat_safe_mode(void) { return (g_boot.flags & CBI_F_SAFE_MODE) != 0; }
static enum bootstat_class bootstat_of(unsigned class_id)
{ return class_id == CKM_AUDIO ? BOOTSTAT_SOUND : class_id == CKM_NET ? BOOTSTAT_NETWORK : BOOTSTAT_DISPLAY; }
bool kmod_plat_class_skipped(unsigned class_id)
{ return ((g_boot.flags >> CBI_F_SKIP_SHIFT) & (1u << bootstat_of(class_id))) != 0; }
bool kmod_plat_admit(unsigned class_id, const char *provider, const struct kmod_device *d)
{
    /* The same policy the subsystem runs for a built-in driver, with the
     * stub's provider ID (KM8): class, then device (hwprofiles.cfg
     * disabled=1, driver=-, driver=<other> keep the module unloaded). */
    if ((class_id == CKM_DISPLAY || class_id == CKM_ADDIN) && !system_admit(CIUKI_DEVICE_ACCELERATOR_ID, provider)) return false;
    if (d->kind == KMOD_DEVICE_PCI && !system_admit(system_pci_id(d->bus, d->dev, d->fn), provider)) return false;
    return true;
}
static bool key_of(const char *id, const struct kmod_device *d, struct kattempt_key *key)
{
    return kattempt_key_make(key, id, d->kind == KMOD_DEVICE_ISAPNP ? KATTEMPT_ISAPNP : KATTEMPT_PCI, d->vendor, d->device);
}
bool kmod_plat_attempt_held(const char *id, const struct kmod_device *d)
{
    struct kattempt_key key;
    return key_of(id, d, &key) && kattempt_held(&key);
}
int kmod_plat_attempt_begin(const char *id, const struct kmod_device *d, uint32_t context)
{
    struct kattempt_key key;
    if (!key_of(id, d, &key)) return -EINVAL;
    return kattempt_begin(&key, context == KMOD_CONTEXT_WORKER ? KATTEMPT_CTX_WORKER : KATTEMPT_CTX_DRIVERS_INIT);
}
void kmod_plat_attempt_clear(const char *id, const struct kmod_device *d)
{
    struct kattempt_key key;
    /* Deferred: merged with the next BEGIN, or flushed after the boot pass
     * (N modules cost N+1 writes, KM11 "Cost"). */
    if (key_of(id, d, &key)) (void)kattempt_clear(&key, true);
}
void kmod_plat_class_bracket(unsigned class_id, bool active)
{
    /* KM11 "No double count": the class bracket is off while a keyed
     * attempt is open, so a failure inside module code counts on its key. */
    if (active) bootstat_begin(bootstat_of(class_id));
    else bootstat_end(bootstat_of(class_id));
}
bool kmod_plat_volume_ready(void)
{
    struct storage *s = storage_get();
    return s && s->ready && s->volumes[2].present && !s->volumes[2].error;
}
bool kmod_plat_exported_code(uint32_t a)
{
    for (uint32_t i = 0; i < kmod_exports_count; i++)
        if (kmod_exports[i].kind == CKM_EXPORT_CODE && (uint32_t)(uintptr_t)kmod_exports[i].addr == a) return true;
    return false;
}
uint64_t kmod_plat_ms(void) { return g_ticks; }
void kmod_plat_yield(void) { task_sleep_ms(10); }
int kmod_plat_call_init(uint32_t fn) { return ((int (*)(void))(uintptr_t)fn)(); }
void kmod_plat_call_exit(uint32_t fn) { ((void (*)(void))(uintptr_t)fn)(); }

/* ---- serialization ----
 * kmod_lock is an outer class: an unbind holds it around the subsystem's
 * own locks (presenter, backend, netif). */
static struct kmutex kmod_lock = KMUTEX_CLASS("kmod", KMUTEX_LEVEL_OUTER);
void kmod_plat_lock(void) { kmutex_lock(&kmod_lock); }
void kmod_plat_unlock(void) { kmutex_unlock(&kmod_lock); }
uint32_t kmod_plat_irq_save(void) { return irq_save(); }
void kmod_plat_irq_restore(uint32_t f) { irq_restore(f); }

/* ---- the kmod worker (KM10.4: unbinds, later loads, requests) ---- */
static struct task *worker;
static struct kwait worker_wait;
static volatile bool worker_kick;
static bool worker_pending(void *arg) { (void)arg; return worker_kick; }
static void worker_main(void *arg)
{
    (void)arg;
    for (;;) {
        (void)kwait_wait_until(&worker_wait, worker_pending, 0, deadline_after_ms(1000));
        worker_kick = false;
        while (kmod_worker_run_one()) {}
    }
}
bool kmod_plat_worker_start(void)
{
    if (worker) return true;
    kwait_init(&worker_wait);
    /* Named "kmod": the CKA1 exemption tells this stack from others by it
     * (keyed_attempt.h kattempt_context_worker). */
    worker = task_create_kernel("kmod", worker_main, 0, P_NORMAL);
    if (!worker) return false;
    task_start(worker);
    return true;
}
void kmod_plat_worker_wake(void) { worker_kick = true; if (worker) kwait_wake_all(&worker_wait); }
bool kmod_plat_worker_current(void) { return worker && g_current == worker; }
bool kmod_plat_pci_device(unsigned i, struct kmod_device *out, uint8_t *class_code)
{
    const struct pci_func *p = i < pci_count() ? pci_get(i) : 0;
    if (!p) return false;
    *out = (struct kmod_device){ .kind = KMOD_DEVICE_PCI, .bus = p->bus, .dev = p->dev, .fn = p->fn,
                                 .vendor = p->vendor, .device = p->device };
    *class_code = p->class_code;
    return true;
}

/* CKA1 eviction rule 2: is the key's device present this boot? */
static bool key_present(const struct kattempt_key *key)
{
    if (key->kind != KATTEMPT_PCI) return true;     /* ISA PnP: the scan is not kept */
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->vendor == key->vendor && p->device == key->device) return true;
    }
    return false;
}

void kmod_init(void)
{
    kmod_init_manifest(__kmod_manifest_start, (size_t)(__kmod_manifest_end - __kmod_manifest_start));
    kmod_init_report();
    kattempt_set_presence(key_present);
    if (!kmod_plat_worker_start()) klog("[kmod] worker unavailable: later loads and unloads refused");
}

/* KM11: audio and network module loads run in this pass, after hangdiag
 * and hungtask have started (init.c). K1 has no audio or network module;
 * the pass flushes a deferred CKA1 CLEAR so N loads cost N+1 writes. */
void kmod_boot_pass(void)
{
    (void)kattempt_flush();
}
