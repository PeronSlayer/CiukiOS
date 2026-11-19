# standby: USB dead and "Stand by failed - I/O error (5)" after APM Stand by

## Symptom and evidence

Trial laptop with an APM BIOS, three Intel UHCI controllers (00:1d.0-2) with a
Logitech receiver on usb-1297 port 1, AC97 CS4299, e100 and S3 Savage, test
build 5d2ebc6c (integration 752b97107). After Stand by the desktop shows
"Stand by failed - I/O error (5)" and USB input is dead.

The trial's records (private, read in place under `legacy/local/`, not
reproduced here) show four Stand by cycles in one boot, in summary:

| Cycle | What the records show | Outcome |
| --- | --- | --- |
| 1 | Stand by begins, storage flush, APM standby resume notification (event 11, devices "running"), AC97 re-initialised, network restarted, result 0 | USB kept |
| 2 | same sequence, result -5 | "I/O error (5)" toast |
| 3 | after resume the receiver's root port is connected and enabled, its first HID transfer fails, the device is quarantined while connected and its port then stays blocked; result 0 | USB dead from here |
| 4 | same as 2, no USB record at all (the device was already quarantined) | toast again |

The "devices running" state in the platform record is correct for this path:
the desktop's Stand by is `apm_platform.c request_standby`, which suspends the
devices itself (`power_devices_suspend`), not the critical-suspend worker.
The resume record is printed by `apm_backend_standby` after the BIOS call,
whatever the BIOS answered. Neither the BIOS's answer (CF, AH) nor the result
of each device's resume was recorded, so the -5 could not be attributed. The
wall clock and the tick counter advance together across every cycle.

At boot the same records show the second defect of the class: right after
each UHCI controller reports IRQ mode, the first topology scan reports a
"legacy rearmed" LEGSUP value of 2000h on all three controllers, and the
receiver's controller later falls back to HID polling because completions
arrive without an interrupt.

## Root cause

1. **Firmware result mapped to EIO without a code.** `apm.c call()` turns
   every CF into `-EIO`. On return from Set Power State standby many APM
   BIOSes leave CF set without writing a return code: AH then still holds the
   function's high byte, 53h. Linux names this `APM_NO_ERROR` ("BIOS did not
   set a return code") and treats it as success in both `standby()` and
   `suspend()`. CiukiOS reported a standby that happened as a failure, and
   (critical suspend) would disconnect APM. Nothing recorded AH. The trial
   records cannot prove that cycle 2/4 were AH=53h rather than a device: the
   new records below name both.
2. **UHCI resume trusted a controller the BIOS had used.** `usb_uhci_resume`
   wrote the saved FLBASEADD/FRNUM/USBCMD back and `usb_host_resume` only
   checked that each root port was connected and enabled. The APM BIOS runs
   its own USB legacy stack in SMM (fx-rclick: it re-arms LEGSUP on every
   call) and the ports came back connected and enabled, so the resume reported success while
   the device had been reset or re-addressed; the first HID transfer failed
   and `hid_fail` quarantined the device while it stayed connected, so the
   port was never enumerated again ("connect reason=quarantined"). Linux
   checks the suspended controller first (`uhci_check_and_reset_hc`: LEGSUP
   R/W bits, USBCMD RUN/CF/EGSM, USBINTR) and, on any difference, resets it
   and declares the root hub's power lost (`usb_root_hub_lost_power`), so
   every device is re-enumerated; for a kept controller it verifies each
   device (`finish_port_resume`: GET_STATUS) and logically disconnects one
   that does not answer. `usb_legacy_recheck("apm")` skips a suspended host,
   so after the standby call nobody looked at LEGSUP either.
3. **The same class elsewhere.** A failed `usb_host_resume` quarantined the
   whole controller ("resume_context_lost") instead of resetting it; OHCI and
   EHCI had no lost-state check at all; device records and addresses were
   monotonic (16 records per controller per boot), so any re-enumeration
   scheme would have run out after a few resumes or re-plugs.
4. **The running driver's PIRQ enable cleared as a firmware re-arm.**
   `enable_irq` writes LEGSUP 2000h (PIRQ enable, Linux `USBLEGSUP_DEFAULT`);
   fx-rclick's check treated every R/W bit as firmware, cleared 2000h on the
   first scan and closed the UHCI interrupt gate, so HID fell back to
   polling. Linux's "no R/W bits" rule is for the suspended controller, whose
   PIRQ `uhci_pci_suspend` turned off; the running controller keeps 2000h
   (`uhci_pci_configure_hc`).
5. **Device resume errors were silent.** `power_devices_resume` returned the
   first owner error with no record; ATA's resume commands, in particular,
   log nothing on failure.

## Fix

* `core/apm.c`: Set Power State standby/suspend (desktop and critical paths)
  keeps CF and AH (`sleep_state`, `sleep_carry`, `sleep_ah`); CF with
  AH=53h is success (`sleep_code`, Linux `APM_NO_ERROR`). Any other CF stays
  `-EIO`.
* `core/apm_platform.c`: records
  `[apm] set_power_state state=N cf=N ah=HH result=E` and
  `[power] standby firmware=E devices=E result=E`. Devices are restored
  whatever the firmware said (as before, as Linux); the result is the
  firmware's refusal when it refused, otherwise a device still lost after its
  own reset.
* `core/power_quiesce.c` + `core/power.c`: one record per reversible restore,
  `[power] devices resume ata=E usb=E audio=E net=E result=E`.
* `usb/uhci.c`: suspend turns PIRQ off (LEGSUP 0, `uhci_pci_suspend`);
  resume first runs Linux's `uhci_check_and_reset_hc` conditions plus the
  frame-list base, records
  `[usb] uhci resume controller= legsup= command= intr= flbase= state=kept|legsup|command|interrupt_enable|frame_list`,
  returns 1 when the state was lost; the kept path does the existing global
  resume and reopens PIRQ when the IRQ is attached. `usb_uhci_finish_reset`
  clears the port registers after the restart's HC reset (Linux
  `finish_reset`). The legacy check expects 2000h while the IRQ is attached
  and still clears every SMI/trap enable.
* `usb/ohci.c`, `usb/ehci.c`: the same lost-state decision as Linux
  `ohci_rh_resume` (IR or a schedule enable set, HCFS not Suspend/Resume,
  HCCA changed) and `ehci_resume` (CONFIGFLAG clear), records
  `[usb] ohci|ehci resume ... state=`. Bus mastering is enabled only for a
  kept context (`usb_resume_bus_master`), never on a frame list the firmware
  left behind.
* `usb/usb_core.c`:
  - `usb_host_resume`: PCI decoding first, controller check, then for a kept
    controller `resume_verify` (each root device's port connected, enabled,
    unchanged; GET_STATUS for every configured device, records
    `[usb] resume device addr= port= status=|get_status= result=lost`). Any
    loss resets the bus (`host_reset_resume`: every device detached with
    reason `resume_reset`, halt for EHCI, the boot `start`, port clear,
    interrupt gate reopened, ports released for the next scan, which
    debounces, resets and enumerates them as a new generation). Records
    `[usb] resume reset controller= reason= devices= count= result=` and
    `[usb] resume controller= action=kept|reset|failed reason= devices= result=`.
    Only a controller whose restart fails is quarantined (`resume_failed`)
    and reported as the USB error.
  - Post-resume HID failure: within 5 s of a kept resume, the first HID
    transfer failure resets and re-enumerates the bus instead of quarantining
    the device (Linux usbhid `hid_io_error` -> `hid_reset` ->
    `usb_queue_reset_device`), once per resume. Steady-state HID faults keep
    the existing quarantine policy.
  - `usb_enumerate`: records stay monotonic while there is room; once the 16
    are used, a released record (not present, not quarantined, no storage
    binding, no live pipe, no parent reference) and the lowest free address
    are reused (Linux keeps a per-bus address map).
  - `irq_gate_open`: the interrupt gate writes of `enable_irq`, shared with
    the restart.

The desktop is unchanged: a `0` result is now returned when the machine slept
and every device came back (USB possibly after its bus reset), so no toast;
a real firmware refusal or a device lost after its reset still shows the
error, now with the owner named in the records.

## Decisions

* Whole-bus reset when any device of a controller is lost (Linux root hub
  lost power without USB-persist), not a per-device logical disconnect: it
  needs no per-device slot retirement and every TD dies with the HC reset.
  A USB disk mounted on the same controller is detached as on Linux without
  persist; the suspend path still refuses Stand by during a mount.
* No USB-persist (reset-resume keeping the same device record): a resumed
  device is a new generation, like a re-plug, as Windows 98 does for drivers
  that do not handle the APM resume messages (they are reloaded).
* AH=53h is accepted only together with CF on Set Power State standby or
  suspend; every other function keeps its CF semantics.
* PIRQ: Linux keeps 2000h on a running UHCI. This reopens the UHCI
  interrupt that fx-rclick closed by mistake; the SMI/trap enables it was
  written for are still cleared at every scan and after every APM call.

## Windows 98 behaviour

Drivers registered for APM receive `CONFIG_APM_RESUME_*` and restore their
devices; others are unloaded at suspend and reloaded at resume (KB 247251).
A device that does not come back is shown in Device Manager with its own
problem code (Code 29 after resume, KB 196611); the system's resume itself
is not reported as failed. Not an NTVDM question: no DOS session is involved.

## Tests (all fail on the previous code)

* `tests/host/usb/usb_test.c`
  - `power_sleep_lost(uhci|ohci, 0, 70|20)`: the BIOS stopped/reprogrammed
    the controller (UHCI USBCMD 0, its own frame list, LEGSUP SMI enables;
    OHCI IR and HCFS reset, HCCA changed) and reset the devices. The old code
    enabled bus mastering on the firmware's frame list (model assertion) and
    left the devices dead. Now: `action=reset`, keyboard key and mouse button
    delivered after every one of 70 cycles, 16 records reused.
  - mode 1 (only the mouse lost its address, ports connected and enabled): old code, the
    mouse button is never delivered; new code, GET_STATUS fails, bus reset,
    mouse back.
  - mode 2 (the mouse answers GET_STATUS, its first interrupt transfer fails
    after resume): old code quarantines it (the trial's failure); new
    code resets and re-enumerates.
  - `legacy_pirq`: with the IRQ attached 2000h is kept at scan and after an
    APM check, SMI enables still cleared, PIRQ off across suspend and back.
  - `power_sleep`: kept context, `action=kept`, schedule retained.
  - `hotplug`, `root_port_isolation`: capacity now means every record held;
    a released record and the lowest free address are reused.
* `tests/host/usb/ehci_test.c` `sleep_resume`: CONFIGFLAG cleared during the
  sleep restarts the controller instead of quarantining it.
* `tests/host/apm_test.c`: CF with AH=53h is a completed standby; AH=60h stays
  a refusal; AH recorded.
* `tests/host/apm_platform_test.c`: production `request_standby` with the
  BIOS model returning CF/AX untouched -> result 0 and the two records;
  AH=60h -> -5 named `firmware=-5`; a device lost after resume -> -5 named
  `devices=-5`.
* `tests/host/power_sleep_test.c`: the per-owner resume record names USB.

## Records to check on the trial machine

After Stand by (Start menu, and the idle timer):

1. `[apm] set_power_state state=1 cf=. ah=.. result=.`: the BIOS's real
   answer. `cf=1 ah=53 result=0` confirms cause 1.
2. `[usb] uhci resume controller=usb-12xx ... state=` for the three
   controllers, then `[usb] resume controller=usb-12xx action=kept|reset
   reason=... devices=N result=0`. `action=reset` with `reason=legsup` or
   `command` confirms cause 2; then `[usb] resume reset ... result=0`, port
   records and `[usb] device addr=.. vid:pid=....` for the receiver, `hid keyboard
   attached`, `hid mouse attached` within about a second.
3. `[power] devices resume ata=0 usb=0 audio=0 net=0 result=0` and
   `[power] standby firmware=0 devices=0 result=0`, `[power] standby
   result=0`, no "Stand by failed" toast.
4. No `quarantine device ... reason=hid_transfer` after resume, and no
   `uhci legacy rearmed ... legsup=2000 when=scan` at boot; no
   `mode=hid_fallback reason=completion_without_irq` unless the IRQ really
   does not arrive.
5. Repeat Stand by at least five times: the same records each time, USB
   mouse and keyboard work after each.

## Sources

* Linux v6.12 `arch/x86/kernel/apm_32.c` (`standby()`, `suspend()`,
  `error_table` `APM_NO_ERROR`, `set_power_state`):
  https://github.com/torvalds/linux/blob/v6.12/arch/x86/kernel/apm_32.c
* Linux v6.12 `drivers/usb/host/pci-quirks.c` (`uhci_check_and_reset_hc`,
  `uhci_reset_hc`, `UHCI_USBLEGSUP_RO/RWC`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/usb/host/pci-quirks.c
* Linux v6.12 `drivers/usb/host/uhci-pci.c` (`uhci_pci_suspend`,
  `uhci_pci_resume`, `uhci_pci_configure_hc`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/usb/host/uhci-pci.c
* Linux v6.12 `drivers/usb/host/uhci-hcd.c` (`check_and_reset_hc`,
  `finish_reset`, `configure_hc`, `suspend_rh`, `wakeup_rh`) and
  `uhci-hcd.h` (`USBLEGSUP_DEFAULT`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/usb/host/uhci-hcd.c
* Linux v6.12 `drivers/usb/host/ohci-hub.c` (`ohci_rh_resume`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/usb/host/ohci-hub.c
* Linux v6.12 `drivers/usb/host/ehci-hcd.c` (`ehci_resume`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/usb/host/ehci-hcd.c
* Linux v6.12 `drivers/usb/core/hub.c` (`usb_port_resume`,
  `check_port_resume_type`, `finish_port_resume`, `usb_root_hub_lost_power`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/usb/core/hub.c
* Linux v6.12 `drivers/hid/usbhid/hid-core.c` (`hid_io_error`, `hid_reset`):
  https://github.com/torvalds/linux/blob/v6.12/drivers/hid/usbhid/hid-core.c
* Microsoft KB 247251, CONFIGMG_Register_Device_Driver flag values (APM
  query/set/resume messages):
  https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/251.HTM
* Microsoft KB 196611, Error Code 29 after resuming from Suspend mode:
  https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/196/611.HTM
* Intel 82801CA/CAM (ICH3) datasheet, UHCI LEGSUP (C0h), and UHCI 1.1
  (USBCMD EGSM/FGR, global suspend/resume).
