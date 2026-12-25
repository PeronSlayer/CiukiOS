"""fx-quiesce: a case whose verdict reads the disk after the runner's hard quit
first waits for the guest's write-behind to drain.

QMP `quit` ("Request graceful QEMU process termination", QEMU QMP reference)
ends the QEMU process: QEMU drains and closes its block backends
(system/runstate.c qemu_cleanup: vm_shutdown, bdrv_drain_all_begin,
bdrv_close_all), so every write the guest issued is in the overlay, but the
guest's RAM is gone. For the guest it is a power cut. With FAT metadata
written behind as Windows 98 VCACHE (fx-vcache), work the guest accepted in
the last lazy-write interval was still in its cache (acc-t23 B6 2bcc4822:
NetSurf's unlinked staging file on the overlay), as on Windows 98 when the
power fails before the lazy writer runs (Resource Kit chapter 10: VFAT
"lazy-write ... VFAT can write the information to disk later"; the file
system detects an improper shutdown and runs ScanDisk). A user waits (or
shuts down) before switching off; so does the runner.

The kernel's storage writer publishes, on the serial wire,

    [storage] writeback drained seq=N state=idle|stopped errors=E accepted=A tick_ms=T

under the shared cache's lock when no device holds write-behind debt (dirty
data or metadata, phase images, a checkpoint captured or owed): whenever its
debt reached zero, or after any other serial line, at most once a second, and
once with state=stopped when Shut Down stopped storage for the rest of the
boot (src/kernel/fs/mount.c drained_publish, cache.c cache_quiesce_check).
Any program that finished a file operation before writing a serial line is
covered by an idle record published after that line. The runner's condition
is therefore exact: an idle record after the last line the case had seen when
its observation ended, or a stopped record in the current boot. The guest
publishes one within its lazy-write age (500/1000/2000 ms by machine role)
plus a writer turn (250 ms) and the record's one-second spacing; the bound,
QUIESCE_SECONDS of guest time, fails the case when the guest never drains
(fail closed). errors counts devices that lost writes (reported, not waited
for: nothing can drain them). Cases whose guest powered itself off (QMP
SHUTDOWN, reason guest-shutdown) already drained through Shut Down and are
unchanged; deliberate power cuts (crash cuts, crash observation, a preboot
crash marker, interrupted-file checks) are never quiesced.

A declared media refusal has no published destination and no writer. Its
no-destination-publication policy retains serial collection and rejects every
[disk] publish attempt, then permits the offline unchanged-disk check without
a writeback record. Only the setup-install/sata-cd refusal can declare this
policy; suite loading and Drain construction both enforce that restriction.
"""
import re

from evidence import EvidenceError
from guest_time import GuestTime
from resources import Refusal

DRAINED = re.compile(r'^\[storage\] writeback drained seq=(?P<seq>\d+) state=(?P<state>idle|stopped) '
                     r'errors=(?P<errors>\d+) accepted=(?P<accepted>\d+) tick_ms=(?P<tick_ms>\d+)$')
BOOT = re.compile(r'^L:CPU signature=')
QUIESCE_SECONDS = 30.0
NO_DESTINATION = 'no-destination-publication'
DESTINATION_PUBLICATION = re.compile(r'^\[disk\] publish\b')


def validate_drain_policy(case):
    """Reject policy declarations outside the SATA optical refusal, globally."""
    if 'drain_policy' not in case:
        return False
    if (case.get('kind') != 'setup-install' or case.get('variant') != 'sata-cd' or
            case['drain_policy'] != NO_DESTINATION):
        raise Refusal('drain_policy is reserved for setup-install variant sata-cd '
                      'with no-destination-publication')
    return True


def consumers(case):
    """What reads the guest's disk after the runner stops QEMU, or () when the
    case cuts the power on purpose."""
    if case.get('crash_cut') or case.get('crash_observation') or case.get('preboot_marker') or \
            (case.get('checks') or {}).get('interrupted_files'):
        return ()
    found = []
    if case.get('kind') == 'iso-selftest':
        found.append('installed_diagnostics')
    if case.get('kind') == 'setup-install':
        if case.get('_install_phase') == 'interrupt':
            return ()
        found.append('installed_disk')           # real CD transaction and profile persistence
    if case.get('disk'):
        found.append('disk')                     # acceptance C: delta (win32_inventory.overlay_delta)
    if 'disk_resize' in case:
        found.append('disk_resize')
    if 'selftest' in case:
        found.append('selftest')                 # SELFTEST.LOG from the overlay
    if case.get('dos_game') or '_dos_gameplay' in case:
        found.append('dos_game_tree')            # dos_games.verify_copied
    if '_dos_calibrate' in case or 'dos_install' in case:
        found.append('installed_tree')           # dos_calibrate.extract_installed
    if case.get('kind') == 'win32-installer':
        found.append('installed_inventory')      # win32 installers tier: host inventory of C:
    if case.get('checks'):
        found.append('checks')                   # fsck.fat and mtools on the overlay
    if any(d.get('kind') != 'elf' and d.get('source', 'overlay') == 'overlay' for d in case.get('digests', [])):
        found.append('digests')
    if any(f.get('generator') == 'dos-title' and f.get('calibrate') for f in case.get('fixtures', [])):
        found.append('title_captures')           # captures the guest wrote to its fixture disk
    return tuple(found)


def guest_powered_off(events):
    """The guest's own Shut Down stopped QEMU (-no-shutdown): no reset since."""
    off = False
    for event in events or ():
        name = event.get('event')
        if name == 'SHUTDOWN':
            off = event.get('data', {}).get('reason') == 'guest-shutdown'
        elif name == 'RESET':
            off = False
    return off


class Drain:
    """Serial lines in arrival order; begin() when the case's observation is
    complete, then ready() each runner turn until it returns True."""
    def __init__(self, case, host_origin=0.0):
        self.no_destination = validate_drain_policy(case)
        self.consumers = consumers(case)
        # A media refusal has no writer: prove that no destination was ever
        # published instead. Keep collecting serial for its offline disk check.
        self.publication = None
        self.count = 0                 # serial lines seen
        self.boot = 0
        self.last_other = -1           # index of the latest line that is not a drained record
        self.idle = []                 # (index, fields) of idle records, current boot
        self.stopped = None            # (index, fields) of the stopped record, current boot
        self.records = 0
        self.guest_time = GuestTime()
        self.guest_time.host_origin = host_origin   # observe() times are relative to it
        self.started = None            # host time begin() was called
        self.deadline = None
        self.reference = None
        self.result = None

    @property
    def needed(self):
        return bool(self.consumers)

    @property
    def active(self):
        return self.started is not None and self.result is None

    def observe(self, text, now=None):
        if BOOT.match(text):
            self.boot += 1
            self.idle = []
            self.stopped = None
        index = self.count
        self.count += 1
        if self.no_destination and self.publication is None and DESTINATION_PUBLICATION.match(text):
            self.publication = {'line': index + 1, 'text': text}
        self.guest_time.observe({'t': now, 'boot': self.boot, 'text': text})
        match = DRAINED.match(text)
        if not match:
            self.last_other = index
            return
        fields = {k: (v if k == 'state' else int(v)) for k, v in match.groupdict().items()}
        self.records += 1
        if fields['state'] == 'stopped':
            self.stopped = (index, fields)
        else:
            self.idle.append((index, fields))
            del self.idle[:-8]

    def begin(self, now):
        if self.started is None:
            self.started = now
            self.reference = self.last_other
            self.deadline = now + QUIESCE_SECONDS

    def satisfied(self):
        if self.stopped is not None:
            return self.stopped
        return next(((i, f) for i, f in reversed(self.idle) if i > self.reference), None)

    def expired(self, now):
        return self.guest_time.expired(self.deadline, QUIESCE_SECONDS, now)

    def ready(self, now, events=()):
        """True when the runner may stop QEMU; EvidenceError past the bound."""
        if self.no_destination:
            if self.publication is not None:
                self.result = {'status': 'destination_publication', 'policy': NO_DESTINATION,
                               'publication': self.publication, 'consumers': list(self.consumers)}
                raise EvidenceError('media refusal published a destination: serial line %d: %s'
                                    % (self.publication['line'], self.publication['text']))
            self.result = {'status': 'no_destination_publication', 'policy': NO_DESTINATION,
                           'consumers': list(self.consumers), 'serial_lines': self.count}
            return True
        if self.result is not None:
            return True
        if not self.needed:
            self.result = {'status': 'not_needed'}
            return True
        if guest_powered_off(events):
            self.result = {'status': 'guest_shutdown', 'consumers': list(self.consumers)}
            return True
        self.begin(now)
        found = self.satisfied()
        if found:
            index, fields = found
            self.result = {'status': 'drained', 'consumers': list(self.consumers),
                           'reference_line': self.reference + 1, 'record_line': index + 1,
                           'record': fields, 'waited_seconds': round(now - self.started, 3)}
            return True
        if self.expired(now):
            self.result = {'status': 'timeout', 'consumers': list(self.consumers),
                           'reference_line': self.reference + 1, 'records': self.records,
                           'last_record': self.idle[-1][1] if self.idle else None,
                           'waited_seconds': round(now - self.started, 3), 'guest_seconds': QUIESCE_SECONDS,
                           'guest_time': self.guest_time.summary()}
            raise EvidenceError('write-behind not drained: no [storage] writeback drained record after serial line %d '
                                'within %.0f guest seconds (%s read the disk after the quit)'
                                % (self.reference + 1, QUIESCE_SECONDS, ', '.join(self.consumers)))
        return False

    def summary(self):
        if self.result is not None:
            return self.result
        return {'status': 'not_reached' if self.needed else 'not_needed', 'consumers': list(self.consumers)}
