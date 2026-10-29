/* SPDX-License-Identifier: MIT
 * Installed-font preview and administrator installation/removal. */
#include "control.h"
#include "job.h"
#include <stdlib.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

struct cp_font_job {
    struct cp_job job;
    struct cp_app *result;
    int operation, copy, error;
    char source[260];
    struct cp_font_entry remove;
};
static const char *directory(struct cp_app *a) { return a->host.fonts_path ? a->host.fonts_path : "/System/fonts"; }
void cp_fonts_close(struct cp_app *a)
{
    if (a->font_job) {
        cp_job_finish(&a->font_job->job);
        ciuki_font_close(a->font_job->result->font_face); free(a->font_job->result); free(a->font_job); a->font_job=NULL;
    }
    ciuki_font_close(a->font_face); a->font_face = NULL;
    a->font_count = 0; a->fonts_loaded = 0;
}
static int path(struct cp_app *a, const char *name, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s/%s", directory(a), name);
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}
static void select_face(struct cp_app *a, unsigned selected)
{
    ciuki_font_close(a->font_face); a->font_face = NULL;
    a->font_selected = selected;
    for (unsigned i = 0; i < a->font_count; i++) a->font_items[i].selected = i == selected;
    char filename[512];
    if (selected < a->font_count &&
        (a->fonts[selected].path[0] ? (snprintf(filename,sizeof(filename),"%s",a->fonts[selected].path),0) : path(a, a->fonts[selected].file, filename, sizeof(filename)))==0 &&
        !ciuki_font_open(filename, &a->font_face))
        snprintf(a->font_status, sizeof(a->font_status), "%u installed fonts. Preview at 96 dpi.", a->font_count);
    else snprintf(a->font_status, sizeof(a->font_status), "Font preview unavailable: %s", strerror(errno));
}
static int before(const struct cp_font_entry *a, const struct cp_font_entry *b)
{
    int n = strcmp(a->family, b->family);
    if (!n) n = strcmp(a->style, b->style);
    if (!n) n = strcmp(a->file, b->file);
    return n < 0;
}
static void enumerate(struct cp_app *a)
{
    a->fonts_loaded = 1; a->font_count = 0; a->font_selected = 0;
    DIR *d = opendir(directory(a));
    if (!d) { snprintf(a->font_status, sizeof(a->font_status), "Font store unavailable: %s", strerror(errno)); return; }
    struct dirent *entry; unsigned skipped = 0;
    while ((entry = readdir(d))) {
        size_t n = strlen(entry->d_name);
        if (n < 5 || strcasecmp(entry->d_name + n - 4, ".ttf")) continue;
        char filename[512]; struct ciuki_font_face *face;
        if (n >= sizeof(a->fonts[0].file) || a->font_count == CP_FONTS_MAX ||
            path(a, entry->d_name, filename, sizeof(filename)) || ciuki_font_open(filename, &face)) { skipped++; continue; }
        struct ciuki_font_metrics metrics;
        ciuki_font_get_metrics(face, &metrics); ciuki_font_close(face);
        struct cp_font_entry value = {0};
        memcpy(value.family, metrics.family, sizeof(value.family)); memcpy(value.style, metrics.style, sizeof(value.style));
        memcpy(value.file, entry->d_name, n + 1);
        if(strlen(filename)>=sizeof(value.path)) { skipped++;continue; }
        strcpy(value.path,filename);
        unsigned at = a->font_count++;
        while (at && before(&value, &a->fonts[at - 1])) { a->fonts[at] = a->fonts[at - 1]; at--; }
        a->fonts[at] = value;
    }
    closedir(d);
    if(a->host.font_catalog && a->font_count<CP_FONTS_MAX) {
        int count=a->host.font_catalog(a->host.ctx,a->fonts+a->font_count,CP_FONTS_MAX-a->font_count);
        if(count>=0 && (unsigned)count<=CP_FONTS_MAX-a->font_count)a->font_count+=(unsigned)count;
        else skipped++;
    }
    for (unsigned i = 0; i < a->font_count; i++)
        a->font_items[i] = (struct du_item){.text = {a->fonts[i].family, a->fonts[i].style, a->fonts[i].file}};
    if (a->font_count) select_face(a, 0);
    else snprintf(a->font_status, sizeof(a->font_status), "No readable TrueType fonts installed.");
    if (skipped) snprintf(a->font_status, sizeof(a->font_status), "%u installed fonts; %u unavailable or beyond the list limit.", a->font_count, skipped);
    if(a->font_count==CP_FONTS_MAX)snprintf(a->font_status,sizeof(a->font_status),"Showing %u fonts; list limit reached.",a->font_count);
}
void cp_fonts_build(struct cp_app *a)
{
    if (!a->fonts_loaded) {
        if (a->host.fonts_async) { a->fonts_loaded=-1; strcpy(a->font_status,"Loading installed fonts..."); }
        else enumerate(a);
    }
    int busy=a->fonts_loaded<0;
    a->font_commands[0]=(struct du_menu_item){"&Install New Font...",CP_FONT_INSTALL,0,0,!a->host.font_install || busy ? DU_ITEM_DISABLED : 0};
    a->font_commands[1]=(struct du_menu_item){"&Delete",CP_FONT_DELETE,DU_KEY_DELETE,0,!a->host.font_remove || busy ? DU_ITEM_DISABLED : 0};
    a->font_menu=(struct du_menu){"&File",a->font_commands,2};
    a->ui->menus=&a->font_menu;a->ui->menu_count=1;
    struct du_widget *w=du_add(a->ui,DU_BUTTON,CP_FONT_INSTALL,(struct du_rect){24,110,180,24},"Install New Font...");
    w->disabled=!a->host.font_install || busy;
    w=du_add(a->ui,DU_BUTTON,CP_FONT_DELETE,(struct du_rect){216,110,96,24},"Delete");
    w->disabled=!a->host.font_remove || busy;
    w = du_add(a->ui, DU_LISTVIEW, CP_FONT_LIST, (struct du_rect){24, 164, CP_WIDTH - 48, 66}, "");
    w->items = a->font_items; w->count = a->font_count; w->view = DU_DETAILS; w->active = (int)a->font_selected;
    w->inactive_selection = 1; w->column_count = 3; w->anchors = DU_ANCHOR_GROW_X;
    w->columns[0] = (struct du_column){"Family", 132, 0}; w->columns[1] = (struct du_column){"Style", 90, 0};
    w->columns[2] = (struct du_column){"File", 268, 0};
}
static void read_fonts(void *arg)
{
    struct cp_font_job *j=arg;struct cp_app *a=j->result;
    if(j->operation==CP_FONT_INSTALL)j->error=a->host.font_install(a->host.ctx,j->source,j->copy);
    if(j->operation==CP_FONT_DELETE)j->error=a->host.font_remove(a->host.ctx,&j->remove);
    enumerate(a);
    if(j->operation)snprintf(a->font_status,sizeof(a->font_status),j->error ? "Font change failed: %s" : "Font %s.",
        j->error ? strerror(-j->error) : j->operation==CP_FONT_INSTALL ? "installed" : "removed");
}
static void change(struct cp_app *a,int operation,const char *source,int copy)
{
    if(a->font_job || a->fonts_loaded<0)return;
    struct cp_font_job *j=calloc(1,sizeof(*j));
    if(j)j->result=calloc(1,sizeof(*j->result));
    if(!j || !j->result) { free(j);strcpy(a->font_status,"Font change failed: not enough memory.");return; }
    j->operation=operation;j->copy=copy;j->remove=a->font_delete;j->result->host=a->host;
    if(source)snprintf(j->source,sizeof(j->source),"%s",source);
    if(cp_job_start(&j->job,read_fonts,j,a->host.job_notify,a->host.ctx)) {
        free(j->result);free(j);strcpy(a->font_status,"Font worker unavailable.");return;
    }
    a->font_job=j;a->fonts_loaded=-1;
    for(unsigned i=0;i<2;i++)a->font_commands[i].flags=DU_ITEM_DISABLED;
    du_get(a->ui,CP_FONT_INSTALL)->disabled=1;du_get(a->ui,CP_FONT_DELETE)->disabled=1;
    strcpy(a->font_status,"Updating installed fonts...");a->ui->dirty=1;
}
void cp_fonts_poll(struct cp_app *a)
{
    if (a->fonts_loaded!=-1) return;
    if (!a->font_job) {
        struct cp_font_job *j=calloc(1,sizeof(*j));
        if (j) j->result=calloc(1,sizeof(*j->result));
        if (!j || !j->result) { free(j); a->fonts_loaded=1; strcpy(a->font_status,"Font list unavailable: not enough memory."); return; }
        j->result->host=a->host;
        if (cp_job_start(&j->job,read_fonts,j,a->host.job_notify,a->host.ctx)) { free(j->result); free(j); a->fonts_loaded=1; strcpy(a->font_status,"Font worker unavailable."); return; }
        a->font_job=j; return;
    }
    struct cp_font_job *j=a->font_job;
    if (!cp_job_ready(&j->job)) return;
    cp_job_finish(&j->job);
    ciuki_font_close(a->font_face);
    memcpy(a->fonts,j->result->fonts,sizeof(a->fonts)); a->font_count=j->result->font_count;
    a->font_face=j->result->font_face; a->font_selected=0; a->fonts_loaded=1;
    strcpy(a->font_status,j->result->font_status);
    for (unsigned i=0;i<a->font_count;i++) a->font_items[i]=(struct du_item){.text={a->fonts[i].family,a->fonts[i].style,a->fonts[i].file}};
    struct du_widget *w=du_get(a->ui,CP_FONT_LIST);
    if (w) { w->items=a->font_items; w->count=a->font_count; du_invalidate(a->ui,w->box); }
    if (a->page==CP_FONTS) du_invalidate(a->ui,(struct du_rect){24,236,a->ui->canvas.width-48,114});
    w=du_get(a->ui,CP_FONT_INSTALL);if(w)w->disabled=!a->host.font_install;
    w=du_get(a->ui,CP_FONT_DELETE);if(w)w->disabled=!a->host.font_remove;
    du_invalidate_widget(a->ui,CP_FONT_INSTALL);du_invalidate_widget(a->ui,CP_FONT_DELETE);
    a->font_commands[0].flags=a->host.font_install ? 0 : DU_ITEM_DISABLED;
    a->font_commands[1].flags=a->host.font_remove ? 0 : DU_ITEM_DISABLED;
    free(j->result); free(j); a->font_job=NULL;
}
int cp_fonts_event(struct cp_app *a, const struct du_event *e)
{
    if(a->page!=CP_FONTS)return 0;
    int remove=(e->id==CP_FONT_DELETE && e->type==DU_EV_ACTIVATE) ||
        (e->type==DU_EV_KEY && e->key==DU_KEY_DELETE && du_focused(a->ui)==CP_FONT_LIST);
    if(e->id==CP_FONT_INSTALL && e->type==DU_EV_ACTIVATE && a->host.font_install && a->fonts_loaded>=0) {
        static const struct du_file_filter filter={"TrueType fonts (*.ttf)","*.ttf"};
        struct du_file_options opts={.title="Install New Font",.folder="/",.filters=&filter,.filter_count=1,
            .flags=DU_FILE_FILE_MUST_EXIST|DU_FILE_PATH_MUST_EXIST|DU_FILE_NO_NEW_FOLDER|DU_FILE_READONLY_BOX|DU_FILE_READONLY};
        int result=du_file_open(a->ui,CP_FONT_PICK,&opts);
        if(result)snprintf(a->font_status,sizeof(a->font_status),"Cannot open font folder: %s",strerror(-result));
        else for(unsigned i=0;i<a->ui->dialog.count;i++)if(a->ui->dialog.items[i].kind==DU_CHECKBOX)
            du_set_text(&a->ui->dialog.items[i],"&Copy fonts to Fonts folder");
        return 1;
    }
    if(e->id==CP_FONT_PICK && e->type==DU_EV_DIALOG) {
        if(!e->index && e->text && strlen(e->text)<260 && a->host.font_install)
            change(a,CP_FONT_INSTALL,e->text,!!(e->modifiers&DU_FILE_READONLY));
        return 1;
    }
    if(remove && a->host.font_remove && a->fonts_loaded>=0 && a->font_selected<a->font_count) {
        a->font_delete=a->fonts[a->font_selected];
        if(!a->font_delete.installed)du_message(a->ui,CP_FONT_CONFIRM,"Delete Font","This font is used by the system and cannot be deleted.",DU_DLG_ICON_WARNING,NULL,0,0,0);
        else {
            static const char *const buttons[]={"Delete","Cancel"};char body[256];
            snprintf(body,sizeof(body),"Delete %s %s?",a->font_delete.family,a->font_delete.style);
            du_message(a->ui,CP_FONT_CONFIRM,"Delete Font",body,DU_DLG_ICON_QUESTION,buttons,2,1,1);
        }
        return 1;
    }
    if(e->id==CP_FONT_CONFIRM && e->type==DU_EV_DIALOG) {
        if(!e->index && a->font_delete.installed && a->host.font_remove)change(a,CP_FONT_DELETE,NULL,0);
        return 1;
    }
    if(e->id!=CP_FONT_LIST)return 0;
    if ((e->type == DU_EV_SELECT || e->type == DU_EV_OPEN) && e->index >= 0 && (unsigned)e->index < a->font_count) {
        select_face(a,(unsigned)e->index); du_invalidate_widget(a->ui,CP_FONT_LIST); du_invalidate(a->ui,(struct du_rect){24,236,a->ui->canvas.width-48,114});
    }
    return 1;
}
void cp_fonts_paint(struct cp_app *a, struct du_canvas *c)
{
    struct du_rect visible=du_intersection(c->clip,(struct du_rect){24,236,c->width-48,114});
    if (visible.w<=0 || visible.h<=0) return;
    static const char sample[] = "Classic computing, one woof at a time.";
    du_text_fit(c, 24, 236, c->width - 48, a->font_status, DU_INK);
    struct du_rect box = {24, 258, c->width - 48, 92};
    du_well(c, box, DU_WINDOW);
    struct du_canvas preview = *c;
    preview.clip = du_intersection(c->clip, (struct du_rect){box.x + 4, box.y + 4, box.w - 8, box.h - 8});
    du_text(&preview, 32, 262, "10 pt", DU_INK); du_text(&preview, 32, 305, "14 pt", DU_INK);
    if (a->font_face && (du_text_face(&preview, a->font_face, 853, 32, 286, sample, DU_INK) ||
                         du_text_face(&preview, a->font_face, 1195, 32, 335, sample, DU_INK))) {
        du_text_fit(&preview, 32, 270, box.w - 16, "Font rendering failed.", DU_INK);
    }
}
