#!/usr/bin/env python3
"""fx-q3cpu: Mesa 7.11.2's x86 assembly in the PE opengl32 build.

- matypes.h: sdk/mesa/build.py matypes() (no target program run) equals the
  output of upstream's gen_matypes compiled with the same flags and run, on
  the one target where running is possible here (i386 ELF, -m32);
- COFF spelling: every x86 .S assembled for the PE target (upstream's
  __MINGW32__ conventions, the checked read_rgba_span_x86.S copy) has the
  instruction stream of the pristine file assembled as upstream does on
  Linux (i386 ELF), given the same matypes.h;
- the real Mesa savage -> DRI -> WGL path with the assembly (i686 ELF, as
  q3mesa_bench.py's x86asm variant) passes mesa_wgl_test.c, with the runtime
  dispatch selecting SSE (this host), and again with MESA_NO_ASM (x87 C
  paths) and MESA_NO_SSE (x87/MMX assembly paths).
Sequential; no QEMU, no image."""
from pathlib import Path
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import unittest
ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/mesa-x86asm'
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


mesa = module('mesa_build_x86asm', 'sdk/mesa/build.py')
I686 = ('-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387', '-fno-builtin', '-fno-jump-tables')


def instructions(obj):
    """Instruction stream of OBJ without symbol annotations. A PC-relative
    relocated branch is shown as its target symbol (ELF REL keeps -4 in the
    field, COFF REL32 keeps 0: the same branch once linked)."""
    text = subprocess.check_output(['llvm-objdump', '-d', '-r', '--no-show-raw-insn', str(obj)], text=True)
    is_coff = 'coff-i386' in text
    defined = {name: hex(int(value, 16)) for value, kind, name in
               re.findall(r'^([0-9a-f]+) ([TtDd]) (\S+)$', subprocess.check_output(['llvm-nm', str(obj)], text=True), re.M)}
    out = []
    for line in text.splitlines():
        reloc = re.match(r'^\s*[0-9a-f]+:\s+(R_386_PC32|R_386_PLT32|IMAGE_REL_I386_REL32)\s+(\S+)', line)
        if reloc:
            if not out:
                raise AssertionError('relocation without instruction: ' + line)
            # A target defined in this object is a resolved address (ELF
            # resolves its .hidden globals itself); others stay names.
            name = defined.get(reloc[2])
            if name is None:
                name = reloc[2][1:] if is_coff and reloc[2].startswith('_') else reloc[2]
            out[-1] = re.sub(r'(0x[0-9a-f]+|\S+)$', name, out[-1])
            continue
        if re.match(r'^\s*[0-9a-f]+:\s+(R_386_|IMAGE_REL_)', line):
            continue
        insn = re.match(r'^\s*[0-9a-f]+:\s+(.*)$', line)
        if insn:
            out.append(re.sub(r'\s+', ' ', re.sub(r'<[^>]*>', '', insn[1])).strip())
    return out


class MesaX86AsmTests(unittest.TestCase):
    def test_matypes_equals_gen_matypes(self):
        out = OUT / 'matypes-elf'; out.mkdir(parents=True, exist_ok=True)
        cc, flags, env = mesa.compile_flags(extra_flags=I686, x86_asm=True)
        generated = mesa.matypes(out, cc, flags + ['-std=gnu99'], env) / 'matypes.h'
        program = out / 'gen_matypes'
        subprocess.run([cc, *[f for f in flags if f not in ('-fPIC',)], '-std=gnu99',
                        str(mesa.MESA / 'src/mesa/x86/gen_matypes.c'), '-o', str(program)], check=True, env=env)
        expected = subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout
        self.assertEqual(generated.read_text(), expected)
        # The PE layout is the MSVC one; it is generated the same way.
        pe_out = OUT / 'matypes-pe'; pe_out.mkdir(parents=True, exist_ok=True)
        cc, pe_flags, env = mesa.compile_flags(pe=True, x86_asm=True)
        pe_text = (mesa.matypes(pe_out, cc, pe_flags + ['-std=gnu99'], env) / 'matypes.h').read_text()
        names = lambda t: re.findall(r'(?m)^#define (\w+)', t)
        self.assertEqual(names(pe_text), names(expected))
        self.assertIn('#define V4F_DATA          \t0\n', pe_text)
        print('matypes.h: generated text equals the i386 gen_matypes run; PE header has the same', len(names(expected)), 'names')

    def test_coff_instructions_equal_upstream_elf(self):
        out = OUT / 'coff-vs-elf'; out.mkdir(parents=True, exist_ok=True)
        cc, flags, env = mesa.compile_flags(extra_flags=I686, x86_asm=True)
        header = mesa.matypes(out, cc, flags + ['-std=gnu99'], env)
        # The PE configuration on both sides: PTHREADS (fx-glfast: the PE
        # flags enable Mesa's thread support, so glapi_x86.S's threaded
        # stubs) and non-PIC (x86_cliptest.S's ELF-PIC GOT variant, lines
        # 98-117).
        self.assertIn('-DPTHREADS', flags)
        self.assertIn('-DPTHREADS', mesa.compile_flags(pe=True, x86_asm=True)[1])
        flags = [f for f in flags if f != '-DHAVE_PTHREAD']
        elf = mesa.asm_flags(False, flags, I686, header) + ['-fno-pic']
        # The same defines on both sides; only the object format and
        # upstream's __MINGW32__ COFF spelling differ.
        coff = mesa.asm_flags(True, flags, (), header)
        sources = mesa.x86_sources()
        self.assertEqual(len(sources), 18)
        for src in sources:
            a, b = out / (src.name + '.elf.o'), out / (src.name + '.coff.o')
            subprocess.run([cc, *elf, '-c', str(src), '-o', str(a)], check=True, env=env)
            subprocess.run([cc, *coff, '-c', str(mesa.adapt_asm(out, src)), '-o', str(b)], check=True, env=env)
            ia, ib = instructions(a), instructions(b)
            if src.name == 'glapi_x86.S':
                # The threaded stubs call _x86_get_dispatch by its bare name
                # (glapi_x86.S 70, 83) and define it through GLNAME (134):
                # one symbol on ELF, where the call resolves to the local
                # definition; on COFF the call is to the C function
                # x86_get_dispatch (sdk/mesa/pe_runtime.c, upstream's body).
                nm = subprocess.check_output(['llvm-nm', str(a)], text=True)
                local = hex(int(re.search(r'^([0-9a-f]+) [tT] _x86_get_dispatch$', nm, re.M)[1], 16))
                calls = [i for i in ia if i.startswith('call') and i.endswith(' ' + local)]
                self.assertGreater(len(calls), 300)
                ia = [i[:-len(local)] + 'x86_get_dispatch' if i.startswith('call') and i.endswith(' ' + local) else i for i in ia]
                self.assertEqual(len([i for i in ib if i.endswith(' x86_get_dispatch')]), len(calls))
            self.assertTrue(ia, src.name)
            self.assertEqual(ia, ib, src.name)
            symbols = subprocess.check_output(['llvm-nm', '--defined-only', str(b)], text=True)
            for name in re.findall(r' [TD] (\S+)$', subprocess.check_output(['llvm-nm', '--defined-only', str(a)], text=True), re.M):
                self.assertIn(' _' + name + '\n', symbols, (src.name, name))
        print('x86 assembly: COFF objects carry the upstream ELF instruction streams of', len(sources), 'files')

    def test_wgl_replay_with_assembly(self):
        out = OUT / 'wgl'; out.mkdir(parents=True, exist_ok=True)
        lib = mesa.build(out / 'mesa', extra_flags=I686, x86_asm=True)
        gdi32 = module('gdi32_recipe_x86asm', 'scripts/win32/gdi32.py')
        tiny = module('tinygl_build_x86asm', 'sdk/libgl/build.py')
        small = tiny.build_tinygl(out / 'tinygl', flags=tiny.host_flags(False) + list(I686))
        flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=undefined',
                 '-fno-sanitize-recover=undefined', *I686,
                 '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
                 '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
                 '-I' + str(ROOT / 'third_party/linux-savage-drm'), '-I' + str(ROOT / 'third_party/libdrm-headers')]
        units = [ROOT / 'tests/host/mesa_wgl_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
                 ROOT / 'src/kernel/drivers/video/s3savage/mesa_drm.c']
        # fx-u13integ2 / fx-u13glerror: the shared WGL replay now exercises
        # the real composed presenter, just as test_mesa_wgl.py does.
        units += [ROOT / 'src/kernel/vm' / n for n in ('vga_presenter.c', 'virtual_vga.c')]
        units += sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        binary = out / 'mesa_wgl_test'
        presenter = out / 'presenter.o'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=undefined', *I686,
                        '-ffunction-sections', '-fdata-sections', '-fvisibility=hidden',
                        '-DMESA_PRESENT_FIXTURE',
                        '-Dmain=presenter_baseline_main', '-I' + str(ROOT / 'src/kernel/include'),
                        '-c', str(ROOT / 'tests/host/display_present_test.c'), '-o', str(presenter)], check=True)
        subprocess.run(['clang', *flags, *map(str, units), str(lib), str(small), str(presenter),
                        '-Wl,--gc-sections', '-lm', '-pthread',
                        '-Wl,-z,notext', '-o', str(binary)], check=True)
        for extra in ({}, {'MESA_NO_ASM': '1'}, {'MESA_NO_SSE': '1'}):
            result = subprocess.run([str(binary)], capture_output=True, text=True, cwd=out, env=dict(os.environ, **extra))
            self.assertEqual(result.returncode, 0, (extra, result.stdout[-3000:], result.stderr[-3000:]))
        print('WGL/savage replay with Mesa x86 assembly: PASS (SSE, MESA_NO_ASM, MESA_NO_SSE)')


if __name__ == '__main__':
    if not shutil.which('llvm-objdump'):
        raise SystemExit('llvm-objdump required')
    unittest.main(verbosity=2)
