/* fx-reboot43: real reset port writers and bounded fallback, no CPU I/O.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/power.h>

static uint8_t bda[2048], mmio_byte, cf9, keyboard_status;
static uint32_t config_address, bridge_id, bridge_class;
static unsigned stalls, polls, pulses, triples, firmware_writes, reset_writes;
static unsigned map_calls, parser_calls;
static uint16_t written_ports[16];
static uint8_t written_values[16];
static char serial[4096], logs[4096];
static unsigned serial_used, log_used;
static struct acpi_reset_register fixture_reset;
static bool fixture_reset_ready, map_failed;
static unsigned irq_depth;
static uint32_t irq_save(void) { return irq_depth++; }
static void irq_restore(uint32_t flags) { assert(irq_depth == flags + 1); irq_depth--; }
static void *vmm_map_mmio(uint32_t phys, uint32_t len, bool uncached)
{
    assert(phys == fixture_reset.address && len == 1 && uncached);
    map_calls++;
    return map_failed ? NULL : &mmio_byte;
}
static int power_firmware_reset_fixture(struct acpi_reset_register *out, const char **why)
{
    parser_calls++;
    *out = fixture_reset;
    *why = fixture_reset_ready ? "ok" : "reset-absent";
    return fixture_reset_ready ? 0 : -ENOTSUP;
}
static uint8_t inb(uint16_t port)
{
    if (port == 0xcf9) return cf9;
    assert(port == 0x64); polls++; return keyboard_status;
}
static uint32_t inl(uint16_t port)
{
    if (port == 0xcf8) return config_address;
    assert(port == 0xcfc && irq_depth);
    if ((config_address & ~0x0cu) != (0x80000000u | 31u << 11)) return UINT32_MAX;
    return (config_address & 8) ? bridge_class : bridge_id;
}
static void outl(uint16_t port, uint32_t value)
{ assert(port == 0xcf8); config_address = value; }
static void outb(uint16_t port, uint8_t value)
{
    if (port == 0x64) { assert(value == 0xfe); pulses++; return; }
    if (port == 0x70 || port == 0x71) { firmware_writes++; return; }
    assert(reset_writes < 16);
    written_ports[reset_writes] = port; written_values[reset_writes++] = value;
    if (port == 0xcf9) cf9 = value;
}
static int udelay(uint32_t us) { assert(us == 1); stalls++; return 0; }
static void serial_write(const char *line, size_t n)
{ assert(serial_used + n < sizeof(serial)); memcpy(serial + serial_used, line, n); serial_used += n; serial[serial_used] = 0; }
static void serial_flush(void) {}
static void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(logs + log_used, sizeof(logs) - log_used, fmt, ap);
    va_end(ap); assert(n >= 0 && (unsigned)n < sizeof(logs) - log_used);
    log_used += (unsigned)n;
}
#define REBOOT_HOST
#define REBOOT_HOST_PORTS
#define P2V(phys) ((void *)(bda + (phys)))
#define ksnprintf snprintf
#define power_firmware_reset power_firmware_reset_fixture
#include "../../src/kernel/core/reboot.c"
#undef power_firmware_reset

static void reset_fixture(void)
{
    reset_discovered = reset_acpi_ready = false; reset_bridge = 0; reset_mmio = NULL;
    fixture_reset = (struct acpi_reset_register){0}; reset_register = fixture_reset;
    fixture_reset_ready = map_failed = false;
    cf9 = keyboard_status = mmio_byte = 0;
    config_address = 0x81234560; bridge_id = 0x248c8086; bridge_class = 0x06010000;
    stalls = polls = pulses = triples = firmware_writes = reset_writes = map_calls = parser_calls = 0;
    serial_used = log_used = 0; serial[0] = logs[0] = 0;
}
static void writers(void)
{
    reset_fixture();
    uint32_t saved = config_address;
    reboot_plan_report(); /* early/probe reboot before ordinary boot discovery */
    assert(strstr(logs,"cf9=1 attempts=serial-only") && !parser_calls && !reset_writes && config_address == saved);
    reboot_discover(); reboot_discover();
    assert(parser_calls == 1 && reset_bridge == 0x248c && config_address == saved && !reset_acpi_ready);
    assert(!reset_writes && !firmware_writes && !pulses && !map_calls);
    assert(!acpi(NULL) && !reset_writes);
    reboot_plan_report();
    assert(strstr(logs,"plan=acpi,8042,acpi,8042,cf9,triple repeat=1 acpi=0 cf9=1 attempts=serial-only"));
    assert(hard(NULL) && reset_writes == 1 && written_ports[0] == 0xcf9 && written_values[0] == 6);
    reset_writes = 0;
    assert(hard(NULL) && reset_writes == 2 && written_values[0] == 0 && written_values[1] == 6);
    reset_bridge = 0x7110; cf9 = 0; reset_writes = 0;
    assert(hard(NULL) && reset_writes == 2 && written_values[0] == 2 && written_values[1] == 6);
    reset_bridge = 0; reset_writes = 0;
    assert(!hard(NULL) && !reset_writes);

    for (unsigned space = 0; space < 3; space++) {
        reset_fixture(); fixture_reset_ready = true;
        fixture_reset = (struct acpi_reset_register){.space = (uint8_t)space, .value = 0xa5,
            .address = space == 0 ? 0xfed00042 : space == 1 ? 0x1234 : (31ull << 32 | 7u << 16 | 0x42)};
        reboot_discover();
        assert(reset_acpi_ready && !reset_writes && map_calls == (space == 0));
        assert(acpi(NULL) && parser_calls == 1);
        if (space == 0) assert(mmio_byte == 0xa5 && !reset_writes);
        else assert(reset_writes == 1 && written_values[0] == 0xa5 && written_ports[0] == (space == 1 ? 0x1234 : 0xcfe));
        assert(config_address == 0x81234560);
    }
    reset_fixture(); fixture_reset_ready = map_failed = true;
    fixture_reset = (struct acpi_reset_register){.space = 0, .address = 0xfed00042, .value = 6};
    reboot_discover(); assert(!reset_acpi_ready && !acpi(NULL) && !reset_writes);
    assert(strstr(logs, "step=reset-map"));
    puts("PASS reboot43 writers: ICH one-write reset/rearmed edge, PIIX two writes, unqualified skip; ACPI IO/MMIO/PCI byte writes, boot-only mapping and failed map fallback");
}
static void test_disable(void *ctx) { (void)ctx; }
static void test_triple(void *ctx) { (void)ctx; triples++; }
static void bounded_chain(void)
{
    const struct reboot_ops ops = {test_disable,status,pulse,delay,test_triple,hard,firmware,acpi,record};
    for (unsigned busy = 0; busy < 2; busy++) {
        reset_fixture(); fixture_reset_ready = true;
        fixture_reset = (struct acpi_reset_register){.space = 1, .address = 0x1234, .value = 0xa5};
        reboot_discover(); keyboard_status = busy ? 0xff : 0;
        *(uint16_t *)(void *)(bda + 0x472) = 0x1234;
        reboot_sequence(&ops, NULL);
        assert(!bda[0x472] && !bda[0x473] && firmware_writes == 3 && triples == 1);
        assert(parser_calls == 1 && map_calls == 0);
        assert(pulses == (busy ? 0 : 20) && polls == (busy ? 2*REBOOT_KBD_POLLS : 20));
        unsigned expected = 3 + 2*REBOOT_ACPI_SETTLE + REBOOT_HARD_SETTLE + 50 + (busy ? 2*REBOOT_KBD_POLLS : 2000);
        assert(stalls == expected);
        const char *order[] = {"acpi result=try", "8042 result=try", "acpi result=try", "8042 result=try", "cf9 result=try", "triple result=try"};
        const char *p = serial;
        for (unsigned i = 0; i < sizeof(order)/sizeof(*order); i++) {
            p = strstr(p, order[i]); assert(p); p += strlen(order[i]);
        }
        assert(strstr(serial, "triple result=returned"));
        if (busy) assert(strstr(serial, "8042 result=busy"));
    }
    reset_fixture(); fixture_reset_ready = true;
    fixture_reset = (struct acpi_reset_register){.space = 1, .address = 0x1234, .value = 0xa5};
    reboot_discover();
    assert(reboot_pci_reset(&ops,NULL) && reset_writes == 1 && written_ports[0] == 0xcf9);
    assert(!pulses && !polls && !triples && !strstr(serial,"method=acpi"));
    reset_bridge = 0; reset_writes = 0;
    assert(!reboot_pci_reset(&ops,NULL) && !reset_writes && !pulses && !triples);
    puts("PASS reboot43 chain: cold POST preparation, ordered attempts, two ACPI settles, twenty keyboard pulses, bounded stuck/missing 8042, returning triple fault");
}
int main(void) { writers(); bounded_chain(); return 0; }
