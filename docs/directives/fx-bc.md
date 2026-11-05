# fx-bc: complete OS features for the 1.0 beta (owner decision 2026-11-05)

- **Written:** 2026-11-05 23:45 by the lead.
- **Owner decision, 23:38:** every partial or missing row of the feature inventory in the areas below, plus Win16, Direct3D through wined3d and NTFS write, must be in the 1.0 beta. "Spremi al massimo tutto quello che abbiamo."
- **Implementers:** Codex `gpt-6.1-sol` (effort `xhigh`) and Claude agents. Each lane has its own worktree, `/home/peronslayer/Desktop/CiukiOS-wt-fx-bc-<lane>`, branched from `wt/beta-img26`.
- **Source of truth:** `docs/design/os-feature-inventory.md`. Each row states the Windows 98 behaviour, the sources (Resource Kit chapters `RK-*` at `/home/peronslayer/Desktop/CiukiOS/build/rskt`, Microsoft documentation `MS-*`) and the current state.

## Lanes

| Lane | Inventory rows |
| --- | --- |
| `fm1` Explorer core | FM-5 two-pane tree with F6 and keypad, FM-9 toolbar, FM-10 menus and View options, FM-17 multi-level Undo, FM-37 Favorites menu and folder |
| `fm2` Explorer objects | FM-7 My Computer, FM-23 Recycle Bin complete, FM-25 File Types, FM-27 open/run any document, FM-29 drive properties with Tools (ScanDisk, Defragment, Backup), FM-30 Find complete, FM-31 Send To, FM-33 Format |
| `ax` Accessibility | AX-1 AX-2 AX-3 AX-6 AX-8 AX-9 AX-10 AX-12 AX-14 AX-17 |
| `w32a` Win32 UI compatibility | CD-3 CD-8 CD-9 (common dialogs and every common control for real programs), CB-4 clipboard formats, WM-15 MDI, W32-2…W32-6 |
| `w32b` Win32 shell/DnD/runtime | W32-7 W32-9 W32-10 W32-11, DD-2 DD-5 DD-6 |
| `nw1` SMB client | Network drives: Map/Disconnect Network Drive (FM-36), UNC paths, SMB1/CIFS client for Windows 9x/Samba shares, plus the client part of NW-1…NW-13 |
| `nw2` SMB server and browsing | File and printer sharing (NW-12), Network Neighborhood browsing (NetBIOS name service/browser), the Sharing tab, and the server part of NW-1…NW-13 |
| `cp` Control Panel | CP-3 CP-4 CP-5 CP-8 CP-9 CP-12 CP-13 CP-14 CP-15 CP-19 |
| `mm` Multimedia | MM-3 MM-4 MM-6 MM-7 MM-8 MM-9 MM-10 |
| `dos` DOS | DOS-3 DOS-6 DOS-8 DOS-9 DOS-10 DOS-11 DOS-12 (complete PIF settings), CB-5 copy/paste in DOS windows |
| `pwst` Power, storage, display settings | PW-1 PW-2 PW-6 PW-7 PW-8, ST-8 ST-10 ST-11 ST-12 ST-14 ST-15 (Defragmenter, ScanDisk surface scan, Disk Cleanup and the rest), DS-1 DS-4 DS-5 DS-9 |
| `pr` Printing | PR-3 spooler with EMF, queue window, pause/cancel/purge and deferred printing; PR-4 PR-5 PR-6; CB-8 Clipboard Viewer |

## For every lane

1. Read each row and its sources. Research the Windows 98 behaviour (Resource Kit, Microsoft documentation) and record it in `docs/validation/fx-bc-<lane>.md`.
2. Implement the complete behaviour, reusing the existing toolkit, shell and kernel services. Large upstream components are allowed and their notices must be kept: Samba-compatible protocol code, ntfs-3g, Wine. Follow the licence rules in AGENTS.md: all licences are allowed, keep every notice.
3. Host tests that fail on the old code, UI frames through the real toolkit with frame review, and i686 compilation. ABI oracle rows for every new record.
4. Update the inventory rows to their new state, with evidence.
5. Rules of `launch-codex.sh`. Host tests only (`nice -n 19`). List the QEMU checks the lead must run. Report in `build/codex/fx-bc-<lane>.md`.
