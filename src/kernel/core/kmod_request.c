/* fx-kmod K1 (docs/design/kernel-modules.md KM13, KM10.2): the kernel-owned
 * driver control requests behind system call 106 (CIUKI_SYS_DRIVER_CONTROL).
 *
 * A request belongs to the kernel from submission to completion. The call
 * validates and checks the caller's privilege (administrators and SYSTEM,
 * as call 99 SETTING: sysvc_admin), coalesces, checks capacity, persists the
 * setting (KM10.2 "persist first"), assigns a never-reused id, queues the
 * request to the kmod worker and waits up to wait_ms. The slot table is
 * fixed storage in .bss; the call copies its inputs in and keeps no pointer
 * into the caller, so a caller that exits leaves the request to run to
 * completion. When the wait ends first the call returns -EINPROGRESS (not a
 * refusal): QUERY_REQUEST learns the outcome. CANCEL_REQUEST succeeds only
 * while QUEUED (Linux cancel_work_sync draws the same line: pending work is
 * cancelled, running work is waited for; kernel/workqueue.c v6.12). Execution
 * is kmod_request_execute (core/kmod.c).
 *
 * The kernel is uniprocessor and non-preemptible: every table update below
 * runs between yield points (task_sleep_ms in the wait loop is the only one),
 * so no lock is needed; no request state is touched from interrupt context.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/registry.h>
#include <ciuki/kpages.h>
#include <ciuki/system_settings.h>
#include <ciuki/kmod.h>
#include <ciuki/kmod_request.h>
#include <ciuki/devices.h>

/* SYSTEM edits a small file in place under one handle (fs/sysvc.h
 * sysvc_system_edit, the machine-settings writer of call 99). Declared here
 * rather than including fs/sysvc.h (its C library headers need abi.h first). */
typedef size_t (*kmod_edit_fn)(void *ctx, const char *current, size_t length, bool readable, char *out, size_t size);
int sysvc_system_edit(const char *path, size_t keep, kmod_edit_fn edit, void *ctx, char *out, size_t size);
bool sysvc_admin(const struct security_subject *);
#pragma weak system_hw_parse
#define KMOD_HWPROF_PATH "/System/HWPROF.CFG"   /* fs/sysvc.h SYSVC_HWPROFILES: the pinned loader input call 99 writes */

/* ---- the persisted setting: the HWPROF.CFG line editor ------------------ */
static bool driver_id_ok(const char *s, bool allow_dash)
{
    size_t n = 0;
    if (!s) return false;
    if (allow_dash && s[0] == '-' && !s[1]) return true;
    for (; s[n]; n++) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return false;
        if (n >= 31) return false;
    }
    return n > 0;
}
/* The grammar of system_hw_parse (core/system_settings.c), line by line:
 * "<profile>:device=<hex> disabled=<0|1> removed=<0|1> driver=<id|->". */
struct hw_line { uint32_t id; unsigned disabled, removed; const char *driver; size_t driver_len; bool crlf; };
static bool hw_line_parse(const char *p, size_t n, unsigned profile, struct hw_line *out)
{
    out->crlf = n && p[n - 1] == '\r';
    if (out->crlf) n--;
    if (n < 12 || p[0] != (char)('0' + profile) || p[1] != ':' || memcmp(p + 2, "device=", 7)) return false;
    p += 9; n -= 9;
    size_t idlen = 0;
    while (idlen < n && p[idlen] != ' ') idlen++;
    uint32_t id;
    if (!system_uint(p, idlen, 16, &id) || idlen == n) return false;
    p += idlen; n -= idlen;
    if (n < 30 || memcmp(p, " disabled=", 10) || p[10] < '0' || p[10] > '1' ||
        memcmp(p + 11, " removed=", 9) || p[20] < '0' || p[20] > '1' || memcmp(p + 21, " driver=", 8)) return false;
    out->id = id; out->disabled = (unsigned)(p[10] - '0'); out->removed = (unsigned)(p[20] - '0');
    out->driver = p + 29; out->driver_len = n - 29;
    if (!out->driver_len || out->driver_len >= 32) return false;
    for (size_t i = 0; i < out->driver_len; i++) {
        char c = out->driver[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return false;
    }
    return true;
}
size_t kmod_hwprof_edit(const char *current, size_t length, unsigned profile, uint32_t id,
                        int disabled, const char *driver, char *out, size_t size)
{
    if (profile > 7 || !out || !size || (!current && length) || disabled > 1 || disabled < -1) return 0;
    if (driver && !driver_id_ok(driver, true)) return 0;
    size_t w = 0;
    bool done = false;
    for (size_t at = 0; at < length;) {
        size_t first = at;
        while (at < length && current[at] != '\n') at++;
        size_t end = at; bool newline = at < length;
        if (newline) at++;
        struct hw_line l;
        if (!done && hw_line_parse(current + first, end - first, profile, &l) && l.id == id) {
            char line[96];
            const char *drv = driver ? driver : 0;
            char keep[32];
            if (!drv) { memcpy(keep, l.driver, l.driver_len); keep[l.driver_len] = 0; drv = keep; }
            int len = ksnprintf(line, sizeof(line), "%u:device=%x disabled=%u removed=%u driver=%s", profile, id,
                                disabled < 0 ? l.disabled : (unsigned)disabled, l.removed, drv);
            if (len <= 0 || (size_t)len >= sizeof(line) || w + (size_t)len + 3 > size) return 0;
            memcpy(out + w, line, (size_t)len); w += (size_t)len;
            if (l.crlf) out[w++] = '\r';
            if (newline) out[w++] = '\n';
            done = true;
            continue;
        }
        if (w + (end - first) + 2 > size) return 0;
        memcpy(out + w, current + first, end - first); w += end - first;
        if (newline) out[w++] = '\n';
    }
    if (!done) {
        char line[96];
        int len = ksnprintf(line, sizeof(line), "%u:device=%x disabled=%u removed=0 driver=%s", profile, id,
                            disabled < 0 ? 0u : (unsigned)disabled, driver ? driver : "-");
        if (len <= 0 || (size_t)len >= sizeof(line) || w + (size_t)len + 3 > size) return 0;
        if (w && out[w - 1] != '\n') out[w++] = '\n';
        memcpy(out + w, line, (size_t)len); w += (size_t)len;
        out[w++] = '\n';
    }
    out[w] = 0;
    return w;
}
struct persist_ctx { unsigned profile; uint32_t id; int disabled; const char *driver; size_t length; };
static size_t persist_edit(void *c, const char *current, size_t length, bool readable, char *out, size_t size)
{
    struct persist_ctx *p = c;
    if (!readable) return 0;
    p->length = kmod_hwprof_edit(current, length, p->profile, p->id, p->disabled, p->driver, out, size);
    return p->length;
}
/* Disable (UNBIND_DEVICE) and Enable / driver override (BIND_DEVICE) are
 * written before the request is queued, as Windows 98 does: a refusal or a
 * crash then leaves the change to the next start (KM10.2). The running
 * kernel's own choices follow the file (system_hw_parse). */
static int persist(uint32_t action, uint32_t id, const char *provider)
{
    struct persist_ctx c = { system_profile_index ? system_profile_index() : 0, id,
                             action == CIUKI_DRIVER_UNBIND_DEVICE ? 1 : 0,
                             action == CIUKI_DRIVER_BIND_DEVICE && provider && provider[0] ? provider : 0, 0 };
    const size_t cap = CIUKI_SYSTEM_SETTING_MAX + 1u;
    char *out = kpages_alloc(cap);
    if (!out) return -ENOMEM;
    int e = sysvc_system_edit(KMOD_HWPROF_PATH, CIUKI_SYSTEM_SETTING_MAX, persist_edit, &c, out, cap);
    if (!e && system_hw_parse) system_hw_parse(out, c.length, c.profile);
    kpages_free(out, cap);
    return e;
}

/* ---- the request table ---------------------------------------------------- */
struct kmod_req {
    uint32_t id;                    /* 0: free */
    uint32_t action, device_id, status, step;
    int32_t result;
    char name[16], reason[48];
    struct kmod_device dev;
};
static struct kmod_req requests[KMOD_REQUESTS_MAX];
static uint32_t next_id = 1, completions;
uint32_t kmod_request_completions(void) { return completions; }

static struct kmod_req *find(uint32_t id)
{
    if (!id) return 0;
    for (unsigned i = 0; i < KMOD_REQUESTS_MAX; i++) if (requests[i].id == id) return &requests[i];
    return 0;
}
static bool active(const struct kmod_req *r)
{ return r->id && (r->status == CIUKI_DRIVER_REQ_QUEUED || r->status == CIUKI_DRIVER_REQ_RUNNING); }
static bool module_action(uint32_t a)
{ return a == CIUKI_DRIVER_UNLOAD_MODULE || a == CIUKI_DRIVER_LOAD_MODULE; }
static bool device_action(uint32_t a)
{ return a == CIUKI_DRIVER_UNBIND_DEVICE || a == CIUKI_DRIVER_BIND_DEVICE; }
static const char *action_name(uint32_t a)
{
    return a == CIUKI_DRIVER_UNLOAD_MODULE ? "unload_module" : a == CIUKI_DRIVER_LOAD_MODULE ? "load_module" :
           a == CIUKI_DRIVER_UNBIND_DEVICE ? "unbind_device" : a == CIUKI_DRIVER_BIND_DEVICE ? "bind_device" : "?";
}
static bool same_target(const struct kmod_req *r, uint32_t action, uint32_t device_id, const char *name)
{
    if (module_action(r->action) && module_action(action)) return !strncmp(r->name, name, sizeof(r->name));
    if (device_action(r->action) && device_action(action)) return r->device_id == device_id;
    return false;
}
static void report(struct ciuki_driver_control *io, const struct kmod_req *r)
{
    io->request_id = r->id; io->status = r->status; io->result = r->result; io->step = r->step;
    memcpy(io->reason, r->reason, sizeof(io->reason));
}
static unsigned step_number(const char *field)
{
    static const struct { const char *name; unsigned step; } names[] = {   /* KM10.4 / KM10.8 */
        {"query", 1}, {"drain", 2}, {"stop", 4}, {"handback", 4}, {"scan", 6}, {"entries", 8} };
    if (!field || !field[0]) return 0;
    if (field[0] >= '0' && field[0] <= '9') {
        unsigned v = 0;
        for (const char *c = field; *c >= '0' && *c <= '9'; c++) v = v * 10 + (unsigned)(*c - '0');
        return v;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(names); i++) if (!strncmp(field, names[i].name, strlen(names[i].name) + 1)) return names[i].step;
    return 0;
}
static void complete_log(const struct kmod_req *r, const char *status)
{
    char target[24];
    if (module_action(r->action)) ksnprintf(target, sizeof(target), "%s", r->name);
    else ksnprintf(target, sizeof(target), "dev:%x", r->device_id);
    klog("[kmod] request id=%u action=%s target=%s status=%s result=%d reason=%s", r->id, action_name(r->action), target,
         status, r->result, r->reason[0] ? r->reason : "none");
}
/* The kmod worker's entry: one request. A request cancelled while QUEUED is
 * skipped. The slot is RUNNING (never reused) until the final store. */
static void run(void *arg)
{
    struct kmod_req *r = find((uint32_t)(uintptr_t)arg);
    if (!r || r->status != CIUKI_DRIVER_REQ_QUEUED) return;
    r->status = CIUKI_DRIVER_REQ_RUNNING;
    struct kmod_error err;
    memset(&err, 0, sizeof(err));
    struct kmod_device dev = r->dev;
    char name[16];
    memcpy(name, r->name, sizeof(name));
    int e = kmod_request_execute(r->action, &dev, device_action(r->action) ? "" : name, &err);
    r->result = e;
    r->step = step_number(err.field);
    if (e && err.reason == KMOD_OK) ksnprintf(r->reason, sizeof(r->reason), "error");
    else if (err.reason == KMOD_R_BUSY && err.symbol[0])   /* a KM10.8 refusal: the reason text (kmod.h kmod_unbind) */
        ksnprintf(r->reason, sizeof(r->reason), "%s", err.symbol);
    else ksnprintf(r->reason, sizeof(r->reason), "%s", err.reason == KMOD_OK ? "" : kmod_reason_name(err.reason));
    r->status = CIUKI_DRIVER_REQ_DONE;
    completions++;
    complete_log(r, "done");
}
/* The device of a Disable or a driver override, on any bus (fx-kmod K2,
 * directive "Disable/driver override for every bus as Windows 98 does"):
 * a PCI function (0x1bbdf) is a bindable device, as in K1; the loader's
 * accelerator record (CIUKI_DEVICE_ACCELERATOR_ID) stands for every display
 * binding (KM10.2, "a policy that excludes a class or device"); any other
 * device Device Manager lists and the hardware profile governs
 * (devices_control_target: legacy ports, USB devices, the SB16, ATAPI units)
 * is persisted and its built-in driver applies the setting at the next start
 * (the request completes with reason not_bound: Device Manager asks for a
 * restart, RK wrkc24_3.htm), including boot-critical devices after the
 * Windows 98 warning. -ENODEV: no listed device has the id. */
static int device_lookup(uint32_t id, struct kmod_device *dev)
{
    memset(dev, 0, sizeof(*dev));
    extern int ndis_installed_isa_kmod_device(uint32_t,struct kmod_device *) __attribute__((weak));
    if((id&0xffff0000u)==CIUKI_ISA_DEVICE_BASE)
        return ndis_installed_isa_kmod_device?ndis_installed_isa_kmod_device(id,dev):-ENODEV;
    if ((id & 0xffff0000u) != 0x10000u) {                 /* not the Device Manager id of a PCI function */
        unsigned bus = 0;
        int e = devices_control_target(id, &bus);
        if (e) return e;
        if (id == CIUKI_DEVICE_ACCELERATOR_ID) { dev->kind = KMOD_DEVICE_CLASS; dev->bus = CKM_DISPLAY; }
        else { dev->kind = KMOD_DEVICE_OTHER; dev->bus = (uint8_t)bus; }
        return 0;
    }
    unsigned bus = (id >> 8) & 255, d = (id >> 3) & 31, fn = id & 7;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (!f || f->bus != bus || f->dev != d || f->fn != fn) continue;
        memset(dev, 0, sizeof(*dev));
        dev->kind = KMOD_DEVICE_PCI; dev->bus = f->bus; dev->dev = f->dev; dev->fn = f->fn;
        dev->vendor = f->vendor; dev->device = f->device;
        return 0;
    }
    return -ENODEV;
}
static bool module_name_ok(const char *n)
{
    unsigned base = 0, ext = 0; bool dot = false;
    for (; *n; n++) {
        char c = *n;
        if (c == '.') { if (dot || !base) return false; dot = true; continue; }
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '$' || c == '~')) return false;
        if (dot) ext++; else base++;
    }
    return base >= 1 && base <= 8 && dot && ext >= 1 && ext <= 3;
}
static bool terminated(const char *s, size_t n)
{ for (size_t i = 0; i < n; i++) if (!s[i]) return true; return false; }
static void wait_for(uint32_t id, uint32_t wait_ms)
{
    uint64_t deadline = g_ticks + wait_ms;
    for (;;) {
        const struct kmod_req *r = find(id);
        if (!r || !active(r) || g_ticks >= deadline) return;
        task_sleep_ms(1);
    }
}
/* After the wait: the call's result and the record. */
static int finish(struct ciuki_driver_control *io, uint32_t id)
{
    const struct kmod_req *r = find(id);
    if (!r) { io->request_id = id; io->status = CIUKI_DRIVER_REQ_EXPIRED; io->result = 0; io->step = 0; io->reason[0] = 0; return 0; }
    report(io, r);
    return active(r) ? -EINPROGRESS : 0;
}
static int query(struct ciuki_driver_control *io)
{
    if (!io->request_id) return -EINVAL;
    const struct kmod_req *r = find(io->request_id);
    if (!r) {
        if (io->request_id >= next_id) return -ENOENT;   /* never issued this boot */
        io->status = CIUKI_DRIVER_REQ_EXPIRED; io->result = 0; io->step = 0; io->reason[0] = 0;
        return 0;
    }
    report(io, r);
    return 0;
}
static int cancel(struct ciuki_driver_control *io)
{
    if (!io->request_id) return -EINVAL;
    struct kmod_req *r = find(io->request_id);
    if (!r) {
        if (io->request_id >= next_id) return -ENOENT;
        io->status = CIUKI_DRIVER_REQ_EXPIRED; io->result = 0; io->step = 0; io->reason[0] = 0;
        return -EALREADY;
    }
    if (r->status == CIUKI_DRIVER_REQ_QUEUED) {
        r->status = CIUKI_DRIVER_REQ_CANCELLED; r->result = -ECANCELED;
        completions++;
        complete_log(r, "cancelled");
        report(io, r);
        return 0;
    }
    report(io, r);
    return r->status == CIUKI_DRIVER_REQ_CANCELLED ? 0 : -EALREADY;   /* RUNNING or DONE: too late */
}

int kmod_request_submit(struct ciuki_driver_control *io, bool privileged)
{
    if (!privileged) return -EPERM;
    if (io->version != CIUKI_DRIVER_CONTROL_VERSION || io->size != sizeof(*io)) return -EINVAL;
    if (io->action < CIUKI_DRIVER_UNLOAD_MODULE || io->action > CIUKI_DRIVER_CANCEL_REQUEST) return -EINVAL;
    if (io->wait_ms > CIUKI_DRIVER_WAIT_MAX_MS || !terminated(io->name, sizeof(io->name))) return -EINVAL;
    if (io->action == CIUKI_DRIVER_QUERY_REQUEST) return query(io);
    if (io->action == CIUKI_DRIVER_CANCEL_REQUEST) return cancel(io);

    /* 1. validate */
    struct kmod_device dev;
    memset(&dev, 0, sizeof(dev));
    if (module_action(io->action)) {
        if (io->device_id || !module_name_ok(io->name)) return -EINVAL;
        const struct kmod_manifest *m = kmod_manifest();
        if (!m || kmod_manifest_module_find(m, io->name) < 0) return -ENOENT;
    } else {
        if (!io->device_id) return -EINVAL;
        if (io->action == CIUKI_DRIVER_UNBIND_DEVICE ? io->name[0] != 0 : (io->name[0] && !driver_id_ok(io->name, true))) return -EINVAL;
        int e = device_lookup(io->device_id, &dev);
        if (e) return e;
    }
    /* 2. coalesce, then capacity */
    for (unsigned i = 0; i < KMOD_REQUESTS_MAX; i++) {
        struct kmod_req *r = &requests[i];
        if (!active(r) || !same_target(r, io->action, io->device_id, io->name)) continue;
        if (r->action != io->action) { report(io, r); return -EBUSY; }   /* a conflicting action: the running id */
        wait_for(r->id, io->wait_ms);                                    /* the same action: the existing request */
        return finish(io, r->id);
    }
    struct kmod_req *slot = 0;
    for (unsigned i = 0; i < KMOD_REQUESTS_MAX; i++) {
        struct kmod_req *r = &requests[i];
        if (active(r)) continue;
        if (!r->id) { slot = r; break; }                                  /* a free slot first, else the oldest finished */
        if (!slot || r->id < slot->id) slot = r;
    }
    if (!slot) return -EAGAIN;                                            /* eight busy requests: nothing persisted */
    /* 3. persist, 4. id and queue */
    if (device_action(io->action)) {
        int e = persist(io->action, io->device_id, io->name);
        if (e) return e;
    }
    uint32_t id = next_id++;
    if (!next_id) next_id = 1;                                            /* never 0 */
    memset(slot, 0, sizeof(*slot));
    slot->id = id; slot->action = io->action; slot->device_id = io->device_id; slot->status = CIUKI_DRIVER_REQ_QUEUED;
    memcpy(slot->name, io->name, sizeof(slot->name)); slot->dev = dev;
    if (!kmod_worker_queue(run, (void *)(uintptr_t)id)) {
        /* The worker queue is full: the request is not accepted. A persisted setting stays and applies at the next start. */
        memset(slot, 0, sizeof(*slot));
        return -EAGAIN;
    }
    /* 5. wait */
    wait_for(id, io->wait_ms);
    return finish(io, id);
}

int kmod_request_call(uint32_t address, uint32_t bytes)
{
    struct process *p = proc_current();
    if (!p) return -EFAULT;
    if (!sysvc_admin(p->subject)) return -EPERM;                         /* before the caller's record is read */
    if (bytes != sizeof(struct ciuki_driver_control)) return -EINVAL;
    if (address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
    struct ciuki_driver_control io;
    int e = copy_from_user(&io, address, sizeof(io));
    if (e) return e;
    int r = kmod_request_submit(&io, true);
    if (r == 0 || r == -EINPROGRESS || r == -EBUSY || r == -EALREADY) {
        e = copy_to_user(address, &io, sizeof(io));
        if (e) return e;
    }
    return r;
}
