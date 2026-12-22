/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 2: the kernel binding (src/kernel/drivers/video/voodoo/
 * driver.c, built with VOODOO_BINDING_HOST) executed on the host over the
 * chip model of voodoo_model.h, with the kernel services it calls stubbed
 * here (PCI inventory, resource registry, mappings, user copies, mutex,
 * presenter queries, klog). Scenarios: no board; boot identity of the first
 * board with a second reported; QUERY/OPEN/PACKETS/READ through the
 * CIUKI_DRM_VOODOO_TOKEN calls; record bounds; the presenter's grant,
 * attention and busy-lock revocations; a refused relay opening windowed;
 * the PCI configuration allowlist; process exit closing the session.
 * Round 3: the first QUERY runs Glide's detection (memory reported before
 * any session, later QUERYs touch nothing); round 5: the board is shut
 * down after the detection and at each session's end (process exit), the
 * terminal power hook (voodoo_power_down, a busy lock) ends a session whose
 * process is still there; there is no standby hook;
 * argv "nopat"/"nopat-refused": a CPU without PAT WC asks for Glide's MTRR
 * pairs (8 MiB WC + 4 KiB UC on a Voodoo2, 16 MiB on a Voodoo Graphics).
 * fx-integfix6 (display-driver-model.md DM12): linked with the generic
 * table drivers/video/addin.c, the requests, presenter events, process exits
 * and power hook go through its dispatchers (ciuki/display_addin.h), as the
 * kernel's generic callers reach the binding (voodoo_addin). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "voodoo_model.h"
#include <ciuki/abi.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/kernel.h>
#include <ciuki/display.h>
#include <ciuki/mm.h>
#include <ciuki/process.h>
#include <ciuki/registry.h>
#include <ciuki/sync.h>
#include <ciuki/timing.h>
#include <ciuki/uaddr.h>
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_binding.h"
#include <ciuki/display_addin.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ---- the board behind the binding's VOODOO_BINDING_HOST calls ---- */
static struct vm model, peer_model;
static bool pair_mode;
static unsigned pair_failure;
/* fx-tdfxfin Part 13: PCI transactions the binding makes (each call of
 * these bus hooks is one configuration, register or LFB cycle). */
static uint64_t bus_cycles;
static bool bus_trace;
static void bus_cycle(const char *kind, unsigned endpoint, uint32_t offset)
{
    bus_cycles++;
    if (bus_trace) fprintf(stderr, "      %s %u %06x\n", kind, endpoint, offset);
}
uint32_t voodoo_host_cfg_read(unsigned endpoint, uint32_t offset) { bus_cycle("cfg-r", endpoint, offset); return vm_cfg_read(endpoint ? &peer_model : &model, offset); }
void voodoo_host_cfg_write(unsigned endpoint, uint32_t offset, uint32_t value) { bus_cycle("cfg-w", endpoint, offset); vm_cfg_write(endpoint ? &peer_model : &model, offset, value); }
uint32_t voodoo_host_read(unsigned endpoint, uint32_t offset)
{
    bus_cycle("rd", endpoint, offset);
    if (pair_mode && !model.cvg && peer_model.cfg[4] == model.cfg[4]) {
        CHECK(!endpoint);
        endpoint = (vm_enable(&model) >> 10) & 1u;
    }
    return vm_read(endpoint ? &peer_model : &model, offset);
}
uint32_t voodoo_host_lfb(unsigned endpoint, uint32_t offset, uint32_t bytes, uint32_t store, uint32_t value)
{
    bus_cycle(store ? "lfb-w" : "lfb-r", endpoint, offset);
    if (pair_mode) {
        struct vm_pair_endpoint p={&model,&peer_model,endpoint};
        if (!store && !model.cvg && peer_model.cfg[4] == model.cfg[4]) CHECK(!endpoint);
        return vm_pair_lfb(&p,offset,bytes,store,value);
    }
    return vm_lfb(endpoint ? &peer_model : &model, offset, bytes, store, value);
}
static void bus_write(unsigned endpoint, uint32_t offset, uint32_t value, bool half)
{
    bus_cycle("wr", endpoint, offset);
    if (pair_mode) {
        struct vm_pair_endpoint p={&model,&peer_model,endpoint};
        vm_pair_store(&p,offset,value,half);
    } else if (half) vm_write16(&model,offset,value); else vm_write(&model,offset,value);
}
void voodoo_host_write(unsigned endpoint, uint32_t offset, uint32_t value) { bus_write(endpoint,offset,value,false); }
void voodoo_host_write16(unsigned endpoint, uint32_t offset, uint32_t value) { bus_write(endpoint,offset,value,true); }

/* ---- kernel services ---- */
static char log_text[65536];
static size_t log_at;
void klog(const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    fprintf(stderr, "    klog: %s\n", line);
    size_t n = strlen(line);
    if (log_at + n + 2 < sizeof(log_text)) { memcpy(log_text + log_at, line, n); log_at += n; log_text[log_at++] = '\n'; log_text[log_at] = 0; }
}
static bool logged(const char *text) { return strstr(log_text, text) != NULL; }
/* core/power.c's black-box stage record (round 4: "voodoo" at the terminal
 * shutdown only). */
static char stages[128];
void power_shutdown_stage(const char *name)
{
    size_t n = strlen(stages);
    snprintf(stages + n, sizeof(stages) - n, "%s%s", n ? "," : "", name);
}

static struct pci_func functions[3];
static unsigned function_count;
unsigned pci_count(void) { return function_count; }
const struct pci_func *pci_get(unsigned i) { return i < function_count ? &functions[i] : NULL; }
uint32_t pci_bar_bytes(const struct pci_func *f, unsigned bar) { (void)f; return bar == 0 ? 16u << 20 : 0; }

static struct resource resources[4];
static unsigned claims, activations, releases, windows_returned, wc_returned;
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    if (pair_failure==1 && claims==1) return -16;
    if (claims >= 4) return -16;
    resources[claims] = (struct resource){.type = type, .start = start, .end = end, .owner = owner, .generation = 7u + claims,
                                          .shareable = share};
    return (int)claims++;
}
const struct resource *registry_get(unsigned i) { return i < claims ? &resources[i] : NULL; }
int registry_activate(int handle, gen_t generation) { CHECK(resources[handle].generation==generation); resources[handle].state=RS_ACTIVE; activations++; return 0; }
int registry_quiesce(int handle, gen_t generation, bool (*idle)(int,gen_t))
{ CHECK(resources[handle].generation==generation && idle(handle,generation)); resources[handle].state=RS_QUIESCING; return 0; }
int registry_release(int handle, gen_t generation) { CHECK(resources[handle].generation==generation); resources[handle].state=RS_RELEASED; releases++; return 0; }

static uint8_t mapping_uc[128], mapping_wc[128];
static uint32_t mapped_uc_bytes, mapped_wc_bytes;
static bool pat_wc = true, mtrr_ok;
static unsigned mtrr_calls, maps_before_mtrr;
static uint32_t mtrr_phys, mtrr_wc_bytes, mtrr_uc_bytes;
void *vmm_map_mmio(uint32_t phys, uint32_t bytes, bool uncached)
{
    CHECK(uncached); mapped_uc_bytes = bytes;
    if (pair_failure==2 && phys>=0xd9000000u) return NULL;
    return mapping_uc + (pair_mode && phys >= 0xd9000000u ? 64 : 0);
}
void *vmm_ioremap(uint32_t phys, uint32_t bytes, int mode, int *applied)
{
    (void)phys; CHECK(mode == VMM_CACHE_WC); mapped_wc_bytes = bytes;
    if (applied) *applied = pat_wc ? VMM_CACHE_WC : VMM_CACHE_UC;     /* without PAT: UC- (PCD) */
    return mapping_wc + (pair_mode && phys >= 0xd9000000u ? 64 : 0);
}
void vmm_revoke_mmio(void *mapped, uint32_t bytes) { (void)mapped; (void)bytes; }
void vmm_iounmap(void *mapping, uint32_t bytes)
{ CHECK((mapping==mapping_wc || mapping==mapping_wc+64) && bytes==(14u<<20)); wc_returned++; }
void vmm_release_mmio(void *mapping, uint32_t bytes)
{ CHECK((mapping==mapping_uc || mapping==mapping_uc+64) && bytes==(2u<<20)); windows_returned++; }
bool mtrr_pat_write_combining(void) { return pat_wc; }
bool mtrr_device_write_combining(uint32_t phys, uint32_t wc_bytes, uint32_t uc_bytes)
{
    mtrr_calls++; mtrr_phys = phys; mtrr_wc_bytes = wc_bytes; mtrr_uc_bytes = uc_bytes;
    maps_before_mtrr = mapped_uc_bytes + mapped_wc_bytes;               /* Glide's order: pairs, then the aliases */
    return mtrr_ok;
}
/* fx-patwc: the pairs go back at stop (and at a refused binding), after
 * the aliases. */
static unsigned mtrr_releases, maps_at_release;
static uint32_t release_phys, release_wc_bytes;
bool mtrr_device_release(uint32_t phys, uint32_t wc_bytes)
{
    mtrr_releases++; release_phys = phys; release_wc_bytes = wc_bytes;
    maps_at_release = windows_returned + wc_returned;
    return true;
}
static unsigned drains;
void voodoo_host_drain(void) { drains++; }

bool g_cpu_tsc = true;
uint64_t g_tsc_per_ms = 1000u;                /* one cycle per microsecond */
volatile uint64_t g_ticks;
static uint64_t cycles;
uint64_t ktime_cycles(void) { return cycles += 2u; }
int udelay(uint32_t us) { cycles += us; return 0; }

static bool lock_held, lock_busy;
static unsigned lock_count;
void kmutex_init(struct kmutex *m) { memset(m, 0, sizeof(*m)); }
void kmutex_lock(struct kmutex *m) { (void)m; CHECK(!lock_held); lock_held = true; lock_count++; }
bool kmutex_lock_until(struct kmutex *m, uint64_t deadline) { (void)deadline; if (lock_busy) return false; kmutex_lock(m); return true; }
void kmutex_unlock(struct kmutex *m) { (void)m; CHECK(lock_held); lock_held = false; }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }

#define USER_BASE 0x00400000u
static uint8_t user[4u << 20];
int ua_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{
    (void)u;
    if (src < USER_BASE || (uint64_t)src - USER_BASE + bytes > sizeof(user)) return -14;
    memcpy(dst, user + (src - USER_BASE), bytes);
    return 0;
}
int ua_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes)
{
    (void)u;
    if (dst < USER_BASE || (uint64_t)dst - USER_BASE + bytes > sizeof(user)) return -14;
    memcpy(user + (dst - USER_BASE), src, bytes);
    return 0;
}

/* fx-tdfxfin Part 13 (review r1 finding 5): the space record of the
 * trapped window (proc/uaddr.c ua_trap_set), the scheduler's preemption
 * point (never with the board lock held) and the current task. */
static struct { unsigned calls; const struct uaddr *u; uint32_t base, bytes; } trap_set;
int ua_trap_set(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    trap_set.calls++; trap_set.u = u; trap_set.base = base; trap_set.bytes = bytes;
    return 0;
}
static unsigned preempt_points;
/* Part 14 (review r2 finding 1): a point between the board's holds takes
 * effect only with no preemption hold (core/task.c kpreempt_point): the
 * copying thread holds no lock (ciuki/display_addin.h user_access) */
void kpreempt_point(void) { CHECK(!lock_held && !g_current->preempt_holds); preempt_points++; }
static struct task current_task;
struct task *g_current = &current_task;         /* ciuki/task.h task_current() on hosted builds */

static bool dos_fullscreen, lease_active;
static uint32_t lease_holder;
bool display_dos_fullscreen_active(void) { return dos_fullscreen; }
bool display_present_active(void) { return lease_active; }
bool display_present_holder(uint32_t pid) { return lease_active && pid && pid == lease_holder; }

#include "kmod_addin_fixture.h"

/* fx-tdfxfin Part 11: the executor behind the module's user_fault hook
 * (vm/user_trap.c, tested against the processor by tests/host/
 * user_trap_test.c). Here a recording double: it receives the window the
 * module resolved and, as the executor does for one 16-bit store, sends one
 * operand through the window's callback. */
#include <ciuki/user_trap.h>
static struct { unsigned calls; uint32_t base, bytes, address, cr2; int operand_result; bool resume, resolvable;
                struct uaddr *reenter; int reenter_result; } executor;
bool user_trap_execute(const struct uaddr *u, struct trap_frame *tf, uint32_t address, const struct user_trap_window *w,
                       struct user_trap_result *r)
{
    (void)u;
    executor.calls++;
    if (executor.reenter) {                     /* Part 13: a kernel copy from inside the trap path */
        uint8_t b[4] = {0};
        uint32_t done = 7;
        executor.reenter_result = display_addin_user_access(executor.reenter, address, b, 4, true, &done);
        CHECK(!done);
    }
    executor.base = w->base; executor.bytes = w->bytes; executor.address = address;
    *r = (struct user_trap_result){0};
    r->cr2 = executor.cr2 ? executor.cr2 : address;   /* Part 13: the access the delivered fault names */
    if (executor.cr2 && executor.resolvable)            /* Part 14: a page not resident under the lock */
        r->resolve = (struct user_trap_page){executor.cr2, 6u};
    uint32_t value = 0x07e0u;
    executor.operand_result = w->operand(w->ctx, address - w->base, 2u, true, &value);
    if (!executor.resume || executor.operand_result) { r->error = executor.operand_result; return false; }
    tf->eip += 3u;
    r->instructions = 1; r->operands = 1;
    return true;
}
/* Part 12: the single-step executor's completion behind the module's
 * user_step hook; a recording double that stores one word through the
 * window it receives (the copy's store). Part 15 (review r3 finding 1):
 * `resolvable` stands for a page the completion found not resident under
 * the board's lock (the copy undone, r->resolve naming the page). */
static struct { unsigned calls; uint32_t window, base, bytes; int operand_result; bool resume, resolvable, result; } stepper;
uint32_t user_trap_step_window(void) { return stepper.window; }
bool user_trap_step_finish(const struct uaddr *u, struct trap_frame *tf, const struct user_trap_window *w,
                           struct user_trap_result *r, uint32_t *cr2)
{
    (void)u;
    stepper.calls++;
    stepper.result = r != NULL;
    if (r) *r = (struct user_trap_result){0};
    stepper.base = w ? w->base : 0; stepper.bytes = w ? w->bytes : 0;
    if (stepper.resolvable && r) {
        tf->vector = 14;
        tf->eip = 0x00401000u;                          /* the original instruction */
        r->resolve = (struct user_trap_page){0x00500ffeu, 6u};
        if (cr2) *cr2 = 0x00500ffeu;
        return false;
    }
    uint32_t value = 0x001fu;
    stepper.operand_result = w ? w->operand(w->ctx, stepper.window - w->base, 2u, true, &value) : -1;
    if (!stepper.resume || stepper.operand_result) { tf->vector = 14; return false; }
    tf->eip = 0x00401010u;
    return true;
}

/* ---- client side ---- */
static struct process proc_a, proc_b;
static struct proc_thread thread_a, thread_b;
static int call(struct proc_thread *t, uint32_t command, const void *record, uint32_t bytes, void *reply)
{
    if (bytes) memcpy(user, record, bytes);
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL, .token = CIUKI_DRM_VOODOO_TOKEN,
                                        .resource = command, .address = USER_BASE, .bytes = bytes};
    uint32_t routed = 1;
    CHECK(display_addin_route(t, &a, &routed) && routed == 0);   /* fx-integfix6: the generic route */
    if (reply) memcpy(reply, user, bytes);
    CHECK(!lock_held);
    return a.result ? 0 : -(int)a.error;
}
static int monitor_3d(void) { return (model.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU) != 0; }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
#define PKT1(reg, n, inc) (1u | ((uint32_t)(reg) << 3) | ((inc) ? VD_PKT1_INC : 0u) | ((uint32_t)(n) << 16))

static void ini_binding(const char *path)
{
    FILE *f = fopen(path, "rb"); CHECK(f != NULL); if (!f) return;
    char text[32768]; size_t bytes = fread(text, 1, sizeof(text), f); fclose(f);
    CHECK(bytes && bytes < sizeof(text));
    size_t size = sizeof(struct cm_voodoo_ini) + bytes;
    struct cm_voodoo_ini *request = calloc(1, size); CHECK(request != NULL); if (!request) return;
    request->text_bytes = (uint32_t)bytes; memcpy(request->text, text, bytes);
    request->open = (struct cm_voodoo_open){640, 480, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    uint32_t strap = model.fbi[VR_FBIINIT7]; model.fbi[VR_FBIINIT7] &= ~0xfcu;
    CHECK(!call(&thread_a, CM_VOODOO_QUERY_INI, request, (uint32_t)size, request));
    CHECK(request->info.dac == VOODOO_DAC_INI && !monitor_3d() && !vm_enable(&model));
    CHECK(!call(&thread_a, CM_VOODOO_OPEN_INI, request, (uint32_t)size, request));
    CHECK(request->info.dac == VOODOO_DAC_INI && request->info.fullscreen && monitor_3d());
    CHECK(logged("dac=4 fbi=4MB"));
    CHECK(call(&thread_b, CM_VOODOO_QUERY_INI, request, (uint32_t)size, NULL) == -16);
    display_addin_process_exit(&proc_a); /* releases the parsed copy and arena pages */
    CHECK(!monitor_3d() && !vm_enable(&model));
    request->text_bytes--;
    uint64_t writes = model.writes;
    CHECK(call(&thread_a, CM_VOODOO_OPEN_INI, request, (uint32_t)size, NULL) == -22 && writes == model.writes);
    model.fbi[VR_FBIINIT7] = strap;
    free(request);
    fprintf(stderr, "copied custom INI binding: detection, owned allocator, live session, foreign refusal, exit and bad size PASS\n");
}

static void video_binding(void)
{
    struct cm_voodoo_video *v = calloc(1, sizeof(*v) + 3u);
    CHECK(v != NULL); if (!v) return;
    v->resolution = 7; v->ncol = 2; v->naux = 1;
    for (unsigned i = 0; i < CM_VOODOO_VIDEO_SETTINGS; i++)
        if (!strcmp(cm_voodoo_video_settings[i], "SSTV2_SCREENREFRESH")) v->setting_bytes[i] = 3;
    memcpy(v->data, "85", 3);
    CHECK(!call(&thread_a, CM_VOODOO_OPEN_VIDEO, v, sizeof(*v) + 3u, v));
    CHECK(v->info.width == 640 && v->info.height == 480 && v->info.refresh == 85);
    CHECK(logged("mode=640x480@85"));
    struct cm_voodoo_buffers buffers={2,0};
    CHECK(!call(&thread_a, CM_VOODOO_ALLOC_BUFFERS, &buffers, sizeof(buffers), NULL));
    uint64_t before=model.writes;
    CHECK(call(&thread_b, CM_VOODOO_ALLOC_BUFFERS, &buffers, sizeof(buffers), NULL)==-13);
    CHECK(call(&thread_a, CM_VOODOO_ALLOC_BUFFERS, &buffers, sizeof(buffers)-1, NULL)==-22);
    CHECK(model.writes==before);
    buffers.naux=1;
    CHECK(!call(&thread_a, CM_VOODOO_ALLOC_BUFFERS, &buffers, sizeof(buffers), NULL));
    CHECK(call(&thread_b, CM_VOODOO_OPEN_VIDEO, v, sizeof(*v) + 3u, NULL) == -16);
    display_addin_process_exit(&proc_a); /* frees the retained copy and arena */
    CHECK(!monitor_3d() && !vm_enable(&model));
    uint64_t writes = model.writes;
    CHECK(call(&thread_a, CM_VOODOO_OPEN_VIDEO, v, sizeof(*v) + 2u, NULL) == -22);
    CHECK(model.writes == writes);
    free(v);
    fprintf(stderr, "copied original video binding: raw ordinals, settings, log output, foreign refusal, process-exit retirement and malformed size PASS\n");
}

static void add_function(uint16_t vendor, uint16_t device, uint8_t dev, uint32_t bar0)
{
    functions[function_count++] = (struct pci_func){.bus = 1, .dev = dev, .fn = 0, .vendor = vendor, .device = device,
                                                    .revision = 2, .bar = {bar0}};
}
static int paired_binding(bool cvg,unsigned failure,const char *name)
{
    pair_mode = true;
    pair_failure = failure;
    proc_a.pid = 41; proc_b.pid = 42;
    thread_a.process = &proc_a; thread_b.process = &proc_b;
    add_function(0x121a,cvg ? 2 : 1,9,0xd8000000u);
    add_function(0x121a,cvg ? 2 : 1,10,0xd9000000u);
    vm_init(&model,cvg,DAC_ICS,4,2,4,4);
    vm_init(&peer_model,cvg,DAC_ICS,4,2,4,4);
    bool swapped = failure==7 || failure==8;
    if (swapped) { CHECK(cvg); model.monitor=0; peer_model.monitor=1; }
    struct vm *master=swapped ? &peer_model : &model,*slave=swapped ? &model : &peer_model;
    bool connected = failure!=4 && failure!=6;
    model.sli_cable = peer_model.sli_cable = connected;
    model.cfg[4] = 0xd8000000u; peer_model.cfg[4] = 0xd9000000u;
    /* Original SST-1 master/slave clock straps, sli.c:60-73. */
    if (!cvg) {
        model.tmu_config_word = (model.tmu_config_word & ~63u) | (3u << 3) | 2u;
        peer_model.tmu_config_word = (peer_model.tmu_config_word & ~63u) | (2u << 3) | 2u;
    }
    display_addin_boot();
    if (failure==1 || failure==2) {
        CHECK(!module_live && !model.writes && !peer_model.writes);
        CHECK(releases==(failure==1 ? 1u : 2u));
        CHECK(windows_returned==1 && wc_returned==(failure==1 ? 1u : 2u));
        goto failed_bind;
    }
    CHECK(claims==2 && activations==2 && !model.writes && !peer_model.writes);
    CHECK(resources[0].start==0xd8000000u && resources[1].start==0xd9000000u);
    struct cm_voodoo_info info={0};
    int e=call(&thread_a,CM_VOODOO_QUERY,&info,sizeof(info),&info);
    CHECK(!e && info.boards==2 && info.sli==connected && info.peer_fbi_mb==(cvg || !connected ? 4u : 2u) && info.peer_tmus==2);
    CHECK(!vm_enable(&model) && !vm_enable(&peer_model));
    if (e) goto done;
    struct cm_voodoo_video *v=calloc(1,sizeof(*v)); CHECK(v);
    if (!v) goto done;
    v->resolution=7; v->ncol=2; v->naux=1;
    e=call(&thread_a,CM_VOODOO_OPEN_VIDEO,v,sizeof(*v),v);
    CHECK(!e && v->info.sli==connected && v->info.width==640 && v->info.height==480);
    CHECK(v->info.master_index==(swapped ? 1u : 0u));
    if (cvg && connected) CHECK(v->info.monitor==1 && v->info.peer_monitor==(swapped ? 0 : 1));
    if (cvg && !connected) CHECK(v->info.monitor==-1 && v->info.peer_monitor==-1);
    if (e) { free(v); goto done; }
    if (failure==3 || failure==6 || failure==8) {
        if (failure==3 || failure==8) {
            slave->hang=1;
            CHECK(call(&thread_a,CM_VOODOO_IDLE,NULL,0,NULL)==-32);
        } else model.hang=1; /* unconnected peer, master stalls during CLOSE */
        CHECK(!call(&thread_a,CM_VOODOO_CLOSE,NULL,0,NULL));
        CHECK(!monitor_3d() && !releases && !windows_returned && !wc_returned);
        uint64_t before=model.reads+model.writes+peer_model.reads+peer_model.writes;
        CHECK(call(&thread_a,CM_VOODOO_OPEN_VIDEO,v,sizeof(*v),NULL)==-32);
        CHECK(before==model.reads+model.writes+peer_model.reads+peer_model.writes);
        voodoo_power_down();
        voodoo_power_down();
        CHECK(unload_addin()<0 && module_live && !releases && !windows_returned && !wc_returned);
        free(v);
        goto failed_bind; /* deliberately retained failed writer, no fabricated recovery */
    }
    if (failure==4) {
        CHECK(!(model.fbi[VR_FBIINIT1] & (1u<<23)) && !(peer_model.fbi[VR_FBIINIT1] & (1u<<23)));
        CHECK(!call(&thread_a,CM_VOODOO_CLOSE,NULL,0,NULL));
        CHECK(!vm_enable(&model) && !vm_enable(&peer_model));
        free(v); goto done;
    }
    CHECK(v->info.mem_offset==vm_pages(&model) && vm_pages(&model)==vm_pages(&peer_model));
    CHECK(v->info.tiles_x==20 && model.fbi[VR_FBIINIT1] & (1u<<23));
    CHECK(peer_model.fbi[VR_FBIINIT1] & (1u<<23));
    CHECK(!cvg || (v->info.fifo_start==vm_fifo_start(&model) && v->info.fifo_start==vm_fifo_start(&peer_model)));
    CHECK(!cvg ? peer_model.cfg[4]==model.cfg[4] : peer_model.cfg[4]==0xd9000000u);
    CHECK(call(&thread_b,CM_VOODOO_PAIR_READY,&info,sizeof(info),NULL)==-13);
    CHECK(!call(&thread_a,CM_VOODOO_PAIR_VIDEO,v,sizeof(*v),v));
    uint64_t writes=model.writes+peer_model.writes;
    v->refresh=3;
    CHECK(call(&thread_a,CM_VOODOO_PAIR_VIDEO,v,sizeof(*v),NULL)==-22);
    CHECK(writes==model.writes+peer_model.writes); v->refresh=0;
    CHECK(!call(&thread_a,CM_VOODOO_PAIR_READY,&info,sizeof(info),&info));
    model.check=peer_model.check=1;
    struct {uint32_t words,flags,data[128];} stream={0};
    const uint32_t registers[]={VR_FBZMODE,VR_CLIPLEFTRIGHT,VR_CLIPBOTTOMTOP,VR_C1,VR_ZACOLOR,VR_FASTFILLCMD};
    const uint32_t values[]={VD_ENRECTCLIP|VD_RGBWRMASK|VD_ZAWRMASK|(1u<<VD_DRAWBUFFER_SHIFT),640,480,0xff0000u,0x3344u,0};
    stream.words=12;
    for (unsigned i=0;i<6;i++) {
        stream.data[i*2]=cvg ? PKT1(registers[i],1,0) : registers[i]<<2;
        stream.data[i*2+1]=values[i];
    }
    uint64_t mf=model.fills,sf=peer_model.fills;
    CHECK(!call(&thread_a,cvg ? CM_VOODOO_PACKETS : CM_VOODOO_RECORDS,&stream,8+12*4,NULL));
    CHECK(!call(&thread_a,CM_VOODOO_IDLE,NULL,0,NULL));
    CHECK(model.fills==mf+1 && peer_model.fills==sf+1);
    uint32_t filled;
    CHECK(vm_phys(master,1,4,0,&filled) && vm_fb_load16(master,filled)==0xf800);
    CHECK(vm_phys(slave,1,4,1,&filled) && vm_fb_load16(slave,filled)==0xf800);
    stream.words=2;
    stream.data[0]=cvg ? PKT1(VR_LFBMODE,1,0) : (uint32_t)VR_LFBMODE<<2;
    stream.data[1]=1u<<VD_LFB_WRITEBUF_SHIFT;
    CHECK(!call(&thread_a,cvg ? CM_VOODOO_PACKETS : CM_VOODOO_RECORDS,&stream,16,NULL));
    stream.words=64;
    for (unsigned y=0;y<32;y++) {
        stream.data[y*2]=VOODOO_REC_16BIT | (VD_LFB_ADDR+y*VD_LFB_STRIDE+8u);
        stream.data[y*2+1]=0x1000u+y;
    }
    CHECK(!call(&thread_a,CM_VOODOO_RECORDS,&stream,8+64*4,NULL));
    struct {struct cm_voodoo_read_buffer r; uint16_t pixels[32];} read={.r={4,0,1,32,CM_VOODOO_READ_BACK}};
    CHECK(!call(&thread_a,CM_VOODOO_READ_BUFFER,&read,sizeof(read),&read));
    for (unsigned y=0;y<32;y++) CHECK(read.pixels[y]==0x1000u+y);
    stream.words=2;
    stream.data[0]=cvg ? PKT1(VR_LFBMODE,1,0) : (uint32_t)VR_LFBMODE<<2;
    stream.data[1]=(1u<<VD_LFB_WRITEBUF_SHIFT)|(1u<<VD_LFB_READBUF_SHIFT);
    CHECK(!call(&thread_a,cvg ? CM_VOODOO_PACKETS : CM_VOODOO_RECORDS,&stream,16,NULL));
    for (unsigned y=0;y<32;y++) {
        struct cm_voodoo_lfb_access access={y*VD_LFB_STRIDE+8u,2,CM_VOODOO_LFB_LOAD,0};
        CHECK(!call(&thread_a,CM_VOODOO_LFB_ACCESS,&access,sizeof(access),&access));
        CHECK(access.value==0x1000u+y);
    }
    struct cm_voodoo_lfb_access access={0,4,CM_VOODOO_LFB_LOAD,0x10203040};
    uint64_t before=model.reads+model.writes+peer_model.reads+peer_model.writes;
    CHECK(call(&thread_b,CM_VOODOO_LFB_ACCESS,&access,sizeof(access),&access)==-13 && access.value==0x10203040);
    CHECK(call(&thread_a,CM_VOODOO_LFB_ACCESS,&access,sizeof(access)-1,NULL)==-22);
    unsigned char oversized[sizeof(access)+1]={0};
    memcpy(oversized,&access,sizeof(access));
    CHECK(call(&thread_a,CM_VOODOO_LFB_ACCESS,oversized,sizeof(oversized),NULL)==-22);
    CHECK(before==model.reads+model.writes+peer_model.reads+peer_model.writes);
    uint32_t at;
    CHECK(vm_phys(master,1,4,0,&at) && vm_fb_load16(master,at)==0x1000);
    CHECK(vm_phys(slave,1,4,1,&at) && vm_fb_load16(slave,at)==0x1001);
    CHECK(vm_phys(master,1,4,2,&at) && vm_fb_load16(master,at)==0x1002);
    CHECK(vm_phys(slave,1,4,3,&at) && vm_fb_load16(slave,at)==0x1003);
    {
        /* fx-tdfxfin Part 13 (review r1 finding 3): the PCI cycles of one
         * window operand on this pair (every register, LFB and
         * configuration access of both boards) against the bound that
         * ciuki/user_trap.h computes from the code: a halfword, an aligned
         * doubleword, a doubleword crossing two and a byte, on master and
         * slave scanlines, stored and loaded through the owner's operand
         * path. An operand crossing a 2048-byte scanline lies past x 1023,
         * beyond this 640-pixel mode: it is refused before any PCI cycle. */
        static const struct {uint32_t offset,bytes; int refused;} ops[]={{40u*VD_LFB_STRIDE+8u,2,0},
            {41u*VD_LFB_STRIDE+12u,4,0},{42u*VD_LFB_STRIDE+14u,4,0},{43u*VD_LFB_STRIDE+3u,1,0},
            {43u*VD_LFB_STRIDE+14u,4,0},{44u*VD_LFB_STRIDE+2046u,4,1},{45u*VD_LFB_STRIDE+2045u,4,1},
            {46u*VD_LFB_STRIDE+2047u,2,1}};
        uint64_t worst[2]={0,0};
        for (unsigned i=0;i<sizeof(ops)/sizeof(ops[0]);i++) for (unsigned store=0;store<2;store++) {
            struct cm_voodoo_lfb_access op={ops[i].offset,ops[i].bytes,store ? CM_VOODOO_LFB_STORE : CM_VOODOO_LFB_LOAD,0x5a6b7c8du};
            bus_trace=getenv("VOODOO_CYCLES")!=NULL;
            uint64_t before=bus_cycles;
            int e=call(&thread_a,CM_VOODOO_LFB_ACCESS,&op,sizeof(op),&op);
            uint64_t used=bus_cycles-before;
            CHECK(ops[i].refused ? e==-22 && !used : !e);
            bus_trace=false;
            if (used>worst[store]) worst[store]=used;
            if (getenv("VOODOO_CYCLES")) fprintf(stderr,"    op %u %s offset=%x bytes=%u: %llu cycles\n",i,store?"store":"load",
                ops[i].offset,ops[i].bytes,(unsigned long long)used);
        }
        /* The paths this run does not take (ciuki/user_trap.h): a ring
         * wrap 5, a second room poll 2 (Voodoo Graphics SLI: 16 with its
         * owner switches) and a second data phase 1; a load's wrap 5 and
         * second die's phase 1. */
        uint64_t store_bound=worst[1]+(cvg ? 5u+2u+1u : 16u+1u),load_bound=worst[0]+(cvg ? 5u : 0u)+1u;
        CHECK(worst[1] && worst[0] && store_bound<=USER_TRAP_OPERAND_CYCLES && load_bound<=USER_TRAP_OPERAND_CYCLES);
        if (cvg && connected) CHECK(store_bound==USER_TRAP_OPERAND_CYCLES); /* the arithmetic of user_trap.h */
        fprintf(stderr,"  %s: window operand PCI cycles: store %llu (worst %llu) load %llu (worst %llu), bound %u\n",name,
            (unsigned long long)worst[1],(unsigned long long)store_bound,(unsigned long long)worst[0],
            (unsigned long long)load_bound,USER_TRAP_OPERAND_CYCLES);
    }
    stream.words=2; stream.data[0]=VD_TEX_ADDR; stream.data[1]=0x12345678u;
    CHECK(!call(&thread_a,CM_VOODOO_RECORDS,&stream,16,NULL));
    CHECK(model.tex[0][0]==0x78 && peer_model.tex[0][0]==0x78);
    CHECK(!memcmp(model.tex[0],peer_model.tex[0],4));
    CHECK(!call(&thread_a,CM_VOODOO_IDLE,NULL,0,NULL));
    model.check=peer_model.check=0;
    CHECK(!call(&thread_a,CM_VOODOO_CLOSE,NULL,0,NULL));
    CHECK(!vm_enable(&model) && !vm_enable(&peer_model) && peer_model.cfg[4]==0xd9000000u);
    CHECK(!model.fifo_hits && !peer_model.fifo_hits && !model.outside && !peer_model.outside);
    CHECK(!call(&thread_a,CM_VOODOO_OPEN_VIDEO,v,sizeof(*v),v));
    struct cm_voodoo_relay relay={1};
    CHECK(!call(&thread_a,CM_VOODOO_RELAY,&relay,sizeof(relay),NULL) &&
        (master->fbi[VR_FBIINIT0]&VD_EN_VGA_PASSTHRU));
    display_addin_display_event(0,"dos");
    CHECK(!(master->fbi[VR_FBIINIT0]&VD_EN_VGA_PASSTHRU) && !call(&thread_a,CM_VOODOO_IDLE,NULL,0,NULL));
    display_addin_process_exit(&proc_a);
    CHECK(!vm_enable(&model) && !vm_enable(&peer_model) && peer_model.cfg[4]==0xd9000000u);
    free(v);
done:
    CHECK(!unload_addin() && releases==2 && windows_returned==2 && wc_returned==2);
failed_bind:
    vm_free(&model); vm_free(&peer_model);
    fprintf(stderr,"voodoo binding %s: %s\n",name,failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

/* Round 3: a CPU without PAT WC (Pentium II class). */
static int no_pat(bool refused)
{
    proc_a.pid = 41; thread_a.process = &proc_a;
    pat_wc = false; mtrr_ok = !refused;
    add_function(0x121a, 0x0002, 9, 0xd8000000u);
    vm_init(&model, 1, DAC_ICS, 4, 2, 4, 4);
    display_addin_boot();
    CHECK(mtrr_calls == 1 && mtrr_phys == 0xd8000000u && mtrr_wc_bytes == 8u << 20 && mtrr_uc_bytes == 4096u);
    CHECK(maps_before_mtrr == 0);
    CHECK(logged(refused ? "bar0=d8000000 cache=uc others=0" : "bar0=d8000000 cache=uc+mtrr-wc8 others=0"));
    struct cm_voodoo_info info = {0};
    uint64_t identity_reads = model.reads, identity_writes = model.writes;
    CHECK(call(&thread_a, CM_VOODOO_IDENTITY, &info, sizeof(info), &info) == 0);
    CHECK(info.device == 2 && !info.fbi_mb && !info.tmus);
    CHECK(model.reads == identity_reads && model.writes == identity_writes);
    CHECK(call(&thread_a, CM_VOODOO_QUERY, &info, sizeof(info), &info) == 0);
    CHECK(info.fbi_mb == 4 && info.tmus == 2 && info.tmu_mb[0] == 4 && info.tmu_mb[1] == 4);
    CHECK(model.init_violations == 0);
    CHECK(!unload_addin());
    /* fx-patwc: the WC and UC pairs given back once, after both aliases;
     * a refused request holds nothing to give back */
    if (refused) CHECK(mtrr_releases == 0);
    else CHECK(mtrr_releases == 1 && release_phys == 0xd8000000u && release_wc_bytes == 8u << 20 && maps_at_release == 2);
    vm_free(&model);
    fprintf(stderr, "voodoo binding %s: %s\n", refused ? "nopat-refused" : "nopat", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc>1 && !strncmp(argv[1],"pair-",5)) {
        bool cvg=strstr(argv[1],"sst1")==NULL;
        unsigned failure=strstr(argv[1],"claim") ? 1 : strstr(argv[1],"map") ? 2 :
            strstr(argv[1],"monitor-peer-hang") ? 8 : strstr(argv[1],"close-hang") ? 6 :
            strstr(argv[1],"hang") ? 3 : strstr(argv[1],"unconnected") ? 4 :
            strstr(argv[1],"monitor-peer") ? 7 : 0;
        return paired_binding(cvg,failure,argv[1]);
    }
    if (argc > 1 && !strcmp(argv[1], "nopat")) return no_pat(false);
    if (argc > 1 && !strcmp(argv[1], "nopat-refused")) return no_pat(true);
    proc_a.pid = 41; proc_b.pid = 42;
    static struct uaddr space_a, space_b;               /* Part 13: compared, never walked */
    proc_a.memory = &space_a; proc_b.memory = &space_b;
    thread_a.process = &proc_a; thread_b.process = &proc_b;
    struct cm_voodoo_info info = {0};

    /* no board: ENODEV, nothing claimed */
    add_function(0x8086, 0x7190, 0, 0xe0000000u);
    display_addin_boot();
    CHECK(claims == 0);
    CHECK(call(&thread_a, CM_VOODOO_QUERY, &info, sizeof(info), &info) == -19);

    /* a Voodoo2 then a Voodoo Graphics: the first is used, one reported */
    add_function(0x121a, 0x0002, 9, 0xd8000000u);
    add_function(0x121a, 0x0001, 10, 0xd9000000u);
    vm_init(&model, 1, DAC_ATT, 4, 2, 2, 2);
    display_addin_boot();
    CHECK(claims == 1 && resources[0].start == 0xd8000000u && resources[0].end == 0xd9000000u && activations == 1);
    CHECK(mapped_uc_bytes == 2u << 20 && mapped_wc_bytes == 14u << 20);
    CHECK(logged("[voodoo] board pci=121a:0002 rev=2 at=01:09.0 bar0=d8000000 cache=uc+wc others=1 detect=first-query "
                 "bringup=per-program shutdown=per-program"));
    CHECK(mtrr_calls == 0 && mtrr_releases == 0);                      /* PAT gives WC: no MTRR pair */
    CHECK(model.writes == 0 && model.init_enable_writes == 0);         /* point 8: identity only */

    /* Round 3: the first QUERY runs Glide's detection (grGlideInit's
     * sst1InitRegisters + sst1InitFillDeviceInfo); no video, relay or
     * command FIFO; round 5: then sst1InitShutdown (initEnable 0) */
    CHECK(call(&thread_a, CM_VOODOO_QUERY, &info, sizeof(info), &info) == 0);
    CHECK(info.device == 2 && info.fbi_mb == 4 && info.tmus == 2 && info.tmu_mb[0] == 2 && info.tmu_mb[1] == 2);
    CHECK(info.dac == 2 && info.width == 0 && !info.fullscreen);
    CHECK(logged("[voodoo] detect pci=121a:0002 dac=2 fbi=4MB tmus=2 tmu=2/2MB pid=41"));
    CHECK(!monitor_3d() && model.enable_log[model.enable_log_n - 1] == 0 && model.vclk_enable_writes == 0);
    uint64_t si = model.siprocess_writes;
    uint64_t reads = model.reads, writes = model.writes;
    memset(&info, 0, sizeof(info));
    CHECK(call(&thread_b, CM_VOODOO_QUERY, &info, sizeof(info), &info) == 0);    /* kept: no board access */
    CHECK(info.fbi_mb == 4 && info.tmus == 2 && model.reads == reads && model.writes == writes);
    if (argc > 1) ini_binding(argv[1]);
    video_binding();

    /* record bounds: wrong kind, oversized, bad size */
    struct ciuki_w32_render3d_args bad = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = CIUKI_DRM_VOODOO_TOKEN,
                                          .resource = CM_VOODOO_QUERY, .address = USER_BASE, .bytes = sizeof(info)};
    voodoo_render3d_call(&thread_a, &bad);
    CHECK(!bad.result && bad.error == 22);
    /* fx-integfix6: the generic route takes only an add-in board's token and
     * checks the wire arguments before the board's call */
    uint32_t routed = 1;
    struct ciuki_w32_render3d_args other = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL, .token = 7,
                                            .resource = CM_VOODOO_QUERY, .address = USER_BASE, .bytes = sizeof(info)};
    CHECK(!display_addin_route(&thread_a, &other, &routed) && routed == 1 && !other.error);
    other.token = CIUKI_DRM_VOODOO_TOKEN; other.action = CIUKI_R3D_PRESENT;
    CHECK(!display_addin_route(&thread_a, &other, &routed) && routed == 1 && !other.error);
    other.action = CIUKI_R3D_DRM; other.error = 5;                     /* a reply field set by the caller */
    CHECK(display_addin_route(&thread_a, &other, &routed) && routed == 0 && other.error == 22 && !other.result);
    other.error = 0; other.address = 0;                                /* bytes without an address */
    CHECK(display_addin_route(&thread_a, &other, &routed) && other.error == 22 && !other.result);
    CHECK(call(&thread_a, CM_VOODOO_RELAY, &info, sizeof(info), NULL) == -22);

    /* OPEN full screen through the token: the board takes the monitor */
    struct cm_voodoo_open open = {640, 480, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    memset(&info, 0, sizeof(info));
    memcpy(&info, &open, sizeof(open));
    for (int t = 0; t < 2; t++) memset(model.tex[t], 0x5a, (size_t)model.tmu_mb[t] << 20);
    CHECK(call(&thread_a, CM_VOODOO_OPEN, &info, sizeof(info), &info) == 0);
    CHECK(info.fullscreen == 1 && info.width == 640 && info.tmus == 2 && monitor_3d());
    CHECK(logged("[voodoo] relay 3d pid=41"));
    CHECK(logged("[voodoo] start pci=121a:0002 dac=2 fbi=4MB tmus=2 tmu=2/2MB grx=70MHz mode=640x480@60"));
    CHECK(logged("fullscreen=1 monitor=1 texclear=1 pid=41"));
    CHECK(model.siprocess_writes > si);                                /* round 5: the program's own bring-up */
    si = model.siprocess_writes;
    CHECK(model.tex[0][12345] == 0 && model.tex[1][(2u << 20) - 1] == 0);
    struct cm_voodoo_info second = {0};
    memcpy(&second, &open, sizeof(open));
    CHECK(call(&thread_b, CM_VOODOO_OPEN, &second, sizeof(second), &second) == -16);   /* one session per board */

    /* Scalar/RGB arguments and setting text are copied by the real binding;
     * the returned table is the result of original kernel GammaRGB. */
    union { max_align_t alignment; uint8_t bytes[sizeof(struct cm_voodoo_gamma_value)+4]; } gamma_store = {0};
    struct cm_voodoo_gamma_value *gamma = (void *)gamma_store.bytes;
    const double gamma_values[3] = {1.7, 2.1, 0.8};
    gamma->kind = CM_VOODOO_GAMMA_RGB;
    memcpy(gamma->value_bits, gamma_values, sizeof(gamma_values));
    gamma->setting_bytes[1] = 4;
    memcpy(gamma->settings, "2.6", 4);
    CHECK(call(&thread_b, CM_VOODOO_GAMMA_VALUE, gamma, sizeof(*gamma)+4, gamma) == -13);
    CHECK(call(&thread_a, CM_VOODOO_GAMMA_VALUE, gamma, sizeof(*gamma)+3, gamma) == -22);
    CHECK(call(&thread_a, CM_VOODOO_GAMMA_VALUE, gamma, sizeof(*gamma)+4, gamma) == 0);
    CHECK(gamma->table.red[16] == (uint8_t)(model.clut[16] >> 16));
    CHECK(gamma->table.green[16] == (uint8_t)(model.clut[16] >> 8));
    CHECK(gamma->table.blue[16] == (uint8_t)model.clut[16]);
    CHECK(gamma->table.green[16] == (unsigned)(pow(128.0f/255.0f, 1.0/4.2)*255.0+0.5));
    CHECK(model.clut[32] == 0xffffffu);

    /* PACKETS: a red triangle into the back buffer, then a swap */
    model.check = 1;
    uint32_t w[64], n = 0;
    w[n++] = 0; w[n++] = 0;                                      /* cm_voodoo_submit header, filled below */
    w[n++] = PKT1(VR_FBZCOLORPATH, 7, 1);
    w[n++] = VD_RGBSEL_C1; w[n++] = 0; w[n++] = 0; w[n++] = VD_ENRECTCLIP | VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT);
    w[n++] = 0; w[n++] = 640u; w[n++] = 480u;
    w[n++] = PKT1(VR_C1, 1, 0); w[n++] = 0xff0000u;
    w[n++] = PKT1(VR_SSETUPMODE, 1, 0); w[n++] = 3u;
    w[n++] = 3u | (3u << 6) | (3u << 10) | VD_PKT3_PACKED;
    const float v[3][2] = {{100, 100}, {300, 120}, {150, 300}};
    for (int i = 0; i < 3; i++) { w[n++] = fbits(v[i][0]); w[n++] = fbits(v[i][1]); w[n++] = 0xffff0000u; }
    w[n++] = PKT1(VR_SWAPBUFFERCMD, 1, 0); w[n++] = 0;
    w[0] = n - 2; w[1] = 0;
    uint64_t pixels = model.pixels;
    CHECK(call(&thread_a, CM_VOODOO_PACKETS, w, n * 4u, NULL) == 0);
    CHECK(model.pixels > pixels + 1000 && model.outside == 0 && model.fifo_hits == 0 && model.swaps == 1);

    /* READ in bands: 640x480 RGB565 of the front buffer (the triangle) */
    struct cm_voodoo_read r = {0, 0, 640, 480};
    memset(user, 0, sizeof(r) + 640u * 480u * 2u);
    memcpy(user, &r, sizeof(r));
    struct ciuki_w32_render3d_args ra = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL, .token = CIUKI_DRM_VOODOO_TOKEN,
                                         .resource = CM_VOODOO_READ, .address = USER_BASE, .bytes = sizeof(r) + 640u * 480u * 2u};
    voodoo_render3d_call(&thread_a, &ra);
    CHECK(ra.result == 1 && ra.error == 0);
    const uint16_t *px = (const uint16_t *)(user + sizeof(r));
    CHECK(px[150 * 640 + 180] == 0xf800u && px[10 * 640 + 10] == 0);
    CHECK(drains > 0);
    /* READ_BUFFER (Glide's grLfbLock READ_ONLY / grLfbReadRegion) in bands:
     * the front buffer holds the triangle, the back buffer (cleared at OPEN) not */
    for (uint32_t which = CM_VOODOO_READ_FRONT; which <= CM_VOODOO_READ_BACK; which++) {
        struct cm_voodoo_read_buffer rb = {100, 100, 320, 240, which};
        memset(user, 0x77, sizeof(rb) + 320u * 240u * 2u);
        memcpy(user, &rb, sizeof(rb));
        struct ciuki_w32_render3d_args ba = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL,
                                             .token = CIUKI_DRM_VOODOO_TOKEN, .resource = CM_VOODOO_READ_BUFFER,
                                             .address = USER_BASE, .bytes = sizeof(rb) + 320u * 240u * 2u};
        voodoo_render3d_call(&thread_a, &ba);
        CHECK(ba.result == 1);
        const uint16_t *q = (const uint16_t *)(user + sizeof(rb));
        CHECK(q[(150 - 100) * 320 + (180 - 100)] == (which == CM_VOODOO_READ_FRONT ? 0xf800u : 0u));
        CHECK(q[319 * 0 + 5] == 0 && q[239 * 320 + 319] == 0);
    }
    ra.result = 0; ra.bytes = sizeof(r) + 100u;                       /* pixels do not fit: refused */
    voodoo_render3d_call(&thread_a, &ra);
    CHECK(!ra.result && ra.error == 22);

    /* fx-tdfxfin Part 11: the returned-pointer LFB range. Registration
     * takes a page-aligned user range of exactly the LFB aperture; a page
     * fault of the session's process inside it reaches the executor with
     * that window, and each operand reaches the board through the owner. */
    {
        struct cm_voodoo_lfb_trap trap = {0x10000000u, CM_VOODOO_LFB_TRAP_BYTES, 1u};
        struct cm_voodoo_lfb_trap low = {0x1000u, CM_VOODOO_LFB_TRAP_BYTES, 1u};
        struct cm_voodoo_lfb_trap high = {0xbfe00000u, CM_VOODOO_LFB_TRAP_BYTES, 1u};
        struct cm_voodoo_lfb_trap odd = {0x10000800u, CM_VOODOO_LFB_TRAP_BYTES, 1u};
        CHECK(call(&thread_a, CM_VOODOO_LFB_TRAP, &low, sizeof(low), NULL) == -22);     /* below the image base */
        CHECK(call(&thread_a, CM_VOODOO_LFB_TRAP, &high, sizeof(high), NULL) == -22);   /* into kernel space */
        CHECK(call(&thread_a, CM_VOODOO_LFB_TRAP, &odd, sizeof(odd), NULL) == -22);     /* not page aligned */
        CHECK(call(&thread_b, CM_VOODOO_LFB_TRAP, &trap, sizeof(trap), NULL) == -13);   /* not the session */
        struct trap_frame tf = {.vector = 14, .err = 7, .eip = 0x00401000u, .cs = 0x1b};
        struct user_trap_page resolve = {0, 0};
        memset(&executor, 0, sizeof(executor));
        CHECK(!display_addin_user_fault(&thread_a, &tf, &(uint32_t){0x10000040u}, &resolve) && executor.calls == 0);   /* nothing registered */
        CHECK(call(&thread_a, CM_VOODOO_LFB_TRAP, &trap, sizeof(trap), NULL) == 0);
        uint32_t mode = (1u << VD_LFB_WRITEBUF_SHIFT);                     /* raw 565 into the back buffer */
        uint32_t lw[4] = {2, 0, PKT1(VR_LFBMODE, 1, 0), mode};
        CHECK(call(&thread_a, CM_VOODOO_PACKETS, lw, sizeof(lw), NULL) == 0);
        uint64_t operands = model.lfb_operands;
        executor.resume = true;
        uint32_t at = 0x10000000u + 30u * 2048u + 2u * 40u;                 /* pixel (40, 30) */
        CHECK(display_addin_user_fault(&thread_a, &tf, &(uint32_t){at}, &resolve));
        CHECK(executor.calls == 1 && executor.base == 0x10000000u && executor.bytes == CM_VOODOO_LFB_TRAP_BYTES &&
              executor.address == at && executor.operand_result == 0 && tf.eip == 0x00401003u);
        CHECK(model.lfb_operands == operands + 1 && model.last_lfb_at == VD_LFB_ADDR + 30u * 2048u + 80u &&
              model.last_lfb_bytes == 2u);
        uint32_t phys;
        CHECK(vm_phys(&model, 1, 40, 30, &phys) && vm_fb_load16(&model, phys) == 0x07e0u);
        CHECK(!display_addin_user_fault(&thread_b, &tf, &(uint32_t){at}, &resolve) && executor.calls == 1);           /* another process */
        CHECK(!display_addin_user_fault(&thread_a, &tf, &(uint32_t){0x10400000u}, &resolve) && executor.calls == 1);  /* past the range */
        tf.vector = 13;
        CHECK(!display_addin_user_fault(&thread_a, &tf, &(uint32_t){at}, &resolve) && executor.calls == 1);           /* not a page fault */
        tf.vector = 14;
        executor.resume = false;                                            /* not executed: the fault stands */
        uint32_t cr2 = at;
        executor.cr2 = 0x00500ffcu;                                         /* Part 13: an ordinary operand faulted */
        /* Part 14 (review r2 finding 2): its page was only not resident
         * under the board's lock: the record names it for arch/trap.c to
         * resolve, and the once-per-session delivered-fault line stays free
         * for a fault the program really takes */
        executor.resolvable = true;
        CHECK(!display_addin_user_fault(&thread_a, &tf, &cr2, &resolve) && executor.calls == 2 && tf.vector == 14 &&
              cr2 == 0x00500ffcu && resolve.address == 0x00500ffcu && resolve.err == 6u);
        CHECK(!logged("[voodoo] lfb trap"));
        executor.resolvable = false;                                        /* a page fault the program takes */
        cr2 = at;
        resolve = (struct user_trap_page){0, 0};
        CHECK(!display_addin_user_fault(&thread_a, &tf, &cr2, &resolve) && executor.calls == 3 && tf.vector == 14 &&
              cr2 == 0x00500ffcu && !resolve.address);
        executor.cr2 = 0;
        CHECK(logged("[voodoo] lfb trap pid=41 eip=00401003 address=1000f050 status=0 error=0"));
        /* Part 12: the single-step #DB of a copy armed on this window */
        {
            struct trap_frame db = {.vector = 1, .eip = 0x00a00007u, .cs = 0x1b};
            uint32_t cr2 = 0;
            struct user_trap_page step_resolve = {0, 0};
            memset(&stepper, 0, sizeof(stepper));
            CHECK(display_addin_user_step(&thread_a, &db, &cr2, &step_resolve) == 0 && stepper.calls == 0);   /* nothing armed */
            stepper.window = at;
            stepper.resume = true;
            operands = model.lfb_operands;
            CHECK(display_addin_user_step(&thread_a, &db, &cr2, &step_resolve) == 1 && stepper.calls == 1 &&
                  stepper.base == 0x10000000u && stepper.bytes == CM_VOODOO_LFB_TRAP_BYTES && db.eip == 0x00401010u &&
                  stepper.result && !step_resolve.address);
            CHECK(model.lfb_operands == operands + 1 && vm_phys(&model, 1, 40, 30, &phys) &&
                  vm_fb_load16(&model, phys) == 0x001fu);
            CHECK(display_addin_user_step(&thread_b, &db, &cr2, &step_resolve) == 0 && stepper.calls == 1);    /* another process */
            db.vector = 14;
            CHECK(display_addin_user_step(&thread_a, &db, &cr2, &step_resolve) == 0 && stepper.calls == 1);    /* not a #DB */
            db.vector = 1;
            stepper.window = 0x10400000u;
            CHECK(display_addin_user_step(&thread_a, &db, &cr2, &step_resolve) == 0 && stepper.calls == 1);    /* not the window */
            stepper.window = at;
            stepper.resume = false;                                         /* not completed: delivered */
            CHECK(display_addin_user_step(&thread_a, &db, &cr2, &step_resolve) == 2 && stepper.calls == 2 &&
                  db.vector == 14 && !step_resolve.address);
            /* Part 15 (review r3 finding 1): a page the completion found not
             * resident under the board's lock is passed out (the copy
             * undone) for arch/trap.c to resolve after the lock; no board
             * operand was made and the board's lock is released */
            db = (struct trap_frame){.vector = 1, .eip = 0x00a00007u, .cs = 0x1b};
            stepper.resolvable = true;
            operands = model.lfb_operands;
            CHECK(display_addin_user_step(&thread_a, &db, &cr2, &step_resolve) == 2 && stepper.calls == 3 &&
                  db.vector == 14 && db.eip == 0x00401000u && cr2 == 0x00500ffeu &&
                  step_resolve.address == 0x00500ffeu && step_resolve.err == 6u &&
                  model.lfb_operands == operands && !lock_held);
            stepper.resolvable = false;
            stepper.window = 0;
        }
        /* Part 13 (review r1 finding 5): a syscall buffer in the window,
         * as read(2)/ReadFile copy it: aligned doubleword operands (a word
         * at the unaligned edge), USER_TRAP_ELEMENTS per hold of the board
         * lock, a preemption point between holds */
        {
            CHECK(trap_set.calls && trap_set.u == proc_a.memory && trap_set.base == 0x10000000u &&
                  trap_set.bytes == CM_VOODOO_LFB_TRAP_BYTES);
            uint8_t pixels[70], back[70];
            for (unsigned i = 0; i < sizeof(pixels); i++) pixels[i] = (uint8_t)(0x31 + i);
            uint32_t done = 0;
            unsigned points = preempt_points;
            operands = model.lfb_operands;
            CHECK(display_addin_user_access(proc_a.memory, at + 2u, pixels, sizeof(pixels), true, &done) == 0 &&
                  done == sizeof(pixels));
            CHECK(model.lfb_operands == operands + 18u && preempt_points == points + 1u && !lock_held);
            CHECK(vm_phys(&model, 1, 41, 30, &phys) && vm_fb_load16(&model, phys) == 0x3231u);
            uint32_t mode2 = (1u << VD_LFB_WRITEBUF_SHIFT) | (1u << VD_LFB_READBUF_SHIFT);
            uint32_t rw[4] = {2, 0, PKT1(VR_LFBMODE, 1, 0), mode2};
            CHECK(call(&thread_a, CM_VOODOO_PACKETS, rw, sizeof(rw), NULL) == 0);
            CHECK(display_addin_user_access(proc_a.memory, at + 2u, back, sizeof(back), false, &done) == 0 &&
                  done == sizeof(back) && !memcmp(back, pixels, sizeof(back)));
            CHECK(call(&thread_a, CM_VOODOO_PACKETS, lw, sizeof(lw), NULL) == 0);
            /* another space, or past the window: not this board's (-EFAULT) */
            static struct uaddr other;
            CHECK(display_addin_user_access(&other, at, pixels, 4, true, &done) == -EFAULT && !done);
            CHECK(display_addin_user_access(proc_a.memory, 0x10000000u + CM_VOODOO_LFB_TRAP_BYTES - 2u, pixels, 4,
                                            true, &done) == -EFAULT && !done);
            /* from the trap path itself (the lock is held): refused */
            executor.reenter = proc_a.memory;
            executor.resume = true;
            CHECK(display_addin_user_fault(&thread_a, &tf, &(uint32_t){at}, &resolve) && executor.reenter_result == -EDEADLK);
            executor.reenter = NULL;
            executor.resume = false;
            tf.eip = 0x00401000u;
            /* finding 4: an operand the board refuses (x = 700 is past the
             * 640-pixel width) is retired, counted, logged once and reported
             * by CM_VOODOO_LFB_CHECK (then cleared) */
            uint8_t beyond[2] = {0x55, 0x66};
            operands = model.lfb_operands;
            CHECK(display_addin_user_access(proc_a.memory, 0x10000000u + 30u * 2048u + 1400u, beyond, 2, true, &done) == 0 &&
                  done == 2 && model.lfb_operands == operands);
            CHECK(logged("[voodoo] lfb retired pid=41 error=-22 retired=1"));
            CHECK(call(&thread_a, CM_VOODOO_LFB_CHECK, NULL, 0, NULL) == -22);
            CHECK(call(&thread_a, CM_VOODOO_LFB_CHECK, NULL, 0, NULL) == 0);
        }
        trap.enable = 0;
        CHECK(call(&thread_a, CM_VOODOO_LFB_TRAP, &trap, sizeof(trap), NULL) == 0);
        CHECK(trap_set.u == proc_a.memory && !trap_set.base && !trap_set.bytes);
        CHECK(!display_addin_user_fault(&thread_a, &tf, &(uint32_t){at}, &resolve) && executor.calls == 4);
        uint32_t back[4] = {2, 0, PKT1(VR_LFBMODE, 1, 0), 0};
        CHECK(call(&thread_a, CM_VOODOO_PACKETS, back, sizeof(back), NULL) == 0);
    }

    /* presenter: a lease granted to another program revokes the relay;
     * one granted to the board's own program does not */
    voodoo_display_event(41, "grant");
    CHECK(monitor_3d());
    voodoo_display_event(42, "grant");
    CHECK(!monitor_3d() && logged("[voodoo] relay revoked pid=41 reason=grant"));
    struct cm_voodoo_relay relay = {1};
    CHECK(call(&thread_a, CM_VOODOO_RELAY, &relay, sizeof(relay), NULL) == 0 && monitor_3d());
    /* the lock is busy: the revocation waits for the holder's unlock */
    lock_busy = true;
    display_addin_display_event(0, "attention");                       /* fx-integfix6: the generic broadcast */
    lock_busy = false;
    CHECK(monitor_3d());
    CHECK(call(&thread_a, CM_VOODOO_IDLE, &relay, sizeof(relay), NULL) == -22);   /* IDLE takes no record */
    CHECK(monitor_3d());                                    /* (a refused call takes no lock) */
    CHECK(call(&thread_a, CM_VOODOO_IDLE, NULL, 0, NULL) == 0);
    CHECK(!monitor_3d() && logged("reason=attention"));
    /* another program holds a full-screen lease: the relay is refused */
    lease_active = true; lease_holder = 42;
    CHECK(call(&thread_a, CM_VOODOO_RELAY, &relay, sizeof(relay), NULL) == -16 && !monitor_3d());
    lease_holder = 41;                                                 /* the board's own program's lease */
    CHECK(call(&thread_a, CM_VOODOO_RELAY, &relay, sizeof(relay), NULL) == 0 && monitor_3d());
    lease_active = false;

    /* process exit: relay back, then grGlideShutdown's sst1InitShutdown as
     * DllMain's DLL_PROCESS_DETACH runs it (round 5): initEnable 0 */
    display_addin_process_exit(&proc_b);                              /* not the owner: nothing */
    CHECK(monitor_3d());
    display_addin_process_exit(&proc_a);                              /* fx-integfix6: the generic broadcast */
    CHECK(!monitor_3d() && logged("[voodoo] close pid=41 reason=exit result=0"));
    CHECK(model.enable_log[model.enable_log_n - 1] == 0 && !(model.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO));
    CHECK(!(model.fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH));
    CHECK(call(&thread_a, CM_VOODOO_IDLE, NULL, 0, NULL) == -19);   /* no session */

    /* point 9 through the binding: DOS owns the screen, OPEN(FULLSCREEN)
     * opens windowed */
    dos_fullscreen = true;
    memset(&info, 0, sizeof(info));
    memcpy(&info, &open, sizeof(open));
    CHECK(call(&thread_b, CM_VOODOO_OPEN, &info, sizeof(info), &info) == 0);
    CHECK(info.fullscreen == 0 && !monitor_3d());
    CHECK(unload_addin()==-EBUSY && !releases && module_live);
    dos_fullscreen = false;
    voodoo_process_exit(&proc_b);
    CHECK(logged("[voodoo] close pid=42 reason=exit result=0"));
    CHECK(model.siprocess_writes > si && model.enable_log[model.enable_log_n - 1] == 0);   /* its own bring-up, shut down */
    si = model.siprocess_writes;

    /* Round 5 (point 1): no standby hook (the 3dfx Windows 9x driver has
     * no APM handling); the terminal shutdown records its stage and ends a
     * session whose process is still there with sst1InitShutdown; a busy
     * lock past the deadline gives the relay back without the shutdown. */
    memset(&info, 0, sizeof(info));
    memcpy(&info, &open, sizeof(open));
    CHECK(call(&thread_b, CM_VOODOO_OPEN, &info, sizeof(info), &info) == 0 && info.fullscreen && monitor_3d());
    CHECK(model.siprocess_writes > si);                                 /* brought up again */
    lock_busy = true;
    voodoo_power_down();
    lock_busy = false;
    CHECK(logged("[voodoo] power shutdown result=busy") && !strcmp(stages, "voodoo"));
    CHECK(call(&thread_b, CM_VOODOO_IDLE, NULL, 0, NULL) == 0 && !monitor_3d());   /* the holder applied it */
    CHECK(model.enable_log[model.enable_log_n - 1] != 0);               /* the session still holds the board */
    display_addin_power_down();                                         /* fx-integfix6: the generic broadcast */
    CHECK(logged("[voodoo] power shutdown pid=42 shutdown=1 result=0") && !strcmp(stages, "voodoo,voodoo"));
    voodoo_process_exit(&proc_b);                                       /* the LOST session's process ends */
    CHECK(logged("[voodoo] close pid=42 reason=exit result=0"));
    CHECK(model.enable_log[model.enable_log_n - 1] == 0 && !monitor_3d());
    memset(&info, 0, sizeof(info));
    memcpy(&info, &open, sizeof(open));
    uint64_t after = model.writes;
    CHECK(call(&thread_b, CM_VOODOO_OPEN, &info, sizeof(info), &info) == -19 && model.writes == after);

    /* PCI configuration allowlist: exactly the upstream sequences' writes */
    unsigned allowed = 0;
    for (uint32_t off = 0; off < 0x100u; off += 4u) allowed += voodoo_config_write_allowed(off);
    CHECK(allowed == 6);
    CHECK(voodoo_config_write_allowed(0x40) && voodoo_config_write_allowed(0x54) && !voodoo_config_write_allowed(0x10) &&
          !voodoo_config_write_allowed(0x04));
    CHECK(model.init_violations == 0);
    CHECK(releases == 0);
    CHECK(!unload_addin() && !module_live && releases==1 && windows_returned==1 && wc_returned==1);
    CHECK(call(&thread_a, CM_VOODOO_QUERY, &info, sizeof(info), &info)==-ENODEV);
    unsigned loads_before=module_loads;
    admission=false;display_addin_boot();CHECK(!module_live && module_loads==loads_before);
    admission=true;
    const struct kmod_device reload_dev={.kind=KMOD_DEVICE_PCI,.bus=1,.dev=9,.vendor=0x121a,.device=2};
    struct kmod_error reload_error;
    CHECK(!addin_class->rebind(&reload_dev,&reload_error) && last_context==KMOD_CONTEXT_WORKER);
    CHECK(module_live && module_loads==loads_before+1);
    CHECK(call(&thread_a, CM_VOODOO_QUERY, &info, sizeof(info), &info)==0);
    module_entries=1;CHECK(unload_addin()==-EBUSY && module_live);module_entries=0;
    lock_busy=true;CHECK(unload_addin()==-EBUSY && module_live);lock_busy=false;
    CHECK(!unload_addin() && releases==2 && windows_returned==2 && wc_returned==2);
    CHECK(module_calls==module_leaves && !module_entries && module_exits==module_loads);
    fprintf(stderr,"addin module: session/drain refusal, absent token, policy, cleanup and reload PASS\n");
    (void)vm_now; (void)vm_delay;                                    /* the binding's clock is ktime_cycles */
    vm_free(&model);
    fprintf(stderr, "voodoo binding: %s (%u locks)\n", failures ? "FAIL" : "PASS", lock_count);
    return failures ? 1 : 0;
}
