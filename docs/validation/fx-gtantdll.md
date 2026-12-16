# ntdll export compatibility investigation

Research checked on 2026-12-16 before implementation. Directive:
`docs/directives/fx-gtantdll.md`.

The private boot capture establishes a successful ntdll module-handle lookup
followed by an oversized allocation. No procedure lookup is recorded between
them. API entry records cannot observe direct loads from an image, and the
oversized allocation's code window is absent. Neither temporal proximity nor
the different image base proves which ntdll property produced the size.

The register tuple is ordered EAX, EBX, ECX, EDX, ESI, EDI, EBP, ESP,
EFLAGS (the producer and `fx-gtaheap.md` agree). It therefore places the
heap handle in EDX and the requested size in EBX/ECX/ESI. The directive's
prose swaps EBX and EDX. Also, `0x6f8756d0` is 1,871,140,560 bytes. Neither
correction identifies the instruction that produced it.

## Sources and decision

- [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#the-edata-section-image-only):
  export names are sorted lexically; name ordinals are unbiased EAT indices;
  addresses are RVAs, with forwarders identified by the export directory's
  range. The tables need not be contiguous. These contracts do not prescribe
  XP ntdll's particular export RVA, image size, address or function bodies.
- [LLVM 23.1.5 COFF export writer](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.5/lld/COFF/DLL.cpp):
  the linker emits the directory and parallel export tables and sorts names.
  CiukiOS uses lld-link rather than a handwritten export-table builder.
  The local tool reports LLD 23.1.5, matching the configured major 23;
  its export-directory chunk does not request four-byte alignment.
- [Microsoft GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress):
  name lookup is case sensitive, ordinals occupy the low word, and success
  returns the exported address. Missing symbols return NULL with last error.
- [Wine 10.0 loader](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/loader.c)
  and [ReactOS loader](https://github.com/reactos/reactos/blob/master/dll/ntdll/ldr/ldrutils.c):
  named/ordinal lookup uses PE tables under loader serialization. Neither is
  an execution oracle for Microsoft's XP SP2/SP3 binary.
- [ReactOS syscall generator](https://github.com/reactos/reactos/blob/master/sdk/include/asm/syscalls.inc)
  and [ntdll specification](https://github.com/reactos/reactos/blob/master/dll/ntdll/def/ntdll.spec):
  the i386 NT syscall form and Nt/Zw aliasing differ from CiukiOS's C service
  wrappers. This is a candidate dependency only; no such lookup or read is
  established by this capture. Adding guessed XP stubs would not be a fix.
- [Chappell's XP export history](https://www.geoffchappell.com/studies/windows/win32/ntdll/history/names51.htm)
  independently dates the three Ki*SystemCall exports to XP SP2 on x86.
  CiukiOS does not currently export them; their absence alone does not
  establish that this program looks them up or reads their bodies.
- [Macrovision's SafeDisc description](https://exatech.lu/wp-content/uploads/2017/services/safedisc.pdf):
  describes the signature, wrapper and anti-hacking mechanisms without
  specifying an ntdll field, export or allocation-size operand.
- [Microsoft DLL best practices](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices):
  DLL initialization runs with the loader lock. Added observations must use
  the existing resident, preallocated, drop-and-count path throughout.

The Wine bug pages 10273/27349 and the original SafeDisc FAQ were attempted
but inaccessible (bot challenge/unavailable page). They supply no new
verified claim here. Earlier repository research remains in
`docs/validation/fx-safedisc.md`; it is not evidence that this failure has
the same cause as another title's prologue check.
Wine's indexed [0.9.59 announcement](https://www.winehq.org/announce/0.9.59)
and [1.5.0 release record](https://list.winehq.org/hyperkitty/list/wine-releases%40list.winehq.org/message/M27M7ZVEH22GVHLUUG2RZZ5242TXYDDM/)
do identify earlier SafeDisc export/prologue compatibility problems. They
do not document this allocation operand. The read-only Windows 98 Resource
Kit, `wrkc25_1.htm:22–24`, discusses 32-bit heaps, not NT ntdll's layout;
its System VM description at lines 29–30 must not be used as an XP oracle.

Decision: retain the actual image, placement, exports, allocator and API
answers until an observed operand establishes a discrepancy. Add bounded
procedure-lookup completions (module basename, sanitized export name or
ordinal, result, status, last error and caller address). Capture from the
loader's private name copy; never inspect application buffers again or
dump image/function/heap bytes. Keep them in the existing lookup tail,
whose shared `module_dropped` counter includes cold and overwritten records.
Host checks audit the actual linked ntdll export tables and compare direct
PE lookup with the production loader. This establishes format and lookup
consistency, not binary equivalence to XP or a successful game launch.

## Host evidence

All 146 exports of the linked ntdll have sorted names and valid parallel
ordinal/EAT entries; direct PE, named and ordinal lookup agree. The HEAD
reconstruction also passes with an unaligned export directory (RVA 4f525,
versus the capture's 4f519); it is not asserted to be the exact trial DLL.
Both new observation regressions fail against HEAD's production sources.
The final 14 protection/diagnostic/collector checks and strict canonical
i686 compilation pass. Ordinal symbols include their decimal value so the
existing collector preserves them; its policy is unchanged.

H0 loader, shim, heap and optical gates pass. Broad kernel32/kernel-loader
and NT-device runs expose unavailable i386 execution/LeakSanitizer, two
unqualified upper-cache prerequisites and an unchanged GDI lock fixture
compile failure. They are not reported as full-suite passes. Exact commands,
results, exceptions and unrestricted reruns are in the local
`build/codex/gtantdll-report.md`. No causal behavior correction or original-disc
launch has been qualified.

Direct image reads remain invisible to these API completions. A further
lead-directed observation of read addresses, or an XP comparison trace of
the same requests, may still be necessary. Do not infer a root cause from
an absence of procedure-lookup records when drops are nonzero.
