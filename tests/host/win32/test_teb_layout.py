"""fx-inst-engines: CiukiOS's private TEB extension lies after the whole NT TEB.

struct w32_teb (sdk/win32/include/w32/ntdll.h) put CoreTlsGeneration[64], CoreSocketError, CoreFilterDepth,
CoreDebugIndex and CoreDebug right after TlsSlots, at 0xf10. That range is the rest of the NT TEB (Wine 10.0
include/winternl.h: TlsLinks 0xf10 ... EffectiveContainerId ending at 0x1000), and the reused Wine DLLs use it:
rpcrt4 reads ReservedForNtRpc (0xf1c) as its per-thread data, ole32/combase ReservedForOle (0xf80), imm32
GdiBatchCount (0xf70). rpcrt4 read CoreTlsGeneration[3] as a pointer and faulted (c0000005) in DLL_THREAD_DETACH
when the Ghost Installer copy thread ended. The H1 adapter also gave its threads a 4096-byte TEB, shorter than
struct w32_teb.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/win32/teb-layout'
PROBE = r'''
#include <stddef.h>
#include <w32/ntdll.h>
#include <ciuki/abi.h>
/* NT TEB fields the reused Wine DLLs use (Wine 10.0 include/winternl.h, i386 offsets). */
#define NT_TEB_END 0x1000
_Static_assert(offsetof(struct w32_teb, TlsSlots) == 0xe10, "TlsSlots");
_Static_assert(offsetof(struct w32_teb, CoreTlsGeneration) >= NT_TEB_END, "CoreTlsGeneration overlaps the NT TEB");
_Static_assert(offsetof(struct w32_teb, CoreSocketError) >= NT_TEB_END, "CoreSocketError overlaps the NT TEB");
_Static_assert(offsetof(struct w32_teb, CoreFilterDepth) >= NT_TEB_END, "CoreFilterDepth overlaps the NT TEB");
_Static_assert(offsetof(struct w32_teb, CoreDebugIndex) >= NT_TEB_END, "CoreDebugIndex overlaps the NT TEB");
_Static_assert(offsetof(struct w32_teb, CoreDebug) >= NT_TEB_END, "CoreDebug overlaps the NT TEB");
_Static_assert(sizeof(struct w32_teb) <= CIUKI_W32_TEB_SIZE, "TEB larger than the kernel's mapping");
int teb_layout_probe;
'''


class TebLayoutTests(unittest.TestCase):
    def test_private_extension_after_the_nt_teb(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source = OUT / 'probe.c'
        source.write_text(PROBE)
        result = subprocess.run(['clang', '--target=i686-pc-windows-msvc', '-ffreestanding', '-fno-builtin', '-std=c17',
                                 '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                                 '-c', str(source), '-o', str(OUT / 'probe.obj')], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_h1_threads_get_a_whole_teb(self):
        """Every H1 thread TEB is allocated and cleared with one size that holds the whole struct w32_teb
        (CIUKI_W32_TEB_SIZE, or since fx-inst-msi 590cc3b9e the adapter's H1_TEB_BYTES with its static
        assert), never a 4096-byte page.

        fx-q3cpu round 4: the literal CIUKI_W32_TEB_SIZE check went stale in merge 0f3c6cbe4 (2026-11-19),
        which took the integration branch's h1_game.c (H1_TEB_BYTES 8192) and kept this test."""
        text = (ROOT / 'tests/host/win32/installers/h1_game.c').read_text()
        alloc = re.search(r't->teb = host\.services\.alloc\(&host, (\w+)\);', text)
        self.assertIsNotNone(alloc, 'H1 thread TEB allocation not found')
        size = alloc.group(1)
        if size != 'CIUKI_W32_TEB_SIZE':
            self.assertIn(f'_Static_assert(sizeof(struct w32_teb) <= {size},', text)
        self.assertIn(f'w32_fill(teb, 0, {size});', text)
        self.assertFalse(re.search(r'teb[^;\n]*\b4096\b', text))


if __name__ == '__main__':
    unittest.main()
