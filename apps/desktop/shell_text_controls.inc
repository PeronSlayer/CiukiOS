/* SPDX-License-Identifier: MIT
 * The shell's text fields and shutdown form use the application toolkit.
 * Included after shell_text; no separate event or clipboard implementation. */
/* Local clipboard reads return to the shell event loop while an owner renders.
 * Keep the target snapshot; any input or focus change cancels a pending paste. */
extern int desk_clip_local_status(struct desktop *) __attribute__((weak));
extern void desk_clip_local_cancel(struct desktop *) __attribute__((weak));
struct shell_edit_paste {
    struct du_ui *ui;
    int mode, focus;
    size_t cursor, anchor;
    char text[DU_TEXT_MAX];
};
static void shell_edit_cancel_paste(struct desktop *d)
{
    if(!d->sh.text_paste)return;
    if(desk_clip_local_cancel)desk_clip_local_cancel(d);
    free(d->sh.text_paste);d->sh.text_paste=NULL;
}
void desk_shell_edit_blur(struct desktop *d)
{
    shell_edit_cancel_paste(d);
    if(d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_CONSOLE)damage(d,dc_caret(d,d->focus));
    for(int k=0;k<3;k++)if(d->sh.text_editors[k]) {
        struct du_rect r=du_active_text_caret(d->sh.text_editors[k]);damage(d,(struct desk_box){r.x,r.y,r.w,r.h});
    }
    if(d->sh.text_editor) {du_popups_close(d->sh.text_editor);du_release(d->sh.text_editor);}
    if(d->sh.shutdown_ui) {
        struct du_dialog *dialog=&d->sh.shutdown_ui->dialog;
        for(unsigned k=0;k<dialog->count;k++)dialog->items[k].pressed=0;
        dialog->capture=-1;
    }
}
static void shell_widget_state(struct desktop *d,struct du_ui *u)
{
    u->canvas.pixels=d->pixels;u->canvas.width=d->width;u->canvas.height=d->height;
    u->canvas.clip=(struct du_rect){0,0,(int)d->width,(int)d->height};
    u->input_layout=(unsigned)d->sh.cfg.keyboard;u->caps=d->text_caps;
    u->input_blink_ms=(unsigned)d->sh.cfg.cursor_blink_ms;
    u->input_double_ms=(unsigned)d->sh.cfg.double_click_ms;
    u->now=d->now_ns;u->modifiers=d->sh.modifiers;
    u->keys[DU_KEY_LSHIFT]=!!(u->modifiers&DU_SHIFT);u->keys[DU_KEY_RSHIFT]=0;
    u->keys[DU_KEY_LCTRL]=!!(u->modifiers&DU_CTRL);u->keys[DU_KEY_RCTRL]=0;
    u->keys[DU_KEY_RALT]=d->sh.alt_code==DU_KEY_RALT;
    u->keys[DU_KEY_LALT]=!!(u->modifiers&DU_ALT) && !u->keys[DU_KEY_RALT];
}
static char *shell_edit_value(struct desktop *d,int mode,size_t *cap,unsigned **cursor,int **all)
{
    if(mode==1 && d->sh.run) {
        *cap=sizeof(d->sh.run_text);*cursor=&d->sh.run->cursor;*all=&d->sh.run->select_all;return d->sh.run_text;
    }
    if(mode==2) { *cap=sizeof(d->sh.icon_edit);*cursor=&d->sh.icon_edit_cursor;*all=&d->sh.icon_edit_select_all;return d->sh.icon_edit; }
    if(mode==3 && d->sh.folder) {
        *cap=sizeof(d->sh.folder->edit);*cursor=&d->sh.folder->cursor;*all=&d->sh.folder->select_all;return d->sh.folder->edit;
    }
    return NULL;
}
static struct du_ui *shell_edit_ui(struct desktop *d,int mode)
{
    size_t cap=0;unsigned *cursor=NULL;int *all=NULL;
    char *text=shell_edit_value(d,mode,&cap,&cursor,&all);if(!text)return NULL;
    struct du_ui *u=d->sh.text_editors[mode-1];
    if(!u) {
        u=calloc(1,sizeof(*u));if(!u)return NULL;
        d->sh.text_editors[mode-1]=u;
    }
    if(!u->count) {
        du_init(u,d->pixels,d->width,d->height);
        du_add(u,DU_EDIT,1,(struct du_rect){0},text);du_focus(u,1);
        u->widgets[0].cursor=*cursor;u->widgets[0].anchor=*all?0:*cursor;
    }
    struct du_widget *w=&u->widgets[0];
    if(strcmp(w->text,text)) { du_set_text(w,text);memset(&w->edit_undo,0,sizeof(w->edit_undo));w->cursor=*cursor;w->anchor=*all?0:*cursor; }
    /* fx-renameedit: select_all with a cursor short of the end is the initial selection of a name
     * without its extension; the widget keeps its own selection from then on. */
    w->text_limit=cap;shell_widget_state(d,u);
    if(mode==1) {
        int index=internal_find(d,DESK_INTERNAL_RUN);if(index<0)return NULL;
        struct desk_box c=desk_content(&d->clients[index]);
        w->box=(struct du_rect){c.x+56,c.y+52,c.w-88,22};
    } else if(mode!=1) {
        int index=mode==2?d->sh.icon_editing:d->sh.folder->editing+3;
        if(index>=0 && index<d->sh.icon_count) icon_edit_fit(d,index,w);
    }
    return u;
}
static void shell_edit_sync(struct desktop *d,int mode,struct du_ui *u)
{
    size_t cap=0;unsigned *cursor=NULL;int *all=NULL;
    char *text=shell_edit_value(d,mode,&cap,&cursor,&all);if(!text)return;
    struct du_widget *w=&u->widgets[0];
    if(!d->sh.text_paste && desk_clip_local_status && desk_clip_local_status(d)==1) {
        struct shell_edit_paste *p=calloc(1,sizeof(*p));
        if(p) {
            p->ui=u;p->mode=mode;p->focus=d->focus;p->cursor=w->cursor;p->anchor=w->anchor;
            snprintf(p->text,sizeof(p->text),"%s",w->text);d->sh.text_paste=p;
        } else if(desk_clip_local_cancel)desk_clip_local_cancel(d);
    }
    if(mode==1 && d->sh.run && strcmp(text,w->text))d->sh.run->edited=1;
    snprintf(text,cap,"%s",w->text);*cursor=(unsigned)w->cursor;
    *all=w->anchor==0 && w->cursor==strlen(w->text) && w->cursor!=0;
    if(mode==1)d->sh.run_length=(unsigned)strlen(text);
    else d->sh.background_valid=0;
    d->shell_caret_hidden=0;d->shell_caret_next=0;
    if(mode==1) {damage_all(d);return;}
    /* fx-renameedit: the label editor is refitted to the new text at once; the union of its old and new box
     * is repainted (a shrinking box uncovers the wallpaper and icons behind it). */
    if(shell_edit_ui(d,mode))damage(d,d->sh.label_edit_box);
}
static void shell_edit_draw(struct desktop *d,int mode,struct du_canvas *c,struct du_rect box,int focused)
{
    struct du_ui *u=shell_edit_ui(d,mode);if(!u)return;
    u->canvas=*c;u->focused_window=focused;u->input_caret_on=!d->shell_caret_hidden;
    if(mode==1)u->widgets[0].box=box;   /* the label editors keep the box fitted to their text */
    du_draw_widget(u,&u->widgets[0],focused);
}
static void shell_edit_key(struct desktop *d,int mode,int code,int value)
{
    struct du_ui *u=shell_edit_ui(d,mode);if(!u)return;
    if(value)shell_edit_cancel_paste(d);
    d->sh.text_editor=u;d->sh.text_editor_mode=mode;
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=value,.monotonic_ns=d->now_ns};
    if(d->sh.text_insert) e=(struct ciuki_input_event){.type=CIUKI_INPUT_TEXT,.source=2,.code=(int)d->sh.text_insert,.monotonic_ns=d->now_ns};
    du_input(u,&e);shell_edit_sync(d,mode,u);
}
static int shell_edit_pointer(struct desktop *d,int mode,int button,int down)
{
    struct du_ui *u=shell_edit_ui(d,mode);if(!u)return 0;
    int inside=du_contains(u->widgets[0].box,d->mouse_x,d->mouse_y);
    if(!inside && !u->popup && u->capture<0)return 0;
    if(down) {shell_edit_cancel_paste(d);d->shell_caret_hidden=0;d->shell_caret_next=0;}
    d->sh.text_editor=u;d->sh.text_editor_mode=mode;
    if(mode==1 && d->sh.run)d->sh.run->focus=0;
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=d->mouse_x,.value2=d->mouse_y,.monotonic_ns=d->now_ns};
    du_input(u,&e);
    e=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=button,.value=down,.monotonic_ns=d->now_ns};
    du_input(u,&e);shell_edit_sync(d,mode,u);return 1;
}

static void shell_edit_tick(struct desktop *d)
{
    struct shell_edit_paste *p=d->sh.text_paste;if(!p)return;
    int status=desk_clip_local_status(d);
    struct du_ui *u=d->sh.text_editors[p->mode-1];
    int active=p->mode==1 ? d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_RUN && d->sh.run && !d->sh.run->focus :
        d->focus<0 && (p->mode==2 ? d->sh.icon_editing>=0 : d->sh.folder && d->sh.folder->editing>=0);
    size_t cap=0;unsigned *cursor=NULL;int *all=NULL;
    char *text=shell_edit_value(d,p->mode,&cap,&cursor,&all);
    if(!active || !text || strcmp(text,p->text) || *cursor!=p->cursor ||
       p->focus!=d->focus || u!=p->ui || !u ||
       u->widgets[0].cursor!=p->cursor || u->widgets[0].anchor!=p->anchor || strcmp(u->widgets[0].text,p->text) || status<0) {
        shell_edit_cancel_paste(d);return;
    }
    if(status==2) {
        int mode=p->mode;
        shell_edit_cancel_paste(d);
        unsigned modifiers=u->modifiers;int ready=u->input_text_ready;u->modifiers=DU_CTRL;u->input_text_ready=0;
        du_widget_key(u,&u->widgets[0],0x2f);u->modifiers=modifiers;u->input_text_ready=ready;
        shell_edit_sync(d,mode,u);
    }
}

static void shutdown_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct desktop *d=ctx;
    if(e->type==DU_EV_CHANGE || e->type==DU_EV_ACTIVATE)
        for(int k=0;k<SD_CHOICES;k++) if(u->dialog.items[4+k].value)d->sh.shutdown_sel=k;
}
static int shutdown_accept(struct du_ui *u,int button,void *ctx)
{
    /* fx-w98audit: the dialog's own window, not whichever window has the
     * focus (after Help, OK and Cancel used to do nothing). */
    struct desktop *d=ctx;int index=d->sh.shutdown_ui_window-1;
    if(index<0 || index>=DESK_CLIENTS || d->clients[index].internal!=DESK_INTERNAL_SHUTDOWN)return 1;
    shutdown_changed(u,&(struct du_event){.type=DU_EV_CHANGE},d);
    if(button==0)shutdown_commit(d,index);
    else if(button==1)desk_request_close(d,index);
    else launch_named(d,"help",NULL);
    return 1; /* the shell owns the lifetime and Help retains the form */
}
static struct du_ui *shutdown_ui(struct desktop *d,int index)
{
    if(index<0 || index>=DESK_CLIENTS)return NULL;
    struct du_ui *u=d->sh.shutdown_ui;
    if(!u) {u=calloc(1,sizeof(*u));if(!u)return NULL;du_init(u,d->pixels,d->width,d->height);d->sh.shutdown_ui=u;}
    struct desk_box content=desk_content(&d->clients[index]);
    if(!d->sh.shutdown_ui_window) {
        while(u->dialog.kind)du_dialog_close(u);
        /* fx-deskgreen: the buttons share the choices' context, so the catalogue
         * check sees every access key of the dialog in both languages. */
        const char *buttons[]={C_("dialog:shutdown","OK"),C_("dialog:shutdown","Cancel"),C_("dialog:shutdown","&Help")};
        du_form_dialog(u,1,_("Shut Down CiukiOS"),"",content.w,content.h,buttons,3,1);
        u->dialog.accept=shutdown_accept;u->dialog.accept_ctx=d;u->dialog.changed=shutdown_changed;u->dialog.sheet_ctx=d;
        for(int k=0;k<SD_CHOICES;k++) {
            struct du_widget *w=du_property_control(u,4+(unsigned)k,DU_RADIO,100+k,(struct du_rect){0},C_("dialog:shutdown",shutdown_names[k]));
            w->total=1;w->value=k==d->sh.shutdown_sel;
        }
        u->dialog.items[0].def=1;u->dialog.focus=4+d->sh.shutdown_sel;
        d->sh.shutdown_ui_window=index+1;
    }
    shell_widget_state(d,u);u->dialog.box=R(d->clients[index].frame);
    for(int k=0;k<3;k++)u->dialog.items[k].box=R(button_box(content,k,3));
    for(int k=0,row=0;k<SD_CHOICES;k++) {
        struct du_widget *w=&u->dialog.items[4+k];w->hidden=!shutdown_shown(d,k);w->value=k==d->sh.shutdown_sel;
        if(!w->hidden)w->box=(struct du_rect){content.x+SD_RADIO_X,content.y+SD_RADIO_Y+row++*SD_RADIO_STEP-3,SD_RADIO_W,SD_RADIO_STEP};
    }
    return u;
}
static void shutdown_draw(struct desktop *d,int index,struct du_canvas *c)
{
    struct du_ui *u=shutdown_ui(d,index);if(!u)return;u->canvas=*c;
    for(unsigned k=0;k<u->dialog.count;k++)if(!u->dialog.items[k].hidden)
        du_draw_widget(u,&u->dialog.items[k],(int)k==u->dialog.focus);
}
static void shutdown_input(struct desktop *d,int index,struct ciuki_input_event e)
{
    struct du_ui *u=shutdown_ui(d,index);if(!u)return;
    e.monotonic_ns=d->now_ns;du_input(u,&e);damage_all(d);
}
