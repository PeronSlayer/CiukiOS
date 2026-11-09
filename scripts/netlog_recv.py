#!/usr/bin/env python3
"""Collect CiukiOS netlog streams (RFC 5424 syslog over UDP, RFC 5426).

Long-lived collector for the development PC: start it once, it keeps
running across any number of CiukiOS boots and reboots and writes one file
per boot, never overwriting one:

    legacy/local/physical/<image-sha8>/net/boot-<boots>-<identity8>-<boot_id>.log
    legacy/local/physical/<image-sha8>/net/index.tsv   (one row per boot)

<image-sha8> is the base image SHA-256 from the update lane's
"[update] identity=<id> base=<sha256>" record (carried by the stream's hello
and periodic "[netlog] sent=" records), else --image-sha, else "unknown".
<boots> is the kernel's persistent boot counter ("[bootstat] bound boot=N").
<boot_id> is the RFC 5424 PROCID: random per boot, so a new boot always
gets a new file; a restarted collector appends to the boot it already has.

Each line is the record's text as in BOOT.LOG; previous-boot black-box
lines start with "[prevboot] ", SYSTEM log lines with "[syslog <NAME>] ",
and "# netlog-recv" lines note sequence gaps (records the kernel dropped
or the LAN lost). Usage: docs/build-and-run.md ("LAN log streaming").
"""
# SPDX-License-Identifier: GPL-2.0-only
from __future__ import annotations

import argparse
import datetime as _dt
import os
import re
import select
import signal
import socket
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_ROOT = ROOT / "legacy" / "local" / "physical"
DEFAULT_PORT = 5514
QUEUE_KINDS = {"klog", "ring", "diag", "syslog"}   # sequence ids in capture order
HEADER = re.compile(rb"<(\d{1,3})>(\d{1,2}) (\S+) (\S+) (\S+) (\S+) (\S+) ")
SAFE = re.compile(r"[^0-9A-Za-z._-]")


@dataclass
class Message:
    pri: int
    timestamp: str
    hostname: str
    app: str
    procid: str
    msgid: str
    sd: dict
    text: str

    @property
    def seq(self) -> int | None:
        value = self.sd.get("meta", {}).get("sequenceId")
        return int(value) if value and value.isdigit() else None


def parse(data: bytes) -> Message | None:
    """RFC 5424 section 6: HEADER SP STRUCTURED-DATA [SP MSG]."""
    m = HEADER.match(data)
    if not m or m.group(2) != b"1" or int(m.group(1)) > 191:
        return None
    at, sd = m.end(), {}
    if data[at:at + 1] == b"-":
        at += 1
    else:
        while data[at:at + 1] == b"[":
            end = at + 1
            while end < len(data) and data[end] not in b" ]":
                end += 1
            sd_id = data[at + 1:end].decode("ascii", "replace")
            params, at = {}, end
            while at < len(data) and data[at:at + 1] == b" ":
                eq = data.find(b'="', at)
                if eq < 0:
                    return None
                name = data[at + 1:eq].decode("ascii", "replace")
                value, at = bytearray(), eq + 2
                while at < len(data) and data[at:at + 1] != b'"':
                    if data[at:at + 1] == b"\\" and data[at + 1:at + 2] in (b'"', b"\\", b"]"):
                        at += 1
                    value += data[at:at + 1]
                    at += 1
                params[name] = value.decode("utf-8", "replace")
                at += 1
            if data[at:at + 1] != b"]":
                return None
            sd[sd_id] = params
            at += 1
    if at < len(data) and data[at:at + 1] != b" ":
        return None
    raw = data[at + 1:] if at < len(data) else b""
    if raw.startswith(b"\xef\xbb\xbf"):
        raw = raw[3:]
    text = raw.decode("utf-8", "replace").rstrip("\r\n").replace("\n", " ")
    fields = [g.decode("ascii", "replace") for g in m.groups()[2:]]
    return Message(int(m.group(1)), *fields, sd, text)


def tokens(text: str) -> dict:
    return dict(t.split("=", 1) for t in text.split() if "=" in t)


@dataclass
class Session:
    source: str
    procid: str
    started: float
    identity: str = ""
    base: str = ""
    boots: str = ""
    build: str = ""
    named: bool = False       # hello or a statistics record carried the identity
    path: Path | None = None
    handle: object = None
    pending: list = field(default_factory=list)
    last_queue: int = 0
    nonqueue: set = field(default_factory=set)
    received: int = 0
    missing: int = 0
    last_seen: float = 0.0


class Collector:
    def __init__(self, root: Path, image_sha: str = "", wait: float = 90.0, idle_close: float = 600.0,
                 out=sys.stdout):
        self.root, self.image_sha, self.wait, self.idle_close, self.out = root, image_sha.lower(), wait, idle_close, out
        self.sessions: dict[tuple[str, str], Session] = {}
        self.invalid = 0

    # -- identity --
    def learn(self, s: Session, msg: Message) -> None:
        text = msg.text
        if msg.msgid == "hello" or text.startswith("[netlog] sent=") or text.startswith("[netlog] hello"):
            t = tokens(text)
            s.identity = t.get("identity", s.identity) if t.get("identity") != "none" else s.identity
            s.base = t.get("base", s.base) if t.get("base") != "none" else s.base
            s.boots = t.get("boots", s.boots) if t.get("boots") not in (None, "0") else s.boots
            s.build = t.get("build", s.build)
            s.named = True
        elif text.startswith("[update] identity="):
            t = tokens(text)
            s.identity, s.base = t.get("identity", s.identity), t.get("base", s.base)
        elif text.startswith("[bootstat] bound "):
            s.boots = tokens(text).get("boot", s.boots)

    def directory(self, s: Session) -> Path:
        base = s.base.lower()
        if re.fullmatch(r"[0-9a-f]{64}", base):
            sha8 = base[:8]
        elif re.fullmatch(r"[0-9a-f]{8,64}", self.image_sha):
            sha8 = self.image_sha[:8]
        else:
            sha8 = "unknown"
        return self.root / sha8 / "net"

    def open(self, s: Session, now: float) -> None:
        folder = self.directory(s)
        folder.mkdir(parents=True, exist_ok=True)
        boots = f"{int(s.boots):06d}" if s.boots.isdigit() else "unknown"
        ident = SAFE.sub("_", s.identity)[:8] or "none"
        s.path = folder / f"boot-{boots}-{ident}-{SAFE.sub('_', s.procid)[:32] or 'none'}.log"
        new = not s.path.exists()
        # Append only: a restarted collector continues the same boot's file;
        # no other boot can share the name (the boot id differs).
        s.handle = s.path.open("a", encoding="utf-8", errors="replace", newline="\n")
        if new:
            stamp = _dt.datetime.fromtimestamp(now, _dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
            s.handle.write(f"# netlog-recv first={stamp} source={s.source} boot_id={s.procid} boots={s.boots or '?'} "
                           f"identity={s.identity or 'none'} base={s.base or 'none'} build={s.build or '?'}\n")
            with (folder / "index.tsv").open("a", encoding="utf-8") as index:
                index.write(f"{stamp}\t{s.source}\t{s.procid}\t{s.boots or '?'}\t{s.identity or 'none'}\t"
                            f"{s.base or 'none'}\t{s.build or '?'}\t{s.path.name}\n")
            print(f"netlog-recv: boot {s.procid} from {s.source} boots={s.boots or '?'} identity={s.identity or 'none'} "
                  f"-> {s.path}", file=self.out, flush=True)
        for line in s.pending:
            s.handle.write(line)
        s.pending.clear()
        s.handle.flush()

    def close(self, s: Session) -> None:
        if s.handle:
            s.handle.write(f"# netlog-recv closed received={s.received} missing={s.missing}\n")
            s.handle.close()
            s.handle = None

    # -- datagrams --
    def lines(self, s: Session, msg: Message) -> list[str]:
        out, seq = [], msg.seq
        if seq is not None:
            if msg.msgid in QUEUE_KINDS:
                if s.last_queue and seq > s.last_queue + 1:
                    lost = sum(1 for n in range(s.last_queue + 1, seq) if n not in s.nonqueue)
                    if lost:
                        s.missing += lost
                        out.append(f"# netlog-recv gap: {lost} record(s) missing before sequenceId={seq}\n")
                if seq > s.last_queue:
                    s.last_queue = seq
                s.nonqueue = {n for n in s.nonqueue if n > s.last_queue}
            else:
                s.nonqueue.add(seq)
        prefix = {"prevboot": "[prevboot] ", "syslog": f"[syslog {msg.app}] "}.get(msg.msgid, "")
        out.append(prefix + msg.text + "\n")
        return out

    def handle(self, data: bytes, source: str, now: float | None = None) -> None:
        now = time.time() if now is None else now
        msg = parse(data)
        if msg is None:
            self.invalid += 1
            return
        key = (source, msg.procid)
        s = self.sessions.get(key)
        if s is not None and msg.msgid == "hello" and s.named:
            t = tokens(msg.text)
            # The same boot id with another boot counter: a new boot (never
            # expected; the id is random), so a new file.
            if t.get("boots") not in (None, "0", s.boots):
                self.close(s)
                s = None
        if s is None:
            s = Session(source, msg.procid, now)
            self.sessions[key] = s
        s.last_seen = now
        s.received += 1
        self.learn(s, msg)
        out = self.lines(s, msg)
        if s.handle:
            s.handle.writelines(out)
            s.handle.flush()
        else:
            s.pending.extend(out)
            if s.named or len(s.pending) > 20000:
                self.open(s, now)

    def tick(self, now: float | None = None) -> None:
        now = time.time() if now is None else now
        for key, s in list(self.sessions.items()):
            if not s.handle and s.pending and now - s.started >= self.wait:
                self.open(s, now)
            if s.handle and now - s.last_seen >= self.idle_close:
                self.close(s)
                del self.sessions[key]

    def shutdown(self) -> None:
        for s in self.sessions.values():
            if not s.handle and s.pending:
                self.open(s, time.time())
            self.close(s)
        self.sessions.clear()


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--bind", default="0.0.0.0", help="local address (default all; LAN only)")
    p.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"UDP port (default {DEFAULT_PORT})")
    p.add_argument("--root", type=Path, default=DEFAULT_ROOT, help="output root (default legacy/local/physical)")
    p.add_argument("--image-sha", default="", help="image SHA-256 used when the stream carries no base= value")
    p.add_argument("--wait", type=float, default=90.0, help="seconds to wait for a boot's identity before naming its file")
    p.add_argument("--idle-close", type=float, default=600.0, help="close a boot's file after this many idle seconds")
    p.add_argument("--count", type=int, default=0, help="exit after this many datagrams (tests)")
    p.add_argument("--duration", type=float, default=0.0, help="exit after this many seconds (tests)")
    args = p.parse_args(argv)
    collector = Collector(args.root, args.image_sha, args.wait, args.idle_close)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 * 1024 * 1024)
    try:
        sock.bind((args.bind, args.port))
    except OSError as e:
        print(f"netlog-recv: cannot bind {args.bind}:{args.port}: {e}", file=sys.stderr)
        return 1
    stop = []
    for sig in (signal.SIGTERM, signal.SIGINT):
        signal.signal(sig, lambda *_: stop.append(True))
    print(f"netlog-recv: listening on {args.bind}:{sock.getsockname()[1]}, writing under {args.root}", flush=True)
    received, end = 0, time.monotonic() + args.duration if args.duration else None
    try:
        while not stop:
            ready, _, _ = select.select([sock], [], [], 1.0)
            if ready:
                data, (address, _) = sock.recvfrom(65535)
                collector.handle(data, address)
                received += 1
                if args.count and received >= args.count:
                    break
            collector.tick()
            if end and time.monotonic() >= end:
                break
    except InterruptedError:
        pass
    finally:
        collector.shutdown()
        sock.close()
    if collector.invalid:
        print(f"netlog-recv: {collector.invalid} datagram(s) were not RFC 5424 and were ignored", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
