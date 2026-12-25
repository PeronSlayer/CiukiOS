"""Deterministic Linux 6.1.100 firmware DMI compilation views."""
from pathlib import Path
import hashlib
import json
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
LINUX = ROOT / "third_party/linux-drm-6.1.100"


def views():
    inventory = json.loads((LINUX / 'UPSTREAM.json').read_text())['files']
    for name in ('drivers/firmware/dmi_scan.c', 'reference/dmi.h', 'reference/mod_devicetable.h'):
        if hashlib.sha256((LINUX / name).read_bytes()).hexdigest() != inventory[name]:
            raise RuntimeError('DMI upstream hash mismatch: ' + name)
    source = (LINUX / "drivers/firmware/dmi_scan.c").read_text()
    # sysfs publication is outside the native display-driver personality.
    # Keep every firmware scan/decoder, device, memory and matching routine.
    text = source[:source.index('#include <linux/types.h>')]
    text += source[source.index('#ifndef SMBIOS_ENTRY_POINT_SCAN_START'):source.index('static ssize_t raw_table_read')]
    text += source[source.index('/**\n *\tdmi_setup -'):]

    def replace(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise RuntimeError("DMI source changed: " + old)
        text = text.replace(old, new)

    # Validate lengths before pointer arithmetic or a field read. This is
    # the complete upstream walk, including SMBIOS2 count/SMBIOS3 end rules.
    replace('if (dm->length < sizeof(struct dmi_header)) {',
            'if (dm->length < sizeof(struct dmi_header) ||\n'
            '\t\t    dm->length > dmi_len - (size_t)(data - buf)) {')
    replace('if (dmi_ident[slot] || dm->length < index)\n',
            'if (dmi_ident[slot] || dm->length <= index)\n')
    replace('if (devname == dmi_empty_string)', 'if (!devname || devname == dmi_empty_string)')
    replace('if (data - buf < dmi_len - 1)\n\t\t\tdecode(dm, private_data);',
            'if (data - buf < dmi_len - 1)\n\t\t\tdecode(dm, private_data);\n\t\telse\n\t\t\tbreak;')
    replace('*(u16 *)(d + 0x7)', 'get_unaligned((u16 *)(d + 0x7))')
    replace('*(u16 *)(d + 0x9), *(u16 *)(d + 0xD)',
            'get_unaligned((u16 *)(d + 0x9)), get_unaligned((u16 *)(d + 0xD))')
    # Linux printk's UUID conversion, absent from the native formatter.
    replace('sprintf(s, "%pUl", d);', 'ldrm_dmi_uuid(s, d, true);')
    replace('sprintf(s, "%pUb", d);', 'ldrm_dmi_uuid(s, d, false);')
    # A module binding has a fresh firmware snapshot; the index cannot be a
    # function static surviving a previous device's release.
    replace('static int nr;', '/* binding-owned index */')
    a = text.index('static void __init save_mem_devices(')
    b = text.index('static void __init dmi_memdev_walk(', a)
    import re
    text = text[:a] + re.sub(r'\bnr\b', 'dmi_memdev_saved', text[a:b]) + text[b:]
    replace('return dmi_ident[field];',
            'return field > DMI_NONE && field < DMI_STRING_MAX ? dmi_ident[field] : NULL;')
    replace('} else if (dmi_ident[s]) {', '} else if (s < DMI_STRING_MAX && dmi_ident[s]) {')
    # BIOS is the platform boot contract. The original non-EFI scan path is
    # selected, rather than a second discovery algorithm.
    replace('efi_enabled(EFI_CONFIG_TABLES)', '0')
    replace('IS_ENABLED(CONFIG_DMI_SCAN_MACHINE_NON_EFI_FALLBACK)', '1')
    replace('dmi_base = get_unaligned_le64(buf + 16);',
            'if (get_unaligned_le64(buf + 16) > PHYS_ADDR_MAX) return 1;\n'
            '\t\tdmi_base = get_unaligned_le64(buf + 16);')
    records = (LINUX / 'reference/mod_devicetable.h').read_text()
    records = records[records.index('enum dmi_field {'):records.index('#define PLATFORM_NAME_SIZE')]
    header = (LINUX / 'reference/dmi.h').read_text()
    header = header[header.index('enum dmi_device_type {'):header.index('#else\n\nstatic inline int dmi_check_system')]
    header = header.replace('#ifdef CONFIG_DMI\n', '')
    return {'dmi_scan.inc': text,
            'dmi_records.h': '/* SPDX-License-Identifier: GPL-2.0-only\n'
                             ' * Generated from pinned Linux 6.1.100 declarations. */\n'
                             '#ifndef CIUKI_LDRM_DMI_RECORDS_H\n#define CIUKI_LDRM_DMI_RECORDS_H\n'
                             + records + header + '\n#endif\n'}


def generate(check=False):
    folder = LINUX / 'ciuki'
    if not check:
        folder.mkdir(exist_ok=True)
    for name, text in views().items():
        path = folder / name
        if check:
            if not path.is_file() or path.read_text() != text:
                raise RuntimeError('stale DMI view: ' + str(path))
        else:
            path.write_text(text)


if __name__ == '__main__':
    generate('--check' in sys.argv)
    print('Linux 6.1.100 complete DMI driver services: views PASS')
