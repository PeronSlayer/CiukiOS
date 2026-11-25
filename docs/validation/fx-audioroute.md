# AC'97 routing and admission validation

Contract and primary-source decisions: [fx-audioroute](../design/fx-audioroute.md).
Linux v6.12 is the existing audio pin. Complete reference units, a deterministic
selected-source archive, SHA-256 pins, original notices and the native adaptation
inventory are in `third_party/linux-audioroute/`.

## Implementation

- AC'97 matches all 23 upstream controller IDs. New Intel IDs use the upstream
  ICH4 layout except 440MX, AMD uses the Intel layout, and the three new MCP
  IDs use DEVICE_NFORCE. The owner-directed baseline scope supersedes the
  f1-107 generation refusal; the test records that change explicitly.
- ICH6/7/ESB2: read-only, temporarily leased UC RCBA register page; D30IP
  audio pin checked against PCI configuration; that pin's D30IR selects PIRQ
  A-H; LPC config bytes select the PIC line; ELCR proves level triggering.
  Disabled/all-ones/reserved routes, wrong topology/bridge, RAM aliases,
  failed resource claims and failed mappings refuse admission. 6300ESB stays
  D31:F5/PIRQB. The modem sibling check now covers D30:F3 as well as D31:F6.
- AMD: complete amd756 nibble read decoder, with the AMD-8111 746b router
  addition established by AMD data sheet 24674. A BIOS $PIR table must match
  router identity, device/pin and IRQ bitmap; the assigned line must agree
  with config 56h/57h and ELCR. Router lookup permits the PM/SMBus function.
- 440MX: playback PCM/BDL and capture PCM/BDL use UC direct-map pages. The
  kernel service validates all targets and aliases before mutation, preserves
  CR0 and unrelated PTE bits, flushes caches and invalidates global translations.
  DMA-zone PTEs stay 4 KiB from boot (at most 12 KiB of extra tables versus
  PSE); kernel PDEs remain shared and immutable. Invalid PAT layouts refuse
  the transition. Restore WB after stop proof and before PMM release; a
  restoration failure retains pages and ownership. Unproved stops retain UC.
- VIA 3059 accepts every revision byte; 40h still uses the VT8233A channel,
  and unknown revisions use VT8233. The ledger covers every revision.
- Crystal and shared Linux DRM now have credits/About rows, release source
  classifications and CD source includes. Crystal's firmware provenance and
  ESS's WHENCE "Licence: Unknown" are preserved without a new licence claim.

No public ABI/SDK record or panic path is added. The complete upstream controllers are
now selected through the production provider described in Round 4. Original
source bytes remain unchanged; generated copies retain the six recorded bounded
adaptations. The headless services implement the native fixed-rate stereo API.

## Host evidence

Commands, final results and exact external reruns are recorded in
`build/codex/audioroute-report.md`. All host test invocations use `nice -n 19`.
ASan/UBSan run with `ASAN_OPTIONS=detect_leaks=0` under the explicit sandbox
instruction; LeakSanitizer and i386 H1 require the lead's external reruns.

The audio runner's 20 groups passed, including the Crystal/Maestro3 upstream
models and nm namespace checks. A final rebuilt audio model checks the last
route bounds changes. The independent admission oracle reads the pristine
upstream table, exhaustively compares all IDs for its five vendors, checks
layout/classes and verifies source/archive hashes. Routing fixtures cover all
four pins × eight PIRQs on each of eight Intel LPC variants, remapped E-H,
negative route/mapping/lease/identity cases, AMD's four nibbles on four router
IDs and all VIA revision bytes. 440MX fixtures cover every partial playback
allocation and UC setup fault, normal capture close/reopen, copied samples,
stop quarantine and failed WB-restoration retention of pages/pins/claims.

The production page-table fixture checks shared PDEs, atomic alias refusal,
CR0/cache/TLB transitions, invalid PAT and read-only pages. The MTRR fixture
and both normal/strict production memory-ledger fixtures pass. Changed kernel
units also compile with the canonical i686 flags without building an image.
The lane-specific inventory checks pass; repository-wide inventory still has
unrelated pre-existing missing registrations, listed in the report. The new
source directory is intentionally untracked until lead integration, so the
tracked-only release-inventory equality check also requires that integration.

## Evidence still required

| Piece | Evidence tier |
| --- | --- |
| Leak-free host execution | lead rerun with LeakSanitizer enabled outside sandbox |
| i386 H1 Win32 audio adapter | lead external H1 gate; not run in sandbox |
| Boot and regression acceptance on a canonical image | lead build and allowed acceptance gates; no image produced here |
| Intel/AMD/nForce/VIA firmware route and shared INTx behavior | actual boards or tester logs with controller ID, IRQ and silent DMA proof |
| 440MX erratum relief, playback and copied capture | actual 440MX board/tester; a register/cache host model does not establish audibility |
| Analogue output, input, amplifier/mixer and resume | per-board/tester evidence; host fixtures do not raise hardware support tiers |

The ledger remains at `implemented` with zero invented evidence entries.

## Round 2

The continuation audit found that both admission paths treated an ELCR
read of FFh as level-triggering proof. Intel ICH6/7 sections 10.4.10–11
define fixed-zero bits in both ELCR banks, so this is an invalid register
image. Both paths now refuse it before audio activation. The shared PCI
path also refuses an oversized result from its byte-read callback.

The AMD fixture now uses the production BIOS-table scan and checks four
router IDs × four pins × four links × all 16 IRQ assignments, including
zero/FFh ELCR refusal. Both banks of both routing paths are checked over
all 256 ELCR byte values. Existing device models now return F8h/DEh for
valid level settings; using FFh as a convenience fixture value would conceal
this failure. The complete audio runner, memory fixtures, inventory tests
and target compilation are rechecked as recorded in the report's Round 2
table. No upstream input, public ABI or hardware support tier changes.

## Round 3: complete controller objects and service model

Both complete v6.12 controller units now compile in the ordinary kernel recipe
and in the host service fixture; no image was built. `build.py` verifies the
original SHA-256 values before generating complete working copies with six
recorded substitutions (four bounded stop waits, unsigned ALi bit 31, and the
uninstantiated VIA SPDIF channel guard). The added register/codec headers are
exact upstream files. The selected-source archive was rebuilt with deterministic
metadata and its new hash is in the report and manifest.

The independent whole-source model probes all 23 IDs and all 256 VIA revision
bytes, executes playback, capture and capture reopen, checks all 32 descriptors
against numeric DMA addresses/lengths/flags, and covers fixed-rate policy,
partial object allocation, illegal/unclaimed port access, required board-quirk
refusal, bounded STOP/removal and retained stop/restore/DMA-release failures.
The model also proves VT8233A without SPDIF never accesses port zero.
All four target units compile with canonical frame/Werror flags; whole-object
nm checks precede GC, resolve every private service and check the external
namespace against the other built libraries.

This is progress beyond round 2's uncompiled references, but not completion of
the native replacement: the real registry/pin/cache/config/codec callback
provider, native PCM/capture lifecycle, resume rebuild and IRQ-chain binding
remain. The old native transport stays selected and covered by its regression
suite. No support tier or firmware/licence claim is raised. There is no xddx
or graphics-lane interface dependency. Exact commands/results and external
LeakSanitizer/H1 reruns are in the report's Round 3 section.


## Round 4: production provider and selection

The ordinary recipe now builds five controller/service/provider units. Primary
and auxiliary Intel/VIA selection uses them; the earlier native layout,
firmware-route, modem and idle proof is reused before activation. The provider
checks live identity/D0/BARs, resource generations and exact live pins, acquires
its own DMA/UC leases, journals config/codec writes and retains every uncertain
lease. Context storage uses NORMAL pages via `kpages`, respecting the small
heap limit. Native board controls implement HP/master binding/remapping, AD
sharing, Realtek jack detection and inverted EAPD/mute LEDs, with journalled
readback and rollback. Existing X31 physical polarity is not inverted twice.

IRQ membership is installed before START/silent proof and is drained before
rebuild or release. IRQ cursor/ack/inhibit never take a sleepable mutex; short
upstream delays use bounded `udelay`. Physical cursor guards reject invalid or
unstable hardware values instead of treating ALSA's last-valid fallback as
fresh DMA ownership. STOP proves inactive status/stable counters before reset.
Copied capture detaches before its payload is unpinned; reopening binds fresh
pages and reuses freed descriptor metadata. Unused historical capture/BDL pages
are not allocated for this provider. Resume rebuilds the upstream context under
the same native leases and restores an active copied-capture stream.

The complete audio runner passed **21 groups**, including **59,312,557** checks
in the integrated production model. Final provider tests run all 23 Intel IDs,
all 256 VIA revision bytes, 140 capture reopen cycles per controller, numeric
cursor/IRQ guards, board effects plus exact codec rollback, and real idle VIA
MC97 claim/write/restore/release. The service/provider models pass **173,293 /
4,155,744** checks, plus twelve isolated retained/refused fault fixtures. The
focused production backend passes **3,407** checks over Intel, VIA686, VT8233
and VT8233A, including copied samples, capture reopen, shared-source IRQ ack,
IRQ drain/rebuild and capture active across suspend/resume. Whole-object nm
checks **92 prefixed globals**, all private references and **32** available
other objects/libraries; all five units compile with canonical i686 flags.
Seven changed/dependent ordinary kernel units also compile with those flags.

The final focused provider and backend runs cover the final MC97/retained-claim
guards and expanded PM tests added after the full audio run. Unchanged groups
were not repeated. PDE **2,834**, MTRR **12,838**, ledger normal **27,480** and
strict **27,470** checks pass. Lane inventory **17** tests and the named runner
module **10** tests pass. Broad inventory remains **41/43**, with the same two
unrelated registration/tracked-tree failures listed in the report. No test was
weakened, hardware tier raised or firmware licence inferred. Source/archive
hashes and deterministic archive metadata pass unchanged.

Exact commands, logs, primary-source links, source hashes and the lead's
external LeakSanitizer/H1 reruns are in `build/codex/audioroute-report.md`,
Round 4. No QEMU, systemd scope, image build, git index/history operation or
diary edit was performed. No public ABI/SDK change or new panic path.
