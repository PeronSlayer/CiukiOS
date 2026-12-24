#!/usr/bin/env python3
"""fx-accept: the owner's T23 trial list as an automated acceptance run on QEMU.

Owner decision 2026-10-27 (docs/directives/fx-accept.md): every hardware image
first passes the trial list on the `qemu-t23` profile; a failing item blocks
the image. The suite is tests/suites/acc-t23.json, run by
`scripts/test/run.py acc-t23` or `scripts/test/acceptance.sh`, which also
writes the one-page `build/test-runs/acc-t23/summary.txt`.

Case kind "acceptance" (run.py `case_kind`): a boot exactly as a user boots
(no fw_cfg test request, no probe), driven by the runner like a person at the
keyboard and judged on serial lines:

* the runner presses keys at the loader menu (`n` Normal, F5 Safe mode, as
  documented in the menu hint) and on the desktop through QMP
  `input-send-event`, types text, inserts and ejects generated ISO images
  (`blockdev-change-medium`, `eject`), takes screendumps and waits for the
  QMP guest events RESET and SHUTDOWN;
* every pass predicate is a line-anchored regular expression over the serial
  capture (kernel `klog` lines, `[user N] [desktop] ...` diagnostic records,
  `[console] ...` program output), counted in a window of the timeline, or an
  independent disk observation of the run's overlay after QEMU stopped
  (win32_inventory.overlay_delta). Screendumps pace the input (wait for a
  window to appear, for a wizard page to stay still) and are failure
  evidence; a `screen` step checks geometry and desktop layout colours,
  reviewed region hashes, or the authored indexed DirectDraw pixel oracle.

Steps run in order: `wait` (patterns that must all appear, in order; `fail`
patterns end the step; `wait_event` a QMP guest event), `settle`, `actions`,
`screen_settle`, `screen`. A wait searches the serial lines after the cursor:
the line after the previous match, or the moment the previous step began
sending its actions, whichever is later; `since` widens that to the current
boot or the whole case, or (fx-d3dsav round 7) to the window of an earlier
named step (the keywords cursor, boot and case come first), so a predicate
another step's alternative may already have passed is still found.
Named groups `(?P<name>...)` are captured and
`<<name>>` in a later pattern is replaced by the escaped value; `<<media_<m>_root>>`
is the root entry count of the generated image <m>. A failed required step
stops the script unless it declares `on_fail: "continue"`; `required: false`
steps record a failure (`known_failure` names its directive) and continue;
`requires` skips a step whose prerequisites did not pass. `when` (fx-d3dsav
round 7) maps variables captured by earlier waits to line-anchored patterns:
the step runs only when every value matches, else it is skipped and not
counted (a step of one program path, such as the hardware gamma record, on a
run that took the other); a variable never captured leaves it not run. A `fallback` runs
other actions after a wait timed out and waits again (`counts_as` pass|fail).
fx-accsleep: a step's `timeout` (guest time) bounds what the guest must
produce, not the case's scripted time: `wait`/`wait_event` (armed when the
step starts, which precedes its settle and actions) and a fallback's wait
(armed when the fallback begins). Settle and action sleeps/pauses are never
checked against it, so an action-only step runs its script to the end and a
guest that stalls meanwhile fails at the next wait, with its timeout dump.
As before fx-cxaccrun, the `screen` phase's low-resource dismissal and the
DOS `play` audio window count from step start (their steps' own settle and
actions included); `wait_screen`, `screen_settle` and wizard pages keep their
own limits.
A `wizard` drives an installer while its wait runs: whenever the screen has
not changed for `idle` seconds it presses the next key, but only while the
last `[desktop] focus` record matches `press_when`; a focus matching
`close_when` (a Files window opened over the installer) gets `close_keys`.
fx-idlework: a focused edit's caret or a progress bar keeps changing a few
pixels, so the wizard also presses once the matching focus record has stayed
the same for `focus_stable` seconds (default max(3 x idle, 12); 0 turns the
rule off) and every screen change in that time stayed inside a box of at most
`small_px` pixels (default 16384). Each wizard step records in `wizard_wait`
why it has not pressed (screen never still, focus not matched, presses used
up), its poll count and its longest still interval, so a step timeout tells
an unsettled screen from an input failure.
fx-b2acc: a small change to a previously unseen frame resets that waiting
interval, including the small_backoff scale. Enter is withheld while the
matching pending Win32 UI record reports only IDCANCEL, even on a still
extraction dialog; withholding a key consumes no press or retry budget.
fx-instwin32: `small_backoff` (2..64, off when absent) is for a progress
window that lasts: a press under the small rule that the window does not
answer is repeated after `focus_stable` twice more and then after 2, 4, 8...
times `focus_stable`, at most `small_backoff` times it. An answer is a change
larger than `small_px` within `focus_stable` seconds of the press, or another
focus record: either starts again at `focus_stable`. A larger change at any
other time is not an answer. Without the option a copy phase longer than `max`
presses x `focus_stable` used every press up and the final page was never
confirmed (acc-installer-wise32: 32 of 40 presses on "Installing"). `max` and
the step's wait are unchanged; `wizard_wait.blocked` counts the polls held
back as `unanswered presses back off`.
fx-idlework2: `screen_settle` takes the same `small_px`: a change inside a box
of at most that many pixels (a caret, a progress bar) does not restart its
`stable` interval and does not count as the `changed` the step waits for, so
a page with a focused edit settles after `stable` seconds, not at `timeout`.
A step with `template` expands to a standard boot (loader key, kernel,
desktop, display mode record).
fx-endsession round 2: keys go to identified programs only. A wizard with
`programs` (an earlier step's name) presses only while the focused window
belongs to a Win32 process the kernel started at or after that step's first
line and that is still running (`[win32] start pid= exe=` and `[win32] exit
pid=`): the installer and the processes started after it, never the Welcome
window, Files or another program that happens to hold the focus; every
logged press names the pid and image it went to.
fx-b4inst: `owned` (with `programs`) presses only while the focused window of
such a process has an owner in the desktop's `window pid= window= owner=`
record: the installer's dialogs and pages, not the main or backdrop window
they belong to. A positional `keys` list answers pages in order; a key
pressed on the backdrop while the first page is still being built is spent
on nothing and shifts every later answer by one (acc-installer-ghost-studio,
run 447c5901: six keys on the backdrop window, the licence check box never
ticked). The polls held back are `wizard_wait.blocked` `focus on an unowned
window`.
A `close_programs` step does what a user does before Shut Down: it closes the
programs an installer started and left open. It follows the same Win32
processes (`since`, an earlier step; the whole boot without it) and their
windows (the desktop's `window pid=` record: shown or minimized). While one
of them has a window it waits for a still screen, brings a window of theirs
forward when another program has the focus (Alt held, Tab once, then twice,
and so on: the switcher lists windows most recently active first, so each
attempt reaches a window not tried yet) and presses `keys` (Alt+F4) on it,
again for each dialog, until the process exits. It passes when none is left
(`quiet` seconds without a new start), or when the processes still running
have shown no window for `grace` seconds (background processes: the system's
end of session asks them, `left_running` lists them). It fails, naming the
image and the window in front, when a program is still open after `max`
presses, cannot be brought forward in `front_max` attempts, or at `timeout`.
It never loosens the shutdown check that follows.

`dismiss_low_resources` names an earlier successful cleanup wait. Before its
desktop screen check, the step cancels only recognised low-disk warnings still
outstanding in serial, retaining matching close acknowledgments and Esc stimuli.
Out-of-memory and full-disk notices remain failures throughout the current boot.
This never replaces a game predicate or relaxes the screen oracle.

QEMU Machine Protocol sources: input-send-event, blockdev-change-medium,
eject, screendump, RESET and SHUTDOWN events
(https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html); -no-reboot is
omitted when a case expects a guest reset, -no-shutdown is kept so ACPI S5
pauses QEMU with a SHUTDOWN event (reason guest-shutdown)
(https://www.qemu.org/docs/master/system/invocation.html). An empty CD-ROM
is an `-drive if=none` backend without a file on the secondary master, the
T23's drive position.
"""
import hashlib
import json
import os
import re
import statistics
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
# scripts/ (private_payloads) is appended, as run.py does for release_gates: put first, its
# l10n.py shadowed the tests/host/l10n package in a process that imports this module (unittest
# discovery imports it through the first-boot host test). No name in scripts/ is also in
# scripts/test or the standard library, so the runner resolves every module as before.
if str(Path(__file__).resolve().parents[1]) not in sys.path:
    sys.path.append(str(Path(__file__).resolve().parents[1]))
import resources as res  # noqa: E402
from evidence import EvidenceError, EvidenceNotRun  # noqa: E402
from guest_time import GuestTime, GUEST_RATE_MIN, GUEST_RATE_MAX, GUEST_MS  # noqa: E402
import iso_fixtures  # noqa: E402
import media_integrity  # noqa: E402
import dos_games  # noqa: E402
import dos_output  # noqa: E402
import dos_keys  # noqa: E402
import dos_extender_matrix  # noqa: E402
import acceptance_selftest  # noqa: E402
import win32_play  # noqa: E402
import private_payloads  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
KIND = 'acceptance'
CASE_KEYS = {'id', 'kind', 'probe', 'profile', 'timeout', 'expected', 'item', 'items', 'title', 'gate', 'devices',
             'media', 'resets', 'forbid', 'steps', 'assertions', 'figures', 'disk', 'pending', 'note',
             'browser_download', '_browser_ports', 'blocking', '_run_id', '_prune_keep', 'dos_game', 'dos_install', 'guests', '_lan', 'lan_fixture', 'winsock_probe', 'disk_resize', 'disk_grow', 'selftest', 'dos_extenders', 'play_gate',
             'base_image', 'serial_log_bytes', 'private_payloads', 'dos_batchpause', 'cfgloss', 'fixtures', 'fault',
             'update', '_update', '_update_ports', '_update_usb'}   # fx-updatedist round 3 (update_scenario.py)
STEP_KEYS = {'name', 'check', 'wait', 'fail', 'since', 'timeout', 'wait_event', 'settle', 'actions',
             'screen_settle', 'screen', 'required', 'on_fail', 'known_failure', 'requires', 'unless', 'fallback',
             'arm', 'note', 'wizard', 'dismiss_low_resources', 'when', 'close_programs'}
TEMPLATE_KEYS = {'template', 'prefix', 'check', 'note', 'settle', 'timeout', 'user', 'password'}
ACTION_KEYS = {'keys', 'text', 'pause', 'media', 'screendump', 'sleep', 'hold', 'mouse', 'power_cut', 'wait_screen', 'private_text'}
# fx-hlacc3: a private input (the owner's Half-Life CD key) is a file below
# legacy/local of this tree or of the main tree, named relative to it.
PRIVATE_NAME = re.compile(r'[A-Za-z0-9_-]{1,40}(?:/[A-Za-z0-9_][A-Za-z0-9_.-]{0,59}){0,3}')
PRIVATE_MARK = b'<private>'
PRIVATE_SCREEN = 'private input may be on screen'
ASSERTION_KEYS = {'name', 'check', 'pattern', 'from', 'to', 'min', 'max', 'required', 'known_failure', 'note', 'tcg_user_work'}
FIGURE_KEYS = {'name', 'check', 'pattern', 'from', 'to', 'reducer', 'page'}
WIZARD_KEYS = {'keys', 'then', 'idle', 'max', 'focus', 'press_when', 'close_when', 'close_keys', 'max_closes',
               'focus_stable', 'small_px', 'small_backoff',
               'region', 'start_after', 'pid', 'pages', 'page_timeout', 'retry', 'max_retries', 'programs', 'owned'}
# fx-endsession round 2: the step that closes what an installer left open.
CLOSE_KEYS = {'since', 'keys', 'idle', 'max', 'quiet', 'grace', 'front_max', 'focus_stable', 'small_px', 'region'}
CLOSE_IDLE = 3        # seconds of still screen before a key
CLOSE_MAX = 8         # presses of `keys` per process (one per dialog and the main window)
CLOSE_QUIET = 3       # seconds without a process change before "nothing is open"
CLOSE_GRACE = 20      # seconds a running process may take to show a window
CLOSE_FRONT_MAX = 8   # Alt+Tab attempts to bring a window of theirs forward
PAGE_KEYS = {'name', 'title', 'modal', 'keys', 'timeout'}
REDUCERS = ('dosvm_perf', 'lines', 'count', 'first', 'last')
NICS = (None, 'i82559er', 'rtl8139', 'ne2k_pci', 'e1000', 'pcnet')
EVENTS = ('RESET', 'SHUTDOWN')
SINCE = ('cursor', 'boot', 'case')
DEFAULT_TIMEOUT = 60.0
DEFAULT_PAUSE = 0.25
TEXT_PAUSE = 0.12
KEY_HOLD = 0.06
MAX_LINES = 200000
SCREEN_POLL = 0.5
WIZARD_POLL = 1.0   # a 1024x768 screendump is 2.3 MB: one per second while an installer runs
WIZARD_SMALL_PX = 16384   # fx-idlework: a caret (1-2 x 16 px) or a progress bar (about 400 x 20 px)
WIZARD_SEEN = 8          # fx-b2acc: pictures remembered since the last large change (a caret has two)
PACE_FILE = 'pace.ppm'
PLACEHOLDER = re.compile(r'<<([a-z][a-z0-9_]{0,31})>>')
# fx-secusers2: the host tests a pending case names (pending.host_tests) and the
# recorded release gates it also needs (pending.evidence_gates). The release
# gate (scripts/release_gates.py HOST_TEST, the same pattern) counts a not-run
# pending case only through them; the runner itself never reads them.
PENDING_HOST_TEST = re.compile(r'tests/host/(?:[a-z0-9_]+/)*test[a-z0-9_]*\.py'
                               r'(?:::[A-Za-z_][A-Za-z0-9_]*(?:\.[A-Za-z_][A-Za-z0-9_]*)?)?')
PENDING_GATE = re.compile(r'[a-z0-9][a-z0-9-]*')
GROUP = re.compile(r'\(\?P<([a-z][a-z0-9_]{0,31})>')
BOOT_LINE = re.compile(r'L:CPU signature=')
# Lines that end any acceptance case at once: run.NORMAL_BOOT_NEGATIVE minus
# the request-specific ones a case may expect (L:SAFE=1 for a Safe mode boot).
BASE_FORBID = (r'^Ciuki VMM (?:panic|double fault)',
               r'^CIUKI_TEST ',
               r'^L:SELECT_SOURCE=(?!menu$)',
               r'^(?:CIUKI: |L:SELECT_ERROR)',
               r'^\[supervisor\] desktop (?:unavailable|stopped)')
# Diagnostic records of the desktop (apps/desktop/diag_record.h): the kernel
# prefixes "[user <task>] " (src/kernel/core/syscall.c sys_debug_write).
DESKTOP = r'\[user \d+\] \[desktop\]'
# fx-acc1: the desktop's program-window record (apps/desktop/input.c
# desk_window_record) and its focus record (focus_record): the page-driven
# wizard follows an installer's pages by their titles.
WINDOW_RECORD = re.compile(r'^\[user \d+\] \[desktop\] window pid=(?P<pid>\d+) window=(?P<window>\d+) owner=(?P<owner>\d+) '
                           r'modal=(?P<modal>[01]) state=(?P<state>[a-z]+) title=(?P<title>\S+)$')
FOCUS_RECORD = re.compile(r'^\[user \d+\] \[desktop\] focus pid=(?P<pid>\d+) window=(?P<window>\d+) ')
UI_RECORD = re.compile(r'^\[win32\] ui pid=(?P<pid>\d+) hwnd=(?P<hwnd>[0-9a-fA-F]+) '
                       r'api=(?:MessageBox|DialogBox|CreateDialog) title="(?P<title>[^"]*)" text="[^"]*" '
                       r'buttons=(?P<buttons>[0-9a-fA-F]{8}) result=(?P<result>pending|-?\d+)$')
NOTICE_RECORD = re.compile(r'^\[user (?P<source>\d+)\] \[desktop\] (?P<kind>message|notify)(?P<closed>-closed)? icon=(?P<icon>\w+) '
                           r'title="(?P<title>[^"]*)" text="(?P<text>[^"]*)"$')
# fx-endsession round 2: the kernel's process records (src/kernel/proc/win32/
# diagnostics.c: "[win32] start pid=%u exe=%s pe=..." with the image path as
# one token, "[win32] exit pid=%u code=... reason=..." for every end).
PROGRAM_START = re.compile(r'^\[win32\] start pid=(?P<pid>\d+) exe=(?P<exe>\S+) ')
PROGRAM_EXIT = re.compile(r'^\[win32\] exit pid=(?P<pid>\d+) ')
WINDOW_OPEN = ('shown', 'minimized')   # states with a taskbar button and an Alt+Tab entry
LOW_RESOURCE_DISK = re.compile(r'^Drive [C-Z]: is running low on disk space\.'
                               r'\|To free space by deleting old or unnecessary files, click Disk Cleanup\.$')
MAX_RESOURCE_RECORDS = 8
# sec-user-06: the trusted LOGON service and its UI (apps/logon/coordinator.c
# lgn_note, apps/logon/ui.c view_record; debug_write prefixes "[user N] ").
LOGON = r'\[user \d+\] \[logon\]'
LOGON_UI = r'\[user \d+\] \[logon-ui\]'
# Account names (the LOGON_UI typed-name grammar, lgn_name_syntax) and secrets
# (8..63 printable bytes, or empty for the ready image's blank CiukiUser).
ACCOUNT_NAME = re.compile(r'[A-Za-z0-9_-]{1,31}')

# ---- keys ----------------------------------------------------------------
# QAPI QKeyCode names (qapi/ui.json). Friendly aliases first.
ALIASES = {'enter': 'ret', 'return': 'ret', 'escape': 'esc', 'space': 'spc', 'win': 'meta_l',
           'logo': 'meta_l', 'del': 'delete', 'ins': 'insert', 'pageup': 'pgup', 'pagedown': 'pgdn',
           'backquote': 'grave_accent', 'grave': 'grave_accent', 'apps': 'menu'}
QCODES = set('abcdefghijklmnopqrstuvwxyz0123456789') | {
    'shift', 'shift_r', 'alt', 'alt_r', 'ctrl', 'ctrl_r', 'meta_l', 'meta_r', 'menu', 'esc', 'minus', 'equal',
    'backspace', 'tab', 'bracket_left', 'bracket_right', 'ret', 'semicolon', 'apostrophe', 'grave_accent',
    'backslash', 'comma', 'dot', 'slash', 'spc', 'caps_lock', 'up', 'down', 'left', 'right', 'home', 'end',
    'pgup', 'pgdn', 'insert', 'delete', 'print', 'pause'} | {'f%d' % n for n in range(1, 13)}
# US layout (the image's default keyboard, apps/desktop/settings.c): character -> chord.
US_PLAIN = {' ': 'spc', '-': 'minus', '=': 'equal', '[': 'bracket_left', ']': 'bracket_right', ';': 'semicolon',
            "'": 'apostrophe', '`': 'grave_accent', '\\': 'backslash', ',': 'comma', '.': 'dot', '/': 'slash'}
US_SHIFT = {'!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7', '*': '8', '(': '9', ')': '0',
            '_': 'minus', '+': 'equal', '{': 'bracket_left', '}': 'bracket_right', ':': 'semicolon', '"': 'apostrophe',
            '~': 'grave_accent', '|': 'backslash', '<': 'comma', '>': 'dot', '?': 'slash'}


def chord(spec):
    """'ctrl+esc' -> ['ctrl', 'esc'] (pressed in order, released in reverse)."""
    if not isinstance(spec, str) or not spec:
        raise ValueError('key chord must be a non-empty string')
    keys = [ALIASES.get(k, k) for k in spec.lower().split('+')]
    if not 1 <= len(keys) <= 4 or any(k not in QCODES for k in keys) or len(set(keys)) != len(keys):
        raise ValueError('unknown key chord: ' + spec)
    return keys


def text_chords(text):
    """Typed text as US-layout chords; only printable ASCII."""
    if not isinstance(text, str) or not 1 <= len(text) <= 160:
        raise ValueError('typed text must be 1..160 characters')
    out = []
    for char in text:
        if 'a' <= char <= 'z' or '0' <= char <= '9':
            out.append([char])
        elif 'A' <= char <= 'Z':
            out.append(['shift', char.lower()])
        elif char in US_PLAIN:
            out.append([US_PLAIN[char]])
        elif char in US_SHIFT:
            out.append(['shift', US_SHIFT[char]])
        else:
            raise ValueError('character not typeable on the US layout: %r' % char)
    return out


def key_event(qcode, down):
    return {'type': 'key', 'data': {'down': down, 'key': {'type': 'qcode', 'data': qcode}}}


# ---- templates ---------------------------------------------------------------

def display_step(prefix, check, safe, settle):
    """The desktop's display record (apps/desktop/desktop.c display_start_record)."""
    p = prefix
    return {'name': p + '-display', 'check': check, 'timeout': 300, 'settle': settle,
            'wait': r'^%s display start mode=(?P<%s_mode>\d+) (?P<%s_width>\d+)x(?P<%s_height>\d+)x(?P<%s_bpp>\d+) '
                    r'saved=(?P<%s_saved>\d+) safe=%d$' % (DESKTOP, p, p, p, p, p, 1 if safe else 0)}


def logon_steps(prefix, check, user, password, safe=False, settle=8, timeout=900):
    """sec-user-06: a typed-name logon at the trusted Welcome screen
    (apps/logon/ui.c): the painted list view (accounts listed), Up twice
    (the item list wraps from the first tile through Turn Off Computer to
    "Type a user name"), Enter, the typed view, the name, Enter (to the
    password field), the password, Enter. Then LOGON's records: the
    authenticated uid, the session, the kernel's desktop record with its
    credential (security.c launch_record), the desktop's display record and
    the running session. A refusal or a failed session start ends the
    step. Captures: <prefix>_uid, _session, _desktop, _gid, _groups and the
    display captures. The password never reaches result.json (typed text is
    counted only) or a record."""
    p = prefix
    typed = [{'text': user}, {'keys': 'ret', 'pause': 0.5}]
    if password:
        typed.append({'text': password})
    typed.append({'keys': 'ret'})
    display = display_step(p, check, safe, settle)
    # The desktop records its mode before rendering/sending readiness; only
    # then does LOGON activate it and record "running". Consume both in that
    # order and settle after activation, before sending any desktop input.
    display['wait'] = [display['wait'],
                       r'^%s session <<%s_session>> running uid=<<%s_uid>> start_ms=\d+$' % (LOGON, p, p)]
    return [
        {'name': p + '-welcome', 'check': check, 'timeout': timeout, 'settle': 1,
         'wait': r'^%s view mode=welcome view=list items=\d+ accounts=[1-9]\d* status=\w+$' % LOGON_UI,
         'actions': [{'keys': ['up', 'up', 'ret'], 'pause': 0.5}],
         'note': 'Welcome: Up twice reaches "Type a user name", Enter'},
        {'name': p + '-typed', 'check': check, 'timeout': 60, 'settle': 0.5,
         'wait': r'^%s view mode=welcome view=typed ' % LOGON_UI, 'actions': typed,
         'note': 'typed name %s, Enter, the password, Enter' % user},
        {'name': p + '-auth', 'check': check, 'timeout': 120,
         'wait': r'^%s authenticated uid=(?P<%s_uid>\d+); starting session$' % (LOGON, p),
         'fail': [r'^%s authentication refused ' % LOGON, r'^%s session start failed: ' % LOGON]},
        {'name': p + '-desktop', 'check': check, 'timeout': 300,
         'wait': [r'^%s session (?P<%s_session>\d+) created uid=<<%s_uid>>$' % (LOGON, p, p),
                  r'^\[security\] session <<%s_session>> desktop pid=(?P<%s_desktop>\d+) pgid=\d+ uid=<<%s_uid>> '
                  r'gid=(?P<%s_gid>\d+) groups=(?P<%s_groups>[0-9,]+)$' % (p, p, p, p, p)],
         'fail': [r'^%s session start failed: ' % LOGON]},
        {**display, 'fail': [r'^%s session start failed: ' % LOGON]},
    ]


def boot_template(prefix, check, safe=False, settle=8, timeout=900, logon=None):
    """A boot as the user starts it from the loader menu (src/boot/ciukldr/menu.inc).

    Normal: `n` at SELECT_READY selects Normal at once (the menu's 3 s wait
    costs about 270 host seconds under TCG with -icount, run.py
    NORMAL_BOOT_LOADER_SECONDS); Safe mode: F5, the Windows 98 key, chooses
    Startup menu item 3 (startup.inc: CBI_F_SAFE_MODE|CBI_F_SAFE_STORAGE,
    record L:STARTUP=3). Then the kernel banner, the desktop process and the
    desktop's display record (apps/desktop/desktop.c display_start_record).
    sec-user-06: the desktop process is PID 1's ("[supervisor] desktop pid=")
    or, with the trusted LOGON service, the one LOGON's SESSION_LAUNCH
    published ("[security] session S desktop pid="), reached without input by
    the ready image's automatic logon. Safe mode never logs on automatically
    (apps/logon/coordinator.c), so boot-safe logs on as the blank CiukiUser;
    logon=(user, password) logs on at Welcome instead of waiting for the
    automatic logon (boot-logon).
    Captures: <prefix>_build, _desktop, _mode, _width, _height, _bpp, _saved
    (and with a logon _uid, _session, _gid, _groups)."""
    p = prefix
    kernel = ([r'^L:STARTUP=3$'] if safe else []) + [
        r'^L:SELECT_SOURCE=menu$', r'^Ciuki VMM F0 build (?P<%s_build>[!-~]+) - CiukiOS$' % p]
    steps = [
        {'name': p + '-loader', 'check': check, 'wait': r'^SELECT_READY$', 'timeout': timeout,
         'actions': [{'keys': 'f5' if safe else 'n'}],
         'note': 'loader menu: %s' % ('F5, Safe mode' if safe else 'N, Normal')},
        {'name': p + '-kernel', 'check': check, 'wait': kernel, 'timeout': 600,
         'fail': [r'^L:SAFE=1$', r'^L:STARTUP=[1245678]$'] if safe else [r'^L:SAFE=1$', r'^L:STARTUP=']},
    ]
    if safe and logon is None:
        logon = ('CiukiUser', '')
    if logon is not None:
        return steps + logon_steps(p, check, logon[0], logon[1], safe, settle, timeout)
    return steps + [
        {'name': p + '-desktop', 'check': check, 'timeout': timeout,
         'wait': r'^(?:\[supervisor\]|\[security\] session (?P<%s_session>\d+)) desktop pid=(?P<%s_desktop>\d+) pgid=\d+' % (p, p)},
        display_step(p, check, safe, settle),
    ]


TEMPLATES = {'boot': lambda p, c, s, t, a: boot_template(p, c, False, s, t),
             'boot-selftest': lambda p, c, s, t, a: acceptance_selftest.boot_steps(p, c, t),
             'boot-safe': lambda p, c, s, t, a: boot_template(p, c, True, s, t),
             'boot-logon': lambda p, c, s, t, a: boot_template(p, c, False, s, t, logon=a),
             'boot-safe-logon': lambda p, c, s, t, a: boot_template(p, c, True, s, t, logon=a),
             'logon': lambda p, c, s, t, a: logon_steps(p, c, a[0], a[1], False, s, t)}
LOGON_TEMPLATES = ('boot-logon', 'boot-safe-logon', 'logon')


def expand_steps(steps):
    """Replace template steps by their expansion; other steps are copied."""
    out = []
    for index, step in enumerate(steps if isinstance(steps, list) else []):
        if isinstance(step, dict) and 'template' in step:
            refuse(not set(step) - TEMPLATE_KEYS, 'step %d: template keys %s' % (index, ', '.join(sorted(TEMPLATE_KEYS))))
            refuse(step['template'] in TEMPLATES, 'step %d: template %s' % (index, ' | '.join(TEMPLATES)))
            prefix = step.get('prefix')
            refuse(isinstance(prefix, str) and re.fullmatch('[a-z][a-z0-9]{0,7}', prefix),
                   'step %d: template prefix [a-z][a-z0-9]{0,7}' % index)
            settle, timeout = step.get('settle', 8), step.get('timeout', 900)
            refuse(type(settle) in (int, float) and 0 <= settle <= 120 and type(timeout) is int and 60 <= timeout <= 3600,
                   'step %d: template settle 0..120, timeout 60..3600' % index)
            account = None
            if step['template'] in LOGON_TEMPLATES:
                user, password = step.get('user'), step.get('password', '')
                refuse(isinstance(user, str) and ACCOUNT_NAME.fullmatch(user), 'step %d: template user [A-Za-z0-9_-]{1,31}' % index)
                refuse(isinstance(password, str) and (not password or 8 <= len(password) <= 63),
                       'step %d: template password empty or 8..63 characters' % index)
                for text in (user, password):
                    if text:
                        try:
                            text_chords(text)
                        except ValueError as error:
                            raise res.Refusal('acceptance case: step %d: %s' % (index, error)) from error
                account = (user, password)
            else:
                refuse('user' not in step and 'password' not in step, 'step %d: user/password only with %s' % (index, ', '.join(LOGON_TEMPLATES)))
            out.extend(TEMPLATES[step['template']](prefix, step.get('check', 'main'), settle, timeout, account))
        else:
            out.append(step)
    return out


# ---- validation --------------------------------------------------------------

def refuse(condition, message):
    if not condition:
        raise res.Refusal('acceptance case: ' + message)


def compile_pattern(pattern, where):
    refuse(isinstance(pattern, str) and pattern.startswith('^'), where + ': patterns are line-anchored regular expressions (^...)')
    try:
        re.compile(PLACEHOLDER.sub('x', pattern))
    except re.error as error:
        raise res.Refusal('acceptance case: %s: invalid pattern %r: %s' % (where, pattern, error)) from error
    return pattern


def patterns(value, where):
    if value is None:
        return []
    items = [value] if isinstance(value, str) else value
    refuse(isinstance(items, list) and items, where + ': a pattern or a non-empty list of patterns')
    return [compile_pattern(p, where) for p in items]


def media_var(name):
    return 'media_%s_root' % name.replace('-', '_')


def validate_screen_wait(spec, where):
    fields = {'region', 'sha256', 'timeout'}
    refuse(isinstance(spec, dict) and fields <= set(spec) <= fields | {'stable', 'checkpoint'},
           where + ': wait_screen region, sha256, timeout, optional stable/checkpoint')
    region = spec['region']
    refuse(isinstance(region, list) and len(region) == 4
           and all(type(v) is int and 0 <= v <= 2048 for v in region) and min(region[2:]) > 0,
           where + ': wait_screen bounded nonempty region')
    refuse(isinstance(spec['sha256'], str) and re.fullmatch('[0-9a-f]{64}', spec['sha256']),
           where + ': wait_screen SHA-256')
    refuse(type(spec['timeout']) in (int, float) and 1 <= spec['timeout'] <= 120,
           where + ': wait_screen timeout 1..120 seconds')
    refuse(type(spec.get('stable', 1)) in (int, float) and 0 <= spec.get('stable', 1) < spec['timeout'],
           where + ': wait_screen stability is nonnegative and below timeout')
    refuse('checkpoint' not in spec or spec['checkpoint'] is True,
           where + ': wait_screen checkpoint must be true when present')


def validate_action(action, where):
    refuse(isinstance(action, dict) and action and not set(action) - ACTION_KEYS, where + ': action keys ' + ', '.join(sorted(ACTION_KEYS)))
    kinds = [k for k in ('keys', 'text', 'media', 'screendump', 'sleep', 'mouse', 'power_cut', 'wait_screen', 'private_text') if k in action]
    refuse(len(kinds) == 1, where + ': one stimulus per action')
    if 'private_text' in action:
        name = action['private_text']
        refuse(isinstance(name, str) and PRIVATE_NAME.fullmatch(name) and '..' not in name.split('/'),
               where + ': private_text names a file below legacy/local (letters, digits, ._-, up to four components)')
    if 'wait_screen' in action:
        validate_screen_wait(action['wait_screen'], where)
    if 'mouse' in action:
        mouse = action['mouse']
        refuse(isinstance(mouse, dict) and set(mouse) <= {'dx', 'dy', 'button'} and mouse,
               where + ': mouse dx/dy/button')
        refuse(all(type(mouse.get(axis, 0)) is int and -32767 <= mouse.get(axis, 0) <= 32767 for axis in ('dx', 'dy')),
               where + ': bounded relative mouse motion')
        refuse(mouse.get('button') in (None, 'left', 'middle', 'right'), where + ': mouse button')
    # sec-user-06 (SU-13): a host reset through QMP system_reset, the runner's
    # power cut: the guest loses what it had not written, the overlay keeps
    # what reached it (https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html).
    refuse(action.get('power_cut', True) is True, where + ': power_cut is true')
    if 'keys' in action:
        keys = action['keys'] if isinstance(action['keys'], list) else [action['keys']]
        refuse(keys and len(keys) <= 64, where + ': 1..64 key chords')
        for k in keys:
            try:
                chord(k)
            except ValueError as error:
                raise res.Refusal('acceptance case: %s: %s' % (where, error)) from error
    if 'text' in action:
        try:
            text_chords(action['text'])
        except ValueError as error:
            raise res.Refusal('acceptance case: %s: %s' % (where, error)) from error
    if 'media' in action:
        media = action['media']
        refuse(isinstance(media, dict) and set(media) <= {'insert', 'eject'} and len(media) == 1, where + ': media {"insert": <name>} or {"eject": true}')
        refuse(media.get('eject', True) is True, where + ': eject is true')
    if 'screendump' in action:
        refuse(isinstance(action['screendump'], str) and re.fullmatch('[a-z0-9-]{1,40}', action['screendump']), where + ': screendump name [a-z0-9-]')
    for key, low, high in (('pause', 0, 30), ('sleep', 0, 600), ('hold', 0.01, 2)):
        if key in action:
            refuse(type(action[key]) in (int, float) and low <= action[key] <= high, '%s: %s %s..%s seconds' % (where, key, low, high))


SCREEN_ACTIONS = ('screendump', 'wait_screen')


def validate_private(steps, index, where):
    """fx-hlacc3: a step that types a private input takes no screen (no
    screendump, screen check or screen pacing) and is followed by the step
    whose wait proves the field is gone (the prompt's result record), which
    takes none either; screendumps resume after that step passes. A fallback
    never types one."""
    step = steps[index]
    private = [a for a in step.get('actions', []) if 'private_text' in a]
    fallback = step.get('fallback') or {}
    refuse(not any('private_text' in a for a in fallback.get('actions', []) if isinstance(a, dict)),
           where + ': private_text is not a fallback action')
    if not private:
        return
    refuse(len(private) == 1, where + ': one private_text per step')
    def screenless(candidate):
        return (not any(k in a for a in candidate.get('actions', []) for k in SCREEN_ACTIONS)
                and not any(k in a for a in (candidate.get('fallback') or {}).get('actions', []) for k in SCREEN_ACTIONS)
                and not {'screen_settle', 'screen', 'wizard'} & set(candidate))
    refuse(screenless(step), where + ': a private_text step takes no screendump, screen check, screen_settle or wizard')
    following = steps[index + 1] if index + 1 < len(steps) else None
    refuse(isinstance(following, dict) and following.get('wait') and screenless(following)
           and not any('private_text' in a for a in following.get('actions', [])),
           where + ': a private_text step is followed by a step whose wait proves the field is gone, without screens')


def private_file(root, name):
    """The private input's file (legacy/local of this tree, then of the main
    tree), or None when this workstation does not have it."""
    for tree in (Path(root), iso_fixtures.main_tree(root)):
        path = tree / 'legacy/local' / name
        if path.is_file():
            return path
    return None


def base_image(case, root):
    """fx-hlacc3: the disk image a case starts from instead of the suite's
    canonical one (acc-hl-play: an image with Half-Life installed). The
    environment variable named by base_image.env wins, then path below this
    tree or the main tree. Returns (path, None) or (None, not-run reason)."""
    spec = case.get('base_image')
    if not spec:
        return None, None
    chosen = os.environ.get(spec['env']) if spec.get('env') else None
    candidates = [Path(chosen)] if chosen else [Path(root) / spec['path'], iso_fixtures.main_tree(root) / spec['path']]
    for path in candidates:
        if path.is_file():
            return path.resolve(), None
    return None, 'base image absent (%s%s): %s' % (spec['path'], ', $' + spec['env'] if spec.get('env') else '', spec['reason'])


def validate_wizard(spec, where):
    refuse(isinstance(spec, dict) and not set(spec) - WIZARD_KEYS, where + ': wizard keys ' + ', '.join(sorted(WIZARD_KEYS)))
    keys = spec.get('keys', [])
    refuse(isinstance(keys, list) and len(keys) <= 64, where + ': wizard keys is a list of up to 64 chords')
    for k in [*keys, spec.get('then', 'ret'), *spec.get('close_keys', [])]:
        try:
            chord(k)
        except ValueError as error:
            raise res.Refusal('acceptance case: %s: wizard: %s' % (where, error)) from error
    refuse(isinstance(spec.get('close_keys', []), list), where + ': wizard close_keys is a list')
    for key, low, high in (('idle', 0.5, 120), ('start_after', 0, 600), ('focus_stable', 0, 600)):
        if key in spec:
            refuse(type(spec[key]) in (int, float) and low <= spec[key] <= high, '%s: wizard %s %s..%s s' % (where, key, low, high))
    for key in ('max', 'max_closes'):
        if key in spec:
            refuse(type(spec[key]) is int and 0 <= spec[key] <= 64, '%s: wizard %s 0..64' % (where, key))
    if 'small_px' in spec:
        refuse(type(spec['small_px']) is int and 0 <= spec['small_px'] <= 1 << 20, where + ': wizard small_px 0..1048576')
    if 'small_backoff' in spec:
        refuse(type(spec['small_backoff']) is int and 2 <= spec['small_backoff'] <= 64, where + ': wizard small_backoff 2..64')
        refuse('pages' not in spec, where + ': wizard small_backoff is for a wizard without pages (pages have retry)')
    for key in ('focus', 'press_when', 'close_when'):
        if key in spec:
            compile_pattern(spec[key], where + ' wizard ' + key)
    refuse(('press_when' not in spec and 'close_when' not in spec) or 'focus' in spec or 'pages' in spec,
           where + ': wizard press_when/close_when need a focus pattern')
    if 'programs' in spec:
        # fx-endsession round 2: keys only to the processes started since that step.
        refuse(isinstance(spec['programs'], str) and re.fullmatch('[a-z0-9-]{1,40}', spec['programs']),
               where + ': wizard programs is the name of an earlier step')
        refuse('focus' in spec and 'pages' not in spec,
               where + ': wizard programs needs a focus pattern (pages name their process with pid)')
    if 'owned' in spec:
        # fx-b4inst: only the dialogs of the installer's processes, never the window that owns them.
        refuse(spec['owned'] is True and 'programs' in spec and 'pages' not in spec,
               where + ': wizard owned is true and needs programs (pages already follow owned windows)')
    pages = spec.get('pages')
    if pages is not None:
        # fx-acc1: page-driven wizard. Each shown window of the installer's
        # process that has an owner (its wizard pages, its progress window)
        # is a page, named by the first spec whose title expression matches
        # the record's title token (and its modal flag when given).
        refuse(isinstance(pages, list) and 1 <= len(pages) <= 24, where + ': wizard pages is a list of 1..24 page specs')
        refuse(isinstance(spec.get('pid'), str) and re.fullmatch('[a-z][a-z0-9_]{0,31}', spec['pid']),
               where + ': wizard pages need pid, the variable holding the installer process id')
        refuse('press_when' not in spec and 'keys' not in spec and 'then' not in spec and 'max' not in spec,
               where + ': wizard pages replace press_when, keys, then and max')
        names = set()
        for page in pages:
            refuse(isinstance(page, dict) and not set(page) - PAGE_KEYS and isinstance(page.get('name'), str)
                   and re.fullmatch('[a-z0-9-]{1,24}', page['name']) and page['name'] not in names,
                   where + ': wizard page keys ' + ', '.join(sorted(PAGE_KEYS)) + ' with a unique name [a-z0-9-]')
            names.add(page['name'])
            refuse(isinstance(page.get('title'), str) and page['title'], where + ': wizard page %s: title expression' % page['name'])
            try:
                re.compile(page['title'])
            except re.error as error:
                raise res.Refusal('acceptance case: %s: wizard page %s: invalid title expression: %s' % (where, page['name'], error)) from error
            refuse(page.get('modal') in (None, True, False), where + ': wizard page %s: modal is a boolean' % page['name'])
            keys = page.get('keys', [])
            refuse(isinstance(keys, list) and len(keys) <= 8, where + ': wizard page %s: keys is a list of up to 8 chords' % page['name'])
            for k in keys:
                try:
                    chord(k)
                except ValueError as error:
                    raise res.Refusal('acceptance case: %s: wizard page %s: %s' % (where, page['name'], error)) from error
            refuse(type(page.get('timeout', 60)) in (int, float) and 10 <= page.get('timeout', 60) <= 3600,
                   where + ': wizard page %s: timeout 10..3600 s' % page['name'])
        for key, low, high in (('page_timeout', 10, 3600), ('retry', 5, 600)):
            if key in spec:
                refuse(type(spec[key]) in (int, float) and low <= spec[key] <= high, '%s: wizard %s %s..%s s' % (where, key, low, high))
        refuse(type(spec.get('max_retries', 2)) is int and 0 <= spec.get('max_retries', 2) <= 5, where + ': wizard max_retries 0..5')
    region = spec.get('region')
    refuse(region is None or isinstance(region, list) and len(region) == 4 and all(type(v) is int and v >= 0 for v in region),
           where + ': wizard region [x, y, w, h]')


def validate_close_programs(spec, where, earlier):
    """fx-endsession round 2: the `close_programs` step (module docstring)."""
    refuse(isinstance(spec, dict) and not set(spec) - CLOSE_KEYS, where + ': close_programs keys ' + ', '.join(sorted(CLOSE_KEYS)))
    refuse(spec.get('since') is None or isinstance(spec['since'], str) and spec['since'] in earlier,
           where + ': close_programs since names an earlier step')
    keys = spec.get('keys', ['alt+f4'])
    refuse(isinstance(keys, list) and 1 <= len(keys) <= 4, where + ': close_programs keys is a list of 1..4 chords')
    for k in keys:
        try:
            chord(k)
        except ValueError as error:
            raise res.Refusal('acceptance case: %s: close_programs: %s' % (where, error)) from error
    for key, low, high in (('idle', 0.5, 120), ('quiet', 0, 120), ('grace', 0, 600), ('focus_stable', 0, 600)):
        if key in spec:
            refuse(type(spec[key]) in (int, float) and low <= spec[key] <= high,
                   '%s: close_programs %s %s..%s s' % (where, key, low, high))
    for key in ('max', 'front_max'):
        if key in spec:
            refuse(type(spec[key]) is int and 1 <= spec[key] <= 32, '%s: close_programs %s 1..32' % (where, key))
    if 'small_px' in spec:
        refuse(type(spec['small_px']) is int and 0 <= spec['small_px'] <= 1 << 20, where + ': close_programs small_px 0..1048576')
    region = spec.get('region')
    refuse(region is None or isinstance(region, list) and len(region) == 4 and all(type(v) is int and v >= 0 for v in region),
           where + ': close_programs region [x, y, w, h]')


def validate_case(case, root=ROOT):
    if 'guests' in case:
        import lan_runner
        return lan_runner.validate(case, root)
    refuse(case.get('kind') == KIND and case.get('probe') == KIND, 'kind and probe are "acceptance"')
    extra = sorted(set(case) - CASE_KEYS)
    refuse(not extra, 'refused keys: ' + ', '.join(extra))
    if 'play_gate' in case:
        spec = case['play_gate']
        refuse(isinstance(spec, dict) and set(spec) == {'manifest', 'record', 'serial', 'identity'} and
               all(isinstance(v, str) and v for v in spec.values()), 'private sustained-play capture reference')
    refuse(isinstance(case.get('id'), str) and re.fullmatch('[a-z0-9-]{1,48}', case['id']), 'id [a-z0-9-]')
    refuse(type(case.get('item')) is int and 1 <= case['item'] <= 20, 'item is the trial list number')
    refuse(isinstance(case.get('title'), str) and case['title'], 'title')
    refuse(type(case.get('timeout')) is int and 30 <= case['timeout'] <= 7200, 'timeout 30..7200 s')
    refuse(case.get('expected') == {'evidence_kind': KIND}, 'expected is {"evidence_kind": "acceptance"}')
    if 'browser_download' in case:
        import browser_download
        refuse(case.get('profile')=='qemu-t23' and case.get('devices',{}).get('network')=='i82559er', 'browser_download requires qemu-t23 and i82559er')
        try:browser_download.validate(case['browser_download'])
        except ValueError as error:raise res.Refusal(str(error)) from error
    if 'selftest' in case:
        try:
            acceptance_selftest.validate(case)
        except ValueError as error:
            raise res.Refusal(str(error)) from error
    refuse(type(case.get('blocking', True)) is bool, 'blocking is a boolean')
    budget = case.get('serial_log_bytes', res.LOG_CAP)
    refuse(type(budget) is int and res.LOG_CAP <= budget <= 16 * 1024**2,
           'serial_log_bytes: integer 4..16 MiB')
    refuse(case.get('gate') is None or type(case['gate']) is bool or isinstance(case['gate'], str), 'gate: true or a check name')
    devices = case.get('devices', {})
    refuse(isinstance(devices, dict) and set(devices) <= {'optical', 'network'}, 'devices: optical, network')
    refuse(devices.get('optical') in (None, 'empty', 'install-media'),
           'devices.optical is "empty" (media come from steps) or "install-media" (staged installer CD)')
    # fx-acc28: "install-media" is generated only by dos_calibrate.bootstrap for
    # a plan staged on the CD (dos_games.media_optical); installer cases and
    # explorations must equal that generated recipe (checked below and in
    # dos_calibrate.validate_case), and the stager writes the file.
    refuse(devices.get('network') in NICS, 'devices.network: ' + ', '.join(n for n in NICS if n))
    if 'fixtures' in case or 'fault' in case:
        # fx-dosclose round 2: one generated USB stick and, on it, a block-
        # backend fault armed after a serial marker (fault_arm.py); a fault
        # armed at open would fire during the boot.
        fixtures = case.get('fixtures')
        refuse(isinstance(fixtures, list) and len(fixtures) == 1 and isinstance(fixtures[0], dict) and
               fixtures[0].get('generator') == 'mkfs.fat' and fixtures[0].get('transport') == 'usb',
               'fixtures: exactly one USB mkfs.fat stick')
        if 'fault' in case:
            import fault_arm
            refuse(fault_arm.armed(case), 'fault: only a fault armed after a serial marker')
            refuse(fault_arm.validate(case)['target'] == 'usb', 'fault: the USB stick')
    if 'dos_batchpause' in case:
        refuse(case['dos_batchpause'] is True and case.get('profile') == 'qemu-t23',
               'dos_batchpause requires true and qemu-t23')
    # fx-cfgloss: the Win32 rewrite-and-restart fixture (scripts/test/cfgloss_fixture.py).
    if 'cfgloss' in case:
        refuse(case['cfgloss'] is True and case.get('profile') == 'qemu-t23',
               'cfgloss requires true and qemu-t23')
    if 'dos_extenders' in case:
        refuse({k:v for k,v in case.items() if k not in ('_run_id','_prune_keep')} == dos_extender_matrix.cases()[0],
               'DOS extenders require the complete pinned probe recipe')
    if 'dos_install' in case:
        try:
            spec = case['dos_install']
            refuse(isinstance(spec, dict) and isinstance(spec.get('title'), str), 'dos_install title')
            title, _ = dos_games.title_for(spec['title'], root)
            recipe = dos_games.installation_case(title, dos_games.installation_plans(root)[title['id']])
            refuse('dos_install' in recipe and {k: v for k, v in case.items() if k not in ('_run_id', '_prune_keep')} == recipe,
                   'DOS installer case must use the complete promoted recipe (dos_games.py write-cases)')
            import dos_calibrate
            reviewed = dos_calibrate.installation_steps(spec)
            dos_calibrate.validate(reviewed, dos_games.installation_plans(root)[title['id']])
            refuse(dos_calibrate.steps_identity(reviewed) == spec['steps_identity'], 'promoted installer step identity mismatch')
        except (ValueError, OSError, KeyError, TypeError) as error:
            raise res.Refusal(str(error)) from error
    if 'dos_game' in case:
        spec = case['dos_game']
        refuse(isinstance(spec, dict) and set(spec) in ({'title', 'role'}, {'title', 'role', 'video_mode'}) and spec['role'] in ('single', 'host', 'join'), 'dos_game title/role')
        try:
            title, _ = dos_games.title_for(spec['title'], root)
        except (ValueError, OSError) as error:
            raise res.Refusal(str(error)) from error
        refuse(spec['role'] == 'single' or title['lan'] is not None, 'IPX title required')
        try:
            recipe = dos_games.acceptance_case(title, spec['role'], dos_games.video_mode(spec))
        except (ValueError, OSError) as error:
            raise res.Refusal(str(error)) from error
        refuse({k: v for k, v in case.items() if k not in ('_run_id', '_prune_keep', '_lan')} == recipe,
               'DOS title case must use the complete menu/screen/audio/gameplay/exit recipe (dos_games.py write-cases)')
    if '_lan' in case:
        import lan_runner
        lan_runner.validate_network(case['_lan'])
        refuse(devices.get('network') is not None and
               (case.get('dos_game', {}).get('role') in ('host', 'join') or 'lan_fixture' in case), 'LAN network requires paired fixture')
    if 'lan_fixture' in case:
        import lan_live
        lan_live.validate_guest(case)
    if 'winsock_probe' in case:
        import winsock_probe
        winsock_probe.validate(case)
    if 'disk_resize' in case:
        import disk_resize
        disk_resize.validate(case)
    if 'disk_grow' in case:
        # fx-hlspace: the run's own larger disk, staged before the first boot (disk_resize.stage_grow).
        import disk_resize
        disk_resize.validate_grow(case)
    media = case.get('media', {})
    refuse(isinstance(media, dict) and len(media) <= 6, 'media: at most 6 generated images')
    for name, spec in media.items():
        refuse(re.fullmatch('[a-z0-9-]{1,16}', name) and isinstance(spec, dict), 'media names [a-z0-9-]')
        refuse(spec.get('generator') == 'xorriso' and set(spec) <= {'generator', 'level', 'joliet', 'volume_sequence', 'label', 'seed', 'content', 'source', 'image', 'env'},
               'media are xorriso images: level, joliet, volume_sequence, label, content, source, image, env')
        # fx-hlacc3 round 3: an image may name an environment variable that
        # replaces its path at run time (same legacy/local or build/lead-scratch rule).
        refuse('env' not in spec or ('image' in spec and isinstance(spec['env'], str) and re.fullmatch('CIUKI_[A-Z0-9_]+', spec['env'])),
               'media env (CIUKI_<NAME>) goes with image only')
        # fx-acc1: content "is5" is the InstallShield 5 test medium (iso_fixtures.is5_files).
        # fx-inst-acceptance: "installers" is the authored installer CD (iso_fixtures.installer_files);
        # "local" masters a directory of lawful or owner-supplied installers (source) at run time.
        # fx-betacases: "win16" is the Win16 installer CD (iso_fixtures.win16_files).
        refuse(spec.get('content') in (None, 'is5', 'installers', 'win16', 'local'),
               'media content: is5, installers, win16, local or the default fixture tree')
        refuse((spec.get('content') == 'local') == ('source' in spec) and
               ('source' not in spec or iso_fixtures.LOCAL_SOURCE.fullmatch(str(spec['source'])) and '..' not in Path(spec['source']).parts),
               'media source (a directory below legacy/local or build/downloads/win32) goes with content local only')
        # fx-hlacc: "image" attaches an existing local disc image in place (content/source unused).
        refuse(spec.get('image') is None or (isinstance(spec['image'], str) and 'content' not in spec and 'source' not in spec
               and re.fullmatch(r'(?:legacy/local|build/lead-scratch)/[A-Za-z0-9._/-]+\.iso', spec['image'])
               and '..' not in spec['image'].split('/')), 'media image is legacy/local/ or build/lead-scratch/ <path>.iso')
        refuse(spec.get('volume_sequence') is None or type(spec['volume_sequence']) is int and 0 <= spec['volume_sequence'] <= 0xFFFF,
               'media volume_sequence 0..65535')
    refuse(not media or devices.get('optical') == 'empty', 'media need devices.optical "empty"')
    refuse(type(case.get('resets', 0)) is int and 0 <= case.get('resets', 0) <= 3, 'resets 0..3')
    patterns(case.get('forbid'), 'forbid')
    pending = case.get('pending')
    payloads = case.get('private_payloads')
    if 'private_payloads' in case:
        refuse(isinstance(payloads, list) and bool(payloads) and all(
            isinstance(p, str) and p.startswith('/Programs/') and
            not p.casefold().startswith('/programs/installers/') and
            len(p) <= private_payloads.PATH_MAX and
            all(part and part not in ('.', '..') for part in p.split('/')[1:]) and
            all(32 <= ord(c) <= 126 and c not in '\\:*?"<>|' for c in p) for p in payloads),
            'private_payloads: nonempty list of absolute /Programs/ file paths')
    if pending is not None:
        refuse(isinstance(pending, dict) and set(pending) <= {'directive', 'requires', 'reason', 'blocking', 'intact',
                                                              'host_tests', 'evidence_gates'} and pending.get('reason')
               and isinstance(pending.get('requires', []), list), 'pending: directive, requires (paths), reason')
        refuse(type(pending.get('blocking', False)) is bool, 'pending.blocking: boolean')
        # fx-secusers2: named evidence, never for a required (blocking) pending case.
        if 'host_tests' in pending or 'evidence_gates' in pending:
            tests, gates = pending.get('host_tests'), pending.get('evidence_gates', [])
            refuse(isinstance(tests, list) and bool(tests) and len(set(map(str, tests))) == len(tests) and
                   all(isinstance(t, str) and PENDING_HOST_TEST.fullmatch(t) for t in tests),
                   'pending.host_tests: unique tests/host/<dir>/test_<name>.py[::Class[.method]]')
            refuse(isinstance(gates, list) and len(set(map(str, gates))) == len(gates) and
                   all(isinstance(g, str) and PENDING_GATE.fullmatch(g) and g != 'host-sweep' for g in gates),
                   'pending.evidence_gates: unique release gate ids (host-sweep is implied)')
            refuse(not pending.get('blocking', False), 'pending.host_tests: a blocking pending case is never counted through evidence')
        # fx-scstart: required private files whose structure is checked before the run.
        intact = pending.get('intact', [])
        refuse(isinstance(intact, list) and all(
            isinstance(entry, dict) and set(entry) == {'path', 'format'} and entry['path'] in pending.get('requires', [])
            and entry['format'] in media_integrity.FORMATS for entry in intact),
            'pending.intact: [{"path": one of pending.requires, "format": %s}]' % '|'.join(media_integrity.FORMATS))
    base = case.get('base_image')
    if base is not None:
        # fx-hlacc3: a relative image path (never a workstation path in a
        # tracked suite), an optional environment override and the reason.
        refuse(isinstance(base, dict) and set(base) <= {'path', 'env', 'reason'} and isinstance(base.get('path'), str)
               and re.fullmatch(r'build/[A-Za-z0-9._/-]+\.img', base['path']) and '..' not in base['path'].split('/')
               and isinstance(base.get('reason'), str) and base['reason']
               and (base.get('env') is None or isinstance(base['env'], str) and re.fullmatch('CIUKI_[A-Z0-9_]{1,40}', base['env'])),
               'base_image: path build/<name>.img, optional env CIUKI_<NAME>, reason')
        # fx-hlacc3 round 2: such a case is judged on its final disk; an
        # `installed` count of files the run added has no meaning there.
        refuse('installed' not in (case.get('disk') or {}), 'base_image: disk.installed counts added files; a base-image case checks disk.files')
    steps = expand_steps(case.get('steps', []))
    refuse(isinstance(case.get('steps', []), list) and (steps or pending), 'steps (or a pending declaration)')
    refuse('selftest' in case or all(not isinstance(s, dict) or s.get('template') != 'boot-selftest' for s in case.get('steps', [])),
           'boot-selftest requires selftest evidence')
    names, captured, checks = set(), {media_var(n) for n in media}, set()
    reset_armed = shutdown_armed = False
    for index, step in enumerate(steps):
        where = 'step %d' % index
        refuse(isinstance(step, dict) and not set(step) - STEP_KEYS, where + ': keys ' + ', '.join(sorted(STEP_KEYS)))
        name = step.get('name')
        refuse(isinstance(name, str) and re.fullmatch('[a-z0-9-]{1,40}', name) and name not in names, where + ': unique name [a-z0-9-]')
        names.add(name); where = 'step ' + name
        refuse(isinstance(step.get('check', 'main'), str) and re.fullmatch('[a-z0-9-]{1,24}', step.get('check', 'main')),
               where + ': check name [a-z0-9-]')
        checks.add(step.get('check', 'main'))
        waits = patterns(step.get('wait'), where + ' wait')
        fails = patterns(step.get('fail'), where + ' fail')
        since = step.get('since', 'cursor')
        refuse(since in SINCE or isinstance(since, str) and since in names and since != name,
               where + ': since cursor|boot|case or an earlier step name')
        refuse(step.get('wait_event') in (None, *EVENTS), where + ': wait_event RESET|SHUTDOWN')
        refuse(not (step.get('wait') and step.get('wait_event')), where + ': wait or wait_event')
        refuse(step.get('arm') in (None, 'reset', 'shutdown'), where + ': arm reset|shutdown')
        reset_armed |= step.get('arm') == 'reset'
        # sec-user-06: a power cut (QMP system_reset) arms its own reset.
        reset_armed |= any('power_cut' in a for a in [*step.get('actions', []), *step.get('fallback', {}).get('actions', [])])
        shutdown_armed |= step.get('arm') == 'shutdown'
        refuse(step.get('wait_event') != 'RESET' or reset_armed, where + ': wait_event RESET needs an earlier arm reset')
        refuse(step.get('wait_event') != 'SHUTDOWN' or shutdown_armed, where + ': wait_event SHUTDOWN needs an earlier arm shutdown')
        for key, high in (('timeout', 3600), ('settle', 120)):
            if key in step:
                refuse(type(step[key]) in (int, float) and 0 <= step[key] <= high, '%s: %s 0..%s s' % (where, key, high))
        for action in step.get('actions', []):
            validate_action(action, where)
        validate_private(steps, index, where)
        fallback = step.get('fallback')
        if fallback is not None:
            refuse(isinstance(fallback, dict) and set(fallback) <= {'actions', 'timeout', 'counts_as'} and fallback.get('actions'),
                   where + ': fallback actions, timeout, counts_as')
            refuse(fallback.get('counts_as', 'fail') in ('pass', 'fail'), where + ': fallback counts_as pass|fail')
            refuse(type(fallback.get('timeout', 0)) in (int, float) and 0 <= fallback.get('timeout', 0) <= 3600,
                   where + ': fallback timeout 0..3600 s')
            refuse(step.get('wait') or step.get('wait_event'), where + ': a fallback needs a wait')
            for action in fallback['actions']:
                validate_action(action, where + ' fallback')
        if 'wizard' in step:
            validate_wizard(step['wizard'], where)
            refuse(step.get('wait'), where + ': a wizard needs the wait that ends it')
            family = step['wizard'].get('programs')
            refuse(family is None or family in names and family != name,
                   where + ': wizard programs names an earlier step: %s' % family)
        if 'close_programs' in step:
            validate_close_programs(step['close_programs'], where, names - {name})
            refuse(not step.get('wait') and not step.get('wait_event') and 'wizard' not in step and fallback is None,
                   where + ': close_programs ends by itself: no wait, wait_event, wizard or fallback')
        settle = step.get('screen_settle')
        refuse(settle is None or isinstance(settle, dict) and set(settle) <= {'stable', 'timeout', 'changed', 'region', 'small_px'},
               where + ': screen_settle stable, timeout, changed, region, small_px')
        if settle and 'small_px' in settle:
            refuse(type(settle['small_px']) is int and 0 < settle['small_px'] <= 1 << 20,
                   where + ': screen_settle small_px 1..1048576')
        screen = step.get('screen')
        refuse(screen is None or isinstance(screen, dict) and set(screen) <= {'geometry', 'desktop', 'region', 'sha256', 'indexed_ddraw'}, where + ': screen geometry, desktop, region, sha256, indexed_ddraw')
        if 'dismiss_low_resources' in step:
            anchor = step['dismiss_low_resources']
            refuse(isinstance(anchor, str) and any(s['name'] == anchor and s.get('wait') for s in steps[:index]),
                   where + ': dismiss_low_resources names an earlier serial wait')
            refuse(screen is not None and screen.get('desktop', True) is True,
                   where + ': dismiss_low_resources requires a desktop screen check')
        if screen and 'indexed_ddraw' in screen:
            indexed = screen['indexed_ddraw']
            refuse(isinstance(indexed, dict) and set(indexed) == {'width', 'height', 'cycled'}
                   and type(indexed['width']) is int and type(indexed['height']) is int
                   and (indexed['width'], indexed['height']) in ((320, 200), (640, 480))
                   and type(indexed['cycled']) is bool and screen.get('desktop') is False
                   and not {'region', 'sha256'} & set(screen), where + ': indexed_ddraw 320x200|640x480 and cycled boolean, desktop false')
        if screen and 'sha256' in screen:
            refuse(isinstance(screen['sha256'], str) and re.fullmatch('[0-9a-f]{64}', screen['sha256']), where + ': screen SHA-256')
            region = screen.get('region')
            refuse(isinstance(region, list) and len(region) == 4 and all(type(v) is int and 0 <= v <= 2048 for v in region) and min(region[2:]) > 0,
                   where + ': bounded nonempty screen region')
        refuse(step.get('on_fail', 'stop') in ('stop', 'continue'), where + ': on_fail stop|continue')
        refuse(type(step.get('required', True)) is bool, where + ': required boolean')
        refuse('known_failure' not in step or isinstance(step['known_failure'], dict) and step['known_failure'].get('directive')
               and step['known_failure'].get('on', 'any') in KNOWN_ON,
               where + ': known_failure {"directive": ..., "on": any|pattern|timeout|screen}')
        for key in ('requires', 'unless'):
            refuse(isinstance(step.get(key, []), list), where + ': %s is a list of step names' % key)
            for need in step.get(key, []):
                refuse(need in names and need != name, where + ': %s names an earlier step: %s' % (key, need))
        if step.get('wizard', {}).get('pid'):
            refuse(step['wizard']['pid'] in captured, where + ': wizard pid <<%s>> is not captured by an earlier step' % step['wizard']['pid'])
        if 'when' in step:
            when = step['when']
            refuse(isinstance(when, dict) and when, where + ': when maps captured variables to patterns')
            for var, pattern in when.items():
                refuse(var in captured, where + ': when <<%s>> is not captured by an earlier wait' % var)
                compile_pattern(pattern, where + ' when ' + var)
                refuse(not PLACEHOLDER.search(pattern), where + ': when patterns take no <<placeholders>>')
        texts = [*waits, *fails, *(step.get('wizard', {}).get(k) for k in ('press_when', 'close_when') if step.get('wizard', {}).get(k))]
        own = set()
        for pattern in waits:
            for match in PLACEHOLDER.finditer(pattern):
                refuse(match[1] in captured or match[1] in own, where + ': <<%s>> is not captured by an earlier wait' % match[1])
            own |= set(GROUP.findall(pattern))
        for pattern in texts[len(waits):]:
            for match in PLACEHOLDER.finditer(pattern):
                refuse(match[1] in captured | own, where + ': <<%s>> is not captured by an earlier wait' % match[1])
        captured |= own
    cuts = sum(1 for s in steps for a in [*s.get('actions', []), *s.get('fallback', {}).get('actions', [])] if 'power_cut' in a)
    refuse(cuts <= case.get('resets', 0), 'each power_cut needs one of the case\'s resets')
    for media_name in (a['media'].get('insert') for s in steps for a in [*s.get('actions', []), *s.get('fallback', {}).get('actions', [])] if 'media' in a):
        refuse(media_name is None or media_name in media, 'media insert names a declared image: ' + str(media_name))
    for key, allowed in (('assertions', ASSERTION_KEYS), ('figures', FIGURE_KEYS)):
        refuse(isinstance(case.get(key, []), list), key + ' is a list')
        seen = set()
        for item in case.get(key, []):
            refuse(isinstance(item, dict) and not set(item) - allowed and isinstance(item.get('name'), str) and item['name'] not in seen,
                   key + ': unique names, keys ' + ', '.join(sorted(allowed)))
            seen.add(item['name'])
            compile_pattern(item.get('pattern'), key + ' ' + item['name'])
            for match in PLACEHOLDER.finditer(item['pattern']):
                refuse(match[1] in captured, '%s %s: <<%s>> is never captured' % (key, item['name'], match[1]))
            for bound in ('from', 'to'):
                refuse(item.get(bound) in (None, 'end', 'start') or item.get(bound) in names, '%s %s: %s names a step' % (key, item['name'], bound))
            if key == 'figures':
                refuse(item.get('reducer', 'lines') in REDUCERS, 'figure reducer: ' + ', '.join(REDUCERS))
                refuse(type(item.get('page', True)) is bool, 'figure %s: page is a boolean' % item['name'])
            else:
                refuse(type(item.get('tcg_user_work', False)) is bool, 'tcg_user_work is a boolean')
                refuse(not item.get('tcg_user_work') or case.get('profile', '').startswith('qemu-'),
                       'tcg_user_work applies only to a QEMU profile')
                refuse(('min' in item) or ('max' in item), 'assertion %s: min and/or max' % item['name'])
                refuse('known_failure' not in item or isinstance(item['known_failure'], dict) and item['known_failure'].get('directive'),
                       'assertion %s: known_failure {"directive": ...}' % item['name'])
                checks.add(item.get('check', 'main'))
    if 'disk_resize' in case:
        checks.add('resize-disk')   # fx-accresize: the overlay evidence row (disk_resize.verify)
    disk = case.get('disk')
    if disk is not None:
        refuse(isinstance(disk, dict) and set(disk) <= DISK_KEYS and any(disk.get(k) for k in DISK_EVIDENCE),
               'disk: ' + ', '.join(sorted(DISK_KEYS)) + '; at least one of ' + ', '.join(DISK_EVIDENCE))
        refuse(type(disk.get('menu_links', True)) is bool and (disk.get('menu_links', True) or 'menu_link_target' not in disk),
               'disk: menu_links is a boolean; false (no Start-menu link expected) excludes menu_link_target')
        refuse(isinstance(disk.get('files', []), list), 'disk.files is a list')
        refuse('profile_uid' not in disk or type(disk['profile_uid']) is int and 0 <= disk['profile_uid'] < 2**32,
               'disk.profile_uid: the initiating session account uid')
        for row in disk.get('files', []):
            refuse(isinstance(row, dict) and set(row) <= {'path', 'size', 'sha256'} and isinstance(row.get('path'), str), 'disk.files rows')
        validate_disk_absence(disk)
        refuse('installed' not in disk or isinstance(disk['installed'], dict) and set(disk['installed']) <= {'min_files', 'skip'} and
               type(disk['installed'].get('min_files')) is int and disk['installed']['min_files'] >= 1 and
               isinstance(disk['installed'].get('skip', []), list) and all(isinstance(s, str) and s for s in disk['installed'].get('skip', [])),
               'disk.installed: {"min_files": N >= 1, "skip": [path component, ...]}')
        checks.add(disk.get('check', 'disk'))
    items = case.get('items')
    if items is not None:
        refuse(isinstance(items, dict) and items and all(re.fullmatch('[1-9][0-9]?', k) and isinstance(v, list) and v for k, v in items.items()),
               'items maps trial list numbers to check names')
        refuse(str(case['item']) in items, 'items includes the case item')
        for number, names_ in items.items():
            refuse(all(n in checks for n in names_), 'items %s: unknown check' % number)
    if isinstance(case.get('gate'), str):
        refuse(case['gate'] in checks, 'gate names a check')
    return KIND


# fx-accuninst: an uninstall proves absence. `absent` and `registry_absent`
# are expressions over the run's C: paths and committed hive keys,
# `text_absent` over one file's text (the native Programs registry root),
# `nested_absent` over paths inside a nested FAT image (the unified DOS base).
# fx-inst-acceptance: `registry_present` is the positive twin of `registry_absent`:
# every expression must match at least one committed hive key (an installer's
# Uninstall key survived the restart).
DISK_KEYS = {'check', 'files', 'menu_link_target', 'menu_links', 'required',
             'absent', 'registry_absent', 'registry_present', 'text_absent', 'nested_absent', 'unchanged', 'dos_c', 'installed', 'profile_uid'}
DISK_EVIDENCE = ('files', 'absent', 'registry_absent', 'registry_present', 'text_absent', 'nested_absent', 'unchanged', 'dos_c', 'installed')
C_PATH = r'C:\\[^\x00-\x1f]+'


def validate_disk_absence(disk):
    for key in ('absent', 'registry_absent', 'registry_present'):
        rows = disk.get(key, [])
        refuse(isinstance(rows, list) and len(rows) <= 32, 'disk.%s is a list of up to 32 expressions' % key)
        for pattern in rows:
            compile_pattern(pattern, 'disk.' + key)
    rows = disk.get('text_absent', [])
    refuse(isinstance(rows, list) and len(rows) <= 8, 'disk.text_absent is a list of up to 8 rows')
    for row in rows:
        refuse(isinstance(row, dict) and set(row) == {'path', 'pattern'} and isinstance(row['path'], str)
               and re.fullmatch(r'C:\\[^\x00-\x1f]+', row['path']), 'disk.text_absent rows: path (C:\\...), pattern')
        compile_pattern(row['pattern'], 'disk.text_absent')
    nested = disk.get('nested_absent')
    if nested is not None:
        refuse(isinstance(nested, dict) and set(nested) == {'image', 'paths'} and isinstance(nested['image'], str)
               and re.fullmatch(r'C:\\[^\x00-\x1f]+', nested['image']) and isinstance(nested['paths'], list)
               and 1 <= len(nested['paths']) <= 16
               and all(isinstance(p, str) and re.fullmatch(r'C:\\[^\x00-\x1f]+', p) for p in nested['paths']),
               'disk.nested_absent: image (C:\\...), paths (1..16, C:\\... inside the image)')
    # fx-accuninst G10: `unchanged` C: files the run must leave byte-identical
    # (the unified base); `dos_c` {absent, present} paths on the desktop DOS
    # Box's C: (base plus the user's journal, dos_games.desktop_c).
    rows = disk.get('unchanged', [])
    refuse(isinstance(rows, list) and len(rows) <= 16 and all(isinstance(p, str) and re.fullmatch(C_PATH, p) for p in rows),
           'disk.unchanged: up to 16 C:\\ paths')
    dos_c = disk.get('dos_c')
    if dos_c is not None:
        refuse(isinstance(dos_c, dict) and dos_c and set(dos_c) <= {'absent', 'present'} and
               all(isinstance(v, list) and len(v) <= 16 and all(isinstance(p, str) and re.fullmatch(C_PATH, p) for p in v)
                   for v in dos_c.values()) and any(dos_c.values()),
               'disk.dos_c: absent/present lists of C:\\ paths on the DOS Box C:')


def disk_probe(spec, case=None):
    """The absence probes win32_inventory.overlay_delta runs on the run's C:.
    fx-hlacc3 round 2: a case with a base_image also asks for the state of
    the final disk (its files and every Start-menu link): what it needs was
    installed before the run, so the run's delta cannot show it."""
    if not spec:
        return None
    probe = {k: spec[k] for k in ('absent', 'registry_absent', 'registry_present', 'text_absent', 'nested_absent', 'dos_c') if spec.get(k)}
    # fx-instexit: the path probes resolve the initiating account's session
    # views (win32_inventory.probe), as the `files` rows do in disk_check.
    if probe and 'profile_uid' in spec:
        probe['profile_uid'] = spec['profile_uid']
    if case is not None and case.get('base_image'):
        probe['state'] = {'files': [f['path'] for f in spec.get('files', [])], 'menu_links': spec.get('menu_links', True)}
    return probe or None


def selector(case):
    """Acceptance cases are normal boots: no fw_cfg request."""
    return None


def qemu_args(case):
    """Extra QEMU arguments for the declared devices (appended by run.qemu_args)."""
    devices = case.get('devices', {})
    if 'browser_download' in case:devices={**devices,'network':None}  # run.py supplies guestfwd NIC
    args = []
    if devices.get('network'):
        # The T23's NIC model on a restricted user network: DHCP from slirp,
        # no route to the host or the internet.
        if '_lan' in case:
            import lan_runner
            lan_runner.validate_network(case['_lan'])
            network = case['_lan']
            netdev = lan_runner.netdev(network)
            mac = network['mac']
        elif '_update' in case:
            # fx-updatedist round 3: the same restricted network with the update fixture's two relays.
            import update_scenario
            netdev, mac = update_scenario.netdev(case), '52:54:00:12:34:56'
        else:
            netdev, mac = 'user,id=ciuknet0,restrict=on', '52:54:00:12:34:56'
        args += ['-netdev', netdev, '-device', devices['network'] + ',netdev=ciuknet0,mac=' + mac + ',romfile=']
    if devices.get('optical') == 'empty':
        # The T23 CD drive is the secondary master (channel 1 unit 0). A
        # backend without a file is an empty drive (no medium); the explicit
        # ide-cd also suppresses QEMU's default CD-ROM, and QMP media actions
        # address the backend by its id.
        args += ['-drive', 'if=none,id=ciuki-optical,readonly=on',
                 '-device', 'ide-cd,drive=ciuki-optical,bus=ide.1,unit=0']
    elif devices.get('optical') == 'install-media':
        # fx-acc28: the same drive with the installer CD that
        # dos_games.stage_install_media writes into the run directory (the
        # QEMU working directory) before the launch.
        import dos_games
        args += ['-drive', 'file=' + dos_games.INSTALL_MEDIA_ISO + ',format=raw,if=none,readonly=on,id=ciuki-optical',
                 '-device', 'ide-cd,drive=ciuki-optical,bus=ide.1,unit=0']
    if '_update' in case:
        import update_scenario
        args += update_scenario.qemu_args(case)
    return args


# ---- timeline ----------------------------------------------------------------

def blocked_split(rows, pid, tid, start, end):
    """fx-acc10: what the window's thread was blocked in, for the record only
    (the classification above stays fail-closed). Sums the overlapping
    `[win32] activity` windows of pid/tid: blocked_ms, wait_ms (blocked in a
    declared wait: WaitFor*, Sleep, a USER receive or poll, a service wait)
    and the longest completed calls (`longest=<name>:<op>:<action>:<ms>`,
    with `@<peer>` for an IPC call whose record names its peer process).
    Records of images before fx-acc10 have no wait_ms: None."""
    blocked = waited = 0; known = True; calls = {}
    for row in rows:
        if not row['text'].startswith('[win32] activity '):
            continue
        f = dict(re.findall(r'\b([a-z_]+)=([^ ]+)', row['text']))
        if f.get('pid') != pid or f.get('tid') != tid:
            continue
        try:
            a, b = int(f['start_ms']), int(f['end_ms'])
        except (KeyError, ValueError):
            continue
        if b <= start or a >= end:
            continue
        try:
            blocked += int(f.get('blocked_ms', 0))
        except ValueError:
            pass
        if 'wait_ms' in f and f['wait_ms'].isdigit():
            waited += int(f['wait_ms'])
        else:
            known = False
        parts = f.get('longest', '').split(':')
        if len(parts) == 4 and parts[3].isdigit():
            # fx-q3ping: an IPC call names the process it waited on
            # (`peer=<pid>:<name>`), e.g. IPCReceive@registry. fx-q3kernel:
            # images before it printed the name field as the literal `%.15s`
            # (klog had no string precision); such a name is absent, so the
            # peer is named by its pid.
            name = parts[0]
            peer = f.get('peer', '').split(':', 1)
            if len(peer) == 2 and peer[1] and peer[1] != '-' and not peer[1].startswith('%'):
                name += '@' + peer[1]
            elif peer[0].isdigit() and peer[0] != '0':
                name += '@' + peer[0]
            calls[name] = max(calls.get(name, 0), int(parts[3]))
    return {'blocked_total_ms': blocked, 'declared_wait_ms': waited if known else None,
            'longest_calls': sorted(calls.items(), key=lambda kv: -kv[1])[:3]}


def responsiveness_gap(hit, lines):
    """Fail closed unless this window's thread was runnable, doing user work.

    Use guest times and kernel CPU/block counters. Host arrival time and the
    process's aggregate CPU share cannot establish what the UI thread did.
    """
    def fields(row):
        return dict(re.findall(r'\b([a-z_]+)=([^ ]+)', row['text']))
    def number(f, key):
        try:
            return int(f[key])
        except (KeyError, ValueError):
            return None
    gap = fields(hit)
    pid, window = gap.get('pid'), gap.get('window')
    result = {'line': hit['i'] + 1, 'pid': pid, 'window': window, 'classification': 'unattributed'}
    same_boot = [r for r in lines if r.get('boot') == hit.get('boot')]
    identities = [fields(r) for r in same_boot if r['i'] <= hit['i'] and
                  re.match(r'^\[user \d+\] \[desktop\] window-thread ', r['text']) and
                  fields(r).get('pid') == pid and fields(r).get('window') == window]
    start_ns = number(gap, 'sent_ns')
    recovered = next((fields(r) for r in same_boot if r['i'] > hit['i'] and
                      re.match(r'^\[user \d+\] \[desktop\] not-responding ', r['text']) and
                      fields(r).get('pid') == pid and fields(r).get('window') == window and
                      fields(r).get('state') == '0'), None)
    end_ns = number(recovered or {}, 'now_ns')
    if not identities or start_ns is None or not start_ns or end_ns is None or end_ns <= start_ns:
        return result
    tid = identities[-1].get('tid')
    start, end = start_ns / 1000000, end_ns / 1000000
    result.update(tid=tid, start_ms=start, end_ms=end)
    activity = []
    for row in same_boot:
        text = row['text']
        if not text.startswith('[win32] '):
            continue
        f = fields(row)
        if f.get('pid') != pid or f.get('tid') != tid:
            continue
        a, b = number(f, 'start_ms'), number(f, 'end_ms')
        if a is None or b is None or b <= start or a >= end:
            continue
        if text.startswith(('[win32] syscall-slow ', '[win32] syscall-suppressed ')):
            result.update(classification='ciukios-wait', evidence=row['i'] + 1, wait=f.get('wait', 'suppressed'))
            return result
        if text.startswith('[win32] activity '):
            user, kernel, blocked = (number(f, k) for k in ('user_ms', 'kernel_ms', 'blocked_ms'))
            if None in (user, kernel, blocked) or min(user, kernel, blocked) < 0 or b <= a or user + kernel > b - a + 1:
                return result
            if blocked:
                result.update(classification='ciukios-wait', evidence=row['i'] + 1, wait='blocked')
                result.update(blocked_split(same_boot, pid, tid, start, end))
                return result
            activity.append((a, b, user, kernel, f.get('task')))
    activity.sort()
    covered, user, kernel, tasks = start, 0, 0, set()
    for a, b, u, k, task in activity:
        # Long or overlapping aggregates cannot prove a gap's CPU split.
        if a > covered + 1 or b - a > 2000 or (covered > start and a < covered):
            return result
        fraction = (min(b, end) - max(a, start)) / (b - a)
        user += u * fraction; kernel += k * fraction
        tasks.add(task); covered = max(covered, b)
    result.update(user_ms=round(user, 3), kernel_ms=round(kernel, 3), blocked_ms=0)
    if covered < end or len(tasks) != 1 or None in tasks:
        return result
    # A drive/namespace hold from this kernel task is independent corroboration
    # of a system wait, even if the syscall finished outside the assertion.
    for row in same_boot:
        if row['i'] < hit['i'] or not row['text'].startswith('[storage] '):
            continue
        f = fields(row)
        if f.get('task', '').rsplit('#', 1)[-1] not in tasks:
            continue
        a, b = number(f, 'start_ms'), number(f, 'end_ms')
        if a is not None and b is not None and a < end and b > start and b - a > 250:
            result.update(classification='ciukios-wait', evidence=row['i'] + 1, wait='storage')
            return result
    if user > kernel and user >= (end - start) / 2:
        result['classification'] = 'tcg-user-work'
    return result



DUMP_HOST_SECONDS = 10.0
# fx-hlfinish: the task-dump request is QMP send-key Alt+SysRq+T with a hold-time of
# SYSRQ_HOLD_MS. QEMU ui/input.c qmp_send_key queues every press and release behind a
# delay of hold-time each, timed on QEMU_CLOCK_VIRTUAL (kbd_timer), while input-send-event,
# which sends every other key of this runner, bypasses that queue. Under -icount the virtual
# clock follows the guest's instructions (0.65 x host time in acc-hl 79aafa7d), so a fallback
# Enter sent 0.72 s after the request reached the guest between the Alt make QEMU re-sends
# when Print is released (hw/input/ps2.c: d4 b8 38) and the final Alt break. That Alt+Enter is
# the desktop's full-screen shortcut for a Win32 window (apps/desktop/shell.c desk_shell_key),
# so the installer's finish page never saw the key. Later stimuli wait until 2 x keys x
# hold-time of guest time has passed, with a margin for the rate estimate.
SYSRQ_KEYS = ('alt', 'print', 't')
SYSRQ_HOLD_MS = 100
SYSRQ_QUEUE_GUEST_SECONDS = 2 * len(SYSRQ_KEYS) * SYSRQ_HOLD_MS / 1000 + 0.4


class Timeline:
    """Serial lines of an acceptance boot sequence (run.py parser interface).

    Lines are kept with their host arrival time and boot number; a boot starts
    at each loader banner. A forbidden line is recorded as the failure; the
    runner raises it after a one-second grace that collects what follows."""
    def __init__(self, run_id, probe=KIND, forbid=(), clock=None, selftest=False, browser_download=False):
        self.run_id = run_id; self.probe = probe; self.clock = clock
        self.lines = []; self.boot = 0; self.boot_starts = []; self.dropped = 0
        self.records = []; self.terminal = None; self.not_run_subcases = []
        # T boots open a real DOS window (self-test.md, dos.window/return).
        # Its runtime DATA diagnostics share the self-test run; BEGIN/END
        # and other probe names still indicate an unexpected selected test.
        selftest_forbid = (r'^CIUKI_TEST (?!v=1 run=[0-9a-f]{8} seq=\d+ probe='
                           r'(?:selftest event=|vm-window event=DATA group=[a-z][a-z0-9_]* ))')
        base = tuple(selftest_forbid if selftest and p == r'^CIUKI_TEST '
                     else p for p in BASE_FORBID)
        if browser_download:
            # This isolated fixture boot deliberately uses f6:browser. Only
            # this run's nonterminal records are allowed; timeout/END fail.
            base=tuple((r'^CIUKI_TEST (?!v=1 run='+re.escape(run_id)+r' seq=[0-9]{6} probe=browser event=(?:BEGIN$|DATA ))')
                       if p==r'^CIUKI_TEST ' else r'^L:SELECT_SOURCE=(?!fw_cfg$)' if p==r'^L:SELECT_SOURCE=(?!menu$)' else p for p in base)
        self.forbid = [re.compile(p) for p in (*base, *forbid)]
        self.failure = None
        self.guest_time = GuestTime()

    def feed(self, raw):
        text = raw.removesuffix(b'\n').removesuffix(b'\r').decode('ascii', 'backslashreplace')
        if BOOT_LINE.match(text):
            self.boot += 1; self.boot_starts.append(len(self.lines))
        row = {'i': len(self.lines), 't': round(self.clock(), 3) if self.clock else None, 'boot': self.boot, 'text': text}
        self.guest_time.observe(row)
        if len(self.lines) < MAX_LINES:
            self.lines.append(row)
        else:
            self.dropped += 1
        if self.failure is None:
            for pattern in self.forbid:
                if pattern.match(text):
                    self.failure = {'line': row['i'] + 1, 'text': text[:240], 'pattern': pattern.pattern}
                    break
        return None

    def boot_start(self):
        return self.boot_starts[-1] if self.boot_starts else 0

    def find(self, pattern, start, end=None):
        compiled = pattern if hasattr(pattern, 'match') else re.compile(pattern)
        for row in self.lines[start:end]:
            match = compiled.match(row['text'])
            if match:
                return row, match
        return None, None

    def check(self, expected=None):
        if self.failure:
            raise EvidenceError(self.failure_reason())
        return True

    def failure_reason(self):
        f = self.failure
        return 'forbidden serial line %d: %s (pattern %s)' % (f['line'], f['text'], f['pattern'])


# ---- session -----------------------------------------------------------------

class Programs:
    """fx-endsession round 2: the Win32 processes of the current boot and what
    the desktop shows of them, read from the serial lines as they arrive.

    live: pid -> {pid, exe, line, windows}: started (`[win32] start`), not yet
    ended (`[win32] exit`); windows: the desktop's window id -> {state, title,
    owner} from its `window pid=` record (a closed window is dropped). focus:
    the last `focus pid=` record. A new boot (loader banner) empties all of
    it. changes counts every start, exit and window record of a process, so a
    caller can tell a quiet table from a moving one."""
    def __init__(self):
        self.scanned = 0; self.boot = None; self.live = {}; self.focus = None; self.changes = 0

    def scan(self, lines):
        for row in lines[self.scanned:]:
            if row['boot'] != self.boot:
                self.boot = row['boot']; self.live = {}; self.focus = None; self.changes += 1
            text = row['text']
            if text.startswith('[win32] start pid='):
                match = PROGRAM_START.match(text)
                if match:
                    self.live[match['pid']] = {'pid': int(match['pid']), 'exe': match['exe'], 'line': row['i'], 'windows': {}}
                    self.changes += 1
            elif text.startswith('[win32] exit pid='):
                match = PROGRAM_EXIT.match(text)
                if match and self.live.pop(match['pid'], None) is not None:
                    self.changes += 1
            elif text.startswith('[user '):
                match = WINDOW_RECORD.match(text)
                if match:
                    program = self.live.get(match['pid'])
                    if program is not None:
                        if match['state'] == 'closed':
                            program['windows'].pop(match['window'], None)
                        else:
                            program['windows'][match['window']] = {'state': match['state'], 'title': match['title'],
                                                                   'owner': match['owner']}
                        self.changes += 1
                    continue
                match = FOCUS_RECORD.match(text)
                if match:
                    self.focus = {'text': text, 'pid': match['pid'], 'window': match['window'], 'line': row['i']}
        self.scanned = len(lines)

    def since(self, line):
        """The running processes started at or after serial line `line`."""
        return {pid: program for pid, program in self.live.items() if program['line'] >= line}

    @staticmethod
    def open_windows(program):
        return sorted((w['title'] for w in program['windows'].values() if w['state'] in WINDOW_OPEN))


class StepFailure(EvidenceError):
    """A step failed: kind is pattern (a `fail` line), timeout, screen or other."""
    def __init__(self, message, kind='other'):
        super().__init__(message)
        self.kind = kind


KNOWN_ON = ('any', 'pattern', 'timeout', 'screen')


def pace_region(width, height, region=None):
    x, y, w, h = region or (0, 32, width, max(0, height - 64))
    x, y = min(x, width), min(y, height)
    return x, y, min(w, width - x), min(h, height - y)


def screen_hash(read_ppm, path, region=None):
    width, height, pixels = read_ppm(path)
    return frame_hash(width, height, pixels, region)


def frame_hash(width, height, pixels, region=None):
    x, y, w, h = pace_region(width, height, region)
    digest = hashlib.sha256()
    for row in range(y, y + h):
        digest.update(pixels[(row * width + x) * 3:(row * width + x + w) * 3])
    return digest.hexdigest()


def _first_difference(a, b):
    """Index of the first differing byte of two equal-length unequal byte strings."""
    low, high = 0, len(a)
    while high - low > 1:
        middle = (low + high) // 2
        if a[low:middle] != b[low:middle]:
            high = middle
        else:
            low = middle
    return low


def change_box(width, height, before, after, region=None, limit=None):
    """fx-idlework: the bounding box (x, y, w, h) of the pixels that differ
    between two screendumps of the same geometry inside the pacing region,
    None when nothing differs. Equal rows are skipped by slice comparison and a
    changed row's extent is found by bisection, so a blinking caret costs a few
    comparisons; with `limit` the scan stops (returning the box so far) once
    the box exceeds that many pixels."""
    x, y, w, h = pace_region(width, height, region)
    top = bottom = left = right = None
    for row in range(y, y + h):
        start, end = (row * width + x) * 3, (row * width + x + w) * 3
        a, b = before[start:end], after[start:end]
        if a == b:
            continue
        first = _first_difference(a, b) // 3
        last = w - 1 - _first_difference(a[::-1], b[::-1]) // 3
        top = row if top is None else top; bottom = row
        left = first if left is None else min(left, first); right = last if right is None else max(right, last)
        if limit is not None and (right - left + 1) * (bottom - top + 1) > limit:
            break
    if top is None:
        return None
    return (x + left, top, right - left + 1, bottom - top + 1)


class Session:
    """Drives one acceptance case through run.py's loop (tick per 25 ms turn)."""
    def __init__(self, case, run_id, directory, root=ROOT, read_ppm=None, observe_screen=None):
        self.case = case; self.run_id = run_id; self.directory = Path(directory); self.root = Path(root)
        self.read_ppm = read_ppm; self.observe_screen = observe_screen
        self.parser = Timeline(run_id, forbid=patterns(case.get('forbid'), 'forbid'), selftest='selftest' in case, browser_download='browser_download' in case)
        self.steps = expand_steps(case.get('steps', []))
        self.state = [{'name': s['name'], 'check': s.get('check', 'main'), 'status': 'pending', 'required': s.get('required', True)}
                      for s in self.steps]
        self.index = 0; self.phase = 'start'; self.cursor = 0; self.vars = {}; self.ctx = {}
        self.media = {}; self.events_seen = 0; self.resets = 0; self.reset_armed = False; self.reset_base = None
        self.shutdown_armed = False; self.shutdown = False; self.power_cut = False; self.cut_stamp = None
        self.restart_from = 0; self.firmware_reset = None
        self.done = not self.steps; self.failed = None; self.observations = []; self.launched = None
        self.screens = []
        self.gameplay_checkpoint = None
        self.audio_capture = None; self.audio_waveform = None; self.output_clock_origin = None
        # fx-hlacc3: private input. The byte strings run.py redacts from every
        # serial line (before the timeline stores it), the step whose pass
        # ends the screendump hold, and the QMP client holding it.
        self._private_values = set(); self.private_until = None; self._private_qmp = None
        self.timeout_dump = None
        self.sysrq_hold = None   # fx-hlfinish: a task-dump request whose queued keys may still be pending
        self.case_timeout_reason = None
        self.programs = Programs()   # fx-endsession round 2: scanned only by the steps that name programs

    # -- run.py hooks --
    def redact(self, line):
        """A serial line with every typed private value replaced by <private>."""
        for value in self._private_values:
            if value in line:
                line = line.replace(value, PRIVATE_MARK)
        return line

    def _private_remember(self, value):
        bases = {value, value.replace('-', '').replace(' ', '')}
        variants = bases | {b.upper() for b in bases} | {b.lower() for b in bases}
        self._private_values |= {v.encode('ascii') for v in variants if len(v) >= 4}

    def _private_clear(self):
        if self._private_qmp is not None:
            self._private_qmp.withhold_screendump = None
        self.private_until = None; self._private_qmp = None
    def precheck(self):
        if 'private_payloads' in self.case:
            # Use the build's discovery rules, including its environment override
            # and explicit opt-out. Never stage or copy the private files here.
            try:
                available = {f['path'].casefold()
                             for manifest in private_payloads.discover(self.root)
                             for f in private_payloads.load(manifest)['files']}
            except (OSError, ValueError) as error:
                raise EvidenceNotRun('private payload manifests unavailable or invalid') from error
            missing = [p for p in self.case['private_payloads'] if p.casefold() not in available]
            if missing:
                raise EvidenceNotRun('required private payload absent: ' + ', '.join(missing))
        if 'play_gate' in self.case:
            try:
                spec = self.case['play_gate']
                win32_play.load({k: spec[k] for k in ('manifest', 'record')}, self.root)
                for key in ('serial', 'identity'):
                    if not win32_play.local_file(spec[key], self.root).is_file():
                        raise ValueError('private sustained-play capture absent: ' + key)
            except (OSError, ValueError, KeyError) as error:
                raise EvidenceNotRun('required sustained-play gate: ' + str(error)) from error
        if 'dos_game' in self.case:
            title, _, _ = dos_games.precheck(self.case['dos_game'], self.root)
            # The placeholder screen cannot pass without a reviewed calibration.
            for step in self.steps:
                if step['name'] == 'gameplay':
                    step['screen'] = {'desktop': False, **dos_games.gameplay_checkpoint(title, self.case['dos_game'])}
        pending = self.case.get('pending')
        if pending:
            # fx-inst-acceptance: private media of the main tree count from a worktree too.
            main = iso_fixtures.main_tree(self.root)
            missing = [p for p in pending.get('requires', []) if not ((self.root / p).exists() or (main / p).exists())]
            if missing or not pending.get('requires') or not self.steps:
                prefix = 'required pending' if pending.get('blocking') else 'pending'
                raise EvidenceNotRun('%s %s: %s%s' % (prefix, pending.get('directive', '-'), pending['reason'],
                                                            ' (missing %s)' % ', '.join(missing) if missing else ''))
            # fx-scstart: a private copy that is present but damaged (the
            # owner's StarCraft INSTALL.EXE: one sector repeated over its
            # last 266 MB, MoPaQ tables lost) cannot produce evidence. It is
            # never a quiet pending: the case is required-pending whatever
            # `blocking` says, so the run is not ACCEPTED and its release
            # gate stays open until the copy is replaced.
            for entry in pending.get('intact', []):
                path = self.root / entry['path'] if (self.root / entry['path']).exists() else main / entry['path']
                reason = media_integrity.check(path, entry['format'])
                if reason:
                    raise EvidenceNotRun('required pending %s: damaged private copy %s (%s): %s' % (
                        pending.get('directive', '-'), entry['path'], entry['format'], reason))

    def prepare(self):
        """Generate the case's ISO images in the run directory (never real media)."""
        for name, spec in sorted(self.case.get('media', {}).items()):
            manifest = iso_fixtures.generate({k: v for k, v in spec.items() if k != 'generator'}, self.directory, media_name=name)
            self.media[name] = manifest
            self.vars[media_var(name)] = str(len(manifest['root_entries']))
        return [{'name': n, **{k: m[k] for k in ('path', 'size', 'sha256', 'label', 'joliet', 'level', 'root_entries')},
                 **({'volume_sequence': m['volume_sequence']} if 'volume_sequence' in m else {})} for n, m in sorted(self.media.items())]

    def media_unchanged(self):
        """The generated images are read-only media: their bytes never change."""
        changed = []
        for name, manifest in self.media.items():
            try:
                if iso_fixtures.sha(manifest['path']) != manifest['sha256']:
                    changed.append(name)
            except OSError:
                changed.append(name)
        return changed

    def pending(self):
        if self.index >= len(self.steps):
            return None
        step = self.steps[self.index]
        return {'step': step['name'], 'phase': self.phase, 'wait': step.get('wait'), 'wait_event': step.get('wait_event'),
                'wait_index': self.ctx.get('wait_index'), 'cursor_line': self.cursor + 1, 'lines': len(self.parser.lines)}

    def case_timeout(self, now, qmp):
        if self.launched is None:
            self.launched = now
        self.case_timeout_reason = 'acceptance case guest-time deadline exceeded'
        self._begin_timeout_dump(now, qmp, self.case_timeout_reason, 'timeout')

    def substitute(self, pattern, strict=True):
        missing = []
        def value(match):
            if match[1] not in self.vars:
                missing.append(match[1]); return 'x'
            return re.escape(self.vars[match[1]])
        compiled = re.compile(PLACEHOLDER.sub(value, pattern))
        if missing:
            if strict:
                raise StepFailure('pattern uses <<%s>> before it was captured' % missing[0])
            return None
        return compiled

    def events(self, events):
        """Require an armed power transition; retain bounded firmware follow-ups."""
        for event in events[self.events_seen:]:
            self.events_seen += 1
            name, data = event.get('event'), event.get('data', {})
            reason = str(data.get('reason'))
            stamp = event.get('timestamp', {})
            stamp = stamp.get('seconds', 0) + stamp.get('microseconds', 0) / 1e6
            if name == 'RESET' and reason == 'guest-reset' and self.cut_stamp is not None and 0 <= stamp - self.cut_stamp <= 3:
                # SeaBIOS's own hard reboot right after a host system_reset
                # (run.py unexpected_resets): part of the power cut.
                self.cut_stamp = None
                self.observations.append({'event': 'RESET', 'reason': reason, 'line': len(self.parser.lines), 'after_power_cut': True})
                continue
            if name == 'RESET':
                host_cut = self.power_cut and reason.startswith('host')
                if not reason.startswith('guest') and not host_cut:
                    raise StepFailure('unexpected reset (%s)' % reason)
                if reason == 'guest-reset' and self.firmware_reset is not None:
                    first, start = self.firmware_reset
                    # SeaBIOS promotes a soft reboot to a hard reboot
                    # (src/resume.c:handle_resume32). One follow-up only,
                    # before the next loader, backed by this request's
                    # shutdown records. Never substitute for case predicates.
                    row, _ = self.parser.find(r'^\[power\] reboot requested by pid \d+ ', start)
                    if row:
                        row, _ = self.parser.find(r'^\[storage\] completion drive=C kind=durable result=0 incomplete=0 ', row['i'] + 1)
                    if row:
                        row, _ = self.parser.find(r'^\[power\] stage=reset fallback=8042-triple-fault$', row['i'] + 1)
                    if row and row['boot'] == self.parser.boot and 0 <= stamp - first <= 3:
                        self.firmware_reset = None
                        self.observations.append({'event': 'RESET', 'reason': reason, 'line': len(self.parser.lines),
                                                  'firmware_followup': True})
                        continue
                self.firmware_reset = None
                self.power_cut = False
                if host_cut:
                    self.cut_stamp = stamp
                if not self.reset_armed or self.resets >= self.case.get('resets', 0):
                    raise StepFailure('unexpected guest reset (%s)' % reason)
                self.resets += 1; self.reset_armed = False
                if not host_cut and reason == 'guest-reset' and stamp > 0:
                    self.firmware_reset = (stamp, self.restart_from)
                self.observations.append({'event': 'RESET', 'reason': reason, 'line': len(self.parser.lines)})
            elif name == 'SHUTDOWN':
                if reason == 'guest-shutdown' and self.shutdown_armed:
                    self.shutdown = True
                    self.observations.append({'event': 'SHUTDOWN', 'reason': reason, 'line': len(self.parser.lines)})
                else:
                    raise StepFailure('unexpected shutdown (%s)' % reason)

    def tick(self, now, qmp):
        if self.done or self.failed:
            return
        if self.launched is None:
            self.launched = now
        if self.timeout_dump is not None:
            self._poll_timeout_dump(now, qmp)
            return
        if self.sysrq_hold is not None:
            # fx-hlfinish: no stimulus overtakes the task-dump request's queued releases.
            hold = self.sysrq_hold
            if not self._expired(hold['requested'] + SYSRQ_QUEUE_GUEST_SECONDS, SYSRQ_QUEUE_GUEST_SECONDS, now):
                return
            hold['record']['input_resumed'] = self._rel(now)
            self.sysrq_hold = None
        try:
            self.events(qmp.events)
        except StepFailure as failure:
            # An unexpected reset or power-off ends the case whatever the step allows.
            self.abandon(str(failure))
            self.failed = self.failed or str(failure)
            return
        try:
            while not self.done and not self.failed and self._advance(now, qmp):
                pass
        except StepFailure as failure:
            self._fail_step(now, qmp, str(failure), failure.kind)

    # -- step machine --
    def _record(self, **fields):
        self.state[self.index].update(fields)

    def _rel(self, now):
        return round(now - self.launched, 3)

    def _window_start(self, step):
        since = step.get('since', 'cursor')
        if since not in SINCE:
            # fx-d3dsav round 7: the window of an earlier step (its first line).
            row = next(s for s in self.state if s['name'] == since)
            return min(row.get('first_line', self.cursor), self.cursor)
        return 0 if since == 'case' else self.parser.boot_start() if since == 'boot' else self.cursor

    def _unmatched_when(self, step):
        """fx-d3dsav round 7: (not captured, not matching) variables of `when`."""
        when = step.get('when', {})
        missing = [v for v in when if v not in self.vars]
        other = [v for v in when if v in self.vars and not re.match(when[v], self.vars[v])]
        return missing, other

    def _next(self):
        # A step's window ends with the lines received until it finished.
        self._record(last_line=max(len(self.parser.lines), self.state[self.index].get('first_line', 0)))
        self.index += 1; self.phase = 'start'; self.ctx = {}
        if self.index >= len(self.steps):
            self.done = True

    def _advance(self, now, qmp):
        """One state transition; True when another may follow in this turn."""
        step = self.steps[self.index]; phase = self.phase; ctx = self.ctx
        if (phase != 'start' and step['name'] == 'play' and self.case.get('dos_game')
            and self.audio_capture and self._expired(ctx['deadline'], self._step_seconds(), now)):
            title, _ = dos_games.title_for(self.case['dos_game']['title'], self.root)
            captured = self.audio_capture.ready()
            self.audio_waveform = self.audio_capture.finish(continuous=title['music']!='cd-audio')
            # fx-accdos: name what is missing (capture, snapshots, their cadence).
            end_time = now-self.output_clock_origin if self.output_clock_origin is not None else None
            notes = dos_output.window_notes(self.parser.lines[self.state[self.index].get('first_line', 0):],
                                            int(self.vars.get('game_vm', 0)), int(self.vars.get('game_gen', 0)),
                                            title['audio'], end_time=end_time)
            raise StepFailure('step play: timeout waiting for 20 seconds of sink capture/publications and fresh final snapshots'
                              ' (sink capture %s; %s)' % ('complete' if captured else 'short', '; '.join(notes)), 'timeout')
        if phase == 'start':
            unmet = [n for n in step.get('requires', []) if self._status(n) != 'pass']
            if unmet:
                self._record(status='not_run', reason='requires ' + ', '.join(unmet), first_line=self.cursor)
                self._next(); return True
            private = next((a['private_text'] for a in step.get('actions', []) if 'private_text' in a), None)
            if private and private_file(self.root, private) is None:
                # fx-hlacc3: the owner's private file is not on this workstation.
                self._record(status='not_run', reason='private input legacy/local/%s is not on this workstation' % private,
                             first_line=self.cursor)
                self._next(); return True
            passed = [n for n in step.get('unless', []) if self._status(n) == 'pass']
            if passed:
                # A fallback path for an earlier step: not needed, not counted.
                self._record(status='skipped', reason='unless %s passed' % ', '.join(passed), first_line=self.cursor)
                self._next(); return True
            missing, other = self._unmatched_when(step)
            if missing:
                self._record(status='not_run', reason='when <<%s>> was never captured' % missing[0], first_line=self.cursor)
                self._next(); return True
            if other:
                # A step of the other program path: not needed, not counted.
                self._record(status='skipped', reason='when %s=%s does not match %s'
                             % (other[0], self.vars[other[0]], step['when'][other[0]]), first_line=self.cursor)
                self._next(); return True
            start = self._window_start(step)
            if step['name'] == 'play' and self.case.get('dos_game'):
                # Screen-only steps do not advance the serial cursor. A play
                # baseline must exclude earlier menu/enter-game snapshots.
                start = len(self.parser.lines)
            self.ctx = ctx = {'wait_index': 0, 'wait_from': start,
                              'fail_from': start, 'scan': {}, 'queue': [], 'due': now, 'fallback': False}
            self._arm(now)
            if step['name'] == 'play' and self.case.get('dos_game') and self.audio_capture:
                self.audio_capture.arm()
            self._record(started=self._rel(now), first_line=start)
            if step.get('arm') == 'reset':
                self.reset_armed = True; self.reset_base = self.resets
                self.restart_from = len(self.parser.lines); self.firmware_reset = None
            elif step.get('arm') == 'shutdown':
                self.shutdown_armed = True
            self.phase = 'wait'
            return True
        if phase == 'wait':
            if not self._waited(step, now, qmp):
                return False
            self.phase = 'settle'; ctx['due'] = now + step.get('settle', 0)
            return True
        if phase == 'fallback':
            if ctx['queue']:
                if now < ctx['due']:
                    return False
                ctx['due'] = now + self._perform(ctx['queue'].pop(0), qmp, now)
                return False
            if now < ctx['due']:
                return False
            self.phase = 'wait'
            return True
        if phase == 'settle':
            if now < ctx['due']:
                return False
            ctx['queue'] = self._expand(step.get('actions', []))
            if ctx['queue']:
                self.cursor = max(self.cursor, len(self.parser.lines))
                if step.get('screen_settle', {}).get('changed'):
                    if step['screen_settle'].get('small_px'):
                        ctx['baseline'] = self._pace_frame(qmp, step['screen_settle'].get('region'))
                    else:
                        ctx['baseline'] = self._pace_hash(qmp, step['screen_settle'].get('region'))
            self.phase = 'actions'; ctx['due'] = now
            return True
        if phase == 'actions':
            if ctx['queue']:
                if now < ctx['due']:
                    return False
                ctx['due'] = now + self._perform(ctx['queue'].pop(0), qmp, now)
                return bool(ctx['queue']) and now >= ctx['due']
            if now < ctx['due']:
                return False
            if step.get('screen_settle'):
                spec = step['screen_settle']
                ctx['screen'] = {'deadline': now + spec.get('timeout', 20), 'next': now, 'last': None, 'stable_since': None}
                self.phase = 'screen_settle'
            else:
                self.phase = 'screen'
            return True
        if phase == 'screen_settle':
            if not self._settled(step['screen_settle'], qmp, now):
                return False
            self.phase = 'screen'
            return True
        if phase == 'screen':
            if 'dismiss_low_resources' in step and not self._dismiss_low_resources(step, now, qmp):
                return False
            if step['name'] == 'play' and self.case.get('dos_game') and self.audio_capture:
                title, _ = dos_games.title_for(self.case['dos_game']['title'], self.root)
                # Keep playing/capturing after the wall-time actions: TCG's
                # virtual audio clock need not keep up with host monotonic.
                # Finish on a fresh final snapshot, before issuing quit.
                end_time = now-self.output_clock_origin if self.output_clock_origin is not None else None
                output = dos_output.assess(self.parser.lines[self.state[self.index]['first_line']:],
                                           int(self.vars.get('game_vm', 0)), int(self.vars.get('game_gen', 0)),
                                           title['audio'], end_time=end_time)
                if not self.audio_capture.ready() or not dos_output.window_ready(output, title['audio']):
                    return False
                self.audio_waveform = self.audio_capture.finish(continuous=title['music']!='cd-audio')
            if step.get('screen'):
                self._check_screen(step, qmp)
            status = 'fail' if ctx.get('fallback') and step.get('fallback', {}).get('counts_as', 'fail') == 'fail' else 'pass'
            self._record(status=status, finished=self._rel(now), **({'fallback_used': True} if ctx.get('fallback') else {}))
            if status == 'pass' and self.private_until is not None and self.index >= self.private_until:
                self._private_clear()   # fx-hlacc3: the field is gone; screendumps resume
            if status == 'fail':
                self._record(reason='passed only through its fallback')
                if step.get('required', True) and step.get('on_fail', 'stop') == 'stop':
                    self._stop('step %s passed only through its fallback' % step['name'])
                    return False
            self._next()
            return True
        raise AssertionError(phase)

    def _dismiss_low_resources(self, step, now, qmp):
        """Cancel only low-space warnings, after cleanup and with serial closure.

        The shell's singleton message and notification emit matching *-closed
        records when removed (including replacement and balloon expiry). Neither
        a key request nor the desktop colour oracle acknowledges dismissal.
        """
        ctx = self.ctx
        if 'lowres' not in ctx:
            anchor = next(s for s in self.state if s['name'] == step['dismiss_low_resources'])
            if (anchor['status'] != 'pass' or not anchor.get('matched') or
                    anchor['matched'][-1]['line'] <= self.parser.boot_start()):
                raise StepFailure('resource dismissal requires a successful cleanup wait', 'pattern')
            ctx['lowres'] = {'scan': self.parser.boot_start(), 'boot': self.parser.boot,
                             'count': 0, 'pending': {}, 'due': now}
        state = ctx['lowres']
        if state['boot'] != self.parser.boot:
            raise StepFailure('resource dismissal requires cleanup in the current boot', 'pattern')
        if self._expired(ctx['deadline'], self._step_seconds(), now):
            raise StepFailure('step %s: resource dismissal timeout awaiting serial closure' % step['name'], 'timeout')
        # Scan before issuing any input, including while a previous Esc settles.
        # Unexpected errors remain failures for the boot, even if later closed.
        for row in self.parser.lines[state['scan']:]:
            match = NOTICE_RECORD.fullmatch(row['text'])
            if not match:
                if re.match(r'^' + DESKTOP + r' (?:message|notify)(?:-closed)? ', row['text']):
                    raise StepFailure('step %s: malformed shell notice at line %d' %
                                      (step['name'], row['i'] + 1), 'pattern')
                continue
            notice = match.groupdict()
            title, text = notice['title'], notice['text']
            if title in ('Out of memory', 'Out of disk space'):
                raise StepFailure('step %s: resource exhaustion at line %d: %s' %
                                  (step['name'], row['i'] + 1, row['text']), 'pattern')
            recognised = notice['icon'] == 'warning' and title == 'Low disk space' and LOW_RESOURCE_DISK.fullmatch(text)
            if not recognised:
                if notice['kind'] == 'message' or notice['icon'] in ('warning', 'error'):
                    raise StepFailure('step %s: unexpected shell notice at line %d: %s' %
                                      (step['name'], row['i'] + 1, row['text']), 'pattern')
                continue
            identity = tuple(notice[k] for k in ('source', 'kind', 'icon', 'title', 'text'))
            if notice.pop('closed'):
                opened = [i for i, n in state['pending'].items() if n['identity'] == identity]
                # Do not let an ambiguous/stale acknowledgment retire multiple
                # opens. Normal singleton replacement records close before open.
                if len(opened) == 1:
                    previous = state['pending'].pop(opened[0])
                    if previous.get('observation'):
                        previous['observation'].update(action='closed', closed_line=row['i'] + 1,
                                                       closed_record=row['text'], closed_t=row['t'])
            else:
                state['pending'][row['i']] = {'identity': identity, 'row': row, 'notice': notice}
        state['scan'] = len(self.parser.lines)
        for pending in state['pending'].values():
            if 'observation' in pending:
                continue
            state['count'] += 1
            row = pending['row']
            observation = {'event': 'low-resource', 'step': step['name'], 'line': row['i'] + 1,
                           't': row['t'], 'record': row['text'], **pending['notice'], 'action': 'pending'}
            self.observations.append(observation)
            pending['observation'] = observation
            if state['count'] > MAX_RESOURCE_RECORDS:
                raise StepFailure('step %s: repeated low-resource notices exceed dismissal bound' % step['name'], 'pattern')
        if now < state['due']:
            return False
        if state['pending']:
            # The balloon consumes the first Esc, then the message may cancel.
            # Wait for that specific notice's acknowledgment before pressing again.
            if any(n['observation']['action'] == 'esc-requested' for n in state['pending'].values()):
                return False
            pending = min(state['pending'].values(), key=lambda n: n['notice']['kind'] != 'notify')
            self._perform({'chord': ['esc'], 'hold': 0.2, 'pause': 0.5}, qmp, now)
            pending['observation'].update(action='esc-requested', action_t=self._rel(now))
            state['due'] = now + (0.5 if len(state['pending']) > 1 else 3)
            return False
        return True

    def _status(self, name):
        return next((s['status'] for s in self.state if s['name'] == name), None)

    def _scan(self, key, compiled, start):
        """First match of compiled at or after start, scanning only new lines."""
        ctx = self.ctx
        at = max(start, ctx['scan'].get(key, start))
        lines = self.parser.lines
        for row in lines[at:]:
            match = compiled.match(row['text'])
            if match:
                ctx['scan'][key] = row['i']
                return row, match
        ctx['scan'][key] = len(lines)
        return None, None

    def _waited(self, step, now, qmp):
        ctx = self.ctx
        if step.get('wait_event'):
            done = self.shutdown if step['wait_event'] == 'SHUTDOWN' else \
                self.reset_base is not None and self.resets > self.reset_base
            if done:
                # The cursor stays: the next boot's lines may already have
                # arrived before the QMP event was read.
                self._record(event=step['wait_event'])
                return True
            return self._timeout(step, now, qmp)
        if step.get('close_programs') is not None:
            return self._close_programs(step, now, qmp)
        for index, pattern in enumerate(patterns(step.get('fail'), 'fail')):
            compiled = self.substitute(pattern, strict=False)
            if compiled is None:
                continue
            row, _ = self._scan(('fail', index), compiled, ctx['fail_from'])
            if row:
                raise StepFailure('step %s: failure line %d: %s' % (step['name'], row['i'] + 1, row['text'][:200]), 'pattern')
        waits = patterns(step.get('wait'), 'wait')
        while ctx['wait_index'] < len(waits):
            compiled = self.substitute(waits[ctx['wait_index']])
            row, match = self._scan(('wait', ctx['wait_index']), compiled, ctx['wait_from'])
            if not row:
                if step.get('wizard'):
                    self._wizard(step, now, qmp)
                return self._timeout(step, now, qmp)
            self.vars.update({k: v for k, v in match.groupdict().items() if v is not None})
            self.state[self.index].setdefault('matched', []).append({'line': row['i'] + 1, 'text': row['text'][:200], 't': row['t']})
            ctx['wait_from'] = row['i'] + 1; self.cursor = max(self.cursor, row['i'] + 1); ctx['wait_index'] += 1
        return True

    def _expired(self, deadline, seconds, now):
        return self.parser.guest_time.expired(deadline, seconds, now)

    def _arm(self, now):
        """fx-accsleep: start the step's guest-time budget for the wait that
        begins now (step start, before settle/actions; fallback begin).

        The nominal host deadline is exactly now + seconds, so GuestTime's
        start (deadline - seconds) is this instant, whatever scripted settle
        or sleeps ran before it. Never shift an armed deadline by scripted
        time: re-arm at the next wait instead."""
        self.ctx['deadline'] = now + self._step_seconds()

    def _step_seconds(self):
        step = self.steps[self.index]
        return (step.get('fallback', {}).get('timeout', step.get('timeout', DEFAULT_TIMEOUT))
                if self.ctx.get('fallback') else step.get('timeout', DEFAULT_TIMEOUT))

    def _timeout(self, step, now, qmp):
        ctx = self.ctx
        if self.case.get('browser_download') and step['name'] in ('download-complete', 'failure-cleanup', 'save'):
            import browser_download
            budget = ctx.setdefault('download_progress', browser_download.ProgressBudget(ctx['fail_from']))
            phase = 'save' if step['name'] == 'save' else 'receive'
            ctx['deadline'] = budget.observe(self.parser.lines, now, ctx['deadline'],
                                             step.get('timeout', DEFAULT_TIMEOUT), phase)
        if not self._expired(ctx['deadline'], self._step_seconds(), now):
            return False
        fallback = step.get('fallback')
        if fallback and not ctx['fallback']:
            self._begin_timeout_dump(now, qmp, 'timeout before fallback', 'timeout', fallback=True)
            return False
        waits = patterns(step.get('wait'), 'wait')
        what = step.get('wait_event') or (waits[ctx['wait_index']] if ctx['wait_index'] < len(waits) else '?')
        raise StepFailure('step %s: timeout after %.0f s waiting for %s' % (
            step['name'], step.get('timeout', DEFAULT_TIMEOUT) + (fallback.get('timeout', step.get('timeout', DEFAULT_TIMEOUT)) if fallback else 0), what),
            'timeout')

    def _expand(self, actions):
        out = []
        for action in actions:
            pause = action.get('pause', DEFAULT_PAUSE)
            if 'keys' in action:
                keys = action['keys'] if isinstance(action['keys'], list) else [action['keys']]
                out += [{'chord': chord(k), 'pause': pause, 'hold': action.get('hold', KEY_HOLD)} for k in keys]
            elif 'text' in action:
                out += [{'chord': c, 'pause': action.get('pause', TEXT_PAUSE), 'hold': action.get('hold', KEY_HOLD), 'typed': True}
                        for c in text_chords(action['text'])]
            elif 'media' in action:
                out.append({'media': action['media'], 'pause': pause})
            elif 'mouse' in action:
                out.append({'mouse': action['mouse'], 'pause': pause, 'hold': action.get('hold', KEY_HOLD)})
            elif 'screendump' in action:
                out.append({'screendump': action['screendump'], 'pause': pause})
            elif 'sleep' in action:
                out.append({'sleep': action['sleep']})
            elif 'wait_screen' in action:
                out.append({'wait_screen': action['wait_screen']})
            elif 'private_text' in action:
                # Only the name is queued; the value is read when it is typed.
                out.append({'private_text': action['private_text'], 'pause': action.get('pause', TEXT_PAUSE)})
            elif 'power_cut' in action:
                out.append({'power_cut': True, 'pause': pause})
        return out

    def _press(self, keys, qmp):
        qmp.input_events([key_event(k, True) for k in keys])
        time.sleep(KEY_HOLD)
        qmp.input_events([key_event(k, False) for k in reversed(keys)])

    def _perform(self, item, qmp, now):
        """Send one queued stimulus; returns the pause before the next one."""
        log = self.state[self.index].setdefault('stimuli', [])
        if 'wait_screen' in item:
            # An opt-in visual barrier: leave later keys queued until the
            # expected region satisfies its stability bound (default 1 s).
            # Retain a checkpoint from this same capture, never a later one.
            # Poll through the event loop, preserving serial/failure/timeout
            # handling.
            spec = item['wait_screen']
            item.setdefault('deadline', now + spec['timeout'])
            if self._expired(item['deadline'], spec['timeout'], now):
                raise StepFailure('step %s: wait_screen timed out' % self.steps[self.index]['name'], 'screen')
            checkpoint = spec.get('checkpoint', False)
            try:
                current = (self._pace_hash(qmp, spec['region'], retain=True) if checkpoint
                           else self._pace_hash(qmp, spec['region']))
                if current != spec['sha256']:
                    item.pop('matched_since', None)
                else:
                    item.setdefault('matched_since', now)
                    if now - item['matched_since'] >= spec.get('stable', 1):
                        if checkpoint:
                            path = self.directory / 'gameplay-checkpoint.ppm'
                            (self.directory / PACE_FILE).replace(path)
                            self.gameplay_checkpoint = path
                        log.append({'t': self._rel(now), 'wait_screen': spec, 'result': 'matched'})
                        return 0
            finally:
                if checkpoint:
                    (self.directory / PACE_FILE).unlink(missing_ok=True)
            self.ctx['queue'].insert(0, item)
            return min(SCREEN_POLL, .1) if spec.get('stable') == 0 else SCREEN_POLL
        if 'private_text' in item:
            return self._private_type(item, qmp, now, log)
        if 'chord' in item and item.get('private'):
            # fx-hlacc3: never logged (qmp.log keeps "<private>", result.json nothing).
            qmp.input_events([key_event(k, True) for k in item['chord']], private=True)
            time.sleep(item['hold'])
            qmp.input_events([key_event(k, False) for k in reversed(item['chord'])], private=True)
            return item['pause']
        if 'chord' in item:
            qmp.input_events([key_event(k, True) for k in item['chord']])
            time.sleep(item['hold'])
            qmp.input_events([key_event(k, False) for k in reversed(item['chord'])])
            if item.get('typed') and log and log[-1].get('typed') is not None:
                log[-1]['typed'] += 1
            elif len(log) < 200:
                log.append({'t': self._rel(now), 'keys': '+'.join(item['chord'])} if not item.get('typed') else
                           {'t': self._rel(now), 'typed': 1})
            return item['pause']
        if 'media' in item:
            if 'eject' in item['media']:
                command, args = 'eject', {'device': 'ciuki-optical', 'force': True}
            else:
                image = self.media[item['media']['insert']]['path']
                command, args = 'blockdev-change-medium', {'device': 'ciuki-optical', 'filename': image,
                                                           'format': 'raw', 'read-only-mode': 'read-only'}
            qmp.command(command, args)
            log.append({'t': self._rel(now), 'qmp': command, **({'media': item['media']['insert']} if 'insert' in item['media'] else {})})
            return item['pause']
        if 'mouse' in item:
            mouse = item['mouse']
            events = [{'type': 'rel', 'data': {'axis': axis, 'value': mouse[key]}}
                      for axis, key in (('x', 'dx'), ('y', 'dy')) if mouse.get(key)]
            if events:
                qmp.input_events(events)
            if mouse.get('button'):
                qmp.input_events([{'type': 'btn', 'data': {'button': mouse['button'], 'down': True}}])
                time.sleep(item['hold'])
                qmp.input_events([{'type': 'btn', 'data': {'button': mouse['button'], 'down': False}}])
            log.append({'t': self._rel(now), 'mouse': mouse})
            return item['pause']
        if 'screendump' in item:
            if getattr(qmp, 'withhold_screendump', None):
                # fx-hlacc3: a later step's capture while a failed confirmation
                # may still show the private field: recorded, not taken.
                log.append({'t': self._rel(now), 'screendump': 'withheld', 'reason': qmp.withhold_screendump})
                return item['pause']
            path = self._screendump(qmp, item['screendump'])
            log.append({'t': self._rel(now), 'screendump': path.name})
            return item['pause']
        if 'sleep' in item:
            log.append({'t': self._rel(now), 'sleep': item['sleep']})
            return item['sleep']
        if 'power_cut' in item:
            # The cut arms its own reset (counted against the case's resets).
            self.power_cut = True; self.reset_armed = True; self.reset_base = self.resets
            qmp.command('system_reset', {})
            log.append({'t': self._rel(now), 'qmp': 'system_reset'})
            return item['pause']
        raise AssertionError(item)

    def _private_type(self, item, qmp, now, log):
        """fx-hlacc3: read the private file now, hold screendumps and queue its
        keys. No message, record or exception carries the value."""
        name = item['private_text']; step = self.steps[self.index]['name']
        path = private_file(self.root, name)
        if path is None:
            raise StepFailure('step %s: private input legacy/local/%s is no longer on this workstation' % (step, name), 'other')
        try:
            value = path.read_text(encoding='ascii').strip()
            chords = text_chords(value)
        except (OSError, UnicodeError, ValueError):
            raise StepFailure('step %s: private input legacy/local/%s is empty, unreadable or holds a character '
                              'the US layout cannot type' % (step, name), 'other') from None
        self._private_remember(value)
        qmp.withhold_screendump = PRIVATE_SCREEN
        self._private_qmp = qmp; self.private_until = self.index + 1
        self.ctx['queue'][:0] = [{'chord': c, 'pause': item['pause'], 'hold': KEY_HOLD, 'private': True} for c in chords]
        del value, chords
        log.append({'t': self._rel(now), 'private_text': name})
        return 0

    def _screendump(self, qmp, name):
        path = self.directory / ('screen-%02d-%s.ppm' % (self.index, name))
        qmp.command('screendump', {'filename': str(path)})
        if path.name not in self.screens:
            self.screens.append(path.name)
        return path

    def _pace_hash(self, qmp, region=None, retain=False):
        """Pacing only: a hash of the screen (the work area by default); None
        when unreadable or outside the display. Retained dumps are consumed
        or deleted by the checkpoint barrier; other dumps are deleted here."""
        path = self.directory / PACE_FILE
        try:
            qmp.command('screendump', {'filename': str(path)})
            if region:
                width, height, _ = self.read_ppm(path)
                x, y, w, h = region
                if x + w > width or y + h > height:
                    return None
            return screen_hash(self.read_ppm, path, region)
        except (OSError, ValueError, IndexError):
            return None
        finally:
            if not retain:
                path.unlink(missing_ok=True)

    def _settled(self, spec, qmp, now):
        """The screen differs from the pre-action baseline (when `changed`)
        and has not changed for `stable` seconds, or the bound passed."""
        s = self.ctx['screen']
        if self._expired(s['deadline'], spec.get('timeout', 20), now):
            self._record(screen_settle='timeout')
            return True
        if now < s['next']:
            return False
        s['next'] = now + SCREEN_POLL
        if spec.get('small_px'):
            return self._settled_small(spec, qmp, now, s)
        current = self._pace_hash(qmp, spec.get('region'))
        if current is None:
            return False
        if spec.get('changed') and current == self.ctx.get('baseline'):
            s['stable_since'] = None
            return False
        if current != s['last'] or s['stable_since'] is None:
            s['last'] = current; s['stable_since'] = now
            return False
        if now - s['stable_since'] >= spec.get('stable', 2.0):
            self._record(screen_settle='stable')
            return True
        return False

    def _settled_small(self, spec, qmp, now, s):
        """fx-idlework2: `_settled` where changes inside a box of at most
        `small_px` pixels are neither the awaited change nor the end of the
        stable interval (the wizard's small-change rule, `_wizard_observe`)."""
        frame = self._pace_frame(qmp, spec.get('region'))
        if frame is None:
            return False
        current, width, height, pixels = frame
        small, region = spec['small_px'], spec.get('region')

        def large(previous):
            if previous is None or previous[0] == current:
                return False
            if previous[1:3] != (width, height):
                return True
            box = change_box(width, height, previous[3], pixels, region, small)
            return box is not None and box[2] * box[3] > small
        if spec.get('changed') and not s.get('changed_seen'):
            base = self.ctx.get('baseline')
            if base is not None and not large(base):
                s['stable_since'] = None
                return False
            s['changed_seen'] = True
        previous = s.get('last_frame')
        s['last_frame'] = frame; s['last'] = current
        if s['stable_since'] is None or large(previous):
            s['stable_since'] = now
            return False
        if previous is not None and previous[0] != current:
            s['small_changes'] = s.get('small_changes', 0) + 1
        if now - s['stable_since'] >= spec.get('stable', 2.0):
            self._record(screen_settle='stable', **({'small_changes': s['small_changes']} if s.get('small_changes') else {}))
            return True
        return False

    def _pace_frame(self, qmp, region=None):
        """Pacing only: (hash, width, height, pixels) of a screendump, None
        when unreadable or when the region lies outside the display."""
        path = self.directory / PACE_FILE
        try:
            qmp.command('screendump', {'filename': str(path)})
            width, height, pixels = self.read_ppm(path)
            if region:
                x, y, w, h = region
                if x + w > width or y + h > height:
                    return None
            return frame_hash(width, height, pixels, region), width, height, pixels
        except (OSError, ValueError, IndexError):
            return None
        finally:
            path.unlink(missing_ok=True)

    @staticmethod
    def _focus_stable(spec):
        return spec.get('focus_stable', max(3 * spec.get('idle', 6), 12))

    def _wizard_observe(self, w, spec, now, qmp):
        """One pacing poll a second (False between polls). Tracks the last
        change of the screen, the last change larger than `small_px` (a caret
        or a progress bar is small) and the diagnostics of `wizard_wait`.
        fx-b2acc: also the last small change that showed a picture not seen
        since the last large one (`last_new`): a caret returns to a picture
        already shown, a progress bar that grows never does."""
        if now < w['next']:
            return False
        w['next'] = now + WIZARD_POLL
        diag = self.state[self.index].setdefault('wizard_wait', {
            'polls': 0, 'unreadable': 0, 'small_changes': 0, 'large_changes': 0, 'still_max_s': 0.0,
            'blocked': {}, 'last_block': None, 'last_change_box': None, 'last_focus': None})
        diag['polls'] += 1
        frame = self._pace_frame(qmp, spec.get('region'))
        if frame is None:
            diag['unreadable'] += 1
            return False
        current, width, height, pixels = frame
        previous = w.get('frame')
        w['frame'] = (width, height, pixels)
        if current != w['hash']:
            small = spec.get('small_px', WIZARD_SMALL_PX)
            box = None
            if previous and previous[:2] == (width, height):
                box = change_box(width, height, previous[2], pixels, spec.get('region'), small)
            if w['hash'] is not None:
                if box is not None and box[2] * box[3] <= small:
                    diag['small_changes'] += 1
                    shown = w.setdefault('pictures', [w['hash']])
                    if current not in shown:
                        w['last_new'] = now
                        shown.append(current); del shown[:-WIZARD_SEEN]
                else:
                    diag['large_changes'] += 1; w['last_large'] = now; w['pictures'] = [current]
                diag['last_change_box'] = list(box) if box else None
            else:
                w['last_large'] = now; w['pictures'] = [current]
            w['hash'] = current; w['last_change'] = now
        diag['still_max_s'] = max(diag['still_max_s'], round(now - w['last_change'], 1))
        return True

    def _wizard_block(self, reason, w, now, text):
        """fx-idlework: why the wizard did not press on this poll."""
        diag = self.state[self.index]['wizard_wait']
        diag['blocked'][reason] = diag['blocked'].get(reason, 0) + 1
        diag['last_block'] = {'t': self._rel(now), 'reason': reason, 'still_s': round(now - w['last_change'], 1)}
        diag['last_focus'] = text[:160] if text else None

    def _wizard_ready(self, w, spec, now, focused, scale=1):
        """'still' once the screen has not changed for `idle` seconds since
        its last change and the wizard's last action; 'small' once the focus
        has stayed on the same record for `focus_stable` seconds and only
        small regions changed meanwhile, each to a picture already shown (a
        blinking caret). Wait `scale` times focus_stable since the last
        action, large change or new picture (small_backoff). Work in
        progress is not a page waiting for a key; None otherwise."""
        idle = spec.get('idle', 6)
        if now - max(w['last_change'], w['last_action']) >= idle:
            return 'still'
        stable = self._focus_stable(spec)
        if stable and focused and w.get('focus_since') is not None and now - w['focus_since'] >= stable and \
                now - max(w.get('last_large', now), w.get('last_new', float('-inf')), w['last_action']) >= stable * scale:
            return 'small'
        return None

    def _small_scale(self, w, spec, text):
        """fx-instwin32: how many times `focus_stable` the small rule waits.
        w['unanswered'] counts the presses made under that rule on this focus
        record that the window did not answer. An answer is a change larger
        than `small_px` within `focus_stable` seconds of the press (the next
        page); a larger change at any other time (a progress window
        repainting more than its bar) is not one, or every such repaint
        would start the presses again at `focus_stable`."""
        limit = spec.get('small_backoff')
        if not limit:
            return 1
        if w.get('unanswered_focus') != text:
            w['unanswered'] = 0; w['unanswered_focus'] = text
        elif w['last_action'] < w.get('last_large', 0) <= w['last_action'] + self._focus_stable(spec):
            w['unanswered'] = 0
        return min(1 << max(0, w.get('unanswered', 0) - 2), limit)

    def _wizard_cancel_only(self, w, text, keys):
        """Enter invokes a dialog's default button, which may be Cancel.
        Track pending UI records through results, destruction, process exit
        and boot. HWNDs differ from desktop IDs: match PID and the caption's
        24-byte focus token (diag_record.h), taking the newest matching UI.
        Missing diagnostics leave the ordinary pacing rules in charge."""
        dialogs = w.setdefault('dialogs', {})
        lines = self.parser.lines
        for row in lines[w.get('ui_scanned', 0):]:
            if row['boot'] != w.get('ui_boot'):
                dialogs.clear(); w['ui_boot'] = row['boot']
            record = row['text']
            match = UI_RECORD.match(record)
            if match:
                key = (match['pid'], match['hwnd'].lower())
                dialogs.pop(key, None)
                if match['result'] == 'pending':
                    token = re.sub(r'[^A-Za-z0-9._-]', '_', match['title'].encode('utf-8')[:24].decode('latin1')) or '-'
                    dialogs[key] = (token, int(match['buttons'], 16))
                continue
            match = re.match(r'^\[win32\] window pid=(\d+) hwnd=([0-9a-fA-F]+) event=destroy ', record)
            if match:
                dialogs.pop((match[1], match[2].lower()), None)
                continue
            match = PROGRAM_START.match(record) or PROGRAM_EXIT.match(record)
            if match:
                for key in [key for key in dialogs if key[0] == match['pid']]:
                    del dialogs[key]
        w['ui_scanned'] = len(lines)
        focus = FOCUS_RECORD.match(text)
        app = re.search(r' app=(\S+)', text)
        if not focus or not app or not any('ret' in chord(key) for key in keys):
            return False
        for (pid, _), (title, buttons) in reversed(dialogs.items()):
            if pid == focus['pid'] and title == app[1]:
                return buttons == 1 << 2     # IDCANCEL, not the translated label
        return False

    @staticmethod
    def _page_spec(spec, window):
        for page in spec['pages']:
            if re.search(page['title'], window['title']) and page.get('modal') in (None, window['modal']):
                return page
        return None

    def _wizard_pages(self, step, now, qmp):
        """fx-acc1: drive an installer page by page. A page is a shown
        window of the installer's process with an owner (its wizard pages and
        progress window; the frame and helper windows have none), the newest
        one shown; its title token names it through the first matching page
        spec. Once the screen is still and the installer's process holds the
        focus, the page's keys are pressed once, again after `retry` seconds
        up to `max_retries` times; a page that stays longer than its timeout
        fails the step naming that page. Files windows the installer opens
        over its last page are closed through close_when as before."""
        spec = step['wizard']; ctx = self.ctx
        w = ctx.setdefault('wizard', {'closes': 0, 'last_action': now, 'last_change': now, 'last_large': now, 'hash': None,
                                      'next': now + spec.get('start_after', 0), 'focus': None, 'focus_pid': None, 'focus_since': None,
                                      'scanned': self.state[self.index].get('first_line', self.cursor),
                                      'windows': {}, 'page': None, 'since': now, 'presses': 0, 'last_press': None,
                                      'previous': None})
        pid = self.vars.get(spec['pid'])
        close = spec.get('close_when') and self.substitute(spec['close_when'], strict=False)
        lines = self.parser.lines
        for row in lines[w['scanned']:]:
            match = WINDOW_RECORD.match(row['text'])
            if match and match['pid'] == pid:
                if match['state'] == 'closed':
                    w['windows'].pop(match['window'], None)
                else:
                    w['windows'][match['window']] = {'window': match['window'], 'owner': match['owner'], 'modal': match['modal'] == '1',
                                                     'state': match['state'], 'title': match['title'], 'line': row['i']}
                continue
            match = FOCUS_RECORD.match(row['text'])
            if match:
                if row['text'] != w['focus']:
                    w['focus_since'] = now
                w['focus'] = row['text']; w['focus_pid'] = match['pid']
        w['scanned'] = len(lines)
        shown = [v for v in w['windows'].values() if v['state'] == 'shown' and v['owner'] != '0']
        window = max(shown, key=lambda v: v['line']) if shown else None
        page = self._page_spec(spec, window) if window else None
        identity = (window['window'], page['name'] if page else None) if window else None
        log = self.state[self.index].setdefault('pages', [])
        if identity != w['page']:
            if w['page'] is not None and w['page'][0] is not None:
                w['previous'] = w['page_label']
            w['page'] = identity; w['since'] = now; w['presses'] = 0; w['last_press'] = None
            w['page_label'] = ('%s (title %s, window %s)' % (page['name'] if page else 'unknown page', window['title'], window['window'])
                               if window else None)
            if window and len(log) < 64:
                log.append({'t': self._rel(now), 'page': page['name'] if page else None, 'title': window['title'],
                            'window': int(window['window']), 'modal': window['modal']})
        limit = (page or {}).get('timeout', spec.get('page_timeout', 300)) if window else \
            spec.get('page_timeout', 300) + (spec.get('start_after', 0) if w['previous'] is None else 0)
        if self._expired(w['since'] + limit, limit, now):
            if window:
                what = 'wizard stopped on page %s' % w['page_label']
            elif w['previous']:
                what = 'wizard: no installer page shown after page %s' % w['previous']
            else:
                what = 'wizard: no installer page shown'
            raise StepFailure('step %s: %s for %.0f s' % (step['name'], what, now - w['since']), 'timeout')
        if not self._wizard_observe(w, spec, now, qmp):
            return
        text = w['focus'] or ''
        actions = self.state[self.index].setdefault('wizard', [])
        closing = bool(close and close.match(text))
        rule = self._wizard_ready(w, spec, now, closing or w['focus_pid'] == pid)
        if rule is None:
            self._wizard_block('screen not still', w, now, text)
            return
        if closing and w['closes'] < spec.get('max_closes', 8):
            keys, kind = spec.get('close_keys', ['alt+f4']), 'close'
        elif page and page.get('keys') and w['focus_pid'] == pid and \
                (w['presses'] == 0 or (w['presses'] <= spec.get('max_retries', 2) and now - w['last_press'] >= spec.get('retry', 45))):
            keys, kind = page['keys'], 'press'
        else:
            self._wizard_block('no page' if not window else 'page without keys' if not (page and page.get('keys')) else
                               'focus not matched' if w['focus_pid'] != pid else 'retry not due', w, now, text)
            return
        if self._wizard_cancel_only(w, text, keys):
            self._wizard_block('only Cancel button', w, now, text)
            return
        if kind == 'close':
            w['closes'] += 1
        else:
            w['presses'] += 1; w['last_press'] = now
        for k in keys:
            self._press(chord(k), qmp)
        w['last_action'] = now
        if len(actions) < 64:
            actions.append({'t': self._rel(now), 'kind': kind, 'keys': keys, 'focus': text[:160],
                            'page': page['name'] if page and kind == 'press' else None, 'idle': round(now - w['last_change'], 1),
                            'rule': rule})

    def _wizard(self, step, now, qmp):
        """Press the installer's next key once the screen has stayed still."""
        if step['wizard'].get('pages'):
            return self._wizard_pages(step, now, qmp)
        spec = step['wizard']; ctx = self.ctx
        w = ctx.setdefault('wizard', {'presses': 0, 'closes': 0, 'last_action': now, 'last_change': now, 'last_large': now,
                                      'hash': None, 'next': now + spec.get('start_after', 0), 'focus': None, 'focus_since': None,
                                      'scanned': 0})
        if spec.get('focus'):
            focus = self.substitute(spec['focus'], strict=False)
            if focus is not None:
                for row in self.parser.lines[w['scanned']:]:
                    if focus.match(row['text']):
                        if row['text'] != w['focus']:
                            w['focus_since'] = now
                        w['focus'] = row['text']
                w['scanned'] = len(self.parser.lines)
        if not self._wizard_observe(w, spec, now, qmp):
            return
        text = w['focus'] or ''
        close = spec.get('close_when') and self.substitute(spec['close_when'], strict=False)
        press = spec.get('press_when') and self.substitute(spec['press_when'], strict=False)
        log = self.state[self.index].setdefault('wizard', [])
        closing = bool(close and close.match(text))
        # fx-endsession round 2: with `programs` a key is pressed only on a
        # window of a process started since that step and still running.
        family = self._family(spec['programs']) if spec.get('programs') else None
        focused = FOCUS_RECORD.match(text) if family is not None else None
        target = family.get(focused['pid']) if focused else None
        own = family is None or target is not None
        selective = bool(spec.get('press_when')) or family is not None
        # fx-b4inst: with `owned`, only a window of theirs that has an owner
        # (a dialog or page); the window record precedes the focus record.
        shown = target['windows'].get(focused['window']) if target and spec.get('owned') else None
        unowned = bool(spec.get('owned')) and target is not None and (shown is None or shown['owner'] == '0')
        matched = own and not unowned and (bool(press and press.match(text)) if spec.get('press_when') else family is not None)
        # The small-change rule needs a focus record that names the target.
        scale = self._small_scale(w, spec, text)
        rule = self._wizard_ready(w, spec, now, closing or matched, scale)
        if rule is None:
            held = scale > 1 and self._wizard_ready(w, spec, now, closing or matched) == 'small'
            self._wizard_block('unanswered presses back off' if held else 'screen not still', w, now, text)
            return
        if closing and w['closes'] < spec.get('max_closes', 8):
            keys, kind = spec.get('close_keys', ['alt+f4']), 'close'
        elif (not selective or matched) and w['presses'] < spec.get('max', 12):
            keys = [spec['keys'][w['presses']] if w['presses'] < len(spec.get('keys', [])) else spec.get('then', 'ret')]
            kind = 'press'
        else:
            self._wizard_block('presses used up' if w['presses'] >= spec.get('max', 12) else
                               'focus on another program' if text and not own else
                               'focus on an unowned window' if text and unowned else
                               'focus not matched' if text else 'no focus record', w, now, text)
            return
        if self._wizard_cancel_only(w, text, keys):
            self._wizard_block('only Cancel button', w, now, text)
            return
        w['closes' if kind == 'close' else 'presses'] += 1
        for k in keys:
            self._press(chord(k), qmp)
        w['last_action'] = now
        if kind == 'press' and rule == 'small':
            w['unanswered'] = w.get('unanswered', 0) + 1
        if len(log) < 64:
            log.append({'t': self._rel(now), 'kind': kind, 'keys': keys, 'focus': text[:160],
                        'idle': round(now - w['last_change'], 1), 'rule': rule,
                        **({'backoff': scale} if rule == 'small' and scale > 1 else {}),
                        **({'pid': target['pid'], 'exe': target['exe']} if target and kind == 'press' else {})})

    def _family(self, name=None):
        """fx-endsession round 2: the running Win32 processes started at or
        after the first line of step `name` (the whole boot without one)."""
        self.programs.scan(self.parser.lines)
        start = 0
        if name is not None:
            row = next(s for s in self.state if s['name'] == name)
            start = row.get('first_line', 0)
        return self.programs.since(start)

    def _switch(self, tabs, qmp):
        """Alt held, Tab `tabs` times, Alt released: the switcher's entry
        `tabs` places after the active window (apps/desktop/shell.c
        switcher_start: most recently active first)."""
        qmp.input_events([key_event('alt', True)])
        time.sleep(KEY_HOLD)
        for _ in range(tabs):
            qmp.input_events([key_event('tab', True)])
            time.sleep(KEY_HOLD)
            qmp.input_events([key_event('tab', False)])
            time.sleep(KEY_HOLD)
        qmp.input_events([key_event('alt', False)])

    @staticmethod
    def _program_text(program):
        windows = Programs.open_windows(program)
        return '%s (pid %d, %s)' % (program['exe'], program['pid'],
                                    'windows ' + ', '.join(windows) if windows else 'no window shown')

    def _close_programs(self, step, now, qmp):
        """fx-endsession round 2: close what an installer left open, as a
        user does before Shut Down (module docstring). True once nothing of
        theirs is open."""
        spec = {'idle': CLOSE_IDLE, **step['close_programs']}; ctx = self.ctx
        c = ctx.setdefault('closer', {'last_action': now, 'last_change': now, 'last_large': now, 'hash': None, 'next': now,
                                      'focus': None, 'focus_since': None, 'changes': None, 'quiet_since': now,
                                      'presses': {}, 'fronts': 0, 'seen': {}})
        record = self.state[self.index].setdefault('close_programs', {'closed': [], 'left_running': [], 'actions': []})
        live = self._family(spec.get('since'))
        if self.programs.changes != c['changes']:
            c['changes'] = self.programs.changes; c['quiet_since'] = now
        for pid in [k for k in c['seen'] if k not in live]:
            record['closed'].append({**c['seen'].pop(pid), 'presses': c['presses'].get(pid, 0)})
        opened = {pid: program for pid, program in live.items() if Programs.open_windows(program)}
        for pid, program in opened.items():
            c['seen'].setdefault(pid, {'pid': program['pid'], 'exe': program['exe']})
        if not opened:
            # Nothing of theirs is on the screen. A program just started may
            # still be loading: `quiet` with no process at all, `grace` while
            # one runs without a window (then it is a background process).
            wait = spec.get('grace', CLOSE_GRACE) if live else spec.get('quiet', CLOSE_QUIET)
            if now - max(c['quiet_since'], c['last_action']) < wait:
                if self._expired(ctx['deadline'], self._step_seconds(), now):
                    raise StepFailure('step %s: timeout after %.0f s: the programs started by the installer keep changing: %s' % (
                        step['name'], step.get('timeout', DEFAULT_TIMEOUT),
                        '; '.join(self._program_text(v) for _, v in sorted(live.items())) or 'none running'), 'timeout')
                return False
            record['left_running'] = [{'pid': v['pid'], 'exe': v['exe']} for _, v in sorted(live.items())]
            return True
        still = '; '.join(self._program_text(v) for _, v in sorted(opened.items()))
        if self._expired(ctx['deadline'], self._step_seconds(), now):
            raise StepFailure('step %s: timeout after %.0f s: programs still open: %s' % (
                step['name'], step.get('timeout', DEFAULT_TIMEOUT), still), 'timeout')
        focus = self.programs.focus
        text = focus['text'] if focus else ''
        if text != c['focus']:
            c['focus'] = text; c['focus_since'] = now
        if not self._wizard_observe(c, spec, now, qmp):
            return False
        target = opened.get(focus['pid']) if focus else None
        rule = self._wizard_ready(c, spec, now, target is not None)
        if rule is None:
            self._wizard_block('screen not still', c, now, text)
            return False
        entry = {'t': self._rel(now), 'focus': text[:160], 'idle': round(now - c['last_change'], 1), 'rule': rule}
        if target is not None:
            pid = str(target['pid']); used = c['presses'].get(pid, 0)
            if used >= spec.get('max', CLOSE_MAX):
                raise StepFailure('step %s: %s is still open after %d presses of %s; the window in front is %s' % (
                    step['name'], self._program_text(target), used, '+'.join(spec.get('keys', ['alt+f4'])), text[:120] or '-'), 'other')
            keys = spec.get('keys', ['alt+f4'])
            for k in keys:
                self._press(chord(k), qmp)
            c['presses'][pid] = used + 1; c['fronts'] = 0
            entry.update(kind='close', keys=keys, pid=target['pid'], exe=target['exe'])
        else:
            if c['fronts'] >= spec.get('front_max', CLOSE_FRONT_MAX):
                raise StepFailure('step %s: could not bring a window of %s forward in %d attempts; the focus stays on %s' % (
                    step['name'], still, c['fronts'], text[:120] or 'no window'), 'other')
            c['fronts'] += 1
            self._switch(c['fronts'], qmp)
            entry.update(kind='front', keys=['alt+tab x%d' % c['fronts']])
        c['last_action'] = now
        if len(record['actions']) < 64:
            record['actions'].append(entry)
        return False

    def _check_screen(self, step, qmp):
        if step['name'] == 'gameplay' and self.gameplay_checkpoint is not None:
            path = self.directory / ('screen-%02d-gameplay.ppm' % self.index)
            self.gameplay_checkpoint.replace(path)
            self.gameplay_checkpoint = None
            if path.name not in self.screens:
                self.screens.append(path.name)
        else:
            path = self._screendump(qmp, step['name'])
        spec = step['screen']
        if 'indexed_ddraw' in spec:
            import indexed_ddraw_cases
            width, height, _ = self.read_ppm(path)
            model = spec['indexed_ddraw']
            try:
                spec = {**spec, **indexed_ddraw_cases.checkpoint(model['width'], model['height'], model['cycled'], width, height)}
            except ValueError as error:
                raise StepFailure(str(error), 'screen') from error
        if spec.get('desktop', True) and self.observe_screen:
            observed = self.observe_screen(path, {'geometry': spec.get('geometry')})
        else:
            width, height, _ = self.read_ppm(path)
            observed = {'width': width, 'height': height, 'failures': []}
            if spec.get('geometry') and [width, height] != list(spec['geometry']):
                observed['failures'].append('geometry %dx%d differs from %dx%d' % (width, height, *spec['geometry']))
        self._record(screen={k: v for k, v in observed.items() if k in ('width', 'height', 'failures', 'regions', 'ppm_sha256')},
                     screen_file=path.name)
        if observed['failures']:
            raise StepFailure('step %s: screen check failed: %s' % (step['name'], ', '.join(observed['failures'])), 'screen')
        if 'sha256' in spec:
            width, height, _ = self.read_ppm(path)
            x, y, w, h = spec['region']
            if x + w > width or y + h > height:
                raise StepFailure('gameplay region outside screen', 'screen')
            actual = screen_hash(self.read_ppm, path, spec['region'])
            self._record(gameplay_sha256=actual, expected_sha256=spec['sha256'])
            if actual != spec['sha256']:
                raise StepFailure('gameplay frame does not match reviewed checkpoint', 'screen')

    def _begin_timeout_dump(self, now, qmp, reason, kind, fallback=False):
        record = {'requested': self._rel(now), 'guest_time': self.parser.guest_time.summary(),
                  'lines': [], 'status': 'waiting'}
        self.state[self.index].setdefault('timeout_dumps', []).append(record)
        self.timeout_dump = {'record': record, 'from': len(self.parser.lines), 'seq': None,
                             'deadline': now + DUMP_HOST_SECONDS, 'reason': reason,
                             'kind': kind, 'fallback': fallback, 'requested': now, 'queued': False}
        try:
            qmp.command('send-key', {'keys': [{'type': 'qcode', 'data': k} for k in SYSRQ_KEYS],
                                     'hold-time': SYSRQ_HOLD_MS})
            self.timeout_dump['queued'] = True
        except (OSError, RuntimeError, ValueError, TimeoutError) as error:
            record.update(status='qmp-error', error=str(error))
        self._poll_timeout_dump(now, qmp)

    def _poll_timeout_dump(self, now, qmp):
        pending = self.timeout_dump; record = pending['record']
        for row in self.parser.lines[pending['from']:]:
            text = row['text']
            if text.startswith('[hungtask] '):
                # Kernel dumps are bounded; retain an explicit cap for malformed guests too.
                if len(record['lines']) < 4096:
                    record['lines'].append(text[:512])
                else:
                    record['truncated'] = True
                begin = re.match(r'^\[hungtask\] dump reason=sysrq-t seq=(\d+) ', text)
                if begin:
                    pending['seq'] = begin[1]
                end = re.match(r'^\[hungtask\] dump-end seq=(\d+) ', text)
                if end and end[1] == pending['seq']:
                    record['status'] = 'complete'
        pending['from'] = len(self.parser.lines)
        if record['status'] == 'waiting' and now < pending['deadline']:
            return
        if record['status'] == 'waiting':
            record['status'] = 'timeout'
        record['finished'] = self._rel(now)
        self.timeout_dump = None
        if pending['queued']:
            self.sysrq_hold = {'requested': pending['requested'], 'record': record}
        if pending['fallback']:
            step = self.steps[self.index]; ctx = self.ctx; fallback = step['fallback']
            ctx['fallback'] = True
            self._record(fallback_started=self._rel(now))
            ctx['queue'] = self._expand(fallback['actions'])
            self.cursor = max(self.cursor, len(self.parser.lines))
            self._arm(now)   # ctx['fallback'] is set: the fallback's own timeout
            ctx['due'] = now
            self.phase = 'fallback'
        else:
            self._fail_step(now, qmp, pending['reason'], pending['kind'], collected=True)

    def _fail_step(self, now, qmp, reason, kind='other', collected=False):
        """A blocking failure stops the script unless on_fail is continue; a
        known failure (known_failure, matching its `on` kind) and a failure
        of a step that is not required are recorded and the script goes on."""
        if self.index >= len(self.steps):
            self._stop(reason)
            return
        if not collected and (kind == 'timeout' or 'wait_screen timed out' in reason):
            self._begin_timeout_dump(now, qmp, reason, kind)
            return
        step = self.steps[self.index]
        self._record(status='fail', reason=reason, failure_kind=kind, finished=self._rel(now))
        try:
            self._screendump(qmp, 'fail')
        except (OSError, RuntimeError, ValueError, TimeoutError):
            pass   # fx-hlacc3: also ScreendumpWithheld (an OSError) while a private field may show
        known = step.get('known_failure')
        if self.case_timeout_reason:
            self._stop(self.case_timeout_reason)
            return
        if known and known.get('on', 'any') in ('any', kind):
            self._record(status='known_fail', known_failure=known)
        elif step.get('required', True) and step.get('on_fail', 'stop') == 'stop':
            self._stop(reason)
            return
        self._next()

    def _stop(self, reason):
        self.failed = reason
        for row in self.state[self.index + 1:]:
            if row['status'] == 'pending':
                row.update(status='not_run', reason='an earlier step failed')

    def abandon(self, reason):
        """The run ended (deadline, forbidden line, QEMU exit) inside a step."""
        if self.index < len(self.steps) and self.state[self.index]['status'] == 'pending':
            self.state[self.index].update(status='fail', reason=reason)
            self._stop(reason)

    # -- after the run --
    def window(self, bound, end):
        """A timeline index: `from` a step is where its wait began, `to` a step
        is where it ended (its last match or the start of its actions); None
        when that step never ran."""
        if bound in (None, 'start', 'end'):
            return len(self.parser.lines) if bound == 'end' or (bound is None and end) else 0
        row = next((s for s in self.state if s['name'] == bound), None)
        if not row or row['status'] == 'not_run' or 'first_line' not in row:
            return None
        return row.get('last_line', len(self.parser.lines)) if end else row['first_line']

    def evaluate(self):
        """Assertions and figures over the recorded timeline."""
        out = {'assertions': [], 'figures': {}}
        for item in self.case.get('assertions', []):
            start, end = self.window(item.get('from'), False), self.window(item.get('to'), True)
            row = {'name': item['name'], 'check': item.get('check', 'main'), 'required': item.get('required', True)}
            if item.get('known_failure'):
                row['known_failure'] = item['known_failure']
            pattern = self.substitute(item['pattern'], strict=False)
            if start is None or end is None or pattern is None:
                row.update(status='not_run', reason='window step did not run' if pattern is not None else 'placeholder never captured')
                out['assertions'].append(row); continue
            hits = [r for r in self.parser.lines[start:end] if pattern.match(r['text'])]
            if item.get('tcg_user_work'):
                gaps = [responsiveness_gap(h, self.parser.lines) for h in hits]
                row['gaps'] = gaps
                row['raw_count'] = len(hits)
                hits = [h for h, g in zip(hits, gaps) if g['classification'] != 'tcg-user-work']
            ok = len(hits) >= item.get('min', 0) and ('max' not in item or len(hits) <= item['max'])
            row.update(status='pass' if ok else ('known_fail' if item.get('known_failure') else 'fail'), count=len(hits),
                       window=[start + 1, end], first=[{'line': h['i'] + 1, 'text': h['text'][:200]} for h in hits[:3]])
            out['assertions'].append(row)
        for item in self.case.get('figures', []):
            start, end = self.window(item.get('from'), False), self.window(item.get('to'), True)
            pattern = self.substitute(item['pattern'], strict=False)
            if start is None or end is None or pattern is None:
                out['figures'][item['name']] = {'check': item.get('check', 'main'), 'status': 'not_run'}; continue
            hits = [r for r in self.parser.lines[start:end] if pattern.match(r['text'])]
            value = REDUCER_FUNCTIONS[item.get('reducer', 'lines')](hits)
            out['figures'][item['name']] = {'check': item.get('check', 'main'), 'window': [start + 1, end], **value,
                                            **({'page': False} if item.get('page') is False else {})}
        return out

    def finish(self, result, disk=None, selftest=None):
        evaluation = self.evaluate()
        checks = {}
        rank = {'pass': 0, 'not_run': 1, 'known_fail': 2, 'fail': 3}
        def note(check, status, required, known):
            if status == 'skipped':
                return
            row = checks.setdefault(check, {'status': 'pass', 'items': 0})
            row['items'] += 1
            effective = status if required or status in ('pass', 'not_run', 'known_fail') else 'fail_optional'
            if effective == 'fail_optional':
                row['optional_failures'] = row.get('optional_failures', 0) + 1; return
            if rank.get(effective, 3) > rank[row['status']]:
                row['status'] = effective
        for state in self.state:
            note(state['check'], state['status'], state['required'], state['status'] == 'known_fail')
        for row in evaluation['assertions']:
            note(row['check'], row['status'], row['required'], 'known_failure' in row)
        if disk is not None:
            note(disk['check'], disk['status'], disk['required'], False)
        if self.case.get('dos_game'):
            title, _ = dos_games.title_for(self.case['dos_game']['title'], self.root)
            start, end = self.window('play', False), self.window('play', True)
            play=next((s for s in self.state if s['name']=='play'),{})
            timed=self.launched is not None and self.output_clock_origin is not None and type(play.get('finished')) in (int,float)
            end_time=play['finished']+self.launched-self.output_clock_origin if timed else None
            output = dos_output.assess(self.parser.lines[start:end] if start is not None and end is not None else [],
                                       int(self.vars.get('game_vm', 0)), int(self.vars.get('game_gen', 0)), title['audio'], end_time=end_time)
            if end_time is None:
                output['failures'].append('missing gameplay timing'); output['status']='fail'
            output['waveform'] = self.audio_waveform or {'status': 'fail', 'failures': ['no gameplay sink capture']}
            if output['waveform']['status'] != 'pass': output['status'] = 'fail'
            evaluation['dos_output'] = output
            note('delivered-audio', output['status'], True, False)
            # fx-dosreg: how each key reached the game (make-to-break exposure the
            # kernel recorded). Evidence for a failed input step; never a verdict.
            evaluation['dos_keys'] = dos_keys.assess(self.parser.lines, int(self.vars.get('game_vm', 0)),
                                                     int(self.vars.get('game_gen', 0)), self.state)
            if title['coverage_targets']['extender'] != 'none':
                first, last = self.window('vm', False), self.window('returned', True)
                client = dos_extender_matrix.client_evidence(
                    self.parser.lines[first:last] if first is not None and last is not None else [],
                    int(self.vars.get('game_vm',0)), int(self.vars.get('game_gen',0)))
                evaluation['dos_dpmi'] = client
                note('dpmi-host', client['status'], True, False)
        if 'selftest' in self.case:
            note('selftest', selftest['status'] if selftest else 'fail', True, False)
        play_gate = None
        if 'play_gate' in self.case:
            try:
                play_gate = win32_play.verify_capture(self.case['play_gate'], result['image']['sha256'], self.root)
            except (OSError, ValueError, KeyError, EvidenceError) as error:
                play_gate = {'outcome': 'not_run', 'missing': [str(error)]}
            note('game', play_gate['outcome'], True, False)
            if result.get('outcome') == 'pass' and play_gate['outcome'] != 'pass':
                result['outcome'] = play_gate['outcome']
                result['reason'] = 'required sustained-play evidence incomplete or failed'
        failing = sorted(c for c, r in checks.items() if r['status'] == 'fail')
        summary = {'item': self.case['item'], 'title': self.case['title'], 'blocking': self.case.get('blocking', True),
                   'steps': self.state, 'checks': checks, 'variables': self.vars, 'observations': self.observations,
                   'media': {n: {'path': Path(m['path']).name, 'root_entries': m['root_entries'], 'label': m['label'],
                                 'joliet': m['joliet'], **({'volume_sequence': m['volume_sequence']} if 'volume_sequence' in m else {})}
                             for n, m in self.media.items()},
                   'boots': self.parser.boot, 'serial_lines': len(self.parser.lines), 'dropped_lines': self.parser.dropped,
                   'kept_screens': self.screens, 'guest_time': self.parser.guest_time.summary(), **evaluation}
        if self.case.get('items'):
            summary['items'] = {number: {'checks': names, 'status': max((checks.get(n, {'status': 'not_run'})['status'] for n in names),
                                                                        key=lambda s: rank.get(s, 3))}
                                for number, names in sorted(self.case['items'].items(), key=lambda kv: int(kv[0]))}
        if disk is not None:
            summary['disk'] = disk
        if selftest is not None:
            summary['selftest'] = selftest
        if self.failed:
            summary['stopped'] = self.failed
        changed = self.media_unchanged()
        if changed:
            summary['media_changed'] = changed
        result['acceptance'] = summary
        if play_gate is not None:
            summary['play_gate'] = play_gate
        if result.get('outcome') == 'pass' and (failing or changed or self.failed):
            result['outcome'] = 'fail'
            result['reason'] = ('acceptance checks failed: ' + ', '.join(failing)) if failing else \
                ('generated media changed: ' + ', '.join(changed)) if changed else 'acceptance stopped: ' + str(self.failed)
        return summary


# ---- reducers ------------------------------------------------------------------

FIELD = re.compile(r'([a-z_]+)=([^ ]+)')


def fields(text):
    return dict(FIELD.findall(text))


def reduce_dosvm_perf(hits):
    """[dosvm] perf / perf_port / perf_cost lines (dosvm_perf.inc perf_periodic,
    every 2 s while the VM runs): the window counters the T23 logs use."""
    samples, ports, costs = [], {}, {}
    for row in hits:
        text = row['text']; f = fields(text)
        try:
            if text.startswith('[dosvm] perf vm='):
                samples.append({k: int(f[k]) for k in ('exits', 'gp', 'pf', 'db', 'timer', 'pm', 'busy_pm') if k in f})
            elif text.startswith('[dosvm] perf_port '):
                p = ports.setdefault(f['port'], [0, 0]); p[0] += int(f['exits']); p[1] += int(f['us'])
            elif text.startswith('[dosvm] perf_cost '):
                c = costs.setdefault(f['cause'], [0, 0]); c[0] += int(f['exits']); c[1] += int(f['us'])
        except (KeyError, ValueError):
            continue
    def stat(key, how):
        values = [s[key] for s in samples if key in s]
        return how(values) if values else None
    return {'samples': len(samples),
            'exits_median': stat('exits', statistics.median), 'exits_max': stat('exits', max),
            'busy_pm_median': stat('busy_pm', statistics.median), 'busy_pm_max': stat('busy_pm', max),
            'active_samples': sum(1 for s in samples if s.get('exits', 0) > 0),
            'top_ports': [{'port': p, 'exits': v[0], 'us': v[1]} for p, v in sorted(ports.items(), key=lambda x: -x[1][1])[:5]],
            'top_costs': [{'cause': c, 'exits': v[0], 'us': v[1]} for c, v in sorted(costs.items(), key=lambda x: -x[1][1])[:5]],
            'first_line': hits[0]['i'] + 1 if hits else None, 'last_line': hits[-1]['i'] + 1 if hits else None}


REDUCER_FUNCTIONS = {
    'dosvm_perf': reduce_dosvm_perf,
    'lines': lambda hits: {'count': len(hits), 'lines': [{'line': h['i'] + 1, 'text': h['text'][:200]} for h in hits[:20]]},
    'count': lambda hits: {'count': len(hits)},
    'first': lambda hits: {'count': len(hits), 'line': hits[0]['i'] + 1 if hits else None, 'text': hits[0]['text'][:200] if hits else None},
    'last': lambda hits: {'count': len(hits), 'line': hits[-1]['i'] + 1 if hits else None, 'text': hits[-1]['text'][:200] if hits else None},
}


# ---- disk check ------------------------------------------------------------------

def disk_check(spec, delta, case=None):
    """Independent overlay evidence (win32_inventory.delta): installed files and
    a Start-menu link, compared case-insensitively. A case with a base_image
    is judged on the final disk it ran on (disk_probe's `state`): files and
    links that came with the base count, each row names its origin."""
    if delta.get('error'):
        return {'check': spec.get('check', 'disk'), 'required': spec.get('required', True), 'status': 'fail',
                'error': delta['error'], 'files': [], 'menu_links': [], 'link_targets': [], 'menu_link_ok': False}
    if case is not None and case.get('base_image'):
        return final_disk_check(spec, delta)
    import native_paths
    layout = native_paths.Layout(delta.get('layout', 0),
                                 [(s, t) for s, t, scope in delta.get('path_views', []) if scope == native_paths.views().MACHINE])
    profile = None
    if layout.layout and 'profile_uid' in spec:
        profile = delta.get('profiles', {}).get(str(spec['profile_uid']))
        if not profile:
            return {'check': spec.get('check', 'disk'), 'required': spec.get('required', True), 'status': 'fail',
                    'error': 'no committed profile for uid %d' % spec['profile_uid'],
                    'files': [], 'menu_links': [], 'link_targets': [], 'menu_link_ok': False}
    def key(path):
        return native_paths.dos_physical(layout, path.replace('/', '\\'), profile).casefold()
    # Temp is excluded from the installed-file count, but a fixture may
    # explicitly require one exact Temp output (including its digest).
    written = {key(r['path']): r for r in [*delta.get('added', []), *delta.get('changed', []), *delta.get('temp', [])]
               if r.get('kind') == 'file'}
    rows, ok = [], True
    for want in spec.get('files', []):
        got = written.get(key(want['path']))
        good = bool(got) and all(got.get(k) == want[k] for k in ('size', 'sha256') if k in want)
        rows.append({'path': want['path'], 'present': bool(got), 'size': got and got.get('size'), 'match': good})
        ok = ok and good
    links = delta.get('menu_links', [])
    targets = [l for l in delta.get('links', []) if l['path'] in links]
    wanted = spec.get('menu_link_target')
    # fx-hlacc3: the links that satisfy the spec, named with their targets
    # (acc-hl: the Half-Life shortcut and its hl.exe); a foreign-format link
    # (an installer's own MS-SHLLINK file) counts as before.
    found = [l for l in targets if not wanted or wanted.casefold() in (l.get('target') or '').casefold()
             or l.get('target') == '<foreign>']
    link_ok = bool(links) and bool(found)
    if spec.get('menu_links') is False or not spec.get('files'):
        link_ok = True   # fx-acc1: no Start-menu link expected (the IS5 test engine); fx-accuninst: an absence-only spec
    absence, absent_ok = absence_check(spec, delta)
    unchanged, unchanged_ok = unchanged_check(spec, delta)
    installed, installed_ok = installed_check(spec, delta)
    ok = ok and installed_ok
    return {'check': spec.get('check', 'disk'), 'required': spec.get('required', True),
            'status': 'pass' if ok and link_ok and absent_ok and unchanged_ok else 'fail', 'files': rows,
            # fx-hlacc3: every new or rewritten Start-menu link (the first 20
            # of an alphabetical list were all system links in acc-hl c68b3d46).
            'menu_links': links, 'menu_link_count': len(links), 'menu_link_found': found,
            **({'installed': installed} if installed is not None else {}),
            'link_targets': targets, 'menu_link_ok': link_ok, **({'absence': absence} if absence else {}),
            **({'unchanged': unchanged} if unchanged is not None else {})}


def final_disk_check(spec, delta):
    """fx-hlacc3 round 2 (acc-hl-play 802cca85 reported hl.exe and hw.dll
    missing and no menu link: they were on its base image, not in the run's
    delta). The files and Start-menu links of the run's final C:, with the
    origin of each: `run` (written by this run) or `base` (on the image)."""
    import native_paths
    out = {'check': spec.get('check', 'disk'), 'required': spec.get('required', True), 'scope': 'final',
           'files': [], 'menu_links': [], 'link_targets': [], 'menu_link_ok': False}
    state = (delta.get('probe') or {}).get('state')
    if not isinstance(state, dict) or len(state.get('files', [])) != len(spec.get('files', [])):
        return {**out, 'status': 'fail', 'error': 'the final-disk probe did not run'}
    layout = native_paths.Layout(delta.get('layout', 0),
                                 [(s, t) for s, t, scope in delta.get('path_views', []) if scope == native_paths.views().MACHINE])
    def key(path):
        return native_paths.dos_physical(layout, path.replace('/', '\\')).casefold()
    written = {key(r['path']) for r in [*delta.get('added', []), *delta.get('changed', [])]}
    ok = True
    for want, got in zip(spec.get('files', []), state['files']):
        good = got['present'] and all(got.get(k) == want[k] for k in ('size', 'sha256') if k in want)
        out['files'].append({'path': want['path'], 'present': got['present'], 'size': got.get('size'), 'match': good,
                             'origin': ('run' if key(want['path']) in written else 'base') if got['present'] else None})
        ok = ok and good
    links = state.get('menu_links', [])
    wanted = spec.get('menu_link_target')
    # A link in another format names no target: on a whole disk it cannot
    # stand for the wanted program (it does in a run's delta, disk_check).
    found = [{**l, 'origin': 'run' if key(l['path']) in written else 'base'} for l in links
             if not wanted or wanted.casefold() in (l.get('target') or '').casefold()]
    link_ok = bool(found) or spec.get('menu_links') is False or not spec.get('files')
    absence, absent_ok = absence_check(spec, delta)
    unchanged, unchanged_ok = unchanged_check(spec, delta)
    out.update(status='pass' if ok and link_ok and absent_ok and unchanged_ok else 'fail',
               menu_links=[l['path'] for l in links], menu_link_count=len(links), menu_link_found=found,
               link_targets=links, menu_link_ok=link_ok, written_menu_links=len(delta.get('menu_links', [])),
               **({'absence': absence} if absence else {}), **({'unchanged': unchanged} if unchanged is not None else {}))
    return out


def absence_check(spec, delta):
    """fx-accuninst: every probe the spec names must have run and found nothing."""
    wanted = disk_probe(spec)
    if not wanted:
        return None, True
    found = delta.get('probe') or {}
    wanted = {k: v for k, v in wanted.items() if k != 'profile_uid'}   # a parameter of the probes, not evidence
    if found.get('error'):
        return {'error': found['error'], **{k: found.get(k) for k in wanted}}, False
    ok = True
    for key in ('absent', 'registry_absent', 'text_absent'):
        if key in wanted:
            rows = found.get(key)
            ok = ok and rows is not None and len(rows) == len(wanted[key]) and all(not r['count'] for r in rows)
    if 'registry_present' in wanted:
        rows = found.get('registry_present')
        ok = ok and rows is not None and len(rows) == len(wanted['registry_present']) and all(r['count'] for r in rows)
    if 'nested_absent' in wanted:
        nested = found.get('nested_absent')
        ok = ok and bool(nested) and not nested.get('error') and len(nested.get('paths', [])) == len(wanted['nested_absent']['paths']) \
            and not any(r['present'] for r in nested['paths'])
    if 'text_absent' in wanted:
        # The file itself must exist: absence from a missing registry root proves nothing.
        ok = ok and all(r['exists'] for r in found.get('text_absent', []))
    if 'dos_c' in wanted:
        rows = found.get('dos_c')
        expected = sum(len(v) for v in wanted['dos_c'].values())
        ok = ok and bool(rows) and not rows.get('error') and len(rows.get('paths', [])) == expected \
            and all(r['present'] == (r['want'] == 'present') for r in rows['paths'])
    return {k: found.get(k) for k in wanted}, ok


INSTALLED_SKIP = ('temp', 'windows')


def installed_check(spec, delta):
    """fx-inst-acceptance: an installer that "copied" files (census stage
    `copied`, tests/host/win32/installers/census.py program_files): at least
    `min_files` files were added outside a TEMP or WINDOWS directory (and any
    other path component `skip` names), whatever the installer calls them."""
    want = spec.get('installed')
    if not want:
        return None, True
    skip = {s.casefold() for s in (*INSTALLED_SKIP, *want.get('skip', []))}
    rows = [r['path'] for r in delta.get('added', []) if r.get('kind') == 'file'
            and not skip & set(r['path'].replace('/', '\\').casefold().split('\\')[1:-1])]
    ok = 'error' not in delta and len(rows) >= want['min_files']
    return {'min_files': want['min_files'], 'found': len(rows)}, ok


def unchanged_check(spec, delta):
    """fx-accuninst G10: the named C: files are neither changed nor removed."""
    paths = spec.get('unchanged')
    if not paths:
        return None, True
    touched = {r['path'].replace('/', '\\').casefold() for r in [*delta.get('changed', []), *delta.get('removed', [])]}
    rows = [{'path': p, 'unchanged': p.replace('/', '\\').casefold() not in touched} for p in paths]
    return rows, 'error' not in delta and all(r['unchanged'] for r in rows)


# ---- NetSurf site cases (f6:browser probe cases with browser_sites) ----------------

def browser_sites_report(result, serial_text):
    """Fetch and layout records of an f6:browser case served from site snapshots.

    Same-site transport failures (a `[netsurf] fetch url=https://fixture.test/...
    stage=error` line) fail the case; other hosts (fonts, analytics) cannot be
    reached from the restricted user network and are recorded only. HTTP 404s
    are paths the snapshot does not hold (recorded, not a CiukiOS failure)."""
    requests = result.get('browser_fixture', {}).get('requests', [])
    site = [r for r in requests if r.get('site')]
    fetch = re.compile(r'^(?:\[console\] )?\[netsurf\] fetch url=(\S+) stage=(\S+) code=([0-9]+)')
    errors, others, layout, done = [], [], [], 0
    for line in serial_text.splitlines():
        line = line.rstrip('\r')
        match = fetch.match(line)
        if match and match[2] == 'error':
            (errors if '//fixture.test/' in match[1] else others).append(line[:200])
        elif match and match[2] == 'done':
            done += 1
        if re.match(r'^(?:\[console\] )?\[netsurf\] (?:layout slow|exit reason=)', line):
            layout.append(line[:200])
    report = {'site_requests': len(site), 'served': sum(1 for r in site if r.get('status') == 200),
              'missing_from_snapshot': sorted({r['path'] for r in site if r.get('status') == 404})[:40],
              'aliases': sorted({'%s->%s' % (r['path'], r['alias']) for r in site if r.get('alias')}),
              'fetches_done': done, 'fixture_fetch_errors': errors[:20], 'other_host_fetch_errors': len(others),
              'other_host_examples': others[:5], 'layout_records': layout[:20],
              'layout_rejections': sum(1 for l in layout if 'accepted=0' in l)}
    result['browser_sites'] = report
    if errors and result.get('outcome') == 'pass':
        result['outcome'] = 'fail'; result['reason'] = 'NetSurf fetch errors on fixture-served site resources'
    return report


# ---- summary ---------------------------------------------------------------------

def outcome_label(row):
    """PASS, PASS* (known failures only), FAIL, NOT_RUN for one case row."""
    outcome = (row.get('outcome') or 'not_run').upper()
    acc = (row.get('evidence') or {}).get('acceptance') or {}
    if outcome == 'PASS' and any(c['status'] == 'known_fail' for c in acc.get('checks', {}).values()):
        return 'PASS*'
    return outcome


INSTALLER_STAGES = ('started', 'ui', 'copied', 'completed')


def installer_stage(checks):
    """fx-inst-acceptance: the highest census stage (started < ui < copied <
    completed) whose check passed, for a case that declares them; `none` when
    even `started` did not pass. Cases without the stage checks return None."""
    if not {'started', 'completed'} <= set(checks):
        return None
    reached = [s for s in INSTALLER_STAGES if checks.get(s, {}).get('status') == 'pass']
    return reached[-1] if reached else 'none'


def describe(row):
    """Key figures of one case for the one-page summary."""
    evidence = row.get('evidence') or {}
    out = []
    acc = evidence.get('acceptance')
    if acc:
        clock = acc.get('guest_time')
        if clock:
            out.append('guest clock: last_serial_guest_ms=%s guest/host=%s timeout_rate=%.3f' % (
                clock['last_serial_guest_ms'],
                'uncalibrated' if clock['guest_host_rate'] is None else '%.3f' % clock['guest_host_rate'],
                clock['timeout_rate']))
        checks = ', '.join('%s %s' % (name, check['status'].upper()) for name, check in acc.get('checks', {}).items())
        if checks:
            out.append('checks: ' + checks)
        stage = installer_stage(acc.get('checks', {}))
        if stage:
            out.append('installer stage: ' + stage)
        for figure, value in acc.get('figures', {}).items():
            if value.get('page') is False:
                continue   # in result.json only
            if value.get('status') == 'not_run':
                out.append('%s: not run' % figure)
            elif 'samples' in value:
                ports = ' '.join('%s:%d/%dus' % (p['port'], p['exits'], p['us']) for p in value.get('top_ports', [])[:3])
                costs = ' '.join('%s:%dus' % (c['cause'], c['us']) for c in value.get('top_costs', [])[:2])
                out.append('%s: samples=%s exits med=%s max=%s busy_pm med=%s ports %s cost %s' % (
                    figure, value['samples'], value['exits_median'], value['exits_max'], value['busy_pm_median'], ports or '-', costs or '-'))
            elif 'lines' in value:
                out.append('%s: %d line(s)%s' % (figure, value['count'], ', first: ' + value['lines'][0]['text'][:110] if value['count'] else ''))
            elif 'text' in value:
                out.append('%s: %s' % (figure, (value['text'] or 'none')[:120]))
            else:
                out.append('%s: %s' % (figure, value.get('count')))
        for step in [s for s in acc.get('steps', []) if s['status'] in ('fail', 'known_fail')][:4]:
            out.append('step %s %s: %s%s' % (step['name'], step['status'].upper(), step.get('reason', '')[:150],
                                             ' (directive %s)' % step['known_failure']['directive'] if step.get('known_failure') else ''))
        for assertion in acc.get('assertions', []):
            if assertion.get('raw_count'):
                gaps = assertion['gaps']
                out.append('responsiveness %s: raw=%u ciukios-or-unattributed=%u tcg-user-work=%u' % (
                    assertion['name'], assertion['raw_count'], assertion['count'],
                    sum(g['classification'] == 'tcg-user-work' for g in gaps)))
                for g in gaps[:3]:
                    out.append('gap line=%s pid=%s tid=%s %s user_ms=%s kernel_ms=%s blocked_ms=%s%s' % (
                        g['line'], g['pid'], g.get('tid', '?'), g['classification'],
                        g.get('user_ms', '?'), g.get('kernel_ms', '?'), g.get('blocked_ms', '?'),
                        '' if 'blocked_total_ms' not in g else ' blocked_total_ms=%s declared_wait_ms=%s longest=%s' % (
                            g['blocked_total_ms'], '?' if g['declared_wait_ms'] is None else g['declared_wait_ms'],
                            ','.join('%s:%u' % tuple(c) for c in g['longest_calls']) or '-')))
            if assertion['status'] != 'pass':
                out.append('assertion %s %s (count %s)%s' % (assertion['name'], assertion['status'].upper(), assertion.get('count'),
                           ' directive: ' + str(assertion['known_failure'].get('directive')) if assertion.get('known_failure') else ''))
        if acc.get('disk'):
            d = acc['disk']
            out.append('disk %s%s: files %s, menu links %d%s' % (
                d['status'].upper(), ' (final disk of the base image)' if d.get('scope') == 'final' else '', ', '.join(
                '%s=%s%s' % (Path(f['path'].replace('\\', '/')).name, 'ok' if f['match'] else 'missing' if not f['present'] else 'differs',
                             '(%s)' % f['origin'] if f.get('origin') else '')
                for f in d['files']), len(d.get('menu_links', [])), ' error: ' + d['error'][:80] if d.get('error') else ''))
            for link in (d.get('menu_link_found') or [])[:4]:   # fx-hlacc3: the shortcut the spec looked for
                out.append('disk menu link: %s -> %s%s' % (link['path'], link.get('target') or '-',
                                                          ' (%s)' % link['origin'] if link.get('origin') else ''))
            for row in d.get('unchanged') or []:
                if not row['unchanged']:
                    out.append('disk unchanged: %s was changed or removed' % row['path'])
            for key, rows in (d.get('absence') or {}).items():
                if key == 'dos_c':
                    wrong = ['%s %s' % (r['path'], 'present' if r['present'] else 'absent')
                             for r in (rows or {}).get('paths', []) if r['present'] != (r['want'] == 'present')]
                    out.append('disk dos_c: %s' % ((rows or {}).get('error') or ('wrong: ' + ', '.join(wrong) if wrong else 'as expected')))
                elif key == 'nested_absent':
                    left = [r['path'] for r in (rows or {}).get('paths', []) if r['present']]
                    out.append('disk %s: %s' % (key, (rows or {}).get('error') or ('still present: ' + ', '.join(left) if left else 'absent')))
                elif key == 'registry_present':
                    missing = [r['pattern'] for r in rows or [] if not r['count']]
                    out.append('disk %s: %s' % (key, 'not run' if rows is None else 'missing: ' + ', '.join(missing[:3]) if missing else 'present'))
                else:
                    left = [p for r in rows or [] for p in r['present']]
                    out.append('disk %s: %s' % (key, 'not run' if rows is None else 'still present: ' + ', '.join(left[:5]) if left else 'absent'))
        if acc.get('stopped'):
            out.append('stopped: ' + acc['stopped'][:180])
        if acc.get('selftest'):
            out.append(acceptance_selftest.describe(acc['selftest']))
    sites = evidence.get('browser_sites')
    if sites:
        page = next((r for r in evidence.get('observed', []) if r.get('case') == 'page'), None)
        if page:
            out.append('page status=%s bytes=%s tls=%s' % (page.get('status'), page.get('bytes'), page.get('tls')))
        out.append('fixture: %d site requests, %d served, %d not in snapshot, %d fetches done, %d fixture fetch errors, '
                   '%d other-host errors, %d layout rejections' % (
                       sites['site_requests'], sites['served'], len(sites['missing_from_snapshot']), sites.get('fetches_done', 0),
                       len(sites['fixture_fetch_errors']), sites['other_host_fetch_errors'], sites['layout_rejections']))
    for site in evidence.get('browser_wan', []):
        out.append('live site %d %s: %s (%s)' % (site['site'], site['environment'], site['outcome'].upper(), site['reason']))
    certificate = evidence.get('browser_certificate')
    if certificate:
        out.append('certificate %s: connections=%d HTTP requests=%d observations_complete=%s' % (
            certificate['mode'], certificate['connections'], certificate['http_requests'], certificate['observations_complete']))
    if row.get('outcome') != 'pass' and (evidence.get('reason') or row.get('reason')):
        out.append('reason: ' + str(evidence.get('reason') or row.get('reason'))[:200])
    return out


def item_rows(row):
    """(item number, label, title) per trial-list item a case row covers."""
    acc = (row.get('evidence') or {}).get('acceptance') or {}
    label = outcome_label(row)
    if acc.get('items'):
        out = []
        for number, info in acc['items'].items():
            status = info['status']
            text = {'pass': 'PASS', 'known_fail': 'PASS*', 'not_run': 'NOT_RUN', 'fail': 'FAIL'}.get(status, 'FAIL')
            if label == 'NOT_RUN':
                text = 'NOT_RUN'
            out.append((int(number), text, ', '.join(info['checks'])))
        return out
    item = acc.get('item') or row.get('item')
    return [(item, label, acc.get('title') or row.get('title') or '')]


def verdict(rows, *, require_dos=False):
    """BLOCKED (a blocking failure), INCOMPLETE (a case not run that is not
    pending), ACCEPTED otherwise."""
    blocking, missing = [], []
    for row in rows:
        acc = (row.get('evidence') or {}).get('acceptance') or {}
        label = outcome_label(row)
        if label == 'FAIL' and row.get('blocking', acc.get('blocking', True)):
            blocking.append(row['case'])
        elif label == 'NOT_RUN' and not str((row.get('evidence') or {}).get('reason') or row.get('reason') or '').startswith('pending'):
            missing.append(row['case'])
    if require_dos: missing += dos_extender_matrix.coverage(rows)
    return ('BLOCKED' if blocking else 'INCOMPLETE' if missing or not rows else 'ACCEPTED'), blocking, missing


def write_summary(suite, rows, out, image=None):
    """One page: per case PASS/FAIL, key figures and the evidence path."""
    lines = []
    first = next((r.get('evidence') for r in rows if r.get('evidence')), {}) or {}
    image = image or first.get('image', {})
    manifest = first.get('build_manifest', {})
    lines.append('CiukiOS acceptance %s  -  %s' % (suite, time.strftime('%Y-%m-%d %H:%M:%S %Z')))
    lines.append('image %s  build %s%s' % (image.get('sha256', 'unknown'), manifest.get('revision', 'unknown'),
                                          ' (dirty)' if manifest.get('dirty') is True else ''))
    state, blocking, missing = verdict(rows, require_dos=suite=='acc-t23')
    counts = {}
    for row in rows:
        counts[outcome_label(row)] = counts.get(outcome_label(row), 0) + 1
    lines.append('verdict %s: %s' % (state, ', '.join('%s %d' % (k, v) for k, v in sorted(counts.items()))))
    if blocking:
        lines.append('blocking failures: ' + ', '.join(blocking))
    if missing:
        lines.append('not run: ' + ', '.join(missing))
    items = sorted((i for row in rows for i in item_rows(row) if i[0]), key=lambda x: x[0])
    if items:
        lines.append('items: ' + '  '.join('%d %s' % (number, text) for number, text, _ in items))
    lines.append('')
    for row in rows:
        evidence = row.get('evidence') or {}
        acc = evidence.get('acceptance') or {}
        numbers = sorted({n for n, _, _ in item_rows(row) if n})
        title = acc.get('title') or row.get('title') or ''
        elapsed = (evidence.get('timing') or {}).get('host_monotonic_elapsed_seconds')
        lines.append('[%s] %-8s %s%s%s' % (','.join(str(n) for n in numbers) or '-', outcome_label(row), row['case'],
                                           ' - ' + title if title else '', ' (%.0f s)' % elapsed if elapsed else ''))
        if acc.get('items') and len(acc['items']) > 1:
            for number, text, checks in item_rows(row):
                lines.append('      item %d %s (%s)' % (number, text, checks))
        for text in describe(row):
            lines.append('      ' + text)
        result_path = row.get('result')
        if result_path:
            directory = Path(result_path).parent
            lines.append('      evidence: %s' % (directory / 'serial.log'))
            kept = sorted(p.name for p in directory.glob('*.ppm')) if directory.is_dir() else []
            if kept:
                lines.append('      screens: ' + ', '.join(kept[:6]) + (' (+%d)' % (len(kept) - 6) if len(kept) > 6 else ''))
            if (directory / 'run.qcow2').is_file():
                lines.append('      overlay kept: %s' % (directory / 'run.qcow2'))
    text = '\n'.join(lines) + '\n'
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(text)
    return text


def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser(description='fx-accept helpers (no QEMU)')
    sub = ap.add_subparsers(dest='command', required=True)
    s = sub.add_parser('summarize', help='write the one-page summary from a suite summary.json')
    s.add_argument('summary', type=Path)
    s.add_argument('--out', type=Path)
    v = sub.add_parser('validate', help='validate a suite file without QEMU and print its plan')
    v.add_argument('suite')
    args = ap.parse_args(argv)
    if args.command == 'summarize':
        data = json.loads(args.summary.read_text())
        print(write_summary(data['suite'], data['cases'], args.out or args.summary.with_name('summary.txt')), end='')
        return 0
    import run as runner
    suite = runner.load_suite(args.suite)
    for case in suite['cases']:
        runner.https_fixture.validate_certificate_case(case)
        kind = runner.case_kind(case)
        steps = expand_steps(case.get('steps', [])) if kind == KIND else []
        print('%-28s %-11s item %-2s %4d s %3d steps  %s' % (case['id'], kind, case.get('item', '-'), case.get('timeout', 0),
                                                         len(steps), case.get('title', '')))
    print('%s: %d cases valid' % (args.suite, len(suite['cases'])))
    if suite.get('browser_wan'):
        print('acc-netsurf-live             operator    item 5   required routed QEMU evidence; final browser_wan.py check also requires T23')
    return 0


if __name__ == '__main__':
    sys.exit(main())
