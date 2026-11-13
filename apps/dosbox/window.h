/* G17 DOS window controls. Uses the existing desktop theme and primitives.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_WINDOW_H
#define CIUKI_DOSBOX_WINDOW_H
#include "../../sdk/libciuki/intl_runtime.h"   /* D_() */
#include "dosmode.h"
#include "dosmode_wizard.h"
#include "fit.h"
#include "../libdeskui/deskui.h"
#include <stddef.h>

#define DOSBOX_TOOLBAR 28
#define DOSBOX_VIEW_HEIGHT (480-DOSBOX_TOOLBAR)
#define DOSBOX_PROFILE_KEYS (DOSBOX_KEYS_MAX*4u)
enum dosbox_action { DB_NONE, DB_MARK, DB_COPY, DB_PASTE, DB_FULLSCREEN, DB_APPLY, DB_CANCEL_MARK, DB_EXPORT_PIF, DB_VIEW,
                     DB_OFFER_SETUP, DB_OFFER_RUN };
struct dosbox_window {
    struct dosbox_profile profile, draft;
    int properties, page, field, dirty, mouse_x, mouse_y, pressed, shift;
    int font_menu, font_choice, hover;
    int marking, selecting, selected, x0, y0, x1, y1;
    unsigned columns, rows, scroll_x, scroll_y;
    unsigned base_zoom, base_font, base_screen;
    int base_valid; /* configured defaults remain distinct from the active remembered view */
    int ctrl, alt;          /* fx-pif: modifiers for the Shortcut key box */
    int standalone;         /* fx-pif: the sheet alone (Files' Properties), no toolbar */
    char notice[128];
    /* fx-dosmode: Program > Advanced (Advanced Program Settings). The
     * dialog edits a draft; its OK keeps it for the sheet's OK/Apply. */
    struct dosbox_dosmode dosmode_draft;
    unsigned disable_vme_draft;
    int advanced, advanced_field, advanced_focus;
    /* fx-bc-dos2: Advanced "Suggest CiukiDOS mode as necessary", the
     * Configuration dialog (wizard_*: its options, focus and choices over
     * the machine's lines) and the launch-time suggestion (offer). */
    unsigned suggest_draft;
    int wizard, wizard_field, offer, offer_field;
    uint32_t wizard_selected, offer_realmode;
    struct dosbox_machine machine;
    /* The machine's options are read when a dialog first needs them, not at
     * every DOS Box start (dosbox.c sets the scan; host tests fill machine). */
    void (*machine_scan)(struct dosbox_machine *);
    int machine_ready;
};
/* kind: the control; row/col/cols: its place on the page (cols equal
 * columns per row); values: stored values of a combo (else its index). */
enum { DB_KIND_TEXT, DB_KIND_COMBO, DB_KIND_CHECK, DB_KIND_SLIDER, DB_KIND_HOTKEY, DB_KIND_BIT, DB_KIND_BUTTON,
       DB_KIND_INFO, DB_KIND_LABEL };
struct dosbox_field {
    const char *name; unsigned page, offset, maximum; const char *const *choices;
    unsigned kind, row, col, cols; const uint32_t *values;
};
static const char *const db_zoom[]={N_("Fit"),"100%","125%"};
static const char *const db_memory[]={N_("Automatic (paged)"),N_("Locked (compatibility)")};
/* fx-dosfull: Screen "Usage", indexed by DOSBOX_SCREEN_* (program.h). */
static const char *const db_screen[]={N_("Window"),N_("Full screen"),N_("Exclusive full screen"),N_("Full screen for graphics")};
/* fx-pif: Program "Run", Font and the Memory page choices (program.h values). */
static const char *const db_run[]={N_("Normal window"),N_("Minimized"),N_("Maximized")};
static const char *const db_com[]={N_("Default"),N_("Null port"),N_("Disabled"),N_("Physical COM at 3F8h"),N_("Physical COM at 2F8h"),N_("Physical COM at 3E8h"),N_("Physical COM at 2E8h"),
    N_("System COM1"),N_("System COM2"),N_("System COM3"),N_("System COM4"),N_("System COM5"),N_("System COM6"),N_("System COM7"),N_("System COM8")};
static const char *const db_fonts[]={N_("VGA raster (the program's own)"),N_("TrueType: Liberation Mono")};
static const char *const db_conventional[]={N_("Auto"),"160","200","240","280","320","360","400","440","480","520","560","600"};
static const char *const db_ems[]={N_("Auto"),N_("None"),"1024","2048","4096","8192","16384"};
static const char *const db_dpmi[]={N_("Auto"),"1024","2048","4096","8192","16384"};
static const char *const db_environment[]={N_("Auto"),"256","512","1024","2048","4096"};
/* Marked tables (N_) are translated where they are drawn. */
static inline const char *db_tr(const char *s) { return D_("dosbox", s); }
#define DB_ON(name,page,member,max,choices,kind,row,col,cols,values) \
    {name,page,offsetof(struct dosbox_profile,member),max,choices,kind,row,col,cols,values}
#define DB_TEXT(name,page,member,max,row) DB_ON(name,page,member,max,NULL,DB_KIND_TEXT,row,0,1,NULL)
#define DB_COMBO(name,page,member,choices,row) \
    DB_ON(name,page,member,sizeof(choices)/sizeof(*choices)-1,choices,DB_KIND_COMBO,row,0,1,NULL)
#define DB_VALUES(name,page,member,choices,values,row) \
    DB_ON(name,page,member,sizeof(choices)/sizeof(*choices)-1,choices,DB_KIND_COMBO,row,0,1,values)
#define DB_CHECK(name,page,member,row,col,cols) DB_ON(name,page,member,1,NULL,DB_KIND_CHECK,row,col,cols,NULL)
#define DB_KEY(name,bit,row,col) DB_ON(name,4,windows_keys,bit,NULL,DB_KIND_BIT,row,col,3,NULL)
static const struct dosbox_field db_fields[]={
    DB_TEXT(N_("Command line"),0,command,96,0),
    DB_TEXT(N_("Working directory"),0,directory,93,1),
    DB_TEXT(N_("Batch file"),0,batch,96,2),
    DB_ON(N_("Shortcut key"),0,hotkey,0,NULL,DB_KIND_HOTKEY,3,0,1,NULL),
    DB_COMBO(N_("Run"),0,run,db_run,4),
    DB_CHECK(N_("Close on exit"),0,close_on_exit,5,0,1),
    DB_CHECK(N_("Prevent MS-DOS-based programs from detecting Windows"),0,hide_windows,6,0,1),
    DB_ON(N_("Write .PIF file"),0,magic,0,NULL,DB_KIND_BUTTON,7,0,1,NULL),
    DB_COMBO(N_("Font size"),1,zoom,db_zoom,0),
    DB_COMBO(N_("Font"),1,font,db_fonts,1),
    DB_VALUES(N_("Conventional memory (KB)"),2,conventional,db_conventional,dosbox_conventional_choices,0),
    DB_VALUES(N_("Expanded (EMS) memory (KB)"),2,ems,db_ems,dosbox_ems_choices,1),
    DB_VALUES(N_("Extended (XMS) memory (KB)"),2,xms,db_ems,dosbox_xms_choices,2),
    DB_VALUES(N_("MS-DOS protected-mode (DPMI) (KB)"),2,dpmi,db_dpmi,dosbox_dpmi_choices,3),
    DB_COMBO(N_("XMS / EMS / DPMI pool"),2,memory,db_memory,4),
    DB_VALUES(N_("Initial environment (bytes)"),2,environment,db_environment,dosbox_environment_choices,5),
    DB_CHECK(N_("Uses HMA"),2,use_hma,6,0,1),
    DB_CHECK(N_("Protected"),2,protect,7,0,1),
    DB_COMBO(N_("Usage"),3,screen,db_screen,0),
    DB_CHECK(N_("Display toolbar"),3,toolbar,1,0,1),
    DB_CHECK(N_("Restore settings on startup"),3,restore_settings,2,0,1),
    DB_CHECK(N_("Fast ROM emulation"),3,fast_rom,3,0,1),
    DB_CHECK(N_("Dynamic video memory allocation"),3,dynamic_video,4,0,1),
    DB_CHECK(N_("Continue in background"),4,background,0,0,2),
    DB_CHECK(N_("Allow screen saver"),4,screen_saver,0,1,2),
    DB_CHECK("QuickEdit",4,quickedit,1,0,2),
    DB_CHECK(N_("Exclusive mode (mouse)"),4,mouse_exclusive,1,1,2),
    DB_CHECK(N_("Allow fast pasting"),4,fast_paste,2,0,2),
    DB_CHECK(N_("Warn if still active"),4,warn,2,1,2),
    DB_ON(N_("Idle sensitivity (0-100)"),4,idle,100,NULL,DB_KIND_SLIDER,3,0,1,NULL),
    DB_ON(N_("Windows shortcut keys (cleared: the program gets the key)"),4,magic,0,NULL,DB_KIND_LABEL,4,0,1,NULL),
    DB_KEY("Alt+Tab",CIUKI_DOSVM_KEY_ALT_TAB,5,0),
    DB_KEY("Ctrl+Esc",CIUKI_DOSVM_KEY_CTRL_ESC,5,1),
    DB_KEY("Alt+PrtSc",CIUKI_DOSVM_KEY_ALT_PRTSC,5,2),
    DB_KEY("Alt+Space",CIUKI_DOSVM_KEY_ALT_SPACE,6,0),
    DB_KEY("Alt+Esc",CIUKI_DOSVM_KEY_ALT_ESC,6,1),
    DB_KEY("PrtSc",CIUKI_DOSVM_KEY_PRTSC,6,2),
    DB_KEY("Alt+Enter",CIUKI_DOSVM_KEY_ALT_ENTER,7,0),
    DB_COMBO(N_("COM1 modem / serial"),5,com[0],db_com,0),
    DB_COMBO(N_("COM2 modem / serial"),5,com[1],db_com,1),
    DB_COMBO(N_("COM3 modem / serial"),5,com[2],db_com,2),
    DB_COMBO(N_("COM4 modem / serial"),5,com[3],db_com,3),
};
#undef DB_KEY
#undef DB_CHECK
#undef DB_VALUES
#undef DB_COMBO
#undef DB_TEXT
#undef DB_ON
#define DB_FIELD_COUNT (sizeof(db_fields)/sizeof(*db_fields))
static const char *const db_pages[]={N_("Program"),N_("Font"),N_("Memory"),N_("Screen"),N_("Misc"),N_("Ports")};
static inline int db_kind(unsigned i) { return (int)db_fields[i].kind; }
static inline int db_text_field(unsigned i) { return db_kind(i)==DB_KIND_TEXT; }
/* Fields that take the focus (labels and fixed information do not). */
static inline int db_focusable(unsigned i) { return db_kind(i)!=DB_KIND_INFO && db_kind(i)!=DB_KIND_LABEL; }
/* Toolbar (Windows 98 MS-DOS Prompt order): the font size combo, then icon
 * buttons Mark, Copy, Paste | Full screen | Properties, Background, Font.
 * Ids keep the earlier eight-slot numbering; id 6 is the combo. */
enum { DB_TOOL_MARK, DB_TOOL_COPY, DB_TOOL_PASTE, DB_TOOL_FULL, DB_TOOL_PROPS, DB_TOOL_BACKGROUND, DB_TOOL_ZOOM, DB_TOOL_FONT, DB_TOOLS };
struct db_tool { int x, w; const char *icon, *glyph, *tip; };
static const struct db_tool db_tools[DB_TOOLS]={
    {112,24,"edit-select-all","M",N_("Mark text")},
    {136,24,"edit-copy","C",N_("Copy")},
    {160,24,"edit-paste","P",N_("Paste")},
    {192,24,"view-fullscreen","F",N_("Full screen")},
    {224,24,"document-properties","Pr",N_("Properties")},   /* l10n-ignore */
    {248,24,"preferences-desktop-wallpaper","B",N_("Background")},
    {4,100,NULL,NULL,N_("Font size")},
    {272,24,"preferences-desktop-font","A",N_("Font settings")},
};
#define DB_COMBO_ITEM 22
static inline int db_tool_at(int x, int y)
{
    if (y<0 || y>=DOSBOX_TOOLBAR) return -1;
    for (int i=0;i<DB_TOOLS;i++) if (x>=db_tools[i].x && x<db_tools[i].x+db_tools[i].w) return i;
    return -1;
}
static inline int db_font_menu_item(int x, int y)
{
    if (x<db_tools[DB_TOOL_ZOOM].x || x>=db_tools[DB_TOOL_ZOOM].x+db_tools[DB_TOOL_ZOOM].w ||
        y<DOSBOX_TOOLBAR || y>=DOSBOX_TOOLBAR+3*DB_COMBO_ITEM) return -1;
    return (y-DOSBOX_TOOLBAR)/DB_COMBO_ITEM;
}
/* Properties sheet geometry shared by painting and hit-testing. */
#define DB_SX 40
#define DB_SY 36
#define DB_SW 560
#define DB_SH 404
#define DB_TAB_X (DB_SX+10)
#define DB_TAB_Y (DB_SY+26)
#define DB_TAB_W 80
#define DB_TAB_H 20
#define DB_PAGE_X (DB_SX+8)
#define DB_PAGE_Y (DB_TAB_Y+DB_TAB_H-1)
#define DB_PAGE_W (DB_SW-16)
#define DB_PAGE_H (DB_SY+DB_SH-44-DB_PAGE_Y)
#define DB_BUTTON_Y (DB_SY+DB_SH-34)
#define DB_BUTTON_W 75
#define DB_BUTTON_H 23
#define DB_ROW_H 28
#define DB_HELP_H 58      /* help text and notice at the page's foot */
static inline struct du_rect db_button_rect(int n)
{ return (struct du_rect){DB_SX+DB_SW-10-(3-n)*DB_BUTTON_W-(2-n)*6,DB_BUTTON_Y,DB_BUTTON_W,DB_BUTTON_H}; }
static inline struct du_rect db_row(unsigned field)
{
    const struct dosbox_field *f=&db_fields[field];
    int w=(DB_PAGE_W-16)/(int)f->cols;
    return (struct du_rect){DB_PAGE_X+8+w*(int)f->col,DB_PAGE_Y+12+(int)f->row*DB_ROW_H,w,22};
}
static inline struct du_rect db_control(unsigned field)
{
    struct du_rect r=db_row(field);
    switch (db_kind(field)) {
    case DB_KIND_TEXT: case DB_KIND_HOTKEY: return (struct du_rect){r.x+232,r.y,r.w-240,22};
    case DB_KIND_COMBO: return (struct du_rect){r.x+232,r.y,260,22};
    case DB_KIND_SLIDER: return (struct du_rect){r.x+232,r.y,200,22};
    case DB_KIND_BUTTON: return (struct du_rect){r.x+8,r.y-1,140,DB_BUTTON_H};
    case DB_KIND_LABEL: return (struct du_rect){r.x+8,r.y,0,0};
    default: return (struct du_rect){r.x+8,r.y+4,13,13};
    }
}
static inline int db_in(struct du_rect r, int x, int y)
{ return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h; }

static inline uint32_t *db_value(struct dosbox_profile *p, unsigned i)
{ return (uint32_t *)((unsigned char *)p+db_fields[i].offset); }
static inline char *db_text(struct dosbox_profile *p, unsigned i)
{ return (char *)p+db_fields[i].offset; }
/* The choice a combo shows: its value's index, or the value itself. */
static inline unsigned db_choice(struct dosbox_profile *p, unsigned i)
{
    const struct dosbox_field *f=&db_fields[i];
    if (!f->values) return *db_value(p,i)<=f->maximum ? *db_value(p,i) : 0;
    int k=dosbox_choice(f->values,f->maximum+1,*db_value(p,i));
    return k<0 ? 0u : (unsigned)k;
}
static inline void db_choose(struct dosbox_profile *p, unsigned i, unsigned choice)
{ *db_value(p,i)=db_fields[i].values ? db_fields[i].values[choice] : choice; }
/* A check box's state: its flag, or the bit of the shortcut key mask. */
static inline int db_checked(struct dosbox_profile *p, unsigned i)
{ return db_kind(i)==DB_KIND_BIT ? (*db_value(p,i)&db_fields[i].maximum)!=0 : db_kind(i)==DB_KIND_INFO ? 1 : *db_value(p,i)!=0; }
/* Advance a choice control by one step (dir -1 back). Text, the shortcut key,
 * buttons, labels and fixed information are not stepped. */
static inline void db_step(struct dosbox_profile *p, unsigned i, int dir)
{
    uint32_t *n=db_value(p,i), max=db_fields[i].maximum;
    switch (db_kind(i)) {
    case DB_KIND_COMBO: {
        unsigned k=db_choice(p,i);
        db_choose(p,i,dir<0 ? (k ? k-1 : max) : (k+1)%(max+1));
        break;
    }
    case DB_KIND_CHECK: *n=!*n; break;
    case DB_KIND_BIT: *n^=max; break;
    case DB_KIND_SLIDER: *n=dir<0 ? (*n ? *n-1 : max) : (*n+1)%(max+1); break;
    default: break;
    }
}
static inline void db_notice(struct dosbox_window *w, const char *text)
{ snprintf(w->notice,sizeof(w->notice),"%s",text); w->dirty=1; }
static inline void db_properties(struct dosbox_window *w)
{
    w->draft=w->profile; w->properties=1; w->page=0; w->field=0; w->dirty=1;
    w->notice[0]=0; w->advanced=w->advanced_focus=0;
}
static inline void db_page(struct dosbox_window *w, int page)
{
    w->page=(page+6)%6; w->advanced_focus=0;
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) if ((int)db_fields[i].page==w->page && db_focusable(i)) { w->field=(int)i; break; }
    w->dirty=1;
}
static inline void db_restore_view(struct dosbox_window *w)
{
    w->base_zoom=w->profile.zoom;w->base_font=w->profile.font;w->base_screen=w->profile.screen;w->base_valid=1;
    dosbox_profile_view_restore(&w->profile,&w->scroll_x,&w->scroll_y);
}
static inline int db_remember_view(struct dosbox_window *w)
{
    if(!w->profile.restore_settings)return 0;
    int e=dosbox_profile_view_save(&w->profile,w->scroll_x,w->scroll_y);
    if(!e){
        w->profile.saved_zoom=w->profile.zoom;w->profile.saved_font=w->profile.font;
        w->profile.saved_screen=w->profile.screen;w->profile.saved_view=1;
        w->profile.scroll_x=w->scroll_x;w->profile.scroll_y=w->scroll_y;
        w->draft.saved_zoom=w->profile.saved_zoom;w->draft.saved_font=w->profile.saved_font;
        w->draft.saved_screen=w->profile.saved_screen;w->draft.saved_view=1;
        w->draft.scroll_x=w->scroll_x;w->draft.scroll_y=w->scroll_y;
    }
    return e;
}
static inline void db_placement(struct dosbox_window *w,const struct ciuki_desktop_placement *p)
{
    if(!w->profile.restore_settings || w->standalone)return;
    w->profile.placement=w->draft.placement=*p;
    w->profile.placement_valid=w->draft.placement_valid=1;
}
static inline int db_save_profile(const struct dosbox_window *w)
{
    struct dosbox_profile *p=malloc(sizeof(*p));
    if(!p){errno=ENOMEM;return -1;}*p=w->profile;
    if(w->base_valid){p->zoom=w->base_zoom;p->font=w->base_font;p->screen=w->base_screen;}
    int e=dosbox_profile_save(p);free(p);return e;
}
static inline int db_apply(struct dosbox_window *w, int close_sheet)
{
    struct dosbox_profile *p=malloc(sizeof(*p));
    if(!p){db_notice(w,D_("dosbox", N_("Not enough memory to save properties.")));return DB_NONE;}*p=w->draft;
    if(w->base_valid){
        if(p->zoom==w->profile.zoom)p->zoom=w->base_zoom;else p->saved_view=0;
        if(p->font==w->profile.font)p->font=w->base_font;else p->saved_view=0;
        if(p->screen==w->profile.screen)p->screen=w->base_screen;else p->saved_view=0;
    }else if(p->zoom!=w->profile.zoom || p->font!=w->profile.font || p->screen!=w->profile.screen)p->saved_view=0;
    if (dosbox_profile_save(p)) { free(p);db_notice(w,D_("dosbox", N_("Cannot save properties. Check command, paths and available disk space."))); return DB_NONE; }
    w->base_zoom=p->zoom;w->base_font=p->font;w->base_screen=p->screen;w->base_valid=1;
    w->draft.saved_view=p->saved_view;free(p);
    w->profile=w->draft; w->properties=!close_sheet; w->dirty=1;
    dosbox_profile_view_clamp(&w->profile,&w->scroll_x,&w->scroll_y);
    db_notice(w,D_("dosbox", N_("Saved. Command, folder, batch and memory changes apply on the next launch.")));
    return DB_APPLY;
}
/* ---- fx-dosmode: Advanced Program Settings ------------------------------
 * Windows 98 Program tab > Advanced (Resource Kit ch. 25 wrkc25_3.htm; the
 * Windows 95 help "Advanced program properties sheet"): Suggest MS-DOS mode
 * as necessary, MS-DOS mode, Warn before entering MS-DOS mode, Use current /
 * Specify a new MS-DOS configuration, the two files and Configuration...
 * (fx-bc-dos2). Prevent-detection is on the Program page. */
enum { DB_ADV_SUGGEST, DB_ADV_MODE, DB_ADV_WARN, DB_ADV_CURRENT, DB_ADV_CUSTOM, DB_ADV_CONFIG, DB_ADV_AUTOEXEC,
       DB_ADV_WIZARD, DB_ADV_VME, DB_ADV_OK, DB_ADV_CANCEL, DB_ADV_FIELDS };
#define DB_ADV_X (DB_SX+20)
#define DB_ADV_Y (DB_SY+14)
#define DB_ADV_W 520
#define DB_ADV_H 410
#define DB_ADV_LINE 14
static inline struct du_rect db_advanced_button(void)
{ return (struct du_rect){DB_PAGE_X+DB_PAGE_W-118,DB_PAGE_Y+12+7*DB_ROW_H-1,100,DB_BUTTON_H}; }
static inline struct du_rect db_adv_rect(int field)
{
    switch (field) {
    case DB_ADV_SUGGEST: return (struct du_rect){DB_ADV_X+16,DB_ADV_Y+28,DB_ADV_W-32,18};
    case DB_ADV_MODE: return (struct du_rect){DB_ADV_X+16,DB_ADV_Y+48,DB_ADV_W-32,18};
    case DB_ADV_WARN: return (struct du_rect){DB_ADV_X+40,DB_ADV_Y+68,DB_ADV_W-56,18};
    case DB_ADV_CURRENT: return (struct du_rect){DB_ADV_X+40,DB_ADV_Y+88,DB_ADV_W-56,18};
    case DB_ADV_CUSTOM: return (struct du_rect){DB_ADV_X+40,DB_ADV_Y+106,DB_ADV_W-56,18};
    case DB_ADV_CONFIG: return (struct du_rect){DB_ADV_X+40,DB_ADV_Y+144,DB_ADV_W-56,72};
    case DB_ADV_AUTOEXEC: return (struct du_rect){DB_ADV_X+40,DB_ADV_Y+238,DB_ADV_W-56,72};
    case DB_ADV_WIZARD: return (struct du_rect){DB_ADV_X+DB_ADV_W-16-130,DB_ADV_Y+316,130,DB_BUTTON_H};
    case DB_ADV_VME: return (struct du_rect){DB_ADV_X+16,DB_ADV_Y+346,DB_ADV_W-32,18};
    case DB_ADV_OK: return (struct du_rect){DB_ADV_X+DB_ADV_W-10-2*DB_BUTTON_W-6,DB_ADV_Y+DB_ADV_H-32,DB_BUTTON_W,DB_BUTTON_H};
    default: return (struct du_rect){DB_ADV_X+DB_ADV_W-10-DB_BUTTON_W,DB_ADV_Y+DB_ADV_H-32,DB_BUTTON_W,DB_BUTTON_H};
    }
}
/* Windows greys the choices below an unchecked MS-DOS mode, the files and
 * Configuration below "Use current MS-DOS configuration", and Suggest while
 * the program already runs in MS-DOS mode. The DOS prompt has no MS-DOS
 * mode of its own (Restart in MS-DOS mode is). */
static inline int db_adv_enabled(const struct dosbox_window *w, int field)
{
    const struct dosbox_dosmode *m=&w->dosmode_draft;
    if (field==DB_ADV_MODE) return m->key[0]!='@';
    if (field==DB_ADV_SUGGEST) return m->key[0]!='@' && !m->enabled;
    if (field>=DB_ADV_WARN && field<=DB_ADV_CUSTOM) return (int)m->enabled;
    if (field==DB_ADV_CONFIG || field==DB_ADV_AUTOEXEC || field==DB_ADV_WIZARD) return m->enabled && m->custom;
    return 1;
}
static inline char *db_adv_text(struct dosbox_window *w, int field)
{ return field==DB_ADV_CONFIG ? w->dosmode_draft.config : w->dosmode_draft.autoexec; }
static inline void db_advanced_open(struct dosbox_window *w)
{
    if (w->draft.dosmode.magic!=DOSBOX_DOSMODE_MAGIC) dosbox_dosmode_default(&w->draft.dosmode,w->draft.key);
    w->dosmode_draft=w->draft.dosmode; snprintf(w->dosmode_draft.key,sizeof(w->dosmode_draft.key),"%s",w->draft.key);
    w->disable_vme_draft=w->draft.disable_vme; w->suggest_draft=w->draft.suggest; w->wizard=0;
    w->advanced=1; w->advanced_field=db_adv_enabled(w,DB_ADV_MODE) ? DB_ADV_MODE : DB_ADV_CANCEL;
    w->advanced_focus=0; w->notice[0]=0; w->dirty=1;
}
/* OK validates the actual startup text; the draft waits for sheet OK/Apply. */
static inline void db_advanced_ok(struct dosbox_window *w)
{
    struct dosbox_dosmode *m=&w->dosmode_draft;
    int config=dosbox_dosmode_text_error(m->config,DOSBOX_DOSMODE_CONFIG_LINE), autoexec=dosbox_dosmode_text_error(m->autoexec,DOSBOX_COMMAND_MAX);
    char text[128];
    if (config || autoexec) {
        snprintf(text,sizeof(text),config ? D_("dosbox", N_("CONFIG.SYS line %d is too long or past line %u.")) : D_("dosbox", N_("AUTOEXEC.BAT line %d is too long or past line %u.")),config ? config : autoexec,DOSBOX_DOSMODE_LINES);
        db_notice(w,text); return;
    }
    if (!dosbox_dosmode_valid(m)) { db_notice(w,D_("dosbox", N_("These CiukiDOS mode settings are not valid."))); return; }
    w->draft.dosmode=*m; w->draft.disable_vme=w->disable_vme_draft; w->draft.suggest=w->suggest_draft; w->advanced=0;
    db_notice(w,D_("dosbox", N_("CiukiDOS mode settings are saved with OK or Apply.")));
}
/* A character or line break that keeps the text valid; refused otherwise. */
static inline void db_adv_type(struct dosbox_window *w, int field, char ch)
{
    char *s=db_adv_text(w,field); size_t n=strlen(s);
    if (n+1>=DOSBOX_DOSMODE_TEXT) return;
    s[n]=ch; s[n+1]=0;
    if (dosbox_dosmode_text_error(s,field==DB_ADV_CONFIG ? DOSBOX_DOSMODE_CONFIG_LINE : DOSBOX_COMMAND_MAX)) s[n]=0;
    w->dirty=1;
}
/* ---- fx-bc-dos2: Configuration... (the option wizard) ------------------- */
#define DB_WIZ_X (DB_ADV_X+36)
#define DB_WIZ_Y (DB_ADV_Y+52)
#define DB_WIZ_W (DB_ADV_W-72)
#define DB_WIZ_H 312
enum { DB_WIZ_OK=DW_OPTIONS, DB_WIZ_CANCEL, DB_WIZ_FIELDS };
static inline struct du_rect db_wiz_rect(int field)
{
    if (field<DW_OPTIONS) return (struct du_rect){DB_WIZ_X+16,DB_WIZ_Y+52+field*24,DB_WIZ_W-32,18};
    return (struct du_rect){DB_WIZ_X+DB_WIZ_W-10-(field==DB_WIZ_OK ? 2 : 1)*DB_BUTTON_W-(field==DB_WIZ_OK ? 6 : 0),
                            DB_WIZ_Y+DB_WIZ_H-32,DB_BUTTON_W,DB_BUTTON_H};
}
static inline int db_wiz_enabled(const struct dosbox_window *w,int field)
{ return field>=DW_OPTIONS || (w->machine.available&(1u<<field)); }
static inline void db_machine(struct dosbox_window *w)
{
    if (!w->machine_ready && w->machine_scan) w->machine_scan(&w->machine);
    w->machine_ready=1;
}
static inline void db_wizard_open(struct dosbox_window *w)
{
    db_machine(w);
    w->wizard=1; w->wizard_selected=dosbox_wizard_state(&w->dosmode_draft,&w->machine);
    w->wizard_field=DB_WIZ_CANCEL;
    for (int f=0;f<DW_OPTIONS;f++) if (db_wiz_enabled(w,f)) { w->wizard_field=f; break; }
    w->notice[0]=0; w->dirty=1;
}
static inline void db_wizard_ok(struct dosbox_window *w)
{
    if (dosbox_wizard_apply(&w->dosmode_draft,&w->machine,w->wizard_selected)) {
        db_notice(w,D_("dosbox", N_("These options do not fit CONFIG.SYS and AUTOEXEC.BAT for CiukiDOS mode."))); return;
    }
    uint32_t realmode=0;
    for (unsigned o=0;o<DW_OPTIONS;o++) if (w->wizard_selected&(1u<<o)) realmode|=dosbox_wizard_options[o].rmopt;
    w->draft.realmode=realmode; w->wizard=0; w->dirty=1;
}
static inline int db_wizard_input(struct dosbox_window *w,const struct ciuki_input_event *e)
{
    int field=w->wizard_field;
    if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value) {
        for (int f=0;f<DB_WIZ_FIELDS;f++) {
            if (!db_in(db_wiz_rect(f),w->mouse_x,w->mouse_y) || !db_wiz_enabled(w,f)) continue;
            w->wizard_field=f; w->dirty=1;
            if (f==DB_WIZ_OK) db_wizard_ok(w);
            else if (f==DB_WIZ_CANCEL) w->wizard=0;
            else w->wizard_selected^=1u<<f;
            break;
        }
    } else if (e->type==CIUKI_INPUT_KEY && e->value) {
        if (e->code==CIUKI_KEY_ESCAPE) { w->wizard=0; w->dirty=1; }
        else if (e->code==CIUKI_KEY_TAB || e->code==CIUKI_KEY_DOWN || e->code==CIUKI_KEY_UP) {
            int back=e->code==CIUKI_KEY_UP || (e->code==CIUKI_KEY_TAB && w->shift), f=field;
            do { f=(f+(back ? DB_WIZ_FIELDS-1 : 1))%DB_WIZ_FIELDS; } while (!db_wiz_enabled(w,f));
            w->wizard_field=f; w->dirty=1;
        } else if (e->code==CIUKI_KEY_SPACE && field<DW_OPTIONS) { w->wizard_selected^=1u<<field; w->dirty=1; }
        else if (e->code==CIUKI_KEY_ENTER || e->code==CIUKI_KEY_SPACE) {
            if (field==DB_WIZ_CANCEL) { w->wizard=0; w->dirty=1; } else db_wizard_ok(w);
        }
    }
    return 1;
}
static inline void db_adv_toggle(struct dosbox_window *w, int field)
{
    struct dosbox_dosmode *m=&w->dosmode_draft;
    if (!db_adv_enabled(w,field)) return;
    if (field==DB_ADV_MODE) m->enabled=!m->enabled;
    else if (field==DB_ADV_SUGGEST) w->suggest_draft=!w->suggest_draft;
    else if (field==DB_ADV_WARN) m->warn=!m->warn;
    else if (field==DB_ADV_CURRENT) m->custom=0;
    else if (field==DB_ADV_CUSTOM) m->custom=1;
    else if (field==DB_ADV_VME) w->disable_vme_draft=!w->disable_vme_draft;
    else if (field==DB_ADV_WIZARD) db_wizard_open(w);
    w->dirty=1;
}
static inline int db_adv_choice(int field)
{ return field<DB_ADV_CONFIG || field==DB_ADV_VME || field==DB_ADV_WIZARD; }
static inline int db_advanced_input(struct dosbox_window *w, const struct ciuki_input_event *e)
{
    if (w->wizard) return db_wizard_input(w,e);
    int field=w->advanced_field;
    if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value) {
        for (int f=0;f<DB_ADV_FIELDS;f++) {
            if (!db_in(db_adv_rect(f),w->mouse_x,w->mouse_y) || !db_adv_enabled(w,f)) continue;
            w->advanced_field=f; w->dirty=1;
            if (f==DB_ADV_OK) db_advanced_ok(w);
            else if (f==DB_ADV_CANCEL) w->advanced=0;
            else if (db_adv_choice(f)) db_adv_toggle(w,f);
            break;
        }
    } else if (e->type==CIUKI_INPUT_TEXT) {
        if ((field==DB_ADV_CONFIG || field==DB_ADV_AUTOEXEC) && db_adv_enabled(w,field) && e->code>=32 && e->code<=126) db_adv_type(w,field,(char)e->code);
    } else if (e->type==CIUKI_INPUT_KEY && e->value) {
        int text=(field==DB_ADV_CONFIG || field==DB_ADV_AUTOEXEC) && db_adv_enabled(w,field);
        if (e->code==CIUKI_KEY_ESCAPE) { w->advanced=0; w->dirty=1; }
        else if (e->code==CIUKI_KEY_TAB) {
            int f=field;
            do { f=(f+(w->shift ? DB_ADV_FIELDS-1 : 1))%DB_ADV_FIELDS; } while (!db_adv_enabled(w,f));
            w->advanced_field=f; w->dirty=1;
        } else if (e->code==CIUKI_KEY_ENTER) {
            if (text) db_adv_type(w,field,'\n');
            else if (field==DB_ADV_CANCEL) { w->advanced=0; w->dirty=1; }
            else if (field==DB_ADV_WIZARD) db_wizard_open(w);
            else db_advanced_ok(w);
        } else if (e->code==CIUKI_KEY_BACKSPACE && text) {
            char *s=db_adv_text(w,field); size_t n=strlen(s); if (n) s[n-1]=0; w->dirty=1;
        } else if (e->code==CIUKI_KEY_SPACE && db_adv_choice(field)) db_adv_toggle(w,field);
        else if (e->code==CIUKI_KEY_SPACE && field==DB_ADV_OK) db_advanced_ok(w);
        else if (e->code==CIUKI_KEY_SPACE && field==DB_ADV_CANCEL) { w->advanced=0; w->dirty=1; }
    }
    return 1;
}
/* ---- fx-bc-dos2: the launch-time suggestion ------------------------------
 * Windows 95/98: "If it detects such an application, Windows runs a wizard
 * to set up a custom command to run the application" (Setting Properties
 * for MS-DOS-Based Applications, Suggest MS-DOS Mode As Necessary). Set up
 * opens the Advanced settings with CiukiDOS mode and the proposed options
 * for review; the next start of the program uses them. */
enum { DB_OFFER_SET_UP, DB_OFFER_WINDOW, DB_OFFER_NEVER, DB_OFFER_FIELDS };
#define DB_OFFER_X (DB_SX+50)
#define DB_OFFER_Y (DB_SY+110)
#define DB_OFFER_W (DB_SW-100)
#define DB_OFFER_H 150
static const char *const db_offer_labels[DB_OFFER_FIELDS]={N_("Set up CiukiDOS mode"),N_("Run in a window"),N_("Don't suggest again")};
static inline struct du_rect db_offer_rect(int field)
{
    /* fx-l10nfit: a button whose translated label needs more than its English width takes the
     * difference from the buttons that have room to spare; the row keeps its 462 px. */
    int width[DB_OFFER_FIELDS]={170,130,150}, spare[DB_OFFER_FIELDS], short_by=0, room=0;
    for (int f=0;f<DB_OFFER_FIELDS;f++) {
        spare[f]=width[f]-(du_text_width(D_("dosbox",db_offer_labels[f]))+14);
        if (spare[f]<0) short_by-=spare[f]; else room+=spare[f];
    }
    if (short_by>room) short_by=room;
    for (int f=0,give=short_by,take=short_by;f<DB_OFFER_FIELDS && short_by;f++) {
        if (spare[f]<0) { int n=-spare[f]<give ? -spare[f] : give; width[f]+=n; give-=n; }
        else { int n=spare[f]<take ? spare[f] : take; width[f]-=n; take-=n; }
    }
    int x=DB_OFFER_X+DB_OFFER_W-10;
    for (int f=DB_OFFER_FIELDS-1;f>=field;f--) x-=width[f]+(f==DB_OFFER_FIELDS-1 ? 0 : 6);
    return (struct du_rect){x,DB_OFFER_Y+DB_OFFER_H-32,width[field],DB_BUTTON_H};
}
static inline void db_offer_open(struct dosbox_window *w,uint32_t realmode)
{ w->offer=1; w->offer_field=DB_OFFER_SET_UP; w->offer_realmode=realmode; w->dirty=1; }
/* The proposed CiukiDOS mode draft: on, a new configuration, the options
 * the program needs that this machine supplies. */
static inline void db_offer_set_up(struct dosbox_window *w)
{
    w->offer=0; db_properties(w); db_machine(w);
    struct dosbox_dosmode *m=&w->draft.dosmode;
    if (m->magic!=DOSBOX_DOSMODE_MAGIC) dosbox_dosmode_default(m,w->draft.key);
    m->enabled=1; m->custom=1;
    uint32_t want=dosbox_wizard_proposal(&w->machine,w->offer_realmode);
    (void)dosbox_wizard_apply(m,&w->machine,want|dosbox_wizard_state(m,&w->machine));   /* refused: the draft is unchanged */
    w->draft.realmode=w->offer_realmode;
    db_advanced_open(w);
    db_notice(w,D_("dosbox", N_("Review the CiukiDOS mode settings, then press OK and Apply.")));
}
static inline int db_offer_input(struct dosbox_window *w,const struct ciuki_input_event *e,int *action)
{
    int choose=-1;
    if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value) {
        for (int f=0;f<DB_OFFER_FIELDS;f++) if (db_in(db_offer_rect(f),w->mouse_x,w->mouse_y)) choose=f;
    } else if (e->type==CIUKI_INPUT_KEY && e->value) {
        if (e->code==CIUKI_KEY_TAB || e->code==CIUKI_KEY_RIGHT || e->code==CIUKI_KEY_LEFT) {
            int back=e->code==CIUKI_KEY_LEFT || (e->code==CIUKI_KEY_TAB && w->shift);
            w->offer_field=(w->offer_field+(back ? DB_OFFER_FIELDS-1 : 1))%DB_OFFER_FIELDS; w->dirty=1;
        } else if (e->code==CIUKI_KEY_ENTER || e->code==CIUKI_KEY_SPACE) choose=w->offer_field;
        else if (e->code==CIUKI_KEY_ESCAPE) choose=DB_OFFER_WINDOW;
    }
    if (choose==DB_OFFER_SET_UP) { db_offer_set_up(w); *action=DB_OFFER_SETUP; }
    else if (choose==DB_OFFER_WINDOW || choose==DB_OFFER_NEVER) {
        w->offer=0; w->dirty=1; *action=DB_OFFER_RUN;
        if (choose==DB_OFFER_NEVER) { w->profile.suggest=0; w->draft.suggest=0; }
    }
    return 1;
}
static inline int db_source_x(const struct dosbox_window *w, int x)
{
    unsigned scale=w->profile.zoom==2 ? 125u : 100u;
    int at=x<0 ? 0 : x>639 ? 639 : x;
    unsigned value=(unsigned)at*100u/scale+w->scroll_x;
    return (int)(value>639 ? 639 : value);
}
static inline int db_source_y(const struct dosbox_window *w, int y)
{
    int toolbar=w->profile.toolbar ? DOSBOX_TOOLBAR : 0, height=480-toolbar;
    int at=y-toolbar;
    if (at<0) at=0;
    if (at>=height) at=height-1;
    unsigned value=w->profile.zoom ? (unsigned)at*100u/(w->profile.zoom==2 ? 125u : 100u)+w->scroll_y :
        (unsigned)at*480u/(unsigned)height;
    return (int)(value>479 ? 479 : value);
}
static inline void db_select(struct dosbox_window *w)
{
    w->x1=db_source_x(w,w->mouse_x)*(int)w->columns/640;
    w->y1=db_source_y(w,w->mouse_y)*(int)w->rows/480;
    w->selected=1; w->dirty=1;
}
/* fx-pif: the Shortcut key box takes the key pressed with its modifiers
 * (Windows 98: Backspace clears to None; a plain key gets Ctrl+Alt). */
static inline int db_hotkey_key(struct dosbox_window *w, unsigned i, int code)
{
    if (db_kind(i)!=DB_KIND_HOTKEY) return 0;
    if (code==CIUKI_KEY_BACKSPACE || (code==CIUKI_KEY_DELETE && !w->ctrl && !w->alt && !w->shift)) {
        *db_value(&w->draft,i)=0; w->dirty=1; return 1;
    }
    uint32_t hotkey=dosbox_hotkey_make((unsigned)code,w->shift,w->ctrl,w->alt);
    if (hotkey) { *db_value(&w->draft,i)=hotkey; w->dirty=1; return 1; }
    return 0;
}
/* Nonzero means consumed, with action returned separately. All modal input
 * stays out of DOS. The shell still owns Alt+Enter and close/session requests. */
static inline int db_input(struct dosbox_window *w, struct ciuki_input_event *e, int *action)
{
    *action=DB_NONE;
    if (e->type==CIUKI_INPUT_MOTION) {
        w->mouse_x=e->value; w->mouse_y=e->value2;
        int hover=w->profile.toolbar ? db_tool_at(w->mouse_x,w->mouse_y)+1 : 0;
        if (hover!=w->hover) { w->hover=hover; w->dirty=1; }
        if (w->selecting) db_select(w);
        return w->properties || w->offer || w->font_menu || w->marking || (w->profile.toolbar && w->mouse_y<DOSBOX_TOOLBAR);
    }
    if (e->type==CIUKI_INPUT_KEY && (e->code==CIUKI_KEY_LEFTSHIFT || e->code==CIUKI_KEY_RIGHTSHIFT)) w->shift=e->value!=0;
    if (e->type==CIUKI_INPUT_KEY && (e->code==CIUKI_KEY_LEFTCTRL || e->code==CIUKI_KEY_RIGHTCTRL)) w->ctrl=e->value!=0;
    if (e->type==CIUKI_INPUT_KEY && (e->code==CIUKI_KEY_LEFTALT || e->code==CIUKI_KEY_RIGHTALT)) w->alt=e->value!=0;
    if (e->type==CIUKI_INPUT_RESYNC) {
        w->shift=w->ctrl=w->alt=0; w->selecting=0; w->pressed=0;
        if (w->hover) { w->hover=0; w->dirty=1; }
        return w->properties || w->offer || w->font_menu || w->marking;
    }
    if (w->font_menu) {
        int choose=0;
        if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value) {
            int item=db_font_menu_item(w->mouse_x,w->mouse_y);
            if (item>=0) { w->font_choice=item; choose=1; }
            w->font_menu=0; w->dirty=1;
        } else if (e->type==CIUKI_INPUT_KEY && e->value) {
            if (e->code==CIUKI_KEY_ESCAPE) w->font_menu=0;
            if (e->code==CIUKI_KEY_UP) w->font_choice=(w->font_choice+2)%3;
            if (e->code==CIUKI_KEY_DOWN) w->font_choice=(w->font_choice+1)%3;
            if (e->code==CIUKI_KEY_ENTER) { choose=1; w->font_menu=0; }
            w->dirty=1;
        }
        if (choose) {
            w->profile.zoom=(unsigned)w->font_choice; w->scroll_x=w->scroll_y=0;
            w->draft=w->profile; *action=DB_VIEW;
        }
        return 1;
    }
    if (w->offer) return db_offer_input(w,e,action);
    if (w->properties) {
        if (w->advanced) return db_advanced_input(w,e);
        if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value) {
            int x=w->mouse_x, y=w->mouse_y;
            if (y>=DB_TAB_Y && y<DB_TAB_Y+DB_TAB_H && x>=DB_TAB_X && x<DB_TAB_X+6*DB_TAB_W) db_page(w,(x-DB_TAB_X)/DB_TAB_W);
            else if (!w->page && db_in(db_advanced_button(),x,y)) db_advanced_open(w);
            else if (y>=DB_BUTTON_Y && y<DB_BUTTON_Y+DB_BUTTON_H && x>=db_button_rect(0).x && x<db_button_rect(2).x+DB_BUTTON_W) {
                for (int button=0;button<3;button++) if (db_in(db_button_rect(button),x,y)) {
                    if (button==1) { w->properties=0; w->dirty=1; }
                    else *action=db_apply(w,button==0);
                }
            } else {
                for (unsigned i=0;i<DB_FIELD_COUNT;i++) if ((int)db_fields[i].page==w->page && db_focusable(i)) {
                    struct du_rect row=db_row(i); row.y-=3; row.h+=6;
                    if (!db_in(row,x,y)) continue;
                    w->field=(int)i; w->advanced_focus=0; w->dirty=1;
                    uint32_t *n=db_value(&w->draft,i);
                    if (db_kind(i)==DB_KIND_SLIDER) {
                        struct du_rect t=db_control(i); int v=(x-t.x-6)*(int)db_fields[i].maximum/(t.w-12);
                        *n=(uint32_t)(v<0 ? 0 : v>(int)db_fields[i].maximum ? (int)db_fields[i].maximum : v);
                    } else if (db_kind(i)==DB_KIND_BUTTON) { if (db_in(db_control(i),x,y)) *action=DB_EXPORT_PIF; }
                    else db_step(&w->draft,i,1);
                    break;
                }
            }
        } else if (e->type==CIUKI_INPUT_TEXT) {
            unsigned i=(unsigned)w->field; char *s=db_text(&w->draft,i); int shift;
            if (!w->advanced_focus && db_text_field(i) && e->code>=32 && e->code<=126 && dosbox_key_for((char)e->code,&shift)) {
                size_t n=strlen(s); if (n<db_fields[i].maximum) { s[n]=(char)e->code; s[n+1]=0; w->dirty=1; }
            }
        } else if (e->type==CIUKI_INPUT_KEY && e->value) {
            unsigned i=(unsigned)w->field;
            if (e->code==CIUKI_KEY_ESCAPE) { w->properties=0; w->dirty=1; }
            else if (w->advanced_focus && (e->code==CIUKI_KEY_ENTER || e->code==CIUKI_KEY_SPACE)) db_advanced_open(w);
            else if (e->code==CIUKI_KEY_ENTER) *action=db_apply(w,1);
            else if (e->code==CIUKI_KEY_TAB) {
                /* fx-dosmode: the Program page's Advanced... button follows
                 * its last field in the Tab order. */
                unsigned first=DB_FIELD_COUNT,last=0;
                for (unsigned k=0;k<DB_FIELD_COUNT;k++) if (!db_fields[k].page && db_focusable(k)) { if (first==DB_FIELD_COUNT) first=k; last=k; }
                if (!w->page && w->advanced_focus) { w->advanced_focus=0; i=w->shift ? last : first; }
                else if (!w->page && i==(w->shift ? first : last)) w->advanced_focus=1;
                else do { i=(i+(w->shift ? DB_FIELD_COUNT-1 : 1))%DB_FIELD_COUNT; } while ((int)db_fields[i].page!=w->page || !db_focusable(i));
                w->field=(int)i; w->dirty=1;
            } else if (!w->advanced_focus && db_hotkey_key(w,i,e->code)) {
            } else if (e->code==CIUKI_KEY_F6) db_page(w,w->page+(w->shift ? -1 : 1));
            else if (w->advanced_focus) { /* a button: no value to change */ }
            else if (e->code==CIUKI_KEY_BACKSPACE && db_text_field(i)) {
                char *s=db_text(&w->draft,i); size_t n=strlen(s); if (n) s[n-1]=0; w->dirty=1;
            } else if (db_kind(i)==DB_KIND_BUTTON && e->code==CIUKI_KEY_SPACE) *action=DB_EXPORT_PIF;
            else if (!db_text_field(i) && (e->code==CIUKI_KEY_SPACE || e->code==CIUKI_KEY_RIGHT || e->code==CIUKI_KEY_LEFT)) {
                db_step(&w->draft,i,e->code==CIUKI_KEY_LEFT ? -1 : 1); w->dirty=1;
            }
        }
        return 1;
    }
    if (w->marking && e->type==CIUKI_INPUT_KEY) {
        if (e->value) {
            if (e->code==CIUKI_KEY_ESCAPE) *action=DB_CANCEL_MARK;
            else if (e->code==CIUKI_KEY_ENTER) *action=DB_COPY;
            else {
                if (e->code==CIUKI_KEY_LEFT && w->x1>0) w->x1--;
                if (e->code==CIUKI_KEY_RIGHT && w->x1+1<(int)w->columns) w->x1++;
                if (e->code==CIUKI_KEY_UP && w->y1>0) w->y1--;
                if (e->code==CIUKI_KEY_DOWN && w->y1+1<(int)w->rows) w->y1++;
                if (!w->shift) { w->x0=w->x1; w->y0=w->y1; }
                w->selected=1; w->dirty=1;
            }
        }
        return 1;
    }
    if (e->type==CIUKI_INPUT_WHEEL && w->profile.toolbar && w->mouse_y<DOSBOX_TOOLBAR) {
        int64_t scroll=(int64_t)(w->shift ? w->scroll_x : w->scroll_y)-(int64_t)e->value*16;
        unsigned max=w->shift ? (w->profile.zoom==2 ? 128u : 0u) :
            w->profile.zoom==2 ? 119u : w->profile.zoom ? 28u : 0u;
        unsigned value=scroll<0 ? 0u : scroll>max ? max : (unsigned)scroll;
        if (w->shift) w->scroll_x=value; else w->scroll_y=value;
        w->dirty=1; return 1;
    }
    if (e->type==CIUKI_INPUT_BUTTON) {
        if (w->pressed && e->code==CIUKI_BUTTON_LEFT && !e->value && w->mouse_y>=DOSBOX_TOOLBAR) {
            w->pressed=0; w->dirty=1; return 1;
        }
        if (w->profile.toolbar && w->mouse_y<DOSBOX_TOOLBAR) {
            if (e->code==CIUKI_BUTTON_LEFT) {
                int index=db_tool_at(w->mouse_x,w->mouse_y);
                if (e->value) { w->pressed=index+1; w->dirty=1; }
                else if (index>=0 && w->pressed==index+1) {
                    w->pressed=0; w->dirty=1;
                    if (index==0) *action=DB_MARK;
                    if (index==1) *action=DB_COPY;
                    if (index==2) *action=DB_PASTE;
                    if (index==3) *action=DB_FULLSCREEN;
                    if (index==4) db_properties(w);
                    if (index==5) { w->profile.background=!w->profile.background; w->draft=w->profile; *action=DB_APPLY; }
                    if (index==DB_TOOL_ZOOM) { w->font_menu=1; w->font_choice=(int)w->profile.zoom; }
                    if (index==DB_TOOL_FONT) { db_properties(w); db_page(w,1); }
                }
            }
            return 1;
        }
        /* Exclusive mode gives every click to the program (no QuickEdit). */
        if (!w->marking && w->profile.quickedit && !w->profile.mouse_exclusive && e->code==CIUKI_BUTTON_LEFT && e->value) { *action=DB_MARK; return 1; }
        if (w->marking) {
            if (e->code==CIUKI_BUTTON_LEFT) {
                w->selecting=e->value!=0; db_select(w);
                if (e->value) { w->x0=w->x1; w->y0=w->y1; }
            }
            if (e->code==CIUKI_BUTTON_RIGHT && e->value) *action=w->selected ? DB_COPY : DB_PASTE;
            return 1;
        }
    }
    return w->marking;
}
static inline void db_rect(struct du_canvas *c, int x, int y, int w, int h, uint32_t colour)
{ du_fill(c,(struct du_rect){x,y,w,h},colour); }
static inline void db_outline(struct du_canvas *c, struct du_rect r, uint32_t colour)
{
    db_rect(c,r.x,r.y,r.w,1,colour); db_rect(c,r.x,r.y+r.h-1,r.w,1,colour);
    db_rect(c,r.x,r.y,1,r.h,colour); db_rect(c,r.x+r.w-1,r.y,1,r.h,colour);
}
static inline void db_dots(struct du_canvas *c, struct du_rect r)
{
    for (int x=r.x;x<r.x+r.w;x+=2) { db_rect(c,x,r.y,1,1,DU_INK); db_rect(c,x,r.y+r.h-1,1,1,DU_INK); }
    for (int y=r.y;y<r.y+r.h;y+=2) { db_rect(c,r.x,y,1,1,DU_INK); db_rect(c,r.x+r.w-1,y,1,1,DU_INK); }
}
static inline void db_arrow(struct du_canvas *c, int cx, int cy, uint32_t colour)
{ for (int i=0;i<4;i++) db_rect(c,cx-3+i,cy-1+i,7-2*i,1,colour); }
static inline void db_button(struct du_canvas *c, struct du_rect b, const char *label, int def, int pressed)
{
    du_fill(c,b,DU_FACE); du_edge(c,b,pressed ? DU_PRESSED : DU_BUTTON_EDGE);
    if (def) db_outline(c,(struct du_rect){b.x-1,b.y-1,b.w+2,b.h+2},DU_INK);
    du_text_fit(c,b.x+(b.w-du_text_width(label))/2+pressed,b.y+7+pressed,b.w-4,label,DU_INK);
}
static inline void db_edit(struct du_canvas *c, struct du_rect b, const char *text, int focused)
{
    du_fill(c,b,DU_WINDOW); du_edge(c,b,DU_SUNKEN);
    int room=b.w-10; const char *s=text;
    while (*s && du_text_width(s)>room) s++;
    du_text_fit(c,b.x+4,b.y+7,room,s,DU_INK);
    if (focused) { int x=b.x+4+du_text_width(s); if (x>b.x+b.w-4) x=b.x+b.w-4; db_rect(c,x,b.y+4,1,14,DU_INK); }
}
static inline void db_combo(struct du_canvas *c, struct du_rect b, const char *text, int focused, int open)
{
    du_fill(c,b,DU_WINDOW); du_edge(c,b,DU_SUNKEN);
    struct du_rect field={b.x+2,b.y+2,b.w-20,b.h-4};
    if (focused || open) db_rect(c,field.x,field.y,field.w,field.h,DU_SELECT);
    du_text_fit(c,b.x+5,b.y+7,field.w-4,text,focused || open ? DU_SELECT_INK : DU_INK);
    struct du_rect arrow={b.x+b.w-18,b.y+2,16,b.h-4};
    du_fill(c,arrow,DU_FACE); du_edge(c,arrow,open ? DU_PRESSED : DU_BUTTON_EDGE);
    db_arrow(c,arrow.x+8+(open ? 1 : 0),arrow.y+arrow.h/2-1+(open ? 1 : 0),DU_INK);
}
static inline void db_checkbox(struct du_canvas *c, struct du_rect b, int value)
{
    du_fill(c,b,DU_WINDOW); du_edge(c,b,DU_SUNKEN);
    if (value) {
        static const int8_t tick[][2]={{2,5},{3,6},{4,7},{5,6},{6,5},{7,4},{8,3},{9,2}};
        for (unsigned k=0;k<sizeof(tick)/sizeof(*tick);k++) db_rect(c,b.x+tick[k][0]+1,b.y+tick[k][1]+0,1,3,DU_INK);
    }
}
static inline void db_slider(struct du_canvas *c, struct du_rect b, unsigned value, unsigned maximum, int focused)
{
    struct du_rect groove={b.x+6,b.y+9,b.w-12,4};
    du_edge(c,groove,DU_SUNKEN_THIN);
    int travel=b.w-12-11; int tx=b.x+6+(int)((unsigned)travel*value/(maximum ? maximum : 1));
    struct du_rect thumb={tx,b.y+1,11,20};
    du_fill(c,thumb,DU_FACE); du_edge(c,thumb,DU_RAISED);
    if (focused) db_dots(c,(struct du_rect){b.x,b.y,b.w,b.h});
}
static inline int db_tip_visible(const struct dosbox_window *w)
{ return w->hover && !w->pressed && !w->properties && !w->offer && !w->font_menu; }
#define DB_TIP_BOTTOM (DOSBOX_TOOLBAR+22)
static inline void db_paint_toolbar(struct dosbox_window *w, struct du_canvas *c)
{
    du_fill(c,(struct du_rect){0,0,640,DOSBOX_TOOLBAR},DU_FACE);
    db_rect(c,0,DOSBOX_TOOLBAR-1,640,1,DU_SHADOW);
    for (int x=187;x<=219;x+=32) { db_rect(c,x,4,1,20,DU_SHADOW); db_rect(c,x+1,4,1,20,DU_HILITE); }
    for (int i=0;i<DB_TOOLS;i++) {
        const struct db_tool *t=&db_tools[i];
        int hot=w->hover==i+1, down=w->pressed==i+1 && hot;
        if (i==DB_TOOL_ZOOM) {
            db_combo(c,(struct du_rect){t->x,3,t->w,22},db_tr(db_zoom[w->profile.zoom]),0,w->font_menu);
            continue;
        }
        int on=down || (i==DB_TOOL_MARK && w->marking) || (i==DB_TOOL_BACKGROUND && w->profile.background);
        struct du_rect b={t->x,3,t->w,22};
        if (on) { du_fill(c,b,DU_FACE); du_edge(c,b,DU_SUNKEN_THIN); }
        else if (hot) du_edge(c,b,DU_RAISED_THIN);
        const struct du_icon *icon=du_icon(t->icon,16);
        int off=on ? 1 : 0;
        if (icon) du_icon_draw(c,b.x+4+off,b.y+3+off,icon,DU_ICON_NORMAL);
        else du_text_fit(c,b.x+6+off,b.y+7+off,16,t->glyph,DU_INK);
    }
}
static inline void db_paint_tip(struct dosbox_window *w, struct du_canvas *c)
{
    if (!db_tip_visible(w)) return;
    const struct db_tool *t=&db_tools[w->hover-1];
    const char *text=db_tr(t->tip);
    if (w->hover-1==DB_TOOL_BACKGROUND) text=w->profile.background ? D_("dosbox", N_("Background: keeps running")) : D_("dosbox", N_("Background: paused"));
    if (w->hover-1==DB_TOOL_MARK && w->marking) text=D_("dosbox", N_("Mark text (active)"));
    int width=du_text_width(text)+10, x=t->x+t->w/2-width/2;
    if (x<0) x=0;
    if (x+width>640) x=640-width;
    struct du_rect r={x,DOSBOX_TOOLBAR+2,width,18};
    du_fill(c,r,0xffffe1u); db_outline(c,r,0);
    du_text_fit(c,r.x+5,r.y+5,width-8,text,0);
}
static inline void db_radio(struct du_canvas *c, int x, int y, int value)
{
    for (int yy=0;yy<13;yy++) for (int xx=0;xx<13;xx++) {   /* 13 px circle, sunken */
        int dx=2*xx-12, dy=2*yy-12, r2=dx*dx+dy*dy;
        if (r2<=144) db_rect(c,x+xx,y+yy,1,1,r2>110 ? DU_SHADOW : DU_WINDOW);
        if (value && r2<=20) db_rect(c,x+xx,y+yy,1,1,DU_INK);
    }
}
/* A multi-line box: its last lines, the caret after the text when focused. */
static inline void db_lines(struct du_canvas *c, struct du_rect b, const char *text, int focused, int enabled)
{
    du_fill(c,b,enabled ? DU_WINDOW : DU_FACE); du_edge(c,b,DU_SUNKEN);
    unsigned total=1; for (const char *s=text;*s;s++) total+=*s=='\n';
    unsigned rows=(unsigned)(b.h-6)/DB_ADV_LINE, skip=total>rows ? total-rows : 0, row=0;
    const char *s=text;
    for (unsigned line=0;line<total;line++) {
        size_t n=strcspn(s,"\n"); char buffer[DOSBOX_DOSMODE_CONFIG_LINE+1];
        memcpy(buffer,s,n); buffer[n]=0; s+=n+(s[n]=='\n');
        if (line<skip) continue;
        du_text_fit(c,b.x+4,b.y+4+(int)row*DB_ADV_LINE,b.w-10,buffer,enabled ? DU_INK : DU_SHADOW);
        if (focused && line+1==total) {
            int x=b.x+4+du_text_width(buffer); if (x>b.x+b.w-4) x=b.x+b.w-4;
            db_rect(c,x,b.y+3+(int)row*DB_ADV_LINE,1,13,DU_INK);
        }
        row++;
    }
}
static inline void db_paint_wizard(struct dosbox_window *w, struct du_canvas *c)
{
    struct du_rect box={DB_WIZ_X,DB_WIZ_Y,DB_WIZ_W,DB_WIZ_H};
    du_fill(c,box,DU_FACE); du_edge(c,box,DU_RAISED);
    db_rect(c,DB_WIZ_X+3,DB_WIZ_Y+3,DB_WIZ_W-6,18,DU_SELECT);
    du_text_fit(c,DB_WIZ_X+8,DB_WIZ_Y+8,DB_WIZ_W-20,D_("dosbox", N_("Select CiukiDOS Configuration Options")),DU_SELECT_INK);
    du_text_fit(c,DB_WIZ_X+16,DB_WIZ_Y+32,DB_WIZ_W-32,D_("dosbox", N_("Options for CONFIG.SYS and AUTOEXEC.BAT of this program:")),DU_INK);
    for (int f=0;f<DW_OPTIONS;f++) {
        struct du_rect r=db_wiz_rect(f); int on=db_wiz_enabled(w,f);
        db_checkbox(c,(struct du_rect){r.x,r.y+2,13,13},on && (w->wizard_selected&(1u<<f)));
        char label[128];
        snprintf(label,sizeof(label),on ? "%s" : D_("dosbox", N_("%s (not installed on this computer)")),db_tr(dosbox_wizard_options[f].name));
        du_text_fit(c,r.x+20,r.y+4,r.w-24,label,on ? DU_INK : DU_SHADOW);
        if (w->wizard_field==f) db_dots(c,(struct du_rect){r.x+17,r.y+1,du_text_width(label)+6,17});
    }
    struct du_rect tip={DB_WIZ_X+16,DB_WIZ_Y+52+DW_OPTIONS*24+8,DB_WIZ_W-32,64};
    du_edge(c,tip,DU_SUNKEN);
    const char *text=w->wizard_field<DW_OPTIONS ? db_tr(dosbox_wizard_options[w->wizard_field].tip) :
        D_("dosbox", N_("The selected options add this computer's own driver lines; the program runs after them."));
    du_text_wrap(c,(struct du_rect){tip.x+6,tip.y+6,tip.w-12,tip.h-12},text,DU_INK);
    if (w->notice[0]) du_text_fit(c,DB_WIZ_X+16,DB_WIZ_Y+DB_WIZ_H-52,DB_WIZ_W-32,w->notice,DU_INK);
    db_button(c,db_wiz_rect(DB_WIZ_OK),"OK",w->wizard_field!=DB_WIZ_CANCEL,0);
    db_button(c,db_wiz_rect(DB_WIZ_CANCEL),D_("dosbox", N_("Cancel")),w->wizard_field==DB_WIZ_CANCEL,0);
}
static inline void db_paint_advanced(struct dosbox_window *w, struct du_canvas *c)
{
    struct du_rect box={DB_ADV_X,DB_ADV_Y,DB_ADV_W,DB_ADV_H};
    const struct dosbox_dosmode *m=&w->dosmode_draft;
    du_fill(c,box,DU_FACE); du_edge(c,box,DU_RAISED);
    db_rect(c,DB_ADV_X+3,DB_ADV_Y+3,DB_ADV_W-6,18,DU_SELECT);
    du_text_fit(c,DB_ADV_X+8,DB_ADV_Y+8,DB_ADV_W-20,D_("dosbox", N_("Advanced Program Settings")),DU_SELECT_INK);
    static const char *const names[]={N_("Suggest CiukiDOS mode as necessary"),N_("CiukiDOS mode"),N_("Warn before entering CiukiDOS mode"),
        N_("Use current CiukiDOS configuration"),N_("Specify a new CiukiDOS configuration")};
    for (int f=DB_ADV_SUGGEST;f<=DB_ADV_CUSTOM;f++) {
        struct du_rect r=db_adv_rect(f); int on=db_adv_enabled(w,f), focus=w->advanced_field==f;
        if (f<=DB_ADV_WARN) db_checkbox(c,(struct du_rect){r.x,r.y+2,13,13},(int)(f==DB_ADV_SUGGEST ? w->suggest_draft : f==DB_ADV_MODE ? m->enabled : m->warn));
        else db_radio(c,r.x,r.y+2,f==DB_ADV_CUSTOM ? (int)m->custom : !m->custom);
        const char *name=db_tr(names[f]);
        du_text_fit(c,r.x+20,r.y+4,r.w-24,name,on ? DU_INK : DU_SHADOW);
        if (focus) db_dots(c,(struct du_rect){r.x+17,r.y+1,du_text_width(name)+6,17});
    }
    if (m->key[0]=='@')
        du_text_fit(c,DB_ADV_X+150,DB_ADV_Y+52,DB_ADV_W-166,D_("dosbox", N_("(Shut Down > Restart in CiukiDOS mode)")),DU_SHADOW);
    for (int f=DB_ADV_CONFIG;f<=DB_ADV_AUTOEXEC;f++) {
        struct du_rect r=db_adv_rect(f); int on=db_adv_enabled(w,f);
        du_text_fit(c,r.x,r.y-16,r.w,f==DB_ADV_CONFIG ? D_("dosbox", N_("CONFIG.SYS for CiukiDOS mode:")) : D_("dosbox", N_("AUTOEXEC.BAT for CiukiDOS mode:")),on ? DU_INK : DU_SHADOW);
        db_lines(c,r,f==DB_ADV_CONFIG ? m->config : m->autoexec,w->advanced_field==f,on);
    }
    struct du_rect b=db_adv_rect(DB_ADV_WIZARD); int wizard=db_adv_enabled(w,DB_ADV_WIZARD);
    db_button(c,b,D_("dosbox", N_("Configuration...")),0,0);
    if (!wizard) du_text_fit(c,b.x+(b.w-du_text_width(D_("dosbox", N_("Configuration..."))))/2,b.y+7,b.w-4,D_("dosbox", N_("Configuration...")),DU_SHADOW);
    if (w->advanced_field==DB_ADV_WIZARD) db_dots(c,(struct du_rect){b.x+4,b.y+4,b.w-8,b.h-8});
    struct du_rect r=db_adv_rect(DB_ADV_VME);
    db_checkbox(c,(struct du_rect){r.x,r.y+2,13,13},(int)w->disable_vme_draft);
    const char *compat=D_("dosbox", N_("Compatibility: disable CPU virtual interrupts"));
    du_text_fit(c,r.x+20,r.y+4,r.w-150,compat,DU_INK);
    if (w->advanced_field==DB_ADV_VME) db_dots(c,(struct du_rect){r.x+17,r.y+1,du_text_width(compat)+6,17});
    if (w->notice[0] && !w->wizard) du_text_fit(c,DB_ADV_X+16,DB_ADV_Y+366,DB_ADV_W-32,w->notice,DU_INK);
    db_button(c,db_adv_rect(DB_ADV_OK),"OK",w->advanced_field!=DB_ADV_CANCEL,0);
    db_button(c,db_adv_rect(DB_ADV_CANCEL),D_("dosbox", N_("Cancel")),w->advanced_field==DB_ADV_CANCEL,0);
    if (w->wizard) db_paint_wizard(w,c);
}
static inline void db_paint_offer(struct dosbox_window *w, struct du_canvas *c)
{
    struct du_rect box={DB_OFFER_X,DB_OFFER_Y,DB_OFFER_W,DB_OFFER_H};
    du_fill(c,box,DU_FACE); du_edge(c,box,DU_RAISED);
    db_rect(c,DB_OFFER_X+3,DB_OFFER_Y+3,DB_OFFER_W-6,18,DU_SELECT);
    du_text_fit(c,DB_OFFER_X+8,DB_OFFER_Y+8,DB_OFFER_W-20,D_("dosbox", N_("CiukiDOS mode")),DU_SELECT_INK);
    du_text_wrap(c,(struct du_rect){DB_OFFER_X+16,DB_OFFER_Y+34,DB_OFFER_W-32,70},
        D_("dosbox", N_("This program is known to run best in CiukiDOS mode, which restarts the computer into CiukiDOS with its own CONFIG.SYS and AUTOEXEC.BAT. Set up CiukiDOS mode for it now?")),DU_INK);
    for (int f=0;f<DB_OFFER_FIELDS;f++) {
        struct du_rect b=db_offer_rect(f);
        db_button(c,b,db_tr(db_offer_labels[f]),w->offer_field==f,0);
        if (w->offer_field==f) db_dots(c,(struct du_rect){b.x+4,b.y+4,b.w-8,b.h-8});
    }
}
static inline void db_paint_sheet(struct dosbox_window *w, struct du_canvas *c)
{
    struct du_rect sheet={DB_SX,DB_SY,DB_SW,DB_SH};
    du_fill(c,sheet,DU_FACE); du_edge(c,sheet,DU_RAISED);
    db_rect(c,DB_SX+3,DB_SY+3,DB_SW-6,18,DU_SELECT);
    du_text_fit(c,DB_SX+8,DB_SY+8,DB_SW-20,D_("dosbox", N_("DOS Program Properties")),DU_SELECT_INK);
    /* Page panel, then tabs (the active one joins the page). */
    struct du_rect page={DB_PAGE_X,DB_PAGE_Y,DB_PAGE_W,DB_PAGE_H};
    db_rect(c,page.x,page.y,page.w,1,DU_HILITE); db_rect(c,page.x,page.y,1,page.h,DU_HILITE);
    db_rect(c,page.x+page.w-1,page.y,1,page.h,DU_DARK); db_rect(c,page.x+page.w-2,page.y+1,1,page.h-2,DU_SHADOW);
    db_rect(c,page.x,page.y+page.h-1,page.w,1,DU_DARK); db_rect(c,page.x+1,page.y+page.h-2,page.w-2,1,DU_SHADOW);
    for (int i=0;i<6;i++) {
        int sel=w->page==i, x=DB_TAB_X+i*DB_TAB_W;
        struct du_rect r={x-(sel ? 2 : 0),DB_TAB_Y+(sel ? 0 : 2),DB_TAB_W+(sel ? 4 : 0),DB_TAB_H-(sel ? 0 : 2)};
        du_fill(c,r,DU_FACE);
        db_rect(c,r.x+2,r.y,r.w-4,1,DU_HILITE); db_rect(c,r.x,r.y+2,1,r.h-2,DU_HILITE);
        db_rect(c,r.x+1,r.y+1,1,1,DU_HILITE);
        db_rect(c,r.x+r.w-1,r.y+2,1,r.h-2,DU_DARK); db_rect(c,r.x+r.w-2,r.y+1,1,r.h-1,DU_SHADOW);
        if (sel) db_rect(c,r.x+1,DB_PAGE_Y,r.w-3,1,DU_FACE);
        const char *tab=db_tr(db_pages[i]);
        int tx=x+(DB_TAB_W-du_text_width(tab))/2, ty=DB_TAB_Y+6+(sel ? 0 : 1);
        du_text_fit(c,tx,ty,DB_TAB_W-4,tab,DU_INK);
        if (sel) db_dots(c,(struct du_rect){tx-3,ty-3,du_text_width(tab)+6,15});
    }
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) if ((int)db_fields[i].page==w->page) {
        struct du_rect row=db_row(i), ctl=db_control(i); int focus=!w->advanced_focus && w->field==(int)i;
        int kind=db_kind(i);
        if (kind==DB_KIND_CHECK || kind==DB_KIND_BIT || kind==DB_KIND_INFO) {
            db_checkbox(c,ctl,db_checked(&w->draft,i));
            if (kind==DB_KIND_INFO) du_fill(c,(struct du_rect){ctl.x+2,ctl.y+2,ctl.w-4,1},DU_FACE);   /* fixed: no edit */
            int lx=ctl.x+ctl.w+7, lw=du_text_width(db_tr(db_fields[i].name));
            du_text_fit(c,lx,ctl.y+2,row.w-30,db_tr(db_fields[i].name),kind==DB_KIND_INFO ? DU_SHADOW : DU_INK);
            if (focus) db_dots(c,(struct du_rect){lx-3,ctl.y-2,lw+6,17});
            continue;
        }
        if (kind==DB_KIND_LABEL) { du_text_fit(c,row.x+8,row.y+7,row.w-16,db_tr(db_fields[i].name),DU_INK); continue; }
        if (kind==DB_KIND_BUTTON) { db_button(c,ctl,db_tr(db_fields[i].name),0,0); if (focus) db_dots(c,(struct du_rect){ctl.x+3,ctl.y+3,ctl.w-6,ctl.h-6}); continue; }
        du_text_fit(c,row.x+8,row.y+7,220,db_tr(db_fields[i].name),DU_INK);
        if (kind==DB_KIND_TEXT) db_edit(c,ctl,db_text(&w->draft,i),focus);
        else if (kind==DB_KIND_HOTKEY) {
            char key[48]; dosbox_hotkey_text(*db_value(&w->draft,i),key,sizeof(key));
            db_edit(c,ctl,key,focus);
        } else if (kind==DB_KIND_COMBO) db_combo(c,ctl,db_tr(db_fields[i].choices[db_choice(&w->draft,i)]),focus,0);
        else {
            char value[16]; snprintf(value,sizeof(value),"%u",*db_value(&w->draft,i));
            db_slider(c,ctl,*db_value(&w->draft,i),db_fields[i].maximum,focus);
            du_text_fit(c,ctl.x+ctl.w+10,ctl.y+7,40,value,DU_INK);
        }
    }
    if (!w->page) {   /* fx-dosmode: Program > Advanced... */
        struct du_rect b=db_advanced_button();
        db_button(c,b,D_("dosbox", N_("Advanced...")),0,0);
        if (w->advanced_focus) db_dots(c,(struct du_rect){b.x+4,b.y+4,b.w-8,b.h-8});
    }
    static const char *const help[]={N_("Shortcut key: press it (Backspace clears). Advanced... sets CiukiDOS mode. Command, folder and batch apply next launch. F6 changes page."),
        N_("VGA raster keeps the program's own glyphs. TrueType redraws text screens with Liberation Mono; graphics stay raster."),
        N_("Auto shares the window's memory pool; a number caps it, None leaves no EMS or XMS. Protected guards the DOS system area. Applies at the next launch."),
        N_("For graphics: text in a window, graphics full screen. Exclusive pauses in the background. Alt+Enter switches and is kept."),
        N_("A cleared shortcut key goes to the program. Exclusive mode keeps the pointer in this window until Alt+Tab."),
        N_("Physical ports are leased exclusively at the next launch. Configure the modem in your DOS program. Default keeps Game properties.")};
    _Static_assert(sizeof(help)==sizeof(db_pages),"one help string per property page");
    db_rect(c,page.x+10,page.y+page.h-DB_HELP_H,page.w-20,1,DU_SHADOW); db_rect(c,page.x+10,page.y+page.h-DB_HELP_H+1,page.w-20,1,DU_HILITE);
    du_text_wrap(c,(struct du_rect){page.x+12,page.y+page.h-DB_HELP_H+6,page.w-24,28},db_tr(help[w->page]),DU_INK);
    if (w->notice[0]) du_text_fit(c,page.x+12,page.y+page.h-18,page.w-24,w->notice,DU_INK);
    db_button(c,db_button_rect(0),"OK",1,0);
    db_button(c,db_button_rect(1),D_("dosbox", N_("Cancel")),0,0);
    db_button(c,db_button_rect(2),D_("dosbox", N_("Apply")),0,0);
    if (w->advanced) db_paint_advanced(w,c);
}
static inline void db_paint_rows(struct dosbox_window *w, struct du_canvas *c, const uint32_t *guest,
                                 const uint32_t *source_rows, uint32_t *damage_rows)
{
    /* Fit averages every covered row; 100% copies selected scanlines.
     * 125% resolves horizontal coordinates once per paint, not per pixel.
     * Selection retains the scalar path and its guest-cell coordinates. */
    int plain=!(w->marking && w->selected);
    unsigned sx0=(unsigned)db_source_x(w,0);
    const struct db_fit_row *fit=w->profile.zoom || !w->profile.toolbar ? NULL : db_fit_rows();
    _Static_assert(DOSBOX_VIEW_HEIGHT==452,"update Fit geometry with the viewport");
    uint16_t columns[640];
    if (plain && w->profile.zoom==2)
        for (int x=0;x<640;x++) columns[x]=(uint16_t)db_source_x(w,x);
    for (int y=w->profile.toolbar ? DOSBOX_TOOLBAR : 0;y<480;y++) {
        int sy=db_source_y(w,y);
        unsigned first=0,second=0,third=0;
        if (fit) {
            const struct db_fit_row *row=&fit[y-DOSBOX_TOOLBAR];
            sy=row->source; first=row->first; second=row->second; third=120u-first-second;
        }
        int changed=!source_rows || (source_rows[sy/32]&(1u<<(sy%32)));
        if (fit && source_rows) {
            changed|=!!(source_rows[(sy+1)/32]&(1u<<((sy+1)%32)));
            if (third) changed|=!!(source_rows[(sy+2)/32]&(1u<<((sy+2)%32)));
        }
        if (source_rows && (w->properties || w->font_menu || (w->offer && y>=DB_OFFER_Y && y<DB_OFFER_Y+DB_OFFER_H) || (w->notice[0] && y>=458) || (db_tip_visible(w) && y<DB_TIP_BOTTOM) ||
            !changed)) continue;
        if (damage_rows) damage_rows[y/32]|=1u<<(y%32);
        if (plain) {
            uint32_t *dest=c->pixels+y*640;
            const uint32_t *src=guest+sy*640;
            if (fit) {
                db_fit_scanline(dest,src,&fit[y-DOSBOX_TOOLBAR],sx0);
            } else if (w->profile.zoom==2) for (int x=0;x<640;x++) dest[x]=src[columns[x]];
            else {
                unsigned count=640-sx0;
                memcpy(dest,src+sx0,count*sizeof(*dest));
                for (unsigned x=count;x<640;x++) dest[x]=src[639];
            }
            continue;
        }
        for (int x=0;x<640;x++) {
            int sx=db_source_x(w,x); uint32_t pixel=guest[sy*640+sx];
            if (fit) pixel=db_fit_pixel(pixel,guest[(sy+1)*640+sx],
                                       guest[(sy+(third ? 2 : 1))*640+sx],first,second);
            if (w->marking && w->selected) {
                int col=sx*(int)w->columns/640, row=sy*(int)w->rows/480;
                int left=w->x0<w->x1 ? w->x0 : w->x1, right=w->x0>w->x1 ? w->x0 : w->x1;
                int top=w->y0<w->y1 ? w->y0 : w->y1, bottom=w->y0>w->y1 ? w->y0 : w->y1;
                if (col>=left && col<=right && row>=top && row<=bottom) pixel^=0xFFFFFF;
            }
            c->pixels[y*640+x]=pixel;
        }
    }
    if (source_rows) return;
    if (!w->standalone && w->profile.toolbar) db_paint_toolbar(w,c);
    if (w->font_menu) {
        const struct db_tool *t=&db_tools[DB_TOOL_ZOOM];
        struct du_rect list={t->x,DOSBOX_TOOLBAR,t->w,3*DB_COMBO_ITEM+2};
        du_fill(c,list,DU_WINDOW); db_outline(c,list,DU_DARK);
        for (int i=0;i<3;i++) {
            struct du_rect row={list.x+1,list.y+1+i*DB_COMBO_ITEM,list.w-2,DB_COMBO_ITEM};
            if (w->font_choice==i) du_fill(c,row,DU_SELECT);
            du_text_fit(c,row.x+5,row.y+7,row.w-8,db_tr(db_zoom[i]),w->font_choice==i ? DU_SELECT_INK : DU_INK);
        }
    }
    if (!w->properties) {
        if (w->notice[0]) { du_fill(c,(struct du_rect){0,458,640,22},DU_FACE); du_text_fit(c,5,464,630,w->notice,DU_INK); }
        db_paint_tip(w,c);
        if (w->offer) db_paint_offer(w,c);
        w->dirty=0; return;
    }
    db_paint_sheet(w,c);
    w->dirty=0;
}
static inline void db_paint(struct dosbox_window *w, struct du_canvas *c, const uint32_t *guest)
{ db_paint_rows(w,c,guest,NULL,NULL); }
#endif
