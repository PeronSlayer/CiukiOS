/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt): the LDT and RUN backends of the Win16 host runtime.
 *
 * Real: one W32_LDT (10Fh) or W32_WIN16 (110h) record per call through the
 * CIUKI_SYS_W32 gate, filled as records.c validates them (version 1, the
 * record's size, outputs zero on input). Mock: the kernel's P1 state machine
 * (proc/win32/win16.c) re-stated over an emulated linear space, with the
 * same validator (desc16.h), the same lowest-free-run allocation and the
 * same error values, so selector-manager tests run identically on both;
 * tests/host/win32/win16_ldt_diff_test.c compares the two on random
 * operation sequences. */
#include "rt16.h"

/* ---- real backends ---- */
static uint32_t ldt_call(void *cookie, uint32_t action, uint32_t selector, uint32_t count,
                         uint32_t low, uint32_t high, struct ciuki_w32_ldt_args *out)
{
    const struct w16_gate *g = cookie;
    struct ciuki_w32_ldt_args a;
    w16_zero(&a, sizeof a);
    a.header.version = 1; a.header.size = sizeof a; a.header.operation = W32_LDT;
    a.action = action; a.selector = selector; a.count = count; a.low = low; a.high = high;
    uint32_t status = g->gate(W16_SYS_W32, (uintptr_t)&a, sizeof a, 0);
    if (out) *out = a;
    if (status == W16_STATUS_ACCESS_DENIED) return W16_ERROR_ACCESS_DENIED;
    if (status && !a.error) return W16_ERROR_INVALID_PARAMETER; /* refused record */
    return a.error;
}
static uint32_t real_create(void *c, uint32_t capacity) { return ldt_call(c, W32_LDT_CREATE, 0, capacity, 0, 0, 0); }
static uint32_t real_alloc(void *c, uint32_t count, uint16_t *first)
{
    struct ciuki_w32_ldt_args a;
    uint32_t e = ldt_call(c, W32_LDT_ALLOC, 0, count, 0, 0, &a);
    if (!e) *first = (uint16_t)a.selector;
    return e;
}
static uint32_t real_release(void *c, uint16_t first, uint32_t count) { return ldt_call(c, W32_LDT_FREE, first, count, 0, 0, 0); }
static uint32_t real_set(void *c, uint16_t sel, uint32_t low, uint32_t high) { return ldt_call(c, W32_LDT_SET, sel, 0, low, high, 0); }
static uint32_t real_get(void *c, uint16_t sel, uint32_t *low, uint32_t *high)
{
    struct ciuki_w32_ldt_args a;
    uint32_t e = ldt_call(c, W32_LDT_GET, sel, 0, 0, 0, &a);
    if (!e) { *low = a.low; *high = a.high; }
    return e;
}
const struct w16_ldt_ops w16_ldt_real_ops = { real_create, real_alloc, real_release, real_set, real_get };

static uint32_t real_run(void *cookie, struct ciuki_w32_win16_args *frame)
{
    const struct w16_gate *g = cookie;
    frame->header.version = 1; frame->header.size = sizeof *frame; frame->header.operation = W32_WIN16;
    frame->header.reserved = 0;
    frame->action = W32_W16_RUN;
    frame->event = frame->vector = frame->error_code = frame->address = frame->error = 0;
    uint32_t status = g->gate(W16_SYS_W32, (uintptr_t)frame, sizeof *frame, 0);
    if (status == W16_STATUS_ACCESS_DENIED) return W16_ERROR_ACCESS_DENIED;
    if (status && !frame->error) return W16_ERROR_INVALID_PARAMETER;
    return frame->error;
}
const struct w16_run_ops w16_run_real_ops = { real_run };

/* ---- mock memory ---- */
static inline struct w16_mock *M(void *c) { return c; }
static bool page_span(uint32_t linear, uint32_t bytes, uint32_t *first, uint32_t *count)
{
    if (!bytes || linear < W16_MOCK_LINEAR_BASE || (linear & (W16_PAGE - 1u)) || (bytes & (W16_PAGE - 1u))) return false;
    uint32_t off = linear - W16_MOCK_LINEAR_BASE;
    if (off >= W16_MOCK_LINEAR_BYTES || bytes > W16_MOCK_LINEAR_BYTES - off) return false;
    *first = off / W16_PAGE; *count = bytes / W16_PAGE;
    return true;
}
static uint32_t charge(struct w16_mock *m, uint32_t bytes)
{
    m->commits++;
    if (m->fail_commit_after && m->commits == m->fail_commit_after) return W16_ERROR_NOT_ENOUGH_MEMORY;
    if (m->commit_budget && bytes > m->commit_budget - m->commit_bytes) return W16_ERROR_NOT_ENOUGH_MEMORY;
    return 0;
}
static void mark(struct w16_mock *m, uint32_t first, uint32_t count, uint8_t state)
{
    for (uint32_t i = 0; i < count; i++) {
        m->committed[first + i] = state;
        if (!state) w16_zero(m->space + (first + i) * W16_PAGE, W16_PAGE);
    }
    if (state) { m->commit_bytes += count * W16_PAGE; if (m->commit_bytes > m->commit_peak) m->commit_peak = m->commit_bytes; }
    else m->commit_bytes -= count * W16_PAGE;
}
static uint32_t mock_commit(void *c, uint32_t bytes, uint32_t *linear)
{
    struct w16_mock *m = M(c);
    uint32_t need = w16_pages(bytes) / W16_PAGE, run = 0, e;
    if (!need) return W16_ERROR_INVALID_PARAMETER;
    for (uint32_t i = m->next_fit; i < W16_MOCK_PAGES; i++) {
        run = m->committed[i] ? 0 : run + 1;
        if (run == need) {
            if ((e = charge(m, need * W16_PAGE))) return e;
            mark(m, i + 1 - need, need, 1);
            *linear = W16_MOCK_LINEAR_BASE + (i + 1 - need) * W16_PAGE;
            return 0;
        }
    }
    return W16_ERROR_NOT_ENOUGH_MEMORY;
}
static uint32_t mock_commit_at(void *c, uint32_t linear, uint32_t bytes)
{
    struct w16_mock *m = M(c);
    uint32_t first, count, e;
    if (!page_span(linear, bytes, &first, &count)) return W16_ERROR_INVALID_PARAMETER;
    for (uint32_t i = 0; i < count; i++) if (m->committed[first + i]) return W16_ERROR_INVALID_PARAMETER;
    if ((e = charge(m, bytes))) return e;
    mark(m, first, count, 1);
    return 0;
}
static uint32_t mock_release(void *c, uint32_t linear, uint32_t bytes)
{
    struct w16_mock *m = M(c);
    uint32_t first, count;
    if (!page_span(linear, w16_pages(bytes), &first, &count)) return W16_ERROR_INVALID_PARAMETER;
    for (uint32_t i = 0; i < count; i++) if (!m->committed[first + i]) return W16_ERROR_INVALID_PARAMETER;
    mark(m, first, count, 0);
    return 0;
}
static bool committed(const struct w16_mock *m, uint32_t linear, uint32_t bytes, bool write)
{
    if (!bytes || linear < W16_MOCK_LINEAR_BASE) return false;
    uint32_t off = linear - W16_MOCK_LINEAR_BASE;
    if (off >= W16_MOCK_LINEAR_BYTES || bytes > W16_MOCK_LINEAR_BYTES - off) return false;
    for (uint32_t p = off / W16_PAGE; p <= (off + bytes - 1u) / W16_PAGE; p++)
        if ((m->committed[p]!=1 && m->committed[p]!=2) || (write && m->committed[p] == 2)) return false;
    return true;
}
static uint8_t *mock_pointer(void *c, uint32_t linear, uint32_t bytes)
{
    struct w16_mock *m = M(c);
    return committed(m, linear, bytes ? bytes : 1u, false) ? m->space + (linear - W16_MOCK_LINEAR_BASE) : 0;
}
static void *mock_meta_alloc(void *c, uint32_t bytes)
{
    struct w16_mock *m = M(c);
    void *p = m->host_alloc(bytes);
    if (p) m->meta_live++;
    return p;
}
static void mock_meta_free(void *c, void *p) { struct w16_mock *m = M(c); if (p) { m->meta_live--; m->host_free(p); } }
const struct w16_memory_ops w16_mock_memory_ops = {
    mock_commit, mock_commit_at, mock_release, mock_pointer, mock_meta_alloc, mock_meta_free
};

void w16_mock_init(struct w16_mock *m, uint8_t *space, void *(*host_alloc)(uint32_t), void (*host_free)(void *))
{
    w16_zero(m, sizeof *m);
    m->space = space; m->host_alloc = host_alloc; m->host_free = host_free;
    m->next_fit = (W16_ARENA_END - W16_MOCK_LINEAR_BASE) / W16_PAGE; /* the arena only through commit_at */
}

/* ---- mock LDT: proc/win32/win16.c's rules ---- */
static bool decode(const struct w16_mock *m, uint32_t selector, uint32_t *index)
{
    if (!m->capacity || (selector & 7u) != 7u || selector > 0xffffu) return false;
    *index = selector >> 3;
    return *index < m->capacity;
}
static uint32_t mock_create(void *c, uint32_t capacity)
{
    struct w16_mock *m = M(c);
    if (m->capacity) return W32_LDT_ERROR_ALREADY_EXISTS;
    if (capacity < W32_LDT_CAPACITY_MIN || capacity > W32_LDT_CAPACITY_MAX) return W32_LDT_ERROR_INVALID_PARAMETER;
    m->capacity = capacity; m->generation = 1; m->allocated_count = 0; m->ldt_creates++;
    return 0;
}
static uint32_t mock_alloc(void *c, uint32_t count, uint16_t *first)
{
    struct w16_mock *m = M(c);
    uint32_t run = 0;
    if (!m->capacity) return W32_LDT_ERROR_INVALID_HANDLE;
    if (count < 1 || count > W32_LDT_RUN_MAX) return W32_LDT_ERROR_INVALID_PARAMETER;
    for (uint32_t i = 0; i < m->capacity; i++) {
        run = m->allocated[i] ? 0 : run + 1;
        if (run == count) {
            uint32_t f = i + 1 - count;
            for (uint32_t j = 0; j < count; j++) { m->allocated[f + j] = 1; m->ldt[f + j] = 0; }
            m->allocated_count += count;
            *first = (uint16_t)((f << 3) | 7u);
            return 0;
        }
    }
    return W32_LDT_ERROR_NO_MEMORY;
}
static uint32_t mock_free(void *c, uint16_t selector, uint32_t count)
{
    struct w16_mock *m = M(c);
    uint32_t index;
    if (count < 1 || count > W32_LDT_RUN_MAX) return W32_LDT_ERROR_INVALID_PARAMETER;
    if (!decode(m, selector, &index)) return m->capacity ? W32_LDT_ERROR_INVALID_PARAMETER : W32_LDT_ERROR_INVALID_HANDLE;
    if (count > m->capacity - index) return W32_LDT_ERROR_INVALID_PARAMETER;
    for (uint32_t j = 0; j < count; j++) if (!m->allocated[index + j]) return W32_LDT_ERROR_INVALID_HANDLE;
    for (uint32_t j = 0; j < count; j++) { m->allocated[index + j] = 0; m->ldt[index + j] = 0; }
    m->allocated_count -= count;
    m->generation++;
    return 0;
}
static bool mock_mapped(void *c, uint32_t start, uint32_t bytes, bool write)
{
    return committed(M(c), start, bytes, write);
}
static uint32_t mock_set(void *c, uint16_t selector, uint32_t low, uint32_t high)
{
    struct w16_mock *m = M(c);
    uint32_t index;
    if (!decode(m, selector, &index)) return m->capacity ? W32_LDT_ERROR_INVALID_PARAMETER : W32_LDT_ERROR_INVALID_HANDLE;
    if (!m->allocated[index]) return W32_LDT_ERROR_INVALID_HANDLE;
    m->sets++;
    if (m->fail_set_after && m->sets == m->fail_set_after) return W32_LDT_ERROR_NO_MEMORY;
    uint32_t e = w16_desc_check(low, high, CIUKI_W32_LOW, CIUKI_W32_APP_LIMIT, mock_mapped, m);
    if (e) return e;
    m->ldt[index] = ((uint64_t)high << 32) | low;
    m->generation++;
    return 0;
}
static uint32_t mock_get(void *c, uint16_t selector, uint32_t *low, uint32_t *high)
{
    struct w16_mock *m = M(c);
    uint32_t index;
    if (!decode(m, selector, &index)) return m->capacity ? W32_LDT_ERROR_INVALID_PARAMETER : W32_LDT_ERROR_INVALID_HANDLE;
    if (!m->allocated[index]) return W32_LDT_ERROR_INVALID_HANDLE;
    *low = (uint32_t)m->ldt[index]; *high = (uint32_t)(m->ldt[index] >> 32);
    return 0;
}
const struct w16_ldt_ops w16_ldt_mock_ops = { mock_create, mock_alloc, mock_free, mock_set, mock_get };

bool w16_mock_lookup(void *c, uint16_t selector, uint32_t *low, uint32_t *high)
{
    struct w16_mock *m = M(c);
    uint32_t index;
    if (!decode(m, selector, &index) || !m->allocated[index]) return false;
    *low = (uint32_t)m->ldt[index]; *high = (uint32_t)(m->ldt[index] >> 32);
    return true;
}

/* ---- mock RUN: the kernel's entry checks, then the next scripted event ---- */
static uint32_t mock_run(void *c, struct ciuki_w32_win16_args *a)
{
    struct w16_mock *m = M(c);
    if (!m->capacity) return a->error = W32_LDT_ERROR_INVALID_HANDLE;
    if (!w16_frame_code_ok(a->cs, a->eip, w16_mock_lookup, m) || !w16_frame_stack_ok(a->ss, a->esp, w16_mock_lookup, m) ||
        !w16_frame_data_ok(a->ds, w16_mock_lookup, m) || !w16_frame_data_ok(a->es, w16_mock_lookup, m) ||
        !w16_frame_data_ok(a->fs, w16_mock_lookup, m) || !w16_frame_data_ok(a->gs, w16_mock_lookup, m))
        return a->error = W32_LDT_ERROR_INVALID_PARAMETER;
    if (m->script_next >= m->script_count) return a->error = W32_LDT_ERROR_INVALID_PARAMETER;
    const struct ciuki_w32_win16_args *s = &m->script[m->script_next++];
    struct ciuki_w32_header h = a->header;
    *a = *s;
    a->header = h; a->action = W32_W16_RUN; a->error = 0;
    return 0;
}
const struct w16_run_ops w16_run_mock_ops = { mock_run };
