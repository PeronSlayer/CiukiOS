/* SPDX-License-Identifier: MIT
 * CiukiOS target shim: the SDK and the Windows CRT have no dynamic loader.
 * GlxExtensionInit (glxmesa.c) calls dlopen(0)/dlclose/dlerror on the running
 * server; sdk/utah-historical/riva_glue.c defines these three handle stubs and
 * the module resolves no symbol through them (dlsym is not declared). */
#ifndef CIUKI_UTAH_DLFCN_H
#define CIUKI_UTAH_DLFCN_H
#define RTLD_LAZY 1
void *dlopen(const char *name, int mode);
int dlclose(void *handle);
char *dlerror(void);
#endif
