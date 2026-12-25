"""fx-ntfslog: the NTFS $LogFile replay (src/kernel/fs/ntfs_fslog.c, a port
of Linux v6.12 fs/ntfs3/fslog.c log_replay) on unclean volumes.

Fixtures: mkntfs volumes changed by the CiukiOS write engine
(tests/host/fs/ntfs_rw_harness.c) give the states S0..Sn; the fixture
writer tests/host/ntfs_logwriter.py turns them into NTFS transactions with
their LFS log after a checkpoint at S0 and builds crash images (a durable
prefix of the log, every metadata unit at a version whose records are
durable, torn log tails, user data of committed transactions). The host
harness tests/host/fs/ntfs_fslog_harness.c runs the replay in the kernel's
i686 data model (-m32) under ASan/UBSan with the power-cut model of the
NTFS write tests. Every replayed volume must hold the last committed state
(file records and index blocks by meaning, every other in-use cluster byte
for byte, $LogFile emptied, $MFTMirr current), pass the chkdsk-style checker
tests/host/ntfs_chkdsk.py, and mount clean read-only and read-write with
the CiukiOS library; samples are read back with ntfs-3g (ntfscat, ntfsfix).
Also: read-only replays write nothing; a power cut at every write and
flush of the replay, transient write failures and allocation failures
leave a volume the next replay completes; corrupted logs fail without
writing (or replay without crashing); hibernated volumes are not written;
a concurrent replay is refused; the kernel mount path (ntfs_fs.c) replays
then mounts writable. After a power cut during a replay the volume is
either final (and then mounts read-write) or never mounted read-write: read-only
with the recovery reason, or refused (fx-ntfslogmerge).

SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import importlib.util
import os
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host/ntfslog"
ENV = {**os.environ, "LC_ALL": "C.UTF-8", "TZ": "UTC",
       "ASAN_OPTIONS": "detect_leaks=1:halt_on_error=1", "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
    return mod


LW = load("ntfs_logwriter", "tests/host/ntfs_logwriter.py")
CHK = load("ntfs_chkdsk", "tests/host/ntfs_chkdsk.py")
FIX = load("ntfs_fixtures", "scripts/test/ntfs_fixtures.py")
TOOLS = ("mkntfs", "ntfscat", "ntfsfix", "clang")
SANITIZE = ["-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined",
            "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", "-I", str(ROOT / "src/kernel/include")]
TIMEOUT = 120          # seconds per harness run
# enum ntfs_ro_reason (src/kernel/include/ciuki/ntfs_ro.h).
NTFS_RO_OK, NTFS_RO_INVALID, NTFS_RO_UNSUPPORTED, NTFS_RO_DIRTY, NTFS_RO_RECOVERY_REQUIRED, NTFS_RO_HIBERNATED = range(6)
KEEP = 4000            # characters of a run's output kept for a failure message

# The scenarios: one write-engine run (mount, commands, unmount) per
# transaction. A: 4 KiB clusters, directory growth into index blocks,
# deletes freeing clusters, renames, attribute and data changes. B: 512-byte
# clusters (a file record spans two clusters, an index block eight). C: one
# entry at a time added to or deleted from a small directory's index root
# (with logical=True: AddIndexEntryRoot/DeleteIndexEntryRoot and
# DeallocateFileRecordSegment undo, which are not idempotent).
SCENARIOS = {
    "a": dict(mib=32, cluster=4096, steps=[
        ["mkdir", "/d", "create", "/d/f", "write", "/d/f", "0", "10000", "7", "create", "/small",
         "write", "/small", "0", "100", "3"],
        [x for i in range(40) for x in ("create", "/d/n%02d" % i)],
        ["rm", "/d/f", "mv", "/d/n05", "/m05", "attrib", "/small", "21", "write", "/d/n01", "0", "3000", "4"],
        ["rm", "/d/n10", "truncate", "/d/n01", "100", "times", "/small", "1d9b1a0c0000000", "1d9b1a0c0000000",
         "1d9b1a0c0000000", "mkdir", "/e"],
    ]),
    "b": dict(mib=16, cluster=512, steps=[
        ["mkdir", "/d"] + [x for i in range(30) for x in ("create", "/d/file %02d.txt" % i)],
        ["rm", "/d/file 03.txt", "write", "/d/file 07.txt", "0", "2000", "5", "mv", "/d/file 09.txt", "/top.txt"],
        ["attrib", "/top.txt", "1", "rm", "/d/file 11.txt"],
    ]),
    "c": dict(mib=32, cluster=4096, steps=[
        ["mkdir", "/s", "create", "/s/a", "write", "/s/a", "0", "300", "1"],
        ["create", "/s/b"], ["rm", "/s/a"], ["create", "/s/zz", "write", "/s/zz", "0", "5000", "2"], ["rm", "/s/b"],
    ]),
}


def sha(data): return hashlib.sha256(data).hexdigest()


class Replay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        absent = [t for t in TOOLS if not shutil.which(t)]
        if absent: raise unittest.SkipTest("tools missing: " + ", ".join(absent))
        OUT.mkdir(parents=True, exist_ok=True)
        probe = OUT / "m32probe"
        p = subprocess.run(["clang", "-m32", "-fsanitize=address,undefined", "-x", "c", "-", "-o", str(probe)],
                           input="int main(void) { return 0; }\n", text=True, capture_output=True)
        if p.returncode or subprocess.run([str(probe)], capture_output=True).returncode:
            raise unittest.SkipTest("no i686 (-m32) sanitizer runtime: " + p.stderr[-300:])
        probe.unlink()
        cls.flh = OUT / "ntfs_fslog_harness"
        # -m32: the kernel's i686 data model (4-byte aligned 64-bit fields,
        # 32-bit pointers and size_t).
        subprocess.run(["clang", "-m32", "-std=c17", *SANITIZE, str(ROOT / "tests/host/fs/ntfs_fslog_harness.c"),
                        str(ROOT / "src/kernel/fs/ntfs_fslog.c"), "-o", str(cls.flh)], check=True)
        cls.rwh = OUT / "ntfs_rw_harness"
        subprocess.run(["clang", "-std=c17", *SANITIZE, str(ROOT / "tests/host/fs/ntfs_rw_harness.c"),
                        str(ROOT / "src/kernel/fs/ntfs_ro.c"), str(ROOT / "src/kernel/lib/sha256.c"),
                        "-o", str(cls.rwh)], check=True)
        cls.states = {name: cls.build_states(name, **spec) for name, spec in SCENARIOS.items()}
        cls.cache = {}

    @classmethod
    def build_states(cls, name, mib, cluster, steps):
        d = OUT / name; d.mkdir(exist_ok=True)
        path = d / "s0.img"
        with path.open("wb") as f: f.truncate(mib << 20)
        subprocess.run(["mkntfs", "-F", "-q", "-T", "-s", "512", "-c", str(cluster), "-p", "0", "-H", "16",
                        "-S", "63", str(path)], check=True, capture_output=True, env=ENV)
        out = [path.read_bytes()]
        for k, cmds in enumerate(steps, 1):
            nxt = d / ("s%d.img" % k); nxt.write_bytes(out[-1])
            p = subprocess.run([str(cls.rwh), str(nxt), *cmds], capture_output=True, text=True, env=ENV,
                               timeout=TIMEOUT)
            errors = [l for l in p.stdout.splitlines() if l.startswith("ERR")]
            assert p.returncode == 0 and not errors, (name, k, errors, p.stdout[-KEEP:], p.stderr[-KEEP:])
            out.append(nxt.read_bytes())
        return out

    def scenario(self, name, **kw):
        key = (name, tuple(sorted(kw.items())))
        if key not in self.cache:
            states = self.states[name]
            log = LW.Volume(states[0]).attrs()[(2, 0x80, "")]["size"]
            self.cache[key] = LW.Scenario(states, log, **{k: (set(v) if k == "forget" else v) for k, v in kw.items()})
        return self.cache[key]

    # ---- running the harness ---------------------------------------------
    def harness(self, image, *opts, expect_rc=0):
        p = subprocess.run([str(self.flh), str(image), *map(str, opts)], capture_output=True, text=True, env=ENV,
                           timeout=TIMEOUT)
        text = p.stdout[-KEEP:] + "\n" + p.stderr[-KEEP:]
        self.assertEqual(p.returncode, expect_rc, text)
        self.assertNotIn("runtime error", p.stderr[-KEEP:], text)
        runs = []
        for line in p.stdout.splitlines():
            if line.startswith("OUTCOME "):
                f = line.split(); r = {"outcome": f[1], "text": text}
                r.update({k: int(v) for k, v in (x.split("=") for x in f[2:])})
                runs.append(r)
            elif line.startswith("MESSAGE ") and runs: runs[-1]["message"] = line[8:]
        info = {"runs": runs, "text": text, "cut": any(l.startswith("CUT") for l in p.stdout.splitlines()),
                "reenter": re.findall(r"^REENTER (\S+) (-?\d+)$", p.stdout, re.M),
                "failed_request": bool(re.search(r"^FAILED(READ)? \d+$", p.stdout, re.M))}
        m = re.search(r"^WRITES (\d+) FLUSHES (\d+)$", p.stdout, re.M)
        if m: info["writes"], info["flushes"] = int(m[1]), int(m[2])
        m = re.search(r"^PAGES (-?\d+) (\d+) ALLOCS (\d+)$", p.stdout, re.M)
        self.assertIsNotNone(m, text)
        self.assertEqual(int(m[1]), 0, "page source pages still held\n" + text)
        info["allocs"] = int(m[3])
        return info

    def replay(self, image, *opts):
        info = self.harness(image, *opts)
        self.assertTrue(info["runs"], info["text"])
        return info["runs"][0], info

    def work(self, data, name="work.img"):
        path = OUT / name; path.write_bytes(data); return path

    # ---- checking a replayed volume --------------------------------------
    def assert_state(self, path, expected, why, deep=False):
        result = path.read_bytes()
        diff = LW.compare(result, expected)
        self.assertEqual(diff, [], why)
        problems = CHK.check(str(path))[0]
        self.assertEqual(problems, [], why)
        if deep: self.assert_mounts(path, expected, why)

    def manifest(self, path):
        p = subprocess.run([str(self.rwh), str(path), "check"], capture_output=True, text=True, env=ENV, timeout=TIMEOUT)
        self.assertIn("OK check 0", p.stdout, p.stdout[-KEEP:] + p.stderr[-KEEP:])
        return sorted(l for l in p.stdout.splitlines() if l.startswith(("FILE ", "DIR ")))

    def assert_mounts(self, path, expected, why):
        """The CiukiOS library mounts the replayed volume clean (strict walk
        with hashes equal to the expected state's), ntfs-3g reads every file
        with the same hash and ntfsfix finds nothing, and the volume takes
        a read-write mount with changes that keep it consistent."""
        ref = self.work(expected, "expected.img")
        want = self.manifest(ref)
        self.assertEqual(self.manifest(path), want, why)
        for line in want:
            if not line.startswith("FILE "): continue
            # FILE <path> <size> <sha256> <attributes> <3 times>; the path
            # may hold spaces (scenario B's "file 00.txt").
            name, size, digest = line[5:].rsplit(" ", 6)[:3]
            p = subprocess.run(["ntfscat", "-f", str(path), name], capture_output=True, env=ENV, timeout=TIMEOUT)
            self.assertEqual((p.returncode, sha(p.stdout)), (0, digest), "%s: ntfscat %s" % (why, name))
        p = subprocess.run(["ntfsfix", "-n", str(path)], capture_output=True, text=True, env=ENV, timeout=TIMEOUT)
        self.assertEqual(p.returncode, 0, why + p.stdout[-KEEP:])
        p = subprocess.run([str(self.rwh), str(path), "mkdir", "/after", "create", "/after/x", "write", "/after/x", "0",
                            "9000", "11", "umount", "check"], capture_output=True, text=True, env=ENV, timeout=TIMEOUT)
        self.assertNotIn("ERR", p.stdout, why + p.stdout[-KEEP:] + p.stderr[-KEEP:])
        self.assertEqual(CHK.check(str(path))[0], [], why + ": after a read-write mount")
        ref.unlink()

    def expected(self, sc, name, committed):
        return self.states[name][committed + 1]

    # ---- tests -------------------------------------------------------------
    def test_clean_volumes_are_left_alone(self):
        """A clean log (mkntfs, or after the write engine's unmount) needs no
        replay: nothing is written."""
        for k in (0, len(self.states["a"]) - 1):
            path = self.work(self.states["a"][k])
            r, info = self.replay(path)
            self.assertEqual((r["outcome"], r["error"], info["writes"]), ("clean", 0, 0), info["text"])
            self.assertEqual(path.read_bytes(), self.states["a"][k])

    def test_replay_at_every_durable_log_prefix(self):
        """Every prefix of the log durable, metadata units at random durable
        versions, torn log tails: the replay redoes the committed
        transactions and undoes the open one."""
        variants = [("a", dict(major=1)), ("a", dict(major=0, fine=True, forget=(1, 2))),
                    ("a", dict(major=1, fine=True, checkpoint_start=True, opened_late=False)),
                    ("b", dict(major=1, fine=True)), ("b", dict(major=0, forget=(0,))),
                    ("c", dict(major=1, fine=True, logical=True)), ("c", dict(major=0, logical=True, forget=(2,)))]
        for name, kw in variants:
            sc = self.scenario(name, **kw)
            n = len(sc.log.records); undone = redone = staged = 0
            for count in range(3, n + 1):
                rng = random.Random(count * 7919 + len(kw))
                img, committed = sc.crash(count, rng, data_policy="random", torn=bool(count & 1))
                path = self.work(img)
                why = "%s %s count=%d/%d committed=%d" % (name, kw, count, n, committed)
                with self.subTest(why=why):
                    r, info = self.replay(path)
                    self.assertEqual((r["outcome"], r["error"], r["dirty"]), ("replayed", 0, 0), why + info["text"])
                    undone += r["undone"] > 0; redone += r["redo"] > 0; staged += r["staged"]
                    self.assert_state(path, self.expected(sc, name, committed), why,
                                      deep=count == n or count % 11 == 0)
            # The sweep covered both passes.
            self.assertGreater(undone, 0, "%s %s: no case undid a transaction" % (name, kw))
            self.assertGreater(redone, 0, "%s %s: no case redid a record" % (name, kw))
            if kw.get("logical"): self.assertGreater(staged, 0, "%s %s: no case staged its undo" % (name, kw))

    def test_log_variants(self):
        """The restart area without RESTART_SINGLE_PAGE_IO; every transaction
        forgotten; a second replay of a replayed volume is clean."""
        sc = self.scenario("a", major=1, forget=(0, 1, 2, 3))
        n = len(sc.log.records)
        for flags in (0, 1):
            for count in (n, n - 3, n // 2):
                img, committed = sc.crash(count, random.Random(count), flags=flags)
                path = self.work(img)
                with self.subTest(flags=flags, count=count):
                    info = self.harness(path, "--twice")
                    first, second = info["runs"]
                    self.assertEqual(first["outcome"], "replayed", info["text"])
                    self.assertEqual((second["outcome"], second["sectors"]), ("clean", 0), info["text"])
                    self.assert_state(path, self.expected(sc, "a", committed), "flags %d count %d" % (flags, count))

    def test_read_only_replay_writes_nothing(self):
        """ntfs3 on a read-only mount runs the analysis only: a log with work
        reports it, and nothing reaches the volume."""
        sc = self.scenario("a", major=1)
        n = len(sc.log.records)
        for count in (n, n - 2, 6):
            img, _ = sc.crash(count, random.Random(count))
            path = self.work(img)
            with self.subTest(count=count):
                r, info = self.replay(path, "--ro")
                self.assertEqual((r["outcome"], r["error"], r["sectors"], info["writes"]), ("needs_replay", 0, 0, 0),
                                 info["text"])
                self.assertEqual(sha(path.read_bytes()), sha(img))

    def crash_case(self, undo, staged=False):
        """A crash image whose replay has redo work and (undo) an open
        transaction to roll back; staged: one whose undo is not idempotent
        (scenario C, an index root entry added)."""
        name = "c" if staged else "a"
        sc = self.scenario(name, major=1, fine=True, logical=staged)
        n = len(sc.log.records)
        if undo:
            last = sc.tx[3] if staged else sc.tx[-1]
            count = next(i for i, r in enumerate(sc.log.records) if r[0] == last["ops"][-1][1]) + 1
        else: count = n
        img, committed = sc.crash(count, random.Random(5))
        return img, self.states[name][committed + 1]

    def test_power_cut_at_every_write_and_flush_of_the_replay(self):
        """A power cut during the replay itself (any write request, any
        flush, any subset of the unflushed window lost) leaves a volume
        that either mounts clean in its final state or still needs
        recovery, and the next replay completes it."""
        modes = ("none", "all", "last", "first", "odd")
        for undo, staged in ((True, False), (False, False), (True, True)):
            img, expected = self.crash_case(undo, staged)
            path = self.work(img)
            r, info = self.replay(path)
            self.assertEqual((r["outcome"], r["staged"]), ("replayed", int(staged)), info["text"])
            if undo: self.assertGreater(r["undone"], 0, info["text"])
            writes, flushes = info["writes"], info["flushes"]
            cuts = [("--cut", w, modes[w % 5]) for w in range(1, writes + 1)]
            cuts += [("--cutflush", f, m) for f in range(1, flushes + 1) for m in modes]
            degraded = 0
            for opt, at, lost in cuts:
                why = "undo=%s staged=%s %s %d lost=%s" % (undo, staged, opt, at, lost)
                with self.subTest(why=why):
                    path = self.work(img)
                    info = self.harness(path, opt, at, "--lost", lost)
                    self.assertTrue(info["cut"], why + info["text"])
                    degraded += self.assert_recoverable(path, expected, why, staged)
            # Only the staged undo has a window (between the clean restart
            # area and the last staged write) that leaves a dirty volume.
            if not staged: self.assertEqual(degraded, 0)
        # The sweep met both sides of the line: volumes taken read-write (the
        # cut fell after the replay finished) and volumes refused read-write
        # and mounted read-only with RECOVERY_REQUIRED (the journal still
        # needs replay).
        print("\n[fx-ntfslogmerge] power cut mount states:", sorted(self.mount_states.items()), file=sys.stderr)
        self.assertGreater(self.mount_states.get("read-write", 0), 0, self.mount_states)
        self.assertGreater(self.mount_states.get("read-only reason=%d" % NTFS_RO_RECOVERY_REQUIRED, 0), 0, self.mount_states)

    def mount_state(self, path, why):
        """How the CiukiOS library takes the volume as it stands: a read-write
        attempt (rwprobe: RWMOUNT error reason, unmounted at once) and a
        read-only mount with a strict walk (check: ROMOUNT error reason).
        Since fx-ntfsbeta round 2 the read-only mount accepts a volume whose
        journal needs replay (reason RECOVERY_REQUIRED) or whose $Volume
        asks for chkdsk (DIRTY), as libntfs-3g's NTFS_MNT_MAY_RDONLY
        fallback; only the read-write mount refuses them. Neither may
        write."""
        p = subprocess.run([str(self.rwh), str(path), "rwprobe", "check"], capture_output=True, text=True, env=ENV,
                           timeout=TIMEOUT)
        text = why + "\n" + p.stdout[-KEEP:] + p.stderr[-KEEP:]
        self.assertNotIn("runtime error", p.stderr[-KEEP:], text)
        rw = re.search(r"^RWMOUNT (-?\d+) reason=(\d+)$", p.stdout, re.M)
        ro = re.search(r"^ROMOUNT (-?\d+) reason=(\d+)$", p.stdout, re.M)
        self.assertIsNotNone(rw, text); self.assertIsNotNone(ro, text)
        self.assertIn("OK rwprobe 0", p.stdout, text)
        self.assertRegex(p.stdout, r"(?m)^WRITES 0 FLUSHES \d+$", "a mount probe wrote\n" + text)
        return dict(rw=int(rw[1]), rw_reason=int(rw[2]), ro=int(ro[1]), ro_reason=int(ro[2]),
                    walked="OK check 0" in p.stdout, text=text)

    def assert_recoverable(self, path, expected, why, staged=False):
        """After an interrupted replay the volume is never mounted read-write
        in a half-replayed state (fx-ntfslogmerge): either the library takes
        it read-write, and then it is in its final state, clean, and reads
        as such read-only too; or the read-write mount is refused, with
        RECOVERY_REQUIRED (the journal still needs replay; the read-only
        fallback then mounts it with that reason, as the kernel's
        ntfs_fs.c mount_ntfs, or refuses it) or, only for a staged undo
        (not idempotent) cut after the clean restart area, DIRTY ($Volume
        asks for chkdsk). The next replay then leaves the final state, or
        for that staged window a dirty volume. Returns 1 for such a dirty
        volume, else 0. The counts of each mount state are kept in
        self.mount_states."""
        m = self.mount_state(path, why)
        data = path.read_bytes()
        final = LW.compare(data, expected, log_empty=False) == []
        dirty = LW.volume_dirty(data)
        if m["rw"] == 0:
            state = "read-write"
            self.assertEqual(m["rw_reason"], NTFS_RO_OK, m["text"])
            self.assertTrue(final, why + ": mounted read-write, not final\n" + m["text"])
            self.assertFalse(dirty, why + ": mounted read-write, dirty\n" + m["text"])
            self.assertEqual((m["ro"], m["ro_reason"], m["walked"]), (0, NTFS_RO_OK, True), m["text"])
        else:
            if m["ro"] == 0:
                # The read-only fallback with the reason the read-write mount gave.
                state = "read-only reason=%d" % m["ro_reason"]
                self.assertEqual(m["rw_reason"], m["ro_reason"], m["text"])
                self.assertIn(m["ro_reason"], (NTFS_RO_RECOVERY_REQUIRED, NTFS_RO_DIRTY),
                              why + ": read-write refused without a recovery reason\n" + m["text"])
                if m["ro_reason"] == NTFS_RO_DIRTY:
                    # chkdsk asked: only a final volume, or the staged window.
                    self.assertTrue(dirty, m["text"])
                    self.assertTrue(final or staged, why + ": dirty, not final, without a staged undo\n" + m["text"])
            else:
                # Refused outright: $MFTMirr, the root index or another unit
                # the journal still has to repair fails its check, with the
                # journal's reason (fx-ntfslogmerge: never as malformed, so
                # the kernel replays it). Not mounted at all.
                state = "refused reason=%d" % m["ro_reason"]
                self.assertLess(m["rw"], 0, m["text"])
                self.assertEqual((m["rw_reason"], m["ro_reason"]), (NTFS_RO_RECOVERY_REQUIRED,) * 2,
                                 why + ": refused without the recovery reason\n" + m["text"])
        if not hasattr(self, "mount_states"): self.mount_states = {}
        self.mount_states[state] = self.mount_states.get(state, 0) + 1
        r, info = self.replay(path)
        self.assertIn(r["outcome"], ("replayed", "clean"), why + info["text"])
        data = path.read_bytes()
        if staged and LW.volume_dirty(data) and LW.compare(data, expected, log_empty=False):
            # The staged window: still never read-write.
            after = self.mount_state(path, why + " after the next replay")
            self.assertNotEqual(after["rw"], 0, after["text"])
            self.assertEqual(after["rw_reason"], NTFS_RO_DIRTY, after["text"])
            return 1
        self.assertEqual(r["dirty"], 0, why + info["text"])
        self.assertEqual(LW.compare(data, expected, log_empty=False), [], why)
        self.assertEqual(CHK.check(str(path))[0], [], why)
        after = self.mount_state(path, why + " after the next replay")
        self.assertEqual((after["rw"], after["rw_reason"]), (0, NTFS_RO_OK), after["text"])
        return 0

    def test_transient_write_and_read_failures(self):
        """A failed device request fails the replay (the old log is kept),
        even where log_replay drops the error (the undo pass ignores
        do_action's result); the next replay completes."""
        for staged in (False, True):
            img, expected = self.crash_case(True, staged)
            path = self.work(img)
            r, info = self.replay(path)
            for opt, total in (("--failwrite", info["writes"]), ("--failread", 400)):
                for at in range(1, total + 1, 1 if opt == "--failwrite" else 7):
                    why = "staged=%s %s %d" % (staged, opt, at)
                    with self.subTest(why=why):
                        path = self.work(img)
                        r, info = self.replay(path, opt, at)
                        if info["failed_request"] or r["outcome"] == "failed":
                            self.assertEqual(r["outcome"], "failed", why + info["text"])
                            self.assertLess(r["error"], 0, why + info["text"])
                        else: self.assertEqual(r["outcome"], "replayed", why + info["text"])
                        self.assert_recoverable(path, expected, why, staged)
        print("\n[fx-ntfslogmerge] failed request mount states:", sorted(self.mount_states.items()), file=sys.stderr)

    def test_allocation_failures_and_budget(self):
        """Every allocation of the page source failing in turn, and small
        budgets: -ENOMEM, no page held afterwards, the volume recoverable."""
        img, expected = self.crash_case(True)
        path = self.work(img)
        r, info = self.replay(path)
        allocs = info["allocs"]
        self.assertGreater(allocs, 2)
        for at in range(1, allocs + 1):
            with self.subTest(failalloc=at):
                path = self.work(img)
                r, info = self.replay(path, "--failalloc", at)
                self.assertEqual((r["outcome"], r["error"]), ("failed", -12), info["text"])
                self.assert_recoverable(path, expected, "failalloc %d" % at)
        for budget in (1, 8, 32):
            with self.subTest(budget=budget):
                path = self.work(img)
                r, info = self.replay(path, "--budget", budget)
                self.assertEqual((r["outcome"], r["error"], info["writes"]), ("failed", -12, 0), info["text"])
                self.assertEqual(path.read_bytes(), img)
        path = self.work(img)
        r, info = self.replay(path, "--budget", 256)
        self.assertEqual(r["outcome"], "replayed", info["text"])
        self.assertLessEqual(r["peak_kib"], 256 * 4)

    def log_region(self, data):
        V = LW.Volume(data); a = V.attrs()[(2, 0x80, "")]
        return V.physical(a["runs"], 0, a["size"])

    def test_corrupted_logs_fail_without_writing(self):
        """Damaged restart areas, records and tables: the replay fails before
        writing anything (the mount then falls back to read-only), or
        replays without memory errors; it never runs unbounded."""
        sc = self.scenario("a", major=1, fine=True)
        img, _ = sc.crash(len(sc.log.records) - 2, random.Random(3))
        (log_off, log_len), = self.log_region(img)
        rec = sc.log.records

        def at_lsn(lsn, delta):
            vbo = next(v for l, v, _ in rec if l == lsn)
            return log_off + vbo + delta

        targeted = {
            # seq_num_bits not matching the log size: both restart areas invalid.
            "restart seq bits": [(log_off + LW.RA_OFF + 0x10, b"\x07"), (log_off + LW.PAGE + LW.RA_OFF + 0x10, b"\x07")],
            # The client restart LSN names no record.
            "restart lsn": [(log_off + LW.RA_OFF + 0x48, b"\x08"), (log_off + LW.PAGE + LW.RA_OFF + 0x48, b"\x08")],
            # The open attribute table's entry size (check_rstbl).
            "attribute table": [(at_lsn(sc.lsn_dump, LW.RECORD_HEADER + 0x28), b"\x00\x00")],
            # A transaction id that is no table slot (check_log_rec).
            "transaction id": [(at_lsn(sc.tx[0]["ops"][0][1], 0x24), b"\x01")],
            # The client restart record's length below sizeof(NTFS_RESTART).
            "restart record": [(at_lsn(sc.lsn_restart, 0x18), b"\x08")],
        }
        for name, patches in targeted.items():
            with self.subTest(corruption=name):
                data = bytearray(img)
                for off, b in patches: data[off:off + len(b)] = b
                for off, _ in patches: self.refix_page(data, log_off, off)
                path = self.work(bytes(data))
                r, info = self.replay(path)
                self.assertEqual((r["outcome"], info["writes"]), ("failed", 0), info["text"])
                self.assertLess(r["error"], 0)
                self.assertEqual(path.read_bytes(), bytes(data))
        # Random damage: bytes of the log pages changed (update sequence
        # kept valid, so the reader sees the bad values).
        rng = random.Random(20261219)
        used = sorted({LW.PAGE * (v // LW.PAGE) for _, v, _ in rec} | {0, LW.PAGE})
        outcomes = {}
        for k in range(160):
            data = bytearray(img)
            for _ in range(rng.choice((1, 1, 2, 4))):
                page = rng.choice(used); pos = rng.randrange(0, LW.PAGE)
                off = log_off + page + pos
                data[off] = rng.choice((0, 0xFF, data[off] ^ (1 << rng.randrange(8)), rng.randrange(256)))
                self.refix_page(data, log_off, off)
            with self.subTest(mutant=k):
                path = self.work(bytes(data))
                r, info = self.replay(path)
                outcomes[r["outcome"]] = outcomes.get(r["outcome"], 0) + 1
                self.assertIn(r["outcome"], ("failed", "replayed", "clean"), info["text"])
                if r["outcome"] == "failed":
                    after = path.read_bytes()
                    self.assertEqual(after[log_off:log_off + log_len], bytes(data[log_off:log_off + log_len]),
                                     "a failed replay must keep the old log\n" + info["text"])
        self.assertIn("failed", outcomes)
        # Record damage: bytes of one record's LFS header and client data
        # (log record header, checkpoint tables, attribute entries), where
        # the record and table checks are.
        outcomes = {}
        for k in range(240):
            data = bytearray(img)
            _, vbo, body = rng.choice(rec)
            for _ in range(rng.choice((1, 1, 2))):
                i = rng.randrange(len(body)) if rng.random() < 0.5 else rng.randrange(min(len(body), 0x80))
                off = log_off + self.record_offset(vbo, i)
                data[off] = rng.choice((0, 0xFF, data[off] ^ (1 << rng.randrange(8)), rng.randrange(256)))
                self.refix_page(data, log_off, off)
            with self.subTest(record_mutant=k):
                path = self.work(bytes(data))
                r, info = self.replay(path)
                outcomes[r["outcome"]] = outcomes.get(r["outcome"], 0) + 1
                self.assertIn(r["outcome"], ("failed", "replayed", "clean"), info["text"])
                if r["outcome"] == "failed":
                    after = path.read_bytes()
                    self.assertEqual(after[log_off:log_off + log_len], bytes(data[log_off:log_off + log_len]),
                                     "a failed replay must keep the old log\n" + info["text"])
        self.assertIn("failed", outcomes)
        self.assertIn("replayed", outcomes)

    def test_inconsistent_record_leaves_the_volume_dirty(self):
        """A redo record whose record offset names no attribute (fslog.c
        do_action: dirty_vol) is skipped, the rest is replayed, and the
        volume stays marked dirty (NTFS_DIRTY_ERROR) for chkdsk, also when
        the replay had marked it dirty itself for a staged undo."""
        class Oldest:          # every logged unit at its version before the log
            def randrange(self, n): return 0
            def random(self): return 1.0
            def choice(self, seq): return seq[0]
        for staged in (False, True):
            with self.subTest(staged=staged):
                sc = self.scenario("c" if staged else "a", major=1, fine=True, logical=staged)
                if staged:
                    count = next(i for i, r in enumerate(sc.log.records) if r[0] == sc.tx[3]["ops"][-1][1]) + 1
                else: count = len(sc.log.records)
                img, _ = sc.crash(count, Oldest())
                (log_off, _), = self.log_region(img)
                lsn = next(l for t in sc.tx for op, l in t["ops"] if op.redo_op in (0x07, 0x0C, 0x0D))
                vbo = next(v for l, v, _ in sc.log.records if l == lsn)
                data = bytearray(img)
                off = log_off + self.record_offset(vbo, LW.RECORD_HEADER + 0x10)   # LOG_REC_HDR record_off
                data[off:off + 2] = (8).to_bytes(2, "little")
                self.refix_page(data, log_off, off)
                path = self.work(bytes(data))
                r, info = self.replay(path)
                self.assertEqual((r["outcome"], r["error"], r["dirty"], r["staged"]), ("replayed", 0, 1, int(staged)),
                                 info["text"])

    @staticmethod
    def record_offset(vbo, i):
        """Log offset of byte i of the record at vbo (a record continues
        after the next page's header, LW.Log)."""
        page, pos = vbo // LW.PAGE * LW.PAGE, vbo % LW.PAGE
        while pos + i >= LW.PAGE:
            i -= LW.PAGE - pos
            page, pos = page + LW.PAGE, LW.DATA_OFF
        return page + pos + i

    @staticmethod
    def refix_page(data, log_off, off):
        """Keeps the update sequence of the log page holding off valid."""
        page = log_off + (off - log_off) // LW.PAGE * LW.PAGE
        raw = bytes(data[page:page + LW.PAGE])
        fo, fn = LW.u16(raw, 4), LW.u16(raw, 6)
        if raw[:4] not in (b"RCRD", b"RSTR") or fo + 2 * fn > 512 or fn != LW.PAGE // 512 + 1: return
        usn = raw[fo:fo + 2]
        p = bytearray(raw)
        for i in range(1, fn):
            end = i * 512
            if off - page in (end - 2, end - 1):
                p[fo + 2 * i:fo + 2 * i + 2] = p[end - 2:end]   # the new byte is data
            p[end - 2:end] = usn
        data[page:page + LW.PAGE] = p

    def test_hibernated_volumes_are_not_written(self):
        """hiberfil.sys holding an image, or a version 2.0 log (Windows 8
        fast startup): HIBERNATED, nothing written. An empty first page of
        hiberfil.sys is no image: the replay runs."""
        base = self.states["a"]
        d = OUT / "hiber"; d.mkdir(exist_ok=True)
        # Both states hold an empty hiberfil.sys (the write engine refuses a
        # volume whose hiberfil.sys holds an image); the image case then puts
        # image bytes into its clusters in both states, so the transaction
        # between them is the same.
        p = d / "empty.img"; p.write_bytes(base[-1])
        run = subprocess.run([str(self.rwh), str(p), "create", "/hiberfil.sys", "fill", "/hiberfil.sys", "0", "16384", "0"],
                             capture_output=True, text=True, env=ENV, timeout=TIMEOUT)
        self.assertNotIn("ERR", run.stdout, run.stdout[-KEEP:])
        q = d / "empty2.img"; q.write_bytes(p.read_bytes())
        run = subprocess.run([str(self.rwh), str(q), "create", "/later.txt", "write", "/later.txt", "0", "5000", "2"],
                             capture_output=True, text=True, env=ENV, timeout=TIMEOUT)
        self.assertNotIn("ERR", run.stdout, run.stdout[-KEEP:])
        old = set(LW.Volume(base[-1]).attrs())
        V = LW.Volume(p.read_bytes())
        hiber = [a for k, a in V.attrs().items() if k not in old and k[1] == 0x80 and k[2] == "" and a["size"] == 16384]
        self.assertEqual(len(hiber), 1)
        segments = V.physical(hiber[0]["runs"], 0, 4096)
        log_size = LW.Volume(base[0]).attrs()[(2, 0x80, "")]["size"]
        cases = {}
        for name in ("image", "empty"):
            states = [bytearray(p.read_bytes()), bytearray(q.read_bytes())]
            if name == "image":
                for s in states:
                    for off, n in segments: s[off:off + n] = b"hibr" * (n // 4)
            states = [bytes(s) for s in states]
            cases[name] = (LW.Scenario(states, log_size), states[1])
        sc, final = cases["image"]
        img, _ = sc.crash(len(sc.log.records), random.Random(1))
        path = self.work(img)
        r, info = self.replay(path)
        self.assertEqual((r["outcome"], info["writes"]), ("hibernated", 0), info["text"])
        self.assertEqual(path.read_bytes(), img)
        sc, final = cases["empty"]
        img, committed = sc.crash(len(sc.log.records), random.Random(1))
        path = self.work(img)
        r, info = self.replay(path)
        self.assertEqual(r["outcome"], "replayed", info["text"])
        self.assertEqual(LW.compare(path.read_bytes(), final), [])
        # A version 2.0 restart page (Windows 8 and later on hibernation).
        sc = self.scenario("a", major=1)
        img, _ = sc.crash(len(sc.log.records), random.Random(2))
        data = bytearray(img); (log_off, _), = self.log_region(img)
        for page in (0, LW.PAGE):
            struct.pack_into("<H", data, log_off + page + 0x1C, 2)
            struct.pack_into("<H", data, log_off + page + 0x1A, 0)
        path = self.work(bytes(data))
        r, info = self.replay(path)
        self.assertEqual((r["outcome"], info["writes"]), ("hibernated", 0), info["text"])
        shutil.rmtree(d)

    def test_concurrent_replay_is_refused_and_sector_size_checked(self):
        img, expected = self.crash_case(True)
        path = self.work(img)
        info = self.harness(path, "--reenter", 3)
        self.assertEqual(info["reenter"], [("failed", "-16")], info["text"])
        self.assertEqual(info["runs"][0]["outcome"], "replayed", info["text"])
        self.assert_state(path, expected, "reenter")
        path = self.work(img)
        r, info = self.replay(path, "--sector", 4096)
        self.assertEqual((r["outcome"], info["writes"]), ("failed", 0), info["text"])
        self.assertEqual(path.read_bytes(), img)

    def test_kernel_mount_path_replays_then_mounts_writable(self):
        """The production mount path (storage -> cache -> ntfs_fs.c ->
        ntfs_ro -> VFS, tests/host/fs/ntfs_fslog_mount.c with the f4-04 VFS
        harness sources and ntfs_fslog.c): an unclean volume is replayed,
        mounted read-write, written, and mounted again without a replay; a
        damaged log is not replayed and nothing is written."""
        sources = [s for s in load("test_ntfs_vfs", "tests/host/test_ntfs_vfs.py").SOURCES if not s.endswith("test_ntfs.c")]
        sources += ["tests/host/fs/ntfs_fslog_mount.c", "src/kernel/fs/ntfs_fslog.c"]
        binary = OUT / "ntfs_fslog_mount"
        subprocess.run(["clang", "-std=c17", *SANITIZE, "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                        "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-pthread", "-I", str(ROOT / "src/kernel/fs"),
                        *[str(ROOT / s) for s in sources], "-o", str(binary)], check=True)
        img, expected = self.crash_case(True)
        vol = self.work(img, "volume.img")
        disk = OUT / "volume.disk"
        start = 2048 * 512

        def mount():
            p = subprocess.run([str(binary), str(disk)], capture_output=True, text=True, env=ENV, timeout=TIMEOUT)
            text = p.stdout[-KEEP:] + p.stderr[-KEEP:]
            rows = {line.split("\t")[0]: line.split("\t")[1:] for line in p.stdout.splitlines() if line[:2] in ("M\t", "W\t", "R\t")}
            return p, rows, text

        FIX.disk_image(vol, disk)
        p, rows, text = mount()
        self.assertEqual(p.returncode, 0, text)
        self.assertEqual(p.stderr.count("[ntfs] log replay: outcome=replayed"), 1, text)
        self.assertEqual(rows["M"][:3], ["0", "1", "none"], text)
        self.assertGreater(int(rows["M"][3]), 0, text)
        self.assertEqual(rows["W"], ["0"], text)
        # The remount finds a clean log: no replay, writable, the file there.
        self.assertEqual(rows["R"][:3], ["0", "1", "none"], text)
        self.assertEqual(rows["R"][4], "1", text)
        after = self.work(disk.read_bytes()[start:start + len(img)], "after.img")
        self.assertEqual(CHK.check(str(after))[0], [], text)
        r, _ = self.replay(after)
        self.assertEqual(r["outcome"], "clean")
        self.assertEqual(subprocess.run(["ntfsfix", "-n", str(after)], capture_output=True, env=ENV).returncode, 0)
        cat = subprocess.run(["ntfscat", str(after), "/REPLAYED.TXT"], capture_output=True, env=ENV)
        self.assertEqual(cat.stdout, b"fx-ntfslog: written after the replay\r\n", cat.stderr[-KEEP:])
        # A damaged log: the replay fails, nothing reaches the disk, and the
        # volume is never mounted read-write. The recovery reason names the
        # outcome: mounted read-only (fx-ntfsbeta round 2's fallback) when
        # the metadata as last written walks, else refused with EUCLEAN
        # (this crash image: its root index is only consistent after the
        # replay; fx-ntfslogmerge).
        bad = bytearray(img); (log_off, _), = self.log_region(img)
        for page in (0, LW.PAGE):
            off = log_off + page + LW.RA_OFF + 0x48       # the client's restart LSN
            bad[off] ^= 0x08; self.refix_page(bad, log_off, off)
        vol = self.work(bytes(bad), "volume.img"); FIX.disk_image(vol, disk)
        before = disk.read_bytes()
        p, rows, text = mount()
        self.assertEqual(p.returncode, 0, text)
        self.assertIn("[ntfs] log replay: outcome=failed", p.stderr, text)
        self.assertIn(rows["M"][0], ("0", "-117"), text)
        self.assertEqual(rows["M"][1:4], ["0", "ntfs_recovery_required", "0"], text)   # no sector written
        if rows["M"][0] == "0": self.assertIn("[ntfs] mount: read-only reason=ntfs_recovery_required", p.stderr, text)
        else: self.assertNotIn("[ntfs] mount: read-only", p.stderr, text)
        self.assertNotIn("W", rows, text)
        self.assertEqual(disk.read_bytes(), before)
        # fx-ntfslogmerge: a power cut during a replay, then the production
        # mount. It replays again and mounts read-write only a volume that
        # ends in its final state (the expected tree plus the file written
        # after the mount, chkdsk-clean); otherwise it mounts read-only with
        # the recovery reason (the staged undo's dirty window: ntfs_dirty),
        # never read-write. A bounded sample: every flush with the whole
        # unflushed window lost, and every few writes.
        seen = {}
        for staged in (False, True):
            img, expected = self.crash_case(True, staged)
            want = set(self.manifest(self.work(expected, "expected.img")))
            info = self.harness(self.work(img))
            cuts = [("--cutflush", f, "all") for f in range(1, info["flushes"] + 1)]
            cuts += [("--cut", w, "first") for w in range(1, info["writes"] + 1, max(1, info["writes"] // 6))]
            for opt, at, lost in cuts:
                why = "kernel mount after staged=%s %s %d lost=%s" % (staged, opt, at, lost)
                with self.subTest(why=why):
                    vol = self.work(img, "volume.img")
                    self.assertTrue(self.harness(vol, opt, at, "--lost", lost)["cut"], why)
                    FIX.disk_image(vol, disk)
                    p, rows, text = mount()
                    text = why + "\n" + text
                    self.assertEqual(p.returncode, 0, text)
                    self.assertEqual(rows["M"][0], "0", text)
                    if rows["M"][1] == "1":
                        self.assertEqual(rows["M"][2], "none", text)
                        self.assertEqual((rows["W"], rows["R"][:3], rows["R"][4]), (["0"], ["0", "1", "none"], "1"), text)
                        after = self.work(disk.read_bytes()[start:start + len(img)], "after.img")
                        self.assertEqual(CHK.check(str(after))[0], [], text)
                        got = {l for l in self.manifest(after) if not l.startswith("FILE /REPLAYED.TXT ")}
                        self.assertEqual(got, want, text)
                        state = "read-write"
                    else:
                        self.assertTrue(staged, text)
                        self.assertEqual(rows["M"][2], "ntfs_dirty", text)
                        self.assertNotIn("W", rows, text)
                        self.assertIn("[ntfs] mount: read-only reason=ntfs_dirty", p.stderr, text)
                        state = "read-only ntfs_dirty"
                    seen[state] = seen.get(state, 0) + 1
        print("\n[fx-ntfslogmerge] kernel mount after a replay cut:", sorted(seen.items()), file=sys.stderr)
        self.assertGreater(seen.get("read-write", 0), 0, seen)
        for f in (disk, vol, after, binary, OUT / "expected.img"): f.unlink()

    @classmethod
    def tearDownClass(cls):
        for name in ("work.img", "expected.img"):
            p = OUT / name
            if p.exists(): p.unlink()
        for name in SCENARIOS:  # the write-engine states, rebuilt by every run
            shutil.rmtree(OUT / name, ignore_errors=True)


if __name__ == "__main__": unittest.main()
