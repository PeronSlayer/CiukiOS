/* First-touch samples for the protected-process trace. This private state
 * lives in the preallocated ring. Only the result can reach the logger.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LOADER_READS_H
#define CIUKI_LOADER_READS_H

enum { READ_PEB, READ_LDR, READ_ENTRY, READ_NTDLL_ENTRY, READ_HEADERS, READ_NTDLL_HEADERS };
enum { READ_MODULES = 64, READ_PAGES = 144, READ_HITS = 32, READ_INTERVALS = 8 };
struct loader_result {
    uint32_t tid, start, failure, count, missed;
    struct { uint32_t kind, offset; } hits[READ_HITS];
};
struct loader_window {
    struct loader_result sample;
    uint32_t ntdll, tick, intervals, faults, ranges, pages;
    bool retry;
    struct { uint32_t base, size, kind; } range[2 + 2 * READ_MODULES];
    struct { uint32_t va, token; bool touched; } page[READ_PAGES];
};

static bool loader_ntdll(const char *s) {
    const char name[] = "ntdll.dll";
    for (unsigned i = 0; i < sizeof(name) - 1; i++) {
        unsigned c = (unsigned char)s[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != (unsigned)name[i]) return false;
    }
    return !s[sizeof(name) - 1];
}

static void loader_range(struct loader_window *w, uint32_t base, uint32_t size, unsigned kind) {
    if (!size || base < CIUKI_W32_LOW || base >= CIUKI_W32_BUILTIN_LIMIT ||
        size > CIUKI_W32_BUILTIN_LIMIT - base || w->ranges == ARRAY_SIZE(w->range)) {
        w->sample.missed++;
        return;
    }
    unsigned n = w->ranges++;
    w->range[n].base = base;
    w->range[n].size = size;
    w->range[n].kind = kind;
    for (uint32_t va = PAGE_ALIGN_DOWN(base); va < base + size; va += PAGE_SIZE) {
        if (w->pages == READ_PAGES) { w->sample.missed++; break; }
        unsigned j = 0;
        while (j < w->pages && w->page[j].va != va) j++;
        if (j != w->pages) continue;
        w->page[j].va = va;
        w->page[j].touched = false;
        w->pages++;
    }
}

/* Read only the metadata needed to locate the ranges. The application
 * owns its address space, so even the list links are untrusted. A damaged
 * chain cannot select an arbitrary image or enlarge a header beyond it. */
static bool loader_private(const struct uaddr *u, uint32_t va, uint32_t size) {
    const struct ua_extent *e = ua_find(u,va);
    return e && e->kind == UA_W32 && e->w32_type == W32_MEM_PRIVATE &&
        e->w32_state == W32_MEM_COMMIT && !(e->prot & PROT_EXEC) &&
        (e->prot & PROT_READ) && size <= e->end - va;
}
/* The i386 PEB points at the loader's critical section in ntdll data.
 * The UP return path has interrupts disabled through the walk and arm.
 * Never enter the lock or fault in a missing owner word. */
static bool loader_can_sample(const struct proc_thread *t, uint32_t ntdll) {
    const struct process *p = t->process;
    const struct uaddr *u = p->memory;
    uint32_t lock, owner;
    if (!loader_private(u,p->w32_peb,0x210) ||
        ua_user_read_resident(u,&lock,p->w32_peb+0xa0,4) || (lock & 3))
        return false;
    const struct ua_extent *e = ua_find(u,lock);
    if (!e || e->kind != UA_W32 || e->w32_state != W32_MEM_COMMIT ||
        (e->w32_type != W32_MEM_PRIVATE &&
         (e->w32_type != W32_MEM_IMAGE || e->w32_allocation != ntdll)) ||
        (e->prot & PROT_EXEC) || e->end-lock < 0x10 ||
        ua_user_read_resident(u,&owner,lock+0x0c,4))
        return false;
    return !owner || owner == t->tid;
}
static void loader_ranges(struct loader_window *w, struct process *p) {
    struct uaddr *u = p->memory;
    w->pages = w->ranges = 0;
    uint32_t ldr, next;
    loader_range(w,p->w32_peb,0x210,READ_PEB);
    if (ua_user_read_resident(u,&ldr,p->w32_peb+12,4) || !loader_private(u,ldr,0x28) ||
        ua_user_read_resident(u,&next,ldr+12,4)) { w->sample.missed++; return; }
    loader_range(w,ldr,0x28,READ_LDR);
    uint32_t prev = ldr + 12;
    for (unsigned i = 0; next != ldr + 12; i++) {
        uint32_t links[2], base, bytes;
        if (i == READ_MODULES || !loader_private(u,next,0x50) ||
            ua_user_read_resident(u,links,next,8) || links[1] != prev ||
            ua_user_read_resident(u,&base,next+0x18,4) ||
            ua_user_read_resident(u,&bytes,next+0x20,4)) { w->sample.missed++; break; }
        prev = next;
        next = links[0];
        const struct ua_extent *e = ua_find(u,base);
        if (!e || e->kind != UA_W32 || e->w32_type != W32_MEM_IMAGE ||
            e->w32_allocation != base || bytes < 88 || base >= CIUKI_W32_BUILTIN_LIMIT ||
            bytes > CIUKI_W32_BUILTIN_LIMIT - base) { w->sample.missed++; continue; }
        loader_range(w,prev,0x50,base == w->ntdll ? READ_NTDLL_ENTRY : READ_ENTRY);
        uint32_t nt, sizes[2];
        if ((e->prot & PROT_EXEC) || e->end-base < 88 ||
            ua_user_read_resident(u,&nt,base+60,4) || nt < 64 || nt > bytes-88 || nt > e->end-base-88 ||
            ua_user_read_resident(u,sizes,base+nt+80,8) || sizes[0] != bytes ||
            sizes[1] < nt+88 || sizes[1] > bytes || sizes[1] > e->end-base) {
            w->sample.missed++;
            continue;
        }
        loader_range(w,base,sizes[1],base == w->ntdll ? READ_NTDLL_HEADERS : READ_HEADERS);
    }
}

/* No trap flag or debug registers. On UP the only interval with U/S
 * masked is from the final IF-clear return to the next ring-3 trap. Drop
 * every mask there, even on an unrelated IRQ or syscall. A restarted
 * instruction must never fault on the same sampled page again. */
static void loader_arm(struct loader_window *w, struct proc_thread *t) {
    if ((uint32_t)g_ticks - w->tick >= 32 || w->faults >= READ_HITS ||
        (!w->retry && w->intervals >= READ_INTERVALS)) {
        w->sample.missed++;
        t->task->w32_loader_reads = false;
        return;
    }
    /* A retry can follow a scheduling point. Discard its saved ranges if
     * the list may be changing, even when no new walk was due. */
    if (!loader_can_sample(t,w->ntdll)) {
        w->pages = w->ranges = 0;
        w->retry = false;
        w->intervals++;
        w->sample.missed++;
        return;
    }
    if (!w->retry) {
        loader_ranges(w,t->process);
        w->intervals++;
    }
    w->retry = false;
    for (unsigned i = 0; i < w->pages; i++) {
        if (w->page[i].touched) continue;
        w->page[i].token = ua_sample_page(t->process->memory,w->page[i].va,0);
        if (!w->page[i].token) {
            w->page[i].touched = true;
            w->sample.missed++;
        }
    }
}

static bool loader_restore(struct loader_window *w, struct proc_thread *t,
                           const struct trap_frame *tf, uint32_t address) {
    bool sampled = false;
    for (unsigned i = 0; i < w->pages; i++) {
        uint32_t va = w->page[i].va, token = w->page[i].token;
        if (!token) continue;
        w->page[i].token = 0;
        if (!ua_sample_page(t->process->memory,va,token)) continue;
        if (tf->vector == 14 && (tf->err & 13) == 5 && PAGE_ALIGN_DOWN(address) == va) {
            w->page[i].touched = true;
            sampled = true;
        }
    }
    if (!sampled) return false;
    w->faults++;
    w->retry = true;
    /* On pre-NX x86, instruction fetch can look like a data read. Exclude
     * the executing instruction and any continuation on the next page. */
    if (tf->err == 5 && address - tf->eip >= 15 && w->sample.count < READ_HITS) {
        for (unsigned i = 0; i < w->ranges; i++) {
            uint32_t offset = address - w->range[i].base;
            if (offset >= w->range[i].size) continue;
            unsigned n = w->sample.count++;
            w->sample.hits[n].kind = w->range[i].kind;
            w->sample.hits[n].offset = offset;
            return true;
        }
    }
    /* A write or an unrelated access to another object on the same page
     * consumed that sample. Do not retain its offset. */
    w->sample.missed++;
    return true;
}
#endif
