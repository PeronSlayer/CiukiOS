"""A launched batch keeps its DOS Box until it has ended (BPAUSE, fx-batchpause).
No QEMU, systemd scope or OS image.

Boots the kernel=unified guest exactly as the canonical builder installs it
(the guest files of tests/host/dos/dos_memory.py: the fork kernel and the
CiukiDOS shell fork, FreeCOM 0.85a with patch 0003) on the production VM code
(tests/host/dosvm_guest.c with libx86emu), in a focused DOS Box window, and
runs each batch below as one armed launch, the way /Programs/dosbox starts a
program: CIUKI_DOSVM_LAUNCH, the command line, Enter. The runner answers
every key wait with one key and prints, per wait, what the DOS Box would read
from STATUS while the VM sleeps there (H61 BWAIT), and every moment the close
condition of a "close on exit" window holds (H61 GATE: PROGRAM_RETURNED and
SHELL_READY).

Windows 98 closes such a window when the command it started has ended
(Resource Kit chapter 25, Close on exit: "after the batch file has
finished"), so PAUSE, CHOICE and a program's own key wait keep it open:

- pause:   PAUSE before the first program and between two programs;
- choice:  CHOICE (a program's key wait through DOS) and IF ERRORLEVEL;
- call:    a CALLed batch with its own PAUSE, then PAUSE in the caller;
- keywait: a batch whose last line is a program that waits for a key (BIOS);
- noprog:  a batch that runs no program at all (ECHO, PAUSE): it ends at the
           prompt with no EXEC record, and is never "did not start";
- silent:  a program whose output is redirected draws nothing; it started
           and returned (the DOS Box's pipe mode), never "did not start";
- unknown: a name the shell does not find is still the failed launch.

The "pause" batch runs once more with the fork's Italian build as the session
shell (the binary an Italian guest starts as C:\\IT\\COMMAND.COM).

Control: the same "pause" batch under the pinned FreeCOM 0.85a release
binary, which announces nothing. The monitor keeps fx-pmwvesa's rule for it
(every announced input wait of the shell is its prompt), so the close
condition holds at the PAUSE after the first program: the defect this
directive removes, and the proof that the result comes from the shell's
announcement and not from the test's batch.

Host replay, not QEMU or hardware evidence. SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/dos/batchpause"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


memory = module("bpause_memory", ROOT / "tests/host/dos/dos_memory.py")
h56, unified = memory.h56, memory.unified
failures = []


def check(condition, message):
    if not condition:
        failures.append(message)
        print("BPAUSE CHECK FAILED: " + message, flush=True)


CRLF = b"\r\n"


def lines(*text):
    return CRLF.join(t.encode() for t in text) + CRLF


BATCHES = {
    "BPPAUSE.BAT": lines("@ECHO OFF", "ECHO BP1 BEGIN", "PAUSE", "BPPROG.COM", "PAUSE", "BPPROG.COM", "ECHO BP1 END"),
    "BPCHOICE.BAT": lines("@ECHO OFF", "BPPROG.COM", "CHOICE Continue", "IF ERRORLEVEL 2 GOTO NO", "ECHO BP2 YES",
                          "BPPROG.COM", "GOTO END", ":NO", "ECHO BP2 NO", ":END", "ECHO BP2 END"),
    "BPCALL.BAT": lines("@ECHO OFF", "BPPROG.COM", "CALL BPSUB.BAT", "ECHO BP3 BACK", "PAUSE", "ECHO BP3 END"),
    "BPSUB.BAT": lines("@ECHO OFF", "ECHO BP3 SUB", "PAUSE", "BPPROG.COM", "ECHO BP3 SUBEND"),
    "BPACC.BAT": lines("@ECHO OFF", "BPSTEP.COM P", "PAUSE", "BPSTEP.COM C"),
    "BPKEY.BAT": lines("@ECHO OFF", "BPPROG.COM", "ECHO BP4 LAST", "BPKEY.COM"),
    "BPNOPROG.BAT": lines("@ECHO OFF", "ECHO BP5 ONLY", "PAUSE", "ECHO BP5 END"),
}
# name: command line, one key per wait, then per wait the facts that must
# hold while the VM sleeps there (the last entry is the prompt).
WAIT = dict(returned="0", ready="0", idle="0", gates="0", said_prompt="0", launch_failed="0")
PROMPT = dict(returned="1", ready="1", idle="1", gates="1", said_prompt="1", screen_prompt="1", launch_failed="0",
              batch="0", exec_pending="0")
CASES = {
    "pause": ("BPPAUSE.BAT", "__", [
        dict(WAIT, batch="1", exec_pending="0", launch_exec="0", launch_ready="1", launch_batch="1"),
        dict(WAIT, batch="1", exec_pending="0", launch_exec="1", returned="1"),
        PROMPT], ("BP1 BEGIN", "BP PROG", "BP1 END")),
    "choice": ("BPCHOICE.BAT", "y", [
        dict(WAIT, batch="1", exec_pending="1", launch_exec="1", launch_ready="1"),
        PROMPT], ("Continue [Y,N]?Y", "BP2 YES", "BP2 END")),
    "call": ("BPCALL.BAT", "__", [
        dict(WAIT, batch="2", exec_pending="0", returned="1"),
        dict(WAIT, batch="1", exec_pending="0", returned="1"),
        PROMPT], ("BP3 SUB", "BP3 SUBEND", "BP3 BACK", "BP3 END")),
    "keywait": ("BPKEY.BAT", "x", [
        dict(WAIT, batch="1", exec_pending="1", launch_exec="1"),
        PROMPT], ("BP4 LAST", "BP KEY?", "BP KEY OK")),
    "noprog": ("BPNOPROG.BAT", "_", [
        dict(WAIT, batch="1", exec_pending="0", launch_exec="0", launch_ready="1", launch_batch="1"),
        dict(PROMPT, launch_exec="0")], ("BP5 ONLY", "BP5 END")),
    "acceptance": ("BPACC.BAT", "_xy", [
        dict(WAIT, batch="1", exec_pending="0", returned="1"),
        dict(WAIT, batch="1", exec_pending="1"),
        dict(WAIT, batch="1", exec_pending="1"),
        PROMPT], ("Choose Y or N:",)),
    "silent": ("BPPROG.COM >NUL", "", [
        dict(PROMPT, launch_exec="1", launch_batch="0")], ()),
    "unknown": ("BPNONE", "", [
        dict(returned="0", ready="1", idle="1", gates="0", said_prompt="1", screen_prompt="1", launch_failed="1",
             launch_exec="0", launch_batch="0", batch="0")], ("Bad command or filename",)),
}


def run(cpu, image, name, command, keys):
    env = dict(os.environ, GUEST_KERNEL="unified", GUEST_NO_X87="1", GUEST_WINDOW="1",
               ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1")
    path = OUT / f"{name}.log"
    with path.open("w") as stream:
        result = subprocess.run([str(cpu), str(image), "shell:CD \\BP", "-", "batch:" + command, keys or "-"],
                                cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT, text=True, timeout=1800)
    return result.returncode, path.read_text()


def waits(log, command):
    records = []
    for match in re.finditer(rf"^H61 BWAIT {re.escape(command)} (.*)$", log, re.M):
        records.append((match.start(), dict(item.split("=", 1) for item in match.group(1).split())))
    return records


def case(cpu, image, name, variant=""):
    command, keys, expected, texts = CASES[name]
    label = name + (f" ({variant} shell)" if variant else "")
    code, log = run(cpu, image, name + ("-" + variant if variant else ""), command, keys)
    seen = waits(log, command)
    gates = [(m.start(), m.group(0)) for m in re.finditer(r"^H61 GATE n=\d+ .*$", log, re.M)]
    totals = re.search(rf"^H61 GATES {re.escape(command)} records=(\d+) idle28=(\d+) idle16=(\d+) announces=(\d+)$",
                       log, re.M)
    launch = re.search(rf"^H61 LAUNCH {re.escape(command)} (.*)$", log, re.M)
    shown = [f"n={w['n']} said_prompt={w['said_prompt']} batch={w['batch']} exec_pending={w['exec_pending']} "
             f"returned={w['returned']} ready={w['ready']} gates={w['gates']} op={w['op']}" for _, w in seen]
    print(f"BPAUSE {label}: exit={code} waits={len(seen)} close-gate records={len(gates)} "
          f"[{totals.group(0)[10:] if totals else 'no totals'}]", flush=True)
    for text in shown:
        print("BPAUSE   " + text, flush=True)
    check(code == 0 and "guest runner: PASS" in log, f"{label}: runner verdict (exit {code})")
    check(len(seen) == len(expected), f"{label}: {len(expected)} waits expected, {len(seen)} seen")
    return log, seen, gates, totals, launch, expected, texts, label


def announcing(cpu, image, name, variant=""):
    log, seen, gates, totals, launch, expected, texts, label = case(cpu, image, name, variant)
    for index, ((_, wait), want) in enumerate(zip(seen, expected), 1):
        wrong = {k: (wait.get(k), v) for k, v in want.items() if wait.get(k) != v}
        check(not wrong, f"{label}: wait {index} (seen, wanted) {wrong}")
        check(wait["aware"] == "1", f"{label}: wait {index}: the shell announced its state")
    for text in texts:
        check(any(text in line for line in log.splitlines() if line.startswith("  | ")),
              f"{label}: the screen shows {text!r}")
    if name == "unknown":
        check(not gates and launch is not None and "exec=0 returned=0 failed=1" in launch.group(1),
              f"{label}: the launch failed at the prompt and nothing returned")
        return
    # The close condition: never before the last wait (the prompt), once there.
    last = seen[-1][0] if seen else 0
    early = [text for at, text in gates if at < (seen[-2][0] if len(seen) > 1 else 0)]
    check(not early, f"{label}: close condition met before the command's last key wait was answered: {early}")
    check(len(gates) == 1 and totals is not None and totals.group(1) == "1" and gates[0][0] < last,
          f"{label}: the close condition is met once, at the prompt after the command ({len(gates)} record(s))")
    check(gates and "op=cd28" in gates[0][1], f"{label}: that moment is the prompt's DOS input wait (INT 28h)")
    check(launch is not None and "returned=1 failed=0 exec_pending=0 shell_idle=1" in launch.group(1),
          f"{label}: the armed command returned with nothing left running")


def silent(cpu, image):
    """The pinned release FreeCOM: no announcement, fx-pmwvesa's rule, and the
    early close at the PAUSE after the first program."""
    log, seen, gates, totals, launch, expected, _, label = case(cpu, image, "pause", "release")
    check(all(w["aware"] == "0" and w["said_prompt"] == "0" for _, w in seen) and totals is not None and
          totals.group(4) == "0", f"{label}: the release shell announces nothing")
    if len(seen) != 3:
        return
    first, second, third = (w for _, w in seen)
    check(first["launch_failed"] == "1" and first["launch_ready"] == "0",
          f"{label}: PAUSE before the first program is reported as a failed launch {first}")
    check(second["returned"] == "1" and second["ready"] == "1" and second["gates"] == "1",
          f"{label}: the close condition holds at the PAUSE after the first program {second}")
    early = [text for at, text in gates if at < seen[1][0]]
    check(len(early) == 1, f"{label}: one close-gate record before that PAUSE was answered ({len(early)})")
    check(third["screen_prompt"] == "1", f"{label}: the batch itself still runs to its prompt")
    # A program that draws nothing: both shells report "returned", not "failed"
    # (the silent shell through its prompt text, the fork at its announcement).
    _, seen, gates, _, launch, _, _, label = case(cpu, image, "silent", "release")
    check(len(seen) == 1 and seen[0][1]["returned"] == "1" and seen[0][1]["ready"] == "1" and
          seen[0][1]["launch_failed"] == "0" and len(gates) == 1,
          f"{label}: a program with redirected output returned, not failed {seen[0][1] if seen else None}")


def main():
    if not Path("/usr/include/x86emu.h").exists():
        print("BPAUSE: unavailable (libx86emu development headers missing)")
        return 1
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    memory.OUT = OUT
    ref = unified.reference_module()
    files, identity = memory.guest(ref)
    shell = unified.shell_module()
    check(shell.IDENTITY.encode() in files["/COMMAND.COM"],
          "the guest's COMMAND.COM is the CiukiDOS shell fork (" + shell.IDENTITY + ")")
    print(f"BPAUSE shell: {unified.sha(files['/COMMAND.COM'])} {len(files['/COMMAND.COM'])} bytes "
          f"[{identity['shell'].get('personality', 'local build')}]", flush=True)
    cpu = memory.compile_cpu()
    folder = h56.release_folder()
    programs = {"/DOSREADY.COM": h56.assemble(ROOT / "src/probes/doscompat/dosready.asm", OUT / "DOSREADY.COM")}
    for name, source in (("BPPROG.COM", "bpprog"), ("CHOICE.COM", "choice"), ("BPKEY.COM", "bpkey")):
        programs["/BP/" + name] = h56.assemble(ROOT / f"tests/host/dos/batchpause/{source}.asm", OUT / name)
    programs["/BP/BPSTEP.COM"] = h56.assemble(
        ROOT / "tests/suites/fixtures/batchpause/bpstep.asm", OUT / "BPSTEP.COM")
    programs.update({"/BP/" + name: data for name, data in BATCHES.items()})
    image = OUT / "img/UNIFIED.IMG"
    image.parent.mkdir(parents=True)
    ref.build_reference(image, programs, ("D48", "BP"), None, folder, guest=(files, identity))
    for name in CASES:
        announcing(cpu, image, name)
    # The fork's Italian build (C:\\IT\\COMMAND.COM of an Italian guest) as the
    # session shell: the same announcements around its translated PAUSE.
    italian = files.get(unified.ITALIAN_SHELL_PATH) or (OUT / "shell/CMD-IT.COM").read_bytes()
    check(shell.IDENTITY.encode() in italian and b"Comando o nome" in italian,
          "the Italian shell is the CiukiDOS shell fork's Italian build")
    localized = OUT / "img-italian/UNIFIED.IMG"
    localized.parent.mkdir(parents=True)
    ref.build_reference(localized, programs, ("D48", "BP"), None, folder,
                        guest=(dict(files, **{"/COMMAND.COM": italian}), identity))
    announcing(cpu, localized, "pause", "italian")
    shutil.rmtree(localized.parent, ignore_errors=True)
    # Control: the same image with the release FreeCOM in place of the fork.
    release, _ = ref.reference_files(folder)
    check(release["/COMMAND.COM"] != files["/COMMAND.COM"], "control: the release shell differs from the qualified fork")
    control = OUT / "img-release/UNIFIED.IMG"
    control.parent.mkdir(parents=True)
    ref.build_reference(control, programs, ("D48", "BP"), None, folder,
                        guest=(dict(files, **{"/COMMAND.COM": release["/COMMAND.COM"]}), identity))
    silent(cpu, control)
    shutil.rmtree(image.parent, ignore_errors=True)
    shutil.rmtree(control.parent, ignore_errors=True)
    if failures:
        print(f"BPAUSE FAIL: {len(failures)} checks failed; first={failures[0]}")
        return 1
    print("BPAUSE PASS: PAUSE, CHOICE, a CALLed batch, a program's key wait and a batch without a program keep the "
          "close condition off until the shell's announced prompt; an unknown name is the failed launch; the "
          "release shell (no announcement) closes at the first PAUSE after a program")
    return 0


if __name__ == "__main__":
    status = 1
    try:
        status = main()
    finally:
        print(f"SUMMARY BPAUSE: checks_failed={len(failures)} exit={status}", flush=True)
    sys.exit(status)
