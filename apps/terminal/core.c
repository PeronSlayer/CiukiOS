/* SPDX-License-Identifier: MIT
 * fx-sshcmd: the window-independent half of the command interpreter. The
 * Terminal window (app.c, libdeskui) and the console front-end (console.c,
 * /WINDOWS/COMMAND/cmd, the SSH session's command prompt) share it: output
 * routing (capture, console stream, or the window's grid), the command
 * history file, PAUSE, the foreground child state and path completion.
 * Nothing here draws or reads a widget; a window refreshes through t->refresh. */
#include "terminal.h"
#include "l10n.h"
#include "../desktop/profile.h" /* sec-user-04: My Documents is per user */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char *duplicate(const char *s) { char *p=malloc(strlen(s)+1); if(p)strcpy(p,s); return p; }
static void refresh(struct terminal *t) { if(t->ui && t->refresh)t->refresh(t); }
int term_valid_utf8(const char *s)
{
    while(*s) { size_t n;if(desk_utf8_decode(s,&n)==0xfffd)return 0;s+=n; }
    return 1;
}
/* Where a command's text goes: a capture buffer (pipes, redirection, FOR /F),
 * else the console stream of the console front-end, else the window's grid. */
void term_write(struct terminal *t,const char *s)
{
    if(t->capture) {
        size_t n=strlen(s); if(n>TERM_CAPTURE-t->captured) { t->capture_error=-EOVERFLOW; return; }
        memcpy(t->capture+t->captured,s,n+1); t->captured+=n; return;
    }
    if(t->host.output) { t->host.output(t->host.ctx,s,strlen(s)); return; }
    if(t->grid_write)t->grid_write(t,s);
}
void term_printf(struct terminal *t,const char *fmt,...)
{
    char s[2048]; va_list a; va_start(a,fmt); vsnprintf(s,sizeof(s),fmt,a); va_end(a); term_write(t,s);
}
int term_foreground_begin(struct terminal *t,enum term_foreground mode)
{
    if(t->foreground)return -EBUSY;
    strcpy(t->saved_input,t->input); t->saved_cursor=t->cursor; t->saved_anchor=t->anchor; t->saved_busy=t->busy;
    t->foreground=mode; t->busy=1; t->input[0]=0; t->cursor=t->anchor=0;
    t->child_length=0; t->child_eof=t->child_eof_pending=t->pause_key=0;
    t->selection_a=t->selection_b=0; t->output_focus=0; t->follow=1;
    if(t->ui) { t->ui->key_wait=mode==TERM_FOREGROUND_PAUSE; refresh(t); }
    return 0;
}
void term_foreground_end(struct terminal *t)
{
    t->foreground=TERM_FOREGROUND_NONE; t->busy=t->saved_busy;t->input_secret=0;
    memset(t->child_input,0,sizeof(t->child_input));memset(t->input,0,sizeof(t->input));
    strcpy(t->input,t->saved_input); t->cursor=t->saved_cursor; t->anchor=t->saved_anchor;
    t->child_length=0; t->child_eof=t->child_eof_pending=t->pause_key=0;
    t->selection_a=t->selection_b=0; t->output_focus=0;
    if(t->ui) { t->ui->key_wait=0; refresh(t); }
}
/* fx-sshcmd round 2: one-key answers (XCOPY's "Overwrite ... (Yes/No/All)?",
 * as cmd.exe reads them from the console). A redirected or piped input gives
 * its next character; the console and the window give the key typed
 * (pause_key holds its character, 1 for a key without one). Returns the
 * lower-case character, def at the end of the input, or -EINTR. */
int term_ask(struct terminal *t,const char *prompt,int def)
{
    term_write(t,prompt);
    int key=0;
    if(t->in_finite || t->in_data) {
        while(t->in_data && t->in_length && (*t->in_data=='\r' || *t->in_data=='\n')) { t->in_data++; t->in_length--; }
        if(t->in_data && t->in_length) {
            key=(unsigned char)*t->in_data;
            while(t->in_length && *t->in_data!='\n') { t->in_data++; t->in_length--; }   /* the rest of the answer line */
        }
    } else if(t->host.pump) {
        /* The answer is one key; line ends typed after an earlier answer are skipped. */
        do {
            int r=term_foreground_begin(t,TERM_FOREGROUND_PAUSE); if(r)return r;
            while(!t->pause_key && !t->interrupted && !t->quit) {
                t->host.pump(t->host.ctx);
                if(!t->pause_key && !t->interrupted && !t->quit) { struct timespec delay={.tv_sec=0,.tv_nsec=10000000}; nanosleep(&delay,NULL); }
            }
            key=t->pause_key>1 ? t->pause_key : 0;
            r=t->interrupted || t->quit ? -EINTR : 0;
            term_foreground_end(t);
            if(r)return r;
        } while(key=='\r' || key=='\n');
    }
    if(key>='A' && key<='Z')key+=32;
    if(!key || key<' ')key=def;
    char echo[3]={(char)(key>=' ' && key<0x7f ? key : '?'),'\n',0};
    term_write(t,echo);
    return key;
}
int term_pause(struct terminal *t)
{
    if(!t->host.pump)return -ENOSYS;
    int r=term_foreground_begin(t,TERM_FOREGROUND_PAUSE); if(r)return r;
    term_write(t,_("Press any key to continue . . .\n"));
    while(!t->pause_key && !t->interrupted && !t->quit) {
        t->host.pump(t->host.ctx);
        if(!t->pause_key && !t->interrupted && !t->quit) {
            struct timespec delay={.tv_sec=0,.tv_nsec=10000000}; nanosleep(&delay,NULL);
        }
    }
    r=t->interrupted || t->quit ? -EINTR : 0;
    term_foreground_end(t); return r;
}
static int write_all(struct terminal *t,int fd,const char *p,unsigned size)
{
    while(size) { int n=t->host.fs.write(t->host.fs.ctx,fd,p,size); if(n<=0)return n ? n : -EIO; p+=n; size-=(unsigned)n; } return 0;
}
/* fx-layout L5: the command history is the user's own setting on a native
 * session (<profile>/Settings, contract folder 29); layout 0 keeps the
 * shared /Documents file unchanged. */
static const char *history_file(char out[160])
{
    static const char legacy[]="/Documents/.terminal_history";
    if(!profile_native(profile_root_path()) || !profile_location(29,out,160-24)) return legacy;
    strcat(out,"/.terminal_history"); return out;
}
int term_history_save(struct terminal *t)
{
    char temporary[200],name[160]; int fd=-EEXIST; const char *history=history_file(name);
    for(unsigned i=0;i<1000 && fd==-EEXIST;i++) {
        snprintf(temporary,sizeof(temporary),"%s.%u.new",history,i); fd=t->host.fs.open(t->host.fs.ctx,temporary,1);
    }
    if(fd<0)return fd;
    int r=0;
    for(unsigned i=0;!r && i<t->history_count;i++) {
        r=write_all(t,fd,t->history[i],(unsigned)strlen(t->history[i])); if(!r)r=write_all(t,fd,"\n",1);
    }
    if(!r)r=t->host.fs.sync(t->host.fs.ctx,fd);
    int c=t->host.fs.close(t->host.fs.ctx,fd); if(!r)r=c;
    if(!r)r=t->host.fs.rename(t->host.fs.ctx,temporary,history);
    if(r)t->host.fs.unlink(t->host.fs.ctx,temporary); return r;
}
void term_history_add(struct terminal *t,const char *line)
{
    if(!*line || (t->history_count && !strcmp(t->history[t->history_count-1],line)))return;
    char *s=duplicate(line); if(!s)return;
    if(t->history_count==TERM_HISTORY) { free(t->history[0]); memmove(t->history,t->history+1,(TERM_HISTORY-1)*sizeof(*t->history)); t->history_count--; }
    t->history[t->history_count++]=s;
}
int term_history_load(struct terminal *t)
{
    char name[160]; int fd=t->host.fs.open(t->host.fs.ctx,history_file(name),0); if(fd<0)return fd==-ENOENT ? 0 : fd;
    char line[DU_TEXT_MAX], buf[512]; unsigned used=0; int overflow=0,r;
    while((r=t->host.fs.read(t->host.fs.ctx,fd,buf,sizeof(buf)))>0)for(int i=0;i<r;i++) {
        unsigned c=(unsigned char)buf[i];
        if(c=='\n') { line[used]=0; if(!overflow && term_valid_utf8(line))term_history_add(t,line); used=0; overflow=0; }
        else if(c>=32 && c!=127) { if(used+1<sizeof(line))line[used++]=(char)c; else overflow=1; }
        else if(c!='\r' && c!='\t')overflow=1;
    }
    if(used && !overflow) { line[used]=0; if(term_valid_utf8(line))term_history_add(t,line); }
    int c=t->host.fs.close(t->host.fs.ctx,fd); t->history_at=t->history_count; return r<0 ? r : c;
}
struct completion { struct terminal *t; const char *prefix; char common[FM_NAME]; unsigned count; int directory; };
static int completion_entry(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct completion *c=ctx; size_t n=strlen(c->prefix);
    if(strlen(name)<n || !strcmp(name,".") || !strcmp(name,".."))return 0;
    for(size_t i=0;i<n;i++) { char a=c->prefix[i],b=name[i]; if(a>='A'&&a<='Z')a+=32; if(b>='A'&&b<='Z')b+=32; if(a!=b)return 0; }
    if(!c->count) { snprintf(c->common,sizeof(c->common),"%s",name); c->directory=meta->type==FM_DIR; }
    else { size_t i=0; while(c->common[i] && name[i]) { char a=c->common[i],b=name[i]; if(a>='A'&&a<='Z')a+=32; if(b>='A'&&b<='Z')b+=32; if(a!=b)break; i++; }
        while(i && ((unsigned char)c->common[i]&0xc0)==0x80)i--;
        c->common[i]=0; }
    c->count++; return 0;
}
void term_complete(struct terminal *t)
{
    if(t->busy || t->lua_mode)return;
    size_t start=0; int quote=0;
    for(size_t i=0;i<t->cursor;i++) { if(t->input[i]=='"')quote=!quote; else if(!quote && (t->input[i]==' ' || t->input[i]=='\t'))start=i+1; }
    char *token=t->scratch[0]; size_t used=0;
    for(size_t i=start;i<t->cursor;i++)if(t->input[i]!='"')token[used++]=t->input[i]; token[used]=0;
    char *slash=strrchr(token,'/'),*back=strrchr(token,'\\'); if(back && (!slash || back>slash))slash=back;
    size_t prefix=slash ? (size_t)(slash-token)+1 : 0;
    char *parent_arg=t->scratch[1], *path=t->scratch[2]; memcpy(parent_arg,token,prefix); parent_arg[prefix]=0;
    struct completion c={.t=t,.prefix=token+prefix};
    if(!prefix && !t->cwd[0]) { if(fm_volumes(&t->host.fs,completion_entry,&c))return; }
    else if(term_path(t,prefix ? parent_arg : ".",path) || !path[0] || t->host.fs.list(t->host.fs.ctx,path,FM_LIST_SNIFF,completion_entry,&c))return;
    if(!c.count)return;
    char *replacement=t->scratch[3]; size_t n=prefix+strlen(c.common)+(c.count==1 && c.directory);
    if(n+3>=DU_TEXT_MAX)return;
    memcpy(replacement,token,prefix); strcpy(replacement+prefix,c.common);
    if(c.count==1 && c.directory)strcat(replacement,back ? "\\" : "/");
    if(strchr(replacement,' ') || quote || t->input[start]=='"') { memmove(replacement+1,replacement,n+1); replacement[0]='"'; replacement[n+1]='"'; replacement[n+2]=0; n+=2; } /* l10n-ignore */
    size_t tail=strlen(t->input+t->cursor);
    /* Consume a closing quote already to the right of the caret. */
    if(t->input[t->cursor]=='"' && n && replacement[n-1]=='"') { t->cursor++; tail--; } /* l10n-ignore */
    if(start+n+tail>=sizeof(t->input))return;
    memmove(t->input+start+n,t->input+t->cursor,tail+1); memcpy(t->input+start,replacement,n); t->cursor=start+n;
    t->anchor=t->cursor; t->selection_a=t->selection_b=0; t->output_focus=0; t->follow=1; refresh(t);
}
