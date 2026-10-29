# Fonts folder installation and removal (fx-shell-gaps3 C)

Research checked on 2026-10-29. The Windows 98 Resource Kit, chapter 11,
`build/rskt/wrkc11_3.htm`, “How Windows 98 Loads Fonts” and “Installing Soft
Fonts from Disks or Network Locations”, specifies the machine Fonts registry
key, File / Install New Font, a source folder and selected fonts. The local
read-only research copy is `/home/peronslayer/Desktop/CiukiOS/build/rskt`.
It also describes removing font icons from the Fonts folder.

Primary Microsoft references:

- [AddFontResource](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-addfontresourcea):
  registration is needed for persistence; adding a resource alone lasts one session.
- [WM_FONTCHANGE](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-fontchange):
  notify all top-level windows after changing the font pool, with zero parameters.
- [RemoveFontResource](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-removefontresourcea):
  existing references retain their loaded resource. Its Windows NT registry
  example does not replace the Windows 98 key documented in the Resource Kit.
- [OpenType font organization](https://learn.microsoft.com/en-us/typography/opentype/spec/otff):
  big-endian sfnt directory, table offsets and lengths.

The existing native preview reads twelve pinned fonts in `/System/fonts`;
Win32 adds fonts in `/WINDOWS/FONTS` and reads
`HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Fonts`. Preserve both
stores and the pinned system faces. Installation uses the existing call-99
SYSTEM service boundary: administrator check, frozen source read as the caller,
fixed destination, exclusive creation and checked writes. No-copy installation
validates the source through the same boundary and registers its full DOS path.
The existing REGISTRY broker enforces administrator authority for the HKLM
mutation. The native client compensates failed registration by removing a new
copy, and failed removal by restoring the registration. These are separate
filesystem/registry operations, not a power-loss atomic cross-store transaction.

The Fonts page uses the shared Open dialog filtered to TrueType files, titled
Install New Font, with its checkbox labelled “Copy fonts to Fonts folder”.
The source folder can be navigated in that dialog. Delete requires confirmation.
Filesystem and registry work runs in the Fonts worker. System-store faces have
no delete action; the kernel removal service accepts only a leaf in the separate
install store. No-copy removal unregisters the source and preserves its bytes.

After a successful registry change, the administrator service marks every live
Win32 UI thread for font-change notification and wakes the existing message wait
set. USER delivers WM_FONTCHANGE on each owning thread to its top-level windows.
GDI refreshes registered faces when selecting/enumerating fonts, preserving
already-realized resources until their references close. No new panic path.

Bounds match the existing TrueType-only bridge: `.FON`, `.FNT`, CFF and
collections remain outside this change. The source snapshot is at most 16 MiB;
the bridge's existing face budget still applies. The native list retains its
32-row limit and reports when full. Registry names and paths are checked for
length rather than silently truncated. Copying is exclusive: duplicate names
or files are refused. The confirmation snapshots the selected registration;
removal checks that its current path still matches before deleting it.
