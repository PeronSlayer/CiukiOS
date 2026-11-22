# fx-renameedit — in-place rename: the text area is glitched (owner report 2026-11-22 18:26)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-renameedit (branch wt/renameedit, integration
head). No commits, no git commands that change the index or history, no QEMU, no image builds (the lead runs them and
checks on the trial machine). Goes into the next update package (upd12o).

## Report

The owner: "quando rinomini un file nel desktop l'area del testo è glitchata" — renaming a file on the desktop, the text
area of the inline editor is drawn wrong. Owner rules: fix the whole class, not one call site; UI verified on real data
with frames reviewed by eye; CiukiOS design language (docs/design/ciukios-design-language.md) with Windows 98 behaviour.

## Code

- Desktop icons: apps/desktop/shell.c (system icons rename, `d->sh.icon_editing`, `icon_edit`), apps/desktop/folder.c
  (desktop folder items, `f->editing`, rename_close, extension confirmation of fx-deskbasics), the shared inline edit
  widget apps/desktop/shell_text_controls.inc (box placement from `d->sh.icons[index].box`, mode 2 / folder mode).
- Other inline renames of the same class: Files views (apps/files/app.c: large icons, small icons, list, details,
  folder tree), Browse for Folder tree (apps/libdeskui/commdlg.c folder_rename_begin), Start menu / taskbar if any.

## Work

1. Reproduce: render the desktop with real data (long names, names with spaces and accents, short names, names that
   wrap on two or three lines under a 32x32 icon, icons near the screen edges, every theme incl. dark and high contrast,
   desktop wallpaper behind) and capture frames during rename: first frame, after typing, after deleting, after the
   selection changes, after the caret moves, when the name grows past the icon width, on cancel (Esc) and commit
   (Enter / click elsewhere). Describe precisely what is wrong (stale pixels behind the box, wrong size/position, text
   clipped, caret or selection drawn outside, label still drawn under the editor, background not opaque, damage not
   repainted when the box shrinks...).
2. Windows 98 behaviour as the reference (shell32 DefView/listview LVN_BEGINLABELEDIT edit control): opaque edit box with
   a 1 px frame, sized to the text and growing while typing (multi-line wrap in icon view, centred under the icon,
   limited to the work area), the label hidden while editing, initial selection of the name without the extension,
   caret visible, Esc cancels, Enter/click elsewhere commits, the area behind repainted whenever the box changes size.
   Apply it to every inline rename listed above with one shared implementation where possible.
3. Golden frames of every case reviewed by eye (attach the most important ones to the report as paths), desktop, Files,
   deskui and l10n suites green, classification of new files. Report build/codex/fx-renameedit-report.md with the cause.
