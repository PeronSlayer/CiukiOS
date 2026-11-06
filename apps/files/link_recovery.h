/* Bounded Windows 98 heuristic shortcut recovery. No launch authority.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_LINK_RECOVERY_H
#define CIUKI_LINK_RECOVERY_H
#include "model.h"
#include "../desktop/shell_link.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
enum fm_link_result { FM_LINK_UNCHANGED,FM_LINK_REPAIRED,FM_LINK_MISSING,FM_LINK_AMBIGUOUS,FM_LINK_CANCELLED,FM_LINK_LIMIT };
struct fm_link_resolution {
    int (*cancelled)(void *);
    /* Heuristic candidates require 1 to accept, 0 to cancel, or a negative
     * error. Without a callback they return EAGAIN. Unique saved inode and
     * metadata matches are automatic and do not invoke this callback. */
    int (*accept)(void *,const char *,const char *);
    void *ctx;
    unsigned result,visited,automatic; /* visited totals both bounded phases; automatic is a unique saved inode + metadata match */
    char target[260];
};
static inline void fm_link_identity(const struct fm_vfs *fs,struct desk_launch_record *r)
{
    char path[FM_PATH];struct fm_meta m;
    if(desk_target_url(r->target) || fm_posix_path(path,r->target) || fs->stat_path(fs->ctx,path,&m))return;
    r->target_ino=m.ino;r->target_dev=m.dev;r->target_size=m.size;r->target_modified=m.modified;
    r->target_type=(uint32_t)m.type+1;
}
struct fm_link_search {
    const struct fm_vfs *fs;
    const struct desk_launch_record *record;
    struct fm_link_resolution *result;
    char (*dirs)[FM_PATH];unsigned next,count,matches,score,other_volumes,phase_visited;
    char current[FM_PATH],old[FM_PATH],found[260];
};
static inline int fm_link_emit(const char *name,const struct fm_meta *m,void *arg)
{
    struct fm_link_search *s=arg;struct fm_link_resolution *r=s->result;
    if(r->cancelled && r->cancelled(r->ctx))return -ECANCELED;
    r->visited++;
    if(++s->phase_visited>2048)return -EOVERFLOW;
    if(!strcmp(name,".") || !strcmp(name,".."))return 0;
    char path[FM_PATH];int e=fm_join(path,s->current,name);if(e)return e;
    /* Finish the original volume before considering other volumes. During
     * fallback /mnt is a gateway, not another walk through the C: tree. */
    int original=fm_volume(s->old),volume=fm_volume(path);
    if(!s->other_volumes) {
        if(volume!=original || !strcmp(path,"/mnt"))return 0;
    } else if(volume==original && (original!='C' || strcmp(path,"/mnt")))return 0;
    /* Native readdir metadata omits st_dev. Query it before crossing a
     * directory or comparing identity, rather than guessing a volume number. */
    struct fm_meta actual;
    if(s->record->target_type) {
        e=s->fs->stat_path(s->fs->ctx,path,&actual);
        if(e==-ENOENT || e==-EACCES || e==-EPERM)return 0;
        if(e)return e;
        m=&actual;
    }
    if(m->type==FM_DIR) {
        /* Never traverse virtual/network namespaces or the recycle store. */
        if(!strcmp(path,"/Network") || !strcasecmp(name,"RECYCLED"))return 0;
        if(s->count==128)return -EOVERFLOW;
        strcpy(s->dirs[s->count++],path);
    }
    const struct desk_launch_record *p=s->record;
    const char *base=strrchr(s->old,'/');base=base?base+1:s->old;
    int same_name=!strcasecmp(base,name);
    int same_parent=strlen(s->old)>strlen(base) && strlen(s->current)==strlen(s->old)-strlen(base)-1 &&
        !strncasecmp(s->current,s->old,strlen(s->current));
    const char *a=strrchr(base,'.'),*b=strrchr(name,'.');
    int same_suffix=(!a && !b) || (a && b && !strcasecmp(a,b));
    int identity=p->target_type && p->target_type==(uint32_t)m->type+1 &&
        p->target_size==m->size && p->target_modified==m->modified;
    int inode=identity && p->target_ino && p->target_dev==m->dev && p->target_ino==m->ino;
    unsigned score=inode ? 2u : (p->target_type ? p->target_type==(uint32_t)m->type+1 &&
        (same_name || (identity && same_parent && same_suffix)) : same_name) ? 1u : 0u;
    if(score && score>=s->score && strlen(path)<sizeof(s->found)) {
        if(score>s->score){s->matches=0;s->score=score;}
        if(!s->matches || strcasecmp(s->found,path))s->matches++;
        strcpy(s->found,path);
    }
    return 0;
}
static inline int fm_link_scan(struct fm_link_search *s,const char *root)
{
    s->next=0;s->count=1;s->phase_visited=0;strcpy(s->dirs[0],root);
    while(s->next<s->count) {
        struct fm_link_resolution *r=s->result;
        if(r->cancelled && r->cancelled(r->ctx))return -ECANCELED;
        strcpy(s->current,s->dirs[s->next++]);
        int e=s->fs->list(s->fs->ctx,s->current,FM_LIST_METADATA,fm_link_emit,s);
        if(e && e!=-EACCES && e!=-EPERM && e!=-ENOENT)return e;
    }
    return 0;
}
static inline int fm_link_recover(const struct fm_vfs *fs,struct desk_launch_record *record,struct fm_link_resolution *r)
{
    r->result=FM_LINK_UNCHANGED;r->visited=0;r->automatic=0;r->target[0]=0;
    if(r->cancelled && r->cancelled(r->ctx)){r->result=FM_LINK_CANCELLED;return -ECANCELED;}
    if(desk_target_url(record->target))return 0;
    if((record->target[0]=='/' && record->target[1]=='/') || !strncasecmp(record->target,"/Network/",9))return -EOPNOTSUPP;
    struct fm_meta m;char path[FM_PATH];int e=fm_posix_path(path,record->target);if(e)return e;
    e=fs->stat_path(fs->ctx,path,&m);if(!e)return 0;
    if(e!=-ENOENT)return e;
    struct fm_link_search *s=calloc(1,sizeof(*s));if(!s)return -ENOMEM;
    s->dirs=calloc(128,sizeof(*s->dirs));if(!s->dirs){free(s);return -ENOMEM;}
    s->fs=fs;s->record=record;s->result=r;strcpy(s->old,path);
    char root[7]="/";
    if(fm_volume(path)!='C'){memcpy(root,path,6);root[6]=0;}
    e=fm_link_scan(s,root);
    /* Only a complete original-volume miss starts fallback. Neither a
     * candidate nor an error can be hidden by unrelated volumes. */
    if(!e && !s->matches) {
        s->other_volumes=1;
        e=fm_link_scan(s,"/");
    }
    if(e==-ECANCELED)r->result=FM_LINK_CANCELLED;
    else if(e)r->result=FM_LINK_LIMIT;
    else if(s->matches>1){r->result=FM_LINK_AMBIGUOUS;e=-EEXIST;}
    else if(!s->matches){r->result=FM_LINK_MISSING;e=-ENOENT;}
    else {strcpy(record->target,s->found);strcpy(r->target,s->found);r->result=FM_LINK_REPAIRED;r->automatic=s->score==2;}
    free(s->dirs);free(s);return e;
}
#endif
