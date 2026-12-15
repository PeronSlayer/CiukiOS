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

/* The resident syscall must never accept BEGIN, END, checkpoint, clock or
 * arbitrary import records. The record validator checks token padding. */
static bool heap_boundary(const struct ciuki_w32_trace *r) {
    const uint32_t *v = r->value;
    bool before = r->event == CIUKI_W32_TRACE_ENTER;
    if (r->id || (!before && r->event != CIUKI_W32_TRACE_LEAVE) ||
        memcmp(r->module,"kernel32.dll",sizeof("kernel32.dll")) ||
        v[12] != 1 || v[13] != before || (before && v[7])) return false;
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

/* Capture before a mutation and at successful allocation, never by treating
 * the requested size as a readable application buffer. The extra eight
 * bytes before the header are requested only at a free/realloc boundary. */
static void heap_sample(struct process *p, struct ciuki_w32_trace *r) {
    uint32_t *v = r->value, heap = v[0], peb = v[11];
    bool before = r->event == CIUKI_W32_TRACE_ENTER;
    bool freeing = r->symbol[4] == 'F';
    uint32_t ptr = before || freeing || r->symbol[4] == 'S' ? v[2] : v[7];
    v[5] = v[8] = 0;
    v[6] = ptr;
    memset(v + 14,0,8 * sizeof(*v));
    if (ptr >= 16 && before && !ua_user_read_resident(p->memory,v + 14,ptr - 16,16))
        v[5] |= HEAP_PREFIX;
    else if (!before && ptr >= 8 && !ua_user_read_resident(p->memory,v + 16,ptr - 8,8))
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

/* An older block can predate our retained index. For a failed, aligned
 * request, distinguish inaccessible memory from a plausible i386 header
 * at size-8. Do not publish untyped memory or assume this is a pointer. */
static void heap_candidate(struct process *p, uint32_t *v, uint32_t bytes) {
    if (bytes < 0x10000 || (bytes & 7)) return;
    uint32_t header[2];
    v[6] = bytes;
    if (ua_user_read_resident(p->memory,header,bytes - 8,sizeof(header))) return;
    v[5] |= HEAP_PROBED;
    uint32_t units = header[0] & 0xffff, tail = header[0] >> 16;
    uint32_t type = (header[1] >> 16) & 255, flags = header[1] >> 24;
    if ((type == 'u' && !(flags & 5) && units >= 3 && tail <= units * 8 - 8) ||
        (type == 'F' && (flags == 1 || flags == 0x81) && (tail || units >= 3))) {
        v[5] |= HEAP_PLAUSIBLE;
        v[16] = header[0];
        v[17] = header[1];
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
            heap_candidate(p,v,bytes);
            heap_compare(h,v,bytes,&m);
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
