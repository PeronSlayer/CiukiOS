"""fx-acc-selftest: offline self-test evidence and qemu-t23 verdict policy.

Format parsing belongs to selftest_report. This module adds profile policy,
the production check census and a read-only extraction using the runner's
existing FAT reader. See docs/validation/acc-selftest.md for sources.
"""
from pathlib import Path
import re

import selftest_report as report
import win32_inventory as inventory

LOG_PATH = 'C:\\SYSTEM\\LOGS\\SELFTEST.LOG'
CHECKS = (
    'serial.uart', 'memory.start', 'display.info', 'display.mode_640x480x8',
    'display.mode_640x480x32', 'desktop.start', 'power.apm', 'power.acpi_s5',
    'power.thinkpad_ec', 'display.3d_qualification', 'display.gl_draw',
    'display.2d_engine', 'display.fs_640x480x8', 'display.fs_320x200x8',
    'display.vbe_state', 'dos.window', 'dos.fullscreen_13h', 'dos.fullscreen_101h',
    'display.win32_mode', 'display.accel_after', 'display.pointer',
    'desktop.frame_time', 'dos.return', 'dos.mode', 'security.registry_backup',
    'security.lock_latency', 'optical.drive', 'optical.disc', 'audio.device',
    'audio.silent_stream', 'audio.midi', 'network.nic', 'network.adapters',
    'network.dhcp',
    'usb.controllers', 'usb.devices', 'storage.ata', 'storage.large_read',
    'security.kdf', 'system.idle', 'serial.records', 'memory.end',
)
# The case declares std VGA, an empty CD, AC97 and a DHCP NIC, with no USB
# controller or ThinkPad SMBIOS. Never accept a generic "device absent" SKIP.
ALLOWED_SKIPS = {
    'display.mode_640x480x8': ('not_listed', 'desktop_mode'),
    'display.mode_640x480x32': ('not_listed', 'desktop_mode'),
    'power.apm': ('no_apm_bios', 'acpi_owner'),
    'power.thinkpad_ec': ('not_a_thinkpad',),
    'display.3d_qualification': ('no_3d_backend',),
    'display.gl_draw': ('no_3d_backend',),
    'display.2d_engine': ('no_driver',),
    'display.vbe_state': ('firmware_state_unused',),
    'optical.disc': ('no_disc',),
    'usb.controllers': ('no_controller',),
    'usb.devices': ('no_device',),
    # fx-selftest2: std VGA has no native 2D driver; timing is the emulator's.
    'display.accel_after': ('no_driver',),
    'display.pointer': ('no_driver',),
    'desktop.frame_time': ('emulator',),
    'system.idle': ('emulator',),
}
PREFIX = r'^CIUKI_TEST v=1 run=(?P<st_run>[0-9a-f]{8}) seq=\d+ probe=selftest '
END = r'^CIUKI_TEST v=1 run=<<st_run>> seq=\d+ probe=selftest event=END status=(?:PASS|FAIL) '
LOG_END = r'^CIUKI_TEST v=1 run=<<st_run>> seq=\d+ probe=selftest event=DATA check=selftest.log part=detail '


def validate(case):
    spec = case['selftest']
    if (case['id'] != 'acc-selftest' or case.get('profile') != 'qemu-t23'
            or case.get('devices') != {'optical': 'empty', 'network': 'i82559er'}):
        raise ValueError('selftest requires acc-selftest, qemu-t23, empty CD and i82559er')
    if not isinstance(spec, dict) or set(spec) != {'known_failures'} or not isinstance(spec['known_failures'], dict):
        raise ValueError('selftest: known_failures map required')
    for check, known in spec['known_failures'].items():
        if (check not in CHECKS or not isinstance(known, dict) or set(known) != {'directive', 'reason'}
                or not isinstance(known['directive'], str) or not known['directive'].strip()
                or not isinstance(known['reason'], str) or not re.fullmatch(r'[A-Za-z0-9_:.,/+\-]+', known['reason'])):
            raise ValueError('selftest known failure: check, directive and exact reason required')


def boot_steps(prefix, check, timeout):
    return [
        {'name': prefix + '-loader', 'check': check, 'wait': '^SELECT_READY$', 'timeout': 600,
         'actions': [{'keys': 't'}], 'note': 'loader menu: T, unattended self-test'},
        {'name': prefix + '-kernel', 'check': check, 'timeout': 600,
         'wait': ['^L:SELFTEST=1$', '^L:SELECT_SOURCE=menu$',
                  r'^Ciuki VMM F0 build [!-~]+ - CiukiOS$'],
         'fail': ['^L:SAFE=1$', '^L:STARTUP=']},
        {'name': prefix + '-begin', 'check': check, 'timeout': 600,
         'wait': PREFIX + r'event=BEGIN format=1 build=[0-9a-f]{8} os=\S+$'},
        {'name': prefix + '-end', 'check': check, 'timeout': timeout, 'wait': END},
        {'name': prefix + '-log', 'check': check, 'timeout': 60, 'wait': LOG_END,
         'settle': 2, 'note': 'post-END final disk write and serial log status'},
    ]


def evaluate(log_text, serial_data, spec):
    """Fail closed on evidence defects before applying any known failure."""
    out = {'check': 'selftest', 'required': True, 'status': 'fail', 'checks': [],
           'counts': {'PASS': 0, 'SKIP': 0, 'PASS*': 0, 'FAIL': 0},
           'first_failure': None, 'problems': []}
    try:
        log = report.parse_log(log_text)
        serial = report.parse_serial(serial_data, run=log['run'])
        out.update(run=log['run'], guest_ms=(log['summary'] or {}).get('ms'))
        out['problems'] += report.compare(log, serial)
        for name, parsed in (('disk', log), ('serial', serial)):
            out['problems'] += [name + ': ' + p for p in parsed['problems']]
            if not parsed['complete']:
                out['problems'].append(name + ': incomplete report')
            if [c['id'] for c in parsed['checks']] != list(CHECKS):
                out['problems'].append(name + ': check census/order differs')
            if parsed['log'] is None or parsed['log'].get('error') != 0 or parsed['log'].get('writes', 0) <= 0:
                out['problems'].append(name + ': missing or unsuccessful final log write')
        for key in ('build', 'os', 'summary', 'details', 'log'):
            if log[key] != serial[key]:
                out['problems'].append('disk/serial differ: ' + key)
        if out['problems']:
            out['first_failure'] = 'evidence: ' + out['problems'][0]
            return out
        for c in log['checks']:
            row = {'id': c['id'], 'status': 'PASS', 'ms': c['ms'], 'figures': c['figures']}
            reason = c['figures'].get('reason')
            if c['status'] == 'skip':
                row['status'] = 'SKIP' if reason in ALLOWED_SKIPS.get(c['id'], ()) else 'FAIL'
            elif c['status'] == 'fail':
                known = spec['known_failures'].get(c['id'])
                row['status'] = 'FAIL'
                if known and known['reason'] == reason:
                    row.update(status='PASS*', known_failure=known)
            out['checks'].append(row)
            out['counts'][row['status']] += 1
            if row['status'] == 'FAIL' and out['first_failure'] is None:
                out['first_failure'] = c['id']
        out['status'] = ('fail' if out['counts']['FAIL'] else
                         'known_fail' if out['counts']['PASS*'] else 'pass')
    except (ValueError, KeyError, UnicodeError) as error:
        out['problems'].append(str(error))
        out['first_failure'] = 'evidence: ' + str(error)
    return out


def extract(host, image, overlay, directory, spec, timeline):
    """Called only after verified guest teardown; never export a live disk."""
    directory = Path(directory)
    target = directory / 'SELFTEST.LOG'
    try:
        offset, size = inventory.partition(image)
        with host.export_readonly(overlay, directory, offset, size) as view, open(view, 'rb') as stream:
            volume = inventory.FatVolume(stream)
            files = volume.walk()
            import native_paths  # img53L: the physical spelling on a layout-1 image
            record = files.get(native_paths.dos_physical(native_paths.from_fat(volume, files), LOG_PATH).upper())
            if record is None or record['directory']:
                raise ValueError('missing ' + LOG_PATH)
            if record['size'] > report.LIMIT:
                raise ValueError('SELFTEST.LOG exceeds parser bound')
            data = volume.content(record)
        target.write_bytes(data)
        result = evaluate(data.decode('ascii'), (directory / 'serial.log').read_bytes(), spec)
    except (OSError, ValueError, RuntimeError) as error:
        result = {'check': 'selftest', 'required': True, 'status': 'fail', 'checks': [],
                  'counts': {'PASS': 0, 'SKIP': 0, 'PASS*': 0, 'FAIL': 0},
                  'first_failure': 'evidence: ' + str(error), 'problems': [str(error)]}
    # Use this run's records, not a hardware-to-TCG scaling assumption.
    run = result.get('run')
    stamps = {}
    for row in timeline.lines:
        if run and re.match(r'^CIUKI_TEST v=1 run=' + run + r' seq=\d+ probe=selftest event=(BEGIN|END) ', row['text']):
            stamps['BEGIN' if ' event=BEGIN ' in row['text'] else 'END'] = row['t']
    if stamps.get('BEGIN') is not None and stamps.get('END') is not None:
        seconds = round(stamps['END'] - stamps['BEGIN'], 3)
        guest_ms = result.get('guest_ms')
        result['timing'] = {'host_seconds': seconds, 'guest_ms': guest_ms,
                            'host_per_guest': round(seconds * 1000 / guest_ms, 3) if guest_ms else None}
    result['path'] = target.name
    return result


def describe(result):
    c = result['counts']
    text = 'selftest: PASS=%d SKIP=%d PASS*=%d FAIL=%d first_failure=%s' % (
        c['PASS'], c['SKIP'], c['PASS*'], c['FAIL'], result['first_failure'] or '-')
    deviations = ['%s (%s)' % (r['id'], r['known_failure']['directive'])
                  for r in result['checks'] if r['status'] == 'PASS*']
    if deviations:
        text += '; PASS*: ' + ', '.join(deviations)
    if result.get('timing'):
        text += '; host=%ss guest_ms=%s ratio=%s' % tuple(result['timing'][k] for k in ('host_seconds', 'guest_ms', 'host_per_guest'))
    return text
