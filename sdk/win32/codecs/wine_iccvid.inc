/* SPDX-License-Identifier: LGPL-2.1-or-later
 * area3d: Cinepak is Wine 10.0's complete iccvid driver
 * (third_party/wine/codecs/iccvid/iccvid.c, upstream file plus the recorded
 * patch 0001-iccvid-hardening.patch), compiled into every image that
 * carries the ICM video kinds (msvfw32, avifil32, iccvid, msrle32,
 * msvidc32). The manager (vcm.c) sends its decompression messages to
 * ICCVID_DriverProc exactly as Windows' msvfw32 sends them to iccvid.dll;
 * ActiveMovie's QuickTime path calls the same decoder.
 * Included at the end of video.c so every build list that compiles video.c
 * compiles it (with -I sdk/win32/codecs for the forwarding headers).
 */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wparentheses"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wcast-qual"
#pragma clang diagnostic ignored "-Wincompatible-pointer-types-discards-qualifiers"
#define DllMain cc_wine_iccvid_dllmain /* image entry stays the codec's own */
#ifdef W32_HOST_MODEL
/* Host builds are LP64; Wine's code assumes Windows' 32-bit long. */
#define long int
#endif
#include "../../../third_party/wine/codecs/iccvid/iccvid.c"
#ifdef W32_HOST_MODEL
#undef long
#endif
#undef DllMain
#pragma clang diagnostic pop

intptr_t cc_wine_cvid_proc(uintptr_t id, uintptr_t driver, uint32_t message,
                           uintptr_t p1, uintptr_t p2) {
  return ICCVID_DriverProc(id, (HDRVR)driver, message, (LPARAM)p1, (LPARAM)p2);
}
/* ActiveMovie (QuickTime 'cvid'): Wine's decoder on the caller's context;
 * 24-bit output as cc_video_query allows. */
int cc_wine_cvid_decode(struct cc_cinepak *ctx, const struct cc_bitmap *in,
                        const uint8_t *src, const struct cc_bitmap *out,
                        uint8_t *dst) {
  if (!ctx->wine && !(ctx->wine = decode_cinepak_init()))
    return CC_ERROR;
  int32_t h = in->height < 0 ? -in->height : in->height;
  decode_cinepak(ctx->wine, (unsigned char *)src, (int)in->bytes, dst,
                 (unsigned)in->width, (unsigned)h, out->bits,
                 out->height == -h);
  return 0;
}
void cc_cinepak_release(struct cc_cinepak *ctx) {
  if (ctx && ctx->wine) free_cvinfo(ctx->wine);
  if (ctx) ctx->wine = 0;
}
#ifndef W32_HOST_MODEL
__declspec(dllimport) void *W32API GetModuleHandleA(const char *);
__declspec(dllimport) void *W32API LoadLibraryA(const char *);
__declspec(dllimport) void *W32API GetProcAddress(void *, const char *);
int cc_wine_load_string(HINSTANCE module, UINT id, WCHAR *out, int cap) {
  typedef int(W32API * load_fn)(HINSTANCE, UINT, WCHAR *, int);
  static load_fn load;
  if (!load) {
    void *user = GetModuleHandleA("user32.dll");
    if (!user) user = LoadLibraryA("user32.dll");
    load = user ? (load_fn)GetProcAddress(user, "LoadStringW") : 0;
  }
  if (!load) { if (out && cap > 0) out[0] = 0; return 0; }
  return load(module, id, out, cap);
}
#else
int cc_wine_load_string(HINSTANCE module, UINT id, WCHAR *out, int cap) {
  (void)module; (void)id;
  if (out && cap > 0) out[0] = 0;
  return 0;
}
#endif
