# First-boot OWNER RESERVE timeout and permanent give-up (fx-ownertimeout)

## Evidence

QEMU acceptance case `acc-dos-quake`, fresh image of the package build
(one of nine fresh boots; the other eight reached the desktop). Serial
sequence of the failing boot:

- `[accounts] first-boot step=entropy-sid error=-11` (retried, as designed);
- three `OWNER refused op=10 ... result=-2` (BINDING of uids not yet bound:
  normal on a fresh store);
- `[owner] store open volume=... fresh=1` (the first RESERVE opened the
  store, `owner_system.c` `owner_system_dispatch`);
- `[accounts] OWNER timeout op=7 phase=reply request_bytes=544
  received_bytes=0 elapsed_ms=5023`;
- `[accounts] first-boot step=reserve error=-110`;
- `[accounts] open; no published database`;
- `[logon] screen unavailable`, and nothing else for 15 minutes.

## Causal chain (line numbers of 1f76f6180)

1. The ACCOUNT client of the kernel OWNER waits at most 5 s for any reply:
   `apps/accounts/owner_kernel.c:37` `RPC_TIMEOUT_MS 5000`, deadline at
   `:77`, `-ETIMEDOUT` at `:96`, the timeout line at `:122-127`.
2. The kernel side has no such bound once it has admitted the request:
   `src/kernel/proc/channel.c:1035-1043` `channel_security_timeout`
   revokes an exchange only while it is unadmitted or while its reply is
   being drained. PID 1 serves one OWNER exchange per maintenance turn
   (`src/kernel/fs/owner_service.c`) and works on it until it replies.
3. The first RESERVE opens the fresh store (`owner_system.c:618`) and runs
   `reserve_batch` (`owner.c:154-191`), which hashes every staged profile
   tree twice: `owner.c:166` before and `:185` after sealing the namespace
   lease (`owner_manifest_validate`, `owner_wire.c:89-119`, `io.tree`).
   Each digest is up to four passes since fx-ownerlivelock
   (`owner_vfs.c` `owner_vfs_tree_digest`: one optimistic pass, three under
   the drive's writer turn, which first waits for the running writer).
   Under TCG one pass took 0.7-3.5 s in the earlier evidence; with the
   boot writing on C: the RESERVE exceeded 5 s. The kernel completed it
   (durable RESERVED receipt); the client had already given up.
4. `acct_owner_call` (`apps/accounts/owner.c:147`) returned `-ETIMEDOUT`
   through `acct_store_commit` (`store.c:497`), `acct_store_bootstrap`
   (`store.c:519`), `acct_service_bootstrap` (`service.c:145`) and
   `acct_firstboot_promote` (`firstboot.c:167`).
5. `acct_server_open` retried only `-EAGAIN` (`server.c:162`, and `:178`
   for an open failure). `-ETIMEDOUT` fell through to `:170-172`:
   `opened=1`, "open; no published database". From then on
   `acct_server_open` returns at `:135` (`if (s->opened) return 1;`):
   provisioning was never attempted again in that boot. The logon lists
   accounts every few seconds and shows "unavailable" while no list
   succeeds (`apps/logon/coordinator.c:1096`).

The same class covered other paths: an open failure with any transient
result other than `EAGAIN` (an ORPHANS query timing out, `EBUSY`) waited the
30 s `ACCT_SERVER_OPEN_RETRY_MS`; a management CREATE whose RESERVE, PREPARE
or COMMIT reply was lost faulted the database (`service.c`
`commit_mutation`), closed the service for recovery and answered the user
with `ETIMEDOUT`, although the identical request was safe to repeat.

## Sources

- Contract `docs/design/user-security-contract.md` 3.5: OWNER batch
  operations are idempotent per transaction and digest, and durable STATUS
  resolves a reply lost after admission. Verified in the kernel:
  `owner.c` `owner_call` finds the existing receipt for the same transaction
  (digest compared) and `transition` answers RESERVE/STATUS with the
  receipt state, PREPARE/COMMIT/ABORT idempotently.
- First-boot recovery after an abandoned reservation (sec-user-02 H08,
  sec-sysvc): `store.c` `acct_store_recover` aborts the orphan through
  OWNER ORPHANS (`owner_system.c` `OWNER_RECOVER_ORPHANS` -> `owner_recover`)
  and bootstraps at the next generation; the kernel admits the retired uid
  again only while every receipt is ABORTED (`owner.c` `first_boot_retry`).
- Linux `read_seqbegin_or_lock` (already the model of fx-ownerlivelock):
  the exclusive retry is bounded, so the kernel work per request is bounded.
- Windows 98/NT service practice for a lost RPC reply is a retry of an
  idempotent request, never a permanent "unavailable" state; the logon
  keeps polling (`apps/logon/coordinator.c` `list_reply`).

## Decisions

1. **RPC deadline per operation** (`owner_kernel.c` `rpc_timeout_ms`).
   Queries keep 5 s. Batch operations 1..7, ORPHANS (it runs
   `owner_recover`, which hashes) and SNAPSHOT wait up to 60 s
   (`OWNER_WORK_TIMEOUT_MS`). The long bound only matters after admission:
   an exchange PID 1 never admits is revoked by the kernel at 5 s, and every
   receive of the client runs that check, so the waits are sliced at 250 ms
   (`RPC_WAIT_SLICE_MS`) and a revoked link ends the call with `ESRCH` at
   about 5 s. 60 s covers two digests of four passes at the slowest
   measured TCG pass (28 s) plus the writer-turn waits; the kernel side was
   not changed (shortening the writer-turn hold would only make a refusal
   more likely, and the passes are already bounded).
2. **A lost OWNER exchange is EAGAIN** (`owner.c` `acct_owner_call`):
   `ETIMEDOUT`, `ESRCH` and `EPIPE` from the transport decided nothing
   ACCOUNT can see, and every batch request is idempotent, so callers retry
   it exactly as an OWNER `EAGAIN` refusal: the management continuation
   (fx-acct53L) repeats the identical RESERVE/PREPARE/COMMIT on its worker
   timer, first boot resumes through recovery. The transport line
   (`OWNER timeout ...` / `OWNER transport ...`) is still logged.
3. **First boot never gives up on a transient result** (`firstboot.c`
   `acct_firstboot_transient`, `acct_firstboot_backoff_ms`; `server.c`).
   `EAGAIN`, `ETIMEDOUT`, `EBUSY`, `EINTR`, `ESRCH`, `EPIPE` and `ENOMEM`
   from promotion or from open/resume keep the service closed (requests
   answered EIO, logon keeps polling) and retry: `EAGAIN` every 100 ms as
   before, the others 100 ms doubling per consecutive failure up to 5 s,
   with no deadline. Evidence results (`EIO`, `EINVAL`, ...) keep their
   fail-closed handling.
4. **test_bounded_bootstrap_fallback** (provisioning) failed since
   fx-acct53L and is not caused by the timeout: fx-acct53L made a
   credential-entropy readiness refusal retriable inside the service
   (`docs/validation/fx-acct53L.md`, "a readiness refusal is retriable";
   its native fixture `manage-retry .../entropy` requires that), while the
   older fx-entropysid fixture still expected one terminal `EAGAIN` reply.
   The fixture now polls the worker as `acct_server_work` does and keeps the
   security property it guards: no password salt from the bootstrap
   fallback, the job stays pending, the database is unchanged.

## Tests (host)

- `adapter_test.c` `test_firstboot_owner_timeout` (sec-int-01 adapter,
  real `server.c` and kernel adapter): ORPHANS times out at the first open,
  the first RESERVE is executed by the fake OWNER and its reply lost, ORPHANS
  times out again at resume; the server stays closed, retries within 5 s
  each time, aborts the abandoned reservation and promotes the seed at the
  next generation. Fails on the old `server.c`/`owner.c` (first open:
  30 s open retry; RESERVE: opened without a database).
- `native_accounts_test.c` `owner-slow-batch` (production `owner_kernel.c`
  over stub syscalls): a RESERVE answered at 12 s is accepted with waits of
  at most 250 ms; a revoked link ends the call at 5 s with `ESRCH`; IDENTITY
  still times out at 5 s. Fails on the old `owner_kernel.c` (`ETIMEDOUT`).
- `fake.c`: `lose_replies[op]` (executed, reply lost) and
  `orphans_timeouts` injections.

## Still needs QEMU evidence

See the report `build/lead-scratch/fx-ownertimeout-report.md`.
