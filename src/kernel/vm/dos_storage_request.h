/* DOS durability has its own bounded storage request, not the file budget.
 * Internal only. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_STORAGE_REQUEST_H
#define CIUKI_DOS_STORAGE_REQUEST_H
#include "../fs/vfs.h"
#define DOS_STORAGE_BUDGET_US 30000000u
struct dos_storage_scope {
    struct fs_request_scope scope;
    struct vfs_request request;
    struct vfs_request *dos;
    struct vfs_table *table;
    const struct vfs_request *previous;
    uint64_t started;
    uint32_t tick_start;
};
/* Private logical DOS providers seal durable journals at close. Shared
 * physical FAT close only publishes metadata; 68h/6Ch commits stay explicit. */
static inline bool dos_storage_private_close(struct vfs_table *t, int fd)
{
    if (!t || fd<0 || fd>=(int)VFS_HANDLES || !t->handles[fd]) return false;
    struct vfs_node *n=t->handles[fd]->node;
    return !n || !n->volume || n->volume->dev->logical;
}
/* Observe known delayed errors without turning ordinary close into a flush.
 * DOS keeps its description for INT 24h Retry before native close retires it. */
static inline int dos_storage_close_status(struct vfs_table *t,int fd)
{
    struct cache_completion state;
    int e=vfs_completion(t,fd,&state); return e ? e : state.error;
}
static inline uint64_t dos_storage_now(void *arg) {
    struct dos_storage_scope *s=arg;
    return (uint64_t)(uint32_t)(fs_now_ms()-s->tick_start)*1000u;
}
static inline void dos_storage_pause(void *arg) {
    (void)arg;
#ifdef FS_HOST
    struct timespec delay={0,1000000}; nanosleep(&delay,0);
#else
    task_sleep_ms(1);
#endif
}
static inline void dos_storage_enter(struct dos_storage_scope *s,struct vfs_request *dos) {
    const struct vfs_request *current=fs_request_current();
    /* Close helpers may pass the original DOS request again. The ambient
     * storage scope still owns the total budget and suspends DOS time once. */
    bool nested=current && current->storage;
    const struct vfs_request *parent=nested ? current : dos ? dos : current;
    *s=(struct dos_storage_scope){.dos=dos && !dos->storage && !nested ? dos : 0,.tick_start=fs_now_ms()};
    if (parent) s->request=*parent;
    else s->request=(struct vfs_request){.arg=s,.now=dos_storage_now,.pause=dos_storage_pause,
        .task=fs_request_identity(0)};
    s->started=s->request.now(s->request.arg);
    /* fx-dosvm-beta1: a guest file request without a wall-clock budget
     * keeps none for its durability; other callers get the storage bound. */
    bool unbounded=parent && !parent->storage && fs_request_deadline(parent)==UINT64_MAX;
    if (!unbounded && (!parent || !parent->storage)) s->request.deadline=s->started+DOS_STORAGE_BUDGET_US;
    s->request.deadline_at=0;
    s->request.storage=true;
    s->request.operation="dos_commit"; s->request.site="dos";
    fs_request_enter(&s->scope,&s->request);
}
static inline void dos_storage_leave(struct dos_storage_scope *s) {
    /* Suspend only storage time, preserving the DOS budget already spent.
     * The caller owns this mutable request; never alter an ambient request. */
    if (s->table) s->table->request=s->previous;
    if (s->dos && !s->dos->deadline_at && s->dos->deadline!=UINT64_MAX) s->dos->deadline+=s->request.now(s->request.arg)-s->started;
    fs_request_leave(&s->scope);
}
static inline void dos_storage_table_enter(struct dos_storage_scope *s,struct vfs_table *t,struct vfs_request *dos) {
    dos_storage_enter(s,dos); s->table=t; s->previous=t->request; t->request=&s->request;
}
static inline int dos_storage_commit(struct vfs_table *t,int handle,struct vfs_request *dos) {
    struct dos_storage_scope s; dos_storage_table_enter(&s,t,dos);
    int e=vfs_commit(t,handle);
    dos_storage_leave(&s); return e;
}
static inline int dos_storage_flush_drive(struct vfs_table *t,unsigned drive,struct vfs_request *dos) {
    struct dos_storage_scope s; dos_storage_enter(&s,dos);
    int e=vfs_flush_volume_until(t->vfs,drive,&s.request);
    dos_storage_leave(&s); return e;
}
#endif
