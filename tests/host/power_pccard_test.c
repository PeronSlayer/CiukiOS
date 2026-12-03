/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the production standby transaction
 * (src/kernel/core/power_quiesce.c) with the PC Card stage present
 * (drivers/pcmcia/kernel_hooks.c in the kernel; weak in the other
 * harnesses, which keep their orders). Linux's PM core order mapped onto
 * the fixed stages: the PC Card sockets suspend after the network (the
 * CardBus functions' drivers, children of the sockets), the audio and USB
 * owners, before the disks; they come back right after the disks (sockets
 * powered, CardBus headers restored before the network drivers resume) and
 * complete (CardBus functions re-added) after the network. A refusal at
 * every boundary rolls back in reverse; the PC Card readiness gates Stand by. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#define CIUKI_CPU_H
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static char order[32];
static unsigned used;
static int fail, resume_fail;
static bool pccard_ready = true;
static int step(char c, int stage) { order[used++] = c; order[used] = 0; return fail == stage ? -EIO : 0; }
bool net_power_resume_ready(void) { return true; }
bool audio_power_resume_ready(void) { return true; }
bool usb_power_resume_ready(void) { return true; }
bool ata_power_resume_ready(void) { return true; }
int net_power_suspend(void) { return step('N', 1); }
int audio_power_suspend(void) { return step('A', 2); }
int usb_power_suspend(void) { return step('U', 3); }
int ata_power_suspend(void) { return step('D', 5); }
int net_power_resume(void) { step('n', 0); return 0; }
int audio_power_resume(void) { step('a', 0); return 0; }
int usb_power_resume(void) { step('u', 0); return 0; }
int ata_power_resume(void) { step('d', 0); return 0; }
int net_power_quiesce(void) { return 0; }
int audio_power_quiesce(void) { return 0; }
int usb_power_quiesce(void) { return 0; }
int ata_power_quiesce(void) { return 0; }
uint32_t ata_power_refused_channel(const char **cause) { if (cause) *cause = ""; return 0; }
int net_power_quiesce_blocked(void) { return 0; }
int audio_power_quiesce_blocked(void) { return 0; }
int usb_power_quiesce_blocked(void) { return 0; }
int ata_power_quiesce_blocked(uint32_t *channel) { (void)channel; return 0; }
static int record_result = 99;
void power_resume_record(int ata, int usb, int audio, int net, int result) __attribute__((weak));
void power_resume_record(int ata, int usb, int audio, int net, int result)
{ (void)ata; (void)usb; (void)audio; (void)net; record_result = result; }
#include "../../src/kernel/core/power_quiesce.c"
/* defined after the weak declarations, as the kernel links them */
bool pccard_power_resume_ready(void) { return pccard_ready; }
int pccard_power_suspend(void) { return step('P', 4); }
int pccard_power_resume_early(void) { step('p', 0); return resume_fail == 4 ? -EIO : 0; }
void pccard_power_resume_complete(void) { step('c', 0); }
int dosvm_fullscreen_prepare_power(void) { return 0; }
void dosvm_fullscreen_finish_power(void) { }
int main(void)
{
    used = 0; assert(!power_devices_suspend() && !strcmp(order, "NAUPD"));
    used = 0; assert(!power_devices_resume() && !strcmp(order, "dpuanc"));
    /* a refusal at every boundary: the earlier owners resume in reverse;
     * the PC Card completion runs only when its suspend had completed */
    const char *failed[] = { "", "N", "NAn", "NAUan", "NAUPuan", "NAUPDpuanc" };
    for (fail = 1; fail <= 5; fail++) {
        used = 0; order[0] = 0;
        assert(power_devices_suspend() == -EIO && !strcmp(order, failed[fail]));
        assert(power_devices_resume_ready());
    }
    fail = 0;
    /* the sockets' readiness gates Stand by */
    pccard_ready = false; used = 0;
    assert(!power_devices_resume_ready() && power_devices_suspend() == -ENOTSUP && !used);
    pccard_ready = true;
    /* a failed early resume is the transaction's result and disables sleep */
    used = 0; assert(!power_devices_suspend()); resume_fail = 4;
    assert(power_devices_resume() == -EIO && !strcmp(order, "NAUPDdpuanc") && record_result == -EIO);
    assert(!power_devices_resume_ready());
    puts("PASS power pccard: NAUPD / dpuanc order, reverse rollback at every boundary, readiness gate, failed resume disables sleep");
    return 0;
}
