# CiukiOS Win32 core notices

Copyright 2026 CiukiOS contributors. The original code in this directory and
the f5-05 host adapter/stub generator is licensed under LGPL-2.1-or-later.
See [COPYING.LIB](COPYING.LIB) for the complete licence. It is provided without
warranty. Retain the source, copyright, licence and modification notices when
redistributing it; provide relinking/source access as the licence requires.

Microsoft's public PE/ABI documentation, upstream Wine's public layouts and
ordinal specifications, and Linux's syscall documentation were consulted as
behavioural references for the authored PE parser and loader. The self-authored
PE comparison fixture contains no vendor game code.
Linux UAPI headers used by the host adapter carry the Linux syscall exception;
they are not included in the freestanding PE DLL builds. The research links and
implementation decisions are recorded in
`docs/design/win32-pe-host-evidence.md`.

The GLU facade ports SGI algorithms from Wine 10.0 under SGI Free Software
License B 2.0. Retain `glu32/LICENSE-SGI-B-2.0.txt`, original copyright
notices and the provenance/modification records `glu32/UPSTREAM.json` and
`glu32/PATCHES.md`. The private glue uses LGPL-2.1-or-later and MIT as marked
in its files. The public GLU declaration header is adapted from Wine's
public-domain mingw-w64 header. Images carry GLU-SGI-B-2.0.txt,
GLU-UPSTREAM.json and GLU-PATCHES.txt under `/system/licenses/`. This bounded
port does not implement NURBS; see `docs/design/win32-glu.md`.

The generated placeholder DLLs have project version **0.0.0.0**, including an
actual VERSIONINFO resource. These are not qualified Windows 98 compatibility
version values. In particular, ordinal 2 of winmm is an opaque NONAME stub with
no invented public identity or calling convention.

The audio facade contains TinySoundFont v0.9, by Bernhard Schelling, based
on SFZero by Steve Folta, under the MIT licence in `audio/tsf/LICENSE`.
Upstream `tsf.h` Git blob: `a81f25d5ca2e210720d646dec2dbfaeb119acb09`.
Local changes borrow shared S16 samples, use defined offsetof expressions
and stream callback signatures, and steal the oldest active voice after
release-first exhaustion. With `TSF_CIUKI_MODULATORS` (fx-bc-ax9) a channel
also carries the SoundFont 2.01 default channel-pressure and modulation-wheel
vibrato depth (sections 8.4.3 and 8.4.4), added to each voice's vibrato LFO. The surrounding audio facade is original code.
The image must retain this licence as `/system/licenses/TinySoundFont.txt`.
FluidR3 bank notices are separate; see `assets/audio/soundfonts/README.md`.

The InstallShield 5 replacement helper contains a bounded DCL decoder
adapted from Mark Adler's blast 1.3 in zlib 1.3.1. Fixed Huffman tables and
canonical decoding follow that implementation; error handling and output
storage are different. Retain `is5boot/blast-LICENSE.txt` in source releases
and `/system/licenses/IS5-blast.txt` in images. No installer or game payload
is redistributed with the helper.

The TAPI header `include/w32/tapi.h` (fx-tapi) adapts the constants and
structure layouts of Wine 10.0 `include/tapi.h`, Copyright (c) 1999 Andreas
Mohr, LGPL-2.1-or-later (the same licence as this directory). Modifications:
Wine/windows.h dependencies replaced by the CiukiOS w32 types, the
`WINELIB_NAME_AW` mapping and Wine's function prototypes removed, TAPI 2.0
members added to LINEDEVCAPS, LINEDEVSTATUS, LINECALLINFO, LINECALLSTATUS and
LINEADDRESSCAPS, and the Microsoft TAPI 2.1 constants Wine omits added. No Wine
`dlls/tapi32` code is used: `tapi32/` (tapi32.dll, the Unimodem conversation,
dialing rules and the configuration dialogs) is original CiukiOS code; Wine's
`tapi32.spec` is used only as the export-set oracle in the host tests.

The Windows Address Book header `include/w32/wab.h` and `wab32/` (fx-bc-net7
round 4) take the method orders, structure layouts and constants of the
mingw-w64 headers `wabapi.h`, `wabdefs.h`, `wabiab.h`, `wabcode.h`,
`wabtags.h` and `wabutil.h`, which carry no copyright and are placed in the
Public Domain by the mingw-w64 project, cross-checked against Wine 10.0
`include/mapidefs.h`, `mapitags.h`, `mapicode.h` and `mapiguid.h`
(LGPL-2.1-or-later). The declarations are rewritten for the CiukiOS w32 types;
no implementation code is taken from either project.

`imagehlp/path.c` (w32crash) ports IMAGEHLP's path and loader helpers from
Wine 10.0: `dlls/dbghelp/path.c` (Copyright (C) 2004,2008 Eric Pouech),
`dlls/dbghelp/dbghelp.c` (ImagehlpApiVersion), `dlls/imagehlp/access.c` and
`dlls/imagehlp/imagehlp_main.c` (Copyright 1998 Patrik Stridvall), all
LGPL-2.1-or-later. Modifications: freestanding build without Wine headers or
CRT (local string helpers, ASCII/Latin-1 case folding instead of the CRT's
`towupper`), TRACE/FIXME removed, the EnumDirTree callback path omitted.
