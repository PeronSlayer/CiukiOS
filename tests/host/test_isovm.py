"""fx-isovm: runtime controllers, refusal oracle and offline VM generation."""
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(ROOT / 'tests/host'))
import run as runner
import setup_install as install
import test_setup_install_runner as controls
case = controls.case
QMP = controls.QMP

spec = importlib.util.spec_from_file_location('vmware_config', ROOT / 'scripts/vm/ciukios-vmware.py')
vmware = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vmware)


def options(args, key):
    return [args[n + 1] for n, value in enumerate(args[:-1]) if value == key]


class MatrixDefinitions(unittest.TestCase):
    def command(self, variant, phase):
        c = case(variant, phase)
        profile = runner.load(ROOT / ('tests/profiles/' + c['profile'] + '.json'))
        args, request = runner.qemu_args('unused-qemu', profile, c, '12345678',
                                        Path('/disk with,comma/run.qcow2'), Path('/bios'))
        self.assertIsNone(request)
        self.assertNotIn('-fw_cfg', args)
        return c, args

    def test_matrix_selection_and_limits(self):
        suite = runner.load_suite('f9-setup-matrix')
        self.assertTrue(any(c.get('_smoke') for c in suite['cases']))
        self.assertEqual({c['variant'] for c in suite['cases'] if not c.get('_smoke')},
                         set(install.MATRIX_VARIANTS))
        for variant in install.MATRIX_VARIANTS:
            c = case(variant)
            self.assertEqual(install.validate_case(c), install.KIND)
            selected = runner.select_cases(suite, [c['id']])
            self.assertEqual(sum(not c.get('_smoke') for c in selected['cases']), 1)
            with self.assertRaises(runner.res.Refusal):
                install.validate_case({**c, 'timeout': 901})
            with self.assertRaises(runner.res.Refusal):
                install.validate_case({**c, 'selector': 'f0:boot'})

    def test_ahci_only_target_frontend_survives_both_cold_boots(self):
        for phase in ('install', 'firstboot', 'persisted'):
            c, args = self.command('ahci', phase)
            drives = options(args, '-drive'); devices = options(args, '-device')
            self.assertIn('ich9-ahci,id=setup-ahci', devices)
            self.assertIn('ide-hd,drive=setup-target,bus=setup-ahci.0', devices)
            self.assertIn('ide-cd,drive=setup-iso,bus=ide.1,unit=0', devices)
            self.assertEqual(len([s for s in drives if 'run.qcow2' in s]), 1)
            self.assertFalse(any('if=ide' in s for s in drives))
            self.assertIn('file=/disk with,,comma/run.qcow2,format=qcow2,cache=writethrough,', drives[0])
            self.assertEqual(options(args, '-boot'), ['order=d' if phase == 'install' else 'order=c'])
            self.assertEqual(any(c['iso'] in s for s in drives), phase == 'install')
            self.assertFalse(any('ciukios.img' in s for s in drives))
        pages = install.steps(case('ahci', 'install'))
        for name in ('disk', 'transaction', 'published'):
            self.assertIn('disk=4', str(next(s for s in pages if s['name'] == name)['wait']))

    def test_sata_optical_has_no_hidden_ide_optical_device(self):
        _, args = self.command('sata-cd', 'install')
        devices = options(args, '-device')
        self.assertEqual([d for d in devices if d.startswith('ide-cd,')],
                         ['ide-cd,drive=setup-iso,bus=setup-ahci.1'])
        self.assertIn('ide-hd,drive=setup-target,bus=setup-ahci.0', devices)

    def test_lowmem_runtime_ram_vga_and_provider_oracle(self):
        c, args = self.command('lowmem', 'firstboot')
        self.assertEqual(options(args, '-m'), ['128'])
        self.assertEqual(options(args, '-cpu'), ['pentium2'])
        self.assertEqual(options(args, '-vga'), ['cirrus'])
        profile = runner.load(ROOT / 'tests/profiles/qemu-desktop-2002.json')
        with self.assertRaises(runner.res.Refusal):
            runner.qemu_args('unused', profile, c, '12345678', Path('/disk'), Path('/bios'))
        s = install.Session(c, '12345678', Path('.'), ROOT)
        wait = next(p for p in s.steps if p['name'] == 'lowmem-display')['wait']
        for driver in ('vesa', 'cirrus'):
            self.assertRegex('[display] mode_driver=' + driver + ' engine_driver=swdib', wait)
        self.assertIsNone(re.search(wait, '[display] mode_driver=refused engine_driver=swdib'))

    def test_refusal_requires_real_ordered_messages_and_rejects_success(self):
        s = install.Session(case('sata-cd', 'install'), '12345678', Path('.'), ROOT)
        s.steps = s.steps[-1:]; s.state = s.state[-1:]
        s.parser.feed((install.MEDIA_REFUSAL + '\n').encode())
        s.tick(1, QMP()); self.assertFalse(s.done)
        s.parser.feed(b'[setup] media missing\n')
        s.tick(2, QMP()); self.assertFalse(s.done)
        s.parser.feed((install.MEDIA_REFUSAL + '\n').encode())
        s.tick(3, QMP()); s.tick(7, QMP())
        self.assertTrue(s.done)
        for line in ('[supervisor] bootstrap: spawning /Programs/setup',
                     '[setup] media bound slot=6 system=C iso=D result=0',
                     '[console] [setup] page=welcome', 'Ciuki VMM panic fixture'):
            session = install.Session(case('sata-cd', 'install'), '12345678', Path('.'), ROOT)
            session.parser.feed((line + '\n').encode())
            with self.subTest(line=line), self.assertRaises(runner.EvidenceError):
                session.tick(1, QMP())

    def test_absolute_deadline_cannot_be_extended_by_guest_clock(self):
        c = {**case('ahci', 'install'), '_install_deadline': 1000, 'timeout': 2}
        install.validate_case(c)
        install.check_deadline(c, 999.99)
        with self.assertRaises(TimeoutError):
            install.check_deadline(c, 1000)
        for value in (True, float('inf'), float('nan'), -1):
            with self.subTest(value=value), self.assertRaises(runner.res.Refusal):
                install.validate_case({**c, '_install_deadline': value})


class MatrixOrchestration(unittest.TestCase):
    # Reuse the production multi-launch mock fixture; no emulator or systemd.
    setUp = controls.OrchestrationTests.setUp
    boot = controls.OrchestrationTests.boot
    disk = controls.OrchestrationTests.disk
    run_install = controls.OrchestrationTests.run_install

    def test_matrix_disk_cases_keep_the_existing_three_boot_oracle(self):
        for variant in ('ahci', 'lowmem'):
            self.calls.clear(); self.checked.clear()
            result, _, _ = self.run_install(variant)
            self.assertEqual(result['outcome'], 'pass')
            self.assertEqual(self.checked, ['install', 'firstboot', 'persisted'])
            self.assertEqual(result['case_budget_seconds'], 900)
            self.assertLessEqual(result['duration_seconds'], 900)
            self.assertEqual(result['virtual_hardware']['destination_disk'], 4 if variant == 'ahci' else 0)

    def test_optical_refusal_never_calls_install_oracle_or_hdd_boot(self):
        result, _, checks = self.run_install('sata-cd')
        self.assertEqual(result['outcome'], 'pass'); self.assertEqual(checks, 1)
        self.assertFalse(self.checked)
        self.assertEqual([p for p, _ in self.calls], ['install'])
        self.assertFalse(result['expected_refusal']['installation_qualified'])
        self.assertIn('refusal', result['reason'])

    def test_optical_refusal_rejects_disk_changes(self):
        self.peer_changed = True
        result, parent, _ = self.run_install('sata-cd')
        self.assertEqual(result['outcome'], 'fail')
        self.assertTrue((parent / 'boot-1/run.qcow2').exists())

    def test_budget_is_shared_across_boots_and_no_next_boot_after_expiry(self):
        clock = [100.0]; boot = self.boot; deadlines = []; timeouts = []
        def delayed(*args, **kwargs):
            selected = args[2]
            deadlines.append(selected['_install_deadline']); timeouts.append(selected['timeout'])
            result = boot(*args, **kwargs)
            clock[0] += 460
            return result
        with patch.object(install.time, 'monotonic', side_effect=lambda: clock[0]), \
             patch.object(self, 'boot', side_effect=delayed):
            result, parent, _ = self.run_install('ahci')
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual([p for p, _ in self.calls], ['install', 'firstboot'])
        self.assertEqual(deadlines, [1000, 1000]); self.assertEqual(timeouts, [900, 440])
        self.assertIn('wall-clock budget', result['reason'])
        self.assertTrue((parent / 'boot-1/run.qcow2').exists())


class MatrixBoundary(unittest.TestCase):
    setUp = controls.RunnerBoundaryTests.setUp
    run_boundary = controls.RunnerBoundaryTests.run_boundary

    def test_ahci_three_launches_use_real_collectors_and_owned_child_teardown(self):
        result = self.run_boundary('ahci')
        for boot in result['installation_boots']:
            args = boot['qemu']['arguments']
            self.assertIn('ide-hd,drive=setup-target,bus=setup-ahci.0', args)
            self.assertIsNone(boot['selector'])

    def test_wall_deadline_stops_stalled_guest_without_guest_time_extension(self):
        from test_runner import FakeHost
        host = FakeHost(self.cgroup)
        self.script.write_text(json.dumps({'normal_boot': True, 'records': ['SELECT_READY'], 'writer': True}))
        selected = {**case('ahci', 'install'), '_run_id': '12345678',
                    '_install_deadline': time.monotonic() + 0.3}
        with patch.dict(os.environ, CIUKI_FAKE_SCRIPT=str(self.script)), \
             patch.object(runner, 'git_identity', return_value={'revision': 'fixture', 'dirty': False}):
            result, directory = runner._run_boot(self.root, 'suite', selected, self.profile, self.iso,
                str(ROOT / 'tests/host/fake_qemu.py'), self.bios, host=host, qemu_img=str(self.img),
                retain_overlay=True)
        self.assertEqual(result['outcome'], 'fail')
        self.assertTrue(result['timeout']['occurred'])
        self.assertIn('shared wall-clock budget', result['reason'])
        self.assertTrue(result['cleanup']['clean'])
        self.assertFalse(host.scope_pids(self.cgroup))
        self.assertTrue((directory / 'run.qcow2').exists())


class VMConfigurations(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / 'build/runner-host-tests'; scratch.mkdir(parents=True, exist_ok=True)
        tmp = tempfile.TemporaryDirectory(dir=scratch); self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.iso = self.root / 'ISO with spaces $(literal).iso'; self.iso.write_bytes(b'local ISO')
        self.doc = (ROOT / 'docs/validation/iso-vm-configurations.md').read_text()

    def test_generated_vmx_keys_types_and_documented_controllers(self):
        directory = self.root / 'VMware with spaces'
        with patch.object(vmware.subprocess, 'run') as command:
            path = vmware.create(self.iso, directory)
        command.assert_called_once_with(['vmware-vdiskmanager', '-c', '-s', '4GB', '-a', 'ide', '-t', '0',
                                         str(directory / 'ciukios.vmdk')], check=True)
        keys = {}
        for line in path.read_text().splitlines():
            if not line or line.startswith('#'): continue
            match = re.fullmatch(r'([.\w:]+) = "([^"\r\n]*)"', line)
            self.assertIsNotNone(match, line)
            self.assertNotIn(match[1], keys); keys[match[1]] = match[2]
        for key, value in {'firmware': 'bios', 'virtualHW.version': '10', 'memsize': '512', 'numvcpus': '1',
                           'chipset.motherboardLayout': 'i440bx', 'bios.hddOrder': 'ide0:0',
                           'ide0:0.deviceType': 'ata-hardDisk', 'ide1:0.deviceType': 'cdrom-image',
                           'ide1:0.fileName': str(self.iso), 'ethernet0.virtualDev': 'e1000',
                           'sound.virtualDev': 'es1371', 'svga.vramSize': '33554432',
                           'mks.enable3d': 'TRUE', 'serial0.fileType': 'file',
                           'serial0.fileName': str(directory / 'serial.log')}.items():
            self.assertEqual(keys[key], value)
        self.assertNotIn('@ISO@', path.read_text())
        for word in ('ES1371', 'e1000', '32 MiB', '512 MiB', 'ide0:0', 'ide1:0', 'serial.log'):
            self.assertIn(word, self.doc)

    def test_vmware_refuses_missing_iso_existing_vm_and_vmx_injection_before_creation(self):
        for iso, directory in ((self.root / 'missing.iso', self.root / 'new'),
                               (self.iso, self.root), (self.iso, self.root / 'bad"name')):
            with patch.object(vmware.subprocess, 'run') as command, self.assertRaises((OSError, ValueError)):
                vmware.create(iso, directory)
            command.assert_not_called()

    def test_vmware_substitution_does_not_expand_tokens_inside_a_path(self):
        iso = self.root / '@DISK@.iso'; iso.write_bytes(b'local ISO')
        with patch.object(vmware.subprocess, 'run'):
            path = vmware.create(iso, self.root / 'vm-token')
        self.assertIn('ide1:0.fileName = "' + str(iso) + '"', path.read_text())

    def fake_vbox(self):
        log = self.root / 'argv.jsonl'; fake = self.root / 'fake VBoxManage'
        fake.write_text('''#!/usr/bin/env python3
import json, os, sys
with open(os.environ['VBOX_TEST_LOG'], 'a') as f: f.write(json.dumps(sys.argv[1:]) + '\\n')
if sys.argv[1] == 'showvminfo': sys.exit(int(os.environ.get('VBOX_EXISTS', '1')))
if sys.argv[1] == os.environ.get('VBOX_FAIL'): sys.exit(9)
''')
        fake.chmod(0o755)
        return log, fake

    def vbox(self, name='CiukiOS ISO', **env):
        log, fake = self.fake_vbox()
        result = subprocess.run(['bash', str(ROOT / 'scripts/vm/ciukios-virtualbox.sh'), str(self.iso), name,
                                 str(self.root / 'VirtualBox with spaces')], capture_output=True, text=True,
                                env={**os.environ, 'VBOXMANAGE': str(fake), 'VBOX_TEST_LOG': str(log), **env})
        return result, [json.loads(row) for row in log.read_text().splitlines()] if log.exists() else []

    def test_vbox_argv_controllers_devices_media_and_serial_match_document(self):
        result, calls = self.vbox()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual([c[0] for c in calls], ['showvminfo', 'createvm', 'modifyvm', 'storagectl',
                                                'createmedium', 'storageattach', 'storageattach'])
        modify = calls[2]
        for option, value in {'--chipset': 'piix3', '--firmware': 'bios', '--memory': '512', '--cpus': '1',
                              '--graphicscontroller': 'vmsvga', '--vram': '32', '--accelerate-3d': 'on',
                              '--nic-type1': '82540EM', '--nic1': 'nat', '--audio-controller': 'ac97',
                              '--audio-codec': 'stac9700', '--keyboard': 'ps2', '--mouse': 'ps2',
                              '--uart1': '0x3f8', '--uart-type1': '16550A'}.items():
            self.assertEqual(options(modify, option), [value])
        self.assertEqual(modify[-3:], ['--uart-mode1', 'file',
                         str(self.root / 'VirtualBox with spaces/CiukiOS ISO/serial.log')])
        self.assertEqual(options(calls[3], '--controller'), ['PIIX4'])
        self.assertEqual(options(calls[4], '--size'), ['4096'])
        self.assertEqual(options(calls[5], '--port'), ['0'])
        self.assertEqual(options(calls[6], '--port'), ['1'])
        self.assertEqual(options(calls[6], '--medium'), [str(self.iso)])
        self.assertFalse(any(c[0] in ('startvm', 'unattended', 'clonemedium') for c in calls))
        for word in ('PIIX3', 'PIIX4', '82540EM', 'STAC9700', 'VMSVGA'):
            self.assertIn(word, self.doc)

    def test_vbox_stops_on_existing_name_bad_name_missing_iso_and_failed_command(self):
        result, calls = self.vbox(VBOX_EXISTS='0')
        self.assertNotEqual(result.returncode, 0); self.assertEqual(len(calls), 1)
        (self.root / 'argv.jsonl').unlink()
        result, calls = self.vbox(name='../existing')
        self.assertNotEqual(result.returncode, 0); self.assertFalse(calls)
        result, calls = self.vbox(VBOX_FAIL='modifyvm')
        self.assertNotEqual(result.returncode, 0); self.assertEqual(calls[-1][0], 'modifyvm')
        (self.root / 'argv.jsonl').unlink(); self.iso.unlink()
        result, calls = self.vbox()
        self.assertNotEqual(result.returncode, 0); self.assertFalse(calls)


if __name__ == '__main__':
    unittest.main()
