/* SPDX-License-Identifier: MIT
 * Private native historical module loader. No obsolete protocol headers. */
#ifndef CIUKI_HISTORICAL_DRI_LOADER_H
#define CIUKI_HISTORICAL_DRI_LOADER_H
#include "dri_native.h"
#include "xf86Module.h"
struct gpuhist_dri_loader {
    void *ctx;
    int (*live)(void *);
    void *(*resolve)(void *, const char *);
    Bool defer_extension; /* X server loads modules before ScreenInit */
};
Bool gpuhist_dri_loader_bind(const struct gpuhist_dri_loader *);
Bool gpuhist_dri_loader_loaded(void);
Bool gpuhist_dri_module_start(void); /* invoke the original shared module's setup */
Bool gpuhist_dri_loader_imports(const char *const *);
Bool gpuhist_dri_load_extension(ExtensionModule *);
Bool gpuhist_dri_screens_ready(void); /* original generation/screen records */
Bool gpuhist_dri_extension_start(void); /* after original ScreenInit/Finish */
void gpuhist_dri_loader_mark(void);
pointer gpuhist_dri_loader_symbol(const char *);
pointer gpuhist_dri_load_submodule(pointer, const char *, const char **, const char **,
                                  pointer, const XF86ModReqInfo *, int *, int *);
#endif
