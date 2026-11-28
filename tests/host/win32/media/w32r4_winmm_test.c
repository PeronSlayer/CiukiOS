/* fx-gap61 w32r4: the WINMM functions ported from Wine 10.0 in round 4, on
 * the production midi.c/wave.c/mci.c/mcicmd.c with the shared MCI host model
 * (mci_host.c: time advances only in Sleep). Checks follow Wine 10.0
 * dlls/winmm/tests/midi.c (test_midiStream: player clock and positions,
 * test_position type conversions) and the behaviour of dlls/winmm/winmm.c,
 * mci.c. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "mci_host.h"
uint32_t midiOutOpen(uintptr_t *, uint32_t, uintptr_t, uintptr_t, uint32_t);
uint32_t midiOutClose(uintptr_t);
uint32_t midiOutGetNumDevs(void);
uint32_t midiOutPrepareHeader(uintptr_t, void *, uint32_t);
uint32_t midiOutUnprepareHeader(uintptr_t, void *, uint32_t);
uint32_t midiOutMessage(uintptr_t, uint32_t, uintptr_t, uintptr_t);
uint32_t midiInMessage(uintptr_t, uint32_t, uintptr_t, uintptr_t);
uint32_t midiStreamOpen(uintptr_t *, uint32_t *, uint32_t, uintptr_t, uintptr_t, uint32_t);
uint32_t midiStreamClose(uintptr_t);
uint32_t midiStreamOut(uintptr_t, void *, uint32_t);
uint32_t midiStreamRestart(uintptr_t);
uint32_t midiStreamPause(uintptr_t);
uint32_t midiStreamStop(uintptr_t);
uint32_t midiStreamProperty(uintptr_t, uint32_t *, uint32_t);
uint32_t midiStreamPosition(uintptr_t, uint32_t *, uint32_t);
uintptr_t mciGetDriverData(uint32_t);
BOOL mciSetDriverData(uint32_t, uintptr_t);
BOOL mciDriverNotify(uintptr_t, uint32_t, uint32_t);
uint32_t mciDriverYield(uint32_t);
uint32_t mciLoadCommandResource(void *, const WCHAR *, uint32_t);
BOOL mciFreeCommandResource(uint32_t);
extern unsigned mci_notifications, mci_last_notify;

uint32_t midiConnect(uintptr_t,uintptr_t,void *);
uint32_t midiDisconnect(uintptr_t,uintptr_t,void *);
uint32_t midiOutCachePatches(uintptr_t,uint32_t,uint16_t *,uint32_t);
uint32_t midiOutCacheDrumPatches(uintptr_t,uint32_t,uint16_t *,uint32_t);
static int failures;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);              \
      failures++;                                                              \
    }                                                                          \
  } while (0)

/* ---- RCDATA command tables (kernel32 resource model) ---- */
static uint8_t good_table[128], truncated_table[16];
static uint32_t good_bytes;
static int resource_good, resource_truncated;
static uint32_t put_entry(uint8_t *p, const char *verb, uint32_t value, uint16_t id) {
  uint32_t at = 0;
  for (; *verb; verb++, at += 2)
    p[at] = (uint8_t)*verb, p[at + 1] = 0;
  p[at] = p[at + 1] = 0;
  at += 2;
  memcpy(p + at, &value, 4);
  memcpy(p + at + 4, &id, 2);
  return at + 6;
}
static int wide_is(const WCHAR *w, const char *s) {
  for (; *s; s++, w++)
    if (*w != (WCHAR)*s)
      return 0;
  return !*w;
}
void *FindResourceW(void *module, const WCHAR *name, const WCHAR *type) {
  (void)module;
  if ((uintptr_t)type != 10)
    return 0;
  if (wide_is(name, "TABLE"))
    return &resource_good;
  if (wide_is(name, "BROKEN"))
    return &resource_truncated;
  return 0;
}
void *LoadResource(void *module, void *resource) {
  (void)module;
  return resource;
}
void *LockResource(void *memory) {
  return memory == &resource_good ? (void *)good_table : (void *)truncated_table;
}
DWORD SizeofResource(void *module, void *resource) {
  (void)module;
  return resource == &resource_good ? good_bytes : sizeof(truncated_table);
}
static void command_tables(void) {
  /* MCI_COMMAND_HEAD 0, MCI_END_COMMAND 3, MCI_END_COMMAND_LIST 6 */
  uint32_t at = 0;
  at += put_entry(good_table + at, "open", 0x803, 0);
  at += put_entry(good_table + at, "", 0, 3);
  at += put_entry(good_table + at, "close", 0x804, 0);
  at += put_entry(good_table + at, "", 0, 3);
  at += put_entry(good_table + at, "", 0, 6);
  good_bytes = at;
  put_entry(truncated_table, "open", 0x803, 0); /* no end marker inside */
  static const WCHAR table[] = {'T', 'A', 'B', 'L', 'E', 0}, broken[] = {'B', 'R', 'O', 'K', 'E', 'N', 0},
                     missing[] = {'N', 'O', 'N', 'E', 0};
  /* Table 0 is the core table: the first driver table is 1, there are 20. */
  uint32_t loaded[19];
  for (unsigned i = 0; i < 19; i++) {
    loaded[i] = mciLoadCommandResource(0, table, 0x200 + i);
    CHECK(loaded[i] == i + 1);
  }
  CHECK(mciLoadCommandResource(0, table, 0x300) == 0xffffu); /* MCI_NO_COMMAND_TABLE */
  CHECK(mciFreeCommandResource(7));
  CHECK(!mciFreeCommandResource(7));
  CHECK(mciLoadCommandResource(0, table, 0x301) == 7);
  CHECK(!mciFreeCommandResource(0) && !mciFreeCommandResource(20) && !mciFreeCommandResource(0xffff));
  for (unsigned i = 0; i < 19; i++)
    CHECK(mciFreeCommandResource(loaded[i]));
  CHECK(mciLoadCommandResource(0, missing, 0) == 0xffffu);
  CHECK(mciLoadCommandResource(0, broken, 0) == 0xffffu);
  CHECK(mciLoadCommandResource(0, table, 0) == 1 && mciFreeCommandResource(1));
  printf("TRACE w32r4 mciLoadCommandResource/mciFreeCommandResource: tables 1-19, core 0 kept, missing/truncated refused\n");
}

/* ---- MCI driver services ---- */
static uint32_t yield_id, yield_data, yields;
static uint32_t W32API yield_proc(uint32_t id, uint32_t data) {
  yield_id = id, yield_data = data, yields++;
  return 0x55;
}
static void driver_services(void) {
  char result[64];
  CHECK(!mciSendStringA("open tone.wav type waveaudio alias drv", result, sizeof(result), 0));
  uint32_t id = mciGetDeviceIDA("drv");
  CHECK(id);
  CHECK(mciGetDriverData(id) == 0);
  CHECK(mciSetDriverData(id, 0x12345678u));
  CHECK(mciGetDriverData(id) == 0x12345678u);
  CHECK(!mciSetDriverData(id + 7, 1) && mciGetDriverData(id + 7) == 0);
  CHECK(!mciSetDriverData(0, 1) && mciGetDriverData(0) == 0);
  unsigned before = mci_notifications;
  CHECK(mciDriverNotify(0x4321, id, 1 /* MCI_NOTIFY_SUCCESSFUL */));
  CHECK(mci_notifications == before + 1 && mci_last_notify == 1);
  CHECK(mciDriverNotify(0x4321, id, 4 /* MCI_NOTIFY_ABORTED */) && mci_last_notify == 4);
  CHECK(mciDriverYield(id) == 0 && !yields); /* no yield procedure */
  CHECK(mciSetYieldProc(id, (uintptr_t)yield_proc, 0xbeef));
  CHECK(mciDriverYield(id) == 0x55 && yields == 1 && yield_id == id && yield_data == 0xbeef);
  CHECK(mciDriverYield(id + 7) == 0 && yields == 1);
  CHECK(!mciSendStringA("close drv", result, sizeof(result), 0));
  CHECK(mciGetDriverData(id) == 0 && !mciSetDriverData(id, 2));
  printf("TRACE w32r4 mciGetDriverData/mciSetDriverData/mciDriverNotify/mciDriverYield: per device, MM_MCINOTIFY, yield procedure\n");
}

/* ---- MIDI driver messages ---- */
static void midi_messages(void) {
  uintptr_t h = 0;
  CHECK(!midiOutOpen(&h, 0, 0, 0, 0) && h);
  uint32_t volume = 0;
  CHECK(midiOutMessage(h, 11 /* MODM_SETVOLUME */, 0x80004000u, 0) == 0);
  CHECK(midiOutMessage(h, 10 /* MODM_GETVOLUME */, (uintptr_t)&volume, 0) == 0 && volume == 0x80004000u);
  CHECK(midiOutMessage(h, 11, 0xffffffffu, 0) == 0);
  CHECK(midiOutMessage(h, 7 /* MODM_DATA */, 0x00403c90u, 0) == 0);
  uint8_t caps[52] = {0};
  CHECK(midiOutMessage(h, 2 /* MODM_GETDEVCAPS */, (uintptr_t)caps, sizeof(caps)) == 0 &&
        !strcmp((char *)caps + 8, "CiukiOS Wavetable Synth"));
  CHECK(midiOutMessage(h, 1 /* MODM_GETNUMDEVS */, 0, 0) == midiOutGetNumDevs());
  CHECK(midiOutMessage(h, 3 /* MODM_OPEN */, 0, 0) == 8 && midiOutMessage(h, 4 /* MODM_CLOSE */, 0, 0) == 8);
  CHECK(midiOutMessage(h, 12 /* MODM_CACHEPATCHES */, 0, 0) == 8 && midiOutMessage(h, 0x4000, 0, 0) == 8);
  struct {
    char *data;
    uint32_t bytes, recorded;
    uintptr_t user;
    uint32_t flags;
    void *next;
    uintptr_t reserved;
    uint32_t offset;
    uintptr_t extra[8];
  } hdr = {0};
  char sysex[] = {(char)0xf0, 0x7e, 0x7f, 0x09, 0x01, (char)0xf7};
  hdr.data = sysex, hdr.bytes = hdr.recorded = sizeof(sysex);
  CHECK(midiOutMessage(h, 5 /* MODM_PREPARE */, (uintptr_t)&hdr, sizeof(hdr)) == 0 && (hdr.flags & 2));
  CHECK(midiOutMessage(h, 8 /* MODM_LONGDATA */, (uintptr_t)&hdr, sizeof(hdr)) == 0);
  for (unsigned i = 0; i < 100 && !(hdr.flags & 1); i++)
    Sleep(5);
  CHECK(hdr.flags & 1); /* MHDR_DONE */
  CHECK(midiOutMessage(h, 6 /* MODM_UNPREPARE */, (uintptr_t)&hdr, sizeof(hdr)) == 0 && !(hdr.flags & 2));
  CHECK(midiOutMessage(h, 9 /* MODM_RESET */, 0, 0) == 0);
  /* Without a handle: Wine's MODM_GETNUMDEVS answer, device IDs get the
   * physical-feature queries, anything else is an invalid handle. */
  uint32_t value = 77, second = 77;
  CHECK(midiOutMessage(0x5a5a5a5au, 1, (uintptr_t)&value, 0) == 0 && value == midiOutGetNumDevs());
  CHECK(midiOutMessage(0x5a5a5a5au, 7, 0, 0) == 5);
  value = 77;
  CHECK(midiOutMessage(0, 0x802 /* DRV_QUERYDEVNODE */, (uintptr_t)&value, 0) == 0 && value == 0);
  value = 77;
  CHECK(midiOutMessage(0xffffffffu, 0x2015 /* DRVM_MAPPER_PREFERRED_GET */, (uintptr_t)&value, (uintptr_t)&second) == 0 &&
        value == 0xffffffffu && second == 0);
  char name[16];
  memset(name, 'x', sizeof(name));
  CHECK(midiOutMessage(0, 0x801 /* DRV_QUERYDRVENTRY */, (uintptr_t)name, sizeof(name)) == 0 && !strcmp(name, "winmm.dll"));
  CHECK(midiOutMessage(0, 0x805 /* DRV_QUERYMAPPABLE */, 0, 0) == 0);
  CHECK(midiOutMessage(0, 0x80d /* DRV_QUERYDEVICEINTERFACESIZE */, (uintptr_t)&value, 0) == 8);
  CHECK(midiOutMessage(0, 0x7777, 0, 0) == 11);
  CHECK(!(w32_u32(caps+48)&4u)); /* no MIDICAPS_CACHE */
  uint16_t patches[128]={1},before[128];memcpy(before,patches,sizeof(patches));
  for(unsigned mode=1;mode<=4;mode++) {
    CHECK(midiOutCachePatches(h,0,patches,mode)==8);
    CHECK(midiOutCacheDrumPatches(h,0,patches,mode)==8);
    CHECK(!memcmp(before,patches,sizeof(patches)));
  }
  CHECK(midiOutCachePatches(h,0,0,1)==11 && midiOutCachePatches(h,0,patches,0)==10);
  CHECK(midiOutCacheDrumPatches(h,0,patches,5)==10);
  CHECK(midiOutCachePatches(0,0,patches,1)==5 && midiOutCacheDrumPatches(0,0,patches,1)==5);
  CHECK(midiConnect(0,h,0)==5 && midiConnect(h,0,0)==5);
  CHECK(midiConnect(h,h,0)==8 && midiDisconnect(h,h,0)==8);
  CHECK(midiConnect(h,h,(void *)1)==11);
  CHECK(!midiOutClose(h));
  CHECK(midiDisconnect(h,h,0)==5 && midiOutCachePatches(h,0,patches,1)==5);
  CHECK(midiOutMessage(h, 7, 0x00403c90u, 0) != 0); /* closed handle */
  /* midiInMessage: no MIDI input handle exists. */
  CHECK(midiInMessage(0, 62 /* MIDM_RESET */, 0, 0) == 5 && midiInMessage(0x1234, 55, 0, 0) == 5);
  printf("TRACE w32r4 midiOutMessage/midiInMessage: MODM_* to the driver, OPEN/CLOSE refused, device-ID features\n");
}

/* ---- midiStreamPosition (Wine test_midiStream "player time clock") ---- */
static uint32_t position(uintptr_t h, uint32_t type, uint32_t *out_type) {
  uint32_t t[3] = {type, 0xdeadbeefu, 0};
  uint32_t r = midiStreamPosition(h, t, 12);
  if (out_type)
    *out_type = t[0];
  return r || (!out_type && t[0] != type) ? 0xffffffffu : t[1];
}
static void stream_position(void) {
  uintptr_t h = 0;
  uint32_t device = 0, kind;
  CHECK(!midiStreamOpen(&h, &device, 1, 0, 0, 0) && h);
  uint32_t t[3] = {1, 0, 0};
  CHECK(midiStreamPosition(h, t, 11) == 11 && midiStreamPosition(h, 0, 12) == 11);
  CHECK(midiStreamPosition(0x1234, t, 12) == 5);
  CHECK(position(h, 1, 0) == 0);
  uint32_t prop[2] = {8, 24}; /* MIDIPROPTIMEDIV: 24 PPQN */
  CHECK(!midiStreamProperty(h, prop, 0x80000001u)); /* MIDIPROP_SET | MIDIPROP_TIMEDIV */
  uint32_t events[6] = {0, 0, 0x02u << 24 | 0x40000000u, 12, 0, 0x02u << 24 | 0x40000000u}; /* strmNopsWithDelta */
  struct {
    char *data;
    uint32_t bytes, recorded;
    uintptr_t user;
    uint32_t flags;
    void *next;
    uintptr_t reserved;
    uint32_t offset;
    uintptr_t extra[8];
  } hdr = {.data = (char *)events, .bytes = sizeof(events), .recorded = sizeof(events)};
  CHECK(!midiOutPrepareHeader(h, &hdr, sizeof(hdr)) && !midiStreamOut(h, &hdr, sizeof(hdr)));
  CHECK(position(h, 1, 0) == 0);
  CHECK(!midiStreamRestart(h));
  Sleep(50);
  CHECK(!midiStreamPause(h));
  uint32_t ms = position(h, 1, 0);
  CHECK(ms >= 45 && ms < 70);
  Sleep(100);
  CHECK(position(h, 1, 0) == ms); /* the clock stops while paused */
  CHECK(!midiStreamRestart(h));
  Sleep(10);
  uint32_t later = position(h, 1, 0), ticks = position(h, 0x20, 0);
  CHECK(later > ms && later < ms + 30);
  CHECK(ticks > 0 && ticks < 12); /* TIME_TICKS is continuous between events */
  for (unsigned i = 0; i < 200 && !(hdr.flags & 1); i++)
    Sleep(5);
  CHECK(hdr.flags & 1);
  CHECK(!midiStreamPause(h));
  ms = position(h, 1, 0);
  CHECK(ms >= 250 - 15 && ms <= 250 + 30); /* 12 ticks at 120 BPM, 24 PPQN */
  prop[1] = 250000; /* 240 BPM */
  CHECK(!midiStreamProperty(h, prop, 0x80000002u)); /* MIDIPROP_SET | MIDIPROP_TEMPO */
  ticks = position(h, 0x20, 0);
  CHECK(ticks >= 12 && ticks < 15); /* a tempo change does not change elapsed ticks */
  CHECK(position(h, 0x10, 0) == (ticks + 24 / 8) / (24 / 4)); /* TIME_MIDI song pointer */
  CHECK(!midiOutUnprepareHeader(h, &hdr, sizeof(hdr)));
  CHECK(!midiStreamStop(h));
  CHECK(position(h, 1, 0) == 0 && position(h, 0x20, 0) == 0);
  /* test_position: requested type -> answered type (PPQN division). */
  static const uint32_t conversions[][2] = {{1, 1}, {0x20, 0x20}, {0x10, 0x10}, {8, 1}, {2, 1}, {4, 1}, {0x40, 1}};
  for (unsigned i = 0; i < sizeof(conversions) / sizeof(conversions[0]); i++) {
    position(h, conversions[i][0], &kind);
    CHECK(kind == conversions[i][1]);
  }
  prop[1] = 0xe204; /* SMPTE 30 fps, 4 ticks per frame */
  CHECK(!midiStreamProperty(h, prop, 0x80000001u));
  position(h, 0x10, &kind);
  CHECK(kind == 1); /* TIME_MIDI needs a PPQN division: TIME_MS */
  position(h, 0x20, &kind);
  CHECK(kind == 0x20);
  CHECK(!midiStreamClose(h));
  uintptr_t plain = 0;
  CHECK(!midiOutOpen(&plain, 0, 0, 0, 0));
  CHECK(midiStreamPosition(plain, t, 12) == 5); /* not a stream handle */
  CHECK(!midiOutClose(plain));
  printf("TRACE w32r4 midiStreamPosition: clock stops while paused, ticks continuous, song pointer, stop resets, type conversions\n");
}

int main(int argc, char **argv) {
  if (argc != 3 || hf_chdir(argv[1])) {
    fprintf(stderr, "usage: w32r4_winmm_test fixture-dir trace\n");
    return 2;
  }
  trace = fopen(argv[2], "w");
  if (!trace)
    return 2;
  command_tables();
  driver_services();
  midi_messages();
  stream_position();
  for (int i = 0; i < 40; i++)
    Sleep(5);
  fclose(trace);
  if (live_allocations) {
    fprintf(stderr, "FAIL leaked %ld allocations\n", live_allocations);
    failures++;
  }
  if (failures)
    return 1;
  printf("PASS fx-gap61 w32r4 WINMM driver, MCI and MIDI ports\n");
  return 0;
}
