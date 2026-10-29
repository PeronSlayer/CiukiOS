# Acceptance of the unattended self-test

Directive: `docs/directives/fx-acc-selftest.md`. This is host implementation
evidence; the lead supplies the canonical-image QEMU evidence.

## Research and decisions

- QEMU 9.2 [QAPI UI source](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/qapi/ui.json),
  `input-send-event`: reuse the acceptance runner's QMP key-down/key-up path
  for `t` at `SELECT_READY`, without a persistent boot configuration or fw_cfg
  test selector. The self-test generates its own run id; bind serial parsing
  to the disk report's run, rather than the host runner's run id.
- Microsoft [FAT specification, sections 3–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  reuse `win32_inventory.FatVolume` for BPB geometry, directory traversal and
  cluster-chain file reads. Export the stopped overlay's first partition
  through `Host.export_readonly`; retain only the small report file, without
  copying the disk or mounting it writable.
- QEMU [invocation, `-icount`](https://www.qemu.org/docs/master/system/invocation.html):
  guest instruction time is not host elapsed time or hardware timing. Record
  the self-test BEGIN/END arrival interval alongside its own SUMMARY `ms`
  and their ratio. There are no recorded QEMU self-test runs in the directive;
  2100 host seconds is an initial ceiling pending the lead's first run, not a
  measured TCG duration. The existing suite has 2160 seconds of budget left;
  this case leaves 60 seconds. No budget constant changes.
- Linux [ThinkPad ACPI documentation](https://raw.githubusercontent.com/torvalds/linux/v6.12/Documentation/admin-guide/laptops/thinkpad-acpi.rst):
  EC functionality belongs to the ThinkPad platform. The generic i440fx/std
  twin has no ThinkPad EC or Savage 3D engine. Permit only named per-check
  absence reasons for this profile, plus the explicitly empty optical drive
  and absent USB devices/controllers. Missing desktop, UART, ATA, configured
  NIC, AC97, trusted LOGON or backup response remains an acceptance failure.

The report parser remains the format authority. Acceptance additionally
requires the complete production check census, matching disk/serial run,
build, OS, totals and details, and successful final log writes. Both END and
the post-END `selftest.log` record are awaited before stopping the guest.
Self-test records and the DOS window's runtime DATA records are exempted from
the ordinary acceptance record ban, as qualified below.
An unexpected SKIP fails. A precisely matched FAIL can become PASS* only
with a `known_failures` entry naming its reason and directive; no deviations
are predeclared without QEMU evidence. Invalid/incomplete evidence cannot
be converted to PASS*.

## Round 2: DOS window runtime records (fx-acc-round2 part D)

Run `29674d44` on image
`7d71f0d5dd8c8e0ba8206e3719325eed2fa2d906042445171d6e581ab5f67394`
stopped at serial line 448: `probe=vm-window event=DATA group=admission`,
`admitted=1`, in self-test run `8defb872`. The retained `result.json` quotes
that entire serial line; its `SELFTEST.LOG` ends with `RUNNING dos.window`.
The original serial capture is no longer present in that run directory.

This is an expected runtime record, not a selected f3 probe. The
[self-test design](../design/self-test.md), sections 2 and 3, requires the
desktop to open `/Programs/dosbox` through its normal Programs-menu path.
`selftest_dos_window` requests that launch; `dosvm_client.c` `window_probe`
returns `vm-window` without a test selector; `dosvm.c` `game_create` emits
admission whenever `rec_active()` is true. The self-test controller selected
its own run and emitted BEGIN, so that guard is true. The same ordinary VM
also produces guest, stop, cleanup and verbose diagnostic DATA records
(`dosvm_bios.c`, `dosvm_perf.inc`, `core/output.c` `rec_diag`). Allowing only
admission would stop the run again later.

Primary-source checks before changing the predicate:

- Microsoft Windows 98 Resource Kit, chapter 25, `wrkc25_1.htm`, "Improved
  memory management" and "MS-DOS-based Applications" (owner's read-only
  `build/rskt`): DOS applications use separate VMs and may run in windows.
  This is the Windows 98 VMM model; the VM launch is expected product work.
- [VESA VBE Core Functions 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  pages 19, 40 and 45: mode 101h, AX=4F02h mode setting and AX=4F04h state
  save/restore; and [SeaBIOS `handle_1000`](https://github.com/coreboot/seabios/blob/master/vgasrc/vgabios.c),
  the legacy INT 10h mode-set dispatcher. These are the primary sources
  named by the self-test design for the existing FSTEST display stimulus;
  that stimulus runs inside the requested DOS VM.

Decision: in self-test acceptance only, exempt the framed
`probe=vm-window event=DATA group=<lowercase identifier> ` runtime form.
Keep the normal-boot record ban, unrelated probe names, vm-window control
events (BEGIN/END/ARM/ERROR), malformed envelopes, explicit case forbids and
panic rules intact. The disk/serial self-test reports, check census, final
write and profile verdict rules remain authoritative; a runtime DATA record
cannot substitute for a self-test result or excuse a failed check.

## Lead validation still required

Run `scripts/test/acceptance.sh --case acc-selftest` on the canonical image.
Use `acceptance.selftest.timing` in result.json to calibrate the ceiling from
this case's records. If 2100 seconds is insufficient, report the budget
conflict to the lead; do not raise the suite budget. Any newly observed
QEMU deviation needs its directive before adding a PASS* mapping.
