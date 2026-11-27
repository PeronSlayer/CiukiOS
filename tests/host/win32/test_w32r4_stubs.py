"""fx-gap61 w32r4: the nonreturning (STATUS_NOT_IMPLEMENTED) stubs left in the built core DLLs.

Every stub a Windows 98 program can reach in KERNEL32, USER32, GDI32, WINMM and ADVAPI32 either returns the
Windows 98 failure value with SetLastError (a typed W21 stub) or is an implementation; the only nonreturning
ones are those listed in scripts/win32/win98_exports.UNTYPED, each with the reason a returning stub would be
wrong (docs/validation/fx-gap61-w32r4.md). The census reads the generated sources the DLL builders link
(build/apps/win32, written by scripts/win32/builtins.py); it is skipped without a core build.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from scripts.win32 import win98_exports  # noqa: E402

CORE = ROOT / 'build/apps/win32'
# The sources whose bodies become the remainder exports of the final images (the generated census
# placeholders of these DLLs are replaced by the authored DLLs and are not counted).
SOURCES = {'kernel32.dll': ['kernel32-remainder.c'], 'user32.dll': ['user32-objects/remainder.c',
           'user32-objects/internals.c'], 'gdi32.dll': ['gdi32-remainder.c'], 'winmm.dll': ['winmm.dll-remainder.c'],
           'advapi32.dll': ['facades/advapi32-stubs.c']}
TRAP = re.compile(r'"([\w.]+)","(\w+)"\);\s*__builtin_trap')
# Ported in this pass (w9xint.c, thunk.c, palette.c; Common32ThkLS and OT_32ThkLSF in fx-followups1): never a remainder stub again.
PORTED = {'kernel32.dll': '''CommonUnimpStub HouseCleanLogicallyDeadHandles DisposeLZ32Handle TerminateThreadEx
    RefreshDaylightInformation K32_RtlNtStatusToDosError K32_NtCreateFile _DebugOut _DebugPrintf dprintf GlobalFree16
    GlobalUnfix16 FreeLibrary16 K32WOWGlobalFree16 K32WOWGlobalUnlockFree16 K32WOWGetVDMPointerUnfix K32WOWYield16
    K32WOWDirectedYield16 K32WOWGetDescriptor MapHModuleLS MapHModuleSL K32WOWCallback16Ex K32WOWCallback16
    ThunkInitSL AllocSLCallback FreeSLCallback PK16FNF AllocMappedBuffer FreeMappedBuffer VxDCall0 VxDCall8 LogApiThkLSF
    LogApiThkSL LogCBThkSL MapHInstLS MapHInstLS_PN MapHInstSL MapHInstSL_PN W32S_BackTo32 SSCall FT_PrologPrime
    QT_ThunkPrime k32LoadStringA k32wsprintfA k32wvsprintfA TlsAllocInternal TlsFreeInternal GetBinaryType
    UnMapLSFixArray Common32ThkLS OT_32ThkLSF'''.split(), 'gdi32.dll': ['pfnRealizePalette', 'pfnSelectPalette']}


class NonreturningStubCensus(unittest.TestCase):
    def test_reason_table_covers_every_untyped_obligation(self):
        for dll, table in win98_exports.REQUIRED.items():
            untyped = {n for n, c in table.items() if c is None}
            self.assertEqual(untyped, set(win98_exports.UNTYPED.get(dll, {})), dll)
        for dll, rows in win98_exports.UNTYPED.items():
            for name, reason in rows.items():
                self.assertIn(reason, win98_exports.UNTYPED_REASONS, (dll, name))

    def test_built_dlls_trap_only_on_recorded_names(self):
        if not (CORE / 'kernel32-remainder.c').is_file():
            self.skipTest('core not built (python3 scripts/win32/builtins.py)')
        total = 0
        for dll, files in SOURCES.items():
            trapped = set()
            for name in files:
                path = CORE / name
                if path.is_file():
                    trapped |= {n for d, n in TRAP.findall(path.read_text()) if d == dll}
            with self.subTest(dll=dll):
                self.assertEqual(trapped, set(win98_exports.UNTYPED.get(dll, {})))
                self.assertFalse(trapped & set(PORTED.get(dll, ())))
            total += len(trapped)
        self.assertEqual(total, 90)
        definition = (CORE / 'kernel32.def').read_text()
        for name in PORTED['kernel32.dll']:
            self.assertRegex(definition, r'(?m)^\s+' + re.escape(name) + r'=', name)
        self.assertRegex((CORE / 'gdi32.def').read_text(), r'(?m)^ pfnSelectPalette=pfnSelectPalette @438 DATA$')


if __name__ == '__main__':
    unittest.main()
