# Linux usb-storage unusual-device table for CiukiOS

These files come from Linux **v6.12** (the version the tree pins for its other
Linux code) and are kept **byte-identical**:

- `drivers/usb/storage/unusual_devs.h`: the unusual-device table of the
  usb-storage driver (vendor, product, bcdDevice range, names, subclass and
  protocol overrides, subdriver initialisation function, `US_FL_*` flags).
- `include/linux/usb_usual.h`: the `US_FL_*` flag values.
- `include/linux/usb/storage.h`: the `USB_SC_*` subclass and `USB_PR_*`
  protocol codes and the BOT CBW/CSW constants, included by `usb_usual.h`.

`SHA256SUMS` and `UPSTREAM.json` record the original bytes and git blob ids.
They were taken from kernel.googlesource.com (the git.kernel.org mirror; the
git.kernel.org web front end refused automated requests on 2026-11-22) and
compared byte for byte with GitHub's copy of tag v6.12. **No file is
modified.** `tests/host/usb/storage_run.sh` checks `SHA256SUMS` before it runs
the quirk tests.

## How CiukiOS uses them

`src/kernel/usb/usb_storage.c` includes `unusual_devs.h` twice, defining
`UNUSUAL_DEV`/`COMPLIANT_DEV`/`USUAL_DEV` as Linux does in
`drivers/usb/storage/usual-tables.c` (`usb_storage_usb_ids[]`: match data and
flags) and `drivers/usb/storage/usb.c` (`us_unusual_dev_list[]`: names,
overrides, initialisation function). At bind time the device is matched as
`usb_match_id()` does (`drivers/usb/core/driver.c`, first entry wins,
bcdDevice range inclusive, vendor-specific device class rule), and the
entry's overrides and flags are applied as `get_device_info()` and
`scsiglue.c device_configure()` do. `src/kernel/include/ciuki/usb_quirks.h`
declares the tables; `src/kernel/include/linux/usb/storage.h` is a
forwarding shim so that the unmodified `usb_usual.h` finds
`<linux/usb/storage.h>` on the kernel include path.

No usb-storage subdriver (`ums-*`) is ported. As in a kernel built without
them, `unusual_devs.h` defines `NO_SDDR09` itself, `CONFIG_USB_UAS` is off
(so `unusual_uas.h` is not used), and the `ignore_ids[]` list of
`usual-tables.c`, made only from the tables of configured subdrivers, is
empty. The subdriver initialisation functions named by some entries
(`usb_stor_huawei_e220_init`, `usb_stor_euscsi_init`, `option_ms_init`,
`sierra_ms_init`, `usb_stor_ucr61s2b_init`: modem mode switching and SCM
eUSCSI bridges) run before GET MAX LUN, where Linux v6.12
`usb_stor_acquire_resources` runs `initFunction`: they are ported (not
vendored) in `src/kernel/usb/usb_storage.c` from `initializers.c`,
`option_ms.c` and `sierra_ms.c` (v6.12; `sierra_ms.c` with the 6.12.118
fix "only a full transfer is valid"), command bytes copied verbatim; a probe
failure (a modem switched away from mass storage) leaves the interface
unbound (fx-usbstick round 2). Entries whose overrides select a
transport other than bulk-only or a command set other than transparent SCSI
or RBC leave the interface unbound, as Linux does without that transport.
The flags honoured and ignored are listed in the driver comments and in the
fx-usbstick validation record.

License: GPL-2.0 (`COPYING.GPL-2`; `unusual_devs.h` is GPL-2.0+,
`usb_usual.h` and `usb/storage.h` GPL-2.0). Notices: `NOTICE.txt`.
