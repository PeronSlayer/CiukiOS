# fx-cxdeskicons

Research and implementation decisions (2026-11-24; host evidence only).

- [Microsoft KB330170](https://ftp.zx.net.nz/pub/mirror/ftp.microsoft.com/MISC/KB/en-us/330/170.HTM)
  documents XP's Customize Desktop checkboxes and Arrange Icons By > Show
  Desktop Icons. The latter affects the desktop surface, not Explorer.
- [Microsoft Desktop policy reference](https://learn.microsoft.com/en-us/windows/client-management/mdm/policy-csp-admx-desktop)
  distinguishes NoDesktop and NoNetHood policies from user preferences.
  These policies are not a substitute for the requested per-icon preferences.
- [Microsoft icon settings](https://support.microsoft.com/en-us/windows/experience/personalization/customize-the-desktop-icons-in-windows)
  confirms separate visibility and picture customization controls.
- [Microsoft KB285193](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/285/193.HTM)
  describes Effects > Change Icon for the inherited Windows 98 system icons
  after an upgrade to Windows 2000. This is picture customization, separate
  from XP's visibility checkboxes.
- [Wine shell32 desktop folder](https://github.com/wine-mirror/wine/blob/master/dlls/shell32/shfldr_desktop.c)
  and [Explorer desktop](https://github.com/wine-mirror/wine/blob/master/programs/explorer/desktop.c)
  were inspected as implementation references: shell namespace enumeration and
  desktop presentation are distinct. Current Wine does not implement the exact
  HideDesktopIcons paths in these files; the paths are the directive's contract.
- The owner's local Windows 98 Resource Kit, `wrkappd_3.htm` (Desktop profile
  components and per-user HKCU settings), `wrkc03_2.htm` (Desktop setup choices),
  and `wrkc31_5.htm` (HKCU and the current profile), corroborates the per-user boundary.
  Windows 98 Effects picture customization is retained; XP-style visibility is
  an explicit extension required by this directive.
- The original kit's `NETADMIN/POLEDIT/WINDOWS.ADM` (lines 551–587) and
  `NETADMIN/PROFMGR/POLICIES/EN/SHELL.ADM` (lines 12–30, 226–233) were also
  checked read-only. They define NoNetHood and NoDesktop under the Explorer
  restrictions, with different single-item and whole-desktop effects.
  Those administrative policies remain distinct from this user preference.
  No kit files or text were imported into the repository.

Implementation uses five stable identities: Computer, Documents, Recycle Bin,
Pictures, Network Neighborhood. Ordinary entries retain their filesystem
indices and Delete behavior. Both XP visibility branches are written together;
the classic branch is read for this classic shell, with the new branch as a
fallback. Missing values keep existing CiukiOS defaults. My Computer's picture
remains the exact approved portrait. Other choices use the existing Tango
family. Apply/OK publishes changes; Cancel preserves the last successful Apply.

The extra Pictures item uses `{3ADD1653-EB32-4CB0-BBD7-DFA0ABB5ACCA}` as its
stable registry identity; this is a CiukiOS extension to the XP item list,
not a claim that XP offered a Pictures desktop checkbox. The existing
Documents and Recycle Bin picture settings remain compatible with saved
themes. The computer picker offers only the deterministic approved portrait.
Restore Default restores the selected picture, leaving visibility intact.
The generated bilingual Control Panel search index includes the new item names.

Registry reads and writes use the existing per-session HKCU broker on workers.
Only the Control Panel writer installs the immutable post-save registry
publisher. Ordinary desktop position/cache writes leave it unset, so a late
snapshot cannot republish stale visibility over a user's new HKCU choices.
The settings-writer regression exercises this ordering and failed-write/retry
behavior with durable file I/O and a publication callback.
The native settings file keeps a fallback snapshot. Missing/malformed registry
values retain that snapshot; temporary read failures do not block logon.
Writes report errors through the existing asynchronous Apply completion and
can be retried. Both visibility branches are written before the successful
completion broadcasts the existing ShellState notification. Files refreshes
its Desktop listing and system tree nodes on that notification; its periodic
scan also detects changed preferences. The global all-icons switch affects
only the desktop surface, as Microsoft KB330170 specifies.

Host regression coverage includes every one of the 32 visibility combinations,
automatic and free arrangements, ordinary file indices, input/selection, rendering cache equivalence, individual
Apply/Cancel/failed-save/concurrent-merge behavior, the production registry
broker across two users, and Files live refresh. No public ABI or SDK header
was changed, and no third-party code was imported.

Verification and remaining integration evidence are recorded in
`build/codex/cxdeskicons-report.md`.
