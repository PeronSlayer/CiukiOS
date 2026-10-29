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
Only self-test records are exempted from the ordinary acceptance record ban.
An unexpected SKIP fails. A precisely matched FAIL can become PASS* only
with a `known_failures` entry naming its reason and directive; no deviations
are predeclared without QEMU evidence. Invalid/incomplete evidence cannot
be converted to PASS*.

## Lead validation still required

Run `scripts/test/acceptance.sh --case acc-selftest` on the canonical image.
Use `acceptance.selftest.timing` in result.json to calibrate the ceiling from
this case's records. If 2100 seconds is insufficient, report the budget
conflict to the lead; do not raise the suite budget. Any newly observed
QEMU deviation needs its directive before adding a PASS* mapping.
