# img46 cross-review corrections

Research checked on 2026-11-14. Directive: `docs/directives/fx-review46.md`.

The owner's Windows 98 Resource Kit was read in the lead checkout's
`build/rskt/`: `wrkc10_6.htm` (improper shutdown and AutoScan),
`wrkc05_4.htm` (startup options), `wrkc03_2.htm` (Regional Settings), and
`wrkappd_1.htm` (Time Zone). No proprietary text is copied here.

## Sources, repository comparison and decisions

- [Microsoft KB Q118579](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/118/579.HTM)
  and the Resource Kit allow startup without AutoScan after an improper
  shutdown. [Microsoft FAT specification, sections 4.2 and 6.4](https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf)
  distinguishes dirty flags, allocation chains and published file size.
  `scan_chain` proves ordinary file prefixes only, whereas delete/extension
  can follow the remaining links. Retain a write gate when Skip leaves such
  tails unproved, including zero-length allocations and EOF mirror splits.
  A dirty flag or lost allocation alone still permits the existing Skip
  policy. Normal recovery continues to detach before reclaiming.
- [Microsoft SetLocalTime](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-setlocaltime)
  documents conversion between local time and internal UTC. The Resource Kit
  establishes selectable Setup regional/time-zone settings; it does not
  establish a fresh Italian default. CiukiOS's locale default remains the
  existing project decision. Failed migration persistence on read-only media
  leaves the old clock interpretation in memory. Expose an additive query
  flag for the unset RTC convention so Setup can reinterpret that wall
  calendar, while preserving explicitly configured UTC RTCs. Successful
  clock/zone configuration clears the unset status.
- [Microsoft Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
  describes persisted shortcut files and user-created shortcuts. CiukiOS's
  ownership journal and content-addressed staged objects are project policy.
  Cross-directory FAT rename durably removes the source before publishing
  the destination. Reconstruct missing pending bytes from the intent's
  hash-verified staged object before retrying publication. Preserve corrupt
  pending/object failures as errors. Treat directory collisions as blocked
  or user-owned objects and continue unrelated reconciliation.
- [Upstream Linux VIA MMIO setup and teardown](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/51512e22efe813d8223de27f6fd02a8a48ea2323/drivers/video/fbdev/via/via-core.c)
  separates mapping rollback from engine operation. CiukiOS's resource
  registry additionally requires a quiescence proof. Scope that proof to the
  exact claim and generation: an optional scratch claim whose mapping failed
  has never been available to the engine, even while registers are mapped.
  Used mappings continue to require the authoritative successful stop.

The full filesystem target-compile group also exposed a pre-existing hosted
`string.h` dependency in the touched shell-link installer. The kernel's
`ciuki/kernel.h`/`lib/string.c` provide its memory primitives, `strlen` and
`strncmp`, but no `strcpy`, `strchr` or `memchr`. The
[GNU C Library search contract](https://sourceware.org/glibc/manual/latest/html_node/Search-Functions.html)
distinguishes a bounded byte search from a NUL-terminated string search.
Keep bounded name copying
and zero/newline searches local to the installer and exercise those same
helpers in host tests; do not add a hosted libc dependency to the kernel.

Host commands, results, regression controls and integration limitations are
recorded in `build/codex/fx-review46-report.md`.

## Merge with directory-growth recovery

Research rechecked on 2026-11-14 for `fx-review46m`. The
[Microsoft FAT 1.03 specification](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf)
(BPB_ExtFlags, FAT[1], directory chains and FSInfo) confirms the format
distinctions used by both fixes. The Resource Kit's `wrkc10_6.htm` and
`wrkc10_7.htm` describe optional AutoScan and VFAT lazy writes, without
specifying CiukiOS's recovery algorithm.

Keep the CRC-bound directory-growth intent validation and ordered repair
from `fx-fatdirgrowth` in both ownership walkers. Independently retain the
unproved ordinary-file-tail flag for zero-length allocations, EOF mirror
splits and extra links. In the resumable walker, set the zero-length flag
in `background_chain()` before ownership marking; keep the directory-growth
state machine and its repair-aware `background_chain_advance()` helper.
The shell-link publication and collision fixes use the lead's freestanding
`sl_copy`, `sl_mem` and `sl_find` helpers; their duplicate incoming helpers
are equivalent and unnecessary. Merge verification is recorded in
`build/codex/fx-review46m-report.md`.
