# Design records

This folder holds the binding contracts and the design records of CiukiOS: research
against primary sources, decisions and interfaces, written before each piece of code.
A record stays while it is in force or documents decisions the code still follows.
Records marked *superseded* are kept for the decisions they document; their first
lines name the record that replaces them. Evidence (test runs, image hashes, hardware
logs) is in [`../validation/`](../validation/README.md); the work orders are in
[`../directives/`](../directives/README.md).

Subfolders: [`research/`](research/) holds dated research notes; [`win32-census/`](win32-census/README.md)
holds the Win32 import census read by `scripts/win32/*`. `unified-dos-licenses.tsv` is the
CiukiDOS licence ledger read by `scripts/unified_dos.py`.

## Test and hardware references

- [Test architecture](test-architecture.md)
- [Generic PC hardware baseline, compatibility matrix and hardware evidence ledger](hardware-baseline.md) (the per-ID support list is [`config/hardware-support.json`](../../config/hardware-support.json))
- [Private payloads](private-payloads.md): local programs that the image build installs only when a local manifest exists; they never go into a release
- [Unified CiukiDOS contract](unified-dos-contract.md): images carry only the unified CiukiDOS kernel (owner decision 2026-10-22)

## Step contracts and principal records

Ciuki VMM foundation contracts (approved 2026-10-09):

1. [Foundations transition](foundations-transition.md)
2. [Boot and memory](boot-memory.md)
3. [Execution and ABI](execution-abi.md)
4. [VFS and storage](vfs-storage-contract.md)
5. [DOS VMs and DPMI](dos-dpmi-contract.md)
6. [Device and firmware ownership](device-firmware-ownership.md)
7. [F0 acceptance](f0-acceptance.md)
8. [F1 acceptance](f1-acceptance.md) — drivers and disk
9. [Network foundations (F6)](network-foundations.md) — decision record

Windows 98/ME-class resource management:

- [Resource management contract](win98-class-resource-management.md) — disk cache, asynchronous I/O, FAT publication, memory ledger, memory objects, page replacement, swap file, priorities, interrupts and timers, DOS VM memory; accepted after cross-review 2026-10-19 ([audit](../validation/f0-42-resource-management-audit.md))

F0 and F1 design records:

- [Boot hardware check](hardware-check.md) — the H boot entry
- [Boot log publication and throughput](boot-log-publication.md)
- [USB host, HID and mass storage](usb-contract.md)
- [Optical drive binding](optical-drive-binding.md)
- [Framebuffer write combining](framebuffer-write-combining.md)
- [Universal display driver model](display-driver-model.md)
- [Savage 2D presentation](savage-2d.md)
- [Hardware ID database coverage](hardware-id-coverage.md)
- [Kernel latency research](research/kernel-latency-2026-10-14.md)

F2 contracts (approved 2026-10-10, dev diary 2026-10-10-05) and desktop records:

- [Execution and ABI — F2 extension](execution-abi.md#f2-extension-native-abi-version-1) — syscall numbers, binary layouts and process model
- [POSIX subset, libc and SDK](posix-subset.md) — newlib decision, paths, supported interfaces and application gate
- [F2 acceptance](f2-acceptance.md) — native-process, desktop and upstream-application evidence
- [Desktop shell bars and the Start orb](desktop-shell.md), [desktop folder](desktop-folder.md), [interaction audit](desktop-interaction-audit.md), [transient UI](ui-transients.md)
- [Desktop redraw pipeline](desktop-redraw-performance.md) and [rendering architecture](desktop-rendering-architecture.md)
- [Scalable fonts](fonts-contract.md), [system registry](registry-contract.md), [Terminal](terminal-contract.md), [Device Manager](device-manager.md)
- [CiukPaint](ciukpaint-native.md), [Graphics Demo](graphics-demo.md), [legacy 0.8 feature inventory](legacy-0.8-feature-inventory.md)
- [Operating-system feature inventory](os-feature-inventory.md) — the Windows 98-class feature set (cited), the CiukiOS status of each feature, and the prioritised gap list

F3 and F4 documents:

- [F3 acceptance](f3-acceptance.md) — DOS virtual machines, DPMI, video, audio state and workloads
- [Native SuperSavage DOS display provider](supersavage-fullscreen.md), [Quake shareware](quake-shareware.md), [DOS VM video research](research/dos-vm-video-2026-10-14.md)
- [F4 audio, media and shared volumes](f4-audio-media-contract.md) and [F4 acceptance](f4-acceptance.md)
- [Second audio transport set](f4-audio-second-set.md), [audio levels and hardware volume controls](f4-18-audio-levels.md), [system sounds](system-sounds.md), [system event sounds](f4-ui-sounds.md), [Music Player](music-player.md)

F5 documents (implemented Win32 paths; release-image compatibility qualification continues):

- [Win32 personality](win32-personality-contract.md) — Windows programs of 1996–2004: PE loader, kernel objects, memory, registry, DirectX, installers and compatibility tests
- [Win16 subsystem](win16-subsystem-contract.md) — implemented NE programs and installers; compatibility remains program-specific
- [Loadable graphics driver modules](kernel-modules.md) — one module per family, selected for present hardware, with per-device Disable
- [Browser and Microsoft Networks](network-gaps.md) — PAC, automatic dial-up, offline cache and Windows NT domain logon
- [Cross-process input and multimedia](win32-input-attachment.md) — input attachment, MIDI input/thru and DDE
- [Direct3D integration](direct3d-savage-qualification.md) — includes queries with live DirectDraw objects
- [Win32 layer research](research/win32-layer-2026-10-14.md), [PE tools and host evidence](win32-pe-host-evidence.md), [provisional compatibility matrix](win32-compatibility-matrix.md), [census](win32-census/README.md), [Wine 10.0 dependency audit](win32-wine-dependency-audit.md)
- [Presenter and display lease](f5-presenter-display.md), [user32 continuation boundary](f5-user32-continuation.md), [GDI engine](f5-gdi32-engine.md), [DirectDraw](f5-directdraw.md), [compatibility and diagnostics](f5-16-diagnostics.md), [acceptance tooling](f5-17-acceptance-tooling.md)

F6 and F7 contracts and early design records (current implementation and qualification in the overview):

- [F6 network contract](network-contract.md) and [NDIS miniport host](ndis-miniport-host-contract.md) (shelved)
- [F7 native Savage 3D](f7-3d-acceleration-contract.md) and [software OpenGL subset](opengl-software.md)

## Other design records by area

Every other record in this folder, by area. Titles are the records' own headings.

### Graphics, display and 3D drivers

- [Chips & Technologies HiQV native 2D port](chips-hiqv.md)
- [Cirrus GD54xx synchronous 2D port](cirrus-2d.md) (superseded)
- [Cirrus DDX port (fx-ddxcirrus)](cirrus-ddx-port.md)
- [Desktop composition through the 2D engine (fx-deskaccel)](desktop-acceleration.md)
- [Direct3D with legacy texture environments](direct3d-limited-texture-env.md)
- [Display appearance and DPI (G23)](display-appearance-and-dpi.md)
- [Display command semantics](display-command-semantics.md)
- [3dfx Voodoo family (f7-28)](f7-family-3dfx-voodoo.md)
- [ATI Mach64 (Rage Pro / LT Pro / Mobility) 3D backend (f7-27)](f7-family-ati-mach64.md)
- [ATI Radeon R100/R200 hardware 3D backend (f7-24)](f7-family-ati-radeon.md)
- [ATI Rage 128 family 3D backend (f7-23)](f7-family-ati-rage128.md)
- [Intel gen2 and gen3: complete hardware 3D (fx-i915)](f7-family-intel-gen2-gen3.md)
- [Intel 810/815 3D backend (f7-21)](f7-family-intel-i810.md)
- [Intel gen2 3D backend — Review round 1](f7-family-intel-i830.md) (superseded)
- [Matrox G200/G400/G450/G550 hardware 3D backend (f7-25)](f7-family-matrox-g.md)
- [fx-nvvieux implementation research (2026-11-26)](f7-family-nvidia-nv04-nv20.md)
- [F7 NVIDIA GeForce FX / GeForce 6 (NV30–NV4x): complete upstream 3D stack](f7-family-nvidia-nv30.md)
- [ATI Radeon R300/R350/RV350/RV380 and R420/R423/RV410: complete hardware 3D (fx-r300)](f7-family-radeon-r300.md)
- [S3 ViRGE family: X.Org DDX port (fx-s3virge)](f7-family-s3-virge.md)
- [SiS 300 generation: MMIO 3D backend](f7-family-sis-300.md)
- [VIA Unichrome 3D: verified PCI backend and boot qualification](f7-family-via-unichrome.md)
- [VMware SVGA II: SVGA3D (legacy VGPU9) fixed-function backend](f7-family-vmware-svga3d.md)
- [Fullscreen lifecycle (fx-fslife)](fullscreen-lifecycle.md)
- [GPU window regions: hardware OpenGL in a window (fx-glwindow)](gl-window-regions.md)
- [Historical GPU ports (fx-gpuhist)](gpu-historical-ports.md)
- [Shared GPU platform for complete upstream drivers (fx-gpuplat)](gpu-platform-complete.md)
- [Historical GPU source audit (fx-gpuarch)](gpu-source-archaeology.md)
- [Intel740 3D instruction grammar (fx-i740 round 2)](i740-3d-commands.md)
- [Intel i740 whole-DDX port contract (fx-ddxi740)](i740-ddx-port.md)
- [Intel DDX port contract (fx-ddxintel)](intel-ddx-port.md)
- [Intel legacy native 2D transports (f2-119)](intel-legacy-2d.md)
- [Intel i830–i915G ring and GTT reservation proposal](intel-ring-gtt-reservation.md)
- [Mach64 native 2D port (f2-114)](mach64-2d.md) (superseded)
- [Mach64 DDX port (fx-gap61, lane mach64ddx)](mach64-ddx-port.md)
- [Matrox G200–G550 native 2D port (f2-110)](matrox-2d.md)
- [Static Mesa and DRM port framework](mesa-drm-port.md)
- [Matrox G-series DDX port (fx-ddxmga)](mga-ddx-port.md)
- [NeoMagic native 2D port](neomagic-2d.md)
- [fx-nvvieux execution update (2026-11-26)](nouveau-complete-module-plan.md)
- [Nouveau DDX channel inventory](nouveau-ddx-methods.md)
- [Nouveau DDX 1.0.1 on the unified server](nouveau-ddx-port.md)
- [OpenChrome 0.6.0 DDX platform contract](openchrome-ddx-port.md)
- [OpenGL render3d adapter (f7-09)](opengl-render3d-backend.md)
- [Rage 128 DDX port (fx-ddxr128)](r128-ddx-port.md)
- [Radeon DDX port contract (fx-ddxradeon)](radeon-ddx-port.md)
- [F7 hardware transport and presentation](render3d-hardware-integration.md)
- [Riva 128 (NV3) native 2D](riva128-2d.md)
- [Riva 128 DDX port contract](riva128-ddx-port.md)
- [S3 Trio64 and ViRGE native 2D ports (f2-118)](s3-trio64-virge.md)
- [Savage 3D engine architecture (SuperSavage IX/C reference)](savage-3d-architecture.md)
- [Savage asynchronous PIO submission](savage-async-submission.md)
- [Savage DDX port](savage-ddx-port.md)
- [Qualified default pixel formats (f7-12)](savage-default-formats.md)
- [Savage family 3D: Savage3D, Savage/MX/IX, Savage4, ProSavage, Twister, ProSavage DDR](savage-family-3d.md)
- [Savage full-size admission (f7-11)](savage-fullsize-admission.md)
- [Savage target qualification and revocable cache (f7-15)](savage-modes-vram.md)
- [Savage frame CPU and attempt recovery](savage-q3fps.md)
- [SiS DDX port (fx-ddxsis)](sis-ddx-port.md)
- [SiS 315/330 3D command grammar (CiukiOS interoperability specification)](sis315-3d-commands.md)
- [3dfx native 2D port (f2-117)](tdfx-2d.md) (superseded)
- [3dfx DDX port (fx-gap61, lane tdfxddx)](tdfx-ddx-port.md)
- [Trident Blade / CyberBlade native 2D port](trident-blade-2d.md)
- [Trident Blade 3D command grammars (fx-tridentxp round 2)](trident-blade-3d-commands.md)
- [Trident DDX port](trident-ddx-port.md)
- [Generic VESA display driver: the X.Org VESA DDX port](vesa-ddx-port.md)
- [VIA UniChrome complete DRM module (fx-viadrm)](via-drm-complete.md)
- [VIA UniChrome native 2D port](via-unichrome.md)
- [Video driver families: census and port contract](video-driver-families.md)
- [VMware SVGA II synchronous FIFO backend](vmware-svga.md)
- [WGL swap control](wgl-swap-control.md)
- [GLU32 runtime](win32-glu.md)
- [Win32 software OpenGL (f7-07)](win32-opengl-software.md)
- [Window animations and the drag present cost (fx-deskmotion)](window-animations.md)
- [Wine 9 Direct3D platform port](wine9-direct3d-port.md)
- [xddx: the shared X server service contract for DDX ports](xddx.md)

### Audio and multimedia

- [DirectSound COM activation](directsound-com.md)
- [AC'97 chipset and codec qualification](f1-107-ac97-qualification.md)
- [EMU10K1 / original Audigy transport](f1-117-emu10k1.md)
- [Yamaha DS-XG PCM transport (f1-119)](f1-119-yamaha-ds-xg.md)
- [Trident 4DWave and ALi M5451 transports](f1-120-audio-engines.md)
- [CMI8338/8738 transport (f1-118)](f4-cmipci.md)
- [ESS Maestro PCM transport (f1-116)](f4-maestro.md)
- [Crystal PCI audio integration contract](fx-audiocrystal.md)
- [EMU10K1 / Audigy upstream transport contract](fx-audioemu10k1.md)
- [Baseline audio completion contract (fx-audiomore)](fx-audiomore.md)
- [ESS Maestro3/Allegro audio engine contract (fx-audioqual)](fx-audioqual-maestro3.md)
- [AC'97 admission, firmware routes and 440MX DMA cache policy](fx-audioroute.md)
- [Trident and Ensoniq upstream audio integration](fx-audiotrident.md)
- [G22 multimedia completion](g22-multimedia.md)
- [Native Media Player (fx-mplayer)](media-player.md)
- [CiukiDOS Sound Blaster 16 on IRQ 5 (fx-sbirq5)](sb16-irq5.md)
- [Win32 audio worker waits (fx-w32audio)](win32-audio-worker.md)

### Networking and browser

- [Streamed download policy amendment](browser-fx-beta-download.md)
- [NetSurf remaining browser integration](browser-fx-netsurf2.md)
- [G26C browser integration](browser-g26c.md)
- [DirectPlay 2–4 and Lobby 2–3](directplay.md)
- [Windows NT domain logon and DFS in the SMB client (fx-gap61 G2 round 2, NW-6 / NW-12)](domain-logon-and-dfs.md)
- [Find: On the Internet and People (fx-shell-gaps5 B)](find-people-internet.md)
- [Early nForce Ethernet platform contract](forcedeth-contract.md)
- [Internet time (fx-sntp)](internet-time.md)
- [Linux network driver compatibility contract](linux-netdev-compat.md)
- [F6 foreign callback recovery (f6-05)](ndis-containment.md)
- [f6-07 local driver package import](ndis-driver-pack-install.md)
- [NDIS 5 host and network adapter](ndis-host-netif.md)
- [F6 kernel PE loader and callback prerequisite](ndis-loader-boundary.md)
- [ND14 user host implementation boundary](ndis-user-host.md)
- [SiS 900/7016 native network driver](net-sis900.md)
- [Remaining baseline network units](netport2-linux-units.md)
- [NetSurf modern site compatibility](netsurf-modern-sites.md)
- [NetSurf 3.11 native port plan](netsurf-port-plan.md)
- [Network filesystem providers](network-provider-contract.md)
- [Network settings (f2-100)](network-settings.md)
- [G26 network user tools](network-user-tools.md)
- [Private printer transport seam (fx-bc-pr)](printing-network-provider.md)
- [RTL8169/8110 PCI and first RTL8168 PCIe port](rtl8169-port.md)
- [Remote administration over SSH: the command prompt in the session (fx-sshcmd)](ssh-admin.md)
- [Win32 IPX and SPX (f6-25)](win32-ipx.md)
- [Winsock beta completeness](winsock-beta-completeness.md)

### Storage, file systems and native layout

- [AMD 74xx / nForce PATA adapter](amd-pata-adapter.md)
- [ATA/SATA error handling per request (fx-ataerr)](ata-error-handling.md)
- [ST-14 Backup and System Recovery service boundary](backup-recovery-contract.md)
- [Disk Cleanup model](disk-cleanup-model.md)
- [Disk Defragmenter and Drive Converter (G29b)](disk-maintenance.md)
- [G29c: Copy Disk, Backup, partition editing and blank media](disk-tools-continuation.md)
- [Disk tools (G29)](disk-tools.md)
- [FAT metadata write-behind (fx-vcache)](fat-metadata-write-behind.md)
- [FAT read chain cache](fat-read-chain-cache.md)
- [File operations and launching (G8)](file-operations.md)
- [Files: folder changes, My Computer and compressed folders at Explorer speed (fx-explorerperf)](files-explorer-performance.md)
- [ISO image mounting](iso-image-mounting.md)
- [Native CiukiOS filesystem layout](native-filesystem-layout.md)
- [Native layout contract, revision 1 (L0)](native-layout-contract.md)
- [Native layout implementation lanes (L1–L5, drafts)](native-layout-lanes.md)
- [PC Card (PCMCIA) and CardBus: the Linux v6.12 socket and Card Services port](pccard-cardbus.md)
- [Recycle Bin (G2)](recycle-bin.md)
- [Removable FAT formatting (G29)](removable-format.md)
- [SATA libata port (fx-sata)](sata-libata.md)

### DOS

- [DOS VM CP437 fonts](dos-cp437-fonts.md)
- [DOS windows and per-program properties (G17)](dos-program-properties.md)
- [DOS title battery (f3-53)](dos-title-battery.md)
- [Duke Nukem 3D shareware pre-installation (fx-duke3d)](duke3d-shareware.md)
- [Per-game joystick and port properties (f2-125)](game-properties.md)
- [DOS printer capture (G31)](printing-dos.md)
- [CiukiDOS inventory for the unified DOS](unified-dos-inventory-ciukidos.md)
- [FreeDOS 1.3 / kernel 2043 inventory](unified-dos-inventory-freedos.md)

### Win32 and Win16 personalities

- [DirectX audio and game controllers](directx.md)
- [F5-17B runner integration — 2026-10-20](f5-17b-acceptance-runner.md)
- [F5-10C implementation decisions and research](f5-dialogs-controls-fonts.md)
- [InstallShield 5 native bootstrap](installshield5-bootstrap.md)
- [Legacy DIB input (fx-os-dib)](legacy-dib-input.md)
- [Native document and clipboard metafile playback](native-metafile.md)
- [Owned windows: native dialogs as separate top-level windows (fx-owned-dialogs)](owned-windows.md)
- [Installed program ownership and inventory](program-ownership.md)
- [Sierra utility API implementation notes](sierra-utility-apis.md)
- [Interactive Win32 consoles (fx-w32console)](win32-console.md)
- [Win32 multiple-document interface (fx-mdi)](win32-mdi.md)
- [Sustained Win32 play and demand gate](win32-play-gate.md)

### Users, logon and security

- [User security: accounts, logon, Setup and application compatibility](user-security-contract.md)
- [User security: kernel enforcement contract](user-security-kernel.md)
- [Users, logon and passwords (G32)](users-and-logon.md)

### System services, power and hardware

- [Generic ACPI events and power (f1-110)](acpi-events-power.md)
- [Area self-test (fx-area-selftest)](area-selftest.md)
- [Fundamental desktop behaviour audit (fx-basics)](basics-gap-audit.md)
- [CiukiOS Setup from CD — plan for the 1.0 Beta distribution](cd-setup-plan.md)
- [CiukiOS update, recovery and LAN access (fx-ota)](ciukios-update.md)
- [Fault reporting, shell restart, fatal screen and log viewer (G13)](fault-reporting.md)
- [Audio interrupt acknowledgement through lifecycle transitions](fx-irqack.md)
- [Actionable device preferences](fx-os-devices.md)
- [Hardware Report (f9-07)](hardware-report.md)
- [Interrupt continuations that cannot be refused](irq-continuations.md)
- [Kernel entropy and native status (f6-16, 2026-10-21)](kernel-entropy.md)
- [Local time, time zone and daylight saving (G1)](local-time.md)
- [Desktop low-resource warnings (fx-shell-gaps3 A)](low-resource-warnings.md)
- [Universal peripheral driver coverage and port contract](peripheral-driver-coverage.md)
- [Peripheral driver source and license audit](peripheral-driver-source-audit.md)
- [Power and display: battery status, brightness and display management (fx-powerdisp)](power-display.md)
- [Power policy (G11)](power-policy.md)
- [Scheduler stall watchdog (fx-sessionr2, 2026-11-20)](scheduler-watchdog.md)
- [Unattended self-test boot (fx-selftest)](self-test.md)
- [Startup programs (G21)](startup-programs.md)
- [Startup menu, ScanDisk, Registry Checker and recovery tools (G14)](startup-recovery.md)
- [G30 system tools: System Information, System Monitor, Resource Meter, device actions, Add New Hardware, Scheduler](system-tools.md)

### Desktop, shell, applications and localisation

- [Accessibility (G25)](accessibility.md)
- [Accessories completion (G27)](accessories-completion.md)
- [Add/Remove Programs (f2-87)](add-remove-programs.md)
- [Basic dialogs, folder preferences and Help (fx-gaps-b)](basic-dialog-shell-help.md)
- [Caret blink contract](caret-blink.md)
- [CiukiOS design language](ciukios-design-language.md)
- [Classic Appearance scheme data (fx-hicontrast round 2)](classic-appearance-schemes.md)
- [Colour emoji in UI text](colour-emoji.md)
- [Common dialogs and controls (G16)](common-dialogs.md)
- [Control Panel taxonomy](control-panel-taxonomy.md)
- [Desktop icon management (G19)](desktop-icon-management.md)
- [Desktop service notices (fx-lowdisk)](desktop-notice-foreground.md)
- [Programs, shortcuts and media show their own icons (fx-exeicons)](file-icons.md)
- [File, folder and drive properties (G6)](file-properties.md)
- [Find Files or Folders (G7)](find-files.md)
- [Fonts folder installation and removal (fx-shell-gaps3 C)](font-installation.md)
- [G18 Win32 shell integration](g18-shell-integration.md)
- [Help everywhere (G15, 2026-10-24)](help-everywhere.md)
- [Keyboard, language and mouse preferences (G12)](input-settings.md)
- [Keyboard navigation (fx-tabnav)](keyboard-navigation.md)
- [Italian UI terminology checked against Italian Windows 98 Second Edition (fx-itterms)](localization-win98it-glossary.md)
- [Localization: the Italian language of CiukiOS (fx-l10n)](localization.md)
- [Native topmost windows and taskbar stacking (fx-shell-gaps6 B)](native-topmost.md)
- [Desktop notifications (fx-notify, design N1)](notifications.md)
- [Pointer schemes and animated cursors (fx-shell-gaps6 A)](pointer-schemes.md)
- [Native application printing (G31)](printing-applications.md)
- [Windows 98 Point and Print (fx-pointprint)](printing-point-and-print.md)
- [Win32 printing (G31)](printing-win32.md)
- [Native printing and shared spool queue (G31)](printing.md)
- [Quick View (FM-32)](quick-view.md)
- [Regional Settings (G24)](regional-settings.md)
- [Run dialog (G9)](run-dialog.md)
- [G10 screen saver and monitor power](screen-saver.md)
- [fx-28 screenshot review contract](screenshot-review-fx-28.md)
- [Shell drag and drop and rubber-band selection (fx-19)](shell-drag-drop.md)
- [One system clipboard (G5, G5b)](system-clipboard.md)
- [System icon preparation](system-icons.md)
- [G4: taskbar menu, window arrangement and Windows-key shortcuts](taskbar-arrangement-windows-keys.md)
- [G20 Taskbar and Start menu customization](taskbar-start-customization.md)
- [Editor text and caret tracking](text-access.md)
- [Tray and session recovery](tray-session-recovery.md)
- [Wallpaper Browse and application commands (fx-shell-gaps3 B)](wallpaper-browse.md)
- [Decoded wallpaper persistence and reduced decoding (fx-wallcache)](wallpaper-cache.md)
- [WordPad-class editor (G28)](wordpad.md)
