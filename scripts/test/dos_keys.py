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
See docs/validation/fx-dosreg.md.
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
