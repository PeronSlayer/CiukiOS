"""fx-midisf host acceptance: SoundFont 2 trust boundary, catalogue and
settings, the shared synth renderer, and native/Win32/DOS MIDI reaching the
one kernel synth service. Host only: no guest, no image build."""
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CC = ['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror']
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']


def chunk(tag, data):
    return tag + struct.pack('<I', len(data)) + data + (b'\0' if len(data) & 1 else b'')


def tables(*, gen_op=51, inst_index=0, sample_index=0, sample_end=4096, rate=44100, sample_type=1,
           terminal_bag=None, nonmonotone=False, zones=1, inst_zones=1, sample_refs=1):
    """The hydra of a 129-preset bank (GM melodic + drum kit) over one saw sample."""
    presets = [(i, 0) for i in range(128)] + [(0, 128)]
    phdr = pbag = pgen = b''
    for i, (program, bank) in enumerate(presets):
        phdr += struct.pack('<20sHHHIII', f'Authored {bank}:{program}'.encode(), program, bank, i * zones, 0, 0, 0)
        for z in range(zones):
            pbag += struct.pack('<HH', 2 * (i * zones + z), 0)
            pgen += struct.pack('<HHHH', gen_op, 12 if bank == 128 else program % 12, 41, inst_index)
    if nonmonotone:
        phdr = phdr[:38 * 5 + 24] + struct.pack('<H', 1) + phdr[38 * 5 + 26:]
    end = len(presets) * zones if terminal_bag is None else terminal_bag
    phdr += struct.pack('<20sHHHIII', b'EOP', 0, 0, end, 0, 0, 0)
    pbag += struct.pack('<HH', 2 * len(presets) * zones, 0)
    pgen += b'\0' * 4
    shdr = struct.pack('<20sIIIIIBbHH', b'Authored saw', 0, sample_end, 128, 3968, rate, 60, 0, 0, sample_type)
    shdr += struct.pack('<20sIIIIIBbHH', b'EOS', 4096, 4096, 4096, 4096, 44100, 0, 0, 0, 1)
    ibag = b''.join(struct.pack('<HH', (1 + sample_refs) * z, 0) for z in range(inst_zones + 1))
    igen = (struct.pack('<HH', 54, 1) + struct.pack('<HH', 53, sample_index) * sample_refs) * inst_zones + b'\0' * 4
    return [(b'phdr', phdr), (b'pbag', pbag), (b'pmod', b'\0' * 10), (b'pgen', pgen),
            (b'inst', struct.pack('<20sH20sH', b'Authored', 0, b'EOI', inst_zones)),
            (b'ibag', ibag), (b'imod', b'\0' * 10), (b'igen', igen), (b'shdr', shdr)]


SAMPLE = struct.pack('<' + 'h' * 4142, *([((i % 128) - 64) * 256 for i in range(4096)] + [0] * 46))


def bank(*, info=None, sdta=None, hydra=None, lists=None, form=b'sfbk', riff_delta=0, extra=b''):
    info = [(b'ifil', struct.pack('<HH', 2, 1)), (b'isng', b'EMU8000\0'), (b'INAM', b'Host MIDI font\0')] if info is None else info
    sdta = [(b'smpl', SAMPLE)] if sdta is None else sdta
    hydra = tables() if hydra is None else hydra
    parts = {b'INFO': b''.join(chunk(*c) for c in info), b'sdta': b''.join(chunk(*c) for c in sdta),
             b'pdta': b''.join(chunk(*c) for c in hydra)}
    body = form + b''.join(chunk(b'LIST', name + parts[name]) for name in (lists or (b'INFO', b'sdta', b'pdta'))) + extra
    return b'RIFF' + struct.pack('<I', len(body) - 8 + 8 + riff_delta) + body


def variants():
    """name -> (bytes, expected): 0 accepted, 'EINVAL'/'EFBIG' rejected."""
    good = tables()
    swapped = [good[1], good[0]] + good[2:]
    info = [(b'ifil', struct.pack('<HH', 2, 1))]
    return {
        'ok-base': (bank(), 0),
        'ok-noname': (bank(info=info), 0),  # INAM missing: ignored (spec 5.3)
        'ok-unknown-info': (bank(info=info + [(b'ZZZZ', b'abc\0'), (b'ICMT', b'x' * 301)]), 0),  # 10.2
        'ok-unknown-generator': (bank(hydra=tables(gen_op=99)), 0),  # 10.3
        'ok-sm24': (bank(sdta=[(b'smpl', SAMPLE), (b'sm24', b'\0' * 2072)]), 0),
        'ok-repeated-samples': (bank(hydra=tables(sample_refs=3)), 0),
        'bad-riff-size': (bank(riff_delta=2), 'EINVAL'),
        'bad-form': (bank(form=b'sfbx'), 'EINVAL'),
        'bad-list-order': (bank(lists=(b'sdta', b'INFO', b'pdta')), 'EINVAL'),
        'bad-extra-list': (bank(extra=chunk(b'LIST', b'junkdata')), 'EINVAL'),
        'bad-no-ifil': (bank(info=[(b'INAM', b'x\0')]), 'EINVAL'),
        'bad-ifil-size': (bank(info=[(b'ifil', b'\2\0\1\0\0\0')]), 'EINVAL'),
        'bad-ifil-major': (bank(info=[(b'ifil', struct.pack('<HH', 3, 0))]), 'EINVAL'),
        'bad-no-smpl': (bank(sdta=[(b'sm24', b'\0' * 2)]), 'EINVAL'),
        'bad-two-smpl': (bank(sdta=[(b'smpl', SAMPLE), (b'smpl', SAMPLE)]), 'EINVAL'),
        'bad-sdta-unknown': (bank(sdta=[(b'smpl', SAMPLE), (b'wave', b'\0\0')]), 'EINVAL'),
        'bad-pdta-order': (bank(hydra=swapped), 'EINVAL'),
        'bad-pdta-unknown': (bank(hydra=good + [(b'pxyz', b'\0' * 4)]), 'EINVAL'),
        'bad-phdr-width': (bank(hydra=[(b'phdr', good[0][1] + b'\0\0')] + good[1:]), 'EINVAL'),
        'bad-nonmonotone': (bank(hydra=tables(nonmonotone=True)), 'EINVAL'),
        'bad-terminal-bag': (bank(hydra=tables(terminal_bag=128)), 'EINVAL'),
        'bad-instrument-index': (bank(hydra=tables(inst_index=1)), 'EINVAL'),
        'bad-sample-index': (bank(hydra=tables(sample_index=1)), 'EINVAL'),
        'bad-sample-end': (bank(hydra=tables(sample_end=999999)), 'EINVAL'),
        'bad-zero-rate': (bank(hydra=tables(rate=0)), 'EINVAL'),
        'bad-rom-sample': (bank(hydra=tables(sample_type=0x8001)), 'EINVAL'),
        'bad-huge-chunk': (bank(info=info)[:12] + b'LIST' + struct.pack('<I', 0x7ffffff0) + bank(info=info)[20:], 'EINVAL'),
        # 129 presets x 3 zones x 400 instrument zones = 154800 regions > 131072.
        'big-regions': (bank(hydra=tables(zones=3, inst_zones=400)), 'EFBIG'),
        'big-repeated-samples': (bank(hydra=tables(sample_refs=60000)), 'EFBIG'),
    }


class MidiSoundFont(unittest.TestCase):
    def build(self, folder, name, sources, defines=(), sanitized=True, extra=()):
        exe = folder / name
        subprocess.run([*CC, *(SANITIZE if sanitized else []), '-D_POSIX_C_SOURCE=200809L',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', *defines,
                        '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
                        *[str(ROOT / p) for p in sources], *extra, '-o', str(exe)], check=True)
        return exe

    def soundfont(self, sanitized):
        out = ROOT / 'build/host/midisf'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as folder:
            folder = Path(folder)
            corpus = folder / 'corpus'
            corpus.mkdir()
            for name, (data, expected) in variants().items():
                (corpus / f'{name}.sf2').write_bytes(data)
                (corpus / f'{name}.expect').write_text(str(expected))
            exe = self.build(folder, 'soundfont', ['tests/host/audio/midisf_test.c', 'apps/desktop/soundfont.c',
                                                    'apps/desktop/midi_synth.c'], sanitized=sanitized, extra=['-lm'])
            subprocess.run(['nice', '-n', '19', str(exe), str(corpus), str(folder)], check=True)

    def test_soundfont(self):
        self.soundfont(True)

    def test_soundfont_plain(self):
        self.soundfont(False)

    def settings(self, sanitized):
        out = ROOT / 'build/host/midisf'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            folder = Path(temp)
            exe = self.build(folder, 'settings', ['tests/host/audio/midisf_settings_test.c',
                                                 'apps/desktop/soundfont.c'],
                             sanitized=sanitized,
                             extra=['-Wl,--wrap=rename,--wrap=fsync'])
            for mode in ('writers', 'recovery'):
                with self.subTest(mode=mode):
                    subprocess.run([str(exe), str(folder), mode], check=True)

    def test_settings_transactions(self):
        self.settings(True)

    def test_settings_transactions_plain(self):
        self.settings(False)

    def routes(self, sanitized):
        out = ROOT / 'build/host/midisf'
        out.mkdir(parents=True, exist_ok=True)
        cases = {
            'native': ['tests/host/audio/midi_test.c', 'src/kernel/audio/midi.c', 'src/kernel/audio/opl3.c'],
            'dos': ['tests/host/audio/vm_midi_port_test.c', 'src/kernel/audio/opl3.c'],
            'win32': ['tests/host/win32/audio/midi_stream_test.c', 'sdk/win32/audio/mix.c', 'sdk/win32/services/bytes.c']}
        with tempfile.TemporaryDirectory(dir=out) as folder:
            for name, sources in cases.items():
                with self.subTest(route=name):
                    exe = self.build(Path(folder), name, [*sources, 'src/kernel/audio/midi_service.c'],
                                     ['-DCIUKI_MIDISF_ROUTE_TEST', '-DCIUKI_HOST_OPL3', *(['-DW32_HOST_MODEL'] if name == 'win32' else [])],
                                     sanitized)
                    subprocess.run(['nice', '-n', '19', str(exe)], check=True)

    def test_routes(self):
        self.routes(True)

    def test_routes_plain(self):
        self.routes(False)


if __name__ == '__main__':
    unittest.main()
