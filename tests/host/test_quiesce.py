"""fx-quiesce: the runner's write-behind drain condition (scripts/test/quiesce.py)
and its contract with the kernel record (src/kernel/fs/mount.c)."""
import json
from pathlib import Path
import re
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance  # noqa: E402
import quiesce  # noqa: E402
from evidence import EvidenceError  # noqa: E402

IDLE = '[storage] writeback drained seq=%d state=idle errors=%d accepted=%d tick_ms=%d'
STOPPED = '[storage] writeback drained seq=%d state=stopped errors=0 accepted=%d tick_ms=%d'


def suites():
    for path in sorted((ROOT / 'tests/suites').glob('*.json')):
        for case in json.loads(path.read_text()).get('cases', []):
            for one in ([case] if 'probe_cases' not in case else [{**case, **t} for t in case['probe_cases']]):
                yield path.stem, one


class KernelContractTests(unittest.TestCase):
    def test_record_format_is_the_runner_grammar(self):
        source = (ROOT / 'src/kernel/fs/mount.c').read_text()
        fmt = re.search(r'"(\[storage\] writeback drained [^"]*)\\n"', source)[1]
        for state in ('idle', 'stopped'):
            line = fmt.replace('%llu', '%d').replace('%u', '%d') % (7, state, 1, 4096, 123456)
            match = quiesce.DRAINED.match(line)
            self.assertTrue(match, line)
            self.assertEqual((match['state'], match['errors'], match['tick_ms']), (state, '1', '123456'))
        # tick_ms is a guest clock sample for the bound (guest_time.GUEST_MS).
        self.assertIn('tick_ms=', fmt)

    def test_publication_runs_under_the_cache_lock(self):
        # Exactness: debt is evaluated and the record published inside one
        # cache-lock hold; every cache acceptance takes that lock.
        cache = (ROOT / 'src/kernel/fs/cache.c').read_text()
        body = cache[cache.index('uint64_t cache_quiesce_check('):]
        body = body[:body.index('\n}\n')]
        take, publish, drop = body.index('fs_lock_retake(&c->lock'), body.index('publish(arg,&q)'), body.index('fs_lock_drop(&c->lock)')
        self.assertLess(take, publish); self.assertLess(publish, drop)
        mount = (ROOT / 'src/kernel/fs/mount.c').read_text()
        self.assertEqual(mount.count('drained_publish'), 2)            # its definition and the one cache_quiesce_check caller
        self.assertIn('cache_quiesce_check(&s->cache,drained_publish,&r)', mount)
        publish = mount[mount.index('static uint64_t drained_publish('):]
        publish = publish[:publish.index('\n}\n')]
        # Serial wire only, never a sleeping or persisted log path under the lock.
        for forbidden in ('klog', 'bootlog', 'blackbox', 'console_write', 'serial_evidence_begin', 'sleep', 'wait'):
            self.assertNotIn(forbidden, publish, forbidden)
        self.assertIn('serial_write_ticket(line', publish)


class ConsumerTests(unittest.TestCase):
    def test_census_of_disk_verdicts(self):
        drained, unchanged, none = set(), set(), set()
        for suite, case in suites():
            names = quiesce.consumers(case)
            ends_off = False
            if case.get('kind') == 'acceptance':
                steps = acceptance.expand_steps(case.get('steps', []))
                ends_off = bool(steps) and steps[-1].get('wait_event') == 'SHUTDOWN'
            (none if not names else unchanged if ends_off else drained).add((suite, case['id']))
        # acc-t23 B6 2bcc4822: both failing cases, and the class they belong to.
        for case_id in ('beta-download-cancel', 'beta-download-cancel-save', 'beta-download-small',
                        'beta-download-truncated', 'acc-quake3', 'acc-selftest', 'acc-dos-doom', 'acc-install-doom'):
            self.assertIn(('acc-t23', case_id), drained)
        for case_id in ('fat-write', 'bootlog'):
            self.assertIn(('f1-fat32', case_id), drained)
        self.assertIn(('f2-process', 'fd-table-qemu-t23'), drained)
        self.assertIn(('f2-desktop', 'ciuknote-qemu-t23'), drained)
        # Ends with Shut Down: unchanged.
        self.assertIn(('acc-t23', 'acc-uninstall-win32'), unchanged)
        self.assertIn(('acc-installers', 'acc-installer-wise32'), unchanged)
        self.assertIn(('acc-disk-resize', 'acc-disk-resize'), unchanged)
        # Deliberate power cut, fixture/backing/ELF digests: never quiesced.
        for key in (('f1-fat32', 'mount-crash-reboot'), ('f1-fat32', 'fat12-read'), ('f1-storage', 'ata'),
                    ('f2-process', 'elf-load-qemu-t23'), ('acc-t23', 'acc-netsurf-site-2')):
            self.assertIn(key, none)

    def test_deliberate_cuts_are_never_quiesced(self):
        checks = {'offset': 0, 'size': 512}
        self.assertEqual(quiesce.consumers({'checks': checks}), ('checks',))
        for cut in ({'crash_cut': {'index': 1}}, {'crash_observation': {'sectors': [1]}},
                    {'preboot_marker': {'sector': 1}}, {'checks': {**checks, 'interrupted_files': ['A']}}):
            self.assertEqual(quiesce.consumers({'checks': checks, **cut}), (), cut)

    def test_guest_shutdown_only_while_no_reset_followed(self):
        off = {'event': 'SHUTDOWN', 'data': {'guest': True, 'reason': 'guest-shutdown'}}
        reset = {'event': 'RESET', 'data': {'guest': True, 'reason': 'guest-reset'}}
        host = {'event': 'SHUTDOWN', 'data': {'guest': False, 'reason': 'host-qmp-quit'}}
        self.assertTrue(quiesce.guest_powered_off([reset, off]))
        self.assertFalse(quiesce.guest_powered_off([off, reset]))
        self.assertFalse(quiesce.guest_powered_off([host]))
        self.assertFalse(quiesce.guest_powered_off([]))


class DrainTests(unittest.TestCase):
    CASE = {'disk': {'menu_links': False, 'absent': ['^x']}}

    def drain(self, lines, origin=1000.0):
        d = quiesce.Drain(self.CASE, host_origin=origin)
        for t, text in lines:
            d.observe(text, t)
        return d

    def test_record_must_follow_the_last_line(self):
        d = self.drain([(1, 'L:CPU signature=1'), (2, IDLE % (1, 0, 10, 2000)), (3, '[console] [netsurf] download event=cancel phase=progress')])
        self.assertFalse(d.ready(1003.0))
        self.assertEqual(d.reference, 2)
        d.observe('[console] [netsurf] input target=chrome', 3.1)
        self.assertFalse(d.ready(1003.1))
        d.observe(IDLE % (2, 0, 12, 3200), 3.4)
        self.assertTrue(d.ready(1003.4))
        self.assertEqual((d.result['status'], d.result['reference_line'], d.result['record_line']), ('drained', 3, 5))
        self.assertEqual(d.result['record']['accepted'], 12)

    def test_a_record_already_after_the_last_line_counts(self):
        d = self.drain([(1, '[console] done'), (1.2, IDLE % (4, 0, 9, 1500))])
        self.assertTrue(d.ready(1001.3))
        self.assertEqual(d.result['waited_seconds'], 0)

    def test_stopped_covers_the_boot_and_a_new_boot_forgets_it(self):
        d = self.drain([(1, 'L:CPU signature=1'), (2, STOPPED % (3, 50, 9000)), (3, 'CIUKI_TEST v=1 event=END status=PASS')])
        self.assertTrue(d.ready(1003.0))
        self.assertEqual(d.result['record']['state'], 'stopped')
        d = self.drain([(1, 'L:CPU signature=1'), (2, STOPPED % (3, 50, 9000)), (3, 'L:CPU signature=1'), (4, '[console] x')])
        self.assertFalse(d.ready(1004.0))

    def test_errors_are_reported_not_waited_for(self):
        d = self.drain([(1, '[console] x'), (1.5, IDLE % (2, 1, 30, 1500))])
        self.assertTrue(d.ready(1002.0))
        self.assertEqual(d.result['record']['errors'], 1)

    def test_bound_is_guest_time_and_fails_closed(self):
        # The guest runs at half the host's speed (tick_ms samples): 30 guest
        # seconds are 60 host seconds.
        lines = [(t, '[kernel] stretch tick_ms=%d' % (t * 500)) for t in range(1, 11)]
        d = self.drain(lines)
        self.assertFalse(d.ready(1010.0))
        self.assertFalse(d.ready(1065.0))
        self.assertEqual(round(d.guest_time.rate, 2), .5)
        with self.assertRaisesRegex(EvidenceError, r'^write-behind not drained: no \[storage\] writeback drained record '
                                                     r'after serial line 10 within 30 guest seconds \(disk read the disk after the quit\)$'):
            d.ready(1070.5)
        self.assertEqual(d.result['status'], 'timeout')
        self.assertTrue(d.ready(1080.0))           # decided once

    def test_not_needed_and_guest_shutdown(self):
        d = quiesce.Drain({'id': 'boot'})
        self.assertFalse(d.needed)
        self.assertTrue(d.ready(5.0)); self.assertEqual(d.summary(), {'status': 'not_needed'})
        d = self.drain([(1, '[console] x')])
        off = {'event': 'SHUTDOWN', 'data': {'guest': True, 'reason': 'guest-shutdown'}}
        self.assertTrue(d.ready(1002.0, [off]))
        self.assertEqual(d.summary(), {'status': 'guest_shutdown', 'consumers': ['disk']})
        self.assertFalse(d.active)

    def test_active_only_while_waiting(self):
        d = self.drain([(1, '[console] x')])
        self.assertFalse(d.active)
        with patch.object(quiesce, 'QUIESCE_SECONDS', 5.0):
            self.assertFalse(d.ready(1001.0))
            self.assertTrue(d.active)
            d.observe(IDLE % (1, 0, 1, 1000), 1.5)
            self.assertTrue(d.ready(1001.5))
        self.assertFalse(d.active)

    def test_refusal_proves_no_publication_without_a_writer_or_shutdown(self):
        d = quiesce.Drain({'kind': 'setup-install', 'variant': 'sata-cd',
                          'drain_policy': quiesce.NO_DESTINATION})
        self.assertTrue(d.needed)  # collect serial even though no drain is owed
        d.observe('[setup] media missing', 1)
        self.assertTrue(d.ready(2))
        self.assertEqual(d.summary()['status'], 'no_destination_publication')
        self.assertEqual(d.records, 0)
        self.assertFalse(d.active)

    def test_refusal_rejects_any_publication_attempt_even_across_a_reset(self):
        for line in ('[disk] publish disk=4 pid=9 drive=E reasons=0x0 clusters=123',
                     '[disk] publish disk=0 pid=9 result=-5 reason=writer'):
            d = quiesce.Drain({'kind': 'setup-install', 'variant': 'sata-cd',
                              'drain_policy': quiesce.NO_DESTINATION})
            d.observe(line, 1)
            d.observe('L:CPU signature=1', 2)
            d.observe(STOPPED % (1, 0, 1000), 3)
            with self.subTest(line=line), self.assertRaisesRegex(EvidenceError, 'published a destination'):
                d.ready(4, [{'event': 'SHUTDOWN', 'data': {'reason': 'guest-shutdown'}}])
            self.assertEqual(d.summary()['publication']['line'], 1)

    def test_refusal_does_not_cache_success_over_later_publication(self):
        d = quiesce.Drain({'kind': 'setup-install', 'variant': 'sata-cd',
                          'drain_policy': quiesce.NO_DESTINATION})
        self.assertTrue(d.ready(1))
        d.observe('[disk] publish disk=4 pid=9 drive=E reasons=0x0 clusters=123', 2)
        with self.assertRaises(EvidenceError):
            d.ready(3)

    def test_drain_rejects_policy_outside_sata_optical_refusal(self):
        for declared in ({'probe': 'fat-write', 'checks': {'size': 4096},
                          'digests': [{'kind': 'file', 'source': 'overlay'}]},
                         {'kind': 'setup-install'},
                         {'kind': 'setup-install', 'variant': 'ahci'},
                         {'variant': 'sata-cd'},
                         {'kind': 'normal-boot', 'variant': 'sata-cd'}):
            c = {**declared, 'drain_policy': quiesce.NO_DESTINATION}
            with self.subTest(case=c), self.assertRaisesRegex(quiesce.Refusal, 'drain_policy'):
                quiesce.Drain(c)


if __name__ == '__main__':
    unittest.main()
