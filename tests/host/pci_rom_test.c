/* Shared ROM allocation/forwarding/shadow behavior on config/resource models.
 * SPDX-License-Identifier: GPL-2.0-only */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#define CIUKI_CPU_H
#define KERNEL_VBASE 0xc0000000u
static uint32_t irq_save(void);
static void irq_restore(uint32_t);
static void outl(uint16_t, uint32_t);
static void cpu_outw(uint16_t, uint16_t);
static uint32_t inl(uint16_t);
#include "src/kernel/core/pci_rom.c"

#define WINDOW 0xd0000000u
#define SIZE 0x20000u
struct ciuki_boot_info g_boot;
static struct pci_func funcs[5];
static uint32_t config[5][64], sizes[5][7], flags[5][7], original[5][64];
static unsigned nfuncs = 3, selected, selected_reg, locks, claims, maps, unmapped, quarantines, word_writes;
static struct resource resources[3];
static bool held, activated, restore_failed;
static uint8_t image[65536];
static void *mapping;
static void *shadow_window;
static const char *mode;
static int is(const char *s) { return !strcmp(mode, s); }
static uint32_t irq_save(void) { assert(!locks++); return 0x200; }
static void irq_restore(uint32_t f) { assert(f == 0x200 && locks-- == 1); }
static void outl(uint16_t port, uint32_t value)
{
    assert(locks == 1);
    if (port == 0xcf8) {
        selected = 99;
        for (unsigned i = 0; i < nfuncs; i++)
            if ((value & ~255u) == (0x80000000u | (uint32_t)funcs[i].bus << 16 |
                (uint32_t)funcs[i].dev << 11)) selected = i;
        assert(selected < nfuncs);
        selected_reg = (value & 255u) / 4;
        return;
    }
    assert(port == 0xcfc && selected == 0 && selected_reg == 0x30 / 4 && held && activated);
    if (is("rom-restore") && value == original[0][0x30 / 4]) { restore_failed = true; return; }
    config[selected][selected_reg] = value;
}
static void cpu_outw(uint16_t port, uint16_t value)
{
    assert(locks == 1 && port == 0xcfc && selected > 0 && selected_reg == 1 && held && activated);
    assert(selected == 1 || selected == 2);
    word_writes++;
    if (is("bridge-enable") && (value & 2)) return;
    if (is("bridge-restore") && !(value & 2)) { restore_failed = true; return; }
    config[selected][1] = (config[selected][1] & 0xffff0000u) | value;
}
static uint32_t inl(uint16_t port)
{
    assert(port == 0xcfc && locks == 1);
    return config[selected][selected_reg];
}
unsigned pci_count(void) { return nfuncs; }
bool pci_inventory_complete(void) { return !is("incomplete") && !is("shadow-incomplete"); }
const struct pci_func *pci_get(unsigned i) { return i < nfuncs ? &funcs[i] : NULL; }
uint32_t pci_bar_bytes(const struct pci_func *f, unsigned b) { return sizes[f - funcs][b]; }
uint32_t pci_bar_flags(const struct pci_func *f, unsigned b) { return flags[f - funcs][b]; }
unsigned registry_count(void) { return 1; }
const struct resource *registry_get(unsigned i) { assert(i < 3); return resources + i; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    assert(type == RES_MMIO && !held && !share && owner);
    claims++;
    if (is("shadow-conflict") && start == 0xc0000) return -EBUSY;
    assert((start == 0xc0000 && end == 0xd0000) ||
        (start >= WINDOW && end <= WINDOW + 0x100000 && end - start == SIZE && !(start & (SIZE - 1))));
    if (is("collision")) assert(start + SIZE <= WINDOW + 0xa0000);
    if (is("reserved")) assert(start + SIZE <= WINDOW + 0xc0000);
    resources[2] = (struct resource){.type = type, .start = start, .end = end, .owner = owner, .generation = 11, .state = RS_CLAIMED};
    held = true;
    return 2;
}
int registry_activate(int h, gen_t g) { assert(h == 2 && g == 11 && held && mapping); activated = true; return 0; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    assert(h == 2 && g == 11 && held && !mapping && proof(h,g));
    assert(!memcmp(config, original, sizeof(config)));
    activated = false;
    return 0;
}
int registry_release(int h, gen_t g) { assert(h == 2 && g == 11 && held && !mapping && !activated); held = false; return 0; }
int registry_quarantine(int h, gen_t g) { assert(h == 2 && g == 11 && held && !mapping); quarantines++; return 0; }
void *vmm_ioremap(uint32_t base, uint32_t bytes, int cache, int *applied)
{
    assert(base != 0xc0000); /* the real VMM refuses directly mapped legacy frames */
    assert(held && !mapping && base == resources[2].start && bytes <= sizeof(image) && cache == VMM_CACHE_UC);
    *applied = VMM_CACHE_UC;
    mapping = malloc(bytes); assert(mapping); memcpy(mapping, image, bytes); maps++;
    if (is("shadow-after-rom") && base != 0xc0000) ((uint8_t *)mapping)[0] = 0;
    return mapping;
}
void vmm_iounmap(void *p, uint32_t bytes) { assert(p == mapping && bytes <= sizeof(image)); free(p); mapping = NULL; unmapped++; }
uint32_t vmm_kernel_pte(uint32_t va)
{
    assert(va >= KERNEL_VBASE + 0xc0000 && va < KERNEL_VBASE + 0xd0000);
    return (va-KERNEL_VBASE) | PTE_P | (is("shadow-cache") ? 0 : PTE_PCD | PTE_PWT) | (is("shadow-pat") ? 0x80u : 0);
}
void *vmm_reserve_mmio(uint32_t bytes)
{
    assert(held && !mapping && !shadow_window && bytes==65536);
    if(is("shadow-map"))return NULL;
    shadow_window=malloc(bytes);assert(shadow_window);return shadow_window;
}
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t base,uint32_t bytes)
{
    assert(p==shadow_window && !mapping && capacity==65536 && base==0xc0000 && bytes==65536);
    if(is("shadow-replace"))return NULL;
    memcpy(p,image,bytes);mapping=p;maps++;return p;
}
void vmm_release_mmio(void *p,uint32_t bytes)
{
    assert(p==shadow_window && bytes==65536);
    if(mapping) { assert(mapping==p);unmapped++;mapping=NULL; }
    free(p);shadow_window=NULL;
}
static void setup(void)
{
    funcs[0] = (struct pci_func){.bus = 2, .dev = 1, .vendor = 0x10de, .device = 0x0110, .class_code = 3};
    funcs[1] = (struct pci_func){.bus = 1, .dev = 2, .vendor = 0x8086, .device = 0x1234, .class_code = 6, .subclass = 4, .header_type = 1};
    funcs[2] = funcs[1]; funcs[2].bus = 0; funcs[2].dev = 3;
    for (unsigned i = 0; i < nfuncs; i++) {
        config[i][0] = (uint32_t)funcs[i].device << 16 | funcs[i].vendor;
        config[i][1] = 0xa5000002u;
    }
    config[1][0x18/4] = 0x00020201;
    config[2][0x18/4] = 0x00020100;
    config[1][0x20/4] = config[2][0x20/4] = 0xd000d000;
    config[1][0x24/4] = config[2][0x24/4] = 0x0000fff0; /* disabled prefetch */
    sizes[0][PCI_BAR_ROM] = SIZE;
    flags[0][PCI_BAR_ROM] = PCI_RES_MEM | PCI_RES_UNSET;
    g_boot.kernel_start = 0x100000; g_boot.kernel_end = 0x200000;
    g_boot.e820_count = 1;
    g_boot.e820[0] = (struct ciuki_e820){.base = 0x100000, .length = 0x1ff00000, .type = CBI_E820_RAM};
    resources[0].state = RS_RELEASED;
    image[0] = 0x55; image[1] = 0xaa; image[0x18] = 0x20;
    memcpy(image + 0x20,"PCIR",4);
    image[0x24] = 0xde; image[0x25] = 0x10; image[0x26] = 0x10; image[0x27] = 0x01;
    image[0x30] = 1; image[0x35] = 0x80;
}
int main(int argc, char **argv)
{
    assert(argc == 2); mode = argv[1]; setup();
    bool shadow = !strncmp(mode,"shadow",6);
    if (shadow) {
        if (!is("shadow-after-rom")) sizes[0][PCI_BAR_ROM] = 0;
        config[0][1] |= 1;
        config[0][0x14/4] = 0xe0000000;
        sizes[0][1] = 0x1000000; flags[0][1] = PCI_RES_MEM;
        config[1][0x3c/4] = config[2][0x3c/4] = 8u << 16;
        g_boot.fb_phys = 0xe0000000;
    }
    if (is("collision")) {
        funcs[3] = (struct pci_func){.bus = 2, .dev = 4}; nfuncs++;
        sizes[3][0] = SIZE; flags[3][0] = PCI_RES_MEM;
        config[3][0x10/4] = WINDOW + 0xe0000;
        resources[0] = (struct resource){.type = RES_MMIO, .start = WINDOW + 0xa0000, .end = WINDOW + 0xe0000, .state = RS_ACTIVE};
    }
    if (is("reserved")) {
        g_boot.e820[1] = (struct ciuki_e820){.base = WINDOW + 0xc0000, .length = 0x40000, .type = 2}; g_boot.e820_count++;
    }
    if (is("no-space")) { g_boot.e820[1] = (struct ciuki_e820){.base = WINDOW, .length = 0x100000, .type = 2}; g_boot.e820_count++; }
    if (is("no-parent")) nfuncs = 1;
    if (is("cycle")) { funcs[2].bus = 2; config[2][0x18/4] = 0x00020102; }
    if (is("closed-window")) config[1][0x20/4] = 0x0000fff0;
    if (is("forward") || is("bridge-enable") || is("bridge-restore")) config[1][1] &= ~2u;
    if (is("shadow-not-primary")) config[0][1] &= ~1u;
    if (is("shadow-wrong-fb")) g_boot.fb_phys = 0xc0000000;
    if (is("shadow-no-vga-forward")) config[1][0x3c/4] = 0;
    if (is("shadow-wrong-device")) image[0x26]++;
    if (is("shadow-chain-device")) {
        memcpy(image+512,image,512);
        image[0x35]=0;image[512+0x26]++;
    }
    if (is("shadow-ambiguous")) { funcs[3] = funcs[0]; funcs[3].dev = 4; config[3][1] = 3; nfuncs++; }
    memcpy(original, config, sizeof(config));
    uint8_t out[65552]; memset(out, 0xcc, sizeof(out));
    int expected = 512;
    if (is("no-space") || is("no-parent") || is("cycle") || is("closed-window") || is("incomplete") || is("shadow-incomplete") ||
        is("bridge-enable") || is("shadow-not-primary") || is("shadow-wrong-fb") ||
        is("shadow-no-vga-forward") || is("shadow-wrong-device") || is("shadow-chain-device") ||
        is("shadow-ambiguous") || is("shadow-cache") || is("shadow-pat")) expected = -ENODEV;
    if (is("shadow-conflict")) expected = -EBUSY;
    if (is("shadow-map") || is("shadow-replace")) expected = -ENOMEM;
    if (is("bridge-restore") || is("rom-restore")) expected = -EIO;
    assert(pci_rom_copy(&funcs[0], out, 65536) == expected);
    if (expected > 0) assert(!memcmp(out, image, 512));
    for (unsigned i = expected > 0 || expected == -EIO ? 512 : 0; i < sizeof(out); i++) assert(out[i] == 0xcc);
    assert(!mapping && !shadow_window && !locks && maps == unmapped && claims <= 2);
    if (is("shadow-after-rom")) assert(claims == 2 && maps == 2);
    if (expected == -EIO) {
        assert(restore_failed && held && quarantines == 1 && pci_rom_idle() == -EBUSY);
        assert(pci_rom_copy(&funcs[0], out, 65536) == -EIO);
    } else {
        assert(!held && !activated && !quarantines && !pci_rom_idle());
        assert(!memcmp(config, original, sizeof(config)));
    }
    if (is("forward") || is("bridge-enable") || is("bridge-restore")) assert(word_writes == 2);
    fprintf(stderr,"shared PCI ROM %s: PASS\n",mode);
    return 0;
}
