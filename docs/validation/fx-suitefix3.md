# fx-suitefix3: integration host-suite fixtures

## Sources and decisions

- [Linux DRM userland interfaces](https://docs.kernel.org/gpu/drm-uapi.html),
  primary device nodes and authentication: DRM exposes a primary device node
  to userspace. Repository commit `6fa102859` (fx-mesasavage) added the
  synthetic `/dev/dri` directory and `/dev/dri/card0` device in
  `src/kernel/proc/posixpath.c:files_attach`, with lookup and enumeration.
  These are intentional namespace identities, not leaked file lookups.
  The teardown fixture therefore expects exactly 15 initial nodes, 16 after
  one named lookup, and 16 nodes freed, with zero live allocations. It also
  checks the two DRM nodes' kinds, names and parent relationships.
- [Microsoft CSIDL reference](https://learn.microsoft.com/en-us/windows/win32/shell/csidl):
  common Programs and common Desktop identify shared shell locations;
  personal Programs is a separate location. This supports testing the folder
  selection rather than assuming a single physical spelling.
- Windows 98 Resource Kit, supplied read-only in the main clone's
  `build/rskt/wrkc07_3.htm:22-43` and `wrkc07_4.htm:176-217`: profiles can
  contain personal Desktop and Start Menu/Programs folders. No book text is
  copied into the repository. The Microsoft page's newer example paths are
  not treated as Windows 98 physical paths.
- The repository's `config/native-layout-folders.json` (IDs 34 and 36),
  `apps/desktop/profile.h:profile_common_folder`, and
  `apps/desktop/desktop.c:links_list` already implement both layouts: legacy
  common folders under `/Windows`, native common folders under
  `/CiukiOS/Shared`. Production selection is retained. The host fixture
  previously replaced `links_roots[0]` even though the production scan now
  selects common Programs through its folder ID. The fixture now redirects
  the selected common location to a temporary directory after checking its
  exact production spelling. Both layouts, two users, profile-less legacy
  operation, common-folder deduplication and the existing exact cache/read
  accounting are exercised.
- The first full-suite run also found 36 unclassified exact-line inventory
  hits and one stale hit after the latest integrations. Each was read in
  context. The three unified-base fallback operations remain logical VFS
  views of the pinned DOS anchor; nested-view comments describe existing
  behavior; UI uses of "desktop" denote compositor/control state; and the
  offline inventory paths map evidence between layouts. Their explicit
  classifications and reasons are added to `config/native-layout-classes.json`.
  The replaced direct registry-hive lookup fingerprint is removed and its
  layout-aware replacement classified. No inventory rule or gate is relaxed.
- The desktop gate also lacked the `ciuki_file_info_get` syscall boundary
  stub now required by its DOS real-mode view helper. Like `app_replay.c`,
  it returns `ENOSYS`: this host gate has no FAT metadata backend.
- [FreeDOS assembly support](https://raw.githubusercontent.com/FDOS/kernel/master/kernel/asmsupt.asm)
  implements far and near memory comparisons through the same byte-comparison
  body. Checked the supplied pinned K2043 `kernel/asmsupt.asm:523-567` and
  `kernel/proto.h:315-316` as well; the exact-tag online fetch was unavailable.
  The img53L fork changed its native-view mapper from `fstrncmp` to `fmemcmp`
  because the pinned assembly omits the former symbol. The flat host fixture
  already erases `FAR` and maps `fmemcpy`/string helpers to libc, but omitted
  `fmemcmp`. Supply its bytewise comparison with the assembly's first-
  difference stop: a bulk libc interceptor could validate beyond a short
  fixture path literal even when its NUL already differs from a longer view.
  Keep executing the actual fork mapper and all existing checks, with
  default leak detection.
  [LLVM's memory-comparison interceptor](https://raw.githubusercontent.com/llvm/llvm-project/main/compiler-rt/lib/sanitizer_common/sanitizer_common_interceptors.inc)
  confirms that its strict mode checks the complete spans before comparing;
  no interceptor or sanitizer option is changed for this shim.
- G30B's settings mock omitted the `NATIVE.LAY` presence query introduced by
  `0b048bfd5`. `system_settings.c:read_machine_setting` selects physical
  `/CiukiOS/System/Settings` before layout-1 views bind; without the sealed
  marker it selects `/System/Settings`. `HWPROF.CFG` stays at the pinned
  bootstrap anchor (fx-layout R3-1/R3-4). Extend the fixture for both marker
  states, enforcing the selected physical folder, canonical hardware-profile
  path, bounded marker queries, exact file-open counts, read-only sharing
  and balanced closes. Retain
  canonical/legacy fallback, invalid defaults and loader-policy retention.
  Windows 98 Resource Kit `wrkc05_3.htm:40-46` and `wrkc24_3.htm:134-166`
  establish early hardware-profile selection and per-profile device policy;
  [Microsoft GetCurrentHwProfileA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getcurrenthwprofilea)
  describes the current profile's identity and docking state. Its modern
  requirements/example do not specify CiukiOS's private backing paths;
  those remain the existing repository contract above.
- [Microsoft CreateFileW](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew)
  returns the invalid-handle sentinel on failure; only a successfully opened
  handle is closed. `redirected_documents` used `(HANDLE)~0u`, zero-extending
  32 bits in the 64-bit host model, while `CreateFileW` and the project's
  `K32_INVALID` use a pointer-sized `-1`. This caused an absent redirect record
  to reach `ReadFile`/`CloseHandle` and trip the identity fixture's handle
  ledger. Use `K32_INVALID` in production (same value on the 32-bit target),
  reject invalid closes explicitly in the fixture, and require zero retained
  handles at completion. An exact search found this to be the only raw
  `(HANDLE)~0u` comparison in `sdk/win32`.
- The three Sharing frame pins affected by `f2e4abcce` were stale. Replaying
  the current fixture with that commit's previous list renderer reproduced
  all seven original hashes. Reverting only its tab-panel change reproduced
  all seven current hashes: the difference is solely the plain-text list
  gutter. Pixel comparisons locate every change in the first row's label
  (`x=28..98`, `y=82..91`); the other four frames are byte-identical. Reviewed
  the three current frames: their labels align with their column headings,
  as required by `docs/design/ciukios-design-language.md` sections 8/10.
  [Microsoft's list-view overview](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview)
  confirms item images are optional; the precise four-pixel gutter is the
  existing CiukiOS design decision, not a newly inferred Windows metric.
  Update only those three hashes; all seven exact hash checks, retained/full
  repaint equality, interaction assertions and sanitizer exit checks remain.
- USB F1-78's metadata count included the deferred native-layout recovery
  probe added by `85ff414fa`. `fat_layout_probe_step` deliberately disables
  read-ahead and permits at most three sector reads per cooperative turn;
  the synthetic root requires 13 reads to rule out a journal. Complete this
  actual mount probe, check its exact 13 reads and per-turn bound, then
  invalidate its cached sectors before measuring the original cold
  listing/stat workload. Keep the original exact one-command expectation
  for 64 entries plus 64 stats. No mount state is forged or probe bypassed.
  [Microsoft FAT specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
  directory/LFN sections, defines 32-byte directory slots and the zero end
  marker; 192 occupied slots plus that marker reach 13 sectors here.
  [USB-IF Bulk-Only Transport 1.0](https://www.usb.org/sites/default/files/usbmassbulk_10.pdf),
  sections 5.1-5.3, distinguishes command, data and status phases. Count
  actual READ(10) CBWs, as the existing peripheral model does, rather than
  packets or cache calls. This retains both the recovery budget and the
  metadata batching requirement without changing production filesystem code.
  Auditing the same class found F1-81's cold-directory latency fixture had
  the same mount-phase assumption. Its 300 short entries require exactly
  19 bounded discovery reads; test those separately, invalidate the cache,
  and retain the original one listing command, zero extra reads for 300
  stats and 40 ms listing ceiling in both polling and IRQ modes. The copy
  workloads in F1-96/F1-96b open their file before starting the read timer,
  so their measurement already follows recovery admission.
- The remainder of the USB runner then exposed another integration fixture
  gap: `f17330c6e` made `rq_push` use `starvation_eligible`, but the bind-queue
  extractor omitted that production helper. Include it before `rq_push`;
  keep the actual scheduler predicate, timer boundary and peer-progress
  assertions. No scheduler policy is copied or changed.
  [Microsoft Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts)
  documents foreground/input/wait-completion responsiveness and dynamic
  boosts. It is background context for the existing fx-t23desk decision,
  not evidence of Windows 98 private scheduler timings. This fixture must
  import CiukiOS's current implementation rather than invent a substitute.

## Verification boundary

Exact commands, results and sandbox-only failures are recorded in
`build/codex/fx-suitefix3-report.md`. No guest, image build or hardware result
is claimed by these host fixtures.
