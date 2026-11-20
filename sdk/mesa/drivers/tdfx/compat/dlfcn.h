/* SPDX-License-Identifier: MIT
 * Seen only by the Mesa tdfx units. tdfxInitGlide (tdfx_context.c) loads
 * libglide3-v3.so / libglide3-v5.so with dlopen/dlsym; Glide is linked
 * statically here and these names resolve against its entry points. */
#ifndef CM_TDFX_DLFCN_H
#define CM_TDFX_DLFCN_H
#define RTLD_NOW 2
void *cm_tdfx_dlopen(const char *, int);
void *cm_tdfx_dlsym(void *, const char *);
int cm_tdfx_dlclose(void *);
char *cm_tdfx_dlerror(void);
#define dlopen cm_tdfx_dlopen
#define dlsym cm_tdfx_dlsym
#define dlclose cm_tdfx_dlclose
#define dlerror cm_tdfx_dlerror
#endif
