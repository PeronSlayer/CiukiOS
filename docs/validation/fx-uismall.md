# Small UI follow-ups

Research and implementation record for `docs/directives/fx-uismall.md`.

Primary references consulted before implementation:

- [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl): shell folders have stable identifiers independent of their installed spelling. Use CiukiOS folder IDs for settings paths; Help may describe the documented native-layout names.
- [Microsoft OPENFILENAMEA](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea): the common picker has an owner and an initial directory, and overwrite/create prompts belong to that picker. Keep native paths inside the lister and show Windows drive paths to the Run user.
- [Microsoft DialogBoxParamA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxparama) and [EndDialog](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enddialog): a modal child disables its owner until completion. Reuse libdeskui's dialog stack in the embedded renderer as well as the desktop glue; preserve the parent on allocation/depth refusal.
- [ReactOS shellord.c, SHGetSetSettings](https://github.com/reactos/reactos/blob/master/dll/win32/shell32/wine/shellord.c): `ShowCompColor` maps to `fShowCompColor` under the user's Explorer Advanced key; changes broadcast `WM_SETTINGCHANGE` with `ShellState`. Extend the existing shared registry reader/writer and native notification bits. Keep the directive's XP default on and existing contrast-aware blue/green renderer.
- [ReactOS shell32 English resources](https://github.com/reactos/reactos/blob/master/dll/win32/shell32/lang/en-US.rc): the Folder Options item covers both encrypted and compressed NTFS files. This is the directive's XP extension; Windows 98's Resource Kit discusses DriveSpace compression, not writable NTFS.

Repository findings: Files persisted the colour switch only in its private navigation record. The desktop and common pickers already share the Explorer settings reader but did not carry this switch. File prompts used the dialog stack only when desktop window glue was installed. The desktop worker's activity label remained `view-options` while directory enumeration ran.

Host verification and visual review results are recorded in `build/codex/uismall-report.md`. No guest or hardware evidence is claimed.

The UI text audit covered marked strings in all application domains. Retained
`Start Menu/Programs` is a shell-folder description, and `C:\Windows\App.exe`
is a valid Windows compatibility example. Runtime directory and program lookup
paths remain separate from the display strings. Recovery-only DOS boot anchors
are outside the native-shell display change.

The legacy `files.view` record accepts its previous four/six/seven-digit forms
and a new eighth digit (plain NTFS colours). The rule digit remains at offset 6;
the colour digit is offset 7. Registry-backed sessions continue to use Explorer
Advanced as the store. The existing private navigation flag is retained for
migration, while the current view model is authoritative after a registry read.

Visual inspection of the Files colour frame found that `du_draw_tree` did not
consume the widget's tint array. The implementation now invokes its row callback
and uses the same contrast palette as the list; the regression also checks blue
label pixels, not just the stored tint value.

The final focused toolkit run passed six tests, including both English and
Italian review captures. Thirty-five changed/added toolkit frames were inspected
before their hashes were pinned (common prompts and colours, media Places,
embedded overwrite, Files tree/list colours, the compact picker, and four states
in each language). The System Configuration Version Conflicts frame was also
reviewed and pinned. The relevant artifact names and exact verification commands
are in the implementation report.

The ABI section completed 4,877 contract assertions, including the new shell-state
bit, the Windows binary flag, and the Explorer-view size/field offset. Its process
then failed when LeakSanitizer attempted its ptrace-based work in the host
sandbox. Leak detection was left enabled. The same environment limitation affects
leak-enabled file-operation, accessory and Terminal checks; these results are not
reported as green sanitizer suites.

The final desktop host model and blocked-listing/watchdog gate passed. The full
window-model assertions completed 12,898 frames across five presenters and six
randomized sequences per presenter, including the colour toggle and Run paths;
its process then encountered the same LeakSanitizer sandbox limitation. The
final native-layout census has no unclassified or stale source hits. It also
classifies one pre-existing resize-test comment, without changing that script.

The existing desktop-glue owned-dialog end-to-end host test also passed,
covering nested levels, owner restoration, focus and close behavior with the
repository's sanitizer settings unchanged.
