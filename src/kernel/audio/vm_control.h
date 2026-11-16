/* Internal producer/renderer lifecycle; no userspace ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_AUDIO_VM_CONTROL_H
#define CIUKI_AUDIO_VM_CONTROL_H
#include <stdbool.h>
#include <ciuki/dosvm.h>
/* Invalidate cached PCM/DAC/synth state, preserving consumer and gain.
 * Physical MIDI cleanup runs on the refill worker. No allocation/wait. */
void audio_vm_quiesce(struct dosvm_key, bool paused);
#endif
