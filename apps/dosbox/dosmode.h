/* fx-dosmode (DOS-9): per-program MS-DOS mode, the Windows 98 Program >
 * Advanced dialog ("MS-DOS mode", "Warn before entering MS-DOS mode", "Use
 * current MS-DOS configuration" or "Specify a new MS-DOS configuration" with
 * CONFIG.SYS and AUTOEXEC.BAT for MS-DOS mode; Resource Kit ch. 25,
 * wrkc25_3.htm "Changing Memory Settings"). A private versioned record beside
 * the G17 profile (same key and FNV hash), not a PIF.
 *
 * CiukiOS keeps the VMM resident: MS-DOS mode is one exclusive full-screen
 * CiukiDOS session (docs/design/dos-program-properties.md). The unified
 * guest boots one fixed CONFIG.SYS (scripts/unified_dos.py fork_config;
 * unified-dos-contract.md forbids extra memory managers and per-VM boot
 * files), so dosbox_dosmode_map classifies each line: applied (typed at the
 * session prompt before the program), provided (the session or the VMM
 * already supplies it), ignored (comments, batch echo state) or unsupported
 * (reported to the user, never silently dropped).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_DOSMODE_H
#define CIUKI_DOSBOX_DOSMODE_H
#include "program.h"
#include <ctype.h>
#include <stdlib.h>

#define DOSBOX_DOSMODE_MAGIC 0x314d4644u /* DFM1 */
#define DOSBOX_DOSMODE_TEXT 1024u        /* each of CONFIG.SYS and AUTOEXEC.BAT, NUL included */
#define DOSBOX_DOSMODE_LINES 24u         /* per file */
#define DOSBOX_DOSMODE_CONFIG_LINE 127u  /* a DOS CONFIG.SYS line */
/* The session's fixed configuration (scripts/unified_dos.py fork_config over
 * scripts/dos_conformance.py CONFIG; FreeDOS 2043 init-mod.h NFCBS/NSTACKS).
 * tests/host/desktop/test_dosbox_properties.py checks them against the scripts. */
#define DOSBOX_SESSION_FILES 40u
#define DOSBOX_SESSION_BUFFERS 10u
#define DOSBOX_SESSION_FCBS 16u
#define DOSBOX_SESSION_LASTDRIVE 'Z'
/* Restart in MS-DOS mode with the current configuration: Windows 98's
 * "Exit To Dos" PIF ran DOSSTART.BAT; CiukiOS runs one from the user's own
 * private C: when it exists. */
#define DOSBOX_DOSSTART_LINE "IF EXIST C:\\DOSSTART.BAT C:\\DOSSTART.BAT"
/* Key events beyond the G17 profile's: every mapped line, typed. */
#define DOSBOX_DOSMODE_KEYS (4u*(2u*DOSBOX_DOSMODE_TEXT+2u*DOSBOX_DOSMODE_LINES*8u+64u))

struct dosbox_dosmode {
    uint32_t magic;
    char key[97];
    uint32_t enabled, warn, custom;   /* custom: 0 current configuration, 1 a new one */
    char config[DOSBOX_DOSMODE_TEXT], autoexec[DOSBOX_DOSMODE_TEXT];
};
enum { DOSBOX_DM_IGNORED, DOSBOX_DM_APPLIED, DOSBOX_DM_PROVIDED, DOSBOX_DM_UNSUPPORTED };
enum { DOSBOX_DM_CONFIG, DOSBOX_DM_AUTOEXEC };
struct dosbox_dosmode_line { uint8_t file, number, status; const char *reason; };
#define DOSBOX_DOSMODE_TYPED (2u*DOSBOX_DOSMODE_LINES+1u)
struct dosbox_dosmode_plan {
    unsigned count, typed_count, applied, provided, unsupported;
    struct dosbox_dosmode_line lines[2u*DOSBOX_DOSMODE_LINES];
    char typed[DOSBOX_DOSMODE_TYPED][DOSBOX_COMMAND_MAX+1];
};

static inline void dosbox_dosmode_default(struct dosbox_dosmode *p, const char *key)
{
    memset(p,0,sizeof(*p)); p->magic=DOSBOX_DOSMODE_MAGIC; p->warn=1;
    snprintf(p->key,sizeof(p->key),"%s",key ? key : "");
}
static inline int dosbox_dosmode_path(const char *key, char *path, size_t size)
{
    uint64_t hash=UINT64_C(14695981039346656037);
    for (const unsigned char *s=(const unsigned char *)key;*s;s++) { hash^=*s; hash*=UINT64_C(1099511628211); }
    int n=snprintf(path,size,DOSBOX_SETTINGS_DIR "/dos-mode-%016llx.cfg",(unsigned long long)hash);
    if (n<0 || (size_t)n>=size) { errno=ENAMETOOLONG; return -1; }
    return 0;
}
/* 0, or the 1-based line that is too long, untypable or past the line count;
 * -1 without a terminating NUL. Printable ASCII and LF only: every
 * character the DOS Box types (autorun.h dosbox_key_for) and nothing else. */
static inline int dosbox_dosmode_text_error(const char *text, size_t line_max)
{
    if (!memchr(text,0,DOSBOX_DOSMODE_TEXT)) return -1;
    unsigned line=1, newlines=0; size_t length=0;
    for (const char *s=text;*s;s++) {
        /* A final newline after the last line is allowed. */
        if (*s=='\n') { if (++newlines>DOSBOX_DOSMODE_LINES) return (int)line+1; line++; length=0; continue; }
        if (line>DOSBOX_DOSMODE_LINES) return (int)line;
        int shift;
        if ((unsigned char)*s<32 || (unsigned char)*s>126 || !dosbox_key_for(*s,&shift) || ++length>line_max) return (int)line;
    }
    return 0;
}
static inline int dosbox_dosmode_default_record(const struct dosbox_dosmode *p)
{ return !p->enabled && p->warn && !p->custom && !p->config[0] && !p->autoexec[0]; }
static inline int dosbox_dosmode_valid(const struct dosbox_dosmode *p)
{
    if (p->magic!=DOSBOX_DOSMODE_MAGIC || !memchr(p->key,0,sizeof(p->key)) || !p->key[0] ||
        p->enabled>1 || p->warn>1 || p->custom>1) return 0;
    /* The DOS prompt itself is never a single-application program: Restart
     * in MS-DOS mode (Shut Down) is its MS-DOS mode. */
    if (p->enabled && p->key[0]=='@') return 0;
    return !dosbox_dosmode_text_error(p->config,DOSBOX_DOSMODE_CONFIG_LINE) &&
           !dosbox_dosmode_text_error(p->autoexec,DOSBOX_COMMAND_MAX);
}
/* 1 loaded, 0 missing, -1 invalid/I/O. The caller keeps the defaults. */
static inline int dosbox_dosmode_load(struct dosbox_dosmode *p)
{
    char path[192]; struct dosbox_dosmode next;
    if (dosbox_dosmode_path(p->key,path,sizeof(path))) return -1;
    FILE *f=fopen(path,"rb"); if (!f) return errno==ENOENT ? 0 : -1;
    size_t n=fread(&next,1,sizeof(next),f);
    int extra=fgetc(f), error=ferror(f), close_error=fclose(f);
    if (n!=sizeof(next) || extra!=EOF || error || close_error || !dosbox_dosmode_valid(&next) || strcmp(next.key,p->key)) {
        errno=EINVAL; return -1;
    }
    *p=next; return 1;
}
/* Atomic replace, as dosbox_profile_save; a default record removes the file
 * (nothing to remember). A record of another key at this hash is refused. */
static inline int dosbox_dosmode_save(const struct dosbox_dosmode *p)
{
    if (!dosbox_dosmode_valid(p)) { errno=EINVAL; return -1; }
    char path[192],temp[224];
    if (dosbox_dosmode_path(p->key,path,sizeof(path))) return -1;
    FILE *old=fopen(path,"rb");
    if (old) {
        struct dosbox_dosmode previous;
        size_t n=fread(&previous,1,sizeof(previous),old); int error=ferror(old); fclose(old);
        if (error) { errno=EIO; return -1; }
        if (n==sizeof(previous) && memchr(previous.key,0,sizeof(previous.key)) && strcmp(previous.key,p->key)) {
            errno=EEXIST; return -1;
        }
    } else if (errno!=ENOENT) return -1;
    if (dosbox_dosmode_default_record(p)) return unlink(path) && errno!=ENOENT ? -1 : 0;
    if (mkdir(DOSBOX_SETTINGS_DIR,0755) && errno!=EEXIST) return -1;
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

/* ---- Mapping onto the unified CiukiDOS session ------------------------ */
static inline int dm_word(const char *s, const char *word)
{
    size_t n=strlen(word);
    for (size_t i=0;i<n;i++) if (toupper((unsigned char)s[i])!=word[i]) return 0;
    return !s[n] || s[n]==' ' || s[n]=='=' || s[n]=='?';
}
/* Upper-case file name of a command or driver path, without directory and
 * (when strip) extension: "C:\DOS\HIMEM.SYS /TESTMEM:OFF" -> "HIMEM.SYS". */
static inline void dm_base(const char *s, char out[16], int strip)
{
    while (*s==' ') s++;
    size_t end=strcspn(s," /"), start=0;
    for (size_t i=0;i<end;i++) if (s[i]=='\\' || s[i]==':') start=i+1;
    size_t n=0;
    for (size_t i=start;i<end && n<15;i++) { if (strip && s[i]=='.') break; out[n++]=(char)toupper((unsigned char)s[i]); }
    out[n]=0;
}
static inline int dm_in(const char *name, const char *const *list)
{ for (;*list;list++) if (!strcmp(name,*list)) return 1; return 0; }
static const char *const dm_xms[]={"HIMEM.SYS","HIMEM.EXE","HIMEMX.EXE","HIMEMX.SYS","XMGR.SYS","FDXMS.SYS","FDXMS286.SYS",NULL};
static const char *const dm_ems[]={"EMM386.EXE","EMM386.SYS","JEMM386.EXE","JEMMEX.EXE","UMBPCI.SYS",NULL};
static const char *const dm_mouse[]={"MOUSE.SYS","MOUSE.COM","MOUSE.EXE","CTMOUSE.EXE","CTMOUSE.COM","LMOUSE.SYS",NULL};
static const char *const dm_cd[]={"OAKCDROM.SYS","VIDE-CDD.SYS","VIDECDD.SYS","ATAPICD.SYS","ATAPI_CD.SYS","CDROM.SYS","UIDE.SYS",
    "UDVD2.SYS","XCDROM.SYS","GSCDROM.SYS","SBIDE.SYS","AOATAPI.SYS","MTMCDAI.SYS","ECSCDIDE.SYS","SSCDROM.SYS","TEAC_CDI.SYS",NULL};
static const char *const dm_own[]={"CIUKIDF.SYS","CIUKIEMM.SYS",NULL};
static const char *const dm_codepage[]={"DISPLAY.SYS","COUNTRY.SYS","KEYBOARD.SYS","PRINTER.SYS",NULL};
#define DM_XMS "CiukiOS provides XMS and the HMA (the VMM's memory manager)."
#define DM_EMS "CiukiOS provides EMS and upper memory blocks (the VMM's memory manager)."
#define DM_MOUSE "CiukiOS provides the mouse (INT 33h, with the wheel)."
#define DM_CD "CiukiOS provides CD-ROM access (MSCDEX 2.23)."
#define DM_CACHE "CiukiOS caches the disks."
#define DM_FLOW "Batch labels, GOTO, SHIFT and parameters are not available: each line is typed at the prompt."
static inline unsigned dm_driver(const char *value, const char **reason)
{
    char name[16]; dm_base(value,name,0);
    if (dm_in(name,dm_xms)) { *reason=DM_XMS; return DOSBOX_DM_PROVIDED; }
    if (dm_in(name,dm_ems)) { *reason=DM_EMS; return DOSBOX_DM_PROVIDED; }
    if (dm_in(name,dm_mouse)) { *reason=DM_MOUSE; return DOSBOX_DM_PROVIDED; }
    if (dm_in(name,dm_cd)) { *reason=DM_CD; return DOSBOX_DM_PROVIDED; }
    if (dm_in(name,dm_own)) { *reason="The session already loads this CiukiOS driver."; return DOSBOX_DM_PROVIDED; }
    if (!strcmp(name,"SMARTDRV.EXE") || !strcmp(name,"SMARTDRV.SYS")) { *reason=DM_CACHE; return DOSBOX_DM_PROVIDED; }
    if (!strcmp(name,"ANSI.SYS") || !strcmp(name,"NANSI.SYS")) { *reason="No ANSI console driver is loaded in the session."; return DOSBOX_DM_UNSUPPORTED; }
    if (!strcmp(name,"SETVER.EXE")) { *reason="The DOS version table cannot be changed."; return DOSBOX_DM_UNSUPPORTED; }
    if (dm_in(name,dm_codepage)) { *reason="The session uses code page 437."; return DOSBOX_DM_UNSUPPORTED; }
    if (!strcmp(name,"DBLSPACE.SYS") || !strcmp(name,"DRVSPACE.SYS")) { *reason="Compressed drives are not supported."; return DOSBOX_DM_UNSUPPORTED; }
    *reason="CiukiOS cannot load DOS device drivers into the session."; return DOSBOX_DM_UNSUPPORTED;
}
/* A program the session or the VMM already provides (AUTOEXEC.BAT and
 * INSTALL=): typing it would load a second, competing owner. */
static inline const char *dm_provided_program(const char *command)
{
    char name[16]; dm_base(command,name,1);
    if (!strcmp(name,"MSCDEX") || !strcmp(name,"SHSUCDX")) return DM_CD;
    if (!strcmp(name,"MOUSE") || !strcmp(name,"CTMOUSE") || !strcmp(name,"LMOUSE")) return DM_MOUSE;
    if (!strcmp(name,"SMARTDRV") || !strcmp(name,"LBACACHE")) return DM_CACHE;
    if (!strcmp(name,"DOSKEY")) return "The CiukiDOS shell keeps a command history.";
    if (!strcmp(name,"SHARE")) return "The session already loads SHARE.";
    if (!strcmp(name,"HIMEM") || !strcmp(name,"HIMEMX")) return DM_XMS;
    if (!strcmp(name,"EMM386") || !strcmp(name,"JEMM386") || !strcmp(name,"JEMMEX")) return DM_EMS;
    return NULL;
}
static inline unsigned dm_number(const char *s, unsigned *value)
{
    char *end; while (*s==' ') s++;
    unsigned long n=strtoul(s,&end,10);
    if (end==s || n>65535) return 0;
    while (*end==' ') end++;
    if (*end && *end!=',') return 0;
    *value=(unsigned)n; return 1;
}
static inline unsigned dm_config(const char *s, char typed[DOSBOX_COMMAND_MAX+1], const char **reason)
{
    typed[0]=0;
    if (!*s) { *reason="Empty line."; return DOSBOX_DM_IGNORED; }
    if (*s==';' || dm_word(s,"REM")) { *reason="Comment."; return DOSBOX_DM_IGNORED; }
    if (*s=='[' || dm_word(s,"MENUITEM") || dm_word(s,"MENUDEFAULT") || dm_word(s,"MENUCOLOR") ||
        dm_word(s,"SUBMENU") || dm_word(s,"INCLUDE")) { *reason="Startup menus are not available in CiukiOS MS-DOS mode."; return DOSBOX_DM_UNSUPPORTED; }
    char name[16]; size_t n=0;
    while (s[n] && s[n]!='=' && s[n]!=' ' && s[n]!='?' && n<15) { name[n]=(char)toupper((unsigned char)s[n]); n++; }
    name[n]=0;
    const char *value=s+n;
    while (*value=='?' || *value==' ') value++;
    int assigned=*value=='=';
    if (assigned) value++;
    while (*value==' ') value++;
    unsigned number;
    if (!strcmp(name,"DOS") && assigned) { *reason="The session keeps DOS=UMB,LOW: the kernel stays in conventional memory, upper memory is linked."; return DOSBOX_DM_PROVIDED; }
    if ((!strcmp(name,"FILES") || !strcmp(name,"FILESHIGH")) && assigned && dm_number(value,&number) && number) {
        *reason=number<=DOSBOX_SESSION_FILES ? "The session provides FILES=40." : "The session provides FILES=40; more open files are not available.";
        return number<=DOSBOX_SESSION_FILES ? DOSBOX_DM_PROVIDED : DOSBOX_DM_UNSUPPORTED;
    }
    if ((!strcmp(name,"FCBS") || !strcmp(name,"FCBSHIGH")) && assigned && dm_number(value,&number) && number) {
        *reason=number<=DOSBOX_SESSION_FCBS ? "The session provides FCBS=16." : "The session provides FCBS=16; more FCBs are not available.";
        return number<=DOSBOX_SESSION_FCBS ? DOSBOX_DM_PROVIDED : DOSBOX_DM_UNSUPPORTED;
    }
    if ((!strcmp(name,"BUFFERS") || !strcmp(name,"BUFFERSHIGH")) && assigned && dm_number(value,&number)) { *reason="CiukiOS caches the disks; the session keeps BUFFERS=10."; return DOSBOX_DM_PROVIDED; }
    if ((!strcmp(name,"LASTDRIVE") || !strcmp(name,"LASTDRIVEHIGH")) && assigned &&
        isalpha((unsigned char)value[0]) && (!value[1] || value[1]==' ')) { *reason="The session provides drive letters up to Z."; return DOSBOX_DM_PROVIDED; }
    if ((!strcmp(name,"STACKS") || !strcmp(name,"STACKSHIGH")) && assigned && dm_number(value,&number)) { *reason="The CiukiOS VMM handles hardware interrupts; the session keeps its stacks."; return DOSBOX_DM_PROVIDED; }
    if (!strcmp(name,"BREAK") && assigned && (dm_word(value,"ON") || dm_word(value,"OFF"))) {
        snprintf(typed,DOSBOX_COMMAND_MAX+1,"BREAK %s",dm_word(value,"ON") ? "ON" : "OFF");
        *reason="Typed at the prompt."; return DOSBOX_DM_APPLIED;
    }
    if (!strcmp(name,"SET") && *value && strchr(value,'=') && value[0]!='=') {
        if (strlen(value)+4>DOSBOX_COMMAND_MAX) { *reason="Too long for the DOS prompt (96 characters)."; return DOSBOX_DM_UNSUPPORTED; }
        snprintf(typed,DOSBOX_COMMAND_MAX+1,"SET %s",value); *reason="Typed at the prompt."; return DOSBOX_DM_APPLIED;
    }
    if ((!strcmp(name,"DEVICE") || !strcmp(name,"DEVICEHIGH")) && assigned && *value) return dm_driver(value,reason);
    if ((!strcmp(name,"INSTALL") || !strcmp(name,"INSTALLHIGH")) && assigned && *value) {
        const char *provided=dm_provided_program(value);
        if (provided) { *reason=provided; return DOSBOX_DM_PROVIDED; }
        int high=!strcmp(name,"INSTALLHIGH");
        if (strlen(value)+(high ? 3u : 0u)>DOSBOX_COMMAND_MAX) { *reason="Too long for the DOS prompt (96 characters)."; return DOSBOX_DM_UNSUPPORTED; }
        snprintf(typed,DOSBOX_COMMAND_MAX+1,"%s%s",high ? "LH " : "",value);
        *reason="Loaded at the prompt before the AUTOEXEC.BAT lines."; return DOSBOX_DM_APPLIED;
    }
    if (!strcmp(name,"SHELL") || !strcmp(name,"SHELLHIGH")) { *reason="The session's command interpreter is the CiukiDOS shell."; return DOSBOX_DM_UNSUPPORTED; }
    if (!strcmp(name,"COUNTRY")) { *reason="The session uses code page 437 and United States conventions."; return DOSBOX_DM_UNSUPPORTED; }
    if (!strcmp(name,"NUMLOCK")) { *reason="Keyboard lock states follow CiukiOS."; return DOSBOX_DM_UNSUPPORTED; }
    if (!strcmp(name,"SWITCHES")) { *reason="Startup switches are not available."; return DOSBOX_DM_UNSUPPORTED; }
    *reason="Not available in the CiukiDOS session."; return DOSBOX_DM_UNSUPPORTED;
}
static inline unsigned dm_autoexec(const char *s, char typed[DOSBOX_COMMAND_MAX+1], const char **reason)
{
    typed[0]=0;
    while (*s=='@' || *s==' ') s++;
    if (!*s) { *reason="Empty line."; return DOSBOX_DM_IGNORED; }
    if ((s[0]==':' && s[1]==':') || dm_word(s,"REM")) { *reason="Comment."; return DOSBOX_DM_IGNORED; }
    if (s[0]==':' || dm_word(s,"GOTO") || dm_word(s,"SHIFT")) { *reason=DM_FLOW; return DOSBOX_DM_UNSUPPORTED; }
    for (const char *p=s;*p;p++) if (p[0]=='%' && p[1]>='0' && p[1]<='9') { *reason=DM_FLOW; return DOSBOX_DM_UNSUPPORTED; }
    if (dm_word(s,"IF")) for (const char *p=s;*p;p++) if (*p==' ' && dm_word(p+1,"GOTO")) { *reason=DM_FLOW; return DOSBOX_DM_UNSUPPORTED; }
    if (dm_word(s,"ECHO")) {
        const char *state=s+4; while (*state==' ') state++;
        if ((dm_word(state,"OFF") && !state[3]) || (dm_word(state,"ON") && !state[2])) {
            *reason="ECHO ON and OFF apply to batch files: each line is typed at the prompt."; return DOSBOX_DM_IGNORED;
        }
    }
    if (dm_word(s,"EXIT")) { *reason="EXIT ends the MS-DOS mode session: type it at the prompt to return to CiukiOS."; return DOSBOX_DM_UNSUPPORTED; }
    const char *program=s;
    if (dm_word(s,"LH") || dm_word(s,"LOADHIGH")) { program=s+strcspn(s," "); while (*program==' ') program++; }
    char name[16]; dm_base(program,name,1);
    if (!strcmp(name,"WIN")) { *reason="Windows is not started from MS-DOS mode: type EXIT to return to CiukiOS."; return DOSBOX_DM_UNSUPPORTED; }
    const char *provided=dm_provided_program(program);
    if (provided) { *reason=provided; return DOSBOX_DM_PROVIDED; }
    snprintf(typed,DOSBOX_COMMAND_MAX+1,"%s",s);
    *reason="Typed at the prompt."; return DOSBOX_DM_APPLIED;
}
/* The session plan. NULL or "Use current MS-DOS configuration": nothing is
 * typed, except DOSSTART.BAT for Restart in MS-DOS mode (restart != 0).
 * Typed order: CONFIG.SYS SET/BREAK/INSTALL lines, then AUTOEXEC.BAT. */
static inline int dosbox_dosmode_map(const struct dosbox_dosmode *p, int restart, struct dosbox_dosmode_plan *plan)
{
    memset(plan,0,sizeof(*plan));
    if (restart) snprintf(plan->typed[plan->typed_count++],DOSBOX_COMMAND_MAX+1,"%s",DOSBOX_DOSSTART_LINE);
    if (!p || !p->custom) return 0;
    if (!dosbox_dosmode_valid(p)) { errno=EINVAL; return -1; }
    for (unsigned file=0;file<2;file++) {
        const char *text=file ? p->autoexec : p->config;
        unsigned number=0;
        while (*text && number<DOSBOX_DOSMODE_LINES) {
            char line[DOSBOX_DOSMODE_CONFIG_LINE+1]; size_t n=strcspn(text,"\n");
            memcpy(line,text,n); line[n]=0; text+=n+(text[n]=='\n');
            number++;
            char *s=line; while (*s==' ') s++;
            size_t end=strlen(s); while (end && s[end-1]==' ') s[--end]=0;
            struct dosbox_dosmode_line *r=&plan->lines[plan->count++];
            char typed[DOSBOX_COMMAND_MAX+1];
            r->file=(uint8_t)file; r->number=(uint8_t)number;
            r->status=(uint8_t)(file ? dm_autoexec(s,typed,&r->reason) : dm_config(s,typed,&r->reason));
            if (r->status==DOSBOX_DM_APPLIED) {
                plan->applied++;
                snprintf(plan->typed[plan->typed_count++],DOSBOX_COMMAND_MAX+1,"%s",typed);
            } else if (r->status==DOSBOX_DM_PROVIDED) plan->provided++;
            else if (r->status==DOSBOX_DM_UNSUPPORTED) plan->unsupported++;
        }
    }
    return 0;
}
/* "CONFIG.SYS 3, AUTOEXEC.BAT 5": the unsupported lines for the dialog. */
static inline void dosbox_dosmode_report(const struct dosbox_dosmode_plan *plan, char *out, size_t size)
{
    size_t at=0; out[0]=0;
    for (unsigned file=0;file<2;file++) {
        int first=1;
        for (unsigned i=0;i<plan->count;i++) {
            const struct dosbox_dosmode_line *r=&plan->lines[i];
            if (r->file!=file || r->status!=DOSBOX_DM_UNSUPPORTED) continue;
            int n=snprintf(out+at,size-at,"%s%s%u",first ? (at ? "; " : "") : ",",first ? (file ? "AUTOEXEC.BAT " : "CONFIG.SYS ") : " ",r->number);
            if (n<0 || (size_t)n>=size-at) return;
            at+=(size_t)n; first=0;
        }
    }
}
/* The session's key events: the plan's lines, then the G17 profile's
 * working directory, startup batch and command (dosbox_profile_keys). */
static inline int dosbox_dosmode_keys(const struct dosbox_dosmode_plan *plan, const struct dosbox_profile *p,
                                      struct dosbox_key *keys, unsigned capacity)
{
    unsigned at=0;
    for (unsigned i=0;i<plan->typed_count;i++) {
        int n=dosbox_profile_line(plan->typed[i],keys,at,capacity);
        if (n<0) return -1;
        at=(unsigned)n;
    }
    if (p->command[0] || p->directory[0] || p->batch[0]) {
        int n=dosbox_profile_keys(p,keys+at,capacity-at);
        if (n<0) return -1;
        dosbox_keys_rebase(keys+at,(unsigned)n,at);
        at+=(unsigned)n;
    }
    return (int)at;
}
#endif
