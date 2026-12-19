/* fx-kmod K1 (docs/design/kernel-modules.md KM13, section 6 "Control
 * requests (finding 8)"): the driver control request table of system call
 * 106 (core/kmod_request.c) over fake loader, worker, task and file
 * services. kmod_request_call is the call under test, with its privilege
 * and user-memory marshalling; kmod_request_submit is its core.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int ksnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list args; va_start(args, fmt); int n = vsnprintf(buf, size, fmt, args); va_end(args); return n;
}
#define CIUKI_CPU_H
#include <stdint.h>
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/registry.h>
#include <ciuki/kmod.h>
#include <ciuki/kmod_request.h>

volatile uint64_t g_ticks;
/* The kernel log: every line, for the completion record checks. */
static char logbuf[16][256];
static unsigned loglines;
void klog(const char *fmt, ...)
{
    va_list a; va_start(a, fmt);
    if (loglines < 16) vsnprintf(logbuf[loglines], sizeof(logbuf[0]), fmt, a);
    loglines++;
    va_end(a);
}
#include "../../src/kernel/core/kmod_request.c"
int ndis_installed_isa_kmod_device(uint32_t id,struct kmod_device *dev)
{
    if(id!=CIUKI_ISA_DEVICE_BASE+3) return -ENODEV;
    *dev=(struct kmod_device){.kind=KMOD_DEVICE_CM,.bus=3,.dev=CIUKI_ISA_ORIGIN_ACPI,.fn=7,.vendor=0x4d13,.device=0xf010};return 0;
}

/* ---- fakes: loader, worker, task, registry, file ------------------------ */
static const char *const module_names[] = { "M0.CKM", "M1.CKM", "M2.CKM", "M3.CKM", "M4.CKM", "M5.CKM",
                                            "M6.CKM", "M7.CKM", "M8.CKM", "M9.CKM", "CIRRUS.CKM" };
static const struct kmod_manifest empty_manifest;
const struct kmod_manifest *kmod_manifest(void) { return &empty_manifest; }
int kmod_manifest_module_find(const struct kmod_manifest *m, const char *name)
{
    assert(m == &empty_manifest);
    for (unsigned i = 0; i < sizeof(module_names) / sizeof(module_names[0]); i++)
        if (!strcmp(module_names[i], name)) return (int)i;
    return -1;
}
const char *kmod_reason_name(enum kmod_reason r) { return r == KMOD_R_BUSY ? "busy" : r == KMOD_R_UNKNOWN_MODULE ? "unknown_module" : "other"; }

static struct { void (*fn)(void *); void *arg; } queue[16];
static unsigned queue_head, queue_tail, queue_limit = 16;
static bool worker_on_sleep;
bool kmod_worker_queue(void (*fn)(void *), void *arg)
{
    if (queue_tail - queue_head >= queue_limit) return false;
    queue[queue_tail++ % 16].fn = fn; queue[(queue_tail - 1) % 16].arg = arg;
    return true;
}
static bool pump_one(void)
{
    if (queue_head == queue_tail) return false;
    unsigned at = queue_head++ % 16;
    queue[at].fn(queue[at].arg);
    return true;
}
static void pump(void) { while (pump_one()) {} }
static jmp_buf killed;
static unsigned kill_after, sleeps;
void task_sleep_ms(uint32_t ms)
{
    g_ticks += ms; sleeps++;
    if (worker_on_sleep) pump_one();
    if (kill_after && sleeps == kill_after) longjmp(killed, 1);   /* the caller is killed while it waits */
}

static unsigned executed;
static struct { uint32_t action; char name[16]; struct kmod_device dev; } last_exec;
static int exec_result; static enum kmod_reason exec_reason; static const char *exec_field = "";
static void (*exec_hook)(void);
int kmod_request_execute(uint32_t action, const struct kmod_device *dev, const char *name, struct kmod_error *err)
{
    assert(dev && name && err);
    executed++; last_exec.action = action; snprintf(last_exec.name, sizeof(last_exec.name), "%s", name); last_exec.dev = *dev;
    if (exec_hook) exec_hook();
    err->reason = exec_reason; snprintf(err->field, sizeof(err->field), "%s", exec_field);
    return exec_result;
}

static struct pci_func functions[2] = { { .bus = 0, .dev = 2, .fn = 0, .vendor = 0x1013, .device = 0x00b8 },
                                        { .bus = 0, .dev = 3, .fn = 0, .vendor = 0x8086, .device = 0x1234 } };
unsigned pci_count(void) { return 2; }
const struct pci_func *pci_get(unsigned i) { return i < 2 ? &functions[i] : NULL; }
#define DEV_A 0x10010u   /* 00:02.0 */
#define DEV_B 0x10018u   /* 00:03.0 */
/* fx-kmod K2: the Device Manager list of the other buses (devices.c
 * devices_control_target): the accelerator record, COM1, a USB device; the
 * keyboard and an ATA controller are listed but stay built in. */
static unsigned target_queries;
int devices_control_target(uint32_t id, unsigned *bus)
{
    target_queries++;
    if (id == 0x30010u) { *bus = CIUKI_BUS_LOADER; return 0; }
    if (id == 0x70000u) { *bus = CIUKI_BUS_LEGACY; return 0; }
    if (id == 0x60001u) { *bus = CIUKI_BUS_USB; return 0; }
    if (id == 0x30002u) { *bus = CIUKI_BUS_LOADER; return 0; }
    if (id == 0x40000u) { *bus = CIUKI_BUS_LEGACY; return 0; }
    return -ENODEV;
}

static bool admin = true;
bool sysvc_admin(const struct security_subject *s) { (void)s; return admin; }
static char file[CIUKI_SYSTEM_SETTING_MAX + 2];
static size_t file_len;
static unsigned persists, parses;
static int edit_error;
static char parsed[256]; static unsigned parsed_profile;
int sysvc_system_edit(const char *path, size_t keep, kmod_edit_fn edit, void *ctx, char *out, size_t size)
{
    assert(!strcmp(path, "/System/HWPROF.CFG") && keep == CIUKI_SYSTEM_SETTING_MAX && size == CIUKI_SYSTEM_SETTING_MAX + 1u);
    persists++;
    if (edit_error) return edit_error;
    bool readable = file_len <= keep;
    size_t n = edit(ctx, readable ? file : "", readable ? file_len : 0, readable, out, size);
    if (!n || n > size) return -EINVAL;
    memcpy(file, out, n); file[n] = 0; file_len = n;
    return 0;
}
void system_hw_parse(const char *text, size_t n, unsigned profile)
{
    parses++; parsed_profile = profile;
    snprintf(parsed, sizeof(parsed), "%.*s", (int)(n < sizeof(parsed) - 1 ? n : sizeof(parsed) - 1), text);
}
unsigned system_profile_index(void) { return 0; }

static struct process proc;
struct process *proc_current(void) { return &proc; }
static bool user_ok = true;
static uint8_t user[sizeof(struct ciuki_driver_control)];
static unsigned user_reads, user_writes;
bool ua_range(const struct uaddr *u, uint32_t a, uint32_t n, uint32_t prot)
{ (void)u; assert(prot == (PROT_READ | PROT_WRITE)); return user_ok && a == 0x1000 && n <= sizeof(user); }
int copy_from_user(void *d, uint32_t a, uint32_t n) { assert(a == 0x1000 && n <= sizeof(user)); user_reads++; memcpy(d, user, n); return 0; }
int copy_to_user(uint32_t a, const void *s, uint32_t n) { assert(a == 0x1000 && n <= sizeof(user)); user_writes++; memcpy(user, s, n); return 0; }

/* ---- helpers --------------------------------------------------------------- */
static void reset(void)
{
    memset(requests, 0, sizeof(requests)); next_id = 1; completions = 0;
    queue_head = queue_tail = 0; queue_limit = 16; worker_on_sleep = false; kill_after = 0; sleeps = 0;
    executed = 0; exec_result = 0; exec_reason = KMOD_OK; exec_field = ""; exec_hook = NULL;
    memset(&last_exec, 0, sizeof(last_exec));
    file_len = 0; file[0] = 0; persists = 0; parses = 0; edit_error = 0; admin = true; user_ok = true;
    loglines = 0; g_ticks = 1000;
}
static struct ciuki_driver_control mk(uint32_t action, uint32_t device, const char *name, uint32_t wait, uint32_t id)
{
    struct ciuki_driver_control c;
    memset(&c, 0, sizeof(c));
    c.version = CIUKI_DRIVER_CONTROL_VERSION; c.size = sizeof(c); c.action = action; c.device_id = device;
    if (name) snprintf(c.name, sizeof(c.name), "%s", name);
    c.wait_ms = wait; c.request_id = id;
    return c;
}
static int sub(struct ciuki_driver_control *c) { return kmod_request_submit(c, true); }
static void set_file(const char *text) { file_len = strlen(text); memcpy(file, text, file_len + 1); }

/* ---- the control request cases (finding 8) -------------------------------- */
static void wait_expires_then_query(void)
{
    /* a wait that expires returns -EINPROGRESS and the request later reads DONE */
    reset();
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "CIRRUS.CKM", 50, 0);
    assert(sub(&c) == -EINPROGRESS);
    assert(c.request_id == 1 && c.status == CIUKI_DRIVER_REQ_QUEUED);
    assert(g_ticks >= 1050 && executed == 0);                  /* the wait was bounded by wait_ms */
    exec_result = -EBUSY; exec_reason = KMOD_R_BUSY; exec_field = "query";
    pump();
    assert(executed == 1 && last_exec.action == CIUKI_DRIVER_UNLOAD_MODULE && !strcmp(last_exec.name, "CIRRUS.CKM"));
    struct ciuki_driver_control q = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, 1);
    assert(sub(&q) == 0);
    assert(q.status == CIUKI_DRIVER_REQ_DONE && q.result == -EBUSY && q.step == 1 && !strcmp(q.reason, "busy"));
    assert(kmod_request_completions() == 1);                    /* the catalogue generation advances */
    assert(loglines == 1);
    assert(!strcmp(logbuf[0], "[kmod] request id=1 action=unload_module target=CIRRUS.CKM status=done result=-16 reason=busy"));
}
static void wait_completes(void)
{
    reset(); worker_on_sleep = true;
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_LOAD_MODULE, 0, "CIRRUS.CKM", 100, 0);
    assert(sub(&c) == 0 && c.status == CIUKI_DRIVER_REQ_DONE && c.result == 0 && !c.reason[0] && c.request_id == 1);
    assert(last_exec.action == CIUKI_DRIVER_LOAD_MODULE);
    assert(g_ticks < 1010);                                     /* returned as soon as the request completed */
    assert(persists == 0);                                      /* module actions persist nothing */
    /* wait_ms 0 never waits */
    reset(); c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M0.CKM", 0, 0);
    assert(sub(&c) == -EINPROGRESS && sleeps == 0);
}
static void retry_coalesces(void)
{
    /* a retry after a timeout never acts twice: one unbind, one persisted write */
    reset();
    struct ciuki_driver_control a = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 5, 0);
    assert(sub(&a) == -EINPROGRESS && a.request_id == 1);
    struct ciuki_driver_control b = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 5, 0);
    assert(sub(&b) == -EINPROGRESS && b.request_id == 1 && b.status == CIUKI_DRIVER_REQ_QUEUED);
    assert(persists == 1 && queue_tail == 1);
    pump();
    assert(executed == 1 && last_exec.action == CIUKI_DRIVER_UNBIND_DEVICE);
    assert(last_exec.dev.kind == KMOD_DEVICE_PCI && last_exec.dev.bus == 0 && last_exec.dev.dev == 2 && last_exec.dev.fn == 0 &&
           last_exec.dev.vendor == 0x1013 && last_exec.dev.device == 0x00b8 && last_exec.name[0] == 0);
    /* the same action again once DONE is a new request */
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 0, 0);
    assert(sub(&c) == -EINPROGRESS && c.request_id == 2);
    /* a coalesced module request also returns the existing id */
    struct ciuki_driver_control m1 = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M1.CKM", 0, 0), m2 = m1;
    assert(sub(&m1) == -EINPROGRESS && sub(&m2) == -EINPROGRESS && m1.request_id == m2.request_id);
}
static void conflict_is_busy(void)
{
    reset();
    struct ciuki_driver_control a = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 0, 0);
    assert(sub(&a) == -EINPROGRESS);
    char before[sizeof(file)]; size_t before_len = file_len; memcpy(before, file, sizeof(file));
    unsigned before_persists = persists;
    struct ciuki_driver_control b = mk(CIUKI_DRIVER_BIND_DEVICE, DEV_A, "cirrus", 0, 0);
    assert(sub(&b) == -EBUSY && b.request_id == a.request_id && b.status == CIUKI_DRIVER_REQ_QUEUED);
    assert(persists == before_persists && file_len == before_len && !memcmp(file, before, sizeof(file)));   /* the refused request persisted nothing */
    assert(queue_tail == 1);
    /* a module request on LOAD vs UNLOAD of the same module conflicts the same way */
    struct ciuki_driver_control u = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M2.CKM", 0, 0), l = mk(CIUKI_DRIVER_LOAD_MODULE, 0, "M2.CKM", 0, 0);
    assert(sub(&u) == -EINPROGRESS && sub(&l) == -EBUSY && l.request_id == u.request_id);
    /* another device is another target */
    struct ciuki_driver_control o = mk(CIUKI_DRIVER_BIND_DEVICE, DEV_B, NULL, 0, 0);
    assert(sub(&o) == -EINPROGRESS && o.request_id != a.request_id);
}
static void cancel_queued(void)
{
    reset();
    struct ciuki_driver_control a = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 0, 0);
    assert(sub(&a) == -EINPROGRESS);
    struct ciuki_driver_control x = mk(CIUKI_DRIVER_CANCEL_REQUEST, 0, NULL, 0, a.request_id);
    assert(sub(&x) == 0 && x.status == CIUKI_DRIVER_REQ_CANCELLED);
    pump();
    assert(executed == 0);                                       /* nothing was done to the device */
    assert(strstr(file, "0:device=10010 disabled=1 removed=0 driver=-"));   /* the persisted setting stays (next start) */
    struct ciuki_driver_control q = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, a.request_id);
    assert(sub(&q) == 0 && q.status == CIUKI_DRIVER_REQ_CANCELLED);
    assert(kmod_request_completions() == 1 && strstr(logbuf[0], "status=cancelled"));
    /* a second cancel is idempotent; the slot now accepts a new request on the same target */
    assert(sub(&x) == 0 && x.status == CIUKI_DRIVER_REQ_CANCELLED);
    struct ciuki_driver_control again = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 0, 0);
    assert(sub(&again) == -EINPROGRESS && again.request_id == 2);
}
static unsigned cancel_id; static int cancel_result, cancel_query_result; static struct ciuki_driver_control cancel_io;
static void cancel_from_exec(void)
{
    cancel_io = mk(CIUKI_DRIVER_CANCEL_REQUEST, 0, NULL, 0, cancel_id);
    cancel_result = sub(&cancel_io);
    struct ciuki_driver_control q = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, cancel_id);
    cancel_query_result = sub(&q);
    assert(q.status == CIUKI_DRIVER_REQ_RUNNING);
}
static void cancel_running(void)
{
    reset();
    struct ciuki_driver_control a = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "CIRRUS.CKM", 0, 0);
    assert(sub(&a) == -EINPROGRESS);
    cancel_id = a.request_id; exec_hook = cancel_from_exec;
    pump();
    assert(cancel_result == -EALREADY && cancel_io.status == CIUKI_DRIVER_REQ_RUNNING && cancel_query_result == 0);
    struct ciuki_driver_control q = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, a.request_id);
    assert(sub(&q) == 0 && q.status == CIUKI_DRIVER_REQ_DONE && q.result == 0);   /* it completed with its own result */
    /* cancelling a DONE request is too late too */
    struct ciuki_driver_control x = mk(CIUKI_DRIVER_CANCEL_REQUEST, 0, NULL, 0, a.request_id);
    assert(sub(&x) == -EALREADY && x.status == CIUKI_DRIVER_REQ_DONE);
}
static void caller_exit_leaves_request(void)
{
    /* the caller is killed while it waits: longjmp out of the wait loop */
    reset(); kill_after = 3;
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "CIRRUS.CKM", 5000, 0);
    if (setjmp(killed) == 0) { sub(&c); assert(!"the caller survived"); }
    assert(queue_tail - queue_head == 1 && executed == 0);
    assert(requests[0].id == 1 && requests[0].status == CIUKI_DRIVER_REQ_QUEUED);
    kill_after = 0;
    pump();
    assert(executed == 1);
    struct ciuki_driver_control q = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, 1);
    assert(sub(&q) == 0 && q.status == CIUKI_DRIVER_REQ_DONE && q.result == 0);
    assert(kmod_request_completions() == 1 && strstr(logbuf[0], "status=done"));
}
static void reused_slot_expires(void)
{
    reset(); worker_on_sleep = true;
    for (unsigned i = 0; i < 8; i++) {
        struct ciuki_driver_control c = mk(CIUKI_DRIVER_LOAD_MODULE, 0, module_names[i], 50, 0);
        assert(sub(&c) == 0 && c.request_id == i + 1 && c.status == CIUKI_DRIVER_REQ_DONE);
    }
    struct ciuki_driver_control q1 = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, 1);
    assert(sub(&q1) == 0 && q1.status == CIUKI_DRIVER_REQ_DONE);          /* held until a new request needs the slot */
    struct ciuki_driver_control n = mk(CIUKI_DRIVER_LOAD_MODULE, 0, "M8.CKM", 50, 0);
    assert(sub(&n) == 0 && n.request_id == 9);                            /* ids are never reused */
    assert(sub(&q1) == 0 && q1.status == CIUKI_DRIVER_REQ_EXPIRED);       /* the oldest slot was reused */
    struct ciuki_driver_control q2 = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, 2);
    assert(sub(&q2) == 0 && q2.status == CIUKI_DRIVER_REQ_DONE);          /* the next oldest is still held */
    struct ciuki_driver_control x1 = mk(CIUKI_DRIVER_CANCEL_REQUEST, 0, NULL, 0, 1);
    assert(sub(&x1) == -EALREADY && x1.status == CIUKI_DRIVER_REQ_EXPIRED);
    struct ciuki_driver_control never = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, 99);
    assert(sub(&never) == -ENOENT);                                       /* an id never issued */
    struct ciuki_driver_control zero = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, 0);
    assert(sub(&zero) == -EINVAL);
    /* every id over a long run is distinct and non-zero */
    uint32_t last = 9;
    for (unsigned i = 0; i < 40; i++) {
        struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, module_names[i % 10], 20, 0);
        assert(sub(&c) == 0 && c.request_id == last + 1); last = c.request_id;
    }
}
static void full_table(void)
{
    reset();
    for (unsigned i = 0; i < KMOD_REQUESTS_MAX; i++) {
        struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, module_names[i], 0, 0);
        assert(sub(&c) == -EINPROGRESS);
    }
    unsigned persisted = persists;
    struct ciuki_driver_control d = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 0, 0);
    assert(sub(&d) == -EAGAIN);
    assert(persists == persisted && file_len == 0);                       /* nothing persisted */
    struct ciuki_driver_control m = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M9.CKM", 0, 0);
    assert(sub(&m) == -EAGAIN);
    assert(queue_tail == KMOD_REQUESTS_MAX);
    /* a coalesced retry still answers while the table is full */
    struct ciuki_driver_control r = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M0.CKM", 0, 0);
    assert(sub(&r) == -EINPROGRESS && r.request_id == 1);
    /* capacity returns when a request finishes */
    pump_one();
    assert(sub(&m) == -EINPROGRESS);
}
static void validation_and_privilege(void)
{
    reset();
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M0.CKM", 0, 0);
    assert(kmod_request_submit(&c, false) == -EPERM && queue_tail == 0);
    c.version = 2; assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M0.CKM", 0, 0); c.size = sizeof(c) - 4; assert(sub(&c) == -EINVAL);
    c = mk(0, 0, "M0.CKM", 0, 0); assert(sub(&c) == -EINVAL);
    c = mk(7, 0, "M0.CKM", 0, 0); assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M0.CKM", CIUKI_DRIVER_WAIT_MAX_MS + 1, 0); assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M0.CKM", CIUKI_DRIVER_WAIT_MAX_MS, 0);
    worker_on_sleep = true; assert(sub(&c) == 0);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "NOPE.CKM", 0, 0); assert(sub(&c) == -ENOENT);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "bad name", 0, 0); assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "M0", 0, 0); assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, DEV_A, "M0.CKM", 0, 0); assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "", 0, 0); assert(sub(&c) == -EINVAL);
    memset(c.name, 'A', sizeof(c.name)); assert(sub(&c) == -EINVAL);       /* unterminated */
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, 0, NULL, 0, 0); assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, 0x10fff, NULL, 0, 0); assert(sub(&c) == -ENODEV);
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, 0x7ffff, NULL, 0, 0); assert(sub(&c) == -ENODEV);   /* listed on no bus */
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, "cirrus", 0, 0); assert(sub(&c) == -EINVAL);
    c = mk(CIUKI_DRIVER_BIND_DEVICE, DEV_A, "bad id!", 0, 0); assert(sub(&c) == -EINVAL);
    assert(persists == 0 && executed == 1);                                // only the one valid request ran
}
static void persistence(void)
{
    reset(); worker_on_sleep = true;
    set_file("version=1\n0:device=10010 disabled=0 removed=1 driver=oldid\n0:device=10018 disabled=0 removed=0 driver=-\n");
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 20, 0);
    assert(sub(&c) == 0);
    assert(!strcmp(file, "version=1\n0:device=10010 disabled=1 removed=1 driver=oldid\n0:device=10018 disabled=0 removed=0 driver=-\n"));
    assert(parses == 1 && parsed_profile == 0 && !strcmp(parsed, file));    /* the kernel's own choices follow the file */
    c = mk(CIUKI_DRIVER_BIND_DEVICE, DEV_A, "cirrus", 20, 0);
    assert(sub(&c) == 0);
    assert(strstr(file, "0:device=10010 disabled=0 removed=1 driver=cirrus\n") && strstr(file, "0:device=10018 disabled=0"));
    c = mk(CIUKI_DRIVER_BIND_DEVICE, DEV_A, NULL, 20, 0);                    /* Enable keeps the driver */
    assert(sub(&c) == 0 && strstr(file, "0:device=10010 disabled=0 removed=1 driver=cirrus\n"));
    c = mk(CIUKI_DRIVER_BIND_DEVICE, DEV_A, "-", 20, 0);
    assert(sub(&c) == 0 && strstr(file, "0:device=10010 disabled=0 removed=1 driver=-\n"));
    /* a device with no line gets one appended */
    set_file("0:device=10018 disabled=0 removed=0 driver=-");               /* no trailing newline */
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_A, NULL, 20, 0);
    assert(sub(&c) == 0 && !strcmp(file, "0:device=10018 disabled=0 removed=0 driver=-\n0:device=10010 disabled=1 removed=0 driver=-\n"));
    /* module actions never write the file */
    unsigned before = persists;
    c = mk(CIUKI_DRIVER_LOAD_MODULE, 0, "CIRRUS.CKM", 20, 0);
    assert(sub(&c) == 0 && persists == before);
    /* a failed write returns its error: no id is consumed, nothing is queued */
    edit_error = -EIO; uint32_t ids = next_id; unsigned queued = queue_tail;
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_B, NULL, 20, 0);
    assert(sub(&c) == -EIO && next_id == ids && queue_tail == queued);
    /* the worker queue refusing leaves no slot behind (the setting stays for the next start) */
    edit_error = 0; queue_limit = 0;
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_B, NULL, 20, 0);
    assert(sub(&c) == -EAGAIN && !find(ids) && strstr(file, "0:device=10018 disabled=1"));
    queue_limit = 16;
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_B, NULL, 20, 0);
    assert(sub(&c) == 0);
}
static void edit_cases(void)
{
    char out[512];
    /* grammar of system_hw_parse: CRLF kept, foreign profile and malformed lines untouched */
    const char *text = "1:device=10010 disabled=0 removed=0 driver=-\r\n0:device=10010 disabled=0 removed=0 driver=x\r\ngarbage\r\n";
    size_t n = kmod_hwprof_edit(text, strlen(text), 0, 0x10010, 1, NULL, out, sizeof(out));
    assert(n && !strcmp(out, "1:device=10010 disabled=0 removed=0 driver=-\r\n0:device=10010 disabled=1 removed=0 driver=x\r\ngarbage\r\n"));
    n = kmod_hwprof_edit(text, strlen(text), 1, 0x10010, 1, "-", out, sizeof(out));
    assert(n && !strncmp(out, "1:device=10010 disabled=1 removed=0 driver=-\r\n", 46));
    /* a duplicate line is left alone: only the first is edited */
    text = "0:device=10010 disabled=0 removed=0 driver=-\n0:device=10010 disabled=0 removed=0 driver=-\n";
    n = kmod_hwprof_edit(text, strlen(text), 0, 0x10010, 1, NULL, out, sizeof(out));
    assert(n && !strcmp(out, "0:device=10010 disabled=1 removed=0 driver=-\n0:device=10010 disabled=0 removed=0 driver=-\n"));
    /* invalid inputs and a result that does not fit */
    assert(!kmod_hwprof_edit("", 0, 0, 0x10010, 1, "bad id", out, sizeof(out)));
    assert(!kmod_hwprof_edit("", 0, 8, 0x10010, 1, NULL, out, sizeof(out)));
    assert(!kmod_hwprof_edit("", 0, 0, 0x10010, 2, NULL, out, sizeof(out)));
    assert(!kmod_hwprof_edit("", 0, 0, 0x10010, 1, NULL, out, 20));
    n = kmod_hwprof_edit("", 0, 0, 0x30010, -1, NULL, out, sizeof(out));
    assert(n && !strcmp(out, "0:device=30010 disabled=0 removed=0 driver=-\n"));
    /* the result parses back through the kernel's own reader grammar */
    struct hw_line l;
    const char *line = "0:device=30010 disabled=1 removed=0 driver=cirrus\r";
    assert(hw_line_parse(line, strlen(line), 0, &l) && l.id == 0x30010 && l.disabled == 1 && l.crlf);
}
static void syscall_path(void)
{
    reset(); worker_on_sleep = false;
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "CIRRUS.CKM", 10, 0);
    memcpy(user, &c, sizeof(c)); user_reads = user_writes = 0;
    assert(kmod_request_call(0x1000, sizeof(c)) == -EINPROGRESS);
    struct ciuki_driver_control out; memcpy(&out, user, sizeof(out));
    assert(out.request_id == 1 && out.status == CIUKI_DRIVER_REQ_QUEUED && user_writes == 1);   /* the record is copied out */
    /* a conflicting request: -EBUSY with the running id in the record */
    c = mk(CIUKI_DRIVER_LOAD_MODULE, 0, "CIRRUS.CKM", 0, 0); memcpy(user, &c, sizeof(c));
    assert(kmod_request_call(0x1000, sizeof(c)) == -EBUSY);
    memcpy(&out, user, sizeof(out)); assert(out.request_id == 1);
    /* an unprivileged caller is refused before its record is read */
    admin = false; user_reads = user_writes = 0;
    assert(kmod_request_call(0x1000, sizeof(c)) == -EPERM && user_reads == 0 && user_writes == 0);
    admin = true;
    assert(kmod_request_call(0x1000, sizeof(c) - 1) == -EINVAL);
    user_ok = false; assert(kmod_request_call(0x1000, sizeof(c)) == -EFAULT); user_ok = true;
    assert(kmod_request_call(0xfffffff0u, sizeof(c)) == -EFAULT);
    /* an invalid record is not copied back */
    c = mk(CIUKI_DRIVER_UNLOAD_MODULE, 0, "NOPE.CKM", 0, 0); memcpy(user, &c, sizeof(c)); user_writes = 0;
    assert(kmod_request_call(0x1000, sizeof(c)) == -ENOENT && user_writes == 0);
    /* QUERY by call reads DONE after the worker ran */
    pump();
    c = mk(CIUKI_DRIVER_QUERY_REQUEST, 0, NULL, 0, 1); memcpy(user, &c, sizeof(c));
    assert(kmod_request_call(0x1000, sizeof(c)) == 0);
    memcpy(&out, user, sizeof(out)); assert(out.status == CIUKI_DRIVER_REQ_DONE);
}
static void isa_request(void)
{
    _Static_assert(KMOD_DEVICE_CM == 5u && KMOD_DEVICE_CLASS == 3u && KMOD_DEVICE_OTHER == 4u,
                   "merged CM, class and other device kinds must remain distinct");
    reset();worker_on_sleep=true;
    struct ciuki_driver_control c=mk(CIUKI_DRIVER_UNBIND_DEVICE,CIUKI_ISA_DEVICE_BASE+3,NULL,100,0);
    assert(!sub(&c) && c.status==CIUKI_DRIVER_REQ_DONE && executed==1 && persists==1 && last_exec.dev.kind==KMOD_DEVICE_CM &&
        last_exec.dev.bus==3 && last_exec.dev.dev==CIUKI_ISA_ORIGIN_ACPI && last_exec.dev.device==0xf010);
    c=mk(CIUKI_DRIVER_BIND_DEVICE,CIUKI_ISA_DEVICE_BASE+3,NULL,100,0);
    assert(!sub(&c) && c.status==CIUKI_DRIVER_REQ_DONE && executed==2 && persists==2);
    c=mk(CIUKI_DRIVER_BIND_DEVICE,CIUKI_ISA_DEVICE_BASE+4,NULL,100,0);assert(sub(&c)==-ENODEV);
    puts("kmod ISA: administrator request, CM lookup, persisted Disable/Enable, worker completion PASS");
}
/* fx-kmod K2 (directive "Disable/driver override for every bus as Windows
 * 98 does"): a listed device of any bus is persisted first and queued; the
 * accelerator record carries the display class, the others are OTHER. */
static void every_bus(void)
{
    reset(); worker_on_sleep = true; target_queries = 0;
    struct ciuki_driver_control c = mk(CIUKI_DRIVER_UNBIND_DEVICE, 0x30010, NULL, 100, 0);
    assert(sub(&c) == 0 && c.status == CIUKI_DRIVER_REQ_DONE && c.result == 0 && target_queries == 1);
    assert(last_exec.action == CIUKI_DRIVER_UNBIND_DEVICE && last_exec.dev.kind == KMOD_DEVICE_CLASS &&
           last_exec.dev.bus == CKM_DISPLAY && last_exec.dev.vendor == 0 && last_exec.dev.device == 0);
    assert(persists == 1 && strstr(file, "0:device=30010 disabled=1 removed=0 driver=-") && parses == 1);
    /* COM1: a built-in driver; the request completes with the executor's not_bound and the file keeps the setting */
    exec_result = -ENODEV; exec_reason = KMOD_R_NOT_BOUND;
    c = mk(CIUKI_DRIVER_BIND_DEVICE, 0x70000, "-", 100, 0);
    assert(sub(&c) == 0 && c.status == CIUKI_DRIVER_REQ_DONE && c.result == -ENODEV);
    assert(last_exec.dev.kind == KMOD_DEVICE_OTHER && last_exec.dev.bus == CIUKI_BUS_LEGACY && last_exec.name[0] == 0);
    assert(persists == 2 && strstr(file, "0:device=70000 disabled=0 removed=0 driver=-"));
    assert(!strcmp(logbuf[loglines - 1], "[kmod] request id=2 action=bind_device target=dev:70000 status=done result=-19 reason=other"));
    /* a USB device: Disable persisted, OTHER */
    exec_result = 0; exec_reason = KMOD_OK;
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, 0x60001, NULL, 100, 0);
    assert(sub(&c) == 0 && last_exec.dev.kind == KMOD_DEVICE_OTHER && last_exec.dev.bus == CIUKI_BUS_USB);
    assert(persists == 3 && strstr(file, "0:device=60001 disabled=1 removed=0 driver=-"));
    /* refusals persist nothing and queue nothing */
    unsigned before = executed;
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, 0x30002, NULL, 100, 0);
    assert(sub(&c) == 0 && last_exec.dev.kind == KMOD_DEVICE_OTHER);
    c = mk(CIUKI_DRIVER_BIND_DEVICE, 0x40000, "-", 100, 0);
    assert(sub(&c) == 0 && last_exec.dev.kind == KMOD_DEVICE_OTHER);
    before += 2;
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, 0x2ffff, NULL, 100, 0); assert(sub(&c) == -ENODEV);
    assert(persists == 5 && executed == before);
    /* a PCI id never asks the other buses */
    target_queries = 0;
    c = mk(CIUKI_DRIVER_UNBIND_DEVICE, DEV_B, NULL, 100, 0);
    assert(sub(&c) == 0 && last_exec.dev.kind == KMOD_DEVICE_PCI && last_exec.dev.device == 0x1234 && target_queries == 0);
}
int main(void)
{
    wait_expires_then_query(); wait_completes(); retry_coalesces(); conflict_is_busy(); cancel_queued();
    cancel_running(); caller_exit_leaves_request(); reused_slot_expires(); full_table(); validation_and_privilege();
    persistence(); edit_cases(); syscall_path();
    isa_request(); every_bus();
    puts("kmod_request_test: PASS (kmod_request_call)");
    return 0;
}
