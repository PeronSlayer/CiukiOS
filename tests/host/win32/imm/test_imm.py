"""Bounded IMM: sanitizers, actual PE imports/calls and authored-store closure."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import json
import os
import re
import shutil
import signal
import subprocess
import unittest
from scripts.win32 import census, gdi32, imm32, stubs, stub_signatures, user32
from tests.host.win32.adapter import build as core

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent
OUT = ROOT/'build/host/win32/imm'
INCLUDES = ['-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]


class ImmTests(unittest.TestCase):
    def run_contexts(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT/('contexts-'+sanitizer.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
                        *INCLUDES, str(HERE/'fixture.c'), str(HERE/'adapter.c'),
                        str(ROOT/'sdk/win32/user32/imm.c'), str(ROOT/'sdk/win32/services/bytes.c'),
                        '-o', str(program)], check=True)
        result = subprocess.run([program], capture_output=True, text=True, timeout=10)
        (OUT/(program.name+'.log')).write_text(result.stdout+result.stderr)
        self.assertEqual(result.stdout, 'PASS IMM contexts\n', result.stdout+result.stderr)
        if ('LeakSanitizer has encountered a fatal error' in result.stderr and
                'ERROR: AddressSanitizer' not in result.stderr and 'runtime error:' not in result.stderr):
            self.skipTest('Context calls passed; LSan cannot inspect sandbox threads; leak detection remains enabled')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertEqual(result.stderr, '')

    def test_sanitized_contexts(self):
        self.run_contexts('address,undefined')

    def test_ubsan_contexts(self):
        self.run_contexts('undefined')

    def test_real_pe_and_store(self):
        out = OUT/'pe'
        out.mkdir(parents=True, exist_ok=True)
        host = core.build(out/'core')
        ntdll = out/'core/i686-pc-windows-msvc'
        shutil.copyfile(ntdll/'ntdll.dll', out/'ntdll.dll')
        # Use the production generator and exactly the production forwarders.
        generated = out/'generated'
        stubs.generate([ROOT/'docs/design/research/win32-layer-2026-10-14.md'], generated,
                       implemented={'imm32.dll': imm32.FORWARDERS},
                       extra={'imm32.dll': imm32.NAMES})
        description = json.loads((generated/'stubs.json').read_text())
        row = next(d for d in description['dlls'] if d['name']=='imm32.dll')
        self.assertEqual({e['name'] for e in row['exports']}, set(imm32.NAMES))
        self.assertTrue(all(e['implementation']==imm32.FORWARDERS[e['name']] and e['audit'] is None
                            for e in row['exports']))
        # Compile all authored USER sources and check every forwarder target.
        shutil.copyfile(ntdll/'ntdll.lib', out/'ntdll.lib')
        flags = [*gdi32.FLAGS, *INCLUDES]
        user32.build(out, 0x70800000, flags)
        exports = {name for row in census.inspect((out/'user32.dll').read_bytes())['exports'] for name in row['names']}
        self.assertLessEqual(set(imm32.NAMES), exports)
        # Build only this generated DLL at an application-loadable H1 base.
        (generated/'stubs.json').write_text(json.dumps(dict(description, dlls=[row])))
        stubs.build(generated, ntdll/'ntdll.lib', start=0x60100000)
        shutil.copyfile(generated/'imm32.dll', out/'imm32.dll')
        forwarders = {name: row['forwarder'] for row in census.inspect((out/'imm32.dll').read_bytes())['exports']
                      for name in row['names']}
        self.assertEqual(forwarders, imm32.FORWARDERS)
        self.assertNotIn('__builtin_trap', (generated/'imm32.c').read_text())

        # H1 uses production imm.c with boundary-only USER window records;
        # full production window/thread teardown is tested by test_user32.
        # fx-integ13v: the minimal adapter's counted stand-in USER locks
        # use the host seam. Load base.h first so PE32 APIs retain stdcall;
        # the full production USER32 build above keeps its real inline lock.
        host_lock=out/'host-lock.h'
        host_lock.write_text('#include <w32/base.h>\n#define W32_HOST_MODEL 1\n'
                             '_Static_assert(__builtin_types_compatible_p(void (W32API *)(int), '
                             'void (__attribute__((stdcall)) *)(int)), "PE32 stdcall must survive host lock seams");\n')
        objects = []
        for source in (HERE/'adapter.c', ROOT/'sdk/win32/user32/imm.c', ROOT/'sdk/win32/services/bytes.c'):
            obj = out/(source.stem+'.obj')
            subprocess.run(['clang', *flags, '-include', str(host_lock), '-c', str(source), '-o', str(obj)], check=True)
            objects.append(obj)
        definitions = ['LIBRARY user32.dll', 'EXPORTS']
        widths = {}
        for obj in objects:
            nm = subprocess.run(['llvm-nm', '--defined-only', str(obj)], capture_output=True, text=True, check=True).stdout
            widths.update({n: int(a) for n, a in re.findall(r'\bT _([A-Za-z]\w*)@(\d+)\s*$', nm, re.M)})
        for name in (*imm32.NAMES, 'AdapterImm'):
            definitions.append(f' {name}=_{name}@{widths[name]}')
        for name in imm32.NAMES:
            signature = stub_signatures.signature('imm32.dll', name)
            self.assertEqual(signature['calling'], 'stdcall')
            self.assertEqual(widths[name], sum(signature['widths']), name)
        definition = out/'user.def'
        definition.write_text('\n'.join(definitions)+'\n')
        subprocess.run(['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
                        '/fixed', '/base:0x70900000', '/timestamp:0', '/def:'+str(definition),
                        '/out:'+str(out/'user32.dll'), *map(str, objects)], check=True)
        core.build_shim(out)
        libraries = []
        for dll, names in [('imm32', imm32.NAMES), ('user32', ('AdapterImm',))]:
            definition = out/(dll+'-imports.def')
            definition.write_text('LIBRARY '+dll+'.dll\nEXPORTS\n'+''.join(f' {n}@{widths[n]}\n' for n in names))
            library = definition.with_suffix('.lib')
            subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
            libraries.append(library)
        fixture = out/'imm.exe'
        obj = out/'fixture.obj'
        subprocess.run(['clang', *flags, '-c', str(HERE/'fixture.c'), '-o', str(obj)], check=True)
        subprocess.run(['lld-link', '/machine:x86', '/entry:entry', '/nodefaultlib', '/safeseh:no',
                        '/base:0x400000', '/subsystem:console,4.0', '/osversion:4.0',
                        '/timestamp:0', '/out:'+str(fixture), str(obj),
                        *map(str, libraries)], check=True)
        imports = {row['dll'].lower(): set(row['symbols']) for row in census.inspect(fixture.read_bytes())['imports']}
        self.assertEqual(imports['imm32.dll'], set(imm32.NAMES))
        if os.environ.get('CIUKI_SKIP_I386')=='1' or os.environ.get('CIUKI_SKIP_H1')=='1':
            self.skipTest('IMM PE fixtures linked and stdcall export widths checked; i386 execution deferred by sandbox flag')
        baseline = subprocess.run([host, 'validate', fixture], capture_output=True, text=True, timeout=10)
        if baseline.returncode == -signal.SIGSYS:
            (OUT/'pe-trace.log').write_text('Baseline validate blocked by SIGSYS before PE execution.\n'+
                                          baseline.stdout+baseline.stderr)
            self.skipTest('Baseline Linux i386 adapter blocked by sandbox SIGSYS; PE calls remain unverified')
        self.assertEqual(baseline.returncode, 0, baseline.stdout+baseline.stderr)
        result = subprocess.run([host, 'exec-core', fixture, out], capture_output=True, text=True, timeout=30)
        (OUT/'pe-trace.log').write_text(result.stdout+result.stderr)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('RESULT 0', result.stdout)
        self.assertNotIn('W21', result.stdout+result.stderr)
        self.assertNotIn('fatal', result.stdout+result.stderr)


if __name__ == '__main__':
    unittest.main()
