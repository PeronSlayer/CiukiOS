# fx-glacc: hardware OpenGL refused on the Savage after the boot-73 panic (upd12s)

Directive: `docs/directives/fx-glacc.md` (integration head b7ce04d66 = upd12s), extended by the lead on
2026-11-24 with an SSH command for the acceleration retry and the Windows 98 Automatic Skip Driver
policy for DM8.
Code:
- `src/kernel/drivers/video/attempt.c`: the DM8 registry's Automatic Skip Driver (ASD) step, the
  record, and the panic parser.
- `src/kernel/include/ciuki/display_driver.h`
- `src/kernel/drivers/fbdev.c`: the worker name is now shared.
- `apps/terminal/admin_system.c`, `admin_system.h`, `admin_system_native.c` and `po/it.po`: the
  `CIUKI-ACCEL` command.
- Round 2 (section 7): `src/kernel/include/ciuki/bootstat.h` and `src/kernel/core/bootstat.c`
  (the display class's ASD goes to DM8), `src/kernel/include/ciuki/hangdiag.h`,
  `src/kernel/core/hangdiag_model.c` and `hangdiag.c` (the breadcrumb's provenance), `attempt.c`
  (the record's phase).

Host tests:
- `tests/host/display_attempt_asd_test.c`, run by `tests/host/test_display_driver_model.py`
  `test_attempt_automatic_skip_driver`.
- `tests/host/display_asd_boot_test.c`, run by `test_display_class_one_asd_policy` (round 2).
- `tests/host/bootstat_test.c` and `tests/host/hangdiag_test.c` (`scripts/test/host_kernel_tests.sh`;
  round 2 cases).
- `tests/host/desktop/terminal_system_test.c` (`test_terminal_system.py`).

## 1. Evidence (T23 trial logs, private, read-only)

- **upd12s, boot 76** (`legacy/local/physical/upd12s/boot-000076-...log`):
  - line 550: `[accel] attempt retained driver=s3savage pci=5333:8c2e
    file=C:/CiukiOS/System/Settings/accel-s3savage-5333-8c2e.cfg`.
  - No `[accel] savage probe` or `[accel] summary` record follows. The Savage 2D engine never
    starts, so its 3D owner never registers a render3d service.
  - Quake III (pid 29) then logs `[gl] path=mmx-sse1 phase=select reason=target_unqualified`
    (line 2077) and `[gl] mesa phase=open result=refused error=-13` (line 2084). There are no
    `[3d] second` records.
- **upd12r, boot 74** (the same code that ran Quake III at 30.5 fps in boot 73):
  - line 525 is already `[accel] attempt retained`.
  - The previous boot was `stopped after a fatal error during the desktop`.
  - `[bootstat] bound ... previous_failed=1 failures=1 blamed=0x1` blames the display class.
  - Worms' DirectDraw caps window logs `[gl] path=mmx-sse1 ... reason=target_unqualified`
    (`boot-000074-starcraft.log`:2932).
  - All of this happened before upd12s was installed (boot 75 applied it).
- **Boot 73's black box**, replayed in boot 74 (`[prevboot] [blackbox]`, lines 245-276):
  1. Half-Life's 640x480x16 lease.
  2. `[accel] savage phase=marker_write us=394708` and `attempt persisted`.
  3. The Savage 2D activation for that mode, ending with `[accel] savage ready us=1018193`.
  4. Then directly
     `CIUKI_TEST ... probe=panic event=PANIC vector=none reason=sync:_blocking_operation_outside_thread_context`.

  No `marker_clear` follows. The panic is the one fx-hlpanic fixed: Half-Life's `wglCreateContext`
  asked for the render3d admission inside an `irq_save` section, while the display marker worker
  held the fbdev presenter kmutex for this activation.

## 2. Cause

No change merged between upd12r (710c8242e) and upd12s (b7ce04d66) makes the QUERY answer
"unqualified".

- `target_unqualified` (`sdk/win32/opengl32/backend.c` `probe`) needs a definitive zero-feature
  answer.
- fx-hlpanic's tag (`admission_tagged`, `admission_marks` in `core/render3d_transport.c`) can only
  turn a zero-feature answer into EBUSY, which opengl32 records as `qualification_busy`. It never
  produces `target_unqualified`.
- The DRM OPEN's `-EACCES` is `direct_control`/the worker without a service
  (`if (!service || ...) e=-EACCES`). That is the state after the 2D activation was refused.

The refusal is DM8's first-failure rule:
- The keyed marker begun for Half-Life's mode change never reached its CLEAR, because another task
  panicked.
- `display_attempt_prepare` therefore reported the attempt as retained on every later boot, the
  update included, until an explicit retry. Nobody gave one.
- The Control Panel retry existed. There was no command-line or SSH equivalent.

The same boot-74 records show the system's ASD class step (bootstat) counting the same event as the
display class's first failure out of two.

## 3. Sources and decision

- **Windows 98 Resource Kit**, chapter 27 (owner's copy, `build/rskt/wrkc27_2.htm`, "Using
  Automatic Skip Driver Agent"):
  > Automatic Skip Driver (ASD) Agent is used to detect and automatically disable device drivers
  > or operations that fail during startup. Disabled items can be viewed and re-enabled by running
  > the Automatic Skip Driver Agent ... After two failed attempts to load, ASD disables the device
  > driver or stops the operation that caused system startup to fail.

  Among the monitored operations are "Starting a device", "Setting a graphics device power state"
  and "Posting a video BIOS".

  `wrkc27_3.htm`:
  > If Windows 98 stops responding when enumerating the same device on subsequent startups, ASD
  > will automatically disable the device.
- **CiukiOS**:
  - `docs/design/display-driver-model.md` DM8 (the durable keyed attempt marker and the user
    retry, lead decision 2026-10-23).
  - `docs/design/startup-recovery.md` section 2.1 (the boot-status ASD classes,
    `BOOTSTAT_SKIP_AFTER` 2, `blamed`).
  - `docs/validation/fx-hlpanic.md` section 4 (panic records: `group=context task=... if=...
    crit=...`, `group=stack`, then PANIC; written to the black box with interrupts off).
- **Decision.** The lead chose this on 2026-11-24 after reading the cause above:
  - DM8 follows ASD: a driver is disabled only after two failed attempts.
  - A marker left by a panic unrelated to the driver's own step does not count. It is cleared at
    the next boot and recorded.
  - The retry is reachable from the command prompt and SSH (owner rule: every OS function from the
    SSH terminal).

## 4. Implementation

Round 2 (section 7) replaces three rules below: the record has a phase and the history ends only
after a CLEAR, the hangdiag condition needs a breadcrumb, and the display class is no longer
counted by the boot-status agent. The text below is round 1, with those points marked.

**Kernel** (`attempt.c`, `display_attempt_prepare`, worker context, before the DM8 status). Once
per boot, at the first activation of the bound key:
- A nonempty blocking attempt file is a leftover when this boot did not begin it (`open_paths`).
  Declared 3D-only files are excluded.
- The key's record is `accel-<id>-<vvvv>-<dddd>-asd.cfg` in the SETTINGS folder, written in fixed
  width as `failures=NN\nexempt=N\nboot=NNNNNNNNNN\n`. As an `accel*.cfg` name it is a sealed boot
  input (`security_policy.c` `boot_input`). Its last part is not a PCI id, so it is never read as
  a keyed marker. The record is written before any file is re-armed.
- With failures below 2, the leftovers are truncated and the activation runs:
  `[accel] attempt rearmed driver=... failures=N limit=2 blamed=B task=T cleared=C`.
- At 2 they stay and the engine record says `attempt_retained`:
  `[accel] attempt disabled ... failures=2 limit=2`. The driver stays disabled until a user retry,
  which now also clears the record.
- A boot whose first activation finds no leftover clears the record:
  `[accel] attempt history cleared`. (Round 2: only when the record is "activated".)
- A failure later in the same boot stays retained until the next boot. There is no re-arm within a
  boot.
- **Unrelated panic.** This is allowed once per run of failures: the exemption stays used until
  the record is cleared, so a misattributed panic costs at most one more attempt. The leftover is
  cleared without a count (`[accel] attempt cleared ... reason=unrelated_panic task=...`) when all
  of these hold:
  - the boot-status record blamed the display class: an activation was in progress when the boot
    failed, so the leftover is that boot's;
  - hangdiag reports the previous end as a fatal error (when it has a breadcrumb; round 2: a
    VALID report without a TCO_WDSTATUS breadcrumb is an unknown end);
  - the black-box replay's last record is a PANIC, and its `group=context` record names a task
    whose kernel stack is not the attempt's own.

  The stack counts as the attempt's own when:
  - the task is the display marker worker (`DISPLAY_ATTEMPT_WORKER` "display-marker"), which runs
    BEGIN, the driver's start and CLEAR;
  - it is the boot stack;
  - the context is interrupt-like: IF clear with no `irq_save` section open, because the driver's
    ISR can run on any task's stack.
- **Fallbacks.**
  - Without a boot-status record (boots 0), the first-failure rule stays and nothing is written.
    The same holds for a fixture without the module, through a weak link.
  - A read-only system volume keeps DM8's status only.
  - A malformed record counts as one failure with its exemption used.
- **Why not the panic's code addresses.** The kernel has no symbol table at run time: the panic
  records are for offline `addr2line`. The kernel stack the walk read (the task) is the boundary
  the kernel can tell at boot.

**Terminal.** `CIUKI-ACCEL` runs in cmd, so it is available in the Terminal window and over SSH;
ciuki-shell does not own the name.
- `CIUKI-ACCEL [STATUS]`:
  - the device list's "2D accelerator" record (call DEVICES, any process): driver, PCI identity,
    state, readiness and the engine reason;
  - each DM8 key of the SETTINGS folder: marker nonempty, empty or absent, the record's failures,
    exempt and boot, and a state of `retained`, `open`, `disabled`, `rearmed` or `clear`;
  - the shared legacy `accel.cfg`;
  - one translated summary line.
- `CIUKI-ACCEL RETRY` (administrators) writes exactly Control Panel's request,
  `driver=<id>\npci=<vvvv>:<dddd>\n` (`apps/control/accel_retry.h`), through the SYSTEM setting
  service (call 99 ACCEL_RETRY). EPERM gives "Only administrators can retry acceleration."
  (status 126). `CIUKI-ACCEL /?` is the help. The Italian catalogue is complete: 11 entries,
  appended.

## 5. Verification

See `build/codex/fx-glacc-report.md` for the exact commands and exit codes. Summary:
- `display_attempt_asd_test.c` passes on the new registry. It fails on the b7ce04d66 registry at
  the boot-74 step with `retained`, the trial's behaviour.
- These suites pass: display driver model (17), accellost (3), Mesa Savage with the DRM framework,
  Mesa WGL, Savage qualification (14), Savage owner, Savage shadow, hardware check (8), libgl (6,
  one environmental skip), fbdev and fbdev windowed, terminal system (with CIUKI-ACCEL), the l10n
  marking/catalogs and the kernel boot statics.
- render3d: 39 of 40 tests pass, including fx-hlpanic's `test_admission_atomic_context`.
  `test_fullsize` passed 51 fault variants before the 60-minute limit stopped the run; the rest of
  its sweep did not run.
- `attempt.c` and `fbdev.c` compile with the `scripts/build_kernel.py` flags. The terminal files
  compile with `ciuki-cc` and a 4 KiB frame limit.

## 6. On the trial machine

The T23 still holds the boot-73 marker. With this change:
- The first boot logs `[accel] attempt rearmed driver=s3savage pci=5333:8c2e failures=1 limit=2
  blamed=0 task=- cleared=1`. The previous boot ended in order, so the leftover counts once.
- Then `[accel] savage probe ...` and `[accel] summary accelerated=1`.
- Quake III selects `[gl] path=render3d ... reason=qualified` and logs `[3d] second` records.

Without a new package, Control Panel > Display > "Retry after restart" (administrators) and a
restart give the same result today. On a package with this change, `CIUKI-ACCEL STATUS` over SSH
shows the key's state, and `CIUKI-ACCEL RETRY` requests the retry.

## 7. Round 2: design-conformance review (2026-11-24)

The lead's Codex review of round 1 (`build/codex/review-glacc-1.md`) found three defects. Each
now has a host test that fails on the round-1 code (integration 8185e68b7) and passes here; the
commands and exit codes are in `build/codex/fx-glacc-report.md`.

### 7.1 One Automatic Skip Driver policy for the display class (P1)

**Defect.** `bootstat_blame` counted the display class like any other: two blamed starts set its
skip bit, and `display_accel_disabled` ("startup_choice") then stopped `fbdev_accel_schedule`
before `display_attempt_prepare`. The administrator's retry was never read, and the bit stayed
until System Configuration's Enable. The class counter also disabled acceleration while DM8's
unrelated-panic exemption still allowed an attempt.

**Sources.** Windows 98 Resource Kit chapter 27 (`wrkc27_2.htm`, "Using Automatic Skip Driver
Agent"): ASD "tracks device load failures by identifying the specific device(s) that failed to
enumerate", and "After two failed attempts to load, ASD disables the device driver"; "Disabled items
can be viewed and re-enabled by running the Automatic Skip Driver Agent". `wrkc27_3.htm`: "If
Windows 98 stops responding when enumerating the same device on subsequent startups, ASD will
automatically disable the device." The Windows 98 unit is the device, and one record per device
gives one count and one re-enable.

**Decision.** DM8's per-key record (driver and PCI identity) is the display class's only ASD
count.
- `bootstat.h` `BOOTSTAT_KEYED_CLASSES` (the display bit): `bootstat_blame` still blames such a
  class, because DM8's attribution reads `blamed`. It never counts or skips it.
- `bootstat_bind` hands an older kernel's display skip and count to the device record
  (`bootstat_hand_over`). The bit leaves sector 9. It is also cleared from this start's flags,
  unless selective startup (`disabled`) or Step-by-step may have set the same bit: the flags
  cannot tell the loader's copy of `skipped` from a Step-by-step "N". The log is
  `[asd] class=display handed to its device record skipped=1 this_start=0|1 boot=N`. DM8 then
  counts the key's leftover once.
- The retry needs no new path. It is read by `display_attempt_prepare` at the first start whose
  gate is open. Deliberate exclusions keep it pending: safe mode, `accel=0`, Step-by-step,
  selective startup, the performance setting and the hardware profile.
- The class's blame window is wider than the keyed marker: from `fbdev_accel_schedule` to the
  storage writer's turn after the marker worker's CLEAR. The gap before BEGIN runs the kernel's
  own VFS steps, not the driver, so the keyed marker is the more exact evidence.

**Tests.** `display_asd_boot_test.c` runs whole starts on the loader model, the production
`bootstat.c`, the registry's `display_accel_disabled` and DM8. On round 1 each scenario fails:
- `retry`: start 4 after the retry is gated with `startup_choice`, sector 9 has `skipped=0x1` and
  `fail_count[display]=2`.
- `exemption`: start 3, DM8's exemption attempt, is gated.
- `deliberate`: the disabled start is gated instead of retained.
- `legacy`: the old skip is never handed over.

The sound class is still skipped at its second failure, on both versions. `bootstat_test.c`
`test_keyed_display_class` covers the agent alone.

### 7.2 Crash consistency of the record (P2)

**Defect.** Round 1 wrote `failures=1` and then truncated the leftovers. A cut between the two
writes made the next boot count the same leftover again, which disabled the driver after one
failure. A cut after the truncation and before the fresh BEGIN made the next boot see no leftover
and clear the count and the exemption, without any successful start.

**Decision.** The record gains `phase=N` and stays fixed width:
`failures=NN\nexempt=N\nboot=NNNNNNNNNN\nphase=N\n`, 45 bytes.

| Phase | Meaning | Next evaluation without a leftover | With a leftover |
| --- | --- | --- | --- |
| 0 held | count final at the limit, leftovers kept | history kept | disabled (no write) |
| 1 counted | the count is durable, the counted leftovers are being truncated | finishes: armed, no count | truncates them, armed, no count (`attempt rearm resumed`) |
| 2 armed | truncated, the next BEGIN is a new attempt | BEGIN pending: history kept (`attempt history kept`) | counts |
| 3 activated | a CLEAR of the key ended an attempt since | the run ends (`attempt history cleared`) | counts (round 1's consecutive boots) |

- **Write order** below the limit: counted, truncate the leftovers, armed. At the limit: held.
- **CLEAR.** The record turns "activated" after the marker is clear (`[accel] attempt activated
  record=... error=E`). It is watched only when this boot's evaluation left an armed or held
  record, so a CLEAR without a record does no extra I/O. A failed write keeps the record as it
  was: history kept, as after a cut.
- **Same boot.** The evaluation counts as done for a boot only once it completed. After a storage
  error the activation fails closed (no BEGIN) and the next activation repeats the evaluation, so
  no attempt begins while the record is still "counted".
- **Round-1 records** (no phase) are read as armed. A malformed record or an unknown phase counts
  as one failure with the exemption used.
- **"Distinguish a pending BEGIN from a successful CLEAR".** Phase 2 against phase 3.

**Tests** (`display_attempt_asd_test.c`, the DM8 fixture's committed/cache VFS where a cut loses
the cache):
- `count_cut`: the review's cut, after the durable count and before the truncation. Round 1 fails:
  `failures=2 retained=1`.
- `pending_begin`: the boot ends between the re-arm and the BEGIN. Round 1 fails: the record is
  gone.
- `cuts_first_count`, 24 cut points: exactly one count every time.
- `cuts_clear`, 9 cut points: marker kept means a second failure, marker clear means history kept,
  activated means the run ends.
- `cuts_limit`, 13 cut points: always failures=2, held, retained.
- `cuts_resume`, 23 cut points: never a second count or a second exemption.
- `same_boot`: after each of the 24 failed evaluations the next activation completes the
  evaluation before any BEGIN.
- `storage_states`: round-1 records, held without a leftover, read-only, malformed, no boot
  record.

The 3D owners' markers and the legacy shared marker keep round 1's behaviour.

### 7.3 Unknown ends do not veto the panic attribution (P2)

**Defect.** Round 1 trusted `CIUKI_HANG_VALID`. Production `hangdiag_report` sets VALID for every
classified boot. Without a breadcrumb in TCO_WDSTATUS (no ICH TCO, or a power loss: RSMRST#),
`hd_prev_classify` gives event `none` from the log, or `lockup`/`stall` from any such record,
including a "recovered" one. Round 1 then vetoed the exemption although the replay's final PANIC
was the boot's end.

**Sources.** `core/hangdiag.c` `hangdiag_panic` stores `HD_EVENT_FATAL` in the breadcrumb at every
panic, and `hd_prev_classify` takes the event from the breadcrumb when one decodes. Otherwise it
comes from the log flags `hd_prev_parse` sets for any `[hangdiag] hard-lockup` or `soft-lockup`
line. ICH3-M datasheet 290716-001 section 9.9 (cited by `hangdiag.h`): TCO_WDSTATUS is in the
resume well. It survives PCIRST# but not RSMRST#.

**Decision.**
- `struct hd_prev` gains `crumb`, true when phase and event come from the breadcrumb. The kernel
  accessor is `hangdiag_previous`; no ABI change.
- The veto applies only when a breadcrumb exists and its event is not fatal (none, stall, lockup,
  graphics engine). Otherwise the end is unknown and the replay decides.
- The panic parser's conditions are unchanged: the last record is a PANIC, the context is another
  task, not the worker, the boot stack or an interrupt.

**Tests.**
- `display_attempt_asd_test.c` `breadcrumb`, 10 cases through the production
  `hd_prev_parse`/`hd_prev_classify`. Round 1 fails on the first: no breadcrumb, replay only,
  `failures=1 exempt=0`.
- `hangdiag_test.c`: `crumb` for the breadcrumb, RSMRST#, no-TCO and recovered-lockup cases, and
  `hangdiag_previous` after the T23 watchdog reset.

### 7.4 What the T23 will log

On the trial machine, nothing changes from section 6 except two records:
- The first boot's re-arm logs `[accel] attempt rearmed ... cleared=1`, then the CLEAR logs
  `[accel] attempt activated record=C:/CiukiOS/System/Settings/accel-s3savage-5333-8c2e-asd.cfg
  failures=1 exempt=0 error=0`.
- The next clean boot logs `[accel] attempt history cleared`.

If an upd12s+round-1 image had already recorded a display class skip on that machine,
`[asd] class=display handed to its device record` appears once at the first start.
