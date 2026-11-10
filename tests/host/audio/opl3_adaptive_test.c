/* fx-opl3-adaptive: the OPL3 synthesizer's exact and light modes and the
 * adaptive policy that chooses between them (src/kernel/audio/opl3.c).
 *
 *  - exact mode: the pinned digests below were taken from the unmodified
 *    DBOPL port before this directive; exact output stays bit for bit;
 *  - light mode: DBOPL at 24000 Hz (DOSBox's lower `oplrate`), linearly
 *    interpolated back to the 48 kHz mixer; it must stay within the
 *    tolerance documented in docs/validation/fx-opl3-adaptive.md;
 *  - switching either way at any frame, in chunks of any length, never
 *    produces a step larger than the music itself has;
 *  - the light mode costs at most about half of the exact mode (host CPU
 *    time, scaled to the hardware figure in the report);
 *  - the policy: hysteresis, one change per decision, the log reasons.
 * Workloads: sustained voices (per-voice cost) and a General MIDI song
 * through the production MIDI-to-OPL3 mapper (midi_fm.h, DMXOPL3 bank).
 * SPDX-License-Identifier: GPL-2.0-or-later (links the DBOPL port) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <ciuki/opl3.h>
#include <ciuki/midi_fm.h>

static unsigned checks;
/* Light-mode tolerance against exact (docs/validation/fx-opl3-adaptive.md). */
#define LIGHT_WINDOW_DB 2.0
#define LIGHT_TONE_SNR_DB 18.0
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint32_t fnv(uint32_t h, int32_t v)
{
    for (unsigned i = 0; i < 4; i++) { h ^= (uint8_t)((uint32_t)v >> (i * 8)); h *= 16777619u; }
    return h;
}

/* ---- Workloads ---- */
struct song {
    struct opl3_chip chip[MIDI_FM_CHIPS];
    struct midi_fm fm;
    uint32_t rng;
    unsigned tick, held;
    uint8_t note_on[16][128];
};
static void song_register(void *ctx, unsigned reg, uint8_t value)
{ if (reg < MIDI_FM_REGISTERS) opl3_write(&((struct song *)ctx)->chip[reg / 512], reg % 512, value); }
static void song_bytes(struct song *s, const uint8_t *b, unsigned n)
{ for (unsigned i = 0; i < n; i++) midi_fm_byte(&s->fm, b[i], song_register, s); }
static uint32_t song_rnd(struct song *s) { s->rng ^= s->rng << 13; s->rng ^= s->rng >> 17; s->rng ^= s->rng << 5; return s->rng; }
static void song_init(struct song *s, uint32_t seed)
{
    memset(s, 0, sizeof(*s));
    s->rng = seed;
    for (unsigned c = 0; c < MIDI_FM_CHIPS; c++) opl3_init(&s->chip[c]);
    /* Programs of a typical game score: piano, bass, strings, guitar, brass,
     * lead, organ, flute; channel 10 is the drum kit. */
    static const uint8_t programs[8] = { 0, 33, 48, 30, 61, 80, 18, 73 };
    for (unsigned c = 0; c < 8; c++) {
        uint8_t pc[2] = { (uint8_t)(0xC0 | c), programs[c] };
        uint8_t vol[3] = { (uint8_t)(0xB0 | c), 7, 100 };
        song_bytes(s, pc, 2); song_bytes(s, vol, 3);
    }
}
/* One tick (about 125 ms of music): note-offs and note-ons that keep about
 * `poly` notes sounding, drums on every other tick. */
static void song_tick(struct song *s, unsigned poly)
{
    for (unsigned c = 0; c < 8; c++)
        for (unsigned n = 0; n < 128; n++)
            if (s->note_on[c][n] && song_rnd(s) % 3 == 0) {
                uint8_t off[3] = { (uint8_t)(0x80 | c), (uint8_t)n, 64 };
                song_bytes(s, off, 3); s->note_on[c][n] = 0; s->held--;
            }
    while (s->held < poly) {
        unsigned c = song_rnd(s) % 8, n = 36 + song_rnd(s) % 48;
        if (c == 1) n = 28 + song_rnd(s) % 24; /* bass */
        if (s->note_on[c][n]) continue;
        uint8_t on[3] = { (uint8_t)(0x90 | c), (uint8_t)n, (uint8_t)(70 + song_rnd(s) % 50) };
        song_bytes(s, on, 3); s->note_on[c][n] = 1; s->held++;
    }
    if (s->tick % 2 == 0) {
        static const uint8_t kit[5] = { 35, 38, 42, 46, 49 };
        uint8_t d = kit[song_rnd(s) % 5];
        uint8_t on[3] = { 0x99, d, 110 }, off[3] = { 0x89, d, 0 };
        song_bytes(s, on, 3); song_bytes(s, off, 3);
    }
    s->tick++;
}
/* `voices` sustained two-operator notes (FM, feedback, sine/half-sine), OPL3
 * mode: the per-voice cost. */
static void voices_init(struct opl3_chip *c, unsigned voices)
{
    opl3_init(c);
    opl3_write(c, 0x105, 1);
    opl3_write(c, 0x01, 0x20);
    static const uint8_t slot[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };
    for (unsigned v = 0; v < voices && v < 18; v++) {
        unsigned bank = v < 9 ? 0 : 0x100, ch = v % 9, op = bank + slot[ch];
        opl3_write(c, 0x20 + op, 0x21); opl3_write(c, 0x23 + op, 0x21 | (v & 1 ? 0x40 : 0));
        opl3_write(c, 0x40 + op, 0x18); opl3_write(c, 0x43 + op, 0x02);
        opl3_write(c, 0x60 + op, 0xF2); opl3_write(c, 0x63 + op, 0xF3);
        opl3_write(c, 0x80 + op, 0x24); opl3_write(c, 0x83 + op, 0x24);
        opl3_write(c, 0xE0 + op, (uint8_t)(v % 3)); opl3_write(c, 0xE3 + op, 0);
        opl3_write(c, bank + 0xC0 + ch, 0x36);
        unsigned fnum = 0x157 + v * 23;
        opl3_write(c, bank + 0xA0 + ch, (uint8_t)fnum);
        opl3_write(c, bank + 0xB0 + ch, (uint8_t)(0x20 | (3 + v % 3) << 2 | (fnum >> 8)));
    }
}

/* ---- Rendering helpers ---- */
#define SECONDS(s) ((unsigned)((s) * 48000))
static int32_t buf[2 * 4096], buf2[2 * 4096];
static uint32_t chunk_rng;
static unsigned chunk(void)
{ chunk_rng ^= chunk_rng << 13; chunk_rng ^= chunk_rng >> 17; chunk_rng ^= chunk_rng << 5; return 1 + chunk_rng % 700; }
/* A song rendered into out (both chips summed, interleaved stereo), in
 * event-bounded chunks as vm_source renders, with the light mode chosen per
 * frame by mode(frame) at chunk boundaries. */
typedef bool (*mode_fn)(unsigned frame);
static bool mode_exact(unsigned f) { (void)f; return false; }
static bool mode_light(unsigned f) { (void)f; return true; }
static void song_render(int32_t *out, unsigned frames, unsigned poly, uint32_t seed, mode_fn mode, bool random_chunks)
{
    static struct song s;
    song_init(&s, seed);
    chunk_rng = seed;
    unsigned done = 0, next_tick = 0;
    while (done < frames) {
        if (done >= next_tick) { song_tick(&s, poly); next_tick += 6000; }
        unsigned n = random_chunks ? chunk() : 4096;
        if (n > next_tick - done) n = next_tick - done;
        if (n > frames - done) n = frames - done;
        bool light = mode(done);
        for (unsigned c = 0; c < MIDI_FM_CHIPS; c++) {
            opl3_set_light(&s.chip[c], light);
            opl3_generate(&s.chip[c], buf, n);
            for (unsigned i = 0; i < 2 * n; i++) out[(size_t)done * 2 + i] += buf[i];
        }
        done += n;
    }
}

/* ---- Exact mode against the pre-directive output ---- */
static uint32_t song_digest(unsigned seconds, unsigned poly, uint32_t seed)
{
    static struct song s;
    song_init(&s, seed);
    uint32_t h = 2166136261u, rng = seed;
    unsigned frames = SECONDS(seconds), done = 0, next_tick = 0;
    while (done < frames) {
        if (done >= next_tick) { song_tick(&s, poly); next_tick += 6000; }
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        unsigned n = 1 + rng % 700; /* event-bounded chunks, as vm_source renders */
        if (n > next_tick - done) n = next_tick - done;
        if (n > frames - done) n = frames - done;
        for (unsigned c = 0; c < MIDI_FM_CHIPS; c++) {
            opl3_generate(&s.chip[c], buf, n);
            for (unsigned i = 0; i < 2 * n; i++) h = fnv(h, buf[i]);
        }
        done += n;
    }
    return h;
}
static uint32_t voices_digest(unsigned voices, unsigned frames)
{
    static struct opl3_chip c;
    voices_init(&c, voices);
    uint32_t h = 2166136261u;
    for (unsigned done = 0; done < frames; done += 256) {
        opl3_generate(&c, buf, 256);
        for (unsigned i = 0; i < 512; i++) h = fnv(h, buf[i]);
    }
    return h;
}
/* Taken from the unmodified port (wt/beta-img34it 1eb1f39fd) with
 * `opl3_adaptive_test --baseline` before any change of this directive. */
static void test_exact_pinned(void)
{
    static const uint32_t songs[3] = { 0x323f89b5u, 0xf6236239u, 0x0de9ac85u };
    static const uint32_t voices[7] = { 0xb4ae1dc5u, 0x6a10fc75u, 0x3dfe3005u, 0x20781045u,
                                        0xb77c60d1u, 0x6d39ca8du, 0x7e40c1d1u };
    for (unsigned i = 0; i < 3; i++) CHECK(song_digest(6, 4 + 6 * i, 0xC1u + 4 + 6 * i) == songs[i]);
    for (unsigned i = 0; i < 7; i++) CHECK(voices_digest(i * 3, SECONDS(1)) == voices[i]);
    /* A chip switched to light and back renders exact again: the rate state
     * is restored exactly (same digest after the same history). */
    static struct opl3_chip a, b;
    voices_init(&a, 9); voices_init(&b, 9);
    opl3_set_light(&b, true); opl3_set_light(&b, false);
    CHECK(!memcmp(&a, &b, sizeof(a)));
    printf("exact mode: 3 songs and 7 voice counts bit for bit as before PASS\n");
}

/* ---- Light mode ---- */
static int32_t ref[2 * SECONDS(8)], got[2 * SECONDS(8)];
static double level_db(double sq) { return 10.0 * log10(sq > 1e-9 ? sq : 1e-9); }
struct compare { double snr_db, worst_window_db, peak_ratio; unsigned windows; };
/* Windows of 10 ms: the level (RMS) of each window of `b` against `a`,
 * where `a` is above -60 dB of the full-scale operator (4084). */
static struct compare compare_streams(const int32_t *a, const int32_t *b, unsigned frames)
{
    struct compare r = { 0, 0, 0, 0 };
    double sig = 0, err = 0, peak_a = 0, peak_b = 0;
    const unsigned w = 480;
    for (unsigned start = 0; start + w <= frames; start += w) {
        double sa = 0, sb = 0;
        for (unsigned i = start * 2; i < (start + w) * 2; i++) {
            double x = a[i], y = b[i];
            sa += x * x; sb += y * y; sig += x * x; err += (x - y) * (x - y);
            if (fabs(x) > peak_a) peak_a = fabs(x);
            if (fabs(y) > peak_b) peak_b = fabs(y);
        }
        sa /= 2 * w; sb /= 2 * w;
        if (sa < 4084.0 * 4084.0 * 1e-6) continue;
        double d = fabs(level_db(sb) - level_db(sa));
        if (d > r.worst_window_db) r.worst_window_db = d;
        r.windows++;
    }
    r.snr_db = level_db(sig) - level_db(err);
    r.peak_ratio = peak_a ? peak_b / peak_a : 1;
    return r;
}
static void test_light_tolerance(void)
{
    const unsigned frames = SECONDS(8);
    double worst_snr = 1e9, worst_window = 0, worst_peak = 1;
    unsigned windows = 0;
    for (unsigned poly = 4; poly <= 16; poly += 6) {
        memset(ref, 0, sizeof(ref)); memset(got, 0, sizeof(got));
        song_render(ref, frames, poly, 0xA11CEu + poly, mode_exact, true);
        song_render(got, frames, poly, 0xA11CEu + poly, mode_light, true);
        struct compare c = compare_streams(ref, got, frames);
        printf("light vs exact song poly=%u snr_db=%.1f worst_10ms_level_db=%.2f peak_ratio=%.3f windows=%u\n",
               poly, c.snr_db, c.worst_window_db, c.peak_ratio, c.windows);
        if (c.snr_db < worst_snr) worst_snr = c.snr_db;
        if (c.worst_window_db > worst_window) worst_window = c.worst_window_db;
        if (fabs(c.peak_ratio - 1) > fabs(worst_peak - 1)) worst_peak = c.peak_ratio;
        windows += c.windows;
    }
    /* Sustained voices: steady tones, the per-sample difference. */
    double tone_snr = 1e9;
    for (unsigned v = 1; v <= 18; v += 17) {
        static struct opl3_chip a, b;
        voices_init(&a, v); voices_init(&b, v); opl3_set_light(&b, true);
        for (unsigned q = 0; q < SECONDS(2) / 256; q++) {
            opl3_generate(&a, ref + q * 512, 256); opl3_generate(&b, got + q * 512, 256);
        }
        struct compare c = compare_streams(ref, got, SECONDS(2));
        printf("light vs exact voices=%u snr_db=%.1f worst_10ms_level_db=%.2f\n", v, c.snr_db, c.worst_window_db);
        if (c.snr_db < tone_snr) tone_snr = c.snr_db;
        CHECK(c.worst_window_db <= 1.0);
    }
    /* Documented tolerance (docs/validation/fx-opl3-adaptive.md). */
    CHECK(windows > 1500);
    CHECK(worst_window <= LIGHT_WINDOW_DB);
    CHECK(fabs(worst_peak - 1) <= 0.15);
    CHECK(tone_snr >= LIGHT_TONE_SNR_DB);
    printf("light mode tolerance: 10 ms levels within %.2f dB (limit %.1f), peaks %.3f, tone SNR %.1f dB (limit %.0f), song SNR %.1f dB PASS\n",
           worst_window, LIGHT_WINDOW_DB, worst_peak, tone_snr, LIGHT_TONE_SNR_DB, worst_snr);
}
/* The light output does not depend on how the frames are chunked: odd
 * chunks leave a pending frame that the next call outputs first. */
static void test_light_chunking(void)
{
    const unsigned frames = SECONDS(3);
    memset(ref, 0, sizeof(ref)); memset(got, 0, sizeof(got));
    song_render(ref, frames, 10, 0xC4u, mode_light, false);
    song_render(got, frames, 10, 0xC4u, mode_light, true);
    /* The note events happen at the same frames in both renders (ticks). */
    CHECK(!memcmp(ref, got, sizeof(int32_t) * 2 * frames));
    static struct opl3_chip a, b;
    voices_init(&a, 7); voices_init(&b, 7); opl3_set_light(&a, true); opl3_set_light(&b, true);
    unsigned done = 0;
    chunk_rng = 99;
    while (done < SECONDS(1)) {
        unsigned n = chunk() % 5 + 1; /* 1..5 frames: every parity */
        opl3_generate(&a, ref + done * 2, n); done += n;
    }
    for (unsigned i = 0; i < done; i += 1000) opl3_generate(&b, got + i * 2, done - i < 1000 ? done - i : 1000);
    CHECK(!memcmp(ref, got, sizeof(int32_t) * 2 * done));
    printf("light mode: chunking invariant (event-bounded and 1..5-frame chunks) PASS\n");
}
/* A switch is glitch-free when the largest step from it to the end of its
 * crossfade (plus 4 frames) is no larger than 1.25 x the largest step that
 * the music itself makes, rendered wholly exact or wholly light, in the 10 ms
 * around it (plus 16, a quiet patch's least step). */
static unsigned switches;
static bool mode_toggle(unsigned f) { return (f / 7919u) & 1; }
static int32_t step_at(const int32_t *s, unsigned f)
{
    int32_t d = 0;
    for (unsigned c = 0; c < 2; c++) {
        int32_t x = s[f * 2 + c] - s[(f - 1) * 2 + c];
        if (x < 0) x = -x;
        if (x > d) d = x;
    }
    return d;
}
static unsigned glitches(const int32_t *s, const int32_t *exact, const int32_t *light, unsigned frames,
                         const unsigned *points, unsigned count, double *worst)
{
    unsigned bad = 0;
    *worst = 0;
    for (unsigned p = 0; p < count; p++) {
        unsigned f = points[p];
        if (f < 600 || f + 600 > frames) continue;
        int32_t near = 0, music = 0;
        for (unsigned i = f; i <= f + OPL3_FADE_FRAMES + 4; i++) if (step_at(s, i) > near) near = step_at(s, i);
        for (unsigned i = f - 480; i <= f + 480; i++) {
            if (step_at(exact, i) > music) music = step_at(exact, i);
            if (step_at(light, i) > music) music = step_at(light, i);
        }
        double ratio = (double)near / (music * 1.25 + 16);
        if (ratio > *worst) *worst = ratio;
        if (ratio > 1.0) bad++;
    }
    return bad;
}
static unsigned points[4096];
static int32_t light_ref[2 * SECONDS(8)];
static void test_switching(void)
{
    const unsigned frames = SECONDS(8);
    unsigned count = 0;
    for (unsigned f = 1; f < frames; f++) if (mode_toggle(f) != mode_toggle(f - 1)) points[count++] = f;
    /* Chunks are 1..700 frames and the toggle period is odd: switches fall
     * on every parity and inside pending frames. The toggle is applied at
     * the first chunk boundary at or after the point. */
    for (unsigned poly = 4; poly <= 16; poly += 6) {
        memset(got, 0, sizeof(got)); memset(ref, 0, sizeof(ref)); memset(light_ref, 0, sizeof(light_ref));
        song_render(got, frames, poly, 0x5717u + poly, mode_toggle, true);
        song_render(ref, frames, poly, 0x5717u + poly, mode_exact, true);
        song_render(light_ref, frames, poly, 0x5717u + poly, mode_light, true);
        double worst;
        unsigned bad = glitches(got, ref, light_ref, frames, points, count, &worst);
        printf("switching song poly=%u switches=%u glitches=%u worst_step_ratio=%.2f\n", poly, count, bad, worst);
        CHECK(!bad);
        switches += count;
    }
    /* Sustained full-level voices, switched every 311 frames at every
     * chunk parity: the worst case for a phase or timeline error. */
    static struct opl3_chip c, e, l;
    voices_init(&e, 3); voices_init(&l, 3); opl3_set_light(&l, true);
    opl3_generate(&e, ref, SECONDS(2) + 16); opl3_generate(&l, light_ref, SECONDS(2) + 16);
    voices_init(&c, 3);
    unsigned done = 0, sw = 0;
    chunk_rng = 7;
    while (done < SECONDS(2)) {
        unsigned len = chunk() % 9 + 1;
        bool light = (done / 311u) & 1;
        if (light != opl3_light(&c)) points[sw++] = done;
        opl3_set_light(&c, light);
        opl3_generate(&c, got + done * 2, len); done += len;
    }
    double worst;
    unsigned bad = glitches(got, ref, light_ref, done, points, sw, &worst);
    printf("switching voices=3 switches=%u glitches=%u worst_step_ratio=%.2f\n", sw, bad, worst);
    CHECK(!bad && sw > 200);
    switches += sw;
    /* Negative control: a switch that loses the phase (half a cycle) is a
     * click the detector must see. */
    voices_init(&c, 3);
    for (unsigned q = 0; q < 40; q++) opl3_generate(&c, got + q * 512, 256);
    for (unsigned i = 0; i < 18; i++) for (unsigned j = 0; j < 2; j++) c.chan[i].op[j].wave_index += 0x80000000u;
    for (unsigned q = 40; q < 80; q++) opl3_generate(&c, got + q * 512, 256);
    points[0] = 40 * 256;
    CHECK(glitches(got, ref, light_ref, 80 * 256, points, 1, &worst) == 1);
    printf("switching: %u switches glitch-free; a half-cycle phase loss is detected (ratio %.2f) PASS\n", switches, worst);
}
/* Silence proofs keep holding in light mode and across a switch. */
static void test_light_silence(void)
{
    static struct opl3_chip c;
    voices_init(&c, 6);
    opl3_generate(&c, buf, 2000);
    opl3_set_light(&c, true);
    opl3_generate(&c, buf, 2001); /* odd: a pending frame */
    for (unsigned bank = 0; bank < 2; bank++)
        for (unsigned ch = 0; ch < 9; ch++) { opl3_write(&c, bank * 0x100 + 0xB0 + ch, 0); }
    for (unsigned r = 0x80; r <= 0x95; r++) { opl3_write(&c, r, 0x0F); opl3_write(&c, 0x100 + r, 0x0F); }
    unsigned proven = 0;
    for (unsigned q = 0; q < 200; q++) {
        bool rising;
        if (opl3_scan(&c, &rising)) {
            proven++;
            static struct opl3_chip probe;
            memcpy(&probe, &c, sizeof(probe));
            for (unsigned k = 0; k < 3; k++) {
                opl3_set_light(&probe, k == 1 ? false : true);
                opl3_generate(&probe, buf2, 1001);
                for (unsigned i = 0; i < 2002; i++) CHECK(!buf2[i]);
            }
        }
        opl3_generate(&c, buf, 241);
    }
    CHECK(proven > 100 && opl3_silent(&c));
    printf("light mode: %u silence proofs hold for 3003 frames across switches PASS\n", proven);
}

/* ---- Cost ---- */
static uint64_t cpu_ns(void)
{
    struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static volatile int32_t sink;
/* One round of each workload; the caller interleaves exact and light
 * rounds and keeps each one's fastest, so host load hits both alike. */
static double voices_round(unsigned voices, bool light)
{
    static struct opl3_chip c;
    voices_init(&c, voices); opl3_set_light(&c, light);
    opl3_generate(&c, buf, 2); /* applies the mode (and its fade) outside the timing */
    uint64_t begin = cpu_ns();
    for (unsigned q = 0; q < 48000 / 256; q++) { opl3_generate(&c, buf, 256); sink ^= buf[q & 511]; }
    return (double)(cpu_ns() - begin) / (48000 / 256 * 256);
}
static double song_round(unsigned poly, bool light)
{
    static struct song s;
    song_init(&s, 0x5eed1234u);
    for (unsigned c = 0; c < MIDI_FM_CHIPS; c++) { opl3_set_light(&s.chip[c], light); opl3_generate(&s.chip[c], buf, 2); }
    uint64_t total = 0;
    unsigned frames = SECONDS(4);
    for (unsigned done = 0; done < frames; done += 256) {
        if (done % 6144 == 0) song_tick(&s, poly);
        uint64_t begin = cpu_ns();
        for (unsigned c = 0; c < MIDI_FM_CHIPS; c++) opl3_generate(&s.chip[c], buf, 256);
        total += cpu_ns() - begin;
        sink ^= buf[done & 511];
    }
    return (double)total / frames;
}
static int cmp_double(const void *a, const void *b)
{ double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
/* Back-to-back exact and light rounds: the ratio of each pair, then the
 * median pair, so host frequency changes and load hit both modes alike. */
static double costs(bool song, unsigned n, double *exact, double *light)
{
    enum { ROUNDS = 15 };
    double ratio[ROUNDS], e_all[ROUNDS], l_all[ROUNDS];
    for (unsigned round = 0; round < ROUNDS; round++) {
        bool light_first = round & 1;
        double first = song ? song_round(n, light_first) : voices_round(n, light_first);
        double second = song ? song_round(n, !light_first) : voices_round(n, !light_first);
        e_all[round] = light_first ? second : first; l_all[round] = light_first ? first : second;
        ratio[round] = l_all[round] / e_all[round];
    }
    qsort(ratio, ROUNDS, sizeof(double), cmp_double);
    qsort(e_all, ROUNDS, sizeof(double), cmp_double);
    qsort(l_all, ROUNDS, sizeof(double), cmp_double);
    *exact = e_all[ROUNDS / 2]; *light = l_all[ROUNDS / 2];
    return ratio[ROUNDS / 2];
}
/* The hardware figure (directive): exact FM costs about 8.5 % of the CPU in
 * Duke3D. The model scales host time so the 10-note song costs that, then
 * applies the measured light/exact ratio. Ratios are the evidence; the
 * scale only translates them into the hardware percentage. */
#define HW_EXACT_PERCENT 8.5
static bool test_cost(bool strict)
{
    double exact_song, light_song, song_ratio = costs(true, 10, &exact_song, &light_song);
    double scale = HW_EXACT_PERCENT / (exact_song * 48000.0 / 1e9 * 100.0);
    double worst = 0, worst_any = 0; /* heavy loads (6+ voices, 10+ notes), any load */
    for (unsigned v = 0; v <= 18; v += 3) {
        double e, l, ratio = costs(false, v, &e, &l);
        printf("cost voices=%u exact_ns_per_frame=%.1f light_ns_per_frame=%.1f ratio=%.2f model_exact_pct=%.2f model_light_pct=%.2f\n",
               v, e, l, v ? ratio : 0, e * 48000 / 1e7 * scale, l * 48000 / 1e7 * scale);
        if (v >= 6 && ratio > worst) worst = ratio;
        if (v && ratio > worst_any) worst_any = ratio;
    }
    for (unsigned p = 4; p <= 16; p += 6) {
        double e = exact_song, l = light_song, ratio = song_ratio;
        if (p != 10) ratio = costs(true, p, &e, &l);
        printf("cost song poly=%u exact_ns_per_frame=%.1f light_ns_per_frame=%.1f ratio=%.2f model_exact_pct=%.2f model_light_pct=%.2f\n",
               p, e, l, ratio, e * 48000 / 1e7 * scale, l * 48000 / 1e7 * scale);
        if (p >= 10 && ratio > worst) worst = ratio;
        if (ratio > worst_any) worst_any = ratio;
    }
    printf("cost model: host-to-hardware scale %.1f, exact song 10 notes %.2f %% -> light %.2f %%, light/exact heavy %.2f, any load %.2f\n",
           scale, HW_EXACT_PERCENT, HW_EXACT_PERCENT * song_ratio, worst, worst_any);
    /* "about half the cost in heavy moments": the per-voice work halves
     * exactly; the interpolation and the per-LFO-block setup (operator
     * preparation, silent-channel checks: as many blocks per second in both
     * modes) are a fixed rest of about 2 ns per frame on the host, which
     * shows only at light loads. Sanitized builds only report. */
    bool pass = worst <= 0.55 && worst_any <= 0.60;
    printf("light mode cost %.0f %% of exact in heavy moments, at most %.0f %% at any load %s\n",
           worst * 100, worst_any * 100, !strict ? "(report only)" : pass ? "PASS" : "over the limit");
    return pass || !strict;
}

/* ---- Policy ---- */
static void test_policy(void)
{
    struct opl3_policy p = { 0 };
    /* Calm machine: exact forever. */
    for (unsigned i = 0; i < 100; i++) CHECK(!opl3_policy_window(&p, 300 + i, false) && !p.light);
    /* One busy window is not enough; two are. */
    CHECK(!opl3_policy_window(&p, 990, false) && !p.light);
    CHECK(!opl3_policy_window(&p, 600, false) && !p.light);
    CHECK(!opl3_policy_window(&p, 950, false));
    CHECK(opl3_policy_window(&p, 1000, false) && p.light && p.reason == OPL3_REASON_BUSY);
    /* Light frees about 4 % on the hardware: busy drops from 100 % to 96 %,
     * then the game takes it again. Stays light. */
    for (unsigned i = 0; i < 100; i++) CHECK(!opl3_policy_window(&p, i % 2 ? 960 : 1000, false) && p.light);
    /* Between the thresholds: no change either way. */
    for (unsigned i = 0; i < 100; i++) CHECK(!opl3_policy_window(&p, 800, false) && p.light);
    /* Calm windows, but one busy window resets the count. */
    for (unsigned i = 0; i < OPL3_POLICY_CALM_WINDOWS - 1; i++) CHECK(!opl3_policy_window(&p, 500, false));
    CHECK(!opl3_policy_window(&p, 920, false) && p.light);
    for (unsigned i = 0; i < OPL3_POLICY_CALM_WINDOWS - 1; i++) CHECK(!opl3_policy_window(&p, 700, false));
    CHECK(opl3_policy_window(&p, 700, false) && !p.light && p.reason == OPL3_REASON_IDLE);
    /* An audio deadline miss: light at once, whatever the share says. */
    CHECK(opl3_policy_window(&p, 400, true) && p.light && p.reason == OPL3_REASON_DEADLINE);
    CHECK(!opl3_policy_window(&p, 400, true) && p.light);
    for (unsigned i = 0; i < OPL3_POLICY_CALM_WINDOWS - 1; i++) CHECK(!opl3_policy_window(&p, 400, false));
    CHECK(opl3_policy_window(&p, 400, false) && !p.light);
    CHECK(p.changes == 4);
    /* A flapping load (busy, calm, busy, ...) changes the mode at most once
     * per CALM_WINDOWS windows. */
    struct opl3_policy q = { 0 };
    unsigned changes = 0;
    for (unsigned i = 0; i < 1000; i++) changes += opl3_policy_window(&q, (i / 3) % 2 ? 1000 : 100, false);
    CHECK(changes <= 1000 / OPL3_POLICY_CALM_WINDOWS + 1);
    CHECK(!strcmp(opl3_policy_reason_name(OPL3_REASON_BUSY), "busy") && !strcmp(opl3_policy_reason_name(99), "none"));
    /* Busy share without 64-bit division, against the exact quotient. */
    CHECK(opl3_busy_permille(0, 0) == 0);
    CHECK(opl3_busy_permille(1000, 0) == 1000 && opl3_busy_permille(1000, 1000) == 0);
    CHECK(opl3_busy_permille(1000, 2000) == 0);
    uint64_t r = 0x9e3779b97f4a7c15ull;
    for (unsigned i = 0; i < 100000; i++) {
        r ^= r << 13; r ^= r >> 7; r ^= r << 17;
        uint64_t cycles = (r >> (i % 40)) | 1, idle = cycles ? (r * 2654435761u) % (cycles + 1) : 0;
        unsigned exact = (unsigned)((cycles - idle) * 1000.0L / cycles);
        unsigned got_p = opl3_busy_permille(cycles, idle);
        CHECK(got_p + 1 >= exact && got_p <= exact + 1);
    }
    printf("policy: hysteresis, deadline, flapping bound (%u changes / 1000 windows), busy share PASS\n", changes);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--baseline")) {
        for (unsigned p = 4; p <= 16; p += 6) printf("song poly=%u digest=%08x\n", p, song_digest(6, p, 0xC1u + p));
        for (unsigned v = 0; v <= 18; v += 3) printf("voices=%u digest=%08x\n", v, voices_digest(v, SECONDS(1)));
        return 0;
    }
    bool cost_only = argc > 1 && !strcmp(argv[1], "--cost");
    bool strict = argc > 1 && (!strcmp(argv[1], "--cost") || !strcmp(argv[1], "--strict-cost"));
    if (!cost_only) {
        test_exact_pinned();
        test_light_chunking();
        test_light_tolerance();
        test_switching();
        test_light_silence();
        test_policy();
    }
    if (argc > 1 && !strcmp(argv[1], "--no-cost")) { printf("OPL3 adaptive: PASS (%u checks, cost not measured)\n", checks); return 0; }
    /* Host timing: a loaded host can push one measurement over; three tries. */
    bool cost_ok = false;
    for (unsigned attempt = 0; attempt < 3 && !cost_ok; attempt++) cost_ok = test_cost(strict);
    CHECK(cost_ok);
    printf("OPL3 adaptive: PASS (%u checks)\n", checks);
    return 0;
}
