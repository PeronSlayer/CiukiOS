# Borland RTM 1.1 DPMI initialization

Research checked on 2026-10-30 for directive `fx-dpmi16`.

The host CPU replay with the pinned FreeDOS 1.3 reference guest reproduces
Jazz's loader error 0025 using the production CiukiOS DPMI host. RTM enters
16-bit protected mode successfully and calls 0306h, 0305h, descriptor and
memory services, then 0400h. The failing check is its protected-mode
INT 2Fh/168Ah query for `MS-DOS`: AL remains 8Ah. Its fallback INT 2Fh/1600h
also leaves AL zero, so RTM terminates through INT 21h/4Ch. This explains an
initialization error without any refused INT 31h call, consistent with the
lead's refusal-only log containing no `[dpmi] fail` records.

Primary references and implementation decisions:

- [DPMI Committee 0.9 specification, sections 5.1, 5.2, 7 and 12](https://www.phatcode.net/res/262/files/dpmi09.html):
  keep discovery AX=0, BX=1, CL=CPU family (6 on the Pentium III profile),
  DX=005Ah, SI=0 and the existing entry address. Keep AX bit 0 clear for a
  16-bit client, initial CS/DS/SS limits 64 KiB, ES as the PSP selector,
  FS/GS zero, and CPU-mode answers unchanged. These paths already succeed
  in RTM's host replay. CL=6 is the later CPU family, not a 16-bit-host flag.
- [DPMI Committee 1.0 specification, INT 2Fh/168Ah and compatibility notes](https://docs.pcjs.org/specs/dpmi/1991_03_12-DPMI_Spec_v10.pdf):
  vendor discovery is a protected-mode operation using DS:(E)SI; match a
  case-sensitive, null-terminated name. Success returns AL=0 and ES:(E)DI;
  failure leaves AL=8Ah. A client calls the returned entry with CALL FAR.
  This discovery operation is used by 0.9 clients too; it does not require
  advertising DPMI 1.0. Validate the complete string against the client's
  selector limit and mapped memory; never reflect selector pointers to DOS.
- [Microsoft MS-DOS API Extensions for DPMI Hosts 0.04, sections 2, 3 and 6](https://docs.pcjs.org/specs/dpmi/1991_03_11-MSDOS_DPMI_EXTENSIONS.pdf):
  implement the documented `MS-DOS` discovery and a host-owned far entry.
  Function 0000h returns this implementation's extension version 1.0;
  0100h (LDT access) may fail and does so with CF set, as do unknown entry
  functions. Do not expose the kernel's LDT. DOS/BIOS translation already
  belongs to the host. This is a compatibility interface, not a claim to
  run Microsoft Windows or its VxDs. Keep unrelated vendor names and the
  existing INT 31h/0A00h refusal unchanged.
- [Microsoft KB Q121962, archived Microsoft article](https://helparchive.huntertur.net/document/106868):
  Windows 98 supplies DPMI 0.9 and applications use its existing host.
  Microsoft's extension specification describes the detection protocol
  RTM uses. No Windows 98 runtime measurement was made here; the exact
  Windows 98 extension version and its CPU-family return remain lead
  validation items, not measured parity claims.

The read-only Windows 98 Resource Kit extraction was searched for DPMI;
it supplies no register-level description of this interface. The Committee
and Microsoft specifications above govern those details. This is the
Windows 9x VMM DOS-session interface, not Windows NT NTVDM.

The supplied fork artifacts differ from this checkout's pinned DOS sources.
A fresh host DOS-fixture build is blocked by the sandbox (`wmake`: Bad
system call). The reference guest is therefore used for diagnostic RTM
replay and the independent instruction probe; it does not qualify the
unified guest or an OS image. Host verification and outstanding integration
checks are recorded in `build/codex/fx-dpmi16-report.md`.

After the fix the reference-guest replay passes the vendor check and continues
into exception-handler installation, memory allocation and DOS calls. It
does not reach a successful game verdict. The later trace includes reflected
protected-mode INT 21h pointer services and character output with real-mode
DS/ES zero. `dpmi_to_real_int()` currently clears the real-mode frame and
copies only general registers; its return path restores the saved protected
segment registers. This leaves MS-DOS extension pointer translation as a
separate compatibility gap to audit with the lead. Neither the new discovery
probe nor removal of error 0025 establishes complete MS-DOS API support or
Jazz acceptance. No Windows identity response was added to bypass this check.
