/* Native kernel BO VM on the original i915 module. Only CPU PTE transport
 * is replaced with mmap; kernel_pde_test exercises the production VMM.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main i915_ioctl_fixture_main
#include "i915_port_test.c"
#undef main
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include "../../src/kernel/drivers/video/linuxdrm/native_vm_kernel.h"

static struct task caller, other_task;
_Static_assert((DRM_IOCTL_I915_GEM_SET_DOMAIN & 0xffffu) == 0x645fu &&
               I915_GEM_DOMAIN_GTT == 0x40 && sizeof(struct drm_i915_gem_set_domain) == 12,
               "pinned native caller domain oracle");
struct task *g_current = &caller;
static uint32_t cpu_flags = 0x200, fault_address;
uint32_t ldn_test_irq_save(void) { uint32_t f = cpu_flags; cpu_flags &= ~0x200u; return f; }
void ldn_test_irq_restore(uint32_t f) { cpu_flags = f; }
uint32_t ldn_test_cr2(void) { return fault_address; }
int w32_render3d_locked(int (*fn)(void *), void *arg) { return fn(arg); }

struct host_alias { struct host_alias *next; struct vmm_alias *view; };
static struct host_alias *host_aliases;
static unsigned inserts, revokes, releases, allocated, fail_alloc;
static int fail_reserve, fail_insert, fail_release, access_error, result_error;
static struct linuxdrm_native native;
static int access_owner(void *ctx, struct linuxdrm_device *dev, uint32_t generation)
{ CHECK(ctx == &native && dev == linuxdrm_bound() && generation == 3); return access_error; }
static int result_owner(void *ctx, int e) { CHECK(ctx == &native); return e ? e : result_error; }
static void *allocate_owner(void *ctx, size_t bytes)
{
    CHECK(ctx == &native);
    if (fail_alloc) { fail_alloc--; return NULL; }
    void *p = calloc(1, bytes); if (p) allocated++; return p;
}
static void free_owner(void *ctx, void *p) { CHECK(ctx == &native && allocated); allocated--; free(p); }
int vmm_alias_reserve(struct vmm_alias *v, uint32_t pages)
{
    if (fail_reserve) return fail_reserve;
    CHECK(v && !v->address && pages);
    struct host_alias *h = calloc(1, sizeof(*h)); CHECK(h);
    /* MAP_32BIT is 0x40 on this x86-64 host; it is CPU transport, never an
     * address policy in the kernel. A guard follows every reservation. */
    void *p = mmap(NULL, (size_t)(pages + 1) * 4096u, MODEL_PROT_NONE,
                   MODEL_MAP_PRIVATE | MODEL_MAP_ANONYMOUS | 0x40, -1, 0);
    CHECK(p != (void *)(intptr_t)-1 && (uintptr_t)p <= UINT32_MAX);
    v->address = (uint32_t)(uintptr_t)p; v->pages = pages;
    h->view = v; h->next = host_aliases; host_aliases = h;
    return 0;
}
int vmm_alias_insert(struct vmm_alias *v, uint32_t index, uint32_t frame, int caching, bool ram, bool writable)
{
    if (fail_insert) return fail_insert;
    CHECK(v && index < v->pages && !(frame & 4095u) && cpu_flags & 0x200u);
    uint32_t bus = frame;
    if (!ram) {
        CHECK(frame >= GMADR_BUS && frame - GMADR_BUS < APERTURE && caching == LINUXDRM_CACHING_WC);
        bus = M.gtt[(frame - GMADR_BUS) / 4096u] & ~4095u;
    } else CHECK(caching >= LINUXDRM_CACHING_CACHED && caching <= LINUXDRM_CACHING_UC);
    int fd = model_ram_fd;
    off_t offset = bus - WINDOW_BUS;
    if (bus >= SCAN_BUS && bus - SCAN_BUS < SCAN_BYTES) { fd = model_scan_fd; offset = bus - SCAN_BUS; }
    else CHECK(bus >= WINDOW_BUS && bus - WINDOW_BUS < (RAM_PAGES + OWNER_PAGES) * 4096u);
    void *p = (void *)(uintptr_t)(v->address + index * 4096u);
    CHECK(mmap(p, 4096, MODEL_PROT_READ | (writable ? MODEL_PROT_WRITE : 0),
                MODEL_MAP_SHARED | MODEL_MAP_FIXED, fd, offset) == p);
    inserts++;
    return 0;
}
void vmm_alias_revoke(struct vmm_alias *v, uint32_t first, uint32_t pages)
{
    CHECK(v && first < v->pages && pages <= v->pages - first);
    void *p = (void *)(uintptr_t)(v->address + first * 4096u);
    CHECK(mmap(p, (size_t)pages * 4096u, MODEL_PROT_NONE,
               MODEL_MAP_PRIVATE | MODEL_MAP_ANONYMOUS | MODEL_MAP_FIXED, -1, 0) == p);
    revokes++;
}
int vmm_alias_release(struct vmm_alias *v)
{
    if (fail_release) return fail_release;
    struct host_alias **link = &host_aliases;
    while (*link && (*link)->view != v) link = &(*link)->next;
    CHECK(*link);
    CHECK(!munmap((void *)(uintptr_t)v->address, (size_t)(v->pages + 1) * 4096u));
    struct host_alias *h = *link; *link = h->next; free(h); memset(v, 0, sizeof(*v));
    releases++;
    return 0;
}

static struct trap_frame fault(uintptr_t address, uint32_t error)
{
    fault_address = (uint32_t)address;
    return (struct trap_frame){ .vector = 14, .cs = 8, .eflags = 0x200, .eip = 0x1234, .err = error };
}
static int resolve(uintptr_t address, uint32_t error)
{
    struct trap_frame tf = fault(address, error);
    cpu_flags = 0; /* interrupt-gate entry, before CPU trap accounting */
    CHECK(linuxdrm_native_kernel_exception(&tf));
    if (tf.eip != 0x1234) {
        CHECK(!(tf.eflags & (0x200 | 0x100 | 0x400)));
        /* Model IRET to the actual compiled fixup. This host binary is
         * non-PIE so the trap frame's i386 eip names that exact function. */
        ((void (*)(void))(uintptr_t)tf.eip)();
        CHECK(false);
    }
    CHECK(!cpu_flags);
    cpu_flags = 0x200;
    return 0;
}
struct draw { uintptr_t cpu, second, gtt; uint32_t handle; struct linuxdrm_file *file; void *ctx, *token; };
static int pixels(void *arg)
{
    struct draw *d = arg;
    CHECK(native.executions);
    CHECK(!resolve(d->cpu, 2));
    volatile unsigned char *p = (void *)d->cpu;
    p[0] = 0x81;
    CHECK(!resolve(d->cpu + 8191, 2)); p[8191] = 0x39;
    CHECK(!resolve(d->second, 0) && *(volatile unsigned char *)d->second == 0x81);
    CHECK(!resolve(d->gtt, 0) && *(volatile unsigned char *)d->gtt == 0x81);
    CHECK(!resolve(d->gtt + 8191, 0) && *((volatile unsigned char *)d->gtt + 8191) == 0x39);
    struct trap_frame tf = fault(d->cpu + 8192, 0);
    CHECK(!linuxdrm_native_kernel_exception(&tf)); /* guard/outside alias */
    tf = fault(d->cpu, 0); tf.cs = 3;
    CHECK(!linuxdrm_native_kernel_exception(&tf));
    tf.cs = 8; tf.eflags |= 0x20000;
    CHECK(!linuxdrm_native_kernel_exception(&tf));
    tf.eflags = 0;
    CHECK(!linuxdrm_native_kernel_exception(&tf));
    tf.eflags = 0x200;
    for (unsigned bit = 2; bit <= 4; bit++) {
        tf.err = 1u << bit;
        CHECK(!linuxdrm_native_kernel_exception(&tf));
    }
    tf.err = 0; tf.vector = 13;
    CHECK(!linuxdrm_native_kernel_exception(&tf)); tf.vector = 14;
    linuxdrm_native_kernel_irq_enter();
    CHECK(!linuxdrm_native_kernel_exception(&tf)); linuxdrm_native_kernel_irq_leave();
    g_current = &other_task;
    CHECK(!linuxdrm_native_kernel_exception(&tf)); g_current = &caller;
    /* A callback in flight prevents firmware admission. */
    unsigned old_revokes = revokes;
    CHECK(linuxdrm_device_hold(native.device) == -EBUSY && revokes == old_revokes);
    CHECK(!resolve(d->cpu, 0) && p[0] == 0x81);
    CHECK(!resolve(d->gtt + 8191, 0) && *((volatile unsigned char *)d->gtt + 8191) == 0x39);
    return 0;
}
static int failed_fault(void *arg) { return resolve((uintptr_t)arg, 0); }
static int protection_fault(void *arg) { return resolve((uintptr_t)arg, 3); }
static int inner_fault(void *arg) { return linuxdrm_execute(native.device, failed_fault, arg); }
static int nested(void *arg) { return linuxdrm_native_kernel_call(&native, pixels, arg); }
static int trivial(void *arg) { return *(int *)arg; }
static int close_scope(void *arg) { return linuxdrm_native_fini(arg); }
int i915_core_begin(const struct xddx_drm_ops *, void *);
int i915_core_close(int);
int i915_core_end(void);
int i915_core_library(int, int (*)(uintptr_t, uint32_t), const uint32_t *, unsigned, int);
void i915_core_fatal(void);
static int library_scope(void *arg)
{
    int fd = i915_core_begin(linuxdrm_native_ops(), linuxdrm_native_context(&native));
    CHECK(fd >= 32);
    if (arg == &native) i915_core_fatal();
    uint32_t words[8]; unsigned count = batch_words(words, 0x5a193c27);
    CHECK(!i915_core_library(fd, resolve, words, count, arg != NULL));
    CHECK(!i915_core_close(fd) && !i915_core_end());
    return 0;
}
static void run_chip(const struct display_chip *chip, const char *failure)
{
    model_reset(chip->device, chip->bridge, chip->gen3);
    struct i915_port_config cfg = display_config(chip, true, 4096);
    struct i915_port *port = NULL;
    CHECK(!i915_port_create(&IO, &cfg, &port));
    struct linuxdrm_native owner = { .device = i915_port_device(port), .driver = "i915", .busid = "pci:0000:00:02.0",
        .ctx = &native, .pid = 9, .generation = 3, .access = access_owner, .result = result_owner,
        .alloc = allocate_owner, .free = free_owner };
    CHECK(!linuxdrm_native_kernel_mapper(&native, &owner.mapper));
    CHECK(!linuxdrm_native_init(&native, &owner));
    if (failure && (!strcmp(failure, "library-fatal") || !strcmp(failure, "library-read"))) {
        CHECK(linuxdrm_native_kernel_call(&native, library_scope,
              !strcmp(failure, "library-fatal") ? &native : (void *)1) == -EIO);
        CHECK(linuxdrm_quarantined(native.device) && !native.executions && native.files);
        puts("native BO library fatal invariant: original retained DRM execution scope unwinds and quarantines PASS");
        return;
    }
    /* A callback itself retains its owner before any DRM file exists. */
    CHECK(linuxdrm_native_kernel_call(&native, close_scope, &native) == -EBUSY && !native.executions);
    void *ctx = linuxdrm_native_context(&native), *token = NULL;
    const struct xddx_drm_ops *ops = linuxdrm_native_ops();
    CHECK(!ops->open(ctx, "i915", NULL, &token));
    struct linuxdrm_file *file = linuxdrm_native_layer_file(&native, token); CHECK(file);
    uint32_t handle = bo_create(file, 8192);
    struct drm_i915_gem_mmap mm = { .handle = handle, .size = 8192 };
    struct xddx_drm_ioctl_map cpu = {0}, second = {0};
    fail_alloc = 1;
    CHECK(ops->ioctl_mapped(ctx, token, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm), &cpu) == -ENOMEM && !cpu.lease);
    fail_reserve = -ENOSPC;
    CHECK(ops->ioctl_mapped(ctx, token, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm), &cpu) == -ENOSPC && !cpu.lease);
    fail_reserve = 0;
    CHECK(!ops->ioctl_mapped(ctx, token, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm), &cpu) && !inserts);
    CHECK(!ops->ioctl_mapped(ctx, token, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm), &second));
    struct drm_i915_gem_mmap_gtt gtt = {.handle = handle};
    CHECK(!ioc(file, DRM_IOCTL_I915_GEM_MMAP_GTT, &gtt));
    void *address, *lease;
    CHECK(!ops->map(ctx, token, gtt.offset, 8192, &address, &lease));
    struct draw d = { .cpu = (uintptr_t)cpu.address, .second = (uintptr_t)second.address, .gtt = (uintptr_t)address,
                      .file = file, .handle = handle, .ctx = ctx, .token = token };
    struct trap_frame tf = fault(d.cpu, 0);
    CHECK(!linuxdrm_native_kernel_exception(&tf)); /* no execution scope */
    CHECK(!linuxdrm_native_kernel_call(&native, nested, &d) && inserts >= 7);
    int value = 17;
    cpu_flags = 0;
    CHECK(linuxdrm_native_kernel_call(&native, trivial, &value) == -EACCES);
    cpu_flags = 0x200;
    linuxdrm_native_kernel_irq_enter();
    CHECK(linuxdrm_native_kernel_call(&native, trivial, &value) == -EINVAL);
    linuxdrm_native_kernel_irq_leave();
    access_error = -ENODEV;
    CHECK(linuxdrm_native_kernel_call(&native, trivial, &value) == -ENODEV); access_error = 0;
    unsigned old_revokes = revokes;
    CHECK(!linuxdrm_device_hold(native.device) && revokes > old_revokes);
    CHECK(linuxdrm_native_kernel_call(&native, trivial, &value) == -EBUSY);
    CHECK(!linuxdrm_device_release(native.device));
    CHECK(!linuxdrm_native_kernel_call(&native, pixels, &d));
    if (failure) {
        int (*fn)(void *) = failed_fault;
        int expected = -ENOMEM;
        if (!strcmp(failure, "protection")) { fn = protection_fault; expected = -EACCES; }
        else if (!strcmp(failure, "inner")) { fn = inner_fault; fail_insert = -ENOMEM; }
        else { CHECK(!strcmp(failure, "insert")); fail_insert = -ENOMEM; }
        CHECK(linuxdrm_native_kernel_call(&native, fn, cpu.address) == expected);
        CHECK(!native.executions);
        CHECK(linuxdrm_quarantined(native.device));
        CHECK(linuxdrm_native_kernel_call(&native, trivial, &value) == -EIO);
        CHECK(!linuxdrm_native_kernel_exception(&tf)); /* no dangling stack scope */
        CHECK(allocated && host_aliases); /* quarantined backing deliberately retained */
        printf("native kernel BO VM %s: actual DRM unwind, quarantine and retained aliases PASS\n", failure);
        return;
    }
    result_error = -ENOSPC;
    CHECK(linuxdrm_native_kernel_call(&native, trivial, &value) == value); /* preserve callback value */
    value = 0;
    CHECK(linuxdrm_native_kernel_call(&native, trivial, &value) == -ENOSPC); result_error = 0;
    CHECK(ops->close(ctx, token) == -EBUSY);
    fail_release = -EBUSY;
    CHECK(ops->unmap(ctx, cpu.lease) == -EBUSY && host_aliases && allocated);
    fail_release = 0;
    CHECK(!ops->unmap(ctx, cpu.lease) && !ops->unmap(ctx, second.lease) && !ops->unmap(ctx, lease));
    CHECK(!host_aliases && !ops->close(ctx, token));
    CHECK(!linuxdrm_native_kernel_call(&native, library_scope, NULL));
    CHECK(!host_aliases && !native.files);
    CHECK(linuxdrm_native_kernel_call(&native, close_scope, &native) == -EBUSY && !native.executions);
    CHECK(!linuxdrm_native_fini(&native) && !allocated);
    CHECK(!i915_port_destroy(port));
    DM.on = false;
    /* Existing, exactly counted upstream intel_dvo_init connector-state
     * leak; identical accounting to display_run in i915_port_test.c. */
    if (!chip->gen3) { CHECK(M.allocs == M.frees + 1); M.frees++; }
    check_handback();
    printf("native kernel BO VM %04x: real CPU/GTT VMA, lazy faults, coherent bytes, scoped calls, hold/revoke/refault and checked cleanup PASS\n", chip->device);
    inserts = revokes = releases = 0;
}
int main(int argc, char **argv)
{
    CHECK(argc == 2);
    setvbuf(stdout, NULL, _IONBF, 0);
    model_memory_alloc();
    model_platform_init();
    if (strcmp(argv[1], "main")) { run_chip(&display_gen3[0], argv[1]); return 0; }
    for (unsigned i = 0; i < sizeof(display_gen2)/sizeof(*display_gen2); i++) run_chip(&display_gen2[i], NULL);
    for (unsigned i = 0; i < sizeof(display_gen3)/sizeof(*display_gen3); i++) run_chip(&display_gen3[i], NULL);
    CHECK(!host_aliases && !allocated);
    model_memory_free();
    return 0;
}
