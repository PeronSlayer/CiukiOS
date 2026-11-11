/* fx-bc-dos2: the DOS PATH a program gets, as Windows 98 derives it.
 *
 * Windows 98 looks for a program's PIF "in the path specified in
 * Autoexec.bat" (Resource Kit ch. 25, Changing PIF Files), the environment
 * its real-mode startup built; a program's own Batch file then runs before
 * it (Setting Paths). A CiukiOS DOS window boots the unified CiukiDOS guest,
 * whose session shell runs C:\FDAUTO.BAT of the user's private C: (the
 * FreeDOS name of AUTOEXEC.BAT: scripts/unified_dos.py, src/com/dossh.asm
 * "/K C:\FDAUTO.BAT"). That file is read without a VM through the kernel's
 * PRIVATE_FILE operation and its PATH is evaluated here the way FreeCOM
 * runs it: K2043 starts the master environment with PATH=. (kernel/main.c),
 * then PATH and SET change it, %NAME% expands (FreeCOM cmd/path.c, cmd/set.c),
 * CALL runs another batch and returns, GOTO jumps to a label, and IF [NOT]
 * EXIST tests a file. Conditions that depend on a run (ERRORLEVEL, string
 * comparison of runtime values) are not evaluated: such lines are skipped.
 * No line is ever executed as a program by the native properties code.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_DOSPATH_H
#define CIUKI_DOSBOX_DOSPATH_H
#include <ciuki/abi.h>
#include <ciuki/dosvm.h>
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define DOSBOX_ENV_VARS 24u
#define DOSBOX_ENV_VALUE 256u
#define DOSBOX_BATCH_STEPS 2048u     /* lines evaluated, GOTO loops included */
#define DOSBOX_BATCH_DEPTH 4u        /* nested CALL */
#define DOSBOX_SESSION_AUTOEXEC "C:\\FDAUTO.BAT"   /* l10n-ignore */

/* The buffer of the request in flight: the record holds the i686 32-bit
 * address; host harnesses compare it with this pointer. */
static void *dosbox_private_buffer;
/* One file of the private C: (CIUKI_DOSVM_PRIVATE_FILE). 0 and *n bytes,
 * or -1 errno (ENOENT absent, EISDIR a directory, EFBIG too large). */
static inline int dosbox_private_read(const char *path,void *buffer,size_t cap,size_t *n)
{
    size_t length=strlen(path);
    if (length+1>CIUKI_DOSVM_PRIVATE_PATH_MAX || cap<16 || cap>CIUKI_DOSVM_PRIVATE_FILE_MAX || length+1>cap) { errno=EINVAL; return -1; }
    struct ciuki_dosvm_command c; memset(&c,0,sizeof(c));
    c.version=CIUKI_DOSVM_VERSION; c.size=sizeof(c);
    memcpy(buffer,path,length+1);
    c.text.buffer=(uint32_t)(uintptr_t)buffer; c.text.capacity=(uint32_t)cap;
    dosbox_private_buffer=buffer;
    int e=ciuki_dosvm(CIUKI_DOSVM_PRIVATE_FILE,&c);
    dosbox_private_buffer=NULL;
    if (e) return -1;
    if (c.changed>cap) { errno=EIO; return -1; }
    *n=c.changed; return 0;
}

struct dosbox_env { unsigned count; char name[DOSBOX_ENV_VARS][16]; char value[DOSBOX_ENV_VARS][DOSBOX_ENV_VALUE]; };
static inline char *dosbox_env_get(struct dosbox_env *e,const char *name)
{
    for (unsigned i=0;i<e->count;i++) if (!strcasecmp(e->name[i],name)) return e->value[i];
    return NULL;
}
/* SET semantics: an empty value removes the variable. 0, or -1 when full. */
static inline int dosbox_env_set(struct dosbox_env *e,const char *name,const char *value)
{
    size_t n=strlen(name);
    if (!n || n>=sizeof(e->name[0])) return -1;
    for (unsigned i=0;i<e->count;i++) if (!strcasecmp(e->name[i],name)) {
        if (!*value) { e->count--; if (i!=e->count) { memcpy(e->name[i],e->name[e->count],sizeof(e->name[0])); memcpy(e->value[i],e->value[e->count],sizeof(e->value[0])); } return 0; }
        snprintf(e->value[i],sizeof(e->value[i]),"%s",value); return 0;
    }
    if (!*value) return 0;
    if (e->count==DOSBOX_ENV_VARS) return -1;
    for (size_t k=0;k<=n;k++) e->name[e->count][k]=(char)toupper((unsigned char)name[k]);
    snprintf(e->value[e->count],sizeof(e->value[0]),"%s",value);
    e->count++; return 0;
}
/* %NAME% from the environment (an unknown name expands to nothing), %% is
 * a percent sign; %0-%9 are batch parameters, empty here. */
static inline void dosbox_env_expand(struct dosbox_env *e,const char *in,char *out,size_t cap)
{
    size_t at=0;
    while (*in && at+1<cap) {
        if (*in!='%') { out[at++]=*in++; continue; }
        if (in[1]=='%') { out[at++]='%'; in+=2; continue; }
        if (in[1]>='0' && in[1]<='9') { in+=2; continue; }
        const char *end=strchr(in+1,'%');
        if (!end || end-in-1>=16) { out[at++]=*in++; continue; }
        char name[16]; memcpy(name,in+1,(size_t)(end-in-1)); name[end-in-1]=0;
        const char *v=dosbox_env_get(e,name);
        for (;v && *v && at+1<cap;v++) out[at++]=*v;
        in=end+1;
    }
    out[at]=0;
}
static inline int dosbox_batch_word(const char *s,const char *word)
{
    size_t n=strlen(word);
    return !strncasecmp(s,word,n) && (!s[n] || s[n]==' ' || s[n]=='\t' || (s[n]=='=' && !strcasecmp(word,"PATH")) || s[n]==';');
}
static inline const char *dosbox_batch_skip(const char *s) { while (*s==' ' || *s=='\t') s++; return s; }
/* IF [NOT] EXIST: a guest path; C: is the private drive, D: the native
 * system root (read-only view, the guest's D:). Other drives are false. */
static inline int dosbox_guest_exists(const char *path)
{
    char name[CIUKI_DOSVM_PRIVATE_PATH_MAX]; size_t n=strlen(path);
    if (n<3 || n>=sizeof(name) || path[1]!=':' || path[2]!='\\') return 0;
    memcpy(name,path,n+1);
    for (char *c=name;*c;c++) *c=(char)toupper((unsigned char)*c);
    /* FILE\NUL is the classic directory test. */
    if (n>4 && !strcmp(name+n-4,"\\NUL")) name[n-4]=0;
    if (name[0]=='C') {
        uint8_t *buffer=malloc(CIUKI_DOSVM_PRIVATE_FILE_MAX); if (!buffer) return 0;
        size_t got=0; int e=dosbox_private_read(name,buffer,CIUKI_DOSVM_PRIVATE_FILE_MAX,&got);
        int error=errno; free(buffer);
        return !e || error==EISDIR || error==EFBIG;
    }
#ifdef DOSBOX_NATIVE_EXISTS
    if (name[0]=='D') { name[0]='C'; return DOSBOX_NATIVE_EXISTS(name); }
#endif
    return 0;
}
struct dosbox_batch_state { struct dosbox_env env; unsigned steps; char line[DOSBOX_ENV_VALUE], expanded[DOSBOX_ENV_VALUE]; };
static inline int dosbox_batch_run(struct dosbox_batch_state *st,const char *file,unsigned depth);
/* One evaluated line: 0 continue, 1 jump (*label set), 2 stop this batch. */
static inline int dosbox_batch_line(struct dosbox_batch_state *st,const char *raw,unsigned depth,char *label,size_t label_cap)
{
    const char *s=dosbox_batch_skip(raw);
    while (*s=='@') s=dosbox_batch_skip(s+1);
    if (!*s || *s==':' || dosbox_batch_word(s,"REM") || dosbox_batch_word(s,"ECHO")) return 0;
    dosbox_env_expand(&st->env,s,st->expanded,sizeof(st->expanded));
    char *x=st->expanded;
    if (dosbox_batch_word(x,"IF")) {
        const char *c=dosbox_batch_skip(x+2); int negate=0;
        if (dosbox_batch_word(c,"NOT")) { negate=1; c=dosbox_batch_skip(c+3); }
        if (!dosbox_batch_word(c,"EXIST")) return 0;   /* ERRORLEVEL, ==: decided only by a run */
        c=dosbox_batch_skip(c+5);
        size_t n=strcspn(c," \t"); if (!n || n>=CIUKI_DOSVM_PRIVATE_PATH_MAX) return 0;
        char target[CIUKI_DOSVM_PRIVATE_PATH_MAX]; memcpy(target,c,n); target[n]=0;
        if (dosbox_guest_exists(target)==negate) return 0;
        memmove(st->line,dosbox_batch_skip(c+n),strlen(dosbox_batch_skip(c+n))+1);
        /* The command after the condition, unexpanded twice: it already is. */
        x=st->line;
        if (dosbox_batch_word(x,"IF")) return 0;
    }
    if (dosbox_batch_word(x,"GOTO")) {
        const char *l=dosbox_batch_skip(x+4); if (*l==':') l++;
        snprintf(label,label_cap,"%.*s",(int)strcspn(l," \t"),l); return 1;
    }
    if (dosbox_batch_word(x,"EXIT")) return 2;
    if (dosbox_batch_word(x,"CALL")) {
        const char *f=dosbox_batch_skip(x+4); size_t n=strcspn(f," \t");
        char target[CIUKI_DOSVM_PRIVATE_PATH_MAX];
        if (n && n<sizeof(target) && depth+1<DOSBOX_BATCH_DEPTH) {
            memcpy(target,f,n); target[n]=0;
            for (char *t=target;*t;t++) *t=(char)toupper((unsigned char)*t);
            if (target[0]=='C' && target[1]==':' && target[2]=='\\') (void)dosbox_batch_run(st,target,depth+1);
        }
        return 0;
    }
    if (dosbox_batch_word(x,"PATH")) {
        const char *v=x+4; if (*v=='=') v++; v=dosbox_batch_skip(v);
        if (!*v) return 0;                              /* PATH alone displays it */
        char value[DOSBOX_ENV_VALUE]; snprintf(value,sizeof(value),"%s",*v==';' && !v[1] ? "" : v);
        size_t n=strlen(value); while (n && (value[n-1]==' ' || value[n-1]=='\t')) value[--n]=0;
        (void)dosbox_env_set(&st->env,"PATH",value); return 0;
    }
    if (dosbox_batch_word(x,"SET")) {
        char *v=(char *)dosbox_batch_skip(x+3), *eq=strchr(v,'=');
        if (!eq || eq==v) return 0;
        *eq=0; char name[16]; size_t n=strlen(v); while (n && v[n-1]==' ') v[--n]=0;
        if (!n || n>=sizeof(name)) return 0;
        memcpy(name,v,n+1); (void)dosbox_env_set(&st->env,name,eq+1); return 0;
    }
    return 0;
}
/* Runs one batch of the private C: (bounded; never executes programs). */
static inline int dosbox_batch_run(struct dosbox_batch_state *st,const char *file,unsigned depth)
{
    char *text=malloc(CIUKI_DOSVM_PRIVATE_FILE_MAX+1); if (!text) { errno=ENOMEM; return -1; }
    size_t n=0;
    if (dosbox_private_read(file,text,CIUKI_DOSVM_PRIVATE_FILE_MAX,&n)) { int e=errno; free(text); errno=e; return -1; }
    text[n]=0;
    for (size_t i=0;i<n;i++) if (!text[i] || text[i]==0x1a) { text[i]=0; n=i; break; }   /* Ctrl+Z ends a DOS text file */
    size_t at=0;
    while (at<n && st->steps<DOSBOX_BATCH_STEPS) {
        size_t len=strcspn(text+at,"\r\n");
        st->steps++;
        char raw[DOSBOX_ENV_VALUE]; snprintf(raw,sizeof(raw),"%.*s",(int)(len<sizeof(raw)-1 ? len : sizeof(raw)-1),text+at);
        at+=len; while (at<n && (text[at]=='\r' || text[at]=='\n')) at++;
        char label[16];
        int r=dosbox_batch_line(st,raw,depth,label,sizeof(label));
        if (r==2) break;
        if (r==1) {
            /* FreeCOM searches the whole file for ":label" (case-insensitive). */
            size_t p=0; int found=0;
            while (p<n) {
                size_t l=strcspn(text+p,"\r\n");
                const char *s=dosbox_batch_skip(text+p);
                if (*s==':' && !strncasecmp(s+1,label,strlen(label)) &&
                    (s+1+strlen(label)>=text+p+l || s[1+strlen(label)]==' ' || s[1+strlen(label)]=='\t')) { found=1; at=p+l; break; }
                p+=l; while (p<n && (text[p]=='\r' || text[p]=='\n')) p++;
            }
            if (!found) break;   /* "Label not found" ends the batch */
            while (at<n && (text[at]=='\r' || text[at]=='\n')) at++;
        }
    }
    free(text); return 0;
}
/* The PATH the session's startup batch leaves: out (cap bytes). 1 derived,
 * 0 no private C: startup batch (out "."), -1 errno. */
static inline int dosbox_session_path(char *out,size_t cap)
{
    struct dosbox_batch_state *st=calloc(1,sizeof(*st)); if (!st) { errno=ENOMEM; return -1; }
    (void)dosbox_env_set(&st->env,"PATH",".");
    int e=dosbox_batch_run(st,DOSBOX_SESSION_AUTOEXEC,0), error=errno, result=1;
    if (e && error!=ENOENT) { free(st); errno=error; return -1; }
    if (e) result=0;
    const char *path=dosbox_env_get(&st->env,"PATH");
    snprintf(out,cap,"%s",path ? path : "");
    free(st); return result;
}
#endif
