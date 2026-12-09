/* XF-3: Standard MIDI File type 2 and the SMF class audit, against the
 * production loader and status code of sdk/win32/audio/mciseq.c. Every file
 * is authored here by the builder below (no external payloads).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "../../../../sdk/win32/audio/mciseq.c"
static uint8_t file[4096];
static uint32_t file_size;
void *wa_alloc(uint32_t n) { return calloc(1, n); }
void wa_free(void *p) { free(p); }
DWORD GetFileSize(HANDLE h, DWORD *high) { (void)h; *high = 0; return file_size; }
DWORD SetFilePointer(HANDLE h, LONG off, LONG *high, DWORD how) { (void)h; (void)high; (void)how; assert(!off); return 0; }
BOOL ReadFile(HANDLE h, void *p, DWORD n, DWORD *done, OVERLAPPED *o) { (void)h; (void)o; memcpy(p, file, n); *done = n; return 1; }
void OutputDebugStringA(const char *s) { (void)s; }
void w32_diag(const char *e, const char *m, const char *s) { (void)e; (void)m; (void)s; } /* fx-safedisc round 8 (L2) */
HANDLE W32API CreateFileA(const char *a, DWORD b, DWORD c, SECURITY_ATTRIBUTES *d, DWORD e, DWORD f, HANDLE g) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g; return 0; }
BOOL W32API CloseHandle(HANDLE h) { (void)h; return 1; }
uint32_t W32API midiStreamOpen(uintptr_t *a, uint32_t *b, uint32_t c, uintptr_t d, uintptr_t e, uint32_t f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return 1; }
uint32_t W32API midiStreamClose(uintptr_t a) { (void)a; return 0; }
uint32_t W32API midiOutGetNumDevs(void) { return 1; }
uint32_t W32API midiStreamProperty(uintptr_t a, uint32_t *b, uint32_t c) { (void)a;(void)b;(void)c; return 0; }
uint32_t W32API midiStreamOut(uintptr_t a, void *b, uint32_t c) { (void)a;(void)b;(void)c; return 0; }
uint32_t W32API midiStreamRestart(uintptr_t a) { (void)a; return 0; }
uint32_t W32API midiStreamStop(uintptr_t a) { (void)a; return 0; }
uint32_t W32API midiOutPrepareHeader(uintptr_t a, void *b, uint32_t c) { (void)a;(void)b;(void)c; return 0; }
uint32_t W32API midiOutUnprepareHeader(uintptr_t a, void *b, uint32_t c) { (void)a;(void)b;(void)c; return 0; }
struct wa_engine *wa_process_engine(void) { static struct wa_engine e; return &e; }
void CiukiAudioLock(void) {}
void CiukiAudioUnlock(void) {}

/* Builder: header then tracks; each track is given as raw event bytes and
 * the End of Track meta is appended when `eot`. */
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void head(unsigned format, unsigned tracks, unsigned division) {
    memcpy(file, "MThd", 4); put32(file + 4, 6);
    file[8] = format >> 8; file[9] = format; file[10] = tracks >> 8; file[11] = tracks;
    file[12] = division >> 8; file[13] = division; file_size = 14;
}
static void track(const uint8_t *ev, unsigned n, int eot) {
    memcpy(file + file_size, "MTrk", 4);
    put32(file + file_size + 4, n + (eot ? 4 : 0));
    if (n) memcpy(file + file_size + 8, ev, n);
    if (eot) { uint8_t e[4] = {0, 0xff, 0x2f, 0}; memcpy(file + file_size + 8 + n, e, 4); }
    file_size += 8 + n + (eot ? 4 : 0);
}
#define TRK(eot, ...) do { static const uint8_t t_[] = {__VA_ARGS__}; track(t_, sizeof t_, eot); } while (0)
static uint32_t try_load(struct seq *s) {
    memset(s, 0, sizeof(*s));
    uint32_t r = load(s, (HANDLE)1);
    return r;
}
static uint32_t status(struct seq *s, uint32_t item, uint32_t track_no, uint32_t *err) {
    struct mci_device d; struct mci_status p;
    memset(&d, 0, sizeof d); memset(&p, 0, sizeof p);
    d.data = s; p.item = item; p.track = track_no;
    uint32_t r = seq_command(&d, MCI_STATUS, track_no ? MCI_TRACK | MCI_STATUS_ITEM : MCI_STATUS_ITEM, &p);
    if (err) *err = r;
    return (uint32_t)p.value;
}
static uint32_t status_len(struct seq *s, uint32_t t) { return status(s, MCI_STATUS_LENGTH, t, 0); }

static void type2_basic(void) {
    static struct seq s;
    head(2, 3, 96);
    TRK(1, 0x00, 0x90, 60, 64, 96, 0x80, 60, 0);          /* song 1: 96 ticks @ 500000 */
    TRK(1, 0x00, 0xff, 0x51, 3, 0x03, 0xd0, 0x90,          /* song 2: tempo 250000 at 0 */
        0x00, 0x91, 62, 64, 96, 0x81, 62, 0);               /* 96 ticks = 250 ms */
    TRK(1, 0x00, 0x92, 64, 64, 96, 0x82, 64, 0);           /* song 3: default tempo again */
    assert(!try_load(&s) && s.format == 2 && s.tracks == 3);
    assert(s.end_us == 500000 + 250000 + 500000);
    assert(status(&s, MCI_STATUS_NUMBER_OF_TRACKS, 0, 0) == 3);
    assert(status_len(&s, 0) == 1250);
    assert(status_len(&s, 1) == 500 && status_len(&s, 2) == 250 && status_len(&s, 3) == 500);
    assert(status(&s, MCI_STATUS_POSITION, 2, 0) == 500);
    assert(status(&s, MCI_STATUS_POSITION, 3, 0) == 750);
    uint32_t err;
    status_len(&s, 0); status(&s, MCI_STATUS_LENGTH, 4, &err); assert(err == MCIERR_OUTOFRANGE);
    /* a song does not leak its tempo into the next one: song 3 at 500000 */
    assert(tick_to_us(&s, s.base[2]) == 750000 && tick_to_us(&s, s.tend[2]) == 1250000);
    /* events are played song after song, in track order */
    rewind_tracks(&s);
    struct event e; uint32_t which, last_track = 0; uint64_t last_tick = 0; unsigned n = 0, per[3] = {0};
    int r;
    while ((r = next_event(&s, &e, &which)) > 0) {
        assert(which >= last_track && e.tick >= last_tick);
        last_track = which; last_tick = e.tick; per[which]++; n++;
    }
    assert(r == 0 && n == 10);
    assert(per[0] == 3 && per[1] == 4 && per[2] == 3);
    s.cursor[0] = s.start[0]; /* positions past song 1 report song 2 */
    s.position_us = 600000; assert(status(&s, MCI_STATUS_CURRENT_TRACK, 0, 0) == 2);
    s.position_us = 100000; assert(status(&s, MCI_STATUS_CURRENT_TRACK, 0, 0) == 1);
    s.position_us = 1300000 - 1; assert(status(&s, MCI_STATUS_CURRENT_TRACK, 0, 0) == 3);
    wa_free(s.file);
}
static void type2_edges(void) {
    static struct seq s;
    /* empty first song, last song with no End of Track, tempo at tick 0 of song 2 overrides the reset */
    head(2, 3, 480);
    TRK(0, 0x00);                                          /* delta only: malformed -> invalid */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(2, 3, 480);
    track(0, 0, 0);                                        /* empty track: zero-length song */
    TRK(1, 0x00, 0x90, 60, 64, 0x83, 0x60, 0x80, 60, 0);   /* 480 ticks */
    TRK(0, 0x00, 0x90, 60, 64, 0x60, 0x80, 60, 0);         /* no EOT: ends at its last event */
    assert(!try_load(&s)); assert(s.base[1] == 0 && s.tend[1] == 480 && s.base[2] == 480 && s.tend[2] == 480 + 96);
    assert(s.end_us == 500000 + 500000 * 96 / 480);
    wa_free(s.file);
    /* a single-track type-2 file; 128 songs; 129 rejected */
    head(2, 1, 96); TRK(1, 0x00, 0x90, 60, 64);
    assert(!try_load(&s)); assert(status(&s, MCI_STATUS_NUMBER_OF_TRACKS, 0, 0) == 1); wa_free(s.file);
    head(2, SEQ_TRACKS, 96); for (unsigned i = 0; i < SEQ_TRACKS; i++) TRK(1, 0x10, 0x90, 60, 64);
    assert(!try_load(&s) && s.tracks == SEQ_TRACKS && s.end_tick == 16u * SEQ_TRACKS); wa_free(s.file);
    head(2, SEQ_TRACKS + 1, 96); for (unsigned i = 0; i < SEQ_TRACKS + 1; i++) TRK(1, 0x10, 0x90, 60, 64);
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    /* SMPTE division in a type-2 file: no tempo map, songs still end to end */
    head(2, 2, 0xe728);
    TRK(1, 0x00, 0x90, 60, 64, 40, 0x80, 60, 0);
    TRK(1, 0x00, 0x90, 60, 64, 40, 0x80, 60, 0);
    assert(!try_load(&s) && s.end_us == 80000); wa_free(s.file);
    /* tick overflow across songs is rejected, not wrapped */
    head(2, 2, 96);
    TRK(1, 0x8f, 0xff, 0xff, 0xff, 0x7f, 0x90, 60, 64);
    TRK(1, 0x8f, 0xff, 0xff, 0xff, 0x7f, 0x90, 60, 64);
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
}
static void truncations(void) {
    static struct seq s;
    for (unsigned format = 0; format < 3; format++) {
        head(format, format == 0 ? 1 : 2, 96);
        TRK(1, 0x00, 0xff, 0x51, 3, 0x07, 0xa1, 0x20, 0x00, 0x90, 60, 64, 0x60, 0xf0, 2, 1, 0xf7, 0x40, 0x90, 61, 64);
        if (format) TRK(1, 0x00, 0x90, 60, 64, 0x60, 0x80, 60, 0);
        uint32_t full = file_size;
        assert(!try_load(&s)); wa_free(s.file);
        for (uint32_t n = 0; n < full; n++) {
            file_size = n; /* every prefix is an error, never a crash */
            uint32_t r = try_load(&s);
            assert(r != 0); wa_free(s.file);
        }
        file_size = full;
        /* flip every byte: must not crash or hang whatever the verdict */
        for (uint32_t i = 0; i < full; i++) {
            uint8_t keep = file[i];
            for (unsigned v = 0; v < 256; v += 51) { file[i] = (uint8_t)v; (void)try_load(&s); wa_free(s.file); }
            file[i] = keep;
        }
    }
}
static void audit(void) {
    static struct seq s;
    /* running status: second note-on without status byte, then meta cancels it */
    head(0, 1, 96);
    TRK(1, 0x00, 0x90, 60, 64, 0x10, 61, 64, 0x10, 0x80, 60, 0, 0x00, 62, 0);
    assert(!try_load(&s) && s.end_tick == 0x10 + 0x10 + 0); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0x90, 60, 64, 0x00, 0xff, 0x01, 0, 0x10, 61, 64); /* data byte after meta: status cancelled */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0x90, 60, 64, 0x00, 0xf0, 1, 0xf7, 0x10, 61, 64); /* sysex cancels it too */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x10, 61, 64); /* no status at track start */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    /* sysex with continuation packets (F0 .. then F7 ..) and an escape */
    head(0, 1, 96);
    TRK(1, 0x00, 0xf0, 3, 0x41, 0x10, 0x42, 0x10, 0xf7, 2, 0x43, 0xf7, 0x10, 0xf7, 1, 0xf8);
    assert(!try_load(&s)); {
        rewind_tracks(&s); struct event e; unsigned kinds[3], n = 0;
        while (next_event(&s, &e, 0) > 0 && n < 3) { if (e.kind <= 2) kinds[n++] = e.kind; }
        assert(n == 3 && kinds[0] == 1 && kinds[1] == 2 && kinds[2] == 2);
    } wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0xf0, 0x85, 0x00, 0x41); /* sysex length past the track */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0xff, 0x03, 9, 'a'); /* meta length past the track */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0xff, 0x7f, 2, 1, 2, 0x00, 0xff, 0x58, 4, 4, 2, 24, 8, 0x00, 0xff, 0x59, 2, 0, 0); /* ignored metas */
    assert(!try_load(&s) && s.end_us == 0); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x81, 0x80, 0x80, 0x80, 0x00, 0x90, 60, 64); /* 5-byte delta */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0xf1, 0x00); /* system common is not a file event */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    /* tempo changes: 96 ticks at 500000 then 96 ticks at 250000 = 750 ms */
    head(0, 1, 96);
    TRK(1, 0x60, 0xff, 0x51, 3, 0x03, 0xd0, 0x90, 0x60, 0x90, 60, 64);
    assert(!try_load(&s) && s.end_us == 750000 && s.tempos == 2); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0xff, 0x51, 3, 0, 0, 0); /* zero tempo */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(0, 1, 96);
    TRK(1, 0x00, 0xff, 0x51, 2, 1, 2, 0x60, 0x90, 60, 64); /* tempo with bad length is ignored */
    assert(!try_load(&s) && s.end_us == 500000); wa_free(s.file);
    /* SMPTE divisions */
    const struct { unsigned div; uint64_t us; } smpte[] = {
        {0xe828, 1000000 * 80ull / (24 * 40)}, {0xe728, 1000000 * 80ull / (25 * 40)},
        {0xe328, 80ull * 1001000 / (30 * 40)}, {0xe228, 1000000 * 80ull / (30 * 40)}};
    for (unsigned i = 0; i < 4; i++) {
        head(0, 1, smpte[i].div);
        TRK(1, 0x50, 0x90, 60, 64);
        assert(!try_load(&s) && s.end_us == smpte[i].us); wa_free(s.file);
    }
    head(0, 1, 0xe428); TRK(1, 0x00, 0x90, 60, 64); /* -28 fps */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(0, 1, 0xe700); TRK(1, 0x00, 0x90, 60, 64); /* zero subframes */
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    /* track length past the end of the file, format 3, zero division */
    head(1, 1, 96); TRK(1, 0x00, 0x90, 60, 64); put32(file + 18, 0x1000);
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(3, 1, 96); TRK(1, 0x00, 0x90, 60, 64);
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    head(1, 1, 0); TRK(1, 0x00, 0x90, 60, 64);
    assert(try_load(&s) == MCIERR_INVALID_FILE); wa_free(s.file);
    /* a foreign chunk before the track is skipped; format 1 length is the longest track */
    head(1, 2, 96);
    memcpy(file + file_size, "XXXX", 4); put32(file + file_size + 4, 3); file_size += 11;
    TRK(1, 0x60, 0x90, 60, 64); TRK(1, 0x83, 0x60, 0x90, 60, 64);
    assert(!try_load(&s) && s.end_tick == 480 && status(&s, MCI_STATUS_NUMBER_OF_TRACKS, 0, 0) == 1); wa_free(s.file);
}
int main(void) {
    type2_basic();
    type2_edges();
    audit();
    truncations();
    puts("PASS MIDI type 2 sequential songs, per-song tempo reset, length/position/track status; SMF class audit (running status, meta, sysex, SMPTE, tempo, bad lengths, truncation sweep)");
    return 0;
}
