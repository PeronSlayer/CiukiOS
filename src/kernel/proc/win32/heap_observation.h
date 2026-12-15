/* Private data for the secdrv diagnostic window. No heap operation, user
 * write, allocation, page-in or log call occurs on the observation path.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef W32_HEAP_OBSERVATION_H
#define W32_HEAP_OBSERVATION_H

/* Keep a short cross-checkpoint index of observed results. It cannot certify
 * liveness: direct RTL calls, missed records and reuse can change a block. */
#define HEAP_HISTORY 128u
struct heap_result {
    uint32_t heap, ptr, bytes, seq, released;
    uint32_t header[2], links[2];
};
struct heap_history {
    struct heap_result blocks[HEAP_HISTORY];
    uint32_t next, focus;
    bool wrapped;
};
struct heap_match {
    uint32_t seq, ptr, bytes, released, address, word;
};

/* Private extension of a named, entry-only HeapAlloc import. An ordinary
 * import has no register extension marker. The resident syscall must never
 * admit arbitrary imports, checkpoints or clocks. Token padding is checked
 * by the record validator. */
static bool heap_boundary(const struct ciuki_w32_trace *r) {
    const uint32_t *v = r->value;
    bool before = r->event == CIUKI_W32_TRACE_ENTER;
    if ((!before && r->event != CIUKI_W32_TRACE_LEAVE) ||
        memcmp(r->module,"kernel32.dll",sizeof("kernel32.dll")) ||
        v[12] != 1 || v[13] != before || (before && v[7])) return false;
    if (r->id) return before && !memcmp(r->symbol,"HeapAlloc",sizeof("HeapAlloc")) &&
        v[2] >= CIUKI_W32_LOW && !v[3] && v[4] == 7 && !v[8] && v[21] == 1;
    if (!memcmp(r->symbol,"HeapReAlloc",sizeof("HeapReAlloc"))) return v[4] == 15;
    if (v[4] != 7 || v[3]) return false;
    return !memcmp(r->symbol,"HeapFree",sizeof("HeapFree")) ||
           (!before && (!memcmp(r->symbol,"HeapAlloc",sizeof("HeapAlloc")) ||
                        !memcmp(r->symbol,"HeapSize",sizeof("HeapSize"))));
}
bool w32_heap_observation(const struct ciuki_w32_diagnostic *a) {
    if (a->kind != CIUKI_W32_DIAG_TRACE) return false;
    struct ciuki_w32_trace r;
    memcpy(&r,a->payload,sizeof(r));
    return heap_boundary(&r);
}

enum { HEAP_PREFIX = 1, HEAP_FLAGS = 2, HEAP_PROCESS = 4, HEAP_GLOBAL = 8,
       HEAP_LINKS = 16, HEAP_HISTORY_WRAPPED = 32,
       HEAP_PROBED = 64, HEAP_PLAUSIBLE = 128 };

/* Wine 10.0 ntdll/heap.c, struct block on i386. The preceding eight
 * bytes can still belong to an adjacent live allocation. Only publish
 * recognized metadata, including on an unsuccessful mutation. */
static unsigned heap_header(struct process *p, uint32_t ptr, uint32_t *out, bool freed) {
    uint32_t words[2];
    if (ptr < CIUKI_W32_LOW + 8 || (ptr & 7) ||
        ua_user_read_resident(p->memory,words,ptr - 8,sizeof(words))) return 0;
    uint32_t units = words[0] & 0xffff, tail = words[0] >> 16;
    uint32_t type = (words[1] >> 16) & 255, flags = words[1] >> 24;
    if (freed) {
        if (type != 'F' || (flags != 1 && flags != 0x81) || (!tail && units < 3)) return HEAP_PROBED;
    } else if (type == 'u') {
        if ((flags & 5) || units < 3 || tail > units * 8 - 8) return HEAP_PROBED;
    } else if (type != 'L' || (flags & 0x87) != 4 || units || tail) return HEAP_PROBED;
    out[0] = words[0];
    out[1] = words[1];
    return HEAP_PROBED | HEAP_PLAUSIBLE;
}

static void heap_sample(struct process *p, struct ciuki_w32_trace *r) {
    uint32_t *v = r->value, heap = v[0], peb = v[11];
    bool before = r->event == CIUKI_W32_TRACE_ENTER;
    bool freeing = r->symbol[4] == 'F';
    uint32_t ptr = before || freeing || r->symbol[4] == 'S' ? v[2] : v[7];
    v[5] = v[8] = 0;
    v[6] = ptr;
    memset(v + 14,0,8 * sizeof(*v));
    bool failed = !before && (r->symbol[4] == 'S' ? v[7] == UINT32_MAX : !v[7]);
    if (!failed && (heap_header(p,ptr,v + 16,freeing && !before) & HEAP_PLAUSIBLE))
        v[5] |= HEAP_PREFIX;
    if (heap && heap <= UINT32_MAX - 20 && !ua_user_read_resident(p->memory,v + 18,heap + 12,8))
        v[5] |= HEAP_FLAGS;
    if (peb && peb <= UINT32_MAX - 0x6c) {
        if (!ua_user_read_resident(p->memory,v + 20,peb + 0x18,4)) v[5] |= HEAP_PROCESS;
        if (!ua_user_read_resident(p->memory,v + 21,peb + 0x68,4)) v[5] |= HEAP_GLOBAL;
    }
}

static struct heap_result *heap_recent(struct heap_history *h, unsigned age) {
    return &h->blocks[(h->next + HEAP_HISTORY - 1 - age) % HEAP_HISTORY];
}

/* Private storage parallel to the heap tail. Ordinary trace chunks never
 * pay for these bytes. Only the frozen owner of a slot can emit its site. */
struct heap_site {
    uint32_t live_seq, depth, returns[4], bytes, code[16];
};

static const struct ua_extent *heap_image_pc(const struct uaddr *u, uint32_t pc) {
    if (pc <= CIUKI_W32_LOW || pc > CIUKI_W32_BUILTIN_LIMIT) return NULL;
    const struct ua_extent *e = ua_find(u,pc - 1);
    if (!e || e->kind != UA_W32 || e->w32_type != W32_MEM_IMAGE ||
        e->w32_state != W32_MEM_COMMIT || !(e->prot & PROT_EXEC)) return NULL;
    return e;
}

/* Page execute permission alone also admits executable data and heap pages.
 * Require a PE32 code section, and clip to both its bounds and the current
 * executable extent. A missing header or a cold page is never faulted in. */
static void lookup_header(struct process *p,uint32_t v[22]);
static void heap_call_code(struct process *p, uint32_t pc, struct heap_site *site) {
    const struct ua_extent *e = heap_image_pc(p->memory,pc);
    if (!e) return;
    uint32_t base = e->w32_allocation, h[22] = {0};
    h[7] = base;
    lookup_header(p,h);
    if (h[3] != 5 || h[18] > 96 || h[16] > CIUKI_W32_BUILTIN_LIMIT - base ||
        h[17] > h[16] || h[14] > h[17] || h[17] - h[14] < 24 + h[4] + 40 * h[18] ||
        pc <= base || pc - base > h[16]) return;
    uint32_t table = base + h[14] + 24 + h[4];
    for (unsigned i=0; i<h[18]; i++) {
        uint32_t section[10];
        if (ua_user_read_resident(p->memory,section,table + i*40,sizeof(section))) return;
        uint32_t rva = section[3], span = section[2] ? section[2] : section[4];
        if (pc - base <= rva || pc - base - rva > span) continue;
        /* CNT_CODE and MEM_EXECUTE, neither initialized nor uninitialized data. */
        if ((section[9] & 0x200000e0) != 0x20000020 || rva < h[17] || span > h[16] - rva) return;
        uint32_t start = base + rva;
        if (start < e->base) start = e->base;
        if (pc - start > sizeof(site->code)) start = pc - sizeof(site->code);
        if (ua_user_read_resident(p->memory,site->code,start,pc - start)) {
            /* A cold preceding page need not discard the call itself. */
            uint32_t page = (pc - 1) & ~(PAGE_SIZE - 1);
            if (page <= start || ua_user_read_resident(p->memory,site->code,page,pc - page)) return;
            start = page;
        }
        site->bytes = pc - start;
        for (unsigned n=0; n<(site->bytes+3)/4; n++) site->code[n] = __builtin_bswap32(site->code[n]);
        return;
    }
}

static bool heap_origin(struct proc_thread *t, struct heap_history *h, const uint32_t *v,
                        struct heap_site *site) {
    for (unsigned i=0; i<HEAP_HISTORY; i++) {
        const struct heap_result *b = heap_recent(h,i);
        if (b->heap != v[0] || b->ptr != v[2]) continue;
        if (!b->released) site->live_seq = b->seq;
        break;
    }
    if (!site->live_seq && v[2] <= (CIUKI_W32_APP_LIMIT - CIUKI_W32_LOW)/2) return false;
    heap_call_code(t->process,v[10],site);
    /* A standard EBP frame stores previous EBP followed by a return PC.
     * Do not scan for frames on FPO code, switched stacks or broken links. */
    uint32_t fp = v[18], sp = v[19], top = t->stack_base + t->stack_bytes;
    if (sp < t->stack_limit || sp > top || top - sp < 16 || fp < sp + 16) return true;
    const struct uaddr *u = t->process->memory;
    while (site->depth < 4 && !(fp & 3) && fp <= top - 8) {
        uint32_t pair[2];
        if (ua_user_read_resident(u,pair,fp,sizeof(pair)) || !heap_image_pc(u,pair[1])) break;
        site->returns[site->depth++] = pair[1];
        if (pair[0] < fp + 8) break;
        fp = pair[0];
    }
    return true;
}

/* Compare a failed request with the newest observed extent and with exact
 * DWORDs from actual headers, normal free-list links and XP fields. Report
 * the address and word separately from the extent. Equality is not proof of
 * a load. An unsuccessful allocation never inserts a fabricated pointer. */
static void heap_compare(struct heap_history *h, uint32_t *v, uint32_t bytes, struct heap_match *m) {
    if (bytes < 0x10000) return;
    h->focus = v[0];
    const uint32_t fields[] = {v[0]+12, v[0]+16, v[11]+0x18, v[11]+0x68};
    const unsigned masks[] = {HEAP_FLAGS,HEAP_FLAGS,HEAP_PROCESS,HEAP_GLOBAL};
    for (unsigned i=0; i<4; i++) {
        if ((v[5] & masks[i]) && v[18+i] == bytes) {
            m->address = fields[i];
            m->word = v[18+i];
            break;
        }
    }
    for (unsigned i=0; i<HEAP_HISTORY; i++) {
        const struct heap_result *b = heap_recent(h,i);
        if (!b->ptr || b->heap != v[0]) continue;
        if (!m->ptr && (bytes == b->ptr || (bytes > b->ptr && bytes - b->ptr < b->bytes))) {
            m->seq = b->seq;
            m->ptr = b->ptr;
            m->bytes = b->bytes;
            m->released = b->released;
        }
        for (unsigned j=0; !m->address && j<2; j++) {
            if (b->header[j] == bytes) {
                m->address = b->ptr - 8 + j*4;
                m->word = b->header[j];
            } else if (b->links[j] == bytes) {
                m->address = b->ptr + j*4;
                m->word = b->links[j];
            }
        }
        if (m->address && m->ptr) break;
    }
}

/* Called on the UP kernel's nonscheduling path, before the ring publication
 * critical section. No links are followed. A successful free can return an
 * entire region, coalesce, or leave LFH data untouched. Only sample a pair
 * of links under a resident, ordinary Wine 'F'/FREE header. Keep them private
 * for comparisons. Never emit arbitrary words from the application payload. */
static struct heap_match heap_observe(struct process *p, struct heap_history *h,
                                      struct ciuki_w32_trace *r, uint32_t seq) {
    struct heap_match m = {0};
    uint32_t *v = r->value;
    heap_sample(p,r);
    if (h->wrapped) v[5] |= HEAP_HISTORY_WRAPPED;
    if (r->event == CIUKI_W32_TRACE_ENTER || r->symbol[4] == 'S') return m;
    bool freeing = r->symbol[4] == 'F', resize = r->symbol[4] == 'R';
    uint32_t bytes = resize ? v[3] : v[2];
    if (!v[7]) {
        if (!freeing) {
            heap_compare(h,v,bytes,&m);
            /* Even a convincing tag inside a live payload is not a header.
             * Never probe a failed size without a matching allocation base. */
            if (m.ptr && m.ptr == bytes) {
                v[6] = bytes;
                v[5] |= heap_header(p,bytes,v + 16,m.released != 0);
            }
        }
        return m;
    }
    if ((freeing || resize) && v[2]) {
        for (unsigned i=0; i<HEAP_HISTORY; i++) {
            struct heap_result *b = heap_recent(h,i);
            if (b->ptr != v[2] || b->heap != v[0]) continue;
            if (b->released) break;
            b->released = seq;
            if (freeing && (v[5] & HEAP_PREFIX) && (v[17] >> 16) == 0x0146 &&
                b->ptr <= UINT32_MAX-8 && !ua_user_read_resident(p->memory,b->links,b->ptr,8))
                v[5] |= HEAP_LINKS;
            break;
        }
    }
    if (!freeing) {
        struct heap_result *b = &h->blocks[h->next];
        if (b->ptr) h->wrapped = true;
        *b = (struct heap_result){.heap=v[0],.ptr=v[7],.bytes=bytes,.seq=seq,.header={v[16],v[17]}};
        h->next = (h->next + 1) % HEAP_HISTORY;
    }
    return m;
}
#endif
