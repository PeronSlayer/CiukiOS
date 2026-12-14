"""Raw PS/2 IRQ recovery replayed through desktop and USER/DirectInput.

No guest, commercial payload, image build or i386 H1 execution.
"""
import os
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch

from tests.host import test_lease_input as producer
from tests.host.desktop import test_v3 as desktop
from tests.host.win32.input import test_input as user_input

ROOT = Path(__file__).resolve().parents[2]


class WormsCrashTests(unittest.TestCase):
    def test_keyboard_error_preserves_game_capture(self):
        out = ROOT / 'build/host/wormscrash'
        out.mkdir(parents=True, exist_ok=True)
        producer.OUT.mkdir(parents=True, exist_ok=True)
        producer.harness()
        source = out / 'i8042.c'
        source.write_text((producer.OUT/'fwqueue_i8042_test.c').read_text() +
                          '\nvoid lease_test_log(const char *line) { (void)line; }\n')
        binary = out / 'i8042'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'src/kernel/include'), '-I'+str(ROOT/'tests/host'),
                        str(source),
                        str(ROOT/'tests/host/entropy/unavailable_stub.c'), '-o', str(binary)], check=True)
        wire = out / 'keyboard-events.txt'
        # A stale wire file from an earlier run must not feed the consumers.
        wire.unlink(missing_ok=True)
        with patch.dict(os.environ, CIUKI_WORMSCRASH_WIRE=str(wire)):
            for mode in ('gamekeys', 'dukekeys'):
                result = subprocess.run([binary, mode], capture_output=True, text=True)
                (out/(mode+'.log')).write_text(result.stdout+result.stderr)
                self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
                print(result.stdout, end='')
            self.assertTrue(wire.is_file() and wire.stat().st_size > 0)
            # Run serially. Both existing production fixtures see the same
            # records, including any erroneous global reset from the driver.
            desktop.DesktopV3Tests('test_protocol_lifecycle_input_shell_and_frames').test_protocol_lifecycle_input_shell_and_frames()
            self.assertIn('PASS fx-wormscrash desktop:', (ROOT/'build/codex/f5-09-v3.log').read_text())
            user_input.InputTests('test_production_input_sessions').test_production_input_sessions()
            self.assertIn('PASS fx-wormscrash USER/DirectInput:', (ROOT/'build/host/win32/input/trace.log').read_text())
