# Changelog

## Versioning

CiukiOS follows [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html).
The public API is the documented native API (`docs/developer-api.md`) and the
on-disk formats. After 1.0.0, breaking either requires a new MAJOR; compatible
additions increment MINOR, compatible fixes PATCH.

| Stage | Version | Git tag | GitHub prerelease |
|---|---|---|---|
| Development | `0.y.z` | none or `v0.y.z` | yes |
| Alpha | `1.0.0-alpha.N` | `v1.0.0-alpha.N` | yes |
| Beta | `1.0.0-beta.N` | `v1.0.0-beta.N` | yes |
| Release candidate | `1.0.0-rc.N` | `v1.0.0-rc.N` | yes |
| Stable | `1.0.0`, then `1.0.1`, `1.1.0`, `2.0.0` | `v<version>` | no |

N starts at 1 without leading zeroes. Build identity is
`+build.<build id>.g<short commit>`; metadata does not affect precedence and
never appears in tags. Human names include `CiukiOS 1.0.0 Beta 1` and
`CiukiOS 1.0.0 Release Candidate 1`.

| Former label | Published | New identity |
|---|---|---|
| `v0.8.3-…-b847`, `v0.8.3-…-b849` (`legacy-0.8`) | yes, GitHub prereleases | unchanged; recorded as `0.8.3+b847…`, `0.8.3+b849.g868cac9e` |
| 0.9.0 pre-alpha | no | `0.9.0` |
| 0.9.2 pre-alpha | no | `0.9.2` |
| 1.0.0 alpha (hardware images of 2026-10-21/22) | no | `1.0.0-alpha.1`, distinguished by `+build` |
| 1.0.1 alpha (2026-10-25) | no | `1.0.0-alpha.2` |
| 1.0.2/1.0.1 beta (2026-10-29) | no | `1.0.0-beta.1` |

## 1.0.0-beta.1 (formerly labelled 1.0.2/1.0.1 beta) — 2026-12-25

The first public beta, released on 25 December 2026 as three GitHub prereleases (`v1.0.0-beta.1` Base, `v1.0.0-beta.1-games` Games edition, `v1.0.0-beta.1-vm` VM) and on [ciukios.com](https://ciukios.com). One Setup CD installs CiukiOS on ordinary BIOS PCs of roughly 1998–2004; ready disk images and QEMU, VirtualBox and VMware packages carry the same system. Graphics cards use hardware OpenGL when their driver starts at boot and software OpenGL otherwise. Installation, verification and limits: [release notes](docs/release-notes-1.0-beta.md).

### Beta line, changes from 2026-12-14 to 2026-12-23

#### Graphics and 3D

- The ports of the upstream graphics drivers landed for Intel i810/i815 (Mesa 7.11.2 i810), i830–i865 (Mesa 7.11.2 classic i915) and i915/i945 (Mesa 21.3.9 Gallium i915) with Linux 6.1.100 i915 and X.Org intel 2.21.15; ATI Radeon R100/R200 and the RS100–RS300 IGPs (Mesa 7.11.2) and R300/R400 (Mesa 21.3.9 Gallium r300) with Linux 6.1.100 radeon KMS and X.Org ati 6.14.6; NVIDIA NV04–NV2x (Mesa 7.11.2 nouveau_vieux, Linux 3.3 nouveau) and NV3x/NV4x/G7x (Mesa 21.3.9 Gallium nv30, Linux 6.1.100 nouveau, X.Org nouveau 1.0.1); 3dfx Banshee, Voodoo3 and Voodoo4/5 (Mesa 7.11.2 tdfx, Glide3x, X.Org tdfx 1.5.0) and the Voodoo Graphics/Voodoo2 add-in boards (Mesa 6.2.1 fxMesa); S3 Savage; VIA UniChrome (Mesa 7.11.2 unichrome, Linux 6.1.100 via, OpenChrome 0.6.0). Most of these families are `partial` in the support list.
- VIA Chrome9 HD (VX900, PCI 1106:7122): a community Linux and Mesa 26.2.2 Gallium driver, back-ported onto Mesa 21.3.9 and linked into the kernel on 23 December.
- Hardware 3D follows functional bring-up: when a driver completes its start-up work on the detected card, OpenGL uses the card; a failure, hang or fault turns that path off for the boot and OpenGL runs in software.
- NVIDIA: vblank-paced buffer swaps, standby and resume, and the shared stolen-memory rule for the nForce integrated chips. Radeon: power management and the RS100–RS300 IGPs with ati-agp.
- Savage texture uploads into a texture still in use are ordered on the card after the frames that read it, instead of a full engine drain per upload; texture allocation, command flush and upload share one critical section, and a NULL texture heap falls back to software as on r128, mga and i810.
- If a graphics driver is missing, refuses the card or fails, the desktop starts on VESA with software rendering; a failed driver is remembered and Safe mode shows a notice.
- opengl32 uses a private heap and keeps its CPU present buffer; Wine debug text is formatted only for enabled channels.

#### Direct3D

- Direct3D 1/2/3/7 (through DirectDraw), 8 and 9 run on Wine 9.0's WineD3D over the card's OpenGL driver, with the capabilities of the running driver.
- vs_1_1 vertex shaders on the Matrox G400 and the ATI Radeon R200 (a Wine 9 patch and a Mesa 7.11.2 core change); Alt+Tab and display mode changes for Direct3D programs on the classic Mesa families; a present refused during the switch still ends the program on Intel i830–i865 and stops its rendering on NVIDIA NV04–NV2x; one OpenGL capability probe per process and display change.
- Without 3D hardware, DirectDraw remembers per display that Direct3D has no device, and a Direct3D 7 program takes its own fallback; CiukiOS has no software Direct3D renderer.

#### Windows programs

- Win16: every 16-bit program started from Files, Run or a Win32 program runs in its own group; NE segments with flag 2000h load as 32-bit segments, as in Windows 98; OLE1 (OLECLI, OLESVR), COMM, installable drivers and TOOLHELP; `FormatMessage` from Wine; SHELL.400/401 open Format and ScanDisk.
- Windows XP behaviour for DOS device names (`NUL`, `AUX`, `PRN`, `COMn`, `LPTn`, `CON`) in every Win32 path call, registry name comparison (the XP upper-case table), the XP SP2 ntdll exports and PEB/loader layouts, `NtQuerySystemInformation`, `SetVolumeLabelA/W`, and positioned reads at the end of a file.
- DirectShow ends a clip with `EC_COMPLETE` as Windows XP does, and quartz answers sent messages while it waits (a deadlock with a movie window).
- The swap file grows ahead of demand in one step per extent and backs off when growth fails; kernel32 waits take one kernel call; Win32 file calls cost less; USER32 window lookup takes constant time.
- An HTML Help window with a Search tab no longer crashes, and the HTML Help topic pane and Mail's HTML view no longer stay white.

#### Games

- Grand Theft Auto III start-up: optical reads without a TEST UNIT READY per cache check, an indexed ISO directory view, a FAT32 cluster cache with read-ahead, and cheaper exception paths during the copy-protection phase.
- Grand Theft Auto III textures: managed textures, an AGP texture budget, compressed mipmaps, BGRA vertex arrays, Savage texture residency and eviction; on drivers without `texture_env_combine` (Savage, SiS 300, Rage 128, Intel740) rejected texture environments keep their texture, so the menu sprites are no longer white.
- Half-Life: the swap file grows ahead of level loads, `config.cfg` is no longer saved empty, a FAT defect that could republish a stale sector over newer data (damaging saves) is fixed, each frame makes fewer USER32 and system calls (`GetCursorPos` reads shared memory), lightmap uploads are ordered on the GPU, and a window going full screen stays off the desktop until its mode request is answered, as on Windows.
- The StarCraft CD install is no longer a release gate for this beta.

#### Network

- NDIS 5 miniport drivers (`.SYS` with their INF) for network cards without a native driver install with Have Disk and run in an isolated host; native drivers keep priority. No driver files ship with CiukiOS.
- Common audio and network drivers handle shared IRQs and a network cable unplug; PS/2 input keeps working when a USB controller refuses its reset or the BIOS does not hand over OHCI.

#### Storage

- NTFS: `$LogFile` replay ported from Linux 6.12 ntfs3 runs before a read-write mount when a volume needs it; if the replay fails, the volume stays read-only, or is not mounted when its folders cannot be read without the replay. Junctions and symbolic links are followed as Windows follows them. Delete, rename and volume labels complete on NTFS volumes.
- FAT: Windows 98 short names, also when a file replaces another; no long name entry for an exact upper-case 8.3 name; journaled multi-sector renames; readers wait for the writer's turn.
- AHCI: IDENTIFY completion, port start order, hard reset with error-handling deadlines and device classification follow Linux libahci, which fixes a disk lost at first boot.
- IDE: PIIX/ICH timing readback is diagnostic only, as in Linux `ata_piix`, with the best PIO mode as fallback and DMA demotion after an unlatched plan.

#### Setup, updates and release

- Setup installs on and boots from IDE and SATA (AHCI) disks, lists every disk and writes only the chosen one; Setup errors reach the serial log with their file.
- FAT resize and move run in FATRESZ, a separate GPL-3 program with the GNU parted 3.6 code, instead of inside the kernel.
- Setup finds the network adapter again and writes the network settings only for a ready adapter. It shows copy progress per component and cleans drive model names before it shows or logs them.
- Welcome to CiukiOS has no Register Now.
- CiukiOS Update: online updates from `https://ciukios.com/updates` (channel `beta`) with Automatic Updates (Windows Me's three choices), signed `.cup` packages for computers without a connection, a per-channel anti-rollback floor and Update History with Restore.
- Collect logs for CiukiOS sends `CIUKILOG.ZIP` to the ciukios.com report form over verified HTTPS when the send box is checked and the computer is online; collection and upload can be cancelled.
- Release packaging: complete corresponding sources on the 80-minute CD, OpenPGP-signed checksum files, the Games edition inputs, a source audit across archive formats and 38 hash-bound release gates (34 required). The release signing key is in `docs/keys`.
- Test programs are no longer visible in the installed system.

#### Virtual machines

- VMware: PS/2 mouse reset with the Linux libps2 timings, and a mouse failure no longer disables the keyboard; PIIX4 IDE keeps working in PIO after a timing refusal; the bus-master `DMA_ERR` quirk is handled.
- VirtualBox: VBE mode readback with per-field refusal diagnostics, and the linear display recovers after a text-mode handoff.

#### Desktop and accounts

- Safe Mode enables CiukiAdministrator only when it has a password, and setting CiukiUser's password ends the ready image's automatic logon for good, as on Windows XP.
- Italian program names follow Windows 98 SE.
- Files refuses to copy a link into its own resolved target. Terminal finds a bare program name in `C:\WINDOWS\COMMAND` and `C:\Programs`, as cmd.exe searches its path.

#### Known issues

- Most of the 3D paths above are tested against host models of the chips; `config/hardware-support.json` gives each card's support tier and the basis for it. The VIA Chrome9 driver covers only the VX900 and is not yet in that list.
- Grand Theft Auto III is not yet confirmed playable.
- NDIS 5: original drivers still need validation with real cards.
- NTFS volumes marked dirty, hibernated volumes and volumes whose journal replay fails stay read-only (a failed replay leaves the volume unmounted when its folders cannot be read without it); CiukiOS has no NTFS check tool.

### Beta line, changes from 2026-11-28 to 2026-12-14

#### Full-screen programs and graphics

- A full-screen program that changes resolution now goes from one mode to the next without returning to the desktop in between, as `ChangeDisplaySettings` does on Windows 98. A second display request from the same program replaces the active one instead of failing.
- Menu pages that a full-screen program draws through GDI reach the screen in one frame, and the screen keeps the previous page until the new one is complete. In 16-bit modes GDI keeps 16-bit bitmaps in the screen format instead of converting every pixel to 32 bits, and the desktop copies only the rectangles that changed.
- A window owned by a topmost window is placed above its owner, as in Windows and Wine 10.0. Win32 windows take their frame from `WS_THICKFRAME`, `WS_MINIMIZEBOX` and `WS_MAXIMIZEBOX`: a window without a thick frame cannot be resized, and missing boxes hide their caption buttons.
- OpenGL calls on a thread's current context go straight to Mesa through the thread's dispatch table.
- S3 Savage: the 3D start-up test retries when other tasks delay it instead of reporting an engine fault; the video BIOS runs with native VGA I/O; two upstream Mesa 7.11.2 savage defects are fixed (decal polygon offset applied twice, and a texture-address marker that the Linux DRM rejects). Both Mesa changes are listed in `docs/validation/fx-mesasavage.md`.
- Video memory write-combining uses MTRRs on Intel family 6 CPUs older than model 15, where Linux 6.1 does not program the PAT.
- ATI Mach64: desktop modes that the VESA BIOS lacks, such as 32 bpp on laptop panels, are set with the X.Org DDX mode code and fall back to the BIOS 16 bpp mode if the registers do not match. Hardware cursors on Mach64, Rage 128 and Trident are checked before each write and fall back to a software cursor.
- DOS VESA games no longer fail when a BIOS refuses the optional VBE 3.0 calls 4F07h, 4F08h and 4F09h; the palette then goes through the VGA ports.
- PCI interrupt routing follows Linux 6.12, with the `$PIR` table and the period interrupt routers.

#### Windows programs

- DirectX 8.1 runtime: 21 DLLs from Wine 10.0, including DirectPlay 8 and DirectMusic. Direct3D 8 and 9 report the real adapter and its video memory.
- InstallShield 6 setups run their out-of-process COM servers.
- The PE loader accepts import tables aligned to 2 bytes and an empty `OriginalFirstThunk` table, as Windows NT and Wine do.
- The CD-ROM drive answers the requests of the Windows XP CD-ROM class driver (table of contents, raw and audio reads, Q channel, disc and drive identification, DVD structures) with data from the real drive, plus SCSI pass-through as in Windows XP and `WNASPI32.DLL` as in Windows 98 SE. Requests the system does not handle are logged with their code.
- `NtQueryInformationProcess`, Toolhelp and the process priority calls return what Windows XP returns.
- When a memory commit is refused and the caller can wait, the system waits for the swap file to grow and retries, as Windows 98 does with its dynamic swap file. `LoadLibrary` returns error 8 when the commit is refused.

#### Desktop and Files

- Files stays resident like Explorer, opens ZIP files as folders that can be written as in Windows XP, and follows the Windows 98 keyboard guide. On the test model, opening My Computer went from 338 ms to 84–115 ms, the first open of a 797 MB ZIP from 3–6 s to 156 ms, and an arrow key from 60 ms to 4–6 ms; a click no longer writes to disk.
- Windows show sizes in KB, MB and GB as Windows does. Seven more windows can be resized, with a size grip, and 33 Control Panel pages follow the window size.
- Page Setup, Paint and WordPad default to A4 when the regional settings are metric. Disk Management shows one row per disk with named partition blocks.
- Italian review of Control Panel, CD Player, Sound Recorder, Character Map, Internet Options, the Accessibility Wizard and the modem dialogs.
- The desktop repairs the screen faster after a DirectDraw program returns, and toolbar icons, the first frame and the first Files scan cost less.

#### DOS

- Key and button releases that arrived while a game returned to full screen (722 ms) were lost, so a fire button could stay pressed. When a DOS session gets the input back, Shift, Ctrl, Alt and the lock keys now follow the physical keys, as the Windows 98 VKD does.

#### Network and browser

- NetSurf no longer crashes at start: the libnslog filter lexer built with flex 2.7.9 freed the same buffer twice (NetSurf patch 0070).

#### Setup

- The Setup CD reads every source listed in its manifest, including the Radeon firmware component, and draws its Welcome page before it waits for input.

#### Known issues

- A SafeDisc 2 protected game tested on original media still exits after its splash screen.
- On S3 Savage/IX laptops some full-screen game menus still take visibly long to draw.

The first beta ISO is planned for 25 December 2026. It ships what works on generic hardware of the period by then; 3D acceleration for further graphics families can follow in later updates.

### Beta line, changes from 2026-11-28 to 2026-12-14

#### Full-screen programs and graphics

- A full-screen program that changes resolution now goes from one mode to the next without returning to the desktop in between, as `ChangeDisplaySettings` does on Windows 98. A second display request from the same program replaces the active one instead of failing.
- Menu pages that a full-screen program draws through GDI reach the screen in one frame, and the screen keeps the previous page until the new one is complete. In 16-bit modes GDI keeps 16-bit bitmaps in the screen format instead of converting every pixel to 32 bits, and the desktop copies only the rectangles that changed.
- A window owned by a topmost window is placed above its owner, as in Windows and Wine 10.0. Win32 windows take their frame from `WS_THICKFRAME`, `WS_MINIMIZEBOX` and `WS_MAXIMIZEBOX`: a window without a thick frame cannot be resized, and missing boxes hide their caption buttons.
- OpenGL calls on a thread's current context go straight to Mesa through the thread's dispatch table.
- S3 Savage: the 3D start-up test retries when other tasks delay it instead of reporting an engine fault; the video BIOS runs with native VGA I/O; two upstream Mesa 7.11.2 savage defects are fixed (decal polygon offset applied twice, and a texture-address marker that the Linux DRM rejects). Both Mesa changes are listed in `docs/validation/fx-mesasavage.md`.
- Video memory write-combining uses MTRRs on Intel family 6 CPUs older than model 15, where Linux 6.1 does not program the PAT.
- ATI Mach64: desktop modes that the VESA BIOS lacks, such as 32 bpp on laptop panels, are set with the X.Org DDX mode code and fall back to the BIOS 16 bpp mode if the registers do not match. Hardware cursors on Mach64, Rage 128 and Trident are checked before each write and fall back to a software cursor.
- DOS VESA games no longer fail when a BIOS refuses the optional VBE 3.0 calls 4F07h, 4F08h and 4F09h; the palette then goes through the VGA ports.
- PCI interrupt routing follows Linux 6.12, with the `$PIR` table and the period interrupt routers.

#### Windows programs

- DirectX 8.1 runtime: 21 DLLs from Wine 10.0, including DirectPlay 8 and DirectMusic. Direct3D 8 and 9 report the real adapter and its video memory.
- InstallShield 6 setups run their out-of-process COM servers.
- The PE loader accepts import tables aligned to 2 bytes and an empty `OriginalFirstThunk` table, as Windows NT and Wine do.
- The CD-ROM drive answers the requests of the Windows XP CD-ROM class driver (table of contents, raw and audio reads, Q channel, disc and drive identification, DVD structures) with data from the real drive, plus SCSI pass-through as in Windows XP and `WNASPI32.DLL` as in Windows 98 SE. Requests the system does not handle are logged with their code.
- `NtQueryInformationProcess`, Toolhelp and the process priority calls return what Windows XP returns.
- When a memory commit is refused and the caller can wait, the system waits for the swap file to grow and retries, as Windows 98 does with its dynamic swap file. `LoadLibrary` returns error 8 when the commit is refused.

#### Desktop and Files

- Files stays resident like Explorer, opens ZIP files as folders that can be written as in Windows XP, and follows the Windows 98 keyboard guide. On the test model, opening My Computer went from 338 ms to 84–115 ms, the first open of a 797 MB ZIP from 3–6 s to 156 ms, and an arrow key from 60 ms to 4–6 ms; a click no longer writes to disk.
- Windows show sizes in KB, MB and GB as Windows does. Seven more windows can be resized, with a size grip, and 33 Control Panel pages follow the window size.
- Page Setup, Paint and WordPad default to A4 when the regional settings are metric. Disk Management shows one row per disk with named partition blocks.
- Italian review of Control Panel, CD Player, Sound Recorder, Character Map, Internet Options, the Accessibility Wizard and the modem dialogs.
- The desktop repairs the screen faster after a DirectDraw program returns, and toolbar icons, the first frame and the first Files scan cost less.

#### DOS

- Key and button releases that arrived while a game returned to full screen (722 ms) were lost, so a fire button could stay pressed. When a DOS session gets the input back, Shift, Ctrl, Alt and the lock keys now follow the physical keys, as the Windows 98 VKD does.

#### Network and browser

- NetSurf no longer crashes at start: the libnslog filter lexer built with flex 2.7.9 freed the same buffer twice (NetSurf patch 0070).

#### Setup

- The Setup CD reads every source listed in its manifest, including the Radeon firmware component, and draws its Welcome page before it waits for input.

#### Known issues

- A SafeDisc 2 protected game tested on original media still exits after its splash screen.
- On S3 Savage/IX laptops some full-screen game menus still take visibly long to draw.

### Beta line, changes up to 2026-11-27

Changes merged after the earlier 1.0.0-beta.1 notes of this section, up to 2026-11-27. The goal of this part of the beta line is one image for the PCs of roughly 1998–2004, not for a single machine. Merged does not mean qualified: most driver rows below are verified on host models and QEMU, and board-level results come from testers' logs (see *Tester tools*). `config/hardware-support.json` lists every supported PCI/USB ID with its support tier per function (`implemented`, `partial`, `fallback`, `absent`, `not-applicable`) and what evidence exists; an ID outside that list is reported as unknown, never as supported.

#### Graphics drivers and 3D

- Shared Linux 6.1 DRM layer for the graphics ports: DRM core, GEM, TTM memory management, `drm_mm`, fences, AGP (agpgart with the Intel 440BX/i815/830MP/i845, VIA KT266 and nForce2 chipset drivers), interrupt and vblank handling and a firmware loader. Port notes: `docs/design/mesa-drm-port.md`, `docs/design/gpu-platform-complete.md`.
- Graphics drivers are loadable kernel modules, one per family, loaded for the hardware detected at boot. Device Manager offers Disable per device, following Windows 98 behaviour; removal waits for active work and resources before unloading.
- OpenGL uses upstream Mesa classic/Gallium drivers and Linux DRM services for S3 Savage, ATI Rage 128 and Radeon R100/R200/R300/R400, Matrox G200/G400, ATI Rage Pro, Intel i810 and i830–i915, VIA UniChrome, SiS 300, 3dfx and NVIDIA, plus VMware SVGA. Support and remaining limits vary by chip and function; inclusion does not establish hardware qualification. Chips without a usable hardware path retain software OpenGL.
- NVIDIA desktop 2D uses the X.Org nouveau driver with Linux 6.1.100 nouveau DRM/KMS in its family module; the earlier NVIDIA 3D path remains alongside the GeForce FX/6/7 Gallium path. Intel's Linux i915 driver and VIA's Linux DRM and OpenChrome drivers live in their respective family modules.
- Voodoo Graphics and Voodoo2 add-in boards have Glide 2/3 DLLs, Mesa fxMesa OpenGL, a secondary Direct3D adapter and Display Properties settings.
- Kernel command validation and device fault handling protect 3D submissions. Functional driver bring-up determines acceleration; diagnostic test markers do not veto an otherwise working driver. A real initialization or rendering failure is contained and uses the available fallback.
- `WGL_EXT_swap_control`, vblank waits and page flips on the families that support them; asynchronous DMA for Rage 128, Radeon, Mach64, Matrox and i810 through the DRI1 ring/DMA model.
- Direct3D through Wine's wined3d on the Mesa OpenGL path is part of the beta line. Programs can query Direct3D from DirectDraw with surfaces, palettes and clippers still alive; object identities, resource lifetimes and reported capabilities follow the implemented provider and formats.
- EDID is read over VBE/DDC (and ACPI/panel registers on supported laptop chips), so Display Properties, Win32 `EnumDisplaySettings` and DOS VESA games see the monitor's native mode and the real mode list. A saved mode that is no longer available falls back with a notice.
- Desktop animations (restore, maximise, logon reveal) use hardware 3D on every Savage chip whose 3D driver initializes successfully, and stay in software on other adapters.

#### Audio

- Complete Linux driver ports replace the earlier subsets for Creative Sound Blaster Live!/Audigy/Audigy 2/ZS (EMU10K1 and CA0108), Trident 4DWave and SiS 7018, Ensoniq ES1370/ES1371/CT5880/Ectiva EV1938, ESS Solo-1 (ES1938), Aureal Vortex 1/2/Advantage and the Sound Blaster 16 ISA PnP with AWE/EMU8000; Cirrus/Crystal CS46xx and CS4281 and ESS Maestro3/Allegro are new engines.
- AC'97 routing and admission were audited against the Linux ID tables: Intel ICH through ICH7/6300ESB/ESB2, AMD-768/8111, VIA 8233 and later, SiS 7012, ALi M5455 and NVIDIA nForce/MCP04/CK804/MCP51, with the chipset interrupt routers they need and the 440MX uncached-DMA case. Original firmware notices are installed with the ESS drivers.
- One system MIDI synthesizer (a SoundFont wavetable renderer) serves Win32, native and DOS MPU-401/Sound Blaster MIDI. Control Panel > Multimedia > MIDI manages SoundFonts and the Windows 98-style MIDI schemes with per-channel instruments. Software OPL3 is exact while the CPU allows it and switches to a cheaper interpolated mode while games need the CPU.

#### Network

- Additional Ethernet drivers cover Broadcom b44, Marvell skge/sky2, VIA Velocity, National Semiconductor, Realtek 8139cp, SMC EPIC, ISA 3Com and ISA Plug and Play NE2000.
- Ethernet drivers ported whole from Linux 6.12 on a common netdev compatibility layer: Realtek RTL8169/8110, NVIDIA nForce (forcedeth, MACs through MCP04) and SiS 900/7016, next to Intel PRO/100 and PRO/1000, Realtek 8139, 3Com 3c90x, DEC Tulip, NE2000 PCI, VIA Rhine and AMD PCnet. Later MCP51 and PCIe r8169 families are listed as absent.
- Dial-up networking: PPP (CHAP/MS-CHAP, Van Jacobson compression) with a Dial-Up Server status page, TAPI 2.1 over Unimodem modems with Dialing Properties and Phone Dialer, and ZMODEM/XMODEM/YMODEM transfers checked against independent peers.
- SMB/NetBIOS networking checked against an independent Samba peer (six protocol defects fixed), name resolution checked against dnsmasq and nmbd (DHCP domain suffix, resolver deadlines, NetBIOS node order), Network Neighborhood from the browse list, and SNTP internet time with an Internet Time tab in Date/Time.
- NetSurf adds Internet Explorer-style automatic proxy configuration from a PAC URL, optional automatic Dial-Up Networking and persistent Temporary Internet Files for Work Offline. Settings live in Internet Options; offline cache misses do not dial.
- Client for Microsoft Networks supports Windows NT domain validation, NETLOGON batch scripts and remembered drive mappings. Failed validation permits local logon unless policy requires network validation; session credentials are cleared at Log Off.
- A mail and news client (POP3, IMAP, SMTP and NNTP, with TLS, HTML mail and an address book) and remote administration over SSH, including a full command prompt, `DISKPART`, `CHKDSK /F`, `DEFRAG` and `FSUTIL` in the session. Signed update packages apply while the system runs when no restart is needed, with a CiukiOS Update window, boot-time apply and rollback.

#### Storage and memory

- Windows 98-style handling of dirty volumes: a fixed volume that was not shut down cleanly is checked at boot with visible progress, and a cleanly shut down C: is trusted without a check.
- Selected native SATA controllers use register protocols adapted from Linux libata: Silicon Image, VIA, Promise, NVIDIA, SiS, ULi and ServerWorks, Intel PIIX SATA and ICH6/7 AHCI, plus HighPoint SATA bridges. Boot firmware and per-controller qualification still matter.
- IDE chipset drivers cover Intel PIIX/ICH, VIA, SiS, ALi, NVIDIA nForce and AMD; Promise and HighPoint add-in controllers are listed with their own rows. USB gains absolute pointers (tablets), combined gamepad/keyboard devices, exFAT formatting and card readers without removal warnings.
- Clean NTFS volumes can now be written as well as read (files, folders, in-place compression and `$Secure` descriptors) through Files, the Win32 and DOS file APIs; a dirty volume, one that needs journal replay or a hibernated one stays read-only or is refused, with the reason logged. FAT32 formatting uses Windows cluster sizes and a new drive appears without a restart.
- Demand-paged executables: large PE images load pages on first touch, are protected from deletion and writes while mapped, and report medium loss to the program as Windows does.
- The kernel image is 1.77 MB smaller (per-device state is allocated at probe time), the boot map has headroom, and the boot log covers the whole boot across rotated segments.
- Loadable kernel driver modules follow the Windows 98 dynamic VxD model. Device Manager, boot logs and diagnostic reports identify loaded modules; graphics-family code is loaded on demand rather than kept in the kernel for absent hardware.

#### Desktop and applications

- Files follows Windows 98 Explorer behaviour: complete Properties sheets, private per-user Recycle Bin with restore and quota, drag and drop, retry/cancel on in-use files and real error causes, faster large folders, Network Neighborhood and Go Home.
- Control Panel is organised in eight categories with one topic per applet, task links and bilingual search; Display Properties has Windows XP-style desktop-icon settings, themes restore Ciuki Blue exactly, and per-user settings save to the profile. Colour emoji (Twemoji, with a picker for applications), keyboard layouts that switch per window, Italian and English UI and a region-based time zone default.
- A 24 px top bar joined to the Start tab, a rounded tray clock and language chip, smoother window animations and Alt+Tab out of full-screen games that restores them on return.
- Shut Down, Restart and Log Off follow the Windows 98 end-session protocol, including hidden top-level windows, application refusals and an End Task dialog for unresponsive programs. Registry timeout and automatic-end-task settings are respected.
- Files, desktop icons and Add/Remove Programs support incremental type-ahead selection; Add/Remove keeps its selection across a refresh. Mouse settings use Windows 98 pointer acceleration, and held modifiers survive dialogs and focus changes.
- User accounts that just work: blank or simple passwords, account pictures (fifteen CC0 images), a Start-menu Log Off item, and a logon screen that no longer waits on background work. Scheduled Tasks supports the Windows 98 Advanced schedule and `schtasks`.

#### Windows and DOS compatibility

- Win32: a large round of ported Wine USER32/GDI32/WINMM functions, change notifications on NTFS, CD-ROM and shares, overlapped COM I/O, system colours that follow the active scheme, window z-order hit testing for games, and installer acceptance cases for Inno Setup, MSI and NSIS packages.
- Win32 adds cross-process AttachThreadInput, asynchronous window showing, DDEML conversations and raw DDE request/advise/data interoperability, saved right-to-left GDI layout, MIDI input and MIDI thru routing on supported UARTs. RTL layout does not establish complete Arabic/Hebrew text support.
- Installer fixes improve temporary paths, transferred pipe lifetimes, foreground activation, working directories, paint notifications and large FAT directory alias searches.
- Win16: NE programs and installers run through a protected-mode Win16 subsystem with KERNEL, USER and GDI services, DDE, clipboard and thunks. Compatibility is limited to the tested installers and programs.
- DOS: VESA discovery preserves the firmware's full mode information in a window without taking over the screen. Close-on-exit batch windows stay open at PAUSE and other key waits and close only after the command finishes. Windows 95/98 long-file-name calls also serve Win16 programs.

#### Tester tools

- **Collect logs for CiukiOS** (Programs > Accessories > System Tools, also from Hardware Report, Help and error dialogs) saves one `CIUKILOG.ZIP` with a privacy-filtered hardware report, build identity, boot logs, crash and hang records, the last self-test report and the driver states. Filtering is an allow-list per record type: user, computer and network names, personal paths, addresses and typed text are removed; program, module and shortcut names are kept.
- `HARDWARE/HWMANIFEST.JSON` in that file lists every detected device (PCI/USB IDs, binding, driver state), the CPU, BIOS memory map, SMBIOS identity and the monitor's EDID summary, without serial numbers or addresses. The Setup CD's Rescue page collects the same file to a USB stick when the installed system does not start.
- An unattended self-test boot reports display, storage, input, DOS, audio, network, security and power paths; both the report and the logs feed the hardware support list.
- Beta tester guide: `docs/beta-testers.md`.

#### Setup and media

- The Setup CD fits a CD-R: the larger Windows 3D demo installer is no longer included on the disk image or the CD, the corresponding CiukiOS sources are packed as `tar.xz`, and the full General MIDI SoundFont is stored as SF3 (Vorbis) and decoded when the bank loads.
- Beta artifacts for testers: edition matrix (Base, Games, VM), corresponding sources for the vendored imports, missing notices installed and a private-data scan before any release is assembled.

#### Known issues

- Hardware qualification of the driver families above is incomplete: a host model or QEMU result does not establish that a given board works. Report every machine you try, including those that work.
- 3D acceleration covers only the families whose rows say so in `config/hardware-support.json`; the other adapters render OpenGL in software, which can be slow. Radeon R300/R400, Intel gen3 and NVIDIA GeForce FX/6/7 have linked implementations with partial support and configuration-specific limits; some integrated NVIDIA chips remain unsupported.
- Win16 and Direct3D compatibility are limited to the tested programs; NetSurf remains an ES5-era browser.


Changes since 1.0.0-alpha.2. CiukiOS remains dedicated to Ciuki: *Classic computing, one woof at a time.* Release-image acceptance and self-test qualification are required before publication; hardware qualification continues.

### Accounts and security

- Kernel-enforced Administrator, Standard user and Guest roles, inherited process credentials, private profiles, creator-owned files and session isolation across native, Win32 and DOS programs. System files, machine settings, raw disks and other users' profiles have enforced access checks.
- A SYSTEM account service stores salted PBKDF2-HMAC-SHA-256 password verifiers, applies password and last-administrator rules, and recovers interrupted account and ownership transactions. First-boot provisioning retries temporary entropy and volume-publication failures.
- Ready disk and VM images automatically log on as the password-less administrator CiukiUser. Setup creates a named first administrator and requires a recovery password for the hidden CiukiAdministrator account. Guest is disabled by default.
- Welcome logon, Log Off, password changes, account pictures, screen-saver and resume locks, and a trusted Ctrl+Alt+Del screen. User Accounts now completes background operations across its pages instead of staying busy.
- SYSTEM services mediate administrator disk tools, driver changes, boot settings, Registry Checker and registry backups. Logs and crash reports use each user's profile; standby and disk timers follow the active user's power policy. Security acceptance cases and self-test reports cover isolation and policy enforcement.

### Windows programs

- More reliable installer wizard pages, control repainting, window destruction and focus. Closing an unresponsive program and shutting down use bounded waits, a "not responding" dialog and Force actions.
- Windows CD AutoPlay and a native InstallShield 5 bootstrap run supported NE setup stubs without the deferred Win16 subsystem. Temporary files use the active profile, 8.3 engine paths work, and bootstrap errors appear in a system-modal dialog.
- Additional Wine 10.0 components include DirectPlay libraries, oledlg and wininet. WinINet cache, cookies and history folders resolve within the profile; unavailable WinINet TLS is reported explicitly.
- GDI paths and Windows/enhanced metafile recording and playback; Win32 serial communication functions on system serial ports and winmm joystick access through the game-port path. MIDI format-0 diagnostics and the export census are corrected.
- Faster indexed user-address lookups and one shared Win32 clock update per tick reduce overhead while several programs run.

### 3D/OpenGL

- Expanded software OpenGL for a Windows 3D demo: multitexturing, compiled vertex arrays, texture environment addition, depth/stencil formats, gamma and full-screen presentation. The demo reaches its menu and game path in the host runtime harness.
- A common 3D driver service validates copied commands, accounts resources per context, bounds waits and falls back to software when the device or requested state cannot be admitted.
- Probe-gated S3 Savage acceleration with background qualification, pixel-format selection, texture and blend admission, VRAM-resident render targets and direct full-screen scanout. Native SDK OpenGL uses the same engine as Win32 OpenGL.
- Additional guarded backends for ATI Radeon R100/R200, ATI Mach64, Matrox G200/G400 and VMware SVGA3D, with a shared GPU-family host harness. Matrox's deeper mipmapping remains incomplete; the tested 3D demo uses software there. NVIDIA has nouveau-based hardware paths with per-chip limits and software fallback.
- BIOS VBE mode setting on flat panels, larger BIOS state saves, palette-width handling and isolated BIOS-service quarantine improve full-screen entry and return.

### Network and browser

- Win32 Winsock AF_IPX datagrams and SPX connections share the kernel IPX hub with DOS VMs. Socket filtering, broadcast, peer framing and the Windows-style frame-type setting support mixed DOS/Windows LAN workloads.
- Wine DirectPlay TCP/IP and IPX service providers and lobby integration; automated multi-guest LAN cases cover framing, hosting, joining and three-player sessions. These cases require separate runtime qualification.
- NetSurf keeps JavaScript enabled and gains CSS custom properties with fallbacks and inheritance, modern colour syntax, sRGB color-mix() and flexbox gap fixes. Image fetch reuse, SVG sizing and bounded layout slices improve page rendering.

### DOS

- DOS games start full screen for graphics by default, with per-program screen preferences and Alt+Enter to return to a window; the DOS prompt remains windowed.
- Faster CLI/STI and VGA/DAC paths, flip-driven direct presentation for unobscured DOS windows, and held IRQ delivery through guest IRET improve game timing. Full-screen OPL/Sound Blaster fast paths reduce audio overhead under load.
- Restored INT 33h mouse handling and protected-mode callbacks, coordinate mapping and click-to-capture in a window.
- Windows 98-style long-file-name calls and local fixed-disk drive queries improve DOS installer compatibility. Desktop C: and each program's private C: support persistent files and saves, with bounded commit/retry and recovery on interrupted writes.
- DPMI memory locking and callbacks, EMS release, VGA planar drawing, full-screen text, joystick detection, PIT/PIC timing and keyboard delivery improve compatibility across the twenty-title catalogue. OPL polling costs less; silence releases the audio transport.
- The merged beta history records sixteen promoted gameplay calibrations. Jazz Jackrabbit, Raptor, Descent II demo and Wacky Wheels remain unqualified for complete gameplay; the catalogue does not imply universal compatibility.

### Games

- Base retains DOOM, Quake, Wolfenstein 3D, Warcraft II demo and Duke Nukem 3D shareware, and native Classic Games. The Quake III Arena demo installer is no longer bundled.
- Games edition adds twenty installed DOS shareware/demo distributions with original notices and Programs > Games shortcuts. The full list is in the [release notes](docs/release-notes-1.0-beta.md); commercial game data is excluded.

### Windows installer and 3D runtime

- The original InstallShield 5 installer completes in the host runtime harness. A commercial game's main menu and first map run through the production Win32 libraries in both software and OpenGL rendering paths.
- Static-control repainting, unchanged ShowWindow/ShowCursor/ClipCursor calls and MSRLE end-of-frame handling are corrected. Commercial game data is not included.

### Desktop

- Start-menu type-ahead survives slow Programs scans and menu closing; icon labels wrap at word boundaries and selected desktop icons reveal their full names.
- Drag and drop, DOS program properties and Add/Remove Programs integrate installed Windows programs, bundled titles and DOS installations. Personal desktop preferences save to the active profile.
- An application-starting cursor covers launches from the desktop, Start, Run, Files and shortcuts until a first frame, failure or timeout.
- Programs, native applications, shortcuts and media show their own icons through a shared extraction/cache path. The system icon inventory retains Tango and the approved Ciuki portrait, with attributed supplementary families for missing symbols.
- Empty removable drives retain their letters across ejects. Saved display preferences survive Safe Mode; an unavailable saved mode falls back with an explanatory notice.
- ACPI S5 provides a bounded soft-off fallback when APM is unavailable. Desktop shutdown handles busy workers and unresponsive Win32 clients. Data-format and preference-save audits improve error handling; supported dirty NTFS volumes remain read-only and journal replay or hibernation is refused.
- Automated desktop acceptance and an unattended self-test boot report display, storage, input, DOS, audio, security and other hardware paths.

### Audio

- DOS Sound Blaster/OPL timing, game-port handling and MIDI improve sound compatibility; sound setup follows the VM's BLASTER resources, `A220 I5 D1 H5 T6`: the virtual Sound Blaster 16 is on IRQ 5, Creative's and Windows' factory setting (it was IRQ 7), and the DOS VM's LPT2 has no interrupt line. A game saved with IRQ 7 must be set to IRQ 5 again in its Setup (release notes, `docs/design/sb16-irq5.md`). Idle DOS and Win32 audio stop submitting silence.
- CD Player media changes reload the track list on its worker, and closing the player is bounded. Win32 process exit ends other threads before DLL detach, avoiding a loader/USER lock deadlock.

### Storage

- FAT32 chain sharing, sector-wide link decoding, append reuse and corrected next-free hints reduce installer and small-file I/O costs. Small Win32 file calls avoid unnecessary contiguous-memory searches.
- Private DOS volumes commit under their own storage deadlines and preserve retry/recovery state. Conventional memory and upper-memory device placement improve available DOS memory.
- CD read-ahead survives disc spin-up; stopped optical channels no longer block shutdown. NTFS writes are restricted to clean volumes; hibernated volumes and those requiring journal replay are refused.

### Setup

- Setup provisions the first administrator and recovery password, installs machine registry hives and includes the account services. Radeon firmware is supplied with its MIT notice.
- Optical reads use bounded 64 KiB read-ahead and block transfers, with invalidation and error coverage for InstallShield payloads.
- Three releases share version `1.0.0-beta.1`: Base (disk and Setup ISO), Games edition (larger disk with twenty installed DOS titles), and VM (Base for QEMU, VirtualBox, VMware and OVA). Each carries matching notes, corresponding sources, notices and checksums; VM software is installed separately. The VM packages select the devices of the virtual machines used for the CD qualification: VirtualBox (7.1 or later) VMSVGA with 3D, Intel PRO/1000 MT Desktop and AC'97 with the STAC9700 codec; VMware virtual hardware 10 with the 440BX layout, SVGA with 32 MB and 3D, and a local-time clock; both write COM1 to `serial.log`. The OVA marks its CD, sound and display items optional so that VirtualBox can import it; VirtualBox then needs the display, network and audio settings listed in the release notes.

### Known issues

- This beta has incomplete hardware and VM-host qualification. A merged backend or passing host harness does not establish that every adapter, LAN game or original installer works on hardware.
- 3D acceleration is limited to qualified devices and states; software fallback can be slow. NVIDIA hardware paths have per-chip limits; Matrox cannot accelerate every tested texture/mipmap state.
- Direct3D through wined3d and Win16 are implemented in the beta line, with compatibility limited to tested programs and installers. Win32 compatibility is incomplete; WinINet TLS is unavailable.
- NetSurf remains an ES5-era browser with partial modern CSS support; some current sites will not work.
- Games edition includes twenty shareware/demo titles; four still need completed gameplay qualification. Commercial game data and private test media are excluded.

## 1.0.0-alpha.2 (formerly labelled 1.0.1 alpha) — 2026-10-25

CiukiOS is a modern retro-gaming operating system dedicated to Ciuki, a dog: a 32-bit protected-mode kernel with a Windows 95/98-class desktop, DOS games in virtual machines, Win32 programs and a network stack. *Classic computing, one woof at a time.*

### Highlights

- **Kernel and resources.** Windows 98/ME-class memory, scheduling, disk cache and real-time management; a crash-resilient pagefile; a hardware entropy source.
- **Storage.** FAT32 with a transactional cache, parallel ATA, USB mass storage, and a faster FAT chain cache for large sequential reads.
- **DOS.** DOS games run in virtual machines on a unified FreeDOS-based kernel with XMS, EMS and upper memory, a virtual NE2000/IPX network adapter, and fast game launch. DOOM, Wolfenstein 3-D, Quake and the Warcraft II demo start from Programs > Games.
- **Win32.** A Win32 subsystem with dialogs, controls, shell integration and original installers (NSIS, CAB, self-extracting) running on reused Wine 10.0 libraries.
- **Network and web.** lwIP TCP/IP with DHCP and DNS, TLS 1.2, and the NetSurf 3.11 web browser (images, clipboard, JavaScript with Duktape).
- **Desktop and media.** Per-program icons, Start menu with groups, WordPad, Paint, Music, Classic Games (Solitaire, FreeCell, Hearts, Minesweeper), Clock, Task Manager, CiukIDE, System Information and a redesigned Control Panel; AC'97 audio; print spooler; English and Italian language indicator.
- **Graphics.** 2D acceleration on supported video chips with a safe software fallback (`accel=0`).

### New since the earlier alpha images

- **Control Panel.** Pages no longer redraw over each other when you switch applet, category or tab.
- **Speed.** Applications open faster: the block-cache lookup is sized to the cache and Win32 libraries are hashed once.
- **NetSurf.** Scrolling and repainting are much faster, and a refused connection is retried.
- **Storage.** Disk and USB access stay responsive when the CPU is busy (I/O priority).
- **Responsiveness.** Task switches no longer clear the 8 KB I/O permission bitmap, the page allocator skips full bitmap words, short firmware stalls are charged to the firmware instead of the interrupted program, normal boots write full statistics at most once a minute, and CD and USB media changes are signalled instead of polled every 2 seconds.
- **Boot menu.** The 3-second boot menu idles the CPU instead of spinning.
- **DOS game video.** Faster video path: damage tracking limits redraws to the rows that changed, faster scaling and native copy/fill. Supported video chips stretch the picture with the 2D engine, and full-screen games write directly to the VBE framebuffer.
- **Games.** Programs > Games has a Classic Games submenu (Solitaire, FreeCell, Hearts, Minesweeper). The Warcraft II DOS demo is bundled and starts from Programs > Games.
- **Quake III Arena demo.** The demo installer is in the "Quake III Arena Demo" folder on the desktop: run it, then start the game from the Start menu.
- **Windows installers.** Installers with large payloads (self-extracting archives of tens of megabytes) now start; Windows service queries behave as on Windows 98.
- **Boot.** A hang at the splash screen on real hardware is fixed: the cache publication path no longer livelocks against the video-marker task and the storage writer.
- **DOS windows.** Closing a DOS window (Alt+F4, or `exit` at the prompt) no longer freezes the system. A program that ends within 10 seconds leaves its window open with its output, titled "Finished - <name>". `DIR` shows the correct free space.
- **DOS memory.** XMS is visible to DOS programs again and the shell no longer stays resident: about 585 KB of conventional memory are free at the prompt. The DOS Box has an EMS device (`EMMXXXX0`) and upper memory blocks. Wolfenstein 3-D starts.
- **Printing.** The print spooler is event-driven and uses about 0.3 % of the CPU (65-77 % before); offline jobs are retried every 15 seconds.
- **Audio.** A sound that starts right after another no longer begins with an underrun.
- **NetSurf.** Images over one megapixel display again; Ctrl+L no longer types an extra "l" into the address bar; the system clipboard works; the browser closes cleanly; JavaScript is on again.
- **Desktop.** New look for Open/Save dialogs, Control Panel, Music, WordPad, Paint (28-colour palette), Classic Games (Solitaire, FreeCell, Hearts, Minesweeper), Clock, DOS window bar and properties, Task Manager, disk Properties, CiukIDE, System Information and the log viewer; the power icon is hidden on machines without a battery.
- **Setup CD.** The system component includes `/System/SFC.LST` and `/System/printspool`.

### Known issues

- Changing the theme while music plays from a USB stick hung the system once on real hardware; the cause is not confirmed. Storage priority and stall diagnostics were added, and the next occurrence is recorded on disk.
- DOS game video on some video chips still runs in software.
- This is an alpha: hardware qualification is not complete on every machine class, and the virtual machine packages have not been tested on every host.

### How to try it

- **QEMU:** extract `ciukios-1.0.0-alpha.2-qemu.zip` and run `run-qemu.sh` (Linux, macOS) or `run-qemu.cmd` (Windows).
- **VirtualBox:** extract `ciukios-1.0.0-alpha.2-virtualbox.zip` (VDI disk) and run `create-vm.sh` or `create-vm.cmd`, or import `ciukios-1.0.0-alpha.2-vm.ova`.
- **VMware:** extract `ciukios-1.0.0-alpha.2-vmware.zip` (VMDK disk) and open `ciukios.vmx`.
- **Setup ISO:** `ciukios-1.0.0-alpha.2-setup.iso` boots the CiukiOS Setup from a CD (it is not a hybrid USB image).
- **Real hardware:** write the raw disk image from `ciukios-1.0.0-alpha.2-disk.zip` to a whole disk with Rufus (DD mode), balenaEtcher or `dd`; this erases the destination. Targets are late-1990s and early-2000s desktops and laptops with an i686 CPU, BIOS, VBE 2.0+ video, PS/2 input, parallel ATA and 128 MiB of RAM or more.

## 1.0.0-alpha.1 (formerly labelled 1.0.0 alpha) — Development log, 2026-10-20 to 2026-10-22 (hardware image `3423912f8463…` of 2026-10-22)

Covers all changes merged on `main` since 0.9.2 on 2026-10-20. The Setup CD installer (f9) has been deferred to a later release (owner decision 2026-10-21 20:29, dev diary 2026-10-21-07); the 1.0.0-alpha.1 image ships as the hardware disk image `build/hw/ciukios-hw.img`. Full hardware qualification on real hardware is pending for this image.

### Kernel and resource management

- Trial of image `a4d9454e…` (dev diary 2026-10-22-07) and the sixth image (2026-10-22-09): desktop CPU cut on the reference laptop from 40.6 % to 2.1 % (shortcut and sound workers, pixman region code for damage) (f2-95), audio producer priority (f1-101), single pointer and EC volume poll every 2 s with proven SMI time excluded from budgets (f2-96), music decoder cost and per-stage record (f4-37), credits and About (f2-97).
- Trial of image `5a10eef4…` (dev diary 2026-10-22-05) and the fifth image (2026-10-22-06): f1-100 (no periodic EC I/O — the EC event line is routed to SMI#, two 2.1 ms SMIs per read), f1-96b (UHCI ring walk stale status; fallback ladder before quarantine; re-plug), f2-92 (the desktop draws with the Savage engine: late readiness, bounded waits, write/offscreen operations, honest indicator), f6-22 (e100 receive mask: DHCP works; network state records; NetSurf lines complete).
- Trial of image `b453bc92…` rejected (dev diary 2026-10-22-03); thirteen corrective merges on 2026-10-22 (dev diary 2026-10-22-04): Savage first-fill priming (f1-95), boot-log classes (f0-56), 2D acceleration YES/NO indicator (f1-97), unified DOS kernel actually bound (f3-61), holds without preemption points (f1-93b), priority inheritance and desktop share (f1-98), Display properties worker (f2-88b), NetSurf budget and exit (f6-20), desktop pointer merging (f2-91), USB 64 KiB transfers (f1-96), SMI attribution and EC poll (f1-94), entropy worker in an idle task and kernel PDEs with Accessed preset (f6-21/b).
- Trial of image `8f59e221…` on the reference laptop (2026-10-21, dev diary 2026-10-21-10) rejected: seven corrective merges on 2026-10-22 — f1-92 (`125fefa2`: an issued ATA command ends only on its device deadline; since f3-49b a cancelled request was treated as a device fault, quarantining the drive and turning C: read-only), f1-93 (`c394506a`: native volume holds never span cold device reads), f6-19 (`d64787e0`: NetSurf gets its window channel from every launch route, Programs entry with icon, entropy initialises on the Pentium III), f2-88 (`8a181714`: Display properties decodes its preview off the UI thread), f2-89 (`bb8d652f`: removable media popup painted), f2-90/f2-90b (`5d28b71d`, `ce19c3bb`: wallpaper in the first desktop frame), f0-55 (`6f121d69`: boot splash progress bar).
- f1-87 (`c19230eb`): Reference laptop trial fixes — tagged volume holds with a missing-tag control, audio refill priority, the windowed DOS VM decoupled from the presenter, `usbscan=0` loader token, `device_overrun` attribution record.
- f1-90 (`3c50bb79`): device CPU budget accounted per task with a max-min fair share; the audio refill worker has its own 2 ms per 10 ms budget and a direct interrupt wake; `device_top` and `audio_refill_overrun` records; contract R1/R2 amended.
- f1-89 (`551bd15a`): reserved cache publication and FAT transactions — bounded logical holds, writer turn with a wait metric, in-flight readers block publication, single-page transactions, no barrier per 8 KiB overflow chunk, guarded lookups never read the disk under the guard (strict FS gate exit 0, 10 MiB copy replay 1,278 commands, 4,678 crash cuts clean).
- Fixed (`dbb0d714`, `cc81cbb6`): Addressed peer thread metadata pin contention where concurrent walks of a process memory map yielded `EBUSY`, allowing task walks to wait out metadata pins and avoiding duplicate pins on pre-pinned caller copies (`test_peer_walk_copy`).
- f0-49b (`a7f933be`): Pagefile mapper cluster cursor is now validated by the chain stamp and reset on error, ensuring trailing trims followed by regrowth cannot map reused clusters belonging to other files (`trim_regrow_reuse`).
- f0-49c (`66d0ae55`): Pagefile extents in `C:\SYSTEM\PAGEFILE.SWP` are preserved across boots and extent growth is restricted to metadata allocation without synchronous 16 MiB zeroing, decoupling desktop startup from the pager manager and resolving boot stalls under `icount`.
- f1-86 (`5ce6ce41`): Kernel contention instrumentation added to monitor volume reservation hold durations and waiters (`vfs_hold`/`vfs_wait`), per-command ATA DMA/PIO service timings, serial DOS VM exit profiling, and unmasked IRQ-off sections (`firmware_max_us`).
- f6-16 (`3d001784`): Kernel entropy subsystem integrated with pinned `jitterentropy-library 3.7.0` and a ChaCha20 DRBG, providing syscall 91 (`getentropy`), SDK `getentropy`/`arc4random` interfaces with finite deadlines, and `entropyraw=1` capture mode.

### Storage

- Fixed (`7c5b9878`): Prevented ATA command queue throttling from getting locked at 512 bytes on slow commands by introducing a 4,096-byte (or sector size) minimum floor and restoring maximum queue depth after fast transfers (`test_blkreq`).
- f3-51c (`abd1c7c1`): Per-open-file FAT cluster cursor validated by chain stamps reduced sequential reads of a 27 MB image from 2,801,342 to 13,295 FAT lookups, combined with an LRU cache of 16 base digests indexed by volume version.
- f1-88 (`985aeb9e`): S3 SuperSavage BCI self-test sequence updated with CR50 depth selection preceding descriptor writes, incoming CR50 buffering, completion fence, and an `accel=0` boot configuration token for safe hardware fallback.

### DOS and unified DOS

- Owner decision 2026-10-21 (dev diary 2026-10-21-09): the unified kernel is the default for every DOS game without a saved choice; `DOS kernel=ciukidos` selects the classic kernel; the DOS Box shell stays classic until f3-58.
- f3-56, f3-57 (`d0e05169`): unified DOS — native DFV2 binding adapter, `CIUKIDF.SYS`, FreeDOS 2043 fork patch 0002 (lifecycle hooks, redirector sites, FCB/NLS, critical-error GS fix), live VFS backend for C:/D:/E: at the seven redirector sites, INT 24h critical errors with the real frame, a refused activation stops the VM with a record, the fork kernel installed in the image under `kernel=unified` once `fork-qualified.json` exists.
- f3-46 (`ed2f028a`): Converted the DOS VM 24 MiB memory pool into a pageable object (Contract D1) backed by demand paging and pagefile swap, reducing creation latency from 134.3 ms to 23.6 ms with protected I/O fault handling.
- Fixed (`85b9024a`, `b2bc10a7`): Optimized DOS game launch base hashing from sector-by-sector seeks into a single sequential pass with 64 KiB reads, reducing host hashing elapsed time from 29.2 s to 0.25 s (`test_game_window_base_hash`).
- f3-52 (`84f01cd2`): Replaced 2 ms DOS window rendering polling with event-driven blocking frame waits (`WAIT_PRESENT`), donating priority to the VM thread while waiting and throttling loading panel repaints to <=4 Hz.
- f3-54 (`6ddc7035`): Unified DOS contract established, merging the FreeDOS 1.3 kernel base with the CiukiDOS identity, banner, and prompt, using the VMM redirector interface (INT 2Fh AH=11h) for native VFS routing.
- f3-55 (`2b857092`): Pinned FreeDOS 2043 kernel fork built natively and reproducibly with Open Watcom 1.9 (patch 0001, SHA `d24464ec…`), selectable at boot via `kernel=unified` alongside the classic CiukiDOS kernel.
- f6-11 (`690fe9df`): Virtual NE2000 network adapter (DP8390 model) and Ethernet II IPX bridge implemented for DOS VMs over the native netif and packet pool, providing VMM IPX API emulation with DPMI routing, ESR delivery, and `NETID.BIN`.
- f3-53 (`251ab754`): DOS title battery test harness and manifest schema established covering tracked titles across bundled, test-media, and owner-copy classes with calibrate, accept, and verify modes.
- Fixed (`19346ce6`): DOS Box settings panel updated to configure the unified kernel on key 7 and network modes on keys 5 and 6.

### Win32 and installers

- f5-15a2 (`a72352fd`): NSIS, CAB and self-extracting installers — advpack/setupapi/cabinet qualification, zero-length `ReadFile`, case-insensitive paths, `w32-installer-nsis` probe.
- f5-15b (`01fa33ec`): original installer acceptance — ten installers load, workloads imported with SHA-1 receipts, installer title tests and census.
- f5-15c (`90c9e903`): QEMU installers tier — ten `f5:win32-<alias>` probes in the kernel, loader table and runner model, guest UI driver, manifests and calibration commands, installer CD images in the runner, `_vsnprintf`/`_vsnwprintf`, named newer-subsystem records (per-title QEMU calibration still to run).
- kernel32 profile (`a17e29f8`): `WritePrivateProfileStringA` rewrites keep one entry in place, duplicates dropped, NULL value/key deletion, line endings preserved.
- f5-10c (`d772a901`, `74718423`): Win32 dialog manager, standard controls, menus, accelerators, `MessageBox`, and TrueType font selection implemented.
- f5-10c2 (`e246bda5`): TrueType font bridge routing glyph rasterization through `w32srv` via FreeType, baseline alignment corrections across golden frames, and `dialogs-exercise.exe` guest probe fixture.
- f5-10c3 (`588609e7`): Dialogs fixture results page relocated to `0x10000000` to avoid conflicts with loader metadata structures.
- f5-10c4 (`97310308`): `LdrAccessResource` enhanced to support size-only, address-only, and no-output queries, resolving a regression where `SizeofResource` returned 0 and broke dialog creation.
- f5-20a, f5-20b, f5-20c (`593c5ce2`, `29f80401`, `39a67111`): Implemented 347 core exports across `kernel32`, `ntdll`, `advapi32`, `user32`, and `gdi32` to satisfy dependencies for 16 reused Wine DLLs, enabling all 16 DLLs to initialize successfully (`DllMain` returning TRUE).
- f5-20d (`5db64490`): Cached build step for reused Wine DLLs integrated into `make build-full`, staging 16 verified DLLs and adding the `w32-upper-dlls` probe.
- f5-15a (`19a105b5`): Installer shell integration providing `shell32` and `shlwapi` APIs, standard shell folders, `.lnk` shortcut creation, file operations (`SHFileOperation`, `ShellExecuteEx`), temporary directory staging, and delayed rename support via `WININIT.INI [rename]`.
- f5-07b (`396c248d`, `e020e2a1`): PROGMAN DDE service, session termination messages (`WM_QUERYENDSESSION`/`WM_ENDSESSION`), and virtual restart handling via `WININIT.INI` and `RunOnce`/`RunServicesOnce` keys with `runonce.exe`.
- f5-07c (`32d438af`): Reduced Win32 service idle traffic by caching client connections in `ntdll`, avoiding allocations during active sessions, and moving desktop status polls to an asynchronous worker thread.
- f5-07d (`e020e2a1`): Restart validation fixture and `f5:w32-restart` guest observer registered on the shared desktop fixture gate.
- f5-19p (`8d833fbd`): Win16 contract P0 dispositions established, routing Win16 file I/O through the VMM INT 21h backend and scheduling 32-bit segment support for post-1.0 Beta.

### Network and browser

- f6-18 (`311d33bc`): runner HTTPS cases for NetSurf — `f6:browser run= url= [now=1]` selector with the full URL grammar in the loader, kernel browser probe with a resolver override, test profile with fixture CA anchors, `https_fixture.py`, six `f6-net` cases (QEMU runs pending).
- f6-10 (`ece0ae07`): lwIP 2.2.1 TCP/IP stack imported with native `sys_arch` integration, supporting native socket system calls 78–89, DHCP client, DNS resolver, and C SDK socket headers.
- f6-13 (`24267b26`): NetSurf 3.11 browser port plan established, defining native socket fetching, BearSSL TLS, and framebuffer rendering (`libnsfb`) on the desktop v3 windowing protocol.
- f6-14 (`84f01cd2`): NetSurf Milestone 1 (M1) frontend delivered, enabling native window rendering and offline HTML/data navigation.
- f6-15 (`96ec06e1`): NetSurf Milestone 2 (M2) HTTP/1.1 fetcher delivered, featuring an asynchronous DNS worker thread, BearSSL TLS 1.2 support with converted CA bundle, cookie management, and offline error classification.
- f6-17 (`aac5cb00`): BearSSL entropy seeded per connection via `getentropy`, integrated with an internal browser readiness page, chrome reload handling on error pages, and host HTTPS acceptance tests.

### Desktop and media

- f2-86 (`ffdb437a`): Toolkit timer events in `libdeskui` decoupled from whole-window invalidation, idle polling stopped in Files, and desktop main idle loop throttled to >=10 ms sleep, eliminating heavy background CPU consumption.
- f2-87 (`aed8765d`): Add/Remove Programs control panel applet delivered, managing uninstallation across Win32, DOS, native, and bundled game packages via `GAME_QUERY`/`GAME_REMOVE` interfaces.
- f7-07 (`33fded92`): Hardware-independent 3D rendering delivered via `opengl32.dll` and WGL bindings implemented atop the `sdk/libgl` software rasterizer.
- f5-12b, f5-12b2 (`e2ac5a1e`, `7f6b61a3`, `ef66ce72`): Media Control Interface (MCI) subsystem delivered, supporting `waveaudio` (PCM/ADPCM), `sequencer` (MIDI streams via TinySoundFont), `avivideo` (`mciavi32.dll` with DrawDib), VfW codecs, and digital CD audio reading (READ CD) with analog fallback.
- f5-22 (`32d438af`): Audio CD playback integrated into `C:\WINDOWS\CDPLAYER.EXE` featuring the Tango `media-optical` icon and Start Menu accessories placement.

### Loader

- f0-55b (`a056ae8c`): splash bar visible from the first frame (centred sweep segment at tick 0, phases reported before the paint applied), console worker on its own 40 ms timer above init's level while the splash is up, one serial record per phase.
- f0-54 (`f162192b`): Loader memory budget overhauled by replacing repetitive option parsing with a shared bounded table matcher, streaming ELF program headers through the E820 scratch buffer, and reclaiming 1,303 bytes within the fixed 64 KiB loader extent with zero differential divergence across 60,102 tested selectors.
- f3-55 / fix-dosbox (`2b857092`, `19346ce6`): Added loader command-line and interactive menu parsers for `kernel=unified` alongside existing DOS conformance selectors.

### Tooling and tests

- f5-21, f5-21b (`c2ff1c90`, `4745eff8`): Automated probe registry infrastructure, write gates (`GATE_W32_FIXTURE`), and ten guest observers covering `kernel32`, fullscreen display, registry, audio, GDI, crash reporting, USER, DirectDraw, DirectInput, and codecs.
- f5-17b (`96e0dcb1`): Win32 acceptance runner harness tiers, automated fixture disk generation, recorded input event replay, and cross-selector table verification.
- Toolchain update (`5fd91e4c`): Requalified host toolchain pins for Clang, LLD, and LLVM from 23.1.1 to 23.1.3 across SDK, applications, upper DLLs, and kernel tests.
- f0-50, f0-51, f0-53 (`a57de459`, `27db294d`, `79b9536a`): Host regression repairs, including scheduler name unification (`CIUKI_SCHED_NORMAL`), firmware record headers, bounds assertions, gate test links, build image license inventories, and directive index hygiene.

## 0.9.2 (formerly labelled 0.9.2 pre-alpha) (unreleased, `main`, from 2026-10-20)

Version identity moved from 0.9.0 to 0.9.2 on 2026-10-20 (owner decision,
dev diary 2026-10-20-01). It covers everything merged on `main` since 0.9.0
began: the 0.9.0 section below stays the detailed record. Nothing of 0.9.2
is published; hardware qualification is open.

Regressions found on 2026-10-20 by the first QEMU boot of an integrated
image since the gates were suspended (dev diary 2026-10-20-02):

- Fixed (`dbb0d714`, `cc81cbb6`): since f0-44 every walk of a process's
  memory map held a whole-space pin across its service points, so another
  thread of the same process got EBUSY from mmap, buffer pins and copies to
  user memory. Native applications could not open their windows ("desktop
  connection failed: Broken pipe") and the desktop could not load its
  wallpaper. Found by bisection on QEMU (good at the f0-45 merge, bad at the
  f0-44 merge); a task now waits out another task's metadata pin, and a copy
  covered by the caller's own pin needs no second pin. Regression test
  `test_peer_walk_copy`.
- Fixed (`8f3bcda9`, `8f86c3ad`): the canonical image build failed since the
  FreeDOS reference was provisioned: games-disk directories of the DOS
  payloads, an 8.3 name, the reference trim.
- Fixed (`85b9024a`): a DOS game started from Programs > Games never left
  "Loading DOOM... Preparing...". Bisected to the f3-51 merge: the full-disk
  SHA-256 of the game base at every launch read the 27 MB games disk 512
  bytes at a time with a seek per sector, quadratic in FAT chain walks. Now
  one sequential pass in 64 KiB reads. Regression test
  `test_game_window_base_hash`.
- f3-51c (`abd1c7c1`): a per-open-file FAT cluster cursor (a sequential read
  of the 27 MB games disk: 2,801,342 → 13,295 FAT lookups) and a digest cache
  per base version (`cached=1|0` in the launch record). On QEMU TCG DOOM shows
  its start-up screen within 15 s of the click (60–90 s before) and a relaunch
  within 10 s.
- f0-49b: the pagefile mapper's cluster cursor is validated by the same chain
  stamp; a trailing trim followed by regrowth could otherwise map a cluster
  another file had taken (host test with a negative control).

Evidence status. Everything below was merged after the 0.9.0 record (from
the evening of 2026-10-12, dev diary 2026-10-13-01 onwards). Until
2026-10-19 the delivered images were also run on QEMU (`f0-smoke`, and from
2026-10-14 broader gate campaigns, recorded per image in the diary); the
last campaign ran on image `f56fcbf5…` (2026-10-19): the F0–F4 gate cases
green, with `f4-audio` 7/7 for the first time, and `f5-core` 2/2, except
four known red cases (`vm-fullscreen` on QEMU standard VGA, `quake` probe
deadline under TCG, `rtl8139` `firmware_active`, `volume-resolution-cd-usb`
with two ATAPI units; diary 2026-10-19-02). The owner then suspended the QEMU gates (diary
2026-10-19-03): what was merged after the reference laptop image `4bcd1d43…` has host
evidence only. Hardware: the owner tried more than twenty images on the
reference laptop between 13 and 19 October (diary 2026-10-13-02 to
2026-10-19-05; the last image tried is `4bcd1d43…`, findings in directives
f4-36 and f3-47); no image of the current `main` has run on hardware; the
second laptop and generic PCs have no recorded run.

### Owner decisions

- 2026-10-13: F5 becomes Windows games through a compatible Win32 API, F8
  optional native ports (diary 2026-10-13-01). Win32 contract drafted,
  decided and cross-reviewed (2026-10-13-03, 2026-10-14-07, 2026-10-14-08):
  core written by CiukiOS with the installer-facing DLLs reused from one
  pinned Wine release, Win16
  inside F5, General MIDI banks chosen by installed RAM, FreeType on every
  text path, DOS full screen on the VGA hardware as in Windows 98, one final
  image.
- 2026-10-14 and 2026-10-18: Ciuki Blue is the default theme; new shell with
  a top bar carrying the Ciuki orb and a bottom bar of open windows; Classic
  98 removed (2026-10-14-06, 2026-10-18-02).
- 2026-10-19: disk, memory, cache and real-time management on the Windows
  98/ME model, complete; QEMU gates suspended, images straight to the
  hardware (2026-10-19-03); resource-management contract accepted with a
  12-directive sequence (2026-10-19-04); CiukiDOS stays, its INT 21h file
  calls go to the VMM, FreeDOS is the conformance reference
  (2026-10-19-06); autonomous programme to completion, F5 extended to
  original installers and Windows applications, no intermediate image
  (2026-10-19-07).

### Hardware trials on the reference laptop (owner, 13–19 October)

- Method from 2026-10-15 (diary 2026-10-15-06, at the owner's request for a
  definitive solution): no hardware image without a hardware-check page,
  a system volume that repairs itself after an unclean shutdown, and serial
  output in whole records.
- Working on the hardware: native AC'97 audio heard from image `e86305de…`
  (f4-09, f4-10); UDMA2 disk, Terminal (2.5 MB) loaded in 236 ms against
  1.6–1.9 s for 1.3–1.5 MB before (f1-39, f1-44); USB keyboard and mouse
  (f1-42 and follow-ups); USB stick mounted in 58 ms on image `9af46936…`
  (f1-74, f1-81); DOS full screen on the SuperSavage (f3-32, f3-36, f3-39,
  f3-43); the hardware-check page with the Savage engine sweep that chose
  the production configuration (f0-26, f1-69); the serial capture back on
  image `c2d2a237…` once the port was enabled again in the reference laptop BIOS (f0-38
  named the cause).
- Defects found in the reference laptop trials, with their fixes merged (the later ones
  not yet tried on hardware): DOOM interrupt stalls and a DOOM VM killed at
  the DPMI IRQ return stub (f3-12, f3-23, f3-45); Quake refused by the DOS
  loader, also seen on QEMU (f3-25); the volume locked after forced
  power-offs and a lost log tail (f0-23, f0-25, f0-36); runtime PIC mask
  writes costing 2.1 ms each (f0-33); firmware input chosen on a normal boot
  (f0-37); shared IRQ 11 quarantined by one member (f0-39); the desktop
  stalled behind USB stick I/O (f1-78, f1-79, f2-78..f2-80); system-wide
  slowdown during copies and stuttering playback (f1-82, f2-84, f2-85, f4-34,
  f4-36); 110 ms stall at every DOS VM creation (f0-41).
- Still open: a periodic pause of about 2.1 ms with interrupts disabled,
  attributed to the firmware (f0-35, f0-46).

### Kernel, drivers and storage

- Latency and logging: serial records through a queue and an
  interrupt-driven transmitter (f0-21, f0-24, f0-29), bounded sections
  (f0-30, f0-44), boot log in three rotated files with protected records
  and a black box in reserved sectors (f0-22, f0-23, f0-25, f0-34),
  hardware-check page (f0-26, f0-28, f0-35), reliability audit with loader
  deadlines (f0-40).
- Storage: 64 KiB reads with READ/WRITE MULTIPLE (f1-39), ATA bus-master
  DMA (f1-44), FAT writes in place (f0-32), FIFO and per-volume locks
  (f1-78, f1-79), ATAPI and ISO 9660 robustness (f1-48, f1-54, f1-58,
  f1-76, f1-77).
- USB 1.1: UHCI/OHCI, hubs, HID with wheel, mass storage, safe removal
  (f1-42, f1-43 and their follow-ups up to f1-81, f2-74); shared PCI
  interrupts (f1-71, f1-72).
- Display: MTRR write combining, display modes, row presents (f1-23, f1-24,
  f1-40), S3 Savage 2D (f1-26 and follow-ups up to f1-69), native
  SuperSavage provider for DOS full screen (f3-32, f3-36, f3-37, f3-39,
  f3-43).
- Audio: seven more audio families (f4-11), AC'97 on the reference laptop's ICH3 and
  CS4297A codec (f4-09, f4-10, f4-15), audio pipeline audit with adaptive
  lead (f4-31, f4-32), laptop EC volume keys (f4-18, f4-21, f4-25, f4-27,
  f4-29), system sounds (f4-06, f4-12).
- Network, ahead of F6: drivers for Intel 8255x, RTL8139, NE2000 PCI,
  e1000, PCnet, Tulip, 3c90x and Rhine (f6-01, f6-08, f6-09), `/dev/net` and
  the tray icon (f6-02), NDIS miniport census (f6-03), contract draft
  (f6-00).

### Windows 98/ME-class resource management (host evidence)

Contract `docs/design/win98-class-resource-management.md` (f0-42, research
closed with the Windows 98 Resource Kit in f0-42b); diary 2026-10-19-04,
-08, -09 and the directive index.

- Cache and I/O: writeback by dirty budget, C1 (f1-82, on image
  `4bcd1d43…`); asynchronous request pool and per-controller queues with
  reader fairness, C3 (f1-83); staged FAT publication with byte-range and
  share locks, C2/C5 (f1-84); adaptive cache with stream read-ahead, C4
  (f1-85).
- Memory: one ledger with pressure watermarks and pin tokens, M1 (f0-43);
  memory objects with demand-zero and copy-on-write pages, M2 (f0-47);
  global second-chance replacement, M3 (f0-48); dynamic swap file
  `C:\SYSTEM\PAGEFILE.SWP` with idle prewrite, M4 (f0-49, merged
  2026-10-20).
- Real time: bounded loops, R1 (f0-44); 32 priority levels with boosts and
  priority donation, R2 (f0-45); capture-only interrupt top halves, deferred
  work ring and AVL timer queue, R3 (f0-46).
- Not yet: pageable DOS VM memory, D1 (f3-46, in progress).

### DOS virtual machines

- Full screen on the VGA hardware with Alt+Enter (f3-20 and follow-ups);
  Windows 9x-style idle detection (f3-17); cheaper port and interrupt exits
  and planar presentation (f3-14, f3-19, f3-33, f3-38, f3-41); DPMI return
  tracker with breakpoints on hardware (f3-34, f3-35); virtual IF and ISR
  bookkeeping (f3-15, f3-42, f3-44, f3-45); Sound Blaster DMA timing and late
  frames (f3-40, f4-35); per-VM disk cache and 48 MiB default game VM
  (f3-47).
- Quake 1.06 shareware pre-installed next to DOOM and Wolfenstein 3D
  (f3-18).
- DOS file API in the VMM (diary 2026-10-19-06, -09): contract and
  inventory (f3-48), INT 21h file and directory calls served by the VMM
  (f3-49, f3-49b), CiukiDOS binding with FCB and NLS services (f3-50),
  FreeDOS-referenced conformance battery (f3-51, f3-51b). Host evidence;
  the battery's QEMU and reference laptop runs are pending.

### Desktop and applications

- Shell: desktop as a folder (f2-42), redraw and compositor work (f1-25,
  f2-45, f2-48, f2-50), FreeType text (f2-63), message boxes, notifications
  and tooltips (f2-64), resizing from every edge, cursors and window rules
  (f2-67, f2-72), text selection (f2-68), theme and wallpaper workers
  (f2-70, f2-73), Control Panel catalog with Display Properties (f2-37,
  f2-75), AutoPlay and safe removal (f2-51, f2-74, f2-76, f2-78, f2-79),
  two-bar shell with the Ciuki orb (f2-81, f2-82, f2-83).
- Programs: Terminal (f2-46), Registry and Registry Editor (f2-47), Music
  (f4-07, f4-30, f4-34, f4-36), CiukPaint (f2-40), Graphics Demo on a
  software OpenGL subset (f2-52, f2-59, f7-01), CiukIDE with the Tiny C
  Compiler (f5-01), Device Manager with a hardware ID database built from
  the owner's INF collection (f2-41, f2-43), Files on worker threads with
  progress dialogs (f2-80, f2-84, f2-85).

### F5 — Win32 personality (diary 2026-10-19-10)

- Merged, host evidence except f5-03: tooling and census (f5-02A, f5-14A,
  f5-17A), kernel personality core (f5-03; QEMU `f5-core` 2/2 with the TCG
  #XM fallback, diary 2026-10-15-02), kernel objects and sections (f5-04),
  PE loader and ntdll (f5-05A/B), kernel32 (f5-06, f5-06b), w32srv and
  registry (f5-07A), presenter (f5-08), desktop protocol v3 (f5-09,
  f5-09B), user32 (f5-10A), gdi32 (f5-10B), DirectDraw (f5-11),
  DirectSound, waveOut and MIDI (f5-12A, partial), DirectInput (f5-13), Wine
  10.0 upper DLL and codec builds (f5-14B, f5-14C), shims and crash reports
  (f5-16), Win16 contract and NE parser (f5-19, f5-19a).
- Merged 2026-10-20 (host tests only): f5-10C (dialog manager, classic
  controls, menus and accelerators, MessageBox, TrueType font selection) and
  f5-20A (184 kernel32/ntdll/advapi32/version exports the reused Wine DLLs
  import). In progress: f5-07B, f5-10C2, f5-12B, f5-15A/B, f5-17B, f5-19
  (Win16), f5-20B/C. No original Windows game, installer or application has
  run yet.

### Tests and tools

- Runner with two QEMU slots (runner-01), USB devices and input pacing
  (runner-02..runner-04); QEMU deviations recorded: no #XM under TCG
  (2026-10-15-02), QEMU 11.1.1 TCG crashing on guest execute breakpoints
  (2026-10-16-02).
- 3D: contract draft for native Savage 3D (f7-00), review pending.

## 0.9.0 (formerly labelled 0.9.0 pre-alpha) (not released, `main`, 2026-10-09 to 2026-10-19)

First version of the Ciuki VMM line. The 0.8 line is frozen on branch
`legacy-0.8`; prerelease 0.8.3 build 849 (`868cac9`) is its last release.
`main` builds the new 32-bit kernel and a 512 MiB FAT32 image
(`make build-full`). Main prereleases stay suspended by
`config/release-policy.json`; nothing of 0.9.0 is published.

Evidence status. Every result below was measured on QEMU TCG for one image
SHA-256 (`docs/validation/2026-10-11-integrated-image-f0-regression.md`)
unless it says "hardware". Hardware qualification is open: only the reference
laptop has run this line (unattended sweeps, see "Hardware"); the second laptop
and the generic 1998–2004 desktop PCs of `docs/design/hardware-baseline.md`
have no recorded run, and F3 and F4 have no hardware evidence. A QEMU result
never qualifies a physical PC. QEMU TCG deviations are recorded in
`docs/validation/2026-10-09-f0/README.md` (FLD precision control; TCG does not
raise `#AC`, so the fault probe falls back on a page fault there while
hardware must still raise vector 17).

- Version identity: `config/version.json` is the single source
  (`0.9.2`, `pre-alpha`, previously `0.9.0`). The kernel logs `CiukiOS <version>` after its build
  banner, `uname` returns it in `version` (`release` stays the build ID), the
  desktop About window and the loader menu title show it, and
  `build-manifest.json` records it. `tests/host/test_version.py` checks that
  `VERSION`, this file and `README.md` agree with it.

### F0 — foundations (2026-10-09)

- Decide, with a second AI agent's review and the owner's mandate, to move
  to a 32-bit protected-mode kernel with Windows 95/98-class structure (dev
  diary 2026-10-09-06); write and cross-review seven design contracts before
  any code (`docs/design/`).
- Archive the 0.8 documentation and about 370 obsolete scripts in
  `legacy/*.zip`; reduce the tree from 121 GB to a few GB; add the
  `dev_diary/` record and the one-image test architecture.
- Add the F0 loader (MBR, `CIUKLDR` with fw_cfg test requests, E820
  normalization, VBE selection, ELF32 loading) and the 512 MiB FAT32 image
  builder with T1 checks and a build manifest.
- Add the Ciuki VMM kernel: paging at `0xC0000000`, GDT/TSS/IDT with a
  double-fault task, PIC with dispatcher-owned EOI, PIT at 1000 Hz, zoned
  physical allocator, kernel stacks with guard pages, user address spaces,
  priority scheduler with ring-3 preemption and a starvation boost, lazy
  FPU switching, six frozen F0 system calls, serial and framebuffer console
  (Inconsolata, OFL), allocation-free panic, resource registry with
  read-only PCI inventory, and the ten embedded acceptance probes.
- Add the test runner (`scripts/test/run.py`): shared lock, capped systemd
  scopes, qcow2 overlays, QMP, evidence parser, `result.json`; QEMU twin
  profiles for the reference laptop and second laptop (later also `qemu-min128`, `qemu-desktop-1998`
  and `qemu-desktop-2002`); hardware replay fixtures and a loader reference
  model.
- Replace the Makefile: `build-full`, `test-host`, `qemu-test-full` and
  `qemu-run-full` target the new image; the 0.8 scripts stay as
  `legacy-*` targets until each component is migrated or retired.
- Declare the project scope (dev diary 2026-10-09-10): a modern retro
  gaming OS, not a Windows clone; DOS games natively, open-source engines
  built for CiukiOS, LAN play, later Windows 95/98 games through Wine and
  3D on chosen chips. Decide a POSIX-compatible native API for F2 and a
  network step (F6); extend the plan to F0 plus eight steps (F1–F8).
- Evidence on QEMU TCG: `f0-smoke` 2/2 and `f0-core` 92/92 on the five
  profiles (image `33a68c43…`). On the reference laptop the nine non-fatal F0 probes pass
  in the hardware sweeps; the deliberate `panic` probe halts the machine and
  ends `not_run reason=reset_before_completion`, recovered by a power cycle.

### F1 — drivers, storage, FAT32, input, safe mode

- Kernel services (f1-00): sleeping mutex, wait queues, deferred work,
  generation-checked handles, registry lifecycle with quarantine, shared PCI
  IRQ chains.
- Drivers: i8042 keyboard and mouse (f1-04), framebuffer device (f1-05), ATA
  PIO (f1-06). They start at boot (f1-08); safe mode limits activations to
  the console and input. A V86 monitor with virtual PIC/PIT/RTC and a
  serialized BIOS VM provides the firmware-first input backend that the loader
  selects for the second laptop platform (f1-07, f1-07b, f1-19).
- Storage: FAT volumes mounted at boot, read-only first and read/write after
  the read gate and the durability check (f1-09); 128 KiB boot log in
  `\SYSTEM\LOGS\BOOT.LOG`; read-only RTC provider; dirty-volume recovery at
  mount (f1-26, observed as `reason=dirty_recovered` on the reference laptop); six
  deterministic corrupted-FAT32 fixtures and a crash-cut reboot case
  (f1-22, f1-24); read cases `fat12-read`, `fat16-read` and `fat32-read`.
- Loader and test infrastructure: `BOOT.CFG` options and platform detection,
  menu with safe-then-probe (f1-37), unattended hardware sweep
  (`probe=<phase>:sweep`, cursor, kernel self-reboot, f1-28), importer for
  physical captures (f1-33, f1-35).
- Hardware baseline (f1-20, owner decision 2026-10-11): one i686 image
  (CMOV) for the reference laptop, the second laptop and assembled desktop PCs of 1998–2004, no
  per-machine images.
- Evidence on QEMU: `f1-input`, `f1-storage`, `f1-fat32` and `f1-safe` pass
  in the single `f2-all` batch on image `b9c052cd…` (186 PASS; the three
  `uart-absent-*` cases need an operator, two `safe-menu-*` cases are
  physical-only and stay `not_run`).

### F2 — native processes, POSIX subset, libc, desktop

- Processes (f2-02): separate from tasks, PID 1 supervisor, restricted
  ELF32 loader with rollback, `spawn` with explicit inheritance, mmap arena,
  threads with TLS, wait words; signals (f2-04); files, paths, clocks and
  `uname` (f2-03, f2-10). The public ABI is `ciuki/abi.h`, system calls 0–68
  from f2-01, plus 69 (`devctl`), 70 (`proc_list`), 71 (`proc_terminate`) and
  72 (DOS VM window).
- POSIX subset and libc (contract `docs/design/posix-subset.md`): offline
  build of newlib 4.5.0.20241231 with the `ciuki-cc` wrapper, `crt0`,
  `libpthread` and `libciuki` (`docs/sdk.md`); the SDK headers are MIT.
  Lua 5.4.8 is built unmodified; its upstream test suite with `_U=true` exits
  zero in the guest.
- Crash isolation: the desktop runs as a ring-3 process; 100 victim cycles
  over five fault kinds leave it and a survivor running on the five QEMU
  profiles (`desktop_restarts=0`, post-fault input consumed, portrait region
  checked on the screen).
- Desktop (f2-08, f2-30): taskbar with clock, Ciuki menu built from `/Programs`
  (`/bin` until f2-35, see 2026-10-12 below),
  minimise, window protocol v2 (close requests), About window with the
  approved Ciuki portrait, Tango icons (desktop-shell cases on both laptop profiles pass).
- Applications on the `libdeskui` toolkit (f2-31, f2-32, f2-33, merged
  2026-10-11, commit `1241de1`): Files, CiukNote (`/Programs/ciuknote`) and Task
  Manager (`/Programs/tasks`, using calls 70/71 and protocol v2 opcodes 15–20
  restricted to the launched Task Manager). QEMU evidence is pending at the
  time of this entry: their cases (Files on the reference laptop profile, CiukNote on the reference laptop profile,
  Task Manager on the reference laptop profile) have not yet run on an integrated image. Update
  2026-10-12: Files on the reference laptop profile ran on image `2fdd515a…` and failed with
  `keys=0` (cause and fix in the 2026-10-12 section); the other two have no
  recorded run.
- Evidence on QEMU: `f2-process`, `f2-runtime`, `f2-desktop` and `f2-app`
  pass in the `f2-all` batch on image `b9c052cd…`, including `app-gate`
  (upstream Lua suite and supplement).

### F3 — DOS virtual machines

- VM core (f3-00) on the V86 monitor: lifecycle and admission, private FAT16
  `DOSBOOT.IMG` with a file-backed copy-on-write overlay, virtual BIOS, the
  CIUKIDOS personality booting to the COMMAND_COMPAT shell, record channel on
  port E9, probe `f3:vm-boot`.
- Memory services (f3-03): A20/HMA, XMS 3.0, UMB, EMS 4.0 (entry vector
  `F100:0000`), synthetic INT 15h memory map, second-VM admission arithmetic.
- Devices (f3-01): per-VM PIC, PIT, keyboard controller and mouse (INT 33h)
  models with IRQ delivery.
- Video (f3-02): trapped VGA at A0000h–BFFFFh, INT 10h and VBE answers, fonts,
  the `/Programs/dosbox` window and call 72, probes `vm-video` and `vm-window`.
- Evidence on QEMU: image `fcd96d6e…` is the first on which DOS VMs boot:
  `f3-vm` 195 PASS (F0–F2 prefix, then `vm-boot` and `vm-memory` on
  the reference laptop profile, the second laptop profile and `qemu-min128`), `f0-smoke` 2/2, `f2-all` 189
  PASS (the three `uart-absent-*` operator cases excepted). `vm-devices`
  passes on those three profiles on a worktree image; `vm-devices` and
  `vm-video` pass on the three profiles of the integrated image `e0af9210…`.
- Kernel-owned DPMI 0.9 host (f3-04: six stages, LDT at GDT index 8,
  INT 2Fh AX=1687h entry, DPMI16/DPMI32 conformance clients and a DOS/4GW
  client built with Open Watcom; `f3:dpmi` cases) and per-VM Sound Blaster
  16, OPL3 and 8237 DMA state models with the F4 consumer interface (f3-05;
  `f3:vm-audio-state` cases): merged with host evidence (327 host tests,
  libx86emu guest runner DPMI16/DPMI32/DOS4GW PASS); on QEMU `vm-audio-state`
  passes on the three profiles (image `e0af9210…`) and `dpmi` passes on the
  three profiles (image `d70cf673…`, with the TCG data-limit rule of
  2026-10-12). DOS workloads (f3-06): DOS/4GW probe loops, DOOM
  timedemo and Wolfenstein 3D from local, never redistributed game files on
  a per-run fixture disk, a starvation gate, protected-mode VGA access for
  DOS/4GW programs and a V86 monitor that traps only at shadow and IRQ
  boundaries; DOOM completes its timedemo in the host guest runner and on
  QEMU (see 2026-10-12 below). F3 has no recorded hardware run.

### F4 — audio, optical media, NTFS read-only

- Contract `docs/design/f4-audio-media-contract.md` approved 2026-10-11.
- Native audio (f4-01): `/dev/audio`, `/dev/mixer`, call 69, integer mixer,
  Intel ICH AC'97 backend for five PCI IDs, persistent master volume,
  probe `f4:audio-native` with a WAV checker. native audio on the reference laptop profile passes on
  image `38a7b4e7…` (4.0 s capture, six windows at 440/880 Hz).
- Optical media (f4-02): ATAPI PIO, ISO 9660/Joliet through the `fs_ro`
  interface, probe `f4:optical` with eight cases; optical L1 on the reference laptop profile
  passes on image `38a7b4e7…`.
- NTFS read-only (f4-03, f4-04): independent `ntfs_ro` library (GPL-2.0-only,
  no NTFS3 code) with 27 deterministic fixtures and 14 host tests; mounts
  through `fs_ro`, cache halves and on-demand optical cache slots, probe
  `f4:ntfs-ro` with 12 `f4-media` cases, all passing on QEMU (image
  `e0af9210…`, scratch suite `zz-media`, 18 cases with the optical ones).
- DOS VM audio path (f4-05): every DOS VM owns a mixer source; SB16 PCM is
  converted at the programmed rate and OPL3 is synthesised by an integer C
  port of the DOSBox DBOPL (GPL-2.0-or-later), paced 56 ms behind the VM
  clock with CT1745 gains; `f4:vm-audio` cases pass on the three QEMU
  profiles after the 2026-10-12 idle-tail fixes (image `d70cf673…`).
- Not in this version: ESS Maestro-2E backend and 2D acceleration
  (deferred by the contract).

### 2026-10-12 — desktop shell, applications, DOS games, retro namespace

Integrated on branch `wt/integ2` (night of 2026-10-11/12 and the day), toward
a usable pre-alpha. Directives: f2-30 to f2-36, f3-01 to f3-08, f4-04, f4-05.
Evidence per image is in
`docs/validation/2026-10-11-integrated-image-f0-regression.md`
("2026-10-12 integration images"); the newest image, `8435a16a…`
(commit `96027a71`), has had no QEMU campaign.

Desktop and UI

- Quiet normal boot (`docs/boot.md`): the loader shows one hint line, the
  kernel draws the original Ciuki photograph (deterministic 512x384 RGB565
  conversion, pinned) and keeps the console dark until the desktop; the
  console returns on a panic, a lost desktop or after 120 s. System call 73
  `ciuki_power` reboots or powers off through ACPI S5 (storage synced first,
  trusted desktop only). `normal-boot` cases in `f0-smoke` check the path.
- Desktop shell (f2-30 follow-up): the Ciuki (Start) button at the left end of
  the top bar (rounded gradient face, approved portrait) opens Programs,
  Documents, Settings, Help, Run... and Shut Down...; taskbar with window
  buttons and a tray (volume popup, clock); desktop icons with context menus,
  readable labels (soft halo, translucent selection); Run dialog, Alt+Tab,
  Alt+F4, About with the dedication. The tagline is
  `Classic computing, one woof at a time.` (owner decision), shown in About.
- Looks: theme engine with Platinum (default), Ciuki Blue and Classic 98;
  Inter and Inconsolata UI fonts rasterised from the OFL sources; one frame
  painter gives every window and dialog the same 24 px title bar.
- Window resizing (f2-34): borders, corner and zoom, protocol v2.1 with
  client-allocated replacement surfaces (no kernel or ABI change) and toolkit
  relayout in the applications.
- Icons: the full Tango 0.8.90 store (`/system/icons/tango.cis`, 246 names at
  16/22/32/48 px, pinned hashes) with one size per place (menus 16, Files
  toolbar 22, dialogs and built-in windows 32, desktop 48) and distinct icons
  per program.
- Wallpapers: six procedural wallpapers and PNG/JPEG/BMP files (stb_image
  2.30) from `/system/wallpapers`, including the owner's three Ciuki scenes
  (Ciuk2 in `fill` position is the default); positions Center, Tile, Stretch,
  Fit and Fill; image decoding is deferred so the first desktop frame and the
  Control Panel preview do not stall under TCG.

Applications

- Files (f2-31, f2-36): a "Computer" view with the drives `C:`, `D:`... from
  `/mnt`, drive-letter paths (`C:\Programs`), Places Computer, Programs,
  Documents, System and Games; `dev`, `mnt` and `tmp` are hidden in `C:\`.
- Control Panel (Display with theme, wallpaper, position and desktop colour;
  Mouse; Keyboard with the Italian layout; Sounds; Date & Time; System) over
  `desktop.cfg`; accessories recovered from 0.8 (Calculator, Character Map,
  Clock, CiukiOS Help, Volume Control, Image Viewer) and a recent-documents
  list (`docs/design/legacy-0.8-feature-inventory.md`).
- Namespace (f2-35, owner decision): programs keep the POSIX view over the
  drives, with `/bin` renamed `/Programs` and `/home` renamed `/Documents`;
  `System` and `Games` are created with long names; amendment in
  `docs/design/posix-subset.md`.

DOS and virtual machines

- DOOM 1.9 and Wolfenstein 3D 1.4 shareware are pre-installed on
  `C:\GAMES\CIUKIGAM.IMG` (`third_party/games` with their licence texts,
  `scripts/build_games_disk.py`, Programs > Games, `dosbox --name`); every DOS
  window boots that disk with the kernel DPMI host. Registered game data is
  refused by the builder. The Wolfenstein 3D bundling clause of
  `VENDOR.DOC` is an open owner decision.
- DOS window and games: INT 16h wake-up of the CIUKIDOS shell, workload-disk
  lookup without a 20 KiB heap request (ENOMEM), VGA input status 1 on the
  programmed vertical timing, burst emulation of VGA stores (Wolfenstein 3D
  scalers from about 11-15k faults per frame to 76-152), direct linear window
  for chained mode 13h including DPMI clients (f3-07), virtual IF restored on
  POPF/IRET in the DPMI host, and the TCG data-limit rule for the DPMI clients.
- DOS VM audio (f4-05 follow-up): with a VM source attached the idle tail
  keeps 8 periods, and a drained tail stops the transport normally.
- Kernel review fixes (f3-08, from a read-only Codex review): DPMI virtual-IF
  trap keyed on DR6.BS with one-shot arming, PUSHF/POP detection decoded
  forward, VGA burst preflight and refused LOCK forms, `ciuki_power` retrying
  a failed sync, `_S5` parsing with PkgLength, SCI_EN required before PM1
  writes, audio tail stops only on proven silence.

Build and test

- Runner: QMP replies awaited up to 10 s (a late reply is a timeout), five
  seconds of reaping grace, optical fixtures as an explicit `ide-cd`,
  repeated `query-status` exchanges not logged, `-d nochain` with `-icount`
  (QEMU 10.2-11.1 crash under self-modifying DOS games, recorded as a
  deviation), `normal-boot` screen heuristics updated for the new desktop
  (Ciuki button in the top bar, wallpaper work area). Desktop gate
  scenarios hold their input until the launched program shows its first
  frame (root cause of the `keys=0` failures of Files on the reference laptop profile and
  desktop-shell on the second laptop profile); the runner names the failing contract. Scratch
  suites stay untracked.
- Host suites on `96027a71`: desktop 56 OK, normal-boot 14 OK, gate 10 OK,
  kernel host tests OK, runner 85 OK (2 skipped).
- QEMU (TCG, one image per result): image `2fdd515a…` `f0-smoke` 4 PASS,
  DOOM, DOOM with sound and Wolfenstein 3D PASS, desktop-shell on the reference laptop profile
  PASS, Files on the reference laptop profile FAIL (`keys=0`, fixed on the host in `96027a71`, not
  re-run); image `5dd760ee…` DOOM PASS with f3-08. Not run: the campaign of
  `8435a16a…`. QEMU 11.1 itself crashed three times in TB invalidation
  during DOS workloads (deviation recorded).
- Hardware image for the reference laptop: `build/hw/ciukios-hw.img`, SHA-256
  `893a83e0f24b515b1daa24d06da8fb22fc2c434a805d7b48343624d06bdc3421`
  (`BOOT.CFG` `safe=0 serial=1`), handed to the owner for a direct test; no
  hardware result is recorded for it.

### Hardware (reference laptop only)

- The reference laptop boots the integrated image from disk, mounts C: read/write with the
  boot log and shows the desktop with the portrait. Three unattended sweeps
  (33, 35 and 35 boots) ran F0, F1 and F2 probes; the third (image
  `6ed146ab…`, capture `77777777`) ended `SWEEP_END passed=29 failed=4
  not_run=2`. `app-gate`, `fd-table` and `fat-read` pass; the four failures
  are `input`, the `crash-isolation` interaction under an operator's event
  stream, the `channel-eintr` subcase of `signals-fault` and the `safe` step.
  The diary attributes them to criteria written for QEMU (exact stimulus
  totals, a safe-mode step outside safe mode, a thread state sampled as
  `T_READY`), addressed by f1-34, f1-36 and f2-23; their re-run on hardware is
  not recorded here. No second laptop or generic desktop PC run is recorded.

## 0.8 line — final state (2026-10-09, branch `legacy-0.8`)

- Commit the two-laptop hardware work of test images R6–R17 (modular kernel
  memory layout, VMFORK diagnostics, session disk ATA, Mach64 backend, S3
  qualification logging); the physical findings are in dev diary
  2026-10-09-01. Prerelease 0.8.3 build 849 closes the line.

## 0.8.3 post-release integration — 2026-10-04 (browser runtime checks pending)

- Add a bounded CiukWeb pipeline: basic HTML, GET forms and XMS-backed
  PNG/GIF/baseline-JPEG images; a CSS style worker; a BearSSL TLS 1.2 worker;
  and an mQuickJS worker with a limited classic-script/DOM bridge. Target builds
  and host parser/engine checks pass; browser-level TLS/CSS/JavaScript runtime
  validation remains pending. This is not full CSS, a complete DOM, or Internet
  Explorer equivalence. Adam7 PNG and progressive JPEG remain unsupported, and
  GIF displays its first frame.
- Reduce the AC'97 queue from eight 1,024-frame descriptors to eight 256-frame
  descriptors: about 46 ms queued at 44.1 kHz versus about 186 ms. Post-change
  Doom playback ran with 6–8 descriptors queued and no new underruns during
  the sampled interval. The PCM capture does not qualify latency through the
  final host speaker backend.
- Show About at startup by default, with “Don't show this at startup” to
  suppress it; redraw active titles after focus returns. Focused Linux QEMU
  checks verified the default and saved preference across reset, plus title
  reactivation after desktop focus.

## 0.8.3 — 2026-10-04

- Fix the permanent Doom launch stall after network traffic: preserve physical
  IRQ self-masking and let level-triggered devices acknowledge their own IRQs.
- Stream and filter large HTTP responses within the existing document buffer,
  follow HTTP redirects and report partial pages without aborting the transfer.
- Separate About and Credits, preserving Ciuki's dedication and the startup
  preference; fit both pages at the compact desktop resolution.
- Add native VirtIO GPU 2D presentation, retained VGA frames and independent VM
  clocks; suppress identical uploads and transfer actual pixel damage.
- Stop desktop meters from triggering a full-scene repaint every second; correct
  the banked compositor's scratch capacity load to prevent 16-bit mode overruns.
- Add physical/virtual PS/2 wheel support and scrolling in desktop applications.
- Add Display Properties with adapter/driver/monitor details and graphical
  resolution preview, confirmation and automatic rollback.
- Start the resident network service automatically for a detected packet
  driver; move Ciuki Web requests into a cooperative native HTTP client.
- Open About at startup instead of Application Library, with a saved checkbox;
  fit window captions to their available title space.
- Keep trusted GUI utility output off the display; update release packaging,
  memory-capped push builds, documentation and screenshots.

Detailed qualification and limits: current status.


All notable project-level changes are tracked here.
This changelog is intentionally concise. Every completed task should update the topmost unreleased section (`0.9.2 pre-alpha`) unless the task cuts a release section.

## Earlier development snapshot — 2026-10-01

- Reworked the README as a screenshot-led overview and split build steps,
  current status and compatibility details into short linked guides. Older
  phase notes remain available in collapsible history documents.
- Chose C/OpenWatcom for native `.APP` modules and 32-bit DOS/4GW programs.
  Added CiukWeb as a native desktop browser with mTCP `HTGET` transport and
  an HTTP text/link view. Bundled a pinned TinyGL static library, headers,
  license and a software-rendered triangle demo; full OpenGL conformance and
  guest GPU acceleration remain open.
- Presented queued desktop damage before VM polling so CiukPaint strokes
  appear while dragging. Narrowed DOS-window repaint to changed video bands,
  corrected forked-VM timer calibration and delivered virtual SB16 completion
  IRQs in the same audio pass. Focused DOOM, Paint, browser, OpenGL and cursor
  gates pass. The current image has 26/26 VM-window gates passing across
  resource-bounded serial recovery runs after a host reboot; the automated
  profile was interrupted and is not recorded as one uninterrupted pass.
- Added a fixed-size QEMU recording runner with KVM, NE2000 Internet NAT,
  preferred guest EDID and optional host OpenGL presentation. A QEMU gate
  checks the 1280×800 window across desktop, DOS and VGA preview modes. The
  opt-in VGA-fast Doom-vanille timedemo passed at 194 realtics for 350
  gametics after the benchmark learned to enter DOS from the desktop.
- Added mTCP HTGET. A GPL MicroWeb prototype was adapted and tested in an M4
  DOS window, then removed from the current image when CiukWeb took over the
  desktop browser role. The experiment and its source/license record remain
  in the dated validation notes.
- Refined the desktop top bar into five aligned, clickable readings for sound,
  network, CPU, free conventional memory and disk activity. The Ciuki portrait
  now opens the system menu; duplicate lower-bar buttons and wallpaper status
  overlays were removed.
- Reworked About into separate system, project and dedication sections. Added
  an IPv4 network panel that saves its profile and updates the running Ciuki
  network service. Captured fresh QEMU screenshots for the README.
- Expanded Network with host name and MTU settings, subnet-mask validation,
  PCI adapter details, packet-driver/MAC status and direct Device Manager and
  Drivers controls. DHCP can start the network service, obtain a lease and
  return to the desktop. Fixed grouped controls swallowing clicks and restored
  command execution from module windows. The focused QEMU gate covers static
  settings, invalid input, adapter navigation, an NE2000 PCI DHCP lease and
  driver disable across reboot. A compact layout keeps the panel usable at
  640×480.

## pre-Alpha v0.8.0 (in development; 2026-09-30)

- The current development image reports 0.8.0 in the kernel, shell, setup,
  editor and About window. The system About now includes open-source credits,
  GPLv2 copyright, Alcybercloud.it attribution and the owner's approved
  dedication to Ciuk.
- Added long FAT16 names through the resident LFN extension, CiukNote,
  CiukPaint, refreshed desktop controls, Device Manager and a licensed era
  driver catalog. Their focused QEMU gates passed on the feature builds.
- M4 complete for its tested QEMU scope: DOS windows own forked VMs. The focused QEMU gate on the
  final development image passed original DOOM and doom-vanille with Files
  open, bounded close, two
  text VMs, click focus, keyboard routing and independent close. The desktop
  event loop now handles input before continuous guest-video damage, avoiding
  a redraw loop that starved mouse clicks. The DOS-window harnesses now test
  behavior through the module interface; the final 0.8.0 VM-window profile
  passes **26/26** gates. The HDPMI lifetime gate also passes after its
  unhandled physical IRQ path was corrected.
- A DOS guest I/O gate now verifies INT 33h movement and clicks, SB16 DMA,
  OPL and captured PCM audio inside an M4 window. The original DOOM gate
  passed again after the PS/2 packet delivery fix.
- The README now has a dated history and QEMU screenshots, including DOOM
  and two DOS windows from the passing focused M4 gate.

### 27–29 September increments

The desktop, monitored VGA session, guest input/audio devices and M1–M3 VM
manager converged. QEMU debugging found interrupt, memory, video and DOS
return faults that were corrected before M4. The
detailed engineering record
retains the individual fixes and evidence boundaries.

## pre-Alpha v0.7.1 (2026-09-01)

- Closed the Phase 5 loader/kernel ownership boundary on the `full` and
  `full-cd` images. The DOS kernel, shell and installer became independently
  loaded components with versioned interfaces and size checks.
- Expanded bounded QEMU coverage for external DOS programs, Doom/doom-vanille,
  legacy audio, packet networking and the Live/install CD. Results retained
  their exact workload limits; Phase 6 and Phase 7 were not closed.
- Tuned KVM and optional VGA-fast execution, mouse capture and DOS process
  return. A Windows 3.1 workflow was tested at the time; Windows 3.1 was
  subsequently removed from the current image.

The detailed 0.7.1 engineering record
keeps the original probes, timings, fixes and failure boundaries.

## pre-Alpha v0.6.7 (2026-05-08)

1. Rebased the roadmap after Phase 4: DOOM visual gameplay is closed, while Stage1/runtime split work, broader DOS app compatibility, legacy audio, and full/full-CD hardening are the next priorities.
2. Advanced the Stage1/runtime split foundation with `\SYSTEM\RUNTIME.BIN`, runtime service-table probing, callable service ids 1-5, corrupt-runtime fallback checks, default-drive state bridging, and Stage1 size recovery.
3. Hardened full-profile DOS compatibility across C:/D: drive state, per-drive CWD, FAT16 path/create/open/delete/rename behavior, INT 21h country/IOCTL/switch/PSP/handle/memory services, and external app return-state handling.
4. Expanded external DOS application evidence with CIUKEDIT/GFXSTAR smoke coverage, optional DOSNavigator packaging/startup validation, shell chrome isolation, temporary INT 10h/INT 33h external-app handling, and DOSNavigator-focused stability fixes.
5. Restored and revalidated DOOM startup/gameplay after memory-map and allocator regressions; improved DOOM/DOS taxonomy lanes with honest `runtime_stable` and `visual_gameplay` classification.
6. Hardened the full-CD Live/install path with the direct El Torito ISO as primary output, visual SETUP UI, destructive HDD install flow, `FORMAT.COM`, topology guards, eject-before-reboot prompt, batched install I/O, and reference laptop real-hardware follow-ups.
7. Added public docs for DOS compatibility and legacy audio planning, updated support links, cleaned obsolete project artifacts, and aligned release-facing metadata for `CiukiOS pre-Alpha v0.6.7`.

## pre-Alpha v0.6.5 (2026-05-05)

1. Established the Stage1/runtime split as the structural direction: Stage1 remains loader-first while runtime, shell, driver/CD policy, diagnostics, and module responsibilities migrate toward loaded components under `\SYSTEM`.
2. Added the inert `src/runtime/runtime.asm` artifact, packaged it as `\SYSTEM\RUNTIME.BIN`, documented the split plan, and kept default full/full-CD boot behavior stable.
3. Validated the slice across active full/full-CD build, QEMU smoke, shell, driver, setup, Stage1 selftest, runtime-probe, and DOOM taxonomy lanes.
4. Updated version, banner, ISO label, README, roadmap, and release metadata for `CiukiOS pre-Alpha v0.6.5`.

## pre-Alpha v0.6.3 (2026-05-05)

1. Promoted the full-CD profile into the main Live/install media path with direct El Torito hard-disk boot, D: live shell behavior, SETUP destructive install support, and disposable HDD install validation.
2. Added CHS/EDD boot and setup hardening, CD/HDD probe lanes, installed-HDD boot checks, and user-facing QEMU run/test targets for the full-CD profile.
3. Improved shell and FAT16 DOS behavior around drive semantics, current-directory preservation, prompt recovery, case handling, footer telemetry, and repeated COM/EXE execution stability.
4. Added DOOM `runtime_stable` taxonomy classification so post-video observation failures are reported honestly instead of being hidden behind earlier startup stages.

## pre-Alpha v0.6.1 (2026-05-04)

1. Closed Phase 4 as DOOM gameplay playable on the full FAT16 profile: DOOM launches through DOS/4GW, loads WAD data, reaches video/gameplay runtime, and was manually confirmed playable by the project owner.
2. Added the full-profile DOOM taxonomy harness, local-only DOOM payload packaging, and staged runtime fixes across MZ loading, FAT16 read/seek behavior, PSP/MCB setup, DOS memory strategy, XMS move support, and DOS extender startup classification.
3. Closed the Phase 4 installer execution lane with deterministic setup scenario coverage and release-facing documentation updates.

## pre-Alpha v0.5.4 (2026-05-01)

1. Improved shell input stability for hold-key repeat, line wrap, and backspace behavior.
2. Stabilized FAT16 shell footer telemetry and revalidated cross-profile build/regression lanes.

## pre-Alpha v0.5.3 (2026-04-30)

1. Stabilized shell `move`/`mv` behavior across floppy and full runtime profiles.
2. Fixed `INT 21h AH=56h` rename/move behavior and revalidated shell command regression lanes.

## pre-Alpha v0.5.2 (2026-04-29)

1. Closed Stage1 DOS command regressions across floppy and full profiles.
2. Stabilized critical INT 21h read/write/seek return paths and floppy image write behavior.

## pre-Alpha v0.5.0 (2026-04-28)

1. Stabilized Stage1 startup, shell entry, prompt/input paths, drive/CWD state, and QEMU stderr observability for more deterministic bring-up.

## pre-Alpha v0.5.0 (2026-04-22)

1. Restarted the project from a clean legacy BIOS x86 architecture baseline.
2. Introduced the initial `floppy` and `full` build profiles with build/QEMU smoke scripts and baseline branch/documentation discipline.
