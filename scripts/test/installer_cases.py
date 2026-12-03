#!/usr/bin/env python3
"""fx-inst-acceptance: tests/suites/acc-installers.json, generated.

One acceptance case per installer family (owner requirement 2026-11-18: every
1996-2004 game installer family completes; upd12 ships only with all of them
`completed`). The suite is run on qemu-t23 by

    scripts/test/acceptance.sh --suite acc-installers [--case acc-installer-<family>]

and its one-page summary lists every case with its checks `started`, `ui`,
`copied`, `completed` (the census stages of
tests/host/win32/installers/census.py) and the line `installer stage:` with the
highest one reached. A stage at or below the family's floor in
tests/host/win32/installers/census_stages.json is a required check (a failure
blocks); a stage above it is recorded with `known_failure` naming the lane that
advances it (docs/directives/fx-inst-*.md), so a lane that lands makes the case
pass further without editing the suite, and the floor then moves forward in the
JSON (the generator re-emits the suite from it).

Two kinds of case:

* authored (`media.content` "installers", scripts/test/iso_fixtures.py): the
  families whose engine is free to build (NSIS 2.51, a CAB self-extractor, an
  advpack INF chain, a Windows Installer package authored by the case); their
  bytes are reproducible, they carry no commercial payload and the host twin
  (test_installer_media.py) runs the same programs on H1;
* local-only (`media.content` "local"): lawful downloads in
  legacy/local/installers/<id>, the f5-17A workloads in build/downloads/win32 and
  the owner's media, mastered as a read-only Joliet CD in the run directory.
  The case is a `pending` declaration naming the entry program, so a machine
  without the media records `not_run` (never a pass) and the lead's run lists it.
  Nothing from those media is copied into tracked files, the image or a release.

Regenerate: python3 -B scripts/test/installer_cases.py --write
Check:      python3 -B scripts/test/installer_cases.py --check
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SUITE = ROOT / 'tests/suites/acc-installers.json'
STAGES = ROOT / 'tests/host/win32/installers/census_stages.json'
ORDER = ('not-run', 'started', 'ui', 'copied', 'completed')
DIRECTIVE = 'fx-inst-acceptance'

# The authored expectations the host twin measured on H1 (test_installer_media.py).
NSIS_PAYLOAD = {'size': 68, 'sha256': '2586d092b4e52012ad383f7cacfbeca5e6e56f3bb8c6bcd0b6ce94d302416840'}
CHILD = {'size': 2560, 'sha256': 'a96b3d802c50201060e5ee9bdfe467d8484e51aa9237c3d5683ffdf15d5a75f7'}
NSIS_UNINSTALLER = {'size': 37879, 'sha256': '77d13cf176db9e4639998df48119c1e2488f5e980e42c24a058fd0512bf00287'}

FOCUS = r'^\[user \d+\] \[desktop\] focus pid=\d+ '
# An application window (internal=0) other than Files has the keyboard. fx-endsession round 2: the wizard
# also names its processes (`programs`: the installer and what was started after it), so this alone never
# sends a key to the Welcome window or another program that holds the focus.
PRESS = r'^\[user \d+\] \[desktop\] focus pid=[1-9]\d* window=\d+ titled=\d internal=0 app=(?!files$)\S*$'
# The step whose first serial line starts the installer's process family (start_step).
FAMILY = 'installer-start'
CLOSE = r'^\[user \d+\] \[desktop\] focus pid=\d+ window=\d+ titled=1 internal=0 app=files$'
REFUSED = r'^\[win32\] refuse (?:missing-dll|missing-export|invalid-image) pid=\d+ '
WINDOW = r'^\[user \d+\] \[desktop\] window pid=[1-9]\d* window=\d+ owner=\d+ modal=\d state=shown '
# The desktop's focus record names an internal window by its kind: apps/desktop/shell.h
# DESK_INTERNAL_AUTOPLAY (input.c focus_record internal=).
AUTOPLAY_INTERNAL = 6


def rank(stage):
    return ORDER.index(stage) if stage in ORDER else 0


def known(floor, stage, lanes):
    """required + known_failure of a check at `stage` for a family with `floor`."""
    if rank(stage) <= rank(floor):
        return {}
    return {'required': False, 'known_failure': {'directive': lanes[0] if lanes else DIRECTIVE}}


def boot_steps():
    return [{'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 15}]


def insert_steps(media):
    return [
        {'name': 'media-insert', 'check': 'media', 'settle': 3, 'actions': [{'media': {'insert': media}}],
         'note': 'QMP blockdev-change-medium of the generated installer CD'},
        {'name': 'media-mount', 'check': 'media', 'timeout': 240,
         'wait': r'^\[storage\] optical slot=\d+ drive=(?P<cd>D) mode=ro generation=\d+ result=\d+ reason=mounted$'},
        {'name': 'media-autoplay', 'check': 'media', 'required': False, 'timeout': 60,
         'wait': r'^\[user \d+\] \[desktop\] autoplay probe drive=D entries=\d+ ',
         'note': 'AutoPlay offers the folder (or an AUTORUN.INF open= program)'},
        # fx-idlework: the logon Welcome window holds the focus when the CD arrives, so
        # the prompt opens behind it (fx-welcomefocus) and an Esc would reach Welcome
        # (acc-installers inno2/inno3, 2026-11-20). The user brings the prompt forward
        # first: the switcher's next entry is the prompt, the window shown below the
        # active one (Alt+Tab, most recently active first). A prompt that took the
        # focus itself is already in front.
        {'name': 'autoplay-front', 'check': 'media', 'required': False, 'timeout': 5,
         'wait': r'^\[user \d+\] \[desktop\] focus pid=0 window=\d+ titled=\d internal=%d app=' % AUTOPLAY_INTERNAL,
         'fallback': {'actions': [{'keys': 'alt+tab'}], 'timeout': 10, 'counts_as': 'pass'},
         'note': 'the AutoPlay prompt holds the focus (brought forward with Alt+Tab when it opened behind Welcome)'},
        {'name': 'autoplay-close', 'check': 'media', 'required': False, 'settle': 1, 'actions': [{'keys': 'esc'}],
         'note': 'Esc closes the prompt so that the Run line below starts the installer as a user does'},
    ]


def run_steps(command):
    return [
        # fx-idlework2: Run's focused edit blinks its caret (530 ms), so a plain stable 1.5 s
        # ended only at the timeout; small changes do not restart the interval.
        {'name': 'run-open', 'check': 'started', 'actions': [{'keys': 'meta_l+r'}],
         'screen_settle': {'changed': True, 'stable': 1.5, 'timeout': 30, 'small_px': 16384}, 'note': 'Win+R opens Run'},
        {'name': 'run-type', 'check': 'started', 'actions': [{'text': command}, {'keys': 'ret'}]},
    ]


def record_path(path):
    """The spelling of a path in the kernel's protected `[win32] start` record.

    docs/design/execution-abi.md ("Title paths retain drive/separators;
    nonidentifier bytes are escaped as underscores") and its writer,
    src/kernel/proc/win32/diagnostics.c diag_path: every byte other than
    A-Z a-z 0-9 . _ - / \\ : is written as `_`, so `Total Annihilation.exe`
    is recorded as `Total_Annihilation.exe` (fx-instwin32: the case waited 300 s
    for a spelling with the space, which the record never has)."""
    keep = b'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-/\\:'
    return ''.join(chr(b) if b in keep else '_' for b in path.encode('utf-8'))


def start_step(entry, since=None):
    name = re.escape(record_path(entry))
    return {'name': 'installer-start', 'check': 'started', 'timeout': 300,
            'wait': r'^\[win32\] start pid=(?P<inst>\d+) exe=[^\n]*?(?i:%s) ' % name,
            'fail': [r'^\[user \d+\] \[desktop\] message icon=error ', r'^\[user \d+\] \[launch\] name='],
            'note': 'the first process of the installer; the check `started` of the census'}


def leftover_steps():
    """fx-endsession round 2 (lead decision 2026-11-26): before Shut Down the case closes the programs the installer
    started and left open, as a user does. Windows 98 cancels the shutdown when one of them answers FALSE to
    WM_QUERYENDSESSION (Inno Setup 5's compiler IDE does while its Welcome dialog is open: acc-installer-inno5 on
    image e7c7f2c2, docs/validation/fx-endsession.md), so the open program is the case's to close, never the
    shutdown check's to tolerate. Runner step `close_programs` (scripts/test/acceptance.py): the Win32 processes
    started since the installer, their windows brought forward and closed with Alt+F4 until each process exits;
    processes that never show a window are left to the end of session. The step is recorded but not required: a
    program that could not be closed is judged by the required shutdown steps that follow, which are unchanged."""
    return [
        {'name': 'installer-leftovers', 'check': 'shutdown', 'timeout': 240, 'required': False,
         'close_programs': {'since': FAMILY, 'keys': ['alt+f4'], 'idle': 3, 'max': 8, 'quiet': 3, 'grace': 20},
         'note': 'close what the installer left open (a launched program, a readme viewer), as a user does before Shut Down'}]


def shutdown_steps():
    return [
        *leftover_steps(),
        {'name': 'sd-shutdown', 'check': 'shutdown', 'arm': 'shutdown', 'settle': 5,
         'actions': [{'keys': ['esc', 'esc', 'ctrl+esc', 'u'], 'pause': 1.0}, {'sleep': 2}, {'keys': 's', 'pause': 1.0}, {'keys': 'ret'}],
         'note': 'Start > Shut Down... > Shut down (S) > Enter: everything reaches the disk before the overlay is read'},
        {'name': 'sd-power', 'check': 'shutdown', 'timeout': 240,
         'wait': [r'^\[power\] power off requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                  r'^\[storage\] completion drive=C kind=durable result=0 ',
                  r'^\[power\] stage=(?:(?:acpi|apm)-off state=quiescent$|acpi-s5-off )'],
         'fail': [r'^\[power\] no qualified soft-off provider', r'^\[power\] native quiesce failed']},
        {'name': 'sd-off', 'check': 'shutdown', 'wait_event': 'SHUTDOWN', 'timeout': 120},
    ]


def wizard(max_presses=40):
    # fx-instwin32: a copy phase shows a progress window whose bar is a small change, so the wizard pressed Enter on
    # it every focus_stable (12 s) and Python 2.2's 2,182 files (acc-installer-wise32) used 32 of the 40 presses
    # before the final page. small_backoff spaces the presses a window does not answer: 12, 12, 12, 24, 48, 96 and
    # then 192 s apart, so a progress window that lasts the whole 1200 guest seconds of the step (3,000 host seconds
    # at the 0.4 guest/host rate of that run) takes 21 presses and the pages before it keep theirs. The number of
    # presses and the awaited exit record stay as they were.
    # fx-endsession round 2: `programs` limits Enter to windows of the installer's own processes.
    return {'focus': FOCUS, 'programs': FAMILY, 'press_when': PRESS, 'keys': ['ret'], 'then': 'ret', 'idle': 4, 'max': max_presses,
            'close_when': CLOSE, 'close_keys': ['alt+f4'], 'max_closes': 3, 'start_after': 3, 'small_backoff': 16}


def completed_step(floor, lanes, timeout=1200, with_wizard=True):
    step = {'name': 'installer-exit', 'check': 'completed', 'timeout': timeout,
            'wait': r'^\[win32\] exit pid=<<inst>> code=00000000 reason=normal ',
            'fail': [r'^\[win32\] exit pid=<<inst>> code=(?!00000000 )', r'^\[win32\] crash pid=<<inst>> '],
            'note': 'the installer process ends with exit code 0 (the check `completed`; the files it installed are the check `copied`)',
            **known(floor, 'completed', lanes)}
    if with_wizard:
        step['wizard'] = wizard()
    return step


def local_case(name, family):
    floor, lanes = family['floor'], family['advances']
    entry = family['entry']
    source = family['source']
    ui = {'name': 'installer-ui', 'check': 'ui', 'timeout': 180, 'wait': WINDOW,
          'note': 'a window of the installer is shown (the check `ui`)', **known(floor, 'ui', lanes)}
    refusal = {'name': 'no-refusal', 'check': 'started', 'from': 'installer-start', 'to': 'end', 'max': 0, 'pattern': REFUSED,
               'note': 'no missing DLL, missing export or invalid image during the install (the system surface the lanes added)',
               **({} if rank(floor) >= rank('ui') else {'required': False, 'known_failure': {'directive': lanes[0] if lanes else DIRECTIVE}})}
    disk = {'check': 'copied', 'menu_links': False, 'installed': {'min_files': 1},
            **({} if rank(floor) >= rank('copied') else {'required': False})}
    # These redistributables finish successfully without a wizard. MSI 2.0
    # is already present; VB6 installs into SYSTEM, which the ordinary
    # application-file count deliberately excludes.
    has_ui = name not in ('msi-20', 'vb6-runtime')
    if name == 'msi-20':
        disk = {'check': 'available', 'menu_links': False,
                'registry_present': [r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Installer$']}
    elif name == 'vb6-runtime':
        disk = {'check': 'copied', 'menu_links': False,
                'files': [{'path': 'C:\\WINDOWS\\SYSTEM\\' + dll} for dll in
                          ('ASYCFILT.DLL', 'COMCAT.DLL', 'MSVBVM60.DLL', 'OLEAUT32.DLL', 'OLEPRO32.DLL')],
                'registry_present': [r'^HKLM\\Software\\Classes\\CLSID\\\{D5DE8D20-5BB8-11D1-A1E3-00A0C90F2731\}$']}
    license_steps = []
    if name == 'gentee':
        license_steps = [
            {'name': 'installer-license', 'check': 'ui', 'timeout': 180,
             'wait': r'^\[user \d+\] \[desktop\] window pid=<<inst>> window=\d+ owner=[1-9]\d* modal=1 state=shown title=Installing_Setup_Generator$',
             'note': 'the licence page, after the nonmodal installer background'},
            {'name': 'installer-license-accept', 'check': 'ui', 'settle': 2,
             'actions': [{'sleep': 2}, {'keys': 'spc'}],
             'note': 'the focused I agree checkbox (candidate-B screen); Space enables Next'},
        ]
    elif name in ('inno-2', 'inno-3', 'inno-4', 'inno-5'):
        old = name == 'inno-2'
        license_steps = [
            {'name': 'installer-license', 'check': 'ui', 'timeout': 180,
             'wait': r'^\[win32\] window pid=\d+ hwnd=[0-9a-f]+ event=show title="%s" class=' %
                     ('License' if old else r'I &accept the agreement'),
             'wizard': wizard(), 'note': 'reach the license page through the ordinary wizard'},
            {'name': 'installer-license-accept', 'check': 'ui', 'settle': 2,
             'actions': [{'sleep': 2}, {'keys': 'alt+y' if old else 'alt+a'}],
             'note': 'choose Yes (Inno 2) or I accept the agreement (Inno 3/4/5), as shown by the saved screen'},
        ]
    completed = completed_step(floor, lanes)
    if name == 'vendor-ta':
        # fx-instwin32 round 2: the keyboard-driven Windows 98 run returns
        # VK_RETURN, not zero. Require that precise normal exit, not an xfail.
        completed.update(
            wait=r'^\[win32\] exit pid=<<inst>> code=0000000d reason=normal ',
            fail=[r'^\[win32\] exit pid=<<inst>> code=(?!0000000d )', r'^\[win32\] crash pid=<<inst>> '],
            required=True,
            note=('Windows 98 keyboard-driven Total Annihilation setup returns 0000000d: the dialog-based MFC '
                  'application returns the last pumped message\'s wParam (VK_RETURN) through CWinApp::ExitInstance '
                  'and AfxWinMain; docs/validation/fx-inst-engines.md and docs/validation/fx-instwin32.md, Round 2. '
                  'Microsoft MFC source: https://github.com/adzm/atlmfc/blob/master/src/mfc/appcore.cpp and '
                  'https://github.com/adzm/atlmfc/blob/master/src/mfc/winmain.cpp; VK_RETURN=0x0D: '
                  'https://learn.microsoft.com/en-us/windows/win32/inputdev/virtual-key-codes. '
                  'Only this normal exit completes the keyboard run; copied files are checked separately.'))
        completed.pop('known_failure', None)
    elif name == 'ghost-studio':
        # The existing H1 fixture (census.ANSWERS): language, welcome,
        # readme, Tab to Yes I agree, Space, then ordinary Next/Finish.
        # Splash/unpacking windows cannot consume these page answers.
        completed['wizard']['press_when'] = PRESS.replace('(?!files$)', '(?!files$|GISplashWindow$|GIPresetupWindow$)')
        completed['wizard']['keys'] = ['ret', 'ret', 'ret', 'tab', 'spc']
        # fx-b4inst: the answers go to the pages (dialogs owned by the full-screen backdrop window
        # STDUIMainWindow), never to the backdrop itself, which has the same title and takes the focus
        # before the first page is shown. Run 447c5901 (image f0ef0899) spent Enter, Enter, Enter, Tab,
        # Space and Enter on the backdrop during the 12 s the language page took to appear; the pages
        # then got Enter only and the licence's check box was never ticked (acceptance.py `owned`).
        completed['wizard']['owned'] = True
    return {
        'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23', 'expected': {'evidence_kind': 'acceptance'},
        'id': family['case'], 'item': 9, 'timeout': 3000, 'blocking': True,
        'items': {'9': ['boot', 'media', 'started', *(['ui'] if has_ui else []), 'completed', 'shutdown', disk['check']]},
        'title': '%s from a read-only CD (local-only media): census floor %s, upd12 gate %s%s' % (
            family['family'], floor, family['gate'], '; advanced by ' + ', '.join(lanes) if lanes else ''),
        'devices': {'optical': 'empty'},
        'media': {'orig': {'generator': 'xorriso', 'level': 3, 'joliet': True, 'label': 'CIUKI_INSTALLER',
                           'content': 'local', 'source': source}},
        'pending': {'directive': DIRECTIVE, 'blocking': True, 'requires': ['%s/%s' % (source, entry)],
                    'reason': 'local-only installer media absent: %s/%s (lawful download or owner media, never tracked)' % (source, entry)},
        'steps': [*boot_steps(), *insert_steps('orig'), *run_steps('D:\\' + entry),
                  start_step('msiexec.exe' if entry.lower().endswith('.msi') else entry), *([ui] if has_ui else []),
                  *license_steps, completed, *shutdown_steps()],
        'assertions': [refusal],
        'disk': disk,
        **({'serial_log_bytes': 16 * 1024**2} if name == 'wise-32' else {}),
        'note': ('fx-inst-acceptance, census id %s: started/completed from the serial records; interactive families also require a shown '
                 'window. Disk evidence after shutdown checks application files, the VB6 SYSTEM files/registration, or the already available MSI runtime. The '
                 'wizard presses Enter only on windows of the installer and of the processes started after it (Files windows opened over the last '
                 'page close); what the installer leaves open is closed before Shut Down (fx-endsession round 2); the regexes follow '
                 'acc-installshield5/acc-uninstall-win32 and are calibrated by the first QEMU run.') % name,
    }


def authored_case(case, family, command, entry, disk=None, wizard_pages=True, ui=False, absent=None, note='',
                  media='installers', middle=(), after=(), title=None, resets=None, timeout=2400, completed_timeout=600, pending=None):
    """The authored case skeleton: boot, [authored CD], run `command`, `started` on the record of `entry`,
    `middle` steps, `completed` on the exit 0 of that process, `after` steps, shutdown, the overlay checks.
    media=None runs a program of the image (no CD)."""
    steps = [*boot_steps()]
    items = ['boot']
    if media:
        steps += insert_steps('inst')
        items.append('media')
    steps += [*run_steps(command), start_step(entry)]
    items += ['started']
    if ui:
        steps.append({'name': 'installer-ui', 'check': 'ui', 'timeout': 180, 'wait': WINDOW})
        items.append('ui')
    steps += list(middle)
    steps.append(completed_step('completed', [], completed_timeout, wizard_pages))
    items.append('completed')
    steps += list(after)
    steps += shutdown_steps()
    items.append('shutdown')
    result = {
        'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23', 'expected': {'evidence_kind': 'acceptance'},
        'id': case, 'item': 9, 'timeout': timeout, 'blocking': True,
        'title': title or '%s from the authored installer CD' % family['family'],
        'steps': steps,
        'assertions': [{'name': 'no-refusal', 'check': 'started', 'from': 'installer-start', 'to': 'end', 'max': 0, 'pattern': REFUSED}],
        'note': 'fx-inst-acceptance (authored, reproducible, no commercial bytes; host twin %s). %s' % (family['twin'] or family.get('qemu_only', ''), note)}
    if media:
        result['devices'] = {'optical': 'empty'}
        result['media'] = {'inst': {'generator': 'xorriso', 'level': 3, 'label': 'CIUKI_INST', 'content': 'installers'}}
    if resets:
        result['resets'] = resets
    if pending:
        result['pending'] = {'directive': DIRECTIVE, 'blocking': True, **pending}
    for step in steps:
        if step.get('check') not in items and step.get('check'):
            items.append(step['check'])
    if disk:
        # These authored programs run as the boot template's session user.
        # Resolve session views from that uid's committed allocation record,
        # never from a guessed login or an arbitrary matching Temp folder.
        session_view = any(f['path'].upper().startswith('C:\\WINDOWS\\TEMP\\') for f in disk.get('files', []))
        result['disk'] = {'check': 'copied', **({'profile_uid': 1000} if session_view else {}), **disk}
        items.append('copied')
    result['items'] = {'9': items}
    return result


FIXTURES = 'C:\\System\\Win32\\Fixtures\\'
BOOT_AGAIN = {'template': 'boot', 'prefix': 'b2', 'check': 'restart', 'settle': 10}


def restart_steps(prefix='r1'):
    """Start > Shut Down... > Restart (the physical restart of acc-safe-restart-shutdown in acc-t23)."""
    return [
        {'name': prefix + '-restart', 'check': 'restart', 'arm': 'reset', 'settle': 5,
         'actions': [{'keys': ['esc', 'esc', 'ctrl+esc', 'u'], 'pause': 1.0}, {'sleep': 2}, {'keys': 'r', 'pause': 1.0}, {'keys': 'ret'}],
         'note': 'Start > Shut Down... > Restart (R) > Enter'},
        {'name': prefix + '-power', 'check': 'restart', 'timeout': 240,
         'wait': [r'^\[power\] reboot requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                  r'^\[storage\] completion drive=C kind=durable result=0 ',
                  r'^\[power\] stage=reset fallback=8042-triple-fault$'],
         'fail': [r'^\[power\] native quiesce failed']},
        {'name': prefix + '-reset', 'check': 'restart', 'wait_event': 'RESET', 'timeout': 120},
        dict(BOOT_AGAIN)]


def audit_facts_absent():
    """Windows 98 SE's answers shellaudit.exe logs (docs/validation/fx-inst-shellreboot.md), as `text_absent`
    patterns over C:\\WINDOWS\\TEMP\\SHELLAUD.LOG: a line with any other value is a divergence."""
    version = 0xC0000A04
    return [{'path': 'C:\\WINDOWS\\TEMP\\SHELLAUD.LOG', 'pattern': pattern} for pattern in (
        r'^version=(?!%d\r?$)' % version,
        r'^(?:temp=(?!C:\\WINDOWS\\TEMP\\\r?$)|temp_length=(?!16\r?$)|temp_exists=(?!1\r?$))',
        r'^(?:drive_c=(?!3\r?$)|drive_q=(?!1\r?$))',
        r'^(?:free_space_ok=(?!1\r?$)|bps=(?!512\r?$)|free_space_no_slash=(?!0\r?$)|free_space_no_slash_error=(?!3\r?$))',
        r'^(?:free_space_ex_ok=(?!1\r?$)|volume_ok=(?!1\r?$)|volume_fs=(?!FAT32\r?$))',
        r'^(?:delay_move=(?!0\r?$)|delay_move_error=(?!120\r?$)|wininit_absent=(?!1\r?$))',
        r'^(?:copy_once|copy_ex)=(?!1\r?$)')]


def restart_case(family):
    """acc-installer-restart: the probe's registrations, a physical restart, the pass the desktop makes at boot."""
    final = hashlib.sha256(b'new').hexdigest()
    done = hashlib.sha256(b'child completed\r\n').hexdigest()
    middle_after = [
        {'name': 'restart-processed', 'check': 'restart', 'since': 'boot', 'timeout': 300,
         'wait': [r'^\[user \d+\] \[win32\] restart begin flags=2$',
                  r'^\[win32\] start pid=\d+ exe=[^\n]*?(?i:ONCE\.EXE) ',
                  r'^\[win32\] start pid=\d+ exe=[^\n]*?(?i:EX\.EXE) ',
                  r'^\[user \d+\] \[win32\] restart complete handed=3$',
                  r'^\[console\] \[win32\] restart complete value=0$'],
         'fail': [r'^\[user \d+\] \[win32\] restart (?:begin|end) result=',
                  r'^\[console\] \[win32\] restart (?:failed|runonce launch-failed|runonce watchdog) value='],
         'note': 'after the second boot the REGISTRY service\'s boot step applies the WININIT.INI [rename] the restart admitted (apps/registry/restart_work.c, machine.v2) and the desktop replays the journalled RunOnce work (apps/desktop/win32_restart.c, RB_RESTART_NEXT): HKLM RunOnce (ONCE.EXE) before RunOnceEx (EX.EXE); three values are handed out (the RunOnceEx `dll|function` value is consumed without a process: two starts). '
                 'Writers (fx-instacc round 2): the desktop\'s journal records (win32_native.c journal_record, desk_diag_record) -> DEBUG_WRITE "[user N] [win32] restart begin flags=%x" and "... restart complete handed=%u" (an unsecured w32srv writes the same through ws_log); '
                 'the desktop restart_record (win32_native.c) -> stderr "[console] [win32] restart complete|failed value=%u" (value is the error, 0 on success); '
                 'the children are kernel "[win32] start pid=" records'},
        {'name': 'restart-settle', 'check': 'restart', 'settle': 10, 'note': 'the two children write child.done and exit'}]
    return authored_case(
        family['case'], family, FIXTURES + 'shellaudit.exe', 'shellaudit.exe', wizard_pages=False, media=None, resets=1,
        timeout=3000, completed_timeout=300, after=[*restart_steps(), *middle_after],
        title='Restart processing: WININIT.INI [rename], RunOnce and RunOnceEx after a real restart; the Windows 98 SE shell facts of shellaudit.exe',
        disk={'files': [{'path': 'C:\\WINDOWS\\TEMP\\FINAL.DAT', 'size': 3, 'sha256': final},
                        {'path': 'C:\\WINDOWS\\WININIT.BAK'},
                        {'path': 'C:\\WINDOWS\\TEMP\\child.done', 'size': 17, 'sha256': done}],
              'menu_links': False,
              'absent': [r'^C:\\WINDOWS\\WININIT\.INI$', r'^C:\\WINDOWS\\TEMP\\(?:OLD|NEW)\.TMP$'],
              'registry_present': [r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CiukiShellAudit$',
                                   r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\SharedDLLs$'],
              'text_absent': audit_facts_absent()},
        note=('shellaudit.exe (image fixture) logs the Windows 98 SE answers to SHELLAUD.LOG (checked as absence of any other value) and '
              'leaves the Uninstall key, a SharedDLLs count, RunOnce/RunOnceEx entries that run copies of child.exe and a WININIT.INI '
              '[rename] section; Start > Restart, then the second boot must process them: FINAL.DAT moved into place, OLD.TMP/NEW.TMP gone, '
              'WININIT.INI retired as WININIT.BAK, child.done written by both RunOnce children. The patterns of the restart-processed '
              'step are the w32srv/desktop records with the envelope each writer gets (tests/host/test_wait_records.py).'))


PROGMAN_LOG = 'C:\\WINDOWS\\Profiles\\CiukiUser\\AppData\\Local\\Temp\\SHELLAUD.LOG'


def progman_case(family):
    """acc-installer-progman: the DDEML conversation of an installer with Program Manager."""
    return authored_case(
        family['case'], family, FIXTURES + 'shellaudit.exe progman', 'shellaudit.exe', wizard_pages=False, media=None,
        timeout=1800, completed_timeout=300,
        middle=[{'name': 'progman-group', 'check': 'started', 'timeout': 120,
                 # w32srv writes these through DEBUG_WRITE (apps/w32srv/shell_fs.c posix_log), so the serial line
                 # carries the kernel's "[user N] " prefix (src/kernel/core/syscall.c sys_debug_write; fx-betacases).
                 'wait': [r'^\[user \d+\] \[win32\] progman op=CreateGroup group=Ciuki Audit\b',
                          r'^\[user \d+\] \[win32\] progman op=AddItem group=Ciuki Audit item=Audit Item\b'],
                 'fail': [r'^\[user \d+\] \[win32\] progman op=(?:CreateGroup|AddItem) (?:group=.* )?(?:item=.* )?result=(?!ok)']}],
        title='Program Manager DDE: an installer creates a group and an item over DDEML; the Start menu folder and its link exist',
        # fx-cxaccfix2 (docs/validation/fx-cxaccfix2.md): the log is in CiukiUser's private Temp; an offline reader
        # has no session to resolve WINDOWS\TEMP, so the canonical profile spelling is named.
        disk={'files': [{'path': PROGMAN_LOG}],
              'menu_link_target': 'ONCE.EXE',
              'registry_present': [r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CiukiShellAudit$'],
              'text_absent': [{'path': PROGMAN_LOG, 'pattern': r'^progman_(?:init|connect|create|additem|groups_listed)=(?!1\r?$)'}]},
        note=('shellaudit.exe progman: DdeConnect(PROGMAN, PROGMAN), [CreateGroup(Ciuki Audit)], [AddItem(C:\\WINDOWS\\TEMP\\ONCE.EXE,Audit Item)] '
              'and the Groups request over DDEML (Platform SDK Command-String Interface; KB Q138800); the group is a Start menu folder '
              '(Resource Kit chapter 25) holding Audit Item.lnk whose target is ONCE.EXE. The native-layout disk check names '
              "CiukiUser's private Temp log by its canonical profile spelling; offline WINDOWS/TEMP has no session context (fx-cxaccfix2)."))


def compat_case(family, mode, title, entry='COMPAT.EXE', extra_files=(), middle=(), argument=''):
    report, _ = compat_report(mode)
    return authored_case(
        family['case'], family, 'D:\\COMPAT\\COMPAT.EXE ' + mode + argument, entry, wizard_pages=False, middle=middle, title=title,
        disk={'files': [{'path': 'C:\\WINDOWS\\TEMP\\COMPAT.LOG', **report}, *extra_files], 'menu_links': False},
        note=('compat.exe %s%s writes one OK line per check and DONE 0 to COMPAT.LOG (tests/win32/fixtures/installers/compat.c); a FAIL line '
              'names the check and what the child saw.' % (mode, argument)))




def msi_expectations():
    return {'files': [{'path': 'C:\\MSITEST\\all.txt', **MSI_REPORT}],
            'menu_links': False,
            'absent': [r'^C:\\Program Files\\Ciuki MSI Fixture(?:\\|$)', r'^C:\\.*\\Ciuki MSI Fixture\.lnk$',
                       r'^C:\\.*\\Start Menu\\Programs\\Ciuki MSI Fixture(?:\\|$)'],
            'registry_absent': [r'^HK(?:LM|U\\[^\\]+)\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{C10C1000-0029-4000-8000-000000000001}$']}


# C:\MSITEST\all.txt of `msidrive all` when every check passes: one "OK <check>" line per
# check of tests/host/win32/msi/msidrive.c in the order stage, author, install, remove, then
# "DONE 0" (the host twin asserts the bytes the program wrote).
MSI_CHECKS = ('stage-source', 'create-database', 'create-tables', 'insert-rows', 'binary-table', 'embedded-cabinet',
              'summary-information', 'commit', 'msiexec-install', 'product-state', 'cabinet-file', 'source-files',
              'type51-registry', 'type2-binary-exe', 'type50-property-exe', 'type18-installed-exe',
              'type34-directory-exe', 'no-uninstall-action', 'arp-displayname', 'arp-windowsinstaller',
              'arp-uninstallstring', 'arp-command', 'msiexec-remove', 'product-absent', 'files-removed',
              'folder-removed', 'registry-removed', 'arp-removed', 'uninstall-action')
MSI_REPORT_BYTES = ''.join('OK %s\r\n' % c for c in MSI_CHECKS).encode() + b'DONE 0\r\n'
MSI_REPORT = {'size': len(MSI_REPORT_BYTES), 'sha256': hashlib.sha256(MSI_REPORT_BYTES).hexdigest()}
# C:\WINDOWS\TEMP\DLGTHREAD.TXT of dlgthread.exe when the wizard ended through its worker thread's messages.
WIZARD_REPORT = b'OK 7 1\r\n'


# C:\WINDOWS\TEMP\COMPAT.LOG of compat.exe <mode> (tests/win32/fixtures/installers/compat.c) when every
# check of the mode passes: one "OK <check>" line per check, then "DONE 0". `win32` (relative and shellexec)
# is the host twin's mode on H1; the DOS checks need the desktop's DOS Box (the QEMU case).
COMPAT_CHECKS = {'relative': ('relative-cwd-search', 'relative-app-dir-search', 'relative-no-extension'),
                 'shellexec': ('shellexec-dir', 'winexec-gui-child'),
                 'dos': ('dos-exe-exit-code', 'dos-batch', 'dos-command-com'),
                 'dospipe': ('dos-pipe-stdout', 'dos-pipe-exit-code')}
COMPAT_CHECKS['win32'] = COMPAT_CHECKS['relative'] + COMPAT_CHECKS['shellexec']
COMPAT_CHECKS['all'] = COMPAT_CHECKS['win32'] + COMPAT_CHECKS['dos']


W16_LOG_BYTES = b'OK winexec-pe\r\nDONE 0\r\n'
W16_LOG = {'size': len(W16_LOG_BYTES), 'sha256': hashlib.sha256(W16_LOG_BYTES).hexdigest()}
# W16B.LOG of `WINEXEC.EXE bat` and the batch's own output (ECHO ok>... writes "ok" and CR LF).
W16B_LOG_BYTES = b'OK winexec-bat\r\nOK bat-output\r\nDONE 0\r\n'
W16B_LOG = {'size': len(W16B_LOG_BYTES), 'sha256': hashlib.sha256(W16B_LOG_BYTES).hexdigest()}
W16BAT_BYTES = b'ok\r\n'
W16BAT = {'size': len(W16BAT_BYTES), 'sha256': hashlib.sha256(W16BAT_BYTES).hexdigest()}

# Serial records of a DOS program started from a Win32 or Win16 program (docs/validation/fx-dosfromwin.md part 6):
# the kernel's `[win32] dos agent pid=N kind=K` (1 program, 2 batch) and the desktop's `dos run ... flags=F result=R`
# (F 0 window, 1 STDIO descriptors). The desktop line is matched with or without the `[user N]` and `[desktop]` decoration.
# fx-b4inst: it is the desktop's own stderr line (client.c `desktop: dos run ...`), which the kernel prints with the
# `[console] ` tag of every program's output (acceptance run c9bd0070, image f0ef0899, line 930:
# `[console] desktop: dos run pid=13 flags=1 result=0`); without that tag in the expression the step timed out
# while the DOS program ran and the fixture ended with exit code 0.
# A missing agent image is the loader's `[win32] load check=dos-agent-missing error=2 image=...` (dosagent.h).
DOS_FAIL = [r'^\[win32\] dos agent pid=\d+ kind=\d+ check=', r'^\[win32\] load check=dos-agent-missing ']


def dos_run_step(name, kind, flags=None):
    wait = [r'^\[win32\] dos agent pid=\d+ kind=%d$' % kind]
    if flags is not None:
        wait.append(r'^(?:\[(?:user \d+|console)\] )?(?:\[desktop\] |desktop: )dos run pid=\d+ flags=%d result=0$' % flags)
    return {'name': name, 'check': 'started', 'timeout': 120, 'wait': wait, 'fail': DOS_FAIL,
            'note': 'the kernel started the DOS agent for the program and the desktop opened its DOS Box (fx-dosfromwin part 6)'}


def compat_report(mode):
    data = ''.join('OK %s\r\n' % c for c in COMPAT_CHECKS[mode]).encode() + b'DONE 0\r\n'
    return {'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}, data


def build(record=None):
    record = record or json.loads(STAGES.read_text())
    cases = []
    a = record['authored']
    cases.append(authored_case(
        a['nsis2-authored']['case'], a['nsis2-authored'], 'D:\\NSIS2\\SETUP.EXE /S', 'SETUP.EXE', wizard_pages=False,
        disk={'files': [{'path': 'C:\\Program Files\\Ciuki Installer Fixture\\payload.txt', **NSIS_PAYLOAD},
                        {'path': 'C:\\Program Files\\Ciuki Installer Fixture\\child.exe', **CHILD},
                        {'path': 'C:\\Program Files\\Ciuki Installer Fixture\\uninstall.exe', **NSIS_UNINSTALLER}],
              'menu_link_target': 'payload.txt'},
        note='Silent (/S, as acc-uninstall-win32 and the H1 flow tests run it: the wizard path of NSIS is the local-only acc-installer-nsis2 case); installs the files, the Start menu group with Readme.lnk and the Uninstall key (tests/win32/fixtures/nsis/expected.json).'))
    cases.append(authored_case(
        a['cab-sfx']['case'], a['cab-sfx'], 'D:\\CABSFX\\SETUP.EXE', 'SETUP.EXE', wizard_pages=False,
        note='No window: the stub extracts FIXTURE.CAB (MSZIP) to a unique GetTempFileName folder, runs the extracted CHILD.EXE, waits on its handle and removes the folder; exit 0 only when the child exited 0 and left its marker.'))
    cases.append(authored_case(
        a['iexpress-inf']['case'], a['iexpress-inf'], 'D:\\INFCHAIN\\SETUP.EXE', 'SETUP.EXE', wizard_pages=False,
        disk={'files': [{'path': 'C:\\Program Files\\Ciuki INF Fixture\\payload.txt', **NSIS_PAYLOAD},
                        {'path': 'C:\\Program Files\\Ciuki INF Fixture\\child.exe', **CHILD},
                        {'path': 'C:\\WINDOWS\\fixture.ini'}], 'menu_links': False},
        note='The advpack INF pattern of IExpress: the stub extracts the cabinet and runs SetupInstallFromInfSection/LaunchINFSection over CHAIN.INF (CopyFiles, AddReg, DelReg, UpdateInis, RunPostSetupCommands).'))
    cases.append(authored_case(
        a['msi']['case'], a['msi'], 'D:\\MSI\\MSIDRIVE.EXE all', 'MSIDRIVE.EXE', wizard_pages=False,
        disk=msi_expectations(),
        note='msidrive all copies MSI\\SRC to C:\\MSITEST\\SRC, authors FIXTURE.MSI with MSI.DLL (tables, Binary, _Streams, summary information), runs MSIEXEC.EXE /i /qn and then the Add/Remove command /X{ProductCode}; C:\\MSITEST\\all.txt holds one OK line per check and DONE 0. The product, its files, shortcuts and Uninstall key are gone at the end (absence probes).'))
    cases.append(authored_case(
        a['nsis3-authored']['case'], a['nsis3-authored'], 'D:\\NSIS3\\SETUP.EXE /S', 'SETUP.EXE', wizard_pages=False,
        disk={'files': [{'path': 'C:\\Program Files\\Ciuki NSIS3 Fixture\\payload.txt', **NSIS_PAYLOAD},
                        {'path': 'C:\\Program Files\\Ciuki NSIS3 Fixture\\child.exe', **CHILD},
                        {'path': 'C:\\Program Files\\Ciuki NSIS3 Fixture\\uninstall.exe'}],
              'menu_link_target': 'payload.txt',
              'registry_present': [r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CiukiNsis3Fixture$']},
        note='NSIS 3.11 ANSI installer (a Unicode NSIS 3 installer uses wide APIs Windows 98 lacks), silent (/S): the files, the Start menu '
             'Readme.lnk and the Uninstall key; the uninstaller is written by the installer at run time (its bytes are not pinned).'))
    cases.append(restart_case(a['restart']))
    cases.append(progman_case(a['progman']))
    cases.append(compat_case(a['relative-child'], 'relative',
                             'Process creation: a bare child name found in the current directory and beside the parent image, with and without .exe, lpCurrentDirectory honoured'))
    cases.append(compat_case(a['shellexec-dir'], 'shellexec',
                             'ShellExecute of a relative file in lpDirectory and WinExec of a GUI child that WinExec waits for until its first GetMessage',
                             argument=' strict'))
    cases.append(compat_case(a['dos-from-win32'], 'dos',
                             'DOS programs started from a Win32 program: an EXE exit code, a batch file with an argument, command.com /c with a redirection',
                             extra_files=[{'path': 'C:\\WINDOWS\\TEMP\\BAT.TXT'}, {'path': 'C:\\WINDOWS\\TEMP\\CMD.TXT'}]))
    cases.append(compat_case(a['dos-pipe'], 'dospipe',
                             'A DOS program started from a Win32 program with redirected standard handles on anonymous pipes: its input comes back as its output, exit code 5',
                             middle=[dos_run_step('dos-run-stdio', 1, 1)]))
    cases.append(authored_case(
        a['wizard-thread']['case'], a['wizard-thread'], 'D:\\WIZARD\\DLGTHREAD.EXE', 'DLGTHREAD.EXE', wizard_pages=False,
        title='A wizard whose worker thread ends it: cross-thread SendMessage to a page, the page handler moves the wizard on, EndDialog',
        disk={'files': [{'path': 'C:\\WINDOWS\\TEMP\\DLGTHREAD.TXT', 'size': len(WIZARD_REPORT),
                         'sha256': hashlib.sha256(WIZARD_REPORT).hexdigest()}], 'menu_links': False},
        note='dlgthread.exe (tests/win32/fixtures/installers/dlgthread.c) is the NSIS 2.x / Wise shape: DialogBox(wizard), a page created in '
             'WM_INITDIALOG, a worker thread that SendMessage()s progress and WM_USER+4 to the page, whose handler SendMessage()s the wizard '
             '(WM_USER+8) and the wizard DestroyWindow()s the page and EndDialog(7)s; DLGTHREAD.TXT holds "OK 7 1" and the process exits 0.'))
    w = a['win16-winexec-pe']
    cases.append(authored_case(
        w['case'], w, 'D:\\WIN16\\WINEXEC.EXE', 'CHILD16.EXE', wizard_pages=False,
        title='A Win16 setup WinExecs a Win32 program by full path: the child sees its qualified module name',
        disk={'files': [{'path': 'C:\\WINDOWS\\TEMP\\CC-six.TXT', 'size': len(b'OK six\r\n'), 'sha256': hashlib.sha256(b'OK six\r\n').hexdigest()},
                        {'path': 'C:\\WINDOWS\\TEMP\\W16.LOG', **W16_LOG}], 'menu_links': False},
        pending={'requires': ['build/downloads/openwatcom/open-watcom-c-linux-1.9'],
                 'reason': 'the pinned Open Watcom 1.9 installer is absent: the Win16 setup of the CD cannot be built (config/openwatcom.json)'},
        note='The Win16 setup (D:\\WIN16\\WINEXEC.EXE, Open Watcom 1.9) is observed through its child: `started` is the start record of CHILD16.EXE '
             'and `completed` its exit 0; W16.LOG holds OK winexec-pe and DONE 0. Needs the pinned Open Watcom installer to master the CD.'))
    b = a['win16-winexec-bat']
    cases.append(authored_case(
        b['case'], b, 'D:\\WIN16\\WINEXEC.EXE bat', 'WINEXEC.EXE', wizard_pages=False,
        title='A Win16 setup WinExecs a DOS batch file by full path: it runs in a DOS window and writes its file, the setup sees it',
        middle=[dos_run_step('dos-run-batch', 2)],
        disk={'files': [{'path': 'C:\\WINDOWS\\TEMP\\W16BAT.TXT', **W16BAT},
                        {'path': 'C:\\WINDOWS\\TEMP\\W16B.LOG', **W16B_LOG}], 'menu_links': False},
        pending={'requires': ['build/downloads/openwatcom/open-watcom-c-linux-1.9'],
                 'reason': 'the pinned Open Watcom 1.9 installer is absent: the Win16 setup of the CD cannot be built (config/openwatcom.json)'},
        note='The Win16 setup (D:\\WIN16\\WINEXEC.EXE bat) WinExecs D:\\WIN16\\SETUPW.BAT, whose line is ECHO ok>D:\\WINDOWS\\TEMP\\W16BAT.TXT '
             '(the DOS session sees the host C: as D:), and polls for the file for a minute; W16B.LOG holds OK winexec-bat, OK bat-output and DONE 0. '
             '`started` is the start record of WINEXEC.EXE itself (the Win16 host process; there is no PE child) and `completed` its exit 0.'))
    for name, family in record['families'].items():
        cases.append(local_case(name, family))
    return {'schema_version': 1, 'image': 'full', 'acceptance': True,
            'directive': 'fx-inst-acceptance (owner 2026-11-18): one automated case per installer family on qemu-t23; the summary lists every family '
                         'with its stage and upd12 ships only with all of them completed. Generated by scripts/test/installer_cases.py from '
                         'tests/host/win32/installers/census_stages.json. Run: scripts/test/acceptance.sh --suite acc-installers',
            'cases': cases}


def text(record=None):
    return json.dumps(build(record), indent=1) + '\n'


def main(argv):
    if '--write' in argv:
        SUITE.write_text(text())
        return 0
    if '--check' in argv:
        if SUITE.read_text() != text():
            print('tests/suites/acc-installers.json is stale: python3 -B scripts/test/installer_cases.py --write', file=sys.stderr)
            return 1
        print('ok: %d cases' % len(build()['cases']))
        return 0
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
