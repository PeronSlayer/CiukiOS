/* SPDX-License-Identifier: GPL-2.0-only
 * Native virtual aliases over the retained owner's pinned DMA/VRAM pages.
 * Included by mesa_platform.c; every entry uses its serialized ownership. */
#ifndef CIUKI_NV_MESA_CPU_VIEWS_H
#define CIUKI_NV_MESA_CPU_VIEWS_H
static void *cpu_reserve(void *ctx, uint32_t bytes)
{
    (void)ctx;
    if (!platform.loaded || !bytes || (bytes & (PAGE_SIZE - 1))) return NULL;
    void *view = vmm_reserve_mmio(bytes);
    if (view) platform.cpu_views++;
    return view;
}
static int cpu_bind(void *ctx, void *view, const uint32_t *frames, uint32_t count, int iomem)
{
    (void)ctx;
    if (!view || !count || count > UINT32_MAX / PAGE_SIZE || !platform.cpu_views) return -EINVAL;
    if (!frames) { vmm_revoke_mmio(view, count * PAGE_SIZE); return 0; }
    if (!valid()) return -ENODEV;
    uint32_t cache = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t physical = frames[i], pte;
        if (physical & (PAGE_SIZE - 1)) return -EINVAL;
        if (iomem) {
            uint64_t base = (uint64_t)platform.view.bar1 + platform.heap_first;
            if (!platform.heap || physical < base || (uint64_t)physical + PAGE_SIZE > base + platform.heap_bytes) return -EACCES;
            pte = vmm_kernel_pte((uint32_t)(uintptr_t)platform.heap + (physical - (uint32_t)base));
        } else {
            if (physical < platform.pages_phys) return -EACCES;
            uint32_t page = (physical - platform.pages_phys) / PAGE_SIZE;
            if (page >= platform.pages_count || !platform.page_used[page] || !platform.pin.ticket) return -EACCES;
            pte = vmm_kernel_pte((uint32_t)(uintptr_t)P2V(physical));
        }
        if (!(pte & PTE_P) || (pte & ~0xfffu) != physical) return -EACCES;
        uint32_t bits = pte & (PTE_PCD | PTE_PWT);
        if (i && cache != bits) return -EACCES;
        cache = bits;
    }
    return vmm_replace_frames(view, count * PAGE_SIZE, frames, count, cache);
}
static void cpu_release(void *ctx, void *view, uint32_t bytes)
{
    (void)ctx;
    if (!view || !platform.cpu_views) { platform.lost = true; return; }
    vmm_release_mmio(view, bytes);
    platform.cpu_views--;
}
#endif
