"""Ensure the relocatable VBE ROM bytes match their NASM source."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = root / 'src/kernel/vm'
table = (source / 'dosvm_vga_vbe.c').read_text().split('vbe_pm_table[]={', 1)[1].split('};', 1)[0]
expected = bytes(int(byte, 16) for byte in re.findall(r'0x([0-9A-Fa-f]{2})', table))
with tempfile.TemporaryDirectory(dir=root / 'build/host') as scratch:
    output = Path(scratch) / 'pm.bin'
    subprocess.run(['nasm', '-f', 'bin', str(source / 'vbe_pm.inc'), '-o', str(output)], check=True)
    assert output.read_bytes() == expected, 'VBE PM ROM differs from its assembly source'
assert len(expected) <= 0x300, 'PM ROM exceeds its reserved tail'
offsets = [int.from_bytes(expected[i:i+2], 'little') for i in range(0, 8, 2)]
assert 8 == offsets[0] < offsets[1] < offsets[2] < offsets[3] < len(expected)
assert expected[offsets[3]:] == bytes.fromhex('ffffffff')
# fx-dosvesa2: no entry may re-enter INT 10h (CD 10): the client's own
# protected-mode INT 10h vector (DOS/4GW's) receives it first and passes
# VESA functions to real mode untranslated. Each entry far-calls its host
# stub: PUSH EAX; CALL FAR 1FFFh:off32; POP EAX; RET.
header = (source / 'dpmi_internal.h').read_text()
stubs = [int(re.search(r'#define DPMI_PM_VBE_%s 0x([0-9A-Fa-f]+)u' % name, header).group(1), 16)
         for name in ('WINDOW', 'START', 'PALETTE')]
entries = int(re.search(r'#define DPMI_LDT_ENTRIES (\d+)u', header).group(1))
host_cs = ((entries - 1) << 3) | 7
assert b'\xcd\x10' not in expected, 'a VBE PM entry still issues INT 10h'
for entry, stub in zip(offsets[:3], stubs):
    code = expected[entry:entry + 10]
    assert code[:2] == b'\x50\x9a' and code[8:] == b'\x58\xc3', code.hex()
    assert int.from_bytes(code[2:6], 'little') == stub and int.from_bytes(code[6:8], 'little') == host_cs
print('PASS fx-dosvesa relocatable PM ROM, entry offsets and I/O permissions; fx-dosvesa2 host-stub far calls, no INT 10h')
