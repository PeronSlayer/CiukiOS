"""fx-hlmode: production LoadString and language fallback on compiled PE resources."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent


class ResourceStringTests(unittest.TestCase):
    def test_compiled_pe_string_languages(self):
        out = ROOT / 'build/host/win32/resource-strings'
        out.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(out))
        subprocess.run(['llvm-rc', '/fo', str(out/'strings.res'), str(HERE/'resource_strings.rc')],
                       check=True, env=env)
        subprocess.run(['lld-link', '/dll', '/noentry', '/machine:x86', '/subsystem:windows,4.0',
                        '/out:'+str(out/'strings.dll'), str(out/'strings.res')], check=True, env=env)
        flags = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-DW32_HOST_MODEL', '-ffunction-sections', '-fdata-sections',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]
        runtime = out/'runtime.o'
        subprocess.run([*flags, '-Du32_lock=unused_resource_runtime_lock',
                        '-Du32_unlock=unused_resource_runtime_unlock', '-c',
                        str(ROOT/'sdk/win32/user32/runtime.c'), '-o', str(runtime)], check=True, env=env)
        sources = ['sdk/win32/user32/dialog.c', 'sdk/win32/kernel32/modules.c',
                   'sdk/win32/ntdll/ldr_exports.c', 'sdk/win32/ldr/pe.c',
                   'sdk/win32/ldr/pe_mechanism.c', 'sdk/win32/services/bytes.c']
        binary = out/'resource-strings'
        subprocess.run([*flags, '-Wl,--gc-sections', *[str(ROOT/p) for p in sources],
                        str(HERE/'resource_strings_test.c'), str(runtime), '-o', str(binary)],
                       check=True, env=env)
        done = subprocess.run([str(binary), str(out/'strings.dll')], capture_output=True,
                              text=True, env=env, timeout=30)
        print(done.stdout, end='')
        self.assertEqual(done.returncode, 0, done.stdout+done.stderr)
        self.assertIn('PASS fx-hlmode resources:', done.stdout)


if __name__ == '__main__':
    unittest.main()
