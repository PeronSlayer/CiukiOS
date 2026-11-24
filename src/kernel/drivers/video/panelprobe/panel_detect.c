/* Early panel read, before any VGA driver owns these ports.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/registry.h>
#include <ciuki/display.h>
#include <ciuki/panel.h>
static uint8_t panel_in(void *ctx,uint16_t p) { (void)ctx;return inb(p); }
static void panel_out(void *ctx,uint16_t p,uint8_t v) { (void)ctx;outb(p,v); }
static bool panel_ports_free(void)
{
    for (unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if (r && r->type==RES_PORT && r->state!=RS_RELEASED && r->start<0x3e0 && r->end>0x3b0) return false;
    }
    return true;
}
static bool panel_bios_stale;
bool display_panel_bios_stale(void) { return panel_bios_stale; }
/* fx-panelbios: one record per panel correction after a video BIOS call
 * (phase names the path) or at the boot's BIOS synchronization. bios_ax/
 * bios_error are the get/set result; readback_ax/readback_error the
 * read-back after a successful set (0000h/0: it did not run), kept apart
 * (round 2). */
void display_panel_record(const char *phase, const struct ciuki_panel_fix *f)
{
    if (!f) return;
    klog("[display] panel_power phase=%s source=savage-registers cr6b=%02x sr31=%02x->%02x sr0d=%02x sr30=%02x sr08=%02x action=%s method=%s devices=%02x->%02x bios_ax=%04x bios_error=%d readback_ax=%04x readback_error=%d",
        phase ? phase : "-",f->power.cr6b,f->power.sr31,f->power.sr31_after,f->power.sr0d,f->power.sr30,f->power.sr08,
        ciuki_panel_action_name(f->power.action),ciuki_panel_method_name(f->method),
        f->devices_old,f->devices_new,f->bios_ax,f->bios_error,f->readback_ax,f->readback_error);
}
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
        /* fx-panelports: this read runs before sti() (core/main.c), where the
         * registry's activate/quiesce/release sequence cannot run (quiesce
         * needs IF=1), so a claim taken here was never released: it held
         * 3b0-3e0 for the whole session, the Savage driver's VGA claim and
         * LPT1 (3bc-3bf) failed with an overlap and 2D/3D acceleration was
         * off (T23 boots 9-10 of img45b, "port_claim_failed"). Single
         * threaded early boot: read only while no owner holds the range. */
        if (!panel_ports_free()) continue;
        uint16_t w=0,h=0;
        int found=savage ? ciuki_panel_savage(&io,&w,&h) : ciuki_panel_neomagic(&io,&w,&h);
        if (found) {
            g_boot.panel_width=w;g_boot.panel_height=h;
            g_boot.panel_source=savage ? CBI_PANEL_SAVAGE : CBI_PANEL_NEOMAGIC;
            /* fx-dosblack (T23 upd12p boots 66-67): the flat panel stayed
             * dark after a DOS full screen and across the kernel's warm
             * reboot (the POST did not relight it); only a power cycle did.
             * The active panel is switched on as
             * the upstream drivers' DPMS "on" does (ciuki/panel.h), before
             * anything is drawn; the record says what the boot found. */
            if (savage) {
                /* fx-panelbios: the video BIOS cannot be called this early
                 * (before sti, no firmware broker), so the register is the
                 * fallback here; display_panel_boot_sync tells the BIOS
                 * (4F14h, SavageSetPanelEnabled) once the broker runs. */
                struct ciuki_panel_power power;
                unsigned action=ciuki_panel_savage_power(&io,CIUKI_PANEL_POWER_ON,&power);
                panel_bios_stale=action==CIUKI_PANEL_ENABLED;
                klog("[display] panel_power phase=boot source=savage-registers cr6b=%02x sr31=%02x->%02x sr0d=%02x sr30=%02x sr08=%02x action=%s method=%s",
                    power.cr6b,power.sr31,power.sr31_after,power.sr0d,power.sr30,power.sr08,
                    ciuki_panel_action_name(action),action==CIUKI_PANEL_ENABLED ? "register" : "none");
            }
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
