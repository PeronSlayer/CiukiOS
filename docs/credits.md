# Credits and third-party notices

CiukiOS is dedicated to Ciuki, the dog in the original boot splash. *Classic computing, one woof at a time.*

This is the authoritative list of third-party components shipped in the CiukiOS image or used to build it. The system's **About CiukiOS** window (Credits and Licences tabs) shows the same entries (`apps/desktop/credits.inc`); `tests/host/test_credits.py` checks this file against the dialog data, the pins in `config/` and the notice files, so the three cannot drift. Notices installed in the image live in `/system/licenses` (the Licence files button of the Licences tab opens that folder in Files).

Status: **image** is installed in the image, **build only** is used to build or test it, **source only** is kept in the repository but not installed, **integrating** is being integrated and its notice is added with the integration.

## System

| Component | Version / pin | Licence | Notice | Status |
| --- | --- | --- | --- | --- |
| CiukiOS kernel, desktop, tools | this release | GPL-2.0 | `LICENSE` | image |
| CiukiOS SDK and libciuki | this release | MIT | `sdk/LICENSE` | image |
| newlib C library | 4.5.0.20241231 | BSD-style | `sdk/newlib/recipe.json` | image |
| FreeType | 2.13.3 | FTL | `config/sdk-pins.json` | image |
| Brotli decoder (FreeType WOFF2) | 1.2.1 | MIT | `third_party/brotli/LICENSE` | image |
| Liberation, Noto, Inter fonts | see fonts | SIL OFL 1.1 | `assets/fonts/LICENSES.TXT` | image |
| Twemoji (Twitter and contributors) | 16.0.1 | CC-BY 4.0 graphics; MIT code | `assets/emoji/README.md` | image |
| Unicode emoji and CLDR annotations | 16.0 / CLDR 46 | Unicode-3.0 | `assets/emoji/UNICODE-LICENSE` | image |
| jitterentropy-library | 3.7.0 | BSD-3 or GPL-2.0 | `docs/licenses/jitterentropy-3.7.0-NOTICES.txt` | image |
| ACPICA | 20260930 | GPL-2.0-only (elected) | `docs/licenses/acpica-20260930-NOTICE.txt` | image |
| Linux Synaptics/ALPS protocols | v6.12 | GPL-2.0-only | `docs/licenses/linux-v6.12-touchpad-NOTICES.txt` | image |
| Linux serial mouse wire equations | v6.12 | GPL-2.0-or-later | `docs/licenses/serial-mouse-NOTICE.txt` | image |
| pixman, X11 regions | 0.46.4 | MIT | `third_party/pixman` | integrating |
| Linux ata_piix.c algorithms | v6.12 | GPL-2.0-or-later | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux pata_via.c algorithms | v6.12 | GPL-2.0-only | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux pata_sis.c algorithms | v6.12 | GPL-2.0-only | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux pata_ali.c algorithms | v6.12 | GPL (v2 selected) | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux pata_amd.c algorithms | v6.12 | GPL-2.0-only | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux libata-pata-timings.c algorithms | v6.12 | GPL-2.0-or-later | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux libata-core.c device quirks | v6.12 | GPL-2.0-or-later | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux lib/glob.c glob_match | v6.12 | Dual MIT/GPL | `docs/licenses/ata-chipset-NOTICES.txt` | image |
| Linux pata_pdc202xx_old.c algorithms | v6.12 | GPL-2.0-only | `docs/licenses/ata-addin-NOTICES.txt` | image |
| Linux pata_pdc2027x.c algorithms | v6.12 | GPL-2.0-or-later | `docs/licenses/ata-addin-NOTICES.txt` | image |
| Linux pata_hpt366.c algorithms | v6.12 | GPL-2.0-only | `docs/licenses/ata-addin-NOTICES.txt` | image |
| Linux pata_hpt37x.c algorithms | v6.12 | GPL-2.0-only | `docs/licenses/ata-addin-NOTICES.txt` | image |
| Linux pata_hpt3x2n.c algorithms | v6.12 | GPL-2.0-only | `docs/licenses/ata-addin-NOTICES.txt` | image |
| dmraid pdc/hpt metadata constants | pinned blobs in notice | GPL-2.0+ / BSD-3-Clause | `docs/licenses/ata-addin-NOTICES.txt` | image |
| FreeBSD md_promise.c signature | releng/14.2, blob | BSD-2-Clause | `docs/licenses/ata-addin-NOTICES.txt` | image |
| PCI ID Repository | 2026.10.01 | GPL-2.0-or-later | `docs/licenses/hwids-NOTICES.txt` | image |
| USB ID Repository (hwdata) | 2026.06.26 | GPL-2.0-or-later | `docs/licenses/hwids-NOTICES.txt` | image |
| Radeon MMIO 2D register port | Linux 6.12, ATI 6.14.6 | GPL-2.0 and MIT | `docs/licenses/radeon2d-NOTICES.txt` | image |
| Radeon CP firmware | linux-fw 505662b1 | MIT | `third_party/firmware/radeon/LICENSE` | image |
| X.Org nv 2D engine | 0b6619fe | MIT-style | `docs/licenses/nv2d-NOTICES.txt` | integrating |
| NVIDIA PIO FIFO table | Linux v6.12 | NVIDIA permissive | `docs/licenses/nv2d-NOTICES.txt` | integrating |
| Intel 2D: Haiku and Intel | r1beta5 / Linux v6.7 | MIT | `docs/licenses/intel2d-NOTICES.txt` | image |
| VIA UniChrome native 2D port | v6.12 / 947c2727 | GPL-2.0 + MIT | `docs/licenses/unichrome-NOTICES.txt` | image |
| SiS 2D (Thomas Winischhofer) | Linux v6.12 / X.Org | GPL-2.0-or-later / BSD-3 | `docs/licenses/sis-2d-NOTICES.txt` | image |
| Matrox native 2D donor (Linux fbdev) | Linux v6.12 | GPL-2.0-only / GPL-2.0 | `docs/licenses/matrox-linux-v6.12-NOTICES.txt` | image |
| VMware SVGA protocol header | 8f0cf7c03597 | MIT | `docs/licenses/vmware-svga-NOTICES.txt` | image |
| Linux Trident Blade/XP engine | v6.12 | GPL-2.0-only | `docs/licenses/trident-blade-NOTICES.txt` | image |
| Linux ntfs3 LZNT1 codec | v6.12.118 | GPL-2.0 | `docs/licenses/linux-ntfs3-lznt-v6.12-NOTICES.txt` | image |
| Haiku ATI Mach64 driver fragments | r1beta5 (a1f00118db8b) | MIT | `docs/licenses/haiku-mach64-NOTICES.txt` | image |
| Haiku ATI 2D driver fragments | r1beta5 | MIT | `docs/licenses/haiku-rage128-NOTICES.txt` | image |
| X.Org Cirrus DDX | 1.5.3 | MIT/X11 | `third_party/xf86-video-cirrus-1.5.3/NOTICE.txt` | image |
| Haiku 3dfx driver fragments | r1beta5 | MIT | `docs/licenses/haiku-r1beta5-3dfx-NOTICES.txt` | image |
| Haiku S3 Trio64 and ViRGE fragments | r1beta5 | MIT | `docs/licenses/haiku-s3-r1beta5-NOTICES.txt` | image |
| Linux i810 framebuffer driver | 6.12 | GPL-2.0 | `docs/licenses/intel-legacy-2d-NOTICES.txt` | image |
| X.Org i740 display driver | 1f13c18a1791 | MIT-style | `docs/licenses/intel-legacy-2d-NOTICES.txt` | image |
| NeoMagic 2D engine and cursor | v6.12 / X 6661bdd | GPL-2.0 and X11 | `docs/licenses/neomagic-NOTICES.txt` | image |
| X.Org Chips HiQV engine and cursor | 9187d76bd4f8 | X11/MIT; header unspecified | `docs/licenses/chipshiqv-NOTICES.txt` | image |
| X.Org xf86-video-nv, NV03 Riva paths | 2.1.17 | MIT | `third_party/xf86-video-nv-2.1.17/NOTICE.txt` | image |
| Linux agpgart and DRM AGP layer | Linux v6.1.100 | GPL-2.0; MIT-style grants | `third_party/linux-agpgart/NOTICE.txt` | image |
| Linux HID core | Linux v6.12 | GPL-2.0, BSD-3-Clause | `third_party/linux-hid/NOTICE.txt` | image |
| Linux exFAT file system driver | Linux v6.12.118 | GPL-2.0-or-later; GPL-2.0 | `third_party/linux-exfat/NOTICE.txt` | image |
| Linux usb-storage unusual-device table | Linux v6.12 | GPL-2.0+; GPL-2.0 | `third_party/linux-usb-storage/NOTICE.txt` | image |
| Linux shared DRM services | Linux v6.1.100 | GPL-2.0; MIT-style grants | `third_party/linux-drm-6.1.100/NOTICE.txt` | image |
| Linux ACPI video backlight detection | Linux v6.1.100 | GPL-2.0 | `third_party/linux-acpi-6.1.100/NOTICE.txt` | image |
| Linux Radeon KMS module | Linux v6.1.100 | MIT; GPL-2.0; UAPI exception | `third_party/linux-radeon-6.1.100/NOTICE.txt` | image |
| Linux vmwgfx module | Linux v6.1.100 | GPL-2.0 OR MIT; per file | `third_party/linux-vmwgfx-6.1.100/NOTICE.txt` | image |
| X.Org VMware DDX | 13.4.0 | MIT/X11 | `third_party/xf86-video-vmware-13.4.0/NOTICE.txt` | image |
| libdrm Radeon surface allocator | 2.4.110 | MIT | `third_party/libdrm-2.4.110/NOTICE.txt` | image |
| Linux DRI1 DRM modules | Linux v6.1.100 | GPL-2.0; MIT-style grants | `third_party/linux-dri1-drm/NOTICE.txt` | image |
| Linux Savage DRM | Linux v6.1.100 | GPL-2.0; MIT-style grants | `third_party/linux-savage-drm/NOTICE.txt` | image |
| Linux nouveau DRM and TTM | Linux v3.3 | MIT-style grants; GPL-2.0 | `third_party/linux-nouveau-3.3/NOTICE.txt` | image |
| Linux nouveau DRM (GeForce FX to 7) | Linux v6.1.100 | MIT; GPL-2.0 | `third_party/linux-nouveau-6.1.100/NOTICE.txt` | image |
| X.Org nouveau DDX | 1.0.1 | MIT/X11 | `third_party/xf86-video-nouveau-1.0.1/NOTICE.txt` | image |
| libdrm_nouveau (GeForce FX to 7) | 2.4.110 | MIT | `third_party/libdrm-2.4.110/NOTICE.txt` | image |
| VIA Chrome9 HD DRM and Gallium drivers | f27a5925 | GPL-2.0-only; MIT | `third_party/via-chrome9-f27a5925/NOTICE.txt` | image |
| Linux DRM helpers for Chrome9 | Linux v6.1.100 / v7.2 | GPL-2.0; MIT; per file | `third_party/linux-chrome9-support/README.md` | image |
| X.Org modesetting DDX | 0.9.0 | MIT/X11 | `third_party/xf86-video-modesetting-0.9.0/NOTICE.txt` | image |
| Mesa NIR passes for Chrome9 | 26.2.2 | MIT | `third_party/mesa-26.2.2-nir/NOTICE.txt` | image |
| Matrox WARP microcode | linux-firmware | Matrox permissive | `third_party/linux-firmware/matrox/LICENSE.mga` | image |
| ATI Rage 128 CCE microcode | linux-firmware | MIT | `third_party/linux-firmware/r128/COPYING.MIT` | image |
| libdrm headers | 2.4.134 | MIT | `third_party/libdrm-headers/NOTICE.txt` | image |
| libdrm_nouveau | 2.4.33 | MIT | `third_party/libdrm-nouveau/NOTICE.txt` | image |
| Mesa DRI drivers and headers | 7.11.2 | MIT; GPL-3.0+ exception | `third_party/mesa-7.11.2/NOTICE.txt` | image |
| Mesa Gallium core and drivers | 21.3.9 | MIT; BSD, BSL, Apache | `third_party/mesa-21.3.9/NOTICE.txt` | image |
| Mesa historical DRI clients | 6.5.3 | MIT; per-driver notices | `third_party/mesa-6.5.3-historical/NOTICE.txt` | image |
| Historical DRI protocol headers | 6.5.3 | MIT; per-file notices | `third_party/mesa-6.5.3-historical/NOTICE.txt` | image |
| Historical S3 ViRGE DRM | b41983cae938 | Author-only; core MIT | `third_party/historical-dri1-drm/s3v/NOTICE.txt` | image |
| Historical Trident DRM | 774076fdf655 | MIT-style | `third_party/historical-dri1-drm/trident/NOTICE.txt` | source only |
| Historical S3 ViRGE DDX | a59290521463 | MIT; author-only 3D | `third_party/historical-dri1-ddx/s3v/NOTICE.txt` | image |
| Historical Trident DDX | 531140293054 | MIT-style | `third_party/historical-dri1-ddx/trident/NOTICE.txt` | image |
| Utah-GLX Riva 128 GLX driver | cvs-20010702 | NVIDIA grant; MIT/XFree86 | `third_party/utah-glx-historical/NOTICE.txt` | image |
| X.Org client headers (Utah-GLX) | 2024.1 / 1.8.12 | MIT/X11 (Open Group) | `third_party/xorg-client-headers/NOTICE.txt` | image |
| X.Org fontsproto (font records) | 2.1.0 | MIT/X11 | `third_party/fontsproto-2.1.0/COPYING` | image |
| X.Org libXfont (glyphs, pattern cache) | 1.4.1 | MIT/X11 | `third_party/libXfont-1.4.1/COPYING` | image |
| X.Org xf86driproto (DRI headers) | 2.1.0 | MIT/X11 | `third_party/xf86driproto-2.1.0/COPYING` | image |
| X.Org videoproto (Xv and XvMC headers) | 2.3.2 | MIT/X11 | `third_party/videoproto-2.3.2/Xv.h` | image |
| libtxc_dxtn S3TC/DXTn library | 1.0 (Mesa 21.3.9 copy) | MIT | `third_party/libtxc_dxtn/texcompress_s3tc_tmp.h` | image |
| 3dfx Glide 3 library (glide3x h5) | sezero 2f226f0f | 3dfx Glide Source Code GPL | `third_party/glide3x/NOTICE.txt` | image |
| 3dfx Glide 2 and 3 (Voodoo, Voodoo2) | sezero 2f226f0f | 3dfx Glide Source Code GPL | `third_party/glide3x/NOTICE.txt` | image |
| Mesa 3D core and fxMesa (3dfx Glide) | 6.2.1 | MIT | `third_party/mesa-6.2.1/NOTICE.txt` | image |
| X.Org xf86-video-mach64 | 6.9.7 | MIT/X11 | `third_party/xf86-video-mach64-6.9.7/NOTICE.txt` | image |
| X.Org xf86-video-s3virge | 1.10.4 | MIT | `third_party/xf86-video-s3virge-1.10.4/NOTICE.txt` | image |
| X.Org xf86-video-savage | 2.3.9 | MIT | `third_party/xf86-video-savage-2.3.9/upstream/COPYING` | image |
| X.Org xf86-video-tdfx | 1.5.0 | MIT/X11 | `third_party/xf86-video-tdfx-1.5.0/NOTICE.txt` | image |
| X.Org xf86-video-vesa | 2.3.0 | MIT | `third_party/xf86-video-vesa-2.3.0/upstream/COPYING` | image |
| X.Org server headers (xaa, vgaHW) | 1.7.7 | MIT/X11 | `third_party/xorg-server-headers/COPYING` | image |
| Linux MII definitions | Linux v6.12 | GPL-2.0 WITH syscall-note | `third_party/linux-net-6.12/README.md` | image |
| Linux SATA controller sequences | Linux v6.12 | GPL-2.0 / GPL-2.0-or-later | `third_party/linux-sata/README.md` | image |
| Linux i915 DRM module | Linux v6.1.100 | MIT; GPL-2.0 | `third_party/linux-i915-6.1.100/NOTICE.txt` | image |
| libdrm_intel | 2.4.33 | MIT | `third_party/libdrm-intel/NOTICE.txt` | image |

| X.Org Intel DDX | 2.21.15 | MIT/X11 | `third_party/xf86-video-intel-2.21.15/NOTICE.txt` | build only |
| X.Org i740 DDX | 1.3.6 | MIT/X11 | `third_party/xf86-video-i740-1.3.6/upstream/COPYING` | image |
| X.Org Matrox DDX | 2.0.1 | MIT/X11 | `third_party/xf86-video-mga-2.0.1/NOTICE.txt` | image |
| X.Org OpenChrome DDX | 0.6.0 | MIT/X11 | `third_party/xf86-video-openchrome-0.6.0/NOTICE.txt` | image |
| X.Org Rage 128 DDX | 6.12.1 | MIT/X11 | `third_party/xf86-video-r128-6.12.1/NOTICE.txt` | image |
| X.Org Trident DDX | 1.4.0 | MIT/X11 | `third_party/xf86-video-trident-1.4.0/NOTICE.txt` | image |
| newlib shared DDX math | 4.5.0.20241231 | Sun fdlibm / per-file grants | `third_party/newlib-xddx-math/upstream/COPYING.NEWLIB` | image |
| Historical Mesa S3V client | 6.5.3 | MIT / per-file grants | `third_party/mesa-6.5.3-historical/NOTICE.txt` | image |
| Historical Mesa Trident client | 6.5.3 | MIT / per-file grants | `third_party/mesa-6.5.3-historical/NOTICE.txt` | build only |
| Historical Trident DRI DDX | 53114029 | Permissive / no-publicity | `third_party/historical-dri1-ddx/trident/NOTICE.txt` | image |
| Historical S3 ViRGE DRI DDX | a5929052 | Per-file; author-only S3V | `third_party/historical-dri1-ddx/s3v/NOTICE.txt` | image |
| Trident DRM original branch | 774076fd | Permissive / per-file grants | `third_party/historical-dri1-drm/trident/NOTICE.txt` | source only |
| S3 ViRGE DRM original branch | b41983ca | Per-file; author-only S3V | `third_party/historical-dri1-drm/s3v/NOTICE.txt` | image |

Utah-GLX Riva 128 driver notice (required by its NVIDIA grant): Copyright 1993-1999 NVIDIA,
Corporation. All rights reserved.

ACPICA's audited sources are retained under `third_party/acpica/`; the serial
mouse adaptation's exact upstream file and authors are in its notice above.

## DOS

| Component | Version / pin | Licence | Notice | Status |
| --- | --- | --- | --- | --- |
| FreeDOS kernel (unified base) | 2043 | GPL-2.0-or-later | `third_party/freedos/1.3/COPYING` | image |
| FreeCOM | 0.85a | GPL-2.0 | `third_party/freedos/1.3/COPYING` | image |
| SHARE | 2006a | GPL | `third_party/freedos/1.3/COPYING` | image |
| CiukiDOS code in the unified kernel | this release | GPL-2.0-or-later | `docs/licenses/CiukiDOS-unified-kernel-GRANT.md` | image |
| Jemm and JLOAD | e96bb6bb | Artistic and MIT | `third_party/jemm/Artistic.txt` | source only |
| CTMouse | fork snapshot | GPL-2.0 | `third_party/ctmouse/copying` | source only |
| DOS Navigator | 1.51 | RIT BSD-style | `third_party/DOSNavigator/README.TXT` | source only |
| VSBHDA and DBOPL (OPL3) | 75fa4bb | GPL-2.0-or-later | `third_party/vsbhda/LICENSE` | image |
| DOSFSCK (Startup Disk checker) | 2.11.DOS3 | GPL-2.0-or-later | `third_party/dosfsck/NOTICE.txt` | image |
| XCDROM (Startup Disk IDE CD-ROM driver) | 2.2 | GPL-2.0 | `third_party/xcdrom-2.2/COPYING` | image |
| SHSUCDX (Startup Disk CD-ROM redirector) | 3.08a | Freeware | `third_party/freedos/1.3/rescue/shsucdx.zip` | image |

The Startup Disk CD-ROM drivers come from public upstream archives since
fx-relaudit (2026-12-19): XCDROM 2.2 is the upstream `xcdrom22.zip`, and
SHSUCDX is the FreeDOS 1.3 package (version 3.08a), which replaces the
SHSUCDX 3.02 binary taken before from the private `third_party/drivers`
collection. SHSUCDX's freeware notice is `DOC/SHSUCDX/SHSUCDX.TXT` inside that
package; the image installs it with the XCDROM manual and licence as
`/System/Rescue/CDNOTICE.TXT`.

## Windows compatibility

| Component | Version / pin | Licence | Notice | Status |
| --- | --- | --- | --- | --- |
| Wine reused DLLs | 10.0 | LGPL-2.1-or-later | `third_party/wine/COPYING.LIB` | image |
| Wine 9.0 Direct3D modules | 9.0 | LGPL-2.1-or-later | `third_party/wine9-d3d/COPYING.LIB` | image |
| musl C library parts in Wine | see notice | MIT | `third_party/wine/musl-COPYRIGHT.txt` | image |
| libmspack (CHM, LZX, SZDD readers) | 55d50197 | LGPL-2.1-only | `sdk/win32/lz32/mspack/COPYING.LIB` | image |
| NSIS installer fixture | 2.51 | zlib/libpng | `third_party/nsis/COPYING` | build only |

## Network and browser

| Component | Version / pin | Licence | Notice | Status |
| --- | --- | --- | --- | --- |
| lwIP | 2.2.1 | BSD-3-Clause | `docs/licenses/lwip-2.2.1-BSD-3-Clause.txt` | image |
| Linux Ethernet units | v6.12 | GPL-2.0 (upstream grants) | `third_party/linux-netport2-6.12/NOTICE.txt` | image |
| NetSurf and its libraries | 3.11 | GPL-2.0 with MIT libraries | `config/netsurf.json` | integrating |
| RISC OS !Unicode tables (Mail charsets) | NetSurf 3.11 | Apache-2.0; Unicode data | `config/netsurf.json` | image |
| Duktape (NetSurf JavaScript) | 2.7.0 (NetSurf 3.11) | MIT | `config/netsurf.json` | image |
| QuickJS-ng (NetSurf JavaScript) | 0.18.0 | MIT | `third_party/quickjs-ng/LICENSE` | image |
| nsgenbind (build tool) | 0.9 (NetSurf 3.11) | MIT | `config/netsurf.json` | build only |
| zlib | 1.3.1 | zlib | `config/netsurf.json` | integrating |
| libpng | 1.6.59 | PNG Reference Library v2 | `config/netsurf.json` | integrating |
| libjpeg-turbo | 3.1.4.1 | IJG + BSD-3-Clause + zlib | `config/netsurf.json` | integrating |
| Expat | 2.9.0 | MIT | `config/netsurf.json` | integrating |
| libwebp (decoder) | 1.6.0 | BSD-3-Clause + patent grant | `config/netsurf.json` | integrating |
| BearSSL | 0.6 | MIT | `third_party/bearssl/LICENSE.txt` | image |
| Mozilla CA bundle (via curl) | 2026-09-25 | MPL-2.0 | `third_party/cacert/MPL-2.0.txt` | image |
| MicroQuickJS | 2026-10-04 snapshot | MIT | `third_party/jsvendor/LICENSE` | image |
| ncpfs (NetWare login and signing) | 2.2.6-9 | GPL-2.0+; DDJ permission | `docs/licenses/ncpfs-2.2.6-9-NOTICES.txt` | image |
| Point and Print trust anchors | NSS 3.4 + 2 Microsoft | MPL-1.1 or GPL-2.0+ | `third_party/pointprint-roots/README.md` | image |

## Media

| Component | Version / pin | Licence | Notice | Status |
| --- | --- | --- | --- | --- |
| Yamaha DS-1 microcode | ALSA firmware v1.2.4 | Yamaha, all rights reserved | `third_party/yamaha/NOTICE.txt` | image |
| Yamaha DS-XG driver algorithms | Linux v6.12 | GPL-2.0-or-later | `third_party/yamaha/NOTICE.txt` | image |
| ALSA Trident trident.h | Linux v6.12 | GPL-2.0-or-later | `docs/licenses/f1-120-alsa-NOTICES.txt` | image |
| ALSA Trident trident_main.c | Linux v6.12 | GPL-2.0-or-later | `docs/licenses/f1-120-alsa-NOTICES.txt` | image |
| ALSA ALi ali5451.c | Linux v6.12 | GPL-2.0-or-later | `docs/licenses/f1-120-alsa-NOTICES.txt` | image |
| Linux ALi PCI IRQ readback | Linux v6.12 | GPL-2.0 | `docs/licenses/f1-120-alsa-NOTICES.txt` | image |
| IJG wallpaper decoder | 9f | IJG | `third_party/ijg-wallpaper/README` | image |
| Wallpaper zlib inflate | 1.3.1 | zlib | `third_party/zlib-wallpaper/LICENSE` | image |
| stb_image | 2.30 | MIT or Public Domain | `third_party/stb/LICENSE` | image |
| Linux EMU10K1/Audigy/P16V/EMU10K1X | Linux v6.12 | GPL-2.0-or-later | `third_party/linux-emu10k1/NOTICE.txt` | image |
| stb_vorbis and dr_libs | pinned | MIT or Unlicense | `third_party/audio/README.md` | image |
| minimp3 | ea99364f | CC0 1.0 | `third_party/minimp3/LICENSE` | image |
| Linux AC'97 driver adaptations | v6.12 | GPL-2.0-or-later / GPL-2.0 | `docs/licenses/linux-ac97-NOTICES.txt` | image |
| TinySoundFont | 0.9 | MIT | `sdk/win32/audio/tsf/LICENSE` | image |
| Linux ESS Maestro PCM algorithms | v6.12 / v2.6.18 | GPL-2.0-or-later | `docs/licenses/maestro-NOTICES.txt` | image |
| Linux Trident and AudioPCI drivers | Linux v6.12 | GPL-2.0-or-later | `third_party/linux-audiotrident/NOTICE.txt` | image |
| Linux Crystal PCI audio drivers | Linux v6.12 | GPL-2.0-or-later | `third_party/linux-crystal/NOTICE.txt` | image |
| Crystal SoundFusion DSP images | ALSA firmware v1.2.4 | See provenance notice | `third_party/linux-crystal/NOTICE.txt` | image |
| Linux AC97 controller drivers | Linux v6.12 | GPL-2.0+ / GPL-2.0 | `third_party/linux-audioroute/NOTICE.txt` | image |
| Linux ESS Maestro3/Allegro driver | Linux v6.12 | GPL-2.0-or-later | `third_party/linux-maestro3/NOTICE.txt` | image |
| Linux Solo-1, Vortex and AWE drivers | Linux v6.12 | GPL-2.0 / GPL-2.0-or-later | `third_party/linux-audiomore/NOTICE.txt` | image |
| ESS Maestro3 ASSP DSP images | linux-fw 20241110 | Unknown (linux-firmware) | `third_party/linux-maestro3/NOTICE.txt` | image |
| Linux C-Media PCM register algorithms | v6.12 | GPL-2.0-or-later | `docs/licenses/linux-cmipci-v6.12-NOTICES.txt` | image |
| TJpgDec | R0.03 | ChaN permissive | `third_party/tjpgd/README.md` | image |
| doomgeneric (DOOM engine) | dcb7a8d | GPL-2.0-or-later | `third_party/doomgeneric/LICENSE` | image |
| Wolf4SDL (Wolfenstein 3D engine) | a51c229e | GPL-2.0-or-later | `third_party/wolf4sdl/COPYING` | image |
| DOOM, Quake, Wolf3D shareware | pinned | Shareware terms | `third_party/games/doom-shareware/UPSTREAM.json` | image |
| FFmpeg QuickTime palettes and SMC | n7.1 | LGPL-2.1-or-later | `third_party/ffmpeg/README.ciuki.md` | image |
| PL_MPEG (MPEG-1 decoder) | b42f53f8 | MIT | `third_party/pl_mpeg/LICENSE` | image |
| LibTIFF CCITT tables (t4.h) | 4.7.1 | libtiff permissive | `third_party/tiff/LICENSE` | image |

## Tools

| Component | Version / pin | Licence | Notice | Status | Description |
| --- | --- | --- | --- | --- | --- |
| Tiny C Compiler | 0.9.27 | LGPL-2.1-or-later | `third_party/tcc/COPYING` | image |  |
| Lua | 5.4.8 | MIT | `sdk/LICENSE` | image |  |
| Open Watcom C/C++ 1.9 | 1.9 | Watcom-1.0 | `config/openwatcom.json` | build only | Compiler and linker used to build DOS components. |
| Open Watcom C/C++ 2.0 | 2.0, 2026-06-01-Build | Watcom-1.0 | `config/openwatcom-v2.json` | build only | Compiler and linker used to build DOS components. |
| Open Watcom C runtime 1.9 | 1.9 | Watcom-1.0 | `third_party/dosfsck/OPENWATCOM-LICENSE.txt` | image | Linked into COMMAND.COM and DOSFSCK.EXE; corresponding sources are in OW19RT.TXZ. |
| Open Watcom C runtime 2.0 | 2.0, 2026-06-01-Build | Watcom-1.0 | `third_party/dosfsck/OPENWATCOM-LICENSE.txt` | image | Linked into DPMI4GW.EXE; corresponding sources are in OW20RT.TXZ. |
| CauseWay DOS extender | 1.9 | CauseWay notices | `third_party/dosfsck/CAUSEWAY-README.txt` | image | Embedded in DOSFSCK.EXE; corresponding sources are in UNIDOS.TXZ. |
| DOS/4GW | 1.97 | Tenberry proprietary runtime | `docs/licenses/DOS4GW-REDISTRIBUTION.txt` | image | Distributed with DPMI4GW.EXE. |
| GNU parted FAT resizer | 3.6 | GPL-3.0-or-later | `third_party/parted-fatresize/COPYING` | image | FAT resize utility. |
| exfatprogs mkfs.exfat | 1.4.5 | GPL-2.0-or-later | `third_party/exfatprogs/NOTICE.txt` | image | exFAT format utility. |

DOS/4GW redistribution: the following exact GML source text is from
`OW19/docs/doc/gs/redist.gml`, lines 1-27, in the pinned 1.9 source release.
The same grant is preserved in the pinned 2.0 source at
[`docs/doc/gs/redist.gml`](https://github.com/open-watcom/open-watcom-v2/blob/2026-06-01-Build/docs/doc/gs/redist.gml).
The GML definitions name the agreement and vendor; the conditions remain
applicable. Both original files accompany the runtime sources on the CD.

```text
.sr licagr='Powersoft Language Products Software License Agreement'
.sr liccmp='Powersoft'
.*
.chap Additional Redistribution Rights
.*
.np
Please read carefully the information in the following sections if you
plan to distribute your application to others.
.*
.section Redistributable Components
.*
.np
Subject to the terms and conditions of the &licagr, in addition to any
Redistribution Rights granted therein, you are hereby granted a
non-exclusive, royalty-free right to reproduce and distribute the
Components specified below provided that (a) it is distributed as part
of and only with your software product; (b) you not suppress, alter or
remove proprietary rights notices contained therein; and (c) you
indemnify, hold harmless and defend &liccmp and its suppliers from
and against any claims or lawsuits, including attorney's fees, that
arise or result from the use or distribution of your software product.
.np
The Tenberry Software (formerly Rational Systems, Inc.)
and &company Components are:
.begbull
.bull
DOS4GW.EXE Copyright :SF font=7.~C:eSF. 1990-1994 Tenberry Software, Inc.
```

## Icons

| Component | Version / pin | Licence | Notice | Status |
| --- | --- | --- | --- | --- |
| Tango Icon Theme | 0.8.90 | Public Domain | `assets/icons/README.md` | image |
| Ciuki portrait | approved asset | Project asset, not PD | `assets/brand/ciuki-logo.png` | image |
| Ciuki cursor artwork | this release | GPL-2.0 | `assets/cursors/README.md` | image |
| FreeDOS CPIDOS CP437 font | 3.0 | GPL-2.0-or-later | `assets/fonts/upstream/freedos/COPYING.TXT` | integrating |

## Notes

- C-Media origin: Linux v6.12 `sound/pci/cmipci.c`, Copyright (c) 2000 Takashi Iwai
  <tiwai@suse.de>, adapted into `src/kernel/drivers/cmipci.c`; register/rate,
  native mixer, DMA and IRQ algorithms only. PCI constants were checked against
  Linux v6.12 `include/linux/pci_ids.h` (GPL-2.0). Original headers and the
  exact donor blob are recorded in the notice; no ALSA framework is imported.
- The CiukiOS code is GPL-2.0 (`LICENSE`); the SDK and `libciuki` are MIT (`sdk/LICENSE`). Code ported into the unified DOS kernel is GPL-2.0-or-later by the owner's grant.
- The complete Linux v6.12 EMU10K1 directory and dependencies are retained in `third_party/linux-emu10k1/`, with the source archive, hashes, original headers and patch inventory. The UAPI header retains GPL-2.0+ WITH Linux-syscall-note; its Linux ioctl interface is private and unpublished.

- The Ciuki portrait is a separate project asset, not part of Tango's Public Domain release, and must not be redrawn or replaced. Tango authors and the source archive hash are in `assets/icons/README.md` and `assets/icons/CREDITS.TXT`.
- The Ciuki cursor SVGs and generated rasters are original project artwork drawn by OpenAI Codex for CiukiOS (2026-10-22), GPL-2.0. No Apple artwork is included. The inactive DMZ-White (CC BY-SA 3.0, Novell) and Hackneyed (MIT, Richard Ferreira) notices remain in `assets/cursors/` with their retained material.
- The Wine DLLs are LGPL-2.1-or-later; corresponding source and the written offer are `third_party/wine/SOURCE-OFFER.txt`. A release must carry them before publication resumes.
- The 31 reused Wine 10.0 PEs pinned by `config/wine-upper.json` are `actxprxy.dll`, `advcrypt.dll`, `advpack.dll`, `bcrypt.dll`, `cabinet.dll`, `combase.dll`, `comctl32.dll`, `comdlg32.dll`, `coml2.dll`, `dplay.dll`, `dplayx.dll`, `dpwsockx.dll`, `msi.dll`, `msimsg.dll`, `msisip.dll`, `mspatcha.dll`, `msvcrt.dll`, `odbccp32.dll`, `ole32.dll`, `oleaut32.dll`, `oledlg.dll`, `riched20.dll`, `riched32.dll`, `rpcrt4.dll`, `rsaenh.dll`, `serialui.dll`, `setupapi.dll`, `shcore.dll`, `shell32.dll`, `shlwapi.dll` and `wininet.dll`. Their upstream source is the Wine 10.0 commit recorded in `config/wine-pin.json` (`https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/`).
- Radeon R100/R200 CP firmware files `R100_cp.bin` and `R200_cp.bin` come from linux-firmware commit `505662b1f08ba6b5ecdc46da61bf5b30c8592698` (`https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/radeon`); `third_party/firmware/radeon/WHENCE` and `LICENSE` retain the upstream MIT notice and AMD copyright. The current driver does not load or execute this firmware.
- The DOS CP437 font is FreeDOS CPIDOS v3.0, copyright Henrique Peron, GPL-2.0-or-later, from [`dosbox-staging`'s retained EGA.CPI](https://github.com/dosbox-staging/dosbox-staging/blob/a722af9d015dd3162c4ad95e0a469b7e77040bb9/resources/freedos-cpi/EGA.CPI); its pin and licence are recorded in `assets/fonts/upstream/freedos/UPSTREAM.json` and `COPYING.TXT`.
- Game data are not part of the engines' licences: only public shareware packages are pre-installed, with their own terms (`third_party/games/*/UPSTREAM.json`).
- `src/kernel/drivers/maestro.c` adapts Linux `sound/pci/es1968.c` (v6.12) and `sound/oss/maestro.c` (v2.6.18), by Matze Braun, Takashi Iwai, Alan Cox, Thomas Sailer and Zach Brown; exact origin links and retained notices are in `docs/licenses/maestro-NOTICES.txt`.
- `third_party/linux-maestro3` holds the unmodified [Linux v6.12 `sound/pci/maestro3.c`](https://github.com/torvalds/linux/blob/v6.12/sound/pci/maestro3.c) (Zach Brown, Takashi Iwai, GPL-2.0-or-later; git blob f4d21197) compiled as-is through `src/kernel/drivers/maestro3/`, and the two ESS ASSP images `ess/maestro3_assp_{kernel,minisrc}.fw` from linux-firmware tag 20241110 with their WHENCE entry (licence recorded there as Unknown). `PATCHES.md` lists the platform substitutions; no upstream line is changed.
- The Microsoft and vendor driver collections under `third_party/drivers` are research references, are not installed and are not redistributed.
- ACPICA sources are retained in `third_party/acpica`; its existing System row, elected GPL-2.0 notice and About entry cover that directory.
- `third_party/yamaha/ds1_microcode.h` imports [ALSA firmware v1.2.4, `ymfpci/hwmcode.c`](https://github.com/alsa-project/alsa-firmware/blob/v1.2.4/ymfpci/hwmcode.c), copyright 1997–1999 Yamaha Corporation, All Rights Reserved. Only the array type/const qualification changed; its origin, complete notice and firmware hashes are in `third_party/yamaha/NOTICE.txt` and `UPSTREAM.json`.
- `src/kernel/drivers/ymfpci.c` adapts Jaroslav Kysela's [Linux v6.12 `sound/pci/ymfpci/{ymfpci.c,ymfpci.h,ymfpci_main.c}`](https://github.com/torvalds/linux/tree/v6.12/sound/pci/ymfpci), GPL-2.0-or-later, into Ciuki's PCM transport. The same Yamaha notice file records each donor path and Git blob; the microcode retains its separate notice.
- Reference material that is not shipped: the FreeDOS 1.3 packages of the conformance battery (`third_party/freedos/1.3`).
- The RISC OS !Unicode encoding tables come from NetSurf 3.11's RISC OS distribution (`netsurf/frontends/riscos/distribution/!Boot/Resources/!Unicode/Encodings`, Acorn Computers Ltd / Pace Micro Technology plc, Apache-2.0, with Unicode, Inc. mapping data); Mail and News decodes KOI8-R/U and the CJK charsets with them (`apps/mail/parserutils.py`). The image carries their notices as `/system/licenses/Mail-Unicode-tables-NOTICE.txt` (the archive's Iconv `COPYING` and the Apache-2.0 text).
- pixman and the X11 region algorithms (xorg `miregion.c`, pixman `pixman-region32.c`) are MIT; they are vendored in `third_party/pixman` with their notice and used by the compositor for damage regions.

## EMU source origins

Complete Linux **v6.12** driver sources are compiled through the private adapter
in `src/kernel/drivers/emu10k1/`; original authors and grants are retained in
`third_party/linux-emu10k1/NOTICE.txt` and every upstream source header:

| Source responsibility | Origin |
| --- | --- |
| Initialization, board boundary | [sound/pci/emu10k1/emu10k1_main.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1_main.c) |
| Voice/cache/capture programming | [sound/pci/emu10k1/emupcm.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emupcm.c) |
| Complete default DSP patch and loader | [sound/pci/emu10k1/emufx.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emufx.c) |
| Indexed register and codec access | [sound/pci/emu10k1/io.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/io.c) |
| Page table encoding | [sound/pci/emu10k1/memory.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/memory.c) |
| Interrupt causes and acknowledgement | [sound/pci/emu10k1/irq.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/irq.c) |
| Even/odd stereo voice pairing | [sound/pci/emu10k1/voice.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/voice.c) |
| Analog output selection | [sound/pci/emu10k1/emumixer.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emumixer.c) |
| Engine register definitions | [include/sound/emu10k1.h](https://github.com/torvalds/linux/blob/v6.12/include/sound/emu10k1.h) |
| DSP opcodes, operands and debug definitions | [include/uapi/sound/emu10k1.h](https://github.com/torvalds/linux/blob/v6.12/include/uapi/sound/emu10k1.h) |

The complete import also includes P16V, EMU10K1X, timer, MIDI, PCI registration,
optional procfs/sequencer sources and the ALSA memory allocator. Native Linux
procfs, hwdep, sequencer and rawmidi endpoints are not published.

- `third_party/linux-audiomore` contains the complete [Linux v6.12 Solo-1](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1938.c), [Vortex](https://github.com/torvalds/linux/tree/v6.12/sound/pci/au88x0), [ISA PnP](https://github.com/torvalds/linux/tree/v6.12/drivers/pnp/isapnp), EMU8000/EMUX, OPL3 and MPU401 source selection with its original author notices, exact hashes, selected-source archive and documented platform changes. See `NOTICE.txt`, `PATCHES.md` and the validation record. No instrument bank is distributed.

The retained source inventory also includes `third_party/linux-crystal`,
`third_party/linux-drm-6.1.100`, `third_party/linux-forcedeth`,
`third_party/linux-pata-amd`, `third_party/linux-pcmcia-6.12` (the Linux v6.12 PC Card/CardBus core, yenta
socket and 16-bit client drivers, CIS firmware and pcmciautils 018, GPL-2.0; see its `NOTICE.txt`),
`third_party/linux-r8169-6.12`, `third_party/linux-sata`,
`third_party/xf86-video-ati-6.14.6` (host-tested Radeon DDX, not yet in the image),
`third_party/linux-sis900`,
`third_party/python-mako` (the build-time generator of the Gallium modules) and `third_party/xf86-video-sis-0.12.0`; the
GeForce FX to 7 stack, linked with accelerated X.Org nouveau DDX 2D in NVIDIA.CKM
(`NOUVEAU61_LINK=True`, owner decision 2026-11-25), keeps `third_party/linux-nouveau-6.1.100` and
`third_party/xf86-video-nouveau-1.0.1`, and its libdrm_nouveau subset is in
`third_party/libdrm-2.4.110` beside the Radeon surface allocator. The Linux
6.1.100 About row and notices follow that switch (`NOUVEAU61_CREDITS`,
`NOUVEAU61_NOTICES`). Since fx-nvops the complete DDX/private libdrm also
serve the retained v3.3 provider, so their existing About rows and four
notices stay with NVIDIA.CKM independently (`NOUVEAU_DDX_CREDITS`,
`NOUVEAU_DDX_NOTICES`; both cases checked by `tests/host/test_nv30_port.py`).
Their original per-file grants and component notices remain in those trees;
this source inventory does not confer runtime hardware qualification.

The Cirrus and NV03 DDX ports are linked by the canonical recipe; image status
means inclusion, not archive admission or hardware qualification. Their complete
per-file grants are retained in each upstream/COPYING alongside NOTICE.txt.
The i740 DDX is linked in the Intel graphics-family module; its source and
COPYING accompany the release. The separate Intel DDX candidate remains a
host build awaiting production admission.
Historical S3V sources retain the owner-accepted author-only notices where no
separate grant was recovered. Their source trees are retained in the release
source inventory; historical rendering binaries await runtime admission.
