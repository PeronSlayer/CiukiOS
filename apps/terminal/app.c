/* SPDX-License-Identifier: MIT */
#include "terminal.h"
#include "l10n.h"
#include "../desktop/profile.h" /* sec-user-04: My Documents is per user */
#include "../libdeskui/internal.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { GRID=1, SCROLL=2, COPY=3, CLEAR=4, HELP=5, PASTE=6, SELECTALL=7 };   /* fx-gap61 G3 (AX-17): the Windows 98 MS-DOS Prompt's Paste and Select All */
static char *duplicate(const char *s) { char *p=malloc(strlen(s)+1); if(p)strcpy(p,s); return p; }
static unsigned wrapped(const struct terminal *t,const char *s)
{ size_t n=strlen(s); return n ? (unsigned)((n+t->columns-1)/t->columns) : 1; }
unsigned term_visual_rows(const struct terminal *t)
{
    unsigned n=0; for(unsigned i=0;i<t->count;i++)n+=wrapped(t,t->lines[(t->first+i)%TERM_SCROLLBACK]);
    if(t->used)n+=wrapped(t,t->pending); return n;
}
void term_row(const struct terminal *t,unsigned index,char *out,size_t size)
{
    if(!size)return; out[0]=0;
    for(unsigned i=0;i<t->count+(t->used!=0);i++) {
        const char *s=i==t->count ? t->pending : t->lines[(t->first+i)%TERM_SCROLLBACK]; unsigned n=wrapped(t,s);
        if(index>=n) { index-=n; continue; }
        size_t start=(size_t)index*t->columns, length=strlen(s+start); if(length>t->columns)length=t->columns;
        if(length>=size)length=size-1; memcpy(out,s+start,length); out[length]=0; return;
    }
}
static unsigned output_cell(unsigned);
/* Cursor/selection offsets stay UTF-8 byte offsets, as in deskui editors;
 * the fixed grid and its scrollback use one cell per Unicode scalar. */
static size_t input_columns(const struct terminal *t,size_t bytes)
{
    size_t at=0,cells=0;
    while(t->input[at] && at<bytes) { size_t n;desk_utf8_decode(t->input+at,&n);at+=n;cells++; }
    return cells;
}
static size_t input_offset(const struct terminal *t,size_t cells)
{
    size_t at=0;
    while(t->input[at] && cells--) { size_t n;desk_utf8_decode(t->input+at,&n);at+=n; }
    return at;
}
static int valid_input(const char *s)
{
    while(*s) { size_t n;if(desk_utf8_decode(s,&n)==0xfffd)return 0;s+=n; }
    return 1;
}
static void prompt_utf8(struct terminal *t,char *out,size_t size)
{
    if(t->foreground) {
        if(t->input_secret) { size_t n=input_columns(t,strlen(t->input));if(n>=size)n=size-1;memset(out,'*',n);out[n]=0; }
        else snprintf(out,size,"%s",t->foreground==TERM_FOREGROUND_CHILD ? t->input : "");
        return;
    }
    char cwd[FM_PATH];
    if(fm_display_path(cwd,t->cwd))snprintf(cwd,sizeof(cwd),"%s",t->cwd);
    snprintf(out,size,"%s%s",t->lua_mode ? (t->chunk_length ? ">> " : "lua> ") : cwd,t->lua_mode ? t->input : "> ");
    if(!t->lua_mode)strncat(out,t->input,size-strlen(out)-1);
}
static void prompt(struct terminal *t,char *out,size_t size)
{
    prompt_utf8(t,out,size);
    char *dst=out;const char *s=out;
    while(*s) { size_t n;unsigned cp=desk_utf8_decode(s,&n);s+=n;*dst++=(char)output_cell(cp); }
    *dst=0;
}
static unsigned total(struct terminal *t)
{ char *p=t->prompt_text; prompt(t,p,sizeof(t->prompt_text)); return term_visual_rows(t)+wrapped(t,p); }
static void update(struct terminal *t)
{
    unsigned n=total(t), max=n>t->rows ? n-t->rows : 0;
    if(t->follow || t->top>max)t->top=max;
    struct du_widget *s=du_get(t->ui,SCROLL); s->total=(int)n; s->page=(int)t->rows; s->value=(int)t->top;
    struct du_rect grid=du_get(t->ui,GRID)->box;
    if (t->output_serial!=t->updated_serial) {du_caret_restart(t->ui);du_invalidate(t->ui,grid);}
    else if (t->top!=t->view_top) du_scroll(t->ui,grid,0,((int)t->view_top-(int)t->top)*TERM_CELL_H);
    else {
        unsigned output=term_visual_rows(t),first=output>t->top ? output-t->top : 0;
        if (first<t->rows) du_invalidate(t->ui,(struct du_rect){grid.x,grid.y+(int)first*TERM_CELL_H,grid.w,grid.h-(int)first*TERM_CELL_H});
    }
    du_invalidate(t->ui,s->box); t->view_top=t->top; t->updated_serial=t->output_serial;
}
int term_foreground_begin(struct terminal *t,enum term_foreground mode)
{
    if(t->foreground)return -EBUSY;
    strcpy(t->saved_input,t->input); t->saved_cursor=t->cursor; t->saved_anchor=t->anchor; t->saved_busy=t->busy;
    t->foreground=mode; t->busy=1; t->input[0]=0; t->cursor=t->anchor=0;
    t->child_length=0; t->child_eof=t->child_eof_pending=t->pause_key=0;
    t->selection_a=t->selection_b=0; t->output_focus=0; t->follow=1;
    if(t->ui) { t->ui->key_wait=mode==TERM_FOREGROUND_PAUSE; update(t); }
    return 0;
}
void term_foreground_end(struct terminal *t)
{
    t->foreground=TERM_FOREGROUND_NONE; t->busy=t->saved_busy;t->input_secret=0;
    memset(t->child_input,0,sizeof(t->child_input));memset(t->input,0,sizeof(t->input));
    strcpy(t->input,t->saved_input); t->cursor=t->saved_cursor; t->anchor=t->saved_anchor;
    t->child_length=0; t->child_eof=t->child_eof_pending=t->pause_key=0;
    t->selection_a=t->selection_b=0; t->output_focus=0;
    if(t->ui) { t->ui->key_wait=0; update(t); }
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
static int finish_line(struct terminal *t)
{
    char *s=duplicate(t->pending); if(!s)return -ENOMEM;
    if(t->count==TERM_SCROLLBACK) {
        unsigned removed=wrapped(t,t->lines[t->first]); free(t->lines[t->first]); t->first=(t->first+1)%TERM_SCROLLBACK; t->count--;
        t->top=t->top>removed ? t->top-removed : 0; t->selection_a=t->selection_b=0;
    }
    t->lines[(t->first+t->count++)%TERM_SCROLLBACK]=s; t->used=0; t->pending[0]=0; return 0;
}
/* One byte per grid cell: Latin-1 retains its value, C1 slots encode the
 * shared atlas extras. These are internal cells, never emitted as bytes to
 * a pipe/clipboard. Decode the stream across pipe-read boundaries. */
_Static_assert(sizeof(desk_font_extra_codes)/sizeof(*desk_font_extra_codes)<=32,"terminal cell extras");
static unsigned output_cell(unsigned cp)
{
    if(cp>=0x20 && cp<=0xff && !(cp>=0x7f && cp<0xa0))return cp;
    for(unsigned i=0;i<sizeof(desk_font_extra_codes)/sizeof(*desk_font_extra_codes);i++)
        if(cp==desk_font_extra_codes[i])return 0x80+i;
    return '?';
}
static const char *cell_text(unsigned char cell,char *one)
{
    unsigned cp=cell;
    if(cell>=0x80 && cell<0x80+sizeof(desk_font_extra_codes)/sizeof(*desk_font_extra_codes))cp=desk_font_extra_codes[cell-0x80];
    unsigned n=0;
    if(cp<0x80)one[n++]=(char)cp;
    else if(cp<0x800) { one[n++]=(char)(0xc0|(cp>>6)); one[n++]=(char)(0x80|(cp&63)); }
    else { one[n++]=(char)(0xe0|(cp>>12)); one[n++]=(char)(0x80|((cp>>6)&63)); one[n++]=(char)(0x80|(cp&63)); }
    one[n]=0; return one;
}
void term_write(struct terminal *t,const char *s)
{
    if(t->capture) {
        size_t n=strlen(s); if(n>TERM_CAPTURE-t->captured) { t->capture_error=-EOVERFLOW; return; }
        memcpy(t->capture+t->captured,s,n+1); t->captured+=n; return;
    }
    t->output_serial++;
    while(*s) {
        unsigned c=(unsigned char)*s++;
        if(t->output_utf8_used) {
            if((c&0xc0)==0x80) {
                t->output_utf8[t->output_utf8_used++]=(char)c;
                if(t->output_utf8_used<t->output_utf8_need)continue;
                t->output_utf8[t->output_utf8_used]=0;
                size_t used; unsigned cp=desk_utf8_decode(t->output_utf8,&used);
                c=used==t->output_utf8_need ? output_cell(cp) : '?';
                t->output_utf8_used=t->output_utf8_need=0;
            } else {
                /* Replace the incomplete scalar, then process this byte. */
                s--; c='?'; t->output_utf8_used=t->output_utf8_need=0;
            }
        } else if(c>=0xc2 && c<=0xf4) {
            t->output_utf8[0]=(char)c;t->output_utf8_used=1;
            t->output_utf8_need=c<0xe0 ? 2 : c<0xf0 ? 3 : 4;continue;
        } else if(c>=0x7f)c='?';
        if(c=='\n') { if(finish_line(t))break; }
        else if(c=='\r')continue;
        else if(c=='\t') { unsigned n=8-t->used%8; while(n--)term_write(t," "); }
        else {
            if(t->used==TERM_LINE && finish_line(t))break;
            t->pending[t->used++]=(char)(c<32 ? '?' : c); t->pending[t->used]=0;
        }
    }
    if(t->ui)update(t);
}
void term_printf(struct terminal *t,const char *fmt,...)
{
    char s[2048]; va_list a; va_start(a,fmt); vsnprintf(s,sizeof(s),fmt,a); va_end(a); term_write(t,s);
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
static void remember(struct terminal *t,const char *line)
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
        if(c=='\n') { line[used]=0; if(!overflow && valid_input(line))remember(t,line); used=0; overflow=0; }
        else if(c>=32 && c!=127) { if(used+1<sizeof(line))line[used++]=(char)c; else overflow=1; }
        else if(c!='\r' && c!='\t')overflow=1;
    }
    if(used && !overflow) { line[used]=0; if(valid_input(line))remember(t,line); }
    int c=t->host.fs.close(t->host.fs.ctx,fd); t->history_at=t->history_count; return r<0 ? r : c;
}
void term_submit(struct terminal *t)
{
    if(t->busy)return;
    char line[DU_TEXT_MAX], *p=t->prompt_text; strcpy(line,t->input); prompt_utf8(t,p,sizeof(t->prompt_text));
    if(t->used)term_write(t,"\n"); term_write(t,p); term_write(t,"\n");
    t->input[0]=0; t->cursor=t->anchor=0; t->follow=1; t->selection_a=t->selection_b=0; t->output_focus=0;
    remember(t,line); t->history_at=t->history_count; t->draft[0]=0;
    t->history_error=term_history_save(t);
    if(t->history_error)term_printf(t,_("History: %s (error %d)\n"),term_strerror(-t->history_error),-t->history_error);
    t->busy=1; t->interrupted=0;
    if(t->lua_mode) {
        int r=term_lua_line(t,line);
        if(r && r!=-EINVAL && r!=-EINTR)term_printf(t,_("Lua: %s (error %d)\n"),term_strerror(-r),-r);
    } else term_execute(t,line);
    t->busy=0; if(t->used)term_write(t,"\n"); update(t);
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
    t->anchor=t->cursor; t->selection_a=t->selection_b=0; t->output_focus=0; t->follow=1; update(t);
}
static void view_row(struct terminal *t,unsigned row,char *out,size_t size)
{
    unsigned rows=term_visual_rows(t);
    if(row<rows) { term_row(t,row,out,size); return; }
    prompt(t,t->prompt_text,sizeof(t->prompt_text));
    size_t at=(size_t)(row-rows)*t->columns,n=strlen(t->prompt_text);
    if(at>=n) { out[0]=0; return; }
    n-=at; if(n>t->columns)n=t->columns; if(n>=size)n=size-1;
    memcpy(out,t->prompt_text+at,n); out[n]=0;
}
static size_t input_start(struct terminal *t)
{
    prompt(t,t->prompt_text,sizeof(t->prompt_text));
    return (size_t)term_visual_rows(t)*t->columns+strlen(t->prompt_text)-input_columns(t,strlen(t->input));
}
static void copy_selection(struct terminal *t)
{
    if(t->cursor!=t->anchor) {
        size_t a=t->cursor<t->anchor?t->cursor:t->anchor,b=t->cursor>t->anchor?t->cursor:t->anchor;
        du_clipboard_set_n(t->input+a,b-a); return;
    }
    size_t a=t->selection_a,b=t->selection_b; if(a>b) { size_t x=a; a=b; b=x; }
    unsigned rows=total(t); if(a==b || a/t->columns>=rows)return;
    if(b>(size_t)rows*t->columns)b=(size_t)rows*t->columns;
    char *s=malloc(3*(b-a)+rows+1); if(!s)return; size_t used=0;
    for(unsigned row=(unsigned)(a/t->columns);row<rows && (size_t)row*t->columns<b;row++) {
        char text[TERM_LINE+1]; view_row(t,row,text,sizeof(text)); size_t n=strlen(text);
        size_t left=row==a/t->columns ? a%t->columns : 0, right=b/t->columns==row ? b%t->columns : t->columns;
        if(right>n)right=n;
        for(size_t k=left;k<right;k++) { char one[4]; const char *u=cell_text((unsigned char)text[k],one); while(*u)s[used++]=*u++; }
        if((size_t)(row+1)*t->columns<=b && row+1<rows)s[used++]='\n';
    }
    s[used]=0; du_clipboard_set(s); free(s);
}
static void layout(struct du_ui *u,void *ctx)
{
    struct terminal *t=ctx; struct du_widget *g=du_get(u,GRID),*s=du_get(u,SCROLL);
    g->box=(struct du_rect){4,4,u->canvas.width-24,u->canvas.height-8};
    s->box=(struct du_rect){u->canvas.width-18,4,14,u->canvas.height-8};
    t->columns=(unsigned)(g->box.w/TERM_CELL_W); if(!t->columns)t->columns=1;
    t->rows=(unsigned)(g->box.h/TERM_CELL_H); if(!t->rows)t->rows=1;
    t->selection_a=t->selection_b=0; t->selecting=0; t->text_selection.ns=0; update(t);
}
static struct du_rect terminal_caret(struct du_ui *u,const struct du_widget *w,void *ctx)
{
    (void)u;
    struct terminal *t=ctx;
    if(w->id!=GRID || (t->busy && !(t->foreground==TERM_FOREGROUND_CHILD && !t->child_eof)) ||
       !t->follow || t->anchor!=t->cursor || t->selection_a!=t->selection_b || !t->columns) return (struct du_rect){0};
    prompt(t,t->prompt_text,sizeof(t->prompt_text));
    size_t at=strlen(t->prompt_text)-input_columns(t,strlen(t->input))+input_columns(t,t->cursor);
    unsigned row=term_visual_rows(t)+(unsigned)(at/t->columns);
    if(row<t->top || row-t->top>=t->rows)return (struct du_rect){0};
    return (struct du_rect){w->box.x+(int)(at%t->columns)*TERM_CELL_W,
        w->box.y+(int)(row-t->top)*TERM_CELL_H+13,TERM_CELL_W,2};
}
static void paint(struct du_ui *u,void *ctx)
{
    struct terminal *t=ctx; struct du_rect box=du_get(u,GRID)->box; struct du_canvas c=u->canvas; c.clip=du_intersection(c.clip,box);
    du_fill(&c,box,0x101820); char *p=t->prompt_text; prompt(t,p,sizeof(t->prompt_text)); unsigned output=term_visual_rows(t);
    size_t a=t->selection_a,b=t->selection_b; if(a>b) { size_t x=a; a=b; b=x; }
    for(unsigned y=0;y<t->rows;y++) {
        unsigned row=t->top+y; char text[TERM_LINE+1];
        if(row<output)term_row(t,row,text,sizeof(text));
        else { size_t start=(size_t)(row-output)*t->columns; size_t n=strlen(p); if(start>=n)text[0]=0;
            else { n-=start; if(n>t->columns)n=t->columns; if(n>TERM_LINE)n=TERM_LINE; memcpy(text,p+start,n); text[n]=0; } }
        for(unsigned x=0;text[x] && x<t->columns;x++) {
            size_t cell=(size_t)row*t->columns+x, start=(size_t)output*t->columns+strlen(p)-input_columns(t,strlen(t->input));
            size_t lo=input_columns(t,t->anchor<t->cursor?t->anchor:t->cursor),hi=input_columns(t,t->anchor>t->cursor?t->anchor:t->cursor);
            int selected=(cell>=a && cell<b) || (cell>=start+lo && cell<start+hi);
            if(selected)du_fill(&c,(struct du_rect){box.x+(int)x*TERM_CELL_W,box.y+(int)y*TERM_CELL_H,TERM_CELL_W,TERM_CELL_H},DU_SELECT);
            char one[4]; du_text_font(&c,DESK_FONT_MONO,box.x+(int)x*TERM_CELL_W,box.y+(int)y*TERM_CELL_H+2,cell_text((unsigned char)text[x],one),selected ? DU_SELECT_INK : 0xe8f0e8);
        }
    }
    if(u->input_caret_on)du_fill(&c,du_active_text_caret(u),0xe8f0e8);
}
static void insert(struct terminal *t,unsigned ch)
{
    size_t n=strlen(t->input),a=t->anchor<t->cursor?t->anchor:t->cursor,b=t->anchor>t->cursor?t->anchor:t->cursor;
    if(ch<32 || (ch>=127 && ch<160) || ch>0x10ffff || (ch>=0xd800 && ch<=0xdfff))return;
    char encoded[4];size_t bytes;
    if(ch<0x80) { encoded[0]=(char)ch;bytes=1; }
    else if(ch<0x800) { encoded[0]=(char)(0xc0|(ch>>6));encoded[1]=(char)(0x80|(ch&63));bytes=2; }
    else if(ch<0x10000) { encoded[0]=(char)(0xe0|(ch>>12));encoded[1]=(char)(0x80|((ch>>6)&63));encoded[2]=(char)(0x80|(ch&63));bytes=3; }
    else { encoded[0]=(char)(0xf0|(ch>>18));encoded[1]=(char)(0x80|((ch>>12)&63));encoded[2]=(char)(0x80|((ch>>6)&63));encoded[3]=(char)(0x80|(ch&63));bytes=4; }
    if(n-(b-a)+bytes>=sizeof(t->input))return;
    memmove(t->input+a+bytes,t->input+b,n-b+1);memcpy(t->input+a,encoded,bytes);t->anchor=t->cursor=a+bytes;
    t->selection_a=t->selection_b=0; t->output_focus=0;
}
/* Commit a complete line atomically. If the pipe/queue is full, preserve the
 * editable draft so Enter can be retried after the child consumes input. */
static void child_submit(struct terminal *t)
{
    if(t->child_eof)return;
    size_t n=strlen(t->input),bytes=n+(t->child_eof_pending ? 0 : 1);
    if(bytes>sizeof(t->child_input)-t->child_length)return;
    memcpy(t->child_input+t->child_length,t->input,n); t->child_length+=n;
    if(t->child_eof_pending)t->child_eof=1;
    else t->child_input[t->child_length++]='\n';
    /* Keyboard echo belongs to the grid, even when stdout is captured. */
    char *capture=t->capture; t->capture=NULL;
    if(!t->input_secret)term_write(t,t->input); if(t->child_eof_pending)term_write(t,"^Z"); term_write(t,"\n");
    t->capture=capture; memset(t->input,0,sizeof(t->input)); t->cursor=t->anchor=0;
    t->child_eof_pending=0; t->follow=1; update(t);
}
/* A clipboard key (Ctrl+A, Ctrl+X, Ctrl+V scancodes) applied to the input line. */
static void edit_input_key(struct terminal *t,unsigned key)
{
    struct du_widget edit={.kind=DU_EDIT,.id=GRID,.cursor=t->cursor,.anchor=t->anchor,.secret=t->input_secret};
    unsigned saved=t->ui->modifiers; t->ui->modifiers=(saved&~(unsigned)DU_ALT)|DU_CTRL;   /* the toolkit reads the chord from the modifier state */
    strcpy(edit.text,t->input); du_edit_key(t->ui,&edit,key);
    t->ui->modifiers=saved;
    strcpy(t->input,edit.text); t->cursor=edit.cursor; t->anchor=edit.anchor;
    t->selection_a=t->selection_b=0; t->output_focus=0; t->follow=1; update(t);
}
void term_event(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct terminal *t=ctx;
    if(e->type==DU_EV_DIALOG && e->id==50) {
        unsigned action=t->pending_power; t->pending_power=0;
        if(!e->index && action) { int r=t->host.power ? t->host.power(t->host.ctx,action) : -ENOSYS;
            if(r)term_printf(t,_("Power: %s (error %d)\n"),term_strerror(-r),-r); else term_write(t,_("Power request sent.\n")); }
        return;
    }
    if(e->type==DU_EV_CHANGE && e->id==SCROLL) { t->top=(unsigned)du_get(u,SCROLL)->value; t->follow=0; update(t); return; }
    if(e->type==DU_EV_CONTEXT && e->id==GRID) { du_popup(u,t->menu_items,5,e->x,e->y,GRID); return; }
    if(e->type==DU_EV_ACTIVATE && e->id==PASTE) {   /* the same as Ctrl+V: into the input line, or the line a running program reads */
        int child=t->foreground==TERM_FOREGROUND_CHILD;
        if(t->foreground!=TERM_FOREGROUND_PAUSE && (!t->busy || (child && !t->child_eof))) edit_input_key(t,0x2f);
        return;
    }
    if(e->type==DU_EV_ACTIVATE && e->id==SELECTALL) {   /* marks the whole screen buffer, as Ctrl+A on the output */
        t->output_focus=1; t->selection_a=0; t->selection_b=(size_t)total(t)*t->columns; du_invalidate_widget(u,GRID); return;
    }
    if(e->type==DU_EV_ACTIVATE) { if(e->id==COPY)copy_selection(t); else if(!t->busy && e->id==CLEAR)term_execute(t,"CLS"); else if(!t->busy && e->id==HELP)term_execute(t,"HELP"); return; }
    if(e->type==DU_EV_POINTER && e->id==GRID) {
        struct du_rect b=du_get(u,GRID)->box; int x=(e->x-b.x)/TERM_CELL_W,y=(e->y-b.y)/TERM_CELL_H;
        if(x<0)x=0; if(y<0)y=0; if((unsigned)x>t->columns)x=(int)t->columns; if((unsigned)y>=t->rows)y=(int)t->rows-1;
        size_t at=(size_t)(t->top+(unsigned)y)*t->columns+(unsigned)x;
        size_t start=input_start(t),limit=start+input_columns(t,strlen(t->input));
        if(e->index==DU_POINTER_DOWN && e->key==1) {
            t->selecting=at>=start && (!t->busy || t->foreground==TERM_FOREGROUND_CHILD)?2:1;
            t->output_focus=t->selecting==1;
            if(t->selecting==2) {
                t->selection_a=t->selection_b=0;
                du_select_click(&t->text_selection,t->input,at>limit?strlen(t->input):input_offset(t,at-start),
                                (e->modifiers&DU_SHIFT)!=0,u->now,e->x,e->y,&t->anchor,&t->cursor);
            } else {
                t->anchor=t->cursor;
                char row[TERM_LINE+1]; unsigned index=(unsigned)(at/t->columns); view_row(t,index,row,sizeof(row));
                size_t lo=0,hi=0;
                du_select_click(&t->text_selection,row,at%t->columns,0,u->now,e->x,e->y,&lo,&hi);
                size_t base=(size_t)index*t->columns;
                if(t->text_selection.clicks==3)hi=t->columns;
                t->text_selection.lo=base+lo; t->text_selection.hi=base+hi;
                if(!(e->modifiers&DU_SHIFT))t->selection_a=base+lo;
                t->selection_b=base+hi;
            }
        } else if((e->index==DU_POINTER_MOVE || e->index==DU_POINTER_UP) && t->selecting) {
            if(t->selecting==2)du_select_drag(&t->text_selection,t->input,at<start?0:at>limit?strlen(t->input):input_offset(t,at-start),&t->anchor,&t->cursor);
            else {
                char row[TERM_LINE+1]; unsigned index=(unsigned)(at/t->columns); view_row(t,index,row,sizeof(row));
                size_t lo,hi; du_text_unit(row,at%t->columns,t->text_selection.clicks,&lo,&hi);
                size_t base=(size_t)index*t->columns;
                if(t->text_selection.clicks==3)hi=t->columns;
                if(t->text_selection.clicks<=1)t->selection_b=base+lo;
                else if(at<t->text_selection.lo) { t->selection_a=t->text_selection.hi; t->selection_b=base+lo; }
                else { t->selection_a=t->text_selection.lo; t->selection_b=base+hi; }
            }
        }
        if(e->index==DU_POINTER_UP || e->index==DU_POINTER_CANCEL)t->selecting=0;
        du_invalidate_widget(u,GRID); return;
    }
    if(e->type!=DU_EV_KEY)return;
    t->text_selection.ns=0;
    if((e->modifiers&DU_CTRL) && e->key==0x2e && t->busy) { t->interrupted=1; return; }
    if(t->foreground==TERM_FOREGROUND_PAUSE) {
        if(e->key && e->key!=DU_KEY_LCTRL && e->key!=DU_KEY_RCTRL &&
           e->key!=DU_KEY_LSHIFT && e->key!=DU_KEY_RSHIFT &&
           e->key!=DU_KEY_LALT && e->key!=DU_KEY_RALT && e->key!=DU_KEY_CAPS &&
           e->key!=0x45 && e->key!=0x46 && e->key!=0x15b && e->key!=0x15c)t->pause_key=1;
        return;
    }
    int child=t->foreground==TERM_FOREGROUND_CHILD;
    if(t->output_focus && (e->modifiers&DU_SHIFT) &&
       (e->key==DU_KEY_LEFT || e->key==DU_KEY_RIGHT || e->key==DU_KEY_UP || e->key==DU_KEY_DOWN || e->key==DU_KEY_HOME || e->key==DU_KEY_END)) {
        size_t at=t->selection_b,last=(size_t)total(t)*t->columns;
        if(e->key==DU_KEY_LEFT) { if(at)at--; }
        else if(e->key==DU_KEY_RIGHT) { if(at<last)at++; }
        else if(e->key==DU_KEY_UP)at=at>t->columns?at-t->columns:0;
        else if(e->key==DU_KEY_DOWN)at=at+t->columns<last?at+t->columns:last;
        else if(e->key==DU_KEY_HOME)at-=at%t->columns;
        else { char row[TERM_LINE+1]; view_row(t,(unsigned)(at/t->columns),row,sizeof(row)); at=at/t->columns*t->columns+strlen(row); }
        t->selection_b=at; unsigned row=(unsigned)(at/t->columns);
        if(row<t->top)t->top=row; else if(row>=t->top+t->rows)t->top=row-t->rows+1;
        t->follow=0; update(t); return;
    }
    if(e->modifiers & DU_CTRL) {
        if(child && e->key==0x2c && !t->child_eof) { t->child_eof_pending=1; return; }
        if(e->key==0x2e) { if(t->busy)t->interrupted=1; else copy_selection(t); }
        else if(t->output_focus && e->key==0x1e) { t->selection_a=0; t->selection_b=(size_t)total(t)*t->columns; du_invalidate_widget(u,GRID); }
        else if(t->output_focus && e->key==0x2d)copy_selection(t);
        else if((!t->busy || (child && !t->child_eof)) && (e->key==0x1e || e->key==0x2d || e->key==0x2f)) {
            edit_input_key(t,e->key);
        }
        return;
    }
    if(t->busy && !child)return;
    if(child && t->child_eof)return;
    if(t->output_focus && (e->key==DU_KEY_DELETE || e->key==DU_KEY_BACKSPACE))return;
    if(e->key==DU_KEY_ENTER) { if(child)child_submit(t); else term_submit(t); return; }
    if(e->key==DU_KEY_TAB) { if(!child)term_complete(t); return; }
    if(e->key==DU_KEY_PGUP || e->key==DU_KEY_PGDN) {
        if(e->key==DU_KEY_PGUP)t->top=t->top>t->rows ? t->top-t->rows : 0; else t->top+=t->rows;
        t->follow=0; update(t); return;
    }
    if(child && (e->key==DU_KEY_UP || e->key==DU_KEY_DOWN))return;
    if((e->key==DU_KEY_UP || e->key==DU_KEY_DOWN) && !(e->modifiers&DU_SHIFT)) {
        if(t->history_at==t->history_count)strcpy(t->draft,t->input);
        if(e->key==DU_KEY_UP && t->history_at)t->history_at--; else if(e->key==DU_KEY_DOWN && t->history_at<t->history_count)t->history_at++;
        strcpy(t->input,t->history_at<t->history_count ? t->history[t->history_at] : t->draft); t->anchor=t->cursor=strlen(t->input);
    }
    else if(e->key==DU_KEY_ESC) { t->input[0]=0; t->anchor=t->cursor=0; t->child_eof_pending=0; }
    else if(e->ch)insert(t,e->ch);
    else {
        struct du_widget edit={.kind=DU_EDIT,.id=GRID,.cursor=t->cursor,.anchor=t->anchor,.secret=t->input_secret};
        strcpy(edit.text,t->input); du_edit_key(u,&edit,e->key);
        strcpy(t->input,edit.text); t->cursor=edit.cursor; t->anchor=edit.anchor;
    }
    t->selection_a=t->selection_b=0; t->output_focus=0;
    t->follow=1; update(t);
}
int term_attach(struct terminal *t,struct du_ui *u,const struct term_host *h)
{
    memset(t,0,sizeof(*t)); t->host=*h; t->ui=u; snprintf(t->cwd,sizeof(t->cwd),"%s",profile_home()); t->columns=80; t->rows=25; t->follow=1;
    u->event=term_event; u->paint=paint; u->text_caret=terminal_caret; u->layout=layout; u->user=t;
    struct du_widget *g=du_add(u,DU_CANVAS,GRID,(struct du_rect){0},""); if(!g)return -ENOMEM; g->accepts_tab=1; g->pointer_cursor=DESK_CURSOR_TEXT;
    struct du_widget *s=du_add(u,DU_SCROLLBAR,SCROLL,(struct du_rect){0},""); if(!s)return -ENOMEM; s->vertical=1;
    /* Keep the grid at 80x25: actions are available from the context menu. */
    t->menu_items[0]=(struct du_menu_item){C_("menu:terminal","&Copy"),COPY,0,0,0};
    t->menu_items[1]=(struct du_menu_item){C_("menu:terminal","&Paste"),PASTE,0,0,0};
    t->menu_items[2]=(struct du_menu_item){C_("menu:terminal","Select &All"),SELECTALL,0,0,0};
    t->menu_items[3]=(struct du_menu_item){C_("menu:terminal","C&lear"),CLEAR,0,0,0}; t->menu_items[4]=(struct du_menu_item){C_("menu:terminal","&Help"),HELP,0,0,0};
    layout(u,t); du_focus(u,GRID); t->history_error=term_history_load(t);
    term_write(t,_("CiukiOS Terminal. Type HELP for commands.\n"));
    if(t->history_error)term_printf(t,_("History: %s (error %d)\n"),term_strerror(-t->history_error),-t->history_error);
    return 0;
}
void term_detach(struct terminal *t)
{
    term_lua_close(t); for(unsigned i=0;i<t->count;i++)free(t->lines[(t->first+i)%TERM_SCROLLBACK]);
    for(unsigned i=0;i<t->history_count;i++)free(t->history[i]); free(t->chunk); t->chunk=NULL; term_env_free(t);
}
