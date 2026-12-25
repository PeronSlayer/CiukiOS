#include "../desktop/present_stub.h"
#include "../desktop/tabnav_walk.h"
/* fx-l10n control lane: every Control Panel page and tab rendered in the
 * session language, with the layout_audit.h text-fit audit.
 * usage: control_l10n portrait.xrgb [out-folder]
 * Host review harness (docs/validation/fx-l10n-cp.md); never guest evidence.
 * SPDX-License-Identifier: MIT */
#include "control.h"
#include "display_fixture.h"
#include "layout_audit.h"
#include "../../../apps/libdeskui/internal.h"   /* du_dir_reader_test */
#include <ciuki/intl.h>   /* ciuki_intl_language for the optional fx-cpfunc control audit */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char saved[CFG_TEXT_MAX]; static size_t saved_n;
static int load(void *c, char *t, size_t s, size_t *n) { (void)c; if (!saved_n || saved_n > s) { errno = saved_n ? EFBIG : ENOENT; return -1; } memcpy(t, saved, saved_n); *n = saved_n; return 0; }
static int save(void *c, const char *t, size_t n) { (void)c; if (n > sizeof(saved)) return -1; memcpy(saved, t, n); saved_n = n; return 0; }
static int mixer(void *c, int *v, int *m) { (void)c; *v = 70; *m = 0; return 0; }
static int apply(void *c, unsigned r, int v, int m) { (void)c; (void)r; (void)v; (void)m; return 0; }
/* fx-rtfm round 4: the Open dialogs of the page actions (Browse..., Install..., Create Shortcut) read this fake root
 * instead of the workstation's own "/", so their frames do not depend on the host: "/" holds CiukiOS's top folders
 * and one file, every other folder is absent (as the guest paths /system/cursors, /System/Win32 and C:\Documents
 * are on the host), so a dialog falls back to "/" as before. */
static const struct du_file_entry fake_root[] = {
    {"Documents", 1, 0, DU_FILE_ATTR_KNOWN}, {"Programs", 1, 0, DU_FILE_ATTR_KNOWN}, {"System", 1, 0, DU_FILE_ATTR_KNOWN},
    {"Windows", 1, 0, DU_FILE_ATTR_KNOWN}, {"readme.txt", 0, 1024, DU_FILE_ATTR_KNOWN}};
static unsigned fake_root_at;
static void *fake_root_open(const char *path, int *error)
{
    if (strcmp(path, "/")) { *error = -ENOENT; return NULL; }
    fake_root_at = 0; return &fake_root_at;
}
static int fake_root_next(void *dir, struct du_file_entry *out)
{
    unsigned *at = dir;
    if (*at >= sizeof(fake_root) / sizeof(*fake_root)) return 0;
    *out = fake_root[(*at)++]; return 1;
}
static void fake_root_close(void *dir) { (void)dir; }
static const struct du_dir_reader fake_root_reader = {fake_root_open, fake_root_next, fake_root_close};
static uint64_t now(void *c) { (void)c; return 1791763200ull + 20 * 3600 + 46 * 60 + 12; }
static int display(void *c, struct ciuki_display_info *d) { (void)c; display_fixture(d); return 0; }
static int midi_save_enabled,midi_save_pending;
static struct mc_config midi_saved;
static int sf_begin(void *c,const struct cp_sf_request *q)
{
    (void)c;if(midi_save_enabled && q->action==CP_MC_SAVE){midi_saved=q->mapper;midi_save_pending=1;return 0;}
    return -ENOSYS;
}
static int sf_poll(void *ctx,struct cp_sf_view *v)
{(void)ctx;if(!midi_save_pending)return 0;midi_save_pending=0;v->mapper=midi_saved;v->error=0;return 1;}
static int midi_endpoint(void *ctx,struct ciuki_audio_endpoint *q)
{
    (void)ctx;if(q->role!=CIUKI_ENDPOINT_MIDI || q->index>1)return -ENOENT;
    q->identity=q->index ? 100 : 99;q->source=q->index;
    snprintf(q->name,sizeof(q->name),"%s",q->index ? "MPU-401 UART" : "CiukiOS Wavetable Synth");return 0;
}
static const char *const pages[] = {"home", "display", "mouse", "keyboard", "sounds", "datetime", "system", "devices", "drivers",
    "network", "power", "adapter", "fonts", "autoplay", "programs", "joystick", "multimedia", "users", "passwords", "regional",
    "internet", "addhw", "access", "taskbar", "modems", "telephony", "notifications", "themes", "effects", "desktop-web", "printers"
#ifndef CIUKI_CPUI_BASELINE_BUILD
    , "performance", "default-programs", "accwiz"
#endif
};
static uint32_t portrait[256 * 256], pixels[1024 * 768];
static struct cp_app a; static struct du_ui u;
static int account_read;
static int account_capacity;
static int account_nopassword, account_safe_boot;   /* fx-uipolish frames */
static struct cpa_request submitted;
static int safe_mode(void *ctx) { (void)ctx; return account_safe_boot; }
static int accounts_begin(void *ctx, const struct cpa_request *q)
{ (void)ctx; submitted=*q; account_read=1; return 0; }
static int accounts_poll(void *ctx, struct cpa_view *v, int *error)
{
    (void)ctx;if(!account_read)return 0;account_read=0;*error=0;
    *v=(struct cpa_view){.valid=1,.self_admin=1,.self_uid=1001,.count=5,.generation=1,
        .records={{.uid=500,.flags=CPA_ADMIN|CPA_ENABLED,.name="CiukiAdministrator"},
                  {.uid=1001,.flags=CPA_ADMIN|CPA_ENABLED,.name="CiukiUser"},
                  {.uid=501,.groups=4,.name="Guest"},
                  {.uid=1002,.flags=CPA_ENABLED,.name="Amministrazione_Ufficio2"},
                  {.uid=1003,.flags=CPA_ADMIN|CPA_ENABLED,.name="AdministratorTwo"}}};
    if(account_nopassword) v->records[2].flags=CPA_NO_PASSWORD;   /* fx-uipolish: Guest without any password */
    if(account_capacity) {
        v->count=CPA_MAX;
        for(unsigned i=5;i<CPA_MAX;i++) {
            v->records[i]=(struct cpa_record){.uid=1100+i,.flags=i&1 ? CPA_ENABLED : 0};
            snprintf(v->records[i].name,CPA_NAME,"FixtureUser%u",i);
        }
    }
    return 1;
}
static int network_begin(void *ctx, const struct ciuki_network_admin2 *q) { (void)ctx;(void)q;return -ENOSYS; }
static int provider_begin(void *ctx, const struct cp_provider_request *q) { (void)ctx;(void)q;return -ENOSYS; }
/* Exercise the production modal input route, including its secret canvas. */
#ifndef CIUKI_LAYOUT_BASELINE
static void key(unsigned code)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(uint16_t)code,.value=1};du_input(&u,&e);
    e.value=0;du_input(&u,&e);
}
#endif
static const struct du_widget *tabs_widget(void)
{
    for (unsigned i = 0; i < u.count; i++)
        if (u.widgets[i].kind == DU_TABS && !u.widgets[i].hidden && u.widgets[i].count > 1) return &u.widgets[i];
    return NULL;
}
/* fx-cpfunc gate (CiukiOS design language, principle 4): a push button never carries a setting's state
 * in its caption ("[X] Animate menus", "Mute: Off", "Grassetto: si"). Same predicate as the fx-w98ui
 * STATE review in cpui_review.h, enforced here as a model finding in both languages and schemes. */
#ifndef CIUKI_CPUI   /* with CIUKI_CPUI, cpui_review.h runs the same rule */
static int cpfunc_state_caption(const char *t)
{
    if (!t || !t[0]) return 0;
    if (t[0]=='[' && (t[1]==' ' || t[1]=='X' || t[1]=='x') && t[2]==']') return 1;
    static const char *const states[]={": On",": Off",": Yes",": No",": S\xc3\xac",": s\xc3\xac",": no",": Attivato",": Disattivato"};
    size_t n=strlen(t);
    for (unsigned k=0;k<sizeof(states)/sizeof(*states);k++) {
        size_t m=strlen(states[k]);
        if (n>m && !strcmp(t+n-m,states[k])) return 1;
    }
    return 0;
}
static unsigned cpfunc_state_buttons(const struct du_widget *items, unsigned count, const char *name)
{
    unsigned found=0;
    for (unsigned i=0;i<count;i++) {
        const struct du_widget *w=&items[i];
        if (w->hidden || w->kind!=DU_BUTTON || !cpfunc_state_caption(w->text)) continue;
        printf("MODEL %s control:state-button %d %d 0 0 id=%d %s\n",name,w->box.x,w->box.y,w->id,w->text); found++;
    }
    return found;
}
#endif
static unsigned frame(const char *folder, const char *name)
{
#if defined(CIUKI_CPUI) && !defined(CIUKI_CPUI_BASELINE_BUILD)
    cpui_title=cp_window_title(&a);
#endif
    la_prepare();
    u.dirty = 1; du_render(&u);
    la_save(folder, name, pixels, u.canvas.width, u.canvas.height);
    tabnav_walk(&u,name);
    unsigned issues=la_audit(&u, name, CP_WIDTH);
#ifndef CIUKI_CPUI   /* under CIUKI_CPUI the same rule runs in cpui_review.h as a MODEL finding */
    issues+=cpfunc_state_buttons(u.widgets,u.count,name);
    if (u.dialog.kind) issues+=cpfunc_state_buttons(u.dialog.items,u.dialog.count,name);
#endif
    /* Optional per-control audit for fx-cpfunc. This records observed model
     * state, not a claim that a missing host service performed an operation. */
    const char *audit=getenv("CIUKI_CP_CONTROL_AUDIT");
    if(audit && ciuki_intl_language()==CIUKI_LANG_EN &&
        (!getenv("CIUKI_CPUI_SCHEME") || !strcmp(getenv("CIUKI_CPUI_SCHEME"),"Ciuki Blue"))) {
        FILE *out=fopen(audit,"a"); assert(out);
        for(unsigned k=0;k<u.count;k++) {
            const struct du_widget *w=&u.widgets[k];
            if(w->hidden || w->kind==DU_LABEL || w->kind==DU_GROUP || w->kind==DU_STATUS) continue;
            char label[sizeof(w->text)]; snprintf(label,sizeof(label),"%s",w->text);
            for(char *p=label;*p;p++) if(*p=='\n' || *p=='\r' || *p=='\t') *p=' ';
            fprintf(out,"%s\t%d\t%d\t%d\t%s\t%s\n",name,a.page,w->id,w->kind,w->disabled ? "disabled" : "enabled",label);
        }
        assert(!fclose(out));
    }
#ifdef CIUKI_CPUI
    cpui_dialog_pages(&u,folder,name,pixels);
#endif
    return issues;
}
#ifdef CIUKI_CPUI
#include "control_geometry.inc"
#endif
/* Probe every visible page action from a fresh copy of that page/tab. All
 * host writes are the in-memory save() above; external services are absent.
 * This covers owned forms and the older panels which replace the page body. */
static void page_actions(const char *folder, int page, unsigned tab, const char *base)
{
    int ids[DU_WIDGETS];unsigned n=0;
    for(unsigned i=0;i<u.count;i++) {
        const struct du_widget *w=&u.widgets[i];
        if(w->kind==DU_BUTTON && !w->hidden && !w->disabled && w->id!=2 && w->id!=100 &&
           w->id!=CP_OK && w->id!=CP_CANCEL && w->id!=CP_APPLY)ids[n++]=w->id;
    }
    for(unsigned i=0;i<n;i++) {
        cp_open(&a,page);
        const struct du_widget *t=tabs_widget();
        if(tab && t)du_post(&u,DU_EV_SELECT,t->id,(int)tab);
        struct du_widget *w=du_get(&u,ids[i]);
        if(!w || w->hidden || w->disabled)continue;
        du_post(&u,DU_EV_ACTIVATE,w->id,0);
        char name[96];snprintf(name,sizeof(name),"%s-action%d",base,ids[i]);frame(folder,name);
        du_dialog_close_all(&u);
    }
    cp_open(&a,page);
    const struct du_widget *t=tabs_widget();
    if(tab && t)du_post(&u,DU_EV_SELECT,t->id,(int)tab);
}
#if defined(CIUKI_CPUI) && !defined(CIUKI_CPUI_BASELINE_BUILD)
/* fx-powerdisp: a laptop on batteries with a settable or a read-only
 * backlight, so the audit covers the Power Schemes brightness rows and
 * Display Settings' Brightness... button. */
static struct ciuki_backlight audit_backlight;
static int audit_power(void *ctx, struct ciuki_power_status *p)
{
    (void)ctx; memset(p,0xff,sizeof(*p)); p->version=CIUKI_POWER_VERSION; p->size=sizeof(*p);
    p->provider=CIUKI_POWER_PROVIDER_APM; p->ownership=CIUKI_POWER_OWNED; p->error=0; p->reserved=0;
    p->ac_online=0; p->battery_count=1; p->zone_count=0;
    p->batteries[0].id=1; p->batteries[0].present=1; p->batteries[0].unit=CIUKI_POWER_UNIT_PERCENT;
    p->batteries[0].full=100; p->batteries[0].remaining=75; p->batteries[0].seconds=5400; p->batteries[0].state=1; return 0;
}
static int audit_backlight_get(void *ctx, struct ciuki_backlight *b) { (void)ctx; *b=audit_backlight; return 0; }
static int audit_applet(void *ctx, int page) { (void)ctx; (void)page; return 0; }
#endif
int main(int argc, char **argv)
{
    assert(argc >= 2);
    const char *folder = argc > 2 ? argv[2] : NULL;
    FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256); fclose(f);
    du_dir_reader_test = &fake_root_reader;
    unsigned frames = 0, issues = 0;
    for (unsigned p = 0; p < sizeof(pages) / sizeof(*pages); p++) {
        memset(&a, 0, sizeof(a)); memset(&u, 0, sizeof(u)); saved_n = 0;
        a.host = (struct cp_host){.load = load, .save = save, .mixer = mixer, .apply = apply, .now = now, .display = display, .portrait = portrait,
                                  .screen_w = 1024, .screen_h = 768, .version = "0.9.0-prealpha", .build = "host-preview",
                                  .machine = "i686", .mem_total_k = 511u * 1024, .mem_free_k = 480u * 1024, .processes = 6};
        du_init(&u, pixels, CP_WIDTH, CP_HEIGHT);
#ifdef CIUKI_CPUI
        a.host.fonts_path=getenv("CIUKI_CPUI_FONTS");
        if (!strcmp(pages[p],"sounds")) {
            /* Load the reviewed scheme through the production initial-open
             * path: cp_attach resets the theme before building the page. */
            const char *scheme=getenv("CIUKI_CPUI_SCHEME");
            if (scheme) {
                struct ciuki_settings cfg; cfg_defaults(&cfg);
                assert(!cfg_scheme_use(&cfg,scheme));
                saved_n=cfg_format(&cfg,saved,sizeof(saved)); assert(saved_n);
            }
        }
#endif
        u.focused_window = 1;
        assert(!cp_attach(&a, &u, cp_page_index(pages[p])));
        char name[64]; snprintf(name, sizeof(name), "control-%s", pages[p]);
        issues += frame(folder, name); frames++;
#if defined(CIUKI_CPUI) && !defined(CIUKI_CPUI_BASELINE_BUILD)
        if(!strcmp(pages[p],"display")) {
            struct du_widget *pictures=NULL;
            for(unsigned k=0;k<u.count;k++) if(u.widgets[k].kind==DU_LISTVIEW) pictures=&u.widgets[k];
            assert(pictures);du_post(&u,DU_EV_SELECT,pictures->id,0);
            for(int pattern=0;pattern<DESK_WALL_PATTERNS;pattern++) {
                du_post(&u,DU_EV_SELECT,CP_WALL_PATTERN,pattern);
                snprintf(name,sizeof(name),"control-background-pattern%d",pattern);issues+=frame(folder,name);frames++;
            }
            du_combo_drop(&u,du_get(&u,CP_WALL_PATTERN),1);
            issues+=frame(folder,"control-background-pattern-menu");frames++;
            du_combo_drop(&u,du_get(&u,CP_WALL_PATTERN),0);
            cp_open(&a,CP_HOME);cp_open(&a,CP_DISPLAY);
        }
#endif
        if(a.page==CP_MULTIMEDIA) {
            /* fx-midisf: the MIDI tab with two catalogued banks (one the
             * default), then Tab order list -> Add SoundFont... */
            a.host.sf_begin=sf_begin;a.sf.admin=1;a.sf.count=3;a.sf.options.gain=70;a.sf.options.reverb=1;
            strcpy(a.sf.fonts[0].info.name,"FluidR3 GM");a.sf.fonts[0].info.bytes=148398306;a.sf.fonts[0].info.presets=189;
            a.sf.fonts[0].location=SF_SYSTEM;strcpy(a.sf.fonts[0].path,"/system/SoundFonts/FluidR3_GM.sf2");
            strcpy(a.sf.fonts[1].info.name,"FluidR3 Ciuki");a.sf.fonts[1].info.bytes=18726708;a.sf.fonts[1].info.presets=189;
            a.sf.fonts[1].location=SF_SYSTEM;strcpy(a.sf.fonts[1].path,"/system/SoundFonts/FluidR3_Ciuki.sf2");
            strcpy(a.sf.fonts[2].info.name,"Orchestral Strings");a.sf.fonts[2].info.bytes=10*1024*1024;a.sf.fonts[2].info.presets=64;
            a.sf.fonts[2].location=SF_USER;strcpy(a.sf.fonts[2].path,"/Users/test/Application Data/SoundFonts/strings.sf2");
            strcpy(a.sf.active,a.sf.fonts[1].path);
            du_post(&u,DU_EV_ACTIVATE,CP_SF_OPEN,0);issues+=frame(folder,"control-multimedia-midi");frames++;
            du_focus(&u,CP_SF_LIST);
            struct ciuki_input_event tab={.type=CIUKI_INPUT_KEY,.code=DU_KEY_TAB,.value=1};
            du_input(&u,&tab);assert(u.focus>=0 && u.widgets[u.focus].id==CP_SF_ADD);
            /* Real MIDI page, custom configuration and both wizard pages.
             * Form key routing, including Tab/Shift+Tab, uses the production toolkit. */
            a.host.audio_endpoint=midi_endpoint;
            du_post(&u,DU_EV_SELECT,CP_SF_TABS,1);
            issues+=frame(folder,"control-midi-single");frames++;
            a.sf.mapper.custom=1;du_post(&u,DU_EV_SELECT,CP_SF_TABS,1);
            issues+=frame(folder,"control-midi-custom");frames++;
            du_post(&u,DU_EV_ACTIVATE,9504,0);
            issues+=frame(folder,"control-midi-configure");frames++;
            assert(u.dialog.count>=9);du_dialog_close_all(&u);
            du_post(&u,DU_EV_ACTIVATE,9505,0);
            issues+=frame(folder,"control-midi-new");frames++;du_dialog_close_all(&u);
            du_post(&u,DU_EV_ACTIVATE,9507,0);
            issues+=frame(folder,"control-midi-add-port");frames++;
            assert(u.dialog.id==9511);
            du_set_text(&u.dialog.items[5],"External synthesizer");
            key(DU_KEY_ENTER);
            assert(u.dialog.id==9511 && a.mc_wizard_step==1);
            issues+=frame(folder,"control-midi-add-definition");frames++;
            du_dialog_close_all(&u);
            /* Save/cancel/delete and wizard completion use real dialog
             * keyboard routing, then the asynchronous worker-result handoff. */
            midi_save_enabled=1;a.host.sf_poll=sf_poll;
            du_post(&u,DU_EV_ACTIVATE,9505,0);du_set_text(&u.dialog.items[5],"Band");
            u.dialog.focus=6;key(DU_KEY_END);assert(a.mc_channel==15);
            u.dialog.focus=8;key(DU_KEY_DOWN);assert(a.mc_edit.schemes[a.mc_edit.selected].channel[15]==CIUKI_MIDI_FM);
            u.dialog.focus=5;key(DU_KEY_ENTER);assert(!a.sf_busy);du_post(&u,DU_EV_ACTIVATE,CP_APPLY,0);assert(a.sf_busy);cp_jobs_poll(&a);
            assert(!a.sf_busy && a.sf.mapper.present && a.sf.mapper.count==2 && a.sf.mapper.selected==1);
            assert(!strcmp(a.sf.mapper.schemes[1].name,"Band") && a.sf.mapper.schemes[1].channel[15]==CIUKI_MIDI_FM);
            assert(a.sf.mapper.schemes[0].channel[15]==CIUKI_MIDI_SYNTH); /* Save As never modifies its source scheme. */
            issues+=frame(folder,"control-midi-saved-scheme");frames++;
            du_post(&u,DU_EV_ACTIVATE,9504,0);du_set_text(&u.dialog.items[5],"Discarded");key(DU_KEY_ESC);
            assert(!a.sf_busy && !strcmp(a.sf.mapper.schemes[1].name,"Band"));
            du_post(&u,DU_EV_ACTIVATE,9506,0);du_post(&u,DU_EV_ACTIVATE,CP_APPLY,0);cp_jobs_poll(&a);assert(a.sf.mapper.count==1 && !a.sf.mapper.selected);
            du_post(&u,DU_EV_ACTIVATE,9507,0);du_set_text(&u.dialog.items[5],"External synthesizer");key(DU_KEY_ENTER);
            assert(a.mc_wizard_step==1);key(DU_KEY_ENTER);du_post(&u,DU_EV_ACTIVATE,CP_APPLY,0);cp_jobs_poll(&a);
            assert(a.sf.mapper.instruments==1 && a.sf.mapper.instrument[0].endpoint==100 && !a.sf.mapper.instrument[0].definition[0]);
            du_post(&u,DU_EV_CHANGE,9500,1);du_post(&u,DU_EV_ACTIVATE,CP_APPLY,0);cp_jobs_poll(&a);assert(!a.sf.mapper.custom);
            du_post(&u,DU_EV_SELECT,9502,3);du_post(&u,DU_EV_ACTIVATE,CP_APPLY,0);cp_jobs_poll(&a);assert(a.sf.mapper.single==100);
            issues+=frame(folder,"control-midi-external-single");frames++;
            midi_save_enabled=0;

            struct du_event audio={.type=DU_EV_SELECT,.id=CP_SF_TABS,.index=0};du_post(&u,audio.type,audio.id,audio.index);
            assert(!a.sf_active);
        }
        const struct du_widget *t = tabs_widget();
        unsigned count = t ? t->count : 0;
        page_actions(folder,cp_page_index(pages[p]),0,name);
        for (unsigned k = 1; k < count && k < 12; k++) {
            t = tabs_widget();
            if (!t) break;
            struct du_event e = {.type = DU_EV_SELECT, .id = t->id, .index = (int)k};
            if (u.event) u.event(&u, &e, u.user);
            snprintf(name, sizeof(name), "control-%s-tab%u", pages[p], k);
            issues += frame(folder, name); frames++;
            page_actions(folder,cp_page_index(pages[p]),k,name);
        }
#if defined(CIUKI_CPUI) && !defined(CIUKI_CPUI_BASELINE_BUILD)
        if(!strcmp(pages[p],"power") || !strcmp(pages[p],"display")) {   /* fx-powerdisp */
            for (unsigned k=0;k<2;k++) {
                audit_backlight=(struct ciuki_backlight){.version=CIUKI_BACKLIGHT_VERSION,.size=sizeof(audit_backlight),
                    .method=k ? CIUKI_BACKLIGHT_THINKPAD : CIUKI_BACKLIGHT_ACPI,.flags=k ? CIUKI_BACKLIGHT_HOTKEYS : CIUKI_BACKLIGHT_CAN_SET,
                    .levels=8,.current=5,.requested=CIUKI_POWER_UNKNOWN,.ac_level=CIUKI_POWER_UNKNOWN,.battery_level=CIUKI_POWER_UNKNOWN,
                    .percent=CIUKI_POWER_UNKNOWN};
                cp_detach(&a); memset(&u,0,sizeof(u)); du_init(&u,pixels,CP_WIDTH,CP_HEIGHT); u.focused_window=1;
                a.host.power_status=audit_power; a.host.backlight_get=audit_backlight_get; a.host.open_applet=audit_applet;
                assert(!cp_attach(&a,&u,cp_page_index(pages[p])));
                if (!strcmp(pages[p],"display")) { const struct du_widget *t=tabs_widget(); if (t) du_post(&u,DU_EV_SELECT,t->id,CP_SCREEN_SETTINGS); }
                snprintf(name,sizeof(name),"control-%s-brightness-%s",!strcmp(pages[p],"power") ? "power" : "settings",k ? "readonly" : "slider");
                issues+=frame(folder,name);frames++;
                if (!strcmp(pages[p],"display")) break;   /* the button does not depend on the method */
            }
        }
#endif
        cp_detach(&a);
    }
    memset(&a,0,sizeof(a));memset(&u,0,sizeof(u));saved_n=0;
    a.host=(struct cp_host){.load=load,.save=save,.accounts_begin=accounts_begin,.accounts_poll=accounts_poll,
        .provider_begin=provider_begin,.np_begin=network_begin,.safe_mode=safe_mode};
    du_init(&u,pixels,CP_WIDTH,CP_HEIGHT);u.focused_window=1;
    assert(!cp_attach(&a,&u,CP_USERS));cp_jobs_poll(&a);
    assert(submitted.action==CPA_READ);
    frame(folder,"accounts");
#ifndef CIUKI_LAYOUT_BASELINE
    account_capacity=1;cp_open(&a,CP_USERS);cp_jobs_poll(&a);frame(folder,"accounts-capacity");
    account_capacity=0;cp_open(&a,CP_USERS);cp_jobs_poll(&a);
    /* Select the legal 31-character fixture before every task. */
    static const char *const tasks[]={"create","rename","password","picture","type","disable","delete"};
    for(unsigned k=0;k<7;k++) {
        du_post(&u,DU_EV_SELECT,1620,3);
        du_post(&u,DU_EV_ACTIVATE,1630+(int)k,0);
        assert(u.dialog.kind && a.account_task==(int)k+1);
        char name[64];snprintf(name,sizeof(name),"accounts-%s",tasks[k]);frame(folder,name);
        key(DU_KEY_ESC);assert(!u.dialog.kind && !a.account_task);
        assert(!a.account_request.password[0] && !a.account_request.old_password[0] && !a.account_request.confirm[0]);
    }
    du_post(&u,DU_EV_SELECT,1620,2);du_post(&u,DU_EV_ACTIVATE,1635,0);frame(folder,"accounts-enable");key(DU_KEY_ESC);
    du_post(&u,DU_EV_SELECT,1620,1);du_post(&u,DU_EV_ACTIVATE,1632,0);frame(folder,"accounts-password-own");
    /* Uppercase/lowercase and punctuation must bypass dialog mnemonics. */
    key(0x1e);assert(!strcmp(a.account_request.old_password,"a"));
    struct ciuki_input_event shift={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LSHIFT,.value=1};
    du_input(&u,&shift);key(0x1e);key(0x02);shift.value=0;du_input(&u,&shift);
    assert(!strcmp(a.account_request.old_password,"aA!"));
    key(DU_KEY_TAB);key(0x1e);assert(!strcmp(a.account_request.password,"a"));
    key(DU_KEY_ESC);assert(!a.account_request.password[0] && !a.account_request.old_password[0]);
    du_post(&u,DU_EV_ACTIVATE,1655,0);assert(u.dialog.kind);
    frame(folder,"accounts-properties");key(DU_KEY_ESC);
    du_post(&u,DU_EV_ACTIVATE,1630,0);assert(u.dialog.kind);
    for(unsigned i=4;i<u.dialog.count;i++) {
        if(u.dialog.items[i].id==1642)du_set_text(&u.dialog.items[i],"CreatedUser");
        if(u.dialog.items[i].id==1647 || u.dialog.items[i].id==1649) {
            u.dialog.focus=(int)i;
            for(unsigned k=0;k<8;k++)key(0x1e);
        }
    }
    key(DU_KEY_ENTER);
    assert(!u.dialog.kind && !a.account_task && a.account_busy);
    assert(submitted.action==CPA_CREATE && !strcmp(submitted.name,"CreatedUser") && !strcmp(submitted.password,"aaaaaaaa"));
    assert(!a.account_request.password[0] && !a.account_request.confirm[0]);
    memset(&submitted,0,sizeof(submitted));cp_jobs_poll(&a);
    du_post(&u,DU_EV_ACTIVATE,CP_PROVIDER_OPEN,0);frame(folder,"accounts-other-passwords");
    cp_open(&a,CP_USERS);cp_jobs_poll(&a);
    du_post(&u,DU_EV_ACTIVATE,CP_NP_PASSWORDS,0);frame(folder,"accounts-network-password");
    /* fx-uipolish: Guest with no password at all (Remove Password grey, "no password yet"); CiukiAdministrator in a
     * Safe Mode boot (the note and Properties' grey Turn off with its state line). */
    account_nopassword=1;cp_open(&a,CP_USERS);cp_jobs_poll(&a);
    du_post(&u,DU_EV_SELECT,1620,2);assert(du_get(&u,1630+7)->disabled);frame(folder,"accounts-nopassword");
    account_nopassword=0;account_safe_boot=1;cp_open(&a,CP_USERS);cp_jobs_poll(&a);
    du_post(&u,DU_EV_SELECT,1620,0);assert(a.account_safe && a.account_uid==500);frame(folder,"accounts-safe");
    du_post(&u,DU_EV_ACTIVATE,1655,0);assert(u.dialog.kind);
    for(unsigned i=4;i<u.dialog.count;i++) if(u.dialog.items[i].id==1635) assert(u.dialog.items[i].disabled);
    frame(folder,"accounts-safe-properties");key(DU_KEY_ESC);account_safe_boot=0;
#else
    du_post(&u,DU_EV_ACTIVATE,1630,0);frame(folder,"accounts-create");
    cp_open(&a,CP_USERS);cp_jobs_poll(&a);
    du_post(&u,DU_EV_ACTIVATE,CP_PROVIDER_OPEN,0);frame(folder,"accounts-other-passwords");
#endif
    cp_detach(&a);
    printf("FRAMES %u ISSUES %u\n", frames, issues);
#ifdef CIUKI_CPUI
    geometry_frames(folder);
#endif
    return 0;
}
