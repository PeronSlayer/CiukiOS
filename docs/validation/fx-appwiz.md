# Add/Remove Programs selection and host includes

Research checked on 2026-11-27 before implementation:

- [Microsoft KB Q142181 (archived Microsoft article)](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/142/181.HTM), Removing a Windows 95/98-Compliant Program: select the program before Add/Remove.
- [Wine appwiz.cpl upstream](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/appwiz.cpl/appwiz.c), UpdateButtons and MainDlgProc: enable Add/Remove only for a selected item and guard dispatch against no selection. ResetApplicationList recreates the list; this revision does not establish identity preservation across refresh.

The existing CiukiOS page implicitly acts on row zero, even though libdeskui distinguishes active row from selection_active. It already compares desk_program_identity during rebuild, but falls back to zero and never restores selection_active. Follow fx-appwiz: start without a selection, gate Remove on a valid selection plus existing permissions/callback/busy checks, restore selection and highlight by identity on rebuild, and clear selection if the identity disappears. Refresh preservation is the directive's explicit requirement, rather than a claim about the current Wine reset implementation. Keep a valid toolkit active row separately from the app's no-selection sentinel.

All host Control Panel compiler entry points use a shared include-path helper; sanitizer policies remain in their original harnesses. No public ABI or SDK headers change.

Host verification: the updated ordinary/Standard-user/asynchronous removal scenarios, no-selection/forged activation/deselection, identity reorder/disappearance, acceptance keyboard replay, and final cpaudit/v3 frame checks pass. Shared direct and inherited compiler paths were exercised, including focused panel methods where browser setup lacked its SDK manifest. The 2,272-frame audit found zero model defects. Exactly three intended Add/Remove pins were reviewed and updated; only Remove's disabled label and the selected program label's highlight changed.

Unrelated integration failures were retained: HEAD panel comparisons reproduce the Effects combo/cancellation assertions, owned-dialog alert assertion, effects pin, and four multimedia action9432 pins. Three lint findings are in unchanged voodoo_settings.inc. Browser-linked setup requires the canonical SDK manifest. Normal leak checks and i386/H1 execution remain for the lead outside the sandbox. Exact commands, results and reruns are in build/codex/appwiz-report.md. No guest/image evidence was produced.
