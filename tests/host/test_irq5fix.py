"""fx-irq5fix: the staged copy of a pinned installed tree carries the Sound Blaster IRQ
the VM's card uses (DOSVM_SB_IRQ, 5 since fx-sbirq5), in the field each game's own
SETUP writes, and nothing else changes (docs/validation/fx-irq5fix.md).

Every payload below is synthetic: no game bytes, no build/ links, QEMU or image."""
import json
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import dos_games as games


def header_irq():
    text = (ROOT / 'src/kernel/vm/dosvm_audio_state.h').read_text()
    return int(re.search(r'#define DOSVM_SB_IRQ (\d+)u', text).group(1))


# Synthetic files in each game's saved format (field names from the sources the
# validation record cites; values as the IRQ 7 image's SETUP wrote them).
BUILD_CFG = (b'[Setup]\r\nSetupVersion = "1.3D"\r\n[Screen Setup]\r\nScreenMode = 2\r\n'
             b'ScreenWidth = 320\r\nScreenHeight = 200\r\n'
             b'[Sound Setup]\r\nFXDevice = 0\r\nBlasterAddress = 0x220\r\nBlasterType = 6\r\n'
             b'BlasterInterrupt = 7\r\nBlasterDma8 = 1\r\nBlasterDma16 = 5\r\n[Comm Setup]\r\n'
             b'ComPort = 2\r\nIrqNumber = ~\r\n')
DMX_CFG = b'snd_sfxdevice\t\t3\nsnd_sbport\t\t544\nsnd_sbirq\t\t7\nsnd_sbdma\t\t1\nsnd_mport\t\t816\n'
ROTT_ROT = b'; Sound Blaster Settings\r\nSBType             6\r\nSBPort             $220\r\nSBIrq              7\r\nSBDma8             1\r\n'
DESCENT_CFG = b'DigiDeviceID8=0xe018\r\nDigiPort=0x220\r\nDigiIrq=7\r\nDigiDma=1\r\nMidiDeviceID=0xe003\r\n'
RAPTOR_INI = (b'[Setup]\r\nDetail=1\r\n\r\n[Music]\r\nCardType=5\r\nBasePort=220\r\nIrq=7\r\nDma=1\r\n\r\n'
              b'[SoundFX]\r\nCardType=5\r\nBasePort=220\r\nIrq=7\r\nDma=1\r\nChannels=4\r\n\r\n[Keyboard]\r\nMoveUp=72\r\n')


def digpak(irq):
    """A DIGPAK driver image: two JMPs at file offset 100h, then the base, IRQ and
    DMA words at 106h, 108h and 10Ah (DIGPKAPI.DOC)."""
    return (bytes(range(256)) + b'\xe9\xe5\x0f\xe9\x14\x10' + struct.pack('<HHH', 0x220, irq, 0xFFFF) +
            b'\xb4\x02' + bytes(48))


class FactoryIrq(unittest.TestCase):
    def test_factory_irq_is_the_models(self):
        self.assertEqual(games.sb_factory_irq(), header_irq())
        self.assertEqual(header_irq(), 5)

    def apply(self, ident, files, want_paths):
        changed = games.factory_sb_irq(ident, files)
        self.assertEqual(sorted(changed), sorted(want_paths))
        # Idempotent: a tree that already says 5 (re-measured) is left alone.
        self.assertEqual(games.factory_sb_irq(ident, {**files, **changed}), {})
        return changed

    def test_text_formats_change_only_the_irq_field(self):
        cases = (('duke3d', 'DUKE3D.CFG', BUILD_CFG, b'BlasterInterrupt = 7', b'BlasterInterrupt = 5'),
                 ('shadowwarrior', 'SW.CFG', BUILD_CFG, b'BlasterInterrupt = 7', b'BlasterInterrupt = 5'),
                 ('doom', 'DEFAULT.CFG', DMX_CFG, b'snd_sbirq\t\t7', b'snd_sbirq\t\t5'),
                 ('heretic', 'HERETIC.CFG', DMX_CFG, b'snd_sbirq\t\t7', b'snd_sbirq\t\t5'),
                 ('hexen', 'HEXEN.CFG', DMX_CFG, b'snd_sbirq\t\t7', b'snd_sbirq\t\t5'),
                 ('rott', 'SOUND.ROT', ROTT_ROT, b'SBIrq              7', b'SBIrq              5'),
                 ('descent', 'DESCENT.CFG', DESCENT_CFG, b'DigiIrq=7', b'DigiIrq=5'),
                 ('descent2', 'DESCENT.CFG', DESCENT_CFG, b'DigiIrq=7', b'DigiIrq=5'))
        for ident, path, data, old, new in cases:
            with self.subTest(ident):
                changed = self.apply(ident, {path: data, 'OTHER.EXE': b'MZ'}, [path])
                self.assertEqual(changed[path], data.replace(old, new))
                self.assertEqual(len(changed[path]), len(data))
        changed = self.apply('raptor', {'SETUP.INI': RAPTOR_INI}, ['SETUP.INI'])
        self.assertEqual(changed['SETUP.INI'], RAPTOR_INI.replace(b'Irq=7', b'Irq=5'))
        # The comm port's IrqNumber in the Build CFG is never touched.
        self.assertIn(b'IrqNumber = ~', games.factory_sb_irq('duke3d', {'DUKE3D.CFG': BUILD_CFG})['DUKE3D.CFG'])

    def test_paths_are_read_from_the_pinned_files(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'DUKE3D.CFG'
            path.write_bytes(BUILD_CFG)
            changed = games.factory_sb_irq('duke3d', {'DUKE3D.CFG': path})
            self.assertEqual(changed['DUKE3D.CFG'], BUILD_CFG.replace(b'= 7', b'= 5'))
            self.assertEqual(path.read_bytes(), BUILD_CFG)        # the measured file stays as pinned

    def test_digpak_word_is_poked_like_setup(self):
        pristine, saved = digpak(0xFFFF), digpak(7)
        files = {'SOUNDRV.COM': saved, 'SB16.COM': pristine}
        changed = self.apply('terminal', files, ['SOUNDRV.COM'])
        self.assertEqual(changed['SOUNDRV.COM'], digpak(5))
        self.assertEqual(struct.unpack_from('<H', changed['SOUNDRV.COM'], 0x108)[0], 5)
        # A driver that differs from the pristine copy elsewhere is not a SETUP copy.
        other = bytearray(saved); other[0x106] ^= 1
        with self.assertRaises(ValueError):
            games.factory_sb_irq('terminal', {'SOUNDRV.COM': bytes(other), 'SB16.COM': pristine})
        with self.assertRaises(ValueError):
            games.factory_sb_irq('terminal', {'SOUNDRV.COM': digpak(10), 'SB16.COM': pristine})

    def test_unexpected_contents_refuse(self):
        refusals = (('duke3d', {'DUKE3D.CFG': BUILD_CFG.replace(b'BlasterInterrupt', b'Blaster')}),
                    ('duke3d', {'DUKE3D.CFG': BUILD_CFG + b'[Sound Setup]\r\nBlasterInterrupt = 7\r\n'}),
                    ('duke3d', {'DUKE3D.CFG': BUILD_CFG.replace(b'[Sound Setup]', b'[Other]')}),
                    ('duke3d', {'DUKE3D.CFG': BUILD_CFG.replace(b'BlasterInterrupt = 7', b'BlasterInterrupt = 10')}),
                    ('doom', {'DEFAULT.CFG': DMX_CFG.replace(b'snd_sbirq\t\t7', b'snd_sbirq\t\t2')}),
                    ('raptor', {'SETUP.INI': RAPTOR_INI.replace(b'Irq=7\r\nDma=1\r\nChannels', b'Irq=5\r\nDma=1\r\nChannels')}),
                    ('raptor', {'SETUP.INI': RAPTOR_INI.replace(b'[Music]', b'[Midi]')}),
                    ('terminal', {'SOUNDRV.COM': b'\xe9' * 0x100}))
        for ident, files in refusals:
            with self.subTest(ident=ident, files=sorted(files)):
                with self.assertRaises(ValueError):
                    games.factory_sb_irq(ident, files)

    def test_a_tree_without_the_saved_file_is_untouched(self):
        self.assertEqual(games.factory_sb_irq('duke3d', {'DUKE3D.EXE': b'MZ'}), {})
        self.assertEqual(games.factory_sb_irq('terminal', {'SB16.COM': digpak(0xFFFF)}), {})

    def test_titles_without_a_saved_irq_are_untouched(self):
        catalog = json.loads((ROOT / games.CATALOG).read_text())
        for title in catalog['titles']:
            if title['id'] not in games.SAVED_SB_IRQ:
                self.assertEqual(games.factory_sb_irq(title['id'], {'X': b'BlasterInterrupt = 7\r\n'}), {})

    def test_rewritten_files_are_pinned_configuration(self):
        """Every rewritten file is in the title's installed pins and in its install
        plan's configuration list, so verify_copied reports it as rewritten, never
        as a changed game file."""
        catalog = {t['id']: t for t in json.loads((ROOT / games.CATALOG).read_text())['titles']}
        plans = games.installation_plans(ROOT)
        for ident, spec in games.SAVED_SB_IRQ.items():
            pinned = {row['path'] for row in catalog[ident]['installed']['files']}
            config = set(plans[ident]['comparison']['config'])
            for path, rule in spec.items():
                with self.subTest(ident=ident, path=path):
                    self.assertIn(path, pinned)
                    self.assertIn(path, config)
                    if rule['kind'] == 'word':
                        self.assertIn(rule['pristine'], pinned)

    def test_stage_applies_it_before_the_svga_keys(self):
        source = Path(games.__file__).read_text()
        body = source[source.index('\ndef stage('):source.index('\ndef verify_copied(')]
        self.assertLess(body.index('factory_sb_irq('), body.index('svga_config('))
        cfg = games.factory_sb_irq('duke3d', {'DUKE3D.CFG': BUILD_CFG})['DUKE3D.CFG']
        both = games.svga_config(cfg, (640, 480))
        self.assertIn(b'BlasterInterrupt = 5', both)
        self.assertIn(b'ScreenWidth = 640', both)
        self.assertEqual(both.replace(b'BlasterInterrupt = 5', b'BlasterInterrupt = 7'),
                         games.svga_config(BUILD_CFG, (640, 480)))


if __name__ == '__main__':
    unittest.main()
