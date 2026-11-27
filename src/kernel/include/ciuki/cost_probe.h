/* fx-q3io: the kernel cost of one synchronous Win32 file call, by phase.
 * Private diagnostics only: no wire format, ABI or behaviour change. The
 * caller (w32_file_call) owns the probe on its stack and publishes it in
 * its vfs_request (FS code) and in its task (kernel-only code: PMM, locks,
 * the IRQ0 sampler). Phases are exclusive: switching charges the cycles
 * since the last switch to the phase that was current, so nested work is
 * charged once, to the innermost phase.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_COST_PROBE_H
#define CIUKI_COST_PROBE_H
#include <stdint.h>
enum cost_phase {
    COST_OTHER,   /* not inside a named phase (dispatch, path, unnamed code) */
    COST_SETUP,   /* names buffer, path copy and normalisation */
    COST_RELAY,   /* relay buffer allocation and release (w32_alloc/w32_free) */
    COST_PIN,     /* ua_pin/ua_unpin of the caller's buffer */
    COST_COPY,    /* copy_from_user/copy_to_user of the relay */
    COST_ADMIT,   /* description admission and namespace lock waits */
    COST_SYNC,    /* mapped-section coherence (w32_file_sync, w32_file_changed) */
    COST_TURN,    /* writer turn and busy-flag waits */
    COST_TX,      /* FAT transaction setup, guards, retirement */
    COST_SCAN,    /* free-cluster preflight of a write */
    COST_DATA,    /* data sector images of a write; the FAT read of a ReadFile */
    COST_PUBLISH, /* non-durable publication of buffered images (cache_reserve/publish) */
    COST_BARRIER, /* durable C2 barriers (cache_barrier_record) */
    COST_META,    /* chain, link, directory entry and FSInfo work outside barriers */
    COST_POST,    /* change notification after the I/O */
    COST_GUARD,   /* FAT transaction guard: enter, claim, suspend/resume, retire */
    COST_PHASES
};
#define COST_TOP 6u
struct cost_probe {
    uint64_t (*now)(void);         /* cycles (kernel TSC) or ns (host) */
    uint64_t mark, cycles[COST_PHASES];
    uint16_t ticks[COST_PHASES];   /* IRQ0 kernel-mode samples per phase */
    uint16_t ticks_other;          /* samples whose EIP fell out of the top table */
    uint8_t phase;
    /* Most-sampled 32-byte EIP buckets (space-saving counts) and the return
     * address of the interrupted frame at the bucket's last sample. */
    struct { uint32_t eip, caller; uint16_t count; } top[COST_TOP];
    /* Work counters (kernel-only code counts through task->cost). */
    uint32_t pmm_runs, pmm_holes, pmm_tentative, pmm_words, pmm_bits;
    uint32_t locks, lock_waits, yields, donations, scopes;
    uint32_t donation_nodes; /* cycle/propagation nodes, including empty owners */
    uint32_t donation_scans; /* dependency/owned-queue cleanup list visits */
    uint32_t lookups, misses, victims, evict_sync, inline_batches;
    uint32_t tx, publishes, barriers, barrier_bytes;
    uint32_t switches; /* times the caller was dispatched during the call */
};
/* Charge the time since the last switch to the current phase, then enter
 * phase; returns the phase left, for the caller to restore. */
static inline uint8_t cost_switch(struct cost_probe *p, uint8_t phase) {
    if (!p) return COST_OTHER;
    uint64_t now=p->now();
    p->cycles[p->phase]+=now-p->mark; p->mark=now;
    uint8_t left=p->phase; __atomic_store_n(&p->phase,phase,__ATOMIC_RELAXED);
    return left;
}
#endif
