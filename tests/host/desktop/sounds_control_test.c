/* SPDX-License-Identifier: MIT */
#include "control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static char saved[SOUND_TEXT_MAX]; static size_t saved_n; static unsigned request; static int arg, failed_save;
static unsigned sound_reloads,settings_reloads;
static int load(void *c,char *text,size_t cap,size_t *n) { (void)c;assert(saved_n<cap);memcpy(text,saved,saved_n);*n=saved_n;return 0; }
static int save(void *c,const char *text,size_t n) { (void)c;if(failed_save)return -1;memcpy(saved,text,n);saved_n=n;return 0; }
static int apply(void *c,unsigned r,int v,int m)
{
    (void)c;(void)m;request=r;arg=v;
    sound_reloads+=r==DESK_SETTINGS_SOUND_RELOAD;
    settings_reloads+=r==DESK_SETTINGS_RELOAD;
    return 0;
}
static int master_level=70, master_mute;
static int mixer(void *c,int *v,int *m) { (void)c;*v=master_level;*m=master_mute;return 0; }
static unsigned sound_event_seen;
static struct ciuki_audio_diagnostics diag;
static int diag_error;
static int diagnostics(void *c,struct ciuki_audio_diagnostics *out)
{ (void)c;*out=diag;return diag_error; }
static void sound_event(void *ctx,unsigned e) { (void)ctx;sound_event_seen=e; }
static struct du_widget *find(struct du_ui *u,const char *text)
{ for(unsigned i=0;i<u->count;i++) if(!strcmp(u->widgets[i].text,text))return &u->widgets[i];assert(0);return NULL; }
/* Legacy sound/device field checks commit explicitly; the preferences fixture
 * checks that edits remain staged until this action. */
static void commit_preferences(struct du_ui *u)
{
    struct du_event e={.type=DU_EV_ACTIVATE,.id=CP_APPLY}; u->event(u,&e,u->user);
}
static struct sound_scheme named;
static int have_named, validate_error;
static int validate(void *c,const char *path) { (void)c; assert(path[0]=='/'); return validate_error; }
static int schemes(void *c,char names[][SOUND_SCHEME_NAME],unsigned count)
{ (void)c; assert(count>0); if(have_named) strcpy(names[0],"Arcade"); return have_named; }
static int scheme(void *c,unsigned op,const char *name,struct sound_scheme *s)
{
    (void)c; if(strcmp(name,"Arcade")) return -1;
    if(op==SOUND_SCHEME_SAVE) { named=*s; have_named=1; }
    else if(op==SOUND_SCHEME_LOAD) { if(!have_named)return -1; *s=named; }
    else have_named=0;
    return 0;
}
static unsigned mm_open;
static unsigned cd_volume=75, recording_volume[4]={100,100,100,100};
static int recording_error;
static int cd_line(void *ctx,struct ciuki_mixer_line *line,int set) {
    (void)ctx;
    if (line->recording) {
        unsigned source=line->line==CIUKI_MIXER_MIC ? 0 : line->line==CIUKI_MIXER_LINE ? 1 : line->line==CIUKI_MIXER_CD ? 2 : 3;
        if (set) { if (recording_error) return -1; recording_volume[source]=line->left; }
        else { line->available=1; line->left=line->right=recording_volume[source]; }
        return 0;
    }
    assert(line->line==CIUKI_MIXER_CD);
    if (set) cd_volume=line->left;
    else { line->available=1; line->left=line->right=cd_volume; }
    return 0;
}
static int multimedia(void *c,unsigned which) { (void)c; mm_open=which+1; return 0; }
/* Authored reply from the same private manager service used by the real
 * panel. Completion stays pending until explicitly published by the peer. */
static struct cpc_request codec_request;
static int codec_pending,codec_ready;
static int codec_begin(void *ctx,const struct cpc_request *q)
{ (void)ctx;assert(!codec_pending && q->version==1 && q->operation==CPC_LIST && q->serial);codec_request=*q;codec_pending=1;codec_ready=0;return 0; }
static int codec_poll(void *ctx,struct cpc_result *out)
{
    (void)ctx;if(!codec_pending || !codec_ready)return 0;codec_pending=0;
    memset(out,0,sizeof(*out));out->count=3;
    out->rows[0]=(struct cpc_row){.version=1,.serial=codec_request.serial,.count=3,.kind=CPC_AUDIO,.handler=49,.flags=CPC_BUILTIN,.name="GSM 6.10",.path="msgsm32.acm"};
    out->rows[1]=(struct cpc_row){.version=1,.serial=codec_request.serial,.count=3,.kind=CPC_VIDEO,.handler=0x64697663,.flags=CPC_BUILTIN,.name="Cinepak",.path="iccvid.dll"};
    out->rows[2]=(struct cpc_row){.version=1,.serial=codec_request.serial,.count=3,.kind=CPC_AUDIO,.identity=77,.flags=CPC_CONFIGURABLE,.alias="msacm.fixture",.name="Authored external codec",.path="C:\\Codecs\\fixture.acm"};
    return 1;
}
static int capture_caps(void *c,struct ciuki_audio_capture *out)
{ (void)c; out->available=1; return 0; }
static char desktop_saved[CFG_TEXT_MAX]; static size_t desktop_n;
static int load_desktop(void *ctx,char *text,size_t cap,size_t *n)
{ (void)ctx; assert(desktop_n<cap); memcpy(text,desktop_saved,desktop_n); *n=desktop_n; return 0; }
static int save_desktop(void *ctx,const char *text,size_t n)
{ (void)ctx; assert(n<sizeof(desktop_saved)); memcpy(desktop_saved,text,n); desktop_n=n; return 0; }
static unsigned endpoint_limit=2;
static unsigned midi_limit=1;
static int endpoint(void *ctx,struct ciuki_audio_endpoint *ep)
{
    (void)ctx;
    if (ep->role>2 || ep->index>=(ep->role==2 ? midi_limit : endpoint_limit)) return -1;
    ep->identity=100+ep->role*10+ep->index; ep->source=ep->index;
    ep->selected=!ep->index; ep->flags=ep->role==1 ? CIUKI_ENDPOINT_GAIN : 0;
    snprintf(ep->name,sizeof(ep->name),"Fake %s %c",ep->role==0 ? "playback" : ep->role==1 ? "capture" : "MIDI",'A'+ep->index);
    return 0;
}
static int pad(void *ctx) { (void)ctx; return 1; }
static void mm_frame(struct du_ui *u,const uint32_t *pixels,const char *path,const char *suffix)
{
    char name[1024];snprintf(name,sizeof(name),"%s.%s",path,suffix);du_render(u);
    FILE *f=fopen(name,"wb");assert(f && fwrite(pixels,4,CP_WIDTH*CP_HEIGHT,f)==CP_WIDTH*CP_HEIGHT);fclose(f);
}
int main(int argc,char **argv)
{
    assert(argc==2); static struct cp_app a; static struct du_ui u; static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
    strcpy(saved,"enabled=1\nerror=custom.wav\n");saved_n=strlen(saved);
    a.host=(struct cp_host){.load=load_desktop,.save=save_desktop,.audio_endpoint=endpoint,.touchpad_query=pad,.mixer=mixer,.apply=apply,.load_sounds=load,.save_sounds=save,.audio_diagnostics=diagnostics,.sound_validate=validate,.sound_schemes=schemes,.sound_scheme=scheme,.multimedia_open=multimedia,.capture_caps=capture_caps,.audio_line=cd_line,.codec_begin=codec_begin,.codec_poll=codec_poll};
    diag=(struct ciuki_audio_diagnostics){.version=1,.size=64,.codec_id=0x43525931,.controller=0x80862485,
        .flags=CIUKI_AUDIO_DIAG_READY,.irq_line=11,.fetched_frames=10,.irqs=1,.power=15,.master=0x0404,.pcm=0x0808,.rate=48000};
    du_init(&u,pixels,CP_WIDTH,CP_HEIGHT);u.focused_window=1;assert(!cp_attach(&a,&u,CP_SOUNDS));
    assert(!strcmp(a.sounds.file[SOUND_ERROR],"custom.wav"));
    master_level=21;master_mute=1;cp_tick(&a);assert(a.volume==21&&a.muted&&u.dirty);
    u.capture=0;master_level=50;cp_tick(&a);assert(a.volume==21); /* do not fight slider capture */
    u.capture=-1;master_level=70;master_mute=0;cp_tick(&a);assert(a.volume==70&&!a.muted);
    struct du_widget *list=NULL;for(unsigned i=0;i<u.count;i++)if(u.widgets[i].items==a.sound_items)list=&u.widgets[i];
    assert(list && !list->hidden && list->count==SOUND_EVENTS && list->column_count==2);
    struct du_event ev={.type=DU_EV_SELECT,.id=list->id,.index=SOUND_ERROR};u.event(&u,&ev,u.user);
    assert(a.sound_selected==SOUND_ERROR);
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"Preview")->id};u.event(&u,&ev,u.user);
    assert(request==DESK_SETTINGS_SOUND_TEST && arg==SOUND_ERROR);
    ev.id=find(&u,"Test audio hardware")->id;u.event(&u,&ev,u.user);assert(request==DESK_SETTINGS_AUDIO_TEST && a.audio_testing);
    assert(find(&u,"Test audio hardware")->disabled);
    diag.fetched_frames+=48000;diag.irqs+=187;cp_audio_result(&a,0);assert(!a.audio_testing);
    assert(strstr(u.dialog.text,"Codec: 43525931") && strstr(u.dialog.text,"DMA advanced: yes (48000 frames)") && strstr(u.dialog.text,"IRQs received: yes (187, line 11)"));
    du_dialog_close(&u);
    ev.id=find(&u,"Test audio hardware")->id;u.event(&u,&ev,u.user);cp_audio_result(&a,-5);
    assert(strstr(u.dialog.text,"DMA advanced: no (0 frames)") && strstr(u.dialog.text,"IRQs received: no (0, line 11)"));
    du_dialog_close(&u);
    diag.flags=CIUKI_AUDIO_DIAG_QUARANTINE;diag.last_error=-110;cp_audio_result(&a,-5);
    assert(strstr(u.dialog.text,"Kernel error: -110") && strstr(u.dialog.text,"unavailable, quarantined"));du_dialog_close(&u);
    diag_error=-19;cp_audio_result(&a,-19);assert(strstr(u.dialog.text,"diagnostics unavailable (error -19)"));du_dialog_close(&u);
    diag_error=0;diag.flags=CIUKI_AUDIO_DIAG_READY;diag.last_error=0;
    ev=(struct du_event){.type=DU_EV_CHANGE,.id=find(&u,"Play system sounds")->id};u.event(&u,&ev,u.user);
    unsigned sound_before=sound_reloads,settings_before=settings_reloads;
    commit_preferences(&u);
    assert(!a.sounds.enabled && sound_reloads==sound_before+1 && settings_reloads==settings_before+1 && request==DESK_SETTINGS_RELOAD);
    struct sound_scheme scheme;sound_defaults(&scheme);assert(!sound_parse(&scheme,saved,saved_n));
    assert(!scheme.enabled && !strcmp(scheme.file[SOUND_ERROR],"custom.wav"));
    struct du_widget *schemes = NULL, *ui_volume = NULL;
    for (unsigned i=0;i<u.count;i++) {
        if (u.widgets[i].items==a.scheme_items) schemes=&u.widgets[i];
        if (u.widgets[i].kind==DU_TRACKBAR && u.widgets[i].box.x==270) ui_volume=&u.widgets[i];
    }
    assert(schemes && ui_volume);
    ev=(struct du_event){.type=DU_EV_SELECT,.id=schemes->id,.index=0};u.event(&u,&ev,u.user);
    assert(a.sounds.enabled && !strcmp(a.sounds.file[SOUND_ERROR],"error.wav"));
    ev.index=1;u.event(&u,&ev,u.user);assert(!a.sounds.enabled && schemes->active==1);
    ev=(struct du_event){.type=DU_EV_CHANGE,.id=ui_volume->id,.index=35};u.event(&u,&ev,u.user);
    sound_before=sound_reloads; settings_before=settings_reloads;
    commit_preferences(&u);
    assert(a.sounds.volume==35 && a.volume==70 && sound_reloads==sound_before+1 && settings_reloads==settings_before+1 && request==DESK_SETTINGS_RELOAD);
    sound_defaults(&scheme);assert(!sound_parse(&scheme,saved,saved_n));assert(scheme.volume==35 && !scheme.enabled);
    failed_save=1;u.event(&u,&ev,u.user);assert(!a.sounds.enabled);failed_save=0;
    ev=(struct du_event){.type=DU_EV_SELECT,.id=schemes->id,.index=0};u.event(&u,&ev,u.user);
    cp_audio_result(&a,0);
    du_dialog_close(&u);
    du_render(&u);FILE *f=fopen(argv[1],"wb");assert(f && fwrite(pixels,4,CP_WIDTH*CP_HEIGHT,f)==CP_WIDTH*CP_HEIGHT);fclose(f);
    u.sound=sound_event;
    du_message(&u,100,"Error","Error",DU_DLG_ICON_ERROR,NULL,0,0,0);assert(sound_event_seen==SOUND_ERROR);du_dialog_close(&u);
    du_message(&u,101,"Info","Info",DU_DLG_ICON_INFO,NULL,0,0,0);assert(sound_event_seen==SOUND_INFORMATION);du_dialog_close(&u);
    du_message(&u,102,"Question","Question",DU_DLG_ICON_QUESTION,NULL,0,0,0);assert(sound_event_seen==SOUND_QUESTION);du_dialog_close(&u);
    static const struct du_menu_item menu[]={{.label="Select",.id=500}};
    du_popup(&u,menu,1,20,20,1);assert(sound_event_seen==SOUND_MENU_OPEN);du_menu_close(&u);
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"Browse...")->id}; u.event(&u,&ev,u.user);
    assert(u.dialog.kind==DU_DLG_OPEN); int browse=u.dialog.id; du_dialog_close(&u);
    ev=(struct du_event){.type=DU_EV_DIALOG,.id=browse,.index=0,.text="/Documents/My Sound.WAV"};
    validate_error=-1; u.event(&u,&ev,u.user); assert(!strcmp(a.sounds.file[SOUND_ERROR],"error.wav"));
    validate_error=0; u.event(&u,&ev,u.user); assert(!strcmp(a.sounds.file[SOUND_ERROR],ev.text));
    failed_save=1; ev.text="/Documents/Other.wav"; u.event(&u,&ev,u.user);
    assert(!strcmp(a.sounds.file[SOUND_ERROR],"/Documents/Other.wav"));
    commit_preferences(&u); assert(!strcmp(a.sounds.file[SOUND_ERROR],"/Documents/Other.wav")); failed_save=0;
    ev.text="/Documents/My Sound.WAV"; u.event(&u,&ev,u.user); commit_preferences(&u);
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"Save As...")->id};u.event(&u,&ev,u.user);
    assert(u.dialog.kind==DU_DLG_INPUT); int save_id=u.dialog.id;du_dialog_close(&u);
    ev=(struct du_event){.type=DU_EV_DIALOG,.id=save_id,.index=0,.text="Arcade"};u.event(&u,&ev,u.user);
    assert(have_named && a.sound_name_count==1 && !strcmp(a.sound_named,"Arcade"));
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"None")->id};u.event(&u,&ev,u.user);
    assert(!a.sounds.file[SOUND_ERROR][0] && !a.sound_named[0]);
    schemes=NULL;for(unsigned i=0;i<u.count;i++)if(u.widgets[i].items==a.scheme_items)schemes=&u.widgets[i];assert(schemes);
    ev=(struct du_event){.type=DU_EV_SELECT,.id=schemes->id,.index=3};u.event(&u,&ev,u.user);
    assert(!strcmp(a.sounds.file[SOUND_ERROR],"/Documents/My Sound.WAV"));
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"Delete")->id};u.event(&u,&ev,u.user);
    assert(!have_named && !a.sound_name_count && !strcmp(a.sounds.file[SOUND_ERROR],"/Documents/My Sound.WAV"));
    cp_open(&a,CP_MULTIMEDIA); assert(cp_page_index("multimedia")==CP_MULTIMEDIA);
    assert(find(&u,"Preferred recording:"));
    mm_frame(&u,pixels,argv[1],"multimedia");
    /* fx-midicustom: like Windows 98 the Audio tab offers playback and recording
     * only; the MIDI output is the MIDI tab's Single instrument choice. */
    assert(a.endpoint_count[0]==2 && a.endpoint_count[1]==2);
    struct du_widget *capture_combo=NULL,*playback_combo=NULL,*gain=NULL;
    for (unsigned i=0;i<u.count;i++) {
        struct du_widget *w=&u.widgets[i];
        if (w->items==a.endpoint_items[0]) playback_combo=w;
        if (w->items==a.endpoint_items[1]) capture_combo=w;
        assert(w->items!=a.endpoint_items[2]);   /* no competing preferred-MIDI selector */
        if (w->kind==DU_TRACKBAR && !gain) gain=w;
    }
    assert(capture_combo && playback_combo && gain && !capture_combo->disabled);
    unsigned capture_id=capture_combo->id, playback_id=playback_combo->id, gain_id=gain->id;
    struct du_widget *tabs=NULL;
    for (unsigned i=0;i<u.count;i++) if (u.widgets[i].kind==DU_TABS) tabs=&u.widgets[i];
    assert(tabs && tabs->count==3 && tabs->active==0);
    int tabs_id=tabs->id;
    midi_limit=2;
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"MIDI settings...")->id};u.event(&u,&ev,u.user);
    assert(a.sf_active==1 && find(&u,"Single instrument") && find(&u,"Custom configuration"));
    struct du_widget *midi_combo=NULL;
    for (unsigned i=0;i<u.count;i++) if (u.widgets[i].items==a.mc_devices) midi_combo=&u.widgets[i];
    assert(midi_combo && !midi_combo->disabled && a.mc_outputs>=3 && a.mc_detected==1);
    assert(!strcmp(a.mc_labels[0],"CiukiOS Wavetable Synth") && !strcmp(a.mc_labels[1],"FM synthesizer") &&
           !strcmp(a.mc_labels[2],"Fake MIDI B"));   /* the detected external port; MIDI A is the synth itself */
    mm_frame(&u,pixels,argv[1],"midi");
    midi_limit=1;
    ev=(struct du_event){.type=DU_EV_SELECT,.id=tabs_id,.index=0};u.event(&u,&ev,u.user);
    assert(!a.sf_active && find(&u,"MIDI settings..."));
    mm_frame(&u,pixels,argv[1],"multimedia");
    ev=(struct du_event){.type=DU_EV_SELECT,.id=capture_id,.index=1};u.event(&u,&ev,u.user);
    commit_preferences(&u); assert(a.cfg.audio_preferred[1]==111 && request==DESK_SETTINGS_RELOAD);
    ev=(struct du_event){.type=DU_EV_CHANGE,.id=gain_id,.index=27};u.event(&u,&ev,u.user);
    commit_preferences(&u); assert(recording_volume[1]==27 && recording_volume[0]==100);
    recording_error=1; ev.index=11; u.event(&u,&ev,u.user);
    commit_preferences(&u); assert(recording_volume[1]==27); recording_error=0;
    ev=(struct du_event){.type=DU_EV_SELECT,.id=playback_id,.index=1};u.event(&u,&ev,u.user); commit_preferences(&u);
    struct ciuki_settings profile;cfg_defaults(&profile); assert(!cfg_parse(&profile,desktop_saved,desktop_n));
    assert(profile.audio_preferred[0]==101 && profile.audio_preferred[1]==111);
    desktop_saved[desktop_n]=0; assert(!strstr(desktop_saved,"recording_gain"));
    /* Volume Control changed the live level; reopening reads that same level. */
    recording_volume[1]=40; cp_tick(&a);
    assert(du_get(&u,(int)gain_id)->value==40);
    cp_open(&a,CP_MULTIMEDIA);
    for (unsigned i=0;i<u.count;i++) if (u.widgets[i].id==(int)gain_id) assert(u.widgets[i].value==40);
    const char *obsolete="recording_gain_mic=100\nrecording_gain_line=99\n";
    assert(!cfg_parse(&profile,obsolete,strlen(obsolete)));
    char cleaned[CFG_TEXT_MAX]; assert(cfg_format(&profile,cleaned,sizeof(cleaned)));
    assert(!strstr(cleaned,"recording_gain"));
    /* An unavailable preference falls back without overwriting the identity. */
    endpoint_limit=1; cp_device_refresh(&a);
    assert(a.endpoint_count[0]==1 && a.endpoint_selected[0]==0 && a.cfg.audio_preferred[0]==101);
    endpoint_limit=0; cp_device_refresh(&a);
    assert(!a.endpoint_count[0] && !a.endpoint_count[1] && find(&u,"No available device"));
    assert(du_get(&u,capture_id)->kind==DU_LABEL && du_get(&u,gain_id)->disabled);
    endpoint_limit=2; cp_device_refresh(&a); assert(a.endpoint_selected[0]==1);

    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"Sound Recorder")->id};u.event(&u,&ev,u.user);assert(mm_open==2);
    struct du_widget *cd_slider=NULL;
    for (unsigned i=0;i<u.count;i++) if (u.widgets[i].kind==DU_TRACKBAR) cd_slider=&u.widgets[i];
    assert(cd_slider && !cd_slider->disabled && cd_slider->value==75);
    cd_slider->value=40; ev=(struct du_event){.type=DU_EV_CHANGE,.id=cd_slider->id};u.event(&u,&ev,u.user);commit_preferences(&u);assert(cd_volume==40);
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(&u,"Advanced...")->id};u.event(&u,&ev,u.user);
    assert(strstr(u.dialog.text,"Playback:") && strstr(u.dialog.text,"(preferred)"));
    int advanced=u.dialog.id;du_dialog_close(&u);
    ev=(struct du_event){.type=DU_EV_DIALOG,.id=advanced,.index=1};u.event(&u,&ev,u.user);
    assert(a.codec_open && a.codec_busy && codec_pending && !u.dialog.kind);
    cp_jobs_poll(&a);assert(a.codec_busy && !a.codec_catalog.count);
    codec_ready=1;cp_jobs_poll(&a);
    struct du_widget *codecs=du_get(&u,9400);
    assert(!a.codec_busy && codecs && codecs->kind==DU_LISTVIEW && codecs->count==3);
    assert(!strcmp(codecs->items[0].text[0],"GSM 6.10") && !strcmp(codecs->items[1].text[0],"Cinepak"));
    assert(du_get(&u,9402)->disabled && du_get(&u,9404)->disabled); /* retained system codecs */
    ev=(struct du_event){.type=DU_EV_SELECT,.id=9400,.index=2};u.event(&u,&ev,u.user);
    assert(a.codec_selected==2 && !du_get(&u,9402)->disabled && !du_get(&u,9404)->disabled);
    mm_frame(&u,pixels,argv[1],"codecs");
    ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=9401};u.event(&u,&ev,u.user);
    assert(strstr(u.dialog.text,"Authored external codec") && strstr(u.dialog.text,"msacm.fixture") && strstr(u.dialog.text,"fixture.acm"));du_dialog_close(&u);
    cp_open(&a,CP_MOUSE);
    ev=(struct du_event){.type=DU_EV_CHANGE,.id=find(&u,"Touchpad tapping")->id,.index=0};u.event(&u,&ev,u.user);
    ev=(struct du_event){.type=DU_EV_CHANGE,.id=find(&u,"Touchpad scrolling")->id,.index=0};u.event(&u,&ev,u.user);
    commit_preferences(&u); cfg_defaults(&profile); assert(!cfg_parse(&profile,desktop_saved,desktop_n));
    assert(!profile.touchpad_tapping && !profile.touchpad_scrolling && profile.audio_preferred[1]==111);
    /* Another profile starts with independent choices and gain values. */
    struct ciuki_settings other; cfg_defaults(&other);
    assert(other.touchpad_tapping && other.touchpad_scrolling && !other.audio_preferred[1]);
    const char *bad="touchpad_tapping=2\ntouchpad_scrolling=-1\naudio_capture=2147483648\nrecording_gain_line=101\n";
    assert(cfg_parse(&other,bad,strlen(bad))==4 && other.touchpad_tapping && other.touchpad_scrolling && !other.audio_preferred[1]);
    cp_detach(&a);puts("PASS Sounds page: events/assignments, preview, hardware request, enable persistence/failure, render");
}
