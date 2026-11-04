/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_RECORDER_WAV_H
#define CIUKI_RECORDER_WAV_H
#include <stdint.h>
#include <stdio.h>

#define REC_RATE 48000u
#define REC_FRAMES (REC_RATE * 60u)
struct rec_wav_format {
    unsigned rate, channels, bits;
};
/* Private accessory helpers; no public SDK/ABI records. Negative errno on
 * failure. read leaves its output arguments untouched on failure. */
int rec_wav_read(FILE *, int16_t **pcm, unsigned *frames,
                 struct rec_wav_format *, unsigned *file_frames);
int rec_wav_write(FILE *, const int16_t *pcm, unsigned frames,
                  const struct rec_wav_format *, unsigned *file_frames);
#endif
