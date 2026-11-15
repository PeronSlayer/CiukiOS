# Integrated security and Win32 host failures

The fx-img52-sw directive lists integration failures from the security and
Win32 host suites. Its complete text contains no amendments, lead notes or
named external sources. This record documents the primary-source checks
before implementation; the command-by-command results belong in
`build/codex/fx-img52-sw-report.md`.

* [Microsoft SetWinEventHook](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook):
  out-of-context delivery is asynchronous, ordered and requires the registering
  thread's message loop. The merged `user32/winevent.c` implements queued
  delivery; the older dialogs fixture assumes synchronous callbacks. Preserve
  production semantics and update the host broker/message-loop fixture.
* [Microsoft SHGetSpecialFolderPathW](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetspecialfolderpathw)
  and [CreateDirectoryW](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createdirectoryw):
  folder creation is requested explicitly, and an existing directory produces
  ERROR_ALREADY_EXISTS. The merged document redirection path needs wide file
  operations; older identity and installer fixtures omit these boundary calls.
  Extend the fixtures rather than remove the production Unicode support.
* The account fixture combines the enlarged `ACCT_AUTH_BODY_BYTES` with a
  version-2 header. `apps/accounts/protocol.c` intentionally accepts that size
  only with version 3 (the accounts Unicode/password merge). Send version 3;
  retain decoder validation and blank-password authentication coverage.
* The service-record C oracle emits `W32 service records:` while its Python
  wrapper requires an obsolete `fx-t26` prefix. Match the existing oracle.
* [Microsoft KEYBDINPUT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-keybdinput)
  specifies VK_PACKET key messages for KEYEVENTF_UNICODE, with WM_CHAR posted
  by TranslateMessage. [SendInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput)
  preserves input order. After updating the event fixture, the real edit test
  produces `!ci` instead of `ci!`: `inject.c` posts an unpaired Unicode
  character ahead of earlier keys' deferred text. Queue VK_PACKET down/up
  and use USER's existing TranslateMessage text queue; check both the key
  messages and absence of WM_CHAR before translation.
* [Microsoft DLL search order](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-search-order)
  requires dependent DLLs to be loaded too. The Mesa OpenGL merge imports
  Wine's CRT; the GL loader oracle must stage the qualified real providers
  through `upper_dlls.stage_reused`, as image staging does. Preserve its hash
  and overlap checks. [Wine 10.0 MSVCRT exports](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/msvcrt/msvcrt.spec)
  are the upstream export reference.
* The Half-Life reboot fixture recreates `block_cache` but only reinstalls
  `refresh_partition`, losing the newly required nonblocking
  `partition_current` predicate. Reinstall it on reboot as at initial setup;
  retain the zero-transaction hot-hint and raw-invalidation assertions.

Missing Wine Help build outputs and an older NetSurf host executable are build
prerequisite failures, not evidence against the viewers. Do not replace the
viewers, suppress dependency validation or manufacture passing runtime results.
LeakSanitizer restrictions must remain visible; leak detection stays enabled
where the repository test enables it.

The existing integrated Help output passes `wine_help.verify_candidates` with
the current source pins, patch hashes, overlay hashes and PE hashes. The
qualified upper PEs also match the current `config/wine-upper.json`. Tests can
read those existing outputs without rebuilding or changing them. The Help
lane's NetSurf host browser implements the required print sink and its recorded
`port/chrome.c` hash matches this worktree.

The lead's original GL compositor log reports a real 10,456-byte allocation
leak at `desk_shell_enable`. The shared desktop fixture's `cleanup` frees shell
icons/background but omits `d.sh.autoplay.workspace` before the next
`desk_init` overwrites the pointer. That file is explicitly outside this
directive's write scope. A one-line cleanup patch is supplied separately in
`build/codex/fx-img52-sw/desktop-cleanup-proposal.patch` for the desktop lane;
do not change production allocation policy to compensate for fixture cleanup.
The sandbox's separate ptrace failure prevents a fresh leak verdict here;
[LLVM's LeakSanitizer implementation](https://github.com/llvm/llvm-project/blob/main/compiler-rt/lib/lsan/lsan_common.cpp)
reports inability to stop/inspect threads as a fatal diagnostic, distinct from
an actual allocation-leak report.

The full-suite audit exposed fixture state left by the initial GL fix:
copying qualified Wine providers into the shared core directory leaves extra
PEs that the next core rebuild correctly rejects. Build/stage that test's
store in its own temporary model root and keep the shared core untouched.

The full suite also exercises caches reached through symlinks.
[Python's Path.resolve documentation](https://docs.python.org/3/library/pathlib.html#pathlib.Path.resolve)
specifies that resolution follows symlinks. Resolving only the configured
protected roots loses their logical ancestors: the local `build/win32` then
appears unrelated to an upper cache stored in another worktree. Protect both
configured absolute paths and resolved filesystem paths, including ancestors
and descendants. Check this with isolated symlink fixtures as well as the
existing production-cache test. Audit output belongs in a local metadata view
of the upper cache; its pinned PE/source/object directories remain read-only.
