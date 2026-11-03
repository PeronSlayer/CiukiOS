# fx-os-textaccess: readable editor fonts and real text-caret magnification

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-textaccess`, branch `wt/fx-os-textaccess` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 9, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 9: readable editor fonts and real text-caret magnification

**Grouped ownership:** implement the two subparts below under one directive and one file owner; combined size **L**. Their shared production files are the reason for grouping.

### Subpart A

**Inventory rows:** AX-1. **Verified state:** substantive partial; editing, saving, printing and large-file handoff exist.

**Evidence:** `apps/ciuknote/app.c:474` offers only Inconsolata at nine points, with DU_FONT_FIXED_CELL. `:540` applies only Bold from the result. `tests/host/desktop/ciuknote_test.c:445` verifies that this dialog opens. `docs/design/common-dialogs.md:245` explicitly documents the restricted capability. Later `fx-keys2-report.md:10` adds text context actions; `fx-fonts-fallback-report.md:94` proves system font support, but neither adds CiukNote family/size/style selection. This matters for readable game instructions and configuration editing, not theme decoration.

**Implement:** enumerate usable installed text faces and make chosen face, size and supported styles control text rendering, caret, selection, wrapping and scrolling. Persist the user's editor font choice. Prefer reusing the existing font service and common dialog; keep text editing semantics, file content, encoding and the large-file WordPad offer intact. Start with actual supported metrics rather than displaying choices the renderer ignores.

**Windows behavior/source:** [CHOOSEFONT](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta) returns family/style/point-size choices. Resource Kit Ch. 11, “How Windows 98 Loads Fonts” and “How Windows 98 Matches Fonts” (`wrkc11_3.htm:77`, `:99`) supplies the font-selection model.

**Host tests:** choose at least two real faces and sizes, assert rendered advances/caret hit tests and wrapping, reopen persistence, missing-face fallback and Cancel. Include multibyte selection, printing and unsaved-close regressions. The existing “dialog opened” assertion is insufficient.

**Size:** M. **Files/ownership:** `apps/ciuknote/app.c`, app/model state, `apps/libdeskui/textarea.c`, `textarea.h`, text-font rendering adapter, CiukNote/text-area tests. Implement the caret channel in subpart B together with these text-area changes.

### Subpart B

**Inventory rows:** AC-7 (text-edit tracking portion). **Verified state:** substantive partial.

**Evidence:** `apps/desktop/access_desktop.c:358` treats ACC_MAG_TEXT like ACC_MAG_FOCUS and uses the focused window's center. `docs/design/accessibility.md:239` explicitly calls the absent caret channel a gap. USER has local caret state in `sdk/win32/user32/classic.c:636` and `:677`; native text widgets also have caret positions, but the compositor does not receive them. `tests/host/desktop/access_test.c` covers magnifier geometry; `tests/host/desktop/window_model_test.c:1802` covers caret blinking, not cross-process magnifier tracking. Later `fx-sentry-report.md:58` records sound-notification follow-up rather than a caret channel.

**Implement:** publish a bounded, authenticated active-caret rectangle from native and Win32 text controls and follow it when “text editing” is selected. Translate client coordinates correctly, discard hidden/dead/unfocused caret data, and distinguish keyboard focus from text caret and mouse tracking. Preserve the user's existing magnifier configuration and panel avoidance. An Accessibility Wizard is not required to fix this broken tracking choice.

**Windows behavior/source:** Resource Kit Appendix H, “Using Magnifier” (`wrkapph_5.htm:94`, `:99`) explicitly separates mouse cursor, keyboard focus and text-editing focus. This is an existing selectable functional promise.

**Host tests:** type and navigate in a long native document and an authored Win32 edit control while the window stays fixed; assert magnifier source tracks the caret, not the center. Cover scrolling, multiple windows, minimized/dead clients, forged messages, coordinate clipping, pointer-versus-caret precedence and idle silence. Extend access/window-model and USER caret tests.

**Size:** M. **Files/ownership:** `apps/desktop/access_desktop.c`, `access.h`, `desktop.h`, protocol/client adapters, native edit/text-area caret producers, `sdk/win32/user32/classic.c` and relevant presenter glue/tests. Shared `textarea.c` changes belong to this same directive; apply protocol glue in the lead-owned shell integration slot.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-textaccess-report.md`.
