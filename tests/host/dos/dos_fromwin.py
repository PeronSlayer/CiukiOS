#!/usr/bin/env python3
"""DOS programs started for a Windows caller: the DOS Box's typed start on the real guest (DOSFW).

fx-instexit. No QEMU, systemd scope or OS image. Boots the kernel=unified guest
as the canonical builder installs it on the production VM code
(tests/host/dosvm_guest.c with libx86emu, the f3-61 production path) in a
focused DOS Box window (GUEST_WINDOW=1) and replays what /Programs/dosbox does
for a program a Win32 or Win16 caller waits for (apps/dosbox/dosbox.c
autorun_step, apps/dosbox/startup.h): the drive, `CD <directory>`, the read of
the guest's current directory (CIUKI_DOSVM_SESSION) at the next SHELL_READY,
then the armed command, whose end the DOS Box takes from PROGRAM_RETURNED,
SHELL_READY and the INT 21h/4Dh word (apps/dosbox/pipe.h dosbox_pipe_outcome).
The programs are the authored fixtures of the installer CD
(scripts/win32/compat_fixture.py): EXIT3.EXE, SETUPB.BAT and COMMAND.COM /C.

What it pins (acc-installers a018db65 and 25f4a0a4 on image 97a4e40b, build
785bdf3ce): the DOS Box typed the drive and the CD line and then cancelled the
launch, because the first SHELL_READY after the CD line was a keyboard-peek
sleep of FreeCOM's own DOS calls inside CD (the misreading fx-pmwvesa removed
after that build), at which the guest's directory was still the old one. The
runner reads SHELL_READY at every simulated millisecond of every monitor wait
(tests/host/dosvm_guest.c gate_observe) and records the first one after each
typed line with the directory DOS had then (H61 TYPIST).

- the first SHELL_READY after `CD C:\\COMPAT` is the kernel's INT 28h at the
  prompt, with the directory C:\\COMPAT (with fx-pmwvesa's predicate reverted
  it is an INT 16h peek sleep in the CON driver with the directory C:\\);
- EXIT3.EXE, a program that draws nothing and ends at once: the armed EXEC
  returns, no launch failure, exit word 0003, one close condition;
- a batch file the way DOS_RUN starts it, `C:\\COMMAND.COM /C <batch> <arg>`
  (Wine create_cmd_process): returned with 0, its redirection wrote the file
  in the current directory;
- `C:\\COMMAND.COM /c echo hi> CMD.TXT`: the interpreter's own redirection;
- a program that does not exist: launch failure, no EXEC (the caller's 255).

Host replay, not QEMU or hardware evidence: the guest's only drive here is
its own C:; the host-volume drives of a desktop DOS Box (D:, the CD on E:) and
the DOS Box itself are not in this runner.
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/dos/fromwin"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


memory = module("dosfw_memory", ROOT / "tests/host/dos/dos_memory.py")
h56, unified = memory.h56, memory.unified
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import compat_fixture  # noqa: E402  (the installer CD's authored DOS fixtures)

failures = []


def check(condition, message):
    if not condition:
        failures.append(message)
        print("DOSFW CHECK FAILED: " + message, flush=True)


def run(cpu, image, name, args):
    env = dict(os.environ, GUEST_KERNEL="unified", GUEST_NO_X87="1", GUEST_WINDOW="1", GUEST_SESSION="1",
               ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1")
    path = OUT / f"{name}.log"
    with path.open("w") as stream:
        result = subprocess.run([str(cpu), str(image), *args], cwd=ROOT, env=env, stdout=stream,
                                stderr=subprocess.STDOUT, text=True, timeout=1800)
    return result.returncode, path.read_text()


def record(log, kind, command):
    """The fields of one `H61 <kind> <command> k=v ...` line (None when absent)."""
    match = re.search(r"^H61 %s %s ((?:\S+=\S*\s?)+)$" % (kind, re.escape(command)), log, re.M)
    return dict(pair.split("=", 1) for pair in match.group(1).split()) if match else None


def screen_after(log, command):
    """The guest screen printed after `command` returned to the prompt."""
    at = log.find("H50 SHELL " + command + "\n")
    end = log.find("H61 SHELL after " + command, at)
    return [line[4:] for line in log[at:end].splitlines() if line.startswith("  | ")] if at >= 0 and end > at else []


def start(cpu, image, name, command, *more):
    """Drive, CD, then the armed command, as the DOS Box types a waited program."""
    code, log = run(cpu, image, name, ["shell:C:", "-", "shell:CD C:\\COMPAT", "-", "shell:" + command, "launch", *more])
    check(code == 0 and "guest runner: PASS" in log, f"{name}: runner verdict (exit {code})")
    for line in ("C:", "CD C:\\COMPAT"):
        typist = record(log, "TYPIST", line)
        check(typist is not None and typist["seen"] == "1" and typist["error"] == "0" and typist["op"] == "cd28",
              f"{name}: the first SHELL_READY after `{line}` is DOS's announced input wait (INT 28h), got {typist}")
    typist = record(log, "TYPIST", "CD C:\\COMPAT")
    check(typist is not None and typist.get("directory") == "C:\\COMPAT",
          f"{name}: at the first SHELL_READY after the CD line the guest is in C:\\COMPAT, got {typist}")
    return log, record(log, "LAUNCH", command), record(log, "SESSION", command)


def main():
    if not Path("/usr/include/x86emu.h").exists():
        print("DOSFW: unavailable (libx86emu development headers missing)")
        return 1
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    memory.OUT = OUT
    ref = unified.reference_module()
    try:
        files, identity = memory.guest(ref)
        source = "qualified fork" if unified.FORK_QUALIFIED.is_file() else "local fork build"
    except ValueError as stale:
        # A qualification record of another source state: build the tracked fork here (same sources).
        print(f"DOSFW: {stale}; building the tracked fork locally", flush=True)
        qualified, unified.FORK_QUALIFIED = unified.FORK_QUALIFIED, OUT / "no-qualification.json"
        try:
            files, identity = memory.guest(ref)
        finally:
            unified.FORK_QUALIFIED = qualified
        source = "local fork build"
    cpu = memory.compile_cpu()
    programs = {"/DOSREADY.COM": h56.assemble(ROOT / "src/probes/doscompat/dosready.asm", OUT / "DOSREADY.COM"),
                "/COMPAT/EXIT3.EXE": compat_fixture.dos_exit3(), "/COMPAT/SETUPB.BAT": compat_fixture.BATCH}
    image = OUT / "img/UNIFIED.IMG"
    image.parent.mkdir(parents=True)
    ref.build_reference(image, programs, ("COMPAT",), None, h56.release_folder(), guest=(files, identity))
    print(f"DOSFW guest: {source}", flush=True)

    # (a) CreateProcess of a DOS .EXE: EXIT3.EXE draws nothing and exits with 3.
    command = "C:\\COMPAT\\EXIT3.EXE"
    log, launch, session = start(cpu, image, "exit3", command)
    print(f"DOSFW EXIT3.EXE: launch={launch} session={session}", flush=True)
    check(launch is not None and (launch["exec"], launch["returned"], launch["failed"], launch["exec_pending"]) == ("1", "1", "0", "0"),
          "EXIT3.EXE: the armed EXEC returned, no launch failure although the program drew nothing")
    check(session is not None and (session["returned"], session["ready"], session["exit_valid"], session["exit"]) == ("1", "1", "1", "0003"),
          "EXIT3.EXE: PROGRAM_RETURNED and SHELL_READY at the prompt with the exit word 0003 (GetExitCodeProcess 3)")
    gates = re.findall(r"^H61 GATE n=\d+ .* op=(\w+) ", log, re.M)
    check(gates == ["cd28"], f"EXIT3.EXE: the DOS Box's end condition is met once, at the prompt's INT 28h ({gates})")

    # (b) a batch file as DOS_RUN starts it: COMMAND.COM /C <batch> <argument>.
    command = "C:\\COMMAND.COM /C C:\\COMPAT\\SETUPB.BAT BAT.TXT"
    log, launch, session = start(cpu, image, "batch", command, "shell:TYPE BAT.TXT", "-")
    print(f"DOSFW SETUPB.BAT: launch={launch} session={session}", flush=True)
    check(launch is not None and (launch["exec"], launch["returned"], launch["failed"]) == ("1", "1", "0"),
          "batch: the secondary COMMAND.COM is the armed program and returned")
    check(session is not None and (session["exit_valid"], session["exit"]) == ("1", "0000"), "batch: exit word 0000")
    check("ok" in screen_after(log, "TYPE BAT.TXT"), "batch: `ECHO ok>%1` wrote BAT.TXT in the current directory")

    # (c) command.com /c with the interpreter's own redirection.
    command = "C:\\COMMAND.COM /c echo hi> CMD.TXT"
    log, launch, session = start(cpu, image, "shell", command, "shell:TYPE CMD.TXT", "-")
    print(f"DOSFW command.com /c: launch={launch} session={session}", flush=True)
    check(launch is not None and (launch["exec"], launch["returned"], launch["failed"]) == ("1", "1", "0"),
          "command.com /c: the interpreter is the armed program and returned")
    check(session is not None and (session["exit_valid"], session["exit"]) == ("1", "0000"), "command.com /c: exit word 0000")
    check("hi" in screen_after(log, "TYPE CMD.TXT"), "command.com /c: the redirection wrote CMD.TXT in the current directory")

    # (d) a program that is not there: the caller's wait ends with a failure, not a hang.
    command = "C:\\COMPAT\\NOSUCH.EXE"
    log, launch, session = start(cpu, image, "missing", command)
    print(f"DOSFW missing program: launch={launch}", flush=True)
    check(launch is not None and (launch["exec"], launch["returned"], launch["failed"]) == ("0", "0", "1"),
          "missing program: launch failure without an EXEC (dosbox_pipe_outcome: the agent's 255)")

    shutil.rmtree(image.parent, ignore_errors=True)
    if failures:
        print(f"DOSFW FAIL: {len(failures)} checks failed (logs in {OUT})")
        return 1
    print("DOSFW PASS: the typist's gate after CD is the prompt's INT 28h with the new directory; EXIT3.EXE returns 0003; "
          "COMMAND.COM /C runs the batch and the redirection; a missing program fails the launch")
    return 0


if __name__ == "__main__":
    sys.exit(main())
