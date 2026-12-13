# Setup CD source access and answer-file classification

Research checked 2026-12-13 for `fx-setupcd`, against `c25b8dfd2`.

The plan's section 8 searches `D:\SETUP.INF` before the first FAT USB
volume; `SETUPINF.TXT` is a sample, not unattended input. A missing file
keeps interactive mode. A source-media failure cannot select unattended
mode. A present but unreadable answer file stops with `read_error`.

Primary sources checked:

- [El Torito 1.0, sections 2–3](https://www.ardent-tool.com/storage/specscdrom.pdf)
  and [SeaBIOS 1.16.3, `cdemu_read` and `cdrom_boot`](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/cdrom.c):
  boot-image sector translation and the ISO filesystem are distinct views of
  the same optical medium. Keep the existing cdview and ISO driver.
- [ECMA-119, fourth edition, sections 6.5 and 9.1](https://www.ecma-international.org/wp-content/uploads/ECMA-119_4th_edition_june_2019.pdf):
  ISO directory entries identify the files on the source medium; directory
  enumeration is separate from opening and reading a file. Test both.
- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  retain read-only source mounts and the native image's physical directory
  entries. No filesystem layout, mount letters or source permissions change.
- [OpenBSD's primary `open(2)` documentation](https://man.openbsd.org/open.2)
  and [newlib's system-call and reentrancy documentation](https://sourceware.org/newlib/libc.html#Syscalls):
  a failed open returns `-1` and supplies an errno; `ENOENT` can mean a
  missing ancestor. Keep the negative errno, verify the volume root before
  accepting absence, and require a successful stat to classify another
  failure as an existing unreadable answer file.
- The owner's read-only Windows 98 Resource Kit, chapter 10,
  `wrkc10_1.htm` (filesystem interfaces), `wrkc10_5.htm` (disk management),
  `wrkc10_6.htm` (driver layering), and chapter 4 `wrkc04_1.htm` (automated
  Setup). Files were consulted in place; no book text is redistributed.
  CiukiOS's own section 8 controls its answer search and format.

The supervisor prepares Setup with SYSTEM credentials, no user session,
and `CIUKI_SECURITY_ROLE_SETUP`; the separate setup capability controls disk
mutation. `owner_system_boot` does not attach installed-user policy in Setup
mode. Native `/mnt` and `/dev` paths bypass system-layout substitution, and
`/mnt/d` selects the ISO mount. The new host test uses these production
resolvers, native file descriptions, security predicates, Setup storage
identification, cdview and ISO9660 with both layout 0 and layout 1 source
fixtures. It checks absent input as `-ENOENT`, reads the sample, license
index, manifest, C: licenses and payload, and refuses a D: write.

The confirmed application defect is that the former answer loader treated
most read errors as proof of an unattended file and treated `ENODEV`/`ENXIO`
as absence. The regression fails on the original production sources with an
unreadable CD and a valid USB answer file. The loader now records each
lookup, verifies absence/presence through the private native stat hook,
and preserves source-media failures as `source_read`. Startup never selects
answers over a failed license/catalogue/release check. License/source and
native optical open records preserve errno without file contents; the log
schema and collection filter cover them. The diagnostic license path,
startup comment and QEMU case identifier have explicit reference entries
in the layout inventory; they introduce no placement rule. Directory enumeration now retains
its error instead of returning a successful partial license list.

Other application read callers were audited: the license index and text
viewer propagate read errors; rescue loading caches the error with zero
usable bytes; optional `.own` and sharing identity reads grant no provenance
on failure. Native installed-state discovery falls back to the physical
layout only on `ENOENT`; failure does not alter its occupied-partition
inventory. These do not infer unattended input from a failed read.

The exact errno in the lead's `aa23fd4ec` serial capture is **not present in
that capture**. The accessible installed-checkout ISO identifies itself as
`c18eff9cbd6d3c520cd7670ad729020e760943ad` and has no native-layout marker;
it is not evidence for the reported build. Its native host opens succeed
and the absent answer returns `-2`, as do the current synthetic layout-0
and layout-1 media. No kernel mount/permission change is justified by that
evidence. The new `source_open`, `source` and `answers` records must be
captured on the current canonical ISO before the original access failure
can be declared fixed.

`tests/suites/f9-cd-smoke.json` adds
`setup-cd-real-qemu-desktop-2002`: the canonical Setup ISO, a blank 4 GiB
disk, normal `N` boot and no test request, successful source/answer records,
interactive supported mode, no stopped status and the Welcome page replacing
the boot splash. Existing placeholder cases stay as historical definitions.
The suite still declares the pre-existing missing `setup-cd` runner adapter;
the lead must execute this definition through its CD harness and record the
image SHA-256, serial and screen evidence. This change does not claim a
QEMU result. Exact host results and outside-sandbox reruns are in
`build/codex/setupcd-report.md`.
