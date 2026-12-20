/* SPDX-License-Identifier: GPL-2.0-only
 * fx-radeonops round after the final round (lead decision 2026-12-19,
 * row 4): the family-neutral rule for the system RAM an integrated
 * graphics device takes for its frame buffer ("stolen" or UMA memory).
 *
 * Linux reads the range from the chipset and trusts it: radeon's
 * r100_mc_init/r100_vram_init_sizes take it from NB_TOM on RS100/RS200/
 * RS300 (v6.1.100 r100.c), nouveau's nForce IGPs from the host bridge.
 * The firmware is expected to have taken the range out of the memory map
 * it gives the OS, and Linux's memory manager then never hands it out.
 * CiukiOS checks that expectation before a module may use the range: the
 * linuxdrm layer asks the platform (linuxdrm.h stolen_memory) and refuses
 * the bind otherwise. This header is the rule over the boot E820 map, kept
 * pure (no kernel state) so the kernel platform (kernel.c) and the module
 * host tests apply the same code. The kernel then adds its memory
 * manager's own page answer (pmm_is_reserved) and the cache-alias check.
 *
 * Every page of [base, base + bytes) must be:
 *  - covered by an E820 "reserved" entry: AddressRangeReserved (type 2),
 *    or a type the ACPI specification leaves undefined (9-11 and
 *    13-0xEFFFFFFF), which "OSPM must treat ... as if the type returned was
 *    AddressRangeReserved" (ACPI 6.5 section 15, System Address Map
 *    Interfaces); the CiukiOS memory manager allocates only type 1, or
 *  - absent from the map at or above the end of the highest RAM entry
 *    below 4 GiB (the top of memory: the firmware shortened RAM by the
 *    stolen size and did not list the range), with nothing unlisted
 *    between that end and the range (ACPI tables or NVS the firmware put
 *    just below the frame buffer are listed): an unlisted range far above
 *    the memory is the PCI window (APIC, BIOS, BARs), not stolen RAM;
 * and no page may overlap any other E820 type (ACPI data 3, ACPI NVS 4,
 * unusable 5, disabled 6, persistent 7, 8, or the OEM-defined 12 and
 * 0xF0000000-0xFFFFFFFF, whose meaning the OS cannot know), lie in a
 * type-1 RAM entry that no
 * reserved entry covers (the PMM hands those out: pmm.c in_ram gives any
 * non-RAM entry precedence, as Linux's e820 sanitizer does), or lie in an
 * unlisted hole below the top of memory. The range must be page aligned,
 * nonempty, at or above 1 MiB and below 4 GiB.
 *
 * Answer: 0 accepted, *reason "e820_reserved", "top_of_memory" or
 * "reserved_to_top"; -1 refused, *reason names the first failed rule. */
#ifndef CIUKI_LINUXDRM_STOLEN_RULE_H
#define CIUKI_LINUXDRM_STOLEN_RULE_H
#include <stdint.h>
#include <ciuki/boot_info.h>

#define LINUXDRM_E820_RESERVED 2u

/* AddressRangeReserved, or an undefined type ACPI makes equal to it. */
static inline int linuxdrm_e820_reserved_type(uint32_t type)
{
    return type == LINUXDRM_E820_RESERVED || (type >= 9u && type <= 11u) || (type >= 13u && type <= 0xefffffffu);
}

/* The end of the furthest entry that covers `at` (any type when `any`,
 * else reserved only); `at` itself when none does. */
static inline uint64_t linuxdrm_e820_cover(const struct ciuki_e820 *map, uint32_t count, uint64_t at, int any)
{
    uint64_t next = at;
    for (uint32_t i = 0; i < count; i++) {
        uint64_t s = map[i].base, t = map[i].base + map[i].length;
        if (!map[i].length || (!any && !linuxdrm_e820_reserved_type(map[i].type))) continue;
        if (t < s) t = UINT64_MAX;                     /* a wrapped entry reaches the end */
        if (s <= at && t > next) next = t;
    }
    return next;
}

static inline int linuxdrm_stolen_rule(const struct ciuki_e820 *map, uint32_t count, uint64_t base,
                                       uint64_t bytes, const char **reason)
{
    const uint64_t four_gib = 0x100000000ull;
    *reason = "unaligned";
    if (!bytes || ((base | bytes) & 4095u)) return -1;
    *reason = "below_1mib";
    if (base < 0x100000u) return -1;
    *reason = "above_4gib";
    if (bytes > four_gib || base > four_gib - bytes) return -1;
    *reason = "no_e820";
    if (!map || !count) return -1;
    const uint64_t end = base + bytes;
    uint64_t ram_top = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint64_t s = map[i].base, t = map[i].base + map[i].length;
        if (!map[i].length) continue;
        if (t < s) t = UINT64_MAX;
        if (map[i].type == CBI_E820_RAM) {
            if (s < four_gib && t > ram_top) ram_top = t < four_gib ? t : four_gib;
            continue;
        }
        if (!linuxdrm_e820_reserved_type(map[i].type) && s < end && t > base) {
            *reason = "e820_firmware";
            return -1;
        }
    }
    /* Walk the range: reserved entry after reserved entry; a page no
     * reserved entry covers must be above the top of memory (nothing is
     * listed as RAM there by definition). */
    int reserved = 0, unlisted = 0;
    for (uint64_t at = base; at < end;) {
        uint64_t next = linuxdrm_e820_cover(map, count, at, 0);
        if (next > at) { reserved = 1; at = next; continue; }
        if (at >= ram_top) {                           /* up to the next reserved entry */
            uint64_t stop = end;
            for (uint32_t i = 0; i < count; i++)
                if (linuxdrm_e820_reserved_type(map[i].type) && map[i].length && map[i].base > at && map[i].base < stop)
                    stop = map[i].base;
            unlisted = 1; at = stop;
            continue;
        }
        *reason = "e820_hole";
        for (uint32_t i = 0; i < count; i++) {
            uint64_t s = map[i].base, t = map[i].base + map[i].length;
            if (t < s) t = UINT64_MAX;
            if (map[i].type == CBI_E820_RAM && map[i].length && s <= at && t > at) *reason = "e820_ram";
        }
        return -1;
    }
    /* Unlisted pages must follow the memory: every page from the top of
     * memory up to the range is listed (ACPI tables, NVS, reserved). */
    for (uint64_t at = ram_top; unlisted && at < base;) {
        uint64_t next = linuxdrm_e820_cover(map, count, at, 1);
        if (next == at) { *reason = "detached_from_memory"; return -1; }
        at = next;
    }
    *reason = !unlisted ? "e820_reserved" : !reserved ? "top_of_memory" : "reserved_to_top";
    return 0;
}
#endif
