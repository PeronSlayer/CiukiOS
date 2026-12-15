# Original-disc NT diagnostics

Research and implementation decision, 2026-12-15. The local capture analysis,
exact verification commands and outstanding hardware evidence belong in
`build/codex/gtasd-report.md`; media and protection buffers are not copied here.

## Sources and interpretation

- [Macrovision product description](https://exatech.lu/wp-content/uploads/2017/services/safedisc.pdf),
  pp. 1–2: the on-disc signature, encrypted wrapper and anti-debug checks are
  separate parts of authentication. It does not specify this disc's sectors,
  retry count, timing threshold or a mandatory subchannel check.
- [Macrovision patent US20040071065A1](https://patents.google.com/patent/US20040071065A1/en):
  deliberately invalid error-detection data can carry a protected disc's
  signature. This is a description of a technique, not a sector map or an
  execution trace for a particular version.
- [Alexander Noe's original weak-sector experiments](https://www.alexander-noe.com/weaksectors/index-eng.html)
  distinguish SafeDisc 2 and 2.51 recording/readback behavior. They do not
  establish the cause of an already-successful cooked file read or a timing
  threshold for this executable. No reconstruction technique is implemented.
- [Microsoft MS07-067](https://learn.microsoft.com/en-us/security-updates/securitybulletins/2007/ms07-067):
  XP includes the SafeDisc driver. The existing CiukiOS interface models the
  later 4.3.86 driver, not arbitrary earlier secdrv binaries.
- [SafeDiscShim protocol source](https://raw.githubusercontent.com/RibShark/SafeDiscShim/main/src/secdrv_ioctl.cpp)
  and [the author's explanation](https://github.com/RibShark/SafeDiscShim/issues/18):
  the last driver's commands 3C/3D return debugger/IDT information constants;
  43 validates two input scalars and returns a zero extra word. Its success is
  not proof that the disc signature passed. These are reverse-engineered
  interface facts, not an XP execution oracle. No source code is copied.
- [Microsoft inquiry DDI](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_get_inquiry_data)
  requires an HBA handle. [ReactOS scsiport](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/port/scsiport/ioctl.c)
  rejects this request on a LUN. Keep the existing CD-handle refusal;
  [Wine 10.0](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/cdrom.c)
  is a comparison implementation, not authority to manufacture an adapter
  response on that handle.
- [Microsoft SPTI](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_pass_through)
  and the [SCSI](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/psdk/ntddscsi.h)
  / [CD-ROM](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/psdk/ntddcdrm.h)
  headers distinguish API completion, target status, sense and transfer size.
  A successful control request alone cannot establish successful sector data.
- [Microsoft classpnp sense interpretation](https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/storage/class/classpnp/src/class.c)
  treats medium error as terminal `STATUS_DEVICE_DATA_ERROR`;
  [CD-ROM sense policy](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/class/cdrom/sense.c)
  distinguishes retry limits by command and sense. These later sources do
  not establish one universal XP/ATAPI retry count or firmware recovery time.
  [ReactOS ATAPI](https://raw.githubusercontent.com/reactos/reactos/master/drivers/storage/ide/atapi/atapi.c)
  is also a modern implementation, not the XP binary.
- [Linux v6.12 sr.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/scsi/sr.c)
  and [libata EH](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-eh.c)
  explain the existing CiukiOS block-read/transport-recovery policy; they
  cannot establish XP equivalence. Successful elapsed time alone is not
  evidence of an OS retry.
- The owner's Windows 98 Resource Kit, `wrkc10_6.htm`, "VCACHE and CDFS
  Supplemental Cache", describes separate CDFS caching/read-ahead. This
  explains why a filesystem read need not issue one packet per sector. It
  is background for the existing cache, not documentation of XP secdrv.
- [ECMA-119, second edition](https://ecma-international.org/wp-content/uploads/ECMA-119_2nd_edition_december_1987.pdf),
  sections 6.4 and 9.1: file sections, extended attributes and interleaving
  determine the data blocks. A provider ID derived from a directory-record
  position cannot be used as the file's data LBA.
- [Microsoft HeapAlloc](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapalloc)
  defines NULL as allocation failure and says last error is not an extended
  error contract. An entry-only trace with a later last-error value cannot
  substitute for the actual returned pointer.

## Changes justified by the evidence gaps

1. Device operation timestamps currently use `w32_now()` (raw PIT ticks),
   while API trace timestamps use `w32_shared_ms(w32_now())`. Emit device
   `tick_ms` on the same converted clock and retain explicit `raw_tick` for
   joining older filesystem/storage logs. Do not change any clock API,
   deadline, retry policy or application-visible result.
2. Record `HeapAlloc`'s scalar arguments and actual result at its production
   return boundary, using the existing bounded trace ring. Preserve last
   error, do not inspect the allocated memory, and enable only for the
   existing secdrv observation scope. This distinguishes a failed allocation
   from a stale error without inventing a memory-limit fix.
3. Join slow/failed ISO file reads to their real attempted sector span using
   the original provider file ID, starting byte offset, byte counts, first
   and last attempted LBA, and block-step count. This observes the existing
   extent/interleave traversal and cache; it issues no extra media request.
   Endpoints are not a claim that interleaved or multi-extent files occupy
   every intervening sector. The sentinel LBA means no data block attempted.
   Slow packet records also carry their raw start/end ticks to join the
   provider interval without guessing from log-line order.

No protection decision, authentication result, drive payload, firmware
setting, memory limit or user ABI is changed. The original-disc launch
remains unqualified until the lead's next hardware trial. An actual XP
trace on the same drive/disc is needed for claims the sources cannot settle.

## Host evidence

The ntdevice, kernel32, diagnostics, protection trace, tester-log records,
optical large-medium and ATA host gates pass with the user-directed sandbox
exceptions: leak detection disabled, i386/H1 execution skipped. Strict i686
compilation, both SDK COFF targets, SDK ELF compilation, the prior prologue
gate and generated schema/API checks pass. Five regression cases fail on
the unchanged `4e11aaef3` production sources and pass on the patch; two
older controls continue to pass on that base.

The additional native-layout inventory has existing debt. After maintaining
the four edited diagnostic fingerprints, its 148 unclassified and 19 stale
findings exactly match the base; there is no added classification debt.
Exact commands, logs, unrestricted leak/H1 reruns and the next hardware
capture requirements are recorded in the local report. This evidence does
not establish a successful original-disc launch or its failure's root cause.

## Round 2: module lookup and mapped headers

The [Microsoft PE specification](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)
defines the DOS offset, NT signature, PE32 optional header, image/header sizes,
sections and directories. It does not specify the build-dependent values of
an unidentified XP DLL. [Wine 10.0 LdrGetDllHandle](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/loader.c)
and [ReactOS LdrGetDllHandle](https://raw.githubusercontent.com/reactos/reactos/master/dll/ntdll/ldr/ldrapi.c)
return the loaded image base without increasing its reference count.
[Microsoft's x86 calling convention](https://learn.microsoft.com/en-us/cpp/cpp/argument-passing-and-naming-conventions?view=msvc-170)
does not promise preserved ECX/EDX values. Source code from another compiler
or implementation cannot establish the registers left by an XP binary.

Repository inspection finds that `pe_copy_image` copies SizeOfHeaders bytes
and `w32_pe_protect` makes header pages readable. `LdrGetDllHandle` returns
the selected module's mapped image. The old captures record pointer arguments
but neither their strings nor lookup results. A repeated pointer-like size
alone does not establish a corrupt header, leaked register or private heap
layout dependency. Do not fabricate an XP header, alter allocation limits,
or force volatile registers to a guessed value.

Add protected-process lookup completion records with bounded basename,
original name pointer, returned handle, status and last error. Retain them
in the existing observation ring, including after return-gate exhaustion.
Read only standard PE header fields through checked kernel user access at
that boundary, with an explicit unreadable/invalid result. No code bytes,
allocation contents, disc data or protection buffers are collected. Host
tests compare mapped headers against their source images and the published
layout, including relocated and builtin-style mappings. This is format and
diagnostic evidence, not proof of equivalence to an unavailable XP binary.

[Microsoft's GetModuleHandleA contract](https://raw.githubusercontent.com/MicrosoftDocs/sdk-api/docs/sdk-api-src/content/libloaderapi/nf-libloaderapi-getmodulehandlea.md)
also specifies case-independent matching, NULL for the main image, failure
as NULL with last error, and exclusion of data-file loads. Tests retain the
existing lookup behavior; they do not pretend that different DLLs must have
XP's particular section sizes, export RVAs or preferred bases.

The kernel-backed host inspection also distinguishes the existing two
relocation paths. The uncached SDK path preserves the preferred ImageBase;
the image cache writes the relocated base there so the SDK does not apply
the delta twice (`sections.c`, `w32_image_section_relocate`). All other
header bytes stay identical, and the synthetic HIGHLOW target receives one
delta. This is the previously adopted cache convention, not a new change.
[Wine's mapping-side relocation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/virtual.c)
rewrites ImageBase for its dynamic-base mapping, while its ordinary loader
relocation leaves it intact. That source does not establish that every XP
collision relocation rewrites the field. The next lookup capture must
identify the module and its actual/header bases before attributing the
allocation argument to this distinction. Neither supplied capture does so.
