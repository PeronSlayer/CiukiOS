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
AHCI_DISK = '[ata2] transport=ahci pci=8086:2922 port=0 unit=0 capacity=8388608 dma=1 raid=plain'
ATA_READY = '[init] ata result=ready error=0 reason=native_discovery activation_seq=4 tick=8 safe_flag_before=0'
DISK_ENUM = '[storage] kind=1 disk=4 part=0 mode=ro error=-22 writes=0 qualified=0 reason=disk_scan activation_seq=5'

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
            budget = 900 if variant == 'sata-cd' else 5400
            self.assertEqual(c['timeout'], budget)
            with self.assertRaises(runner.res.Refusal):
                install.validate_case({**c, 'timeout': budget + 1})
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

    def test_refusal_policy_is_explicit_and_unavailable_to_writable_installations(self):
        c = case('sata-cd')
        self.assertEqual(c.pop('drain_policy'), 'no-destination-publication')
        for invalid in (c, {**c, 'drain_policy': 'skip'},
                        {**case('ahci'), 'drain_policy': 'no-destination-publication'}):
            with self.subTest(case=invalid), self.assertRaises(runner.res.Refusal):
                install.validate_case(invalid)

    def test_refusal_policy_is_rejected_globally_before_probe_dispatch(self):
        fat = next(c for c in runner.load_suite('f1-fat32')['cases'] if c['id'] == 'fat-write')
        self.assertIn('checks', runner.quiesce.consumers(fat))
        self.assertIn('digests', runner.quiesce.consumers(fat))
        self.assertEqual(runner.case_kind(fat), 'probe')
        self.assertFalse(runner.quiesce.Drain(fat).ready(1))
        for declared in (fat, {**fat, 'variant': 'sata-cd'}, case('ahci'), case('lowmem'),
                         {'kind': 'normal-boot'}, {'kind': 'setup-cd'},
                         {'kind': 'acceptance'}, {'kind': 'unknown'}):
            for policy in (runner.quiesce.NO_DESTINATION, 'skip', None, ''):
                c = {**declared, 'drain_policy': policy}
                with self.subTest(case=c), self.assertRaisesRegex(runner.res.Refusal, 'drain_policy'):
                    runner.case_kind(c)
        self.assertEqual(runner.case_kind(case('sata-cd')), install.KIND)

    def test_suite_load_rejects_probe_policy_in_requested_suite_or_prerequisite(self):
        fat = next(c for c in runner.load_suite('f1-fat32')['cases'] if c['id'] == 'fat-write')
        fat['drain_policy'] = runner.quiesce.NO_DESTINATION
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            suites = root / 'tests/suites'
            suites.mkdir(parents=True)
            (suites / 'f1-fat32.json').write_text(json.dumps({
                'schema_version': 1, 'image': 'full', 'cases': [fat]}))
            (suites / 'refusal-parent.json').write_text(json.dumps({
                'schema_version': 1, 'image': 'full', 'prerequisites': ['f1-fat32'],
                'cases': [case('sata-cd')]}))
            with patch.object(runner, 'ROOT', root):
                for name in ('f1-fat32', 'refusal-parent'):
                    with self.subTest(suite=name), self.assertRaisesRegex(runner.res.Refusal, 'drain_policy'):
                        runner.load_suite(name)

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

    def test_refusal_requires_exact_native_disk_identity_and_rejects_initialization_failures(self):
        waits = next(s['wait'] for s in install.steps(case('sata-cd')) if s['name'] == 'ahci-native-disk')
        for line, wait in zip((AHCI_DISK, ATA_READY, DISK_ENUM), waits, strict=True):
            self.assertRegex(line, wait)
        for before, after in (('ata2', 'ata0'), ('transport=ahci', 'transport=piix'),
                              ('8086:2922', '8086:7111'), ('port=0', 'port=1'),
                              ('unit=0', 'unit=1'), ('8388608', '0')):
            self.assertIsNone(re.search(waits[0], AHCI_DISK.replace(before, after)))
        for before, after in (('disk=4', 'disk=0'), ('error=-22', 'error=-5'), ('writes=0', 'writes=1')):
            self.assertIsNone(re.search(waits[2], DISK_ENUM.replace(before, after)))
        for line in ('[ata2] transport=sata pci=8086:2922 port=0 error=-5',
                     '[ata3] transport=sata pci=8086:2922 port=1 error=-12',
                     '[ata2] transport=ahci error=-5 recovery=failed quarantined=1',
                     '[ata2] mode=pio unavailable=1 reason=resources error=-16',
                     '[init] ata result=failed error=-5 reason=native_discovery activation_seq=4 tick=8 safe_flag_before=0',
                     '[storage] fixed enumeration unavailable error=-12'):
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
            self.assertEqual(result['case_budget_seconds'], 5400)
            self.assertLessEqual(result['duration_seconds'], 5400)
            self.assertEqual(result['virtual_hardware']['destination_disk'], 4 if variant == 'ahci' else 0)

    def test_optical_refusal_never_calls_install_oracle_or_hdd_boot(self):
        result, _, checks = self.run_install('sata-cd')
        self.assertEqual(result['outcome'], 'pass'); self.assertEqual(checks, 1)
        self.assertFalse(self.checked)
        self.assertEqual([p for p, _ in self.calls], ['install'])
        self.assertFalse(result['expected_refusal']['installation_qualified'])
        self.assertEqual(result['case_budget_seconds'], 900)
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
            clock[0] += 2701
            return result
        with patch.object(install.time, 'monotonic', side_effect=lambda: clock[0]), \
             patch.object(self, 'boot', side_effect=delayed):
            result, parent, _ = self.run_install('ahci')
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual([p for p, _ in self.calls], ['install', 'firstboot'])
        self.assertEqual(deadlines, [5500, 5500]); self.assertEqual(timeouts, [5400, 2699])
        self.assertIn('wall-clock budget', result['reason'])
        self.assertTrue((parent / 'boot-1/run.qcow2').exists())

    def test_measured_install_and_two_boot_allowances_fit_shared_budget(self):
        for variant in ('ahci', 'lowmem'):
            self.calls.clear(); self.checked.clear()
            clock = [100.0]; boot = self.boot; timeouts = []; deadlines = []
            durations = iter((2379, 900, 900))
            def delayed(*args, **kwargs):
                selected = args[2]
                timeouts.append(selected['timeout'])
                deadlines.append(selected['_install_deadline'])
                result = boot(*args, **kwargs)
                clock[0] += next(durations)
                return result
            with patch.object(install.time, 'monotonic', side_effect=lambda: clock[0]), \
                 patch.object(self, 'boot', side_effect=delayed):
                result, _, _ = self.run_install(variant)
            self.assertEqual(result['outcome'], 'pass')
            self.assertEqual(self.checked, ['install', 'firstboot', 'persisted'])
            self.assertEqual(timeouts, [5400, 3021, 2121])
            self.assertEqual(deadlines, [5500, 5500, 5500])
            self.assertEqual(result['duration_seconds'], 4179)


class MatrixBoundary(unittest.TestCase):
    setUp = controls.RunnerBoundaryTests.setUp
    run_boundary = controls.RunnerBoundaryTests.run_boundary

    def refusal(self, native=True, enumerated=True, extra=(), timeout=None):
        from test_runner import FakeHost
        host = FakeHost(self.cgroup)
        hook = ['L:SELECT_SOURCE=menu', 'Ciuki VMM F0 build fixture - CiukiOS',
                *([AHCI_DISK] if native else []), ATA_READY, *([DISK_ENUM] if enumerated else []),
                '[setup] media missing', install.MEDIA_REFUSAL, *extra]
        # No writer, drain record, mocked boot/session/steps or guest shutdown.
        self.script.write_text(json.dumps({'normal_boot': True, 'records': ['SELECT_READY'],
                                           'on_key': {'n': hook}}))
        checker = host.checker
        def offline_check(*args, **kwargs):
            self.assertIsNotNone(host.process.poll(), 'blank-disk oracle ran on a live guest')
            return checker(*args, **kwargs)
        selected = case('sata-cd') if timeout is None else {**case('sata-cd', 'install'), 'timeout': timeout}
        with patch.dict(os.environ, CIUKI_FAKE_SCRIPT=str(self.script)), \
             patch.object(runner, 'git_identity', return_value={'revision': 'fixture', 'dirty': False}), \
             patch.object(host, 'checker', side_effect=offline_check) as checked, \
             runner.res.ExclusiveLock(self.root / 'common.lock'):
            result, directory = (runner.run_case if timeout is None else runner._run_boot)(
                self.root, 'suite', selected, self.profile, self.iso,
                str(ROOT / 'tests/host/fake_qemu.py'), self.bios, host=host, qemu_img=str(self.img))
        self.assertTrue(result['cleanup']['clean'])
        self.assertFalse(host.scope_pids(self.cgroup))
        return result, directory, checked.call_count

    def test_refusal_real_runner_finishes_without_writer_and_checks_unchanged_disk_after_teardown(self):
        result, directory, checks = self.refusal()
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertEqual(checks, 1)
        self.assertEqual(len(result['installation_boots']), 1)
        self.assertEqual(result['quiesce']['status'], 'no_destination_publication')
        self.assertTrue(result['blank_disk']['unchanged'])
        self.assertFalse(result['expected_refusal']['installation_qualified'])
        serial = (directory / 'boot-1/serial.log').read_text()
        self.assertIn(AHCI_DISK, serial)
        self.assertIn(DISK_ENUM, serial)
        self.assertNotIn('writeback drained', serial)
        self.assertFalse(list(directory.glob('**/*.qcow2')))

    def test_refusal_real_runner_rejects_publication_before_unchanged_disk_check(self):
        result, directory, checks = self.refusal(extra=[
            '[disk] publish disk=4 pid=9 drive=E reasons=0x0 clusters=123'])
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('published a destination', result['reason'])
        self.assertEqual(result['quiesce']['status'], 'destination_publication')
        self.assertEqual(checks, 0)
        self.assertTrue((directory / 'boot-1/run.qcow2').exists())

    def test_refusal_real_runner_cannot_pass_without_native_ahci_evidence(self):
        result, _, checks = self.refusal(native=False, timeout=2)
        self.assertEqual(result['outcome'], 'fail')
        self.assertTrue(result['timeout']['occurred'])
        self.assertEqual(checks, 0)

    def test_refusal_real_runner_cannot_pass_without_disk_enumeration(self):
        result, _, checks = self.refusal(enumerated=False, timeout=2)
        self.assertEqual(result['outcome'], 'fail')
        self.assertTrue(result['timeout']['occurred'])
        self.assertEqual(checks, 0)

    def test_refusal_real_runner_rejects_late_controller_initialization_failure(self):
        line = '[ata3] transport=sata pci=8086:2922 port=1 error=-5'
        result, directory, checks = self.refusal(extra=[line])
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn(line, result['reason'])
        self.assertFalse(result['timeout']['occurred'])
        self.assertEqual(checks, 0)
        self.assertIn(line, (directory / 'boot-1/serial.log').read_text())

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
        ledger = json.loads((ROOT / 'config/hardware-support.json').read_text())
        self.assertEqual(ledger['schema'], 'ciukios-hardware-support/1')
        self.families = {f['id']: f for f in ledger['families']}

    def hardware_table(self, document, column):
        section = document.split('## Exact hardware\n', 1)[1].split('\n## ', 1)[0]
        lines = [line for line in section.splitlines() if line.startswith('|')]
        header = [s.strip() for s in lines[0].strip('|').split('|')]
        index = header.index(column)
        rows = {}
        for line in lines[2:]:
            cells = [s.strip().replace('`', '') for s in line.strip('|').split('|')]
            self.assertEqual(len(cells), len(header), line)
            self.assertNotIn(cells[0], rows)
            rows[cells[0]] = cells[index]
        return rows

    def assert_hardware_table(self, column, expected, audio_family, document=None, families=None):
        rows = self.hardware_table(self.doc if document is None else document, column)
        for setting, value in expected.items():
            self.assertEqual(rows[setting], value, f'{column}: {setting}')
        families = self.families if families is None else families
        for setting, family in {'Disk': 'storage.intel.piix', 'CD': 'storage.intel.piix',
                                'NIC': 'net.intel.e1000', 'Sound': audio_family,
                                'Video': 'display.vmware.svga'}.items():
            identities = re.findall(r'\b([0-9a-f]{4}):([0-9a-f]{4})\b', rows[setting])
            self.assertEqual(len(identities), 1, setting)
            supported = {(i['vendor'], i['device']) for i in families[family]['ids'] if i['bus'] == 'pci'}
            self.assertIn(identities[0], supported, f'{column}: {setting}: unsupported hardware identity')
        if audio_family == 'audio.intel.ich-ac97':
            codec = re.search(r'STAC9700 \(([0-9a-f]{8})\)', rows['Sound'])
            self.assertIsNotNone(codec)
            self.assertIn(codec[1], {i['codec'] for i in families['audio.ac97.codecs']['ids']})

    def assert_vmware_hardware(self, keys, disk_args, document=None, families=None):
        # These identities describe the hardware-10/i440bx devices selected
        # by VMX; they must also remain in the driver's actual support ledger.
        self.assertEqual(keys['virtualHW.version'], '10')
        self.assertEqual(keys['chipset.motherboardLayout'], 'i440bx')
        for key in ('ide0:0.present', 'ide1:0.present', 'ide1:0.startConnected',
                    'ethernet0.present', 'ethernet0.startConnected', 'sound.present',
                    'sound.startConnected', 'sound.autodetect', 'serial0.present', 'serial0.startConnected'):
            self.assertEqual(keys[key], 'TRUE', key)
        self.assertEqual(keys['ide0:0.deviceType'], 'ata-hardDisk')
        self.assertEqual(keys['ide1:0.deviceType'], 'cdrom-image')
        self.assertEqual(options(disk_args, '-a'), ['ide'])
        self.assertEqual(options(disk_args, '-t'), ['0'])
        self.assertEqual(int(keys['svga.vramSize']) % 1048576, 0)
        expected = {
            'Chipset / virtual hardware': f'440BX-compatible legacy PC, VM hardware {keys["virtualHW.version"]}',
            'Firmware': {'bios': 'BIOS (not EFI)'}[keys['firmware']],
            'CPU / RAM': f'{keys["numvcpus"]} virtual CPU, {keys["memsize"]} MiB',
            'Disk': f'New sparse {options(disk_args, "-s")[0].removesuffix("GB")} GiB VMDK, '
                    'PIIX4 IDE (8086:7111) primary master ide0:0, enabled',
            'CD': 'ISO, PIIX4 IDE (8086:7111) secondary master ide1:0, enabled and connected',
            'NIC': {'e1000': 'e1000 (8086:100f)'}[keys['ethernet0.virtualDev']] + ', ' +
                   keys['ethernet0.connectionType'].upper() + ', enabled and connected',
            'Sound': {'es1371': 'ES1371 (1274:1371)'}[keys['sound.virtualDev']] + ', enabled, host default output',
            'Video': f'VMware SVGA (15ad:0405), {int(keys["svga.vramSize"]) // 1048576} MiB VRAM, 3D ' +
                     {'TRUE': 'enabled', 'FALSE': 'disabled'}[keys['mks.enable3d']],
        }
        self.assert_hardware_table('VMware Workstation BIOS', expected, 'audio.ensoniq.es1371', document, families)

    def assert_vbox_hardware(self, calls, document=None, families=None):
        def value(args, option):
            found = options(args, option)
            self.assertEqual(len(found), 1, option)
            return found[0]
        modify = next(c for c in calls if c[0] == 'modifyvm')
        controller = next(c for c in calls if c[0] == 'storagectl')
        medium = next(c for c in calls if c[0] == 'createmedium')
        attached = {value(c, '--type'): c for c in calls if c[0] == 'storageattach'}
        self.assertEqual(set(attached), {'hdd', 'dvddrive'})
        for key in ('--audio-enabled', '--audio-out', '--audio-in', '--cable-connected1'):
            self.assertEqual(value(modify, key), 'on', key)
        self.assertEqual(value(modify, '--audio-driver'), 'default')
        self.assertEqual(value(controller, '--add'), 'ide')
        self.assertEqual(value(controller, '--bootable'), 'on')
        for device in attached.values():
            self.assertEqual(value(device, '--storagectl'), value(controller, '--name'))
        storage = {'PIIX4': 'PIIX4 IDE (8086:7111)'}[value(controller, '--controller')]
        expected = {
            'Chipset / virtual hardware': value(modify, '--chipset').upper() + ', ACPI ' +
                value(modify, '--acpi') + ', IOAPIC ' + value(modify, '--ioapic'),
            'Firmware': {'bios': 'BIOS (not EFI)'}[value(modify, '--firmware')],
            'CPU / RAM': f'{value(modify, "--cpus")} virtual CPU, {value(modify, "--memory")} MiB',
            'Disk': f'New dynamic {value(medium, "--size")} MiB {value(medium, "--format")}, ' + storage +
                f' port {value(attached["hdd"], "--port")}/device {value(attached["hdd"], "--device")}, enabled',
            'CD': 'ISO, ' + storage + f' port {value(attached["dvddrive"], "--port")}/device ' +
                value(attached['dvddrive'], '--device') + ', enabled',
            'NIC': {'82540EM': 'Intel 82540EM e1000 (8086:100e)'}[value(modify, '--nic-type1')] + ', ' +
                value(modify, '--nic1').upper() + ', enabled and connected',
            'Sound': {'ac97': "ICH AC'97 (8086:2415)"}[value(modify, '--audio-controller')] + ' / ' +
                {'stac9700': 'STAC9700 (83847600)'}[value(modify, '--audio-codec')] + ', enabled, host default output',
            'Video': {'vmsvga': 'VMSVGA (15ad:0405)'}[value(modify, '--graphicscontroller')] + ', ' +
                value(modify, '--vram') + ' MiB VRAM, 3D ' +
                {'on': 'enabled', 'off': 'disabled'}[value(modify, '--accelerate-3d')],
        }
        self.assertEqual(value(medium, '--variant'), 'Standard')
        self.assert_hardware_table('VirtualBox 7.1 BIOS', expected, 'audio.intel.ich-ac97', document, families)

    def generate_vmx(self):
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
        return path, keys, command.call_args.args[0]

    def test_generated_vmx_keys_types_and_documented_controllers(self):
        path, keys, disk_args = self.generate_vmx()
        directory = path.parent
        self.assertEqual(disk_args, ['vmware-vdiskmanager', '-c', '-s', '4GB', '-a', 'ide', '-t', '0',
                                    str(directory / 'ciukios.vmdk')])
        for key, value in {'firmware': 'bios', 'virtualHW.version': '10', 'memsize': '512', 'numvcpus': '1',
                           'chipset.motherboardLayout': 'i440bx', 'bios.hddOrder': 'ide0:0',
                           'ide0:0.deviceType': 'ata-hardDisk', 'ide1:0.deviceType': 'cdrom-image',
                           'ide1:0.fileName': str(self.iso), 'ethernet0.virtualDev': 'e1000',
                           'sound.virtualDev': 'es1371', 'svga.vramSize': '33554432',
                           'mks.enable3d': 'TRUE', 'serial0.fileType': 'file',
                           'serial0.fileName': str(directory / 'serial.log')}.items():
            self.assertEqual(keys[key], value)
        self.assertNotIn('@ISO@', path.read_text())
        self.assert_vmware_hardware(keys, disk_args)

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
        self.assert_vbox_hardware(calls)

    def test_hardware_table_changes_cannot_hide_behind_research_paragraphs(self):
        _, keys, disk_args = self.generate_vmx()
        result, calls = self.vbox()
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = ('CPU / RAM', 'Disk', 'CD', 'NIC', 'Sound', 'Video')
        for column, check in (('VMware Workstation BIOS', lambda d: self.assert_vmware_hardware(keys, disk_args, d)),
                              ('VirtualBox 7.1 BIOS', lambda d: self.assert_vbox_hardware(calls, d))):
            for setting in rows:
                old = self.hardware_table(self.doc, column)[setting]
                # Mutate just this cell (including backtick-marked cells).
                lines = self.doc.splitlines()
                row = next(i for i, line in enumerate(lines) if line.startswith('| ' + setting + ' |'))
                cells = lines[row].split('|')
                index = 2 if column.startswith('VMware') else 3
                cells[index] = ' HDA, unsupported fixture '
                lines[row] = '|'.join(cells)
                changed = '\n'.join(lines) + '\n' + old  # words elsewhere must not satisfy the table
                with self.subTest(column=column, setting=setting), self.assertRaises(AssertionError):
                    check(changed)

    def test_disabled_devices_and_unsupported_identities_are_detected(self):
        import copy
        _, keys, disk_args = self.generate_vmx()
        for key in ('sound.present', 'sound.startConnected', 'ethernet0.present',
                    'ethernet0.startConnected', 'ide0:0.present', 'ide1:0.present'):
            with self.subTest(key=key), self.assertRaises(AssertionError):
                self.assert_vmware_hardware({**keys, key: 'FALSE'}, disk_args)
        result, calls = self.vbox()
        self.assertEqual(result.returncode, 0, result.stderr)
        for option in ('--audio-enabled', '--audio-out', '--cable-connected1'):
            changed = copy.deepcopy(calls)
            modify = next(c for c in changed if c[0] == 'modifyvm')
            modify[modify.index(option) + 1] = 'off'
            with self.subTest(option=option), self.assertRaises(AssertionError):
                self.assert_vbox_hardware(changed)
        for family in ('storage.intel.piix', 'net.intel.e1000', 'audio.ensoniq.es1371',
                       'audio.intel.ich-ac97', 'audio.ac97.codecs', 'display.vmware.svga'):
            changed = copy.deepcopy(self.families); changed[family]['ids'] = []
            check = (lambda: self.assert_vbox_hardware(calls, families=changed)) if family in (
                'audio.intel.ich-ac97', 'audio.ac97.codecs') else (
                lambda: self.assert_vmware_hardware(keys, disk_args, families=changed))
            with self.subTest(family=family), self.assertRaises(AssertionError):
                check()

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
