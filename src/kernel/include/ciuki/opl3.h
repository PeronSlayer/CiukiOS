/* Integer OPL3 (YMF262) synthesizer for DOS VM audio (f4-05): a C port of
 * DOSBox's DBOPL with its floating-point tables precomputed for 48000 Hz.
 *
 *  Copyright (C) 2002-2021  The DOSBox Team
 *  C port for CiukiOS (f4-05), 2026.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 *
 * Source: third_party/vsbhda (VSBHDA 75fa4bb, src/DBOPL.CPP and DBOPL.H,
 * unmodified upstream). Decisions: docs/design/f4-acceptance.md, f4-05.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CIUKI_OPL3_H
#define CIUKI_OPL3_H
#include <stdint.h>
#include <stdbool.h>

#define OPL3_RATE 48000u /* output frames per second (the mixer rate) */
#define OPL3_LIGHT_RATE 24000u /* fx-opl3-adaptive: the light mode's internal rate */

struct opl3_op {
    uint32_t wave_base;     /* offset of the waveform in the shared wave table */
    uint32_t wave_mask, wave_start;
    uint32_t wave_index, wave_add, wave_current;
    uint32_t chan_data, freq_mul, vibrato;
    int32_t sustain_level, total_level;
    uint32_t current_level;
    int32_t volume;
    uint32_t attack_add, decay_add, release_add, rate_index;
    uint8_t rate_zero, key_on, state;
    uint8_t reg20, reg40, reg60, reg80, regE0;
    uint8_t tremolo_mask, vib_strength, ksr;
    uint8_t light;          /* fx-opl3-adaptive: rates from the 24000 Hz tables */
};

struct opl3_chan {
    struct opl3_op op[2]; /* first: pointer arithmetic over adjacent channels */
    uint32_t chan_data;
    int32_t old[2];
    uint8_t feedback, regB0, regC0, four_mask, mode;
    int8_t mask_left, mask_right;
};

struct opl3_chip {
    struct opl3_chan chan[18];
    uint32_t lfo_counter, lfo_add, noise_counter, noise_add, noise_value;
    uint8_t reg104, reg08, reg04, regBD, vibrato_index, tremolo_index;
    int8_t vibrato_sign;
    uint8_t vibrato_shift, tremolo_value, vibrato_strength, tremolo_strength, wave_form_mask;
    int8_t opl3_active; /* 0 or -1 (NEW set) */
    /* fx-opl3-adaptive: light mode (DBOPL at 24000 Hz, interpolated), the
     * last frame output and whether it is still due as the next frame. */
    uint8_t light, pending, want, fade_left, rendered;
    int32_t last[2];
    int32_t fade[2 * 64]; /* OPL3_FADE_FRAMES of the old mode during a switch */
};
#define OPL3_FADE_FRAMES 64u /* 1.33 ms crossfade at a mode switch */

/* Chip(true) followed by Setup(48000): every register cleared in OPL3 and
 * then OPL2 mode, as DBOPL does. No allocation, no FPU. */
void opl3_init(struct opl3_chip *chip);
/* One register write, index 000h-1FFh (array 1 at 100h). */
void opl3_write(struct opl3_chip *chip, unsigned reg, uint8_t value);
/* Generates frames of interleaved stereo int32 samples (unclipped, DBOPL's
 * scale: one full-level operator is about +-4084). OPL2 mode is mono on both
 * channels; OPL3 mode honours C0h bits 4 (left) and 5 (right). */
void opl3_generate(struct opl3_chip *chip, int32_t *stereo, unsigned frames);
/* True when the chip produces exact silence until its next register write:
 * every operator that reaches the output (carriers, AM pairs, 4-op outputs,
 * rhythm voices) is past the envelope limit and cannot rise (fx-dosaudioidle;
 * modulators and channels the chip does not render do not count). */
bool opl3_silent(const struct opl3_chip *chip);
/* opl3_silent, and in *rising whether an output operator is in a running
 * attack: the chip can then become audible without another register write. */
bool opl3_scan(const struct opl3_chip *chip, bool *rising);

/* fx-opl3-adaptive (owner decision 2026-11-10, "Leggera, automatica").
 * Exact mode is the DBOPL port above at 48000 Hz, bit for bit. Light mode
 * runs the same DBOPL at 24000 Hz (its own Setup(24000) tables, DOSBox's
 * lower `oplrate`) and opl3_generate interpolates it linearly back to
 * 48000 Hz: half the operator work. Switching keeps phases, envelopes and
 * the output timeline continuous; it may happen between any two calls. */
/* The wanted mode; the next opl3_generate applies it with a crossfade. */
void opl3_set_light(struct opl3_chip *chip, bool light);
bool opl3_light(const struct opl3_chip *chip);
/* Frames at the chip's internal rate (48000 or 24000 Hz): the wanted mode
 * applies at once, no fade, no interpolation, no pending frame. For the
 * host comparison of the light mode with DBOPL's own Setup(24000). */
void opl3_generate_native(struct opl3_chip *chip, int32_t *stereo, unsigned frames);

/* The adaptive policy: one decision per window of CPU accounting. Light
 * after OPL3_POLICY_HEAVY_WINDOWS consecutive windows at or above
 * OPL3_POLICY_HEAVY_PERMILLE busy, or at once after an audio deadline miss
 * or underrun; exact again only after OPL3_POLICY_CALM_WINDOWS consecutive
 * windows at or below OPL3_POLICY_CALM_PERMILLE with no miss. The gap
 * between the thresholds is larger than what the light mode itself frees,
 * so the change it causes cannot undo it. */
#define OPL3_POLICY_WINDOW_MS 250u
#define OPL3_POLICY_HEAVY_PERMILLE 900u
#define OPL3_POLICY_HEAVY_WINDOWS 2u
#define OPL3_POLICY_CALM_PERMILLE 750u
#define OPL3_POLICY_CALM_WINDOWS 8u
enum opl3_policy_reason { OPL3_REASON_NONE, OPL3_REASON_BUSY, OPL3_REASON_DEADLINE, OPL3_REASON_IDLE };
struct opl3_policy {
    bool light;
    uint8_t heavy, calm, reason;
    uint32_t changes;
};
/* One window: busy share in permille and whether the audio refill missed a
 * deadline or underran in it. Returns true when the wanted mode changed
 * (p->light, p->reason). */
bool opl3_policy_window(struct opl3_policy *p, unsigned busy_permille, bool late);
const char *opl3_policy_reason_name(unsigned reason);
/* Busy share in permille of a window, without 64-bit division (i686). */
unsigned opl3_busy_permille(uint64_t cycles, uint64_t idle);
#endif
