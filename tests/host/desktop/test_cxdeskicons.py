"""fx-cxdeskicons: production controls and shell, private registry adapter.

Run sequentially with nice -n 19; inherits sanitizer settings.
CIUKI_RECORD_CXDESKICONS=1 records frames for subsequent visual review.
"""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT))


def load(name,path):
    spec=importlib.util.spec_from_file_location(name,ROOT/path)
    result=importlib.util.module_from_spec(spec); spec.loader.exec_module(result)
    return result


class DesktopIconTests(unittest.TestCase):
    def test_registry(self):
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cxdeskicons-',dir=parent) as tmp:
            binary=Path(tmp)/'registry'
            subprocess.run(['clang','-std=c17','-Wall','-Wextra','-Werror','-O1','-g',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
                str(ROOT/'tests/host/desktop/cxdeskicons_registry_test.c'),'-o',str(binary)],check=True)
            subprocess.run([binary],check=True)

    def test_control(self):
        cp=load('cx_cp','tests/host/desktop/test_control_completion.py')
        cp.RECORD=os.environ.get('CIUKI_RECORD_CXDESKICONS')=='1'
        l10n=load('cx_l10n','scripts/l10n.py')
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cxdeskicons-l10n-',dir=parent) as tmp:
            l10n.compile_all(ROOT,Path(tmp)/'locale')
            for language,lc in (('en','en_US'),('it','it_IT.UTF-8')):
                with self.subTest(language=language), patch.dict(os.environ,{
                    'LC_ALL':'','LC_MESSAGES':lc,'CIUKI_LOCALE_DIR':str(Path(tmp)/'locale'),
                    'CXDESKICONS_LANGUAGE':language,
                    'CIUKI_FONT_REVIEW':str(ROOT/'build/codex/cxdeskicons-control'/language)}):
                    cp.ControlCompletionTests().harness('cxdeskicons','tests/host/desktop/cxdeskicons_control_test.c')

    def test_shell(self):
        from tests.host.desktop.test_deskitems import DeskItemsTests
        DeskItemsTests().run_case('cxdeskicons')


if __name__=='__main__':
    unittest.main()
