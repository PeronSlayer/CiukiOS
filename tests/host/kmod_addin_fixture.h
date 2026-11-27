/* Fake loader boundary; production addin.c and the real family binding run
 * against it. The separate built-module gate validates actual ELF/schema/
 * manifest bytes with the real loader. GPL-2.0-only */
#include <ciuki/kmod.h>
extern const struct ckm_module_info ckm_module;
static const struct kmod_manifest_header addin_header={.module_count=1,.provider_count=1,.device_count=2};
static const struct kmod_manifest_module addin_module={.class_id=CKM_ADDIN,.provider_count=1,.device_count=2};
static const struct kmod_manifest_provider addin_provider={.id="voodoo",.class_id=CKM_ADDIN};
static const struct kmod_manifest_device addin_devices[]={
    {.kind=CKM_META_PCI,.provider=0,.vendor=0x121a,.device=1,.subvendor=CKM_ANY16,.subdevice=CKM_ANY16},
    {.kind=CKM_META_PCI,.provider=0,.vendor=0x121a,.device=2,.subvendor=CKM_ANY16,.subdevice=CKM_ANY16},
};
static const struct kmod_manifest addin_manifest={.header=&addin_header,.modules=&addin_module,
    .providers=&addin_provider,.devices=addin_devices};
static const struct kmod_class_ops *addin_class;
static bool module_live, admission=true, fenced;
static uint32_t last_context;
static unsigned module_loads, module_exits, module_entries, module_calls, module_leaves;
static uint32_t module_generation;
static struct kmod_binding current_binding;
const struct kmod_manifest *kmod_manifest(void) { return &addin_manifest; }
void kmod_class_register(unsigned cls,const struct kmod_class_ops *ops)
{ CHECK(cls==CKM_ADDIN); addin_class=ops; }
int kmod_bind(uint32_t p,const struct kmod_device *d,uint32_t ctx,struct kmod_binding *out,
              const void **ops,struct kmod_error *err)
{
    (void)err;CHECK(p==0 && d->kind==KMOD_DEVICE_PCI && (ctx==KMOD_CONTEXT_DRIVERS_INIT || ctx==KMOD_CONTEXT_WORKER));
    last_context=ctx;
    if (!admission) return -EPERM;
    CHECK(!module_live && ckm_module.provider_count==1 && ckm_module.providers[0].class==CKM_ADDIN);
    CHECK(!ckm_module.init());module_live=true;module_loads++;fenced=false;
    current_binding=(struct kmod_binding){0,++module_generation};*out=current_binding;
    *ops=ckm_module.providers[0].ops;
    const char *field=NULL;CHECK(!addin_class->verify(p,*ops,d,&field));
    return 0;
}
void kmod_binding_commit(struct kmod_binding b) { CHECK(b.generation==current_binding.generation); }
void kmod_binding_activated(struct kmod_binding b) { CHECK(b.generation==current_binding.generation); }
void kmod_binding_reject(struct kmod_binding b,const char *why)
{ CHECK(b.generation==current_binding.generation && why); ckm_module.exit();module_live=false;module_exits++; }
bool kmod_enter(struct kmod_binding b)
{
    if (!module_live || fenced || b.generation!=current_binding.generation) return false;
    module_entries++;module_calls++;return true;
}
void kmod_leave(struct kmod_binding b)
{ CHECK(b.generation==current_binding.generation && module_entries);module_entries--;module_leaves++; }
static int unload_addin(void)
{
    const char *why=NULL;
    if (addin_class->query(current_binding,&why)) return -EBUSY;
    if (module_entries) return -EBUSY;
    fenced=true;
    if (addin_class->fence(current_binding,&why)==KMOD_FENCE_REFUSED) {fenced=false;return -EBUSY;}
    int r=addin_class->stop(current_binding,&why);
    if (r) return r;
    addin_class->clear(current_binding);
    CHECK(!addin_class->slot_references(1,UINT32_MAX));
    ckm_module.exit();module_live=false;module_exits++;return 0;
}
