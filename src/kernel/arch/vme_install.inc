/* Shared production TSS/CR4 installation; CPU register access is the host seam.
 * SPDX-License-Identifier: GPL-2.0-only */
/* The bitmap belongs to the incoming VM, never to its guest address space.
 * Physical IOPL stays zero. Preserve PSE/PGE/FXSR policy. */
void arch_vme_install(const uint8_t *map, bool enabled)
{
    if (map) memcpy(g_tss.int_redirection, map, sizeof(g_tss.int_redirection));
    else memset(g_tss.int_redirection, 0xFF, sizeof(g_tss.int_redirection));
    uint32_t old = read_cr4(), next = (old & ~3u) | (enabled && g_cpu_vme ? 1u : 0u);
    if (old != next) write_cr4(next);
}

void arch_pvi_install(bool enabled)
{
    /* PM has no V86 INT allowlist. Revoke it before setting PVI, just as
     * arch_vme_install revokes PVI before entering a V86/native context. */
    memset(g_tss.int_redirection, 0xFF, sizeof(g_tss.int_redirection));
    uint32_t old = read_cr4(), next = (old & ~3u) | (enabled && g_cpu_vme ? 2u : 0u);
    if (old != next) write_cr4(next);
}

/* gdt_init installs an all-FF bitmap. Cache only that state, never an
 * allowlist pointer whose contents or owner generation could change. */
static bool io_denied=true;
void arch_io_install(const struct arch_io_range *ranges, unsigned count)
{
    if (!count) arch_vme_install(0, false);
    if (!count && io_denied) return;
    bool valid=arch_io_bitmap(g_tss.io_bitmap, ranges, count);
    io_denied=!count || !valid;
}
