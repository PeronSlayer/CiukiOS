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
#include "dosmode_wizard.h"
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
/* fx-bc-dos2, PIF95.H PfW386Flags "New for 4.00": fGlobalProtect (Memory
 * Protected), fRealMode (MS-DOS mode), fNoSuggestMSDOS, fRealModeSilent
 * (no warning before MS-DOS mode). */
#define DOSBOX_PIF_GLOBAL_PROTECT 0x80000u
#define DOSBOX_PIF_REALMODE 0x800000u
#define DOSBOX_PIF_NO_SUGGEST 0x4000000u
#define DOSBOX_PIF_REALMODE_SILENT 0x10000000u
/* Every section name Windows 95/98 writes (PIF95.H STDHDRSIG, W286HDRSIG30,
 * W386HDRSIG30, WENHHDRSIG40, CONFIGHDRSIG40, AUTOEXECHDRSIG40) and the
 * Windows NT ones its PIF editor also reads ("WINDOWS NT  3.1", Dr. Dobb's
 * Undocumented Corner 1993; "WINDOWS NT  4.0"). Unknown sections, such as
 * the NT ones or a "COMMENT" record, are kept byte for byte. */
#define DOSBOX_PIF_SIG_BASIC "MICROSOFT PIFEX"   /* l10n-ignore */
#define DOSBOX_PIF_SIG_286 "WINDOWS 286 3.0"   /* l10n-ignore */
#define DOSBOX_PIF_SIG_386 "WINDOWS 386 3.0"   /* l10n-ignore */
#define DOSBOX_PIF_SIG_VMM "WINDOWS VMM 4.0"   /* l10n-ignore */
#define DOSBOX_PIF_SIG_CONFIG "CONFIG  SYS 4.0"   /* l10n-ignore */
#define DOSBOX_PIF_SIG_AUTOEXEC "AUTOEXECBAT 4.0"   /* l10n-ignore */
#define DOSBOX_PIF_TEXT_MAX 4096u            /* PIF95.H MAX_CONFIG_SIZE, MAX_AUTOEXEC_SIZE */
/* dosbox_pif_import_report: foreign sections kept as they are. */
#define DOSBOX_PIF_KEPT_CONFIG 1u            /* MS-DOS mode files beyond the editable bounds */
struct dosbox_pif_record { char name[16]; unsigned start, size; };
struct dosbox_pif_doc { unsigned count; struct dosbox_pif_record rec[DOSBOX_PIF_RECORDS]; };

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

/* fx-bc-dos2: the section chain of a PIF: record 0 is the basic section
 * (MICROSOFT PIFEX, data at 0, 171h bytes), then every chained record in
 * file order. Bounds as before: at most 16 records, names terminated within
 * their 16 bytes, data inside the file, and no section overlapping the
 * basic section or a header. 0, or -1 errno EINVAL. */
static inline int dosbox_pif_parse(const uint8_t *d,size_t n,struct dosbox_pif_doc *doc)
{
    memset(doc,0,sizeof(*doc));
    if (n<DOSBOX_PIF_BASIC+DOSBOX_PIF_HEAD || n>DOSBOX_PIF_MAX ||
        memcmp(d+DOSBOX_PIF_BASIC,DOSBOX_PIF_SIG_BASIC,16)) { errno=EINVAL; return -1; }
    memcpy(doc->rec[0].name,DOSBOX_PIF_SIG_BASIC,16); doc->rec[0].start=0; doc->rec[0].size=DOSBOX_PIF_BASIC; doc->count=1;
    unsigned at=dosbox_pif_u16(d+DOSBOX_PIF_BASIC+16);
    while (!(at&0x8000u)) {                 /* FFFFh ends the chain (Wine: any offset with bit 15) */
        if (doc->count>=DOSBOX_PIF_RECORDS || at<DOSBOX_PIF_BASIC+DOSBOX_PIF_HEAD || (size_t)at+DOSBOX_PIF_HEAD>n ||
            !memchr(d+at,0,16)) { errno=EINVAL; return -1; }
        unsigned start=dosbox_pif_u16(d+at+18), size=dosbox_pif_u16(d+at+20);
        if ((size_t)start+size>n || (size && start<DOSBOX_PIF_BASIC+DOSBOX_PIF_HEAD)) { errno=EINVAL; return -1; }
        struct dosbox_pif_record *r=&doc->rec[doc->count++];
        memcpy(r->name,d+at,16); r->start=start; r->size=size;
        at=dosbox_pif_u16(d+at+16);
    }
    return 0;
}
static inline const struct dosbox_pif_record *dosbox_pif_find(const struct dosbox_pif_doc *doc,const char *name,unsigned least)
{
    for (unsigned i=1;i<doc->count;i++) if (!strcmp(doc->rec[i].name,name) && doc->rec[i].size>=least) return &doc->rec[i];
    return NULL;
}
/* CONFIG.SYS/AUTOEXEC.BAT text of a 4.0 section: OEM text, CR LF lines, up
 * to a NUL or the section's end. It is adopted only when every line fits the
 * editable CiukiDOS mode bounds (dosmode_settings.h); 1 adopted, 0 kept. */
static inline int dosbox_pif_text_import(const uint8_t *s,size_t n,char out[DOSBOX_DOSMODE_TEXT],size_t line_max)
{
    size_t at=0;
    for (size_t i=0;i<n && s[i];i++) {
        if (s[i]=='\r') continue;
        if (at+1>=DOSBOX_DOSMODE_TEXT) return 0;
        out[at++]=(char)s[i];
    }
    while (at && out[at-1]=='\n') at--;
    out[at]=0;
    return !dosbox_dosmode_text_error(out,line_max);
}
/* The 4.0 section of a text: lines joined by CR LF, a final CR LF and NUL. */
static inline size_t dosbox_pif_text_export(const char *text,uint8_t *out,size_t cap)
{
    size_t at=0;
    for (const char *s=text;*s;s++) {
        if (*s=='\n') { if (at+2>cap) return 0; out[at++]='\r'; out[at++]='\n'; }
        else { if (at+1>cap) return 0; out[at++]=(uint8_t)*s; }
    }
    if (at+3>cap) return 0;
    out[at++]='\r'; out[at++]='\n'; out[at++]=0;
    return at;
}
/* Import the PIF bytes into p, whose key and defaults are set. The command
 * is taken only when the PIF names this program; any field the profile
 * cannot hold keeps its default. kept (optional) receives DOSBOX_PIF_KEPT_*
 * for foreign sections left as they are. 0, or -1 with errno EINVAL. */
static inline int dosbox_pif_import_report(const uint8_t *d, size_t n, struct dosbox_profile *p, unsigned *report)
{
    struct dosbox_pif_doc *doc=malloc(sizeof(*doc));
    if (!doc) { errno=ENOMEM; return -1; }
    if (report) *report=0;
    if (dosbox_pif_parse(d,n,doc)) { free(doc); return -1; }
    const struct dosbox_pif_record *f286=dosbox_pif_find(doc,DOSBOX_PIF_SIG_286,DOSBOX_PIF_286),
        *f386=dosbox_pif_find(doc,DOSBOX_PIF_SIG_386,DOSBOX_PIF_386),*fvmm=dosbox_pif_find(doc,DOSBOX_PIF_SIG_VMM,DOSBOX_PIF_VMM),
        *fconfig=dosbox_pif_find(doc,DOSBOX_PIF_SIG_CONFIG,0),*fauto=dosbox_pif_find(doc,DOSBOX_PIF_SIG_AUTOEXEC,0);
    const uint8_t *r286=f286 ? d+f286->start : NULL, *r386=f386 ? d+f386->start : NULL, *vmm=fvmm ? d+fvmm->start : NULL;
    struct dosbox_pif_record config_rec=fconfig ? *fconfig : (struct dosbox_pif_record){{0},0,0};
    struct dosbox_pif_record auto_rec=fauto ? *fauto : (struct dosbox_pif_record){{0},0,0};
    int has_config=fconfig!=NULL, has_auto=fauto!=NULL;
    free(doc);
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
        /* fx-bc-dos2: Protected, MS-DOS mode, its warning and Suggest. */
        q->protect=(flags&DOSBOX_PIF_GLOBAL_PROTECT)!=0;
        q->suggest=!(flags&DOSBOX_PIF_NO_SUGGEST);
        if (strcmp(q->key,"@PROMPT")) {
            q->dosmode.enabled=(flags&DOSBOX_PIF_REALMODE)!=0;
            q->dosmode.warn=!(flags&DOSBOX_PIF_REALMODE_SILENT);
        }
    } else if (r286) {
        /* A Windows 286-only PIF: its XMS limit (W286PIF30 PfMaxXmsK). */
        q->xms=dosbox_pif_limit(dosbox_pif_u16(r286),dosbox_xms_choices,DOSBOX_CHOICES(dosbox_xms_choices),1);
    }
    if ((has_config || has_auto) && strcmp(q->key,"@PROMPT")) {
        char *config=calloc(2,DOSBOX_DOSMODE_TEXT);
        if (!config) { free(q); errno=ENOMEM; return -1; }
        char *autoexec=config+DOSBOX_DOSMODE_TEXT;
        int fits=(!has_config || dosbox_pif_text_import(d+config_rec.start,config_rec.size,config,DOSBOX_DOSMODE_CONFIG_LINE)) &&
                 (!has_auto || dosbox_pif_text_import(d+auto_rec.start,auto_rec.size,autoexec,DOSBOX_COMMAND_MAX));
        if (fits) { q->dosmode.custom=1; memcpy(q->dosmode.config,config,DOSBOX_DOSMODE_TEXT); memcpy(q->dosmode.autoexec,autoexec,DOSBOX_DOSMODE_TEXT); }
        else if (report) *report|=DOSBOX_PIF_KEPT_CONFIG;
        free(config);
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
static inline int dosbox_pif_import(const uint8_t *d, size_t n, struct dosbox_profile *p)
{ return dosbox_pif_import_report(d,n,p,NULL); }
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
        (p->hide_windows ? DOSBOX_PIF_WINLIE : 0u)|(p->use_hma ? 0u : DOSBOX_PIF_NO_HMA)|
        (p->protect ? DOSBOX_PIF_GLOBAL_PROTECT : 0u)|(p->suggest ? 0u : DOSBOX_PIF_NO_SUGGEST)|
        (p->dosmode.enabled ? DOSBOX_PIF_REALMODE : 0u)|(p->dosmode.warn ? 0u : DOSBOX_PIF_REALMODE_SILENT);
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

/* ---- fx-bc-dos2: round-trip preservation ---------------------------------
 * Windows' PIF manager rewrites a PIF it has read, keeping what it does not
 * edit. The CiukiOS field table names, for each profile member, the PIF bytes
 * (or bits) that represent it. Writing over an existing PIF changes only the
 * members whose value differs from what that PIF already says; every other
 * byte of a known section, every unknown bit and every foreign section
 * (Windows NT 3.1/4.0, COMMENT, anything newer) are copied unchanged. */
enum { DOSBOX_PIF_R_BASIC, DOSBOX_PIF_R_286, DOSBOX_PIF_R_386, DOSBOX_PIF_R_VMM };
struct dosbox_pif_patch { uint8_t record; uint16_t offset, size; uint32_t mask; uint16_t member, member_size; };
#define DOSBOX_PIF_P(r,o,s,m,field) {r,o,s,m,(uint16_t)offsetof(struct dosbox_profile,field),(uint16_t)sizeof(((struct dosbox_profile *)0)->field)}
static const struct dosbox_pif_patch dosbox_pif_patches[]={
    DOSBOX_PIF_P(0,0x24,63,0,command), DOSBOX_PIF_P(0,0xA5,64,0,command), DOSBOX_PIF_P(2,0x28,64,0,command),
    DOSBOX_PIF_P(0,0x65,64,0,directory), DOSBOX_PIF_P(0,0x63,1,0x10,close_on_exit),
    DOSBOX_PIF_P(1,0,2,0,xms), DOSBOX_PIF_P(2,0x0C,2,0,xms), DOSBOX_PIF_P(2,0,2,0,conventional), DOSBOX_PIF_P(2,8,2,0,ems),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_BACKGROUND,background), DOSBOX_PIF_P(3,0xAA,2,0x2,background),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_IDLE,idle), DOSBOX_PIF_P(3,0xB6,2,0,idle),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_FULLSCREEN,screen), DOSBOX_PIF_P(3,0xB8,2,0x100,screen),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_EMS_LOCKED|DOSBOX_PIF_XMS_LOCKED,memory),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_FAST_PASTE,fast_paste), DOSBOX_PIF_P(3,0xC4,2,1,fast_paste),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_MINIMIZED|DOSBOX_PIF_MAXIMIZED,run),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_WINLIE,hide_windows), DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_NO_HMA,use_hma),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_WINDOWS_KEYS,windows_keys), DOSBOX_PIF_P(3,0xC4,2,DOSBOX_WINDOWS_KEYS,windows_keys),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_HOTKEY,hotkey), DOSBOX_PIF_P(2,0x18,8,0,hotkey),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_GLOBAL_PROTECT,protect), DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_NO_SUGGEST,suggest),
    DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_REALMODE,dosmode.enabled), DOSBOX_PIF_P(2,0x10,4,DOSBOX_PIF_REALMODE_SILENT,dosmode.warn),
    DOSBOX_PIF_P(2,0x14,2,1,fast_rom), DOSBOX_PIF_P(3,0xB8,2,1,fast_rom),
    DOSBOX_PIF_P(2,0x14,2,0x80,dynamic_video), DOSBOX_PIF_P(3,0xB8,2,0x80,dynamic_video),
    DOSBOX_PIF_P(3,0xAA,2,0x10,warn), DOSBOX_PIF_P(3,0xAA,2,0x20,screen_saver),
    DOSBOX_PIF_P(3,0xD6,2,1,quickedit), DOSBOX_PIF_P(3,0xD6,2,2,mouse_exclusive), DOSBOX_PIF_P(3,0xDE,2,0xC00,font),
    DOSBOX_PIF_P(3,0x12C,2,2,toolbar), DOSBOX_PIF_P(3,0x12E,2,1,restore_settings),
    DOSBOX_PIF_P(3,0x156,80,0,batch), DOSBOX_PIF_P(3,0x1A6,2,0,environment), DOSBOX_PIF_P(3,0x1A8,2,0,dpmi),
};
#undef DOSBOX_PIF_P
#define DOSBOX_PIF_PATCHES (sizeof(dosbox_pif_patches)/sizeof(*dosbox_pif_patches))
static inline void dosbox_pif_apply(uint8_t *to,const uint8_t *from,const struct dosbox_pif_patch *c)
{
    if (!c->mask) { memcpy(to+c->offset,from+c->offset,c->size); return; }
    uint32_t a=c->size==1 ? to[c->offset] : c->size==2 ? dosbox_pif_u16(to+c->offset) : dosbox_pif_u32(to+c->offset);
    uint32_t b=c->size==1 ? from[c->offset] : c->size==2 ? dosbox_pif_u16(from+c->offset) : dosbox_pif_u32(from+c->offset);
    a=(a&~c->mask)|(b&c->mask);
    if (c->size==1) to[c->offset]=(uint8_t)a; else if (c->size==2) dosbox_pif_w16(to+c->offset,a); else dosbox_pif_w32(to+c->offset,a);
}
/* The PIF of profile p over base (the PIF it replaces, or NULL), into out
 * (cap bytes, at most DOSBOX_PIF_MAX). Bytes written, or -1 errno. A base
 * that cannot be parsed is replaced by the canonical 995-byte layout. */
static inline int dosbox_pif_build(const struct dosbox_profile *p,const char *title,const uint8_t *base,size_t base_n,
                                   uint8_t *out,size_t cap)
{
    struct { uint8_t fresh[DOSBOX_PIF_BYTES], work[DOSBOX_PIF_MAX], config[DOSBOX_PIF_TEXT_MAX], autoexec[DOSBOX_PIF_TEXT_MAX];
             struct dosbox_pif_doc doc; struct dosbox_profile q; struct { const uint8_t *data; unsigned size; char name[16]; } rec[DOSBOX_PIF_RECORDS+8]; } *s;
    if (dosbox_profile_valid(p)==0 || !strcmp(p->key,"@PROMPT")) { errno=EINVAL; return -1; }
    s=calloc(1,sizeof(*s)); if (!s) { errno=ENOMEM; return -1; }
    int result=-1, error=0;
    if (dosbox_pif_export(p,title,s->fresh)<0) { error=errno; goto out; }
    static const char *const known[]={DOSBOX_PIF_SIG_BASIC,DOSBOX_PIF_SIG_286,DOSBOX_PIF_SIG_386,DOSBOX_PIF_SIG_VMM};
    static const unsigned fresh_at[]={0,DOSBOX_PIF_AT_286+DOSBOX_PIF_HEAD,DOSBOX_PIF_AT_386+DOSBOX_PIF_HEAD,DOSBOX_PIF_AT_VMM+DOSBOX_PIF_HEAD};
    static const unsigned fresh_size[]={DOSBOX_PIF_BASIC,DOSBOX_PIF_286,DOSBOX_PIF_386,DOSBOX_PIF_VMM};
    unsigned count=0, index[4]={~0u,~0u,~0u,~0u};
    int merge=base && base_n<=sizeof(s->work) && !dosbox_pif_parse(base,base_n,&s->doc);
    if (merge) {
        if (dosbox_profile_default_key(&s->q,p->key)) merge=0;
        else if (dosbox_pif_import(base,base_n,&s->q)) merge=0;
    }
    if (merge) {
        memcpy(s->work,base,base_n);
        for (unsigned i=0;i<s->doc.count;i++) {
            s->rec[count].data=s->work+s->doc.rec[i].start; s->rec[count].size=s->doc.rec[i].size;
            memcpy(s->rec[count].name,s->doc.rec[i].name,16);
            for (unsigned k=0;k<4;k++) if (index[k]==~0u && !strcmp(s->doc.rec[i].name,known[k]) && s->doc.rec[i].size>=fresh_size[k]) index[k]=count;
            count++;
        }
    }
    /* Known sections absent from the base (all of them for a new PIF) come
     * from the canonical layout, after the base's own sections. */
    for (unsigned k=0;k<4;k++) if (index[k]==~0u) {
        if (k==0 && merge) { error=EINVAL; goto out; }
        /* Windows 9x PIFs need the 386 and VMM 4.0 sections; a 286 section is
         * added only to a PIF without a 386 one (its XMS limit is in both). */
        if (k==DOSBOX_PIF_R_286 && merge && index[DOSBOX_PIF_R_386]!=~0u) continue;
        index[k]=count; s->rec[count].data=s->fresh+fresh_at[k]; s->rec[count].size=fresh_size[k];
        memset(s->rec[count].name,0,16); memcpy(s->rec[count].name,known[k],15); count++;
    }
    if (merge) {
        uint8_t *section[4];
        for (unsigned k=0;k<4;k++) section[k]=index[k]==~0u ? NULL : (uint8_t *)s->rec[index[k]].data;
        for (unsigned i=0;i<DOSBOX_PIF_PATCHES;i++) {
            const struct dosbox_pif_patch *c=&dosbox_pif_patches[i];
            if (!section[c->record] || section[c->record]<s->work || section[c->record]>=s->work+sizeof(s->work)) continue;   /* absent, or taken whole from fresh */
            if (!memcmp((const uint8_t *)&s->q+c->member,(const uint8_t *)p+c->member,c->member_size)) continue;
            dosbox_pif_apply(section[c->record],s->fresh+fresh_at[c->record],c);
        }
        /* The title is the program's only when the base has none. */
        int blank=1; for (unsigned i=2;i<32;i++) blank&=base[i]==' ' || !base[i];
        if (blank) memcpy(s->work+2,s->fresh+2,30);
    }
    /* CONFIG.SYS/AUTOEXEC.BAT for MS-DOS mode: kept as they are unless the
     * profile's choice differs from what the base says. */
    int same=merge && s->q.dosmode.custom==p->dosmode.custom && !strcmp(s->q.dosmode.config,p->dosmode.config) &&
             !strcmp(s->q.dosmode.autoexec,p->dosmode.autoexec);
    if (!same) {
        unsigned keep=0;
        for (unsigned i=0;i<count;i++)
            if (strcmp(s->rec[i].name,DOSBOX_PIF_SIG_CONFIG) && strcmp(s->rec[i].name,DOSBOX_PIF_SIG_AUTOEXEC)) s->rec[keep++]=s->rec[i];
        count=keep;
        if (p->dosmode.custom) {
            size_t c=dosbox_pif_text_export(p->dosmode.config,s->config,sizeof(s->config));
            size_t a=dosbox_pif_text_export(p->dosmode.autoexec,s->autoexec,sizeof(s->autoexec));
            if (!c || !a) { error=ENAMETOOLONG; goto out; }
            s->rec[count].data=s->config; s->rec[count].size=(unsigned)c;
            memset(s->rec[count].name,0,16); memcpy(s->rec[count].name,DOSBOX_PIF_SIG_CONFIG,15); count++;
            s->rec[count].data=s->autoexec; s->rec[count].size=(unsigned)a;
            memset(s->rec[count].name,0,16); memcpy(s->rec[count].name,DOSBOX_PIF_SIG_AUTOEXEC,15); count++;
        }
    }
    if (count>DOSBOX_PIF_RECORDS) { error=EFBIG; goto out; }
    /* Serialize: the basic section, then each header followed by its data. */
    size_t at=DOSBOX_PIF_BASIC, need=at;
    for (unsigned i=1;i<count;i++) need+=DOSBOX_PIF_HEAD+s->rec[i].size;
    need+=DOSBOX_PIF_HEAD;
    if (need>cap || need>DOSBOX_PIF_MAX) { error=EFBIG; goto out; }
    memcpy(out,s->rec[index[0]].data,DOSBOX_PIF_BASIC);
    /* PIFEX header at 171h: next is the first record after it. */
    unsigned order[DOSBOX_PIF_RECORDS+8], n=0;
    for (unsigned i=0;i<count;i++) if (i!=index[0]) order[n++]=i;
    uint8_t *h=out+at; memset(h,0,DOSBOX_PIF_HEAD); memcpy(h,DOSBOX_PIF_SIG_BASIC,15);
    dosbox_pif_w16(h+16,n ? (unsigned)(at+DOSBOX_PIF_HEAD) : 0xFFFFu); dosbox_pif_w16(h+18,0); dosbox_pif_w16(h+20,DOSBOX_PIF_BASIC);
    at+=DOSBOX_PIF_HEAD;
    for (unsigned j=0;j<n;j++) {
        unsigned i=order[j]; h=out+at;
        memset(h,0,DOSBOX_PIF_HEAD); memcpy(h,s->rec[i].name,16);
        size_t next=at+DOSBOX_PIF_HEAD+s->rec[i].size;
        dosbox_pif_w16(h+16,j+1<n ? (unsigned)next : 0xFFFFu);
        dosbox_pif_w16(h+18,(unsigned)(at+DOSBOX_PIF_HEAD)); dosbox_pif_w16(h+20,s->rec[i].size);
        memcpy(out+at+DOSBOX_PIF_HEAD,s->rec[i].data,s->rec[i].size);
        at=next;
    }
    result=(int)at;
out:
    free(s);
    if (result<0) errno=error ? error : EINVAL;
    return result;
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
/* Read-side fallback search, native part: beside the program, then
 * \Windows\PIF (Resource Kit ch. 25). The PATH step is dosbox_pif_lookup's:
 * it follows the session's private AUTOEXEC (dospath.h), never a Unix PATH.
 * A write always uses locate(), never a fallback. */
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
static inline int dosbox_native_exists(const char *key) { char out[360]; return dosbox_pif_file(key,out,sizeof(out))>0; }
#define DOSBOX_NATIVE_EXISTS(key) dosbox_native_exists(key)
#include "dospath.h"
/* fx-bc-dos2: where a program's PIF comes from (Resource Kit ch. 25: the
 * program's folder, \Windows\PIF, then each directory of the AUTOEXEC.BAT
 * PATH). A PATH entry on the guest's C: names the private drive and is read
 * through PRIVATE_FILE; D: is the native system root (the guest's view of
 * native C:). Removable E: and relative entries are skipped: their native
 * volume is not fixed while no window runs. */
enum { DOSBOX_PIF_NONE, DOSBOX_PIF_NATIVE, DOSBOX_PIF_PRIVATE };
struct dosbox_pif_source { int kind; char path[360], name[101]; };
static inline int dosbox_pif_lookup(const char *key,struct dosbox_pif_source *src)
{
    memset(src,0,sizeof(*src));
    char folder[256];
    int e=dosbox_pif_search(key,folder,sizeof(folder),src->name,sizeof(src->name));
    if (e<0 && errno!=EINVAL && errno!=ENOENT) return -1;
    if (e>0) {
        int n=snprintf(src->path,sizeof(src->path),"%s%s",folder,src->name);
        if (n<0 || (size_t)n>=sizeof(src->path)) { errno=ENAMETOOLONG; return -1; }
        src->kind=DOSBOX_PIF_NATIVE; return 1;
    }
    if (!key || !(key[0]>='A' && key[0]<='Z') || key[1]!=':' || key[2]!='\\') return 0;
    char base[101]; snprintf(base,sizeof(base),"%s",dosbox_pif_base(key));
    char *dot=strrchr(base,'.'); if (dot) *dot=0;
    if (!*base || strlen(base)>8) return 0;          /* a PATH lookup uses the 8.3 name */
    char path[DOSBOX_ENV_VALUE];
    /* No PATH step without the private C: service, or while a DOS window
     * holds the journal (EBUSY: TITLE_LIST's sharing rule). */
    if (dosbox_session_path(path,sizeof(path))<0) return errno==ENOSYS || errno==EPERM || errno==EOPNOTSUPP || errno==EBUSY ? 0 : -1;
    uint8_t *probe=malloc(CIUKI_DOSVM_PRIVATE_FILE_MAX); if (!probe) { errno=ENOMEM; return -1; }
    const char *s=path; int found=0;
    for (unsigned directories=0;*s && directories<64 && !found;directories++) {
        size_t length=strcspn(s,";");
        char entry[DOSBOX_ENV_VALUE]; snprintf(entry,sizeof(entry),"%.*s",(int)length,s);
        s+=length; if (*s) s++;
        size_t n=strlen(entry); while (n && (entry[n-1]==' ' || entry[n-1]=='\\')) entry[--n]=0;
        for (char *c=entry;*c;c++) { if (*c=='/') *c='\\'; *c=(char)toupper((unsigned char)*c); }
        if (n<2 || entry[1]!=':' || (n>2 && entry[2]!='\\')) continue;
        char candidate[DOSBOX_ENV_VALUE+16];
        int m=snprintf(candidate,sizeof(candidate),"%s\\%s.PIF",entry,base);
        if (m<0 || (size_t)m>=sizeof(candidate)) continue;
        if (entry[0]=='C') {
            size_t got=0;
            if (strlen(candidate)<CIUKI_DOSVM_PRIVATE_PATH_MAX && !dosbox_private_read(candidate,probe,CIUKI_DOSVM_PRIVATE_FILE_MAX,&got)) {
                snprintf(src->path,sizeof(src->path),"%s",candidate);
                snprintf(src->name,sizeof(src->name),"%s.PIF",base); src->kind=DOSBOX_PIF_PRIVATE; found=1;
            } else if (errno!=ENOENT && errno!=EINVAL && errno!=EISDIR && errno!=ENOTDIR && errno!=EFBIG && errno!=ENOSYS && errno!=EBUSY) { int er=errno; free(probe); errno=er; return -1; }
        } else if (entry[0]=='D') {
            candidate[0]='C';
            char native[256],name[101];
            int r=dosbox_pif_locate(candidate,native,sizeof(native),name,sizeof(name));
            if (r>0) {
                int k=snprintf(src->path,sizeof(src->path),"%s%s",native,name);
                if (k>0 && (size_t)k<sizeof(src->path)) { snprintf(src->name,sizeof(src->name),"%s",name); src->kind=DOSBOX_PIF_NATIVE; found=1; }
            } else if (r<0 && errno!=ENOENT && errno!=EINVAL) { int er=errno; free(probe); errno=er; return -1; }
        }
    }
    free(probe);
    return found;
}
/* The bytes of a looked-up PIF (at most DOSBOX_PIF_MAX). Bytes, or -1. */
static inline int dosbox_pif_source_read(const struct dosbox_pif_source *src,uint8_t *data,size_t cap)
{
    if (src->kind==DOSBOX_PIF_NATIVE) return dosbox_pif_read(src->path,data,cap);
    if (src->kind!=DOSBOX_PIF_PRIVATE) { errno=ENOENT; return -1; }
    uint8_t *buffer=malloc(CIUKI_DOSVM_PRIVATE_FILE_MAX); if (!buffer) { errno=ENOMEM; return -1; }
    size_t got=0; int e=dosbox_private_read(src->path,buffer,CIUKI_DOSVM_PRIVATE_FILE_MAX,&got);
    if (!e && got>cap) { e=-1; errno=EFBIG; }
    if (!e) memcpy(data,buffer,got);
    int error=errno; free(buffer); errno=error;
    return e ? -1 : (int)got;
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
                    !strcasecmp(option,"uus") || !strcasecmp(option,"awc") || !strcasecmp(option,"rwp")){
                /* Ignored legacy hints (Q130971), a separate VM already, or
                 * Windows 3.x window conversion / running Windows programs
                 * from the session, which have no CiukiDOS counterpart. */
            }
            /* fx-bc-dos2: gmp is Memory Protected (fGlobalProtect); mse, ems,
             * cdr, net and dsk are the MS-DOS mode options (PIF95.H RMOPT_*)
             * the Configuration dialog proposes. Disable=ems also leaves the
             * windowed session without EMS. */
            else if(!strcasecmp(option,"gmp"))p->protect=(unsigned)enable;
            else if(!strcasecmp(option,"mse") || !strcasecmp(option,"ems") || !strcasecmp(option,"cdr") ||
                    !strcasecmp(option,"net") || !strcasecmp(option,"dsk")){
                uint32_t bit=!strcasecmp(option,"mse") ? DOSBOX_RMOPT_MOUSE : !strcasecmp(option,"ems") ? DOSBOX_RMOPT_EMS :
                    !strcasecmp(option,"cdr") ? DOSBOX_RMOPT_CDROM : !strcasecmp(option,"net") ? DOSBOX_RMOPT_NETWORK : DOSBOX_RMOPT_DISKLOCK;
                if(enable)p->realmode|=bit;else p->realmode&=~bit;
                if(bit==DOSBOX_RMOPT_EMS && !enable)p->ems=DOSBOX_MEMORY_NONE;
            }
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
/* fx-bc-dos2 "Suggest MS-DOS mode as necessary": Windows 95/98 checks
 * whether a program runs best in MS-DOS mode (Apps.inf Enable=dos, Resource
 * Kit Table 25.2) and offers a wizard. 1 Apps.inf marks this program for
 * MS-DOS mode (*realmode: the RMOPT options it names), 0 not, -1 errno. */
static inline int dosbox_inf_realmode(const struct dosbox_profile *p,uint32_t *realmode)
{
    *realmode=0;
    if (p->key[0]<'A' || p->key[0]>'Z' || p->key[1]!=':' || p->key[2]!='\\') return 0;
    struct dosbox_profile *q=malloc(sizeof(*q)); if (!q) { errno=ENOMEM; return -1; }
    if (dosbox_profile_default_key(q,p->key)) { free(q); return 0; }
    int e=dosbox_pif_inf(q);
    int result=e<0 ? -1 : e>0 && q->dosmode.enabled;
    if (result>0) *realmode=q->realmode;
    int error=errno; free(q); errno=error;
    return result;
}
/* Suggest now: the setting is on, the program is not already set to
 * CiukiDOS mode and Apps.inf says it needs it. */
static inline int dosbox_suggest_dosmode(const struct dosbox_profile *p,uint32_t *realmode)
{
    *realmode=0;
    if (!p->suggest || p->dosmode.enabled || p->key[0]=='@') return 0;
    return dosbox_inf_realmode(p,realmode)>0;
}
/* fx-bc-dos2: the Configuration options this machine can supply to
 * CiukiDOS mode (dosmode_wizard.h). First the computer's own C:\CONFIG.SYS
 * and C:\AUTOEXEC.BAT (the physical C: CiukiDOS mode boots), line by line;
 * an option they do not configure then takes installed driver files from
 * the usual DOS folders, with the FreeDOS 1.3 template lines (config.def,
 * autoexec.def) and the Windows 98 startup-disk CD-ROM lines (OAKCDROM.SYS
 * /D:, MSCDEX /D:). Paths are the folders' 8.3 names, valid in real mode. */
static inline void dosbox_machine_file(struct dosbox_machine *mc,const char *key,int config)
{
    char path[360];
    if (dosbox_pif_file(key,path,sizeof(path))<=0) return;
    FILE *f=fopen(path,"rb"); if (!f) return;
    char line[512]; unsigned lines=0;
    while (lines++<256 && fgets(line,sizeof(line),f)) {
        line[strcspn(line,"\r\n")]=0;
        int option=dosbox_wizard_classify(line,config);
        if (option>=0) { dosbox_machine_add(mc,(unsigned)option,config,line); mc->source[option]=DW_SOURCE_CONFIG; }
    }
    fclose(f);
}
static inline int dosbox_machine_find(const char *name,char *out,size_t cap)
{
    static const char *const folders[]={"C:\\FDOS\\BIN","C:\\FREEDOS\\BIN","C:\\DOS","C:\\WINDOWS\\COMMAND","C:\\WINDOWS",
                                        "C:\\DRIVERS","C:\\MOUSE","C:\\CDROM","C:\\UTILS","C:\\SYSTEM\\DOS"};
    for (unsigned i=0;i<sizeof(folders)/sizeof(*folders);i++) {
        char key[96],native[360]; snprintf(key,sizeof(key),"%s\\%s",folders[i],name);
        if (dosbox_pif_file(key,native,sizeof(native))>0) { snprintf(out,cap,"%s",key); return 1; }
    }
    return 0;
}
static inline void dosbox_machine_scan(struct dosbox_machine *mc)
{
    memset(mc,0,sizeof(*mc));
    dosbox_machine_file(mc,"C:\\CONFIG.SYS",1);
    dosbox_machine_file(mc,"C:\\AUTOEXEC.BAT",0);
    dosbox_machine_finish(mc);   /* an incomplete pair falls back to driver files */
    char path[96],line[160];
    if (!(mc->available&(1u<<DW_EMS))) {
        static const char *const xms[]={"HIMEMX.EXE","HIMEM.SYS","HIMEM.EXE"};
        static const struct { const char *name,*suffix; } ems[]={{"JEMM386.EXE"," X=TEST NOVME NOINVLPG"},{"EMM386.EXE"," RAM"}};
        for (unsigned i=0;i<3;i++) if (dosbox_machine_find(xms[i],path,sizeof(path))) {
            for (unsigned k=0;k<2;k++) {
                char second[96]; if (!dosbox_machine_find(ems[k].name,second,sizeof(second))) continue;
                snprintf(line,sizeof(line),"DEVICE=%s",path); dosbox_machine_add(mc,DW_EMS,1,line);
                snprintf(line,sizeof(line),"DEVICE=%s%s",second,ems[k].suffix); dosbox_machine_add(mc,DW_EMS,1,line);
                dosbox_machine_add(mc,DW_EMS,1,"DOS=HIGH,UMB"); mc->source[DW_EMS]=DW_SOURCE_FILES; break;   /* l10n-ignore */
            }
            break;
        }
    }
    if (!(mc->available&(1u<<DW_MOUSE))) {
        static const char *const mouse[]={"CTMOUSE.EXE","MOUSE.COM","MOUSE.EXE"};
        for (unsigned i=0;i<3;i++) if (dosbox_machine_find(mouse[i],path,sizeof(path))) {
            dosbox_machine_add(mc,DW_MOUSE,0,path); mc->source[DW_MOUSE]=DW_SOURCE_FILES; break;
        }
    }
    if (!(mc->available&(1u<<DW_CDROM))) {
        static const char *const driver[]={"UDVD2.SYS","OAKCDROM.SYS","VIDE-CDD.SYS"}, *const extension[]={"SHSUCDX.COM","MSCDEX.EXE"};
        char second[96];
        for (unsigned i=0;i<3;i++) if (dosbox_machine_find(driver[i],path,sizeof(path))) {
            for (unsigned k=0;k<2;k++) if (dosbox_machine_find(extension[k],second,sizeof(second))) {
                snprintf(line,sizeof(line),"DEVICE=%s /D:CIUKICD1",path); dosbox_machine_add(mc,DW_CDROM,1,line);   /* l10n-ignore */
                snprintf(line,sizeof(line),"%s /D:CIUKICD1",second); dosbox_machine_add(mc,DW_CDROM,0,line);   /* l10n-ignore */
                mc->source[DW_CDROM]=DW_SOURCE_FILES; break;
            }
            break;
        }
    }
    if (!(mc->available&(1u<<DW_CACHE))) {
        static const char *const cache[]={"LBACACHE.COM","SMARTDRV.EXE"};
        for (unsigned i=0;i<2;i++) if (dosbox_machine_find(cache[i],path,sizeof(path))) {
            dosbox_machine_add(mc,DW_CACHE,0,path); mc->source[DW_CACHE]=DW_SOURCE_FILES; break;
        }
    }
    if (!(mc->available&(1u<<DW_DOSKEY))) {
        static const char *const doskey[]={"DOSKEY.COM","DOSKEY.EXE"};
        for (unsigned i=0;i<2;i++) if (dosbox_machine_find(doskey[i],path,sizeof(path))) {
            dosbox_machine_add(mc,DW_DOSKEY,0,path); mc->source[DW_DOSKEY]=DW_SOURCE_FILES; break;
        }
    }
    dosbox_machine_finish(mc);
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
    struct dosbox_pif_source *src=malloc(sizeof(*src)); if (!src) { errno=ENOMEM; return -1; }
    int found=dosbox_pif_lookup(p->key,src);
    if (found<0) { int e=errno; free(src); errno=e; return -1; }
    if(found<=0){
        if(p->key[0]<'A' || p->key[0]>'Z' || p->key[1]!=':' || p->key[2]!='\\'){free(src);return 0;}
        struct dosbox_profile *q=malloc(sizeof(*q));if(!q){free(src);errno=ENOMEM;return -1;}*q=*p;
        int inf=dosbox_pif_inf(q);
        if(inf<0){int saved=errno;free(q);free(src);errno=saved;return -1;}
        if(inf){
            if(dosbox_profile_save(q)){int saved=errno;free(q);free(src);errno=saved;return -1;}
            *p=*q;free(q);free(src);snprintf(name,name_size,"APPS.INF");return 1;
        }
        free(q);
        char folder[256];
        found=dosbox_pif_locate("C:\\WINDOWS\\_DEFAULT.EXE",folder,sizeof(folder),src->name,sizeof(src->name));
        if(found<=0){free(src);return found<0 && errno!=ENOENT ? -1 : 0;}
        int n=snprintf(src->path,sizeof(src->path),"%s%s",folder,src->name);
        if (n<0 || (size_t)n>=sizeof(src->path)) { free(src); errno=ENAMETOOLONG; return -1; }
        src->kind=DOSBOX_PIF_NATIVE;
    }
    uint8_t *data=malloc(DOSBOX_PIF_MAX); if (!data) { free(src); errno=ENOMEM; return -1; }
    int bytes=dosbox_pif_source_read(src,data,DOSBOX_PIF_MAX);
    struct dosbox_profile *q=malloc(sizeof(*q));   /* about 2.7 KiB */
    if (!q) { free(data); free(src); errno=ENOMEM; return -1; }
    *q=*p;
    int e=bytes<0 ? -1 : dosbox_pif_import(data,(size_t)bytes,q);
    free(data);
    if (e || dosbox_profile_save(q)) { int saved=errno; free(q); free(src); errno=saved; return -1; }
    *p=*q; free(q); snprintf(name,name_size,"%s",src->name); free(src);
    return 1;
}
/* Write the program's PIF beside it. 0 (name: the PIF's name), or -1 errno.
 * fx-bc-dos2: the PIF it replaces (beside the program, else the one Windows
 * would read for it) is the base: its foreign sections and unedited bytes
 * are kept (dosbox_pif_build). The fallback itself is never written. */
static inline int dosbox_pif_save(const struct dosbox_profile *p, const char *title, char *name, size_t name_size)
{
    char folder[256], pif[101], path[360];
    if (dosbox_pif_locate(p->key,folder,sizeof(folder),pif,sizeof(pif))<0) return -1;
    int n=snprintf(path,sizeof(path),"%s%s",folder,pif);
    if (n<0 || (size_t)n>=sizeof(path)) { errno=ENAMETOOLONG; return -1; }
    struct dosbox_pif_source *src=malloc(sizeof(*src));
    uint8_t *base=malloc(DOSBOX_PIF_MAX), *data=malloc(DOSBOX_PIF_MAX);
    if (!src || !base || !data) { free(src); free(base); free(data); errno=ENOMEM; return -1; }
    int bytes=-1;
    if (dosbox_pif_lookup(p->key,src)>0) bytes=dosbox_pif_source_read(src,base,DOSBOX_PIF_MAX);
    int size=dosbox_pif_build(p,title,bytes>0 ? base : NULL,bytes>0 ? (size_t)bytes : 0,data,DOSBOX_PIF_MAX);
    int e=size<0 || dosbox_pif_write(path,data,(size_t)size) ? -1 : 0;
    int error=errno; free(src); free(base); free(data); errno=error;
    if (e) return -1;
    snprintf(name,name_size,"%s",pif);
    return 0;
}
#endif
