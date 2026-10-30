# FAT read cache: host evidence

Baseline: `fecd0cffd`, original FAT implementation plus identical request
counters. Final implementation: eight generation-bound, verified
constant-stride runs per open cursor. See the
[design and research record](../design/fat-read-chain-cache.md).

An 18,276,119-byte synthetic archive on FAT32 with 4,096-byte clusters is
read through native read/pread, Win32 ReadFile, DOS 3Fh and unified IFS.
Directory-tail reads precede 240 deterministic random lumps. Every returned
byte is checked. Independent opens retain independent cursors, including
two live IFS SFT slots. Peer overwrite, COW truncate and extend are checked.

| Allocation | Maximum steps/random request before | After learning |
| --- | ---: | ---: |
| Contiguous | 4 | 0 |
| Three contiguous runs | 3,428 | 0 |
| Interleaved clusters | 4,166 | 0 |
| Reverse allocation | 4,166 | 0 |
| Irregular shuffled clusters | 4,166 | 4,166 |

Initial learning costs 4,461 steps per fresh open. Cold sequential reads
cost at most one step/request. These results hold across all five entry
variants. The irregular case verifies bytes, generation retirement and
eviction correctness; its performance is a remaining scope decision.

Supplemental actual-fork execution uses hash-matched existing artifacts
(kernel `6b34ae04871873920b995d38da449bdbc691e2fa3e428247a6524ea1e63cbf22`).
The exact archive follows a 34 MiB filler and an interleaved backing file.
Across four random-read windows and 1,680 native IFS requests, total FAT
steps fall from 898,326 to zero; maximum falls from 12,686 to zero. Guest
bytes/SFT assertions and the exact-file step bound complete. This is not
fresh fork qualification: the harness exits 1 at LeakSanitizer teardown.

The full filesystem suite, 82 production i686 compile checks with the
4 KiB frame guard, 15 latency tests, focused Win32 file tests and 10 fork
input tests pass. Leak-enabled DOS/VM/identity/saves runs reach native PASS
markers but fail at teardown. Fresh H57 is blocked by Open Watcom's host
“Bad system call”; a broader kernel32 helper is also stopped by SIGSYS.
Supplemental original De-ICE replay reports correct semantics in all seven
cases, with the same unqualified leak-enabled exit.

All commands run sequentially at nice 19 with repository sanitizer settings
preserved. The exact commands, exit statuses and evidence are recorded in
`build/codex/fx-chaincache-report.md`. No canonical image, QEMU or hardware
qualification is claimed. On integration, use `vfs_hold`'s `chain_steps`
field to separate FAT traversal from data/cache/transport costs.

## Round 2: Amendment 1

The focused filesystem runner passes all five allocation shapes and all five
API paths with the merged integration code. Win32 now reports the same 4,461
cold-learning steps as the other paths; the repeated random-read maximum
remains zero for contiguous, three-run, interleaved and reverse allocation.
The lead accepted arbitrary fragmentation as out of scope; its measured
4,166-step maximum is unchanged.

For every shape, new tests retain two independently warmed native descriptions,
unlink their file (also through rename-over), and interrupt COW truncation
after reclaim publication. Both cancellation and an injected retryable
`EAGAIN` barrier fault retain the replacement first cluster, size and
generation. A second file then acquires the freed first cluster and overwrites
all three old clusters before either description reads again. Both retained
descriptions return the replacement's exact bytes and EOF, and closing them
does not damage the new file. The shared entry is also checked at the first
reclaim publication, before injecting failure.

Nested evidence tests verify exact parent/child/grandchild hit and FAT-step
totals, hit saturation, and separate byte counts. Win32 tests verify that cold
and hot owned counters return once to caller evidence. Its production unit is
now included in the regular i686 compile check with the 4 KiB frame guard.
The Round 2 report records each required command, failed exits and remaining
qualification work; no leak-enabled failure is waived.
