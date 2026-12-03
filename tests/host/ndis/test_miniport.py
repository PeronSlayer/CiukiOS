"""Synthetic upper edge, no owner pack input or runtime qualification."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/miniport'

class MiniportTests(unittest.TestCase):
    def run_model(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('model-' + sanitizers.replace(',', '-'))
        sources = ['userhost', 'ntimage', 'nt_runtime', 'nt_services', 'exports',
                   'miniport', 'ndis_services', 'binding', 'upper', 'channel', 'packet_ring', 'activation', 'irda', 'bus', 'pnp_resources',
                   'control_device',   # fx-ndis round 31: call 108's request sequence
                   'sysdma', 'isa_cm', 'fullmac']           # NDIS full-MAC services share the dispatcher
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fsanitize=' + sanitizers,
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include',
                        *['src/kernel/ndis/' + s + '.c' for s in sources],
                        'tests/host/ndis/miniport_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True,
                                timeout=30, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS synthetic NDIS', result.stdout)
        self.assertIn('PASS NDIS round 34 IrDA:', result.stdout)
        self.assertIn('PASS NDIS round 34 connected IrLAP:', result.stdout)
        self.assertIn('PASS NT round 26 bus-driver host', result.stdout)
        self.assertIn('PASS round 32 key objects', result.stdout)   # fx-ndis round 32 (agent G)
        self.assertIn('PASS NDIS round 32 system DMA and IM context switch', result.stdout)   # fx-ndis round 32 (agent G)
        self.assertIn('PASS NT round 32 bus devnode tree', result.stdout)   # fx-ndis round 32: recursive buses
        self.assertIn('PASS NT round 32 invalidated bus requeried alone', result.stdout)   # agent H
        self.assertIn('PASS NT round 32 bus package added to a running bus', result.stdout)   # agent H
        # fx-ndis round 33 (agent B, decision 3): removal order, driver selection, child bus replaced in place.
        self.assertIn('PASS NT round 33 removal order', result.stdout)
        self.assertIn('PASS NT round 33 driver selection', result.stdout)
        self.assertIn('PASS NT round 33 child bus driver replaced in place', result.stdout)
        self.assertIn('PASS NT round 33 network child restarted alone', result.stdout)   # agent B, lead follow-up
        self.assertIn('PASS NDIS round 33 NdisIMQueueMiniportCallback deferred to an export-driver module', result.stdout)
        # fx-ndis round 30 (ANS stage (a)): the upper edge and its containment.
        self.assertIn('PASS NDIS round 30 upper edge', result.stdout)
        self.assertIn('PASS NDIS round 30 upper-edge containment', result.stdout)
        # fx-ndis round 32 (teams, round 31 lead decision 1).
        self.assertIn('PASS NDIS round 32 teams', result.stdout)
        self.assertIn('PASS NDIS round 32 member driver keys', result.stdout)   # agent H
        self.assertIn('PASS NDIS round 32 first adapter halted alone', result.stdout)   # agent H
        self.assertIn('PASS NDIS round 32 member map registers and PDO', result.stdout)   # agent H
        self.assertIn('PASS NDIS round 32 NdisIMQueueMiniportCallback run in place', result.stdout)   # agent H
        self.assertIn('PASS NDIS round 33 mixed-driver team', result.stdout)   # round 33 (agent C)
        self.assertIn('PASS NDIS round 33 member driver service key', result.stdout)   # round 33 (agent C, lead item 1)
        # Round 30 (ANS stage (b)): a protocol package's own configuration views and wrapper.
        self.assertIn('PASS NDIS round 30 component views', result.stdout)
        self.assertIn('PASS NDIS round 31 component configuration', result.stdout)
        # fx-ndis round 31 (lead decision 4): NdisMRegisterDevice and call 108's requests.
        self.assertIn('PASS NDIS round 31 NdisMRegisterDevice', result.stdout)
        self.assertIn('PASS NDIS round 31 control-device containment', result.stdout)
        # fx-ndis round 32 (lead decision 2): pended IRPs, cancellation, overlapped control I/O.
        self.assertIn('PASS NDIS round 32 pended control IRPs', result.stdout)
        self.assertIn('PASS NDIS round 32 overlapped control I/O', result.stdout)
        self.assertIn('PASS NDIS round 32 IoCancelThreadIo and containment', result.stdout)

    def test_undefined(self): self.run_model('undefined')
    def test_sanitizers(self): self.run_model('address,undefined')

    # fx-ndis round 26 (lead decision 2): the PnP manager's resource assignment.
    def pnp_resources(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('pnp-resources-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/pnp_resources.c', 'tests/host/ndis/pnp_resources_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS round 26 PnP resource assignment', result.stdout)

    def test_pnp_resources_undefined(self): self.pnp_resources('undefined')
    def test_pnp_resources_sanitizers(self): self.pnp_resources('address,undefined')

    # fx-ndis round 32 (agent G): system DMA through the 8237A controllers.
    def sysdma(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('sysdma-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/sysdma.c', 'tests/host/ndis/sysdma_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS round 32 system DMA', result.stdout)

    def test_sysdma_undefined(self): self.sysdma('undefined')
    def test_sysdma_sanitizers(self): self.sysdma('address,undefined')

    def test_sysdma_kernel_unpin(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'sysdma-kernel-asan'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-DCIUKI_NDIS_HOST_MODEL',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', '-Isdk/win32/include',
                        'tests/host/ndis/sysdma_kernel_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                       cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS system DMA provider', result.stdout)

    # fx-ndis round 29 (lead decision 1): the protocol / intermediate-driver binding engine.
    def binding(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('binding-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/binding.c', 'tests/host/ndis/binding_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for line in ('PASS round 29 binding engine core', 'PASS round 29 pended binds',
                     'PASS round 29 binding containment',
                     # fx-ndis round 32 (decision 4, hot binding)
                     'PASS round 32 adapter arrival binds every protocol', 'PASS round 32 protocol driver leaves'):
            self.assertIn(line, result.stdout)

    def test_binding_undefined(self): self.binding('undefined')
    def test_binding_sanitizers(self): self.binding('address,undefined')

if __name__ == '__main__': unittest.main()
