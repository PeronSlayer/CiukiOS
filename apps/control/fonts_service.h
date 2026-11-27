/* Native Fonts client; SYSTEM call-99 files and authenticated REGISTRY RPC.
 * Private Control Panel interface. SPDX-License-Identifier: MIT */
#ifndef CP_FONTS_SERVICE_H
#define CP_FONTS_SERVICE_H
#include "control.h"
struct cp_font_services {
    void *ctx;
    int (*system)(void *,struct ciuki_system_font *);
    uint32_t (*registry)(const void *,uint32_t,void *,uint32_t,uint32_t *);
    int (*windows_path)(const char *,char *,size_t);
    int (*native_path)(const char *,char *,size_t);
    const char *installed_dir; /* fixture override; NULL = /WINDOWS/FONTS */
};
int cp_font_service_install(struct cp_font_services *,const char *,int);
int cp_font_service_remove(struct cp_font_services *,const struct cp_font_entry *);
int cp_font_service_catalog(struct cp_font_services *,struct cp_font_entry *,unsigned);
#endif
