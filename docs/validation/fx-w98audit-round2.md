# Everyday desktop audit, round 2

This record covers the host-only continuation of `fx-w98audit`. Runtime
qualification and integration belong to the lead. The detailed gap ledger,
commands and results are in `build/codex/fx-w98audit-report.md`.

## Sources and implementation decisions

- The owner's Windows 98 Resource Kit extraction, Appendix G
  (`wrkappg_1.htm`, `wrkappg_2.htm`, `wrkappg_4.htm`), defines object deletion,
  clipboard and shell keyboard operations. Installed `.lnk` files use the
  existing asynchronous folder deletion/Recycle Bin operation; synthetic
  launch sources are excluded. Clipboard menu enablement queries the desktop's
  existing CF_HDROP store; Undo is sampled by the existing folder worker.
- Resource Kit chapter 12, “Recording, Editing, and Playing Audio”
  (`wrkc12_2.htm`), describes Volume Control and its device lines. The speaker
  context menu opens the existing mixer or Multimedia properties.
- [Microsoft dialog keyboard interface](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations)
  and [WM_GETDLGCODE](https://learn.microsoft.com/en-us/windows/win32/dlgbox/wm-getdlgcode)
  distinguish default-button handling from controls that consume Enter.
  Dialog lists accept the default button; file-picker lists retain navigation,
  and Organize Favorites explicitly retains Enter to open a folder.
- [Microsoft Find and Replace dialogs](https://learn.microsoft.com/en-us/windows/win32/dlgbox/find-and-replace-dialog-boxes)
  documents case and whole-word checkboxes and a modeless interface. Convert
  the existing inline options to checkboxes and implement WordPad whole-word
  matching. Retain the modeless inline bar for this update; a separate owned
  dialog remains a larger follow-up. Measure expanded labels and wrap options
  when needed, rather than clipping them.
- [Microsoft HTML Help viewer](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/about-the-html-help-viewer)
  describes the separate navigation and topic panes. The directive requests
  explicit Display controls: selecting an Index/Search row will select a
  candidate; Display, Enter or double-click will navigate to it. Add labels
  and reserve room for the command beneath each list. Printing a heading and
  every subtopic remains a separate follow-up.

- Windows 98 Find (Find: All Files) has three buttons, Find Now, Stop and
  New Search, and an Options menu with Case Sensitive (a check mark that
  applies to "Containing text"); round 1 recorded both as gap 41. New Search
  clears the criteria and the results and keeps the Look in folder; the
  Options choice survives New Search because it is a menu setting, not a
  criterion. Case Sensitive compares the decoded code points without the
  shared case fold (`ciuki_match_fold`); file names stay case-insensitive.
  Browse... for Look in remains a follow-up.

No ABI/SDK changes, vendor imports or new panic paths are planned. Toolkit-wide
Tab order and property-sheet initial focus remain lead decisions because they
change every application and its recorded frames.
