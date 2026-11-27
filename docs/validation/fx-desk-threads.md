# fx-desk-threads: "Startup programs unavailable - No more processes (11)"

Written 2026-11-07 on `wt/beta-img27`. Evidence: the img27 DOS calibration
runs (`cal-*.log`, `[user 38] [desktop] notify icon=error title="Startup
programs unavailable" text="No more processes (11)"`) and their serial logs
(`build/test-runs/dos-calibration/14dbd022/serial.log`).

## Defect

`desk_startup_begin` (`apps/desktop/startup.c`) creates the startup worker
about one second after the first frame. Its `pthread_create` returned
`EAGAIN`, because the desktop process already held
`CIUKI_PROCESS_THREAD_MAX` (16) threads. fx-acc27 (b11de6833) moved
`cp_job` work onto the launcher worker when no slot is free. That fix did not
cover the startup worker, a `du_job` (the CiukiDOS-mode staging job), or the
media worker, which also needs a slot.

## Census: desktop threads at login (serial log 14dbd022, `[cpu] task=desktop#N`)

| tid | role | created at | lifetime | merge/on-demand candidate |
| --- | --- | --- | --- | --- |
| 38 | input-compositor-shell (UI) | `apps/desktop/desktop.c:4004` (main) | process | no |
| 39 | file-icons | `apps/libdeskui/fileicon.c:700` | lazy, then persistent | yes: shares the extraction work of system-icons |
| 40 | links (Start menu/shortcut scan, `links_thread`) | `apps/desktop/desktop.c:3765` | persistent | yes: shell I/O |
| 41 | sound (system sounds) | `apps/desktop/sound_runtime.c:262` | persistent, detached | no (latency) |
| 42 | folder (desktop folder poll) | `apps/desktop/folder.c:774` | persistent | yes: shell I/O |
| 43 | settings (profile settings writer) | `apps/desktop/settings_io.c:144` | persistent | yes: shell I/O |
| 44 | customize (taskbar/Start menu customisation) | `apps/desktop/customize_runtime.inc:149` | persistent | yes: shell I/O |
| 45 | autoplay | `apps/desktop/autoplay.c:107` | persistent | yes: media/shell I/O |
| 46 | scheduler (Task Scheduler service) | `apps/desktop/schedsvc.c:256` | persistent | could be timer-driven on-demand |
| 47 | wallpaper (decode/cache) | `apps/desktop/wallpaper_io.c:366` | persistent; created before the first frame on purpose (crash-isolation probe compares thread counts) | yes: shell I/O |
| 48 | system-icons | `apps/libdeskui/icons.c:491` | persistent | yes: shares work with file-icons |
| 49 | watchdog | `apps/desktop/desktop.c:1235` | persistent | no |
| 50 | launcher (spawns, power/session control, fx-acc27 spill) | `apps/desktop/desktop.c:642` | persistent | no |
| 53 | Win32 idle restart poll (no role record) | `apps/desktop/win32_native.c:657` | persistent, detached | yes: on-demand per poll (`w32_short_worker`) |
| 54 | media (`/dev/media` reader) | `apps/desktop/desktop.c:1922` | persistent, started at session ready | no (blocks in a read) |
| 56 | win32-storage broker | `apps/desktop/win32_storage.inc:105` | lazy, then persistent | yes: shell I/O |
| - | startup (snapshot, Run keys, StartUp group) | `apps/desktop/startup.c:165` | about 1 s after the first frame, ends after the launches | was the 17th thread: refused |

Threads 51, 52 and 55 belong to `printspool`, `netshare` and the kernel's
`power-po` task. The compositor's `pointers` worker
(`apps/desktop/compositor.c:1100`) starts only when a pointer scheme changes.

On-demand desktop jobs: `cp_job` (folder actions, shell metadata reads,
user accounts, observer repair, media removal, registry backup, power
cleanup) already falls back to the launcher spill. `w32_short_worker`
(`apps/desktop/win32_native.c:47`, crash reports and similar work) does too.
Shutdown and session flush run as launcher control.

Of the fifteen persistent workers, nine mainly wait on a mailbox and then
do short file or registry I/O: links, folder, settings, customize, autoplay,
wallpaper, the win32-storage broker and the two icon workers. As in
Windows 98 SHELL32, which runs deferred shell work on existing threads,
these nine could share one or two shell I/O workers. That is a separate,
larger refactor. This fix does not do it.

## Measured per-thread cost (i686, this tree)

`clang --target=i686-unknown-elf` sizes: `struct task` 1064 B, `struct
proc_thread` 156 B, `struct process` 1760 B. The kernel heap uses
power-of-two classes that include an 8-byte header (`src/kernel/core/kheap.c`).

| item | bytes | where |
| --- | --- | --- |
| kernel stack | 32768 (8 frames) + 4096 unmapped guard VA | `kstack_alloc`, `pmm_alloc`: ZONE_NORMAL first, ZONE_DMA only when NORMAL is exhausted; 1360 slots at 0xF0000000 |
| `struct task` | 2048 (class) | kheap |
| `struct proc_thread` | 256 (class) | kheap |
| FPU save area | 1024 (class, 528 requested) | kheap |
| **kernel total** | **36096 (35.25 KiB)** | |
| TLS page | 4096, pinned | user private |
| user stack | 1 MiB commit charge at the default `CIUKI_THREAD_STACK_DEFAULT`; frames are faulted on touch | `allocate_stack` -> `ua_mprotect` -> `reserve_pages` |

Nothing is sized by `CIUKI_PROCESS_THREAD_MAX`. The only use of the constant
is the admission check in `proc_thread_prepare`
(`src/kernel/proc/thread.c`). The global table stays at `CIUKI_THREAD_MAX`
(256 pointers), so the kernel worst case is unchanged: 256 x 35.25 KiB, about
8.8 MiB. The login desktop costs 16 x 35.25 KiB, about 564 KiB, plus 16 MiB
of stack commit. A 64-thread process would cost about 2.2 MiB of kernel
memory and 64 MiB of commit. On a 128 MiB machine, commit admission refuses
the excess with ENOMEM, which libpthread reports as EAGAIN. The low-memory
budget does not change: kernel stacks come from ZONE_NORMAL (img27
snapshot: zone 2 free=114306 pages, zone 1 DMA free=728). The bound adds no
boot-time reservation in the 0-16 MiB map.

## Decision

1. `CIUKI_PROCESS_THREAD_MAX` goes from 16 to 64. The sources and the
   contract amendment are in `docs/design/execution-abi.md`. Win32 has no
   per-process thread count (CreateThread: limited by available virtual
   memory). 64 keeps one process from taking more than a quarter of the
   system table. The login set (17) plus on-demand jobs fits with margin. A
   Win16 host keeps its 32.
2. Graceful EAGAIN on the desktop's remaining paths:
   - Startup worker: `desk_startup_refused` (`apps/desktop/startup.h`)
     re-arms the startup gate. The worker is retried every 0.5 s, up to 30
     times. Only another error, or the last refusal, is shown. The worker
     waits for the registry and retries launches, so it cannot block the
     launcher worker and does not use the spill.
   - The CiukiDOS-mode staging job moves from `du_job` to `cp_job`, so a
     full budget runs it on the launcher spill.
   - Media worker: EAGAIN is retried one second later, with no notice and
     without disabling the worker for the session.
3. Audit of the other `pthread_create` call sites in `apps/`:
   - Persistent workers created at login (settings, customize, autoplay,
     scheduler, folder, wallpaper, links, watchdog, launcher, sound,
     system-icons) start before any on-demand job. With the new bound they
     cannot meet EAGAIN at a normal login.
   - The lazy desktop workers already retry on the next request: file-icons,
     pointers, the win32-storage broker and the Win32 idle poll.
   - The Files, Control Panel and accessory processes (`files/app.c`,
     `maintenance_ui.inc`, `disk_ui.inc`, `transfer.c`,
     `control/network_io.inc`, `control/decoder.c`, `scandisk_view.c`,
     `du_job` and `cp_job` users) return the error to a dialog or status
     line and leave no state behind. These processes hold a few threads,
     far below 64.
   - Desktop file transfers (`files/transfer.c`) wait for user answers, so
     they are not moved to the launcher spill.

## Host evidence

- `tests/host/proc/proc_test.c` `test_limits`: one process holds 33
  threads, which is the 17-thread desktop login census plus 16 on-demand
  jobs. On the old bound this fails at the 17th thread
  (`proc_test.c:756`). The 64-per-process exhaustion is still checked.
- `tests/host/desktop/startup_test.c` (linked with
  `-Wl,--wrap=pthread_create`): a login whose first three startup-worker
  creations are refused re-arms three times, shows no notice, then starts
  the worker, and the Run and StartUp programs launch. The retry bound and
  the reporting of other errors are also checked.
- `tests/host/desktop/thread_capacity_test.h`: with every thread slot
  refused, the CiukiDOS-mode staging job runs on the launcher spill. Before
  this change it was a `du_job` and failed with EAGAIN.
- `tests/host/abi_layout_test.c`: the oracle row for
  `CIUKI_PROCESS_THREAD_MAX` is now 64.

QEMU items to rerun: the DOS calibration set (`cal-*`) and `acc-t23`.
Neither may show `Startup programs unavailable`.
