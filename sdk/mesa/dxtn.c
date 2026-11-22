/* SPDX-License-Identifier: MIT
 * fx-d3dsav: libtxc_dxtn linked into the Mesa 7.11.2 library.
 *
 * Mesa 7.11.2 (main/texcompress_s3tc.c, _mesa_init_texture_s3tc) loads the
 * S3TC library "libtxc_dxtn.so" with _mesa_dlopen and resolves its five
 * entry points with _mesa_dlsym; ctx->Mesa_DXTn is set when all five exist,
 * and the drivers with S3TC hardware (savage_xmesa.c, radeon_context.c,
 * r200_context.c) then expose GL_S3_s3tc and GL_EXT_texture_compression_s3tc.
 * CiukiOS has no dynamic linker for the Mesa library, so these two Mesa
 * wrappers (main/dlopen.c is not compiled) answer that one lookup with the
 * statically linked library: Roland Scheidegger's libtxc_dxtn 1.0 as Mesa
 * itself imported it for Mesa 17.3 (texcompress_s3tc_tmp.h, byte-identical
 * from Mesa 21.3.9, third_party/libtxc_dxtn). Every other library name is
 * refused, as dlopen() of a missing file is. */
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#ifndef UNUSED
#define UNUSED __attribute__((unused)) /* Mesa 21 util/macros.h */
#endif
#include "../../third_party/libtxc_dxtn/texcompress_s3tc_tmp.h"
#include "main/dlopen.h"

static const char library_name[] = "libtxc_dxtn.so";
static char library_handle; /* any non-NULL handle names the library */

static int same(const char *a, const char *b)
{
   while (*a && *a == *b) { a++; b++; }
   return *a == *b;
}

void *_mesa_dlopen(const char *name, int flags)
{
   (void)flags;
   /* texcompress_s3tc.c DXTN_LIBNAME: "dxtn.dll" when _WIN32 is defined. */
   return name && (same(name, library_name) || same(name, "dxtn.dll")) ? &library_handle : NULL;
}

/* The exact types Mesa 7.11.2 calls through (texcompress_s3tc.c
 * dxtFetchTexelFuncExt and dxtCompressTexFuncExt): its fetch type has a
 * non-const source pointer, so each entry is called with that type. */
#define FETCH(entry) \
   static void cm_##entry(GLint stride, GLubyte *data, GLint i, GLint j, GLvoid *texel) \
   { entry(stride, data, i, j, texel); }
FETCH(fetch_2d_texel_rgb_dxt1)
FETCH(fetch_2d_texel_rgba_dxt1)
FETCH(fetch_2d_texel_rgba_dxt3)
FETCH(fetch_2d_texel_rgba_dxt5)
#undef FETCH
static void cm_tx_compress_dxtn(GLint comps, GLint width, GLint height, const GLchan *pixels,
                                GLenum format, GLubyte *dest, GLint stride)
{
   tx_compress_dxtn(comps, width, height, pixels, format, dest, stride);
}

GenericFunc _mesa_dlsym(void *handle, const char *name)
{
   static const struct { const char *name; GenericFunc entry; } entries[] = {
      {"fetch_2d_texel_rgb_dxt1", (GenericFunc)cm_fetch_2d_texel_rgb_dxt1},
      {"fetch_2d_texel_rgba_dxt1", (GenericFunc)cm_fetch_2d_texel_rgba_dxt1},
      {"fetch_2d_texel_rgba_dxt3", (GenericFunc)cm_fetch_2d_texel_rgba_dxt3},
      {"fetch_2d_texel_rgba_dxt5", (GenericFunc)cm_fetch_2d_texel_rgba_dxt5},
      {"tx_compress_dxtn", (GenericFunc)cm_tx_compress_dxtn},
   };
   if (handle != &library_handle || !name)
      return NULL;
   for (unsigned i = 0; i < sizeof(entries) / sizeof(entries[0]); i++)
      if (same(name, entries[i].name))
         return entries[i].entry;
   return NULL;
}

void _mesa_dlclose(void *handle)
{
   (void)handle;
}
