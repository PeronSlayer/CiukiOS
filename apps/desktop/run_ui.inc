/* G9 shell drawing/input. Included after button_box. SPDX-License-Identifier: MIT */
#include "l10n.h"   /* fx-l10n: also when a test includes this file directly */
static int run_rows(const struct desk_run_ui *r)
{ int n=(int)strlen(r->history.order); return n<8 ? n : 8; }
void desk_run_remember(struct desktop *d,const char *command)
{
    struct desk_shell *s=&d->sh;
    if (!command[0] || strlen(command)>=DESK_RUN_MAX) return;
    /* Keep acceptance order when several launcher jobs complete in one turn.
     * The newest 26 distinct pending commands completely determine the MRU. */
    unsigned at=0;
    while (at<s->run_save_count && !fm_same_path(s->run_saves[at],command)) at++;
    if (at==s->run_save_count && s->run_save_count==DESK_RUN_MRU) at=0;
    if (at<s->run_save_count) {
        memmove(s->run_saves+at,s->run_saves+at+1,(s->run_save_count-at-1)*sizeof(s->run_saves[0]));
        s->run_save_count--;
    }
    strcpy(s->run_saves[s->run_save_count++],command);
}
static void run_resize(struct desktop *d)
{
    int i=internal_find(d,DESK_INTERNAL_RUN); struct desk_run_ui *r=d->sh.run;
    if (i<0 || !r) return;
    struct desk_client *c=&d->clients[i]; damage(d,desk_outer(c));
    unsigned w,h; internal_size(d,DESK_INTERNAL_RUN,&w,&h);
    if (r->dropdown) h+=(unsigned)(run_rows(r)*18+4);
    c->info.width=w; c->info.height=h;
    c->frame.w=(int)w+2*DESK_BORDER; c->frame.h=(int)h+DESK_TITLE+DESK_BORDER;
    damage(d,desk_outer(c));
    /* fx-owned-dialogs-2: Browse is its own window owned by Run (Windows 98
     * GetOpenFileName with the Run dialog as hwndOwner); Run keeps its
     * size, title and command underneath it. */
    int b=internal_find(d,DESK_INTERNAL_RUN_BROWSE);
    if (b>=0 && r->browser) {
        struct desk_client *bc=&d->clients[b]; damage(d,desk_outer(bc));
        internal_size(d,DESK_INTERNAL_RUN_BROWSE,&w,&h);
        bc->info.width=w; bc->info.height=h;
        bc->frame.w=(int)w+2*DESK_BORDER; bc->frame.h=(int)h+DESK_TITLE+DESK_BORDER;
        damage(d,desk_outer(bc));
    }
}
/* runbox-fix: one serial record whenever something other than the user's own
 * editing replaces the Run field, so a QEMU or hardware log shows which
 * asynchronous source rewrote a command being typed:
 *   [desktop] run-text source=<history|browse|result> length=<n> edited=<0|1> */
static void run_text_record(struct desktop *d,const char *source)
{
    char line[96];
    int n=snprintf(line,sizeof(line),"[desktop] run-text source=%s length=%u edited=%d",source,
                   d->sh.run_length,d->sh.run ? d->sh.run->edited : 0);
    if (n>0 && (size_t)n<sizeof(line)) desk_diag_record(line,n);
}
static void run_select(struct desktop *d,int selected)
{
    struct desk_run_ui *r=d->sh.run; if (!r) return;
    int count=(int)strlen(r->history.order); if (!count) return;
    if (selected<0) selected=count-1;
    if (selected>=count) selected=0;
    r->selected=selected;
    if (selected<r->top) r->top=selected;
    if (selected>=r->top+run_rows(r)) r->top=selected-run_rows(r)+1;
    strcpy(d->sh.run_text,r->history.commands[(unsigned)(r->history.order[selected]-'a')]);
    d->sh.run_length=(unsigned)strlen(d->sh.run_text); r->cursor=d->sh.run_length; r->select_all=1;
}
void desk_run_history_ready(struct desktop *d,const struct desk_run_history *h)
{
    if (!d->sh.run) return;
    d->sh.run->history=*h; d->sh.run->selected=-1; d->sh.run->top=0;
    /* runbox-fix: the MRU read is asynchronous (registry worker; 2 s under a
     * storage barrier on the acc-accounts run). Windows 98 preselects the last
     * command only in a field the user has not touched: once a key, paste or
     * click changed it (even back to empty), the late list never replaces it. */
    if (!d->sh.run_length && !d->sh.run->edited && h->order[0] && !d->sh.run->busy) {
        run_select(d,0); run_text_record(d,"history");
    }
    run_resize(d);
}
/* fx-bigfolders: the Browse dialog's lister streams the worker's snapshot of the folder (any number of entries); a
 * folder not read yet is asked for and lists empty until desk_run_browse_ready_items opens the dialog on it again. */
static int run_list_each(void *ctx,const char *path,du_file_emit emit,void *sink)
{
    struct desktop *d=ctx; struct desk_run_ui *r=d->sh.run; char native[FM_PATH];
    int e=fm_posix_path(native,path); if (e) return e;
    if (strlen(native)>=sizeof(r->browse_path)) return -ENAMETOOLONG;
    if (r->browse_ready && !strcmp(native,r->browse_cached)) {
        if (r->browse_error) return r->browse_error;
        struct du_file_entry *one=r->entry_count ? malloc(sizeof(*one)) : NULL;
        if (r->entry_count && !one) return -ENOMEM;
        for (unsigned i=0;!e && i<r->entry_count;i++) {
            snprintf(one->name,sizeof(one->name),"%s",r->entries[i].name);
            one->directory=r->entries[i].directory; one->size=r->entries[i].size; one->attributes=r->entries[i].attributes;
            e=emit(sink,one);
        }
        free(one); return e;
    }
    strcpy(r->browse_path,native); r->browse_pending=1;
    return 0;
}
static int run_browse_open(struct desktop *d,const char *folder)
{
    struct du_file_options o={.title=_("Browse"),.folder=folder,.name="",.list_each=run_list_each,.lister_ctx=d};
    return du_file_open(d->sh.run->browser,1,&o);
}
static void run_entries_free(struct desk_run_ui *r)
{ free(r->entries); du_names_free(&r->entry_names); r->entries=NULL; r->entry_count=0; }
static void run_browse_event(struct du_ui *u,const struct du_event *e,void *ctx)
{
    (void)u; struct desktop *d=ctx; struct desk_run_ui *r=d->sh.run;
    if (e->type!=DU_EV_DIALOG) return;
    r->browser_done=1; r->browser_accept=e->index==0;
    const char *path=e->text;
    /* The common picker's join treats a typed drive path as a filename.
     * Recover that absolute path without changing the shared dialog ABI. */
    if (path) for (const char *p=path;*p;p++) {
        if ((p==path || p[-1]=='/') && ((*p>='A' && *p<='Z') || (*p>='a' && *p<='z')) &&
            p[1]==':' && (p[2]=='/' || p[2]=='\\')) { path=p; break; }
    }
    if (r->browser_accept && path && strlen(path)<sizeof(r->browse_result)) strcpy(r->browse_result,path);
    else {
        if (r->browser_accept) desk_shell_message(d,_("Browse"),_("The selected path is too long."),1);
        r->browser_accept=0;
    }
}
static void run_browse_finish(struct desktop *d)
{
    struct desk_run_ui *r=d->sh.run; if (!r || !r->browser_done) return;
    if (r->browser_accept) {
        char shown[FM_PATH];
        const char *path=fm_display_path(shown,r->browse_result) ? r->browse_result : shown;
        size_t length=strlen(path);
        if (length+3>sizeof(d->sh.run_text))
            desk_shell_message(d,_("Browse"),_("The selected path is too long."),1);
        else {
            d->sh.run_text[0]='"'; memcpy(d->sh.run_text+1,path,length);
            d->sh.run_text[length+1]='"'; d->sh.run_text[length+2]=0;
            d->sh.run_length=(unsigned)(length+2); r->cursor=d->sh.run_length; r->select_all=1;
            run_text_record(d,"browse");
        }
    }
    du_dialog_close_all(r->browser); free(r->browser); free(r->pixels); r->browser=NULL; r->pixels=NULL;
    run_entries_free(r); r->browse_cached[0]=0;
    r->browser_done=r->browse_pending=r->browse_ready=0; r->focus=0;
    int b=internal_find(d,DESK_INTERNAL_RUN_BROWSE);
    if (b>=0) desk_drop_client(d,b);   /* Run is active again (the owner of the closed window) */
    run_resize(d);
}
static void run_browse(struct desktop *d)
{
    struct desk_run_ui *r=d->sh.run; if (!r || r->busy || r->browser) return;
    r->browser=calloc(1,sizeof(*r->browser)); r->pixels=calloc(600*400,4);
    if (!r->browser || !r->pixels) {
        free(r->browser); free(r->pixels); r->browser=NULL; r->pixels=NULL;
        desk_shell_message(d,C_("dialog title","Run"),_("There is not enough memory to browse files."),1); return;
    }
    du_init(r->browser,r->pixels,600,400); r->browser->event=run_browse_event; r->browser->user=d;
    r->dropdown=0;
    if (run_browse_open(d,"/Programs")) {
        r->browser_done=1; r->browser_accept=0; run_browse_finish(d); return;
    }
    if (desk_internal_open(d,DESK_INTERNAL_RUN_BROWSE)<0) { r->browser_done=1; r->browser_accept=0; run_browse_finish(d); return; }
    run_resize(d);
}
/* The Browse window went (its Close button, Alt+F4, Run closing): Cancel. */
static void run_browse_closed(struct desktop *d)
{
    struct desk_run_ui *r=d->sh.run;
    if (!r || !r->browser) return;
    du_dialog_close_all(r->browser); free(r->browser); free(r->pixels); r->browser=NULL; r->pixels=NULL;
    run_entries_free(r); r->browse_cached[0]=0;
    r->browser_done=r->browse_pending=r->browse_ready=0; r->focus=0;
}
void desk_run_browse_ready_items(struct desktop *d,const char *path,struct du_file_item **entries,unsigned count,struct du_name_chunk **names,int error)
{
    struct desk_run_ui *r=d->sh.run;
    if (!r || !r->browser || strcmp(r->browse_path,path)) return;
    if (error==1) {
        strcpy(r->browse_result,path); r->browser_done=1; r->browser_accept=1; run_browse_finish(d); return;
    }
    run_entries_free(r);
    r->entries=*entries; r->entry_count=count; r->entry_names=*names; *entries=NULL; *names=NULL;
    r->browse_ready=1; r->browse_error=error;
    strcpy(r->browse_cached,path);
    if (error) {
        /* Keep the picker and allow a new path or Cancel after an I/O error. */
        if (d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_RUN)
            desk_shell_message(d,_("Browse"),ciuki_strerror(-error),1);
        else desk_shell_notice(d,_("Browse"),ciuki_strerror(-error),1);
    } else {
        (void)run_browse_open(d,path);
    }
    run_resize(d);
}
/* The fixed-array form (host tests): a copy of the entries as compact records. */
void desk_run_browse_ready(struct desktop *d,const char *path,const struct du_file_entry *entries,unsigned count,int error)
{
    struct du_file_item *items=count ? calloc(count,sizeof(*items)) : NULL; struct du_name_chunk *names=NULL;
    if (count && !items) { count=0; error=-ENOMEM; }
    for (unsigned i=0;i<count;i++) {
        const char *name=du_names_put(&names,entries[i].name);
        if (!name) { count=i; error=-ENOMEM; break; }
        items[i]=(struct du_file_item){name,entries[i].directory,entries[i].size,entries[i].attributes};
    }
    desk_run_browse_ready_items(d,path,&items,count,&names,error);
    free(items); du_names_free(&names);
}
static void run_browser_paint(struct desktop *d,struct desk_box content,struct desk_box clip)
{
    struct du_ui *u=d->sh.run->browser; if (u->dirty) du_render(u);
    struct desk_box b; if (!desk_intersect(content,clip,&b)) return;
    int sx=u->dialog.box.x+DESK_BORDER,sy=u->dialog.box.y+DESK_TITLE;
    for (int y=b.y;y<b.y+b.h;y++) memcpy(d->pixels+(size_t)y*d->width+b.x,
        u->canvas.pixels+(size_t)(sy+y-content.y)*u->canvas.width+sx+b.x-content.x,(size_t)b.w*4);
}
static void run_browser_input(struct desktop *d,const struct ciuki_input_event *e)
{
    struct desk_run_ui *r=d->sh.run;
    r->browser->keys[DU_KEY_LSHIFT]=!!(d->sh.modifiers&DU_SHIFT);
    r->browser->keys[DU_KEY_RSHIFT]=0;
    r->browser->keys[DU_KEY_LCTRL]=!!(d->sh.modifiers&DU_CTRL);
    r->browser->keys[DU_KEY_RCTRL]=0;
    r->browser->keys[DU_KEY_LALT]=!!(d->sh.modifiers&DU_ALT) && d->sh.alt_code!=0x138;
    r->browser->keys[DU_KEY_RALT]=d->sh.alt_code==0x138;
    r->browser->caps=d->text_caps;
    r->browser->input_layout=(unsigned)d->sh.cfg.keyboard;
    struct ciuki_input_event event=*e; event.monotonic_ns=d->now_ns;
    du_input(r->browser,&event); run_browse_finish(d);
    int i=internal_find(d,DESK_INTERNAL_RUN_BROWSE); if (i>=0) damage(d,desk_outer(&d->clients[i]));
}
/* The Run dialog after a failed command: ready again with the command
 * selected, and the reason in a message (text). */
void desk_run_result_text(struct desktop *d,const char *command,const char *text)
{
    int i=internal_find(d,DESK_INTERNAL_RUN);
    if (i<0) i=desk_internal_notice(d,DESK_INTERNAL_RUN);
    if (i>=0 && d->sh.run && (!d->sh.run_length || !strcmp(d->sh.run_text,command))) {
        d->sh.run->busy=0; d->sh.run->select_all=1;
        if (command!=d->sh.run_text) snprintf(d->sh.run_text,sizeof(d->sh.run_text),"%s",command);
        d->sh.run_length=(unsigned)strlen(d->sh.run_text); d->sh.run->cursor=d->sh.run_length;
        run_text_record(d,"result");
        damage(d,desk_outer(&d->clients[i]));
    }
    if (i>=0 && d->focus==i) desk_shell_message(d,C_("dialog title","Run"),text,1);
    else desk_shell_notice(d,C_("dialog title","Run"),text,1);
}
void desk_run_result(struct desktop *d,const char *command,int error)
{
    int i=internal_find(d,DESK_INTERNAL_RUN);
    if (!error) { if (i>=0 && !strcmp(d->sh.run_text,command)) desk_request_close(d,i); return; }
    /* fx-l10n: through a variable, as GCC's format-truncation pass took the
     * catalog lookup for a possibly null format here. */
    const char *format=_("'%.120s' could not be started.\n%s (%d). Check the name and try again.");
    if (!format) format="%s%s%d";   /* never taken: the lookup is never NULL */
    char text[240]; snprintf(text,sizeof(text),format,command,ciuki_strerror(-error),-error);
    desk_run_result_text(d,command,text);
}
