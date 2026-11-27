/* fx-bc-dos2: the Configuration options of CiukiDOS mode (Windows 98:
 * Program > Advanced > "Specify a new MS-DOS configuration" > Configuration,
 * Resource Kit ch. 25 "Changing Memory Settings": EMS, Direct Disk Access
 * and the other options added to the custom CONFIG.SYS/AUTOEXEC.BAT).
 *
 * Windows 98 keeps each option under HKLM\...\CurrentVersion\MS-DOS
 * Options\<option> with the CONFIG.SYS and AUTOEXEC.BAT lines it adds, an
 * ORDER and a StdOption bit equal to the PIF95.H RMOPT_* flag (mouse 1, EMS
 * 2, CD-ROM 4, network 8, disk lock 10h); the lines name Windows' own
 * real-mode drivers. CiukiOS ships no real-mode drivers, so every option's
 * lines come from the machine (this computer's own C:\CONFIG.SYS and
 * C:\AUTOEXEC.BAT, else installed driver files: dosbox_machine_scan in
 * pif.h); an option without them is shown unavailable. The program supplies
 * the options it needs (Apps.inf mse/ems/cdr, profile realmode).
 * Not offered: network (RMOPT_NETWORK: a real-mode network client is not a
 * line set this machine can supply) and Direct Disk Access (RMOPT_DISKLOCK:
 * Windows' volume lock for its protected-mode file system; the CiukiDOS
 * mode boot owns the disks alone). Pure logic, no I/O.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_DOSMODE_WIZARD_H
#define CIUKI_DOSBOX_DOSMODE_WIZARD_H
#include "dosmode.h"
#include <ctype.h>
#include <strings.h>

enum { DW_EMS, DW_MOUSE, DW_CDROM, DW_CACHE, DW_DOSKEY, DW_SOUND, DW_OPTIONS };
#define DW_LINES 4u
#define DW_ALL ((1u<<DW_OPTIONS)-1u)
enum { DW_SOURCE_NONE, DW_SOURCE_CONFIG, DW_SOURCE_FILES };
struct dosbox_machine {
    uint32_t available;   /* 1u << DW_* */
    uint8_t source[DW_OPTIONS];
    char config[DW_OPTIONS][DW_LINES][DOSBOX_DOSMODE_CONFIG_LINE+1];
    char autoexec[DW_OPTIONS][DW_LINES][DOSBOX_COMMAND_MAX+1];
};
struct dosbox_wizard_option { uint32_t rmopt; const char *name, *tip; };
static const struct dosbox_wizard_option dosbox_wizard_options[DW_OPTIONS]={
    {DOSBOX_RMOPT_EMS,N_("Expanded memory (EMS)"),N_("Loads this computer's XMS and EMS memory managers for programs that need expanded memory.")},
    {DOSBOX_RMOPT_MOUSE,N_("Mouse"),N_("Loads this computer's real-mode mouse driver.")},
    {DOSBOX_RMOPT_CDROM,N_("CD-ROM drive"),N_("Loads this computer's CD-ROM driver and its MSCDEX-compatible extension.")},
    {0,N_("Disk cache"),N_("Loads this computer's real-mode disk cache.")},
    {0,N_("Command-line editing (DOSKEY)"),N_("Recalls and edits earlier commands at the CiukiDOS prompt.")},
    {0,N_("Sound card"),N_("Uses the sound card settings and drivers of this computer's own configuration.")},
};
static inline int dw_same_line(const char *a,const char *b)
{
    while (*a==' ' || *a=='\t') a++;
    while (*b==' ' || *b=='\t') b++;
    size_t n=strlen(a),m=strlen(b);
    while (n && (a[n-1]==' ' || a[n-1]=='\t')) n--;
    while (m && (b[m-1]==' ' || b[m-1]=='\t')) m--;
    return n==m && !strncasecmp(a,b,n);
}
static inline int dw_has_line(const char *text,const char *line)
{
    while (*text) {
        size_t n=strcspn(text,"\n"); char buffer[DOSBOX_DOSMODE_CONFIG_LINE+2];
        if (n<sizeof(buffer)) { memcpy(buffer,text,n); buffer[n]=0; if (dw_same_line(buffer,line)) return 1; }
        text+=n+(text[n]=='\n');
    }
    return 0;
}
static inline unsigned dw_lines(const struct dosbox_machine *mc,unsigned option,int config)
{
    unsigned n=0;
    while (n<DW_LINES && (config ? mc->config[option][n][0] : mc->autoexec[option][n][0])) n++;
    return n;
}
/* Options whose lines are all in the texts (the dialog's check marks). */
static inline uint32_t dosbox_wizard_state(const struct dosbox_dosmode *m,const struct dosbox_machine *mc)
{
    uint32_t state=0;
    for (unsigned o=0;o<DW_OPTIONS;o++) {
        if (!(mc->available&(1u<<o))) continue;
        int all=dw_lines(mc,o,1)+dw_lines(mc,o,0)>0;
        for (unsigned l=0;all && l<dw_lines(mc,o,1);l++) all=dw_has_line(m->config,mc->config[o][l]);
        for (unsigned l=0;all && l<dw_lines(mc,o,0);l++) all=dw_has_line(m->autoexec,mc->autoexec[o][l]);
        if (all) state|=1u<<o;
    }
    return state;
}
/* The options proposed for a program: those it needs (RMOPT), and the
 * machine's own sound configuration, which DOS games look for. */
static inline uint32_t dosbox_wizard_proposal(const struct dosbox_machine *mc,uint32_t realmode)
{
    uint32_t want=1u<<DW_SOUND;
    for (unsigned o=0;o<DW_OPTIONS;o++) if (dosbox_wizard_options[o].rmopt&realmode) want|=1u<<o;
    return want&mc->available;
}
/* Rewrites one text: lines of deselected options removed, missing lines of
 * selected ones added (EMS first in CONFIG.SYS, the others appended, in
 * option order). 0, or -1 errno E2BIG: the result would not fit. */
static inline int dw_rewrite(char *text,const struct dosbox_machine *mc,uint32_t selected,int config)
{
    char *out=calloc(1,DOSBOX_DOSMODE_TEXT*2); if (!out) { errno=ENOMEM; return -1; }
    size_t at=0; int overflow=0;
#define DW_PUT(s) do { size_t _n=strlen(s); if (at+_n+2>DOSBOX_DOSMODE_TEXT*2) overflow=1; else { if (at) out[at++]='\n'; memcpy(out+at,s,_n); at+=_n; } } while (0)
    if (config && (selected&(1u<<DW_EMS)))
        for (unsigned l=0;l<dw_lines(mc,DW_EMS,1);l++) if (!dw_has_line(text,mc->config[DW_EMS][l])) DW_PUT(mc->config[DW_EMS][l]);
    const char *s=text;
    while (*s) {
        size_t n=strcspn(s,"\n"); char line[DOSBOX_DOSMODE_CONFIG_LINE+2]={0};
        if (n<sizeof(line)) memcpy(line,s,n);
        int drop=0;
        for (unsigned o=0;o<DW_OPTIONS && !drop;o++) {
            if ((selected&(1u<<o)) || !(mc->available&(1u<<o))) continue;
            for (unsigned l=0;l<dw_lines(mc,o,config) && !drop;l++) drop=dw_same_line(line,config ? mc->config[o][l] : mc->autoexec[o][l]);
        }
        if (!drop) { char keep[DOSBOX_DOSMODE_TEXT]; snprintf(keep,sizeof(keep),"%.*s",(int)n,s); DW_PUT(keep); }
        s+=n+(s[n]=='\n');
    }
    for (unsigned o=0;o<DW_OPTIONS;o++) {
        if (!(selected&(1u<<o)) || (config && o==DW_EMS)) continue;
        for (unsigned l=0;l<dw_lines(mc,o,config);l++) {
            const char *line=config ? mc->config[o][l] : mc->autoexec[o][l];
            if (!dw_has_line(out,line)) DW_PUT(line);
        }
    }
#undef DW_PUT
    out[at]=0;
    if (overflow || at>=DOSBOX_DOSMODE_TEXT || dosbox_dosmode_text_error(out,config ? DOSBOX_DOSMODE_CONFIG_LINE : DOSBOX_COMMAND_MAX)) {
        free(out); errno=E2BIG; return -1;
    }
    memcpy(text,out,at+1); free(out); return 0;
}
static inline int dosbox_wizard_apply(struct dosbox_dosmode *m,const struct dosbox_machine *mc,uint32_t selected)
{
    struct dosbox_dosmode *next=malloc(sizeof(*next)); if (!next) { errno=ENOMEM; return -1; }
    *next=*m; selected&=mc->available;
    if (dw_rewrite(next->config,mc,selected,1) || dw_rewrite(next->autoexec,mc,selected,0)) { int e=errno; free(next); errno=e; return -1; }
    *m=*next; free(next); return 0;
}
/* Classification of one machine line (dosmode.h driver tables): the option
 * it belongs to, or -1. config: a CONFIG.SYS line, else AUTOEXEC.BAT. */
static const char *const dw_sound_drivers[]={"CTSB16.SYS","CTMMSYS.SYS","SBCD.SYS","VIBRA16.SYS",NULL};
static const char *const dw_sound_programs[]={"DIAGNOSE","CTCM","CTCU","AWEUTIL","SBCONFIG","MIXERSET","SB16SET","ULTRINIT","SBEMU","SBSET",NULL};
static inline int dosbox_wizard_classify(const char *line,int config)
{
    const char *s=line; while (*s==' ' || *s=='\t' || *s=='@') s++;
    char name[16];
    if (config) {
        if (dm_word(s,"DOS")) {
            const char *v=s+3; while (*v==' ') v++;
            char upper[DOSBOX_DOSMODE_CONFIG_LINE+1]; size_t n=0;
            for (;v[n] && n<DOSBOX_DOSMODE_CONFIG_LINE;n++) upper[n]=(char)toupper((unsigned char)v[n]);
            upper[n]=0;
            return upper[0]=='=' && (strstr(upper,"UMB") || strstr(upper,"HIGH")) ? DW_EMS : -1;
        }
        if (!dm_word(s,"DEVICE") && !dm_word(s,"DEVICEHIGH")) return -1;
        const char *v=strchr(s,'='); if (!v) return -1;
        dm_base(v+1,name,0);
        if (dm_in(name,dm_xms) || dm_in(name,dm_ems)) return DW_EMS;
        if (dm_in(name,dm_mouse)) return DW_MOUSE;
        if (dm_in(name,dm_cd)) return DW_CDROM;
        if (!strcmp(name,"SMARTDRV.EXE") || !strcmp(name,"SMARTDRV.SYS")) return DW_CACHE;
        if (dm_in(name,dw_sound_drivers)) return DW_SOUND;
        return -1;
    }
    if (dm_word(s,"SET")) {
        const char *v=s+3; while (*v==' ') v++;
        return dm_word(v,"BLASTER") || dm_word(v,"SOUND") || dm_word(v,"ULTRASND") || dm_word(v,"ULTRADIR") ||
               dm_word(v,"MIDI") ? DW_SOUND : -1;
    }
    const char *program=s;
    if (dm_word(s,"LH") || dm_word(s,"LOADHIGH")) { program=s+strcspn(s," "); while (*program==' ') program++; }
    dm_base(program,name,1);
    if (!strcmp(name,"MSCDEX") || !strcmp(name,"SHSUCDX")) return DW_CDROM;
    if (!strcmp(name,"MOUSE") || !strcmp(name,"CTMOUSE") || !strcmp(name,"LMOUSE")) return DW_MOUSE;
    if (!strcmp(name,"SMARTDRV") || !strcmp(name,"LBACACHE")) return DW_CACHE;
    if (!strcmp(name,"DOSKEY")) return DW_DOSKEY;
    if (dm_in(name,dw_sound_programs)) return DW_SOUND;
    return -1;
}
/* Add a machine line to an option (bounded; extra lines are not kept). */
static inline void dosbox_machine_add(struct dosbox_machine *mc,unsigned option,int config,const char *line)
{
    size_t limit=config ? DOSBOX_DOSMODE_CONFIG_LINE : DOSBOX_COMMAND_MAX;
    const char *s=line; while (*s==' ' || *s=='\t') s++;
    size_t n=strlen(s); while (n && (s[n-1]==' ' || s[n-1]=='\t' || s[n-1]=='\r')) n--;
    if (!n || n>limit) return;
    for (size_t i=0;i<n;i++) { int shift; if ((unsigned char)s[i]<32 || (unsigned char)s[i]>126 || !dosbox_key_for(s[i],&shift)) return; }
    unsigned k=dw_lines(mc,option,config);
    if (k>=DW_LINES) return;
    char *slot=config ? mc->config[option][k] : mc->autoexec[option][k];
    memcpy(slot,s,n); slot[n]=0;
    mc->available|=1u<<option;
}
/* An option is complete only with its counterpart: EMS needs a memory
 * manager in CONFIG.SYS, the CD-ROM both its driver and the extension. */
static inline void dosbox_machine_finish(struct dosbox_machine *mc)
{
    int ems=0,cd_driver=0,cd_extension=dw_lines(mc,DW_CDROM,0)>0;
    for (unsigned l=0;l<dw_lines(mc,DW_EMS,1);l++) {
        char name[16]; const char *v=strchr(mc->config[DW_EMS][l],'=');
        if (v && !dm_word(mc->config[DW_EMS][l],"DOS")) { dm_base(v+1,name,0); ems|=dm_in(name,dm_ems); }
    }
    for (unsigned l=0;l<dw_lines(mc,DW_CDROM,1);l++) cd_driver=1;
    if (!ems) { memset(mc->config[DW_EMS],0,sizeof(mc->config[DW_EMS])); memset(mc->autoexec[DW_EMS],0,sizeof(mc->autoexec[DW_EMS])); mc->available&=~(1u<<DW_EMS); }
    if (!cd_driver || !cd_extension) { memset(mc->config[DW_CDROM],0,sizeof(mc->config[DW_CDROM])); memset(mc->autoexec[DW_CDROM],0,sizeof(mc->autoexec[DW_CDROM])); mc->available&=~(1u<<DW_CDROM); }
    for (unsigned o=0;o<DW_OPTIONS;o++) if (!(mc->available&(1u<<o))) mc->source[o]=DW_SOURCE_NONE;
}
#endif
