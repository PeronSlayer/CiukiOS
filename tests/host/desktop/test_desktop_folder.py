"""Desktop folder host input replay, ASan/UBSan; no QEMU or image build."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
import importlib.util as _review_util  # optional PNG review copies (frame_review.py, any import mode)
_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)
capture = _review.capture
from .test_window_resize import png
from . import icon_assets

ROOT = Path(__file__).resolve().parents[3]

class DesktopFolderTests(unittest.TestCase):
    def test_folder_shell_replay(self):
        parent=ROOT / 'build/host'
        parent.mkdir(parents=True,exist_ok=True)
        review=ROOT / 'build/f2-42'
        review.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='desktop-folder-',dir=parent) as tmp:
            folder=Path(tmp)
            env=dict(os.environ,TMPDIR=tmp,ASAN_OPTIONS='detect_leaks=0')
            common=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                    '-include',str(ROOT / 'tests/host/desktop/replay_base.h'),'-D_POSIX_C_SOURCE=200809L','-DCIUKI_DESK_CLIP_STATE','-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
                    *icon_assets.defines(),'-I',str(ROOT / 'apps/desktop'),'-I',str(ROOT / 'src/kernel/include')]
            sources=['tests/host/desktop/desktop_folder_test.c','tests/host/desktop/fake.c','tests/host/desktop/fake_vfs.c',
                     *('apps/desktop/'+n+'.c' for n in ('client','protocol','input','compositor','theme','shell','autoplay','autoplay_content','settings','power_policy','wallpaper','keymap','folder')),
                     'apps/files/model.c','apps/files/transfer.c','apps/libdeskui/draw.c','apps/libdeskui/widgets.c','apps/libdeskui/list.c','apps/libdeskui/menu.c','apps/libdeskui/dialog.c', 'apps/libdeskui/controls.c', 'apps/libdeskui/commdlg.c','apps/libdeskui/textarea.c','apps/libdeskui/icons.c','apps/libdeskui/icon_map.c','apps/libdeskui/iconx.c','apps/libdeskui/fileicon.c']
            objects=[]
            for i,source in enumerate(sources):
                target=folder / f'{i}.o'
                subprocess.run([*common,*(['-Dfake_reset=fake_tree_reset'] if source.endswith('fake_vfs.c') else []),
                                '-c',str(ROOT / source),'-o',str(target)],check=True,env=env)
                objects.append(str(target))
            binary=folder / 'folder-test'
            subprocess.run(['clang','-fsanitize=address,undefined',*objects,'-o',str(binary)],check=True,env=env)
            spec=importlib.util.spec_from_file_location('folder_portrait',ROOT / 'apps/desktop/convert_portrait.py')
            converter=importlib.util.module_from_spec(spec);spec.loader.exec_module(converter)
            portrait=folder / 'portrait.xrgb';portrait.write_bytes(converter.convert(ROOT / 'assets/brand/ciuki-logo.png'))
            frames=folder / 'frames';frames.mkdir()
            for kind in ('rename','delete','copy','move','new','properties','wizard','browse','rename-volume','delete-volume','copy-volume','move-volume','browse-edit','next-edit','native-listing','web-click'):
                with self.subTest(accepted=kind):
                    accepted=subprocess.run([str(binary),'--accepted',kind],capture_output=True,text=True,env=env,timeout=30)
                    self.assertEqual(accepted.returncode,0,accepted.stdout+'\n'+accepted.stderr)
                    print(accepted.stdout.strip())
            # fx-deskbasics: the desktop's inline rename in both languages (compiled catalogs).
            locale=folder / 'locale'
            subprocess.run(['python3','-B',str(ROOT / 'scripts/l10n.py'),'compile','--out',str(locale)],check=True,env=env,capture_output=True)
            for language,lc in (('en','en_US'),('it','it_IT.UTF-8')):
                with self.subTest(rename_ux=language):
                    lenv={k:v for k,v in env.items() if k not in ('LC_ALL','LANG','CIUKI_SETTINGS','CIUKI_PROFILE_SETTINGS')}
                    lenv.update(LC_MESSAGES=lc,CIUKI_LOCALE_DIR=str(locale))
                    ux=subprocess.run([str(binary),'--accepted','rename-ux'],capture_output=True,text=True,env=lenv,timeout=30)
                    self.assertEqual(ux.returncode,0,ux.stdout+'\n'+ux.stderr)
                    self.assertIn(f'PASS fx-deskbasics rename UX ({language})',ux.stdout)
                    print(ux.stdout.strip())
            for kind in ('handoff-copy', 'handoff-move', 'handoff-send', 'handoff-copy-single', 'handoff-copy-stale',
                         'legacy-copy', 'legacy-move', 'legacy-stale', 'paste-device', 'paste-missing', 'paste-promise',
                         'drag-source', 'drag-destination', 'drag-link', 'link-result', 'wizard-target', 'generation-new', 'generation-copy', 'generation-finish', 'generation-undo',
                         'shortcut-drop-ok', 'shortcut-drop-device', 'shortcut-drop-type', 'shortcut-drop-generation',
                         'browse-nav-ok', 'browse-nav-device', 'browse-nav-type', 'browse-nav-generation'):
                with self.subTest(captured=kind):
                    result=subprocess.run([str(binary),'--captured',kind],capture_output=True,text=True,env=env,timeout=30)
                    self.assertEqual(result.returncode,0,result.stdout+'\n'+result.stderr)
                    print(result.stdout.strip())
            for mode in ('--deferred-commands','--deferred-drag'):
                with self.subTest(mode=mode):
                    deferred=subprocess.run([str(binary),mode],capture_output=True,text=True,env=env,timeout=30)
                    self.assertEqual(deferred.returncode,0,deferred.stdout+'\n'+deferred.stderr)
                    print(deferred.stdout.strip())
            # fx-deskicons: the classic icon functions through desk_input; frames for review in build/codex/deskicons.
            icon_frames=folder / 'deskicons';icon_frames.mkdir()
            icons=subprocess.run([str(binary),'--deskicons',str(icon_frames),str(portrait)],capture_output=True,text=True,env=env,timeout=60)
            icon_review=ROOT / 'build/codex/deskicons' / os.environ.get('DESKICONS_LABEL','after')
            icon_review.mkdir(parents=True,exist_ok=True)
            for raw in icon_frames.glob('*.xrgb'):
                (icon_review / (raw.stem+'.png')).write_bytes(png(raw.read_bytes(),1024,768))
            self.assertEqual(icons.returncode,0,icons.stdout+'\n'+icons.stderr)
            self.assertIn('PASS fx-deskicons:',icons.stdout)
            print(icons.stdout.strip())
            # fx-renameedit: the desktop's inline rename on real data in six themes; each step's damage-only repaint
            # equals a full one. Frames for review in build/codex/renameedit/desktop, digests pinned after review.
            rename_frames=folder / 'renameedit';rename_frames.mkdir()
            renamed=subprocess.run([str(binary),'--renameedit',str(rename_frames),str(portrait)],capture_output=True,text=True,env=env,timeout=300)
            self.assertEqual(renamed.returncode,0,renamed.stdout+'\n'+renamed.stderr[-4000:])
            self.assertIn('PASS fx-renameedit:',renamed.stdout)
            print(renamed.stdout.strip())
            rename_review=ROOT / 'build/codex/renameedit/desktop'
            rename_review.mkdir(parents=True,exist_ok=True)
            rename_pins={}
            for raw in sorted(rename_frames.glob('*.xrgb')):
                (rename_review / (raw.stem+'.png')).write_bytes(png(raw.read_bytes(),1024,768))
                rename_pins[raw.stem]=hashlib.sha256(raw.read_bytes()).hexdigest()
            self.assertEqual(len(rename_pins),138)   # round 2: +2 selected-label frames per look
            pinned=json.loads((ROOT/'tests/host/desktop/renameedit-goldens.json').read_text())['desktop']
            if rename_pins!=pinned:
                print('RENAMEEDIT_DESKTOP_FRAMES',json.dumps(rename_pins,indent=1,sort_keys=True))
            self.assertEqual(rename_pins,pinned)
            result=subprocess.run([str(binary),str(frames),str(portrait)],capture_output=True,text=True,env=env,timeout=30)
            self.assertEqual(result.returncode,0,result.stdout+'\n'+result.stderr)
            print(result.stdout.strip())
            big=folder / 'bigdesktop'; big.mkdir()
            result=subprocess.run([str(binary),'--bigdesktop',str(big)],capture_output=True,text=True,env=env,timeout=600)
            self.assertEqual(result.returncode,0,result.stdout+'\n'+result.stderr[-4000:])   # fx-bigfolders
            self.assertIn('PASS fx-bigfolders desktop:',result.stdout); print(result.stdout.strip())
            result=subprocess.run([str(binary),'--storage-stall'],capture_output=True,text=True,env=env,timeout=60)
            self.assertEqual(result.returncode,0,result.stdout+'\n'+result.stderr)
            self.assertEqual(result.stdout.count('bound_us=20000'),9,result.stdout)
            print(result.stdout.strip())
            transfer_pins={}
            transfer_review=ROOT / 'build/codex/f2-85-frames'
            transfer_review.mkdir(parents=True,exist_ok=True)
            for raw in frames.glob('*.xrgb'):
                capture(raw.stem, raw.read_bytes(), 1024, 768)
                (review / (raw.stem+'.png')).write_bytes(png(raw.read_bytes(),1024,768))
                if raw.stem.startswith('desktop-'):
                    (transfer_review / (raw.stem+'.png')).write_bytes(png(raw.read_bytes(),1024,768))
                    transfer_pins[raw.name]=hashlib.sha256(raw.read_bytes()).hexdigest()
            (ROOT / 'build/codex/f2-85-frame-hashes.json').write_text(json.dumps(transfer_pins,indent=2,sort_keys=True)+'\n')
            self.assertEqual(len(list(frames.glob('*.xrgb'))),25)
            self.assertEqual(transfer_pins,json.loads((ROOT/'tests/host/desktop/desktop-transfers-goldens.json').read_text()))
