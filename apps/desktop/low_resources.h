/* SPDX-License-Identifier: MIT */
#ifndef DESK_LOW_RESOURCES_H
#define DESK_LOW_RESOURCES_H
#include <stdint.h>
#include <string.h>
#include <ciuki/abi.h>

#define LR_MIB (1024ull * 1024)
enum { LR_NONE, LR_LOW_DISK, LR_FULL_DISK, LR_MEMORY };
struct lr_disk { unsigned low, full, pending, low_shown, valid; uint32_t generation; };
struct lr_disk_sample {
    uint64_t capacity, available;
    uint32_t generation;
    int fixed, valid;
};
/* MEDIA_GET_VOLUME rejects C:, whose fixed root has only space data.
 * Failed queries preserve prior episodes. */
static inline void lr_read_space(struct lr_disk_sample *out, unsigned drive,
    const struct ciuki_media_state *state,
    int (*query)(void *, unsigned, void *, unsigned), void *ctx)
{
    memset(out,0,sizeof(*out)); out->generation=state->generation[drive];
    if (state->type[drive]==CIUKI_MEDIA_OPTICAL || state->type[drive]==CIUKI_MEDIA_USB ||
        state->type[drive]==CIUKI_MEDIA_FLOPPY || state->type[drive]==CIUKI_MEDIA_SAFE_REMOVED ||
        state->type[drive]==CIUKI_MEDIA_USB_QUARANTINED) return;
    out->fixed=1;
    if (drive!=2) {
        struct ciuki_media_volume v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
        if (query(ctx,MEDIA_GET_VOLUME,&v,sizeof(v))) return;
        if (v.version!=CIUKI_MEDIA_VERSION || v.size!=sizeof(v) || v.drive!=drive) return;
        if (v.flags&CIUKI_MEDIA_REMOVABLE) { out->fixed=0; return; }
    }
    struct ciuki_media_space sp={.version=CIUKI_MEDIA_VERSION,.size=sizeof(sp),.drive=drive};
    if (query(ctx,MEDIA_GET_SPACE,&sp,sizeof(sp))) return;
    out->valid=sp.version==CIUKI_MEDIA_VERSION && sp.size==sizeof(sp) && sp.drive==drive &&
        !sp.flags && sp.cluster_bytes && sp.free_clusters<=sp.total_clusters;
    out->capacity=(uint64_t)sp.cluster_bytes*sp.total_clusters;
    out->available=(uint64_t)sp.cluster_bytes*sp.free_clusters;
}
struct lr_state {
    struct lr_disk disks[26];
    struct ciuki_resource_status memory;
    unsigned memory_active, memory_pending;
    uint64_t next_memory_ns, next_disk_ns;
    struct ciuki_proc_record largest[3];
    unsigned largest_count;
    int notice_drive;
};

/* Microsoft KB Q191824, capacity bins. Quotient/remainder avoids overflow. */
static inline uint64_t lr_disk_threshold(uint64_t capacity)
{
    unsigned rate = capacity <= 512*LR_MIB ? 1000 : capacity <= 1024*LR_MIB ? 500 :
        capacity <= 2048*LR_MIB ? 250 : capacity <= 4096*LR_MIB ? 120 :
        capacity <= 8192*LR_MIB ? 60 : capacity <= 16384*LR_MIB ? 30 :
        capacity <= 32768*LR_MIB ? 20 : 10;
    return capacity/10000*rate + capacity%10000*rate/10000;
}
static inline void lr_disk_sample(struct lr_state *s, unsigned drive, uint32_t generation,
                                  int fixed, int valid, uint64_t capacity, uint64_t available)
{
    if (drive < 2 || drive >= 26) return;
    struct lr_disk *d = &s->disks[drive];
    if (!fixed || d->generation != generation) {
        memset(d, 0, sizeof(*d)); d->generation = generation;
    }
    d->valid=fixed && valid && capacity && available<=capacity;
    if (!d->valid) return;
    uint64_t threshold = lr_disk_threshold(capacity), margin = threshold/10;
    if (margin < LR_MIB) margin = LR_MIB;
    if (available >= threshold + margin) { d->low = d->low_shown = 0; if (d->pending == LR_LOW_DISK) d->pending = 0; }
    if (available >= LR_MIB) {
        d->full = 0;
        if (d->pending == LR_FULL_DISK) d->pending = available<threshold && !d->low_shown ? LR_LOW_DISK : LR_NONE;
    }
    if (available < threshold && !d->low) { d->low = 1; d->pending = LR_LOW_DISK; }
    if (!available && !d->full) { d->full = 1; d->pending = LR_FULL_DISK; }
}
static inline void lr_memory_sample(struct lr_state *s, const struct ciuki_resource_status *m)
{
    if (m->version != CIUKI_RESOURCE_STATUS_VERSION || m->size != sizeof(*m) ||
        !m->low_pages || m->high_pages < m->low_pages) return;
    s->memory = *m;
    /* fx-uiperf (Windows 98 model): the notice says the system cannot
     * provide more memory. Windows 98 reports low memory only when the swap
     * file cannot grow (Windows 98 Resource Kit, chapter 26, "Optimizing the
     * Swap File"); the kernel's headroom counts the growth still possible
     * (pager.c pager_growable_pages). Low free RAM (`pressure`, the ledger's
     * watermark) only starts reclaim and page-out: it is no reason for the
     * notice. A notice not yet shown is dropped by the first sample that is
     * no longer critical (trial upd13t boot 159: one sample during a swap
     * growth latched it until a game's crash dialog closed, and it opened
     * with 275 MiB available). A dropped notice was never shown, so it also
     * re-arms: the next critical sample raises it again (fx-uiperf round 3;
     * otherwise a busy desktop at the first critical sample left `active`
     * set and silenced every later one until headroom passed the high
     * mark). A notice that was shown keeps the high-mark hysteresis. */
    int critical = m->commit_available_pages <= (int64_t)m->low_pages;
    if (!critical && s->memory_pending) s->memory_active = s->memory_pending = 0;
    if (m->commit_available_pages > (int64_t)m->high_pages) s->memory_active = 0;
    else if (critical && !s->memory_active) s->memory_active = s->memory_pending = 1;
}
static inline int lr_pending(const struct lr_state *s)
{
    if (s->memory_pending) return 1;
    for (unsigned i=2; i<26; i++) if (s->disks[i].pending) return 1;
    return 0;
}
/* Delivery is acknowledged only by the caller after the shell opens a notice. */
static inline int lr_next(const struct lr_state *s, int interactive, int fullscreen, int busy, unsigned *drive)
{
    if (!interactive || fullscreen || busy) return LR_NONE;
    if (s->memory_pending) return LR_MEMORY;
    for (unsigned i=2; i<26; i++) if (s->disks[i].pending && s->disks[i].valid) { *drive=i; return (int)s->disks[i].pending; }
    return LR_NONE;
}
static inline void lr_largest(struct lr_state *s, const struct ciuki_proc_record *records, unsigned count)
{
    s->largest_count=0;
    for (unsigned i=0; i<count; i++) {
        const struct ciuki_proc_record *p=&records[i];
        if (p->version != CIUKI_PROC_VERSION || p->size != sizeof(*p) || p->state != CIUKI_PROC_LIVE || !p->resident_pages) continue;
        unsigned k=0;
        while (k<s->largest_count && s->largest[k].resident_pages >= p->resident_pages) k++;
        if (k==3) continue;
        if (s->largest_count<3) s->largest_count++;
        for (unsigned n=s->largest_count-1; n>k; n--) s->largest[n]=s->largest[n-1];
        s->largest[k]=*p; s->largest[k].name[sizeof(p->name)-1]=0;
        for (char *c=s->largest[k].name; *c; c++) if ((unsigned char)*c<32 || (unsigned char)*c>126) *c='?';
    }
}
#endif
