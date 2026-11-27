# Linear DOS buffer boundary and fault coverage

The follow-up directive requests archive-independent upper-bound, A20 and
native partial-transfer regressions in the file API and H57 host tests.

## Sources and decision

Research checked the primary [FreeDOS K2043 DosRWSft implementation](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/dosfns.c)
which forwards the caller buffer through the SDA DTA, and
[FreeDOS rwblock](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/fatfs.c)
which advances normalized pointers and returns transferred counts.
[RBIL 1108h](https://fd.lod.bz/rbil/interrup/network/2f1108.html) and
[1109h](https://fd.lod.bz/rbil/interrup/network/2f1109.html) describe the
redirector's count and updated SFT on success; [AH=3Fh](https://fd.lod.bz/rbil/interrup/dos_kernel/213f.html)
permits short reads and advances the position on success.
The read-only Windows 98 Resource Kit `wrkc29_2.htm`, “Redirectors and
Installable File System Manager”, confirms that IFS Manager controls file
transfers. These tests concern the CiukiDOS Windows 98 style session, not NTVDM.

Repository comparison: `dos_unified_ifs.c:do_rw` already handles a partial
media/disk-full write, but returns an error after a read's earlier successful
chunk without publishing the count or SFT position. The new test reproduces
this with a real first 4096-byte VFS/FAT read and an injected second native
call failure. Decision: publish the completed read prefix as a short success;
return the native error if no read bytes were transferred. Preserve the
existing write admission/deadline error and retry policy. No new panic path,
ABI change, SDK change or vendored library is needed.

The valid DOS linear interval ends at 0x10FFEF inclusive. FFFF:FFF0 with
16 bytes is valid, with 17 bytes invalid. Both directions are checked before
native I/O, with position, size and buffer preservation on refusal.
A20 changes the HMA mapping, not that interval: production `dosvm_set_a20`
aliases 16 HMA pages to low memory while disabled. The same ROM/HMA source
crossing 1 MiB is written to a file with A20 on/off. A file read into that
crossing is forbidden by the ROM prefix's write protection. Actual production
mapping/copy tests cover this distinction without weakening permissions.

The fault seam wraps native VFS calls only in host test binaries; earlier
chunks still use production VFS/FAT. Read faults use EACCES (DOS 5), write
faults ENOSPC (DOS 39). First-call failures transfer zero; second-call failures
return 4096 bytes. This does not broaden write retry or cancellation semantics.

Exact commands, outcomes and environmental limitations are recorded in
`build/codex/fx-d2adv2-report.md`. No QEMU or hardware evidence is claimed.
