# F5 Win32 personality: Windows games of 1996–2004 on CiukiOS

Author: Claude (for the lead). Directive: f5-00. Date: 2026-10-13.
Status: draft for the lead's review, the Codex cross-review and the owner's
decisions listed under "Open questions for the owner". No code, build, QEMU
or hardware result is claimed by this document.

> **Superseded in part by user security** (sec-user-06 reconciliation, 2026-10-28). Tokens, SIDs, user names, CSIDL folders,
> HKCU/HKLM, one window server per session and the SYSTEM registry broker follow
> [Win32, native and DOS interfaces](user-security-contract.md#8-win32-native-and-dos-interfaces) and K-Q5
> ([decisions](user-security-kernel.md#decisions-and-precedence)). Host evidence H07/H11; runtime case su-04-roles.

## Scope and authority

**[F5]** marks a requirement that becomes mandatory in step F5 and stays
binding afterwards; **[F6]** and **[F7]** mark the parts of this contract that
depend on those steps. MUST identifies a requirement, SHOULD a
recommendation and MAY an option. Normative tables MUST be read as
requirements, including their enumerated values and exclusions. Numbers,
limits, layouts and budgets below are proposed CiukiOS policy informed by
Microsoft's documentation; they are not Microsoft requirements and not
measurements.

**[F5]** Implementations MUST follow this document together with
[execution-abi.md](execution-abi.md) (F2 extension and its amendments),
[posix-subset.md](posix-subset.md), [vfs-storage-contract.md](vfs-storage-contract.md),
[device-firmware-ownership.md](device-firmware-ownership.md),
[f4-audio-media-contract.md](f4-audio-media-contract.md),
[boot-memory.md](boot-memory.md), [hardware-baseline.md](hardware-baseline.md),
[test-architecture.md](test-architecture.md), the desktop protocol in
[../desktop.md](../desktop.md) and, for networking, the F6 draft
[network-contract.md](network-contract.md). The F0–F4 QEMU gates MUST keep
passing on every integrated image. The native F2 ABI MUST NOT change for
native ELF programs: every kernel addition in this contract is additive and
applies only to processes whose personality is `win32`.

The owner's decision of 2026-10-13 (dev diary 2026-10-13-01) makes F5 the
Win32 personality — "an API Win32 compatible and working, to install and run
the Windows games of the era without additional steps" — and makes F8 the
optional native ports. It supersedes the phase assignment of the F5 and F8
rows in posix-subset.md's consumer table; those rows remain a historical
record of the F2 boundary.

**Directive numbering.** `f5-01` already exists
([f5-01-native-ide-and-compiler.md](../directives/f5-01-native-ide-and-compiler.md),
Tiny C Compiler and CiukIDE, assigned under the earlier F5 scope and merged
on 2026-10-12). To avoid overwriting it, this contract numbers its
directives **f5-02 to f5-18**. The lead MAY renumber them (question Q1).

## Goal and non-goals

### Goal

- **G1.** A player installs a Windows game of 1996–2004 with its original
  installer — from a CD, an ISO image or a downloaded setup program — and
  plays it from the Start menu, as on Windows 98 SE or ME, with no extra
  configuration step. Uninstalling through the Control Panel works when the
  game registered an uninstaller. The game data stays the player's copy.
- **G2.** PE32 executables and DLLs for i386 (`IMAGE_FILE_MACHINE_I386`), GUI
  and console subsystems, linked by the compilers and linkers of the era
  (Microsoft Visual C++ 4.x–7.x, Borland/Inprise, Watcom, Delphi, MinGW) and
  compressed by the common executable packers when they only use documented
  APIs.
- **G3.** The API surface games of the era used: kernel32, user32, gdi32,
  advapi32, winmm, DirectDraw 1–7, DirectSound 1–8 (playback), DirectInput
  3–8 (keyboard and mouse), the common controls, common dialogs and shell
  functions installers need, COM in-process servers, version and INI APIs.
  Direct3D 7/8 and OpenGL are F7; Winsock and DirectPlay are F6.
- **G4.** One canonical image for every machine (owner decision 2026-10-11);
  128 MiB is the reference RAM for the gate.
- **G5.** Containment: a Win32 crash, hang or exit never takes down the
  desktop, another process or a DOS VM, and always restores the desktop's
  display mode and input.
- **G6.** Honest diagnostics: every missing DLL, export or unimplemented
  behaviour is reported by name, on screen and in the serial/boot log.

### Non-goals

- **N1.** General Windows desktop compatibility: office suites, browsers,
  development tools, .NET, Java, services, multiple users, access control.
  Security APIs succeed without enforcement, as on Windows 9x.
- **N2.** Kernel-mode code of any kind: VxDs, `.sys` drivers, `DeviceIoControl`
  to drivers, ring-0 copy protection (SafeDisc, SecuROM, StarForce) and
  anti-cheat. Retail titles that require them are out of scope; the
  personality MUST fail such a request with a named diagnostic and MUST NOT
  emulate or bypass a protection scheme.
  Amendment (owner decision 2026-12-08 14:55, directive fx-safedisc): SafeDisc 2
  is supported through the operating-system services the protection uses
  (ASPI for Win32, the Configuration Manager registry keys, the raw CD reads
  and the step the protection takes at ring 0); it is never bypassed,
  cracked or patched, and no game or protection file is modified. Which
  operating-system path serves its ring-0 step (the emulated Windows 9x
  path or the Windows NT path with a CiukiOS `secdrv` answer) is the owner's
  open decision (fx-safedisc D1, D2, D4). The rest of N2 stands for every
  other protection and driver.
  Amendment (owner decision 2026-12-08 21:30, fx-safedisc round 4): path B,
  the Windows NT route. A SafeDisc 2 title matched by its own shim entry
  (SHIMS.INI, keyed on the protected executable and the SafeDisc 2 wrapper
  signature, never global) is answered as Windows XP in its own process and
  gets a CiukiOS user-mode `\\.\Secdrv` service that answers as Macrovision's
  `secdrv.sys` 4.3.86 (no kernel code, no access to memory or ports), the
  Service Control Manager's preinstalled `Secdrv` and the NT SCSI
  pass-through on its optical drives (MEDIA_CD_SCSI with the WNASPI32
  rules). D2 (Windows 98 VMM bytes) and D4 (the Win16 path) are not needed.
  The pass-through's full command set is the administrators' (Windows XP
  SPTI); other interactive users keep the read-only list
  (`docs/design/user-security-kernel.md`). Records: `docs/validation/fx-safedisc.md`
  section 9.
- **N3.** Win16 (NE) executables, including 16-bit installer stubs, unless
  the owner answers question Q3 otherwise. DOS programs keep running in DOS
  windows (F3); starting them from a Win32 process is a MAY (f5-15).
- **N4.** Windows binary drivers (display, audio, printer, codec drivers
  shipped as VxD or `.drv`).
- **N5.** NTFS-specific semantics, alternate streams, ACLs, junctions; 64-bit
  images; the NT native API as a public application interface.
- **N6.** Windows Update, Internet Explorer and HTML
  rendering, DirectShow filter graphs beyond MCI AVI playback, DirectMusic
  and DirectPlay voice (DirectMusic MAY follow the gate if a chosen title
  needs it).
- **N7.** Physical port I/O, physical memory access and DMA by applications.
  Selected ports MAY be emulated by a shim (W20); none reaches hardware.
- **N8.** Printing, TAPI, MAPI, scanners, joystick and gamepad hardware (no
  CiukiOS driver exists; DirectInput reports no game controllers).
- **N9.** Game payloads in the canonical image or in any release artefact.
- **N10.** Bit-exact reproduction of Windows 98 internals: the 9x shared
  arena, VxD services, Win16Mutex, thunks, the 9x heap layout.
- **N11.** Performance parity with Windows 98 on identical hardware is a
  measurement recorded for every title, not by itself a gate (question Q7).

## Sources

Primary references checked on 2026-10-13. The decisions below cite them
where they rely on them; anything not backed by a source here is labelled
as CiukiOS policy.

| Source | Used for |
| --- | --- |
| Microsoft, [PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format) | Headers, sections, base relocations, import/export/delay-load/TLS/resource/load-config directories, alignment rules. |
| Microsoft, [DLL search order](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-search-order), [DLL redirection](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-redirection), [DllMain](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-entry-point-function) | Search order with safe DLL search mode off (era behaviour), KnownDLLs, loader-lock rules. |
| Microsoft, [Thread Local Storage](https://learn.microsoft.com/en-us/windows/win32/procthread/thread-local-storage), [Fibers](https://learn.microsoft.com/en-us/windows/win32/procthread/fibers), [Process and thread functions](https://learn.microsoft.com/en-us/windows/win32/procthread/process-and-thread-functions) | TLS slots, fibers, process/thread lifetime. |
| Microsoft, [Structured exception handling](https://learn.microsoft.com/en-us/windows/win32/debug/structured-exception-handling), [Exception dispatching](https://learn.microsoft.com/en-us/windows/win32/debug/exception-dispatching), [EXCEPTION_RECORD](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-exception_record), [CONTEXT](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-context), [TEB](https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-teb) | Exception records, contexts, dispatch order, documented TEB offsets. |
| Microsoft, [VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc), [VirtualProtect](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualprotect), [Memory limits for Windows releases](https://learn.microsoft.com/en-us/windows/win32/memory/memory-limits-for-windows-releases) | Reserve/commit, 64 KiB granularity, protections, 2 GiB user space for 32-bit processes. |
| Microsoft, [Wait functions](https://learn.microsoft.com/en-us/windows/win32/sync/wait-functions), [Asynchronous procedure calls](https://learn.microsoft.com/en-us/windows/win32/sync/asynchronous-procedure-calls), [MsgWaitForMultipleObjects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjects), [Process security and access rights](https://learn.microsoft.com/en-us/windows/win32/procthread/process-security-and-access-rights) | Waitable objects, 64-handle waits, alertable waits, message waits. |
| Microsoft, [Registry](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry), [Registry hives](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-hives), [Uninstall registry key](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key), [Application registration (App Paths)](https://learn.microsoft.com/en-us/windows/win32/shell/app-registration), [GetPrivateProfileString](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestring) | Keys installers and games use; INI files. |
| Microsoft, [Naming files, paths and namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file), [GetShortPathName](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getshortpathnamew), [GetDiskFreeSpace](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespacea), [MoveFileEx](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa) | Path syntax, short names, free-space arithmetic, delayed replacement. |
| Microsoft, [OSVERSIONINFOA](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-osversioninfoa), [CreateToolhelp32Snapshot](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-createtoolhelp32snapshot), [ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex), [QueryPerformanceFrequency](https://learn.microsoft.com/en-us/windows/win32/api/profileapi/nf-profileapi-queryperformancefrequency), [timeBeginPeriod](https://learn.microsoft.com/en-us/windows/win32/api/timeapi/nf-timeapi-timebeginperiod), [Multimedia timers](https://learn.microsoft.com/en-us/windows/win32/multimedia/multimedia-timers) | Version identity, process snapshots, restart requests, timing. |
| Microsoft, [Windows GDI](https://learn.microsoft.com/en-us/windows/win32/gdi/windows-gdi), [DirectDraw](https://learn.microsoft.com/en-us/windows/win32/directdraw/directdraw), [DirectSound (legacy)](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416960(v=vs.85)), [DirectInput (legacy)](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416842(v=vs.85)), [Winsock 2](https://learn.microsoft.com/en-us/windows/win32/winsock/windows-sockets-start-page-2) | API semantics of GDI and the DirectX 7/8-era components. The DirectX 7.0 and 8.1 SDK help files are the authoritative period documents; the import directive f5-02 MUST record which archived copies were consulted. |
| R. Chen, [mapping the same shared memory twice](https://devblogs.microsoft.com/oldnewthing/20120127-00/?p=8433) | Windows 95 and NT return different pointers for repeated views; neither may be relied upon. |
| Internet Archive items listed in "Acceptance set" | Installer files, sizes and SHA-1 digests published by the archive; installer engines identified on 2026-10-13 from the first MiB of each file. |

The Microsoft pages above are current documentation: where Windows 98
behaved differently from what they describe, the difference MUST be
established from the period SDK documentation or by a recorded experiment on
Windows 98 SE, and noted in the directive's report before it is implemented.

## Repository comparison

Checked on `main` `0d0a73ea` with bounded reads of the contracts and of
`src/kernel/arch/desc.c`, `src/kernel/core/fpu.c` and
`src/kernel/include/ciuki/abi.h`. These are existing mechanisms, not
evidence of Win32 support.

| Existing mechanism | Consequence for F5 |
| --- | --- |
| execution-abi.md "Native executable format": ELF32 `ET_EXEC` only; "PE32 is not accepted by the native loader; it is a later compatibility personality (decision D4)". | The kernel recognises PE at spawn and creates a `win32` process (W1); the ELF loader is unchanged. |
| Native layout: user range `0x00000000–0xBFFFFFFF`, ELF at `0x00400000–0x0FFFFFFF`, heap below `0x20000000`, mmap arena `0x20000000–0xBFBFFFFF`; mmap only private anonymous, no `MAP_FIXED`, no W+X, no file-backed or shared mappings. | A separate Win32 virtual-memory service with fixed placement, reserve/commit, W+X, guard pages and section views (W8, W9). F2 mmap/brk are refused in `win32` processes. |
| `desc.c`: GDT index 7 is the per-thread GS TLS descriptor (selector `0x3b`), index 8 the per-VM LDT (`_Static_assert(ARCH_LDT_GDT_INDEX == CIUKI_TLS_GDT_INDEX + 1)`). | A per-thread FS descriptor for the TEB at GDT index 9, selector `0x4b` (W5). The F0 protection probe's GDT-size expectation changes accordingly. |
| `fpu.c`: CR4.OSFXSR/OSXMMEXCPT cleared ("F0 policy: SSE stays disabled for ring 3"); F2 ucontext carries a 108-byte FNSAVE image and "User SSE MUST stay disabled". | SSE is enabled per process for `win32` processes only, with XMM state in FXSAVE images (W6). Native behaviour, including #UD on SSE, is unchanged. |
| F2 signals: one active handler per thread; a synchronous fault inside a handler terminates the process; sigreturn restricts editable state. | Windows exception dispatch nests freely and resumes through a full context. A dedicated delivery path replaces signals for synchronous faults in `win32` processes (W7). |
| `abi.h`: calls 0–5 and 16–77 assigned (77 `DISPLAY_ACCEL`). The F6 draft proposes 75–87, already colliding with 75–77. | One multiplexed call `CIUKI_SYS_W32` with versioned records (W2); its number is assigned by the lead when f5-03 freezes it, after the F6 renumbering. |
| F2 limits: 64 processes, 256 threads system-wide, 16 threads and 128 fds per process, 1024 open descriptions system-wide. | Win32 handles live in their own per-process table and kernel object ledger (W10). The per-process thread limit for `win32` processes is raised to 32, subject to the memory measurement in f5-04. |
| Desktop protocol v1/v2.1: one window per channel, 16 channels, ASCII titles of 1–63 bytes, client-local absolute motion, no cursor control, no full-screen request. | Desktop protocol v3 (f5-09): several windows per channel, UTF-8 titles, client placement, styles, cursor shape/visibility/capture/clip/warp, relative motion, full-screen lease. |
| Call 74 (f1-23): query is public, mode set only by the desktop; modes 640×480–1600×1200, 16/24/32 bpp, linear only; 10 s switch watchdog. Presenter: synchronous XRGB8888 copy, no vsync. Savage 2D acceleration compile-time opt-in since `03bf0427`. | Games never set modes themselves: the desktop switches on their behalf under a revocable lease; 8 bpp and low resolutions are emulated by the presenter (W15). |
| `/dev/audio` (f4-01): at most eight streams, 2048-frame rings, U8/S16LE mono/stereo, 8–48 kHz, default S16LE stereo 48 kHz; ≤60 ms latency budget. | Each Win32 process mixes all its DirectSound/waveOut sources in user mode into one stream (W16). |
| Input events: set-1 scan codes, E0 keys OR `0x100`, Pause `0x200`, relative MOTION from the kernel; the desktop converts motion to client-local coordinates; `keymap.c` has US and Italian layouts. | DirectInput key codes are derived from set-1 codes; relative motion is forwarded under capture (W17). |
| VFS: 9x-style drive letters, case-insensitive and case-preserving names, MAX_PATH 259, CP437 short names generated with the fatgen103 `~N` algorithm, share modes, byte-range locks, open descriptions. The POSIX view rejects `\` and `:`. | kernel32 uses a drive-path file service with share modes (f5-04), not the POSIX path view. Lookup by the on-disk 8.3 alias MUST be verified (W12). |
| F4: ATAPI and ISO 9660 read-only volumes with drive letters; NTFS read-only. | CD and ISO installs use the existing drive letters; `GetDriveType` reports `DRIVE_CDROM`. |
| Call 72: DOS-window authority by exact path `/Programs/dosbox` and parent. Calls 70/71: process list and termination authority. | The same exact-path rule grants service authority to `w32srv`; Task Manager lists and ends Win32 processes without change. |

## Decisions

The decisions are numbered W1–W24 to avoid confusion with the foundations
decisions D1–D11.

- **W1 — Personality, not emulation.** **[F5]** A Win32 program MUST run as
  an ordinary CiukiOS process whose personality is `win32`, natively on the
  CPU, scheduled, isolated and accounted like any other process. The kernel
  MUST select this personality at spawn when the file has a valid `MZ`
  header whose `e_lfanew` designates `PE\0\0` with machine `0x14C` and
  optional-header magic `0x10B`; every other file keeps the existing ELF path
  and errors. No CPU emulator, second kernel or virtual machine is involved.
- **W2 — Layers.** **[F5]** The personality MUST consist of: (a) additive
  kernel services reached through one multiplexed system call
  `CIUKI_SYS_W32` with versioned, size-checked records; (b) user-mode system
  DLLs in PE format, loaded from a read-only builtin store; (c) one native
  service process `w32srv`; (d) desktop protocol v3. Kernel additions MUST be
  limited to what cannot be done safely in user mode: address-space control,
  the FS descriptor, exception delivery, waitable objects and handles,
  section objects, service endpoints and presentation leases.
- **W3 — Version identity.** **[F5]** The personality MUST report Windows 98
  Second Edition: major 4, minor 10, build 2222, platform
  `VER_PLATFORM_WIN32_WINDOWS`, CSD string `" A "`, and `GetVersion()` with
  bit 31 set. A shim MAY report Windows 95, ME, NT 4.0, 2000 or XP per title
  (W20). The DirectX version reported before F7 is question Q4.
- **W4 — 2 GiB address space.** **[F5]** Win32 processes MUST see the layout
  in "Address space": application memory below `0x70000000`, builtin DLLs in
  `0x70000000–0x7FFDFFFF`, nothing at or above `0x80000000`.
  `IMAGE_FILE_LARGE_ADDRESS_AWARE` MUST be ignored.
- **W5 — TEB through FS.** **[F5]** Each Win32 thread MUST run with FS
  selecting a per-thread DPL 3 data descriptor at GDT index 9 (selector
  `0x4b`) whose base is that thread's TEB; the kernel reloads it on every
  switch, like the GS descriptor of F2.
- **W6 — SSE for Win32 processes.** **[F5]** When CPUID reports FXSR and SSE,
  CR4.OSFXSR and CR4.OSXMMEXCPT MUST be set while a `win32` thread runs and
  cleared while a native thread runs; XMM and MXCSR state MUST be preserved
  across switches. DirectX 6.1 and the games of 1999–2004 select SSE code
  paths ([AnandTech, 1999](https://at-web1.www.anandtech.com/show/254/6));
  some check only CPUID, which an application can always read on these
  processors, and would fault on #UD. Whether Windows 98 SE itself set
  CR4.OSFXSR is not established by a primary source found on 2026-10-13;
  f5-03 MUST record the answer (period documentation or a recorded
  experiment) without changing this requirement.
- **W7 — Windows exception dispatch.** **[F5]** Synchronous faults in a
  `win32` thread MUST be delivered as Windows exceptions: the kernel writes an
  `EXCEPTION_RECORD` and a `CONTEXT` on the faulting thread's stack and
  resumes it at the personality's user-mode dispatcher, which walks the
  FS:[0] handler chain. Continuing MUST go through a "continue with context"
  operation. No signal-handler state is involved, so nested exceptions and
  handlers that fault are ordinary.
- **W8 — Win32 virtual memory.** **[F5]** A separate virtual-memory service
  MUST implement reservation and commitment at caller-chosen addresses with
  64 KiB allocation granularity and 4 KiB pages, the Win32 protections
  including execute-read-write and guard pages, and exact region queries. The
  F2 rule against W+X does not apply to `win32` processes: on these non-PAE
  processors any readable page is executable, and the games and packers of
  the era write code at run time.
- **W9 — Sections.** **[F5]** The kernel MUST provide section objects: image
  sections (one per builtin DLL file, read-only pages shared by every Win32
  process), pagefile-backed shared memory (named or unnamed), and file views.
- **W10 — Kernel objects.** **[F5]** Handles, waitable objects (events,
  mutexes, semaphores, waitable timers, processes, threads, message-queue
  objects), the named-object namespace, APC queues and thread suspension
  MUST live in the kernel. Waits on several objects, including "wait all",
  MUST be atomic in the kernel.
- **W11 — `w32srv`.** **[F5]** A native service process MUST own the registry,
  global atoms, the top-level window directory and window-handle allocation,
  the shell DDE service and the virtual restart. It is not on any wait or
  message hot path of a running game.
- **W12 — File-system view.** **[F5]** Win32 paths MUST map directly onto the
  existing VFS drive letters. The image builder MUST create `C:\WINDOWS`
  and `C:\Program Files` as listed in "File-system view".
- **W13 — Registry storage.** **[F5]** Hives MUST be stored on the system
  volume in a CiukiOS text format with two checksummed slots per hive, never
  in the Windows 9x or NT binary hive formats, which no game reads directly.
- **W14 — Builtin store.** **[F5]** The personality's DLLs MUST live in the
  read-only store `C:\System\Win32\` and MUST take precedence over files of the
  same name anywhere else (KnownDLL semantics), so an installer copying
  `ddraw.dll` or running a DirectX setup cannot replace them.
- **W15 — Presentation.** **[F5]** Games draw into system-memory surfaces that
  the kernel presenter copies to the framebuffer: through the desktop for
  windowed games, and directly from the game under a revocable present lease
  for full-screen exclusive games. 8 bpp palettised and low-resolution modes
  are emulated by the presenter. Mapping the framebuffer into a game is not
  part of the baseline (question Q5).
- **W16 — Audio.** **[F5]** Each Win32 process MUST mix its DirectSound and
  waveOut sources in user mode into one `/dev/audio` stream. MIDI output MUST
  use a software synthesizer selected under question Q6.
- **W17 — Input.** **[F5]** Keyboard input MUST keep the set-1 code space end
  to end: window messages derive scan codes and virtual keys from it,
  DirectInput key codes equal set-1 codes with E0 keys `|0x80`. Relative
  mouse motion MUST reach a process that holds capture or exclusive mouse
  access.
- **W18 — Time.** **[F5]** `QueryPerformanceFrequency` MUST return 1,193,182
  (the 8254 input clock) and the counter MUST derive from the PIT, never from
  the time-stamp counter, whose rate changes with SpeedStep on the T23's
  Pentium III-M. `GetTickCount` and `timeGetTime` MUST have 1 ms resolution.
- **W19 — Installers.** **[F5]** InstallShield, Wise, NSIS 2.x, IExpress
  with advpack, WinZip self-extractors and vendor installers MUST be
  supported for the acceptance set; Windows Installer packages (MSI) MUST
  install and uninstall through Windows Installer 2.0 as on Windows 98 SE
  with InstMsiA 2.0 (fx-inst-msi, superseding the earlier refusal);
  "restart Windows" MUST be a virtual restart of the personality.
- **W20 — Shims.** **[F5]** Per-title compatibility shims MUST be named,
  versioned and selected by executable identity from a read-only database,
  never by hidden code paths.
- **W21 — Diagnostics.** **[F5]** Missing DLLs and exports, unimplemented
  functions and unhandled exceptions MUST produce a named on-screen message
  in Windows 98 wording and a bounded `[win32]` record on serial and in the
  boot log.
- **W22 — Implementation.** **[F5]** The recommended option is the hybrid
  of "Implementation options": a CiukiOS-written core and selected reused
  open-source DLLs for the installer-facing long tail. The owner decides
  (question Q2).
- **W23 — Acceptance.** **[F5]** Ten named demo or shareware titles with
  freely downloadable installers form the gate; payloads never enter the
  image; each title installs, starts, plays and exits on QEMU and on both
  laptops.
- **W24 — Win16 excluded pending Q3.** **[F5]** An NE executable MUST be
  refused with "This program requires 16-bit Windows support, which CiukiOS
  does not provide" and a `[win32] refuse ne` record.

## Personality architecture

```text
 game.exe, setup.exe, application DLLs          (PE32, unmodified)
 ------------------------------------------------------------------
 builtin DLLs, C:\System\Win32\ (PE32, read-only, shared image pages)
   core: ntdll kernel32 user32 gdi32 advapi32 winmm ddraw dsound dinput
   upper: comctl32 comdlg32 shell32 shlwapi ole32 oleaut32 riched20
          cabinet advpack setupapi version lz32 msacm32 msvcrt ...
 ------------------------------------------------------------------
 CIUKI_SYS_W32 (kernel personality)   F2 calls (VFS, channels, audio,
   VM, FS/TEB, exceptions, objects,    surfaces, clocks, process list)
   sections, endpoints, leases
 ------------------------------------------------------------------
 w32srv (native ELF)   desktop (native ELF, protocol v3)   kernel
```

**[F5]** The core DLLs MUST reach the kernel only through `CIUKI_SYS_W32`
and the existing F2 calls, through the `int 0x80` gate, from code in the
builtin store. Application code MUST NOT need either: a game issuing
`int 0x80` itself gets whatever the F2 ABI does with its registers, as on
Windows a game issuing a private system call gets undefined results.
`int 2Eh` and `sysenter` from application code MUST raise
`EXCEPTION_ACCESS_VIOLATION` and `EXCEPTION_ILLEGAL_INSTRUCTION` respectively.

**[F5]** A Win32 process MUST NOT use newlib or the F2 SDK runtime. The core
DLLs are freestanding PE images built with the pinned clang (f5-02); they
call the kernel directly. The F2 descriptor table of a Win32 process exists
but is used only by the personality (files, channels, audio, surfaces).

**[F5]** `w32srv` MUST be a native F2 program at `/System/Win32/w32srv`,
started by the desktop at its own start when that file exists, and granted
service authority by the kernel only for that exact path with the
supervisor's desktop as parent (the rule of call 72). Its loss MUST NOT
terminate running Win32 processes: registry, window-directory and atom
operations then fail with `ERROR_SERVICE_NOT_ACTIVE` (1062) until the desktop
restarts it, and the restarted server reloads the last committed hives.

## Process, thread and object model

### Process creation and identity

**[F5]** Spawning a PE file — from the desktop, from Files, or through
`CreateProcess` — MUST create a `win32` process whose initial thread starts
in the builtin loader with a process-parameters block: image path, command
line (one string, as given), current directory, environment block,
`STARTUPINFO` fields, and the handles of the service endpoints (desktop,
`w32srv`). The kernel MUST NOT parse the command line. Failure before the
first instruction MUST leave no visible process, as F2 spawn requires.

**[F5]** Process and thread identifiers returned by the Win32 API MUST be the
CiukiOS PID and TID, so Task Manager, `[win32]` records and Toolhelp agree.
`GetCurrentProcess()` and `GetCurrentThread()` MUST return the pseudo-handles
`(HANDLE)-1` and `(HANDLE)-2`. Exit codes MUST be 32-bit values;
`GetExitCodeProcess` MUST return `STILL_ACTIVE` (259) while the process runs.
`TerminateProcess`, `ExitProcess` (with `DLL_PROCESS_DETACH` notifications
on the normal path only) and termination by Task Manager MUST converge on the
existing idempotent teardown, then close every Win32 handle, release
sections, leases, endpoints and audio streams. The process object MUST
become signalled, and `GetExitCodeProcess` MUST stop answering
`STILL_ACTIVE`, only after that teardown has closed every Win32 handle and
native descriptor, unmapped every image and view, released the process's
current directories and destroyed its address space (fx-vcachefix,
`docs/validation/fx-vcachefix.md`; Microsoft `ExitProcess` steps 6-8,
ReactOS `PspExitThread`, Wine `process_killed`): a waiter may delete the
program's EXE, its DLLs and the folder it ran in at once. `ExitProcess` (and an
executable entry point that returns) MUST follow the Windows order
(fx-exitproc, `docs/validation/fx-exitproc.md`): take the loader lock, have
the kernel terminate every other thread of the process without
`DLL_THREAD_DETACH` and signal them (`W32_S_EXIT_THREADS`, bounded by
`W32_EXIT_THREADS_MS`), then run `DLL_PROCESS_DETACH` with `lpReserved`
non-NULL on the calling thread alone. During that detach a lock held by a
terminated thread is orphaned: the exiting thread enters it instead of
waiting (Windows XP behaviour), and no detach waits for another thread.
That detach only sends the notifications (fx-exitq3,
`docs/validation/fx-exitq3.md`): every image stays mapped and listed until
the kernel ends the process, as `LdrShutdownProcess` leaves them; no record
of a terminated thread (its TEB is already released) is touched; and no
CiukiOS DLL calls application code from it (no window procedure, hook,
multimedia or DirectSound callback, or `Release` of an application object).
Since fx-exitq3b (`docs/validation/fx-exitq3b.md`) every peer is signalled
before the detach starts, even one still draining a kernel call (its handle
signalled with the exit code, its mutexes abandoned), and a CiukiOS DLL's
detach with `lpReserved` non-NULL frees no state, reads no application
object and no other thread's stack, and takes over no lock: memory goes
with the address space, and the window server, the desktop and the kernel
retire the process's windows, display lease, render contexts and streams
when it ends, as after `TerminateProcess`. Only effects outside the process
that nothing else undoes (an open print job's spool files, a GL census
record) are still produced, and only when no terminated thread held the
DLL's lock. `FreeLibrary` (`lpReserved` NULL) keeps the full teardown.

**[F5]** `CreateProcess` MUST support `bInheritHandles` with per-handle
inheritance flags, `CREATE_SUSPENDED`, `CREATE_NEW_CONSOLE` (ignored),
priority-class flags, an explicit environment block and current directory,
and the module-name/command-line search rules of the period documentation
(application directory, current directory, system directory, Windows
directory, `PATH`; `.exe` appended when absent). Starting an ELF file
through `CreateProcess` MUST start it as a native process with no inherited
Win32 handles. A DOS `MZ` file without a PE header MUST fail with
`ERROR_BAD_EXE_FORMAT` (193) unless the DOS-window launch MAY of f5-15 is
implemented.

### Threads, TEB and FS

**[F5]** Each Win32 thread MUST be one kernel thread with a TEB of 8 KiB
(two pages) allocated by the kernel in the application region and mapped
read-write. The FS descriptor MUST have base = TEB and limit = 8191. At
least the following documented offsets MUST be valid; other fields are
private to the core DLLs:

| Offset | Field | Rule |
| --- | --- | --- |
| `0x00` | `ExceptionList` | Head of the SEH chain; `0xFFFFFFFF` terminates it. |
| `0x04`, `0x08` | `StackBase`, `StackLimit` | Updated as the stack is committed. |
| `0x10` | `FiberData` | Current fiber, or the TEB version value when not a fiber. |
| `0x14` | `ArbitraryUserPointer` | Free for the application. |
| `0x18` | `Self` | Linear address of the TEB. |
| `0x20`, `0x24` | `ClientId` | PID and TID. |
| `0x2C` | `ThreadLocalStoragePointer` | Array of static TLS blocks (compiler `__declspec(thread)` code reads it through `fs:[2Ch]`). |
| `0x30` | `ProcessEnvironmentBlock` | Process block (below `0x70000000`). |
| `0x34` | `LastErrorValue` | `GetLastError`/`SetLastError`. |
| `0xE10` | `TlsSlots[64]` | `TlsAlloc` slots 0–63. |

The first seven fields are the `NT_TIB` layout shared by Windows 95/98 and
NT; offsets `0x2C`, `0x30` and `0xE10` follow the documented `TEB`
structure. Windows 9x thread blocks differed beyond `NT_TIB`; any title that
depends on a 9x-only field MUST be handled by a named shim after the
difference has been established (see "Sources").

**[F5]** The TEB bytes `0xF10`–`0xFFF` (the NT 5.x fields after the TLS
slots: `TlsLinks`, `ReservedForNtRpc` at `0xF1C`, `ReservedForOle` at `0xF80`,
`TlsExpansionSlots` at `0xF94`) MUST stay zero-initialised and untouched by
the core DLLs: the reused Wine DLLs keep per-thread data there (rpcrt4's
thread data, combase's apartment data). The core's private extension
(`CoreTlsGeneration`, `CoreSocketError`, `CoreFilterDepth`, `CoreDebug`)
starts at `0x1000` (`_Static_assert` in `sdk/win32/include/w32/ntdll.h`;
fx-inst-ikernel: it began at `0xF10`, so a TLS generation word aliased
`ReservedForNtRpc` and rpcrt4 faulted in its first outgoing call once TLS
slot 3 had been used).

**[F5]** Thread creation MUST reserve the stack from the PE header
(`SizeOfStackReserve`, default 1 MiB, rounded to 64 KiB) or from the
`CreateThread` argument, commit `SizeOfStackCommit` plus one guard page, and
grow the commitment on access to the guard page until one page remains,
which then raises `EXCEPTION_STACK_OVERFLOW` (`0xC00000FD`). Initial x87
control word MUST be `0x027F` (53-bit precision, all exceptions masked) and
MXCSR `0x1F80`. `TlsAlloc` MUST provide 64 slots; 9x had 80 and the NT
expansion slots are not required.

**[F5]** Suspension (`SuspendThread`/`ResumeThread` with counts up to 127),
`GetThreadContext`/`SetThreadContext` on a suspended thread of the same
process (integer, control, segment, x87 and extended-register flags;
debug-register flags accepted and ignored with zero values), and
`ExitThread`/`TerminateThread` MUST be implemented. Suspending a thread
MUST take effect at its next return to user mode and MUST NOT stop it inside
the kernel holding a lock.

### Handles and kernel objects

**[F5]** Every Win32 process MUST have a kernel handle table, separate from
its F2 descriptor table, with handle values that are non-zero multiples of
four, at most 4096 handles per process and a system-wide ledger of 8192
Win32 objects charged at creation. Handle values MUST be `(slot + 1) * 4`
(4 to 0x4000) and a closed handle's value is reused by the next handle of its
slot, as on Windows 95/98 and NT: Win16-derived programs keep HFILEs in
sign-extended 16-bit fields, so no value may reach 0x8000 (see "q3exec"
below). `CloseHandle` on an invalid handle MUST
fail with `ERROR_INVALID_HANDLE` (6) and MUST NOT raise an exception (9x
behaviour). `DuplicateHandle` MUST work within a process and between
processes when the caller holds a handle to both. Access masks MUST be
recorded and returned, but not enforced beyond the object's operations.

| Object | Required semantics |
| --- | --- |
| Event | Manual and auto reset; `SetEvent`, `ResetEvent`, `PulseEvent` (wakes current waiters only). |
| Mutex | Owner thread, recursion count, release by non-owner fails `ERROR_NOT_OWNER` (288), owner death makes the next wait return `WAIT_ABANDONED`. |
| Semaphore | Count and maximum; release beyond maximum fails `ERROR_TOO_MANY_POSTS` (298). |
| Waitable timer | Absolute or relative due time, period, manual/synchronization, optional completion APC. |
| Process, thread | Signalled at exit; exit code retained while a handle exists. |
| Message queue | One per thread with window or message activity; wake bits per `QS_*` class (below). |
| Section | Image, pagefile-backed or file-backed (see "Memory"). |
| File | A VFS open description with Win32 share and access flags. |
| Change notification | MAY: `FindFirstChangeNotification` signalled by VFS change hooks. |

**[F5]** Named events, mutexes, semaphores, waitable timers and sections
MUST share one case-sensitive, flat namespace of names up to 260 characters
(backslashes are ordinary characters; `Global\` and `Local\` prefixes are
stripped). Opening an existing name with `Create*` MUST return a handle to
it and set `ERROR_ALREADY_EXISTS` (183); a name used by an object of another
type MUST fail with `ERROR_INVALID_HANDLE`. Games use named mutexes to detect
a second instance; this MUST work across processes.

### Waits, APCs and message queues

**[F5]** `WaitForSingleObject(Ex)`, `WaitForMultipleObjects(Ex)` (1–64
handles, any or all) and `SignalObjectAndWait` MUST be kernel operations
with millisecond timeouts rounded up to the 1 ms timer quantum, `INFINITE`,
and results `WAIT_OBJECT_0+n`, `WAIT_ABANDONED_0+n`, `WAIT_TIMEOUT` (258),
`WAIT_IO_COMPLETION` (192) and `WAIT_FAILED`. "Wait all" MUST acquire every
object atomically or none. Auto-reset events, mutexes and semaphores MUST be
consumed only by the waiter that is satisfied. A wait MUST be interruptible
by process termination.

**[F5]** User APCs (`QueueUserAPC`, waitable-timer completion routines,
`ReadFileEx`/`WriteFileEx` completion routines) MUST be queued per thread and
run only when the thread performs an alertable wait (`SleepEx`, the `Ex` wait
functions with `bAlertable`, `MsgWaitForMultipleObjectsEx` with
`MWMO_ALERTABLE`), which then returns `WAIT_IO_COMPLETION` after all queued
APCs ran. APCs MUST run on the thread's own stack in user mode with no kernel
lock held.

**[F5]** The message-queue object MUST record wake bits for posted messages,
sent messages, input (keys, mouse moves, buttons), paint, timers and hot
keys. `MsgWaitForMultipleObjects(Ex)` MUST wait on the handles plus the
calling thread's queue with the requested `QS_*` mask, as one kernel wait.
`PostMessage` and `PostThreadMessage` to a thread of another process MUST
be a kernel queue operation of fixed-size records (window, message,
wParam, lParam, time, point); `SendMessage` to another process MUST queue a
sent-message record and wait for the reply while still dispatching messages
sent to the caller. Pointer parameters MUST NOT be marshalled across
processes except for `WM_COPYDATA`, `WM_SETTEXT` and `WM_GETTEXT`, whose
buffers (at most 64 KiB) the kernel copies. Each queue MUST hold at most
10,000 posted messages, the Windows default, and fail further posts with
`ERROR_NOT_ENOUGH_QUOTA` (1816).

### Fibers, TLS and scheduling

**[F5]** Fibers (`ConvertThreadToFiber`, `CreateFiber`, `SwitchToFiber`,
`DeleteFiber`, `GetFiberData`) MUST be implemented entirely in user mode by
swapping the stack, `ExceptionList`, `StackBase`, `StackLimit` and
`FiberData` fields of the TEB together with the callee-saved registers and
the x87 control word.

**[F5]** Win32 priorities MUST map onto the existing scheduler classes
without ever reaching `device`: idle class and `THREAD_PRIORITY_IDLE` to
`idle`; normal and high classes to `normal`; `THREAD_PRIORITY_TIME_CRITICAL`
and the realtime class to `interactive`. The threads of the process that owns
the focused window or a full-screen lease MUST run at `interactive`, like a
focused DOS VM, and return to their mapped class when focus leaves.
`Sleep(0)` and `SwitchToThread` MUST yield; `Sleep(n)` MUST NOT return
early. `SetProcessAffinityMask` MUST accept mask 1 and fail other masks.

## Memory

### Address space

**[F5]** A Win32 process MUST have this layout; the kernel half above
`0xC0000000` is unchanged:

| Range | Use |
| --- | --- |
| `0x00000000–0x0000FFFF` | No access (null-pointer region). |
| `0x00010000–0x6FFFFFFF` | Application region: EXE at its preferred base (usually `0x00400000`), application DLLs, heaps, stacks, TEBs, PEB, `VirtualAlloc`, section views, emulated surfaces. |
| `0x70000000–0x7FFDFFFF` | Builtin DLL region: image sections of the builtin store at fixed, non-overlapping bases recorded in the store manifest. |
| `0x7FFE0000–0x7FFE0FFF` | Shared user data page, read-only: tick count, interrupt time, system time, kept current by the kernel every millisecond. |
| `0x7FFE1000–0x7FFE1FFF` | Queue status page of this process, read-only (amendment fx-q3msg). |
| `0x7FFE2000–0x7FFFFFFF` | No access. |
| `0x80000000–0xBFFFFFFF` | Never mapped in a Win32 process. |

**[F5]** An EXE without base relocations MUST load at its preferred base or
fail with `ERROR_BAD_EXE_FORMAT`; nothing else is mapped in the application
region before the EXE. The main thread stack MUST be placed below the EXE
when it fits in `0x00010000–ImageBase`, otherwise first-fit from the bottom.
`VirtualAlloc` without an address MUST use bottom-up first fit at 64 KiB
granularity (top-down with `MEM_TOP_DOWN`) inside the application region.

Windows 9x placed its system DLLs and shared views above 2 GiB; games of the
era therefore tolerate system code at high addresses. This contract keeps
everything below 2 GiB (W4) because titles built for Windows 2000 and XP
were never tested with pointers above 2 GiB. A 9x shared-arena shim is
deliberately not provided.

### Virtual-memory service

**[F5]** The kernel MUST implement these operations for the calling process;
the read and write rows MUST also work on another process through a process
handle (`ReadProcessMemory`, `WriteProcessMemory`):

| Operation | Required behaviour |
| --- | --- |
| reserve | Address 0 (placement as above) or a 64 KiB-aligned address; `ERROR_INVALID_ADDRESS` (487) on overlap. |
| commit | Pages inside a reservation; committing committed pages succeeds; contents zero on first commit. `MEM_RESERVE` and `MEM_COMMIT` together in one call. |
| decommit, release | Decommit any page range; release only a whole reservation from its base with size 0. |
| protect | `PAGE_NOACCESS`, `READONLY`, `READWRITE`, `WRITECOPY` (treated as read-write for private memory), `EXECUTE`, `EXECUTE_READ`, `EXECUTE_READWRITE`, `EXECUTE_WRITECOPY`, plus `PAGE_GUARD` and `PAGE_NOCACHE` (accepted, no effect). Returns the old protection of the first page. |
| query | `MEMORY_BASIC_INFORMATION` for free, reserved, committed, image and mapped regions, with allocation base, allocation protection, state, type and region size exact to the page. |
| read/write other process | Copy between processes for valid committed ranges; partial copies report bytes transferred. |

**[F5]** A guard page MUST raise `STATUS_GUARD_PAGE_VIOLATION`
(`0x80000001`) once and lose its guard attribute, except in the stack
reservation where the kernel moves the guard down transparently. Execute
protections MUST be recorded and reported but cannot be enforced on the
non-PAE processors of the baseline; no title may rely on enforcement.

**[F5]** Commitment MUST be charged against physical memory at commit time,
as F2 requires for anonymous mappings: no overcommit and no swap. Reserving
costs only address space and page-table metadata. `GlobalMemoryStatus` MUST
report total physical memory, available physical memory, a page-file total
equal to the commit limit, and 2 GiB of virtual address space; every field
MUST be capped at 2 GiB − 1 so that period arithmetic does not overflow.

### Sections, heaps and file mappings

**[F5]** Image sections: the kernel MUST map each builtin DLL from a single
section whose read-only pages are shared by all Win32 processes, and whose
writable pages are private copies on first write. Builtin DLLs MUST be
linked at their fixed base in the builtin region and therefore never
relocated. Application DLLs and EXEs MAY share pages when the same file
loads at the same base in several processes; this is a SHOULD measured in
f5-04, because installers spawn several processes that load the same
installer DLLs. An image whose loader view exceeds the 32 MiB snapshot bound
MUST be paged from its file rather than copied (fx-peimage): its section
reads each page when first touched and discards clean pages under memory
pressure.

**[F5]** `CreateFileMapping`/`MapViewOfFile(Ex)`/`UnmapViewOfFile`/
`FlushViewOfFile` MUST support: pagefile-backed sections, named or
unnamed, shared coherently by every process that maps them; read-only file
views; and writable file views whose modified pages are written back on
`FlushViewOfFile`, unmap and process exit. Two processes MAY map the same
pagefile-backed section; the same file MUST NOT have two writable views in
different processes (`ERROR_ACCESS_DENIED`), a restriction recorded as a
departure. Views MUST be placed at 64 KiB granularity; `MapViewOfFileEx`
with an address MUST honour it or fail.

**[F5]** The process heap and `HeapCreate`/`HeapAlloc`/`HeapReAlloc`/
`HeapFree`/`HeapSize`/`HeapValidate`/`HeapWalk` MUST be implemented in the
core with serialization by default and `HEAP_NO_SERIALIZE` honoured;
`GlobalAlloc`/`LocalAlloc` MUST support fixed and moveable blocks with lock
counts and `GMEM_ZEROINIT`. Freed memory MUST NOT be zeroed or poisoned by
default (titles of the era read freed blocks; a shim MAY change this).

Precision (fx-q3cpu round 3, lead decision 2026-11-21 18:30 item 1). The heap
is Wine 10.0's `dlls/ntdll/heap.c` (`sdk/win32/ntdll/heap.c`), so a freed
block keeps its bytes as on Windows NT and Wine, except where the heap keeps
its own free-list records:
- a freed ordinary block holds the free list's two links in its first 8 bytes
  and a back pointer to its header in its last 4 bytes (i386; Wine heap.c
  `insert_free_block`); every other byte is unchanged until the block is
  reused. Merged with a free neighbour, the same holds for the merged block;
- a freed Low Fragmentation Heap block (frequent sizes up to 32 KiB) keeps
  every data byte; only its 8-byte header changes (`heap_free_block_lfh`);
- a freed block of 0x7eff0 bytes or more, and the last block of an emptied
  subheap other than the heap's first, are given back to the system with
  their pages (`heap_free_large` from `HEAP_MIN_LARGE_BLOCK_SIZE`,
  `heap_free_block`): reading them faults,
  as on Windows NT. Titles that need otherwise go through a shim.
`HEAP_FREE_CHECKING_ENABLED` and `HEAP_TAIL_CHECKING_ENABLED` come only from
the global flags, as in Wine, which CiukiOS leaves clear.

## Exceptions and processor state

**[F5]** A user fault in a `win32` thread MUST be translated as follows,
then delivered as in W7 to the dispatcher entry point the loader registered
for the process:

| CPU event | Exception code | Information |
| --- | --- | --- |
| `#PF` not present or protection | `EXCEPTION_ACCESS_VIOLATION` `0xC0000005` | `[0]` 0 read, 1 write; `[1]` CR2. |
| `#PF` on a guard page | `STATUS_GUARD_PAGE_VIOLATION` `0x80000001` | Same as above. |
| `#GP` from a privileged instruction (`cli`, `sti`, `hlt`, `in`, `out`, `ins`, `outs`, control/debug-register moves) | `EXCEPTION_PRIV_INSTRUCTION` `0xC0000096`, unless an I/O shim emulates the port | — |
| Other `#GP`, `#SS`, `#NP` | `EXCEPTION_ACCESS_VIOLATION` | `[0]` 0, `[1]` `0xFFFFFFFF`. |
| `#UD` | `EXCEPTION_ILLEGAL_INSTRUCTION` `0xC000001D` | — |
| `#DE` | `EXCEPTION_INT_DIVIDE_BY_ZERO` `0xC0000094` when the divisor is zero, `EXCEPTION_INT_OVERFLOW` `0xC0000095` otherwise | — |
| `#BP` (`int3`) | `EXCEPTION_BREAKPOINT` `0x80000003` | EIP of the `int3` byte. |
| `#DB` single step | `EXCEPTION_SINGLE_STEP` `0x80000004` | — |
| `#MF` | `0xC000008D`–`0xC0000093` from the x87 status word (denormal, divide by zero, inexact, invalid, overflow, stack check, underflow) | — |
| `#XM` | `STATUS_FLOAT_MULTIPLE_FAULTS` `0xC00002B4` or `..._TRAPS` `0xC00002B5` | — |
| `#AC` | `EXCEPTION_DATATYPE_MISALIGNMENT` `0x80000002` | — |

**[F5]** The `CONTEXT` MUST be the i386 layout with `CONTEXT_FULL`,
`CONTEXT_DEBUG_REGISTERS` (valid zero fields for an inactive thread),
`CONTEXT_FLOATING_POINT` (108-byte x87 save area plus `Cr0NpxState`) and,
when FXSR is present, `CONTEXT_EXTENDED_REGISTERS` (512-byte FXSAVE image).
The kernel MUST deliver: the record and context on the user stack below the
interrupted ESP (aligned to 4), then EIP at the dispatcher with the two
pointers as arguments. If that stack area is not writable, the process MUST
terminate with exit code `0xC00000FD` and a `[win32] crash` record. The
dispatcher, not the kernel, MUST walk the handler chain, run unwinds,
`UnhandledExceptionFilter` and `SetUnhandledExceptionFilter` filters.

**[F5]** "Continue with context" MUST validate the context before restoring
it: segment registers MUST equal the thread's user selectors (FS the TEB
selector), EFLAGS may change only the arithmetic flags, TF, DF, AC, ID and RF,
including the CPU-saved RF in a fault context (SafeDisc validation, Round 17).
EIP and
ESP MUST be user addresses below `0x7FFE0000` or in the builtin region, and
x87/FXSAVE reserved fields and MXCSR reserved bits MUST be sanitized. An
invalid context MUST terminate only that process. `RaiseException` MUST use
the same delivery with the caller's context, without a CPU fault.

**[F5]** When a `win32` thread is the outgoing or incoming lazy-FPU owner,
the `#NM` handler MUST execute `FXSAVE`/`FXRSTOR` with CR4.OSFXSR set so that
XMM registers are saved and restored, and MUST then leave CR4 as the
incoming thread requires (W6). A native thread MUST still observe #UD on SSE
instructions. Asynchronous termination (Task Manager, owner death) MUST
continue to use the F2 teardown and never run user code.

## PE loader

The loader is user-mode code in the core `ntdll`; the kernel only creates
image sections and maps views. Every rule below MUST be covered by a
fixture of the PE fixture set (f5-02) before its directive closes.

### Accepted images

**[F5]** The loader MUST accept a PE32 image when: `e_magic` is `MZ`;
`e_lfanew` is 4-aligned and the headers lie within the file; the signature
is `PE\0\0`; `Machine` is `0x14C`; the optional header magic is `0x10B` and
`SizeOfOptionalHeader` covers the data directories it declares (at most 16);
`FileAlignment` is a power of two from 512 to 64 KiB, or equal to
`SectionAlignment` when that is below 4 KiB; `SectionAlignment` is a power
of two ≥ `FileAlignment`; `SizeOfImage` ≤ 512 MiB; section headers neither
overlap in virtual space nor exceed `SizeOfImage`; raw data lies within the
file or is zero-filled when beyond it; every RVA used by a directory, with
its size, lies inside the image without 32-bit wrap. Subsystem MUST be GUI
(2) or console (3); native (1), POSIX (7) and Windows CE subsystems MUST be
refused. `MajorSubsystemVersion` above 5 MUST be accepted with a log record,
not refused. Checksums and the `DllCharacteristics` flags of later Windows
versions MUST be ignored. Section characteristics MUST give each page its
protection; a writable and executable section MUST map read-write-execute.

**[F5]** Only the headers and the sections are the image. Data after the
last section (the overlay where self-extracting installers append their
payload) MUST NOT be read, hashed or copied by the loaders and MUST NOT count
against any image size limit; the program reads it through its own file
handle. The kernel snapshots a PE file as its loader view: offset 0 to the
end of the headers and section table and every section's raw data, clipped
to the file. Attribute certificates are unmapped file data, as in Wine
10.0 `server/mapping.c:get_image_params`; execution does not perform a
certificate trust check (fx-accinst). The view, not the file, is bounded by the
32 MiB executable snapshot limit (see "q3exec" below). Amendment fx-peimage
(2026-11-25): that bound limits the snapshot only. A PE image whose view
exceeds it runs from a demand-paged image section backed by its file (see
"fx-peimage" at the end); `SizeOfImage` ≤ 512 MiB and the image's address
range bound it as for every image.

**[F5]** Malformed images MUST fail with `ERROR_BAD_EXE_FORMAT` (193) and a
`[win32] load` record naming the first failed check, never with a crash of
the loader or a partially initialised process. Images whose sections overlap
the headers or each other, executable packers' unusual but valid layouts
(raw size 0 with virtual size > 0, sections sharing raw data, headers inside
the first section's alignment gap) MUST load as Windows does.

### Relocations

**[F5]** When an image cannot load at its preferred base it MUST be relocated
with `IMAGE_REL_BASED_HIGHLOW` (3) and `IMAGE_REL_BASED_ABSOLUTE` (0) entries;
`HIGH`, `LOW` and `HIGHADJ` (1, 2, 4) SHOULD be supported; any other type
MUST fail the load. A DLL whose preferred base is taken MUST be relocated;
a DLL without relocations whose base is taken MUST fail with
`ERROR_BAD_EXE_FORMAT`. Relocation MUST be applied to private copies of the
affected pages only.

### Imports, exports and binding

**[F5]** Import descriptors MUST be resolved by name (using the hint first,
then a binary search of the export name table) and by ordinal, through the
import address table; an empty or absent original-first-thunk table (Borland
style) MUST use the IAT itself. Forwarded exports (`DLL.Name` and
`DLL.#ordinal`) MUST be followed up to 16 levels. Bound imports MUST be
ignored and re-resolved (the timestamps belong to other Windows builds).
Delay-load descriptors MUST be left to the image's own helper, which needs
`LoadLibraryA` and `GetProcAddress` only. The IAT MUST be writable during
resolution and then given its section's protection.

**[F5]** A missing DLL MUST fail process start with the Windows 98 message
"The dynamic link library NAME could not be found in the specified path …"
and a missing export with "The NAME.EXE file is linked to missing export
DLL:FUNCTION." Both MUST also be recorded with the DLL and symbol name (W21).
`LoadLibrary` of a missing DLL MUST fail with `ERROR_MOD_NOT_FOUND` (126);
`GetProcAddress` of a missing export with `ERROR_PROC_NOT_FOUND` (127)
without a dialog.

### TLS

**[F5]** Static TLS (`IMAGE_DIRECTORY_ENTRY_TLS`) MUST be supported for the
EXE and for DLLs loaded at process start and, unlike Windows 98, for DLLs
loaded later with `LoadLibrary` (a superset that removes a known crash of
the era); the TLS index MUST be written to `AddressOfIndex`, each thread's
block initialised from the template plus zero fill, and TLS callbacks MUST
be called with the `DllMain` reasons in load order before the entry point.

### Initialisation, loader lock and unloading

**[F5]** `DllMain` MUST be called with `DLL_PROCESS_ATTACH` in dependency
order (dependencies first; cycles broken in import order), with
`DLL_THREAD_ATTACH`/`DETACH` for every thread unless
`DisableThreadLibraryCalls` was used, and with `DLL_PROCESS_DETACH` in
reverse order on `FreeLibrary` to zero and on `ExitProcess`. A failed
`DLL_PROCESS_ATTACH` during start MUST abort the process with
`ERROR_DLL_INIT_FAILED` (1114); during `LoadLibrary` it MUST unload that DLL
and fail. One recursive process-wide loader lock MUST serialise loads,
unloads and attach/detach notifications; `GetModuleHandle`,
`GetModuleFileName` and `GetProcAddress` MUST work inside `DllMain`.
Reference counts MUST be per module; builtin DLLs MUST NOT be unloaded.

### Search order and the builtin store

**[F5]** A DLL name MUST resolve in this order: (1) already loaded module of
the same base name; (2) builtin store, for every name listed in the store
manifest (KnownDLL semantics, W14); (3) the directory of the EXE; (4) the
current directory; (5) the system directory `C:\WINDOWS\SYSTEM`; (6) the
Windows directory `C:\WINDOWS`; (7) the `PATH` directories. This is the
documented order with safe DLL search mode disabled, as on Windows 98.
A full path MUST load that file unless its base name is a builtin. The
manifest MUST list, per builtin, file name, version resource values
reported to installers, SHA-256 and base address; T1 MUST check that the
bases do not overlap and lie in the builtin region.

**[F5]** Redistributable runtime libraries that installers place in the
system directory (`msvcrt.dll`, `mfc42.dll`, `msvcp60.dll`, `mss32.dll`,
`smackw32.dll`, `binkw32.dll`, codecs of the game) MUST load as ordinary
application DLLs when they are not builtins. Whether `msvcrt.dll` is a builtin
is decided in f5-14 by measurement; either choice MUST be recorded in the
manifest.

## File-system view

**[F5]** Win32 paths MUST resolve through the existing VFS drive mapping:
`C:` is the system volume, further volumes, CD and ISO drives keep the
letters the VFS assigned and logged. Both `\` and `/` separate components;
`.` and `..` resolve lexically as in Windows; trailing dots and spaces of a
component MUST be stripped; `\\?\` and `\\.\` prefixes MUST fail with
`ERROR_FILE_NOT_FOUND` except `\\.\` device names listed in f5-06 (none in
the baseline); UNC paths MUST fail with `ERROR_BAD_NETPATH` (53) until F6.
`MAX_PATH` is 260 including the terminator, as in the VFS.

**[F5]** Names MUST be case-insensitive and case-preserving through the VFS.
Every directory entry MUST be openable by its long name and by its on-disk
8.3 alias; `GetShortPathName`, `GetLongPathName` and the
`cAlternateFileName` field of `FindFirstFile` MUST return the alias that is
on disk. If the F1 VFS does not already resolve aliases, f5-06 MUST add it to
the VFS (an amendment of vfs-storage-contract.md, reviewed before code).
Wildcards MUST follow Windows matching, including `*.*` matching names
without a dot and patterns matching either the long name or the alias.
ANSI file APIs MUST use code page 1252; conversion to the VFS's UTF-8 MUST
be lossless for 1252, and a character outside the volume's alias code page
MUST still be valid in a long name. Unicode (W) functions that Windows 98
refused are working functions layered over the ANSI paths through the active
code page, in the model of Microsoft's Layer for Unicode on Windows 95/98/ME:
an application that probes a W function and falls back to A keeps working, an
application that calls W works instead of failing, `GetVersion`/`GetVersionEx`
still report Windows 98, and the `w-stubs` shim restores the Windows 98
refusal for a named application (directive f5-20, amendment 1).

**[F5]** The canonical image builder MUST create the following, with these
exact spellings (8.3 names upper-case, so no long-name entry exists for
them, as Windows 98 created them):

| Path | Use and API mapping |
| --- | --- |
| `C:\WINDOWS` | `GetWindowsDirectory`; `WIN.INI`, `SYSTEM.INI`, `WININIT.INI` when created by programs. |
| `C:\WINDOWS\SYSTEM` | `GetSystemDirectory`; installers' shared DLLs; never searched before the builtin store. |
| `C:\WINDOWS\SYSTEM32` | Exists (Windows 98 had it); not the system directory. |
| `C:\WINDOWS\TEMP` | `GetTempPath` default; emptied at every virtual restart of files older than the boot. |
| `C:\WINDOWS\FONTS` | `CSIDL_FONTS`; the personality's fonts are installed here read-only. |
| `C:\WINDOWS\Start Menu\Programs` | `CSIDL_PROGRAMS`; shortcuts appear in the CiukiOS Start menu (f5-09). |
| `C:\WINDOWS\Desktop` | `CSIDL_DESKTOPDIRECTORY`; shortcuts appear on the CiukiOS desktop. |
| `C:\Program Files` and `C:\Program Files\Common Files` | `ProgramFilesDir`, `CommonFilesDir`; alias `PROGRA~1`. |
| `C:\Documents` | `CSIDL_PERSONAL` (owner namespace decision 2026-10-12; no `My Documents`). |
| `C:\System\Win32` | Builtin store, read-only to Win32 processes. |

**[F5]** Writes, deletions and renames under `C:\System` from Win32
processes MUST fail with `ERROR_ACCESS_DENIED` (5). The image MUST carry no
other Windows files: no Microsoft binaries, fonts or data.

**[F5]** `CreateFile` MUST map access and share flags onto VFS share modes
(deny none, read, write, all) and fail conflicts with
`ERROR_SHARING_VIOLATION` (32); `LockFile(Ex)`/`UnlockFile(Ex)` MUST use the
VFS byte-range locks and fail conflicts with `ERROR_LOCK_VIOLATION` (33).
`FILE_FLAG_OVERLAPPED` on files MUST complete synchronously, set the event
and queue the completion APC; `FILE_FLAG_DELETE_ON_CLOSE` MUST be supported;
`MoveFileEx` with `MOVEFILE_DELAY_UNTIL_REBOOT` MUST fail with
`ERROR_CALL_NOT_IMPLEMENTED` (120) as on Windows 98, whose installers write
`WININIT.INI` instead (see "Installers"). `GetDiskFreeSpace` MUST cap total
and free bytes at 2 GiB − 1 so that installers' 32-bit arithmetic does not
overflow; `GetDiskFreeSpaceEx` MUST report true values. `GetDriveType`,
`GetVolumeInformation` (label, serial, `FAT32`/`CDFS` names, maximum
component length 255) and `GetLogicalDrives` MUST reflect the VFS.

**[F5]** File times: the VFS stores FAT timestamps; until question Q9 is
answered the personality's time zone MUST be UTC with
`TIME_ZONE_ID_UNKNOWN`, `GetLocalTime` equal to `GetSystemTime`, so FAT
timestamps written by native, DOS and Win32 programs agree.

## Registry and INI files

**[F5]** `w32srv` MUST hold two hives — `SYSTEM.CRG` (HKLM, including
`HKLM\Software\Classes`) and `USER.CRG` (HKU\.DEFAULT, which is HKCU) — in
`C:\WINDOWS\`, each as two slots with a version, a sequence number and a
CRC-32 over a UTF-8 text body (one key path per section, typed values),
following the two-slot rule of `C:\SYSTEM\AUDIO.CFG`. A write MUST be
committed by writing the inactive slot, `fsync`, then switching the
sequence; a torn or invalid slot MUST fall back to the other one with a
`[win32] registry` record. Commits MUST happen at most every 2 s while dirty,
on `RegFlushKey`, on the exit of the writing process and before a virtual
restart or shutdown. The hive files are CiukiOS files; no Windows hive format
is read or written.

**[F5]** Root keys MUST be `HKEY_CLASSES_ROOT` (alias of
HKLM\Software\Classes), `HKEY_CURRENT_USER` (alias of HKU\.DEFAULT; one user),
`HKEY_LOCAL_MACHINE`, `HKEY_USERS`, `HKEY_CURRENT_CONFIG` (synthesised
display settings) and `HKEY_DYN_DATA` (present as on Windows 98; it holds
only the Configuration Manager nodes of the CD-ROM drives, below).
Amendment fx-safedisc round 2 (lead decision D3, 2026-12-08): the registry
service MUST publish, at each of its starts, the Windows 98 SE
Configuration Manager keys of every ATAPI CD-ROM drive, as Windows 98
rebuilds its hardware tree in RAM at every start (Windows 98 Resource Kit
ch. 31, "HKEY_DYN_DATA" and "Enum Subtree"; Microsoft KB 250568). These
keys MUST be volatile (never written to a hive file, so a removed or moved
drive leaves no key behind) and read-only for every caller, administrators
included (`RegSetValue*`, `RegDeleteValue`, a key created below them and a
`RegDeleteKey` of them or of a key that holds them return
`ERROR_ACCESS_DENIED`). A persistent key an administrator made at a drive's
name is left as it is and that drive is not published. Programs of the
period (SafeDisc 2 among them) find a CD-ROM drive's letter and ASPI target
this way, so the keys are not specific to one program.
Value types `REG_SZ`, `REG_EXPAND_SZ`, `REG_BINARY`, `REG_DWORD`,
`REG_MULTI_SZ` and `REG_NONE` MUST round-trip exactly. Limits: key names
255 characters, value names 255, value data 64 KiB (above Windows 98's
documented 16,300-byte limit, a superset), 4 MiB of text per hive.
`RegOpenKey*`, `RegCreateKey*`, `RegQueryValue*`, `RegSetValue*`,
`RegEnumKey*`, `RegEnumValue`, `RegDeleteKey` (recursive, as on Windows 98),
`RegDeleteValue`, `RegQueryInfoKey`, `RegFlushKey`, `RegCloseKey` and
`RegNotifyChangeKeyValue` (MAY) MUST be implemented with the documented
error codes.

**[F5]** The image builder MUST populate at least these keys; values derive
from the image and its configuration, never from a Windows installation:

| Key | Values |
| --- | --- |
| `HKLM\Software\Microsoft\Windows\CurrentVersion` | `ProgramFilesDir`, `CommonFilesDir`, `Version` = `Windows 98`, `VersionNumber` = `4.10.2222`, `SubVersionNumber` = ` A `, `ProductName` = `Microsoft Windows 98` (installers compare it; question Q4 covers the wording), `RegisteredOwner` = `Ciuki`, `RegisteredOrganization` = `CiukiOS`, `MediaPath` = `C:\WINDOWS\MEDIA`, `SystemRoot` = `C:\WINDOWS`. |
| `...\CurrentVersion\App Paths`, `...\Uninstall`, `...\Run`, `...\RunOnce`, `...\SharedDLLs`, `...\Fonts`, `...\Explorer\Shell Folders`, `...\Explorer\User Shell Folders` (HKLM and HKCU) | Present; folder values as in "File-system view". |
| `HKLM\Software\Microsoft\DirectX` | `Version`, `InstalledVersion` as decided under Q4. |
| `HKLM\Software\Classes` | `CLSID` registrations of the builtin COM classes (DirectDraw, DirectSound, DirectInput, ShellLink, …), `.lnk`, `.exe`, `.txt` associations. |
| `HKLM\System\CurrentControlSet\Control\MediaResources`, `...\Services\Class\Display`, `HKCC\Display\Settings` | Synthesised audio and display device descriptions (`Resolution`, `BitsPerPixel`) from the active mode. |
| `HKCU\Control Panel\Desktop`, `HKCU\Control Panel\International`, `HKCU\Control Panel\Mouse` | Defaults of an English (United States) Windows 98 installation. |
| `HKLM\Software\CiukiOS\Win32` | Personality configuration and the user override layer of the shim database. |
| `HKDD\Config Manager\Enum\<node>` (one per IDE channel with a CD-ROM drive and one per drive; eight hex digits) | Volatile, read-only (fx-safedisc D3): `HardWareKey` (the device key below, relative to `HKLM\Enum`), `Problem` = `00000000` (binary), `Status` = `0a600000` (binary: DN_DRIVER_LOADED, DN_STARTED, DN_DISABLEABLE, DN_REMOVABLE). |
| `HKLM\Enum\BIOS\*PNP0600\<0F + channel>` | Volatile, read-only (round 5: its parents `Enum`, `Enum\BIOS`, `Enum\BIOS\*PNP0600`, like `Enum\SCSI` and `Enum\SCSI\<id>` below, are ordinary persistent HKLM keys, as in Windows 98's `SYSTEM.DAT`): the channel's IDE controller as ESDI_506 enumerates it: `Class` = `hdc`, `ClassGUID` = `{4d36e96a-e325-11ce-bfc1-08002be10318}`, `HardwareID` = `BIOS\*PNP0600,*PNP0600`, `DeviceDesc` = `Standard IDE/ESDI Hard Disk Controller`, `Mfg`, `Driver` = `hdc\000<channel>`, `Capabilities`, `ConfigFlags`. |
| `HKLM\Enum\SCSI\<vendor 8><product 16><revision 1>\BIOS&*PNP0600&<controller><target><lun>` (blanks as `_`) | Volatile, read-only: the drive as the SCSI enumerator keys it after its INQUIRY data: `Class` = `CDROM`, `ClassGUID` = `{4d36e965-e325-11ce-bfc1-08002be10318}`, `SCSITargetID` = the unit (0 master, 1 slave: the WNASPI32 target), `SCSILUN` = `0`, `CurrentDriveLetterAssignment` = the drive's letter (absent when it has none), `Manufacturer`, `ProductId`, `RevisionLevel` (INQUIRY fields as sent), `DeviceDesc`, `HardwareID`, `DeviceType` = 05, `Removable` = 01, `IDEMaster`, `AutoInsertNotification`, `Driver` = `CDROM\<n>`, `Mfg`, `Capabilities`, `ConfigFlags`. Source: the registry service's 36-byte INQUIRY (`MEDIA_CD_SCSI`) and `MEDIA_CD_STATE`. |

**[F5]** The profile APIs (`GetPrivateProfileString`, `…Int`, `…Section`,
`…SectionNames`, `…Struct`, `WritePrivateProfile*` and the `WIN.INI`
variants) MUST read and write INI files directly, with Windows 98 parsing
(case-insensitive sections and keys, first match wins, comments `;`, values
trimmed, quotes stripped, 64 KiB maximum file size for `WritePrivateProfile*`
growth). `WIN.INI` and `SYSTEM.INI` MUST exist with minimal `[windows]`,
`[fonts]`, `[boot]` and `[drivers]` sections; the registry mapping of
`IniFileMapping` (NT only) MUST NOT be applied.

## Version identity and system information

**[F5]** `GetVersion`, `GetVersionEx(A/W)`, `GetSystemInfo`
(`dwPageSize` 4096, `dwAllocationGranularity` 65536, application address
range as above, one processor, `PROCESSOR_INTEL_PENTIUM`, level and
revision from CPUID), `IsProcessorFeaturePresent` (MMX, SSE, `RDTSC`,
`CMPXCHG8B`, from CPUID), `GetComputerName` (`CIUKIOS`), `GetUserName`
(`Ciuki`), `GetSystemMetrics` (from the active mode and theme),
`GetSystemDefaultLCID`/`GetUserDefaultLCID` (`0x0409`, question Q15),
`GetACP` (1252) and `GetOEMCP` (437) MUST report a consistent Windows 98 SE
system. `CreateToolhelp32Snapshot` with processes, threads and modules of
the caller MUST be implemented from the process list (call 70) and the
loader's module list; other processes' module lists MAY be empty.
CPUID itself is not interceptable on these processors and reports the real
CPU.

## DLL set by phases

**[F5]** The builtin set MUST grow in the phases below; each phase is gated
by its directive's acceptance and by the API census of the acceptance set
(f5-02), which lists every imported DLL and function of every acceptance
executable and installer. A census entry that no phase covers MUST be
resolved (implemented, or stubbed with a W21 record) before the F5 gate.

| Phase | DLLs | Backed by | Directive |
| --- | --- | --- | --- |
| P1 core | `ntdll` (loader, exceptions, heaps, critical sections, `Rtl*` the other DLLs need), `kernel32` | `CIUKI_SYS_W32`, F2 file/clock calls, VFS drive paths | f5-05, f5-06 |
| P2 system | `advapi32` (registry, trivial security, `GetUserName`), `version`, `lz32` | `w32srv` | f5-07, f5-14 |
| P3 windows and drawing | `user32`, `gdi32` (windows, messages, dialogs, standard controls, menus, cursors, DIB engine, fonts, palettes), `imm32` stub | Desktop protocol v3, surfaces, presenter | f5-09, f5-10 |
| P4 installers | `comctl32`, `comdlg32`, `shell32` (folders, shortcuts, `ShellExecute`, `SHFileOperation`, `SHBrowseForFolder`, PROGMAN DDE), `shlwapi`, `ole32`/`oleaut32` (in-process COM, `CoCreateInstance`, `IMalloc`, `VARIANT`, `BSTR`), `riched20`/`riched32`, `cabinet`, `advpack`, `setupapi` (INF subset), `msvcrt` (by measurement), `dsetup`/`dsetup32` builtins | P1–P3 APIs only | f5-14, f5-15 |
| P5 multimedia | `winmm` (waveOut, timers, MIDI out, mixer, MCI wave/sequencer/AVI, `joy*` without devices), `dsound`, `msacm32` with IMA and MS ADPCM, `msvfw32`/`avifil32` with Cinepak, MS RLE and MS Video 1 | `/dev/audio`, OPL or wavetable synth (Q6) | f5-12 |
| P6 DirectDraw and input | `ddraw` (DirectDraw 1–7), `dinput`, `dinput8` | Presenter lease, protocol v3 input | f5-11, f5-13 |
| P7 network (F6) | `wsock32`, `ws2_32`, `dplayx`, `dpwsockx` | F6 sockets; IPX under Q13 | f5-18 |
| P8 3D (F7) | `d3dim`/`d3dim700` behind `ddraw`, `d3d8`, `opengl32`, `glu32` | F7 Mesa/DRM contract | F7 |

**fx-bc-big amendment:** Direct3D through WineD3D is now required for the
1.0 beta. `docs/validation/fx-bc-d3d.md` records the pinned Wine 10.0
candidate recipe and D3D7/8/9 rendering gates. Round 2 implements the display,
clip, memory DC and synchronization dependencies and the Windows 98 Wine
display adaptation. Round 3 supplies a separate GL 1.1 fixed-function
adapter with truthful zero shader versions, one texture stage and D16.
The review fix requires power-of-two sampled textures and refuses alpha
render targets, retaining alpha formats for sampling. XYZ and XYZRHW share
the D3D viewport mapping and winding, including render-to-texture; regressions
also cover integer pixel centres, scissor draw/clear and texture-factor stages
without a texture. Fog/lighting remain unadvertised and unsupported fixed-function
combinations fail ValidateDevice. Flat shading preserves D3D provoking vertices
for lists, strips and fans, including indexed draws and strip winding; polygon
fill modes are applied on every draw. Constant/slope depth bias are unadvertised
and nonzero values fail ValidateDevice.
Native host C executes the real Wine D3D7/8/9 COM/device/draw/present paths on
CiukiOS software GL and the qualified Savage model, with exact backbuffer
and GDI-client checksums and actual Savage draw/MMIO deltas; D3D8/9 Reset
and managed retention pass. The modern GLSL adapter remains intact. PE32
execution, integrated display and physical/original-title qualification remain open. A PE build does not waive the device/draw/present
gates or qualify a title. Until those gates pass, the existing builtin
keeps the following refusal behaviour; unqualified Wine DirectDraw does
not replace it.

**[F5]** Before P8, `ddraw`'s `QueryInterface` for any `IDirect3D*`
interface MUST return `E_NOINTERFACE`, `Direct3DCreate8` MUST return NULL,
and `opengl32` MUST exist and fail `ChoosePixelFormat` for accelerated
formats, so that games with a software renderer fall back to it and games
without one report "no 3D accelerator" instead of failing to load.

## Display model

### Windowed programs

**[F5]** Every visible top-level Win32 window MUST be one window of desktop
protocol v3 (f5-09), with its own client surface (XRGB8888 or a format of
the presenter amendment), title in UTF-8, frame style (captioned, popup
without frame, tool window), owner relationship, topmost flag and
client-requested position. Child windows, menus, tooltips and combo-box
drop-downs MUST be drawn by `user32`/`gdi32` into the surface of their
top-level window; pop-up menus and drop-downs that extend beyond it MAY be
separate protocol windows. Painting MUST follow Windows semantics
(`WM_PAINT` from an update region, `WM_ERASEBKGND`, `BeginPaint`/`EndPaint`,
`InvalidateRect`, `UpdateWindow`), and only damaged rectangles MUST be sent
to the desktop.

**[F5]** Protocol v3 MUST carry: cursor shape (a 32×32 monochrome or colour
cursor bitmap with hot spot, cached by id), cursor visibility
(`ShowCursor` counts), mouse capture (`SetCapture`), cursor clipping
(`ClipCursor`), cursor warping (`SetCursorPos`, applied only for the focused
process), relative motion delivery while captured or clipped, activation and
focus messages, minimise/restore, and a `WM_CLOSE` request from the frame's
close button. A window whose process is suspended or not answering MUST be
marked unresponsive by the existing PING rule, not by the personality.

### Full-screen exclusive mode

**[F5]** `IDirectDraw*::SetCooperativeLevel` with
`DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN` followed by `SetDisplayMode(w, h, bpp)`
MUST request a full-screen lease from the desktop over protocol v3. The
desktop MUST choose the hardware mode: the listed mode with the same width,
height and depth if present; otherwise the smallest listed mode at 16 or 32
bpp whose size is at least the requested size, preferring an exact integer
multiple (2× for 320×200, 320×240, 400×300 and 512×384). The desktop MUST
switch with call 74 (its authority is unchanged), stop compositing, and ask
the kernel to delegate a present lease to the game process.

**[F5]** The present lease (presenter amendment, f5-08) MUST let exactly
one process present its surfaces to the whole screen, with the kernel
converting the source format and scaling, until the lease is revoked. The
desktop MUST revoke it on Alt+Tab, Ctrl+Esc, the Windows key,
Ctrl+Alt+Del (Task Manager), a modal system dialog, the game's
`RestoreDisplayMode` or `SetCooperativeLevel(DDSCL_NORMAL)`, and the game
process's exit or death. Revocation MUST be synchronous for the kernel: no
present from the former holder reaches the screen after it. The desktop then
restores its own mode and repaints. The game MUST receive
`WM_ACTIVATEAPP(FALSE)`, its DirectDraw surfaces MUST report
`DDERR_SURFACELOST` until `Restore()` succeeds after reactivation, and its
lease MUST be re-granted on reactivation with the same mode.

**[F5]** A game that crashes or is terminated while holding a lease MUST
leave the desktop at its previous mode with input restored within 2 s,
and the f1-23 10 s watchdog MUST remain the last resort. The game process
MUST never obtain the display grant, the mode-set authority or a mapping of
the framebuffer (question Q5 asks the owner whether a later amendment may
map it under the lease).

### Formats, palettes, scaling and pacing

**[F5]** The presenter amendment MUST add source formats RGB565, XRGB1555
and 8-bit indexed with a 256-entry palette object, beside XRGB8888, and
integer scaling (1×, 2×, 3×) with centring and black borders, converting in
one pass into the qualified framebuffer format. Palette changes
(`IDirectDrawPalette::SetEntries`, GDI palette realisation in 8 bpp modes)
MUST take effect on the next present of the whole surface. A gamma ramp
(`IDirectDrawGammaControl`) SHOULD be applied as a per-channel lookup table
in the same pass.

**[F5]** DirectDraw display modes MUST be enumerated as the union of the
hardware modes and the emulated modes 320×200, 320×240, 400×300, 512×384,
640×400, 640×480, 800×600 and 1024×768 at 8, 16 and 32 bpp, limited to sizes
the active adapter can show at ≥ 1× scale. 16 bpp surfaces MUST be RGB565
unless a shim selects 555. Flip and blit timing: the presenter has no vertical
blank (execution-abi.md), so `WaitForVerticalBlank`, `Flip` with
`DDFLIP_WAIT` and `GetScanLine` MUST be paced by a 60 Hz software clock
derived from the monotonic clock, with `GetMonitorFrequency` reporting 60.
Real retrace waiting through the VGA input-status register is a later option
that needs a device-contract amendment.

### DirectDraw

**[F5]** DirectDraw MUST implement `IDirectDraw`, `2`, `4`, `7`;
`IDirectDrawSurface` through `7`; `IDirectDrawPalette`, `IDirectDrawClipper`,
`IDirectDrawColorControl` (accepted, no effect) and `IDirectDrawGammaControl`,
with these semantics: primary surface and flip chains of 2–3 buffers;
off-screen plain surfaces in "video" or "system" memory (both system memory
owned by the personality, accounted against a reported `dwVidMemTotal` equal
to the adapter's VRAM from call 74); `Lock`/`Unlock` returning a pointer and
pitch; `Blt` and `BltFast` with source and destination colour keys, colour
fill, stretching with nearest-neighbour sampling, mirroring and
`DDBLT_WAIT`; `GetDC`/`ReleaseDC` with GDI drawing on surfaces; clippers
bound to windows for windowed games; `EnumDisplayModes`, `EnumSurfaces`,
`GetCaps` and `GetDisplayMode`. Capabilities MUST report the blit, colour-key,
stretch and flip capabilities that the software implementation provides as
hardware capabilities, so titles that refuse "emulation only" drivers run.
Overlay surfaces, Z-buffers and textures belong to F7 and MUST fail with
`DDERR_NOOVERLAYHW` or `DDERR_INVALIDCAPS`. `DDSCAPS_3DDEVICE` is a placement
hint that MUST NOT fail surface creation and MUST NOT be advertised, while
`IDirect3D*` stays refused (Wine 10.0 ddraw: "Do not fail surface creation,
only fail 3D device creation"; fx-wormsrun, 2026-11-20). The Savage 2D
engine (f1-26) MAY accelerate presenter conversion and scaling once it is
qualified; it MUST NOT be exposed to games.

## Audio

**[F5]** Each Win32 process MUST open at most one `/dev/audio` stream on the
first audio use, at S16LE stereo 44,100 Hz unless every source uses 22,050
or 48,000 Hz, and mix into it in user mode: DirectSound secondary buffers,
waveOut queues and the MIDI synthesizer. The mixer MUST run on one personality
thread at `interactive` class, keep at most two device quanta (256 frames each)
queued beyond what the device consumed, and derive play cursors from the
consumed-frame counter of `AUDIO_GET_STATUS`. A process that cannot open a
stream (eight streams in use, `ENOMEM`) MUST receive
`DSERR_ALLOCATED`/`MMSYSERR_ALLOCATED`, not a fabricated success.

**[F5]** DirectSound MUST implement `IDirectSound`, `IDirectSound8`,
`IDirectSoundBuffer`, `IDirectSoundBuffer8`, `IDirectSound3DBuffer` and
`IDirectSound3DListener` (distance attenuation and pan only),
`IDirectSoundNotify` and `DirectSoundEnumerate` with one device "CiukiOS
audio": primary buffer format and `SetCooperativeLevel` (all levels
accepted), static and streaming secondary buffers, 8/16-bit mono/stereo
PCM at 4,000–48,000 Hz, `Lock`/`Unlock` with wrap-around pointers, `Play`
with looping, `Stop`, `GetCurrentPosition` within one quantum (5.3 ms)
of the consumed position, `SetVolume` (hundredths of a decibel), `SetPan`,
`SetFrequency`, `DuplicateSoundBuffer` and notification events. Capture
interfaces MUST fail with `DSERR_NODRIVER`.

**[F5]** winmm MUST implement waveOut (open, prepare, write, reset, pause,
restart, position, volume), `timeGetTime`, `timeGetDevCaps`,
`timeBeginPeriod`/`timeEndPeriod` (accepted, 1 ms always), `timeSetEvent`
and `timeKillEvent` (periodic and one-shot callbacks on a personality thread
at `interactive` class, at most 16 per process), midiOut with one device,
`mixerGetNumDevs`/`mixerOpen`/line and control queries for master and wave
volume (mapped to the stream gain, never to the master volume, which stays
the desktop's), `auxGetNumDevs` (0), `joyGetNumDevs` (16) with every
`joyGetPos*` returning `JOYERR_UNPLUGGED`, and MCI `waveaudio`, `sequencer`
(MIDI files) and `avivideo` for the codecs of phase P5. MCI `cdaudio` (Red
Book playback from the ATAPI drive) is question Q8.

**[F5]** MIDI output MUST be synthesised in user mode by the synthesizer
chosen under question Q6 and mixed like any source; at most one
synthesizer instance per process.

## Input

**[F5]** Keyboard messages MUST be built from protocol v3 KEY and TEXT
events: `WM_KEYDOWN`/`WM_KEYUP`/`WM_SYSKEYDOWN`/`WM_SYSKEYUP` with lParam
scan code = set-1 code & 0xFF, bit 24 set for E0 keys, repeat count and
transition bits; virtual-key codes from the active desktop layout (US or
Italian, `keymap.c`) with `MapVirtualKey`, `VkKeyScan`, `ToAscii`,
`GetKeyboardLayout` (`0x04090409` or `0x04100410`) consistent with it;
`WM_CHAR` from TEXT events in code page 1252. `GetKeyState`,
`GetAsyncKeyState` and `GetKeyboardState` MUST reflect the messages the
thread processed and the global state respectively, cleared on focus loss
and on RESYNC.

**[F5]** DirectInput 3–8 MUST implement the system keyboard and mouse
devices (`GUID_SysKeyboard`, `GUID_SysMouse`), data formats `c_dfDIKeyboard`
and `c_dfDIMouse`/`c_dfDIMouse2`, immediate (`GetDeviceState`) and buffered
(`GetDeviceData`, buffer size property) data, `SetEventNotification`,
cooperative levels foreground/background and exclusive/non-exclusive, and
`Acquire`/`Unacquire` with `DIERR_INPUTLOST`/`DIERR_NOTACQUIRED` on focus
loss. DIK codes MUST be the set-1 code for normal keys and `0x80 | code` for
E0 keys (Pause MUST map to `DIK_PAUSE` 0xC5). Mouse axes MUST be relative
counts from the kernel's motion deltas, never derived from absolute
positions, and exclusive mouse access MUST hide the cursor and clip it to the
window. `EnumDevices` for game controllers MUST return none.

## Networking boundary (F6)

**[F5]** Until F6 qualifies sockets, `wsock32` and `ws2_32` MUST exist:
`WSAStartup` MUST succeed for versions 1.1 and 2.2, socket creation MUST fail
with `WSAENETDOWN` (10050), host lookups with `WSAHOST_NOT_FOUND`, and
DirectPlay MUST enumerate no service providers. A game's single-player mode
MUST NOT be prevented by these failures.

**[F6]** f5-18 MUST implement Winsock 1.1/2 on the F6 socket calls: TCP and
UDP over IPv4, blocking and non-blocking sockets, `select`,
`WSAAsyncSelect` (window-message notifications, widely used by games),
`WSAEventSelect`, `gethostbyname`/`getaddrinfo` through `resolve4`,
`gethostname`, broadcast UDP, and DirectPlay's TCP/IP service provider. Win32
IPX (`AF_IPX`, used by the LAN modes of StarCraft, Diablo and Age of Empires)
needs an IPX endpoint on the F6 Ethernet bridge; it is question Q13.

## Installers

**[F5]** The installer engines found in the acceptance set on 2026-10-13
(see "Acceptance set") MUST complete an unattended-equivalent interactive
installation: Wise (Half-Life: Uplink), InstallShield (Heroes of Might and
Magic III demo), IExpress with `advpack` and cabinets (Age of Empires
trial), WinZip self-extractors that run a vendor `Setup.exe` (Unreal
Tournament demo, RollerCoaster Tycoon demo), vendor installers (Jazz
Jackrabbit 2 shareware, Total Annihilation demo) and installation from CD
images (Diablo and StarCraft shareware). NSIS 2.x MUST be covered by an
installer fixture generated from a pinned NSIS release (zlib licence) with a
pinned script (f5-17). Each requires:

- extraction to `GetTempPath`, `CreateProcess` of the extracted setup and a
  wait on its process handle; self-deleting uninstallers that copy
  themselves to the temporary directory, start the copy and exit;
- `version.dll` (`GetFileVersionInfo`, `VerQueryValue`, `VerInstallFile`)
  with builtins reporting the versions in the store manifest, so version
  comparisons never decide to overwrite a builtin;
- `lz32` and `cabinet` decompression; `advpack` `RunSetupCommand`,
  `LaunchINFSection(Ex)` and the `setupapi` INF subset they need
  (`CopyFiles`, `AddReg`, `DelReg`, `UpdateInis`, `RunPostSetupCommands`);
- shell folders, `SHGetSpecialFolderPath`, `SHBrowseForFolder`,
  `SHFileOperation`, `ShellExecute(Ex)`, `IShellLink`/`IPersistFile` writing
  `.lnk` files, and the PROGMAN DDE conversation (`CreateGroup`, `AddItem`,
  `DeleteGroup`, `ShowGroup`) that `w32srv` answers by creating or removing
  `.lnk` files under `C:\WINDOWS\Start Menu\Programs`;
- the Uninstall key: the desktop's Control Panel MUST list
  `DisplayName` entries and run `UninstallString` (f5-09);
- "DirectX setup": builtin `dsetup.dll`/`dsetup32.dll` MUST answer
  `DirectXSetup*` and `DirectXSetupGetVersion` with "already installed" at the
  version of question Q4, and a `DXSETUP.EXE` run by an installer MUST end
  successfully without copying files into `C:\System\Win32`.

**[F5]** "Restart Windows": `ExitWindowsEx` with `EWX_REBOOT` or
`EWX_LOGOFF`, and the restart prompts installers show, MUST trigger a
virtual restart: the desktop asks the user ("Setup wants to restart
Windows. CiukiOS will close all Windows programs and finish the
installation."), closes every Win32 process (WM_QUERYENDSESSION, then
termination after 10 s), `w32srv` commits the hives, processes the
`[rename]` section of `C:\WINDOWS\WININIT.INI` (copy or delete operations,
then renames the file `WININIT.BAK`), runs `RunOnce` and `RunServicesOnce`
entries once in order and deletes them, then resumes. A real machine reboot
MUST NOT be required by any acceptance title. `EWX_SHUTDOWN` and
`EWX_POWEROFF` MUST end only the Win32 programs and leave power decisions to
the desktop.

**[F5]** Windows Installer is the reused Wine 10.0 `MSI.DLL`, `MSIEXEC.EXE`,
`MSPATCHA.DLL` and `ODBCCP32.DLL` (fx-inst-msi, superseding the f5-16 refusal):
`MSI.DLL` and `MSIEXEC.EXE` report Windows Installer 2.0 (2.0.2600.2) from
`C:\WINDOWS\SYSTEM`, `HKLM\Software\Microsoft\Windows\CurrentVersion\Installer`
names that folder, an `.msi` file opens through its `Msi.Package` verbs
(`msiexec /i`, `/f`, `/x`) and no layer refuses a Windows Installer image or
package by its name. Add/Remove Programs removes a product registered with
`WindowsInstaller=1` with `MSIEXEC.EXE /X{ProductCode}`. A 16-bit setup stub
MUST follow W24.

## Compatibility shims

**[F5]** The shim database MUST be a read-only text file
`C:\System\Win32\SHIMS.INI` in the image, plus an override layer under
`HKLM\Software\CiukiOS\Win32\AppCompat` written only by the Control Panel.
An entry MUST match by executable file name and at least one of: PE
`TimeDateStamp`, `SizeOfImage`, file size or SHA-256. Each shim MUST have a
stable name and an integer version; an entry names `shim@version` pairs and
their parameters. Changing a shim's behaviour MUST bump its version, and
every acceptance title using that shim MUST be requalified before the image
that carries the change counts as evidence for it. Applied shims MUST appear
in the process's `[win32] start` record.

| Shim (initial set) | Effect |
| --- | --- |
| `version` | Report Windows 95, ME, NT 4.0, 2000 or XP instead of 98 SE. |
| `ddraw-555` | Report and use XRGB1555 for 16 bpp surfaces. |
| `ddraw-scale` | Force an integer scale or a hardware mode. |
| `ddraw-windowed` | Run a full-screen title in a desktop window of its mode size. |
| `heap-zero`, `heap-pad` | Zero new heap blocks; pad allocations by N bytes. |
| `memstatus-cap` | Cap reported memory to N MiB (titles that overflow above 64 or 256 MiB). |
| `io-pit`, `io-gameport` | Emulate reads of PIT channel 0 and port `201h` (no joystick) on `EXCEPTION_PRIV_INSTRUCTION`, without hardware access. |
| `dll-native` | Prefer the application's copy of a named non-core DLL. |
| `fpu-cw` | Set the initial x87 control word. |
| `w-stubs` | Make named Unicode functions fail with `ERROR_CALL_NOT_IMPLEMENTED`, as Windows 9x did. |
| `ddraw-wined3d` | Load Wine 9's DirectDraw with Direct3D 1-7 over WineD3D (builtin `wineddraw.dll`, module name `ddraw.dll`) instead of the authored DirectDraw (fx-d3dinteg). |

**[F5] (fx-hlplay-gl, pending the lead's review)** An entry MAY also carry
`registry-once=`, HKCU values (`HKCU\<key>\<value>=dword:<n>` or `=sz:<text>`,
`;`-separated, at most 8 items and 255 bytes) that the loader writes once per
user profile before the program's entry point, then marks under
`HKCU\Software\CiukiOS\Compatibility\RegistryOnce`. It reproduces a setting a
Windows 98 user makes once in the program's own dialog (Half-Life's renderer);
later choices are kept. It is process-local, not part of the kernel's compat
record, and is reported as `[win32] load check=registry-once-<applied|present|failed>`.

**[F5] (fx-hlplay-gl round 2, pending the lead's review)** With an importer
list (`ddraw-wined3d@1(hw.dll)`) the importer's static `ddraw.dll` imports
MUST be delay-loaded: the loader stores ntdll thunks for Wine's DirectDraw
entry points (`DirectDrawCreate`, `DirectDrawCreateEx`,
`DirectDrawCreateClipper`, `DirectDrawEnumerateA/W/ExA/ExW`,
`GetSurfaceFromDC`, `DllGetClassObject`, `DllCanUnloadNow`) and
`wineddraw.dll` with `wined3d.dll` and their imports is loaded at the first
call (Microsoft linker delay-load model); an import without a thunk binds at
load time. A failed delay load returns `DDERR_GENERIC`. Records:
`load check=ddraw.dll:wineddraw.dll-delayed module=<importer>`, then
`load check=delay-load:<export> module=wineddraw.dll` or
`delay-load-failed:<export>`.

## Error reporting and diagnostics

**[F5]** An exception that no handler and no filter handles MUST show a
desktop dialog modelled on Windows 98: "NAME has performed an illegal
operation and will be shut down." with a Details view (exception code, module
name and offset, EIP, registers, eight stack words) and a Close button, then
terminate the process with the exception code. The same facts MUST be
written as one `[win32] crash` record on serial and in the boot log, and as
a text file of at most 16 KiB in `C:\WINDOWS\CRASH\` (eight files, oldest
replaced). No memory dump is written.

**[F5]** Unimplemented functions that exist only as stubs MUST, on first
call per process, record `[win32] stub DLL!FUNCTION` and return the documented
failure value with `ERROR_CALL_NOT_IMPLEMENTED` (120); a stub MUST never
return success without performing the operation. Personality warnings MUST
be rate-limited to 64 records per process. Records MUST NOT contain file
contents, registry data or user text beyond names of DLLs, functions, files
of the title and window classes.

**[F5]** Every Win32 process start MUST emit
`[win32] start pid=<pid> exe=<path> pe=<timestamp>:<sizeofimage> shims=<list>`
and every exit `[win32] exit pid=<pid> code=<hex> reason=<normal|crash|killed|restart>`
with peak commit, peak handles and threads. Task Manager MUST show the
executable name of each Win32 process.

## Memory budget at 128 MiB

**[F5]** These are targets for a 128 MiB machine with the desktop running and
no DOS VM; f5-04 and f5-17 MUST measure them on QEMU at 128 MiB and on one
laptop and record the values. A target that measurement exceeds MUST return
to the lead; it MUST NOT be hidden by raising the reference RAM.

| Item | Target |
| --- | --- |
| Kernel Win32 additions (code, object ledger, per-thread FS and TEB pages excluded) | ≤ 256 KiB plus 512 bytes per Win32 object |
| `w32srv` resident, including loaded hives | ≤ 3 MiB |
| Core builtin images (P1, P3, P5, P6), shared once system-wide | ≤ 5 MiB |
| Installer builtin images (P2, P4), shared once system-wide, loaded only by installers | ≤ 14 MiB |
| Fonts and rasteriser, shared | ≤ 2 MiB |
| Private personality data per running game (DLL data, heaps of the personality, TEBs, mixer, message queues) | ≤ 4 MiB |
| Emulated display surfaces | Title-dependent, reported; 640×480×8 double-buffered 0.6 MiB, 800×600×16 triple-buffered 2.8 MiB |
| Memory left to one game, after the above and the desktop | ≥ 64 MiB of commit |

**[F5]** Running a Win32 game and a DOS VM at the same time is not required
at 128 MiB; admission of a DOS VM MUST keep its existing 32 MiB headroom
rule, with Win32 commitments counted as native commitments.

## Acceptance set

**[F5]** The gate MUST use these ten titles. All are demo or shareware
releases whose publishers distributed them free of charge; the download
source is the Internet Archive item named, with the file size and SHA-1 the
archive publishes. f5-17 MUST download each file once into
`build/downloads/win32-workloads/`, verify SHA-1, record SHA-256, and record
the licence or distribution text shipped inside. No title enters the
canonical image or any release artefact; the runner attaches them as a
fixture disk or CD image (f1-16 numbering).

| # | Title (year, publisher) | Archive item / file (bytes, SHA-1) | Installer observed | Expected to exercise (the f5-02 census confirms) |
| --- | --- | --- | --- | --- |
| 1 | Diablo shareware (1997, Blizzard) | `DiabloSharewareWindowsBlizzardEntertainment1997` / `DIABLOSW.iso` (137576448, SHA-1 `bf1a62b24ce01ce39993955bff4b3c4d4ab9d647`) | CD image, vendor setup | ISO 9660 install, DirectDraw 640×480×8, palette, DirectSound, SMK video |
| 2 | StarCraft shareware (1998, Blizzard) | `StarCraftUSAShareware` / `StarCraft Shareware (USA).zip` (248478379, `a29ccfb4b34d55034bbae6bde23199fc4766f288`) | CD contents, vendor setup | DirectDraw 8 bpp, DirectSound, Smacker video, `storm.dll` |
| 3 | Age of Empires trial (1997, Microsoft) | `aoe-trial-1997` / `MSAoE.exe` (24786864, `ccd19bd57e7070ffe7c0b20ed9265d680fbe36c7`) | IExpress (`ADVPACK.DLL`, CAB) with DirectX setup | advpack/cabinet, DirectDraw 8 bpp, MIDI music, DirectX setup |
| 4 | Half-Life: Uplink (1999, Valve) | `Half-lifeUplink` / `hluplink.exe` (50872079, `605e110670ca3d55b2093b7750d1d0138cbf1f4c`) | Wise | Software renderer on DirectDraw, DirectSound, `WSAStartup` |
| 5 | Unreal Tournament demo 348 (1999, Epic) | `unreal-tournament-demo-version-348` / `UTDEMO348.EXE` (55647232, `faf2c18852a1a53c59db490e044e0d3e100e8fed`) | WinZip self-extractor + vendor setup | Software renderer, DirectSound, large commit |
| 6 | Worms Armageddon demo (1999, Team17) | `WormsArmageddonDemo` / `WormsArmageddonDemo.zip` (13903680, `5a53c889037b91566c211b16d527c69afd037be8`) | To be identified at import | DirectDraw 8 bpp, DirectSound |
| 7 | Heroes of Might and Magic III demo (1999, New World Computing) | `HeroesOfMightAndMagicIiiTheRestorationOfErathia` / `h3demo.exe` (98265058, `8d44f794a3fe80bea524f90b38fed3325ca3d1cb`) | InstallShield | DirectDraw 800×600×16, streamed music, common controls in setup |
| 8 | RollerCoaster Tycoon demo (1999, Chris Sawyer Productions) | `RollercoasterTycoonDemo` / `RCTYCOON.EXE` (19596288, `f985bb782e974572805ee2990cfa2d1fd4e93eee`) | WinZip self-extractor + `Setup.exe` | DirectDraw 8 bpp, many sound buffers, mouse-driven UI |
| 9 | Jazz Jackrabbit 2 shareware (1998, Epic MegaGames) | `jazz2shareware` / `jazz2swf.exe` (11019236, `d2ab0a3107360563c5c3bb897a4adfb9d319c04f`) | Vendor installer calling `DirectXSetupA` | DirectDraw 8/16 bpp, DirectSound, `dsetup` builtin |
| 10 | Total Annihilation demo (1997, Cavedog) | `TotalAnnihilation_201405` / `Total Annihilation.exe` (21540864, `ce8a2c21488fbe807cd855b8effcc127053c3e85`) | To be identified at import | DirectDraw 8 bpp at 640×480 and above, DirectSound |

Sizes and SHA-1 digests were read from each item's metadata
(`https://archive.org/metadata/<item>`) on 2026-10-13; the download URL is
`https://archive.org/download/<item>/<file>`. Installer engines were
identified from strings in the first MiB of each file (Wise: "Wise
Installation Wizard", `GLBSInst`; InstallShield: "InstallShield"; IExpress:
`ADVPACK.DLL`, `IDR_CABFILE`; WinZip: "WinZip Self-Extractor"). The Worms
archive and the Total Annihilation demo, whose first MiB names no engine,
are identified at import.

**[F5]** Reserve and later titles, not part of the F5 gate: Quake III Arena
demo (`QuakeIiiArenaDemo` / `Q3ADemo.exe`, OpenGL only: F7 gate); Need for
Speed II SE demo (`NFS2SEA` / `NFS2SEA.EXE`, a Win16 self-extractor observed
on 2026-10-13: blocked by W24 and question Q3); Grand Theft Auto 2 freeware
release (`pc_gta2`); Tomb Raider: The Last Revelation demo
(`TombRaiderTheLastRevelationDemo`, Direct3D: F7). A reserve title replaces a
gate title only by owner decision.

## Gates and test architecture

### Tiers

**[F5/T0 host]** Host tests MUST cover: the PE parser and loader logic
against the PE fixture set, including every negative case of "Accepted
images" and the boundaries (maximum `SizeOfImage`, 16 data directories,
forwarder depth 16); the kernel object model (waits any/all, abandonment,
APC ordering, queue wake bits) in the host harness that already tests kernel
code; registry slot commit, torn-slot recovery and text round trip; INI
parsing against recorded Windows 98 results; path mapping, wildcards and
alias selection; DirectDraw blits, colour keys and palette conversion against
pinned reference digests; the DirectSound mixer sample-exactly against
reference PCM; DIK, VK and lParam mapping tables for US and Italian layouts;
shim matching. The PE fixtures are freestanding programs built by the pinned
clang for `i686-pc-windows-msvc` with `lld-link /nodefaultlib` and import
libraries generated from `.def` files (f5-02); they also run as T3 payloads.

**[F5/T1 image]** Static checks MUST verify the builtin store manifest
(hashes, bases inside `0x70000000–0x7FFDFFFF`, no overlaps, version
resources), the `C:\WINDOWS` skeleton and default hives, licence notices of
every reused component, and the absence of any acceptance payload or
Microsoft binary in the image.

**[F5/T3 QEMU]** Suite `f5-win32` on the `qemu-t23` profile (pentium3, 128
MiB, AC97, `-vga std`), selected through fw_cfg, one case per run, each
bounded to 10 minutes (owner directive 2026-10-12: no long campaigns):
`pe-fixtures` (every fixture self-reports PASS lines through the debug
output), `objects`, `exceptions` (nested SEH, unwind, guard pages, stack
overflow, x87 and SSE faults, context continue), `memory`, `registry`
(including power-loss simulation by QEMU kill between commits), `windowed`
and `fullscreen` fixtures (mode switch, Alt+Tab ten times, crash while
holding a lease), `audio` (WAV capture of a known DirectSound/waveOut/MIDI
sequence), `installers` (the NSIS fixture and one engine per run), and one
case per acceptance title. The 10 titles MUST NOT run in one session; the
lead schedules them per directive and at the gate.

**[F5/T4 hardware]** The same canonical image on the T23 and the E500 with
serial capture (38400 8N1); acceptance installers on a FAT32 partition or
a CD-R written from the pinned files; the operator follows the per-title
script of f5-17 and the serial records decide the result.

### Per-title pass criteria

**[F5]** A title passes on a machine when, on one image SHA-256:

1. **Install**: the original installer completes with its default choices,
   creates its Start-menu entry and Uninstall key when it registers one, and
   writes no file under `C:\System`;
2. **Start**: launched from the Start menu, the title reaches its main menu
   (screen digest region or `[win32]` window-class record) within 120 s on
   hardware;
3. **Play**: a scripted input sequence (f5-17 input player on QEMU, operator
   script on hardware) starts a game or a built-in demo and plays for at least
   3 minutes with sound: non-silent PCM consumed by the stream, no
   `[win32] crash`, no unhandled stub on the play path;
4. **Focus**: for three titles chosen in f5-17 (at least two full-screen
   8 bpp titles), ten Alt+Tab round trips without corruption or crash;
5. **Exit**: the title's own Quit returns to the desktop at the desktop's
   mode with exit code 0 (or the title's documented code), and the process,
   handle, section, stream and channel ledgers return to their pre-start
   values within 2 s;
6. **Uninstall**, when the title registers an uninstaller: it runs from the
   Control Panel and removes the Uninstall key and Start-menu entries;
7. **Record**: frame rate (median and 5th percentile over the play segment),
   audio underruns, peak commit and shims applied are recorded; the playable
   thresholds of question Q7 apply on hardware once the owner sets them.

**[F5]** The F5 gate closes when every title passes on QEMU and on both
laptops on one image, with F0–F4 QEMU gates passing on that image; where the
E500 audio backend is not qualified, the sound criteria are `not_run` there
and the gate stays open for that machine.

## Implementation options

Three ways exist to provide the user-mode DLLs. All three need the same
kernel personality (W5–W10) and desktop and presenter work; they differ in
who writes the roughly fifty DLLs of phases P1–P6.

**Option A — write every DLL from scratch.** CiukiOS-owned, MIT-licensed
code sized by the API census of the acceptance set. Advantages: smallest
footprint, direct use of kernel objects, the desktop protocol and the
presenter; every line is reviewed and host-testable; no upstream to track.
Costs: the installer-facing long tail (common controls, common dialogs,
rich edit, shell namespace, COM and OLE automation, INF processing,
cabinets, codecs) is large and full of undocumented behaviour that period
installers depend on; each acceptance installer becomes a debugging project.

**Option B — port an existing complete Win32 user-mode implementation with
its own host layer.** The mature open-source implementation is Wine
(LGPL-2.1-or-later; the release examined on 2026-10-13 was `wine-10.0`). In
current releases its DLLs are PE modules whose system services are provided
by a Unix-side `ntdll`, `win32u` and display/audio drivers loaded with
`dlopen`, plus the `wineserver` process; its README requires an operating
system with kernel-level threads. Porting it as a whole means making CiukiOS
a POSIX host for that layer: dynamic ELF loading, `MAP_FIXED` and
file-backed `mmap`, Unix-domain sockets with descriptor passing, `poll`,
alternate signal stacks, compiler TLS, process creation with `exec`
semantics — almost every exclusion of posix-subset.md — plus a CiukiOS
display, audio and input driver. Advantages: the widest compatibility and
upstream fixes. Costs: the largest kernel and libc expansion of any option,
the server's per-process overhead at 128 MiB, and fault containment and
latency that depend on code tuned for Linux.

**Option C — hybrid (recommended).** CiukiOS writes the core — the PE loader
and `ntdll`, `kernel32`, `user32`, `gdi32`, `advapi32`, `winmm`, `ddraw`,
`dsound`, `dinput` — directly on `CIUKI_SYS_W32`, `w32srv`, the desktop
protocol, the presenter and `/dev/audio`. The installer-facing upper DLLs of
phase P4 and the codec DLLs of P5 (`comctl32`, `comdlg32`, `shell32` subset,
`shlwapi`, `ole32`, `oleaut32`, `riched20`, `cabinet`, `advpack`,
`setupapi`, `version`, `lz32`, `msacm32` and its ADPCM drivers, `msvfw32`
and its codecs, possibly `msvcrt`) are taken unmodified where possible from
one pinned Wine release, built as PE images with the pinned clang. These
DLLs call documented Win32 functions of the core plus a small set of Wine
debug and helper exports, which the CiukiOS `ntdll` provides; patches MUST
be kept minimal and recorded. Wine's conformance tests (`dlls/*/tests`, PE
programs that check documented and observed Windows behaviour) SHOULD be
built for the core DLLs and run in the `f5-win32` suite as additional
evidence; failing tests are recorded, not hidden.

Reasons for recommending C:

1. **Memory and containment.** The core is sized by the census, runs on the
   kernel objects and presenter directly, and needs no POSIX host layer or
   per-session server on the hot path; it fits the 128 MiB budget and keeps
   W1's isolation.
2. **The long tail is where reuse pays.** Installer UI, shell, COM, cabinets
   and codecs have little to do with CiukiOS integration and much to do with
   accumulated behaviour; reusing them removes the largest risk of option A.
3. **Testability.** Core code is CiukiOS code with host tests in the existing
   harnesses; reused DLLs come with conformance tests that run on the guest.
4. **Licensing stays clean.** Reused DLLs remain separate LGPL-2.1-or-later
   files with their notices and corresponding source recorded in the
   dependency manifest; the GPL-2.0-only kernel and the MIT SDK are separate
   works; core DLLs are CiukiOS code (licence decided with Q2).
5. **The boundary is the documented Win32 API**, which is stable, so the
   core and the reused DLLs can be upgraded independently, and option B
   stays open for a later step if the core's compatibility plateaus.

Risks of C, to be tracked: `user32`/`gdi32` fidelity determines how the
reused common controls behave (mitigated by the conformance tests and the
installer cases); the reused DLLs may import more internal exports than
expected (f5-14 starts with an import audit and stops for lead review when
the list exceeds 40 functions); Wine's PE build expects a mingw-w64 header
set, which f5-02 pins and records.

## Directives

Implementer suggestions follow AGENTS.md (Codex `gpt-6.1-sol` by default,
`xhigh` for kernel work). Every directive is host-testable; the lead runs
QEMU and hardware. Each directive's acceptance below is in addition to the
relevant MUSTs of this contract.

- **f5-02 — PE toolchain, fixture set and API census** (Sol, high). Pin the
  clang `i686-pc-windows-msvc`/`i686-w64-mingw32` targets, `lld-link`,
  `llvm-dlltool` and a mingw-w64 header release (versions and hashes in
  `config/toolchain.json`); `.def`-based import libraries for builtins; the
  PE fixture set (≥ 60 fixtures: every loader rule, SEH, TLS, resources,
  malformed images); a host census tool listing DLLs and functions imported
  by any PE (installers, and the executables they install, extracted with
  host tools where possible, otherwise after the first guest installation);
  the census of the acceptance set committed as text (names only, no
  payload bytes). *Acceptance:* reproducible fixtures
  (identical hashes on two builds), census complete for the ten titles and
  their installers, all host tests pass.
- **f5-03 — Kernel personality core** (Sol, xhigh). PE recognition at spawn,
  `win32` personality flag, `CIUKI_SYS_W32` numbering and records, address
  layout, the virtual-memory service, TEB allocation and the GDT index 9 FS
  descriptor, per-process CR4.OSFXSR with FXSAVE contexts, exception delivery
  and continue, shared user data page, PIT performance counter, refusal of
  F2 `mmap`/`brk` in `win32` processes; execution-abi.md amendment.
  *Acceptance:* host tests of every record and validation rule; F0–F4 probes
  unchanged (GDT probe updated for index 9); QEMU `exceptions` and `memory`
  cases with fixtures; native SSE still raises #UD.
- **f5-04 — Kernel objects, sections and service endpoints** (Sol, xhigh).
  Handle tables and ledger, all objects of "Handles and kernel objects",
  waits, APCs, message-queue objects and cross-process messages, suspension
  and contexts, image/pagefile/file sections with shared builtin pages,
  service registration for `desktop` and `w32srv` with per-process
  endpoints, priority mapping and focus boost, memory measurements of the
  budget table. *Acceptance:* host model tests (wait-all atomicity,
  abandonment, APC order, 10,000-message quota), QEMU `objects` case, 100
  create/exit cycles with ledgers back to baseline.
- **f5-05 — Loader and `ntdll` core** (Sol, xhigh). Everything in "PE
  loader", SEH dispatch and unwind, `UnhandledExceptionFilter` hook, heaps,
  critical sections, the `Rtl*` and helper exports needed by the reused DLLs
  (from the f5-14 audit), builtin store manifest. *Acceptance:* all f5-02
  fixtures pass in QEMU; malformed fixtures fail with the named check.
- **f5-06 — `kernel32`** (Sol, high). Files and the VFS drive-path service
  (share modes, locks, aliases, wildcards, free space), memory APIs and file
  mappings, processes and `CreateProcess` search rules, threads, waits,
  fibers, TLS, time and performance counter, version and system information,
  environment and command line, code pages, profile APIs, Toolhelp32,
  console subsystem minimum (handles to a log), error-code mapping.
  *Acceptance:* census coverage for kernel32 = 100 % (implemented or W21
  stub), host and QEMU tests, Windows 98 INI parity cases.
- **f5-07 — `w32srv`, registry and `advapi32`** (Sol, high). Hives, commit
  and recovery, default keys, atoms, window directory and handle allocation,
  PROGMAN DDE, virtual restart with `WININIT.INI` and `RunOnce`.
  *Acceptance:* torn-write recovery in QEMU, restart of a killed `w32srv`
  without losing committed keys, registry API error codes.
- **f5-08 — Presenter and display amendments** (Sol, xhigh). Source formats
  RGB565, XRGB1555, 8-bit indexed with palettes, integer scaling and gamma
  LUT; delegated present lease with synchronous revocation; mode switching
  on behalf of a lease holder through the desktop; execution-abi.md and
  f1-acceptance amendments. *Acceptance:* pinned conversion digests per format
  and scale; revocation race test; T23 check by the lead of 640×480×8 and
  320×200×8 at 2×.
- **f5-09 — Desktop protocol v3 and desktop integration** (Sol, high).
  Multiple windows per channel, UTF-8 titles, styles, placement, cursors,
  capture, clip, warp, relative motion, full-screen lease handling and
  hot keys, Start-menu and desktop `.lnk` entries, Control Panel "Add/Remove
  Programs", the crash and restart dialogs. *Acceptance:* desktop host suite
  extended with pinned frames; native clients of v1/v2.1 unchanged.
- **f5-10 — `user32` and `gdi32`** (Sol, xhigh; the largest directive, MAY be
  split by the lead). Windows, classes, messages, timers, dialogs from
  resources, standard controls, menus, message boxes, clipboard, cursors and
  icons, painting; DCs, DIB engine for 1/4/8/16/24/32 bpp, DIB sections,
  bitmaps, pens, brushes, regions, `StretchBlt`, palettes, fonts with a
  rasteriser and metric-compatible faces (question Q10). *Acceptance:*
  reference-image tests, dialog layout tests in dialog units, the selected
  conformance tests recorded, the NSIS fixture's UI completes.
- **f5-11 — DirectDraw** (Sol, xhigh). "DirectDraw" and "Full-screen exclusive
  mode". *Acceptance:* fixture games (windowed and full-screen, 8/16/32 bpp,
  colour keys, GetDC, Alt+Tab ten times), Diablo shareware reaches its menu
  on QEMU.
- **f5-12 — Audio: `winmm`, DirectSound, MIDI, ACM, AVI** (Sol, high).
  *Acceptance:* sample-exact host mixer tests, QEMU WAV capture of a scripted
  sequence, cursor accuracy within one quantum, MIDI file through MCI.
- **f5-13 — Input: messages and DirectInput** (Sol, high). *Acceptance:*
  mapping tables for both layouts, buffered-data overflow semantics, focus
  loss, relative motion under exclusive access in QEMU.
- **f5-14 — Reused upper DLLs** (Sol, high). Pin the release and archive
  hash, import audit, PE build of the P4/P5 list, notices and source offer,
  patches recorded, `msvcrt` measurement and decision. *Acceptance:* T1
  licence and hash checks; each DLL loads in QEMU and passes its selected
  conformance tests or records the failures.
- **f5-15 — Installer flows and shell integration** (Sol, high). Everything
  in "Installers"; MAY: starting DOS programs from Win32 through the
  desktop's DOS window. *Acceptance:* the NSIS fixture and the ten acceptance
  installers complete on QEMU; virtual restart processes a fixture
  `WININIT.INI`.
- **f5-16 — Shims, error reporting and diagnostics** (Sol, high; Luna,
  medium, for the database text). *Acceptance:* matching tests, crash dialog
  and record for each exception class, stub records rate-limited.
- **f5-17 — Acceptance suite** (Sol, high). Workload manifest and download
  with digests, fixture disk and CD image builder, QEMU input player and
  screen-region checks selected by fw_cfg, per-title scripts for operators,
  records and `docs/validation/` template. *Acceptance:* one title end to end
  on QEMU under the runner's limits, the manifest reproducible.
- **f5-18 — Winsock and DirectPlay on F6** (Sol, high; after the F6 socket
  gate). *Acceptance:* `WSAAsyncSelect` and UDP broadcast fixtures; one LAN
  title between the two laptops when Q13 allows. Not part of the F5 gate.

Dependencies: f5-02 first; f5-03 → f5-04 → f5-05 → f5-06; f5-07, f5-08 and
f5-09 in parallel after f5-04; f5-10 after f5-06 and f5-09; f5-11 after
f5-08 and f5-10; f5-12 and f5-13 after f5-06 and f5-09; f5-14 after f5-05
(audit) and f5-10 (runtime); f5-15 after f5-07 and f5-14; f5-16 and f5-17
may start after f5-05.

## Open questions for the owner

- **Q1 — Numbering.** f5-01 is the Tiny C Compiler/CiukIDE directive of the
  previous scope. Keep f5-02–f5-18 as written, or renumber?
- **Q2 — Implementation option.** Approve option C (CiukiOS core plus the
  reused LGPL upper DLLs of one pinned upstream release, as described under
  "Implementation options"), or prefer A or B? Which
  licence for the CiukiOS-written core DLLs (MIT like the SDK, or
  LGPL-2.1-or-later like the reused DLLs)?
- **Q3 — Win16.** 16-bit setup stubs exist (the NFS II SE demo's
  self-extractor is Win16; InstallShield 3 setups are Win16). Add a Win16
  subsystem in F5, defer it to a later step, or exclude it?
- **Q4 — Reported identity.** Confirm Windows 98 SE as the default. Which
  DirectX version should the registry and `dsetup` report before F7: 7.0a
  (closest to what F5 provides; some 2001–2004 installers refuse to continue) or 8.1 (lets them
  install, but they find no Direct3D 8)?
- **Q5 — Framebuffer mapping.** May a later amendment map the framebuffer
  into a full-screen game under the revocable lease (faster, authentic
  `Lock` on the primary surface), or must games always present through the
  kernel copy?
- **Q6 — MIDI sound.** FM synthesis on the existing OPL3 model (small,
  period-authentic on laptops of the era) or a General MIDI wavetable bank
  (2–8 MiB of RAM, licence of the bank to choose)?
- **Q7 — "Playable" on hardware.** Thresholds for the gate, e.g. median
  ≥ 20 fps and 5th percentile ≥ 12 fps at the title's default resolution,
  at most one audio underrun per minute?
- **Q8 — CD audio.** Is Red Book audio playback (MCI `cdaudio`) required in
  F5? None of the ten titles needs it; many retail games of the era do.
- **Q9 — Local time.** Keep UTC for Win32 programs (consistent with the
  native and DOS sides), or introduce a configured time zone for all of
  CiukiOS?
- **Q10 — Fonts.** Approve open-licence metric-compatible faces (for
  example Liberation fonts, SIL OFL) and a CiukiOS bitmap face for
  "MS Sans Serif"/"System", rasterised by FreeType (FTL or GPLv2)?
- **Q11 — Retail titles.** Confirm that titles needing kernel-mode copy
  protection remain out of scope (N2), and that the gate uses only the ten
  freely distributed titles.
- **Q12 — RAM.** Is 128 MiB the only qualification size for F5, or must the
  64 MiB scope target of hardware-baseline.md also be measured?
- **Q13 — Win32 IPX.** Should F6 provide `AF_IPX` sockets for Win32 games
  over the same Ethernet bridge as the DOS VMs, for StarCraft, Diablo and Age
  of Empires LAN play?
- **Q14 — Acceptance set.** Approve the ten titles and the reserves, in
  particular moving Quake III Arena to the F7 gate (it requires OpenGL)?
- **Q15 — Locale.** English (United States) locale and code page 1252 with
  the desktop's US or Italian keyboard layout, or an Italian locale?

## Interfaces required from other contracts

- `execution-abi.md`: the `win32` personality flag, `CIUKI_SYS_W32` and its
  records, the GDT index 9 descriptor, per-process CR4 SSE policy, FXSAVE
  contexts, exception delivery, sections, endpoints and present leases
  (f5-03, f5-04, f5-08 amendments).
- `boot-memory.md`: the Win32 process layout as a third address-space kind,
  and measured budget values.
- `vfs-storage-contract.md`: lookup by 8.3 alias if missing, drive-path
  service for Win32 with share modes and locks, change hooks (MAY).
- `device-firmware-ownership.md`: no new device ownership; presenter lease
  semantics; any future retrace polling.
- `f4-audio-media-contract.md`: one stream per Win32 process within the
  eight-stream limit; no change to the mixer.
- `desktop.md`: protocol v3 and the desktop features of f5-09.
- `network-contract.md` (F6): renumbering of its proposed calls after
  75–77, and the Winsock and IPX questions.
- F7 contract: Direct3D 7/8 behind `ddraw`/`d3d8` and `opengl32` on Mesa.

## Decisions on the open questions (owner and lead, 2026-10-13)

- **Q1** Directive numbers stay f5-02 to f5-18 (f5-01 is the native toolchain).
- **Q2 (owner)** Option C approved: CiukiOS writes the core DLLs, the installer-facing DLLs are reused from one pinned Wine release. **Lead:** the CiukiOS-written Win32 DLLs are licensed LGPL-2.1-or-later, like the reused parts, so proprietary games may load them.
- **Q3 (owner)** Win16 is in scope for F5 ("let us include it and close the matter"): a directive for the 16-bit setup stubs and InstallShield 3 installers (WOW-style thunking on the V86/DPMI infrastructure of F3) joins the set as f5-19.
- **Q4 (lead)** The system reports Windows 98 SE 4.10.2222 A and DirectX 7.0a until F7; 8.1 is reported once Direct3D 8 exists.
- **Q5 (lead)** Games always present through the kernel copy with the display lease; a direct framebuffer mapping may be added by amendment after the 2D accelerator is qualified.
- **Q6 (owner: "the most faithful and best made")** General MIDI wavetable synthesis with an open-licence GM bank (FluidR3 GM, MIT, or GeneralUser GS with its licence recorded), resampled to the audio device; OPL3 FM remains the DOS VM path. The bank size counts against the image budget (a reduced bank for the 128 MiB machines is acceptable).
- **Q7 (lead)** "Playable" on hardware: the gate scene of each title averages at least 25 frames per second at the title's default resolution with no audio underrun over ten minutes, inputs reacting within one frame.
- **Q8 (lead)** CD audio (MCI cdaudio) is required in F5 after the core phases, since several gate titles use it.
- **Q9 (lead)** Time stays UTC in the kernel; a time-zone setting for all of CiukiOS (Control Panel Date & Time) is added with F5 and used by the Win32 time functions.
- **Q10 (lead)** Open-licence metric-compatible fonts (Liberation family) rendered with FreeType are approved for the Win32 GDI text path.
- **Q11 (lead)** Retail titles that need kernel-mode copy-protection drivers stay out of scope.
  Amended by the owner on 2026-12-08 14:55 (directive fx-safedisc): SafeDisc 2 is supported through the operating-system services the protection uses; it is never bypassed, cracked or patched (see N2). Path B (the Windows NT route) decided on 2026-12-08 21:30 (N2).
- **Q12 (lead)** Qualification at 128 MiB; the 64 MiB figure is measured and reported, not gated.
- **Q13 (owner)** Yes: F6 provides Win32 IPX sockets for the LAN play of StarCraft, Diablo and Age of Empires.
- **Q14 (lead)** The ten titles and the reserves are approved as listed; Quake III Arena and Tomb Raider move to the F7 gate.
- **Q15 (owner)** Bilingual: English (United States) is the default locale and UI language, Italian is offered as a selectable locale and keyboard layout; UI copy in the repository stays English.


## Codex cross-review of F5-00 (2026-10-14)

Reviewer: Codex. Date: 2026-10-14. Disposition: **changes required before the
implementation interfaces are frozen**. This is a review and proposed directive
plan, not a replacement for the owner's decisions or a runtime qualification.

Reviewed repository: `4bc615b50bbc6b9163087607513abc9f55b57da3`.
Reviewed contract: the original 1,545 lines of
[`win32-personality-contract.md`](../../docs/design/win32-personality-contract.md),
SHA-256 `701a95f7967d6ef704331a4bc266a86b294536705e4ed896d2af85f141bf5239`.
AGENTS.md was read. No code, build, QEMU, Windows experiment, game download,
commit or push was performed. Source-level comparisons do not establish binary
compatibility or performance.

### 1. Verdict and evidence rules

The approved architecture is a plausible *bounded compatibility personality*:
native i386 execution, private process address spaces, PE DLLs, additive kernel
mechanisms and integration with CiukiOS drivers. Its largest risk is semantic
completeness, especially USER/GDI, installer bootstrap, COM and multimedia.
The contract does not yet make G1–G3 demonstrable. It contains incompatible
requirements, leaves important integration interfaces unspecified, and asserts
that a largely new core fits the budget before measuring it.

Keep the owner-approved option C provisionally. Before committing to its core
ABI, complete an upstream dependency/build experiment and one installer-oriented
vertical slice. A full Wine port is a credible alternative, but neither a small
POSIX translation layer nor evidence of a fit at 128 MiB exists here.

The final section, “Decisions on the open questions”, supplies the current
decisions. References below use **original line numbers**, which remain stable
because this review is appended. Findings distinguish:

- **Contradiction:** two requirements cannot both hold, or a purported API
  behavior conflicts with an inspected primary reference.
- **Declared departure:** intentional Ciuki policy that limits compatibility;
  it must not be presented as Windows behavior.
- **Gap/risk:** behavior, dependency or evidence is absent; no source proves
  that a particular uninspected commercial executable uses it.

Modern Microsoft pages provide interface evidence; their minimum-supported-OS
rows are not a historical census. Wine source is primary evidence of Wine,
not proof of Windows 98 behavior. Period Microsoft publications take precedence
for 9x differences. Inferences and pending experiments are identified below.

#### Primary references inspected

The citations in findings link directly to the relevant publication or source.
The following records establish provenance and the limits of the research:

| Family | Inspected material and relevance |
| --- | --- |
| Microsoft PE/COFF | [PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format): image/section/directory structures. In particular, the certificate directory uses a file offset; zero-filled virtual tails differ from absent file bytes. |
| Windows 98 architecture | Microsoft [Windows 98 Resource Kit, chapter 28 overview](https://library.thedatadungeon.com/msdn-2000-04/rk98book/html/wrkc28_1.content.htm), an archival MSDN reproduction. It describes the protected-mode kernel/filesystem and backward compatibility. |
| VMM/VxD and DDK lineage | Microsoft Ruediger Asche's [What's New in Windows 95 for VxD Writers](https://techshelps.github.io/MSDN/TECHART/html/msdn_chicvxd.htm), revised for the shipping 95 DDK: System VM threads, DOS VMs, DPMI, VxD interfaces and DDK headers. Microsoft [Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/), an earlier DDK text, was consulted for lineage only. Neither is labelled a retrieved Windows 98 `OTHER.CHM`. |
| Contemporary Microsoft architecture explanation | Matt Pietrek, [Happy 10th Anniversary, Windows](https://learn.microsoft.com/en-us/archive/msdn-magazine/2000/july/under-the-hood-happy-10th-anniversary-windows): the VMM/VxD architecture persists into 98. |
| DirectX 7 SDK | Microsoft [DirectX 7 Programmer's Reference](https://library.thedatadungeon.com/directx7/), [publication identity](https://library.thedatadungeon.com/directx7/devdoc/live/directx/legal_7tbg.content.htm), [IDirectDraw7 reference](https://library.thedatadungeon.com/directx7/devdoc/live/directx/ddref_0khj.content.htm), [DirectDraw return values](https://library.thedatadungeon.com/directx7/devdoc/live/directx/ddref_6u9j.content.htm), [FPU precision](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imover_7410.content.htm), [DirectSound HAL/HEL](https://library.thedatadungeon.com/directx7/devdoc/live/directx/dsover_1opw.content.htm). Archival Microsoft content, not a third-party API implementation. Some individual pages were available only through indexed text; complete help-file coverage is not claimed. |
| Wine design and build | Upstream-authored [Wine Developer's Guide, chapters 7–13](https://fast-mirror.isrc.ac.cn/winehq/wine/docs/en/winedev-guide.html), archival mirror; the guide is historical. Check modern implementation separately: [wine-10.0 winebuild manual](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/tools/winebuild/winebuild.man.in), [ntdll build split](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/Makefile.in), [DirectDraw dependencies](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ddraw/Makefile.in), [DirectSound backend](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dsound/primary.c). |
| Wine upper DLLs | Inspected [wine-10.0 shell32 implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/shell32/shell32_main.c). Some 10.0 Makefiles were unavailable; accessible upstream [ole32](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/ole32/Makefile.in), [comctl32](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/comctl32/Makefile.in) and [shell32](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/shell32/Makefile.in) Makefiles are **master snapshots, not a pinned 10.0 dependency census**. |
| Chappell and Chen | Geoff Chappell's [TEB analysis](https://geoffchappell.com/studies/windows/km/ntoskrnl/inc/api/pebteb/teb/index.htm) is NT-focused; his [2000 explanation of VxD Win32 services](https://groups.google.com/g/microsoft.public.win32.programmer.kernel/c/uUjeWuA_fLk) discusses the DDK/undocumented interface boundary. Raymond Chen's articles cited below distinguish installer substitution and input-queue state. |
| Game and installer authors | id Software's original [Quake II Windows sources](https://github.com/id-Software/Quake-2/tree/master/win32); Valve's [Half-Life SDK repository](https://github.com/ValveSoftware/halflife) does not expose all original engine/platform behavior. [NSIS release history](https://nsis.sourceforge.io/Docs/AppendixF.html) and its [DirectSetup integration example](https://nsis.sourceforge.io/DirectX_Installation_for_Fixed_Media). |

Research limitation: the complete Windows 98/ME DDK help archive and every DX7
help topic were not retrievable in this environment. Do not claim they were
read. f5-02 must pin period SDK/DDK editions and extract the specific topics
needed for the unresolved 9x cases. This report uses accessible Microsoft DDK
material and period Microsoft publications, and does not substitute NTVDM
documentation for Win9x architecture.

#### Repository interfaces compared

| Interface | Observed boundary and consequence |
| --- | --- |
| [execution ABI](../../docs/design/execution-abi.md), [POSIX subset](../../docs/design/posix-subset.md) | Native ELF, private anonymous mappings, fixed native VA arenas, GS TLS, restricted signals, x87-only user policy. New Win32 services must coexist with these rules and use the existing resource/teardown accounting. |
| [desktop protocol](../../docs/desktop.md#protocol-version-1), [wire declarations](../../apps/desktop/protocol.h) | Negotiated v1/v2.1, one window per channel, 63-byte titles, 160-byte LAUNCH argument, 16 channels; shared surfaces use native mapping machinery. v3 needs a complete wire/lifecycle contract, not just a feature list. |
| [audio/media contract](../../docs/design/f4-audio-media-contract.md#native-audio-api-for-processes) | Eight independently opened native streams, source-frame counters plus separate output/fetched/transport positions; 256 *output* frames at 48 kHz are 5.333 ms. Optical scope explicitly excludes audio-CD playback/extraction. |
| [registry contract](../../docs/design/registry-contract.md) | Native roots under `/System/Registry`, bounded typed UTF-8 dialect, one writer per root, journaled recovery. It is explicitly not a Win32 registry compatibility API. The System audio preference is already authoritative. |
| [fonts contract](../../docs/design/fonts-contract.md) | Trusted Liberation TTFs under `/System/fonts`; immutable future Win32 view; stb rasterizer, no hinting, no arbitrary game fonts. FreeType replacement/extension needs an explicit backend and validation boundary. |
| [hardware baseline](../../docs/design/hardware-baseline.md), [test architecture](../../docs/design/test-architecture.md) | 128 MiB gate, 64 MiB scope target; CPU features vary across machines. Evidence belongs to the tested image hash; host tests do not qualify guest faults, timing or physical output. |

Bounded implementation reads corroborated those interfaces: `fpu.c` clears
OSFXSR/OSXMMEXCPT and switches lazy owners; `desc.c` has GS at slot 7 and LDT at
slot 8; `abi.h` assigns calls through 77; `surface_map` calls `ua_map_shared`;
`pic_pit.c` programs divisor 1193; audio `mixer_retire` increments consumed
source frames when they enter the mixer. None implements Win32 today.

### 2. Contradictions and required corrections

Severity: **P0** blocks an interface/scope freeze; **P1** is required before
the affected directive closes; **P2** needs an explicit policy/evidence repair.
The table is the full list of concrete contradictions found in this review;
additional omissions are listed separately in section 3.

| ID | Severity; contract location | Finding, citation and required disposition |
| --- | --- | --- |
| C01 | P0; N3/W24, lines 82–84, 269–271, 1087, 1199; final Q3, 1533 | Earlier MUSTs reject every NE executable while the owner includes Win16 installers and adds f5-19. Add an explicit precedence clause that suspends those refusal rules for the supported installer class; include f5-19 in the graph and gate. An NE stub is not the ordinary DOS stub in a PE header. [Chen on recognized 16-bit installers](https://devblogs.microsoft.com/oldnewthing/20131031-00/?p=2783%2F) also shows why substitution is a separate mechanism, not generic Win16 execution. |
| C02 | P0; scope, line 28; W2/W11; f5-07–09 | All kernel additions are said to apply only to `win32` processes, but native desktop and native `w32srv` must register endpoints, own/delegate/revoke leases and publish global state. Define an operation-by-operation authority table: Win32 clients versus trusted native server/desktop. Preserve native ABI behavior without making every new operation inaccessible to its owner. [Native desktop grants](../../docs/design/execution-abi.md#desktop-surfaces-input-and-channels). |
| C03 | P0; PE acceptance, lines 613–625 | Section overlap is both forbidden and required to load. Choose a tested compatibility class; do not use a universal acceptance sentence. The same paragraph silently zero-fills any beyond-EOF raw data, which needs a bounded exception, not blanket acceptance. Section virtual tails are a different case. [PE section data](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format). |
| C04 | P1; PE acceptance, line 617 | Requiring every directory address to be an RVA inside `SizeOfImage` rejects valid certificate tables: that entry is a **file offset**. Validate/ignore it as file metadata. [PE attribute certificate table](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format). |
| C05 | P1; VM operations, lines 506–509 | The reserve service permits only already aligned caller addresses. Public `VirtualAlloc` must round reserve addresses down to allocation granularity and commit addresses down to pages, covering the complete requested span. A strict internal service is fine only if the wrapper performs those calculations. [VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc). |
| C06 | P1; stack creation, lines 371–374 | Taking `CreateThread`'s size as the reserve while always using PE commit size is wrong for ordinary calls: the size denotes commit unless the reservation flag is supported/requested. Freeze the intended 98 behavior separately from later flags. [CreateThread parameter semantics](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createthread). |
| C07 | P1; exceptions, line 569 | The nonzero-divisor #DE path is assigned integer-overflow status. Wine's x86 dispatcher maps #DE to integer-divide-by-zero without decoding the divisor. Treat the draft mapping as unverified, test quotient overflow separately from `INTO`/#OF, and establish period Windows results before making it normative. [Wine 10.0 x86 dispatcher](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/signal_i386.c). This is a conflict with Wine, not a claimed new Win98 experiment. |
| C08 | P1; cross-process messages, lines 443–447 | Only three system messages receive marshalling. Windows marshals other system messages below `WM_USER`; unsupported pointer messages must fail by a declared allowlist, not send pointers into another address space. PROGMAN DDE also needs its own shared-data/atom protocol. [SendMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessagea). |
| C09 | P1; waits, lines 423–443 | “Handles plus queue” cannot inherit the 1–64-handle ordinary wait rule unchanged. Message waits allow **zero to 63 external handles** and distinguish new input from already observed input through `MWMO_INPUTAVAILABLE`. Add a separate validation/state contract. [MsgWaitForMultipleObjectsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjectsex). |
| C10 | P1; overlapped file rule, line 754 | “Set the event and queue the completion APC” conflates ordinary overlapped `ReadFile` with `ReadFileEx`. The latter ignores `OVERLAPPED.hEvent`, which can contain application data. Specify offset, status, event and APC behavior per API. Synchronous backing I/O can preserve those completion semantics. [ReadFileEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfileex). |
| C11 | P1; fullscreen loss, lines 903–907 | Losing every surface on deactivation is too broad. Explicit offscreen system-memory surfaces normally survive; primary/virtual-video surfaces may be lost even if backed by system RAM. Retain the logical allocation class. [Wine's tested loss predicate](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ddraw/ddraw_private.h). |
| C12 | P1; input, lines 1006–1008 | The text groups three APIs into two state models and puts `GetKeyboardState` on a global-state interpretation. `GetKeyState` and `GetKeyboardState` follow queue retrieval; `GetAsyncKeyState` observes current asynchronous state. Define all three explicitly, including toggles and focus resync. [Microsoft GetKeyboardState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeyboardstate), [Chen](https://devblogs.microsoft.com/oldnewthing/20041130-00/?p=37173). |
| C13 | P1; DirectInput, lines 1012–1017 | Unconditional acquisition loss on focus loss contradicts background nonexclusive access. Also do not accept every foreground/background × exclusive/nonexclusive combination: keyboard/mouse exclusive background is rejected. [Wine 10.0 device validation and acquisition](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dinput/device.c), [Microsoft's background keyboard example](https://library.thedatadungeon.com/directx81-vb/directx_vb/Input/VB_Tuts/Tut1/Step2SetKeyboardParameters.content.htm). |
| C14 | P1; DirectSound, lines 959–976 | All cooperative levels are accepted, but the only required mixer sources are secondary buffers. `DSSCL_WRITEPRIMARY` requires primary-buffer write behavior and suppresses secondary mixing, or an explicit compatible failure/fallback. [Microsoft primary-buffer rules](https://learn.microsoft.com/ja-jp/previous-versions/windows/desktop/ee419051%28v%3Dvs.85%29). |
| C15 | P1; audio timing, lines 962–964, 975 | A 256-frame quantum is not always 5.3 ms: the process default is 44,100 Hz (5.80 ms), or 22,050 Hz (11.61 ms). More seriously, consumed source frames are retired into the F4 mixer **ahead of device playback**. Track output timeline and transport lead before calling this a play cursor. [F4 cursor/latency distinction](../../docs/design/f4-audio-media-contract.md#native-audio-api-for-processes), [`mixer_retire`](../../src/kernel/audio/mixer.c). |
| C16 | P1; P8 fallback, lines 852–855 | `ChoosePixelFormat` belongs to GDI32, not an OpenGL32 export. Rejecting accelerated formats also leaves generic software OpenGL formats unspecified. Put pixel-format selection in GDI32; until F7, do not offer any format requiring unsupported rendering. Provide the audited imports/failure paths without promising universal automatic fallback. [Microsoft ChoosePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat). |
| C17 | P0; option C/P4, lines 845, 1309–1321, 1340–1346 | Reused upper DLLs are asserted to use only P1–P3 and a small helper set. Accessible upstream build files include `combase`, `rpcrt4`, `kernelbase`, `coml2`, delayed shell dependencies and other interfaces outside that set. The arbitrary “40 functions” trigger cannot prove a stable boundary. Audit direct, delayed, forwarded, runtime and build dependencies **before** f5-03/05 freeze. [Wine ole32](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/ole32/Makefile.in), [comctl32](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/comctl32/Makefile.in). Those are master observations; repeat against the pinned release. |
| C18 | P0; option comparison, lines 1278–1281 | All options are said to require the same kernel personality W5–W10. Wine puts much object/handle/synchronization management in user-space wineserver and uses Unix host services. It does not intrinsically require CiukiOS's Win32 object ledger in the kernel. Compare actual port requirements, not a forced common design. [Wine architecture guide](https://fast-mirror.isrc.ac.cn/winehq/wine/docs/en/winedev-guide.html), [modern ntdll Unix split](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/Makefile.in). |
| C19 | P0; interfaces list, lines 1510–1527; final Q8, 1538 | CD audio is mandatory in final Q8 while F4 optical explicitly excludes it; “no change to the mixer” does not supply TOC, audio transport or ISO track metadata. Add a reviewed optical/media amendment and a named dependency of f5-12. Ordinary ISO9660 images cannot represent Red Book tracks. [F4 optical boundary](../../docs/design/f4-audio-media-contract.md#atapi-and-iso-9660-read-only-mounts). |
| C20 | P1; Q8 prompt, line 1488; final Q8, 1538 | “None of the ten titles needs it” becomes “several gate titles use it” without new evidence. Record exact edition/media and music path in the census. Q8 remains binding regardless; do not invent observed CD music from a title name. The original game source demonstrates why a separate fixture is needed: [Quake II MCI CD path](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/cd_win.c). |
| C21 | P0; Q7, 1537 versus tiers/play criteria, 1225–1240, 1257 | Ten minutes of playback plus installation/start/focus/exit cannot fit a ten-minute total case timeout. Earlier play evidence is only three minutes, and N11 says performance is not itself a gate while Q7 makes it one. Specify separate install/play/focus runs, with >600 s required for a ten-minute play segment, or obtain a lead revision of the campaign rule. [Test architecture](../../docs/design/test-architecture.md), final Q7. Do not silently reduce the approved duration. |
| C22 | P1; final Q9/Q15, 1539/1545 versus lines 817–828, 764 | The normative API table remains permanently en-US and UTC although selectable Italian locale and configured timezone are approved. Add process/system/thread locale precedence and a Windows-local-time conversion rule while retaining UTC kernel time. Native F2 libc currently supports only C/POSIX locale and UTC. [POSIX exclusions](../../docs/design/posix-subset.md#supported-library-surface-and-exclusions), [native clocks](../../docs/design/execution-abi.md#memory-and-clocks). This must not silently change the native ABI. |
| C23 | P1; fonts Q10/f5-10 versus interfaces list | FreeType is approved, but the existing fonts contract is omitted from the amendments list. Define the GDI backend and the `/System/fonts` → `C:\\WINDOWS\\FONTS` view; retain native stb use unless separately changed. Installer `AddFontResource` cannot simply feed arbitrary files to trusted-only stb. [Fonts contract](../../docs/design/fonts-contract.md#rasteriser-decision), [FreeType license alternatives](https://freetype.org/license.html). |
| C24 | P0; original dependency paragraph, 1457–1461 | f5-05 needs the f5-14 audit, which starts after f5-05; f5-02's “complete” installed census may require later installation; f5-03 requires dispatcher fixtures from f5-05. f5-07 DDE/restart needs USER/shell work it precedes. f5-10's complete NSIS acceptance and f5-11's Diablo menu need later DLL/audio/input work. Split preparation, host acceptance and integrated acceptance as in section 4. These are internal dependency contradictions. |
| C25 | P1; namespace rules, line 726 | The requirement for exact uppercase 8.3 names and no long entries, if applied to the whole path table, contradicts `Program Files`, `Common Files`, `Start Menu` and the existing canonical `System` long spelling. Apply the uppercase rule only to the intended short components; keep approved native names intact. [Native namespace decision](../../docs/design/posix-subset.md#posix-paths-over-the-drive-vfs). |
| C26 | P1; spawn atomicity, lines 327–328; loader lines 655–679 | “No visible process on failure before first instruction” is insufficiently defined when the first instruction is the loader and imports/DllMain can fail later. Specify kernel-preparation failure versus loader failure after publication. Do not promise Windows-style initialization failure is synchronous with every `CreateProcess` return; use a ready/error handshake where Ciuki launch UI requires one. [Microsoft CreateThread remarks on process initialization](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createthread), [F2 atomic spawn](../../docs/design/execution-abi.md#processes-inheritance-and-teardown). |
| C27 | P1; paths, lines 715–718 | The shared sentence requires `GetLongPathName` to return the on-disk alias. It must return the **long** form; only `GetShortPathName` and `cAlternateFileName` return short aliases. Preserve the correct no-long-name fallback and buffer sizing. [Microsoft GetLongPathName](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getlongpathnamea). |

#### Declared departures and assertions that need qualification

These are not automatically reasons to reproduce Windows internals. They are
compatibility costs or unsupported feasibility assertions:

| ID | Location | Recommendation and evidence |
| --- | --- | --- |
| D01 | W4, memory layout | Private below-2-GiB layout is a valid policy. Call the TEB/shared-user-page design an NT/Wine-compatible *internal ABI with 98 API identity*, not authentic Win98 layout. A TEB offset source about NT does not establish the corresponding 9x structure. [Chappell](https://geoffchappell.com/studies/windows/km/ntoskrnl/inc/api/pebteb/teb/index.htm). |
| D02 | File mappings, lines 538–546 | Prohibiting writable views of one file in different processes is an explicit incompatibility, not Windows coherency. Add `FILE_MAP_COPY` and same-process multi-view behavior; prefer coherent file-backed sections if a selected installer needs them. [Microsoft MapViewOfFile](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-mapviewoffile). |
| D03 | W14, loader search, lines 685–700 | Protecting the builtin core is reasonable. Blanket overriding of *all* manifest DLLs, even explicit paths, is stronger than a historical KnownDLL rule and can suppress an installer/game's expected runtime version. Preserve core protection; use explicit non-core native/builtin precedence and conflict fixtures. [Microsoft historical KnownDLL KB](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/164/501.HTM), [current search factors](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-search-order). The stated EXE/current/system/Windows/PATH ordering itself is not rejected by this review. |
| D04 | W18 | PIT frequency is Ciuki policy, not a Win98 guarantee. Specify rollover-safe latching and pending-IRQ accounting; frequency 1,193,182 does not establish sub-ms resolution. Current divisor 1193 means scaling ticks by 1000 μs introduces drift. Do not reprogram or read ports from applications. [PIT implementation](../../src/kernel/arch/pic_pit.c), [native clocks](../../docs/design/execution-abi.md#memory-and-clocks). |
| D05 | DirectDraw caps/colour control, lines 944–953; diagnostics | A virtual display device may advertise operations it truly implements, but do not claim physical acceleration or memory residency. Unsupported capability bits must remain off; successful no-effect colour/3D controls need an explicit approximation policy and diagnostic. Hardware/HEL distinction is observable. [DX7 return values](https://library.thedatadungeon.com/directx7/devdoc/live/directx/ddref_6u9j.content.htm). |
| D06 | DirectX setup and Q4 | Reporting 7.0a is an approved installation-identity policy, not full DirectX 7 conformance: D3D and DirectMusic are absent. “Every DXSETUP succeeds” exceeds it when a package requests a later runtime. Define supported package/version behavior; do not manufacture requested capabilities. [DirectSetup return values](https://library.thedatadungeon.com/directx81-c/directx_cpp/Setup/Reference/RetVal.content.htm), [NSIS DirectSetup usage](https://nsis.sourceforge.io/DirectX_Installation_for_Fixed_Media). |
| D07 | Memory targets, option C reason 1 | “It fits” is not measured. A 10,000-record queue × 32 threads alone can exceed 4 MiB at 28 bytes/record, before allocator/APC/send payload costs. A 4-MiB text hive × two is not a ≤3-MiB resident guarantee. Charge sparse queue growth, COW credits, stacks, decoded registry, synth samples and surface conversions explicitly. [Existing admission limits](../../docs/design/execution-abi.md#processes-inheritance-and-teardown); arithmetic here is a review calculation. |
| D08 | G2, TLS limit, console, mappings, stubs | Sixty-four TLS slots, console handles reduced to a log, absent MSI/DirectMusic, synchronous file completion, mapping restrictions and 3D/network deferrals delimit a subset. API import coverage “implemented or stub” is not G1–G3 success. Required paths need functioning semantics; optional unsupported paths need demonstrated fallback. |

The recursive 9x `RegDeleteKey` choice is **not** flagged as an NT-style bug:
the [period Microsoft documentation](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/regapi_1po9.htm)
documents deletion of descendants on Windows 95. Likewise guards, later static
TLS support and a private address space can be deliberate supersets. The review
does not require VxDs, a shared System VM or Win16Mutex for ordinary PE32 games.

### 3. What G1–G3 still need

The following extends specified partial behavior; it does not pretend the
contract omitted DirectDraw, registry, MCI or installers altogether.

#### 3.1 Scope, executable ABI and runtime discovery

**M01 — A compatibility matrix rather than an era-wide promise.** The approved
ten titles are all dated 1997–1999. They provide no actual 1996 or 2000–2004
installer/game coverage, no approved Quake II gate and no identified InstallShield
3 or Win16 fixture. Keep them, but record for each exact version: original setup
entry point, bootstrap/child engines, PE/NE/DOS architecture, codecs/runtimes,
disc requirements, renderer, audio/input paths and expected exclusions. Propose
additional period coverage to the lead/owner rather than replacing approved
titles. A later PE build that calls DirectInput8 proves one ABI, not a 2004
original installer. NSIS 2 is period-relevant at the end of the range; pin an
appropriate release rather than current NSIS 3. [NSIS's release history](https://nsis.sourceforge.io/Docs/AppendixF.html).

**M02 — Calling conventions and public layouts.** Specify i386 `stdcall`,
`cdecl`/varargs (`wsprintf`), `thiscall`/compiler runtime adapters where imported,
COM vtables, export names/ordinals and data exports. Fix structure packing,
BOOL/HRESULT/HANDLE widths, UTF-16 `WCHAR`, 32-bit `long`, 64-bit return handling,
stack alignment and callback conventions. Preserve nonvolatile registers and
DF rules. Compile with an i386 toolchain: a Linux x86_64 struct test is not an
ABI test. [winebuild spec syntax](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/tools/winebuild/winebuild.man.in)
illustrates why `.def` names alone are insufficient.

**M03 — Loader details and dynamic API census.** Include image-vs-DLL flags,
headers actually mapped, `VirtualSize == 0`, low alignment, page-shared section
protections, bound-IAT-without-name-table policy, forwarder cycles, TLS callback
termination and alignment, DLL reference dependencies, detach during failed
initialization and thread startup/shutdown ordering. Resources need language,
named/ordinal lookup and DATAFILE loads. Packers need self-modifying executable
memory and relocation-correct entry points; *not all packers satisfy G2's
documented-API condition*. Parse static/delayed imports and scan manifests, then
augment with `LoadLibrary`/`GetProcAddress`/COM/codec activity during installation
and play. Missing import names can block before an optional branch is reached.
The contract's source listing is not an import manifest. Section-specific bounds
must protect every walker, string and relocation write.

**M04 — Exceptions, TLS and kernel boundary completion.** Define x86 PEB/process
parameters and loader lists expected by the reused core boundary; specify SEH
registration, nested exceptions, collided/target unwind, noncontinuable status,
`setjmp`/`longjmp` and language-runtime handlers, #OF/#BR, breakpoint record vs
resume EIP, and exception dispatch on stack exhaustion. Keep an emergency
per-thread delivery strategy if recovery from stack overflow is promised.
Saving only a fiber's control word must be a deliberate documented scope;
define full processor-state requirements for later fiber variants. Establish
the actual 98 SSE enablement and initial x87 state from period sources or a
lead-owned experiment. CPU feature support must be dynamic (Pentium II/E500
versus Pentium III); bundled DLLs must not acquire an unconditional SSE2 floor.
CR4, FPU images, FS reload, DPMI LDT and native signal contexts must coexist.
[Intel FXSAVE/FXRSTOR requirements](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf).

#### 3.2 Installers, shell and file namespace

**M05 — Installer engines are complete flows.** An “InstallShield” string is
not engine/version evidence. Separate IS3's 16-bit engine, IS5's possible
16-bit launcher/32-bit engine, Wise variants, NSIS plugins/compressors,
IExpress INF/CAB and vendor setup. Catalog setup data, unpacking helpers,
custom DLL entry points, temporary children and uninstaller versions. Define
WinExec/ShellExecute/CreateProcess dispatch for NE/DOS/PE, command quoting and
working directory, process waits, named mutex/atom/DDE rendezvous, and cleanup
after cancellation. COM initialization/apartments, class factories,
`DllRegisterServer`/`DllUnregisterServer`, type libraries, RPC/in-process
marshalling dependencies and utility entry points (`rundll32`, `regsvr32`) need
a measured decision. No requirement for a general SCM follows from one setup
helper named “service”. A legacy out-of-process installer helper, if measured,
cannot be covered by the in-process-COM promise alone.

**M06 — Win16 is more than DPMI.** f5-19 needs its own reviewed contract before
the core ABI freezes. Specify NE segments/relocations/import ordinals, selectors
and far pointers, local/global heaps, Win16 KERNEL/USER/GDI APIs used by setup,
cooperative tasks, thunked callbacks, DOS/file bridges, PE-child handoff and
owner-death cleanup. DPMI supplies processor/memory mechanisms, not a Windows
API implementation. Keep DOS V86 execution, Win16 protected execution, and NT
WOW/NTVDM terminology distinct. [Microsoft's DDK architecture discussion](https://techshelps.github.io/MSDN/TECHART/html/msdn_chicvxd.htm),
[existing DPMI boundary](../../docs/design/dos-dpmi-contract.md).
Recognized-stub substitution can be investigated as a named compatibility
mechanism, but cannot be presented as general Win16 support or used to silently
drop IS3 after Q3.

**M07 — Bundled DirectX redistributables.** Support the actual original path:
setup loads DSETUP by name **or full path**, checks component/version resources,
registers callbacks, passes setup/test/driver flags, or spawns DXSETUP with a
command line. Define exact DWORD registry values, setup version/revision values,
callbacks, “already present” outcome, refusal of unsupported package demands and
virtual restart. Keep native drivers and core DLLs protected. Identify whether
the launcher itself is NE. Exercise at least one actual DX3/5/6/7-era bundle
from a licensed demo plus a generated facade fixture. [NSIS DirectSetup example](https://nsis.sourceforge.io/DirectX_Installation_for_Fixed_Media)
demonstrates why a single success-return export is not a flow test.

**M08 — Per-drive paths and process parameters.** Specify `C:relative`,
`\\rooted`, current-directory-per-drive and `=C:` environment entries, environment
inheritance, ANSI/UTF-16 conversions, DOS reserved device names (`NUL`, `CON`,
`COM1`, etc.), path-length counting and invalid/trailing-name errors. Win32
normalization belongs above the unchanged POSIX parser. `GetTempPath` needs
environment precedence, existence/access handling and a stable trailing slash;
temporary filenames need collision-safe creation. Version, file attributes,
creation dispositions, delete-on-close and existing opens must match the
sharing/lock matrix. Add errors for full disk, read-only CD and media removal.
[Microsoft per-drive path semantics](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file).

**M09 — INI and registry are observable services.** INI lookup without a full
path searches the Windows directory; handle NULL section/key enumeration,
double-NUL truncation, defaults, delete/flush operations, encodings and
cross-process visibility. [GetPrivateProfileString](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestringa).
Win32 registry needs case-insensitive names, default/empty values, exact
ANSI/W string byte counts, enum buffer sizing, zero-length/binary values,
DWORD unsigned round-trip, deleted-key handle lifetime, errors and commit
failure propagation. Separate the native roots from HKLM/HKCU explicitly;
if storage/parser code is reused, its current 16-level/4096-byte/native-type
limits cannot implement the promised Windows view unchanged. No dual writer
may edit either service's files. Give Control Panel an authorized RPC view of
Win32 hives and preserve native System audio ownership.

**M10 — Shell integration preserves installation state.** `.lnk` must retain
target, arguments, working directory, icon/index and show state. Specify the
MS-SHLLINK subset or a compatible binary writer, and how the native desktop
reads it; arbitrary launch strings exceed the existing 160-byte protocol
argument. Start-menu/desktop discovery must refresh and validate stale links.
PROGMAN DDE needs actual conversations, shared data and acknowledgment, not only
verb parsing. App Paths differs from `CreateProcess` search. Handle uninstall
quoting, self-deletion, registry SharedDLLs, INF callbacks and files in use.
`WININIT.INI` rename processing needs correct source/destination/`NUL` handling,
an idempotent recovery record, and crash tests across each step. Include
WM_QUERYENDSESSION/WM_ENDSESSION veto/force behavior and regular boot as well as
virtual reboot processing of RunOnce. Do not treat persistent Run entries as
RunOnce. Clarify whether native reboot waits for `w32srv` to flush.

#### 3.3 Display, messages and input

**M11 — Complete USER/GDI behavior and protocol v3.** Freeze byte layouts,
version negotiation, window IDs/generations, ownership, surface transfers,
geometry/resize acknowledgments, mode generations, queue pressure and all
server-disconnect paths. Native v1/v2.1 clients must stay valid. Specify at
least message ordering/filtering, `GetMessage`/`PeekMessage`/TranslateMessage,
WM_QUIT, sent-message reentrancy/timeout, modal loops, window-class/subclass
lifetime, window/owner z-order, focus versus activation, nonclient messages,
screen/client coordinates, timers, clipboard and DDE. Painting needs regions,
ROP2/ROP3, palette realization, DIB orientation/stride, SaveDC/RestoreDC and
selected-object lifetime. Installer dialogs require DIALOG/DIALOGEX resources,
dialog units, tab/default buttons and metrics for MS Sans Serif/System/Tahoma,
not just aliases for Arial/Times/Courier. General arbitrary game fonts must use
the validated GDI backend. [Repository fonts and F5 alias boundary](../../docs/design/fonts-contract.md#fonts-and-f5-aliases).

**M12 — Exclusive mode and primary-surface visibility.** The lease design is
useful, but add a transaction/state machine: requested/active/revoking/revoked,
one owner, request tokens/generations, pending-present cancellation, failure
rollback, mode negotiation and desktop death. Regrant must precede eligible
restoration and repaint. Keep *logical* game dimensions/depth distinct from
physical mode/scaled framebuffer; make GDI GetDeviceCaps/GetSystemMetrics,
mouse coordinate conversion, cursor clipping, hit-testing and DirectDraw
GetDisplayMode consistent. Preserve offscreen system-memory surfaces across
focus loss. Define what triggers presenting a primary surface after
`Unlock`, `ReleaseDC` and palette changes **without Flip or Blt**; a locked
surface can be updated directly for long periods. A dirty snapshot/refresher
or another declared mechanism is necessary. Define GetFlipStatus/GetBltStatus,
non-WAIT failure, busy/locked surfaces, clipping, ROP support, full COM versions
and size negotiation, video-memory exhaustion and flipping identity. Suspend
the game on loss only where API semantics require it. Software 60-Hz pacing
is a reported approximation, not a real scanout position.

A fullscreen game may still use GDI/windows for menus. Stopping composition
unconditionally does not make those windows visible: specify the same-process
popup/DC path and system-modal revocation. Wine's own code records this
interaction and references the DX7 `fswindow` sample. [Wine 10.0 frontbuffer/GDI implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ddraw/surface.c).

**M13 — DirectInput and ordinary mouse APIs.** Keep set-1 motion provenance,
but add button/wheel delivery (F1 already exports WHEEL), E0/E1/Pause/PrintScreen,
left/right modifiers, repeat/toggle/dead-key/AltGr behavior, TranslateMessage
duplication prevention and layout switching. DIK is positional, VK/character
mapping is layout-dependent. DirectInput needs every required interface/version,
struct size and A/W variant, custom DIDATAFORMAT object offsets, properties,
peek/read buffered events, timestamps/sequences, event notifications and
overflow/reacquisition behavior. Test background nonexclusive access and
foreground exclusive loss independently. Normal `GetCursorPos`/`SetCursorPos`
recentring and SystemParametersInfo mouse behavior are required alongside
DirectInput: [Quake II's ordinary mouse path](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/in_win.c)
uses capture, clipping, cursor visibility and absolute recentering.

#### 3.4 Audio, media and disc checks

**M14 — Audio completion and cursor semantics.** Define the consumed/output/
audible model and source-rate conversion; include the write cursor's safe
distance, underruns, wrap, looping, stopped-buffer position, frequency changes,
duplicate shared storage versus independent playback, reset generations and
buffer-loss/Restore. Specify all waveOut callback modes, prepared-header
lifetime, WHDR_DONE, completion order, WAVE_FORMAT_QUERY, position formats,
pause/reset/drain and per-process allocation failures. DirectSound versions,
caps, format negotiation, priority/primary writes, 3D approximation and effects
refusal must match the reported interfaces. [Microsoft play/write cursor distinction](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418062%28v%3Dvs.85%29).

MCI needs both command-string and command-ID APIs, device/alias handling,
WAIT/NOTIFY, success/aborted/superseded/failure notifications, seek/time formats,
status/stop/pause/resume, cleanup and concurrency. ACM/VfW need codec
discovery/registration/driver messaging and lifetime, not only decoder routines.
Game-bundled Smacker/Bink/Miles DLLs must be measured rather than replaced with
an assumed AVI codec list. Win32 user-mode codec modules must be distinguished
from forbidden kernel drivers despite `.drv`/`.acm` suffixes. MIDI requires a
synth implementation, bank provenance, program/percussion mapping, controllers,
tempo/long messages/volume, CPU cost and sample-cache budget.

**M15 — CD-ROM checks and Red Book transport.** Data-disc checks require
consistent drive letters/types, volume labels/serials, files on CD, media-change
generations, error modes and multi-disc replacement. Provide bounded read-only
volume/TOC/device enquiries only if census requires them; blanket refusal of
all `DeviceIoControl` requests cannot cover a benign CD information enquiry.
Keep protection-driver refusal and no hardware passthrough unchanged. Do not
classify every CD-presence check as DRM.

ISO mount covers a data filesystem, not audio tracks. A CD-audio amendment
must choose physical PLAY AUDIO plus qualified analog routing, or READ CD
digital extraction mixed through `/dev/audio`; qualify drive support and
fallback. The digital path also needs TOC/subchannel position, media errors,
ownership of the ATA channel and bounded buffering. A mixed-mode image needs a
track-aware representation (for example cue/bin support), with licensed
fixtures. MCI `cdaudio` must preserve track numbering/data tracks/TMSF,
notifications and door/media operations. An ISO-only fixture cannot verify it.
Generate a data+audio test disc from project-authored PCM; real game audio stays
private. [Quake II's CD control/status/notification usage](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/cd_win.c)
is concrete source evidence of this class.

**M16 — Offline network bootstrap before F6.** f5-18 is correctly deferred,
but F5 itself still needs loader-complete `wsock32`/`ws2_32`/DirectPlay exports
that installers/games statically import, plus correct no-network failures on
optional single-player paths. Define this as f5-06/f5-14 work and measure the
imports. “DirectPlay enumerates none” requires COM class creation/enum semantics,
not just an absent DLL. F6 must later preserve Winsock readiness, error,
blocking and window-message behavior; IPX sockets and DOS virtual NE2000/IPX
must share wire semantics rather than merely a drive-style namespace.

#### 3.5 The five requested game families

This table is a **workload checklist**, not an invented exact import census.
Closed-engine claims in the contract must be checked on the exact demo binary;
open-source engine observations need separate binary confirmation.

| Family | Paths to verify and the contract changes they motivate | Evidence status |
| --- | --- | --- |
| Half-Life 1 / Uplink | Wise bootstrap and child DLLs; dynamic renderer/sound modules; default renderer selection without manual launch flags; DirectDraw palette/DC/primary updates in software mode; DirectSound streaming and waveOut fallback; cursor capture/warp and optional DirectInput; Winsock startup that permits single-player; config/save paths and in-game video. | Uplink is an approved original binary but not executed here. [Valve's SDK](https://github.com/ValveSoftware/halflife) is primary game-code evidence, **not** the complete original engine/import source. |
| Quake II | Software renderer module loading, USER/GDI window/fullscreen paths, `LoadLibrary`/`GetProcAddress`; DirectSound secondary *and writable primary* paths, caps and waveOut prepared buffers; cursor recenter/capture/clip, SystemParametersInfo; MCI CD TMSF/status/notify; optional Winsock. | [id audio source](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/snd_win.c), [mouse source](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/in_win.c), [CD source](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/cd_win.c), [renderer DLL loading](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/vid_dll.c). Source release is primary; it is not proof for every retail/demo revision. Add a original-demo qualification proposal; do not confuse Quake II with the Quake III F7 reserve. |
| StarCraft | Exact shareware setup/CD-content provenance; Storm and bundled video DLL imports; 640×480 palette modes, clipping and primary buffer update paths; streamed sound/codec queries; CD-file and registry install-path checks; save/config files, optional network initialization and IPX later. | Approved contract workload hypothesis, pending static/dynamic census and media inspection. No inference from modern remaster or open reimplementation qualifies the original engine. |
| Age of Empires | IExpress/ADVPACK CAB+INF chain; bundled DXSETUP behavior; shell/DDE shortcuts and registry installation paths; DirectDraw palettes, surface/DC semantics, sound and music-device selection; original media checks and later DirectPlay/IPX. | Approved trial needs a census. The claim “MIDI music” needs edition/file/API evidence; final Q8's CD-audio decision does not resolve which trial assets use it. |
| Diablo | Original shareware setup and drive/media checks; Storm/game/video runtime imports and dynamic calls; 8-bit primary/flip/palette/clipper behavior; DirectSound buffers and decoder paths; registry/save paths; optional network bootstrap and later IPX. | Approved original shareware workload; no binary execution or verified API counts here. Diablo menu acceptance for f5-11 must wait for the required audio/input/runtime paths. |

The census must follow original installers and installed child executables,
including uninstallers and codecs. Host extraction is for **review and fixture
discovery**; a host-extracted game that launches without its original setup is
not G1 acceptance. Record why an exclusion applies to each exact retail edition.

### 4. Ordered directives f5-02–f5-18 and Linux host tests

#### 4.1 Preparation and acceptance separation

Keep the approved numbers. Letters below denote **handoff milestones inside a
directive**, not new directive numbers or build variants.

1. Dispose of this review and cross-review the ABI, desktop-v3, optical/CD,
   Win16 and fonts/registry amendments before their implementation. Assign
   syscall numbers globally.
2. f5-02A prepares tools/fixtures and a provisional census. f5-14A performs
   the Wine dependency/build audit immediately afterward, **before** core ABI
   freeze. f5-16A diagnostics and f5-17A workload/evidence design can overlap.
3. Implement f5-03 → f5-04 → f5-05 → f5-06. Kernel mechanism host acceptance
   precedes integrated PE acceptance. Later guest checks are recorded as
   pending, not waived or falsely passed.
4. Develop f5-07A registry/server, f5-08 presentation, f5-09 desktop and
   f5-12A audio foundation on their frozen interfaces. f5-10 supplies USER/GDI.
5. f5-11 DirectDraw, f5-13 input, f5-14B upper DLLs and f5-14C codecs can
   then overlap. f5-12B completes callbacks/MCI/media/CD. f5-19 implements
   the approved Win16 installer scope before installer closure.
6. f5-15A assembles shell/installer flows; f5-07B implements DDE/restart
   orchestration on working USER/shell interfaces; f5-15B closes original
   installer acceptance. f5-16B closes diagnostics, f5-17B closes game
   acceptance and f5-02B publishes final static+dynamic coverage.
7. f5-18 follows F6's qualified socket/IPX interfaces. F5 has an earlier
   loader-complete no-network facade so offline games do not wait for F6.

#### 4.2 Deliverables and host-test strategy per directive

T0 means production portable logic compiled as Linux ELF with injected service
adapters. Independent models/reference calculations test that logic; tests of
a separate reimplementation alone do not qualify it. Use i386 layout checks,
sanitizers where suitable, deterministic schedules and allocation/I/O failure
injection. Privileged instructions and original PE execution are lead-owned
guest/hardware evidence.

| Directive / milestones | Required predecessor handoffs and deliverable | Linux host strategy |
| --- | --- | --- |
| **f5-02A/B: tools, PE fixtures, census** | First. A pins i386 clang/lld, llvm-dlltool/resource tools and MinGW-w64 headers/CRT; builds self-authored fixtures and provisional census. B finalizes opaque child/dynamic imports after original installation/play. | Two reproducible fixture builds; independent llvm-readobj/objdump versus production parser. Negative mutations/fuzz corpus for truncation, alignment, image/section bounds, TLS, certificates, imports/ordinals/forwarders. Compile packing/callback convention tests for i386. Preserve independently derived expected outcomes. |
| **f5-03: personality, VM, faults** | 02A + 14A + reviewed amendments including f5-19 kernel needs. Freeze records, personality/authority dispatch, VA, FS, feature gating, faults/continue and PIT counter. | Production record/authority validation; reserve rounding, region accounting/guard growth/OOM rollback; descriptor encoding; i386 context/MXCSR sanitizer checks. Mock lazy-owner Win32/native/DPMI transitions including stale owners/termination; PIT latch/rollover/pending IRQ. FS/CR4/instruction faults remain unproved by T0. |
| **f5-04: objects, sections, endpoints** | 03. Generational handles/objects, inheritance, atomic waits/APCs, suspension, sections/COW/coherent views, service endpoints and charges. | Deterministic interleavings of enqueue/reset/timeout/close/death; lowest-index wait-any, all-or-none acquisition, abandonment/recursion and quota failures. APC order and pinned-buffer lifetime. Shared/private page identity, dirty-view flush failure, duplicate/inherit cleanup and ledger return. Charge sparse queue growth and COW backing credits. |
| **f5-05: loader/NTDLL** | 03 + 04 + 14A. PEB/TEB/process records, imports/exports/resources/TLS/order/unload, heaps/SEH and audited private exports. | Production parser/resolver/relocator against 02A corpus in mock VA/file store; no-reloc collisions, cyclic imports/forwarders, bound IAT, explicit path/builtin policies, all-thread TLS callback traces, DllMain failure rollback and heap failures. i386 calling-convention disassembly; SEH/unwind state-machine tests. Integrated PE fixtures follow later. |
| **f5-06: kernel32 and offline facade** | 05 + 04. File/drive paths, process/thread/memory/wait/fiber/TLS/time/profile/console APIs; census-sized Winsock offline exports. | Wrappers verify exact return/last-error/unchanged-output conventions and copied records. Production VFS harness checks share/locks/alias/wildcard/delete matrices; per-drive cwd/environment/quoted command dispatch to PE/NE/DOS. INI bytes and Windows-reference cases, time/filetime overflow/zone conversion, thread/TLS/fiber lifecycle and optional offline failure paths. |
| **f5-07A/B: server, registry, advapi** | A: 04 + 05 + 06 for PE facade (native parser work can start earlier). B: 09 + 10 + 15A for actual DDE/end-session/restart. Separate native registry ownership and Win32 RPC. | Typed/case/default/enum/buffer/delete-handle semantics; fault every slot-write/fsync/commit stage and validate committed recovery state. Server death/reconnect, generational HWND/atoms and concurrent client updates. Restart interruptions at rename/delete/RunOnce steps, quoted commands and idempotent recovery. Host fsync mocks do not qualify FAT power-loss durability. |
| **f5-08: presenter/display** | 03 + 04 capability interfaces and existing display service. Formats/palettes/scaling, lease tokens/generations/revocation, mode rollback. | Production conversion versus independent patterned-image calculations at all depths/scales/pitches, canaries, clipping/negative rectangles/gamma/palette. Revocation versus pin/copy/exit/stale token schedules; failure rollback and native authority regressions. Real VBE/accelerator cost stays lead-owned. |
| **f5-09: desktop v3** | 04 + 08 interface handoff. Wire schema, windows/generations, surfaces/resize, logical/physical coordinates, focus/cursor/leases, bounded shell launch records. | Extend existing desktop harness with malformed packets/attachments/UTF-8/backpressure, v1/v2.1 regression, multiple windows/ownership/z-order/resize and client death. Lease/focus/disconnect/modal races, scale/clip/warp hit-tests, `.lnk` decoding and uninstall quoting. Preserve Ciuki portrait/Tango/English UI. |
| **f5-10: USER/GDI/fonts** | 05 + 06 + 07A + 09 + reviewed GDI fonts boundary. Split reviewed handoffs for message/window core, drawing, dialogs/controls/fonts inside the number. | Production message traces for nested sends, modal loops, filters/new-input/timer/paint, cross-process pointer allowlist. Independent DIB/ROP/region/palette/reference frames and object lifetime tests. Compiled DIALOG/DIALOGEX resources, font metrics/dialog units/tab/default-button behavior, validated font parser bounds. UI-only installer fixture here; complete NSIS flow in 15. |
| **f5-11: DirectDraw** | 06 + 08 + 09 + 10. Required COM generations/descriptors, primary visibility, flips/blits/DC/palette, caps/logical modes and selective loss. Demo menu additionally needs audio/input/upper runtime/install. | Independent blit/colour-key/stretch/ROP checksums, pitch/lock/overlap/canary tests, old structure sizes/refcounts, window clipping and busy/non-WAIT states, memory exhaustion. Alt+Tab/regrant/Restore state machine retains explicit offscreen system-memory assets. Primary Unlock/ReleaseDC/palette-only changes become visible without Flip. Guest demo evidence is pending. |
| **f5-12A/B: audio, MIDI, MCI, media** | A: 04 + 06 + F4 adapter; mixer/primary/cursors/wave/MIDI backend contracts. B: 10 + 14C + reviewed CD-media backend; callbacks/codecs/AVI/MCI/cdaudio. | Exact production PCM from authored sources across split batches/rates/volume/pan/frequency/wrap/duplicates/stop/reset. Source/output/transport cursor model at 22.05/44.1/48 kHz; event/header callback order and quotas. MIDI program/controllers/tempo/long-message and bounded sample-cache tests. MCI command/time/notify/cancel traces; malformed codec frames. Mock TOC/media-change/track-aware image/packet errors with project-authored CD audio; no device access. |
| **f5-13: Win32 input/DirectInput** | 06 + 09 + 10; agree input schema with 09 early. All device/interface versions, custom formats and cooperative states. | Set-1→DIK/VK/lParam tables for both layouts, modifiers/dead keys/repeats/Pause/PrintScreen/wheel. Object offsets/properties/size checks; timestamp/sequence/peek/overflow/event buffering. Foreground-exclusive and background-nonexclusive acquire/loss/resync traces. Raw mouse deltas independent of cursor warps. |
| **f5-14A/B/C: Wine reuse** | A after 02A **before core freeze**: pin/build/full dependency audit. B after 05 + 06 + 07A + 10: upper UI/shell/COM. C after 12A + audited core: codecs/driver boundary. | A: inspect actual PE direct/delay imports, `.spec` forwards/ordinals, runtime loads/private exports/CRT/build tools/CPU floor; size map, license/source/patch manifest. B/C: convention/link/boundary fixtures and portable codec tests. Selected Wine PE tests under Linux Wine give a reference baseline only. Unmodified Ciuki `int 0x80` DLLs cannot simply execute there. Actual DLL loads/conformance on Ciuki are guest gates. |
| **f5-15A/B: original installers/shell** | A: 07A + 09 + 10 + 14B assembles child launch/shortcuts/uninstall/DirectSetup/restart requests. B: 07B + 11 + 12B + 13 + 14C + 19 closes actual original flows. | Authored period-NSIS/CAB-INF/link/DDE/restart fixtures with independent expected file/registry/link manifests after install/cancel/restart/uninstall. Short paths/spaces/full disk/RO media/self-delete. Lawful host extraction and reference Wine runs assist discovery; neither proves original installer completion on CiukiOS. |
| **f5-16A/B: shims/diagnostics** | A after 02A for schema/error taxonomy/identity; B after 05 + 06 + 09 plus implemented paths. | Match/version/precedence/hash-conflict cases, API-specific BOOL/HRESULT/MMRESULT/LSTATUS failure conventions, bounded/redacted/rate-limited logs and safe malformed-stack formatting. Loader/crash/no-server dialogs through desktop harness; refused MSI/driver/unsupported-runtime paths. Required install/play stubs are failures. |
| **f5-17A/B: workloads/acceptance** | A after 02A for provenance/scripts/evidence design. B after 15B + 16B and relevant APIs; drives final 02B census and lead gate. | Host manifest/digest/license classification; deterministic media metadata, verdict/timeout/input/screen-check logic tested with canned logs/frames. Distinguish guest icount/host time and repeated presents versus real game progress. Segment install/play/focus records tied to one image hash/edition/scene. Small local downloader fixtures; no payload in canonical image. |
| **f5-18: Winsock/DirectPlay** | 04 + 06 + 10 + F6 qualified IPv4/IPX + 14B COM boundary. Early F5 offline facade is separate. | Production socket adapter with mocked readiness/partial I/O/select deadlines/nonblocking errors, WSAAsyncSelect/WSAEventSelect rearm/close races, network byte order and legacy sockaddr_ipx layouts. Authored TCP/UDP/IPX packets and Linux-local reference endpoints where harness permits. DirectPlay provider/session/lobby/no-network fixtures. Physical LAN is lead-owned. |

**f5-19**, already added by Q3: its reviewed contract precedes 03's interface
freeze; implementation follows 03/04/05/06 + 10's USER/GDI bridge. T0 tests
exercise production NE parser/relocator, selector/far-pointer bounds,
heap/resource/thunk/callback records and PE-child handoff. Use self-authored
Open Watcom 16-bit fixtures and an identified original licensed IS3/IS5 flow.
A host NE-parser pass cannot qualify 16-bit execution. This review invents no
new directive number and does not drop the owner's Win16 requirement.

#### 4.3 Dependency graph and parallel work

Edges are required handoffs; all transitive predecessors count. The explicit
dependency table is authoritative when a compact graph omits an edge.

```mermaid
flowchart TD
    R[Review and amendments] --> A02[f5-02A tools/census]
    A02 --> A14[f5-14A dependency audit]
    A02 --> A16[f5-16A diagnostics]
    A02 --> A17[f5-17A workloads]
    R --> C19[f5-19 contract]
    C19 --> K03[f5-03 core]
    A14 --> K03
    K03 --> K04[f5-04 objects/sections]
    K04 --> L05[f5-05 loader]
    A14 --> L05
    L05 --> K06[f5-06 kernel32/offline]
    K04 --> P08[f5-08 presenter]
    P08 --> D09[f5-09 desktop]
    K06 --> R07[f5-07A registry/server]
    K06 --> S12[f5-12A audio]
    R07 --> U10[f5-10 USER/GDI]
    D09 --> U10
    K06 --> U10
    U10 --> D11[f5-11 DirectDraw]
    P08 --> D11
    U10 --> I13[f5-13 input]
    U10 --> B14[f5-14B upper DLLs]
    S12 --> C14[f5-14C codecs]
    C14 --> M12[f5-12B MCI/media/CD]
    U10 --> M12
    R --> CD[Reviewed CD backend]
    CD --> M12
    C19 --> W19[f5-19 Win16]
    U10 --> W19
    B14 --> A15[f5-15A installer integration]
    A15 --> B07[f5-07B DDE/restart]
    B07 --> B15[f5-15B original setups]
    D11 --> B15
    I13 --> B15
    M12 --> B15
    W19 --> B15
    A16 --> B16[f5-16B diagnostics]
    K06 --> B16
    D09 --> B16
    A17 --> B17[f5-17B game evidence]
    B15 --> B17
    B16 --> B17
    B17 --> B02[f5-02B census closure]
    B02 --> G[Integrated F5 gate]
    F6[Qualified F6 sockets/IPX] --> N18[f5-18 network]
    B14 --> N18
    U10 --> N18
```

The 14A audit breaks the original 05↔14 cycle. The 07A/07B and 15A/15B
handoffs break the registry/window/shell/restart cycle. 12A/14C/12B separates
the audio service boundary from codec/MCI integration. 02B closes the census
after opaque installers actually run; it cannot hold the initial toolchain
host handoff hostage to an unavailable future subsystem.

After core interfaces stabilize, independent lanes are registry/server,
presenter/desktop, portable audio and fixture/diagnostic work. After USER/GDI,
upper DLLs, DirectDraw and input can proceed concurrently. Shared `uaddr`,
task/fault and protocol/input schemas must have one owner and reviewed handoffs.
If the lead later delegates, isolated worktrees and serial integration follow
AGENTS.md. **No subagents were launched for this review.** Parallelism here is
code/model work, not parallel QEMU/heavy builds; the lead retains validation.

#### 4.4 PE binaries and honest host evidence

Use three labelled corpora:

1. **Linux cross builds:** pinned `i686-w64-mingw32-gcc`/windres with an
   **MSVCRT** configuration for CRT fixtures; clang
   `i686-pc-windows-msvc` plus lld-link `/nodefaultlib` for minimal
   ABI/SEH/`.def` fixtures. MinGW headers do not supply Microsoft runtime
   binaries. Modern defaults can choose UCRT: audit actual imports and CPU
   instructions. [Upstream default change](https://www.mingw-w64.org/changelog/).
   Generate EXE/DLL pairs, resources, TLS, static/runtime loads and all COM
   versions. Mutate files for malformed cases and retain independent oracles.
   Pin and verify a Linux-host Open Watcom toolchain for self-authored NE tests.
2. **Upstream conformance binaries:** selected pinned Wine `dlls/*/tests`
   cross builds. Run on Linux Wine as a reference if available, recording
   Windows/Wine differences. Keep test-runtime imports separate from the game
   census; they must not accidentally define F5 scope. Wine reference behavior
   is not the Microsoft specification or CiukiOS syscall evidence.
3. **Original era binaries:** approved Diablo/StarCraft shareware, AoE trial,
   Uplink, UT and the other demos; propose a Quake II demo and identified
   IS3/IS5/Win16 examples to the lead. Free download is not redistribution
   permission. Inspect the bundled distribution terms and pin SHA-256 before
   calling a file freely redistributable. Payloads whose terms permit local
   use only remain local; publish names/hashes/observations. Keep original
   helpers/uninstallers intact. Host extraction is discovery, not G1 proof.
   No large archives in tmpfs and no Microsoft/game payload in the canonical
   image. A rebuilt open engine does not qualify an original PE game.

Production portable logic runs in Linux ELF harnesses. A host PE runner is
optional separate engineering; it is not implied by having MinGW. Do not run
Ciuki `int 0x80` PE DLLs unmodified under Wine and assume that gate means the
same thing. PE execution, FS-relative SEH, CR4/SSE, physical display changes
and actual audio latency remain T3/T4 evidence. Each directive reports T0
results and pending integration evidence separately.

### 5. Recommended answers to Q1–Q15

These questions already have answers in the final section dated 2026-10-13.
The recommendations below affirm or challenge them for lead disposition;
they do not reopen settled owner decisions or authorize a scope change.

| Question | Recommendation and justification |
| --- | --- |
| **Q1 numbering** | Keep f5-02–f5-18 and the already approved f5-19. Lettered handoffs remove cycles without overwriting f5-01 or inventing numbers. |
| **Q2 implementation/license** | Retain approved C provisionally and LGPL-2.1-or-later for the core. Require 14A before core freeze and a reviewed vertical slice. LGPL requires proper source/notices/replacement arrangements; a separate PE DLL is not an automatic compliance proof. Do not describe LGPL as the only license allowing proprietary games—permissive libraries do too. Keep kernel, SDK and DLL licensing/provenance distinct. [GNU licensing FAQ](https://www.gnu.org/licenses/gpl-faq.en.html). |
| **Q3 Win16** | Include it as already mandated. Give 19 a measured installer-facing API set and explicit containment design. NE execution uses protected-mode mechanisms plus Windows APIs; the DOS VM is infrastructure, not a finished Win16 subsystem. Recognized-stub replacement is an optional audited technique, not blanket success or a substitute for IS3. |
| **Q4 identity/DirectX** | Keep 98 SE 4.10.2222 A default and the lead's 7.0a *installation identity* through F5. Report component capabilities honestly and version-gate unsupported redistributables. Do not report 8.1 simply to pass a check; also do not claim 7.0a is a complete runtime while D3D/DirectMusic are absent. Before F7 closes its component gates, no global version bump. Per-title version shims need measured default-flow evidence. |
| **Q5 framebuffer** | Keep kernel-copy presentation. First qualify primary-surface refresh correctness, logical modes, revocation and measured bandwidth. Only then consider the lead's allowed amendment for mapped/accelerated presentation, with generation-based revocation and device ownership unchanged. There is no host performance evidence favoring a mapping here. |
| **Q6 MIDI** | Honor General MIDI wavetable. Select synth and bank separately, pin exact versions/terms and measure image size, decoded samples, active voices, CPU and cache at 128 MiB. A reduced bank is a documented derivative requiring provenance and listening/GM-coverage checks. Do not infer “2–8 MiB” resident size for a full bank. [GeneralUser author documentation](https://schristiancollins.com/generaluser.php) directs users to its actual bundled license; the bank's license is not the synth's license. Never import Microsoft's Roland sample bank. |
| **Q7 playable** | Preserve the lead's 25-average-fps/no-underrun/ten-minute decision pending explicit reconciliation with the ten-minute campaign ceiling. Add 5th-percentile/frame-time and input-latency evidence; presenter refreshes are not new game frames. For capped-rate 2D games, define title-specific meaningful scene/progress metrics and ask the lead to disposition the universal 25-fps rule. Keep hardware input in ms as well as game frames. Split install/play/focus evidence; do not silently shorten playback or raise timeouts. |
| **Q8 CD audio** | Required as decided. Add a physical/track-aware-image transport contract and an authored MCI fixture regardless of which demos contain Red Book music. Prefer digital extraction into the existing mixed-audio path **if drive support and resource costs qualify**; otherwise qualify analog routing as an explicit backend. An ISO data mount alone cannot close this requirement. |
| **Q9 local time** | UTC kernel and configured global timezone, as decided. Win32 `GetLocalTime`, conversion APIs and FAT local-time↔UTC FILETIME behavior must use the same setting. Define offset/DST rules, UTC fallback and persistence owner. Preserve F2 ABI/libc UTC behavior unless a separate amendment changes it. |
| **Q10 fonts** | Keep Liberation and FreeType for validated Win32 GDI text. Select FreeType modules/configuration and FTL distribution path explicitly; preserve native fonts/backend. Add the missing MS Sans Serif/System/Tahoma-era metric/dialog-font plan and font-install lifecycle. [Fonts contract](../../docs/design/fonts-contract.md), [FreeType licensing](https://freetype.org/license.html). Liberation's Arial/Times/Courier metrics do not cover every installer face. |
| **Q11 retail/protection** | Keep driver-dependent protection editions outside scope and do not bypass protection. Exception (owner, 2026-12-08 14:55): SafeDisc 2 is supported through the operating-system services the protection uses, never bypassed, cracked or patched (N2 amendments; the ring-0 step: path B, owner decision 2026-12-08 21:30, the Windows NT route with a CiukiOS user-mode `Secdrv` service for the matched title only). Distinguish ordinary disc presence/file/volume/TOC checks from protection-driver behavior. Report exact edition/version/refused dependency, not a blanket assertion that every edition of a named title or brand needs a kernel driver. |
| **Q12 RAM** | Keep 128 MiB qualification and report 64 MiB without gating, consistent with the hardware baseline. Measure actual kernel/desktop/reservations before limits; report peak installed-tree/runtime/synth/surface/queue/COW costs and graceful OOM. No image per machine and no unilateral raising of quotas. |
| **Q13 IPX** | Honor owner approval in F6. Specify Windows `AF_IPX` layouts/endpoints/readiness/broadcast alongside DOS IPX wire semantics and a common Ethernet ownership bridge. Mock packet tests first, cross-personality and real LAN evidence later. This cannot be declared solved by lwIP IPv4 alone. |
| **Q14 workloads** | Preserve approved ten/reserves and F7 placement of Quake III/Tomb Raider. Propose additional Quake II, 1996, 2000–2004, IS3/IS5/Win16 and CD-audio coverage without replacing existing titles. Label current results as a bounded demo matrix, not universal era compatibility. Keep payload rights/provenance distinct from free download availability. |
| **Q15 locale** | Honor English default and selectable Italian locale/layout; all project UI copy stays English. Define system/user/thread LCID, layout/HKL, 1252 ACP versus OEM code page, date/number/currency/calendar behavior and MultiByte/WideChar conversion. Keyboard position/DIK is not locale text. Win32 locale support need not change newlib's native C/POSIX locale boundary. |

The unresolved technical questions are now boundary details, not fifteen owner
choices: period SSE/TEB/fault behavior, which Wine release/subset actually builds,
the full dependency closure, the CD transport, synth/bank residency, font metrics,
protocol wire records, timing measurement and gate segmentation. Record their
answers in written directives before their dependent code.

### 6. Personality architecture risks and recommendation

#### 6.1 Correct architectural comparison

Win9x uses VMM/VxDs and a System VM for Windows tasks, with separate DOS VMs;
this is not Windows NT's NTVDM architecture. A ring-3 PE compatibility layer on
CiukiOS does not have to recreate that internal organization. Its correctness
criterion is the observed installer/game interfaces and containment, not the
absence or presence of VMs. [Microsoft Windows 98 architecture overview](https://library.thedatadungeon.com/msdn-2000-04/rk98book/html/wrkc28_1.content.htm).

Wine is already largely a user-mode API implementation executing application
instructions natively. The real comparison is where host adaptation and shared
state live, how much compatible API code is reused and which kernel/libc services
are required. Wine's modern PE/Unix NTDLL split and wineserver are not a second
Windows kernel or CPU emulator. [Wine's ntdll build boundary](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/Makefile.in).

| Dimension | Ciuki core + selected Wine DLLs (C) | Wine-like userland/POSIX host (B) |
| --- | --- | --- |
| Kernel surface | Additional VM/FS/fault/context/section/wait/handle/APC/queue/lease mechanisms touch kernel containment paths. Can reuse existing Ciuki object/lifetime machinery. | Broader fixed/file/shared mapping, threading, signals/context/alternate stacks, IPC/fd transfer and dynamic host loading. Existing F2 subset is insufficient. Can keep Wine object policy and compatibility state in userland. |
| Compatibility work | New loader/kernel32/USER/GDI/DirectDraw/sound/input behavior is the majority of risk. Upper DLLs pressure this boundary with NT/private/modern dependencies. | Retains a much larger established compatibility implementation. A new Ciuki display/audio/input backend and Unix adaptation still require substantial work and validation. |
| Failure containment | Ordinary process crashes isolate well if all kernel entry/teardown paths are correct. Moving complex queue/object policy into the kernel increases the cost of a bug. | Server crash can affect a session; individual processes retain OS isolation. Containment/latency is an implementation property to test, not something inherently absent from Wine. |
| Performance | Direct Ciuki presentation/audio adapters avoid some host-layer overhead; copy, software blits, rasterization and mixing may dominate. No measured superiority. | More host/server boundaries in some paths, but mature algorithms and optimized paths may help. No measured fit or performance result on this kernel. |
| Memory | Potentially bounded tailored core/shared PE pages. Queues, private heaps, Win16, sample bank and installer helper chains can defeat speculative budgets. | Larger dependency/build closure and host backend, but PE sharing/server accounting can be measured. “Too large for 128 MiB” is not established by this review. |
| Maintenance | Own behavioral implementation plus patches to one upstream subset; a small API boundary is not guaranteed. Upgrade can expose new private dependencies. | More upstream compatibility fixes available, alongside responsibility to maintain the Ciuki host adaptation and selected release's host assumptions. |
| Testing | Portable production modules host-test well; kernel hardware transitions and full PE workflows require guest gates. Linux Wine can supply references. | Existing Wine tests and Linux comparison are more directly applicable, but a Linux pass still does not qualify Ciuki host adapters or hardware. |

#### 6.2 Specific risks to track

1. **Kernel attack/fault surface and lifetime.** Win32 callers can reach the
   gate regardless of where DLL code lives; checking instruction address is
   not an authority boundary because applications can call DLL routines.
   Validate copied records, pointers, operation rights, personalities and
   generational ownership in every path. Preserve G5 even during partial loader
   initialization, suspended owners, nested faults, shutdown and stale IPC.
   `w32srv` death must not reallocate live HWND/atom identities or strand the
   desktop. Keep format parsing/registry/DDE/most USER policy in userland.
2. **Address-space interoperability.** Merely refusing F2 mmap/brk does not
   fix inherited F2 surface maps: `surface_map` delegates to `ua_map_shared`,
   whose native arena extends beyond the Win32 ceiling. All surface/section/
   stack/pin/read/write/teardown operations need a personality-aware common
   map ledger. Do not let one allocator treat another's mappings as free.
   [Production surface mapping](../../src/kernel/proc/surface.c),
   [native VM rules](../../docs/design/execution-abi.md#memory-and-clocks).
3. **CPU entry/state.** Preserve lazy old-owner XMM/MXCSR before switching
   OSFXSR; sanitize and align save images; kernel stays integer-only. Define
   what `SYSENTER` actually does on SEP-capable CPUs: with a zero SYSENTER CS
   MSR it faults #GP, not intrinsically #UD. If the chosen user exception is
   illegal-instruction, initialize MSRs and translate the trap explicitly.
   `int 2Eh` refusal must coexist with the existing IRQ vector range. Test
   native/DPMI/Win32 transitions without relying on reset MSRs.
   [Intel SYSENTER instruction](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf).
4. **The new core as a moving Wine host.** A 40-import threshold counts names,
   not semantics: one `Nt*`, COM apartment or USER internal interface can be
   harder than dozens of leaf APIs. Build and recursively audit selected
   release DLLs, including forwards/delays/registration/CRT/private functions.
   Either implement the needed stable boundary, remove an unused source path
   with a recorded patch, or return scope to the lead. An unbounded imitation
   of modern NTDLL/combase/kernelbase defeats the intended small core.
5. **Media integration.** Modern Wine DirectDraw uses wined3d, and its
   DirectSound implementation uses modern device/audio-client interfaces;
   taking those DLLs wholesale does not merely mean wiring Linux PCM.
   [Pinned ddraw dependencies](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ddraw/Makefile.in),
   [pinned sound backend](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dsound/primary.c).
   C avoids those dependencies by writing the backend, at the cost of proving
   original DirectDraw/DirectSound behavior itself.
6. **Acceptance blind spots.** A menu, a window-class log or non-silent PCM
   does not establish installer success, real game progress, correct music,
   synchronized video or usable input. Compare installed artifacts, inspect
   the actual scripted scene and require progress/visual/audio/focus/teardown
   evidence. Keep synthetic PE tests and actual original workflows separate.
7. **Quota and budget failure.** Shared image pages help only after image
   section identity and COW credits work. Decoder/synth/cache/Win16/queue
   metadata are not accounted by DLL text size. Use admission failure and
   measured headroom rather than overriding `GlobalMemoryStatus` to hide OOM.
8. **Licensing and upgrade reproducibility.** Keep exact sources, local
   patches, tool hashes, component notices and replacement/rebuild procedures.
   A read-only manifest must not make the LGPL modification path impossible;
   a supported rebuilt image/library replacement arrangement needs review.
   Do not copy GPL-only kernel implementation into LGPL core libraries without
   a compatible provenance decision. Reuse decisions and game payload rights
   belong in the dependency manifest, not an assumption of a blanket license.

#### 6.3 Recommended decision and early stop conditions

**Recommend C with a mandatory feasibility checkpoint**, respecting owner Q2.
The shape is defensible for a defined offline demo/retail matrix at 128 MiB.
It is not yet defensible as a blanket Windows-games-1996–2004 compatibility
promise. Keep complex formats and compatibility policy out of ring 0 where
safe; add mechanisms to the existing kernel rather than a second filesystem,
scheduler or driver stack.

Before freezing f5-03/05, require 14A to produce a buildable selected DLL set,
full import closure, CPU baseline, size map, required private ABI and a minimal
installer dependency manifest. The first integrated slice should execute a
self-authored PE program, a real installer-style dialog, a generated period
NSIS install/uninstall and one original 32-bit demo installer through its
normal entry point. It must keep native/DOS behavior and the resource ledgers
intact. The lead supplies all guest evidence.

Return to the lead if reuse requires an effectively complete modern Wine
core/COM subsystem, if USER/GDI dependencies prevent that installer slice,
if memory measurements cannot preserve the mandated headroom, or if f5-19's
NE architecture cannot satisfy the installer goal within its reviewed scope.
Report the specific incompatible boundary and measured cost; do not quietly
replace original installers or accept success stubs. A full Wine-host port
then becomes a **proposal** with its own POSIX/ABI changes, measured budget
and cross-review, requiring owner/lead disposition under the existing approved
architecture. It is not authorized by this review.

Close this review when the lead records a disposition for C01–C27 and D01–D08,
assigns M01–M16 to written directives, approves the acyclic handoffs and updates
the affected interface contracts. Until then, implementation can perform
approved research/fixtures but must not treat this draft as a frozen ABI.

#### 7. F5-17A acceptance tooling research and decisions — 2026-10-14

This appended review subsection records the host-only milestone A. It does
not freeze a guest ABI or claim that any original game ran. The input remains
the approved ten titles and four reserves; no reserve replaces an F5 title.

Research compared the existing `scripts/test/run.py` QMP pacing, bounded
`CIUKI_TEST` parser and screen checks, `scripts/test/iso_fixtures.py`, and
f1-58's independently encoded `root_record_fixture` in `test_optical.py` with:

- [QEMU input-send-event and screendump](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event):
  ordered key/qcode, relative-axis and button unions, command acknowledgements
  and PPM capture. An acknowledged input is not a measured guest response.
- [QEMU fw_cfg](https://www.qemu.org/docs/master/specs/fw_cfg.html): the existing
  `opt/it.alcybercloud.ciukios/test` item remains the runtime selection channel.
- [ECMA-119, fourth edition, clauses 8/9 and Annex C](https://www.ecma-international.org/wp-content/uploads/ECMA-119_4th_edition_june_2019.pdf):
  volume descriptors begin at logical block 16, both-endian numbers, directory
  records cannot cross logical blocks, separate little/big-endian path tables,
  and Joliet UCS-2 big-endian identifiers in a supplementary descriptor.
- [GNU libcdio image formats and sector units](https://libcdio.github.io/libcdio.html#CD-Image-Formats)
  and [GNU CUE track modes](https://www.gnu.org/software/ccd2cue/manual/html_node/MODE-_0028Compact-Disc-fields_0029.html):
  cooked MODE1/2048 and AUDIO are distinct; CD-DA is stereo 44,100 Hz signed
  16-bit PCM, 588 sample frames/2352 bytes per sector and 75 sectors/second.
  Use a multi-file CUE with a data ISO and a separate authored PCM binary,
  explicit track numbers, two-second audio pregap and lead-out metadata.
  A plain ISO is never reported as CD-audio evidence. QEMU/ATAPI track-aware
  attachment and physical burning remain lead qualification work.
- Original media listings [Diablo shareware](https://archive.org/details/DiabloSharewareWindowsBlizzardEntertainment1997),
  [Half-Life: Uplink](https://archive.org/details/Half-lifeUplink) and
  [Quake III demo](https://archive.org/details/QuakeIiiArenaDemo) corroborate
  edition names. Archive JSON metadata endpoints were inaccessible through
  the research browser. The 2026-10-13 contract size/SHA-1 table is therefore
  retained with its provenance, without claiming new digest measurements.
  No original payload was downloaded in this design milestone. Free download
  availability does not establish redistribution rights.

Decisions for implementation:

1. `tests/win32/workloads.json` records all ten titles and four reserves.
   Null fields, explicit unknown lists and provisional scenes/inventories are
   intentional. There are no invented silent switches, installed sizes,
   licence grants, SHA-256 pins or measured screenshots. GTA2's exact freeware
   edition/terms are pending, so its row is conservatively owner-local and
   cannot be fetched. The manifest supports additional owner-local retail
   path-pattern rows without turning them into approved gate titles.
2. The directive's `build/downloads/win32/` supersedes the older download
   directory for this tooling. A bounded streaming downloader verifies size,
   supplied SHA-1 and SHA-256; SHA-1-only initial import records a candidate
   SHA-256 separately, never silently promotes it to a trusted pin. Unknown
   provenance is refused. Local fixtures test downloading without game bytes.
3. Extend the optical fixture module with a Python-only directory masterer,
   sharing f1-58's encoding rules and using fixed dates/order/primary aliases,
   full path tables and separate primary/Joliet directory trees. Reject
   symlinks, special files, alias/name ambiguity, non-UCS-2 names and excess
   depth. Stream payload files; no whole game archive in RAM. Existing xorriso
   generator and existing suite behaviour remain intact.
4. Separate `win32_session.py`/`win32_evidence.py` implement a future runner
   model, not a new live suite. `f5:win32-<title-id> run=<8-hex>` requires
   validated fw_cfg. Timed host input uses monotonic time anchored to a guest
   ARM for a segment; guest elapsed milliseconds and guest icount are distinct
   fields. Polling never collapses delayed key-down/key-up into a burst.
   Screens use pinned region SHA-256 or bounded per-channel/pixel tolerance
   against a pinned reference. Menu/progress goldens require original runs.
5. Versioned, bounded `CIUKI_TEST` win32 records bind an image hash, payload
   hash and scene at BEGIN, segment install/start/play/focus/exit/uninstall,
   and carry process, loader, display, timing, audio, input, progress and
   ledger evidence. Repeated presents are separate from new game frames.
   PASS requires independent host checks plus complete guest records; missing
   evidence is `not_run`, timeouts/faults are failures. Host canned data proves
   validation logic only, never game compatibility.
6. Propose Diablo and StarCraft (full-screen 8 bpp) plus RollerCoaster Tycoon
   for ten focus round trips; exact modes still need original confirmation.
   Keep three-minute minimum play and 600-second case ceiling. Q7's ten-minute
   hardware play requirement conflicts with the case ceiling once install/
   start/focus/exit are included. The lead must disposition timing and capped
   2D progress/fps thresholds before F5-17B can issue a hardware playable PASS.

## Decisions of 2026-10-14 (owner, evening) after the cross-review and the research

- **Win16 (Q3, reaffirmed):** a complete Win16 subsystem inside F5 (real NE execution on the DPMI/V86 infrastructure), not only installer substitution. f5-19 gets its own reviewed contract before code.
- **MIDI (Q6, refined; bank distribution superseded by fx-sfoptional):** the canonical disk ships FluidR3_Ciuki (≤ 32 MiB) and uses it automatically on every RAM profile. The full FluidR3 GM bank is an optional Setup CD or separate signed update payload; users select it explicitly in Control Panel. Existing memory admission and custom MIDI routing remain in force. See `docs/validation/fx-sfoptional.md`.
- **Fonts (Q10, changed):** FreeType everywhere, native path included; `fonts-contract.md` is amended by f2-63; FTL licence recorded.
- **Playable gate (Q7, changed):** ten minutes on QEMU as well, once per image, at night; the T23 run remains the hardware verdict.
- **Wine reuse (Q2, conditional):** if f5-14A shows the dependency closure costs more than it yields, CiukiOS writes more DLLs itself (LGPL-2.1-or-later) and Wine reuse is limited to autonomous modules (codecs, comctl32, shell parts).
- **Acceptance titles:** freely distributable demos and shareware live on a separate optional games disk image for the tests, never in the system image.
- **DOS full screen (F3, new):** the Windows 98 two-mode model is approved (f3-20): full-screen DOS sessions on the real VGA hardware under a released display lease, exact windowed emulation for desktop use.
### f5-14A findings (2026-10-14)

The host-only [Wine dependency audit](win32-wine-dependency-audit.md) pins
Wine 10.0, tag commit `b073859675060c9211fcbccfd90e4e87520dc2c2`, in
`config/wine-pin.json`. The release archive remains `pending-download`
after a sandbox DNS failure; the audit uses individual tagged sources.
Wine 9.0 is recorded as an alternative stable release; the inspected upstream
announcement does not designate it LTS.

The source census covers 27 requested/candidate/P4/P5 modules, 73 `.spec`
catalogs and 74 Makefiles. Its four-core reference union is 1,052 i386 export
names (NTDLL 242, KERNEL32 374, USER32 301, GDI32 135), before preprocessing or
linking. Excluding the six full core/candidate modules leaves 784 P4/P5
source names. These are candidates, not exact linked or reachable requirements.
The corpus records 461 explicit forwards and 413 imported-export entries;
implicit UCRTBASE/WINECRT0/KERNEL32/NTDLL dependencies and modern core providers
are retained separately from explicit imports and delays.

Pinned Wine 10.0 winebuild/winegcc and an i386 PE32 version.dll were built
with clang/lld 23.1.1 without MinGW GCC, external MinGW headers or an external
MinGW CRT. Resource compilation used the separately pinned host wrc 11.18
with only tagged headers. Two consecutive script runs gave identical hashes.
The PE hash is `f4ccd4292b9b9e40af081f9479c15d759256c70898cbd952666ce1e3bce12d32`:
40,960 file bytes, 32,768 SizeOfImage bytes, 16 exports, a VERSIONINFO resource,
35 imports (21 KERNELBASE, 7 KERNEL32, 4 UCRTBASE, 3 NTDLL debug helpers),
and two KERNEL32 export forwarders. No guest or DLL API execution was performed.

No direct Wine server-request or Unix-call site was observed in the root
source inputs; transitive backend use remains distinct. The audit records
exact request names in three NTDLL Unix files, shell Unix-path/private helpers,
WinMM MMDevice COM activation, COMBASE RPCSS paths and WineD3D candidate
dependencies. It does not establish per-root reachable protocol closure.

The ten-title f5-02 census and Wine 10.0 sizes/heaps for the other DLLs are
absent. An explicitly separate installed-Wine-11.18 proxy for the 27 modules
totals 18.681 MiB of files and 45.031 MiB of SizeOfImage; neither is measured
Wine 10.0 residency. The audit retains the provisional/core-freeze-blocked
status. Offline host checks verify source/spec/table consistency and the
recorded small PE imports; they supply no Ciuki runtime or 128 MiB fit evidence.

### f5-14B findings (2026-10-19; incomplete)

The complete pinned Wine source cache is absent in this worktree and the
release-archive request failed with DNS error (curl 6). Individually checked
tagged Makefiles/specs and selected COM/RPC/SetupAPI sources support research,
not a full-source build or source-distribution claim.

Original CiukiOS DirectSetup builtins implement the Q4 7.0a installation
identity (version `0x00040007`, revision 716), with no-copy setup success 0
and nonzero version-query success. The existing census-sized IMM32 W21
placeholder remains. There is no later-package version parameter in
DirectXSetup; the installer preflight gate remains unqualified.
Unknown component flags, including Managed DirectX, fail with -1 rather
than acknowledging unsupported components.

The actual-PE audit checks names, ordinals, eager/delayed imports and recursive
export forwarders against actual provider tables. The source-candidate audit
separately lists present exports (including W21 coverage) and missing names.
T1 checks the authored builtin inventory, license, source/binary hashes and
store-model page counts, refuses unlisted PEs and rejects unqualified reused
Wine records. Cold seed residency and private COW commitment promises are
reported separately, excluding DllMain heaps, metadata and page tables.

The reused upper builds, Wine transport/RPCSS patches, each-DLL loads and
selected upstream conformance tests, measured Wine-vs-libc MSVCRT choice,
and 128 MiB system fit remain open. The source and linked audits cannot close
these gates. `w32-upper-dlls-qemu-t23` is an authored, unrun integration case;
it requires a guest exercise driver from the lead before use. See
[the dependency audit](win32-wine-dependency-audit.md) and
`build/codex/f5-14b-report.md` for measured host results and missing inputs.

Continuation (2026-10-19, staged archive): `build-wine-dlls.sh --upper-build`
builds COMCTL32, COMDLG32, SHELL32, SHLWAPI, OLE32, COMBASE, OLEAUT32,
RPCRT4, RICHED20, RICHED32, CABINET, ADVPACK, SETUPAPI, IMM32, MSVCRT and the
in-process pieces COML2 and SHCORE from the SHA-256-checked archive with five
recorded patches (in-process RPC only, no RPCSS activation, SetupDi failing,
one MSVCRT CRT instead of UCRTBASE, builtin-region bases), clang/lld, at fixed
bases from `0x74000000`; two consecutive runs are identical
(`config/wine-upper.json`). Every missing core export has one recorded
decision (core implementation, W21 stub, Wine-side retarget/compile-in/removal,
W21 stub DLL for absent delay-loaded DLLs, lazy forwarder). The production
loader (H0) binds none of the sixteen reused DLLs yet: each stops at a decided
missing export, and SHELL32 also exceeds the PE parser's 4,096-entry resource
walk (5,132 entries). MSVCRT decision: the Wine PE (all 85 imported functions
and the MSVCRT ABI; 614,400 SizeOfImage) over the newlib port (72 of 85, no
MSVCRT ABI). IMM32 stays the CiukiOS W21 placeholder. The sixteen reused DLLs
total 15,486,976 SizeOfImage bytes, above the 14 MiB installer budget; SHELL32
icons (7,543,454 bytes, mostly 32-bpp and PNG formats Windows 98 does not use)
dominate. That overage returns to the lead. Details:
[the dependency audit](win32-wine-dependency-audit.md).

## Win16 subsystem contract proposal — 2026-10-14 (f5-19 contract)

[win16-subsystem-contract.md](win16-subsystem-contract.md) specifies the full
Win16 subsystem required by Q3 and the owner's evening reaffirmation. It
addresses cross-review M06: protected NE loading/relocation/resources and
self-loaders, selector/global/local heaps, typed KERNEL/USER/GDI thunks and
callbacks, cooperative tasks, common file/INI/registry services, PE-child
handoff, containment and diagnostics. It compares these requirements with
the actual F3 DPMI 0.9 implementation and documents the additive Win32
selector/context adapter required before f5-03's interface freeze.

The new document is **proposed, awaiting the lead and independent Codex
cross-review before runtime code**. Once reviewed, it supersedes the earlier
N3/W24 blanket NE refusal and N10 exclusion of the required thunks, and the
research note's suggestion to defer full Win16 after installer substitution.
Earlier text is preserved as history. Ordinary PE and F3 DOS behavior retain
their existing boundaries; NT WOW/NTVDM is not the CiukiOS execution model.

The proposal orders f5-19a parser/toolchain/census, f5-19b protected core and
heaps, f5-19c USER/GDI/cooperative integration, and f5-19d original installer
qualification, with explicit f5-03–10 handoffs. f5-19d consumes f5-15A and
feeds f5-15B, avoiding a circular installer dependency. The `f5-19c` contract
worktree suffix does not denote implementation of the future f5-19c step.

Worms Armageddon's original NE setup/helper chain and a licensed IS3 fixture
with a true 16-bit engine must complete, alongside source-owned Open Watcom
fixtures. Installer substitution cannot satisfy those gates. Actual NE
imports/engine closure, an exact licensed IS3 fixture, unreadable period ABI
sources and measured 128 MiB budgets remain explicit follow-up requirements;
there is no invented API census or execution evidence. This milestone makes
no code, build, QEMU, hardware or installer-completion claim.

## f5-03a — Kernel record freeze and research (2026-10-14)

This additive amendment takes precedence over C02/C05/C07 and the original
stack-exhaustion termination paragraph. Native ELF syscall numbers, selectors,
FNSAVE signal records and SSE refusal remain unchanged.

Research compared `proc/uaddr.c`, `proc/spawn.c`, `arch/desc.c`, `core/fpu.c`
and `arch/pic_pit.c` with the following primary sources:

- [Microsoft, 1999-02-17](https://news.microsoft.com/source/1999/02/17/microsoft-products-speed-along-with-new-intel-pentium-iii-processor/)
  confirms native Windows 98 support for Pentium III Streaming SIMD Extensions.
  This establishes OS support; the exact retail CR4 value still needs a lead
  hardware observation. Win32 enables OSFXSR/OSXMMEXCPT only with FXSR **and** SSE.
- [VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc),
  [VirtualFree](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualfree),
  [VirtualProtect](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualprotect),
  [guard pages](https://learn.microsoft.com/en-us/windows/win32/memory/creating-guard-pages):
  reserve addresses round down to 64 KiB, affected spans round up to pages;
  commitment is idempotent; release requires the allocation base and size zero;
  decommit size zero at the allocation base affects the whole allocation.
  Protection is atomic, requires committed pages in one allocation and reports
  the old first-page protection. Guard is one-shot and incompatible with NOACCESS.
  Ciuki charges physical backing eagerly, including committed NOACCESS pages.
- [Microsoft PE specification](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)
  and f5-02 `scripts/win32/census.py`: structural recognition accepts i386 PE32,
  GUI/CUI, up to 96 sections/16 directories, zero virtual sizes and low alignment;
  rejects virtual overlap; the SECURITY directory is unmapped file metadata.
  Beyond-EOF raw tails are zero-filled only within the validated image span,
  matching the fixture parser. Imports/relocations/TLS belong to f5-05, not spawn.
- [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html):
  temporarily enable OSFXSR during FX saves/restores of lazy owners, preserve TS
  and the current personality policy, align buffers to 16 bytes, sanitize MXCSR
  with the hardware mask (zero mask means 0xFFBF), and clear reserved image bytes.
- [Wine 10.0 i386 fault dispatcher](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/signal_i386.c)
  and [i386 public layouts](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/winnt.h):
  #DE maps to integer divide by zero, including quotient overflow; #OF maps to
  integer overflow, #BR to array bounds. #BP's record address is EIP-1 while its
  resume context retains post-INT3 EIP. These are upstream-reference decisions,
  pending period Windows comparison, not claimed Windows 98 measurements.

### Numbering, layouts, transport and authority

`CIUKI_SYS_W32 = 96` is the single global interrupt-0x80 number. Existing
0–5/16–77 remain assigned as before; 78–95 are left for the networking
renumbering. EBX points to an in/out record, ECX is its exact byte size;
EDX/ESI/EDI/EBP must be zero. `ciuki_w32_header` is four little-endian u32
words: version=1, size, operation, reserved=0. No pointer-sized host types,
implicit u64 alignment or variable trailing records cross the boundary.
Every record and pointed-to context is copied once before effects. The record
is pinned writable through copy-out. Bad transport returns native -errno;
a well-formed authorized operation returns NTSTATUS in EAX (including success
zero). Public DLL wrappers map status to Win32 error and update TEB LastError
only on public API failure; the kernel never overwrites LastError on success.

Operations 1–11 are IDENTITY, COUNTER, VM_ALLOC, VM_FREE, VM_PROTECT,
VM_QUERY, DISPATCHER, CONTINUE, RAISE, THREAD, DIAGNOSTIC. Their exact fixed
layouts are in `abi.h`: identity 60, counter 32, VM 40, query 48, dispatcher
24, continue/raise 24, thread 40, diagnostic 240 bytes. CONTINUE/RAISE carry
pointers to the 716-byte i386 CONTEXT and 80-byte EXCEPTION_RECORD; the x87
FLOATING_SAVE_AREA is 112 bytes (108-byte save plus Cr0NpxState). Diagnostic
records contain header, kind/PID/TID/status and 208 bounded payload bytes.
Unused words must be zero on input. Unknown version/size/operation/flags and
reserved words fail before any effect. The common shared-page gate is
`int 0x80; ret` at 0x7FFE0100. No code-origin test is an authority grant.

All these core operations require a live Win32 process. Native desktop and
w32srv gain **no** memory/continue/thread privileges through them. Future object
operations start at 0x100, service operations at 0x200 and display leases at
0x300; each later directive must freeze its own capability-checked authority
rows (C02), without granting blanket access based on PID or executable EIP.
Native callers currently receive -EPERM; unimplemented rows return -ENOSYS.

Status mapping at the native boundary: EFAULT -> ACCESS_VIOLATION/error 998;
ENOMEM/EAGAIN -> NO_MEMORY/error 8; EACCES/EPERM -> ACCESS_DENIED/error 5;
EINVAL -> INVALID_PARAMETER/error 87; address overlap/unreserved range ->
CONFLICTING_ADDRESSES/error 487; ENOEXEC -> INVALID_IMAGE_FORMAT/error 193;
ENOENT -> OBJECT_NAME_NOT_FOUND/error 2; EBUSY -> DEVICE_BUSY/error 170;
ENOSYS -> NOT_IMPLEMENTED/error 120. Other native errors -> UNSUCCESSFUL/31.

### Initial process and processor boundary

Spawn validates the EXE and reserves its preferred image range before any
stack/TEB allocation. The builtin loader `/System/Win32/ntdll.dll` must exist,
validate as a DLL in the builtin arena and have an executable entry; otherwise
spawn rolls back with no published process. The kernel seeds image bytes and
protections, but import binding, application DLL relocation, PEB loader lists,
TLS callbacks and Win32 CRT startup remain f5-05. A loader receives the PEB
pointer on its initial stack. Kernel-owned PEB fields: ImageBaseAddress at 8,
ProcessParameters at 0x10 and version at 0xA4/0xA8/0xAC/0xB0. The parameter
handoff is a versioned Ciuki record of image-path, one verbatim command-line
string, current-directory and environment addresses; f5-05 converts it into
its complete RTL process-parameters/loader-list layout. Native spawn argv[0]
is the path, argv[1] is the verbatim command line (or empty); additional argv
items are rejected for PE rather than silently re-quoted. Environment strings
are copied into a double-NUL terminated block.

Thread stack defaults come from the EXE, reserve rounded to 64 KiB, commit to
pages plus a moving guard. CreateThread size means commitment unless flag
0x10000 requests reservation sizing. Kernel-owned TEB/PEB/shared-page/emergency
allocations cannot be released by public VM operations. Every thread has two
committed emergency pages, used when its normal dispatcher frame cannot fit;
recursive emergency delivery terminates with STACK_OVERFLOW. CONTINUE requires
an outstanding exception, exact selectors, safe flags and readable executable
EIP/writable ESP, and rejects continuation of noncontinuable exceptions.
User-mode SEH traversal/unwind remains f5-05. Initial x87 FCW is 0x027F,
MXCSR 0x1F80, XMM zero. Native templates keep FCW 0x037F. Debug registers are
not writable through CONTEXT; DPMI watchpoints retain their existing path.

The performance counter counts PIT oscillator cycles (1193182 Hz), combining
IRQ epochs, a channel-0 latch, pending IRQ0 and rollover correction under an
IRQ-disabled snapshot. It does not depend on TSC frequency. Shared time uses
a sequence word and split u64 words to avoid torn i386 reads; updated each PIT
IRQ. Identity is 4.10.2222/platform 1, GetVersion high bit set, CSD `" A "`,
DirectX installation identity 7.0a; component capabilities remain separate.

### f5-03 implementation clarifications (2026-10-14)

[Intel SYSENTER](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf)
raises #GP when IA32_SYSENTER_CS is zero, rather than necessarily #UD. The
kernel keeps that MSR zero on SEP-capable CPUs (excluding early family-6
models below 3); Win32 recognizes the faulting 0F 34 instruction and reports
ILLEGAL_INSTRUCTION, while an INT 2E privilege fault remains ACCESS_VIOLATION.
This prevents an unsupported fast gate from entering an uninitialized kernel
address. No SYSENTER gate is installed.

Public Win32 entry points use i386 stdcall (callee stack cleanup), except
cdecl/varargs and explicitly adapted thiscall imports. Callbacks follow their
public convention. EBX/ESI/EDI/EBP are nonvolatile; DF is clear at DLL entry.
BOOL/HRESULT/HANDLE/LONG/pointers are 32 bits, WCHAR is 16 bits, structures use
Windows header packing (normally 8); the kernel transport above is deliberately
all 32-bit words with 4-byte alignment. EDX:EAX carries 64-bit integer returns.
The kernel does not claim a complete public GDI/COM or loader-list header in
f5-03; those remain their owning directives. Native scalar assertions continue
to require the ELF compiler's 12-byte long double; Win32 MSVC has 8-byte long
double and is checked independently without changing native records.

A PIT/PIC snapshot corrects at most one pending IRQ/rollover. The PIC cannot
recover several periods lost while IRQs remain disabled, so QPC clamps a
backwards sample and may undercount such an interval. This is a measurement
limit for the lead's IRQ-latency/T23 gate, not a calibrated TSC fallback.
Shared user pages have identical initial data and private backing in f5-03;
coherent common backing/image section sharing is the f5-04 section-object
integration, while each page is refreshed through the IRQ publication hook.

### f5-03 host validation and probe completion (2026-10-15)

The production mechanisms pass the sequential kernel host suite. The new
host fixture checks eager commitment/NOACCESS/W+X, allocation failures, pins,
region queries, one-shot guards, exact TEB fields, missing-loader rollback,
nested delivery/continue, emergency delivery, invalid continuation isolating a
native peer, and lazy FPU transitions in non-FXSR, FXSR-only and SSE modes.
The production PE structural validator agrees with every generated f5-02
fixture at the structural-header boundary; import/resource/TLS walker failures
remain user-loader work. Frozen layouts also compile for i686 ELF and both
pinned i386 COFF targets; stdcall export decoration is checked independently.

`f5-core`, `w32-exceptions` and `w32-memory` selectors have boot-loader, kernel,
linker and runner registration. `tests/suites/f5-core.json` provides the two
requested T23 cases. The test-only builtin loader executes the unchanged
f5-02 `seh-nested` image, then probes privileged/#BP/#DE/#PF/SYSENTER/INT2E,
#DB, x87 and SSE faults, guard removal, decommit/recommit zeroing, release,
stack growth/overflow recovery and FS/XMM state across a second Win32 thread.
No guest result is claimed here. Stack-overflow exceptions always use the
private emergency stack, even if the lowest committed normal page could fit a
frame. Stack reservations are bounded by the application address space;
commitment remains limited by actual PMM availability, without a new arbitrary
physical-memory cap. Shared system-time arithmetic saturates on FILETIME
conversion overflow. Guest gates and T23 measurements remain lead work.

Header placement: `CIUKI_SYS_W32 = 96` is declared in its own
`enum ciuki_w32_syscall` after the native `enum ciuki_syscall`, which keeps
its frozen 0–77 member list byte-for-byte. Each `f5-core`, `w32-exceptions`
and `w32-memory` run also spawns the native F2 payload in mode `x`
(`xorps xmm0, xmm0`) while the Win32 fixture is still live; the case passes
only if that ELF dies with vector 6/SIGILL (`case=native_sse ud=1`), i.e. the
CR4.OSFXSR policy follows the dispatched task's personality. The new selector
names exceeded the fixed 24576-byte loader image by 28 bytes; the 65-byte
`selector_buffer` moves to loader BSS (beyond the fixed image, inside
`loader_end`), the same hunk f3-20 carries, since both input paths write
every byte before validation.

## f5-05B — Kernel loader integration research (2026-10-19)

Primary references rechecked before implementation:

- [Microsoft PE/COFF](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format):
  retain part A's bounded walkers and refusal names; section backing is supplied
  by f5-04, with private writes for relocations, IAT and TLS indices. A raw
  snapshot is distinct from an image view; short raw tails are zero filled.
- [DLL search order](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-search-order)
  and [DLL entry points](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-entry-point-function):
  preserve the contract's era-specific order and recursive process loader lock;
  dependency notifications and rollback stay in user mode.
- [Exception dispatch](https://learn.microsoft.com/en-us/windows/win32/debug/exception-dispatching)
  and [TEB](https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-teb):
  register the user dispatcher through the frozen syscall, keep the kernel's
  TEB/stack ownership, and convert bootstrap parameters to the public RTL layout.
- Wine 10.0 [loader](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/ntdll/loader.c)
  and [NTDLL build boundary](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/Makefile.in):
  inspected as references only. No Wine Unix companion, server protocol or new
  third-party code is introduced. The audit pin remains unchanged.

Repository comparison: the existing kernel maps an EXE and a test bootstrap;
part A's production ntdll has `/noentry` and a fail-closed CiukiOS backend.
Integration adds a production bootstrap and additive loader/wait-word records.
The native ELF ABI and the existing frozen record layouts remain unchanged.
The host kernel model must exercise the production record validation, VM and
section implementation; observer callbacks are structural evidence, never proof
of executing PE instructions or of hardware qualification.

The Wine helper ABI was also checked against the pinned
[debug header](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/wine/debug.h):
`__wine_dbg_header/output/strdup/get_channel_flags` use cdecl;
`__wine_dbg_write` uses stdcall. Their implementation here is original,
uses bounded diagnostics/per-thread buffers and does not copy Wine code.

The kernel-backed corpus and startup checks are documented in
[the f5-05B validation record](../validation/f5-05b-loader.md). The five-fixture
QEMU case is registered but deliberately unrun. Synchronous spawn preparation
and asynchronous user-mode loader failure remain distinct: a DllMain refusal
is logged and becomes process NTSTATUS, rather than pretending user code ran
before the initial thread started.

The startup error boundary is corroborated by Microsoft's
[CreateProcessA return-value documentation](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa#return-value):
creation can return before initialization completes; missing/failing DLLs then
terminate the child, with the status available through its process object.
Accordingly, kernel preparation refusals roll back atomic spawn, while all
user-loader refusals converge on the protected load diagnostic and child exit
status. No native F2 spawn synchronization protocol is introduced.

Continuation correction for the kernel integration: Microsoft's
[RtlUnwind](https://learn.microsoft.com/en-us/windows/win32/api/winnt/nf-winnt-rtlunwind)
accepts an optional exception record; the pinned Wine 10.0
[i386 implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/signal_i386.c)
constructs STATUS_UNWIND when it is absent and ends in NtContinue. Therefore a
validated W32_CONTINUE cannot require an outstanding CPU delivery. The core
user dispatcher enforces noncontinuable/invalid-disposition rules; the kernel
validates privilege-sensitive context state and restores it, dropping a
pending delivery record when present. This also permits unwinding a handled
noncontinuable exception rather than falsely treating unwind as continuation
of its faulting instruction. Invalid selectors/context still kill only the
calling process. No record size or native ABI changes are needed.

## q3exec — Self-extracting installers: loader view, 16-bit handles, default environment (2026-10-25)

Owner goal: the unmodified Quake III Arena demo installer `Q3ADemo.exe`
(id Software, MindVision Installer VISE 3.x, 48,907,862 bytes,
`third_party/games/q3a-demo-installer/`) runs inside CiukiOS from the desktop
folder "Quake III Arena Demo". QEMU evidence on the image of main 6c876714:
Run reported "could not be started. Exec format error (8)", with no
`[win32] load` record in the serial log.

### Research

- [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format):
  `SizeOfRawData`/`PointerToRawData` locate each section's file data; "the
  attribute certificate and debug information must be placed at the very end
  of an image file ... because the loader does not map these into memory";
  the Certificate Table entry is a file pointer and "these certificates are
  not loaded into memory as part of the image".
- Matt Pietrek, [Peering Inside the PE](https://learn.microsoft.com/en-us/previous-versions/ms809762(v=msdn.10))
  (MSDN, March 1994): the Windows NT and Windows 95 loaders memory-map "the
  appropriate pieces of the file"; `SizeOfImage` runs "up to the end of the
  last section". Bytes after the last section are therefore never part of the
  image on Windows 9x or NT, which is how self-extractors keep a payload there.
- Windows 95 Resource Kit, [How Windows 95 processes Autoexec.bat](https://discmaster.textfiles.com/file/31960/Extra%20Streangth%20Realhelp.iso/doc/win95/source/33bmr4jn.htm?html=true):
  the Autoexec.bat defaults are in IO.SYS, including `tmp=c:\windows\temp`
  and `temp=c:\windows\temp`; a Windows 98 `SET` listing shows the same
  values ([MASM forum](https://masmforum.com/board/index.php?msg=17574)).
- Raymond Chen, [kernel handles are multiples of four](https://devblogs.microsoft.com/oldnewthing/20050121-00):
  the low two bits of kernel handles are zero; handle values are otherwise
  opaque, and Windows reuses a freed table entry.
- The installer itself (host disassembly of the 69,632-byte stub with
  `objdump`, no execution): PE32 GUI, i386, image base 0x400000, file and
  section alignment 0x1000, five sections whose raw data ends at 0x11000, no
  relocations; the last 8 bytes of the file are `ESIV` and the payload offset
  0x11000. The stub calls `GetModuleFileNameA`, `_lopen(OF_READ)`,
  `_llseek(-8, FILE_END)`, reads the trailer and seeks to the payload; it reads
  `TMP`, then `TEMP` (its C runtime `getenv`), else uses `<Windows drive>\TEMP`,
  removes stale `~vis*` directories there, creates `~visNNNN`, unpacks
  `vise32ex.dll` (215,548 compressed bytes, 495,616 bytes; 16-bit big-endian
  words carrying raw deflate) and `English.vlg` into it with `_lcreat`/
  `_hwrite`, then `LoadLibraryA(vise32ex.dll)` and calls its `ViseMain`
  export without checking `GetProcAddress`. The codec keeps both file
  handles in 16-bit fields and sign-extends them (`movswl`) before
  `_hread`/`_hwrite`.

### Findings and decisions

1. Refusing check: `image_snapshot_open` in `src/kernel/proc/fdtable.c`
   refused any executable larger than `CIUKI_ELF_BYTES_MAX` (32 MiB) with
   `-ENOEXEC` before reading it; `w32_spawn` was never reached. Every PE was
   also snapshotted whole, hashed whole by the section cache and copied whole
   into the process for ntdll. Decision: a PE snapshot is its loader view
   (rule in "Accepted images"); the 32 MiB limit bounds the view. The real
   file's view is 69,632 bytes; both the production kernel validator
   (`w32_pe_validate`) and the user-mode mechanism (`sdk/pe`) accept it. A
   view past 32 MiB, and a non-PE file over the limit, are refused with
   `-ENOEXEC` and a `[proc] image refused reason=...` record.
2. Handle values: the kernel encoded `generation << 14 | slot << 2`, so every
   reused slot produced values of 0x8000 or more, which the VISE codec turns
   into invalid handles (the second support file would fail). Decision:
   values are `(slot + 1) * 4` without generation bits, as on Windows; a
   stale value is reused by the next handle of its slot, as on Windows.
3. Environment: a program launched by the native desktop received only the
   native environment (`LC_ALL`, `PATH=/Programs`, `HOME`), so the stub would
   use `C:\TEMP`, which the image does not have (it has `C:\WINDOWS\TEMP`).
   Decision: process start (`sdk/win32/services/start.c`) adds the Windows 98
   IO.SYS defaults `TMP` and `TEMP` = `C:\WINDOWS\TEMP` when absent; an
   inherited value wins. `PATH` stays the native value the loader already
   interprets.
4. Imports (checked against the exports of the DLLs in the 6c876714 image,
   matched by SHA-256 from `build-manifest.json`): the stub's 81 imports
   (`KERNEL32` 74 including the `_l*`/`_h*` family, `USER32` 4, `ADVAPI32` 3)
   all resolve. `vise32ex.dll` has 280 imports from `KERNEL32` (130),
   `USER32` (83, including DDE), `GDI32` (29), `ADVAPI32` (18), `SHELL32` (5),
   `ole32` (5), `VERSION` (3), `comdlg32` (3), `WINMM` (2) and `OLEAUT32`
   (ordinals 161 and 163); only `ADVAPI32!QueryServiceStatus` and
   `ADVAPI32!StartServiceA` were missing, which fails its `LoadLibrary` with
   127 and makes the stub call a null `ViseMain`. Decision: both are exported
   as Windows 98 does, failing with `ERROR_CALL_NOT_IMPLEMENTED` (120).

### Known limits

- fx-accinst removes the former signed-SFX limit: a certificate after a large
  overlay does not enlarge the loader view. The 32 MiB bound still applies
  to headers and section data. Trust consumers must read the original file.
  (fx-peimage, 2026-11-25: the 32 MiB bound now limits only the snapshot; a
  larger view is a demand-paged image section, see "fx-peimage".)
- `vise32ex.dll` also drives the PROGMAN DDE conversation, `dsetup.dll`
  `DirectXSetup`, `RunOnce`, the `Uninstall` key and an `unvise32.exe`
  uninstaller copied to the Windows directory; these use existing contract
  services and are QEMU evidence still to collect.


## q3exec2 — Installer VISE wizard pages and the desktop connection (2026-10-25)

QEMU evidence (lead, image after main d5acb646): the installer starts and
shows its background window and the Welcome page; Enter on Welcome (Next is
the default button) makes the background, the page and the taskbar button
disappear while the process keeps running, reading C: for more than two
minutes. No page follows and no `[win32] exit` record appears. The disk
after the run shows that the install went on without its pages: the
default destination `C:\Q3Ademo` holds the complete `demoq3\pak0.pk3`
(46,853,694 bytes) and the `Extras` help tree up to a zero-length
`Keel.jpg` that was being written when the run stopped (71 files,
47,830,679 bytes, about five minutes of copying).

### Research

- [DialogBoxParamA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxparama):
  the result is the `EndDialog` value; zero when the parent is invalid, -1
  for any other failure (Windows 3.x compatibility).
- [DestroyWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-destroywindow):
  WM_DESTROY/WM_NCDESTROY are sent, owned windows go first, the thread
  message queue is flushed and timers are destroyed; nothing of a destroyed
  window is painted afterwards.
- The installer engine (`vise32ex.dll`, 495,616 bytes, image base
  0x10000000; host disassembly with `objdump`, no execution):
  - The standard screens are table-driven (0x10044c0f). Welcome is
    `DialogBoxParamA(template 10205, owner = background, 0x10049be0)` called
    from 0x1004a1b0; the license page is template 12029 with procedure
    0x1001e080 (called from 0x1001e710). The caller takes 2 (Cancel) as
    abort, 12 (Back) as previous page and every other value, -1 included,
    as Next: a page that cannot be created is skipped silently and the
    script goes on (files are then copied without any visible page).
  - Each page procedure saves its position on WM_DESTROY
    (`GetWindowRect`, `ClientToScreen(GetParent)`) in a global pair whose
    sentinel is 0x8000, restores it in WM_INITDIALOG
    (`ScreenToClient(GetParent)`, `MoveWindow`) and otherwise centres the
    page on its parent, or on the desktop when the parent is hidden
    (0x1002b150). Welcome paints its own bitmap in WM_PAINT.
  - The background window (class procedure 0x10016e00, style 0x00CF0000,
    `CW_USEDEFAULT`, `ShowWindow(SW_SHOWMAXIMIZED)`) grays SC_CLOSE in
    WM_CREATE and ignores it in WM_SYSCOMMAND; script action 0x25 shows or
    hides it. The ownerless "Starting Setup" dialog (template 101) is
    created at 0x10027138 and destroyed at 0x10044969, before the
    background exists.

### Findings and decisions

1. Connection loss. `desk_v3_receive` (`apps/desktop/client.c`) parsed every
   packet against the surface of the window it names and dropped the whole
   connection when parsing failed. A DESK_DAMAGE or DESK_V3_PRESENT for a
   window the desktop had already closed has no surface, so it always
   failed: the desktop then closed every window of the program (background
   included, with its taskbar button) and every later `CreateWindow` and
   `DialogBoxParam` failed, which VISE takes as Next. A host replay of the
   production desktop confirms it (-EINVAL, connection gone).
2. The race that produced such a packet. `u32_destroy` sends DESK_CLOSE and
   pumps while it waits for the answer; `u32_flush` could send the window's
   queued DESK_DAMAGE during that wait, after the DESK_CLOSE. Decision
   (user32, as DestroyWindow on Windows 98): a window being destroyed sends
   nothing more; its queued frame updates are discarded before DESK_CLOSE.
3. Decision (desktop): a frame update (DAMAGE, PRESENT) that is well formed
   for some surface but names a closed window (-ENOENT) or a rectangle
   outside the window's surface (-EINVAL) is a stale update and is refused
   alone, with a RESULT when it carries a request and a
   `[desktop] v3 stale update ...` record (first eight). Malformed packets,
   wrong senders and descriptors still end the connection, now with a
   `[desktop] v3 drop pid=... opcode=... window=...` record.
4. Diagnostics: user32 records the first failed dialog creation
   (`[win32] warning check=dialogbox-create-failed module=user32.dll`) and
   the loss of the desktop connection
   (`check=desktop-connection-lost`), so a skipped page is visible in the
   serial log.
5. Host tests: `tests/host/win32/dialogs` mode `vise` runs a Welcome-like
   page (template 140) and a license-like page (template 141, 10 KiB EDIT
   text) owned by a maximized VISE-style background, with real key input,
   position save/restore and frame flushing, and checks every outgoing
   packet with the desktop's own parser against the surface each window has
   there, including that nothing follows a window's DESK_CLOSE (it fails
   without decision 2). `tests/host/desktop/v3_test.c` `stale_updates`
   covers decision 3.

### Known limits and next steps of the install

The exact packet the QEMU run sent after Welcome is not proven on the host;
the records of decisions 3 and 4 identify it on the next run. After the
license page VISE shows the destination page (default `C:\Q3Ademo`), the
progress page, creates the Program Manager group through the PROGMAN DDE
conversation, may call `dsetup.dll` `DirectXSetup`, writes the `Uninstall`
key and copies `unvise32.exe` to the Windows directory, may add `RunOnce`
and ask for a restart (`ExitWindowsEx`), and ends with its finish page.

## q3exec3 — No message names a closed window (2026-10-25)

QEMU evidence (lead, image of main a347ca76b): the wizard still vanishes
after Next on Welcome. The serial log records
`[desktop] v3 drop pid=6 sender=6 opcode=12 length=20 fds=0 window=0 generation=3`
(opcode 12 is DESK_PONG; generation 3 is the Welcome page, after the
"Starting Setup" dialog and the background), then
`[win32] warning check=dialogbox-create-failed`.

### Cause

The desktop pings every window once a second (`next_ping_ns`). A PING it
queued for the Welcome page just before it read the page's DESK_CLOSE
reaches USER in the same batch as the RESULT and the DESK_CLOSED answer,
while `u32_destroy` waits in `u32_wire`. `u32_event` stored the PING
(`w->ping`), DESK_CLOSED cleared `w->wire` but not `w->ping`, and the end of
`u32_pump` answered the PING with `du3_ui_progress(wire 0, generation 3)`.
`du3_ui_progress` is the only client send that libdeskui does not check
locally with `desk_parse` (`du3_request` refuses a packet the desktop would
refuse), and the desktop's parser refuses window 0 for every per-window
opcode, so the desktop ended the connection, as in q3exec2.

### Decisions

1. user32: DestroyWindow flushes the window's queue (Windows 98 behaviour,
   see q3exec2), so while a window is being destroyed only DESK_CLOSED and,
   until its DESK_CLOSE is sent, DESK_PING are still taken; the PING answer
   is sent only for a live window (wire id and generation set, not
   closing); DESK_CLOSED and `u32_destroy` clear the pending PING. PING
   stays answered while dependents are destroyed because DestroyWindow can
   still fail there (a dependent on another thread cannot be reached) and
   the window lives on; the desktop pings again only after an answer and
   would otherwise mark a pumping window "not responding" after five
   seconds (Codex review of 58c5707bc). A new `closing` state, set just
   before DESK_CLOSE (in `u32_destroy` and in `SetParent` when a top-level
   window becomes a child), makes `u32_wire` refuse every other message for
   that window, so nothing follows its DESK_CLOSE. A window the desktop no
   longer has is never named in another window's message: a new window's
   owner and a WINDOW_ORDER owner are left out, and ordering after such a
   window is dropped (both were refused locally before, failing the call).
2. libdeskui: `du3_ui_progress` refuses window or generation 0 like
   `du3_request` (EINVAL), for every native client too.
3. desktop: the q3exec2 refusal covers every well-formed per-window
   message, not only frame updates. A packet that parses when its window
   and generation are replaced by non-zero values (and, for DAMAGE and
   PRESENT, with the largest surface) names a closed or zero window and is
   refused alone with -ENOENT (-EINVAL for a frame update outside a live
   window's surface), logged as `[desktop] v3 stale update`. A RESULT must
   name a window, so a request naming window 0 gets no answer. Malformed
   packets, another sender, descriptors and HELLO-order faults still end
   the connection.
4. Host tests: the VISE mode of `tests/host/win32/dialogs` makes the fake
   desktop queue a PING for the Welcome page and one for the background
   before the page's DESK_CLOSE RESULT, and DESK_CLOSED after it; exactly
   one PONG, for the background with its serial, may leave USER, and no
   packet names window 0 or a closed window (fails without decision 1).
   `tests/host/win32/user32` (`failed_destroy_ping`) destroys a parent whose
   same-thread dependent closes first, with a PING for the parent queued
   during that close, and whose other-thread dependent cannot be reached
   (the harness refuses that send as the kernel does without queue
   memory): DestroyWindow fails, the parent lives on and its PING is
   answered once, with its own window id.
   `tests/host/desktop/v3_test.c` `stale_updates` sends the logged packet
   (PONG, window 0, generation 3), a PONG with generation 0, a PONG for a
   closed window and SET_TITLE requests naming window 0: all are refused
   alone; a malformed PONG still drops the connection (fails without
   decision 3).

## f7: Quake III Arena demo (2026-10-25)

Owner goal (2026-10-25 19:35, "3D funzionante"): the Quake III Arena demo
(id Software, point release 1.11: `quake3.exe` 864,313 bytes, SHA-256
`2c0dd4d0...8269a3`, and `demoq3/pak0.pk3` 46,853,694 bytes, installed by
`Q3ADemo.exe` to `C:\Q3Ademo`) starts from its Start-menu item and renders
its menus and demos through `opengl32.dll`, windowed and full screen. Host
evidence and the QEMU checklist: `docs/validation/f7-quake3-demo-2026-10-25.md`.

### Research

- The executable (PE32 GUI, MSVC 6 linker, image base 0x400000, 8 MiB stack
  reserve, no relocations), read on the host with `scripts/win32/census.py`
  and `objdump`; no game file enters the repository. Static imports:
  KERNEL32 102, USER32 46, GDI32 10, WINMM 11 (timers, joystick, `midiIn*`),
  WSOCK32 18 by ordinal, ADVAPI32 6, ole32 3 (`CoInitialize`,
  `CoCreateInstance`, `CoUninitialize`, used for Aureal A3D only).
  Dynamic loads: `LoadLibrary("opengl32")` and `GetProcAddress` of the 336
  OpenGL 1.1 functions and 22 `wgl*` names, `wglGetProcAddress` of
  `glActiveTextureARB`, `glClientActiveTextureARB`, `glMultiTexCoord2fARB`,
  `glLockArraysEXT`, `glUnlockArraysEXT`, `wglSwapIntervalEXT` and the 3Dfx
  gamma pair; `dinput.dll!DirectInputCreateA`; `dsound.dll!DirectSoundCreate`
  (0x442560: on DSERR_ALLOCATED it waits 3 s and retries once, then runs
  without sound); `3dfxvgl` only after opengl32 failed.
- id Software's GPL release of the same code base,
  [Quake-III-Arena code/win32](https://github.com/id-Software/Quake-III-Arena/tree/master/code/win32):
  `win_glimp.c` `GLW_ChoosePFD` rejects every format with
  `PFD_GENERIC_FORMAT` unless `r_allowSoftwareGL` is set (the 1.11 binary
  does the same at 0x461290), needs a depth of at least 15 bits and retries
  without stencil; `GLW_SetMode` reads `GetDeviceCaps(GetDC(GetDesktopWindow()),
  BITSPIXEL/HORZRES/VERTRES)` and shows "Low Desktop Color Depth" when the
  depth is below 15 or exactly 24, then calls
  `ChangeDisplaySettings({640x480}, CDS_FULLSCREEN)` and creates a
  `WS_POPUP|WS_VISIBLE|WS_SYSMENU`, `WS_EX_TOPMOST` window at 0,0 (when CDS
  fails it tries the `EnumDisplaySettings` list, then a captioned window);
  `win_gamma.c` uses hardware gamma (with overbright bits) only when
  `GetDeviceGammaRamp` succeeds; `win_wndproc.c` ignores WM_DISPLAYCHANGE
  in full screen.
- Microsoft documentation: [ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
  ("CDS_FULLSCREEN: the mode is temporary in nature"; NULL with flags 0
  returns to the registry mode; CDS_UPDATEREGISTRY that cannot be stored
  returns DISP_CHANGE_NOTUPDATED; CDS_TEST only tests),
  [EnumDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaysettingsa),
  [DEVMODEA](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-devmodea),
  [SetDeviceGammaRamp](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setdevicegammaramp)
  ("succeeds only for devices with drivers that support downloadable gamma
  ramps in hardware"; three arrays of 256 WORDs, red, green, blue),
  [GetDeviceGammaRamp](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdevicegammaramp),
  [GetDeviceCaps](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdevicecaps),
  [PIXELFORMATDESCRIPTOR](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor)
  ("PFD_GENERIC_FORMAT: the pixel format is supported by the GDI software
  implementation ... If this bit is clear, the pixel format is supported by
  a device driver or hardware"),
  [CloseWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-closewindow)
  ("Minimizes (but does not destroy) the specified window"),
  [EnumSystemLocalesA](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-enumsystemlocalesa).
- 64-bit division: H. S. Warren, *Hacker's Delight*, 2nd ed., 9-5
  ("Unsigned Doubleword Division from Long Division").

### Findings

1. Load: the image's DLLs lacked four static imports, so the loader refused
   the executable (error 127): `GDI32!GetDeviceGammaRamp`,
   `GDI32!SetDeviceGammaRamp`, `USER32!CloseWindow`,
   `KERNEL32!EnumSystemLocalesA`. `USER32!ChangeDisplaySettingsA` and
   `EnumDisplaySettingsA` were W21 typed failures (-1, FALSE), so the game
   could only run windowed.
2. Every pixel format carried `PFD_GENERIC_FORMAT`: Quake III refused all of
   them ("...no hardware acceleration found") and stopped with "could not
   load OpenGL subsystem".
3. `GetDeviceCaps` of the screen DC (`GetDC(NULL)` is a memory DC) reported
   the 1x1 monochrome default bitmap: depth 1, size 1x1. Quake III asked
   "Low Desktop Color Depth" before every mode set (observed on the H1 host
   run), and any program reading the display depth from a screen, window or
   memory DC got the surface's values instead of the display's.
4. The i386 64-bit division helpers (`__aulldiv`/`__aullrem`, and through
   `gdi_sdiv` `__alldiv`/`__allrem`) were a 64-iteration shift-and-subtract
   loop. The software renderer divides in 64 bits per pixel: 81% of the CPU
   time of the main menu went to `k32_udiv` (H1 host profile).
5. A program opened from Files or the desktop, or from a shortcut without
   "Start in", inherited the desktop's directory (`C:\`); Quake III reads
   `demoq3` from its current directory (`fs_basepath` = `_getcwd`).
6. The full-screen path already existed: a borderless `WS_POPUP` GL window
   takes the DirectDraw display lease on its first `SwapBuffers`
   (`opengl32/present.c`, `user32/display.c`, kernel `W32_DISPLAY_FRAME`),
   and the kernel switches to the exact mode or a 1-3x multiple
   (`ciuki_present_choose_mode`).

### Decisions

| DLL | Function | CiukiOS behaviour |
| --- | --- | --- |
| GDI32 | `DescribePixelFormat` | The four formats (24/16-bit colour, double/single buffered, 16-bit depth, no stencil) no longer set `PFD_GENERIC_FORMAT`: they belong to the system OpenGL driver (opengl32 over the 3D driver model, software or hardware), not to a GDI generic implementation. |
| GDI32 | `GetDeviceCaps` | For a non-printer DC (screen, window, memory) HORZRES, VERTRES, BITSPIXEL and the caps derived from them (HORZSIZE, VERTSIZE, NUMCOLORS, RASTERCAPS, SIZEPALETTE, NUMRESERVED, COLORRES, DESKTOPVERTRES/HORZRES) report the display through USER's `w32_user_display_caps` (cached 250 ms): width and height of the physical mode, 8 or 16 bits as is, 24 and 32 as 32 (every window surface is XRGB8888, and 24 would trigger the games' "low depth" paths). An explicit `w32_gdi_set_desktop` keeps priority; without USER the old values remain. |
| GDI32 | `GetDeviceGammaRamp`, `SetDeviceGammaRamp` | A display DC and a 768-WORD ramp; succeed only while USER reports a full-screen mode set by this process (`w32_user_display_mode`) and a presenter has registered that it applies the ramp on its lease (`w32_gdi_gamma_presenter`); otherwise FALSE with ERROR_NOT_SUPPORTED (50), as a Windows 98 board without downloadable ramps. Get returns the current ramp (identity until Set); Set stores it and advances the serial that `w32_gdi_gamma` returns with the ramp. The presenter is opengl32 (f7-08, merged the same day): `present.c` binds both seams by name from gdi32 (`bind_gamma`), registers at `wglMakeCurrent` of a full-screen-capable window (`gl_prepare_present`, before Quake III probes the ramp), unregisters when it releases presentation, and sends `W32_DISPLAY_GAMMA` with the lease token and generation before a frame whenever the ramp serial or the lease changed; a refused record fails that swap and is retried with the next frame. So in full screen `GetDeviceGammaRamp` returns TRUE and Quake III runs with hardware gamma and overbright bits ("GAMMA: hardware w/ 1 overbright bits"); windowed, or without a GL context on a full-screen window, both calls return FALSE/ERROR_NOT_SUPPORTED and the program keeps its software gamma. |
| USER32 | `ChangeDisplaySettingsA` | DEVMODEA (dmSize 124..156; dmFields DM_PELSWIDTH, DM_PELSHEIGHT, DM_BITSPERPEL, others ignored; missing fields take the current mode, 15 bpp is 16). A mode is valid under the DirectDraw rule: 8/16/32 bpp, a hardware size or a logical size the presenter scales (320x200 ... 1024x768), with a 16/32-bit hardware mode at least that large. Flags 0 or CDS_FULLSCREEN record a process-scoped full-screen mode and return DISP_CHANGE_SUCCESSFUL; nothing is sent to the desktop: the borderless window's first frame takes the lease, which switches the physical mode. CDS_TEST validates only. CDS_UPDATEREGISTRY, CDS_GLOBAL, CDS_SET_PRIMARY, CDS_NORESET: DISP_CHANGE_NOTUPDATED (the Display control panel owns the desktop mode). Unknown flags or FULLSCREEN with UPDATEREGISTRY: DISP_CHANGE_BADFLAGS; short DEVMODE: DISP_CHANGE_BADPARAM; invalid mode: DISP_CHANGE_BADMODE. NULL clears the record. No WM_DISPLAYCHANGE: the composed desktop does not change mode. `ChangeDisplaySettingsW` stays a Windows 9x typed failure (-1, error 120). |
| USER32 | `EnumDisplaySettingsA` | Device NULL, "DISPLAY" or `\\.\DISPLAY1`; ENUM_CURRENT_SETTINGS returns the process's full-screen mode while set, else the physical mode; ENUM_REGISTRY_SETTINGS the physical mode; indexes 0.. list the modes ChangeDisplaySettingsA accepts by bpp, width, height, all at 60 Hz (dmFields BITSPERPEL, PELSWIDTH, PELSHEIGHT, DISPLAYFLAGS, DISPLAYFREQUENCY; dmSize and dmDriverExtra are the caller's). Past the last mode: FALSE (ERROR_NO_MORE_FILES). |
| USER32 | `CloseWindow` | Minimizes a top-level window (`ShowWindow(SW_MINIMIZE)`), returns TRUE; a child window: FALSE; an invalid handle: FALSE, ERROR_INVALID_WINDOW_HANDLE. |
| USER32 | `w32_user_display_caps`, `w32_user_display_mode` | Private value-only seams for GDI (above). |
| KERNEL32 | `EnumSystemLocalesA` | LCID_INSTALLED and LCID_SUPPORTED call the procedure with "00000409" then "00000410" (the locales `IsValidLocale` accepts), stopping when it returns FALSE; LCID_ALTERNATE_SORTS adds none; both INSTALLED and SUPPORTED, or unknown bits: ERROR_INVALID_FLAGS; no procedure: ERROR_INVALID_PARAMETER. |
| runtime | `__aulldiv`, `__aullrem`, `__alldiv`, `__allrem` | `k32_udiv`/`k32_urem` use DIVL: one when the dividend's high half is below a 32-bit divisor, two otherwise, one plus a correction for divisors of 2^32 and more; a zero divisor keeps the former result (all ones, remainder n). Used by opengl32, gdi32, ddraw and kernel32. |
| desktop | `/System/Win32/shell-launch` | A PE started without a directory starts in its own folder, as Windows Explorer starts a program opened from a folder. A shortcut with "Start in" (VISE `AddItem` defdir, IShellLink working directory) keeps it. |

Full screen follows the DirectDraw model: the program's mode is the lease
of its borderless window, not a desktop mode change. `ChangeDisplaySettings`
succeeds for a mode the lease can show; while the program has focus its
frames go to `W32_DISPLAY_FRAME` and the kernel scans them out at that mode
(exact, or the smallest scaled or enclosing mode, centred); Alt+Tab, the
Start menu or a focus change revoke the lease and the desktop regrants it
when the window regains focus. A captioned (windowed) GL window stays on
the composed path (`StretchDIBits` + DESK_V3_PRESENT). DOS full screen and
the Win32 lease exclude each other in the kernel, unchanged.

### Host evidence: the H1 game mode

`tests/host/win32/installers/h1_game.c` adds a `game-exec` mode to the
confined i386 H1 adapter (installer services plus a stand-in desktop with
window surfaces, focus and the lease, the thread message queue, the
display query, `W32_DISPLAY` frames, a CPU sampler and executable heap
pages, as Windows 98 without NX: the game's QVM compiler runs code it
writes to the heap). `tests/host/win32/installers/test_quake3.py` runs the
unmodified `quake3.exe` on this tree's production DLLs to the main menu,
takes Quake III's own screenshot and checks the console log, the presented
frames and the menu's pixels; it skips without the (never committed) game
tree. Threads stay unavailable there, so DirectSound reports "failed" and
the run is silent; sound is covered by the dsound host tests and QEMU.

The game mode also measures the program's OpenGL use: after
`opengl32.dll`'s `DLL_PROCESS_ATTACH` it redirects the mapped image's
export table to counting thunks (written into the image's `.reloc`
section, dead after the load, because `GetProcAddress` accepts only RVAs
inside a section) and wraps `wglGetProcAddress` so the extension entry
points are counted too; the report lists calls per name, the SIGPROF
samples per 64-byte block and the frames presented. The menu test checks
the profile's shape (vertex arrays locked with `glLockArraysEXT`, one
`glDrawElements` per surface, one `glReadPixels` for the screenshot); the
opt-in timedemo test (`CIUKI_Q3A_TIMEDEMO`) records the console's frames
per second of `demo001` and the per-call profile of the arena.

### Known limits and next steps

- opengl32: of the 13 `wgl*` names Quake III asks for, main exports the
  five format/swap delegates since f7-08 (`opengl32/wgl_formats.c`:
  `wglChoosePixelFormat`, `wglDescribePixelFormat`, `wglGetPixelFormat`,
  `wglSetPixelFormat`, `wglSwapBuffers`); the eight layer-plane,
  copy-context and font-outline names (`wglCopyContext`,
  `wglCreateLayerContext`, `wglDescribeLayerPlane`,
  `wglGetLayerPaletteEntries`, `wglRealizeLayerPalette`,
  `wglSetLayerPaletteEntries`, `wglSwapLayerBuffers`, `wglUseFontOutlinesA`)
  stay absent. Each is logged once as `missing-export` at load and Quake
  III keeps a NULL pointer: the ICD path (`GLW_StartOpenGL` with
  `opengl32`) never calls them, only a standalone 3Dfx-style driver path
  would.
- Renderer speed: before f7-08 the per-pixel 64-bit arithmetic of
  `sdk/libgl/software/renderer.c` dominated the arena profile (host
  timedemo at 640x480: `sw_triangle` 34.5%, `k32_urem` 30.3% from
  `coordinate()`'s GL_REPEAT `int64 % 65536`, `k32_udiv` 9.5%,
  `sample_level` 4.0%; `demo001` at 1.8 frames/s at 640x480, 5.2 at
  320x240, the menu at 12). f7-08 replaced the wrap by a mask and the
  per-channel divisions by specialized spans; the figures after the merge
  are in the validation record.
- Merged with f7-08 (2026-10-25 evening): `sdk/win32/gdi32/pixelformat.c`
  keeps main's ten descriptors (XRGB/RGB565 pairs with D16/S0, D24/S0,
  D16/S8, D24/S8, none `PFD_GENERIC_FORMAT`) and this change's gamma-ramp
  block. In the host model GDI's two seams are weak definitions, so the
  opengl32 tests' counting stand-ins (`tests/host/win32/gl/transport.c`)
  take precedence there while GDI's own tests use the real ones. Quake III's
  first `GLW_ChoosePFD( 32, 24, 8 )` now succeeds (format 9), so the menu
  test expects `PIXELFORMAT: color(32-bits) Z(24-bit) stencil(8-bits)` and
  `GAMMA: hardware`.
- `r_smp 1` would swap from a second thread, which `w32_user_gl_target`
  refuses (owner thread only); the default is 0.
- Quake III's `r_mode` table (`code/renderer/tr_init.c`): 0 320x240,
  1 400x300, 2 512x384, 3 640x480, 4 800x600, 5 960x720, 6 1024x768,
  7 1152x864, 8 1280x1024, 9 1600x1200, 10 2048x1536, 11 856x480. Under
  the mode rule above, 0-4 and 6 are accepted on a 1024x768 display (0-2
  through the presenter's scaling), 5 and 7-11 return
  `DISP_CHANGE_BADMODE` and Quake III falls back through
  `EnumDisplaySettings` to a captioned 640x480 window ("...calling CDS:
  failed, ...trying next higher resolution" is the game's own text).
- The H1 game mode has no threads, network or audio device; QEMU is the
  evidence for DirectSound, DirectInput with real input, and winsock.

## q3exec4 — Wizard pages: destination read, hidden controls, placement (2026-10-25)

QEMU evidence (lead, image of main 50a843517, serial
`build/lead-scratch/q3-serial-102.log`, screenshots of the run): the whole
wizard runs (Welcome, license, Choose Destination Location showing
`c:\Q3Ademo`, Ready To Install, Setup copying, Finished) and the Start menu
group is created, but the copy page shows `Copying file: \requirements.txt`,
the uninstall log lists only `0=\quake3.exe` and `1=\requirements.txt`, the
Finished page shows check boxes labelled `IDS_OPTION1` and `IDS_OPTION2`,
the Ready To Install page an empty "Current settings" box, and every page
opens 9 pixels right and 72 pixels lower than the one before (Welcome at
240,253, Finished at 276,540 with its buttons under the taskbar).

### Research

- [WM_DESTROY](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-destroy):
  "This message is sent first to the window being destroyed and then to the
  child windows (if any) as they are destroyed. During the processing of
  the message, it can be assumed that all child windows still exist."
  [DestroyWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-destroywindow)
  destroys owned windows first. Wine's `DestroyWindow` does the same:
  owned windows, then `WM_DESTROY` to the window and recursively to its
  children, then `WM_NCDESTROY` from the children up.
- [Window Features, Window Visibility](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#window-visibility):
  the system does not draw a hidden window, and a child window is hidden
  while its parent is hidden.
- `vise32ex.dll` (host disassembly, no execution):
  - Choose Destination Location (template 108, procedure 0x1000bab0) fills
    edit control 1006 in WM_INITDIALOG and reads it back in **WM_DESTROY**
    (0x1000bbc2: `GetDlgItemTextA(hDlg, 1006, buf, 259)` when Next ended
    the page) into the destination variable (0x1002fc70).
  - Finished (template 12033, procedure 0x1000fa10) sets each option check
    box (1023-1025) from the script or hides it with
    `ShowWindow(GetDlgItem(hDlg, id), SW_HIDE)` when the label is empty
    (0x1000feff); the Quake III demo script leaves all three empty. Ready To
    Install (template 12032, 0x1001f1df) hides the "Current settings" label
    and box the same way when the script does not ask for them.
  - Files are written with `_lcreat`/`_lwrite`; directories are created one
    component at a time with `CreateDirectoryA` (0x100477c0).
- `apps/desktop/client.c` `v3_place`/`v3_configure`: CREATE and PLACE give
  the frame origin (`desk_frame`), CONFIGURE answers with the content origin
  (`desk_content`: frame + border 3, title 24).

### Findings and decisions

1. Destination empty. `u32_destroy` destroyed child windows before sending
   `WM_DESTROY` to the dialog (directive f5-10A, item 1, asked for
   "WM_DESTROY children first"), so VISE's `GetDlgItemTextA(1006)` found no
   control and stored an empty destination: files were installed under the
   root of C: (`\quake3.exe`). Decision, as documented for Windows: owned
   windows are destroyed first (the only phase that can still fail and keep
   the window), then the window's `WM_DESTROY` while its children exist,
   then each child (its own `WM_DESTROY` ... `WM_NCDESTROY`), then the
   window's `WM_NCDESTROY`. This corrects the f5-10A wording, which the
   Microsoft documentation contradicts.
2. Copy stopping after `requirements.txt`. It follows from 1: with an empty
   destination every file in a subdirectory of the product folder
   (`demoq3\pak0.pk3`, `Extras\...`) was skipped, while the two files of the
   folder itself went to `C:\`; the kernel creates rooted directories such
   as `\demoq3\` and opens files in them correctly (checked on the real VFS
   of `tests/host/win32/kernel32_files.c`). The silent install of the same
   image, whose destination stayed at the script default `c:\Q3Ademo`,
   installed the complete `demoq3\pak0.pk3` (46,853,694 bytes) and the
   Extras tree with the same file calls, so no file-API change is made.
3. `IDS_OPTION1`/`IDS_OPTION2` on the Finished page (and the empty "Current
   settings" box). The labels are the template placeholders of check boxes
   VISE hides. USER sent `WM_PAINT` to every window with an update region,
   hidden ones included, and a child's DC drew into its root surface whether
   or not the child was visible: the controls painted themselves after the
   dialog was shown. Decision: a child window is painted only while it and
   its ancestors are visible (`u32_paintable`: no `WM_PAINT`, no `QS_PAINT`,
   `UpdateWindow` does nothing, and its DC has an empty visible region);
   hiding a visible child (`ShowWindow(SW_HIDE)`, `SWP_HIDEWINDOW`)
   invalidates the parent area it leaves. Top-level windows keep painting
   their own surface while hidden (it is their first frame when shown).
4. Pages creeping down the screen. USER sent the content origin in CREATE
   and PLACE while the desktop takes the frame origin there, so every
   placement round trip (MoveWindow, ShowWindow, ...) moved a captioned
   window by its frame (3, 24); VISE reopens each page where the previous
   one was, so the drift added up. Decision: CREATE and PLACE carry the
   frame origin (`u32_frame_origin`), the inverse of what CONFIGURE reports.
5. Host tests (VISE mode of `tests/host/win32/dialogs`, fixtures 142 and
   143): the destination page reads `c:\Q3Ademo` from its edit control in
   `WM_DESTROY` (fails without 1); the Finished page leaves no pixels of its
   three hidden check boxes and none of a static hidden after painting
   (fails without 3); with the fake desktop answering CREATE and PLACE as
   `v3_place`/`v3_configure` do, the license page reopens exactly where the
   Welcome page was (fails without 4). `tests/host/win32/user32` checks the
   destruction order (parent `WM_DESTROY`, child `WM_DESTROY` and
   `WM_NCDESTROY`, parent `WM_NCDESTROY`); the dialog template test now
   shows its modeless dialog (no `WS_VISIBLE`) before expecting its
   controls to paint.

### Codex review of the change (five P2, no P1)

1. A popup that a child creates in its `WM_DESTROY`, owned by the window
   being destroyed, outlived its owner (the desktop dropped it with the
   owner's window while USER kept its handle). Decision: after the
   window's `WM_NCDESTROY`, USER destroys owned windows again, and the
   child and late-owned passes repeat until none is left; a dependent whose
   destruction fails there is released (never leaked).
2. Hiding a control under a `WS_CLIPCHILDREN` parent left its pixels over
   an overlapping sibling (the parent neither repaints there nor
   invalidates its children). Decision: hiding exposes the visible siblings
   and their children under the vacated rectangle directly.
3. `SetWindowPos` with a move or a size and `SWP_HIDEWINDOW` exposed the new
   rectangle. Decision: the rectangle the window occupied before the call.
4. `SWP_SHOWWINDOW` without a move or size left a control painted earlier,
   then hidden, blank. Decision: a window shown by `SetWindowPos` or
   `ShowWindow` is invalidated whole, its children too.
5. A `WM_PAINT` handler that hid its window kept drawing through its DC.
   Decision, as Wine updates busy DCs: `struct u32_gdi` gains a v3 tail,
   `visible(HDC, rects, count)`, and hiding a window empties the visible
   region of the DCs it (if a child) and its children still hold;
   `u32_set_gdi` accepts tables of versions 1 to 3.

Each has a regression in `tests/host/win32/user32/user32_test.c`
(`review_round2`, and the production `visible` tail in
`test_production_gdi`) that fails without its fix.

### Known limits

- The frame origin assumes the desktop's default frame metrics (border 3,
  title 24), as the CONFIGURE handler already does; a theme with other
  metrics would still shift windows.
- Moving a visible child (without hiding it) does not yet invalidate the
  parent area it leaves.
## t23close — The desktop's close button is SC_CLOSE (2026-10-25)

T23 evidence (image c42f556e, `docs/validation/t23-win32-hang-shutdown-2026-10-25.md`):
four Quake III Arena demo installers; "closing does nothing".

### Research

- [WM_SYSCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand):
  "A window receives this message when the user chooses a command from the
  Window menu ... or when the user chooses the maximize button, minimize
  button, restore button, or close button"; SC_CLOSE "Closes the window";
  "DefWindowProc ... carries out the window menu request for the predefined
  actions" (for SC_CLOSE it sends WM_CLOSE, as user32's DefWindowProc does).
- [WM_CLOSE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-close):
  sent "as a signal that a window or an application should terminate";
  DefWindowProc calls DestroyWindow.
- The installer engine (host disassembly of `vise32ex.dll`, see q3exec2):
  the background window's procedure (0x10016e00) grays SC_CLOSE with
  `EnableMenuItem(GetSystemMenu(h, FALSE), SC_CLOSE, MF_GRAYED)` in WM_CREATE,
  returns 0 for WM_SYSCOMMAND SC_CLOSE and passes every other message,
  WM_CLOSE included, to DefWindowProc.

### Decision

user32 delivered the desktop's `DESK_CLOSE_REQUEST` (title button, Alt+F4,
the task button's Close, End Task) as a posted WM_CLOSE, which Windows never
sends for the close button. The installer background then reached
DefWindowProc and was destroyed with its owned wizard page, and the engine
went on without a window. user32 now posts WM_SYSCOMMAND SC_CLOSE, so the
program decides as on Windows 98; a window whose system menu has Close
grayed or disabled, or whose class has `CS_NOCLOSE` (0x200), declines at
once (`CLOSE_ACK 0`) without a message. A window that survives the SC_CLOSE
dispatch declines as after WM_CLOSE (G3). End Task keeps ending such a
program through the desktop's HungAppTimeout dialog
(`docs/design/desktop-shell.md`, amendments after c42f556e).

### Host test

`tests/host/win32/user32` `test_desktop_close`: a window that ignores
SC_CLOSE survives the close request, sees WM_SYSCOMMAND SC_CLOSE and no
WM_CLOSE, and declines once; with Close grayed the request declines at once
and nothing is dispatched; enabled again, the request destroys the window.
It fails on the previous user32 (`USER CHECK ... error 1400`: the window was
destroyed).

## fx-q3vise — ShellExecute(Ex) of a folder: the end of the VISE install (2026-10-27)

T23 evidence (image 6c3b7800, private BOOT1.LOG): the Quake III Arena demo
installer (`Q3ADemo.exe`, Installer VISE 3.x, pid 7) copied the game, logged
`stub kernel32.dll!FindActCtxSectionGuid` and then ran without pumping
messages until the owner ended it ("not responding", End Task 27 s later).
No child process was created. The user page-fault count rose by about 7,000
per second for the whole hang (snapshots 22–27), against 270 per second during
the copy; a QEMU run of the same installer (lead-scratch `q3-serial-102`) went
through the same phase in about 60 s (4 million faults) and then showed the
Finished page.

### Host reproduction

The original installer runs on the H1 adapter in game mode
(`tests/host/win32/installers/h1_game.c`, options `+set ciuki_installer`):
the stand-in desktop presses Enter (Y on the licence page) on each untitled
wizard page that stays unchanged for 4 s. With the production builtins, the
reused Wine DLLs and the w32srv registry of the image, the copy ran from
21 s to 33 s and the progress page then stayed frozen for 51 s: ten cycles of
5.1 s, 710,110 w32srv requests, the CPU busy, the installer reading none of
the Enter presses. SIGPROF samples and the stack words of sampled kernel
records (`+set ciuki_installer_stacks 1`, mapped to modules and exports
offline) put the loop in the engine `vise32ex.dll` (extracted to
`C:\WINDOWS\TEMP\~vis0000`), ViseMain+0x3930 (0x10047ff0):

```
SHELLEXECUTEINFOA e = {cbSize 60, fMask 0, lpFile = folder, nShow SW_SHOW};
ShellExecuteExA(&e);                       /* result not checked */
for (end = GetTickCount() + 5000; GetTickCount() < end; )
    if (FindWindowA("CabinetWClass", folder) ||
        FindWindowA("CabinetWClass", <name part of folder>)) break;
```

called through a one-argument stub of the script engine (0x1004abf0) once per
shortcut created, with the shortcut's Start-menu folder (ten shortcuts in
`Quake 3 Arena Demo`, `...\Extras` and `...\Extras\Help`). The window created
and destroyed in each cycle is the COM apartment window of the engine's
`CoInitialize`/`CoUninitialize` around each `IShellLink` (Wine combase
`apartment_createwindowifneeded`); `FindActCtxSectionGuid` is Wine combase's
activation-context lookup in `CoGetClassObject`, a stub that returns FALSE
(Windows 98 has no activation contexts), after which the registry
`InprocServer32` path creates the shell link as before.

### Research

- [ShellExecuteA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellexecutea):
  "To open a folder, use either of the following calls:
  `ShellExecute(handle, NULL, <fully_qualified_path_to_folder>, NULL, NULL, SW_SHOWNORMAL);`
  or ... `"open"`"; "To explore a folder ... `"explore"`"; "If lpOperation is
  NULL, the function opens the file specified by lpFile. If lpOperation is
  "open" or "explore", the function attempts to open or explore the folder";
  ShellExecute "uses an open Explorer window rather than launch a new one".
- [The Old New Thing, 2015-06-19](https://devblogs.microsoft.com/oldnewthing/20150619-00/?p=45341)
  ("Why does the class name for Explorer change depending on whether you open
  it with /e?"): in Windows 95 plain folder windows had the class
  `CabinetWClass` and Explore-mode windows the other class (the shipped name
  is `ExploreWClass`); programs found Explorer's window "by doing a
  FindWindow for CabinetWClass", which is why the names were kept.
- Explorer titles a folder window with the folder's name; the full path only
  with Folder Options "Display the full path in title bar" (off by default).
  The engine accepts both titles.
- CiukiOS before: `sdk/win32/shell/execute.c` mapped every target through
  its extension's class; a folder has none, so ShellExecuteEx failed with
  ERROR_NO_ASSOCIATION and nothing could ever answer the engine's FindWindow.
  `FindWindowA` (`sdk/win32/user32/windows.c`) costs two w32srv requests per
  top-level window in the system, each with a 70.7 KB reply buffer
  (`u32_directory`, `W32R_MAX`): the five-second polls were the T23 fault
  storm.

### Decisions

- ShellExecute(Ex) A/W with no verb, "open" or "explore" on an existing
  directory opens it as Windows 98 does: Files (CiukiOS's Explorer) shows
  the folder, and the shell keeps, per folder opened by the process, a
  hidden top-level window of class `CabinetWClass` (`ExploreWClass` for
  "explore") titled with the folder's name, so `FindWindow`/`IsWindow` answer
  as with Explorer's window. A second open of the same folder reuses that
  window and starts nothing (Explorer activates its window). hInstApp is
  greater than 32 and hProcess NULL (no process was started for the caller).
- Files is started by the desktop: user32 `CiukiShellOpenFolder(window,
  path)` sends `DESK_V3_LAUNCH "files" <POSIX folder path>` (UTF-8, at most
  `DESK_ARG_MAX` bytes, never truncated) on that window's wire, and the
  desktop accepts it from a window that carries a Win32 HWND for an absolute
  path without empty, "." or ".." components or control characters
  (`desk_folder_argument`); every other program, option or path stays
  `-EPERM`. Drives map as in Files (C: is `/`, X: is `/mnt/x`). A refusal
  fails the ShellExecute call (the window is destroyed); a drive root or a
  UNC folder keeps the earlier refusal.
- The engine's FindWindow loop now ends at its first iteration: on the H1
  host the end of the install (first folder to the Finished page) takes
  2.3 s instead of 51 s and 2,620 w32srv requests instead of 710,110; three
  Files launches are requested, one per folder.

### Host tests

- `tests/host/win32/installers/test_quake3.py` `Quake3InstallerTests`: the
  original installer from its Welcome page to `TERMINATE 0`, the installed
  game (quake3.exe 1.11, pak0.pk3), the ten Start-menu shortcuts, the three
  folder launches, the end of the install under 10 s and fewer than 50,000
  w32srv requests. On the previous DLLs the same run made no launch,
  needed 51 s and 710,110 requests.
- `tests/host/win32/installers/shell_test.c` (`test_installers.py`): folder
  open, title and class, reuse, explore, another drive, a refusing desktop,
  "print", a drive root and a missing folder.
- `tests/host/win32/user32` `test_shell_folder`: the launch packet, UTF-8,
  the desktop's refusal, the length bound and the window checks.
- `tests/host/desktop/window_model_test.c` row `fx-q3vise Win32 folder opens
  Files`: refusal without a Win32 HWND, for options, relative and traversal
  paths and other programs; Files opened with the folder as its argument.

### Known limits

- The stand-in window belongs to the calling process and ends with it; a
  Files window the user opened on the same folder is not reused.
- `FindWindow`/`EnumWindows` still cost two w32srv round trips per window
  with a W32R_MAX reply buffer each (unchanged here); `GetTickCount` is a
  kernel record per call (6.5 million records from the VISE stub's own
  start-up and exit polling on the H1 host). Both are performance items for
  a later directive.
- A message-only window (`HWND_MESSAGE`, used by Wine combase for the
  apartment window) is created as a hidden top-level window with a desktop
  wire; Windows 98 has no message-only windows.

## Amendment fx-q3msg (2026-11-20): queue status page and the desktop during a lease

### Evidence

T23 boot 36 (build `cc274f922cd9`), Quake III (pid 90) in game, `[3d] ops`
per second: `260.8` (W32_MESSAGE MARK) 1050-1550, `65535.64`
(CHANNEL_RECV) 460-700, `65535.61` (INPUT_READ) 390-590, `512.9`
(W32_SVC_SESSION) 380-580, `260.2` (GET) 370-560, `260.7` (SELECT)
330-500; 5,800-6,500 kernel calls a second in all. An empty PeekMessage
made seven to nine kernel calls: SESSION, GET (sent messages), the desktop
channel read, the lease input read, two or three MARKs, SELECT and
INPUT_IDLE. The desktop main thread (`[3d] tasks d:desktop#48`) used 27-33
user and 7-12 kernel ms/s with no input and up to 97/21 with input, at
25-30 loop turns a second, during the lease.

### Sources

- Wine 10.0 `dlls/win32u/message.c` `check_queue_bits` and `peek_message`
  (https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/win32u/message.c;
  read through the mirror raw.githubusercontent.com/wine-mirror/wine/wine-10.0):
  the client reads its queue's `wake_mask`, `changed_mask`, `wake_bits`
  and `changed_bits` from shared memory under a sequence lock and makes no
  `get_message` server request when no bit of the filter is set and no
  changed bit would be cleared; the request is still made when the last
  real one is 3000 ms old ("avoid hung queue"). `NtUserPeekMessage` then
  calls `flush_window_surfaces(TRUE)` and `NtYieldExecution()` on an empty
  queue.
- Wine 10.0 `server/protocol.def` `queue_shm_t`, `shared_object_t` (`seq`:
  odd while the server writes) and `server/queue.c` `set_queue_bits`,
  `clear_queue_bits` (the server writes the shared bits inside
  `SHARED_WRITE_BEGIN/END`); `dlls/win32u/winstation.c` `get_shared_queue`
  (the reader's sequence-lock retry).
- Microsoft Windows 98 Resource Kit, chapter 25 "Win32-based Applications"
  (each Win32 application has its own message queue) and chapter 28 "User"
  (asynchronous input: the raw input thread passes each message to the
  appropriate thread's queue). The Resource Kit does not describe how
  PeekMessage checks the queue; Wine is the implementation reference.

### Decisions

1. Every Win32 process maps one read-only page at `CIUKI_W32_QUEUE_STATUS`
   (`0x7FFE1000`, `struct ciuki_w32_queue_status` in `abi.h`), a private
   section released with the process. The kernel owns it: one record per
   thread that has a message queue (`queued` QS classes of queued records,
   WM_QUIT counted as QS_POSTMESSAGE; `synthetic` MARK bits; `changed`
   bits; `services` = a session, font or shell latch) and process flags
   (`DESKTOP`: the desktop endpoint could return a message or the
   hang-up, or the kernel cannot tell; `LEASE`: routed lease input waits;
   `IDLE`: input-idle latch set and launch feedback over). The program
   cannot write, protect, free or allocate over it.
   The [routed cursor](f5-presenter-display.md#reading-the-routed-cursor-fx-cursorshm)
   occupies a separate record after the thread array. Its sequence lock
   covers the route window, coordinates and armed state independently of
   the queue flags.
2. The kernel writes a record before the wake of every change that sets
   a bit (enqueue, MARK, QUIT, the session latch sites), and after every
   W32_MESSAGE and W32_SVC_SESSION call of the thread; the process flags
   at every `w32_changed_wake` and after the native CHANNEL_RECV and
   INPUT_READ of a Win32 thread. A value can be stale only towards
   "something pending" (one more call), never towards "nothing": every
   change that can make a call return something passes through these
   points, as `w32_changed_wake` is already required for every
   MsgWaitForMultipleObjects wake.
3. USER makes a call only when the page shows that its answer could be
   something: SESSION when `services` is set; GET (sent messages) when
   QS_SENDMESSAGE is queued or changed; SELECT when the filter's classes
   are queued or changed; MARK when it changes a bit; INPUT_IDLE until
   `IDLE`; the desktop channel read when `DESKTOP` is set or the page names
   another endpoint; the lease read when `LEASE` is set. Without the page
   (backend hook NULL) every call is made. As Wine, one PeekMessage at
   least every 3 s makes every call whatever the page shows.
4. The empty-queue yield stays (Wine `NtYieldExecution`, ReactOS
   `co_IntGetPeekMessage`; fx-hlplay): it is the one kernel entry left in
   an empty PeekMessage(PM_REMOVE) loop of a GUI process.
5. While a program holds the full-screen lease (`v3_lease_state` 1) the
   desktop does no work for the hidden screen: no scene, stack or taskbar
   reconcile (the revoke damages the whole screen), no display inventory
   re-query, no desktop-folder poll, the Win32 restart poll every 5 s
   instead of 500 ms, the power/services cadence and the saver poll every
   2 s instead of 1 s, PINGs of the other windows every 5 s instead of 1 s
   (the "Not responding" verdict still needs 5 s without an answer).

### Expected T23 records

- `[3d] ops pid=<game>`: `260.8`, `260.2`, `260.7`, `512.9`, `65535.64`,
  `65535.61` fall from hundreds or thousands a second to the number of
  messages and input records actually delivered (none with no input); with
  the latch set an empty PeekMessage loop leaves only the yield
  (`266.6`, W32_S_YIELD).
- `[3d] calls pid=<game> syscalls=` from 5,800-6,500 to well under 1,000
  a second in game; `[3d] prof` `c02bd000` (`schedule`/`rq_pop`) and
  `c05ec000` (`w32_message_call`) samples down accordingly.
- `[3d] tasks d:desktop#48` with no input from 27-33/7-12 to a few ms/s;
  `d:desktop#53` (folder worker) from 19-31 kernel ms/s to near zero.

## fx-peimage — Demand-paged image sections for large PE images (2026-11-25)

Directive `docs/directives/fx-peimage.md`. fx-accinst found WinZip
Self-Extractor's installer refused before it started: its `_winzip_` section
is a genuine readable, discardable PE section (raw size 55,619,584 bytes), so
the loader view is 55,647,232 bytes, above the 32 MiB bound shared by the
snapshot (`file_image.lists`, `image_store`, `image_fetch`). A cold fill
would also have held about 106 MiB of snapshot and seed pages at once.
Installers and games of the period exceed 32 MiB.

### Research

- Windows 98 Resource Kit (owner media, `build/rskt`): ch. 28 "Memory
  Paging" (`wrkc28_4.htm`): "Windows 98, like Windows NT, uses a
  demand-paged virtual memory system"; ch. 26 "Optimizing Paging"
  (`wrkc26_4.htm`): "Although swap file I/O operations do not go through the
  cache, memory-mapped files and executable files do"; ch. 26 "WinAlign and
  MapCache" (`wrkc26_10.htm`) and ch. 28 (`wrkc28_5.htm`): executables run
  from the file cache. Executable pages come from the executable file, not
  from a copy in the swap file.
- [MmFlushImageSection](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-mmflushimagesection):
  "A file system must call the MmFlushImageSection routine before deleting a
  file or opening a file for write access" (`MmFlushForDelete`,
  `MmFlushForWrite`). The Microsoft FAT sample
  ([fastfat fileinfo.c](https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/fastfat/fileinfo.c),
  `FatSetDispositionInfo`) returns `STATUS_CANNOT_DELETE` for a "user mapped
  image"; `FatOpenExistingFcb` (create.c) fails a `FILE_WRITE_DATA` open with
  `STATUS_SHARING_VIOLATION` (`STATUS_CANNOT_DELETE` with delete-on-close).
  This is the rule fx-hlacc3 already applies to mapped views.
- Wine 10.0 [ntdll/unix/process.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/process.c)
  `get_pe_file_info` opens the image for process creation with
  `FILE_SHARE_READ | FILE_SHARE_DELETE` (an existing writer fails it) and
  creates the `SEC_IMAGE` section from that handle;
  [server/mapping.c](https://github.com/wine-mirror/wine/blob/wine-10.0/server/mapping.c)
  and `ntdll/unix/virtual.c` `map_image_into_view` map the image from the
  file.
- [LockFileEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex):
  "Locking a region of a file does not prevent reading or writing from a
  mapped file view" (page-in ignores byte-range locks, as
  `file_section_io_locked` already does).
- [EXCEPTION_RECORD](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-exception_record):
  for `EXCEPTION_IN_PAGE_ERROR` "The third array element specifies the
  underlying NTSTATUS code that resulted in the exception"; [MS-ERREF
  NTSTATUS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-erref/596a1078-e883-4972-9bbc-49e60bebca55):
  `0xC0000006 STATUS_IN_PAGE_ERROR`, `0xC000000E STATUS_NO_SUCH_DEVICE`,
  `0xC000009A STATUS_INSUFFICIENT_RESOURCES` (`0xC0000185
  STATUS_IO_DEVICE_ERROR` from the Windows `ntstatus.h` value).
- [PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format):
  `IMAGE_FILE_REMOVABLE_RUN_FROM_SWAP` (0x0400) and
  `IMAGE_FILE_NET_RUN_FROM_SWAP` (0x0800): "fully load it and copy it to
  the swap file" (an NT behaviour; see "Departures").

### Contract

1. **Admission.** Snapshot opens (`file_image_open_as`: W32_LDR_OPEN, the
   Win16 host, ntdll, credential spawns) keep the 32 MiB view bound and its
   `[proc] image refused reason=pe-view-limit` record. A keyed open
   (`file_image_open_keyed_as`, the Win32 image cache's) of a PE whose
   loader view exceeds the bound returns a **paged file** instead
   (`[proc] image paged file= view= limit=`): the snapshot keeps only the
   pages read to find the view (the first 64 KiB run and the section table),
   and every other view byte is read on demand from the file. Only FAT files
   and read-only-provider files on an immutable volume page; network files,
   devices and writable read-only-provider volumes (NTFS write) keep the
   bound. Native ELF admission is unchanged. The PE limits are the Accepted
   images rules: `SizeOfImage` ≤ 512 MiB within the address range of its
   base, the file below 4 GiB.
2. **Who holds the file.** A paged file has a backing (`fdtable.c`
   `file_image_backing`) that retains the file's node, one 64 KiB read run
   and its place in the in-use list. It is *held* by the paged file of the
   open, by every image cache reference to the entry and by every mapped
   view of its sections (pristine and relocated). At zero holds it
   *detaches*: node, run and in-use mark are released, so an idle cached
   image blocks no write, delete, defragmentation or dismount (no VFS file
   identity is ever kept between reads). A cache hit on a detached entry
   attaches it again from a new keyed open, resolved and authorized as the
   loading process, whose version must equal the entry's; otherwise the
   entry goes stale and a new one is filled.
3. **Write and delete denial.** While held, the FAT file is in use exactly
   as a mapped EXE or DLL (fx-hlacc3, posixpath.c `image_mapped`, which
   also answers `px_legacy_share`/`px_legacy_image` for DOS and Win16): an
   open for writing fails (Win32 `ERROR_SHARING_VIOLATION` 32, DOS error 32,
   native `EACCES`), deletion fails (Win32 `ERROR_ACCESS_DENIED` 5, DOS
   error 5, native `EACCES`), a rename succeeds (the chain does not move;
   the first cluster identifies the file). The keyed
   open itself fails with `EACCES` while the file is open for writing, as
   the `FILE_SHARE_READ | FILE_SHARE_DELETE` image open does. After the
   open's FAT consistency check the backing holds the file before the
   namespace lock is released, and the key is compared again under it, so
   no write can fall between the bytes validated and hashed and the bytes
   paged later. Read-only-provider volumes cannot be written.
4. **Identity.** (Superseded by round 2, point R1 below: a paged view is
   never hashed.) The entry's digest is the SHA-256 of the whole loader view,
   streamed through the backing once at the miss (no copy), so the
   W32_COMPAT action 1 fingerprint and SHIMS.INI `sha256` keys mean what they
   mean for snapshots. For the EXE path the digest is computed before the
   image-build serialization, so other image loads do not wait for that
   read. A paged section is never found by digest from another file.
5. **Page-in.** A paged section stores the layout (SizeOfHeaders, each
   section's RVA, PointerToRawData and SizeOfRawData, the view size). A page
   is read when a view first touches it, or when the kernel reads it (the
   headers for W32_LDR_HEADERS, the fingerprint and relocation), and holds
   exactly what `image_section_create` would have seeded: headers from
   offset 0, each section's raw data at its RVA (PointerToRawData 0: zero),
   zero past the view. Reads go through the file system cache in 64 KiB
   runs, under the drive's reservation for read-only providers and with the
   borrowed FAT identity otherwise; byte-range locks do not apply.
6. **Relocation and copy-on-write.** A relocated variant pages from the same
   file; the pages its fixups and the rewritten `ImageBase` touch are marked
   dirty, stay resident and committed, and are never discarded. Writable
   pages of a view keep the per-view copy-on-write credits of every image
   view (committed at map, private on first write); private copies are
   never discarded or revoked by the paging code.
7. **Memory accounting.** A resident page of a paged section commits one
   `MM_USER_SHARED` page while resident and gives it back when discarded or
   freed; untouched pages cost nothing. Metadata per section: two 4-byte
   arrays and one flag byte per image page, plus the layout. A cold fill
   holds at most the 16 snapshot pages, one list page, the 64 KiB run and
   one hash page (the WinZip view: about 160 KiB of data pages instead of
   about 106 MiB). Clean resident pages are discarded with second chance
   (recently read in or referenced through a view since the last pass), every
   alias's translation revoked first, never while an alias is pinned: by the
   reclaim worker under pressure (`w32_image_cache_trim`, at most 64 pages a
   round, also while an image load holds the serialization) and by a page-in
   that finds no commitment or frame (its own section, 16 at a time), so a
   program can touch every page of an image larger than RAM.
8. **Retention.** Admission and retention are separate: an idle paged entry
   costs only its resident pages in the image cache's idle budget
   (min(32 MiB, usable/8)), is evicted by it least recently used first and
   is trimmed first under pressure, like any idle entry.
9. **Medium loss.** When the volume is dismounted, its medium removed or
   changed (attachment generation), or the read fails, a page-in fails and
   the faulting thread receives `STATUS_IN_PAGE_ERROR` (0xC0000006) with
   `information[0]` read/write, `[1]` the address and `[2]`
   `STATUS_NO_SUCH_DEVICE` (medium or volume gone), `STATUS_IO_DEVICE_ERROR`
   (read error) or `STATUS_INSUFFICIENT_RESOURCES` (no memory); record
   `[win32] in-page pid= tid= address= status=`. Resident pages stay
   readable; there is no reinsert prompt and a reinserted medium is a new
   attachment (the image keeps failing until it is started again). An
   unhandled in-page error ends the process through the ordinary crash path.
   (Superseded by round 2, points R4-R5 below: a removed or changed medium
   first gets the "insert the disk" prompt; Cancel gives this error.)
10. **Not copied.** `W32_LDR_OPEN` of a retained paged image path is refused
    with `STATUS_INVALID_IMAGE_FORMAT` (it would copy the file into the
    process); ntdll binds it through `W32_LDR_HEADERS`. A paged file the
    cache cannot hold is refused (`[proc] image refused
    reason=pe-paged-uncached`), never copied.

### Departures and limits

- `IMAGE_FILE_REMOVABLE_RUN_FROM_SWAP`/`NET_RUN_FROM_SWAP` are not honoured
  for paged images (they ask for a full copy); small images are snapshotted
  in full anyway.
- Shared section pages are discarded, never written to the swap file;
  relocated (dirty) pages of a large DLL stay resident.
- A large PE on a network share keeps the 32 MiB bound (no in-use rule
  reaches another client).
- A large DLL loaded through `W32_LDR_HEADERS` is hashed inside the
  serialization (as small DLLs are); the EXE path hashes before it.

Host evidence: `docs/validation/fx-peimage.md`.

## fx-peimage round 2 — the compatibility identity and a removed medium as Windows does them (2026-11-25)

Directive `docs/directives/fx-peimage.md`, section "Round 2" (lead,
2026-11-25 14:53): follow Windows 98/NT on the open points of round 1.
Points R1-R6 supersede round 1's contract points 4 and 9 where they differ.

### Research (round 2)

- Windows' application compatibility matching identifies a program by
  attributes of the file, not a hash of all of it: "Matching information
  for a given application may include the file name, its size, a checksum
  of the files contents, the file version, and similar kinds of data"
  ([Windows XP application compatibility technologies](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-xp/bb457032(v=technet.10))).
  [SdbGetFileAttributes](https://learn.microsoft.com/en-us/windows/win32/devnotes/sdbgetfileattributes)
  ("Retrieves the attribute data for the specified file") returns
  [ATTRINFO](https://learn.microsoft.com/en-us/windows/win32/devnotes/attrinfo)
  records; Microsoft Learn does not list the attribute set. The open
  implementation is ReactOS
  [apphelp sdbfileattr.c](https://github.com/reactos/reactos/blob/795f69c63fa83b751aed7d7aa3cb845b49759f1c/dll/appcompat/apphelp/sdbfileattr.c)
  (28 attributes): `TAG_SIZE` = the file size, `TAG_PE_CHECKSUM` =
  `OptionalHeader.CheckSum`, `TAG_LINK_DATE` = `FileHeader.TimeDateStamp`,
  `TAG_BIN_FILE_VERSION`/`TAG_BIN_PRODUCT_VERSION` from `VS_FIXEDFILEINFO`,
  and the strings `PRODUCT_VERSION`, `FILE_DESCRIPTION`, `COMPANY_NAME`,
  `PRODUCT_NAME`, `FILE_VERSION`, `ORIGINAL_FILENAME`, `INTERNAL_NAME`,
  `LEGAL_COPYRIGHT`, read through `GetFileVersionInfoW` and
  `VerQueryValueW("\\VarFileInfo\\Translation")`, then
  `"\\StringFileInfo\\%04x%04x\\%s"`. It maps the file as a section, so only
  the pages it reads are read (`TAG_CHECKSUM` sums 4 KiB from offset 0x200).
- Wine 10.0 has no matching (`dlls/apphelp/apphelp.spec`: `@ stub
  SdbGetFileAttributes`, `@ stub SdbGetMatchingExe`). Its
  [kernelbase version.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/version.c)
  `GetFileVersionInfo` maps the image (`LoadLibraryExW(...,
  LOAD_LIBRARY_AS_IMAGE_RESOURCE)`) or, failing that, reads the DOS and NT
  headers, the section table, the resource section and then only the
  version data (`find_version_resource`): never the whole file.
- Field definitions: [PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)
  (`TimeDateStamp`: "when the file was created"; `CheckSum`: "The image file
  checksum"), [VS_FIXEDFILEINFO](https://learn.microsoft.com/en-us/windows/win32/api/verrsrc/ns-verrsrc-vs_fixedfileinfo),
  [VS_VERSIONINFO](https://learn.microsoft.com/en-us/windows/win32/menurc/vs-versioninfo),
  [String](https://learn.microsoft.com/en-us/windows/win32/menurc/string-str)
  (CompanyName, FileDescription, FileVersion, InternalName,
  OriginalFilename, ProductName, ProductVersion) and
  [VerQueryValue](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-verqueryvaluew).
- Windows 98 Resource Kit (`build/rskt`, searched for critical error, hard
  error, insert, retry, removable media, volume tracking): no section
  describes the prompt for a medium removed under a running program. Related:
  ch. 10 "Disks and File Systems" (`wrkc10_5.htm`): "Windows 98 recalculates
  the disk geometry every time a media change is detected"; ch. 28 "Memory
  Paging" (`wrkc28_4.htm`) and ch. 26 "Optimizing Paging" (`wrkc26_4.htm`):
  executables are demand-paged from their files.
- Windows 9x volume tracking, Microsoft KB: Q129973 (Windows 95) "Error
  reading disk in drive <x>: Please insert disk with serial number <n> in
  drive <x> Press ENTER for OK or ESC to cancel"
  ([archive](https://jeffpar.github.io/kbarchive/kb/129/Q129973/)); 150582
  (Windows 95/98/Me): the Volume Tracking Driver "displays a text-mode blue
  screen prompting users to either insert the original disk or cancel"
  ([archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/150/582.HTM));
  Windows 95 Resource Kit: "the Windows 95 volume tracker ensures that the
  correct media is in the device and reports improper media removal or
  insertion" ([mirror](https://techshelps.github.io/MSDN/DNWIN95/HTML/S652E.HTM));
  137869 (Windows 95/98): "SYSTEM ERROR" with Retry/Cancel, "clicking Cancel
  repeatedly will eventually return control to the program"
  ([archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/137/869.HTM));
  Q69027 (Windows 3.x, the INT 24h model): "Cannot read from drive A:
  (Cancel) (Retry)" ([archive](https://jeffpar.github.io/kbarchive/kb/069/Q69027/)).
- Windows NT: [MS-ERREF NTSTATUS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-erref/596a1078-e883-4972-9bbc-49e60bebca55)
  `0xC0000013 STATUS_NO_MEDIA_IN_DEVICE` "{No Disk} There is no disk in the
  drive. Insert a disk into drive %hs.", `0xC0000012 STATUS_WRONG_VOLUME`
  "{Wrong Volume} The wrong volume is in the drive. Insert volume %hs into
  drive %hs.", `0xC0000006 STATUS_IN_PAGE_ERROR`;
  [IoIsErrorUserInduced](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiserroruserinduced)
  (no media, wrong volume, verify required, device not ready and others are
  caused by the user);
  [IoRaiseHardError](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-ioraiseharderror)
  (a dialog box "warns the user that a device I/O error has occurred";
  with hard errors disabled the request completes at once); Microsoft's
  [fastfat fatdata.c](https://github.com/microsoft/Windows-driver-samples/blob/96eb96dfb613e4c745db6bd1f53a92fe7e2290fc/filesys/fastfat/fatdata.c)
  pop-up: "The Irp will be completed by Io or resubmitted" (Retry resubmits
  the read); [hard error popup mode](https://learn.microsoft.com/en-us/troubleshoot/windows/win32/hard-error-popup-mode)
  mode 0 "serializes the errors and waits for a response".
- [SetErrorMode](https://learn.microsoft.com/en-us/windows/win32/api/errhandlingapi/nf-errhandlingapi-seterrormode):
  `SEM_FAILCRITICALERRORS` "The system does not display the
  critical-error-handler message box. Instead, the system sends the error to
  the calling process"; "A child process inherits the error mode of its
  parent process" (CreateProcess `CREATE_DEFAULT_ERROR_MODE` opts out).
- Wine's hard-error handling: none. Wine 10.0 `NtRaiseHardError`
  (`dlls/ntdll/unix/system.c`) is a `FIXME` stub returning
  `STATUS_NOT_IMPLEMENTED`; `SetErrorMode` (`dlls/kernelbase/process.c`)
  only stores the mode with `NtSetInformationProcess(...,
  ProcessDefaultHardErrorMode, ...)`; krnl386 has no INT 24h handler.
  ReactOS `IopRaiseHardError` is unimplemented (its user-mode side maps
  `OptionRetryCancel` to `MB_RETRYCANCEL` and `IDRETRY` to `ResponseRetry`).

### Contract (round 2)

R1. **No whole-file read at the first start.** A paged view is never
   hashed: its section gets a unique identity (SHA-256 of the version key and
   a serial, compared only by its own views' `w32_image_view_present`), so a
   cold start reads only the pages the loader and the program touch.
   W32_COMPAT action 1 returns an empty SHA-256 for a paged image (its
   timestamp, SizeOfImage and file size as before); snapshots keep their
   SHA-256 (the cache digest they are read for anyway).

R2. **Compatibility attributes.** W32_COMPAT action 3
   (`W32_COMPAT_ATTRIBUTES`, `struct ciuki_w32_compat_attributes`,
   `ciuki/w32_diagnostics.h`) returns, for action 1's source (the retained
   spawn entry, the spawn snapshot or a `source` buffer): the file size
   (action 1's: the loader view), `TimeDateStamp` (LINK_DATE),
   `SizeOfImage`, `CheckSum` (PE_CHECKSUM) and the first 2,048 bytes of the
   RT_VERSION data (`VS_VERSIONINFO`; name ID 1, else the first name;
   language neutral, else 0x409, else the first), with the flags
   `W32_COMPAT_HAS_VERSION` and `W32_COMPAT_VERSION_TRUNCATED`. It reads the
   headers, the resource directory and the version data only (an image's
   RVAs directly, a snapshot's through its section table). Malformed
   resource data leaves the version out; a read error fails the call with
   `STATUS_IN_PAGE_ERROR`, and ntdll then fails the start as action 1 would.

R3. **ntdll identity and keys.** `struct w32_shim_identity` carries the
   CheckSum, the binary file and product versions and the strings
   CompanyName, FileDescription, FileVersion, InternalName,
   OriginalFilename, ProductName, ProductVersion (ASCII, other characters
   '?', trailing blanks removed, at most 63 bytes) from the StringTable of
   the first `VarFileInfo\Translation` entry, else the first table, as
   apphelp queries them. SHIMS.INI and the AppCompat override accept the
   keys `CheckSum`, `bin-file-version`, `bin-product-version` (a.b.c.d,
   decimal, each 0-65535) and the seven string names (values compared
   case-insensitively); every key present must match. Rank: `sha256` 4; two
   or more header attributes (TimeDateStamp, SizeOfImage, CheckSum, binary
   versions, strings) 3; one 2; `file-size` alone 1 (the existing database
   ranks unchanged). A `sha256` entry never matches a paged image (it has no
   SHA-256) and never counts as a conflict for it.

R4. **"Insert the disk".** When a page of a paged image view cannot be read
   because its medium is gone (a user-mode fault, `-ENXIO`), the faulting
   thread asks for the disk, as Windows 9x volume tracking and NT's
   {No Disk}/{Wrong Volume} hard errors do. The kernel queues a
   `W32_REPORT_HARD_ERROR` record (status `0xC0000013` for an empty drive,
   `0xC0000012` for another disk; drive, volume serial, label, program) to
   the desktop through the crash mailbox and waits. The desktop shows
   "<program> - No Disk" or "<program> - Wrong Volume": "There is no disk in
   drive D:. Insert the disk labeled LABEL (serial number XXXX-XXXX) into
   drive D:, then click Retry." with **Retry** and **Cancel** (closing it,
   Esc included, is Cancel), and answers `W32_REPORT_ANSWER` (the desktop
   only, the same user). Retry looks for the same file on the same disk
   (R5): found, the access is retried and the page read; not yet, the prompt
   comes again (with the wrong-volume text for another disk). Cancel, the
   process ending, the desktop going away, no desktop, or
   `SEM_FAILCRITICALERRORS` in the process's error mode give
   `STATUS_IN_PAGE_ERROR` as in round 1. Prompts are serialized system-wide
   (NT hard-error mode 0); a thread faulting meanwhile waits for the open
   prompt and then looks again. Read errors (`-EIO`) and kernel reads of a
   paged view (system calls, HEADERS, action 3) do not prompt. Records:
   `[win32] hard-error pid= tid= status= drive= serial= id=` and
   `... response=retry|cancel`, `[proc] image paged reattached drive=
   serial= bytes=`, desktop `[desktop] hard-error id= response= error=`.

R5. **Same disk, same file.** The backing records at the open the file's
   absolute path, its version key and its volume's identity (FAT: the BPB
   serial and label; ISO 9660: the Windows 9x volume-descriptor checksum
   serial, the PVD identity and the label). Retry opens that path again,
   resolved and authorized as the faulting process (the image open's share
   rule included), and accepts it only with the same drive, serial, (ISO)
   PVD identity, file identity (FAT: first cluster, directory slot, size,
   write date and time; ISO: directory-record identity and size) and view
   size. Then the dead attachment (node, run) is released and the
   reinserted file's attachment serves the existing sections (resident
   pages stay; the in-use rules apply to the file again). An empty drive is
   `-ENXIO` (No Disk), any other disk or file there `-EXDEV` (Wrong
   Volume). The image cache entry keyed to the old attachment is stale for
   new starts.

R6. **Error mode in the kernel.** `SetErrorMode`/`GetErrorMode` use
   `W32_SYSTEM` action `W32_S_ERROR_MODE` (`ciuki/w32_core.h`; bits
   `SEM_FAILCRITICALERRORS` 1, `SEM_NOGPFAULTERRORBOX` 2,
   `SEM_NOALIGNMENTFAULTEXCEPT` 4, `SEM_NOOPENFILEERRORBOX` 0x8000; other
   bits error 87, kernel32 masks them); a child inherits the mode unless
   created with `CREATE_DEFAULT_ERROR_MODE`.

### Departures and limits (round 2)

- Windows 9x shows volume tracking's prompt as a text-mode blue screen
  (OK/Cancel); CiukiOS shows a desktop message box with NT's wording, the 9x
  serial number and Retry/Cancel (the directive's "hard-error message box
  with Retry/Cancel").
- SIZE is action 1's file size, the loader view (a certificate or overlay
  after it is not counted); apphelp's SIZE is the whole file. apphelp's
  `TAG_CHECKSUM` (a rotated sum of 4 KiB at 0x200), `LEGAL_COPYRIGHT`,
  `VERDATEHI/LO`, `VERFILEOS/TYPE`, `VER_LANGUAGE` and the `UPTO_*` forms
  are not keys.
- Version values compare exactly (no wildcards, no partial versions).
- Only user-mode faults prompt; a system call copying from a paged view whose
  medium is gone fails with an access violation as before.
- The host harness covers ISO 9660 reinsertion on the production backing;
  FAT reinsertion uses the same code with the FAT key and the BPB serial (no
  removable FAT fixture in the host harness).

Host evidence: `docs/validation/fx-peimage.md`, section "Round 2".

## Amendment fx-w32wake (2026-11-27): channel traffic wakes only the waiters that read it

Scope: the three kernel wait queues of the Win32 personality
(`proc/win32/wait.c`, `service.c`, `message.c`, `system.c`,
`diagnostics.c`) and the points of `proc/channel.c` that used to wake them.
No record, syscall, message or ABI field changes; no user-mode change.

### Evidence

Trial machine, boot 086 of upd12v (`build/codex/evidence/boot-086-upd12v.log`),
recorded by fx-w32resize (`docs/validation/fx-w32resize.md`, item 9):

- 41 `[win32] syscall-slow pid=7 ... name=Service op=512 action=7` records
  of w32srv between 5.9 s and 394.5 s of the boot. They are its
  `W32_SVC_WAIT` idle wait (5 s timeout, `apps/w32srv/main.c` `wait_work`).
  Together they cover 128,177 ms inside the wait, of which 33,948 ms (26.5 %)
  were not blocked; single waits show 2,550 of 6,079 ms (start 9,067 ms),
  2,312 of 4,047 ms and 1,860 of 5,038 ms (358-363 s, the WinRAR resize) not
  blocked. 19 of the records, 20,087 ms not blocked of 81,020 ms, end before
  the first Win32 program starts (`[win32] start pid=30`, 257.8 s): the
  traffic that woke w32srv then was native programs and the desktop.
- The wait itself returned nothing in those intervals: its predicate was
  false. The non-blocked time is w32srv being made runnable, waiting for the
  CPU, evaluating `service_work_ready` and blocking again.

Cause in the code before this amendment:

1. `proc/channel.c` called `w32_changed_wake()` after every queued message
   (`channel_send`, both the ordinary and the framed-service branch), every
   released end (`channel_release`, pipes included) and every kernel
   notification (`channel_kernel_notify`), whatever the channel was.
2. `w32_changed_wake()` evaluated every enrolled Win32 wait
   (`w32_wait_pump`), rewrote the flags of every queue status page
   (`w32_status_refresh`) and then called `kwait_wake_all(&w32_changed)`.
   `kwait_wake_all` (`core/sync.c` `wait_wake`) makes every thread of the
   queue runnable without looking at its predicate; the thread tests it only
   after it has been scheduled, and blocks again when it is false.
3. `w32_changed` was the queue of the service wait, of the reconnect wait
   (`W32_SVC_RECONNECT`), of the SendMessage reply wait, of the ExitProcess
   thread drain and of the hard-error and crash-dialog waits.

So one message between a native program and the desktop made w32srv and
every other sleeper of `w32_changed` runnable. fx-syswait had already moved
the object waits to their own queue (`object_waits`, woken through the
predicate); the other queue and the channel side were left.

Two wake-ups that the predicates need were, on the other hand, published by
nobody and happened only because of that traffic: a revoked end
(`channel_end_closed` at the close of a descriptor, `channel_security_revoke`
at the stop of a process) is the peer's hang-up (`channel_poll_events`
POLLHUP), which both `service_work_ready` and `w32_service_ready` read, and
neither function told the Win32 queues.

### Sources

- Wine 10.0 `server/thread.c`
  (https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/server/thread.c;
  read through raw.githubusercontent.com/wine-mirror/wine/wine-10.0):
  `wake_up( struct object *obj, int max )` walks only `obj->wait_queue`, the
  threads waiting on that object, and calls `wake_thread`, whose comment is
  "return >0 if OK, 0 if the wait condition is still not satisfied and -1 on
  error": it calls `check_wait( thread )` first and ends the wait
  (`end_wait`, `send_thread_wakeup`) only when the condition holds. A change
  to one object never makes the waiters of another object runnable, and a
  waiter is never woken with an unsatisfied wait.
- Wine 10.0 `server/queue.c`
  (https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/server/queue.c):
  `set_queue_bits` ends with `if (is_signaled( queue )) wake_up( &queue->obj, 0 );`
  and `is_signaled` is `(wake_bits & wake_mask) || (changed_bits &
  changed_mask)`: a new message wakes the queue's own thread, and only when
  it is waiting for that class of message.
- Linux v6.12 `kernel/sched/wait.c`
  (https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/kernel/sched/wait.c?h=v6.12):
  `__wake_up_common` calls each entry's wake function with the waker's
  `key` (`ret = curr->func(curr, mode, wake_flags, key);`); the kernel-doc
  of `__wake_up` says "@key: is directly passed to the wakeup function".
  `fs/select.c` `pollwake`
  (https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/select.c?h=v6.12):
  `if (key && !(key_to_poll(key) & entry->key)) return 0;` before the task is
  woken. The waker says what changed and a waiter that did not ask for it
  stays asleep.
- Microsoft, MsgWaitForMultipleObjects
  (https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjects):
  "Waits until one or all of the specified objects are in the signaled state
  or the time-out interval elapses"; the objects can include input of the
  requested type in the calling thread's queue, and the Remarks say a later
  call "will not return until new input of the specified type arrives". It
  is the wait of the calling thread's own handles and queue; nothing in it
  depends on other threads' queues.
- Microsoft Windows 98 Resource Kit, chapter 25 (`wrkc25_5.htm`): "each
  Win32-based application has its own message queue and, consequently, is
  not affected by how other tasks access message queues"; chapter 28
  (`wrkc28_8.htm`): the raw input thread "passes each message to the
  appropriate message queue" and "each Win32-based thread can have its own
  message queue". The Resource Kit does not describe the scheduler's wait
  lists; Wine and Linux are the implementation references.

### Which waiter reads what

Every sleeper of the Win32 queues, the state its predicate reads and where
that state is published. "General" is `w32_changed_wake()`.

| Sleeper (queue) | Predicate reads | Published by |
| --- | --- | --- |
| `W32_SVC_WAIT` of a registered server: w32srv (`service_waits`) | a message or hang-up on the server end of one of its accepted links; a pending link; `service_pending`; a pending call-101 link for service W32SRV | the channel, for that end only (below); `connect_service` and call-101 CONNECT through `channel_service_offered` (general); `w32_services_cleanup` (general) |
| USER's wait: GetMessage, MsgWaitForMultipleObjects, WaitMessage (`W32_WAIT_SERVICES`, `object_waits`) | the thread's queue bits; the session, font and shell latches; routed lease input; a message or hang-up on the process's desktop endpoint; the handles it names | `message.c`, `service.c`, `lease_input.c`, `objects.c` (general); the channel, for that end only |
| session-only wait (`W32_WAIT_SESSION`, `object_waits`) | the three latches | `service.c` (general) |
| WaitForSingleObject/MultipleObjects (`object_waits`) | process, thread, event, mutex, semaphore, timer, file and change objects; the thread's APCs | `objects.c`, `apc.c`, `files.c`, `wait.c` timer poll (general) |
| SendMessage reply wait (`w32_changed`, 1 ms poll) | the reply; the sender's own sent-message bit | `message.c` (general) |
| `W32_SVC_RECONNECT` (`w32_changed`) | the session desktop registered | `desktop_registered` (general) |
| ExitProcess thread drain (`w32_changed`) | the change generation | every general wake |
| hard-error and crash-dialog waits (`w32_changed`, 1 s loop) | the desktop's answer; the desktop gone | `diagnostics.c` (general) |

No Win32 predicate reads any other channel: a native program's channel to
the desktop, a framed security service (call 101), a kernel notification
endpoint, an anonymous pipe, or the client end of a w32srv link (its client
reads it with blocking channel calls, on the channel's own queues). The
state of the waiting process itself (stop, kill, caught signal) reaches a
blocked thread through `task_start` in `proc_stop` and `proc_interrupt`, not
through a queue.

### Decisions

1. **Watched ends.** A channel side carries a watch (`w32_watch[side]`,
   `w32_kind[side]`, `channel_w32_watch`): the Win32 service link whose
   waiters read that side's readiness. `connect_service` watches the server
   end of every link (kind server) and the client end of a desktop link
   (kind client); `w32_services_cleanup` clears both when it removes the
   link, before it drops the references that keep the ends alive, so a watch
   never outlives its link.
2. **The channel tells only the watched end.** Where the readiness of a
   side changes (a message queued for it in `channel_send`, a kernel
   notification, a release, and now also `channel_end_closed` and
   `channel_security_revoke`), `channel_w32_changed(c, side)` calls
   `w32_endpoint_changed(watch, kind)` when that side is watched and nothing
   otherwise. The state is written before the call, as for `channel_wake`.
   A channel without a watch runs no Win32 code.
3. **Server end: the service wait's own queue.** `W32_SVC_WAIT` sleeps on
   `service_waits`. A watched server end wakes it with
   `kwait_wake_ready`: `service_work_ready` is evaluated in the waker's
   context and the server becomes runnable only when it has work. Nothing
   else is evaluated and the change generation is not advanced.
4. **Client end of a desktop link: that process only.**
   `w32_wait_endpoint(process)` evaluates the enrolled
   `W32_WAIT_SERVICES` waits of that process (the only waits whose
   `acquire` reads the endpoint), rewrites that process's queue status page
   and wakes `object_waits` only if one of those waits ended. Same order as
   the general wake: wait blocks, status page, wake. This replaces, for
   channel traffic, the fx-q3msg rule "the process flags at every
   `w32_changed_wake`": the flags still follow every general wake, and the
   DESKTOP flag additionally follows every change of the process's own
   desktop endpoint.
5. **The general wake uses the predicates on all three queues.**
   `w32_changed_wake()` keeps its publication order (generation, wait
   blocks, status pages) and then wakes `object_waits`, `w32_changed` and
   `service_waits` with `kwait_wake_ready`. `kwait_wait_until` re-tests its
   predicate in a loop before every block (`core/sync.c` `wait_until`), so a
   caller never observed a wake with a false predicate except as time; with
   `kwait_wake_ready` that wake does not happen. The service queue stays in
   the general wake because pending links, `service_pending` and the
   call-101 link are published there.
6. **Kept as general wakes**: `channel_service_offered` (a link was
   published: rare), the named-pipe and mailslot changes
   (`channel_npipe.inc`, `channel_mailslot.inc`: Win32 objects, rare), and
   every wake inside `proc/win32/` and `proc/lease_input.c` (whose delivery
   round 2 makes certain).
7. **New publication, not only removal.** With decision 2 a client's
   closed descriptor and a stopped process's revoked ends wake the server's
   service wait and the client's USER wait at once (the hang-up). Before,
   they waited for the next unrelated send or for the process's cleanup.

No lost wake-up, by construction: every state a predicate reads is written
before the wake that covers it; a wait enrols on its kwait queue and tests
its predicate in one interrupts-off section; an enrolled Win32 wait keeps
its result in its wait block, which the publication pass writes whether or
not the thread has reached `kwait_wait_until` yet.

The watch is read and used without a lock. Kernel code is rescheduled only
at its own blocking and `kpreempt_point` calls (an interrupt taken in kernel
mode returns to the interrupted code: `arch/trap.c` reschedules only on a
return to user mode), and nothing between the read of `w32_watch[side]` and
the end of `w32_endpoint_changed` reaches such a call: predicates, the
acquisition pass and the status page write neither block, allocate nor log.
`w32_services_cleanup` clears both watches right after it unlinks the link
and before any call that can yield.

### Dependencies that the old herd covered and this change does not add

Found while tracing every predicate; none is a channel event. They were
bounded before only because any channel send re-evaluated everything.

- `lease_input.c` published routed input through device work
  (`kwork_queue(wake_work)`); when the work ring was full the wake was
  counted as lost (`[work] lost=`) and not retried. USER still makes every
  call at least every 3 s (fx-q3msg decision 3), and the next general wake
  or desktop message for that process evaluates the wait. Closed by round 2
  (below): the route's wake is a latch that cannot be dropped.
- Without session roles (before LOGON exists) `reconnect_desktop` also reads
  the display grant, which no Win32 wake publishes. With roles (every normal
  boot) it reads only the registration.
- The hard-error and crash-dialog waits notice a vanished desktop through
  `proc_find`; their own 1 s loop bounds it.

### Round 2 (2026-11-27): the lease input wake cannot be dropped

Scope: `core/work.c`, `include/ciuki/work.h`, `proc/lease_input.c`. No ABI,
record, syscall, message number, log line or user-mode change.

#### The defect

`lease_input_divert` queues the routed mouse records with interrupts off
(the merged input queue's exclusion: PS/2 bytes decoded by the input work,
USB reports by `usb_hid.c`), so the Win32 publication cannot run there:
`w32_changed_wake()` evaluates every enrolled wait and rewrites every queue
status page. It was deferred as a ring entry,
`if (!lease.wake_queued && kwork_queue(wake_work, 0)) lease.wake_queued = true;`,
asked for only when the route's ring went from empty to non-empty
(`was_empty`). `kwork_queue` returns false when the 64 slots of the work
ring hold 64 distinct entries (`KWORK_CAPACITY`, `core/work.c`), counts the
loss and nothing asks again: the route's ring is non-empty from then on, so
`was_empty` is never true again until the program has read, and the program
does not read, because both of its ways to learn of the records were that
wake:

- a thread blocked in GetMessage / MsgWaitForMultipleObjects / WaitMessage
  (`W32_WAIT_SERVICES`) is ended by `acquire` -> `w32_service_ready` ->
  `lease_input_pending`, which only a publication pass evaluates;
- a program that polls PeekMessage reads the route only when its queue
  status page shows `CIUKI_W32_QUEUE_LEASE`
  (`sdk/win32/user32/desktop.c` `lease_input_drain`), which
  `w32_status_process` writes in the same pass.

The input then waited for the next Win32 change of any kind, a desktop
message for that program, or USER's full call every 3 s
(`sdk/win32/user32/messages.c`, `queue_bypass`). Before round 1 every
channel send in the system repaired it within milliseconds; round 1 removed
exactly that.

Trial boot 086 (`build/codex/evidence/boot-086-upd12v.log`): one
`[work] lost=4 pending=1` record at tick 103, before the worker existed
(`kwork_queue` before `kwork_init` also counts a loss); the largest
`pending` of any `[work]` record of that boot is 3 of 64. The ring was not
seen full there. The change removes the failure, it does not answer a
measured loss.

#### Sources

- Linux v6.12 `kernel/irq_work.c`
  (https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/kernel/irq_work.c?h=v6.12;
  read through raw.githubusercontent.com/torvalds/linux/v6.12): work queued
  from interrupt context is the caller's own `struct irq_work` with a
  PENDING flag. `irq_work_claim`: "If the work is already pending, no need
  to raise the IPI"; `irq_work_queue`: "Only queue if not already pending";
  `irq_work_single`: "Clear the PENDING bit, after this point the @work can
  be re-used", before `work->func(work)`; `irq_work_queue_on`: "Can be
  re-enqueued while the callback is still in progress." There is no queue
  that can be full.
- Linux v6.12 `include/linux/interrupt.h`
  (https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/include/linux/interrupt.h?h=v6.12),
  tasklets: "If tasklet_schedule() is called, then tasklet is guaranteed to
  be executed on some cpu at least once after this. If the tasklet is
  already scheduled, but its execution is still not started, it will be
  executed only once."; `tasklet_schedule` is
  `if (!test_and_set_bit(TASKLET_STATE_SCHED, &t->state)) __tasklet_schedule(t);`
  and `kernel/softirq.c` `tasklet_action_common` clears the bit
  (`tasklet_clear_sched`) before it calls the function.
- Microsoft, KeInsertQueueDpc
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-keinsertqueuedpc):
  "If the specified DPC object is not currently in a DPC queue,
  KeInsertQueueDpc queues the DPC and returns TRUE." The DPC object is the
  driver's storage; the call has no out-of-resources result.
- Microsoft Windows 98 Resource Kit, chapter 28 (`wrkc28_8.htm`): "As the
  various input devices generate interrupts, the interrupt handler converts
  these interrupts to messages and sends the messages to a raw input thread
  area, which in turn passes each message to the appropriate message
  queue." Input taken at interrupt time always reaches the queue of the
  program it is for; the Resource Kit does not describe the deferral
  mechanism, for which Linux and the NT DPC are the references.

#### Decisions

R2-1. **Latched work in the work queue** (`ciuki/work.h`
   `struct kwork_latch`, `kwork_latch_raise`). A latch is the caller's
   static storage: callback, argument, a raised bit and a link. Raising
   sets the bit, appends the latch to the worker's raised list and wakes the
   worker (the wake `kwork_queue` makes, under the same interrupt
   exclusion). It needs no ring slot, allocates and logs nothing and has no
   failure result; it is callable in any context, interrupts off included,
   and before `kwork_init` (the worker's first turn finds the list). Raises
   while the bit is set fold into it.
R2-2. **The worker observes it at its next turn.** `kwork_run_one` takes a
   raised latch before the ring's head. Only a ring entry that waited
   through a latch's turn goes first, so the two alternate while both have
   work and a latch that raises itself at every turn cannot keep the ring
   waiting; the oldest raised latch therefore waits for at most one ring
   callback (1 ms budget), whatever the ring holds (latches raised before it
   take their turns first, in the order raised; the route's is the only
   latch today). `has_work`, the predicate of the worker's own wait, is true
   while a latch is raised.
R2-3. **The bit is cleared before the callback.** A raise from then on,
   also from the callback itself, is a new turn. State written before a
   raise is therefore always seen by a callback that starts after it: the
   level (here `lease.count`, `lease.cover`) is read by the publication,
   the latch only says "look again".
R2-4. **The route's wake is a latch.** `lease_input.c` `wake_locked()` is
   `kwork_latch_raise(&wake_latch)`; `wake_work` calls `w32_changed_wake()`.
   `lease.wake_queued` is gone (the raised bit is that state). All four
   publications of the route use it: the first record of an empty ring
   (`lease_input_divert`, `warp_locked`), the arm and a change of the
   route's kind, the desktop's disarm of a COVER route.
R2-5. **Kernel-internal.** `kwork_latch_raise` is not exported to modules
   (no `CKM_EXPORT`): a latch has no cancel, so its storage must have kernel
   lifetime. `kwork_references` counts raised latches all the same.
   `struct kwork_stats` gains `latched`, `latch_coalesced`,
   `latch_completed`, `latch_pending`; no log record prints them.
R2-6. **The general wake stays the publication.** The route's kind and the
   LEASE flag are process flags of the status page and the wait is ended by
   the acquisition pass; a wake targeted at the holder alone would be a
   further saving, not part of making the delivery certain. Not changed.

No lost wake-up. The route's ring becomes non-empty only where the latch
is raised in the same interrupts-off section (`lease_input_divert`,
`warp_locked`). The raise finds the bit clear, and the worker is woken and
starts a callback later, or set, and then no callback has started since it
was set, because the worker clears it before it starts one. Either way a
callback starts after the ring became non-empty, and it reads the level
(`lease.count`), not the event, so it publishes the records unless the
program has already read them. The ring becomes empty only by the holder's
read, whose syscall exit rewrites its own status page, or by a disarm; the
next record is then a new transition and a new raise. The worker itself
cannot miss the raise: its wait enrols and tests `has_work` in one
interrupts-off section (`core/sync.c` `wait_until`), and the raise sets the
bit and wakes under the same exclusion.

#### The other publishers

Every publisher of the table above, checked for a deferred item that can be
dropped or a wake that is only attempted.

| Publisher | Context of the wake | Delivery | Can fail |
| --- | --- | --- | --- |
| `channel.c` watched end: send, close, revoke, release | the sender's or closer's thread, synchronous | `w32_endpoint_changed` -> `kwait_wake_ready` | no |
| `channel_service_offered` (`connect_service`, call-101 CONNECT), named pipes, mailslots | calling thread, synchronous | `w32_changed_wake()` | no |
| `service.c`: `w32_services_cleanup`, `desktop_registered`, `w32_fonts_changed`, `W32_SVC_NOTIFY` | calling thread (exit path, syscall), synchronous | `w32_changed_wake()` | no |
| `message.c`: post, send, reply, quit, synthetic bits | the sender's syscall, synchronous | `w32_changed_wake()` | no |
| `objects.c`: event, mutex, semaphore, timer set; thread and process end | syscall or the dying thread / PID 1, synchronous | `w32_changed_wake()` | no |
| `apc.c`: QueueUserAPC, suspend/resume | syscall, synchronous | `w32_changed_wake()` | no |
| `files.c` `change_signal` (directory watch) | the mutating task, synchronous | `w32_changed_wake()` | no |
| `system.c`: ExitProcess admission, TerminateThread | syscall, synchronous | `w32_changed_wake()` | no |
| `diagnostics.c` hard-error answer | the desktop's syscall, synchronous | `w32_changed_wake()` | no |
| waitable timers (`wait.c` `w32_timer_poll`) | the waiting thread itself: its sleep ends at the earliest timer it reads | the waiter | no |
| `lease_input.c` | interrupts off, deferred to the device worker | was a ring entry; now a latch | was yes; no |

Nothing but the lease route published through a deferred item. No Win32
queue is woken with `kwait_wake_irq`, and no other unit of the kernel calls
`w32_changed_wake` from an interrupt or from device work. `pic_pit.c`
queues `shared_tick_work` every 100 ticks as a ring entry and ignores a
refusal: it runs `security_tick` and republishes the shared time page
(which the tick itself publishes every millisecond); no Win32 wait depends
on it and the next period asks again.

The state the status page shows also falls without a wake, and the reader
itself observes it: `win32/syscall.c` rewrites the calling process's flags
at the exit of every `CIUKI_SYS_CHANNEL_RECV` and `CIUKI_SYS_INPUT_READ`,
so `CIUKI_W32_QUEUE_LEASE` is cleared by the read that emptied the route's
ring or found the route disarmed (`-ENODEV`). After a kernel-side disarm
(secure attention, lease revoke) `CIUKI_W32_QUEUE_LEASE_COVER` can stay set
until the next general wake; USER tests LEASE after it and makes no call on
COVER alone, and the next route's arm publishes.

Two waits of the table keep a bound of their own instead of a publisher
(round 1, unchanged): the hard-error and crash-dialog waits look again
every second for a vanished desktop, and `W32_SVC_RECONNECT` without
session roles reads the display grant.

### Round 3 (2026-11-27): the PS/2 and serial hand-offs cannot be dropped; the other input sources

Scope: `drivers/i8042.c`, `drivers/com.c`. No ABI, record, syscall, message
number, log line or user-mode change. Two quarantine reasons of a COM port
("IRQ continuation unavailable; resources retained.", "RX continuation
unavailable; resources retained.") no longer exist, because their cause
cannot occur.

#### The defect

PS/2. `input_irq` only captures the byte: status, data, generation and tick
go into `raw_input` (64 entries) with interrupts off, and the decoding
(`capture_at`: set-2 scan codes, mouse and touchpad packets, command
replies) is thread work, `input_work`, one byte a turn. The hand-off was a
ring entry in three places, each with its result ignored:

- `input_irq`: `kwork_queue(input_work, 0); /* coalesced; dispatcher owns EOI */`;
- `input_work`, for the bytes behind the one it took: `if (more) kwork_queue(input_work, 0);`;
- `input_retry` (called by `input_read` and `input_read_domain`):
  `if (pending) kwork_queue(input_work, 0);`.

`kwork_queue` returns false when the 64 slots of the work ring hold 64
distinct entries and before the worker exists (`core/work.c`). After a
refusal the byte stayed in `raw_input` until the next byte's interrupt
asked again or until a reader called `input_read`. The readiness a reader
polls counts decoded events only (`grant_input_readable` and the lwIP poll
read `input_snapshot`'s `pending`), so a byte that is still raw makes
nothing readable. The byte that ends an input had nothing behind it to
repair the loss: the second byte of a key release (F0 xx), the third byte
of a mouse packet, a button release.

Serial. `com.c` `service()` reads and decodes up to 8 bytes in the
interrupt (`receive_byte` -> `serial_mouse_byte` -> `input_serial_event`
for a serial mouse), then masks the UART (IER = 0: an ISA line is
edge-triggered and other causes may already hold it asserted) and leaves
the rest of the drain and the re-arm to `service_deferred`. That
continuation was a ring entry too, in two places, and here the refusal was
handled, by the only safe answer to a UART that would stay masked:

- `service()`: `if (!kwork_queue(service_deferred,p)) { p->deferred=false; quarantine(p,"IRQ continuation unavailable; resources retained."); }`;
- `service_deferred`, for a drain longer than 16 bytes: the same with
  "RX continuation unavailable; resources retained.".

`quarantine` releases the held buttons of a serial mouse, clears
`CIUKI_COM_READY`, sets `CIUKI_COM_QUARANTINED` and quarantines the port's
registry claim; nothing brings the port back before the next boot. A full
work ring at one serial interrupt cost the serial mouse, or the modem, for
the session.

As in round 2, the trial log does not show a full ring (boot 086: at most
3 of 64 slots pending). The change removes two failures; it does not
answer a measured loss.

#### Sources

- Linux v6.12 `drivers/input/serio/i8042.c` `i8042_interrupt`
  (https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/input/serio/i8042.c?h=v6.12;
  read through raw.githubusercontent.com/torvalds/linux/v6.12): the handler
  reads status and data under `i8042_lock` and ends with
  `if (likely(serio && !filtered)) serio_interrupt(serio, data, dfl);`.
  `drivers/input/serio/serio.c` `serio_interrupt`:
  `ret = serio->drv->interrupt(serio, data, dfl);` under `serio->lock`. The
  byte reaches the keyboard or mouse driver inside the interrupt; there is
  no hand-off to refuse.
- ReactOS `drivers/input/i8042prt/keyboard.c`
  (https://github.com/reactos/reactos/blob/master/drivers/input/i8042prt/keyboard.c;
  an open implementation of the NT i8042prt driver model):
  `i8042KbdInterruptService` reads the byte (`i8042ReadKeyboardData`) and
  `i8042KbdQueuePacket` ends with
  `KeInsertQueueDpc(&DeviceExtension->DpcKeyboard, NULL, NULL);`, the
  device's own DPC object. Microsoft documents KeInsertQueueDpc as queueing
  the object unless it is already queued (round 2). Microsoft's page for
  the i8042prt ISR callback (learn.microsoft.com previous-versions
  ff543289) answered 404; not cited.
- Linux v6.12 `drivers/tty/serial/8250/8250_port.c`
  (https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/tty/serial/8250/8250_port.c?h=v6.12):
  `serial8250_handle_irq` calls `serial8250_rx_chars`, which reads up to
  256 characters in the interrupt (`int max_count = 256;`) and then
  `tty_flip_buffer_push(&port->state->port);`. `drivers/tty/tty_buffer.c`:
  "Queue a push of the terminal flip buffers to the line discipline. Can be
  called from IRQ/atomic context.", implemented as
  `queue_work(system_unbound_wq, &buf->work);` on the port's own work item
  (`INIT_WORK(&buf->work, flush_to_ldisc)`). `kernel/workqueue.c`
  `queue_work_on`: "Return: %false if @work was already on a queue, %true
  otherwise.", by
  `test_and_set_bit(WORK_STRUCT_PENDING_BIT, work_data_bits(work))`. The
  continuation is the port's storage with a pending bit; no ring to fill.
- Microsoft, Windows-driver-samples `serial/serial/isr.c` and `utils.c`
  (https://github.com/microsoft/Windows-driver-samples/tree/main/serial/serial):
  `SerialISR` takes the byte in the ISR
  (`ReceivedChar = READ_RECEIVE_BUFFER(Extension, Extension->Controller);`)
  and queues the device's DPC objects (`SerialInsertQueueDpc(Extension->CommWaitDpc)`,
  `SerialInsertQueueDpc(Extension->CompleteReadDpc)` in `SerialPutChar`).
  `SerialInsertQueueDpc`: "If the specified DPC object is not currently in
  the queue, WdfDpcEnqueue queues the DPC and returns TRUE.";
  `return WdfDpcEnqueue(PDpc);`.
- Microsoft, WdfDpcEnqueue
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfdpc/nf-wdfdpc-wdfdpcenqueue):
  "The WdfDpcEnqueue method adds the specified DPC object to the system's
  DPC queue, if it is not already in the queue."
- Microsoft Windows 98 Resource Kit, chapter 24 (`wrkc24_3.htm`): the
  protected-mode mouse drivers support "multiple simultaneous devices, for
  example, when using PS/2 and serial devices at the same time"; "Serial
  ports designed for Windows 98 use the 16550A buffered UART, which has a
  16-byte FIFO that gives the CPU more time to serve other processes and
  that can serve multiple characters in a single interrupt routine."
  Chapter 28 (`wrkc28_3.htm`), table 28.2: HID keyboards, mice and
  joysticks feed the same core drivers as the legacy devices (Kbdhid.vxd ->
  Vkd.vxd, Mouhid.vxd -> Vmouse.vxd, Joyhid.vxd -> Vjoyd.vxd). The Resource
  Kit does not describe how those drivers defer work.

#### Decisions

R3-1. **The PS/2 hand-off is a latch** (`i8042.c`
   `input_latch = KWORK_LATCH(input_work, 0)`). The three requests are
   `kwork_latch_raise(&input_latch)`. The raised bit is the pending state:
   while `raw_input` holds a byte or a counted loss (`raw_lost`), the latch
   is raised or `input_work` is running and raises it before it returns.
R3-2. **One byte a turn stays.** `input_work` takes one byte and raises the
   latch for the rest; with the ring busy its turns alternate with ring
   entries (R2-2), so n bytes are decoded within n latch turns and at most
   n ring callbacks.
R3-3. **`input_retry` stays** as the reader's own observation of the same
   level. The interrupt's raise can no longer be refused, so it finds the
   bit set and folds into it.
R3-4. **The COM continuation is a latch, one per port** (`com.c`
   `continuation[CIUKI_COM_MAX]`, `KWORK_LATCH(service_deferred, &ports[i])`;
   `ports[]` is static kernel storage, as a latch without a cancel
   requires). `service()` and `service_deferred` raise it; the two
   quarantine branches are removed with their cause. `p->deferred` and
   `p->deferred_generation` keep their meaning: set when the continuation
   is asked for, cleared when it starts; open, close and re-admission still
   refuse a port whose continuation is outstanding.
R3-5. **USB HID, the gameport and the other producers are not changed**
   (table below): none hands input over through an item whose refusal is
   ignored.
R3-6. **Two refusals outside the input sources are reported, not changed**:
   the shared interrupt chain's continuation and the timer service's
   request (below). fx-irqchain (2026-11-27) changed both, and four more
   callers found by its audit: `docs/design/irq-continuations.md`.

No lost input, PS/2. `raw_input` becomes non-empty only in `input_irq`,
interrupts off, and the raise is in the same section. It finds the bit
clear, and the worker is woken and starts a callback later, or set, and
then no callback has started since it was set (the worker clears it before
it starts one). Either way a callback starts after the byte was stored and
reads the level (`raw_count`, `raw_lost`), not the event. A callback takes
one byte under the same exclusion and notes whether more remain; a byte
captured after that is its own interrupt's raise, which finds the bit clear
(a new turn), and bytes that were already behind it are the callback's own
raise before it returns. The FIFO's overflow is the same level: `raw_lost`
is reported to the consumers (RESYNC) by the next callback. A stop or
restart of the controller is unchanged: the first interrupt of a new
generation resets the FIFO and a callback drops bytes of another
generation.

No lost continuation, serial. `p->deferred` is set and the latch raised in
one interrupts-off section (`service()` runs in the interrupt;
`service_deferred` holds the exclusion for its whole body). The callback
clears `p->deferred`, drains from LSR, and either re-arms IER or, after 16
bytes, sets `p->deferred` and raises its own latch, which is a new turn
because the bit was cleared before the callback. While `p->deferred` is set
`service()` returns at once, so a second raise of a raised latch does not
occur; if it did it would fold.

#### The input sources

Every producer of the merged input queue and of the joystick state,
checked for a hand-off that can be refused.

| Source | In the interrupt | Hand-off to the thread | A refused ring entry | Round 3 |
| --- | --- | --- | --- | --- |
| PS/2 keyboard, mouse, TrackPoint, touchpad (`drivers/i8042.c`) | byte captured in `raw_input` | `input_work`: was a ring entry, three callers, result ignored | the byte waited for the next byte or the next read | latch |
| Serial mouse, and every other use of a COM port (`drivers/com.c`) | up to 8 bytes read and decoded, UART masked | `service_deferred`: was a ring entry, two callers | the port was quarantined until the next boot | latch per port |
| USB HID keyboard, mouse, tablet, gamepad (`usb/usb_core.c` `usb_host_irq`, thread "usb-hid", `usb/usb_hid.c`) | controller status acknowledged; levels `h->irq_pending`, `input_pending` set | `kwait_wake_irq(&input_changed)`, `kwait_wake_irq(&h->changed)`; the thread tests `hid_pending` under interrupt exclusion before it blocks | handled inside `kwait_wake_irq`: the queue's own timer is armed for the current tick and `ktimer_tick` asks for the timer service again at every tick while a timer is due | none |
| Gameport joystick (`drivers/gameport.c`) | no interrupt | thread "gameport" samples every 20 ms and publishes with `input_hid_event` | no deferred item | none |
| Firmware (BIOS) keyboard and mouse (`drivers/fwinput_adapter.c`) | BIOS VM reflection | thread "firmware-queue", woken by the reflection count, with a 10 ms poll bound | no deferred item | none |
| Merged queue to its pollers (`i8042.c` `queue_event` -> `net_input_changed` -> `cu_changed_irq`) | `changes.sequence++` (the level a poller compares) | `kwait_wake_irq(&changes.queue)` | as USB HID | none |
| Hardware pointer tracker (`drivers/pointer_track.c`) | `track.serial` (level) | `kwait_wake_irq(&changed)` | as USB HID | none |
| Raw-input reader boost (`core/task.c` `task_input_raw`) | priority raised directly, bounded by the task's own timer | none | none | none |
| Full-screen lease route (`proc/lease_input.c`) | records queued | latch (round 2) | none | none |
| DOS full-screen input (`vm/dosvm_fullscreen.c` `dosvm_fullscreen_input`) | VM device state written under the queue's exclusion | none | none | none |
| ThinkPad EC keys and volume (`drivers/thinkpad_ec.c`) | no interrupt | thread "thinkpad-volume", `kwait_wake_all` from thread context | no deferred item | none |

USB HID is therefore bounded differently from PS/2 and serial: with the
ring full its wake waits for the first tick (1 ms period) at which
`kwork_queue(timer_work, 0)` finds a free slot, not for the worker's next
turn. No input is left waiting for other input; the request is repeated by
the tick while the timer is due.

The other callers of `kwork_queue`, for the same question (none is an
input source):

| Caller | A refused ring entry |
| --- | --- |
| `core/registry.c` `chain_irq` -> `chain_resume` (a shared PCI line whose pass could not finish in the interrupt: line masked, continuation deferred) | `chain_quarantine(irq)` ("no unsafe unmask when the ring is full"): the line stays masked and every member's lease is quarantined, the USB controllers on that line with it (`usb_leases_valid` -> `usb_host_quarantine`) |
| `core/registry.c` `chain_detached_report` | flag `detach_queued` is the result; the next pass asks again |
| `core/sync.c` `ktimer_tick` -> `timer_work` | the next tick asks again while a timer is due |
| `core/sync.c` `kwait_wake_irq`, `wait_irq_work` | the queue's `notification` timer |
| `core/sync.c` `timer_rearm_refused` -> `timer_refused_work` | a diagnostic record; kept in its own ring until the next refusal asks again |
| `arch/pic_pit.c` `shared_tick_work` | periodic, the next period asks again (round 2) |
| `audio/vm_source.c` `output_log` | result checked, retried the next tick |
| `drivers/emu10k1/port.c` `work_run` | result checked, the submit fails with `-EIO` |
| `drivers/video/linuxdrm/irq_kernel.c` `lk_thread_worker` | result checked, `-ENOMEM`, the line stays held |

`chain_resume` is the one that has the shape `com.c` had: a continuation
that must run for a masked interrupt source, carried by an item the ring
can refuse, with quarantine as the answer. A latch per interrupt line
(16 static latches) would remove it the same way. It is the interrupt core
of every PCI device, its boot probe (`probes/registry_probe.c` substitutes
`kwork_queue`) can only be validated in QEMU, and it is not an input
source: not changed in this lane. `timer_work` as a latch would make every
`kwait_wake_irq` fallback independent of the ring; the timer service's
full-ring behaviour is a contract of its own (f0-46) with its own tests:
not changed either.

Follow-up, fx-irqchain (2026-11-27, `docs/design/irq-continuations.md`): the
two tables above describe the code of round 3. Since fx-irqchain the chain's
continuation and its detach report are latches (one pair per line),
`timer_work` and the `rearm_refused` record are latches, and so are the wake
of a Linux DRM module's interrupt thread and the EMU10K1 work hand-off; a
shared line is quarantined only by the unclaimed-pass detector or a corrupt
member record. For USB HID, the merged queue's pollers and the pointer
tracker (`kwait_wake_irq`) a full ring now costs at most the next 1 ms tick
plus the worker's turn, not the wait for a tick that finds a free slot
(`docs/design/execution-abi.md`, F0-46 Amendment 2). `shared_tick_work` and
`output_log` remain ring entries.
Round 2 of fx-irqchain (2026-11-28, `irq-continuations.md` section 9): that
tick is gone as well (`kwait_wake_irq` with a full ring raises the timer
service's latch itself, F0-46 Amendment 3), and a shared line is no longer
quarantined by the detector: a stuck line is disabled by Linux
`note_interrupt`'s rule and polled every 100 ms with its members attached.

### Host evidence and measurement

`docs/validation/fx-w32wake.md`: the sleeper model, the event list per
waiter class, the mutation checks and the wakes per channel send before and
after on a desktop + Win32 message storm; round 2: the latch with the work
ring forced full (`tests/host/kernel_sync_test.c`), the route's
publications through the production work queue with the ring full
(`tests/host/lease_input_test.c`), the lease wake reason in the waiter
class test; round 3: the PS/2 interrupt path through the production work
queue with the ring full (`tests/host/lease_input_test.c`
`test_ps2_ring_full`) and the COM continuation on the harness's model and
on the production queue (`tests/host/com_test.c`
`continuation_ring_full`, `tests/host/com_work_test.c`).

### Expected trial-machine records

- `[win32] syscall-slow pid=<w32srv> ... name=Service op=512 action=7`:
  `ms - blocked_ms` falls from 0.5-2.5 s per 5 s wait to the scheduling
  latency of the requests w32srv really serves; with no Win32 program
  running the record disappears (a 5 s wait that is blocked for 5 s is not
  slow).
- cpustat context switches a second during a window drag or a message storm
  fall by the wakes that had no work: two per channel send (w32srv in and
  out) plus two for every other `w32_changed` sleeper.
- Round 3: no new record. The COM status reasons "IRQ continuation
  unavailable; resources retained." and "RX continuation unavailable;
  resources retained." can no longer appear. `[work] lost=` still counts
  refused ring entries of the remaining `kwork_queue` callers.

## Amendment fx-deskfocus (2026-11-27): pointer state across activation changes follows the owning application

Scope: `desk_focus` (`apps/desktop/input.c`) and the USER bridge's reading of
`DESK_V3_POINTER_STATE` (`sdk/win32/user32/desktop.c`, `input.c`). No record,
syscall, message or ABI field changes: no new number was taken.

### Sources

- Microsoft Learn, SetCapture
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcapture):
  "Only the foreground window can capture the mouse"; the thread that created
  the window calls ReleaseCapture when it no longer needs the mouse; "even if
  the foreground window has captured the mouse, the user can still click
  another window, bringing it to the foreground"; capture cannot capture input
  meant for another process. GetCapture: "NULL ... the current thread has not
  captured the mouse", another thread may have. Capture belongs to a thread,
  not to a window and not to the activation state.
- Microsoft Learn, EnableWindow
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enablewindow):
  disabling a window sends it WM_CANCELMODE before EnableWindow returns, whose
  default processing releases the capture (Wine 10.0 `dlls/win32u/defwnd.c`
  `case WM_CANCELMODE: if (get_capture() == hwnd) release_capture()`;
  `window.c enable_window` sends it). A DialogBox/modal window disables its
  owner, so the owner's capture ends as the dialog opens.
- Microsoft Learn, WM_CAPTURECHANGED and WM_ACTIVATEAPP
  (https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-capturechanged,
  https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp):
  WM_CAPTURECHANGED goes to the window losing the capture; WM_ACTIVATEAPP goes
  to the windows of the application (thread) whose activation changes.
- Microsoft Learn, ClipCursor
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor):
  the cursor is a shared resource; an application that confines it must
  release it before relinquishing control to another application. ShowCursor:
  an internal display counter (no activation clause).
- Wine 10.0 (the implementation to follow): `server/queue.c`
  `set_foreground_input` calls `set_clip_rectangle(desktop, NULL, ...)` when
  the foreground thread input changes, and changes nothing else of the old
  input's `shared->capture`; `find_hardware_message_window` honours the
  capture only of the foreground input (`desktop->foreground_input`);
  `set_capture_window` stores the capture in the calling thread's input;
  `thread_input_cleanup_window` clears it when its window is destroyed;
  `dlls/win32u/input.c set_active_window` sends WM_ACTIVATEAPP only when the
  old and new active windows belong to different threads;
  `set_capture_window` sends WM_CAPTURECHANGED to the previous capture window;
  `dlls/win32u/sysparams.c display_mode_changed` resets the clip
  (`NtUserClipCursor(NULL)`) when an application changed the display
  settings. The DirectInput cooperative levels are per window: a
  DISCL_FOREGROUND device is unacquired when its window loses the foreground
  (`sdk/win32/input/directinput.c`, unchanged and already per window).

### Model

The desktop keeps one pointer state (`v3_pointer_window` + the window's
`v3_pointer`: capture, clip, relative, hidden), set by `DESK_V3_POINTER`,
which it accepts only while a window of the requesting process has the focus.
The owning application is that process. `desk_focus` now decides with
`pointer_survives(d, i)`:

| Activation | Windows | Desktop before | Desktop now |
| --- | --- | --- | --- |
| another window of the holder's process (a second top-level, a launcher or options window, an MDI sibling, a window the capture opened, a menu/tip redirected to its owner) | capture, clip, hidden/relative pointer unchanged | released | kept; the window is not told |
| a window of another process, an internal (shell) window, the desktop or taskbar (`i < 0`), Alt+Tab, Ctrl+Esc / Windows key (Start menu), Ctrl+Alt+Del, a secure-desktop switch | capture ends (WM_CAPTURECHANGED), clip reset | released | released (unchanged) |
| a modal window of the same program that disables the holder (`desk_modal_target(holder) != holder`) | WM_CANCELMODE ends the owner's capture | released | released (explicit: USER has usually ended it first with EnableWindow) |
| a modal window owned by another window of the program | holder untouched | released | kept |
| DOS window exclusive mouse (`desk_dos_pointer`) | MS-DOS session policy | released | released (unchanged) |
| lease grant to the focused program | none | kept | kept |
| lease revoke by the holder (mode change) | capture, relative, hidden kept; clip reset | fx-wormsupd12u | unchanged |
| lease revoke by Alt+Tab or another application | capture ends | released | released (unchanged) |
| minimise / hide of the holder, activation moves to a sibling | no release in Win32 (Wine `window.c`) | released | kept; clicks still route to the holder |

Round 1 used the client process as the unit. Round 2 (below) replaces it
with the thread input, as Windows.

USER bridge: when the desktop releases or reduces a window's pointer state
itself (not in answer to the program's own request, `u32_pointer_changing`),
`u32_pointer_state_lost` resets USER's records of that window: a state
without CLIP resets `ClipCursor` (GetClipCursor reports the screen and no later
request re-sends the old rectangle: a stale rectangle used to ride on the
next unrelated SetCapture), a state without RELATIVE ends the relative and
the exclusive (DirectInput) records. The capture is cleared and
WM_CAPTURECHANGED sent as before when the state has no CAPTURE.

### Round 2 (2026-11-27): the unit is the thread input, not the process

Decision 1 of the lead: follow Windows exactly. The pointer state belongs to the
thread input state of the window that set it. Sources: Microsoft Learn
SetCapture (capture is per thread), AttachThreadInput ("a thread can share its
input states (such as keyboard states and the current focus window) with
another thread"; Wine shares focus, active, capture and keys), WM_CAPTURECHANGED; Wine 10.0 `server/queue.c`
`thread_input` (capture, focus, active are fields of the shared input),
`attach_thread_input` (attached threads use one `thread_input`; detaching gives
the thread a fresh one that takes the focus, capture and active window of its own windows), `set_capture_window` (stored in the calling thread's
input), `set_foreground_input` (the clip is reset when the foreground input
changes) and `win32u/input.c set_active_window` (WM_ACTIVATEAPP only when the
activated window's thread differs).

The identity a window carries is its Win32 thread id, `v3_win32_tid`
(DESK_V3_WIN32_HWND, already carried by the desktop and used for the keyboard
layout and thread-input routing), and the attachment graph is the desktop's
`desk_thread_inputs` (thread_input.h; REGISTER/ATTACH/DETACH from USER's
AttachThreadInput, across processes since fx-w32gaps). No ABI record, syscall or
message number is added or changed.

`pointer_survives(d, i)` now uses `same_thread_input(holder, window)`:

| Activation of window I while the holder H has the state | Result |
| --- | --- |
| same `v3_win32_tid` (and process) | kept; no message |
| another thread of the same process, not attached | released: `DESK_V3_POINTER_STATE` 0, USER sends WM_CAPTURECHANGED, USER resets the clip |
| a thread attached to H's thread by AttachThreadInput (the same process or another one: one group in `desk_thread_inputs`) | kept |
| after DETACH of that attachment | the next activation releases it; a DETACH that ends the sharing while the focus is in the other thread's window releases the state at once (`desk_pointer_sharing_changed`: the foreground thread input differs from the holder's) |
| a window of either side without a reported thread id yet (its DESK_V3_WIN32_HWND has not arrived), or a holder without one | falls back to the client process (the round 1 rule) |
| everything else of the round 1 table | unchanged |

USER bridge: `u32_activate_thread`'s deactivation of the window that has the
thread's focus used to call `clear_input(0)` (capture and clip) whenever the
activation stayed inside the application, whatever the thread, so USER undid
what the desktop kept. It now does so only when the activated window's thread
(`DESK_V3_ACTIVATE` index, 0 when unknown) is not the same thread input
(`u32_input_attached`): the same thread and attached threads keep capture and
clip. When the desktop releases the state it tells the holder first
(`DESK_V3_POINTER_STATE` 0), which ends USER's records as before. The modal
case stays with EnableWindow's WM_CANCELMODE (windows.c).

Decision 2 of the lead (accepted): a hidden or minimised holder keeps its
capture when focus moves to a sibling, as Wine.

Not modelled: DirectDraw's lease and WM_ACTIVATEAPP `same application`
(`desk_lease_same_app`) stay per process (DirectDraw's exclusive mode belongs
to the application; the lead decides separately); the POINTER request is still
admitted while any window of the requesting process has the focus, so a helper
thread that captures while another thread's window is focused is accepted and
its state is released at the next activation (Windows would keep that capture
dormant in the background thread input).

### Round 3 (2026-11-28): one pointer state per thread input, WM_ACTIVATEAPP and the lease follow the thread

Decisions of the lead: (1) the pointer state is kept per thread input; a
SetCapture from a thread whose input is not the foreground one is accepted and
stays dormant until that input is the foreground one; (2) WM_ACTIVATEAPP and the
DirectDraw lease "same application" check follow Wine's `set_active_window`.
Sources re-read in the pinned Wine 10.0 tree (`build/external/wine-10.0`):

| Wine 10.0 | What it does | CiukiOS |
| --- | --- | --- |
| `server/queue.c:3868 DECL_HANDLER(set_capture_window)` | stores the capture in `get_current_queue()->input`, the calling thread's input, whether or not that input is the foreground one; only a menu owner refuses it | the desktop accepts DESK_V3_POINTER from a window whose input is not the foreground one and keeps it in that client record (`v3_pointer`, `v3_clip`) |
| `server/queue.c:1395 check_queue_input_window` | refuses (STATUS_ACCESS_DENIED) only a window of another thread input; never a background input | admission is "same thread input as the focus" or dormant; it is no longer refused (`desk_v3_receive`, `DESK_V3_POINTER`); SetCursorPos (WARP) keeps its focused-process admission |
| `server/queue.c:1816-1842 find_hardware_message_window` | a mouse message uses `input_shm->capture` of the input it is processed for (the foreground input; the input of the window under the cursor otherwise) | the state is effective for the foreground input (`desk_pointer_wake` from `desk_focus`, and from an ATTACH); a press over a window of the holder's input activates it and wakes it. USER's `capture_for(root)` applies only the capture of that window's thread input |
| `server/queue.c:650 set_foreground_input`, `:3815` | the clip is reset when the foreground input changes | a state woken for the new foreground input replaces the active one; the previous active state is released as in round 1 |
| `dlls/win32u/input.c:1962-1985 set_active_window` | `old_thread = get_window_thread(previous)`, `new_thread = get_window_thread(hwnd)`; WM_ACTIVATEAPP(FALSE, new thread) to every top-level window of the old thread and WM_ACTIVATEAPP(TRUE, old thread) to those of the new one **only if `old_thread != new_thread`** | `desk_same_app_thread` (thread id, process fallback while the HWND report has not arrived) feeds DESK_V3_ACTIVATE's same-application word; USER keeps `app_active` per thread (`u32_thread`), so a window of another thread of the same process gets WM_ACTIVATEAPP as on Windows |
| `dlls/wined3d/device.c:5599 device_process_message` | the DirectDraw/D3D device activates or deactivates its swap chains on WM_ACTIVATEAPP sent to its focus window; ddraw takes no other trigger | `lease_keeps_activation` (input.c): the lease survives an activation that stays in the holder window's thread and is revoked when it crosses to another thread; `c_lease_wanted` and `v3_revoke_keep_pointer` use the same thread rule |
| `dlls/win32u/defwnd.c:2603` WM_CANCELMODE | a window that has the capture releases it on WM_CANCELMODE | unchanged (EnableWindow, windows.c) |

Microsoft Learn SetCapture: "Only the foreground window can capture the mouse.
When a background window attempts to do so, the window receives messages only
for mouse events that occur when the cursor hot spot is within the visible
portion of the window" (the call succeeds and returns the previous capture).

Desktop (`apps/desktop/input.c`, `client.c`): `desk_pointer_input_foreground`,
`desk_pointer_same_input`, `desk_pointer_wake`, `desk_same_app_thread`
(declared in `desktop.h`; no ABI record, syscall or message number added). A
request replaces the older state of the same thread input only: the other
windows of that input are told `DESK_V3_POINTER_STATE` 0. A dormant state is
woken by `desk_focus` (never while a modal window disables the holder, the
power/logon gates or the switcher are up) and by an ATTACH that joins it to the
foreground input; the clip is applied to the cursor at that moment.

USER (`sdk/win32/user32/input.c`): `u32_thread.dormant_capture` and
`u32_capture_of(thread)`: SetCapture from a thread whose input is not the
foreground one (a foreground window of this process in a thread that does not
share its input) sends the capture alone to the desktop, keeps the HWND dormant,
returns the previous capture and is the thread's GetCapture / GetGUIThreadInfo /
shared-input capture; `capture_wake` (called when that input is activated)
makes it the live `u32_capture` and sends WM_CAPTURECHANGED to a capture the
slot still held for the input that lost the foreground; ReleaseCapture, window
destruction and a desktop drop (`u32_pointer_state_lost`) end a dormant capture
(WM_CAPTURECHANGED on the drop). Without a known foreground window nothing is
held back, as before.

What changes where it was not before, and the tests that exercise it:

- A lease is now revoked by an activation of a window of another thread of the
  holder's process (before: kept, per process). Exercised by `hl_application_lease`,
  `alt_tab_leaves_lease_holder`, `alttab_minimises_full_screen`,
  `q3vid_lease_screen_test`, `lease_route_*`, `input_and_lease` (all windows of one
  thread, all unchanged and green) and the new `deskfocus_round3`
  (another thread revokes; same thread and attached threads keep). Whether the hl,
  Quake III and Worms programs create all their windows from one thread is not verified on the guest (to confirm in the acceptance run).
- A POINTER request from an unfocused window is now accepted (before: EPERM).

Not modelled: the clip rectangle stored for a dormant state is computed from the
window at request time and is not recomputed if the window moves before the
state wakes (as for a kept state, round 1).

### Host evidence

`docs/validation/fx-deskfocus.md`; implementer report
`build/codex/deskfocus-report.md`.

## Amendment fx-pollherd (2026-11-27): native poll/select wakes only the waiters whose descriptors changed

Scope: the native `poll()` of `lwip/sockets.c` (`select()` is `poll()` in
the SDK, `sdk/libciuki/socket.c`), its wait in `lwip/sys_arch.c`, and the
points of `proc/channel.c`, `channel_npipe.inc`, `channel_mailslot.inc`,
`proc/process.c`, `net/ipx_runtime.c` and the socket adapter that used to
wake it. New kernel header `ciuki/pollwait.h`. No record, syscall, message,
constant or ABI field changes; no user-mode change.

### Evidence and cause

fx-w32wake removed the Win32 herd and left the native one
(`docs/validation/fx-w32wake.md`). Before this amendment every channel
send and receive (`channel_send`, `channel_recv`, `channel_pipe_rw`,
`channel_pipe_kernel_rw`, `channel_kernel_notify`, `channel_owner_reply`),
every release of an end, every named-pipe and mailslot change
(`npipe_changed`, `mailslot_changed`), a published service link
(`channel_service_offered`), a caught signal (`proc_interrupt`) and a
stopping process (`proc_stop`) called `net_fd_changed(0, 0)`, whose lwIP
definition was `cu_changed()`: the adapter's change sequence moved and
`kwait_wake_all(&changes.queue)` made every sleeper of that one queue
runnable. Every native `poll()` slept there (`cu_wait_change(seq,
deadline)`), and so did every blocking socket call of the adapter (a
request's completion, a blocking connect/send/receive/accept, the
resolver, the control worker). The device publishers (`net_input_changed`:
PS/2 and firmware input, `/dev/mixer`, `/dev/media`, `/dev/session`,
`/dev/net`, directory watches, the console grant, IPX) did the same from
interrupt context through `cu_changed_irq`. A desktop + Win32 message
storm therefore made every native poller runnable twice per message (at
the send and at the read), each scanning all its descriptors to find
nothing; host measurement below: 5.0 poller wakes per channel send for
three pollers, 4.571 of them with nothing ready.

### Sources

- Linux v6.12 `fs/select.c`
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/fs/select.c):
  `__pollwait` adds one `poll_table_entry` per polled file to that file's
  own wait queue head (`add_wait_queue(wait_address, &entry->wait)`) with
  `entry->key = p->_key`; `do_pollfd` sets the key to
  `demangle_poll(pollfd->events) | EPOLLERR | EPOLLHUP`; `pollwake` skips
  an entry whose key has none of the woken events
  (`if (key && !(key_to_poll(key) & entry->key)) return 0;`);
  `__pollwake` sets `pwq->triggered = 1` and wakes `pwq->polling_task`;
  `poll_schedule_timeout` sleeps only `if (!pwq->triggered)` and clears it
  for the next pass; `do_poll` registers on its first pass only ("All
  waiters have already been registered, so don't provide a
  poll_table->_qproc to them on the next loop iteration"), stops
  registering after a ready descriptor, and a zero timeout registers
  nothing; `poll_freewait` removes every entry before the call returns.
- Linux v6.12 `include/linux/poll.h` (`poll_wait`, `struct
  poll_table_entry`, `struct poll_wqueues`: `polling_task`, `triggered`)
  and `include/linux/wait.h` (`wake_up_poll(x, m)` is `__wake_up(x,
  TASK_NORMAL, 1, poll_to_key(m))`; a NULL key wakes every entry).
- Linux v6.12 `fs/pipe.c`: `pipe_write` wakes `rd_wait` with `EPOLLIN |
  EPOLLRDNORM` when the pipe `was_empty`; `pipe_read` wakes `wr_wait` with
  `EPOLLOUT | EPOLLWRNORM` only when it `was_full` ("We only wake up
  writers if the pipe was full when we started reading in order to avoid
  unnecessary wakeups"); `pipe_release` wakes both queues with no key.
- lwIP 2.2.1 `src/api/sockets.c` (the pinned import,
  `build/external/lwip-2.2.1`): `lwip_poll`/`lwip_select` link one
  `lwip_select_cb` per call with its own semaphore (`select_cb_list`),
  count `select_waiting` per socket and scan again after linking ("there
  could have been events between the last scan (without us on the list)
  and putting us on the list"); `event_callback` checks the waiters only
  for `NETCONN_EVT_RCVPLUS`, `SENDPLUS` and `ERROR`, and
  `select_check_waiters` / `lwip_poll_should_wake` signal only the calls
  that poll that socket: POLLIN for a receive event, POLLOUT for a send
  event, any call on an error.

### Decisions

1. **Heads** (`ciuki/pollwait.h` `struct poll_head`, the wait queue head):
   each channel side (`struct channel` `poll[2]`; a named pipe instance's
   two ends use its channel's), each mailslot (`struct mailslot` `poll`,
   shared by the server and every client end), each socket
   (`struct socket_object` `poll`), and two class heads: listening
   descriptors (`channel.c` `listen_poll`) and the device class
   (`sockets.c` `poll_devices`: `DESKTOP_INPUT`, `/dev/mixer`,
   `/dev/media`, `/dev/session`, `/dev/net`, an armed directory watch, IPX
   sockets). Plain files are always ready and register nothing.
   `channel_poll_head` returns a channel, pipe, named pipe, mailslot or
   listening descriptor's head.
2. **Registration** (`poll_run`): the call's `struct poll_operation`
   (`lwip/poll.h`, on the caller's stack) is also its `poll_wqueues`: one
   `poll_entry` per descriptor, a `poll_table` and its own wait
   (`cu_waiter`: a `kwait` of its own in the kernel). On the first pass of
   a call with a nonzero timeout, before the descriptor's readiness is
   tested and under the same exclusion, the entry joins the object's head
   with the requested events | POLLERR | POLLHUP; registration stops after
   a ready descriptor, never repeats, and a zero timeout registers
   nothing. The call joins the list of blocked polls (`pollers`) before
   its first pass, for descriptor and signal wakes.
3. **Wake** (`poll_wake(head, events)`): with interrupts off, every entry
   of that head whose key meets `events` (0: all, Linux's NULL key)
   triggers its table; a table triggers once (`triggered`) until its call
   clears it to scan again, so a poll on several changed objects is woken
   once. The table's wake makes that one task runnable
   (`cu_waiter_wake`: `kwait_wake_all` on the call's own queue). The poll
   sleeps in `cu_waiter_wait` with the predicate `triggered`, tested once
   under the protection, then again where `kwait_wait_until` enrols.
4. **Who wakes what.** Channel send: the peer's head with POLLIN when its
   inbox was empty (a poller of a non-empty inbox is not asleep); channel
   receive: the peer's head with POLLOUT when this inbox was full; a
   framed service frame, a kernel notification and an owner reply: the
   peer's POLLIN; reading a service fragment: nothing. Anonymous pipe
   (user and kernel copies): the read end's POLLIN when it was empty, the
   write end's POLLOUT when it was full (Linux pipe). Release of an end:
   the peer's head with no key; a revoked end (`channel_end_closed`,
   `channel_security_revoke`, a service exchange's timeout or
   cancellation): both heads with no key. Named pipe (`npipe_changed`):
   both ends of that instance, POLLIN after a write, POLLOUT after a read,
   no key for state changes. Mailslot (`mailslot_changed`): that
   mailslot's head, POLLIN after a write, POLLOUT after a read, no key for
   the server's close and the control calls. A published service link
   (`channel_service_offered`): the listening class head, POLLIN.
5. **Sockets** (lwIP's `event_callback` rule): `notify` wakes the
   socket's own head with POLLIN for `RCVPLUS`, POLLOUT for `SENDPLUS`,
   no key for `ERROR`, nothing for `RCVMINUS`/`SENDMINUS`; the adapter's
   own state changes wake the socket's head too: the last reference
   (`closing`), `shutdown()`, the control worker's close or half shutdown,
   a connect or listen result at the worker's completion, a FIN found by
   a read (POLLIN | POLLHUP), urgent data (POLLPRI | POLLIN), a lost
   address. Each still calls `cu_changed()` for the adapter's own waits.
6. **Descriptors and the process.** `net_fd_changed(p, fd)` moves the
   generation as before and triggers only the polls of `p` that poll `fd`
   (`CIUKI_OPEN_MAX`: every poll of `p`); a socket request of `p` on that
   descriptor re-tests its cancellation (`cu_changed()` only then). A
   received attachment installed over an existing descriptor now calls it
   (the replaced descriptor's poll reports POLLNVAL; before, the global
   wake did it). `proc_interrupt` triggers the polls of that thread's
   task and `proc_stop` every poll of the process
   (`net_poll_interrupt`); either wakes the adapter's waits only when a
   socket request of theirs is in flight.
7. **The device class.** `net_input_changed()` can run in an interrupt
   and does not name its object. It moves `devices_sequence` at once (a
   poll with a device-class descriptor also wakes on a moved sequence, so
   a publication between its scan and its sleep is not lost) and defers
   the walk of `poll_devices` to the device worker with a latch
   (`ciuki/work.h`, fx-w32wake round 2; it cannot be refused). Before, it
   was `cu_changed_irq()`: every poller and every adapter wait. IPX
   endpoints publish through `net_ipx_changed()`: the device class and
   `cu_changed_irq()` for the adapter's blocking IPX calls.
8. **The adapter's queue stays.** `cu_changed`/`cu_wait_change` remain the
   wait of the adapter's own blocking calls; no channel, pipe, mailslot,
   process or device event reaches it any more, and no poll sleeps on it.
9. **Frames.** `struct poll_operation` is 3,252 bytes on i686
   (`tests/host/lwip/run.py --kernel`). The poll syscall's capture moved
   to its own frame (`syscalls.c` `poll_captured`, which releases it
   before returning) and an owned capture to `poll_owned`, each frame
   below the 4 KiB kernel limit.

No lost wake-up, by construction: a publisher writes the state, then walks
the head with interrupts off; a poller joins the head and then tests the
state, under the same exclusion; a wake before the join is seen by the
test, one after it sets `triggered`, which `kwait_wait_until` tests in the
section that enrols the sleeper. Every exit of a poll (return, timeout,
signal, abandonment by `poll_abandon` or the syscall's `user_free`)
removes its entries and its `pollers` link before its stack can go
(`poll_free`, as `poll_freewait`).

### Kept as class wakes (decisions needed or later work)

- The device class is one head: an input event makes every poll with a
  device-class descriptor scan (the desktop's input poll and, for
  example, a mixer or session watcher), as before for those publishers.
  Per-device heads need each publisher (`i8042.c`, `audio_dev.c`,
  `media_dev.c`, `session_events.c`, `drivers/net.c`, `dirwatch.c`,
  `grants.c`, `ipx_runtime.c`) to name its object.
- Listening descriptors are one head: a published link makes every
  listener scan once; only the one whose service has the link is ready
  (the host test shows w32srv's listener scanning for a desktop link).
- A listening descriptor's readiness also reads the caller's service role;
  a role registered while a poll already waits is published by nobody
  (the old herd covered it by chance).
- The adapter's own blocking socket calls still share one queue among
  themselves (socket events only).

### Host evidence and measurement

`docs/validation/fx-pollherd.md`.

### Expected trial-machine records

No new record. cpustat context switches a second during a window drag or
a message storm fall by the poller wakes that had no work: two per
channel message for every native program in `poll()` (and for the
adapter's blocking socket calls), beside the targeted ones that remain.

## Amendment fx-pollherd round 2 (2026-11-28): every pollable object has its own head; the adapter's blocking calls wait on their socket

Lead decisions of 2026-11-27 23:45 (`docs/directives/fx-pollherd.md`, "Round 2"):
the class heads of round 1 are split per object, a service role registered
while a poll waits is published, the lwIP adapter's own blocking calls get
per-socket waits, and the input wake latency through the device worker is
measured under load. Kernel internal: no record, syscall, message, constant
or ABI field changes; no user-mode change.

### Sources (in addition to round 1's)

- Linux v6.12 `drivers/input/evdev.c`
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/evdev.c):
  `evdev_pass_values` ends with `wake_up_interruptible_poll(&client->wait,
  EPOLLIN | EPOLLOUT | EPOLLRDNORM | EPOLLWRNORM)`; it runs inside the
  device's event path, which `drivers/input/input.c` documents as "called
  with dev->event_lock held and interrupts disabled" (`input_pass_values`;
  `input_event` takes `spin_lock_irqsave(&dev->event_lock, flags)`). The
  input device's readers are woken where the event is produced, from any
  context, with no deferred walk. `evdev_poll` registers with
  `poll_wait(file, &client->wait, wait)`.
- Linux v6.12 `kernel/sched/wait.c`: `__wake_up` ->
  `__wake_up_common_lock` takes `spin_lock_irqsave(&wq_head->lock, flags)`:
  a wait queue head is woken from interrupt context.
- Linux v6.12 `fs/notify/notification.c` `fsnotify_insert_event`: after
  queueing, `wake_up(&group->notification_waitq)`: each notification group
  (an inotify instance, our armed directory watch) has its own queue.
- Linux v6.12 `net/core/sock.c`: `sock_def_readable` wakes the socket's own
  queue (`wake_up_interruptible_sync_poll(&wq->wait, EPOLLIN | EPOLLPRI |
  EPOLLRDNORM | EPOLLRDBAND)`, `wq = sk->sk_wq`), and `sk_wait_data`, the
  blocking receive, sleeps on the same queue (`add_wait_queue(sk_sleep(sk),
  &wait)`): poll() and the socket's blocking calls share one head per
  socket, and a listening socket's arrivals wake that listener only (its
  `sk_data_ready`).
- lwIP 2.2.1 (`build/external/lwip-2.2.1`): `src/api/api_lib.c`
  `netconn_apimsg` waits for its operation on its own semaphore
  (`apimsg->op_completed_sem = LWIP_NETCONN_THREAD_SEM_GET()`,
  `tcpip_send_msg_wait_sem(fn, apimsg, LWIP_API_MSG_SEM(apimsg))`);
  `netconn_recv_data` blocks on the connection's own mailbox
  (`sys_arch_mbox_fetch(&conn->recvmbox, &buf, conn->recv_timeout)`),
  `netconn_accept` on `conn->acceptmbox`; `src/api/sockets.c` `lwip_select`
  and `lwip_poll` sleep on their call's `select_cb.sem`
  (`sys_arch_sem_wait(SELECT_SEM_PTR(select_cb.sem), msectimeout)`). No
  blocking call of lwIP sleeps on a queue shared with other sockets.

### Decisions

1. **Per-object device heads** (decision 2 of the lead). The device class
   head `poll_devices`, its sequence and its latch are gone. Each object
   owns its head and its publisher names it (`ciuki/pollwait.h`):
   - the native input queue: `drivers/i8042.c` `input_poll`
     (`input_poll_head()`), published by `queue_event` (every producer:
     the PS/2 decoder's work turn, USB HID, gameport, firmware input) and
     by `proc/grants.c` `console_changed` (the console changes hands, the
     input descriptor's readability changes): `DESKTOP_INPUT`
     descriptors;
   - `/dev/mixer`: `audio/audio_dev.c` `mixer_poll`
     (`audio_sound_played`, `master_changed`);
   - `/dev/media`: `drivers/media_dev.c` `media_poll`
     (`media_state_changed`, `vfs_namespace_changed`);
   - `/dev/session`: `core/session_events.c` `session_poll`
     (`session_event_signal`, `session_event_recheck`);
   - `/dev/net`: `drivers/net.c` `state_poll` (`net_state_changed`);
   - an armed directory watch: `struct file_description` `dir_poll`
     (`proc/dirwatch.c` `dir_signal`, whose context is the description;
     a poll retains the description, so the head outlives its entries);
   - an IPX socket: its socket's own head (below).
   `readiness_head` returns these heads; a weak getter that is absent (a
   harness without the module) registers nothing.
2. **Publication from any context.** Publishers outside the adapter call
   `net_poll_publish(head, events)` (`lwip/sockets.c`): under the short
   protection it walks that head with `poll_wake_any`, whose table wake
   is O(1) and interrupt-safe: `cu_waiter_wake_any` ->
   `kwait_wake_direct` (`core/sync.c`), which makes the private queue's
   waiter runnable with `task_start` and no predicate, I/O boost or
   donation walk; the waiter re-tests its predicate and withdraws its own
   donation edges when it resumes (`wait_until`, `channel_poll_depend`).
   The f1-90 audio path of `kwait_wake_irq` and `wait_irq_work` (the
   pre-fx-pollherd path of every input wake) wake the same way. Linux:
   `wake_up_poll` from the producer, in an interrupt if that is where the
   producer runs (sources above). Thread-context publishers of round 1
   (channels, pipes, named pipes, mailslots, listeners, descriptors,
   signals, socket events) keep `poll_wake` and the full wake.
3. **No device worker hop.** An input event is published in the decoder's
   own work turn: round 1's latch turn after it (the class walk) is gone.
   Measurement below.
4. **Listening descriptors per service.** `channel.c` keeps one head per
   namespace and service (`listen_poll[2][CIUKI_SECURITY_SERVICE_DESKTOP +
   1]`: native 1..7, Win32 1..2; index 0 takes an out-of-range number,
   which no registered server has). `channel_service_offered(w32,
   service)` wakes the head of the link's service only (callers: the
   native CONNECT in `channel_security_link`, the Win32 `connect_service`).
5. **Role registration is published.** A listening descriptor's
   readiness reads the polling process's role (`security_service_server`,
   the Win32 `accept_authorized`). `channel_service_roles_changed()` walks
   every listener head (POLLIN) and is called where who serves a service
   can change in a poller's favour: `proc_publish` of a process with a
   security role (it becomes the server `role_process` returns) and
   `W32_SVC_REGISTER` (the pre-LOGON `service_pid` registration). Rare
   events; a role maps to several services and both namespaces, so every
   listener head is walked. A session becoming ACTIVE happens once, at its
   creation, before its role holders exist; a role or a registration that
   ends only lowers readiness and needs no wake.
6. **The adapter's blocking calls wait on their socket** (lwIP's model,
   Linux's `sk_sleep`). Each `struct request` has its own wait
   (`cu_waiter`, initialised once in `cu_sockets_init`, never cleared), a
   poll table and an entry on its socket's head from `request_new` to
   `request_free` (also removed by `abandon` and `reclaim_request`). The
   table is triggered by (a) its completion (`socket_worker`: lwIP's
   `op_completed` semaphore), (b) a change of what its cancellation reads
   (`net_fd_changed`, `net_poll_interrupt`: `requests_trigger`, the
   targeted replacement of `requests_of` + `cu_changed()`), and (c) its
   socket's events that meet the entry's key: 0 (keyless changes only:
   control hand-off end, close, shutdown, errors, connect/listen results)
   while it only waits for completion; POLLIN | POLLPRI for a blocking
   receive or accept and POLLOUT for a blocking send (`retry`), POLLOUT for
   a blocking connect (lwIP `event_callback`: RCVPLUS, SENDPLUS, ERROR).
   Each trigger moves the request's own sequence (`request_snapshot` /
   `request_sleep` replace `cu_change_snapshot` / `cu_wait_change` with
   the same semantics: a change during `submit` ends `retry`'s next wait).
   The existing bounds stay (1 ms for the control hand-off, retry and
   connect, 10 ms for completion): they also cover the refusals that are
   not socket events (a full command mailbox, an IPX port held by a DOS
   VM). The control worker has its own wait (`control_kick` where a close
   or half shutdown may become due: last reference, request completion,
   request end, abandonment, `net_socket_drop`, `shutdown()`, the last
   watcher), still bounded at 10 ms. A synchronous resolver call waits on
   its own `cu_waiter` (`dns_request.wake`, woken by `dns_done`). No
   socket path calls `cu_changed()` any more; the shared queue keeps the
   NetBIOS runtime's waits and the PPP, PPTP and stack status publishers.
7. **IPX per endpoint.** `net/ipx_runtime.c` keeps what `ipx_events`
   last reported per endpoint (`published[IPX_ENDPOINTS]`) and, after a
   frame, a tick or any call, wakes only the sockets of the endpoints whose
   events changed (`net_ipx_changed(token)`: that socket's head, keyless:
   its polls and blocking calls). Before, every frame, tick and IPX call
   woke the device class and every adapter wait (`cu_changed_irq`).

No lost wake-up, by construction (round 1's argument, per head): each
publisher writes its state, then walks its own head with interrupts off;
each poller or request joins the head before testing the state, under the
same exclusion. `kwait_wait_until` tests the predicate in the section that
enrols the sleeper; `kwait_wake_direct` changes a T_BLOCKED waiter to READY
in one interrupts-off section, so a wake between the predicate test and
`schedule()` is kept (the waiter is READY when it reaches `schedule`).

### Input wake latency under a busy device worker

`tests/host/pollherd_latency_test.c` (`test_pollherd_latency.py`):
production `core/work.c` and `core/sync.c` on one CPU, a modelled clock and
the PIT tick. Turns are device worker callbacks from the i8042 interrupt
to the desktop's poll being runnable; the decoder's own turn is the same
in every variant.

| Load (cost per callback) | Before (shared queue, `kwait_wake_irq`) | Round 1 (class latch) | Round 2 |
| --- | --- | --- | --- |
| idle worker, 1 poller | 2 turns | 2 turns | 1 turn (the decoder's) |
| idle worker, 8 pollers | 9 turns | 2 turns | 1 turn |
| 8 ring entries, 8 pollers (100 µs) | 73 turns, 6.4 ms | 3 turns, 0.14 ms | 1 turn, 0.02 ms |
| 32 ring entries + 2 latches, 8 pollers (100 µs) | 533 turns, 52.4 ms | 12 turns, 1.04 ms | 6 turns, 0.52 ms |
| same, 500 µs callbacks | 533 turns, 262 ms | 12 turns, 5.0 ms | 6 turns, 2.5 ms |
| 63 ring entries + 2 latches, 24 pollers (100 µs) | 3,077 turns, 305 ms | 12 turns, 1.07 ms | 6 turns, 0.52 ms |
| full ring (64) + 2 latches, 24 pollers (100 µs) | never in 2 s on this branch's `sync.c`; 154 turns, 12.9 ms with the integration's (fx-irqchain timer latch) | 12 turns, 1.07 ms | 6 turns, 0.52 ms |

Round 1 was never later than before (its latch turn replaced a chain of
ring continuations, one per waiter of the shared queue); round 2 removes
that last worker turn as well, as Linux wakes from the producer. Under a
full ring the pre-fx-pollherd path depended on `kwait_wake_irq`'s 3-tick
timer fallback, whose service was itself a refusable ring entry before
fx-irqchain.

### Kept

- The 1 ms / 10 ms bounds of the adapter's blocking calls and of the
  control worker (decision 6).
- The NetBIOS runtime (`net/netbios_runtime.c`) waits on the shared queue
  (`cu_wait_change(seq, now + 100)`), woken by its own completions and by
  the PPP/PPTP/stack status publishers; not a socket path.
- Win32 named pipes and mailslots still call `w32_changed_wake()`
  (fx-w32wake decision 6).

### Host evidence

`docs/validation/fx-pollherd.md`, "Round 2".

## Amendment fx-gtasysinfo (2026-12-17): NtQuerySystemInformation answers as Windows XP SP2

### Trial evidence (upd14f, boot 184)

GTA III walks NTDLL's export name table to name index 204,
`ZwQuerySystemInformation` (EAT[1071], ordinal 1072), and calls that address.
It then asks `HeapAlloc` for a block whose size is a stale heap address and
exits with 0xFEEDFACE. Before this amendment `NtQuerySystemInformation`
answered only class 35; every other class returned STATUS_INVALID_INFO_CLASS
and left ReturnLength unwritten, so a caller's probe-then-allocate sequence
allocated whatever its variable held. The `[win32] protect` records did not
stop at five per site: the per-process budget of 256 API records
(`W32_PROTECT_RECORDS`) was spent on repeated `CreateFile` (111),
`secdrv-ioctl` (53) and `secdrv-input` (53) records, and everything after it
was suppressed, including the class of the failing call.

### Sources

- Microsoft Learn, `NtQuerySystemInformation`, `NtQueryInformationProcess`,
  `NtQueryInformationThread` (winternl.h) and `NtQueryObject` (ntifs.h):
  ReturnLength receives the required size when the buffer is too small.
  <https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntqueryinformationprocess>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntqueryinformationthread>,
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-ntqueryobject>.
- Geoff Chappell, "NtQuerySystemInformation"
  (<https://www.geoffchappell.com/studies/windows/km/ntoskrnl/api/ex/sysinfo/query.htm>):
  the classes valid in version 5.1, which need an exact buffer (0, 7, 9,
  0x18, 0x1C, 0x3B, 0x3E) or at least a record (1, 0x13, 0x21, 0x23, 0x24,
  0x25, 0x2C, 0x3A, 0x3F, 0x41), the trivial answers (4, 0xA, 0x19, 0x1D:
  STATUS_NOT_IMPLEMENTED; 6: STATUS_NOT_SUPPORTED; 0xE, 0xF: ReturnLength 0
  and STATUS_NOT_IMPLEMENTED), and the x86 layouts on the structure pages it
  links (`api/ex/sysinfo/`: processor_performance, filecache, interrupt,
  query_time_adjust, registry_quota, process, extended_thread, handle,
  handle_table_entry; `api/ex/systime/rtl_time_zone_information.htm`).
- Wine 10.0 `dlls/ntdll/unix/system.c` (NtQuerySystemInformation,
  get_system_process_info, get_performance_info, get_cpuinfo),
  `dlls/ntdll/unix/process.c` (NtQueryInformationProcess),
  `dlls/ntdll/unix/virtual.c` (get_basic_memory_info), and the conformance
  tests run on real Windows, `dlls/ntdll/tests/info.c` and
  `dlls/kernel32/tests/environ.c`
  (<https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0/dlls/ntdll>).
- ReactOS `ntoskrnl/ex/sysinfo.c` (NtQuerySystemInformation's probe order,
  ExpQueryModuleInformation)
  (<https://github.com/reactos/reactos/blob/master/ntoskrnl/ex/sysinfo.c>).

### Decisions

1. **Where.** `sdk/win32/ntdll/sysinfo.c` holds the service; native.c keeps
   the other native queries. The numeric protect record helper is shared as
   `w32_nt_note` (`xp_calls.h`). The XP x86 records are declared with 32-bit
   pointer fields and `_Static_assert`ed sizes and offsets, so the 64-bit host
   models check the i386 layouts.
2. **Probe order (ReactOS, NT).** A non-empty buffer must be ULONG aligned
   (BOOLEAN for class 35), else STATUS_DATATYPE_MISALIGNMENT; then every page
   is probed (STATUS_ACCESS_VIOLATION, or the guard/in-page status); then
   ReturnLength is probed (ULONG alignment) and zeroed. The class then answers
   and ReturnLength receives the length it produced, on every path, as Wine's
   `*ret_size = len` does. A fault while writing the answer returns the fault
   status and leaves ReturnLength 0.
3. **Classes answered** (the classes Wine 10.0 implements that XP 5.1 SP2
   has, from data the kernel already provides):

   | Class | Record (x86) | Buffer | ReturnLength on success / on mismatch | Data |
   | --- | --- | --- | --- | --- |
   | 0, 62 Basic | 0x2C | exact | 0x2C / 0x2C | page 4096, granularity 64 KB, user range 0x10000–0x7FFEFFFF, 1 processor, mask 1, TimerResolution 100000 (GetSystemTimeAdjustment); physical pages from W32_S_MEMORY with the MEMSTATUS shim cap, lowest page 1 |
   | 1, 63 Processor | 0x0C | at least | 0x0C / 0x0C | architecture 0, level and revision as GetSystemInfo, feature bits mapped from CPUID as Wine's i386 get_cpuinfo (VME, X86, PGE base; PSE, TSC, PAE, CX8, SEP, MTRR, CMOV, PAT, MMX, FXSR, SSE, SSE2, SSE3, 3DNow!, NX) |
   | 2 Performance | 0x138 | at least | 0x138 / 0x138 | idle time from call 70, disk read/write bytes, available/committed pages and commit limit as GlobalMemoryStatusEx (no paging file) |
   | 3 TimeOfDay | 0x30 | up to 0x30 | the bytes filled / 0 (XP; Vista gives 0x30) | KUSER_SHARED_DATA SystemTime, BootTime = SystemTime − InterruptTime, TimeZoneBias, TimeZoneId |
   | 5, 57 Process, ExtendedProcess | 0xB8 + threads (0x40 / 0x60) + name | variable | total / **0** (XP: Wine's test records that only Server 2003 and later return the size) | the Toolhelp snapshot's processes and threads (so the list agrees with CreateToolhelp32Snapshot), times and working set from call 70; the idle process (PID 0, one thread {0,0}, KernelTime = idle time) first, as XP lists it; whole records written while they fit, names 8-byte aligned |
   | 8 ProcessorPerformance | 0x30 per CPU | at least one | 0x30 / 0 (Wine) | idle and kernel (including idle) time, interrupt count from call 70 |
   | 11 Module | 4 + 0x11C per module | variable | needed / **needed** | a fixed Windows XP SP2 uniprocessor ACPI list (ntoskrnl.exe, hal.dll, KDCOM.DLL, BOOTVID.dll, the boot and system drivers, win32k.sys); `\SystemRoot\system32\DRIVERS\secdrv.sys` last when the process's Secdrv shim makes the SCM answer it as a running kernel driver; the count once 4 bytes fit and each whole entry that fits (ReactOS ExpQueryModuleInformation); MappedBase/Section/Flags 0, LoadCount 1, LoadOrderIndex sequential, InitOrderIndex 0, OffsetToFileName after the last backslash; bases and sizes are representative |
   | 21 FileCache | 0x24 (0x0C original) | at least 0x0C | 0x0C or 0x24 / 0x0C | zero counters, as Wine |
   | 23 Interrupt | 0x18 per CPU | at least | **0** (XP and 2003, Wine's test) / 0x18 | TimeIncrement 100000 |
   | 28 TimeAdjustment | 0x0C | exact | **0** / **0** (XP, Wine's test) | 100000, 100000, adjustment disabled (as GetSystemTimeAdjustment) |
   | 35 KernelDebugger | 2 | at least | 2 / 2 | not enabled, not present (unchanged) |
   | 37 RegistryQuota | 0x0C | at least | 0x0C / 0x0C | Wine's 32 MB answer |
   | 58 RecommendedSharedDataAlignment | 4 | at least | 4 / 4 | 64, as Wine |

4. **XP's own answers.** 4, 10, 14, 15, 25, 29: STATUS_NOT_IMPLEMENTED; 6:
   STATUS_NOT_SUPPORTED; ReturnLength 0.
5. **Unknown classes** keep STATUS_INVALID_INFO_CLASS and now write
   ReturnLength 0 (Wine; ReactOS zeroes it before dispatch). That includes
   the classes Wine answers only for Vista and later (73, 76, 77, 83, 88,
   102, 103, 105, 114, 149, 154, 175, 1000), which XP SP2 does not have.
6. **No process-heap use.** The process list uses a static scratch area
   (call 70's records, 64 processes, 256 threads) under a spin lock that
   yields; a native service never allocates in the caller's heap.
7. **NtQueryInformationProcess** is unchanged after the audit. Its fixed
   classes leave ReturnLength untouched on a wrong length, a bad handle or
   a null output (fx-safedisc round 14). Wine's conformance tests cannot
   tell "untouched" from "the size" for classes 0, 4 and 20, because each
   mismatch check follows a successful call that already stored the size;
   for ProcessWow64Information (26) on real Windows they show it untouched
   (0xdeadbeef), and for ProcessDebugPort and ProcessDebugObjectHandle Wine
   itself returns before storing it. ProcessImageFileName (27) stores the
   needed size on a mismatch, as it did. Unknown classes return
   STATUS_INVALID_INFO_CLASS without a ReturnLength store.
8. **Audit of the other length outputs.** NTDLL's remaining query services
   (NtQueryVirtualMemory, NtQueryInformationFile, NtQuerySystemTime,
   NtQueryPerformanceCounter, NtQueryDefault/InstallUILanguage) and KERNEL32's
   length outputs (GetComputerNameA/W, GetComputerNameExA, GetCommConfig,
   GetDefaultCommConfigA/W, DeviceIoControl including the Secdrv and CD-ROM
   paths) store their length on every path the Windows evidence covers:
   NtQueryVirtualMemory returns STATUS_INFO_LENGTH_MISMATCH before storing
   it (as Wine's get_basic_memory_info); NtQueryInformationFile updates the
   IO_STATUS_BLOCK only after parameter validation; DeviceIoControl stores 0
   first and the device layer's `finish_status` the result. CiukiOS's NTDLL
   exports neither NtQueryInformationThread nor NtQueryObject (XP ordinals
   244/1053 and 252/1061), so there is no path of theirs to correct.
9. **Protect records.** The kernel keeps NTDLL's information-class records
   (`<service>:class-X:status-Y` from NtQuerySystemInformation,
   NtQueryInformationProcess, NtSetInformationThread, and the future
   NtQueryInformationThread/NtQueryObject) once per distinct service, class
   and status in a 48-entry per-process table, outside the 256-record API
   budget. The first occurrence is logged in the usual `[win32] protect`
   format; repeats only count; the process exit prints one
   `[win32] protect-class pid= site= class= status= count= first_ms= last_ms=`
   line per entry before the exit line. A full table logs one `table=48 full`
   line, sends new keys to the ordinary budget, and the exit summary gives
   their number (`overflow=`). The table is kernel-internal (no ABI); the
   per-process diagnostic state grows from 53,672 to 55,216 bytes on i686
   (still 14 pages).
10. **The export, the stub and the C body.** `test_xp_ntdll.py` checks on the
    production PE that EAT[1071] (ordinal 1072, ZwQuerySystemInformation)
    and NtQuerySystemInformation share the XP stub `mov eax,173;
    mov edx,0x7FFE0300; call [edx]; ret 16`, that KiFastSystemCall jumps to
    KiIntSystemCall, and that service slot 173 holds
    `_xp_NtQuerySystemInformation@16` from `ntdll-sysinfo.obj` (lld-link's map),
    the body the host models call directly; every other service slot is
    checked against its own `_xp_Nt…` body the same way.

### Not answered yet

- Classes 16 and 64 (handle tables): the kernel has no handle enumeration for
  another process; they stay STATUS_INVALID_INFO_CLASS until a W32 action
  provides one.
- Class 44 (RTL_TIME_ZONE_INFORMATION): the rule parser and the zone table
  live in KERNEL32 (`time.c` includes `tzrule.c` and `tzdata.h`); NTDLL
  does not carry them.
- The other classes XP 5.1 SP2 has and Wine does not implement either
  (Chappell's numbering: 7, 9, 0xC, 0xD, 0x11, 0x12, 0x13, 0x16, 0x18, 0x21,
  0x24, 0x2A, 0x2B, 0x2D, 0x32, 0x33, 0x35, 0x38, 0x3B–0x3D, 0x40–0x42,
  0x46, 0x47) stay STATUS_INVALID_INFO_CLASS with ReturnLength 0.

### Host evidence

`tests/host/win32/test_sysinfo.py` (per-class layouts, sizes, probes,
statuses, records and the probe-then-allocate model, which fails for 15
classes on the base tree), `tests/host/win32/test_xp_ntdll.py`
(`test_export_stub_and_direct_call_reach_one_body`),
`tests/host/win32/diagnostics/test_diagnostics.py`
(`test_gtasysinfo_per_class_protect_records`), and the existing
`test_debug_queries.py` and `test_kernel32.py` ntdll-upper checks, which now
link `sysinfo.c`.

## Amendment fx-w32user (2026-12-23): handle tables, time zone, process classes, DDE pairs and the XP upcase table

This amendment follows fx-gtasysinfo. It answers that amendment's "Not
answered yet" classes 16, 44 and 64 and supersedes its decision 7 for the
NtQueryInformationProcess classes below; the rest of fx-gtasysinfo stands.

### Sources

- Wine 10.0 `dlls/ntdll/unix/system.c`: NtQuerySystemInformation
  SystemHandleInformation (16, line 3193), SystemCurrentTimeZoneInformation
  (44, line 3342), SystemExtendedHandleInformation (64, line 3413).
- Wine 10.0 `dlls/ntdll/unix/process.c`: NtQueryInformationProcess
  ProcessIoCounters (line 1189), ProcessVmCounters (1214),
  ProcessSessionInformation (1418), ProcessWow64Information (1433),
  ProcessPriorityClass (1489).
- Wine 10.0 `server/handle.c` (`enum_handles`, line 833;
  `get_system_handles`, line 867) and `server/directory.c` (`types[]`,
  line 142, the object type indices).
- Wine 10.0 `include/winternl.h`: RTL_TIME_ZONE_INFORMATION (line 111),
  PROCESS_PRIOCLASS_* and PROCESS_PRIORITY_CLASS (2655–2665),
  SYSTEM_HANDLE_ENTRY and SYSTEM_HANDLE_INFORMATION (2935–2946),
  SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX and SYSTEM_HANDLE_INFORMATION_EX
  (2949–2965), VM_COUNTERS_EX (3060).
- Wine 10.0 `dlls/user32/dde_misc.c`: PackDDElParam (63),
  UnpackDDElParam (105), FreeDDElParam (147), ReuseDDElParam (171).
- Wine 10.0 `dlls/ntdll/locale.c`: RtlUpcaseUnicodeChar (692),
  RtlUpcaseUnicodeString (701, STATUS_BUFFER_OVERFLOW for a short
  destination).
- Microsoft Learn: NtQueryInformationProcess
  (https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntqueryinformationprocess:
  ProcessWow64Information is a ULONG_PTR, nonzero only for a WOW64
  process; ReturnLength is optional), PackDDElParam, UnpackDDElParam
  ("nonzero" on success), FreeDDElParam ("only for posted DDE messages")
  and ReuseDDElParam ("allocates or frees lParam parameters as needed")
  (https://learn.microsoft.com/en-us/windows/win32/api/dde/), and
  RtlUpcaseUnicodeChar
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlupcaseunicodechar).
- The XP upcase table `sdk/libreg/upcase.h` (`ciuki_reg_upcase`): 636
  mappings; its 65,536-unit little-endian image has the MD5
  6fa3db2468275286210751e869d36373 of the Windows XP `$UpCase` file that
  ntfs-3g records.

### Decisions

1. **W32_S_HANDLES (W32 system action 23).** This is the next action after
   W32_S_THREAD_BACKGROUND (22) on the base a4446a3dd
   (`src/kernel/include/ciuki/w32_core.h`). It lists every handle of every
   published Win32 process (the processes Toolhelp lists; a process whose
   `closing` is set is skipped), in process slot order and then handle
   order. Wine's server walks every process the same way (`enum_processes`
   with `enum_handles`), and so does XP's handle table list. One row is
   `struct ciuki_w32_handle_entry {pid, handle, type, access, attributes}`
   (20 bytes): `handle` is the handle value, `(slot + 1) << 2`; `type` is
   `enum w32_object_type`; `attributes` is OBJ_INHERIT (2) for an
   inheritable handle. CiukiOS has no OBJ_PROTECT_CLOSE. In the record,
   `low` is the row array and `extra` is its capacity, at most
   W32_HANDLES_MAX (CIUKI_PROCESS_MAX × 4096); `low` 0 with `extra` 0 counts
   only. Any other field set is -EINVAL (`records.c`). The outputs are
   `value`, the rows written, and `result`, the handles found. The kernel
   gathers up to 16 rows at a time with interrupts disabled and copies
   them out after re-enabling them. A copy fault is error 998; a caller
   whose security state is not live gets error 5. No kernel address is
   reported.
2. **Classes 16 and 64.** SYSTEM_HANDLE_INFORMATION is a 4-byte Count
   followed by 16-byte SYSTEM_HANDLE_ENTRY rows: OwnerPid, ObjectType
   (BYTE), HandleFlags (BYTE), HandleValue (USHORT), ObjectPointer,
   AccessMask. SYSTEM_HANDLE_INFORMATION_EX is NumberOfHandles and
   Reserved (ULONG_PTR each) followed by 28-byte rows: Object,
   UniqueProcessId, HandleValue, GrantedAccess, CreatorBackTraceIndex,
   ObjectTypeIndex, HandleAttributes, Reserved. As in Wine:
   - a buffer smaller than the header plus one row returns
     STATUS_INFO_LENGTH_MISMATCH with ReturnLength 0;
   - a list that does not fit returns STATUS_INFO_LENGTH_MISMATCH with
     ReturnLength = header + count × row, and nothing is written;
   - otherwise the count and the rows are written and ReturnLength is
     header + count × row;
   - the object pointer is 0 (Wine's FIXME) and CreatorBackTraceIndex
     is 0.

   NTDLL reads the count first. It then reads the rows into scratch pages
   (`pages_alloc`, never the caller's heap: fx-gtasysinfo decision 6),
   with room for the count plus 16, and reads again (at most four times)
   while handles opened in the meantime outgrow those rows. ObjectType
   uses Wine's server type indices (`types[]`): Token 3, Process 5,
   Thread 6, Event 8, Mutant 9, Semaphore 10, Timer 11, WindowStation 13,
   File 17 (also find and change-notification handles, which are
   directory File handles under NtOpenFile), Section 18 (also views and
   Toolhelp snapshots, which kernel32's toolhelp maps as sections).
   Windows numbers its types per build, so a caller resolves a type by
   name through NtQueryObject (not exported by CiukiOS's NTDLL).
3. **Class 44.** RTL_TIME_ZONE_INFORMATION has the 172-byte layout of
   TIME_ZONE_INFORMATION. A buffer of at least 172 bytes is accepted, and
   ReturnLength is 172 on every path (Wine). The record is the one
   GetTimeZoneInformation reports: `sdk/win32/kernel32/tzinfo.inc` holds
   the builder that moved out of `kernel32/time.c` unchanged (`tzi_fill`,
   `tzi_utc`, `tzi_when`, `tzi_wide`). `sdk/win32/ntdll/timezone.c` feeds
   it the same W32_S_TIME_ZONE CIUKI_TIME_GET answer and the same rule
   evaluator (`src/kernel/lib/tzrule.c`), as Wine builds both answers from
   `get_timezone_info`. Without the service, or with a rule that does not
   parse, the record is UTC ("Coordinated Universal Time", bias 0). NTDLL
   now carries the evaluator and the zone table: `ntdll-timezone.obj` has
   11,775 bytes of code and 6,830 bytes of read-only data on i686. NTDLL's
   copy of the evaluator has NTDLL-local names (`timezone.c`), because host
   models link NTDLL and KERNEL32 into one program, and `divide.c` gives
   the GNU i386 targets of the host adapter (Linux and MinGW) the libgcc
   64-bit division helpers over `w32_divmod64`; the MSVC target keeps
   `runtime.S`'s `_alldiv` family.
4. **NtQueryInformationProcess classes** (superseding fx-gtasysinfo
   decision 7 for these classes; the check order stays size, null output,
   alignment, then the W32_S_PROCESS_BASIC handle check, and an error
   leaves ReturnLength and the output untouched):

   | Class | Size (x86) | Answer |
   | --- | --- | --- |
   | 2 IoCounters | 48, exact | zeros: Wine's FIXME, and CiukiOS keeps no per-process I/O counters |
   | 3 VmCounters | 44 (VM_COUNTERS) or 48 (VM_COUNTERS_EX), exact | the resident set from call 70 × 4096 in PeakVirtualSize, VirtualSize, PeakWorkingSetSize, WorkingSetSize, PagefileUsage, PeakPagefileUsage and (48 only) PrivateUsage, as the class 5 records report it (Wine: PrivateUsage = PagefileUsage); PageFaultCount and the quota fields 0; ReturnLength is the size asked for |
   | 18 PriorityClass | 2, exact, any alignment | Foreground FALSE (Wine does not track it); PriorityClass is PROCESS_PRIOCLASS_* of the class GetPriorityClass reports (W32_S_QUERY_PRIORITY value 2: IDLE 1, NORMAL 2, HIGH 3, REALTIME 4, BELOW_NORMAL 5, ABOVE_NORMAL 6); for a process that has ended, the class of its NT base priority (4, 8, 13, 24, 6, 10); a refusal (access denied) passes through |
   | 24 SessionInformation | 4, exact | 0, as ProcessIdToSessionId reports (Windows 98 has a single session) |
   | 26 Wow64Information | 4 (ULONG_PTR), exact | 0: a 32-bit system has no WOW64 process |

5. **DDE lParam pairs** (`sdk/win32/user32/progman.c`; win16beta review r1
   F7).
   - Only WM_DDE_ACK, WM_DDE_ADVISE, WM_DDE_DATA and WM_DDE_POKE pack a
     pair. WM_DDE_EXECUTE carries its HGLOBAL as the lParam. Every other
     message carries two words, including TERMINATE and UNADVISE, where
     (0,0) is valid (`dde_raw.inc`, `dde_wire.inc`). This matches Wine's
     switch.
   - The pairs live in one 64-entry table. Pack, Unpack, Free, Reuse and
     the cleanup each hold the USER lock around every table access, and a
     reader copies both values out before the lock is released, so
     nothing is read after a free.
   - The lParam is a handle, never an address:
     `0x40000000 | generation << 6 | slot`, with a 24-bit generation that
     advances each time a slot is reused. Slots are handed out in
     rotation, so a freed lParam never names a later pair (no ABA). A
     stale or foreign lParam fails, as Wine's GlobalLock of a freed block
     does. The handles stay below 2 GB.
   - Unpack zeroes the outputs it is given (both are optional) and returns
     FALSE on failure, with last error 87. A full table makes Pack return
     0 with last error 8.
   - Reuse keeps the pair when both messages pack one, and otherwise frees
     or packs as Microsoft documents.
   - One deliberate difference from Wine: an ACK whose lParam is not
     shaped like a pair handle is split into two words. The ACK a server
     sends in answer to WM_DDE_INITIATE carries two atoms, unpacked
     (MAKELPARAM), and CiukiOS's cross-process DDE wire
     (`dde_wire.inc` `u32_dde_wire_send`) and the Win16 DDE bridge
     (`sdk/win16/ui/dde.c`) pass every DDE message, that ACK included,
     through UnpackDDElParam. Wine returns FALSE there (GlobalLock of a
     non-handle).
6. **The XP upcase table in NTDLL** (`sdk/win32/ntdll/strings.c`).
   - RtlUpcaseUnicodeChar returns `ciuki_reg_upcase` for every UTF-16
     unit: the XP `$UpCase` table (Wine maps every unit the same way,
     through the uppercase table of its own l_intl.nls).
     RtlUpcaseUnicodeString, RtlCompareUnicodeString,
     RtlEqualUnicodeString, RtlPrefixUnicodeString, RtlHashUnicodeString,
     RtlUpcaseUnicodeToMultiByteN and the drive-letter path of
     RtlGetFullPathName_U all fold through it.
   - No unit at or above U+0080 maps below U+0080, so ASCII comparisons
     are unchanged. ß, dotless ı and long ſ stay unfolded, as in the XP
     table.
   - RtlUpperChar (the ANSI routine) stays ASCII.
   - RtlUpcaseUnicodeString with a destination too short returns
     STATUS_BUFFER_OVERFLOW (0x80000005), as Wine's locale.c does.
   - USER32's CharUpperW/CharLowerW keep their own CP1252-plus-pair
     tables (`user32/text.c`). XP has no lowercase counterpart of
     `$UpCase` in the tree, and the two routines are not shared.
   - FAT short-name mapping is not changed (U+017F to S needs an owner
     decision).

### Host evidence

- `tests/host/win32/sysinfo_test.c` (`test_sysinfo.py`): classes 16, 64
  and 44, and NtQueryInformationProcess class 3. It also runs the
  probe-then-allocate model, which now covers 18 classes.
- `tests/host/win32/ntdll_upper_test.c` (`test_kernel32.py`
  ntdll-upper): classes 2, 18, 24 and 26 with every size, handle,
  alignment and null case, and the PRIOCLASS mapping. It also checks the
  upcase table: the full 65,536-unit loop, whose dump is checked against
  the MD5 above, and the Compare, Equal, Prefix, Hash and overflow cases.
- `tests/host/win32/kernel_core_test.c` (`test_kernel_core.py`):
  W32_S_HANDLES, with rows, order, count-only, a short array, a closed
  handle, error 998 and the record bounds.
- `tests/host/abi_layout_test.c`: W32_S_HANDLES, W32_HANDLES_MAX and the
  row layout.
- `tests/host/win32/user32/user32_test.c` (`test_user32.py`): the DDE
  pair table under 4 threads × 20,000 rounds, plus `test_apps`
  `test_data_transfers` repeated under ASan.
