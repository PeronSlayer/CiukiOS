# fx-acc18b: DOS removal refresh and browser Save

## Research and implementation decisions

The supplied img18 results identify image SHA-256
`02312b0ed1aeaad0738c95d1bb639b10e6a6727ae9f846dfd7bdfc157272208a`.
The DOS removal returns success, followed by an inventory with `result=-16`.
The browser completes the 1,024-byte download, but its QMP transcript contains
no keyboard input: the acceptance runner waits before performing a step's
actions, and the Save step waits for the result of its own unsent actions.
Keep the Save/hash/reopen requirements and split input from result waits in
all affected download cases, without changing runner semantics.

Primary sources checked before implementation:

- Microsoft Windows 98 Resource Kit, chapter 25, `wrkc25_2.htm`, sections
  "Using Add/Remove Programs with Win32-based Applications" and "Removing
  Applications", and chapter 31, `wrkc31_10.htm`, Add/Remove troubleshooting.
  Read from the owner's read-only `/home/peronslayer/Desktop/CiukiOS/build/rskt/`.
  Registered programs use their uninstall information; DOS directory removal
  is distinct. Preserve CiukiOS's documented DOS discovery extension.
- [Microsoft Uninstall key documentation](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key):
  retain registration-based Win32 inventory and `UninstallString` handling.
  The Control Panel and desktop both query the kernel's shared catalogue;
  its deliberate concurrent-query EBUSY must be retried with bounded worker
  sleeps, never converted to an empty successful inventory. Removal itself
  must retain its immediate busy refusal.
- [RFC 6266 sections 4.2–4.3](https://www.rfc-editor.org/rfc/rfc6266.html#section-4.2):
  preserve attachment promotion and filename sanitisation for every MIME type.
- [RFC 9110 section 8.6](https://www.rfc-editor.org/rfc/rfc9110.html#section-8.6)
  and [RFC 9112 sections 6.3/7.1](https://www.rfc-editor.org/rfc/rfc9112.html#section-6.3):
  preserve streamed length/chunk framing, incomplete-body rejection and quota.
- [NetSurf upstream](https://source.netsurf-browser.org/netsurf.git/) and the
  [official pinned 3.11 source release](https://download.netsurf-browser.org/netsurf/releases/source-full/netsurf-all-3.11.tar.gz):
  checked the local pinned `desktop/download.c` callback/context lifecycle.
  The source viewer is inaccessible through the browser tool. The frontend
  must retain the Save worker and staging ownership contract.

The toolkit's production `dialog.c:finish` clears the dialog before emitting
`DU_EV_DIALOG`, with the accepted path in `event.text`. NetSurf currently
reads cleared dialog storage. Exercise actual keyboard input and toolkit
completion rather than populating that storage and injecting callbacks.
Audit every NetSurf dialog consumer of this same payload contract.

The audit also found that the common picker returns typed absolute drive
paths unchanged, while download storage requires the native namespace.
Translate C: to `/`, and other letters to `/mnt/<letter>/`, at the frontend
boundary, as the existing native file adapters do. Bound the converted path
and preserve the normal filesystem permission checks and Save retry state.

No memory-policy, ABI or public SDK header change is required. Host proof and
the remaining native acceptance commands are recorded in
`build/codex/fx-acc18b-report.md`; native runtime evidence remains the lead's
responsibility.

## Host results

- The final focused management/SDK/uninstall/runner checks pass: 30 tests.
  The old catalogue callback fails the new transient-EBUSY regression; all
  five games pass bounded retries, persistent refusal, hard error and
  immediate busy-removal controls with the correction.
- The final offline browser/storage/runner checks pass: 11 tests, including
  12 disposition/storage response replays, nine size/explicit/empty modes,
  real keyboard Save/Cancel, drive-path/default-name Save, independent hash
  readback, stalled-I/O cancellation and worker cleanup. The largest observed
  streaming realloc is 4 KiB. These seams do not qualify native TLS or UI.
- Sequential negative controls restore the original recipes (seven causal
  ordering failures) and the original cleared-dialog Save read (15 failing
  Save replays). Renderable documents and empty Cancel still pass the latter.
- The complete host groups were run and are not green. This sandbox denies
  loopback sockets and LeakSanitizer's ptrace operation. Sanitizer settings
  were preserved. The Control Panel multimedia golden also differs on a
  renderer whose inputs exclude both changed production files; no golden
  was changed. Exact results and commands are in the implementation report.

The lead must rerun the unrestricted host groups and the specified native
acceptance cases on the canonical integrated image. No OS image build,
QEMU run, hardware validation or diary change was performed here.

## P2 review follow-up: callback discovery

The callback audit now has its own discovered unittest,
`BrowserDownloads.test_offline_callbacks_and_dialogs`. It selects the harness
with an explicit argument; `CIUKI_DOWNLOAD_OFFLINE_CALLBACKS` is no longer
required or consulted. The acceptance replay and real HTTPS tests remain
separate. Ordinary discovery executes the default-name Save, drive-path
content readback, Open/proxy payload, cancellation and worker cleanup checks.

The filtered discovery and 11 focused tests pass. Complete download discovery
runs eight tests: five pass, including the callback audit; HTTPS fails on
socket EPERM and two ASan tests fail at LeakSanitizer's ptrace restriction.
The seven runner tests have six passes and one HTTPS socket EPERM error.
Leak detection is unchanged. Exact commands and results are in the updated
implementation report. This closes test wiring P2; native qualification and
the review's other coverage gaps remain as recorded there.
