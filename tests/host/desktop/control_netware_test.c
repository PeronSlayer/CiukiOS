/* fx-pointprint round c26: the Network properties of Client for NetWare Networks and Service for NetWare Directory Services, and "Change Other Passwords" for NetWare and NDS, in the
 * production Control Panel and toolkit. The registry is an in-memory HKLM behind the W32R exchange (OPEN, CREATE, CLOSE, FLUSH, SET, QUERY, DELETE_VALUE) that can refuse a write as
 * the registry service does for a non-administrator; the NetWare client is a fake host that checks the request. No guest, no image.
 * SPDX-License-Identifier: MIT */
#include "control.h"
#include "acc_test.h"
#include <errno.h>
#include <w32/server.h>
static struct cp_app app;static struct du_ui ui;static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static int admin=1,np,nwp;static struct cp_np_result nv;static unsigned np_sets,exchanges,refuse_write,flushes;
static struct cp_nw_password_request seen;static unsigned nw_calls;static int nw_error;static struct cp_nw_password_result nwv;
/* ---- an in-memory HKLM ---- */
struct value {char key[128],name[40];uint32_t type,bytes;uint8_t data[640];int used;};
static struct value values[32];static char keys[8][128];static unsigned key_count;
static uint32_t open_key(const char *path,int create)
{
    for(unsigned i=0;i<key_count;i++)if(!strcasecmp(keys[i],path))return 0x100u+i;
    if(!create || key_count==8)return 0;
    snprintf(keys[key_count],sizeof(keys[0]),"%s",path);return 0x100u+key_count++;
}
static struct value *find(uint32_t key,const char *name)
{for(unsigned i=0;i<32;i++)if(values[i].used && !strcmp(values[i].key,keys[key-0x100u]) && !strcasecmp(values[i].name,name))return &values[i];return NULL;}
struct reply {struct w32r_reply r;uint8_t bytes[640];};
static uint32_t exchange(const void *in,uint32_t bytes,void *out_,uint32_t cap,uint32_t *used)
{
    exchanges++;const struct w32r_request *q=in;struct reply *out=out_;memset(out,0,sizeof(*out));
    assert(cap>=sizeof(out->r) && bytes==sizeof(*q)+q->path_bytes+q->name_bytes+q->data_bytes && q->version==1);
    const char *path=(const char *)in+sizeof(*q),*name=path+q->path_bytes;const uint8_t *data=(const uint8_t *)name+q->name_bytes;
    out->r.version=1;*used=sizeof(out->r);
    switch(q->op) {
    case W32R_OPEN:case W32R_CREATE:
        assert(q->key==W32R_HKLM);
        if(q->op==W32R_CREATE && refuse_write) {out->r.error=5;break;}
        out->r.key=open_key(path,q->op==W32R_CREATE);if(!out->r.key)out->r.error=2;break;
    case W32R_CLOSE:break;
    case W32R_FLUSH:flushes++;break;
    case W32R_SET: {
        assert(!refuse_write && q->data_bytes<=sizeof(values[0].data));
        struct value *v=find(q->key,name);for(unsigned i=0;!v && i<32;i++)if(!values[i].used)v=&values[i];assert(v);
        *v=(struct value){.type=q->type,.bytes=q->data_bytes,.used=1};snprintf(v->key,sizeof(v->key),"%s",keys[q->key-0x100u]);snprintf(v->name,sizeof(v->name),"%s",name);memcpy(v->data,data,q->data_bytes);break;
    }
    case W32R_QUERY: {
        struct value *v=find(q->key,name);if(!v) {out->r.error=2;break;}
        out->r.type=v->type;out->r.data_bytes=v->bytes;memcpy(out->bytes,v->data,v->bytes);*used+=v->bytes;break;
    }
    case W32R_DELETE_VALUE: {
        assert(!refuse_write);struct value *v=find(q->key,name);if(!v)out->r.error=2;else v->used=0;break;
    }
    default:assert(!"unexpected registry operation");
    }
    return 0;
}
static const char *reg_text(const char *key,const char *name,char *out)     /* the REG_SZ of the in-memory registry as ASCII, or NULL */
{
    uint32_t k=open_key(key,0);if(!k)return NULL;struct value *v=find(k,name);if(!v || v->type!=1)return NULL;
    unsigned i=0;for(;i+1<v->bytes && (v->data[i] || v->data[i+1]);i+=2)out[i/2]=(char)v->data[i];out[i/2]=0;return out;
}
static const struct value *reg_value(const char *key,const char *name){uint32_t k=open_key(key,0);return k ? find(k,name) : NULL;}
static void put_text(const char *key,const char *name,const char *s)
{
    uint32_t k=open_key(key,1);struct value *v=find(k,name);for(unsigned i=0;!v && i<32;i++)if(!values[i].used)v=&values[i];assert(v);
    *v=(struct value){.type=1,.used=1};snprintf(v->key,sizeof(v->key),"%s",keys[k-0x100u]);snprintf(v->name,sizeof(v->name),"%s",name);
    unsigned n=0;for(;s[n];n++){v->data[2*n]=(uint8_t)s[n];v->data[2*n+1]=0;}v->bytes=2*(n+1);
}
/* ---- the Control Panel's other hosts ---- */
static int administrator(void *ctx) {(void)ctx;return admin;}
static int np_begin_io(void *ctx,const struct ciuki_network_admin2 *x)
{
    const struct ciuki_network_admin *q=&x->head;(void)ctx;assert(!np && q->version==CIUKI_NETWORK_ADMIN_VERSION2 && q->size==sizeof(*x));
    nv=(struct cp_np_result){.record=*x};nv.record.head.generation=2;
    if(q->operation==CIUKI_NETWORK_ADMIN_GET) {nv.record.head.installed=3;nv.record.head.bindings=3;nv.record.sharing_bindings=3;nv.record.primary_logon=CIUKI_NETWORK_LOGON_CLIENT;nv.record.node_type=4;}
    else if(q->operation==CIUKI_NETWORK_ADMIN_SET)np_sets++;
    else assert(!"the Microsoft password path is not under test here");
    memset(nv.record.head.old_password,0,sizeof(nv.record.head.old_password));memset(nv.record.head.password,0,sizeof(nv.record.head.password));np=1;return 0;
}
static int np_result(void *ctx,struct cp_np_result *r) {(void)ctx;if(!np)return 0;*r=nv;np=0;return 1;}
static int nw_begin_io(void *ctx,const struct cp_nw_password_request *q)
{(void)ctx;assert(!nwp);seen=*q;nw_calls++;nwv.error=nw_error;nwp=1;return 0;}
static int nw_deliver;
static int nw_result(void *ctx,struct cp_nw_password_result *r) {(void)ctx;if(!nwp || !nw_deliver)return 0;*r=nwv;nwp=0;return 1;}
static void ready(void) {cp_jobs_poll(&app);}
static void select_item(int id,int index) {struct du_event e={.type=DU_EV_SELECT,.id=id,.index=index};ui.event(&ui,&e,ui.user);}
static void text(int id,const char *s) {du_set_text(du_get(&ui,id),s);}
static void secret(int id,const char *s) {for(;*s;s++) {struct du_event e={.type=DU_EV_KEY,.id=id,.ch=(uint8_t)*s};ui.event(&ui,&e,ui.user);}}
static void frame(const char *root,const char *name) {du_render(&ui);at_save(root,name,&ui);}
static void open_configuration(void)
{
    cp_open(&app,CP_NETWORK);at_click_widget(&ui,CP_NP_OPEN);ready();assert(app.np_active && !app.np_password);
}
int main(int argc,char **argv)
{
    assert(argc==2);const char *root=argv[1];
    app.host=(struct cp_host){.np_begin=np_begin_io,.np_poll=np_result,.nw_begin=nw_begin_io,.nw_poll=nw_result,.w32_registry=exchange,.self_admin=administrator};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;assert(!cp_attach(&app,&ui,CP_NETWORK));
    app.network.count=2;strcpy(app.network.adapters[0].driver,"Intel 8255x");strcpy(app.network.adapters[1].driver,"RTL8139");app.network_loaded=1;
    char t[300];

    /* ---- the components: Windows 98 lists the NetWare client and Service for NDS beside the Microsoft ones ---- */
    open_configuration();
    assert(du_get(&ui,CP_NP_LIST)->count==9 && !strcmp(app.np_names[7],"Client for NetWare Networks") && !strcmp(app.np_names[8],"Service for NetWare Directory Services"));
    assert((app.np_kinds[7]&255)==6 && (app.np_kinds[8]&255)==7);
    select_item(CP_NP_LIST,7);assert(du_get(&ui,CP_NP_PROPERTIES) && !du_get(&ui,CP_NP_PROPERTIES)->disabled && du_get(&ui,CP_NP_REMOVE)->disabled);
    frame(root,"cp-nw-components");
    /* nothing stored: Windows 98's defaults in the dialog */
    at_click_widget(&ui,CP_NP_PROPERTIES);assert(ui.dialog.kind && !ui.dialog.items[5].text[0] && ui.dialog.items[7].value=='F'-'A' && ui.dialog.items[8].value==1);
    frame(root,"cp-nw-client-properties");
    /* an invalid server name is refused in the dialog and nothing changes */
    du_set_text(&ui.dialog.items[5],"NW SERVER");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx)==1 && !app.nw_config.preferred_server[0]);du_dialog_close(&ui);   /* the warning is on top of the sheet */
    du_set_text(&ui.dialog.items[5],"  NW_SERVER1  ");ui.dialog.items[7].value='G'-'A';ui.dialog.items[8].value=0;
    assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));du_dialog_close(&ui);
    assert(!strcmp(app.nw_config.preferred_server,"NW_SERVER1") && app.nw_config.first_drive=='G' && !app.nw_config.login_script);
    /* nothing is written until Apply; then the Windows 98 locations hold the values (WINDOWS.ADM) */
    assert(!reg_value(CP_NW_PROVIDER_KEY,CP_NW_SERVER_VALUE) && !reg_value(CP_NW_REDIR_KEY,CP_NW_DRIVE_VALUE));
    select_item(CP_NP_LIST,8);at_click_widget(&ui,CP_NP_PROPERTIES);assert(ui.dialog.kind && !ui.dialog.items[5].text[0] && !ui.dialog.items[7].text[0]);
    frame(root,"cp-nw-nds-properties");
    du_set_text(&ui.dialog.items[5],"BAD TREE");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx)==1 && !app.nw_config.tree[0]);du_dialog_close(&ui);
    du_set_text(&ui.dialog.items[5],"CIUKI_TREE");du_set_text(&ui.dialog.items[7],"OU=A..O=B");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx)==1 && !app.nw_config.tree[0]);du_dialog_close(&ui);
    du_set_text(&ui.dialog.items[7],".OU=SALES.O=ACME");assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));du_dialog_close(&ui);
    assert(!strcmp(app.nw_config.tree,"CIUKI_TREE") && !strcmp(app.nw_config.context,".OU=SALES.O=ACME"));
    at_click_widget(&ui,CP_NP_APPLY);ready();
    assert(np_sets==1 && app.nw_saved.first_drive=='G' && !strcmp(reg_text(CP_NW_PROVIDER_KEY,CP_NW_SERVER_VALUE,t),"NW_SERVER1") &&
           !strcmp(reg_text(CP_NW_REDIR_KEY,CP_NDS_TREE_VALUE,t),"CIUKI_TREE") && !strcmp(reg_text(CP_NW_REDIR_KEY,CP_NDS_CONTEXT_VALUE,t),"OU=SALES.O=ACME"));       /* the context is stored complete, without the leading period */
    const struct value *drive=reg_value(CP_NW_REDIR_KEY,CP_NW_DRIVE_VALUE);assert(drive && drive->type==3 && drive->bytes==1 && drive->data[0]==7);                /* c31: NWREDIR.VXD's one byte, G = 7 */
    const struct value *script=reg_value(CP_NW_SCRIPT_KEY,CP_NW_SCRIPT_VALUE);assert(script && script->type==4 && script->bytes==4 && !script->data[0] && flushes>=3);    /* c31: HKLM\Network\Logon, as NWNP32.DLL reads it */
    assert(!reg_value(CP_NW_REDIR_KEY,CP_NW_SCRIPT_VALUE));
    /* Apply again with nothing changed writes nothing */
    unsigned before=exchanges;at_click_widget(&ui,CP_NP_APPLY);ready();assert(np_sets==2 && exchanges==before);
    /* the page reads the registry again on a new visit: the dialogs show what was saved */
    at_click_widget(&ui,CP_NP_BACK);memset(&app.nw_config,0,sizeof(app.nw_config));open_configuration();
    select_item(CP_NP_LIST,7);at_click_widget(&ui,CP_NP_PROPERTIES);assert(!strcmp(ui.dialog.items[5].text,"NW_SERVER1") && ui.dialog.items[7].value=='G'-'A' && ui.dialog.items[8].value==0);
    du_dialog_close(&ui);
    select_item(CP_NP_LIST,8);at_click_widget(&ui,CP_NP_PROPERTIES);assert(!strcmp(ui.dialog.items[5].text,"CIUKI_TREE") && !strcmp(ui.dialog.items[7].text,"OU=SALES.O=ACME"));du_dialog_close(&ui);
    /* emptying the tree and the context removes their values (Service for NDS is then not in use) */
    select_item(CP_NP_LIST,8);at_click_widget(&ui,CP_NP_PROPERTIES);du_set_text(&ui.dialog.items[5],"");du_set_text(&ui.dialog.items[7],"");assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));du_dialog_close(&ui);
    at_click_widget(&ui,CP_NP_APPLY);ready();assert(!reg_value(CP_NW_REDIR_KEY,CP_NDS_TREE_VALUE) && !reg_value(CP_NW_REDIR_KEY,CP_NDS_CONTEXT_VALUE) && reg_value(CP_NW_PROVIDER_KEY,CP_NW_SERVER_VALUE));
    /* a non-administrator: the registry refuses the write, the page says so and does not go on to the provider settings */
    refuse_write=1;select_item(CP_NP_LIST,7);at_click_widget(&ui,CP_NP_PROPERTIES);du_set_text(&ui.dialog.items[5],"OTHER_SRV");assert(!ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));du_dialog_close(&ui);
    unsigned sets=np_sets;at_click_widget(&ui,CP_NP_APPLY);ready();assert(np_sets==sets && strstr(du_get(&ui,3 /* app.c C_STATUS */)->text,"administrator") && !strcmp(reg_text(CP_NW_PROVIDER_KEY,CP_NW_SERVER_VALUE,t),"NW_SERVER1"));
    refuse_write=0;
    /* the page of a standard user (the machine is locked): the property pages do not open */
    admin=0;at_click_widget(&ui,CP_NP_BACK);open_configuration();select_item(CP_NP_LIST,7);at_click_widget(&ui,CP_NP_PROPERTIES);assert(!ui.dialog.kind);select_item(CP_NP_LIST,8);at_click_widget(&ui,CP_NP_PROPERTIES);assert(!ui.dialog.kind);
    admin=1;at_click_widget(&ui,CP_NP_BACK);
    /* without the registry exchange the components are not offered */
    { struct cp_host keep=app.host;app.host.w32_registry=NULL;open_configuration();assert(du_get(&ui,CP_NP_LIST)->count==7);at_click_widget(&ui,CP_NP_BACK);app.host=keep; }

    /* ---- Change Other Passwords: Microsoft Networking, NetWare or compatible network, Service for NDS ---- */
    put_text(CP_NW_REDIR_KEY,CP_NDS_TREE_VALUE,"CIUKI_TREE");put_text(CP_NW_REDIR_KEY,CP_NDS_CONTEXT_VALUE,"OU=SALES.O=ACME");
    cp_open(&app,CP_NETWORK);du_post(&ui,DU_EV_ACTIVATE,CP_NP_PASSWORDS,0);ready();
    assert(app.np_active && app.np_password && du_get(&ui,CP_NW_PROVIDER_COMBO) && du_get(&ui,CP_NW_PROVIDER_COMBO)->count==3);
    frame(root,"cp-nw-password-microsoft");
    select_item(CP_NW_PROVIDER_COMBO,1);assert(app.np_provider==1 && !strcmp(du_get(&ui,CP_NP_SERVER)->text,"NW_SERVER1") && !du_get(&ui,CP_NP_USER)->text[0]);
    text(CP_NP_USER,"ALICE");secret(CP_NP_OLD,"secret");secret(CP_NP_NEW,"Newpass1");secret(CP_NP_CONFIRM,"Newpass2");frame(root,"cp-nw-password-netware");
    at_click_widget(&ui,CP_NP_APPLY);ready();assert(!nw_calls && strstr(du_get(&ui,3)->text,"matching"));                                          /* the confirmation differs */
    for(int i=0;i<8;i++){struct du_event e={.type=DU_EV_KEY,.id=CP_NP_CONFIRM,.key=DU_KEY_BACKSPACE};ui.event(&ui,&e,ui.user);}secret(CP_NP_CONFIRM,"Newpass1");
    at_click_widget(&ui,CP_NP_APPLY);assert(nw_calls==1 && seen.nds==0 && !strcmp(seen.server,"NW_SERVER1") && !strcmp(seen.user,"ALICE") && !strcmp(seen.old_password,"secret") && !strcmp(seen.new_password,"Newpass1") && app.nw_busy && nwp);
    assert(du_get(&ui,CP_NP_APPLY)->disabled && strstr(du_get(&ui,3)->text,"Changing"));                                                                                                        /* nothing else while it runs */
    ready();assert(app.nw_busy && nwp);                                                                                                               /* the work has not finished: still busy */
    nw_deliver=1;nw_error=0;ready();assert(!app.nw_busy && !app.nw_old[0] && !app.nw_new[0] && !app.nw_confirm[0] && strstr(du_get(&ui,3)->text,"was changed"));   /* the passwords are wiped when the change is done */
    /* refusals have their own words */
    static const struct {int error;const char *word;} refusals[]={{-EACCES,"refused"},{-ENOENT,"No such"},{-ETIMEDOUT,"did not answer"},{-ENOTSUP,"encrypted"},{-EIO,"could not be changed"}};
    for(unsigned i=0;i<sizeof(refusals)/sizeof(*refusals);i++) {
        text(CP_NP_USER,"ALICE");secret(CP_NP_OLD,"secret");secret(CP_NP_NEW,"x");secret(CP_NP_CONFIRM,"x");nw_error=refusals[i].error;at_click_widget(&ui,CP_NP_APPLY);ready();
        assert(!app.nw_busy && strstr(du_get(&ui,3)->text,refusals[i].word) && nw_calls==2+i);                                                    /* (the fields stay for another try; they are wiped by np_clear on Back) */
        for(int k=0;k<4;k++){struct du_event e={.type=DU_EV_KEY,.id=CP_NP_OLD,.key=DU_KEY_BACKSPACE};ui.event(&ui,&e,ui.user);}
        app.nw_old[0]=app.nw_new[0]=app.nw_confirm[0]=0;
    }
    nw_error=0;
    /* the directory: the tree name is the server field, the request is flagged NDS, the user may be a long name */
    select_item(CP_NW_PROVIDER_COMBO,2);assert(app.np_provider==2 && !strcmp(du_get(&ui,CP_NP_SERVER)->text,"CIUKI_TREE") && !strcmp(du_get(&ui,CP_NP_SERVER)->text,app.nw_config.tree));
    text(CP_NP_USER,"alice.OU=SALES.O=ACME");secret(CP_NP_OLD,"SECR3T!");secret(CP_NP_NEW,"NEWPASS9");secret(CP_NP_CONFIRM,"NEWPASS9");frame(root,"cp-nw-password-nds");
    unsigned calls=nw_calls;at_click_widget(&ui,CP_NP_APPLY);assert(nw_calls==calls+1 && seen.nds==1 && !strcmp(seen.server,"CIUKI_TREE") && !strcmp(seen.user,"alice.OU=SALES.O=ACME") && !strcmp(seen.old_password,"SECR3T!"));ready();
    /* passwords of 127 characters are taken, the 128th is not */
    { char longpw[140];memset(longpw,'p',130);longpw[130]=0;secret(CP_NP_NEW,longpw);assert(strlen(app.nw_new)==127);secret(CP_NP_OLD,longpw);assert(strlen(app.nw_old)==127); }
    /* switching the provider forgets the typed passwords; Back too */
    select_item(CP_NW_PROVIDER_COMBO,0);assert(app.np_provider==0 && !app.nw_old[0] && !app.nw_new[0]);
    select_item(CP_NW_PROVIDER_COMBO,1);secret(CP_NP_OLD,"abc");at_click_widget(&ui,CP_NP_BACK);assert(!app.nw_old[0] && app.np_provider==0 && !app.np_active);
    /* no tree: no directory entry; no host hooks: Microsoft Networking alone */
    memset(&app.nw_config,0,sizeof(app.nw_config));values[0].used=0;for(unsigned i=0;i<32;i++)if(values[i].used && !strcasecmp(values[i].name,CP_NDS_TREE_VALUE))values[i].used=0;
    app.nw_loaded=0;du_post(&ui,DU_EV_ACTIVATE,CP_NP_PASSWORDS,0);ready();assert(du_get(&ui,CP_NW_PROVIDER_COMBO) && du_get(&ui,CP_NW_PROVIDER_COMBO)->count==2);at_click_widget(&ui,CP_NP_BACK);
    { struct cp_host keep=app.host;app.host.nw_begin=NULL;du_post(&ui,DU_EV_ACTIVATE,CP_NP_PASSWORDS,0);ready();assert(!du_get(&ui,CP_NW_PROVIDER_COMBO));at_click_widget(&ui,CP_NP_BACK);app.host=keep; }
    puts("PASS Control Panel NetWare: the client and directory service properties (validated, written to the Windows 98 keys on Apply, removed when empty, refused for a non-administrator), Change Other Passwords for NetWare and NDS");
    return 0;
}
