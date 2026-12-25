/* SPDX-License-Identifier: MIT
 * Control Panel pages (control.h). Settings I/O goes through cp_host; the
 * optional Fonts page reads its trusted store through libfont. */
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include "control.h"
#include "../libdeskui/internal.h"
#include "l10n.h"                  /* fx-l10n: the control text domain */
#include "../../sdk/private/system_ansi.h"   /* fx-ndis round 31: ANSI driver labels */
#include "../desktop/profile.h"
#include "../desktop/saver.h"
#include "../desktop/pointer_image.h"
#include "../desktop/memory_figure.h"   /* fx-areafix2: the RAM figure About shows */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>

#define CP_T_SAVER 701
#define CP_T_PREVIEW 700   /* timer id of the deferred wallpaper preview (outside the widget ids) */
enum {
    C_TABS = 1, C_CLOSE, C_STATUS,
    C_THEME_L, C_THEME, C_WALL_L, C_WALL, C_POS_L, C_POS0, C_POS1, C_POS2, C_POS3, C_POS4, C_COL_L,
    C_COL0, C_COL1, C_COL2, C_COL3, C_COL4, C_COL5, C_ICONS,
    C_SPEED_L, C_SPEED, C_SPEED_V, C_SLOW, C_FAST, C_DBL_L, C_DBL, C_DBL_V, C_MOUSE_NOTE,
    C_KEY_L, C_KEY, C_KEY_NOTE1, C_KEY_NOTE2,
    C_VOL_L, C_VOL, C_VOL_V, C_MUTE, C_SOUND_LIST, C_SOUND_TEST, C_SOUND_ENABLED, C_HARDWARE, C_AUDIO,
    C_DATE, C_H24, C_SECONDS, C_TIME_NOTE1, C_TIME_NOTE2,
    C_SYS0, C_SYS1, C_SYS2, C_SYS3, C_SYS4,
    C_TASKBAR_CLOCK=1960, C_QUICK_LAUNCH, C_TASKBAR_TOP, C_TASKBAR_AUTOHIDE, C_START_SMALL,
    C_HOME_TITLE = 2990,
    C_BACK = 100, C_APPLETS, C_TREE, C_REFRESH, C_PROPERTIES, C_DRIVERS, C_LEASES,
    C_SYSTEM_TABS, C_CPU, C_UPTIME, C_SYSTEM_HARDWARE, C_FLAGS, C_BOOT_OPTIONS, C_SERIAL, C_BOOT_APPLY,
    C_DETAILS = 130, C_FIRMWARE = 131, D_FIRMWARE = 199, D_PROPERTIES = 200, D_INFO, C_SCHEME, C_UI_VOL, C_UI_VOL_V, C_SOUND_BROWSE, C_SOUND_NONE, C_SCHEME_SAVE, C_SCHEME_DELETE, D_SOUND_BROWSE, D_SCHEME_SAVE, C_MM_VOLUME, C_MM_RECORDER, C_MM_MUSIC, C_MM_CD, C_MM_PLAYBACK, C_MM_CAPTURE, C_MM_MIDI, C_MM_GAIN, C_MM_ADVANCED, D_MM_ADVANCED, D_MM_CODECS, C_MM_HARDWARE, C_RGB_R=4000, C_RGB_G, C_RGB_B
};
enum { C_REPEAT_DELAY=1500, C_REPEAT_SPEED, C_BLINK, C_SWAP, C_TRAILS,
       C_WHEEL, C_POINTER, C_LAYOUT_SWITCH, C_DOUBLE_TEST, C_TOUCHPAD_TAP=1520, C_TOUCHPAD_SCROLL, C_POINTER_SCHEME_L=1526, C_MOUSE_ACCEL };
enum { C_POINTER_SCHEMES=4300, C_POINTER_ROLES, C_POINTER_BROWSE, C_POINTER_SAVE, C_POINTER_DELETE, C_POINTER_NAME, C_POINTER_FILE, C_POINTER_DEFAULT };
enum { C_REGISTERED=6290 };   /* fx-bc-ux1: three labels */
enum { C_DM_BY_TYPE=6480, C_DM_BY_CONNECTION };   /* fx-ndis round 32: Device Manager views */
enum { C_KEY_CHOICE=1540, C_KEY_ADD, C_KEY_REMOVE, C_KEY_PROPERTIES, C_KEY_DEFAULT, C_KEY_INDICATOR, C_KEY_HARDWARE };
static const char *const page_names[CP_PAGES] = {"display", "mouse", "keyboard", "sounds", "datetime", "system", "devices", "drivers", "network", "power", "adapter", "fonts", "autoplay", "programs", "joystick", "multimedia", "users", "passwords", "regional", "internet", "addhw", "access", "taskbar", "modems", "telephony", "notifications", "themes", "effects", "desktop-web", "printers", "performance", "default-programs", "accwiz", "pccard", "update"};
static const char *const page_labels[CP_PAGES] = {N_("Display"), N_("Mouse"), N_("Keyboard"), N_("System Sounds"), N_("Date and Time"), N_("System"), N_("Device Manager"), N_("Drivers"), N_("Network"), N_("Power Management"), N_("Display"), N_("Fonts"), N_("Storage and removable devices"), N_("Add/Remove Programs"), N_("Game controllers"), N_("Sounds and Audio Devices"), N_("User Accounts"), N_("Passwords") /* fx-areafix-life2: Control Panel > Passwords */, N_("Regional Settings"), N_("Internet Options"), N_("Add New Hardware"), N_("Accessibility Options"), N_("Taskbar & Start Menu"), N_("Modems Properties"), N_("Dialing Properties"), N_("Notifications"), N_("Desktop Themes"), N_("Visual Effects"), N_("Desktop Web"), N_("Printers"), N_("Performance"), N_("Default Programs"), N_("Accessibility Wizard"), N_("PC Card (PCMCIA)"), N_("CiukiOS Update")};
static int wallpaper_path(const char *path)
{
    if (!path || path[0]!='/' || strstr(path,"/../") || strstr(path,"/./")) return 0;
    size_t n=strlen(path); if (n<2 || (n>=3 && !strcmp(path+n-3,"/..")) || (n>=2 && !strcmp(path+n-2,"/."))) return 0;
    for (const unsigned char *p=(const unsigned char *)path;*p;p++) if (*p<32 || *p==127) return 0;
    const char *dot=strrchr(path,'.'); if (!dot) return 0;
    return !strcasecmp(dot,".png") || !strcasecmp(dot,".jpg") || !strcasecmp(dot,".jpeg") || !strcasecmp(dot,".jpe") || !strcasecmp(dot,".bmp") || !strcasecmp(dot,".gif");
}
/* Keep the selected external picture visible, including after a reload of
 * the installed wallpaper inventory. A full list reserves its last slot. */
static int wallpaper_remember(struct cp_app *a)
{
    if (!wallpaper_path(a->cfg.wallpaper)) return 0;
    for (unsigned i=0;i<a->wall_count;i++)
        if (!strcmp(a->wall_names[i],a->cfg.wallpaper)) return 0;
    unsigned at=a->wall_count<CP_WALLPAPERS ? a->wall_count++ : CP_WALLPAPERS-1;
    snprintf(a->wall_names[at],CFG_PATH_MAX,"%s",a->cfg.wallpaper);
    return 1;
}
static const char *wall_label(struct cp_app *,unsigned);
static unsigned wallpaper_count(const struct cp_app *a)
{ return 2+DESK_BUILTIN_WALLPAPERS+a->wall_count; }
static int wallpaper_spec(const struct cp_app *a,unsigned k,char *out,size_t size)
{
    if(k>=wallpaper_count(a)) return 0;
    if(k<2) snprintf(out,size,"%s",k ? "ciuki" : "none");
    else if(k<2+DESK_BUILTIN_WALLPAPERS) snprintf(out,size,"builtin:%s",desk_builtin_wallpapers[k-2].id);
    else snprintf(out,size,"%s",a->wall_names[k-2-DESK_BUILTIN_WALLPAPERS]);
    return 1;
}
static void items(struct du_item *,char labels[][48],unsigned,const char *(*)(struct cp_app *,unsigned),struct cp_app *);
static void build(struct cp_app *a);
static void sync(struct cp_app *a);
static void list_style(struct du_widget *,const char *);
static void refresh(struct cp_app *a);
static void startup_finish(struct cp_app *a);   /* fx-animfluid round 4 */
static int preferences_page(int page);
static int preferences_dirty(const struct cp_app *a);
static void preferences_changed(struct cp_app *a);
static void preferences_sync(struct cp_app *a);
static int preferences_apply(struct cp_app *a,int accept);
static void settings_refresh(struct cp_app *a);
static void preferences_access_loaded(struct cp_app *a);
static void preferences_midi_baseline(struct cp_app *a);
static void preferences_sf_adopt(struct cp_app *a,const struct cp_sf_view *view);
static int preferences_sf_finished(struct cp_app *a);
static void event(struct du_ui *,const struct du_event *,void *);
static unsigned power_read(struct cp_app *a);
static void refresh(struct cp_app *a);
static void properties(struct cp_app *a, int resources);
static void child_properties(struct cp_app *a, unsigned code);   /* fx-ndis round 27 */
static void virtual_properties(struct cp_app *a, unsigned index);   /* fx-ndis round 31 */
static void details(struct cp_app *a);
static void firmware_show(struct cp_app *a, uint32_t index);
static const uint32_t swatches[6] = {0x375564u, 0x2f6f6bu, 0x3a3f6bu, 0x6b4f3au, 0x808080u, 0x101820u};
/* The Position buttons, in two rows of three: Center Tile Stretch / Fit Fill. */
#define CP_POSITIONS 5
static const int mode_order[CP_POSITIONS] = {CFG_WALL_CENTER, CFG_WALL_TILE, CFG_WALL_STRETCH, CFG_WALL_FIT, CFG_WALL_FILL};
static int power_meter_requested;   /* G11: "--panel=power-meter" opens the Power Meter tab */
static int accwiz_requested;        /* fx-bc-acc1: "--panel=accwiz" opens the Accessibility Wizard */
static char acw_requested[CFG_PATH_MAX];   /* fx-bc-acc1 AC-7: a .acw settings file to apply */
int cp_accwiz_file(const char *path)
{
    size_t n = path ? strlen(path) : 0;
    if (n < 5 || n >= sizeof(acw_requested) || path[0] != '/' || strcasecmp(path + n - 4, ".acw")) return -1;
    memcpy(acw_requested, path, n + 1); return CP_ACCESS;
}
int cp_page_index(const char *name)
{
    if (name && !strcmp(name, "storage")) return CP_AUTOPLAY;
    if (name && !strcmp(name, "power-meter")) { power_meter_requested = 1; return CP_POWER; }
    if (name && !strcmp(name, "accwiz")) { accwiz_requested = 1; return CP_ACCESS; }   /* fx-bc-acc1: Start > Accessibility Wizard */
    for (int i = 0; i < CP_PAGES; i++) if (name && !strcmp(name, page_names[i])) return i;
    return CP_HOME;
}
static struct du_widget *add(struct cp_app *a, enum du_kind k, int id, int x, int y, int w, int h, const char *text)
{ return du_add(a->ui, k, id, (struct du_rect){x, y, w, h}, text); }
/* fx-l10n: widen a button to its translated label (layout_audit.h margin); an
 * English label that already fits keeps its box, so English frames do not move. */
static struct du_widget *fit(struct du_widget *w)
{ int tw = du_label_width(w->text); if (w && w->box.w < tw + 8) w->box.w = tw + 16; return w; }   /* fx-l10nfit: a label that does not fit gets 8 px each side */
/* Win98 trackbar for a value slider: 0..hi with a notched thumb; tick > 0 draws tick marks every tick units.
 * A scrollbar of total/page 1 covered 0..total-1, so callers pass hi = total - 1. PgUp/PgDn move big units. */
static struct du_widget *slider(struct cp_app *a, int id, int x, int y, int w, int hi, int tick)
{
    struct du_widget *s = add(a, DU_TRACKBAR, id, x, y, w, tick > 0 ? 30 : 26, "");
    int big = hi / 8; if (big < 1) big = 1;
    du_trackbar_set(s, 0, hi, 0, 1, big, tick);
    return s;
}
static void text(struct cp_app *a, int id, const char *s)
{ struct du_widget *w = du_get(a->ui, id); if (w && strcmp(w->text,s)) { du_set_text(w,s); du_invalidate(a->ui,w->box); } }
static int load(struct cp_app *a,struct ciuki_settings *out);
static void property_commands(struct cp_app *,int apply_id);
static int load_for_save(struct cp_app *,struct ciuki_settings *);
static int save_settings(struct cp_app *,const char *,size_t);
#include "codecs_ui.inc"
#include "datetime.inc"   /* G1: Date/Time Properties */
static void changed(struct cp_app *a);
static int load(struct cp_app *a, struct ciuki_settings *out);
static void list_style(struct du_widget *w, const char *title);
#include "access.inc"     /* G25: Accessibility Options */
#include "notifications.inc"   /* fx-notify: Notifications */

#include "network.inc"
#include "provider.inc"
#include "netware_settings.inc"   /* fx-pointprint round c26: the NetWare client settings over the registry exchange */
#include "network_admin.inc"
#include "midicustom.inc"
static void setup_issue(struct cp_app *,int,const char *);
#include "midisf.inc"
#include "multimedia.inc"
#include "certificates.inc"
#include "dialup.inc"
#include "ratings_ui.inc"
#include "internet.inc"
#include "default_programs.inc"   /* cpaudit: Programs > Default Programs */
#include "game_properties.inc"
#include "setup_ui.inc"
#include "joystick.inc"
#include "pccard.inc"
#include "users.inc"
#include "accounts.inc"   /* sec-user-04: User Accounts over the account service */
#include "taxonomy.inc"
static const char *class_icon(unsigned k);
static const char *product(struct cp_app *a, const struct ciuki_device_record *d, char *resolved, size_t size);
static void list_style(struct du_widget *w, const char *title);
#include "hardware.inc"   /* G30: device actions, Add New Hardware, Performance, Hardware Profiles */
#include "board_pages.h"   /* fx-voodoo12 round 3, fx-integfix6: add-in board tabs of Display Properties (DM12) */
/* The first listed page whose board is present (board_page.h): the host's
 * device snapshot against each provider's own PCI table. */
static void board_detect(struct cp_app *a)
{
    a->board.page = NULL; a->board.id = 0;
    if (!a->host.pci_present || !a->host.w32_registry) return;
    for (size_t i = 0; i < sizeof(cp_board_pages) / sizeof(cp_board_pages[0]); i++) {
        uint32_t id = a->host.pci_present(a->host.ctx, cp_board_pages[i]->ids, cp_board_pages[i]->id_count);
        if (id) { a->board.page = cp_board_pages[i]; a->board.id = id; return; }
    }
}
static int board_event(struct cp_app *a, const struct du_event *e) { return a->board.page && a->board.page->event(a, e); }

/* ---- settings: merge the panel's keys into the file as it is now ---- */
static void property_commands(struct cp_app *a,int apply_id)
{
    struct du_widget *ok=add(a,DU_BUTTON,CP_OK,CP_WIDTH-272,CP_HEIGHT-34,80,24,"OK");
    ok->def=1; ok->anchors=DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM;
    struct du_widget *cancel=du_get(a->ui,C_CLOSE);
    if(cancel) { cancel->id=CP_CANCEL; cancel->box=(struct du_rect){CP_WIDTH-184,CP_HEIGHT-34,80,24}; du_set_text(cancel,_("Cancel")); }
    else cancel=add(a,DU_BUTTON,CP_CANCEL,CP_WIDTH-184,CP_HEIGHT-34,80,24,_("Cancel"));
    cancel->anchors=DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM;
    add(a,DU_BUTTON,apply_id,CP_WIDTH-96,CP_HEIGHT-34,88,24,_("Apply"))->anchors=DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM;
}
static int load(struct cp_app *a, struct ciuki_settings *out)
{
    static char buffer[CFG_TEXT_MAX]; size_t n = 0;
    errno=0;
    int result=a->host.load ? a->host.load(a->host.ctx,buffer,sizeof(buffer),&n) : -1;
    int error=errno ? errno : EIO;
    if ((result && (error!=ENOENT || a->cfg_loaded)) || (!result && n>=sizeof(buffer))) {
        if (result && error==EISDIR) {
            char body[256]; snprintf(body,sizeof(body),"%s: %s (%d)",profile_settings(),ciuki_strerror(error),error);
            text(a,C_STATUS,body);
        } else text(a,C_STATUS,_("Settings could not be read. Your saved preferences have been kept."));
        errno=result ? error : EFBIG; return -1;
    }
    cfg_defaults(out);
    if (!result) cfg_parse(out,buffer,n);
    if (!result) a->cfg_loaded=1;
    return 0;
}
/* All personal-file writers, including older explicit operations, participate
 * in the same exclusion protocol as the staged preferences and Display. */
static int load_for_save(struct cp_app *a,struct ciuki_settings *out)
{
    if(a->host.settings_begin && a->host.settings_begin(a->host.ctx,0)) {
        text(a,C_STATUS,errno==EBUSY ? _("Waiting for settings to finish saving...") :
            _("Settings could not be applied. Check access and free disk space, then choose Apply to retry.")); return -1;
    }
    if(!load(a,out)) return 0;
    if(a->host.settings_end) a->host.settings_end(a->host.ctx);
    return -1;
}
static int save_settings(struct cp_app *a,const char *text,size_t n)
{
    int result=!n || !a->host.save ? -1 : a->host.save(a->host.ctx,text,n);
    if((result || !a->host.save_async) && a->host.settings_end) a->host.settings_end(a->host.ctx);
    return result;
}
/* sec-user-04: a Standard user or Guest removes only programs installed in his
 * own profile; all-users entries stay visible, their Remove disabled with the
 * reason (contract 7.1; the kernel refuses the machine trees anyway). */
static int uninstall_locked(const struct cp_app *a, const struct desk_uninstall_entry *r)
{
    if (!a->machine_locked) return 0;
    /* fx-accuninst: a per-user installation (HKCU Uninstall key) is the
     * caller's own, as Windows XP lets a limited user remove it: its
     * UninstallString runs with the user's rights and the kernel still
     * refuses any machine-wide file or HKLM write it attempts. */
    if(r->ownership[0])return r->kind==DESK_PROGRAM_WIN32 && strncmp(r->key,"HKCU/",5) && strncmp(r->key,"OWN/",4);
    if (r->kind==DESK_PROGRAM_WIN32) return strncmp(r->key,"HKCU/",5)!=0;
    if (r->kind==DESK_PROGRAM_DOSC) return 0;   /* fx-accuninst: the caller's own DOS Box C: */
    const char *profile=getenv("USERPROFILE");
    size_t n=profile && (!strncmp(profile,"/Windows/Profiles/",18) || profile_native(profile_root_path())) ? strlen(profile) : 0;
    return r->kind==DESK_PROGRAM_GAME || !n || strncmp(r->location,profile,n) ||
           (r->location[n] && r->location[n]!='/');
}
/* sec-user-04: one per-user lock preference (session_prefs.h) saved into the
 * caller's own desktop.cfg like the other pages; the desktop reloads it. */
static int secure_pref_save(struct cp_app *a, const char *key, int value)
{
    if(cp_display_page(a->page) && a->display_session) {
        if(desk_secure_store(a->cfg.extra,sizeof(a->cfg.extra),key,value)) return -1;
        a->display_dirty=1; return 0;
    }
    static struct ciuki_settings now; static char out[CFG_TEXT_MAX];
    if (load_for_save(a,&now)) return -1;
    if(desk_secure_store(now.extra,sizeof(now.extra),key,value)) {
        if(a->host.settings_end) a->host.settings_end(a->host.ctx); return -1;
    }
    size_t n=cfg_format(&now,out,sizeof(out));
    if (save_settings(a,out,n)) return -1;
    a->cfg_loaded=1;
    if (!strcmp(key,DESK_SECURE_SAVER)) (void)desk_secure_store(a->cfg.extra,sizeof(a->cfg.extra),key,value);
    if (a->host.apply) (void)a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0);
    return 0;
}
static int sound_commit(struct cp_app *a, const struct sound_scheme *next)
{
    if(a->preferences) { a->sounds=*next; preferences_changed(a); return 0; }
    size_t n=sound_format(next,a->sound_text,sizeof(a->sound_text));
    errno=0;
    if (!n || !a->host.save_sounds || a->host.save_sounds(a->host.ctx,a->sound_text,n)) {
        int error=!n ? EINVAL : errno ? errno : EIO;
        char body[200];   /* fx-settings-save: say why */
        snprintf(body,sizeof(body),_("Sound settings could not be saved: %s (%d)."),ciuki_strerror(error),error);
        text(a,C_STATUS,body); return -1;
    }
    a->sounds=*next;
    int r=a->host.apply ? a->host.apply(a->host.ctx,DESK_SETTINGS_SOUND_RELOAD,0,0) : -1;
    text(a,C_STATUS,r ? _("Saved. Restart to apply sound settings.") : _("Sound settings saved and applied."));
    return 0;
}
static void changed(struct cp_app *a)
{
    if(a->preferences) { preferences_changed(a); return; }
    if(a->page==CP_DATETIME) { text(a,C_STATUS,_("Choose Apply to save, or Cancel to discard changes.")); dt_sync(a); return; }
    static struct ciuki_settings now;
    if (load_for_save(a,&now)) return; /* never merge against a failed/partial read */
    if (a->page==CP_MOUSE) { now.mouse_speed=a->cfg.mouse_speed; now.mouse_spi_speed=a->cfg.mouse_spi_speed;
        now.mouse_threshold1=a->cfg.mouse_threshold1; now.mouse_threshold2=a->cfg.mouse_threshold2;
        now.mouse_acceleration=a->cfg.mouse_acceleration; now.double_click_ms=a->cfg.double_click_ms;
        now.touchpad_tapping=a->cfg.touchpad_tapping; now.touchpad_scrolling=a->cfg.touchpad_scrolling;
        now.mouse_swap=a->cfg.mouse_swap; now.mouse_trails=a->cfg.mouse_trails;
        now.wheel_lines=a->cfg.wheel_lines; now.pointer_scheme=a->cfg.pointer_scheme;
        memcpy(now.pointer_file,a->cfg.pointer_file,sizeof(now.pointer_file));
        memcpy(now.pointer_saved,a->cfg.pointer_saved,sizeof(now.pointer_saved));
        strcpy(now.pointer_name,a->cfg.pointer_name); }
    else if (a->page==CP_MULTIMEDIA) {
        memcpy(now.audio_preferred,a->cfg.audio_preferred,sizeof(now.audio_preferred));
    }
    else if (a->page==CP_KEYBOARD) {
        /* A second applet may have selected IT since this page opened.
         * Changing repeat speed must not write back this page's old US default. */
        static const unsigned keys[]={1,2,3,4,11,12,13,14};
        for(unsigned k=0;k<sizeof(keys)/sizeof(keys[0]);k++) {
            unsigned key=keys[k];int value=*cfg_input_field(&a->cfg,key);
            if(key==DESK_INPUT_INSTALLED) {
                unsigned edited=(unsigned)(value^a->keyboard_loaded[key-1]);
                now.keyboard_mask=(now.keyboard_mask&~edited)|(value&edited);
            } else if(value!=a->keyboard_loaded[key-1])*cfg_input_field(&now,key)=value;
        }
        cfg_keyboard_sanitize(&now);
        now.keyboard=now.keyboard_default;
    }
    else if (cp_display_page(a->page)) {
        snprintf(now.wallpaper,sizeof(now.wallpaper),"%s",a->cfg.wallpaper);
        now.wallpaper_mode=a->cfg.wallpaper_mode; now.wallpaper_pattern=a->cfg.wallpaper_pattern; now.desktop_color=a->cfg.desktop_color;
    }
    else if (a->page==CP_POWER) now.monitor_seconds=a->cfg.monitor_seconds;
    else if (a->page==CP_DATETIME) { now.clock_24h=a->cfg.clock_24h; now.clock_seconds=a->cfg.clock_seconds; }
    else if (a->page==CP_ACCESS) ac_merge(a,&now);   /* G25: only the fields this panel changed */
    else if (a->page==CP_NOTIFICATIONS) nf_merge(a,&now);   /* fx-notify */
    else if (a->page==CP_TASKBAR) {
        now.taskbar_clock=a->cfg.taskbar_clock;
        now.quick_launch=a->cfg.quick_launch;
        now.taskbar_top=a->cfg.taskbar_top;now.taskbar_autohide=a->cfg.taskbar_autohide;now.start_small=a->cfg.start_small;
        if (a->menu_cleared) now.recent_count=0;
    }
    static char out[CFG_TEXT_MAX];
    size_t n = cfg_format(&now, out, sizeof(out));
    if (save_settings(a,out,n)) { text(a, C_STATUS, _("The settings could not be saved.")); return; }
    a->cfg_loaded=1;
    if(a->page==CP_KEYBOARD) {
        a->cfg=now;
        for(unsigned k=1;k<=14;k++)a->keyboard_loaded[k-1]=*cfg_input_field(&now,k);
    }
    a->menu_cleared=0;
    int r = a->host.apply ? a->host.apply(a->host.ctx, DESK_SETTINGS_RELOAD, 0, 0) : -1;
    text(a, C_STATUS, a->host.save_async ? _("Saving settings...") : r ? _("Saved. The desktop applies it at its next start.") : _("Saved and applied."));
}
#include "regional.inc"
#include "power.inc"   /* G11: Power Management Properties */
#include "preferences.inc"


/* Display uses the same last-successful-Apply boundary as other sheets.
 * A mode test still reverts unless the user confirms Keep. */
static void display_copy(struct ciuki_settings *to, const struct ciuki_settings *from)
{
    to->web_enabled=from->web_enabled;to->web_revision=from->web_revision;
    memcpy(to->web,from->web,sizeof(to->web));
    strcpy(to->desktop_theme_name,from->desktop_theme_name);
    to->pointer_scheme=from->pointer_scheme; to->document_icon=from->document_icon; to->recycle_icon=from->recycle_icon;
    strcpy(to->pointer_name,from->pointer_name); memcpy(to->pointer_file,from->pointer_file,sizeof(to->pointer_file));
    memcpy(to->desktop_themes,from->desktop_themes,sizeof(to->desktop_themes));
    to->appearance=from->appearance; to->appearance_set=from->appearance_set;
    memcpy(to->scheme,from->scheme,sizeof(to->scheme));
    memcpy(to->schemes,from->schemes,sizeof(to->schemes));
    memcpy(to->theme, from->theme, sizeof(to->theme));
    memcpy(to->wallpaper, from->wallpaper, sizeof(to->wallpaper));
    to->wallpaper_mode = from->wallpaper_mode; to->wallpaper_pattern=from->wallpaper_pattern; to->desktop_color = from->desktop_color;
    to->saver_enabled=from->saver_enabled; to->saver_seconds=from->saver_seconds;
    to->saver_kind=from->saver_kind;
    memcpy(to->system_icon_hidden,from->system_icon_hidden,sizeof(to->system_icon_hidden));
    memcpy(to->system_icon_picture,from->system_icon_picture,sizeof(to->system_icon_picture));
    to->desktop_icons = from->desktop_icons; to->display_mode = from->display_mode;to->display_refresh=from->display_refresh;
    to->icon_spacing_x=from->icon_spacing_x; to->icon_spacing_y=from->icon_spacing_y;
    to->icon_font=from->icon_font;
    int secure=desk_secure_pref(from->extra,DESK_SECURE_SAVER);
    if(secure!=desk_secure_pref(to->extra,DESK_SECURE_SAVER))
        (void)desk_secure_store(to->extra,sizeof(to->extra),DESK_SECURE_SAVER,secure);
}
void cp_display_checkpoint(struct cp_app *a)
{
    if(!a->display_session || a->display_leaving) return;
    display_copy(&a->display_original,&a->cfg);
    memcpy(a->display_original.extra,a->cfg.extra,sizeof(a->cfg.extra));
    if(!a->display_partial) {
        a->display_original_sounds=a->sounds;
        a->display_sounds_dirty=0;
    }
    for(unsigned k=0;k<a->display.mode_count;k++) if(a->display.modes[k].current)
        a->display_original_mode=a->display.modes[k].id;
    a->display_original_refresh=a->host.active_refresh_request;
    a->display_preview=0;
}
int cp_display_store(struct cp_app *a)
{
    if (a->web_invalid) { snprintf(a->status,sizeof(a->status),_("Correct the Web item URL or rectangle before applying.")); return -EINVAL; }
    for(unsigned i=0;i<CFG_WEB_ITEMS;i++) if(!cfg_web_url_valid(a->cfg.web[i].url)) {
        snprintf(a->status,sizeof(a->status),_("A desktop Web item has an invalid URL."));return -EINVAL;
    }
    static struct ciuki_settings current; static char out[CFG_TEXT_MAX];
    if(a->host.settings_begin && a->host.settings_begin(a->host.ctx,0)) {
        text(a,C_STATUS,errno==EBUSY ? _("Waiting for settings to finish saving...") :
            _("Settings could not be applied. Check access and free disk space, then choose Apply to retry.")); return -1;
    }
    if (load(a,&current)) { if(a->host.settings_end) a->host.settings_end(a->host.ctx); return -1; }
    /* Preserve fields changed by another open applet since this one opened. */
#define DISPLAY(field) do { if(memcmp(&a->cfg.field,&a->display_original.field,sizeof(a->cfg.field))) \
    memcpy(&current.field,&a->cfg.field,sizeof(a->cfg.field)); } while(0)
    DISPLAY(web_enabled); DISPLAY(web_revision); DISPLAY(web);
    DISPLAY(desktop_theme_name); DISPLAY(desktop_themes); DISPLAY(pointer_scheme);
    DISPLAY(pointer_name);
    for(unsigned k=0;k<CFG_POINTER_ROLES;k++) { DISPLAY(pointer_file[k]); }
    DISPLAY(document_icon); DISPLAY(recycle_icon);
    for(unsigned k=0;k<CFG_SYSTEM_ICONS;k++) { DISPLAY(system_icon_hidden[k]); DISPLAY(system_icon_picture[k]); }
    DISPLAY(appearance.dpi);
    unsigned effects=a->cfg.appearance.effects^a->display_original.appearance.effects;
    current.appearance.effects=(current.appearance.effects&~effects)|(a->cfg.appearance.effects&effects);
    for(unsigned k=0;k<AP_ITEMS;k++) {
        DISPLAY(appearance.item[k].colour); DISPLAY(appearance.item[k].gradient); DISPLAY(appearance.item[k].text);
        DISPLAY(appearance.item[k].size); DISPLAY(appearance.item[k].font); DISPLAY(appearance.item[k].points);
        unsigned style=a->cfg.appearance.item[k].style^a->display_original.appearance.item[k].style;
        current.appearance.item[k].style=(current.appearance.item[k].style&~style)|(a->cfg.appearance.item[k].style&style);
    }
    for(unsigned k=0;k<AP_EDGES;k++) { DISPLAY(appearance.edge[k]); }
    for(unsigned k=0;k<AP_DIMENSIONS;k++) { DISPLAY(appearance.dimension[k]); }
    DISPLAY(appearance_set); DISPLAY(scheme);
    for(unsigned k=0;k<AP_SCHEMES;k++) { DISPLAY(schemes[k]); }
    DISPLAY(theme); DISPLAY(wallpaper); DISPLAY(wallpaper_mode); DISPLAY(wallpaper_pattern); DISPLAY(desktop_color);
    DISPLAY(saver_enabled); DISPLAY(saver_seconds); DISPLAY(saver_kind); DISPLAY(desktop_icons);
    DISPLAY(display_mode); DISPLAY(display_refresh); DISPLAY(icon_spacing_x); DISPLAY(icon_spacing_y); DISPLAY(icon_font);
#undef DISPLAY
    int secure=desk_secure_pref(a->cfg.extra,DESK_SECURE_SAVER);
    if(secure!=desk_secure_pref(a->display_original.extra,DESK_SECURE_SAVER) &&
        desk_secure_store(current.extra,sizeof(current.extra),DESK_SECURE_SAVER,secure)) {
        if(a->host.settings_end) a->host.settings_end(a->host.ctx); return -ENOSPC;
    }
    /* fx-settings-save: Apply writes everything it can. A theme's sound
     * scheme that cannot be saved no longer stops its wallpaper, colours,
     * pointers, saver and icons (desktop.cfg) from being saved; the failure
     * is reported by name and reason, the scheme stays pending for the next
     * Apply, and OK keeps the dialog open (cp_display_partial_report). */
    int sounds_saved=0; a->display_partial=0;
    if(a->display_sounds_dirty && !a->host.save_sounds) a->display_partial=ENOSYS;
    if(a->display_sounds_dirty && a->host.save_sounds) {
        size_t sounds=sound_format(&a->sounds,a->sound_text,sizeof(a->sound_text));
        errno=0;
        if(!sounds) a->display_partial=EINVAL;
        else if(a->host.save_sounds(a->host.ctx,a->sound_text,sounds)) a->display_partial=errno ? errno : EIO;
        else sounds_saved=1;
    }
    size_t n = cfg_format(&current, out, sizeof(out));
    if (!n || !a->host.save || a->host.save(a->host.ctx, out, n)) {
        a->display_partial=0;
        if(sounds_saved) {
            size_t restore=sound_format(&a->display_original_sounds,a->sound_text,sizeof(a->sound_text));
            if(restore) (void)a->host.save_sounds(a->host.ctx,a->sound_text,restore);
            if(a->host.apply) a->host.apply(a->host.ctx,DESK_SETTINGS_SOUND_RELOAD,0,0);
        }
        if(a->host.settings_end) a->host.settings_end(a->host.ctx);
        text(a, C_STATUS, _("Display settings could not be saved.")); return -1;
    }
    if(sounds_saved && a->host.apply) a->host.apply(a->host.ctx,DESK_SETTINGS_SOUND_RELOAD,0,0);
    display_copy(&a->cfg,&current);
    du_theme_use(a->ui,cfg_effective_theme(&a->cfg));
    a->cfg_loaded=1;
    if(a->cfg.appearance_set) desk_appearance_apply(&a->cfg.appearance);
    a->display_preview = 1; a->display_dirty = 0;
    a->display_write = a->host.save_async;
    if(!a->display_write && a->host.settings_end) a->host.settings_end(a->host.ctx);
    if (a->host.apply) a->host.apply(a->host.ctx, DESK_SETTINGS_RELOAD, 0, 0);
    if (a->display_write) text(a, C_STATUS, _("Saving display settings..."));
    else {
        cp_display_checkpoint(a);
        if (!cp_display_partial_report(a)) text(a, C_STATUS, _("Display settings saved and applied."));
    }
    return 0;
}
/* fx-settings-save: after the display settings were saved, say exactly
 * which theme item was not, and why; keep it pending (Apply stays enabled)
 * and the dialog open. 1 when a failure was reported. */
int cp_display_partial_report(struct cp_app *a)
{
    if (!a->display_partial) return 0;
    int error=a->display_partial; a->display_partial=0;
    char body[256];
    snprintf(body,sizeof(body),_("The display settings were saved, but the theme sound scheme could not be saved: %s (%d). Your other theme settings are kept; press Apply to try again."),
             ciuki_strerror(error),error);
    text(a,C_STATUS,body);
    a->display_accept=0; a->display_dirty=1;
    du_message(a->ui,D_INFO,_("Theme partly applied"),body,DU_DLG_ICON_WARNING,NULL,0,0,0);
    return 1;
}
void cp_display_accept(struct cp_app *a)
{
    if (a->display_write || a->mode_state) return;
    a->display_session = a->display_preview = a->display_accept = 0;
    a->quit = 1;
}
int cp_display_leave(struct cp_app *a)
{
    if (!a->display_session) return 1;
    if (a->display_write || a->mode_state == CP_MODE_SAVE) {
        text(a, C_STATUS, _("Waiting for display settings to finish saving...")); return 0;
    }
    if (a->mode_state) { cp_display_cancel(a); return 0; }
    if (a->display_preview) {
        a->sounds=a->display_original_sounds;
        display_copy(&a->cfg, &a->display_original);
        a->display_dirty=1;
        if (cp_display_store(a)) return 0;
        a->display_preview = 0;
        a->display_leaving = 1;
        if (a->display_write) return 0;
    }
    if (a->display_leaving && a->display_original_mode && a->display_ok) {
        uint16_t current = 0;
        for (unsigned i=0;i<a->display.mode_count;i++) if (a->display.modes[i].current) current=a->display.modes[i].id;
        if (current != a->display_original_mode || a->host.active_refresh_request!=a->display_original_refresh) {
            a->previous_mode = a->display_original_mode;
            a->previous_refresh=a->display_original_refresh;
            a->mode_state = CP_MODE_WAIT; cp_display_cancel(a);
            if (!a->display_leaving) return 0;
            du_timer_start(a->ui, CP_MODE_TIMER, 1000000000ull, 1);
        }
    }
    if (a->mode_state) return 0;
    a->sounds=a->display_original_sounds; a->display_sounds_dirty=0;
    display_copy(&a->cfg, &a->display_original);
    du_theme_use(a->ui, cfg_effective_theme(&a->cfg));
    if(a->cfg.appearance_set) desk_appearance_apply(&a->cfg.appearance);
    a->display_session = a->display_leaving = a->display_dirty = 0;
    return 1;
}
int cp_close(struct cp_app *a)
{
    if(a->network_saving) { a->close_pending=1; text(a,C_STATUS,_("Waiting for network settings to finish saving...")); return 0; }
    if(a->dt_saving) { a->close_pending=1; text(a,C_STATUS,_("Waiting for settings to finish saving...")); return 0; }
    if(a->preferences && a->preferences->writing) {
        a->close_pending=1; text(a,C_STATUS,_("Waiting for settings to finish saving...")); return 0;
    }
    accounts_wipe(a);
    np_clear(a);a->np_active=0;a->mm_active=0;a->codec_open=0;
    provider_secrets_clear(a);
    memset(a->dun_password,0,sizeof(a->dun_password));
    if(a->menu_busy || a->sf_busy || a->dun_busy || a->np_busy || a->mm_busy || (a->codec_busy && (a->codec_action==CPC_INSTALL || a->codec_action==CPC_REMOVE)) || a->provider_busy || a->cert_busy || a->defaults_busy==2) {a->close_pending=1;text(a,C_STATUS,_("Waiting for Control Panel operations to finish..."));return 0;}
    if (a->remove_busy) { a->close_pending=1; text(a,C_STATUS,_("Waiting for the program removal to finish...")); return 0; }   /* fx-accuninst G9 */
    if (a->setup_busy) { a->close_pending=1; text(a,C_STATUS,_("Waiting for component changes to finish...")); return 0; }
    if (a->pack_busy) { a->close_pending=1; text(a,C_STATUS,_("Waiting for the driver installation to finish...")); return 0; }   /* fx-ndis round 14 */
    if (a->regional_saving) { a->close_pending=1; text(a,C_STATUS,_("Waiting for regional settings to finish saving...")); return 0; }
    if (a->game_save) {
        game_note(a,_("Waiting for game properties to finish saving..."));return 0;
    }
    a->close_pending = 1; a->display_accept = a->navigation_pending = 0;
    /* Adopt an admitted account change and queue its session notice first. */
    if (a->account_busy || a->account_notice_pending) return 0;
    if (!cp_display_leave(a)) return 0;
    preferences_discard(a);
    a->close_pending = 0; a->quit = 1; return 1;
}
/* fx-accuninst G9: the host's removal worker finished (result as
 * program_remove would have returned it). */
void cp_program_removed(struct cp_app *a, int result)
{
    a->remove_busy=0;
    if (a->host.programs_changed) a->host.programs_changed(a->host.ctx);
    if (a->page==CP_UNINSTALL && !a->setup_tab) build(a);
    char status[96];
    snprintf(status,sizeof(status),result ? _("Removal incomplete: %s. Refresh and try again.") : _("Program removed."),result ? ciuki_strerror(-result) : "");
    text(a,C_STATUS,status);
}
void cp_settings_saved(struct cp_app *a, int error)
{
    preferences_done(a,error);
    if(a->dt_saving) {
        a->dt_saving=0;
        if(!error) {
            a->dt_clock_24h_saved=a->cfg.clock_24h; a->dt_clock_seconds_saved=a->cfg.clock_seconds;
            if(a->dt_accept) a->quit=1;
        }
        if(error) a->close_pending=a->navigation_pending=0;
        a->dt_accept=0; dt_sync(a);
    }
    if (!error) a->settings_directory_reported=0;
    if (a->regional_saving) {
        a->regional_saving=0;
        if (!error && a->regional_accept) a->quit=1;
        if (!error) { a->cfg.regional=a->regional_edit=a->regional_pending; a->regional_language_saved=a->regional_language; }
        if(error) a->close_pending=a->navigation_pending=0;
        a->regional_accept=0;
    }
    if (a->display_write) {
        a->display_write = 0;
        if(!error) cp_display_checkpoint(a);
        if (error) {
            a->display_accept = 0; a->display_dirty = 1; a->close_pending = a->navigation_pending = 0;
            if (a->display_leaving) { a->display_preview=1; a->display_leaving=0; }
        }
    }
    if (a->mode_state==CP_MODE_SAVE) { cp_display_saved(a,error); return; }
    if (!error && cp_display_partial_report(a)) { cp_display_sync(a); return; }   /* fx-settings-save */
    if (error) a->display_partial=0;
    if (!error && a->display_accept) cp_display_accept(a);
    if (error) {
        if (error<0) error=-error;
        char body[256];
        if (error==EISDIR) snprintf(body,sizeof(body),"%s: %s (%d)",profile_settings(),ciuki_strerror(error),error);
        else snprintf(body,sizeof(body),"%s (%d)",ciuki_strerror(error),error);
        text(a,C_STATUS,body);
        if (error!=EISDIR || !a->settings_directory_reported)
            du_message(a->ui,D_INFO,_("Settings not saved"),body,DU_DLG_ICON_ERROR,NULL,0,0,0);
        if (error==EISDIR) a->settings_directory_reported=1;
    } else {
        text(a,C_STATUS,(a->preferences ? a->preferences->reload_error : a->settings_reload_error) ?
            _("Settings saved. Choose Apply to retry updating the desktop.") : _("Settings saved and applied."));
    }
    cp_display_sync(a);
    preferences_sync(a);
    regional_sync(a);
    dt_sync(a);
}

/* ---- display preview ---- */
/* The desktop colour as the desktop paints it: the unchanged default
 * follows the theme's desktop (shell.c desktop_colour). */
static uint32_t desktop_colour(const struct cp_app *a, const struct desk_theme *t)
{
    return a->cfg.desktop_color == CFG_DESKTOP_COLOR ? t->desktop : a->cfg.desktop_color;
}
static const struct desk_theme *chosen(const struct cp_app *a)
{ const struct desk_theme *t = desk_theme_named(a->cfg.theme); return t ? t : desk_theme; }
static void preview_build(struct cp_app *a)
{
    uint32_t sw = a->host.screen_w ? a->host.screen_w : 1024, sh = a->host.screen_h ? a->host.screen_h : 768;
    if (a->cfg.wallpaper[0] == '/') {
        /* Image wallpapers: decode once per path (kept across theme, mode and
         * colour changes) and render straight at preview size. A full-screen
         * fill of the 1448x1086 default scene followed by a 1024x768 -> 192x144
         * downscale took seconds under TCG and the window opened black
         * (lead fix, 2026-10-12). */
        if (a->host.decode_begin) {
            /* Worker job: decode (when needed) and resample off the UI thread. Show the desktop colour now,
             * wait for a completion descriptor, never decode or resample here. */
            int have = a->image.pixels && !strncmp(a->image_path, a->cfg.wallpaper, sizeof(a->image_path));
            int failed = !have && !strncmp(a->decode_failed, a->cfg.wallpaper, sizeof(a->decode_failed));
            if (!failed && !a->decode_wait) {
                struct cp_preview_req req; cp_preview_request(a, &req, have);
                if (!a->host.decode_begin(a->host.ctx, &req)) {
                    if (have) memset(&a->image, 0, sizeof(a->image));   /* moved to the worker */
                    a->wait_req = req; a->wait_req.image = (struct desk_image){0};
                    a->decode_wait = 1; snprintf(a->decode_path, sizeof(a->decode_path), "%s", a->cfg.wallpaper);
                } else if (!have) snprintf(a->decode_failed, sizeof(a->decode_failed), "%s", a->cfg.wallpaper);
            }
            /* The previous preview stays while a render-only job runs; otherwise the desktop colour. */
            int keep = have || (a->decode_wait && !strncmp(a->image_path, a->cfg.wallpaper, sizeof(a->image_path)));
            if (!keep) for (size_t i = 0; i < 192 * 144; i++) a->preview[i] = desktop_colour(a, chosen(a));
            a->preview_valid = 1;
            return;
        }
        if (!a->image.pixels || strncmp(a->image_path, a->cfg.wallpaper, sizeof(a->image_path))) {
            desk_image_free(&a->image);
            if (a->host.decode && strncmp(a->decode_failed, a->cfg.wallpaper, sizeof(a->decode_failed)))
                a->host.decode(a->host.ctx, a->cfg.wallpaper, &a->image);
            snprintf(a->image_path, sizeof(a->image_path), "%s", a->cfg.wallpaper);
        }
        uint32_t bar = sh ? (32u * 144u) / sh : 6;
        desk_wallpaper_render_pattern(a->preview, 192, 144, bar, bar, a->cfg.wallpaper, a->cfg.wallpaper_mode,
                              desktop_colour(a, chosen(a)), &a->image, a->host.portrait,a->cfg.wallpaper_pattern);
        a->preview_valid = 1;   /* no alpha: the scaled path never carried one either */
        return;
    }
    uint32_t *full = malloc((size_t)sw * sh * 4u);
    if (full) {
        desk_wallpaper_render_pattern(full, sw, sh, 32, 32, a->cfg.wallpaper, a->cfg.wallpaper_mode, desktop_colour(a, chosen(a)), &a->image, a->host.portrait,a->cfg.wallpaper_pattern);
        struct desk_image src = {full, sw, sh};
        for (size_t i = 0; i < (size_t)sw * sh; i++) full[i] |= 0xff000000u;
        desk_image_scale(&src, a->preview, 192, 144, CFG_WALL_STRETCH, desktop_colour(a, chosen(a)));
        free(full);
    } else for (size_t i = 0; i < 192 * 144; i++) a->preview[i] = desktop_colour(a, chosen(a));
    a->preview_valid = 1;
}
/* f2-88b: the 192x144 preview as one clipped row copy per scanline (was 27,648 one-pixel fills). */
static void preview_blit(struct du_canvas *c, int x, int y, const uint32_t *src)
{
    int x0 = x < c->clip.x ? c->clip.x : x, x1 = x + 192 > c->clip.x + c->clip.w ? c->clip.x + c->clip.w : x + 192;
    int y0 = y < c->clip.y ? c->clip.y : y, y1 = y + 144 > c->clip.y + c->clip.h ? c->clip.y + c->clip.h : y + 144;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->width) x1 = c->width;
    if (y1 > c->height) y1 = c->height;
    if (x1 <= x0 || y1 <= y0) return;
    for (int row = y0; row < y1; row++)
        memcpy(c->pixels + (size_t)row * (size_t)c->width + (size_t)x0, src + (row - y) * 192 + (x0 - x), (size_t)(x1 - x0) * sizeof(uint32_t));
}
static void put(struct du_canvas *c, int x, int y, int w, int h, uint32_t colour) { du_fill(c, (struct du_rect){x, y, w, h}, colour); }
/* A live miniature of the selected built-in saver, clipped to the CRT. */
static void saver_monitor(struct cp_app *a, struct du_canvas *c)
{
    du_fill(c,(struct du_rect){198,44,164,126},DU_FACE);
    du_edge(c,(struct du_rect){198,44,164,126},DU_RAISED);
    du_edge(c,(struct du_rect){206,52,148,112},DU_SUNKEN);
    struct du_rect screen={208,54,144,108}, clip=c->clip;
    c->clip=du_intersection(clip,screen); du_fill(c,screen,0xff000000u);
    uint64_t frame=a->ui->now/50000000ull;
    unsigned sw=a->host.screen_w ? a->host.screen_w : 1024,sh=a->host.screen_h ? a->host.screen_h : 768;
    if (!a->cfg.saver_enabled) {
        du_fill(c,screen,desk_theme->desktop);
        du_text_fit(c,224,104,112,"CiukiOS",DU_HILITE);
    } else if (a->cfg.saver_kind==1 && a->host.portrait) {
        struct desk_saver_sprite logo=desk_saver_logo(sw,sh,frame);
        /* Render the same bouncing portrait in miniature, nearest neighbour. */
        int x=screen.x+logo.x*screen.w/(int)sw,y=screen.y+logo.y*screen.h/(int)sh;
        int w=(int)logo.size*screen.w/(int)sw,h=(int)logo.size*screen.h/(int)sh;
        for (int j=0;j<h;j++) for (int i=0;i<w;i++)
            du_fill(c,(struct du_rect){x+i,y+j,1,1},a->host.portrait[(j*256/h)*256+i*256/w]);
    } else if (a->cfg.saver_kind==2) {
        for (unsigned k=0;k<96;k++) {
            struct desk_saver_sprite star=desk_saver_star(sw,sh,frame,k);
            if (star.x<0 || star.y<0 || star.x>=(int)sw || star.y>=(int)sh) continue;
            du_fill(c,(struct du_rect){screen.x+star.x*screen.w/(int)sw,screen.y+star.y*screen.h/(int)sh,1,1},star.colour);
        }
    }
    c->clip=clip;
    struct du_widget *combo=du_get(a->ui,CP_SAVER_KIND);
    if (combo) {
        struct du_rect b=combo->box;
        du_well(c,b,DU_WINDOW);
        du_text(c,b.x+5,b.y+8,combo->text,DU_INK);
        du_raised(c,(struct du_rect){b.x+b.w-22,b.y+2,20,b.h-4},combo->pressed,combo->hot);
        du_triangle(c,b.x+b.w-12,b.y+b.h/2,1,3,DU_INK);
        if (a->ui->focus==(int)(combo-a->ui->widgets)) du_dotted(c,(struct du_rect){b.x+3,b.y+3,b.w-28,b.h-6});
    }
    for (int id=CP_SAVER_UP;id<=CP_SAVER_DOWN;id++) {
        struct du_widget *arrow=du_get(a->ui,id);
        if (arrow) {
            du_raised(c,arrow->box,arrow->pressed,arrow->hot);
            du_triangle(c,arrow->box.x+10,arrow->box.y+6,id==CP_SAVER_UP ? 0 : 1,3,arrow->disabled ? DU_GRAY : DU_INK);
        }
    }
    du_fill(c,(struct du_rect){260,170,40,5},DU_SHADOW);
    du_edge(c,(struct du_rect){244,175,72,5},DU_RAISED_THIN);
}

static void paint(struct du_ui *u, void *user)
{
    struct cp_app *a = user;
    struct du_canvas *c = &u->canvas;
    taxonomy_paint(a);
    user_paint(a);
    provider_paint(a);
    certificates_paint(a);
    dun_paint(a);
    np_paint(a);
    if (cp_display_page(a->page) && a->display_tab==CP_SCREEN_SETTINGS) {
        /* A monitor preview, like the Settings sheet in Windows 98. */
        int width=CP_MONITOR_W,height=CP_MONITOR_H;
        if(a->display.width && a->display.height) {
            height=width*(int)a->display.height/(int)a->display.width;
            if(height>CP_MONITOR_H) {height=CP_MONITOR_H;width=height*(int)a->display.width/(int)a->display.height;}
        }
        int center=CP_MONITOR_CX,x=center-width/2,y=CP_MONITOR_Y;
        du_raised(c,(struct du_rect){x-8,y-8,width+16,height+16},0,0);
        put(c,x,y,width,height,chosen(a)->desktop);
        du_edge(c,(struct du_rect){x-2,y-2,width+4,height+4},DU_SUNKEN);
        put(c,center-16,y+height+8,32,8,DU_SHADOW);
        du_raised(c,(struct du_rect){center-32,y+height+16,64,6},0,0);
    } else if (cp_display_page(a->page) && a->display_tab==CP_SCREEN_SAVER) saver_monitor(a,c);
    else if (cp_display_page(a->page) && a->display_tab == CP_BACKGROUND) {
        if (!a->preview_valid) {
            /* An image wallpaper not decoded yet: paint the desktop colour now and
             * decode after this frame (timer), so the window never opens black
             * (reading and decoding the 2.5 MB default scene takes seconds under TCG). */
            if (a->cfg.wallpaper[0] == '/' && a->preview_pending == 0 && !a->decode_wait &&   /* 0 never scheduled, 1 scheduled, 2 fired */
                (!a->image.pixels || strncmp(a->image_path, a->cfg.wallpaper, sizeof(a->image_path)))) {
                for (size_t i = 0; i < 192 * 144; i++) a->preview[i] = desktop_colour(a, chosen(a));
                a->preview_pending = 1; a->preview_valid = 1;
                du_timer_start(u, CP_T_PREVIEW, 20000000ull, 0);
            } else { preview_build(a); a->preview_pending = 0; }
        }
        /* A small monitor: bezel, screen, stand. */
        put(c, 24, 44, 208, 160, DU_FACE);
        du_edge(c, (struct du_rect){24, 44, 208, 160}, DU_RAISED);
        du_edge(c, (struct du_rect){30, 50, 196, 148}, DU_SUNKEN);
        preview_blit(c, 32, 52, a->preview);
        put(c, 108, 204, 40, 6, DU_SHADOW); put(c, 92, 210, 72, 4, DU_FACE); du_edge(c, (struct du_rect){92, 210, 72, 5}, DU_RAISED_THIN);
        /* The chosen theme in miniature: top bar with the Start tab (fx-startbar: flush left, full bar
         * height, rounded right end), taskbar and a window. */
        const struct desk_theme *t = chosen(a);
        struct desk_paint pp = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
        put(c, 32, 52, 192, 6, t->topbar); put(c, 32, 57, 192, 1, t->topbar_edge);
        put(c, 32, 52, 15, 5, t->start); put(c, 47, 53, 1, 3, t->start);
        put(c, 32, 190, 192, 6, t->taskbar);
        put(c, 40, 132, 70, 50, t->face); du_outline(c, (struct du_rect){40, 132, 70, 50}, t->frame);
        if (t->title_style == DESK_TITLE_HGRADIENT) desk_paint_hgradient(&pp, 41, 133, 68, 8, t->title[0], t->title[1]);
        else desk_paint_vgradient(&pp, 41, 133, 68, 8, t->title[0], t->title[1]);
        if (t->title_style != DESK_TITLE_FLAT) {   /* fx-arcade: the caption's four stripes in miniature (none in High Contrast) */
            static const uint32_t stripes[4] = {0xf6dfb6u, 0xf0a83cu, 0xe2654bu, 0x3fb8a6u};
            for (int k = 0; k < 4; k++) for (int r = 0; r < 8; r++) put(c, 92 + 3 * k - r / 3, 133 + r, 3, 1, stripes[k]);
        }
        put(c, 44, 143, 62, 37, t->window);
        for (int k = 0; k < 6; k++) {
            struct du_widget *w = du_get(u, C_COL0 + k);
            if (!w || w->hidden) continue;
            put(c, w->box.x + 4, w->box.y + 4, w->box.w - 8, w->box.h - 8, k ? swatches[k] : chosen(a)->desktop);
            du_outline(c, (struct du_rect){w->box.x + 3, w->box.y + 3, w->box.w - 6, w->box.h - 6}, DU_DARK);
            if (swatches[k] == a->cfg.desktop_color) du_outline(c, (struct du_rect){w->box.x - 1, w->box.y - 1, w->box.w + 2, w->box.h + 2}, DU_SELECT);
        }
    } else if (a->page == CP_DATETIME) {
        dt_paint(a, c);
    } else if (cp_display_page(a->page) && a->display_tab == CP_APPEARANCE) {
        const struct ap_item *v=&a->cfg.appearance.item[a->appearance_item];
        struct desk_paint target={c->pixels,c->width,c->height,c->clip.x,c->clip.y,c->clip.w,c->clip.h};
        desk_paint_hgradient(&target,316,72,206,40,v->colour,v->gradient);
        du_text_fit(c,324,86,190,_("Appearance sample"),v->text);
    }
    else if(a->page==CP_FONTS) cp_fonts_paint(a,c);
    else if (a->page == CP_SYSTEM && a->system_tab == 0 && a->host.portrait) {
        du_edge(c, (struct du_rect){22, 46, 100, 100}, DU_SUNKEN);
        struct du_rect r=du_intersection(c->clip,(struct du_rect){24,48,96,96});
        for (int y=r.y;y<r.y+r.h;y++) {
            const uint32_t *src=a->host.portrait+((y-48)*256/96)*256;
            uint32_t *dst=c->pixels+(size_t)y*c->width;
            for (int x=r.x;x<r.x+r.w;x++) dst[x]=src[(x-24)*256/96];
        }
        du_text_font(c, desk_theme->font_large, 140, 50, "CiukiOS", DU_SELECT);
    }
}

/* ---- state to widgets ---- */
/* fx-cpfunc (design language, "Settings controls"; reference fx-w98ui): an on/off setting is a
 * check box whose label names the setting; its state is the check mark, never a push button
 * reading "Name: On". */
static void check_value(struct cp_app *a, int id, int on)
{ struct du_widget *w = du_get(a->ui, id); if (w && w->kind == DU_CHECKBOX) w->value = !!on; }
static void sync(struct cp_app *a)
{
    struct du_ui *u=a->ui;
    struct visual_state { int value,disabled,def; unsigned active; } before[DU_WIDGETS];
    for (unsigned i=0;i<u->count;i++) before[i]=(struct visual_state){u->widgets[i].value,u->widgets[i].disabled,u->widgets[i].def,u->widgets[i].active};
    struct du_widget *w;
    int t = cfg_theme_index(a->cfg.theme);
    for (int k = 0; k < CFG_THEMES; k++) a->theme_items[k].selected = k == t;
    if ((w = du_get(u, C_THEME))) w->active = t < 0 ? 0 : (unsigned)t;
    if (wallpaper_remember(a) && (w=du_get(u,C_WALL))) {
        unsigned count=wallpaper_count(a);
        items(a->wall_items,a->wall_labels,count,wall_label,a);
        w->count=count; u->dirty=1;
    }
    unsigned wall = 0;
    for (unsigned k = 0; k < wallpaper_count(a); k++) {
        char spec[CFG_PATH_MAX];
        (void)wallpaper_spec(a,k,spec,sizeof(spec));
        a->wall_items[k].selected = !strcmp(spec, a->cfg.wallpaper);
        if (a->wall_items[k].selected) wall = k;
    }
    if ((w = du_get(u, C_WALL))) { w->active = wall; du_list_ensure(w, wall); }
    for (int k = 0; k < CP_POSITIONS; k++) if ((w = du_get(u, C_POS0 + k))) w->def = mode_order[k] == a->cfg.wallpaper_mode;
    static const int rgb_ids[3]={C_RGB_R,C_RGB_G,C_RGB_B};
    for (unsigned k=0;k<3;k++) if ((w=du_get(u,rgb_ids[k]))) w->value=(int)((a->cfg.desktop_color>>(16-k*8))&255u);
    check_value(a, C_ICONS, a->cfg.desktop_icons);
    if ((w=du_get(u,CP_WALL_PATTERN))) {
        du_combo_set(w,a->pattern_items,DESK_WALL_PATTERNS,a->cfg.wallpaper_pattern);
        w->disabled=strcmp(a->cfg.wallpaper,"none") && a->cfg.wallpaper_mode!=CFG_WALL_CENTER;
    }
    char s[64];
    if ((w = du_get(u, C_SPEED))) w->value = a->cfg.mouse_spi_speed - 1;
    snprintf(s, sizeof(s), _("%d of %d%s"), a->cfg.mouse_spi_speed, 20, a->cfg.mouse_spi_speed == 10 ? _(" (normal)") : ""); text(a, C_SPEED_V, s);
    if ((w=du_get(u,C_MOUSE_ACCEL))) du_combo_set(w,a->mouse_accel_items,3,a->cfg.mouse_acceleration);
    if ((w = du_get(u, C_DBL))) w->value = (a->cfg.double_click_ms - 200) / 100;
    snprintf(s, sizeof(s), "%d ms", a->cfg.double_click_ms); text(a, C_DBL_V, s);
    if (a->page==CP_MOUSE || a->page==CP_KEYBOARD) {
        if ((w=du_get(u,C_REPEAT_DELAY))) w->value=a->cfg.repeat_delay;
        if ((w=du_get(u,C_REPEAT_SPEED))) w->value=a->cfg.repeat_speed;
        if ((w=du_get(u,C_BLINK))) w->value=a->cfg.cursor_blink_ms/100;
        if ((w=du_get(u,C_SWAP))) w->value=a->cfg.mouse_swap;
        if ((w=du_get(u,C_TRAILS))) w->value=a->cfg.mouse_trails>1 ? a->cfg.mouse_trails-1 : 0;
        if ((w=du_get(u,C_WHEEL))) w->value=a->cfg.wheel_lines;
        if ((w=du_get(u,C_LAYOUT_SWITCH))) du_combo_set(w,a->switch_items,3,a->cfg.layout_switch);
        if ((w=du_get(u,C_KEY_INDICATOR))) w->value=a->cfg.language_indicator;
        unsigned scheme=(unsigned)a->cfg.pointer_scheme<CFG_POINTER_BUILTINS ? (unsigned)a->cfg.pointer_scheme : 0;
        snprintf(s,sizeof(s),_("Scheme: %s"),a->cfg.pointer_name[0] ? a->cfg.pointer_name : D_("desktop", cfg_pointer_names[scheme]));   /* fx-l10n: names owned by the desktop catalog */
        text(a,C_POINTER_SCHEME_L,s);
    }
    if (a->page==CP_KEYBOARD) {
        if (a->key_selected<0 || a->key_selected>=CFG_KEYS_COUNT ||
            !(a->cfg.keyboard_mask&(1u<<a->key_selected))) a->key_selected=a->cfg.keyboard;
        a->key_count=0;
        for (int k=0;k<CFG_KEYS_COUNT;k++) if (a->cfg.keyboard_mask&(1u<<k)) {
            int row=a->key_count++;a->key_ids[row]=k;
            snprintf(a->key_labels[row],sizeof(a->key_labels[row]),"%s%s",D_("desktop", cfg_keyboard_labels[k]),
                k==a->cfg.keyboard_default ? _(" (Default)") : "");
            a->key_items[row].text[0]=a->key_labels[row];a->key_items[row].selected=k==a->key_selected;
        }
        if ((w=du_get(u,C_KEY))) {
            w->count=(unsigned)a->key_count;
            for (int row=0;row<a->key_count;row++) if (a->key_ids[row]==a->key_selected) w->active=(unsigned)row;
            du_list_ensure(w,w->active);du_invalidate(u,w->box);
        }
        if ((w=du_get(u,C_KEY_CHOICE))) du_combo_set(w,a->layout_items,CFG_KEYS_COUNT,a->layout_choice);
        if ((w=du_get(u,C_KEY_REMOVE))) w->disabled=a->key_count==1;
    }
    if(a->page==CP_MOUSE) {
        if(a->cfg.mouse_trails<2) snprintf(s,sizeof(s),_("Pointer trails: Off"));
        else snprintf(s,sizeof(s),_("Pointer trails: %d"),a->cfg.mouse_trails);
        text(a,1510,s);
        if(a->cfg.wheel_lines==101) snprintf(s,sizeof(s),_("Scroll: one page"));
        else snprintf(s,sizeof(s),_("Scroll: %d lines"),a->cfg.wheel_lines);
        text(a,1511,s);
    }
    if ((w = du_get(u, C_VOL))) { w->value = a->volume; w->disabled = !a->mixer_ok; }
    snprintf(s, sizeof(s), "%d%%", a->volume); text(a, C_VOL_V, s);
    check_value(a, C_MUTE, a->muted);
    if ((w = du_get(u, C_MUTE))) w->disabled = !a->mixer_ok;
    text(a, C_AUDIO, a->mixer_ok ? _("Choose Apply to use the selected volume and sounds.") : _("No sound device is available. Check System > Device Manager."));
    for (unsigned k = 0; k < SOUND_EVENTS; k++) a->sound_items[k].selected = k == a->sound_selected;
    if ((w = du_get(u,C_SOUND_LIST))) w->active = a->sound_selected;
    if ((w = du_get(u,C_SOUND_ENABLED))) w->value = a->sounds.enabled;
    struct sound_scheme defaults; sound_defaults(&defaults);
    unsigned scheme = !a->sounds.enabled ? 1 : memcmp(defaults.file,a->sounds.file,sizeof(defaults.file)) ? 2 : 0;
    for (unsigned k=0;k<a->sound_name_count;k++)
        if (!strcmp(a->sound_named,a->sound_names[k])) scheme=k+3;
    for (unsigned k = 0; k < 3+a->sound_name_count; k++) a->scheme_items[k].selected = k == scheme;
    if ((w=du_get(u,C_SCHEME_DELETE))) w->disabled=scheme<3;
    if ((w = du_get(u,C_SCHEME))) { w->active = scheme; du_list_ensure(w,scheme); }
    if ((w = du_get(u,C_UI_VOL))) w->value = a->sounds.volume;
    int sound_pending=a->preferences && !preferences_sound_equal(&a->preferences->sounds,&a->sounds);
    if((w=du_get(u,C_SOUND_TEST))) w->disabled=!a->mixer_ok || sound_pending || !a->sounds.file[a->sound_selected][0];
    if(a->page==CP_SOUNDS && sound_pending) text(a,C_AUDIO,_("Apply the sound changes before previewing them."));
    snprintf(a->sound_volume_label,sizeof(a->sound_volume_label),"%d%%",a->sounds.volume);
    text(a,C_UI_VOL_V,a->sound_volume_label);
    for (unsigned k = 0; k < SOUND_EVENTS; k++) a->sound_items[k].text[1] = a->sounds.file[k][0] ? a->sounds.file[k] : _("(None)");
    if ((w = du_get(u,C_HARDWARE))) w->disabled = a->audio_testing || !a->mixer_ok;
    check_value(a, C_H24, a->cfg.clock_24h);
    check_value(a, C_SECONDS, a->cfg.clock_seconds);
    if ((w = du_get(u,C_TASKBAR_CLOCK))) w->value = a->cfg.taskbar_clock;
    if ((w = du_get(u,C_QUICK_LAUNCH))) w->value = a->cfg.quick_launch;
    if ((w=du_get(u,C_TASKBAR_TOP))) w->value=a->cfg.taskbar_top;
    if ((w=du_get(u,C_TASKBAR_AUTOHIDE))) w->value=a->cfg.taskbar_autohide;
    if ((w=du_get(u,C_START_SMALL))) w->value=a->cfg.start_small;
    if (a->page==CP_NOTIFICATIONS) nf_sync(a);   /* fx-notify: a mute added by the desktop shows up */
    if(a->page==CP_ACCESS) ac_sync(a);
    cp_display_sync(a);
    preferences_sync(a);
    for (unsigned i=0;i<u->count;i++) {
        struct du_widget *v=&u->widgets[i];
        if (v->value!=before[i].value || v->disabled!=before[i].disabled || v->def!=before[i].def || v->active!=before[i].active) du_invalidate_widget(u,v->id);
    }
    if (cp_display_page(a->page) && !a->preview_valid) {
        du_invalidate(u,(struct du_rect){24,44,208,188});
        for (int i=0;i<6;i++) { struct du_widget *v=du_get(u,C_COL0+i); if (v && !v->hidden) du_invalidate(u,(struct du_rect){v->box.x-1,v->box.y-1,v->box.w+2,v->box.h+2}); }
    }
}
void cp_audio_result(struct cp_app *a, int result)
{
    a->audio_testing = 0;
    struct ciuki_audio_diagnostics d = {0};
    int read = a->host.audio_diagnostics ? a->host.audio_diagnostics(a->host.ctx, &d) : -1;
    char message[512];
    if (read || d.version != 1 || d.size != sizeof(d)) {
        snprintf(message, sizeof(message), _("1 kHz tone result: %d\nKernel audio diagnostics unavailable (error %d)."), result, read);
    } else {
        int compared = a->audio_before_ok && d.codec_id == a->audio_before.codec_id &&
                       d.fetched_frames >= a->audio_before.fetched_frames && d.irqs >= a->audio_before.irqs;
        uint64_t fetched = compared ? d.fetched_frames - a->audio_before.fetched_frames : 0;
        uint64_t irqs = compared ? d.irqs - a->audio_before.irqs : 0;
        snprintf(message, sizeof(message),
                 _("1 kHz tone result: %d\nController: %04x:%04x  Codec: %08x\n"
                 "DMA advanced: %s (%llu frames)\nIRQs received: %s (%llu, line %u)\n"
                 "CIV: %u  PICB: %u  Kernel error: %d\nPower: %04x  Master: %04x  PCM: %04x\nRate: %u\n"
                 "Backend: %s%s\nKernel observations; check whether the tone was heard."),
                 result, d.controller >> 16, d.controller & 0xffff, d.codec_id,
                 compared ? fetched ? C_("audio diag", "yes") : C_("audio diag", "no") : C_("audio diag", "unknown"), (unsigned long long)fetched,
                 compared ? irqs ? C_("audio diag", "yes") : C_("audio diag", "no") : C_("audio diag", "unknown"), (unsigned long long)irqs, d.irq_line,
                 d.civ, d.picb, d.last_error, d.power, d.master, d.pcm, d.rate,
                 d.flags & CIUKI_AUDIO_DIAG_READY ? C_("audio diag", "ready") : C_("audio diag", "unavailable"),
                 d.flags & CIUKI_AUDIO_DIAG_QUARANTINE ? _(", quarantined") : "");
    }
    const char *const buttons[] = {"OK"};
    du_message(a->ui, 899, _("Test audio hardware"), message, DU_DLG_ICON_INFO, buttons, 1, 0, 0);
    text(a,C_STATUS,result ? _("Audio test failed; see hardware diagnostics.") : _("Audio test finished; see hardware diagnostics."));
    sync(a);
}
/* Browse owns a private path until its completion; no UI/settings reads on
 * the worker. A page or pointer-settings change invalidates its result. */
static void pointer_validate(void *ctx)
{
    struct cp_app *a=ctx;
    struct desk_pointer_image *p=desk_pointer_read(a->pointer_path);
    a->pointer_valid=p!=NULL;
    free(p);
}
static void pointer_browse_poll(struct cp_app *a)
{
    if (!cp_job_ready(&a->pointer_job)) return;
    cp_job_finish(&a->pointer_job);
    if (a->pointer_submitted!=a->pointer_generation || a->page!=CP_MOUSE || a->mouse_tab!=1) return;
    if (!a->pointer_valid || cfg_pointer_browse(&a->cfg,a->pointer_requested_role,a->pointer_path))
        text(a,C_STATUS,_("Choose a valid CUR or ANI cursor (up to 64 pixels)."));
    else { a->cfg.pointer_name[0]=0; changed(a); build(a); }
}
/* fx-uaccounts: adopt every finished worker result (User Accounts / Users,
 * Network, Game properties). The native loop calls this on every turn after
 * a completion wake-up, on every page: these pages have no one-second
 * heartbeat, so adoption must never depend on cp_tick. */
void cp_jobs_poll(struct cp_app *a)
{
    settings_refresh(a);
    /* fx-ndis round 14: the driver installation owns its progress dialog,
     * so its completion is adopted while that dialog is open. */
    cp_pack_poll(a);
    /* Every caller, including cp_tick, must preserve modal/capture ownership. */
    if (a->ui->capture>=0 || a->ui->dialog.kind) return;
    if (a->device_refresh_pending) cp_device_refresh(a);
    codec_poll(a);
    pointer_browse_poll(a);
    user_poll(a);
    network_poll(a);
    provider_poll(a);
    certificates_poll(a);
    dun_poll(a);
    np_poll(a);
    mm_poll(a);
    dp_poll(a);   /* cpaudit */
    sf_poll(a);
    dun_tick(a);
    game_poll(a);
    setup_poll(a);
}
void cp_tick(struct cp_app *a)
{
    cp_jobs_poll(a);
    if (a->page==CP_JOYSTICK) {
        if (a->joystick_save_pending && !a->joystick_busy && !a->joystick_calibrating) {
            struct ciuki_joystick_control c={.version=CIUKI_JOYSTICK_VERSION,.size=sizeof(c),.operation=CIUKI_JOY_SAVE_STATUS};
            (void)joystick_send(a,&c);
        } else if (!a->game_open) joystick_query(a,CIUKI_JOY_QUERY);
    }
    if (a->page==CP_PCCARD) pccard_tick(a);
    if (a->close_pending && !a->display_write && !a->mode_state) cp_close(a);
    if (a->navigation_pending && !a->display_write && !a->mode_state) {
        int page=a->next_page; a->navigation_pending=0; cp_open(a,page);
    }
    if (a->page == CP_SOUNDS && a->host.mixer && a->ui->capture < 0 && !preferences_dirty(a)) {
        int volume, mute;
        if (!a->host.mixer(a->host.ctx, &volume, &mute) &&
            (a->volume != volume || a->muted != mute)) {
            a->volume = volume; a->muted = mute;
            if(a->preferences) { a->preferences->volume=volume; a->preferences->muted=mute; }
            sync(a);
        }
    }
    if (a->page==CP_MULTIMEDIA && a->ui->capture<0 && a->endpoint_count[1] && a->host.audio_line) {
        const struct ciuki_audio_endpoint *ep=&a->endpoints[1][a->endpoint_selected[1]];
        if ((ep->flags&CIUKI_ENDPOINT_GAIN) && ep->source<4) {
            static const unsigned lines[]={CIUKI_MIXER_MIC,CIUKI_MIXER_LINE,CIUKI_MIXER_CD,CIUKI_MIXER_WAVE};
            struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=lines[ep->source],.recording=1};
            struct du_widget *w=du_get(a->ui,C_MM_GAIN);
            if (w && !preferences_line_read(a,&line) && line.available && w->value!=(int)((line.left+line.right)/2)) {
                w->value=(int)((line.left+line.right)/2); du_invalidate(a->ui,w->box);
            }
        }
    }
    if (a->page == CP_POWER) { pw_tick(a); return; }
    if (a->page==CP_DATETIME) { dt_tick(a); return; }
    if (a->page==CP_ACCESS) { ac_tick(a); return; }
    if (a->page!=CP_SYSTEM) return;
    char previous[sizeof(a->clock_line)]; memcpy(previous,a->clock_line,sizeof(previous));
    uint64_t t = a->host.now ? a->host.now(a->host.ctx) : 0;
    const char *const wd[] = {_("Sunday"), _("Monday"), _("Tuesday"), _("Wednesday"), _("Thursday"), _("Friday"), _("Saturday")};
    const char *const mo[] = {_("January"), _("February"), _("March"), _("April"), _("May"), _("June"), _("July"), _("August"), _("September"), _("October"), _("November"), _("December")};
    unsigned h = (unsigned)(t / 3600 % 24), m = (unsigned)(t / 60 % 60), sec = (unsigned)(t % 60);
    if (a->cfg.clock_24h) snprintf(a->clock_line, sizeof(a->clock_line), a->cfg.clock_seconds ? "%02u:%02u:%02u" : "%02u:%02u", h, m, sec);
    else if (a->cfg.clock_seconds) snprintf(a->clock_line, sizeof(a->clock_line), "%u:%02u:%02u %s", h % 12 ? h % 12 : 12, m, sec, h < 12 ? "AM" : "PM");
    else snprintf(a->clock_line, sizeof(a->clock_line), "%u:%02u %s", h % 12 ? h % 12 : 12, m, h < 12 ? "AM" : "PM");
    int64_t z = (int64_t)(t / 86400) + 719468, era = z / 146097, doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int day = (int)(doy - (153 * mp + 2) / 5 + 1), month = (int)(mp < 10 ? mp + 3 : mp - 9), year = (int)(yoe + era * 400 + (month <= 2));
    snprintf(a->date_line, sizeof(a->date_line), "%s, %d %s %d (UTC)", wd[(t / 86400 + 4) % 7], day, mo[month - 1], year);
    text(a, C_DATE, a->date_line);
    if (a->page==CP_DATETIME && strcmp(previous,a->clock_line)) du_invalidate(a->ui,(struct du_rect){24,44,452,54});
    if (a->devices_ok && a->page == CP_SYSTEM) {
        uint64_t seconds = a->devices.uptime_ms / 1000;
        uint64_t current = a->host.monotonic ? a->host.monotonic(a->host.ctx) : a->ui->now;
        if (current >= a->snapshot_time) seconds += (current - a->snapshot_time) / 1000000000ull;
        char uptime[96]; snprintf(uptime, sizeof(uptime), P_("Uptime: %llu days, %02u:%02u:%02u", "Uptime: %llu days, %02u:%02u:%02u", (unsigned long)(seconds / 86400)), (unsigned long long)(seconds / 86400),
            (unsigned)(seconds / 3600 % 24), (unsigned)(seconds / 60 % 60), (unsigned)(seconds % 60));
        text(a, C_UPTIME, uptime);
    }
}
static void log_refresh(struct cp_app *a)
{
    static char bytes[CP_LOG_BYTES]; size_t length=0; uint32_t total=0;
    if (!a->log.text && du_ta_init(&a->log,CP_LOG_BYTES)) {
        snprintf(a->log_status,sizeof(a->log_status),_("The log view could not be allocated.")); return;
    }
    a->log.readonly=1;
    int error=a->host.log_read ? a->host.log_read(a->host.ctx,a->log_offset,bytes,sizeof(bytes),&length,&total) : -ENOSYS;
    if (!error && a->log_offset>=total && a->log_offset) {
        a->log_offset=total ? (total-1)/CP_LOG_BYTES*CP_LOG_BYTES : 0;
        error=a->host.log_read(a->host.ctx,a->log_offset,bytes,sizeof(bytes),&length,&total);
    }
    if (error || length>sizeof(bytes) || a->log_offset>total || length>total-a->log_offset) {
        if (!error) error=-EIO;
        snprintf(a->log_status,sizeof(a->log_status),_("Boot log unavailable: %s (%d)"),ciuki_strerror(error<0 ? -error : error),error<0 ? -error : error);
        a->log_total=0; du_ta_set_text(&a->log,"",0);
    } else {
        a->log_total=total;
        for (size_t k=0;k<length;k++) if (!bytes[k]) bytes[k]=' ';
        du_ta_set_text(&a->log,bytes,length);
        snprintf(a->log_status,sizeof(a->log_status),_("Boot log (read-only): bytes %u-%u of %u"),length ? a->log_offset+1 : 0,a->log_offset+(unsigned)length,total);
    }
    text(a,CP_LOG_STATUS,a->log_status);
    struct du_widget *w=du_get(a->ui,CP_LOG_PREV); if (w) w->disabled=!a->log_total || !a->log_offset;
    w=du_get(a->ui,CP_LOG_NEXT); if (w) w->disabled=!a->log_total || a->log_offset+a->log.len>=a->log_total;
    du_invalidate_widget(a->ui,CP_LOG_VIEW); du_invalidate_widget(a->ui,CP_LOG_PREV); du_invalidate_widget(a->ui,CP_LOG_NEXT);
}
static void menu_begin(struct cp_app *a)
{
    int r=a->host.menu_begin ? a->host.menu_begin(a->host.ctx,&a->menu_edit,a->menu_args) : -ENOSYS;
    if (r) text(a,C_STATUS,_("The Start menu operation could not be started. Try again."));
    else { a->menu_busy=1;text(a,C_STATUS,_("Updating Start menu...")); }
}
void cp_menu_poll(struct cp_app *a)
{
    if (!a->menu_busy || !a->host.menu_poll || !a->host.menu_poll(a->host.ctx,&a->menu)) return;
    a->menu_busy=0;
    if (!a->menu.error && a->menu.operation==SH_EDIT_CLEAR) {
        a->menu_cleared=1; a->cfg.recent_count=0; changed(a);
        if(a->preferences) (void)preferences_apply(a,0);
    }
    if (!a->menu.error && a->host.programs_changed && a->menu.operation!=SH_EDIT_REFRESH) a->host.programs_changed(a->host.ctx);
    if (a->page==CP_TASKBAR && a->taskbar_tab==1) build(a);
    text(a,C_STATUS,a->menu.error==-EACCES || a->menu.error==-EPERM ? _("This item is in the Start menu of all users. You must be an administrator to change it.") :
                    a->menu.error ? _("The Start menu operation failed. Check the path and try again.") : _("Start menu updated."));
}
static void menu_refresh(struct cp_app *a)
{
    if (a->menu_busy) return;
    memset(&a->menu_edit,0,sizeof(a->menu_edit));a->menu_edit.operation=SH_EDIT_REFRESH;menu_begin(a);
}
/* fx-settings-save: Taskbar Properties > Start Menu Programs edits the
 * logged-on user's own Start Menu (<profile>/Start Menu/Programs,
 * CSIDL_PROGRAMS), as Windows 98 with user profiles and Windows XP do; the
 * All Users folder is the machine's (an administrator's). Without a session
 * profile the All Users folder is the only one. */
static const char *menu_programs_folder(char out[CFG_PATH_MAX])
{ return profile_folder(out,CFG_PATH_MAX,"Start Menu/Programs") ? out : sh_programs_folder(); } /* l10n-ignore: profile folder names */
static int menu_folder_allowed(const char *folder)
{
    char own[CFG_PATH_MAX]; const char *roots[2]={sh_programs_folder(),menu_programs_folder(own)};
    if (strstr(folder,"/../")) return 0;
    for (unsigned i=0;i<2;i++) {
        size_t n=strlen(roots[i]);
        if (!strncmp(folder,roots[i],n) && (!folder[n] || folder[n]=='/')) return 1;
    }
    return 0;
}
static int taskbar_event(struct cp_app *a,const struct du_event *e)
{
    if (a->page!=CP_TASKBAR) return 0;
    struct du_ui *u=a->ui;
    if (e->id==CP_TASKBAR_TABS && e->type==DU_EV_SELECT && e->index>=0 && e->index<2) {
        a->taskbar_tab=e->index;build(a);if (a->taskbar_tab) menu_refresh(a);return 1;
    }
    if (a->menu_busy) {
        if (e->id>=CP_START_ADD && e->id<=CP_START_LIST) return 1;
        return 0;
    }
    switch (e->id) {
    case CP_START_LIST:
        if (e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->menu.count) {
            a->menu_selected=(unsigned)e->index;
            for (unsigned k=0;k<a->menu.count;k++) a->menu_items[k].selected=k==a->menu_selected;
        }return 1;
    case CP_START_ADD:
        if (e->type==DU_EV_ACTIVATE) du_file_dialog(u,CP_ADD_TARGET,0,_("Create Shortcut - select a program or document"),"/","",NULL,NULL);
        return 1;
    case CP_ADD_TARGET:
        if (e->type==DU_EV_DIALOG && !e->index && e->text) {
            if (strlen(e->text)>=sizeof(a->menu_target)) { text(a,C_STATUS,_("The target path is too long."));return 1; }
            strcpy(a->menu_target,e->text);
            du_input_box(u,CP_ADD_ARGS,_("Create Shortcut"),_("Arguments (leave empty for none):"),"");
        }return 1;
    case CP_ADD_ARGS:
        if (e->type==DU_EV_DIALOG && !e->index && e->text) {
            snprintf(a->menu_args,sizeof(a->menu_args),"%s",e->text);
            char own[CFG_PATH_MAX];
            du_input_box(u,CP_ADD_FOLDER,_("Select Program Folder"),_("Choose a folder in Start Menu/Programs (subfolders are allowed):"),menu_programs_folder(own));
        }return 1;
    case CP_ADD_FOLDER:
        if (e->type==DU_EV_DIALOG && !e->index && e->text) {
            if (strlen(e->text)>=sizeof(a->menu_folder) || !menu_folder_allowed(e->text)) {
                text(a,C_STATUS,_("Choose a folder inside Start Menu/Programs."));return 1;
            }
            strcpy(a->menu_folder,e->text);
            const char *name=strrchr(a->menu_target,'/');
            du_input_box(u,CP_ADD_NAME,_("Select a Title"),_("Type a name for the shortcut:"),name ? name+1 : a->menu_target);
        }return 1;
    case CP_ADD_NAME:
        if (e->type==DU_EV_DIALOG && !e->index && e->text) {
            if (strlen(e->text)>58 || !*e->text || strchr(e->text,'/') || strchr(e->text,'\\')) { text(a,C_STATUS,_("Choose a shorter name without slashes."));return 1; }
            memset(&a->menu_edit,0,sizeof(a->menu_edit));a->menu_edit.operation=SH_EDIT_ADD;
            strcpy(a->menu_edit.path,a->menu_target);strcpy(a->menu_edit.destination,a->menu_folder);strcpy(a->menu_edit.name,e->text);menu_begin(a);
        }return 1;
    case CP_START_REMOVE:
        if (e->type==DU_EV_ACTIVATE && a->menu_selected<a->menu.count) {
            const char *const buttons[]={_("Remove"),_("Cancel")};
            du_message(u,CP_REMOVE_CONFIRM,_("Remove Shortcuts/Folders"),_("Remove the selected shortcut from the Start menu? The program is kept installed."),DU_DLG_ICON_QUESTION,buttons,2,1,1);
        }return 1;
    case CP_REMOVE_CONFIRM:
        if (e->type==DU_EV_DIALOG && !e->index && a->menu_selected<a->menu.count) {
            memset(&a->menu_edit,0,sizeof(a->menu_edit));a->menu_edit.operation=SH_EDIT_DELETE;
            strcpy(a->menu_edit.path,a->menu.entries[a->menu_selected].path);menu_begin(a);
        }return 1;
    case CP_START_ADVANCED:
        if (e->type==DU_EV_ACTIVATE) {
            char own[CFG_PATH_MAX]; const char *start=profile_folder(own,sizeof(own),"Start Menu") ? own : sh_start_folder(); /* l10n-ignore: profile folder name */
            if (!a->host.menu_explore || a->host.menu_explore(a->host.ctx,start)) text(a,C_STATUS,_("The Start Menu folder could not be opened."));
        }
        return 1;
    case CP_START_CLEAR:
        if (e->type==DU_EV_ACTIVATE) {
            if(preferences_dirty(a)) { text(a,C_STATUS,_("Changes are pending. Choose Apply to save.")); return 1; }
            memset(&a->menu_edit,0,sizeof(a->menu_edit));a->menu_edit.operation=SH_EDIT_CLEAR;menu_begin(a);
        }
        return 1;
    default:return 0;
    }
}
enum { A_SCHEME=4100,A_SAVE,A_DELETE,A_NAME,A_ITEMS,A_COLOUR,A_GRADIENT,A_TEXT,A_SIZE,A_FONT,A_POINTS,A_BOLD,A_ITALIC,
       A_EFFECT0,A_EFFECT1,A_EFFECT2,A_EFFECT3,A_SMALL,A_LARGE,A_DPI,A_SAVE_NAME,A_DOC_ICON,A_BIN_ICON };
static void appearance_build(struct cp_app *a)
{
    struct du_widget *w; struct du_ui *u=a->ui;
    a->appearance_count=0;
    int catalogue=a->display_tab==CP_THEMES ? CFG_DESKTOP_THEMES : AP_SCHEMES;
    for(int i=0;i<AP_BUILTINS+catalogue;i++) {
        const char *name=i<AP_BUILTINS ? ap_builtin_name(i) : a->display_tab==CP_THEMES ? a->cfg.desktop_themes[i-AP_BUILTINS].name : a->cfg.schemes[i-AP_BUILTINS].name;
        if(!*name) continue;
        unsigned n=a->appearance_count++;
        snprintf(a->appearance_names[n],AP_NAME_MAX,"%s",name);
        a->appearance_schemes[n]=(struct du_item){.text={D_("desktop", a->appearance_names[n])},.selected=!strcmp(name,a->display_tab==CP_THEMES ? a->cfg.desktop_theme_name : a->cfg.scheme)};
    }
    add(a,DU_LABEL,4190,24,44,190,16,_("Scheme:"));
    w=add(a,DU_LISTVIEW,A_SCHEME,24,64,200,80,"");
    w->items=a->appearance_schemes; w->count=a->appearance_count;
    int scheme_width=du_list_text_width(w,0)+48;
    if(scheme_width>w->box.w)w->box.w=scheme_width;
    list_style(w,_("Scheme"));
    for(unsigned i=0;i<a->appearance_count;i++) if(a->appearance_schemes[i].selected) w->active=i;
    du_list_ensure(w,w->active);
    add(a,DU_BUTTON,A_SAVE,24,150,96,24,_("Save As..."));
    if(a->display_tab==CP_APPEARANCE) add(a,DU_BUTTON,4132,316,114,206,20,_("Installed Fonts..."));
    add(a,DU_BUTTON,A_DELETE,128,150,96,24,_("Delete"));
    if(a->display_tab==CP_THEMES) {
        add(a,DU_LABEL,4191,24,194,490,18,_("A package includes appearance, wallpaper, sounds, pointers,"));
        add(a,DU_LABEL,4192,24,222,490,18,_("screen saver and icon sizes. Save As captures current choices."));
        return;
    }
    for(int i=0;i<AP_ITEMS;i++) a->appearance_items[i]=(struct du_item){.text={D_("desktop", ap_item_name(i))},.selected=i==a->appearance_item};
    w=add(a,DU_LISTVIEW,A_ITEMS,24,198,200,144,""); w->items=a->appearance_items; w->count=AP_ITEMS;
    /* fx-l10nfit: the list takes the room its widest item needs, up to the column of controls at x=244. */
    { int need=du_list_text_width(w,0)+48; if(need>w->box.w) w->box.w=need>219 ? 219 : need; }
    w->active=(unsigned)a->appearance_item; list_style(w,_("Item")); du_list_ensure(w,w->active);
    struct ap_item *v=&a->cfg.appearance.item[a->appearance_item];
    const char *const labels[]={_("Color 1"),_("Color 2"),_("Text color")};
    const uint32_t colours[]={v->colour,v->gradient,v->text}; char value[32];
    for(int i=0;i<3;i++) {
        /* fx-w98ui: one label column and one field column for the three colours, all clear of the
         * scheme list that widens for translated names (only the first row used to be; the other two
         * started 72 px further left, a crooked column). */
        add(a,DU_LABEL,4193+i,308,142+i*26,84,18,labels[i]);
        snprintf(value,sizeof(value),"%06x",(unsigned)colours[i]);
        add(a,DU_EDIT,A_COLOUR+i,394,138+i*26,128,24,value);
    }
    snprintf(value,sizeof(value),_("Size: %u pixels"),v->size); add(a,DU_LABEL,4196,244,222,278,18,value);
    w=slider(a,A_SIZE,244,242,278,ap_size_max(a->appearance_item)-ap_size_min(a->appearance_item),0); w->value=v->size-ap_size_min(a->appearance_item);
    /* fx-cpfunc: the font is a drop-down list of the installed UI fonts (it was a push button reading
     * "Font: <name>" that cycled to the next font on each click). */
    static struct du_item font_items[DESK_FONTS];
    for(int k=0;k<DESK_FONTS;k++) font_items[k]=(struct du_item){.text={desk_font(k)->name}};
    add(a,DU_LABEL,4184,244,274,68,18,_("&Font:"));
    w=add(a,DU_COMBO,A_FONT,316,270,206,24,""); du_combo_set(w,font_items,DESK_FONTS,v->font<DESK_FONTS ? v->font : 0);
    snprintf(value,sizeof(value),_("Point size: %u"),v->points); add(a,DU_LABEL,4197,244,300,278,16,value);
    w=slider(a,A_POINTS,244,316,118,30,0); w->value=v->points-6;
    w=add(a,DU_CHECKBOX,A_BOLD,370,316,82,24,_("&Bold")); w->value=!!(v->style&1);
    w=add(a,DU_CHECKBOX,A_ITALIC,454,316,72,24,_("Ita&lic")); w->value=!!(v->style&2);
    (void)u;
}
enum { C_DESK_SHOW0=4390, C_DESK_SELECT=4395, C_DESK_CHANGE, C_DESK_DEFAULT, D_DESK_PICTURE, C_DESK_PICTURE };
static int desktop_picture(const struct cp_app *a,unsigned k)
{ return k==CFG_ICON_DOCUMENTS ? a->cfg.document_icon : k==CFG_ICON_BIN ? a->cfg.recycle_icon : a->cfg.system_icon_picture[k]; }
static void desktop_picture_set(struct cp_app *a,unsigned k,int value)
{
    if(k==CFG_ICON_COMPUTER) value=0; /* the approved portrait is invariant */
    if(k==CFG_ICON_DOCUMENTS) a->cfg.document_icon=value;
    else if(k==CFG_ICON_BIN) a->cfg.recycle_icon=value;
    else a->cfg.system_icon_picture[k]=value;
    a->display_dirty=1; build(a);
}
static void desktop_picture_change(struct du_ui *u,const struct du_event *e,void *ctx)
{
    (void)u; struct cp_app *a=ctx;
    if(e->id==C_DESK_PICTURE && e->type==DU_EV_SELECT && e->index>=0 && e->index<2)
        a->desktop_picture_choice=(unsigned)e->index;
}
static int desktop_icons_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id>=C_DESK_SHOW0 && e->id<C_DESK_SHOW0+CFG_SYSTEM_ICONS && e->type==DU_EV_CHANGE) {
        a->cfg.system_icon_hidden[e->id-C_DESK_SHOW0]=!e->index; a->display_dirty=1;
        struct du_widget *apply=du_get(a->ui,CP_APPLY); if(apply) apply->disabled=0;
        return 1;
    }
    if(e->id==C_DESK_SELECT && e->type==DU_EV_SELECT && e->index>=0 && e->index<CFG_SYSTEM_ICONS) {
        a->desktop_icon_selected=(unsigned)e->index; return 1;
    }
    if(e->id==C_DESK_DEFAULT && e->type==DU_EV_ACTIVATE) { desktop_picture_set(a,a->desktop_icon_selected,0); return 1; }
    if(e->id==C_DESK_CHANGE && e->type==DU_EV_ACTIVATE) {
        const char *buttons[]={_("OK"),_("Cancel")};
        if(du_form_dialog(a->ui,D_DESK_PICTURE,_("Change Icon"),_("Select an icon:"),340,200,buttons,2,1)==DU_DIALOG_REFUSED) return 1;
        unsigned k=a->desktop_icon_selected;
        a->desktop_picture_choice=(unsigned)desktop_picture(a,k);
        a->ui->dialog.changed=desktop_picture_change; a->ui->dialog.sheet_ctx=a;
        a->desktop_picture_items[0]=(struct du_item){.text={_("Default icon")},.icon32=du_icon_argb(du_icon_name(k==CFG_ICON_COMPUTER ? DU_ICON_CIUKI : cfg_system_icon(k,0,0)),32)};
        a->desktop_picture_items[1]=(struct du_item){.text={_("Alternate icon")},.icon32=du_icon_argb(du_icon_name(k==CFG_ICON_COMPUTER ? DU_ICON_CIUKI : cfg_system_icon(k,1,0)),32)};
        struct du_widget *w=du_property_control(a->ui,4,DU_LISTVIEW,C_DESK_PICTURE,(struct du_rect){16,36,300,90},"");
        if(!w) return 1;
        w->view=DU_ICONS; w->wrap=1;
        w->items=a->desktop_picture_items; w->count=k==CFG_ICON_COMPUTER ? 1 : 2; w->active=(unsigned)desktop_picture(a,k);
        a->desktop_picture_items[w->active].selected=1;
        return 1;
    }
    if(e->id==D_DESK_PICTURE && e->type==DU_EV_DIALOG) {
        if(!e->index) desktop_picture_set(a,a->desktop_icon_selected,(int)a->desktop_picture_choice);
        return 1;
    }
    return 0;
}
static int appearance_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id<A_SCHEME || e->id>A_BIN_ICON) return 0;
    struct appearance *p=&a->cfg.appearance;
    struct ap_item *v=&p->item[a->appearance_item]; int changed=0, rebuild=0;
    if((e->id==A_DOC_ICON || e->id==A_BIN_ICON) && e->type==DU_EV_SELECT && (e->index==0 || e->index==1)) {
        if(e->id==A_DOC_ICON) a->cfg.document_icon=e->index; else a->cfg.recycle_icon=e->index;
        changed=rebuild=1;
    } else if(e->id==A_SCHEME && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->appearance_count) {
        const char *name=a->appearance_names[e->index];
        if(a->display_tab==CP_THEMES) {
            /* fx-themes: Windows 98 Desktop Themes keeps "Current Windows settings" selectable; the
             * first theme chosen in this visit saves the desktop as it was under that name. */
            if(!a->theme_previous_saved && strcmp(name,CFG_PREVIOUS_THEME)) {
                char current[AP_NAME_MAX]; snprintf(current,sizeof(current),"%s",a->cfg.desktop_theme_name);
                if(!cfg_desktop_theme_save(&a->cfg,CFG_PREVIOUS_THEME,&a->sounds)) a->theme_previous_saved=1;
                snprintf(a->cfg.desktop_theme_name,sizeof(a->cfg.desktop_theme_name),"%s",current);
            }
            if(e->index<AP_BUILTINS) {
                changed=!cfg_builtin_theme_use(&a->cfg,(unsigned)e->index); sound_defaults(&a->sounds);
            } else changed=!cfg_desktop_theme_use(&a->cfg,name,&a->sounds);
            if(changed) { a->display_sounds_dirty=1; snprintf(a->cfg.desktop_theme_name,sizeof(a->cfg.desktop_theme_name),"%s",name); }
        } else changed=!cfg_scheme_use(&a->cfg,name);
        rebuild=1;
    } else if(e->id==A_ITEMS && e->type==DU_EV_SELECT && e->index>=0 && e->index<AP_ITEMS) {
        a->appearance_item=e->index; rebuild=1;
    } else if(e->id==A_SAVE && e->type==DU_EV_ACTIVATE) {
        du_input_box(a->ui,A_SAVE_NAME,_("Save Scheme"),_("Type a name for this scheme:"),_("My Scheme"));
    } else if(e->id==A_SAVE_NAME && e->type==DU_EV_DIALOG && !e->index && e->text) {
        changed=!(a->display_tab==CP_THEMES ? cfg_desktop_theme_save(&a->cfg,e->text,&a->sounds) : cfg_scheme_save(&a->cfg,e->text));
        if(changed && a->display_tab==CP_THEMES) snprintf(a->cfg.desktop_theme_name,sizeof(a->cfg.desktop_theme_name),"%s",e->text);
        rebuild=1;
        if(!changed) text(a,C_STATUS,_("Choose a unique name; the user scheme catalog may be full."));
    } else if(e->id==A_DELETE && e->type==DU_EV_ACTIVATE) {
        changed=!(a->display_tab==CP_THEMES ? cfg_desktop_theme_delete(&a->cfg,a->cfg.desktop_theme_name) : cfg_scheme_delete(&a->cfg,a->cfg.scheme)); rebuild=1;
        if(!changed) text(a,C_STATUS,_("Built-in schemes cannot be deleted."));
    } else if(e->id>=A_COLOUR && e->id<=A_TEXT && (e->type==DU_EV_CHANGE || e->type==DU_EV_COMMIT)) {
        struct du_widget *w=du_get(a->ui,e->id); uint32_t value;
        if(w && strlen(w->text)==6 && ap_unhex(w->text,6,&value)) {
            if(e->id==A_COLOUR) v->colour=value;
            else if(e->id==A_GRADIENT) v->gradient=value;
            else v->text=value;
            changed=1;
        }
    } else if((e->id==A_SIZE || e->id==A_POINTS) && e->type==DU_EV_CHANGE) {
        if(e->index>=0 && e->index<(e->id==A_SIZE ? ap_size_max(a->appearance_item)-ap_size_min(a->appearance_item)+1 : 31)) {
            if(e->id==A_SIZE) v->size=(uint8_t)(e->index+ap_size_min(a->appearance_item)); else v->points=(uint8_t)(e->index+6);
            char label[64];
            snprintf(label,sizeof(label),e->id==A_SIZE ? _("Size: %u pixels") : _("Point size: %u"),e->id==A_SIZE ? v->size : v->points);
            text(a,e->id==A_SIZE ? 4196 : 4197,label); changed=1;
        }
    } else if(e->id==A_FONT && e->type==DU_EV_SELECT && e->index>=0 && e->index<DESK_FONTS) { v->font=e->index; changed=rebuild=1; }
    else if((e->id==A_BOLD || e->id==A_ITALIC) && e->type==DU_EV_CHANGE) {
        unsigned bit=e->id==A_BOLD ? 1u : 2u; v->style=e->index ? v->style|bit : v->style&~bit; changed=rebuild=1;
    }
    else if(e->id>=A_EFFECT0 && e->id<=A_EFFECT3 && e->type==DU_EV_CHANGE) {
        unsigned bit=1u<<(e->id-A_EFFECT0); p->effects=e->index ? p->effects|bit : p->effects&~bit; changed=rebuild=1;
        /* fx-deskmotion: Windows 98's one "Animate windows, menus and lists" box (KB187222)
         * sets the window animation (SPI_SETANIMATION iMinAnimate, stored inverted) with
         * the menu animation; programs can still set either alone through SPI. */
        if(e->id==A_EFFECT3) p->effects=e->index ? p->effects&~AP_NO_WINDOW_ANIMATION : p->effects|AP_NO_WINDOW_ANIMATION;
    }
    else if((e->id==A_SMALL || e->id==A_LARGE) && e->type==DU_EV_ACTIVATE) { p->dpi=e->id==A_SMALL ? 96 : 120; changed=rebuild=1; }
    else if(e->id==A_DPI && e->type==DU_EV_CHANGE && e->index>=0 && e->index<=192) {
        char label[64]; p->dpi=(uint16_t)(48+e->index);
        snprintf(label,sizeof(label),_("Custom: %u dpi"),p->dpi); text(a,4198,label); changed=1;
    }
    if(changed) {
        /* fx-themes: the untouched skin is stored as "no appearance", as on a fresh installation. */
        cfg_appearance_normalise(&a->cfg);
        if(a->cfg.appearance_set) a->cfg.desktop_color=p->item[AP_DESKTOP].colour;
        a->display_dirty=1; a->preview_valid=0;
    }
    if(rebuild) build(a);
    if(changed) du_invalidate(a->ui,(struct du_rect){0,0,a->ui->canvas.width,a->ui->canvas.height});
    return 1;
}
/* fx-areafix2: Windows 98's Web tab lists the Active Desktop items that exist
 * and adds one with New (Resource Kit ch. 6, "Click the Web tab, and then
 * click New"); a fixed slot is never shown as an "(empty desktop item)" row. */
static int web_free_slot(const struct cp_app *a)
{
    for (unsigned i=0;i<CFG_WEB_ITEMS;i++) if (!a->cfg.web[i].url[0]) return (int)i;
    return -1;
}
static void web_rows(struct cp_app *a)
{
    unsigned n=0; int active=-1;
    for (unsigned i=0;i<CFG_WEB_ITEMS;i++) if (a->cfg.web[i].url[0]) {
        if (i==a->web_selected) active=(int)n;
        a->web_rows[n]=(uint8_t)i;
        a->web_items[n]=(struct du_item){.text={a->cfg.web[i].url}};
        n++;
    }
    a->web_row_count=n;
    struct du_widget *list=a->ui ? du_get(a->ui,CP_WEB_LIST) : NULL;
    if (list) {
        /* The edited item is the highlighted row; a new item being typed
         * (a free slot) highlights none. */
        list->items=a->web_items; list->count=n; list->active=active>=0 ? (unsigned)active : 0;
        list->selection_active=active>=0;
    }
    struct du_widget *add_button=a->ui ? du_get(a->ui,CP_WEB_NEW) : NULL;
    if (add_button) add_button->disabled=web_free_slot(a)<0;
    struct du_widget *remove=a->ui ? du_get(a->ui,CP_WEB_REMOVE) : NULL;
    if (remove) remove->disabled=active<0;
}
/* The slot the tab edits when it opens: the first item, else a free slot
 * (typing a page address there adds the first item). */
static void web_select_first(struct cp_app *a)
{
    a->web_selected=0;
    for (unsigned i=0;i<CFG_WEB_ITEMS;i++) if (a->cfg.web[i].url[0]) { a->web_selected=i; return; }
}
static void web_build(struct cp_app *a)
{
    if (a->web_selected>=CFG_WEB_ITEMS) web_select_first(a);
    struct cfg_web_item *item=&a->cfg.web[a->web_selected];
    add(a,DU_CHECKBOX,CP_WEB_ENABLE,24,48,510,24,_("View Web content on the desktop"))->value=a->cfg.web_enabled;
    struct du_widget *list=add(a,DU_LISTVIEW,CP_WEB_LIST,24,80,510,96,"");
    list_style(list,_("Web page"));
    du_set_text(list,_("No desktop items. Choose New to add a Web page."));
    add(a,DU_LABEL,6210,24,184,510,18,_("Web page (http://, https:// or file:///):"));
    add(a,DU_EDIT,CP_WEB_URL,24,206,510,24,item->url);
    /* fx-schtasks: one caption over each rectangle field, 4 px above it and on its left edge (ciukios-design-language.md,
     * section 4), each with its own mnemonic; the former single label padded with spaces never lined up (Italian
     * least of all). The caption box is the field's width: the longest Italian caption ("Larghezza:") is about 70 px. */
    static const char *const rectangle_captions[4]={NC_("dialog:control web","&Left:"),NC_("dialog:control web","&Top:"),
        NC_("dialog:control web","&Width:"),NC_("dialog:control web","&Height:")};
    int values[]={item->x,item->y,item->width,item->height};
    for(unsigned i=0;i<4;i++) {
        char value[16];snprintf(value,sizeof(value),"%d",values[i]);
        struct du_widget *caption=add(a,DU_LABEL,6211+(int)i,24+(int)i*130,238,112,18,C_("dialog:control web",rectangle_captions[i]));
        if(caption) caption->buddy=CP_WEB_X+(int)i;
        add(a,DU_EDIT,CP_WEB_X+(int)i,24+(int)i*130,260,112,24,value);
    }
    add(a,DU_BUTTON,CP_WEB_NEW,24,300,160,24,_("New..."));
    add(a,DU_BUTTON,CP_WEB_REMOVE,199,300,160,24,_("Remove item"));
    add(a,DU_BUTTON,CP_WEB_REFRESH,374,300,160,24,_("Refresh Web items"));
    web_rows(a);
    snprintf(a->status,sizeof(a->status),"%s",item->url[0] ? _("Apply saves the desktop items.") :
        _("Type a Web page address to add a desktop item."));
}
static int web_event(struct cp_app *a,const struct du_event *e)
{
    if(!cp_display_page(a->page) || a->display_tab!=CP_WEB) return 0;
    struct cfg_web_item *item=&a->cfg.web[a->web_selected]; int changed=0;
    if(e->id==CP_WEB_ENABLE && e->type==DU_EV_ACTIVATE) { a->cfg.web_enabled=!a->cfg.web_enabled;du_get(a->ui,CP_WEB_ENABLE)->value=a->cfg.web_enabled;changed=1; }
    else if(e->id==CP_WEB_LIST && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->web_row_count) {
        if(a->web_rows[e->index]==a->web_selected) return 1;
        if(a->web_invalid) { text(a,C_STATUS,_("Correct the Web item before selecting another row."));web_rows(a);return 1; }
        a->web_selected=a->web_rows[e->index];build(a);return 1;
    }
    else if(e->id==CP_WEB_NEW && e->type==DU_EV_ACTIVATE) {
        if(a->web_invalid) { text(a,C_STATUS,_("Correct the Web item before adding another one."));return 1; }
        int slot=web_free_slot(a);
        if(slot<0) { text(a,C_STATUS,_("Every desktop item is in use. Remove one to add another."));return 1; }
        a->web_selected=(unsigned)slot;build(a);du_focus(a->ui,CP_WEB_URL);return 1;
    }
    else if(e->id==CP_WEB_URL && e->type==DU_EV_CHANGE) {
        const char *value=du_get(a->ui,CP_WEB_URL)->text;
        if(strlen(value)<sizeof(item->url)) { strcpy(item->url,value);changed=1; }
        a->web_invalid=(a->web_invalid & ~1u) | (!cfg_web_url_valid(value) || strlen(value)>=sizeof(item->url) ? 1u : 0u);
    } else if(e->id>=CP_WEB_X && e->id<=CP_WEB_HEIGHT && e->type==DU_EV_CHANGE) {
        unsigned field=(unsigned)(e->id-CP_WEB_X);uint32_t value;const char *text=du_get(a->ui,e->id)->text;
        int valid=system_uint(text,strlen(text),10,&value) && value<=(field<2 ? 4096u : field==2 ? 1024u : 768u) && (field<2 || value>=(field==2 ? 300u : 200u));
        a->web_invalid=(a->web_invalid & ~(2u<<field)) | (valid ? 0u : 2u<<field);
        if(valid) { int *fields[]={&item->x,&item->y,&item->width,&item->height};*fields[field]=(int)value;changed=1; }
    } else if((e->id==CP_WEB_REMOVE || e->id==CP_WEB_REFRESH) && e->type==DU_EV_ACTIVATE) {
        if(e->id==CP_WEB_REFRESH && a->web_invalid) { text(a,C_STATUS,_("Correct the Web item before refreshing."));return 1; }
        if(e->id==CP_WEB_REMOVE) { item->url[0]=0;a->web_invalid=0;web_select_first(a); }
        a->cfg.web_revision=(a->cfg.web_revision+1)&0x7fffffffu;changed=1;build(a);
    } else return 0;
    if(changed) { a->display_dirty=1;web_rows(a);du_invalidate_widget(a->ui,CP_WEB_LIST);du_invalidate_widget(a->ui,CP_WEB_NEW);du_invalidate_widget(a->ui,CP_WEB_REMOVE); }
    if(a->web_invalid) text(a,C_STATUS,_("Enter a valid page URL and rectangle (width 300..1024, height 200..768)."));
    return 1;
}
static void advanced_snapshot(struct cp_app *a)
{
    a->advanced_original=a->cfg.appearance; a->advanced_original_set=a->cfg.appearance_set;
    a->advanced_refresh=a->cfg.display_refresh;
    a->advanced_dirty=a->display_dirty; a->advanced_colour=a->cfg.desktop_color;
}
static void advanced_page(struct cp_app *a, unsigned page)
{
    struct du_dialog *d=&a->ui->dialog;
    d->items[3].active=page;
    for (unsigned i=4;i<d->count;i++) {
        int owner=i<=8 ? 0 : i==9 ? -1 : i==10 || i==11 || (i>=31 && i<=34) ? 3 :
            i==13 || i==14 || i==35 || (i>=25 && i<=29) ? 2 : 1;
        d->items[i].hidden=owner>=0 && (unsigned)owner!=page;
    }
    if (d->focus>=4 && (unsigned)d->focus<d->count && d->items[d->focus].hidden) d->focus=3;
    if (!strcmp(d->items[9].text,_("Reopen windows after applying the new font size.")) || !d->items[9].text[0])
        du_set_text(&d->items[9],page==0 ? _("Reopen windows after applying the new font size.") : "");
    a->ui->dirty=1;
}
static void advanced_change(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct cp_app *a=ctx; struct du_event changed=*e;
    if (e->id==u->dialog.items[3].id && e->type==DU_EV_SELECT && e->index>=0 && e->index<4) {
        advanced_page(a,(unsigned)e->index); return;
    }
    if (e->id==976 && e->type==DU_EV_ACTIVATE && a->host.accel_retry) {
        int r=a->host.accel_retry(a->host.ctx);
        du_set_text(&u->dialog.items[9],r==-EPERM ? _("Only administrators can retry acceleration.") :
            r ? _("Could not re-arm acceleration; the marker was retained.") :
                _("Acceleration will be retried after you restart CiukiOS."));
        u->dirty=1; return;
    }
    if(e->id==4154 && e->type==DU_EV_CHANGE) {
        static const char *const levels[]={N_("None"),N_("Basic"),N_("Most"),N_("Full")};
        if (e->index>=0 && e->index<4) du_set_text(&u->dialog.items[33],_(levels[e->index]));
        return;
    }
    if(e->id==4155 && e->type==DU_EV_ACTIVATE) {
        du_dialog_close(u);cp_open(a,CP_DEVICES);
        a->collapsed &= ~(1u | (2u << CIUKI_DEVICE_DISPLAY));a->selected_device_id=0;
        for(unsigned i=0;a->devices_ok && i<a->devices.count;i++)if(a->devices.devices[i].class_id==CIUKI_DEVICE_DISPLAY) { a->selected_device_id=a->devices.devices[i].id;break; }
        cp_tree_build(a);return;
    }
    if((e->id==A_SMALL || e->id==A_LARGE) && e->type==DU_EV_ACTIVATE) {
        changed=(struct du_event){.type=DU_EV_CHANGE,.id=A_DPI,.index=(e->id==A_SMALL ? 96 : 120)-48};
    }
    if(changed.id!=A_DPI || changed.type!=DU_EV_CHANGE) return;
    (void)appearance_event(a,&changed);
    u->dialog.items[7].value=a->cfg.appearance.dpi-48;
    char label[64]; snprintf(label,sizeof(label),_("Custom font size: %u dpi"),a->cfg.appearance.dpi);
    du_set_text(&u->dialog.items[8],label);
}
static int advanced_accept(struct du_ui *u,int button,void *ctx)
{
    struct cp_app *a=ctx;
    if(a->display_write) { du_set_text(&u->dialog.items[9],_("Waiting for settings to finish saving...")); return 1; }
    if(button==1) {
        a->cfg.appearance=a->advanced_original; a->cfg.appearance_set=a->advanced_original_set;
        a->cfg.display_refresh=a->advanced_refresh;
        a->display_dirty=a->advanced_dirty; a->cfg.desktop_color=a->advanced_colour;
        build(a);
    } else {
        unsigned choice=(unsigned)u->dialog.items[14].value;
        uint32_t rate=choice<a->rate_count ? a->rate_values[choice] : 0;
        if (!cp_display_rate_valid(a,cp_display_selected_mode(a),rate)) {
            return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The refresh rate is no longer available. Reopen Advanced."));   /* fx-nestdlg */
        }
        if(rate!=a->cfg.display_refresh) {a->cfg.display_refresh=rate;a->display_dirty=1;}
        unsigned graphics=system_graphics_value((unsigned)u->dialog.items[11].value);
        if (graphics!=a->perf_settings.graphics) {
            struct system_perf p=a->perf_settings; p.graphics=graphics;
            int e=a->host.perf_save ? a->host.perf_save(a->host.ctx,&p) : -ENOSYS;
            if (e) {
                return du_dialog_problem(u,DU_DLG_ICON_ERROR,"%s",e==-EPERM ? _("Only administrators can change hardware acceleration.") : _("The acceleration setting could not be saved."));
            }
            a->perf_settings=p;
        }
        if(rate!=a->advanced_refresh) {
            du_dialog_close(u);build(a);
            struct du_event apply={.type=DU_EV_ACTIVATE,.id=CP_APPLY};
            cp_display_event(a,&apply);return 1;
        }
        if(button==2) {
            if(cp_display_store(a)) du_dialog_problem(u,DU_DLG_ICON_ERROR,"%s",_("The font settings could not be saved."));
            else advanced_snapshot(a);
            return 1;
        }
        build(a);
    }
    return 1;
}
static void advanced_open(struct cp_app *a)
{
    static struct du_item pages[4]; /* labels remain live until the sheet closes */
    const char *const names[]={_("General"),_("Adapter"),_("Monitor"),_("Performance")};
    for (unsigned i=0;i<4;i++) pages[i].text[0]=names[i];
    advanced_snapshot(a);
    cp_engine_refresh(a);
    if (!a->perf_ready) {
        a->perf_settings=system_perf_default(); a->perf_ready=1;
        if (a->host.perf_load) (void)a->host.perf_load(a->host.ctx,&a->perf_settings);
    }
    int line=desk_font_line(desk_theme->font_ui), row=line+6;
    if (row<22) row=22;
    du_property_sheet(a->ui,4134,_("Advanced Display Properties"),520,420,pages,4);
    a->ui->dialog.changed=advanced_change; a->ui->dialog.accept=advanced_accept;
    a->ui->dialog.accept_ctx=a; a->ui->dialog.sheet_ctx=a;
    du_property_control(a->ui,4,DU_LABEL,4150,(struct du_rect){24,42,472,row},_("Font size:"));
    int small=du_label_width(_("Small Fonts (96 dpi)"))+24;
    du_property_control(a->ui,5,DU_BUTTON,A_SMALL,(struct du_rect){24,72,small,26},_("Small Fonts (96 dpi)"));
    du_property_control(a->ui,6,DU_BUTTON,A_LARGE,(struct du_rect){40+small,72,456-small,26},_("Large Fonts (120 dpi)"));
    struct du_widget *w=du_property_control(a->ui,7,DU_TRACKBAR,A_DPI,(struct du_rect){24,112,472,30},"");
    du_trackbar_set(w,0,192,a->cfg.appearance.dpi-48,1,24,24);
    char label[160]; snprintf(label,sizeof(label),_("Custom font size: %u dpi"),a->cfg.appearance.dpi);
    du_property_control(a->ui,8,DU_LABEL,4151,(struct du_rect){24,150,472,row},label);
    du_property_control(a->ui,9,DU_LABEL,4152,(struct du_rect){24,316,472,2*(line+1)},_("Reopen windows after applying the new font size."));
    du_property_control(a->ui,10,DU_LABEL,4153,(struct du_rect){24,42,472,2*(line+1)},_("Hardware acceleration (changes take effect after restart):"));
    w=du_property_control(a->ui,11,DU_TRACKBAR,4154,(struct du_rect){24,94,472,30},"");
    du_trackbar_set(w,0,3,(int)system_graphics_position(a->perf_settings.graphics),1,1,1); w->disabled=!a->host.perf_save;
    du_property_control(a->ui,12,DU_BUTTON,4155,(struct du_rect){24,288,216,26},_("Change adapter driver..."));
    a->rate_count=1;a->rate_values[0]=0;strcpy(a->rate_labels[0],_("Adapter default"));
    struct ciuki_display_refresh rates={.version=CIUKI_MONITOR_VERSION,.size=sizeof(rates),.mode_id=cp_display_selected_mode(a)};
    if(rates.mode_id && a->host.refresh_rates && !a->host.refresh_rates(a->host.ctx,&rates) &&
       rates.version==CIUKI_MONITOR_VERSION && rates.size==sizeof(rates) &&
       rates.mode_id==cp_display_selected_mode(a) && rates.supported_count<=16)
        for(unsigned i=0;i<rates.supported_count && i<16;i++) {
            unsigned n=a->rate_count++;a->rate_values[n]=rates.rates_millihz[i];
            snprintf(a->rate_labels[n],32,"%u.%03u Hz",a->rate_values[n]/1000,a->rate_values[n]%1000);
        }
    du_property_control(a->ui,13,DU_LABEL,4156,(struct du_rect){24,220,472,row},_("Refresh rate:"));
    w=du_property_control(a->ui,14,DU_COMBO,4157,(struct du_rect){24,248,280,26},"");
    for(unsigned i=0;i<a->rate_count;i++) {a->rate_items[i]=(struct du_item){0};a->rate_items[i].text[0]=a->rate_labels[i];if(a->rate_values[i]==a->cfg.display_refresh)w->value=(int)i;}
    w->items=a->rate_items;w->count=a->rate_count;w->disabled=a->rate_count<2;
    const char *const formats[]={_("Adapter: %s"),_("Chip: %s"),_("Video memory: %s"),_("VBE version: %x.%02x"),_("Driver: %s")};
    for (unsigned i=0;i<5;i++) {
        if(i==2) {char vram[32]; ciuki_format_size(vram,sizeof(vram),a->display.vram_bytes); snprintf(label,sizeof(label),formats[i],vram);}
        else if(i==3) snprintf(label,sizeof(label),formats[i],a->display.vbe_version>>8,a->display.vbe_version&255);
        else snprintf(label,sizeof(label),formats[i],i==0 ? a->adapter_name : i==1 ? a->chip_name : a->driver_name);
        du_property_control(a->ui,15+i,DU_LABEL,4160+(int)i,(struct du_rect){24,42+(int)i*row,472,row},label);
    }
    snprintf(label,sizeof(label),_("Manufacturer: %s"),a->display.vendor[0] ? a->display.vendor : _("Not reported"));
    du_property_control(a->ui,20,DU_LABEL,4165,(struct du_rect){24,42+5*row,472,row},label);
    du_property_control(a->ui,21,DU_LABEL,4166,(struct du_rect){24,42+6*row,472,row},_("Software version: not reported by the driver"));
    du_property_control(a->ui,22,DU_LABEL,4167,(struct du_rect){24,42+7*row,472,row},_("Current files: built into VMM.ELF"));
    du_property_control(a->ui,23,DU_LABEL,4168,(struct du_rect){24,42+8*row,472,2*(line+1)},a->engine_line);
    du_property_control(a->ui,24,DU_LABEL,4169,(struct du_rect){24,48+8*row+2*line,472,2*(line+1)},a->render3d_line);
    du_property_control(a->ui,25,DU_LABEL,4170,(struct du_rect){24,42,472,2*(line+1)},a->monitor_line);
    const struct ciuki_monitor_info *m=&a->host.monitor_info;
    const char *source=m->flags&CIUKI_MONITOR_EDID_VALID ? _("Detection: Plug and Play (EDID)") :
        m->flags&CIUKI_MONITOR_PANEL ? _("Detection: built-in LCD panel; no EDID") : _("Detection: no monitor information available");
    du_property_control(a->ui,26,DU_LABEL,4171,(struct du_rect){24,82,472,row},source);
    if(m->native_width && m->native_height) snprintf(label,sizeof(label),_("Native size: %u x %u pixels"),m->native_width,m->native_height);
    else snprintf(label,sizeof(label),_("Native size: not reported"));
    du_property_control(a->ui,27,DU_LABEL,4172,(struct du_rect){24,82+row,472,row},label);
    if(m->minimum_hz && m->maximum_hz) snprintf(label,sizeof(label),_("Supported refresh: %u to %u Hz"),m->minimum_hz,m->maximum_hz);
    else snprintf(label,sizeof(label),_("Supported refresh: firmware timings"));
    du_property_control(a->ui,28,DU_LABEL,4173,(struct du_rect){24,82+2*row,472,row},label);
    du_property_control(a->ui,29,DU_LABEL,4174,(struct du_rect){24,82+3*row,472,2*(line+1)},a->refresh_line);
    w=du_property_control(a->ui,30,DU_BUTTON,976,(struct du_rect){256,288,240,26},_("Retry after restart"));
    w->disabled=!a->retry_available;
    du_property_control(a->ui,31,DU_LABEL,4176,(struct du_rect){24,132,180,row},C_("acceleration","None"));
    int full=du_text_width(C_("acceleration","Full"));
    du_property_control(a->ui,32,DU_LABEL,4177,(struct du_rect){496-full,132,full,row},C_("acceleration","Full"));
    static const char *const levels[]={N_("None"),N_("Basic"),N_("Most"),N_("Full")};
    du_property_control(a->ui,33,DU_LABEL,4178,(struct du_rect){24,172,472,row},_(levels[system_graphics_position(a->perf_settings.graphics)]));
    du_property_control(a->ui,34,DU_LABEL,4179,(struct du_rect){24,210,472,3*line},_("Reduce acceleration to troubleshoot display problems. Full uses all available hardware features."));
    if (m->flags&CIUKI_MONITOR_EDID_VALID)
        snprintf(label,sizeof(label),_("EDID: %s %04x; serial %u; %u/%u"),m->manufacturer,m->product,m->serial,m->manufacture_week,m->manufacture_year);
    else snprintf(label,sizeof(label),_("EDID: not available"));
    du_property_control(a->ui,35,DU_LABEL,4180,(struct du_rect){24,82+3*row+2*line+4,472,2*(line+1)},label);
    advanced_page(a,0);

}
static void event_dispatch(struct du_ui *u, const struct du_event *e, void *user)
{
    struct cp_app *a = user;
    struct du_widget *source=du_get(u,e->id);
    if(e->type==DU_EV_CHANGE && source && source->kind==DU_TRACKBAR &&
        (e->index<source->lo || e->index>source->hi)) return;
    if(a->page==CP_TASKBAR && a->menu_busy && e->type!=DU_EV_TICK) {
        if((e->type==DU_EV_ACTIVATE && e->id==CP_CANCEL) || (e->type==DU_EV_KEY && e->key==DU_KEY_ESC)) cp_close(a);
        return;
    }
    if(a->preferences) {
        if(a->preferences->writing && e->type!=DU_EV_TICK) {
            if((e->type==DU_EV_ACTIVATE && e->id==CP_CANCEL) || (e->type==DU_EV_KEY && e->key==DU_KEY_ESC)) cp_close(a);
            return;
        }
        if((e->type==DU_EV_ACTIVATE && (e->id==CP_APPLY || e->id==CP_OK)) ||
            (e->type==DU_EV_KEY && e->key==DU_KEY_ENTER && du_focused(u)==CP_OK)) {
            (void)preferences_apply(a,e->id==CP_OK || e->type==DU_EV_KEY); return;
        }
    }
    if(a->page==CP_DATETIME) {
        if(a->dt_saving && e->type!=DU_EV_TICK) {
            if((e->type==DU_EV_ACTIVATE && e->id==CP_CANCEL) || (e->type==DU_EV_KEY && e->key==DU_KEY_ESC)) cp_close(a);
            return;
        }
        if(e->type==DU_EV_ACTIVATE && e->id==CP_OK) {
            a->dt_accept=1; dt_apply(a);
            if(!dt_dirty(a) && !a->dt_saving) a->quit=1;
            else if(!a->dt_saving) a->dt_accept=0;
            return;
        }
    }
    if (desktop_icons_event(a,e)) return;
    if (web_event(a,e)) return;
    if (dun_event(a,e)) return;
    if (np_event(a,e)) return;
    if(e->id==CP_MM_OPEN && a->host.codec_begin && e->type==DU_EV_ACTIVATE && a->page==CP_MULTIMEDIA) {a->codec_open=1;codec_submit(a,CPC_LIST);build(a);return;}
    if (mm_event(a,e)) return;
    if (sf_event(a,e)) return;
    if (setup_event(a,e)) return;
    if (provider_event(a,e)) return;
    if (certificates_event(a,e)) return;
    if (user_event(a,e)) return;
    if (regional_event(a,e)) return;
    if (cp_pack_event(a, e)) return;
    if (cp_pack_event(a, e) || taskbar_event(a,e)) return;
    if (nf_event(a,e)) return;   /* fx-notify */
    int save = 0;
    if (e->type == DU_EV_KEY && e->key == DU_KEY_ESC) { cp_close(a); return; }
    if (e->type==DU_EV_KEY && cp_display_page(a->page) && a->display_tab==CP_SCREEN_SAVER &&
        du_focused(u)==CP_SAVER_WAIT && (e->key==DU_KEY_UP || e->key==DU_KEY_DOWN)) {
        struct du_event arrow={.type=DU_EV_ACTIVATE,.id=e->key==DU_KEY_UP ? CP_SAVER_UP : CP_SAVER_DOWN};
        event(u,&arrow,user); return;
    }
    if (e->type == DU_EV_KEY && e->key == DU_KEY_ENTER && cp_display_page(a->page)) {
        struct du_event ok = {.type=DU_EV_ACTIVATE,.id=CP_OK}; event(u,&ok,user); return;
    }
    if ((e->id==CP_CANCEL || e->id==C_CLOSE) && e->type==DU_EV_ACTIVATE) { cp_close(a); return; }
    if (a->display_write && e->id==C_BACK && e->type==DU_EV_ACTIVATE) { a->navigation_pending=1; a->next_page=CP_HOME; return; }
    if (a->display_write && e->type != DU_EV_TICK) return;
    if(ratings_event(a,e))return;
    if (internet_event(a,e)) return;
    if (dp_event(a,e)) return;   /* cpaudit */
    if (network_event(a, e)) return;
    if (game_event(a,e)) return;
    if (board_event(a, e)) return;   /* fx-voodoo12 round 3, fx-integfix6 */
    if (cp_display_event(a, e)) return;
    if (cp_fonts_event(a, e)) return;
    if (appearance_event(a,e)) return;
    if (e->type == DU_EV_TICK && e->id == CP_T_PREVIEW) {   /* deferred wallpaper decode */
        a->preview_pending=2; a->preview_valid=0; du_invalidate(u,(struct du_rect){24,44,208,188});
        return;
    }
    if (e->type==DU_EV_TICK && e->id==CP_T_SAVER) {
        if (cp_display_page(a->page) && a->display_tab==CP_SCREEN_SAVER)
            du_invalidate(u,(struct du_rect){208,54,144,108});
        return;
    }
    if (dt_event(a, e)) return;
    if (pw_event(a, e)) return;
    if (hw_event(a, e)) return;
    if (ac_event(a, e)) return;
    if(codec_event(a,e))return;
    switch (e->id) {
    case C_TABS:
        if (a->page==CP_MOUSE && e->type==DU_EV_SELECT && e->index>=0 && e->index<2) {
            a->pointer_generation++; a->mouse_tab=e->index; build(a);
        }
        if (a->page==CP_PCCARD && e->type==DU_EV_SELECT && e->index>=0 && e->index<2) {
            if (a->pccard_tab==1) pccard_capture(a);
            a->pccard_tab=e->index; build(a);
        }
        break;
    case C_POINTER_SCHEMES:
        if (e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->pointer_count &&
            !cfg_pointer_select(&a->cfg,a->pointer_indices[e->index])) { a->pointer_generation++; changed(a); build(a); }
        break;
    case C_POINTER_ROLES:
        if (e->type==DU_EV_SELECT && e->index>=0 && e->index<CFG_POINTER_ROLES) {
            a->pointer_role=(unsigned)e->index; build(a);
        }
        break;
    case C_POINTER_BROWSE:
        if (e->type==DU_EV_ACTIVATE)
            du_file_dialog(u,C_POINTER_FILE,0,_("Choose a cursor (.cur or .ani)"),"/system/cursors","",NULL,NULL);
        break;
    case C_POINTER_FILE:
        if (e->type==DU_EV_DIALOG && !e->index && e->text) {
            if (a->pointer_job.started) { text(a,C_STATUS,_("Cursor validation is still running.")); break; }
            if (e->text[0]!='/' || strlen(e->text)>=sizeof(a->pointer_path)) {
                text(a,C_STATUS,_("Choose an absolute cursor path.")); break;
            }
            strcpy(a->pointer_path,e->text);
            a->pointer_requested_role=a->pointer_role;
            a->pointer_submitted=++a->pointer_generation;
            if (cp_job_start(&a->pointer_job,pointer_validate,a,a->host.job_notify,a->host.ctx))
                text(a,C_STATUS,_("The cursor could not be checked."));
            else text(a,C_STATUS,_("Checking cursor..."));
        }
        break;
    case C_POINTER_DEFAULT:
        if (e->type==DU_EV_ACTIVATE) {
            a->pointer_generation++;
            a->cfg.pointer_file[a->pointer_role][0]=0; a->cfg.pointer_name[0]=0; changed(a); build(a);
        }
        break;
    case C_POINTER_SAVE:
        if (e->type==DU_EV_ACTIVATE) du_input_box(u,C_POINTER_NAME,_("Save Pointer Scheme"),_("Scheme name:"),_("My Pointers"));
        break;
    case C_POINTER_NAME:
        if (e->type==DU_EV_DIALOG && !e->index && e->text) {
            if (cfg_pointer_save(&a->cfg,e->text)<0) text(a,C_STATUS,_("Use a unique name (up to 31 characters); four user schemes are available."));
            else { a->pointer_generation++; changed(a); build(a); }
        }
        break;
    case C_POINTER_DELETE:
        if (e->type==DU_EV_ACTIVATE) {
            for (unsigned k=0;k<CFG_POINTER_USERS;k++) if (a->cfg.pointer_name[0] && !strcmp(a->cfg.pointer_name,a->cfg.pointer_saved[k].name)) {
                a->pointer_generation++;
                cfg_pointer_delete(&a->cfg,k); changed(a); build(a); break;
            }
        }
        break;
    case 950:
        if (e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->autoplay_count) a->autoplay_selected=(unsigned)e->index;
        break;
    case 951:
        if (e->type==DU_EV_ACTIVATE && a->autoplay_selected<a->autoplay_count && a->host.autoplay_forget) {
            int result=a->host.autoplay_forget(a->host.ctx,a->autoplay[a->autoplay_selected].id);
            build(a); text(a,C_STATUS,result ? _("The choice could not be removed.") : _("This device will ask every time."));
        }
        break;
    case 952: if (e->type==DU_EV_ACTIVATE) build(a); break;
    case 982:
        if (e->type==DU_EV_SELECT && e->index==-1) {
            a->uninstall_selected=CP_PROGRAM_MAX;
            du_get(u,982)->selection_active=0;
            du_get(u,983)->disabled=1;
        }
        if (e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->uninstall_count) {
            a->uninstall_selected=(unsigned)e->index;
            du_get(u,982)->active=a->uninstall_selected;
            du_get(u,982)->selection_active=1;
            struct desk_uninstall_entry *r=&a->uninstall[a->uninstall_selected];
            if (a->host.log) {   /* fx-accuninst: the entry Remove would act on, one record per selection */
                static const char *const kinds[]={"win32","bundled-dos","dos","native","dos-c"};
                char line[160],name[64]; snprintf(name,sizeof(name),"%s",r->name);
                for (char *p=name;*p;p++) if ((unsigned char)*p<32 || *p==127) *p='?';
                snprintf(line,sizeof(line),"[control] programs select index=%u kind=%s removable=%d name=%s\n",a->uninstall_selected,
                         r->kind<5 ? kinds[r->kind] : "invalid",!(r->no_remove || r->system_component || uninstall_locked(a,r)),name);
                a->host.log(a->host.ctx,line);
            }
            du_get(u,983)->disabled=(!a->host.program_remove && !a->host.uninstall_run) || r->no_remove || r->system_component || uninstall_locked(a,r) || a->remove_busy;   /* sec-user-04 */
            text(a,985,uninstall_locked(a,r) ? _("You must be an administrator to change this setting.") : _("Protected components cannot be removed."));
        }
        break;
    case 983:
        if (e->type==DU_EV_ACTIVATE && a->uninstall_selected<a->uninstall_count) {
            struct desk_uninstall_entry *r=&a->uninstall[a->uninstall_selected];
            if(r->no_remove || r->system_component){text(a,C_STATUS,_("This system component is protected."));break;}
            if(uninstall_locked(a,r)){text(a,C_STATUS,_("You must be an administrator to change this setting."));break;}   /* sec-user-04 */
            if(a->remove_busy){text(a,C_STATUS,_("Another program is being removed. Wait for it to finish."));break;}   /* fx-accuninst G9 */
            char prompt[512];
            /* fx-accuninst: what the removal does, kind by kind (G10: a
             * bundled title leaves every user's DOS Box; saved games stay). */
            snprintf(prompt,sizeof(prompt),_("Remove %s? Its shortcuts will also be removed.%s"),r->name,
                r->kind==DESK_PROGRAM_GAME ? _(" It is removed for every user of this computer, from the Games menu and from each DOS Box drive C:."
                    " Saved games are kept. This bundled game cannot be restored without reinstalling the system.") :
                r->kind==DESK_PROGRAM_DOSC ? _(" Its folder is deleted from drive C: of your DOS Box.") : "");
            const char *const buttons[]={_("Remove"),_("Cancel")};
            a->remove_pending=1;
            du_message(u,987,_("Remove program"),prompt,DU_DLG_ICON_WARNING,buttons,2,1,1);
        }
        break;
    case 987:
        if(e->type==DU_EV_DIALOG && a->remove_pending){
            a->remove_pending=0;
            if(e->index || a->uninstall_selected>=a->uninstall_count)break;
            struct desk_uninstall_entry *r=&a->uninstall[a->uninstall_selected];
            int result=a->host.program_remove ? a->host.program_remove(a->host.ctx,r) :
                r->no_remove || r->system_component ? -EPERM : a->host.uninstall_run ? a->host.uninstall_run(a->host.ctx,r->key) : -ENOSYS;
            if(result==-EINPROGRESS){   /* fx-accuninst G9: the window stays live; cp_program_removed ends it */
                a->remove_busy=1; build(a);
                char status[128];snprintf(status,sizeof(status),_("Removing %s..."),r->name);
                text(a,C_STATUS,status);
                break;
            }
            if(a->host.programs_changed)a->host.programs_changed(a->host.ctx);
            build(a);
            char status[96];snprintf(status,sizeof(status),result ? _("Removal incomplete: %s. Refresh and try again.") : _("Program removed."),result ? ciuki_strerror(-result) : "");
            text(a,C_STATUS,status);
        }
        break;
    case 989: case 990:
        if(e->type==DU_EV_ACTIVATE && !a->remove_busy && a->host.programs_page){
            int error=a->host.programs_page(a->host.ctx,e->id==990);
            if(!error)build(a);
        }
        break;
    case 984:   /* cpaudit: Refresh reads the inventory again, off the UI thread */
        if (e->type==DU_EV_ACTIVATE && !a->remove_busy) {
            if (a->host.programs_refresh && a->host.programs_refresh(a->host.ctx)) { text(a,C_STATUS,_("The list is already being read.")); break; }
            build(a);
        }
        break;
    case 986:
        if(e->type==DU_EV_ACTIVATE)du_file_dialog(u,988,0,_("Install a program from removable media or CD-ROM"),"/", "",NULL,NULL);
        break;
    case 988:
        if(e->type==DU_EV_DIALOG && !e->index && e->text){
            int result=a->host.program_install ? a->host.program_install(a->host.ctx,e->text) : -ENOSYS;
            text(a,C_STATUS,result==-EINPROGRESS ? _("Registering program...") : result ? _("Select an installer or a .ciuki-owned registration file.") : _("Installer requested."));
        }
        break;
    case C_BACK: if (e->type == DU_EV_ACTIVATE) cp_open(a, CP_HOME); break;
    case CP_PRINTERS_OPEN:
        if(e->type==DU_EV_ACTIVATE && a->host.open_applet && a->host.open_applet(a->host.ctx,CP_PRINTERS_PAGE))
            text(a,C_STATUS,_("Printers could not be opened."));
        break;
    case CP_UPDATE_OPEN:   /* fx-updatedist */
        if(e->type==DU_EV_ACTIVATE && a->host.open_applet && a->host.open_applet(a->host.ctx,CP_UPDATE))
            text(a,C_STATUS,_("CiukiOS Update could not be opened."));
        break;
    case CP_INTERNET_PARENT:
        if(e->type==DU_EV_ACTIVATE) cp_open(a,CP_INTERNET);
        break;
    case CP_TAPI_OPEN:
        if (e->type==DU_EV_ACTIVATE && a->host.open_telephony)
            text(a,CP_TAPI_STATUS,a->host.open_telephony(a->host.ctx,a->page==CP_MODEMS) ? _("The settings window could not be opened.") : _("Opening..."));
        break;
    case J_PROPERTIES: case J_NEXT: case J_CALIBRATE: case J_CAPTURE: case J_ROUTE: case J_OFF: case J_MODE: case J_GAME: case J_SAVE_GAME: case J_DEFAULT_GAME: case J_SECOND: case J_GAME_OFF:
        if (e->type==DU_EV_ACTIVATE) joystick_event(a,e->id);
        break;
    case PC_LIST: case PC_STOP: case PC_REFRESH: case PC_TRAY: case PC_WARNING: case PC_SOUNDS: case PC_AUTO: case PC_APPLY:
        if (a->page==CP_PCCARD) pccard_event(a,e);
        break;
    case CP_CATEGORY:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < CP_CATEGORIES) {
            a->category=e->index; a->search[0]=0; build(a); du_focus(u,CP_CATEGORY);
        }
        break;
    case CP_HOME_SEARCH:
        if(e->type==DU_EV_CHANGE) {
            snprintf(a->search,sizeof(a->search),"%s",du_get(u,CP_HOME_SEARCH)->text);
            taxonomy_filter(a);
        }
        break;
    case CP_HOME_TASK0: case CP_HOME_TASK1:
        taxonomy_link_event(a,e);
        break;
    case C_APPLETS:
        if (e->type == DU_EV_OPEN && e->index >= 0 && (unsigned)e->index < du_get(u,C_APPLETS)->count) {
            int page=a->applet_pages[e->index];
            if (page==CP_DISPLAY && a->host.open_applet) {
                if (a->host.open_applet(a->host.ctx,page)) text(a,C_STATUS,_("Display Properties could not be opened."));
            } else if (page==CP_UPDATE && a->host.open_applet) {
                /* fx-updatedist: the applet is the CiukiOS Update window, as Windows Me's Automatic Updates applet is its own dialog */
                if (a->host.open_applet(a->host.ctx,page)) text(a,C_STATUS,_("CiukiOS Update could not be opened."));
            } else if ((page==CP_MODEMS || page==CP_TELEPHONY) && a->host.open_telephony) {
                /* fx-tapi: as in Windows 98 the applet is its own property sheet */
                text(a,C_STATUS,a->host.open_telephony(a->host.ctx,page==CP_MODEMS) ? (page==CP_MODEMS ? _("Modems Properties could not be opened.") : _("Dialing Properties could not be opened.")) :
                     page==CP_MODEMS ? _("Opening Modems Properties...") : _("Opening Dialing Properties..."));
            } else cp_open(a,page);
        }
        break;
    case CP_DISK_MANAGEMENT:
        if (e->type==DU_EV_ACTIVATE && a->host.disk_management && a->host.disk_management(a->host.ctx))
            text(a,C_STATUS,_("Disk Management could not be opened."));
        break;
    case 976:
        if(e->type==DU_EV_ACTIVATE && a->host.accel_retry){
            int r=a->host.accel_retry(a->host.ctx);
            text(a,975,r==-EPERM?_("Only administrators can retry acceleration."): /* sec-sysvc2 */
                       r?_("Could not re-arm acceleration; the marker was retained."):_("Acceleration will be retried after you restart CiukiOS."));
        }
        break;
    case CP_DISPLAY_TABS_ID:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < 4 + (a->board.page != NULL) && a->page==CP_DISPLAY && !a->mode_state) {
            if(a->web_invalid) { text(a,C_STATUS,_("Correct the Web item before changing pages."));return; }
            int tab=e->index==CP_BOARD_TAB_INDEX ? CP_BOARD : e->index;   /* fx-voodoo12 round 3 */
            if (a->display_tab != tab) cp_preview_cancel(a);
            a->display_tab=tab; build(a); du_focus(u,CP_DISPLAY_TABS_ID);
        }
        break;
    case CP_OK:
        if (cp_display_page(a->page) && e->type == DU_EV_ACTIVATE) {
            a->display_accept=1;
            struct du_event apply={.type=DU_EV_ACTIVATE,.id=CP_APPLY};
            cp_display_event(a,&apply);
            if (a->display_accept && !a->display_dirty && !a->display_write && !a->mode_state) cp_display_accept(a);
        }
        break;
    case CP_CANCEL: if (e->type == DU_EV_ACTIVATE) cp_close(a); break;
    case CP_LOG_PREV: case CP_LOG_NEXT: case CP_OPEN_LOG:
        if (e->type==DU_EV_ACTIVATE) {
            if (e->id==CP_LOG_PREV && a->log_offset>=CP_LOG_BYTES) a->log_offset-=CP_LOG_BYTES;
            if (e->id==CP_LOG_NEXT && a->log_offset+a->log.len<a->log_total) a->log_offset+=CP_LOG_BYTES;
            log_refresh(a);
        }
        break;
    case CP_SAVER_KIND:
        if (e->type==DU_EV_ACTIVATE) {
            struct du_widget *w=du_get(u,CP_SAVER_KIND);
            du_popup(u,a->saver_items,4,w->box.x,w->box.y+w->box.h,CP_SAVER_KIND);
        }
        break;
    case CP_SAVER_NONE: case CP_SAVER_BLANK: case CP_SAVER_LOGO: case CP_SAVER_STARS:
        if (e->type==DU_EV_ACTIVATE) {
            int choice=e->id-CP_SAVER_NONE;
            a->cfg.saver_enabled=choice!=0;
            if (choice) {
                a->cfg.saver_kind=choice-1;
                if (a->cfg.saver_seconds<60) a->cfg.saver_seconds=60;
                if (a->cfg.saver_seconds>86400) a->cfg.saver_seconds=86400;
            }
            save=1; build(a);
        }
        break;
    case CP_SAVER_UP: case CP_SAVER_DOWN:
        if (e->type==DU_EV_ACTIVATE) {
            int value=a->cfg.saver_seconds/60+(e->id==CP_SAVER_UP ? 1 : -1);
            if (value>=1 && value<=1440) { a->cfg.saver_seconds=value*60; save=1; build(a); du_focus(u,CP_SAVER_WAIT); }
        }
        break;
    case CP_SAVER_WAIT:
        if (e->type==DU_EV_COMMIT) {
            char value[16]; snprintf(value,sizeof(value),"%d",a->cfg.saver_seconds/60);
            du_set_text(du_get(u,CP_SAVER_WAIT),value); du_invalidate_widget(u,CP_SAVER_WAIT);
        }
        if (e->type==DU_EV_CHANGE) {
            const char *s=du_get(u,CP_SAVER_WAIT)->text; char *end;
            long value=strtol(s,&end,10);
            if (*s && !*end && value>=1 && value<=1440) { a->cfg.saver_seconds=(int)value*60; save=1; }
        }
        break;
    case CP_MONITOR_WAIT:
        if (e->type==DU_EV_CHANGE && e->index>=0 && e->index<=1440) {
            a->cfg.monitor_seconds=e->index*60; save=1; build(a);
        }
        break;
    case CP_SAVER_PASSWORD:
        if (e->type==DU_EV_CHANGE && accounts_mode(a)) {   /* sec-user-04 */
            if (secure_pref_save(a,DESK_SECURE_SAVER,e->index!=0)) text(a,C_STATUS,_("The screen saver setting could not be saved."));
            build(a);
        } else if (e->type==DU_EV_CHANGE && a->user_loaded && !a->user_busy) {
            user_submit(a,USERS_POLICY); build(a);
        }
        break;
    case CP_SAVER_CHANGE:
        if (e->type==DU_EV_ACTIVATE) cp_open(a,CP_PASSWORDS);
        break;
    case CP_SAVER_POWER:
        if (e->type==DU_EV_ACTIVATE && a->host.open_applet &&
            a->host.open_applet(a->host.ctx,CP_POWER))
            text(a,C_STATUS,_("Power Management could not be opened."));
        break;
    case CP_SAVER_SETTINGS:
        if (e->type==DU_EV_ACTIVATE)
            du_message(u,CP_SAVER_SETTINGS,_("Screen Saver Settings"),_("This screen saver has no additional settings."),DU_DLG_ICON_INFO,NULL,0,0,0);
        break;
    case CP_SAVER_PREVIEW:
        if (e->type==DU_EV_ACTIVATE && a->host.apply &&
            a->host.apply(a->host.ctx,DESK_SETTINGS_SAVER_PREVIEW,a->cfg.saver_kind,0))
            text(a,C_STATUS,_("Screen saver preview could not be started."));
        break;
    case CP_POWER_ACTION:
        if (e->type == DU_EV_ACTIVATE && a->host.power && a->host.power(a->host.ctx))
            text(a,C_STATUS,_("The shutdown dialog could not be opened."));
        break;
    case C_DRIVERS: case C_LEASES:
        if (e->type == DU_EV_SELECT || e->type == DU_EV_OPEN) {
            a->detail_list = e->id; a->detail_index = e->index < 0 ? 0 : (unsigned)e->index;
            if (e->type == DU_EV_OPEN) details(a);
        }
        break;
    case C_DETAILS: if (e->type == DU_EV_ACTIVATE) details(a); break;
    case C_SYSTEM_TABS:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < 7) {
            a->system_tab = e->index;
            cp_open(a,e->index==1 ? CP_DEVICES : e->index==3 ? CP_DRIVERS : CP_SYSTEM);
        }
        break;
    case CP_STARTUP_LIST:
        if (e->type==DU_EV_SELECT && e->index>=0 && e->index<a->startup_count) {
            a->startup_selected=e->index;
            du_get(u,CP_STARTUP_ENABLED)->value=a->startup[e->index].enabled;
            du_invalidate_widget(u,CP_STARTUP_ENABLED);
        }
        break;
    case CP_STARTUP_ENABLED:
        if (e->type==DU_EV_CHANGE && a->startup_selected>=0 && a->startup_selected<a->startup_count) {
            struct desk_startup_entry *item=&a->startup[a->startup_selected];
            int enabled=!!du_get(u,CP_STARTUP_ENABLED)->value;
            int error=a->host.startup_enable ? a->host.startup_enable(a->host.ctx,item,enabled) : -ENOSYS;
            if (!error) item->enabled=enabled;
            du_get(u,CP_STARTUP_ENABLED)->value=item->enabled;
            du_invalidate_widget(u,CP_STARTUP_ENABLED);
            a->startup_items[a->startup_selected].text[2]=item->enabled ? (item->error ? _("Invalid") : _("Enabled")) : _("Disabled");
            du_invalidate(u,du_get(u,CP_STARTUP_LIST)->box);
            text(a,CP_STARTUP_NOTE,error ? _("Startup setting could not be saved.") : _("Saved. Changes take effect at the next desktop start."));
        }
        break;
    case CP_STARTUP_REFRESH:
        if (e->type==DU_EV_ACTIVATE) build(a);
        break;
    case C_REFRESH: if (e->type == DU_EV_ACTIVATE) { refresh(a); build(a); } break;
    case C_DM_BY_TYPE: case C_DM_BY_CONNECTION:
        if (e->type == DU_EV_CHANGE) {
            a->dm_by_connection = e->id == C_DM_BY_CONNECTION;
            du_get(u, C_DM_BY_TYPE)->value = !a->dm_by_connection; du_get(u, C_DM_BY_CONNECTION)->value = a->dm_by_connection;
            cp_tree_build(a);
        }
        break;
    case C_TREE:
        if (e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < a->tree_count) {
            int index = a->tree_device[e->index];
            a->selected_device_id = index >= 0 ? a->devices.devices[index].id : 0;
            a->selected_child = 0; a->selected_virtual = 0;
            /* round 31: a virtual adapter has no PCI function or package of its own here; round 32: its row's Remove */
            if (index <= CP_TREE_VIRTUAL) a->selected_virtual = CP_TREE_VIRTUAL - index + 1;
            else if (index <= CP_TREE_CHILD) {                          /* round 27: a bus driver's child */
                const struct ciuki_device_children *parent = NULL;
                unsigned code = (unsigned)(CP_TREE_CHILD - index);
                if (cp_bus_child(a, code, &parent)) {
                    a->selected_child = (int)code + 1;
                    for (unsigned k = 0; k < a->devices.count; k++) {
                        const struct ciuki_device_record *d = &a->devices.devices[k];
                        if (d->bus_type == CIUKI_BUS_PCI && d->bus == parent->bus && d->slot == parent->slot && d->function == parent->function)
                            a->selected_device_id = d->id;
                    }
                }
            }
            du_get(u, C_PROPERTIES)->disabled = !a->devices_ok || (index < 0 && !a->selected_child && index > CP_TREE_VIRTUAL);
            dm_buttons(a);
            cp_pack_buttons(a);
        }
        if (e->type == DU_EV_OPEN && e->index >= 0 && (unsigned)e->index < a->tree_count) {
            int device = a->tree_device[e->index];
            if (device <= CP_TREE_VIRTUAL) virtual_properties(a, (unsigned)(CP_TREE_VIRTUAL - device));
            else if (device <= CP_TREE_CHILD) child_properties(a, (unsigned)(CP_TREE_CHILD - device));
            else if (device < 0) { a->collapsed ^= 1u << (unsigned)(-device - 1); cp_tree_build(a); }
            else { a->properties_device = device; properties(a, 0); }
        }
        break;
    case C_PROPERTIES:
        if (e->type == DU_EV_ACTIVATE) {
            struct du_widget *tree = du_get(u, C_TREE);
            if (tree && tree->active < a->tree_count && a->tree_device[tree->active] <= CP_TREE_VIRTUAL)
                virtual_properties(a, (unsigned)(CP_TREE_VIRTUAL - a->tree_device[tree->active]));
            else if (tree && tree->active < a->tree_count && a->tree_device[tree->active] <= CP_TREE_CHILD)
                child_properties(a, (unsigned)(CP_TREE_CHILD - a->tree_device[tree->active]));
            else if (tree && tree->active < a->tree_count && a->tree_device[tree->active] >= 0) {
                a->properties_device = a->tree_device[tree->active]; properties(a, 0);
            }
        }
        break;
    case D_PROPERTIES:
        if(e->type==DU_EV_DIALOG && e->index<2) properties(a,e->index==1);
        else if(e->type==DU_EV_DIALOG && e->index==2 && a->properties_restart && a->host.restart && a->host.restart(a->host.ctx))
            hw_message(a,_("Device Manager"),_("The computer could not be restarted now. Restart it from the Start menu."),DU_DLG_ICON_ERROR);
        break;
    case C_FIRMWARE:
        if (e->type == DU_EV_ACTIVATE) { memset(&a->firmware, 0, sizeof(a->firmware)); firmware_show(a, 0); }
        break;
    case D_FIRMWARE:
        if (e->type == DU_EV_DIALOG && e->index < 2)
            firmware_show(a, e->index == 0 ? (a->firmware_index ? a->firmware_index - 1 : 0) :
                          a->firmware_index + 1 < a->firmware.total ? a->firmware_index + 1 : a->firmware_index);
        break;
    case C_SERIAL: if (e->type == DU_EV_CHANGE) a->serial_next = du_get(u, C_SERIAL)->value != 0; break;
    case C_BOOT_APPLY:
        if (e->type == DU_EV_ACTIVATE) {
            char current[CP_BOOT_MAX], out[CP_BOOT_MAX]; size_t n = 0;
            if (!a->host.boot_load || a->host.boot_load(a->host.ctx, current, sizeof(current), &n) ||
                cp_boot_serial(current, n, a->serial_next, out, sizeof(out)) || !a->host.boot_save ||
                a->host.boot_save(a->host.ctx, out, strlen(out))) text(a, C_STATUS, _("BOOT.CFG could not be saved."));
            else text(a, C_STATUS, _("Saved. Serial logging changes at the next boot."));
        }
        break;
    case C_CLOSE: if (e->type == DU_EV_ACTIVATE) cp_close(a); break;
    case 4133:
        if(e->type==DU_EV_ACTIVATE) advanced_open(a);
        break;
    case 4138:   /* fx-powerdisp: Brightness... */
        if (e->type==DU_EV_ACTIVATE && a->host.open_applet && a->host.open_applet(a->host.ctx,CP_POWER))
            text(a,C_STATUS,_("Power Management could not be opened."));
        break;
    case 4132:
        if(e->type==DU_EV_ACTIVATE) cp_open(a,CP_FONTS);
        break;
    case 4130:
        if(e->type==DU_EV_ACTIVATE) {
            static struct du_file_filter filters[5];   /* the dialog keeps the pointer */
            filters[0]=(struct du_file_filter){_("Pictures (BMP, PNG, JPEG, GIF)"),"*.bmp;*.png;*.jpg;*.jpeg;*.jpe;*.gif"};
            filters[1]=(struct du_file_filter){_("Bitmap (*.bmp)"),"*.bmp"}; filters[2]=(struct du_file_filter){"PNG (*.png)","*.png"}; /* l10n-ignore: format names */
            filters[3]=(struct du_file_filter){"JPEG (*.jpg;*.jpeg;*.jpe)","*.jpg;*.jpeg;*.jpe"}; filters[4]=(struct du_file_filter){"GIF (*.gif)","*.gif"}; /* l10n-ignore: format names */
            struct du_file_options options={.flags=DU_FILE_FILE_MUST_EXIST|DU_FILE_PATH_MUST_EXIST,
                .title=_("Choose a desktop background"),.folder=CFG_WALLPAPER_DIR,.name="",
                .filters=filters,.filter_count=sizeof(filters)/sizeof(*filters)};
            if (du_file_open(u,4131,&options)) text(a,C_STATUS,_("The picture folder could not be opened."));
        }
        break;
    case 4131:
        if(e->type==DU_EV_DIALOG && !e->index) {
            if(e->text && strlen(e->text)<sizeof(a->cfg.wallpaper) && wallpaper_path(e->text)) {
                snprintf(a->cfg.wallpaper,sizeof(a->cfg.wallpaper),"%s",e->text); a->preview_valid=0; save=1;
                text(a,C_STATUS,_("Wallpaper selected. Apply to publish it on the desktop."));
            } else text(a,C_STATUS,_("Choose a BMP, PNG, JPEG or GIF image."));
        }
        break;
    case C_THEME:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < CFG_THEMES) {
            (void)cfg_skin_use(&a->cfg, cfg_theme_names[e->index]); save = 1; a->preview_valid = 0;   /* fx-themes: the skin with its own scheme */
        }
        break;
    case C_WALL:
        if (e->type == DU_EV_SELECT && e->index >= 0) {
            if(!wallpaper_spec(a,(unsigned)e->index,a->cfg.wallpaper,sizeof(a->cfg.wallpaper))) break;
            save = 1; a->preview_valid = 0;
        }
        break;
    case CP_WALL_PATTERN:
        if (e->type==DU_EV_SELECT && e->index>=0 && e->index<DESK_WALL_PATTERNS &&
            du_get(u,CP_WALL_PATTERN) && !du_get(u,CP_WALL_PATTERN)->disabled) {
            a->cfg.wallpaper_pattern=e->index; save=1; a->preview_valid=0;
        }
        break;
    case C_POS0: case C_POS1: case C_POS2: case C_POS3: case C_POS4:
        if (e->type == DU_EV_ACTIVATE) { a->cfg.wallpaper_mode = mode_order[e->id - C_POS0]; save = 1; a->preview_valid = 0; }
        break;
    case C_COL0: case C_COL1: case C_COL2: case C_COL3: case C_COL4: case C_COL5:
        if (e->type == DU_EV_ACTIVATE) { a->cfg.desktop_color = swatches[e->id - C_COL0]; save = 1; a->preview_valid = 0; }
        break;
    case C_RGB_R: case C_RGB_G: case C_RGB_B:
        if (e->type == DU_EV_CHANGE && e->index >= 0 && e->index <= 255) {
            unsigned shift=(unsigned)(C_RGB_B-e->id)*8u;
            a->cfg.desktop_color=(a->cfg.desktop_color&~(0xffu<<shift))|((uint32_t)e->index<<shift);
            save=1; a->preview_valid=0;
        }
        break;
    case C_ICONS: if (e->type == DU_EV_CHANGE) { a->cfg.desktop_icons = !!e->index; save = 1; } break;
    case C_REPEAT_DELAY: if(e->type==DU_EV_CHANGE) {a->cfg.repeat_delay=e->index;save=1;} break;
    case C_REPEAT_SPEED: if(e->type==DU_EV_CHANGE) {a->cfg.repeat_speed=e->index;save=1;} break;
    case C_BLINK: if(e->type==DU_EV_CHANGE) {a->cfg.cursor_blink_ms=e->index*100;save=1;} break;
    case C_TOUCHPAD_TAP: case C_TOUCHPAD_SCROLL:
        if (e->type==DU_EV_CHANGE && a->host.touchpad_query && a->host.touchpad_query(a->host.ctx)>0) {
            if (e->id==C_TOUCHPAD_TAP) a->cfg.touchpad_tapping=!!e->index;
            else a->cfg.touchpad_scrolling=!!e->index;
            save=1;
        } break;
    case C_MM_PLAYBACK: case C_MM_CAPTURE: case C_MM_MIDI:
        if (e->type==DU_EV_SELECT) {
            unsigned role=e->id==C_MM_PLAYBACK ? 0 : e->id==C_MM_CAPTURE ? 1 : 2;
            if (e->index>=0 && (unsigned)e->index<a->endpoint_count[role]) {
                a->cfg.audio_preferred[role]=(int)a->endpoints[role][e->index].identity;
                changed(a); build(a);
            }
        } break;
    case C_MM_GAIN:
        if (e->type==DU_EV_CHANGE && e->index>=0 && e->index<=100 && a->endpoint_count[1]) {
            const struct ciuki_audio_endpoint *ep=&a->endpoints[1][a->endpoint_selected[1]];
            if ((ep->flags&CIUKI_ENDPOINT_GAIN) && ep->source<4) {
                static const unsigned lines[]={CIUKI_MIXER_MIC,CIUKI_MIXER_LINE,CIUKI_MIXER_CD,CIUKI_MIXER_WAVE};
                struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=lines[ep->source],
                    .recording=1,.left=e->index,.right=e->index};
                if (preferences_line_edit(a,&line))
                    text(a,C_STATUS,_("The recording level could not be changed."));
            }
        } break;
    case C_SWAP: if(e->type==DU_EV_CHANGE) {a->cfg.mouse_swap=e->index!=0;save=1;} break;
    case C_TRAILS: if(e->type==DU_EV_CHANGE) {a->cfg.mouse_trails=e->index ? e->index+1 : 0;save=1;} break;
    case C_WHEEL: if(e->type==DU_EV_CHANGE) {a->cfg.wheel_lines=e->index;save=1;} break;
    case C_LAYOUT_SWITCH: if(e->type==DU_EV_SELECT && e->index>=0 && e->index<3) {a->cfg.layout_switch=e->index;save=1;} break;
    case C_KEY_INDICATOR: if(e->type==DU_EV_CHANGE) {a->cfg.language_indicator=e->index!=0;save=1;} break;
    case C_KEY_CHOICE: if(e->type==DU_EV_SELECT && e->index>=0 && e->index<CFG_KEYS_COUNT) a->layout_choice=e->index; break;
    case C_KEY_ADD: if(e->type==DU_EV_ACTIVATE) {
        if (!cfg_keyboard_add(&a->cfg,a->layout_choice)) {a->key_selected=a->layout_choice;save=1;}
        else text(a,C_STATUS,_("This layout is already installed."));
    } break;
    case C_KEY_REMOVE: if(e->type==DU_EV_ACTIVATE) {
        if (!cfg_keyboard_remove(&a->cfg,a->key_selected)) {a->key_selected=a->cfg.keyboard;save=1;}
    } break;
    case C_KEY_PROPERTIES: if(e->type==DU_EV_ACTIVATE) {
        if (!cfg_keyboard_replace(&a->cfg,a->key_selected,a->layout_choice)) {a->key_selected=a->layout_choice;save=1;}
        else text(a,C_STATUS,_("Choose a layout that is not already installed."));
    } break;
    case C_KEY_DEFAULT: if(e->type==DU_EV_ACTIVATE) {
        a->cfg.keyboard_default=a->cfg.keyboard=a->key_selected;save=1;
    } break;
    case C_MM_HARDWARE:
    case C_KEY_HARDWARE: if(e->type==DU_EV_ACTIVATE) {
        unsigned hardware_class=e->id==C_KEY_HARDWARE ? CIUKI_DEVICE_KEYBOARD : CIUKI_DEVICE_SOUND;
        cp_open(a,CP_DEVICES);
        a->collapsed &= ~(1u | (2u << hardware_class));
        a->selected_device_id=0;
        for(unsigned i=0;a->devices_ok && i<a->devices.count;i++)
            if(a->devices.devices[i].class_id==hardware_class) { a->selected_device_id=a->devices.devices[i].id;break; }
        cp_tree_build(a);
        if(!a->selected_device_id)text(a,C_STATUS,hardware_class==CIUKI_DEVICE_KEYBOARD ? _("No keyboard hardware is present in the retained inventory.") : _("No sound hardware is present in the retained inventory."));
    } break;
    case C_POINTER: if(e->type==DU_EV_ACTIVATE) {a->mouse_tab=1;build(a);} break;
    case C_DOUBLE_TEST: if(e->type==DU_EV_ACTIVATE) {
        static uint64_t last; uint64_t now=a->ui->now;
        text(a,C_DOUBLE_TEST,last && now>=last && now-last<=(uint64_t)a->cfg.double_click_ms*1000000 ? _("Double click detected") : _("Click again to test")); last=now;
    } break;
    case C_MOUSE_ACCEL:
        if(e->type==DU_EV_CHANGE && e->index>=0 && e->index<=2) {a->cfg.mouse_acceleration=e->index;save=1;} break;
    case C_SPEED: if (e->type == DU_EV_CHANGE) { if(e->index<0 || e->index>=20) break; a->cfg.mouse_spi_speed=1+e->index; a->cfg.mouse_speed=(a->cfg.mouse_spi_speed+1)/2; save = 1; } break;
    case C_DBL: if (e->type == DU_EV_CHANGE) { a->cfg.double_click_ms = 200 + e->index * 100; save = 1; } break;
    case C_KEY: if(e->type==DU_EV_SELECT && e->index>=0 && e->index<a->key_count) {
        a->key_selected=a->key_ids[e->index];a->layout_choice=a->key_selected;
    } break;
    case C_VOL: case C_MUTE:
        if (e->type == DU_EV_CHANGE) {
            if (e->id == C_VOL) a->volume = e->index; else a->muted = !!e->index;
            preferences_changed(a);
        }
        break;
    case C_SOUND_LIST:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < SOUND_EVENTS) a->sound_selected = (unsigned)e->index;
        break;
    case C_SOUND_TEST: case C_HARDWARE:
        if (e->type == DU_EV_ACTIVATE) {
            if (e->id == C_HARDWARE) a->audio_before_ok = a->host.audio_diagnostics &&
                !a->host.audio_diagnostics(a->host.ctx, &a->audio_before) &&
                a->audio_before.version == 1 && a->audio_before.size == sizeof(a->audio_before);
            int r = a->host.apply ? a->host.apply(a->host.ctx,e->id == C_HARDWARE ? DESK_SETTINGS_AUDIO_TEST : DESK_SETTINGS_SOUND_TEST,
                                               e->id == C_HARDWARE ? 0 : (int)a->sound_selected,0) : -1;
            if (!r && e->id == C_HARDWARE) a->audio_testing = 1;
            if (r && e->id == C_HARDWARE) { cp_audio_result(a, r); break; }
            text(a,C_STATUS,r ? _("Audio test could not start.") : e->id == C_HARDWARE ? _("Testing audio hardware...") : _("Playing selected sound."));
        }
        break;
    case C_MM_CD:
        if (e->type==DU_EV_CHANGE && a->page==CP_MULTIMEDIA && a->host.audio_line) {
            unsigned volume=(unsigned)du_get(u,C_MM_CD)->value;
            struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=CIUKI_MIXER_CD,.left=volume,.right=volume};
            int error=preferences_line_edit(a,&line);
            text(a,C_STATUS,error ? _("CD volume could not be changed.") : _("Choose Apply to use this CD volume."));
        }
        break;
    case C_MM_ADVANCED:
        if(e->type==DU_EV_ACTIVATE) {
            char text[768];size_t at=0;
            const char *const kinds[]={_("Playback"),_("Recording"),"MIDI"};
            for(unsigned role=0;role<3;role++)for(unsigned i=0;i<a->endpoint_count[role] && at+110<sizeof(text);i++)
                at+=(size_t)snprintf(text+at,sizeof(text)-at,"%s: %s%s\n",kinds[role],a->endpoints[role][i].name,
                    i==a->endpoint_selected[role] ? _(" (preferred)") : "");
            if(!at)snprintf(text,sizeof(text),_("No multimedia devices are available.\n"));
            const char *const buttons[]={_("Device Manager"),_("Codecs"),_("Close")};
            du_message(u,D_MM_ADVANCED,_("Multimedia devices"),text,DU_DLG_ICON_INFO,buttons,3,2,2);
        }
        break;
    case D_MM_ADVANCED:
        if(e->type==DU_EV_DIALOG && e->index==0)cp_open(a,CP_DEVICES);
        else if(e->type==DU_EV_DIALOG && e->index==1) {
            a->codec_open=1;codec_submit(a,CPC_LIST);
        }
        break;
    case D_MM_CODECS:
        if(e->type==DU_EV_DIALOG && e->index==0 && a->host.multimedia_open)
            (void)a->host.multimedia_open(a->host.ctx,1);
        break;
    case C_MM_VOLUME: case C_MM_RECORDER: case C_MM_MUSIC:
        if (e->type==DU_EV_ACTIVATE) {
            int error=a->host.multimedia_open ? a->host.multimedia_open(a->host.ctx,(unsigned)(e->id-C_MM_VOLUME)) : -ENOSYS;
            text(a,C_STATUS,error ? _("The multimedia program could not be opened.") : _("Program requested."));
        }
        break;
    case C_SOUND_BROWSE:
        if (e->type==DU_EV_ACTIVATE)
            du_file_dialog(u,D_SOUND_BROWSE,0,_("Choose a PCM WAV sound (22050 Hz, mono, 16-bit, up to 2 seconds)"),SOUND_DIR,"",NULL,NULL);
        break;
    case C_SOUND_NONE: case D_SOUND_BROWSE:
        if ((e->id==C_SOUND_NONE && e->type==DU_EV_ACTIVATE) ||
            (e->id==D_SOUND_BROWSE && e->type==DU_EV_DIALOG && !e->index && e->text)) {
            const char *path=e->id==C_SOUND_NONE ? "" : e->text;
            struct sound_scheme next=a->sounds;
            if (sound_assign(&next,a->sound_selected,path) || (path[0] &&
                (!a->host.sound_validate || a->host.sound_validate(a->host.ctx,path)))) {
                text(a,C_STATUS,_("Cannot assign this sound: choose a supported PCM WAV file.")); break;
            }
            if (!sound_commit(a,&next)) a->sound_named[0]=0;
        }
        break;
    case C_SCHEME_SAVE:
        if (e->type==DU_EV_ACTIVATE) du_input_box(u,D_SCHEME_SAVE,_("Save sound scheme"),_("Name (letters, digits, hyphen or underscore):"),a->sound_named);
        break;
    case D_SCHEME_SAVE:
        if (e->type==DU_EV_DIALOG && !e->index && e->text) {
            if (!a->host.sound_scheme || a->host.sound_scheme(a->host.ctx,SOUND_SCHEME_SAVE,e->text,&a->sounds))
                text(a,C_STATUS,_("Scheme could not be saved. Choose a valid custom name."));
            else { snprintf(a->sound_named,sizeof(a->sound_named),"%s",e->text); build(a); text(a,C_STATUS,_("Named scheme saved.")); }
        }
        break;
    case C_SCHEME_DELETE:
        if (e->type==DU_EV_ACTIVATE && a->sound_named[0]) {
            int r=a->host.sound_scheme ? a->host.sound_scheme(a->host.ctx,SOUND_SCHEME_DELETE,a->sound_named,&a->sounds) : -ENOSYS;
            if (r) text(a,C_STATUS,r==-EACCES || r==-EPERM ? _("This scheme is shared by all users. You must be an administrator to delete it.") :
                                   _("Scheme could not be deleted."));
            else { a->sound_named[0]=0; build(a); text(a,C_STATUS,_("Named scheme deleted; active sounds retained.")); }
        }
        break;
    case C_SOUND_ENABLED: case C_SCHEME: case C_UI_VOL:
        if ((e->id == C_SCHEME && e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < 3+a->sound_name_count) ||
            (e->id == C_UI_VOL && e->type == DU_EV_CHANGE && e->index >= 0 && e->index <= 100) ||
            (e->id == C_SOUND_ENABLED && (e->type == DU_EV_CHANGE || e->type == DU_EV_ACTIVATE))) {
            struct sound_scheme next = a->sounds;
            if (e->id == C_SCHEME) {
                if (!e->index) { int volume = next.volume; sound_defaults(&next); next.volume = volume; }
                else if (e->index==1) next.enabled = 0;
                else if (e->index==2) break;
                else if (!a->host.sound_scheme || a->host.sound_scheme(a->host.ctx,SOUND_SCHEME_LOAD,a->sound_names[e->index-3],&next)) {
                    text(a,C_STATUS,_("Scheme could not be loaded.")); break;
                }
            } else if (e->id == C_UI_VOL) next.volume = e->index;
            else next.enabled = !next.enabled;
            if (!sound_commit(a,&next)) {
                if (e->id==C_SCHEME && e->index>=3)
                    snprintf(a->sound_named,sizeof(a->sound_named),"%s",a->sound_names[e->index-3]);
                else a->sound_named[0]=0;
            }
        }
        break;
    case C_H24: if (e->type == DU_EV_CHANGE) { a->cfg.clock_24h = !!e->index; save = 1; cp_tick(a); } break;
    case C_SECONDS: if (e->type == DU_EV_CHANGE) { a->cfg.clock_seconds = !!e->index; save = 1; cp_tick(a); } break;
    case C_TASKBAR_TOP: if (e->type==DU_EV_CHANGE || e->type==DU_EV_ACTIVATE) { a->cfg.taskbar_top=!a->cfg.taskbar_top;save=1; }break;
    case C_TASKBAR_AUTOHIDE: if (e->type==DU_EV_CHANGE || e->type==DU_EV_ACTIVATE) { a->cfg.taskbar_autohide=!a->cfg.taskbar_autohide;save=1; }break;
    case C_START_SMALL: if (e->type==DU_EV_CHANGE || e->type==DU_EV_ACTIVATE) { a->cfg.start_small=!a->cfg.start_small;save=1; }break;
    case C_TASKBAR_CLOCK: if (e->type == DU_EV_CHANGE || e->type == DU_EV_ACTIVATE) { a->cfg.taskbar_clock = !a->cfg.taskbar_clock; save = 1; } break;
    case C_QUICK_LAUNCH: if (e->type == DU_EV_CHANGE || e->type == DU_EV_ACTIVATE) { a->cfg.quick_launch = !a->cfg.quick_launch; save = 1; } break;
    default: break;
    }
    if (save && cp_display_page(a->page)) {
        a->cfg.appearance.item[AP_DESKTOP].colour=a->cfg.desktop_color;
        a->display_dirty = 1;
        text(a,C_STATUS,_("Choose Apply to save, or Cancel to discard changes."));
    } else if (save) changed(a);
    sync(a);
}
static void event(struct du_ui *u,const struct du_event *e,void *user)
{
    event_dispatch(u,e,user);
    struct cp_app *a=user;
    if(cp_display_page(a->page) && a->display_session && !a->display_write && !a->mode_state) {
        static struct ciuki_settings projected;
        projected=a->display_original; display_copy(&projected,&a->cfg);
        a->display_dirty=a->display_sounds_dirty || memcmp(&projected,&a->display_original,sizeof(projected)) ||
            !preferences_sound_equal(&a->sounds,&a->display_original_sounds);
        cp_display_sync(a);
    }
    preferences_sync(user);
    regional_sync(user);
    dt_sync(user);
    internet_sync(user);
    network_sync(user);
    setup_sync(user); hp_wait_sync(user); user_options_sync(user); game_sync(user);
}
static void items(struct du_item *out, char labels[][48], unsigned count, const char *(*name)(struct cp_app *, unsigned), struct cp_app *a)
{
    for (unsigned k = 0; k < count; k++) {
        snprintf(labels[k], 48, "%s", name(a, k));
        memset(&out[k], 0, sizeof(out[k]));
        out[k].text[0] = labels[k];
    }
}
static void list_style(struct du_widget *w, const char *title)
{
    w->view = DU_DETAILS; w->column_count = 1; w->inactive_selection = 1;
    w->columns[0] = (struct du_column){title, w->box.w - 22, 0};
}
static const char *wall_label(struct cp_app *a, unsigned k)
{
    if(k>=wallpaper_count(a)) return "";
    if (k == 0) return _("(None)");
    if (k == 1) return _("Ciuki portrait");
    if (k < 2 + DESK_BUILTIN_WALLPAPERS) return D_("desktop", desk_builtin_wallpapers[k - 2].label);
    unsigned file_start = 2 + DESK_BUILTIN_WALLPAPERS;
    const char *path = a->wall_names[k - file_start], *base = strrchr(path, '/');
    return base ? base + 1 : path;
}
/* Device inventory validation precedes every use of counted arrays/strings. */
int cp_snapshot_valid(const struct ciuki_devices_info *s)
{
    if (s->version != CIUKI_DEVICES_VERSION || s->size != sizeof(*s) || s->count > CIUKI_DEVICES_MAX ||
        s->driver_count > CIUKI_DRIVERS_MAX || s->lease_count > CIUKI_LEASES_MAX ||
        !memchr(s->cpu_vendor, 0, sizeof(s->cpu_vendor)) || !memchr(s->cpu_brand, 0, sizeof(s->cpu_brand)) ||
        !memchr(s->boot_options, 0, sizeof(s->boot_options))) return 0;
    for (unsigned i = 0; i < s->count; i++) {
        const struct ciuki_device_record *d = &s->devices[i];
        if (d->class_id >= CIUKI_DEVICE_CLASSES || d->state > CIUKI_DEVICE_FIRMWARE_FIRST || d->bus_type > CIUKI_BUS_PCMCIA ||
            d->resource_count > CIUKI_DEVICE_RESOURCES || !memchr(d->name, 0, sizeof(d->name)) ||
            !memchr(d->driver, 0, sizeof(d->driver)) || !memchr(d->reason, 0, sizeof(d->reason)) ||
            !memchr(d->driver_display_name,0,sizeof(d->driver_display_name)) ||
            d->accel_ready>1 || d->native_used>1 || d->cpu_ready>1) return 0;
        for (unsigned j = 0; j < d->resource_count; j++) {
            const struct ciuki_device_resource *r = &d->resources[j];
            if (r->type > CIUKI_RESOURCE_MEMORY || r->end < r->start ||
                (!(r->flags & CIUKI_RESOURCE_UNKNOWN_SIZE) && r->end == r->start)) return 0;
        }
    }
    for (unsigned i = 0; i < s->driver_count; i++) {
        const struct ciuki_driver_record *r = &s->drivers[i];
        if (!memchr(r->name, 0, sizeof(r->name)) || !memchr(r->build, 0, sizeof(r->build)) ||
            !memchr(r->policy, 0, sizeof(r->policy)) || r->state > CIUKI_DEVICE_FIRMWARE_FIRST) return 0;
    }
    for (unsigned i = 0; i < s->lease_count; i++) {
        const struct ciuki_device_lease *r = &s->leases[i];
        if (!memchr(r->owner, 0, sizeof(r->owner)) || r->type > CIUKI_RESOURCE_MEMORY || r->state > 6 || r->end <= r->start) return 0;
    }
    return 1;
}
const char *cp_device_class(unsigned k)
{
    const char *const names[] = {_("System devices"), _("Display adapters"), _("Keyboards"), _("Mice"), _("Disk drives"),
        _("CD-ROM drives"), _("Sound"), _("Network adapters"), _("Ports"), _("PCMCIA socket")};
    return k < CIUKI_DEVICE_CLASSES ? names[k] : _("Unknown devices");
}
const char *cp_device_state(unsigned k)
{
    const char *const names[] = {_("Ready"), _("Absent"), _("Quarantined"), _("Firmware-first")};
    return k < 4 ? names[k] : _("Unknown");
}
static const char *class_icon(unsigned k)
{
    static const char *const names[] = {"settings:system", "device:display", "device:keyboard", "device:mouse",
        "device:harddisk", "device:cdrom", "device:sound-card", "device:network", "utilities-terminal", "device:pccard"};
    return k < CIUKI_DEVICE_CLASSES ? names[k] : "settings:system";
}
/* One entry by its exact quoted key: the closing quote keeps "vvvv:dddd" from matching inside a
 * subsystem key "vvvv:dddd:ssss:SSSS" (fx-areafix2). */
static int hwid_lookup_key(const char *json, const char *key, char *out, size_t size)
{
    if (!json || !out || size < 2) return -1;
    const char *entry = strstr(json, key);
    if (!entry || !(entry = strchr(entry + strlen(key), ':'))) return -1;
    while (*++entry == ' ' || *entry == '\t' || *entry == '\r' || *entry == '\n') {}
    if (*entry++ != '"') return -1;
    size_t n = 0;
    while (*entry && *entry != '"' && n + 1 < size && n < 64) out[n++] = *entry++;
    if (*entry != '"' || !n) return -1;
    out[n] = 0;
    return 0;
}
int cp_hwid_lookup_json(const char *json, unsigned vendor, unsigned device, char *out, size_t size)
{
    char key[16]; snprintf(key, sizeof(key), "\"%04x:%04x\"", vendor & 0xffffu, device & 0xffffu);
    return hwid_lookup_key(json, key, out, size);
}
int cp_hwid_lookup_json_subsys(const char *json, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device,
                               char *out, size_t size)
{
    if (!sub_vendor && !sub_device) return -1;
    char key[32]; snprintf(key, sizeof(key), "\"%04x:%04x:%04x:%04x\"", vendor & 0xffffu, device & 0xffffu,
                           sub_vendor & 0xffffu, sub_device & 0xffffu);
    return hwid_lookup_key(json, key, out, size);
}
int cp_pci_name(struct cp_app *a, unsigned vendor, unsigned device, unsigned sub_vendor, unsigned sub_device, char *out, size_t size)
{
    if ((sub_vendor || sub_device) && a->host.hwid_subsys_name &&
        !a->host.hwid_subsys_name(a->host.ctx, vendor, device, sub_vendor, sub_device, out, size) && out[0]) return 0;
    if (a->host.hwid_name && !a->host.hwid_name(a->host.ctx, vendor, device, out, size) && out[0]) return 0;
    return -1;
}
/* fx-ndis round 27: the bus-children snapshot of a PCI function, or NULL. */
/* fx-ndis round 30 (lead decision 5): every devnode of host h, read with
 * the version 2 query a page at a time (first += count until total), kept
 * in a list grown as needed; without the page query, version 1's (at most
 * four). 0, or -1 when memory runs out (the host is then left out). */
static int bus_child_store(struct cp_app *a, unsigned h, unsigned n)
{
    if (n <= a->bus_child_capacity[h]) return 0;
    unsigned capacity = a->bus_child_capacity[h] ? a->bus_child_capacity[h] : 4u;
    while (capacity < n) capacity *= 2u;
    struct ciuki_bus_child *child = realloc(a->bus_child[h], capacity * sizeof(*child));
    if (!child) return -1;
    a->bus_child[h] = child;
    char (*names)[200] = realloc(a->bus_child_name[h], capacity * sizeof(*names));
    if (!names) return -1;
    a->bus_child_name[h] = names;
    uint32_t *parent = realloc(a->bus_child_parent[h], capacity * sizeof(*parent));
    if (!parent) return -1;
    a->bus_child_parent[h] = parent; a->bus_child_capacity[h] = capacity;
    return 0;
}
static int bus_child_pages(struct cp_app *a, unsigned h, struct ciuki_device_children *q)
{
    a->bus_child_count[h] = 0;
    if (!a->host.device_children_page) {
        if (bus_child_store(a, h, q->count)) return -1;
        memcpy(a->bus_child[h], q->children, q->count * sizeof(q->children[0]));
        for (unsigned c = 0; c < q->count; c++) { a->bus_child_name[h][c][0] = 0; a->bus_child_parent[h][c] = CIUKI_BUS_CHILD_ROOT; }
        a->bus_child_count[h] = q->count;
        return 0;
    }
    struct ciuki_device_children_page *page = malloc(sizeof(*page));
    if (!page) return -1;
    uint32_t first = 0, total = 0;
    do {
        memset(page, 0, sizeof(*page));
        page->version = CIUKI_DEVICE_CHILDREN_PAGE_VERSION; page->size = sizeof(*page);
        page->bus = q->bus; page->slot = q->slot; page->function = q->function; page->first = first;
        if (a->host.device_children_page(a->host.ctx, page) || page->count > CIUKI_DEVICE_CHILDREN_PAGE ||
            (first && page->total != total)) break;              /* failed, or the bus changed meanwhile: what was read */
        total = page->total;
        if (bus_child_store(a, h, first + page->count)) { free(page); return -1; }
        memcpy(&a->bus_child[h][first], page->children, page->count * sizeof(page->children[0]));
        for (unsigned c = 0; c < page->count; c++) {
            a->bus_child_name[h][first + c][0] = 0;
            a->bus_child_parent[h][first + c] = page->parent[c];   /* round 32: kept for the tree */
        }
        first += page->count; a->bus_child_count[h] = first;
        if (!page->count) break;
    } while (first < total);
    free(page);
    return 0;
}
const struct ciuki_device_children *cp_bus_children(const struct cp_app *a, const struct ciuki_device_record *d)
{
    for (unsigned i = 0; a->bus_children && d && d->bus_type == CIUKI_BUS_PCI && i < a->bus_children_count; i++) {
        const struct ciuki_device_children *q = &a->bus_children[i];
        if (q->bus == d->bus && q->slot == d->slot && q->function == d->function) return q;
    }
    return NULL;
}
/* A child row's snapshot entry (code = child * CP_BUS_HOSTS + host), or NULL. */
const struct ciuki_bus_child *cp_bus_child(const struct cp_app *a, unsigned code, const struct ciuki_device_children **parent)
{
    unsigned host = code % CP_BUS_HOSTS, child = code / CP_BUS_HOSTS;
    if (!a->bus_children || host >= a->bus_children_count || child >= a->bus_child_count[host] || !a->bus_child[host]) return NULL;
    if (parent) *parent = &a->bus_children[host];
    return &a->bus_child[host][child];
}
static const char *product(struct cp_app *a, const struct ciuki_device_record *d, char *resolved, size_t size)
{
    /* Round 27: a function a WDM bus driver serves shows its INF's name, as
     * Windows shows a devnode's DeviceDesc. */
    const struct ciuki_device_children *bus = cp_bus_children(a, d);
    if (bus && bus->bus_name[0]) return bus->bus_name;
    if (d->bus_type == CIUKI_BUS_PCI) {
        if (!cp_pci_name(a, d->vendor, d->device, d->sub_vendor, d->sub_device, resolved, size)) return resolved;
        if (d->pci_class == 1 && d->subclass == 1) return _("PCI IDE controller");
        if (d->pci_class == 6) return _("PCI bridge");
        if (d->pci_class == 0x0c && d->subclass == 3) return _("USB controller");
        return cp_device_class(d->class_id);
    }
    if (d->bus_type == CIUKI_BUS_USB && a->host.usb_hwid_name &&
        !a->host.usb_hwid_name(a->host.ctx, d->vendor, d->device, resolved, size) && resolved[0]) return resolved;
    return d->name;
}
/* fx-ndis round 32: a devnode's Device Manager class: 0 none (Other
 * devices), 1 its network package (Network adapters), 2 a bus package's
 * driver (System devices: the bus INF's System class). */
static int child_kind(const struct ciuki_bus_child *ch)
{ return !(ch->flags & CIUKI_BUS_CHILD_DRIVER) ? 0 : ch->flags & CIUKI_BUS_CHILD_BUS ? 2 : 1; }
/* fx-ndis round 33 (agent A, lead decision 7): a virtual adapter row's
 * suffix: code 14 while its intermediate driver waits for a restart. */
static const char *virtual_suffix(const struct cp_virtual_adapter *v, char *out, size_t cap)
{
    if (v->restart) { snprintf(out, cap, _(" (problem code %u)"), 14u); return out; }
    return v->bound ? "" : _(" (not bound)");
}
/* One devnode row at depth (its name and problem, its class icon). */
static void child_row(struct cp_app *a, unsigned h, unsigned c, unsigned depth)
{
    const struct ciuki_bus_child *ch = &a->bus_child[h][c];
    unsigned code = c * CP_BUS_HOSTS + h, n = a->tree_count++;
    const char *name = ch->driver_name[0] ? ch->driver_name : ch->description[0] ? ch->description : ch->device_id;
    char problem[48] = "";
    if (ch->problem) snprintf(problem, sizeof(problem), _(" (problem code %u)"), ch->problem);
    snprintf(a->bus_child_name[h][c], sizeof(a->bus_child_name[h][c]), "%.140s%s", name, problem);
    a->tree_items[n].text[0] = a->bus_child_name[h][c]; a->tree_items[n].depth = (uint8_t)depth;
    const int kind = child_kind(ch);
    a->tree_items[n].icon16 = du_icon_argb(du_icon_name(kind == 1 ? class_icon(CIUKI_DEVICE_NETWORK) :
                                                        kind == 2 ? class_icon(CIUKI_DEVICE_SYSTEM) : "settings:system"), 16);
    a->tree_device[n] = CP_TREE_CHILD - (int)code;
}
/* Round 27: the visible children with (driver 1) or without (0) a driver
 * installed; with it (a class row) set, their rows are added below it.
 * Returns how many there are. Round 32: driver 1 the network devnodes,
 * 2 the devnodes a bus package drives (Windows lists a device by its
 * class in "View devices by type", whatever its parent). */
static unsigned child_rows(struct cp_app *a, struct du_item *it, int driver)
{
    unsigned count = 0;
    for (unsigned h = 0; a->bus_children && h < a->bus_children_count; h++)
        for (unsigned c = 0; c < a->bus_child_count[h] && a->bus_child[h]; c++) {
            const struct ciuki_bus_child *ch = &a->bus_child[h][c];
            if ((ch->flags & (CIUKI_BUS_CHILD_HIDDEN | CIUKI_BUS_CHILD_REMOVED)) || child_kind(ch) != driver) continue;
            count++;
            if (!it) continue;
            it->children = 1;
            if (!it->expanded || a->tree_count >= CP_TREE_MAX) continue;
            child_row(a, h, c, 2);
        }
    return count;
}
/* fx-ndis round 32: a devnode's depth below its function (1 for the
 * function bus's own children), following parent[] (each parent is listed
 * before its children, so the walk ends; bounded by the count anyway). */
static unsigned child_depth(const struct cp_app *a, unsigned h, unsigned c)
{
    unsigned depth = 1;
    uint32_t parent = a->bus_child_parent[h] ? a->bus_child_parent[h][c] : CIUKI_BUS_CHILD_ROOT;
    for (unsigned guard = 0; parent != CIUKI_BUS_CHILD_ROOT && guard < a->bus_child_count[h]; guard++) {
        unsigned k = 0;
        while (k < a->bus_child_count[h] && a->bus_child[h][k].index != parent) k++;
        if (k == a->bus_child_count[h]) break;
        depth++; parent = a->bus_child_parent[h][k];
    }
    return depth;
}
/* fx-ndis round 32: Windows 98 Device Manager's "View devices by
 * connection" (Windows 98 Resource Kit, chapter 24 "Displaying Hardware
 * Tree Information in Device Manager": Device Manager represents the
 * hardware tree; chapter 28 "Bus enumerators", Figure 28.11): the
 * computer, each device below it, and below a bus function its devnodes
 * nested by the devnode that reported them, in the PnP manager's order.
 * Root-enumerated virtual adapters sit directly below the computer. */
static void connection_rows(struct cp_app *a)
{
    if (a->collapsed & 1) return;
    for (unsigned k = 0; a->devices_ok && k < a->devices.count && a->tree_count < CP_TREE_MAX; k++) {
        const struct ciuki_device_record *d = &a->devices.devices[k];
        unsigned n = a->tree_count++;
        char resolved[65];
        enum dc_status ds = dc_status_of(hw_devices(a), d->id);
        snprintf(a->device_names[k], sizeof(a->device_names[k]), "%s%s%s", product(a, d, resolved, sizeof(resolved)),
                 d->state == CIUKI_DEVICE_QUARANTINED ? _(" (quarantined)") : d->state == CIUKI_DEVICE_ABSENT ? _(" (absent)") : "",
                 ds == DC_DISABLED ? _(" (disabled)") : ds == DC_REMOVED ? _(" (removed)") : "");
        a->tree_items[n].text[0] = a->device_names[k]; a->tree_items[n].depth = 1;
        a->tree_items[n].icon16 = du_icon_argb(du_icon_name(class_icon(d->class_id)), 16); a->tree_device[n] = (int)k;
        for (unsigned h = 0; a->bus_children && d->bus_type == CIUKI_BUS_PCI && h < a->bus_children_count; h++) {
            const struct ciuki_device_children *q = &a->bus_children[h];
            if (q->bus != d->bus || q->slot != d->slot || q->function != d->function) continue;
            for (unsigned c = 0; c < a->bus_child_count[h] && a->bus_child[h] && a->tree_count < CP_TREE_MAX; c++) {
                const struct ciuki_bus_child *ch = &a->bus_child[h][c];
                if (ch->flags & (CIUKI_BUS_CHILD_HIDDEN | CIUKI_BUS_CHILD_REMOVED)) continue;
                a->tree_items[n].children = 1; a->tree_items[n].expanded = 1;
                unsigned depth = 1 + child_depth(a, h, c);
                child_row(a, h, c, depth > 7 ? 7 : depth);
            }
        }
    }
    for (unsigned v = 0; v < a->virtual_count && a->tree_count < CP_TREE_MAX; v++) {
        unsigned n = a->tree_count++;
        char name[384], suffix[48];
        ciuki_ansi_label_utf8(a->virtual_adapters[v].name, sizeof(a->virtual_adapters[v].name), name, sizeof(name));
        snprintf(a->virtual_names[v], sizeof(a->virtual_names[v]), "%.140s%s", name, virtual_suffix(&a->virtual_adapters[v], suffix, sizeof(suffix)));
        a->tree_items[n].text[0] = a->virtual_names[v]; a->tree_items[n].depth = 1;
        a->tree_items[n].icon16 = du_icon_argb(du_icon_name(class_icon(CIUKI_DEVICE_NETWORK)), 16);
        a->tree_device[n] = CP_TREE_VIRTUAL - (int)v;
    }
}
void cp_tree_build(struct cp_app *a)
{
    struct du_widget *w = du_get(a->ui, C_TREE);
    int old = -1;
    for (unsigned k = 0; a->devices_ok && k < a->devices.count; k++)
        if (a->devices.devices[k].id == a->selected_device_id) { old = (int)k; break; }
    a->tree_count = 1;
    memset(a->tree_items, 0, sizeof(a->tree_items));
    a->tree_items[0].text[0] = _("Computer"); a->tree_items[0].children = 1;
    a->tree_items[0].expanded = !(a->collapsed & 1); a->tree_device[0] = -1;
    a->tree_items[0].icon16 = du_icon_argb(DU_ICON_CIUKI, 16);
    if (a->dm_by_connection) connection_rows(a);
    else if (!(a->collapsed & 1)) for (unsigned cls = 0; cls < CIUKI_DEVICE_CLASSES; cls++) {
        unsigned row = a->tree_count++;
        struct du_item *it = &a->tree_items[row];
        it->text[0] = cp_device_class(cls); it->depth = 1;
        it->expanded = !(a->collapsed & (2u << cls));
        it->icon16 = du_icon_argb(du_icon_name(class_icon(cls)), 16);
        a->tree_device[row] = -(int)cls - 2;
        if (!a->devices_ok) continue;
        for (unsigned k = 0; k < a->devices.count; k++) {
            const struct ciuki_device_record *d = &a->devices.devices[k];
            if (d->class_id != cls) continue;
            it->children = 1;
            if (!it->expanded) continue;
            unsigned n = a->tree_count++;
            char resolved[65];
            enum dc_status ds = dc_status_of(hw_devices(a), d->id);
            snprintf(a->device_names[k], sizeof(a->device_names[k]), "%s%s%s", product(a, d, resolved, sizeof(resolved)),
                     d->state == CIUKI_DEVICE_QUARANTINED ? _(" (quarantined)") : d->state == CIUKI_DEVICE_ABSENT ? _(" (absent)") : "",
                     ds == DC_DISABLED ? _(" (disabled)") : ds == DC_REMOVED ? _(" (removed)") : "");
            a->tree_items[n].text[0] = a->device_names[k]; a->tree_items[n].depth = 2;
            a->tree_items[n].icon16 = du_icon_argb(du_icon_name(class_icon(cls)), 16); a->tree_device[n] = (int)k;
        }
        /* Round 27: a bus driver's children with a driver installed are network adapters.
         * Round 32: the devnodes a bus package drives are System devices. */
        if (cls == CIUKI_DEVICE_NETWORK) child_rows(a, it, 1);
        if (cls == CIUKI_DEVICE_SYSTEM) child_rows(a, it, 2);
        /* Round 31: the virtual adapters of intermediate drivers, as Windows lists them there. */
        if (cls == CIUKI_DEVICE_NETWORK) for (unsigned v = 0; v < a->virtual_count; v++) {
            it->children = 1;
            if (!it->expanded || a->tree_count >= CP_TREE_MAX) continue;
            unsigned n = a->tree_count++;
            char name[384], suffix[48];
            ciuki_ansi_label_utf8(a->virtual_adapters[v].name, sizeof(a->virtual_adapters[v].name), name, sizeof(name));
            snprintf(a->virtual_names[v], sizeof(a->virtual_names[v]), "%.140s%s", name, virtual_suffix(&a->virtual_adapters[v], suffix, sizeof(suffix)));
            a->tree_items[n].text[0] = a->virtual_names[v]; a->tree_items[n].depth = 2;
            a->tree_items[n].icon16 = du_icon_argb(du_icon_name(class_icon(CIUKI_DEVICE_NETWORK)), 16);
            a->tree_device[n] = CP_TREE_VIRTUAL - (int)v;
        }
    }
    /* Round 27: children without a driver, under "Other devices" (shown only when there are any). */
    if (!a->dm_by_connection && !(a->collapsed & 1) && child_rows(a, NULL, 0)) {
        unsigned row = a->tree_count++;
        struct du_item *it = &a->tree_items[row];
        it->text[0] = _("Other devices"); it->depth = 1; it->children = 1;
        it->expanded = !(a->collapsed & (2u << CIUKI_DEVICE_CLASSES));
        it->icon16 = du_icon_argb(du_icon_name("settings:system"), 16);
        a->tree_device[row] = -(int)CIUKI_DEVICE_CLASSES - 2;
        child_rows(a, it, 0);
    }
    if (w) {
        w->items = a->tree_items; w->count = a->tree_count; w->active = 0;
        for (unsigned k = 0; k < a->tree_count; k++) if (a->tree_device[k] == old) { w->active = k; break; }
        du_list_ensure(w, w->active);
    }
    struct du_widget *properties_button = du_get(a->ui, C_PROPERTIES);
    if (properties_button) properties_button->disabled = !a->devices_ok || !w || w->active >= a->tree_count || a->tree_device[w->active] < 0;
    cp_pack_buttons(a);
    dm_buttons(a);
    a->ui->dirty = 1;
}
int cp_boot_serial(const char *src, size_t n, int serial, char *out, size_t cap)
{
    if (!src || !out || n >= CP_BOOT_MAX || cap < 1) return -1;
    for (size_t k = 0; k < n; k++) if (!src[k] || (unsigned char)src[k] > 126 ||
        ((unsigned char)src[k] < 32 && src[k] != '\n' && src[k] != '\r' && src[k] != '\t')) return -1;
    size_t at = 0; int found = 0;
    for (size_t k = 0; k < n;) {
        size_t end = k;
        if (src[k] == ' ' || src[k] == '\r' || src[k] == '\n' || src[k] == '\t') end++;
        else while (end < n && src[end] != ' ' && src[end] != '\r' && src[end] != '\n' && src[end] != '\t') end++;
        if (end - k >= 7 && !memcmp(src + k, "serial=", 7)) {
            if (at + 8 >= cap) return -1;
            memcpy(out + at, "serial=", 7); out[at + 7] = serial ? '1' : '0'; at += 8; found = 1;
        } else {
            if (at + end - k >= cap) return -1;
            memcpy(out + at, src + k, end - k); at += end - k;
        }
        k = end;
    }
    if (!found) {
        if (at && out[at - 1] != ' ' && out[at - 1] != '\n' && out[at - 1] != '\r' && out[at - 1] != '\t') {
            if (at + 1 >= cap) return -1;
            out[at++] = ' ';
        }
        if (at + 8 >= cap) return -1;
        memcpy(out + at, "serial=", 7); out[at + 7] = serial ? '1' : '0'; at += 8;
    }
    if (at >= CP_BOOT_MAX) return -1;
    out[at] = 0; return 0;
}
static void refresh(struct cp_app *a)
{
    a->devices.version = CIUKI_DEVICES_VERSION; a->devices.size = sizeof(a->devices);
    a->devices_ok = a->host.devices && !a->host.devices(a->host.ctx, &a->devices) && cp_snapshot_valid(&a->devices);
    /* fx-ndis round 27: the children of every function a bus driver serves
     * (System-class PCI functions: the kernel lists a bus package's function
     * there). */
    a->bus_children_count = 0; a->selected_child = 0;
    if (a->devices_ok && a->host.device_children && (a->bus_children || (a->bus_children = calloc(CP_BUS_HOSTS, sizeof(*a->bus_children)))))
        for (unsigned k = 0; k < a->devices.count && a->bus_children_count < CP_BUS_HOSTS; k++) {
            const struct ciuki_device_record *d = &a->devices.devices[k];
            if (d->bus_type != CIUKI_BUS_PCI || d->class_id != CIUKI_DEVICE_SYSTEM) continue;
            struct ciuki_device_children *q = &a->bus_children[a->bus_children_count];
            memset(q, 0, sizeof(*q)); q->version = CIUKI_DEVICE_CHILDREN_VERSION; q->size = sizeof(*q);
            q->bus = d->bus; q->slot = d->slot; q->function = d->function;
            if (!a->host.device_children(a->host.ctx, q) && (q->flags & CIUKI_DEVICE_CHILDREN_BUS) &&
                q->count <= CIUKI_DEVICE_CHILDREN_MAX && !bus_child_pages(a, a->bus_children_count, q))
                a->bus_children_count++;
        }
    /* fx-ndis round 31: the virtual adapters of installed protocol packages. */
    int virtuals = a->host.pack_virtual_adapters ? a->host.pack_virtual_adapters(a->host.ctx, a->virtual_adapters, CP_VIRTUAL_ROWS) : 0;
    a->virtual_count = virtuals > 0 ? (unsigned)virtuals : 0;
    a->snapshot_time = a->host.monotonic ? a->host.monotonic(a->host.ctx) : a->ui->now;
    snprintf(a->status, sizeof(a->status), "%s", !a->devices_ok ? _("Device information is unavailable.") :
             a->devices.flags & CIUKI_DEVICES_TRUNCATED ? _("Inventory limit reached; some devices are omitted.") : _("Read-only device inventory."));
}
static const char *resource_name(unsigned type)
{
    const char *const names[] = {"I/O", "IRQ", "DMA", _("Memory")};
    return type < 4 ? names[type] : _("Unknown");
}
static void firmware_show(struct cp_app *a, uint32_t index)
{
    struct ciuki_firmware_page *p = &a->firmware;
    uint32_t gen = p->generation;
    memset(p, 0, sizeof(*p)); p->version = CIUKI_FIRMWARE_VERSION; p->size = sizeof(*p);
    p->cursor = index / CIUKI_FIRMWARE_PAGE_RECORDS * CIUKI_FIRMWARE_PAGE_RECORDS; p->generation = gen;
    char body[DU_DIALOG_TEXT];
    int valid = a->host.firmware && !a->host.firmware(a->host.ctx, p) &&
                p->version == CIUKI_FIRMWARE_VERSION && p->size == sizeof(*p) && p->count <= 4 &&
                p->total <= CIUKI_DEVICES_MAX && p->cursor <= index && index - p->cursor < p->count;
    const struct ciuki_firmware_record *r = valid ? &p->records[index - p->cursor] : NULL;
    if (r && (r->cid_count > 4 || r->resource_count > 8 || !memchr(r->path, 0, sizeof(r->path)) ||
              !memchr(r->hid, 0, sizeof(r->hid)) || !memchr(r->reason, 0, sizeof(r->reason)))) valid = 0;
    if (r) for (unsigned i = 0; valid && i < r->cid_count; i++)
        if (!memchr(r->cid[i], 0, sizeof(r->cid[i]))) valid = 0;
    if (!valid) {
        snprintf(body, sizeof(body), "%s", !a->host.firmware ? _("Firmware inventory is unavailable.") :
                 p->flags & CIUKI_FIRMWARE_PENDING ? _("Firmware inventory is still being collected. Reopen to refresh.") :
                 !p->total ? _("No firmware devices recorded. Firmware data may be absent or invalid.") :
                 _("Firmware inventory changed or is invalid. Close and reopen to refresh."));
    } else {
        a->firmware_index = index;
        size_t at = (size_t)snprintf(body, sizeof(body), _("%u of %u  %s\n%s\nID %u  Parent %u  HID %s\n%s\n%s\n"),
            index + 1, p->total, r->origin == CIUKI_FIRMWARE_ACPI ? "ACPI" : _("PnP BIOS"), r->path, r->id, r->parent,
            r->hid[0] ? r->hid : "unknown", r->state == CIUKI_FIRMWARE_ROUTING_UNQUALIFIED ? _("Interrupt routing unqualified") :
            r->state == CIUKI_FIRMWARE_UNSUPPORTED ? _("Unsupported or incomplete") : _("Discovered"), r->reason);
        for (unsigned i = 0; i < r->cid_count && at + 64 < sizeof(body); i++)
            at += (size_t)snprintf(body + at, sizeof(body) - at, _("CID %s\n"), r->cid[i]);
        const char *const caps[] = {"button", "lid", "AC", "battery", "thermal", "power", "wake", "EC"};
        at += (size_t)snprintf(body + at, sizeof(body) - at, _("Described capabilities:"));
        for (unsigned i = 0; i < 8 && at + 16 < sizeof(body); i++) if (r->capabilities & (1u << i))
            at += (size_t)snprintf(body + at, sizeof(body) - at, " %s", caps[i]);
        if (at + 96 < sizeof(body)) at += (size_t)snprintf(body + at, sizeof(body) - at, _("\nCurrent power values unknown; no takeover.\n"));
        for (unsigned i = 0; i < r->resource_count && at + 80 < sizeof(body); i++) {
            const struct ciuki_firmware_resource *res = &r->resources[i];
            at += (size_t)snprintf(body + at, sizeof(body) - at, _("%s %llX..%llX (end exclusive)\n"), resource_name(res->type),
                (unsigned long long)res->start, (unsigned long long)res->end);
        }
        if (at + 64 < sizeof(body) && (p->flags || r->flags))
            snprintf(body + at, sizeof(body) - at, _("Inventory incomplete or truncated; unlisted facts are unknown."));
    }
    const char *const buttons[] = {_("Previous"), _("Next"), _("Close")};
    du_message(a->ui, D_FIRMWARE, _("Firmware devices"), body, DU_DLG_ICON_INFO, buttons, 3, 2, 2);
}
static const char *lease_state(unsigned state)
{
    const char *const names[] = {_("Firmware"), _("Claimed"), _("Active"), _("Quiescing"), _("Released"), _("Quarantined"), _("Discovered")};
    return state < 7 ? names[state] : _("Unknown");
}
static void range(char *text, size_t cap, unsigned type, uint64_t start, uint64_t end, unsigned flags)
{
    if (type == CIUKI_RESOURCE_IRQ || type == CIUKI_RESOURCE_DMA) snprintf(text, cap, "%llu", (unsigned long long)start);
    else if (flags & CIUKI_RESOURCE_UNKNOWN_SIZE) snprintf(text, cap, _("0x%llX (size unknown)"), (unsigned long long)start);
    else snprintf(text, cap, _("0x%llX - 0x%llX"), (unsigned long long)start, (unsigned long long)(end - 1));
}
/* fx-ndis round 27: a bus driver's child, as Windows' General page shows a
 * devnode (its description, location, driver, problem code) with the IDs
 * the bus driver reported (Details). */
/* fx-ndis round 31 (lead decision 3): a virtual adapter's General page, as
 * Windows 98 shows a virtual network adapter (device type, manufacturer by
 * its intermediate driver, location "Virtual", status). */
static void virtual_properties(struct cp_app *a, unsigned index)
{
    if (index >= a->virtual_count) return;
    const struct cp_virtual_adapter *v = &a->virtual_adapters[index];
    /* The driver waits for a restart (CM_PROB_NEED_RESTART, code 14).
     * Round 34: original wording with the Windows Device Manager terms. */
    if (v->restart && a->host.restart) {
        char name[384], title[220];
        ciuki_ansi_label_utf8(v->name, sizeof(v->name), name, sizeof(name));
        snprintf(title, sizeof(title), _("%.180s Properties"), name);
        const char *const buttons[] = {_("Restart Computer"), _("Close")};
        du_message(a->ui, CP_PACK_NEED_RESTART, title,
                   _("Device Manager needs a restart to finish changing this driver (Code 14).\n\nChoose Restart Computer to restart now."),
                   DU_DLG_ICON_WARNING, buttons, 2, 1, 1);
        return;
    }
    char name[384], protocol[384], title[220], body[DU_DIALOG_TEXT];
    ciuki_ansi_label_utf8(v->name, sizeof(v->name), name, sizeof(name));
    ciuki_ansi_label_utf8(v->protocol, sizeof(v->protocol), protocol, sizeof(protocol));
    snprintf(title, sizeof(title), _("%.180s Properties"), name);
    snprintf(body, sizeof(body), _("Device type: Network adapters\nIntermediate driver: %.160s\nComponent ID: %s\nLocation: Virtual\nInstance: %s\n\n%s"),
             protocol, v->component, v->guid,
             v->bound ? _("This device is working properly. It starts with the network adapter its driver binds to.") :
                        _("No network adapter lists this virtual adapter in its bindings; it does not start."));
    hw_message(a, title, body, DU_DLG_ICON_INFO);
}
static void child_properties(struct cp_app *a, unsigned code)
{
    const struct ciuki_device_children *parent = NULL;
    const struct ciuki_bus_child *c = cp_bus_child(a, code, &parent);
    if (!c) return;
    char body[DU_DIALOG_TEXT], title[220]; size_t at = 0;
    const char *name = c->driver_name[0] ? c->driver_name : c->description[0] ? c->description : c->device_id;
    snprintf(title, sizeof(title), _("%.180s Properties"), name);
    /* fx-ndis round 32: a devnode a bus package drives is a System device;
     * its parent is the devnode that reported it (the hardware tree). */
    const int kind = child_kind(c);
    const struct ciuki_bus_child *above = NULL;
    {
        const unsigned h = code % CP_BUS_HOSTS, k = code / CP_BUS_HOSTS;
        const uint32_t up = a->bus_child_parent[h] ? a->bus_child_parent[h][k] : CIUKI_BUS_CHILD_ROOT;
        for (unsigned j = 0; up != CIUKI_BUS_CHILD_ROOT && j < a->bus_child_count[h]; j++)
            if (a->bus_child[h][j].index == up) above = &a->bus_child[h][j];
    }
    at = (size_t)snprintf(body, sizeof(body), _("General\n\n%s\nClass: %s\nLocation: %s\nDriver: %s\n"), name,
                          kind == 1 ? cp_device_class(CIUKI_DEVICE_NETWORK) : kind == 2 ? cp_device_class(CIUKI_DEVICE_SYSTEM) : _("Other devices"),
                          c->location[0] ? c->location : parent->bus_name, c->service[0] ? c->service : _("None bound"));
    if (at >= sizeof(body)) at = sizeof(body) - 1;
    if (!c->problem) at += (size_t)snprintf(body + at, sizeof(body) - at, _("This device is working properly.\n"));
    else if (c->problem == 28) at += (size_t)snprintf(body + at, sizeof(body) - at, _("The drivers for this device are not installed. (Code 28)\n"));
    else at += (size_t)snprintf(body + at, sizeof(body) - at, _("This device has a problem. (Code %u: %s)\n"), c->problem, c->reason);
    if (at >= sizeof(body)) at = sizeof(body) - 1;
    at += (size_t)snprintf(body + at, sizeof(body) - at, _("Device ID: %s\nInstance ID: %s\nHardware IDs:"), c->device_id, c->instance_id);
    for (const char *id = c->hardware_ids; *id && at + 4 < sizeof(body); id += strlen(id) + 1)
        at += (size_t)snprintf(body + at, sizeof(body) - at, " %s", id);
    if (at >= sizeof(body)) at = sizeof(body) - 1;
    if (c->compatible_ids[0]) at += (size_t)snprintf(body + at, sizeof(body) - at, _("\nCompatible IDs:"));
    for (const char *id = c->compatible_ids; *id && at + 4 < sizeof(body); id += strlen(id) + 1)
        at += (size_t)snprintf(body + at, sizeof(body) - at, " %s", id);
    if (at >= sizeof(body)) at = sizeof(body) - 1;
    if (above) snprintf(body + at, sizeof(body) - at, _("\nParent: %s (%s)"),
                        above->driver_name[0] ? above->driver_name : above->description[0] ? above->description : above->device_id, above->instance_id);
    else snprintf(body + at, sizeof(body) - at, _("\nParent: %s (PCI %02X:%02X.%u)"), parent->bus_name, parent->bus, parent->slot, parent->function);
    hw_message(a, title, body, DU_DLG_ICON_INFO);
}
static void properties(struct cp_app *a, int resources)
{
    if (!a->devices_ok || a->properties_device < 0 || (unsigned)a->properties_device >= a->devices.count) return;
    const struct ciuki_device_record *d = &a->devices.devices[a->properties_device];
    const bool ndis_pccard=d->bus_type==CIUKI_BUS_PCMCIA && d->bus==NDP_DEVICE_NONPCI && d->slot==CIUKI_ISA_ORIGIN_PCCARD;
    char body[DU_DIALOG_TEXT], title[128]; size_t at = 0;
    a->properties_restart=0;
    char resolved_title[65];
    hw_ready(a);
    enum dc_status ds = dc_status_of(hw_devices(a), d->id);
    snprintf(title, sizeof(title), _("%s Properties"), product(a, d, resolved_title, sizeof(resolved_title)));
    if (!resources) {
        char resolved[65]; const char *name = product(a, d, resolved, sizeof(resolved));
        at = (size_t)snprintf(body, sizeof(body), _("General\n\n%s\nClass: %s\nDriver: %s\nStatus: %s\n"),
            name, cp_device_class(d->class_id), d->driver_display_name[0] ? d->driver_display_name :
                d->driver[0] ? d->driver : _("None bound"), cp_device_state(d->state));
        const char *reason = d->reason;
        while (*reason) {
            size_t n = strlen(reason), cut = n > 52 ? 52 : n;
            if (cut < n) { while (cut > 1 && reason[cut] != ' ') cut--; if (cut == 1) cut = 52; }
            at += (size_t)snprintf(body + at, sizeof(body) - at, "%.*s\n", (int)cut, reason);
            reason += cut; while (*reason == ' ') reason++;
        }
        if (d->bus_type == CIUKI_BUS_PCI) at += (size_t)snprintf(body + at, sizeof(body) - at,
            _("PCI %02X:%02X.%u   ID %04X:%04X\nSubsystem %04X:%04X   Revision %02X\nClass %02X:%02X:%02X\n"),
            d->bus, d->slot, d->function, d->vendor, d->device, d->sub_vendor, d->sub_device, d->revision, d->pci_class, d->subclass, d->prog_if);
        else at += (size_t)snprintf(body + at, sizeof(body) - at, _("Bus: %s   Channel/unit: %u/%u\n"),
            d->bus_type == CIUKI_BUS_LOADER ? _("Loader") : d->bus_type == CIUKI_BUS_USB ? "USB" :
            d->bus_type == CIUKI_BUS_PCMCIA ? _("PC Card") : _("Legacy"),
            ndis_pccard?d->function>>8:d->slot, ndis_pccard?d->function&255u:d->function);
        at += (size_t)snprintf(body + at, sizeof(body) - at, _("Activation sequence: %u   Generation: %u\n"), d->activation_seq, d->generation);
        if (at >= sizeof(body)) at = sizeof(body) - 1;
        if (ds == DC_DISABLED) at += (size_t)snprintf(body + at, sizeof(body) - at, _("This device is disabled.\n"));
        else if (ds == DC_REMOVED) at += (size_t)snprintf(body + at, sizeof(body) - at, _("(removed, detected again after a restart)\n"));
        if (at >= sizeof(body)) at = sizeof(body) - 1;
        if (dc_driver_override(hw_devices(a), d->id)) at += (size_t)snprintf(body + at, sizeof(body) - at, _("Driver update pending: %s (loaded after a restart)\n"), dc_driver_override(hw_devices(a), d->id));
        if (at >= sizeof(body)) at = sizeof(body) - 1;
        snprintf(body + at, sizeof(body) - at, _("Hardware profile: %s"), a->hp.p[a->hp.active].name);
    } else {
        if(d->bus==NDP_DEVICE_NONPCI && !ndis_pccard && a->host.isa_resources && isa_resources_open(a,d)) return;
        char resolved[65]; const char *name = product(a, d, resolved, sizeof(resolved));
        at = (size_t)snprintf(body, sizeof(body), _("Resources\n\n%s\n"), name);
        for (unsigned k = 0; k < dc_resource_count(hw_devices(a), d) && at + 80 < sizeof(body); k++) {
            const struct ciuki_device_resource *r = &d->resources[k]; char value[64];
            range(value, sizeof(value), r->type, r->start, r->end, r->flags);
            at += (size_t)snprintf(body + at, sizeof(body) - at, "%s: %s\n", resource_name(r->type), value);
        }
        snprintf(body + at, sizeof(body) - at, "%s", ds != DC_ACTIVE ? _("No resources are held while the device is disabled or removed.") :
                 d->flags & CIUKI_DEVICES_TRUNCATED ? _("More resources in the lease list.") :
                 d->resource_count ? _("Assigned resources are read-only.") : _("No resource assignment recorded."));
    }
    if (!strcmp(d->driver,"gameport") || (d->bus_type==CIUKI_BUS_USB && !strcmp(d->name,"USB HID game controller"))) {
        cp_open(a,CP_JOYSTICK); return;
    }
    if(!resources && d->bus==NDP_DEVICE_NONPCI && !ndis_pccard && isa_resources_pending(a,d)) {
        a->properties_restart=1;size_t used=strlen(body);
        snprintf(body+used,sizeof(body)-used,"\n\n%s",_("Device Manager needs a restart to finish changing this driver (Code 14)."));
    }
    const char *const buttons[] = {_("General"), _("Resources"), _("Close")};
    const char *const pending[] = {_("General"), _("Resources"), _("Restart Computer"), _("Close")};
    du_message(a->ui,D_PROPERTIES,title,body,DU_DLG_ICON_INFO,a->properties_restart?pending:buttons,
               a->properties_restart?4:3,resources?1:0,a->properties_restart?3:2);
    if(a->properties_restart) a->ui->dialog.items[2].disabled=!a->host.restart;
    du_dialog_icon(a->ui, du_icon_argb(du_icon_name(class_icon(d->class_id)), 32));
}
static void details(struct cp_app *a)
{
    if (!a->devices_ok) return;
    char body[512], assignment[64]; const char *title;
    if (a->detail_list == C_LEASES) {
        if (a->detail_index >= a->devices.lease_count) return;
        const struct ciuki_device_lease *l = &a->devices.leases[a->detail_index];
        range(assignment, sizeof(assignment), l->type, l->start, l->end, 0);
        title = _("Resource Lease");
        snprintf(body, sizeof(body), _("Owner: %s\nType: %s\nAssignment: %s\nState: %s\nGeneration: %u"),
                 l->owner, resource_name(l->type), assignment, lease_state(l->state), l->generation);
    } else {
        if (a->detail_index >= a->devices.driver_count) return;
        const struct ciuki_driver_record *d = &a->devices.drivers[a->detail_index];
        title = _("Driver Details");
        snprintf(body, sizeof(body), _("Built-in driver: %s\nKernel build: %s\nDevices bound: %u\nState: %s\n\nBoot policy:\n%s"),
                 d->name, d->build, d->bound_devices, cp_device_state(d->state), d->policy);
    }
    du_message(a->ui, D_INFO, title, body, DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}
static void system_pages(struct cp_app *a)
{
    struct du_widget *w; struct du_ui *u = a->ui; char line[512];
    if (a->page == CP_SYSTEM || a->page == CP_DEVICES || a->page == CP_DRIVERS) {
        const char *const tabs[] = {_("General"), _("Hardware check"), _("Logs"), _("Drivers"), _("Performance"), _("Hardware Profiles"), _("Startup")};
        for (int k=0;k<7;k++) a->system_tabs[k].text[0]=tabs[k];
        w=du_get(u,C_TABS); w->id=C_SYSTEM_TABS; w->items=a->system_tabs; w->count=7;
        w->active=(unsigned)a->system_tab;
    }
    if (a->page == CP_DEVICES && a->dm_updating) {
        dm_update_build(a);
    } else if (a->page == CP_DEVICES) {
        /* fx-ndis round 32: Windows 98's two views of the hardware tree. */
        w = add(a, DU_RADIO, C_DM_BY_TYPE, 24, 40, 210, 18, _("View devices by &type")); w->total = 1; w->value = !a->dm_by_connection;
        w = add(a, DU_RADIO, C_DM_BY_CONNECTION, 240, 40, 236, 18, _("View devices by &connection")); w->total = 1; w->value = a->dm_by_connection != 0;
        w = add(a, DU_TREE, C_TREE, 24, 62, 452, 186, ""); w->inactive_selection = 1;
        w->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_GROW_Y;
        add(a, DU_BUTTON, C_PROPERTIES, 24, 256, 104, 24, _("Properties..."))->anchors = DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, H_DM_DISABLE, 136, 256, 104, 24, _("Disable"))->anchors = DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, H_DM_ENABLE, 248, 256, 104, 24, _("Enable"))->anchors = DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, H_DM_REMOVE, 360, 256, 116, 24, _("Remove"))->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, C_FIRMWARE, 24, 288, 104, 24, _("Firmware..."))->anchors = DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, H_DM_UPDATE, 136, 288, 140, 24, _("Update Driver..."))->anchors = DU_ANCHOR_BOTTOM;
        w = add(a, DU_BUTTON, H_DM_PRINT, 282, 288, 76, 24, _("Print..."));
        w->disabled = !a->devices_ok || !a->host.print_text; w->anchors = DU_ANCHOR_BOTTOM;   /* fx-areafix2: below the grown tree */
        cp_tree_build(a);
        add(a, DU_BUTTON, C_REFRESH, 366, 288, 110, 24, _("Refresh"))->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, CP_PACK_INSTALL, 24, 320, 196, 24, _("Install driver from pack..."))->anchors = DU_ANCHOR_BOTTOM;   /* review rv-hostred2: third row ends at the tree edge (476) */
        add(a, DU_BUTTON, CP_PACK_REMOVE, 226, 320, 136, 24, _("Remove package..."))->anchors = DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, CP_PACK_DETAILS, 368, 320, 108, 24, _("Driver files..."))->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
        cp_pack_buttons(a);
        dm_buttons(a);
    } else if (a->page == CP_DRIVERS) {
        unsigned n = a->devices_ok ? a->devices.driver_count : 0;
        for (unsigned k = 0; k < n; k++) {
            const struct ciuki_driver_record *d = &a->devices.drivers[k];
            snprintf(a->driver_bound[k], sizeof(a->driver_bound[k]), "%u", d->bound_devices);
            a->driver_items[k] = (struct du_item){.text = {d->name, d->build, a->driver_bound[k], cp_device_state(d->state), d->policy}};
        }
        add(a, DU_LABEL, C_SYS0, 24, 40, 452, 14, _("Built-in drivers (kernel build; bindings and boot policy)"));
        w = add(a, DU_LISTVIEW, C_DRIVERS, 24, 58, 452, 128, ""); w->items = a->driver_items; w->count = n; w->view = DU_DETAILS;
        w->inactive_selection = 1; w->column_count = 4; w->anchors = DU_ANCHOR_GROW_X;
        w->columns[0] = (struct du_column){_("Driver"), 115, 0}; w->columns[1] = (struct du_column){_("Build"), 110, 0};
        w->columns[2] = (struct du_column){_("Bound"), du_text_width(_("Bound"))+18, 1}; w->columns[3] = (struct du_column){_("State"), 110, 0};

        add(a, DU_LABEL, C_SYS1, 24, 196, 452, 14, _("Loader, firmware and native resource leases"));
        n = a->devices_ok ? a->devices.lease_count : 0;
        for (unsigned k = 0; k < n; k++) {
            const struct ciuki_device_lease *l = &a->devices.leases[k];
            range(a->lease_range[k], sizeof(a->lease_range[k]), l->type, l->start, l->end, 0);
            snprintf(a->lease_gen[k], sizeof(a->lease_gen[k]), "%u", l->generation);
            a->lease_items[k] = (struct du_item){.text = {l->owner, resource_name(l->type), a->lease_range[k], lease_state(l->state), a->lease_gen[k]}};
        }
        w = add(a, DU_LISTVIEW, C_LEASES, 24, 214, 452, 100, ""); w->items = a->lease_items; w->count = n; w->view = DU_DETAILS;
        w->inactive_selection = 1; w->column_count = 4; w->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_GROW_Y;
        w->columns[0] = (struct du_column){_("Owner"), 106, 0}; w->columns[1] = (struct du_column){_("Type"), 48, 0};
        w->columns[2] = (struct du_column){_("Assignment"), 182, 0}; w->columns[3] = (struct du_column){_("State"), 95, 0};
        add(a, DU_BUTTON, C_DETAILS, 24, 320, 110, 24, _("Details..."))->anchors = DU_ANCHOR_BOTTOM;
        add(a, DU_BUTTON, C_REFRESH, 366, 320, 110, 24, _("Refresh"))->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
    } else if (a->page == CP_SYSTEM && a->system_tab == 4) {
        perf_build(a);
    } else if (a->page == CP_SYSTEM && a->system_tab == 5) {
        hp_build(a);
    } else if (a->page == CP_SYSTEM) {
        if (a->system_tab == 6) {
            text(a,C_STATUS,"");
            if (!a->startup) a->startup=calloc(DESK_STARTUP_MAX,sizeof(*a->startup));
            a->startup_count=a->startup && a->host.startup_list ? a->host.startup_list(a->host.ctx,a->startup,DESK_STARTUP_MAX) : -ENOSYS;
            if (a->startup_count>(int)DESK_STARTUP_MAX) a->startup_count=-EOVERFLOW;
            a->startup_selected=0;
            for (int k=0;k<a->startup_count;k++) {
                struct desk_startup_entry *item=&a->startup[k];
                /* Source IDs come from the shared snapshot model. */
                const char *const sources[]={"HKLM RunServicesOnce","HKLM RunServices","HKLM RunOnce","HKCU RunOnce","HKLM Run","HKCU Run",_("StartUp folder")};
                a->startup_items[k]=(struct du_item){.text={item->name,item->source<7 ? sources[item->source] : _("Unknown"),item->enabled ? (item->error ? _("Invalid") : _("Enabled")) : _("Disabled")},.selected=k==0};
            }
            add(a,DU_LABEL,C_SYS0,24,44,500,28,_("Programs run when the desktop starts. Hold Shift to skip once."));
            w=add(a,DU_LISTVIEW,CP_STARTUP_LIST,24,78,CP_WIDTH-48,220,"");
            w->items=a->startup_items; w->count=a->startup_count>0 ? (unsigned)a->startup_count : 0;
            w->view=DU_DETAILS; w->inactive_selection=1; w->column_count=3;
            w->columns[0]=(struct du_column){_("Item"),210,0}; w->columns[1]=(struct du_column){_("Location"),180,0}; w->columns[2]=(struct du_column){_("State"),90,0};
            {   /* fx-l10nfit: the Location column shows its longest source ("Cartella Esecuzione automatica"); Item gives the room. */
                int need=du_list_text_width(w,1)+14;
                if(need>230) need=230;
                if(need>w->columns[1].width) { w->columns[0].width-=need-w->columns[1].width; w->columns[1].width=need; }
            }
            w->anchors=DU_ANCHOR_GROW_X|DU_ANCHOR_GROW_Y;
            w=add(a,DU_CHECKBOX,CP_STARTUP_ENABLED,24,306,300,24,_("Enable selected startup item"));
            w->value=a->startup_count>0 ? a->startup[0].enabled : 0;
            w->disabled=a->startup_count<=0 || !a->host.startup_enable; w->anchors=DU_ANCHOR_BOTTOM;
            add(a,DU_BUTTON,CP_STARTUP_REFRESH,390,306,140,24,_("Refresh"))->anchors=DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM;
            add(a,DU_LABEL,CP_STARTUP_NOTE,24,338,CP_WIDTH-48,18,a->startup_count<0 ? _("Startup list unavailable. Check registry and shortcuts.") : a->startup_count ? _("Changes take effect at the next desktop start.") : _("No startup programs."))->anchors=DU_ANCHOR_BOTTOM;
        } else if (a->system_tab == 0) {
            snprintf(line, sizeof(line), _("Version %s"), a->host.version[0] ? a->host.version : "unknown"); add(a, DU_LABEL, C_SYS0, 140, 74, 336, 14, line);
            snprintf(line, sizeof(line), _("Build %s"), a->host.build[0] ? a->host.build : "unknown"); add(a, DU_LABEL, C_SYS1, 140, 92, 336, 14, line);
            if (a->host.registered_owner[0]) {   /* fx-bc-ux1: Windows 98's "Registered to:" */
                add(a, DU_LABEL, C_REGISTERED, 140, 112, 336, 14, _("Registered to:"));
                add(a, DU_LABEL, C_REGISTERED + 1, 156, 128, 320, 14, a->host.registered_owner);
                if (a->host.registered_organization[0]) add(a, DU_LABEL, C_REGISTERED + 2, 156, 144, 320, 14, a->host.registered_organization);
            }
            /* fx-resize: the lines beside the portrait and the "CiukiOS" title, which paint() draws at fixed
             * coordinates, keep their place next to them in a grown window and take the new width. */
            static const int beside[] = {C_SYS0, C_SYS1, C_REGISTERED, C_REGISTERED + 1, C_REGISTERED + 2};
            for (unsigned k = 0; k < sizeof(beside) / sizeof(beside[0]); k++) du_span(du_get(u, beside[k]), 0, DU_SPAN_FULL, 0, 0);
            add(a, DU_LABEL, C_SYS4, 24, 160, 452, 14, "Classic computing, one woof at a time."); /* l10n-ignore: the project tagline stays English */
            snprintf(line, sizeof(line), _("CPU: %s"), a->devices_ok ? a->devices.cpu_brand[0] ? a->devices.cpu_brand : a->devices.cpu_vendor : a->host.machine);
            add(a, DU_LABEL, C_CPU, 24, 190, 452, 14, line);
            snprintf(line, sizeof(line), _("Family %u, model %u, stepping %u"), a->devices.cpu_family, a->devices.cpu_model, a->devices.cpu_stepping);
            add(a, DU_LABEL, C_SYS2, 24, 210, 452, 14, a->devices_ok ? line : _("CPU details unavailable."));
            snprintf(line, sizeof(line), _("RAM %llu MB, %llu MB available, %u processes"), (unsigned long long)(desk_ram_figure_kb(a->host.mem_total_k) / 1024),
                     (unsigned long long)((a->host.mem_free_k + 512) / 1024), a->host.processes);
            add(a, DU_LABEL, C_SYS3, 24, 240, 452, 14, line);
            add(a, DU_LABEL, C_UPTIME, 24, 266, 452, 14, _("Uptime unavailable."));
            add(a, DU_LABEL, CP_SUMMARY, 24, 296, CP_WIDTH - 48, 14, "");
            add(a, DU_BUTTON, CP_DISK_MANAGEMENT, 24, 322, 180, 26, _("Disk Management..."))->disabled=!a->host.disk_management;
        } else {
            snprintf(line, sizeof(line), _("Current boot flags: 0x%08X"), a->devices.boot_flags); add(a, DU_LABEL, C_FLAGS, 24, 80, 280, 14, a->devices_ok ? line : _("Boot flags unavailable."));
            snprintf(line, sizeof(line), _("Input policy: %s"), a->devices.input_policy ? "firmware-first" : "native"); add(a, DU_LABEL, C_SYS0, 320, 80, 212, 14, a->devices_ok ? line : _("Input policy unavailable."));
            add(a, DU_LABEL, C_SYS1, 24, 104, 128, 14, _("Boot options:"));
            add(a, DU_LABEL, C_BOOT_OPTIONS, 152, 104, 380, 14, a->devices_ok ? a->devices.boot_options : _("Unavailable"));
            a->boot_length = 0;
            a->boot_ok = a->host.boot_load && !a->host.boot_load(a->host.ctx, a->boot_text, sizeof(a->boot_text), &a->boot_length);
            char check[CP_BOOT_MAX];
            if (a->boot_ok && cp_boot_serial(a->boot_text, a->boot_length, 1, check, sizeof(check))) a->boot_ok = 0;
            a->serial_next = a->devices_ok && !!(a->devices.boot_flags & 2u);
            if (a->boot_ok) {
                /* The persisted next-boot choice may differ from the current boot. */
                a->boot_text[a->boot_length] = 0;
                /* Loader default is on; any exact serial=0 token latches it
                 * off. serial=1 cannot clear an earlier off token. */
                a->serial_next = 1;
                for (size_t k = 0; k + 8 <= a->boot_length; k++) if ((!k || a->boot_text[k - 1] == ' ' || a->boot_text[k - 1] == '\n' || a->boot_text[k - 1] == '\r' || a->boot_text[k - 1] == '\t') &&
                    !memcmp(a->boot_text + k, "serial=", 7) && (k + 8 == a->boot_length || a->boot_text[k + 8] == ' ' || a->boot_text[k + 8] == '\n' || a->boot_text[k + 8] == '\r' || a->boot_text[k + 8] == '\t')) if (a->boot_text[k + 7] == '0') a->serial_next = 0;
            }
            w = add(a, DU_CHECKBOX, C_SERIAL, 24, 44, 300, 24, _("Serial log at next boot")); w->value = a->serial_next; w->disabled = !a->boot_ok;
            w = add(a, DU_BUTTON, C_BOOT_APPLY, 352, 44, 180, 24, _("Apply to BOOT.CFG")); w->disabled = !a->boot_ok || !a->host.boot_save;
            add(a,DU_LABEL,C_SYS2,24,126,508,14,a->boot_ok ? _("Serial logging changes take effect after restarting CiukiOS.") : _("BOOT.CFG is unavailable; the log view remains read-only."));
            log_refresh(a);
            add(a,DU_LABEL,CP_LOG_STATUS,24,154,508,16,a->log_status)->anchors=DU_ANCHOR_GROW_X;
            w=add(a,a->log.text ? DU_TEXTAREA : DU_LABEL,CP_LOG_VIEW,24,176,CP_WIDTH-48,140,"");
            w->data=a->log.text ? &a->log : NULL; w->anchors=DU_ANCHOR_GROW_X|DU_ANCHOR_GROW_Y;
            add(a,DU_BUTTON,CP_LOG_PREV,24,328,88,24,_("Previous"))->anchors=DU_ANCHOR_BOTTOM;
            add(a,DU_BUTTON,CP_OPEN_LOG,120,328,88,24,_("Refresh log"))->anchors=DU_ANCHOR_BOTTOM;
            add(a,DU_BUTTON,CP_LOG_NEXT,216,328,88,24,_("Next"))->anchors=DU_ANCHOR_BOTTOM;
            du_get(u,CP_LOG_PREV)->disabled=!a->log_total || !a->log_offset;
            du_get(u,CP_LOG_NEXT)->disabled=!a->log_total || a->log_offset+a->log.len>=a->log_total;

        }
    } else if (a->page == CP_ADAPTER) {
        add(a, DU_BUTTON, CP_REFRESH, 24, 324, 84, 24, _("Refresh"));
    } else if (a->page == CP_NETWORK) {
        if(a->provider_active)provider_build(a);
        else network_build(a);
    }
}

static const char *power_number(char out[16], uint32_t n)
{ if (n == CIUKI_POWER_UNKNOWN) return _("Unknown"); snprintf(out,16,"%u",n); return out; }
static unsigned power_read(struct cp_app *a)
{
    struct ciuki_power_status p;
    memset(a->power_lines,0,sizeof(a->power_lines));
    if (!a->host.power_status || a->host.power_status(a->host.ctx,&p) || p.version != CIUKI_POWER_VERSION ||
        p.size != sizeof(p) || p.battery_count > CIUKI_POWER_BATTERIES || p.zone_count > CIUKI_POWER_ZONES) {
        snprintf(a->power_lines[0],128,_("Power status: Unknown")); return 20;
    }
    unsigned n=0;
    /* fx-powerdisp: each battery as the tray's flyout shows it (Windows 98's
     * Power Meter details: charge, time and state per battery), then the
     * firmware facts. */
    for (unsigned i=0;i<p.battery_count && n<CIUKI_POWER_BATTERIES;i++) pp_battery_line(&p.batteries[i],i+1,a->power_lines[n++],128);
    snprintf(a->power_lines[n++],128,_("AC: %s     Lid: %s"),p.ac_online==1 ? _("Connected") : p.ac_online==0 ? _("Disconnected") :
             p.ac_online==CIUKI_POWER_AC_BACKUP ? _("Backup power") : _("Unknown"),
             p.lid_open==1 ? _("Open") : p.lid_open==0 ? _("Closed") : _("Unknown"));
    /* One provider, ACPI or APM 1.2, owns these facts; the other is excluded. */
    /* l10n-ignore: firmware interface name (the next line is allowlisted verbatim by test_display_driver_names) */
    const char *via=p.provider==CIUKI_POWER_PROVIDER_ACPI ? " (ACPI)" : p.provider==CIUKI_POWER_PROVIDER_APM ? " (APM 1.2)" : "";
    snprintf(a->power_lines[n++],128,_("Control: %s%s; firmware status: 0x%08x"),
             p.ownership==CIUKI_POWER_OWNED ? "CiukiOS" : p.ownership==CIUKI_POWER_FIRMWARE ? _("Firmware retained") :
             p.ownership==CIUKI_POWER_QUARANTINED ? _("Uncertain; claims retained") : _("Pending"),via,p.error);
    if (!p.battery_count) snprintf(a->power_lines[n++],128,_("Batteries: none reported"));
    for (unsigned i=0;i<p.battery_count;i++) {
        const struct ciuki_power_battery *b=&p.batteries[i]; char x[16],y[16],z[16];
        int percent=b->unit==CIUKI_POWER_UNIT_PERCENT;
        /* fx-18: an empty battery bay (APM 1.2 CH bit 4) has no other facts. */
        if (b->present==0) { snprintf(a->power_lines[n++],128,_("Battery %u: Not installed"),b->id); continue; }
        snprintf(a->power_lines[n++],128,_("Battery %u: %s; capacity %s / %s %s"),b->id,
            b->present==0 ? _("Absent") : b->state==CIUKI_POWER_UNKNOWN ? _("Unknown") : b->state&1 ? _("Discharging") : b->state&2 ? _("Charging") : _("Idle"),
            power_number(x,b->remaining),power_number(y,b->full),b->unit==0 ? "mWh" : b->unit==1 ? "mAh" : percent ? "%" : _("(units unknown)"));
        if (percent) {
            if (b->seconds==CIUKI_POWER_UNKNOWN) snprintf(a->power_lines[n++],128,_("Remaining life: Unknown%s"),b->state!=CIUKI_POWER_UNKNOWN && b->state&4 ? _("; critical") : "");
            else snprintf(a->power_lines[n++],128,_("Remaining life: %u h %02u min%s"),b->seconds/3600,b->seconds/60%60,
                          b->state!=CIUKI_POWER_UNKNOWN && b->state&4 ? _("; critical") : "");
        } else snprintf(a->power_lines[n++],128,_("Design %s; rate %s %s; voltage %s mV"),power_number(x,b->design),power_number(y,b->rate),
            b->unit==0 ? "mW" : b->unit==1 ? "mA" : _("(units unknown)"),power_number(z,b->voltage));
    }
    for (unsigned i=0;i<p.zone_count;i++) {
        const struct ciuki_power_zone *z=&p.zones[i]; char t[16],c[16],v[16];
        snprintf(a->power_lines[n++],128,_("Zone %u: %s; critical %s; passive %s (0.1 K)"),z->id,
            power_number(t,z->temperature),power_number(c,z->critical),power_number(v,z->passive));
    }
    /* Stable widget count lets a failed refresh clear previous values. */
    return 20;
}
/* Add/Remove Programs: the icon of the program's own entry (same Tango names as the Start menu): a bundled game,
 * a /Programs application by its name, a DOS program through the DOS box, any other installed program generic. */
static const char *uninstall_icon(const struct desk_uninstall_entry *r)
{
    static char object[48];
    if (r->kind==DESK_PROGRAM_GAME) return du_icon_name("menu:game");
    if (r->system_component) return "package-x-generic";
    if (!strncmp(r->location,"/Programs/",10)) {
        size_t n=strcspn(r->location+10,"/");
        if (n && n<sizeof(object)-9 && !memchr(r->location+10,'.',n)) {
            memcpy(object,"program:",8); memcpy(object+8,r->location+10,n); object[8+n]=0;
            return du_icon_name(object);
        }
    }
    if (r->kind==DESK_PROGRAM_DOS || r->kind==DESK_PROGRAM_DOSC) return du_icon_name("program:dosbox");
    return du_icon_name("type:executable");
}
/* fx-exeicons: the program's own icon (DisplayIcon, or its Start menu
 * shortcut; programs.c), extracted by libdeskui's icon worker; the kind's
 * icon until then. */
static const uint32_t *uninstall_pixels(const struct desk_uninstall_entry *r, unsigned size)
{
    const uint32_t *own = r->icon[0] ? du_file_icon_flags(r->icon, 0, size, 0) : NULL;
    return own ? own : du_icon_argb(uninstall_icon(r), size);
}
void cp_uninstall_icons(struct cp_app *a)
{
    if (a->page != CP_UNINSTALL) return;
    for (unsigned k = 0; k < a->uninstall_count; k++) {
        a->uninstall_items[k].icon16 = uninstall_pixels(&a->uninstall[k], 16);
        a->uninstall_items[k].icon32 = uninstall_pixels(&a->uninstall[k], 32);
    }
    if (a->ui) a->ui->dirty = 1;
}
/* A single-page applet used to wear a one-tab strip repeating the window title. The strip goes and the body is
 * lifted into its place, but the page keeps its panel (a tab control without tabs, fx-w98ui design language
 * "Control Panel page template"), so single- and multi-page applets share one framed body. */
static void flatten_page(struct cp_app *a)
{
    struct du_ui *u = a->ui;
    struct du_widget *t = du_get(u, C_TABS);
    if (!t || t->hidden || t->kind != DU_TABS || t->count != 1 || t->items != a->tab_items || t->items[0].text[0] != _(page_labels[a->page])) return;
    int shift = DU_TAB_H - 1, top = t->box.y + shift, bottom = t->box.y + t->box.h;
    for (unsigned k = 0; k < u->count; k++) {
        struct du_widget *v = &u->widgets[k];
        /* A control whose top lies on the page is page content even when it reaches below the old strip
         * geometry (the Keyboard test field) or is anchored to the bottom (AutoPlay's note); it moves with
         * the body instead of crossing the panel edge. */
        if (v == t || v->box.y < top || v->box.y >= bottom) continue;
        v->box.y -= shift;
        /* Only a control that filled the page to its bottom takes the freed strip height; one with
         * controls below it (AutoPlay's list above its buttons) keeps its size. */
        if ((v->anchors & DU_ANCHOR_GROW_Y) == DU_ANCHOR_GROW_Y && v->box.y + shift + v->box.h >= bottom - 24) v->box.h += shift;
    }
    t->count = 0;
}
static int build_tab(const struct cp_app *a)
{
    switch (a->page) {
    case CP_DISPLAY: case CP_DESKTOP_THEMES: case CP_VISUAL_EFFECTS: case CP_DESKTOP_WEB: return a->display_tab;
    case CP_SYSTEM: return a->system_tab;
    case CP_TASKBAR: return a->taskbar_tab;
    case CP_REGIONAL: return (int)a->regional_tab;
    case CP_NETWORK: return (int)a->network_tab;
    case CP_PCCARD: return a->pccard_tab;
    case CP_INTERNET: return a->internet_tab;
    case CP_POWER: return a->pw_tab;
    case CP_DATETIME: return a->dt_tab;
    case CP_MULTIMEDIA: return (int)a->sf_active;
    case CP_ACCESS: return a->ac_view == AC_V_WIZARD ? 1000 + a->ac_wiz_page : a->ac_tab * AC_V_COUNT + a->ac_view;
    default: return 0;
    }
}
static void build(struct cp_app *a)
{
    a->building=1;
    du_timer_stop(a->ui,CP_T_SAVER);
    struct du_ui *u = a->ui;
    /* A rebuild on the same page (a list selection, a toggle) keeps the keyboard focus where the click put it. */
    int tab = build_tab(a);
    int keep_focus = a->built_page == a->page && a->built_tab == tab ? du_focused(u) : 0;
    struct du_widget *focused = keep_focus ? du_get(u, keep_focus) : NULL;
    char keep_find[sizeof(u->widgets[0].find)] = {0};
    unsigned keep_find_len = 0;
    uint64_t keep_find_ns = 0;
    enum du_kind keep_kind = focused ? focused->kind : DU_LABEL;
    if (focused && (keep_kind == DU_LISTVIEW || keep_kind == DU_TREE)) {
        memcpy(keep_find, focused->find, sizeof(keep_find));
        keep_find_len = focused->find_len; keep_find_ns = focused->find_ns;
    }
    a->built_page = a->page; a->built_tab = tab;
    /* Replacing controls releases pointer capture, not the physical keys.
     * Ctrl+Tab can rebuild the sheet while Ctrl is still held; clearing it
     * made the next Tab navigate a control instead of the next page. */
    uint8_t held_keys[sizeof(u->keys)]; memcpy(held_keys,u->keys,sizeof(held_keys));
    unsigned held_modifiers=u->modifiers, held_dead=u->input_dead;
    du_menu_close(u); du_release(u); du_dialog_close(u);
    memcpy(u->keys,held_keys,sizeof(held_keys));
    u->modifiers=held_modifiers; u->input_dead=held_dead;
    u->count = 0; u->focus = -1; u->menus=NULL;u->menu_count=0;
    struct du_widget *w;
    if (a->page == CP_HOME) {
        taxonomy_home(a);
    } else {
        a->tab_items[0].text[0] = _(page_labels[a->page]);
        int tab_height=CP_HEIGHT-(cp_display_page(a->page) || a->page==CP_UNINSTALL ? 76 : 80);
        if(a->page==CP_MULTIMEDIA)tab_height=CP_HEIGHT-72;
        w = add(a, DU_TABS, C_TABS, 8, 8, CP_WIDTH - 16, tab_height, "");
        w->items = a->tab_items; w->count = 1;
        if (a->page==CP_MOUSE) {
            a->tab_items[0].text[0]=_("Buttons and Motion"); a->tab_items[1].text[0]=_("Pointers");
            w->count=2; w->active=(unsigned)a->mouse_tab;
        }
        if (a->page==CP_PCCARD) {   /* fx-cardbus round 2: Windows 98's two tabs */
            a->tab_items[0].text[0]=_("Socket Status"); a->tab_items[1].text[0]=_("Global Settings");
            w->count=2; w->active=(unsigned)a->pccard_tab;
        }
        if(a->page==CP_MULTIMEDIA) {
            w->id=CP_SF_TABS;a->tab_items[0].text[0]=_("Audio");a->tab_items[1].text[0]="MIDI";a->tab_items[2].text[0]=_("SoundFonts");
            w->count=3;w->active=a->sf_active;
        }
        w->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_GROW_Y;
        /* upd13b: the Accessibility Wizard has only its own Back, Next and Cancel at the bottom, as a Windows 98
         * wizard (the sheet's Control Panel, OK, Cancel and Apply were drawn under it, upd13 self-test). */
        /* upd13c: the Add New Hardware Wizard likewise (the upd13b self-test showed its Back, Next and Cancel above
         * the sheet's Control Panel and Close). */
        if (!(a->page == CP_ACCESS && a->ac_view == AC_V_WIZARD) && a->page != CP_ADDHW)
            fit(add(a, DU_BUTTON, C_BACK, 12, CP_HEIGHT - 34, 110, 24, _("Control Panel")))->anchors = DU_ANCHOR_BOTTOM;
    }
    if ((a->page == CP_ACCESS && a->ac_view == AC_V_WIZARD) || a->page == CP_ADDHW) {
        /* the wizard's own buttons (access.inc ac_build_wizard, hardware.inc aw_build) */
    } else if (cp_display_page(a->page) || a->preferences) {
        property_commands(a,CP_APPLY);
    } else if (a->page != CP_HOME) add(a, DU_BUTTON, C_CLOSE, CP_WIDTH - 88, CP_HEIGHT - 34, 80, 24, _("Close"))->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
    if (a->page == CP_HOME) add(a, DU_STATUS, C_STATUS, 0, CP_HEIGHT - 20, CP_WIDTH, 20, a->status)->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_BOTTOM;
    else add(a, DU_LABEL, C_STATUS, 12, CP_HEIGHT - 62, 476, 16, a->status)->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_BOTTOM;
    if(a->sf_active && a->page==CP_MULTIMEDIA)sf_build(a);
    else if(a->codec_open && a->page==CP_MULTIMEDIA)codec_build(a);
    else if(a->mm_active && a->page==CP_MULTIMEDIA)mm_build(a);
    else if(a->np_active)np_build(a);
    else if (user_page(a)) {
        user_build(a);
    } else if (cp_display_page(a->page)) {
        const char *const tabs[]={_("Background"),_("Appearance"),_("Settings"),_("Screen Saver")};
        for (int k=0;k<4;k++) a->display_tabs[k].text[0]=tabs[k];
        /* fx-voodoo12 round 3, fx-integfix6: an add-in board's tab, fifth, only with a board */
        board_detect(a);
        if (!a->board.page && a->display_tab==CP_BOARD) a->display_tab=CP_BACKGROUND;
        a->display_tabs[CP_BOARD_TAB_INDEX].text[0]=a->board.page ? a->board.page->title(a->board.id) : "";
        unsigned tab_count=4u+(a->board.page!=NULL);
        w=du_get(u,C_TABS); w->id=CP_DISPLAY_TABS_ID; w->items=a->display_tabs;
        w->count=a->page==CP_DISPLAY ? tab_count : 0;
        w->active=a->page!=CP_DISPLAY ? 0u : a->display_tab==CP_BOARD ? (unsigned)CP_BOARD_TAB_INDEX : (unsigned)a->display_tab;
        w->disabled=a->mode_state!=0;
        if (a->display_tab==CP_BACKGROUND) {
            add(a,DU_LABEL,C_WALL_L,248,44,240,16,_("&Picture:"));
            wallpaper_remember(a);
            unsigned walls=wallpaper_count(a);
            items(a->wall_items,a->wall_labels,walls,wall_label,a);
            for (unsigned k=0;k<walls;k++) a->wall_items[k].icon16=NULL;
            w=add(a,DU_LISTVIEW,C_WALL,248,64,CP_WIDTH-272,138,"");
            w->items=a->wall_items; w->count=walls; list_style(w,_("Wallpaper")); w->anchors=DU_ANCHOR_GROW_X;
            add(a,DU_LABEL,C_POS_L,24,224,100,14,_("Position:"));
            const char *const pos[CP_POSITIONS]={_("Center"),_("Tile"),_("Stretch"),_("Fit"),_("Fill")};
            for (int k=0;k<CP_POSITIONS;k++) add(a,DU_BUTTON,C_POS0+k,24+k%3*70,240+k/3*24,68,22,pos[k]);
            add(a,DU_LABEL,C_COL_L,24,296,180,14,_("Desktop color:"));
            for (int k=0;k<6;k++) add(a,DU_BUTTON,C_COL0+k,24+k*34,312,30,24,"");
            add(a,DU_BUTTON,4130,248,206,100,22,_("Browse..."));
            add(a,DU_LABEL,2002,356,209,48,16,_("Pattern:"));   /* G19: a mask drawn behind the picture */
            for (int k=0;k<DESK_WALL_PATTERNS;k++) a->pattern_items[k]=(struct du_item){.text={D_("desktop", desk_wallpaper_pattern_labels[k])}};
            w=add(a,DU_COMBO,CP_WALL_PATTERN,404,206,CP_WIDTH-404-24,22,"");
            du_combo_set(w,a->pattern_items,DESK_WALL_PATTERNS,a->cfg.wallpaper_pattern); w->anchors=DU_ANCHOR_GROW_X;
            add(a,DU_CHECKBOX,C_ICONS,248,232,CP_WIDTH-272,24,_("Show &icons on the desktop"))->anchors=DU_ANCHOR_GROW_X;
            static const int rgb_ids[3]={C_RGB_R,C_RGB_G,C_RGB_B};
            const char *const rgb_names[]={_("Red"), _("Green"), _("Blue")};
            uint32_t colour=a->cfg.desktop_color;
            for (unsigned k=0;k<3;k++) {
                add(a,DU_LABEL,4010+(int)k,248,261+(int)k*26,44,16,rgb_names[k]);
                w=slider(a,rgb_ids[k],292,256+(int)k*26,CP_WIDTH-316,255,0);
                w->value=(int)((colour>>(16-k*8))&255u);
            }
        } else if (a->display_tab==CP_WEB) {
            web_build(a);
        } else if (a->display_tab==CP_APPEARANCE) {
            appearance_build(a);
        } else if(a->display_tab==CP_THEMES) {
            appearance_build(a);
        } else if(a->display_tab==CP_EFFECTS) {
            /* fx-cpfunc (design language; reference fx-w98ui): two titled groups of real controls. On/off
             * effects are check boxes and each icon picture is a drop-down list; they used to be push
             * buttons reading "[X] Animate menus" and "Documents icon: Home". */
            const char *const names[]={_("Use &large icons"),_("Show &window contents while dragging"),
                                       _("&Smooth edges of screen fonts"),_("&Animate windows, menus and lists")};
            add(a,DU_GROUP,4187,24,44,CP_WIDTH-48,128,_("Visual effects"));
            for(int i=0;i<4;i++) {
                w=add(a,DU_CHECKBOX,A_EFFECT0+i,40,64+i*26,CP_WIDTH-80,22,names[i]);
                w->value=!!(a->cfg.appearance.effects&(1u<<i));
                if(i==3) w->value=w->value || !(a->cfg.appearance.effects&AP_NO_WINDOW_ANIMATION);   /* fx-deskmotion */
            }
            const char *const icons[]={_("My Computer"),_("My Documents"),_("Recycle Bin"),_("Pictures"),_("Network Neighborhood")};
            add(a,DU_GROUP,4188,24,180,CP_WIDTH-48,172,_("Desktop icons"));
            for(unsigned k=0;k<CFG_SYSTEM_ICONS;k++) {
                w=add(a,DU_CHECKBOX,C_DESK_SHOW0+(int)k,40+(int)(k%2)*250,198+(int)(k/2)*24,244,22,icons[k]);
                w->value=!a->cfg.system_icon_hidden[k];
                a->desktop_icon_items[k]=(struct du_item){.text={icons[k]},.icon16=du_icon_argb(du_icon_name(k==CFG_ICON_COMPUTER ? DU_ICON_CIUKI : cfg_system_icon(k,desktop_picture(a,k),0)),16)};
            }
            w=add(a,DU_COMBO,C_DESK_SELECT,40,274,CP_WIDTH-80,24,"");
            du_combo_set(w,a->desktop_icon_items,CFG_SYSTEM_ICONS,(int)a->desktop_icon_selected);
            add(a,DU_BUTTON,C_DESK_CHANGE,40,310,176,24,_("Change Icon..."));
            add(a,DU_BUTTON,C_DESK_DEFAULT,228,310,176,24,_("Restore Default"));
        } else if (a->display_tab==CP_BOARD) {
            a->board.page->build(a);   /* fx-voodoo12 round 3, fx-integfix6: board_detect above */
        } else if (a->display_tab==CP_SCREEN_SAVER) {
            const char *const names[]={_("(None)"),_("Blank"),_("Ciuki logo"),_("Starfield")};
            int choice=a->cfg.saver_enabled ? a->cfg.saver_kind+1 : 0;
            add(a,DU_GROUP,1979,24,180,CP_WIDTH-48,126,_("Screen saver"));
            for (int k=0;k<4;k++) a->saver_items[k]=(struct du_menu_item){names[k],CP_SAVER_NONE+k,0,0,k==choice ? DU_ITEM_CHECKED : 0};
            w=add(a,DU_BUTTON,CP_SAVER_KIND,40,202,234,24,names[choice]);
            add(a,DU_BUTTON,CP_SAVER_SETTINGS,286,202,104,24,_("Settings..."))->disabled=!choice;
            add(a,DU_BUTTON,CP_SAVER_PREVIEW,400,202,104,24,_("Preview"))->disabled=!choice || !a->host.apply;
            if (accounts_mode(a)) {
                /* sec-user-04: per-user "On resume, password protect" (XP
                 * HKCU ScreenSaverIsSecure); LOGON locks only for an owner
                 * with a password. */
                w=add(a,DU_CHECKBOX,CP_SAVER_PASSWORD,40,232,250,22,_("On resume, password protect"));
                w->value=desk_secure_pref(a->cfg.extra,DESK_SECURE_SAVER);
                add(a,DU_BUTTON,CP_SAVER_CHANGE,400,232,104,22,_("Password..."));
            } else {
            w=add(a,DU_CHECKBOX,CP_SAVER_PASSWORD,40,232,210,22,_("Password protected"));
            w->value=!!(a->users.flags&USERS_LOCK); w->disabled=!a->user_loaded || a->user_busy || !a->host.user_begin;
            add(a,DU_BUTTON,CP_SAVER_CHANGE,400,232,104,22,_("Change..."))->disabled=!a->host.user_begin;
            if (!a->user_loaded && !a->user_busy && a->host.user_begin) user_submit(a,USERS_READ);
            }
            add(a,DU_LABEL,1977,40,266,42,18,_("&Wait:"));
            char wait[16]; snprintf(wait,sizeof(wait),"%d",a->cfg.saver_seconds/60);
            w=add(a,DU_EDIT,CP_SAVER_WAIT,94,262,50,24,wait); w->disabled=!choice; w->edit_up_down=1;
            add(a,DU_BUTTON,CP_SAVER_UP,144,262,20,12,"+")->disabled=!choice;
            add(a,DU_BUTTON,CP_SAVER_DOWN,144,274,20,12,"-")->disabled=!choice;
            add(a,DU_LABEL,1978,174,266,90,16,_("minutes"));
            add(a,DU_LABEL,1976,40,288,460,14,accounts_mode(a) ? _("Uses your account password; without one the saver only hides the screen.") :
                                                             _("Uses the named profile password; change it in Passwords."));
            add(a,DU_GROUP,1975,24,316,CP_WIDTH-48,42,_("Energy saving features of monitor"));
            add(a,DU_LABEL,1974,40,336,338,16,_("Configure monitor power saving."));
            add(a,DU_BUTTON,CP_SAVER_POWER,400,330,104,24,_("Settings..."))->disabled=!a->host.open_applet;
            if (choice>1) du_timer_start(u,CP_T_SAVER,100000000ull,1);
        } else {
            int line=desk_font_line(desk_theme->font_ui), label_h=line+6;
            int gap=24, column=(CP_WIDTH-3*gap)/2;
            add(a,DU_LABEL,972,184,44,CP_WIDTH-208,2*(line+1),a->adapter_lines[4]);
            char driver[96];snprintf(driver,sizeof(driver),_("Driver: %s"),a->driver_name);
            add(a,DU_LABEL,CP_SETTINGS_DRIVER,184,80,CP_WIDTH-208,24,driver);
            add(a,DU_LABEL,CP_SETTINGS_MONITOR,184,110,CP_WIDTH-208,2*(line+1),a->monitor_line);
            add(a,DU_LABEL,CP_SETTINGS_REFRESH,184,144,CP_WIDTH-208,2*(line+1),a->refresh_line);
            /* fx-resize: the adapter lines stay beside the monitor preview paint() draws at a fixed place. */
            static const int beside[] = {972, CP_SETTINGS_DRIVER, CP_SETTINGS_MONITOR, CP_SETTINGS_REFRESH};
            for (unsigned k = 0; k < sizeof(beside) / sizeof(beside[0]); k++) du_span(du_get(u, beside[k]), 0, DU_SPAN_FULL, 0, 0);
            add(a,DU_LABEL,CP_SETTINGS_2D,gap,180,CP_WIDTH-2*gap,2*(line+1),a->engine_line);
            add(a,DU_LABEL,CP_SETTINGS_3D,gap,218,CP_WIDTH-2*gap,2*(line+1),a->render3d_line);
            add(a,DU_LABEL,CP_DEPTH_LABEL,gap,256,column,label_h,_("Colors:"));
            w=add(a,DU_COMBO,CP_DEPTH,gap,256+label_h,column,26,"");
            w->items=a->depth_items;w->count=a->depth_count;w->value=(int)a->depth;
            add(a,DU_LABEL,CP_AREA_LABEL,2*gap+column,256,column,label_h,_("Screen area:"));
            w=add(a,DU_TRACKBAR,CP_AREA,2*gap+column,256+label_h,column,28,"");
            du_trackbar_set(w,0,a->area_count ? (int)a->area_count-1 : 0,(int)a->area,1,1,1);
            add(a,DU_LABEL,973,2*gap+column,310,column,label_h,"");
            add(a,DU_LABEL,CP_MODE_NOTE,gap,310,column,2*(line+1),"");
            int advanced=du_label_width(_("Advanced..."))+28;
            add(a,DU_BUTTON,4133,CP_WIDTH-gap-advanced,344,advanced,24,_("Advanced..."));
            int refresh=du_label_width(_("Refresh"))+28;
            add(a,DU_BUTTON,CP_REFRESH,gap,344,refresh,24,_("Refresh"));
            /* fx-powerdisp: as Windows' "Adjust brightness" link, Brightness...
             * opens Power Management, whose Power Schemes tab sets the screen
             * brightness for each power source; only with a backlight method. */
            struct ciuki_backlight backlight;
            if (a->host.backlight_get && a->host.open_applet && !a->host.backlight_get(a->host.ctx,&backlight) && pp_backlight_usable(&backlight)) {
                int width=du_label_width(_("Brightness..."))+28;
                add(a,DU_BUTTON,4138,gap+refresh+8,344,width,24,_("Brightness..."));
            }

        }
    } else if (a->page == CP_PRINTERS_PAGE) {
        add(a,DU_LABEL,CP_HOME_DESCRIPTION,24,64,508,36,_("Manage printers, print jobs and the default printer."));
        add(a,DU_BUTTON,CP_PRINTERS_OPEN,24,116,240,24,_("Open Printers"))->disabled=!a->host.open_applet;
    } else if (a->page == CP_UPDATE) {   /* fx-updatedist: Control Panel > CiukiOS Update (--panel=update, a search result) */
        add(a,DU_LABEL,CP_HOME_DESCRIPTION,24,64,508,36,_("Look for CiukiOS updates on ciukios.com, install update packages and choose how Automatic Updates works."));
        add(a,DU_BUTTON,CP_UPDATE_OPEN,24,116,240,24,_("Open CiukiOS Update"))->disabled=!a->host.open_applet;
    } else if (a->page == CP_DEFAULT_PROGRAMS) {
        dp_build(a);
    } else if (a->page == CP_INTERNET) {
        internet_build(a);
    } else if(a->page==CP_FONTS) {
        add(a,DU_LABEL,4199,24,60,490,20,_("Installed fonts and preview")); cp_fonts_build(a);
    } else if (a->page == CP_JOYSTICK) {
        joystick_build(a);
    } else if (a->page == CP_PCCARD) {
        pccard_build(a);
    } else if (a->page == CP_MOUSE) {
    if (a->mouse_tab==1) {
        a->pointer_count=0;
        for (unsigned i=0;i<CFG_POINTER_BUILTINS+CFG_POINTER_USERS;i++) {
            const char *name=i<CFG_POINTER_BUILTINS ? cfg_pointer_names[i] : a->cfg.pointer_saved[i-CFG_POINTER_BUILTINS].name;
            if (!*name) continue;
            unsigned k=a->pointer_count++;
            a->pointer_indices[k]=i;
            a->pointer_schemes[k]=(struct du_item){.text={i<CFG_POINTER_BUILTINS ? D_("desktop", name) : name},.selected=a->cfg.pointer_name[0] ? !strcmp(name,a->cfg.pointer_name) : i==(unsigned)a->cfg.pointer_scheme};
        }
        add(a,DU_LABEL,4390,24,44,400,18,_("Scheme:"));
        w=add(a,DU_LISTVIEW,C_POINTER_SCHEMES,24,64,320,88,"");
        w->items=a->pointer_schemes; w->count=a->pointer_count; list_style(w,_("Scheme"));
        for (unsigned k=0;k<a->pointer_count;k++) if (a->pointer_schemes[k].selected) w->active=k;
        du_list_ensure(w,w->active);
        add(a,DU_BUTTON,C_POINTER_SAVE,360,64,164,24,_("Save As..."));
        add(a,DU_BUTTON,C_POINTER_DELETE,360,98,164,24,_("Delete"))->disabled=!a->cfg.pointer_name[0];
        for (unsigned k=0;k<CFG_POINTER_ROLES;k++) a->pointer_roles[k]=(struct du_item){.text={D_("desktop", cfg_pointer_roles[k]),a->cfg.pointer_file[k][0] ? a->cfg.pointer_file[k] : _("(scheme default)")},.selected=k==a->pointer_role};
        w=add(a,DU_LISTVIEW,C_POINTER_ROLES,24,168,500,130,"");
        w->items=a->pointer_roles; w->count=CFG_POINTER_ROLES; list_style(w,_("Customize"));
        w->active=a->pointer_role; du_list_ensure(w,w->active);
        add(a,DU_BUTTON,C_POINTER_BROWSE,24,312,130,24,_("Browse..."));
        add(a,DU_BUTTON,C_POINTER_DEFAULT,170,312,150,24,_("Use Default"));
        add(a,DU_LABEL,4391,24,342,500,14,a->cfg.pointer_file[a->pointer_role][0] ? a->cfg.pointer_file[a->pointer_role] : _("Default cursor from this scheme."));
    } else {
    /* Mouse */
    const char *const accel_names[]={_("None"),_("Low"),_("High")};
    for(unsigned k=0;k<3;k++) {memset(&a->mouse_accel_items[k],0,sizeof(a->mouse_accel_items[k]));a->mouse_accel_items[k].text[0]=accel_names[k];}
    add(a,DU_LABEL,1528,24,344,200,17,_("Pointer &acceleration:"));
    w=add(a,DU_COMBO,C_MOUSE_ACCEL,240,338,260,24,"");
    du_combo_set(w,a->mouse_accel_items,3,a->cfg.mouse_acceleration);
    add(a, DU_LABEL, C_SPEED_L, 24, 44, 200, 14, C_("dialog:control mouse", "Pointer &speed:"));
    slider(a, C_SPEED, 24, 62, 300, 19, 1);
    add(a, DU_LABEL, C_SPEED_V, 336, 60, 140, 17, "");
    add(a, DU_LABEL, C_SLOW, 24, 94, 60, 14, _("Slow"));
    add(a, DU_LABEL, C_FAST, 294, 94, 40, 14, _("Fast"));
    add(a, DU_LABEL, C_DBL_L, 24, 116, 200, 14, C_("dialog:control mouse", "&Double-click speed:"));
    slider(a, C_DBL, 24, 134, 300, 7, 1);
    add(a, DU_LABEL, C_DBL_V, 336, 132, 140, 17, "");
    add(a,DU_CHECKBOX,C_SWAP,24,168,240,22,_("Swap left and right buttons"));
    add(a,DU_BUTTON,C_DOUBLE_TEST,288,166,220,24,_("Double click here to test"));
    add(a,DU_LABEL,1510,24,202,160,14,"");
    slider(a,C_TRAILS,200,194,300,6,1);
    add(a,DU_LABEL,1511,24,234,170,14,"");
    slider(a,C_WHEEL,200,229,300,101,0);
    /* fx-cpfunc: an action button with a fixed caption and the current scheme beside it (the button
     * used to read "Pointers: <scheme>", a state in a push-button caption). */
    { int bw=du_label_width(_("&Pointers..."))+32; if (bw<100) bw=100;
      add(a,DU_BUTTON,C_POINTER,24,272,bw,24,_("&Pointers..."));
      add(a,DU_LABEL,C_POINTER_SCHEME_L,24+bw+12,276,500-bw-12,17,""); }
    if (a->host.touchpad_query && a->host.touchpad_query(a->host.ctx)>0) {
        add(a,DU_CHECKBOX,C_TOUCHPAD_TAP,24,308,236,22,_("Touchpad tapping"))->value=a->cfg.touchpad_tapping;
        add(a,DU_CHECKBOX,C_TOUCHPAD_SCROLL,276,308,248,22,_("Touchpad scrolling"))->value=a->cfg.touchpad_scrolling;
    }

    }
    } else if (a->page == CP_KEYBOARD) {
    add(a,DU_LABEL,C_KEY_L,24,40,280,16,C_("dialog:control keyboard", "&Language (installed layouts):"));
    w=add(a,DU_LISTVIEW,C_KEY,24,60,286,80,"");w->items=a->key_items;list_style(w,C_("keyboard","Language"));
    add(a,DU_BUTTON,C_KEY_REMOVE,328,60,186,26,C_("dialog:control keyboard", "&Remove"));
    add(a,DU_BUTTON,C_KEY_DEFAULT,328,98,186,26,C_("dialog:control keyboard", "Set as &Default"));
    add(a,DU_LABEL,C_KEY_NOTE1,24,146,480,14,_("Layout choice for Add or Properties:"));
    for(int k=0;k<CFG_KEYS_COUNT;k++) {memset(&a->layout_items[k],0,sizeof(a->layout_items[k]));a->layout_items[k].text[0]=D_("desktop", cfg_keyboard_labels[k]);}
    w=add(a,DU_COMBO,C_KEY_CHOICE,24,166,286,24,"");du_combo_set(w,a->layout_items,CFG_KEYS_COUNT,a->layout_choice);
    add(a,DU_BUTTON,C_KEY_ADD,328,166,80,26,C_("dialog:control keyboard", "&Add"));
    add(a,DU_BUTTON,C_KEY_PROPERTIES,418,166,96,26,C_("dialog:control keyboard", "&Properties"));
    add(a,DU_LABEL,C_KEY_NOTE2,24,198,200,14,_("Switch languages:"));
    const char *const switches[]={_("None"),_("Left Alt+Shift"),"Ctrl+Shift"};
    for(int k=0;k<3;k++){memset(&a->switch_items[k],0,sizeof(a->switch_items[k]));a->switch_items[k].text[0]=switches[k];}
    w=add(a,DU_COMBO,C_LAYOUT_SWITCH,24,218,208,24,"");du_combo_set(w,a->switch_items,3,a->cfg.layout_switch);
    add(a,DU_CHECKBOX,C_KEY_INDICATOR,250,216,264,26,_("Show language indicator"));
    add(a,DU_LABEL,1512,24,258,150,14,_("Repeat delay:"));slider(a,C_REPEAT_DELAY,184,246,320,3,1);
    add(a,DU_LABEL,1513,24,288,150,14,_("Repeat rate:"));slider(a,C_REPEAT_SPEED,184,280,320,31,0);
    add(a,DU_LABEL,1514,24,322,150,14,_("Cursor blink:"));slider(a,C_BLINK,184,310,320,12,1);
    add(a,DU_EDIT,1515,24,344,346,24,_("Type here to test the layout"));
    add(a,DU_BUTTON,C_KEY_HARDWARE,382,344,140,24,_("Hardware..."))->disabled=!a->host.devices;
    } else if (a->page == CP_MULTIMEDIA && a->codec_open) {
        codec_build(a);
    } else if (a->page == CP_MULTIMEDIA) {
        const char *const labels[]={_("Preferred playback:"),_("Preferred recording:")};
        static const unsigned ids[]={C_MM_PLAYBACK,C_MM_CAPTURE};
        for (unsigned role=0;role<2;role++) {
            a->endpoint_count[role]=0; a->endpoint_selected[role]=0;
            unsigned fallback=0;
            for (unsigned i=0;i<12;i++) {
                struct ciuki_audio_endpoint ep={.version=1,.size=sizeof(ep),.role=role,.index=i};
                if (!a->host.audio_endpoint || a->host.audio_endpoint(a->host.ctx,&ep)) break;
                a->endpoints[role][i]=ep;
                a->endpoint_items[role][i]=(struct du_item){.text={a->endpoints[role][i].name}};
                a->endpoint_count[role]++;
                if (ep.selected) fallback=i;
            }
            a->endpoint_selected[role]=fallback;
            for (unsigned i=0;i<a->endpoint_count[role];i++)
                if (a->endpoints[role][i].identity==(unsigned)a->cfg.audio_preferred[role]) a->endpoint_selected[role]=i;
            int y=48+(int)role*62;
            add(a,DU_LABEL,1801+role,24,y,480,18,labels[role]);
            if (!a->endpoint_count[role]) add(a,DU_LABEL,ids[role],24,y+22,500,24,_("No available device"));
            else {
                w=add(a,DU_COMBO,ids[role],24,y+22,500,24,"");
                du_combo_set(w,a->endpoint_items[role],a->endpoint_count[role],a->endpoint_selected[role]);
                w->disabled=a->endpoint_count[role]<2; /* one genuine device is descriptive */
            }
        }
        add(a,DU_BUTTON,CP_MC_SHOW,24,184,du_label_width(_("MIDI settings..."))+24,24,_("MIDI settings..."));
        add(a,DU_LABEL,1806,24,234,480,18,_("Recording level (software attenuation):"));
        w=slider(a,C_MM_GAIN,24,256,500,100,0); du_trackbar_set(w,0,100,0,1,10,0);
        w->disabled=1;
        if (a->endpoint_count[1]) {
            const struct ciuki_audio_endpoint *ep=&a->endpoints[1][a->endpoint_selected[1]];
            if ((ep->flags&CIUKI_ENDPOINT_GAIN) && ep->source<4 && a->host.audio_line) {
                static const unsigned lines[]={CIUKI_MIXER_MIC,CIUKI_MIXER_LINE,CIUKI_MIXER_CD,CIUKI_MIXER_WAVE};
                struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=lines[ep->source],.recording=1};
                if (!preferences_line_read(a,&line) && line.available) {
                    w->value=(int)((line.left+line.right)/2); w->disabled=0;
                }
            }
        }
        add(a,DU_LABEL,1809,24,290,110,20,_("CD volume:"));
        struct ciuki_mixer_line cd={.version=1,.size=sizeof(cd),.line=CIUKI_MIXER_CD};
        int cd_ok=!preferences_line_read(a,&cd) && cd.available;
        struct du_widget *cd_slider=slider(a,C_MM_CD,150,284,350,100,0);
        du_trackbar_set(cd_slider,0,100,0,1,10,0); cd_slider->value=(int)((cd.left+cd.right)/2); cd_slider->disabled=!cd_ok;
        const char *launch_labels[]={_("Volume Control"),_("Sound Recorder"),_("Music Player"),_("Advanced...")};
        const int launch_ids[]={C_MM_VOLUME,C_MM_RECORDER,C_MM_MUSIC,C_MM_ADVANCED};
        int launch_x=24;
        for(unsigned i=0;i<4;i++) {
            int bw=du_label_width(launch_labels[i])+16;
            add(a,DU_BUTTON,launch_ids[i],launch_x,316,bw,24,launch_labels[i]);launch_x+=bw+4;
        }
        add(a,DU_BUTTON,C_MM_HARDWARE,152,346,120,24,_("Hardware..."));
        add(a,DU_BUTTON,CP_MM_CONTROLLERS,280,346,120,24,_("Controllers..."));
        add(a,DU_BUTTON,CP_MM_OPEN,408,346,116,24,_("Codecs..."))->disabled=!a->host.mm_begin && !a->host.codec_begin;
    } else if (a->page == CP_TASKBAR) {
    a->taskbar_tabs[0]=(struct du_item){.text={_("Taskbar Options")},.selected=!a->taskbar_tab};
    a->taskbar_tabs[1]=(struct du_item){.text={_("Start Menu Programs")},.selected=a->taskbar_tab==1};
    /* The two tabs sit directly on the sheet (the page already owns the outer tab control). */
    w=du_get(u,C_TABS);w->id=CP_TASKBAR_TABS;w->items=a->taskbar_tabs;w->count=2;w->active=(unsigned)a->taskbar_tab;
    if (!a->taskbar_tab) {
        add(a,DU_CHECKBOX,C_TASKBAR_TOP,24,48,452,24,_("Always on top"));
        add(a,DU_CHECKBOX,C_TASKBAR_AUTOHIDE,24,80,452,24,_("Auto hide"));
        add(a,DU_CHECKBOX,C_START_SMALL,24,112,452,24,_("Show small icons in Start menu"));
        add(a,DU_CHECKBOX,C_TASKBAR_CLOCK,24,144,452,24,_("Show clock"));
        add(a,DU_CHECKBOX,C_QUICK_LAUNCH,24,176,452,24,_("Show Quick Launch"));
    } else {
        add(a,DU_LABEL,1978,24,44,CP_WIDTH-48,18,_("Customize the Programs menu:"));
        add(a,DU_BUTTON,CP_START_ADD,24,70,88,24,_("Add..."));
        add(a,DU_BUTTON,CP_START_REMOVE,120,70,88,24,_("Remove..."));
        add(a,DU_BUTTON,CP_START_ADVANCED,216,70,100,24,_("Advanced..."));
        if (a->menu_selected>=a->menu.count) a->menu_selected=0;
        for (unsigned k=0;k<a->menu.count;k++) a->menu_items[k]=(struct du_item){.text={a->menu.entries[k].label,a->menu.entries[k].path},.selected=k==a->menu_selected};
        w=add(a,DU_LISTVIEW,CP_START_LIST,24,106,CP_WIDTH-48,124,"");w->items=a->menu_items;w->count=a->menu.count;w->active=a->menu_selected;list_style(w,_("Shortcut"));
        w->column_count=2;w->columns[0]=(struct du_column){_("Shortcut"),160,0};w->columns[1]=(struct du_column){_("Location"),CP_WIDTH-224,0};
        add(a,DU_LABEL,1979,24,246,CP_WIDTH-48,18,_("Documents menu - clear the list of recently opened documents:"));
        add(a,DU_BUTTON,CP_START_CLEAR,24,272,88,24,_("Clear"));
    }
    } else if (a->page == CP_SOUNDS) {
    /* Sounds */
    /* cp_attach selects the skin, clearing its appearance. Measure these
     * lists with the saved UI font on the first open, too. */
    if (!desk_appearance_active && a->cfg.appearance_set) desk_appearance_apply(&a->cfg.appearance);
    add(a, DU_LABEL, C_VOL_L, 24, 36, 180, 14, _("Master &volume:"));
    slider(a, C_VOL, 24, 54, 160, 100, 10);
    add(a, DU_LABEL, C_VOL_V, 194, 60, 48, 17, "");
    add(a, DU_LABEL, 898, 270, 36, 180, 14, _("UI sounds volume:"));
    slider(a, C_UI_VOL, 270, 54, 150, 100, 10);
    add(a, DU_LABEL, C_UI_VOL_V, 430, 60, 46, 17, "");
    add(a, DU_CHECKBOX, C_MUTE, 24, 88, 150, 24, _("&Mute all"));
    add(a, DU_CHECKBOX, C_SOUND_ENABLED, 184, 88, 290, 24, _("Play system sounds"));
    const char *const schemes[] = {_("Default"), _("No sounds"), _("Custom")};
    for (unsigned k = 0; k < 3; k++) a->scheme_items[k].text[0] = schemes[k];
    int count=a->host.sound_schemes ? a->host.sound_schemes(a->host.ctx,a->sound_names,SOUND_SCHEMES_MAX) : 0;
    a->sound_name_count=count>=0 && count<=(int)SOUND_SCHEMES_MAX ? (unsigned)count : 0;
    for (unsigned k=0;k<a->sound_name_count;k++) a->scheme_items[k+3].text[0]=a->sound_names[k];
    /* Fit whole rows using the active font, including Windows Standard TTF. */
    w = add(a,DU_LISTVIEW,C_SCHEME,24,120,270,56,""); w->items = a->scheme_items; w->count = 3+a->sound_name_count;
    list_style(w,_("Sound scheme")); w->box.h-=du_list_body(w).h%DU_ROW;
    add(a,DU_BUTTON,C_SCHEME_SAVE,306,124,82,24,_("Save As..."));
    add(a,DU_BUTTON,C_SCHEME_DELETE,396,124,80,24,_("Delete"));
    for (unsigned k = 0; k < SOUND_EVENTS; k++) {
        a->sound_items[k].text[0] = D_("desktop", sound_labels[k]); a->sound_items[k].text[1] = a->sounds.file[k];
    }
    w = add(a,DU_LISTVIEW,C_SOUND_LIST,24,182,452,90,""); w->items = a->sound_items; w->count = SOUND_EVENTS;
    list_style(w,_("Event")); w->column_count = 2;
    w->box.h-=du_list_body(w).h%DU_ROW;
    w->columns[0] = (struct du_column){_("Event"),170,0}; w->columns[1] = (struct du_column){_("Assigned sound"),258,0};
    {   /* fx-l10nfit: the event names decide the first column (16 px icon, 30 px of chrome). */
        int need=du_list_text_width(w,0)+30;
        if(need>240) need=240;
        if(need>w->columns[0].width) { w->columns[1].width-=need-w->columns[0].width; w->columns[0].width=need; }
    }
    add(a,DU_BUTTON,C_SOUND_TEST,24,280,90,24,_("Preview"));
    add(a,DU_BUTTON,C_SOUND_BROWSE,124,280,90,24,_("Browse..."));
    add(a,DU_BUTTON,C_SOUND_NONE,224,280,90,24,_("None"));
    add(a,DU_BUTTON,C_HARDWARE,24,312,220,24,_("Test audio hardware"));
    add(a,DU_LABEL,C_AUDIO,24,342,500,14,"");
    } else if (a->page == CP_DATETIME) {
    dt_build(a);
    } else if (a->page == CP_REGIONAL) {
    regional_build(a);
    } else if (a->page == CP_POWER) {
    pw_build(a);

    } else if (a->page == CP_ACCESS) {
    ac_build(a);
    } else if (a->page == CP_NOTIFICATIONS) {
    nf_build(a);
    } else if (a->page==CP_UNINSTALL) {
        setup_tabs(a);
        if (a->setup_tab) setup_build(a);
        else {
        struct desk_uninstall_entry *selected=malloc(sizeof(*selected));
        int had_selected=selected && a->uninstall_selected<a->uninstall_count;
        if(had_selected)*selected=a->uninstall[a->uninstall_selected];
        int count=a->host.uninstall_list ? a->host.uninstall_list(a->host.ctx,a->uninstall,CP_PROGRAM_MAX) : -ENOSYS;
        int loading=count==-EINPROGRESS;   /* cpaudit: the inventory is read off the UI thread */
        int scanning=loading || (a->host.programs_scanning && a->host.programs_scanning(a->host.ctx));
        a->uninstall_count=count>=0 && count<=(int)CP_PROGRAM_MAX ? (unsigned)count : 0;
        a->uninstall_selected=CP_PROGRAM_MAX;
        for(unsigned k=0;had_selected && k<a->uninstall_count;k++)
            if(desk_program_identity(selected,&a->uninstall[k])){a->uninstall_selected=k;break;}
        free(selected);
        for (unsigned k=0;k<a->uninstall_count;k++) {
            struct desk_uninstall_entry *r=&a->uninstall[k];
            r->name[sizeof(r->name)-1]=0; r->key[sizeof(r->key)-1]=0;
            memset(&a->uninstall_items[k],0,sizeof(a->uninstall_items[k]));
            a->uninstall_items[k].icon16=uninstall_pixels(r,16);
            a->uninstall_items[k].icon32=uninstall_pixels(r,32);
            a->uninstall_items[k].text[0]=r->name;
            a->uninstall_items[k].text[1]=r->version;
            a->uninstall_items[k].text[2]=r->publisher;
            /* fx-sshchk: Windows units (StrFormatByteSize, fx-winunits), as the
             * PROGRAMS command prints them; EstimatedSize, else the folder. */
            char size[32]="";uint64_t bytes=r->estimated_kb ? (uint64_t)r->estimated_kb*1024u : r->disk_bytes;
            if(bytes)ciuki_format_size_as(size,sizeof(size),bytes,_("%llu bytes"));
            const char *tag=r->no_remove || r->system_component ? _(" (protected)") : "";
            if(!size[0] && *tag==' ')tag++;   /* no size: the note alone, without its separator */
            snprintf(a->uninstall_sizes[k],sizeof(a->uninstall_sizes[k]),"%s%s",size,tag);
            a->uninstall_items[k].text[3]=a->uninstall_sizes[k];
        }
        add(a,DU_LABEL,981,24,48,508,16,_("Install/Uninstall: select a program to remove."));
        w=add(a,DU_LISTVIEW,982,24,76,508,224,"");
        w->items=a->uninstall_items; w->count=a->uninstall_count;
        w->selection_active=a->uninstall_selected<a->uninstall_count;
        w->active=w->selection_active ? a->uninstall_selected : 0; list_style(w,_("Name"));
        w->column_count=4;
        w->columns[0]=(struct du_column){_("Name"),170,0};
        w->columns[1]=(struct du_column){_("Version"),64,0};
        w->columns[2]=(struct du_column){_("Publisher"),130,0};
        w->columns[3]=(struct du_column){_("Size on disk"),140,0};
        w->anchors=DU_ANCHOR_GROW_X|DU_ANCHOR_GROW_Y;
        du_set_text(w,loading ? _("Please wait while the list is being created...") :
            count<0 ? _("Program inventory unavailable. Refresh to try again.") : _("No programs are registered."));
        /* fx-areafix2: the list grows with the window; the buttons and the
         * note below it follow the bottom edge (Windows 98 appwiz.cpl keeps
         * Add/Remove... under its list), never covered by the grown list. */
        w=add(a,DU_BUTTON,983,24,316,100,24,_("Remove"));w->anchors=DU_ANCHOR_BOTTOM;
        w->disabled=a->uninstall_selected>=a->uninstall_count || a->remove_busy ||
            (!a->host.program_remove && !a->host.uninstall_run) || a->uninstall[a->uninstall_selected].no_remove || a->uninstall[a->uninstall_selected].system_component ||
            uninstall_locked(a,&a->uninstall[a->uninstall_selected]);   /* sec-user-04 */
        w=add(a,DU_BUTTON,984,136,316,96,24,_("Refresh"));w->anchors=DU_ANCHOR_BOTTOM;w->disabled=a->remove_busy || scanning;
        w=add(a,DU_BUTTON,986,244,316,100,24,_("Install"));w->anchors=DU_ANCHOR_BOTTOM;w->disabled=!a->host.program_install || a->remove_busy;
        w=add(a,DU_BUTTON,989,356,316,76,24,_("First"));w->anchors=DU_ANCHOR_BOTTOM;w->disabled=!a->host.programs_page || a->remove_busy || scanning;
        w=add(a,DU_BUTTON,990,444,316,76,24,_("Next"));w->anchors=DU_ANCHOR_BOTTOM;
        w->disabled=!a->host.programs_page || a->remove_busy || scanning || !a->uninstall_count || !a->uninstall[0].inventory_more;
        int dos_busy=a->host.dos_programs_state && a->host.dos_programs_state(a->host.ctx)==-EBUSY;
        int windows_missing=a->host.windows_programs_state && a->host.windows_programs_state(a->host.ctx)<0;
        w=add(a,DU_LABEL,985,24,350,508,16,a->remove_busy ? _("A program is being removed. The list refreshes when it is done.") :
            scanning ? _("Reading the installed programs...") :
            a->uninstall_count && a->uninstall[0].inventory_more ? _("More programs exist. Select Next to continue.") :
            windows_missing ? _("The installed Windows programs could not be read. Select Refresh to try again.") :
            dos_busy ? _("Close every DOS window to list the programs installed in your DOS Box.") :
            a->uninstall_count && uninstall_locked(a,&a->uninstall[0]) ? _("You must be an administrator to change this setting.") :
            _("Protected components cannot be removed."));   /* sec-user-04, fx-accuninst */
        w->anchors=DU_ANCHOR_GROW_X|DU_ANCHOR_BOTTOM;
        }
    } else if (a->page==CP_AUTOPLAY) {
        const char *const actions[]={_("Open folder to view files"),_("Play music"),_("View pictures"),_("Run program"),_("Do nothing")};
        int count=a->host.autoplay_list ? a->host.autoplay_list(a->host.ctx,a->autoplay,AP_PREFS) : -1;
        a->autoplay_count=count>=0 && count<=AP_PREFS ? (unsigned)count : 0;
        a->autoplay_selected=0;
        unsigned disks=0,optical=0;
        if (a->devices_ok) for (unsigned k=0;k<a->devices.count;k++) {
            disks+=a->devices.devices[k].class_id==CIUKI_DEVICE_DISK;
            optical+=a->devices.devices[k].class_id==CIUKI_DEVICE_CDROM;
        }
        /* upd13c: "1 disk, 1 optical drive", as the counts read (the trial machine showed "1 disks"). */
        char disk_text[48],optical_text[48],storage[160];
        snprintf(disk_text,sizeof(disk_text),P_("%u disk","%u disks",disks),disks);
        snprintf(optical_text,sizeof(optical_text),P_("%u optical drive","%u optical drives",optical),optical);
        snprintf(storage,sizeof(storage),_("Storage: %s, %s. Remembered media choices:"),disk_text,optical_text);
        add(a,DU_LABEL,949,24,48,508,16,a->devices_ok ? storage : _("Storage inventory unavailable. Remembered media choices:"));
        for (unsigned i=0;i<a->autoplay_count;i++) {
            struct ap_preference *p=&a->autoplay[i];
            memset(&a->autoplay_items[i],0,sizeof(a->autoplay_items[i]));
            a->autoplay_items[i].text[0]=p->label[0] ? p->label : p->id;
            a->autoplay_items[i].text[1]=p->action>=0 && p->action<AP_CHOICES ? actions[p->action] : _("Ask every time");
        }
        w=add(a,DU_LISTVIEW,950,24,76,508,224,""); w->items=a->autoplay_items; w->count=a->autoplay_count;
        list_style(w,_("Device")); w->column_count=2;
        w->columns[0]=(struct du_column){_("Device"),232,0}; w->columns[1]=(struct du_column){_("Action"),252,0};
        du_set_text(w,count<0 ? _("The registry could not be read.") : _("No remembered choices. AutoPlay asks every time."));
        w->anchors=DU_ANCHOR_GROW_X|DU_ANCHOR_GROW_Y;
        w=add(a,DU_BUTTON,951,24,316,180,24,_("Ask every time"));w->disabled=!a->autoplay_count;w->anchors=DU_ANCHOR_BOTTOM;
        add(a,DU_BUTTON,952,216,316,96,24,_("Refresh"))->anchors=DU_ANCHOR_BOTTOM;
        add(a,DU_LABEL,953,24,350,508,16,_("Select an action in AutoPlay to remember a new choice."))->anchors=DU_ANCHOR_BOTTOM;
    } else if (a->page==CP_ADDHW) {
        aw_build(a);
    } else if (a->page==CP_MODEMS || a->page==CP_TELEPHONY) {
        int modems=a->page==CP_MODEMS;
        add(a,DU_LABEL,CP_TAPI_TEXT,24,76,508,16,modems ? _("Modems Properties lists the modems set up on this computer.") :
            _("Dialing Properties sets how calls are dialed from each location:"));
        add(a,DU_LABEL,CP_TAPI_TEXT2,24,96,508,16,modems ? _("Add installs a modem; Properties and Diagnostics change and test it.") :
            _("area code, outside line, call waiting, tone or pulse, calling cards."));
        add(a,DU_BUTTON,CP_TAPI_OPEN,24,124,220,24,modems ? _("Open Modems Properties") : _("Open Dialing Properties"))->disabled=!a->host.open_telephony;
        add(a,DU_LABEL,CP_TAPI_STATUS,24,160,508,16,a->host.open_telephony ? "" : _("Modems and dialing settings are not available in this session."));
    } else {
        system_pages(a);
    }
    if (a->page == CP_SYSTEM && a->system_tab!=6) cp_display_refresh(a);
    cp_tick(a); sync(a); regional_sync(a); dt_sync(a); setup_sync(a); hp_wait_sync(a); user_options_sync(a); game_sync(a);
    flatten_page(a);
    if(a->page!=CP_HOME) taxonomy_breadcrumb(a);
    /* fx-resize: the controls a page left without a rule keep their proportions across the grown frame and its
     * lists take the new height (du_auto_anchor DU_AUTO_SCALE), so no page keeps its content stranded at the top
     * left of a grown window (owner, 2026-12-09). */
    /* The frame is the sheet's tab control, the first widget of every page (pages rename its id: C_SYSTEM_TABS,
     * CP_DISPLAY_TABS_ID, PW_TABS, ...). */
    if (a->page != CP_HOME && u->count && u->widgets[0].kind == DU_TABS) du_auto_anchor(u, u->widgets[0].id, 1, DU_AUTO_SCALE);
    /* Honor the current surface when returning from an applet after a resize. */
    du_relayout(u, CP_WIDTH, CP_HEIGHT);
    a->building=0;
    /* build() replaces the whole widget list: the previous page's pixels (tabs, controls, status line) must not
     * survive under the new one. A Win98 property sheet repaints its dialog when the page changes. */
    u->dirty=1;
    du_focus(u, a->page == CP_HOME ? C_APPLETS : a->page == CP_DEVICES && !a->dm_updating ? C_TREE : a->page == CP_ADDHW ? H_AW_NEXT : C_BACK);
    if (keep_focus && keep_focus != C_BACK) {
        struct du_widget *k = du_get(u, keep_focus);
        if (k && !k->disabled && !k->hidden) {
            du_focus(u, keep_focus);
            if (k->kind == keep_kind && (keep_kind == DU_LISTVIEW || keep_kind == DU_TREE)) {
                memcpy(k->find, keep_find, sizeof(k->find));
                k->find_len = keep_find_len; k->find_ns = keep_find_ns;
            }
        }
    }
}
void cp_open(struct cp_app *a, int page)
{
    int entry=page;
    if (page!=CP_HOME) startup_finish(a);   /* fx-animfluid round 4: a page reads its state before it is built */
    if(page==CP_PERFORMANCE) page=CP_SYSTEM;
    if(page==CP_ACCESS_WIZARD) page=CP_ACCESS;
    if(a->menu_busy && a->menu_edit.operation==SH_EDIT_CLEAR) { text(a,C_STATUS,_("Updating Start menu...")); return; }
    if(a->network_saving) { text(a,C_STATUS,_("Waiting for network settings to finish saving...")); return; }
    if(a->dt_saving) { text(a,C_STATUS,_("Waiting for settings to finish saving...")); return; }
    if(a->preferences && a->preferences->writing) { text(a,C_STATUS,_("Waiting for settings to finish saving...")); return; }
    if (a->setup_busy) { text(a,C_STATUS,_("Waiting for component changes to finish...")); return; }
    if (a->pack_busy) { text(a,C_STATUS,_("Waiting for the driver installation to finish...")); return; }   /* fx-ndis round 14 */
    if (a->regional_saving) { text(a,C_STATUS,_("Waiting for regional settings to finish saving...")); return; }
    if(page!=a->page) {
        a->settings_reload_error=0;
        preferences_discard(a);
        if(preferences_page(page)) load(a,&a->cfg);
    }
    a->sf_active=0; /* fx-midisf: every page opens on its first tab */
    if(page==CP_KEYBOARD && a->page!=CP_KEYBOARD) {
        load(a,&a->cfg);
        for(unsigned k=1;k<=14;k++)a->keyboard_loaded[k-1]=*cfg_input_field(&a->cfg,k);
    }
    if (page==CP_REGIONAL && a->page!=CP_REGIONAL) {
        load(a,&a->cfg); a->regional_edit=a->cfg.regional;
        reg_sanitize(&a->regional_edit); a->regional_tab=0;
        /* fx-l10n: the user's own choice, else the language this session runs in. */
        int language=cim_cfg_language(a->cfg.extra,strlen(a->cfg.extra));
        a->regional_language=a->regional_language_saved=language>=0 ? language : ciuki_intl_language();
    }
    user_wipe(a);
    certificates_secret_clear(a);
    if (page==CP_USERS || page==CP_PASSWORDS) a->user_loaded=0;
    /* sec-user-04: secrets never survive a page change. fx-areafix-life2: Passwords opens the
     * Passwords Properties sheet on Change Passwords (Windows 98), not the password task. */
    accounts_wipe(a);
    np_clear(a);a->np_active=0;a->mm_active=0;a->codec_open=0;
    provider_secrets_clear(a);
    memset(a->dun_password,0,sizeof(a->dun_password));a->provider_active=0;a->provider_remote=0;
    if (page==CP_USERS || page==CP_PASSWORDS) { a->account_loaded=0; a->account_task=0; a->account_note[0]=0; a->password_tab=0; }
    a->machine_locked=a->host.self_admin && !a->host.self_admin(a->host.ctx);
    if (a->game_save) { game_note(a,_("Waiting for game properties to finish saving..."));return; }
    if (a->mode_state==CP_MODE_SAVE) { text(a,C_STATUS,_("Waiting for display settings to finish saving...")); return; }
    if (a->display_session && page != a->page && page != CP_ADAPTER && page != CP_FONTS && !cp_display_leave(a)) {
        a->next_page=entry; a->navigation_pending=1; return;
    }
    if (page == CP_ADAPTER) { page=CP_DISPLAY; a->display_tab=CP_SCREEN_SETTINGS; }
    else if(page==CP_DESKTOP_THEMES) a->display_tab=CP_THEMES;
    else if(page==CP_VISUAL_EFFECTS) a->display_tab=CP_EFFECTS;
    else if(page==CP_DESKTOP_WEB) a->display_tab=CP_WEB;
    else if(page==CP_DISPLAY && a->display_tab>CP_SCREEN_SAVER) a->display_tab=CP_BACKGROUND;
    if (page==CP_DISPLAY && a->page!=CP_DISPLAY && a->board.page) a->board.page->reopen(a);   /* fx-voodoo12 round 3: read again */

    /* Preview state cancels immediately; installed fonts remain owned until detach. */
    if (cp_display_page(a->page) && page != CP_DISPLAY) cp_preview_cancel(a);
    if (page==CP_DEVICES) a->system_tab=1;
    if (page==CP_DRIVERS) a->system_tab=3;
    if (entry==CP_SYSTEM && a->page==CP_HOME) a->system_tab=0;
    if (entry==CP_PERFORMANCE) a->system_tab=4;
    if (page==CP_SYSTEM && a->system_tab!=2 && a->system_tab!=4 && a->system_tab!=5 && a->system_tab!=6) a->system_tab=0;
    aw_stop(a);
    if (cp_display_page(page) && !a->display_session) {
        a->web_invalid=0;
        load(a,&a->cfg); web_select_first(a); a->display_original=a->cfg; a->display_original_sounds=a->sounds; a->display_sounds_dirty=0; a->theme_previous_saved=0; a->display_session=1; a->display_original_mode=0;
        cp_display_refresh(a);
        a->display_original_refresh=a->host.active_refresh_request;
        for (unsigned i=0;i<a->display.mode_count;i++) if (a->display.modes[i].current) a->display_original_mode=a->display.modes[i].id;
    }
    if(page==CP_INTERNET) { a->internet_loaded=0;a->internet_tab=0; }
    if(page==CP_DEFAULT_PROGRAMS && !a->defaults_busy) a->defaults_loaded=0;   /* cpaudit: read the defaults on every visit */
    if(page==CP_NETWORK && a->page!=CP_NETWORK) { a->network_loaded=0; a->network_tab=0; a->network_message[0]=0; }
    if(page==CP_MOUSE && a->page!=CP_MOUSE) { a->mouse_tab=0; a->pointer_role=0; }
    if(page==CP_PCCARD && a->page!=CP_PCCARD) { a->pccard_tab=0; a->pccard_loaded=0; }   /* fx-cardbus round 2 */
    a->pointer_generation++;
    a->page = page >= 0 && page < CP_PAGES ? page : CP_HOME;
    a->status[0] = 0;
    if(a->page==CP_DATETIME) {
        load(a,&a->cfg); a->dt_clock_24h_saved=a->cfg.clock_24h; a->dt_clock_seconds_saved=a->cfg.clock_seconds;
        a->dt_date_dirty=a->dt_zone_dirty=a->dt_time_dirty=a->internet_dirty=0;
        a->dt_accept=0;
    }
    a->dm_updating = 0;
    if (a->page == CP_ACCESS) { load(a,&a->cfg); a->access_loaded=a->cfg.access; a->ac_view=AC_V_MAIN; }
    /* Wizard/file entry points return before the common page builder. They
     * still need the same Apply/Cancel baseline as an ordinary applet visit. */
    if(a->page==CP_ACCESS && !a->preferences && preferences_open(a)) {
        a->page=CP_HOME;
        snprintf(a->status,sizeof(a->status),_("Not enough memory to open settings. Close another program and try again."));
        build(a); return;
    }
    if (a->page == CP_ACCESS && (accwiz_requested || entry==CP_ACCESS_WIZARD)) { accwiz_requested=0; ac_wiz_open(a); return; }
    if (a->page == CP_ACCESS && acw_requested[0]) { char path[CFG_PATH_MAX]; memcpy(path,acw_requested,sizeof(path)); acw_requested[0]=0; ac_acw_open(a,path); return; }
    if (a->page == CP_DRIVERS) { a->detail_list = C_DRIVERS; a->detail_index = 0; }
    if (a->page == CP_DEVICES || a->page == CP_DRIVERS || a->page == CP_SYSTEM || a->page == CP_AUTOPLAY) refresh(a);
    if (a->page == CP_POWER) pw_open(a);
    if (a->page == CP_DEVICES || a->page == CP_DRIVERS || a->page == CP_SYSTEM || a->page == CP_AUTOPLAY || a->page == CP_ADDHW) refresh(a);
    if (a->page == CP_ADDHW) aw_start(a);
    if(!a->preferences && preferences_open(a)) {
        a->page=CP_HOME;
        snprintf(a->status,sizeof(a->status),_("Not enough memory to open settings. Close another program and try again."));
    }
    build(a);
}
void cp_soundfont_install(struct cp_app *a,const char *path)
{
    cp_open(a,CP_MULTIMEDIA);
    if(a->page!=CP_MULTIMEDIA)return;
    sf_open(a);sf_install_prompt(a,path);
}
int cp_wallpaper_set(struct cp_app *a, const char *path)
{
    if (!a || !path || !wallpaper_path(path) || strlen(path)>=sizeof(a->cfg.wallpaper)) return -EINVAL;
    static struct ciuki_settings current; static char out[CFG_TEXT_MAX];
    if (load_for_save(a,&current)) return -EIO;
    snprintf(current.wallpaper,sizeof(current.wallpaper),"%s",path);
    current.wallpaper_mode=a->cfg.wallpaper_mode;
    size_t n=cfg_format(&current,out,sizeof(out));
    if (save_settings(a,out,n)) {
        text(a,C_STATUS,_("The wallpaper could not be saved."));return -EIO;
    }
    snprintf(a->cfg.wallpaper,sizeof(a->cfg.wallpaper),"%s",path);
    a->preview_valid=0; sync(a);
    int r=a->host.apply ? a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0) : -EIO;
    text(a,C_STATUS,a->host.save_async ? _("Saving wallpaper...") : r ?
        _("Wallpaper saved. The desktop will apply it at its next start.") : _("Wallpaper saved and sent to the desktop."));
    return r;
}
void cp_assets_ready(struct cp_app *a)
{
    a->preview_valid=0;
    a->wall_count=a->host.wallpapers ? (unsigned)a->host.wallpapers(a->host.ctx,a->wall_names,CP_WALLPAPERS) : 0;
    if (a->wall_count>CP_WALLPAPERS) a->wall_count=0;
    if (cp_display_page(a->page) || a->page==CP_DEVICES || a->page==CP_DRIVERS || a->page==CP_SYSTEM) cp_open(a,a->page);
}
/* fx-animfluid round 3: the steps of cp_attach, timed (startup_us). */
static uint64_t attach_clock(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec;
}
/* fx-animfluid round 4: the loads of a start, one function each, so that a
 * deferred start (host.deferred_start, the Home page) runs them after its
 * first frame and every other start runs them, as before, ahead of the page.
 * Order: the icons the Home page shows (the only step the user sees), the
 * settings, the device inventory, the hardware profiles (which read the
 * boot-selected profile from the inventory), the sound scheme, the mixer. */
static void startup_load(struct cp_app *a, unsigned step)
{
    char status[sizeof(a->status)];
    switch (step) {
    case CP_START_ICONS:
        taxonomy_icons(a);
        break;
    case CP_START_SETTINGS: {
        /* The Home page shows no setting. A failed read reports on the page
         * that needs it (load() again at its opening), not over Home's count. */
        struct du_widget *line=a->startup_deferred && a->page==CP_HOME ? du_get(a->ui,C_STATUS) : NULL;
        load(a, &a->cfg);
        if (line) text(a,C_STATUS,a->status);
        /* The toolkit already follows the session's theme (desk_theme_poll at
         * the window's opening): the frame changes only when the profile's
         * effective theme is another one. */
        const char *theme=cfg_effective_theme(&a->cfg);
        if (!a->startup_deferred || strcmp(theme,du_theme_name())) du_theme_use(a->ui, theme);
        break; }
    case CP_START_INVENTORY:
        /* refresh() writes the inventory's status line; Home's line is its own count. */
        memcpy(status,a->status,sizeof(status));
        refresh(a); /* Boot-selected profile is part of the inventory snapshot. */
        if (a->startup_deferred && a->page==CP_HOME) memcpy(a->status,status,sizeof(status));
        break;
    case CP_START_HARDWARE:
        hw_load_state(a);
        break;
    case CP_START_SOUNDS:
        sound_defaults(&a->sounds);
        if (a->host.load_sounds) { size_t n = 0;
            if (!a->host.load_sounds(a->host.ctx, a->sound_text, sizeof(a->sound_text), &n))
                (void)sound_parse(&a->sounds, a->sound_text, n);
        }
        break;
    case CP_START_MIXER:
        a->mixer_ok = a->host.mixer && !a->host.mixer(a->host.ctx, &a->volume, &a->muted);
        break;
    }
}
int cp_startup_pending(const struct cp_app *a) { return a->startup_pending!=0; }
int cp_startup_step(struct cp_app *a)
{
    for (unsigned step=0;step<CP_START_STEPS;step++) if (a->startup_pending&(1u<<step)) {
        uint64_t mark=attach_clock();
        a->startup_pending&=~(1u<<step);
        startup_load(a,step);
        a->startup_deferred_us[step]=(uint32_t)((attach_clock()-mark)/1000u);
        break;
    }
    return a->startup_pending!=0;
}
/* Before any page but Home is built, and before a game's properties: what a
 * deferred start has not read yet is read now, as cp_attach did for them. */
static void startup_finish(struct cp_app *a)
{
    if (!a->startup_pending) return;
    a->startup_forced=1;
    while (cp_startup_step(a)) {}
}
int cp_attach(struct cp_app *a, struct du_ui *u, int page)
{
    a->ui = u;
    a->uninstall_selected=CP_PROGRAM_MAX;   /* no program selected on first opening */
    a->page=CP_HOME;
    uint64_t mark=attach_clock(), now;
#define ATTACH_STEP(k) do { now=attach_clock(); a->startup_us[k]=(uint32_t)((now-mark)/1000u); mark=now; } while (0)
    if (!a->cfg_loaded) cfg_defaults(&a->cfg); /* UI fallback; saves still require load() */
    a->startup_pending=0; a->startup_forced=0; memset(a->startup_deferred_us,0,sizeof(a->startup_deferred_us));
    a->startup_deferred=a->host.deferred_start && page==CP_HOME;
    if (a->startup_deferred) {
        /* The first frame of Home: the window, the categories and the applet
         * tiles, from tables in the program. Nothing is read for it. The
         * skin is the one the toolkit already selected for this session;
         * selecting it again clears its appearance, as the settings step's
         * du_theme_use did when it ran here. */
        a->startup_pending=(1u<<CP_START_STEPS)-1u;
        du_theme_use(u, du_theme_name());
        memset(a->startup_us,0,sizeof(a->startup_us)); mark=attach_clock();
    } else {
        startup_load(a,CP_START_SETTINGS);
        ATTACH_STEP(0);
        startup_load(a,CP_START_INVENTORY);
        ATTACH_STEP(1);
        startup_load(a,CP_START_HARDWARE);
        ATTACH_STEP(2);
        startup_load(a,CP_START_SOUNDS);
        ATTACH_STEP(3);
    }
    /* The wallpaper folder is listed by the assets job after the first
     * frame (cp_assets_ready); until then the host answers 0. */
    a->wall_count = a->host.wallpapers ? (unsigned)a->host.wallpapers(a->host.ctx, a->wall_names, CP_WALLPAPERS) : 0;
    if (a->wall_count > CP_WALLPAPERS) a->wall_count = 0;
    ATTACH_STEP(4);
    if (!a->startup_deferred) startup_load(a,CP_START_MIXER);
    ATTACH_STEP(5);
    u->event = event; u->paint = paint; u->user = a;
    cp_open(a, page);
    ATTACH_STEP(6);
#undef ATTACH_STEP
    return 0;
}
void cp_detach(struct cp_app *a) { accounts_wipe(a); certificates_secret_clear(a); ratings_close(a); cp_job_finish(&a->pointer_job); preferences_discard(a); du_timer_stop(a->ui,CP_T_SAVER); free(a->startup); a->startup=NULL; cp_preview_cancel(a); free(a->pack); a->pack=NULL; free(a->pack_root_models);a->pack_root_models=NULL; free(a->isa_choices); a->isa_choices=NULL; free(a->isa_choice_items); a->isa_choice_items=NULL; du_ta_free(&a->log); cp_fonts_close(a); if (a->display_session) cp_display_leave(a); cp_display_cancel(a); du_timer_stop(a->ui, CP_MODE_TIMER); desk_image_free(&a->image); }

/* WM_SETTINGCHANGE equivalent: one pending refresh, adopted only when the
 * sheet is safe to rebuild. A broadcast must never discard a local draft. */
void cp_settings_changed(struct cp_app *a)
{
    a->settings_refresh_pending=1;
}
static void settings_refresh(struct cp_app *a)
{
    if(!a->settings_refresh_pending || a->building || !a->ui || a->ui->capture>=0 || a->ui->dialog.kind ||
       a->ui->popup_count || a->ui->combo_open || a->quit || a->close_pending || a->navigation_pending ||
       a->display_write || a->mode_state || a->regional_saving || a->dt_saving || a->network_saving ||
       (a->preferences && a->preferences->writing) || preferences_dirty(a) ||
       (cp_display_page(a->page) && (a->display_dirty || a->display_preview ||
        (cp_display_selected_mode(a) && cp_display_selected_mode(a)!=a->display_original_mode))) ||
       (a->page==CP_REGIONAL && regional_dirty(a)) ||
       (a->page==CP_DATETIME && dt_dirty(a)) ||
       (a->page==CP_INTERNET && internet_dirty(a)) ||
       (a->page==CP_NETWORK && network_dirty(a)) ||
       a->game_open || a->user_busy || a->account_busy || a->setup_busy || a->remove_busy || a->pack_busy ||
       a->menu_busy || a->sf_busy || a->network_busy || a->pointer_job.started || a->codec_busy ||
       a->dun_busy || a->np_busy || a->mm_busy || a->provider_busy || a->cert_busy ||
       a->game_busy || a->joystick_busy || a->joystick_save_pending || a->joystick_calibrating) return;
    /* Task pages own their drafts and explicit operations. A desktop.cfg
     * broadcast only changes the toolkit theme there, not their inventory. */
    static struct ciuki_settings current;
    if(load(a,&current)) return; /* retain the notification for a later retry */
    static struct cp_internet_options internet_current;
    if(a->page==CP_INTERNET && a->host.internet_load && a->host.internet_load(a->host.ctx,&internet_current)) return;
    a->settings_refresh_pending=0;
    a->cfg=current;
    if(a->page==CP_INTERNET && a->host.internet_load) a->internet=a->internet_original=internet_current;
    if(a->page==CP_NETWORK) a->network_loaded=0;
    if(a->page==CP_MULTIMEDIA && a->sf_active) sf_submit(a,CP_SF_CATALOG,NULL);
    if(a->preferences) {
        if(a->page==CP_POWER) {
            (void)pp_load(&a->pw_cfg,current.extra); pw_machine_load(a);
            a->secure_resume=desk_secure_pref(current.extra,DESK_SECURE_RESUME);
        }
        if(a->page==CP_SOUNDS) {
            if(a->host.load_sounds) { size_t n=0;
                if(!a->host.load_sounds(a->host.ctx,a->sound_text,sizeof(a->sound_text),&n))
                    (void)sound_parse(&a->sounds,a->sound_text,n);
            }
            if(a->host.mixer) a->mixer_ok=!a->host.mixer(a->host.ctx,&a->volume,&a->muted);
        }
        a->access_loaded=current.access;
        preferences_snapshot(a);
    }
    if(a->page==CP_REGIONAL) {
        a->regional_edit=current.regional;
        int language=cim_cfg_language(current.extra,strlen(current.extra));
        a->regional_language=a->regional_language_saved=language>=0 ? language : ciuki_intl_language();
    }
    if(a->page==CP_DATETIME) { a->dt_clock_24h_saved=current.clock_24h; a->dt_clock_seconds_saved=current.clock_seconds; }
    if(cp_display_page(a->page)) {
        a->display_original=current; a->preview_valid=0;
        a->display_original_sounds=a->sounds;
    }
    du_theme_use(a->ui,cfg_effective_theme(&current));
    if(current.appearance_set) desk_appearance_apply(&current.appearance);
    /* Task pages contain typed names/passwords and action selections. Only
     * settings sheets are reconstructed, retaining their current tab. */
    if(a->preferences || cp_display_page(a->page) || a->page==CP_REGIONAL || a->page==CP_DATETIME || a->page==CP_INTERNET || a->page==CP_NETWORK) build(a);
    else a->ui->dirty=1;
}

void cp_device_refresh(struct cp_app *a)
{
    if (a->ui->capture>=0 || a->ui->dialog.kind) { a->device_refresh_pending=1; return; }
    a->device_refresh_pending=0;
    if (a->page==CP_MOUSE || a->page==CP_MULTIMEDIA) build(a);
}
