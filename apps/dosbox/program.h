/* G17: bounded per-executable DOS profiles. Private disk format, not an ABI.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_PROGRAM_H
#define CIUKI_DOSBOX_PROGRAM_H
#include "../../sdk/libciuki/intl_runtime.h"   /* D_() */
#include "settings.h"
#include "autorun.h"
#include <dirent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <fcntl.h>
#include "dosmode_settings.h"
#include "profile_key.h"

#define DOSBOX_PROFILE_MAGIC 0x42504644u /* DFPB: Protected, Suggest CiukiDOS mode, real-mode options */
#define DOSBOX_PROFILE_MAGIC_VA 0x41504644u /* DFPA: outer placement */
#define DOSBOX_PROFILE_MAGIC_V9 0x39504644u
#define DOSBOX_PROFILE_MAGIC_V8 0x38504644u
#define DOSBOX_PROFILE_MAGIC_V7 0x37504644u
#define DOSBOX_PROFILE_MAGIC_V6 0x36504644u
#define DOSBOX_PROFILE_MAGIC_V5 0x35504644u /* DFP5: per-program CPU VME compatibility */
#define DOSBOX_PROFILE_MAGIC_V4 0x34504644u /* DFP4: PIF settings and MS-DOS mode in one record */
#define DOSBOX_PROFILE_MAGIC_V3 0x33504644u /* DFP3 (fx-pif), migrated on load */
#define DOSBOX_PROFILE_MAGIC_V2 0x32504644u /* DFP2 (fx-dosfull: screen usage 3), migrated on load */
#define DOSBOX_PROFILE_MAGIC_V1 0x31504644u /* DFP1, migrated on load */
/* fx-dosfull: Screen usage (Windows 98 Screen tab, "Usage"; Resource Kit
 * ch. 25 "Running Games"). GRAPHICS is the default of every DOS program, as
 * the owner decided on 2026-10-27: its text screens stay in the window and its
 * first graphics mode switches to full screen. The DOS prompt itself starts
 * in a window. FULL is the whole session, text included; EXCLUSIVE requests
 * foreground preference and also pauses this program in the background. */
enum { DOSBOX_SCREEN_WINDOW, DOSBOX_SCREEN_FULL, DOSBOX_SCREEN_EXCLUSIVE, DOSBOX_SCREEN_GRAPHICS };
#define DOSBOX_SCREEN_MAX DOSBOX_SCREEN_GRAPHICS
/* fx-pif (docs/design/dos-program-properties.md "PIF settings"): Program
 * "Run", Font, and the Windows 98 PIF memory choices. Memory values are KB;
 * 0 is Auto, DOSBOX_MEMORY_NONE the EMS/XMS "None" (ciuki/abi.h limits). */
enum { DOSBOX_RUN_NORMAL, DOSBOX_RUN_MINIMIZED, DOSBOX_RUN_MAXIMIZED };
#define DOSBOX_RUN_MAX DOSBOX_RUN_MAXIMIZED
enum { DOSBOX_FONT_RASTER, DOSBOX_FONT_TRUETYPE };
#define DOSBOX_FONT_MAX DOSBOX_FONT_TRUETYPE
#define DOSBOX_MEMORY_NONE CIUKI_DOSVM_LIMIT_NONE
/* Misc "Windows shortcut keys": the keys the system keeps (checked); a
 * cleared key reaches the program. The PIF option bits (ciuki/abi.h). */
#define DOSBOX_WINDOWS_KEYS CIUKI_DOSVM_KEYS
static const uint32_t dosbox_conventional_choices[]={0,160,200,240,280,320,360,400,440,480,520,560,600};
static const uint32_t dosbox_ems_choices[]={0,DOSBOX_MEMORY_NONE,1024,2048,4096,8192,16384};
static const uint32_t dosbox_xms_choices[]={0,DOSBOX_MEMORY_NONE,1024,2048,4096,8192,16384};
static const uint32_t dosbox_dpmi_choices[]={0,1024,2048,4096,8192,16384};
static const uint32_t dosbox_environment_choices[]={0,256,512,1024,2048,4096};
#define DOSBOX_CHOICES(list) ((unsigned)(sizeof(list)/sizeof(*(list))))
static inline int dosbox_choice(const uint32_t *list, unsigned count, uint32_t value)
{ for (unsigned i=0;i<count;i++) if (list[i]==value) return (int)i; return -1; }
struct dosbox_profile {
    uint32_t magic;
    char key[97], command[97], directory[97], batch[97];
    uint32_t close_on_exit, zoom, memory, screen, background;
    uint32_t quickedit, fast_paste, warn, idle;
    /* DFP3 (fx-pif). hotkey: Program "Shortcut key", Windows HOTKEYF form
     * (virtual key | modifiers << 8, as .lnk records), 0 none. */
    uint32_t hotkey, run, conventional, ems, xms, dpmi, font;
    uint32_t screen_saver, mouse_exclusive, windows_keys;
    struct dosbox_dosmode dosmode; /* DFP4: Program > Advanced, saved atomically with the sheet */
    uint32_t disable_vme; /* DFP5: Advanced compatibility; applies next launch */
    uint32_t hide_windows; /* DFP6: Program prevent-detection checkbox */
    uint32_t com[4]; /* DFP7: CIUKI_DOSVM_COM_* persisted by base */
    uint32_t environment, use_hma; /* DFP8, effective before the first EXEC */
    uint32_t toolbar, restore_settings, fast_rom, dynamic_video;
    uint32_t scroll_x, scroll_y; /* remembered viewport, never guest coordinates */
    uint32_t saved_zoom, saved_font, saved_screen, saved_view;
    struct ciuki_desktop_placement placement;
    uint32_t placement_valid;
    /* DFPB (fx-bc-dos2). protect: Memory "Protected" (PIF fGlobalProtect,
     * CREATE CIUKI_DOSVM_BOOT_PROTECT). suggest: Advanced "Suggest CiukiDOS
     * mode as necessary" (PIF fNoSuggestMSDOS cleared). realmode: the
     * DOSBOX_RMOPT_* options Apps.inf or the Configuration dialog asked for. */
    uint32_t protect, suggest, realmode;
};
/* A DFP1/DFP2 record ends before the DFP3 fields. */
#define DOSBOX_PROFILE_V2_BYTES ((size_t)offsetof(struct dosbox_profile,hotkey))
#define DOSBOX_PROFILE_V3_BYTES ((size_t)offsetof(struct dosbox_profile,dosmode))
#define DOSBOX_PROFILE_V4_BYTES ((size_t)offsetof(struct dosbox_profile,disable_vme))
#define DOSBOX_PROFILE_V6_BYTES ((size_t)offsetof(struct dosbox_profile,com))
#define DOSBOX_PROFILE_V5_BYTES ((size_t)offsetof(struct dosbox_profile,hide_windows))
#define DOSBOX_PROFILE_V7_BYTES ((size_t)offsetof(struct dosbox_profile,environment))
#define DOSBOX_PROFILE_V9_BYTES ((size_t)offsetof(struct dosbox_profile,placement))
#define DOSBOX_PROFILE_V8_BYTES ((size_t)offsetof(struct dosbox_profile,toolbar))
#define DOSBOX_PROFILE_VA_BYTES ((size_t)offsetof(struct dosbox_profile,protect))
/* PIF95.H RMOPT_* (PROPPRG dwRealModeFlags): the MS-DOS mode options a
 * program needs; Apps.inf mse/ems/cdr/net/dsk name the same five. */
#define DOSBOX_RMOPT_MOUSE 0x1u
#define DOSBOX_RMOPT_EMS 0x2u
#define DOSBOX_RMOPT_CDROM 0x4u
#define DOSBOX_RMOPT_NETWORK 0x8u
#define DOSBOX_RMOPT_DISKLOCK 0x10u
#define DOSBOX_RMOPT_MASK 0x1Fu

/* fx-pif shortcut keys: the HOTKEYF modifier bits and US key positions the
 * desktop's shortcut hotkeys use (apps/desktop/shell_g18.h shortcut_vk). As
 * in Windows, Esc, Enter, Tab, Print Screen and Backspace are not shortcut
 * keys, a key pressed without Ctrl or Alt gets Ctrl+Alt, and Ctrl+Alt+Del
 * stays the system's. */
#define DOSBOX_HOTKEY_SHIFT 1u
#define DOSBOX_HOTKEY_CONTROL 2u
#define DOSBOX_HOTKEY_ALT 4u
#define DOSBOX_HOTKEY_EXT 8u
static inline unsigned dosbox_hotkey_vk(unsigned code)
{
    static const char letters[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    for (unsigned i=0;i<26;i++) { int shift; if (dosbox_key_for((char)(letters[i]-'A'+'a'),&shift)==code) return (unsigned)letters[i]; }
    if (code>=CIUKI_KEY_1 && code<=CIUKI_KEY_9) return '1'+code-CIUKI_KEY_1;
    if (code==CIUKI_KEY_0) return '0';
    if (code==CIUKI_KEY_SPACE) return ' ';
    if (code>=CIUKI_KEY_F1 && code<=CIUKI_KEY_F10) return 0x70u+code-CIUKI_KEY_F1;
    if (code==CIUKI_KEY_F11 || code==CIUKI_KEY_F12) return 0x7Au+code-CIUKI_KEY_F11;
    switch (code) {
    case CIUKI_KEY_PAGEUP: return 0x21; case CIUKI_KEY_PAGEDOWN: return 0x22;
    case CIUKI_KEY_END: return 0x23; case CIUKI_KEY_HOME: return 0x24;
    case CIUKI_KEY_LEFT: return 0x25; case CIUKI_KEY_UP: return 0x26;
    case CIUKI_KEY_RIGHT: return 0x27; case CIUKI_KEY_DOWN: return 0x28;
    case CIUKI_KEY_INSERT: return 0x2D; case CIUKI_KEY_DELETE: return 0x2E;
    default: return 0;
    }
}
/* The set-1 key of a hotkey's virtual key (0x100 marks an E0 key); 0: none. */
static inline unsigned dosbox_hotkey_code(unsigned vk)
{
    static const uint16_t codes[]={CIUKI_KEY_PAGEUP,CIUKI_KEY_PAGEDOWN,CIUKI_KEY_END,CIUKI_KEY_HOME,CIUKI_KEY_LEFT,
        CIUKI_KEY_UP,CIUKI_KEY_RIGHT,CIUKI_KEY_DOWN,CIUKI_KEY_INSERT,CIUKI_KEY_DELETE,CIUKI_KEY_F1,CIUKI_KEY_F2,
        CIUKI_KEY_F3,CIUKI_KEY_F4,CIUKI_KEY_F5,CIUKI_KEY_F6,CIUKI_KEY_F7,CIUKI_KEY_F8,CIUKI_KEY_F9,CIUKI_KEY_F10,
        CIUKI_KEY_F11,CIUKI_KEY_F12,CIUKI_KEY_0,CIUKI_KEY_1,CIUKI_KEY_2,CIUKI_KEY_3,CIUKI_KEY_4,CIUKI_KEY_5,
        CIUKI_KEY_6,CIUKI_KEY_7,CIUKI_KEY_8,CIUKI_KEY_9,CIUKI_KEY_SPACE};
    if (vk>='A' && vk<='Z') { int shift; return dosbox_key_for((char)(vk-'A'+'a'),&shift); }
    for (unsigned i=0;i<sizeof(codes)/sizeof(*codes);i++) if (dosbox_hotkey_vk(codes[i])==vk) return codes[i];
    return 0;
}
static inline int dosbox_hotkey_valid(uint32_t hotkey)
{
    if (!hotkey) return 1;
    unsigned vk=hotkey&255u, mods=(hotkey>>8)&255u, code=dosbox_hotkey_code(vk);
    if (hotkey>0xFFFu || !code || !(mods&(DOSBOX_HOTKEY_CONTROL|DOSBOX_HOTKEY_ALT))) return 0;
    if (!!(mods&DOSBOX_HOTKEY_EXT)!=(code>=0x100)) return 0;
    return !(vk==0x2E && (mods&(DOSBOX_HOTKEY_CONTROL|DOSBOX_HOTKEY_ALT))==(DOSBOX_HOTKEY_CONTROL|DOSBOX_HOTKEY_ALT));
}
/* The shortcut key a key press sets in the Shortcut key box; 0: not one. */
static inline uint32_t dosbox_hotkey_make(unsigned code, int shift, int ctrl, int alt)
{
    unsigned vk=dosbox_hotkey_vk(code);
    if (!vk) return 0;
    unsigned mods=(shift ? DOSBOX_HOTKEY_SHIFT : 0u)|(ctrl ? DOSBOX_HOTKEY_CONTROL : 0u)|
        (alt ? DOSBOX_HOTKEY_ALT : 0u)|(code>=0x100 ? DOSBOX_HOTKEY_EXT : 0u);
    if (!(mods&(DOSBOX_HOTKEY_CONTROL|DOSBOX_HOTKEY_ALT))) mods|=DOSBOX_HOTKEY_CONTROL|DOSBOX_HOTKEY_ALT;
    uint32_t hotkey=vk|(mods<<8);
    return dosbox_hotkey_valid(hotkey) ? hotkey : 0;
}
static inline void dosbox_hotkey_text(uint32_t hotkey, char *out, size_t size)
{
    unsigned vk=hotkey&255u, mods=hotkey>>8;
    if (!hotkey) { snprintf(out,size,"%s",D_("dosbox", N_("None"))); return; }
    static const char *const nav[]={N_("Page Up"),N_("Page Down"),N_("End"),N_("Home"),N_("Left"),N_("Up"),N_("Right"),N_("Down")};
    char name[24];
    if (vk>=0x70 && vk<=0x7B) snprintf(name,sizeof(name),"F%u",vk-0x6F);
    else if (vk>=0x21 && vk<=0x28) snprintf(name,sizeof(name),"%s",D_("dosbox", nav[vk-0x21]));
    else if (vk==0x2D || vk==0x2E) snprintf(name,sizeof(name),"%s",vk==0x2D ? D_("dosbox", N_("Insert")) : D_("dosbox", N_("Delete")));
    else if (vk==' ') snprintf(name,sizeof(name),"%s",D_("dosbox", N_("Space")));
    else snprintf(name,sizeof(name),"%c",(char)vk);
    snprintf(out,size,"%s%s%s%s",mods&DOSBOX_HOTKEY_CONTROL ? "Ctrl+" : "",mods&DOSBOX_HOTKEY_ALT ? "Alt+" : "",
             mods&DOSBOX_HOTKEY_SHIFT ? D_("dosbox", N_("Shift+")) : "",name);
}

static inline void dosbox_profile_default(struct dosbox_profile *p, const char *command)
{
    memset(p,0,sizeof(*p)); p->magic=DOSBOX_PROFILE_MAGIC;
    (void)dosbox_program_key(command,p->key);
    dosbox_dosmode_default(&p->dosmode,p->key);
    snprintf(p->command,sizeof(p->command),"%s",command);
    p->close_on_exit=1; p->background=1; p->warn=1; p->idle=50;
    p->screen=strcmp(p->key,"@PROMPT") ? DOSBOX_SCREEN_GRAPHICS : DOSBOX_SCREEN_WINDOW;
    p->screen_saver=1; p->windows_keys=DOSBOX_WINDOWS_KEYS;   /* Windows 98 Misc defaults */
    p->hide_windows=1; /* preserve the existing hidden VMM for old programs */
    p->use_hma=1;
    p->toolbar=p->restore_settings=p->fast_rom=p->dynamic_video=1;
    p->suggest=1;   /* Windows 98 Advanced default: Suggest MS-DOS mode as necessary */
}
/* A saved identity is a complete path, not an executable plus arguments.
 * Spaces in it never become part of a typed guest command. */
static inline int dosbox_profile_default_key(struct dosbox_profile *p,const char *key)
{
    char normalized[97];
    if(dosbox_path_key(key,strlen(key),normalized) || strcmp(normalized,key)){errno=EINVAL;return -1;}
    dosbox_profile_default(p,key);strcpy(p->key,key);
    if(strchr(key,' '))p->command[0]=0; /* Only the launcher's FAT alias is typable. */
    dosbox_dosmode_default(&p->dosmode,key);
    p->screen=strcmp(key,"@PROMPT") ? DOSBOX_SCREEN_GRAPHICS : DOSBOX_SCREEN_WINDOW;
    return 0;
}
static inline int dosbox_profile_path(const char *key, char *path, size_t size)
{
    uint64_t hash=UINT64_C(14695981039346656037);
    for (const unsigned char *s=(const unsigned char *)key;*s;s++) { hash^=*s; hash*=UINT64_C(1099511628211); }
    int n=dosbox_settings_spell(snprintf(path,size,DOSBOX_SETTINGS_DIR "/dos-program-%016llx.cfg",(unsigned long long)hash),path,size);
    if (n<0 || (size_t)n>=size) { errno=ENAMETOOLONG; return -1; }
    return 0;
}
static inline int dosbox_profile_text(const char *s, size_t size)
{
    const char *end=memchr(s,0,size); if (!end) return 0;
    for (;s<end;s++) { int shift; if (!dosbox_key_for(*s,&shift)) return 0; }
    return 1;
}
static inline int dosbox_profile_valid(const struct dosbox_profile *p)
{
    if (p->magic!=DOSBOX_PROFILE_MAGIC || !memchr(p->key,0,sizeof(p->key)) || !p->key[0] ||
        !dosbox_profile_text(p->command,sizeof(p->command)) ||
        !dosbox_profile_text(p->directory,sizeof(p->directory)) ||
        !dosbox_profile_text(p->batch,sizeof(p->batch))) return 0;
    /* Paths are arguments, never shell syntax. Keep them unambiguous. */
    static const char forbidden[]=" \"&|<>";
    if (strpbrk(p->directory,forbidden) || strpbrk(p->batch,forbidden)) return 0;
    if (p->command[0]) {
        char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
        if (dosbox_command_lines(p->command,lines)<0) return 0;
    }
    if (p->directory[0] && strlen(p->directory)>DOSBOX_COMMAND_MAX-3) return 0;
    for (unsigned i=0;i<4;i++) if (p->com[i]>CIUKI_DOSVM_COM_MAX) return 0;
    return p->close_on_exit<=1 && p->zoom<=2 && p->memory<=1 && p->screen<=DOSBOX_SCREEN_MAX &&
           p->background<=1 && p->quickedit<=1 && p->fast_paste<=1 && p->warn<=1 && p->idle<=100 &&
           dosbox_hotkey_valid(p->hotkey) && p->run<=DOSBOX_RUN_MAX && p->font<=DOSBOX_FONT_MAX &&
           dosbox_choice(dosbox_conventional_choices,DOSBOX_CHOICES(dosbox_conventional_choices),p->conventional)>=0 &&
           dosbox_choice(dosbox_ems_choices,DOSBOX_CHOICES(dosbox_ems_choices),p->ems)>=0 &&
           dosbox_choice(dosbox_xms_choices,DOSBOX_CHOICES(dosbox_xms_choices),p->xms)>=0 &&
           dosbox_choice(dosbox_dpmi_choices,DOSBOX_CHOICES(dosbox_dpmi_choices),p->dpmi)>=0 &&
           dosbox_choice(dosbox_environment_choices,DOSBOX_CHOICES(dosbox_environment_choices),p->environment)>=0 && p->use_hma<=1 &&
           p->toolbar<=1 && p->restore_settings<=1 && p->fast_rom<=1 && p->dynamic_video<=1 &&
           p->scroll_x<=128 && p->scroll_y<=119 &&
           p->saved_zoom<=2 && p->saved_font<=DOSBOX_FONT_MAX && p->saved_screen<=DOSBOX_SCREEN_MAX && p->saved_view<=1 && p->placement_valid<=1 && p->placement.show<=CIUKI_DESKTOP_SHOW_FLAGS &&
           p->placement.x>=-8192 && p->placement.x<=8192 && p->placement.y>=-8192 && p->placement.y<=8192 &&
           p->placement.normal_x>=-8192 && p->placement.normal_x<=8192 &&
           p->placement.normal_y>=-8192 && p->placement.normal_y<=8192 &&
           p->screen_saver<=1 && p->mouse_exclusive<=1 && p->disable_vme<=1 && p->hide_windows<=1 && !(p->windows_keys&~DOSBOX_WINDOWS_KEYS) &&
           p->protect<=1 && p->suggest<=1 && !(p->realmode&~DOSBOX_RMOPT_MASK) &&
           dosbox_dosmode_valid(&p->dosmode) && !strcmp(p->dosmode.key,p->key);
}
/* 1 loaded, 0 missing, -1 invalid/I/O. The caller keeps complete defaults. */
static inline int dosbox_profile_load(struct dosbox_profile *p)
{
    /* A profile with its DOS mode settings is about 2.6 KiB: the working
     * copy lives on the heap (the target's frame limit is 4 KiB). */
    char path[192];
    if (dosbox_profile_path(p->key,path,sizeof(path))) return -1;
    FILE *f=fopen(path,"rb");
    if (!f) {
        if (errno!=ENOENT) return -1;
        /* fx-dosmode used a companion even without a G17 program profile. */
        return dosbox_dosmode_load(&p->dosmode)<0 ? -1 : 0;
    }
    struct dosbox_profile *next=calloc(1,sizeof(*next));
    if (!next) { fclose(f); errno=ENOMEM; return -1; }
    size_t n=fread(next,1,sizeof(*next),f);
    int extra=fgetc(f), error=ferror(f), close_error=fclose(f);
    if (extra!=EOF || error || close_error || !memchr(next->key,0,sizeof(next->key)) || strcmp(next->key,p->key)) {
        free(next); errno=EINVAL; return -1;
    }
    /* fx-dosfull: a DFP1 record had no usage of its own: "Window" was its
     * default, so a program's Window becomes the new default; an explicit
     * full-screen choice (1, 2) is kept. The prompt keeps its window. */
    if (n==DOSBOX_PROFILE_V2_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V1 && next->screen<=DOSBOX_SCREEN_EXCLUSIVE) {
        next->magic=DOSBOX_PROFILE_MAGIC_V2;
        if (next->screen==DOSBOX_SCREEN_WINDOW && memchr(next->key,0,sizeof(next->key)) && strcmp(next->key,"@PROMPT"))
            next->screen=DOSBOX_SCREEN_GRAPHICS;
    }
    /* fx-pif: a DFP2 record gets the Windows 98 defaults of the new fields. */
    if (n==DOSBOX_PROFILE_V2_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V2) {
        next->magic=DOSBOX_PROFILE_MAGIC_V3; next->screen_saver=1; next->windows_keys=DOSBOX_WINDOWS_KEYS;
        n=DOSBOX_PROFILE_V3_BYTES;
    }
    /* One migration path: DFP1 -> DFP2 -> DFP3 -> DFP4. A DFP4 record
     * already owns its mode settings; a leftover DFM1 never overrides it. */
    if (n==DOSBOX_PROFILE_V3_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V3) {
        next->magic=DOSBOX_PROFILE_MAGIC_V4;
        dosbox_dosmode_default(&next->dosmode,next->key);
        if (dosbox_dosmode_load(&next->dosmode)<0) { int e=errno; free(next); errno=e; return -1; }
        n=DOSBOX_PROFILE_V4_BYTES;
    }
    /* Older profiles default to CPU-detected VME. Keep the whole sheet in
     * one atomic record; no separate compatibility settings file. */
    if (n==DOSBOX_PROFILE_V4_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V4) {
        next->magic=DOSBOX_PROFILE_MAGIC_V5; next->disable_vme=0;
        n=DOSBOX_PROFILE_V5_BYTES;
    }
    if (n==DOSBOX_PROFILE_V5_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V5) {
        next->magic=DOSBOX_PROFILE_MAGIC_V6; next->hide_windows=1;
        n=DOSBOX_PROFILE_V6_BYTES;
    }
    if (n==DOSBOX_PROFILE_V6_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V6) {
        next->magic=DOSBOX_PROFILE_MAGIC_V7;
        n=DOSBOX_PROFILE_V7_BYTES;
    }
    if (n==DOSBOX_PROFILE_V7_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V7) {
        next->magic=DOSBOX_PROFILE_MAGIC_V8;next->use_hma=1;
        n=DOSBOX_PROFILE_V8_BYTES;
    }
    if (n==DOSBOX_PROFILE_V8_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V8) {
        next->magic=DOSBOX_PROFILE_MAGIC_V9;
        next->toolbar=next->restore_settings=next->fast_rom=next->dynamic_video=1;
        n=DOSBOX_PROFILE_V9_BYTES;
    }
    if (n==DOSBOX_PROFILE_V9_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_V9) {
        next->magic=DOSBOX_PROFILE_MAGIC_VA; n=DOSBOX_PROFILE_VA_BYTES;
    }
    /* fx-bc-dos2: DFPA gains Protected off, Suggest on, no real-mode options. */
    if (n==DOSBOX_PROFILE_VA_BYTES && next->magic==DOSBOX_PROFILE_MAGIC_VA) {
        next->magic=DOSBOX_PROFILE_MAGIC; next->protect=0; next->suggest=1; next->realmode=0; n=sizeof(*next);
    }
    if (n!=sizeof(*next) || !dosbox_profile_valid(next)) {
        free(next); errno=EINVAL; return -1;
    }
    *p=*next; free(next); return 1;
}
static inline void dosbox_profile_cpu(const struct dosbox_profile *p, struct ciuki_dosvm_command *c)
{
    c->cpu_flags=p->disable_vme ? CIUKI_DOSVM_CPU_DISABLE_VME : 0;
    c->boot.environment_bytes=p->environment;
    c->boot.flags=(p->use_hma ? 0 : CIUKI_DOSVM_BOOT_NO_HMA)|
        (p->fast_rom ? 0 : CIUKI_DOSVM_BOOT_SLOW_VIDEO)|
        (p->dynamic_video ? 0 : CIUKI_DOSVM_BOOT_RETAIN_VIDEO)|
        (p->protect ? CIUKI_DOSVM_BOOT_PROTECT : 0);
    c->port_routes=0;
    for (unsigned i=0;i<4;i++) c->port_routes|=p->com[i]<<(4*i);
}
static inline int dosbox_profile_save(const struct dosbox_profile *p)
{
    if (!dosbox_profile_valid(p)) { errno=EINVAL; return -1; }
    char path[192],temp[224];
    if (dosbox_profile_path(p->key,path,sizeof(path))) return -1;
    /* Refuse hash collisions; a malformed profile for this name can be repaired. */
    FILE *old=fopen(path,"rb");
    if (old) {
        /* Every record version begins with the magic and the key. */
        union { struct { uint32_t magic; char key[97]; } head; unsigned char bytes[DOSBOX_PROFILE_V2_BYTES]; } previous;
        size_t n=fread(&previous,1,sizeof(previous),old); int error=ferror(old); fclose(old);
        if (error) { errno=EIO; return -1; }
        if (n>=DOSBOX_PROFILE_V2_BYTES && memchr(previous.head.key,0,sizeof(previous.head.key)) && strcmp(previous.head.key,p->key)) {
            errno=EEXIST; return -1;
        }
    } else if (errno!=ENOENT) return -1;
    char folder[96];
    if (mkdir(dosbox_settings_dir(folder,sizeof(folder)),0755) && errno!=EEXIST) return -1;
    snprintf(temp,sizeof(temp),"%s.tmp.%lu",path,(unsigned long)getpid());
    int fd=open(temp,O_WRONLY|O_CREAT|O_EXCL,0600); if (fd<0) return -1;
    const unsigned char *bytes=(const unsigned char *)p; size_t at=0;
    while (at<sizeof(*p)) {
        ssize_t n=write(fd,bytes+at,sizeof(*p)-at);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { int e=n<0 ? errno : EIO; close(fd); unlink(temp); errno=e; return -1; }
        at+=(size_t)n;
    }
    if (fsync(fd)) { int e=errno; close(fd); unlink(temp); errno=e; return -1; }
    if (close(fd)) { int e=errno; unlink(temp); errno=e; return -1; }
    if (rename(temp,path)) { int e=errno; unlink(temp); errno=e; return -1; }
    return 0;
}
/* fx-pif: store only the mouse settings the window menu toggles (QuickEdit,
 * Exclusive mode), as dosbox_profile_usage_save stores the usage: a program
 * without a profile keeps its launcher's command. */
static inline int dosbox_profile_mouse_save(const char *key, uint32_t quickedit, uint32_t exclusive)
{
    struct dosbox_profile p;
    if (quickedit>1 || exclusive>1) { errno=EINVAL; return -1; }
    if (dosbox_profile_default_key(&p,key)) return -1;
    int loaded=dosbox_profile_load(&p);
    if (loaded<0) return -1;
    if (!loaded) p.command[0]=0;
    p.quickedit=quickedit; p.mouse_exclusive=exclusive;
    return dosbox_profile_save(&p);
}
/* fx-dosfull: the usage after the user's own switch (Alt+Enter, the toolbar
 * or the window menu), as Windows 98 remembers the mode a program last used.
 * Back to the window is Window. Into full screen from Window: graphics full
 * screen when the program is in a graphics mode, else the whole session; a
 * text screen chosen full screen also widens graphics-only usage. */
static inline uint32_t dosbox_usage_after(uint32_t usage, int fullscreen, int graphics)
{
    if (!fullscreen) return DOSBOX_SCREEN_WINDOW;
    if (usage==DOSBOX_SCREEN_WINDOW) return graphics ? DOSBOX_SCREEN_GRAPHICS : DOSBOX_SCREEN_FULL;
    if (usage==DOSBOX_SCREEN_GRAPHICS && !graphics) return DOSBOX_SCREEN_FULL;
    return usage;
}
static inline const char *dosbox_usage_name(uint32_t usage)
{
    static const char *const names[]={"window","full","exclusive","graphics"};
    return usage<=DOSBOX_SCREEN_MAX ? names[usage] : "invalid";
}
/* Store only the usage of the program named by key. Every other stored field
 * is kept; a program without a stored profile gets the defaults with an
 * empty command line, which keeps the command its launcher types (a Games
 * entry's arguments, a shortcut's), rather than freezing this launch's one. */
static inline int dosbox_profile_usage_save(const char *key, uint32_t usage)
{
    struct dosbox_profile p;
    if (usage>DOSBOX_SCREEN_MAX) { errno=EINVAL; return -1; }
    if (dosbox_profile_default_key(&p,key)) return -1;
    int loaded=dosbox_profile_load(&p);
    if (loaded<0) return -1;
    if (!loaded) p.command[0]=0;
    if (!p.restore_settings) return 0;
    if (!p.saved_view) { p.saved_zoom=p.zoom; p.saved_font=p.font; }
    p.saved_screen=usage; p.saved_view=1;
    return dosbox_profile_save(&p);
}
/* Keep automatic window-state updates separate from the configured Font
 * and Screen defaults. Clearing Restore affects the next launch without
 * discarding the previous state or undoing explicit property edits. */
static inline int dosbox_profile_view_save(const struct dosbox_profile *view,unsigned x,unsigned y)
{
    if (!view->restore_settings) return 0;
    struct dosbox_profile p;
    if (dosbox_profile_default_key(&p,view->key)) return -1;
    int loaded=dosbox_profile_load(&p);
    if (loaded<0) return -1;
    if (!loaded) { p=*view; p.command[0]=0; }
    if (!p.restore_settings) return 0;
    p.saved_zoom=view->zoom; p.saved_font=view->font; p.saved_screen=view->screen; p.saved_view=1;
    p.scroll_x=x; p.scroll_y=y;
    p.placement=view->placement;p.placement_valid=view->placement_valid;
    return dosbox_profile_save(&p);
}
static inline void dosbox_profile_view_clamp(const struct dosbox_profile *p,unsigned *x,unsigned *y)
{
    unsigned height=p->toolbar ? 452u : 480u;
    unsigned max_x=p->zoom==2 ? 128u : 0u;
    unsigned max_y=p->zoom==2 ? 479u-(height-1u)*100u/125u : p->zoom ? 480u-height : 0u;
    if (*x>max_x) *x=max_x;
    if (*y>max_y) *y=max_y;
}
static inline void dosbox_profile_view_restore(struct dosbox_profile *p,unsigned *x,unsigned *y)
{
    *x=*y=0;
    if (!p->restore_settings || !p->saved_view) return;
    p->zoom=p->saved_zoom; p->font=p->saved_font; p->screen=p->saved_screen;
    *x=p->scroll_x; *y=p->scroll_y;
    dosbox_profile_view_clamp(p,x,y);
}
static inline uint32_t dosbox_profile_run(const struct dosbox_profile *p)
{
    if(!p->restore_settings || !p->placement_valid)return p->run;
    return p->placement.show&CIUKI_DESKTOP_MINIMIZED ? DOSBOX_RUN_MINIMIZED :
           p->placement.show&CIUKI_DESKTOP_MAXIMIZED ? DOSBOX_RUN_MAXIMIZED : DOSBOX_RUN_NORMAL;
}
/* fx-pif: the stored programs with a Program "Shortcut key", for the
 * desktop's shortcut keys (the PIF hotkey starts the program, or switches
 * to its window when it runs). command is what to type (the stored command
 * line, else the program); name its window title. At most cap entries. */
struct dosbox_hotkey_entry { uint32_t hotkey; char command[97], name[16]; };
static inline unsigned dosbox_profile_hotkeys(struct dosbox_hotkey_entry *out, unsigned cap)
{
    char folder[96];
    DIR *dir=opendir(dosbox_settings_dir(folder,sizeof(folder))); if (!dir) return 0;
    unsigned n=0; struct dirent *e;
    while (n<cap && (e=readdir(dir))) {
        if (strncmp(e->d_name,"dos-program-",12) || strlen(e->d_name)!=32 || strcmp(e->d_name+28,".cfg")) continue;
        char path[192], expect[192]; struct dosbox_profile p;
        int len=dosbox_settings_spell(snprintf(path,sizeof(path),DOSBOX_SETTINGS_DIR "/%s",e->d_name),path,sizeof(path));
        if (len<0 || (size_t)len>=sizeof(path)) continue;
        FILE *f=fopen(path,"rb"); if (!f) continue;
        size_t got=fread(&p,1,sizeof(p),f); int extra=fgetc(f), error=ferror(f); fclose(f);
        if (error || got<DOSBOX_PROFILE_V2_BYTES || extra!=EOF || !memchr(p.key,0,sizeof(p.key)) ||
            !strcmp(p.key,"@PROMPT") || dosbox_profile_path(p.key,expect,sizeof(expect)) || strcmp(expect,path) ||
            dosbox_profile_load(&p)!=1 || !p.hotkey) continue;
        int taken=0; for (unsigned k=0;k<n;k++) taken|=out[k].hotkey==p.hotkey;
        if (taken) continue;
        out[n].hotkey=p.hotkey;
        snprintf(out[n].command,sizeof(out[n].command),"%s",p.command[0] ? p.command : p.key);
        const char *base=strrchr(p.key,'\\'); base=base ? base+1 : strchr(p.key,':') ? strchr(p.key,':')+1 : p.key;
        snprintf(out[n].name,sizeof(out[n].name),"%.15s",base);
        char *dot=strrchr(out[n].name,'.'); if (dot && dot!=out[n].name) *dot=0;
        n++;
    }
    closedir(dir); return n;
}
/* 1: an MS-DOS program the desktop starts in a DOS Box (desk_w32_identify:
 * MZ without a PE header, or a non-empty .COM/.BAT); 0: not; -1: errno. */
static inline int dosbox_dos_program(const char *path)
{
    FILE *f=fopen(path,"rb"); if (!f) return -1;
    unsigned char h[64]; size_t n=fread(h,1,sizeof(h),f);
    int dos=0;
    if (n>=2 && h[0]=='M' && h[1]=='Z') {
        dos=1;
        if (n==sizeof(h)) {
            uint32_t at=(uint32_t)h[60]|(uint32_t)h[61]<<8|(uint32_t)h[62]<<16|(uint32_t)h[63]<<24;
            unsigned char sig[4];
            if (at>=64 && at<=16u*1024u*1024u && !fseek(f,(long)at,SEEK_SET) && fread(sig,1,4,f)==4 && !memcmp(sig,"PE\0\0",4)) dos=0;
        }
    } else if (n>=2 && h[0]==0x7f && h[1]=='E') dos=0;
    else {
        size_t len=strlen(path);
        if (n && len>=4 && path[len-4]=='.') {
            char ext[4]; for (unsigned i=0;i<3;i++) { char c=path[len-3+i]; ext[i]=(char)(c>='a' && c<='z' ? c-32 : c); }
            ext[3]=0; dos=!strcmp(ext,"COM") || !strcmp(ext,"BAT");
        }
    }
    int error=ferror(f); if (fclose(f)) error=1;
    if (error) { errno=EIO; return -1; }
    return dos;
}
/* Prefix commands wait for the actual prompt, just like existing CD steps.
 * The final command's Enter remains the only LAUNCH arm point. */
static inline int dosbox_profile_line(const char *line, struct dosbox_key *keys, unsigned at, unsigned capacity)
{
    for (size_t i=0;;i++) {
        int shift=0;
        unsigned code=line[i] ? dosbox_key_for(line[i],&shift) : CIUKI_KEY_ENTER;
        if (!code || at+4>capacity) return -1;
        uint16_t group=(uint16_t)at, main=(uint16_t)(at+!!shift);
        if (shift) keys[at++]=(struct dosbox_key){CIUKI_KEY_LEFTSHIFT,1,0,group,main};
        keys[at++]=(struct dosbox_key){(uint16_t)code,1,0,group,main};
        keys[at++]=(struct dosbox_key){(uint16_t)code,0,(uint8_t)!line[i],group,main};
        if (shift) keys[at++]=(struct dosbox_key){CIUKI_KEY_LEFTSHIFT,0,0,group,main};
        if (!line[i]) break;
    }
    return (int)at;
}
/* fx-dosmode: key events appended after `at` others keep their focus-resume
 * groups (dosbox_resume) relative to the whole list. */
static inline void dosbox_keys_rebase(struct dosbox_key *keys, unsigned count, unsigned at)
{ for (unsigned j=0;j<count;j++) { keys[j].group=(uint16_t)(keys[j].group+at); keys[j].main=(uint16_t)(keys[j].main+at); } }
static inline int dosbox_profile_keys(const struct dosbox_profile *p, struct dosbox_key *keys, unsigned capacity)
{
    unsigned at=0;
    if (!dosbox_profile_valid(p)) return -1;
    const char *prefix[]={p->directory,p->batch};
    for (unsigned i=0;i<2;i++) if (*prefix[i]) {
        char line[100];
        if (!i && prefix[i][1]==':') {
            char drive[3]={prefix[i][0],':',0};
            int n=dosbox_profile_line(drive,keys,at,capacity);
            if (n<0) return -1;
            at=(unsigned)n;
        }
        snprintf(line,sizeof(line),"%s%s",i ? "" : "CD ",prefix[i]);
        int n=dosbox_profile_line(line,keys,at,capacity);
        if (n<0) return -1;
        at=(unsigned)n;
    }
    if (*p->command) {
        /* An explicit working directory must win over the auto-CD convenience. */
        const char *line=p->command;
        if (p->directory[0]) {
            /* A full executable path is valid at any working directory. */
            int n=dosbox_profile_line(line,keys,at,capacity);
            if (n<0) return -1;
            at=(unsigned)n;
        } else {
            int n=dosbox_command_keys(line,keys+at,capacity-at); if (n<0) return -1;
            /* Rebase focus-resume indices from the appended command. */
            for (unsigned j=0;j<(unsigned)n;j++) { keys[at+j].group+=(uint16_t)at; keys[at+j].main+=(uint16_t)at; }
            at+=(unsigned)n;
        }
    }
    return (int)at;
}
#endif
