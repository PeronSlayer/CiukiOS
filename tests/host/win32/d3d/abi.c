/* The private DC bridge consumes this exact pinned Wine PE32 ABI.
 * No public CiukiOS SDK or kernel record is introduced.
 * SPDX-License-Identifier: MIT */
#include <stddef.h>
#include <windows.h>
#include <ddk/d3dkmthk.h>
#define FIELD(name, value) _Static_assert(offsetof(D3DKMT_CREATEDCFROMMEMORY, name) == value, #name)
_Static_assert(sizeof(D3DKMT_CREATEDCFROMMEMORY) == 36, "memory DC");
FIELD(pMemory, 0);
FIELD(Format, 4);
FIELD(Width, 8);
FIELD(Height, 12);
FIELD(Pitch, 16);
FIELD(hDeviceDc, 20);
FIELD(pColorTable, 24);
FIELD(hDc, 28);
FIELD(hBitmap, 32);
_Static_assert(sizeof(D3DKMT_DESTROYDCFROMMEMORY) == 8, "destroy memory DC");
_Static_assert(offsetof(D3DKMT_DESTROYDCFROMMEMORY, hDc) == 0, "destroy DC");
_Static_assert(offsetof(D3DKMT_DESTROYDCFROMMEMORY, hBitmap) == 4, "destroy bitmap");
_Static_assert(D3DDDIFMT_R8G8B8 == 20, "RGB24");
_Static_assert(D3DDDIFMT_A8R8G8B8 == 21, "ARGB32");
_Static_assert(D3DDDIFMT_X8R8G8B8 == 22, "XRGB32");
_Static_assert(D3DDDIFMT_R5G6B5 == 23, "RGB565");
_Static_assert(D3DDDIFMT_X1R5G5B5 == 24, "XRGB1555");
_Static_assert(D3DDDIFMT_A1R5G5B5 == 25, "ARGB1555");
_Static_assert(D3DDDIFMT_A4R4G4B4 == 26, "ARGB4444");
_Static_assert(D3DDDIFMT_X4R4G4B4 == 30, "XRGB4444");
_Static_assert(D3DDDIFMT_P8 == 41, "P8");
