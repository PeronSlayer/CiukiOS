# fx-polish1: command rows, integral Sounds rows and storage fallback

Research checked on 2026-11-15 before implementation.

- Microsoft [Property Windows](https://learn.microsoft.com/en-us/windows/win32/uxguide/win-property-win)
  and [Property Sheets: Design Guidelines](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/bb226808(v=vs.85))
  place the sheet commands in the order OK, Cancel, Apply. Network, Internet
  Options and Date/Time currently place Apply in the middle slot. Move Cancel
  to that slot and Apply to the rightmost slot, retaining their handlers and
  right/bottom anchors.
- Microsoft [List Box Styles](https://learn.microsoft.com/en-us/windows/win32/controls/list-box-styles)
  documents integral item heights as the normal list-box behavior. CiukiOS
  uses its own Details renderer: `du_list_body` excludes its frame and header,
  while `DU_ROW` depends on the active font. Sounds currently assumes 17-pixel
  rows. Trim the scheme and event list heights by the body-height remainder
  modulo `DU_ROW`, within their existing layout space. `cp_attach` resets
  the appearance through `du_theme_use`; Sounds must restore its saved
  appearance before measuring when no appearance is active. Load the selected
  scheme into the review fixture's saved settings before attachment so it
  exercises the production initial-open path. This follows the
  integral-row principle without changing the toolkit or its public API.
- The GNU C Library [Custom Stream Hook Functions](https://sourceware.org/glibc/manual/2.44/html_node/Hook-Functions.html)
  specifies `ssize_t (void *, char *, size_t)` for reading and `int (void *)`
  for closing. The volume fixture already declares these signatures, but
  includes kernel `fdtable.c`, which has unrelated static functions with the
  same names. Reproduce the compile failure, then rename the fixture cookie
  callbacks to avoid the collision; retain the kernel callbacks unchanged.
- Microsoft [KB Q51978](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/51/978.HTM)
  (archived original) specifies fixed-disk primaries before logical drives,
  then additional primaries. `storage_add_disks` already implements that
  ordering and allocates every scan record before scanning any disk. Port
  commit `27c7c748fee4150bdce52e5fb1d770d903146335` by hand: record an
  enumeration failure on each present fixed slot lacking an earlier error,
  then continue initialization of identity records, optical polling and
  already-created writer tasks. Port its host stub and injected allocation
  failure check without changing the storage enumeration contract.

Supplementary scope check: Windows 98 Resource Kit, chapter 23, Table 23.1
(`build/rskt/wrkc23_2.htm` on the owner-provided read-only checkout),
confirms the existing Date/Time, Network and Sounds applet responsibilities.
This change preserves those responsibilities.

The directive names no additional external specification. The main-checkout
`build/codex/fx-cpfunc-report.md`, including both follow-up addenda, was read.
No Resource Kit text or other proprietary material is copied here.

Verification and reviewed frame changes are recorded in
`build/codex/fx-polish1-report.md`.

Host results: DeskUI 42/42; Control UI 1928 matching frames and zero model
findings; control lane 6/6; volume resolution 558 checks; localization check
8789 marked strings with complete catalogs. The 134 reviewed frame hashes
changed and 1794 unrelated hashes stayed identical. Runtime-init assertions
pass with zero failures and 425 records, including the injected enumeration
failure; the process exits 1 because LeakSanitizer cannot inspect threads
under the sandbox ptrace restriction. Leak detection was retained; the lead
must rerun that sanitizer gate outside the sandbox.
