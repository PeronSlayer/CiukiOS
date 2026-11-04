/* Bounded local/FAT shortcut recovery. No network queries or launch authority.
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
    /* Return 1 to accept a found target, 0 to cancel, or a negative error.
     * A missing callback leaves the shortcut untouched and returns EAGAIN. */
    int (*accept)(void *,const char *,const char *);
    void *ctx;
    unsigned result,visited;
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
    char (*dirs)[FM_PATH];unsigned next,count,matches;
    char current[FM_PATH],old[FM_PATH],found[260];
};
static inline int fm_link_emit(const char *name,const struct fm_meta *m,void *arg)
{
    struct fm_link_search *s=arg;struct fm_link_resolution *r=s->result;
    if(r->cancelled && r->cancelled(r->ctx))return -ECANCELED;
    if(++r->visited>2048)return -EOVERFLOW;
    if(!strcmp(name,".") || !strcmp(name,".."))return 0;
    char path[FM_PATH];int e=fm_join(path,s->current,name);if(e)return e;
    /* Native readdir metadata omits st_dev. Query it before crossing a
     * directory or comparing identity, rather than guessing a volume number. */
    struct fm_meta actual;
    if(s->record->target_type) {
        e=s->fs->stat_path(s->fs->ctx,path,&actual);
        if(e==-ENOENT || e==-EACCES || e==-EPERM)return 0;
        if(e)return e;
        m=&actual;
    }
    if(s->record->target_type && m->dev!=s->record->target_dev)return 0;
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
    if((p->target_type ? identity && (inode || same_name || (same_parent && same_suffix)) : same_name) && strlen(path)<sizeof(s->found)) {
        if(!s->matches || strcasecmp(s->found,path))s->matches++;
        strcpy(s->found,path);
    }
    return 0;
}
static inline int fm_link_recover(const struct fm_vfs *fs,struct desk_launch_record *record,struct fm_link_resolution *r)
{
    r->result=FM_LINK_UNCHANGED;r->visited=0;r->target[0]=0;
    if(r->cancelled && r->cancelled(r->ctx)){r->result=FM_LINK_CANCELLED;return -ECANCELED;}
    if(desk_target_url(record->target))return 0;
    if((record->target[0]=='/' && record->target[1]=='/') || !strncasecmp(record->target,"/Network/",9))return -EOPNOTSUPP;
    struct fm_meta m;char path[FM_PATH];int e=fm_posix_path(path,record->target);if(e)return e;
    e=fs->stat_path(fs->ctx,path,&m);if(!e)return 0;
    if(e!=-ENOENT)return e;
    struct fm_link_search *s=calloc(1,sizeof(*s));if(!s)return -ENOMEM;
    s->dirs=calloc(128,sizeof(*s->dirs));if(!s->dirs){free(s);return -ENOMEM;}
    s->fs=fs;s->record=record;s->result=r;strcpy(s->old,path);
    /* Search only the original local volume. /mnt/<letter> is the native
     * removable/local-volume namespace; UNC and URL targets never enter. */
    strcpy(s->dirs[s->count++],"/");
    if(!strncmp(path,"/mnt/",5) && path[5] && (path[6]=='/' || !path[6])) {
        memcpy(s->dirs[0],path,6);s->dirs[0][6]=0;
    }
    while(s->next<s->count) {
        if(r->cancelled && r->cancelled(r->ctx)){e=-ECANCELED;break;}
        strcpy(s->current,s->dirs[s->next++]);
        /* Root C: must not descend into other mounted volumes. */
        if(!strcmp(s->current,"/mnt"))continue;
        e=fs->list(fs->ctx,s->current,FM_LIST_METADATA,fm_link_emit,s);
        if(e==-EACCES || e==-EPERM || e==-ENOENT){e=0;continue;}
        if(e)break;
    }
    if(e==-ECANCELED)r->result=FM_LINK_CANCELLED;
    else if(e)r->result=FM_LINK_LIMIT;
    else if(s->matches>1){r->result=FM_LINK_AMBIGUOUS;e=-EEXIST;}
    else if(!s->matches){r->result=FM_LINK_MISSING;e=-ENOENT;}
    else {strcpy(record->target,s->found);strcpy(r->target,s->found);r->result=FM_LINK_REPAIRED;}
    free(s->dirs);free(s);return e;
}
#endif
