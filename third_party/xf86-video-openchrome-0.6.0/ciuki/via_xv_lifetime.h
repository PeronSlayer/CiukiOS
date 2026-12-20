/* Per-screen native Xv allocation cleanup. Call only for unpublished records
 * or after successful stop; faulted live records remain owned by the driver.
 * Included only in via_xv.c's generated view. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_XV_LIFETIME_H
#define CIUKI_VIA_XV_LIFETIME_H
static void viaFreeAdaptors(ScrnInfoPtr scrn)
{
    VIAPtr via = VIAPTR(scrn);
    for (int i = 0; i < XV_ADAPT_NUM; i++) {
        XF86VideoAdaptorPtr a = via->xv_adaptors[i];
        if (!a) continue;
        if (a->pPortPrivates) {
            viaPortPrivPtr ports = a->pPortPrivates[0].ptr;
            if (ports) {
                for (int j = 0; j < a->nPorts; j++) {
                    free(ports[j].xvmc_priv);
                    ports[j].xvmc_priv = NULL;
                    REGION_UNINIT(scrn->pScreen, &ports[j].clip);
                }
                free(ports);
            }
            free(a->pPortPrivates);
        }
        free(a);
        via->xv_adaptors[i] = NULL;
    }
    free(via->xv_all_adaptors);
    via->xv_all_adaptors = NULL;
}
#endif
