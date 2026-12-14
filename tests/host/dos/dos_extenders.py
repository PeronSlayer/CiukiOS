"""DOS extenders in the DOS Box (DOSX). No QEMU, systemd scope or OS image.

Boots the kernel=unified guest exactly as the canonical builder installs it
(the same guest files as tests/host/dos/dos_memory.py) on the production VM
code (tests/host/dosvm_guest.c with libx86emu) and runs the DOS/4GW clients
of the VMM's DPMI host:

- DPMI4GW.EXE (src/probes/vm/dpmi_dos4gw.c, built with Open Watcom against
  its pinned binw/dos4gw.exe, DOS/4GW 1.97): DPMI services, IRQ0, virtual IF,
  INT 21h 2Ah/2Ch/2Ah and file I/O through the extender; it must report PASS.
- The Warcraft II demo v1.20 (third_party/games/war2-demo, WAR2.EXE bound to
  DOS/4GW Professional 1.97) started from \\WAR2 as the DOS Box types it, with
  and without the EMMXXXX0 device (CIUKIEMM.SYS): it must pass the extender
  start, its INT 21h 2Ch call, its timer setup (nested PUSHFD/CLI regions),
  find DRIVERS\\MDI.INI and DRIVERS\\DIG.INI and pass its VESA check on the
  VM's VBE BIOS with no native display provider (war2vbe, 2026-10-25: INT 10h
  4F00h, 4F01h, 4F02h 101h windowed, 4F0Ah, 4F05h bank switches; no
  UNIVBE.DRV), with no DOS/4GW error. With the EMMXXXX0 device the run goes
  on: Esc skips the Blizzard logo and the intro movie (mode 13h) and the
  window shows the 640x480x256 title screen (mode 101h, the presenter's
  frame, GUEST_PLAY_SHOT=<file.ppm> saves it).

- Duke Nukem 3D v1.3d shareware (fx-duke3d), through DUKE3D.BAT and its
  bound DOS/4GW Professional extender, with and without EMMXXXX0.
- fx-wc2-pmflags (war2-cost): the Warcraft II demo for 30 simulated seconds
  under the fixed T23 model (an -O2 runner), with bounds on the exits per
  OPL register write of its real-mode AIL OPL3 driver and on the share of
  PM CLI/STI exits taken on the trap-entry or lean route.
- fx-war2intro (war2-intro): the demo's logo and intro movies (Smacker,
  12 fps) for 36 simulated seconds on the T23 full-screen model with the
  simulated clock: the authored frame rate, no dropped frame, and the
  intro's screen changes at exactly its authored image frames (it is the
  demo's "slide show version of the Intro movie", README.TXT).

Regression cover for 2026-10-25 (docs/design/dos-dpmi-contract.md,
"Selector 40h" and "Nested saved flags images"): DOS/4GW's own INT 21h
2Ah/2Ch handlers load GDT selector 40h, which the VMM did not provide
("DOS/4GW Professional error (2001): exception 0Dh at C7:000014AF", ES=0),
and the demo's nested Watcom IF-restore idiom orphaned a planted TF
("exception 01h at 1F7:002427BA"). The runner has no x87: GUEST_NO_X87 makes
it a machine without a coprocessor, so Watcom's start-up finds no 8087.
For Duke, leave FPU detection enabled: its CRT's no-coprocessor path reads
a privileged control register, whereas every supported hardware profile has
an x87. The runner implements control/status detection only and stops at
the pinned client's first FLDZ (D9 EE), before reading DUKE3D.CFG. This
exact frontier qualifies extender startup only, never graphics or audio.
(fx-redsd: the runner has run all x87 instructions on the host FPU since
fx-inst-win16; GUEST_X87_SUBSET=1 keeps this case on the control/status
subset.)
- fx-bc-dos3: GUEST_PROTECT=1 runs every case with the PIF Memory
  "Protected" setting (page-level protection of the DOS system pages) and
  requires the pages armed and no violation; each case prints its
  open/close and system-fault counts.
Host replay, not QEMU or hardware evidence. SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/dos/extenders"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


memory = module("dosx_memory", ROOT / "tests/host/dos/dos_memory.py")
h56, unified, games = memory.h56, memory.unified, memory.games
dos = module("dosx_dos_build", ROOT / "scripts/build_dos_image.py")
matrix = module("dosx_extender_matrix", ROOT / "scripts/test/dos_extender_matrix.py")
failures = []
EMS_LINE = unified.EMS_DEVICE_LINE


def check(condition, message):
    if not condition:
        failures.append(message)
        print("DOSX CHECK FAILED: " + message, flush=True)


def screen(log):
    return [line[4:] for line in log.splitlines() if line.startswith("  | ")]


def run(cpu, image, name, args, *, no_x87=True, **extra):
    env = dict(os.environ, GUEST_KERNEL="unified", GUEST_NO_X87="1", ASAN_OPTIONS="detect_leaks=0:halt_on_error=1",
               UBSAN_OPTIONS="halt_on_error=1", **extra)
    if not no_x87:
        env.pop("GUEST_NO_X87", None)
    path = OUT / f"{name}.log"
    with path.open("w") as stream:
        result = subprocess.run([str(cpu), str(image), *args], cwd=ROOT, env=env, stdout=stream,
                                stderr=subprocess.STDOUT, text=True, timeout=1800)
    log = path.read_text()
    if os.environ.get("GUEST_PROTECT"):
        # fx-bc-dos3: the PIF Memory "Protected" replay. The pages arm after
        # the final bind; the normal paths take no system write fault and no
        # application store reaches the protected pages.
        stats = re.search(r"^H61 PROTECT armed=(\d+) pages=(\d+) data=(\d+) spans=(\d+) opens=(\d+) closes=(\d+) "
                          r"system_faults=(\d+) violations=(\d+) last=\S+$", log, re.M)
        print(f"DOSX {name} protected: {stats.group(0)[12:] if stats else 'no H61 PROTECT record'}", flush=True)
        check(stats is not None and stats.group(1) == "1" and int(stats.group(2)) > 0,
              f"{name}: Protected pages armed after the final bind")
        check(stats is not None and stats.group(8) == "0" and "protected_violation" not in log,
              f"{name}: no protected_violation on the normal path")
    return result.returncode, log


def war2(cpu, image, name, menu):
    # INT 10h/33h trace; Esc at 12/14 s skips the logo/intro and 22 s
    # opens the menu. Four window mouse events then run the real callback.
    extra = dict(GUEST_PLAY_MS="36000" if menu else "10000", GUEST_INT10_TRACE="1", GUEST_INT33_TRACE="1")
    if menu:
        extra["GUEST_PLAY_KEYS"] = "01@12000,01@14000,01@22000"
        extra["GUEST_PLAY_MOUSE"] = "1"
    code, log = run(cpu, image, name, ["shell:CD \\WAR2", "-", "play:WAR2.EXE", "WAR2"], **extra)
    text = "\n".join(screen(log))
    end = re.search(r"^H61 PLAY END WAR2 (.*)$", log, re.M)
    missing = re.findall(r"^H61 IFS play failed n=\d+ fn=\w+ error=\d+ name=(\S+)$", log, re.M)
    calls = re.findall(r"^I10 n=\d+ ax=(\w+) bx=(\w+) cx=\w+ dx=\w+ es:di=\S+ -> e=0 ax=(\w+) bx=\w+ cx=(\w+)", log, re.M)
    vbe = [(ax, bx, result, cx) for ax, bx, result, cx in calls if ax.startswith("4f")]
    # fx-redsd: since fx-dosvesa2 (950b20e82) the 4F0Ah window entry far-calls
    # the host stub instead of INT 10h 4F05h; the runner records it as V0A.
    pm_banks = len(re.findall(r"^V0A window n=\d+ bx=\w+ dx=\w+ -> e=0 ax=004f ", log, re.M))
    banks = sum(ax == "4f05" and result == "004f" for ax, _, result, _ in vbe) + pm_banks
    frame = re.search(r"^H61 PLAY FRAME e=(-?\d+) mode=(\w+) (\d+)x(\d+) text=(\d) nonblack=(\d+)$", log, re.M)
    print(f"DOSX {name}: exit={code} end=[{end.group(1) if end else '?'}] failed opens={missing} "
          f"vbe calls={len(vbe)} bank switches={banks} frame=[{frame.group(0)[15:] if frame else '-'}]", flush=True)
    check(code == 0 and "guest runner: PASS" in log and "unexpected:" not in log, f"{name}: runner verdict (exit {code})")
    check("DOS/4GW Professional Protected Mode Run-time  Version 1.97" in text or
          'console="Copyright (c) Rational Systems, Inc. 1990-1994"' in log, f"{name}: the bound extender started")
    check("DOS/4GW Professional error" not in text and "DOS/4GW Professional error" not in log,
          f"{name}: no DOS/4GW error")
    check(not {"MDI.INI", "DIG.INI"} & set(missing), f"{name}: DRIVERS\\MDI.INI and DRIVERS\\DIG.INI found")
    # The VESA check passes on the VM's VBE BIOS: no message, no UNIVBE.DRV.
    check("Warcraft could not find a VESA video driver" not in text and "UNIVBE.DRV" not in missing,
          f"{name}: the demo passed its VESA check without UNIVBE.DRV")
    check(any(ax == "4f00" and result == "004f" for ax, _, result, _ in vbe), f"{name}: INT 10h 4F00h answered")
    check(any(ax == "4f01" and result == "004f" and cx == "0101" for ax, _, result, cx in vbe), f"{name}: 4F01h 101h")
    check(any(ax == "4f02" and bx == "0101" and result == "004f" for ax, bx, result, _ in vbe),
          f"{name}: 4F02h 101h set in the windowed model")
    check(any(ax == "4f0a" and result == "004f" for ax, _, result, _ in vbe), f"{name}: 4F0Ah protected-mode table")
    check(banks >= 5, f"{name}: 4F05h bank switches through the 4F0Ah SetWindow code ({banks})")
    if menu:
        check(frame is not None and frame.group(1) == "0" and frame.group(2) == "101" and frame.group(3) == "640" and
              frame.group(4) == "480" and frame.group(5) == "0" and int(frame.group(6)) > 150000,
              f"{name}: the window shows the 640x480x256 title screen")
        check(re.search(r"^I33 ax=000c cx=001f es:dx=f000:[0-9a-f]+ -> e=0", log, re.M) is not None,
              f"{name}: actual DOS/4GW mouse handler installation")
        rows = re.findall(r"^H61 MOUSE stage=(\d+) x=(\d+) y=(\d+) buttons=(\d+).*callbacks=(\d+)", log, re.M)
        end_mouse = re.search(r"^H61 MOUSE END mask=1f pending=0 active=0 callbacks=(\d+) x=(\d+) y=(\d+) buttons=0$", log, re.M)
        check(len(rows) == 4 and rows[0][1:3] != rows[1][1:3] and int(rows[2][3]) == 1 and int(rows[3][3]) == 0,
              f"{name}: absolute movement, left press and release reached INT33")
        check(end_mouse is not None and int(end_mouse.group(1)) >= 4,
              f"{name}: real extender callbacks ran and returned without pending work")
        print(f"DOSX {name} mouse: {end_mouse.group(0) if end_mouse else 'no completion'}", flush=True)
    return log


def compile_cpu_o2():
    """The runner as memory.compile_cpu builds it but with -O2 and no
    sanitizers: the T23 models charge host code time."""
    cpu = OUT / "dosvm_vm_cpu_o2"
    if cpu.exists():
        return cpu
    subprocess.run(["clang", "-DFS_HOST", "-DCIUKI_DOSVM_FILE_CPU", "-D_POSIX_C_SOURCE=200809L", "-std=c17", "-O2", "-g",
                    "-Wall", "-Wextra", "-Werror", "-Wno-pointer-to-int-cast", "-pthread",
                    "-Isrc/kernel/include", "-Ibuild/host", "tests/host/dosvm_guest.c", "tests/host/dosvm_guest_cpu.c",
                    "src/kernel/lib/fmt.c", "src/kernel/lib/sha256.c", "src/kernel/vm/virtual_vga.c",
                    "src/kernel/vm/virtual_vga_bios.c", "src/kernel/vm/vga_x86.c", "src/kernel/vm/vga_presenter.c",
                    *h56.FS, "src/kernel/fs/partition.c", "src/kernel/drivers/blkpart.c", *memory.VM, "-lx86emu",
                    "-o", str(cpu)], cwd=ROOT, check=True)
    return cpu


def war2_perf(image):
    """t23-dosperf (docs/validation/t23-dos-window-lag-2026-10-25.md), only
    with DOSX_PERF=1: the demo for 30 simulated seconds under the fx-27 T23
    time model, one GUEST_PLAY_PERF line per second (exit causes, lean
    exits, CLI proof cache, seed demand, DAC bursts, armed flags images)."""
    cpu = compile_cpu_o2()
    code, log = run(cpu, image, "war2-perf", ["shell:CD \\WAR2", "-", "play:WAR2.EXE", "WAR2"],
                    GUEST_PLAY_MS="30000", GUEST_PLAY_KEYS="01@12000,01@14000", GUEST_PLAY_PERF="1",
                    GUEST_PERF="1", GUEST_T23="1", GUEST_T23_MODEL="fx27", GUEST_SLICE="200000")
    rows = [dict(re.findall(r"(\w+)=([0-9.]+)", line)) for line in log.splitlines() if line.startswith("H61 PERF ")]
    check(code == 0 and "guest runner: PASS" in log and len(rows) > 12, f"war2-perf: runner verdict (exit {code})")
    if len(rows) > 12:
        a, b = rows[6], rows[11]           # the intro movie (mode 13h), simulated 6-11 s
        span = (float(b["t"]) - float(a["t"])) / 1000
        rate = {k: (float(b[k]) - float(a[k])) / span for k in ("traps", "lean", "missed", "unprovable", "dac")}
        print("DOSX war2-perf intro per second: " + " ".join(f"{k}={v:.0f}" for k, v in rate.items()), flush=True)


def war2_cost(image):
    """fx-wc2-pmflags cost bound: the demo for 30 simulated seconds (intro
    and title music on the SB16's OPL3) under the fixed T23 model. Its
    real-mode AIL OPL3 driver writes a register as OUT index, 6 status
    reads (in al,dx; dec ah; jnz), OUT data, 8 reads: 16 exits a register
    write before, one now (the index OUT's run retires the rest; a run that
    stops at a pending IRQ adds the reads after it). DOS/4GW's and the
    game's PM CLI/STI trap as on Windows 9x (CPL 3 > IOPL 0) and take the
    trap-entry or lean route. Replay figures, not hardware evidence."""
    cpu = compile_cpu_o2()
    code, log = run(cpu, image, "war2-cost", ["shell:CD \\WAR2", "-", "play:WAR2.EXE", "WAR2"],
                    GUEST_PLAY_MS="30000", GUEST_PLAY_KEYS="01@12000,01@14000", GUEST_PERF="1",
                    GUEST_T23="1", GUEST_T23_MODEL="fixed", GUEST_SLICE="200000")
    opl = re.search(r"^  opl phase=play writes=(\d+) exits=(\d+) runs=(\d+) reads_retired=(\d+) writes_retired=(\d+)$",
                    log, re.M)
    flags = re.search(r"^  pm_flags phase=play exits=(\d+) fast=(\d+) lean=(\d+) ordinary=(\d+) t23_ms=([0-9.]+)$",
                      log, re.M)
    check(code == 0 and "guest runner: PASS" in log and opl and flags, f"war2-cost: runner verdict (exit {code})")
    check(re.search(r"^  lean phase=play dos_ready=1 ", log, re.M) is not None,
          "war2-cost: DOSREADY ran, so lean and trap-entry exits are possible (dos_ready=1)")
    if not (opl and flags):
        return
    writes, exits = int(opl.group(1)), int(opl.group(2))
    pm, fast, lean = int(flags.group(1)), int(flags.group(2)), int(flags.group(3))
    print(f"DOSX war2-cost: opl writes={writes} exits={exits} per_write={exits / max(writes, 1):.2f} "
          f"retired reads={opl.group(4)} writes={opl.group(5)}; pm_flags exits={pm} fast={fast} lean={lean} "
          f"ordinary={flags.group(4)} t23_ms={flags.group(5)}", flush=True)
    check(writes >= 5000, f"war2-cost: the music wrote the OPL3 ({writes} register writes)")
    check(exits <= 3 * writes, f"war2-cost: at most 3 exits per OPL register write ({exits}/{writes}; 16 before)")
    check(pm and fast + lean >= 0.85 * pm, f"war2-cost: PM CLI/STI on the trap-entry or lean route ({fast + lean}/{pm})")


def smacker_video_payloads(data):
    """Per-frame video payload sizes of the first Smacker (SMK2/SMK4) file in
    data: frame size less its palette chunk and audio track chunks (the
    Smacker layout of MultimediaWiki, "Smacker": 0x68-byte header, frame
    sizes with the low two bits cleared, a type byte per frame, palette
    length x 4, audio chunk lengths including themselves). The intro's
    empty frames carry 4-12 bytes: all 4x4 blocks "Void" (unchanged)."""
    import struct
    i = min((x for x in (data.find(b"SMK2"), data.find(b"SMK4")) if x >= 0), default=-1)
    if i < 0:
        return None, None
    frames, rate = struct.unpack_from("<Ii", data, i + 12)
    trees = struct.unpack_from("<I", data, i + 52)[0]
    sizes = struct.unpack_from("<%dI" % frames, data, i + 0x68)
    kinds = data[i + 0x68 + 4 * frames:i + 0x68 + 5 * frames]
    pos, payload = i + 0x68 + 5 * frames + trees, []
    for k in range(frames):
        size = sizes[k] & ~3
        frame, at = data[pos:pos + size], 0
        if kinds[k] & 1:
            at += frame[0] * 4
        for track in range(7):
            if kinds[k] & (2 << track):
                at += struct.unpack_from("<I", frame, at)[0]
        payload.append(size - at)
        pos += size
    return payload, (100000.0 / -rate if rate < 0 else 1000.0 / rate)


def war2_intro(image, demo):
    """fx-war2intro: the demo's logo and intro movies on the T23 full-screen
    model with the simulated clock (GUEST_SIM_CLOCK: the 8254 follows
    simulated, not host, time). Both are Smacker files the game plays with
    its own player, paced by the Miles sample position. The intro
    (DEMODATA/MUDDAT.CUD) is the demo's "slide show version of the Intro
    movie" (its README.TXT): 12 fps, but almost every frame changes no
    pixel. Asserts the authored rate and frame content against the replay:
    the player keeps 12 frames a second with none dropped, the logo's
    frames reach the screen, and the intro's screen changes only at the
    authored image frames, at their authored times. Replay, not hardware."""
    cpu = compile_cpu_o2()
    code, log = run(cpu, image, "war2-intro", ["shell:CD \\WAR2", "-", "play:WAR2.EXE", "WAR2"],
                    GUEST_PLAY_MS="36000", GUEST_PERF="1", GUEST_T23="1", GUEST_T23_MODEL="fixed",
                    GUEST_T23_FULLSCREEN="1", GUEST_SLICE="200000", GUEST_SIM_CLOCK="1", GUEST_PLAY_FPS="1",
                    GUEST_PLAY_FPS_LOG="1", GUEST_PLAY_W2PROBE="1", GUEST_PLAY_WATCH="0:2602c8")
    check(code == 0 and "guest runner: PASS" in log, f"war2-intro: runner verdict (exit {code})")
    payload, fps = smacker_video_payloads(demo.get("/WAR2/DEMODATA/MUDDAT.CUD", b""))
    check(payload is not None and len(payload) == 1326 and abs(fps - 12.0) < 0.01,
          "war2-intro: MUDDAT.CUD is the 1326-frame 12 fps Smacker intro")
    if payload is None:
        return
    # A frame of 64 bytes or less codes every block unchanged (4-12 bytes
    # here); the replay below shows those frames write no pixel.
    still = sum(size <= 64 for size in payload)
    images = [k for k, size in enumerate(payload) if size > 64]
    print(f"DOSX war2-intro authored: {len(payload)} frames at {fps:.1f} fps, {still} change no pixel, "
          f"{len(images)} carry an image: {images}", flush=True)
    check(still >= 1290, f"war2-intro: the intro is authored as a slide show ({still}/{len(payload)} empty frames)")
    watch = [dict(re.findall(r"(\w+)=(\d+)", line)) for line in log.splitlines() if line.startswith("H61 WATCH ")]
    rows = [dict(re.findall(r"(\w+)=(\d+)", line)) for line in log.splitlines() if line.startswith("H61 W2 ")]
    changes = [(int(m.group(1)), int(m.group(2))) for m in
               re.finditer(r"^H61 FPSLOG t=(\d+) new=\d diff=(\d+)", log, re.M)]
    # The model: 200 Hz from the 8254 and every edge delivered to Miles.
    span = [w for w in watch if 5000 <= int(w["t"]) <= 35000]
    if len(span) >= 2:
        seconds = (int(span[-1]["t"]) - int(span[0]["t"])) / 1000
        edges = (int(span[-1]["edges"]) - int(span[0]["edges"])) / seconds
        ticks = (int(span[-1]["2602c8"]) - int(span[0]["2602c8"])) / seconds
        print(f"DOSX war2-intro clock: 8254 edges {edges:.1f}/s, Miles ticks {ticks:.1f}/s", flush=True)
        check(abs(edges - 200) <= 1, f"war2-intro: the replay's 8254 runs at 200 Hz of simulated time ({edges:.1f})")
        check(ticks >= 196, f"war2-intro: Miles' timer receives its IRQ 0 ({ticks:.1f}/s)")
    else:
        check(False, "war2-intro: per-second clock records")
    for frames, name in ((140, "logo"), (1326, "intro")):
        movie = [r for r in rows if int(r["frames"]) == frames and int(r["done"]) > 0]
        if len(movie) < 20:
            check(False, f"war2-intro: the {name} movie played ({len(movie)} samples)")
            continue
        first, last = movie[0], movie[-1]
        seconds = (int(last["t"]) - int(first["t"])) / 1000
        rate = (int(last["done"]) - int(first["done"])) / seconds
        vram = (int(last["vram"]) - int(first["vram"])) / seconds
        print(f"DOSX war2-intro {name}: frames {first['done']}->{last['done']} in {seconds:.1f} s = {rate:.2f} fps, "
              f"dropped {last['dropped']}, VGA stores {vram / 1024:.0f} KiB/s", flush=True)
        check(abs(rate - fps) <= 0.5, f"war2-intro: the {name} plays at its authored {fps:.0f} fps ({rate:.2f})")
        check(int(last["dropped"]) == 0, f"war2-intro: the {name} drops no frame ({last['dropped']})")
        if name == "logo":
            check(vram >= 64 * 1024, f"war2-intro: the logo's frames reach the screen ({vram / 1024:.0f} KiB/s)")
            continue
        # Map each authored image frame to the replay time it was decoded
        # and require the screen change there, and nowhere else.
        when = {}
        for r in movie:
            for k in range(int(r["done"]) + 1):
                when.setdefault(k, int(r["t"]))
        seen = [k for k in images if k in when and when[k] <= int(last["t"]) - 500]
        big = [t for t, diff in changes if diff >= 2000 and t >= when.get(1, 0)]
        unmatched = [k for k in seen if not any(abs(t - when[k]) <= 300 for t in big)]
        stray = [t for t in big if not any(abs(t - when[k]) <= 300 for k in seen)]
        print(f"DOSX war2-intro intro images: {[(k, when[k]) for k in seen]} screen changes at {big}", flush=True)
        check(len(seen) >= 6 and not unmatched, f"war2-intro: each authored image appears on time (missing {unmatched})")
        check(not stray, f"war2-intro: the screen changes only at authored images (stray changes at {stray} ms)")


def duke3d(cpu, image, name):
    """Unmodified v1.3d, through its installed batch and bound DOS/4GW.
    This harness has no x87 arithmetic: assert extender startup, never claim
    title-screen/gameplay/audio qualification from a host replay."""
    # fx-redsd: since fx-inst-win16 (9bca5b4cf) the runner executes every x87
    # instruction on the host's FPU; GUEST_X87_SUBSET keeps the control/status
    # forms this replay was qualified with, so it stops at the pinned FLDZ.
    code, log = run(cpu, image, name, ["shell:CD \\DUKE3D", "-", "play:DUKE3D.BAT", "DUKE3D"],
                    no_x87=False, GUEST_PLAY_MS="10000", GUEST_INT10_TRACE="1", GUEST_INT21_TRACE="1",
                    GUEST_X87_SUBSET="1")
    text = "\n".join(screen(log))
    end = re.search(r"^H61 PLAY END DUKE3D (.*)$", log, re.M)
    print(f"DOSX {name}: exit={code} end=[{end.group(1) if end else '?'}]", flush=True)
    # Only this exact unimplemented instruction of the pinned executable is
    # an accepted host frontier. Any other exception or emulator error fails.
    frontier = "x87 instruction d9 ee at 01f7:00295687" in log
    unexpected = re.findall(r"^unexpected: (.*)$", log, re.M)
    limited = (code == 1 and frontier and len(unexpected) == 1 and
               unexpected[0].startswith("x87 instruction outside the runner's control/status subset at "))
    check(limited or (code == 0 and "guest runner: PASS" in log and not unexpected),
          f"{name}: runner verdict (exit {code})")
    check("DOS/4GW Professional Protected Mode Run-time" in text or
          'console="Copyright (c) Rational Systems, Inc. 1990-1994"' in log,
          f"{name}: the bound DOS/4GW extender started")
    check("DOS/4GW Professional error" not in log and "DOS/4GW error" not in log,
          f"{name}: no extender error")
    check(re.search(r"^H61 PLAY .*dpmi=1 clients=[1-9]", log, re.M) is not None,
          f"{name}: protected-mode client reached the production DPMI host")
    check(any(int(n) > 0 for n in re.findall(r"^H61 PLAY .*irq_pm=(\d+)", log, re.M)),
          f"{name}: protected-mode timer interrupts delivered")
    check(re.search(r'I21 .*path="[^"\n]*DUKESB\.COM".*cf=0', log, re.I) is not None,
          f"{name}: the installed sound helper was read")
    if limited:
        print(f"DOSX {name}: STARTUP ONLY; libx86emu stops at FLDZ 01f7:00295687, before CFG/video/audio", flush=True)
    else:
        check(re.search(r'I21 .*ax=3d[0-9a-f]{2} .*path="[^"\n]*DUKE3D\.CFG".*cf=0', log, re.I) is not None,
              f"{name}: the game configuration was read successfully")
    check("sb_irq=5 sb_dma8=1 sb_dma16=5" in log, f"{name}: the VM is on IRQ 5 and DMA 1/5 (helper selection idempotent)")
    if end and "returned=1" in end.group(1):
        progress = [line for line in log.splitlines() if line.startswith("H61 PLAY t=")]
        # fx-sbirq5: IRQ 5 is the VM's factory setting, so nothing is restored to another IRQ.
        check(progress and "sb_irq=5 sb_dma8=1 sb_dma16=5" in progress[-1] and "sb_irq=7" not in progress[-1],
              f"{name}: the launcher leaves the VM on its factory IRQ 5 after return")
    return log


def polling_games(cpu, image):
    for name, command, label in (("doom", "DOOM.EXE -config CIUKI.CFG -nosound -nomusic", "DOOM"),
                                  ("wolf3d", "WOLF3D.EXE", "WOLF3D"),
                                  ("quake", "QUAKE.EXE -nosound -nocdaudio", "QUAKE")):
        code, log = run(cpu, image, name + "-mouse", ["shell:CD \\" + label, "-", "play:" + command, label],
                        GUEST_PLAY_MS="12000", GUEST_PLAY_MOUSE="1", GUEST_PLAY_MOUSE_POLL="1",
                        GUEST_PLAY_MOUSE_AT="4000", GUEST_INT33_TRACE="1")
        reset = re.search(r"^I33 ax=0000 .* -> e=0 ax=ffff", log, re.M)
        # libx86emu has no x87. Quake requires it before input startup; the
        # production INT33 polling profile has separate 16/32-bit host cover.
        if name == "quake" and not reset and code != 0 and \
                "unexpected: x87 instruction outside the runner's control/status subset" in log:
            print(f"DOSX quake mouse: BLOCKED before INT33 startup (x87 unavailable); exit={code}", flush=True)
            continue
        moved = re.search(r"^I33 ax=000b .* -> e=0 .* cx=0025 dx=0015", log, re.M)
        if name == "wolf3d":
            # Its menu uses absolute position (3), not gameplay deltas (B).
            moved = re.search(r"^I33 ax=0003 .* -> e=0 .* cx=0089 dx=0028", log, re.M)
        pressed = re.search(r"^I33 ax=0003 .* -> e=0 .* bx=0001", log, re.M)
        check(code == 0 and "guest runner: PASS" in log and reset and moved and pressed,
              f"{name}: detected mouse, read injected raw movement and left-button press")
        print(f"DOSX {name} mouse: exit={code} reset={bool(reset)} motion={bool(moved)} press={bool(pressed)}", flush=True)


def proof_batch(cpu, image):
    """fx-acc28: acc-dos-extenders' G20RUN.BAT shape in one armed DOS Box
    launch: GWPROOF.EXE (wstub EXECs DOS4GW.EXE) then PMWPROOF.EXE, whose
    PMODE/W 1.33 installs its own INT 22h handler at PSP:0Ah (pmodewe.asm
    _termhandler). img27c ended at the prompt with the shell's EXEC record
    pending, so "dosbox: program returned" never came.

    fx-pmwvesa: the batch runs in the focused DOS Box window (GUEST_WINDOW=1)
    and the runner reads, at every simulated millisecond of every monitor
    wait, the two STATUS facts the DOS Box closes a "close on exit" window on
    (PROGRAM_RETURNED and SHELL_READY, H61 GATE). acc-t23 run a6d9e315 closed
    after GWPROOF.EXE: the DOS calls FreeCOM makes before the next line each
    peek the console (FreeDOS Ctrl-C check), the peek count slept the VM and
    that sleep was reported as the shell's input wait. The command is
    finished once, at the prompt after PMWPROOF.EXE."""
    code, log = run(cpu, image, "dproof", ["shell:CD \\DPROOF", "-", "shell:G20RUN.BAT", "launch"], GUEST_WINDOW="1")
    launch = re.search(r"^H61 LAUNCH G20RUN\.BAT (.*)$", log, re.M)
    print(f"DOSX DOS extender proof batch: exit={code} [{launch.group(1) if launch else 'no launch record'}]", flush=True)
    check(code == 0 and "guest runner: PASS" in log, f"proof batch: runner verdict (exit {code})")
    check("guest: GWPROOF PASS" in log and "guest: PMWPROOF PASS" in log, "proof batch: both fixtures pass")
    check(launch is not None and launch.group(1) ==
          "exec=1 returned=1 failed=0 exec_pending=0 shell_idle=1 dpmi=0 clients=0",
          "proof batch: the armed launch returned with no EXEC record or DPMI client left")
    gates = [(m.start(), m.group(0)) for m in re.finditer(r"^H61 GATE n=\d+ .*$", log, re.M)]
    second = log.find("guest: PMWPROOF BEGIN")
    done = log.find("guest: PMWPROOF PASS")
    early = [text for at, text in gates if done < 0 or at < done]
    totals = re.search(r"^H61 GATES G20RUN\.BAT records=(\d+) idle28=(\d+) idle16=(\d+)$", log, re.M)
    print(f"DOSX DOS extender proof batch close gate: {len(gates)} record(s), {len(early)} before PMWPROOF passed "
          f"[{totals.group(0)[10:] if totals else 'no totals'}]", flush=True)
    for text in early:
        print("DOSX   " + text, flush=True)
    check(second > 0 and done > second, "proof batch: PMWPROOF.EXE started and passed after GWPROOF.EXE")
    check(not early, "proof batch: the DOS Box's close condition (PROGRAM_RETURNED and SHELL_READY) is not met "
          f"before the batch's last program passed ({len(early)} early record(s))")
    check(len(gates) == 1 and totals is not None and totals.group(1) == "1",
          f"proof batch: the close condition is met once, at the prompt after the batch ({len(gates)} record(s))")
    check(totals is not None and int(totals.group(3)) > 0,
          "proof batch: the window's keyboard-peek sleeps occurred (the condition of run a6d9e315)")


def main():
    if not Path("/usr/include/x86emu.h").exists():
        print("DOSX: unavailable (libx86emu development headers missing)")
        return 1
    if not (dos.WATCOM / "binl64/wcl386").is_file():
        print(f"DOSX: unavailable (Open Watcom missing under {dos.WATCOM})")
        return 1
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    ref = unified.reference_module()
    files, identity = memory.guest(ref)
    cpu = memory.compile_cpu()
    folder = h56.release_folder()
    with tempfile.TemporaryDirectory(prefix="watcom-", dir=OUT) as work:
        client, extender = dos.watcom_build("src/probes/vm/dpmi_dos4gw.c", "DPMI4GW.EXE", Path(work))
    programs = {"/DOSREADY.COM": h56.assemble(ROOT / "src/probes/doscompat/dosready.asm", OUT / "DOSREADY.COM"),
                "/DOSMOUSE.COM": h56.assemble(ROOT / "tests/host/dos/dosmouse.asm", OUT / "DOSMOUSE.COM"),
                "/DPMI4GW.EXE": client, "/DOS4GW.EXE": extender}
    # fx-acc28: the acceptance fixtures (scripts/test/dos_extender_matrix.py)
    # and the batch tail of its G20RUN.BAT.
    proofs = matrix.build(OUT / "dproof-fixtures")
    programs.update({"/DPROOF/" + name: data for name, data in proofs.items() if name != "CWSDPMI.EXE"})
    programs["/DPROOF/G20RUN.BAT"] = b"@ECHO OFF\r\nC:\r\nCD \\DPROOF\r\nGWPROOF.EXE\r\nPMWPROOF.EXE\r\n"
    _, members, _ = games.package_files("war2-demo")
    demo = {path: data for path, data, _ in members}
    _, duke, _ = games.package_files("duke3d-shareware")
    demo.update({path: data for path, data, _ in duke})
    generated = ("/WAR2/", "/DUKE3D/")
    if os.environ.get("DOSX_MOUSE_GAMES"):
        for package in ("doom-shareware", "wolf3d-shareware", "quake-shareware"):
            _, members, _ = games.package_files(package)
            demo.update({path: data for path, data, _ in members})
        generated += ("/DOOM/", "/WOLF3D/", "/QUAKE/")
    demo.update({path: data for path, data, _ in games.generated_files() if path.startswith(generated)})
    folders = sorted({"/".join(p.strip("/").split("/")[:k]) for p in demo for k in range(1, p.strip("/").count("/") + 1)},
                     key=lambda d: (d.count("/"), d))
    image = OUT / "img/UNIFIED.IMG"
    image.parent.mkdir(parents=True)
    ref.build_reference(image, programs | demo, ("D48", "DPROOF", *folders), None, folder, guest=(files, identity))

    proof_batch(cpu, image)
    code, log = run(cpu, image, "dpmi4gw", ["\\DPMI4GW.EXE", "DPMI4GW"])
    verdict = re.search(r"^  -> (DPMI4GW \S+.*)$", log, re.M)
    print(f"DOSX DOS/4GW 1.97 client: {verdict.group(1) if verdict else 'no verdict'}", flush=True)
    check(code == 0 and verdict and verdict.group(1).startswith("DPMI4GW PASS") and "guest runner: PASS" in log,
          f"DPMI4GW.EXE: DPMI services, IRQ0, virtual IF, INT 21h 2Ah/2Ch and file I/O under DOS/4GW (exit {code})")
    check("DOS/4GW error" not in "\n".join(screen(log)), "DPMI4GW.EXE: no DOS/4GW error on the screen")

    code, log = run(cpu, image, "dosmouse", ["play:DOSMOUSE.COM", "DOSMOUSE"],
                    GUEST_PLAY_MOUSE="1", GUEST_PLAY_MOUSE_AT="100", GUEST_PLAY_MS="6000")
    check(code == 0 and "guest: DOSMOUSE PASS" in log and "guest: DOSMOUSE FAIL" not in log,
          "DOSMOUSE.COM: driver detection, show/hide, V86 handler, movement and left click/release")
    print(f"DOSX DOSMOUSE.COM: exit={code} mouse-driven DOS Box program " +
          ("PASS" if "guest: DOSMOUSE PASS" in log else "FAIL"), flush=True)

    if os.environ.get("DOSX_MOUSE_GAMES"):
        polling_games(cpu, image)
    war2(cpu, image, "war2-ems", True)
    duke3d(cpu, image, "duke3d-ems")
    war2_cost(image)
    war2_intro(image, demo)
    if os.environ.get("DOSX_PERF"):
        war2_perf(image)
    # The same guest without the EMMXXXX0 device: DOS/4GW Professional probes
    # VCPI/EMS/XMS/DPMI itself; the VMM has EMS 4.0 but no VCPI (INT 67h
    # DE00h fails), so both profiles must take the DPMI path.
    plain = dict(files)
    plain["/FDCONFIG.SYS"] = files["/FDCONFIG.SYS"].replace(EMS_LINE, b"")
    plain.pop("/CIUKIEMM.SYS")
    check(plain["/FDCONFIG.SYS"] != files["/FDCONFIG.SYS"], "the EMMXXXX0 device line was removed")
    shutil.rmtree(image.parent)
    image.parent.mkdir(parents=True)
    # fx-redsd: the DPROOF fixtures (fx-acc28) are in programs, so their
    # directory is approved here too, as in the first image.
    ref.build_reference(image, programs | demo, ("D48", "DPROOF", *folders), None, folder, guest=(plain, identity))
    war2(cpu, image, "war2-no-ems", False)
    duke3d(cpu, image, "duke3d-no-ems")

    shutil.rmtree(image.parent, ignore_errors=True)
    if failures:
        print(f"DOSX FAIL: {len(failures)} checks failed (logs in {OUT})")
        return 1
    print("DOSX PASS: DOS/4GW 1.97 client (INT 21h date/time through selector 40h) and the Warcraft II demo under "
          "DOS/4GW Professional 1.97, with and without the EMMXXXX0 device, pass the extender and VESA starts; "
          "the demo's 640x480x256 title screen reaches the window; Duke Nukem 3D v1.3d passes DOS/4GW startup")
    return 0


if __name__ == "__main__":
    sys.exit(main())
