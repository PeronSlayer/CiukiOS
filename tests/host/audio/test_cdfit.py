"""Host SF3 loader/encoder acceptance; no images, H1 adapter or emulator."""
import importlib.util
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import tarfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tests/host/audio'))
import test_midisf as midisf


def recipe():
    spec = importlib.util.spec_from_file_location('cdfit_recipe', ROOT / 'assets/audio/soundfonts/prepare.py')
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class CdFit(unittest.TestCase):
    def test_sf3_pcm_and_selection(self):
        mod = recipe()
        full = mod.reference_bank(ROOT / 'build/downloads/fluid-soundfont_3.1.orig.tar.gz')
        inventory = json.loads((ROOT / 'assets/audio/soundfonts/inventory.json').read_text())
        for bank in inventory['banks']:
            path = ROOT / 'assets/audio/soundfonts' / bank['file']
            self.assertTrue(path.is_file(), f'Missing {path}. Provide it with: nice -n 19 python3 '
                            'assets/audio/soundfonts/prepare.py --archive build/downloads/fluid-soundfont_3.1.orig.tar.gz')
            self.assertEqual((path.stat().st_size, mod.digest(path.read_bytes())),
                             (bank['bytes'], bank['sha256']), f'Mismatched prepared SoundFont: {path}')
        out = ROOT / 'build/host/cdfit'
        out.mkdir(parents=True, exist_ok=True)
        # Keep the small executable for the required nm namespace audit.
        exe = midisf.MidiSoundFont().build(out, 'sf3', ['tests/host/audio/cdfit_test.c', 'apps/desktop/soundfont.c'],
                                    extra=['-lm'])
        with tempfile.TemporaryDirectory(dir=out) as temp:
            reference = Path(temp) / 'FluidR3_GM.sf2'
            reference.write_bytes(full)
            del full
            # The original is an oracle input, not a third installed bank.
            store = Path(temp) / 'catalogue'
            store.mkdir()
            subprocess.run(['nice', '-n', '19', str(exe),
                            str(reference),
                            str(ROOT / 'assets/audio/soundfonts/FluidR3_GM.sf3'),
                            str(ROOT / 'assets/audio/soundfonts/FluidR3_Ciuki.sf2'), str(store)], check=True)
        symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(exe)], text=True)
        self.assertFalse(any(line.split()[-1].startswith('stb_vorbis_') for line in symbols.splitlines()))

    def test_reference_input_is_required_and_hash_checked(self):
        mod = recipe()
        out = ROOT / 'build/host/cdfit'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            archive = Path(temp) / 'reference.tar.gz'
            with self.assertRaisesRegex(ValueError, 'Missing FluidR3_GM.sf2.*curl'):
                mod.reference_bank(archive)
            original = b'authored reference bank'
            stream = io.BytesIO()
            with tarfile.open(fileobj=stream, mode='w:gz') as tar:
                info = tarfile.TarInfo('original/FluidR3_GM.sf2')
                info.size = len(original)
                tar.addfile(info, io.BytesIO(original))
            data = stream.getvalue()
            archive.write_bytes(data)
            with self.assertRaisesRegex(ValueError, 'archive SHA-256 mismatch.*curl'):
                mod.reference_bank(archive)
            with patch.object(mod, 'ARCHIVE_SHA256', hashlib.sha256(data).hexdigest()):
                with self.assertRaisesRegex(ValueError, 'full bank SHA-256 mismatch'):
                    mod.reference_bank(archive)
                with patch.object(mod, 'FULL_SHA256', hashlib.sha256(original).hexdigest()):
                    self.assertEqual(mod.reference_bank(archive), original)

    def test_encoder_deterministic_and_malformed(self):
        mod = recipe()
        out = ROOT / 'build/host/cdfit'
        out.mkdir(parents=True, exist_ok=True)
        tool = mod.encoder(out / 'encoder')
        original = midisf.bank()
        compressed = mod.compress(original, tool)
        self.assertEqual(compressed, mod.compress(original, tool))
        self.assertEqual(mod.digest((ROOT / 'assets/audio/soundfonts/sf3encode.c').read_bytes()),
                         json.loads((ROOT / 'assets/audio/soundfonts/inventory.json').read_text())['sf3']['converter_sha256'])
        # Reuse the production loader in a small malformed corpus. Generated
        # SF3 variations include odd smpl length, wrong codec, flags and bounds.
        t = mod.tables(compressed)
        cases = {'good.sf3': (compressed, 0), 'truncated.sf3': (compressed[:-1], 1)}
        import struct
        def variant(edit):
            changed = dict(t)
            edit(changed)
            hydra = [(tag, changed[tag]) for tag, _ in midisf.tables()]
            return midisf.bank(info=[(b'ifil', struct.pack('<HH', 3, 0))], sdta=[(b'smpl', changed[b'smpl'])], hydra=hydra)
        def shdr(offset, value, fmt='<I'):
            def change(t):
                b = bytearray(t[b'shdr']);struct.pack_into(fmt, b, offset, value);t[b'shdr'] = bytes(b)
            return change
        def broken_setup(t):
            data = bytearray(t[b'smpl'])
            data[data.index(b'\x05vorbis')] = 7  # well-framed Ogg, invalid Vorbis setup packet
            at = 0
            while at < len(data):
                size = 27 + data[at + 26]
                size += sum(data[at + 27:at + size])
                data[at + 22:at + 26] = bytes(4)
                crc = 0
                for byte in data[at:at + size]:
                    crc ^= byte << 24
                    for _ in range(8):
                        crc = ((crc << 1) ^ (0x04c11db7 if crc & 0x80000000 else 0)) & 0xffffffff
                struct.pack_into('<I', data, at + 22, crc)
                at += size
            t[b'smpl'] = bytes(data)
        cases.update({
            'offset.sf3': (variant(shdr(24, 0xffffffff)), 1),
            'loop.sf3': (variant(shdr(32, 0xffffffff)), 1),
            'rate.sf3': (variant(shdr(36, 22050)), 1),
            'codec.sf3': (variant(lambda t: t.update({b'smpl': b'Opus' + t[b'smpl'][4:]})), 1),
            'rom.sf3': (variant(shdr(44, 0x8011, '<H')), 1),
            'no-vorbis-flag.sf3': (variant(shdr(44, 1, '<H')), 1),
            'crc.sf3': (variant(lambda t: t.update({b'smpl': t[b'smpl'][:22] + bytes([t[b'smpl'][22] ^ 1]) + t[b'smpl'][23:]})), 1),
            'setup.sf3': (variant(broken_setup), 1),
        })
        with tempfile.TemporaryDirectory(dir=out) as temp:
            folder = Path(temp)
            exe = midisf.MidiSoundFont().build(folder, 'malformed', ['tests/host/audio/cdfit_malformed.c', 'apps/desktop/soundfont.c'], extra=['-lm'])
            for name, (data, want) in cases.items():
                path = folder / name;path.write_bytes(data)
                subprocess.run(['nice', '-n', '19', str(exe), str(path), str(want)], check=True)


if __name__ == '__main__':
    unittest.main()
