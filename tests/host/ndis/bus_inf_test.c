/* fx-ndis round 26 (lead decision 3): WDM bus packages and the NDIS package
 * of a bus driver's child device, as Windows installs them. Authored INFs
 * shaped like NVIDIA's nvnetbus.inf / nvenetfd.inf; no owner media.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include "ndp_views.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void sha256(const void *,size_t,uint8_t out[32]);
static char input[16384];static unsigned checks;
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"model.inf")) return -ENOENT;
    *bytes=strlen(input);*out=malloc(*bytes);if(!*out) return -ENOMEM;
    memcpy(*out,input,*bytes);return 0;
}
static const struct ndp_device nforce={.bus=0,.slot=10,.function=0,.vendor=0x10de,.device=0x00df,.revision=0xa2};
/* nvnetbus.inf's shape: an NT INF of its own setup class (ClassInstall32), the bus driver's kernel service. */
static const char bus_body[]=
    "Provider=nVidia\nDriverVer=05/17/2004,4.4.2\n"
    "[DestinationDirs]\nDefaultDestDir=12\n"
    "[SourceDisksNames]\n1=Disk,,,\n[SourceDisksFiles]\nnvnetbus.sys=1\n"
    "[Manufacturer]\nNVIDIA=Standard\n"
    "[Standard]\n\"NVIDIA Network Bus Enumerator\"=nvnetBus_Device,PCI\\VEN_10DE&DEV_008C\n"
    "\"NVIDIA Network Bus Enumerator\"=nvnetBus_Device,PCI\\VEN_10DE&DEV_00DF\n"
    "[nvnetBus_Device.NT]\nCopyFiles=Drivers_Dir\n[Drivers_Dir]\nnvnetbus.sys\n"
    "[nvnetBus_Device.NT.Services]\nAddService=nvnetbus,0x00000002,nvnetbus_Service_Inst\n"
    "[nvnetbus_Service_Inst]\nDisplayName=\"NVIDIA Network Bus Enumerator\"\nServiceType=1\nStartType=3\nErrorControl=1\n"
    "ServiceBinary=%12%\\nvnetbus.sys\nLoadOrderGroup=Extended Base\n";
static int parse_bus(struct dp_plan *p,const char *class_lines,char reason[160])
{
    /* class_lines: the [Version] Class lines, then (after a blank line) sections placed after the body. */
    const char *sections=strstr(class_lines,"\n\n");int head=sections?(int)(sections-class_lines)+1:(int)strlen(class_lines);
    assert(snprintf(input,sizeof(input),"[Version]\nSignature=\"$WINDOWS NT$\"\n%.*s%s%s",head,class_lines,bus_body,
                    sections?sections+2:"")<(int)sizeof(input));checks++;
    return dp_parse_media(p,"model.inf",&nforce,2,0x0409u,NULL,0,fetch,NULL,reason);
}
/* nvenetfd.inf's shape: a $Chicago$ Net INF whose models are the bus driver's child IDs; the
 * Windows 98 install is absent, the NT 5.1 one is selected. */
#define CHILD_GUID "{1a3e09be-1e45-494b-9174-d7385b45bbf5}"
static int parse_child(struct dp_plan *p,const char *klass,const char *models,const char *hardware,const char *compatible,char reason[160])
{
    assert(snprintf(input,sizeof(input),
        "[version]\nClass=%s\nClassGUID={4D36E972-E325-11CE-BFC1-08002BE10318}\nSignature=\"$Chicago$\"\nProvider=Nvidia\nDriverVer=05/17/2004,4.4.2\n"
        "[Manufacturer]\nNvidia=Nvidia,NTx86.5.1\n"
        "[Nvidia]\n\"NVIDIA nForce Networking Controller\"=NVENET_2k.NDI,%s\n"
        "[Nvidia.NTx86.5.1]\n%s"
        "[NVENET_XP.NDI.NT]\nCharacteristics=0x81\nBusType=1\nAddReg=NVENET_XP.reg\nCopyFiles=NVENET_XP.CopyFiles\n"
        "[NVENET_XP.reg]\nHKR,Ndi,Service,0,\"NVENETFD\"\nHKR,Ndi\\Interfaces,UpperRange,0,\"ndis5\"\n"
        "[NVENET_XP.CopyFiles]\nNVENETFD.sys,nvefdxp.sys,,2\n"
        "[NVENET_XP.NDI.NT.Services]\nAddService=NVENETFD,2,NVENET.Service\n"
        "[NVENET.Service]\nDisplayName=\"NVIDIA nForce Networking Controller Driver\"\nServiceType=1\nStartType=3\nErrorControl=1\n"
        "ServiceBinary=%%12%%\\NVENETFD.sys\nLoadOrderGroup=NDIS\n"
        "[SourceDisksNames]\n1=Disk,,,\n[SourceDisksFiles]\nnvefdxp.sys=1\n[DestinationDirs]\nNVENET_XP.CopyFiles=12\n",
        klass,CHILD_GUID "\\NVNET_DEV00DF",models)<(int)sizeof(input));checks++;
    return dp_parse_child_media(p,"model.inf",&nforce,hardware,compatible,2,0x0409u,NULL,0,fetch,NULL,reason);
}
static int staged_read(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{
    const struct ndp_manifest *m=ctx;const void *data;size_t bytes;*got=0;
    if(!strcmp(name,"model.inf")) { data=input;bytes=strlen(input); }
    else if(!strcmp(name,"registry.ndp")) {
        bytes=ndp_registry_bytes(m);
        if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;assert(ndp_registry_copy(m,off,out,*got)); }
        return 0;
    } else { data="S";bytes=1; }
    if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;memcpy(out,(const uint8_t *)data+off,*got); }
    return 0;
}
static void stage(struct ndp_manifest *m)
{
    for(unsigned i=0;i<m->file_count;i++) {
        const char *data=!strcmp(m->files[i].name,"model.inf")?input:"S";
        m->files[i].bytes=(uint32_t)strlen(data);sha256(data,strlen(data),m->files[i].hash);
    }
    ndp_seal(m);assert(ndp_manifest_valid(m));
}
/* The owner's pack (ignored input, read only): UIU/nvnetbus.inf and UIU/nvenetfd.inf. */
static const char *pack_folder;
static int fetch_pack(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;char path[1024];snprintf(path,sizeof(path),"%s/%s",pack_folder,name);
    FILE *f=fopen(path,"rb");if(!f) return -ENOENT;
    fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,0,SEEK_SET);
    if(n<=0 || n>1048576) { fclose(f);return -EIO; }
    *out=malloc((size_t)n);if(!*out) { fclose(f);return -ENOMEM; }
    *bytes=fread(*out,1,(size_t)n,f);fclose(f);return *bytes==(size_t)n?0:-EIO;
}
static void pack(struct dp_plan *p)
{
    char reason[160];const struct ndp_manifest *m=&p->manifest;
    int e=dp_parse_media(p,"nvnetbus.inf",&nforce,2,0x0409u,"D:\\UIU",0,fetch_pack,NULL,reason);
    fprintf(stderr,"pack nvnetbus.inf: %d %s kind=%u service=%s id=%s install=%s helpers=%u\n",e,e?reason:"",(unsigned)m->tail.kind,
           m->service,m->hardware_id,m->install,m->helper_count);
    assert(!e && m->tail.kind==NDP_KIND_BUS && !strcmp(m->service,"nvnetbus"));
    const char hw[]="{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF\0";
    e=dp_parse_child_media(p,"nvenetfd.inf",&nforce,hw,NULL,2,0x0409u,"D:\\UIU",0,fetch_pack,NULL,reason);
    fprintf(stderr,"pack nvenetfd.inf: %d %s kind=%u service=%s id=%s install=%s binary=%s\n",e,e?reason:"",(unsigned)m->tail.kind,
           m->service,m->hardware_id,m->install,e?"":m->files[m->binary].name);
    assert(!e && m->tail.kind==NDP_KIND_CHILD && !strcmp(m->service,"NVENETFD"));
}
int main(int argc,char **argv)
{
    struct dp_plan *p=malloc(sizeof(*p));assert(p);char reason[160];
    if(argc>1) { pack_folder=argv[1];pack(p);free(p);puts("PASS fx-ndis round 26 pack bus packages (nvnetbus.inf, nvenetfd.inf)");return 0; }
    const struct ndp_manifest *m=&p->manifest;
    /* The vendor-class bus INF (ClassInstall32) installs as a bus package on the PCI function it names. */
    int e=parse_bus(p,"Class=\"NVIDIA Network Bus Enumerator\"\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nAddreg=ClassReg\n[ClassReg]\nHKR,,,,\"NVIDIA Network Bus Enumerator\"\n",reason);
    if(e) fprintf(stderr,"bus parse: %d %s\n",e,reason);
    assert(!e && m->tail.kind==NDP_KIND_BUS && !strcmp(m->service,"nvnetbus") && !strcmp(m->hardware_id,"PCI\\VEN_10DE&DEV_00DF"));
    assert(!strcmp(m->install,"nvnetBus_Device.nt") && !strcmp(m->files[m->binary].name,"nvnetbus.sys"));
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    /* A System-class INF too. */
    assert(!parse_bus(p,"Class=System\nClassGuid={4D36E97D-E325-11CE-BFC1-08002BE10318}\n",reason) && m->tail.kind==NDP_KIND_BUS);
    /* Another class without its own class installation: not a package this lane installs. */
    assert(parse_bus(p,"Class=Display\nClassGuid={4D36E968-E325-11CE-BFC1-08002BE10318}\n",reason)==-EINVAL);
    /* The child's Net INF: matched on the bus driver's child IDs (case-insensitive), the NT 5.1 install. */
    const char child_hw[]=CHILD_GUID "\\NVNET_DEV00DF\0" CHILD_GUID "\\NVNET\0";
    const char *xp="\"NVIDIA nForce Networking Controller\"=NVENET_XP.NDI,{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV008C\n"
                   "\"NVIDIA nForce Networking Controller\"=NVENET_XP.NDI,{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF\n";
    e=parse_child(p,"Net",xp,child_hw,NULL,reason);
    if(e) fprintf(stderr,"child parse: %d %s\n",e,reason);
    assert(!e && m->tail.kind==NDP_KIND_CHILD && !strcmp(m->hardware_id,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF"));
    assert(!strcmp(m->install,"NVENET_XP.NDI.nt") && !strcmp(m->service,"NVENETFD") && !memcmp(&m->device,&nforce,sizeof(nforce)));
    /* Staged verification reparses it against its matching ID; a different ID is a mismatch. */
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    struct ndp_manifest *copy=malloc(m->size);assert(copy);memcpy(copy,m,m->size);
    strcpy(copy->hardware_id,CHILD_GUID "\\NVNET_DEV008C");ndp_seal(copy);
    assert(ndp_manifest_valid(copy) && dp_verify_staged(copy,staged_read,copy,reason));checks++;
    /* A child package names a child ID, never a PCI one; kinds above 2 are invalid. */
    strcpy(copy->hardware_id,"PCI\\VEN_10DE&DEV_00DF");ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    memcpy(copy,m,m->size);copy->tail.kind=3;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    free(copy);
    /* Identifier score: an entry naming the child's hardware ID beats one naming only its second ID. */
    const char *ranked="\"Second\"=NVENET_XP.NDI," CHILD_GUID "\\NVNET\n\"First\"=NVENET_XP.NDI," CHILD_GUID "\\NVNET_DEV00DF\n";
    assert(!parse_child(p,"Net",ranked,child_hw,NULL,reason) && !strcmp(m->name,"First"));
    /* A compatible ID matched when nothing else is. */
    const char only_hw[]=CHILD_GUID "\\OTHER\0",compat[]=CHILD_GUID "\\NVNET_DEV00DF\0";
    assert(!parse_child(p,"Net",xp,only_hw,compat,reason) && !strcmp(m->hardware_id,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF"));
    /* No model for the child; a non-Net INF for a child; ID lists that are not child IDs. */
    assert(parse_child(p,"Net",xp,only_hw,NULL,reason)==-EINVAL && strstr(reason,"child device"));
    assert(parse_child(p,"System",xp,child_hw,NULL,reason)==-EINVAL);
    assert(parse_child(p,"Net",xp,"PCI\\VEN_10DE&DEV_00DF\0",NULL,reason)==-EINVAL);
    assert(parse_child(p,"Net",xp,"\0",NULL,reason)==-EINVAL);
    assert(dp_parse_child_media(p,"model.inf",&nforce,NULL,NULL,2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL);
    /* Through dp_parse_media (no child IDs) the same Net INF matches no PCI ID. */
    assert(dp_parse_media(p,"model.inf",&nforce,2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL);
    free(p);
    printf("PASS fx-ndis round 26 bus packages: %u parses; vendor-class (ClassInstall32) and System-class bus INFs as "
           "NDP_KIND_BUS, other classes refused, the child's Net INF ranked by identifier score on its IDs (NDP_KIND_CHILD, "
           "NT 5.1 install), staged reverification, invalid kinds and IDs\n",checks);
    return 0;
}
