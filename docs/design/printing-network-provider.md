# Private printer transport seam (fx-bc-pr)

The lead assigns SMB printer transport to nw1 through its
`docs/design/network-provider-contract.md`. This document describes the small
printing-side seam until that contract is integrated. It adds no kernel or
public SDK ABI and stores no credentials.

`apps/libprint/provider.h` declares three worker callbacks. The job identifies
the profile queue, UNC printer, slot, copy, total byte count and a 128-bit random
reservation token. The token is flushed in the slot before the first transfer,
survives a worker restart, changes when a slot is reused and is removed only
when the job is released. A copy number distinguishes repeated copies.

The worker also flushes the selected UNC destination in the job's existing
`target` before calling the provider. Subsequent configuration changes cannot
redirect its offset, token, copies, finish or cancellation to another endpoint.
Restart preserves this pinned destination while creating a fresh token. An
older partial checkpoint without a destination is retained as Error; only an
explicit Restart may abandon its unknown progress and choose a current route.

- `cp_network_write(job, offset, bytes, count)` accepts at most 1024 bytes and
  returns the number accepted. Zero means backpressure; -1 sets errno. A short
  successful write checkpoints only the accepted bytes.
- `cp_network_finish(job)` returns success only when the server accepts the
  complete job. Failure leaves its source, token and completed-byte offset on
  local storage. The next retry calls finish again without repeating the body.
- `cp_network_cancel(job)` cancels a partially transferred server job. ENOENT
  means it is already absent. A transient failure retains the cancellation for
  retry. Restart cancels the old remote reservation before creating a fresh one.

The provider must recognize repeated requests for the same token/copy and
offset within its recoverable session. It may persist additional transport
state under the caller's queue using its own contract. If server-side completion
is uncertain, return an error and retain the local job; do not silently mark it
printed. Exactly-once physical paper delivery across a server/host failure is
not implied. An explicit user Restart may repeat printed pages, as on Windows 98.

UNC syntax accepts `\\server\printer` and `//server/printer`, with exactly
two nonempty components and no `.`/`..` traversal. The worker never opens a UNC
target as a local pathname. Without an installed provider callbacks are weak
and the queue becomes Offline; other local printers still progress. A missing
provider cannot claim successful remote delivery. Authentication, reconnect and
SMB protocol selection belong to nw1's current-user network session.

Host coverage in `tests/host/fx_bc_pr_test.c` exercises deferred output, partial
writes, restart-stable tokens, slot-reuse token changes, a failed completion
barrier, cancellation, local progress and malformed UNC rejection. Live server
qualification follows integration with nw1; the fixture is not an SMB client.
