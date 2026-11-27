/* fx-usbstick: the Linux v6.12 usb-storage unusual-device table as data.
 *
 * The US_FL_* flags come from the unmodified include/linux/usb_usual.h and
 * the USB_SC_* / USB_PR_* codes from include/linux/usb/storage.h, both
 * vendored byte-identical in third_party/linux-usb-storage/ (see its
 * README.md and SHA256SUMS). usb_storage.c builds the two parallel tables of
 * Linux from the unmodified drivers/usb/storage/unusual_devs.h exactly as
 * drivers/usb/storage/usual-tables.c (usb_storage_usb_ids[], the match data
 * and flags) and drivers/usb/storage/usb.c (us_unusual_dev_list[], the
 * names, protocol/transport overrides and init function) do.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_USB_QUIRKS_H
#define CIUKI_USB_QUIRKS_H
#include <stdint.h>
#include <stdbool.h>

/* Linux include/linux/mod_devicetable.h struct usb_device_id, reduced to
 * the fields usual-tables.c fills through USB_DEVICE_VER() and
 * USB_INTERFACE_INFO() (include/linux/usb.h). driver_info holds the US_FL_*
 * flags (all of them fit in 32 bits in v6.12). usb_usual.h declares the
 * table with this type; usb_interface is only named by a prototype there. */
struct usb_interface;
struct usb_device_id {
    uint16_t match_flags;
    uint16_t idVendor, idProduct, bcdDevice_lo, bcdDevice_hi;
    uint8_t bInterfaceClass, bInterfaceSubClass, bInterfaceProtocol;
    uint32_t driver_info;
};
/* include/linux/mod_devicetable.h USB_DEVICE_ID_MATCH_* (subset used). */
#define USB_DEVICE_ID_MATCH_VENDOR       0x0001
#define USB_DEVICE_ID_MATCH_PRODUCT      0x0002
#define USB_DEVICE_ID_MATCH_DEV_LO       0x0004
#define USB_DEVICE_ID_MATCH_DEV_HI       0x0008
#define USB_DEVICE_ID_MATCH_INT_CLASS    0x0080
#define USB_DEVICE_ID_MATCH_INT_SUBCLASS 0x0100
#define USB_DEVICE_ID_MATCH_INT_PROTOCOL 0x0200

#include "../../../../third_party/linux-usb-storage/include/linux/usb_usual.h"

/* drivers/usb/storage/usb.h struct us_unusual_dev. Linux keeps a pointer
 * to the subdriver initialisation function; none of them is ported (see
 * third_party/linux-usb-storage/README.md), so the entry keeps its name. */
struct us_unusual_dev {
    const char *vendorName, *productName;
    uint8_t useProtocol, useTransport;
    const char *initFunction; /* NULL when the entry names none */
};
extern const struct us_unusual_dev us_unusual_dev_list[];
extern const unsigned usb_storage_usb_id_count; /* entries, terminator excluded */

/* usb_match_id() over usb_storage_usb_ids[] in table order, the first
 * matching entry winning (drivers/usb/core/driver.c usb_match_device and
 * usb_match_one_id_intf, including its rule that a vendor-specific device
 * class (FFh) matches interface entries only together with a vendor ID).
 * The interface is mass storage (class 08h) with the given subclass and
 * protocol. Returns the entry index, or -1 when nothing matches. */
int usb_storage_quirk_match(uint16_t vendor, uint16_t product, uint16_t bcd,
                            uint8_t device_class, uint8_t subclass, uint8_t protocol);
#endif
