"""i386 helper semantics and img25-calibrated scheduler sensitivity, no guest."""
from pathlib import Path
import re
import math
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/savage-cost'


class SavageCostTests(unittest.TestCase):
    def test_reference_division(self):
        OUT.mkdir(parents=True, exist_ok=True)
        flags = ['-std=c17', '-O2', '-g', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=undefined',
                 '-ffunction-sections', '-fdata-sections', '-I', str(ROOT/'src/kernel/include')]
        # Optimized LLVM IR makes implicit target helpers explicit without
        # changing the scalar's geometry, texture or fixed-point operations.
        objects = []
        native = []
        for name, source in (
            ('scene', 'tests/host/savage3d_reference_cost.c'),
            ('scalar', 'src/kernel/drivers/video/render3d_scalar.c')):
            ir = OUT / (name+'.ll')
            subprocess.run(['clang', *flags, '-S', '-emit-llvm', str(ROOT/source), '-o', str(ir)], check=True)
            original = ir.read_text()
            def lower(m):
                # Instruction selection lowers constant powers of two to
                # shifts/masks on i386 too. Counting them as 64-step helper
                # calls would exaggerate the original cost and the speedup.
                if re.fullmatch(r'-?\d+', m[3]):
                    divisor = abs(int(m[3]))
                    if divisor and not divisor & (divisor-1):
                        return m[0]
                return ('call i64 @cost_'+{'sdiv':'sdiv','udiv':'udiv','srem':'smod','urem':'umod'}[m[1]]+
                        '(i64 '+m[2]+', i64 '+m[3]+')')
            transformed, changes = re.subn(
                r'\b(sdiv|udiv|srem|urem)(?: exact)? i64 ([^,\n]+), ([^,\n]+)(?=,|\n)',
                lower, original)
            self.assertGreater(changes, 0)
            for op in ('sdiv', 'udiv', 'smod', 'umod'):
                transformed += f'\ndeclare i64 @cost_{op}(i64, i64)\n'
            for kind, text, group in (('native', original, native), ('helper', transformed, objects)):
                path = OUT / f'{name}-{kind}.ll'; path.write_text(text)
                obj = path.with_suffix('.o')
                subprocess.run(['clang', '-O2', '-ffunction-sections', '-fdata-sections',
                                '-c', str(path), '-o', str(obj)], check=True)
                group.append(str(obj))
        outputs = []
        for name, group in (('native', native), ('helper', objects)):
            exe = OUT/name
            subprocess.run(['clang', *flags, *group, str(ROOT/'tests/host/divdi3_cost.c'),
                            '-Wl,--gc-sections', '-o', str(exe)], check=True)
            outputs.append(subprocess.check_output([str(exe)], text=True))
        self.assertEqual(outputs[0].splitlines()[-1], outputs[1].splitlines()[-1])
        # fx-t30: the 256-triangle scene's hypotenuse corners moved half a
        # pixel out (no sampled centre on an edge); the reference changed.
        # fx-t31: the gate textures became seamless triangle-wave ramps
        # (T23 img31c 800x600 phase 2 refused inside a REPEAT seam cell).
        self.assertEqual(outputs[0].splitlines()[-1], 'REFERENCE hash=4b099ac1')
        resumed = [dict((k, int(v)) for k,v in re.findall(r'(\w+)=(\d+)', line))
                   for line in outputs[1].splitlines() if line.startswith('RESUME')]
        self.assertEqual(len(resumed), 36)
        for r in resumed:
            self.assertGreater(r['slices'], 1)
            self.assertEqual(r['frames'], r['slices']-1)
            self.assertLess(r['max_slice_us'], 500000)
            if r['phase'] == 0:
                self.assertGreater(r['elapsed_us'], 500000)
        records = [dict((k, int(v)) for k,v in re.findall(r'(\w+)=(\d+)', line))
                   for line in outputs[1].splitlines() if line.startswith('DIVCOST')]
        self.assertEqual(len(records), 36+3*23)
        for r in records:
            if r['phase'] != 1:  # early Z rejection makes no coordinate divisions
                self.assertGreater(r['calls'], 0)
                self.assertLess(r['new_steps']+r['word_divides'], r['old_steps']/8)
        # Hardware-calibrated scheduling, NOT a measured full-reference cost:
        # the log is censored at the deadline. Explore 1x/2x/4x of its recorded
        # non-yield interval as explicit completion-cost assumptions. Leave
        # 20% of CPU work unaccelerated; charge helper dispatch/bit handling
        # and each word DIV as four old steps. These are explicit sensitivity
        # assumptions, not measured PIII instruction latencies.
        # This cannot establish throughput of unobserved GPU/read/precision.
        timings = {640:(500746,235300,201),1024:(501483,254495,200),800:(500010,279779,178)}
        # Conservative mixed img25 contention envelope: all preparations,
        # minimum, the later slow BEGIN and the observed CLEAR. Four times
        # those non-reference costs, plus CLEAR's reserve, fits 20 seconds.
        # GPU full-size throughput is unobserved and is NOT inferred here.
        noncpu_envelope = 4*(112278+197291+145071+79411+3244347+83406)+1000000
        self.assertEqual(noncpu_envelope, 16447216)
        self.assertLess(noncpu_envelope, 20000000)
        print(f'T23 MODEL noncpu_4x_envelope_us={noncpu_envelope} budget_us=20000000 '
              'cpu_reference_extends_wall_time=1')
        for width, (scalar, yielded, yields) in timings.items():
            r = next(r for r in records if r['width']==width and r['format']==0 and r['phase']==0)
            ratio = (4*r['calls']+r['new_steps']+4*r['word_divides'])/(4*r['calls']+r['old_steps'])
            self.assertLess(ratio, .125)
            for completion in (1, 2, 4):
                cpu = (scalar-yielded)*completion*(.2+.8*ratio)
                wall = cpu+(int(cpu/1000)+1)*yielded/yields
                # Each complete 1 ms CPU slice yields. A progressing CPU
                # reference no longer consumes the hardware phase/attempt
                # watchdog, including the 4x case that failed round 1.
                slices = math.ceil(cpu/1000)
                longest = 1000+yielded/yields
                self.assertLess(longest, 500000)
                if completion == 4:
                    self.assertGreater(wall, 500000)
                    self.assertGreater(slices, 1)
                print(f'T23 MODEL width={width} completion_factor={completion} '
                      f'old_non_yield_lower_bound_us={scalar-yielded} '
                      f'division_work_ratio={ratio:.6f} projected_scalar_us={wall:.0f} '
                      f'phase_budget_us=500000 slices={slices} max_slice_with_yield_us={longest:.0f} '
                      f'resumable_completes=1 noncpu_budget_us=20000000')
        # fx-t34 (T23 img34): the precision oracle on the T23's own words.
        # Calibration from the img34 cost records of the three refused
        # precision phases (compare_us - yield_us over 16 steps per compare
        # slice) and of the two interrupted ones: 6.0 us per oracle step.
        for compare_us, yield_us, slices in ((23114840, 3108389, 208196), (78415140, 58113330, 210847),
                                             (24967030, 3954397, 218926), (31414915, 18190438, 138538),
                                             (20493466, 15403320, 53007)):
            self.assertAlmostEqual((compare_us-yield_us)/(16*slices), 6.0, delta=0.15)
        precision = {}
        for line in outputs[1].splitlines():
            if line.startswith('PRECISION '):
                record = dict(re.findall(r'(\w+)=(\w+)', line))
                precision[record['model']] = record
        t23 = precision['t23_level2']
        # fx-t34 round 2 (lead decision: the position allowance is retired).
        # With MAX D LEVEL 15 the level-2 chip is refused at once, at 0:0
        # with the word img31c recorded at 1024x768 (ff040d00, BOOT.LOG
        # 475); with the allowance img34 needed 3.37M steps to reach 227:0.
        self.assertEqual(int(t23['refused_x']), 0)
        self.assertEqual(int(t23['actual'], 16), 0xff040d00)
        steps = int(t23['steps'])
        self.assertLess(steps, 20000)
        self.assertLessEqual(int(t23['max_pixel_steps']), 1 << 24)
        self.assertEqual(t23['capped'], '0')
        # The old sample_bounds divided 64-bit box offsets by the texture
        # side: 32.5 __divdi3 calls per oracle step (80.7M for img34's
        # 2.49M-step refusal); now about one per step.
        self.assertLess(int(t23['divides']), 2*steps)
        # dMax 0: the chip reads level 0, every pixel passes the centre check.
        exact = precision['exact']
        self.assertEqual(exact['refused_x'], '9999')
        self.assertLessEqual(int(exact['steps']), 2*1024)
        print(f"T23 MODEL precision_row0 t23_level2_steps={steps} t23_us_per_step=6.0 "
              f"old_projection_s={steps*6.0e-6:.1f} divides_per_step={int(t23['divides'])/steps:.4f} "
              f"exact_steps={exact['steps']}")
        print(outputs[1], end='')


if __name__ == '__main__':
    unittest.main()
