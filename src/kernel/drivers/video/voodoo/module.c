/* VOODOO.CKM: 3dfx Voodoo Graphics/Voodoo2 add-in board, one family,
 * private owner/verifier/binding. The core's guarded add-in dispatchers
 * retain it only while bound. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/display_addin.h>
#include <ciuki/kmod.h>
#if __has_include(<kmod_versions.h>)
#include <kmod_versions.h>
#endif
#ifndef KMOD_EXPORTS_VERSION
#define KMOD_EXPORTS_VERSION 0u
#define KMOD_LAYOUT_VERSION 0u
#endif
extern const struct display_addin voodoo_addin;
extern int voodoo_buffers_reserve(void);
extern void voodoo_module_exit(void);
static const struct ckm_provider providers[]={
    {.class=CKM_ADDIN, .meta=0, .ops=&voodoo_addin},
};
CKM_PROVIDER(voodoo_addin, .index=0, .class_id=CKM_ADDIN, .id="voodoo", .name="3dfx Voodoo Graphics / Voodoo2");
CKM_PCI_IDS(voodoo_addin,
    CKM_PCI_ID(0,0x121a,0x0001,0,0),
    CKM_PCI_ID(0,0x121a,0x0002,0,0));
CKM_MODULE={
    .magic=CKM_MAGIC, .size=sizeof(struct ckm_module_info), .contract=CKM_CONTRACT,
    .exports_version=KMOD_EXPORTS_VERSION, .layout_version=KMOD_LAYOUT_VERSION,
    .name="VOODOO.CKM", .init=voodoo_buffers_reserve, .exit=voodoo_module_exit,
    .provider_count=ARRAY_SIZE(providers), .providers=providers,
};
