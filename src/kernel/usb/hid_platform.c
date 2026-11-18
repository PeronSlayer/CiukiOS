/* fx-usbhid: kernel services under the Linux v6.12 HID port
 * (include/ciuki/hid_linux.h). Small objects come from the kernel heap;
 * larger ones (struct hid_device is about 4 KiB, a 256-key array field
 * several KiB) from whole contiguous pages, recorded in an 8-byte header.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/hid_linux.h>

struct header { uint32_t pages, phys; };
void *ciuki_hid_platform_alloc(size_t bytes)
{
    if (bytes > 64u * 1024u) return NULL;   /* no HID object needs more */
    size_t total = bytes + sizeof(struct header);
    struct header *h;
    if (total <= KHEAP_MAX_REQUEST) {
        h = (kzalloc)(total);
        if (!h) return NULL;
        h->pages = 0; h->phys = 0;
    } else {
        uint32_t pages = (uint32_t)((total + 4095u) / 4096u);
        uint32_t phys = pages == 1 ? pmm_alloc() : pmm_alloc_contig(pages);
        if (!phys) return NULL;
        mm_claim(phys, pages, MM_KERNEL);
        h = P2V(phys);
        memset(h, 0, (size_t)pages * 4096u);
        h->pages = pages; h->phys = phys;
    }
    return h + 1;
}
void ciuki_hid_platform_free(void *p)
{
    if (!p) return;
    struct header *h = (struct header *)p - 1;
    if (!h->pages) { kfree(h); return; }
    uint32_t phys = h->phys, pages = h->pages;
    for (uint32_t i = 0; i < pages; i++) mm_free(phys + i * 4096u, MM_KERNEL);
}
void ciuki_hid_platform_log(const char *line) { klog("%s", line); }
uint64_t ciuki_hid_platform_ms(void) { return g_ticks; }
