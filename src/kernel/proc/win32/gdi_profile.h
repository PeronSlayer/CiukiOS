/* Private per-task conversion accounting. CPU ticks exclude blocked and
 * runnable-but-unscheduled time. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_GDI_PROFILE_H
#define CIUKI_GDI_PROFILE_H
#define W32_GDI_THREADS 64u
#define W32_GDI_PATHS 4u
/* The existing two wait records per thread/second also bound delayed
 * output during a contended USER -> GDI acquisition. */
struct w32_word_report {
    uint64_t wall,blocked;
    uint32_t object,expected,dropped;
};
struct w32_wait_budget {
    uint32_t tid,count,dropped;
    uint64_t second;
    bool defer_word;
    unsigned pending;
    struct w32_word_report words[2];
};
struct w32_gdi_cost {uint64_t user,kernel,wall,max_wall;uint32_t calls;};
struct w32_gdi_thread {
    uint32_t tid,depth,path;
    uint64_t user,kernel,start,report_at;
    struct w32_gdi_cost costs[W32_GDI_PATHS];
};
static inline void w32_gdi_charge(struct w32_gdi_thread *p,unsigned path,bool begin,
        uint64_t user,uint64_t kernel,uint64_t now) {
    if (path>=W32_GDI_PATHS) return;
    if (begin) {
        if (!p->depth++) {p->path=path;p->user=user;p->kernel=kernel;p->start=now;}
    } else if (p->depth && !--p->depth) {
        struct w32_gdi_cost *v=&p->costs[p->path];
        uint64_t wall=now-p->start;
        v->calls++;v->user+=user-p->user;v->kernel+=kernel-p->kernel;v->wall+=wall;
        if (wall>v->max_wall) v->max_wall=wall;
    }
}
#endif
