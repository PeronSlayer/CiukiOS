/* Private multimedia device/codec catalogue. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CP_MULTIMEDIA_H
#define CIUKI_CP_MULTIMEDIA_H
#include <stdint.h>
#define CP_MM_CODECS 32
enum { CP_MM_OPEN=9300,CP_MM_BACK,CP_MM_LIST,CP_MM_PROPERTIES,CP_MM_CONFIGURE,CP_MM_INSTALL,CP_MM_REFRESH,CP_MM_INSTALL_PATH,CP_MM_CONTROLLERS };
struct cp_mm_codec {char name[64],path[260];uint32_t bytes,image_bytes;unsigned builtin;};
struct cp_mm_view {unsigned count;struct cp_mm_codec codecs[CP_MM_CODECS];int error;};
/* root is an optional fixture prefix, empty in the native service. Only
 * bounded PE32 modules exporting DriverProc are admitted. */
int cp_mm_catalog(const char *,struct cp_mm_view *);
#endif
