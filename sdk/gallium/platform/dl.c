/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, i686 profiles: <dlfcn.h> (compat/ciuki/dlfcn.h).
 * No shared object is ever loaded from inside the module; dlerror reports
 * the last refusal once, as POSIX specifies. */
#include <stddef.h>
#include <dlfcn.h>

static char *pending;
static char refused[] = "dynamic loading is not available in the CiukiOS Gallium module";

void *dlopen(const char *name, int mode) {
    (void)name; (void)mode;
    pending = refused;
    return NULL;
}

void *dlsym(void *handle, const char *name) {
    (void)handle; (void)name;
    pending = refused;
    return NULL;
}

int dlclose(void *handle) {
    (void)handle;
    pending = refused;
    return -1;
}

char *dlerror(void) {
    char *e = pending;
    pending = NULL;
    return e;
}
