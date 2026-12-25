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
    /* Round 27: its own class, recorded, and its ClassInstall32 (Class, the class name, Icon -19, NoInstallClass 1). */
    assert(!strcmp(m->class_name,"NVIDIA Network Bus Enumerator") && !strcmp(m->class_guid,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}"));
    unsigned class_effects=0;
    for(unsigned i=0;i<m->effect_count;i++) {
        const struct ndp_effect_view *v=ndp_effect_ref(m,i);
        if(!(v->flags&NDP_REG_CLASS_INSTALL)) continue;
        class_effects++;assert(v->root==NDP_HKLM && !strcmp(v->value.key,"System\\CurrentControlSet\\Control\\Class\\{1A3E09BE-1E45-494B-9174-D7385B45BBF5}"));
    }
    fprintf(stderr,"pack nvnetbus.inf: class \"%s\" %s, %u class-installation effects\n",m->class_name,m->class_guid,class_effects);
    assert(class_effects==4);
    const char hw[]="{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF\0";
    e=dp_parse_child_media(p,"nvenetfd.inf",&nforce,hw,NULL,2,0x0409u,"D:\\UIU",0,fetch_pack,NULL,reason);
    fprintf(stderr,"pack nvenetfd.inf: %d %s kind=%u service=%s id=%s install=%s binary=%s\n",e,e?reason:"",(unsigned)m->tail.kind,
           m->service,m->hardware_id,m->install,e?"":m->files[m->binary].name);
    assert(!e && m->tail.kind==NDP_KIND_CHILD && !strcmp(m->service,"NVENETFD"));
    assert(!strcmp(m->class_name,"Net") && !strcmp(m->class_guid,NDP_NET_CLASS_GUID));
    /* Round 30 (Intel ANS stage (b)): the ANS protocol edge and its virtual miniport, by component ID. */
    char range[64];
    e=dp_parse_component_media(p,"ANSP2KXP.INF","iANSProtocol",2,0x0409u,"D:\\UIU",0,fetch_pack,NULL,reason);
    fprintf(stderr,"pack ANSP2KXP.INF: %d %s kind=%u service=%s id=%s install=%s binary=%s\n",e,e?reason:"",(unsigned)m->tail.kind,
            m->service,m->hardware_id,m->install,e?"":m->files[m->binary].name);
    assert(!e && m->tail.kind==NDP_KIND_PROTOCOL && !strcmp(m->service,"iANSProtocol") && !strcmp(m->files[m->binary].name,"ianswxp.sys"));
    assert(!strcmp(m->class_name,NDP_NETTRANS_CLASS) && ndp_interface_range(m,0,range,sizeof(range)) && ndp_ranges_bind("ndis5",range));
    /* Round 31 (lead decision 3): its notify object, PRONtObj.dll (Ndi\ClsID
     * {B9849E51-...}); the INF does not copy it: taken from its folder to DIRID 11. */
    {
        int h=ndp_notify_helper(m);
        fprintf(stderr,"pack ANSP2KXP.INF notify: helper=%d file=%s dirid=%u\n",h,h>=0?m->files[m->helpers[h].file].name:"-",
                h>=0?m->destinations[m->helpers[h].file].dirid:0u);
        assert(h==0 && !strcmp(m->files[m->helpers[0].file].name,"PRONtObj.dll") && m->destinations[m->helpers[0].file].dirid==11);
        assert(!strcmp(m->helpers[0].entry,NDP_NOTIFY_ENTRY));
        /* The Network panel's model list of each INF for its class. */
        struct dp_model models[8];
        int n=dp_component_models("ANSP2KXP.INF","NetTrans",2,fetch_pack,NULL,models,8,reason);
        assert(n==1 && !strcmp(models[0].id,"iANSProtocol") && models[0].name[0]);
        assert(!dp_component_models("ANSP2KXP.INF","Net",2,fetch_pack,NULL,models,8,reason));
        n=dp_component_models("ANSM2KXP.INF","Net",2,fetch_pack,NULL,models,8,reason);
        assert(n==1 && !strcmp(models[0].id,"iANSMiniport"));
        fprintf(stderr,"pack models: ANSP2KXP.INF NetTrans iANSProtocol, ANSM2KXP.INF Net iANSMiniport \"%s\"\n",models[0].name);
    }
    e=dp_parse_component_media(p,"ANSM2KXP.INF","iANSMiniport",2,0x0409u,"D:\\UIU",0,fetch_pack,NULL,reason);
    fprintf(stderr,"pack ANSM2KXP.INF: %d %s kind=%u service=%s id=%s install=%s binary=%s helpers=%u\n",e,e?reason:"",(unsigned)m->tail.kind,
            m->service,m->hardware_id,m->install,e?"":m->files[m->binary].name,m->helper_count);
    assert(!e && m->tail.kind==NDP_KIND_VIRTUAL && !strcmp(m->service,"iANSMiniport") && !strcmp(m->files[m->binary].name,"ianswxp.sys"));
    assert(ndp_interface_range(m,1,range,sizeof(range)) && !strcmp(range,"ndis5"));
}
/* fx-ndis round 27 (lead decisions 1 and 5): the INF's setup class and its class installation. */
static unsigned class_effect_count(const struct ndp_manifest *m)
{
    unsigned n=0;
    for(unsigned i=0;i<m->effect_count;i++) if(ndp_effect_ref(m,i)->flags&NDP_REG_CLASS_INSTALL) n++;
    return n;
}
static const struct ndp_effect_view *class_effect(const struct ndp_manifest *m,const char *key,const char *name)
{
    for(unsigned i=0;i<m->effect_count;i++) {
        const struct ndp_effect_view *v=ndp_effect_ref(m,i);
        if((v->flags&NDP_REG_CLASS_INSTALL) && !strcmp(v->value.key,key) && !strcmp(v->value.name,name)) return v;
    }
    return NULL;
}
/* fx-ndis round 30 (Intel ANS stage (b)): components installed without a device by their component ID.
 * Authored INFs shaped like Intel's ANSP2KXP.INF (NetTrans, the protocol edge iANSProtocol) and
 * ANSM2KXP.INF (Net, the virtual miniport iANSMiniport, NCF_VIRTUAL); no owner media. */
static const char protocol_inf[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=NetTrans\nClassGUID={4d36e975-e325-11ce-bfc1-08002be10318}\n"
    "Provider=Intel\nDriverVer=11/11/2004,8.01.05.0000\n"
    "[Manufacturer]\nIntel=Intel,NT.5.1\n[ControlFlags]\nExcludeFromSelect=*\n"
    "[Intel]\n\"ANS Protocol\"=P.ndi,iANSProtocol\n[Intel.NT.5.1]\n\"ANS Protocol\"=P.ndi.NT.5.1,iANSProtocol\n"
    "[P.ndi]\nAddReg=P.reg\nCharacteristics=0x00\nCopyFiles=P.files\n"
    "[P.ndi.NT.5.1]\nAddReg=P.reg\nCharacteristics=0x00\nCopyFiles=P.files\n[P.files]\nianswxp.sys,,,2\n"
    "[P.reg]\nHKR,Ndi,ClsId,,{B9849E51-3495-11D3-883A-0004AC066F24}\nHKR,Ndi,ComponentDll,,\"PRONtObj.dll\"\n"
    "HKR,Ndi,Service,,\"%s\"\nHKR,Ndi\\Interfaces,UpperRange,,\"tdi\"\nHKR,Ndi\\Interfaces,LowerRange,,\"ndis5,ndisatm\"\n"
    "[P.ndi.NT.5.1.Services]\nAddService=iANSProtocol,%s,P.svc\n"
    "[P.svc]\nServiceType=1\nStartType=3\nErrorControl=1\nServiceBinary=%%12%%\\ianswxp.sys\nLoadOrderGroup=NDIS\n"
    "[P.svc.AddReg]\n[DestinationDirs]\nDefaultDestDir=11\nP.files=12\n[SourceDisksNames]\n1=Disk,,,\n[SourceDisksFiles]\nianswxp.sys=1\n";
static const char virtual_inf[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nClassGUID={4D36E972-E325-11CE-BFC1-08002BE10318}\n"
    "Provider=Intel\nDriverVer=11/11/2004,8.01.05.0000\n"
    "[Manufacturer]\nIntel=Intel,NT.5.1\n[Intel.NT.5.1]\n\"ANS Virtual Adapter\"=M.ndi.NT.5.1,iANSMiniport\n"
    "[M.ndi.NT.5.1]\nAddReg=M.reg\nCharacteristics=%s\nCopyFiles=M.files\n[M.files]\nianswxp.sys,,,2\n"
    "[M.reg]\nHKR,Ndi,Service,,\"iANSMiniport\"\nHKR,Ndi\\Interfaces,\"UpperRange\",0x2,\"ndis5\"\n"
    "HKR,Ndi\\Interfaces,\"LowerRange\",0x2,\"ethernet\"\n"
    "[M.ndi.NT.5.1.Services]\nAddService=iANSMiniport,2,M.svc\n"
    "[M.svc]\nServiceType=1\nStartType=3\nErrorControl=1\nServiceBinary=%%12%%\\ianswxp.sys\n"
    "[DestinationDirs]\nDefaultDestDir=11\nM.files=12\n[SourceDisksNames]\n1=Disk,,,\n[SourceDisksFiles]\nianswxp.sys=1\n";
static int parse_component(struct dp_plan *p,const char *component,char reason[160])
{ checks++;return dp_parse_component_media(p,"model.inf",component,2,0x0409u,NULL,0,fetch,NULL,reason); }
static struct ndp_manifest *adapter_record(const char *upper)
{
    /* A miniport record with only its Ndi\Interfaces values (the binding rule reads nothing else). */
    struct ndp_build b={0};
    assert(!ndp_build_put(&b,0,"adapter/Ndi\\Interfaces","UpperRange",NDP_STRING,(const uint8_t *)upper,(uint32_t)strlen(upper)+1));
    assert(!ndp_build_put(&b,1,"adapter/Ndi\\Interfaces","LowerRange",NDP_STRING,(const uint8_t *)"ethernet",9));
    struct ndp_manifest header={0};header.version=NDP_VERSION;header.size=sizeof(header);
    struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,&header,&m) && m);ndp_build_free(&b);
    return m;
}
static void round30_components(struct dp_plan *p)
{
    char reason[160];const struct ndp_manifest *m=&p->manifest;static const struct ndp_device none;
    /* The protocol: NetTrans, matched by component ID (case-insensitive), the NT 5.1 install, AddService flags 0. */
    assert(snprintf(input,sizeof(input),protocol_inf,"iANSProtocol","0")<(int)sizeof(input));
    int e=parse_component(p,"iansprotocol",reason);
    if(e) fprintf(stderr,"protocol parse: %d %s\n",e,reason);
    assert(!e && m->tail.kind==NDP_KIND_PROTOCOL && !strcmp(m->hardware_id,"iANSProtocol") && !strcmp(m->service,"iANSProtocol"));
    assert(!strcmp(m->install,"P.ndi.NT.5.1") && !strcmp(m->package,"model-iansprotocol") && !memcmp(&m->device,&none,sizeof(none)));
    assert(!strcmp(m->class_name,NDP_NETTRANS_CLASS) && !strcmp(m->class_guid,NDP_NETTRANS_CLASS_GUID));
    assert(!strcmp(m->files[m->binary].name,"ianswxp.sys"));
    char range[64];
    assert(ndp_interface_range(m,1,range,sizeof(range)) && !strcmp(range,"tdi"));
    assert(ndp_interface_range(m,0,range,sizeof(range)) && !strcmp(range,"ndis5,ndisatm"));
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    struct ndp_manifest *protocol=malloc(m->size);assert(protocol);memcpy(protocol,m,m->size);
    /* A record of the kind names no device and a component ID; changing either breaks it. */
    struct ndp_manifest *copy=malloc(m->size);assert(copy);
    memcpy(copy,m,m->size);copy->device.vendor=0x8086;ndp_seal(copy);assert(!ndp_manifest_valid(copy));checks++;
    memcpy(copy,m,m->size);strcpy(copy->hardware_id,"PCI\\VEN_8086&DEV_100E");ndp_seal(copy);assert(!ndp_manifest_valid(copy));checks++;
    memcpy(copy,m,m->size);strcpy(copy->class_name,"Net");ndp_seal(copy);assert(!ndp_manifest_valid(copy));checks++;
    memcpy(copy,m,m->size);copy->tail.kind=5;ndp_seal(copy);assert(!ndp_manifest_valid(copy));checks++;
    /* Reparsed by its component ID: another ID is a mismatch. */
    memcpy(copy,m,m->size);strcpy(copy->hardware_id,"iANSOther");ndp_seal(copy);
    assert(ndp_manifest_valid(copy) && dp_verify_staged(copy,staged_read,copy,reason));checks++;
    free(copy);
    /* Round 31: the model list the Network panel shows for the INF's class only. */
    {
        struct dp_model models[4];
        assert(dp_component_models("model.inf","NetTrans",2,fetch,NULL,models,4,reason)==1 && !strcmp(models[0].id,"iANSProtocol") &&
               !strcmp(models[0].name,"ANS Protocol"));
        assert(!dp_component_models("model.inf","Net",2,fetch,NULL,models,4,reason));
        assert(dp_component_models("missing.inf","NetTrans",2,fetch,NULL,models,4,reason)<0);checks++;
    }
    /* No such component; a component's Ndi Service that is not its service; an INF of another class. */
    assert(parse_component(p,"iANSMiniport",reason)==-EINVAL && strstr(reason,"component ID"));
    assert(snprintf(input,sizeof(input),protocol_inf,"Other","0")<(int)sizeof(input));
    assert(parse_component(p,"iANSProtocol",reason)==-EINVAL && strstr(reason,"Ndi Service"));
    assert(snprintf(input,sizeof(input),protocol_inf,"iANSProtocol","8")<(int)sizeof(input));
    assert(parse_component(p,"iANSProtocol",reason)==-EINVAL);
    assert(dp_parse_component_media(p,"model.inf","PCI\\VEN_8086",2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL);
    assert(dp_parse_component_media(p,"model.inf","",2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL);
    /* The virtual miniport: Net with NCF_VIRTUAL (0x80a1 as Intel's), ASSOCSERVICE. */
    assert(snprintf(input,sizeof(input),virtual_inf,"0x80a1")<(int)sizeof(input));
    e=parse_component(p,"iANSMiniport",reason);
    if(e) fprintf(stderr,"virtual parse: %d %s\n",e,reason);
    assert(!e && m->tail.kind==NDP_KIND_VIRTUAL && !strcmp(m->service,"iANSMiniport") && !strcmp(m->package,"model-iansminiport"));
    assert(!strcmp(m->class_name,"Net") && !memcmp(&m->device,&none,sizeof(none)));
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    struct ndp_manifest *virtual=malloc(m->size);assert(virtual);memcpy(virtual,m,m->size);
    /* A Net component that is physical, or not virtual, has no device to install on. */
    assert(snprintf(input,sizeof(input),virtual_inf,"0x84")<(int)sizeof(input));
    assert(parse_component(p,"iANSMiniport",reason)==-EINVAL && strstr(reason,"NCF_VIRTUAL"));
    assert(snprintf(input,sizeof(input),virtual_inf,"0x5")<(int)sizeof(input));
    assert(parse_component(p,"iANSMiniport",reason)==-EINVAL);
    /* Through the device paths the component INFs match nothing. */
    assert(dp_parse_media(p,"model.inf",&nforce,2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL);
    /* NetCfg's binding rule: an adapter's UpperRange meets the protocol's LowerRange. */
    assert(ndp_ranges_bind("ndis5","ndis5,ndisatm") && ndp_ranges_bind(" NDIS5 ","ndisatm , ndis5") && ndp_ranges_bind("ndis5_ip,ndisatm","ndis5,ndisatm"));
    assert(!ndp_ranges_bind("ndis5_ip","ndis5,ndisatm") && !ndp_ranges_bind("noupper","noupper") && !ndp_ranges_bind("","ndis5") &&
           !ndp_ranges_bind("ndis","ndis5") && !ndp_ranges_bind("ndis5",""));
    checks+=10;
    struct ndp_manifest *e1000=adapter_record("ndis5"),*atalk=adapter_record("ndis5_atalk");
    assert(ndp_binds(e1000,protocol) && !ndp_binds(atalk,protocol) && ndp_binds(virtual,protocol));
    assert(!ndp_binds(protocol,protocol) && !ndp_binds(protocol,e1000) && !ndp_binds(e1000,virtual));
    checks+=6;
    free(e1000);free(atalk);free(protocol);free(virtual);
    printf("PASS fx-ndis round 30 components: NetTrans protocol and NCF_VIRTUAL Net components by component ID "
           "(NDP_KIND_PROTOCOL/VIRTUAL, no device, staged reverification by ID, refusals), NetCfg UpperRange/LowerRange binding\n");
}
/* fx-ndis round 32: NetClient and NetService components (authored NT INFs shaped like Windows XP's
 * netclient/netservice INFs: Ndi\Service, Ndi\Interfaces ranges, AddService flags 0, an optional notify
 * object), and a Windows 98-only client ($Chicago$, DeviceVxDs) refused with its VxD named. */
static const char client_inf[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=%s\nClassGUID=%s\nProvider=Model\nDriverVer=01/01/2004,1.0\n"
    "[Manufacturer]\nModel=Model,NT.5.1\n[Model.NT.5.1]\n\"Model Network Client\"=C.ndi,ms_modelclient\n"
    "[C.ndi]\nAddReg=C.reg%s\nCharacteristics=0x80\nCopyFiles=C.files\n[C.files]\nmodelcl.sys,,,2\n"
    "[C.reg]\nHKR,Ndi,Service,,\"ModelCl\"\nHKR,Ndi\\Interfaces,UpperRange,,\"winnet5\"\nHKR,Ndi\\Interfaces,LowerRange,,\"netbios\"\n"
    "[C.notify]\nHKR,Ndi,ClsID,,{11111111-2222-3333-4444-555555555555}\nHKR,Ndi,ComponentDll,,modelno.dll\n"
    "[C.ndi.Services]\nAddService=ModelCl,0,C.svc\n"
    "[C.svc]\nServiceType=1\nStartType=3\nErrorControl=1\nServiceBinary=%%12%%\\modelcl.sys\n"
    "[DestinationDirs]\nDefaultDestDir=11\nC.files=12\n[SourceDisksNames]\n1=Disk,,,\n[SourceDisksFiles]\nmodelcl.sys=1\nmodelno.dll=1\n";
static const char client98_inf[]=
    "[version]\nsignature=\"$CHICAGO$\"\nClass=NetClient\nClassGUID={4d36e973-e325-11ce-bfc1-08002be10318}\nprovider=Model\n"
    "[Manufacturer]\nModel=MS\n[MS]\n\"Model Redirector\"=VREDIR.ndi,VREDIR\n"
    "[VREDIR.ndi]\nAddReg=VREDIR.ndi.reg\nDeviceID=VREDIR\n"
    "[VREDIR.ndi.reg]\nHKR,Ndi,DeviceID,,VREDIR\nHKR,Ndi\\Install,,,\"VREDIR.Install\"\n"
    "HKR,Ndi\\Interfaces,UpperRange,,\"winnet4,vredir\"\nHKR,Ndi\\Interfaces,LowerRange,,\"netbios,ipxDHost\"\n"
    "[VREDIR.Install]\nAddReg=VREDIR.AddReg\nCopyFiles=VREDIR.Files\n"
    "[VREDIR.AddReg]\nHKR,,DevLoader,,*ndis\nHKR,,DeviceVxDs,,vredir.vxd\n[VREDIR.Files]\nvredir.vxd\n";
static void round32_components(struct dp_plan *p)
{
    char reason[160];const struct ndp_manifest *m=&p->manifest;static const struct ndp_device none;
    const char *classes[][3]={{"NetClient","{4D36E973-E325-11CE-BFC1-08002BE10318}",NDP_NETCLIENT_CLASS_GUID},
                              {"NetService","{4d36e974-e325-11ce-bfc1-08002be10318}",NDP_NETSERVICE_CLASS_GUID}};
    for(unsigned c=0;c<2;c++) for(unsigned notify=0;notify<2;notify++) {
        assert(snprintf(input,sizeof(input),client_inf,classes[c][0],classes[c][1],notify?",C.notify":"")<(int)sizeof(input));
        int e=parse_component(p,"MS_ModelClient",reason);
        if(e) fprintf(stderr,"%s parse: %d %s\n",classes[c][0],e,reason);
        assert(!e && m->tail.kind==NDP_KIND_PROTOCOL && !strcmp(m->service,"ModelCl") && !memcmp(&m->device,&none,sizeof(none)));
        assert(!strcmp(m->class_name,classes[c][0]) && !strcmp(m->class_guid,classes[c][2]));
        assert(!strcmp(m->package,"model-ms_modelclient") && !strcmp(m->files[m->binary].name,"modelcl.sys"));
        /* Its driver key's Characteristics, as the network class installer writes it (0x80 NCF_HAS_UI). */
        unsigned found=0;
        for(unsigned i=0;i<m->parameter_count;i++) {
            struct ndp_value_view v;assert(ndp_value_at(m,i,&v));
            if(!strcmp(v.key,"adapter/") && !strcmp(v.name,"Characteristics")) { assert(v.type==NDP_DWORD && v.bytes==4 && v.data[0]==0x80 && !v.data[1]);found++; }
        }
        assert(found==1);
        /* A notify object is the component's helper, whatever its class. */
        assert(notify?ndp_notify_helper(m)>=0:ndp_notify_helper(m)<0);
        stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
        /* The record keeps its class: another class, or NetTrans's GUID under its name, is invalid. */
        struct ndp_manifest *copy=malloc(m->size);assert(copy);
        memcpy(copy,m,m->size);memcpy(copy->class_guid,NDP_NETTRANS_CLASS_GUID,sizeof(NDP_NETTRANS_CLASS_GUID));ndp_seal(copy);
        assert(!ndp_manifest_valid(copy));
        memcpy(copy,m,m->size);memset(copy->class_name,0,sizeof(copy->class_name));strcpy(copy->class_name,"Net");
        memcpy(copy->class_guid,NDP_NET_CLASS_GUID,sizeof(NDP_NET_CLASS_GUID));ndp_seal(copy);assert(!ndp_manifest_valid(copy));
        free(copy);checks+=2;
        /* Listed by the Network panel for its own class only. */
        struct dp_model models[4];
        assert(dp_component_models("model.inf",classes[c][0],2,fetch,NULL,models,4,reason)==1 && !strcmp(models[0].id,"ms_modelclient"));
        assert(!dp_component_models("model.inf","NetTrans",2,fetch,NULL,models,4,reason));checks++;
        /* A client never binds an adapter (LowerRange netbios meets no adapter's UpperRange). */
        struct ndp_manifest *adapter=adapter_record("ndis5");
        assert(!ndp_binds(adapter,m));free(adapter);checks++;
    }
    /* A class GUID that is not the class's own. */
    assert(snprintf(input,sizeof(input),client_inf,"NetClient",NDP_NETSERVICE_CLASS_GUID,"")<(int)sizeof(input));
    assert(parse_component(p,"ms_modelclient",reason)==-EINVAL);
    /* Another class still installs only on a device. */
    assert(snprintf(input,sizeof(input),client_inf,"Modem","{4D36E96D-E325-11CE-BFC1-08002BE10318}","")<(int)sizeof(input));
    assert(parse_component(p,"ms_modelclient",reason)==-EINVAL && strstr(reason,"clients, services"));
    /* Windows 98 only: the VxD its install loads is named. */
    assert(snprintf(input,sizeof(input),"%s",client98_inf)<(int)sizeof(input));
    assert(parse_component(p,"VREDIR",reason)==-EINVAL && strstr(reason,"vredir.vxd") && strstr(reason,"Model Redirector"));
    {
        struct dp_model models[4];
        assert(dp_component_models("model.inf","NetClient",2,fetch,NULL,models,4,reason)==1 && !strcmp(models[0].id,"VREDIR"));
    }
    checks+=4;
    printf("PASS fx-ndis round 32 client and service components: NetClient/NetService by component ID as NDP_KIND_PROTOCOL "
           "with their class recorded, notify objects, class refusals, Windows 98-only client refused naming its VxD\n");
}
/* fx-ndis round 32: Windows 98 SE's own network component INFs (ignored input, read only:
 * <win98se>/inf netcli.inf, netcli3.inf, netservr.inf, ndscli.inf, nettrans.inf, netbw.inf, netfam.inf).
 * Every model is listed for its class and refused at install with its VxD named, or with the missing NT
 * install where its Windows 98 install names none. */
static const char *win98_folder;
static int fetch_win98(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;char path[1024];snprintf(path,sizeof(path),"%s/%s",win98_folder,name);
    FILE *f=fopen(path,"rb");if(!f) return -ENOENT;
    fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,0,SEEK_SET);
    if(n<=0 || n>4194304) { fclose(f);return -EIO; }
    *out=malloc((size_t)n);if(!*out) { fclose(f);return -ENOMEM; }
    *bytes=fread(*out,1,(size_t)n,f);fclose(f);return *bytes==(size_t)n?0:-EIO;
}
static void win98se(struct dp_plan *p)
{
    static const char *const infs[][2]={{"netcli.inf","NetClient"},{"netcli3.inf","NetClient"},{"netbw.inf","NetClient"},
        {"netfam.inf","NetClient"},{"netservr.inf","NetService"},{"ndscli.inf","NetService"},{"nettrans.inf","NetTrans"}};
    unsigned listed=0,vxd=0,other=0;char reason[160];int vredir=0,vserver=0,mstcp=0;
    for(unsigned i=0;i<sizeof(infs)/sizeof(infs[0]);i++) {
        struct dp_model models[32];
        int n=dp_component_models(infs[i][0],infs[i][1],2,fetch_win98,NULL,models,32,reason);
        if(n<0) { fprintf(stderr,"win98se %s: models %d %s\n",infs[i][0],n,reason);assert(n>=0); }
        for(int k=0;k<n;k++) {
            listed++;
            int e=dp_parse_component_media(p,infs[i][0],models[k].id,2,0x0409u,"D:\\WIN98",0,fetch_win98,NULL,reason);
            fprintf(stderr,"win98se %s %s (%s): %d %s\n",infs[i][0],models[k].id,models[k].name,e,reason);
            assert(e==-EINVAL);
            if(strstr(reason,"virtual device driver")) vxd++;else other++;
            if(!strcmp(models[k].id,"VREDIR")) vredir=strstr(reason,"vredir.vxd")!=NULL;
            if(!strcmp(models[k].id,"VSERVER")) vserver=strstr(reason,"vserver.vxd")!=NULL;
            if(!strcmp(models[k].id,"MSTCP")) mstcp=strstr(reason,"vtdi.386")!=NULL;
        }
    }
    printf("PASS fx-ndis round 32 Windows 98 SE components: %u models listed, %u refused naming their VxD, %u without an NT install\n",
           listed,vxd,other);
    assert(listed && vredir && vserver && mstcp);
}
#define CLASS_KEY "System\\CurrentControlSet\\Control\\Class\\{1A3E09BE-1E45-494B-9174-D7385B45BBF5}"
static void round27(struct dp_plan *p)
{
    char reason[160];const struct ndp_manifest *m=&p->manifest;
    /* nvnetbus.inf's class installation: the class key with Class, then the section's AddReg (HKR = the class key). */
    int e=parse_bus(p,"Class=%ClassName%\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nAddreg=ClassReg\n"
                      "[ClassReg]\nHKR,,,,%ClassName%\nHKR,,Icon,,-19\nHKR,,NoInstallClass,,1\nHKR,Sub,Value,0x10001,7\n"
                      "[Strings]\nClassName=\"NVIDIA Network Bus Enumerator\"\n",reason);
    if(e) fprintf(stderr,"class parse: %d %s\n",e,reason);
    assert(!e && !strcmp(m->class_name,"NVIDIA Network Bus Enumerator") && !strcmp(m->class_guid,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}"));
    assert(class_effect_count(m)==5);
    const struct ndp_effect_view *v=class_effect(m,CLASS_KEY,"Class");
    assert(v && v->root==NDP_HKLM && v->operation==NDP_REG_SET && v->value.type==NDP_STRING && !strcmp((const char *)v->value.data,"NVIDIA Network Bus Enumerator"));
    v=class_effect(m,CLASS_KEY,"");assert(v && !strcmp((const char *)v->value.data,"NVIDIA Network Bus Enumerator"));
    v=class_effect(m,CLASS_KEY,"Icon");assert(v && !strcmp((const char *)v->value.data,"-19") && !strcmp(v->section,"ClassReg"));
    v=class_effect(m,CLASS_KEY "\\Sub","Value");assert(v && v->value.type==NDP_DWORD && v->value.data[0]==7);
    /* Staged reverification reproduces them; the record is valid only under v10 rules. */
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    struct ndp_effect_view old=*ndp_effect_ref(m,0);assert(old.flags&NDP_REG_CLASS_INSTALL);
    assert(ndp_effect_view_valid(&old,10) && !ndp_effect_view_valid(&old,9));
    old.operation=NDP_REG_REMOVE_STRING;assert(!ndp_effect_view_valid(&old,10));
    /* The decorated section wins (".NTx86", then ".NT", then the plain one); DelReg first. */
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nAddreg=Plain\n[Plain]\nHKR,,Plain,,1\n"
                  "[ClassInstall32.NT]\nAddReg=Nt\nDelReg=NtDel\n[Nt]\nHKR,,Nt,,1\n[NtDel]\nHKR,,Old\n",reason);
    assert(!e && !strcmp(m->class_name,"Bus") && class_effect(m,CLASS_KEY,"Nt") && !class_effect(m,CLASS_KEY,"Plain"));
    v=class_effect(m,CLASS_KEY,"Old");assert(v && v->operation==NDP_REG_DELETE);
    for(unsigned i=0;i<m->effect_count;i++) if(ndp_effect_ref(m,i)==v) assert(i<m->effect_count-1);   /* deletions before additions */
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32.NT]\nAddReg=Nt\n[Nt]\nHKR,,Nt,,1\n"
                  "[ClassInstall32.NTx86]\nAddReg=X86\n[X86]\nHKR,,X86,,1\n",reason);
    assert(!e && class_effect(m,CLASS_KEY,"X86") && !class_effect(m,CLASS_KEY,"Nt") && class_effect_count(m)==2);
    /* Round 28 (lead decision 2): BitReg on the class key, after the additions, with the v10 flag. */
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nBitReg=Bits\nAddReg=Add\n[Add]\nHKR,,Flags,1,00,00\n"
                  "[Bits]\nHKR,,Flags,1,0x80,1\nHKR,Sub,Other,0,0x01,0\n",reason);
    if(e) fprintf(stderr,"bitreg parse: %d %s\n",e,reason);
    assert(!e);
    v=class_effect(m,CLASS_KEY,"Flags");assert(v && v->operation==NDP_REG_SET);
    const struct ndp_effect_view *bits=0,*other=0;unsigned bits_at=0,add_at=0;
    for(unsigned i=0;i<m->effect_count;i++) {
        const struct ndp_effect_view *x=ndp_effect_ref(m,i);
        if(x->operation==NDP_REG_BITS && !strcmp(x->value.name,"Flags")) { bits=x;bits_at=i; }
        if(x->operation==NDP_REG_BITS && !strcmp(x->value.name,"Other")) other=x;
        if(x->operation==NDP_REG_SET && !strcmp(x->value.name,"Flags")) add_at=i;
    }
    assert(bits && (bits->flags&NDP_REG_CLASS_INSTALL) && (bits->flags&NDP_REG_SETBITS) && bits->root==NDP_HKLM &&
           !strcmp(bits->value.key,CLASS_KEY) && bits->value.data[0]==0x80 && bits->value.data[1]==1 && bits_at>add_at);
    assert(other && !(other->flags&NDP_REG_SETBITS) && !strcmp(other->value.key,CLASS_KEY "\\Sub"));
    assert(ndp_effect_view_valid(bits,10) && !ndp_effect_view_valid(bits,9));
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    /* Round 28: the class's files: CopyFiles and DelFiles flagged NDP_DEST_CLASS_INSTALL (the package's own not). */
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nAddReg=R\nCopyFiles=ClassFiles\nDelFiles=ClassOld\n"
                  "[R]\nHKR,,,,x\n[ClassFiles]\nnvclass.dll\n[ClassOld]\nold.cpl\n[DestinationDirs]\nClassFiles=11\nClassOld=11\n"
                  "[SourceDisksFiles]\nnvclass.dll=1\n",reason);
    if(e) fprintf(stderr,"class files parse: %d %s\n",e,reason);
    assert(!e);
    int class_file=-1,bus_file=-1;
    for(unsigned i=0;i<m->file_count;i++) {
        if(!strcmp(m->files[i].name,"nvclass.dll")) class_file=(int)i;
        if(!strcmp(m->files[i].name,"nvnetbus.sys")) bus_file=(int)i;
    }
    assert(class_file>=0 && bus_file>=0 && m->destinations[class_file].dirid==11 &&
           m->destinations[class_file].flags==NDP_DEST_CLASS_INSTALL && !(m->destinations[bus_file].flags&NDP_DEST_CLASS_INSTALL));
    assert(m->delete_count==1 && !strcmp(m->deletes[0].name,"old.cpl") && m->deletes[0].dirid==11 &&
           m->deletes[0].flags==NDP_DEST_CLASS_INSTALL);
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));   /* stage() seals and validates (v10) */
    /* CopyFiles=@file: one file to DefaultDestDir (12 here). */
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nCopyFiles=@nvprop.dll\n[SourceDisksFiles]\nnvprop.dll=1\n",reason);
    assert(!e);class_file=-1;
    for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->files[i].name,"nvprop.dll")) class_file=(int)i;
    assert(class_file>=0 && m->destinations[class_file].dirid==12 && m->destinations[class_file].flags==NDP_DEST_CLASS_INSTALL);
    /* Round 30: RenFiles, UpdateInis and UpdateIniFields of the class
     * installation are records flagged as the class's. */
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nRenFiles=Ren\nUpdateInis=Ini\nUpdateIniFields=Fld\n"
                  "[Ren]\nnew.dll,old.dll\n[Ini]\nsystem.ini,Bus,,Present=1\n[Fld]\nsystem.ini,boot,drivers,,nvbus.drv\n"
                  "[DestinationDirs]\nRen=11\n",reason);
    assert(!e && ndp_setup_count(m)==3);
    for(unsigned i=0;i<3;i++) { struct ndp_setup_view v;assert(ndp_setup_at(m,i,&v) && (v.flags&NDP_DEST_CLASS_INSTALL)); }
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nUpdateInis=Ini\n[Ini]\nx\n",reason);
    assert(e==-EINVAL && !strcmp(reason,"Malformed UpdateInis entry."));
    /* A directive the class installation does not apply is refused by name. */
    e=parse_bus(p,"Class=Bus\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nUpdateCfgSys=Cfg\n[Cfg]\nx\n",reason);
    assert(e==-EINVAL && strstr(reason,"UpdateCfgSys"));
    /* A System-class INF without ClassGuid records System's GUID; without ClassInstall32 it installs no class. */
    assert(!parse_bus(p,"Class=System\n",reason) && !strcmp(m->class_name,"System") &&
           !strcmp(m->class_guid,"{4D36E97D-E325-11CE-BFC1-08002BE10318}") && !class_effect_count(m));
    /* A vendor class without a GUID, a malformed GUID, a class name over MAX_CLASS_NAME_LEN: refused. */
    assert(parse_bus(p,"Class=Bus\n\n[ClassInstall32]\nAddreg=R\n[R]\nHKR,,,,x\n",reason)==-EINVAL);
    assert(parse_bus(p,"Class=Bus\nClassGuid={1a3e09be-1e45-494b-9174-d7385b45bbf}\n\n[ClassInstall32]\nAddreg=R\n[R]\nHKR,,,,x\n",reason)==-EINVAL &&
           strstr(reason,"class"));
    assert(parse_bus(p,"Class=ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456\nClassGuid=" CHILD_GUID "\n\n[ClassInstall32]\nAddreg=R\n[R]\nHKR,,,,x\n",reason)==-EINVAL);
    /* The child's Net INF records Net; a Net INF naming another class GUID is no Net package. */
    const char child_hw[]=CHILD_GUID "\\NVNET_DEV00DF\0";
    const char *xp="\"NVIDIA nForce Networking Controller\"=NVENET_XP.NDI,{1A3E09BE-1E45-494B-9174-D7385B45BBF5}\\NVNET_DEV00DF\n";
    assert(!parse_child(p,"Net",xp,child_hw,NULL,reason) && !strcmp(m->class_name,"Net") && !strcmp(m->class_guid,NDP_NET_CLASS_GUID) &&
           !class_effect_count(m));
    char *at=strstr(input,"{4D36E972");assert(at);memcpy(at,"{4D36E97D",9);   /* System's GUID */
    assert(dp_parse_child_media(p,"model.inf",&nforce,child_hw,NULL,2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL);
    printf("PASS fx-ndis round 27 setup class and class installation: the INF's class recorded (vendor class, System, Net), "
           "ClassInstall32 as Class plus AddReg/DelReg on the class key, decorated sections first, deletions first, "
           "unsupported directives refused, invalid classes refused, staged reverification, v10-only effect flag; round 28 "
           "BitReg on the class key after the additions, CopyFiles/DelFiles flagged as the class's; round 30 RenFiles/UpdateInis/UpdateIniFields flagged as the class's\n");
}
/* fx-ndis round 32: a bus driver's INF matched on a child row is the bus
 * package of that devnode (agent C's devnode tree): NDP_KIND_BUS with the
 * devnode's ID, its folder suffixed by the ID's hash, reverified against
 * that ID; its class installation as a function bus's; another class on a
 * child row is still refused. */
static int parse_child_bus(struct dp_plan *p,const char *klass,const char *extra,const char *hardware,char reason[160])
{
    assert(snprintf(input,sizeof(input),
        "[Version]\nSignature=\"$WINDOWS NT$\"\n%s"
        "Provider=Model\nDriverVer=05/17/2004,1.0\n"
        "[DestinationDirs]\nDefaultDestDir=12\n[SourceDisksNames]\n1=Disk,,,\n[SourceDisksFiles]\ncbus.sys=1\n"
        "[Manufacturer]\nModel=Standard\n"
        "[Standard]\n\"Model Child Bus\"=cbus_Device," CHILD_GUID "\\NVBUS_DEV\n"
        "[cbus_Device.NT]\nCopyFiles=Drivers_Dir\n[Drivers_Dir]\ncbus.sys\n"
        "[cbus_Device.NT.Services]\nAddService=cbus,0x00000002,cbus_Service_Inst\n"
        "[cbus_Service_Inst]\nDisplayName=\"Model Child Bus\"\nServiceType=1\nStartType=3\nErrorControl=1\n"
        "ServiceBinary=%%12%%\\cbus.sys\n%s",klass,extra)<(int)sizeof(input));checks++;
    return dp_parse_child_media(p,"model.inf",&nforce,hardware,NULL,2,0x0409u,NULL,0,fetch,NULL,reason);
}
static void round32_child_bus(struct dp_plan *p)
{
    char reason[160];const struct ndp_manifest *m=&p->manifest;
    const char hw[]=CHILD_GUID "\\NVBUS_DEV\0";
    int e=parse_child_bus(p,"Class=System\nClassGuid={4D36E97D-E325-11CE-BFC1-08002BE10318}\n","",hw,reason);
    if(e) fprintf(stderr,"child bus parse: %d %s\n",e,reason);
    assert(!e && m->tail.kind==NDP_KIND_BUS && ndp_child_bus(m->tail.kind,m->hardware_id) &&
           !strcmp(m->hardware_id,CHILD_GUID "\\NVBUS_DEV") && !strcmp(m->service,"cbus") &&
           !strcmp(m->class_name,"System") && !memcmp(&m->device,&nforce,sizeof(nforce)));
    /* The folder: the function's form plus the devnode ID's FNV-1a hash (upper case). */
    uint32_t hash=2166136261u;
    for(const char *c=m->hardware_id;*c;c++) { unsigned char x=(unsigned char)*c;if(x>='a' && x<='z') x=(unsigned char)(x-32);hash=(hash^x)*16777619u; }
    char expected[64];snprintf(expected,sizeof(expected),"model-00-0a-0-%08x",hash);
    assert(!strcmp(m->package,expected));
    /* Staged verification reparses it on its devnode ID; another ID is a mismatch. */
    stage(&p->manifest);assert(!dp_verify_staged(m,staged_read,&p->manifest,reason));
    struct ndp_manifest *copy=malloc(m->size);assert(copy);memcpy(copy,m,m->size);
    strcpy(copy->hardware_id,CHILD_GUID "\\OTHERBUS");ndp_seal(copy);
    assert(ndp_manifest_valid(copy) && dp_verify_staged(copy,staged_read,copy,reason));free(copy);checks++;
    /* The same INF on the function (no child IDs) matches no PCI ID. */
    assert(dp_parse_media(p,"model.inf",&nforce,2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL);
    /* A vendor class with its ClassInstall32 too; another class without one is refused on a child row. */
    assert(!parse_child_bus(p,"Class=\"Model Bus\"\nClassGuid=" CHILD_GUID "\n","[ClassInstall32]\nAddreg=ClassReg\n[ClassReg]\nHKR,,,,\"Model Bus\"\n",
                            hw,reason) && m->tail.kind==NDP_KIND_BUS && class_effect_count(m));
    assert(parse_child_bus(p,"Class=Display\nClassGuid={4D36E968-E325-11CE-BFC1-08002BE10318}\n","",hw,reason)==-EINVAL);
    printf("PASS fx-ndis round 32 bus package on a devnode: a System-class or vendor-class bus INF matched on a child row as "
           "NDP_KIND_BUS with the devnode ID, its folder hashed by that ID, staged reverification, other classes refused\n");
}
int main(int argc,char **argv)
{
    struct dp_plan *p=malloc(sizeof(*p));assert(p);char reason[160];
    if(argc>2 && !strcmp(argv[1],"--win98se")) { win98_folder=argv[2];win98se(p);free(p);return 0; }
    if(argc>1) { pack_folder=argv[1];pack(p);free(p);puts("PASS fx-ndis round 26 pack bus packages (nvnetbus.inf, nvenetfd.inf); round 30 ANSP2KXP.INF iANSProtocol, ANSM2KXP.INF iANSMiniport");return 0; }
    round27(p);
    round30_components(p);
    round32_components(p);
    round32_child_bus(p);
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
    /* A child package names a child ID, never a PCI one; a child record is not a protocol (kind 3). */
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
    /* Round 32: a System-class INF on a child row is that devnode's bus
     * package (round32_child_bus); this one names Net's class GUID. */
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
