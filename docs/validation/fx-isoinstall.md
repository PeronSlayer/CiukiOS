# Real CD installation runner

This is the host implementation contract for `f9-setup-install`. Host tests
do not qualify an ISO; the lead must run the suite on the canonical build.

Research and implementation comparison:

- [QMP input-send-event](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event)
  acknowledges injection, not application consumption. Use the existing
  acceptance step engine, with anchored production page records and a settle
  before input. Password input uses QMP's existing private logging support.
- [QEMU disk images](https://www.qemu.org/docs/master/system/images.html)
  describes sparse qcow2 disks. Create blank qcow2 targets under the run
  directory; retain the same target across cold launches, never copy an image.
  A second writable blank disk is checked over its entire logical address
  space after every launch, using the existing zero-map/SHA-256 verifier.
- [QEMU fw_cfg](https://www.qemu.org/docs/master/specs/fw_cfg.html) describes
  runtime selection. As in `f9-setup-real`, these are ordinary boots without
  a test request: the probe boot path bypasses the production supervisor.
  The suite chooses behavior at runtime; it adds no build variant or probe.
- [QMP run state commands](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-stop)
  distinguish pausing from resetting. Interrupt by stopping and killing the
  owned guest during a positive, incomplete copy progress record, then
  relaunch from CD. This models guest termination, not device power loss.
- [Microsoft FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
  defines the partition BPB and directory chains. Reuse the runner's read-only
  FAT reader and native layout resolver, after verified teardown, to examine
  SETUP.STATE, BOOT.CFG, the profile file and settings. Compare MBR code to the
  production NASM sources through the existing libdisk assembler helper.

Setup's page/progress records contain only state, counts and component masks;
no account names, passwords or source paths are added. First boot records
the presented Finish prompt and successful durable completion. These are
production diagnostics, not test-only behavior.

The three cases cover a normal installation, a second writable blank disk,
and interruption followed by a fresh complete installation. A successful
installation has three cold launches: CD installation, HDD first boot, HDD
persistence check. The interrupted case has an extra initial CD launch.
HDD launches omit the optical device and use boot order C. Both HDD launches
authenticate the installed user; first boot finishes the installation wizard,
then writes a profile file and a personal setting through Terminal. Shutdown
is requested through the production command, before independent disk checks.
The existing quiescence consumer protocol covers these offline disk reads;
the deliberate interruption skips it. The cut also requires the durable
`phase=format` marker, so delayed serial copy progress cannot qualify a cut
after copy verification or configuration. Before NATIVE.LAY is published,
the native SETUP.STATE is read at the same fallback path Setup discovers.

The report in `build/codex/isoinstall-report.md` records exact host checks,
lead commands, expected markers, duration budgets and outstanding guest evidence.
