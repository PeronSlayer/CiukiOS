# Display mode continuity

Research checked on 2026-12-10. Implementation directive: `docs/directives/fx-modeseam.md`.

Microsoft's [ChangeDisplaySettingsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexa)
defines a temporary FULLSCREEN mode, validation-only TEST, and NULL settings as
the registry-mode restore. [WM_DISPLAYCHANGE](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-displaychange)
announces a changed resolution/depth. [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp)
distinguishes activation of another application from activation of another
window of the same application.

[SetDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode),
[RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
and [SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
separate changing the exclusive primary's mode from releasing exclusive access.
Wine 10.0 [win32u/sysparams.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c)
(`NtUserChangeDisplaySettings`, `apply_display_settings`) validates TEST before
applying a mode and broadcasts the completed change. Its
[ddraw/ddraw.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c)
(`ddraw7_SetDisplayMode`, `ddraw7_RestoreDisplayMode`,
`ddraw_set_cooperative_level`) keeps mode changes distinct from cooperative
ownership. No intervening desktop-mode operation is required for a mode change.

The local Windows 98 Resource Kit, chapter 24, `wrkc24_3.htm` (Display),
describes dynamic resolution/depth changes with compatible drivers; chapter
12, `wrkc12_1.htm`, describes DirectDraw's direct primary/offscreen access.
These are architectural evidence, not a specification of a grace timeout.
The private book and trial capture are not redistributed here.

Repository comparison: USER `change_settings` called `cds_release` before
every accepted real change; desktop `lease_request` synchronously revoked on
release and refused grants while leased; kernel `grant` likewise refused an
active lease. `display_set_impl` treated any retained native provider as a
return to its desktop snapshot. Together these forced a desktop restore
between successive application modes. TEST already returned before leasing;
the boot 162 `cds-ready` records prove real CDS grants, but do not contain the
original flags or return addresses. They cannot establish why the closed
application selected 1024x768 and 800x600. Add API attribution rather than
claiming that an enumeration or TEST call changed hardware.

Policy: an authenticated replacement retains the original desktop snapshot,
retires the old presentation tuple, and sets the new mode directly. A short
release/hide interval keeps exclusive presentation fenced and black. The
initial grace is 1500 ms. Boot 162's 800x600 release starts at 2082886 ms;
the next grant starts at 2084364 ms: 1478 ms apart, including the 1117 ms
kernel restore (the desktop's end-to-end restore record is 1147 ms).
The next grant therefore follows the restore completion by about 361 ms.
The new path removes the restore; 1500 ms covers even the original interval
with scheduling margin. This is a CiukiOS scheduling policy implementing the
directive's continuity requirement, **not** a documented Windows timer.
Exit and activation of another application bypass the grace. Repeated polls
or releases must not extend it indefinitely. Actual application requests
remain real mode changes; suppressing the 800x600 request would require
evidence that it is merely a validation request.

The directive makes the display lease process-owned across GUI-thread mode
handoffs. `WM_ACTIVATEAPP` notifications retain their existing GUI-thread
semantics; changing threads inside that process no longer immediately
restores its desktop mode. DirectDraw's window minimization policy remains
in place; a hidden drawable with no replacement still expires normally.

A published small framebuffer has a shorter registry claim than its desktop
predecessor. Before a retained provider borrows that aperture for SwitchMode,
the common stopped-framebuffer transaction grows its claim up to the
original desktop/target span, with `registry_replace_mmio` overlap and idle
checks, a new generation, and a fresh quiescence proof. A temporary kernel
alias clears the next mode's visible rows before programming it, preserving
pitch padding. On initial entry, a temporary extension claim clears any
larger target without invalidating the provider's prepared generation; it
is released before the provider's ordinary entry protocol. A pending desktop
return repaint can be superseded by the next exclusive request, including
after a transient entry failure. BO-backed KMS fronts at a different physical offset use
their provider's reclaim protocol. NVIDIA's `mesa/scanout.c:make_fb` clears
each new pinned framebuffer before committing it. Its adapter joins the
reclaimed old memory partitions atomically, then partitions around the new
front, retaining the whole heap throughout. This preserves the resource
rules instead of treating an old desktop handle as authority.

Black is also a colormap operation: an indexed application's entry zero or
a hardware gamma ramp's zero entry may be bright. Neutral handovers fence
writers, blacken the hardware colormap, and clear/select row zero. Resume
restores the application colormap; a replacement establishes the new mode's
system colormap before publishing its new tuple. The kernel independently
expires a black handover after the same 1500 ms interval, so a stalled
desktop cannot keep the fence indefinitely. Application/desktop exit and
secure attention still revoke immediately.

Destroying the focused carrier activates a surviving same-process window
directly. The former intermediate `desk_focus(-1)` was an application
deactivation and restored the desktop even when the next window belonged
to the same process. GUI-thread activation messages still run normally.
Pointer save-under/tracking state is retired on a handover even if a
same-layout switch retains the framebuffer generation; presentation and
palette/gamma writes remain fenced throughout the neutral interval.

The host regression uses boot 162's real 1024x768, 800x600 and 640x480
requests on the production desktop protocol and kernel display/fbdev
transactions. The identical continuity assertions reject the parent
kernel sources. All registered family models use the same common
lifecycle test with direct and release/black replacements, real model
VRAM, stale-tuple checks and driver draws; their fixed fixture geometry
uses alias mode identifiers. Separate Savage, Mach64 and Matrox platform fixtures
exercise published leases across actual 640/800 geometry changes.
`build/codex/modeseam-report.md` records commands, measured counts and
the sandbox-only verification limits.
