/* fx-ndis round 33 (agent E, lead decision 6): the importer
 * (apps/control/driver_pack.c dp_parse_nonpci_media) for non-PCI devices:
 * a legacy card added as Windows 98's Add New Hardware adds one
 * (ROOT\NET\<instance>), an ISA PnP card's ID lists ranked as Windows
 * ranks them, the install section's LogConfig sections checked by the
 * Configuration Manager's parser and recorded in the driver key, the
 * Windows 98 NDIS 3 miniport selected from a $Chicago$ INF, the package
 * device record and name. Usage: isa_importer [win98se-inf-folder]: the
 * Windows 98 SE netnovel.inf (NE2000 Compatible) when present (ignored
 * input, read only). SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apps/control/driver_pack.h"
#include "src/kernel/ndis/isa_cm.h"
static const char *inf_text;static const char *folder;
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *n)
{
    (void)ctx;
    if(!strcmp(name,"legacy.inf") && inf_text) { *n=strlen(inf_text);*out=malloc(*n);assert(*out);memcpy(*out,inf_text,*n);return 0; }
    if(!folder) return -ENOENT;
    char path[1024];snprintf(path,sizeof(path),"%s/%s",folder,name);
    FILE *f=fopen(path,"rb");if(!f) return -ENOENT;
    fseek(f,0,SEEK_END);long size=ftell(f);fseek(f,0,SEEK_SET);
    if(size<=0 || size>(1l<<22)) { fclose(f);return -EFBIG; }
    *out=malloc((size_t)size);assert(*out);
    size_t got=fread(*out,1,(size_t)size,f);fclose(f);
    if(got!=(size_t)size) { free(*out);*out=0;return -EIO; }
    *n=got;return 0;
}
/* A Windows 4 INF in netnovel.inf's form: one NE2000-compatible model,
 * the Windows 98 NDIS 3 miniport (DevLoader *ndis, DeviceVxDs), a
 * LogConfig section with a stray line. */
static const char legacy[]=
"[version]\nsignature=\"$CHICAGO$\"\nClass=Net\nProvider=%V_MS%\n"
"[Manufacturer]\n%V_NOVELL%=Novell\n"
"[Novell]\n%*pnp80d6.DeviceDesc%=*pnp80D6.ndi, *pnp80d6\n"
"[*pnp80D6.ndi]\nAddReg=*pnp80D6.ndi.reg,ne2000.ndi.reg\nLogConfig=*pnp80D6.LogConfig,second.LogConfig\nCopyFiles=ne2000.files\n"
"[*PNP80D6.ndi.reg]\nHKR,Ndi,DeviceID,,\"*PNP80D6\"\n"
"[ne2000.ndi.reg]\nHKR,,DevLoader,,*ndis\nHKR,,DeviceVxDs,,ne2000.sys\nHKR,NDI\\params\\IOBaseAddress,resc,1,02,00,00,00\n"
"[*pnp80D6.LogConfig]\nIRQConfig=3,4,5,9,10,11\nIOConfig=20@200-3FF%FFE0(3FF::)\nConfigPriority=HARDRECONFIG\n"
"****************************************************************************\n"
"[second.LogConfig]\nConfigPriority=SUBOPTIMAL\nIOConfig=300-31F\nIRQConfig=15\n"
"[ne2000.files]\nne2000.sys\n"
"[DestinationDirs]\nDefaultDestDir=11\n"
"[SourceDisksNames]\n1=\"Disk\",,\n[SourceDisksFiles]\nne2000.sys=1\n"
"[Strings]\nV_MS=\"Microsoft\"\nV_NOVELL=\"Novell/Anthem\"\n*pnp80d6.DeviceDesc=\"NE2000 Compatible\"\n";
static int strcasecmp_like(const char *a,const char *b);
static const struct ndp_value_view *value(const struct ndp_manifest *m,const char *key,const char *name)
{
    static struct ndp_value_view v;
    for(unsigned i=0;i<m->parameter_count;i++) {
        assert(ndp_value_at(m,i,&v));
        if(v.type!=NDP_PRIVATE_KEY && !strcasecmp_like(v.key,key) && !strcasecmp_like(v.name,name)) return &v;
    }
    return 0;
}
static int strcasecmp_like(const char *a,const char *b)
{
    for(;*a && *b;a++,b++) { int x=*a>='a' && *a<='z'?*a-32:*a,y=*b>='a' && *b<='z'?*b-32:*b;if(x!=y) return 1; }
    return *a || *b;
}
static void key_of(const struct ndis_isa_identity *d,struct ndp_device *out)
{ uint32_t k[8];assert(ndis_isa_device_key(d,k));memcpy(out,k,sizeof(*out)); }
int main(int argc,char **argv)
{
    struct dp_plan *plan=calloc(1,sizeof(*plan));assert(plan);char reason[160];
    struct ndis_isa_identity id;struct ndp_device dev;
    /* Add New Hardware: the model's ID is the root device's hardware ID. */
    assert(ndis_isa_root_identity(&id,"*pnp80d6",0));key_of(&id,&dev);
    inf_text=legacy;
    int e=dp_parse_nonpci_media(plan,"legacy.inf",&dev,id.hardware_ids,id.compatible_ids,2,0x0409u,NULL,0,fetch,0,reason);
    if(e) fprintf(stderr,"refused: %s\n",reason);
    assert(!e);
    const struct ndp_manifest *m=&plan->manifest;
    assert(m->tail.kind==NDP_KIND_MINIPORT && !memcmp(&m->device,&dev,sizeof(dev)) && ndp_device_nonpci(&m->device));
    assert(!strcasecmp_like(m->hardware_id,"*PNP80D6") && !strcmp(m->service,"ne2000") && !strcmp(m->package,"legacy-isa4-0-00000000"));
    assert(!strcmp(m->name,"NE2000 Compatible"));
    /* Both LogConfig sections, in order, their lines kept; the stray line dropped. */
    const struct ndp_value_view *v=value(m,"adapter/LogConfig","0000");
    static const char first[]="IRQConfig=3,4,5,9,10,11\0IOConfig=20@200-3FF%FFE0(3FF::)\0ConfigPriority=HARDRECONFIG\0";
    assert(v && v->type==NDP_MULTI_STRING && v->bytes==sizeof(first) && !memcmp(v->data,first,sizeof(first)));
    v=value(m,"adapter/LogConfig","0001");
    static const char second[]="ConfigPriority=SUBOPTIMAL\0IOConfig=300-31F\0IRQConfig=15\0";
    assert(v && v->bytes==sizeof(second) && !memcmp(v->data,second,sizeof(second)));
    /* Each recorded section reads back into the CM's requirements. */
    static struct ndis_cm_requirements r;ndis_cm_requirements_init(&r);
    for(unsigned c=0;c<2;c++) {
        v=value(m,"adapter/LogConfig",c?"0001":"0000");assert(ndis_cm_config_begin(&r));
        for(const char *at=(const char *)v->data;*at;at+=strlen(at)+1) {
            char line[256];snprintf(line,sizeof(line),"%s",at);char *eq=strchr(line,'=');assert(eq);*eq=0;
            const char *why;assert(ndis_cm_config_line(&r,line,eq+1,&why));
        }
    }
    assert(r.configs==2 && r.config[0].priority==NDIS_LCPRI_HARDRECONFIG && r.config[1].priority==NDIS_LCPRI_SUBOPTIMAL);
    /* The package record is valid and names no PCI function. */
    char guid[39];ndp_adapter_guid(&m->device,guid);assert(guid[0]=='{');
    char instance[96];dp_instance_id(&m->device,instance);assert(!strcmp(instance,"ROOT\\NET\\0000"));
    /* A malformed or unresolved LogConfig section refuses the install. */
    char *bad=malloc(sizeof(legacy)+16);strcpy(bad,legacy);
    char *at=strstr(bad,"IOConfig=300-31F");memcpy(at,"IOConfig=300-2FF",16);inf_text=bad;
    assert(dp_parse_nonpci_media(plan,"legacy.inf",&dev,id.hardware_ids,0,2,0x0409u,NULL,0,fetch,0,reason)==-EINVAL &&
           strstr(reason,"LogConfig"));
    strcpy(bad,legacy);at=strstr(bad,"second.LogConfig\n");memcpy(at,"absent",6);inf_text=bad;
    assert(dp_parse_nonpci_media(plan,"legacy.inf",&dev,id.hardware_ids,0,2,0x0409u,NULL,0,fetch,0,reason)==-EINVAL);
    free(bad);inf_text=legacy;
    /* An ISA PnP card: the INF model's compatible-ID match (*PNP80D6), its
     * own record and package name with the card serial number. */
    const char compatible[1][8]={"PNP80D6"};
    assert(ndis_isa_pnp_identity(&id,"EDI0216",0,false,0xc0ffee,"EDI0216",compatible,1));key_of(&id,&dev);
    assert(!dp_parse_nonpci_media(plan,"legacy.inf",&dev,id.hardware_ids,id.compatible_ids,2,0x0409u,NULL,0,fetch,0,reason));
    assert(!strcmp(plan->manifest.package,"legacy-isa1-0-00c0ffee") && !strcasecmp_like(plan->manifest.hardware_id,"*PNP80D6"));
    dp_instance_id(&plan->manifest.device,instance);assert(!strcmp(instance,"ISAPNP\\EDI0216\\00C0FFEE"));
    /* No ID matches: refused; a PCI device or malformed lists: refused. */
    assert(ndis_isa_pnp_identity(&id,"TCM5090",0,false,1,"TCM5090",0,0));key_of(&id,&dev);
    assert(dp_parse_nonpci_media(plan,"legacy.inf",&dev,id.hardware_ids,0,2,0x0409u,NULL,0,fetch,0,reason)==-EINVAL);
    struct ndp_device pci={0,3,0,0x10ec,0x8029,0,0,0};
    assert(dp_parse_nonpci_media(plan,"legacy.inf",&pci,"*PNP80D6\0",0,2,0x0409u,NULL,0,fetch,0,reason)==-EINVAL);
    assert(dp_parse_nonpci_media(plan,"legacy.inf",&dev,"A,B\0",0,2,0x0409u,NULL,0,fetch,0,reason)==-EINVAL);
    assert(dp_parse_nonpci_media(plan,"legacy.inf",&dev,"",0,2,0x0409u,NULL,0,fetch,0,reason)==-EINVAL);
    printf("PASS round 33 non-PCI importer: Add New Hardware root device, ISA PnP IDs, LogConfig recorded\n");
    /* Windows 98 SE's own netnovel.inf: NE2000 Compatible installed as Windows 98 does. */
    if(argc>1) {
        folder=argv[1];inf_text=0;
        assert(ndis_isa_root_identity(&id,"*PNP80D6",1));key_of(&id,&dev);
        /* By ID alone the Novell and Linksys rows tie (Windows 98 shows
         * both); Add New Hardware's manufacturer choice decides. */
        e=dp_parse_nonpci_media(plan,"netnovel.inf",&dev,id.hardware_ids,0,2,0x0409u,NULL,0,fetch,0,reason);
        if(e==-ENOENT) { printf("Windows 98 SE INFs absent (ignored input)\n");free(plan);return 0; }
        assert(e==-EINVAL && strstr(reason,"Ambiguous"));
        e=dp_parse_root_media(plan,"netnovel.inf",1,"*PNP80D6","Novell",2,0x0409u,NULL,0,fetch,0,reason);
        if(e) fprintf(stderr,"netnovel.inf refused: %s\n",reason);
        assert(!e && !strcmp(plan->manifest.service,"ne2000") && value(&plan->manifest,"adapter/LogConfig","0000") &&
               !memcmp(&plan->manifest.device,&dev,sizeof(dev)));
        printf("PASS round 33 Windows 98 SE netnovel.inf NE2000 Compatible (%s, service %s)\n",plan->manifest.name,plan->manifest.service);
    }
    free(plan);
    return 0;
}
