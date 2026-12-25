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
    # fx-inst-msi: a Windows Installer package opened as Explorer opens it
    # (Msi.Package "Open": msiexec /i), the reused Wine 10.0 MSI engine.
    'msi-python24': ('Windows Installer package (Python 2.4, 2004)', private('msi-python24'), 'python-2.4.msi', 300),
    'vb6-runtime': ('IExpress (VB6 SP6 runtime, advpack INF)', private('vb6-runtime'), 'vbrun60sp6.exe', 240),
    'dx81': ('DirectX 8.1 redistributable (WinZip SE + DXSETUP)', private('dx81'), 'DX81Redist.exe', 300),
    'dx9c': ('DirectX 9.0c redistributable (IExpress + DXSETUP)', private('dx9c'), 'directx_dec2006_redist.exe', 300),
    'is5-pe': ('InstallShield 5.x PE stub (game demo)', WORKLOADS / 'heroes3-demo', 'h3demo.exe', 300),
    'is-ar40': ('InstallShield 5.x self-extracting (Acrobat Reader 4)', private('ar40'), 'ar40por.exe', 300),
    'is-ar505': ('InstallShield 5.5/6 self-extracting (Acrobat Reader 5)', private('ar505'), 'RP505ENU.EXE', 300),
    'is-ar30-32': ('InstallShield 3 32-bit self-extracting (Acrobat Reader 3)', private('ar30-32'), 'AR32E30.EXE', 240),
    'isx2': ('InstallShield Express 2 product setup', private('isexpress2'), 'isx2.exe', 240),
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
    'setupfactory-5': ('Setup Factory 5 (irsetup)', PRIVATE / 'setupfactory5', 'Suf5010.exe', 300),
    'setupfactory-6': ('Setup Factory 6 (irsetup)', PRIVATE / 'setupfactory6', 'suf6002ev.exe', 300),
    'ghost-studio': ('Ghost Installer Studio demo setup', PRIVATE / 'ghost-studio', 'GIStudioDemo.exe', 300),
    'gentee': ('Gentee installer', PRIVATE / 'gentee-gen', 'Setup Generator.ver.2000.2.6.Multi (eng).exe', 240),
    'is5-ne-worms': ('InstallShield 5 NE stub (Worms CD, fx-wormsauto)', main_tree() / 'legacy/local/worms-cd', 'Install.exe', 0),
    'is3-16': ('InstallShield 3 16-bit self-extracting', private('ar30-16'), 'AR16E30.EXE', 0),
}


# fx-inst-engines: scripted answers per family. The H1 operator takes the default action once a
# window is idle: Enter, or with "answers=" the Nth character instead ('.' keeps Enter, a letter is a
# dialog mnemonic, '!' is Escape, '~' Tab, '_' Space, '^'/'=' Up/Down). A family whose wizard has a
# non-default page (a licence to accept,
# a Cancel default) lists its sequence here; the others run on Enter alone.
# NSIS 2.46 (Modern UI 2): Welcome, Licence, Components, Directory (Enter each), then install and the Finish
# page, whose two checked boxes would start the installed program and a viewer: Space unchecks the focused one,
# Tab moves, Enter presses Finish. (fx-inst-engines round 1)
# fx-redswin32: NSIS 2.46's own script (Examples/makensis.nsi: MUI_FINISHPAGE_RUN "$INSTDIR\NSIS.exe",
# MUI_FINISHPAGE_SHOWREADME ... ShowReleaseNotes) and MUI2 Pages/Finish.nsh check both boxes and focus "Run NSIS";
# Tab stays inside the DS_CONTROL page (WS_EX_CONTROLPARENT, Wine 10.0 dialog.c) and reaches "Show release notes".
# '...._~_.' therefore unchecked both and nothing was started, while the completion test counts the program
# "Run NSIS" starts (`product`): Tab to the release notes, Space unchecks them, Enter keeps "Run NSIS" checked.
ANSWERS = {'nsis-2': '....~_.','nsis-20': '...._.', 'nsis-3': '...._~_.', 'inno-2': '.Y...._.', 'inno-3': '.NA_NNNNI_F',
           'inno-4': '.NA_NNNNIIFFF', 'inno-5': '.NA_NNNNIIFFF', 'winzipse-ut': 'NNNIFF', 'blizzard-sc': 'A.N!!!',
           # fx-gap61 G7: the IExpress extractor's licence page holds a read-only multiline edit with the focus, which keeps
           # Enter on Windows too: the user accepts with the "Yes" button (&Yes)
           'dx9c': 'Y',
           # Ghost Installer's skinned wizard: language, welcome, readme; on the licence page Tab to "Yes, I agree"
           # and Space; then destination, setup type, program group, ready, finish (Enter each).
           'ghost-studio': '...~_..........',
           # Setup Factory 6: Welcome (Enter); on the licence page Tab four times (text, Cancel, Back, text) into the radio
           # group, which starts on the checked "I do not agree", and Up to "I agree" (enables Next); Enter afterwards.
           'setupfactory-6': '.~~~~^'}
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
EXTRA_OPTIONS = {'blizzard-sc': 'click=260,230,600,440', 'blizzard-diablo': 'click=180,42,640,480'}
# The product a setup starts when it ends (image base name, seconds it runs before the census closes it as the user
# would quit it). RollerCoaster Tycoon's setup starts the game, whose reused Wine DPLAYX attaches since fx-inst-engines
# round 3 (it failed in H1 before) and whose animated title menu never lets the idle operator answer: once every setup
# process has ended and the game has run that long, the census ends it and records that it ran ('product').
# Setup Factory 5's last page starts its Builder (OLEDLG qualified and VIC32.DLL's .bss zero-filled in round 3).
# Inno Setup's Finish page ("Launch Inno Setup", checked) starts its IDE, Compil32.exe (round 3: it now stays up; the
# setup's own earlier Compil32 run, which registers the file association, ends by itself).
PRODUCTS = {'winzipse-rct': ('rct.exe', 20), 'setupfactory-5': ('builder.exe', 20),
            'inno-4': ('compil32.exe', 20), 'inno-5': ('compil32.exe', 20)}
UNINSTALL_KEY = 'hklm\\software\\microsoft\\windows\\currentversion\\uninstall\\'


# The uninstaller's own dialogs (a confirmation whose default is Yes, a completion box): Enter unless listed.
# A setup that registers no Uninstall key but installs its own uninstaller (Blizzard's Diablo shareware setup writes
# C:\\WINDOWS\\diabswun.exe and Start menu links, no Add/Remove entry).
# Its uninstaller is reached as the Windows user reaches it: the Start menu shortcut whose name says "uninstall"
# (start_menu_uninstaller), not a path known in advance.
START_MENU_UNINSTALL = {'blizzard-diablo'}
# Gentee registers its UninstallString as a bare path that contains a space (C:\\Program Files\\...\\uninstall.exe).
# The census runs every UninstallString as Add/Remove Programs runs it (apps/desktop/win32_registry.c,
# uninstall_record): CreateProcess(NULL, line), the documented split search, the found image quoted in the child's
# command line (Wine 10.0 get_file_name), so the uninstaller's argv[0] is the whole path.
UNINSTALL_ANSWERS = {'inno-2': 'Y.', 'inno-3': 'Y.', 'inno-4': 'Y.', 'inno-5': 'Y.', 'blizzard-sc': 'U.', 'winzipse-ut': 'NNNFF', 'winzipse-rct': '.yn..', 'gentee': '.'}


# Gentee's uninstaller ends on a custom window ("Uninstallation was successful", the files that were created after the
# install, Delete / Delete All / Close) that takes no keyboard accelerator. fx-inst-engines round 3: nothing is created
# after the install here, so the list is empty and Delete / Delete All are disabled; the user clicks "Close" (the surface
# is 458x325). (Round 2 clicked "Delete All", which then disabled itself while focused and kept the window open.)
UNINSTALL_OPTIONS = {'gentee': 'click=409,299,458,325'}


# Evaluation builds that ask for the password the vendor e-mailed with the download (Setup Factory 6.0.0.2: "Setup
# requires that you enter your evaluation version password"). The password is the owner's private material: when the
# file exists beside the sample, the operator types it ('*', h1_game.c "secret=", never printed) and presses Enter;
# without it the setup stops on that page.
SECRETS = {'setupfactory-6': ('setupfactory6/password.txt', '.~~~~^.*')}


def options_for(name, base='defaults=4000,60', uninstall=False):
    if name in NO_DEFAULTS and not uninstall:
        return ''
    answers = (UNINSTALL_ANSWERS if uninstall else ANSWERS).get(name)
    extra = UNINSTALL_OPTIONS.get(name) if uninstall else EXTRA_OPTIONS.get(name)
    if not uninstall and name in SECRETS and (PRIVATE / SECRETS[name][0]).is_file():
        answers = SECRETS[name][1]
        extra = ((extra + ' ') if extra else '') + 'secret=' + str(PRIVATE / SECRETS[name][0])
    return base + (' answers=' + answers if answers else '') + (' ' + extra if extra else '')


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


def command_image(command, exists=lambda image: True):
    """(image path, command line) from an UninstallString, as CreateProcess(NULL, line) resolves it (Microsoft Learn,
    CreateProcess lpApplicationName NULL; Wine 10.0 dlls/kernelbase/process.c get_file_name): a quoted name as given;
    else the first word, then each longer split at a space, '.exe' appended to a name without an extension, the first
    one `exists` accepts. A name found after a split reaches the child quoted, the rest of the line unchanged."""
    command = command.strip()
    if command.startswith('"'):
        end = command.find('"', 1)
        return (command[1:end], command) if end > 0 else (command.strip('"'), command)
    ends = [i for i, c in enumerate(command) if c in ' \t'] + [len(command)]
    for k, end in enumerate(ends):
        name = command[:end]
        image = name if '.' in re.split(r'[\\/]', name)[-1] else name + '.exe'
        if exists(image):
            return image, (command if k == 0 else '"' + name + '"' + command[end:])
    return command, command


def link_fields(raw):
    """(label, target, arguments, directory, icon) of a CiukiOS shortcut (CIUKLNK3/4: show, icon index, five counted
    UTF-8 strings; tests/host/win32/installers/flow_driver.py link_record), None for anything else."""
    header = 72 if raw[:8] == b'CIUKLNK4' else 40 if raw[:8] == b'CIUKLNK3' else 0
    if not header or len(raw) < header:
        return None
    sizes = struct.unpack_from('<5I', raw, 16)
    if header + sum(sizes) != len(raw):
        return None
    fields, at = [], header
    for size in sizes:
        fields.append(raw[at:at + size].decode('utf-8', 'replace'))
        at += size
    return tuple(fields)


def _size(path):
    """A file's size, 0 when it is gone. After a wait that ended on its deadline, a stall or
    the cap, the installer's processes still run while the result is collected: a file
    listed a moment before (a temporary file of setup.tmp) can be gone by its stat()."""
    try:
        return path.stat().st_size
    except FileNotFoundError:
        return 0


def start_menu_uninstaller(root):
    """The command line of the Start menu shortcut whose file name says "uninstall" (C:\\WINDOWS\\Start Menu,
    the per-user profile menus included), as "target" arguments; None when there is none."""
    for path in sorted((root / 'C').rglob('*.lnk')):
        parts = [p.casefold() for p in path.relative_to(root / 'C').parts]
        if 'start menu' not in parts or 'uninst' not in path.stem.casefold():
            continue
        try:
            fields = link_fields(path.read_bytes())
        except FileNotFoundError:   # gone since the listing (see _size)
            continue
        if fields and fields[1]:
            return '"%s"%s' % (fields[1], ' ' + fields[2] if fields[2] else '')
    return None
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
CAP_MAX = 1800              # ... and never more than half an hour (a hung installer never holds the suite)
PRODUCT_IDLE = 20           # seconds without progress after the setup exited 0: what still runs is the installed product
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


def close_product(service, test_is5boot, product, state):
    """End the launched product (PRODUCTS) once the setup's own processes are gone and it ran long enough."""
    image, run_for = product
    children = list(service.children)
    mine = [c for c in children if c.session.image.rsplit('\\', 1)[-1].lower() == image]
    others = [c for c in children if c not in mine]
    if not mine or any(c.process.poll() is None for c in others):
        return
    now = time.monotonic()
    state.setdefault('since', now)
    if now - state['since'] < run_for:
        return
    state['frames'] = sum(len(re.findall(r'^GAME frame n=\d+ kind=gdi ', test_is5boot.records(c), re.M)) for c in mine)
    state['closed'] = sum(1 for c in mine if c.process.poll() is None)
    for c in mine:
        if c.process.poll() is None:
            c.session.terminating = True
            c.process.kill()
            c.process.wait()


def wait_for(service, test_is5boot, began, limit, until=None, seconds=None, ok=(0,), product=None, state=None):
    """Wait for the installer; return why it stopped: `exit` (every process ended),
    `marker` (stage `until` reached), `product` (the setup exited with a success code and what still runs
    made no progress for PRODUCT_IDLE seconds: the program its last page launched, "Run NSIS"),
    `stall` (no progress for `limit` seconds) or `cap`.

    `seconds` is the old fixed deadline (local diagnosis, --seconds=N). Without it
    the wait ends on stage markers: a loaded host only makes the run longer, it
    cannot lower the stage the way a time-limited count did."""
    limit = max(limit, 60)   # a stall needs a minute without progress at least
    last, changed, scanned, ended = None, time.monotonic(), 0.0, None
    cap = began + (seconds or min(limit * CAP_FACTOR, CAP_MAX))
    while True:
        now = time.monotonic()
        if product:
            close_product(service, test_is5boot, product, state)
        if all(c.process.poll() is not None for c in list(service.children)):
            return 'exit'
        if now >= cap:
            return 'cap' if not seconds else 'deadline'
        if seconds is None and now - scanned >= SCAN:
            scanned = now
            stage, signature = live_stage(service, test_is5boot)
            if until and until != 'completed' and rank(stage) >= rank(until):
                return 'marker'
            children = list(service.children)
            if ended is None and children and children[0].process.poll() in ok:
                ended = now   # the setup's own process ended by itself
            if signature != last:
                last, changed = signature, now
            elif ended is not None and now - max(changed, ended) >= PRODUCT_IDLE:
                return 'product'
            elif now - changed >= limit:
                return 'stall'
        time.sleep(POLL)


def run_one(name, seconds=None, options=None, until=None):
    # Local diagnosis only (CIUKI_CENSUS_OPTIONS): extra H1 game-exec settings.
    options = ((options or options_for(name)) + ' ' + os.environ.get('CIUKI_CENSUS_OPTIONS', '')).strip()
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
            # The image stages the Liberation faces; the font service is on (CIUKI_CENSUS_FONTS=0 turns it off). Without
            # it dialog text has no metrics: the Wise 32-bit setup of Half-Life Uplink stayed on its first page.
            service = test_is5boot.cd_services(case, Path(scratch.name) / 'root', options, (4 << 30, 8 << 30),
                                               fonts=os.environ.get('CIUKI_CENSUS_FONTS', '1') != '0')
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
                child = service.start('D:\\' + entry, '"D:\\' + entry + '"' + COMMAND_SUFFIX.get(name, ''), 'D:\\')
            product = {}
            result['wait'] = wait_for(service, test_is5boot, began, limit, until, seconds, EXIT_OK.get(name, (0,)),
                                      PRODUCTS.get(name), product)
            if name in PRODUCTS:
                result['product'] = {'ran': bool(product.get('frames')), 'frames': product.get('frames', 0),
                                     'closed_by_census': product.get('closed', 0)}
            result['seconds'] = round(time.monotonic() - began, 1)
            if result['wait'] == 'product':
                # The setup ended by itself; the process left is the installed program its last page started (it
                # runs for ever, like a game or a menu). Counted, then ended, so the run reads as the setup's own.
                alive = [c for c in list(service.children) if c.process.poll() is None]
                result.setdefault('product', {})['running'] = len(alive)
                for c in alive:
                    c.process.kill()
                for c in alive:
                    deadline = time.monotonic() + 10
                    while c.process.poll() is None and time.monotonic() < deadline:
                        time.sleep(0.1)
            trace_file = os.environ.get('CIUKI_CENSUS_TRACE')
            if trace_file:
                # Local diagnosis only: every served request of every process
                # (file, registry and object calls with their Win32 error).
                # It names installer paths, so it is never printed or kept.
                with open(trace_file, 'w') as out:
                    for entry in list(service.trace):
                        out.write(' '.join(str(x) for x in entry) + '\n')
            # fx-comclean: poll every child (a list, not a short-circuiting
            # generator), so each exited process is reaped and its exit code is
            # read below. RPCSS never exits; any() stopped at it and the servers
            # started after it read as running (exit None) although they had ended.
            result['timeout'] = any([c.process.poll() is None for c in list(service.children)])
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
            result['shell'] = shell_facts(list(service.trace))
            quiet = ('[win32] lookup ', '[win32] play ', '[win32] startup ', '[win32] demand-')
            result['records'] = [r for r in dict.fromkeys(records) if r.startswith(
                ('REFUSE', 'FAULT', 'fault', 'REPORT', '[win32]', 'GAME exit')) and not r.startswith(quiet)][:60]
            if os.environ.get('CIUKI_CENSUS_VERBOSE'):
                result['all_records'] = records
            # Native programs the setup started (a readme in the native text viewer): counted, names are the image's.
            result['native_launches'] = len(service.native_launches)
            written = [p for p in (service.root / 'C').rglob('*') if p.is_file()
                       and 'System' not in p.relative_to(service.root / 'C').parts[:1]]
            temp = [p for p in written if 'TEMP' in p.parts]
            # Installed files: anything outside TEMP and the WINDOWS tree (a
            # game may install to C:\\Program Files or its own C:\\GAMES folder).
            program = [p for p in written if 'TEMP' not in p.parts and 'WINDOWS' not in p.parts]
            installed = [p for p in written if 'TEMP' not in p.parts and p.relative_to(service.root / 'C').parts[0]
                         not in ('WINDOWS', 'System', 'Program Files')]
            result['written'] = {'files': len(written), 'bytes': sum(_size(p) for p in written),
                                 'temp_files': len(temp), 'program_files': len(program),
                                 'program_bytes': sum(_size(p) for p in program),
                                 'system_files': len([p for p in written if 'SYSTEM' in p.parts or 'SYSTEM32' in p.parts]),
                                 'links': len([p for p in written if p.suffix.lower() in ('.lnk', '.pif')]),
                                 'other_installed_files': len(installed)}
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
                folder = Path(keep) / name
                folder.mkdir(parents=True, exist_ok=True)
                for path in written:
                    if path.suffix.lower() in ('.exe', '.dll', '.tmp', '.ocx', '.e32') and _size(path) > 64:
                        shutil.copyfile(path, folder / path.name)
            result['uninstall_keys'] = len(installed_registry)
            if os.environ.get('CIUKI_CENSUS_VERBOSE'):
                result['uninstall_values'] = {k: sorted(v) for k, v in installed_registry.items()}
            installed_files = result['written']['program_files'] + result['written']['system_files']
            hives = sorted((service.root / 'hives').rglob('*'))
            result['hives_bytes'] = sum(_size(p) for p in hives if p.is_file())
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
            if result['wait'] == 'marker' and rank(until) > rank(stage):
                stage = until   # the marker was seen live (a file may be gone again by now)
            result['stage'] = stage
            menu = start_menu_uninstaller(service.root) if name in START_MENU_UNINSTALL else None
            if name in START_MENU_UNINSTALL:
                result['start_menu_uninstaller'] = menu is not None
            if stage == 'completed' and (installed_registry or menu) and not os.environ.get('CIUKI_CENSUS_NO_UNINSTALL'):
                result['uninstall'] = run_uninstaller(service, test_is5boot,
                    installed_registry or {'-': {'uninstallstring': menu}}, seconds or limit,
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
        # Where it failed (file, line, function of the innermost frames of census.py and its helpers):
        # an OSError's repr does not name its file.
        import traceback
        result['error_at'] = ['%s:%d %s' % (Path(f.filename).name, f.lineno, f.name)
                              for f in traceback.extract_tb(error.__traceback__)[-3:]]
        if getattr(error, 'filename', None):   # its extension only: names may be the vendor's
            result['error_file'] = Path(str(error.filename)).suffix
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
        session = test_is5boot.host_services.Session(service, 0, 'C:\\')
        image, line = command_image(command, lambda candidate: session.path(candidate).is_file())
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
        outcome['key_removed'] = key not in uninstall_entries(service.registry) if key != '-' else None  # '-': no registered key
        # DOS-named children (a self-deleting uninstaller's .BAT): CiukiOS runs them in the DOS agent
        # (src/kernel/proc/win32/process.c, fx-dosfromwin); H1 has no DOS agent, so what they delete stays.
        outcome['dos_launches'] = sum(1 for c in list(service.children) if c.process.pid not in before and
                                      c.session.image.lower().endswith(('.bat', '.com', '.pif')))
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
