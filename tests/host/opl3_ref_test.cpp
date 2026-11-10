/* f4-05: the kernel's C OPL3 port (src/kernel/audio/opl3.c) against the
 * pinned upstream DBOPL C++ (third_party/vsbhda, DBOPL.CPP/H unmodified,
 * extracted by scripts/test/host_kernel_tests.sh). Both run Chip(true) and
 * Setup(48000); random register scripts over OPL2 and OPL3 modes, every
 * waveform, four-operator pairs, rhythm, vibrato/tremolo, feedback, KSL/KSR
 * and A/B routing are written to both, with generation chunks of random
 * length between writes. Samples must agree exactly: VSBHDA accumulates in
 * int16_t (wrapping), the port in int32_t, so the port's samples are compared
 * modulo 2^16, which addition preserves.
 * fx-opl3-adaptive: the same scripts run the port's light mode
 * (opl3_set_light, rendered with opl3_generate_native) against DBOPL's own
 * Chip::Setup(24000), so the light mode is exactly DBOPL at 24000 Hz before
 * its interpolation to 48 kHz (tests/host/audio/opl3_adaptive_test.c).
 * SPDX-License-Identifier: GPL-2.0-or-later (links DBOPL) */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "DBOPL.H"
extern "C" {
#include <ciuki/opl3.h>
}

static unsigned checks;
#define CHECK(c) do { checks++; if (!(c)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)

static uint32_t rng = 0x12345678u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static DBOPL::Chip *ref;
static opl3_chip port;
static int16_t ref_out[4 * 512];
static int32_t port_out[2 * 512];
static unsigned long long frames, sounding;
static unsigned silent_proofs, frozen_proofs;
static bool light; /* fx-opl3-adaptive: port in light mode, ref at 24000 Hz */
/* fx-dosaudioidle: opl3_silent is a proof that the port stays at exact zero
 * until its next register write. Check it on a copy, so the compared stream
 * is untouched; the port is itself sample-exact against DBOPL above. */
static opl3_chip probe;
static int32_t probe_out[2 * 4096];
static void check_silence_proof(void)
{
    bool rising = false;
    if (!opl3_scan(&port, &rising)) return;
    CHECK(!rising);
    std::memcpy(&probe, &port, sizeof(probe));
    for (unsigned chunk = 0; chunk < 3; chunk++) {
        opl3_generate(&probe, probe_out, 4096);
        for (unsigned i = 0; i < 2 * 4096; i++) CHECK(!probe_out[i]);
    }
    silent_proofs++;
}

static void poke(unsigned reg, uint8_t value) { ref->WriteReg(reg, value); opl3_write(&port, reg, value); }
static void generate(unsigned n)
{
    std::memset(ref_out, 0x5A, sizeof(ref_out));
    bool stereo = ref->opl3Active != 0;
    CHECK(!stereo == !port.opl3_active);
    ref->Generate(ref_out, n);
    if (light) opl3_generate_native(&port, port_out, n);
    else opl3_generate(&port, port_out, n);
    for (unsigned i = 0; i < n; i++) {
        int16_t l = stereo ? ref_out[i * 2] : ref_out[i], r = stereo ? ref_out[i * 2 + 1] : ref_out[i];
        if ((int16_t)port_out[i * 2] != l || (int16_t)port_out[i * 2 + 1] != r) {
            std::fprintf(stderr, "frame %llu: port %d,%d ref %d,%d (opl3=%d)\n", frames + i,
                         port_out[i * 2], port_out[i * 2 + 1], l, r, stereo);
            CHECK(false);
        }
        if (l || r) sounding++;
        checks++;
    }
    frames += n;
}
static unsigned random_reg(bool opl3)
{
    static const unsigned bases[][2] = { {0x20, 0x35}, {0x40, 0x55}, {0x60, 0x75}, {0x80, 0x95}, {0xE0, 0xF5},
                                         {0xA0, 0xA8}, {0xB0, 0xB8}, {0xC0, 0xC8} };
    unsigned pick = rnd() % 100;
    if (pick < 3) return 0xBD;
    if (pick < 4) return 0x08;
    if (pick < 5) return 0x01;
    if (opl3 && pick < 7) return 0x104;
    const unsigned *range = bases[rnd() % 8];
    unsigned reg = range[0] + rnd() % (range[1] - range[0] + 1);
    return (opl3 && (rnd() & 1)) ? 0x100 + reg : reg;
}
static uint8_t random_value(unsigned reg)
{
    uint8_t v = (uint8_t)rnd();
    unsigned low = reg & 0xff;
    if (low >= 0x40 && low <= 0x55) v &= 0xC0 | (rnd() & 1 ? 0x0F : 0x3F); /* audible levels more often */
    if (low >= 0x60 && low <= 0x75 && (rnd() & 1)) v |= 0xA0;                /* fast attacks more often */
    if (low >= 0xB0 && low <= 0xB8 && (rnd() % 3 == 0)) v |= 0x20;           /* key on */
    return v;
}
static void script(bool opl3, unsigned writes)
{
    poke(0x105, opl3 ? 1 : 0);
    poke(0x01, 0x20);
    for (unsigned i = 0; i < writes; i++) {
        unsigned reg = random_reg(opl3);
        poke(reg, random_value(reg));
        if (rnd() % 4 == 0) { generate(1 + rnd() % 300); if (rnd() % 8 == 0) check_silence_proof(); }
        if (rnd() % 997 == 0) poke(0x105, (uint8_t)(rnd() & 1)); /* mode switches mid-stream */
    }
    generate(512);
    /* Every voice keyed off, rhythm off: whatever decays to silence must be
     * proven silent; voices frozen by RR=0 may keep sounding. */
    for (unsigned bank = 0; bank < (opl3 ? 2u : 1u); bank++)
        for (unsigned c = 0; c < 9; c++) poke(bank * 0x100 + 0xB0 + c, 0);
    poke(0xBD, 0);
    for (unsigned i = 0; i < 20; i++) { generate(480); check_silence_proof(); }
    /* Then release 15 everywhere: every voice must reach a proven silence. */
    for (unsigned bank = 0; bank < (opl3 ? 2u : 1u); bank++)
        for (unsigned r = 0x80; r <= 0x95; r++) poke(bank * 0x100 + r, 0x0F);
    for (unsigned i = 0; i < 20; i++) generate(480);
    CHECK(opl3_silent(&port));
    for (unsigned i = 0; i < 20; i++) { generate(480); check_silence_proof(); }
}
/* Id Software's SD_Shutdown leaves a keyed-off FM modulator frozen by RR=0
 * above the envelope limit while its carrier decays to OFF: exact silence
 * the old every-operator rule never proved. A carrier frozen the same way
 * keeps sounding and is never called silent. */
static void frozen(void)
{
    static const uint8_t regs[][2] = { {0x21, 0x01}, {0x24, 0x01}, {0x41, 0x10}, {0x44, 0x00}, {0x61, 0xF4},
        {0x64, 0xF4}, {0x81, 0x40}, {0x84, 0x4F}, {0xC1, 0x00}, {0xA1, 0x44}, {0xB1, 0x32} };
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) poke(regs[i][0], regs[i][1]);
    bool rising = false;
    CHECK(!opl3_scan(&port, &rising) && rising); /* attack running */
    for (unsigned i = 0; i < 10; i++) generate(480);
    poke(0xB1, 0x00);                            /* key off */
    for (unsigned i = 0; i < 10; i++) generate(480);
    /* DBOPL orders chan[] by 4-op pairs: OPL voice 1 is chan[2]. */
    CHECK(port.chan[2].op[0].state == 1 && port.chan[2].op[0].total_level + port.chan[2].op[0].volume < 384);
    CHECK(opl3_silent(&port));                   /* frozen modulator, carrier OFF */
    check_silence_proof(); frozen_proofs++;
    poke(0x84, 0x40);                            /* the carrier frozen too: */
    poke(0xB1, 0x32); for (unsigned i = 0; i < 10; i++) generate(480);
    poke(0xB1, 0x12); for (unsigned i = 0; i < 20; i++) generate(480);
    CHECK(!opl3_silent(&port));                  /* a held tone, never silent */
    poke(0x84, 0x4F); generate(480);             /* release 15 again */
    for (unsigned i = 0; i < 10; i++) generate(480);
    CHECK(opl3_silent(&port));
}
/* A plain 440 Hz sine (AM pair, modulator at TL 63): the f4:vm-audio note. */
static void note(void)
{
    static const uint8_t regs[][2] = { {0x20, 0x21}, {0x23, 0x21}, {0x40, 0x3F}, {0x43, 0x00}, {0x60, 0xF0}, {0x63, 0xF0},
                                       {0x80, 0x0F}, {0x83, 0x0F}, {0xC0, 0x01}, {0xA0, 0x44}, {0xB0, 0x32} };
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) poke(regs[i][0], regs[i][1]);
    for (unsigned i = 0; i < 40; i++) generate(480);
    poke(0xB0, 0x12);
    generate(480);
}
int main(void)
{
    for (unsigned round = 0; round < 6; round++) {
        ref = new DBOPL::Chip(true);
        ref->Setup(OPL3_RATE);
        opl3_init(&port);
        generate(64);
        if (round == 0) { note(); check_silence_proof(); frozen(); }
        else script(round % 2 == 0, 6000);
        delete ref;
    }
    CHECK(sounding > frames / 4);
    CHECK(silent_proofs > 50 && frozen_proofs == 1);
    std::printf("OPL3 C port vs pinned DBOPL C++: PASS (%llu frames, %llu sounding, %u silence proofs held for 0.25 s, %u checks)\n",
                frames, sounding, silent_proofs, checks);
    /* fx-opl3-adaptive: light mode against DBOPL at 24000 Hz. */
    unsigned long long exact_frames = frames, exact_sounding = sounding;
    light = true; frames = sounding = 0;
    unsigned exact_proofs = silent_proofs;
    for (unsigned round = 0; round < 6; round++) {
        ref = new DBOPL::Chip(true);
        ref->Setup(OPL3_LIGHT_RATE);
        opl3_init(&port);
        opl3_set_light(&port, true);
        generate(64);
        CHECK(opl3_light(&port) && port.light && port.lfo_add == port.noise_add && port.lfo_add > 8000u);
        if (round == 0) note();
        else script(round % 2 == 0, 6000);
        delete ref;
    }
    CHECK(sounding > frames / 4 && silent_proofs > exact_proofs + 50);
    std::printf("OPL3 C port light mode vs pinned DBOPL C++ Setup(%u): PASS (%llu frames, %llu sounding, %u more silence proofs; exact %llu/%llu)\n",
                OPL3_LIGHT_RATE, frames, sounding, silent_proofs - exact_proofs, exact_frames, exact_sounding);
    return 0;
}
