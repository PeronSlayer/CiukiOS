# fx-sshdisk — every disk operation from the terminal, and a correct free-space count (owner 2026-11-21 09:25)

Owner, after being told to click in Disk Management to enlarge C: on the trial machine: "Via ssh bisogna poter fare
tutto sennò che cazzo di senso ha il terminale". Area method (docs/directives/fx-areas.md): complete the area in one
pass, Windows behaviour, the same production code paths the GUI uses, real data. Model claude-opus-5-5, effort high.
Base wt/beta-img53L (17452ad3b). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-sshdisk. No commits, no QEMU, no image
builds (lead only). Sibling lane fx-sshcmd (another agent, same base) makes the SSH session run the native command
interpreter of apps/terminal (console front-end); you add the disk commands to that interpreter's command set
(apps/terminal/disktools.c and new files next to it), so both the Terminal window and SSH get them. Do not restructure
apps/terminal/app.c, main.c, commands.c dispatch beyond adding table entries; coordinate through your report.

## Part A — disk commands (Windows names and syntax; research first, record links)

Research Windows XP DISKPART, CHKDSK, DEFRAG, FSUTIL and the cmd.exe DIR footer (Microsoft documentation,
Windows 98/XP Resource Kits in build/rskt), then implement on the existing CiukiOS services — never a parallel
implementation of what Disk Management, ScanDisk, Defrag or Files already do:

1. `DISKPART`: interactive (prompt `DISKPART>`) and script mode (`/s file`). `list disk|volume|partition`,
   `select disk|volume|partition N|letter`, `detail disk|volume|partition`, `extend [size=MB]`,
   `shrink desired=MB`, plus CiukiOS `resize start=MB size=MB` for the parted move-start-right operation Disk
   Management offers. Use sdk/libdisk (pt_resize QUERY/APPLY/SCHEDULE/STATUS/CANCEL/ABORT under the
   partition-editor lease, exactly the sequence apps Disk Management uses). A system or busy volume answers
   "scheduled for the next restart" (CIUKI_RESIZE_RESTART) and the command says so; `detail` shows a pending
   request and the last result. Also `create partition primary|extended|logical`, `delete partition`,
   `format fs=fat32 quick label=`, `assign letter=` where Disk Management already supports them.
   End-to-end goal on the trial machine: from SSH, move D:'s start right and extend C: by N MB, restart, done.
2. `CHKDSK [drive:] [/F] [/R]`: report like chkdsk (total, in files, directories, free, bad, cluster size) from the
   ScanDisk engine; `/F` on a data volume repairs now (volume taken offline the way ScanDisk does), on C: schedules
   the boot-time check. `SCANDISK` as an alias with the Windows 98 switches that map.
3. `DEFRAG drive: [-a] [-f]`: analyse/run the existing defragmenter (G29b) with progress lines.
4. `DIR` footer like cmd.exe: "N File(s)  X bytes" / "N Dir(s)  Y bytes free"; `FSUTIL VOLUME DISKFREE C:`;
   `VOL`, `LABEL`. Sizes in the shell use Windows units (bytes, KB/MB/GB, never KiB/MiB).
5. Help text for every command (`/?`), Italian translations in the terminal's .po (owner: complete Italian locale).

## Part B — the free-space defect found on the trial machine 2026-11-21 (fix the whole class)

Evidence (netlog boots 41/42, image dc333585): boot 41 skipped ScanDisk with Esc (consistency census ran) and
`ciuki-update stage` passed; boot 42 ran the scheduled boot-time ScanDisk repair of C: (`[scandisk] drive=C result=0
fix=1 ... dirty=1 lost=2/2`) and from then on `vfs_free_space` reports 0 bytes although >= 80 MB are free (an 80 MB
scp upload succeeded): the update apply returned -28 and every later stage is refused -28. Reading of the code:
`fat_free_estimate()` returns 0 when `free_unknown` is set and no census exists; ScanDisk counts free clusters
(scandisk.c report) but does not publish them to the volume; fat.c ~4018 clears `free_unknown` after `fat_scan`
without counting. Find every path that leaves a mounted writable FAT volume with an unknown free count and no census
(boot-time repair, Esc skip, dirty recovery, defrag/reclaim, resize, removable), and make the count exact or a
correct upper bound in all of them (Windows 98: ScanDisk recomputes FSI_Free_Count; FAT spec 0xFFFFFFFF = compute).
`fat_free_estimate` must never answer 0 for "unknown". Host tests reproducing the boot-42 sequence. Also make the
update agent's space decisions always visible: `[update] space stage|apply free= staged= peak= credit= need=` as a
klog record (today a compiled-out TRACE), so a refusal carries its numbers.

## Deliverables

- Host tests for every command (parser, outputs, refusals) and for Part B; existing suites green
  (tests/host/test_terminal*, fs suites, test_disk_resize.py, security/test_resize_owner.py).
- docs/validation/fx-sshdisk.md: per-command table (Windows reference link, CiukiOS behaviour, test), Part B cause
  and fix; inventory rows touched updated (done (host)).
- Report build/codex/fx-sshdisk-report.md: files, decisions, what the lead must run in QEMU and on the trial machine
  (acc-disk-resize driven from the terminal instead of the GUI).
