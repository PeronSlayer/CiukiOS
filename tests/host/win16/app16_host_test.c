/* f5-19b wave 2 (fx-bc-w16rt): the fixture harness for the production
 * Win16 host (sdk/win16/host, lane w16ui). Each Open Watcom fixture of
 * tests/host/win16/apps runs on the production host with the executing RUN
 * backend (x86run.c, libx86emu) over the mock LDT and memory; the host's
 * trace hook records every builtin call ("MODULE.ordinal name"), and the
 * run is compared with tests/host/win16/apps/fixtures.json: exit code, the
 * required call-sequence prefix, and FNV-1a checksums of the full call
 * trace and of the GDI calls (the screen checksum is pinned by the first
 * green run on production USER/GDI, see fixtures.json).
 *
 * Written against w16ui's host.h of 2026-11-06 (read-only); adapt at merge.
 * test_rt16.py builds it only when sdk/win16/host/host.h exists.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../sdk/win16/host/host.h"
#include "x86run.h"

struct app16 {
    struct w16_mock mock;
    struct x86run cpu;
    uint32_t tid, faults;
    uint32_t trace_hash, gdi_hash, calls, gdi_calls;
    char trace[8192];
};
static uint32_t fnv(uint32_t h, const char *s) { while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; } return h; }
static void *alloc(uint32_t n) { return calloc(1, n); }
static uint32_t tid(void *p) { return ((struct app16 *)p)->tid; }
static void wait_word(void *p, volatile uint32_t *v, uint32_t expected) { (void)p; (void)v; (void)expected; }
static void wake_word(void *p, volatile uint32_t *v) { (void)p; (void)v; }
static void pause_cpu(void *p) { (void)p; }
static uintptr_t resolve(void *p, const char *m, const char *n) { (void)p; (void)m; (void)n; return 0; }
static int probe(void *p, uint32_t address, uint32_t bytes, int write)
{
    struct app16 *a = p;
    for (uint32_t i = 0; i < bytes; i++) {
        uint32_t at = address + i;
        if (at < W16_MOCK_LINEAR_BASE || at - W16_MOCK_LINEAR_BASE >= W16_MOCK_LINEAR_BYTES) return 0;
        uint8_t s = a->mock.committed[(at - W16_MOCK_LINEAR_BASE) / W16_PAGE];
        if (!s || (write && s != 1)) return 0;
    }
    return 1;
}
static void fault(void *p, const struct ciuki_w32_win16_args *r, const char *name)
{
    struct app16 *a = p;
    a->faults++;
    fprintf(stderr, "app16 fault %s at %04x:%04x vector %u error %x\n", name, r->cs, r->eip, r->vector, r->error_code);
}
static void trace(void *p, const char *module, unsigned ordinal, const char *name)
{
    struct app16 *a = p;
    char key[32], line[96];
    snprintf(key, sizeof key, "%s.%u;", module, ordinal);          /* names differ by table: hash ordinals */
    snprintf(line, sizeof line, "%s.%u %s", module, ordinal, name ? name : "");
    a->trace_hash = fnv(a->trace_hash, key); a->calls++;
    if (!strcmp(module, "GDI")) { a->gdi_hash = fnv(a->gdi_hash, key); a->gdi_calls++; }
    if (strlen(a->trace) + strlen(line) + 2 < sizeof a->trace) { strcat(a->trace, line); strcat(a->trace, "\n"); }
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: app16_host_test image.exe command-line\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    static uint8_t image[1 << 20];
    size_t n = fread(image, 1, sizeof image, f);
    fclose(f);
    struct app16 *a = calloc(1, sizeof *a);
    struct w16_host *h = calloc(1, sizeof *h);
    uint8_t *space = calloc(1, W16_MOCK_LINEAR_BYTES);
    a->tid = 7; a->trace_hash = a->gdi_hash = 2166136261u;
    w16_mock_init(&a->mock, space, alloc, free);
    x86run_init(&a->cpu, &a->mock);
    struct w16_host_ops ops = { .tid = tid, .wait = wait_word, .wake = wake_word, .pause = pause_cpu,
                                .resolve = resolve, .probe = probe, .fault = fault, .trace = trace };
    uint32_t e = w16_host_init(h, &ops, a, &w16_mock_memory_ops, &a->mock, &w16_ldt_mock_ops, &a->mock,
                               &x86run_ops, &a->cpu, 0, 0);
    unsigned task = 0;
    if (!e) e = w16_host_task(h, image, (uint32_t)n, argv[1], argv[2], "PATH=C:\\WINDOWS\0\0", 1, &task);
    if (!e) e = w16_host_execute(h, task);
    printf("app16 %s: status=%u exit=%u faults=%u calls=%u trace=%08x gdi=%u/%08x instructions=%llu\n",
           argv[1], e, e ? 0 : h->state[task].exit_code, a->faults, a->calls, a->trace_hash, a->gdi_calls,
           a->gdi_hash, a->cpu.executed);
    printf("%s", a->trace);
    w16_host_destroy(h, 0);
    x86run_done();
    free(h); free(space); free(a);
    return 0;
}
