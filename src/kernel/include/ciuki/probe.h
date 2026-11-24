/* F0/F1 probes and evidence records (docs/design/f0-acceptance.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PROBE_H
#define CIUKI_PROBE_H

#include <stdint.h>
#include <stdbool.h>

struct task;

struct probe_def { const char *name; int (*fn)(void); };
#define CIUKI_F1_PROBE(id, func) static const struct probe_def \
    __attribute__((used, section(".f1probes"))) f1probe_##func = { id, func }

#define CIUKI_F4_PROBE(id, func) static const struct probe_def \
    __attribute__((used, section(".f4probes"), aligned(4))) f4probe_##func = { id, func }
extern const struct probe_def __f4probes_start[], __f4probes_end[];
#define CIUKI_F5_PROBE(id, func) static const struct probe_def \
    __attribute__((used, section(".f5probes"), aligned(4))) f5probe_##func = { id, func }
extern const struct probe_def __f5probes_start[], __f5probes_end[];
#define CIUKI_F6_PROBE(id, func) static const struct probe_def \
    __attribute__((used, section(".f6probes"), aligned(4))) f6probe_##func = { id, func }
extern const struct probe_def __f6probes_start[], __f6probes_end[];
extern const struct probe_def __f1probes_start[], __f1probes_end[];
#define CIUKI_F3_PROBE(id, func) static const struct probe_def \
    __attribute__((used, section(".f3probes"), aligned(4))) f3probe_##func = { id, func }
extern const struct probe_def __f3probes_start[], __f3probes_end[];
/* fx-accmisc: how long a probe's teardown waits for a process it stopped to
 * become a zombie. proc_stop ends every thread at its next kernel exit, but a
 * thread inside a durable file call (write, fsync, create, rename, mkdir:
 * syscalls_file.c cancels only reads) finishes that call first, and one FAT
 * metadata call issues several device flushes (fat.c barrier per stage).
 * acc-netsurf-site-2 (2026-11-24): NetSurf stopped right after its page
 * report finished its history thread's mkdir in 958 ms (site-1) and
 * 1046 ms (site-2) under TCG, flushes 45-275 ms each; the former 1 s bound
 * left it STOPPING at the ledger. As TerminateProcess, the stop is
 * asynchronous and the caller waits for the process object (Win32 API
 * reference: TerminateProcess, WaitForSingleObject). A wait ends as soon as
 * the process is a zombie; the bound only limits a real hang. */
#define PROBE_TEARDOWN_MS 10000u
/* Controller-owned, hex-framed untrusted bytes; stream is stdout/stderr/report. */
void probe_app_output(struct task *t, const char *stream, const void *bytes, uint32_t len);

/* CIUKI_TEST v=1 run=<id> seq=<n> probe=<p> event=<e> [key=value ...] */
void rec_set_run(const char *run8);
/* Runtime services emit evidence only inside a selected, begun test run. */
bool rec_active(void);
void rec_emit(const char *probe, const char *event, const char *fmt, ...);
/* Bounded runtime diagnostics, DATA framing; boot menu L only. Unlike
 * evidence, these also work without a selected/begun test run. Disk copies
 * are droppable verbose records, including historical vm_perf groups. */
void rec_diag(const char *probe, const char *fmt, ...);
/* Protected low-rate evidence in boot log and black box, including quiet
 * boots: no console or UART cost. */
void rec_diag_disk(const char *probe, const char *fmt, ...);
/* Protected low-rate boot-log runtime evidence only; exclude recurring
 * vm_perf families from the independent black-box queue. */
void rec_diag_disk_bootlog(const char *probe, const char *fmt, ...);
void rec_emit_panicsafe(const char *probe, const char *event, const char *extra);

void probe_user_report(struct task *t, const char *msg, uint32_t len);
/* F3 failure diagnostic (f3_probes_vm.c): a DOS VM's text screen as
 * "group=screen row=N text=..." records in the record grammar. */
struct dosvm;
void probe_dos_screen(const char *probe, struct dosvm *v);
void probes_main(void *arg);      /* kernel task: parse selector, run probes */

#endif
