/* fx-l10n control lane: Task Manager's three pages in the session language,
 * with the layout_audit.h text-fit audit (fixed model data as in
 * tests/host/desktop/tasks_view_test.c). usage: tasks_l10n [out-folder]
 * Host review harness; never guest evidence. SPDX-License-Identifier: MIT */
#include "../desktop/present_stub.h"
#include "view.h"
#include "layout_audit.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    const char *folder = argc > 1 ? argv[1] : NULL;
    uint32_t *pixels = calloc(TV_WIDTH * TV_HEIGHT, 4); assert(pixels);
    static struct du_ui ui; static struct tasks_view v; static struct tm_model m; static uint32_t icon[256];
    for (unsigned i = 0; i < 256; i++) icon[i] = 0xff000000u | (i * 0x010203u);
    du_init(&ui, pixels, TV_WIDTH, TV_HEIGHT);
    tm_init(&m); tv_init(&v, &ui, icon);
    m.performance[0] = 120; m.performance[1] = 44880; m.performance[2] = 240; m.performance[3] = 179520;
    m.performance[4] = 600000; m.performance[5] = 1200000; m.performance[7] = 2000000; m.performance[8] = 2000000000;
    const uint64_t first[5] = { 0, 900, 150, 600, 50 }, second[5] = { 0, 1000, 210, 1600, 90 };
    snapshot(&m, 10000, 7000, first); snapshot(&m, 12000, 7600, second);
    tm_windows_begin(&m, 1);
    tm_window_info(&m, 1, 0, 3, 1, 7, DESK_WINDOW_FOCUSED, "Task Manager");
    tm_window_info(&m, 1, 1, 3, 2, 13, 0, "Ciuki Demo");
    tm_window_info(&m, 1, 2, 3, 3, 21, DESK_WINDOW_UNRESPONSIVE, "Files");
    unsigned issues = 0;
    static const char *const names[] = { "tasks-applications", "tasks-processes", "tasks-performance" };
    for (int page = 0; page < 3; page++) {
        tv_page(&v, page); tv_update(&v, &m);
        ui.dirty = 1; du_render(&ui);
        la_save(folder, names[page], pixels, TV_WIDTH, TV_HEIGHT);
        issues += la_audit(&ui, names[page], TV_WIDTH);
    }
    printf("FRAMES 3 ISSUES %u\n", issues);
    free(pixels);
    return 0;
}
