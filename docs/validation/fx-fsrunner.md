# Host runner failure accounting and fairness model

The fx-fsrunner directive names no external primary source. The relevant shell
semantics were checked against GNU's [Bash reference manual, `set`](https://www.gnu.org/s/bash/manual/html_node/The-Set-Builtin.html)
and [Bourne shell builtins (`trap`)](https://www.gnu.org/software/bash/manual/html_node/Bourne-Shell-Builtins.html).
A function invoked as an `if` condition or the left side of `||` ignores
`errexit` throughout its body. Wrapping the existing build/run functions in
those constructs would allow a failed compiler to fall through to a stale
executable. The shared collector instead disables `errexit` only in the parent
and runs each group in an unconditional subshell with `-Eeuo pipefail` and
`inherit_errexit`. It records the child's status and first diagnostic, continues,
and returns failure from the final summary if any group failed.

Compilation, sanitizer options and assertions in the audited shell runners
remain the existing checks. The kernel runner has a focused `--dosvm` entry
that builds its ledger prerequisite and executes the changed section. Independent
H57 regressions continue after assertion failures or harness exceptions;
qualification/install checks still require successful prerequisite evidence.
The archive-independent Quake open regression runs before that dependency gate.

C3's elapsed host time remains useful telemetry but cannot prove a model-time
throughput contract. A deterministic single-thread replay exercises the same
production VFS/FAT/cache functions and charges actual device callbacks with the
existing fixture rates: 1 MiB/s source, 20 MB/s destination, 1 ms write setup,
2 ms flush, and 16 KiB reader arrivals every 20 ms. The host clock hook exposes
model time to the cache. A fixed writer/drain schedule removes host-dependent
coalescing. The old volume reservation delays model readers, while the new path
admits unrelated reads between operations. Payload, FAT and independent fsck /
mtools readback remain checked. No hardware throughput claim follows from this
fixture. Exact execution results and limitations are in
`build/codex/fx-fsrunner-report.md`.
