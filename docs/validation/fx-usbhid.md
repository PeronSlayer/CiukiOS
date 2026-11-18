# fx-usbhid: Linux HID core as the universal USB HID driver

Owner request (2026-11-18): one universal USB HID mouse and keyboard driver.
It must handle:
- any mouse, with all its buttons and the vertical and horizontal wheels;
- report IDs and multi-interface receivers;
- boot and report protocol;
- the full keyboard mapping, including the Italian layout;
- consumer keys.

Lead decision: port Linux's HID core and HID input mapping whole, at a pinned
version, and list every change.

## What was ported

The ported files are Linux **v6.12**, unmodified, in `third_party/linux-hid`.
`SHA256SUMS` matches git.kernel.org, and `tests/host/usb/hid_linux_run.sh`
re-checks it.

| File | Role |
| --- | --- |
| `drivers/hid/hid-core.c` | HID 1.11 report-descriptor parser (`hid_open_report`, `hid_parser_*`, `fetch_item`), the report and field model, `hid_scan_report`, the resolution multiplier, input report processing (`hid_input_report`, `hid_report_raw_event`, `hid_process_report`, array and variable fields, ordering), output reports, `hid_add_device`, the HID bus probe and remove. |
| `drivers/hid/hid-input.c` | `hidinput_connect` and the complete usage mapping (`hidinput_configure_usage`, the `hid_keyboard[]` table, consumer, system, digitizer, game controller, LED), `hidinput_hid_event` (hat switches, high-resolution wheels, `hidinput_handle_scroll`), the LED worker. |
| `drivers/hid/hid-generic.c` | The generic driver: `hid_parse` and `hid_hw_start(HID_CONNECT_DEFAULT)`. |
| `drivers/hid/hid-quirks.c` | `hid_lookup_quirk` and `hid_ignore`, with Linux's device tables. |
| headers | `linux/{hid,hid-debug,hidraw,hiddev,hid_bpf,input}.h`, `linux/input/elan-i2c-ids.h`, `uapi/linux/{hid,hidraw,hiddev,input,input-event-codes}.h`, `drivers/hid/hid-ids.h`. |

`src/kernel/usb/hid_linux/build.py` compiles these four files and
`linux_port.c` with the kernel's CFLAGS. It adds Linux's own
`-fno-strict-overflow -fno-delete-null-pointer-checks` and the warning
exceptions Linux needs (listed in `flags()`). The result is linked into one
object whose only global symbols are the seam in `include/ciuki/hid_linux.h`:
`ciuki_hid_create`, `_report`, `_set_leds`, `_classes`, `_report_bytes` and
`_destroy`.

## Every difference from Linux

The service headers (`src/kernel/usb/hid_linux/include/ciuki_hid_linux.h`) and
`linux_port.c` replace kernel services. They change no HID logic:

1. **Memory.** `kmalloc` and its relatives use `ciuki_hid_platform_alloc`
   (`usb/hid_platform.c`). Objects up to the kernel heap's 2040-byte class
   come from the heap; larger ones come from whole contiguous pages. A size
   header serves `krealloc`. `vmalloc` and `kvmalloc` map to the same
   allocator.
2. **Locks, semaphores, wait queues, RCU.** They are no-ops. One USB worker
   owns each HID device and calls the core from one thread at a time.
3. **Work queues.** `schedule_work` runs the work at once. The only work item
   reached is hid-input's LED worker, which is run from the USB worker, where
   control transfers are allowed.
4. **Driver model.** `device_add` binds hid-generic and runs the HID bus probe
   (`hid_device_probe`). `device_del` runs the bus remove. No bus, driver,
   sysfs file or uevent is registered. `HID_QUIRK_HAVE_SPECIAL_DRIVER` is
   cleared before the probe, because no special driver is ported. This is the
   behaviour of Linux's documented `hid.ignore_special_drivers=1`.
5. **Input core.** `drivers/input/input.c` is replaced by `input_event`, which
   follows v6.12 `input_get_disposition`:
   - a key passes only when its state changes;
   - a relative axis passes only when its value is not zero;
   - an absolute axis is defuzzed and must change;
   - LED and FF events go to the device's `event` callback, which is
     `hidinput_input_event`, hence the LED worker.

   The input handlers (evdev, mousedev, kbd) are replaced by the CiukiOS bridge:
   - keys become CiukiOS set-1 positions through the generated
     `keycode_set1.h`;
   - `BTN_LEFT`, `RIGHT`, `MIDDLE`, `SIDE` and `EXTRA` become buttons 0-4
     (Windows: left, right, middle, XBUTTON1, XBUTTON2);
   - `REL_X`, `REL_Y`, `REL_WHEEL` and `REL_HWHEEL` pass through.
     `REL_*_HI_RES` are dropped, because hid-input also reports whole detents.
   - `KEY_VOLUMEUP`, `VOLUMEDOWN`, `MUTE`, `PLAYPAUSE`, `NEXTSONG`,
     `PREVIOUSSONG`, `BRIGHTNESSUP` and `BRIGHTNESSDOWN` become CiukiOS consumer
     actions 1-8;
   - other consumer and system keys keep their set-1 E0 positions, which is how
     Windows reports them.

   Autorepeat (`EV_KEY` value 2) is CiukiOS's own typematic on the USB side.
6. **Transport (`hid_ll_driver`).**
   - `raw_request` is the HID class GET_REPORT/SET_REPORT over the control
     pipe, as `usbhid_get_raw_report`/`usbhid_set_raw_report` do it: report
     ID 0 is not sent, and the wire report type is the enum + 1.
   - `output_report` answers `-ENOSYS`, so Linux's LED worker falls back to
     SET_REPORT, as for a device without an interrupt OUT endpoint.
   - `open` and `close` do nothing: the USB worker already polls.
7. **Not configured:**
   - `CONFIG_HID_BATTERY_STRENGTH`, `CONFIG_HIDRAW`, `CONFIG_USB_HIDDEV`,
     `CONFIG_DEBUG_FS`, `CONFIG_HID_BPF`, `CONFIG_PM`;
   - the special drivers (`hid-logitech-dj`, `hid-apple`, `hid-multitouch`, ...).

## The USB transport (`usb/usb_hid.c`)

`usb_hid_attach` reads the report descriptor and hands every HID interface to
`ciuki_hid_create`, as usbhid and hid-generic do in Linux. The interface goes
to the CiukiOS path in three cases:
- **Game controller.** If the mapping finds one, the interface keeps the
  bounded CiukiOS joystick layer (`hid_report.c`/`hid_input.c`). That layer
  owns the DirectInput capabilities, calibration, force feedback and the DOS
  game-port projection. Linux's joystick events are not used.
- **Report larger than the endpoint packet.** One poll carries one packet.
- **SET_PROTOCOL(report) refused** by the device.

In each case the existing CiukiOS path runs exactly as before, with the boot
protocol fallback, and the decision is logged:
`[usb] hid linux addr= interface= result= classes= path=ciukios reason=...`.

A Linux device logs:
`[usb] hid linux addr= interface= classes= keys= pointer= wheel= hwheel= consumer= leds=`.

Its events reach the merged input queue (`input_usb_event`) and the HID
extension for consumer actions (`input_hid_event`). The keyboard LEDs go
through `ciuki_hid_set_leds`, which runs Linux's LED worker.

## Horizontal wheel

- Kernel: `INPUT_HWHEEL` (input.h), merged like the vertical wheel. The grant
  delivers it as `CIUKI_INPUT_HWHEEL` (14): signed detents, positive to the
  right, the sign of Windows' WM_MOUSEHWHEEL. It is not pointer motion
  (`pointer_track`), and DOS sessions ignore it (`dosvm_fullscreen.c`).
- Desktop: it is routed to the focus window, as the vertical wheel is, except
  to DOS windows. libdeskui (`du_list_hwheel`) scrolls:
  - List view by columns;
  - details and trees with scrolling columns by three 8-pixel characters per
    detent (`SPI_GETWHEELSCROLLCHARS` default);
  - canvases that ask for wheel events receive `DU_POINTER_HWHEEL`.
- NetSurf: patch `0034-fx-usbhid-horizontal-wheel.patch` adds libnsfb mouse
  buttons 6 and 7 (the X11 convention). The framebuffer front end scrolls with
  `browser_window_scroll_at_point(±100, 0)`, as for buttons 4 and 5. The port
  (`surface.c`, `chrome.c`) maps `CIUKI_INPUT_HWHEEL` to them.
- Win32 (`user32/input.c`): WM_MOUSEHWHEEL (0x020E) exists from Windows Vista
  on. An image whose MajorSubsystemVersion is below 6 never receives it, as on
  Windows 98/2000/XP. Newer images receive it as Vista sends it.

## Brightness keys

`CIUKI_CONSUMER_BRIGHTNESS_UP`/`DOWN` (input_abi.h 7/8) step the backlight
exactly like the power flyout's arrow keys (`brightness_pick`,
`brightness_commit`) and show the OSD. This is the desktop's
`desk_shell_consumer`.

## Keyboard mapping

The table is Linux keycode → AT set 1 from keycodemapdb 54788039, with two
CiukiOS conventions:
- PrintScreen is E0 37;
- Pause is the synthetic 0x200.

The host test presses every usage of the old bounded table (04h-65h and the
eight modifiers) through the Linux path and requires the same set-1 position,
so every key, including the Italian layout's positions, stays where the
existing keymap expects it. The Italian positions checked are:
- `<>` (non-US backslash, 64h);
- è, +, ò, à, ù;
- AltGr.

hid-input adds every other key of the 256-entry `hid_keyboard[]` table:
International keys, F13-F24, the Japanese and Korean keys that have an
AT set-1 position, and keypad extras.

## Tests

- `tests/host/usb/hid_linux_run.sh`:
  - checks the vendored bytes and the generated keycode table;
  - boot keyboard/mouse (HID 1.11 Appendix E): every old usage, the Italian
    positions, rollover, LEDs, held keys released at removal;
  - the trial receiver 046d:c52b, both interfaces: right button, 12-bit axes,
    wheel, AC Pan, buttons 4/5, consumer volume/mute/play and brightness,
    system control, vendor and unknown IDs, short reports;
  - Linux's selftest devices:
    - button, wheel, two-wheel, MI dongle and resolution-multiplier mice
      (feature SET_REPORT seen);
    - plain, array, LED, Primax and Apple keyboards;
    - Saitek and Asus gamepads (joystick class);
  - 3000 mutated descriptors with random reports under ASan/UBSan: no crash,
    no leak, every event in range.
- `tests/host/usb/run.sh`, `input_grant_linux_test --linux`: end to end
  through `usb_hid_attach`/`usb_hid_poll`, the production merged queue and a
  real input grant:
  - right button down and up, motion, wheel, horizontal wheel, consumer
    volume, release at removal;
  - keyboard key and text;
  - Caps Lock LED by SET_REPORT.
- `tests/host/desktop/test_desktop.py`, `tests/host/netsurf/test_surface.py`
  and `tests/host/win32/user32/test_user32.py` compile and run the desktop,
  browser and USER changes.

## Sources

- Linux v6.12, git.kernel.org:
  - `drivers/hid/{hid-core,hid-input,hid-generic,hid-quirks}.c`
  - `drivers/input/input.c` (`input_get_disposition`)
  - `drivers/hid/usbhid/hid-core.c` (`usbhid_*_raw_report`)
  - `tools/testing/selftests/hid/tests`
- HID 1.11 (Device Class Definition for HID), 6.2.2, 7.2 and Appendices B and E.
- keycodemapdb `data/keymaps.csv`:
  https://gitlab.com/keycodemap/keycodemapdb/-/tree/54788039c0b3486a8883090d6736c2500177af29
- Microsoft, "WM_MOUSEHWHEEL message" (Windows Vista and later):
  https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-mousehwheel
- Microsoft, "Keyboard Scan Code Specification" (USB HID usage to set-1 translation).
