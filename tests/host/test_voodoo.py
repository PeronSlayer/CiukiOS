"""fx-voodoo12: kernel owner of the 3dfx Voodoo Graphics (121a:0001) and
Voodoo2 (121a:0002) add-in boards (src/kernel/drivers/video/voodoo).

Round 2: the clock table is regenerated from Glide's own routines and
compared (test_glide_clocks); the binding driver.c runs on the host over the
chip model (test_binding, voodoo_binding_test.c) and its callers are checked
(test_binding_hooks); the scenarios cover Glide's DAC/clock path with the
loop-filter fields, the silicon-process and clock-delay measurement, monitor
detection, the texture clear and the windowed fallback of a refused relay.

voodoo_test.c runs the real voodoo_hw.c, voodoo_verify.c and voodoo_owner.c
on the chip model of voodoo_model.h: board bring-up and detection by the
Glide init library's own method over a matrix of boards (one or two TMUs,
2-12 MiB, three DACs), the PCI initEnable sequence, the session video mode
and clocks, the pass-through relay as a second display owner (grant,
release, mode change, crash), packets and records through the verifier
(acceptance, every refusal touching nothing, the command FIFO ring wrap,
the window copy), a hung engine (bounded, monitor returned) and the wire
dispatch. The kernel files are also compiled with the kernel's flags and
checked for FPU instructions; the vendored upstream bytes are checked
against their SHA256SUMS. ASan and UBSan. No guest, no image, no hardware.
"""
from pathlib import Path
import hashlib
import importlib.util
import os
import json
import re
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VOODOO = ROOT / 'src/kernel/drivers/video/voodoo'
SOURCES = ('voodoo_hw', 'voodoo_verify', 'voodoo_owner')
SCENARIOS = ('init', 'relay', 'triangle_cvg', 'triangle_sst1', 'fault', 'pick', 'wire', 'query', 'modes', 'lifecycle', 'lfb_access')


def run(argv, **kw):
    return subprocess.run([str(a) for a in argv], check=True, **kw)


# ---- round 2 point 2: Glide's own PLL parameters ----------------------------
# The kernel cannot use floating point, so it programs the clocks from a
# table of the integers Glide's float routines compute. The oracle below
# compiles those routines verbatim from the hash-checked vendored files
# (cvg/init/dac.c sst1InitComputeClkParamsATT and ...TI; the Voodoo Graphics
# sst1/init/initvg/dac.c sst1InitComputeClkParams has the same body as the
# ATT one, checked) for every frequency the init library asks for, once with
# x87 arithmetic (as the 1998 x86 builds) and once with SSE single precision;
# both must agree, and the result must equal voodoo_clocks.inc.
GLIDE = ROOT / 'third_party/glide3x'
CLOCKS_INC = ROOT / 'tests/host/voodoo_clocks.inc'  # test fixture (fx-tdfxfin Part 13)


def glide_sums():
    sums = {}
    for line in (GLIDE / 'SHA256SUMS').read_text().splitlines():
        digest, path = line.split('  ', 1)
        sums[path] = digest
    return sums


def glide_text(path):
    data = (GLIDE / path).read_bytes()
    assert hashlib.sha256(data).hexdigest() == glide_sums()[path], path
    return data.decode('latin-1')


def function_text(text, head):
    """The upstream function starting with `head` up to its closing brace
    at column 0, and its first line number."""
    start = text.index(head)
    end = text.index('\n}\n', start) + 3
    return text[start:end], text.count('\n', 0, start) + 1


def video_literals():
    """(chip, line, clk16 literal, clk24 literal) of every mode the owner
    uses (voodoo_modes.inc rows: the last number is the header line)."""
    inc = (VOODOO / 'voodoo_modes.inc').read_text()
    rows = []
    for chip, header in (('cvg', 'glide3x/cvg/init/sst1init.h'), ('sst1', 'glide3x/sst1/init/sst1init.h')):
        lines = glide_text(header).splitlines()
        body = inc.split(f'{chip}_modes[] = {{', 1)[1].split('};', 1)[0]
        for line in map(int, re.findall(r', (\d+)\}, /\*', body)):
            found = {}
            for text in lines[line - 1:line + 25]:
                m = re.match(r'\s*([0-9.]+F)\s*,?\s*/\*\s*(clkFreq16bpp|clkFreq24bpp)', text)
                if m:
                    found.setdefault(m.group(2), m.group(1))
                if len(found) == 2:
                    break
            rows.append((chip, line, found['clkFreq16bpp'], found['clkFreq24bpp']))
    return rows


def literal_khz(literal):
    from decimal import Decimal
    khz = Decimal(literal.rstrip('F')) * 1000
    assert khz == khz.to_integral_value(), literal
    return int(khz)


def clock_requests():
    """{algorithm: {khz: C float expression}}: the graphics clocks of
    sst1InitCalcGrxClk (cvg dac.c:473-499: 83 or 50 + fbiInit7[7:2];
    sst1 initvg dac.c:451-482: 40 + 4 * tmuConfig[5:3] + fbiConfig[1:0]),
    the 16 MHz reset clock (sst1InitRegisters) and the 30 MHz shutdown clock
    (sst1InitShutdown), as `(float) n`; the video clocks of each mode's
    clkFreq16bpp/clkFreq24bpp literals. ATT serves both chips (ICS boards
    use it too, dac.c:558-581); TI only Voodoo2 (Voodoo Graphics has no TI
    branch)."""
    att, ti = {}, {}
    for n in [16, 30] + list(range(40, 114)):
        att[n * 1000] = f'(float) {n}'
    for n in [16, 30] + list(range(50, 114)):
        ti[n * 1000] = f'(float) {n}'
    for chip, _line, c16, c24 in video_literals():
        for lit in (c16, c24):
            att[literal_khz(lit)] = lit
            if chip == 'cvg':
                ti[literal_khz(lit)] = lit
    return {'att': att, 'ti': ti}


def clock_oracle(folder):
    """Runs Glide's routines; returns {algorithm: [(khz, m, n, p, l, ib)]}."""
    cvg = glide_text('glide3x/cvg/init/dac.c')
    sst1 = glide_text('glide3x/sst1/init/initvg/dac.c')
    att, att_line = function_text(cvg, 'FxBool sst1InitComputeClkParamsATT(float freq, sst1ClkTimingStruct')
    ti, ti_line = function_text(cvg, 'FxBool sst1InitComputeClkParamsTI(float freq, sst1ClkTimingStruct')
    v1, _ = function_text(sst1, 'FxBool sst1InitComputeClkParams(float freq, sst1ClkTimingStruct')
    assert v1.split('\n', 2)[2] == att.split('\n', 2)[2], 'Voodoo Graphics clock search differs from cvg ATT'
    requests = clock_requests()
    calls = []
    for algo, table in requests.items():
        name = 'sst1InitComputeClkParamsATT' if algo == 'att' else 'sst1InitComputeClkParamsTI'
        for khz, expr in sorted(table.items()):
            calls.append(f'    one("{algo}", {khz}u, {name}, {expr});')
    source = '\n'.join([
        '/* Generated by tests/host/test_voodoo.py: Glide3x routines compiled verbatim. */',
        '#include <stdio.h>',
        'typedef unsigned int FxU32; typedef int FxBool;',
        '#define FXTRUE 1', '#define FXFALSE 0',
        'typedef struct { float freq; FxU32 clkTiming_M, clkTiming_P, clkTiming_N, clkTiming_L, clkTiming_IB; }'
        ' sst1ClkTimingStruct;',
        f'#line {att_line} "glide3x/cvg/init/dac.c"', att,
        f'#line {ti_line} "glide3x/cvg/init/dac.c"', ti,
        '#line 1 "oracle"',
        'static void one(const char *a, unsigned khz, FxBool (*f)(float, sst1ClkTimingStruct *), float freq) {',
        '    sst1ClkTimingStruct t = {0};',
        '    if (f(freq, &t) == FXTRUE)',
        '        printf("%s %u %u %u %u %u %u\\n", a, khz, t.clkTiming_M, t.clkTiming_N, t.clkTiming_P,',
        '               t.clkTiming_L, t.clkTiming_IB);',
        '    else printf("%s %u refused\\n", a, khz);',
        '}',
        'int main(void) {', *calls, '    return 0;', '}', ''])
    src = Path(folder) / 'clock_oracle.c'
    src.write_text(source)
    outputs = []
    for tag, flags in (('x87', ['-m32', '-mfpmath=387', '-mno-sse', '-O0']),
                       ('sse', ['-m32', '-msse2', '-mfpmath=sse', '-O2'])):
        binary = Path(folder) / ('clock_oracle_' + tag)
        run(['clang', '-std=gnu99', '-w', *flags, src, '-o', binary])
        outputs.append(subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout)
    # x87 is the arithmetic of every shipped x86 Glide build (FLT_EVAL_METHOD 2;
    # with 53- or 64-bit precision control the products below are exact). The
    # TI search meets exact ties, two (M, N, P) with the same frequency, where
    # its strict `<` keeps the first one found; SSE's per-operation rounding
    # breaks some of those ties the other way. Each disagreement must be such
    # a tie (identical (M+2)/((N+2)*2^P), so the same clock), never anything else.
    from fractions import Fraction
    x87, sse = ([line.split() for line in o.splitlines()] for o in outputs)
    assert len(x87) == len(sse)
    result = {'att': [], 'ti': []}
    for a, b in zip(x87, sse):
        assert a[2] != 'refused' and b[2] != 'refused', a
        if a != b:
            assert a[:2] == b[:2] and a[0] == 'ti', (a, b)
            ratio = [Fraction(int(r[2]) + 2, (int(r[3]) + 2) << int(r[4])) for r in (a, b)]
            assert ratio[0] == ratio[1], ('not a tie', a, b)
        result[a[0]].append(tuple(int(x) for x in a[1:]))
    return result


def clocks_inc_text(table):
    cvg_dac = glide_sums()['glide3x/cvg/init/dac.c']
    sst1_dac = glide_sums()['glide3x/sst1/init/initvg/dac.c']
    out = ['/* SPDX-License-Identifier: GPL-2.0-only',
           ' * PLL parameters of the 3dfx Glide3x init library for every clock the',
           ' * owner programs (fx-voodoo12 round 2): the integers that Glide\'s',
           ' * floating-point searches compute, as facts with their citation (f7-28',
           ' * rule). A host test fixture (fx-tdfxfin Part 13): the kernel runs the',
           ' * original searches at run time; the host tests compare its results with',
           ' * this table (tests/host/voodoo_clocks.h). Generated and re-checked by',
           ' * tests/host/test_voodoo.py (--write-clocks), which compiles the routines',
           ' * verbatim from the vendored, hash-checked files with x87 arithmetic, as',
           ' * every shipped x86 Glide build (an SSE single-precision run differs only',
           ' * where the TI search meets an exact tie, the same clock):',
           f' *   glide3x/cvg/init/dac.c        SHA-256 {cvg_dac}',
           ' *     sst1InitComputeClkParamsATT (AT&T 20C409 and ICS5342 boards; the',
           ' *     Voodoo Graphics sst1/init/initvg/dac.c sst1InitComputeClkParams has',
           f' *     the same body, SHA-256 {sst1_dac}),',
           ' *     sst1InitComputeClkParamsTI (TI TVP3409 Voodoo2 boards).',
           ' * Requests: graphics clocks 16 (sst1InitRegisters), 30 (sst1InitShutdown),',
           ' * 40-71 (Voodoo Graphics straps), 50-113 (Voodoo2 50 + fbiInit7[7:2], 83);',
           ' * video clocks: every voodoo_modes.inc row\'s clkFreq16bpp/clkFreq24bpp.',
           ' * Columns: kHz, M, N, P, L, IB (L/IB: the AT&T/TI loop-filter fields',
           ' * written to AD2/BD2; TI\'s search sets them to 0). */']
    for algo in ('att', 'ti'):
        out.append(f'static const struct voodoo_clk voodoo_clk_{algo}[] = {{')
        for khz, m, n, p, l, ib in table[algo]:
            out.append(f'    {{{khz}u, {m}, {n}, {p}, {l}, {ib}}},')
        out.append('};')
    return '\n'.join(out) + '\n'


class VoodooOwner(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='voodoo-', dir=folder)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / 'test'
        run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-I', ROOT,
             '-I', ROOT / 'src/kernel/include', ROOT / 'tests/host/voodoo_test.c',
             *[VOODOO / (s + '.c') for s in SOURCES], '-lm', '-o', cls.binary])

    def test_scenarios(self):
        for name in SCENARIOS:
            with self.subTest(name=name):
                done = subprocess.run([str(self.binary), name], capture_output=True, text=True, timeout=600)
                self.assertEqual(done.returncode, 0, done.stderr[-3000:])
                self.assertIn(f'voodoo {name}: PASS', done.stderr)

    def test_original_gamma_client_native(self):
        """Real init adapters and copied transport on both chips/Glide APIs.

        The fixture calls no pointer-sized x86 upstream rendering adapter;
        native sanitizers exercise the client and original kernel bodies.
        """
        self._original_client_native('gamma')

    def test_original_video_client_native(self):
        """Complete original timing/settings callers, including CFG-only INI."""
        self._original_client_native('video')

    def _original_client_native(self, kind):
        recipe = runpy.run_path(str(ROOT / 'sdk/voodoo/glide/recipe.py'))
        # Audit the raw definitions before executable linking/GC can hide
        # an accidental duplicate from the kernel's included original .c.
        namespace_object = Path(self.temp.name) / 'kernel-original-namespace.o'
        if not namespace_object.exists():
            run(['clang', '-std=gnu17', '-D_DEFAULT_SOURCE', '-O1', '-g',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 '-I', ROOT, '-I', ROOT / 'src/kernel/include', '-c', VOODOO / 'voodoo_hw.c',
                 '-o', namespace_object])
        def strong_definitions(obj):
            lines = subprocess.check_output(['nm', '-g', '--defined-only', obj], text=True).splitlines()
            return {line.split()[-1] for line in lines if len(line.split()) >= 3 and line.split()[-2] in 'TDBRS'}
        kernel_definitions = strong_definitions(namespace_object)
        self.assertTrue(kernel_definitions)
        for chip in ('sst1', 'cvg', 'g2-sst1', 'g2-cvg'):
            with self.subTest(chip=chip):
                base = ['clang', '-std=gnu17', '-D_DEFAULT_SOURCE', '-O1', '-g',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-fno-omit-frame-pointer', '-ffunction-sections', '-fdata-sections']
                objects = []
                for name in ('glue.c', 'ini.c', 'init_sst1.c' if 'sst1' in chip else 'init_cvg.c'):
                    source = ROOT / 'sdk/voodoo/glide' / name
                    obj = Path(self.temp.name) / (chip + '-' + name + '.o')
                    run([*base, *recipe['flags'](ROOT, chip, source), '-Wno-pointer-to-int-cast',
                         '-Wno-int-to-pointer-cast', '-c', source, '-o', obj])
                    objects.append(obj)
                context = ROOT / ('tests/host/voodoo_' + kind + '_context.c')
                obj = Path(self.temp.name) / (chip + '-context.o')
                run([*base, *recipe['flags'](ROOT, chip, context), '-c', context, '-o', obj])
                objects.append(obj)
                client_definitions = set().union(*(strong_definitions(obj) for obj in objects))
                self.assertFalse(kernel_definitions & client_definitions,
                                 'original-source kernel/client libraries must not duplicate external definitions')
                binary = Path(self.temp.name) / (kind + '-' + chip)
                run([*base, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
                     *recipe['defines'](chip), '-I', ROOT, '-I', ROOT / 'src/kernel/include', '-I', VOODOO,
                     ROOT / ('tests/host/voodoo_' + kind + '_test.c'),
                     *[VOODOO / (s + '.c') for s in SOURCES], *objects, '-Wl,--gc-sections', '-lm', '-o', binary])
                run([binary])
                names = [line.split()[-1] for line in subprocess.check_output(
                    ['nm', '-g', '--defined-only', binary], text=True).splitlines() if line.split()]
                private = [n for n in names if n.startswith(('cg_ini_', 'voodoo_ini_'))]
                self.assertEqual(len(private), len(set(private)))
                print(chip + ': nm kernel/client INI namespaces have no duplicate external definition PASS', flush=True)
                print(chip + ': nm raw kernel/client library strong definitions are disjoint PASS', flush=True)

    def test_kernel_objects(self):
        spec = importlib.util.spec_from_file_location('kernel_flags', ROOT / 'scripts/build_kernel.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        out = Path(self.temp.name)
        objects = []
        for source in SOURCES + ('driver',):
            obj = out / ('kernel_' + source + '.o')
            run(['clang', *module.CFLAGS, '-I', ROOT / 'src/kernel/include', '-c', VOODOO / (source + '.c'), '-o', obj])
            if source != 'voodoo_hw':
                objects.append(obj)
        # The hardware closure includes private soft-float/newlib objects,
        # localized before it joins the add-in module. No X server import.
        library = module.module_port_object('drivers/video/voodoo/build.py', out / 'init', run)
        objects.append(library)
        external = subprocess.check_output(['nm', '-g', '--defined-only', library], text=True)
        self.assertTrue(all(line.split()[-1].startswith('voodoo_') for line in external.splitlines()))
        undefined = subprocess.check_output(['nm', '-u', library], text=True)
        self.assertNotRegex(undefined, r'\b(?:__\w*(?:sf|df)\w*|pow|scalbn|sqrt)\b')
        run(['ld.lld', '-m', 'elf_i386', '-r', *objects, '-o', out / 'voodoo.o'])
        listing = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(out / 'voodoo.o')],
                                 capture_output=True, text=True, check=True).stdout
        mnemonics = set(re.findall(r'^\s+[0-9a-f]+:\s+([a-z][a-z0-9.]*)', listing, re.M))
        self.assertIn('retl', mnemonics)
        fpu = {m for m in mnemonics if m.startswith('f') or m.endswith(('ps', 'pd')) or m in ('emms', 'movd', 'movq')}
        self.assertEqual(fpu, set(), 'kernel code must not use the FPU')
        modules = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['MODULES']
        spec = next(m for m in modules if m['name'] == 'VOODOO.CKM')
        self.assertEqual(spec['class'], 'addin')
        self.assertEqual(set(spec['sources']), {f'drivers/video/voodoo/{s}.c'
                         for s in ('driver', 'module', 'voodoo_verify', 'voodoo_owner')})
        self.assertEqual(spec['private_recipes'], ['drivers/video/voodoo/build.py'])
        self.assertNotIn('drivers/video/voodoo/build.py', module.MODULE_RECIPES)

    def test_original_initialization(self):
        run([sys.executable, '-B', GLIDE / 'ciuki/generate_init.py', '--check'])
        run([sys.executable, '-B', ROOT / 'third_party/newlib-xddx-math/ciuki/generate.py', '--check'])
        binary = Path(self.temp.name) / 'original-init'
        run(['clang', '-std=gnu17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-I', ROOT, '-I', ROOT / 'src/kernel/include',
             ROOT / 'tests/host/voodoo_init_test.c', '-lm', '-o', binary])
        run([binary, GLIDE / 'glide3x/cvg/init/voodoo2.ini'])
        names = subprocess.check_output(['nm', '-g', '--defined-only', binary], text=True)
        self.assertNotRegex(names, r'\b(?:vinit_|sst1Init)')
        print('original init: nm original functions have internal linkage PASS', flush=True)

    def test_original_paired_initialization(self):
        run([sys.executable, '-B', GLIDE / 'ciuki/generate_init.py', '--check'])
        binary = Path(self.temp.name) / 'original-sli-init'
        run(['clang', '-std=gnu17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-parameter', '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-I', ROOT, '-I', ROOT / 'src/kernel/include',
             ROOT / 'tests/host/voodoo_sli_init_test.c', '-lm', '-o', binary])
        run([binary])
        names = subprocess.check_output(['nm', '-g', '--defined-only', binary], text=True)
        self.assertNotRegex(names, r'\b(?:vinit_|sst1Init)')

    def test_private_initialization_math(self):
        run([sys.executable, '-B', ROOT / 'third_party/newlib-xddx-math/ciuki/generate.py', '--check'])
        recipe = runpy.run_path(str(VOODOO / 'build.py'))
        objects = []
        for i, source in enumerate(recipe['sources']()[1:]):
            obj = Path(self.temp.name) / f'math-{i}.o'
            run(['clang', '-std=gnu17', '-O1', '-g', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all', *(['-Dpow=voodoo_private_pow'] if source.name == 'pow.c' else []), '-Wno-everything',
                 *recipe['includes'](False), '-c', source, '-o', obj])
            objects.append(obj)
        # Rename library definitions/references, leaving ASan's ELF/COMDAT
        # metadata untouched. Production localization is audited separately
        # in test_kernel_objects on the real non-instrumented i686 bundle.
        names = set()
        for obj in objects:
            listing = subprocess.check_output(['nm', '-g', '--defined-only', obj], text=True)
            names.update(line.split()[-1] for line in listing.splitlines()
                         if 'asan' not in line.split()[-1] and line.split()[-1] != 'voodoo_private_pow')
        mapping = Path(self.temp.name) / 'private-math-names.txt'
        mapping.write_text(''.join(f'{name} voodoo_math_{name}\n' for name in sorted(names)))
        for obj in objects:
            run(['llvm-objcopy', '--redefine-syms='+str(mapping), obj])
        binary = Path(self.temp.name) / 'private-init'
        run(['clang', '-std=gnu17', '-D_DEFAULT_SOURCE', '-DVOODOO_PRIVATE_LIBM', '-O1', '-g',
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all', '-I', ROOT, '-I', ROOT / 'src/kernel/include',
             ROOT / 'tests/host/voodoo_init_test.c', *objects, '-lm', '-o', binary])
        run([binary, GLIDE / 'glide3x/cvg/init/voodoo2.ini'])

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_binding(self):
        self.binding_model(32)

    def test_binding_native(self):
        self.binding_model(64)

    def binding_model(self, bits):
        """driver.c itself (VOODOO_BINDING_HOST: configuration and BAR0 reach
        the chip model) with the kernel services stubbed: boot identity, the
        token route, banded READ, presenter revocations, exit."""
        binary = Path(self.temp.name) / 'binding'
        run(['clang', *(['-m32'] if bits == 32 else []), '-std=c17', '-D_DEFAULT_SOURCE', '-DVOODOO_BINDING_HOST', '-O1', '-g', '-Wall', '-Wextra',
             '-Werror', '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-fno-omit-frame-pointer', '-I', ROOT, '-I', ROOT / 'src/kernel/include',
             ROOT / 'tests/host/voodoo_binding_test.c', *[VOODOO / (s + '.c') for s in ('driver',) + SOURCES],
             VOODOO.parent / 'addin.c', VOODOO / 'module.c',
             '-lm', '-o', binary])
        done = subprocess.run([str(binary), str(GLIDE / 'glide3x/cvg/init/voodoo2.ini')],
                              capture_output=True, text=True, timeout=600)
        self.assertEqual(done.returncode, 0, done.stderr[-3000:])
        self.assertIn('voodoo binding: PASS', done.stderr)
        # Round 3: a CPU without PAT WC asks for Glide's MTRR pairs before
        # mapping the board (accepted and refused).
        for mode in ('nopat', 'nopat-refused', 'pair-cvg', 'pair-sst1', 'pair-claim', 'pair-map',
                     'pair-cvg-hang', 'pair-sst1-hang', 'pair-cvg-unconnected', 'pair-sst1-unconnected',
                     'pair-cvg-unconnected-close-hang', 'pair-cvg-monitor-peer', 'pair-cvg-monitor-peer-hang'):
            done = subprocess.run([str(binary), mode], capture_output=True, text=True, timeout=600)
            self.assertEqual(done.returncode, 0, done.stderr[-3000:])
            self.assertIn(f'voodoo binding {mode}: PASS', done.stderr)

    def test_binding_hooks(self):
        """The binding's callers: boot identity, the token route ahead of the
        display worker, process teardown and the presenter's screen changes;
        PCI configuration writes limited to the upstream sequences' registers."""
        kernel = ROOT / 'src/kernel'
        # fx-integfix6 (display-driver-model.md DM12): generic code reaches the
        # board only through the descriptor voodoo_addin (ciuki/display_addin.h)
        # that drivers/video/addin.c lists; every hook is the binding's own.
        driver = (VOODOO / 'driver.c').read_text()
        descriptor = driver[driver.index('const struct display_addin voodoo_addin = {'):]
        descriptor = descriptor[:descriptor.index('};')]
        for field in ('.token = CIUKI_DRM_VOODOO_TOKEN', '.bind = voodoo_bind', '.query = voodoo_query',
                      '.stop = voodoo_stop', '.call = voodoo_render3d_call',
                      '.process_exit = voodoo_process_exit', '.display_event = voodoo_display_event',
                      '.power_down = voodoo_power_down', '.user_fault = voodoo_user_fault',
                      '.user_step = voodoo_user_step', '.user_access = voodoo_user_access'):
            self.assertIn(field, descriptor)
        table = (kernel / 'drivers/video/addin.c').read_text()
        self.assertIn('{.stub_id="voodoo", .token=CIUKI_DRM_VOODOO_TOKEN, .binding=KMOD_BINDING_NONE},', table)
        self.assertNotIn('extern const struct display_addin voodoo_addin', table)
        route = table[table.index('bool display_addin_route('):]
        self.assertLess(route.index('a->token!=e->token'), route.index('*result=d->call(t,a);'))
        self.assertLess(route.index('a->error=EINVAL'), route.index('*result=d->call(t,a);'))
        init = (kernel / 'core/init.c').read_text()
        self.assertIn('if (display_addin_boot && !safe) display_addin_boot();', init)
        transport = (kernel / 'core/render3d_transport.c').read_text()
        call = transport.index('if (display_addin_route && display_addin_route(t,a,&routed)) return routed;')
        self.assertLess(call, transport.index('if (!render3d_wire_valid(a)', call))
        process = (kernel / 'proc/process.c').read_text()
        body = process[process.index('static void close_resources'):]
        self.assertLess(body.index('display_present_process_exit(p);'), body.index('display_addin_process_exit(p);'))
        self.assertLess(body.index('display_addin_process_exit(p);'), body.index('if (p->fds)'))
        present = (kernel / 'core/display_present.c').read_text()
        for call in ('display_addin_display_event(a->pid,"grant")', 'display_addin_display_event(0,"revoke")',
                     'display_addin_display_event(0,"attention")'):
            self.assertIn(call, present)
        self.assertIn('display_addin_display_event(0,"dos")', (kernel / 'core/display.c').read_text())
        for generic in ('core/init.c', 'core/render3d_transport.c', 'proc/process.c', 'core/display_present.c',
                        'core/display.c', 'core/power_quiesce.c'):
            self.assertNotIn('voodoo_', (kernel / generic).read_text(), generic)
        abi = (kernel / 'include/ciuki/abi.h').read_text()
        self.assertIn('#define CIUKI_DRM_VOODOO_TOKEN 0x3DF00012u', abi)
        allowed = set(re.findall(r'offset == (VD_PCI_\w+)', driver))
        written = set(re.findall(r'cfg\(b, (VD_PCI_\w+)', (VOODOO / 'voodoo_hw.c').read_text()))
        # Original compilation views now issue some config accesses through
        # the checked platform adapter instead of transcribed cfg() calls.
        for chip in ('sst1', 'cvg'):
            original = (GLIDE / f'ciuki/gen/init_{chip}_upstream.h').read_text()
            written.update(('VD_PCI_' + name).replace('BUS_SNOOP_', 'BUS_SNOOP') for name in
                           re.findall(r'vinit_config_write\(u, SST1_PCI_(\w+)', original))
        self.assertEqual(allowed, written)
        self.assertEqual(allowed, {'VD_PCI_INIT_ENABLE', 'VD_PCI_BUS_SNOOP0', 'VD_PCI_BUS_SNOOP1', 'VD_PCI_SIPROCESS',
                                   'VD_PCI_VCLK_ENABLE', 'VD_PCI_VCLK_DISABLE'})
        # Round 5 (point 1, correcting round 4's point 8): the board is shut
        # down at the end of every program's use (close and process exit run
        # shut_down = sst1InitShutdown); the terminal power sequences (forced
        # off, orderly shutdown after the DOS display owner and the display
        # stop) call the binding's power hook for a session whose process is
        # still there; standby calls nothing (the 3dfx Windows 9x driver has
        # no APM suspend/resume handling).
        quiesce = (kernel / 'core/power_quiesce.c').read_text()
        self.assertIn('#pragma weak display_addin_power_down', quiesce)
        terminal = quiesce[quiesce.index('int power_devices_quiesce_terminal(void)'):]
        self.assertLess(terminal.index('power_shutdown_display();'), terminal.index('display_addin_power_down();'))
        self.assertLess(terminal.index('display_addin_power_down();'), terminal.index('stage("network")'))
        forced = quiesce[quiesce.index('int power_devices_quiesce(void)'):]
        self.assertLess(forced.index('display_addin_power_down();'), forced.index('net_power_quiesce()'))
        suspend = quiesce[quiesce.index('int power_devices_suspend(void)'):]
        suspend = suspend[:suspend.index('\n}\n')]
        self.assertNotIn('display_addin', suspend)
        owner = (VOODOO / 'voodoo_owner.c').read_text()
        close = owner[owner.index('int voodoo_owner_close('):owner.index('int voodoo_owner_power_down(')]
        self.assertIn('(void)shut_down(o);', close)
        self.assertLess(close.index('give_monitor_back(o);'), close.index('(void)shut_down(o);'))
        shut = owner[owner.index('static int shut_down('):owner.index('int voodoo_owner_detect(')]
        self.assertIn('voodoo_board_shutdown(&o->board)', shut)
        self.assertNotIn('voodoo_session_end', owner + (VOODOO / 'voodoo_hw.c').read_text())

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_glide_clocks(self):
        """Round 2 point 2: the kernel's PLL table is what Glide computes."""
        table = clock_oracle(self.temp.name)
        self.assertEqual(CLOCKS_INC.read_text(), clocks_inc_text(table))
        # Every clock the owner may request is in the table it searches.
        att = {row[0] for row in table['att']}
        ti = {row[0] for row in table['ti']}
        for chip, _line, c16, c24 in video_literals():
            for lit in (c16, c24):
                self.assertIn(literal_khz(lit), att)
                if chip == 'cvg':
                    self.assertIn(literal_khz(lit), ti)

    def test_vendored_bytes(self):
        sums = {}
        for line in (ROOT / 'third_party/glide3x/SHA256SUMS').read_text().splitlines():
            digest, path = line.split('  ', 1)
            sums[path] = digest
        new = [p for p in sums if p.startswith(('glide3x/sst1/', 'glide3x/cvg/'))]
        self.assertGreaterEqual(len(new), 140)
        for path in new:
            data = (ROOT / 'third_party/glide3x' / path).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), sums[path], path)
        for path in ('glide3x/cvg/init/util.c', 'glide3x/cvg/init/sst1init.c', 'glide3x/cvg/init/video.c',
                     'glide3x/cvg/init/info.c', 'glide3x/cvg/init/dac.c', 'glide3x/cvg/glide3/src/gsst.c',
                     'glide3x/cvg/incsrc/cvgdefs.h', 'glide3x/cvg/incsrc/fxhal.h', 'glide3x/sst1/incsrc/sst.h',
                     'glide3x/sst1/init/initvg/util.c', 'glide3x/sst1/init/initvg/video.c', 'glide3x/sst1/init/sst1init.h'):
            self.assertIn(path, sums)
        self.assertNotIn('glide3x/sst1/init/vg96drvr.c', sums)
        # Round 3: the Voodoo GL provider's core is Mesa 6.2.1 (lead decision,
        # directive Round 3); the 7.7.1 plan of rounds 1-2 is retired.
        mesa = ROOT / 'third_party/mesa-6.2.1'
        self.assertFalse((ROOT / 'third_party/mesa-7.7.1').exists())
        up = json.loads((mesa / 'UPSTREAM.json').read_text())
        self.assertEqual(up['archive_sha256'], 'ba7b9cdbde5856c265d7b74bcbda49a24462b7917c49c520c127b1282e9b8fbb')
        listed = dict(line.split('  ', 1)[::-1] for line in (mesa / 'SHA256SUMS').read_text().splitlines())
        self.assertEqual(listed, up['files'])
        self.assertEqual(len([p for p in listed if p.startswith('src/mesa/drivers/glide/')]), 17)
        for path, digest in listed.items():
            self.assertEqual(hashlib.sha256((mesa / path).read_bytes()).hexdigest(), digest, path)
        # The upstream facts the owner's relay follows: grSstControl
        # ACTIVATE gives the monitor to the board, DEACTIVATE to the VGA.
        gsst = (ROOT / 'third_party/glide3x/glide3x/cvg/glide3/src/gsst.c').read_text(errors='replace')
        self.assertIn('case GR_CONTROL_DEACTIVATE:\n        passFlag = FXTRUE;', gsst)
        self.assertIn('if (isValidP) sst1InitVgaPassCtrl(gc->base_ptr, passFlag);', gsst)
        sst1init = (ROOT / 'third_party/glide3x/glide3x/cvg/init/sst1init.c').read_text(errors='replace')
        self.assertIn('sst1BoardInfo[BoardNumber].vgaPassthruDisable = SST_EN_VGA_PASSTHRU;', sst1init)
        fxglidew = (mesa / 'src/mesa/drivers/glide/fxglidew.c').read_text()
        self.assertIn('case GR_CONTROL_ACTIVATE:\n      grEnable(GR_PASSTHRU);', fxglidew)


if __name__ == '__main__':
    import sys
    if sys.argv[1:] == ['--write-clocks']:
        with tempfile.TemporaryDirectory(prefix='voodoo-clk-', dir=ROOT / 'build/host') as folder:
            CLOCKS_INC.write_text(clocks_inc_text(clock_oracle(folder)))
        sys.exit(0)
    unittest.main()
