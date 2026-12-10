# fx-phantomclick: phantom mouse clicks with the USB mouse in full-screen Quake III

Directive: `docs/directives/fx-phantomclick.md` (in git history) (owner report 2026-11-18 on upd12a, identity
6bb6c059: Quake III runs better, but with the USB mouse there are occasional phantom clicks; only in
Quake III; the TrackPoint was not reported). Host evidence only; the T23 confirmation is the lead's.

## What the trial log shows (read in place, nothing copied)

The two upd12a captures of 2026-11-18 (22:42 and 22:58, `legacy/local/physical/hl-upd12a-2242/`):

| Record | Count | Meaning |
| --- | --- | --- |
| `[input] lease route=armed` / `disarmed` | 0 | the kernel mouse route (fx-dinputdirect) was never armed in that session: `d->lease_route` is set only for a LOGON session (`apps/desktop/desktop.c`), and `[desktop] lease window ... inputs=30..176` shows the desktop itself handled the mouse while Quake held the lease |
| `[input] button overlap` | 0 | no USB press ever met a PS/2 hold (the merge's only invented transition) |
| `[input] ps2 resync` | 0 | no PS/2 stream desync |
| `[usb] uhci legacy rearmed` | 3, all `when=scan` at boot | no firmware re-arm after boot, no APM-time re-arm |
| `[usb] hid recovery`, `hid_fail`, detach/attach after boot | 0 | no re-enumeration, no transfer error, no toggle recovery |
| `[usb] hid linux addr=1 interface=0/1/2 result=-12 ... reason=no_listener` | 3 | the Linux HID core could not be created on the T23 (`-ENOMEM`): the receiver ran on the CiukiOS report parser (`[usb] hid mouse protocol ... mode=report reports=4`). Defect 7 of round 2 below |

So the phantom clicks of upd12a were not produced by the USB layer, the LEGSUP re-check, the PS/2/USB
merge or the kernel route. The mouse reached the game over the desktop relay (the desktop's v3
channel) into USER and DirectInput.

## Root cause

Every stage between the HID decode and the program is a bounded buffer, and each one gave up the
**newest** message when it was full, whatever the message was. A button release is a state edge:
losing it leaves the program's button held (Quake III: `+attack` stays on, continuous fire after one
click, until the next click), losing a press delivers a release alone. Motion is only a delta.

1. **DirectInput's per-device buffer** (`sdk/win32/input/directinput.c`, `data()`): "keep the oldest
   records; discard incoming records once full". Quake III asks for 16 records
   (`#define DINPUT_BUFFERSIZE 16`, `SetProperty(DIPROP_BUFFERSIZE)` in `IN_InitDIMouse`,
   id-Software/Quake-III-Arena `code/win32/win_input.c`) and drains them once per frame
   (`IN_DIMouse`: a `for (;;) GetDeviceData` loop turning every `DIMOFS_BUTTONn` record into
   `Sys_QueEvent(..., SE_KEY, K_MOUSEn, down)`). A mouse report with both axes moving is two records
   (X, Y) at 125 reports/s, so a game that runs below about 16 frames per second (250 records a second
   into 16 slots; the T23 renders in software) has the
   buffer full every frame while the mouse moves, and a click that falls into the full buffer is
   discarded. A discarded release leaves `K_MOUSE1` down in the game; the next click's press changes
   nothing for it and only that click's release ends the fire.
2. **The desktop's per-client transport** (`apps/desktop/client.c`, `v3_hold`): 64 transmit slots
   and 64 overflow slots; once both were full "the newest message is discarded", a release
   included. Only absolute `DESK_MOTION` messages merged; DirectInput's raw delta
   (`DESK_V3_RELATIVE_EVENT`, about 125 a second) did not, so a client that stopped reading for
   about a second filled the transport with deltas.
3. **The kernel route's ring** (`src/kernel/proc/lease_input.c`): 1024 records; a full ring dropped
   its oldest record, a press or a release among them. Disarm dropped every unread record, and the
   desktop took the final button state over silently, so a release the program had never read was
   never delivered.
4. **The PS/2 loss-of-sync rule** (`src/kernel/drivers/i8042.c`, `ps2_desync`) ended the PS/2
   device's holds by clearing the merged button even when a USB mouse still held it: the USB mouse's
   own release that followed produced no event (the merged bit was already clear) and its next
   press was delivered on top of a held button.
5. **A partial interrupt transfer** (`src/kernel/usb/usb_hid.c`): after a STALL, babble or
   CRC/timeout recovery the packets already collected for a report longer than the endpoint packet
   stayed in the assembly buffer and joined the first packet of the next transfer.

## Audit of the paths named by the directive

| Path | Result |
| --- | --- |
| `lease_input.c` double delivery at the arm/disarm boundary | `lease_input_divert` returns true before the desktop path sees the event, and arm/renew never push records. A press queued before the arm and its release after it reached the program through two transports (channel, ring) in no fixed order: **defect 6** (round 2), fixed |
| button state handed back at disarm/re-arm replayed as a new transition | not reachable: arm starts from the desktop's own state and pushes nothing; a held button at arm gives only its release (test case 6) |
| a release dropped by the 1024-record overflow | **defect 3**, fixed |
| a release dropped by the disarm rule | **defect 3**, fixed (hand-back) |
| left-handed swap applied twice | not present: the ring carries the swapped button, the desktop's `lease_route_apply` takes the kernel state in the same (swapped) domain, USER does not swap; the new hand-back converts back to the physical button before the desktop swaps again (test case 3) |
| `GetDeviceState` against `GetDeviceData` | the state follows every event; only the buffered data could lose records: **defect 1**, fixed |
| UHCI LEGSUP re-check (250 ms and after APM calls) | writes only PCI config `LEGSUP` (`UHCI_USBLEGSUP_RWC`), never a controller or port reset, so no report state is zeroed. Linux 6.12 `uhci_check_and_reset_hc` does a full `uhci_reset_hc` in the same condition; the fx-rclick decision to rewrite LEGSUP alone keeps the schedule, and this audit confirms that it cannot turn a held button into a fresh press |
| boot/report protocol switch, report ID | report IDs select the layout; one `previous[0]` was shared by every mouse report ID, so a mouse with two mouse reports flapped: **defect 8** (round 2), fixed |
| short/NAK'd transfers parsed as reports | NAK leaves the TD armed (`usb_interrupt`); a short packet is length-checked (`-USB_EPROTO` for the legacy parser); Linux zero-pads a short report in `hid_report_raw_event` (v6.12 `hid-core.c`: `memset(cdata + csize, 0, rsize - csize)`), which can only release. The collected fragment of a failed transfer is **defect 5**, fixed |
| DATA0/1 toggles re-delivering a report | a retransmission after a lost ACK carries the old toggle and is not delivered twice (USB 2.0 8.5.3.2); `usb_interrupt` flips the expected toggle only on a delivered report; the interface state is compared against the previous report in both parsers (Linux `input_get_disposition`: a value equal to the device's current key state is ignored), so a repeated identical report is no transition (tests) |
| merging USB and PS/2 | the merged state is per device transition (fx-rclick); a USB release while the stick reports no change is a release only (test); **defect 4** fixed; a press from a second device while the first holds the button stays a release plus a fresh press by fx-rclick's decision (stale PS/2 bits must not absorb USB presses); the logs show it never happened in the trial |

## Fixes

* `directinput.c`: a button transition that meets a full buffer evicts the oldest axis record
  (its relative delta is folded into the next record of the same axis, so the sum is exact); only
  a buffer made of transitions only gives up the newest transition, and `GetDeviceState` stays
  exact. Overflow keeps its `DI_BUFFEROVERFLOW` meaning. One serial record per device and kind
  (`[win32] ... dinput.dll ... buffer-overflow`, `buffer-overflow-kept-transition`) shows on the next
  trial how often it happens.
* `client.c`: consecutive `DESK_V3_RELATIVE_EVENT` messages waiting for a slow client merge into one
  with the exact sum; a button or key edge meeting a full transport evicts the oldest waiting
  motion message instead of being discarded.
* `lease_input.c`: a full ring gives up its oldest motion/wheel record, never a button transition.
  The holder's read state (`read_buttons`) is kept; when the desktop ends the route, the net
  transition of every button the holder never read is handed to the desktop's own queue
  (`input_lease_handback`, physical button numbering, once). A kernel-side disarm (secure
  attention, revoke, holder exit) hands nothing back. A failed copy to the program leaves the record
  at the head of the ring.
* `i8042.c`: PS/2 loss of sync ends only the PS/2 device's own holds; a button a USB mouse still
  holds stays in the merged state.
* `usb_hid.c`: a transfer error discards the packets collected for the unfinished report.

No ABI change: `abi.h` and the SDK headers are untouched (`input_lease_handback` is a kernel-internal
declaration in `src/kernel/include/ciuki/input.h`; the desktop's wire format is unchanged).

## Tests (each fails on the old code)

| Test | What it pins |
| --- | --- |
| `tests/host/lease_input_test.c` `test_phantomclick` (run by `tests/host/test_lease_input.py`) | ring overflow keeps a press and its release (also a whole click inside the flood); disarm with an unread release hands it back once in the physical numbering; left-handed swap; an unread press is handed back; renewal keeps the state and replays nothing; arm while held produces only the release; kernel revoke hands nothing back; failed copy keeps the record |
| same file, `test_merge` | USB release with a quiet PS/2 stick is a release only; PS/2 sync loss under a USB hold keeps the hold and the USB release is delivered; without a USB holder the sync loss still ends the stick's hold |
| `tests/host/win32/input/session_test.c` ("fx-phantomclick DirectInput buffer overflow keeps every button transition") | full buffer + press + release keep both records, the relative sum is exact, a buffer of transitions gives up the newest and `GetDeviceState` stays exact |
| `tests/host/desktop/v3_test.c` `phantom_slow_client` | a full transport keeps a press and a release in order and drops two waiting wheel steps; 300 raw deltas behind a slow client are one delta with the exact sum |
| `tests/host/usb/input_grant_linux.inc` (end to end through the Linux HID core and the grant) | a STALL recovery drops the collected fragment (no report is built from an old head and a new tail); the same held report delivered three times is one press and one release |
| `tests/host/usb/usb_test.c` `legacy_rearm` | a held button across two LEGSUP re-arms and six identical reports is one press (pins the current behaviour; no defect was found in this path, so it passes on the old code too) |

## Sources

* Linux v6.12 `drivers/usb/host/pci-quirks.c`: `uhci_check_and_reset_hc` (the condition: any LEGSUP
  bit outside RO|RWC, or USBCMD/USBINTR not in a clean suspended state; the action: `uhci_reset_hc`,
  which writes `UHCI_USBLEGSUP_RWC`, sets HCRESET and zeroes USBINTR/USBCMD).
* Linux v6.12 `drivers/hid/hid-core.c` `hid_report_raw_event` (short reports are zero padded) and
  `drivers/input/input.c` `input_get_disposition` (`EV_KEY`: a value equal to the device's key state
  is ignored; value 2 repeats bypass).
* Quake III Arena `code/win32/win_input.c` (id-Software/Quake-III-Arena, GPL-2.0-or-later):
  `DINPUT_BUFFERSIZE 16`, `IN_InitDIMouse`, `IN_DIMouse`.
* Microsoft, "Interpreting Mouse Axis Data" and `IDirectInputDevice8::GetDeviceData`
  (`DI_BUFFEROVERFLOW`: input was lost); the Learn page for `GetDeviceData` could not be fetched in
  this session, the existing directinput.c research notes (fx-dinputdirect, f5-13) stand.

## Round 2 (lead decisions of 2026-11-18)

1. **The route is armed for every interactive session desktop** (`apps/desktop/pointer_position.h`
   `desk_lease_route_session`, used by `desktop.c`): the logon session and the interim desktop alike. Windows 98
   gives the foreground exclusive DirectInput program the mouse whatever the session kind. The test modes
   (`--test=...`, `--test=vm-fullscreen`) and a desktop served over `--channel=` descriptors never bind it. The kernel still
   authorizes the caller (display owner, untrusted grant, Win32 lease holder of the same session).
2. **The Linux HID `-ENOMEM` (defect 7).** `ciuki_hid_create` failed with `result=-12` on every T23 interface.
   `hid_scan_report` and `hid_open_report` take `vzalloc(sizeof(struct hid_parser))`; `struct hid_parser` is 110832
   bytes in this tree (`HID_MAX_USAGES` 12288, three arrays; measured with `clang -m32` on
   `third_party/linux-hid/include/linux/hid.h` and the port's service headers), and `ciuki_hid_platform_alloc` refused
   everything above 64 KiB ("no HID object needs more"). Every HID device therefore ran on the CiukiOS fallback
   parser (the one with the shared `previous[0]`, defect 8). The bound is now 128 KiB (28 contiguous pages for a parse,
   returned at once). `linux_attach` labels a `-ENOMEM` as `reason=no_memory` (it was `no_listener`). If
   `pmm_alloc_contig(28)` ever fails on a fragmented machine the record says `no_memory` (superseded by round 3 below)
   the device, as before.
3. **Gaps closed**
   * *Arm race (defect 6).* Three layers. Kernel: `lease_input_route` refuses the first arm with `-EAGAIN` while the
     desktop's native queue still holds an unread button transition or a resync (`input_buttons_pending`); the desktop
     asks again next turn (no refusal is remembered). Desktop: no arm while a button message of the holder waits in the
     transmit slots or the overflow (`desk_client_button_pending`). USER (`sdk/win32/user32/desktop.c`): the ring is read
     first and the channel is drained after that, so a channel message older than any record read is dispatched before it
     (the desktop writes the channel before it arms; a record exists only after the arm); a channel that is still not empty
     after its turn's budget holds the records for the next pump.
   * *`lease_input_drain` discarding a batch.* The records already read from the kernel (its read state includes them,
     nothing hands them back) wait in a 16-record stash while the target window has no wire/generation, in order; they are
     dropped only when no target window exists or the pointer was released (DirectInput unacquire clears the state), and a
     record is consumed before its dispatch (another thread cannot repeat it).
   * *Per-report-ID button state (defect 8).* `struct usb_hid.mouse_buttons[report]` holds each mouse report's own last
     buttons (Linux `hid_input_field` compares each field with its own previous value); the device level `previous[0]`
     keeps what was published, and a press the device already holds or a release it does not hold is ignored
     (`input_get_disposition`). The second-device release+press rule of fx-rclick is unchanged.

| Test | What it pins (fails on the old code) |
| --- | --- |
| `tests/host/lease_input_test.c` `test_arm_race` | a native press/resync unread: arm is `-EAGAIN`, nothing armed, the release stays native; after the desktop reads it the arm succeeds; a renewal is not an arm |
| `tests/host/desktop/v3_test.c` `lease_route_race_test` | no arm while a button message waits in the slots or the overflow; kernel `-EAGAIN` retried every turn without a remembered refusal; the route binds for the interactive session, never the test modes |
| `tests/host/win32/user32/user32_test.c` (fx-phantomclick USER block) | a press that reaches the channel while the ring is read is dispatched before the ring's release; records wait for a window without a wire and go out once, in order; none is delivered after the pointer was released |
| `tests/host/usb/input_grant_test.c` (two mouse report IDs) | per-report state: a motion-only report is no release, a duplicate press is ignored, one release |
| `tests/host/usb/hid_platform_test.c` (run by `hid_linux_run.sh`) | the production allocator under the real Linux HID core: the receiver and the boot mouse are created (old code: the 110832-byte parser is refused, `ciuki_hid_create` returns -ENOMEM) |

## Round 3 (lead decision of 2026-11-19): the HID allocation cannot fail at attach

Decision: the `-ENOMEM` of `ciuki_hid_create` must be impossible, not merely less likely: an early boot reservation sized
for the supported HID interfaces, measured against the kernel's memory map, with the PMM run only as a logged last resort.

Why a reservation. Linux takes the parser with `vzalloc(sizeof(struct hid_parser))` (v6.12 `drivers/hid/hid-core.c`,
`hid_scan_report` line 893 and `hid_open_report` line 1247): vmalloc builds the 110832-byte object from scattered pages
and cannot fail on fragmentation. This kernel has no vmalloc (the 4 MiB direct map hands out contiguous runs only), so
28 contiguous pages at attach time depend on the zone's fragmentation after minutes of uptime or a hot-plug at the
desktop. The run is therefore taken once at boot, from the NORMAL zone while it is unfragmented (as `dosvm_init` and the
lwIP workspace do: `pmm_alloc_normal_run` + `mm_claim`), and kept.

Implementation (`src/kernel/usb/hid_platform.c`, `ciuki/hid_linux.h`, `core/main.c`):

* `ciuki_hid_platform_reserve()` runs in `kmain` after `pmm_init`/`vmm_init`/`kheap_init` and before `dosvm_init` and
  long before `usb_init` (weak call, like the other optional subsystems). It logs one record:
  `[hid] parser pool pages=%u wanted=%u of=%u phys=%08x zone=NORMAL usable_pages=%u free_normal_before=%u`
  (`reason=no_contiguous_run` when nothing could be reserved).
* Size = `POOL_WANT_PAGES` = 272 pages (1.06 MiB): `CIUKI_HID_PARSER_SLOTS` (4) parsers of 28 pages, one per USB host
  worker (`usb_core.c` runs one serialized enumeration worker per controller, `USB_HOST_MAX` = 4, asserted in
  `usb_hid.c`; `hid_scan_report` and `hid_open_report` each return their parser before the next starts), plus
  `CIUKI_HID_POOL_INTERFACES` (8) interfaces' persistent objects at 20 pages each (`struct hid_device`, `input_dev`,
  bitmaps: 16 pages measured for the Logitech receiver's mouse interface, 12 of them runs above the 2 KiB heap).
* Measured against the memory map (`ciuki_hid_parser_budget(usable_pages, free_normal_pages)`, from `pmm_total_usable`
  and `pmm_zone_free(ZONE_NORMAL)`, i.e. the normalized E820 RAM): at most 1/64 of the usable pages (1.6 %), never more than
  272, at least one parser and one interface (48 pages) when possible, and 1 MiB (256 pages) always left free in the
  zone. 128 MiB or more: 272 pages; the 64 MiB scope target of `hardware-baseline.md`: 256 (1 MiB of 64 MiB); 32 MiB:
  128; 16 MiB: 64; 8 MiB: 48; no room: 0 and the fallback alone. If the full run is refused smaller ones are tried in
  20-page steps.
* Every Linux-port allocation above the heap's 2 KiB request limit is served by a first-fit page-run allocator inside the
  reservation (per-page atomic bit claims, so concurrent tasks need no lock; a run that loses a page to another taker is
  rolled back and retried past it). A run is zeroed when taken (vzalloc semantics). Header: `POOL_FLAG | pages`.
* Last resort: no free run inside the reservation (more than 8 interfaces or a ninth parser) or no reservation: the PMM
  path of rounds 1-2 (`pmm_alloc`/`pmm_alloc_contig`), and **every** use is logged:
  `[hid] parser pool fallback bytes=%u pages=%u pool_pages=%u used=%u result=ok|no_memory fallbacks=%u`.
  `ciuki_hid_platform_stats`/`_peak` expose hits, fallbacks, refusals and the high-water mark.

Test (`tests/host/usb/hid_platform_test.c`, run by `hid_linux_run.sh`, the production allocator under the real Linux HID
core): budget table above; a reservation refused at every size leaves the logged fallback working; a smaller run is
taken when the full one is refused (232 pages); the reservation is taken once and idempotent; creating the receiver and
the boot mouse issues no PMM request and no fallback record; eight interfaces alive plus four parsers at once stay inside
the reservation (no PMM request, runs come back zeroed); the fifth parser goes to the logged fallback; every page returns.
Mutation: `pool_take` forced to NULL fails `contig_requests == 0 && fallback_logs == 0` (the old behaviour).

## Open points

* The T23 confirmation of the round 2 items is the lead's: the `[usb] hid linux addr=... classes=...` records now appear
  without `result=-12`, and `[input] lease route=armed` appears with the interim desktop.
* Round 3: `[hid] parser pool pages=272 ...` must appear once at boot on the T23 (512 MiB class); no `[hid] parser pool
  fallback` record is expected during play or hot-plug. A fallback record means more than 8 interfaces or a fifth
  concurrent parser, or `reason=no_contiguous_run` at boot.
