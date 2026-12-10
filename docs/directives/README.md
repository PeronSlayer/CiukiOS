# Directives

A directive is the written task the lead gives an implementer for one bounded
piece of work (owner rule of 2026-10-10: Claude directs, reviews, integrates and
runs the QEMU and hardware evidence; the implementer writes the code in its own
worktree). Each directive names its contract, the files it may touch, the
interfaces it must respect, the host tests it must deliver and how it is accepted.

## What stays here

A directive stays only while something that stays in the tree cites it as a
contract or specification: `AGENTS.md`, a design record in [`../design/`](../design/README.md),
source or test code, a configuration file, the development diary, or another
directive that stays. The directive of a running lane lives in that lane's worktree
until the lead merges it.

Directives of finished work were removed on 2026-12-10 (fx-hygiene); their outcome is
in the matching record in [`../validation/`](../validation/README.md) and in the
development diary. Read a removed directive with
`git log --all --diff-filter=D -- docs/directives/<name>.md` and
`git show <commit>^:docs/directives/<name>.md`. Validation records mark such paths
"in git history".

| Directive | Kept because |
| --- | --- |
| [f0-01-review-fixes](f0-01-review-fixes.md) — Directive f0-01: fixes from the review of commit 2003adb | cited by `dev_diary/2026-10-10-02-revisione-2003adb-e-direttiva-f0-01.md` |
| [f0-20-system-stalls-attribution](f0-20-system-stalls-attribution.md) — f0-20 — Whole-system stalls on the T23: USB workers idle for 9 s, desktop without frames for 2-6… | cited by `docs/design/research/kernel-latency-2026-10-14.md` |
| [f0-42-windows-98-class-resource-management-audit-and-contract](f0-42-windows-98-class-resource-management-audit-and-contract.md) — f0-42 — Windows 98/ME-class management of disk, memory, cache and real-time: research, gap audit… | named by `AGENTS.md` |
| [f0-42b-research-closure-windows-98-resource-kit-media](f0-42b-research-closure-windows-98-resource-kit-media.md) — f0-42b — research closure of the seven historical questions with the owner's Windows 98 Resource… | named by `AGENTS.md` |
| [f1-102-universal-peripheral-drivers-census](f1-102-universal-peripheral-drivers-census.md) — f1-102 — Universal peripheral drivers: census of input, serial, parallel, game port, floppy, USB,… | cited by `docs/design/peripheral-driver-coverage.md` |
| [f1-119-yamaha-ds-xg](f1-119-yamaha-ds-xg.md) — f1-119 — Yamaha DS-XG (YMF724/740/744/754) PCM engine with its microcode | cited by `docs/design/f1-119-yamaha-ds-xg.md` |
| [f1-120-trident-4dwave-ali-m5451](f1-120-trident-4dwave-ali-m5451.md) — f1-120 — Trident 4DWave DX/NX and ALi M5451 PCM engines | cited by `docs/design/f1-120-audio-engines.md` |
| [f1-20-generic-pc-baseline](f1-20-generic-pc-baseline.md) — Directive f1-20: generic PC baseline — assembled desktops of the era | cited by `docs/design/hardware-baseline.md` |
| [f1-24-framebuffer-write-combining](f1-24-framebuffer-write-combining.md) — f1-24 — Write-combining for the linear framebuffer (MTRR) and repaint cost measurement | cited by `docs/design/framebuffer-write-combining.md` |
| [f1-43-usb-mass-storage](f1-43-usb-mass-storage.md) — f1-43 — USB mass storage: sticks and external drives as removable volumes | cited by `docs/design/usb-contract.md` |
| [f1-71-shared-pci-interrupts](f1-71-shared-pci-interrupts.md) — f1-71 — Shared PCI interrupt lines: USB and network run in polling mode because the audio holds I… | cited by `dev_diary/2026-10-16-01-notte-diagnosi-cinque-pacchetti-immagine-e8dfd0cd.md` |
| [f2-102-video-driver-families-census](f2-102-video-driver-families-census.md) — f2-102 — Universal graphics driver families: census, licences and port plan (2D now, 3D input for… | cited by `docs/design/video-driver-families.md` |
| [f2-107-intel-i830-i915](f2-107-intel-i830-i915.md) — f2-107 — Native 2D driver: Intel i830/i845G/i855GM/i865G/i915G | cited by `docs/design/intel-ring-gtt-reservation.md` |
| [f2-122-chips-hiqv](f2-122-chips-hiqv.md) — f2-122 — Native 2D driver: Chips & Technologies HiQV (laptops) | cited by `docs/design/chips-hiqv.md` |
| [f2-31-deskui-toolkit-files](f2-31-deskui-toolkit-files.md) — Directive f2-31: desktop UI toolkit (`libdeskui`) and the Files application | cited by `docs/design/f2-acceptance.md` |
| [f2-32-ciuknote](f2-32-ciuknote.md) — Directive f2-32: CiukNote text editor | cited by `docs/design/f2-acceptance.md` |
| [f2-34-window-resize](f2-34-window-resize.md) — Directive f2-34: window resizing in the desktop protocol and toolkit | cited by `dev_diary/2026-10-12-02-correzioni-ui-giochi-f3-07.md` |
| [f2-35-retro-namespace](f2-35-retro-namespace.md) — f2-35 — Retro namespace: Programs, Documents, System and Games on C:\ (owner decision 2026-10-12) | cited by `dev_diary/2026-10-12-03-decisioni-identita-namespace-retro.md` |
| [f2-36-files-computer-view](f2-36-files-computer-view.md) — f2-36 — Files: "Computer" view with drive letters, retro folder names, hidden system nodes (owner… | cited by `dev_diary/2026-10-12-03-decisioni-identita-namespace-retro.md` |
| [f2-65-desktop-present-on-change-and-demo-input-coalescing](f2-65-desktop-present-on-change-and-demo-input-coalescing.md) — f2-65 — Desktop presents only on change in the interaction stage; demo coalesces queued input (re… | cited by `dev_diary/2026-10-15-02-correzioni-mattina-15-ottobre.md` |
| [f3-08-review-fixes](f3-08-review-fixes.md) — f3-08 — Fixes from the kernel review of 169dde64..af6369cd (before the 0.9.0 hardware image) | cited by `dev_diary/2026-10-12-02-correzioni-ui-giochi-f3-07.md` |
| [f3-13-dosbox-loading-and-speed](f3-13-dosbox-loading-and-speed.md) — f3-13 — DOS Box: hide the DOS boot, show a loading window, and make DOOM fast on the T23 | cited by `docs/design/f3-acceptance.md` |
| [f3-14-dos-speed-t23](f3-14-dos-speed-t23.md) — f3-14 — DOS games very slow on the T23: read the f3-13 performance records and remove the cost | cited by `docs/design/research/dos-vm-video-2026-10-14.md` |
| [f3-16-vga-planar-direct-window](f3-16-vga-planar-direct-window.md) — f3-16 — DOOM at 10 fps on the T23: planar VGA (Mode Y) must run through the direct window without… | cited by `docs/design/research/dos-vm-video-2026-10-14.md` |
| [f3-19-dos-window-video-fast-paths](f3-19-dos-window-video-fast-paths.md) — f3-19 — DOS window video: VGA port fast path, Mode X/Y presenter and protected-mode bursts (resea… | cited by `docs/design/f3-acceptance.md` |
| [f3-21-display-worker-for-fullscreen-requests](f3-21-display-worker-for-fullscreen-requests.md) — f3-21 — Queued DOS full-screen requests must be serviced without a prior display mode switch (QEM… | cited by `dev_diary/2026-10-15-02-correzioni-mattina-15-ottobre.md` |
| [f3-49-vmm-dos-file-api](f3-49-vmm-dos-file-api.md) — f3-49 — VMM DOS file services, shared VFS identity and bounded continuations | cited by `tests/host/dos/README.md` |
| [f3-50-ciukidos-vmm-hook-fcb-nls](f3-50-ciukidos-vmm-hook-fcb-nls.md) — f3-50 — CiukiDOS handoff, coherent DOS internals, FCB services and CP437 NLS | cited by `tests/host/dos/README.md` |
| [f3-51-dos-conformance-games-and-fallback](f3-51-dos-conformance-games-and-fallback.md) — f3-51 — DOS differential closure, unchanged games, performance and opt-in FreeDOS | cited by `tests/host/dos/README.md` |
| [f3-56-unified-dos-binding-fcb-nls](f3-56-unified-dos-binding-fcb-nls.md) — f3-56 — Unified CiukiDOS binding, ROM gates, lifecycle, FCB and CP437 | cited by `docs/design/unified-dos-contract.md` |
| [f3-57-unified-dos-vmm-file-channel](f3-57-unified-dos-vmm-file-channel.md) — f3-57 — Unified DOS local IFS channel and unchanged conformance closure | cited by directive `f3-56-unified-dos-binding-fcb-nls.md` |
| [f3-60-remove-bundled-wolfenstein-shareware](f3-60-remove-bundled-wolfenstein-shareware.md) — f3-60 — remove the bundled Wolfenstein 3D shareware from the image (licence: Apogee VENDOR.DOC §3… | cited by `dev_diary/2026-10-21-05-decisione-wolfenstein-resta-preinstallato.md` |
| [f4-00-audio-media-contract-draft](f4-00-audio-media-contract-draft.md) — Directive f4-00: draft the F4 contract (audio, media, shared volumes, optical media, NTFS read-only) | cited by `docs/design/f4-audio-media-contract.md` |
| [f4-01-native-audio-ac97](f4-01-native-audio-ac97.md) — Directive f4-01: native audio API, kernel mixer and Intel ICH AC'97 backend (QEMU AC97 twin) | cited by `docs/design/f4-acceptance.md` |
| [f4-02-atapi-iso9660](f4-02-atapi-iso9660.md) — Directive f4-02: ATAPI PIO, ISO 9660/Joliet read-only mounts and the read-only filesystem interface | cited by `docs/design/f4-acceptance.md` |
| [f4-03-ntfs-ro-library](f4-03-ntfs-ro-library.md) — Directive f4-03: NTFS read-only library (`ntfs_ro`) with host fixtures | cited by `docs/design/f4-acceptance.md` |
| [f4-04-ntfs-vfs-cache-slots](f4-04-ntfs-vfs-cache-slots.md) — Directive f4-04: NTFS read-only mounts through `fs_ro` and optical cache slots on demand | cited by `docs/design/f4-acceptance.md` |
| [f4-05-vm-audio-output](f4-05-vm-audio-output.md) — Directive f4-05: DOS VM audio output (SB16 PCM, direct DAC and OPL3 into the kernel mixer) | cited by `docs/design/f4-acceptance.md`, `src/kernel/audio/vm_source.c`, `src/kernel/include/ciuki/audio_vm.h` |
| [f4-07-music-player](f4-07-music-player.md) — f4-07 — Music Player and the Image Viewer in the Programs menu | cited by `docs/design/music-player.md` |
| [f4-08-ac97-t23-silent](f4-08-ac97-t23-silent.md) — f4-08 — No sound on the T23: AC'97 bring-up on real hardware | cited by `docs/design/f4-acceptance.md` |
| [f4-09-ac97-cs4297a-stop-unproved](f4-09-ac97-cs4297a-stop-unproved.md) — f4-09 — AC'97 on the T23: the bring-up fails with `error=-110 reason=stop_unproved` (Cirrus Logic… | cited by `docs/design/f4-acceptance.md` |
| [f4-10-ac97-cs4297a-codec-power](f4-10-ac97-cs4297a-codec-power.md) — f4-10 — AC'97 on the T23: the CS4297A never reports its analog sections ready | cited by `docs/design/f4-acceptance.md` |
| [f4-11-audio-drivers-second-set](f4-11-audio-drivers-second-set.md) — f4-11 — Audio drivers, second set: Ensoniq ES1370/ES1371 (AudioPCI, SB PCI 128), Sound Blaster 16… | cited by `docs/design/f4-audio-second-set.md` |
| [f5-01-native-ide-and-compiler](f5-01-native-ide-and-compiler.md) — f5-01 — Native development on CiukiOS: Tiny C Compiler on target, CiukIDE and the developer guide | cited by `docs/design/win32-personality-contract.md` |
| [f5-02-pe-toolchain-fixtures-census](f5-02-pe-toolchain-fixtures-census.md) — f5-02 (milestone A) — PE toolchain pins, fixture corpus and the provisional Win32 API census | cited by `docs/design/win16-subsystem-contract.md` |
| [f5-12b-mci-codecs-avi-cdaudio](f5-12b-mci-codecs-avi-cdaudio.md) — f5-12B — MCI (`waveaudio`, `sequencer`, `avivideo`, `cdaudio`), ACM with IMA/MS ADPCM, VfW/AVI wi… | cited by `docs/design/f4-audio-media-contract.md` |
| [f5-14b-wine-upper-dlls-pe-builds](f5-14b-wine-upper-dlls-pe-builds.md) — f5-14B — reused upper DLLs from the pinned Wine 10.0: reproducible PE builds of the P4 installer… | cited by directive `f6-26-directplay.md` |
| [f5-17b-acceptance-suite-runner-titles](f5-17b-acceptance-suite-runner-titles.md) — f5-17B — acceptance suite, part B: QEMU runner integration of the f5-17A design (fixture disk and… | cited by `scripts/test/win32_evidence.py` |
| [f5-19-win16-subsystem-contract](f5-19-win16-subsystem-contract.md) — f5-19 (contract) — Win16 subsystem inside F5: contract before code (owner decision 2026-10-14: fu… | cited by `docs/design/win16-subsystem-contract.md` |
| [f5-19a-win16-host-foundations](f5-19a-win16-host-foundations.md) — f5-19a — Win16 host-side foundations: NE parser, relocator and resources, synthetic NE fixtures,… | cited by `docs/design/win16-subsystem-contract.md` |
| [f5-19p-win16-p0-dispositions](f5-19p-win16-p0-dispositions.md) — f5-19P — Win16 P0 handoff dispositions (document only): proposals for C01, C02, G01, G02, G04 and… | cited by `dev_diary/2026-10-20-03-decisione-segmenti-32-bit-win16.md`, `docs/design/win16-subsystem-contract.md` |
| [f6-01-nic-drivers](f6-01-nic-drivers.md) — f6-01 — NIC drivers on the registry: Intel 8255x (e100), RTL8139, NE2000 PCI | cited by `docs/design/network-contract.md` |
| [f6-02-network-tray-icon](f6-02-network-tray-icon.md) — f6-02 — Network state for the desktop: `/dev/net` and the tray icon | cited by `docs/design/network-contract.md` |
| [f6-10-lwip-sys-arch-sockets](f6-10-lwip-sys-arch-sockets.md) — f6-10 — lwIP 2.2.1 in the kernel: `sys_arch`, netif on the F6 driver boundary, native sockets 78–… | cited by `docs/design/netsurf-port-plan.md` |
| [f6-13-netsurf-port-plan](f6-13-netsurf-port-plan.md) — f6-13 — NetSurf 3.11 port plan: dependency audit, fetcher on native sockets with BearSSL, framebu… | cited by `docs/design/netsurf-port-plan.md` |
| [f6-26-directplay](f6-26-directplay.md) — f6-26: DirectPlay for Win32 games (TCP/IP and IPX service providers, lobby) | cited by `docs/design/directplay.md` |
| [f6-27-lan-round2](f6-27-lan-round2.md) — f6-27: LAN round 2: Windows 98 framing default, DirectPlay IPX provider, DirectPlay completion | cited by `docs/design/directplay.md` |
| [f7-00-3d-acceleration-contract](f7-00-3d-acceleration-contract.md) — f7-00 — 3D acceleration contract: the SuperSavage/Savage4 engine driven natively | cited by `docs/design/f7-3d-acceleration-contract.md` |
| [f7-11-full-size-admission](f7-11-full-size-admission.md) — f7-11: Savage full-size render targets and qualification gate | cited by `docs/design/savage-fullsize-admission.md` |
| [f7-13-probe-boot](f7-13-probe-boot.md) — f7-13: the Savage boot probe must never block startup (T23 trial, image 5bb73dba) | cited by `docs/design/os-feature-inventory.md` |
| [f7-14-native-gl-hardware](f7-14-native-gl-hardware.md) — f7-14: native OpenGL programs on the hardware 3D path (Graphics Demo consumer) | cited by `docs/design/f7-3d-acceleration-contract.md`, `docs/design/graphics-demo.md`, `docs/design/opengl-software.md` |
| [f7-15-modes-vram](f7-15-modes-vram.md) — f7-15: Savage 3D on the T23's real configuration (desktop 1024x768x32, 15.5 MB VRAM, games changi… | cited by `docs/design/savage-modes-vram.md` |
| [f7-20-other-families](f7-20-other-families.md) — f7-20: 3D for the other GPU families with drivers (research and contract amendment) | cited by `docs/design/f7-3d-acceleration-contract.md`, `docs/design/f7-family-vmware-svga3d.md` |
| [f7-22-intel-i830](f7-22-intel-i830.md) — f7-22: hardware 3D backend for Intel 830M/845G/852GM/855GM/865G (i830-class integrated graphics) | cited by `docs/design/f7-family-intel-i830.md` |
| [f7-24-ati-radeon](f7-24-ati-radeon.md) — f7-24: hardware 3D backend for ATI Radeon R100 (7000/7200/7500, Mobility M6/M7) and R200 (8500/90… | cited by `docs/design/f7-family-ati-radeon.md` |
| [f7-25-matrox-g](f7-25-matrox-g.md) — f7-25: hardware 3D backend for Matrox G200/G400/G450/G550 | cited by `docs/design/f7-family-matrox-g.md` |
| [f7-27-ati-mach64](f7-27-ati-mach64.md) — f7-27: hardware 3D backend for ATI Rage Pro / Rage LT Pro / Rage Mobility (mach64 setup engine) | cited by `docs/design/f7-family-ati-mach64.md` |
| [f7-29-sis-300](f7-29-sis-300.md) — f7-29: hardware 3D backend for SiS 300/305, 540 and 630 (SiS 300 generation); SiS 315/330 stay so… | cited by `docs/design/f7-family-sis-300.md` |
| [f7-30-r2](f7-30-r2.md) — f7-30 round 2: the VIA Unichrome 3D backend on the unified family harness | cited by `docs/design/f7-family-via-unichrome.md` |
| [f7-30-via-unichrome](f7-30-via-unichrome.md) — f7-30: hardware 3D backend for VIA Unichrome (CLE266, KM400, K8M800, PM800/CN400) | cited by `docs/design/f7-family-via-unichrome.md` |
| [f7-31-vmware-svga3d](f7-31-vmware-svga3d.md) — f7-31: SVGA3D backend for the VMware SVGA II device (VirtualBox VMSVGA and VMware guests) | cited by `docs/design/f7-family-vmware-svga3d.md` |
| [f7-32-s3-virge](f7-32-s3-virge.md) — f7-32 (optional, last): hardware 3D backend for S3 ViRGE / DX / GX / GX2 / MX (S3d engine) | cited by `docs/design/f7-family-via-unichrome.md` |
| [f7-unify](f7-unify.md) — f7-unify: one GPU family harness for Savage, Radeon, Matrox, Mach64 and VMware | cited by `docs/design/f7-3d-acceleration-contract.md` |
| [f9-00-cd-setup-contract-rework](f9-00-cd-setup-contract-rework.md) — f9-00 — Setup CD: contract rework after the Codex plan review (plan, f9-01…f9-06 directive texts;… | cited by `docs/design/cd-setup-plan.md` |
| [f9-01-cd-media-and-boot](f9-01-cd-media-and-boot.md) — f9-01 — Setup CD: ISO 9660 media build, El Torito hard-disk-emulation boot image, Setup-mode kern… | cited by `dev_diary/2026-10-21-06-approvazione-piano-setup-cd.md` |
| [f9-02-native-disk-tools](f9-02-native-disk-tools.md) — f9-02 — Setup CD: raw disk nodes with the destination lease, and `sdk/libdisk` (MBR, FAT32 format… | cited by `dev_diary/2026-10-21-06-approvazione-piano-setup-cd.md` |
| [fx-acc-selftest](fx-acc-selftest.md) — fx-acc-selftest: the self-test boot as an acc-t23 case on QEMU | cited by directive `fx-area-selftest.md` |
| [fx-accept](fx-accept.md) — fx-accept: automated acceptance of the owner's trial list on QEMU qemu-t23 | cited by `docs/design/test-architecture.md`, `scripts/test/acceptance.py`, `scripts/test/acceptance.sh` |
| [fx-accessories1](fx-accessories1.md) — fx-accessories1: Clipboard Viewer (AX-10) and Quick View (FM-32) | cited by `docs/design/quick-view.md` |
| [fx-agpport](fx-agpport.md) — fx-agpport — AGP GART (Linux agpgart port) for Mesa Savage textures and DMA, plus upstream frame… | cited by `docs/design/mesa-drm-port.md`, `src/kernel/include/ciuki/agp.h` |
| [fx-anim3d](fx-anim3d.md) — fx-anim3d — window animations of maximised windows through the 3D engine (2026-11-22 02:45) | cited by `docs/design/mesa-drm-port.md`, `docs/design/window-animations.md` |
| [fx-animfluid](fx-animfluid.md) — fx-animfluid — window animations that carry the window, no desktop stalls, fast logon/screen load… | cited by `docs/design/framebuffer-write-combining.md`, `docs/design/taskbar-start-customization.md`, `docs/design/window-animations.md` |
| [fx-area-selftest](fx-area-selftest.md) — fx-area-selftest — automated runtime proof of every inventory area on the trial machine (owner 20… | cited by `apps/areatest/areatest_main.c`, `apps/sshd/shell/areatest.c`, `config/area-selftest.lst` |
| [fx-areas](fx-areas.md) — fx-areas — complete the OS by area, proven on the trial machine (owner 2026-11-19 12:53) | cited by `config/area-selftest.lst`, `docs/design/area-selftest.md` |
| [fx-browser2-cssmath](fx-browser2-cssmath.md) — fx-browser2-cssmath — CSS math functions | cited by `tests/host/netsurf/test_browser2.py (glob)` |
| [fx-browser2-grid](fx-browser2-grid.md) — fx-browser2-grid — CSS Grid layout | cited by `tests/host/netsurf/test_browser2.py (glob)` |
| [fx-browser2-js](fx-browser2-js.md) — fx-browser2-js — QuickJS-ng JavaScript engine | cited by `sdk/netsurf/patches/0040-fx-browser2-js.patch` |
| [fx-browser2-replaced](fx-browser2-replaced.md) — fx-browser2-replaced — replaced elements and images | cited by `tests/host/netsurf/test_browser2.py (glob)` |
| [fx-browser2-ui](fx-browser2-ui.md) — fx-browser2-ui — browser chrome in the CiukiOS design language | cited by `tests/host/netsurf/test_browser2.py (glob)` |
| [fx-browser2-visual](fx-browser2-visual.md) — fx-browser2-visual — visual CSS | cited by `tests/host/netsurf/test_browser2.py (glob)` |
| [fx-browser2-webfonts](fx-browser2-webfonts.md) — fx-browser2-webfonts — downloadable web fonts | cited by `tests/host/netsurf/test_browser2.py (glob)` |
| [fx-browser2-wpe](fx-browser2-wpe.md) — fx-browser2-wpe — WebKit WPE feasibility gate | cited by `tests/host/netsurf/test_browser2.py (glob)` |
| [fx-browser2](fx-browser2.md) — fx-browser2 — a modern-web-capable browser for CiukiOS (owner 2026-11-18 12:16), plan then implem… | cited by `tests/host/netsurf/test_browser2.py (parent of the fx-browser2-* stages)` |
| [fx-classaudit](fx-classaudit.md) — fx-classaudit: audit the defect classes found on the T23 on 2026-10-27 | cited by `docs/design/f4-acceptance.md`, `docs/design/os-feature-inventory.md` |
| [fx-d3dsav](fx-d3dsav.md) — fx-d3dsav — Direct3D through wined3d qualified on the S3 SuperSavage, open to every D3D client (2… | cited by `docs/design/direct3d-savage-qualification.md`, `third_party/wine9-d3d/README.md` |
| [fx-deskaccel](fx-deskaccel.md) — fx-deskaccel — desktop composited through the 2D engine when available (owner 2026-11-18 23:04) | cited by `docs/design/desktop-acceleration.md`, `docs/design/window-animations.md` |
| [fx-doomwin](fx-doomwin.md) — fx-doomwin: DOOM in a window on the T23, sequencer plane selects and debug traps (T23 trial 6c3b7… | cited by `docs/design/research/dos-vm-video-2026-10-14.md`, `tests/host/dosvm_doomwin_test.inc` |
| [fx-dosfromwin](fx-dosfromwin.md) — fx-dosfromwin — DOS programs started from Windows programs (installers, launchers) run like Windo… | cited by `tests/win32/fixtures/installers/compat.c` |
| [fx-dosmem](fx-dosmem.md) — fx-dosmem: the DOS prompt block fell below the conventional-memory floor (0x8E56 against 0x8E80) | cited by `docs/design/dos-dpmi-contract.md`, `docs/design/unified-dos-contract.md` |
| [fx-dosperf](fx-dosperf.md) — fx-dosperf: a DOS program writes to C: at disk speed | cited by `docs/design/os-feature-inventory.md` |
| [fx-dosvideo](fx-dosvideo.md) — fx-dosvideo — DOS game cinematics play smoothly (owner 2026-11-19 09:20) | cited by `tests/host/dosvm_dosvideo2_test.inc` |
| [fx-duke3d](fx-duke3d.md) — fx-duke3d: Duke Nukem 3D shareware among the pre-installed demo games | cited by `config/cd-components.json` |
| [fx-emmhigh](fx-emmhigh.md) — fx-emmhigh: load CIUKIEMM.SYS high (DEVICEHIGH) in the CiukiDOS box | cited by `docs/design/dos-dpmi-contract.md`, `docs/design/unified-dos-contract.md` |
| [fx-exeicons](fx-exeicons.md) — fx-exeicons: programs, shortcuts and media show their own icons automatically | cited by `docs/design/file-icons.md` |
| [fx-exitcost](fx-exitcost.md) — fx-exitcost: a DOS VM exit costs 10–70 µs on the T23 (DOS games slow) | cited by `tests/host/dosvm_exitcost_test.inc` |
| [fx-gameport](fx-gameport.md) — fx-gameport: a DOS game without a joystick starts as on a PC with an empty game port | cited by `src/kernel/vm/dosvm_irq.inc` |
| [fx-hlacc3](fx-hlacc3.md) — fx-hlacc3 — Half-Life after installation: Start-menu folder, CD-key prompt, intro and play in acc… | cited by `apps/areatest/game_quit.inc` |
| [fx-inst-acceptance](fx-inst-acceptance.md) — fx-inst-acceptance — one automated case per installer family (host census + QEMU installers tier) | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-dxredist](fx-inst-dxredist.md) — fx-inst-dxredist — DirectX redistributables (DXSETUP/DSETUP 3–9.0c) and DirectX version checks, c… | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-engines](fx-inst-engines.md) — fx-inst-engines — the 32-bit installer engines to a completed install: NSIS, Wise, IExpress/wextr… | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-ikernel](fx-inst-ikernel.md) — fx-inst-ikernel — InstallShield 5.5, 6.x, 7.x (IKernel), InstallShield Express and InstallShield'… | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-msi](fx-inst-msi.md) — fx-inst-msi — Windows Installer 1.1/2.0 (MSI) as on Windows 98 SE with InstMsiA 2.0 | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-shellreboot](fx-inst-shellreboot.md) — fx-inst-shellreboot — what installers do to the shell and at restart, audited family by family | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-sysfacts-r2](fx-inst-sysfacts-r2.md) — fx-inst-sysfacts round 2 (upd12) | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-sysfacts](fx-inst-sysfacts.md) — fx-inst-sysfacts — the Windows 98 SE system surface installers probe (DLLs, exports, version reso… | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-inst-win16](fx-inst-win16.md) — fx-inst-win16 — 16-bit installer families on the Win16 host: InstallShield 3, Wise 16, MS Setup T… | cited by `scripts/test/installer_cases.py (glob)` |
| [fx-netsurf2](fx-netsurf2.md) — fx-netsurf2: NetSurf remaining browser gaps (NW-8) | cited by `docs/design/browser-fx-netsurf2.md` |
| [fx-nsmodern](fx-nsmodern.md) — fx-nsmodern: NetSurf and modern sites (alcybercloud.it, eduke32logs.alcybercloud.it) | cited by `docs/design/netsurf-modern-sites.md` |
| [fx-nsresponsive](fx-nsresponsive.md) — fx-nsresponsive — the browser never freezes the system; right-click menu (owner 2026-11-19 09:16,… | cited by `tests/host/netsurf/test_responsive.py` |
| [fx-powerdisp](fx-powerdisp.md) — fx-powerdisp — brightness, display management and battery status (upd10) | cited by `docs/design/power-display.md` |
| [fx-raptorkbd](fx-raptorkbd.md) — fx-raptorkbd: Raptor's Choose Difficulty dialog ignores Enter | cited by `docs/design/execution-abi.md` |
| [fx-selftest](fx-selftest.md) — fx-selftest: one unattended T23 self-test boot for the hardware-only paths | cited by `docs/design/self-test.md` |
| [fx-selftest2](fx-selftest2.md) — fx-selftest2: the real-hardware self-test checks the basics a working OS must keep | cited by `docs/design/self-test.md` |
| [fx-shell-gaps6](fx-shell-gaps6.md) — fx-shell-gaps6: pointer schemes and animated cursors (WM-21), topmost windows for native programs… | cited by `docs/design/native-topmost.md` |
| [fx-sshfix](fx-sshfix.md) — fx-sshfix — review findings on the remote logon session and the console bridge (2026-11-21) | cited by `docs/design/ssh-admin.md`, `tests/host/security/credentials_test.c`, `tests/host/sshd/spawn_test.c` |
| [fx-threadprio](fx-threadprio.md) — fx-threadprio — native thread priorities (POSIX) so background workers never compete with the cursor | cited by `sdk/netsurf/port/responsive.h` |
| [fx-uaccounts-r2](fx-uaccounts-r2.md) — fx-uaccounts round 2: review findings on the Control Panel job adoption | cited by `docs/design/os-feature-inventory.md` |
| [fx-w32console-r2](fx-w32console-r2.md) — fx-w32console round 2: event-driven console, lead decisions | cited by `docs/design/win32-console.md` |
| [fx-wgate](fx-wgate.md) — fx-wgate: a slow flush never makes a volume read-only | cited by `docs/design/os-feature-inventory.md` |
| [g1-g6-os-gaps-batch-1](g1-g6-os-gaps-batch-1.md) — OS feature gaps, batch 1 (G1–G6 of the fx-20 inventory) | cited by `docs/design/desktop-shell.md`, `docs/design/execution-abi.md`, `docs/design/file-properties.md` |
| [g13-g16-os-gaps-batch-3](g13-g16-os-gaps-batch-3.md) — OS feature gaps, batch 3 (G13–G16 of the fx-20 inventory) | cited by `docs/design/common-dialogs.md`, `docs/design/desktop-rendering-architecture.md`, `docs/design/execution-abi.md` |
| [g17-g32-os-gaps-batches-4-5](g17-g32-os-gaps-batches-4-5.md) — OS feature gaps, batches 4–5 (G17–G32 of the fx-20 inventory) | cited by `docs/design/accessibility.md`, `docs/design/accessories-completion.md`, `docs/design/system-tools.md` |
| [g7-g12-os-gaps-batch-2](g7-g12-os-gaps-batch-2.md) — OS feature gaps, batch 2 (G7–G12 of the fx-20 inventory) | cited by `docs/design/desktop-rendering-architecture.md`, `docs/design/power-policy.md`, `docs/design/startup-recovery.md` |
| [runner-02-usb-devices](runner-02-usb-devices.md) — runner-02 — QEMU runner: USB host controllers and HID devices in profiles, i8042 off | cited by `tests/suites/f1-usb.json` |
| [sec-contract](sec-contract.md) — sec-contract: reconcile the two halves of the user security contract | cited by `docs/design/user-security-contract.md`, `docs/design/user-security-kernel.md`, `docs/design/users-and-logon.md` |
| [sec-kernel](sec-kernel.md) — sec-kernel: user security contract — Kernel enforcement part | cited by `docs/design/user-security-kernel.md` |
| [sec-lead-decisions](sec-lead-decisions.md) — sec-lead-decisions | cited by `dev_diary/2026-10-29-01-integrazioni-8-9-scadenza-avvio-sessione.md`, `docs/design/user-security-contract.md`, `docs/design/user-security-kernel.md` |
| [sec-model](sec-model.md) — sec-model: user security contract — Accounts, logon, Setup, user interface and Win32 part | cited by `docs/design/user-security-contract.md` |
| [sec-user-06](sec-user-06.md) — sec-user-06: runtime evidence preparation for the security programme | cited by `docs/design/test-architecture.md` |
| [second-parts-2026-10-24](second-parts-2026-10-24.md) — Second parts of the OS feature items (2026-10-24) | cited by `docs/design/power-policy.md`, `docs/design/wordpad.md` |
| [t23-423b803a-trial-fixes](t23-423b803a-trial-fixes.md) — T23 trial of preview image 423b803a: four recurring problems | cited by `docs/design/local-time.md` |
| [t23-9a60215f-trial-fixes](t23-9a60215f-trial-fixes.md) — T23 trial of preview image 9a60215f: five corrective directives | cited by directive `t23-423b803a-trial-fixes.md` |
| [t23-e831e685-trial-fixes](t23-e831e685-trial-fixes.md) — T23 trial of preview image e831e685: complete fixes and the operating-system feature inventory | cited by `docs/design/shell-drag-drop.md` |
| [t23-f441c5bd-trial-fixes](t23-f441c5bd-trial-fixes.md) — T23 trial of preview image f441c5bd: seven fixes | cited by `docs/design/f3-acceptance.md` |
