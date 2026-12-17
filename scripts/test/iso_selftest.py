"""fx-isoselftest: real ISO install -> T boot -> diagnostic export round trip.

Uses the canonical runner for every launch, resource cap, input and teardown.
Only stopped disks are inspected. No canonical image copies or host writes to
the installed volume. A small disposable FAT USB is a test peripheral.
"""
# SPDX-License-Identifier: MIT
from contextlib import contextmanager
import hashlib
import io
import json
from pathlib import Path
import re
import secrets
import shutil
import struct
import subprocess
import runner_lifetime as lifetime
import zipfile
import zlib

import acceptance as acc
import acceptance_selftest as st
from evidence import EvidenceError
import https_fixture
import logupload_fixture as upload
import native_paths
import resources as res
import setup_cd
import setup_install as install
import win32_inventory as inventory

KIND = 'iso-selftest'
PHASES = ('install', 'firstboot', 'persisted', 'selftest', 'normal', 'unchecked',
          'safe', 'offline', 'cancel', 'removal', 'rescue', 'rescue-cancel', 'rescue-removal')
USB_SIZE = 32 * 1024**2
CANARIES = (install.USER, *install.PASSWORDS.values(), 'ISO-PC', 'IsoPrivateKey742',
            '192.0.2.77', '00:11:22:33:44:55', 'private@example.invalid',
            '10.0.2.15', '10.0.2.2', '10.0.2.3', '10.0.2.100', '52:54:00:12:34:56')
COLLECT = r'^\[console\] \[collector\] '
RESCUE = r'^\[console\] \[rescue\] '
# The boot-time mount (fs/mount.c) names the file system; the hot-plug mount
# (usb/usb_storage.c) logs the FAT type only. Both publish the same volume.
USB = r'^\[usb-storage\] volume drive=(?P<usb>[A-Z]) part=\d+ (?:fs=FAT(?:12|16|32)? )?fat=\d+ mode=rw '


def validate_case(case):
    allowed = {'id', 'kind', 'probe', 'profile', 'timeout', 'iso', 'blank_disk_bytes', 'expected',
               '_run_id', '_prune_keep', 'attempt', '_iso_phase', '_iso_boot', '_iso_usb', '_iso_port', '_iso_profile'}
    if set(case) - allowed:
        raise res.Refusal('ISO self-test refuses keys: ' + ', '.join(sorted(set(case) - allowed)))
    if (case.get('kind') != KIND or case.get('probe') != KIND or
            case.get('id') != 'iso-selftest-roundtrip' or case.get('profile') != 'qemu-t23' or
            case.get('iso') != setup_cd.ISO or case.get('blank_disk_bytes') != setup_cd.SIZE or
            case.get('expected') != {'evidence_kind': KIND} or
            type(case.get('timeout')) is not int or not 2100 <= case['timeout'] <= 7200 or
            case.get('_iso_phase', 'install') not in PHASES):
        raise res.Refusal('ISO self-test requires canonical ISO, T23, blank 4 GiB disk and declared phases')
    port = case.get('_iso_port')
    if port is not None and (type(port) is not int or not 1 <= port <= 65535):
        raise res.Refusal('invalid local HTTPS fixture port')
    if '_iso_boot' in case and (type(case['_iso_boot']) is not int or not 1 <= case['_iso_boot'] <= len(PHASES)):
        raise res.Refusal('invalid ISO diagnostic boot number')
    if '_iso_profile' in case and not valid_profile(case['_iso_profile']):
        raise res.Refusal('invalid observed installed profile')
    return KIND


def phase(case):
    return case.get('_iso_phase', 'install')


def valid_profile(path):
    return isinstance(path, str) and re.fullmatch(r'/(?:CiukiOS/Users|Windows/Profiles)/[A-Za-z0-9_-]{1,31}', path)


def installing(case):
    return phase(case) in ('install', 'firstboot', 'persisted')


def install_case(case):
    return {'id': case['id'], 'kind': install.KIND, 'probe': install.KIND,
            'profile': case['profile'], 'timeout': case['timeout'], 'iso': case['iso'],
            'variant': 'default', '_install_phase': phase(case)}


def qemu_args(case, root, overlay):
    p = phase(case)
    translated = install_case(case)
    translated['_install_phase'] = 'install' if p.startswith('rescue') else 'persisted' if not installing(case) else p
    args = install.qemu_args(translated, root, overlay)
    # No Internet path, even if guest HOSTS configuration fails. DHCP is the
    # only slirp service used; the single explicit forwarding is loopback TLS.
    # Restricted slirp deliberately advertises neither router nor DNS. The
    # HOSTS mapping reaches guestfwd on the directly connected /24 instead.
    # Rescue's offline export is deliberate: the CD session has no personal
    # trust store. The normal installed session owns the online TLS round trip.
    if p != 'offline' and not p.startswith('rescue'):
        options = ['user,id=iso-net,restrict=on']
        if case.get('_iso_port'):
            options.append('guestfwd=tcp:10.0.2.100:443-cmd:' + https_fixture.relay_command(case['_iso_port']))
        args += ['-netdev', ','.join(options), '-device',
                 'i82559er,netdev=iso-net,mac=52:54:00:12:34:56,romfile=']
    if case.get('_iso_usb'):
        path = Path(case['_iso_usb']).resolve()
        if not path.is_relative_to(Path(root).resolve() / 'build/test-runs') or not path.is_file():
            raise res.Refusal('ISO USB fixture must belong to this checkout test-runs')
        name = str(path).replace(',', ',,')
        args += ['-device', 'piix3-usb-uhci,id=iso-uhci', '-drive',
                 f'file={name},format=raw,if=none,id=iso-usb,cache=writethrough,throttling.iops-total=40',
                 '-device', 'usb-storage,id=iso-stick,bus=iso-uhci.0,drive=iso-usb']
    return args


def command(text):
    return install.command(text)


def step(name, wait=None, actions=(), **kw):
    return {'name': name, 'check': 'roundtrip', 'timeout': 600,
            **({'wait': wait} if wait else {}), **({'actions': list(actions)} if actions else {}), **kw}


def installed_logon(out):
    """Use the installed account and the runner's redacted secret action."""
    typed = next(s for s in out if s['name'] == 'installed-typed')
    typed['actions'].insert(-1, {'secret': 'user'})
    auth = next(s for s in out if s['name'] == 'installed-auth')
    auth['wait'] = auth['wait'].replace(r'(?P<installed_uid>\d+)', r'(?P<installed_uid>1000)')
    return out


def desktop_steps(case):
    safe = phase(case) == 'safe'
    out = installed_logon(acc.boot_template('installed', 'roundtrip', safe=safe, settle=3,
                                          logon=(install.USER, '')))
    # Mounts are announced during startup, before the Welcome screen.
    out.insert(2, step('usb-ready', USB, settle=2))
    out += [step('terminal', actions=[install.keys('meta_l+r'), {'text': '/Programs/terminal'}, install.keys('ret')], settle=2),
            step('terminal-focus', install.PREFIX + r'\[desktop\] focus pid=\d+ window=\d+ titled=1 internal=0 app=(?:Terminal|terminal)$')]
    if phase(case) == 'normal':
        out.append(step('prepare-fixture', actions=command('<<usb>>:\\PREP.BAT <<usb>> "<<profile>>"'), settle=2))
    # Close Terminal before opening the collector so Alt+F4 returns to desktop.
    out += [step('close-terminal', actions=[install.keys('alt+f4')], settle=1),
            step('open-collector', actions=[install.keys('meta_l+r'), {'text': '/Programs/hwreport --collect'}, install.keys('ret')]),
            step('collector-ready', COLLECT + r'event=ready destinations=[1-9]\d* selected=\d+ kind=1 plan_error=0$', settle=1)]
    return out


def steps(case):
    p = phase(case)
    if installing(case):
        return install.steps(install_case(case))
    if p == 'selftest':
        out = st.boot_steps('st', 'roundtrip', case['timeout'])
        logon = installed_logon(acc.logon_steps('installed', 'roundtrip', install.USER, '', settle=3))
        end = next(i for i, s in enumerate(out) if s['name'] == 'st-end')
        return out[:end] + logon + out[end:]
    if p.startswith('rescue'):
        out = [step('loader', '^SELECT_READY$', [install.keys('n')]),
               step('welcome', install.SETUP + 'page=welcome$', [install.keys(['shift+tab', 'ret'])], settle=1),
               step('rescue', install.SETUP + 'page=rescue$', [install.keys('ret')]),
               step('plan', RESCUE + r'collect plan items=[1-9]\d* bytes=\d+ estimate=\d+ upper=\d+$', settle=1)]
        if p == 'rescue-cancel':
            out += [step('cancel', actions=[install.keys('esc')]),
                    step('declined', RESCUE + r'action=collect_logs result=declined$',
                         [{'screendump': 'rescue-cancel'}], settle=2)]
        else:
            if p == 'rescue-removal':
                out.append(step('remove-usb', actions=[{'remove_usb': True}], settle=2))
            out += [step('confirm', actions=[install.keys('ret')]),
                    step('rescue-result', RESCUE + (r'action=collect_logs result=ok error=0$' if p == 'rescue' else
                                                  r'action=collect_logs result=failed error=-\d+$'),
                         [{'screendump': p}], settle=2)]
        # Rescue is intentionally terminated by the runner after quiescence,
        # rather than normal Shut Down writing the installed disk's boot state.
        return out
    out = desktop_steps(case)
    if p in ('unchecked', 'cancel', 'removal'):
        # The textarea has initial focus. Tab reaches the checked Send box.
        out.append(step('clear-send', actions=[install.keys(['tab', 'spc'])]))
    if p == 'removal':
        out.append(step('remove-usb', actions=[{'remove_usb': True}], settle=2))
    out += [step('save', actions=[install.keys('alt+s')], settle=1),
            step('confirm', actions=[install.keys('ret')])]
    if p == 'cancel':
        out.append(step('cancel-active', COLLECT + r'event=progress item=\d+$', [install.keys('alt+c')]))
    error = '-125' if p == 'cancel' else '-19' if p == 'removal' else '0'
    status = 0 if p == 'normal' else 1 if p in ('unchecked', 'cancel', 'removal') else 2
    code = upload.CODE if p == 'normal' else '-'
    out.append(step('collector-result', COLLECT + 'event=finished error=' + error +
                    r' upload=' + str(status) + ' code=' + code + '$',
                    [{'screendump': p}], settle=2))
    if p not in ('cancel', 'removal'):
        out.append(step('dismiss-result', actions=[install.keys('ret')], settle=1))
    out += [step('close-collector', actions=[install.keys('alt+f4')], settle=1),
            step('terminal-shutdown', actions=[install.keys('meta_l+r'), {'text': '/Programs/terminal'}, install.keys('ret')], settle=2),
            step('terminal-shutdown-focus', install.PREFIX + r'\[desktop\] focus pid=\d+ window=\d+ titled=1 internal=0 app=(?:Terminal|terminal)$'),
            step('shutdown', actions=command('shutdown /s /t 0'), arm='shutdown'),
            step('powered-off', wait_event='SHUTDOWN')]
    return out


class Session(install.Session):
    def __init__(self, case, run_id, directory, root, **kwargs):
        self.profile_path = case.get('_iso_profile')
        if installing(case):
            super().__init__(install_case(case), run_id, directory, root, **kwargs)
            return
        self.install_case = {}
        self.cut = None
        generated = {'id': case['id'], 'kind': acc.KIND, 'probe': acc.KIND,
                     'profile': case['profile'], 'timeout': case['timeout'],
                     'expected': {'evidence_kind': acc.KIND}, 'item': 1,
                     'title': 'Installed ISO self-test and log round trip', 'steps': steps(case),
                     'forbid': [install.SETUP + r'(?:error|status=stopped|install disk=)',
                                install.FIRSTBOOT + r'(?:step=|summary=ready)',
                                install.PREFIX + r'\[logon\] automatic logon requested$']}
        acc.Session.__init__(self, generated, run_id, directory, root, **kwargs)
        self.parser = acc.Timeline(run_id, forbid=generated['forbid'], selftest=phase(case) == 'selftest')
        self._private_values.update(v.encode() for v in install.PASSWORDS.values())

    def _expand(self, actions):
        out = []
        for action in actions:
            if 'remove_usb' in action:
                out.append({'remove_usb': True, 'pause': .5})
            else:
                if 'text' in action and '<<usb>>' in action['text']:
                    drive = self.vars.get('usb')
                    if not drive or not re.fullmatch('[A-Z]', drive):
                        raise EvidenceError('USB drive was not observed on this boot')
                    action = {**action, 'text': action['text'].replace('<<usb>>', drive)}
                if 'text' in action and '<<profile>>' in action['text']:
                    if not valid_profile(self.profile_path):
                        raise EvidenceError('installed profile was not observed on disk')
                    action = {**action, 'text': action['text'].replace('<<profile>>', self.profile_path)}
                out += super()._expand([action])
        return out

    def _perform(self, item, qmp, now):
        if 'remove_usb' not in item:
            return super()._perform(item, qmp, now)
        qmp.command('device_del', {'id': 'iso-stick'})
        self.state[self.index].setdefault('stimuli', []).append({'qmp': 'device_del', 'device': 'iso-stick'})
        return item['pause']


def partition(host, overlay):
    mbr = host.overlay_read(overlay, 0, 512)
    if len(mbr) != 512 or mbr[510:] != b'\x55\xaa':
        raise EvidenceError('installed disk has no MBR signature')
    start, count = struct.unpack_from('<II', mbr, 454)
    if not start or not count or start + count > setup_cd.SIZE // 512:
        raise EvidenceError('invalid installed system partition')
    return start * 512, count * 512


@contextmanager
def volume(host, overlay, directory):
    offset, size = partition(host, overlay)
    with host.export_readonly(overlay, directory, offset, size) as view, open(view, 'rb') as stream:
        fat = inventory.FatVolume(stream)
        files = fat.walk()
        layout = native_paths.from_fat(fat, files)
        def read(logical, limit=1024**2):
            key = native_paths.dos_physical(layout, 'C:' + logical.replace('/', '\\')).upper()
            record = files.get(key)
            if not record or record['directory'] or record['size'] > limit:
                raise EvidenceError('missing or oversized installed evidence: ' + logical)
            return fat.content(record)
        yield read


def logical_hash(host, overlay, directory):
    digest = hashlib.sha256()
    with host.export_readonly(overlay, directory, 0, setup_cd.SIZE) as view, open(view, 'rb') as stream:
        remaining = setup_cd.SIZE
        while remaining:
            data = stream.read(min(1024**2, remaining))
            if not data:
                raise EvidenceError('short logical disk export')
            digest.update(data)
            remaining -= len(data)
    return digest.hexdigest()


def filtered_selftest(root, directory, data):
    """Apply only the documented production privacy transform to a baseline."""
    binary = directory / 'selftest-scrub'
    try:
        lifetime.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(root / 'src/kernel/include'), '-I', str(root / 'apps/hwreport'),
                        str(root / 'scripts/test/iso_selftest_scrub.c'), str(root / 'apps/hwreport/scrub.c'),
                        '-o', str(binary)], check=True, timeout=120)
        return lifetime.run([str(binary), install.USER, 'ISO-PC'], input=data, capture_output=True,
                              check=True, timeout=30).stdout
    finally:
        binary.unlink(missing_ok=True)


def audit_bundle(data, mode, build, kernel_build, expected_report):
    try:
        files = upload.zip_members(data)
    except (ValueError, zipfile.BadZipFile, RuntimeError, zlib.error) as error:
        raise EvidenceError('invalid ZIP archive: ' + str(error)) from error
    manifest = files['MANIFEST.TXT'].decode('ascii')
    required = ('README.TXT', 'HARDWARE/CIUKIREP.TXT', 'SYSTEM/BUILD.TXT', 'SELFTEST/SELFTEST.LOG')
    if any(not files.get(name) for name in required):
        raise EvidenceError('missing hardware/build/self-test archive evidence')
    if not expected_report or files['SELFTEST/SELFTEST.LOG'] != expected_report:
        raise EvidenceError('exported SELFTEST.LOG differs from validated T-boot report after privacy filtering')
    expected_mode = {'normal': 'desktop', 'safe': 'safe mode', 'rescue': 'rescue (Setup CD, installed disk read-only)'}[mode]
    if 'format=1\r\n' not in manifest or 'mode=' + expected_mode + '\r\n' not in manifest:
        raise EvidenceError('archive mode/format differs')
    items = re.findall(r'^(planned|ok|partial|missing|failed|omitted)\s+(\S+)\s+(\S+)\s+'
                       r'size=\d+ read=\d+ written=\d+ stored=\d+(?: (.*))?\r?$', manifest, re.M)
    if not items or any(state == 'planned' for state, *_ in items):
        raise EvidenceError('incomplete manifest item table')
    fixed = {'LOGS/SCANDISK.LOG', 'LOGS/SFC.LOG', 'LOGS/SETUP.LOG',
             'SELFTEST/SELFTEST.LOG', 'SELFTEST/AREAREPORT.TXT', 'SYSTEM/BUILD.TXT', 'SYSTEM/BASE.TXT'}
    if not fixed <= {name.upper() for _, name, *_ in items}:
        raise EvidenceError('manifest omits fixed sources and their missing-part reasons')
    if [(state, source) for state, name, source, _ in items if name.upper() == 'SELFTEST/SELFTEST.LOG'] != [
            ('ok', 'log:SELFTEST.LOG')]:
        raise EvidenceError('self-test archive source is partial, replaced or duplicated')
    reasons = []
    for state, name, source, note in items:
        if state in ('missing', 'failed', 'omitted', 'partial'):
            if not note.strip():
                raise EvidenceError('missing-part reason absent: ' + name)
            reasons.append({'name': name, 'state': state, 'reason': note.strip()})
        if state in ('ok', 'partial') and name.upper() not in files:
            raise EvidenceError('manifest claims absent ZIP member: ' + name)
    # Compare immutable identity keys; the filter may add CRs or retain only
    # declared BUILD.TXT keys, so compare fields rather than raw line endings.
    def fields(text):
        return dict(line.split(b'=', 1) for line in text.splitlines() if b'=' in line)
    expected, actual = fields(build), fields(files['SYSTEM/BUILD.TXT'])
    keys = (b'schema', b'source_commit', b'source_dirty', b'kernel_elf_sha256', b'build_manifest_id', b'build_date')
    if any(not expected.get(k) or expected[k] != actual.get(k) for k in keys):
        raise EvidenceError('installed/archive build identity differs')
    report = files['HARDWARE/CIUKIREP.TXT']
    if any(label not in report for label in (b'[CPU]', b'GenuineIntel', b'[Memory map]', b'[PCI devices]',
                                             b'[Build identity]', kernel_build.encode())):
        raise EvidenceError('hardware report lacks live hardware or kernel identity')
    if not re.search(rb'usable bytes=[1-9]\d*', report):
        raise EvidenceError('hardware report has no measured usable memory')
    if expected[b'kernel_elf_sha256'] not in report or expected[b'build_manifest_id'] not in report:
        raise EvidenceError('hardware report build identity differs')
    for name, content in files.items():
        low = content.lower()
        if any(value.encode().lower() in low for value in CANARIES):
            raise EvidenceError('privacy canary leaked in ' + name)
    if not any(b'portable_game.exe' in text for name, text in files.items() if name.startswith('CRASH/')):
        raise EvidenceError('synthetic privacy source was not collected')
    if not re.search(r'privacy filter replacements:.*(?:identity|address|text)=[1-9]\d*', manifest):
        raise EvidenceError('privacy filter replacements not evidenced')
    return {'sha256': hashlib.sha256(data).hexdigest(), 'bytes': len(data), 'members': sorted(files),
            'missing_part_reasons': reasons, 'privacy_canaries': 'absent',
            'selftest_sha256': hashlib.sha256(expected_report).hexdigest(),
            'hardware_build_identity': 'matches installed disk and serial', 'mode': mode}


def seed_bundle():
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as archive:
        # A fixed DOS epoch makes byte preservation independent of boot time.
        archive.writestr(zipfile.ZipInfo('MANIFEST.TXT'), 'Previous complete synthetic bundle\n')
    return out.getvalue()


def prep_script(ca_id):
    if not re.fullmatch('[0-9a-f]{64}', ca_id):
        raise ValueError('CA fingerprint')
    lines = ['@echo off', 'echo 10.0.2.100 ciukios.com > /System/Settings/HOSTS',
             'mkdir "%2/Settings/Security"',
             'mkdir "%2/Settings/Security/Trusted Roots"',
             'copy %1:\\FIXTURE.CER "%2/Settings/Security/Trusted Roots/' + ca_id + '.cer"',
             'mkdir "%2/AppData/Local"',
             'mkdir "%2/AppData/Local/CiukiOS"',
             'mkdir "%2/AppData/Local/CiukiOS/Logs"',
             'echo [win32] exe=portable_game.exe user=' + install.USER +
             ' password=IsoPrivateKey742 address=192.0.2.77 mac=00:11:22:33:44:55 email=private@example.invalid'
             ' > "%2/AppData/Local/CiukiOS/Logs/CRASH9.TXT"']
    return ('\r\n'.join(lines) + '\r\n').encode('ascii')


def make_usb(directory, certs, ca_id):
    directory = Path(directory)
    path = directory / 'usb.img'
    with path.open('xb') as stream:
        stream.truncate(USB_SIZE)
    lifetime.run(['mkfs.fat', '-F', '16', '-n', 'ISOLOGS', str(path)], check=True,
                   stdout=subprocess.DEVNULL, timeout=30)
    (directory / 'PREP.BAT').write_bytes(prep_script(ca_id))
    (directory / 'CIUKILOG.ZIP').write_bytes(seed_bundle())
    for source in (Path(certs) / 'FIXTURE.CER', directory / 'PREP.BAT', directory / 'CIUKILOG.ZIP'):
        lifetime.run(['mcopy', '-i', str(path), str(source), '::/' + source.name], check=True, timeout=30)
    return path


def usb_bundle(path):
    with open(path, 'rb') as stream:
        # The existing independent FAT reader accepts a FAT16 superfloppy.
        fat = inventory.FatVolume(stream)
        files = fat.walk()
        records = [r for p, r in files.items() if p == 'C:\\CIUKILOG.ZIP' and not r['directory']]
        if len(records) != 1 or records[0]['size'] > upload.MAX_ZIP:
            raise EvidenceError('missing or oversized USB CIUKILOG.ZIP')
        return fat.content(records[0])


def usb_inventory(path):
    """Destination root, including every file and directory, with file digests."""
    with open(path, 'rb') as stream:
        fat = inventory.FatVolume(stream)
        result = {}
        for name, attr, first, size, _ in fat.entries(0):
            key = name.upper()
            if key in result or size > upload.MAX_ZIP:
                raise EvidenceError('duplicate or oversized USB destination entry')
            row = {'directory': bool(attr & 0x10), 'size': size}
            if not row['directory']:
                row['sha256'] = hashlib.sha256(fat.content({'first': first, 'size': size})).hexdigest()
            result[key] = row
        return result


def audit_destination(before, after, interrupted):
    if not before or 'CIUKILOG.ZIP' not in before or set(before) != set(after):
        raise EvidenceError('USB destination inventory changed: unexpected or missing entry')
    for name in before:
        if (interrupted or name != 'CIUKILOG.ZIP') and before[name] != after[name]:
            raise EvidenceError('USB destination entry changed: ' + name)
    return {'before': before, 'after': after}


def inspect(host, overlay, usb, directory, p, requests, baseline=None, destination_before=None):
    serial = (directory / 'serial.log').read_bytes()
    if p == 'selftest':
        with volume(host, overlay, directory) as read:
            data = read('/System/Logs/SELFTEST.LOG', st.report.LIMIT)
        (directory / 'SELFTEST.LOG').write_bytes(data)
        result = st.evaluate(data.decode('ascii'), serial, {'known_failures': {}})
        if result['status'] != 'pass':
            raise EvidenceError('installed T boot: ' + str(result))
        return {'selftest': result}
    if baseline is None:
        raise EvidenceError('validated T-boot report baseline absent')
    with volume(host, overlay, directory) as read:
        persisted = read('/System/Logs/SELFTEST.LOG', st.report.LIMIT)
        (directory / 'SELFTEST.LOG').write_bytes(persisted)
        if persisted != baseline[0]:
            raise EvidenceError('persisted SELFTEST.LOG differs from validated T-boot report')
        build = read('/System/BUILD.TXT', 65536)
    interrupted = p in ('cancel', 'removal', 'rescue-cancel', 'rescue-removal')
    destination_after = usb_inventory(usb)
    (directory / 'destination.json').write_text(json.dumps(
        {'before': destination_before, 'after': destination_after}, indent=2) + '\n')
    destination = audit_destination(destination_before, destination_after, interrupted)
    data = usb_bundle(usb)
    if interrupted:
        if data != seed_bundle() or requests:
            raise EvidenceError('cancel/removal replaced the saved ZIP or sent a request')
        return {'previous_bundle': 'unchanged', 'uploads': 0, 'destination': destination,
                'persisted_selftest_sha256': hashlib.sha256(persisted).hexdigest()}
    if p in ('normal', 'unchecked') and not re.search(
            rb'^\[net\] dhcp state=bound iface=en\d+ ip=10\.0\.2\.15 gw=0\.0\.0\.0 '
            rb'dns=0\.0\.0\.0,0\.0\.0\.0 mask=255\.255\.255\.0 ', serial, re.M):
        raise EvidenceError('local collector has no independently observed isolated DHCP/subnet route')
    kernel = re.search(rb'^Ciuki VMM F0 build (\S+) - CiukiOS\r?$', serial, re.M)
    if not kernel:
        raise EvidenceError('serial kernel build identity absent')
    mode = 'rescue' if p == 'rescue' else 'safe' if p == 'safe' else 'normal'
    bundle = audit_bundle(data, mode, build, kernel[1].decode('ascii'), baseline[1])
    (directory / 'CIUKILOG.ZIP').write_bytes(data)
    if p == 'normal':
        if (len(requests) != 1 or requests[0]['status'] != 'pass' or
                requests[0]['sha256'] != bundle['sha256'] or requests[0]['code'] != upload.CODE or
                kernel[1].decode('ascii') not in requests[0].get('fields', {}).get('version', '') or
                upload.CODE.encode() not in serial):
            raise EvidenceError('uploaded bytes/receipt differ from saved ZIP or report code')
    elif requests:
        raise EvidenceError('unchecked/offline/Safe/Rescue boot sent a request')
    return {'bundle': bundle, 'uploads': requests, 'destination': destination,
            'persisted_selftest_sha256': hashlib.sha256(persisted).hexdigest()}


def run_case(root, suite, case, profile, image, executable, firmware, host, keep, qemu_img, boot, sha):
    validate_case(case)
    if profile.get('name') != 'qemu-t23' or image.resolve() != (root / case['iso']).resolve():
        raise res.Refusal('ISO self-test requires its pinned T23 profile and canonical ISO')
    run_id = secrets.token_hex(4)
    parent = root / 'build/test-runs' / suite / run_id
    parent.mkdir(parents=True, exist_ok=False)
    baseline = sha(image)
    sequence = []
    shared = profile_path = report_baseline = None
    certs = parent / 'tls'
    aggregate = {'schema_version': 1, 'evidence_kind': KIND, 'profile': case['profile'], 'probe': KIND,
                 'case': case['id'], 'run_id': run_id, 'outcome': 'fail', 'iso_sha256': baseline}
    directory = result = None
    try:
        ca_id = upload.certificates(certs)
        for number, p in enumerate(PHASES, 1):
            directory = result = None
            fixture = parent / ('fixture-' + str(number))
            fixture.mkdir()
            usb = None if p in PHASES[:4] else make_usb(fixture, certs, ca_id)
            destination_before = usb_inventory(usb) if usb else None
            selected = {**case, '_run_id': run_id, '_iso_boot': number, '_iso_phase': p}
            if profile_path: selected['_iso_profile'] = profile_path
            if usb: selected['_iso_usb'] = str(usb)
            rescue_before = logical_hash(host, shared, fixture) if p.startswith('rescue') else None
            if sha(image) != baseline:
                raise EvidenceError('canonical ISO changed between diagnostic boots')
            with upload.Server(fixture, certs) as server:
                selected['_iso_port'] = server.port
                result, directory = boot(root, suite, selected, profile, image, executable, firmware,
                                         host=host, keep=keep, qemu_img=qemu_img,
                                         shared_overlay=shared, retain_overlay=True)
            sequence.append(result)
            shared = shared or directory / 'run.qcow2'
            # Do not export, hash or remove any disk until teardown is verified.
            if not result.get('cleanup', {}).get('clean'):
                raise EvidenceError('diagnostic disk inspection requires verified teardown')
            if result.get('image', {}).get('sha256') != baseline or sha(image) != baseline:
                raise EvidenceError('canonical ISO identity changed')
            result['upload_fixture'] = {'connections': server.connection_attempts, 'requests': server.requests,
                                        'network': 'restricted slirp; loopback HTTPS only'}
            if p != 'normal' and server.connection_attempts:
                raise EvidenceError('report connection without the checked online collector')
            if rescue_before is not None:
                after = logical_hash(host, shared, fixture)
                result['rescue_disk'] = {'sha256_before': rescue_before, 'sha256_after': after,
                                         'unchanged': after == rescue_before, 'logical_bytes': setup_cd.SIZE}
                if after != rescue_before:
                    raise EvidenceError('Rescue changed installed disk bytes')
            if result['outcome'] != 'pass':
                raise EvidenceError('guest phase failed: ' + p + ': ' + result.get('reason', ''))
            if p in PHASES[:3]:
                result['installed_disk'] = install.disk_check(host, shared, directory, root, p)
                if p in ('firstboot', 'persisted'):
                    profile_path = result['installed_disk']['persistence']['settings'].rsplit('\\', 2)[0].removeprefix('C:').replace('\\', '/')
                    if not valid_profile(profile_path):
                        raise EvidenceError('installed settings do not identify a safe profile path')
                if p == 'persisted':
                    before, after = sequence[-2]['installed_disk']['persistence'], result['installed_disk']['persistence']
                    if any(before[k] != after[k] for k in ('file', 'file_sha256', 'settings', 'setting')):
                        raise EvidenceError('installed profile persistence changed')
                if server.requests:
                    raise EvidenceError('installation/firstboot sent a report without a collector window')
            else:
                result['diagnostics'] = inspect(host, shared, usb, directory, p, server.requests,
                                                report_baseline, destination_before)
                if p == 'selftest':
                    raw = (directory / 'SELFTEST.LOG').read_bytes()
                    filtered = filtered_selftest(root, directory, raw)
                    if not filtered:
                        raise EvidenceError('empty filtered self-test baseline')
                    (directory / 'SELFTEST.filtered.LOG').write_bytes(filtered)
                    report_baseline = (raw, filtered)
            for name in ('SELFTEST.LOG', 'SELFTEST.filtered.LOG', 'CIUKILOG.ZIP', 'destination.json'):
                path = directory / name
                if path.is_file():
                    result.setdefault('artifacts', {})[name] = {'sha256': sha(path), 'size': path.stat().st_size}
            (directory / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
            aggregate.update(outcome='pass' if p == PHASES[-1] else 'fail', phase=p,
                             reason='round trip complete' if p == PHASES[-1] else 'round trip incomplete',
                             diagnostic_boots=sequence, image={'sha256': baseline})
            (parent / 'result.json').write_text(json.dumps(aggregate, indent=2) + '\n')
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError, KeyboardInterrupt) as error:
        aggregate.update(outcome='fail', reason=str(error), diagnostic_boots=sequence)
        if result is not None and directory is not None:
            result.update(outcome='fail', reason=str(error))
            (directory / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    finally:
        # Test private keys have no evidentiary value and never enter USB/ZIP.
        shutil.rmtree(certs, ignore_errors=True)
    if aggregate['outcome'] == 'pass':
        if shared: shared.unlink(missing_ok=True)
        for fixture in parent.glob('fixture-*'):
            (fixture / 'usb.img').unlink(missing_ok=True)
        for number, row in enumerate(sequence, 1):
            row['artifacts'] = {name: info for name, info in row.get('artifacts', {}).items()
                                if not name.endswith('.qcow2')}
            row['diagnostic_disks_removed'] = True
            (parent / ('boot-' + str(number)) / 'result.json').write_text(json.dumps(row, indent=2) + '\n')
        aggregate['diagnostic_disks_removed'] = True
    aggregate['cleanup'] = {'clean': bool(sequence) and all(row.get('cleanup', {}).get('clean') for row in sequence)}
    (parent / 'result.json').write_text(json.dumps(aggregate, indent=2) + '\n')
    res.prune(parent.parent, 5)
    return aggregate, parent
