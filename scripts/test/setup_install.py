"""Real CD -> installed HDD -> persistent profile, using the canonical runner.

No image construction, host writes into guest files, probe or alternate kernel.
Only disposable qcow2 disks are writable. Acceptance's step engine supplies
bounded serial waits, QMP input pacing, reset checks and guest shutdown checks.
"""
import hashlib
import json
import math
from pathlib import Path
import re
import secrets
import struct
import subprocess
import runner_lifetime as lifetime
import sys
import time

import acceptance as acc
from evidence import EvidenceError
import resources as res
import setup_cd
import quiesce
import firstboot_budget

KIND = 'setup-install'
MATRIX_VARIANTS = ('ahci', 'sata-cd', 'lowmem')
VARIANTS = ('default', 'second-disk', 'interrupted', *MATRIX_VARIANTS)
MEDIA_REFUSAL = 'Insert the CiukiOS Setup CD and restart'
PHASES = ('interrupt', 'install', 'firstboot', 'persisted')
USER = 'isotester'
# Disposable fixture credentials, never the owner's credentials.
PASSWORDS = {'user': 'isouser742', 'recovery': 'isoadmin853'}
CONTENTS = b'CiukiOS ISO installation persistence\n'
FILE = 'ISOCHK.TXT'
SETTING = b'wallpaper_mode=tile\n'
PREFIX = r'^\[user \d+\] '
# Setup and firstboot use stderr (/dev/console); LOGON and desktop focus
# use DEBUG_WRITE. Keep the two production envelopes distinct.
SETUP = r'^\[console\] \[setup\] '
FIRSTBOOT = r'^\[console\] \[firstboot\] '
SETUP_ERROR = re.compile(SETUP + r'error\b')


class Timeline(acc.Timeline):
    def feed(self, raw):
        super().feed(raw)
        # Keep the entire bounded error record, including long paths, in
        # result.json's reason (the general acceptance diagnostic caps at 240).
        text = raw.removesuffix(b'\n').removesuffix(b'\r').decode('ascii', 'backslashreplace')
        if (SETUP_ERROR.match(text) and self.failure and
                self.failure['line'] == len(self.lines)):
            self.failure['text'] = text


def validate_case(case):
    allowed = {'id', 'kind', 'probe', 'profile', 'timeout', 'iso', 'blank_disk_bytes',
               'variant', 'expected', 'drain_policy', '_run_id', '_prune_keep', 'attempt',
               '_install_phase', '_install_boot', '_install_peer', '_install_recovery', '_install_deadline'}
    if set(case) - allowed:
        raise res.Refusal('Setup install refuses keys: ' + ', '.join(sorted(set(case) - allowed)))
    variant = case.get('variant')
    if ((variant == 'sata-cd' and case.get('drain_policy') != quiesce.NO_DESTINATION) or
            (variant != 'sata-cd' and 'drain_policy' in case)):
        raise res.Refusal('only SATA optical refusal requires no-destination-publication drain policy')
    profile = 'qemu-desktop-1998' if variant == 'lowmem' else 'qemu-desktop-2002'
    minimum = 1 if '_install_phase' in case else 600
    # TCG installation: 2379 s measured + 50% margin + 1800 s for two
    # cold boots/offline checks, rounded up (see iso-vm-configurations.md).
    maximum = 900 if variant == 'sata-cd' else (5400 if variant in MATRIX_VARIANTS else 7200)
    if (case.get('kind') != KIND or case.get('probe') != KIND or
            case.get('iso') != setup_cd.ISO or case.get('blank_disk_bytes') != setup_cd.SIZE or
            variant not in VARIANTS or case.get('profile') != profile or
            case.get('expected') != {'evidence_kind': KIND} or
            type(case.get('timeout')) is not int or not minimum <= case['timeout'] <= maximum or
            not re.fullmatch(r'[a-z0-9-]{1,48}', case.get('id', ''))):
        raise res.Refusal('Setup install requires canonical ISO, blank 4 GiB disk, pinned profile and declared variant')
    if '_install_phase' in case and case['_install_phase'] not in PHASES:
        raise res.Refusal('unknown Setup install phase')
    if '_install_deadline' in case and (variant not in MATRIX_VARIANTS or '_install_phase' not in case or
            type(case['_install_deadline']) not in (int, float) or
            not math.isfinite(case['_install_deadline']) or case['_install_deadline'] <= 0):
        raise res.Refusal('invalid private installation deadline')
    return KIND


def cd_boot(case):
    return case.get('_install_phase', 'install') in ('interrupt', 'install')


def sata_disk(case):
    return case.get('variant') in ('ahci', 'sata-cd')


def target_disk(case):
    # Legacy channels 0/1 remain present; native AHCI port 0 is channel 2.
    return 4 if sata_disk(case) else 0


def check_deadline(case, now):
    if '_install_deadline' in case and now >= case['_install_deadline']:
        raise TimeoutError('installation matrix case exhausted its shared wall-clock budget')


def validate_profile(case, profile):
    expected = {'name': case['profile'], 'machine': 'pc-i440fx-9.2', 'accelerator': 'tcg',
                'ram_mib': 128 if case['variant'] == 'lowmem' else 512,
                'vga': 'cirrus' if case['variant'] == 'lowmem' else 'std'}
    if any(profile.get(key) != value for key, value in expected.items()):
        raise res.Refusal('Setup installation requires its declared runtime hardware profile')


def target_args(case, drive, disk_format, cache):
    backend = (drive.replace(',', ',,') + ',format=' + disk_format +
               ',cache=' + cache + ',rerror=report,werror=report')
    if sata_disk(case):
        return ['-device', 'ich9-ahci,id=setup-ahci',
                '-drive', backend + ',if=none,id=setup-target',
                '-device', 'ide-hd,drive=setup-target,bus=setup-ahci.0']
    return ['-drive', backend + ',if=ide,index=0,media=disk']


def qemu_args(case, root, overlay):
    if cd_boot(case):
        args = setup_cd.optical_args(case, root)
    else:
        # Explicit empty frontend prevents QEMU from adding an implicit CD.
        args = ['-boot', 'order=c', '-drive', 'if=none,id=setup-iso,readonly=on',
                '-device', 'ide-cd,drive=setup-iso,bus=ide.1,unit=0']
    if case.get('variant') == 'sata-cd':
        args[args.index('ide-cd,drive=setup-iso,bus=ide.1,unit=0')] = \
            'ide-cd,drive=setup-iso,bus=setup-ahci.1'
    if case.get('variant') == 'second-disk':
        peer = Path(case.get('_install_peer', overlay.parent / 'untouched.qcow2'))
        name = str(peer).replace(',', ',,')
        args += ['-drive', f'file={name},format=qcow2,if=ide,index=1,media=disk,cache=writethrough,rerror=report,werror=report']
    return args


def step(name, wait=None, actions=(), **kw):
    return {'name': name, 'check': 'installation', 'timeout': 600,
            **({'wait': wait} if wait else {}), **({'actions': list(actions)} if actions else {}), **kw}


def keys(value, pause=.5):
    return {'keys': value, 'pause': pause}


def command(text):
    return [{'text': text}, keys('ret'), {'sleep': 2}]


def steps(case):
    phase = case.get('_install_phase', 'install')
    out = [step('loader', r'^SELECT_READY$', [keys('n')]),
           step('kernel', [r'^L:SELECT_SOURCE=menu$', r'^Ciuki VMM F0 build [!-~]+ - CiukiOS$'])]
    if case['variant'] == 'sata-cd':
        # sata_native_bind emits the controller identity and IDENTIFY result
        # together, after successful native host and transfer-mode setup.
        return out + [step('ahci-native-disk',
                          [r'^\[ata2\] transport=ahci pci=8086:2922 port=0 unit=0 capacity=' +
                           str(setup_cd.SIZE // 512) + r' dma=[01] raid=plain$',
                           r'^\[init\] ata result=ready error=0 reason=native_discovery '
                           r'activation_seq=\d+ tick=\d+ safe_flag_before=0$',
                           # A zero disk has no MBR signature (-EINVAL), but
                           # has been enumerated and read through native AHCI.
                           r'^\[storage\] kind=1 disk=4 part=0 mode=ro error=-22 writes=0 '
                           r'qualified=0 reason=disk_scan activation_seq=\d+$']),
                      step('expected-media-refusal',
                          [r'^\[setup\] media missing$', '^' + re.escape(MEDIA_REFUSAL) + '$'], settle=3)]
    if cd_boot(case):
        disk = str(target_disk(case))
        for page in ('welcome', 'licence', 'hardware', 'disk', 'components', 'user', 'account', 'network', 'summary'):
            wait = SETUP + 'page=' + page + '$'
            actions = [keys('f10')]
            if page == 'licence':
                actions = [keys(['tab', 'spc', 'f10'])]
            elif page == 'disk':
                wait = [wait, SETUP + 'destination disk=' + disk + ' install=' +
                        ('incomplete' if case.get('_install_recovery') else 'none') + '$']
            elif page == 'user':
                actions = [keys('ctrl+a'), {'text': USER}, keys('tab'),
                           keys('ctrl+a'), {'text': 'ISO-PC'}, keys('f10')]
            elif page == 'account':
                actions = []
                for index, role in enumerate(('user', 'user', 'recovery', 'recovery')):
                    if index: actions.append(keys('tab'))
                    actions.append({'secret': role})
                actions.append(keys('f10'))
            out.append(step(page, wait, actions, settle=1))
        out.append(step('transaction', SETUP + 'install disk=' + disk + r' components=0x5f unattended=0$'))
        if phase == 'interrupt':
            # Session.tick stops QEMU as soon as a positive incomplete copy
            # record arrives. The run loop kills the scope, without QMP quit.
            out.append(step('copy-cut', SETUP + r'progress phase=3 bytes=[1-9]\d* total=[1-9]\d*$'))
        else:
            out.append(step('published', [SETUP + r'progress phase=4 bytes=0 total=0$',
                       SETUP + r'progress phase=5 bytes=0 total=0$',
                       SETUP + r'status=complete release=[0-9a-f]{64} disk=' + disk + r' letter=[A-Z]$'], timeout=case['timeout']))
        return out
    if phase == 'firstboot':
        out.append(step('accounts-provisioned', PREFIX + r'\[accounts\] first boot: provisioning seed promoted retries=\d+$'))
    out += acc.logon_steps('installed', 'installation', USER, '', settle=2)
    typed = next(s for s in out if s['name'] == 'installed-typed')
    typed['actions'].insert(-1, {'secret': 'user'})
    # Every successful logon is tied to the installed first user and its
    # administrator credential, not an automatic/anonymous fallback session.
    auth = next(s for s in out if s['name'] == 'installed-auth')
    auth['wait'] = auth['wait'].replace(r'(?P<installed_uid>\d+)', r'(?P<installed_uid>1000)')
    desktop = next(s for s in out if s['name'] == 'installed-desktop')
    desktop['wait'][1] = desktop['wait'][1].replace(r'(?P<installed_groups>[0-9,]+)',
                                                   r'(?P<installed_groups>(?:[0-9]+,)*544(?:,[0-9]+)*)')
    if phase == 'firstboot':
        out += [step('wizard-finish', FIRSTBOOT + r'summary=ready$', [keys('f10')], settle=1,
                     timeout=firstboot_budget.SUMMARY_TIMEOUT_SECONDS),
                step('wizard-durable', FIRSTBOOT + r'state=done$', settle=2)]
    out += [step('run-terminal', actions=[keys('meta_l+r'), {'text': '/Programs/terminal'}, keys('ret')], settle=2),
            step('terminal-ready', PREFIX + r'\[desktop\] focus pid=\d+ window=\d+ titled=1 internal=0 app=(?:Terminal|terminal)$', settle=2)]
    if phase == 'firstboot':
        out.append(step('write-profile', actions=[*command('echo ' + CONTENTS.decode().strip() + ' > ' + FILE),
                    *command('settings display set wallpaper_mode=tile')]))
    else:
        # No writes to the persistence fixtures on this boot. The offline
        # oracle below independently compares their logical bytes.
        out.append(step('read-profile', actions=command('type ' + FILE)))
    out += [step('shutdown', actions=command('shutdown /s /t 0'), arm='shutdown'),
            step('powered-off', wait_event='SHUTDOWN')]
    return out


class Session(acc.Session):
    def __init__(self, case, run_id, directory, root, **kwargs):
        self.install_case = case
        generated = {'id': case['id'], 'kind': acc.KIND, 'probe': acc.KIND,
                     'profile': case['profile'], 'timeout': case['timeout'],
                     'expected': {'evidence_kind': acc.KIND}, 'item': 1,
                     'title': 'Real CD installation', 'steps': steps(case),
                     'forbid': [SETUP_ERROR.pattern,
                                SETUP + r'(?:status=stopped|refused|page=(?:failed|stop|status))',
                                PREFIX + r'\[logon\] automatic logon requested$',
                                FIRSTBOOT + r'.*result=failed',
                                FIRSTBOOT + r'(?:state=unreadable|credential=)',
                                # A write the target disk refused: the volume gets the
                                # hard-error bit and the next start runs ScanDisk
                                # (VirtualBox 7.2 IDLE E3h abort, 2026-12-23).
                                r'^\[storage\] write fault ']}
        if case.get('_install_phase') == 'persisted':
            # This boot follows the first boot's clean guest shutdown: a
            # ScanDisk at start means a volume bit was left set wrongly.
            generated['forbid'] += [FIRSTBOOT + r'(?:step=|summary=ready|state=done)',
                                    r'^\[scandisk\] start ']
        if case['variant'] == 'sata-cd':
            generated['forbid'] += [r'^\[setup\] media bound ',
                                    r'^\[supervisor\] bootstrap: spawning /Programs/setup$',
                                    SETUP + r'(?:page=|install |status=complete)',
                                    r'^\[ata\d+\] transport=(?:sata|ahci) .*\berror=',
                                    r'^\[ata\d+\] mode=pio unavailable=1 reason=resources\b',
                                    r'^\[ata\d+\] .*\b(?:quarantined=1|recovery=failed)\b',
                                    r'^\[init\] ata result=(?!ready\b)',
                                    r'^\[storage\] (?:unavailable|fixed enumeration unavailable)\b']
        if case['variant'] == 'lowmem':
            # Inspect the boot-wide provider record: it precedes logon input.
            generated['steps'].insert(2, step('lowmem-display',
                r'^\[display\] mode_driver=(?:vesa|cirrus) engine_driver=\S+$'))
        super().__init__(generated, run_id, directory, root, **kwargs)
        self.parser = Timeline(run_id, forbid=generated['forbid'])
        self.cut = None
        self._private_values.update(v.encode() for v in PASSWORDS.values())

    def _expand(self, actions):
        out = []
        for action in actions:
            if 'secret' in action:
                out += [{'chord': c, 'private': True, 'hold': acc.KEY_HOLD, 'pause': acc.TEXT_PAUSE}
                        for c in acc.text_chords(PASSWORDS[action['secret']])]
            else:
                out += super()._expand([action])
        return out

    def redact(self, line):
        if any(value in line for value in self._private_values) and not self.parser.failure:
            self.parser.failure = {'line': len(self.parser.lines) + 1,
                                   'text': '<redacted credential>',
                                   'pattern': 'fixture credential reached serial'}
        return super().redact(line)

    def tick(self, now, qmp):
        self.parser.check()
        self.events(qmp.events)
        if self._cut_copy(qmp): return
        super().tick(now, qmp)
        # A buffered serial batch can complete both transaction and copy-cut
        # in one acceptance turn. Cut before the run loop observes done.
        if not self.failed and self._cut_copy(qmp): return
        if self.done and self.install_case.get('_install_phase') == 'interrupt' and not self.cut:
            raise EvidenceError('interruption completed without a partial-copy cut')

    def _cut_copy(self, qmp):
        if self.install_case.get('_install_phase') == 'interrupt' and self.cut is None:
            # Only cut once the user script actually requested installation.
            transaction = next(s for s in self.state if s['name'] == 'transaction')
            if transaction['status'] == 'pass':
                late, _ = self.parser.find(SETUP + r'(?:progress phase=[456] |status=complete )',
                                           transaction.get('first_line', 0))
                if late:
                    raise EvidenceError('installation passed copy before the interruption could be applied')
                row, match = self.parser.find(SETUP + r'progress phase=3 bytes=([1-9]\d*) total=(\d+)$',
                                              transaction.get('first_line', 0))
                if match and 0 < int(match[1]) < int(match[2]):
                    qmp.command('stop')
                    self.cut = {'type': 'cut', 'serial_line': row['i'] + 1,
                                'bytes': int(match[1]), 'total': int(match[2]),
                                'mode': 'guest-termination', 'device_power_loss': False}
                    self.done = True
                    for state in self.state:
                        if state['name'] == 'copy-cut': state['status'] = 'pass'
                    return True
        return False


def create_disk(qemu_img, path):
    lifetime.run([qemu_img, 'create', '-f', 'qcow2', str(path), str(setup_cd.SIZE)],
                   check=True, stdout=subprocess.DEVNULL, timeout=10)


def mbr_check(host, overlay, directory, root, interrupted):
    data = host.overlay_read(overlay, 0, 512)
    # Reuse the production libdisk generator (only a 512-byte host fixture,
    # never a canonical image build). No handwritten duplicate MBR oracle.
    sys.path.insert(0, str(root / 'sdk/libdisk'))
    import gen_boot
    source = 'src/boot/setup_stub_mbr.asm' if interrupted else 'src/boot/mbr.asm'
    expected = gen_boot.assemble('nasm', source, directory)
    (directory / (Path(source).stem + '.bin')).unlink()
    if len(data) != 512 or data[:440] != expected[:440] or data[510:] != b'\x55\xaa':
        raise EvidenceError('Setup destination MBR differs from ' + source)
    start, count = struct.unpack_from('<II', data, 454)
    if data[446] != 0x80 or data[450] != 0x0c or start != 2048 or not count or (start + count)*512 > setup_cd.SIZE:
        raise EvidenceError('Setup destination partition geometry invalid')
    return {'source': source, 'code_sha256': hashlib.sha256(data[:440]).hexdigest(),
            'offset': start*512, 'size': count*512, 'incomplete_stub': interrupted}


def disk_check(host, overlay, directory, root, phase):
    """Independent read-only logical bytes; called after verified teardown."""
    import win32_inventory as inv
    import native_paths
    mbr = mbr_check(host, overlay, directory, root, phase == 'interrupt')
    with host.export_readonly(overlay, directory, mbr['offset'], mbr['size']) as path:
        with open(path, 'rb') as stream:
            fat = inv.FatVolume(stream); files = fat.walk()
            layout = native_paths.from_fat(fat, files)
            def read(logical):
                physical = native_paths.dos_physical(layout, 'C:' + logical.replace('/', '\\')).upper()
                record = files.get(physical)
                # libdisk P2 writes the native SETUP.STATE before P5 publishes
                # NATIVE.LAY. Match Setup's own incomplete-install discovery.
                if record is None and phase == 'interrupt' and logical == '/SYSTEM/SETUP.STATE':
                    record = files.get('C:\\CIUKIOS\\SYSTEM\\SETUP.STATE')
                if not record or record['directory'] or record['size'] > 65536:
                    raise EvidenceError('missing or oversized installed file: ' + logical)
                return fat.content(record)
            state = read('/SYSTEM/SETUP.STATE')
            state_fields = dict(line.rstrip(b'\r').split(b'=', 1)
                                for line in state.split(b'\n')[:-1] if b'=' in line)
            if phase == 'interrupt':
                # The copy marker is sealed only after copy + read-back.
                # A later durable marker would make this a late cut, even
                # if its serial publication was still queued at stop.
                if state_fields.get(b'phase') != b'format':
                    raise EvidenceError('interruption durable marker is past the copy boundary')
                return {'mbr': mbr, 'durable_phase': 'format',
                        'boot_publication': 'blocked by exact incomplete-install stub'}
            cfg = read('/SYSTEM/BOOT.CFG')
            if state_fields.get(b'phase') != b'installed' or b'setup=' in cfg.lower():
                raise EvidenceError('installed state/boot configuration mismatch')
            wanted = b'pending' if phase == 'install' else b'done'
            if state_fields.get(b'firstboot') != wanted:
                raise EvidenceError('firstboot durable state mismatch')
            result = {'mbr': mbr, 'setup_state_sha256': hashlib.sha256(state).hexdigest(),
                      'boot_cfg_sha256': hashlib.sha256(cfg).hexdigest()}
            if phase in ('firstboot', 'persisted'):
                candidates = [r for p, r in files.items() if p.endswith('\\' + FILE) and
                              p.startswith(('C:\\CIUKIOS\\USERS\\', 'C:\\WINDOWS\\PROFILES\\'))]
                if len(candidates) != 1 or candidates[0]['directory']:
                    raise EvidenceError('missing or ambiguous profile persistence file')
                record = candidates[0]
                if record['size'] not in (len(CONTENTS), len(CONTENTS) + 1):
                    raise EvidenceError('profile persistence file size differs')
                contents = fat.content(record)
                if contents.replace(b'\r\n', b'\n') != CONTENTS:
                    raise EvidenceError('profile persistence bytes differ')
                # File is created in the authenticated user's HOME (Documents).
                profile = record['path'].rsplit('\\', 2)[0]
                settings = files.get((profile + '\\Settings\\desktop.cfg').upper())
                if not settings or settings['directory'] or settings['size'] > 65536:
                    raise EvidenceError('missing profile settings')
                text = fat.content(settings)
                if SETTING not in text.replace(b'\r\n', b'\n'):
                    raise EvidenceError('personal setting did not persist')
                result['persistence'] = {'file': record['path'], 'file_sha256': hashlib.sha256(contents).hexdigest(),
                                         'settings': settings['path'], 'setting': SETTING.decode().strip(),
                                         'settings_sha256': hashlib.sha256(text).hexdigest()}
    return result


def run_case(root, suite, case, profile, image, executable, firmware, host, keep, qemu_img, boot, sha):
    validate_case(case)
    if any(k.startswith('_install_') for k in case):
        raise res.Refusal('installation boot state is private to the multi-boot runner')
    if image.resolve() != (root / case['iso']).resolve():
        raise res.Refusal('Setup install evidence must identify the canonical ISO')
    run_id = secrets.token_hex(4)
    phases = (['install'] if case['variant'] == 'sata-cd' else
              (['interrupt'] if case['variant'] == 'interrupted' else []) + ['install', 'firstboot', 'persisted'])
    started = time.monotonic()
    deadline = started + case['timeout'] if case['variant'] in MATRIX_VARIANTS else None
    sequence = []; shared = peer = None; baseline = sha(image)
    parent = root / 'build/test-runs' / suite / run_id
    parent.mkdir(parents=True, exist_ok=False)
    result = None
    for number, phase in enumerate(phases, 1):
        selected = {**case, '_run_id': run_id, '_install_phase': phase, '_install_boot': number,
                    '_install_recovery': phase == 'install' and number > 1}
        if peer is not None: selected['_install_peer'] = str(peer)
        try:
            if sha(image) != baseline:
                raise EvidenceError('canonical ISO changed before installation boot')
            if deadline is not None:
                remaining = int(deadline - time.monotonic())
                if remaining < 1:
                    raise EvidenceError('installation matrix case exhausted its shared wall-clock budget')
                selected['timeout'] = remaining
                selected['_install_deadline'] = deadline
            result, directory = boot(root, suite, selected, profile, image, executable, firmware,
                                     host=host, keep=keep, qemu_img=qemu_img,
                                     shared_overlay=shared, retain_overlay=True)
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError, KeyboardInterrupt) as error:
            result = {'case': case['id'], 'install_phase': phase, 'outcome': 'fail',
                      'reason': 'installation launch failed: ' + str(error),
                      'cleanup': {'clean': False}, 'image': {'sha256': baseline}}
            sequence.append(result)
            aggregate = {**result, 'run_id': run_id, 'installation_boots': sequence[:],
                         'iso_sha256': baseline, 'variant': case['variant']}
            (parent / 'result.json').write_text(json.dumps(aggregate, indent=2) + '\n')
            break
        if shared is None:
            shared = directory / 'run.qcow2'
            if case['variant'] == 'second-disk': peer = directory / 'untouched.qcow2'
        sequence.append(result)
        try:
            if result['image']['sha256'] != baseline or sha(image) != baseline:
                raise EvidenceError('canonical ISO changed between installation boots')
            if not result['cleanup']['clean']:
                raise EvidenceError('Setup disk inspection requires verified teardown')
            if shared.exists():
                result.setdefault('installation_disk', {})['sha256_after'] = sha(shared)
            if result['outcome'] == 'pass':
                if phase == 'interrupt' and not result.get('cut_point'):
                    raise EvidenceError('interruption has no owned guest termination evidence')
                if case['variant'] == 'sata-cd':
                    result['expected_refusal'] = {'message': MEDIA_REFUSAL,
                        'limitation': 'native SATA ATAPI is not implemented',
                        'installation_qualified': False}
                    result['blank_disk'] = setup_cd.verify_disk(host, shared, directory,
                                                               setup_cd.SIZE, qemu_img, sha)
                    if not result['blank_disk']['unchanged']:
                        raise EvidenceError('SATA optical refusal changed the blank target disk')
                else:
                    result['installed_disk'] = disk_check(host, shared, directory, root, phase)
                if phase == 'persisted':
                    before = sequence[-2]['installed_disk']['persistence']
                    after = result['installed_disk']['persistence']
                    # The whole settings file may acquire unrelated settings;
                    # compare the explicit setting and exact file bytes/path.
                    if any(before[k] != after[k] for k in ('file', 'file_sha256', 'settings', 'setting')):
                        raise EvidenceError('profile persistence changed across the second cold boot')
            if peer is not None and peer.exists():
                result['second_disk'] = setup_cd.verify_disk(host, peer, directory, setup_cd.SIZE, qemu_img, sha)
                result['second_disk']['index'] = 1
                if not result['second_disk']['unchanged']:
                    raise EvidenceError('Setup changed the second blank disk')
            if deadline is not None and time.monotonic() > deadline:
                raise EvidenceError('installation matrix case exceeded its shared wall-clock budget')
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            result.update(outcome='fail', reason=str(error))
        (directory / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
        # Incremental aggregate survives a later launch/preflight failure.
        aggregate = {**result, 'case': case['id'], 'run_id': run_id, 'installation_boots': sequence[:],
                     'iso_sha256': baseline, 'variant': case['variant']}
        (parent / 'result.json').write_text(json.dumps(aggregate, indent=2) + '\n')
        if result['outcome'] != 'pass': break
    if aggregate['outcome'] == 'pass':
        for path in (shared, peer):
            if path is not None: path.unlink(missing_ok=True)
        for number, result in enumerate(sequence, 1):
            result['artifacts'] = {k: v for k, v in result.get('artifacts', {}).items()
                                   if not k.endswith('.qcow2')}
            result['installation_disks_removed'] = True
            (parent / ('boot-' + str(number)) / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
        aggregate['artifacts'] = {}
        aggregate['installation_disks_removed'] = True
        aggregate['reason'] = ('expected SATA optical refusal; installation remains unsupported'
                               if case['variant'] == 'sata-cd' else
                               'real CD installation, cold first boot and second-boot persistence passed')
        (parent / 'result.json').write_text(json.dumps(aggregate, indent=2) + '\n')
    aggregate['virtual_hardware'] = {'profile': case['profile'], 'machine': profile.get('machine'),
        'ram_mib': profile.get('ram_mib'), 'vga': profile.get('vga'),
        'disk_controller': 'ich9-ahci' if sata_disk(case) else 'PIIX IDE',
        'cd_controller': 'ich9-ahci' if case['variant'] == 'sata-cd' else 'PIIX IDE',
        'destination_disk': target_disk(case), 'test_selector': None}
    aggregate['duration_seconds'] = time.monotonic() - started
    if deadline is not None:
        aggregate['case_budget_seconds'] = case['timeout']
    (parent / 'result.json').write_text(json.dumps(aggregate, indent=2) + '\n')
    res.prune(parent.parent, 5)
    return aggregate, parent
