"""DOS handle I/O cost in the DOS Box (DOSFIO, fx-t34-dos). No QEMU, systemd
scope or OS image.

Boots the kernel=unified guest exactly as the canonical builder installs it
(the guest files of tests/host/dos/dos_memory.py) on the production VM code
(tests/host/dosvm_guest.c with libx86emu) and runs a game's data-loading
pattern twice per program: once on the kernel-only route (GUEST_NO_FILE_FAST:
every INT 21h 3Fh/42h enters the fork, which reaches the IFS through its
redirector gate and returns through the host stubs) and once on the
monitor's handle route (dos_unified_ifs.c dfv2_ifs_handle_fast):

- READPAT.COM (src/probes/doscompat/readpat.asm), real mode: lseek + read
  of 2 B to 40000 B items, 512 sequential 2-byte reads, SEEK_CUR/SEEK_END,
  a short read at end of file, and a closed handle (error 6, the kernel's);
- READ4GW.EXE (src/probes/vm/read4gw.c), Open Watcom + DOS/4GW 1.97: the
  same pattern through the extender (INT 21h from protected mode, passed to
  DOS through its transfer buffer: DPMI 0302h to the IVT 21h entry), with
  reads up to 256 KiB.

- READPM.COM (src/probes/doscompat/readpm.asm), a 32-bit DPMI client with
  no extender: INT 21h in protected mode reaches the host's default handler
  (42h reflection, 3Fh MS-DOS API translation into DPMI memory, counts up
  to 256 KiB).

Each probe runs with 1, 1 and 9 passes over its table (IRQ 0 masked
meanwhile) in one boot; the third run less the second is 112 lseek + read
pairs (the first run warms one-time host state up). Every
byte read is verified on both routes. The monitor route must answer every
read and seek with no kernel gate request, cut the V86 kernel work
(rm_int/rm_iret/rm_flags exits) to a quarter or less, and stay within 1.5
exits per call (real mode, raw DPMI) or 60 % of the kernel-only route's
exits (DOS/4GW, whose own per-chunk protected-mode work remains); the
kernel-only route must answer none. Host monitor ns per call (GUEST_COSTS)
are printed for the report. Host replay, not QEMU or hardware evidence.
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/dos/fileio"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


memory = module("dosfio_memory", ROOT / "tests/host/dos/dos_memory.py")
h56, unified = memory.h56, memory.unified
dos = module("dosfio_dos_build", ROOT / "scripts/build_dos_image.py")
failures = []
SIZE = 0x40000


def check(condition, message):
    if not condition:
        failures.append(message)
        print("DOSFIO CHECK FAILED: " + message, flush=True)


def data():
    return bytes(((o * 7) + (o >> 8)) & 255 for o in range(SIZE))


def stats(log, phase):
    """Cumulative counters the runner printed after each run named phase."""
    vectors = [tuple(map(int, m.groups())) for m in re.finditer(
        rf"^  replay_vectors phase={re.escape(phase)} gp=(\d+) pf=(\d+) db=(\d+) timer=(\d+) other=(\d+) pm=(\d+)$", log, re.M)]
    costs = []
    for m in re.finditer(rf"^  replay_cost phase={re.escape(phase)} cause=(\w+) exits=(\d+) us=(\d+) ", log, re.M):
        if m.group(1) == "rm_int":
            costs.append({})
        costs[-1][m.group(1)] = (int(m.group(2)), int(m.group(3)))
    ifs = [tuple(map(int, m.groups())) for m in re.finditer(
        rf"^  ifs {re.escape(phase)}: reads=(\d+) read_bytes=(\d+) fast_reads=(\d+) fast_seeks=(\d+) "
        r"fast_bytes=(\d+) fast_declined=(\d+) requests=(\d+)$", log, re.M)]
    return vectors, costs, ifs


# Calls one pass over each probe's table adds (14 lseeks + 14 reads).
PASS_CALLS = 28


def measure(cpu, image, name, command, label, fast):
    """Three runs in one boot, 1, 1 and 9 passes over the table: the third
    less the second is 112 lseek + read pairs, with program load, shell and
    extender start-up cancelled out."""
    extra = {"GUEST_COSTS": "1", "GUEST_NO_X87": "1"}
    if not fast:
        extra["GUEST_NO_FILE_FAST"] = "1"
    route = "monitor" if fast else "kernel-only"
    code, log = memory.run(cpu, image, f"{name}-{'monitor' if fast else 'kernel'}", "unified",
                           [command + " 1", label, command + " 1", label, command + " 9", label], **extra)
    verdicts = re.findall(rf"^  -> ({label} \S+)", log, re.M)
    vectors, costs, ifs = stats(log, label)
    base = [stats(log, "boot"), stats(log, "after-exit")]
    passed = code == 0 and verdicts == [f"{label} PASS"] * 3
    check(passed, f"{name} {route}: all three runs verified every byte (exit {code}, verdicts {verdicts})")
    if not (passed and len(vectors) == 3 and len(costs) == 3 and len(ifs) == 3 and len(base[1][0]) >= 2):
        check(False, f"{name} {route}: runner counters (replay_vectors, replay_cost, ifs) for every run")
        return None
    # The second and third runs, each from the previous run's after-exit
    # counters (the first run warms one-time host state up): the third
    # run's cost less the second's is the 8 extra passes alone.
    run = []
    for k in (1, 2):
        v0, c0, f0 = base[1][0][k - 1], base[1][1][k - 1], base[1][2][k - 1]
        run.append(([b - a for a, b in zip(v0, vectors[k])],
                    {c: (costs[k][c][0] - c0.get(c, (0, 0))[0], costs[k][c][1] - c0.get(c, (0, 0))[1]) for c in costs[k]},
                    [b - a for a, b in zip(f0, ifs[k])]))
    calls = 8 * PASS_CALLS
    d = [b - a for a, b in zip(run[0][0], run[1][0])]
    # gp, pf, other: the program's own exits. Host timer exits follow the
    # run's length; #DB exits are the fx-16 return tracker's start-up seeds,
    # wanted only for DPMI_SEED_IDLE_MS after a client starts (both printed).
    traps = d[0] + d[1] + d[4]
    us = sum(run[1][1][c][1] - run[0][1].get(c, (0, 0))[1] for c in run[1][1] if c not in ("timer", "db"))
    causes = {c: run[1][1][c][0] - run[0][1].get(c, (0, 0))[0] for c in run[1][1]}
    f = [b - a for a, b in zip(run[0][2], run[1][2])]
    row = {"v86": causes.get("rm_int", 0) + causes.get("rm_iret", 0) + causes.get("rm_flags", 0),
           "calls": calls, "traps": traps, "per_call": traps / calls, "us": us, "ns_per_call": us * 1000 / calls,
           "reads": f[0], "bytes": f[1], "fast_reads": f[2], "fast_seeks": f[3], "declined": f[5], "requests": f[6]}
    print(f"DOSFIO {name} {route}: calls={calls} traps={traps} traps_per_call={row['per_call']:.2f} timer={d[3]} db={d[2]} "
          f"pm={d[5]} monitor_us={us} monitor_ns_per_call={row['ns_per_call']:.0f} ifs_reads={f[0]} ifs_bytes={f[1]} "
          f"gate_requests={f[6]} fast_reads={f[2]} fast_seeks={f[3]} fast_bytes={f[4]} declined={f[5]} "
          f"causes={' '.join(f'{c}={n}' for c, n in causes.items() if n)}", flush=True)
    return row


def compare(name, kernel, monitor, limit):
    if not kernel or not monitor:
        return
    pairs = 8 * PASS_CALLS // 2
    check(kernel["fast_reads"] == 0 and kernel["fast_seeks"] == 0,
          f"{name}: the kernel-only route answers nothing in the monitor")
    check(kernel["bytes"] == monitor["bytes"] and monitor["reads"] >= pairs,
          f"{name}: both routes read the same bytes ({kernel['bytes']} vs {monitor['bytes']})")
    check(monitor["fast_reads"] == monitor["reads"] and monitor["fast_seeks"] == pairs and monitor["requests"] == 0,
          f"{name}: the monitor answered every read ({monitor['fast_reads']} of {monitor['reads']}) and all {pairs} seeks "
          f"with no kernel gate request ({monitor['requests']})")
    if limit is not None:
        check(monitor["per_call"] <= limit,
              f"{name}: at most {limit} exits per call on the monitor route ({monitor['per_call']:.2f})")
    else:
        # The extender's own protected-mode work per transfer-buffer chunk
        # (its INT 31h calls, CLI/STI) remains, as under Windows 98.
        check(monitor["traps"] * 10 <= kernel["traps"] * 6,
              f"{name}: at most 60 % of the kernel-only route's exits ({monitor['traps']} vs {kernel['traps']})")
    check(monitor["v86"] * 4 <= kernel["v86"],
          f"{name}: V86 kernel work (rm_int/rm_iret/rm_flags exits) cut to a quarter or less "
          f"({kernel['v86']} -> {monitor['v86']})")
    print(f"DOSFIO {name}: exits per call {kernel['per_call']:.2f} -> {monitor['per_call']:.2f}, "
          f"host monitor ns per call {kernel['ns_per_call']:.0f} -> {monitor['ns_per_call']:.0f}", flush=True)


def main():
    if not Path("/usr/include/x86emu.h").exists():
        print("DOSFIO: unavailable (libx86emu development headers missing)")
        return 1
    if not (dos.WATCOM / "binl64/wcl386").is_file():
        print(f"DOSFIO: unavailable (Open Watcom missing under {dos.WATCOM})")
        return 1
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    ref = unified.reference_module()
    files, identity = memory.guest(ref)
    cpu = memory.compile_cpu()
    folder = h56.release_folder()
    with tempfile.TemporaryDirectory(prefix="watcom-", dir=OUT) as work:
        client, extender = dos.watcom_build("src/probes/vm/read4gw.c", "READ4GW.EXE", Path(work))
    programs = {"/READPAT.COM": h56.assemble(ROOT / "src/probes/doscompat/readpat.asm", OUT / "READPAT.COM"),
                "/READPM.COM": h56.assemble(ROOT / "src/probes/doscompat/readpm.asm", OUT / "READPM.COM"),
                "/READ4GW.EXE": client, "/DOS4GW.EXE": extender, "/READPAT.DAT": data()}
    image = OUT / "img/UNIFIED.IMG"
    image.parent.mkdir(parents=True)
    ref.build_reference(image, programs, ("D48",), None, folder, guest=(files, identity))

    real = [measure(cpu, image, "readpat", "\\READPAT.COM", "READPAT", fast) for fast in (False, True)]
    compare("READPAT.COM (real mode)", *real, limit=1.5)
    raw = [measure(cpu, image, "readpm", "\\READPM.COM", "READPM", fast) for fast in (False, True)]
    compare("READPM.COM (DPMI client, host INT 21h)", *raw, limit=1.5)
    pm = [measure(cpu, image, "read4gw", "\\READ4GW.EXE", "READ4GW", fast) for fast in (False, True)]
    compare("READ4GW.EXE (DOS/4GW)", *pm, limit=None)

    shutil.rmtree(image.parent, ignore_errors=True)
    if failures:
        print(f"DOSFIO FAIL: {len(failures)} checks failed (logs in {OUT})")
        return 1
    print("DOSFIO PASS: real-mode and DOS/4GW handle reads/seeks verified on both routes; the monitor answers them "
          "without entering the kernel")
    return 0


if __name__ == "__main__":
    sys.exit(main())
