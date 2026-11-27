/* SPDX-License-Identifier: MIT
 * Windows registry interchange (XF-5): REGEDIT4 and "Windows Registry Editor
 * Version 5.00" text, and the Windows 9x CREG hive file (SYSTEM.DAT/USER.DAT).
 * A pure event parser/emitter pair independent of the native tree; registry.c
 * maps the events onto a root. */
#ifndef CIUKI_WINREG_H
#define CIUKI_WINREG_H
#include <stddef.h>
#include <stdint.h>
/* registry.c includes the implementation (winreg.inc) with WINREG_API static: the
 * parser stays private to each libreg instance, as the desktop's master copy needs. */
#ifndef WINREG_API
#define WINREG_API
#endif

#define WR_TYPE_NONE 0u
#define WR_TYPE_SZ 1u
#define WR_TYPE_EXPAND_SZ 2u
#define WR_TYPE_BINARY 3u
#define WR_TYPE_DWORD 4u
#define WR_TYPE_MULTI_SZ 7u

enum winreg_op { WINREG_KEY, WINREG_DELETE_KEY, WINREG_VALUE, WINREG_DELETE_VALUE,
                 /* fx-xf5: CREG writer only. data is stored as given, any type
                  * (the caller already converted strings to Windows-1252);
                  * name is still UTF-8. The parsers never emit it. */
                 WINREG_VALUE_RAW };
/* key: backslash path as written (HKEY_* first for .reg text, relative to the
 * hive root for CREG, "" for the root itself). name: "" is the default value.
 * REG_SZ data is UTF-8 with its terminating NUL; other types are raw bytes
 * (DWORD: four little-endian bytes). */
struct winreg_event { enum winreg_op op; const char *key, *name; uint32_t type; const void *data; size_t size; };
typedef int (*winreg_sink)(void *ctx, const struct winreg_event *);

#define REG_PATH_BYTES_MAX 4096u
#define WINREG_DEPTH_MAX 64u
#define WINREG_KEYS_MAX 65536u
#define WINREG_VALUE_MAX (1u << 20)
#define WINREG_FILE_MAX (4u << 20)

/* Text formats. Detected by the first bytes: UTF-16LE BOM, UTF-8 BOM, then
 * "REGEDIT4" (ANSI, Windows-1252) or "Windows Registry Editor Version 5.00".
 * Returns 0, -1 with errno EINVAL (not a registration file or syntax error),
 * E2BIG, or the sink's own error. */
WINREG_API int winreg_text_kind(const uint8_t *bytes, size_t n); /* 4, 5 or 0 */
WINREG_API int winreg_text_parse(const uint8_t *bytes, size_t n, winreg_sink sink, void *ctx);
WINREG_API int creg_signature(const uint8_t *bytes, size_t n);   /* 1 for a CREG file */
WINREG_API int creg_parse(const uint8_t *bytes, size_t n, winreg_sink sink, void *ctx);

/* Emitters. A `walk` callback enumerates the branch to write: it is called
 * with an `emit` function to be invoked for each key (op WINREG_KEY) followed
 * by that key's values (WINREG_VALUE); event keys are relative to the output
 * root for CREG and complete HKEY_* paths for text. */
typedef int (*winreg_emit)(void *out, const struct winreg_event *);
typedef int (*winreg_walk)(void *ctx, winreg_emit emit, void *out);
/* Returns a malloc'd file image or NULL with errno. version 4: ANSI text,
 * 5: UTF-16LE with BOM. */
WINREG_API uint8_t *winreg_text_write(int version, winreg_walk walk, void *ctx, size_t *size);
WINREG_API uint8_t *creg_write(winreg_walk walk, void *ctx, size_t *size);

/* Windows-1252 and UTF-16LE helpers (also used by tests). Return the
 * malloc'd UTF-8 string or NULL. */
WINREG_API char *winreg_ansi_to_utf8(const uint8_t *s, size_t n);
WINREG_API char *winreg_utf16_to_utf8(const uint8_t *s, size_t bytes);
#endif
