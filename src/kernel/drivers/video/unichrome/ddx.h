/* Bound display owner's OpenChrome adapter. SPDX-License-Identifier: MIT */
#ifndef CIUKI_UC_DDX_H
#define CIUKI_UC_DDX_H
#include "engine.h"
int uc_ddx_start(struct uc_engine *,const struct pci_func *,const struct fb_device *,
                 const struct uc_io *,volatile uint8_t *,uint32_t);
int uc_ddx_stop(struct uc_engine *);
int uc_ddx_recover(struct uc_engine *);
int uc_ddx_probe(void *);
int uc_ddx_resident_rows(struct uc_engine *,uint32_t,uint32_t);
void uc_ddx_module_release(void);
int uc_ddx_session_lookup(struct uc_engine *,const char *owner,uint32_t offset,uint32_t bytes,int *,gen_t *);
struct chrome_application;
struct chrome_application_clip;
int uc_ddx_xvmc(struct uc_engine *, struct chrome_application **, uint32_t,
                struct ciuki_drm_xvmc *, void *, unsigned, const struct chrome_application_clip *);
int uc_ddx_xvmc_close(struct uc_engine *, struct chrome_application *, uint32_t);
#endif
