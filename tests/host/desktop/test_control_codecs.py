"""Real toolkit joined to production Win98 codec registration and driver peers."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]


def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module


class ControlCodecs(unittest.TestCase):
    def test_registered_codec_toolkit(self):
        icons=load('cp_codec_icons',ROOT/'tests/host/desktop/icon_assets.py')
        ft=load('cp_codec_ft',ROOT/'sdk/freetype/build.py')
        library=ft.host()
        review=load('cp_codec_review',ROOT/'tests/host/desktop/frame_review.py')
        out=ROOT/'build/codex/cp-final';out.mkdir(parents=True,exist_ok=True)
        frames=out/'codec-ui-frames';frames.mkdir(exist_ok=True)
        sources=['tests/host/desktop/control_codecs_test.c','apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c',
                 'apps/desktop/power_policy.c','apps/systools/devctl.c','apps/systools/profiles.c',
                 'apps/control/driver_pack_ui.c','apps/control/display.c','apps/control/fonts.c',
                 'sdk/libfont/font.c','src/kernel/lib/sha256.c','apps/libdeskui/text_ttf.c','apps/desktop/protocol.c',
                 *(f'apps/desktop/{n}.c' for n in ('settings','sounds','wallpaper','image','compositor','theme')),
                 *(f'apps/libdeskui/{n}.c' for n in ('draw','widgets','list','menu','dialog','controls',
                                                  'commdlg','textarea','icons','icon_map','iconx','fileicon')),
                 'apps/control/codec_manager.c','tests/host/win32/codecs/host.c',
                 *(f'sdk/win32/codecs/{n}.c' for n in ('adpcm','pcm','video','acm','acmenum','vcm'))]
        binary=out/'control-codecs-ui'
        subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L',
                        '-DW32_HOST_MODEL','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-include',str(ROOT/'tests/host/desktop/replay_base.h'),*icons.defines(),
                        '-I',str(ROOT/'apps/control'),'-I',str(ROOT/'tests/host/desktop'),
                        '-I',str(ROOT/'src/kernel/include'),*CONTROL_INCLUDES,
                        '-I',str(ROOT/'sdk/win32/codecs'),
                        '-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),*CONTROL_INCLUDES, *ft.includes(),
                        *[str(ROOT/p) for p in sources],str(library),'-pthread','-lm','-o',str(binary)],check=True)
        result=subprocess.run([binary,frames],capture_output=True,text=True,env=os.environ,timeout=30)
        hashes={}
        for path in sorted(frames.glob('*.xrgb')):
            review.capture(path.stem,path.read_bytes(),560,436)
            hashes[path.name]=hashlib.sha256(path.read_bytes()).hexdigest()
        (frames/'hashes.json').write_text(json.dumps(hashes,sort_keys=True,indent=2)+'\n')
        self.assertIn('PASS real Control Panel codecs',result.stdout,result.stdout+result.stderr)
        self.assertEqual(len(hashes),6)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_private_helper_pe(self):
        from scripts.win32 import cd_media,census
        out=ROOT/'build/codex/cp-final/codec-helper'
        image=cd_media.build_one(out,'apps/control/codec_broker.c','codecs',['apps/control/codec_manager.c'])
        info=census.inspect(image.read_bytes())
        self.assertEqual((info['format'],info['machine'],info['dll']),('PE32','i386',False))
        imports={row['dll'].lower():set(row['symbols']) for row in info['imports']}
        self.assertTrue({'kernel32.dll','user32.dll','msacm32.dll','msvfw32.dll','advapi32.dll'}<=imports.keys())
        self.assertTrue({'acmDriverAddA','acmDriverDetailsA'}<=imports['msacm32.dll'])
        self.assertIn('ICOpen',imports['msvfw32.dll'])
        self.assertIn('RegEnumValueA',imports['advapi32.dll'])


if __name__=='__main__':unittest.main()
