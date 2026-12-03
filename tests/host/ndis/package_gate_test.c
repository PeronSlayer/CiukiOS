#include <ciuki/desktop.h>
#include "ndp_views.h"
#include <ciuki/kheap_limits.h>
/* Real package admission with synthetic VFS/PCI/qualification services.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ciuki/storage.h>
#include <ciuki/net.h>
#include <ciuki/sha256.h>
#include "src/kernel/ndis/package.h"
#include "src/kernel/ndis/pccard.h"
#include "src/kernel/ndis/isa_kernel.h"
#include "src/kernel/ndis/reg_effects.h"
static int profile_enabled=1; static const char *profile_driver;
bool system_device_allowed(uint32_t id,const char *driver)
{ assert(id==0x10018 || id==CIUKI_ISA_DEVICE_BASE+NDIS_ISA_DEVICES); return profile_enabled && (!profile_driver || !driver || !strcmp(profile_driver,driver)); }
static struct storage storage;
/* fx-ndis round 15: the package's v9 record (rebuilt by rebuild()) and
 * what the store serves: a v9 record's bytes and registry region, or a v7
 * file image and its in-place registry records (serve_legacy). */
static struct ndp_manifest header,*manifest;
static const void *served_image;static size_t served_bytes;
static const void *served_registry;static size_t served_registry_bytes;
static void serve(const struct ndp_manifest *m)
{ served_image=m;served_bytes=m->size;served_registry=ndp_registry_tail(m);served_registry_bytes=ndp_registry_bytes(m); }
static void serve_legacy(const struct ndp_manifest_v7 *l)
{ served_image=l;served_bytes=l->size;served_registry=l->parameters;served_registry_bytes=l->parameter_count*sizeof(struct ndp_parameter); }
/* fx-ndis round 15: an empty v3 ledger (header and seal). */
static _Alignas(8) uint8_t ownership_record[NDP_REG_LEDGER_EMPTY];
#define ownership (*(struct ndp_reg_ledger *)ownership_record)
static int missing_ownership,tamper_ownership;
static struct pci_func pci={.bus=0,.dev=3,.fn=0,.vendor=0x1234,.device=0x5678,.sub_vendor=0x1111,.sub_device=0x2222,.revision=7,.class_code=2};
static struct netif native;
static uint8_t approved_hash[32],approved_seal[32];
static int native_owned,fail_read,extra_manifest,allocations,tables,opens,tamper_file,tamper_registry;
static bool native_match;
static bool catalog_locked,catalog_pending;
static bool catalog_has_lock;
static const char *catalog_names[3];
static unsigned catalog_count,catalog_at;
static bool catalog_find_fail,catalog_changes;
bool net_native_preferred(const struct pci_func *p) { assert(p==&pci);return native_match; }
static int allocation_fail_after=-1;
static const unsigned char binary[]="synthetic native binary",inf[]="synthetic INF";
struct handle { int live,file; size_t at; struct vfs_table *table; };
static struct handle handles[8];
void *(kmalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; void *p=malloc(n); if(p) allocations++; return p; }
void kfree(void *p) { assert(p && allocations); allocations--; free(p); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ assert(bytes && owner==MM_IO_REQUEST); if (!allocation_fail_after) return 0; if (allocation_fail_after>0) allocation_fail_after--; void *p=calloc(1,bytes); if (p) allocations++; return p; }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ assert(bytes && owner==MM_IO_REQUEST); kfree(p); }
struct storage *storage_get(void) { return &storage; }
unsigned pci_count(void) { return 1; }
const struct pci_func *pci_get(unsigned i) { return i?NULL:&pci; }
unsigned net_count(void) { return native_owned?1:0; }
struct netif *net_get(unsigned i) { return i?NULL:&native; }
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive)
{ assert(v==&storage.vfs && drive==2); tables++; t->vfs=v; return 0; }
void vfs_table_destroy(struct vfs_table *t)
{
    assert(t->vfs==&storage.vfs && tables);tables--;
    for(unsigned i=0;i<8;i++) if(handles[i].live && handles[i].table==t) {
        handles[i].live=0;opens--;
    }
}
int vfs_find_first(struct vfs_table *t,const char *pattern,uint8_t mask,struct vfs_find *f,struct fat_entry *out)
{
    (void)f;assert(t->vfs==&storage.vfs && pattern && (mask&FAT_ATTR_DIR));catalog_at=0;
    if(!catalog_count) return -FS_ENOENT;
    memset(out,0,sizeof(*out));out->attr=FAT_ATTR_DIR;strcpy(out->name,catalog_names[0]);return 0;
}
int vfs_find_next(struct vfs_table *t,struct vfs_find *f,struct fat_entry *out)
{
    (void)f;assert(t->vfs==&storage.vfs);
    if(catalog_find_fail) return -FS_EIO;
    if(++catalog_at>=catalog_count) { if(catalog_changes) catalog_pending=true;return -FS_ENOENT; }
    memset(out,0,sizeof(*out));out->attr=FAT_ATTR_DIR;strcpy(out->name,catalog_names[catalog_at]);return 0;
}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{
    assert(t->vfs==&storage.vfs && flags==VFS_READ && share==VFS_DENY_WRITE && !attr);
    /* fx-folderids: the package folder is named by the DRIVERS folder ID ("C:/System/Drivers/<package>"
     * on a layout-0 volume); FAT folds case and takes either separator. */
    const char *prefix="C:/System/Drivers/synthetic-00-03-0/";
    char folded[160]; size_t pn=strlen(prefix);
    if(strlen(path)>=sizeof(folded)) return -1;
    for(size_t i=0;i<=strlen(path);i++) folded[i]=path[i]=='\\' ? '/' : path[i];
    if(!strcasecmp(folded,"C:/System/Drivers/_ndp.lock")) {
        if(catalog_locked) return -FS_EACCES;
        if(!catalog_has_lock) return -FS_ENOENT;
        for(int i=0;i<8;i++) if(!handles[i].live) { handles[i]=(struct handle){1,4,0,t};opens++;return i; }
        assert(0);
    }
    if(!strcasecmp(folded,"C:/System/Drivers/_ndp.transaction/begin.ndp")) return catalog_pending ? -FS_EACCES : -FS_ENOENT;
    if(strncasecmp(folded,prefix,pn)) return -FS_ENOENT;
    const char *name=folded+pn; int file=!strcmp(name,"manifest.ndp")?0:!strcmp(name,"mini.sys")?1:!strcmp(name,"registry.ndp")?2:!strcmp(name,"synthetic.inf")?3:!strcmp(name,"ownership.ndp")?5:-1;
    if(file<0) return -FS_ENOENT;
    if(file==5 && missing_ownership) return -FS_ENOENT;
    for(int i=0;i<8;i++) if(!handles[i].live) { handles[i]=(struct handle){1,file,0,t}; opens++; return i; }
    assert(0); return -1;
}
int vfs_close(struct vfs_table *t,int fd)
{ (void)t; assert(fd>=0 && fd<8 && handles[fd].live); handles[fd].live=0; opens--; return 0; }
int vfs_seek(struct vfs_table *t,int fd,int64_t offset,enum vfs_whence whence,uint64_t *position)
{ (void)t; assert(handles[fd].live && whence==VFS_SEEK_SET && offset>=0); handles[fd].at=(size_t)offset; *position=(uint64_t)offset; return 0; }
int vfs_read(struct vfs_table *t,int fd,void *out,size_t cap,size_t *got)
{
    (void)t; assert(handles[fd].live); if(fail_read) return -1;
    struct handle *h=&handles[fd]; const void *data; size_t n;
    switch(h->file) {
    case 0: data=served_image; n=served_bytes; if(extra_manifest && h->at==n) { *(unsigned char *)out=1; *got=1; return 0; } break;
    case 1: data=binary; n=sizeof(binary); break;
    case 2: data=served_registry; n=served_registry_bytes; break;
    case 5: data=ownership_record;n=sizeof(ownership_record);break;
    default: data=inf; n=sizeof(inf); break;
    }
    *got=h->at>=n?0:n-h->at; if(*got>cap) *got=cap;
    if(*got) {
        memcpy(out,(const unsigned char *)data+h->at,*got);
        if((tamper_file && h->file==3) || (tamper_registry && h->file==2) || (tamper_ownership && h->file==5)) *(uint8_t *)out^=1;
    }
    h->at+=*got; return 0;
}
static const char *path="/System/drivers/synthetic-00-03-0/mini.sys";
static int admit(const struct pci_func *p,const uint8_t *seal)
{ int r=ndis_package_admit(path,approved_hash,p,seal); assert(!opens && !tables && !allocations); return r; }
static void round34_catalog_order(void)
{
    static struct ndp_manifest other;
    strcpy(other.package,"bus-package");
    catalog_names[0]=manifest->package;catalog_names[1]=other.package;catalog_count=2;
    assert(ndis_package_compare_order(manifest,&other)==-1 && !opens && !tables && !allocations);
    assert(ndis_package_compare_order(&other,manifest)==1 && !opens && !tables && !allocations);
    catalog_names[0]=other.package;catalog_names[1]=manifest->package;
    assert(ndis_package_compare_order(manifest,&other)==1);
    catalog_count=1;assert(!ndis_package_compare_order(manifest,&other)); /* both candidates must still exist */
    catalog_count=2;catalog_find_fail=true;assert(!ndis_package_compare_order(manifest,&other));catalog_find_fail=false;
    catalog_locked=true;assert(!ndis_package_compare_order(manifest,&other));catalog_locked=false;
    allocation_fail_after=0;assert(!ndis_package_compare_order(manifest,&other));allocation_fail_after=-1;
    catalog_names[0]=manifest->package;catalog_count=1;catalog_changes=true;
    assert(!ndis_package_compare_order(manifest,&other));catalog_changes=false;catalog_pending=false;
    assert(!opens && !tables && !allocations);catalog_count=0;
    puts("PASS round 34 INF enumeration ties: either class first; absent, changing, locked and unreadable catalogues refuse");
}
/* manifest: the header with the value Value=<value> and, with effect,
 * one declared global effect; sealed, served, ownership not bound. */
static void rebuild(const char *value,int effect)
{
    struct ndp_build b={0};
    assert(!ndp_build_put(&b,0,"adapter/","Value",NDP_STRING,(const uint8_t *)value,4));
    if(effect) {
        struct ndp_effect_view e={NDP_HKLM,NDP_REG_SET,0,1,"synthetic.inf","Global",
                                  {"Software\\Synthetic","Value",NDP_STRING,4,(const uint8_t *)"one"}};
        assert(!ndp_build_effect(&b,&e));
    }
    struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,&header,&m));ndp_build_free(&b);
    ndp_seal(m);assert(ndp_manifest_valid(m));free(manifest);manifest=m;serve(m);
}
/* Round 34: this fixture's inventory contains PCI only. */
static struct ndis_pccard pc_card;
static unsigned pc_cards;
static bool pc_owned=true;
unsigned ndis_pccard_count(void) { return pc_cards; }
struct ndis_pccard *ndis_pccard_get(unsigned i) { return i<pc_cards?&pc_card:NULL; }
bool pcc_owned(struct pcc_dev *d,uint32_t g) { return d==(struct pcc_dev *)&pc_card && g==51 && pc_owned; }
bool ndis_pccard_admit(unsigned i,const struct ndp_manifest *m)
{ return i<pc_cards && pc_card.present && !pc_card.retained && pcc_owned(pc_card.device,pc_card.generation) &&
    !memcmp(&pc_card.key,&m->device,sizeof(m->device)) && ndis_isa_id_rank(&pc_card.identity,m->hardware_id); }
unsigned ndis_isa_count(void) { return 0; }
const struct ndis_isa_device *ndis_isa_get(unsigned i) { (void)i;return NULL; }
int main(void)
{
    storage.ready=true; native.pci=pci;
    header.language=0x0409;ndp_set_net_class(&header);header.enabled=1; header.file_count=2; header.binary=0;
    header.device=(struct ndp_device){0,3,0,0x1234,0x5678,0x1111,0x2222,7};
    strcpy(header.package,"synthetic-00-03-0"); strcpy(header.inf,"synthetic.inf"); strcpy(header.service,"Synthetic");
    strcpy(header.files[0].name,"mini.sys"); header.files[0].bytes=sizeof(binary); sha256(binary,sizeof(binary),header.files[0].hash);
    strcpy(header.files[1].name,"synthetic.inf"); header.files[1].bytes=sizeof(inf); sha256(inf,sizeof(inf),header.files[1].hash);
    strcpy(header.hardware_id,"PCI\\VEN_1234&DEV_5678");
    rebuild("one",0); memcpy(approved_hash,manifest->files[0].hash,32); memcpy(approved_seal,manifest->seal,32);
    round34_catalog_order();
    assert(admit(NULL,NULL)); assert(admit(&pci,approved_seal));
    catalog_locked=true;assert(!admit(&pci,approved_seal));catalog_locked=false;
    catalog_pending=true;assert(!admit(&pci,approved_seal));catalog_pending=false;
    assert(admit(&pci,approved_seal));
    catalog_has_lock=true;assert(admit(&pci,approved_seal));
    catalog_pending=true;assert(!admit(&pci,approved_seal));catalog_pending=false;
    catalog_has_lock=false;
    allocation_fail_after=0; assert(!admit(NULL,NULL));
    allocation_fail_after=1; assert(!admit(NULL,NULL));
    allocation_fail_after=-1; assert(admit(NULL,NULL));
    profile_enabled=0; assert(!admit(NULL,NULL) && !admit(&pci,approved_seal)); profile_enabled=1;
    profile_driver="Other"; assert(!admit(NULL,NULL) && !admit(&pci,approved_seal));
    profile_driver="Synthetic"; assert(admit(NULL,NULL) && admit(&pci,approved_seal)); profile_driver=NULL;
    puts("PASS G30B NDIS package gate: disabled and wrong-service profiles refused before loading/binding");
    native_owned=1; assert(!admit(NULL,NULL)); assert(!admit(&pci,approved_seal)); native_owned=0;
    native_owned=1;native.isa=true;assert(admit(NULL,NULL) && admit(&pci,approved_seal));native.isa=false;native_owned=0;
    native_owned=1;native.vacant=true;
    for(unsigned k=0;k<3;k++) native.claims[k]=-1;
    assert(admit(NULL,NULL) && admit(&pci,approved_seal));
    native.running=true;assert(!admit(NULL,NULL));native.running=false;
    native.quarantined=true;assert(!admit(NULL,NULL));native.quarantined=false;
    native.servicing=true;assert(!admit(NULL,NULL));native.servicing=false;
    native.claims[1]=0;assert(!admit(NULL,NULL));native.claims[1]=-1;
    native_match=true;assert(!admit(NULL,NULL));native_match=false;
    native_owned=0;native.vacant=false;
    native_match=true;assert(!admit(NULL,NULL) && !admit(&pci,approved_seal));native_match=false;
    fail_read=1; assert(!admit(NULL,NULL)); fail_read=0;
    extra_manifest=1; assert(!admit(NULL,NULL)); extra_manifest=0;
    tamper_file=1; assert(!admit(NULL,NULL)); tamper_file=0;
    tamper_registry=1; assert(!admit(NULL,NULL)); tamper_registry=0;
    pci.revision++; assert(!admit(NULL,NULL)); pci.revision--;
    pci.sub_vendor++; assert(!admit(&pci,approved_seal)); pci.sub_vendor--;
    pci.class_code=3; assert(!admit(NULL,NULL)); pci.class_code=2;
    manifest->enabled=0; ndp_seal(manifest); assert(!admit(NULL,NULL)); manifest->enabled=1; ndp_seal(manifest);
    rebuild("xne",0); assert(admit(NULL,NULL)); assert(!admit(&pci,approved_seal)); rebuild("one",0);
    assert(!memcmp(manifest->seal,approved_seal,32));
    manifest->files[1].hash[0]^=1; ndp_seal(manifest); assert(!admit(NULL,NULL)); manifest->files[1].hash[0]^=1; ndp_seal(manifest);
    uint8_t wrong[32]={0}; assert(!admit(&pci,wrong));
    const char *paths[]={"/System/drivers/../mini.sys","/System/drivers/synthetic-00-03-0/sub/mini.sys","/media/mini.sys","/System/drivers/synthetic-00-03-0/other.sys"};
    for(unsigned i=0;i<sizeof(paths)/sizeof(*paths);i++) assert(!ndis_package_admit(paths[i],approved_hash,NULL,NULL));
    for(unsigned i=0;i<100;i++) assert(admit(NULL,NULL));
    /* An installed v7 package (no effects) is read, converted and admitted
     * at the same seal every reader computes. */
    {
        struct ndp_manifest_v7 *l=malloc(sizeof(*l));assert(l);
        ndp_test_legacy_image(l,manifest,7);serve_legacy(l);
        struct ndp_manifest *converted=ndp_test_legacy(manifest,7);assert(converted && converted->origin.version==7);
        assert(admit(NULL,NULL) && admit(&pci,converted->seal) && !admit(&pci,approved_seal));
        tamper_registry=1;assert(!admit(NULL,NULL));tamper_registry=0;
        l->parameters[0].data[1]='X';assert(!admit(NULL,NULL));                               /* its seal */
        serve(manifest);free(converted);free(l);
        puts("PASS installed v7 package converted at read: same seal for every reader, legacy registry.ndp bound by hash");
    }
    rebuild("one",1);assert(!admit(NULL,NULL)); /* unbound preview */
    ownership.version=NDP_REG_VERSION;ownership.size=NDP_REG_LEDGER_EMPTY;ownership.uid=1000;ownership.owner[0]=1;
    sha256(ownership_record,NDP_REG_LEDGER_EMPTY-32,ownership_record+NDP_REG_LEDGER_EMPTY-32);assert(ndp_reg_ledger_valid(&ownership));
    assert(!ndp_reg_bind(manifest,&ownership) && admit(NULL,NULL));serve(manifest);
    missing_ownership=1;assert(!admit(NULL,NULL));missing_ownership=0;
    tamper_ownership=1;assert(!admit(NULL,NULL));tamper_ownership=0;
    catalog_pending=true;assert(!admit(NULL,NULL));catalog_pending=false;
    catalog_locked=true;assert(!admit(NULL,NULL));catalog_locked=false;
    native_match=true;assert(!admit(NULL,NULL));native_match=false;
    assert(admit(NULL,NULL));
    puts("PASS bound NDIS effects: ledger required, exact ownership bytes, pending/live-writer/native priority refusal");
    /* fx-ndis round 14/15: the same package with a 300-byte value and more
     * values than the v7 record held is read at its own length and admitted
     * with its bound ledger. */
    {
        struct ndp_build b={0};assert(!ndp_build_load(&b,manifest));
        char text[300];memset(text,'v',299);text[299]=0;
        assert(!ndp_build_put(&b,b.count,"adapter/","Long",NDP_STRING,(const uint8_t *)text,300));
        for(unsigned i=0;i<200;i++) { char name[16];uint8_t v[4]={(uint8_t)i};snprintf(name,sizeof(name),"N%u",i);
                                      assert(!ndp_build_put(&b,b.count,"adapter/",name,NDP_DWORD,v,4)); }
        struct ndp_manifest *v8=NULL;assert(!ndp_build_finish(&b,manifest,&v8));ndp_build_free(&b);
        memset(v8->ownership_hash,0,32);v8->ownership_bytes=0;ndp_seal(v8);assert(ndp_manifest_valid(v8) && v8->version==NDP_VERSION);
        assert(!ndp_reg_bind(v8,&ownership));serve(v8);
        assert(admit(NULL,NULL) && admit(&pci,v8->seal) && !admit(&pci,approved_seal));
        tamper_registry=1;assert(!admit(NULL,NULL));tamper_registry=0;
        extra_manifest=1;assert(!admit(NULL,NULL));extra_manifest=0;
        allocation_fail_after=1;assert(!admit(NULL,NULL));allocation_fail_after=-1;
        serve(manifest);free(v8);
        puts("PASS NDP v9 gate: variable-length record read at its size, registry tail verified, ledger bound");
    }
    header.device=(struct ndp_device){.bus=NDP_DEVICE_NONPCI,.slot=NDIS_ISA_PCCARD,.sub_vendor=0xabcd,.sub_device=0x1234};
    strcpy(header.hardware_id,"PCMCIA\\MEGAHERTZ-CC10BT/2-0128-0103");
    pc_card=(struct ndis_pccard){.key=header.device,.present=true,.device=(struct pcc_dev *)&pc_card,.generation=51};
    strcpy(pc_card.identity.hardware_ids,header.hardware_id);pc_cards=1;
    rebuild("one",0);assert(admit(NULL,NULL));
    pc_owned=false;assert(!admit(NULL,NULL));pc_owned=true;
    pc_card.present=false;assert(!admit(NULL,NULL));pc_card.present=true;
    pc_card.retained=true;assert(!admit(NULL,NULL));pc_card.retained=false;
    pc_card.generation++;assert(!admit(NULL,NULL));pc_card.generation--;
    profile_enabled=0;assert(!admit(NULL,NULL));profile_enabled=1;assert(admit(NULL,NULL));
    assert(!opens && !tables && !allocations);free(manifest);
    puts("PASS installed NDIS gate: installed INF required before load/bind; no binary evidence oracle, exact present device and sealed parameters, all hashes, native owner precedence, bounded cleanup"); return 0;
}
