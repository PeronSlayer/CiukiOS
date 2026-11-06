/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_RECORDER_WAV_H
#define CIUKI_RECORDER_WAV_H
#include <stdint.h>
#include <stdio.h>

#define REC_RATE 48000u
#define REC_FRAMES (REC_RATE * 60u)
struct rec_wav_format {
    unsigned rate, channels, bits, tag;
};
/* Private accessory helpers; no public SDK/ABI records. Negative errno on
 * failure. read leaves its output arguments untouched on failure. */
int rec_wav_read(FILE *, int16_t **pcm, unsigned *frames,
                 struct rec_wav_format *, unsigned *file_frames);
int rec_wav_write(FILE *, const int16_t *pcm, unsigned frames,
                  const struct rec_wav_format *, unsigned *file_frames);
struct rec_gsm;
struct rec_gsm *rec_gsm_begin(unsigned rate);
int rec_gsm_push(struct rec_gsm *,const int16_t *,unsigned frames);
int rec_gsm_matches(const struct rec_gsm *,const int16_t *,unsigned,const struct rec_wav_format *);
int rec_gsm_save(FILE *,const struct rec_gsm *,unsigned *file_frames);
#endif
