#!/usr/bin/env python3
"""fx-dxextras: the DirectMusic General MIDI collection, a deterministic DLS
conversion of the reduced FluidR3 bank (FluidR3_Ciuki.sf2, MIT).

    nice -n 19 python3 assets/audio/soundfonts/sf2dls.py

Input: assets/audio/soundfonts/FluidR3_Ciuki.sf2, made by prepare.py from the
pinned Debian archive in build/downloads (inventory.json pins its SHA-256).
Output: assets/audio/soundfonts/FluidR3_Ciuki.dls and dls.json (the record the
image build checks). No downloading; integer arithmetic except the baked gain,
which is rounded per sample, so two runs give the same bytes.

Format: a DLS Level 1 collection (Downloadable Sounds Level 1, MMA 1997; the
structure Wine 10.0's dmusic parses: a 12-byte rgnh, lart/art1, ptbl/wvpl,
16-bit mono PCM waves). DLS Level 2 rgnh (14 bytes) and lar2/art2 are
rejected or ignored by Wine 10.0 dlls/dmusic/instrument.c parse_rgn_chunk
and parse_lart_list, so the DLS Level 2 destinations Wine's dmsynth renders
(EG delay/hold, vibrato LFO, filter, sends, release loops) are carried as
art1 connections; a Level 1 synthesizer ignores connections it does not know.

Mapping (SoundFont 2.01, 8.1.2-8.1.3 generators; DLS units):
* preset -> instrument; bank 128 -> F_INSTRUMENT_DRUMS, other banks -> CC0
  in ulBank bits 8-14 (MIDILOCALE); program -> ulInstrument;
* every preset zone x instrument zone with a sample -> a region, with the
  instrument generator (local over global) plus the preset offset (local over
  global), key and velocity ranges intersected (SF2 9.4 and 9.5);
* Wine's dmsynth plays the first matching region of a note only
  (dlls/dmsynth/synth.c find_region): a linked left/right stereo pair becomes
  one mono wave, (L+R)/2 at pan 0, and overlapping zones become disjoint
  regions owned by the first zone in SF2 order;
* initial attenuation is baked into the wave's PCM with FluidSynth's EMU
  factor (0.4, Wine's libs/fluidsynth sfloader/fluid_defsfont.c
  EMU_ATTENUATION_FACTOR; amplitude 10^(-cB/200)): Wine's dmsynth does not
  apply wsmp lAttenuation, so lAttenuation stays 0;
* tuning: unity note = overridingRootKey or the sample's original pitch;
  sFineTune = fineTune + 100 * coarseTune + the sample's pitch correction;
* loops: sampleModes 1 -> WLOOP_TYPE_FORWARD, 3 -> WLOOP_TYPE_RELEASE, with
  the sample header loop and the address offsets (fine and coarse);
* envelopes, LFOs, filter, pan and sends -> absolute art1 connections (time
  cents and absolute pitch cents are the same numbers in both formats, scaled
  by 65536; DLS sustain is a percentage: EG1 100 * (1 - cB / 960), the DLS
  96 dB range, EG2 100 - permille / 10), LFO/EG modulation depths -> source
  connections, keynum-to-hold/decay -> KEYNUMBER connections over 128 keys
  with the SF2 key-60 origin moved into the absolute time.
Not carried: SF2 modulators (imod/pmod) and scaleTuning other than 100 (no
DLS 1 connection reaches Wine's GEN_SCALETUNE); counted in dls.json.
"""
# SPDX-License-Identifier: MIT
from array import array
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys

HERE = Path(__file__).resolve().parent
SOURCE_NAME = 'FluidR3_Ciuki.sf2'
OUTPUT_NAME = 'FluidR3_Ciuki.dls'
RECORD = HERE / 'dls.json'
RECIPE = 'sf2-dls1-firstmatch-monomix-v1'
EMU_ATTENUATION_FACTOR = 0.4
LIMIT = 32 * 1024 * 1024  # the reduced-bank budget (scripts/build_image.py)

# DLS 1/2 connection constants (Wine include/dls1.h, dls2.h).
SRC_NONE, SRC_LFO, SRC_KEYNUMBER, SRC_EG2, SRC_VIBRATO = 0x000, 0x001, 0x003, 0x005, 0x009
DST_GAIN, DST_PITCH, DST_PAN = 0x001, 0x003, 0x004
DST_CHORUS, DST_REVERB = 0x080, 0x081
DST_LFO_FREQUENCY, DST_LFO_STARTDELAY = 0x104, 0x105
DST_VIB_FREQUENCY, DST_VIB_STARTDELAY = 0x114, 0x115
DST_EG1 = {'attack': 0x206, 'decay': 0x207, 'release': 0x209, 'sustain': 0x20A, 'delay': 0x20B, 'hold': 0x20C}
DST_EG2 = {'attack': 0x30A, 'decay': 0x30B, 'release': 0x30D, 'sustain': 0x30E, 'delay': 0x30F, 'hold': 0x310}
DST_FILTER_CUTOFF, DST_FILTER_Q = 0x500, 0x501
F_INSTRUMENT_DRUMS = 0x80000000
WLOOP_TYPE_FORWARD, WLOOP_TYPE_RELEASE = 0, 1
ZERO_TIME = -0x80000000  # absolute time 0 (DLS: 0x80000000)

# SF2 generator numbers and defaults (SoundFont 2.01, 8.1.3).
G = dict(start=0, end=1, startloop=2, endloop=3, startcoarse=4, mod_lfo_pitch=5, vib_lfo_pitch=6,
         mod_env_pitch=7, filter_fc=8, filter_q=9, mod_lfo_filter=10, mod_env_filter=11, endcoarse=12,
         mod_lfo_volume=13, chorus=15, reverb=16, pan=17, mod_lfo_delay=21, mod_lfo_freq=22, vib_lfo_delay=23,
         vib_lfo_freq=24, mod_delay=25, mod_attack=26, mod_hold=27, mod_decay=28, mod_sustain=29,
         mod_release=30, key_mod_hold=31, key_mod_decay=32, vol_delay=33, vol_attack=34, vol_hold=35,
         vol_decay=36, vol_sustain=37, vol_release=38, key_vol_hold=39, key_vol_decay=40, instrument=41,
         key_range=43, vel_range=44, startloopcoarse=45, attenuation=48, endloopcoarse=50, coarse_tune=51,
         fine_tune=52, sample_id=53, sample_modes=54, scale_tuning=56, exclusive_class=57, root_key=58)
DEFAULTS = {G['filter_fc']: 13500, G['mod_lfo_delay']: -12000, G['vib_lfo_delay']: -12000, G['mod_delay']: -12000,
            G['mod_attack']: -12000, G['mod_hold']: -12000, G['mod_decay']: -12000, G['mod_release']: -12000,
            G['vol_delay']: -12000, G['vol_attack']: -12000, G['vol_hold']: -12000, G['vol_decay']: -12000,
            G['vol_release']: -12000, G['scale_tuning']: 100, G['root_key']: -1,
            G['key_range']: 127 << 8, G['vel_range']: 127 << 8}
# Instrument-only generators: a preset value is not added (SF2 8.5).
NOT_ADDITIVE = {G[n] for n in ('start', 'end', 'startloop', 'endloop', 'startcoarse', 'endcoarse',
                               'startloopcoarse', 'endloopcoarse', 'sample_id', 'sample_modes',
                               'exclusive_class', 'root_key', 'key_range', 'vel_range', 'instrument')} | {46, 47}


def chunks(data):
    at = 0
    while at < len(data):
        if len(data) - at < 8:
            raise ValueError('truncated RIFF chunk')
        tag, size = struct.unpack_from('<4sI', data, at)
        if size > len(data) - at - 8:
            raise ValueError('RIFF chunk overflow')
        yield tag, data[at + 8:at + 8 + size]
        at += 8 + size + (size & 1)


def chunk(tag, data):
    return struct.pack('<4sI', tag, len(data)) + data + b'\0' * (len(data) & 1)


def lst(kind, *parts):
    return chunk(b'LIST', kind + b''.join(parts))


def sf2_tables(data):
    tag, body = next(chunks(data))
    if tag != b'RIFF' or body[:4] != b'sfbk' or len(body) + 8 != len(data):
        raise ValueError('not an exact SF2 RIFF')
    result = {}
    for tag, body in chunks(body[4:]):
        if tag == b'LIST':
            for sub, payload in chunks(body[4:]):
                if sub in result:
                    raise ValueError('duplicate SF2 sub-chunk')
                result[sub] = payload
    for name, size in ((b'phdr', 38), (b'pbag', 4), (b'pgen', 4), (b'inst', 22), (b'ibag', 4), (b'igen', 4),
                       (b'shdr', 46), (b'smpl', 2)):
        if name not in result or len(result[name]) % size:
            raise ValueError('missing or unaligned SF2 table ' + name.decode())
    return result


def records(blob, size, fmt):
    return [struct.unpack_from(fmt, blob, at) for at in range(0, len(blob), size)]


def name_of(raw):
    return raw.split(b'\0', 1)[0].decode('latin-1').strip()


class Bank:
    def __init__(self, data):
        t = sf2_tables(data)
        self.phdr = records(t[b'phdr'], 38, '<20sHHHIII')
        self.pbag = records(t[b'pbag'], 4, '<HH')
        self.pgen = records(t[b'pgen'], 4, '<Hh')
        self.inst = records(t[b'inst'], 22, '<20sH')
        self.ibag = records(t[b'ibag'], 4, '<HH')
        self.igen = records(t[b'igen'], 4, '<Hh')
        self.shdr = records(t[b'shdr'], 46, '<20sIIIIIBbHH')
        self.pmod = len(t[b'pmod']) // 10 - 1 if b'pmod' in t else 0
        self.imod = len(t[b'imod']) // 10 - 1 if b'imod' in t else 0
        self.smpl = array('h')
        self.smpl.frombytes(t[b'smpl'])
        if sys.byteorder != 'little':
            self.smpl.byteswap()

    def zones(self, bags, gens, first, last):
        """[(global generators, [local generators...])] of one preset/instrument."""
        found = []
        for b in range(first, last):
            g = {}
            for op, value in gens[bags[b][0]:bags[b + 1][0]]:
                g[op] = value
            found.append(g)
        terminal = G['sample_id'] if gens is self.igen else G['instrument']
        if found and terminal not in found[0]:
            return found[0], [z for z in found[1:] if terminal in z]
        return {}, [z for z in found if terminal in z]


def bounds(value):
    lo, hi = value & 0xff, (value >> 8) & 0xff
    return lo, hi


def flatten(bank, preset_index):
    """Every sample zone of a preset, in SF2 order: (key lo, hi, vel lo, hi, generators)."""
    p = bank.phdr[preset_index]
    pglobal, plocal = bank.zones(bank.pbag, bank.pgen, p[3], bank.phdr[preset_index + 1][3])
    out = []
    for pz in plocal:
        pg = dict(pglobal)
        pg.update(pz)
        i = pg[G['instrument']]
        iglobal, ilocal = bank.zones(bank.ibag, bank.igen, bank.inst[i][1], bank.inst[i + 1][1])
        for iz in ilocal:
            g = dict(DEFAULTS)
            g.update(iglobal)
            g.update(iz)
            for op, value in pg.items():
                if op not in NOT_ADDITIVE:
                    g[op] = g.get(op, 0) + value
            pk, ik = bounds(pg.get(G['key_range'], 127 << 8)), bounds(g[G['key_range']])
            pv, iv = bounds(pg.get(G['vel_range'], 127 << 8)), bounds(g[G['vel_range']])
            k = (max(pk[0], ik[0]), min(pk[1], ik[1]))
            v = (max(pv[0], iv[0]), min(pv[1], iv[1]))
            if k[0] <= k[1] and v[0] <= v[1]:
                out.append([k[0], k[1], v[0], v[1], g])
    return out


def merge_stereo(bank, zones):
    """A left zone (sampleType 4) and a right zone (2) over the same keys and
    velocities, linked by sampleLink or (FluidR3 leaves sampleLink 0) the
    first such complementary zone, become one zone: one mono wave, pan 0."""
    used, merged = set(), []
    for n, z in enumerate(zones):
        if n in used:
            continue
        sid = z[4][G['sample_id']]
        s = bank.shdr[sid]
        partner = None
        if s[9] in (2, 4):
            for m in range(n + 1, len(zones)):
                o = zones[m]
                if m in used or o[:4] != z[:4]:
                    continue
                oid = o[4][G['sample_id']]
                t = bank.shdr[oid]
                if t[9] == 6 - s[9] and ((s[8] == oid and t[8] == sid) or (s[8] == 0 and t[8] == 0)):
                    partner = m
                    break
        if partner is not None:
            used.add(partner)
            left, right = (z, zones[partner]) if s[9] == 4 else (zones[partner], z)
            g = dict(left[4])
            g[G['pan']] = 0
            merged.append(z[:4] + [g, (left[4][G['sample_id']], right[4][G['sample_id']])])
        else:
            merged.append(z[:4] + [z[4], None])
    return merged


def disjoint(zones):
    """First-match ownership over the key x velocity grid, merged back into
    rectangles: [(key lo, hi, vel lo, hi, zone index)]."""
    kcuts = sorted({0, 128} | {z[0] for z in zones} | {z[1] + 1 for z in zones})
    vcuts = sorted({0, 128} | {z[2] for z in zones} | {z[3] + 1 for z in zones})
    columns = []
    for k0, k1 in zip(kcuts, kcuts[1:]):
        column = []
        for v0, v1 in zip(vcuts, vcuts[1:]):
            owner = next((n for n, z in enumerate(zones) if z[0] <= k0 and k1 - 1 <= z[1] and z[2] <= v0 and v1 - 1 <= z[3]), None)
            if column and column[-1][2] == owner and column[-1][1] == v0 - 1:
                column[-1] = (column[-1][0], v1 - 1, owner)
            else:
                column.append((v0, v1 - 1, owner))
        columns.append((k0, k1 - 1, [c for c in column if c[2] is not None]))
    rects = []
    for k0, k1, column in columns:
        if rects and rects[-1][0][1] == k0 - 1 and rects[-1][1] == column:
            rects[-1] = ((rects[-1][0][0], k1), column)
        else:
            rects.append(((k0, k1), column))
    return [(k[0], k[1], v0, v1, n) for k, column in rects for v0, v1, n in column]


def timecents(value):
    return ZERO_TIME if value <= -12000 else value * 65536


def connection(source, destination, scale, control=0, transform=0):
    return struct.pack('<HHHHi', source, control, destination, transform, scale)


def articulation(g, counters):
    """art1 connections for one region (absolute values, then depths)."""
    c = []
    for env, dst, prefix in (('vol', DST_EG1, 'vol_'), ('mod', DST_EG2, 'mod_')):
        for part in ('delay', 'attack', 'hold', 'decay', 'release'):
            value = g[G[prefix + part]]
            if part in ('hold', 'decay'):
                key = g.get(G[('key_vol_' if env == 'vol' else 'key_mod_') + part], 0)
                value -= 60 * key  # SF2 keynum scaling is relative to key 60
                if key:
                    c.append(connection(SRC_KEYNUMBER, dst[part], key * 128 * 65536))
            c.append(connection(SRC_NONE, dst[part], timecents(value)))
        if env == 'vol':
            level = max(0, min(1000, 1000 - g.get(G['vol_sustain'], 0) * 1000 // 960))
        else:
            level = max(0, min(1000, 1000 - g.get(G['mod_sustain'], 0)))
        c.append(connection(SRC_NONE, dst['sustain'], level * 65536 // 10))
    c.append(connection(SRC_NONE, DST_LFO_FREQUENCY, g.get(G['mod_lfo_freq'], 0) * 65536))
    c.append(connection(SRC_NONE, DST_LFO_STARTDELAY, timecents(g[G['mod_lfo_delay']])))
    c.append(connection(SRC_NONE, DST_VIB_FREQUENCY, g.get(G['vib_lfo_freq'], 0) * 65536))
    c.append(connection(SRC_NONE, DST_VIB_STARTDELAY, timecents(g[G['vib_lfo_delay']])))
    fc = g[G['filter_fc']]
    c.append(connection(SRC_NONE, DST_FILTER_CUTOFF, 0x7fffffff if fc >= 13500 else fc * 65536))
    c.append(connection(SRC_NONE, DST_FILTER_Q, max(0, g.get(G['filter_q'], 0)) * 65536))
    c.append(connection(SRC_NONE, DST_PAN, max(-500, min(500, g.get(G['pan'], 0))) * 65536))
    c.append(connection(SRC_NONE, DST_CHORUS, max(0, min(1000, g.get(G['chorus'], 0))) * 65536))
    c.append(connection(SRC_NONE, DST_REVERB, max(0, min(1000, g.get(G['reverb'], 0))) * 65536))
    for name, source, destination in (('mod_lfo_pitch', SRC_LFO, DST_PITCH), ('vib_lfo_pitch', SRC_VIBRATO, DST_PITCH),
                                      ('mod_env_pitch', SRC_EG2, DST_PITCH), ('mod_lfo_filter', SRC_LFO, DST_FILTER_CUTOFF),
                                      ('mod_env_filter', SRC_EG2, DST_FILTER_CUTOFF), ('mod_lfo_volume', SRC_LFO, DST_GAIN)):
        if g.get(G[name], 0):
            c.append(connection(source, destination, g[G[name]] * 65536))
    if g[G['scale_tuning']] != 100:
        counters['scale_tuning_not_100'] += 1
    return chunk(b'art1', struct.pack('<II', 8, len(c)) + b''.join(c))


class Pool:
    """One mono 16-bit wave per (samples, address window, baked attenuation)."""

    def __init__(self, bank):
        self.bank, self.keys, self.waves, self.mixed = bank, {}, [], 0

    def wave(self, g, pair):
        sid = g[G['sample_id']]
        s = self.bank.shdr[sid]
        start = s[1] + g.get(G['start'], 0) + 32768 * g.get(G['startcoarse'], 0)
        end = s[2] + g.get(G['end'], 0) + 32768 * g.get(G['endcoarse'], 0)
        if not 0 <= start < end <= len(self.bank.smpl):
            raise ValueError('sample window outside smpl: ' + name_of(s[0]))
        attenuation = max(0, g.get(G['attenuation'], 0))
        key = (pair or (sid,), g.get(G['start'], 0), g.get(G['end'], 0), g.get(G['startcoarse'], 0),
               g.get(G['endcoarse'], 0), attenuation)
        if key in self.keys:
            return self.keys[key], start
        rate = s[5]
        if pair:
            other = self.bank.shdr[pair[1] if pair[0] == sid else pair[0]]
            ostart = other[1] + (start - s[1])
            if other[5] != rate or other[2] - other[1] != s[2] - s[1]:
                pair = None  # unequal partner: the left channel alone
        if pair:
            self.mixed += 1
        gain = 10.0 ** (-EMU_ATTENUATION_FACTOR * attenuation / 200.0)
        out = array('h')
        smpl = self.bank.smpl
        if pair:
            for n in range(end - start):
                x = (smpl[start + n] + smpl[ostart + n]) / 2.0 * gain
                out.append(max(-32768, min(32767, int(round(x)))))
        elif attenuation:
            for n in range(start, end):
                out.append(max(-32768, min(32767, int(round(smpl[n] * gain)))))
        else:
            out = smpl[start:end]
        if sys.byteorder != 'little':
            out = array('h', out)
            out.byteswap()
        fmt = struct.pack('<HHIIHHH', 1, 1, rate, rate * 2, 2, 16, 0)  # WAVEFORMATEX, cbSize 0
        info = lst(b'INFO', chunk(b'INAM', name_of(s[0]).encode('latin-1') + b'\0'))
        self.waves.append(lst(b'wave', chunk(b'fmt ', fmt), chunk(b'data', out.tobytes()), info))
        self.keys[key] = len(self.waves) - 1
        return self.keys[key], start


def region(bank, pool, k0, k1, v0, v1, zone, counters):
    g, pair = zone[4], zone[5]
    index, start = pool.wave(g, pair)
    s = bank.shdr[g[G['sample_id']]]
    root = g[G['root_key']]
    if root < 0:
        root = s[6] if s[6] <= 127 else 60
    fine = g.get(G['fine_tune'], 0) + 100 * g.get(G['coarse_tune'], 0) + s[7]
    loops = b''
    mode = g.get(G['sample_modes'], 0) & 3
    if mode in (1, 3):
        lstart = s[3] + g.get(G['startloop'], 0) + 32768 * g.get(G['startloopcoarse'], 0) - start
        lend = s[4] + g.get(G['endloop'], 0) + 32768 * g.get(G['endloopcoarse'], 0) - start
        if 0 <= lstart < lend:
            loops = struct.pack('<IIII', 16, WLOOP_TYPE_FORWARD if mode == 1 else WLOOP_TYPE_RELEASE, lstart, lend - lstart)
    wsmp = struct.pack('<IHhiII', 20, root, max(-32768, min(32767, fine)), 0, 0, 1 if loops else 0) + loops
    exclusive = g.get(G['exclusive_class'], 0)
    rgnh = struct.pack('<HHHHHH', k0, k1, v0, v1, 0, exclusive if 0 < exclusive <= 15 else 0)
    wlnk = struct.pack('<HHII', 0, 0, 1, index)
    counters['regions'] += 1
    return lst(b'rgn ', chunk(b'rgnh', rgnh), chunk(b'wsmp', wsmp), chunk(b'wlnk', wlnk),
               lst(b'lart', articulation(g, counters)))


def convert(data):
    bank = Bank(data)
    pool = Pool(bank)
    counters = {'regions': 0, 'scale_tuning_not_100': 0, 'stereo_pairs_mixed': 0, 'overlapping_zones_dropped': 0}
    instruments = []
    order = sorted(range(len(bank.phdr) - 1), key=lambda i: (bank.phdr[i][2], bank.phdr[i][1]))
    for i in order:
        p = bank.phdr[i]
        zones = merge_stereo(bank, flatten(bank, i))
        counters['stereo_pairs_mixed'] += sum(1 for z in zones if z[5])
        rects = disjoint(zones)
        counters['overlapping_zones_dropped'] += len(zones) - len({r[4] for r in rects})
        regions = [region(bank, pool, k0, k1, v0, v1, zones[n], counters) for k0, k1, v0, v1, n in rects]
        locale = (F_INSTRUMENT_DRUMS if p[2] == 128 else (p[2] & 0x7f) << 8, p[1] & 0x7f)
        insh = struct.pack('<III', len(regions), *locale)
        info = lst(b'INFO', chunk(b'INAM', name_of(p[0]).encode('latin-1') + b'\0'))
        instruments.append(lst(b'ins ', chunk(b'insh', insh), lst(b'lrgn', *regions), info))
    offsets, at = [], 0
    for w in pool.waves:
        offsets.append(at)
        at += len(w)
    ptbl = struct.pack('<II', 8, len(offsets)) + b''.join(struct.pack('<I', o) for o in offsets)
    info = lst(b'INFO',
               chunk(b'INAM', b'FluidR3 GM (CiukiOS DLS)\0'),
               chunk(b'ICOP', b'Copyright 2000-2002, 2008 Frank Wen. MIT licence (LICENSE-FluidR3.txt)\0'),
               chunk(b'ICMT', ('Converted from FluidR3_Ciuki.sf2 by CiukiOS sf2dls.py, recipe ' + RECIPE + '\0').encode()))
    body = (b'DLS ' + chunk(b'vers', struct.pack('<II', (3 << 16) | 1, 0)) +
            chunk(b'colh', struct.pack('<I', len(instruments))) + lst(b'lins', *instruments) +
            chunk(b'ptbl', ptbl) + lst(b'wvpl', *pool.waves) + info)
    result = chunk(b'RIFF', body)
    if len(result) > LIMIT:
        raise ValueError('DLS collection exceeds the 32 MiB budget')
    counters.update(instruments=len(instruments), waves=len(pool.waves), mono_mixed_waves=pool.mixed, sf2_modulators_not_carried=bank.pmod + bank.imod,
                    drum_kits=sum(1 for i in order if bank.phdr[i][2] == 128),
                    gm_programs=len({bank.phdr[i][1] for i in order if bank.phdr[i][2] == 0}))
    return result, counters


def digest(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--input', type=Path, default=HERE / SOURCE_NAME)
    parser.add_argument('--output', type=Path, default=HERE / OUTPUT_NAME)
    parser.add_argument('--check', action='store_true', help='convert and compare with dls.json; write nothing')
    args = parser.parse_args()
    data = args.input.read_bytes()
    inventory = json.loads((HERE / 'inventory.json').read_text())
    pinned = next(b for b in inventory['banks'] if b['file'] == SOURCE_NAME)
    if digest(data) != pinned['sha256'] or len(data) != pinned['bytes']:
        raise SystemExit(SOURCE_NAME + ' differs from inventory.json')
    result, counters = convert(data)
    record = {'schema': 1, 'file': OUTPUT_NAME, 'format': 'DLS Level 1 (art1 with DLS Level 2 destinations)',
              'recipe': RECIPE, 'converter_sha256': digest(Path(__file__).read_bytes()),
              'input': SOURCE_NAME, 'input_sha256': pinned['sha256'], 'archive_sha256': inventory['archive_sha256'],
              'archive': inventory['archive'], 'license': 'MIT', 'sha256': digest(result), 'bytes': len(result),
              **counters}
    if args.check:
        old = json.loads(RECORD.read_text())
        if old != record:
            raise SystemExit('dls.json does not describe this conversion: ' +
                             json.dumps({k: (old.get(k), v) for k, v in record.items() if old.get(k) != v}))
        print('PASS', OUTPUT_NAME, record['sha256'], record['bytes'])
        return
    args.output.write_bytes(result)
    RECORD.write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
    print(json.dumps(record, indent=2, sort_keys=True))


if __name__ == '__main__':
    main()
