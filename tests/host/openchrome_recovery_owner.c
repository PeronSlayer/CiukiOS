/* Compile the production owner whole; expose only its setup seam and stop.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/drivers/video/unichrome/unichrome3d_owner.c"
void chrome_owner_device(struct uc3d_device *d,void *map,int handle,gen_t epoch)
{
    device=d;mapping=map;heap_claim=handle;claim_generation=epoch;
    if(d)d->memory=(struct uc3d_memory){0,memory_read,memory_write,enter,leave,memory_valid};
}
/* fx-chromefin part 14: the module exit's uc3d_probe_join reaps the probe
 * worker, which this composition never starts (probe_finished stays false).
 * fx-recland: g_current is the fbdev unit's (openchrome_recovery_fbdev.c,
 * exported by test_openchrome_ddx.py), the composition's one running task. */
void task_reap(struct task *t) { (void)t;__builtin_trap(); }
