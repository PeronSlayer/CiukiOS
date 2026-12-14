# Integrated wallpaper-cache review corrections

Recorded after `date -Iseconds`: 2026-12-02T16:48:38+01:00.
Baseline: `9784bf830` on `wt/u13wallcache`, including the wallcache merge
`e8db304ea` / implementation `ec95b74f6`. Research and decisions are in
[wallpaper-cache.md](../design/wallpaper-cache.md#integrated-review-corrections-fx-u13wallcache).

| Finding | Correction | Regression evidence |
| --- | --- | --- |
| P1: shutdown barrier clears before persistence | Keep the worker busy through frame persistence and journal promotion. Frame publication and collection still use their independent mailbox state. | The writer is blocked with no pending request: the frame has already been collected and freed, the mailbox accepts requests, and the busy query still refuses shutdown. After release it becomes idle; a fresh process preloads the frame. |
| P2: private JPEG cap rejects a supported progressive image | Classify resource failures separately from malformed input. Destroy IJG and free adapter buffers before returning the existing fallback result. Keep the 96 MiB cap. | A generated 4096×4096 progressive 4:4:4 JPEG, 197,311 encoded bytes, decodes successfully through stb. Existing truncated-input and reduced-decode regressions still pass. |
| P2: streaming PNG rejects trailing IDAT padding | Ignore unused compressed bytes only after a complete zlib stream with the expected rows. Continue CRC and chunk-order validation. | Three padding layouts match independent full decode plus area averaging, including padding/trailer splits and empty IDAT. Six malformed checksum, ordering, trailer, short-row and excess-output fixtures fail. |
| P2: transient persistence errors suppress retries | Track confirmed disk persistence on each retained memory frame. Retry dirty hits after publication; mark frames clean only after successful atomic writes, and dirty when disk eviction removes them. | All five write/sync/rename/partial-write faults recover on an asserted memory hit, followed by successful fresh-process preload. An additional regression evicts a retained frame using larger disk-only frames and verifies persistence on its next memory hit. |
| P3: development diary | Reserved for the lead's Italian package entry, as directed. | No diary files were edited. |

## Host verification

All executable tests ran sequentially with `nice -n 19` and the explicitly
authorized `ASAN_OPTIONS=detect_leaks=0`. ASan and UBSan remained enabled where
the repository harness uses them. Exact commands, exit codes and logs are in
`build/codex/u13wallcache-report.md`.

- The pre-fix regressions failed as expected: maximum progressive JPEG,
  all three padded PNG layouts and the early shutdown barrier.
- The combined wallcache, wallpaper startup and settings-save suites passed
  all 21 tests. After strengthening mailbox/memory-hit assertions, the final
  wallcache-only rerun passed all 11 tests.
- The production first-frame/theme/footprint replay passed: all nine boot
  golden hashes, slow-writer publication, cache/permission combinations,
  worker sequences and zero-allocation ledgers remain valid.
- The 12 credits and CD source-closure checks passed.
- `image.c` and `wallpaper_io.c` compiled using the installed i686 SDK flags,
  including `-Werror` and the 4096-byte stack-frame warning.
- Host and i686 `nm` checks passed. The i686 object has 116 namespaced
  definitions, with no external-symbol duplicates against 13 SDK/NetSurf
  archives, including `libzip.a` and `libjpeg.a`.

Final ASan/UBSan host decode measurements for 4000×3000 fixtures were 115 ms
(baseline JPEG), 152 ms (progressive JPEG), and 347 ms (PNG), each below the
existing 2000 ms budget. Largest individual allocations were respectively
12,000,000, 24,064,024 and 12,000,000 bytes. These are host observations,
not native peak-memory or T23 performance qualifications.

## Lead qualification still required

LeakSanitizer and the i386 H1 adapter are sandbox-excluded; the report contains
exact outside-sandbox commands. The lead also owns cross-review, the package
diary, canonical integration build and the existing `wallcache-two-boots-t23`
trial. Host FAT reopening uses mtools, not the native kernel's remount path.
Native durability, shutdown/storage contention and maximum-size fallback memory
availability remain unqualified. No QEMU, systemd scope or image build ran here.
No kernel ABI or public SDK header changed, and no new panic paths were added.
