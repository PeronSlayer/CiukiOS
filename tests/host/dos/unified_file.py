"""H57 unified DOS local IFS host qualification (f3-57). No QEMU or OS image.

By default builds the hash-pinned CiukiDOS fork and CIUKIDF.SYS twice
(determinism) and the pristine patch-0001 kernel; --fork-artifacts replays
matching existing builds. Then boots private FAT16 fixture disks on a
real x86 instruction emulator (libx86emu) with the production DFV2 adapter
and the production live IFS backend (dos_unified_ifs.c) over the production
VFS/FAT: the fork's seven redirector callouts reach native files for C: (and a
read-only D:), critical errors are raised through the kernel's INT 2Fh/1206h,
and the activation barrier runs at the final bind. On success it writes
build/unified-dos/fork-qualified.json, which lets the canonical image builder
install the fork under kernel=unified. Not a VM boot and not hardware evidence.
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


h56 = module("h56_binding", ROOT / "tests/host/dos/unified_binding.py")
fork, unified, dos, conformance = h56.fork, h56.unified, h56.dos, h56.conformance
shell = unified.shell_module()   # fx-batchpause: the CiukiDOS shell fork (FreeCOM 0.85a, patch 0003)
OUT = ROOT / "build/host/dos/h57"
h56.OUT = OUT
QUALIFIED = ROOT / "build/unified-dos/fork-qualified.json"
VM = ["src/kernel/vm/dos_unified.c", "src/kernel/vm/dos_unified_ifs.c", "src/kernel/vm/dos_file.c",
      "src/kernel/vm/dos_file_volume.c"]
failures = h56.failures
check = h56.check
IFS_FAILURE_RECORD = re.compile(r"^H61 IFS end failed n=(\d+) fn=((?:11|71)[0-9a-f]{2}) error=(\d+) name=(.*)$", re.M)


def compile_ifs():
    cpu = OUT / "unified_ifs_cpu"
    disk = OUT / "durability_disk.o"
    subprocess.run(["clang", *h56.CFLAGS, "-DH57_DOSPERF", "-ffunction-sections", "-fdata-sections",
                    "-include", "tests/host/dos/durability_cpu_shim.h", "-c",
                    "src/kernel/vm/dosvm_disk.c", "-o", str(disk)], cwd=ROOT, check=True)
    subprocess.run(["clang", *h56.CFLAGS, "-DH57_IFS", "-DH57_DOSPERF", "-pthread",
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-Wl,--wrap=proc_notify", "-Wl,--wrap=vfs_read,--wrap=vfs_write",
                    "tests/host/dos/unified_cpu_test.c", *VM, *h56.FS,
                    "src/kernel/fs/partition.c", "src/kernel/drivers/blkpart.c",
                    "src/kernel/vm/dos_save.c", "src/kernel/vm/dos_save_store.c",
                    "tests/host/dos/durability_provider.c", str(disk),
                    "src/kernel/lib/fmt.c", "src/kernel/lib/sha256.c", "-lx86emu", "-o", str(cpu)],
                   cwd=ROOT, check=True)
    return cpu


def builds(artifacts=None):
    a, b = (artifacts, artifacts.parent / "fork-b") if artifacts else (OUT / "fork-a", OUT / "fork-b")
    pristine_dir = artifacts.parent / "pristine" if artifacts else OUT / "pristine"
    if artifacts:
        # Amendment 3: replay the lead's matching builds when Watcom cannot
        # execute here. Keep both determinism records and the pristine control;
        # never write to these externally supplied artifact directories.
        expected = {n: fork.sha(data) for n, data in fork.fork_sources().items()}
        _, manifest, patch, _ = fork.manifest()
        first, second = (json.loads((p / "build.json").read_text()) for p in (a, b))
        for path, record in ((a, first), (b, second)):
            if (record["status"] != "ok" or record["source_hashes"] != expected or
                    record["fork_manifest_sha256"] != fork.sha(manifest) or
                    record["patch_0002_sha256"] != fork.sha(patch) or record["identity"] != fork.IDENTITY):
                raise ValueError("H57 cached fork does not match current pinned sources")
            for name, key in (("KERNEL.SYS", "kernel_sha256"), ("CIUKIDF.SYS", "driver_sha256")):
                if fork.sha((path / name).read_bytes()) != record[key]:
                    raise ValueError("H57 cached fork binary hash mismatch: " + name)
        if first["root"] == second["root"] or first["input_mtime"] == second["input_mtime"]:
            raise ValueError("H57 cached fork needs distinct build roots and input mtimes")
        pristine = json.loads((pristine_dir / "build.json").read_text())
        inputs, raw, _ = unified.reproducible_inputs()
        expected = {n: unified.sha(data) for n, data in unified.patched_sources(unified.sources()).items()}
        if (pristine["status"] != "ok" or pristine["source_hashes"] != expected or
                pristine["build_inputs"] != inputs or pristine["build_manifest_sha256"] != unified.sha(raw) or
                pristine["modification"] != unified.MODIFICATION or
                unified.sha((pristine_dir / "KERNEL.SYS").read_bytes()) != pristine["kernel_sha256"]):
            raise ValueError("H57 cached pristine control does not match pinned sources/binary")
        # The installer accepts only this worktree's build paths. Adopt just
        # the checked DOS binaries/records here, retaining the original record
        # digest and build root as provenance. No source trees or disks copied.
        for source, record, names in ((a, first, ("KERNEL.SYS", "CIUKIDF.SYS")),
                                      (b, second, ("KERNEL.SYS", "CIUKIDF.SYS")),
                                      (pristine_dir, pristine, ("KERNEL.SYS",))):
            target = OUT / source.name
            target.mkdir(parents=True, exist_ok=True)
            for name in names:
                shutil.copyfile(source / name, target / name)
            record = dict(record, root=str(target), artifact_origin=dict(
                root=record["root"], record_sha256=unified.sha((source / "build.json").read_bytes())))
            (target / "build.json").write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
        # fx-batchpause: the shell fork's two builds beside them (shell-a,
        # shell-b), adopted the same way: checked against the tracked fork
        # below (shell.qualified), binaries and records only.
        for name in ("shell-a", "shell-b"):
            source, target = artifacts.parent / name, OUT / name
            record = json.loads((source / "build.json").read_text())
            target.mkdir(parents=True, exist_ok=True)
            for _, binary in shell.LANGUAGES:
                shutil.copyfile(source / binary, target / binary)
            record = dict(record, root=str(target), artifact_origin=dict(
                root=record["root"], record_sha256=unified.sha((source / "build.json").read_bytes())))
            (target / "build.json").write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
        shell_first, shell_second = (json.loads((OUT / name / "build.json").read_text()) for name in ("shell-a", "shell-b"))
        print(f"H57 cached artifacts: {artifacts}; pinned sources/binaries verified, original build evidence retained", flush=True)
        a, b, pristine_dir = OUT / a.name, OUT / b.name, OUT / pristine_dir.name
    else:
        first = fork.build_fork(a, mtime=946684800)
        second = fork.build_fork(b, mtime=1609459200)
        shell_first = shell.build_shell(OUT / "shell-a", mtime=946684800)
        shell_second = shell.build_shell(OUT / "shell-b", mtime=1609459200)
        pristine = None
    for record in (first, second):
        if record["status"] != "ok":
            raise SystemExit("H57 fork build blocked: " + record.get("error", "?"))
    keys = ("kernel_sha256", "driver_sha256", "source_hashes", "linked_objects", "fork_manifest_sha256",
            "patch_0002_sha256", "identity")
    check(all(first[k] == second[k] for k in keys) and
          (a / "KERNEL.SYS").read_bytes() == (b / "KERNEL.SYS").read_bytes() and
          (a / "CIUKIDF.SYS").read_bytes() == (b / "CIUKIDF.SYS").read_bytes(),
          "fork build is not byte-identical across roots and input mtimes")
    print(f"H57 fork: kernel {first['kernel_sha256']} {first['kernel_size']} bytes, CIUKIDF.SYS "
          f"{first['driver_sha256']} {first['driver_size']} bytes; identical across two roots/mtimes", flush=True)
    for record in (shell_first, shell_second):
        if record["status"] != "ok":
            raise SystemExit("H57 shell fork build blocked: " + record.get("error", "?"))
    try:
        shells = shell.qualified(shell_first, shell_second)
    except ValueError as error:
        shells = {}
        check(False, f"shell fork build is not byte-identical across roots and input mtimes: {error}")
    for language, blob in sorted(shells.items()):
        print(f"H57 shell fork: {language} {unified.sha(blob)} {len(blob)} bytes [{shell.IDENTITY}]; "
              "identical across two roots/mtimes", flush=True)
    if pristine is None:
        pristine = unified.build(pristine_dir, mtime=946684800)
    if pristine["status"] != "ok":
        raise SystemExit("H57 pristine build blocked: " + pristine.get("error", "?"))
    if not artifacts:
        shutil.rmtree(b / "source")                 # build.json stays for the record
        for language, _ in shell.LANGUAGES:
            shutil.rmtree(OUT / "shell-b" / ("source-" + language))
    return a, b, pristine_dir


def d_volume(name="d.vol"):
    boot, _ = conformance.installed_boot(h56.release_folder())
    path = OUT / name
    dos.write_fat16(path, bytes(boot), b"", {"/RO.TXT": b"HELLO WORLD"}, label="CIUKIRO", sectors=65536,
                    directories=("MEDIA", "MEDIA/DOOM"))
    return path


def lfn_regression(cpu, kernel, driver):
    """Independent COM; no installer/archive input, production IFS and FAT."""
    probe = h56.assemble(ROOT / "tests/host/dos/h57/lfn.asm", OUT / "programs/LFN.COM")
    dvol = d_volume("lfn-d.vol")
    try:
        run = boot(cpu, "lfn", kernel, "LFN.COM", {"/CIUKIDF.SYS": driver, "/LFN.COM": probe},
                   args=("--d=" + str(dvol), "--trace-ints"))
        check(passed(run, "lfn") and run.field("CPU")["stop"] == "0", "lfn: " + run.e9[-1000:])
        check(passed(run, "device-paths-exec"), "lfn: device paths, FCB and EXEC regression")
        check(field(run, "IO")["int13_after"] == "0", "lfn: no guest sectors after IFS activation")
        released(run, "lfn")
        print("H57 LFN: mixed-case create/ordinary I/O/dup/find/aliases/truename/rename/delete, D: and FILETIME", flush=True)
    finally:
        dvol.unlink(missing_ok=True)


DOSLONGPATH_PARTS = ("dlp-owner", "dlp-cds", "dlp-exec", "dlp-lfn260", "dlp-cwd255", "dlp-dvol", "dlp-ocds",
                     "doslongpath")
# Addendum 1: the owner's depth on the gated D: host view, in 8.3 names the
# FAT builder accepts (CIUKIU_1 for CIUKIU~1): a 65-character directory.
DOSLONGPATH_D = "CIUKIOS/USERS/CIUKIU_1/DOCUME_1/RETROR_1/RETROR_1/GAMES/DUKE3D"


def doslongpath_d_volume(probe):
    boot, _ = conformance.installed_boot(h56.release_folder())
    path = OUT / "doslongpath-d.vol"
    parts = DOSLONGPATH_D.split("/")
    dos.write_fat16(path, bytes(boot), b"", {f"/{DOSLONGPATH_D}/DUKE3D.GRP": b"KenSilverman\r\nH57",
                                              f"/{DOSLONGPATH_D}/DUKE3D.EXE": probe},
                    label="CIUKIRO", sectors=65536,
                    directories=tuple("/".join(parts[:i]) for i in range(1, len(parts) + 1)))
    return path


def doslongpath_regression(cpu, kernel, driver, first=0):
    """fx-doslongpath: the owner's deep long-name folder (Duke Nukem 3D,
    DOS/4GW error 1007) and the 64/66/67/80/81/127/128/259/260 boundaries
    (dlp-ocds, round 2: the owner's folder names at the 66-character CDS)
    on the fork kernel and the live IFS (tests/host/dos/h57/doslongpath.asm).
    Before the fix 7160h CL=01h refused the 76-character short program path
    (dlp-owner), an 81-character program name overran its environment block
    (dlp-exec) and 71xxh capped short results at 67 bytes (dlp-lfn260).
    first > 0 starts at that part (the probe's command tail), so each part is
    evidence on its own (--doslongpath-part=N)."""
    probe = h56.assemble(ROOT / "tests/host/dos/h57/doslongpath.asm", OUT / "programs/DLP.COM")
    dvol = doslongpath_d_volume(probe.read_bytes() if isinstance(probe, Path) else probe)
    try:
        run = boot(cpu, "doslongpath", kernel, "DLP.COM" + (f" {first}" if first else ""),
                   {"/CIUKIDF.SYS": driver, "/DLP.COM": probe}, args=("--d=" + str(dvol), "--trace-ints"))
    finally:
        dvol.unlink(missing_ok=True)
    for part in DOSLONGPATH_PARTS[first:-1] + DOSLONGPATH_PARTS[-1:]:
        check(passed(run, part), f"doslongpath: {part}: " + run.e9[-600:])
    check(run.field("CPU")["stop"] == "0", "doslongpath: guest verdict")
    check(field(run, "IO")["int13_after"] == "0", "doslongpath: no guest sectors after IFS activation")
    released(run, "doslongpath")
    print("H57 DOSLONGPATH: owner folder (65/76/77/91), CDS 66/67, EXEC 80/81/127/128, MAX_PATH 259/260, "
          "255-character current directory, relative opens and EXEC from a 65-character D: directory, "
          "owner's folders at the CDS 66/67/128/259/260", flush=True)


def cp850_regression(cpu, kernel, driver):
    probe = h56.assemble(ROOT / "tests/host/dos/h57/cp850.asm", OUT / "programs/CP850.COM")
    run = boot(cpu, "cp850", kernel, "CP850.COM", {"/CIUKIDF.SYS": driver, "/CP850.COM": probe},
               args=("--italian", "--trace-ints"))
    check(passed(run, "cp850") and run.field("CPU")["stop"] == "0", "cp850: " + run.e9[-1000:])
    check(field(run, "IO")["int13_after"] == "0", "cp850: no guest sectors after IFS activation")
    released(run, "cp850")
    print("H57 CP850: Italian DFV2 bind, 6601/3800/6501/6503/6520/6523 and ordinary create/LFN find", flush=True)


def boot(cpu, name, kernel, shell, files, device=b"DEVICE=C:\\CIUKIDF.SYS\r\n", args=(), directories=(),
         lastdrive=b"Z", expect_exit=0):
    config = (b"DOS=LOW\r\nFILES=40\r\nBUFFERS=10\r\nLASTDRIVE=" + lastdrive + b"\r\n" + device +
              b"SHELL=C:\\" + shell.encode() + b"\r\n")
    image = files | {"/KERNEL.SYS": kernel, "/FDCONFIG.SYS": config}
    path = h56.disk(OUT / f"{name}.img", image, directories)
    log = OUT / f"{name}.log"
    try:
        with log.open("w") as stream:
            result = subprocess.run([str(cpu), str(path), *args], cwd=ROOT, stdout=stream,
                                    stderr=subprocess.STDOUT, timeout=900)
    finally:
        path.unlink(missing_ok=True)
    run = h56.Boot(log.read_text())
    run.returncode = result.returncode
    cpu_line = run.field("CPU")
    print(f"H57 boot {name}: exit={result.returncode} instructions={cpu_line['instructions']} "
          f"stop={cpu_line['stop']} failure={cpu_line['failure']}", flush=True)
    check(result.returncode == expect_exit, f"{name}: harness exit {result.returncode}")
    return run


def field(run, tag):
    match = re.search(rf"^H57 {tag} (.*)$", run.text, re.M)
    if not match:
        raise AssertionError("missing H57 " + tag)
    return dict(item.split("=", 1) for item in match.group(1).split() if "=" in item)


def passed(run, test):
    return re.search(rf"^H57 {re.escape(test)} PASS$", run.e9, re.M) is not None


H57_TESTS = ("classify", "local-drive-queries", "local-drive-controls", "serial-output-buffer", "deice-drive-sequence", "files", "dup", "find", "attr", "rename", "dirs", "space", "lock", "extopen", "time",
             "fcb-close-metadata", "readonly-d", "absolute-sectors", "critical-retry", "critical-fail", "nocrit",
             "critical-abort", "after-abort")


def production_vm(installed, identity):
    """f3-61: the production VM path the H57 CPU harness bypasses. The real
    dosvm/BIOS/DPMI/dos_file_vm.c code on libx86emu (tests/host/dosvm_guest.c,
    the H50 hook CPU build) boots the kernel=unified base the canonical builder
    makes (MBR, FAT16 at LBA 63, .SHA sidecar) exactly as /Programs/dosbox
    creates it: config.kernel=2 with the v1 bridge disabled. Before f3-61 the
    DFV2 gates were refused with the v1 bridge, CIUKIDF.SYS found no host and
    the fork ran unbound on its local FAT (T23 image b453bc92); once served,
    the native mount took LBA 0 (the MBR) as the FAT volume. Also the
    freedos-1.3 base, which must stay unbound."""
    hook = module("h61_hook_cpu", ROOT / "tests/host/dos/hook_cpu.py")
    hook.prepare()
    cpu = OUT / "dosvm_vm_cpu"
    subprocess.run(["clang", "-DFS_HOST", "-DCIUKI_DOSVM_FILE_CPU", "-D_POSIX_C_SOURCE=200809L", "-std=c17", "-O1", "-g",
                    "-Wall", "-Wextra", "-Werror", "-Wno-pointer-to-int-cast", "-fsanitize=address,undefined", "-pthread",
                    "-Isrc/kernel/include", "-Ibuild/host", "tests/host/dosvm_guest.c", "tests/host/dosvm_guest_cpu.c",
                    "src/kernel/lib/fmt.c", "src/kernel/lib/sha256.c", "src/kernel/vm/virtual_vga.c",
                    "src/kernel/vm/virtual_vga_bios.c", "src/kernel/vm/vga_x86.c", "src/kernel/vm/vga_presenter.c",
                    *h56.FS, "src/kernel/fs/partition.c", "src/kernel/drivers/blkpart.c", *VM, "-lx86emu", "-o", str(cpu)],
                   cwd=ROOT, check=True)
    ready = dos.assemble("src/probes/doscompat/dosready.asm", OUT / "programs/DOSREADY.COM")
    folder = h56.release_folder()
    ref = unified.reference_module()
    pristine, pristine_identity = ref.reference_files(folder)
    results = {}
    for name, guest in (("UNIFIED", (installed, identity)), ("FREEDOS", (pristine, pristine_identity))):
        image = OUT / "h61" / name / f"{name}.IMG"
        image.parent.mkdir(parents=True, exist_ok=True)
        ref.build_reference(image, {"/DOSREADY.COM": ready}, ("D48",), None, folder, guest=guest)
        check(image.read_bytes()[510:512] == b"\x55\xaa" and image.read_bytes()[0x1c6:0x1ca] == (63).to_bytes(4, "little"),
              f"h61 {name}: partitioned base (MBR, FAT16 at LBA 63)")
        variants = [("", {})] if name == "FREEDOS" else [("", {}), ("-unbound", {"GUEST_UNIFIED_UNBOUND": "1"})]
        for suffix, extra in variants:
            env = dict(os.environ, GUEST_KERNEL="unified" if name == "UNIFIED" else "freedos-1.3",
                       ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1", **extra)
            run = subprocess.run([str(cpu), str(image), "shell:TYPE C:\\FDAUTO.BAT", "-",
                                  "shell:TYPE C:\\NOFILE.TXT", "-"], cwd=ROOT, env=env,
                                 capture_output=True, text=True, timeout=600)
            log = run.stdout + run.stderr
            (OUT / f"h61-{name.lower()}{suffix}.log").write_text(log)
            end = re.search(r"^H61 IFS end (.*)$", log, re.M)
            fields = dict(item.split("=", 1) for item in end.group(1).split() if "=" in item) if end else {}
            results[name + suffix] = fields
            check(run.returncode == 0 and "guest runner: PASS" in log, f"h61 {name}{suffix}: production VM boot")
            absent = "CIUKIDF: no DFV2 host; driver not installed" in log
            if name == "FREEDOS":
                check(fields.get("bound") == "0", f"h61 FREEDOS: never bound {fields}")
            elif suffix:
                check(absent and fields.get("bound") == "0", f"h61 UNIFIED unbound replay: pre-f3-61 state {fields}")
            else:
                check("H61 SHELL exec_pending=0 overflow=0 shell_idle=1" in log and
                      all(f"H61 SHELL after TYPE C:\\{name} exec_pending=0 overflow=0 shell_idle=1" in log
                          for name in ("FDAUTO.BAT", "NOFILE.TXT")),
                      "h61 UNIFIED: ready and idle before/after both TYPE commands")
                check(all("  | " + line in log for line in installed["/FDAUTO.BAT"].decode("ascii").splitlines() if line),
                      "h61 UNIFIED: TYPE prints the complete FDAUTO.BAT")
                check(not absent and fields.get("active") == "1" and int(fields.get("owned", "0"), 16) & 4 and
                      fields.get("forged") == "0" and fields.get("critical") == "0" and fields.get("held") == "0" and
                      int(fields.get("reads", "0")) > 0 and fields.get("opens") == fields.get("closes"),
                      f"h61 UNIFIED: DFV2 bound and C: IFS active on the partitioned base {fields}")
                # f3-61c: the failed-request list names what the guest asked for.
                failed = IFS_FAILURE_RECORD.findall(log)
                check(int(fields.get("failed", "0")) >= 1 and
                      len(failed) == min(int(fields.get("failed", "0")), 8) and
                      any(name == "NOFILE.TXT" and error in ("2", "18") for _, _, error, name in failed),
                      f"h61 UNIFIED: failed requests listed by function and name {failed}")
                results["UNIFIED-failed"] = failed
    print(f"H61 production VM: unified base IFS active={results.get('UNIFIED', {}).get('active')} "
          f"owned={results.get('UNIFIED', {}).get('owned')} reads={results.get('UNIFIED', {}).get('reads')}; "
          f"unbound replay bound={results.get('UNIFIED-unbound', {}).get('bound')}; "
          f"freedos-1.3 bound={results.get('FREEDOS', {}).get('bound')}; failed requests "
          f"{['%s:%s:%s' % (fn, error, name) for _, fn, error, name in results.get('UNIFIED-failed', [])]}", flush=True)


def cdslash(installed, identity):
    """fx-cdslash on the production VM path (the dosvm_guest build of
    production_vm): Jazz Jackrabbit's SETUP.EXE sequence. The shell changes
    to C:\\SUB, CDSLASH.COM (tests/host/dos/h57/cdslash.asm) calls 3Bh with
    "C:\\SUB\\" and the related entry points and leaves that directory set,
    then the shell runs HELLO.COM by its relative name and CD prints the
    current directory. Before the fix the probe failed at check 2 (47h
    returned "SUB\\"), the prompt read C:\\SUB\\> and HELLO.COM was not found."""
    cpu = OUT / "dosvm_vm_cpu"
    probe = dos.assemble("tests/host/dos/h57/cdslash.asm", OUT / "programs/CDSLASH.COM")
    ready = dos.assemble("src/probes/doscompat/dosready.asm", OUT / "programs/DOSREADY.COM")
    hello = bytes.fromhex("ba0c01b409cd21b8004ccd21") + b"HELLO FROM SUB\r\n$"   # mov dx,10Ch; ah=9; 4Ch
    folder = h56.release_folder()
    ref = unified.reference_module()
    image = OUT / "cdslash" / "CDSLASH.IMG"
    image.parent.mkdir(parents=True, exist_ok=True)
    ref.build_reference(image, {"/DOSREADY.COM": ready, "/SUB/CDSLASH.COM": probe, "/SUB/HELLO.COM": hello},
                        ("D48", "SUB"), None, folder, guest=(installed, identity))
    env = dict(os.environ, GUEST_KERNEL="unified", ASAN_OPTIONS="detect_leaks=0:halt_on_error=1",
               UBSAN_OPTIONS="halt_on_error=1")
    run = subprocess.run([str(cpu), str(image), "shell:CD \\SUB", "-", "shell:CDSLASH.COM", "-",
                          "shell:HELLO.COM", "-", "shell:CD", "-"], cwd=ROOT, env=env,
                         capture_output=True, text=True, timeout=600)
    log = run.stdout + run.stderr
    (OUT / "cdslash.log").write_text(log)
    screen = [line[4:] for line in log.splitlines() if line.startswith("  | ")]
    verdict = next((line for line in screen if line.startswith("CDSLASH ")), "no verdict")
    check(run.returncode == 0 and "guest runner: PASS" in log, "cdslash: production VM run")
    check(verdict == "CDSLASH PASS", f"cdslash: 3Bh/47h/60h/7160h/7147h/3Dh/713Bh checks: {verdict}")
    check("HELLO FROM SUB" in screen and "C:\\SUB>HELLO.COM" in screen,
          "cdslash: the relative command after the trailing-separator CHDIR runs from C:\\SUB")
    check("C:\\SUB>CD" in screen and screen[screen.index("C:\\SUB>CD") + 1:].count("C:\\SUB") >= 1 and
          not any("C:\\SUB\\" in line for line in screen),
          "cdslash: CD prints C:\\SUB and no prompt or path keeps the trailing separator")
    ran = "ran" if "HELLO FROM SUB" in screen else "failed"
    prompts = sorted({line.split(">", 1)[0] + ">" for line in screen if line.startswith("C:\\SUB") and ">" in line})
    print(f"H57 cdslash: {verdict}; relative exec {ran}; prompts {prompts}", flush=True)
    image.unlink(missing_ok=True)
    image.with_suffix(".SHA").unlink(missing_ok=True)


DLP_LONG = r"C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\DUKE3D"
DLP_SHORT = r"C:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3D"


def doslongpath_shell(installed, identity, label="doslongpath-shell"):
    """fx-doslongpath on the production VM path with the CiukiDOS shell
    (FreeCOM 0.85a fork): the owner's sequence. DLP.COM M makes the deep
    long-name tree and DUKE3D.EXE (tests/host/dos/h57/doslongpath.asm); the
    shell changes to the 65-character 8.3 directory as /Programs/dosbox types
    it, its prompt ($P$G) shows the whole 77-character long directory, the
    76-character 8.3 program path runs (its child checks the environment's
    program name, 7160h and the MCB chain: exit 25h), CD prints the 8.3
    directory and CD by the quoted long path works. Before the fix the prompt
    printed 66 characters and garbage (the 7147h result overflowed FreeCOM's
    66-byte buffer) and the child's 7160h CL=01h failed."""
    cpu = OUT / "dosvm_vm_cpu"
    probe = h56.assemble(ROOT / "tests/host/dos/h57/doslongpath.asm", OUT / "programs/DLP.COM")
    ready = dos.assemble("src/probes/doscompat/dosready.asm", OUT / "programs/DOSREADY.COM")
    folder = h56.release_folder()
    ref = unified.reference_module()
    image = OUT / label / "DLPSHELL.IMG"
    image.parent.mkdir(parents=True, exist_ok=True)
    ref.build_reference(image, {"/DOSREADY.COM": ready, "/DLP.COM": probe}, ("D48",), None, folder,
                        guest=(installed, identity))
    env = dict(os.environ, GUEST_KERNEL="unified", ASAN_OPTIONS="detect_leaks=0:halt_on_error=1",
               UBSAN_OPTIONS="halt_on_error=1")
    steps = ("DLP.COM M", "CD " + DLP_SHORT, DLP_SHORT + "\\DUKE3D.EXE @dlp 0",
             "IF ERRORLEVEL 37 IF NOT ERRORLEVEL 38 ECHO DLP CHILD PASS", "CD", "CD \\", f'CD "{DLP_LONG}"', "CD")
    argv = [str(cpu), str(image)]
    for step in steps:
        argv += ["shell:" + step, "-"]
    try:
        run = subprocess.run(argv, cwd=ROOT, env=env, capture_output=True, text=True, timeout=600)
    finally:
        image.unlink(missing_ok=True)
        image.with_suffix(".SHA").unlink(missing_ok=True)
    log = run.stdout + run.stderr
    (OUT / f"{label}.log").write_text(log[-400000:])
    def rows(text):
        """Screen rows of one dump; an 80-column row continues on the next
        (the 80-character long directory wraps the prompt)."""
        lines, joined = [line[4:].rstrip() for line in text.splitlines() if line.startswith("  | ")], []
        for line in lines:
            if joined and len(joined[-1][1]) == 80:
                joined[-1] = (joined[-1][0] + line, line)
            else:
                joined.append((line, line))
        return [whole for whole, _ in joined]
    screen = rows(log)
    final = rows(log.rsplit("H61 SHELL after " + steps[-2], 1)[-1])   # the dump after the last CD
    prompt = DLP_LONG + ">"
    damaged = [line for line in screen if line.startswith(DLP_LONG[:60]) and not line.startswith(prompt) and line != DLP_LONG]
    check(run.returncode == 0 and "guest runner: PASS" in log, f"{label}: production VM run")
    check("DLP TREE READY" in screen, f"{label}: the owner's tree and DUKE3D.EXE were made")
    check(any(line.startswith(prompt + DLP_SHORT[:2]) for line in screen) and not damaged,
          f"{label}: the prompt shows the whole long directory, nothing damaged: {damaged[:2]}")
    check("DLP CHILD PASS" in screen,
          f"{label}: the 76-character program found its name, 7160h CL=01h/02h and the MCB chain (exit 25h)")
    # FreeCOM 0.85a's CD prints the 8.3 directory (cwd() -> dfnpath()), its
    # $P the long one (7147h): upstream behaviour, unchanged.
    check(final.count(DLP_SHORT) >= 2, f"{label}: CD prints the 8.3 directory, also after CD by the quoted long path")
    check(all(f"H61 SHELL after {step} exec_pending=0 overflow=0 shell_idle=1" in log for step in steps),
          f"{label}: the shell is ready and idle after every command")
    print(f"H57 {label}: prompt {'whole' if not damaged else 'damaged'}; child "
          f"{'25h' if 'DLP CHILD PASS' in screen else 'failed'}; CD lines {final.count(DLP_SHORT)}", flush=True)


def released(run, name):
    destroy = field(run, "DESTROY")
    check(destroy["held"] == "0" and destroy["mounted"] == "0" and destroy["active"] == "0",
          f"{name}: native state after VM stop {destroy}")


def growing_file_tests(cpu, kernel, driver):
    for name, action in (("space", space_tests), ("notifications", notification_tests), ("progress", progress_tests)):
        independent_group(name, lambda action=action: action(cpu, kernel, driver))
    cases = ((4, 2048, False), (4, 32768, False)) if "--reproduce" in sys.argv else (
        (12, 512, False), (12, 2048, False), (12, 32768, False),
        (12, 512, True), (12, 32768, True))
    for mib, chunk, cut in cases:
        program = OUT / f"programs/GROW{chunk}.COM"
        program.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["nasm", "-f", "bin", f"-DCHUNK={chunk}", f"-DTOTAL={mib * 1024 * 1024}",
                        "tests/host/dos/h57/growing.asm", "-o", str(program)], cwd=ROOT, check=True)
        run = boot(cpu, f"growing-{chunk}-{'cut' if cut else 'close'}", kernel, "GROW.COM",
                   {"/GROW.COM": program.read_bytes(), "/CIUKIDF.SYS": driver},
                   args=("--dosperf-cut" if cut else "--dosperf",))
        check(run.field("CPU")["stop"] == "0", f"growing-{chunk}: no error/short write")
        check("FAT=consistent crosslinks=0 lost_clusters=0 data=verified" in run.text,
              f"growing-{chunk}: replay/census/data")
        check("err=-205" not in run.text, f"growing-{chunk}: no deadline failure")
        print("\n".join(line for line in run.text.splitlines() if line.startswith("H57 DOSPERF")), flush=True)


def space_tests(cpu, kernel, driver):
    # FreeCOM COPY's omitted seek/zero-write/rewind preallocation sequence.
    # The same workload also reaches actual outer exhaustion and retries the
    # immutable batch after the fixture owner frees disk space.
    for exhaust, replace in ((False, False), (False, True), (True, False)):
        program = OUT / "programs/SPACE.COM"
        program.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["nasm", "-f", "bin", "-DCHUNK=61440", "-DTOTAL=62914560", "-DPREALLOC",
                        *(["-DREPLACE"] if replace else []),
                        "tests/host/dos/h57/growing.asm", "-o", str(program)], cwd=ROOT, check=True)
        files = {"/GROW.COM": program.read_bytes(), "/CIUKIDF.SYS": driver}
        if replace:
            files["/GROW.DAT"] = b"\xa5" * 32768
        run = boot(cpu, "space-exhaust" if exhaust else "space-replace" if replace else "space-copy", kernel, "GROW.COM",
                   files,
                   args=("--dosperf-exhaust" if exhaust else "--dosperf-space",))
        if exhaust:
            check("exhaustion=ENOSPC freed_reservation=retry committed=1 full_cleared=1" in run.text,
                  "space: real outer exhaustion and same-session retry after freeing space")
        else:
            check(run.field("CPU")["stop"] == "0" and
                  "replay_size=62914560 live_size=62914560" in run.text and
                  "FAT=consistent crosslinks=0 lost_clusters=0 data=verified" in run.text,
                  f"space: 60 MiB preallocated COPY {'replacing existing destination' if replace else 'creating destination'}, "
                  "20+ hard-cap drains, amplification and replay")
        print("\n".join(line for line in run.text.splitlines()
                        if line.startswith(("H57 SPACE", "H57 DOSPERF", "H57 CAPACITY"))), flush=True)


def progress_tests(cpu, kernel, driver):
    program = OUT / "programs/PROGRESS.COM"
    program.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["nasm", "-f", "bin", "-DCHUNK=32768", "-DTOTAL=12582912",
                    "tests/host/dos/h57/growing.asm", "-o", str(program)], cwd=ROOT, check=True)
    for stalled in (False, True):
        run = boot(cpu, "progress-stalled" if stalled else "progress-slow", kernel, "GROW.COM",
                   {"/GROW.COM": program.read_bytes(), "/CIUKIDF.SYS": driver},
                   args=("--dosperf-stall" if stalled else "--dosperf-slow",))
        if stalled:
            # fx-dosvm-beta1: a 30 s storage stall is slowness; the write waits.
            check(run.field("CPU")["stop"] == "0" and "stalled_ms=30000 replayed=" in run.text and
                  "INT24=0 no_short_write=1 result=complete" in run.text and
                  "replay_size=12582912 live_size=12582912" in run.text and
                  "FAT=consistent crosslinks=0 lost_clusters=0 data=verified" in run.text,
                  "progress: 30 s storage stall waits, no INT24, 12 MiB COPY completes with replay/data")
        else:
            check(run.field("CPU")["stop"] == "0" and "result=complete" in run.text and
                  "replay_size=12582912 live_size=12582912" in run.text and
                  "FAT=consistent crosslinks=0 lost_clusters=0 data=verified" in run.text,
                  "progress: 12 MiB COPY, six-second commits, calls over 30 s, replay/data")
        print("\n".join(line for line in run.text.splitlines()
                        if line.startswith(("H57 PROGRESS", "H57 COMMIT", "[dosvm] lazy-run"))), flush=True)


def notification_tests(cpu, kernel, driver):
    # Same 6 MiB open-file workload and production capacity wait on two
    # tasks. No PIT is delivered; only proc_notify can dispatch the worker.
    for chunk in (2048, 32768):
        program = OUT / f"programs/NOTIFY{chunk}.COM"
        program.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["nasm", "-f", "bin", f"-DCHUNK={chunk}", "-DTOTAL=6291456",
                        "tests/host/dos/h57/growing.asm", "-o", str(program)], cwd=ROOT, check=True)
        for kick in (False, True):
            run = boot(cpu, f"notify-{chunk}-{'kick' if kick else 'no-kick'}", kernel, "GROW.COM",
                       {"/GROW.COM": program.read_bytes(), "/CIUKIDF.SYS": driver},
                       args=("--dosperf-notify" if kick else "--dosperf-no-kick",))
            check(run.field("CPU")["stop"] == "0", f"notify-{chunk}: complete")
            if kick:
                check("replay_size=6291456 live_size=6291456" in run.text and
                      "FAT=consistent crosslinks=0 lost_clusters=0 data=verified" in run.text,
                      f"notify-{chunk}: full file/replay/census/data")
                check("err=-205" not in run.text, f"notify-{chunk}: no timeout")
            else:
                check("fallback=writer-drain assertions=complete" in run.text and
                      "replay_size=6291456 live_size=6291456" in run.text,
                      f"notify-{chunk}: writer drains without supervisor service")
            check("PIT_ticks=0" in run.text, f"notify-{chunk}: no PIT while waiting")
            print("\n".join(line for line in run.text.splitlines()
                            if line.startswith(("H57 DOSPERF", "H57 NOTIFY"))), flush=True)
        run = boot(cpu, f"hard-cap-{chunk}", kernel, "GROW.COM",
                   {"/GROW.COM": program.read_bytes(), "/CIUKIDF.SYS": driver}, args=("--dosperf-hard-cap",))
        check(run.field("CPU")["stop"] == "0" and "ownership=released" in run.text and
              "replay_size=6291456 live_size=6291456" in run.text,
              f"hard-cap-{chunk}: mid-transaction capacity rejection unwinds and drains on writer")
        print("\n".join(line for line in run.text.splitlines()
                        if line.startswith(("H57 DOSPERF", "H57 CAPACITY", "H57 TOTAL"))), flush=True)


group_results = []


def independent_group(name, action):
    """Keep independent regressions running after a failed check or harness."""
    before = len(failures)
    try:
        action()
    except (Exception, SystemExit) as error:
        check(False, f"{name}: {type(error).__name__}: {error}")
    added = failures[before:]
    group_results.append((name, added[0] if added else None))
    print(f"H57 GROUP {name}: {'FAIL first=' + added[0] if added else 'PASS'}", flush=True)


def main():
    if "--cp850-fork-build" in sys.argv[1:]:
        replay = module("cp850_cached_fork", ROOT / "tests/host/dos/deice.py")
        kernel, driver = replay.cached_fork(Path(sys.argv[sys.argv.index("--cp850-fork-build") + 1]))
        OUT.mkdir(parents=True, exist_ok=True)
        cp850_regression(compile_ifs(), kernel, driver)
        return 1 if failures else 0
    if "--lfn-fork-build" in sys.argv[1:]:
        # Same source/binary hash validation as the De-ICE supplemental
        # replay. No qualification record is published by this mode.
        replay = module("lfn_cached_fork", ROOT / "tests/host/dos/deice.py")
        kernel, driver = replay.cached_fork(Path(sys.argv[sys.argv.index("--lfn-fork-build") + 1]))
        OUT.mkdir(parents=True, exist_ok=True)
        lfn_regression(compile_ifs(), kernel, driver)
        return 1 if failures else 0
    if "--doslongpath-fork-build" in sys.argv[1:]:
        # fx-doslongpath: the same cached-fork validation as --lfn-fork-build.
        replay = module("doslongpath_cached_fork", ROOT / "tests/host/dos/deice.py")
        kernel, driver = replay.cached_fork(Path(sys.argv[sys.argv.index("--doslongpath-fork-build") + 1]))
        OUT.mkdir(parents=True, exist_ok=True)
        first = next((int(a.split("=", 1)[1]) for a in sys.argv if a.startswith("--doslongpath-part=")), 0)
        doslongpath_regression(compile_ifs(), kernel, driver, first)
        return 1 if failures else 0
    if "--dosperf-only" in sys.argv[1:]:
        artifact_arg = next((a.split("=", 1)[1] for a in sys.argv if a.startswith("--fork-artifacts=")), None)
        artifacts = Path(artifact_arg) if artifact_arg else OUT / "fork-a"
        record = json.loads((artifacts / "build.json").read_text())
        expected = {name: fork.sha(data) for name, data in fork.fork_sources().items()}
        if record["status"] != "ok" or record["source_hashes"] != expected:
            raise SystemExit("H57 DOSPERF: fork artifacts do not match current pinned sources")
        for name, key in (("KERNEL.SYS", "kernel_sha256"), ("CIUKIDF.SYS", "driver_sha256")):
            if fork.sha((artifacts / name).read_bytes()) != record[key]:
                raise SystemExit("H57 DOSPERF: artifact hash mismatch: " + name)
        cpu = compile_ifs()
        tests = space_tests if "--space-only" in sys.argv else growing_file_tests
        tests(cpu, (artifacts / "KERNEL.SYS").read_bytes(),
              (artifacts / "CIUKIDF.SYS").read_bytes())
        return 1 if failures else 0
    if not Path("/usr/include/x86emu.h").exists():
        print("H57: unavailable (libx86emu development headers missing)")
        return 1
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    QUALIFIED.unlink(missing_ok=True)
    artifact_arg = next((a.split("=", 1)[1] for a in sys.argv if a.startswith("--fork-artifacts=")), None)
    fork_a, fork_b, pristine_dir = builds(Path(artifact_arg).resolve() if artifact_arg else None)
    kernel = (fork_a / "KERNEL.SYS").read_bytes()
    driver = (fork_a / "CIUKIDF.SYS").read_bytes()
    pristine = (pristine_dir / "KERNEL.SYS").read_bytes()
    cpu = compile_ifs()
    dvol = d_volume()
    guest = {f"/{name}": h56.assemble(ROOT / f"tests/host/dos/{source}.asm", OUT / "programs" / name)
             for name, source in (("H57.COM", "h57/h57"), ("H56.COM", "h56/h56"), ("CHILD.COM", "h56/child"),
                                  ("RUNALL.COM", "h56/runall"))}
    files = guest | {"/CIUKIDF.SYS": driver}
    boots = 0
    pakread = module("h57_pakread", ROOT / "tests/host/dos/pakread.py")
    independent_group("pakread", lambda: check(pakread.run(sys.modules[__name__], cpu, kernel, driver), "pakread: high-offset base reads"))
    boots += 5
    independent_group("growing-files", lambda: growing_file_tests(cpu, kernel, driver))

    independent_group("lfn", lambda: lfn_regression(cpu, kernel, driver))
    independent_group("cp850", lambda: cp850_regression(cpu, kernel, driver))
    independent_group("doslongpath", lambda: doslongpath_regression(cpu, kernel, driver))

    def group_ifs():
        nonlocal boots
        # H57-01..05 on the real CPU: the live IFS for C: and a read-only D:.
        run = boot(cpu, "ifs", kernel, "H57.COM F", files, args=("--d=" + str(dvol),))
        boots += 1
        for test in H57_TESTS:
            check(passed(run, test), f"ifs: guest test {test}")
        check("H57 END fails=0000" in run.e9, "ifs: guest failures")
        ifs, io = field(run, "IFS"), field(run, "IO")
        check(ifs["active"] == "1" and ifs["owned"] == "c" and ifs["activations"] == "1" and ifs["refusals"] == "0",
              f"ifs: activation {ifs}")
        check(io["int13_after"] == "0" and int(io["int13_before"]) > 0, f"ifs: guest INT 13h after activation {io}")
        check(ifs["critical"] == "3" and ifs["retries"] == "1" and io["critical_status"] == "3" and
              io["adapter_retries"] == "1" and ifs["forged"] == "0", f"ifs: critical producers {ifs} {io}")
        check(ifs["opens"] == ifs["closes"], f"ifs: every native description closed by DOS {ifs}")
        held = field(run, "HELD")
        check(held["final"] == "1", f"ifs: one retained search (no file) before VM stop {held}")
        native = run.field("NATIVE")
        check(native["bound"] == "1" and native["refused"] == "0", f"ifs: binding {native}")
        released(run, "ifs")

    independent_group("ifs", group_ifs)

    def group_serial_packets():
        nonlocal boots
        # Genuine unowned A: takes K2043's own 69h/IOCTL path. Compare errors,
        # carry, INT 24h count and the complete guarded packet against pristine.
        floppy_serial = {}
        for name, kern, device in (("serial-floppy-pristine", pristine, b""),
                                   ("serial-floppy-ifs", kernel, None)):
            extra = {} if device is None else {"device": device}
            run = boot(cpu, name, kern, "H57.COM P", files, **extra)
            boots += 1
            check(passed(run, "serial-floppy") and "H57 END fails=0000" in run.e9,
                  f"{name}: guest completion")
            floppy_serial[name] = re.findall(r"^H57 SERIAL ([0-9A-F]+)$", run.e9, re.M)
            check(len(floppy_serial[name]) == 2, f"{name}: get/set serial results")
            released(run, name)
        check(floppy_serial["serial-floppy-pristine"] == floppy_serial["serial-floppy-ifs"],
              f"unowned floppy serial results differ: {floppy_serial}")

    independent_group("serial-packets", group_serial_packets)

    def group_deice_regression():
        nonlocal boots
        # Independent replay of the original installers' pathname/drive calls,
        # including the valid-path and missing-parent outcomes. No game media.
        regression = h56.assemble(ROOT / "tests/host/dos/h57/deice.asm", OUT / "programs/DEICESEQ.COM")
        run = boot(cpu, "deice-regression", kernel, "DEICESEQ.COM", files | {"/DEICESEQ.COM": regression},
                   args=("--d=" + str(dvol), "--trace-ints"))
        boots += 1
        check(passed(run, "deice-path-sequence") and run.field("CPU")["stop"] == "0", "deice-regression: call sequence")
        check(field(run, "IO")["int13_after"] == "0", "deice-regression: no guest sectors after activation")
        released(run, "deice-regression")

    independent_group("deice-regression", group_deice_regression)

    def group_deice_originals():
        nonlocal boots
        if "--deice" in sys.argv[1:]:
            originals = module("h57_deice", ROOT / "tests/host/dos/deice.py")
            check(originals.run(cpu, kernel, driver), "deice-originals: optional pinned installers")

    independent_group("deice-originals", group_deice_originals)

    def group_descent2():
        nonlocal boots
        descent2 = module("h57_descent2", ROOT / "tests/host/dos/descent2.py")
        check(descent2.regression(cpu, kernel, driver), "descent2: independent buffer regression")
        boots += 1
        if "--descent2" in sys.argv[1:]:
            check(descent2.run(cpu, kernel, driver), "descent2: optional pinned installer")

    independent_group("descent2", group_descent2)

    def group_ifs_h56():
        nonlocal boots
        # The f3-56 guest suite over the live backend (EXEC, TSR, PSP, internals).
        run = boot(cpu, "ifs-h56", kernel, "H56.COM N", files)
        boots += 1
        h56.common_pass(run, "ifs-h56", ("spoof", "exec-after-spoof"))
        check(field(run, "IO")["int13_after"] == "0", "ifs-h56: guest INT 13h after activation")
        released(run, "ifs-h56")

    independent_group("ifs-h56", group_ifs_h56)

    def group_strict_mount():
        nonlocal boots
        # Activation barrier (f3-57 Amendment 1): a refused activation stops the
        # VM at the lifecycle gate with one record, before INSTALL/shell and
        # without a halted guest; /LOCAL keeps the local FAT; a view beyond
        # LASTDRIVE is refused after the mount and unwound.
        run = boot(cpu, "strict-mount", kernel, "H57.COM F", files, args=("--ifs-fail=mount",))
        boots += 1
        check("H56 VMSTOP stopped=1 record=[dosvm] unified_activation_refused reason=native_mount_failed" in run.text and
              "failure=none" in run.text and "system stopped" not in run.con and not run.e9.strip(),
              "strict-mount: VM stopped at the gate with one record")
        ifs, io = field(run, "IFS"), field(run, "IO")
        check(ifs["active"] == "0" and ifs["refusals"] == "1" and io["mounts"] == "0" and
              run.field("GATES")["local"] == "0", f"strict-mount: nothing published {ifs} {io}")
    independent_group("strict-mount", group_strict_mount)

    def group_local_mount():
        nonlocal boots
        run = boot(cpu, "local-mount", kernel, "H57.COM U", files, args=("--ifs-fail=mount",),
                   device=b"DEVICE=C:\\CIUKIDF.SYS /LOCAL\r\n")
        boots += 1
        check("H56 VMSTOP stopped=0" in run.text, "local-mount: /LOCAL does not stop the VM")
        check(passed(run, "local") and "H57 END fails=0000" in run.e9 and
              "CiukiDOS: DFV2 binding refused (error 31); continuing unbound" in run.con, "local-mount: local FAT")
        check(run.field("GATES")["local"] == "0" and field(run, "IFS")["active"] == "0", "local-mount: unbound")
    independent_group("local-mount", group_local_mount)

    def group_lastdrive():
        nonlocal boots
        run = boot(cpu, "lastdrive", kernel, "H57.COM F", files, args=("--d=" + str(dvol), "--ifs-fail=lastdrive"),
                   lastdrive=b"Y")
        boots += 1
        ifs, io = field(run, "IFS"), field(run, "IO")
        check("record=[dosvm] unified_activation_refused reason=owned_drive_beyond_lastdrive" in run.text and
              io["mounts"] == "1" and io["unmounts"] == "1" and ifs["active"] == "0" and
              "system stopped" not in run.con and not run.e9.strip(),
              f"lastdrive: refused after the mount, unwound, VM stopped {ifs} {io}")

    independent_group("lastdrive", group_lastdrive)

    def group_conformance():
        nonlocal boots
        # The unchanged f3-48 basic-fixture battery: pristine kernel (local FAT,
        # no driver) against the fork with the live IFS.
        probes = h56.conformance_probes()
        results = {}
        for name, kern, device in (("battery-pristine", pristine, b""), ("battery-ifs", kernel, None)):
            args = {} if device is None else {"device": device}
            run = boot(cpu, name, kern, "RUNALL.COM", files | probes["files"], directories=probes["directories"], **args)
            boots += 1
            results[name] = dict(re.findall(r"^(D48\d{3}) (PASS|FAIL) [0-9A-F]{4}$", run.e9, re.M))
            check("RUNALL END" in run.e9 and "RUNALL EXECFAIL" not in run.e9 and "RUNALL CDFAIL" not in run.e9,
                  f"{name}: runner")
            check(len(results[name]) == len(probes["tags"]), f"{name}: {len(results[name])} results")
            if device is None:
                check(field(run, "IFS")["active"] == "1" and field(run, "IO")["int13_after"] == "0",
                      f"{name}: live IFS without guest INT 13h")
        differ = sorted(k for k in results["battery-pristine"] if results["battery-pristine"][k] != results["battery-ifs"].get(k))
        check(not differ, f"battery differs on {differ}")
        passed_count = sum(v == "PASS" for v in results["battery-ifs"].values())
        print(f"H57 battery: {len(probes['tags'])} basic f3-48 probes; pristine vs live IFS differences: {differ or 'none'}; "
              f"{passed_count} PASS on the IFS", flush=True)

    independent_group("conformance", group_conformance)

    quakeopen = module("h57_quakeopen", ROOT / "tests/host/dos/quakeopen.py")
    independent_group("quakeopen", lambda: check(quakeopen.run(kernel, driver), "quakeopen: EXEC/DPMI host-stack file calls"))
    if failures:
        print(f"H57 FAIL: {len(failures)} checks failed; first={failures[0]}")
        return 1
    record = dict(first=str(fork_a / "build.json"), second=str(fork_b / "build.json"), cpu_boot="PASS",
                  ifs="PASS", boots=boots, runtime_acceptance="pending-lead-f3-48-qemu-and-t23",
                  shell_first=str(OUT / "shell-a/build.json"), shell_second=str(OUT / "shell-b/build.json"))
    # Image installation (kernel=unified): the guest files the canonical
    # builder installs come only from this record; read them back here.
    # fx-batchpause: a record without the shell fork's two builds, or with one
    # build named twice, installs nothing.
    for tamper in (dict(cpu_boot="FAIL"), dict(ifs=None), dict(second=str(pristine_dir / "build.json")),
                   dict(shell_first=None), dict(shell_second=str(OUT / "shell-a/build.json")),
                   dict(shell_first=str(fork_a / "build.json"))):
        bad = OUT / "tampered.json"
        bad.write_text(json.dumps(record | tamper))
        try:
            unified.fork_guest_files(bad)
            check(False, f"install: tampered qualification accepted {tamper}")
        except (ValueError, KeyError, TypeError):
            pass
        bad.unlink()
    QUALIFIED.parent.mkdir(parents=True, exist_ok=True)
    QUALIFIED.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
    ref = unified.reference_module()
    installed, identity = unified.guest_files()
    config = unified.fork_config(ref)
    check(installed["/KERNEL.SYS"] == kernel and installed["/CIUKIDF.SYS"] == driver and
          installed["/FDCONFIG.SYS"] == config and
          b"DEVICE=C:\\CIUKIDF.SYS\r\nDEVICEHIGH=C:\\CIUKIEMM.SYS\r\nSHELL=" in config and
          identity["kernel"]["personality"] == "ciukidos-fork" and identity["profile"]["ifs"] is True,
          "install: kernel=unified guest files are the qualified fork, driver and CONFIG")
    check(installed["/FDAUTO.BAT"] == unified.fork_auto(ref) and installed["/CIUKIEMM.SYS"] == unified.ems_device(),
          "install: FDAUTO.BAT loads SHARE high, the EMMXXXX0 device is installed")
    english, italian = ((OUT / "shell-a" / name).read_bytes() for _, name in shell.LANGUAGES)
    check(installed["/COMMAND.COM"] == english and installed[unified.ITALIAN_SHELL_PATH] == italian and
          identity["shell"]["personality"] == "ciukidos-shell-fork" and
          identity["shell"]["sha256"] == unified.sha(english) and
          identity["nls"]["italian_shell"]["sha256"] == unified.sha(italian) and
          shell.IDENTITY.encode() in english and shell.IDENTITY.encode() in italian,
          "install: COMMAND.COM and IT\\COMMAND.COM are the qualified CiukiDOS shell fork")
    image = dict(installed, **{"/D48/UNI.JSN": (json.dumps(identity, sort_keys=True, indent=2) + "\n").encode()})
    check(unified.readback(lambda name: image[name], identity, {}), "install: read-back")
    for path in ("/CIUKIDF.SYS", "/CIUKIEMM.SYS", "/COMMAND.COM", unified.ITALIAN_SHELL_PATH):
        good = image[path]
        image[path] = bytes([good[0] ^ 1]) + good[1:]
        try:
            unified.readback(lambda name: image[name], identity, {})
            check(False, f"install: a corrupted {path[1:]} passed read-back")
        except ValueError:
            pass
        image[path] = good
    if failures:
        QUALIFIED.unlink(missing_ok=True)
        print(f"H57 FAIL: {len(failures)} checks failed")
        return 1
    print("H57 install: kernel=unified guest = fork kernel + CIUKIDF.SYS + DEVICE line; tampered records and "
          "a corrupted driver refused", flush=True)
    # Boot the shipped FreeCOM/FDAUTO chain, with no pre-existing TEMP.
    # DOSREADY's EXEC child checks the inherited environment and writes a
    # temporary file which the parent reads and deletes through the live IFS.
    temporary = h56.assemble(ROOT / "tests/host/dos/h57/temp.asm", OUT / "programs/TEMP.COM")
    # img53L: the installed guest has files below folders (/D48, /BIN...):
    # the fixture disk declares every one of them, as build_reference does.
    folders = sorted({"/".join(p.strip("/").split("/")[:i]) for p in installed
                      for i in range(1, p.strip("/").count("/") + 1)}, key=lambda d: (d.count("/"), d))
    run = boot(cpu, "temporary", kernel, "CIUKISH.COM", installed | {"/DOSREADY.COM": temporary},
               args=("--stop-on=H57 temporary PASS",), directories=tuple(folders))
    boots += 1
    check(passed(run, "temporary"), "temporary: FDAUTO/FreeCOM/EXEC TEMP/TMP and private file lifecycle")
    production_vm(installed, identity)
    cdslash(installed, identity)
    doslongpath_shell(installed, identity)
    if failures:
        QUALIFIED.unlink(missing_ok=True)
        print(f"H57 FAIL: {len(failures)} checks failed")
        return 1
    print(f"H57 PASS: {boots} CPU boots (live IFS suite, f3-56 suite on the IFS, strict/LOCAL/LASTDRIVE "
          f"activation refusals, f3-48 basic battery pristine vs IFS); qualification {QUALIFIED.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    exit_status = 1
    try:
        exit_status = main()
    finally:
        failed_groups = [(name, first) for name, first in group_results if first]
        print(f"SUMMARY H57: groups={len(group_results)} failed={len(failed_groups)} checks_failed={len(failures)} exit={exit_status}", flush=True)
        for name, first in failed_groups:
            print(f"FAILED H57 {name}: first={first}", flush=True)

    sys.exit(exit_status)
