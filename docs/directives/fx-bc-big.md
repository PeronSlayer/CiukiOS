# fx-bc-big: Win16, Direct3D through wined3d, NTFS write for the 1.0 beta (owner decision 2026-11-05)

- **Written:** 2026-11-05 23:45 by the lead.
- **Implementers:** Codex `gpt-6.1-sol` (effort `xhigh`) and Claude agents. Each lane has its own worktree, `/home/peronslayer/Desktop/CiukiOS-wt-fx-bc-<lane>`, branched from `wt/beta-img26`.
- **Owner decision 2026-11-05 23:38:** these three blocks move into the 1.0 beta. They replace the earlier post-beta decisions of 2026-10-20: Win16 after the beta, and Direct3D through wined3d after the beta.

## Lanes

1. **`w16rt`** — Win16 runtime. Implement f5-19b (`docs/directives/f5-19b-win16-host-runtime.md`): ABI header wave 0, selector manager, NE instantiation and loader, heaps and thunk tables, the kernel 16-bit execution context and launch classification. Follow `docs/design/win16-subsystem-contract.md`, which includes the f5-19a NE parser and the P dispositions. First check what already exists under `sdk/win16` and continue from it.
2. **`w16ui`** — Win16 USER/GDI/KERNEL API surface (f5-19c). Message and structure conversion to the Win32 USER/GDI implementation; the common Win16 exports (KERNEL, USER, GDI, SHELL, COMMDLG, MMSYSTEM, VER, TOOLHELP) at the level the contract requires to run Windows 3.1 programs and installers; f5-19d containment; f5-19e 32-bit segments. Coordinate through the frozen `abi16.h` of lane `w16rt`: if it is not frozen yet, write against the contract's P9 interfaces and adapt at merge.
3. **`d3d`** — Direct3D through wined3d. Build Wine's `wined3d`, `d3d8`, `d3d9` and `ddraw` (with its D3D devices) as PE DLLs. Use the existing Wine upper-DLL pipeline (`config/wine-upper.json`, `docs/directives/f5-14b-*.md`) over CiukiOS `opengl32` and the GDI/presenter path. Make them run on the qualified Savage hardware backend and on the software GL path. Add a host test with a D3D8/D3D9 fixture: device creation, a vertex/texture/z draw and present with a checksum. Report which DirectX 7/8/9 games' paths are covered.
4. **`ntfsw`** — NTFS write. Extend the read-only NTFS library and VFS (f4-03, f4-04) to full write support: create, write, extend, truncate, rename, delete, directories, attributes, timestamps; the LogFile and journal handling a Windows NT/2000/XP volume requires to stay consistent; refuse dirty or hibernated volumes. Port the write paths of ntfs-3g where that is the most reliable route, keeping its notices. Host tests on file-backed NTFS images created by mkntfs and verified by an independent `ntfsfix`/`ntfs-3g` read-back, plus power-cut tests.

## Rules

- Research primary sources first, and record links and decisions in `docs/validation/fx-bc-<lane>.md`.
- Host tests only (`nice -n 19`), with regressions that fail on the old code, i686 compilation and ABI oracle rows. Update the inventory and contract documents.
- Rules of `launch-codex.sh`. Report in `build/codex/fx-bc-<lane>.md`.
