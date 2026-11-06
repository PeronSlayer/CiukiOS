/* f5-19b wave 2 (fx-bc-w16rt): a real Open Watcom 1.9 Windows program
 * (tests/host/win16/apps, built by test_rt16.py) loaded by the
 * production NE loader over the production selector manager, global heap
 * and stub table, and executed instruction by instruction through the RUN
 * contract (x86run.c, libx86emu) from its program entry through the normal
 * CRT startup (InitTask, WaitEvent, InitApp, GetModuleFileName, INT 21h)
 * into WinMain and out through INT 21h 4Ch. The KERNEL/USER services here
 * are a minimal test dispatcher written from the contract's P4 tables, not
 * the integration host: it proves the loader, relocations, stubs, selectors
 * and the event shape against real compiler output.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "x86run.h"

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "crt16 line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static int impl;
#define STUB(m, n, o, cc, b, r) { m, n, o, W16_EXPORT_STUB, cc, b, r, 0, 0, &impl }
static const struct w16_export kernel_rows[] = {
    STUB("KERNEL", "FatalExit", 1, W16_CC_PASCAL, 2, W16_RET_VOID),
    STUB("KERNEL", "GetVersion", 3, W16_CC_PASCAL, 0, W16_RET_LONG),
    STUB("KERNEL", "WaitEvent", 30, W16_CC_PASCAL, 2, W16_RET_WORD),
    STUB("KERNEL", "GetModuleFileName", 49, W16_CC_PASCAL, 8, W16_RET_WORD),
    STUB("KERNEL", "InitTask", 91, W16_CC_REGISTER, 0, W16_RET_WORD),
    STUB("KERNEL", "DOS3Call", 102, W16_CC_REGISTER, 0, W16_RET_WORD),
    { "KERNEL", "__AHSHIFT", 113, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, 3, 0 },
    { "KERNEL", "__AHINCR", 114, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, 8, 0 },
    { "KERNEL", "__WINFLAGS", 178, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, 0x0c29, 0 },
};
static const struct w16_export user_rows[] = {
    STUB("USER", "MessageBox", 1, W16_CC_PASCAL, 12, W16_RET_WORD),
    STUB("USER", "InitApp", 5, W16_CC_PASCAL, 2, W16_RET_WORD),
};
/* Every other import of the image gets a row of its own so the module
 * loads; calling one ends a survey run at that API (its "frontier"). */
#define AUTO_MODULES 8
#define AUTO_ROWS 96
static struct w16_export auto_rows[AUTO_MODULES][AUTO_ROWS + 16];
static char auto_names[AUTO_MODULES][16];
static struct w16_builtin builtins[AUTO_MODULES];
static uint32_t builtin_count;
static bool served(const struct w16_export *x) { return x->implementation == &impl || x->kind == W16_EXPORT_CONSTANT; }
static void build_builtins(const uint8_t *image, uint32_t size)
{
    static struct ne_image ne;
    struct ne_error e;
    if (ne_parse(image, size, &ne, &e)) return;
    for (uint32_t m = 0; m < ne.module_count && m < AUTO_MODULES; m++) {
        struct w16_builtin *b = &builtins[builtin_count++];
        uint32_t len = ne.modules[m].length < 15 ? ne.modules[m].length : 15, count = 0;
        for (uint32_t i = 0; i < len; i++) { char c = (char)image[ne.modules[m].offset + i]; auto_names[m][i] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
        const struct w16_export *known = !strcmp(auto_names[m], "KERNEL") ? kernel_rows : !strcmp(auto_names[m], "USER") ? user_rows : 0;
        uint32_t known_count = known == kernel_rows ? 9 : known == user_rows ? 2 : 0;
        for (uint32_t i = 0; i < known_count; i++) auto_rows[m][count++] = known[i];
        for (uint32_t r = 0; r < ne.reloc_count && count < AUTO_ROWS; r++) {
            const struct ne_reloc *x = &ne.relocs[r];
            if ((x->flags & 3) != 1 || x->target1 != m + 1) continue;
            bool have = false;
            for (uint32_t i = 0; i < count; i++) have |= auto_rows[m][i].ordinal == x->target2;
            if (!have) auto_rows[m][count++] = (struct w16_export){ auto_names[m], "", x->target2, W16_EXPORT_STUB,
                                                                     W16_CC_PASCAL, 0, W16_RET_LONG, 0, 0, &auto_rows };
        }
        *b = (struct w16_builtin){ auto_names[m], auto_rows[m], count };
    }
}

static void *host_alloc(uint32_t n) { return calloc(1, n); }
static struct w16_mock mock;
static struct w16_selector_manager sel;
static struct w16_global_heap heap;
static struct w16_stub_table stubs;
static struct w16_loader ldr;
static struct x86run cpu;

static uint8_t *at(uint16_t selector, uint32_t offset, uint32_t bytes)
{
    uint32_t lo, hi;
    CHECK(w16_mock_lookup(&mock, selector, &lo, &hi));
    CHECK(offset + bytes - 1u <= w16_desc_limit_bytes(lo, hi));
    uint8_t *p = w16_mock_memory_ops.pointer(&mock, w16_desc_base(lo, hi) + offset, bytes);
    CHECK(p);
    return p;
}
static uint16_t pop16(struct ciuki_w32_win16_args *a)
{
    uint16_t v = w16_get16(at(a->ss, a->esp & 0xffffu, 2));
    a->esp = (a->esp & 0xffff0000u) | ((a->esp + 2u) & 0xffffu);
    return v;
}

struct run_state { uint16_t psp, instance, dgroup; int exit_code; bool exited; unsigned calls[1024]; char trace[2048]; };
static struct run_state st;
static void trace(const char *what)
{
    if (strlen(st.trace) + strlen(what) + 2 < sizeof st.trace) { strcat(st.trace, what); strcat(st.trace, " "); }
}

static bool int21(struct ciuki_w32_win16_args *a)
{
    unsigned ah = (a->eax >> 8) & 0xffu;
    char t[16]; snprintf(t, sizeof t, "int21:%02x", ah); trace(t);
    switch (ah) {
    case 0x30: a->eax = (a->eax & 0xffff0000u) | 0x0a07u; a->ebx &= 0xffff0000u; a->ecx &= 0xffff0000u; return true; /* DOS 7.10 */
    case 0x4c: st.exit_code = (int)(a->eax & 0xffu); st.exited = true; return true;
    default: return false;
    }
}

/* One stub event: Pascal arguments after the far return address. */
static bool dispatch(struct ciuki_w32_win16_args *a, const struct w16_export *x)
{
    uint16_t sp = (uint16_t)a->esp;
    const uint8_t *args = at(a->ss, sp + 4u, x->arg_bytes ? x->arg_bytes : 1u);
    uint32_t result = 0;
    trace(x->name);
    if (!strcmp(x->module, "KERNEL")) switch (x->ordinal) {
    case 91: {                                           /* InitTask, register convention (P4) */
        const struct w16_module *m = &ldr.modules[0];
        uint8_t *ds = at(st.dgroup, 0, W16_INSTANCEDATA_BYTES);
        uint16_t bottom = (uint16_t)(sp + 4u - 2u);     /* after the return, one zero word */
        w16_put16(ds + W16_INSTANCEDATA_STACK_BOTTOM, bottom);
        w16_put16(ds + W16_INSTANCEDATA_STACK_MIN, bottom);
        w16_put16(ds + W16_INSTANCEDATA_STACK_TOP, (uint16_t)(bottom - m->image->stack));
        a->eax = 1; a->ebx = 0x81; a->ecx = (uint16_t)(bottom - m->image->stack); a->edx = 1;
        a->esi = 0; a->edi = st.instance; a->es = st.psp;
        uint16_t ip = pop16(a), cs = pop16(a);
        a->esp -= 2; w16_put16(at(a->ss, (uint16_t)a->esp, 2), 0);
        a->eip = ip; a->cs = cs;
        return true;
    }
    case 102: { uint16_t ip = pop16(a), cs = pop16(a); a->eip = ip; a->cs = cs; return int21(a); }
    case 3: result = W16_VERSION_GETVERSION; break;
    case 30: result = 0; break;                          /* the launcher posted one event (P2) */
    case 49: {                                           /* GetModuleFileName(hInst, lpName, cbMax) */
        uint16_t cb = w16_get16(args), off = w16_get16(args + 2), seg = w16_get16(args + 4);
        const char *name = "C:\\APPS\\HELLO16.EXE";
        uint16_t n = (uint16_t)strlen(name);
        if (n >= cb) n = cb ? (uint16_t)(cb - 1u) : 0;
        memcpy(at(seg, off, n + 1u), name, n); at(seg, off + n, 1)[0] = 0;
        result = n; break;
    }
    case 1: st.exit_code = 0x100 | w16_get16(args); st.exited = true; return true;
    default: return false;
    } else switch (x->ordinal) {
    case 5: result = 1; break;                           /* InitApp */
    case 1: trace("MessageBox!"); result = 1; break;
    default: return false;
    }
    uint16_t ip = pop16(a), cs = pop16(a);
    a->esp = (a->esp & 0xffff0000u) | ((a->esp + x->arg_bytes) & 0xffffu);
    a->eip = ip; a->cs = cs;
    if (x->returns == W16_RET_LONG) a->edx = (a->edx & 0xffff0000u) | (result >> 16);
    if (x->returns != W16_RET_VOID) a->eax = (a->eax & 0xffff0000u) | (result & 0xffffu);
    return true;
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    FILE *f = fopen(argv[1], "rb"); CHECK(f);
    static uint8_t image[1 << 20]; size_t n = fread(image, 1, sizeof image, f); fclose(f);
    bool survey = !strcmp(argv[2], "survey");
    int want = survey ? -1 : atoi(argv[2]);
    uint8_t *space = calloc(1, W16_MOCK_LINEAR_BYTES); CHECK(space);
    w16_mock_init(&mock, space, host_alloc, free);
    CHECK(!w16_sel_init(&sel, &w16_ldt_mock_ops, &mock, W16_LDT_CAPACITY, CIUKI_W32_LOW, CIUKI_W32_APP_LIMIT));
    CHECK(!w16_global_init(&heap, &sel, &w16_mock_memory_ops, &mock));
    CHECK(!w16_stubs_init(&stubs, &heap));
    build_builtins(image, (uint32_t)n);
    CHECK(!w16_ldr_init(&ldr, &heap, &stubs, builtins, builtin_count, 0, 0));
    uint32_t slot; struct w16_load_error err;
    uint32_t e = w16_ldr_load(&ldr, image, (uint32_t)n, "C:\\APPS\\HELLO16.EXE", 0, &slot, &err);
    if (e) fprintf(stderr, "load %u rule %s module %s ordinal %u name %s\n", e, ne_rule_name(err.rule), err.module, err.ordinal, err.name);
    CHECK(!e && slot == 0);
    /* PSP: 256 arena bytes, command tail at 80h (P3). */
    uint32_t dxax;
    CHECK(!w16_global_dos_alloc(&heap, W16_PSP_BYTES, 0, &dxax));
    st.psp = (uint16_t)dxax;
    uint8_t *psp = at(st.psp, 0, W16_PSP_BYTES);
    psp[0] = 0xcd; psp[1] = 0x20; psp[W16_PSP_COMMAND_TAIL] = 0; psp[W16_PSP_COMMAND_TAIL + 1] = 0x0d;
    st.instance = ldr.modules[slot].instance[0];
    st.dgroup = W16_GLOBAL_SELECTOR_OF(st.instance);
    struct w16_regs r;
    CHECK(!w16_entry_regs(&ldr, slot, W16_ENTRY_PROGRAM, st.instance, 0, st.psp, &r));
    x86run_init(&cpu, &mock);
    struct ciuki_w32_win16_args a;
    memset(&a, 0, sizeof a);
    a.eax = r.eax; a.ebx = r.ebx; a.ecx = r.ecx; a.edx = r.edx; a.esi = r.esi; a.edi = r.edi; a.ebp = r.ebp;
    a.esp = r.esp; a.eip = r.ip; a.eflags = r.flags; a.cs = r.cs; a.ss = r.ss; a.ds = r.ds; a.es = r.es;
    unsigned events = 0;
    while (!st.exited && events < 10000) {
        events++;
        CHECK(!x86run_ops.run(&cpu, &a));
        if (a.event == W32_W16_EXCEPTION && a.vector == 13 && a.error_code == W16_GP_ERROR_CODE(W16_STUB_INT)) {
            int32_t i = w16_stubs_lookup(&stubs, a.cs, (uint16_t)a.eip);
            if (i < (int32_t)W16_STUB_FIRST_API) { fprintf(stderr, "INT F0h outside a stub at %04x:%04x\n", a.cs, a.eip); exit(1); }
            const struct w16_export *x = stubs.entries[i].export_entry;
            if (survey && !served(x)) { printf("crt16 %s: frontier %s.%u events=%u instructions=%llu trace: %s\n", argv[1], x->module, x->ordinal, events, cpu.executed, st.trace); break; }
            if (!dispatch(&a, x)) { fprintf(stderr, "no test service %s.%u (%s)\n", x->module, x->ordinal, x->name); exit(1); }
            continue;
        }
        if (a.event == W32_W16_EXCEPTION && a.vector == 13 && a.error_code == W16_GP_ERROR_CODE(0x21)) {
            a.eip += 2;
            if (survey && ((a.eax >> 8) & 0xff) != 0x30 && ((a.eax >> 8) & 0xff) != 0x4c) {
                printf("crt16 %s: frontier INT21.%02x events=%u trace: %s\n", argv[1], (a.eax >> 8) & 0xff, events, st.trace); break; }
            if (!int21(&a)) { fprintf(stderr, "INT 21h AH=%02x not served; trace: %s\n", (a.eax >> 8) & 0xff, st.trace); exit(1); }
            continue;
        }
        fprintf(stderr, "event %u vector %u error %x at %04x:%04x ss:sp %04x:%04x; trace: %s\n", a.event, a.vector,
                a.error_code, a.cs, a.eip, a.ss, a.esp, st.trace);
        exit(1);
    }
    if (survey) {
        if (st.exited) printf("crt16 %s: exit=%d events=%u instructions=%llu trace: %s\n", argv[1], st.exit_code, events, cpu.executed, st.trace);
        goto teardown;
    }
    CHECK(st.exited);
    printf("crt16 %s: exit=%d events=%u instructions=%llu trace: %s\n", argv[1], st.exit_code, events, cpu.executed, st.trace);
    CHECK(st.exit_code == want);
    CHECK(strstr(st.trace, "InitTask") && strstr(st.trace, "InitApp") && !strstr(st.trace, "MessageBox!"));
teardown:
    x86run_done();
    w16_ldr_destroy(&ldr); w16_stubs_destroy(&stubs);
    w16_global_dos_free(&heap, st.psp);
    CHECK(heap.live == 0 && mock.commit_bytes == 0 && sel.used == W16_LDT_RESERVED);
    free(space);
    printf("crt16: checks=%u\n", checks);
    return 0;
}
