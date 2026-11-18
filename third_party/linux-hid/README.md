# Linux HID core for CiukiOS

These files come from Linux **v6.12**:

- `drivers/hid/hid-core.c`: the report-descriptor parser, the report and
  field model, the input report processing and the transport API.
- `drivers/hid/hid-input.c`: the HID usage to input event mapping.
- `drivers/hid/hid-generic.c`: the generic HID driver.
- `drivers/hid/hid-quirks.c`: the device quirk and ignore tables.
- `drivers/hid/hid-ids.h`, plus the headers the four files include:
  - `include/linux/{hid,hid-debug,hidraw,hiddev,hid_bpf,input}.h`
  - `include/linux/input/elan-i2c-ids.h`
  - `include/uapi/linux/{hid,hidraw,hiddev,input,input-event-codes}.h`
- `tools/testing/selftests/hid/tests/test_{mouse,keyboard,gamepad,apple_keyboard}.py`:
  the report descriptors that Linux tests its HID core with. They are used
  only by the CiukiOS host tests.

`SHA256SUMS` and `UPSTREAM.json` record the original bytes, checked against
git.kernel.org. **No upstream file is modified.** They compile against the
Linux service headers in `src/kernel/usb/hid_linux/include/`, which are
listed in `ciuki_hid_linux.h`. The glue is `src/kernel/usb/hid_linux/linux_port.c`
and the transport is `src/kernel/usb/usb_hid.c`. Every difference from
Linux's run-time behaviour is listed in
[docs/validation/fx-usbhid.md](../../docs/validation/fx-usbhid.md).

`keycodemapdb/` holds `data/keymaps.csv`, `README` and `LICENSE.BSD` from
keycodemapdb commit `54788039c0b3486a8883090d6736c2500177af29`. keycodemapdb
is dual GPL-2.0-or-later / BSD-3-Clause. It is the source of the Linux
keycode to AT set-1 table, which `tests/host/usb/gen_hid_keycodes.py`
generates into `src/kernel/usb/hid_linux/keycode_set1.h`.

**Not ported:**
- the special drivers: `hid-logitech-dj`, `hid-apple`, `hid-multitouch` and
  the other per-vendor drivers;
- `hidraw`, `hiddev` and debugfs;
- HID battery strength;
- HID-BPF.

**Host gate:** `nice -n 19 bash tests/host/usb/hid_linux_run.sh`. It also
runs from `tests/host/usb/run.sh`.

License: GPL-2.0 (`COPYING.GPL-2`; the HID core files are GPL-2.0-or-later). Notices: `NOTICE.txt`, shipped in `/system/licenses`.
