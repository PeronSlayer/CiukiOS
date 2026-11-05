/* Production GDT/TSS stores, CR4 installation and schedule() ordering.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main unused_latency_main
#include "kernel_latency_test.c"
#undef main
#include <ciuki/arch.h>
#include <ciuki/abi.h>
#include "../../src/kernel/arch/io_permissions.h"
#define SEL_KDATA 0x10
struct gdt_entry { uint16_t lim0, base0; uint8_t base1, access, gran, base2; } __attribute__((packed));
static struct gdt_entry gdt[ARCH_ESPFIX_GDT_INDEX + 1];
struct tss g_tss;
static struct tss df_tss;
#include "vme_desc_init.inc"
bool g_cpu_vme, g_cpu_tsc;
static uint32_t cr4;
static unsigned writes, incoming_calls, switched;
static uint8_t incoming_map[32];
static const uint8_t *expected_map;
static bool incoming_pvi;
static uint32_t read_cr4(void) { return cr4; }
static void write_cr4(uint32_t value)
{
    /* The incoming map must be complete before VME can become live. */
    if ((value & 1u) && expected_map) CHECK(!memcmp(g_tss.int_redirection, expected_map, 32));
    if (value & 2u)
        for (unsigned i = 0; i < 32; i++) CHECK(g_tss.int_redirection[i] == 0xFF);
    cr4 = value; writes++;
}
#include "../../src/kernel/arch/vme_install.inc"
void dosvm_task_switch(const struct task *t)
{
    CHECK(!(flags & 0x200) && !(cr4 & 3) && t == g_current);
    for (unsigned i = 0; i < 32; i++) CHECK(g_tss.int_redirection[i] == 0xFF);
    for (unsigned i = 0; i < sizeof(g_tss.io_bitmap); i++) CHECK(g_tss.io_bitmap[i] == 0xFF);
    incoming_calls++;
    expected_map = t == &normal && !incoming_pvi ? incoming_map : 0;
    if (t == &normal && incoming_pvi) arch_pvi_install(true);
    else arch_vme_install(expected_map, t == &normal);
}
static void switched_context(void)
{
    CHECK(incoming_calls == switched + 1 && !(flags & 0x200)); switched++;
    CHECK((cr4 & 3) == (g_current == &normal && g_cpu_vme ? (incoming_pvi ? 2u : 1u) : 0u));
    if (g_current == &normal && !incoming_pvi) CHECK(!memcmp(g_tss.int_redirection, incoming_map, 32));
    else for (unsigned i = 0; i < 32; i++) CHECK(g_tss.int_redirection[i] == 0xFF);
}
int main(void)
{
    memset(&g_tss, 0xA5, sizeof(g_tss)); gdt_init();
    CHECK(g_tss.ss0 == SEL_KDATA && g_tss.iomap_base == 136);
    CHECK((uint8_t *)&g_tss.io_bitmap[0] - (uint8_t *)&g_tss.int_redirection[0] == 32);
    CHECK(gdt[5].lim0 == sizeof(g_tss) - 1 && gdt[5].access == 0x89);
    CHECK(!((sizeof(g_tss) - 1) >> 16));
    for (unsigned i = 0; i < 32; i++) CHECK(g_tss.int_redirection[i] == 0xFF);
    for (unsigned i = 0; i < sizeof(g_tss.io_bitmap); i++) CHECK(g_tss.io_bitmap[i] == 0xFF);
    for (unsigned i = 0; i < 32; i++) incoming_map[i] = (uint8_t)(i ^ 0x5A);
    const uint32_t unrelated = 0x6F0u; /* PSE/PAE/PGE/FXSR and other bits */
    for (unsigned cpu = 0; cpu < 2; cpu++) for (unsigned enabled = 0; enabled < 2; enabled++) {
        g_cpu_vme = cpu != 0; cr4 = unrelated | 3; writes = 0;
        expected_map = incoming_map; arch_vme_install(incoming_map, enabled != 0);
        CHECK(cr4 == (unrelated | (cpu && enabled ? 1u : 0u)) && writes == 1);
        arch_vme_install(incoming_map, enabled != 0); CHECK(writes == 1);
        uint16_t base = g_tss.iomap_base;
        expected_map = 0; arch_vme_install(0, false);
        CHECK(cr4 == unrelated && g_tss.iomap_base == base);
        for (unsigned i = 0; i < 32; i++) CHECK(g_tss.int_redirection[i] == 0xFF);
        arch_pvi_install(enabled != 0);
        CHECK(cr4 == (unrelated | (cpu && enabled ? 2u : 0u)));
        for (unsigned i = 0; i < 32; i++) CHECK(g_tss.int_redirection[i] == 0xFF);
        unsigned before = writes;
        arch_pvi_install(enabled != 0); CHECK(writes == before);
        expected_map = incoming_map; arch_vme_install(incoming_map, enabled != 0);
        CHECK(cr4 == (unrelated | (cpu && enabled ? 1u : 0u)));
        CHECK(g_tss.iomap_base == base);
    }
    for (unsigned cpu = 0; cpu < 2; cpu++) for (unsigned pm = 0; pm < 2; pm++) {
        reset(); g_cpu_vme = cpu != 0; incoming_calls = switched = 0;
        incoming_pvi = pm != 0; cr4 = unrelated | (pm ? 2u : 1u); expected_map = 0;
        /* An outgoing grant must be revoked before the VM hook runs. */
        struct arch_io_range grant = {0x3C0, 0x3D0}; arch_io_install(&grant, 1);
        rq_push(&normal); latency_switch_hook = switched_context; schedule();
        CHECK(g_current == &normal && incoming_calls == 1 && switched == 1);
        normal.state = T_BLOCKED; schedule();
        CHECK(g_current == &idle && incoming_calls == 2 && switched == 2 && cr4 == unrelated);
    }
    puts("VME architecture: production TSS layout/init/limit, map-before-CR4, preservation, CPUID, scheduler deny-before-install and native task clearing PASS");
    fflush(stdout); return 0;
}
