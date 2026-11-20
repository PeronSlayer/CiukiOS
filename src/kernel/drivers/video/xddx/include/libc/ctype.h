/* Freestanding C library subset for the DDX ports (kernel build
 * only; host tests use the system headers). SPDX-License-Identifier: MIT
 * The "C" locale. */
#ifndef CIUKI_DDX_CTYPE_H
#define CIUKI_DDX_CTYPE_H
static inline int isprint(int c) { return c >= 0x20 && c < 0x7f; }
static inline int isdigit(int c) { return c >= '0' && c <= '9'; }
static inline int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
#endif
