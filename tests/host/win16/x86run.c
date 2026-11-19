/* f5-19b wave 2 (fx-bc-w16rt): an executing RUN backend for host tests.
 * It implements struct w16_run_ops with the P1 contract of the kernel's
 * W32_WIN16 RUN (proc/win32/win16.c): the same entry frame checks
 * (desc16.h), the same EFLAGS mask, and every 16-bit fault, INT n (#GP with
 * error code n*8+2, CS:IP at the INT), INT 3 (#BP after it) and INT 80h
 * (the syscall-gate event) ends the call with the event in the record. The
 * instructions run on the libx86emu guest CPU of the f3-04 runner
 * (tests/host/dosvm_guest_cpu.c, ring-3 protected mode, LDT from the mock).
 * Evidence quality: an emulator, not hardware.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../sdk/win16/rt/rt16.h"
#include "../dosvm_guest.h"
#include "x86run.h"

static struct x86run *R;

static bool readable(uint32_t linear, unsigned bytes, bool write)
{
    for (unsigned i = 0; i < bytes; i++) {
        uint32_t a = linear + i;
        if (a < W16_MOCK_LINEAR_BASE || a - W16_MOCK_LINEAR_BASE >= W16_MOCK_LINEAR_BYTES) return false;
        uint8_t state = R->mock->committed[(a - W16_MOCK_LINEAR_BASE) / W16_PAGE];
        if (!state || (write && state != 1)) return false;
    }
    return true;
}
static bool g_read(uint32_t linear, void *buffer, unsigned bytes)
{
    if (!readable(linear, bytes, false)) return false;
    memcpy(buffer, R->mock->space + (linear - W16_MOCK_LINEAR_BASE), bytes);
    return true;
}
static bool g_write(uint32_t linear, const void *buffer, unsigned bytes)
{
    if (!readable(linear, bytes, true)) return false;
    memcpy(R->mock->space + (linear - W16_MOCK_LINEAR_BASE), buffer, bytes);
    return true;
}
static void g_descriptor(uint16_t selector, bool write, uint32_t d[2])
{
    (void)write;
    d[0] = d[1] = 0;                             /* the GDT has nothing for ring 3 here */
    if (!(selector & 4u)) return;
    uint32_t index = selector >> 3;
    if (index < R->mock->capacity && R->mock->allocated[index]) {
        d[0] = (uint32_t)R->mock->ldt[index]; d[1] = (uint32_t)(R->mock->ldt[index] >> 32);
    }
}
static void g_unexpected(const char *what) { fprintf(stderr, "x86run: %s\n", what); abort(); }
static const struct gcpu_ops guest = { g_read, g_write, g_descriptor, g_unexpected, 0 };

static uint32_t x86_run(void *cookie, struct ciuki_w32_win16_args *a)
{
    struct x86run *r = cookie;
    R = r;
    struct w16_mock *m = r->mock;
    if (!m->capacity) return a->error = W32_LDT_ERROR_INVALID_HANDLE;
    if (!w16_frame_code_ok(a->cs, a->eip, w16_mock_lookup, m) || !w16_frame_stack_ok(a->ss, a->esp, w16_mock_lookup, m) ||
        !w16_frame_data_ok(a->ds, w16_mock_lookup, m) || !w16_frame_data_ok(a->es, w16_mock_lookup, m) ||
        !w16_frame_data_ok(a->fs, w16_mock_lookup, m) || !w16_frame_data_ok(a->gs, w16_mock_lookup, m))
        return a->error = W32_LDT_ERROR_INVALID_PARAMETER;
    struct gcpu_state s = {
        .eax = a->eax, .ebx = a->ebx, .ecx = a->ecx, .edx = a->edx, .esi = a->esi, .edi = a->edi,
        .ebp = a->ebp, .esp = a->esp, .eip = a->eip, .eflags = (a->eflags & W32_WIN16_FLAGS) | 0x202u,
        .cs = a->cs, .ss = a->ss, .ds = a->ds, .es = a->es, .fs = a->fs, .gs = a->gs,
        .ldt_limit = m->capacity * 8u - 1u, .pm = true };
    struct gcpu_event ev;
    int rc;
    /* fx-inst-win16: CIUKI_APP16_STEP=FROM:TO prints the registers after each
     * instruction whose number (counted from the start of the run) lies in
     * [FROM,TO), for diagnosing an original installer's decision. */
    static unsigned long long from, to;
    static int stepping = -1;
    if (stepping < 0) {
        const char *range = getenv("CIUKI_APP16_STEP");
        stepping = range && sscanf(range, "%llu:%llu", &from, &to) == 2;
    }
    do {                                         /* a timer preemption is transparent to RUN */
        unsigned budget = 100000;
        if (stepping && r->executed < to) {
            if (r->executed < from) { unsigned long long d = from - r->executed; if (d < budget) budget = (unsigned)d; }
            else budget = 1;
        }
        rc = gcpu_run(&s, budget, &ev);
        if (stepping && r->executed >= from && r->executed < to)
            fprintf(stderr, "STEP %llu %04x:%04x ax=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x bp=%04x sp=%04x ds=%04x es=%04x\n",
                    (unsigned long long)r->executed, s.cs, (unsigned)s.eip, s.eax & 0xffff, s.ebx & 0xffff, s.ecx & 0xffff,
                    s.edx & 0xffff, s.esi & 0xffff, s.edi & 0xffff, s.ebp & 0xffff, s.esp & 0xffff, s.ds, s.es);
        /* fx-inst-win16: CIUKI_APP16_PROGRESS shows where long guest
         * computations run, every 50 M instructions. */
        if (getenv("CIUKI_APP16_PROGRESS") && (r->executed + ev.executed) / 50000000u != r->executed / 50000000u)
            fprintf(stderr, "PROGRESS %llu %04x:%04x\n", (unsigned long long)(r->executed + ev.executed), s.cs, (unsigned)s.eip);
        r->executed += ev.executed;
        if (r->executed > r->limit) return a->error = W32_LDT_ERROR_INVALID_PARAMETER;
    } while (rc == GCPU_BUDGET);
    a->eax = s.eax; a->ebx = s.ebx; a->ecx = s.ecx; a->edx = s.edx; a->esi = s.esi; a->edi = s.edi;
    a->ebp = s.ebp; a->esp = s.esp; a->eip = s.eip; a->eflags = s.eflags;
    a->cs = s.cs; a->ss = s.ss; a->ds = s.ds; a->es = s.es; a->fs = s.fs; a->gs = s.gs;
    a->event = ev.vector == 0x80 ? W32_W16_SYSCALL_GATE : W32_W16_EXCEPTION;
    a->vector = ev.vector; a->error_code = ev.err; a->address = ev.vector == 14 ? ev.cr2 : 0;
    a->error = 0;
    r->events++;
    return 0;
}
const struct w16_run_ops x86run_ops = { x86_run };

void x86run_init(struct x86run *r, struct w16_mock *mock)
{
    memset(r, 0, sizeof *r);
    r->mock = mock; r->limit = 200000000ull;
    /* fx-inst-win16: CIUKI_APP16_INSTRUCTIONS raises the budget for original
     * installers (a self-extractor inflates megabytes on this emulator). */
    const char *limit = getenv("CIUKI_APP16_INSTRUCTIONS");
    if (limit && *limit) r->limit = strtoull(limit, 0, 10);
    R = r;
    gcpu_init(&guest);
}
void x86run_done(void) { gcpu_done(); }
