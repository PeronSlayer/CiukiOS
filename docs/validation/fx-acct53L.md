# ACCOUNT management transient refusals (fx-acct53L)

## Research and implementation decision

The directive names no external specification. Primary references checked:

* [Linux v6.12 random.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/char/random.c)
  separates generator readiness and interruptible waiting. Keep ordinary
  password salts on strong entropy; a readiness refusal is retriable.
* [Microsoft CryptGenRandom](https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-cryptgenrandom)
  describes cryptographic salt generation and system/input timing as seed
  inputs. It does not justify using the public bootstrap fallback for passwords.
  The local Windows 98 Resource Kit `wrkc09_5.htm`, CryptoAPI section,
  confirms CryptoAPI availability, not NT-style local account internals.
* [QEMU QCOW2 format](https://www.qemu.org/docs/master/interop/qcow2.html)
  specifies the big-endian header and L1/L2 cluster lookup used to inspect the
  retained overlay read-only, without starting an emulator or copying an image.

The binding service rules are `user-security-contract.md` sections 3.5 and
4.1: retain an exact batch after reservation, never reuse generations/uids,
keep admitted result receipts PENDING until resolved, and distinguish temporary
writer/validation pressure from actual I/O failure.

The supplied serial capture reaches successful barriers after salt generation.
The matching overlay has accounts.db generation 2, an allocation watermark of
generation 3/next uid 1002, and the complete four-profile staging manifest for
generation 3. There is no accounts.db.txn or generation-3 OWNER receipt. The
last committed OWNER snapshot has generation 1/transaction high 1, one receipt,
no candidate and no active transaction. Thus the failure is at OWNER RESERVE,
before durable admission, not entropy, profile staging or ACCOUNT intent writes.
The exact internal guard or transport phase was not logged by that image; do
not claim that a particular concurrent writer was observed. OWNER tree hashing
can refuse EAGAIN when the volume mutation sequence changes; the RPC can also
return EAGAIN after its send-queue wait expires. The new diagnostics distinguish
server status refusals from transport failures and identify the management
sub-step. Fault injection covers this boundary and retained-batch retries.

The evidence image's deployed ACCOUNT ELF has `acct_sys_entropy` and no
`acct_sys_bootstrap_material` symbol. Its manifest revision predates
`fx-entropysid`; the build was dirty, so the deployed ELF is the stronger
evidence. Its 100 startup retries at 100 ms are the old unbounded entropy
readiness loop, consistent with initialization at 12161 ms. The current
five-second bootstrap fallback is nonblocking and can still initially return
EAGAIN, but this capture does not test it.

Management retries use the existing worker timer, keeping the retained caller,
candidate, successful salt/KDF, exact sealed intent and result receipt. A
transient refusal does not publish a terminal audit/result or close the database.
Actual I/O/corruption errors retain the existing fail-closed recovery behavior.
No public ABI, disk format or entropy policy changes are required.

## Qualification

The new native fixture covers 80 management refusals across create, rename,
delete, password and type changes; three revocations around entropy,
RESERVE and COMMIT; and a hard I/O error after an interrupted intent write.
It checks the timer, exact candidate/batch, one uid/generation, unchanged
successful salt/KDF, durable result replay, clean reopen and secret wiping.
RPC fixtures distinguish a server EAGAIN reply, exhausted send queue and timeout.
The existing real FAT32 native CREATE fixture also completes with 546 writer
preemptions and 32 concurrent log writes.

Sanitized process exits are **not green** in this sandbox: LeakSanitizer
cannot inspect threads under its ptrace restrictions. Leak detection was kept
enabled. Functional success markers do not substitute for a successful gate.
Host results and exact commands are recorded in
`build/codex/fx-acct53L-report.md`. The lead must rebuild the canonical image
and rerun `acc-accounts`; this implementer runs no emulator or image build.
