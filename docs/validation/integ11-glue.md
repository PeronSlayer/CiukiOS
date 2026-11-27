# Integration 11 host fixture alignment

Research checked on 2026-10-29 before changing the fixtures:

- Microsoft [process inheritance](https://learn.microsoft.com/en-us/windows/win32/procthread/inheritance)
  distinguishes inheritable console/standard handles from private resources.
  `fx-acc-dosfs` intentionally makes the fresh user console inheritable in
  `proc_security_launch_prepare`; `proc_inherit` automatically copies only
  stdio. Update the old all-descriptors-empty assertion to check shared stdio
  and absent control/grant descriptors. SYSTEM inheritance remains separately
  forbidden. This is fixture alignment, not a change to credential policy.
- Microsoft [WlxActivateUserShell](https://learn.microsoft.com/en-us/windows/win32/api/winwlx/nf-winwlx-wlxactivateusershell)
  and [Winlogon states](https://learn.microsoft.com/en-us/windows/win32/secauthn/winlogon-states)
  describe shell preparation before the interactive logged-on state. They
  describe the NT logon model used by CiukiOS's security contract, not Windows
  98 V86 or NTVDM. `fx-acc-safemode` and its validation record establish the
  actual CiukiOS serial order: display initialization, then running session.
  Update record selectors and synthetic replay order; keep both observations.
- Microsoft-authored [KB142181](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/142/181.HTM)
  distinguishes Install/Uninstall and Windows Setup; [KB296532](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/296/532.HTM)
  describes Startup Disk. The licensed Windows 98 Resource Kit was read in
  place at `/home/peronslayer/Desktop/CiukiOS/build/rskt/`, `wrkappa_4.htm`
  (Windows Setup / Components / Details) and `wrkappb_3.htm` (Startup Disk
  creation and CD prompt). `fx-cp-setup` and its amendments intentionally add
  the applet tabs while deferring rescue floppy creation. Retain the existing
  uninstall interaction checks and review the changed frame before re-pinning.
- Microsoft [list-view styles](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-window-styles)
  distinguish report columns and icon placement. `fx-files-nav` intentionally
  adds Back/Forward dropdowns, Undo and an editable history combo to Files.
  These affect Recycle Bin frames too. Review those frames before re-pinning;
  retain the existing deletion, restore and confirmation assertions.
- Microsoft [tooltip controls](https://learn.microsoft.com/en-us/windows/win32/controls/tooltip-controls)
  describe hover text. Review the task tooltip's surrounding frame and trace
  its changed pixels before altering its expectation. The shell's dynamic
  My Documents label is intentional (`fx-desk-arrange`); its literal fallback
  and icon must still be checked by the shell table oracle.

Detailed per-failure classification, commands, results and remaining validation
are recorded in `build/codex/integ11-glue-report.md`.

Frame review confirmed that all nine Recycle Bin frames retain their expected
contents, confirmations, menus and properties, with the new Files chrome.
Both Add/Remove themes retain their installed-program list and actions under
the three applet tabs. The only changed transient frame is `tooltip-task`:
its background is About, whose version/build lines changed under `fx-semver`.
The long-title tooltip itself is intact. Only those reviewed hashes are updated.
The directive's [SemVer 2.0.0 reference](https://semver.org/spec/v2.0.0.html)
defines prerelease and build metadata; the human presentation and the unknown
version fallback visible in this host fixture are CiukiOS's own presentation
choices in `apps/desktop/version_name.h` and `shell.c`.

The optional-media tests now check required readable, nonempty inputs before
building or launching anything. Missing, empty or incomplete media skips;
malformed archives or an execution/dialog timeout after admission still fail.
The original two runtime cases were run on detached `main` (`eab34c459`), using
read-only qualified core/upper inputs. Both skip at the existing confinement
preflight because the sandbox kills i386 startup with SIGSYS. No claim of
reproducing or fixing the lead's two dialog timeouts follows from that skip.

The full desktop run additionally found a stale memory-footprint assertion
after `fx-acc-round2` part E (`fx-acc2-cd`). Microsoft
[AutoRun cancellation](https://learn.microsoft.com/en-us/windows/win32/shell/autoplay-reg)
describes explicit foreground-app cancellation, not suppression merely because
an ordinary application has focus. The production change and its tests already
implement this distinction. Keep the footprint fixture's deferral assertion
behind an actual Start-menu blocker; close that menu and allow AutoPlay without
changing the surviving application's focus. This retains the no-allocation
and deferred-media checks while matching the accepted new behavior.
