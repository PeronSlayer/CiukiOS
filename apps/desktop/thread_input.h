/* Desktop-owned input attachment graph. SPDX-License-Identifier: MIT */
#ifndef DESK_THREAD_INPUT_H
#define DESK_THREAD_INPUT_H
#include <ciuki/abi.h>
#include <errno.h>
#include <string.h>
struct desk_thread_inputs {
    struct {
        uint32_t pid, anchor;
        struct ciuki_user_input state;
    } queue[CIUKI_THREAD_MAX];
    uint8_t edges[CIUKI_THREAD_MAX][CIUKI_THREAD_MAX];
};
static inline unsigned desk_ti_find(const struct desk_thread_inputs *s, uint32_t tid)
{
    for(unsigned i=0;i<CIUKI_THREAD_MAX;i++) if(tid && s->queue[i].state.tid==tid)return i;
    return CIUKI_THREAD_MAX;
}
static inline int desk_ti_member(const struct desk_thread_inputs *s,unsigned i,uint32_t tid)
{
    unsigned j=desk_ti_find(s,tid);
    return j<CIUKI_THREAD_MAX && s->queue[i].state.group==s->queue[j].state.group;
}
/* fx-q3load: the group of queue I has another member (CIUKI_USER_INPUT_SHARED). */
static inline uint32_t desk_ti_shared(const struct desk_thread_inputs *s,unsigned i)
{
    for(unsigned k=0;k<CIUKI_THREAD_MAX;k++)
        if(k!=i && s->queue[k].state.tid && s->queue[k].state.group==s->queue[i].state.group)return CIUKI_USER_INPUT_SHARED;
    return 0;
}
static inline unsigned desk_ti_route(const struct desk_thread_inputs *s,uint32_t tid,
                                     const struct ciuki_input_event *event,struct ciuki_user_input_event *out)
{
    if(!s)return 0;
    unsigned i=desk_ti_find(s,tid);if(i==CIUKI_THREAD_MAX)return 0;
    const struct ciuki_user_input *q=&s->queue[i].state;
    if(!q->focus || !q->focus_tid || q->focus_tid==tid)return 0;
    unsigned target=desk_ti_find(s,q->focus_tid);
    if(target==CIUKI_THREAD_MAX || !desk_ti_member(s,i,q->focus_tid))return 0;
    *out=(struct ciuki_user_input_event){.version=1,.size=sizeof(*out),.tid=q->focus_tid,.focus=q->focus,.event=*event};
    return s->queue[target].anchor;
}
static inline void desk_ti_rebuild(struct desk_thread_inputs *s)
{
    uint8_t seen[CIUKI_THREAD_MAX]={0};
    for(unsigned i=0;i<CIUKI_THREAD_MAX;i++)if(s->queue[i].state.tid && !seen[i]) {
        unsigned members[CIUKI_THREAD_MAX],count=1; members[0]=i;seen[i]=1;
        for(unsigned j=0;j<count;j++)for(unsigned k=0;k<CIUKI_THREAD_MAX;k++)
            if(s->queue[k].state.tid && !seen[k] && s->edges[members[j]][k]) {seen[k]=1;members[count++]=k;}
        for(unsigned j=0;j<count;j++)s->queue[members[j]].state.group=s->queue[i].state.tid;
    }
    for(unsigned i=0;i<CIUKI_THREAD_MAX;i++)if(s->queue[i].state.tid) {
        struct ciuki_user_input *q=&s->queue[i].state;
        if(!desk_ti_member(s,i,q->focus_tid))q->focus=q->focus_tid=0;
        if(!desk_ti_member(s,i,q->active_tid))q->active=q->active_tid=q->background=0;
        if(!desk_ti_member(s,i,q->capture_tid))q->capture=q->capture_tid=0;
    }
}
static inline void desk_ti_remove(struct desk_thread_inputs *s,unsigned i)
{
    uint32_t group=s->queue[i].state.group;
    for(unsigned j=0;j<CIUKI_THREAD_MAX;j++) {
        s->edges[i][j]=s->edges[j][i]=0;
        if(s->queue[j].state.group==group)memset(s->queue[j].state.keys,0,64);
    }
    memset(&s->queue[i],0,sizeof(s->queue[i]));desk_ti_rebuild(s);
}
static inline void desk_ti_drop(struct desk_thread_inputs *s,uint32_t anchor)
{
    if(s)for(unsigned i=0;i<CIUKI_THREAD_MAX;i++)if(s->queue[i].anchor==anchor)desk_ti_remove(s,i);
}
static inline int desk_ti_request(struct desk_thread_inputs *s,uint32_t pid,uint32_t sender,
                                 uint32_t anchor,struct ciuki_user_input *r)
{
    if(r->version!=CIUKI_USER_INPUT_VERSION || r->size!=sizeof(*r) || !r->tid || !pid || !sender ||
       r->action<1 || r->action>CIUKI_USER_INPUT_CHECK || (r->mask&~(15u|CIUKI_USER_INPUT_SHARED)))return -EINVAL;
    r->mask&=15u; /* fx-q3load: a request that carries an answer's SHARED bit back asks for nothing by it */
    unsigned i=desk_ti_find(s,r->tid),j=desk_ti_find(s,r->peer_tid);
    if(r->action==CIUKI_USER_INPUT_REGISTER) {
        if(r->tid!=sender)return -EACCES;
        if(i==CIUKI_THREAD_MAX) {
            for(i=0;i<CIUKI_THREAD_MAX && s->queue[i].state.tid;i++);
            if(i==CIUKI_THREAD_MAX)return -ENOMEM;
            s->queue[i].pid=pid;s->queue[i].anchor=anchor;
            s->queue[i].state=*r;s->queue[i].state.group=r->tid;
            if(r->focus_tid!=r->tid)s->queue[i].state.focus=s->queue[i].state.focus_tid=0;
            if(r->active_tid!=r->tid)s->queue[i].state.active=s->queue[i].state.active_tid=s->queue[i].state.background=0;
            if(r->capture_tid!=r->tid)s->queue[i].state.capture=s->queue[i].state.capture_tid=0;
        }
    }
    if(i==CIUKI_THREAD_MAX)return -EINVAL;
    if(r->action<CIUKI_USER_INPUT_ATTACH || r->action==CIUKI_USER_INPUT_REMOVE) {
        if(s->queue[i].pid!=pid || s->queue[i].anchor!=anchor)return -EACCES;
    }
    struct ciuki_user_input *q=&s->queue[i].state;
    if(r->action==CIUKI_USER_INPUT_REMOVE) {desk_ti_remove(s,i);return 0;}
    if(r->action==CIUKI_USER_INPUT_ATTACH || r->action==CIUKI_USER_INPUT_DETACH) {
        if(i==j || j==CIUKI_THREAD_MAX)return -EINVAL;
        uint32_t ga=q->group,gb=s->queue[j].state.group;
        if(r->action==CIUKI_USER_INPUT_ATTACH) {
            if(s->edges[i][j]==255)return -ENOMEM;
            struct ciuki_user_input merged=s->queue[j].state;
            if(!merged.focus){merged.focus=q->focus;merged.focus_tid=q->focus_tid;}
            if(!merged.active){merged.active=q->active;merged.active_tid=q->active_tid;merged.background=q->background;}
            if(!merged.capture){merged.capture=q->capture;merged.capture_tid=q->capture_tid;}
            for(unsigned k=0;k<CIUKI_THREAD_MAX;k++)if(s->queue[k].state.tid &&
                (s->queue[k].state.group==ga || s->queue[k].state.group==gb)) {
                uint32_t tid=s->queue[k].state.tid;s->queue[k].state=merged;s->queue[k].state.tid=tid;
            }
            s->edges[i][j]++;s->edges[j][i]++;
        } else {
            if(!s->edges[i][j])return -EINVAL;
            s->edges[i][j]--;s->edges[j][i]--;
        }
        for(unsigned k=0;k<CIUKI_THREAD_MAX;k++)if(s->queue[k].state.group==ga || s->queue[k].state.group==gb)
            memset(s->queue[k].state.keys,0,64);
        desk_ti_rebuild(s);
    } else if(r->action==CIUKI_USER_INPUT_SET) {
        if(((r->mask&1) && r->focus && !desk_ti_member(s,i,r->focus_tid)) ||
           ((r->mask&2) && r->active && !desk_ti_member(s,i,r->active_tid)) ||
           ((r->mask&4) && r->capture && !desk_ti_member(s,i,r->capture_tid)))return -EACCES;
        for(unsigned k=0;k<CIUKI_THREAD_MAX;k++)if(s->queue[k].state.tid && s->queue[k].state.group==q->group) {
            struct ciuki_user_input *v=&s->queue[k].state;
            if(r->mask&1){v->focus=r->focus;v->focus_tid=r->focus ? r->focus_tid : 0;}
            if(r->mask&2){v->active=r->active;v->active_tid=r->active ? r->active_tid : 0;v->background=r->background;}
            if(r->mask&4){v->capture=r->capture;v->capture_tid=r->capture ? r->capture_tid : 0;}
            if(r->mask&8)memcpy(v->keys,r->keys,64);
        }
    }
    uint32_t action=r->action,other=r->peer_tid;
    *r=*q;r->action=action;r->peer_tid=other;
    r->mask=action==CIUKI_USER_INPUT_CHECK ? (j<CIUKI_THREAD_MAX && q->group==s->queue[j].state.group) : desk_ti_shared(s,i);
    return 0;
}
#endif
