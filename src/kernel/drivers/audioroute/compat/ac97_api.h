/* SPDX-License-Identifier: GPL-2.0-only */
#define DECLARE_BITMAP(n,b) unsigned long n[((b)+8*sizeof(unsigned long)-1)/(8*sizeof(unsigned long))]
#define snd_ac97_bus audioroute_snd_ac97_bus
#define snd_ac97_mixer audioroute_snd_ac97_mixer
#define snd_ac97_get_short_name audioroute_snd_ac97_get_short_name
#define snd_ac97_write audioroute_snd_ac97_write
#define snd_ac97_read audioroute_snd_ac97_read
#define snd_ac97_write_cache audioroute_snd_ac97_write_cache
#define snd_ac97_update audioroute_snd_ac97_update
#define snd_ac97_update_bits audioroute_snd_ac97_update_bits
#define snd_ac97_reset audioroute_snd_ac97_reset
#define snd_ac97_tune_hardware audioroute_snd_ac97_tune_hardware
#define snd_ac97_set_rate audioroute_snd_ac97_set_rate
#define snd_ac97_pcm_assign audioroute_snd_ac97_pcm_assign
#define snd_ac97_pcm_open audioroute_snd_ac97_pcm_open
#define snd_ac97_pcm_close audioroute_snd_ac97_pcm_close
#define snd_ac97_pcm_double_rate_rules audioroute_snd_ac97_pcm_double_rate_rules
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../../third_party/linux-audioroute/upstream/include/sound/ac97_codec.h"

#pragma clang diagnostic pop
