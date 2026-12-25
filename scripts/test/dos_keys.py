"""Delivery evidence for DOS game key stimuli (fx-dosreg).

The DOS VM records one exposure line per released key
(src/kernel/vm/dosvm_kbd.c dosvm_kbd_report): how long the make stayed
visible to the guest before its break (`us`, VM execution time), how much
foreground execution that span held (`fg`, TSC cycles) and how the make was
taken (`why`). The acceptance runner holds keys in host time while a TCG
guest runs slower than the host, so a press can end before the guest reads
its make: the kernel then delivers make and break back to back, as an 8042
does, and a game that samples a key table never sees the key.

This module only reads those records. It judges nothing: a weak delivery is
evidence for the reader of a failed step, not a failure of its own.
See docs/validation/fx-dosreg.md. fx-upd12xfails round 2: the calibration
step engine (dos_calibrate.py) presses a single-key step's key again when its
record is one of NEVER_SEEN and the screen did not move.
"""
import re

RECORD = re.compile(r'^\[dosvm\] key vm=(\d+) gen=(\d+) seq=(\d+) code=([0-9a-f]{3}) mbits=\d+ rbits=\d+ '
                    r'why=(bios|uncalibrated|queued|no-foreground|live) us=(\d+) fg=(\d+) excluded=\d+ hold=\d+ lost=(\d+)$')
# A make the guest's own handler held for less than this is a weak delivery.
# The standard game hold (dos_games.GAME_HOLD, 0.2 s of host time) gives 40-95 ms
# on qemu-t23; the three records of image 5cfff0de that preceded a lost key were
# 0.1, 4.4 and 16.6 ms (docs/validation/fx-dosreg.md).
WEAK_US = 20000
MAX_WEAK = 32


# fx-upd12xfails round 2: the make reasons that prove a guest handler took the
# make only after the host had released the key (`queued`: make and break
# were both in the 8042 queue, src/kernel/vm/dosvm_kbd.c kbd_pop d->catchup)
# or before any foreground execution of the game (`no-foreground`). A game that
# samples a key-state table (Wolf3D's Keyboard[], id Software WL_MENU.C
# Confirm/HandleMenu) never sees such a key.
NEVER_SEEN = ('queued', 'no-foreground')

# QEMU input qcodes (qapi/ui.json QKeyCode, scripts/test/acceptance.py QCODES)
# to the IBM PC set-1 make code the DOS VM records (`code=%03x`, bit 8 = the
# E0 prefix; src/kernel/vm/dosvm_kbd.c). Values: Microsoft "Keyboard Scan
# Code Specification" rev. 1.3a, appendix C (scan code set 1), as QEMU's
# keycodemapdb maps the qcodes (data/keymaps.csv, columns "QEMU QKeyCode" and
# "AT set1 keycode", 0xe0XX = E0 prefix). Pause (an E1 sequence), Print Screen
# (keymaps.csv gives the Alt+SysRq code 0x54, the keyboard sends E0 2A E0 37)
# and the qcode `menu` (keymaps.csv: E0 1E, Linux KEY_MENU, not the Windows
# Application key E0 5D) have no unambiguous single code and are never re-pressed.
SET1 = {
    'esc': 0x01, '1': 0x02, '2': 0x03, '3': 0x04, '4': 0x05, '5': 0x06, '6': 0x07, '7': 0x08, '8': 0x09,
    '9': 0x0a, '0': 0x0b, 'minus': 0x0c, 'equal': 0x0d, 'backspace': 0x0e, 'tab': 0x0f,
    'q': 0x10, 'w': 0x11, 'e': 0x12, 'r': 0x13, 't': 0x14, 'y': 0x15, 'u': 0x16, 'i': 0x17, 'o': 0x18,
    'p': 0x19, 'bracket_left': 0x1a, 'bracket_right': 0x1b, 'ret': 0x1c, 'ctrl': 0x1d,
    'a': 0x1e, 's': 0x1f, 'd': 0x20, 'f': 0x21, 'g': 0x22, 'h': 0x23, 'j': 0x24, 'k': 0x25, 'l': 0x26,
    'semicolon': 0x27, 'apostrophe': 0x28, 'grave_accent': 0x29, 'shift': 0x2a, 'backslash': 0x2b,
    'z': 0x2c, 'x': 0x2d, 'c': 0x2e, 'v': 0x2f, 'b': 0x30, 'n': 0x31, 'm': 0x32, 'comma': 0x33,
    'dot': 0x34, 'slash': 0x35, 'shift_r': 0x36, 'alt': 0x38, 'spc': 0x39, 'caps_lock': 0x3a,
    'f1': 0x3b, 'f2': 0x3c, 'f3': 0x3d, 'f4': 0x3e, 'f5': 0x3f, 'f6': 0x40, 'f7': 0x41, 'f8': 0x42,
    'f9': 0x43, 'f10': 0x44, 'f11': 0x57, 'f12': 0x58,
    'ctrl_r': 0x11d, 'alt_r': 0x138, 'home': 0x147, 'up': 0x148, 'pgup': 0x149,
    'left': 0x14b, 'right': 0x14d, 'end': 0x14f, 'down': 0x150, 'pgdn': 0x151, 'insert': 0x152,
    'delete': 0x153, 'meta_l': 0x15b, 'meta_r': 0x15c,
}


def exposure(text):
    """One exposure record as a dict, or None for any other line."""
    m = RECORD.fullmatch(text)
    if not m:
        return None
    return {'vm': int(m[1]), 'gen': int(m[2]), 'seq': int(m[3]), 'code': int(m[4], 16),
            'why': m[5], 'us': int(m[6]), 'lost': int(m[8])}


def weak(why, us):
    """A make the BIOS translated is buffered whatever its exposure (INT 16h
    reads it later); only a make read by a guest handler can be sampled away."""
    return why in ('queued', 'no-foreground') or (why == 'live' and us < WEAK_US)


def assess(lines, vm, generation, steps=()):
    """Exposure records of one VM generation.

    lines: parser rows ({'i', 't', 'text'}) or plain strings. steps: the
    runner's step states; a record is attributed to the last step that began
    (first_line) at or before its serial line. The kernel prints a record up
    to one serial interval (2 s) after the release, so a key released at the
    very end of a step can be listed under the next one.
    """
    starts = sorted((s['first_line'], s['name']) for s in steps
                    if type(s.get('first_line')) is int and s.get('status') != 'not_run' and 'stimuli' in s)
    records = guest = lost = 0
    weak_rows = []
    shortest = None
    for index, line in enumerate(lines):
        row = line if isinstance(line, dict) else {'i': index, 't': None, 'text': line}
        m = RECORD.fullmatch(row['text'])
        if not m or (int(m[1]), int(m[2])) != (vm, generation):
            continue
        why, us = m[5], int(m[6])
        records += 1
        lost = max(lost, int(m[8]))
        if why != 'bios':
            guest += 1
            if shortest is None or us < shortest:
                shortest = us
        if weak(why, us) and len(weak_rows) < MAX_WEAK:
            step = None
            for first, name in starts:
                if first <= row['i']:
                    step = name
            weak_rows.append({'line': row['i'] + 1, 't': row.get('t'), 'step': step, 'seq': int(m[3]),
                              'code': m[4], 'why': why, 'us': us, 'foreground_cycles': int(m[7])})
    return {'records': records, 'guest_handler': guest, 'shortest_us': shortest,
            'weak': weak_rows, 'exposure_records_lost': lost}
