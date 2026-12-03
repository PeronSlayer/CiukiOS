/* Task-scoped Point and Print operation budget, inherited cancellation.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETWORK_PRINT_REQUEST_H
#define CIUKI_NETWORK_PRINT_REQUEST_H
#include <ciuki/signal.h>
#pragma weak proc_thread_for
#pragma weak proc_signal_caught
struct network_print_request {
    const struct security_subject *subject;
    struct np_identity identity;
    const struct vfs_request *parent;
    uint32_t started;
};
static inline int print_identity_check(const struct security_subject *s,struct np_identity expected)
{
    struct np_identity id;int e=network_identity(s,&id);
    return e ? e : id.uid!=expected.uid || id.session!=expected.session ? -ESTALE : 0;
}
static uint64_t print_elapsed(void *v)
{ return (uint64_t)(uint32_t)(fs_now_ms()-((struct network_print_request *)v)->started)*1000u; }
/* Storage waiters invoke pause unconditionally. Yield as network logon does
 * so a blocked printer request lets the storage worker make progress. */
static void print_pause(void *unused)
{ (void)unused;task_sleep_ms(1); }
static bool print_cancelled(void *v)
{
    struct network_print_request *r=v;
    struct proc_thread *t=proc_thread_for ? proc_thread_for(g_current) : NULL;
    return print_identity_check(r->subject,r->identity) ||
        (t && (t->process->state==PROC_STOPPING || (proc_signal_caught && proc_signal_caught(t)))) ||
        (r->parent && vfs_request_check(r->parent));
}
static inline int print_request_error(int e)
{ return e==-VFS_ETIMEOUT ? -ETIMEDOUT : e==-VFS_ECANCELLED ? -ECANCELED : e; }
static inline int print_request_finish(struct network_print_request *r,int e)
{
    int live=print_identity_check(r->subject,r->identity);
    if(!e && live)e=live;
    if(!e)e=print_request_error(fs_request_check());
    int parent=r->parent ? print_request_error(vfs_request_check(r->parent)) : 0;
    if(parent && (!e || e==-ECANCELED))e=parent;
    return print_request_error(e);
}
#endif
