# First-boot entropy and installation identity

## Research and diagnosis

The supplied `build/codex/layout1-boot-serial.log` records a boot jitter
health alarm in the memory stage (line 42), an unseeded but healthy pool
(44), and ACCOUNT's `entropy-sid error=-11` (281). Interrupt timing seeds
the pool at `initialised_ms=12208`, with `irq_bits=256` (344). The same
capture subsequently authenticates uid 1000 and creates session 1
(459–460). Thus this capture proves delayed successful provisioning,
not permanent loss of the machine identity. It does not measure other CPUs.

The implementation agrees: `acct_boot_identity` requests 12 bytes from
`getentropy`; it persists `bootstrap.sid` and `machine.sid` before publishing
accounts. `acct_server_open` retains its service lease and retries EAGAIN
every two seconds, without a deadline. A second 16-byte entropy request
supplies the ready-image blank-password salt. Durable identity recovery
reuses the same SID instead of drawing another one.

Primary sources checked:

* [Microsoft security identifiers](https://learn.microsoft.com/en-us/windows/win32/secauthz/security-identifiers):
  SIDs identify trustees and must not be reassigned to another account.
  [Sysprep](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/sysprep--generalize--a-windows-installation)
  removes the computer SID before deployment. These describe Windows NT
  security/deployment, not Windows 98 local-account internals. The local
  Windows 98 Resource Kit `wrkc09_5.htm` (CryptoAPI section) confirms that
  Windows 98 includes CryptoAPI; it does not specify a local machine-SID
  generation algorithm. No Windows 98 implementation claim follows from it.
* [Microsoft CryptGenRandom remarks](https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-cryptgenrandom):
  hardware/input timing and system state diversify a shared seed. This is
  guidance for inputs, not evidence that clocks or device identifiers alone
  supply cryptographic entropy.
* [Linux v6.12 random.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/char/random.c):
  `wait_for_random_bytes` waits for readiness; `add_device_randomness` mixes
  device/RTC data without credit. Interrupt input is conditioned separately
  from the readiness estimate. Ciuki's existing rate is one bit per 64 IRQ
  edges, capped at 128 edges per drain: 16,384 edges for a 256-bit seed.
* [jitterentropy v3.7.0 manual](https://raw.githubusercontent.com/smuellerDD/jitterentropy-library/v3.7.0/doc/jitterentropy.3):
  unsuccessful initialization forbids using collector output; recovery
  requires a fresh collector and higher oversampling. Slow/virtual timing
  is allowed to fail these tests. The alarm and rejected 512 KiB recovery
  allocation are diagnostic evidence, not permission to bypass a health test.

## Startup dependency

The jitter collector previously required `desktop_ready` for every retry.
First logon requires provisioned accounts, which require entropy. Therefore
that gate prevents jitter helping the first logon precisely when boot jitter
failed. IRQ timing is independent and broke the dependency in this capture.

The collector now retries after its existing one-second minimum even without
a desktop if the pool is unseeded. A seeded pool still waits for the desktop
before background retries. It remains P_IDLE, with existing turn boundaries,
5 s active-collection/131,072-round attempt limits, four-attempt maximum and
backoff. IRQ credit and normal `getentropy` readiness are unchanged.

IRQ timing remains the credited fallback when jitter fails. At the nominal
1 kHz PIT rate, uninterrupted drains need about 16.4 seconds to seed from
PIT alone; this is a conditional estimate, not a guaranteed wall deadline
if the drain task cannot run. No finite deterministic fallback can guarantee
different IDs for exact clones receiving identical state and timing. Such a
guarantee needs an independent per-install input. Host variation tests alone
cannot prove physical entropy or global uniqueness.

## Bounded bootstrap material

The directive's fallback is scoped to public installation identity and the
ready image's empty-password salt. A new ACCOUNT-only mode of syscall 91
returns 28 bytes (12 SID, 16 salt), bound to the requested nonzero volume.
It prefers the existing strong generator. Calls are nonblocking: EAGAIN
before a five-second deadline measured from the first request, then a
labelled uniqueness fallback if strong output is still unavailable. ACCOUNT
keeps its two-second retry cadence, so the entropy wait ends by the first
scheduled retry at/after that deadline (normally six seconds).

Fallback hashes a copy of the pool conditioner, pending IRQ words/count/mask,
the calibrated boot timing, current TSC, monotonic and wall clocks, boot
handoff and volume, with a separate domain. Missing/failed clocks contribute
zero, never uninitialized bytes. These are diversity inputs, not newly
credited bits. A bounded nonzero correction is applied if the 96-bit SID
is all zero. The result is cached for this volume for this boot; a different
volume is refused. Durable SID intent remains authoritative across reboots.
The log reports strong/fallback and elapsed wait, never the material.

This mode checks the sealed ACCOUNT role and SYSTEM/session-0 credentials;
it is not an SDK random API. Flags-zero getentropy, password changes, account
creation and all cryptographic consumers retain their existing behavior.
The private ACCOUNT adapter uses this mode only in `acct_boot_identity` and
the ready-image empty verifier. Test adapters without this callback retain
their fault-injected entropy behavior. No disk format or provisioning state
is added. Exact deterministic clones remain a stated uniqueness limitation;
fallback is not presented as a 256-bit cryptographic seed.

## Host evidence

The kernel production-flags compile, relocatable link and FPU/SIMD audit pass
for fifteen translation units. The four changed ACCOUNT translation units
also compile with the i686 SDK production flags. The ABI section reaches
`PASS (4382 target/native contract checks)`; the two new constants have
independent literal values in `tests/host/abi_layout_test.c`. API reference
regeneration and the 112-command devctl uniqueness check pass.

The new kernel fixture reaches its success markers for the first-seed retry,
strong preference, five-second fallback, role/credential/shape/volume checks,
unchanged caller buffers on refusal, stable cached identity, input variation,
failed clocks/sources and ordinary getentropy remaining EAGAIN. The new
provisioning fixture reaches CONSUMED at its six-second retry, reopens the
same durable SID and refuses a real password change without strong entropy.
The existing ready and Setup promotion fixtures recover all 133 power cuts
each. ACCOUNT adapter and ready-image LOGON fixtures reach their success
markers (3,238 and 64,682 checks respectively); the FAT/OWNER first-boot retry
cases also reach their reboot-clean markers.

These sanitized commands **do not exit successfully in this sandbox**:
LeakSanitizer fails at thread inspection with its ptrace/ptrace_scope fatal
diagnostic after the functional success markers. Leak detection was retained.
They must be rerun by the lead in an environment that supports LSan before
integration can claim green host gates. The exact commands and exit results
are in `build/codex/fx-entropysid-report.md`. No image or guest validation was
run for this change; the supplied serial capture predates it.
