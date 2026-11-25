#include "boot_buffers_fixture.h"
/* f4-05 host build of audio/vm_source.c, audio/opl3.c and audio/mixer.c as
 * their own translation units beside the DOS VM harness: the harness is
 * single-threaded; share its fake physical IF with the VM code where that
 * harness is linked. Renderer-only fixtures need no IRQ transport.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VM_AUDIO_SHIM_H
#define CIUKI_VM_AUDIO_SHIM_H
#define CIUKI_CPU_H
#include <stdint.h>
extern uint32_t vm_audio_host_irq_save(void) __attribute__((weak));
extern void vm_audio_host_irq_restore(uint32_t) __attribute__((weak));
static inline uint32_t irq_save(void)
{ return vm_audio_host_irq_save ? vm_audio_host_irq_save() : 0; }
static inline void irq_restore(uint32_t flags)
{ if (vm_audio_host_irq_restore) vm_audio_host_irq_restore(flags); }
#endif
