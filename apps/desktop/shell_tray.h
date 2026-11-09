/* G18 private implementation, included after tray geometry helpers. */
static struct desk_box program_tray_box(const struct desktop *d,unsigned slot)
{
    if (slot>=SH_PROGRAM_TRAY || !d->sh.program_tray[slot].window) return (struct desk_box){0};
    struct desk_box b=tray_box(d);
    unsigned before=0;
    for (unsigned k=0;k<slot;k++) before+=!!d->sh.program_tray[k].window;
    return (struct desk_box){b.x+SH_TRAY_MARGIN+(int)before*(SH_TRAY_ICON_SIZE+SH_TRAY_GAP),
        b.y+(b.h-SH_TRAY_ICON_SIZE)/2,SH_TRAY_ICON_SIZE,SH_TRAY_ICON_SIZE};
}
static int program_tray_find(const struct desktop *d,uint32_t window,uint32_t id)
{
    for (unsigned k=0;k<SH_PROGRAM_TRAY;k++)
        if (d->sh.program_tray[k].window==window && d->sh.program_tray[k].id==id) return (int)k;
    return -1;
}
static void program_tray_event(struct desktop *d,unsigned slot,uint32_t event)
{
    const struct sh_program_tray *t=&d->sh.program_tray[slot];
    if (!t->window || !t->callback) return;
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window_id==t->window && d->clients[i].window) {
        struct ciuki_message m;
        desk_v3_message(&m,DESK_V3_TRAY_EVENT,20,0,d->clients[i].v3_id,d->clients[i].v3_generation);
        desk_put32(m.data+16,t->id); desk_put32(m.data+20,t->callback); desk_put32(m.data+24,event);
        desk_put32(m.data+28,(uint32_t)d->mouse_x); desk_put32(m.data+32,(uint32_t)d->mouse_y);
        desk_queue(d,i,&m); break;
    }
}
/* fx-notify: Win32 balloons (Shell_NotifyIcon NIF_INFO) are notifications
 * of the service drawn in the N1 style. Windows shows one balloon at a time
 * and queues the rest (NOTIFYICONDATA remarks), so program_balloons keeps
 * that queue and feeds the service one balloon at a time; NIN_BALLOONSHOW,
 * NIN_BALLOONUSERCLICK, NIN_BALLOONTIMEOUT and NIN_BALLOONHIDE follow the
 * service's events (shell_notify.h nv_dispatch). */
static void program_balloon_cancel(struct desktop *d,uint32_t window,uint32_t id,int all)
{
    unsigned n=0;
    for (unsigned k=0;k<d->sh.program_balloon_count;k++) {
        struct sh_program_balloon *b=&d->sh.program_balloons[k];
        if (b->window!=window || (!all && b->id!=id)) d->sh.program_balloons[n++]=*b;
    }
    d->sh.program_balloon_count=n;
    if (d->sh.balloon_window==window && (all || d->sh.balloon_id==id)) {
        nv_close_owner(d,NC_SRC_WIN32,window,d->sh.balloon_id,all);   /* NIN_BALLOONHIDE */
        d->sh.balloon_window=0;
        damage(d,notification_icon_box(d));
    }
}
void desk_shell_program_remove(struct desktop *d,uint32_t window)
{
    int previous=tray_box(d).w, changed=0;
    for (unsigned k=0;k<SH_PROGRAM_TRAY;k++) if (d->sh.program_tray[k].window==window) {
        memset(&d->sh.program_tray[k],0,sizeof(d->sh.program_tray[k])); changed=1;
    }
    program_balloon_cancel(d,window,0,1);
    if (d->shell) nc_forget_owner(&d->sh.notify,NC_SRC_NATIVE,window,d->now_ns);   /* fx-notify: the sender is gone */
    if (changed && d->shell) { tooltip_hide(d); desk_shell_tray_damage(d,previous); }
}
int desk_shell_program_icon(struct desktop *d,int owner,const struct desk_packet *p,const struct ciuki_surface_info *info,int fd)
{
    uint32_t window=d->clients[owner].window_id;
    int slot=program_tray_find(d,window,p->index), previous=tray_box(d).w;
    int result=0;
    if (!d->shell) result=-EOPNOTSUPP;
    else if (p->flags==0 && slot>=0) result=-EEXIST;
    else if (p->flags && slot<0) result=-ENOENT;
    if (!result && slot<0) {
        for (unsigned k=0;k<SH_PROGRAM_TRAY;k++) if (!d->sh.program_tray[k].window) { slot=(int)k; break; }
        if (slot<0) result=-ENOSPC;
    }
    const uint8_t *pixels=NULL;
    if (!result && fd>=0) {
        pixels=d->ops.map(fd,PROT_READ);
        if (!pixels || pixels==MAP_FAILED) { pixels=NULL; result=-ENOMEM; }
    }
    if (!result) {
        tooltip_hide(d);
        struct sh_program_tray *t=&d->sh.program_tray[slot];
        if (p->flags==2) {
            program_balloon_cancel(d,window,p->index,0); memset(t,0,sizeof(*t));
        } else {
            if (!p->flags) { memset(t,0,sizeof(*t)); t->window=window; t->id=p->index; }
            if (p->style&1u) t->callback=p->serial;
            if (p->style&4u) memcpy(t->tip,p->tooltip,sizeof(t->tip));
            if (pixels) for (unsigned y=0;y<16;y++) memcpy(t->pixels+y*16,pixels+y*info->stride,64);
        }
        desk_shell_tray_damage(d,previous);
    }
    if (pixels) d->ops.unmap((void *)pixels,info->allocation_bytes);
    return result;
}
int desk_shell_program_balloon(struct desktop *d,int owner,const struct desk_packet *p)
{
    uint32_t window=d->clients[owner].window_id;
    if (program_tray_find(d,window,p->index)<0) return -ENOENT;
    if (!p->argument[0]) { program_balloon_cancel(d,window,p->index,0); return 0; }
    if (d->sh.program_balloon_count==SH_PROGRAM_TRAY) return -ENOSPC;
    struct sh_program_balloon *b=&d->sh.program_balloons[d->sh.program_balloon_count++];
    b->window=window; b->id=p->index; b->timeout=p->serial; b->icon=p->style;
    memcpy(b->title,p->title,sizeof(b->title)); memcpy(b->text,p->argument,sizeof(b->text));
    return 0;
}
static void program_balloon_tick(struct desktop *d)
{
    if (d->sh.balloon_window || !d->sh.program_balloon_count) return;
    struct sh_program_balloon b=d->sh.program_balloons[0];
    memmove(d->sh.program_balloons,d->sh.program_balloons+1,--d->sh.program_balloon_count*sizeof(b));
    int slot=program_tray_find(d,b.window,b.id);
    if (slot<0) return;
    struct nc_spec s;
    memset(&s,0,sizeof(s));
    s.source=NC_SRC_WIN32; s.owner=b.window; s.token=b.id; s.urgency=NC_NORMAL; s.kind=SH_NOTIFY_DETAILS;
    s.timeout_ms=(int32_t)b.timeout;   /* 10..30 s, clamped by the parser as Windows does */
    s.dlg_icon=(int8_t)(b.icon==2 ? DU_DLG_ICON_WARNING : b.icon==3 ? DU_DLG_ICON_ERROR : b.icon==1 ? DU_DLG_ICON_INFO : DU_DLG_ICON_NONE);
    nc_copy(s.summary,sizeof(s.summary),b.title[0] ? b.title : b.text);
    nc_copy(s.body,sizeof(s.body),b.title[0] ? b.text : "");
    /* The program's name is its tray tooltip's first line (szTip). */
    const char *tip=d->sh.program_tray[slot].tip;
    size_t n=strcspn(tip,"\n"); if (n>=sizeof(s.app)) n=sizeof(s.app)-1;
    memcpy(s.app,tip,n); s.app[n]=0;
    /* fx-notify review: the module names the sender; system names are not its own. */
    char identity[NC_APP_MAX]="Win32 program"; /* l10n-ignore */
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window && d->clients[i].window_id==b.window) { nv_identity(d,i,identity,sizeof(identity)); break; }
    (void)nv_sanitize(&s,identity);   /* balloons carry no actions */
    d->sh.balloon_window=b.window; d->sh.balloon_id=b.id;
    uint32_t id=desk_shell_notify_post(d,&s);
    /* Muted, or kept in the history over a full-screen program: the next may go. */
    if (!id || !nc_find(&d->sh.notify,id)) d->sh.balloon_window=0;
}
