/* fx-midisf: private Control Panel MIDI tab contract (midisf.inc, main.c).
 * SPDX-License-Identifier: MIT */
#ifndef CP_MIDISF_H
#define CP_MIDISF_H
#include "../desktop/soundfont.h"
#include "../desktop/midi_config.h"
enum {CP_SF_OPEN=9430,CP_SF_LIST,CP_SF_ADD,CP_SF_REMOVE,CP_SF_DEFAULT,CP_SF_TEST,
      CP_SF_REVERB,CP_SF_CHORUS,CP_SF_GAIN,CP_SF_SYSTEM,CP_SF_FILE,CP_SF_CONFIRM,CP_SF_TABS,
      CP_SF_FULL,CP_SF_FULL_CD};
enum {CP_SF_CATALOG=1,CP_SF_INSTALL,CP_SF_DELETE,CP_SF_SET,CP_SF_OPTIONS,CP_SF_PLAY,CP_MC_SAVE};
struct cp_sf_request {unsigned action,system;char path[260];struct sf_options options;struct mc_config mapper;};
/* active: the bank the synth uses (the user's choice or the bundled default). */
struct cp_sf_view {struct sf_entry fonts[SF_MAX_FONTS];struct sf_options options;char active[260];unsigned count;int error,admin;struct mc_config mapper;};
#endif
