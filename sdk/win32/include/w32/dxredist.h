/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 * fx-inst-dxredist: the helper DLLs of a DirectX redistributable. */
#ifndef CIUKI_W32_DXREDIST_H
#define CIUKI_W32_DXREDIST_H
#include "base.h"

#include "dxlevel.h"

/* Host services of the installer: all paths are the loader's private UTF-8
 * Win32 spelling. Every callback returns 0 on success. */
struct w32_dxr_io {
    void *ctx;
    void *(*alloc)(void *, uint32_t);
    void (*release)(void *, void *, uint32_t);
    /* Calls each(arg, name) for every file name of a directory. */
    int (*list)(void *, const char *dir, int (*each)(void *, const char *), void *arg);
    int (*size)(void *, const char *path, uint32_t *bytes);
    int (*read)(void *, const char *path, uint32_t offset, void *buffer, uint32_t bytes);
    int (*write)(void *, const char *path, const void *data, uint32_t bytes);
    /* Nonzero when the name is a built-in module that must never be replaced. */
    int (*is_protected)(void *, const char *name);
    /* One record per helper file: status is installed, kept-newer, kept-same,
     * protected, write-failed, bad-cabinet or unsupported-compression. */
    void (*note)(void *, const char *file, const char *status, uint64_t version);
};
struct w32_dxr_result {
    uint32_t cabinets, installed, kept, protected_files, failed;
};

/* LZX folders (the 2007-2010 redistributables): provided by
 * sdk/win32/services/cab_lzx.c (libmspack lzxd.c) in the builds that link it
 * and installed here by that build's start-up (start.c, the H1 host); NULL
 * elsewhere, where an LZX folder is reported as unsupported-compression.
 * `in` is the concatenation of the folder's CFDATA payloads; the decoder
 * must produce exactly out_len bytes. Returns 0 on success. */
typedef int (*w32_cab_lzx_fn)(const struct w32_dxr_io *io, int window_bits, const uint8_t *in,
                              uint32_t in_len, uint8_t *out, uint32_t out_len);
extern w32_cab_lzx_fn w32_dxredist_lzx;
int w32_cab_lzx(const struct w32_dxr_io *io, int window_bits, const uint8_t *in, uint32_t in_len,
                uint8_t *out, uint32_t out_len);

/* The helper DLL families a DirectX package carries beyond the core runtime
 * (d3dx9_NN, d3dx10_NN, d3dcompiler_NN, xinput1_N, x3daudio1_N, xactengine*,
 * xapofx1_N, xaudio2_N). The core runtime is never matched. */
int w32_dxredist_wanted(const char *name);
/* Installs every wanted helper of every cabinet found in source_dir into
 * system_dir, newest version wins. Returns the number of installed files. */
int w32_dxredist_install(const struct w32_dxr_io *, const char *source_dir, const char *system_dir,
                         struct w32_dxr_result *);
/* FILEVERSION (major<<48|minor<<32|build<<16|revision) of a PE file image
 * read from disk, or 0 when it has no version resource. */
uint64_t w32_dxredist_file_version(const uint8_t *file, uint32_t bytes);
/* Raw DEFLATE decoder (RFC 1951) into a buffer that doubles as the window:
 * decodes one stream to out[*out_len...], references reach back before
 * *out_len. Returns 0 on success. Exposed for the host test. */
int w32_dxredist_inflate(const uint8_t *in, uint32_t in_len, uint8_t *out, uint32_t *out_len,
                         uint32_t out_cap);
#endif
