/* SPDX-License-Identifier: GPL-2.0-only
 * The production typed ACPI adapter, with owner facts and allocator fixtures. */
#include "src/kernel/drivers/video/nv2d/nouveau61/acpi.c"
extern void *malloc(size_t);
extern void free(void *);
extern int puts(const char *);
extern int printf(const char *,...);
extern void abort(void);
#define assert(c) do { if (!(c)) { printf("ACPI assertion line %u: %s\n",__LINE__,#c);abort(); } } while (0)

struct ciuki_nv61_env *ciuki_nv61_env;
static uint8_t cached[EDID_LENGTH];
static int copied=EDID_LENGTH, lid=1;
static unsigned queries, allocations;
static bool oom;
static int panel(void *ctx,uint8_t *out,unsigned bytes)
{
    assert(ctx==cached && bytes==EDID_LENGTH);queries++;
    memcpy(out,cached,bytes);
    return copied;
}
static int lid_query(void *ctx) { assert(ctx==cached);return lid; }
static int supplied=1;
static int supply_query(void *ctx) { assert(ctx==cached);return supplied; }
void *ldrm_kmemdup(const void *src,size_t bytes,gfp_t flags)
{
    assert(bytes==EDID_LENGTH && flags==GFP_KERNEL);allocations++;
    void *p=oom ? NULL : malloc(bytes);
    if (p) memcpy(p,src,bytes);
    return p;
}
int main(void)
{
    struct device owner={0}, foreign={0};
    struct ciuki_nv61_env env={.pci_device=&owner,.io={.ctx=cached,.panel_edid=panel,.lid_open=lid_query}};
    struct drm_device dev={.dev=&owner}, other={.dev=&foreign};
    struct drm_connector connector={.dev=&dev,.connector_type=DRM_MODE_CONNECTOR_LVDS};
    assert(!nouveau_acpi_edid(&dev,&connector) && acpi_lid_open()==-ENODEV);
    ciuki_nv61_env=&env;
    for (unsigned i=0;i<sizeof(cached);i++) cached[i]=(uint8_t)(i^0x5a);
    for (unsigned i=0;i<2;i++) {
        connector.connector_type=i ? DRM_MODE_CONNECTOR_eDP : DRM_MODE_CONNECTOR_LVDS;
        void *copy=nouveau_acpi_edid(&dev,&connector);
        assert(copy && copy!=cached && !memcmp(copy,cached,sizeof(cached)));
        cached[0]^=1;assert(((uint8_t *)copy)[0]!=cached[0]);cached[0]^=1;
        free(copy);
    }
    assert(queries==2 && allocations==2);
    connector.connector_type=DRM_MODE_CONNECTOR_VGA;
    assert(!nouveau_acpi_edid(&dev,&connector));
    connector.connector_type=DRM_MODE_CONNECTOR_LVDS;
    assert(!nouveau_acpi_edid(&other,&connector) && !nouveau_acpi_edid(NULL,&connector) && !nouveau_acpi_edid(&dev,NULL));
    connector.dev=&other;assert(!nouveau_acpi_edid(&dev,&connector));connector.dev=&dev;
    assert(queries==2 && allocations==2);
    for (copied=-19;copied<EDID_LENGTH;copied++) assert(!nouveau_acpi_edid(&dev,&connector));
    assert(allocations==2);
    copied=EDID_LENGTH;oom=true;assert(!nouveau_acpi_edid(&dev,&connector));oom=false;
    env.io.panel_edid=NULL;assert(!nouveau_acpi_edid(&dev,&connector));
    lid=0;assert(!acpi_lid_open());lid=1;assert(acpi_lid_open()==1);
    lid=2;assert(acpi_lid_open()==-ENODEV);lid=-5;assert(acpi_lid_open()==-5);
    env.io.lid_open=NULL;assert(acpi_lid_open()==-ENODEV);
    assert(ciuki_nv61_system_supplied()==1); /* original no-class default */
    env.io.system_supplied=supply_query;
    supplied=0;assert(!ciuki_nv61_system_supplied());
    supplied=1;assert(ciuki_nv61_system_supplied()==1);
    supplied=-EIO;assert(ciuki_nv61_system_supplied()==-EIO);
    ciuki_nv61_env=NULL;assert(acpi_lid_open()==-ENODEV);
    assert(ciuki_nv61_system_supplied()==-ENODEV);
    puts("NV61 LVDS ACPI: typed owner, LCD-only independent EDID, short/error/OOM refusal, lid states and removal PASS");
    return 0;
}
