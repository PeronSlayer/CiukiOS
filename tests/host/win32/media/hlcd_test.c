/* fx-hlacc3 round 3: the MCI half of the 1998 Half-Life launcher's CD check
 * through the production MCI CD driver (sdk/win32/audio/mcicd.c).
 *
 * The launcher (hl.exe, read locally from the owner's installation and never
 * copied) opens "cdaudio" with MCI_OPEN_TYPE | MCI_OPEN_SHAREABLE, selects
 * MCI_FORMAT_TMSF with MCI_SET_TIME_FORMAT, asks MCI_STATUS_READY and then
 * MCI_STATUS_NUMBER_OF_TRACKS (MCI_STATUS_ITEM | MCI_WAIT), and for each
 * track from 1 to count-1 asks MCI_CDA_STATUS_TYPE_TRACK with MCI_TRACK: only
 * a dwReturn of exactly MCI_CDA_TRACK_AUDIO (0x440) makes it ask
 * MCI_STATUS_LENGTH of that track, whose dwReturn it compares with the
 * expected track lengths of its check list (packed MSF, minutes in the low
 * byte). Windows' MCI returns a track length in MSF when TMSF is selected
 * (Microsoft MCI_STATUS documentation; Wine dlls/mcicda MCICDA_Status) and
 * winmm strips an MCI_RESOURCE_RETURNED value to its low word (Wine
 * dlls/winmm mci.c MCI_CleanUp). The lengths below are authored, not the
 * game's.
 *
 * A data-only disc (QEMU's ide-cd always reports one data track, QEMU
 * hw/block/cdrom.c cdrom_read_toc) has one track: the launcher queries no
 * track and every audio entry of its list fails.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "mci_host.h"
#include "cd_model.h"

#define TRACKS 28u
static uint32_t frames_of(unsigned track) { return 4500u + 75u * 37u * track + 11u * track; }
static uint32_t packed_msf(uint32_t f) { return f / 4500u | (f / 75u % 60u) << 8 | (f % 75u) << 16; }

/* The launcher's sequence: returns the number of tracks (0 on failure) and
 * fills table[track] with the track's length for audio tracks, 0 otherwise. */
static unsigned launcher_table(uint32_t table[100]) {
  memset(table, 0, 100 * sizeof(table[0]));
  struct mci_open o = {.type = (uintptr_t)"cdaudio"};
  if (mciSendCommandA(0, MCI_OPEN, MCI_OPEN_TYPE | MCI_OPEN_SHAREABLE, (uintptr_t)&o)) return 0;
  struct mci_set set = {.time_format = MCI_FORMAT_TMSF};
  assert(!mciSendCommandA(o.device, MCI_SET, MCI_SET_TIME_FORMAT, (uintptr_t)&set));
  struct mci_status st = {.item = MCI_STATUS_READY};
  unsigned count = 0;
  if (!mciSendCommandA(o.device, MCI_STATUS, MCI_STATUS_ITEM | MCI_WAIT, (uintptr_t)&st) && st.value) {
    st = (struct mci_status){.item = MCI_STATUS_NUMBER_OF_TRACKS};
    if (!mciSendCommandA(o.device, MCI_STATUS, MCI_STATUS_ITEM | MCI_WAIT, (uintptr_t)&st) && st.value >= 1)
      count = (unsigned)st.value;
  }
  for (unsigned track = 1; track < count; track++) {
    st = (struct mci_status){.item = MCI_CDA_STATUS_TYPE_TRACK, .track = track};
    assert(!mciSendCommandA(o.device, MCI_STATUS, MCI_STATUS_ITEM | MCI_TRACK | MCI_WAIT, (uintptr_t)&st));
    if (st.value != MCI_CDA_TRACK_AUDIO) continue;
    st = (struct mci_status){.item = MCI_STATUS_LENGTH, .track = track};
    assert(!mciSendCommandA(o.device, MCI_STATUS, MCI_STATUS_ITEM | MCI_TRACK | MCI_WAIT, (uintptr_t)&st));
    table[track] = (uint32_t)st.value;
  }
  assert(!mciSendCommandA(o.device, MCI_CLOSE, MCI_WAIT, 0));
  return count;
}

int main(int argc, char **argv) {
  assert(argc == 3 && !hf_chdir(argv[1])); trace = fopen(argv[2], "w"); assert(trace);
  uint32_t table[100];
  /* QEMU ide-cd: one data track. */
  cd_load("data");
  assert(launcher_table(table) == 1);
  for (unsigned t = 0; t < 100; t++) assert(!table[t]);
  out("HLCD data-only tracks=1 audio_entries=0\n");
  cd_tick(); assert(!cd_model.handles);
  /* A mixed-mode game disc: data track 1, audio tracks 2..28. */
  cd_load("data");
  struct ciuki_media_cd_toc toc = {.generation = cd_model.generation + 1, .count = TRACKS, .first = 1, .last = TRACKS};
  uint32_t lba = 0;
  for (unsigned i = 0; i < TRACKS; i++) {
    toc.tracks[i].number = i + 1; toc.tracks[i].control = i ? 0 : 4; toc.tracks[i].start_lba = lba;
    lba += i ? frames_of(i + 1) : 189823u + 150u; /* data track, then a 2 s pregap */
  }
  toc.leadout_lba = lba;
  cd_model.toc = toc; cd_model.generation = toc.generation;
  assert(launcher_table(table) == TRACKS);
  assert(!table[1]); /* the data track: MCI_CDA_TRACK_OTHER, no length asked */
  for (unsigned t = 2; t < TRACKS; t++) {
    if (table[t] != packed_msf(frames_of(t))) fprintf(stderr, "track %u: %08x != %08x\n", t, table[t], packed_msf(frames_of(t)));
    assert(table[t] == packed_msf(frames_of(t)));
  }
  assert(!table[TRACKS]); /* the launcher never asks the last track */
  out("HLCD mixed tracks=%u audio_entries=%u track2=%08x\n", TRACKS, TRACKS - 2, table[2]);
  /* The type answers exactly, as the launcher compares them. */
  struct mci_open o = {.type = (uintptr_t)"cdaudio"};
  assert(!mciSendCommandA(0, MCI_OPEN, MCI_OPEN_TYPE | MCI_OPEN_SHAREABLE, (uintptr_t)&o));
  struct mci_status st = {.item = MCI_CDA_STATUS_TYPE_TRACK, .track = 1};
  assert(!mciSendCommandA(o.device, MCI_STATUS, MCI_STATUS_ITEM | MCI_TRACK | MCI_WAIT, (uintptr_t)&st) &&
         st.value == MCI_CDA_TRACK_OTHER);
  st = (struct mci_status){.item = MCI_CDA_STATUS_TYPE_TRACK, .track = TRACKS};
  assert(!mciSendCommandA(o.device, MCI_STATUS, MCI_STATUS_ITEM | MCI_TRACK | MCI_WAIT, (uintptr_t)&st) &&
         st.value == MCI_CDA_TRACK_AUDIO);
  assert(!mciSendCommandA(o.device, MCI_CLOSE, MCI_WAIT, 0));
  cd_destroy(); fclose(trace);
  assert(!live_allocations);
  puts("PASS Half-Life launcher CD check, MCI half: data-only disc no audio entries; mixed disc exact types and TMSF track lengths as MSF");
  return 0;
}
