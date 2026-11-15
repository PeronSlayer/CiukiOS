/* Private per-user MIDI scheme catalogue. SPDX-License-Identifier: MIT */
#ifndef DESK_MIDI_CONFIG_H
#define DESK_MIDI_CONFIG_H
#include <stdint.h>
#define MC_SCHEMES 16u
#define MC_INSTRUMENTS 16u
struct mc_scheme {char name[64];uint32_t channel[16];};
struct mc_instrument {char name[64];uint32_t endpoint;char definition[260];};
struct mc_config {
    unsigned present,custom,single,count,selected,instruments;
    struct mc_scheme schemes[MC_SCHEMES];
    struct mc_instrument instrument[MC_INSTRUMENTS];
};
void mc_default(struct mc_config *);
int mc_load(const char *,struct mc_config *);
int mc_save(const char *,const struct mc_config *);

#endif
