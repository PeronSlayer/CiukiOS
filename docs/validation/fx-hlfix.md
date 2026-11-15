# Installer shortcuts and Half-Life startup audit

Research sources and implementation decisions for directive `fx-hlfix`:

- Microsoft [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
  and [IShellLink::Resolve](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-resolve):
  persist target, arguments, working directory and icon separately; try the
  saved path before bounded moved-target recovery, suppressing UI for NO_UI.
- Microsoft Platform SDK [Command-String Interface](https://techshelps.github.io/Win32/html/m40p2g.htm)
  and [KB Q138800](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/138/800.HTM):
  PROGMAN CreateGroup/AddItem is an installer shortcut route. CiukiOS's
  `ws_native` rejects non-C: targets, unlike its Win32 loader and desktop.
  Use the same C: root and `/mnt/<letter>` mapping for DDE target checks.
- Revenera [AddFolderIcon](https://docs.revenera.com/installshield/LangRef/LangrefAddFolderIcon.htm):
  executable quoting is separate from argument quoting; Start In and icon
  are distinct fields. This current vendor reference documents the interface,
  not proof of the precise route taken by the owner's IS5 binary.
- Microsoft [KB Q51978](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/51/978.HTM):
  first primary on each disk, then logical drives across disks, then remaining
  primaries. The rule is more specific than simply all primaries before all
  logical drives. Windows 98 does not use NT Mount Manager persistence.
  The read-only Windows 98 Resource Kit chapter 5 `wrkc05_6.htm`, CD-ROM
  Support/RAMDrive, confirms that MSCDEX assignment follows Config.sys;
  chapter 10 `wrkc10_5.htm`, Partitioning Drives, distinguishes the physical
  disk order and primary/extended/logical partitions. Book text is not copied.
  The old boot loop mounted every partition on disk 0 before examining disk 1.
  Enumerate fixed disks in the three documented passes before optical media;
  retain the existing CBI1 boot identity and the single-disk hot-add interface.
- Microsoft [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa):
  preserve the executable, quoted command line and current directory as
  separate launch inputs. CiukiOS's desktop helper already supplies the
  target's parent directory when a PE shortcut omits Start In.
- Microsoft [Application Registration](https://learn.microsoft.com/en-us/windows/win32/shell/app-registration):
  App Paths is a ShellExecute executable lookup, not a CreateProcess lookup;
  Uninstall entries are separate installer state, not shortcut targets.
  The shell previously omitted this lookup. After an ordinary bare-executable
  search fails, consult the Windows 98 HKLM key (including an omitted .exe),
  remove enclosing target quotes and construct a private child environment
  with its Path prefix. Preserve arguments and Start In. Qualified shortcuts,
  document handlers and access errors do not use this fallback. HKCU App Paths
  is a later Windows feature and is not imported into the Windows 98 model.
- Valve's [Half-Life SDK](https://github.com/ValveSoftware/halflife):
  game/client SDK sources are not the proprietary 1998 engine. Exact engine
  imports, renderer selection, registry values, mutex/class names and failing
  calls require the lead's trial logs or a read-only binary inspection.

Host results, the API audit and remaining decisions are recorded in
`build/codex/fx-hlfix-report.md`. No game execution or hardware evidence is
claimed by host path and API tests.

## Runtime readiness boundary

| Startup facility | Repository evidence and boundary |
| --- | --- |
| OpenGL | `sdk/win32/opengl32/context.c`, `mesa.c` and `sdk/mesa/device.c` implement WGL context creation/current binding and the static Mesa device bridge. Microsoft [wglCreateContext](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglcreatecontext) requires the DC pixel format before context creation. Use the real Mesa WGL host fixture as evidence; the generic W32_HOST_MODEL provider substitutes a driver. No engine frame is claimed. |
| Software renderer | `sdk/win32/ddraw/device.c`, `surface.c`, `blit.c` and `sdk/win32/gdi32/objects.c` implement palette/surface/DC transfers, exclusive/windowed modes and GetBoundsRect. Authored DirectDraw pixel and loss/regrant fixtures exercise those paths. The engine's renderer DLL and exact mode sequence remain unknown. |
| DirectSound | `sdk/win32/audio/dsound.c`, `mix.c`, `runtime.c` implement primary/secondary buffers, cooperative level, looping, lock/unlock, position and PCM mixing. Microsoft's [DirectSound driver models](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416769(v=vs.85)) distinguish the 9x VxD and WDM paths; a process mixer is not evidence of the game's exact DMA timing. |
| WinMM/CD | `sdk/win32/audio/misc.c`, `mcicd.c`, `mcistr.c` implement mixer queries/stream volume and MCI CD open/play/stop/status/TOC/notifications. Microsoft's [CD device example](https://learn.microsoft.com/en-us/windows/win32/multimedia/opening-a-simple-device-by-using-the-device-type-constant) uses MCI_OPEN_TYPE_ID. Physical Red Book/analog audibility needs the trial drive/media. |
| Mixer correction | `misc.c` returned success while ignoring master-control writes. Microsoft [mixerSetControlDetails](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-mixersetcontroldetails) sets the requested control. The project's `docs/design/win32-personality-contract.md`, Audio, explicitly maps master/wave controls to stream gain and reserves the system master to the desktop. Apply that existing policy to both get and set: master writes now affect the caller's stream and read back consistently, without granting system-master authority. This remains the documented virtualization difference from a Windows 98 global mixer. |
| Registry | The production hive service and advapi32 facade persist arbitrary HKCU/HKLM keys. Tests write and reload authored Valve/Half-Life, App Paths and Uninstall values. Do not seed guessed renderer, resolution or CD-key values for an unidentified game build. |
| Command line/Start In | `apps/desktop/win32_launcher.c` supplies a quoted Windows image name, preserves the argument tail and uses an explicit Start In or the PE's parent directory. Long paths on E: are checked through the real file API after cache/namespace remount. |
| Mutexes/classes | `sdk/win32/kernel32/core.c`, `src/kernel/proc/win32/objects.c` and `sdk/win32/user32/windows.c` provide named mutex creation, duplicate-name status, class registration and FindWindow. Microsoft [CreateMutexA](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-createmutexa) and [RegisterClassA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerclassa) describe these generic mechanisms. No evidence identifies this executable's exact mutex/class strings. |

The previously documented Half-Life imports GetBoundsRect, OpenFileMappingA
and WindowFromDC already have implementations and existing host regressions.
The directive's unknown trial failure must be matched to logs/imports before
claiming that the original game starts or renders correctly.
