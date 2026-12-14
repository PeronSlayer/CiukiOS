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

Setup's page/progress records contain only state, counts and component masks.
First boot records the presented Finish prompt and successful durable completion. These are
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

## Wrong-CD planning regression (Round 2)

The real CD's manifest is valid, including its BOOT.CFG template digest.
Its physical `/System` directory has FAT attributes `0x16` (directory,
hidden, system). The production native namespace projects `C:/System` onto
`C:/CiukiOS/System`, whose attributes are `0x10`. Thus `prepare_record()`
compared the view's attributes to the physical anchor's and returned
`SETUP_ERR_SOURCE_MISMATCH`, errno 0, path `System`, before any target write.
The source bytes and manifest were unchanged; this was a metadata-view mismatch.

The [Microsoft FAT specification, section 6](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
defines those attribute bits on each physical directory entry.
[Microsoft's file attribute reference](https://learn.microsoft.com/en-us/windows/win32/fileio/file-attribute-constants)
likewise distinguishes directory, hidden and system metadata.
Neither specifies CiukiOS's namespace views: that distinction comes from
`native_namespace.c`, `native_activation.c` and the existing native-layout
Setup contract. Consequently only a layout-1 C-source directory at exactly
`System`, with manifest attributes `0x16` and observed attributes `0x10`,
admits the projected view. All other attribute/type/size checks still apply.
The manifest retains `0x16` for the fresh destination's physical boot anchor.
The raw, unprojected source spelling remains accepted by the host adapters.
No CD format, manifest hash, identity check or payload hash is weakened.

`host_libsetup_tests.sh --real-media ISO DISK_IMAGE` first verifies both
canonical build hashes and their common release identity, then mounts the
actual ISO and its embedded FAT partition read-only through the production
drivers. It compares each reopened 2 KiB manifest read with the ISO extent,
enables the real native namespace views, observes both attribute values,
and runs `setup_txn_prepare()` with default components and a blank 4 GiB
target. The source files are never copied. The regression fails at `System`
with the old attribute comparison and passes with the fix, with zero writes.
The synthetic native transaction also tests the view and rejects an unexpected
read-only attribute, while its completed destination keeps hidden/system bits.

Every libsetup transaction failure now writes one bounded serial record,
including preparation and nonretryable failures without callbacks:

```text
[console] [setup] error class=2 errno=0 phase=0 attempt=0 lba=0 count=0 retryable=0 path=System
```

`class` and `phase` are the frozen setup enum values; `errno` is positive
(or 0 for an integrity comparison), `attempt` retains the API's numbering
(transactions start at 0; restart requests start at 1). `lba`/`count` retain
disk details;
`retryable` describes the class. `path` is `-` when absent; whitespace,
non-ASCII/control bytes, quotes, backslashes and percent signs are encoded
as `%hh`, keeping the path in one token and preventing injected log lines.
The record is formatted before one console write, bypassing unbuffered
stdio's fragmented conversions. The generated collection schema and its
filter tests include this format. Collection retains the diagnostic fields
and scrubs paths with its existing privacy policy; raw serial retains the
original encoded path. No credentials enter the record.

The install runner forbids an anchored Setup `error` record during every
phase and variant, retaining the entire record in its failure reason. It
uses the acceptance runner's existing one-second diagnostic collection
grace, rather than a page wait timeout, and performs no further input or
HDD boot after the error. This is serial failure evidence; QMP
[input-send-event](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event)
still acknowledges input injection only.

## Raw verification error context (Round 3)

The [Microsoft FAT specification, section 6.7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
defines the mapping from a file's allocated cluster to its first data sector.
The host adapter's `s_cluster()` follows that mapping; `verify_record()` reads
those sectors through `disk_read_raw()`. The disk library knows the operation,
LBA and count, while only the transaction walker knows the file path. Previously
the walker attached that path after `disk_result()` had emitted the serial
record, leaving `path=read` in serial even though the last-error API named the
file. Pass the file context into `disk_result()` before `fail()` emits either
diagnostic. Calls without a single file retain the disk operation description.
Error classes, errno, LBA/count, retry behavior and publication ordering stay
unchanged.

The native transaction host regression injects EIO at the raw backend read of
the installed `System/VMM.ELF` cluster. It checks the complete serial record
against the last-error API (including file path and sector range), and verifies
that the incomplete-install MBR remains in place and configuration never runs.
This fault is a host diagnostic regression, not hardware sector qualification.
