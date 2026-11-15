/* SPDX-License-Identifier: MIT
 * fx-settings-save: Display Properties > Themes > Apply, end to end, for a
 * standard user (owner report 2026-11-10: "The theme sound scheme could not
 * be saved." and the theme was not kept). The host hooks are the production
 * storage (apps/control/main.c): desktop.cfg in the profile, the sound
 * scheme through sound_save_at() with the machine registry folder
 * read-only. Then a forced sound failure: the rest of the theme is still
 * saved, the failure is reported by name and reason, the dialog stays open
 * and the next Apply saves the scheme. Logoff/logon reads both back. */
#include <unistd.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "control.h"
#include "../desktop/sound_storage.h"
#include <ciuki/devices.h>
int ciuki_devices(struct ciuki_devices_info *s) { (void)s; errno=ENODEV; return -1; }   /* libreg Hardware root */
static struct cp_app a;
static struct du_ui u;
/* The page's status line (app.c: C_TABS = 1, C_CLOSE, C_STATUS). */
static const char *status(void) { struct du_widget *w=du_get(&u,3); return w ? w->text : ""; }
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%s:%d: CHECK(%s) errno=%d status=%s dialog=%s dirty=%d\n",__FILE__,__LINE__,#x,errno,status(),u.dialog.kind ? u.dialog.text : "",a.display_dirty); exit(1); } } while (0)
static char machine_reg[600], settings[700], scheme_cfg[700];
static int fail_sounds; static unsigned requests[16], request_count;
static int load_cfg(void *c,char *text,size_t cap,size_t *n)
{
    (void)c; FILE *f=fopen(settings,"rb"); if (!f) return -1;
    *n=fread(text,1,cap,f); int bad=ferror(f) || *n==cap; fclose(f); return bad ? -1 : 0;
}
static int save_cfg(void *c,const char *text,size_t n)
{
    (void)c; char temp[760]; snprintf(temp,sizeof(temp),"%s.new",settings);
    FILE *f=fopen(temp,"wb"); if (!f) return -1;
    int ok=fwrite(text,1,n,f)==n; if (fclose(f)) ok=0;
    return ok && !rename(temp,settings) ? 0 : -1;
}
/* The production hooks of apps/control/main.c (load_sounds/save_sounds). */
static int load_sounds(void *c,char *text,size_t size,size_t *length)
{ (void)c; struct sound_scheme s; (void)sound_load_at(&s,scheme_cfg,NULL,machine_reg); *length=sound_format(&s,text,size); return *length ? 0 : -1; }
static int save_sounds(void *c,const char *text,size_t length)
{
    (void)c; if (fail_sounds) { errno=ENOSPC; return -1; }
    struct sound_scheme s; sound_defaults(&s);
    if (sound_parse(&s,text,length)) return -1;
    return sound_save_at(&s,machine_reg);
}
static int apply(void *c,unsigned r,int v,int m) { (void)c;(void)v;(void)m; if (request_count<16) requests[request_count++]=r; return 0; }
static int requested(unsigned r) { for (unsigned i=0;i<request_count;i++) if (requests[i]==r) return 1; return 0; }
static void emit(struct du_ui *u,int type,int id,int index)
{ struct du_event ev={.type=type,.id=id,.index=index}; u->event(u,&ev,u->user); }
static void saved_theme(struct ciuki_settings *out)
{
    static char text[CFG_TEXT_MAX]; size_t n=0; cfg_defaults(out);
    CHECK(!load_cfg(NULL,text,sizeof(text),&n) && !cfg_parse(out,text,n));
}
int main(int argc,char **argv)
{
    static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
    CHECK(argc==2);
    char machine[520], profile[600], folder[650];
    snprintf(machine,sizeof(machine),"%s/machine",argv[1]); snprintf(machine_reg,sizeof(machine_reg),"%s/Registry",machine);
    snprintf(scheme_cfg,sizeof(scheme_cfg),"%s/scheme.cfg",machine);
    snprintf(profile,sizeof(profile),"%s/profile",argv[1]); snprintf(folder,sizeof(folder),"%s/Settings",profile);
    snprintf(settings,sizeof(settings),"%s/desktop.cfg",folder);
    CHECK(!mkdir(machine,0755) && !mkdir(machine_reg,0755) && !mkdir(profile,0700) && !mkdir(folder,0700));
    FILE *f=fopen(scheme_cfg,"wb"); CHECK(f && fputs("enabled=1\nui_volume=80\n",f)>=0 && !fclose(f));
    CHECK(!chmod(machine_reg,0555) && !chmod(machine,0555));   /* a standard user: no write right on the machine folders */
    /* The Control Panel's environment (the desktop passes CIUKI_SETTINGS). */
    CHECK(!setenv("CIUKI_SETTINGS",settings,1)); unsetenv("CIUKI_PROFILE_SETTINGS");
    static struct ciuki_settings seed; cfg_defaults(&seed);
    static char text[CFG_TEXT_MAX]; size_t n=cfg_format(&seed,text,sizeof(text)); CHECK(n && !save_cfg(NULL,text,n));
    struct sound_scheme custom; sound_defaults(&custom); custom.volume=33; CHECK(!sound_assign(&custom,SOUND_ERROR,"/Documents/Bark.wav"));
    CHECK(!sound_save_at(&custom,machine_reg));
    a.host=(struct cp_host){.load=load_cfg,.save=save_cfg,.apply=apply,.load_sounds=load_sounds,.save_sounds=save_sounds};
    du_init(&u,pixels,CP_WIDTH,CP_HEIGHT); u.focused_window=1;
    CHECK(!cp_attach(&a,&u,CP_HOME));
    CHECK(a.sounds.volume==33 && !strcmp(a.sounds.file[SOUND_ERROR],"/Documents/Bark.wav"));
    a.display_tab=CP_THEMES; cp_open(&a,CP_DISPLAY);
    struct du_widget *themes=du_get(&u,4100); CHECK(themes && themes->count>=3);

    /* 1. A theme with its sound scheme: both are saved. */
    emit(&u,DU_EV_SELECT,4100,1);
    CHECK(a.display_sounds_dirty && a.display_dirty);
    char first[sizeof(a.cfg.desktop_theme_name)]; snprintf(first,sizeof(first),"%s",a.cfg.desktop_theme_name); CHECK(first[0]);
    struct sound_scheme theme_sounds=a.sounds; CHECK(theme_sounds.volume!=33);
    request_count=0; emit(&u,DU_EV_ACTIVATE,CP_APPLY,0);
    CHECK(!a.display_dirty && !u.dialog.kind && strstr(status(),"saved and applied"));
    CHECK(requested(DESK_SETTINGS_SOUND_RELOAD) && requested(DESK_SETTINGS_RELOAD));
    struct ciuki_settings saved; saved_theme(&saved); CHECK(!strcmp(saved.desktop_theme_name,first));
    /* fx-themes: the first theme chosen saved the desktop as it was, sounds included ("Previous settings"),
     * and the supplied theme is complete: High Contrast Black brings its large icons and centred portrait. */
    CHECK(!strcmp(saved.desktop_themes[0].name,CFG_PREVIOUS_THEME) && !strcmp(saved.desktop_themes[0].scheme,"Ciuki Blue"));
    CHECK(saved.desktop_themes[0].sounds.volume==33 && !strcmp(saved.desktop_themes[0].sounds.file[SOUND_ERROR],"/Documents/Bark.wav"));
    CHECK(!strcmp(first,"High Contrast Black") && (saved.appearance.effects&AP_LARGE_ICONS) && saved.wallpaper_mode==CFG_WALL_CENTER);
    struct sound_scheme stored; CHECK(!sound_load_at(&stored,scheme_cfg,NULL,machine_reg) && !memcmp(&stored,&theme_sounds,sizeof(stored)));

    /* 2. The sound scheme cannot be saved: the theme's other settings are,
     *    the failure is named with its reason, OK keeps the dialog open. */
    emit(&u,DU_EV_SELECT,4100,2);
    char second[sizeof(a.cfg.desktop_theme_name)]; snprintf(second,sizeof(second),"%s",a.cfg.desktop_theme_name);
    CHECK(strcmp(first,second));
    fail_sounds=1; request_count=0; emit(&u,DU_EV_ACTIVATE,CP_APPLY,0);
    saved_theme(&saved); CHECK(!strcmp(saved.desktop_theme_name,second));
    CHECK(strstr(status(),"theme sound scheme could not be saved") && strstr(status(),"(28)"));
    CHECK(u.dialog.kind && strstr(u.dialog.text,"theme sound scheme") && a.display_dirty && a.display_sounds_dirty);
    CHECK(!requested(DESK_SETTINGS_SOUND_RELOAD) && requested(DESK_SETTINGS_RELOAD));
    du_dialog_close(&u);
    emit(&u,DU_EV_ACTIVATE,CP_OK,0);
    CHECK(!a.quit && u.dialog.kind && a.display_dirty);   /* never closes as if everything applied */
    du_dialog_close(&u);
    CHECK(!sound_load_at(&stored,scheme_cfg,NULL,machine_reg) && !memcmp(&stored,&theme_sounds,sizeof(stored)));
    /* 3. The next Apply saves the pending scheme; OK then closes. */
    fail_sounds=0; emit(&u,DU_EV_ACTIVATE,CP_APPLY,0);
    CHECK(!a.display_dirty && !u.dialog.kind && strstr(status(),"saved and applied"));
    struct sound_scheme second_sounds=a.sounds;
    CHECK(!sound_load_at(&stored,scheme_cfg,NULL,machine_reg) && !memcmp(&stored,&second_sounds,sizeof(stored)));
    /* fx-themes: back to Ciuki Blue (index 5) is the fresh desktop again: no appearance line, Fill placement,
     * normal icons; and "Previous settings" stays selectable after it. */
    emit(&u,DU_EV_SELECT,4100,5); emit(&u,DU_EV_ACTIVATE,CP_APPLY,0);
    saved_theme(&saved); CHECK(!strcmp(saved.desktop_theme_name,"Ciuki Blue") && !saved.appearance_set);
    CHECK(saved.wallpaper_mode==seed.wallpaper_mode && !strcmp(saved.wallpaper,seed.wallpaper) && saved.desktop_color==seed.desktop_color);
    CHECK(!memcmp(&saved.appearance,&seed.appearance,sizeof(seed.appearance)) && !strcmp(saved.theme,seed.theme) && !strcmp(saved.scheme,seed.scheme));
    CHECK(!strcmp(saved.desktop_themes[0].name,CFG_PREVIOUS_THEME));
    struct sound_scheme last_sounds=a.sounds;
    emit(&u,DU_EV_ACTIVATE,CP_OK,0); CHECK(a.quit);
    cp_detach(&a); du_release(&u);

    /* 4. Logoff, logon: the session desktop reads the same theme and scheme. */
    unsetenv("CIUKI_SETTINGS"); CHECK(!setenv("CIUKI_PROFILE_SETTINGS",settings,1));
    saved_theme(&saved); CHECK(!strcmp(saved.desktop_theme_name,"Ciuki Blue"));
    CHECK(!sound_load_at(&stored,scheme_cfg,NULL,machine_reg) && !memcmp(&stored,&last_sounds,sizeof(stored)));
    CHECK(!chmod(machine,0755) && !chmod(machine_reg,0755));
    struct stat st; char stray[700]; snprintf(stray,sizeof(stray),"%s/Desktop.reg",machine_reg); CHECK(stat(stray,&st));
    printf("fx-settings-save theme Apply: theme and sound scheme saved for a standard user; a failed scheme reported (%s) with the theme kept, retried by Apply; read back after logoff/logon PASS\n","ENOSPC");
    return 0;
}
