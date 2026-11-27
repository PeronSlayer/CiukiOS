# Shared generated host fixtures; no kernel/image build.
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import subprocess
import sys
root, out = map(Path, sys.argv[1:])
source = (root / "src/kernel/core/vmm.c").read_text()
aspace = source.split("/* ---- user address spaces ---- */", 1)[1]
# F0-44: charge actual production teardown PTE/PDE visits, including holes.
aspace = aspace.replace("uint32_t old = pt[j];", "AS_AUDIT_CHARGE(1000); uint32_t old = pt[j];")
aspace = aspace.replace("if (pd[i] & PTE_P) {", "AS_AUDIT_CHARGE(1000); if (pd[i] & PTE_P) {")
(out / "dosvm_aspace.inc").write_text(
    "#ifndef AS_AUDIT_CHARGE\n#define AS_AUDIT_CHARGE(ns) ((void)0)\n#endif\n" + aspace + "\n#undef AS_AUDIT_CHARGE\n")
# F4-13: replay the exact production cursor functions beside VM sources,
# replacing only the register transport, as for the paging functions above.
source = (root / "src/kernel/drivers/ac97.c").read_text()
# Include channel helpers and ALi's raw read used by the cursor, excluding
# codec/global-write helpers that this standalone cursor fixture never calls.
helpers = source[source.index("static unsigned ac97_offset("):source.index("static void raw_wr(")]
cursor = source[source.index("int ac97_observe("):source.index("int ac97_publish(")]
(out / "dosvm_audio_cursor.inc").write_text(helpers + cursor)
# Ensure generated runtime tables cannot silently drift from their source.
subprocess.run([sys.executable, str(root / "scripts/build_cp437.py"), "--check"], check=True)
subprocess.run([sys.executable, str(root / "scripts/build_cp437.py"), "--page", "850", "--check"], check=True)
# Independent CPI fixture: CP437 is the first entry of the hash-pinned EGA.CPI.
# Fixed offsets below are checked against its native font record headers.
import hashlib
import struct
font = (root / "assets/fonts/upstream/freedos/EGA.CPI").read_bytes()
assert hashlib.sha256(font).hexdigest() == "a162b31df52b233e29079093baa9933a2283bda22df9b786660a436cd950fe51"
assert struct.unpack_from("<H", font, 41)[0] == 437
fixture = ""
for height, start in ((16, 65), (14, 4167), (8, 7757)):
    assert struct.unpack_from("<BBBBH", font, start - 6) == (height, 8, 0, 0, 256)
    bitmap = font[start:start + 256 * height]
    fixture += "static const uint8_t expected_cp437_%d[] = {" % height
    fixture += ",".join(str(b) for b in bitmap) + "};\n"
# CP850 is the second entry, with the same three native record shapes.
assert struct.unpack_from("<H", font, 9821)[0] == 850
for height, start in ((16, 9845), (14, 13947), (8, 17537)):
    assert struct.unpack_from("<BBBBH", font, start - 6) == (height, 8, 0, 0, 256)
    fixture += "static const uint8_t expected_cp850_%d[] = {" % height
    fixture += ",".join(str(b) for b in font[start:start + 256 * height]) + "};\n"
(out / "dosvm_font.inc").write_text(fixture)
# F3-25: execute the exact DOS MZ relocation validator, without assembling
# a kernel or an image. The harness supplies ES:0 through the private disk.
source = (root / "src/boot/floppy_stage1.asm").read_text()
start = source.index("int21_exec_validate_mz_reloc_table:\n")
end = source.index("int21_exec_validate_mz_reloc_target:\n", start)
validator = out / "dosvm_mz_reloc.asm"
validator.write_text("bits 16\norg 0\ncall int21_exec_validate_mz_reloc_table\nint3\n" + source[start:end])
binary = out / "dosvm_mz_reloc.bin"
subprocess.run(["nasm", "-f", "bin", str(validator), "-o", str(binary)], check=True)
data = binary.read_bytes()
(out / "dosvm_mz_reloc.inc").write_text("static const uint8_t mz_reloc_code[] = {" +
    ",".join(str(b) for b in data) + "};\n")
# F3-27: execute the production boot sector through the active directory,
# after the real worker's startup diagnostic has yielded. No image needed.
boot = out / "dosvm_boot.bin"
subprocess.run(["nasm", "-f", "bin", str(root / "src/boot/full_boot.asm"),
                "-DFAT_TOTAL_SECTORS=262144", "-o", str(boot)], check=True)
data = boot.read_bytes()
assert len(data) == 512 and data[510:] == b"\x55\xaa"
(out / "dosvm_boot.inc").write_text("static const uint8_t startup_boot_sector[] = {" +
    ",".join(str(b) for b in data) + "};\n")
# fx-gameport amendment 4: replay the production scheduler beside the real
# VM harness. Namespace its public functions to retain the ordinary harness
# transports; copy policy/functions verbatim, as test_kernel_latency.py does.
import re
source = (root / "src/kernel/core/task.c").read_text()
scheduler = source[source.index("static struct task *rq_head"):source.index("void task_stack_init")]
for name in ("schedule", "sched_tick", "task_start", "sched_tasks", "kpreempt_point"):
    match = re.search(r"^(?:static )?[^\n]+\b" + name + r"\([^\n]*\)\s*\{", source, re.M)
    assert match, name
    depth, end = 1, match.end()
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    scheduler += source[match.start():end] + "\n"
declarations = re.findall(r"^((?!static |extern )\w[^\n]*?\b(\w+)\([^\n]*\))\s*\{", scheduler, re.M)
namespace = "".join("#define %s replay_%s\n" % (name, name) for _, name in declarations)
prototypes = "".join(signature + ";\n" for signature, _ in declarations)
sync = (root / "src/kernel/core/sync.c").read_text()
timers = sync[sync.index("/* F0-46 timers:"):sync.index("/* End F0-46 timers. */")]
(out / "dosvm_scheduler.inc").write_text(namespace + prototypes + scheduler + timers)
