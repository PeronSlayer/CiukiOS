/* Production per-game panel, copied async requests, durable ports and raster.
 * SPDX-License-Identifier: MIT */
#include "control.h"
#include "../../../apps/dosbox/port_settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static struct cp_game_result pending;
static int io_pending,io_hold,io_error,joy_pending,joy_writes,joy_storage_pending,joy_error;
static struct ciuki_joystick_control joy_request,saved_joy[4];
static struct ciuki_devices_info inventory;
static int devices(void *ctx,struct ciuki_devices_info *out) { (void)ctx;*out=inventory;return 0; }
static int begin(void *ctx,unsigned game,const struct game_ports_settings *p)
{
    (void)ctx;assert(!io_pending);pending=(struct cp_game_result){.game=game,.saved=p!=NULL};
    if (p) pending.ports=*p; else { pending.devices=inventory;pending.devices_ok=1; } io_pending=1;return 0;
}
static int poll_io(void *ctx,struct cp_game_result *r)
{
    (void)ctx;if (!io_pending || io_hold) return 0;io_pending=0;
    pending.error=io_error ? -EIO : pending.saved ? dosbox_ports_save(pending.game,&pending.ports) :
        dosbox_ports_load(pending.game,&pending.ports,&pending.rejected);*r=pending;return 1;
}
static int joystick(void *ctx,const struct ciuki_joystick_control *c)
{ (void)ctx;assert(!joy_pending);joy_pending=1;joy_request=*c;return 0; }
static int save_joystick(void *ctx,unsigned game,const struct ciuki_joystick_control *c)
{
    assert(game && game<=3 && c->axis==game && c->operation==6 && !c->attached && !c->buttons);
    saved_joy[game]=*c;joy_writes++;return joystick(ctx,c);
}
static void deliver(void)
{
    assert(joy_pending);joy_pending=0;struct ciuki_joystick_control c=joy_request;
    if (c.operation==CIUKI_JOY_GET_GAME) {
        unsigned game=c.axis;struct ciuki_joystick_control s=saved_joy[game];c=s;c.version=1;c.size=sizeof(c);c.operation=8;c.axis=game;
    } else if (c.operation==CIUKI_JOY_NEXT || c.operation==CIUKI_JOY_QUERY) {
        if (c.device>1) { cp_joystick_result(&app,&c,-ENODEV);return; }
        c.device=257;c.generation=12;c.axes=15;c.attached=1;c.session=44;
    } else if (c.operation==CIUKI_JOY_SAVE_GAME) joy_storage_pending=1;
    else if (c.operation==CIUKI_JOY_SAVE_STATUS) c.buttons=(unsigned)joy_storage_pending;
    cp_joystick_result(&app,&c,joy_error);
}
static void click(int id)
{
    struct du_widget *w=du_get(&ui,id);if(!w || w->disabled) fprintf(stderr,"Disabled game control %d: busy %d/%d discovery %d dirty %d\n",id,app.game_busy,app.joystick_busy,app.game_discovering,app.game_joy_dirty);assert(w && !w->disabled);
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=w->box.x+w->box.w/2,.value2=w->box.y+w->box.h/2};du_input(&ui,&e);
    e.type=CIUKI_INPUT_BUTTON;e.code=CIUKI_BUTTON_LEFT;e.value=1;du_input(&ui,&e);e.value=0;du_input(&ui,&e);
}
/* fx-cpfunc: the game and the LPT1 mode are drop-down lists; a choice posts DU_EV_SELECT. */
static void pick(int id,int index)
{ struct du_event e={.type=DU_EV_SELECT,.id=id,.index=index}; ui.event(&ui,&e,ui.user); }
static void frame(const char *dir,const char *name)
{
    du_render(&ui);char path[512];snprintf(path,sizeof(path),"%s/%s.xrgb",dir,name);
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(pixels,4,CP_WIDTH*CP_HEIGHT,f)==CP_WIDTH*CP_HEIGHT);assert(!fclose(f));
    for (unsigned i=0;i<ui.count;i++) for (unsigned j=i+1;j<ui.count;j++) assert(ui.widgets[i].id!=ui.widgets[j].id);
}
static void open_game(unsigned game)
{ if (joy_pending) deliver();cp_game_open(&app,game);assert(app.game_busy && joy_pending);deliver();while(joy_pending) deliver();cp_tick(&app);assert(app.game_loaded && app.game_joy_ready && !app.game_busy); }
static void port(unsigned i,const char *name,const char *driver,uint32_t base,const char *why)
{
    struct ciuki_device_record *d=&inventory.devices[i];*d=(struct ciuki_device_record){.id=i+1,.class_id=CIUKI_DEVICE_PORT,.state=CIUKI_DEVICE_READY,.resource_count=1};
    snprintf(d->name,sizeof(d->name),"%s",name);snprintf(d->driver,sizeof(d->driver),"%s",driver);snprintf(d->reason,sizeof(d->reason),"%s",why);
    d->resources[0]=(struct ciuki_device_resource){.type=CIUKI_RESOURCE_IO,.start=base,.end=base+3};
}
static int startup_setting, startup_failure, startup_empty, startup_invalid;
static int startup_items(void *ctx,struct desk_startup_entry *out,unsigned cap)
{
    (void)ctx; assert(cap>=2);
    if (startup_empty) return startup_empty<0 ? -EIO : 0;
    memset(out,0,2*sizeof(*out));
    strcpy(out[0].name,"Tray tool"); out[0].source=4; out[0].enabled=startup_setting;
    strcpy(out[1].name,"Player"); out[1].source=6; out[1].enabled=1; out[1].error=startup_invalid ? -EINVAL : 0;
    return 2;
}
static int startup_save(void *ctx,const struct desk_startup_entry *entry,int enabled)
{
    (void)ctx; assert(entry->source==4);
    if (startup_failure) return -EIO;
    startup_setting=enabled; return 0;
}
static void startup_panel(const char *frames)
{
    app.host.startup_list=startup_items; app.host.startup_enable=startup_save;
    app.system_tab=6; startup_setting=1;   /* G30 put Performance and Hardware Profiles before Startup */ cp_open(&app,CP_SYSTEM);
    assert(app.system_tab==6 && app.startup_count==2);
    assert(du_get(&ui,CP_STARTUP_LIST)->count==2 && du_get(&ui,CP_STARTUP_ENABLED)->value);
    frame(frames,"startup-enabled");
    click(CP_STARTUP_ENABLED); assert(!startup_setting && !app.startup[0].enabled);
    cp_open(&app,CP_HOME); cp_open(&app,CP_SYSTEM); /* fx-cpia3: from Home the applet opens on General */
    assert(app.system_tab==0); app.system_tab=6; cp_open(&app,CP_SYSTEM); /* select the Startup tab */
    assert(!du_get(&ui,CP_STARTUP_ENABLED)->value);
    du_render(&ui); du_post(&ui,DU_EV_SELECT,CP_STARTUP_LIST,1);
    assert(du_get(&ui,CP_STARTUP_ENABLED)->value && app.startup_selected==1);
    du_post(&ui,DU_EV_SELECT,CP_STARTUP_LIST,0);
    assert(!du_get(&ui,CP_STARTUP_ENABLED)->value && app.startup_selected==0);
    startup_failure=1; click(CP_STARTUP_ENABLED);
    assert(!startup_setting && !du_get(&ui,CP_STARTUP_ENABLED)->value);
    assert(strstr(du_get(&ui,CP_STARTUP_NOTE)->text,"could not"));
    startup_failure=0; click(CP_STARTUP_ENABLED); assert(startup_setting);
    startup_invalid=1; click(CP_STARTUP_REFRESH); assert(!strcmp(app.startup_items[1].text[2],"Invalid"));
    startup_empty=1; click(CP_STARTUP_REFRESH); assert(!app.startup_count && du_get(&ui,CP_STARTUP_ENABLED)->disabled);
    startup_empty=-1; click(CP_STARTUP_REFRESH); assert(app.startup_count==-EIO && du_get(&ui,CP_STARTUP_ENABLED)->disabled);
    frame(frames,"startup-unavailable");
    puts("PASS G21 System Startup: enable, disable, reopen, failed save, empty, unavailable");
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc==2);assert(!mkdir(DOSBOX_SETTINGS_DIR,0700));
    struct game_ports_settings schema,decoded;game_ports_defaults(&schema);schema.sequence=1;
    char encoded[GAME_PORTS_TEXT_MAX];size_t bytes=game_ports_encode(&schema,encoded);
    assert(game_ports_decode(encoded,bytes,&decoded) && !memcmp(&schema,&decoded,sizeof(schema)));
    assert(!game_ports_decode(encoded,bytes-1,&decoded) && !game_ports_decode(encoded,bytes+1,&decoded));
    encoded[40]^=1;assert(!game_ports_decode(encoded,bytes,&decoded));
    schema.version=2;bytes=game_ports_encode(&schema,encoded);assert(!game_ports_decode(encoded,bytes,&decoded));
    inventory=(struct ciuki_devices_info){.version=CIUKI_DEVICES_VERSION,.size=sizeof(inventory),.count=3};
    port(0,"COM1","uart",0x3f8,"Available");port(1,"COM2","uart",0x2f8,"Owner: Native application id=17 lease=9");port(2,"LPT1","lpt",0x378,"Available");
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;
    app.host=(struct cp_host){.game_begin=begin,.game_poll=poll_io,.joystick=joystick,.joystick_save_game=save_joystick,.devices=devices};
    assert(!cp_attach(&app,&ui,CP_HOME));io_hold=1;cp_game_open(&app,1);deliver();frame(argv[1],"game-loading");
    assert(du_get(&ui,2209)->disabled);while(joy_pending) deliver();io_hold=0;cp_tick(&app);frame(argv[1],"game-defaults");
    assert(app.game_ports.com[0]==1 && !app.game_ports.lpt_mode && !joy_writes);
    pick(2202,2);assert(app.game_ports.com[0]==0x2f8 && strstr(app.game_note,"Native application"));frame(argv[1],"game-conflict");
    pick(2202,3);assert(app.game_ports.com[0]==0x3f8);pick(2203,2);assert(app.game_ports.com[1]==0x2f8);pick(2203,3);assert(app.game_ports.com[1]==0x3f8 && strstr(app.game_note,"two guest"));
    pick(2203,0);assert(!app.game_ports.com[1]);
    assert(!app.game_joy_dirty && app.game_controller_count==1 && du_get(&ui,2201)->kind==DU_COMBO);
    assert(du_get(&ui,2202)->kind==DU_COMBO && du_get(&ui,2202)->count==4);
    pick(2201,1);assert(app.game_joystick.device==CIUKI_JOY_DISABLED);pick(2201,2);assert(app.game_joystick.device==257 && !joy_pending);
    assert(du_get(&ui,2200)->kind==DU_COMBO && du_get(&ui,2200)->count==DESK_GAME_COUNT && du_get(&ui,2206)->kind==DU_COMBO && du_get(&ui,2206)->count==4);
    pick(2206,1);assert(app.game_ports.lpt_mode==1);
    assert(du_get(&ui,2206)->value==1 && du_get(&ui,2207)->disabled);
    pick(2206,2);assert(app.game_ports.lpt_mode==2 && !du_get(&ui,2207)->disabled);frame(argv[1],"game-raw");
    pick(2206,3);assert(app.game_ports.lpt_mode==3 && !du_get(&ui,2208)->disabled);du_set_text(du_get(&ui,2208),"/Documents/output.prn");frame(argv[1],"game-file");
    click(2209);assert(io_pending && app.game_busy && !joy_writes);
    assert(!cp_close(&app) && !app.quit);cp_open(&app,CP_HOME);assert(app.page==CP_JOYSTICK);cp_tick(&app);assert(joy_writes==1 && joy_pending);deliver();
    cp_tick(&app);assert(joy_pending);deliver();assert(app.joystick_save_pending);joy_storage_pending=0;cp_tick(&app);deliver();
    assert(!app.joystick_save_pending && strstr(app.game_note,"next start"));frame(argv[1],"game-saved");
    struct game_ports_settings stored;int rejected;assert(!dosbox_ports_load(1,&stored,&rejected) && stored.com[0]==0x3f8 && stored.com[1]==0 && stored.lpt_mode==3 && !strcmp(stored.path,"/Documents/output.prn"));
    /* Reopen reads stored values, absent devices stay visibly bound to their identity. */
    inventory.count=0;saved_joy[1].attached=3;open_game(1);
    assert(app.game_joystick.attached==3 && strstr(du_get(&ui,2202)->items[du_get(&ui,2202)->value].text[0],"missing"));frame(argv[1],"game-missing");
    assert(du_get(&ui,2209)->disabled);pick(2204,0);click(2209);cp_tick(&app);assert(joy_writes==1); /* never persist the fallback as a new joystick choice */
    open_game(2);assert(app.game_ports.com[0]==1 && !app.game_ports.lpt_mode && !app.game_joystick.attached);frame(argv[1],"game-second");
    pick(2202,0);click(2210);assert(!app.game_open);open_game(2);assert(app.game_ports.com[0]==1); /* staged edit discarded */
    pick(2202,0);io_error=1;click(2209);cp_tick(&app);assert(!app.game_busy && strstr(app.game_note,"could not"));frame(argv[1],"game-save-error");io_error=0;
    click(2210);startup_panel(argv[1]);cp_detach(&app);
    /* Byte-level persistence rejects checksum/version/oversize/path corruption. */
    stored.lpt_mode=3;strcpy(stored.path,"/Documents/../system/BOOT.CFG");assert(dosbox_ports_save(2,&stored)==-EINVAL);
    game_ports_defaults(&stored);assert(!dosbox_ports_save(3,&stored));stored.com[0]=0;assert(!dosbox_ports_save(3,&stored));
    char path[160];assert(!dosbox_ports_path(3,0,path));FILE *f=fopen(path,"wb");assert(f);assert(fwrite("torn",1,4,f)==4);assert(!fclose(f));
    assert(!dosbox_ports_load(3,&stored,&rejected) && rejected && stored.sequence==1 && stored.com[0]==1);
    puts("PASS game properties: async loading, per-game joystick/COM/LPT controls, owner/duplicate conflicts, staged edits, durable round trip, missing identity preserved, next-start notice, save failure and nine golden frames");
}
