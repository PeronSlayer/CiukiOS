# Display fallback failure matrix (fx-isofallback)

Research and implementation record, 2026-12-14. Host evidence is not firmware,
QEMU or physical hardware qualification.

## Sources and decision

- Microsoft Windows 98 Resource Kit, chapter 5, `wrkc05_8.htm`, "Safe Mode",
  and chapter 27, `wrkc27_3.htm` (Safe mode), `wrkc27_2.htm:871-880`
  (Automatic Skip Driver) and `wrkc27_2.htm:1162` (VGA), in the owner's read-only Resource Kit
  extraction: Safe mode loads basic keyboard/mouse and standard VGA support,
  allowing configuration changes before a normal restart. Chapter 27's
  Automatic Skip Driver policy counts failed device starts, rather than
  treating every interrupted boot as a permanent driver failure.
- Microsoft's [Windows 98 Display.txt, Q188481](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/188/481.HTM)
  (Microsoft-authored primary text, archived mirror): a display driver can be
  converted to VGA, and Safe mode omits the original accelerated display driver.
- Linux [DRM helpers](https://docs.kernel.org/6.6/gpu/drm-kms-helpers.html),
  [drm_fb_helper.c, v6.12](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/drm_fb_helper.c):
  last-close restores the fbdev mode through the DRM owner's modesetting path.
- Linux [aperture.c, v6.12](https://github.com/torvalds/linux/blob/v6.12/drivers/video/aperture.c)
  and [fbcon documentation](https://docs.kernel.org/fb/fbcon.html): aperture
  ownership is exclusive. A removed firmware framebuffer is not automatically
  resurrected; detaching fbcon need not leave an available vgacon, particularly
  after a graphics-mode boot.

Repository comparison: registry.c selects the generic VESA provider when no
native mode owner is admitted; fbdev.c excludes refused modules, preserves an
unsafe fallback guard, and refuses mode changes when stop cannot prove CPU
access safe. opengl32 already supports a software renderer after a family
provider fails to open. These boundaries must remain intact.

The common startup attempt ends after activation. Family-specific runtime
markers do not cover every adapter. Add a separate, committed common runtime
marker before activation, retained through runtime and after quarantine or an
unsafe stop. Include it in the existing keyed ASD/retry transaction. Only its
own healthy, stopped session may retire it. Persistence runs outside the
presenter lock; no additional hardware access is authorized by the marker.
Safe mode must explain the existing System Configuration disable action.

The marker is `accel-<id>-<vendor>-<device>-runtime.cfg` in the SETTINGS
folder. It commits and closes before `start`; activation's existing keyed
marker can then end independently. A healthy mode stop queues retirement to
the existing marker worker, including when a module has already been fenced.
That I/O remains busy to shutdown until it finishes. A failed initialization,
quarantine or non-transient stop error retains the runtime marker. Explicit
retry also clears its in-memory ownership so the next BEGIN really writes it.
Cold shutdown never clears another boot's marker. Existing ASD attribution,
the one-retry/two-failures rule and explicit keyed retry remain authoritative.

Orderly shutdown stops the healthy owner before retiring its marker and before
storage teardown; presenter admission has the shutdown deadline. If shutdown
is cancelled, the marker/start worker reactivates the owner. An unsafe or
unavailable owner keeps its marker. No CPU/firmware-access rule is relaxed.
The Safe mode "Display problem" notice names System Configuration's existing
Selective startup control; it does not silently change the user's settings.

## Round 2 review decisions

Rechecked the primary sources above and the common activation, batch recovery,
reset parser and unattended hardware-check paths. Resource Kit chapter 27's
ASD rule counts device failures; an interrupted healthy session alone must
not consume that allowance. Linux's fbdev restoration remains an operation
of the hardware owner, and fbcon's vesafb notes explicitly warn that detaching
fbcon after a graphics boot can leave dummycon instead of VGA. These support
the following corrections without changing hardware ownership policy:

- Latch runtime failure whenever the registry reports quarantine, even if a
  prior batch failure already blocked acceleration. Keep the existing block
  reason and quarantine counter semantics. A later successful stop permits
  safe access but cannot turn that failed session into a healthy one.
- Accept the exact `accel=runtime` BEGIN alongside `accel=attempt` in the
  conservative reset parser. Diagnostic/unknown lines, duplicate BEGINs and
  malformed payloads remain non-resettable. The existing classified-reset
  and display-fault checks still decide whether recovery is allowed.
- Commit the runtime marker before unattended diagnostic activation as well
  as normal activation. Refuse hardware start if persistence fails. A healthy
  diagnostic stop retires its marker outside presenter; validation quarantine
  and non-transient stop failures retain it.
- Regenerate the log collector schema so marker-clear and recovery diagnostics
  retain their declared fields in collected reports.

Host reproductions live in `test_display_fallback.py`:
`test_quarantine_after_block` executes production partial-dirty batch recovery
and shutdown; `test_hardware_check_runtime_marker` checks diagnostic activation,
stop, comparison failure and storage refusal; `test_common_runtime_marker_persistence`
checks unrelated resets, malformed markers and the existing GPU-failure policy
against committed/cache storage. `test_testerlogs.py`'s `test_schema_current`
detects the stale generated schema. All four regressions fail with the Round 1
production files from `1dd4f13a1`; full commands and results are in the report.

## Failure matrix

| Failure | Required outcome | Host evidence |
| --- | --- | --- |
| No matching module | Generic VESA mode owner, software pixels | Common registry/fbdev matrix |
| Missing module file, refused probe, refused eligibility | Module excluded or safely unaccelerated; software pixels and VESA mode owner | Module registry matrix |
| Start fails after ownership | Safe software only after idle proof; unsafe guard otherwise retained | Common fbdev matrix |
| Runtime hang, timeout or bus/DMA error | Runtime marker was committed before activation; quarantine retains it across reboot; unsafe CPU/firmware entry refused | Common fbdev and committed/cache persistence matrices |
| GL family DLL absent or refuses open | Working software WGL context and rendered pixels | Production opengl32 matrix |
| Mode change / full-screen return | Safe stop permits common mode transaction; unsafe stop refuses it and requires reboot to Safe mode | Common fbdev and display lifecycle replay |
| Safe mode boot | No accelerated activation; usable basic display and directions to disable the display driver | Common registry and desktop recovery tests |

Exact commands, results, limitations and lead-only checks are recorded in
`build/codex/isofallback-report.md`.
