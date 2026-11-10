/* fx-pif: Windows program information files (.PIF) for DOS program profiles.
 * The CiukiOS profile (program.h) stays the storage; a PIF next to the
 * executable is imported once, when the program has no profile yet (Windows
 * 98 looks for the PIF in the program's folder first, Resource Kit ch. 25
 * "Changing PIF Files"), and the Properties sheet writes one on request.
 *
 * Layout: the basic section (0000h-0170h) and the record chain from the
 * "MICROSOFT PIFEX" header at 0171h, as Wine reads it
 * (programs/winevdm/winevdm.c pifhead_t, recordhead_t, pif386rec_t) and as
 * Sergey Merzlikin measured every Windows version ("The PIF file format in
 * various Windows versions", smsoft.ru/en/pifdoc.htm, 2000): "WINDOWS 286
 * 3.0" (6 bytes), "WINDOWS 386 3.0" (68h) and "WINDOWS VMM 4.0" (1ACh). The
 * prevent-detection flag is fWinLie 01000000h of PfW386Flags (Geoff Chappell,
 * "Interrupt 2Fh Function 1600h"). docs/design/dos-program-properties.md has
 * the field table and the decisions. Pure codec plus bounded file helpers.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_PIF_H
#define CIUKI_DOSBOX_PIF_H
#include "program.h"
#include <dirent.h>
#include <stdlib.h>
#include <strings.h>

/* The native root that C: names (host tests point it at a fixture tree). */
#ifndef DOSBOX_PIF_ROOT
#define DOSBOX_PIF_ROOT ""
#endif
#define DOSBOX_PIF_BASIC 0x171u            /* basic section, also the record of PIFEX */
#define DOSBOX_PIF_HEAD 0x16u              /* record header: name[16], next, start, size */
#define DOSBOX_PIF_286 6u
#define DOSBOX_PIF_386 0x68u
#define DOSBOX_PIF_VMM 0x1ACu
#define DOSBOX_PIF_AT_286 (DOSBOX_PIF_BASIC+DOSBOX_PIF_HEAD)
#define DOSBOX_PIF_AT_386 (DOSBOX_PIF_AT_286+DOSBOX_PIF_HEAD+DOSBOX_PIF_286)
#define DOSBOX_PIF_AT_VMM (DOSBOX_PIF_AT_386+DOSBOX_PIF_HEAD+DOSBOX_PIF_386)
#define DOSBOX_PIF_BYTES (DOSBOX_PIF_AT_VMM+DOSBOX_PIF_HEAD+DOSBOX_PIF_VMM)   /* 995 */
#define DOSBOX_PIF_MAX 8192u               /* NT 4.0 sections included, with room */
#define DOSBOX_PIF_RECORDS 16u
/* "WINDOWS 386 3.0" PfW386Flags (offset 10h). */
#define DOSBOX_PIF_BACKGROUND 0x2u
#define DOSBOX_PIF_FULLSCREEN 0x8u
#define DOSBOX_PIF_IDLE 0x1000u
#define DOSBOX_PIF_NO_HMA 0x2000u
#define DOSBOX_PIF_HOTKEY 0x4000u
#define DOSBOX_PIF_EMS_LOCKED 0x8000u
#define DOSBOX_PIF_XMS_LOCKED 0x10000u
#define DOSBOX_PIF_FAST_PASTE 0x20000u
#define DOSBOX_PIF_MINIMIZED 0x100000u
#define DOSBOX_PIF_MAXIMIZED 0x200000u
#define DOSBOX_PIF_WINLIE 0x1000000u

static inline unsigned dosbox_pif_u16(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static inline uint32_t dosbox_pif_u32(const uint8_t *p) { return dosbox_pif_u16(p)|(uint32_t)dosbox_pif_u16(p+2)<<16; }
static inline void dosbox_pif_w16(uint8_t *p, unsigned v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static inline void dosbox_pif_w32(uint8_t *p, uint32_t v) { dosbox_pif_w16(p,v&0xFFFFu); dosbox_pif_w16(p+2,v>>16); }
/* A NUL-terminated fixed field as a C string, trailing blanks removed; an
 * unterminated field (malformed: the PIF terminates these) reads as empty. */
static inline void dosbox_pif_text(const uint8_t *field, size_t size, char *out, size_t out_size)
{
    size_t n=0;
    while (n<size && n+1<out_size && field[n]) { out[n]=(char)field[n]; n++; }
    if (n==size || (n<size && field[n])) n=0;
    out[n]=0;
    while (n && out[n-1]==' ') out[--n]=0;
}
static inline void dosbox_pif_put(uint8_t *field, size_t size, const char *text)
{ size_t n=strlen(text); if (n>=size) n=size-1; memcpy(field,text,n); }
/* A limit in KB from a PIF field: 0FFFFh is Auto, 0 is None (EMS, XMS);
 * any other value takes the largest Windows 98 choice not above it, and at
 * least the smallest one. */
static inline uint32_t dosbox_pif_limit(unsigned kb, const uint32_t *choices, unsigned count, int none)
{
    if (kb==0xFFFFu) return 0;
    if (!kb) return none ? DOSBOX_MEMORY_NONE : 0;
    uint32_t best=0;
    for (unsigned i=0;i<count;i++) if (choices[i] && choices[i]!=DOSBOX_MEMORY_NONE && (choices[i]<=kb || !best)) best=choices[i];
    return best;
}
static inline unsigned dosbox_pif_kb(uint32_t value) { return value==DOSBOX_MEMORY_NONE ? 0u : value ? value : 0xFFFFu; }
static inline const char *dosbox_pif_base(const char *path)
{ const char *s=strrchr(path,'\\'); s=s ? s+1 : path; const char *c=strchr(s,':'); return c ? c+1 : s; }

/* Import the PIF bytes into p, whose key and defaults are set. The command
 * is taken only when the PIF names this program; any field the profile
 * cannot hold keeps its default. 0, or -1 with errno EINVAL. */
static inline int dosbox_pif_import(const uint8_t *d, size_t n, struct dosbox_profile *p)
{
    if (n<DOSBOX_PIF_BASIC+DOSBOX_PIF_HEAD || n>DOSBOX_PIF_MAX ||
        memcmp(d+DOSBOX_PIF_BASIC,"MICROSOFT PIFEX",16)) { errno=EINVAL; return -1; }
    const uint8_t *r386=NULL, *vmm=NULL;
    unsigned at=dosbox_pif_u16(d+DOSBOX_PIF_BASIC+16), records=0;
    while (!(at&0x8000u)) {                 /* FFFFh ends the chain (Wine: any offset with bit 15) */
        if (++records>DOSBOX_PIF_RECORDS || at<DOSBOX_PIF_BASIC+DOSBOX_PIF_HEAD || (size_t)at+DOSBOX_PIF_HEAD>n ||
            !memchr(d+at,0,16)) { errno=EINVAL; return -1; }
        unsigned start=dosbox_pif_u16(d+at+18), size=dosbox_pif_u16(d+at+20);
        if ((size_t)start+size>n) { errno=EINVAL; return -1; }
        if (!strcmp((const char *)d+at,"WINDOWS 386 3.0") && size>=DOSBOX_PIF_386) r386=d+start;
        if (!strcmp((const char *)d+at,"WINDOWS VMM 4.0") && size>=DOSBOX_PIF_VMM) vmm=d+start;
        at=dosbox_pif_u16(d+at+16);
    }
    struct dosbox_profile *q=malloc(sizeof(*q));   /* about 2.6 KiB, beyond the 4 KiB frame */
    if (!q) { errno=ENOMEM; return -1; }
    *q=*p;
    char program[64], params[65], dir[65];
    dosbox_pif_text(d+0x24,63,program,sizeof(program));
    dosbox_pif_text(r386 ? r386+0x28 : d+0xA5,64,params,sizeof(params));
    dosbox_pif_text(d+0x65,64,dir,sizeof(dir));
    /* The program: its own PIF names it (by path or file name). */
    if (program[0] && !strcasecmp(dosbox_pif_base(program),dosbox_pif_base(q->key))) {
        char command[sizeof(q->command)]={0}; /* full-buffer copy into the saved profile */
        int len=snprintf(command,sizeof(command),"%s%s%s",q->key,params[0] ? " " : "",params);
        char lines[DOSBOX_LINES_MAX][DOSBOX_COMMAND_MAX+4];
        if (len>0 && (size_t)len<sizeof(command) && dosbox_command_lines(command,lines)>0) memcpy(q->command,command,sizeof(command));
    }
    char kept[sizeof(q->directory)];   /* a field that would make the profile invalid stays as it was */
    memcpy(kept,q->directory,sizeof(kept));
    for (char *s=dir;*s;s++) if (*s>='a' && *s<='z') *s=(char)(*s-32);
    snprintf(q->directory,sizeof(q->directory),"%s",dir);
    if (!dosbox_profile_valid(q)) memcpy(q->directory,kept,sizeof(kept));
    q->close_on_exit=(d[0x63]&0x10u)!=0;
    uint32_t flags=r386 ? dosbox_pif_u32(r386+0x10) : 0;
    if (r386) {
        q->background=(flags&DOSBOX_PIF_BACKGROUND)!=0;
        q->hide_windows=(flags&DOSBOX_PIF_WINLIE)!=0;
        q->use_hma=!(flags&DOSBOX_PIF_NO_HMA);
        q->fast_rom=!!(dosbox_pif_u32(r386+0x14)&1u);
        q->dynamic_video=!(dosbox_pif_u32(r386+0x14)&0x80u);
        q->fast_paste=(flags&DOSBOX_PIF_FAST_PASTE)!=0;
        q->windows_keys=DOSBOX_WINDOWS_KEYS&~(flags&DOSBOX_WINDOWS_KEYS);
        q->memory=(flags&(DOSBOX_PIF_EMS_LOCKED|DOSBOX_PIF_XMS_LOCKED)) ? 1 : 0;
        q->run=flags&DOSBOX_PIF_MINIMIZED ? DOSBOX_RUN_MINIMIZED : flags&DOSBOX_PIF_MAXIMIZED ? DOSBOX_RUN_MAXIMIZED : DOSBOX_RUN_NORMAL;
        unsigned conventional=dosbox_pif_u16(r386);
        q->conventional=conventional>=640u ? 0 : conventional<160u ? 160u : conventional/40u*40u;
        q->ems=dosbox_pif_limit(dosbox_pif_u16(r386+8),dosbox_ems_choices,DOSBOX_CHOICES(dosbox_ems_choices),1);
        q->xms=dosbox_pif_limit(dosbox_pif_u16(r386+12),dosbox_xms_choices,DOSBOX_CHOICES(dosbox_xms_choices),1);
        if ((flags&DOSBOX_PIF_HOTKEY) && dosbox_pif_u16(r386+0x1C)) {
            /* Scan code, modifiers (Shift 3, Ctrl 4, Alt 8), E0 flag (Microsoft KB Q37617). */
            unsigned scan=dosbox_pif_u16(r386+0x18)&0xFFu, mods=dosbox_pif_u16(r386+0x1A), ext=dosbox_pif_u16(r386+0x1E)&1u;
            unsigned code=scan|(ext ? 0x100u : 0u), vk=dosbox_hotkey_vk(code);
            uint32_t hotkey=vk|(((mods&3u) ? DOSBOX_HOTKEY_SHIFT : 0u)|((mods&4u) ? DOSBOX_HOTKEY_CONTROL : 0u)|
                ((mods&8u) ? DOSBOX_HOTKEY_ALT : 0u)|(ext ? DOSBOX_HOTKEY_EXT : 0u))<<8;
            if (vk && dosbox_hotkey_valid(hotkey)) q->hotkey=hotkey;
        }
    }
    int full=(flags&DOSBOX_PIF_FULLSCREEN)!=0;
    if (vmm) {
        unsigned program_flags=dosbox_pif_u16(vmm+0xAA), keys=dosbox_pif_u16(vmm+0xC4), mouse=dosbox_pif_u16(vmm+0xD6);
        char batch[81];
        q->background=(program_flags&0x2u)!=0;
        q->warn=!(program_flags&0x10u);
        q->screen_saver=!(program_flags&0x20u);
        q->idle=dosbox_pif_u16(vmm+0xB6)>100u ? 100u : dosbox_pif_u16(vmm+0xB6);
        full=full || (dosbox_pif_u16(vmm+0xB8)&0x100u);
        q->fast_paste=keys&1u;
        q->windows_keys=DOSBOX_WINDOWS_KEYS&~(keys&DOSBOX_WINDOWS_KEYS);
        q->quickedit=!(mouse&1u);
        q->mouse_exclusive=(mouse&2u)!=0;
        q->font=(dosbox_pif_u16(vmm+0xDE)&0x800u) ? DOSBOX_FONT_TRUETYPE : DOSBOX_FONT_RASTER;
        q->fast_rom=!!(dosbox_pif_u16(vmm+0xB8)&1u);
        q->dynamic_video=!(dosbox_pif_u16(vmm+0xB8)&0x80u);
        q->toolbar=!!(dosbox_pif_u16(vmm+0x12C)&2u);
        q->restore_settings=!(dosbox_pif_u16(vmm+0x12E)&1u);
        q->saved_view=0;
        unsigned dpmi=dosbox_pif_u16(vmm+0x1A8);
        q->dpmi=dpmi ? dosbox_pif_limit(dpmi,dosbox_dpmi_choices,DOSBOX_CHOICES(dosbox_dpmi_choices),0) : 0;
        q->environment=dosbox_pif_u16(vmm+0x1A6);
        dosbox_pif_text(vmm+0x156,80,batch,sizeof(batch));
        char kept_batch[sizeof(q->batch)];
        memcpy(kept_batch,q->batch,sizeof(kept_batch));
        for (char *s=batch;*s;s++) if (*s>='a' && *s<='z') *s=(char)(*s-32);
        snprintf(q->batch,sizeof(q->batch),"%s",batch);
        if (!dosbox_profile_valid(q)) memcpy(q->batch,kept_batch,sizeof(kept_batch));
    }
    /* "Window" is the usage every automatically created PIF carries, not a
     * user's choice: it keeps CiukiOS's default (full screen at the first
     * graphics mode, owner decision 2026-10-27); "Full-screen" is kept. */
    q->screen=full ? DOSBOX_SCREEN_FULL : strcmp(q->key,"@PROMPT") ? DOSBOX_SCREEN_GRAPHICS : DOSBOX_SCREEN_WINDOW;
    if (!dosbox_profile_valid(q)) { free(q); errno=EINVAL; return -1; }
    *p=*q; free(q); return 0;
}
/* The PIF of profile p, DOSBOX_PIF_BYTES long. title: the window title. */
static inline int dosbox_pif_export(const struct dosbox_profile *p, const char *title, uint8_t out[DOSBOX_PIF_BYTES])
{
    if (!dosbox_profile_valid(p) || !strcmp(p->key,"@PROMPT")) { errno=EINVAL; return -1; }
    const char *source=p->command[0] ? p->command : p->key;
    size_t length=strcspn(source," ");
    char program[97]; memcpy(program,source,length); program[length]=0;
    const char *params=source[length] ? source+length+1 : "";
    if (strlen(program)>62 || strlen(params)>63 || strlen(p->directory)>63 || strlen(p->batch)>79) { errno=ENAMETOOLONG; return -1; }
    memset(out,0,DOSBOX_PIF_BYTES);
    uint8_t *b=out;
    b[1]=0x78;                                   /* Windows 95/98 "checksum", never checked */
    memset(b+2,' ',30);
    char name[31]; snprintf(name,sizeof(name),"%s",title && title[0] ? title : dosbox_pif_base(program));
    if (!(title && title[0])) { char *dot=strrchr(name,'.'); if (dot) *dot=0; }
    memcpy(b+2,name,strlen(name));
    dosbox_pif_w16(b+0x20,640); dosbox_pif_w16(b+0x22,0);
    dosbox_pif_put(b+0x24,63,program);
    b[0x63]=p->close_on_exit ? 0x10 : 0;
    dosbox_pif_put(b+0x65,64,p->directory);
    dosbox_pif_put(b+0xA5,64,params);
    b[0xE6]=1; b[0xE8]=0xFF; b[0xE9]=25; b[0xEA]=80; dosbox_pif_w16(b+0xED,7);
    static const struct { const char *name; unsigned at, next, size; } records[]={
        {"MICROSOFT PIFEX",DOSBOX_PIF_BASIC,DOSBOX_PIF_AT_286,DOSBOX_PIF_BASIC},   /* l10n-ignore */
        {"WINDOWS 286 3.0",DOSBOX_PIF_AT_286,DOSBOX_PIF_AT_386,DOSBOX_PIF_286},   /* l10n-ignore */
        {"WINDOWS 386 3.0",DOSBOX_PIF_AT_386,DOSBOX_PIF_AT_VMM,DOSBOX_PIF_386},   /* l10n-ignore */
        {"WINDOWS VMM 4.0",DOSBOX_PIF_AT_VMM,0xFFFFu,DOSBOX_PIF_VMM}};   /* l10n-ignore */
    for (unsigned i=0;i<4;i++) {
        uint8_t *h=out+records[i].at;
        memcpy(h,records[i].name,15);
        dosbox_pif_w16(h+16,records[i].next);
        dosbox_pif_w16(h+18,i ? records[i].at+DOSBOX_PIF_HEAD : 0);
        dosbox_pif_w16(h+20,records[i].size);
    }
    uint8_t *s286=out+DOSBOX_PIF_AT_286+DOSBOX_PIF_HEAD;
    dosbox_pif_w16(s286,p->xms==DOSBOX_MEMORY_NONE ? 0 : p->xms ? p->xms : 1024);
    uint8_t *r=out+DOSBOX_PIF_AT_386+DOSBOX_PIF_HEAD;
    dosbox_pif_w16(r,p->conventional ? p->conventional : 640);
    dosbox_pif_w16(r+4,100); dosbox_pif_w16(r+6,50);
    dosbox_pif_w16(r+8,dosbox_pif_kb(p->ems)); dosbox_pif_w16(r+12,dosbox_pif_kb(p->xms));
    unsigned keys=DOSBOX_WINDOWS_KEYS&~p->windows_keys;
    uint32_t flags=keys|(p->background ? DOSBOX_PIF_BACKGROUND : 0)|(p->idle ? DOSBOX_PIF_IDLE : 0)|
        (p->screen==DOSBOX_SCREEN_FULL || p->screen==DOSBOX_SCREEN_EXCLUSIVE ? DOSBOX_PIF_FULLSCREEN : 0)|
        (p->memory ? DOSBOX_PIF_EMS_LOCKED|DOSBOX_PIF_XMS_LOCKED : 0)|(p->fast_paste ? DOSBOX_PIF_FAST_PASTE : 0)|
        (p->run==DOSBOX_RUN_MINIMIZED ? DOSBOX_PIF_MINIMIZED : p->run==DOSBOX_RUN_MAXIMIZED ? DOSBOX_PIF_MAXIMIZED : 0)|
        (p->hide_windows ? DOSBOX_PIF_WINLIE : 0u)|(p->use_hma ? 0u : DOSBOX_PIF_NO_HMA);
    if (p->hotkey) {
        unsigned vk=p->hotkey&255u, mods=p->hotkey>>8, code=dosbox_hotkey_code(vk);
        flags|=DOSBOX_PIF_HOTKEY;
        dosbox_pif_w16(r+0x18,code&0xFFu);
        dosbox_pif_w16(r+0x1A,((mods&DOSBOX_HOTKEY_SHIFT) ? 3u : 0u)|((mods&DOSBOX_HOTKEY_CONTROL) ? 4u : 0u)|
                              ((mods&DOSBOX_HOTKEY_ALT) ? 8u : 0u));
        dosbox_pif_w16(r+0x1C,0x0F);
        dosbox_pif_w16(r+0x1E,code>=0x100 ? 1u : 0u);
    }
    dosbox_pif_w32(r+0x10,flags);
    dosbox_pif_w16(r+0x14,0x1Eu|(p->fast_rom ? 1u : 0u)|(p->dynamic_video ? 0u : 0x80u));
    dosbox_pif_put(r+0x28,64,params);
    uint8_t *v=out+DOSBOX_PIF_AT_VMM+DOSBOX_PIF_HEAD;
    dosbox_pif_put(v+0x58,80,"PIFMGR.DLL");
    dosbox_pif_w16(v+0xAA,(p->background ? 0x2u : 0u)|(p->warn ? 0u : 0x10u)|(p->screen_saver ? 0u : 0x20u));
    dosbox_pif_w16(v+0xB6,p->idle);
    dosbox_pif_w16(v+0xB8,(p->fast_rom ? 1u : 0u)|(p->dynamic_video ? 0u : 0x80u)|
        (p->screen==DOSBOX_SCREEN_FULL || p->screen==DOSBOX_SCREEN_EXCLUSIVE ? 0x100u : 0u));
    dosbox_pif_w16(v+0xC4,(p->fast_paste ? 1u : 0u)|keys);
    static const uint16_t unknown[]={0,5,25,3,200,1000,2,10};   /* C6h-D4h, Windows 98 values */
    for (unsigned i=0;i<8;i++) dosbox_pif_w16(v+0xC6+2*i,unknown[i]);
    dosbox_pif_w16(v+0xD6,(p->quickedit ? 0u : 1u)|(p->mouse_exclusive ? 2u : 0u));
    dosbox_pif_w16(v+0xDE,0x1Cu|(p->font==DOSBOX_FONT_TRUETYPE ? 0x800u : 0x400u));
    dosbox_pif_put(v+0xEA,32,"Terminal");   /* l10n-ignore */
    dosbox_pif_put(v+0x10A,32,"Lucida Console");   /* l10n-ignore */
    dosbox_pif_w16(v+0x12C,1u|(p->toolbar ? 2u : 0u));
    dosbox_pif_w16(v+0x12E,p->restore_settings ? 0 : 1);
    dosbox_pif_w16(v+0x13C,0x16); dosbox_pif_w16(v+0x140,1);
    for (unsigned i=0;i<4;i++) dosbox_pif_w16(v+0x142+2*i,0xFFFF);
    dosbox_pif_put(v+0x156,80,p->batch);
    dosbox_pif_w16(v+0x1A6,p->environment);
    dosbox_pif_w16(v+0x1A8,p->dpmi);
    dosbox_pif_w16(v+0x1AA,1);
    return (int)DOSBOX_PIF_BYTES;
}

/* The native folder of an absolute DOS program key ("C:\DIR\PROG.EXE", the
 * command the desktop types: C: is the system root, D:-Z: /mnt/<drive>),
 * resolved case-insensitively, and the PIF beside it: *pif is its existing
 * name, or BASE.PIF when there is none. 1 the PIF exists, 0 it does not,
 * -1 errno (EINVAL: not an absolute program path). */
static inline int dosbox_pif_locate(const char *key, char *folder, size_t folder_size, char *pif, size_t pif_size)
{
    if (!key || !(key[0]>='A' && key[0]<='Z') || key[1]!=':' || key[2]!='\\' || !key[3]) { errno=EINVAL; return -1; }
    int n=key[0]=='C' ? snprintf(folder,folder_size,DOSBOX_PIF_ROOT "/") :
                        snprintf(folder,folder_size,DOSBOX_PIF_ROOT "/mnt/%c/",key[0]-'A'+'a');
    if (n<0 || (size_t)n>=folder_size) { errno=ENAMETOOLONG; return -1; }
    const char *s=key+3;
    for (;;) {
        const char *end=strchr(s,'\\');
        size_t len=end ? (size_t)(end-s) : strlen(s);
        if (!len || len>96) { errno=EINVAL; return -1; }
        char part[97]; memcpy(part,s,len); part[len]=0;
        if (!end) {
            /* The program's own name: BASE.PIF beside it. */
            char *dot=strrchr(part,'.'); if (dot) *dot=0;
            char want[101]; snprintf(want,sizeof(want),"%s.PIF",part);
            DIR *dir=opendir(folder); if (!dir) return -1;
            struct dirent *e; int found=0;
            while ((e=readdir(dir))) if (!strcasecmp(e->d_name,want)) {
                int m=snprintf(pif,pif_size,"%s",e->d_name);
                if (m<0 || (size_t)m>=pif_size) { closedir(dir); errno=ENAMETOOLONG; return -1; }
                found=1; break;
            }
            closedir(dir);
            if (!found) snprintf(pif,pif_size,"%s",want);
            return found;
        }
        DIR *dir=opendir(folder); if (!dir) return -1;
        struct dirent *e; int found=0;
        while ((e=readdir(dir))) if (!strcasecmp(e->d_name,part)) {
            size_t at=strlen(folder);
            int m=snprintf(folder+at,folder_size-at,"%s/",e->d_name);
            found=m>0 && (size_t)m<folder_size-at;
            break;
        }
        closedir(dir);
        if (!found) { errno=ENOENT; return -1; }
        s=end+1;
    }
}
/* Read-side fallback search. A write always uses locate(), never search().
 * DOSPATH is an explicit DOS environment supplied by a launcher; a native
 * PATH containing Unix directories is not a DOS search path. */
static inline int dosbox_pif_search(const char *key,char *folder,size_t folder_size,char *pif,size_t pif_size)
{
    int e=dosbox_pif_locate(key,folder,folder_size,pif,pif_size);
    if (e>0 || (e<0 && errno!=ENOENT)) return e;
    const char *base=dosbox_pif_base(key);
    char candidate[256];
    int n=snprintf(candidate,sizeof(candidate),"C:\\WINDOWS\\PIF\\%s",base);
    if (n<0 || (size_t)n>=sizeof(candidate)) { errno=ENAMETOOLONG; return -1; }
    e=dosbox_pif_locate(candidate,folder,folder_size,pif,pif_size);
    if (e>0 || (e<0 && errno!=ENOENT)) return e;
    const char *path=getenv("DOSPATH");
    if (!path) path=getenv("PATH");
    unsigned directories=0;
    while (path && *path && directories++<64) {
        size_t length=strcspn(path,";");
        if (length>=3 && length<sizeof(candidate)-strlen(base)-2 &&
            ((path[0]>='A' && path[0]<='Z') || (path[0]>='a' && path[0]<='z')) && path[1]==':' &&
            (path[2]=='\\' || path[2]=='/')) {
            memcpy(candidate,path,length);
            if (candidate[length-1]!='\\' && candidate[length-1]!='/') candidate[length++]='\\';
            strcpy(candidate+length,base);
            for (char *c=candidate;*c;c++) { if (*c=='/') *c='\\'; if (*c>='a' && *c<='z') *c=(char)(*c-'a'+'A'); }
            e=dosbox_pif_locate(candidate,folder,folder_size,pif,pif_size);
            if (e>0 || (e<0 && errno!=ENOENT)) return e;
        }
        path+=strcspn(path,";"); if (*path) path++;
    }
    return 0;
}
/* Read a PIF of at most DOSBOX_PIF_MAX bytes. Bytes read, or -1 errno. */
static inline int dosbox_pif_read(const char *path, uint8_t *data, size_t size)
{
    FILE *f=fopen(path,"rb"); if (!f) return -1;
    size_t n=fread(data,1,size,f); int extra=fgetc(f), error=ferror(f);
    if (fclose(f)) error=1;
    if (error) { errno=EIO; return -1; }
    if (extra!=EOF) { errno=EFBIG; return -1; }
    return (int)n;
}
/* An arbitrary native-visible DOS file, resolved with the same drive and
 * component rules as PIF lookup. 1 found, 0 absent, -1 I/O/invalid path. */
static inline int dosbox_pif_file(const char *key,char *out,size_t capacity)
{
    char folder[256],unused[101];
    int e=dosbox_pif_locate(key,folder,sizeof(folder),unused,sizeof(unused));
    if(e<0)return errno==ENOENT ? 0 : -1;
    DIR *dir=opendir(folder);if(!dir)return errno==ENOENT ? 0 : -1;
    struct dirent *entry;int found=0;
    while((entry=readdir(dir)))if(!strcasecmp(entry->d_name,dosbox_pif_base(key))){
        int n=snprintf(out,capacity,"%s%s",folder,entry->d_name);
        found=n<0 || (size_t)n>=capacity ? -1 : 1;if(found<0)errno=ENAMETOOLONG;break;
    }
    closedir(dir);return found;
}
static inline char *dosbox_inf_trim(char *s)
{
    while(*s==' ' || *s=='\t')s++;
    size_t n=strlen(s);while(n && (s[n-1]==' ' || s[n-1]=='\t' || s[n-1]=='\r'))s[--n]=0;
    return s;
}
/* Bounded INF lines, with comments outside quoted strings removed. */
static inline int dosbox_inf_line(const char *data,size_t *offset,char line[512])
{
    if(!data[*offset])return 0;
    size_t n=0;int quoted=0;
    while(data[*offset] && data[*offset]!='\n'){
        char c=data[(*offset)++];
        if(c=='"')quoted=!quoted;
        if(c==';' && !quoted){while(data[*offset] && data[*offset]!='\n')(*offset)++;break;}
        if(n==511){errno=EFBIG;return -1;}line[n++]=c;
    }
    if(data[*offset]=='\n')(*offset)++;
    line[n]=0;if(quoted){errno=EINVAL;return -1;}return 1;
}
static inline char *dosbox_inf_value(char *s)
{
    s=dosbox_inf_trim(s);size_t n=strlen(s);
    if(n>=2 && s[0]=='"' && s[n-1]=='"'){s[n-1]=0;s++;}
    return s;
}
static inline int dosbox_inf_options(struct dosbox_profile *p,char *s,int enable,unsigned *locked)
{
    static const struct { const char *name;uint32_t mask; } keys[]={
        {"ata",CIUKI_DOSVM_KEY_ALT_TAB},{"aes",CIUKI_DOSVM_KEY_ALT_ESC},{"ces",CIUKI_DOSVM_KEY_CTRL_ESC},
        {"psc",CIUKI_DOSVM_KEY_PRTSC},{"aps",CIUKI_DOSVM_KEY_ALT_PRTSC},{"asp",CIUKI_DOSVM_KEY_ALT_SPACE},
        {"aen",CIUKI_DOSVM_KEY_ALT_ENTER}};
    while(*s){
        char *end=strchr(s,',');if(end)*end=0;
        char *option=dosbox_inf_value(s);int known=0;
        for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++)if(!strcasecmp(option,keys[i].name)){
            if(enable)p->windows_keys|=keys[i].mask;else p->windows_keys&=~keys[i].mask;known=1;
        }
        if(!known){
            if(!strcasecmp(option,"win"))p->screen=enable ? DOSBOX_SCREEN_WINDOW : DOSBOX_SCREEN_FULL;
            else if(!strcasecmp(option,"bgd"))p->background=(unsigned)enable;
            else if(!strcasecmp(option,"dit"))p->idle=enable ? 50 : 0;
            else if(!strcasecmp(option,"eml") || !strcasecmp(option,"xml")){
                unsigned bit=!strcasecmp(option,"eml") ? 1 : 2;
                if(enable)*locked|=bit;else *locked&=~bit;
                p->memory=!!*locked;
            }
            else if(!strcasecmp(option,"afp"))p->fast_paste=(unsigned)enable;
            else if(!strcasecmp(option,"lie"))p->hide_windows=(unsigned)enable;
            else if(!strcasecmp(option,"cwe"))p->close_on_exit=(unsigned)enable;
            else if(!strcasecmp(option,"sav"))p->screen_saver=(unsigned)enable;
            else if(!strcasecmp(option,"dos"))p->dosmode.enabled=(unsigned)enable;
            else if(!strcasecmp(option,"cfg"))p->dosmode.custom=(unsigned)enable;
            else if(!strcasecmp(option,"exc") || !strcasecmp(option,"lml") || !strcasecmp(option,"rvm") ||
                    !strcasecmp(option,"uus")){ /* ignored legacy hints, or already a separate VM */ }
            else if(!strcasecmp(option,"hma"))p->use_hma=(unsigned)enable;
            else if(!strcasecmp(option,"emt"))p->fast_rom=(unsigned)enable;
            else {errno=ENOTSUP;return -1;}
        }
        if(!end)break;s=end+1;
    }
    return 0;
}
/* Resource Kit ch.25: first matching executable + optional companion in
 * [PIF95], then the named section. No matching section falls through to the
 * migrated default PIF; malformed selected settings fail atomically. */
static inline int dosbox_inf_import(const char *data,struct dosbox_profile *p)
{
    char line[512],section[128]={0};size_t at=0;int in_index=0,status;
    unsigned working=1;
    while((status=dosbox_inf_line(data,&at,line))>0){
        char *s=dosbox_inf_trim(line);size_t n=strlen(s);
        if(s[0]=='[' && n>2 && s[n-1]==']'){s[n-1]=0;in_index=!strcasecmp(s+1,"PIF95");continue;}
        if(!in_index)continue;
        char *equal=strchr(s,'=');if(!equal)continue;*equal=0;
        if(strcasecmp(dosbox_inf_trim(s),dosbox_pif_base(p->key)))continue;
        char *fields[7]={0};unsigned count=0;char *value=equal+1;int quoted=0;
        for(char *c=value;;c++){
            if(*c=='"')quoted=!quoted;
            if(!*c || (*c==',' && !quoted)){
                int last=!*c;*c=0;if(count<7)fields[count++]=dosbox_inf_value(value);else {errno=EINVAL;return -1;}
                if(last)break;value=c+1;
            }
        }
        if(count<5 || !fields[4][0] || strlen(fields[4])>=sizeof(section)){errno=EINVAL;return -1;}
        if(fields[3][0] && strcmp(fields[3],"0") && strcmp(fields[3],"1")){errno=EINVAL;return -1;}
        if(count>6 && fields[6][0] && strcmp(fields[6],"0") && strcmp(fields[6],"1")){errno=EINVAL;return -1;}
        if(count>5 && fields[5][0]){
            char key[256],file[360];const char *base=dosbox_pif_base(p->key);size_t prefix=(size_t)(base-p->key);
            if(strpbrk(fields[5],"\\/:*?\"") || !strcmp(fields[5],".") || !strcmp(fields[5],"..")){errno=EINVAL;return -1;}
            int nkey=snprintf(key,sizeof(key),"%.*s%s",(int)prefix,p->key,fields[5]);
            if(nkey<0 || (size_t)nkey>=sizeof(key)){errno=ENAMETOOLONG;return -1;}
            int exists=dosbox_pif_file(key,file,sizeof(file));if(exists<0)return -1;if(!exists)continue;
        }
        strcpy(section,fields[4]);working=fields[3][0]=='1';break;
    }
    if(status<0)return -1;if(!section[0])return 0;
    struct dosbox_profile *q=malloc(sizeof(*q));if(!q){errno=ENOMEM;return -1;}*q=*p;
    if(!working){
        size_t prefix=(size_t)(dosbox_pif_base(q->key)-q->key);
        if(prefix>=sizeof(q->directory)){free(q);errno=ENAMETOOLONG;return -1;}
        memcpy(q->directory,q->key,prefix);q->directory[prefix]=0;
    }
    at=0;int selected=0,found=0,error=0;unsigned locked=q->memory ? 3 : 0;
    while((status=dosbox_inf_line(data,&at,line))>0){
        char *s=dosbox_inf_trim(line);size_t n=strlen(s);
        if(s[0]=='[' && n>2 && s[n-1]==']'){s[n-1]=0;selected=!strcasecmp(s+1,section);if(selected)found=1;continue;}
        if(!selected || !*s)continue;
        char *equal=strchr(s,'=');if(!equal){error=EINVAL;break;}*equal=0;
        char *key=dosbox_inf_trim(s),*value=dosbox_inf_value(equal+1);
        if(!strcasecmp(key,"Enable") || !strcasecmp(key,"Disable")){
            if(dosbox_inf_options(q,value,!strcasecmp(key,"Enable"),&locked)){error=errno;break;}
        }else if(!strcasecmp(key,"Params")){
            int ncmd=snprintf(q->command,sizeof(q->command),"%s%s%s",q->key,*value ? " " : "",value);
            if(ncmd<0 || (size_t)ncmd>=sizeof(q->command)){error=ENAMETOOLONG;break;}
        }else if(!strcasecmp(key,"LowMem") || !strcasecmp(key,"EMSMem") || !strcasecmp(key,"XMSMem") || !strcasecmp(key,"DPMIMem")){
            unsigned number=0;char *end=NULL;
            if(!strcasecmp(value,"None"))number=0;
            else if(!strcasecmp(value,"Auto"))number=0xffff;
            else {unsigned long parsed=strtoul(value,&end,10);if(!*value || *end || parsed>65535){error=EINVAL;break;}number=(unsigned)parsed;}
            if(!strcasecmp(key,"LowMem")){
                if(number>640 && number!=0xffff){error=EINVAL;break;}
                q->conventional=!number || number>=640 ? 0 : number<160 ? 160 : (number+39)/40*40;
            }
            else if(!strcasecmp(key,"EMSMem"))q->ems=dosbox_pif_limit(number,dosbox_ems_choices,DOSBOX_CHOICES(dosbox_ems_choices),1);
            else if(!strcasecmp(key,"XMSMem"))q->xms=dosbox_pif_limit(number,dosbox_xms_choices,DOSBOX_CHOICES(dosbox_xms_choices),1);
            else q->dpmi=dosbox_pif_limit(number,dosbox_dpmi_choices,DOSBOX_CHOICES(dosbox_dpmi_choices),0);
        }else {error=ENOTSUP;break;}
    }
    if(status<0)error=errno;
    if(!error && (!found || !dosbox_profile_valid(q)))error=EINVAL;
    if(!error)*p=*q;free(q);if(error){errno=error;return -1;}return 1;
}
static inline int dosbox_pif_inf(struct dosbox_profile *p)
{
    char path[360];int exists=dosbox_pif_file("C:\\WINDOWS\\INF\\APPS.INF",path,sizeof(path));
    if(exists<=0)return exists;
    /* A settings database is bounded independently of the 8 KiB binary PIF. */
    uint8_t *data=calloc(1,65537);if(!data){errno=ENOMEM;return -1;}
    int n=dosbox_pif_read(path,data,65536),e=-1;
    if(n>=0){if(memchr(data,0,(size_t)n))errno=EINVAL;else e=dosbox_inf_import((char *)data,p);}
    int saved=errno;free(data);errno=saved;return e;
}
/* Replace (or create) path with the PIF bytes, through a temporary file and
 * rename. 0, or -1 errno. */
static inline int dosbox_pif_write(const char *path, const uint8_t *data, size_t size)
{
    char temp[320]; int n=snprintf(temp,sizeof(temp),"%s.tmp.%lu",path,(unsigned long)getpid());
    if (n<0 || (size_t)n>=sizeof(temp)) { errno=ENAMETOOLONG; return -1; }
    int fd=open(temp,O_WRONLY|O_CREAT|O_EXCL,0644); if (fd<0) return -1;
    size_t at=0;
    while (at<size) {
        ssize_t k=write(fd,data+at,size-at);
        if (k<0 && errno==EINTR) continue;
        if (k<=0) { int e=k<0 ? errno : EIO; close(fd); unlink(temp); errno=e; return -1; }
        at+=(size_t)k;
    }
    if (fsync(fd)) { int e=errno; close(fd); unlink(temp); errno=e; return -1; }
    if (close(fd)) { int e=errno; unlink(temp); errno=e; return -1; }
    if (rename(temp,path)) { int e=errno; unlink(temp); errno=e; return -1; }
    return 0;
}
/* Import the PIF beside the program into a profile that has none yet: 1
 * imported (and saved), 0 no PIF, -1 errno. name receives the PIF's name. */
static inline int dosbox_pif_adopt(struct dosbox_profile *p, char *name, size_t name_size)
{
    char folder[256], pif[101], path[360];
    int found=dosbox_pif_search(p->key,folder,sizeof(folder),pif,sizeof(pif));
    if (found<0 && errno!=EINVAL && errno!=ENOENT) return -1;
    if(found<=0){
        if(p->key[0]<'A' || p->key[0]>'Z' || p->key[1]!=':' || p->key[2]!='\\')return 0;
        struct dosbox_profile *q=malloc(sizeof(*q));if(!q){errno=ENOMEM;return -1;}*q=*p;
        int inf=dosbox_pif_inf(q);
        if(inf<0){int saved=errno;free(q);errno=saved;return -1;}
        if(inf){
            if(dosbox_profile_save(q)){int saved=errno;free(q);errno=saved;return -1;}
            *p=*q;free(q);snprintf(name,name_size,"APPS.INF");return 1;
        }
        free(q);
        found=dosbox_pif_locate("C:\\WINDOWS\\_DEFAULT.EXE",folder,sizeof(folder),pif,sizeof(pif));
        if(found<=0)return found<0 && errno!=ENOENT ? -1 : 0;
    }
    int n=snprintf(path,sizeof(path),"%s%s",folder,pif);
    if (n<0 || (size_t)n>=sizeof(path)) { errno=ENAMETOOLONG; return -1; }
    uint8_t *data=malloc(DOSBOX_PIF_MAX); if (!data) { errno=ENOMEM; return -1; }
    int bytes=dosbox_pif_read(path,data,DOSBOX_PIF_MAX);
    struct dosbox_profile *q=malloc(sizeof(*q));   /* about 2.6 KiB */
    if (!q) { free(data); errno=ENOMEM; return -1; }
    *q=*p;
    int e=bytes<0 ? -1 : dosbox_pif_import(data,(size_t)bytes,q);
    free(data);
    if (e || dosbox_profile_save(q)) { int saved=errno; free(q); errno=saved; return -1; }
    *p=*q; free(q); snprintf(name,name_size,"%s",pif);
    return 1;
}
/* Write the program's PIF beside it. 0 (name: the PIF's name), or -1 errno. */
static inline int dosbox_pif_save(const struct dosbox_profile *p, const char *title, char *name, size_t name_size)
{
    char folder[256], pif[101], path[360];
    if (dosbox_pif_locate(p->key,folder,sizeof(folder),pif,sizeof(pif))<0) return -1;
    int n=snprintf(path,sizeof(path),"%s%s",folder,pif);
    if (n<0 || (size_t)n>=sizeof(path)) { errno=ENAMETOOLONG; return -1; }
    uint8_t data[DOSBOX_PIF_BYTES];
    if (dosbox_pif_export(p,title,data)<0 || dosbox_pif_write(path,data,sizeof(data))) return -1;
    snprintf(name,name_size,"%s",pif);
    return 0;
}
#endif
