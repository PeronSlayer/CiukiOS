#!/usr/bin/env python3
"""fx-ota netlog host receiver: RFC 5424 parsing of the kernel formatter's
own output, one file per boot keyed by image SHA + identity + boot counter,
append-only across collector restarts and many boots, gap notes, and a real
UDP socket run. Output goes under build/host (never /tmp)."""
# SPDX-License-Identifier: GPL-2.0-only
import importlib.util
import io
import select
import shutil
import socket
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build" / "host" / "netlog-recv"
spec = importlib.util.spec_from_file_location("netlog_recv", ROOT / "scripts" / "netlog_recv.py")
recv = importlib.util.module_from_spec(spec)
sys.modules["netlog_recv"] = recv
spec.loader.exec_module(recv)
BASE = "8f2a6c1e" + "0" * 56


def kernel_samples() -> list[bytes]:
    """Datagrams produced by src/kernel/core/netlog.c's formatter."""
    binary = ROOT / "build" / "host" / "netlog_test"
    if not binary.exists():
        subprocess.run(["clang", "-std=c17", "-O1", "-DNETLOG_HOST", "-D_POSIX_C_SOURCE=200809L", "-D_ISOC11_SOURCE",
                        "-pthread", "-I", str(ROOT / "src/kernel/include"), str(ROOT / "tests/host/netlog_test.c"),
                        str(ROOT / "src/kernel/core/netlog.c"), "-o", str(binary)], check=True)
    out = subprocess.run([str(binary), "--emit"], check=True, capture_output=True).stdout
    return [line for line in out.split(b"\n") if line]


def datagram(seq, msgid, text, procid="00112233aabbccdd", app="kernel"):
    return f'<6>1 - ciukios {app} {procid} {msgid} [meta sequenceId="{seq}" sysUpTime="1"] {text}'.encode()


class Receiver(unittest.TestCase):
    def setUp(self):
        shutil.rmtree(OUT, ignore_errors=True)
        OUT.mkdir(parents=True)
        self.log = io.StringIO()

    def collector(self, **kw):
        return recv.Collector(OUT, out=self.log, **kw)

    def test_parse_kernel_format(self):
        samples = kernel_samples()
        parsed = [recv.parse(s) for s in samples]
        self.assertTrue(all(parsed))
        hello, prev, klog, ring, syslog, panic = parsed
        self.assertEqual((hello.pri, hello.app, hello.msgid, hello.procid, hello.seq), (45, "netlog", "hello", "00112233aabbccdd", 1))
        self.assertEqual(hello.timestamp, "2026-11-09T00:00:00.010Z")
        self.assertEqual(prev.timestamp, "-")
        self.assertEqual(syslog.app, "SCANDISK")
        self.assertEqual(syslog.text, 'C: no errors "quoted" ]')
        self.assertEqual(panic.pri, 0)
        self.assertEqual(ring.sd["meta"], {"sequenceId": "5", "sysUpTime": "300"})
        self.assertIsNone(recv.parse(b"not syslog"))
        self.assertIsNone(recv.parse(b"<6>2 - - - - - - text"))
        escaped = recv.parse(b'<6>1 - h a p m [x@1 v="a\\"b\\]c\\\\"][meta sequenceId="3"] t')
        self.assertEqual(escaped.sd["x@1"]["v"], 'a"b]c\\')
        self.assertEqual(escaped.seq, 3)

    def test_one_file_per_boot(self):
        c = self.collector()
        for d in kernel_samples():
            c.handle(d, "10.0.2.15", now=1000.0)
        folder = OUT / "8f2a6c1e" / "net"
        path = folder / "boot-000417-abc123-00112233aabbccdd.log"
        text = path.read_text()
        self.assertIn("[netlog] hello boot_id=00112233aabbccdd", text)
        self.assertIn("[prevboot] CIUKI_TEST v=1 run=00000000 seq=000009 probe=panic event=PANIC", text)
        self.assertIn("[syslog SCANDISK] C: no errors", text)
        self.assertIn("event=PANIC vector=none reason=now", text)
        # sequenceIds 1-2 are hello/prevboot; 4 never arrived.
        self.assertIn("# netlog-recv gap: 1 record(s) missing before sequenceId=5", text)
        self.assertEqual(text.count("# netlog-recv gap"), 1)
        # A second boot of the same machine: a new file, the first untouched.
        before = path.read_bytes()
        c.handle(datagram(9, "hello", f"[netlog] hello boot_id=ffeeddccbbaa9988 build=x boots=418 identity=abc123 base={BASE}",
                          procid="ffeeddccbbaa9988"), "10.0.2.15", now=1100.0)
        c.handle(datagram(3, "klog", "[init] second boot", procid="ffeeddccbbaa9988"), "10.0.2.15", now=1100.0)
        c.shutdown()
        second = folder / "boot-000418-abc123-ffeeddccbbaa9988.log"
        self.assertIn("[init] second boot", second.read_text())
        self.assertTrue(path.read_bytes().startswith(before))
        rows = (folder / "index.tsv").read_text().splitlines()
        self.assertEqual(len(rows), 2)
        self.assertIn("boot-000417-abc123-00112233aabbccdd.log", rows[0])

    def test_restart_appends_and_late_identity(self):
        c = self.collector()
        c.handle(datagram(1, "hello", f"[netlog] hello boot_id=00112233aabbccdd boots=7 identity=1d2c3b4a base={BASE}"), "192.168.1.9", 0)
        c.handle(datagram(2, "klog", "[a] first"), "192.168.1.9", 0)
        c.shutdown()
        # The collector restarts mid-boot: no hello; lines wait for the
        # periodic statistics record, then go to the same file (appended).
        c = self.collector()
        c.handle(datagram(3, "klog", "[a] after restart"), "192.168.1.9", 10)
        files = list(OUT.rglob("*.log"))
        self.assertEqual(len(files), 1)
        self.assertNotIn("after restart", files[0].read_text())
        c.handle(datagram(4, "klog", f"[netlog] sent=4 dropped=0 queued=0 errors=0 bytes=1 boot_id=00112233aabbccdd boots=7 identity=1d2c3b4a base={BASE}"), "192.168.1.9", 11)
        c.shutdown()
        text = files[0].read_text()
        self.assertIn("[a] first", text)
        self.assertIn("[a] after restart", text)
        self.assertEqual(text.count("# netlog-recv first="), 1)
        self.assertEqual(files[0].name, "boot-000007-1d2c3b4a-00112233aabbccdd.log")

    def test_unknown_identity_after_wait(self):
        c = self.collector(image_sha="74f361b1" + "1" * 56, wait=30)
        c.handle(datagram(1, "klog", "[a] no identity", procid="0011"), "10.0.2.15", 0)
        c.tick(10)
        self.assertFalse(list(OUT.rglob("*.log")))
        c.tick(31)
        c.handle(b"garbage", "10.0.2.15", 31)
        c.shutdown()
        files = list(OUT.rglob("*.log"))
        self.assertEqual([f.relative_to(OUT).as_posix() for f in files], ["74f361b1/net/boot-unknown-none-0011.log"])
        self.assertEqual(c.invalid, 1)

    def test_many_boots_never_overwrite(self):
        c = self.collector()
        for boot in range(30):
            procid = f"{boot:016x}"
            c.handle(datagram(1, "hello", f"[netlog] hello boots={100 + boot} identity=abc base={BASE}", procid=procid), "10.0.2.15", boot)
            c.handle(datagram(2, "klog", f"[a] boot {boot}", procid=procid), "10.0.2.15", boot)
        c.shutdown()
        files = sorted((OUT / "8f2a6c1e" / "net").glob("boot-*.log"))
        self.assertEqual(len(files), 30)
        self.assertTrue(all(f"[a] boot {i}" in f.read_text() for i, f in enumerate(files)))

    def test_socket_end_to_end(self):
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()
        proc = subprocess.Popen([sys.executable, "-I", str(ROOT / "scripts" / "netlog_recv.py"), "--bind", "127.0.0.1",
                                 "--port", str(port), "--root", str(OUT), "--count", "3", "--duration", "20"],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            ready, _, _ = select.select([proc.stdout], [], [], 15)
            first = proc.stdout.readline() if ready else ""
            self.assertIn("listening on 127.0.0.1", first)
            sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            for d in kernel_samples()[:3]:
                sender.sendto(d, ("127.0.0.1", port))
            sender.close()
            out, err = proc.communicate(timeout=20)
        finally:
            if proc.poll() is None:
                proc.kill()
        self.assertEqual(proc.returncode, 0, err)
        self.assertIn("netlog-recv: boot 00112233aabbccdd", out)
        text = (OUT / "8f2a6c1e" / "net" / "boot-000417-abc123-00112233aabbccdd.log").read_text()
        self.assertIn("[bootstat] bound", text)


if __name__ == "__main__":
    unittest.main()
