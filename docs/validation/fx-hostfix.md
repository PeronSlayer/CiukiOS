# Host filesystem integration fixtures

Research and implementation decisions for `fx-hostfix`:

- [GCC common attributes, constructor and weak](https://gcc.gnu.org/onlinedocs/gcc/Common-Attributes.html):
  a constructor runs before `main`; weak references permit an optional
  definition. The existing `tests/host/boot_buffers_fixture.h` uses these
  mechanisms to call the linked production reservation hooks. Reuse this
  fixture for storage consumers that missed the fx-bootmap2 migration;
  do not restore static kernel buffers or allocate lazily in storage APIs.
  Commit `41d7d04e3` changed `storage_get()` from the address of static
  storage to the pointer published by `storage_reserve()`. Hosted backing
  uses zeroed `calloc` through `ciuki/kpages.h`.
- [Clang constructor/destructor attributes](https://clang.llvm.org/docs/AttributeReference.html#constructor-destructor)
  document the same initialization-before-main behavior for the compiler
  used by these host suites. Reservation failures must still fail the
  fixture, and existing allocation/accounting assertions remain enabled.
- [GNU Binutils nm](https://sourceware.org/binutils/docs/binutils/nm.html)
  distinguishes defined and undefined external symbols. The throughput
  fixture compiles `ata_test.c`, which gained calls to `ata_amd_oracle()`
  in commit `153b07613`; its link must include the existing oracle and
  its compatibility include directory, as the kernel host runner does.
  Check the oracle's existing `ciuki_amd_oracle_*` names with `nm` when
  restoring that dependency; no upstream code needs to be vendored.
- Commit `8fc880a0b` assigned syscall 106 to `CIUKI_SYS_DRIVER_CONTROL`.
  The H13 unknown-selector array predates that assignment. Replace the
  served value with an unassigned value while preserving the number of
  probes and their exact refusal assertions. Keep the source-derived
  census that rejects probes of assigned selectors.
- Keep the filesystem runner's 320,000,000-byte logical and allocated
  artifact limits. Disposable host executables and the DMA fixture object
  need no lifetime beyond their final successful invocation. Reclaim
  those outputs at their last consumer, preserving failure artifacts when
  an invocation fails. Do not exclude file classes from the budget census
  or increase its limit.

The directive names no external primary-source document. Its named
repository history (fx-bootmap2/fx-bootmap3) and the current production
initialization sequence are the authority for which hooks a host entry
must call. No Windows runtime, filesystem format, memory limit, or public
ABI change is intended. Detailed causes and verification results are in
`build/codex/hostfix-report.md`.

Verification completed: the full filesystem suite passes all 92 groups
with ASan/UBSan and the authorized sandbox LSan exception. The unchanged
artifact gate measures 228,568,189 logical bytes and 160,817,152 allocated
bytes, below both 320,000,000-byte limits. The affected bootmap2/ATA, USB
storage, EHCI and SYSTEM-services kernel host sections pass as well.
The report records the exact commands, diagnostic results, symbol audit
and the lead's LSan reruns outside the sandbox. No QEMU or hardware
qualification is inferred from this host evidence.
