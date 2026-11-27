# Quick View (FM-32)

Quick View previews a file without opening its program, as the Windows 95/98/NT 4.0 shell's
`QUIKVIEW.EXE` did. Directive: [`fx-accessories1`](../directives/fx-accessories1.md), part B.

## Sources and decisions (2026-10-29)

| Source | What it establishes | Decision |
|---|---|---|
| Windows 98 Resource Kit, `wrkappd_3.htm` (local, read-only), Setup component list | "Quick View" is an optional Windows Setup component under Accessories, installed by default (`"Quick View"=1`) | Quick View ships in the image. It has no Start menu entry (the program table marks it `hidden`), because it is reached from a file's context menu. |
| Paul DiLascia, MSJ, ["Quick View" in Windows 95](https://jacobfilipp.com/MSJ/mfc3.html) | The shell runs `QUIKVIEW.EXE` for the Quick View verb; the viewer is read-only and loads a viewer per file type | One read-only `/Programs/quickview` with three built-in viewers: text, pictures and executables. No third-party viewer DLLs. |
| Windows help text reproduced in ["Picture preview"](https://www.mrexcel.com/archive/general/picture-preview/) and the [Windows 95 how-to](https://discmaster.textfiles.com/file/31960/Extra%20Streangth%20Realhelp.iso/doc/win95/source/05170257.htm?html=true) | Right-click a file and choose Quick View; View > Page View shows the file as it would print; File > Open File for Editing starts the associated program | File > Open File for Editing, View > Increase/Decrease Font and Page View. A dropped file replaces the preview. |
| [Quick View](https://en.wikipedia.org/wiki/Quick_View) | Shipped with Windows 95, 98 and NT 4.0 | — |

## Behaviour

- **Where it is offered.** The Quick View entry appears in the Files context menu (one selected file, not in the Recycle Bin) and in a desktop file icon's menu (disabled for a multiple selection) exactly for the types `desk_quickview_kind` (`apps/desktop/quickview.h`) recognises: text, pictures (BMP, PNG, JPEG, GIF) and executables. Folders and other types have no entry.
- **Viewers.**
  - Text is read up to 256 KiB. A larger file shows its first part with a notice in the status bar. CR LF and CR become line breaks, NUL a space, and tabs advance to multiples of 8. Page view wraps at 80 columns on a white page.
  - Pictures use the Image Viewer's decoder (`viewer_decode`).
  - Executables show their MZ/NE/LE/PE header summary (type, machine, subsystem, versions, sections, entry point, image size) and the PE32 version resource, read by the RT_VERSION reader Files uses (`apps/files/peversion.inc`).
  - Unreadable or unsupported files keep the window open with the reason.
- **Open File for Editing.** It sends a `DESK_LAUNCH` request through the window's channel, as Files does.
  - The desktop admits it from the Quick View client (`DESK_APP_QUICKVIEW`) only for CiukNote or a file-taking catalog program, with one absolute path.
  - Text opens in its registered program (CiukNote by default) and BMP/PNG in Paint. Executables have no editor, so the command is disabled for them.
- **System program.** `/Programs/quickview` is listed as a system path in Add/Remove Programs.

## Remaining

- Windows 98 Quick View also had "Replace Window" (reuse the open viewer). Each Quick View command opens its own window here.

## Tests

- `tests/host/desktop/quickview_test.c` (via `test_accessories.py`, ASan/UBSan): types, text normalisation and layout, the executable summary, the partial preview, the window (text, page view, font bounds, picture, program, errors), Open File for Editing, a dropped file, resize, renders.
- `desktop_folder_test.c`: the desktop icon menu entry, its multiple-selection state and its absence on folders.
- `file_operations_ui_test.c`: the Files command.
- `desktop_test.c`: the desktop's launch permission for the Quick View client.

## fx-shotfix1 item 4: drive-letter names and per-kind failures

Start > Run and the Terminal pass the argument as typed. `acc_native_path` (apps/accessories/acc.c, used by `acc_args` for
every accessory) maps "C:\WINDOWS\X.EXE" to "/WINDOWS/X.EXE" and "D:\X" to "/mnt/d/X", the rule of `fm_posix_path`.
Failures name their kind: pictures keep "not a supported picture (BMP, PNG, JPEG, GIF)", programs say "not a DOS or Windows
program", an irregular file "this is not an ordinary file".

### fx-shotfix1 lead amendment 1: normalize within the selected drive

Research: Microsoft's [Naming Files, Paths, and Namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
describes disk-root designators and the `.`/`..` components. CiukiOS's accessory converter accepts rooted
drive paths (and its existing bare-drive shorthand), leaving drive-relative names unchanged. It now drops
`.` and resolves `..` before native lookup, clamping at the chosen drive root. Thus `D:\..\..\WINDOWS\X.EXE`
becomes `/mnt/d/WINDOWS/X.EXE`, while `D:\Games\Doom\..\Quake` becomes `/mnt/d/Games/Quake`.
This prevents native mount-parent traversal from selecting another drive. The root clamp is the directive's
explicit policy; it is not inferred from the API's separate NT namespace rules.

`acc_args()` returns argument-error status 2 on any conversion failure, including an overlong native or
DOS path; it substitutes the converted buffer only on success. All accessories using this parser share the
rule. `quickview_test.c` covers normal parent traversal, attempts above C:/D: roots, dot components,
dot-prefixed ordinary names, and argument parsing errors for overlong paths.
