/* Shared DOS properties field model. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_FIELDS_H
#define CIUKI_DOSBOX_FIELDS_H
#include "program.h"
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
#endif
