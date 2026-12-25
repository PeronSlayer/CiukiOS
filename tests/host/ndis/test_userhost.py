"""ND14 hostile models and actual production mapping loops; no vendor inputs."""
import os
from pathlib import Path
import signal
import importlib.util
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/userhost'

class UserHostTests(unittest.TestCase):
    def test_x87_object_audit(self):
        OUT.mkdir(parents=True, exist_ok=True)
        obj=OUT/'x87-store-i686.o'
        subprocess.run(['nasm', '-f', 'elf32', 'src/kernel/arch/x87_store.asm', '-o', str(obj)], cwd=ROOT, check=True)
        dis=subprocess.check_output(['llvm-objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
        spec=importlib.util.spec_from_file_location('ndis_kernel_audit', ROOT/'scripts/build_kernel.py')
        audit=importlib.util.module_from_spec(spec);spec.loader.exec_module(audit)
        self.assertEqual(audit.audit_disassembly(dis, audit.FPU_ALLOWED_PER_FUNCTION), [])
        self.assertTrue(audit.audit_disassembly(dis, {}))
        changed=dis.replace('fsts\t', 'addss\t', 1)
        self.assertTrue(audit.audit_disassembly(changed, audit.FPU_ALLOWED_PER_FUNCTION))

    def test_input_service(self):
        OUT.mkdir(parents=True, exist_ok=True)
        functions = []
        for file, signature in (('userhost_kernel.c', 'static int flag_input('),
                                ('native.c', 'static uint32_t nt_port(')):
            source = (ROOT/'src/kernel/ndis'/file).read_text()
            first = source.index(signature)
            brace = source.index('{', first)
            depth, end = 1, brace + 1
            while depth:
                depth += (source[end] == '{') - (source[end] == '}')
                end += 1
            functions.insert(0, source[first:end])
        (OUT/'input_service.inc').write_text('\n'.join(functions)+'\n')
        binary = OUT/'input-service'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include', '-I'+str(OUT),
                        'tests/host/ndis/input_service_test.c', 'src/kernel/ndis/userhost.c',
                        'src/kernel/ndis/nt_runtime.c', 'sdk/pe/pe.c', '-o', str(binary)],
                       cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, env=dict(os.environ), check=True, timeout=30)

    def test_input_sites(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'input'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include',
                        'tests/host/ndis/input_test.c', 'src/kernel/ndis/flags.c',
                        'src/kernel/ndis/scan.c', 'src/kernel/ndis/userhost.c',
                        'src/kernel/ndis/ntimage.c', 'src/kernel/ndis/nt_runtime.c',
                        'sdk/pe/pe.c', '-o', str(binary)],
                       cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, env=dict(os.environ), check=True, timeout=30)

    def test_resident_stack_write_probe(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source = (ROOT/'src/kernel/ndis/userhost_kernel.c').read_text()
        functions = []
        for signature in ('static bool user_resident(', 'static int flag_probe_write('):
            first = source.index(signature)
            brace = source.index('{', first)
            depth, end = 1, brace + 1
            while depth:
                depth += (source[end] == '{') - (source[end] == '}')
                end += 1
            functions.append(source[first:end])
        (OUT/'flag_probe.inc').write_text('\n'.join(functions)+'\n')
        binary = OUT/'flag-probe'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include', '-I'+str(OUT),
                        'tests/host/ndis/flag_probe_test.c', 'src/kernel/ndis/flags.c',
                        'src/kernel/ndis/userhost.c', 'src/kernel/ndis/nt_runtime.c',
                        'sdk/pe/pe.c', '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, env=dict(os.environ), check=True, timeout=30)

    def native(self, name, sources, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        sources = list(sources)
        for extra in ('src/kernel/ndis/flags.c', 'src/kernel/ndis/scan.c', 'src/kernel/ndis/isa_cm.c'):
            if extra not in sources: sources.append(extra)
        if 'src/kernel/ndis/ndis_services.c' in sources and 'src/kernel/ndis/fullmac.c' not in sources:
            sources.append('src/kernel/ndis/fullmac.c')
        if 'src/kernel/ndis/native_ndis.c' in sources and 'src/kernel/ndis/fullmac_native.c' not in sources:
            sources.append('src/kernel/ndis/fullmac_native.c')
        if 'src/kernel/ndis/fullmac_native.c' in sources:
            for extra in ('src/kernel/ndis/vxd.c', 'src/kernel/ndis/le.c', 'src/kernel/ndis/activation.c'):
                if extra not in sources: sources.append(extra)
        vm_flags = []
        if 'tests/host/ndis/native_prepare_test.c' in sources:
            sources.extend(['src/kernel/ndis/system_vm.c', 'src/kernel/ndis/vxd_backend.c',
                            'src/kernel/ndis/vxd_provider.c', 'src/kernel/vm/v86.c',
                            'src/kernel/vm/dosvm_pic.c'])
            vm_flags = ['-DCIUKI_NDIS_PREPARE_SYSTEM_VM']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fsanitize='+sanitizer,
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include', '-I'+str(OUT),
                        *vm_flags, *sources, 'sdk/pe/pe.c', 'src/kernel/ndis/nt_runtime.c', '-o', str(OUT/name)], cwd=ROOT, check=True)
        result = subprocess.run([OUT/name], cwd=ROOT, text=True, capture_output=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS ', result.stdout)
        return result.stdout

    def nt_runtime(self, sanitizer):
        self.native("nt-"+sanitizer.replace(",", "-"),
                    ["src/kernel/ndis/userhost.c", "src/kernel/ndis/ntimage.c",
                     "src/kernel/ndis/nt_services.c", "src/kernel/ndis/exports.c",
                     "tests/host/ndis/nt_runtime_test.c"], sanitizer)

    def test_power_policy_map(self):
        """Round 11: kernel SYSTEM_POWER_POLICY defaults equal apps/desktop/power_policy.c's."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'power-policy-map'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include', '-Iapps/desktop',
                        'tests/host/ndis/power_policy_map_test.c', 'src/kernel/ndis/nt_services.c',
                        'src/kernel/ndis/nt_runtime.c', 'src/kernel/ndis/userhost.c', 'src/kernel/ndis/ntimage.c',
                        'src/kernel/ndis/exports.c', 'src/kernel/ndis/flags.c', 'src/kernel/ndis/scan.c',
                        'apps/desktop/power_policy.c', 'sdk/pe/pe.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS NT SYSTEM_POWER_POLICY', result.stdout)

    def test_kernel_printf_integer_only(self):
        """Round 20: the NT printf float conversions run in the kernel object
        without the x87, SSE or a soft-float helper, so the
        driver's FPU state is never touched (the KeSaveFloatingPointState rule)."""
        import ast
        OUT.mkdir(parents=True, exist_ok=True)
        module = ast.parse((ROOT/'scripts/build_kernel.py').read_text())
        # Run the script's own KERNEL_FRAME_LIMIT and CFLAGS assignments with ROOT
        # bound (CFLAGS carries -ffile-prefix-map={ROOT}=., as in test_agpgart).
        env = {'ROOT': ROOT}
        for node in module.body:
            if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id in ('KERNEL_FRAME_LIMIT', 'CFLAGS')
                                                    for t in node.targets):
                exec(compile(ast.Module(body=[node], type_ignores=[]), '<kernel flags>', 'exec'), env)
        flags = env.get('CFLAGS')
        self.assertIsNotNone(flags)
        obj = OUT/'nt_services_kernel.o'
        subprocess.run(['clang', *flags, '-Isrc/kernel/include', '-c', 'src/kernel/ndis/nt_services.c', '-o', str(obj)],
                       cwd=ROOT, check=True, timeout=300)
        undefined = subprocess.check_output(['llvm-nm', '-u', str(obj)], text=True, timeout=60)
        # 64-bit integer division helpers are kernel code (src/kernel/lib/divdi3.c);
        # floating-point helpers (__adddf3, __floatsidf, ...) are not.
        self.assertNotRegex(undefined, r'\b__\w*(df|sf|xf|tf)\d*\b')
        asm = subprocess.check_output(['llvm-objdump', '-d', '--no-show-raw-insn', str(obj)], text=True, timeout=60)
        self.assertIn('<ndis_nt_service>:', asm)
        self.assertNotRegex(asm, r'(?m)^\s*[0-9a-f]+:\s+(f[a-z]+|[a-z]+(ss|sd|ps|pd)|movq|emms)\b')

    def test_nt_undefined(self): self.nt_runtime("undefined")
    def test_nt_sanitizers(self): self.nt_runtime("address,undefined")

    def test_veneer_machine_code(self):
        self.nt_runtime("undefined")
        result = subprocess.run([OUT/'nt-undefined', OUT/'veneers.bin'], cwd=ROOT,
                                capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        subprocess.run(['llvm-objcopy', '-I', 'binary', '-O', 'elf32-i386', '-B', 'i386',
                        str(OUT/'veneers.bin'), str(OUT/'veneers.o')], cwd=ROOT, check=True)
        asm = subprocess.check_output(['llvm-objdump', '-D', str(OUT/'veneers.o')], text=True)
        self.assertRegex(asm, r'int[l]?\s+\$(?:0x)?80')
        self.assertRegex(asm, r'ret[l]?\s+\$(?:0x)?10')  # compiler int64 helpers: 16 bytes
        self.assertRegex(asm, r'ret[l]?\s+\$(?:0x)?18')  # six-argument NT services: 24 bytes
        self.assertIn('pushl\t%edx', asm)
        self.assertIn('pushl\t%ecx', asm)
        self.assertIn('popl\t%ebx', asm)
        self.assertRegex(asm, r'ret[l]?\s*\n')  # cdecl/fastcall do not pop stdcall arguments

    def native_binding(self, sanitizer):
        out = self.native("native-"+sanitizer.replace(",", "-"),
                    ["src/kernel/ndis/channel.c", "src/kernel/ndis/packet_ring.c",
                     "src/kernel/ndis/userhost.c", "src/kernel/ndis/ntimage.c",
                     "src/kernel/ndis/nt_services.c", "src/kernel/ndis/exports.c",
                     "src/kernel/ndis/native_ndis.c", "src/kernel/ndis/miniport.c", "src/kernel/ndis/irda.c", "src/kernel/ndis/activation.c",
                     "src/kernel/ndis/ndis_services.c", "src/kernel/ndis/sysdma.c", "src/kernel/ndis/binding.c", "src/kernel/ndis/upper.c", "src/kernel/ndis/pnp_resources.c", "src/kernel/ndis/bus.c",
                     "src/kernel/ndis/netif.c",
                     "src/kernel/ndis/config_store.c", "src/kernel/lib/sha256.c",
                     "tests/host/ndis/native_test.c"], sanitizer)
        # fx-ndis round 31 (lead decision 5, protocol unload).
        self.assertIn('PASS round 31 component values', out)
        self.assertIn('PASS round 32 member driver keys persist', out)   # agent H
        self.assertIn('PASS round 31 component unload', out)
        # fx-ndis round 32 (lead decision 4, hot binding).
        self.assertIn('PASS round 32 ProtocolUnload and component removal', out)
        self.assertIn('PASS round 32 held driver images', out)
        # fx-ndis round 32 (teams, round 31 lead decision 1).
        self.assertIn('PASS round 32 team hardware', out)
        # fx-ndis round 33 (lead decision 4, agent C).
        self.assertIn('PASS round 33 per-device records', out)
        self.assertIn('PASS round 33 member drivers unload', out)
        self.assertIn('PASS round 33 member packages busy', out)
        self.assertIn('PASS round 33 failed member driver unloaded', out)
        self.assertIn('PASS round 33 unload during a devnode removal in place', out)   # agent B

    def test_native_undefined(self): self.native_binding("undefined")
    def test_native_sanitizers(self): self.native_binding("address,undefined")

    # fx-ndis round 24 (lead decision 3): SEH dispatch into the driver's frames.
    def seh(self, sanitizer):
        self.native("seh-"+sanitizer.replace(",", "-"),
                    ["src/kernel/ndis/seh.c", "tests/host/ndis/seh_test.c"], sanitizer)

    def test_seh_undefined(self): self.seh("undefined")
    def test_seh_sanitizers(self): self.seh("address,undefined")

    # fx-ndis round 25: ndis_native_prepare with export drivers in the
    # production address space (core/vmm.c's user address spaces,
    # user_memory.c, the loader and flag tables) over fake physical RAM.
    def prepare(self, sanitizer):
        self.vmm_user()
        out = self.native("prepare-"+sanitizer.replace(",", "-"),
                    ["tests/host/ndis/native_prepare_test.c",
                     "src/kernel/ndis/channel.c", "src/kernel/ndis/packet_ring.c",
                     "src/kernel/ndis/userhost.c", "src/kernel/ndis/ntimage.c",
                     "src/kernel/ndis/nt_services.c", "src/kernel/ndis/exports.c",
                     "src/kernel/ndis/native_ndis.c", "src/kernel/ndis/miniport.c", "src/kernel/ndis/irda.c", "src/kernel/ndis/activation.c",
                     "src/kernel/ndis/ndis_services.c", "src/kernel/ndis/sysdma.c", "src/kernel/ndis/binding.c", "src/kernel/ndis/upper.c", "src/kernel/ndis/pnp_resources.c", "src/kernel/ndis/bus.c",
                     "src/kernel/ndis/netif.c",
                     "src/kernel/ndis/config_store.c", "src/kernel/lib/sha256.c"], sanitizer)

        # fx-ndis round 32 (hot binding): images into and out of the running host.
        self.assertIn('PASS round 32 hot images', out)
        self.assertIn('PASS round 34 native_prepare LE/System VM join', out)

    def test_prepare_undefined(self): self.prepare("undefined")
    def test_prepare_sanitizers(self): self.prepare("address,undefined")

    def channel(self, sanitizer):
        self.native("channel-"+sanitizer.replace(",", "-"),
                    ["src/kernel/ndis/channel.c", "src/kernel/ndis/packet_ring.c",
                     "tests/host/ndis/channel_test.c"], sanitizer)

    def test_channel_undefined(self): self.channel("undefined")
    def test_channel_sanitizers(self): self.channel("address,undefined")

    def flags(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        assembly = OUT/'x87-store.o'
        subprocess.run(['nasm', '-f', 'elf64', 'src/kernel/arch/x87_store.asm', '-o', str(assembly)], cwd=ROOT, check=True)
        out = self.native("flags-"+sanitizer.replace(",", "-"),
                    ["src/kernel/ndis/flags.c", "src/kernel/ndis/scan.c",
                     "src/kernel/ndis/userhost.c", "src/kernel/ndis/ntimage.c",
                     "src/kernel/ndis/x87.c", str(assembly), "tests/host/ndis/flags_test.c"], sanitizer)
        # fx-ndis round 33 (agent G): the store census's refused forms, and the bounded decoder fuzz.
        self.assertIn('PASS round 33 mediated SLDT/STR/SGDT/SIDT/SMSW stores', out)
        self.assertIn('PASS round 33 bounded store fuzz', out)
        self.assertIn('PASS round 34 x87 stores', out)

    def test_flags_undefined(self): self.flags("undefined")
    def test_flags_sanitizers(self): self.flags("address,undefined")

    def init_discard(self, sanitizer):
        self.native('init-discard-'+sanitizer.replace(',', '-'),
                    ['src/kernel/ndis/userhost.c', 'src/kernel/ndis/ntimage.c',
                     'tests/host/ndis/init_discard_test.c'], sanitizer)

    def test_init_discard_undefined(self): self.init_discard('undefined')
    def test_init_discard_sanitizers(self): self.init_discard('address,undefined')

    def host(self, sanitizer):
        self.native('state-'+sanitizer.replace(',', '-'),
                    ['src/kernel/ndis/userhost.c', 'src/kernel/ndis/ntimage.c',
                     'tests/host/ndis/userhost_test.c'], sanitizer)

    def ring(self, sanitizer):
        self.native('ring-'+sanitizer.replace(',', '-'),
                    ['src/kernel/ndis/packet_ring.c', 'tests/host/ndis/packet_ring_test.c'], sanitizer)

    def vmm_user(self):
        OUT.mkdir(parents=True, exist_ok=True)
        # Extract production loops, following the existing bounded-memory
        # fixture pattern. Fake only the physical/CPU/registry backend.
        source = (ROOT/'src/kernel/core/vmm.c').read_text()
        # Exactly vmm_cache_alias_ok (brace-matched): fx-audioroute put vmm_dma_uncached (CR0/WBINVD/PTE
        # cache attributes) between it and vmm_init, outside this CPU-mapping fixture's backend.
        first = source.index('bool vmm_cache_alias_ok(')
        brace = source.index('{', first)
        depth, end = 1, brace + 1
        while depth:
            depth += (source[end] == '{') - (source[end] == '}')
            end += 1
        alias = source[first:end]
        address = source.split('/* ---- user address spaces ---- */', 1)[1]
        (OUT/'vmm_user.inc').write_text(alias+'\n'+address)

    def memory(self, sanitizer):
        self.vmm_user()
        self.native('memory-'+sanitizer.replace(',', '-'), ['tests/host/ndis/user_memory_test.c'], sanitizer)

    def test_host_undefined(self): self.host('undefined')
    def test_host_sanitizers(self): self.host('address,undefined')
    def test_ring_undefined(self): self.ring('undefined')
    def test_ring_sanitizers(self): self.ring('address,undefined')
    def test_memory_undefined(self): self.memory('undefined')
    def test_memory_sanitizers(self): self.memory('address,undefined')

    def registry(self, sanitizer):
        self.native('registry-'+sanitizer.replace(',', '-'),
                    ['tests/host/kernel_sync_test.c', 'tests/host/entropy/unavailable_stub.c'], sanitizer)

    def test_registry_undefined(self): self.registry('undefined')
    def test_registry_sanitizers(self): self.registry('address,undefined')

    def ledger(self, sanitizer):
        self.native('ledger-'+sanitizer.replace(',', '-'), ['tests/host/ledger_test.c'], sanitizer)

    def test_ledger_undefined(self): self.ledger('undefined')
    def test_ledger_sanitizers(self): self.ledger('address,undefined')

    def test_i386_user_process(self):
        OUT.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-m32', '-march=pentiumpro', '-std=c17', '-O1', '-g',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fno-pie', '-no-pie',
                        '-mno-sse', '-mno-sse2', '-mno-mmx', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I.', '-Isrc/kernel/include', 'src/kernel/ndis/userhost.c',
                        'src/kernel/ndis/ntimage.c', 'src/kernel/ndis/nt_runtime.c',
                        'src/kernel/ndis/flags.c', 'src/kernel/ndis/scan.c', 'sdk/pe/pe.c', 'tests/host/ndis/user_process_test.c',
                        '-o', str(OUT/'process-i386')], cwd=ROOT, check=True)
        result = subprocess.run([OUT/'process-i386'], cwd=ROOT, text=True,
                                capture_output=True, timeout=15)
        if result.returncode == -signal.SIGSYS:
            self.skipTest('sandbox blocks i386 syscalls; compiled, no ring-3 runtime evidence')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS ', result.stdout)

    def test_i386_nt_veneers_execute(self):
        """fx-ndis round 19: the production NT veneers run as i386 code (native helpers, every calling convention, traps emulated)."""
        OUT.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-m32', '-march=pentiumpro', '-std=c17', '-O1', '-g',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fno-pie', '-no-pie',
                        '-mno-sse', '-mno-sse2', '-mno-mmx', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I.', '-Isrc/kernel/include', 'src/kernel/ndis/userhost.c',
                        'src/kernel/ndis/ntimage.c', 'src/kernel/ndis/nt_runtime.c', 'src/kernel/ndis/nt_services.c',
                        'src/kernel/ndis/exports.c', 'src/kernel/ndis/flags.c', 'src/kernel/ndis/scan.c',
                        'src/kernel/ndis/isa_cm.c', 'sdk/pe/pe.c',
                        'tests/host/ndis/nt_native_test.c', 'tests/host/ndis/nt_native_harness.c', '-o', str(OUT/'nt-native-i386')], cwd=ROOT, check=True)
        result = subprocess.run([OUT/'nt-native-i386'], cwd=ROOT, text=True, capture_output=True, timeout=30)
        if result.returncode == -signal.SIGSYS:
            self.skipTest('sandbox blocks i386 syscalls; compiled, no ring-3 runtime evidence')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS i386 NT veneers', result.stdout)
        self.assertIn('PASS i386 round 22 natives', result.stdout)
        self.assertIn('PASS i386 round 23 callback loops', result.stdout)
        self.assertIn('PASS i386 round 26 IopInvalidDeviceRequest veneer', result.stdout)
        print(result.stdout.strip())

if __name__ == '__main__': unittest.main()
