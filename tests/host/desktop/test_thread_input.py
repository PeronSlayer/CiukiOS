"""Production desktop input attachment state and protocol."""
import os
from pathlib import Path
import subprocess
import unittest
import re
import tempfile

ROOT = Path(__file__).resolve().parents[3]

class ThreadInputTests(unittest.TestCase):
    def test_desktop_server_attachment_wire(self):
        from .test_window_model import build_fixture
        source=(ROOT/'tests/host/desktop/window_model_test.c').read_text()
        rows=source.split('static void (*const rows[])(unsigned)=',1)[1].split('};',1)[0]
        index=re.findall(r'\brow_\w+',rows).index('row_w32gaps_thread_input')
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='thread-input-desk-',dir=parent) as temp:
            binary=build_fixture(Path(temp))
            p=subprocess.run([str(binary),'0'],capture_output=True,text=True,
                             env={**os.environ,'WM_ROW':str(index),'WM_ROWS_ONLY':'1'},timeout=120)
            self.assertEqual(p.returncode,0,p.stdout+p.stderr)
            self.assertEqual(p.stdout.count('PASS fx-w32gaps desktop server:'),5)
            print(p.stdout,end='')

    def test_cross_process_attachment(self):
        out = ROOT / 'build/host/desktop-thread-input'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'thread_input'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'src/kernel/include'),
                        str(ROOT/'tests/host/desktop/thread_input_test.c'),
                        str(ROOT/'apps/desktop/protocol.c'), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True, env=os.environ)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        print(result.stdout, end='')
