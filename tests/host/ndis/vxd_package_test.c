/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: a Windows 98 adapter INF whose driver is an LE VxD
 * (DevLoader *ndis, DeviceVxDs model.vxd) through the Control Panel's
 * importer (apps/control/driver_pack.c win9x_vxd): installed when the host
 * serves every service the VxD reaches, otherwise refused naming its kind
 * and first missing service, with the NT install as the fallback the
 * Windows 98 selection keeps. Usage: vxd_package_test [<a Windows 98 SE
 * adapter VxD>]. */
#include "apps/control/driver_pack.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tests/host/ndis/vxd_model.h"

static char inf[4096];
static uint8_t vxd[65536]; static size_t vxd_bytes; static int vxd_present;
static int fetch(void *ctx, const char *name, uint8_t **out, size_t *bytes)
{
    (void)ctx;
    const void *data; size_t n;
    if (!strcmp(name, "model.inf")) { data = inf; n = strlen(inf); }
    else if (!strcmp(name, "model.vxd") && vxd_present) { data = vxd; n = vxd_bytes; }
    else return -ENOENT;
    *out = malloc(n); if (!*out) return -ENOMEM;
    memcpy(*out, data, n); *bytes = n; return 0;
}
static int parse(struct dp_plan *p, const char *nt, char reason[160])
{
    const struct ndp_device d = { .vendor = 0x1234, .device = 0x5678 };
    assert(snprintf(inf, sizeof(inf),
        "[Version]\nSignature=\"$Chicago$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
        "[Manufacturer]\nModel=Models\n[Models]\nModel=Card.ndi,PCI\\VEN_1234&DEV_5678\n"
        "[Card.ndi]\nAddReg=card.reg\nCopyFiles=card.files\n"
        "[card.reg]\nHKR,,DevLoader,0,\"*ndis\"\nHKR,,DeviceVxDs,0,\"model.vxd\"\n"
        "[card.files]\nmodel.vxd\n[DestinationDirs]\nDefaultDestDir=11\n%s", nt) < (int)sizeof(inf));
    reason[0] = 0;
    return dp_parse(p, "model.inf", &d, 2, fetch, NULL, reason);
}

int main(int argc, char **argv)
{
    struct dp_plan *p = malloc(sizeof(*p)); assert(p);
    char reason[160];
    /* Every link served (NdisGetVersion and the spin lock in image,
     * NdisFreeMemory the host's export): the VxD is the package's driver. */
    vxd_bytes = vxd_model_build(vxd, 0); vxd_present = 1;
    assert(!parse(p, "", reason) || (fprintf(stderr, "%s\n", reason), 0));
    const struct ndp_manifest *m = &p->manifest;
    assert(p->win98 && !strcmp(m->service, "model") && !strcmp(m->files[m->binary].name, "model.vxd"));
    /* Full-MAC registration now resolves through its own host service.
     * Installation is a service census, not runtime qualification. */
    vxd_bytes = vxd_model_build(vxd, VXD_MODEL_MAC);
    assert(!parse(p, "", reason) && p->win98);
    /* A genuinely unknown VxD service is still refused. */
    for(size_t i=0;i+6<=vxd_bytes;i++) if(vxd[i]==0xcd && vxd[i+1]==0x20 &&
        vxd[i+2]==0x33 && vxd[i+3]==0x80 && vxd[i+4]==0x28 && !vxd[i+5]) {
        vxd[i+2]=0xfe;vxd[i+3]=0xff;vxd[i+4]=0xff;vxd[i+5]=0x7f;
    }
    assert(parse(p, "", reason) && strstr(reason, "7FFF:7FFE"));
    /* ... and the NT install of the same INF is used instead. */
    const char *nt = "[Card.ndi.NT]\nCopyFiles=nt.files\n[Card.ndi.NT.Services]\nAddService=Model,2,Service\n"
                     "[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n[nt.files]\nmini.sys\n";
    assert(!parse(p, nt, reason) && !strcmp(p->manifest.install, "Card.ndi.nt") && !p->win98);
    /* Not on the media; not an LE VxD. */
    vxd_present = 0;
    assert(parse(p, "", reason) && strstr(reason, "could not be read"));
    vxd_present = 1; memset(vxd, 0, 64); vxd[0] = 'M'; vxd[1] = 'Z'; vxd_bytes = 64;
    assert(parse(p, "", reason) && strstr(reason, "is not a Windows 98 VxD (LE) driver"));
    unsigned original = 0;
    if (argc == 2) {
        FILE *f = fopen(argv[1], "rb");
        if (f) {
            vxd_bytes = fread(vxd, 1, sizeof(vxd), f); fclose(f);
            assert(!parse(p, "", reason));
            printf("original: import ABI served; functional runtime result is separate\n");
            original = 1;
        }
    }
    free(p);
    printf("PASS round 33 Windows 98 VxD adapter INF: served model and full-MAC registration installed, unknown VxD refused, NT fallback, "
           "unreadable and malformed refused%s\n", original ? ", an original Windows 98 SE VxD import-ABI admitted, runtime unverified" : "");
    return 0;
}
