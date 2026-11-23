/* Real toolkit for Dial-Up, MPR bindings/passwords and Multimedia Advanced.
 * SPDX-License-Identifier: MIT */
#include "control.h"
#include "acc_test.h"
#include <errno.h>
static struct cp_app app;static struct du_ui ui;static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char profile[512];static struct cp_dun_view dv;static struct cp_np_result nv;static struct cp_mm_view mv;
static int admin=1;
static int administrator(void *ctx) {(void)ctx;return admin;}
static int dp,np,mp;static unsigned np_sets,np_passwords,configured,installed;
static struct ciuki_dialup live={.version=1,.size=sizeof(live),.generation=12};
static struct ciuki_dialup tunnel={.version=1,.size=sizeof(tunnel),.generation=30,.flags=CIUKI_DUN_VPN};static unsigned tunnel_connects;
static int dialup(unsigned op,struct ciuki_dialup *r)
{
    if(r->flags&CIUKI_DUN_VPN) {   /* fx-net-scope: Microsoft VPN Adapter slot */
        if(op==CIUKI_DUN_CONNECT) {assert(!strcmp(r->password,"vpnpass") && !strcmp(r->phone,"vpn.example.test") && !strcmp(r->user,"alice") && r->generation==30);tunnel_connects++;tunnel.state=3;}
        else if(op==CIUKI_DUN_DISCONNECT)tunnel.state=0;
        *r=tunnel;return 0;
    }
    if(op==CIUKI_DUN_CONNECT) {assert(!strcmp(r->password,"secret") && (r->flags&CIUKI_DUN_COMPRESS));live.state=1;}   /* fx-gap61 NW-11: software compression reaches the kernel call */else if(op==CIUKI_DUN_DISCONNECT)live.state=0;else assert(op==CIUKI_DUN_GET);*r=live;return 0;
}
static int dun_begin_io(void *ctx,const struct cp_dun_request *in)
{(void)ctx;struct cp_dun_request q=*in;assert(!dp);cp_dun_run(profile,&q,&dv,dialup);assert(!q.entry.connection.password[0]);dp=1;return 0;}
static int dun_result(void *ctx,struct cp_dun_view *v) {(void)ctx;if(!dp)return 0;*v=dv;dp=0;return 1;}
static int np_begin_io(void *ctx,const struct ciuki_network_admin2 *x)
{
    const struct ciuki_network_admin *q=&x->head;
    (void)ctx;assert(!np && q->version==CIUKI_NETWORK_ADMIN_VERSION2 && q->size==sizeof(*x));nv=(struct cp_np_result){.record=*x};nv.record.head.generation=2;
    if(q->operation==CIUKI_NETWORK_ADMIN_GET) {nv.record.head.installed=3;nv.record.head.bindings=3;nv.record.sharing_bindings=3;nv.record.primary_logon=CIUKI_NETWORK_LOGON_CLIENT;nv.record.node_type=4;}
    else if(q->operation==CIUKI_NETWORK_ADMIN_SET) {
        /* fx-bc-nw6: the Configuration page's bindings, logon and options. */
        assert(q->installed==3 && q->bindings==1 && x->sharing_bindings==1 && x->primary_logon==CIUKI_NETWORK_LOGON_WINDOWS);
        assert(x->logon_flags==(CIUKI_NETWORK_LOGON_DOMAIN|CIUKI_NETWORK_LOGON_RESTORE) && !strcmp(x->logon_domain,"OFFICE"));
        if(np_sets)assert(q->wins_mode==1 && q->wins[0]==0x2c0200c0 && !strcmp(q->scope,"EXAMPLE"));np_sets++;
    }
    else {assert(q->operation==CIUKI_NETWORK_ADMIN_PASSWORD && !strcmp(q->server,"SERVER") && !strcmp(q->user,"User") && !strcmp(q->old_password,"old") && !strcmp(q->password,"new"));np_passwords++;}
    memset(nv.record.head.old_password,0,sizeof(nv.record.head.old_password));memset(nv.record.head.password,0,sizeof(nv.record.head.password));np=1;return 0;
}
static void select_item(int id,int index) {struct du_event e={.type=DU_EV_SELECT,.id=id,.index=index};ui.event(&ui,&e,ui.user);}
static int np_result(void *ctx,struct cp_np_result *r) {(void)ctx;if(!np)return 0;*r=nv;np=0;return 1;}
static int mm_begin_io(void *ctx,const char *path)
{(void)ctx;assert(!mp);if(path) {assert(!strcmp(path,"/WINDOWS/SYSTEM/fixture.acm"));configured++;}mv=(struct cp_mm_view){.count=1,.codecs={{.name="fixture.acm",.path="/WINDOWS/SYSTEM/fixture.acm",.bytes=1024,.image_bytes=8192}}};mp=1;return 0;}
static int mm_result(void *ctx,struct cp_mm_view *v) {(void)ctx;if(!mp)return 0;*v=mv;mp=0;return 1;}
static int endpoint(void *ctx,struct ciuki_audio_endpoint *e) {(void)ctx;if(e->index)return -ENOENT;e->identity=100+e->role;e->selected=1;strcpy(e->name,e->role==0 ? "Fixture PCI audio" : e->role==1 ? "Fixture PCI recording" : "Fixture MIDI");return 0;}
static int installer(void *ctx,const char *path) {(void)ctx;assert(!strcmp(path,"/CDROM/SETUP.EXE"));installed++;return 0;}
static void ready(void) {cp_jobs_poll(&app);}
static void text(int id,const char *s) {du_set_text(du_get(&ui,id),s);}
static void secret(int id,const char *s) {for(;*s;s++) {struct du_event e={.type=DU_EV_KEY,.id=id,.ch=(uint8_t)*s};ui.event(&ui,&e,ui.user);}}
static void frame(const char *root,const char *name) {du_render(&ui);at_save(root,name,&ui);}
int main(int argc,char **argv)
{
    assert(argc==2);snprintf(profile,sizeof(profile),"%s",argv[1]);
    app.host=(struct cp_host){.dun_begin=dun_begin_io,.dun_poll=dun_result,.np_begin=np_begin_io,.np_poll=np_result,.mm_begin=mm_begin_io,.mm_poll=mm_result,.program_install=installer,.audio_endpoint=endpoint,.self_admin=administrator};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;assert(!cp_attach(&app,&ui,CP_NETWORK));
    /* fx-bc-nw6: two adapters, as the Network applet reads them. */
    app.network.count=2;strcpy(app.network.adapters[0].driver,"Intel 8255x");strcpy(app.network.adapters[1].driver,"RTL8139");app.network_loaded=1;
    assert(du_get(&ui,CP_NP_OPEN));at_click_widget(&ui,CP_NP_OPEN);ready();assert(app.np_active && du_get(&ui,CP_NP_LIST)->count==7);
    assert(!strcmp(app.np_names[0],"Client for Microsoft Networks") && !strcmp(app.np_names[6],"TCP/IP -> RTL8139") && !strcmp(app.np_names[3],"IPX/SPX-compatible Protocol -> Intel 8255x"));
    assert(du_get(&ui,CP_NP_REMOVE) && !du_get(&ui,CP_NP_REMOVE)->disabled);
    frame(argv[1],"cp-network-configuration");
    select_item(CP_NP_LIST,6);assert(du_get(&ui,CP_NP_REMOVE)->disabled);at_click_widget(&ui,CP_NP_PROPERTIES);assert(ui.dialog.kind && ui.dialog.items[4].value && ui.dialog.items[5].value);
    ui.dialog.items[4].value=0;ui.dialog.items[5].value=0;frame(argv[1],"cp-network-tcpip-bindings");
    assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));du_dialog_close(&ui);assert(app.np_record.head.bindings==1 && app.np_record.sharing_bindings==1);
    select_item(CP_NP_LIST,3);at_click_widget(&ui,CP_NP_PROPERTIES);assert(ui.dialog.kind && ui.dialog.items[4].disabled);frame(argv[1],"cp-network-ipx-bindings");du_dialog_close(&ui);
    select_item(CP_NP_LIST,0);at_click_widget(&ui,CP_NP_PROPERTIES);assert(ui.dialog.kind && !ui.dialog.items[4].value && ui.dialog.items[8].value);
    ui.dialog.items[4].value=1;assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx)==1);             /* a domain logon needs a domain */
    /* fx-nestdlg: the reason is a message box owned by the dialog, which stays below it. */
    assert(ui.dialog.kind==DU_DLG_MESSAGE && du_dialog_depth(&ui)==1 && strstr(ui.dialog.text,"Windows NT domain"));du_dialog_close(&ui);assert(!du_dialog_depth(&ui) && ui.dialog.kind);
    du_set_text(&ui.dialog.items[6],"OFFICE");ui.dialog.items[8].value=0;ui.dialog.items[9].value=1;frame(argv[1],"cp-network-client");
    assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));du_dialog_close(&ui);
    select_item(CP_NP_PRIMARY,1);assert(app.np_record.primary_logon==CIUKI_NETWORK_LOGON_WINDOWS);
    at_click_widget(&ui,CP_NP_APPLY);ready();assert(np_sets==1);
    at_click_widget(&ui,CP_NP_WINS);assert(ui.dialog.kind);du_set_text(&ui.dialog.items[7],"192.0.2.44");du_set_text(&ui.dialog.items[9],"EXAMPLE");ui.dialog.items[4].value=0;ui.dialog.items[5].value=1;
    frame(argv[1],"cp-client-wins");assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));du_dialog_close(&ui);ready();assert(np_sets==2);
    at_click_widget(&ui,CP_NP_BACK);du_post(&ui,DU_EV_ACTIVATE,CP_NP_PASSWORDS,0);ready();
    text(CP_NP_SERVER,"SERVER");text(CP_NP_USER,"User");secret(CP_NP_OLD,"old");secret(CP_NP_NEW,"new");secret(CP_NP_CONFIRM,"new");
    assert(!du_get(&ui,CP_NP_OLD)->text[0]);frame(argv[1],"cp-remote-password");at_click_widget(&ui,CP_NP_APPLY);ready();assert(np_passwords==1 && !app.np_record.head.password[0]);
    admin=0;cp_open(&app,CP_NETWORK);at_click_widget(&ui,CP_NP_OPEN);ready();assert(du_get(&ui,CP_NP_APPLY)->disabled && du_get(&ui,CP_NP_ADD)->disabled && du_get(&ui,CP_NP_PRIMARY)->disabled && du_get(&ui,CP_NP_WINS)->disabled);
    du_post(&ui,DU_EV_ACTIVATE,CP_NP_APPLY,0);assert(np_sets==2);frame(argv[1],"cp-network-configuration-limited");app.network.count=0;
    cp_open(&app,CP_INTERNET);du_post(&ui,DU_EV_ACTIVATE,1723,0);assert(du_get(&ui,CP_DUN_OPEN));at_click_widget(&ui,CP_DUN_OPEN);ready();
    text(CP_DUN_NAME,"Fixture ISP");text(CP_DUN_PHONE,"9,5551234");text(CP_DUN_USER,"user");secret(CP_DUN_PASSWORD,"secret");frame(argv[1],"cp-dialup-phonebook");
    assert(du_get(&ui,CP_DUN_COMPRESS) && du_get(&ui,CP_DUN_COMPRESS)->value);at_click_widget(&ui,CP_DUN_COMPRESS);assert(!du_get(&ui,CP_DUN_COMPRESS)->value);at_click_widget(&ui,CP_DUN_COMPRESS);assert(du_get(&ui,CP_DUN_COMPRESS)->value);   /* fx-gap61 NW-11: on by default, as in Windows 98 */
    at_click_widget(&ui,CP_DUN_STORE);ready();assert(!dv.error && !app.dun_password[0] && !strcmp(dv.entries[0].name,"Fixture ISP") && (dv.entries[0].connection.flags&CIUKI_DUN_COMPRESS));
    secret(CP_DUN_PASSWORD,"secret");at_click_widget(&ui,CP_DUN_DIAL);ready();assert(!dv.error && app.dun.live.state==1 && !app.dun_password[0]);frame(argv[1],"cp-dialup-dialing");
    at_click_widget(&ui,CP_DUN_HANGUP);ready();assert(app.dun.live.state==0);
    /* A second phonebook entry on the Microsoft VPN Adapter. */
    {struct du_event e={.type=DU_EV_SELECT,.id=CP_DUN_LIST,.index=1};ui.event(&ui,&e,ui.user);ready();}
    text(CP_DUN_NAME,"Office VPN");
    {struct du_widget *w=du_get(&ui,CP_DUN_VPN);assert(w && w->value==0);w->value=1;struct du_event e={.type=DU_EV_SELECT,.id=CP_DUN_VPN,.index=1};ui.event(&ui,&e,ui.user);ready();}
    assert(!strcmp(du_get(&ui,CP_DUN_NAME)->text,"Office VPN") && !strcmp(du_get(&ui,8951)->text,"VPN server:") && du_get(&ui,CP_DUN_PORT)->disabled && du_get(&ui,CP_DUN_DIRECT)->disabled);
    text(CP_DUN_PHONE,"vpn.example.test");text(CP_DUN_USER,"alice");frame(argv[1],"cp-dialup-vpn");
    at_click_widget(&ui,CP_DUN_STORE);ready();assert(!dv.error && (dv.entries[1].connection.flags&CIUKI_DUN_VPN) && !strcmp(dv.entries[1].connection.phone,"vpn.example.test"));
    secret(CP_DUN_PASSWORD,"vpnpass");at_click_widget(&ui,CP_DUN_DIAL);ready();
    assert(!dv.error && tunnel_connects==1 && (app.dun.live.flags&CIUKI_DUN_VPN) && app.dun.live.state==3 && live.state==0 && !app.dun_password[0]);
    assert(strstr(du_get(&ui,3 /* app.c C_STATUS */)->text,"Connected through the VPN"));
    at_click_widget(&ui,CP_DUN_HANGUP);ready();assert(tunnel.state==0 && app.dun.live.state==0);
    cp_open(&app,CP_MULTIMEDIA);at_click_widget(&ui,CP_MM_CONTROLLERS);assert(app.mm_active==2 && du_get(&ui,CP_MM_LIST)->count==3);frame(argv[1],"cp-multimedia-controllers");at_click_widget(&ui,CP_MM_PROPERTIES);assert(ui.dialog.kind);du_dialog_close(&ui);at_click_widget(&ui,CP_MM_BACK);assert(du_get(&ui,CP_MM_OPEN));at_click_widget(&ui,CP_MM_OPEN);ready();assert(app.mm.count==1);frame(argv[1],"cp-multimedia-codecs");
    at_click_widget(&ui,CP_MM_PROPERTIES);assert(ui.dialog.kind);frame(argv[1],"cp-multimedia-codec-properties");du_dialog_close(&ui);
    at_click_widget(&ui,CP_MM_CONFIGURE);ready();assert(configured==1);
    struct du_event done={.id=CP_MM_INSTALL_PATH,.type=DU_EV_DIALOG,.index=0,.text="/CDROM/SETUP.EXE"};ui.event(&ui,&done,ui.user);assert(installed==1);
    cp_detach(&app);puts("PASS real extension sheets: durable Dial-Up save/dial/hangup, masked secrets, provider bindings/password callback, codec catalogue/properties/configuration and original-installer dispatch");return 0;
}
