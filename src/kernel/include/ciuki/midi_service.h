/* fx-midisf: kernel side of the system MIDI synthesizer service.
 * Every function runs with audio_lock.service held (audio worker, MIDI
 * write/reset/close devctls, the DOS refill path); see midi_service.c. */
#ifndef CIUKI_MIDI_SERVICE_H
#define CIUKI_MIDI_SERVICE_H
#include <ciuki/abi.h>
#include <stdbool.h>
struct file_description;
bool midi_service_ready(void) __attribute__((weak));
unsigned midi_service_epoch(void) __attribute__((weak));
/* 0, -ENODEV (no renderer: use FM), -EAGAIN (retry the same byte later) or -EINVAL. */
int midi_service_byte(const void *owner,unsigned byte) __attribute__((weak));
void midi_service_close(const void *owner) __attribute__((weak));
/* Lock-free predicate for a POLL wait: an event or close is pending, or d no longer renders. */
bool midi_service_pending(const struct file_description *d) __attribute__((weak));
int midi_service_control(struct file_description *,struct ciuki_synth_batch *);
void midi_service_detach(struct file_description *);
/* Provided by audio_dev.c: wakes a renderer blocked in a POLL wait. */
void midi_service_signal(void) __attribute__((weak));
#endif
