"""DOS Box memory host qualification (DOSMEM). No QEMU, systemd scope or OS image.

Boots the kernel=unified guest exactly as the canonical builder installs it
(fork kernel, CIUKIDF.SYS, CIUKIEMM.SYS, FDCONFIG.SYS with DOS=UMB,LOW,
CIUKISH.COM, FDAUTO.BAT with LH SHARE) on the production VM code
(tests/host/dosvm_guest.c with libx86emu, the f3-61 production path) and
checks what a real-mode program started at the DOS Box prompt sees
(tests/host/dos/dosmem/dosmem.asm):

- XMS 3.0 through INT 2Fh AX=4300h/4310h, answered by the VMM in front of the
  guest's INT 2Fh chain (the FreeDOS kernel returns AH=43h unchained);
- the block a program gets at the prompt against Wolfenstein 3-D 1.4's own
  memory check (WL_MAIN.C InitGame, ID_MM.C MM_Startup), with margin, and
  against the DOS=UMB/LOADHIGH floor (PROMPT_FLOOR);
- FreeCOM's XMS swap (the resident COMMAND block while a program runs);
- HMA (XMS 00h); the UMB arena C900h-DFFFh linked into DOS (DOS=UMB: the
  MCB chain continues there, XMS 10h has nothing left) with SHARE's PSP in it;
- LIM EMS 4.0 by both LIM EMS 4.0 Appendix B tests: the INT 67h vector
  segment carries EMMXXXX0 (page frame E000h) and the EMMXXXX0 device opens
  (IOCTL 4400h device bit, 4407h ready, the EMM386 private IOCTL refused),
  and its header loaded high (fx-emmhigh: DEVICEHIGH of CIUKIEMM.SYS puts it
  in the UMB arena; a profile without DOS=UMB loads it low, as DEVICEHIGH does);

then runs the pinned Wolfenstein 3-D 1.4 shareware from its directory and
requires it to stay in its game graphics (mode 13h unchained) instead of
returning to the prompt with "You do not have enough memory", with the EMS
its page manager (ID_PM.C, "open handle" test) now finds in use. The pristine
FreeDOS 1.3 reference base must see XMS too (f3-48 case "multiplex") and
keeps its own profile (DOS=LOW, SHARE low, no EMMXXXX0 device).
Host replay, not QEMU or hardware evidence. SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/dos/dosmem"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


h56 = module("dosmem_h56", ROOT / "tests/host/dos/unified_binding.py")
fork, unified = h56.fork, h56.unified
games = module("dosmem_games", ROOT / "scripts/build_games_disk.py")
VM = ["src/kernel/vm/dos_unified.c", "src/kernel/vm/dos_unified_ifs.c", "src/kernel/vm/dos_file.c",
      "src/kernel/vm/dos_file_volume.c"]
failures = []

# Wolfenstein 3-D 1.4 (id Software source release, github.com/id-Software/wolf3d):
# WL_MAIN.C InitGame quits with ERRORSCREEN when mminfo.mainmem < 235000;
# ID_MM.C MM_Startup sets mainmem = nearheap + farheap: coreleft() of the
# near heap less SAVENEARHEAP (0x400) plus farcoreleft() less SAVEFARHEAP (0)
# (ID_MM.H). Only conventional memory counts (UMBs, XMS and EMS do not).
# The shipped WOLF3D.EXE is LZEXE 0.91; its Borland C++ c0 (medium model,
# _heaplen 0) keeps PSP, code and a 64 KiB DGROUP (the stack _stklen at its
# top) and the far heap is the rest of the program's DOS block, so
#   farheap  = (block - (10h + DGROUP + 1000h)) * 16 - 16
#   nearheap = 65536 - edata - _stklen - 400h - 16
# and mainmem >= 235000 needs block >= WOLF3D_MIN_BLOCK paragraphs.
WOLF3D_LAYOUT = dict(image=287040, dgroup=0x3783, stklen=0x1000, heaplen=0, edata=0xE881)
WOLF3D_MIN_BLOCK = 0x80BD   # 527312 bytes (515 KiB) for WOLF3D.EXE's own block
MARGIN = 0x800              # 32 KiB demanded above it
# DOS=UMB with SHARE loaded high (2026-10-25): the block a program gets at
# the prompt was ~8C5Ah paragraphs with SHARE low and no UMB link; SHARE
# (235h) and FreeCOM's environment (40h) now sit in the UMBs, less the
# EMMXXXX0 device (7 paragraphs). Falling back to SHARE low fails this.
PROMPT_FLOOR = 0x8E80       # 583680 bytes (570 KiB)
UMB_FIRST, UMB_END = 0xC900, 0xE000


def check(condition, message):
    if not condition:
        failures.append(message)
        print("DOSMEM CHECK FAILED: " + message, flush=True)


def unlzexe(data):
    """LZEXE 0.91 decompression (the published unlzexe algorithm); returns
    the load module and the original MZ fields at the decompressor header."""
    h = struct.unpack_from("<16H", data)
    head = (h[4] + h[11]) << 4
    info = struct.unpack_from("<8H", data, head)
    if data[28:32] != b"LZ91":
        raise ValueError("WOLF3D.EXE is not LZEXE 0.91")
    pos = (h[11] - info[4] + h[4]) << 4
    out = bytearray()
    word, left = 0, 0

    def bit():
        nonlocal word, left, pos
        if not left:
            word, left = data[pos] | data[pos + 1] << 8, 16
            pos += 2
        value, word, left = word & 1, word >> 1, left - 1
        if not left:
            word, left = data[pos] | data[pos + 1] << 8, 16
            pos += 2
        return value

    word, left = data[pos] | data[pos + 1] << 8, 16
    pos += 2
    while True:
        if bit():
            out.append(data[pos])
            pos += 1
            continue
        if not bit():
            length = ((bit() << 1) | bit()) + 2
            span = data[pos] - 256
            pos += 1
        else:
            low, high = data[pos], data[pos + 1]
            pos += 2
            span = (low | ((high & 0xF8) << 5) | 0xE000) - 0x10000
            length = (high & 7) + 2
            if length == 2:
                length = data[pos]
                pos += 1
                if length == 0:
                    break
                if length == 1:
                    continue
                length += 1
        for _ in range(length):
            out.append(out[len(out) + span])
        if len(out) > 1024 * 1024:
            raise ValueError("LZEXE stream exceeds bound")
    return bytes(out), info


def wolf3d_requirement(exe):
    """Recompute WOLF3D_MIN_BLOCK from the pinned executable's own startup."""
    image, info = unlzexe(exe)
    check(image[0] == 0xBA and image[3:8] == b"\x2e\x89\x16\xae\x02", "WOLF3D.EXE: Borland c0 entry (mov dx,DGROUP)")
    dgroup = struct.unpack_from("<H", image, 1)[0]
    # c0: "mov di,[_stklen]" ... "add di,offset edata" ... "add di,[_heaplen]"
    stack_at = struct.unpack_from("<H", image, 0x72)[0]
    edata = struct.unpack_from("<H", image, 0x83)[0]
    heap_at = struct.unpack_from("<H", image, 0x89)[0]
    stklen = struct.unpack_from("<H", image, dgroup * 16 + stack_at)[0]
    heaplen = struct.unpack_from("<H", image, dgroup * 16 + heap_at)[0]
    layout = dict(image=len(image), dgroup=dgroup, stklen=stklen, heaplen=heaplen, edata=edata)
    check(layout == WOLF3D_LAYOUT and info[:2] == (0, 0), f"WOLF3D.EXE layout {layout}")
    near = 65536 - edata - stklen - 0x400 - 16
    block = 0x10 + dgroup + 0x1000 + (235000 - near + 16 + 15) // 16
    check(block == WOLF3D_MIN_BLOCK, f"Wolf3D minimum block {block:#x} != {WOLF3D_MIN_BLOCK:#x}")
    return block


def guest(ref):
    """The kernel=unified guest files: the qualified installation record when
    run_unified_file.sh produced one, else one local fork build (same sources)."""
    if unified.FORK_QUALIFIED.is_file():
        return unified.guest_files()
    root = OUT / "fork"
    if not (root / "KERNEL.SYS").is_file():
        shutil.rmtree(root, ignore_errors=True)
        record = fork.build_fork(root)
        if record["status"] != "ok":
            raise SystemExit("DOSMEM fork build blocked: " + record.get("error", "?"))
    files, identity = ref.reference_files(h56.release_folder())
    files["/KERNEL.SYS"] = (root / "KERNEL.SYS").read_bytes()
    files["/CIUKIDF.SYS"] = (root / "CIUKIDF.SYS").read_bytes()
    files["/FDCONFIG.SYS"] = unified.fork_config(ref)
    files["/FDAUTO.BAT"] = unified.fork_auto(ref)
    files["/CIUKISH.COM"] = unified.session_shell()
    files["/CIUKIEMM.SYS"] = unified.ems_device()
    # fx-batchpause: and one local build of the CiukiDOS shell fork.
    shell = unified.shell_module()
    shells = OUT / "shell"
    if not all((shells / name).is_file() for _, name in shell.LANGUAGES):
        shutil.rmtree(shells, ignore_errors=True)
        record = shell.build_shell(shells)
        if record["status"] != "ok":
            raise SystemExit("DOSMEM shell fork build blocked: " + record.get("error", "?"))
    files["/COMMAND.COM"] = (shells / "COMMAND.COM").read_bytes()
    identity["kernel"] = dict(personality="ciukidos-fork", local_build=True)
    identity["profile"] = dict(kernel="unified", ifs=True)
    return files, identity


def compile_cpu():
    hook = module("dosmem_hook_cpu", ROOT / "tests/host/dos/hook_cpu.py")
    hook.prepare()
    cpu = OUT / "dosvm_vm_cpu"
    subprocess.run(["clang", "-DFS_HOST", "-DCIUKI_DOSVM_FILE_CPU", "-D_POSIX_C_SOURCE=200809L", "-std=c17", "-O1", "-g",
                    "-Wall", "-Wextra", "-Werror", "-Wno-pointer-to-int-cast", "-fsanitize=address,undefined", "-pthread",
                    "-Isrc/kernel/include", "-Ibuild/host", "tests/host/dosvm_guest.c", "tests/host/dosvm_guest_cpu.c",
                    "src/kernel/lib/fmt.c", "src/kernel/lib/sha256.c", "src/kernel/vm/virtual_vga.c",
                    "src/kernel/vm/virtual_vga_bios.c", "src/kernel/vm/vga_x86.c", "src/kernel/vm/vga_presenter.c",
                    *h56.FS, "src/kernel/fs/partition.c", "src/kernel/drivers/blkpart.c", *VM, "-lx86emu", "-o", str(cpu)],
                   cwd=ROOT, check=True)
    return cpu


def run(cpu, image, name, kernel, args, **extra):
    env = dict(os.environ, GUEST_KERNEL=kernel, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1",
               UBSAN_OPTIONS="halt_on_error=1", **extra)
    result = subprocess.run([str(cpu), str(image), *args], cwd=ROOT, env=env, capture_output=True, text=True,
                            timeout=1800)
    log = result.stdout + result.stderr
    (OUT / f"{name}.log").write_text(log)
    return result.returncode, log


def records(log):
    """The probe's record-port lines, reassembled from 48-byte parts."""
    text = "".join(re.findall(r"^  guest: (.*)$", log, re.M))
    return {m.group(1): m.group(2) for m in re.finditer(r"DOSMEM (CONV|MCB end|XMS|EMS|EMMDEV|EMMHDR) (.*?)(?=DOSMEM |$)", text)}, \
        re.findall(r"([0-9A-F]{4}):([0-9A-F]{4}):([0-9A-F]{4}):(.{8}) ", text)


def fields(line):
    return dict(item.split("=", 1) for item in line.split() if "=" in item)


def measure(cpu, image, name, kernel, **extra):
    code, log = run(cpu, image, name, kernel, ["\\DOSMEM.COM", "DOSMEM"], **extra)
    check(code == 0 and "-> DOSMEM PASS" in log and "guest runner: PASS" in log, f"{name}: DOSMEM run (exit {code})")
    check("H61 SHELL after DOSMEM exec_pending=0 overflow=0 shell_idle=1" in log,
          f"{name}: the program's return completed its EXEC frame and the shell is idle")
    lines, chain = records(log)
    conv, xms, ems, device, tail, header = (fields(lines.get(key, ""))
                                            for key in ("CONV", "XMS", "EMS", "EMMDEV", "MCB end", "EMMHDR"))
    device["at"] = header.get("at", "?")
    blocks = [(int(seg, 16), int(owner, 16), int(size, 16), label.rstrip(".")) for seg, owner, size, label in chain]
    ready = re.search(r"^  guest: DOSREADY \S+ free=([0-9A-F]{4})", log, re.M)
    print(f"DOSMEM {name}: int12={conv.get('k12')}KB largest={conv.get('largest')}h dos={conv.get('dos')} "
          f"flags={conv.get('flags')} link={conv.get('link')}; boot largest={ready.group(1) if ready else '?'}h; "
          f"free low+upper={tail.get('free')}h upper={tail.get('upper')}h; XMS 2F={xms.get('2F')} ver={xms.get('ver')} "
          f"hma={xms.get('hma')} freeKB={xms.get('freeKB')} umb={xms.get('umb')}; EMS {lines.get('EMS', '?')}; "
          f"EMMXXXX0 {lines.get('EMMDEV', '?')} header at {device['at']}", flush=True)
    for seg, owner, size, label in blocks:
        print(f"DOSMEM {name}: MCB {seg:04X} owner={owner:04X} paragraphs={size:04X} ({size * 16} bytes) {label}")
    return conv, xms, ems, device, blocks, log


def main():
    if not Path("/usr/include/x86emu.h").exists():
        print("DOSMEM: unavailable (libx86emu development headers missing)")
        return 1
    shutil.rmtree(OUT / "img", ignore_errors=True)
    OUT.mkdir(parents=True, exist_ok=True)
    _, wolf, _ = games.package_files("wolf3d-shareware")
    wolf = {path: data for path, data, _ in wolf}
    minimum = wolf3d_requirement(wolf["/WOLF3D/WOLF3D.EXE"])
    print(f"DOSMEM Wolfenstein 3-D 1.4: mainmem >= 235000 needs a {minimum:#x}-paragraph block "
          f"({minimum * 16} bytes); required with margin {minimum + MARGIN:#x}", flush=True)
    ref = unified.reference_module()
    files, identity = guest(ref)
    cpu = compile_cpu()
    folder = h56.release_folder()
    programs = {"/DOSREADY.COM": h56.assemble(ROOT / "src/probes/doscompat/dosready.asm", OUT / "programs/DOSREADY.COM"),
                "/DOSMEM.COM": h56.assemble(ROOT / "tests/host/dos/dosmem/dosmem.asm", OUT / "programs/DOSMEM.COM")}
    image = OUT / "img/unified/UNIFIED.IMG"
    image.parent.mkdir(parents=True)
    ref.build_reference(image, programs | wolf, ("D48", "WOLF3D"), None, folder, guest=(files, identity))

    conv, xms, ems, device, blocks, log = measure(cpu, image, "unified", "unified")
    largest = int(conv.get("largest", "0"), 16)
    check(conv.get("k12") == "0280" and conv.get("dos") == "070A" and conv.get("flags") == "00",
          f"unified: 640 KiB, DOS 7.10, kernel low (DOS=LOW kept) {conv}")
    check(xms.get("2F") == "80" and xms.get("ver") == "0300" and xms.get("hma") == "01",
          f"unified: XMS 3.00 visible through INT 2Fh/4300h in front of DOS, HMA present {xms}")
    # DOS=UMB: the kernel took the whole arena at boot and links it on request.
    upper = [b for b in blocks if b[0] >= 0xA000]
    check(conv.get("link") == "00" and xms.get("umb", "").startswith("0000/B1/") and upper and
          upper[0][0] == UMB_FIRST and upper[-1][0] + upper[-1][2] + 1 == UMB_END,
          f"unified: DOS=UMB links the UMB arena C900h-DFFFh (unlinked for programs, XMS 10h empty) {xms} {upper}")
    share = [(seg, size) for seg, owner, size, label in blocks if label.startswith("SHARE") and owner == seg + 1]
    check(len(share) == 1 and UMB_FIRST <= share[0][0] < UMB_END,
          f"unified: SHARE loaded high, its PSP in the UMBs {share}")
    check(ems.get("st") == "00" and ems.get("frame") == "E000" and ems.get("ver") == "40" and
          lines_ems_present(log), f"unified: LIM EMS 4.0, page frame E000h, EMMXXXX0 at the INT 67h segment {ems}")
    # LIM EMS 4.0 Appendix B "open handle": a device (C000h attribute, as
    # EMM386), ready, no EMM386 private IOCTL (refused, access denied).
    check(device.get("cf") == "0" and device.get("info") == "C0C0" and device.get("ready") == "FF" and
          device.get("ioctl") == "E005" and device.get("close") == "Y",
          f"unified: the EMMXXXX0 device opens, IOCTL 4400h bit 7, 4407h ready, 4402h refused {device}")
    # fx-emmhigh: DEVICEHIGH=C:\CIUKIEMM.SYS after CIUKIDF.SYS (whose LoadDevice
    # links the UMBs) puts the EMMXXXX0 header into the arena, and the final
    # bind accepts it there (H61 IFS boot bound=1).
    check(UMB_FIRST <= header_segment(device) < UMB_END and "UMBs unavailable!" not in log and
          "H61 IFS boot kernel=2 bound=1 active=1" in log,
          f"unified: the EMMXXXX0 header is in the UMB arena and the DFV2 bind holds (at {device.get('at')})")
    shell = [size for seg, owner, size, label in blocks if label.startswith("COMMAND") and owner == seg + 1]
    check(shell and all(size <= 0x100 for size in shell),
          f"unified: FreeCOM swapped to XMS while a program runs (resident COMMAND blocks {shell})")
    own = [size + 1 for seg, owner, size, label in blocks if label.startswith("DOSMEM") and owner == seg + 1]
    prompt = largest + (own[0] if len(own) == 1 else 0)
    check(prompt >= minimum + MARGIN,
          f"unified: block at the prompt {prompt:#x} below Wolf3D's {minimum:#x} + margin")
    check(prompt >= PROMPT_FLOOR, f"unified: block at the prompt {prompt:#x} below the DOS=UMB floor {PROMPT_FLOOR:#x}")
    print(f"DOSMEM unified: block a program gets at the prompt ~{prompt:#x} paragraphs ({prompt * 16} bytes, "
          f"{prompt * 16 // 1024} KiB), Wolf3D margin {(prompt - minimum) * 16} bytes", flush=True)

    # fx-pif: a program's PIF conventional total (Memory page) is the VM's
    # INT 12h and 0040:0013 size, which the DOS kernel reads at boot
    # (FreeDOS init_oem): at the lowest choice the session still boots, the
    # probe runs and its block ends below the total. CIUKI_DOSVM_CONVENTIONAL_MIN.
    conv_min, _, _, _, blocks_min, _ = measure(cpu, image, "unified-160", "unified", GUEST_CONVENTIONAL_KB="160")
    largest_min = int(conv_min.get("largest", "0"), 16)
    own_min = [size + 1 for seg, owner, size, label in blocks_min if label.startswith("DOSMEM") and owner == seg + 1]
    prompt_min = largest_min + (own_min[0] if len(own_min) == 1 else 0)
    # Every DOS block below the total ends there; the system block from
    # 27FFh is the DOS=UMB link over the hole to the UMB arena at C900h.
    check(conv_min.get("k12") == "00A0" and prompt_min >= 0x1000 and
          all(seg + size + 1 <= 0x2800 for seg, owner, size, label in blocks_min if seg < 0x27FF) and
          [(seg, label[:2]) for seg, owner, size, label in blocks_min if seg <= 0x27FF and seg + size + 1 > 0x2800] == [(0x27FF, "SC")],
          f"unified-160: INT 12h 160 KB, the session boots, the arena ends at 2800h, at least 64 KiB at the prompt {conv_min}")
    print(f"DOSMEM unified-160: PIF conventional total 160 KB, block at the prompt ~{prompt_min:#x} paragraphs "
          f"({prompt_min * 16 // 1024} KiB)", flush=True)

    # fx-emmhigh fallback: without DOS=UMB, DEVICEHIGH loads the EMMXXXX0
    # device low (FreeDOS config.c DeviceHigh: "UMBs unavailable!", then
    # LoadDevice low), EMS users still find it and the final bind holds.
    low = dict(files)
    low["/FDCONFIG.SYS"] = files["/FDCONFIG.SYS"].replace(unified.DOS_LINE, b"DOS=LOW\r\n")
    check(low["/FDCONFIG.SYS"] != files["/FDCONFIG.SYS"] and unified.EMS_DEVICE_LINE in low["/FDCONFIG.SYS"],
          "unified-noumb: DOS=UMB removed, DEVICEHIGH kept")
    noumb = OUT / "img/noumb/UNIFIED.IMG"
    noumb.parent.mkdir(parents=True)
    ref.build_reference(noumb, programs, ("D48",), None, folder, guest=(low, identity))
    _, _, _, device_low, blocks_low, log_low = measure(cpu, noumb, "unified-noumb", "unified")
    check(0 < header_segment(device_low) < 0xA000 and "UMBs unavailable!" in log_low and
          "H61 IFS boot kernel=2 bound=1 active=1" in log_low and
          device_low.get("cf") == "0" and device_low.get("info") == "C0C0" and device_low.get("ready") == "FF" and
          not [b for b in blocks_low if b[0] >= 0xA000],
          f"unified-noumb: DEVICEHIGH falls back to conventional memory, EMMXXXX0 opens, bind holds {device_low}")
    print(f"DOSMEM unified-noumb: DOS=LOW, DEVICEHIGH fallback, EMMXXXX0 header at {device_low.get('at')}", flush=True)

    # The game itself, started from its directory as the Games menu does. The
    # runner has no x87: GUEST_NO_X87 makes Borland's startup pick its emulator.
    code, log = run(cpu, image, "wolf3d", "unified", ["shell:CD \\WOLF3D", "-", "play:WOLF3D.EXE", "WOLF3D"],
                    GUEST_NO_X87="1", GUEST_PLAY_MS="8000")
    end = re.search(r"^H61 PLAY END WOLF3D (.*)$", log, re.M)
    play = fields(end.group(1)) if end else {}
    last = re.findall(r"^H61 PLAY t=(\d+) mode=(\w+) vbe=\w+ unchained=(\d).* xms_kb=(\d+) ems_kb=(\d+)(?: |$)", log, re.M)
    check(code == 0 and play.get("returned") == "0" and play.get("stopped") == "0" and last and
          int(last[-1][0]) >= 8000 and last[-1][1] == "13" and last[-1][2] == "1",
          f"wolf3d: still in its game graphics after 8 s (play {play}, last sample {last[-1:] or None})")
    # ID_PM.C PML_StartupEMS finds EMS only by the "open handle" test.
    check(last and int(last[-1][4]) > 0, f"wolf3d: its page manager holds EMS (open-handle detection) {last[-1:]}")
    print(f"DOSMEM wolf3d: returned={play.get('returned')} stopped={play.get('stopped')} "
          f"last sample t={last[-1][0] if last else '?'} mode={last[-1][1] if last else '?'} "
          f"unchained={last[-1][2] if last else '?'} xms_kb={last[-1][3] if last else '?'} "
          f"ems_kb={last[-1][4] if last else '?'}", flush=True)

    # The pristine FreeDOS 1.3 reference base: same VMM, XMS visible as the
    # f3-48 "multiplex" case expects.
    reference = OUT / "img/freedos/FREEDOS.IMG"
    reference.parent.mkdir(parents=True)
    ref.build_reference(reference, programs, ("D48",), None, folder)
    conv, xms, _, device, blocks, _ = measure(cpu, reference, "freedos-1.3", "freedos-1.3")
    check(xms.get("2F") == "80", f"freedos-1.3: XMS visible through INT 2Fh/4300h {xms}")
    check(device.get("cf") == "1" and device.get("at") == "FFFF:FFFF" and xms.get("umb", "").startswith("0000/B0/") and
          not [b for b in blocks if b[0] >= 0xA000],
          f"freedos-1.3: reference profile unchanged (DOS=LOW, no UMB link, no EMMXXXX0 device) {device}")

    shutil.rmtree(OUT / "img", ignore_errors=True)
    if failures:
        print(f"DOSMEM FAIL: {len(failures)} checks failed")
        return 1
    print("DOSMEM PASS: XMS visible in front of the guest INT 2Fh chain, FreeCOM swapped, UMBs linked with SHARE "
          "high, EMS found by both LIM tests, Wolfenstein 3-D 1.4 memory check passed with margin and the game "
          "runs with EMS")
    return 0


def header_segment(device):
    at = device.get("at", "")
    return int(at[:4], 16) if re.fullmatch(r"[0-9A-F]{4}:[0-9A-F]{4}", at) and at != "FFFF:FFFF" else 0


def lines_ems_present(log):
    return re.search(r"DOSMEM EMS 1 ", "".join(re.findall(r"^  guest: (.*)$", log, re.M))) is not None


if __name__ == "__main__":
    sys.exit(main())
