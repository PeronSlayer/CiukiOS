#!/usr/bin/env python3
"""Reproduce the audited, minimal C safety patches; upstream/ stays exact."""
from pathlib import Path
import argparse

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
UPSTREAM = ROOT / 'third_party/linux-emu10k1/upstream/sound/pci/emu10k1'
PATCHES = {
    'emu10k1_callback.c': [('FXBUS_MIDI_CHORUS << 28', '(u32)FXBUS_MIDI_CHORUS << 28', 1),
                           ('REG_VAL_PUT(CCR_CACHEINVALIDSIZE, 64)', 'REG_VAL_PUT(CCR_CACHEINVALIDSIZE, 64u)', 1)],
    'emuproc.c': [('1 << idx', '1u << idx', 4), ('1 << 16', '1u << 16', 1)],
    'emupcm.c': [('mix->attn[tmp] << 16', '(u32)mix->attn[tmp] << 16', 1)],
}


def generate(check=False):
    for name, changes in PATCHES.items():
        text = (UPSTREAM / name).read_text()
        for before, after, count in changes:
            assert text.count(before) == count, (name, before)
            text = text.replace(before, after)
        path = HERE / 'patched' / name
        if check:
            assert path.read_text() == text, f'{path}: rerun sources.py'
        else:
            path.parent.mkdir(exist_ok=True)
            path.write_text(text)
    print(f'EMU10K1 source patches PASS: {len(PATCHES)} units')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--check', action='store_true')
    generate(parser.parse_args().check)
