"""fx-acc28: installer media on a generated CD (DOS E:) instead of the host
system volume's /SYSTEM/MEDIA (D:). img27c acc-install-shadowwarrior ran C:
out of space: the staged 13.4 MB of media plus the 2x journal of their copy
to C:\\MEDIA no longer fitted. Installers that rename their own archive in
the source directory (Apogee/3D Realms zip-sfx INSTALL.EXE) still copy it to
C:, but the media no longer occupy the system volume.

Host only: plan validation, the ISO the stager builds, the QEMU drive and the
exploration bootstrap. No runner, QEMU or image."""
import importlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
games = importlib.import_module('dos_games')
acceptance = importlib.import_module('acceptance')
calibrate = importlib.import_module('dos_calibrate')

CD_TITLES = {'shadowwarrior': 'SW', 'raptor': 'RAPTOR', 'duke2': 'DUKE2', 'hocus': 'HOCUS', 'wacky': 'WACKY'}


class InstallMediaCd(unittest.TestCase):
    def test_plans_stage_renaming_installers_on_the_cd(self):
        plans = games.installation_plans(ROOT)
        for title, target in CD_TITLES.items():
            plan = plans[title]
            self.assertEqual(plan['media'], 'E:\\' + target)
            self.assertTrue(games.media_optical(plan))
            installer = next(s for s in plan['steps'] if s['name'] == 'original-installer')
            self.assertEqual(installer['status'], 'needs-lead-calibration')   # draft: the lead recalibrates
            self.assertEqual(installer['command'], 'E:\\' + target + '\\INSTALL.EXE')
            steps = calibrate.load_steps(title, ROOT)['steps']
            copy = [s for s in steps if any(a.get('text', '').startswith('COPY ') for a in s['actions'])]
            self.assertEqual([a['text'] for s in copy for a in s['actions'] if 'text' in a],
                             ['COPY E:\\' + target + '\\*.* C:\\MEDIA\\' + target])
            self.assertEqual([s['verified'] for s in copy], [False])
            self.assertEqual(calibrate.bootstrap(title, False, True)['devices'], {'optical': 'install-media'})
        others = [p for t, p in plans.items() if t not in CD_TITLES]
        self.assertTrue(others and not any(games.media_optical(p) for p in others))
        bad = json.loads((ROOT / games.INSTALL_PLANS).read_text())
        plan = next(p for p in bad['titles'] if p['id'] == 'shadowwarrior')
        plan['media'] = 'E:\\OTHER'
        titles = json.loads((ROOT / games.CATALOG).read_text())['titles']
        with self.assertRaises(ValueError):
            games.check_installation_plans(bad, titles)

    def test_iso_and_drive(self):
        if not shutil.which('xorriso'):
            self.skipTest('xorriso missing')
        files = {'/SW/INSTALL.EXE': b'MZ' + bytes(300), '/SW/SWSW12.SHR': bytes(range(256)) * 40,
                 '/SW/OWNREG.BAT': b'@ECHO OFF\r\n'}
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as work:
            record = games.install_media_iso(work, 'SW', files)
            image = Path(work) / games.INSTALL_MEDIA_ISO
            self.assertEqual(record['image'], 'install-media.iso')
            self.assertEqual(record['size'], image.stat().st_size)
            self.assertEqual(sorted(r['path'] for r in record['files']),
                             ['E:/SW/INSTALL.EXE', 'E:/SW/OWNREG.BAT', 'E:/SW/SWSW12.SHR'])
            listing = subprocess.run(['xorriso', '-indev', str(image), '-ls', '/SW'], capture_output=True, text=True)
            self.assertIn("'SWSW12.SHR'", listing.stdout)
            self.assertEqual(sorted(p.name for p in Path(work).iterdir()), ['install-media.iso'])  # scratch removed
            with self.assertRaises(ValueError):   # never overwrites a staged CD
                games.install_media_iso(work, 'SW', files)
        args = acceptance.qemu_args({'devices': {'optical': 'install-media'}})
        self.assertEqual(args, ['-drive', 'file=install-media.iso,format=raw,if=none,readonly=on,id=ciuki-optical',
                                '-device', 'ide-cd,drive=ciuki-optical,bus=ide.1,unit=0'])

    def test_kernel_maps_the_cd_as_e(self):
        source = (ROOT / 'src/kernel/vm/dos_file_vm.c').read_text()
        # fx-isomount: optical images share the mounted read-only drive table;
        # select as the retained DOS subject, after checking removable media.
        body = source.split('static int dos_e_drive(struct storage *storage, struct vfs_table *table)\n{', 1)[1].split('\n}\n', 1)[0]
        self.assertLess(body.index('VFS_DRIVE_REMOVABLE'), body.index('storage->vfs.ro_volumes[i]'))
        self.assertIn('ro->ops==&iso9660_ops && ro->mounted', body)
        self.assertIn('optical_image_visible(&storage->vfs,i,table->subject)', body)
        identity = (ROOT / 'src/kernel/vm/dos_identity.c').read_text()
        self.assertIn('t->vfs->ro_volumes[r.node->drive] != r.node->ro', identity)
        ifs = (ROOT / 'src/kernel/vm/dos_unified_ifs.c').read_text()
        self.assertIn('o->find.ro==find.ro && o->find.ro_directory==find.ro_directory', ifs)


if __name__ == '__main__':
    unittest.main()
