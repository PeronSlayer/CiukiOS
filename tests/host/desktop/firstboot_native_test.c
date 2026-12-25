/* SPDX-License-Identifier: MIT -- actual native services and commit boundary. */
#include "../../../apps/desktop/firstboot_native.c"
#include "../../../apps/desktop/logon_session.c"
#include <assert.h>
static unsigned synced,fail_sync,net_calls,audio_calls,accel_caps=1;
static const char *accel_reason="active";
static int entropy_pending,network_pending;
static int registry_error;
int __real_reg_set_int32(struct reg_root *,const char *,const char *,int32_t);
int __wrap_reg_set_int32(struct reg_root *root,const char *key,const char *name,int32_t value)
{
    /* A registry call can report an RPC timeout or another service error.
     * Exercise the real registrar and wizard with that API-boundary reply. */
    if(registry_error){errno=registry_error;return -1;}
    return __real_reg_set_int32(root,key,name,value);
}
static unsigned loop_reads,loop_move_fail,loop_uploads,loop_pointer_reads,loop_pointer_sets;
static struct desktop *loop_desktop;
static int loop_secure;
static unsigned secure_action,secure_queries,dispatched_action;
/* Only the LOGON transport and the terminal action dispatcher are seams.
 * The native wizard, SESSION_EVENT encoding/decoding and session poll run
 * their production code. The outer loop must receive the notification. */
int __wrap_lgn_client_call(struct lgn_client *client,uint32_t op,uint64_t generation,
                          const void *body,size_t bytes,void *reply,size_t cap,
                          size_t *used,int *status,unsigned timeout_ms)
{
    assert(client==&logon_link&&op==LGN_OP_SESSION_EVENT&&!generation&&timeout_ms);
    assert(!loop_desktop->system_paint&&!loop_desktop->system_context);
    struct lgn_session_notice notice;
    assert(!lgn_notice_decode(&notice,body,bytes));
    assert(notice.notice==LGN_NOTICE_QUERY&&notice.session==session_id);
    struct lgn_session_event response={.action=secure_action,.session=session_id};
    assert(!lgn_event_encode(&response,reply,cap));
    *used=LGN_SESSION_EVENT_BYTES;*status=0;secure_queries++;return 0;
}
/* fx-netgaps round 2: the session poll also starts the domain logon (network_logon.inc) on the desktop's
 * launcher worker. The worker and the shell it reports to are outside this test (tests/host/net/
 * network_logon_desktop_test.c drives them): the job is recorded, never run, so its notice, launch and
 * DOS-path calls are unreachable here. */
static unsigned domain_spills;
int desk_worker_spill(void (*run)(void *),void *arg) {assert(run==domain_work&&!arg);domain_spills++;return 0;}
void desk_shell_notice(struct desktop *d,const char *title,const char *text,int error) {(void)d;(void)title;(void)text;(void)error;assert(0);}
int desk_task_launch(struct desktop *d,const char *name,const char *argument) {(void)d;(void)name;(void)argument;assert(0);return -1;}
void desk_launch_origin(struct desktop *d,unsigned origin,const char *label) {(void)d;(void)origin;(void)label;assert(0);}
int desk_task_launch_args(struct desktop *d,const char *name,const char *const *args,unsigned count) {(void)d;(void)name;(void)args;(void)count;assert(0);return -1;}
int desk_w32_dos_path(const char *path,char *out,size_t cap,int directory) {(void)path;(void)out;(void)cap;(void)directory;assert(0);return -1;}
void desk_session_action(struct desktop *d,unsigned a)
{assert(d==loop_desktop&&a==secure_action&&!dispatched_action);dispatched_action=a;}
static int loop_position(struct desktop *d,int publish)
{
    assert(d==loop_desktop);
    if(publish){loop_pointer_sets++;assert(d->mouse_x==123&&d->mouse_y==234);}
    else{loop_pointer_reads++;d->mouse_x=123;d->mouse_y=234;}
    return 0;
}
int ciuki_input_read(int fd,struct ciuki_input_event *events,uint32_t cap)
{
    assert(loop_desktop&&fd==62&&cap==16&&++loop_reads<=5);
    if(loop_secure){
        if(loop_reads==1)return 0;
        events[0]=(struct ciuki_input_event){.type=CIUKI_INPUT_RESYNC};
        events[1]=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=0x44,.value=1};
        if(loop_reads==2)return 2;
        /* Old code consumes RESYNC, then eventually accepts Finish. */
        events[0]=events[1];return 1;
    }
    if(loop_reads==1)return 0;
    if(loop_reads==2)assert(!loop_desktop->hw_cursor&&!loop_desktop->scanout_valid);
    if(loop_reads>=3)assert(!loop_desktop->hw_cursor&&loop_desktop->scanout_valid&&loop_uploads);
    events[0]=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=0x44,.value=1};return 1;
}
static int loop_accel(int fd,const struct ciuki_accel_request *q)
{
    assert(fd==61);
    if(q->operation==CIUKI_ACCEL_QUERY)return 3;
    if(q->operation==CIUKI_ACCEL_CURSOR_MOVE&&loop_move_fail){loop_move_fail--;return -EIO;}
    return 0;
}
static int loop_present(int fd,int output,const struct ciuki_rect *rect)
{assert(fd==61&&output==63&&rect->width&&rect->height);loop_uploads++;return 0;}
int __real_fsync(int);
int __wrap_fsync(int fd){synced++;if(fail_sync){errno=EIO;return -1;}return __real_fsync(fd);}
/* The registry's engine record, as the kernel fills it: a bound driver
 * (never named by first boot) with its readiness and reason. */
int ciuki_display_engine_info(int fd,uint32_t generation,struct ciuki_display_engine_info *out)
{
    assert(fd==61&&generation==7&&out->version==CIUKI_DISPLAY_ENGINE_VERSION&&out->size==sizeof(*out));
    memset(out,0,sizeof(*out));out->version=CIUKI_DISPLAY_ENGINE_VERSION;out->size=sizeof(*out);
    out->kind=accel_caps?CIUKI_ENGINE_NATIVE:CIUKI_ENGINE_SOFTWARE;out->ready=accel_caps!=0;out->capabilities=accel_caps;
    snprintf(out->driver_id,sizeof(out->driver_id),"trident");out->pci_vendor=0x1023;out->pci_device=0x8820;
    snprintf(out->reason,sizeof(out->reason),"%s",accel_reason);return 0;
}
static int read_file(const char *path,char *out,size_t cap)
{FILE *f=fopen(path,"rb");if(!f)return -1;size_t n=fread(out,1,cap-1,f);out[n]=0;fclose(f);return (int)n;}
int ciuki_net_status(struct ciuki_net_state *out)
{net_calls++;out->present=1;out->address_configured=!network_pending;out->ipv4[0]=192;out->ipv4[1]=0;out->ipv4[2]=2;out->ipv4[3]=5;return 0;}
int ciuki_devctl(int fd,uint32_t op,void *out,uint32_t bytes)
{(void)fd;(void)bytes;audio_calls++;if(op==AUDIO_SET_FORMAT)return 0;if(op==AUDIO_GET_STATUS){struct ciuki_audio_status *s=out;s->queued_frames=0;return 0;}errno=ENOTSUP;return -1;}
static int game_error,game_state=1;
static unsigned game_error_id;
int ciuki_dosvm(uint32_t op,struct ciuki_dosvm_command *out)
{assert(op==CIUKI_DOSVM_GAME_QUERY);if(game_error && (!game_error_id || game_error_id==out->launch.game)){errno=game_error;return -1;}out->state=(uint32_t)game_state;return 0;}
int getentropy(void *out,size_t bytes)
{assert(bytes==1);if(entropy_pending){errno=EAGAIN;return -1;}memset(out,0,bytes);return 0;}
int ciuki_devices(struct ciuki_devices_info *out){(void)out;errno=ENOSYS;return -1;}
/* sec-user-02: the session credential (call 101 QUERY_SELF). */
static int credential_groups=2,credential_error;
int ciuki_security_self(struct ciuki_credential *c)
{
    if(credential_error){errno=credential_error;return -1;}
    memset(c,0,sizeof(*c));c->version=1;c->size=64;c->uid=credential_groups==2?1000:1001;c->primary_gid=545;
    c->group_count=(uint32_t)credential_groups;c->groups[0]=545;if(credential_groups==2)c->groups[1]=544;return 0;
}
int sound_load_at(struct sound_scheme *s,const char *a,const char *b,const char *c)
{(void)a;(void)b;(void)c;sound_defaults(s);return 0;}
static void put(const char *path,const void *bytes,size_t count)
{FILE *f=fopen(path,"wb");assert(f);assert(fwrite(bytes,1,count,f)==count);assert(!fclose(f));}
static void dir(const char *path){assert(!mkdir(path,0700));}
static void alternating_query_errors(struct native_fb *n)
{
    char text[192];uint32_t bytes=0;
    static const unsigned games[]={1,2,1,2,DESK_GAME_COUNT,1,DESK_GAME_COUNT,2};
    fputs("isofix2 alternating query errors begin\n",stderr);
    game_error=EBUSY;
    for(unsigned i=0;i<sizeof(games)/sizeof(*games);i++){
        game_error_id=games[i];
        assert(service(n,FB_GAMES,i==0,text,sizeof(text))==FB_GAMES_BUSY);
    }
    /* A changed errno is reported; successful queries between identical
     * refusals do not erase the last logged error for that game. */
    game_error_id=1;game_error=EIO;
    assert(game_query(n,1,0,&bytes)==-EIO);
    game_error=0;assert(game_query(n,1,0,&bytes)==1);
    game_error=EIO;assert(game_query(n,1,0,&bytes)==-EIO);
    fputs("isofix2 alternating query errors end\n",stderr);
    game_error=0;game_error_id=0;memset(n->game_errors,0,sizeof(n->game_errors));
    puts("PASS per-game query diagnostics: alternating contention and changed errno");
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    dir(FB_ROOT "/SYSTEM");dir(FB_ROOT "/System");dir(FB_ROOT "/System/Registry");
    dir(FB_ROOT "/system");dir(FB_ROOT "/system/settings");dir(FB_ROOT "/system/sounds");dir(FB_ROOT "/dev");
    struct desktop d={.display=61,.accel_generation=7};struct native_fb n={.desktop=&d,.audio=-1};
    alternating_query_errors(&n);
    struct fb_host h={&n,state_read,append,service,cancel_service,record,action,NULL};struct firstboot f;
    assert(fb_begin(&f,&h)==0);
    const char pending[]="phase=installed\nfirstboot=pending\n";
    put(FB_ROOT "/SYSTEM/SETUP.STATE",pending,sizeof(pending)-1);
    /* sec-user-02: only an administrator session runs the pending wizard;
     * Standard users and an unreadable credential leave it pending. */
    struct fb_host gated=h;gated.administrator=administrator;
    credential_groups=1;assert(fb_begin(&f,&gated)==0&&!f.active);
    credential_error=EPERM;assert(fb_begin(&f,&gated)==0&&!f.active);credential_error=0;
    credential_groups=2;assert(fb_begin(&f,&gated)==1&&f.active);
    assert(fb_begin(&f,&h)==1);fb_tick(&f,0);assert(synced==1&&f.result[0]==FB_OK);
    fail_sync=1;assert(append(&n,"\nstep=sound result=ok\n",22)==-EIO);fail_sync=0;
    char text[192];assert(!service(&n,FB_ACCEL,1,text,sizeof(text))&&strstr(text,"is on"));
    game_state=0;assert(service(&n,FB_GAMES,1,text,sizeof(text))==1&&strstr(text,"No bundled games"));
    game_state=2;assert(service(&n,FB_GAMES,1,text,sizeof(text))==1); /* pending removal */
    game_state=1;game_error=EIO;
    assert(service(&n,FB_GAMES,1,text,sizeof(text))==-EIO&&strstr(text,"query failed"));
    const int query_errors[]={ETIMEDOUT,EIO,EAGAIN};
    for(unsigned i=0;i<sizeof(query_errors)/sizeof(*query_errors);i++){
        game_error=query_errors[i];
        struct firstboot error={.host=h,.active=1,.step=FB_GAMES};
        fb_tick(&error,0);
        assert(error.result[FB_GAMES]==FB_FAILED&&strstr(error.detail[FB_GAMES],"query failed"));
    }
    /* Keep the following durable-deferral fixture independent of failures. */
    put(FB_ROOT "/SYSTEM/SETUP.STATE",pending,sizeof(pending)-1);
    /* The actual SDK adapter propagates EBUSY. The registrar yields and the
     * engine keeps waiting beyond one second and defers at its deadline. */
    game_error=EBUSY;
    struct firstboot games={.host=h,.active=1,.step=FB_GAMES};
    fb_tick(&games,0);assert(games.result[FB_GAMES]==FB_PENDING&&games.step==FB_GAMES);
    for(unsigned ms=20;ms<=1500;ms+=20)fb_tick(&games,ms);
    assert(games.result[FB_GAMES]==FB_PENDING&&strstr(games.detail[FB_GAMES],"1 s elapsed"));
    game_error=0;fb_tick(&games,1520);assert(games.result[FB_GAMES]==FB_OK&&games.step==FB_ENTROPY);
    game_error=EBUSY;games=(struct firstboot){.host=h,.active=1,.step=FB_GAMES};
    fb_tick(&games,0);fb_tick(&games,FB_GAMES_WAIT_MS-1);assert(games.result[FB_GAMES]==FB_PENDING);
    fb_tick(&games,FB_GAMES_WAIT_MS);assert(games.result[FB_GAMES]==FB_DEFERRED&&games.step==FB_ENTROPY);
    assert(strstr(games.detail[FB_GAMES],"desktop will finish"));
    char deferred[4096];
    assert(read_file(FB_ROOT "/SYSTEM/SETUP.STATE",deferred,sizeof(deferred))>0);
    assert(strstr(deferred,"step=games result=deferred\n")&&!strstr(deferred,"step=games result=failed"));
    assert(fb_begin(&games,&h)==1&&games.result[FB_GAMES]==FB_DEFERRED);
    game_error=0;
    puts("PASS firstboot real query: busy beyond one second succeeds; ten-minute bound defers durably");
    /* Force a new value through durable registry storage, not an idempotent read. */
    struct reg_root *gr=reg_open_root_at("Programs",FB_ROOT "/System/Registry");assert(gr);
    assert(!reg_set_int32(gr,"Programs\\BundledGames\\wolf3d-shareware","Installed",0));reg_close_root(gr);
    fail_sync=1;assert(service(&n,FB_GAMES,1,text,sizeof(text))==-EIO&&strstr(text,"Cannot register"));fail_sync=0;
    const int registry_errors[]={ETIMEDOUT,EIO,EAGAIN,EBUSY};
    for(unsigned i=0;i<sizeof(registry_errors)/sizeof(*registry_errors);i++){
        gr=reg_open_root_at("Programs",FB_ROOT "/System/Registry");assert(gr);
        assert(!reg_set_int32(gr,"Programs\\BundledGames\\wolf3d-shareware","Installed",0));reg_close_root(gr);
        games=(struct firstboot){.host=h,.active=1,.step=FB_GAMES};
        game_error=EBUSY;fb_tick(&games,0);assert(games.result[FB_GAMES]==FB_PENDING);
        game_error=0;registry_error=registry_errors[i];
        fb_tick(&games,5000);registry_error=0;
        char expected[96];snprintf(expected,sizeof(expected),"Cannot register bundled game 1 (error %d).",registry_errors[i]);
        assert(games.result[FB_GAMES]==FB_FAILED&&!strcmp(games.detail[FB_GAMES],expected));
        assert(read_file(FB_ROOT "/SYSTEM/SETUP.STATE",deferred,sizeof(deferred))>0);
        assert(strstr(deferred,"step=games result=failed\n"));
    }
    puts("PASS registry timeout and service errors after busy catalogue: failed with original explanation");
    assert(!service(&n,FB_GAMES,1,text,sizeof(text)));
    accel_caps=0;assert(service(&n,FB_ACCEL,1,text,sizeof(text))==1&&strstr(text,"Software"));
    /* DM8: the registry's retained-attempt status, not a marker file, makes
     * this boot software; a leftover shared marker alone changes nothing. */
    accel_caps=0;accel_reason="attempt_retained";
    assert(service(&n,FB_ACCEL,1,text,sizeof(text))==1&&strstr(text,"Software"));
    put(FB_ROOT "/system/settings/accel.cfg","accel=attempt\n",14);accel_caps=1;accel_reason="active";
    assert(!service(&n,FB_ACCEL,1,text,sizeof(text))&&strstr(text,"is on"));
    /* Retry: one request keyed by the engine record, for any bound driver. */
    struct ciuki_display_engine_info e={.version=CIUKI_DISPLAY_ENGINE_VERSION,.size=sizeof(e),.pci_vendor=0x5333,.pci_device=0x8c2e};
    char request[64];const char *retry=FB_ROOT "/system/settings/accel-retry.cfg";
    snprintf(e.driver_id,sizeof(e.driver_id),"s3savage");
    assert(!cp_accel_retry_request(retry,&e)&&read_file(retry,request,sizeof(request))>0&&!strcmp(request,"driver=s3savage\npci=5333:8c2e\n"));
    snprintf(e.driver_id,sizeof(e.driver_id),"trident");e.pci_vendor=0x1023;e.pci_device=0x8820;
    assert(!cp_accel_retry_request(retry,&e)&&read_file(retry,request,sizeof(request))>0&&!strcmp(request,"driver=trident\npci=1023:8820\n"));
    unsigned before=synced;snprintf(e.driver_id,sizeof(e.driver_id),"swdib");e.pci_vendor=0;
    assert(cp_accel_retry_request(retry,&e)==-ENODEV&&synced==before&&read_file(retry,request,sizeof(request))>0&&strstr(request,"trident"));
    e.pci_vendor=0x1023;snprintf(e.driver_id,sizeof(e.driver_id),"Bad/id");assert(cp_accel_retry_request(retry,&e)==-EINVAL);
    memset(e.driver_id,'a',sizeof(e.driver_id));assert(cp_accel_retry_request(retry,&e)==-EINVAL);
    e.version=2;snprintf(e.driver_id,sizeof(e.driver_id),"trident");assert(cp_accel_retry_request(retry,&e)==-EINVAL);
    e.version=CIUKI_DISPLAY_ENGINE_VERSION;fail_sync=1;assert(cp_accel_retry_request(retry,&e)==-EIO);fail_sync=0;
    assert(!service(&n,FB_NETWORK,1,text,sizeof(text))&&strstr(text,"192.0.2.5"));
    network_pending=1;assert(service(&n,FB_NETWORK,1,text,sizeof(text))==-EAGAIN&&net_calls==2);
    entropy_pending=1;assert(service(&n,FB_ENTROPY,1,text,sizeof(text))==-EAGAIN&&strstr(text,"HTTPS"));entropy_pending=0;
    assert(!service(&n,FB_ENTROPY,0,text,sizeof(text))&&strstr(text,"ready"));
    const char cfg[]="version=1\nrtc_local=1\noffset_minutes=60\n";put(FB_ROOT "/system/settings/clock.cfg",cfg,sizeof(cfg)-1);
    assert(!service(&n,FB_CLOCK,1,text,sizeof(text))&&strstr(text,"RTC local"));
    /* A small real WAV goes through the production parser/pump and audio
     * service, never a blocking AUDIO_DRAIN or a kernel-generated tone. */
    unsigned char wav[48]={'R','I','F','F',40,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0x22,0x56,0,0,0x44,0xac,0,0,2,0,16,0,'d','a','t','a',4,0,0,0,0,0,1,0};
    struct sound_scheme scheme;sound_defaults(&scheme);char path[160],full[512];assert(!sound_path(&scheme,SOUND_STARTUP,path,sizeof(path)));snprintf(full,sizeof(full),"%s%s",FB_ROOT,path);put(full,wav,sizeof(wav));put(FB_ROOT "/dev/audio","",0);
    int r=service(&n,FB_SOUND,1,text,sizeof(text));for(unsigned i=0;i<10&&r==-EAGAIN;i++)r=service(&n,FB_SOUND,0,text,sizeof(text));assert(!r&&audio_calls);cancel_service(&n,FB_SOUND);assert(n.audio==-1&&!n.wav);
    assert(!service(&n,FB_GAMES,1,text,sizeof(text))&&strstr(text,"5 bundled"));
    /* Resume at the summary. A first-frame hardware pointer failure must
     * preserve the wizard; F10 during recovery is ignored, then accepted
     * after a complete software frame. The following tick records done. */
    const char summary[]="phase=installed\nfirstboot=pending\nstep=accel result=ok\nstep=sound result=ok\n"
        "step=network result=ok\nstep=games result=deferred\nstep=entropy result=ok\nstep=clock result=ok\n";
    put(FB_ROOT "/SYSTEM/SETUP.STATE",summary,sizeof(summary)-1);
    du_screen_init(&d,640,480);d.display=61;d.input=62;d.output=63;d.accel_generation=7;
    d.pixels=calloc(640*480,4);assert(d.pixels);d.accel=loop_accel;d.ops.present=loop_present;
    d.logon_session=1;d.pointer_position=loop_position;
    loop_desktop=&d;loop_move_fail=1;
    assert(!desk_firstboot(&d)&&!loop_move_fail&&loop_reads>=4&&loop_uploads);
    assert((d.v3_links_force&(DESK_LINKS_SCAN|DESK_LINKS_GAMES))==(DESK_LINKS_SCAN|DESK_LINKS_GAMES)&&!d.v3_links_next);
    assert(loop_pointer_reads==1&&loop_pointer_sets&&d.mouse_x==123&&d.mouse_y==234);
    char completed[512];
    assert(read_file(FB_ROOT "/SYSTEM/SETUP.STATE",completed,sizeof(completed))>0&&strstr(completed,"firstboot=done"));
    assert(!d.system_context&&!d.system_paint);desk_pointer_release(&d);free(d.pixels);
    puts("PASS native firstboot loop: failed hardware cursor, input gated, software recovery, Finish, persisted completion");
    /* Returning from the secure menu must yield the modal wizard before
     * Finish in the same input batch and preserve the normal session poll.
     * Cancel/unlock (NONE) also leaves incomplete setup pending. */
    const unsigned choices[]={LGN_ACT_LOGOFF,LGN_ACT_SHUTDOWN,LGN_ACT_RESTART,LGN_ACT_TASKMGR,LGN_ACT_NONE};
    loop_secure=1;session_id=9;
    for(unsigned i=0;i<sizeof(choices)/sizeof(*choices);i++){
        put(FB_ROOT "/SYSTEM/SETUP.STATE",summary,sizeof(summary)-1);
        du_screen_init(&d,640,480);d.display=61;d.input=62;d.output=63;d.accel_generation=7;
        d.pixels=calloc(640*480,4);assert(d.pixels);d.accel=loop_accel;d.ops.present=loop_present;
        d.logon_session=1;d.pointer_position=loop_position;
        loop_reads=loop_uploads=loop_pointer_reads=loop_pointer_sets=0;
        secure_action=choices[i];secure_queries=dispatched_action=0;
        assert(!desk_firstboot(&d));
        assert(d.logon_query&&loop_reads==2&&!d.system_paint&&!d.system_context);
        assert(loop_pointer_reads==2&&loop_pointer_sets&&d.mouse_x==123&&d.mouse_y==234);
        assert(read_file(FB_ROOT "/SYSTEM/SETUP.STATE",completed,sizeof(completed))>0);
        assert(strstr(completed,"firstboot=pending")&&!strstr(completed,"firstboot=done"));
        assert(!secure_queries&&!dispatched_action);
        desk_logon_poll(&d);
        assert(!d.logon_query&&secure_queries==1&&dispatched_action==secure_action);
        desk_logon_poll(&d);assert(secure_queries==1);
        desk_pointer_release(&d);free(d.pixels);
    }
    assert(domain_spills==1);   /* one domain query submitted by the first session poll, still pending */
    puts("PASS native firstboot secure RESYNC: Log Off, Shut Down, Restart, Task Manager, cancel; session poll once, pending setup, scene cleanup");
    puts("PASS native firstboot: fsync failures, registry status/keyed retry request, real WAV/audio, network, entropy, RTC, games");
    return 0;
}
