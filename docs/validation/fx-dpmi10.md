# fx-dpmi10: vendor discovery and DPMI 1.0 page probes

Research checked on 2026-11-04. This concerns Windows 9x VMM DOS sessions,
not Windows NT NTVDM. No Windows runtime parity measurement is claimed.

Primary sources and decisions:

- The [DPMI Committee 1.0 specification](https://docs.pcjs.org/specs/dpmi/1991_03_12-DPMI_Spec_v10.pdf),
  function 0A00h, defines a case-sensitive ASCIIZ vendor lookup through
  DS:(E)SI, returning ES:(E)DI for a far call, or CF set/AX=8001h when
  the extension is absent. Reuse the existing checked `MS-DOS` lookup
  for 0A00h and 168Ah; preserve their different result conventions.
  Functions 0506h/0507h operate on 0504h allocations; these belong to
  DPMI 1.0. Keep their unsupported result under this 0.9 host, before
  dereferencing ES:EDX or interpreting ESI. Do not apply these services
  to the unrelated 0501h block-handle format.
- Microsoft's [MS-DOS API Extensions for DPMI Hosts 0.04](https://docs.pcjs.org/specs/dpmi/1991_03_11-MSDOS_DPMI_EXTENSIONS.pdf),
  sections 2 and 3, defines `MS-DOS` discovery and the far entry already
  implemented here. Keep its existing version and optional LDT refusal.
  The 0A00h alias adds no new vendor API and exposes no LDT or VxD entry.
- [Microsoft KB Q121962](https://helparchive.huntertur.net/document/106868)
  (archived Microsoft text, explicitly including Windows 95 and 98)
  specifies DPMI 0.9 plus coprocessor services. Thus Win9x compatibility
  does not require page-attribute support. A 0.9 version is not a general
  prohibition on extensions; this implementation deliberately retains
  the existing 0504h–050Bh refusal contract.
- [Intel SDM, Volume 3A](https://cdrdv2-public.intel.com/874249/253668-090-sdm-vol-3a.pdf),
  sections 6.11–6.12, describes the actual page/segment write protections.
  Reporting successful read-only or commit changes without enforcing them
  would be incorrect. No PTE, TLB, pin, memory quota, IF or lock change is
  needed for these probes.
- The read-only Windows 98 Resource Kit, `build/rskt/wrkc26_9.htm`,
  “Tracking Performance with System Monitor”, describes locked memory
  and page-fault performance accounting, not these INT 31h results.
  Hardware drivers in `third_party/drivers/` and the owner's driver pack
  do not define this software ABI; no device programming is changed.

This extends the earlier fx-dpmi16 decision to leave 0A00h unimplemented:
the already supported Microsoft extension is now discoverable through both
standard lookup mechanisms. Unknown vendors still fail. Diagnostic checks
distinguish `vendor:not_found` and `version:0.9` from an unimplemented opcode.

## Hardware-log audit

The complete img18 BOOT.LOG has four `check=unsupported` DPMI refusals:

| Function | Lines | VM generations | Interpretation |
| --- | --- | --- | --- |
| 0A00h | 3063, 9968 | 28931 (Duke), 85183 (Warcraft II) | Optional vendor discovery, AX=8001h. |
| 0506h | 3072, 9972 | 28931, 85183 | Optional DPMI 1.0 page-attribute probe, AX=8001h. |

There are no other logged unsupported functions, including 0507h. The
0001h refusal at line 11489 is `selector:dos`, not an unsupported service.
Rate-limited logs alone cannot prove the total call count.

Static examination of the local, unmodified Duke shareware executable
(1,178,963 bytes; SHA-256
`6e6f5159f21e795302221622df8be89325ede968c099126d5421dbec589ab3be`)
shows that its 16-bit DOS/4GW startup calls 0A00h at file offset 8CBFh and
immediately overwrites AX with 0305h, without testing CF or using ES:DI.
The 0506h wrapper at 2C6CBh converts CF to a Boolean, restores ESI/ES and
returns; 0507h shares that wrapper. At 2B83Fh its caller tests the Boolean:
failure branches to 2B8B7h, fills the requested range with CCF0CCF0h through
the REP STOSD helper at 2C6FCh, and returns success at 2B8E8h. It does not
call 0507h after that refusal. On success, the other branch queries groups
of at most 16 pages and clears their committed bit with 0507h. Thus refusal
selects an explicit memory-fill fallback, not a fatal initialization path;
its cost depends on the range and frequency, neither measured by this log.

The bound segment layout was decoded using the upstream Open Watcom
[DOS/16M format declarations](https://raw.githubusercontent.com/open-watcom/open-watcom-v2/master/bld/watcom/h/exe16m.h)
and the local JWlink `load16m.c` writer. No title bytes are added to source.
These startup probes alone do not establish a sustained performance defect.

Host verification and exact lead-only QEMU/hardware follow-up commands are
recorded in `build/codex/fx-dpmi10-report.md`. No image was built or run here.
