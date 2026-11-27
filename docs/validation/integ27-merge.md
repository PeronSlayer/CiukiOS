# integ27 merge decisions

Research checked before implementation on 2026-11-06 (local `date -Is`).
The complete six-line `docs/directives/integ27-merge.md` has no appended
amendments or lead notes. All four referenced branch reports were read.

Primary sources checked:

- [Microsoft KB Q171296, archived original](https://jeffpar.github.io/kbarchive/kb/171/Q171296/):
  retain ten Undo levels and reverse the newest operation first. The article
  explicitly covers Windows 95; the inherited Windows 98 contract adopts
  this shell behavior, without extending its applicability claim.
- [Microsoft Shell launching](https://learn.microsoft.com/en-us/windows/win32/shell/launch)
  and [verbs](https://learn.microsoft.com/en-us/windows/win32/shell/fa-verbs):
  an omitted verb invokes the registered default; explicit verbs retain
  their own command templates. Preserve fm2 default/DDE selection and w32b
  `printto` printer/driver/port operands together.
- [ShellExecuteA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellexecutea):
  retain registered-default, Open, then first-registered fallback for an
  omitted verb; only Open/Explore enter the native folder-opening branch.
  The modern documentation supplies API semantics, not historical platform
  support claims.
- [Microsoft Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links):
  preserve stored launch information and existing moved-target resolution.
- [SHFILEOPSTRUCTA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa):
  preserve undoable file operations and explicit source/destination paths.
- Owner's read-only Windows 98 Resource Kit, `wrkc10_5.htm`, Recycle Bin
  management, and `wrkc19_10.htm`, Briefcase updating/Find Original:
  preserve per-drive recycling and real reconciliation rather than copies.
  No proprietary text is reproduced.

Repository comparison: fm1 uses `CIUKUND2` for a ten-level stack; fm2 uses
the same magic for a single level with exact INFO2 metadata. The merged
writer therefore uses `CIUKUND3`, the fm1 stack headers and fm2 entry metadata.
Readers recognize both prior layouts and the original `CIUKUNDO`, validate
their bounds, and normalize them before mutation. Partial inverses replace
only the newest level with its unfinished entries, preserving older levels
and Rename flags. If adding metadata to a valid old path-only stack reaches
the merged byte bound, normalization drops the oldest levels until the newest
levels fit, matching the existing push policy without increasing the bound.
This format and normalization are CiukiOS decisions,
not claims about Windows internal journal formats.

Keep the union of narrowly authorized desktop launches (Find People,
network providers, and Printers' shell-open) and all existing test cases.
Frame pins change only after comparison with both parents and image review.
The host replays retain their existing virtual OS boundary: socket enum
cleanup precedes host networking headers, modem callback calls are shielded
from the replay's function-like open/close macros, and the generic app replay
explicitly refuses unmodeled interface discovery. Loading-only fixtures reject
unexpected drop/modem entry. Installer timeout tests share one virtual clock:
both Sleep and the injected link-search delay advance it, preserving the
link timeout and exact DDE timeout assertions after removing the duplicate
GetTickCount definition introduced by the automatic merge.
Host results and per-file resolutions are recorded in
`build/codex/beta-img27-report.md` and `build/codex/integ27-merge.md`.
