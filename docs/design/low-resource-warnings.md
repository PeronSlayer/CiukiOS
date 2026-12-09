# Desktop low-resource warnings (fx-shell-gaps3 A)

The Windows 98 Resource Kit, local `build/rskt/wrkc10_5.htm`, “Using Disk
Cleanup”, describes a capacity-dependent 25–65 MB threshold, a low-space
notice offering Disk Cleanup, and a separate notice when allocation finds a
full drive. `wrkc26_3.htm`, “Optimizing the Swap File”, explains why free
space on the paging drive matters; `wrkc26_9.htm`, “System Monitor”, warns
that page faults alone do not prove low memory. These are the owner's
read-only Resource Kit extraction, not redistributable project assets.

Microsoft KB Q191824, “Hard Disk Is Low on Disk Space”, supplies the curve:
10%, 5%, 2.5%, 1.2%, 0.6%, 0.3%, 0.2%, 0.1% at capacities up to 512 MiB,
1, 2, 4, 8, 16, 32 GiB and above respectively. The original Microsoft text
is preserved at <https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/191824>.
This corrects G29's explicitly approximate interpolation. The directive's
“few megabytes” description is not supported by the Windows 98 sources.
[Microsoft's cleanup documentation](https://learn.microsoft.com/en-us/windows/win32/lwef/disk-cleanup)
confirms the user-confirmed Cleanup workflow, but its later 200/80/50/1 MB
thresholds do not replace the Windows 98 curve.

[GlobalMemoryStatus](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-globalmemorystatus)
distinguishes physical and virtual availability and describes samples as
volatile. The [memory notification API](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-creatememoryresourcenotification)
documents a band between low and high states, but starts with XP; it is not
evidence of a Windows 98 API or exact warning threshold. No researched source
defines a Windows 98 largest-process warning. That list and episode policy
are explicit Ciuki requirements from this directive.

Implementation decisions:

- Read cached FAT space counts every 10 seconds on the existing media worker;
  never traverse directories or count clusters in the shell. Ignore unknown,
  counting, removable, optical and invalid samples. C: and non-removable FAT
  mounts qualify, including the paging volume. No growing-swap disk
  threshold is invented: the pagefile grows in 16 MiB extents only while
  the volume keeps max(16 MiB, 5 %) free (`docs/design/boot-memory.md`).
- Warn once on entering low space and once on entering full space. Rearm low
  space after recovery by max(1 MiB, 10% of the threshold); rearm full space
  after 1 MiB is free. This is the directive's crossing/hysteresis policy,
  deliberately different from Windows 98's once-per-session allocation notice.
- Use the existing ledger pressure latch and low/high normal-zone watermarks.
  Commit headroom at or below the low watermark is critical; rearm only above
  high with physical pressure cleared. fx-commitwait: the record's
  `commit_available_pages` is the ledger headroom plus the pages the
  pagefile can still grow by (`pager_growable_pages`), because Windows 98's
  swap file is dynamic (Resource Kit chapter 26). A commit that only needs
  the swap file to grow waits for it and is not "out of memory". Round 2:
  the growable part is counted only once the volume's free count is final;
  while FAT still counts its free clusters after mount it is 0, so an early
  low-commit state is reported. Expose reclaim episodes/stalls with
  the sample; do not infer pressure from faults or change memory limits.
- Add a version-4, exact-size read-only call-76 inventory record containing
  ledger headroom, normal-zone free pages, watermarks, pressure and reclaim
  counters, fullscreen ownership and the caller's interactive-console state.
  Existing inventory versions and process-list records remain unchanged.
- Keep bounded warning state in each desktop session. Samples continue during
  a game, but notices and sounds wait for the interactive console, no DOS or
  native/Win32 fullscreen lease, no saver or shutdown, no existing message
  and no tray balloon. Pending warnings retain their drive and severity;
  recovery cancels obsolete pending notices. Memory has priority. List up to
  three live programs with windows in this desktop by resident pages, labelled
  as resident usage.
- Show a tray balloon and a notice; Disk Cleanup explicitly launches the
  existing Files cleanup workflow for the affected drive. No automatic purge,
  forced termination or new panic path is involved.

fx-lowdisk retains the researched threshold curve and adds foreground
protection, taskbar attention and explicit user activation for these notices.
See [desktop-notice-foreground.md](desktop-notice-foreground.md) for the
primary-source qualification and the complete activation audit.
