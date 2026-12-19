/* Native shutdown barrier, after application closure and storage_sync.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/power_source.h>
#include <ciuki/power_sleep.h>
extern int audio_power_quiesce(void);
extern int usb_power_quiesce(void);
extern int net_power_quiesce(void);
/* NDIS Shutdown is terminal, before the hardware fence, never standby.
 * Private optional bridge for kernels/harnesses without foreign drivers. */
extern void ndis_native_system_shutdown(void) __attribute__((weak));
extern bool input_power_resume_ready(void) __attribute__((weak));
/* fx-cardbus round 2 (drivers/pcmcia/kernel_hooks.c; weak for the
 * harnesses without the PC Card port): Linux's PM core phases for the
 * sockets. Suspend after USB (the CardBus functions' drivers stopped with
 * the network stage, children before their socket), before the disks;
 * the early resume right after the disks (sockets powered, headers of the
 * CardBus functions back before the network drivers resume), the
 * completion (socket_complete_resume: CardBus functions removed and added
 * again) after the network stage, which drops hot-plug events while asleep. */
extern bool pccard_power_resume_ready(void) __attribute__((weak));
extern int pccard_power_suspend(void) __attribute__((weak));
extern int pccard_power_resume_early(void) __attribute__((weak));
extern void pccard_power_resume_complete(void) __attribute__((weak));
/* Optional only for standalone host/provider harnesses. The kernel links
 * the DOS owner: return/capture it before touching device or firmware state. */
extern int dosvm_fullscreen_prepare_power(void) __attribute__((weak));
extern void dosvm_fullscreen_finish_power(void) __attribute__((weak));
/* fx-t34-reboot (core/power.c, drivers/fbdev.c; weak for the harnesses
 * without them): each terminal step leaves its black-box stage record
 * before it runs, and a restart stops the display accelerator. */
extern void power_shutdown_stage(const char *) __attribute__((weak));
/* standby (core/power.c; weak for the harnesses without it): one record per
 * reversible restore with each owner's result, so a failed Stand by names
 * the device (docs/validation/standby.md: an EIO with no owner named). */
extern void power_resume_record(int ata, int usb, int audio, int net, int result) __attribute__((weak));
extern void power_shutdown_display(void) __attribute__((weak));
/* fx-voodoo12 round 4, fx-integfix6 (ciuki/display_addin.h; weak for the
 * harnesses without drivers/video/addin.c): the terminal sequences end a 3D
 * add-in board session whose process is still there. Bounded, never a
 * refusal; a board records its own stage. Round 5 (point 1): not called
 * before standby; the board's binding records why (its upstream Windows 9x
 * driver has no suspend/resume handling). */
#include <ciuki/display_addin.h>
#pragma weak display_addin_power_down
static void stage(const char *name) { if (power_shutdown_stage) power_shutdown_stage(name); }
static bool display_terminal,display_held,display_preparing;
static unsigned sleep_stage;
static bool sleep_failed, sleep_preparing;
/* Atomic admission on the uniprocessor. No lock is held over owner I/O. */
static int terminal_begin(void)
{
    uint32_t f=irq_save();
    if(display_held || display_preparing || sleep_stage || sleep_preparing) {irq_restore(f);return -EBUSY;}
    display_terminal=true;irq_restore(f);return 0;
}
static int display_prepare(void)
{ return dosvm_fullscreen_prepare_power ? dosvm_fullscreen_prepare_power() : 0; }
static void display_resume(void)
{
    if (!display_terminal && !display_held && dosvm_fullscreen_finish_power) dosvm_fullscreen_finish_power();
}
/* ACPI must return a DOS hardware owner before saving the physical VBE
 * state, and retain inhibition until the restored desktop is published. */
int power_devices_display_prepare(void)
{
    uint32_t f=irq_save();
    if(display_held || display_terminal || display_preparing || sleep_stage || sleep_preparing) {
        irq_restore(f);return -EBUSY;
    }
    display_preparing=true;irq_restore(f);
    int e=display_prepare();
    f=irq_save();display_preparing=false;if(!e)display_held=true;irq_restore(f);
    if(e)display_resume();
    return e;
}
void power_devices_display_finish(void)
{if(display_held){display_held=false;display_resume();}}
/* Terminal forced-Off fence's first part: network, audio and USB.
 * Critical APM suspend uses power_devices_suspend/resume instead. Storage
 * is fenced separately by call 73 after this step. */
int power_devices_quiesce(void)
{
    int e=terminal_begin();if(e)return e;
    e = display_prepare();
    if (!e && display_addin_power_down) display_addin_power_down();
    if (!e && ndis_native_system_shutdown) ndis_native_system_shutdown();
    if (!e) e = net_power_quiesce();
    if (!e) e = audio_power_quiesce();
    if (!e) e = usb_power_quiesce();
    return e;
}
/* The terminal barrier of call 73 (orderly shutdown after storage_sync):
 * the same, then the ATA storage fence (review 3, finding 3): the channels
 * refuse new submissions and stop or revoke their bus mastering and
 * interrupts, so no disk DMA outlives it. Terminal for this boot. */
static struct power_refusal last_refusal;
static int refuse(uint32_t component, uint32_t instance, int e)
{
    if (e) last_refusal = (struct power_refusal){.component = component, .instance = instance, .error = e};
    return e;
}
int power_devices_quiesce_terminal(void)
{
    /* fx-hlautorun: the same steps as power_devices_quiesce, one at a time,
     * so the first one that refuses is named (call 73 QUERY, [power] record
     * and the logon screen's message). */
    last_refusal = (struct power_refusal){0};
    int e=refuse(CIUKI_POWER_COMPONENT_PROVIDER,0,terminal_begin());if(e)return e;
    stage("dos-display");
    e = refuse(CIUKI_POWER_COMPONENT_PROVIDER, 0, display_prepare());
    /* fx-t34-reboot: a restart returns the accelerator to its firmware
     * state after the DOS owner returned it (core/power.c; never a refusal). */
    if (!e && power_shutdown_display) power_shutdown_display();
    if (!e && display_addin_power_down) display_addin_power_down();
    if (!e) {
        stage("network");
        if (ndis_native_system_shutdown) ndis_native_system_shutdown();
        e = refuse(CIUKI_POWER_COMPONENT_NETWORK, 0, net_power_quiesce());
    }
    if (!e) { stage("audio"); e = refuse(CIUKI_POWER_COMPONENT_AUDIO, 0, audio_power_quiesce()); }
    if (!e) { stage("usb"); e = refuse(CIUKI_POWER_COMPONENT_USB, 0, usb_power_quiesce()); }
    if (!e) {
        /* The last durable record: the ATA fence stops the disk, then the
         * reset or the soft-off (power_stage.h POWER_STAGE_FINAL). */
        stage("disk");
        e = ata_power_quiesce();
        uint32_t channel = e ? ata_power_refused_channel(NULL) : 0;
        refuse(CIUKI_POWER_COMPONENT_DISK, channel == UINT32_MAX ? 0 : channel, e);
    }
    return e;
}
void power_devices_refusal(struct power_refusal *out)
{
    if (out) *out = last_refusal;
}
/* fx-hlautorun: call 73 shuts the boot log down with the storage flush, so
 * a refusal of the terminal quiesce reached only the serial line. Before
 * the flush, power.c asks which step would refuse whatever happens (a
 * quarantined owner, a stopped disk channel) and logs it while BOOT.LOG is
 * still written. Read-only: nothing is stopped here. */
int power_devices_quiesce_preflight(struct power_refusal *out)
{
    struct power_refusal r = {0};
    uint32_t channel = 0;
    if ((r.error = net_power_quiesce_blocked())) r.component = CIUKI_POWER_COMPONENT_NETWORK;
    else if ((r.error = audio_power_quiesce_blocked())) r.component = CIUKI_POWER_COMPONENT_AUDIO;
    else if ((r.error = usb_power_quiesce_blocked())) r.component = CIUKI_POWER_COMPONENT_USB;
    else if ((r.error = ata_power_quiesce_blocked(&channel))) {
        r.component = CIUKI_POWER_COMPONENT_DISK; r.instance = channel;
    }
    if (out) *out = r;
    return r.error;
}
/* Unlike S5, these owners keep all allocations and claims. A failed owner
 * rolls back its own partial work; this coordinator reverses earlier ones. */
void power_devices_resume_failed(void){sleep_failed=true;}
bool power_devices_resume_ready(void)
{
    return !display_terminal && !sleep_failed && (!input_power_resume_ready || input_power_resume_ready()) && net_power_resume_ready() && audio_power_resume_ready() &&
        usb_power_resume_ready() && (!pccard_power_resume_ready || pccard_power_resume_ready()) && ata_power_resume_ready();
}
/* fx-hangdiag (core/hangdiag.c), weak for harnesses without it. */
extern void hangdiag_suspend(void) __attribute__((weak));
extern void hangdiag_resume(void) __attribute__((weak));
int power_devices_resume(void)
{
    /* Each owner restores itself and resets what lost its context (USB:
     * controller reset and re-enumeration); its result is what stays lost. */
    int first = 0, ata = 0, usb = 0, audio = 0, net = 0, pccard = 0;
    unsigned stage_was = sleep_stage;
    if (sleep_stage >= 5 && (ata = ata_power_resume())) first = ata;
    if (sleep_stage >= 4 && pccard_power_resume_early && (pccard = pccard_power_resume_early()) && !first) first = pccard;
    if (sleep_stage >= 3 && (usb = usb_power_resume()) && !first) first = usb;
    if (sleep_stage >= 2 && (audio = audio_power_resume()) && !first) first = audio;
    if (sleep_stage >= 1 && (net = net_power_resume()) && !first) first = net;
    if (stage_was >= 4 && pccard_power_resume_complete) pccard_power_resume_complete();
    sleep_stage = 0;
    if (hangdiag_resume) hangdiag_resume();   /* fx-hangdiag: no-op unless suspended */
    if (first) sleep_failed = true;
    if (stage_was && power_resume_record) power_resume_record(ata, usb, audio, net, first);
    display_resume();
    return first;
}
int power_devices_suspend(void)
{
    uint32_t f=irq_save();
    if (sleep_stage || sleep_preparing || display_preparing) {irq_restore(f);return -EBUSY;}
    if(display_terminal) {irq_restore(f);return -ENOTSUP;}
    sleep_preparing=true;irq_restore(f);
    if (!power_devices_resume_ready()) {sleep_preparing=false;return -ENOTSUP;}
    int e = display_held ? 0 : display_prepare();
    if (e) { display_resume(); sleep_preparing = false; return e; }
    e = net_power_suspend();
    if (!e) { sleep_stage = 1; e = audio_power_suspend(); }
    if (!e) { sleep_stage = 2; e = usb_power_suspend(); }
    if (!e) { sleep_stage = 3; e = pccard_power_suspend ? pccard_power_suspend() : 0; }
    if (!e) { sleep_stage = 4; e = ata_power_suspend(); }
    if (!e) {
        sleep_stage = 5; sleep_preparing = false;
        /* fx-hangdiag: no TCO count or perfctr NMI across firmware sleep. */
        if (hangdiag_suspend) hangdiag_suspend();
        return 0;
    }
    int r = power_devices_resume();
    sleep_preparing = false;
    return r ? r : e;
}
