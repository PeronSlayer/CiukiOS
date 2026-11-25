# fx-accinst — installer acceptance repair

Status: PARTIAL; Round 5 covers 37 completed original-image cases (12 pass, 25 fail). The genuine mapped-image limit in WinZip-SE/UT remains unresolved. Earlier fixes await acceptance reruns. Evidence image: `e1452a33f7c6458d8af79773a28190c0ca71a53879640b553ec810723f91e96e`, build `c4ceefb9bf5b007cab7f573946c6b149c6e73db2`. Host qualification does not establish a new passing guest image.

## Research and implementation decisions

Primary references checked before implementation:

- [Microsoft WinExec](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-winexec) and [Wine 10.0 kernel32/process.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernel32/process.c): retain the existing input-idle wait. The shellexec trace and COMPAT.INFO prove that the wait completed; the failure is the fixture's directory spelling comparison.
- [Microsoft CreateProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa) and [Wine 10.0 kernelbase/process.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/process.c): children inherit the caller's working directory unless another is supplied. Compare the directory actually selected by the parent, including native-layout view resolution.
- [Inno Setup LicenseFile](https://jrsoftware.org/inno-setup/documentation/topic_setup_licensefile.htm): a license page precedes destination selection. The saved screens and control records show Yes/No (2), and accept/decline radio buttons (3/4/5). Enter alone cannot accept these pages. The case now reaches the license page, chooses Yes or the acceptance radio button, then resumes the ordinary interactive wizard.
- [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format) and [Wine 10.0 image mapping](https://github.com/wine-mirror/wine/blob/wine-10.0/server/mapping.c#L687): certificates are unmapped file data. `get_image_params` does not validate the SECURITY directory to create an image mapping. The kernel snapshot and both mapping parsers now follow that rule, including malformed certificate pointers; original-file trust readers remain responsible for certificate validation. The DX9 failure is a loader-view limit, not missing media. The existing 32 MiB cap is unchanged, as are section/image bounds. The census and its negative fixture oracle reflect the mapping semantics.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc25_1.htm` and `wrkc25_3.htm`: DOS programs run in separate VMs with per-program settings. Preserve the existing DOS agent/VM architecture; inspect short-name metadata and guest path translation instead.
- [QEMU qcow2 format](https://www.qemu.org/docs/master/interop/qcow2.html): diagnostic reads of retained overlays use a small read-only L1/L2 walker, without booting, mounting, copying or changing any image. The temporary reader rejects encryption, compression and incompatible feature bits.

## Evidence audit

The directive's run directories are read-only. Failed copied-file checks are not proof that a file was not written: the retained overlay confirms FINAL.DAT and child.done for restart, COMPAT.LOG for relative-child, DLGTHREAD.TXT for wizard-thread, and W16.LOG/CC-six.TXT for Win16, under the initiating user's committed native Temp root. The report must also verify their bytes; in particular DLGTHREAD.TXT currently contains `OK 7 0`, so path repair alone is insufficient.

No QEMU, systemd scope, canonical image build, index/history mutation or diary edit is performed in this lane. Host ASan runs use the explicitly authorized sandbox workaround `ASAN_OPTIONS=detect_leaks=0`; the lead must rerun leak checking and H1 outside the sandbox.

## Causes and source history

Runs below are relative to the directive's read-only `build/test-runs/acc-installers/` directory. Every inspected completed run on the stated image is covered: 31 cases, 10 passing and 21 failing. Earlier retained runs use image `161aa55a...` and do not establish a passing baseline for these failures. The older family floors in `fx-instcensus.md` are H1 measurements, not passing runs of this guest acceptance suite. Consequently the commits below identify the introduction of the faulty source rule, or its later exposure; they are not claimed as a guest bisect between two qualified images.

| Cases / run IDs | Exact stopped or incorrect evidence | Cause, introducing source and repair |
| --- | --- | --- |
| restart `ed0e8eb2`; relative-child `f5d966ae`; win16-winexec-pe `2d6f1a77` | Exit 0 and restart handoff exist; only `disk.files` reports absent Temp outputs. The overlay contains the expected bytes under the committed account's Temp root. | `6e68524f4` authored the offline Temp expectations while disk checking omitted `delta.temp`; `54f592966` enabled layout 1, exposing the session-view mismatch too. Export layout/views/committed account roots in the inventory; resolve explicitly requested Temp files for the initiating uid and include Temp rows. Reject missing/wrong-owner mappings and wrong hashes. No guest API fix for these records. |
| wizard-thread `0f4132e4` | Exit 0; DLGTHREAD.TXT is `OK 7 0`, although the case expects `OK 7 1`. | In addition to the path error above, `d84b5198a` introduced a fixture race: EndDialog returns on the UI thread before the sender resumes from SendMessage and sets worker_done. Retain and wait for the worker handle before recording or judging completion. A deterministic host schedule reproduces the old failure. |
| shellexec-dir `214cb889` | Shell child exits 0; COMPAT.INFO says input-idle was awaited; COMPAT.LOG rejects cwd `C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp`. | `6e68524f4` introduced the literal `\WINDOWS\TEMP` child expectation, exposed by layout-1 activation `54f592966`. Pass the actual current directory selected by the parent, with quoting, to the child. Preserve the strict before-input-idle/after-exit checks. |
| dos-from-win32 `6a1757f7`; dos-pipe `3545f10d`; win16-winexec-bat `e710c8bc` | The agent starts; desktop returns `dos run ... result=-95` for disc programs/batches; agents exit 255. Pipe's expected `result=0` never arrives. | Read-only `px_file_info_get_locked` omitted its provider's existing short alias (`7b26d4d7b`); DOS_RUN began requiring that metadata in `178394ea8`. Return the actual alias on read-only providers, as on writable ones. No fabricated alias and no change to the DOS VM model. The production namespace host test fails before the fix and passes after it. The later bare COMMAND.COM run in the DOS case already reaches result 0; its eventual batch/output behavior still needs guest rerun. |
| inno2 `d43b27f5`; inno3 `3466bcba`; inno4 `002c2eb5`; inno5 `06e39523` | Wizard exhausts 40 Enter presses. Saved screens show a license page; serial control records confirm the acceptance controls. | `6e68524f4` introduced the Enter-only navigator. Inno 2 needs Yes; 3/4/5 need the acceptance radio button before Next is enabled. Add a bounded license-page wait and the corresponding mnemonic input, keeping interactive installation and the exit/file checks. |
| wise32 `57288bb5` | A 4,194,304-byte capture ends partway through a normal new file-probe line; thousands of complete, distinct file probes precede it. | The F0 runner cap originates in `8584fc71c`; the Wise case (`6e68524f4`) did not budget for these diagnostics. The error conflated total bytes and one unterminated line. Keep the default 4 MiB total and independent 4 MiB line bound, permit a validated 4–16 MiB acceptance budget, and give this case 16 MiB. Preserve all distinct diagnostics. A fake transport tests a successful >4 MiB capture and the default-cap refusal. Completion beyond the old capture requires guest evidence. |
| msi20 `b2d56437`; vb6-runtime `a2a758f1` | MSI wrapper/child exit 0 without a shown window (serial lines 992/1006); VB6 exits 0 at line 1058 without a shown window and installs five SYSTEM DLLs plus COM registration. | `6e68524f4` required UI and application-directory copies for every family. No mandatory UI step for these two redistributables. MSI verifies the already present Installer registration (`available`, not a claim of copied files); VB6 requires all five actual SYSTEM outputs and its registered class. No success shim or return-code relaxation. |
| msi-python24 `e12b9cc2` | `start pid=12 exe=C:\WINDOWS\SYSTEM\msiexec.exe` exists at line 866; no executable named python-2.4.msi can appear. | `6e68524f4` matched the package name as the process name. Match its registered MSIEXEC handler. The existing UI floor and completion gate remain; installing the original package is still a guest rerun. |
| dx81 `43e5f4ac`; is6 `37775729`; later isx2 `78aa400d` | Run returns ETIMEDOUT after a helper starts and reads D:, before a Win32 start record. Disc manifests contain the actual target. | `bf928b553` introduced the desktop helper's fixed 1.5 s deadline. Normal process creation now waits for the trusted helper's result or channel closure; the worker owns that wait and frame service continues. The explicit wait-for-program-exit path retains its existing bound. A host clock jump beyond 1.5 s fails before the fix and passes after it. |
| dx9c `b3c9e5c3` | `[proc] image refused reason=pe-view-limit file=62086456 view=62086456 limit=33554432` precedes ENOEXEC. Media are present. | `c61f18987` included the attribute certificate after the entire SFX overlay in the loader view; `9e9628984` introduced the mapping parser's certificate-bounds check. Exclude unmapped certificate/overlay bytes and align kernel/shared/census mapping semantics with Wine. The host snapshot tests a generated 64 MiB signed SFX with only an 8 KiB mapped stub, including unaligned e_lfanew; the old rule refuses it. |
| later is3-32 `93cf7ac5` | No desktop or installer starts. QMP log line 15 reports BLOCK_IO_ERROR, write, `No space left on device`; serial 757–765 shows ATA abort, durability read-only, account staging EIO and logon refusing read-only C:. | Host filesystem exhaustion while writing the test overlay. No CiukiOS introducing commit is established or implied. Keep the guest's protective read-only behavior; the lead must restore runner space and rerun. The installer itself was not exercised. |

Passing controls in the same snapshot: nsis2-authored, nsis3-authored, cab-sfx, iexpress, msi, progman, nsis2, wise-uplink, is5 and is-ar40. None of the Run errors inspected is explained by missing private media. No private media were copied into this worktree.

## Host qualification and remaining integration

Exact commands, results, red-before/green-after records and source links are in `build/codex/accinst-report.md`. The available acceptance tier passes 176 tests with one existing skip; two socket fixtures require an outside-sandbox run. Kernel core passes 9 tests (602025 mechanism checks); PE/census/loader/console passes 36 tests with six explicitly unqualified H1/Wine checks; namespace/evidence passes 32 tests; production file stack passes 32225 checks with zero final pages/pins/descriptors; ABI passes 5007 target/native checks. The readonly-metadata and delayed-launch host cases pass. Exact kernel target flags compile fdtable.c, posixpath.c and win32/pe.c. Both modified authored PE fixtures build.

The earlier repairs await lead review, a canonical build, LeakSanitizer/H1 checks outside the sandbox, runner disk-capacity checks, and the complete acc-installers rerun. Round 4 below adds a lead memory-contract decision for a newly completed WinZip-SE/UT case. This document does not mark those guest cases passing.

## Round 2 — helper endpoint ownership

Review timestamp: `2026-11-25T10:55:53+01:00`, obtained with `date -Is` before writing.
The completed evidence snapshot remains 31 cases (10 pass, 21 fail) on the original image.

The round-1 removal of the short helper deadline exposed an ownership defect in
`launch_execute`: the desktop retains `report[1]` until after receiving the
helper's report. If the helper exits without reporting, the parent's own
descriptor keeps the peer alive and the receive cannot reach EOF. The same
late-release pattern exists for the optional client endpoint. The source rule
is present in introducing commit `bf928b553`; this is a host review finding,
not a newly observed guest acceptance failure.

Primary research: the upstream Linux man-pages [pipe(7)](https://man7.org/linux/man-pages/man7/pipe.7.html)
specifies that every writer reference must close before a reader sees EOF,
and [close(2)](https://man7.org/linux/man-pages/man2/close.2.html) specifies final
reference release. Open Group close/pipe pages were attempted but returned HTTP
403. Repository comparison: ordinary `channel_recv` drains to EOF only when
its peer closes (`src/kernel/proc/channel.c`); `channel_fd_closed` preserves
inherited endpoints until final release; `launch_program` already closes its
parent copy after spawn. Decision: after a successful helper spawn, immediately
close and invalidate the parent's child-side descriptors. The helper retains
its inherited references. Spawn failure keeps the existing common cleanup.
Validate with a real nonblocking host pipe representing helper exit without a
report, then another launch proving that the launch lock was released. Keep
the delayed-success/frame-service regression.

Implemented the immediate parent-side release. The new EOF regression fails
before this change (`read` returns EAGAIN with the parent writer retained),
then passes and successfully starts another program after the failed helper.
All seven desktop adapter tests pass. The broader available regression run
passes 275 tests with seven existing H1/Wine availability skips; three sandbox
exclusions are recorded with exact lead reruns in the report. ABI checks pass
again (5007 target/native checks, 124 devctl commands, 127 desktop opcodes).
Both generated-suite freshness and validation pass for all 48 cases.

The existing installer-media oracle now explicitly permits the two proven
noninteractive redistributables while retaining their exit and installed-state
gates; output-path assertions no longer assume a private output digest exists.
No other installer gets a UI exemption. These two stale test assumptions were
reproduced before correction. The third excluded fixture check invokes the
i386 Open Watcom compiler, which terminates with SIGSYS in this sandbox.

The continuation's GPU/DRM port terminology has no associated code or upstream
port in this installer directive or the previous report's remaining list. No
GPU lane change or xddx interface is required by the installer repairs. There
is no owner decision pending. Guest acceptance after integration and the
outside-sandbox qualification remain; this lane is not marked complete.

## Round 3 — final implementation audit and host regression

Review timestamp: `2026-11-25T11:02:59+01:00`, read with `date -Is` before
writing. Read all 51 lines of the amended directive and all of AGENTS.md.
The read-only acceptance directory still contains the same 31 completed
results for the evidence image: 10 pass, 21 fail. No new guest evidence is
available to qualify the repairs beyond their original stopping points.

Audited the changed PE snapshot/parsers, read-only short-name metadata,
session-specific disk evidence, authored fixture synchronization and helper
endpoint lifecycle against the primary references above. Rechecked Microsoft
CreateProcess, WinExec and PE documentation, Wine 10.0 mapping/process source,
Inno LicenseFile, upstream pipe/close documentation, QEMU's qcow2 specification,
and the read-only Resource Kit sections. The repaired paths remain consistent
with those decisions. No additional implementation defect was identified;
no product or test source changed in this round. There is no GPU/DRM port or
xddx interface in this lane's scope or remaining implementation list.

The sequential available host regression passes 280 tests with seven H1/Wine
availability skips. Three tests are explicitly excluded for the already
recorded socket/Open Watcom sandbox restrictions. This run includes all seven
desktop adapter tests, eight accinst regressions, the production namespace
test (563 checks), kernel core (602025 checks), PE oracles, installer-media
oracles and the available acceptance runner checks. ABI again passes 5007
target/native checks, 124 distinct devctl commands and 127 desktop opcodes;
the i386 runtime probe remains unavailable with SIGSYS. The 48-case generated
suite is current and validates. Exact invocations and outside-sandbox reruns
are in the report's Round 3 section. LeakSanitizer remains unqualified.

No owner decision or cross-lane implementation interface is needed. Lead
review, outside-sandbox host qualification, canonical build and the full
48-case acceptance rerun remain. The lane is not marked complete while those
groups lack integrated-image confirmation.


## Round 4 — newly completed original-media cases

Review timestamp: `2026-11-25T11:12:10+01:00`, obtained from `date -Is`
before writing. Read all 60 lines of the amended directive and all of
AGENTS.md. The evidence directory now has **36 completed cases on the
original image: 12 pass, 24 fail**. This supersedes the earlier rounds'
31-case cutoff; it does not qualify a repaired image.

| Newly completed case / run | Evidence and cause | Disposition |
| --- | --- | --- |
| is6-mdk2 `c715a348` | All declared predicates and host observations pass; result ends `2026-11-25T10:02:04.165394+00:00`. | Additional passing control on the original image. |
| iexpress-aoe `508aa91e` | Serial 849 starts shell-launch pid 11; line 856 records a 981 ms optical open; line 859 is the Run ETIMEDOUT message, without a Win32 start. Read-only media has MSAoE.exe at LBA 1366, 24,786,864 bytes. Its section data ends at 24,779,776; the certificate is the last 7,088 bytes. | Same `bf928b553` 1.5-second helper deadline class already repaired and covered by delayed-success/EOF host tests. Add this exact case to integrated-image reruns. Media are present. |
| winzipse-ut `6dd8bfb8` | Serial 860 starts shell-launch pid 11; line 861 refuses `file=55647232 view=55647232 limit=33554432`; line 863 is ENOEXEC. The file is present at ISO LBA 5466. Its certificate directory is zero. The seventh section, `_winzip_`, has raw offset 27,648, raw and virtual sizes 55,619,584, RVA 45,056 and flags 0x42000040. SizeOfImage is 55,664,640. | **Unresolved:** the payload is mapped section data, not an overlay or certificate. The earlier certificate fix cannot admit it. The binding contract caps genuine loader views at 32 MiB. A lead memory-contract amendment is needed; no cap was silently raised and no section bytes were omitted. |

Two additional cases finished during host qualification and are included in
this same cutoff:

| Case / run | Evidence and cause | Disposition |
| --- | --- | --- |
| winzipse-rct `643e9336` | Shell helper pid 11 starts at serial 848; a 1,013 ms optical open is at 856; Run reports ETIMEDOUT at 860, with no Win32 start. The manifest and read-only xorriso extent lookup both locate RCTYCOON.EXE (19,596,288 bytes, LBA 2670). | Same repaired helper deadline (`bf928b553`); add this case to reruns. No missing-media finding. |
| vendor-jazz2 `7dd309a3` | All declared predicates and host observations pass; serial 2082 records installer exit 0; completed result ends `2026-11-25T10:10:49.908299+00:00`. | Additional passing control on the original image. |

The exact optical refusal rule originates in `713e12f51` (read-only file
size checked against CIUKI_ELF_BYTES_MAX). `c61f18987` replaces that blanket
file limit with the current loader-view limit and introduces the exact
`pe-view-limit` diagnostic. This is an established source origin, not a
runtime regression bisect: no earlier passing guest run of this case was
found, and the cited census floor is H1 evidence.

Header diagnosis used `xorriso -indev <retained ISO> -find / -name <entry>
-exec report_lba --` followed by a single positioned 65,536-byte read at
that LBA. No executable or payload was extracted, copied, executed or added
to this worktree. Only numeric layout facts are recorded here.

Primary research, checked before extending the regression:
[Microsoft PE section headers](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#section-table-section-headers)
define VirtualSize and SizeOfRawData as image section sizes. Wine 10.0's
[get_section_sizes](https://github.com/wine-mirror/wine/blob/wine-10.0/server/mapping.c#L468)
and [image mapping/protections](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/virtual.c#L2720)
retain a readable section with those dimensions. Discardable flags do not
turn that section into an unmapped overlay. The repository agrees about
section membership: image_pe_view includes every raw section, and
image_section_create seeds its raw bytes before publishing the section.
The existing contract's Accepted images and q3exec sections explicitly
bind the snapshot view to 32 MiB. Decision: preserve those semantics while
reporting the admission limitation honestly.

The retained run does provide a measurement for the 512 MiB qemu-t23
profile: serial line 40 has 523,772 KiB usable RAM; snapshot 2, line 564,
has NORMAL usable 126,944 pages, free 108,356, reserved 768, low 3,967 and
high 7,934 (4 KiB pages). Free NORMAL is 423.265625 MiB, reserved is 3 MiB,
and the high watermark is 30.9921875 MiB. This is a pre-launch observation,
not a peak measurement of multiple concurrent snapshot/image copies. No
corresponding 128/256 MiB workload peak is established. Raising the shared
ELF constant would change native executable admission too; a PE-specific
memory policy must account for immutable snapshot storage, image seeding,
cache retention, rollback on low memory and supported smaller profiles.

Extended the generated snapshot regression with two otherwise identical
unsigned layouts: a large file with an 8 KiB loader view passes; declaring
the payload as a readable discardable section makes the same-size file
exceed the current limit and return ENOEXEC. Both release all pages and
read at most the initial 64 KiB. This is a boundary guard and reproducible
unresolved refusal, **not a passing installer or a WinZip fix**.

No GPU/DRM or xddx interface is involved. The pending technical decision is
for the lead to supersede the explicit 32 MiB PE-view contract with an
admission/backing policy that supports this 55,647,232-byte view while
preserving the native ELF limit and low-memory behavior. LeakSanitizer/H1
restrictions are separate verification exclusions and require no decision.
Exact host results and lead reruns are in the report's Round 4 section.

Round 4 host qualification passes all eight focused accinst tests, then
280 available regression tests (seven H1/Wine skips, three explicit
socket/Open Watcom exclusions), ABI's 5007 checks/124 devctl commands/127
opcodes, and generated-suite freshness/validation for 48 cases. No product
code changed in this round; the only code addition is the snapshot boundary
regression. No ABI or public SDK header changed. The new refusal is not
resolved by those host passes. The complete failed-case rerun list has grown
from 21 to 24 with iexpress-aoe, winzipse-ut and winzipse-rct.


## Round 5 — additional timeout evidence and memory ownership

Review timestamp: `2026-11-25T11:17:45+01:00`, obtained from `date -Is`
before writing. Read all 69 directive lines, including the latest amendment,
and all of AGENTS.md. The original-image cutoff now includes **37 completed
cases: 12 pass, 25 fail**. No new-image guest result is claimed.

The newly completed `vendor-ta` run `19c5979f` ends at
`2026-11-25T10:12:31.754640+00:00`. Serial 867 starts shell-launch pid 11;
serial 875 is the Run `Connection timed out (110)` error. No Win32 start
appears before the runner stops. The manifest and independent read-only
xorriso extent query both locate the requested executable (LBA 33,
21,540,864 bytes). It belongs to the already repaired 1.5-second helper
deadline class (`bf928b553`, reconfirmed by git log -S), not missing private
media. Add `acc-installer-vendor-ta` to the prior 24 failed-case reruns.
The full 48-case suite remains the integration gate.

Traced the actual WinZip-SE/UT memory ownership to make the remaining
handoff concrete. `w32_image_cache_exec_open` holds the immutable source
snapshot while creating the pristine section, then closes the source on a
successful cache fill; cached spawn retains/maps the entry instead of
copying the whole source to user memory. Its fallback can retain the
ordinary snapshot and create the additional read-only user source via
`w32_loader_snapshot`. A corrected PE admission policy must cover both.

A positioned 64 KiB header read of the retained WinZip ISO, with no payload
extraction, permits static allocation accounting: 13,586 snapshot data pages
plus 14 index pages (55,705,600 bytes), and 13,589 header/section seed pages
(55,660,544 bytes). Their simultaneous **106.20703125 MiB** total is a lower
bound, not a measured peak. Section page/protection arrays add 108,720 bytes
before allocator rounding; other memory, page tables and the uncached
source copy are excluded. Cached retention already has a separate
`min(32 MiB, usable/8)` idle budget. Raising the shared ELF constant cannot
serve as a complete PE admission/backing design.

The remaining lead amendment must specify PE backing/addressability and
commitment/rollback for `file_image_open_keyed_as`/`file_image_open_as`,
`image_snapshot`/`image_fetch`/`image_store`, `image_section_create` and the
cached/fallback source paths, while retaining native ELF admission. The
Round 4 profile measurements and this allocation accounting are available;
128/256 MiB workload peaks remain unqualified. No GPU/DRM/xddx interface
or public ABI change is required by the current installer diagnosis.

Rechecked the primary Microsoft PE/CreateProcess/WinExec, Wine 10.0 mapping
and process, Inno LicenseFile, upstream pipe and QEMU qcow2 references listed
above. Also read the Resource Kit `wrkc28_4.htm` Memory Paging section beside
the existing `wrkc25_1.htm`/`wrkc25_3.htm` DOS VM/program settings references.
The requirement to preserve real section data remains; repository eager
copy costs do not describe Windows 98's demand-paged implementation.

No product or test code changed in this round. The focused sequential
ASan/UBSan run at niceness 19 passes nine tests, including helper delay/EOF
and the snapshot/fixture/evidence regressions. The generated 48-case suite
is current and validates. Exact commands/results, primary links, the
concrete memory-policy interface handoff and outside-sandbox leak/H1 reruns
are in the report's Round 5 section. No H1 gate was invoked here, and
LeakSanitizer remains unqualified under the authorized sandbox override.
No public header changed, so the ABI/reference generation integration rule
was not triggered. No QEMU, image build, systemd scope, diary edit, private
payload copy, new panic path or git index/history mutation occurred.

The lane is not complete: the genuine mapped-image refusal still needs
its lead memory-contract amendment/implementation, followed by review,
outside-sandbox qualification, canonical build/hash and all 48 guest cases.
Sandbox restrictions alone do not require a decision.


## Round 6 — snapshot allocation and I/O failure cleanup

Review timestamp: `2026-11-25T11:24:05+01:00`, obtained with `date -Is` before writing.
Read all 78 directive lines and all of AGENTS.md. The original-image
snapshot is unchanged: 37 completed cases, 12 pass and 25 fail. No new
completed case or integrated-image result is available at this cutoff.

Added deterministic failure injection to the generated snapshot host test:
a 192 KiB mapped view in a virtual 64 MiB source fails separately at all
49 physical-page allocations and all three positioned reads. Every attempt
must return ENOMEM/EIO exactly, release all tracked data/index pages using
the production close path, and permit an immediately successful retry.
This qualifies snapshot construction/release; the harness does not exercise
the full namespace opener, image cache, or process-publication rollback.
No product change or new repaired guest defect is claimed.

Rechecked [Microsoft PE sections](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#section-table-section-headers),
[Wine 10.0 mapping](https://github.com/wine-mirror/wine/blob/wine-10.0/server/mapping.c)
and the read-only Resource Kit `wrkc28_4.htm` Memory Paging section.
The repository's eager snapshot owns its pages until image_close, including
partially constructed snapshots on failure. Real mapped section bytes must
remain image data. The new test does not resolve WinZip-SE/UT admission or
replace the explicit 32 MiB Accepted images/q3exec policy. The lead still
needs to specify PE-specific admission/backing with cold/fallback commitment,
rollback and qualification on smaller supported memory profiles. The exact
interface analysis and allocation lower bound remain in Round 5.

The sequential ASan/UBSan host regression passes 49 tests, including the
new 52 failure positions and retries, all accinst/native-path/evidence,
namespace, seven desktop adapter and nine kernel-core tests. Kernel core
reports 602025 mechanism checks. The generated 48-case suite is current
and validates. Exact commands/results, primary links, the complete
25-case failed rerun list and outside-sandbox LeakSanitizer/H1/socket/Open
Watcom commands are in the report's Round 6 section.

No H1 gate or i386 runtime probe ran this round. Sanitized tests used the
explicitly authorized detect_leaks=0 sandbox override; tracked sanitizer
policy was unchanged. No ABI/public SDK header, vendored code, new panic
path, private payload, image build, QEMU, systemd scope, diary or git
index/history change was introduced. Lane completion still requires the
memory-policy implementation and integrated-image evidence.


## Round 7 — unchanged evidence and implementation audit

Review timestamp: `2026-11-25T11:29:45+01:00`, obtained with `date -Is` before
writing. Read all 87 directive lines and all of AGENTS.md. All completed
original-image results were reread: still 37 cases, 12 pass and 25 fail.
The per-case result/reason listing is in `build/codex/accinst-round7-evidence.log`.
No integrated-image evidence or new regression-bisect baseline is available.

Audited helper waiting/endpoint ownership and the kernel/shared/census PE
mapping consumers against the primary sources cited in the report's Round 7
section. No additional independent code defect was identified; product and
test code are unchanged this round. Microsoft PE and Wine 10.0 retain real
mapped section data. The local Resource Kit Memory Paging passage describes
demand paging; it does not make this repository's eager snapshot/seed copies
free or authorize omitting the WinZip section. The existing 32 MiB admission
rule remains binding. The exact remaining PE-specific memory-contract handoff
and lower-bound accounting are unchanged from Round 5.

Sequential ASan/UBSan host regression at niceness 19 passes 49 tests in
47.241 s, including all selected previous repairs, all 52 injected snapshot
failures and retries, namespace, desktop and kernel-core tests. The generated
48-case suite is current and validates. Exact commands, results, primary
source links and outside-sandbox reruns are in the report's Round 7 section.
H1 gates were not run; the authorized caller detect_leaks=0 remains explicitly
unqualified for LeakSanitizer and requires no decision. No ABI/public header,
vendor inclusion, panic path, private payload, QEMU, image build, systemd scope,
diary or git index/history change occurred. Lane completion still requires
the PE memory-policy implementation and integrated-image acceptance.


## Round 8 — expanded available host qualification

Review timestamp: `2026-11-25T11:34:05+01:00`, read with `date -Is` before
writing. Read AGENTS.md and all 96 directive lines. All completed results
for the original image remain unchanged: 37 cases, 12 pass and 25 fail.
The per-case listing is identical to Round 7 and saved in
`build/codex/accinst-round8-evidence.log`. No repaired-image pass is claimed.

Reviewed the snapshot admission and helper endpoint ownership code against
Microsoft PE/CreateProcess/WinExec, Wine 10.0 mapping/process code, Inno's
LicenseFile documentation, upstream pipe/close semantics and QEMU's qcow2
specification. Read the supplied Resource Kit's relevant application and
Memory Paging ranges. Links, exact commands and results are in the report's
Round 8 section. No new independent defect was identified; product and
test source are unchanged. The PE-specific memory-contract dependency for
the real 55,647,232-byte mapped view remains as specified in Rounds 4–5.
No GPU/DRM/xddx interface is required by these installer paths.

Sequential ASan/UBSan host qualification at niceness 19 passes 67 mechanism,
PE/census/fixture and console tests without skips, followed by 176 available
acceptance-runner tests with one existing opt-in Wine skip. Only the two
previously documented socket-EPERM methods are excluded from that latter
invocation. All 48 generated cases remain current and valid. H1 and the
i386 runtime probe were excluded; the authorized caller detect_leaks=0
does not qualify LeakSanitizer. Exact outside-sandbox commands are in the
report. No ABI/public header, vendoring, panic, private payload, QEMU,
image build, systemd scope, diary or git index/history change occurred.
The lane remains partial pending the memory contract/implementation and
integrated-image acceptance evidence.
