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
/* Default-output byte router. Audio service lock protects this state too. */
struct midi_mapper {
    unsigned routes[16],all,current,pending,byte,opened;
    bool initialized,retry,system,sysex;
    unsigned remaining,status,fm_status,synth_status,synth_epoch;
    void *ports[3];
};
int midi_mapper_control(struct ciuki_midi_map *,bool) __attribute__((weak));
bool midi_mapper_enabled(void) __attribute__((weak));
int midi_mapper_init(struct midi_mapper *) __attribute__((weak));
int midi_mapper_gain(struct midi_mapper *,const void *,unsigned) __attribute__((weak));
int midi_mapper_byte(struct midi_mapper *,const void *,unsigned,void (*)(void *,unsigned),void *) __attribute__((weak));
void midi_mapper_close(struct midi_mapper *,const void *) __attribute__((weak));
#endif
