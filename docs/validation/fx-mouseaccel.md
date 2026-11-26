# Pointer acceleration

The owner requested the two-threshold cursor model in `docs/directives/fx-mouseaccel.md`.
Research sources and implementation decisions:

- [Microsoft mouse_event remarks](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-mouse_event): compare the original absolute distance independently on each axis with each threshold using strict greater-than. A nonzero acceleration enables the first doubling; level 2 enables the second doubling. Apply cursor speed afterward; speed 10 is neutral. Absolute positions bypass ballistics.
- [Microsoft SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa): GETMOUSE/SETMOUSE exchange three integers; GETMOUSESPEED/SETMOUSESPEED use the separate 1..20 speed, SET passing the integer in pvParam. SPIF_UPDATEINIFILE controls persistence.
- [Wine win32u/input.c, update_mouse_coords](https://github.com/wine-mirror/wine/blob/master/dlls/win32u/input.c): relative synthetic input is accelerated before cursor delivery; absolute input bypasses it. Wine tests the second threshold after doubling. CiukiOS follows Microsoft's original-distance wording instead; a regression distinguishes these cases.
- [Wine win32u/sysparams.c](https://github.com/wine-mirror/wine/blob/master/dlls/win32u/sysparams.c): HKCU Control Panel\\Mouse uses decimal REG_SZ MouseThreshold1, MouseThreshold2, MouseSpeed (acceleration) and MouseSensitivity (separate cursor speed), defaults 6, 10, 1, 10.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc05_4.htm`, Table 5.10: MouseThreshold1, MouseThreshold2 and MouseSpeed moved from WIN.INI [Windows] into the registry. `wrkc31_3.htm` lists mouse settings retained by the UI. These passages do not give a nondefault 1..20 sensitivity transfer table.

The existing implementation reported GETMOUSE defaults but kept SETMOUSE private to each USER process. Desktop, interrupt-time pointer tracker and fullscreen lease cursor only used CiukiOS's existing numerator-over-8 sensitivity curve. The new shared helper applies acceleration before that curve. Raw relative events are delivered before this helper and retain their original counts. MouseKeys and tablet positions keep their existing pixel/absolute semantics.

The nondefault sensitivity curve is retained pending independent Windows 98 measurements; these sources specify its range and neutral point, but do not establish exact intermediate multipliers. No claim of measured Windows 98 equivalence at every slider position is made. See the implementation report for verification and remaining qualification.

The implementation shares `ciuki/mouse_motion.h` between desktop motion, the kernel tracker/lease cursor, and USER synthetic relative input. Arithmetic uses 64-bit intermediates with bounded output. Thresholds default to 6/10 and acceleration to 1; the Mouse page exposes speed 1..20 and acceleration None/Low/High (0/1/2), with English and Italian text. Custom thresholds set by SPI survive page edits.

SPI_SETMOUSE sends all three values in one desktop transaction. Validation rejects negative thresholds and levels outside 0..2, rolling back an invalid tuple. Persistent settings are mirrored as decimal REG_SZ on a worker; logon reads the user's hive. Volatile SPI settings retain a separate durable value and never overwrite HKCU. Explicit persistent writes during the logon read win over its result.

`DESK_INPUT_MOUSE` negotiates values 35..37. Existing clients retain 21- or 34-value snapshots. A complete mouse snapshot and the four existing appearance parts are separate bounded packets. Tracker sizes 60/92 and lease size 84 remain accepted with their previous linear semantics; new sizes 104/96 append thresholds and acceleration. All fields and new ABI constants are in the layout oracle, and the API reference is regenerated.

Raw lease code-1 records are queued before cursor acceleration. The cursor code-0 position and hardware cursor use the shared accelerated result. DirectInput engine code is unchanged. MouseKeys, absolute tablets, SetCursorPos and synthetic absolute coordinates bypass acceleration.

## Round 2 research and persistence audit

Rechecked the Microsoft and Wine sources above on 2026-11-25. They still do
not specify the Windows 98 sensitivity transfer table or stock applet's slider
mapping. The author's original [win98-mousefix research](https://github.com/oerg866/win98-mousefix#pointer-speed-slider-userexe)
reports that the unpatched 9x slider changes acceleration thresholds, while
MouseSensitivity remains a separate setting. Its replacement linear table is
explicitly a patch, so it is not a Windows 98 reference table. This evidence
reinforces the open UI/sensitivity qualification; no table or implementation
is copied from that project.

The registry worker previously abandoned its initial read after 30 failures
and then wrote the local snapshot over values it had never read. This could
replace existing HKCU settings after a temporary registry outage. Keep retrying
the initial read before any mirror writes, preserving explicit persistent SPI
edits made during the outage. Supply the retry deadline to the idle loop and
clear it when work starts, so recovery needs neither user input nor a busy poll.
These are persistence fixes within the existing mouse-settings contract.

The lifecycle audit also found that the power-state shell path bypassed worker
completion, and session flush did not drain pending mouse mirrors. Reap completed
mouse jobs during power handling and drain the current user's mirror before
the existing bounded session flush or legacy profile switch. Registry failures
return the existing retry result; the existing Cancel/Force policy remains in
charge. No hive is flushed ahead of its pending mouse writes.

## Round 3 live settings audit

The Microsoft SystemParametersInfo and mouse_event references above make the
mouse tuple session state used by relative cursor movement. The desktop's
fullscreen route renewal compared speed, geometry and flags but omitted the
three newly added tuple fields. Changing only a threshold or acceleration
could therefore leave the kernel cursor on the previous tuple for the rest
of the lease. Compare all three fields before suppressing a renewal; keep
the existing kernel-owned position/remainders and raw counts on renewal.
Cover individual field changes and an atomic SPI tuple through the production
desktop protocol, then verify kernel renewal and raw delivery at each level.
The compositor already compares its entire tracker record, including these
fields; exercise its live publications at all three levels too.

Startup must schedule the HKCU import even when reading desktop.cfg fails.
Otherwise the uninitialised mirror cache can write defaults to a hive it
has never read. Both settings-load exits now initialise the same import;
the production worker test covers importing over local defaults and retrying
an unavailable hive before any mirror writes.

The named primary sources were revisited for this audit. The Resource Kit's
`wrkc05_4.htm:479–509` and `wrkapph_3.htm:95–109` still supply no complete
sensitivity table or stock applet tuple mapping. No change to the inherited
nondefault curve or unqualified UI mapping follows from this audit.

## Round 4 volatile settings and accessibility audit

Microsoft's [SystemParametersInfo persistence flags](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
make updating the user profile an explicit operation. Applying a theme or
relaying out windows must therefore preserve session-only mouse values and
their durable backing values. `desk_shell_apply` currently clears the input
volatile mask even when neither input configuration nor session changes.
Move that reset to full configuration replacement and shell reset boundaries;
keep repaint/geometry operations independent of input persistence. Verify the
tuple and speed through the production desktop protocol and durable snapshot.

Microsoft's [MOUSEKEYS description](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-mousekeys)
specifies pixel positioning and separate accessibility speed controls, including
Windows 95/98 modifier behavior. The existing accessibility producer supplies
pixel steps tagged `DESK_ACCESS_SOURCE`. Preserve the normal desktop's bypass
in the shutdown motion path too; hardware relative motion must still accelerate,
and tablet absolute positions must remain unscaled in both paths.

Rechecked the named Microsoft/Wine sources and the Resource Kit's registry
migration and pointer slider passages. None supplies the missing stock Windows
98 slider mapping or full sensitivity transfer table. The reference-measurement
qualification recorded above remains required; this audit does not invent one.

## Round 6 desktop gate motion audit

The Microsoft mouse_event and SystemParametersInfo references above make the
mouse tuple cursor state; entering the desktop's interim logon/lock gate does
not change that state. The gate consumes motion before the ordinary relative
motion handler, and its own handler currently adds the unscaled deltas. Apply
the same cursor transform before handing relative hardware motion to an active
gate. Absolute tablet coordinates are already converted to pixel differences
by the caller and must bypass the transform, as must MouseKeys pixel steps.
A suspended gate continues to discard motion without changing fractional carry.
Cover both logon and lock modes, all three acceleration levels, both bypasses
and suspension through the production desk_input path. This concerns the
interim desktop-owned gate; trusted LOGON_UI has its separate input loop.

The named Microsoft and Wine references and the read-only Resource Kit
(`wrkc05_4.htm:479–509`, `wrkapph_3.htm:95–109`) were revisited. The stock
Windows 98 slider-to-tuple mapping and nondefault sensitivity/rounding table
remain unqualified. The original win98-mousefix author's research linked above
also distinguishes the hidden sensitivity API from the stock threshold slider;
its replacement linear-speed table remains unsuitable as a stock oracle.

## Round 7 motion packet boundaries

Microsoft's mouse_event threshold tests apply to each specified relative
movement. Acceleration is nonlinear: at level 2, two separate X movements of
6 produce 12 pixels, while one movement of 12 produces 48. The kernel tracker
must preserve these boundaries when replaying unread motion after a stale
desktop publication. Audit of i8042.c enqueue and grants.c desktop_input_event
confirms that motion records are neither folded nor accumulated before the
transform; the lease path also transforms each event after queuing raw counts.
Add an independent, documented-distance trajectory regression for both signs
and every acceleration level, including replay from full and partial desktop
snapshots. No runtime change is required by this audit.

Revisited the Microsoft mouse_event/SystemParametersInfo references, Wine's
upstream input.c update_mouse_coords and sysparams.c mouse entries, and the
read-only Resource Kit passages cited above. These still do not establish the
stock Windows 98 applet mapping or nondefault sensitivity/rounding curve.
