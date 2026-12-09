/* fx-resize: System Monitor (apps/systools/sysmon_view.c) at its minimum (SMV_MIN_WIDTH x SMV_MIN_HEIGHT, 420x400,
 * sysmon_main.c du_window_open_resizable), default (560x420) and maximised sizes, charting six counters of a busy
 * session (the sampler of systools_ui_test.c) as line charts, bar charts and numeric charts.
 * SPDX-License-Identifier: MIT */
#include "sysmon_view.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>

static unsigned samples; static uint64_t ticks;
static int sample(void *ctx, struct sm_raw *raw)
{
    (void)ctx; samples++;
    memset(raw, 0, sizeof(*raw));
    ticks += 1000; raw->total_ticks = ticks; raw->idle_ticks = ticks * 6 / 10 - (samples % 3) * 100; raw->tick_hz = 1000;
    raw->usable_pages = 32768; raw->free_pages = 20000 + (samples % 7) * 300; raw->kheap_bytes = 1600 * 1024 + samples * 1024;
    raw->processes = 14; raw->threads = 31 + samples % 3;
    raw->disk_read_bytes = (uint64_t)samples * samples * 40960; raw->disk_write_bytes = (uint64_t)samples * 8192;
    raw->have = (1u << SM_CPU_USAGE) | (1u << SM_MEM_FREE) | (1u << SM_MEM_USED) | (1u << SM_KHEAP) | (1u << SM_PROCESSES) | (1u << SM_THREADS) |
                (1u << SM_DISK_READ) | (1u << SM_DISK_WRITE);
    return 0;
}
static int log_open(void *ctx, const char *path) { (void)ctx; (void)path; return -EACCES; }
static int log_write(void *ctx, const char *t, size_t n) { (void)ctx; (void)t; (void)n; return 0; }
static void log_close(void *ctx) { (void)ctx; }
static void quit(void *ctx) { (void)ctx; }
int main(int argc, char **argv)
{
    static struct sysmon_app sm; static struct du_ui ui;
    static const char *names[] = { "sysmon-line", "sysmon-bar", "sysmon-numeric" };
    static const int charts[] = { SMM_LINE, SMM_BAR, SMM_NUMERIC };
    int failures = 0;
    for (int view = 0; view < 3; view++) {
        uint32_t *pixels = calloc(SMV_WIDTH * SMV_HEIGHT, 4); assert(pixels);
        memset(&sm, 0, sizeof(sm)); samples = 0; ticks = 0;
        du_init(&ui, pixels, SMV_WIDTH, SMV_HEIGHT);
        struct sysmon_host host = { NULL, sample, log_open, log_write, log_close, quit };
        assert(smv_init(&sm, &ui, &host) == 0);
        static const int more[] = { SM_MEM_USED, SM_KHEAP, SM_THREADS, SM_DISK_READ, SM_DISK_WRITE };
        for (unsigned i = 0; i < 5; i++) assert(sm_add(&sm.mon, more[i], &sm.raw) >= 0);
        for (int i = 0; i < 24; i++) smv_sample(&sm);
        struct du_event e = {.type = DU_EV_ACTIVATE, .id = charts[view]}; smv_event(&ui, &e, &sm);
        du_render(&ui);
        struct ra_case c = { .name = names[view], .default_w = SMV_WIDTH, .default_h = SMV_HEIGHT, .min_w = SMV_MIN_WIDTH,
                             .min_h = SMV_MIN_HEIGHT, .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}
