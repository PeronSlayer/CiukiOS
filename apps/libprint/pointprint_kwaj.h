/* Private in-memory KWAJ expansion for source media. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_KWAJ_H
#define CIUKI_POINTPRINT_KWAJ_H
#include "pointprint.h"
/* Expand one complete KWAJ file (the COMPRESS.EXE/EXPAND.EXE format; libmspack's
 * szdd_kwaj_format.html and kwajd.c) into a new malloc'd buffer. Methods 0 (copy),
 * 1 (0xFF XOR), 2 (LZSS), 3 (LZ+Huffman) and 4 (MSZIP) as libmspack decodes them.
 * Strictness beyond the library: the header must declare the expanded length (a
 * truncated LZSS/LZH stream is otherwise undetectable), the declared and actual
 * lengths must agree and not exceed limit, undefined header flag bits are refused, an MSZIP stream must end in its zero
 * block with nothing after it (LZSS/LZH trailing bytes cannot be told apart), and file name/extension/extra headers are parsed but never used.
 * poll (required) is called while reading and writing and may fail the call
 * (deadline, cancellation, session); its error is returned unchanged. Errors:
 * EPROTO malformed/truncated, EFBIG over limit, ENOMEM; *out is NULL on failure.
 * No IO, no output path, no trust verdict. */
int pp_kwaj_expand(const void *raw, uint32_t raw_bytes, uint32_t limit, void *ctx,
                   int (*poll)(void *), uint8_t **out, uint32_t *bytes);
#endif
