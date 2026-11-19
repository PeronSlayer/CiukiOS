"""fx-inst-acceptance: census stages are read from markers, not from a time-limited count.

census.wait_for ends on the stage marker of the floor (a dialog or GDI frame, a file
outside TEMP/WINDOWS, the exit 0 of the first process), on the exit of every process, on a
stall (no new record, file, process or CPU second for the family's seconds) or on a cap of
six times those seconds; with an explicit `seconds` it is the old fixed deadline. The tests
drive it with a fake service and a fake clock, so a loaded host (a slow clock against the
installer's progress) cannot lower the stage a family reaches.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_census_wait
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from . import census


class Process:
    def __init__(self):
        self.running, self.returncode, self.pid = True, None, 0   # pid 0: no /proc entry, no CPU measure

    def poll(self):
        return None if self.running else self.returncode

    def finish(self, code):
        self.running, self.returncode = False, code


class Child:
    def __init__(self):
        self.process = Process()
        self.log = ''
        self.dialog = False


class Service:
    def __init__(self, root):
        self.root = Path(root)
        (self.root / 'C').mkdir()
        self.children = [Child()]
        self.dialogs = set()

    def install(self, relative='Program Files/Game/game.exe'):
        path = self.root / 'C' / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'x')


class FakeIs5boot:
    @staticmethod
    def records(child):
        return child.log

    @staticmethod
    def dialog_shown(service, child):
        return child.dialog


class Clock:
    """A fake monotonic clock that only moves when the code sleeps; `step` seconds per sleep."""

    def __init__(self, step=1.0):
        self.now, self.step = 1000.0, step

    def monotonic(self):
        return self.now

    def sleep(self, seconds):
        self.now += self.step


class WaitTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.TemporaryDirectory()
        self.addCleanup(self.root.cleanup)
        self.service = Service(self.root.name)
        self.clock = Clock()
        for target, new in (('monotonic', self.clock.monotonic), ('sleep', self.clock.sleep)):
            patcher = patch.object(census.time, target, new)
            patcher.start()
            self.addCleanup(patcher.stop)
        for name, value in (('POLL', 0.0), ('SCAN', 1.0)):
            patcher = patch.object(census, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def wait(self, limit=240, until=None, seconds=None, hook=None):
        began = self.clock.monotonic()
        if hook:
            original = self.clock.sleep

            def sleep(seconds_):
                original(seconds_)
                hook(self.clock.now - began)
            patcher = patch.object(census.time, 'sleep', sleep)
            patcher.start()
            self.addCleanup(patcher.stop)
        return census.wait_for(self.service, FakeIs5boot, began, limit, until, seconds), self.clock.now - began

    def test_stage_ranks_follow_the_census_order(self):
        self.assertEqual([census.rank(s) for s in ('started', 'ui', 'copied', 'completed', 'bogus')], [1, 2, 3, 4, 0])

    def test_live_stage_reads_the_markers(self):
        child = self.service.children[0]
        self.assertEqual(census.live_stage(self.service, FakeIs5boot)[0], 'started')
        child.dialog = True
        self.assertEqual(census.live_stage(self.service, FakeIs5boot)[0], 'ui')
        child.log = 'GAME frame n=1 kind=gdi window=3 generation=1 x'
        child.dialog = False
        self.assertEqual(census.live_stage(self.service, FakeIs5boot)[0], 'ui')   # a GDI frame is a window drawn
        self.service.install('WINDOWS/TEMP/x.tmp')
        self.service.install('WINDOWS/WIN.INI')
        self.assertEqual(census.live_stage(self.service, FakeIs5boot)[0], 'ui')   # TEMP and WINDOWS do not count
        self.service.install()
        self.assertEqual(census.live_stage(self.service, FakeIs5boot)[0], 'copied')
        child.process.finish(1)
        self.assertEqual(census.live_stage(self.service, FakeIs5boot)[0], 'copied')   # exit != 0: not completed
        child.process.returncode = 0
        self.assertEqual(census.live_stage(self.service, FakeIs5boot)[0], 'completed')

    def test_the_wait_ends_when_the_floor_marker_is_seen_however_late(self):
        """The marker appears 700 s in (a loaded host, family limit 240 s): reached, not timed out."""
        child = self.service.children[0]

        def hook(seconds):
            child.log += 'record\n'    # the installer works the whole time
            if seconds >= 700:
                child.dialog = True
        why, seconds = self.wait(limit=240, until='ui', hook=hook)
        self.assertEqual(why, 'marker')
        self.assertGreaterEqual(seconds, 700)

    def test_a_higher_stage_than_the_floor_is_not_waited_for(self):
        self.service.install()
        self.assertEqual(self.wait(until='copied')[0], 'marker')
        self.assertEqual(self.wait(until='started')[0], 'marker')

    def test_completed_waits_for_the_exit(self):
        child = self.service.children[0]
        self.service.install()

        def hook(seconds):
            child.log += 'record\n'
            if seconds >= 50:
                child.process.finish(0)
        self.assertEqual(self.wait(until='completed', hook=hook)[0], 'exit')

    def test_a_stalled_installer_stops_after_the_family_limit_without_progress(self):
        why, seconds = self.wait(limit=240)
        self.assertEqual(why, 'stall')
        self.assertGreaterEqual(seconds, 240)
        self.assertLess(seconds, 260)

    def test_the_stall_limit_is_at_least_a_minute(self):
        why, seconds = self.wait(limit=5)
        self.assertEqual((why, seconds >= 60), ('stall', True))

    def test_progress_postpones_the_stall_but_not_the_cap(self):
        child = self.service.children[0]
        why, seconds = self.wait(limit=100, hook=lambda s: setattr(child, 'log', child.log + 'record\n'))
        self.assertEqual(why, 'cap')
        self.assertGreaterEqual(seconds, 100 * census.CAP_FACTOR)

    def test_the_program_the_last_page_launched_does_not_hold_the_run(self):
        """fx-gap61 G7: NSIS's Finish page starts the installed program ("Run NSIS"); the setup itself exits 0
        and the program runs for ever. Once the setup ended with a success code and nothing moves for
        PRODUCT_IDLE seconds the run ends as `product`, not after the family's stall limit."""
        child = self.service.children[0]
        self.service.install()
        self.service.children.append(Child())

        def hook(seconds):
            if seconds >= 30:
                child.process.finish(0)
        why, seconds = self.wait(limit=240, hook=hook)
        self.assertEqual(why, 'product')
        self.assertTrue(30 + census.PRODUCT_IDLE <= seconds < 30 + census.PRODUCT_IDLE + 15, seconds)

    def test_a_product_that_keeps_working_is_not_cut_off(self):
        """A setup that hands the install to a child engine and exits (progress continues) is not a product."""
        child, engine = self.service.children[0], Child()
        self.service.children.append(engine)

        def hook(seconds):
            engine.log += 'record\n'
            if seconds >= 30:
                child.process.finish(0)
            if seconds >= 200:
                engine.process.finish(0)
        self.assertEqual(self.wait(limit=240, hook=hook)[0], 'exit')

    def test_a_failed_setup_is_not_a_product_run(self):
        child = self.service.children[0]
        self.service.children.append(Child())

        def hook(seconds):
            if seconds >= 30:
                child.process.finish(1)
        self.assertEqual(self.wait(limit=240, hook=hook)[0], 'stall')

    def test_new_files_count_as_progress(self):
        count = [0]

        def hook(seconds):
            if int(seconds) % 30 == 0 and count[0] < 8:
                count[0] += 1
                self.service.install('Program Files/Game/f%d.dat' % count[0])
        why, seconds = self.wait(limit=100, hook=hook)
        self.assertEqual(why, 'stall')
        self.assertGreater(seconds, 8 * 30)

    def test_exit_of_every_process_ends_the_wait(self):
        self.service.children[0].process.finish(0)
        self.assertEqual(self.wait()[0], 'exit')

    def test_an_explicit_seconds_value_is_a_fixed_deadline(self):
        why, seconds = self.wait(seconds=30)
        self.assertEqual(why, 'deadline')
        self.assertTrue(30 <= seconds < 40)


class FamilyTableTests(unittest.TestCase):
    def test_every_family_wait_cap_is_bounded(self):
        # A hung installer never holds the suite: the cap of every family is at most half an hour
        # (a family of 600 s, the IKernel demo, is 6 x 600 s clipped to CAP_MAX).
        self.assertEqual(census.CAP_MAX, 1800)
        for name, (*_, limit) in census.FAMILIES.items():
            self.assertLessEqual(min(max(limit, 60) * census.CAP_FACTOR, census.CAP_MAX), 1800, name)


if __name__ == '__main__':
    unittest.main()


class ProductTests(WaitTests):
    """fx-inst-engines round 3 (census.PRODUCTS) beside the generic product rule: a product that animates
    (frames and CPU never stop) never lets the generic idle rule end the run; the table closes it after it ran
    `run_for` seconds once every setup process has ended."""

    def products(self, name, run_for=20):
        class Session:
            terminating = False

            def __init__(self, image):
                self.image = image

        def kill():
            game.process.finish(-9)
        setup, game = self.service.children[0], Child()
        setup.session, game.session = Session('C:\\TEMP\\setup.exe'), Session('C:\\Game\\' + name)
        game.process.kill = kill
        game.process.wait = lambda: None
        self.service.children.append(game)
        setup.process.finish(0)
        return game, {}

    def test_an_animated_product_is_closed_by_the_table_and_not_by_the_idle_rule(self):
        game, state = self.products('game.exe')
        began = self.clock.monotonic()

        def hook(seconds):
            game.log += 'GAME frame n=%d kind=gdi x\n' % int(seconds)   # animated: progress never stops
        patcher = patch.object(census.time, 'sleep', lambda s: (self.clock.sleep(s), hook(self.clock.now - began)))
        patcher.start()
        self.addCleanup(patcher.stop)
        why = census.wait_for(self.service, FakeIs5boot, began, 240, None, None, (0,), ('game.exe', 20), state)
        self.assertEqual(why, 'exit')
        self.assertGreaterEqual(self.clock.now - began, 20)
        self.assertLess(self.clock.now - began, 60)
        self.assertGreater(state['frames'], 0)
        self.assertEqual(state['closed'], 1)

    def test_the_table_waits_while_a_setup_process_still_runs(self):
        game, state = self.products('game.exe')
        other = Child()
        other.session = game.session
        other.session = type('S', (), {'image': 'C:\\TEMP\\engine.exe', 'terminating': False})()
        self.service.children.append(other)
        began = self.clock.monotonic()
        why = census.wait_for(self.service, FakeIs5boot, began, 60, None, 30, (0,), ('game.exe', 20), state)
        self.assertEqual(why, 'deadline')
        self.assertNotIn('closed', state)
