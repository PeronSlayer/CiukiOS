/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Private optical/device completion mappings. Interface values: NTSTATUS,
 * Wine 10.0 dlls/ntdll/error.h; see fx-safedisc Rounds 24-25. LGPL-2.1-or-later. */
#ifndef K32_IO_STATUS_H
#define K32_IO_STATUS_H
#include <stdint.h>
#define K32_DEVICE_STATUS_ROWS(X) \
  X(1,    0xc0000010u) /* INVALID_DEVICE_REQUEST */ \
  X(5,    0xc0000022u) /* ACCESS_DENIED */ \
  X(6,    0xc0000008u) /* INVALID_HANDLE */ \
  X(8,    0xc0000017u) /* NO_MEMORY */ \
  X(19,   0xc00000a2u) /* MEDIA_WRITE_PROTECTED */ \
  X(21,   0xc00000a3u) /* DEVICE_NOT_READY */ \
  X(23,   0xc000003fu) /* CRC_ERROR */ \
  X(24,   0xc0000004u) /* INFO_LENGTH_MISMATCH */ \
  X(27,   0xc0000015u) /* NONEXISTENT_SECTOR */ \
  X(31,   0xc0000001u) /* UNSUCCESSFUL */ \
  X(50,   0xc00000bbu) /* NOT_SUPPORTED */ \
  X(55,   0xc00000c0u) /* DEVICE_DOES_NOT_EXIST */ \
  X(87,   0xc000000du) /* INVALID_PARAMETER */ \
  X(121,  0xc00000b5u) /* IO_TIMEOUT */ \
  X(122,  0xc0000023u) /* BUFFER_TOO_SMALL */ \
  X(170,  0x80000011u) /* DEVICE_BUSY */ \
  X(234,  0x80000005u) /* BUFFER_OVERFLOW */ \
  X(998,  0xc0000005u) /* ACCESS_VIOLATION */ \
  X(1110, 0x8000001cu) /* MEDIA_CHANGED */ \
  X(1112, 0xc0000013u) /* NO_MEDIA_IN_DEVICE */ \
  X(1117, 0xc0000185u) /* IO_DEVICE_ERROR */ \
  X(1784, 0xc0000206u) /* INVALID_BUFFER_SIZE */
static inline uint32_t k32_device_status(uint32_t error) {
  switch (error) {
  case 0: return 0;
#define K32_STATUS_ROW(e,s) case e: return s;
  K32_DEVICE_STATUS_ROWS(K32_STATUS_ROW)
#undef K32_STATUS_ROW
  default: return 0xc0000001u;
  }
}
static inline uint32_t k32_io_error(uintptr_t status) {
  /* Other producers still use the private Win32 encoding. */
  if ((status & 0xffff0000u) == 0xc0070000u) return (uint32_t)status & 0xffffu;
  switch (status) {
  case 0: return 0;
  case 0xc000009cu: return 23; /* DEVICE_DATA_ERROR also maps to ERROR_CRC */
  case 0xc0000011u: return 38; /* END_OF_FILE: ERROR_HANDLE_EOF (files.c io(), fx-gtatexconv round 2) */
#define K32_ERROR_ROW(e,s) case s: return e;
  K32_DEVICE_STATUS_ROWS(K32_ERROR_ROW)
#undef K32_ERROR_ROW
  default: return 31;
  }
}
#undef K32_DEVICE_STATUS_ROWS
#endif
