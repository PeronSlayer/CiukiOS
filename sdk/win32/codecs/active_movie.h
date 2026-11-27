/* Private ActiveMovie parser/decoder boundary. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_ACTIVE_MOVIE_H
#define CIUKI_ACTIVE_MOVIE_H
#include "codec.h"
struct am_movie;
struct am_info {
  uint32_t width,height,frames,scale,rate,audio_frames,audio_rate,audio_channels;
};
/* Copies input; never retains caller storage. Limits are admission failures. */
struct am_movie *am_movie_open(const uint8_t *,uint32_t,struct am_info *);
void am_movie_close(struct am_movie *);
int am_movie_video(struct am_movie *,uint32_t,uint8_t *,uint32_t);
int am_movie_audio(struct am_movie *,uint32_t,uint32_t,uint8_t *);
#endif
