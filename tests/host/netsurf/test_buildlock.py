"""fx-redsb: the shared NetSurf build folders are locked across processes.

The hostfull5 run of 2026-11-22 failed 18 NetSurf modules because parallel
test processes (and worktrees linking build/external to the main checkout)
deleted and rebuilt build/external/netsurf-host while other processes were
building into it or running its binaries. sdk/netsurf/build.py now takes a
build lock (exclusive) and a stage lock (shared while a process uses the
folder) with flock(2) (https://man7.org/linux/man-pages/man2/flock.2.html).

These checks run the real build() wrapper in forked processes with a stub
_build() (no NetSurf compile), in a private build/host folder.
SPDX-License-Identifier: MIT
"""
import importlib.util
import json
import multiprocessing
import os
from pathlib import Path
import shutil
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]


def recipe():
    spec = importlib.util.spec_from_file_location("netsurf_buildlock_recipe", ROOT / "sdk/netsurf/build.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def log(path, *fields):
    with open(path, "a") as stream:
        stream.write(json.dumps([time.monotonic(), os.getpid(), *fields]) + "\n")
        stream.flush()


def worker(external, events, version, hold, ready=None):
    """Child process: build() with the inputs of `version`, then keep using
    the folder for `hold` seconds, as a test module does."""
    build = recipe()
    build.EXTERNAL = Path(external)
    build.sources = lambda: {"archive": Path(external) / "pinned-archive"}
    build.inputs = lambda host=False: {"version": version}

    def stub(src, folder, host, clean):
        log(events, "start", version)
        if folder.exists():
            shutil.rmtree(folder)
        (folder / "stage/Programs").mkdir(parents=True)
        time.sleep(0.4)  # a build takes time; a concurrent one would overlap
        (folder / "stage/Programs/netsurf").write_text(f"netsurf {version}\n")
        record = {"inputs": {"version": version}, "files": build.hashes(folder / "stage")}
        (folder / "manifest.json").write_text(json.dumps(record))
        log(events, "end", version)
        return record

    build._build = stub
    record = build.build(host=True)
    log(events, "got", record["inputs"]["version"])
    if ready is not None:
        ready.set()
    time.sleep(hold)
    content = (Path(external) / "netsurf-host/stage/Programs/netsurf").read_text()
    log(events, "used", content.strip())


class BuildLockTests(unittest.TestCase):
    def setUp(self):
        (ROOT / "build/host").mkdir(parents=True, exist_ok=True)
        self.external = Path(tempfile.mkdtemp(prefix="netsurf-buildlock-", dir=ROOT / "build/host"))
        self.addCleanup(shutil.rmtree, self.external, True)
        self.events = self.external / "events.jsonl"
        self.context = multiprocessing.get_context("fork")

    def records(self):
        return [json.loads(line) for line in self.events.read_text().splitlines()]

    def run_all(self, processes):
        for process in processes:
            process.start()
        for process in processes:
            process.join(60)
            self.assertEqual(process.exitcode, 0)

    def test_parallel_cold_start_builds_once(self):
        """Four modules start together on an empty folder: one builds, the
        other three wait and then find the verified cache."""
        self.run_all([self.context.Process(target=worker, args=(self.external, self.events, 1, 0.1))
                      for _ in range(4)])
        records = self.records()
        self.assertEqual([r[2] for r in records].count("start"), 1, records)
        self.assertEqual([r[2:] for r in records if r[2] == "got"], [["got", 1]] * 4)
        self.assertEqual([r[2:] for r in records if r[2] == "used"], [["used", "netsurf 1"]] * 4)
        end = next(r[0] for r in records if r[2] == "end")
        self.assertTrue(all(r[0] >= end for r in records if r[2] == "got"), records)

    def test_rebuild_waits_for_processes_using_the_folder(self):
        """A process with other inputs (a worktree linking the same
        build/external, or a tree changed mid-run) rebuilds only after the
        processes still using the folder have finished."""
        ready = self.context.Event()
        reader = self.context.Process(target=worker, args=(self.external, self.events, 1, 1.0, ready))
        reader.start()
        self.assertTrue(ready.wait(30))
        writer = self.context.Process(target=worker, args=(self.external, self.events, 2, 0.0))
        writer.start()
        for process in (reader, writer):
            process.join(60)
            self.assertEqual(process.exitcode, 0)
        records = self.records()
        used_by_reader = next(r for r in records if r[1] == reader.pid and r[2] == "used")
        self.assertEqual(used_by_reader[3], "netsurf 1")
        start_v2 = next(r for r in records if r[2] == "start" and r[3] == 2)
        self.assertGreaterEqual(start_v2[0], used_by_reader[0], records)
        self.assertIn([writer.pid, "used", "netsurf 2"], [r[1:] for r in records])

    def test_caller_folder_is_not_locked(self):
        """directory=... folders belong to their caller (the reproducibility
        check builds into temporary folders): no lock files appear."""
        build = recipe()
        build.EXTERNAL = self.external
        build.sources = lambda: {"archive": self.external / "pinned-archive"}
        calls = []
        build._build = lambda src, folder, host, clean: calls.append(folder) or {"folder": str(folder)}
        folder = self.external / "netsurf-repro-x"
        self.assertEqual(build.build(directory=folder), {"folder": str(folder.resolve())})
        self.assertEqual(calls, [folder.resolve()])
        self.assertEqual(sorted(p.name for p in self.external.glob(".*.lock")), [])


if __name__ == "__main__":
    unittest.main()
