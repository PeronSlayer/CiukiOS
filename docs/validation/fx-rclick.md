# fx-rclick: USB mouse right button lost after upd11

## Symptom and evidence

On the trial laptop, upd11 (30a4b321a): the USB mouse's right button does nothing
anywhere. Its left button and motion, and the TrackPoint's right button, work.
upd9 (0309e1fab) worked with the same Logitech Unifying receiver (046d:c52b).
Another USB mouse had a dead wheel earlier.

Trial records (private logs, read in place):

| Boot | APM | USB right button |
| --- | --- | --- |
| upd8, upd9 | `connected=0` (Connect timed out before fx-apm2) | works |
| upd11, first boot | `state=4 connected=1`, polling every second (`[apm] window calls=96 events=4`) | lost |
| upd11, 12:13 reboot | connected, then `[apm] call fn=530b error=-110 reason=broker`, APM stopped, battery icon gone | works |

So the right button is lost only while APM BIOS calls run. Those calls became
possible with fx-apm2: the APM_CNT write (B2h) now raises its SMI from the
BIOS's own context. The UHCI handoff records are the same on every boot
(`legsup_before=003b/0010/2000 legsup_after=0000`), so the firmware's USB legacy
support is off after the handoff and comes back only through those SMIs.

## Root cause

1. **The firmware re-arms USB legacy support.** During an APM call the IBM SMI
   handler sets the UHCI LEGSUP enables again: SMI on USB interrupt, and the
   60h/64h trap enables. CiukiOS cleared LEGSUP only once, at the handoff. Linux
   re-checks it (`uhci_check_and_reset_hc`) and clears it with
   `UHCI_USBLEGSUP_RWC`. With the BIOS's SMI legacy emulation active again, the
   USB mouse's reports are seen and altered by firmware between our polls. The
   right-button bit is the one that went missing on the trial.
2. **530Bh "failed" through the broker.** A call that waited for the BIOS VM
   broker behind another firmware transaction (the display at desktop start, a
   video lease) and expired returned `-110`. The backend treated that as a
   firmware failure and stopped APM for the session. Nothing had run. 5300h,
   5301h and 530Ah were not affected because they ran when the broker was free.
3. **Kernel pointer merge (same class).** The merged pointer state was the
   union of the PS/2 bits and the USB/serial reference counts. One device's held
   or stale bit absorbed every press and release of another device's same
   button.
4. **PS/2 resync (same class).** A byte lost or taken from the controller
   shifted the packet boundaries. A misaligned header could then hold a button
   until the next valid packet.
5. **Wheel lost (related).** A mouse report wider than 56 bits with an ID (64
   without) was refused. The mouse fell back to the boot protocol, which has no
   proven wheel.

## Fix

* `usb/uhci.c` `usb_uhci_legacy_check`: any LEGSUP bit outside
  `UHCI_USBLEGSUP_RO` (0x5040) and `UHCI_USBLEGSUP_RWC` (0x8f00) is cleared by
  writing RWC. Only LEGSUP is rewritten; the running schedule is untouched, so
  no queued report is dropped.
* `usb/usb_core.c`: the check runs at every topology scan (250 ms) and, through
  `usb_legacy_recheck("apm")`, after every APM BIOS call that ran
  (`core/apm_platform.c firmware_call`). The record is rate-limited (first 8,
  then every 64th):
  `[usb] uhci legacy rearmed controller=... legsup=.... when=apm|scan result=1 count=N`.
* `vm/biosvm.c biosvm_apm_call`: these cases return `-EAGAIN`, the existing
  "nothing ran, retry next turn" contract: a request that never reached the V86
  entry (broker mutex wait expired, live video lease or busy broker, deadline
  passed in the queue). Real V86 faults and timeouts keep their errors and the
  quarantine.
* `drivers/i8042.c` (pointer merge): each device's own transitions are
  delivered. A press while another device holds the button becomes a release and
  a fresh press. The first release ends the merged button, and a later release
  adds nothing. A release from a device that holds nothing is not a transition.
  This follows Linux mousedev's mixdev, where the last event of any device wins,
  and Windows, where each device posts its own button messages. Record:
  `[input] button overlap source=usb|serial code= value= refs= native= merged= count=`
  (16 per boot).
* `drivers/i8042.c` (PS/2 resync): when sync is lost, the partial packet is
  dropped and the PS/2 device's own holds end. The next aligned packet presses
  them again. Sync is lost on:
  - a header without bit 3 or with overflow bits;
  - a partial packet older than 500 ms (psmouse's HZ/2), at the next byte or at
    the reader's turn;
  - a corrupt fourth byte.

  Record: `[input] ps2 resync reason=sync|overflow|gap|timeout|byte4 byte= pos= held= count=`
  (first 8, then every 64th). Linux's reconnect after 5 bad packets is not
  ported.
* `usb/usb_hid.c`: mouse reports may fill the interrupt packet (64 bytes,
  checked against the endpoint as before). Buttons 1-5 are decoded in the report
  and boot protocols, and USB side/extra reach the queue (Linux usbmouse and
  hid-input BTN_SIDE/BTN_EXTRA). The boot protocol's fourth byte stays a wheel
  only when the descriptor proved one: the T23 receiver's 8-byte boot suffix
  carries other data there. Horizontal wheel (AC Pan) stays decoded and not
  delivered: Windows 98 has no horizontal wheel message, and the ABI has none.

## Tests (all fail on the previous code)

* `tests/host/i8042_test.c`:
  - stuck TrackPoint right bit: the USB right press and release are delivered,
    with the overlap counted and recorded;
  - a later PS/2 release adds nothing;
  - `test_ps2_resync`: lost sync byte, partial-packet timeout and gap.
* `tests/host/serial_input_test.c`: per-device transitions across USB, PS/2 and
  serial.
* `tests/host/usb/usb_test.c`:
  - `legacy_rearm`: LEGSUP 0x001f set after the handoff is cleared after an
    "APM" check, PIRQ 0x2000 is cleared at the scan, both are recorded, the
    schedule is unchanged, and the right button is delivered;
  - `wide_mouse`: a 64-bit report-ID mouse keeps the report protocol, its wheel,
    pan and buttons 4/5.
* `tests/host/v86_test.c`: a 530Bh request that expires in the broker queue
  returns -EAGAIN, without quarantine. Live video returns -EAGAIN.
* `tests/host/apm_platform_test.c`: every APM call that ran is followed by
  `usb_legacy_recheck("apm")`.
* `tests/host/desktop/test_desktop.py test_rclick_input_path`: right, middle and
  wheel through the production desktop input path with the session-end card
  linked. This passes on the old code too: the desktop was not at fault.

## Sources

* Linux v6.12 `drivers/usb/host/pci-quirks.c` (`uhci_check_and_reset_hc`,
  `uhci_reset_hc`, `UHCI_USBLEGSUP_RO`/`RWC`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/usb/host/pci-quirks.c
* Intel 82801CA/CAM (ICH3) datasheet, USB UHCI LEGSUP register (C0h).
* Linux v6.12 `drivers/input/mousedev.c` (mixdev, `mousedev_key_event`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/input/mousedev.c
* Linux v6.12 `drivers/input/mouse/psmouse-base.c` (`psmouse_receive_byte` HZ/2
  lost synchronization, `psmouse_handle_byte` PSMOUSE_BAD_DATA, resetafter=5):
  https://github.com/torvalds/linux/blob/v6.12/drivers/input/mouse/psmouse-base.c
* Linux v6.12 `drivers/hid/usbhid/usbmouse.c` (boot buttons 1-5, wheel byte):
  https://github.com/torvalds/linux/blob/v6.12/drivers/hid/usbhid/usbmouse.c
* HID 1.11 (Device Class Definition for HID), 5.6 and Appendix B.2.
* WDM mouse class transitions (MOUSE_INPUT_DATA ButtonFlags):
  https://learn.microsoft.com/en-us/windows/win32/api/ntddmou/ns-ntddmou-mouse_input_data

## Not done in this lane

The full universal HID driver: the complete port of Linux hid-core and
hid-input mapping for every usage page, multi-collection keyboards with their
own report IDs, and a horizontal-wheel ABI. This lane widened the existing
parser, decoding and limits. A whole-parser port is its own directive.
