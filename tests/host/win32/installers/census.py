"""fx-instcensus: run one installer per family on the H1 host and record how far it gets.

Local only. The installers are untrusted data: lawful redistributables and
demos under legacy/local/installers/<id>/ (fx-instcensus), the f5-17A
workloads under build/downloads/win32/<id>/ and the owner's private media
under legacy/local/. None of them is ever committed or executed on the host
itself: each runs unmodified as i386 PE code inside the confined H1 adapter
(tests/host/win32/installers/h1_game.c), with the production DLLs of this
tree, a read-only D: holding the installer's own directory (as a CD or a
download folder) and a scratch C: that is deleted after the run.

Only CiukiOS's own records are kept (adapter REFUSE/FAULT lines, spawned
image base names, dialog counts, the number and size of written files,
exit codes); window titles and file names written by the installer are not
recorded. The tool prints one JSON line per installer:

  nice -n 19 python3 -B -m tests.host.win32.installers.census [ID ...]
  nice -n 19 python3 -B -m tests.host.win32.installers.census --list

NE (16-bit) entry points are not started here: the Win16 host is measured
with scripts/win16/closure.py (static import closure) instead.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
from pathlib import Path
import re
import shutil
import struct
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[4]
OUT = Path(os.environ.get('CIUKI_CENSUS_OUT', ROOT / 'build/host/win32/census'))  # one per concurrent run


def main_tree():
    """The main working tree (worktrees share its private legacy/local and downloads)."""
    common = ROOT / '.git'
    if common.is_file():  # a worktree: "gitdir: <main>/.git/worktrees/<name>"
        text = common.read_text().split(':', 1)[1].strip()
        return Path(text).parents[2]
    return ROOT


PRIVATE = Path(os.environ.get('CIUKI_INSTALLERS', main_tree() / 'legacy/local/installers'))


def sample(name):
    """A private sample of the main tree, or of this worktree while the lead
    has not moved it there yet (fx-inst-ikernel downloads land in the
    implementing worktree's own ignored legacy/local/installers)."""
    own = ROOT / 'legacy/local/installers' / name
    return PRIVATE / name if (PRIVATE / name).is_dir() or not own.is_dir() else own
WORKLOADS = main_tree() / 'build/downloads/win32'

# id: (family, medium directory, entry point relative to it, seconds)
FAMILIES = {
    'inno-4': ('Inno Setup 4.2', PRIVATE / 'inno-4', 'isetup-4.2.7.exe', 240),
    'inno-5': ('Inno Setup 5.2', PRIVATE / 'inno-5', 'isetup-5.2.3.exe', 240),
    'nsis-2': ('NSIS 2.46', PRIVATE / 'nsis-2', 'nsis-2.46-setup.exe', 240),
    'wise-32': ('Wise Installation System 32-bit', PRIVATE / 'wise-python22', 'Python-2.2.exe', 300),
    'wise-uplink': ('Wise Installation System 32-bit (game)', WORKLOADS / 'half-life-uplink', 'hluplink.exe', 300),
    'msi-20': ('Windows Installer 2.0 redistributable (IExpress + MSI)', PRIVATE / 'msi-redist', 'instmsia.exe', 240),
    # fx-inst-msi: a Windows Installer package opened as Explorer opens it
    # (Msi.Package "Open": msiexec /i), the reused Wine 10.0 MSI engine.
    'msi-python24': ('Windows Installer package (Python 2.4, 2004)', PRIVATE / 'msi-python24', 'python-2.4.msi', 300),
    'vb6-runtime': ('IExpress (VB6 SP6 runtime, advpack INF)', PRIVATE / 'vb6-runtime', 'vbrun60sp6.exe', 240),
    'dx81': ('DirectX 8.1 redistributable (WinZip SE + DXSETUP)', PRIVATE / 'dx81', 'DX81Redist.exe', 300),
    'dx9c': ('DirectX 9.0c redistributable (IExpress + DXSETUP)', PRIVATE / 'dx9c', 'directx_dec2006_redist.exe', 300),
    'is5-pe': ('InstallShield 5.x PE stub (game demo)', WORKLOADS / 'heroes3-demo', 'h3demo.exe', 300),
    'is-ar40': ('InstallShield 5.x self-extracting (Acrobat Reader 4)', PRIVATE / 'ar40', 'ar40por.exe', 300),
    'is-ar505': ('InstallShield 5.5/6 self-extracting (Acrobat Reader 5)', PRIVATE / 'ar505', 'RP505ENU.EXE', 300),
    'is-ar30-32': ('InstallShield 3 32-bit self-extracting (Acrobat Reader 3)', PRIVATE / 'ar30-32', 'AR32E30.EXE', 240),
    'isx2': ('InstallShield Express 2 product setup', PRIVATE / 'isexpress2', 'isx2.exe', 240),
    # fx-inst-ikernel: InstallShield 6 (IKernel.exe local COM server, setup.inx) game demo of 2000.
    'is6-mdk2': ('InstallShield 6 IKernel (game demo)', sample('mdk2-demo'), 'MDK2Demo.exe', 600),
    'iexpress-aoe': ('IExpress + Microsoft game setup (setupenu.dll)', WORKLOADS / 'aoe-trial', 'MSAoE.exe', 300),
    'winzipse-ut': ('WinZip SE + vendor Setup.exe', WORKLOADS / 'ut-demo-348', 'UTDEMO348.EXE', 300),
    'winzipse-rct': ('WinZip SE + vendor Setup.exe', WORKLOADS / 'rct-demo', 'RCTYCOON.EXE', 300),
    'vendor-jazz2': ('Vendor installer (Jazz Jackrabbit 2)', WORKLOADS / 'jazz2-shareware', 'jazz2swf.exe', 240),
    'vendor-ta': ('Vendor installer (Total Annihilation)', WORKLOADS / 'ta-demo', 'Total Annihilation.exe', 240),
    'vise-q3': ('MindVision VISE', WORKLOADS / 'quake3-demo', 'Q3ADemo.exe', 300),
    'blizzard-diablo': ('Blizzard CD setup', WORKLOADS / 'diablo-shareware/extracted', 'SETUP.EXE', 240),
    'blizzard-sc': ('Blizzard CD setup', WORKLOADS / 'starcraft-shareware/extracted', 'SETUP.EXE', 240),
    'is5-ne-worms': ('InstallShield 5 NE stub (Worms CD, fx-wormsauto)', main_tree() / 'legacy/local/worms-cd', 'Install.exe', 0),
    'is3-16': ('InstallShield 3 16-bit self-extracting', PRIVATE / 'ar30-16', 'AR16E30.EXE', 0),
}


# fx-inst-ikernel: self-extractors that open their own file for writing (the
# InstallShield 5.5/6 PackageForTheWeb launcher: "The media is write
# protected" on a read-only medium) are copied to a writable C:\\DOWNLOAD, as
# a user's download folder is, and started from there.
WRITABLE = {'is-ar505'}


def image_kind(path):
    """'PE', 'NE', 'MZ' or '?' from the headers only."""
    with open(path, 'rb') as f:
        dos = f.read(64)
        if dos[:8] == bytes.fromhex('d0cf11e0a1b11ae1') and path.suffix.lower() in ('.msi', '.msp'):
            return 'MSI'  # MS-CFB compound file: a Windows Installer package
        if len(dos) < 64 or dos[:2] != b'MZ':
            return '?'
        f.seek(struct.unpack_from('<I', dos, 60)[0])
        sig = f.read(4)
    return 'PE' if sig == b'PE\0\0' else 'NE' if sig[:2] == b'NE' else 'MZ'


OWN = ('[', 'GAME exit', 'H1', 'adapter', 'FAULT', 'fault', 'REPORT', 'REFUSE')


def own_records(text):
    """CiukiOS's own records, cut before any field that may carry installer text."""
    lines = []
    for line in text.splitlines():
        if line.startswith(OWN):
            lines.append(line.split(' title=')[0].split(' path=')[0].split(' text=')[0][:200])
    return list(dict.fromkeys(lines))


# fx-inst-shellreboot: which shell, restart and system-fact calls an installer
# makes, read from the H1 service trace (every kernel request a confined
# installer sent: FILE paths and actions, registry path/name, PROGMAN and
# SHUTDOWN requests). Only CiukiOS-defined names are kept (registry key
# components of keys opened or created and the Microsoft-defined Uninstall value names, categories,
# counts); no installer text, title or file name.
FILE_REQUEST, REGISTRY_OPEN, REGISTRY_CREATE, REGISTRY_SET = 0x109, 1, 2, 4
SHUTDOWN_REQUEST, PROGMAN_EXECUTE, PROGMAN_REQUEST, PROGMAN_OPEN = 22, 0x140, 0x141, 0x143
FILE_OPEN, FILE_MOVE, FILE_MKDIR, FILE_DISK = 1, 11, 12, 19   # w32_file_action (src/kernel/include/ciuki/w32_core.h)
REGISTRY_AREAS = (('uninstall', 'uninstall'), ('shared_dlls', 'shareddlls'), ('run_once_ex', 'runonceex'),
                  ('run_once', 'runonce'), ('run_services_once', 'runservicesonce'),
                  ('run_services', 'runservices'), ('run', 'run'), ('fonts', 'fonts'),
                  ('app_paths', 'app paths'), ('shell_folders', 'shell folders'))
UNINSTALL_VALUES = ('displayname', 'uninstallstring', 'displayicon')


def shell_facts(trace):
    """Counts of the audited calls in an H1 service trace (list of tuples)."""
    facts = {'disk_queries': 0, 'progman': {'open': 0, 'execute': 0, 'request': 0}, 'shutdown_requests': 0,
             'registry_keys': {}, 'uninstall_values': set(), 'wininit_ini': 0, 'autorun_inf': 0,
             'links': set(), 'start_menu_dirs': set()}
    for event in trace:
        if not event or event[0] != 'reply' or len(event) < 6 or event[3] != 0:
            continue
        operation, detail = event[2], event[5]
        match = re.search(r' op=0x([0-9a-f]+) action=(\d+)', operation)
        path = re.search(r" path='((?:[^'\\]|\\.)*)'", detail)
        if match and int(match.group(1), 16) == FILE_REQUEST:
            action = int(match.group(2))
            named = path.group(1).replace('\\\\', '\\').lower() if path else ''
            if action == FILE_DISK:
                facts['disk_queries'] += 1
            if named.endswith('wininit.ini'):
                facts['wininit_ini'] += 1
            if named.endswith('autorun.inf'):
                facts['autorun_inf'] += 1
            if named.endswith('.lnk') and action in (FILE_OPEN, FILE_MOVE):
                facts['links'].add(named)
            if action == FILE_MKDIR and 'start menu' in named:
                facts['start_menu_dirs'].add(named)
            continue
        match = re.search(r' registry_op=(\d+)', operation)
        if not match:
            continue
        op = int(match.group(1))
        if op == SHUTDOWN_REQUEST:
            facts['shutdown_requests'] += 1
        elif op in (PROGMAN_OPEN, PROGMAN_EXECUTE, PROGMAN_REQUEST):
            facts['progman'][{PROGMAN_OPEN: 'open', PROGMAN_EXECUTE: 'execute', PROGMAN_REQUEST: 'request'}[op]] += 1
        elif op in (REGISTRY_OPEN, REGISTRY_CREATE):
            reg = re.search(r" path='((?:[^'\\]|\\.)*)'", detail)
            parts = reg.group(1).replace('\\\\', '\\').lower().split('\\') if reg else []
            for area, component in REGISTRY_AREAS:
                if component in parts:
                    facts['registry_keys'][area] = facts['registry_keys'].get(area, 0) + 1
                    break
        elif op == REGISTRY_SET:   # a SET carries the key handle, so only the value name is known
            name = re.search(r" name='((?:[^'\\]|\\.)*)'", detail)
            if name and name.group(1).lower() in UNINSTALL_VALUES:
                facts['uninstall_values'].add(name.group(1).lower())
    return {'disk_queries': facts['disk_queries'], 'progman': facts['progman'],
            'shutdown_requests': facts['shutdown_requests'], 'registry_keys': facts['registry_keys'],
            'uninstall_values': sorted(facts['uninstall_values']), 'wininit_ini_requests': facts['wininit_ini'],
            'autorun_inf_requests': facts['autorun_inf'], 'links': len(facts['links']),
            'start_menu_dirs': len(facts['start_menu_dirs'])}


class _Case(unittest.TestCase):
    def runTest(self):  # pragma: no cover - a container for cd_services' addCleanup/skipTest
        pass


ORDER = ('not-run', 'started', 'ui', 'copied', 'completed')
POLL, SCAN = 0.25, 2.0      # seconds between exit checks / between stage evaluations
CAP_FACTOR = 6              # wall-clock cap of an unbounded wait = CAP_FACTOR x the family's seconds
TICKS = os.sysconf('SC_CLK_TCK')


def rank(stage):
    return ORDER.index(stage) if stage in ORDER else 0


def cpu_seconds(process):
    """utime+stime of a host process from /proc (a load-independent measure of progress)."""
    try:
        fields = Path('/proc/%d/stat' % process.pid).read_text().rsplit(')', 1)[1].split()
        return (int(fields[11]) + int(fields[12])) / TICKS
    except (OSError, IndexError, ValueError):
        return 0.0


def program_file_count(service):
    """Files an installer left outside TEMP and the WINDOWS tree (the census stage `copied`)."""
    root = service.root / 'C'
    return sum(1 for p in root.rglob('*') if p.is_file() and 'System' not in p.relative_to(root).parts[:1]
               and 'TEMP' not in p.parts and 'WINDOWS' not in p.parts)


def live_stage(service, test_is5boot):
    """(stage reached so far, progress signature) of a run in flight.

    The stage markers are the ones the final measurement uses (a dialog or GDI
    frame: `ui`; a file outside TEMP/WINDOWS: `copied`; the first process
    exited 0 with every process gone: `completed`), so that a wait can end the
    moment a marker is seen instead of at a wall-clock limit. The signature
    (children, record lines, files, whole CPU seconds) only changes while the
    installer works: a stall is the absence of change, whatever the host load.
    """
    children = list(service.children)
    shown = frames = lines = 0
    for c in children:
        log = test_is5boot.records(c)
        lines += log.count('\n')
        frames += len(re.findall(r'^GAME frame n=\d+ kind=gdi ', log, re.M))
        shown += bool(test_is5boot.dialog_shown(service, c))
    files = program_file_count(service)
    stage = 'started'
    if shown or frames:
        stage = 'ui'
    if files:
        stage = 'copied'
    if children and all(c.process.poll() is not None for c in children) and children[0].process.returncode == 0 and files:
        stage = 'completed'
    cpu = int(sum(cpu_seconds(c.process) for c in children))
    return stage, (len(children), lines, files, cpu)


def wait_for(service, test_is5boot, began, limit, until=None, seconds=None):
    """Wait for the installer; return why it stopped: `exit` (every process ended),
    `marker` (stage `until` reached), `stall` (no progress for `limit` seconds) or `cap`.

    `seconds` is the old fixed deadline (local diagnosis, --seconds=N). Without it
    the wait ends on stage markers: a loaded host only makes the run longer, it
    cannot lower the stage the way a time-limited count did."""
    limit = max(limit, 60)   # a stall needs a minute without progress at least
    last, changed, scanned = None, time.monotonic(), 0.0
    cap = began + (seconds or limit * CAP_FACTOR)
    while True:
        now = time.monotonic()
        if all(c.process.poll() is not None for c in list(service.children)):
            return 'exit'
        if now >= cap:
            return 'cap' if not seconds else 'deadline'
        if seconds is None and now - scanned >= SCAN:
            scanned = now
            stage, signature = live_stage(service, test_is5boot)
            if until and until != 'completed' and rank(stage) >= rank(until):
                return 'marker'
            if signature != last:
                last, changed = signature, now
            elif now - changed >= limit:
                return 'stall'
        time.sleep(POLL)


def run_one(name, seconds=None, options='defaults=4000,60', until=None):
    # Local diagnosis only (CIUKI_CENSUS_OPTIONS): extra H1 game-exec settings.
    options = (options + ' ' + os.environ.get('CIUKI_CENSUS_OPTIONS', '')).strip()
    family, medium, entry, limit = FAMILIES[name]
    result = {'id': name, 'family': family}
    path = medium / entry
    if not path.is_file():
        result['stage'] = 'absent'
        return result
    result['kind'] = image_kind(path)
    if result['kind'] not in ('PE', 'MSI'):
        result['stage'] = 'not-run (%s: Win16/DOS host, see closure)' % result['kind']
        return result
    from . import test_is5boot
    OUT.mkdir(parents=True, exist_ok=True)
    case = _Case()
    scratch = tempfile.TemporaryDirectory(dir=OUT)
    began = time.monotonic()
    try:
        with patch.object(test_is5boot, 'CD', medium), patch.object(test_is5boot, 'OUT', OUT):
            service = test_is5boot.cd_services(case, Path(scratch.name) / 'root', options, (4 << 30, 8 << 30))
            keep = os.environ.get('CIUKI_CENSUS_KEEP')
            if keep:
                # Local diagnosis only: every image a process is started from
                # (an unpacked setup engine is often deleted on exit), for an
                # offline import closure; never copied into tracked files.
                original_start = service.start
                def start(image, command, *args, **kwargs):
                    try:
                        source = test_is5boot.host_services.Session(service, 0, 'C:\\').path(image)
                        folder = Path(keep) / name
                        folder.mkdir(parents=True, exist_ok=True)
                        shutil.copyfile(source, folder / source.name)
                    except OSError:
                        pass
                    return original_start(image, command, *args, **kwargs)
                service.start = start
            if name in WRITABLE:
                folder = service.root / 'C/DOWNLOAD'
                folder.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, folder / entry)
                child = service.start('C:\\DOWNLOAD\\' + entry, '"C:\\DOWNLOAD\\' + entry + '"', 'C:\\DOWNLOAD\\')
            elif result['kind'] == 'MSI':
                # The Msi.Package Open verb (apps/w32srv/msi_defaults.inc): the
                # image stages MSIEXEC.EXE in C:\\WINDOWS\\SYSTEM; so does H1.
                from scripts.win32 import wine_upper
                shutil.copyfile(wine_upper.CACHE / 'pe/msiexec.exe', service.root / 'C/WINDOWS/SYSTEM/msiexec.exe')
                # Script custom actions (types 5/6, 37/38) instantiate the
                # ActiveScript engines the image stages in C:\\WINDOWS\\SYSTEM
                # (scripts/win32/wsh.py; registered by apps/w32srv/wsh_defaults.inc).
                engines = ROOT / 'build/win32/wsh/pe'
                for engine in ('vbscript.dll', 'jscript.dll', 'scrrun.dll'):
                    if (engines / engine).is_file():
                        shutil.copyfile(engines / engine, service.root / 'C/WINDOWS/SYSTEM' / engine)
                child = service.start('C:\\WINDOWS\\SYSTEM\\msiexec.exe',
                                      'C:\\WINDOWS\\SYSTEM\\msiexec.exe /i "D:\\' + entry + '"', 'D:\\')
            else:
                child = service.start('D:\\' + entry, '"D:\\' + entry + '"', 'D:\\')
            result['wait'] = wait_for(service, test_is5boot, began, limit, until, seconds)
            result['seconds'] = round(time.monotonic() - began, 1)
            result['timeout'] = any(c.process.poll() is None for c in list(service.children))
            procs = []
            records = []
            for c in list(service.children):
                log = test_is5boot.records(c)
                base = c.session.image.rsplit('\\', 1)[-1]
                # Only extensions and generic shapes: names may be the vendor's.
                procs.append({'image': re.sub(r'[^.]+(?=\.)', lambda m: m.group(0) if m.group(0).lower() in (
                    'setup', 'install', 'is5boot', '_isdel', 'dxsetup', 'msiexec', 'wextract', 'rundll32', 'regsvr32',
                    '_ins5176', 'ikernel', 'unwise', 'unwise32') else '*', base, count=1),
                    'exit': c.process.returncode, 'dialogs': test_is5boot.dialog_shown(service, c),
                    'frames': len(re.findall(r'^GAME frame n=\d+ kind=gdi ', log, re.M)),
                    'windows': len(set(re.findall(r'^GAME desktop op=78 window=(\d+) ', log, re.M))),
                    'log_lines': len(log.splitlines())})
                records += own_records(log) if not os.environ.get('CIUKI_CENSUS_RAW') else log.splitlines()
            result['processes'] = procs
            result['shell'] = shell_facts(list(service.trace))
            quiet = ('[win32] lookup ', '[win32] play ', '[win32] startup ', '[win32] demand-')
            result['records'] = [r for r in dict.fromkeys(records) if r.startswith(
                ('REFUSE', 'FAULT', 'fault', 'REPORT', '[win32]', 'GAME exit')) and not r.startswith(quiet)][:60]
            if os.environ.get('CIUKI_CENSUS_VERBOSE'):
                result['all_records'] = records
            written = [p for p in (service.root / 'C').rglob('*') if p.is_file()
                       and 'System' not in p.relative_to(service.root / 'C').parts[:1]]
            temp = [p for p in written if 'TEMP' in p.parts]
            # Installed files: anything outside TEMP and the WINDOWS tree (a
            # game may install to C:\\Program Files or its own C:\\GAMES folder).
            program = [p for p in written if 'TEMP' not in p.parts and 'WINDOWS' not in p.parts]
            installed = [p for p in written if 'TEMP' not in p.parts and p.relative_to(service.root / 'C').parts[0]
                         not in ('WINDOWS', 'System', 'Program Files')]
            result['written'] = {'files': len(written), 'bytes': sum(p.stat().st_size for p in written),
                                 'temp_files': len(temp), 'program_files': len(program),
                                 'program_bytes': sum(p.stat().st_size for p in program),
                                 'system_files': len([p for p in written if 'SYSTEM' in p.parts or 'SYSTEM32' in p.parts]),
                                 'links': len([p for p in written if p.suffix.lower() in ('.lnk', '.pif')]),
                                 'other_installed_files': len(installed)}
            keep = os.environ.get('CIUKI_CENSUS_KEEP')
            if keep:
                # Local diagnosis only: the PE images the installer unpacked
                # (for an offline import closure); never copied into tracked files.
                folder = Path(keep) / name
                folder.mkdir(parents=True, exist_ok=True)
                for path in written:
                    if path.suffix.lower() in ('.exe', '.dll', '.tmp', '.ocx', '.e32') and path.stat().st_size > 64:
                        shutil.copyfile(path, folder / path.name)
            hives = sorted((service.root / 'hives').rglob('*'))
            result['hives_bytes'] = sum(p.stat().st_size for p in hives if p.is_file())
            result['dialogs'] = sum(1 for p in procs if p['dialogs'])
            stage = 'started'
            if any(p['dialogs'] or p['frames'] for p in procs):
                stage = 'ui'
            if result['written']['program_files']:
                stage = 'copied'
            if not result['timeout'] and procs and procs[0]['exit'] == 0 and result['written']['program_files']:
                stage = 'completed'
            if result['wait'] == 'marker' and rank(until) > rank(stage):
                stage = until   # the marker was seen live (a file may be gone again by now)
            result['stage'] = stage
    except unittest.SkipTest as skip:
        result['stage'] = 'skipped: %s' % skip
    except Exception as error:  # the census records harness failures, it does not stop
        result['stage'] = 'harness-error'
        result['error'] = repr(error)[:300]
    finally:
        for cleanup in reversed(case._cleanups):
            try:
                cleanup[0](*cleanup[1], **cleanup[2])
            except Exception as error:
                result.setdefault('cleanup', repr(error)[:200])
        case._cleanups.clear()
        scratch.cleanup()
    return result


def main(argv):
    if '--list' in argv:
        for name, (family, medium, entry, _) in FAMILIES.items():
            path = medium / entry
            print('%-16s %-6s %s' % (name, image_kind(path) if path.is_file() else 'absent', family))
        return 0
    names = [a for a in argv if not a.startswith('-')] or list(FAMILIES)
    seconds = next((int(a.split('=', 1)[1]) for a in argv if a.startswith('--seconds=')), None)
    for name in names:
        print(json.dumps(run_one(name, seconds)), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
