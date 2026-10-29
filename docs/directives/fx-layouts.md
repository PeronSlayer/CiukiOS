# fx-layouts: more keyboard layouts and the Ctrl+Shift switch (IN-3)

- **Written:** 2026-10-29 14:56 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-layouts`, branch `wt/fx-layouts` from `main`.
- **Inventory:** IN-3 is partial. G12 delivered US and Italian with live Left Alt+Shift switching, the EN/IT tray indicator and running native/Win32 client updates (`apps/desktop/keymap.c`, Win32 HKL 0x0409/0x0410 in `sdk/win32`). Missing: additional layouts and a selectable Ctrl+Shift alternative.

## Required behaviour

Research the Windows 98 keyboard layout files (KBD*.DLL) and layout IDs (KLID/HKL), and the Keyboard ▸ Language page (Add, Remove, Properties, Set as Default, the Left Alt+Shift / Ctrl+Shift / None switch, the indicator), from Microsoft documentation and the Resource Kit under `build/rskt/`. Take each layout's key table from a documented source: Microsoft's published layout tables, or the X.org/CLDR data under their licences. Record the sources.

1. **Layouts** (the Windows 98 set most used in Europe and the Americas):
   - United Kingdom, German, French, Spanish, Portuguese, Swiss German, Swiss French, Belgian French, Dutch, Swedish, Norwegian, Danish, Finnish, Canadian French, Latin American, Brazilian ABNT;
   - United States-International, with its dead keys.

   Each layout has its AltGr level and its dead keys composing exactly as Windows 98 does, and its HKL for Win32 (`GetKeyboardLayout`, `ActivateKeyboardLayout`, `GetKeyboardLayoutList`, `ToUnicode`/`ToAscii` with dead keys, `WM_INPUTLANGCHANGE`).
2. **Language page.** Add, Remove, Properties (layout choice), Set as Default and the switch-key choice: Left Alt+Shift, Ctrl+Shift or None. Per user, persisted. The indicator shows the two-letter language code.
3. **DOS VMs** keep their existing keyboard behaviour. Document how a DOS program sees the active layout: KEYB-style translation, or none if CiukiDOS does not offer it.

## Tests

- Host tests:
  - every layout's table, including the AltGr and dead-key compositions, checked against the source tables;
  - the switch keys, including None and Ctrl+Shift;
  - the Win32 HKL list, activation and `ToUnicode`;
  - persistence.
- Update IN-3.
- Run the affected host tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-layouts-report.md`.
