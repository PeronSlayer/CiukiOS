/* Early panel read, before any VGA driver owns these ports.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/registry.h>
#include <ciuki/display.h>
#include <ciuki/panel.h>
static uint8_t panel_in(void *ctx,uint16_t p) { (void)ctx;return inb(p); }
static void panel_out(void *ctx,uint16_t p,uint8_t v) { (void)ctx;outb(p,v); }
void display_detect_panel(void)
{
    if (g_boot.flags&CBI_F_TEXT_MODE) return;
    const struct ciuki_panel_io io={0,panel_in,panel_out};
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (!p || p->class_code!=3 || p->subclass || !(p->command&1)) continue;
        bool savage=p->vendor==0x5333 && ((p->device>=0x8c10 && p->device<=0x8c13) ||
            p->device==0x8c22 || p->device==0x8c24 || p->device==0x8c26 ||
            (p->device>=0x8c2a && p->device<=0x8c2f) ||
            p->device==0x8d01 || p->device==0x8d02 || p->device==0x8d03 || p->device==0x8d04);
        bool neo=p->vendor==0x10c8 && (p->device==1 || p->device==2 || p->device==3 ||
            p->device==0x83 || p->device==4 || p->device==5 || p->device==0x25 || p->device==6 || p->device==0x16);
        if (!savage && !neo) continue;
        int claim=registry_claim(RES_PORT,0x3b0,0x3e0,"panel-detect",false);
        if (claim<0) continue;
        uint16_t w=0,h=0;
        int found=savage ? ciuki_panel_savage(&io,&w,&h) : ciuki_panel_neomagic(&io,&w,&h);
        const struct resource *r=registry_get(claim);
        if (r) (void)registry_release(claim,r->generation);
        if (found) {
            g_boot.panel_width=w;g_boot.panel_height=h;
            g_boot.panel_source=savage ? CBI_PANEL_SAVAGE : CBI_PANEL_NEOMAGIC;
            break;
        }
    }
    display_monitor_log();
}
/* The boot-log label of g_boot.panel_source (chip names stay in the driver tree). */
const char *display_panel_source_label(uint32_t source)
{
    return source==CBI_PANEL_SAVAGE ? "savage-registers" : source==CBI_PANEL_NEOMAGIC ? "neomagic-registers" :
           source==CBI_PANEL_VBE ? "vbe-panel" : 0;
}
