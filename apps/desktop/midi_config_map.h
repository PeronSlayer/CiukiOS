/* Private MIDI Mapper publication record. SPDX-License-Identifier: MIT */
#ifndef DESK_MIDI_CONFIG_MAP_H
#define DESK_MIDI_CONFIG_MAP_H
#include "midi_config.h"
#include <ciuki/abi.h>
static inline void mc_map(const struct mc_config *c,struct ciuki_midi_map *m)
{
    *m=(struct ciuki_midi_map){.version=1,.size=sizeof(*m),.enabled=c->present};
    for(unsigned i=0;i<16;i++)m->channel[i]=c->custom ? c->schemes[c->selected].channel[i] : c->single;
}
#endif
