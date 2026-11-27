# fx-fluid2 startup: native first frame

Research and implementation record, 2026-11-05 (workstation `date` checked).

## Sources and initial decision

- Microsoft, [UpdateWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-updatewindow): an outstanding paint can be dispatched directly rather than waiting behind the application queue. Apply the principle of preparing and submitting the first useful frame promptly; retain the existing native channel authentication and surface ownership rules. This current API reference is not evidence of Windows 98 implementation internals or a measured Windows 98 latency.
- FreeType, [cache subsystem](https://freetype.org/freetype2/docs/reference/ft2-cache_subsystem.html): caching faces, sizes and glyph images requires stable identities and bounded memory. Files already uses the pinned, pre-rasterised UI atlas (`draw.c`, `theme.c`, `ui_fonts.h`), so a new FreeType cache is not justified for its first paint.
- Dominic Szablewski, [QOI specification 1.0](https://qoiformat.org/qoi-specification.pdf): images reconstruct RGBA pixels in row order with unpremultiplied alpha. The startup atlas stores the exact decoded pixels of the existing QOI chunk store and the existing integer area filter; it does not introduce a new image decoder or resampler.
- Microsoft Windows 98 Resource Kit, chapter 10, **VCACHE and CDFS Supplemental Cache**, local read-only `build/rskt/wrkc10_6.htm`, lines 539–549 in the lead's checkout: disk cache hits avoid device reads but do not eliminate application-side decoding, repeated file operations or rendering. Preserve the kernel cache policy and distinguish warm filesystem data from warm process-local icons.

The img24 records supplied with the directive put Files at 458–557 ms, including 240–374 ms from CREATE_WINDOW to first DAMAGE and 67–152 ms from DAMAGE to completed present. These intervals include scheduling and service delays, not just CPU work. Measure toolkit open, Files setup phases, rendering, surface copying, composition and presentation separately on the host before attributing them to a particular candidate. Host timings cannot qualify a 150 ms T23 click-to-screen requirement.

No new cache sharing across trust boundaries, font renderer, panic path or memory-limit change is planned. Keep the exact approved portrait and all pinned pixels.

## Follow-up review decisions

Rechecked the primary references above and the local Resource Kit for the four P2 findings. Repository checks confirm the native debug syscall rejects more than 240 bytes (`src/kernel/core/syscall.c`, `sys_debug_write`), and regular-file reads return at most `BLKDEV_READ_BYTES`, 65536 bytes (`src/kernel/proc/syscalls_file.c`, `byte_io`; `src/kernel/fs/blkdev.h`). Neither Linux write acceptance nor a single Linux `pread` is evidence for those guest boundaries.

Split desktop first-frame timings and completing-frame statistics into two records, both bounded to 240 bytes even at maximum numeric widths, correlated by PID and server window ID. The statistics label is `[desktop] first-stats`: its maximum 234 bytes also fits the 256-byte `klog` formatter (`src/kernel/core/output.c`, `log_line`) with the maximum-width kernel PID prefix, newline and NUL. The primary timing record is at most 225 bytes. Include PID and an explicit process-local UI/window token in toolkit and Files records; this requires no public layout or protocol change. The UI token joins those app-side stages, while PID joins them to the desktop's server-assigned window ID for the native startup window.

Read and validate only the atlas header and directory before matching name/size; defer allocation and reading of pixels until a hit. Retain only the small validated directory after a miss; close its descriptor before the ordinary loader runs, so an optional cache cannot consume the last handle needed by fallback. A later hit reopens the read-only atlas, checks the bounded file size again and validates the requested pixels against the retained checksum; it closes the descriptor after loading. Qualified names bypass the atlas entirely. This changes the cold hit budget to three Linux reads or five guest reads (32-byte header, 5600-byte directory, then 65536 + 65536 + 40432 pixel bytes); a miss reads only the 5632-byte directory envelope and uses the original loader. Tests must exercise the guest transfer cap, misses and later hits, unchanged pixels, and maximum-width diagnostic records.

## Measured baseline and selected change

The production Files/channel/surface/compositor host replay, with ASan/UBSan, measured: toolkit open 959 us; Files setup 2337 us; render/copy/submit 1235 us; service/composite/present 1298 us; total 5830 us. Composition itself took 1194 us and the RAM scanout seam 62 us (four rectangles). The real icon reader issued 17 positional reads for 297555 bytes; Files additionally read the 262144-byte portrait through its separate callback. ELF loading, kernel scheduling and physical LFB/2D hardware are outside this host replay.

Decision: build a bounded, deterministic startup atlas from the existing pinned icon pixels and exact portrait conversion. Read its directory on first icon use and its pixels on the first matching request, keep those pixels process-local and immutable, and retain the existing lazy store as fallback for missing/corrupt atlas or uncached icons. Cache only common first-frame toolbar/Places icons and the four portrait sizes; do not preload the complete 794042-byte store. Files will reuse the toolkit's identity pixels rather than independently rereading/shrinking the portrait. Existing explicit portrait callbacks remain supported. No global mutable shared cache or extra process is needed. The atlas is an optional derived asset with a private, bounds-checked format; all images retain their existing provenance/licenses.

Add first-paint substage records and completed-frame composition/present counters so that the next T23 trial can separate CPU work, service/scheduling delay and adapter time. The existing launch and first-frame records remain authoritative for click-to-screen latency.

## Implemented and measured result

The derived `startup.cia` contains 70 images in 177136 bytes. It is included in `system_icons.payloads()` and `output_names()`, so the existing image-builder icon mapping installs it without an image-build change. The icon payload manifest records its SHA-256. Its private layout and bounds are documented in `assets/icons/README.md`.

The reader validates the complete envelope, counts, names, sizes, consecutive pixel ranges, duplicate name/size pairs and reserved fields, then checks each requested image's existing RGBA FNV checksum before use. Missing, oversized, truncated or corrupt assets and allocation/read errors retain the original loader. Custom store/portrait paths bypass the atlas; qualified names still pass the original context validation. Process-local cached pointers stay stable, and warm hits perform no I/O. No SDK header, syscall or protocol layout changes.

Historical pre-follow-up ASan/UBSan host samples (microseconds; the baseline was recorded before the functional change, same 760x520 Files scene and 1024x768 output):

| Stage | Before | After |
| --- | ---: | ---: |
| Toolkit open | 959 | 884 |
| Files setup, including replay's first listing | 2337 | 938 |
| Render, surface copy and submit | 1235 | 966 |
| Server service, composition and RAM present | 1298 | 1208 |
| Total, through completed frame | 5830 | 3997 |
| Composition (subset of server stage) | 1194 | 1075 |
| RAM scanout copy (subset of server stage) | 62 | 60 |
| Icon reader requests | 17 | 1 |
| Icon reader bytes | 297555 | 177136 |
| Additional Files portrait read | 262144 | 0 |

The pre-follow-up replay split Files setup into widgets/icons 197 us, portrait reuse 4 us, Places/layout 17 us, and first scan 678 us (897 us internally; the outer 938 us includes its diagnostic write). Toolkit open split into theme 72 us, surface allocation/map/erase 734 us, buffers/completion 68 us, and handshake queue/send 4 us. First-frame rendering took 714 us, changed-pixel copy 114 us, and queue/send 1 us. These are representative host samples, not statistically qualified hardware timings. The server still presents four rectangles: no unmeasured compositor shortcut was introduced.

The follow-up guest-capped replay measured open 908 us, setup 949 us, render/copy/submit 931 us and server service/composition/RAM present 1154 us, total 3943 us. Composition was 1071 us and RAM presentation 56 us, still four rectangles. Toolkit stages were 73/722/66/6 us; Files widgets/icons, portrait, layout and scan submission were 207/4/28/664 us; render/copy/queue were 700/101/0 us. The three app records carried the same explicit PID and UI/window token. These elapsed host samples include waits and scheduling. Each internal diagnostic total excludes its own write cost; outer measured spans include the writes. Logging overhead on the T23 remains unmeasured, and the host replay has no physical disk/LFB/2D measurements.

The deterministic regression is the reader budget: the production Files replay now enforces the guest 65536-byte transfer cap and requires exactly five icon reads, zero portrait reads, zero runtime QOI decodes, exact cached identity pixels, and exact pixels on the completed scanout. The historical one-read sample above used uncapped Linux transfers before the follow-up. Its old-code baseline has 17 icon reads plus the independent portrait read. All 70 atlas images also compare directly against the original loader, not newly pinned pictures.

## Hardware proof still required

On the next lead-run T23 image, retain the image SHA-256. App stderr is prefixed only with `[console]`, so use the explicit `pid` and `window` fields, never an assumed console PID prefix. Toolkit and Files use the same process-local UI address as their window token (not the desktop ID); join those stages by `(pid, window)`. Join to launch/desktop records by PID for the native opening window, then use the desktop server window ID to join its two completed-frame records:

- `[launch-stage] ... spawn_us=... elf_us=...` and `[desktop] launch ... queue_ms=... spawn_ms=...`: ELF/process costs, which this change does not optimise.
- `[deskui] startup pid=... window=... theme_us=... surface_us=... buffers_us=... handshake_us=...` and `[files] startup pid=... window=... widgets_us=... portrait_us=... layout_us=... scan_us=... icon_reads=5 icon_bytes=177136`: attribute native initialisation, including scheduler waits within each span. Five reads describes the cold atlas-only fixture; actual listing content and legitimate fallback icons can add reads, which must be interpreted alongside the measured setup stages.
- `[deskui] first-frame pid=... window=... setup_us=... render_us=... copy_us=... queue_us=... total_us=...`: first render and successful first DAMAGE submission. A blocked/EAGAIN send is included in queue time. The private diagnostic slot tracks the process's opening toolkit window; manual presenters retain their existing instrumentation.
- `[desktop] first-frame ... pid=... window=... total_ms=...` and `[desktop] first-stats pid=... window=... window_tick_ms=... frame_tick_ms=... composite_us=... adapter_us=... presents=... lfb_bytes=...`: **all** tested native windows must have `total_ms < 150`, idle and during the installer workload. Composition/presenter values describe the completing frame, including waits within those calls; they are not device-only CPU timings. The old timing fields retain their meaning; absolute ticks and completing-frame statistics are in the second correlated record. Both use the shared 240-byte diagnostic limit on host and guest; the shorter statistics label also reserves room for the kernel prefix. Tests cover a 40-character application name, separate PIDs/window IDs and maximum-width counters, including a 234-byte statistics record with room for the kernel PID prefix and newline/NUL in its 256-byte log buffer.
- `[registry] slow-request ...`: any remaining account/registry wait belongs to the separately assigned IPC donation item. This startup implementation does not claim to fix that scheduling inversion.

The 150 ms T23 requirement remains unqualified: host replay cannot measure ELF execution, kernel scheduling, disk hardware, LFB bandwidth or the 2D engine. The measured host composition/present cost is small, but does not establish the cause of the img24 67–152 ms physical present interval. The new fields are the evidence needed to resolve it. No QEMU, systemd scope, image build, commit, integration or diary edit was performed by the implementer.

## Host verification

All host jobs ran sequentially with `nice -n 19`; exact commands and final results are in `build/codex/fx-fl-startup-report.md`. The final atlas/system-icon suites passed 10 tests in 37.557 s, including all 70 exact images, the 65536-byte transfer limit, absent name/size and qualified-name budgets, miss-then-hit reuse, no retained atlas descriptor on misses, missing-file fallback on a later reopen, malformed assets, short/EINTR reads and manifests. The desktop gate plus production model passed two tests in 69.110 s, including maximum-width records and the native diagnostic boundary. Five changed production C units compiled to i686 with `-Werror`.

The first follow-up toolkit run passed 21 cases but one Files UI compilation failed with an `R_X86_64_PLT32` linker overflow in the ASan runtime reference from `icon_map.c`; that exact case passed unchanged on retry in 17.900 s, including all frame goldens. The complete repeat passed all 22 tests in 330.276 s with unchanged frame goldens; the linker error did not recur. Its root cause was not established and no toolchain or sanitizer setting was changed.

Negative controls compiled the actual `HEAD` icon reader and an eager-loading mutation through the existing sanitizer runner. The old reader failed the zero-portrait-read requirement with 262144 bytes; eager loading failed the miss budget with 177136 bytes instead of 5632. Temporary sources and objects were removed. No timing threshold is used as a unit-test oracle.

The desktop gate initially could not compile because the base branch already defined `ciuki_spawn_cwd` twice (lines 212 and 441 before this change). Removed the later duplicate ENOSYS-only stub, retaining the earlier implementation that rejects an unsupported non-NULL working directory and bridges ordinary launches. Its timing fixture now supplies real frame statistics and checks their serial fields.

Existing runner sanitizer settings were preserved. The desktop/icon runners already use ASan/UBSan with `detect_leaks=0` because of this sandbox's ptrace restriction; their ownership counters also pass. An initial standalone probe with LeakSanitizer enabled failed in its ptrace phase, so no leak-checking success is claimed. Atlas cases were moved into the existing icon runner. No public SDK/ABI header changed, and no code was vendored.
