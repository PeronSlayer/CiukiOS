/* Shared native scan to Win32 virtual-key mapping, extracted from
 * sdk/win32/user32/layout.c. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_INPUT_VK_H
#define CIUKI_INPUT_VK_H
#include <stdint.h>
#include "input_text.h"
static const uint8_t scan_vk[0x59] = {
    [1] = 27,    [2] = '1',   [3] = '2',   [4] = '3',   [5] = '4',
    [6] = '5',   [7] = '6',   [8] = '7',   [9] = '8',   [10] = '9',
    [11] = '0',  [12] = 0xbd, [13] = 0xbb, [14] = 8,    [15] = 9,
    [16] = 'Q',  [17] = 'W',  [18] = 'E',  [19] = 'R',  [20] = 'T',
    [21] = 'Y',  [22] = 'U',  [23] = 'I',  [24] = 'O',  [25] = 'P',
    [26] = 0xdb, [27] = 0xdd, [28] = 13,   [29] = 0x11, [30] = 'A',
    [31] = 'S',  [32] = 'D',  [33] = 'F',  [34] = 'G',  [35] = 'H',
    [36] = 'J',  [37] = 'K',  [38] = 'L',  [39] = 0xba, [40] = 0xde,
    [41] = 0xc0, [42] = 0x10, [43] = 0xdc, [44] = 'Z',  [45] = 'X',
    [46] = 'C',  [47] = 'V',  [48] = 'B',  [49] = 'N',  [50] = 'M',
    [51] = 0xbc, [52] = 0xbe, [53] = 0xbf, [54] = 0x10, [55] = 0x6a,
    [56] = 0x12, [57] = 32,   [58] = 20,   [59] = 0x70, [60] = 0x71,
    [61] = 0x72, [62] = 0x73, [63] = 0x74, [64] = 0x75, [65] = 0x76,
    [66] = 0x77, [67] = 0x78, [68] = 0x79, [69] = 0x90, [70] = 0x91,
    [71] = 0x67, [72] = 0x68, [73] = 0x69, [74] = 0x6d, [75] = 0x64,
    [76] = 0x65, [77] = 0x66, [78] = 0x6b, [79] = 0x61, [80] = 0x62,
    [81] = 0x63, [82] = 0x60, [83] = 0x6e, [86] = 0xe2, [87] = 0x7a,
    [88] = 0x7b};
static inline unsigned ciuki_input_vk(unsigned layout, unsigned code) {
  if (code == 0x146)
    return 3; /* Ctrl+Break */
  if (code == 0x54)
    return 0x2c; /* Alt+SysRq */
  if (code == 0x200)
    return 0x13;
  if (code & 0x100) {
    switch (code & 255) {
    case 0x1c:
      return 13;
    case 0x1d:
      return 0x11;
    case 0x35:
      return 0x6f;
    case 0x37:
      return 0x2c;
    case 0x38:
      return 0x12;
    case 0x47:
      return 0x24;
    case 0x48:
      return 0x26;
    case 0x49:
      return 0x21;
    case 0x4b:
      return 0x25;
    case 0x4d:
      return 0x27;
    case 0x4f:
      return 0x23;
    case 0x50:
      return 0x28;
    case 0x51:
      return 0x22;
    case 0x52:
      return 0x2d;
    case 0x53:
      return 0x2e;
    case 0x5b:
      return 0x5b;
    case 0x5c:
      return 0x5c;
    case 0x5d:
      return 0x5d;
    default:
      return 0;
    }
  }
  /* Numeric AZERTY scan/VK facts: Wine winex11.drv/keyboard.c,
   * main_key_vkey_azerty, LGPL-2.1-or-later. */
  if (layout==CIUKI_LAYOUT_FR || layout==CIUKI_LAYOUT_BE) {
    switch (code) {
    case 0x0c:return 0xdb;
    case 0x0d:return 0xbb;
    case 0x1a:return 0xdd;
    case 0x1b:return 0xba;
    case 0x27:return 'M';
    case 0x28:return 0xc0;
    case 0x29:return 0xde;
    case 0x2b:return 0xdc;
    case 0x32:return 0xbc;
    case 0x33:return 0xbe;
    case 0x34:return 0xbf;
    case 0x35:return 0xdf;
    default:break;
    }
  }
  if (layout>=2 && layout<CIUKI_LAYOUT_COUNT && code<0x74) {
    unsigned ch=ciuki_input_char((int)layout,code,0);
    if (ch>='a' && ch<='z') return ch-32;
    ch=ciuki_input_char((int)layout,code,CIUKI_KEYMAP_SHIFT);
    if (ch>='0' && ch<='9') return ch;
    if (code==0x73 && layout==CIUKI_LAYOUT_BR) return 0xc1; /* VK_ABNT_C1 */
  }
  if (layout==1) {
    switch (code) {
    case 0x0c:
      return 0xdb;
    case 0x0d:
      return 0xdd;
    case 0x1a:
      return 0xba;
    case 0x1b:
      return 0xbb;
    case 0x27:
      return 0xc0;
    case 0x28:
      return 0xde;
    case 0x29:
      return 0xbf;
    case 0x2b:
      return 0xdc;
    case 0x35:
      return 0xbd;
    default:
      break;
    }
  }
  return code < sizeof(scan_vk) ? scan_vk[code] : 0;
}

#endif
