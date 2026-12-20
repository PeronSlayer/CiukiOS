"""fx-hlfps: USER32's per-frame cost of a GoldSrc frame (trial boot 190),
before and after, on production USER, GDI and DirectDraw.

The frame (tests/host/win32/user32/hlfps_test.inc): the message pump, the
mouse recentring, the active-application test and one wglSwapBuffers on the
Mesa provider (three GL targets, the borrowed lease, the presented report).
Both builds are optimised like the shipped DLL (-O2, no sanitizers); the
base build takes every USER unit that differs from the directive's base
`6ee6fa421` (the tree of trial boot 190) from that revision, everything else
(the fixture, GDI, DirectDraw) from the tree. Since fx-hlfpsmerge that
difference also holds fx-hlperf3's USER changes (its own base was later);
CIUKI_HLFPS_BASE=<revision> compares with another one: the calls may still
not grow, the halving is asserted only against boot 190's tree.
The fixture's own transports are timed apart and left out (user_ns is USER).

The directive's target is at least half the per-frame USER cost: the time of
a frame with cold caches (the trial machine has no L3 and a 512 KiB L2; the
fixture's data is flushed before each frame) and, where the host counts
them, the instructions of a warm frame; the kernel and gate calls a frame
makes may not grow. Each tree runs twice, alternated, and the smaller value
of each measure counts. The gate asserts the deterministic measures (calls,
instructions); host time is printed beside them and asserted only where the
host counts no instructions (review r1 finding 1: under a parallel host
sweep, cache and SMT contention move the time of a frame, not its
instructions). CIUKI_HLFPS_SKIP_BASE=1 runs only the fixed tree.

HlFpsProfileTests (item 4): the lease profiler's 10-second hot list
(tests/host/lease_hot_test.c) and the .csym function tables of the DLLs
CiukiOS builds (scripts/win32/symtab.py, read by the kernel's csym.h)."""
import os
import re
import subprocess
import unittest

from tests.host.test_hlmenu5 import no_core, old_sources, user_env
from tests.host.win32.test_gdi32 import ROOT

OUT = ROOT / 'build/host/hlfps'
TARGET_BASE = '6ee6fa421'  # the tree of trial boot 190, against which the target was set
BASE = os.environ.get('CIUKI_HLFPS_BASE') or TARGET_BASE
FLAGS = ('-O2', '-fno-sanitize=all')
# ("helpers[,churn]", offer, depth): the game's three windows alone; with a
# launcher's 26 controls (fx-gamesquit: the launcher has 27 windows); and
# with 100 windows of earlier menu pages created and destroyed before the
# game's windows (the game's windows above 100 empty slots).
SCENARIOS = (('0', 'ram', 16), ('0', 'heap', 16), ('26', 'ram', 16), ('26,100', 'ram', 16), ('26,100', 'heap', 32))
FRAME = re.compile(r'COST fx-hlfps (frame|frame-cold) windows=(\d+) extra=(\d+) churn=(\d+) end=(\d+) offer=(\w+) '
                   r'bpp=(\d+): user_ns=(\d+) user_instructions=(\S+) user_llc_misses=(\S+) kernel_calls=([\d.]+) '
                   r'gate_calls=([\d.]+) lookups=(\S+) probes=(\S+) display_cache=(\S+)')
CALL = re.compile(r'COST fx-hlfps call (.+?): user_ns=(\d+) user_instructions=(\S+) user_llc_misses=\S+ '
                  r'kernel_calls=([\d.]+) gate_calls=([\d.]+)')


def changed_units():
    names = subprocess.check_output(['git', 'diff', '--name-only', BASE, '--', 'sdk/win32/user32'],
                                    cwd=ROOT, text=True).split()
    return [n for n in names if n.endswith('.c')]


_binaries = {}


def binary(kind):
    if kind not in _binaries:
        from tests.host.win32.user32.test_user32 import build_fixture
        out = OUT / kind
        substitute = old_sources(changed_units(), BASE) if kind == 'base' else None
        _binaries[kind] = build_fixture(out, extra_flags=FLAGS, substitute=substitute)
    return _binaries[kind]


def run(kind, spec, offer, bpp):
    (ROOT / 'build/host/win32/user32').mkdir(parents=True, exist_ok=True)
    path = binary(kind)
    env = user_env()
    env.update(CIUKI_HLFPS_ONLY=spec, CIUKI_HLRETURN_OFFER=offer, CIUKI_HLRETURN_BPP=str(bpp))
    log = OUT / f"{kind}-{spec.replace(',', '-')}-{offer}-{bpp}.log"
    with log.open('w') as out:
        result = subprocess.run([str(path)], env=env, stdout=out, stderr=subprocess.STDOUT,
                                text=True, timeout=600, preexec_fn=no_core)
    text = log.read_text()
    return result.returncode, text[-200000:]


def frames(text):
    return {m.group(1): m for m in FRAME.finditer(text)}


def number(text):
    return None if text == '-' else float(text)


def best(runs):
    """The smallest of each measured value over the runs of one tree (the
    host's other work only ever adds time and cache misses); the counts of
    calls are the same in every run."""
    out = {}
    for kind in ('frame', 'frame-cold'):
        ms = [r[kind] for r in runs]
        row = {'match': ms[0], 'scenario': 'windows=%s extra=%s churn=%s end=%s offer=%s bpp=%s' % ms[0].groups()[1:7]}
        for key, group in (('ns', 8), ('instr', 9), ('misses', 10), ('kernel', 11), ('gate', 12)):
            values = [number(m.group(group)) for m in ms]
            row[key] = None if None in values else min(values)
        row['lookups'], row['probes'], row['cache'] = ms[0].group(13), ms[0].group(14), ms[0].group(15)
        out[kind] = row
    return out


def ratio(new, old):
    return '-' if new is None or old is None else '%.0f %%' % (100 * new / max(1.0, old))


def value(v):
    return '-' if v is None else '%.0f' % v


class HlFpsTests(unittest.TestCase):
    def test_frame_cost(self):
        rows = []
        kinds = ('fixed',) if os.environ.get('CIUKI_HLFPS_SKIP_BASE') else ('fixed', 'base')
        for spec, offer, bpp in SCENARIOS:
            runs = {kind: [] for kind in kinds}
            calls = {}
            trace = []
            for repeat in range(2):  # alternated, so a busy host weighs on both trees
                for kind in kinds:
                    code, text = run(kind, spec, offer, bpp)
                    self.assertEqual(code, 0, text[-4000:])
                    self.assertIn('PASS fx-hlfps frame replay extra=%s' % spec.split(',')[0], text)
                    if kind == 'fixed':
                        self.assertIn('cursor gates per frame: reads=0.00 warps=2.00 total=2.00', text)
                    f = frames(text)
                    self.assertEqual(set(f), {'frame', 'frame-cold'}, text[-4000:])
                    runs[kind].append(f)
                    if not repeat:
                        calls[kind] = {m.group(1): m.groups()[1:] for m in CALL.finditer(text)}
                        if kind == 'fixed':
                            trace = [l for l in text.splitlines() if l.startswith('TRACE fx-hlfps')]
            rows.append((spec, {kind: best(runs[kind]) for kind in kinds}, calls, trace))
        lines = []
        for spec, result, calls, trace in rows:
            fixed, base = result['fixed'], result.get('base')
            for kind in ('frame', 'frame-cold'):
                f = fixed[kind]
                if base:
                    b = base[kind]
                    lines.append('%s %s: user_ns %s -> %s (%s), user instructions %s -> %s (%s), LLC misses %s -> %s, '
                                 'kernel calls %.2f -> %.2f, gate calls %.2f -> %.2f, lookups %s, probes %s, '
                                 'display_cache %s -> %s' % (
                                     kind, f['scenario'], value(b['ns']), value(f['ns']), ratio(f['ns'], b['ns']),
                                     value(b['instr']), value(f['instr']), ratio(f['instr'], b['instr']),
                                     value(b['misses']), value(f['misses']), b['kernel'], f['kernel'], b['gate'],
                                     f['gate'], f['lookups'], f['probes'], b['cache'], f['cache']))
                else:
                    lines.append('%s %s: user_ns %s user instructions %s kernel calls %.2f gate calls %.2f' % (
                        kind, f['scenario'], value(f['ns']), value(f['instr']), f['kernel'], f['gate']))
            lines += ['  ' + t for t in trace]
            for name, (ns, instr, kc, gc) in calls['fixed'].items():
                old = calls.get('base', {}).get(name)
                lines.append('  %s: user_ns %s -> %s, user instructions %s -> %s, kernel calls %s -> %s, '
                             'gate calls %s -> %s' % (name, old[0] if old else '-', ns, old[1] if old else '-', instr,
                                                      old[2] if old else '-', kc, old[3] if old else '-', gc))
        summary = '\n'.join(lines) + '\n'
        (OUT / 'summary.txt').write_text(summary)
        print(summary, end='')
        for spec, result, calls, trace in rows:
            self.assertEqual(float(calls['fixed']['GetCursorPos'][3]), 0, spec)
            self.assertEqual(float(calls['fixed']['SetCursorPos'][3]), 1, spec)
            if 'base' not in result:
                continue
            # Two reads per frame. A comparison revision may already have the page.
            removed = 2 * float(calls['base']['GetCursorPos'][3])
            for kind in ('frame', 'frame-cold'):
                f, b = result['fixed'][kind], result['base'][kind]
                # All other gate calls and the kernel calls may not grow.
                self.assertLessEqual(f['kernel'], b['kernel'], (spec, kind))
                self.assertLessEqual(f['gate'] + removed, b['gate'], (spec, kind))
            # The directive's target: at least half of USER's per-frame cost,
            # in the instructions of a warm frame, which the host's load does
            # not change. Without instruction counts, the time of a cold frame
            # (as the trial machine runs it, best of two runs) is the measure.
            if BASE != TARGET_BASE:
                continue
            f, b = result['fixed']['frame'], result['base']['frame']
            if f['instr'] is not None and b['instr'] is not None:
                self.assertLessEqual(f['instr'] * 2, b['instr'], (spec, f['instr'], b['instr']))
            else:
                f, b = result['fixed']['frame-cold'], result['base']['frame-cold']
                self.assertLessEqual(f['ns'] * 2, b['ns'], (spec, f['ns'], b['ns']))


class HlFpsProfileTests(unittest.TestCase):
    CLANG = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all']

    def test_hot_list(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'lease_hot'
        subprocess.run([*self.CLANG, '-I' + str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/lease_hot_test.c'),
                        str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120, preexec_fn=no_core)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertIn('PASS fx-hlfps 10-second hot list', result.stdout)

    def test_symbol_tables(self):
        """ntdll, KERNEL32, GDI32 and USER32 as builtins.build makes them: each
        carries a .csym table that the kernel's PE validation accepts, that
        names the functions of its link map, and that the kernel's reader
        (csym.h) reads exactly as symtab.py does, both from the section's
        bytes and through the production profile_symbols on the module
        mapped at its base."""
        from scripts.win32 import census, symtab
        from tests.host.win32.test_prologue_share import build_core
        out = OUT / 'core'
        dlls = build_core(out)
        reader = OUT / 'csym'
        # The kernel's own profile_symbols, verbatim (csym_test.c --image).
        source = (ROOT / 'src/kernel/proc/win32/diagnostics.c').read_text()
        start = source.index('/* fx-hlfps: the .csym section of a mapped module')
        copied = OUT / 'profile_symbols.inc'
        copied.write_text(source[start:source.index("/* fx-hlfps: the lease profiler's hot list", start)])
        subprocess.run([*self.CLANG, '-DCSYM_PROFILE_SYMBOLS="%s"' % copied, str(ROOT / 'tests/host/csym_test.c'),
                        '-o', str(reader)], check=True)
        core = OUT / 'kernel-core'
        from tests.host.win32.test_kernel_core import last_enumerator
        subprocess.run([*self.CLANG, '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'),
                        '-DW32_TEST_LAST_FILE=' + last_enumerator('src/kernel/include/ciuki/w32_core.h', 'w32_file_action'),
                        '-DW32_TEST_LAST_SYSTEM=' + last_enumerator('src/kernel/include/ciuki/w32_core.h', 'w32_system_action'),
                        str(ROOT / 'tests/host/win32/kernel_core_test.c'), str(ROOT / 'src/kernel/fs/path.c'),
                        str(ROOT / 'tests/host/proc/signal_legacy.c'), str(ROOT / 'tests/host/proc/desktop_legacy.c'),
                        '-o', str(core)], check=True, env=dict(os.environ, TMPDIR=str(OUT)))
        expected = {'ntdll': ('KiFastSystemCall', 'w32_ciuki_call', 'memcpy'),
                    'user32': ('u32_root', 'u32_window', 'PeekMessageA', 'GetCursorPos'),
                    'gdi32': ('SwapBuffers',), 'kernel32': ('QueryPerformanceCounter',)}
        for name, path in dlls.items():
            with self.subTest(dll=name):
                raw = path.read_bytes()
                census.PE(raw)
                valid = subprocess.run([str(core), '--pe', str(path)], capture_output=True, text=True, timeout=60,
                                       env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
                self.assertEqual((valid.returncode, valid.stdout.strip()), (0, 'valid'), valid.stderr[-2000:])
                pe, table, rows = symtab.sections(raw)
                row = rows[-1]
                self.assertEqual(row['name'], symtab.SECTION)
                self.assertEqual(row['flags'], 0x40000040)
                base = int.from_bytes(raw[pe + 52:pe + 56], 'little')
                executable = [(r['va'], max(r['vsize'], r['rawsize'])) for r in rows if r['flags'] & 0x20000000]
                functions = symtab.map_functions((out / (name + '.map')).read_text(errors='replace'), base, executable)
                table_count = int.from_bytes(raw[row['rawptr'] + 8:row['rawptr'] + 12], 'little')
                self.assertEqual(table_count, len(functions))
                names = {n for _, n in functions}
                for function in expected[name]:
                    self.assertIn(function, names)
                # The kernel's reader against symtab.lookup: every function's
                # start, an address inside it, and below the first one.
                queries = [(functions[0][0] - 1, None)] if functions[0][0] else []
                for rva, _ in functions[::max(1, len(functions) // 300)]:
                    queries += [(rva, symtab.lookup(raw, rva)), (rva + 5, symtab.lookup(raw, rva + 5))]
                lines = ''.join('%x %s %x\n' % (rva, hit[0] if hit else '-', hit[1] if hit else 0)
                                for rva, hit in queries)
                (OUT / (name + '.queries')).write_text(lines)
                blob = OUT / (name + '.csym')
                blob.write_bytes(raw[row['rawptr']:row['rawptr'] + row['vsize']])
                result = subprocess.run([str(reader), str(blob), '%x' % row['va'], str(OUT / (name + '.queries'))],
                                        capture_output=True, text=True, timeout=60)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('as symtab.py', result.stdout)
                print(name, len(functions), 'functions,', row['vsize'], 'bytes:', result.stdout.strip(), flush=True)
                # The same queries through the module mapped as the loader
                # maps it: the kernel finds the table by the section headers.
                mapped = subprocess.run([str(reader), '--image', str(path), str(OUT / (name + '.queries'))],
                                        capture_output=True, text=True, timeout=60)
                self.assertEqual(mapped.returncode, 0, mapped.stdout + mapped.stderr)
                self.assertIn('PASS fx-hlfps profile_symbols: mapped image, .csym at rva %x' % row['va'], mapped.stdout)
                print(name, mapped.stdout.strip(), flush=True)


if __name__ == '__main__':
    unittest.main()
