/* SPDX-License-Identifier: MIT. Included by transfer.c: same VFS publication discipline. */
#include "navigation.h"
#include "text.h"
#include "../desktop/profile.h"
#include "../desktop/tz_env.h"
#include <time.h>

struct fm_folder_view *fm_folder_view(struct fm_navigation *n, const char *path, int search)
{
    for (unsigned i=0;i<n->folders;i++)
        if (n->folder[i].search==!!search && fm_same_path(n->folder[i].path,path)) return &n->folder[i];
    if (n->folders==FM_FOLDER_VIEWS) {
        memmove(n->folder,n->folder+1,(FM_FOLDER_VIEWS-1)*sizeof(*n->folder)); n->folders--;
    }
    struct fm_folder_view *v=&n->folder[n->folders++]; memset(v,0,sizeof(*v));
    *v=n->defaults;
    snprintf(v->path,sizeof(v->path),"%s",path); v->search=!!search; v->auto_arrange=(n->options&FM_DEFAULT_VIEW)?n->defaults.auto_arrange:1;
    return v;
}
void fm_address_visit(struct fm_navigation *n, const char *path)
{
    unsigned at=0;
    while (at<n->count && !fm_same_path(n->addresses[at],path)) at++;
    if (at==FM_ADDRESSES) at--;
    if (at==n->count && n->count<FM_ADDRESSES) n->count++;
    memmove(n->addresses+1,n->addresses,at*sizeof(*n->addresses));
    snprintf(n->addresses[0],FM_PATH,"%s",path);
}
long fm_local_day(int64_t when,int *weekday)
{
    time_t t=(time_t)when; struct tm tm;
    if (!desk_localtime(&t,&tm)) { if (weekday) *weekday=0; return (long)(when/86400); }
    if (weekday) *weekday=tm.tm_wday;
    /* Days from civil (proleptic Gregorian): the local calendar date. */
    long y=tm.tm_year+1900L, m=tm.tm_mon+1L, d=tm.tm_mday;
    y-=m<=2; long era=(y>=0?y:y-399)/400; long yoe=y-era*400;
    long doy=(153*(m+(m>2?-3:9))+2)/5+d-1; long doe=yoe*365+yoe/4-yoe/100+doy;
    return era*146097+doe-719468;
}
static void history_expire(struct fm_navigation *n,int64_t now)
{
    long today=fm_local_day(now,NULL); unsigned out=0;
    for (unsigned i=0;i<n->visits;i++) {
        long day=fm_local_day(n->visit[i].when,NULL);
        if (day<=today && today-day>=FM_HISTORY_DAYS) continue;
        if (out!=i) n->visit[out]=n->visit[i];
        out++;
    }
    n->visits=out;
}
void fm_history_visit(struct fm_navigation *n,const char *path,int document,int64_t when)
{
    if (!path || !path[0] || strlen(path)>=FM_PATH) return;
    history_expire(n,when);
    long day=fm_local_day(when,NULL); unsigned at=0;
    while (at<n->visits && !(fm_same_path(n->visit[at].path,path) && fm_local_day(n->visit[at].when,NULL)==day)) at++;
    if (at==FM_VISITS) at--;
    if (at==n->visits && n->visits<FM_VISITS) n->visits++;
    memmove(n->visit+1,n->visit,at*sizeof(*n->visit));
    memset(&n->visit[0],0,sizeof(n->visit[0]));   /* no stale bytes in a record */
    n->visit[0].when=when; n->visit[0].document=!!document; snprintf(n->visit[0].path,FM_PATH,"%s",path);
}

/* Fixed-width little-endian records; no native padding/pointers enter storage.
 * The whole bounded record is validated before replacing the caller's state. */
#define NAV_EXTRA (56u+16u*FM_FOLDER_VIEWS)
#define NAV_BYTES (NAV_EXTRA + 24u + FM_ADDRESSES*FM_PATH + FM_FOLDER_VIEWS*(FM_PATH+8+4*FM_VIEW_COLUMNS) + FM_VISITS*(16u+FM_PATH))
static void nav_put(unsigned char *p,unsigned v)
{ for (unsigned k=0;k<4;k++) p[k]=(unsigned char)(v>>(8*k)); }
static unsigned nav_get(const unsigned char *p)
{ return (unsigned)p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24; }
static int nav_path(char *out,size_t cap)
{
    /* fx-layout L5: roaming application data by folder ID (profile.h). */
    if(profile_root_path()) return profile_appdata(out,cap,"CiukiOS/Files/navigation.dat",1) ? 0 : -ENAMETOOLONG;
    int n=snprintf(out,cap,"/system/settings/files.navigation");
    return n<0 || (size_t)n>=cap ? -ENAMETOOLONG : 0;
}
int fm_navigation_infotips(const struct fm_vfs *fs)
{
    char path[FM_PATH];unsigned char header[20];unsigned used=0;
    if(nav_path(path,sizeof(path)) || !fs->open || !fs->read || !fs->close)return 1;
    int fd=fs->open(fs->ctx,path,0);if(fd<0)return 1;
    while(used<sizeof(header)) {
        int n=fs->read(fs->ctx,fd,header+used,(unsigned)sizeof(header)-used);
        if(n==-EINTR)continue;
        if(n<=0 || (unsigned)n>sizeof(header)-used)break;
        used+=(unsigned)n;
    }
    fs->close(fs->ctx,fd);
    if(used!=sizeof(header) || (memcmp(header,"CIUKNAV2",8) && memcmp(header,"CIUKNAV3",8) && memcmp(header,"CIUKNAV4",8)) ||
        !FM_NAVIGATION_FLAGS_VALID(nav_get(header+16)))return 1;
    return !(nav_get(header+16)&FM_HIDE_INFOTIPS);
}
static int nav_string(const unsigned char *p)
{ return memchr(p,0,FM_PATH) && (!p[0] || p[0]=='/' || !strcmp((const char *)p,FM_RECYCLE) ||
    (!strncmp((const char *)p,"zip:/",5) && strchr((const char *)p+4,'|'))); }
int fm_navigation_load(const struct fm_vfs *f,struct fm_navigation *n)
{
    char path[FM_PATH]; int r=nav_path(path,sizeof(path));
    if (r || !f->open || !f->read || !f->close || !f->stat_path) return r?r:-ENOSYS;
    struct fm_meta meta; r=f->stat_path(f->ctx,path,&meta);
    if (r) return r;
    if (meta.type!=FM_FILE || meta.size>NAV_BYTES) return -EINVAL;
    int fd=f->open(f->ctx,path,0); if (fd<0) return fd;
    unsigned char *p=calloc(1,NAV_BYTES+1); unsigned used=0;
    if (!p) { f->close(f->ctx,fd); return -ENOMEM; }
    while (used<NAV_BYTES+1) {
        int got=f->read(f->ctx,fd,p+used,NAV_BYTES+1-used);
        if (got==-EINTR) continue;
        if (got<0) { r=got; break; } if (!got) break;
        if ((unsigned)got>NAV_BYTES+1-used) { r=-EIO; break; } used+=(unsigned)got;
    }
    int closed=f->close(f->ctx,fd); if (!r) r=closed;
    /* CIUKNAV1: no flags; CIUKNAV2: flags; CIUKNAV3 (fx-bc-fm1 round 2):
     * flags and the dated History visits after the folder views. CIUKNAV4
     * appends validated preferences and per-folder modes/columns/sort. */
    unsigned version=used>=8 && !memcmp(p,"CIUKNAV4",8)?4:used>=8 && !memcmp(p,"CIUKNAV3",8)?3:used>=8 && !memcmp(p,"CIUKNAV2",8)?2:1;
    unsigned header=version>=3?24:version==2?20:16;
    unsigned count=used>=16?nav_get(p+8):0,folders=used>=16?nav_get(p+12):0,visits=version>=3 && used>=24?nav_get(p+20):0;
    unsigned fixed=header+count*FM_PATH+folders*(FM_PATH+8+4*FM_VIEW_COLUMNS);
    if (!r && (used<header || (memcmp(p,"CIUKNAV1",8) && memcmp(p,"CIUKNAV2",8) && memcmp(p,"CIUKNAV3",8) && memcmp(p,"CIUKNAV4",8)) || count>FM_ADDRESSES || folders>FM_FOLDER_VIEWS ||
        visits>FM_VISITS || (version<3 ? used!=fixed : used<fixed))) r=-EINVAL;
    if (!r && version>1 && !FM_NAVIGATION_FLAGS_VALID(nav_get(p+16))) r=-EINVAL;
    /* Each visit: when (8), document (4), length (4), the path bytes. */
    unsigned end=fixed;
    for (unsigned i=0;!r && i<visits;i++) {
        if (end>used || used-end<16) { r=-EINVAL; break; }
        unsigned length=nav_get(p+end+12);
        if (nav_get(p+end+8)>1 || !length || length>=FM_PATH || used-end-16<length || p[end+16]!='/' || memchr(p+end+16,0,length)) { r=-EINVAL; break; }
        end+=16+length;
    }
    unsigned extra=end;
    if (!r && version==4) {
        if (end>used || used-end!=56u+16u*folders || nav_get(p+end)&~FM_FOLDER_OPTIONS || nav_get(p+end+4)>2) r=-EINVAL;
        if (!r) {
            end+=8;
            /* Default view (mode, sort, direction, columns, arrangement). */
            if (nav_get(p+end)>4 || nav_get(p+end+4)>FM_SORT_LOCATION || nav_get(p+end+8)>1 ||
                nav_get(p+end+12)>63 || (nav_get(p+end+12) && !(nav_get(p+end+12)&1)) || nav_get(p+end+16)>1) r=-EINVAL;
            end+=20;
            for (unsigned k=0;!r && k<FM_VIEW_COLUMNS;k++,end+=4) {
                unsigned w=nav_get(p+end); if (w && (w<24 || w>16384)) r=-EINVAL;
            }
            for (unsigned i=0;!r && i<folders;i++,end+=16)
                if (nav_get(p+end)>4 || nav_get(p+end+4)>FM_SORT_LOCATION || nav_get(p+end+8)>1 ||
                    nav_get(p+end+12)>63 || (nav_get(p+end+12) && !(nav_get(p+end+12)&1))) r=-EINVAL;
        }
    }
    if (!r && end!=used) r=-EINVAL;
    unsigned at=header;
    for (unsigned i=0;!r && i<count;i++,at+=FM_PATH) if (!nav_string(p+at)) r=-EINVAL;
    for (unsigned i=0;!r && i<folders;i++) {
        if (!nav_string(p+at) || nav_get(p+at+FM_PATH)>1 || nav_get(p+at+FM_PATH+4)>1) { r=-EINVAL; break; }
        at+=FM_PATH+8;
        for (unsigned k=0;k<FM_VIEW_COLUMNS;k++,at+=4) {
            unsigned w=nav_get(p+at); if (w && (w<24 || w>16384)) r=-EINVAL;
        }
    }
    if (!r) {
        memset(n,0,sizeof(*n)); n->count=count; n->folders=folders; n->hidden=version>1?nav_get(p+16):0; at=header;
        for (unsigned i=0;i<count;i++,at+=FM_PATH) memcpy(n->addresses[i],p+at,FM_PATH);
        for (unsigned i=0;i<folders;i++) {
            struct fm_folder_view *v=&n->folder[i]; memcpy(v->path,p+at,FM_PATH); at+=FM_PATH;
            v->search=nav_get(p+at); v->auto_arrange=nav_get(p+at+4); at+=8;
            for (unsigned k=0;k<FM_VIEW_COLUMNS;k++,at+=4) v->widths[k]=(int)nav_get(p+at);
        }
        for (unsigned i=0;i<visits;i++) {
            struct fm_visit *v=&n->visit[i]; unsigned length=nav_get(p+at+12);
            v->when=(int64_t)((uint64_t)nav_get(p+at)|(uint64_t)nav_get(p+at+4)<<32); v->document=nav_get(p+at+8);
            memcpy(v->path,p+at+16,length); v->path[length]=0; at+=16+length;
        }
        n->visits=visits;
        if (version==4) {
            at=extra; n->options=nav_get(p+at); n->style=nav_get(p+at+4); at+=8;
            n->defaults.mode=nav_get(p+at); n->defaults.sort=nav_get(p+at+4);
            n->defaults.descending=nav_get(p+at+8); n->defaults.columns=nav_get(p+at+12); n->defaults.auto_arrange=nav_get(p+at+16); at+=20;
            for (unsigned k=0;k<FM_VIEW_COLUMNS;k++,at+=4) n->defaults.widths[k]=(int)nav_get(p+at);
            for (unsigned i=0;i<folders;i++,at+=16) {
                n->folder[i].mode=nav_get(p+at); n->folder[i].sort=nav_get(p+at+4);
                n->folder[i].descending=nav_get(p+at+8); n->folder[i].columns=nav_get(p+at+12);
            }
        }
    }
    free(p); return r;
}
static int nav_view_valid(const struct fm_folder_view *v)
{
    if (!memchr(v->path,0,FM_PATH) || v->search>1 || v->auto_arrange>1 || v->mode>4 ||
        v->sort>FM_SORT_LOCATION || v->descending>1 || v->columns>63 || (v->columns && !(v->columns&1))) return 0;
    for (unsigned k=0;k<FM_VIEW_COLUMNS;k++) if (v->widths[k] && (v->widths[k]<24 || v->widths[k]>16384)) return 0;
    return 1;
}
int fm_navigation_save(const struct fm_vfs *f,const struct fm_navigation *n)
{
    if (n->count>FM_ADDRESSES || n->folders>FM_FOLDER_VIEWS || n->visits>FM_VISITS || !FM_NAVIGATION_FLAGS_VALID(n->hidden)) return -EINVAL;
    if ((n->options&~FM_FOLDER_OPTIONS) || n->style>2 || n->defaults.path[0] || n->defaults.search || !nav_view_valid(&n->defaults)) return -EINVAL;
    for (unsigned i=0;i<n->count;i++) if (!nav_string((const unsigned char *)n->addresses[i])) return -EINVAL;
    for (unsigned i=0;i<n->folders;i++) if (!nav_string((const unsigned char *)n->folder[i].path) || !nav_view_valid(&n->folder[i])) return -EINVAL;
    for (unsigned i=0;i<n->visits;i++) if (n->visit[i].path[0]!='/' || !memchr(n->visit[i].path,0,FM_PATH)) return -EINVAL;
    /* Fixture views/history live only in this process, like its scratch
     * navigation. Never publish them into the owner's shared profile. */
    if(getenv("CIUKI_AREATEST_OBSERVE"))return 0;
    if (!f->mkdir || !f->open || !f->write || !f->sync || !f->close || !f->rename || !f->unlink) return -ENOSYS;
    char path[FM_PATH],temp[FM_PATH+24]; int r=nav_path(path,sizeof(path)); if (r) return r;
    char parent[FM_PATH]; strcpy(parent,path);
    for (char *p=parent+1;*p;p++) if (*p=='/') {
        *p=0; r=f->mkdir(f->ctx,parent); *p='/'; if (r && r!=-EEXIST) return r;
    }
    unsigned size=24+n->count*FM_PATH+n->folders*(FM_PATH+8+4*FM_VIEW_COLUMNS)+56+16*n->folders;
    for (unsigned i=0;i<n->visits;i++) size+=16+(unsigned)strlen(n->visit[i].path);
    unsigned char *p=calloc(1,size); if (!p) return -ENOMEM;
    memcpy(p,"CIUKNAV4",8); nav_put(p+8,n->count); nav_put(p+12,n->folders); nav_put(p+16,n->hidden); nav_put(p+20,n->visits); unsigned at=24;
    for (unsigned i=0;i<n->count;i++,at+=FM_PATH) memcpy(p+at,n->addresses[i],strlen(n->addresses[i])+1);
    for (unsigned i=0;i<n->folders;i++) {
        const struct fm_folder_view *v=&n->folder[i]; memcpy(p+at,v->path,strlen(v->path)+1); at+=FM_PATH;
        nav_put(p+at,v->search); nav_put(p+at+4,v->auto_arrange); at+=8;
        for (unsigned k=0;k<FM_VIEW_COLUMNS;k++,at+=4) nav_put(p+at,(unsigned)v->widths[k]);
    }
    for (unsigned i=0;i<n->visits;i++) {
        const struct fm_visit *v=&n->visit[i]; unsigned length=(unsigned)strlen(v->path);
        nav_put(p+at,(unsigned)(uint64_t)v->when); nav_put(p+at+4,(unsigned)((uint64_t)v->when>>32));
        nav_put(p+at+8,v->document?1:0); nav_put(p+at+12,length); memcpy(p+at+16,v->path,length); at+=16+length;
    }
    nav_put(p+at,n->options); nav_put(p+at+4,n->style); at+=8;
    nav_put(p+at,n->defaults.mode); nav_put(p+at+4,n->defaults.sort); nav_put(p+at+8,n->defaults.descending);
    nav_put(p+at+12,n->defaults.columns); nav_put(p+at+16,n->defaults.auto_arrange); at+=20;
    for (unsigned k=0;k<FM_VIEW_COLUMNS;k++,at+=4) nav_put(p+at,(unsigned)n->defaults.widths[k]);
    for (unsigned i=0;i<n->folders;i++,at+=16) {
        nav_put(p+at,n->folder[i].mode); nav_put(p+at+4,n->folder[i].sort);
        nav_put(p+at+8,n->folder[i].descending); nav_put(p+at+12,n->folder[i].columns);
    }
    int fd=-EEXIST;
    for (unsigned i=0;i<1000 && fd==-EEXIST;i++) {
        snprintf(temp,sizeof(temp),"%s.%u.new",path,i); fd=f->open(f->ctx,temp,1);
    }
    if (fd<0) r=fd;
    else {
        r=write_all(f,fd,p,size); if (!r) r=f->sync(f->ctx,fd);
        int closed=f->close(f->ctx,fd); if (!r) r=closed;
        if (!r) r=f->rename(f->ctx,temp,path);
        if (r) f->unlink(f->ctx,temp);
    }
    free(p); return r;
}
/* ---- fx-explorer: per-folder icon positions ----
 * A text record next to the navigation file: "CIUKPOS1", then per folder
 * "F\t<folder>" followed by "<flags>\t<x>\t<y>\t<sx>\t<sy>\t<name>" lines.
 * FAT names and paths cannot contain tabs or line breaks. */
#define POS_BYTES (4u*1024u*1024u)
static int pos_path(char *out,size_t cap)
{
    const char *root=profile_root_path();
    int n=root ? snprintf(out,cap,"%s/Application Data/CiukiOS/Files/positions.dat",root) :
        snprintf(out,cap,"/system/settings/files.positions");
    return n<0 || (size_t)n>=cap ? -ENAMETOOLONG : 0;
}
static int pos_text(const char *s) { for (;*s;s++) if ((unsigned char)*s<32) return 0; return 1; }
static int pos_read(const struct fm_vfs *f,char **out,unsigned *used)
{
    char path[FM_PATH]; int r=pos_path(path,sizeof(path)); *out=NULL; *used=0; if (r) return r;
    int fd=f->open(f->ctx,path,0); if (fd<0) return fd;
    unsigned cap=65536; char *p=malloc(cap+1); if (!p) { f->close(f->ctx,fd); return -ENOMEM; }
    for (;;) {
        if (*used==cap) {
            if (cap>=POS_BYTES) { r=-EFBIG; break; }
            char *q=realloc(p,cap*2+1); if (!q) { r=-ENOMEM; break; } p=q; cap*=2;
        }
        int got=f->read(f->ctx,fd,p+*used,cap-*used);
        if (got==-EINTR) continue;
        if (got<0) { r=got; break; } if (!got) break; *used+=(unsigned)got;
    }
    int closed=f->close(f->ctx,fd); if (!r) r=closed;
    if (!r && (*used<9 || memcmp(p,"CIUKPOS1\n",9) || memchr(p,0,*used))) r=-EINVAL;
    if (r) { free(p); *used=0; return r; }
    p[*used]=0; *out=p; return 0;
}
static int pos_folder_line(const char *p,size_t n,const char *folder)
{ return n>=2 && p[0]=='F' && p[1]=='\t' && n-2==strlen(folder) && !strncmp(p+2,folder,n-2); }
void fm_position_cache_free(struct fm_position_cache *c) { if (c) { free(c->text); memset(c,0,sizeof(*c)); } }
int fm_positions_load(const struct fm_vfs *f,struct fm_position_cache *cache,const char *folder,struct fm_entry *entries,unsigned count)
{
    /* No file, nothing remembered: only a stat on each navigation. */
    char path[FM_PATH]; struct fm_meta meta; int r=pos_path(path,sizeof(path)); if (r) return r;
    r=f->stat_path(f->ctx,path,&meta);
    if (r || meta.type!=FM_FILE) { if (cache) fm_position_cache_free(cache); return r==-ENOENT || !r ? 0 : r; }
    char *text; unsigned used;
    if (cache && cache->text && cache->size==meta.size && cache->modified==meta.modified && cache->ino==meta.ino) { text=cache->text; used=cache->used; }
    else {
        r=pos_read(f,&text,&used); if (r) return r;
        if (cache) { free(cache->text); *cache=(struct fm_position_cache){text,used,meta.size,meta.ino,meta.modified}; }
    }
    const char *p=text+9; int in=0, indexed=0; unsigned applied=0; struct fm_name_index names={0};
    while (*p) {
        const char *e=strchr(p,'\n'); size_t n=e ? (size_t)(e-p) : strlen(p);
        if (n>=2 && p[0]=='F' && p[1]=='\t') { if (in) break; in=pos_folder_line(p,n,folder); }
        else if (in) {
            unsigned flags; int x,y,sx,sy,consumed=0;
            char line[FM_NAME+96];
            if (n<sizeof(line)) {
                memcpy(line,p,n); line[n]=0;
                if (sscanf(line,"%u\t%d\t%d\t%d\t%d\t%n",&flags,&x,&y,&sx,&sy,&consumed)==5 && consumed>0) {
                    const char *name=line+consumed;
                    /* fx-bigfolders: one name index for the folder's saved positions (a scan of every entry per saved
                     * position was 2.5 x 10^9 comparisons for a lined-up folder of 50,000 icons) */
                    if (!indexed) indexed=fm_name_index_build(&names,entries,count) ? -1 : 1;
                    int at=indexed>0 ? fm_name_index_find(&names,entries,name) : -1;
                    for (unsigned i=at>=0 ? (unsigned)at : indexed>0 ? count : 0;i<count;i++) if (!strcmp(entries[i].name,name)) {
                        if ((flags&FM_POSITION_LARGE) && x>=0 && y>=0 && x<=65536 && y<=65536) { entries[i].icon_x=x; entries[i].icon_y=y; entries[i].icon_placed=1; }
                        if ((flags&FM_POSITION_SMALL) && sx>=0 && sy>=0 && sx<=65536 && sy<=65536) { entries[i].small_x=sx; entries[i].small_y=sy; entries[i].small_placed=1; }
                        applied++; break;
                    }
                }
            }
        }
        p=e ? e+1 : p+n;
    }
    fm_name_index_free(&names);
    if (!cache) free(text);
    return (int)applied;
}
int fm_positions_save(const struct fm_vfs *f,const char *folder,const struct fm_position *items,unsigned count)
{
    if (!folder || !folder[0] || !pos_text(folder) || count>FM_POSITION_ITEMS) return -EINVAL;
    if (!f->mkdir || !f->open || !f->write || !f->sync || !f->close || !f->rename || !f->unlink) return -ENOSYS;
    char path[FM_PATH],temp[FM_PATH+24]; int r=pos_path(path,sizeof(path)); if (r) return r;
    char parent[FM_PATH]; strcpy(parent,path);
    for (char *p=parent+1;*p;p++) if (*p=='/') { *p=0; r=f->mkdir(f->ctx,parent); *p='/'; if (r && r!=-EEXIST) return r; }
    char *old=NULL; unsigned old_used=0; r=pos_read(f,&old,&old_used);
    if (r==-ENOENT || r==-EINVAL) { free(old); old=NULL; old_used=0; r=0; }   /* absent or damaged: a new record */
    if (r) return r;
    size_t cap=64+strlen(folder)+(size_t)count*(FM_NAME+64)+old_used; char *out=malloc(cap);
    if (!out) { free(old); return -ENOMEM; }
    size_t at=(size_t)snprintf(out,cap,"CIUKPOS1\nF\t%s\n",folder);   /* l10n-ignore: icon-position file format */
    for (unsigned i=0;i<count;i++) {
        if (!items[i].name[0] || !pos_text(items[i].name) || !(items[i].flags&(FM_POSITION_LARGE|FM_POSITION_SMALL))) continue;
        at+=(size_t)snprintf(out+at,cap-at,"%u\t%d\t%d\t%d\t%d\t%s\n",items[i].flags&3u,items[i].x,items[i].y,items[i].small_x,items[i].small_y,items[i].name);
    }
    /* The other folders follow, the oldest dropped beyond the bound. */
    unsigned folders=1; int copying=0;
    for (const char *p=old ? old+9 : "";*p;) {
        const char *e=strchr(p,'\n'); size_t n=e ? (size_t)(e-p) : strlen(p);
        if (n>=2 && p[0]=='F' && p[1]=='\t') {
            copying=!pos_folder_line(p,n,folder) && folders<FM_POSITION_FOLDERS;
            if (copying) folders++;
        }
        if (copying && e) { memcpy(out+at,p,n+1); at+=n+1; }
        p=e ? e+1 : p+n;
    }
    free(old);
    int fd=-EEXIST;
    for (unsigned i=0;i<1000 && fd==-EEXIST;i++) { snprintf(temp,sizeof(temp),"%s.%u.new",path,i); fd=f->open(f->ctx,temp,1); }
    if (fd<0) r=fd;
    else {
        r=write_all(f,fd,out,(unsigned)at); if (!r) r=f->sync(f->ctx,fd);
        int closed=f->close(f->ctx,fd); if (!r) r=closed;
        if (!r) r=f->rename(f->ctx,temp,path);
        if (r) f->unlink(f->ctx,temp);
    }
    free(out); return r;
}
static unsigned nav_lower(unsigned c) { return c>='A' && c<='Z'?c+32:c; }
static int nav_prefix(const char *name,const char *prefix)
{
    return fm_text_prefix(name,prefix);
}
struct nav_completion { const struct fm_model *model; struct fm_completions *out; char parent[FM_PATH], prefix[FM_NAME]; };
static int nav_emit(const char *name,const struct fm_meta *meta,void *arg)
{
    struct nav_completion *c=arg;
    /* fx-sshchk round 3 decision 6: the internal folders follow Folder Options as in the views */
    if (!strcmp(name,".") || !strcmp(name,"..") || !nav_prefix(name,c->prefix) ||
        fm_listing_hides(c->parent,name,meta->attributes,c->model->show_hidden,c->model->hide_system)) return 0;
    if (meta->type!=FM_DIR && meta->type!=FM_FILE) return 0;
    char path[FM_PATH],display[FM_PATH]; if (fm_join(path,c->parent,name) || fm_display_path(display,path)) return 0;
    struct fm_completions *out=c->out;
    unsigned at=0; while (at<out->count && strcmp(out->paths[at],display)<0) at++;
    if (at==FM_ADDRESSES) return 0;
    if (out->count<FM_ADDRESSES) out->count++;
    memmove(out->paths+at+1,out->paths+at,(out->count-at-1)*sizeof(*out->paths));
    strcpy(out->paths[at],display); return 0;
}
int fm_complete(const struct fm_model *m,const char *text,struct fm_completions *out)
{
    out->count=0; char path[FM_PATH]; if (!text[0] || fm_posix_path(path,text)) return 0;
    size_t len=strlen(text);
    int trailing=len && (text[len-1]=='/' || text[len-1]=='\\' || text[len-1]==':');
    char *slash=strrchr(path,'/'); if (!slash) return 0;
    struct nav_completion c={.model=m,.out=out};
    if (strlen(slash+1)>=FM_NAME) return 0;
    if (trailing) strcpy(c.parent,path);
    else { strcpy(c.prefix,slash+1); if (slash==path) strcpy(c.parent,"/"); else { *slash=0; strcpy(c.parent,path); } }
    char canonical[FM_PATH]; int r=fm_canonical(&m->fs,c.parent,canonical); if (r) return r;
    strcpy(c.parent,canonical);
    return m->fs.list(m->fs.ctx,c.parent,FM_LIST_NAMES_ONLY,nav_emit,&c);
}
struct nav_target { const char *wanted; char name[FM_NAME]; int directory, found; };
static int nav_target_emit(const char *name,const struct fm_meta *meta,void *arg)
{
    struct nav_target *t=arg;
    if (strlen(name)==strlen(t->wanted) && nav_prefix(name,t->wanted)) {
        if (strlen(name)>=sizeof(t->name)) return -ENAMETOOLONG;
        strcpy(t->name,name); t->directory=meta->type==FM_DIR;
        t->found=meta->type==FM_DIR || meta->type==FM_FILE;
    }
    return 0;
}
int fm_address_resolve(const struct fm_model *m,const char *text,char *out,int *directory)
{
    /* A workgroup's friendly address denotes the current virtual object;
     * its GUID remains an internal identity, as in the history record. */
    if (fm_beneath(m->path,FM_ENTIRE_NETWORK) && !fm_same_path(m->path,FM_ENTIRE_NETWORK) &&
        fm_same_path(text,fm_basename(m->path))) { strcpy(out,m->path); *directory=1; return 0; }
    char path[FM_PATH]; int r=fm_posix_path(path,text);
    if (r && *text && text[0]!='/' && text[0]!='\\' && !strchr(text,':') &&
        m->path[0] && !fm_is_namespace(m->path) && !fm_is_recycle(m->path)) {
        char relative[FM_PATH];
        size_t n=strlen(m->path);
        int used=snprintf(relative,sizeof(relative),"%s%s%s",m->path,n && m->path[n-1]=='/' ? "" : "/",text);
        r=used<0 || (size_t)used>=sizeof(relative) ? -ENAMETOOLONG : fm_posix_path(path,relative);
    }
    if (r) return r;
    if (!strcmp(fm_basename(path),".") || !strcmp(fm_basename(path),"..")) {
        r=fm_canonical(&m->fs,path,out); if (!r) *directory=1; return r;
    }
    if (!path[0] || fm_is_recycle(path) || fm_drive_root(path) || fm_is_namespace(path)) { strcpy(out,path); *directory=1; return 0; }
    char parent[FM_PATH],canonical[FM_PATH]; r=fm_parent(parent,path);
    if (!r) r=fm_canonical(&m->fs,parent,canonical);
    if (r) return r;
    struct nav_target target={.wanted=fm_basename(path)};
    r=m->fs.list(m->fs.ctx,canonical,FM_LIST_NAMES_ONLY,nav_target_emit,&target);
    if (r) return r;
    if (!target.found) return -ENOENT;
    *directory=target.directory;
    return fm_join(out,canonical,target.name);
}
int fm_extension_changes(const struct fm_model *m,unsigned i,const char *name)
{
    if (i>=m->count || m->entries[i].meta.type!=FM_FILE || fm_valid_name(name)) return 0;
    const struct fm_entry *e=&m->entries[i];
    if (fm_hidden_extension(m,e)) return 0;
    const char *a=strrchr(e->name,'.'),*b=strrchr(name,'.');
    if (!a || a==e->name) a="";
    if (!b || b==name) b="";
    while (*a && *b && nav_lower((unsigned char)*a)==nav_lower((unsigned char)*b)) { a++; b++; }
    return *a!=*b;
}
