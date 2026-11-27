# fx-t26 3D: premature SuperSavage completion timeout

## Root cause and research before implementation

The img26 BOOT1.LOG lines 328–335 show a passing minimum followed by the
first 640x480 phase failing with `-5`, phase 3, zero compared samples and
only 1702 us of engine work. Lines 335 and 423 identify `07400000` and
`idle_timeout`; the failure quarantines the shared engine. The three
minimum rounds account for 70 successful transport packets; packet 71 is
the full-size write mask. The following color-clear completion wait fails.
The img25 BOOT.LOG line 355 independently confirms the 70-packet minimum,
with `hardware=1`, a clear marker and active 2D; its full-size refusals at
lines 334–352 have zero engine time and never reach this completion wait.

`savage2d.c:wait_idle_budget` uses 256 polls at 5 us for an established,
unsliced engine. `savage2d_render3d_packet` deliberately disables the yield
callback while shared registers are borrowed. Consequently the poll count
ends its wait after 255 delays (1275 us, plus access overhead), long before
the existing 20000-us deadline. The larger clear is the first operation to
expose this short bound. The log does not measure when that clear would
have completed if the driver had continued waiting.

The zero pixels in lines 368–371 are **minimum** samples, not full-size
samples: its color clear is zero and its far D16 clear encodes as native
zero. The subsequent draw/copy pixels and all three `failures=00` records
confirm that the minimum works. They do not justify changing clear operands,
tile layout, numerical tolerances, power setup or the idle signature.

Sources checked against this checkout:

- S3 [Savage4 Registers, RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  MM48C24 and event-tag descriptions: retain vendor clock setup and ordered
  completion proof. This is a Savage4 register reference; SuperSavage status
  encoding follows the chip-specific upstream driver below.
- X.Org [xf86-video-savage 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `savage_driver.c:558–570` (`WaitIdleEmpty4`) and `savage_accel.c:910`
  (`SavageSetGBD_PM`). The [NetBSD upstream-source mirror](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)
  was also retrieved online. The required idle signature remains
  `(status & 00e1ffff) == 00e00000`; `07400000` is busy, not proof of loss.
- Linux v6.1 [Savage BCI](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c),
  lines 94–107 and 175–208, and [command dispatch](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_state.c),
  lines 802–869: timed polling, WAIT before event, and the existing six-word
  clear. Online retrieval failed; the pinned originals in the lead's
  read-only `build/downloads/f7-sources/linux-6.1-savage/` were read.
- [Mesa Savage state](https://chromium.googlesource.com/chromium/deps/mesa/+/6da96107e2467063c72e1ec5804f0618a6ce83d3/src/mesa/drivers/dri/savage/savagestate.c)
  was retrieved online. The existing state sequence and depth convention
  need no change for this transport failure.
- Owner-supplied `s3ssav.dll` 6.13.10.1290, locally disassembled at
  `16807–16821` and `344e8–34504`: the same inline clear command, destination,
  descriptor, color, position and size. No vendor code is imported.
- Windows 98 Resource Kit, read-only `wrkc26_5.htm`, “Setting Graphics
  Compatibility Options”: disable only incompatible acceleration features
  while preserving usable display functions; it specifies no Savage timeout.

Decision: derive the finite poll ceiling from the existing 20-ms limit and
5-us spacing, retaining both idle and the matching event and never yielding
inside the borrowed register sequence. Optional full-size/format failures
with a proven idle engine, restored registers and intact guards preserve
previous qualification. Unproven completion, dirty shared state and guard
damage still prohibit reuse; this work never resets or re-enables a lost
engine. Recorded status values and simulated delayed completion must be
covered by regressions, including failures on the old code.

## Verification

The new delayed-completion and restored optional-failure tests both fail
against the old production code. The fixes pass the shared transport,
backend, owner (variants 0–56 and 24 allocation failures), vendor sequence,
power/restoration and i686 checks: 16 production objects, 145 unique
external definitions, no renderer FP/SIMD and a passing UV ABI shape oracle.
No public ABI or SDK header changes are involved.

The complete full-size suite passes all three mode sizes and 20 cases.
Raster sample counts are 79360 (640x480), 124800 (800x600) and 200704
(1024x768). D24/S8, RGB565, background CPU/bus/budget handling and native
presentation also pass. The full shared-2D model, all 22 Savage family IDs
at 16/32 bpp, and 13 serial-inspector tests pass. Host commands run one at a
time at `nice -n 19`, with UBSan and no leak-detection override.

Exact commands, results and remaining physical checks are recorded in
`build/codex/fx-t26-3d-report.md`. Host timing models are not measurements of
the T23 and cannot establish physical full-size qualification.

## Lead review and engine-hang recovery (2026-11-06)

Review of the Codex change. The root cause stands. The img26 failure
record (BOOT1.LOG 333) shows `elapsed_us=1702` of engine time and status
`07400000`: FIFO bits 20:0 empty, so every word was consumed, and bits 21
and 23 clear, so the engine was still drawing. A 640x480x32 color clear
writes 1.2 MB. On this 64-bit SDR memory interface (an estimate, not a
measurement) that needs about 1.5 to 4 ms, so a wait that gave up after
about 1.3 ms of delay was too short. The 64x64 minimum clears (16 KB)
never reached that bound, and img25 never reached the engine at full size.
Hardware evidence that the clear finishes inside 20 ms is still open (see
the report).

The Codex change kept the minimum only when an optional failure was
*contained*. A genuine hang can never be contained: `fault()` quarantines
2D inside the packet, before the 3D classifier runs. The img26 outcome
therefore stayed reachable for any real hang:

- 3D was lost and the durable marker retained, so later boots skipped 3D
  (BOOT.LOG 602, `attempt retained`).
- 2D was lost for the boot. The fault was a 2D `idle_timeout`, so every
  recovery was refused (`recover ... reason=engine_fault`, BOOT1.LOG 896
  and 1349).

The lead decision of 2026-11-06 is implemented as follows.

1. **Reset at once.** A 3D packet or batch whose completion is unproven
   is reset (`savage2d.c:render3d_hang`). The caller still holds the
   presenter, and the reset runs before `fault()` gives up the leases.
   - The sequence is the CR66 bit-1 pulse, 10 ms set and 10 ms clear,
     from X.Org `savage_driver.c` 1987-1995 (SavagePreInit, "reset
     graphics engine to avoid memory corruption", local copy
     `build/downloads/savage/savage_driver.c`). The production
     `reset_engine()` and the stop path's `stop_reset()` already use it.
   - One fresh idle observation follows.
   - X.Org runs `SavageInitialize2DEngine` after every mode write
     (`SavageWriteMode`, 2496 and 2665). Re-initialising the 2D engine
     after a reset therefore follows the upstream model and the Windows 98
     one.
2. **Classify the fault as the 3D owner's.** The bounded recovery is then
   allowed (`savage2d_recoverable`, two per boot). It stops the engine
   (with a second CR66 reset when needed) and re-runs the production
   activation with its BCI self-test. A 2D wait that was pending before
   the 3D words is still an ordinary 2D fault: `savage2d_render3d_packet`
   now syncs first.
3. **Give back the job's MMIO registers before the MMIO enable goes.** A
   hook (`render3d_restore`) restores MM48C40 and MM48C24 with readback.
   This happens before `fault()` restores CR40, the MMIO enable that X.Org
   `SavageEnableMMIO` sets for Savage4 and later.
   - BCI state needs no packet. The re-activation rewrites MM8128 and the
     GBD, and the 2D driver never uses PBD/SBD (MM8170-MM817C); every 3D
     job saves and restores them itself.
   - Afterwards every guard page of the job's attachments is read back,
     outside engine ownership. A damaged guard escalates the fault to the
     ordinary loss and keeps the durable marker.
4. **Never revoke the minimum for an optional gate's hang.** When the
   reset proves idle and nothing is left changed (`reset_contained`):
   - the minimum stays qualified (`optional_hang`);
   - the remaining optional gates stop for this boot, and the gates
     admitted earlier stay in the layout cache;
   - claims and cache are released and the marker is cleared;
   - the probe reports `result=requalify reason=engine_hang_reset`;
   - after the 2D re-activation, the cached 50 ms check re-validates the
     minimum on the re-initialised engine before any admission.
   A hang in the minimum itself, with the reset proving idle, is a
   contained refusal for this boot.
5. **When the reset fails, disable 3D for this boot only.** 3D is lost and
   its resources are retained. The marker is still cleared: a detected
   hang is not a machine freeze, and only guard damage keeps it. The next
   boot qualifies again.
6. **Log one record.** `[3d] engine_hang gate= width= height= phase=
   status= reset=ok|failed reset_error= minimum=kept|refused|disabled
   scope=boot marker= recovery=render3d_fault` follows the probe result.

**Lockup fallback (lead decision, same day).** When both CR66 resets fail
(the immediate one and the recovery stop's `stop_reset`), the lockup is
confirmed. The CPU desktop draws again only when the hung job is proven to
have targeted offscreen 3D memory alone, as X.Org savage falls back to
software drawing after an engine lockup.
- **The proof.** `execute()` publishes the VRAM range of every attachment,
  guard pages and textures included (`render3d_first`/`render3d_end`). That
  range must be disjoint from the scanout `[offset, offset+pitch*height)`
  and from the cursor page. 2D completion was proven before submission, so
  no 2D command is queued.
- **Otherwise the rule is kept.** That covers an unknown range, `scanout()`
  jobs (never published), and an overlap.
- **2D stays off for the boot.** `savage2d_recoverable` refuses with
  `reason=lockup`.
- **One record:** `[accel] savage lockup cpu=software|blocked
  target=... scanout=... cursor=... status=... accel2d=off scope=boot`.
- **A later mode set** abandons the engine, because the CPU may draw beside
  it, and proceeds.

**The same class elsewhere.**
- `native.c:video_wait` (i810, i740) bounded 4096 *unpaced* polls in
  total, about 1 to 4 ms of register reads against a 20 ms deadline. The
  bound now counts only consecutive polls without clock progress, so a
  stopped clock still ends the wait.
- Savage `fifo_space`, `sweep_wait`, the initial wait, HiQV and tdfx pace
  their polls, so their bounds already reach their deadlines.
- UniChrome (65536), integrated SiS (100000) and Intel 830+ (100000
  against 50 ms) poll without pacing. Their bounds come within roughly a
  factor of two of their deadlines on a fast integrated bus. This is a
  follow-up, not changed here.

Regressions, each failing on the pre-review code:
- `savage3d_backend_test img26`, faults 20-22: an 8 ms clear, then a
  genuine hang ended by the reset and one the reset cannot end.
- `savage3d_owner_test` variants 57-58.
- `savage_accellost_test`, the img26 replay of the 2D recovery and the
  lockup fallback: a proven-offscreen job resumes CPU drawing, while an
  unknown range or a scanout overlap keeps the rule.
- `savage3d_transport_test`, the reset after a failed completion.
- `intel_legacy_video_test slow`.
