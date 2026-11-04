# fx-betadocs2: user documentation and beta release notes for the img19 additions

- **Written:** 2026-11-04 15:52 by the lead. Implementer: Codex `gpt-6-luna`, effort `medium`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-betadocs2`, branch `wt/fx-betadocs2` from `wt/beta-img18`.

Document, in English, for users (not developers), the features that enter beta-img19, reading each one's directive in `docs/directives/` and the report in `/home/peronslayer/Desktop/CiukiOS/build/codex/<id>.md`:
- Disk Management (fx-diskmgmt: create, format and mount partitions in unallocated space; administrators only; what it refuses and why), Terminal `FDISK`/`FORMAT` changes;
- DOS games: faster time/flags/mouse paths, CPU virtual-8086 extensions on by default with the per-program "disable CPU virtual-8086 extensions" compatibility option (fx-vme), foreground priority for the full-screen DOS program (fx-dossched), VGA palette path (fx-dosvga);
- OpenGL: faster software rendering on Pentium III-class CPUs (fx-swgl-sse) and the 3D accelerator check;
- Win32 program start-up (fx-t23-w32start), USB stick reliability (fx-t23-usbeject), installers finishing without logging off (fx-t23-q3logoff).

Update `docs/desktop.md`, `docs/terminal.md` and `docs/release-notes-1.0-beta.md` where these belong, in the existing style. Rules: never name PC models or the reference laptop (say "real hardware"); our DOS mode is "CiukiDOS mode", never "MS-DOS mode"; no commercial game names beyond those already in the release notes; no claims beyond what the reports prove (say "faster", give no fps figures). Report in `build/codex/fx-betadocs2.md`.
