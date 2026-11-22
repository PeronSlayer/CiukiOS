/* Existing per-game controller properties, extended with VMM port bindings.
 * Storage is a copied worker request; edits never touch a running VM.
 * SPDX-License-Identifier: MIT */
#include "../desktop/catalog.h"
enum { G_GAME=2200,   /* 1500..1508 belong to the Mouse and Keyboard page (G12); both pages share refresh() */
       G_JOY,G_COM1,G_COM2,G_COM3,G_COM4,G_LPT,G_PORT,G_PATH,G_APPLY,G_BACK,G_NOTE,G_JOY_NOTE,G_REFRESH,G_DOS };
static void game_build(struct cp_app *a);
static int game_ready(struct cp_app *a)
{ return a->game_loaded && a->game_joy_ready && !a->game_busy && !a->joystick_busy && !a->joystick_save_pending && !a->game_discovering; }
static void game_note(struct cp_app *a,const char *s)
{ snprintf(a->game_note,sizeof(a->game_note),"%s",s);text(a,G_NOTE,s); }
static const struct ciuki_device_record *game_port(struct cp_app *a,const char *driver,uint32_t base)
{
    if (a->devices_ok) for (unsigned i=0;i<a->devices.count;i++) {
        const struct ciuki_device_record *d=&a->devices.devices[i];
        if (strcmp(d->driver,driver)) continue;
        for (unsigned r=0;r<d->resource_count;r++)
            if (d->resources[r].type==CIUKI_RESOURCE_IO && d->resources[r].start==base) return d;
    }
    return NULL;
}
static int game_conflict(const struct ciuki_device_record *d)
{ return d && (d->state!=CIUKI_DEVICE_READY || strstr(d->reason,"Owner:") || strstr(d->reason,"Exclusive") || strstr(d->name,"kernel log")); }
static void game_port_label(struct cp_app *a,char *out,size_t n,const char *driver,uint32_t base)
{
    const struct ciuki_device_record *d=game_port(a,driver,base);
    if (d) snprintf(out,n,"%s (%04X)%s",d->name,base,game_conflict(d) ? _(" - in use/unavailable") : "");
    else snprintf(out,n,_("%04X - missing; %s"),base,!strcmp(driver,"uart") ? _("uses null") : _("off at start"));
}
/* Build a bounded, sorted port list from the worker's copied inventory.
 * Saved missing ports remain selectable; refreshing never changes a binding. */
static unsigned game_ports_list(struct cp_app *a,int serial)
{
    uint32_t *values=serial ? a->game_com_values : a->game_lpt_values;
    struct du_item *items=serial ? a->game_com_items : a->game_lpt_items;
    char (*labels)[128]=serial ? a->game_com_labels : a->game_lpt_labels;
    unsigned n=serial ? 2 : 1; values[0]=0; if(serial) values[1]=GAME_PORTS_NULL;
    if(a->devices_ok) for(unsigned k=0;k<a->devices.count;k++) {
        const struct ciuki_device_record *d=&a->devices.devices[k];
        if(strcmp(d->driver,serial ? "uart" : "lpt")) continue;
        for(unsigned r=0;r<d->resource_count;r++) if(d->resources[r].type==CIUKI_RESOURCE_IO) {
            uint64_t base=d->resources[r].start;
            if(base>=0x100 && base<=0xfff8) {
                unsigned at=0; while(at<n && values[at]!=(uint32_t)base) at++;
                if(at==n) values[n++]=(uint32_t)base;
            }
            break; /* high ECP range is not another port */
        }
    }
    for(unsigned k=0;k<(serial ? 4u : 1u);k++) {
        uint32_t base=serial ? a->game_ports.com[k] : a->game_ports.lpt_base;
        unsigned at=0; while(at<n && values[at]!=base) at++;
        if(at==n) values[n++]=base;
    }
    for(unsigned k=1;k<n;k++) for(unsigned j=k;j && values[j]<values[j-1];j--) {
        uint32_t tmp=values[j];values[j]=values[j-1];values[j-1]=tmp;
    }
    for(unsigned k=0;k<n;k++) {
        if(!values[k]) snprintf(labels[k],128,"%s",_("None"));
        else if(serial && values[k]==GAME_PORTS_NULL) snprintf(labels[k],128,"%s",_("Null device"));
        else game_port_label(a,labels[k],128,serial ? "uart" : "lpt",values[k]);
        items[k]=(struct du_item){.text={labels[k]}};
    }
    return n;
}
static void game_discover_next(struct cp_app *a)
{
    struct ciuki_joystick_control c={.version=CIUKI_JOYSTICK_VERSION,.size=sizeof(c),
        .operation=CIUKI_JOY_NEXT,.device=a->game_discovery_cursor};
    int error=a->host.joystick ? a->host.joystick(a->host.ctx,&c) : -ENODEV;
    if(!error) a->joystick_busy=1;
    else { a->game_discovering=0;a->game_discovery_error=1;game_note(a,_("Controller discovery failed. Refresh to try again.")); }
}
static void game_notes(struct cp_app *a)
{
    char note[128];snprintf(note,sizeof(note),"%s",_("Changes apply at the next start of this game."));
    for (unsigned i=0;i<5;i++) {
        uint32_t base=i<4 ? a->game_ports.com[i] : a->game_ports.lpt_base;
        if (i<4 ? base<=1 : (a->game_ports.lpt_mode!=GAME_LPT_PRINTER && a->game_ports.lpt_mode!=GAME_LPT_RAW)) continue;
        const struct ciuki_device_record *d=game_port(a,i<4 ? "uart" : "lpt",base);
        if (game_conflict(d)) { snprintf(note,sizeof(note),"%s: %.92s",i<4 ? _("COM conflict") : _("LPT conflict"),d->reason);break; }
        if (!d) snprintf(note,sizeof(note),_("Selected port is missing. COM falls back to null; LPT is off at start."));
        for (unsigned j=0;i<4 && j<i;j++) if (base==a->game_ports.com[j])
            snprintf(note,sizeof(note),_("Conflict: two guest COM slots select the same physical port."));
    }
    game_note(a,note);
}
static void game_load(struct cp_app *a)
{
    a->game_loaded=a->game_joy_ready=0;a->game_joy_dirty=a->game_save=0;
    a->game_controller_count=0; a->game_discovering=1; a->game_discovery_error=0; a->game_discovery_cursor=0;
    int e=a->host.game_begin ? a->host.game_begin(a->host.ctx,a->joystick_game,NULL) : -ENOSYS;
    a->game_busy=!e;
    game_note(a,e ? _("Game properties could not be loaded. Refresh to try again.") : _("Loading game properties..."));
    struct ciuki_joystick_control c={.version=1,.size=sizeof(c),.operation=CIUKI_JOY_GET_GAME,.axis=a->joystick_game};
    e=a->host.joystick ? a->host.joystick(a->host.ctx,&c) : -ENODEV;
    a->joystick_busy=!e;
    if (e) { a->game_discovering=0; game_note(a,_("Joystick properties unavailable. Refresh to try again.")); }
}
void cp_game_open(struct cp_app *a,unsigned game)
{
    if (!game || game>DESK_GAME_COUNT || a->joystick_busy || a->game_busy || a->joystick_save_pending) return;
    startup_finish(a);   /* fx-animfluid round 4: the sheet reads the settings and the inventory */
    a->page=CP_JOYSTICK;a->status[0]=0;a->joystick_game=game;a->game_open=1;game_load(a);build(a);
}
static void game_poll(struct cp_app *a)
{
    if (a->building || !a->game_busy || !a->host.game_poll) return;
    static struct cp_game_result r;
    if (a->host.game_poll(a->host.ctx,&r)<=0) return;
    a->game_busy=0;
    if (r.game!=a->joystick_game) return;
    /* fx-settings-save: a DOS title's port settings are machine settings
     * (C:\SYSTEM\SETTINGS, read by the kernel at the title's start, like a
     * PIF beside the program on Windows 98): Windows answer for a user. */
    if (r.error==-EACCES || r.error==-EPERM) { a->game_save=0;game_note(a,_("You must be an administrator to change this setting.")); }
    else if (r.error) { a->game_save=0;game_note(a,_("Port settings could not be saved or read. Refresh or try Apply again.")); }
    else {
        a->game_ports=a->game_ports_original=r.ports;a->game_loaded=1;
        if (!r.saved) {
            a->devices=r.devices; a->devices_ok=r.devices_ok && cp_snapshot_valid(&r.devices);
            if (r.rejected) game_note(a,_("Corrupt port settings rejected. Using previous settings or defaults."));
            else game_notes(a);
        }
        else if (a->game_joy_dirty) {
            const struct ciuki_joystick_control *j=&a->game_joystick;
            struct ciuki_joystick_control c={.version=1,.size=sizeof(c),.operation=CIUKI_JOY_SAVE_GAME,.axis=a->joystick_game,
                .device=j->device,.generation=j->generation,.second_device=j->second_device,
                .second_generation=j->second_generation,.mode=j->mode,.session=j->session};
            int e=a->host.joystick_save_game ? a->host.joystick_save_game(a->host.ctx,a->joystick_game,&c) : -ENODEV;
            if (!e) a->joystick_busy=1;
            else { a->game_save=0;game_note(a,_("Ports saved; joystick change was refused. Reconnect and try Apply again.")); }
        } else { a->game_save=0;game_note(a,_("Game properties saved. Changes apply at the next start.")); }
    }
    if (a->game_open && a->page==CP_JOYSTICK) build(a);
}
static int game_joystick_result(struct cp_app *a,const struct ciuki_joystick_control *c,int error)
{
    if (!a->game_open) return 0;
    if (c->operation==CIUKI_JOY_GET_GAME) {
        if (!error) {
            a->game_joystick=(struct ciuki_joystick_control){.version=1,.size=sizeof(*c),.device=c->device,.generation=c->generation,
                .second_device=c->second_device,.second_generation=c->second_generation,.mode=c->mode,.session=c->session,.attached=c->attached};
            a->game_joystick_original=a->game_joystick; a->game_joy_ready=1;
            game_discover_next(a);
        } else { a->game_discovering=0; game_note(a,_("Joystick properties unavailable. Refresh to try again.")); }
    } else if (c->operation==CIUKI_JOY_NEXT && a->game_discovering) {
        if(!error && c->device>a->game_discovery_cursor && c->device<=CIUKI_JOYSTICK_LAST &&
           a->game_controller_count<CIUKI_JOYSTICK_LAST) {
            a->game_controllers[a->game_controller_count++]=*c;
            a->game_discovery_cursor=c->device; game_discover_next(a);
        } else {
            a->game_discovering=0; a->game_discovery_error=error!=-ENODEV;
            if(a->game_discovery_error) game_note(a,_("Controller discovery failed. Refresh to try again."));
        }
    } else if (c->operation==CIUKI_JOY_SAVE_GAME) {
        if (error) { a->game_save=0;game_note(a,_("Ports saved; joystick change failed. Try Apply again.")); }
        else { a->joystick_save_pending=1;game_note(a,_("Saving the joystick choice...")); }
    } else if (c->operation==CIUKI_JOY_SAVE_STATUS) {
        if (c->minimum) { a->joystick_save_pending=0;a->game_save=0;game_note(a,_("Ports saved; joystick storage failed. Try Apply again.")); }
        else if (!c->buttons) { a->joystick_save_pending=0;a->game_save=0;a->game_joy_dirty=0;a->game_joystick_original=a->game_joystick;
            game_note(a,_("Game properties saved. Changes apply at the next start.")); }
    } else return 0;
    if (a->page==CP_JOYSTICK) build(a);
    return 1;
}
static int game_joy_same(const struct ciuki_joystick_control *a,const struct ciuki_joystick_control *b)
{
    if(a->attached!=b->attached) return 0;
    if(a->attached<2) return 1;
    return a->device==b->device && a->generation==b->generation && a->second_device==b->second_device &&
        a->second_generation==b->second_generation && a->mode==b->mode && a->session==b->session;
}
static int game_read_path(struct cp_app *a)
{
    struct du_widget *w=du_get(a->ui,G_PATH);if (!w) return 1;
    if (strlen(w->text)>=sizeof(a->game_ports.path)) { game_note(a,_("The output path is too long."));return 0; }
    memset(a->game_ports.path,0,sizeof(a->game_ports.path));strcpy(a->game_ports.path,w->text);return 1;
}
static int game_event(struct cp_app *a,const struct du_event *e)
{
    if (!a->game_open || a->page!=CP_JOYSTICK || e->id<G_GAME || e->id>G_DOS) return 0;
    if (e->type==DU_EV_SELECT && (e->id==G_GAME || e->id==G_LPT)) {
        if (!game_ready(a) || !game_read_path(a)) { build(a); return 1; }
        if (e->id==G_GAME) {
            if (e->index>=0 && e->index<(int)DESK_GAME_COUNT && (unsigned)e->index+1!=a->joystick_game) cp_game_open(a,(unsigned)e->index+1);
            if (a->joystick_game!=(unsigned)e->index+1) build(a);   /* refused while busy: show the open game again */
            return 1;
        }
        if (e->index<0 || e->index>3) return 1;
        a->game_ports.lpt_mode=(unsigned)e->index;
        if (a->game_ports.lpt_mode==GAME_LPT_FILE && !a->game_ports.path[0])
            snprintf(a->game_ports.path,sizeof(a->game_ports.path),"/Documents/print-game-%u.prn",a->joystick_game);
        game_notes(a); build(a); return 1;
    }
    if(e->type==DU_EV_SELECT && (e->id==G_JOY || (e->id>=G_COM1 && e->id<=G_COM4) || e->id==G_PORT)) {
        struct du_widget *w=du_get(a->ui,e->id);
        if(!game_ready(a) || !w || w->disabled || e->index<0 || (unsigned)e->index>=w->count || !game_read_path(a)) return 1;
        if(e->id==G_JOY) {
            a->game_joystick=a->game_joy_values[e->index];
            a->game_joy_dirty=!game_joy_same(&a->game_joystick,&a->game_joystick_original);
        } else if(e->id==G_PORT) a->game_ports.lpt_base=a->game_lpt_values[e->index];
        else a->game_ports.com[e->id-G_COM1]=a->game_com_values[e->index];
        game_notes(a);build(a);return 1;
    }
    if (e->type!=DU_EV_ACTIVATE) return 1;
    if (e->id==G_REFRESH && !a->game_busy && !a->joystick_busy && !a->joystick_save_pending) { game_load(a);build(a);return 1; }
    if (e->id==G_BACK && !a->game_busy && !a->joystick_busy && !a->joystick_save_pending) { a->game_open=0;build(a);return 1; }
    if (!game_ready(a) || !game_read_path(a)) return 1;
    if (e->id==G_BACK) { a->game_open=0;build(a);return 1; }
    if (e->id==G_DOS) {
        if (a->joystick_dos.device) { a->game_joystick=a->joystick_dos;a->game_joystick.attached=2;a->game_joy_dirty=1; }
        else game_note(a,_("Choose DOS stick A/B in Game controllers first."));
    } else if (e->id==G_APPLY) {
        if (!game_ports_valid(&a->game_ports)) { game_note(a,_("Choose a port or a file under /Documents without dot or parent components."));return 1; }
        int error=a->host.game_begin ? a->host.game_begin(a->host.ctx,a->joystick_game,&a->game_ports) : -ENOSYS;
        if (!error) { a->game_busy=1;a->game_save=1;game_note(a,_("Saving game properties...")); }
        else game_note(a,_("Saving could not start. Try Apply again."));
    }
    build(a);return 1;
}
static void game_sync(struct cp_app *a)
{
    if(!a->game_open || a->page!=CP_JOYSTICK) return;
    struct du_widget *path=du_get(a->ui,G_PATH), *apply=du_get(a->ui,G_APPLY);
    int dirty=a->game_joy_dirty || memcmp(&a->game_ports,&a->game_ports_original,sizeof(a->game_ports)) ||
        (path && !path->disabled && strcmp(path->text,a->game_ports_original.path));
    if(apply) { int disabled=!game_ready(a) || !a->host.game_begin || !dirty;
        if(apply->disabled!=disabled) { apply->disabled=disabled; du_invalidate_widget(a->ui,apply->id); } }
}
static void game_build(struct cp_app *a)
{
    a->tab_items[0].text[0]=_("Game properties");
    char label[128];
    /* fx-cpfunc (design language: a choice from a fixed set is a drop-down list): the game and the
     * LPT1 mode were push buttons reading "Game: <title>" / "LPT1: <mode>" that cycled on each click. */
    static struct du_item game_items[DESK_GAME_COUNT], lpt_items[4];
    for (unsigned k=0;k<DESK_GAME_COUNT;k++) game_items[k]=(struct du_item){.text={desk_games[k].title}};
    add(a,DU_LABEL,2216,24,48,56,18,_("&Game:"));
    struct du_widget *w=add(a,DU_COMBO,G_GAME,84,44,290,24,""); du_combo_set(w,game_items,DESK_GAME_COUNT,(unsigned)(a->joystick_game-1));
    add(a,DU_BUTTON,G_BACK,382,44,150,24,_("Game controllers"));
    const struct ciuki_joystick_control *j=&a->game_joystick;
    unsigned joy_selected=0, joy_count=2;
    a->game_joy_values[0]=(struct ciuki_joystick_control){.version=1,.size=sizeof(*j)};
    a->game_joy_values[1]=(struct ciuki_joystick_control){.version=1,.size=sizeof(*j),.attached=1,.device=CIUKI_JOY_DISABLED};
    snprintf(a->game_joy_labels[0],96,"%s",_("DOS default"));
    snprintf(a->game_joy_labels[1],96,"%s",_("None"));
    for(unsigned k=0;k<a->game_controller_count;k++,joy_count++) {
        const struct ciuki_joystick_control *c=&a->game_controllers[k];
        a->game_joy_values[joy_count]=(struct ciuki_joystick_control){.version=1,.size=sizeof(*j),
            .device=c->device,.generation=c->generation,.mode=c->mode,.session=c->session,.attached=2};
        snprintf(a->game_joy_labels[joy_count],96,c->device>=CIUKI_GAMEPORT_FIRST ? _("Analog controller %u") : _("USB controller %u"),c->device);
    }
    /* Keep saved missing identities and a staged DOS A/B pair as explicit
     * entries, so a different choice can be undone without rereading storage. */
    const struct ciuki_joystick_control *extra[]={&a->game_joystick_original,j};
    for(unsigned k=0;k<2;k++) {
        unsigned at=0;while(at<joy_count && !game_joy_same(extra[k],&a->game_joy_values[at])) at++;
        if(at==joy_count && extra[k]->attached>=2) {
            a->game_joy_values[joy_count]=*extra[k];
            snprintf(a->game_joy_labels[joy_count++],96,"%s",extra[k]->attached==3 || !extra[k]->device ?
                _("Saved controller missing") : _("DOS selection (sticks A/B)"));
        }
    }
    for(unsigned k=0;k<joy_count;k++) {
        a->game_joy_items[k]=(struct du_item){.text={a->game_joy_labels[k]}};
        if(game_joy_same(j,&a->game_joy_values[k])) joy_selected=k;
    }
    add(a,DU_LABEL,2218,24,84,90,18,_("&Joystick:"));
    w=add(a,DU_COMBO,G_JOY,120,80,254,24,""); du_combo_set(w,a->game_joy_items,joy_count,joy_selected);
    add(a,DU_BUTTON,G_DOS,382,80,150,24,_("Use DOS selection"));
    add(a,DU_LABEL,G_JOY_NOTE,24,108,508,20,a->game_discovering ? _("Discovering connected controllers...") :
        a->game_discovery_error ? _("Controller discovery failed. Refresh to try again.") :
        j->attached==3 ? _("Saved controller missing; first available joystick (or none) at start.") : _("Choose the DOS default, no joystick, or a connected controller."));
    a->game_com_count=game_ports_list(a,1); a->game_lpt_count=game_ports_list(a,0);
    for (unsigned i=0;i<4;i++) {
        snprintf(label,sizeof(label),"COM%u:",i+1);
        add(a,DU_LABEL,2219+(int)i,24,138+(int)i*28,90,18,label);
        unsigned selected=0; for(unsigned k=0;k<a->game_com_count;k++) if(a->game_com_values[k]==a->game_ports.com[i]) selected=k;
        w=add(a,DU_COMBO,G_COM1+(int)i,120,134+(int)i*28,412,24,""); du_combo_set(w,a->game_com_items,a->game_com_count,selected);
    }
    const char *const modes[]={_("None"),_("Print spooler"),_("Direct to the parallel port"),_("Print to file")};
    for (unsigned k=0;k<4;k++) lpt_items[k]=(struct du_item){.text={modes[k]}};
    add(a,DU_LABEL,2217,24,254,48,18,_("&LPT1:"));
    w=add(a,DU_COMBO,G_LPT,76,250,456,24,""); du_combo_set(w,lpt_items,4,a->game_ports.lpt_mode<=3 ? a->game_ports.lpt_mode : 0);
    unsigned port_selected=0; for(unsigned k=0;k<a->game_lpt_count;k++) if(a->game_lpt_values[k]==a->game_ports.lpt_base) port_selected=k;
    int file=a->game_ports.lpt_mode==GAME_LPT_FILE;
    add(a,DU_LABEL,2223,24,284,90,18,file ? _("&Output file:") : _("&Port:"));
    w=add(a,DU_COMBO,G_PORT,120,280,412,24,""); du_combo_set(w,a->game_lpt_items,a->game_lpt_count,port_selected);
    w->disabled=a->game_ports.lpt_mode!=GAME_LPT_RAW;w->hidden=file;
    w=add(a,DU_EDIT,G_PATH,120,280,412,24,a->game_ports.path);w->disabled=!file;w->hidden=!file;
    add(a,DU_LABEL,G_NOTE,24,310,508,38,a->game_note);
    add(a,DU_BUTTON,G_APPLY,352,CP_HEIGHT-34,90,24,_("Apply"))->anchors=DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM;
    add(a,DU_BUTTON,G_REFRESH,248,CP_HEIGHT-34,96,24,_("Refresh"))->anchors=DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM;
    if (!game_ready(a)) for (unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *w=&a->ui->widgets[i];
        if (w->id>=G_GAME && w->id<=G_DOS) w->disabled=1;
    }
    du_get(a->ui,G_BACK)->disabled=a->game_busy || a->joystick_busy || a->joystick_save_pending;
    du_get(a->ui,G_REFRESH)->disabled=a->game_busy || a->joystick_busy || a->joystick_save_pending;
}
