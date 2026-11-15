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
print('PASS fx-dosvesa relocatable PM ROM, entry offsets and I/O permissions')
