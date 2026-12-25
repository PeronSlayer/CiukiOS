/* SPDX-License-Identifier: MIT */
#include "terminal.h"
#include "../desktop/test_program.h"
#include "l10n.h"
#include "../tasks/model.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#pragma weak term_recovery /* recovery.c; host tests link the commands alone */
#pragma weak term_diskcmd /* fx-sshdisk: diskcmds.c (fixtures may link the commands alone) */
#pragma weak term_group
static unsigned lower(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int equal(const char *a, const char *b) { return fm_same_path(a,b); }
/* The C library's error text, translated through the catalog: the table lists
 * the newlib and glibc wordings so that each one has a catalogued Italian text. */
const char *term_strerror(int e)
{
    static const char *const known[]={
        N_("No such file or directory"), N_("File exists"), N_("Permission denied"), N_("Not owner"),
        N_("Operation not permitted"), N_("Not a directory"), N_("Is a directory"), N_("Invalid argument"),
        N_("No space left on device"), N_("Device or resource busy"), N_("Not enough space"),
        N_("Cannot allocate memory"), N_("I/O error"), N_("Directory not empty"), N_("Read-only file system"),
        N_("Arg list too long"), N_("Argument list too long"), N_("File name too long"),
        N_("Function not implemented"), N_("No such device"), N_("Cross-device link"),
        N_("Interrupted system call"), N_("Bad file number"), N_("Bad file descriptor"),
        N_("Not supported"), N_("Operation not supported"), N_("Connection timed out"),
        N_("Connection refused"), N_("Connection reset by peer"), N_("Host is unreachable"),
        N_("No route to host"), N_("Network is unreachable"), N_("Too many open files")};
    (void)known;
    return _(strerror(e<0 ? -e : e));
}
static int wildcard(const char *p, const char *s);
int term_wildcard(const char *p, const char *s) { return wildcard(p,s); }
static int wildcard(const char *p, const char *s)
{
    const char *star = NULL, *retry = NULL;
    if (equal(p,"*.*")) p = "*";
    while (*s) {
        if (*p == '?' || lower((unsigned char)*p) == lower((unsigned char)*s)) { p++; s++; }
        else if (*p == '*') { star = p++; retry = s; }
        else if (star) { p = star + 1; s = ++retry; }
        else return 0;
    }
    while (*p == '*') p++;
    return !*p;
}
int term_parse(char *s, char **argv)
{
    int n = 0; char *read = s, *write = s;
    while (*read) {
        while (*read == ' ' || *read == '\t') read++;
        if (!*read) break;
        if (n == TERM_ARGS) return -E2BIG;
        argv[n++] = write; int quote = 0;
        while (*read && (quote || (*read != ' ' && *read != '\t'))) {
            if (*read == '"') { quote = !quote; read++; }
            else *write++ = *read++;
        }
        if (quote) return -EINVAL;
        while (*read == ' ' || *read == '\t') read++;
        *write++ = 0;
    }
    return n;
}
/* fx-sshfix L6: START opens what a double-click opens (cmd.exe's start
 * uses ShellExecute, learn.microsoft.com/windows-server/administration/
 * windows-commands/start): a path or URL goes to the desktop's shell open
 * ("shell-open": shortcuts, Win32 and DOS programs, PIF files, documents by
 * association); a Start menu program name keeps its optional file. Over SSH
 * both reach the console desktop through the console bridge, in the window
 * through the desktop's LAUNCH. A name without a folder, a drive or a dot
 * opens a file of that name in the current folder when there is one. */
__attribute__((noinline)) static int start_command(struct terminal *t, int n, char **a)
{
    if(n<2 || n>3) return -EINVAL;
    const char *name=a[1]; char path[FM_PATH]; int open=0, r=0;
    if(!strncmp(name,"/Programs/",10) && !strpbrk(name+10,"/\\"))name+=10;
    if(!strncmp(name,"http://",7) || !strncmp(name,"https://",8)) { open=1; if(strlen(name)>=sizeof(path)) return -ENAMETOOLONG; strcpy(path,name); }
    else if(strpbrk(name,"/\\:.")) { open=1; if((r=term_path(t,name,path))) return r; if(!path[0]) return -EINVAL; }
    else { struct fm_meta meta;
        if(t->host.fs.stat_path && !term_path(t,name,path) && path[0] && !t->host.fs.stat_path(t->host.fs.ctx,path,&meta)) open=1; }
    if(open && n==3) { term_write(t,_("START opens a file as a double-click does: it takes no parameters. Use a shortcut that carries them.\n")); return -EINVAL; }
    if(!open) {
        if(!*name || strlen(name)>DESK_TITLE_MAX || strpbrk(name," \t")) return -EINVAL;
        if(n==3) { if((r=term_path(t,a[2],path))) return r; if(!path[0]) return -EINVAL; }
    }
    r=t->host.launch ? t->host.launch(t->host.ctx,open ? "shell-open" : name,open || n==3 ? path : NULL) : -ENOSYS;   /* l10n-ignore */
    if(!r)term_write(t,_("Launch requested.\n"));
    return r;
}
__attribute__((noinline)) int term_path(struct terminal *t, const char *in, char *out)
{
    char raw[FM_PATH], normalized[FM_PATH]; int r;
    if (equal(in,"Computer")) { out[0] = 0; return 0; } /* l10n-ignore */
    if (*in == '/' || (in[0] && in[1] == ':')) {
        if ((r = fm_posix_path(raw,in))) return r;
    } else {
        if (!t->cwd[0]) return -EINVAL;
        const char *base = t->cwd; char root[FM_PATH];
        if (*in == '\\') {
            if (!strncmp(base,"/mnt/",5) && base[5] && (base[6] == '/' || !base[6])) {
                memcpy(root,base,6); root[6] = 0; base = root;
            } else base = "/";
        }
        int n = snprintf(raw,sizeof(raw),"%s/%s",base,in);
        if (n < 0 || (size_t)n >= sizeof(raw)) return -ENAMETOOLONG;
        for (char *p = raw; *p; p++) if (*p == '\\') *p = '/';
    }
    if (!raw[0]) { out[0] = 0; return 0; }
    /* Preserve each mounted drive root when walking .. : /mnt/<letter> is drive A:, B: or D:-Z: (C: is /), and
     * Windows never removes a parent past the root of a DOS path, the drive (fx-f9update round 3: A: and B:
     * climbed to /mnt; "File path formats on Windows systems", Path normalization). */
    unsigned letter = !strncmp(raw,"/mnt/",5) ? lower((unsigned char)raw[5]) : 0;
    size_t root = letter >= 'a' && letter <= 'z' && letter != 'c' && (!raw[6] || raw[6]=='/') ? 6 : 1;
    memcpy(normalized,raw,root); normalized[root] = 0;
    size_t used = root; const char *p = raw + root;
    while (*p) {
        while (*p == '/') p++;
        const char *begin = p; while (*p && *p != '/') p++;
        size_t n = (size_t)(p - begin); if (!n || (n == 1 && *begin == '.')) continue;
        if (n == 2 && begin[0] == '.' && begin[1] == '.') {
            if (used > root) { while (used > root && normalized[used - 1] != '/') used--; if (used > root) used--; }
            normalized[used] = 0; continue;
        }
        if (used > 1 && normalized[used - 1] != '/') normalized[used++] = '/';
        if (used + n >= sizeof(normalized)) return -ENAMETOOLONG;
        memcpy(normalized + used,begin,n); used += n; normalized[used] = 0;
    }
    strcpy(out,normalized); return 0;
}
struct matches { char **paths; unsigned count, capacity; const char *parent, *pattern; };
static void release(struct matches *m) { for (unsigned i=0;i<m->count;i++) free(m->paths[i]); free(m->paths); }
static int collect(const char *name, const struct fm_meta *meta, void *ctx)
{
    (void)meta; struct matches *m = ctx;
    if (!strcmp(name,".") || !strcmp(name,"..") || !wildcard(m->pattern,name)) return 0;
    if (m->count >= FM_LISTING_MAX) return -E2BIG;   /* fx-bigfolders: a wildcard over a folder of any size */
    char path[FM_PATH]; int r = fm_join(path,m->parent,name); if (r) return r;
    char *s = malloc(strlen(path)+1); if (!s) return -ENOMEM; strcpy(s,path);
    if (m->count == m->capacity) {   /* doubling: one realloc per item copied the whole array each time */
        unsigned cap = m->capacity ? m->capacity*2 : 32;
        char **a = realloc(m->paths,(size_t)cap*sizeof(*a)); if (!a) { free(s); return -ENOMEM; }
        m->paths=a; m->capacity=cap;
    }
    m->paths[m->count++]=s; return 0;
}
static int expand(struct terminal *t, const char *arg, struct matches *m)
{
    char path[FM_PATH]; int r = term_path(t,arg,path); if (r) return r;
    if (!path[0]) return -EINVAL;
    if (!strpbrk(path,"*?")) {
        struct fm_meta meta; r=t->host.fs.stat_path(t->host.fs.ctx,path,&meta); if (r) return r;
        m->paths=malloc(sizeof(*m->paths)); if (!m->paths) return -ENOMEM;
        m->paths[0]=malloc(strlen(path)+1); if (!m->paths[0]) { free(m->paths); m->paths=NULL; return -ENOMEM; }
        strcpy(m->paths[0],path); m->count=1; return 0;
    }
    char parent[FM_PATH]; fm_parent(parent,path); if (strpbrk(parent,"*?")) return -EINVAL;
    m->parent=parent; m->pattern=fm_basename(path);
    r=t->host.fs.list(t->host.fs.ctx,parent,FM_LIST_SNIFF,collect,m);
    return r ? r : m->count ? 0 : -ENOENT;
}
/* fx-inuse round 2: REN with wildcards and case-only renames, as MS-DOS 7
 * and cmd.exe. Sources: Microsoft "ren" (Windows Commands reference):
 * "Filename1 can include wildcard characters (* and ?)", "Characters
 * represented by wildcard characters in filename2 will be identical to the
 * corresponding characters in filename1", "If filename2 matches an existing
 * file name, the following message appears: Duplicate file name or file not
 * found" (https://learn.microsoft.com/en-us/windows-server/administration/
 * windows-commands/ren); Ralf Brown's Interrupt List, INT 21h AH=56h (the
 * call COMMAND.COM's REN reaches through AX=5D00h): "(DOS 3.1+) wildcards
 * are allowed if invoked via AX=5D00h", "Wildcards in the destination are
 * replaced by the corresponding char of each source file being renamed"
 * (https://fd.lod.bz/rbil/interrup/dos_kernel/2156.html); AH=17h (FCB
 * rename): "the new filename ('?' wildcards OK, no drive) is stored in the
 * 11 bytes beginning at offset 11h", "FFh no matching files, file is
 * read-only, or new name already exists"
 * (https://fd.lod.bz/rbil/interrup/dos_kernel/2117.html). The DOS template works per field
 * of the 8.3 name (FCB name and extension): '?' keeps the source character
 * at the same position of the same field, '*' keeps the rest of that field,
 * any other character replaces it; a template without an extension gives a
 * name without one. Here the fields are the long name's base and extension
 * (split at the last dot), without the 8/3 limits. A wildcard source names
 * files only (FCB searches with the normal attribute; ReactOS cmd skips
 * directories when the target has wildcards). A new name that differs from
 * the old one only in case renames that entry (the volume finds the "new"
 * name as the old one itself), as REN a.txt A.TXT does on Windows. */
static void ren_field(const char *src,size_t src_len,const char *mask,size_t mask_len,char *out,size_t *used,size_t cap)
{
    for(size_t i=0;i<mask_len;i++) {
        if(mask[i]=='*') { for(size_t k=i;k<src_len && *used+1<cap;k++)out[(*used)++]=src[k]; return; }
        if(mask[i]=='?') { if(i<src_len && *used+1<cap)out[(*used)++]=src[i]; continue; }
        if(*used+1<cap)out[(*used)++]=mask[i];
    }
}
int term_ren_name(const char *source,const char *mask,char *out,size_t cap)
{
    if(!cap)return -EINVAL;
    const char *sd=strrchr(source,'.'),*md=strrchr(mask,'.');
    if(sd==source)sd=NULL;   /* ".profile": all base */
    size_t sb=sd ? (size_t)(sd-source) : strlen(source),mb=md ? (size_t)(md-mask) : strlen(mask),used=0;
    ren_field(source,sb,mask,mb,out,&used,cap);
    if(!used) { out[0]=0; return -EINVAL; }
    if(md && used+1<cap) {
        size_t dot=used; out[used++]='.';
        const char *se=sd ? sd+1 : "";
        ren_field(se,strlen(se),md+1,strlen(md+1),out,&used,cap);
        if(used==dot+1)used=dot;   /* no extension left: no dot */
    }
    out[used]=0;
    return used+1>=cap ? -ENAMETOOLONG : 0;
}
static __attribute__((noinline)) int ren_command(struct terminal *t,const struct matches *m,const char *pattern,const char *mask)
{
    int wild_source=strpbrk(pattern,"*?")!=NULL,wild_target=strpbrk(mask,"*?")!=NULL,several=wild_source || m->count!=1;
    char *path=malloc(FM_PATH),*name=malloc(FM_PATH); int r=path && name ? 0 : -ENOMEM,failed=0;
    unsigned files=0;
    for(unsigned i=0;!r && i<m->count;i++) {
        const char *source=m->paths[i]; struct fm_meta meta;
        if(fm_drive_root(source)) { r=-EINVAL; break; }
        if(wild_source && !t->host.fs.stat_path(t->host.fs.ctx,source,&meta) && meta.type==FM_DIR)continue;
        files++;
        const char *old=fm_basename(source);
        int e=wild_target ? term_ren_name(old,mask,name,FM_PATH) : snprintf(name,FM_PATH,"%s",mask)>=FM_PATH ? -ENAMETOOLONG : 0;
        if(!e && !strcmp(old,name))continue;   /* nothing changes */
        if(!e)e=fm_parent(path,source);
        if(!e)e=fm_join(path,path,name);
        if(!e && !path[0])e=-EINVAL;
        if(!e && equal(old,name))e=t->host.fs.rename(t->host.fs.ctx,source,path);   /* case only: the same entry */
        else if(!e) { int s=t->host.fs.stat_path(t->host.fs.ctx,path,&meta); e=!s ? -EEXIST : s!=-ENOENT ? s : t->host.fs.rename(t->host.fs.ctx,source,path); }
        if(e && !several)r=e;
        else if(e) {   /* cmd.exe goes on with the next file; ERRORLEVEL 1 at the end */
            if(e==-EEXIST || e==-ENOENT)term_write(t,_("Duplicate file name or file not found\n"));
            else term_printf(t,_("%s: %s (error %d)\n"),old,term_strerror(-e),-e);
            failed++;
        }
    }
    free(path); free(name);
    if(!r && wild_source && !files)r=-ENOENT;
    return r ? r : failed ? 1 : 0;
}
#include "dir.inc"   /* fx-sshchk item 7: DIR as cmd.exe */
static __attribute__((noinline)) int type_file(struct terminal *t,const char *path)
{
    struct fm_meta m; int r=t->host.fs.stat_path(t->host.fs.ctx,path,&m); if(r)return r;
    if(m.type!=FM_FILE)return -EISDIR;
    int fd=t->host.fs.open(t->host.fs.ctx,path,0); if(fd<0)return fd;
    char buf[2049];
    for (;;) {
        r=t->host.fs.read(t->host.fs.ctx,fd,buf,sizeof(buf)-1); if(r<=0)break;
        for(int i=0;i<r;i++)if(!buf[i])buf[i]='?'; buf[r]=0; term_write(t,buf);
        if(t->host.pump)t->host.pump(t->host.ctx);
        if(t->interrupted || t->capture_error) { r=t->interrupted ? -EINTR : t->capture_error; break; }
    }
    int c=t->host.fs.close(t->host.fs.ctx,fd); return r<0 ? r : c;
}
/* Delete only the private staging tree owned by this operation. */
static int cleanup_stage(struct terminal *t,const char *path)
{
    struct fm_job *j=calloc(1,sizeof(*j)); if(!j)return -ENOMEM;
    char *paths[]={(char *)path}; int r=fm_job_start(j,&t->host.fs,FM_DELETE,paths,1,NULL);
    while(!r && j->state==FM_RUNNING)fm_job_step(j);
    if(!r && j->state!=FM_DONE)r=j->error ? -j->error : -EIO;
    fm_job_destroy(j); free(j); return r;
}
/* fx-sshchk item 8: a folder tree is removed from the command line.
 * RD /S [/Q] (Windows 2000 and later cmd; Microsoft, "rd", Windows Commands
 * reference: "/s Deletes a directory tree (the specified directory and all
 * its subdirectories, including all files)", "/q ... Does not prompt for
 * confirmation when deleting a directory tree. The /q parameter works only
 * if /s is also specified") and DELTREE [/Y] path... (Windows 98
 * COMMAND\DELTREE.EXE, Resource Kit ch. 5: "deltree windows"; its own help:
 * "Deletes a directory and all the subdirectories and files in it", "/Y
 * Suppresses prompting to confirm you want to delete the subdirectory", a
 * path may name a file or carry wildcards). Both run Files' delete job
 * (fm_job FM_DELETE, the job Files' Delete runs, cleanup_stage above) with no
 * Recycle Bin, as the Windows command line deletes permanently; the kernel's
 * file policy decides what this user may remove. Each tree removed is
 * audited (SSH administrators). A drive root is refused. */
static int rd_tree_form(int n,char **a)
{ for(int i=1;i<n;i++)if(equal(a[i],"/S"))return 1; return 0; }
static int remove_tree_command(struct terminal *t,int n,char **a,int deltree)
{
    int quiet=0,count=0,r=0;
    for(int i=1;i<n;i++) {
        if(deltree ? equal(a[i],"/Y") : (equal(a[i],"/S") || equal(a[i],"/Q"))) { if(equal(a[i],"/Y") || equal(a[i],"/Q"))quiet=1; continue; }
        if(a[i][0]=='/' && a[i][1] && (!a[i][2] || a[i][2]==':')) { term_printf(t,_("Invalid switch - %s\n"),a[i]); return -EINVAL; }
        count++;
    }
    if(!count) { term_write(t,_("The syntax of the command is incorrect.\n")); return -EINVAL; }
    char *shown=malloc(FM_PATH); if(!shown)return -ENOMEM;
    for(int i=1;i<n && r!=-EINTR;i++) {
        if((deltree ? equal(a[i],"/Y") : (equal(a[i],"/S") || equal(a[i],"/Q"))))continue;
        struct matches m={0}; int e=deltree ? expand(t,a[i],&m) : 0;
        if(!deltree) {   /* RD takes no wildcards: the folder itself */
            char *path=malloc(FM_PATH); if(!path) { r=-ENOMEM; break; }
            e=term_path(t,a[i],path); struct fm_meta meta;
            if(!e && !path[0])e=-EPERM;
            if(!e)e=t->host.fs.stat_path(t->host.fs.ctx,path,&meta);
            if(!e && meta.type!=FM_DIR)e=-ENOTDIR;
            if(!e) { m.paths=malloc(sizeof(*m.paths)); if(m.paths) { m.paths[0]=path; m.count=1; path=NULL; } else e=-ENOMEM; }
            free(path);
        }
        if(e) {   /* cmd's messages, ERRORLEVEL 2 (not found) or 1; any other error through the engine's line */
            if(e==-ENOENT) { term_write(t,deltree ? _("File not found\n") : _("The system cannot find the file specified.\n")); e=2; }
            else if(e==-ENOTDIR) { term_write(t,_("The directory name is invalid.\n")); e=1; }
            if(!r || r>0)r=e; release(&m); continue;
        }
        for(unsigned k=0;k<m.count;k++) {
            const char *path=m.paths[k]; struct fm_meta meta;
            if(fm_drive_root(path) || !strcmp(path,"/")) { r=-EPERM; continue; }
            if(t->cwd[0] && (fm_beneath(t->cwd,path) || fm_same_path(t->cwd,path))) { term_write(t,_("The process cannot access the file because it is being used by another process.\n")); if(!r)r=1; continue; }
            if((e=t->host.fs.stat_path(t->host.fs.ctx,path,&meta))) { r=e; continue; }
            if(fm_display_path(shown,path))snprintf(shown,FM_PATH,"%s",path);
            if(!quiet) {
                char *prompt=malloc(FM_PATH+96); if(!prompt) { r=-ENOMEM; break; }
                if(!deltree)snprintf(prompt,FM_PATH+96,_("%s, Are you sure (Y/N)? "),shown);
                else if(meta.type==FM_DIR)snprintf(prompt,FM_PATH+96,_("Delete directory \"%s\" and all its subdirectories? [yn] "),fm_basename(path));
                else snprintf(prompt,FM_PATH+96,_("Delete file \"%s\"? [yn] "),fm_basename(path));
                int key=term_ask(t,prompt,'n'); free(prompt);
                if(key<0) { r=key==-EINTR ? -EINTR : key; break; }
                term_write(t,"\n");
                if(key!='y' && key!='Y' && key!='s' && key!='S')continue;   /* s: Italian Si */
            }
            if(deltree)term_printf(t,_("Deleting %s...\n"),fm_basename(path));
            e=meta.type==FM_DIR ? cleanup_stage(t,path) : t->host.fs.unlink(t->host.fs.ctx,path);
            if(t->host.audit) {
                char *line=malloc(FM_PATH+64);
                if(line) { snprintf(line,FM_PATH+64,"%s %s result=%d",deltree ? "deltree" : "rd /s",shown,e); t->host.audit(t->host.ctx,line); free(line); }  /* l10n-ignore: audit grammar */
            }
            if(e) { term_printf(t,"%s: %s\n",shown,term_strerror(-e)); r=e==-EACCES || e==-EPERM ? e : 1; }   /* a refusal keeps its exit status (126) */
        }
        release(&m);
    }
    free(shown);
    return r;
}
static int transfer(struct terminal *t,int move,struct matches *m,const char *arg)
{
    char *destination=t->scratch[0]; int r=term_path(t,arg,destination); if(r || !*destination)return r ? r : -EINVAL;
    for(unsigned i=0;i<m->count;i++)if(fm_drive_root(m->paths[i]))return -EPERM;
    struct fm_meta meta; int exists=t->host.fs.stat_path(t->host.fs.ctx,destination,&meta);
    int dir=!exists && meta.type==FM_DIR;
    if(!dir && m->count!=1)return -ENOTDIR;
    if(exists && exists!=-ENOENT)return exists;
    if (!dir) {
        if(!exists)return -EEXIST;
        if (move) {
            r=t->host.fs.rename(t->host.fs.ctx,m->paths[0],destination);
            if(r!=-EXDEV)return r;
        }
        /* Transfer jobs target a folder. Copy with the original basename into
         * a sibling temporary directory, then rename to the requested name. */
        char *parent=t->scratch[1], *stage=t->scratch[2], *copied=t->scratch[3]; fm_parent(parent,destination);
        unsigned serial=0;
        do { if (++serial>1000)return -EEXIST; int length=snprintf(stage,FM_PATH,"%s%s.terminal-copy-%u",parent,strcmp(parent,"/") ? "/" : "",serial);
             if(length<0 || length>=FM_PATH)return -ENAMETOOLONG;
             exists=t->host.fs.stat_path(t->host.fs.ctx,stage,&meta); } while(!exists);
        if(exists!=-ENOENT)return exists;
        if((r=t->host.fs.mkdir(t->host.fs.ctx,stage)))return r;
        struct fm_job *j=calloc(1,sizeof(*j)); if(!j) { t->host.fs.rmdir(t->host.fs.ctx,stage); return -ENOMEM; }
        r=fm_job_start(j,&t->host.fs,FM_COPY,m->paths,1,stage);
        while(!r && j->state==FM_RUNNING) {
            fm_job_step(j); if(t->host.pump)t->host.pump(t->host.ctx); if(t->interrupted)fm_job_cancel(j);
        }
        if(!r && j->state!=FM_DONE)r=j->error ? -j->error : -EIO;
        fm_job_destroy(j); free(j);
        int joined=fm_join(copied,stage,fm_basename(m->paths[0])); if(!r)r=joined;
        if(!r) {
            int existing=t->host.fs.stat_path(t->host.fs.ctx,destination,&meta);
            r=!existing ? -EEXIST : existing!=-ENOENT ? existing : t->host.fs.rename(t->host.fs.ctx,copied,destination);
        }
        int cleanup=cleanup_stage(t,stage);
        if(cleanup) { int retry=cleanup_stage(t,stage); if(!retry || retry==-ENOENT)cleanup=0; }
        if(cleanup)term_printf(t,_("Staging cleanup: %s (error %d)\n"),term_strerror(-cleanup),-cleanup);
        if(!r && cleanup)r=cleanup;
        if(!r && move) {
            struct fm_job *remove=calloc(1,sizeof(*remove)); if(!remove)return -ENOMEM;
            r=fm_job_start(remove,&t->host.fs,FM_DELETE,m->paths,1,NULL);
            while(!r && remove->state==FM_RUNNING)fm_job_step(remove);
            if(!r && remove->state!=FM_DONE)r=remove->error ? -remove->error : -EIO;
            fm_job_destroy(remove); free(remove);
        }
        return r;
    }
    struct fm_job *j=calloc(1,sizeof(*j)); if(!j)return -ENOMEM;
    r=fm_job_start(j,&t->host.fs,move ? FM_MOVE : FM_COPY,m->paths,m->count,destination);
    while(!r && j->state==FM_RUNNING) {
        fm_job_step(j); if(t->host.pump)t->host.pump(t->host.ctx); if(t->interrupted)fm_job_cancel(j);
    }
    if(!r && j->state!=FM_DONE)r=j->state==FM_REPLACE ? -EEXIST : j->error ? -j->error : t->interrupted ? -EINTR : -EIO;
    if(j->state==FM_REPLACE) { fm_job_cancel(j); while(j->state==FM_RUNNING || j->state==FM_REPLACE)fm_job_step(j); }
    fm_job_destroy(j); free(j); return r;
}
/* fx-sshcmd round 2: one file copied or moved to a path (a folder or a new
 * name) through COPY's own path (Files' copy job), for XCOPY. */
int term_transfer_file(struct terminal *t,int move,const char *source,const char *destination)
{
    char *path=strdup(source); if(!path)return -ENOMEM;
    char *paths[]={path}; struct matches m={.paths=paths,.count=1};
    int r=transfer(t,move,&m,destination); free(path); return r;
}
static int number(const char *s,unsigned long max,unsigned long *v)
{ char *end; if(!*s || *s=='-')return -EINVAL; errno=0; *v=strtoul(s,&end,10); return *end || errno || *v>max ? -EINVAL : 0; }
static int system_cmd(struct terminal *t,int n,char **a)
{
    const char *c=a[0]; int r;
    if(equal(c,"PING") || equal(c,"TRACERT") || equal(c,"IPCONFIG") || equal(c,"NETSTAT") || equal(c,"NBTSTAT") || equal(c,"FTP") || equal(c,"TELNET") || equal(c,"POP3") || equal(c,"SMTP") || equal(c,"NEWS"))
        return t->host.network_command ? t->host.network_command(t,n,a) : -ENOSYS;
    if(equal(c,"NET")) {
        if(n!=1)return t->host.network_command?t->host.network_command(t,n,a):-ENOSYS;
        struct ciuki_net_state s={.version=1,.size=sizeof(s)};
        r=t->host.net ? t->host.net(t->host.ctx,&s) : -ENODEV; if(r)return r;
        if(s.version!=1 || s.size!=sizeof(s))return -EIO;
        term_printf(t,_("Driver: %.16s  present: %u\nMAC: %02x:%02x:%02x:%02x:%02x:%02x\nCarrier: %s  state: %s (%.24s)\n"),
            s.driver,s.present,s.mac[0],s.mac[1],s.mac[2],s.mac[3],s.mac[4],s.mac[5],
            s.link==CIUKI_NET_LINK_UP ? C_("net link","up") : s.link==CIUKI_NET_LINK_DOWN ? C_("net link","down") : C_("net link","unknown"),
            s.state==CIUKI_NET_RUNNING ? C_("net state","running") : s.state==CIUKI_NET_QUARANTINED ? C_("net state","quarantined") : C_("net state","stopped"),s.reason); return 0;
    }
    if(equal(c,"AUDIO")) {
        struct ciuki_mixer_master m={.version=1,.size=sizeof(m)};
        r=t->host.mixer ? t->host.mixer(t->host.ctx,&m) : -ENODEV; if(r)return r;
        if(m.version!=1 || m.size!=sizeof(m) || m.left>100 || m.right>100 || m.mute>1)return -EIO;
        if(n==1) { term_printf(t,_("Volume: L %u R %u  mute: %s\n"),m.left,m.right,m.mute ? C_("mute state","on") : C_("mute state","off")); return 0; }
        if(n==3 && equal(a[1],"volume")) { unsigned long v; if((r=number(a[2],100,&v)))return r; m.left=m.right=(uint32_t)v; }
        else if(n==2 && (equal(a[1],"mute") || equal(a[1],"unmute")))m.mute=equal(a[1],"mute");
        else return -EINVAL;
        r=t->host.volume ? t->host.volume(t->host.ctx,m.left,m.right,m.mute) : -ENODEV;
        if(!r)term_write(t,_("Volume change requested.\n")); return r;
    }
    if(equal(c,"TASKS") || equal(c,"MEM")) {
        if(equal(c,"TASKS") && n==3 && equal(a[1],"KILL")) {
            unsigned long pid; if((r=number(a[2],INT_MAX,&pid)) || !pid)return -EINVAL;
            r=t->host.kill ? t->host.kill(t->host.ctx,(uint32_t)pid) : -ENOSYS;
            if(!r)term_write(t,_("End Task requested.\n")); return r;
        }
        if(n!=1)return -EINVAL;
        void *buffer=malloc(TM_LIST_BYTES); struct tm_model *m=calloc(1,sizeof(*m));
        if(!buffer || !m) { free(buffer); free(m); return -ENOMEM; }
        tm_init(m); r=t->host.processes ? t->host.processes(t->host.ctx,buffer,TM_LIST_BYTES) : -ENOSYS;
        if(r>=0)r=tm_update(m,buffer,TM_LIST_BYTES,r);
        if(!r && equal(c,"MEM"))term_printf(t,_("Usable: %llu KB  Free: %llu KB\nKernel heap: %llu KB (%u bytes)\n"),
            (unsigned long long)m->system.usable_pages*4,(unsigned long long)m->system.free_pages*4,
            (unsigned long long)m->system.kheap_pages*4,m->system.kheap_bytes);
        else if(!r) { term_write(t,_("PID     PPID    Pages   Process\n")); for(unsigned i=0;i<m->count;i++)term_printf(t,"%-7u %-7u %-7u %s\n",m->processes[i].pid,m->processes[i].ppid,m->processes[i].pages,m->processes[i].name); }
        free(buffer); free(m); return r;
    }
    if(equal(c,"DISPLAY")) {
        if(n!=1)return -EINVAL;
        struct ciuki_display_info d={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(d)};
        r=t->host.display ? t->host.display(t->host.ctx,&d) : -ENOSYS; if(r)return r;
        if(d.version!=CIUKI_DISPLAY_VERSION || d.size!=sizeof(d) || d.mode_count>CIUKI_DISPLAY_MAX_MODES)return -EIO;
        term_printf(t,_("Current: %ux%u %u bpp\nAvailable modes:\n"),d.width,d.height,d.bpp);
        for(unsigned i=0;i<d.mode_count;i++)term_printf(t,"%04x  %ux%u %u bpp%s\n",d.modes[i].id,d.modes[i].width,d.modes[i].height,d.modes[i].bpp,d.modes[i].current ? " *" : ""); return 0;
    }
    if(equal(c,"DATE") || equal(c,"TIME")) {
        if(n!=1)return -EINVAL; time_t now=t->host.now ? t->host.now(t->host.ctx) : time(NULL);
        struct tm *tm=localtime(&now); char s[64]; if(!tm || !strftime(s,sizeof(s),equal(c,"DATE") ? "%Y-%m-%d\n" : "%H:%M:%S\n",tm))return -EIO;
        term_write(t,s); return 0;
    }
    if(equal(c,"SHUTDOWN") || equal(c,"REBOOT")) {
        if(n!=1)return -EINVAL;
        if(t->capture)return -EPERM; /* confirmations must be visible */
        t->pending_power=equal(c,"REBOOT") ? CIUKI_POWER_REBOOT : CIUKI_POWER_OFF;
        static const char *const buttons[]={NC_("dialog:terminal-power","&Yes"),NC_("dialog:terminal-power","&No")};
        du_message(t->ui,50,_("Terminal"),equal(c,"REBOOT") ? _("Close programs and reboot CiukiOS?") : _("Close programs and shut down CiukiOS?"),DU_DLG_ICON_QUESTION,(const char *const[]){C_("dialog:terminal-power",buttons[0]),C_("dialog:terminal-power",buttons[1])},2,1,1); return 0;
    }
    return -TERM_NOT_RECOGNIZED;
}
static const char help[]=
N_("DIR/ls [path]          CD/cd [path|Computer]\n"
"COPY/cp src dst        MOVE/mv src dst     REN src dst\n"
"DEL/rm files           MD/mkdir dir       RD/rmdir dir\n"
"TYPE/cat files         CLS/clear          ECHO text\n"
"VER  HELP  EXIT        START program [file]\n"
"PING host             TRACERT host\n"
"IPCONFIG [/all|/release|/renew]  NETSTAT [-s]  NBTSTAT -R\n"
"FTP host [port]       TELNET host [port]\n"
"POP3 host [port]      SMTP host [port]      NEWS host [port]\n"
"NET                   AUDIO [volume 0..100|mute|unmute]\n"
"TASKS [KILL pid]       DISPLAY            MEM\n"
"DATE  TIME            SHUTDOWN            REBOOT\n"
"LUA [script.lua args]  script.lua [args]   RUN native-program [args]\n"
"SCANREG [/BACKUP] [/COMMENT=text] [/RESTORE [n]] [/FIX]   SFC [/UPDATE f | /RESTORE f src]\n"
"SCANDISK [d:] [/A] [/CHECKONLY] [/AUTOFIX] [/SURFACE] [/NOSAVE]   WIN (after Command prompt only)\n"
"SET [name=value]       ATTRIB [+R -R +H -H +S -S +A -A] [files]\n"
"COMPACT [/C | /U] [/S[:dir]] [/A] [/I] [/F] [/Q] [files]\n"
"LABEL [d:] [text]      VOL [d:]            CHKDSK [d:] [/F] [/R]\n"
"DISKPART [/S script]   DEFRAG d: [-a] [-f] [-v]   FSUTIL VOLUME DISKFREE d:\n"
"IMGMOUNT path.iso | /LIST | /EJECT drive:\n"
"FIND [/I /V /C /N] \"text\" [files]   SORT [/R]   MORE\n"
"IPCONFIG [/ALL]        FORMAT drive: [/Q] [/FS:fs] [/V:label] YES\n"
"cmd | cmd   cmd > file   cmd >> file   cmd < file   name.bat [args]\n"
"Batch: ECHO ON/OFF REM :label GOTO IF [NOT] EXIST/ERRORLEVEL/a==b FOR CALL SHIFT PAUSE EXIT [/B]\n"
"REG QUERY|ADD|DELETE|IMPORT|EXPORT root\\key [name [literal]]. Quote paths with spaces; * and ? match names.\n"
"Tab: complete path; Up/Down: history; PgUp/PgDn: scroll.\n"
"Ctrl+C: copy selection or interrupt; Ctrl+V: paste.\n"
"Disk tools: BACKUP, RESTORE, FDISK (type the command for help); CHKDSK /?, DEFRAG /?, DISKPART /?.\n"
"Interactive Lua: .exit returns to the command prompt.\n");
/* fx-bc-ax8: COMMAND.COM runs NAME, NAME.EXE or NAME.COM from the current
 * folder (or the path typed) with the command line's own redirection; the
 * image decides the personality (term_run_command). Other names keep the
 * built-in error.
 * fx-sshcmd: then each folder of %PATH% in order, as cmd.exe searches the
 * path for a name typed without a folder; a native program there has no
 * extension (C:\WINDOWS\COMMAND\ciuki-update, C:\Programs\calc), so the
 * bare name is tried first in a PATH folder. Without a PATH variable the
 * terminal searches t->search_path (the console and, since 2026-12-18, the
 * window, as cmd.exe in its own window). A name typed with a folder and no
 * extension runs as typed when it is a file (a native program by its path). */
static int run_found(struct terminal *t,int n,char **a,const char *path)
{
    char *argv[TERM_ARGS];for(int k=0;k<n && k<TERM_ARGS;k++)argv[k]=a[k];
    argv[0]=(char *)path;return t->host.run(t,n,argv);
}
static int program(struct terminal *t,int n,char **a,int unknown)
{
    const char *dot=strrchr(fm_basename(a[0]),'.');
    if(dot && !equal(dot,".EXE") && !equal(dot,".COM"))return unknown;
    static const char *const suffix[]={"",".EXE",".COM"};
    char name[FM_PATH],path[FM_PATH];struct fm_meta meta;
    for(unsigned i=(dot || strpbrk(a[0],"/\\:")) ? 0 : 1;i<3;i++) {
        if(snprintf(name,sizeof(name),"%s%s",a[0],suffix[i])>=(int)sizeof(name))return -ENAMETOOLONG;
        if(term_path(t,name,path) || !path[0] || t->host.fs.stat_path(t->host.fs.ctx,path,&meta) || meta.type!=FM_FILE)continue;
        return run_found(t,n,a,path);
    }
    const char *helper=desk_test_program_path(a[0]);
    if (helper && !t->host.fs.stat_path(t->host.fs.ctx,helper,&meta) && meta.type==FM_FILE)
        return run_found(t,n,a,helper);
    const char *list=term_getenv(t,"PATH");
    if(!list)list=t->search_path;
    if(!list || strpbrk(a[0],"/\\:"))return unknown;
    while(*list) {
        const char *end=strchr(list,';'); size_t length=end ? (size_t)(end-list) : strlen(list);
        if(length && length<FM_PATH/2) {
            char folder[FM_PATH]; memcpy(folder,list,length); folder[length]=0;
            for(unsigned i=0;i<3;i++) {
                if(snprintf(name,sizeof(name),"%s\\%s%s",folder,a[0],suffix[i])>=(int)sizeof(name))break;
                if(term_path(t,name,path) || !path[0] || t->host.fs.stat_path(t->host.fs.ctx,path,&meta) || meta.type!=FM_FILE)continue;
                return run_found(t,n,a,path);
            }
        }
        list+=length; if(*list==';')list++;
    }
    return unknown;
}
int term_command(struct terminal *t,const char *line)
{
    if(strlen(line)>=DU_TEXT_MAX) { term_write(t,_("Command too long.\n")); return -E2BIG; }
    char text[DU_TEXT_MAX]; strcpy(text,line); char *a[TERM_ARGS]; int n=term_parse(text,a),r=0,status=0,usage=0;
    for(int i=1;i<n;i++)if(!strcmp(a[i],"/?"))usage=1;
    if(n<0)r=n;
    else if(!n)return 0;
    /* fx-sshcmd: a remote-session command (ciuki-status, ciuki-update, ...)
     * runs through the SSH session's own shell, output and exit code unchanged. */
    else if(t->host.remote && t->host.remote(t,line,&status))r=status;
    else if(usage && term_usage(t,a[0]))r=0;   /* COMMAND /? prints the command's help, as cmd.exe */
    else if(equal(a[0],"HELP")) { if(n!=1)r=-EINVAL; else term_write(t,_(help)); }
    else if(equal(a[0],"ECHO")) { for(int i=1;i<n;i++) { if(i>1)term_write(t," "); term_write(t,a[i]); } term_write(t,"\n"); }
    else if(equal(a[0],"VER")) { if(n!=1)r=-EINVAL; else term_write(t,_("CiukiOS native Terminal\nClassic computing, one woof at a time.\n")); }
    else if(equal(a[0],"EXIT")) {   /* EXIT [code]: the code is the session's exit status (cmd.exe) */
        unsigned long code=0;
        if(n>2 || (n==2 && number(a[1],INT_MAX,&code)))r=-EINVAL; else if(t->capture)r=-EPERM;
        else { t->quit=1; if(n==2) { t->errorlevel=(int)code; r=(int)code; } if(t->host.quit)t->host.quit(t->host.ctx); }
    }
    else if(equal(a[0],"CLS") || equal(a[0],"clear")) {
        if(n!=1)r=-EINVAL; else if(!t->capture) { for(unsigned i=0;i<t->count;i++)free(t->lines[(t->first+i)%TERM_SCROLLBACK]); t->first=t->count=t->used=t->top=0; t->output_utf8_used=t->output_utf8_need=0; t->pending[0]=0; t->selection_a=t->selection_b=0; }
    }
    else if(term_diskcmd && term_diskcmd(t,n,a,&r)) { } /* fx-sshdisk: DISKPART, CHKDSK, DEFRAG, FSUTIL */
    else if(term_recovery && term_recovery(t,n,a,&r)) { } /* G14: SCANREG, SCANDISK, SFC, WIN */
    else if(equal(a[0],"RUN"))r=t->host.run ? t->host.run(t,n-1,a+1) : -ENOSYS;
    else if(equal(a[0],"BACKUP") || equal(a[0],"RESTORE") || equal(a[0],"FDISK"))r=t->host.disktool ? t->host.disktool(t->host.ctx,n,a) : -ENOSYS;
    else if(equal(a[0],"REG"))r=t->host.registry ? t->host.registry(t,n,a) : -ENOSYS;
    else if(equal(a[0],"FORMAT"))r=term_format_command(t,n,a);
    else if(equal(a[0],"DIR") || equal(a[0],"ls"))r=directory_command(t,n,a);
    else if(equal(a[0],"CD") || (n==1 && strlen(a[0])==2 && a[0][1]==':')) {
        if(equal(a[0],"CD") && n==1) { char display[FM_PATH]; if(fm_display_path(display,t->cwd))snprintf(display,sizeof(display),"%s",t->cwd); term_printf(t,"%s\n",display); }
        else if(n>2)r=-EINVAL;
        else { char path[FM_PATH]; r=term_path(t,n==2 ? a[1] : a[0],path); struct fm_meta meta;
            if(!r && path[0]) { r=t->host.fs.stat_path(t->host.fs.ctx,path,&meta); if(!r && meta.type!=FM_DIR)r=-ENOTDIR; }
            if(!r && path[0] && t->host.cwd)r=t->host.cwd(t->host.ctx,path);
            if(!r)strcpy(t->cwd,path);
        }
    }
    else if((equal(a[0],"RD") || equal(a[0],"rmdir")) && rd_tree_form(n,a))r=remove_tree_command(t,n,a,0);   /* fx-sshchk item 8: RD /S [/Q] */
    else if(equal(a[0],"DELTREE"))r=remove_tree_command(t,n,a,1);
    else if(equal(a[0],"MD") || equal(a[0],"mkdir") || equal(a[0],"RD") || equal(a[0],"rmdir")) {
        if(n!=2)r=-EINVAL; else { char path[FM_PATH]; r=term_path(t,a[1],path); if(!r && (!path[0] || fm_drive_root(path)))r=-EPERM;
            if(!r)r=(equal(a[0],"MD") || equal(a[0],"mkdir")) ? t->host.fs.mkdir(t->host.fs.ctx,path) : t->host.fs.rmdir(t->host.fs.ctx,path);
            /* fx-sshcmd 7.3: cmd.exe's text and ERRORLEVEL 1 for a folder that exists (scripts treat it as done). */
            if(r==-EEXIST && (equal(a[0],"MD") || equal(a[0],"mkdir"))) { term_printf(t,_("A subdirectory or file %s already exists.\n"),a[1]); r=1; } }
    }
    else if(equal(a[0],"TYPE") || equal(a[0],"cat") || equal(a[0],"DEL") || equal(a[0],"rm")) {
        if(n<2 && n==1 && t->in_data && (equal(a[0],"TYPE") || equal(a[0],"cat")))term_write(t,t->in_data);   /* standard input: TYPE < file, cmd | TYPE */
        else if(n<2)r=-EINVAL;
        for(int k=1;!r && k<n;k++) { struct matches m={0}; r=expand(t,a[k],&m);
            for(unsigned i=0;!r && i<m.count;i++)r=(equal(a[0],"TYPE") || equal(a[0],"cat")) ? type_file(t,m.paths[i]) : t->host.fs.unlink(t->host.fs.ctx,m.paths[i]); release(&m); }
    }
    else if(equal(a[0],"COPY") || equal(a[0],"cp") || equal(a[0],"MOVE") || equal(a[0],"mv") || equal(a[0],"REN")) {
        if(n!=3)r=-EINVAL; else { struct matches m={0}; r=expand(t,a[1],&m);
            /* fx-inuse addendum 1: REN's second argument is only a new name in
             * the first one's folder; a drive or path there is refused with
             * cmd.exe's text and ERRORLEVEL 1 (Microsoft, "ren": "you can't
             * specify a new drive or path for your destination file"). It was
             * resolved against the current directory and moved the item there. */
            if(!r && equal(a[0],"REN") && strpbrk(a[2],"\\/:")) { term_write(t,_("The syntax of the command is incorrect.\n")); r=1; }
            else if(!r && equal(a[0],"REN"))r=ren_command(t,&m,a[1],a[2]);
            else if(!r)r=transfer(t,equal(a[0],"MOVE") || equal(a[0],"mv"),&m,a[2]); release(&m); }
    }
    else if(equal(a[0],"START"))r=start_command(t,n,a);   /* fx-sshfix L6 */
    else if(equal(a[0],"LUA") || (strlen(a[0])>4 && equal(a[0]+strlen(a[0])-4,".lua"))) {
        if(t->busy==2)r=-EBUSY;
        else if(equal(a[0],"LUA") && n==1) { t->lua_mode=1; term_write(t,_("Lua 5.4.8. Type .exit to return.\n")); }
        else r=term_lua(t,equal(a[0],"LUA") ? a[1] : a[0],n-(equal(a[0],"LUA") ? 2 : 1),a+(equal(a[0],"LUA") ? 2 : 1));
    }
    else if(term_extra(t,n,a,&r)) {}
    else if(term_admin(t,n,a,&r)) {}   /* fx-sshcmd: TASKLIST, TASKKILL, SYSTEMINFO, TZUTIL, ... */
    else if((r=system_cmd(t,n,a))==-TERM_NOT_RECOGNIZED)r=t->host.run ? program(t,n,a,r) : r;
    if(r==-TERM_NOT_RECOGNIZED) {
        if(t->console) { term_printf(t,_("'%s' is not recognized as an internal or external command,\noperable program or batch file.\n"),a[0]); r=TERM_NOT_RECOGNIZED; }
        else r=-ENOSYS;   /* the window's established text */
    }
    if(r<0)term_printf(t,_("%s: %s (error %d)\n"),n>0 ? a[0] : _("Syntax"),term_strerror(-r),-r);
    if(t->ui)du_invalidate(t->ui,(struct du_rect){4,4,t->ui->canvas.width-8,t->ui->canvas.height-8}); return r;
}
int term_glob(struct terminal *t,const char *pattern,char ***names,unsigned *count)
{
    struct matches m={0}; int r=expand(t,pattern,&m);
    *names=NULL; *count=0;
    if(r) { release(&m); return r; }
    const char *slash=strpbrk(pattern,"/\\"); char **out=calloc(m.count?m.count:1,sizeof(*out));
    if(!out) { release(&m); return -ENOMEM; }
    for(unsigned i=0;i<m.count;i++) {
        const char *base=fm_basename(m.paths[i]); size_t prefix=0;
        if(slash) { const char *last=pattern+strlen(pattern); while(last>pattern && last[-1]!='/' && last[-1]!='\\')last--; prefix=(size_t)(last-pattern); }
        out[i]=malloc(prefix+strlen(base)+1);
        if(!out[i]) { term_glob_free(out,i); release(&m); return -ENOMEM; }
        memcpy(out[i],pattern,prefix); strcpy(out[i]+prefix,base);
    }
    *names=out; *count=m.count; release(&m); return 0;
}
void term_glob_free(char **names,unsigned count)
{ for(unsigned i=0;i<count;i++)free(names[i]); free(names); }
char *term_capture(struct terminal *t,const char *line,int *error)
{
    if(t->capture) { *error=-EBUSY; return NULL; }
    t->capture=malloc(TERM_CAPTURE+1); if(!t->capture) { *error=-ENOMEM; return NULL; }
    t->captured=0; t->capture_error=0; t->capture[0]=0;
    *error=term_execute(t,line); if(t->capture_error)*error=t->capture_error;
    char *out=t->capture; t->capture=NULL; return out;
}
