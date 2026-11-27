/* fx-kmod K1 loader fixtures: the fake kernel export table the fixture
 * module links against (name, address, version, kind). make_fixture.py
 * parses these lines to stamp .ckm.versions; kmod_loader_test.c builds its
 * export table from them. SPDX-License-Identifier: GPL-2.0-only */
KMOD_FIXTURE_EXPORT(__stack_chk_fail, 0xc0100100u, 0x5c4e1a01u, CKM_EXPORT_CODE)
KMOD_FIXTURE_EXPORT(__stack_chk_guard, 0xc0300010u, 0x5c4e1a02u, CKM_EXPORT_DATA)
KMOD_FIXTURE_EXPORT(fixture_kernel_ticks, 0xc0300020u, 0x7a11ce03u, CKM_EXPORT_DATA)
KMOD_FIXTURE_EXPORT(fixture_long_200_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx, 0xc0100230u, 0x71e000c8u, CKM_EXPORT_CODE)
KMOD_FIXTURE_EXPORT(fixture_long_59_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx, 0xc0100200u, 0x71e0003bu, CKM_EXPORT_CODE)
KMOD_FIXTURE_EXPORT(fixture_long_60_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx, 0xc0100210u, 0x71e0003cu, CKM_EXPORT_CODE)
KMOD_FIXTURE_EXPORT(fixture_long_61_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx, 0xc0100220u, 0x71e0003du, CKM_EXPORT_CODE)
KMOD_FIXTURE_EXPORT(klog, 0xc0101000u, 0x10c0a504u, CKM_EXPORT_CODE)
KMOD_FIXTURE_EXPORT(memcpy, 0xc0100200u, 0x3e3c0405u, CKM_EXPORT_CODE)
KMOD_FIXTURE_EXPORT(memset, 0xc0100300u, 0x3e5e0406u, CKM_EXPORT_CODE)
