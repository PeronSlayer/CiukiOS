# Program launch and DOS text session contract

Implementation date: 2026-11-03 (host clock checked before recording).

Sources checked before implementation:

- Windows 98 Resource Kit, Chapter 25, local read-only `build/rskt/wrkc25_3.htm`: application working directory defaults to the image parent; explicit Program settings control working directory, fast paste and exclusive mouse.
- [IShellLink::Resolve](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-resolve): local name/identity search heuristics, bounded resolution, and explicit update semantics. Distributed NTFS tracking is outside this implementation.
- [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats): OEM bytes and UTF-16 text are distinct representations; CRLF is the clipboard line separator.
- [GNU spawn documentation](https://www.gnu.org/software/gnulib/manual/html_node/posix_005fspawn.html): child setup occurs before execution, independently of the parent's cwd.
- [FreeDOS NLS implementation](https://github.com/FDOS/kernel/blob/master/kernel/nls.c): active code page belongs to the guest NLS package. The checked-in unified binding currently validates country 1 / CP437; a desktop keyboard layout is not evidence for a guest page.
- [Microsoft OEM mapping tables](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/): CP437 and CP850 conversion tables.

Decisions: preserve the existing 32-byte spawn request, add a sized extension for child cwd, and resolve it as the unpublished child after inheritance. Never change the desktop cwd. DOS startup carries executable, argument tail and cwd separately, obtains each real FAT alias from file metadata, and preserves profile policy. Recovery is local and bounded, refuses ambiguous candidates and reports repair separately from persistence. Clipboard conversion validates the entire payload before queueing, uses guest-selected page metadata and reports unsupported/unrepresentable conversion without substitution. All paste entry points share the same queue, pacing, suspension and cancellation behavior. No new panic path.

The checked-in FreeCOM `include/command.h` defines 256 bytes of internal
command storage and 126 bytes for the external command tail. [Upstream
header](https://raw.githubusercontent.com/FDOS/freecom/master/include/command.h)
confirms these limits. Explicit startup rejects oversized input rather than
allowing interactive truncation; an argument tail includes its separating
space. The 96-character legacy profile bound is retained separately.

The owner-only `CIUKI_DOSVM_SESSION` operation returns the bound guest's NLS
page and current CDS directory through the existing text transfer record.
TEXT and CLIP_REQUEST include page metadata in formerly reserved words;
the 136-byte command is unchanged. The old 32-byte spawn request is also
unchanged; its 36-byte extension has a separate cwd pointer. The child cwd
is resolved with normal traversal authorization before image initialization
and publication. A failing cwd discards the unpublished child.

Lead follow-up checked on 2026-11-04 at 00:30 CET after reading `date -Is`:

- The beta guest stays US CP437. Retain and test the CP850 engine without
  changing guest NLS/font/filename enablement.
- Resource Kit Chapter 25, Changing PIF Files and Setting Properties, makes
  the DOS shortcut's Program settings its launch configuration. The lead
  selects explicit executable/arguments/Start in over saved profile defaults.
  Batch, memory, video and input policy remain applied; saved defaults remain
  intact. Only an MS-DOS-mode reboot profile retains its explicit desktop
  startup refusal and existing message.
- Rechecked Microsoft's IShellLink::Resolve Remarks and SLR_UPDATE: accepted
  moved-target resolution updates the shortcut file. The worker asks on the
  desktop thread, waits without blocking input, then re-reads the source to
  refuse stale edits/deletion. A synced temporary write and atomic rename
  precede launch. No callback, cancellation, ambiguity, incomplete search,
  stale source and failed temporary writes do not publish a repair. The
  published file is flushed too, matching shortcut Properties writes; a
  post-rename flush failure refuses launch but can leave the accepted
  replacement visible. Existing launch
  authority checks still run after resolution.
- Recovery stays on the original volume (128 directories, 2048 entries and
  three-second search deadline, excluding user response time), without
  distributed tracking. Native directory metadata omits device identity, so
  the search obtains stat metadata before comparing identity or traversing
  a directory. No guest code-page enablement, image or runtime claim follows
  from these host checks.

Drive namespace recheck: `src/kernel/vm/dos_file_vm.c:unified_mount_view`
provides private guest C:, host C: as guest D:, and the first mounted
removable host volume as guest E:. Startup preparation now obtains the same
mounted-removable snapshot through `/dev/media`, maps those guest letters,
and refuses a host volume absent from this guest view. FAT aliases come from
that original native volume's metadata. The separate native profile key keeps
the existing PIF/preferences identity when the guest executable letter changes.
The game-catalog command path on private C: remains its separate existing path.

Target compile recheck (2026-11-04 at 00:36 CET, after `date -Is`) uses the
SDK's i686/Pentium Pro flags and 4096-byte frame limit on the touched native
units, without building an image. It found and corrected excess stack scratch
in the native shortcut fallback, a non-SDK errno in stale-edit refusal (use
EBUSY), and feature-macro include ordering in folder.c. The final target
compilation passed; exact commands are in the implementer report and log.

Desktop integration follow-up: the complete host desktop module passes
(37 tests, three existing built-payload skips). The DOS lifecycle replay's
idle clipboard stand-in includes the new policy/focus/error interfaces, and
the app replay's virtual kernel includes the cwd-spawn interface. That replay
supports inherited cwd only and explicitly refuses a supplied cwd; real child
and kernel fixtures provide the explicit-directory evidence. The shortcut
resolver's cleanup is written as separate statements so both GCC and Clang
accept it under warnings-as-errors. No sanitizer setting changed. The ABI
section still passes 3588 layout checks before this sandbox's LeakSanitizer
ptrace failure; its shutdown result remains blocked, not green. Exact commands
and logs are recorded in `build/codex/fx-os-session-report.md`.

Review follow-up (2026-11-04, host clock checked with `date -Is`):

- The launch-vector temporary now derives its capacity from `launch_argv`.
  The real child fixture enters through `desk_task_launch_args` before
  snapshotting nine arguments, exercising the previously overflowing slots.
- Both icon extraction and Win32 `IPersistFile::Load` recognize CIUKLNK4's
  72-byte header. Load/Save retains its 32 identity bytes; changing the
  executable invalidates that identity. Desktop encoding, Win32 persistence,
  desktop decoding and icon extraction share round-trip fixtures for both
  versions, including truncated/invalid records and custom/target icons.
- Resource Kit Chapter 25's saved per-program configuration remains keyed
  by the original executable path, including spaces, within the existing
  96-character profile limit. Actual FAT aliases and guest drive translation
  affect startup commands only. A Properties-save-to-launch test rechecks
  saved memory, mouse, execution and MS-DOS-mode policy on both paths.
- DOS alias/cwd/media metadata is prepared before the launch worker takes
  the publication lock. The input loop consumes only completed startup
  values. Delayed metadata in the host fixture leaves input polling active.
- Rechecked the linked Microsoft `IShellLink::Resolve` remarks: nested
  links use the same cancellable worker, search budget, repair question and
  persistence checks as outer links. Synchronous metadata-only chain reads
  do not initiate searches or publish repairs. An explicit record naming
  another link retains its arguments/cwd according to the chain policy.

The source decisions above preserve the previously researched OEM/Unicode
clipboard distinction and the guest-selected CP437 beta policy; the CP850
engine remains covered without enabling it in the guest. Exact follow-up
commands, outcomes and sandbox limitations are recorded in
`build/codex/fx-os-session2-report.md`.
