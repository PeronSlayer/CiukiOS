/* Read-only browser of the current user's private DOS C:. This provider
 * cannot mutate the base/journal or accidentally address native C:.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_FILES_DOS_VFS_H
#define CIUKI_FILES_DOS_VFS_H
#include "model.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <string.h>
#include <time.h>
struct fm_dos_vfs {
    int (*query)(struct ciuki_dosvm_private_entry *);
    struct fm_vfs fs;
};
static inline int fm_dos_path(const char *p)
{ return !strncmp(p,FM_DOS_ROOT,sizeof(FM_DOS_ROOT)-1) && (!p[sizeof(FM_DOS_ROOT)-1] || p[sizeof(FM_DOS_ROOT)-1]=='/'); }
static inline int64_t fm_dos_time(uint16_t date,uint16_t time)
{
    if (!date) return 0;
    struct tm t={0}; t.tm_year=(date>>9)+80; t.tm_mon=((date>>5)&15)-1; t.tm_mday=date&31;
    t.tm_hour=time>>11; t.tm_min=(time>>5)&63; t.tm_sec=(time&31)*2; t.tm_isdst=-1;
    return (int64_t)mktime(&t);
}
static inline void fm_dos_meta(struct fm_meta *m,const struct ciuki_dosvm_private_entry *r)
{
    memset(m,0,sizeof(*m)); m->type=r->attributes&16 ? FM_DIR : FM_FILE;
    m->size=r->file_size; m->ino=r->first; m->dev=0x444f53;
    m->attributes=r->attributes; m->mode=m->type==FM_DIR ? 0555 : 0444;
    /* Directory allocation is unknown; file sizes are rounded to clusters. */
    if (m->type==FM_FILE && r->cluster_bytes) { m->allocated_known=1; m->allocated=((uint64_t)r->file_size+r->cluster_bytes-1)/r->cluster_bytes*r->cluster_bytes; }
    m->created=fm_dos_time(r->create_date,r->create_time)+(r->create_date ? r->create_tenths/100 : 0); m->modified=fm_dos_time(r->write_date,r->write_time);
    m->accessed=fm_dos_time(r->access_date,0);
    m->time_mask=(r->create_date ? FM_TIME_CREATED : 0)|(r->access_date ? FM_TIME_ACCESSED : 0);
}
static inline int fm_dos_request(struct fm_dos_vfs *v,const char *p,uint32_t cursor,struct ciuki_dosvm_private_entry *r)
{
    if (!fm_dos_path(p)) return -EACCES;
    memset(r,0,sizeof(*r)); r->version=1; r->size=sizeof(*r); r->cursor=cursor;
    const char *tail=p+sizeof(FM_DOS_ROOT)-1;
    size_t n=strlen(tail); if (n+4>sizeof(r->path)) return -ENAMETOOLONG;
    memcpy(r->path,"C:\\",3);
    if (*tail=='/') tail++;
    for (unsigned i=0;;i++) { r->path[3+i]=tail[i]=='/' ? '\\' : tail[i]; if (!tail[i]) break; }
    return v->query(r);
}
static inline int fm_dos_stat(void *ctx,const char *p,struct fm_meta *m)
{
    struct ciuki_dosvm_private_entry r;
    int e=fm_dos_request(ctx,p,CIUKI_DOSVM_PRIVATE_STAT,&r);
    if (!e) fm_dos_meta(m,&r);
    return e;
}
static inline int fm_dos_list(void *ctx,const char *p,unsigned flags,fm_emit emit,void *arg)
{
    (void)flags; struct fm_dos_vfs *v=ctx; uint32_t cursor=0;
    for (;;) {
        struct ciuki_dosvm_private_entry r;
        int e=fm_dos_request(v,p,cursor,&r); if (e) return e;
        if (!r.name[0]) return 0;
        if (r.name[sizeof(r.name)-1] || r.cursor<=cursor) return -EIO;
        cursor=r.cursor; struct fm_meta m; fm_dos_meta(&m,&r);
        e=emit(r.name,&m,arg); if (e) return e;
    }
}
static inline int fm_dos_mutate(void *c,const char *p) { (void)c;(void)p;return -EROFS; }
static inline int fm_dos_rename(void *c,const char *p,const char *q) { (void)q;return fm_dos_mutate(c,p); }
static inline int fm_dos_open(void *c,const char *p,int create) { (void)create;return fm_dos_mutate(c,p); }
static inline int fm_dos_read(void *c,int f,void *p,unsigned n) { (void)c;(void)f;(void)p;(void)n;return -EROFS; }
static inline int fm_dos_write(void *c,int f,const void *p,unsigned n) { (void)c;(void)f;(void)p;(void)n;return -EROFS; }
static inline int fm_dos_close(void *c,int f) { (void)c;(void)f;return -EROFS; }
static inline void fm_dos_init(struct fm_dos_vfs *v,int (*query)(struct ciuki_dosvm_private_entry *))
{
    v->query=query;
    v->fs=(struct fm_vfs){.ctx=v,.list=fm_dos_list,.stat_path=fm_dos_stat,.mkdir=fm_dos_mutate,.rename=fm_dos_rename,
        .unlink=fm_dos_mutate,.rmdir=fm_dos_mutate,.open=fm_dos_open,.read=fm_dos_read,.write=fm_dos_write,.sync=fm_dos_close,.close=fm_dos_close};
}
#endif
