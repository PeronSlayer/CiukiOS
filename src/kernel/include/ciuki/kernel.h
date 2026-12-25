/* Common kernel declarations for Ciuki VMM.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_KERNEL_H
#define CIUKI_KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <ciuki/ckm_export.h>
#include "boot_info.h"
#include <ciuki/memory_limits.h>

#define PAGE_ALIGN_UP(x)   (((x) + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1))
#define PAGE_ALIGN_DOWN(x) ((x) & ~(PAGE_SIZE - 1))
#define ARRAY_SIZE(a)   (sizeof(a) / sizeof((a)[0]))

/* errors, returned negated (docs/design/execution-abi.md) */
#define EFAULT  14
#define EINVAL  22
#define ENOSPC  28
#define ENOSYS  38
#define ENOMEM  12

/* lib */
CKM_EXPORT void *memcpy(void *d, const void *s, size_t n);
CKM_EXPORT void *memmove(void *d, const void *s, size_t n);
CKM_EXPORT void *memset(void *d, int c, size_t n);
CKM_EXPORT int memcmp(const void *a, const void *b, size_t n);
CKM_EXPORT size_t strlen(const char *s);
CKM_EXPORT int strncmp(const char *a, const char *b, size_t n);
CKM_EXPORT int ksnprintf(char *buf, size_t size, const char *fmt, ...);
CKM_EXPORT int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
uint32_t fnv1a32(const void *data, size_t len, uint32_t seed);

/* boot info (copied, validated). Built-in code reads g_boot; modules read it
 * through the read-only accessor bootinfo_get (KM4 prefers an accessor to a
 * mutable data export; fx-xddxinteg round 5, lead decision: CIRRUS.CKM's
 * DDX glue reads the kernel image range, the E820 map and the VRAM size, as
 * the built-in display registry's owns() does). */
extern struct ciuki_boot_info g_boot;
#if __STDC_HOSTED__   /* fx-kmod K2: hosted fixtures define g_boot (see ktime_ticks) */
static inline const struct ciuki_boot_info *bootinfo_get(void) { return &g_boot; }
#else
CKM_EXPORT const struct ciuki_boot_info *bootinfo_get(void);
#endif
int bootinfo_validate(const struct ciuki_boot_info *bi, const char **why);

/* output sinks */
void serial_init(uint16_t base, uint16_t divisor);
/* Validated boot handoff: recover COM1 when loader state is not OK, log
 * both outcomes, and publish the effective resource fields in g_boot. */
void serial_boot_init(void);
bool serial_present(void);
unsigned serial_fifo_size(void); /* verified boot TX capability; no probe */
enum serial_probe_result {
    SERIAL_PROBE_UNKNOWN, SERIAL_PROBE_OK, SERIAL_PROBE_MAPPING,
    SERIAL_PROBE_SCRATCH, SERIAL_PROBE_LSR, SERIAL_PROBE_DIVISOR,
    SERIAL_PROBE_THRE_TIMEOUT
};
/* One queue publication; includes console prefixes and final newline.
 * CRLF expansion needs at most twice this many bytes in the byte ring. */
#define SERIAL_RECORD_MAX 2048u
void serial_write(const char *s, size_t n); /* whole drop at diagnostic capacity/oversize */
/* Zero refused; sent >= ticket means final byte submitted to the UART. */
uint64_t serial_write_ticket(const char *s, size_t n);
/* Wait for this many wire bytes only in preemptible task context. Returns
 * saved EFLAGS with IF clear: caller restores after formatting/publication,
 * so evidence sequence allocation happens AFTER any wait. Protects the next
 * publication with reserved evidence capacity in early/atomic context too
 * (queue bounds still apply). Publish exactly once before restoring IF.
 * Weak for fixtures. */
uint32_t serial_evidence_begin(size_t wire_bytes) __attribute__((weak));
void serial_buffered(bool enabled);       /* compatibility: all normal logs queue */
void serial_writer_init(void);            /* scheduler startup: register/unmask TX IRQ once */
uint32_t serial_dropped(void);
/* Queued counts expanded wire bytes; resent counts software retries, never
 * remote delivery. Unprotected publications use the periodic/diagnostic share. */
struct serial_stats {
    uint64_t accepted, sent;
    uint32_t queued, dropped;
    bool present;
    uint32_t periodic_dropped, evidence_dropped, resent;
    enum serial_probe_result probe_result; /* initialization outcome */
};
void serial_snapshot(struct serial_stats *);
void serial_panic(void);                  /* IF clear: drain, then synchronous records */
/* Reset boundary only: exclude IRQ TX, drain the software queue and TEMT
 * with finite polls, preserve IF; no panic mode or FIFO reset. */
void serial_flush(void);
void serial_tick(void);                   /* IRQ0 idle rearm; UART IRQ alone drains */
void console_init_text(void);
bool console_init_lfb(void);
void console_write(const char *s, size_t n);
/* fx-sessionr3: VGA text only. Clears the screen, writes notice and reads
 * every cell back; 0 when the screen shows exactly that, else -EIO. */
int console_text_neutral(const char *notice);
/* fx-chromerec Part 10 (review r7 finding 2): the same notice drawn by the
 * CPU into a linear frame (d->mapped, d->bpp, d->pitch) with the console
 * font, grey on a black frame, every glyph row read back. Independent of
 * the console kind and of the display grant. 0 when the frame shows the
 * notice, -EINVAL for a frame it cannot hold, -EIO on a read-back mismatch. */
struct fb_device;
int console_frame_neutral(const struct fb_device *d, const char *notice);
void console_worker_init(void);
void console_service(void);               /* one bounded step of a coalesced repaint */
void console_set_color(uint32_t fg, uint32_t bg);
void console_display_owned(bool owned);   /* display grant held: no console pixels */
void console_reclaim(void);               /* panic: the console draws again */
void console_set_quiet(bool on);          /* quiet boot: history and serial only */
bool console_quiet(void);
void console_wake(void);                  /* quiet boot failure: draw from history */
void console_pin_page(const char *);      /* pinned text until panic/reboot; caller retains storage */
CKM_EXPORT void klog(const char *fmt, ...);          /* serial + screen, plain log line */
CKM_EXPORT void klog_periodic(const char *fmt, ...); /* same sinks, disk runtime ring only */
void klog_wire(const char *fmt, ...);     /* periodic, serial wire and screen only (fx-accdos) */
void klog_diag(const char *fmt, ...);     /* DIAG_VERBOSE, droppable disk record */
void kputs_raw(const char *s);            /* panic-safe output */

/* panic */
struct trap_frame;
__attribute__((noreturn)) void panic(const char *fmt, ...);
__attribute__((noreturn)) void panic_frame(struct trap_frame *tf, const char *why);

/* time */
extern volatile uint64_t g_ticks;         /* PIT ticks, nominal 1000 Hz */
void pit_init(void);
uint32_t ticks_lo(void);
/* fx-kmod K2 (docs/design/kernel-modules.md KM4: "a read-only accessor is
 * preferred" to a mutable data export). An i686 read of a 64-bit word is two
 * loads, and the PIT interrupt between them tears it; the accessors read the
 * words until the high half is stable (ktime_read_u64). Modules import the
 * accessors, never the data. Hosted builds (the x86-64 host tests, which
 * model one thread and define the data themselves) read the data inline. */
static inline uint64_t ktime_read_u64(const volatile uint64_t *v)
{
    const volatile uint32_t *w = (const volatile uint32_t *)v;
    uint32_t hi, lo;
    do { hi = w[1]; lo = w[0]; } while (hi != w[1]);
    return (uint64_t)hi << 32 | lo;
}
#if __STDC_HOSTED__
static inline uint64_t ktime_ticks(void) { return g_ticks; }
#else
CKM_EXPORT uint64_t ktime_ticks(void);    /* g_ticks, read whole */
#endif

/* cpu features */
extern bool g_cpu_fxsr, g_cpu_sse, g_cpu_pse, g_cpu_pge, g_cpu_tsc;
#if __STDC_HOSTED__
static inline bool cpu_tsc_available(void) { return g_cpu_tsc; }
#else
CKM_EXPORT bool cpu_tsc_available(void);  /* g_cpu_tsc (fx-kmod K2 accessor) */
#endif
extern bool g_cpu_vme;
/* CPUID leaf 1 ECX bit 31, the hypervisor-present bit: 0 on hardware (Intel
 * SDM vol. 2A, CPUID; AMD APM vol. 3, CPUID Fn0000_0001_ECX), set by VMware,
 * VirtualBox, KVM and QEMU (Linux X86_FEATURE_HYPERVISOR). */
extern bool g_cpu_hypervisor;
extern char g_cpu_vendor[13];
extern uint32_t g_cpu_signature;
void cpu_detect(void);

#endif
