/* SPDX-License-Identifier: MIT
 * ScanDisk window: drives, Standard or Thorough, Automatically fix errors,
 * Start/Stop; the blocking check and log run on an owned worker. The UI
 * stops between drives, never in the middle of a metadata repair. */
#include "scandisk.h"
#include "l10n.h"
#include "../sysrecovery/recovery.h"
#include <ciuki/recovery.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <pthread.h>
#include <stdlib.h>

struct scandisk_worker {
    pthread_t thread;
    struct du_ui *ui;
    unsigned drive;
    uint32_t flags;
    int preview;
    int done, error;
    struct ciuki_scandisk result;
    char report[DU_DIALOG_TEXT];
};
static void scandisk_service(struct du_ui *,void *);
static void start(struct scandisk_app *);

/* fx-win16beta round 3: several drives, as "scandskw [drive:] ..." names "one or more drives to be checked" (Windows
 * 98 Resource Kit ch. 10); each operand goes through acc_args alone, so it takes the same spellings ("D:", "/mnt/d"). */
int scandisk_arguments(int argc, char **argv, struct scandisk_options *o)
{
    char **filtered=calloc((size_t)argc+1,sizeof(*filtered));
    if (!filtered) return 2;
    int n=0,e=0; memset(o,0,sizeof(*o)); o->channel=3;
    for(int i=0;i<argc && !e;i++) {
        if(i && !strcmp(argv[i],"--preview")) {
            if(o->preview)e=2;
            o->preview=1;
        } else if(i && !strcmp(argv[i],"--noninteractive")) {
            if(o->noninteractive)e=2;
            o->noninteractive=1;
        } else if(i && argv[i][0]!='-') {
            const char *path; int channel,test; char *one[2]={argv[0],argv[i]};
            int drive=-1;
            if(acc_args(2,one,"scandisk",&channel,&test,&path) || (drive=scandisk_drive_of(path))<0)e=2;
            else o->drives|=1u<<drive;
        } else filtered[n++]=argv[i];
    }
    const char *path=NULL;
    if(!e)e=acc_args(n,filtered,"scandisk",&o->channel,&o->test,&path);
    free(filtered);
    return e || path ? 2 : 0;
}
int scandisk_drive_of(const char *path)
{
    if (!path || path[0] != '/') return -1;
    if (!strncmp(path, "/mnt/", 5) && path[5] >= 'a' && path[5] <= 'z' && (!path[6] || path[6] == '/')) return path[5] - 'a';
    if (!strncmp(path, "/mnt/", 5)) return -1;
    return 2;
}
static void drives(struct scandisk_app *a, int wanted)
{
    a->count = 0;
    uint32_t listed = 0;
    for (unsigned d = 2; d < 26 && a->count < 26; d++) {
        char path[16]; struct stat st;
        if (d == 2) snprintf(path, sizeof(path), "/");
        else snprintf(path, sizeof(path), "/mnt/%c", 'a' + d);
        if (stat(path, &st) || !S_ISDIR(st.st_mode)) continue;
        unsigned i = a->count++;
        a->drives[i] = d;
        snprintf(a->labels[i], sizeof(a->labels[i]), "%s (%c:)", d == 2 ? _("Local Disk") : _("Drive"), 'A' + d);
        memset(&a->items[i], 0, sizeof(a->items[i]));
        a->items[i].text[0] = a->labels[i];
        a->items[i].icon16 = du_icon_argb("drive-harddisk", 16);
        a->items[i].selected = (int)d == (wanted < 0 ? 2 : wanted);
        listed |= 1u << d;
    }
    /* fx-win16beta round 3: the drives the command line named, those ScanDisk lists; the others cannot be checked
     * (Table 10.7 FDh). Without one listed, interactive ScanDisk keeps its default choice. */
    a->missing = a->requested & ~listed;
    if (a->requested & listed)
        for (unsigned i = 0; i < a->count; i++) a->items[i].selected = !!(a->requested & (1u << a->drives[i]));
}
void scandisk_attach(struct scandisk_app *a, struct du_ui *u, int drive)
{
    a->ui = u; u->event = scandisk_event; u->user = a; u->service=scandisk_service;
    a->file_items[0] = (struct du_menu_item){ C_("menu:scandisk-file", "E&xit"), SD_M_EXIT, 0, 0, 0 };
    a->help_items[0] = (struct du_menu_item){ C_("menu:scandisk-help", "&About ScanDisk"), SD_M_ABOUT, 0, 0, 0 };
    a->menus[0] = (struct du_menu){ C_("menu:scandisk-bar", "&File"), a->file_items, 1 };
    a->menus[1] = (struct du_menu){ C_("menu:scandisk-bar", "&Help"), a->help_items, 1 };
    u->menus = a->menus; u->menu_count = 2;
    drives(a, drive);
    du_add(u, DU_LABEL, SD_LABEL, (struct du_rect){12, 28, 396, 16}, _("Select the drive(s) you want to check for errors:"));
    struct du_widget *w = du_add(u, DU_LISTVIEW, SD_DRIVES, (struct du_rect){12, 48, 396, 90}, _("No drive to check."));
    w->view = DU_LIST; w->items = a->items; w->count = a->count; w->selection_external = 1;
    for (unsigned i = 0; i < a->count; i++) if (a->items[i].selected) w->active = i;
    du_add(u, DU_GROUP, SD_TYPE, (struct du_rect){12, 146, 396, 70}, _("Type of test"));
    w = du_add(u, DU_RADIO, SD_STANDARD, (struct du_rect){24, 164, 370, 18}, C_("dialog:scandisk", "&Standard (checks files and folders for errors)"));
    w->total = 1; w->value = 1;
    w = du_add(u, DU_RADIO, SD_THOROUGH, (struct du_rect){24, 186, 370, 18}, C_("dialog:scandisk", "&Thorough (also scans the disk surface for errors)"));
    w->total = 1;
    du_add(u, DU_CHECKBOX, SD_AUTOFIX, (struct du_rect){12, 222, 396, 18}, C_("dialog:scandisk", "Automatically &fix errors"))->value = !a->preview;
    du_add(u, DU_CHECKBOX, SD_SAVE_LOST, (struct du_rect){12, 242, 196, 18}, C_("dialog:scandisk", "Save &lost fragments as files"))->value = 1;
    du_add(u, DU_CHECKBOX, SD_COPY_CROSS, (struct du_rect){212, 242, 196, 18}, C_("dialog:scandisk", "&Copy cross-linked files"))->value = 1;
    du_add(u, DU_BUTTON, SD_START, (struct du_rect){246, 266, 78, 23}, C_("scandisk start", "&Start"))->def = 1;
    du_add(u, DU_BUTTON, SD_CLOSE, (struct du_rect){330, 266, 78, 23}, _("Close"));
    du_add(u, DU_PROGRESS, SD_PROGRESS, (struct du_rect){12, 270, 226, 16}, "")->total = 1;
    du_add(u, DU_STATUS, SD_STATUS, (struct du_rect){0, SD_H - 20, SD_W, 20}, _("Ready"));
    if(a->preview)du_get(u,SD_AUTOFIX)->disabled=1;
    u->focus = SD_START;
    /* fx-win16beta round 3: /N starts the check by itself; with nothing it can check it closes at the first tick */
    if (a->noninteractive) {
        int any = 0;
        for (unsigned i = 0; i < a->count; i++) any |= a->items[i].selected;
        if (any && (!a->requested || (a->requested & ~a->missing))) start(a);
        else { a->auto_quit = 1; du_timer_start(u, SD_TIMER, 50000000ull, 0); }
    }
}
int scandisk_exit_code(const struct scandisk_app *a)
{
    if (a->failed) return 0xff;
    if (a->short_memory) return 0xfb;
    if (a->cancelled || (!a->checked && !a->unchecked && !a->missing)) return 0xfe;
    if (a->unchecked || a->missing) return 0xfd;
    if (a->unfixed) return 0xfc;
    return a->fixed ? 1 : 0;
}
static unsigned selected_mask(struct scandisk_app *a)
{
    unsigned mask = 0;
    for (unsigned i = 0; i < a->count; i++) if (a->items[i].selected) mask |= 1u << i;
    if (!mask && a->count) mask = 1u << du_get(a->ui, SD_DRIVES)->active;
    return mask;
}
static void status(struct scandisk_app *a, const char *text)
{
    du_set_text(du_get(a->ui, SD_STATUS), text); du_invalidate_widget(a->ui, SD_STATUS);
}
static uint32_t flags(struct scandisk_app *a)
{
    struct du_ui *u = a->ui;
    if(a->preview)return du_get(u,SD_THOROUGH)->value ? CIUKI_SCANDISK_THOROUGH : 0;
    return (du_get(u, SD_THOROUGH)->value ? CIUKI_SCANDISK_THOROUGH : 0) |
           (du_get(u, SD_AUTOFIX)->value ? CIUKI_SCANDISK_FIX : 0) |
           (du_get(u, SD_SAVE_LOST)->value ? 0 : CIUKI_SCANDISK_FREE_LOST) |
           (du_get(u, SD_COPY_CROSS)->value ? 0 : CIUKI_SCANDISK_NO_COPY);
}
static void enable(struct scandisk_app *a, int on)
{
    static const int ids[] = { SD_DRIVES, SD_STANDARD, SD_THOROUGH, SD_AUTOFIX, SD_SAVE_LOST, SD_COPY_CROSS };
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) { du_get(a->ui, ids[i])->disabled = !on || (a->preview && ids[i]==SD_AUTOFIX); du_invalidate_widget(a->ui, ids[i]); }
}
static void finish(struct scandisk_app *a)
{
    a->checking=0; enable(a,1); du_timer_stop(a->ui,SD_TIMER);
    du_set_text(du_get(a->ui,SD_START),C_("scandisk start", "&Start")); du_invalidate_widget(a->ui,SD_START);
    status(a,a->stopping ? _("Stopped after the current drive.") : _("Ready"));
    if ((a->close_pending || a->noninteractive) && a->quit) a->quit(a->host);   /* /N closes ScanDisk by itself */
}
static void *check_worker(void *ctx)
{
    struct scandisk_worker *w=ctx;
    if (ciuki_scandisk(w->drive,w->flags,&w->result)) {
        w->error=errno;
        snprintf(w->report,sizeof(w->report),_("ScanDisk could not check drive %c: (%s)."),'A'+w->drive,ciuki_strerror(w->error));
    } else {
        if(!w->preview)(void)scandisk_log("",&w->result,(int64_t)time(NULL));
        size_t n=scandisk_text(&w->result,w->report,sizeof(w->report));
        if ((w->result.flags&CIUKI_SCANDISK_SCHEDULED) && n+80<sizeof(w->report))
            snprintf(w->report+n,sizeof(w->report)-n,_("\nRestart CiukiOS (Start, Shut Down, Restart) to fix them now."));
    }
    __atomic_store_n(&w->done,1,__ATOMIC_RELEASE);
    du_wake(w->ui); return NULL;
}
/* One drive per worker, so each "Checking" frame is on screen first. */
static void check_next(struct scandisk_app *a)
{
    if (a->worker) return;
    unsigned i = 0;
    while (i < a->count && !(a->pending & (1u << i))) i++;
    if (i == a->count) {
        finish(a);
        return;
    }
    a->pending &= ~(1u << i);
    struct scandisk_worker *w=calloc(1,sizeof(*w));
    int e=w ? 0 : ENOMEM;
    if (w) {
        w->ui=a->ui; w->drive=a->drives[i]; w->flags=flags(a); w->preview=a->preview;
        e=pthread_create(&w->thread,NULL,check_worker,w);
    }
    if (e) {
        if (e==ENOMEM) a->short_memory=1; else a->failed=1;   /* Table 10.7: FBh, FFh */
        free(w); a->pending=0; finish(a);
        snprintf(a->report,sizeof(a->report),_("ScanDisk could not start its worker (%s)."),ciuki_strerror(e));
        du_message(a->ui,SD_RESULT,"ScanDisk",a->report,DU_DLG_ICON_ERROR,NULL,0,0,0);
    } else { a->worker=w; du_timer_start(a->ui,SD_TIMER,50000000ull,1); }
}
/* After a drive's report: the next drive, or the end of the check. */
static void scandisk_next(struct scandisk_app *a)
{
    if (a->pending) {
        unsigned i = 0;
        while (i < a->count && !(a->pending & (1u << i))) i++;
        char text[64]; snprintf(text, sizeof(text), _("Checking drive %c:..."), 'A' + a->drives[i < a->count ? i : 0]);
        status(a, text);
        du_timer_start(a->ui, SD_TIMER, 50000000ull, 0);
    } else check_next(a);
}
static void scandisk_service(struct du_ui *u,void *ctx)
{
    struct scandisk_app *a=ctx; struct scandisk_worker *w=a->worker;
    if (!w || !__atomic_load_n(&w->done,__ATOMIC_ACQUIRE)) return;
    pthread_join(w->thread,NULL); a->worker=NULL; du_timer_stop(u,SD_TIMER);
    a->last=w->result; memcpy(a->report,w->report,sizeof(a->report));
    unsigned drive=w->drive; int error=w->error; free(w);
    a->completed++; du_get(u,SD_PROGRESS)->value=(int)a->completed; du_invalidate_widget(u,SD_PROGRESS);
    /* fx-win16beta round 3: the drive's outcome as the terminal's SCANDISK counts it (apps/terminal/recovery.c) */
    if (error==ENOMEM) a->short_memory=1;
    else if (error) a->unchecked++;
    else {
        a->checked++;
        if ((a->last.flags&CIUKI_SCANDISK_ERRORS) && !(a->last.flags&CIUKI_SCANDISK_FIXED)) a->unfixed++;
        else if (a->last.flags&CIUKI_SCANDISK_FIXED) a->fixed++;
    }
    if (a->close_pending) { finish(a); return; }
    /* /N "does not prevent ScanDisk from stopping to report errors found on the drive" (Resource Kit ch. 10): a drive
     * checked without errors goes on to the next one without its report. */
    if (a->noninteractive && !error && !(a->last.flags&CIUKI_SCANDISK_ERRORS)) { scandisk_next(a); return; }
    char title[48]; snprintf(title,sizeof(title),_("ScanDisk Results - (%c:)"),'A'+drive);
    du_message(u,SD_RESULT,title,a->report,error ? DU_DLG_ICON_ERROR :
        a->last.flags&CIUKI_SCANDISK_ERRORS ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO,NULL,0,0,0);
}
static void stop(struct scandisk_app *a)
{
    if (a->pending) a->cancelled=1;   /* Table 10.7 FEh: drives were left unchecked */
    a->stopping=1; a->pending=0;
    if (a->worker) status(a,_("Stopping after the current drive..."));
    else finish(a);
}
int scandisk_close_request(struct scandisk_app *a)
{
    if (!a->checking) return 1;
    a->close_pending=1; stop(a); return 0;
}
void scandisk_destroy(struct scandisk_app *a)
{
    if (a->worker) { pthread_join(a->worker->thread,NULL); free(a->worker); a->worker=NULL; }
    du_timer_stop(a->ui,SD_TIMER); a->ui->service=NULL;
}
static void start(struct scandisk_app *a)
{
    if (a->checking || !a->count) return;
    a->pending = selected_mask(a);
    a->checking = 1; a->stopping=a->close_pending=0; a->completed=a->selected_count=0;
    a->checked=a->unchecked=a->unfixed=a->fixed=0; a->cancelled=a->failed=a->short_memory=0;   /* this check's outcome */
    for (unsigned i=0;i<a->count;i++) if (a->pending&(1u<<i)) a->selected_count++;
    enable(a, 0); du_set_text(du_get(a->ui,SD_START),C_("scandisk start", "S&top")); du_invalidate_widget(a->ui,SD_START);
    char text[64]; unsigned first = 0;
    while (first < a->count && !(a->pending & (1u << first))) first++;
    snprintf(text, sizeof(text), _("Checking drive %c:..."), 'A' + a->drives[first < a->count ? first : 0]);
    status(a, text);
    struct du_widget *p = du_get(a->ui, SD_PROGRESS); p->total = (int)a->selected_count; p->value = 0; du_invalidate_widget(a->ui, SD_PROGRESS);
    du_timer_start(a->ui, SD_TIMER, 50000000ull, 0);
}
void scandisk_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct scandisk_app *a = user;
    switch (e->type) {
    case DU_EV_ACTIVATE:
        if (e->id == SD_START) { if (a->checking) stop(a); else start(a); }
        else if ((e->id == SD_CLOSE || e->id == SD_M_EXIT) && scandisk_close_request(a) && a->quit) a->quit(a->host);
        else if (e->id == SD_M_ABOUT) {
            if (du_about(u, "ScanDisk", _("Checks FAT drives: files, folders, disk surface.\nCode: MIT.")))
            du_message(u, 0, _("About ScanDisk"), _("CiukiOS ScanDisk - Classic computing, one woof at a time.\n"
                       "Checks FAT drives: files and folders, lost fragments, cross-linked files and, with Thorough, "
                       "the disk surface.\nCode: MIT."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
        }
        break;
    case DU_EV_SELECT:
        if (e->id == SD_DRIVES && e->index >= 0 && (unsigned)e->index < a->count) {
            if (!(e->modifiers & DU_CTRL)) for (unsigned i = 0; i < a->count; i++) a->items[i].selected = 0;
            a->items[e->index].selected = !a->items[e->index].selected || !(e->modifiers & DU_CTRL);
            du_invalidate_widget(u, SD_DRIVES);
        }
        break;
    case DU_EV_TICK:
        if (e->id == SD_TIMER && a->auto_quit) { a->auto_quit = 0; du_timer_stop(u, SD_TIMER); if (a->quit) a->quit(a->host); }
        else if (e->id == SD_TIMER && a->checking) {
            if (a->worker) scandisk_service(u,a);
            else if (!du_dialog_id(u)) check_next(a);
        }
        break;
    case DU_EV_DIALOG:
        if (e->id == SD_RESULT && a->checking) scandisk_next(a);
        break;
    default: break;
    }
}
