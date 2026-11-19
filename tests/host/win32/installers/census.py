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


def private(name):
    """A private sample directory: the main tree's, else this worktree's own legacy/local/installers
    (a lane that sourced a sample keeps it in its worktree until the lead moves it)."""
    for base in (PRIVATE, ROOT / 'legacy/local/installers'):
        if (base / name).is_dir():
            return base / name
    return PRIVATE / name


WORKLOADS = main_tree() / 'build/downloads/win32'

# id: (family, medium directory, entry point relative to it, seconds)
FAMILIES = {
    'inno-2': ('Inno Setup 2.0', private('inno-2'), 'isetup-2.0.19.exe', 240),
    'inno-3': ('Inno Setup 3.0', private('inno-3'), 'isetup-3.0.7.exe', 240),
    'inno-4': ('Inno Setup 4.2', private('inno-4'), 'isetup-4.2.7.exe', 240),
    'inno-5': ('Inno Setup 5.2', private('inno-5'), 'isetup-5.2.3.exe', 240),
    'nsis-20': ('NSIS 2.0', private('nsis-20'), 'nsis20.exe', 240),
    'nsis-2': ('NSIS 2.46', private('nsis-2'), 'nsis-2.46-setup.exe', 240),
    'nsis-3': ('NSIS 3.08', private('nsis-3'), 'nsis-3.08-setup.exe', 240),
    'wise-32': ('Wise Installation System 32-bit', private('wise-python22'), 'Python-2.2.exe', 480),
    'wise-uplink': ('Wise Installation System 32-bit (game)', WORKLOADS / 'half-life-uplink', 'hluplink.exe', 300),
    'msi-20': ('Windows Installer 2.0 redistributable (IExpress + MSI)', private('msi-redist'), 'instmsia.exe', 240),
    'vb6-runtime': ('IExpress (VB6 SP6 runtime, advpack INF)', private('vb6-runtime'), 'vbrun60sp6.exe', 240),
    'dx81': ('DirectX 8.1 redistributable (WinZip SE + DXSETUP)', private('dx81'), 'DX81Redist.exe', 300),
    'dx9c': ('DirectX 9.0c redistributable (IExpress + DXSETUP)', private('dx9c'), 'directx_dec2006_redist.exe', 300),
    'is5-pe': ('InstallShield 5.x PE stub (game demo)', WORKLOADS / 'heroes3-demo', 'h3demo.exe', 300),
    'is-ar40': ('InstallShield 5.x self-extracting (Acrobat Reader 4)', private('ar40'), 'ar40por.exe', 300),
    'is-ar505': ('InstallShield 5.5/6 self-extracting (Acrobat Reader 5)', private('ar505'), 'RP505ENU.EXE', 300),
    'is-ar30-32': ('InstallShield 3 32-bit self-extracting (Acrobat Reader 3)', private('ar30-32'), 'AR32E30.EXE', 240),
    'isx2': ('InstallShield Express 2 product setup', private('isexpress2'), 'isx2.exe', 240),
    'iexpress-aoe': ('IExpress + Microsoft game setup (setupenu.dll)', WORKLOADS / 'aoe-trial', 'MSAoE.exe', 300),
    'winzipse-ut': ('WinZip SE + vendor Setup.exe', WORKLOADS / 'ut-demo-348', 'UTDEMO348.EXE', 300),
    'winzipse-rct': ('WinZip SE + vendor Setup.exe', WORKLOADS / 'rct-demo', 'RCTYCOON.EXE', 300),
    'vendor-jazz2': ('Vendor installer (Jazz Jackrabbit 2)', WORKLOADS / 'jazz2-shareware', 'jazz2swf.exe', 240),
    'vendor-ta': ('Vendor installer (Total Annihilation)', WORKLOADS / 'ta-demo', 'Total Annihilation.exe', 240),
    'vise-q3': ('MindVision VISE', WORKLOADS / 'quake3-demo', 'Q3ADemo.exe', 300),
    'blizzard-diablo': ('Blizzard CD setup', WORKLOADS / 'diablo-shareware/extracted', 'SETUP.EXE', 240),
    'blizzard-sc': ('Blizzard CD setup', WORKLOADS / 'starcraft-shareware/extracted', 'SETUP.EXE', 240),
    'is5-ne-worms': ('InstallShield 5 NE stub (Worms CD, fx-wormsauto)', main_tree() / 'legacy/local/worms-cd', 'Install.exe', 0),
    'is3-16': ('InstallShield 3 16-bit self-extracting', private('ar30-16'), 'AR16E30.EXE', 0),
}


# fx-inst-engines: scripted answers per family. The H1 operator takes the default action once a
# window is idle: Enter, or with "answers=" the Nth character instead ('.' keeps Enter, a letter is a
# dialog mnemonic, '!' is Escape). A family whose wizard has a non-default page (a licence to accept,
# a Cancel default) lists its sequence here; the others run on Enter alone.
# NSIS 2.46 (Modern UI 2): Welcome, Licence, Components, Directory (Enter each), then the install and the Finish
# page, whose two checked boxes ("Run NSIS", "Show release notes") would start the installed program and a viewer:
# Space unchecks the focused one, Tab moves, Enter presses Finish.
ANSWERS = {'inno-4': '.NA_NNNNII_FF', 'inno-5': '.NA_NNNNII_FF', 'winzipse-ut': 'NNNIFF', 'blizzard-sc': 'A.N!!!',
           'nsis-2': '...._~_.', 'nsis-20': '...._.', 'nsis-3': '...._~_.', 'inno-2': '.Y...._.', 'inno-3': '.NA_NNNNI_F'}
# Exit codes that mean success for a family. Total Annihilation's Cavedog setup is an MFC dialog program whose
# WinMain returns CWinApp::m_msgCur.wParam, the last message the dialog loop pumped: after the operator's Enter
# that is the key-up of VK_RETURN, 13 (0x0d); a mouse click on OK would leave another value. The census
# measures the install (files), not that stale value (AfxWinMain / CWinApp::ExitInstance, MFC 4 source).
EXIT_OK = {'vendor-ta': (0, 13)}
# MindVision VISE wizard pages are windows created without a title, its progress window and message boxes
# have one: the h1_game installer driver (command-line "+set ciuki_installer ...", cut off before the
# program sees it) presses Enter on an untitled page idle for 4 s, 'y' on the licence page. The generic
# Enter-on-anything driver would also press the default (Cancel-like) button of VISE's message boxes
# (fx-q3vise, tests/host/win32/installers/test_quake3.py).
COMMAND_SUFFIX = {'vise-q3': ' +set ciuki_installer 4000 +set ciuki_installer_max 12 '
                             '+set ciuki_installer_keys .y +set ciuki_installer_untitled 1'}
NO_DEFAULTS = {'vise-q3'}
# Extra H1 options per family: "click=X,Y,W,H" clicks once at (X,Y) of the focused W x H window when idle (a
# Blizzard Storm menu has no default item for Enter).
EXTRA_OPTIONS = {'blizzard-sc': 'click=260,230,600,440'}
UNINSTALL_KEY = 'hklm\\software\\microsoft\\windows\\currentversion\\uninstall\\'


# The uninstaller's own dialogs (a confirmation whose default is Yes, a completion box): Enter unless listed.
UNINSTALL_ANSWERS = {'inno-2': 'Y.', 'inno-3': 'Y.', 'inno-4': 'Y.', 'inno-5': 'Y.', 'blizzard-sc': 'U.', 'winzipse-ut': 'NNNFF'}


def options_for(name, base='defaults=4000,60', uninstall=False):
    if name in NO_DEFAULTS and not uninstall:
        return ''
    answers = (UNINSTALL_ANSWERS if uninstall else ANSWERS).get(name)
    return base + (' answers=' + answers if answers else '') + (' ' + EXTRA_OPTIONS[name] if name in EXTRA_OPTIONS and not uninstall else '')


def uninstall_entries(registry):
    """{key: {value name: text}} of the Uninstall subkeys of the logical registry (names are the vendor's)."""
    try:
        snapshot = registry.snapshot()
    except RuntimeError:  # bounded snapshot: the census records the facts it has
        return {}
    found = {}
    for key, value in snapshot.items():
        if not key.startswith(UNINSTALL_KEY):
            continue
        rest = key[len(UNINSTALL_KEY):]
        sub, _, name = rest.partition('@')
        if '\\' in sub or not sub:
            continue
        entry = found.setdefault(sub, {})
        if name and value != 'key':
            raw = bytes.fromhex(value[1])
            # REG_SZ as the service stores it: UTF-16LE from the wire tests, else the ANSI bytes.
            entry[name] = (raw.decode('utf-16le', 'replace') if len(raw) > 1 and raw[1] == 0
                           else raw.decode('latin-1')).split('\0')[0]
    return found


def command_image(command):
    """(image path, command line) from an UninstallString: quoted or bare path, rest are its arguments."""
    command = command.strip()
    if command.startswith('"'):
        end = command.find('"', 1)
        return (command[1:end], command) if end > 0 else (command.strip('"'), command)
    lower = command.lower()
    end = lower.find('.exe')
    return (command[:end + 4], command) if end > 0 else (command, command)


def image_kind(path):
    """'PE', 'NE', 'MZ' or '?' from the headers only."""
    with open(path, 'rb') as f:
        dos = f.read(64)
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


class _Case(unittest.TestCase):
    def runTest(self):  # pragma: no cover - a container for cd_services' addCleanup/skipTest
        pass


def run_one(name, seconds=None, options=None):
    # Local diagnosis only (CIUKI_CENSUS_OPTIONS): extra H1 game-exec settings.
    options = ((options or options_for(name)) + ' ' + os.environ.get('CIUKI_CENSUS_OPTIONS', '')).strip()
    family, medium, entry, limit = FAMILIES[name]
    result = {'id': name, 'family': family}
    path = medium / entry
    if not path.is_file():
        result['stage'] = 'absent'
        return result
    result['kind'] = image_kind(path)
    if result['kind'] != 'PE':
        result['stage'] = 'not-run (%s: Win16/DOS host, see closure)' % result['kind']
        return result
    from . import test_is5boot
    OUT.mkdir(parents=True, exist_ok=True)
    case = _Case()
    scratch = tempfile.TemporaryDirectory(dir=OUT)
    began = time.monotonic()
    try:
        with patch.object(test_is5boot, 'CD', medium), patch.object(test_is5boot, 'OUT', OUT):
            # The image stages the Liberation faces; the font service is on (CIUKI_CENSUS_FONTS=0 turns it off). Without
            # it dialog text has no metrics: the Wise 32-bit setup of Half-Life Uplink stayed on its first page.
            service = test_is5boot.cd_services(case, Path(scratch.name) / 'root', options, (4 << 30, 8 << 30),
                                               fonts=os.environ.get('CIUKI_CENSUS_FONTS', '1') != '0')
            keep = os.environ.get('CIUKI_CENSUS_KEEP')
            if keep:
                # Local diagnosis only: every image a process is started from
                # (an unpacked setup engine is often deleted on exit), for an
                # offline import closure; never copied into tracked files.
                import shutil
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
            child = service.start('D:\\' + entry, '"D:\\' + entry + '"' + COMMAND_SUFFIX.get(name, ''), 'D:\\')
            deadline = began + (seconds or limit)
            while time.monotonic() < deadline:
                if all(c.process.poll() is not None for c in list(service.children)):
                    break
                time.sleep(0.25)
            result['seconds'] = round(time.monotonic() - began, 1)
            trace_file = os.environ.get('CIUKI_CENSUS_TRACE')
            if trace_file:
                # Local diagnosis only: every served request of every process
                # (file, registry and object calls with their Win32 error).
                # It names installer paths, so it is never printed or kept.
                with open(trace_file, 'w') as out:
                    for entry in list(service.trace):
                        out.write(' '.join(str(x) for x in entry) + '\n')
            result['timeout'] = any(c.process.poll() is None for c in list(service.children))
            installed_registry = uninstall_entries(service.registry)
            if os.environ.get('CIUKI_CENSUS_REGDUMP'):
                # Local diagnosis only: registry create/set/delete requests with their access masks.
                import struct as _s
                for raw in list(service.registry.trace):
                    f = _s.unpack_from('<10I', raw)
                    print('REG op=%d key=0x%x type=%d access=0x%x path=%r' % (
                        f[1], f[2], f[4], f[5], raw[40:40 + f[7]].rstrip(b'\0')[:90]), file=sys.stderr)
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
            result['written'] = {'files': len(written), 'bytes': sum(p.stat().st_size for p in written),
                                 'temp_files': len(temp), 'program_files': len(program),
                                 'program_bytes': sum(p.stat().st_size for p in program),
                                 'system_files': len([p for p in written if 'SYSTEM' in p.parts or 'SYSTEM32' in p.parts]),
                                 'links': len([p for p in written if p.suffix.lower() in ('.lnk', '.pif')])}
            for name_ in filter(None, os.environ.get('CIUKI_CENSUS_CAT', '').split(',')):
                # Local diagnosis only: print a small file a probe program wrote under C: (relative path).
                target = service.root / 'C' / name_
                if target.is_file():
                    print('CAT', name_, target.read_bytes()[:2000].decode('latin-1'), file=sys.stderr)
            if os.environ.get('CIUKI_CENSUS_VERBOSE'):
                from collections import Counter
                result['written_dirs'] = dict(Counter('/'.join(p.relative_to(service.root / 'C').parts[:3]) for p in written
                                                      if 'TEMP' not in p.parts))
            keep = os.environ.get('CIUKI_CENSUS_KEEP')
            if keep:
                # Local diagnosis only: the PE images the installer unpacked
                # (for an offline import closure); never copied into tracked files.
                import shutil
                folder = Path(keep) / name
                folder.mkdir(parents=True, exist_ok=True)
                for path in written:
                    if path.suffix.lower() in ('.exe', '.dll', '.tmp', '.ocx', '.e32') and path.stat().st_size > 64:
                        shutil.copyfile(path, folder / path.name)
            result['uninstall_keys'] = len(installed_registry)
            if os.environ.get('CIUKI_CENSUS_VERBOSE'):
                result['uninstall_values'] = {k: sorted(v) for k, v in installed_registry.items()}
            installed_files = result['written']['program_files'] + result['written']['system_files']
            hives = sorted((service.root / 'hives').rglob('*'))
            result['hives_bytes'] = sum(p.stat().st_size for p in hives if p.is_file())
            result['dialogs'] = sum(1 for p in procs if p['dialogs'])
            stage = 'started'
            if any(p['dialogs'] or p['frames'] for p in procs):
                stage = 'ui'
            if result['written']['program_files']:
                stage = 'copied'
            # Completed: the setup process ended by itself with exit 0 and left files outside TEMP
            # (its own folder, or the system folder for a runtime redistributable).
            if not result['timeout'] and procs and procs[0]['exit'] in EXIT_OK.get(name, (0,)) and installed_files:
                stage = 'completed'
            result['stage'] = stage
            if stage == 'completed' and installed_registry and not os.environ.get('CIUKI_CENSUS_NO_UNINSTALL'):
                result['uninstall'] = run_uninstaller(service, test_is5boot, installed_registry, seconds or limit,
                    (options_for(name, uninstall=True) + ' ' + os.environ.get('CIUKI_CENSUS_OPTIONS', '') + ' ' +
                     os.environ.get('CIUKI_CENSUS_UNOPTIONS', '')).strip())
                result['uninstall']['files_before'] = installed_files
                after = [p for p in (service.root / 'C').rglob('*') if p.is_file()
                         and 'System' not in p.relative_to(service.root / 'C').parts[:1]
                         and 'TEMP' not in p.parts and 'WINDOWS' not in p.parts]
                result['uninstall']['program_files_after'] = len(after)
                trace_file = os.environ.get('CIUKI_CENSUS_TRACE')
                if trace_file:  # the same local dump again, now with the uninstaller's requests
                    with open(trace_file, 'w') as out:
                        for entry in list(service.trace):
                            out.write(' '.join(str(x) for x in entry) + '\n')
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


def run_uninstaller(service, test_is5boot, entries, seconds, options):
    """Run the first UninstallString the install registered, with the family's answers, in the same tree."""
    outcome = {'ran': False}
    for key, values in entries.items():
        # the logical snapshot case-folds value names
        command = values.get('uninstallstring') or values.get('quietuninstallstring')
        if not command:
            continue
        image, line = command_image(command)
        before = {c.process.pid for c in list(service.children)}
        # the harness options are fixed when the services are created: swap them for the uninstaller's answers
        original = service.start_adapter
        def start_adapter(arguments, label, *rest, **more):
            # (the install of a family without defaults, VISE, started with three arguments)
            arguments = [*arguments[:3], *([options] if options else [])]
            return original(arguments, label, *rest, **more)
        service.start_adapter = start_adapter
        try:
            child = service.start(image, line, image.rsplit('\\', 1)[0] + '\\' if '\\' in image else 'C:\\')
        except (OSError, ValueError) as error:
            outcome['start_error'] = type(error).__name__ + ': ' + str(error)[:120]
            continue
        deadline = time.monotonic() + seconds
        # (kept patched until the uninstaller's own children are done)
        while time.monotonic() < deadline:
            if all(c.process.poll() is not None for c in list(service.children)):
                break
            time.sleep(0.25)
        outcome.update(ran=True, timeout=any(c.process.poll() is None for c in list(service.children)),
                       exit=child.process.poll(), spawned=len({c.process.pid for c in list(service.children)} - before))
        outcome['key_removed'] = key not in uninstall_entries(service.registry)
        # what the operator did in the uninstaller's processes (counts only)
        logs = [test_is5boot.records(c) for c in list(service.children) if c.process.pid not in before]
        outcome['presses'] = sum(len(re.findall(r'^GAME default n=', log, re.M)) for log in logs)
        outcome['windows'] = sum(len(set(re.findall(r'^GAME desktop op=2 window=(\d+) generation=(\d+)', log, re.M))) for log in logs)
        outcome['processes'] = [{'exit': c.process.poll(), 'log_lines': len(test_is5boot.records(c).splitlines()),
                                 'presses': len(re.findall(r'^GAME default n=', test_is5boot.records(c), re.M))}
                                for c in list(service.children) if c.process.pid not in before]
        # CiukiOS's own refusals and faults in the uninstaller's processes (never installer text)
        outcome['records'] = [r for log in logs for r in own_records(log)
                              if r.startswith(('REFUSE', 'FAULT', 'fault', 'REPORT', '[win32] load', '[win32] lookup-miss'))][:12]
        if os.environ.get('CIUKI_CENSUS_VERBOSE'):
            outcome['log'] = [line[:140] for log in logs for line in log.splitlines()
                              if line.startswith(('GAME default', 'GAME desktop op=2 ', 'GAME desktop op=5 ', 'GAME desktop op=71', 'GAME installer', 'GAME thread', 'GAME apicall', 'GAME apiresult', 'GAME api-count'))][:400]
        break
    return outcome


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
