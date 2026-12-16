/* Bounded metadata reads for the protected-process trace. This private state
 * lives in the preallocated ring. Only the result can reach the logger.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LOADER_READS_H
#define CIUKI_LOADER_READS_H

enum { READ_PEB, READ_LDR, READ_ENTRY, READ_NTDLL_ENTRY, READ_HEADERS, READ_NTDLL_HEADERS,
       READ_DOS, READ_NT, READ_SECTION, READ_EXPORT, READ_EAT, READ_NAMES, READ_ORDINALS,
       READ_NAME, READ_DLL_NAME };
enum { READ_MODULES = 64, READ_PAGES = 160, READ_HITS = 2048, READ_INTERVALS = 256,
       READ_FAULTS = 8192, READ_TICKS = 256, READ_TF = 0x100, READ_EXPORT_LIMIT = 65536 };
struct loader_hit { uint16_t kind, index; uint32_t offset; };
struct loader_result {
    uint32_t tid, start, failure, count, missed, excluded;
    struct loader_hit hits[READ_HITS];
};
struct loader_pe {
    uint32_t nt, sections, count, directory, bytes, functions, names, eat, pointers, ordinals, dll;
};
struct loader_window {
    struct loader_result sample;
    struct loader_pe pe;
    uint32_t ntdll, tick, intervals, faults, ranges, pages, retry_pc, rep_count;
    bool retry, pending, stepping;
    struct { uint32_t base, size, kind; } range[3 + 2 * READ_MODULES];
    struct { uint32_t va, token; bool touched, unavailable, exports; } page[READ_PAGES];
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
        w->page[j].touched = w->page[j].unavailable = false;
        w->page[j].exports = kind == READ_EXPORT;
        w->pages++;
    }
}
/* The builtin link checks for a page-aligned directory containing all
 * three tables. Check the user view again before following even one RVA.
 * The parser never needs to copy the name strings or read an EAT value. */
static bool loader_table(const struct loader_pe *pe, uint32_t rva, uint32_t bytes) {
    return rva >= pe->directory + 40 && bytes <= pe->bytes &&
           rva - pe->directory <= pe->bytes - bytes;
}
static bool loader_pe_ranges(struct loader_window *w, struct uaddr *u, uint32_t nt,
                             uint32_t headers, uint32_t bytes) {
    uint32_t base = w->ntdll, dir[2], fields[7];
    struct loader_pe *pe = &w->pe;
    uint16_t count, optional;
    if (ua_user_read_resident(u,&count,base+nt+6,2) ||
        ua_user_read_resident(u,&optional,base+nt+20,2) || optional < 104 ||
        nt + 24 + optional > headers || count > (headers-nt-24-optional)/40) return false;
    pe->nt = nt;
    pe->sections = nt + 24 + optional;
    pe->count = count;
    if (ua_user_read_resident(u,dir,base+nt+120,8)) return false;
    if (!dir[0] && !dir[1]) return true;
    if (base != CIUKI_W32_NT_GATE - PAGE_SIZE || dir[0] < headers || (dir[0] & (PAGE_SIZE-1)) ||
        dir[1] < 40 || dir[1] > READ_EXPORT_LIMIT || dir[1] > bytes || dir[0] > bytes-dir[1])
        return false;
    const struct ua_extent *e = ua_find(u,base+dir[0]);
    if (!e || e->kind != UA_W32 || e->w32_type != W32_MEM_IMAGE || e->w32_allocation != base ||
        e->end-(base+dir[0]) < dir[1] || (e->prot & PROT_WRITE) ||
        (e->w32_protect & W32_PAGE_GUARD) ||
        ua_user_read_resident(u,fields,base+dir[0]+12,sizeof(fields))) return false;
    pe->directory = dir[0];
    pe->bytes = dir[1];
    pe->dll = fields[0];
    pe->functions = fields[2];
    pe->names = fields[3];
    pe->eat = fields[4];
    pe->pointers = fields[5];
    pe->ordinals = fields[6];
    if (!pe->names || pe->names > 2048 || pe->names > pe->functions || pe->functions > READ_EXPORT_LIMIT/4 ||
        !loader_table(pe,pe->eat,4*pe->functions) || !loader_table(pe,pe->pointers,4*pe->names) ||
        !loader_table(pe,pe->ordinals,2*pe->names) || !loader_table(pe,pe->dll,1)) return false;
    loader_range(w,base+pe->directory,pe->bytes,READ_EXPORT);
    return true;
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
    w->pe = (struct loader_pe){0};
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
        if (base == w->ntdll && !loader_pe_ranges(w,u,nt,sizes[1],bytes))
            w->sample.missed++;
    }
}

/* One record per distinct starting address. For arrays store the element
 * number and byte within it. The pointer table is lexically sorted but
 * lld stores the strings in ordinal order. Find the nearest preceding
 * string RVA in bounded resident chunks. Never read string content. */
static bool loader_describe(const struct loader_window *w, struct uaddr *u, struct loader_hit *h) {
    const struct loader_pe *p = &w->pe;
    uint32_t off = h->offset;
    if (h->kind == READ_NTDLL_HEADERS) {
        if (off < 64) h->kind = READ_DOS;
        else if (p->nt && off >= p->nt && off < p->sections) {
            h->kind = READ_NT;
            h->offset -= p->nt;
        } else if (off - p->sections < p->count * 40) {
            h->kind = READ_SECTION;
            h->index = (off - p->sections) / 40;
            h->offset = (off - p->sections) % 40;
        }
    }
    if (h->kind != READ_EXPORT || off < 40) return true;
    uint32_t rva = p->directory + off;
    if (rva - p->eat < 4*p->functions) {
        h->kind = READ_EAT;
        off = rva - p->eat;
    } else if (rva - p->pointers < 4*p->names) {
        h->kind = READ_NAMES;
        off = rva - p->pointers;
    } else if (rva - p->ordinals < 2*p->names) {
        h->kind = READ_ORDINALS;
        off = rva - p->ordinals;
    } else if (rva - p->dll < sizeof("ntdll.dll")) {
        h->kind = READ_DLL_NAME;
        h->offset = rva - p->dll;
        return true;
    } else {
        uint32_t chunk[64], start = 0;
        for (unsigned i = 0; i < p->names; i += ARRAY_SIZE(chunk)) {
            unsigned n = p->names - i;
            if (n > ARRAY_SIZE(chunk)) n = ARRAY_SIZE(chunk);
            if (ua_user_read_resident(u,chunk,w->ntdll+p->pointers+i*4,n*4)) return false;
            for (unsigned j = 0; j < n; j++) {
                uint32_t name = chunk[j];
                if (!loader_table(p,name,1)) return false;
                if (name > start && name <= rva) {
                    start = name;
                    h->kind = READ_NAME;
                    h->index = i + j;
                    h->offset = rva - start;
                }
            }
        }
        return true;
    }
    unsigned width = h->kind == READ_ORDINALS ? 2 : 4;
    h->index = off / width;
    h->offset = off % width;
    return true;
}

static const struct loader_hit *loader_record(struct loader_window *w, struct uaddr *u, uint32_t address) {
    for (unsigned i = 0; i < w->ranges; i++) {
        uint32_t offset = address - w->range[i].base;
        if (offset >= w->range[i].size) continue;
        struct loader_hit h = {.kind=w->range[i].kind,.offset=offset};
        if (!loader_describe(w,u,&h)) { w->sample.missed++; return NULL; }
        for (unsigned j = 0; j < w->sample.count; j++) {
            const struct loader_hit *old = &w->sample.hits[j];
            if (old->kind == h.kind && old->index == h.index && old->offset == h.offset) return old;
        }
        if (w->sample.count == READ_HITS) { w->sample.missed++; return NULL; }
        struct loader_hit *hit = &w->sample.hits[w->sample.count++];
        *hit = h;
        return hit;
    }
    w->sample.excluded++;
    return NULL;
}

/* Only admit operations that preserve TF and allow a step after the
 * instruction. POPFD/IRETD can supply their own TF even when it was clear
 * at the fault (Intel SDM vol. 3B, Single-Step Exception Condition).
 * Decode resident prefixes and opcodes only, never operand contents. */
struct loader_op { unsigned cmps_width; bool rep; };
static bool loader_step_safe(const struct uaddr *u, const struct trap_frame *tf,
                             struct loader_op *decoded) {
    bool word = false;
    *decoded = (struct loader_op){0};
    if (tf->cs != SEL_UCODE) return false;
    for (unsigned i = 0; i < 15; i++) {
        uint8_t op;
        if (ua_user_read_resident(u,&op,tf->eip+i,1)) return false;
        if (op == 0x66 && !word) { word = true; continue; }
        if ((op == 0xf2 || op == 0xf3) && !decoded->rep) { decoded->rep = true; continue; }
        if (op == 0xa6 || op == 0xa7) decoded->cmps_width = op == 0xa6 ? 1 : word ? 2 : 4;
        if (decoded->cmps_width || op == 0xa4 || op == 0xa5 || op == 0xac || op == 0xad ||
            op == 0xae || op == 0xaf) /* CMPS, MOVS, LODS and SCAS */
            return !decoded->rep || tf->ecx;
        if (decoded->rep) return false;
        if (op == 0x0f) {
            if (++i == 15 || ua_user_read_resident(u,&op,tf->eip+i,1)) return false;
            return op == 0xb6 || op == 0xb7 || op == 0xbe || op == 0xbf; /* MOVZX/SX */
        }
        return op == 0x8a || op == 0x8b || op == 0xa0 || op == 0xa1 || /* MOV */
               op == 0x84 || op == 0x85 || (op >= 0x80 && op <= 0x83) ||
               (op < 0x40 && (op & 7) <= 3); /* TEST and ALU including CMP */
    }
    return false;
}

/* CR2 identifies the sole source of a scalar read. CMPS can also read
 * another address on the same page without a second fault. */
static bool loader_operands(struct loader_window *w, struct uaddr *u, const struct trap_frame *tf,
                            uint32_t address) {
    const struct loader_hit *first = loader_record(w,u,address);
    struct loader_op op;
    if (!loader_step_safe(u,tf,&op)) return false;
    if (op.cmps_width) {
        /* PUSH of a segment selector can leave the upper half untouched. */
        if ((uint16_t)tf->ds != SEL_UDATA || (uint16_t)tf->es != SEL_UDATA ||
            (address != tf->esi && address != tf->edi) ||
            (tf->esi & (PAGE_SIZE-1)) > PAGE_SIZE-op.cmps_width ||
            (tf->edi & (PAGE_SIZE-1)) > PAGE_SIZE-op.cmps_width) return false;
        uint32_t other = address == tf->esi ? tf->edi : tf->esi;
        if (other != address && PAGE_ALIGN_DOWN(other) == PAGE_ALIGN_DOWN(address)) {
            const struct loader_hit *second = loader_record(w,u,other);
            /* The same offset in two ordinary LDR entries can collapse
             * to one anonymous tuple. The CMPS itself is safe to step. */
            if (first && first == second) w->sample.missed++;
        }
    }
    w->rep_count = op.rep ? tf->ecx : 0;
    return true;
}

/* U/S is masked only from the last IF-clear return to the next user
 * trap on this UP kernel. Leave all pages touched by one instruction
 * accessible until it retires. Borrow TF for that retry only, at the
 * last return after signal handling, and never take over a guest step. */
static void loader_arm(struct loader_window *w, struct proc_thread *t, struct trap_frame *tf) {
    if ((uint32_t)g_ticks - w->tick >= READ_TICKS || w->faults >= READ_FAULTS ||
        (!w->retry && w->intervals >= READ_INTERVALS)) {
        w->sample.missed++;
        t->task->w32_loader_reads = false;
        return;
    }
    if ((tf->eflags & READ_TF) || !loader_can_sample(t,w->ntdll)) {
        w->pages = w->ranges = 0;
        w->pending = w->retry = false;
        w->intervals++;
        w->sample.missed++;
        return;
    }
    if (!w->retry) {
        loader_ranges(w,t->process);
        w->intervals++;
    }
    w->retry = false;
    if (w->pending) {
        w->pending = false;
        /* Suspension before this final return can change code at the same PC. */
        struct loader_op op;
        if (tf->eip != w->retry_pc || !loader_step_safe(t->process->memory,tf,&op) ||
            (op.rep ? tf->ecx : 0) != w->rep_count) {
            w->sample.missed++;
            return;
        }
        w->stepping = true;
        tf->eflags |= READ_TF;
    }
    for (unsigned i = 0; i < w->pages; i++) {
        if (w->page[i].touched || w->page[i].unavailable) continue;
        uint32_t va = w->page[i].va;
        w->page[i].token = w->page[i].exports ? ua_sample_export_page(t->process->memory,va) :
                                                ua_sample_page(t->process->memory,va,0);
        if (!w->page[i].token) {
            w->page[i].unavailable = true;
            w->sample.missed++;
        }
    }
}

static bool loader_restore(struct loader_window *w, struct proc_thread *t,
                           struct trap_frame *tf, uint32_t address) {
    bool stepping = w->stepping, sampled = false;
    if (stepping) {
        w->stepping = false;
        tf->eflags &= ~READ_TF;
        /* Never infer extra iterations from the original REP count.
         * A grouped or interrupted step may have hidden other offsets. */
        if (w->rep_count && (tf->vector != 1 || tf->ecx != w->rep_count - 1))
            w->sample.missed++;
        w->rep_count = 0;
    }
    for (unsigned i = 0; i < w->pages; i++) {
        uint32_t va = w->page[i].va, token = w->page[i].token;
        if (!token) continue;
        w->page[i].token = 0;
        if (!ua_sample_page(t->process->memory,va,token)) { w->sample.missed++; continue; }
        if (tf->vector == 14 && (tf->err & 13) == 5 && PAGE_ALIGN_DOWN(address) == va) {
            w->page[i].touched = true;
            sampled = true;
        }
    }
    if (stepping && tf->vector == 1) {
        /* Win32 has no hardware debug register authority (context.c).
         * A user TF set before the fault prevented the arm above.
         * Leaving any metadata page open after a scalar load would also
         * hide a later multi-source instruction on that page. */
        for (unsigned i = 0; i < w->pages; i++) w->page[i].touched = false;
        w->retry = true;
        return true;
    }
    if (!sampled) return false;
    w->faults++;
    w->retry = true;
    /* Pre-NX x86 can report an instruction fetch as a read. */
    if (tf->err == 5 && address - tf->eip >= 15) {
        w->pending = loader_operands(w,t->process->memory,tf,address);
        if (w->pending) w->retry_pc = tf->eip;
        else w->sample.missed++; /* Leave the touched page open until the next event. */
    } else {
        /* Excluded writes/fetches retry without TF. We cannot account for
         * subsequent operands until the next kernel entry. */
        w->sample.excluded++;
        w->sample.missed++;
    }
    return true;
}
#endif
