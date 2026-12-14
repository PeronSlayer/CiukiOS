/* fx-resize: Task Manager (apps/tasks) at its minimum, default and maximised sizes, every page, with the process
 * table of a running desktop session (the processes and counters of tasks_view_test.c's snapshot).
 * SPDX-License-Identifier: MIT */
#include "view.h"
#include "resize_audit.h"
#include <assert.h>

static uint8_t buffer[TM_LIST_BYTES];
static void snapshot(struct tm_model *m, uint64_t total, uint64_t idle, const uint64_t cpu[5])
{
    static const char *names[] = { "supervisor", "desktop", "tasks", "lua", "demo" };
    static const uint32_t pids[] = { 1, 5, 7, 9, 13 }, ppids[] = { 0, 1, 5, 1, 5 }, groups[] = { 1, 5, 5, 9, 5 };
    static const uint32_t threads[] = { 1, 2, 1, 3, 1 }, pages[] = { 0, 412, 96, 1300, 60 };
    struct ciuki_proc_system s = { .version = 1, .size = 64, .tick_hz = 1000, .records = 5, .processes = 5,
        .total_ticks = total, .idle_ticks = idle, .usable_pages = 126976, .free_pages = 101234,
        .kheap_pages = 48, .kheap_bytes = 151552, .kheap_high_water = 180224 };
    memcpy(buffer, &s, sizeof(s));
    for (unsigned i = 0; i < 5; i++) {
        struct ciuki_proc_record r = { .version = 1, .size = 80, .pid = pids[i], .ppid = ppids[i], .pgid = groups[i],
            .state = CIUKI_PROC_LIVE, .threads = threads[i], .resident_pages = pages[i], .cpu_ticks = cpu[i], .start_tick = 100 };
        snprintf(r.name, sizeof(r.name), "%s", names[i]);
        memcpy(buffer + 64 + i * 80, &r, sizeof(r));
    }
    assert(tm_update(m, buffer, sizeof(buffer), 5) == 0);
}
int main(int argc, char **argv)
{
    static struct du_ui ui; static struct tasks_view v; static struct tm_model m;
    static uint32_t icon[256];
    int failures = 0;
    static const char *pages[] = { "tasks-applications", "tasks-processes", "tasks-performance" };
    for (int page = 0; page < TV_PAGES; page++) {
        uint32_t *pixels = calloc(TV_WIDTH * TV_HEIGHT, 4); assert(pixels);
        du_init(&ui, pixels, TV_WIDTH, TV_HEIGHT);
        tm_init(&m); tv_init(&v, &ui, icon);
        m.performance[0]=120; m.performance[1]=44880; m.performance[2]=240; m.performance[3]=179520;
        m.performance[4]=600000; m.performance[5]=1200000; m.performance[7]=2000000; m.performance[8]=2000000000;
        const uint64_t first[5] = { 0, 900, 150, 600, 50 }, second[5] = { 0, 1000, 210, 1600, 90 };
        snapshot(&m, 10000, 7000, first); snapshot(&m, 12000, 7600, second);
        tv_update(&v, &m);
        tv_page(&v, page);
        struct ra_case c = { .name = pages[page], .default_w = TV_WIDTH, .default_h = TV_HEIGHT,
                             .min_w = TV_MIN_WIDTH, .min_h = TV_MIN_HEIGHT, .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}
