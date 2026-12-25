/* fx-resize: Scheduled Tasks (apps/systools/schedtask_ui.c) at its minimum, default and maximised sizes: the folder
 * holding three real tasks, the Add Scheduled Task wizard's pages, a task's property sheet (its three tabs and the
 * Advanced Schedule Options page) and the Maintenance Wizard. A page built while the window is maximised must come
 * back to the default page's layout when the window is restored (the builders lay out at STUI_W x STUI_H and
 * du_relayout carries them to the current size).
 * SPDX-License-Identifier: MIT */
#include "../../../apps/systools/schedtask_ui.h"
#include "acc_test.h"
#include "resize_audit.h"
#include <errno.h>

static char file[SS_TEXT]; static size_t file_length; static int file_exists;
static int64_t clock_now = 29861861;            /* 2026-10-11 (Sunday) 09:41 local */
static const char *const installed[] = { "calc", "clock", "regedit", "desktop", "sysinfo" };
static int64_t f_now(void *c) { (void)c; return clock_now; }
static int f_load(void *c, char *text, size_t cap, size_t *length)
{
    (void)c;
    if (!file_exists) return -ENOENT;
    assert(file_length < cap); memcpy(text, file, file_length); *length = file_length; return 0;
}
static int f_save(void *c, const char *text, size_t length)
{ (void)c; assert(length < sizeof(file)); memcpy(file, text, length); file_length = length; file_exists = 1; return 0; }
static int f_programs(void *c, char names[][STUI_NAME], unsigned cap, unsigned *count)
{
    (void)c; unsigned n = 0;
    for (unsigned i = 0; i < sizeof(installed) / sizeof(installed[0]) && i < cap; i++) snprintf(names[n++], STUI_NAME, "%s", installed[i]);
    *count = n; return 0;
}
static int f_launch(void *c, const char *task_name, const char *program) { (void)c; (void)task_name; (void)program; return 6; }
static void f_exit(void *c) { (void)c; }
static const struct stui_host host = { NULL, f_now, f_load, f_save, f_programs, f_launch, f_exit };

static struct du_ui ui; static struct stui s; static uint32_t *pixels;
static const char *folder;
static int failures;
#define P_TABS_ID 100                            /* schedtask_ui.c P_TABS */

static void add_task(struct st_store *st, const char *name, const char *command, int kind, unsigned minute)
{
    struct st_task t; memset(&t, 0, sizeof(t));
    snprintf(t.name, sizeof(t.name), "%s", name); snprintf(t.command, sizeof(t.command), "%s", command);
    t.kind = kind; t.start = (struct st_date){ 2026, 10, 11 }; t.created = clock_now; t.last_run = -1; t.minute_of_day = minute;
    if (kind == ST_WEEKLY) t.weekday_mask = 1u << 1;
    if (kind == ST_MONTHLY) t.day_of_month = 1;
    assert(!st_add(st, &t));
}
static void audit(const char *name)
{
    struct ra_case c = { .name = name, .default_w = STUI_W, .default_h = STUI_H, .min_w = STUI_W, .min_h = STUI_H,
                         .folder = folder };
    failures += ra_run(&c, &ui, &pixels);
}
static void event(int type, int id, int index)
{ struct du_event e = { .type = type, .id = id, .index = index }; stui_event(&ui, &e, &s); }
static void tab(int index)   /* as a click on the tab: the strip's active tab, then its event */
{ du_get(&ui, P_TABS_ID)->active = (unsigned)index; event(DU_EV_SELECT, P_TABS_ID, index); }
static void next(void) { at_click_widget(&ui, 11); }
static void resize_to(int w, int h, int zoomed)
{
    uint32_t *p = calloc((size_t)w * (size_t)h, 4); assert(p);
    ui.zoomed = zoomed; du_resize(&ui, p, w, h); free(pixels); pixels = p; du_render(&ui);
}
/* The current page, rebuilt by `go` while maximised and then restored, must match its default layout. */
static void built_maximised(const char *name, void (*back)(void), void (*go)(void))
{
    struct ra_snapshot *def = calloc(1, sizeof(*def)), *again = calloc(1, sizeof(*again)); assert(def && again);
    du_render(&ui); ra_take(&ui, def);
    back(); resize_to(RA_MAX_W, RA_MAX_H, 1); go(); resize_to(STUI_W, STUI_H, 0);
    ra_take(&ui, again);
    int bad = def->count != again->count;
    for (unsigned i = 0; !bad && i < def->count; i++)
        if (def->id[i] != again->id[i] || (def->shown[i] && memcmp(&def->box[i], &again->box[i], sizeof(def->box[i])))) {
            fprintf(stderr, "resize-audit %s: widget %d built maximised lands at %d,%d %dx%d, default %d,%d %dx%d\n", name,
                    def->id[i], again->box[i].x, again->box[i].y, again->box[i].w, again->box[i].h,
                    def->box[i].x, def->box[i].y, def->box[i].w, def->box[i].h);
            bad = 1;
        }
    printf("resize-audit %s built maximised: %s\n", name, bad ? "FAIL" : "ok");
    failures += bad;
    free(def); free(again);
}
static void wizard_back(void) { at_click_widget(&ui, 10); }
static void tab_back(void) { tab(0); }
static void tab_schedule(void) { tab(1); }

int main(int argc, char **argv)
{
    folder = argc > 1 ? argv[1] : NULL;
    struct st_store st; st_init(&st);
    add_task(&st, "Disk Defragmenter", "/Programs/defrag", ST_WEEKLY, 21 * 60);
    add_task(&st, "Registry backup", "/Programs/regedit", ST_MONTHLY, 9 * 60 + 30);
    add_task(&st, "Morning clock", "/Programs/clock", ST_DAILY, 8 * 60);
    char text[SS_TEXT]; int n = st_save(&st, text, sizeof(text)); assert(n > 0);
    memcpy(file, text, (size_t)n); file_length = (size_t)n; file_exists = 1;

    pixels = calloc(STUI_W * STUI_H, 4); assert(pixels);
    du_init(&ui, pixels, STUI_W, STUI_H);
    stui_init(&s, &ui, &host);
    assert(s.mode == STUI_FOLDER && du_get(&ui, 1)->count == 4);
    audit("schedtask-folder");

    /* Add Scheduled Task: welcome, program list, name and kind, daily time, finish. */
    event(DU_EV_OPEN, 1, 0);
    assert(s.mode == STUI_WIZARD && s.wiz.page == WP_WELCOME);
    audit("schedtask-wizard-welcome");
    next(); assert(s.wiz.page == WP_PROGRAM);
    audit("schedtask-wizard-program");
    built_maximised("schedtask-wizard-program", wizard_back, next);
    {
        struct du_widget *w = du_get(&ui, 20); assert(w && w->count);
        struct du_rect r = du_list_row(w, 0); at_click(&ui, r.x + 40, r.y + r.h / 2);
    }
    next(); assert(s.wiz.page == WP_NAME);
    audit("schedtask-wizard-name");
    next(); assert(s.wiz.page == WP_WHEN);
    audit("schedtask-wizard-when");
    built_maximised("schedtask-wizard-when", wizard_back, next);
    next(); assert(s.wiz.page == WP_FINISH);
    audit("schedtask-wizard-finish");
    at_click_widget(&ui, 12);                     /* Cancel */
    assert(s.mode == STUI_FOLDER);

    /* A task's properties: Task, Schedule and Settings tabs, then the Advanced Schedule Options page. */
    stui_open_props(&s, "Disk Defragmenter");
    assert(s.mode == STUI_PROPS && s.props.tab == 0);
    audit("schedtask-props-task");
    tab_schedule(); assert(s.props.tab == 1);
    audit("schedtask-props-schedule");
    built_maximised("schedtask-props-schedule", tab_back, tab_schedule);
    tab(2); assert(s.props.tab == 2);
    audit("schedtask-props-settings");
    tab_schedule(); at_click_widget(&ui, 149);    /* Advanced... */
    assert(s.props.advanced);
    audit("schedtask-props-advanced");

    /* Maintenance Wizard (opened from the Advanced menu; its window stays fixed in schedtask_main.c, the pages are
     * still audited so the folder's own window can host them). */
    stui_open_maintenance(&s);
    assert(s.mode == STUI_MAINT);
    audit("schedtask-maint-welcome");
    next();
    audit("schedtask-maint-next");

    du_release(&ui);
    free(pixels);
    printf("resize-audit schedtask failures=%d\n", failures);
    return failures ? 1 : 0;
}
