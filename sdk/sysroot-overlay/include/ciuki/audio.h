/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_SDK_AUDIO_H
#define CIUKI_SDK_AUDIO_H
#include <ciuki/abi.h>
#define __CIUKI_AUDIO_VERSION__ 1
int ciuki_devctl(int fd, uint32_t op, void *record, uint32_t size);
/* MIDI output on an O_WRONLY /dev/audio description. AUDIO_MIDI_SELECT
 * chooses an endpoint before writing; otherwise the preferred endpoint is
 * resolved at the first write. Returns the
 * number of accepted bytes, or -1 and errno. Retain a short batch's suffix. */
int ciuki_midi_write(int fd, const uint8_t *bytes, uint32_t size);
#endif
