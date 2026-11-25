/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, i686 profiles: Mesa 21.3.9 src/gallium/auxiliary/
 * util/u_dl.c (util_dl_open, the pipe loader's and the HUD's driver
 * loading) uses <dlfcn.h> on POSIX systems. Neither profile loads code from
 * inside Mesa: native programs are static, and the PE module is itself the
 * one loaded by opengl32 (lead decision D1). dlopen therefore finds nothing
 * (dlerror says why); sdk/gallium/platform/dl.c. */
#ifndef CIUKI_GALLIUM_DLFCN_H
#define CIUKI_GALLIUM_DLFCN_H
#ifdef __cplusplus
extern "C" {
#endif
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_GLOBAL 0x100
#define RTLD_LOCAL 0
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
int dlclose(void *);
char *dlerror(void);
#ifdef __cplusplus
}
#endif
#endif
