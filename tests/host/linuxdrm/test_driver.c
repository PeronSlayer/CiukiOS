/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2, host tests only: "ciukitest", a Linux 6.1 GEM driver
 * written against the upstream DRM API (struct drm_driver, drm_ioctl_desc,
 * DEFINE_DRM_GEM_FOPS, drm_gem_*, dma_fence/dma_resv, devm_drm_dev_alloc)
 * and compiled against the shared layer's headers exactly as a whole
 * module is. Its "GPU" signals each fence after the given number of wait
 * steps (ciuki_test_gpu_step, called from the host platform's step). */
#include <ciuki_linuxdrm.h>
#include <linux/iosys-map.h>
#include <linux/dma-fence.h>
#include <linux/dma-resv.h>
#include <drm/drm_drv.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_managed.h>
#include <drm/drm_vma_manager.h>
#include <drm/drm_auth.h>
#include "linuxdrm.h"
#include "ciukitest_drm.h"

struct ciukitest_bo { struct drm_gem_object base; u64 tag; u8 *mem; };
struct ciukitest_fence { struct dma_fence base; struct list_head node; u32 due; };
struct ciukitest_device { struct drm_device drm; int probed; };

static DEFINE_SPINLOCK(fence_lock);
static LIST_HEAD(pending);
static u64 fence_context;
static atomic64_t fence_seqno;
unsigned ciuki_test_objects, ciuki_test_postcloses, ciuki_test_fences_released;
unsigned ciuki_test_io_after;
int ciuki_test_io_outside(void) { return ldrm_io_fault("unframed_io_error"); }
int ciuki_test_io_fault(void *arg)
{
    struct drm_file *file = linuxdrm_drm_file(arg);
    mutex_lock(&file->minor->dev->struct_mutex);
    int ret = ldrm_io_fault("pci_config_read");
    ciuki_test_io_after++;
    mutex_unlock(&file->minor->dev->struct_mutex);
    return ret;
}

/* Check the actual DRM core's identity references across client switches. */
int ciuki_test_current_pid_is(void *arg)
{
    struct drm_file *f = linuxdrm_drm_file(arg);
    return f && f->pid == task_pid(current) && pid_nr(f->pid) == task_pid_nr(current) &&
        task_pid_nr(current) == task_tgid_nr(current) ? 0 : -EINVAL;
}
int ciuki_test_same_pid(void *arg)
{
    struct linuxdrm_file **files = arg;
    return linuxdrm_drm_file(files[0])->pid == linuxdrm_drm_file(files[1])->pid ? 0 : -EINVAL;
}

static void bo_free(struct drm_gem_object *obj)
{
    struct ciukitest_bo *bo = container_of(obj, struct ciukitest_bo, base);
    drm_gem_object_release(obj);
    kfree(bo->mem);
    kfree(bo);
    ciuki_test_objects--;
}

/* fx-gpuhist round 26: a kernel view of the object (a GEM .vmap as the drivers' TTM helper gives one): byte i of the
 * object is CIUKI_TEST_PATTERN(tag, i), tests/host/linuxdrm/ciukitest_drm.h. */
unsigned ciuki_test_vmaps, ciuki_test_vunmaps;
static int bo_vmap(struct drm_gem_object *obj, struct iosys_map *map)
{
    struct ciukitest_bo *bo = container_of(obj, struct ciukitest_bo, base);
    if (!bo->mem) {
        bo->mem = kzalloc(obj->size, GFP_KERNEL);
        if (!bo->mem) return -ENOMEM;
        for (size_t i = 0; i < obj->size; i++) bo->mem[i] = CIUKI_TEST_PATTERN(bo->tag, i);
    }
    iosys_map_set_vaddr(map, bo->mem);
    ciuki_test_vmaps++;
    return 0;
}
static void bo_vunmap(struct drm_gem_object *obj, struct iosys_map *map) { (void)obj; (void)map; ciuki_test_vunmaps++; }

static const struct drm_gem_object_funcs bo_funcs = { .free = bo_free, .vmap = bo_vmap, .vunmap = bo_vunmap };

static int create_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukitest_create *args = data;
    if (args->flags || !args->size || args->size > (64u << 20)) return -EINVAL;
    struct ciukitest_bo *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
    if (!bo) return -ENOMEM;
    bo->base.funcs = &bo_funcs;
    bo->tag = args->tag;
    drm_gem_private_object_init(dev, &bo->base, PAGE_ALIGN(args->size));
    ciuki_test_objects++;
    int ret = drm_gem_handle_create(file, &bo->base, &args->handle);
    drm_gem_object_put(&bo->base);      /* the handle keeps the object */
    return ret;
}

static int offset_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukitest_offset *args = data;
    struct drm_gem_object *obj = drm_gem_object_lookup(file, args->handle);
    if (!obj) return -ENOENT;
    int ret = drm_gem_create_mmap_offset(obj);
    if (!ret) args->offset = drm_vma_node_offset_addr(&obj->vma_node);
    drm_gem_object_put(obj);
    return ret;
}

static const char *fence_driver(struct dma_fence *f) { return "ciukitest"; }
static const char *fence_timeline(struct dma_fence *f) { return "gpu"; }
static void fence_release(struct dma_fence *f)
{
    ciuki_test_fences_released++;
    dma_fence_free(f);
}
static const struct dma_fence_ops fence_ops = {
    .get_driver_name = fence_driver,
    .get_timeline_name = fence_timeline,
    .release = fence_release,
};

/* One "GPU" step: every pending fence whose time has come is signalled. */
void ciuki_test_gpu_step(void)
{
    struct ciukitest_fence *f, *next;
    list_for_each_entry_safe(f, next, &pending, node) {
        if (f->due && --f->due) continue;
        list_del(&f->node);
        dma_fence_signal(&f->base);
        dma_fence_put(&f->base);       /* the pending list's reference */
    }
}

unsigned ciuki_test_fences_pending(void)
{
    unsigned n = 0;
    struct ciukitest_fence *f;
    list_for_each_entry(f, &pending, node) n++;
    return n;
}

static int fence_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukitest_fence *args = data;
    struct drm_gem_object *obj = drm_gem_object_lookup(file, args->handle);
    if (!obj) return -ENOENT;
    struct ciukitest_fence *f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) { drm_gem_object_put(obj); return -ENOMEM; }
    if (!fence_context) fence_context = dma_fence_context_alloc(1);
    dma_fence_init(&f->base, &fence_ops, &fence_lock, fence_context, atomic64_inc_return(&fence_seqno));
    f->due = args->steps;
    list_add_tail(&f->node, &pending);
    dma_resv_lock(obj->resv, NULL);
    int ret = dma_resv_reserve_fences(obj->resv, 1);
    if (!ret) dma_resv_add_fence(obj->resv, &f->base, DMA_RESV_USAGE_WRITE);
    dma_resv_unlock(obj->resv);
    args->seqno = f->base.seqno;
    drm_gem_object_put(obj);
    return ret;
}

static int wait_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukitest_wait *args = data;
    args->result = drm_gem_dma_resv_wait(file, args->handle, true, msecs_to_jiffies(args->timeout_ms));
    return args->result < 0 && args->result != -ETIME ? (int)args->result : 0;
}

/* An untimed wait (dma_fence_wait) on the object's fences. */
static int hang_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukitest_wait *args = data;
    struct drm_gem_object *obj = drm_gem_object_lookup(file, args->handle);
    if (!obj) return -ENOENT;
    long ret = dma_resv_wait_timeout(obj->resv, DMA_RESV_USAGE_WRITE, false, MAX_SCHEDULE_TIMEOUT);
    drm_gem_object_put(obj);
    return ret < 0 ? (int)ret : 0;
}

static int master_ioctl(struct drm_device *dev, void *data, struct drm_file *file) { return 0; }
static int auth_ioctl(struct drm_device *dev, void *data, struct drm_file *file) { return 0; }

static int bug_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    mutex_lock(&dev->struct_mutex);    /* released by the unwind */
    BUG();
    return 0;
}

static int copy_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukitest_copy *args = data;
    if (!args->bytes || args->bytes > 4096) return -EINVAL;
    u8 *buf = kmalloc(args->bytes, GFP_KERNEL);
    if (!buf) return -ENOMEM;
    int ret = 0;
    if (copy_from_user(buf, u64_to_user_ptr(args->src), args->bytes)) ret = -EFAULT;
    else {
        u32 sum = 0;
        for (u32 i = 0; i < args->bytes; i++) sum = sum * 31 + buf[i];
        for (u32 i = 0; i < args->bytes / 2; i++) swap(buf[i], buf[args->bytes - 1 - i]);
        args->sum = sum;
        if (copy_to_user(u64_to_user_ptr(args->dst), buf, args->bytes)) ret = -EFAULT;
    }
    kfree(buf);
    return ret;
}

static int info_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukitest_info *args = data;
    args->objects = ciuki_test_objects;
    args->fences_pending = ciuki_test_fences_pending();
    args->postcloses = ciuki_test_postcloses;
    args->is_master = drm_is_current_master(file);
    args->authenticated = file->authenticated;
    args->render = drm_is_render_client(file);
    return 0;
}

static const struct drm_ioctl_desc ciukitest_ioctls[] = {
    DRM_IOCTL_DEF_DRV(CIUKITEST_CREATE, create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKITEST_OFFSET, offset_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKITEST_FENCE, fence_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKITEST_WAIT, wait_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKITEST_MASTER, master_ioctl, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(CIUKITEST_AUTH, auth_ioctl, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(CIUKITEST_BUG, bug_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKITEST_COPY, copy_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKITEST_HANG, hang_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKITEST_INFO, info_ioctl, DRM_RENDER_ALLOW),
};

static void ciukitest_postclose(struct drm_device *dev, struct drm_file *file) { ciuki_test_postcloses++; }

DEFINE_DRM_GEM_FOPS(ciukitest_fops);

static const struct drm_driver ciukitest_driver = {
    .driver_features = DRIVER_GEM | DRIVER_RENDER,
    .postclose = ciukitest_postclose,
    .ioctls = ciukitest_ioctls,
    .num_ioctls = ARRAY_SIZE(ciukitest_ioctls),
    .fops = &ciukitest_fops,
    .name = "ciukitest",
    .desc = "CiukiOS shared DRM layer test driver",
    .date = "20261125",
    .major = 1,
    .minor = 2,
    .patchlevel = 3,
};

static const struct drm_driver ciukitest_legacy_driver = {
    .driver_features = DRIVER_LEGACY,
    .fops = &ciukitest_fops,
    .name = "ciukilegacy",
    .desc = "legacy",
    .date = "20261125",
};

/* A probe as a whole module's: devm_drm_dev_alloc on the parent, then
 * drm_dev_register; remove unregisters, devres frees the device. */
static int ciukitest_probe(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner)
{
    struct ciukitest_device *cdev = devm_drm_dev_alloc(linuxdrm_parent_device(ldev), &ciukitest_driver,
                                                       struct ciukitest_device, drm);
    if (IS_ERR(cdev)) return (int)PTR_ERR(cdev);
    cdev->probed = 1;
    return drm_dev_register(&cdev->drm, 0);
}

static void ciukitest_remove(struct linuxdrm_device *ldev)
{
    drm_dev_unregister(linuxdrm_drm_device(ldev));
}

const struct linuxdrm_module ciuki_test_module = {
    .name = "ciukitest", .family = 0x8002u, .driver = &ciukitest_driver,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE,
};
const struct linuxdrm_module ciuki_test_module_devm = {
    .name = "ciukitest-devm", .family = 0x8002u, .driver = &ciukitest_driver,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE, .probe = ciukitest_probe, .remove = ciukitest_remove,
};
const struct linuxdrm_module ciuki_test_module_ttm = {
    .name = "ciukitest-ttm", .family = 0x8002u, .driver = &ciukitest_driver,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_TTM | LINUXDRM_SVC_AGP | LINUXDRM_SVC_KMS,
};
const struct linuxdrm_module ciuki_test_module_legacy = {
    .name = "ciukilegacy", .family = 0x8002u, .driver = &ciukitest_legacy_driver, .services = 0,
};

/* fx-kmod review: shared-layer callback registries, independent of the
 * kernel's ktimer/kwork tables. No hardware or ILP32 execution required. */
#include "port.h"
static bool callback_seen;
static struct ldrm_callback *complete_on_step;
static struct work_struct *requeue_on_step;
static struct timer_list *rearm_on_step;
static void (*saved_step)(void *);
static bool seen_callback(uintptr_t fn)
{ uint32_t lo=(uint32_t)fn;return linuxdrm_layer_references(lo,lo+1)!=0; }
static void timer_cb(struct timer_list *t) {(void)t;callback_seen=seen_callback((uintptr_t)timer_cb);}
static void work_cb(struct work_struct *w) {(void)w;callback_seen=seen_callback((uintptr_t)work_cb);}
static void irq_cb(struct irq_work *w) {(void)w;callback_seen=seen_callback((uintptr_t)irq_cb);}
static void rcu_cb(struct rcu_head *r) {(void)r;callback_seen=seen_callback((uintptr_t)rcu_cb);}
static void kthread_cb(struct kthread_work *w) {(void)w;callback_seen=seen_callback((uintptr_t)kthread_cb);}
static unsigned long shrink_count(struct shrinker *s,struct shrink_control *sc)
{(void)s;(void)sc;callback_seen=seen_callback((uintptr_t)shrink_count);return 0;}
static unsigned long shrink_scan(struct shrinker *s,struct shrink_control *sc) {(void)s;(void)sc;return 0;}
static void device_release_cb(struct device *d) {(void)d;callback_seen=seen_callback((uintptr_t)device_release_cb);}
static void remove_cb(struct linuxdrm_device *d) {(void)d;}
static void complete_step(void *ctx)
{
    if(requeue_on_step) { ldrm_queue_work(system_wq,requeue_on_step);requeue_on_step=NULL; }
    if(rearm_on_step) { ldrm_mod_timer(rearm_on_step,ldrm_jiffies()+1);rearm_on_step=NULL; }
    if(complete_on_step) { ldrm_callback_end(complete_on_step);complete_on_step=NULL; }
    if(saved_step)saved_step(ctx);
}
#define CB_CHECK(c) do { if(!(c))return -__LINE__; } while(0)
static int callback_tests(void *arg)
{
    (void)arg;
    struct timer_list t;timer_setup(&t,timer_cb,0);mod_timer(&t,ldrm_jiffies()+1000);
    CB_CHECK(seen_callback((uintptr_t)timer_cb));del_timer_sync(&t);
    CB_CHECK(!seen_callback((uintptr_t)timer_cb));
    callback_seen=false;mod_timer(&t,ldrm_jiffies());ldrm_run_deferred();CB_CHECK(callback_seen);
    struct work_struct w;INIT_WORK(&w,work_cb);schedule_work(&w);
    CB_CHECK(seen_callback((uintptr_t)work_cb));cancel_work_sync(&w);CB_CHECK(!seen_callback((uintptr_t)work_cb));
    callback_seen=false;schedule_work(&w);flush_work(&w);CB_CHECK(callback_seen);
    struct delayed_work dw;INIT_DELAYED_WORK(&dw,work_cb);schedule_delayed_work(&dw,1000);
    CB_CHECK(seen_callback((uintptr_t)work_cb));cancel_delayed_work_sync(&dw);
    CB_CHECK(!seen_callback((uintptr_t)work_cb));
    struct irq_work iw;init_irq_work(&iw,irq_cb);callback_seen=false;
    struct spinlock lock;spin_lock_init(&lock);spin_lock(&lock);irq_work_queue(&iw);
    CB_CHECK(seen_callback((uintptr_t)irq_cb));spin_unlock(&lock);CB_CHECK(callback_seen);
    struct rcu_head r;call_rcu(&r,rcu_cb);CB_CHECK(seen_callback((uintptr_t)rcu_cb));
    callback_seen=false;synchronize_rcu();CB_CHECK(callback_seen && !seen_callback((uintptr_t)rcu_cb));
    struct kthread_worker *worker=kthread_create_worker(0,"scan-test");CB_CHECK(!IS_ERR(worker));
    struct kthread_work kw;kthread_init_work(&kw,kthread_cb);kthread_queue_work(worker,&kw);
    CB_CHECK(seen_callback((uintptr_t)kthread_cb));callback_seen=false;kthread_flush_worker(worker);
    CB_CHECK(callback_seen && !seen_callback((uintptr_t)kthread_cb));kthread_destroy_worker(worker);
    struct shrinker s={.count_objects=shrink_count,.scan_objects=shrink_scan};register_shrinker(&s,"scan-test");
    CB_CHECK(seen_callback((uintptr_t)shrink_count));callback_seen=false;linuxdrm_shrink(1);CB_CHECK(callback_seen);
    unregister_shrinker(&s);CB_CHECK(!seen_callback((uintptr_t)shrink_count));
    struct device d={.release=device_release_cb};device_initialize(&d);
    CB_CHECK(seen_callback((uintptr_t)device_release_cb));callback_seen=false;get_device(&d);put_device(&d);
    CB_CHECK(!callback_seen && seen_callback((uintptr_t)device_release_cb));put_device(&d);
    CB_CHECK(callback_seen && !seen_callback((uintptr_t)device_release_cb));
    const struct linuxdrm_module module={.remove=remove_cb};struct linuxdrm_device dev={.module=&module};
    if(!ldrm.native_devices.next) INIT_LIST_HEAD(&ldrm.native_devices);
    list_add_tail(&dev.retained_ciuki,&ldrm.native_devices);
    CB_CHECK(seen_callback((uintptr_t)remove_cb));
    list_del_init(&dev.retained_ciuki);
    CB_CHECK(!seen_callback((uintptr_t)remove_cb));
    /* Simulated callback completion at the platform wait step: sync cancel
     * must wait, then remove a callback's requeue. Shutdown blocks rearming
     * before waiting. No target callback is executed by this simulation. */
    const struct linuxdrm_platform *original=ldrm.platform;
    struct linuxdrm_platform platform=*original;saved_step=platform.step;platform.step=complete_step;ldrm.platform=&platform;
    struct ldrm_callback active;ldrm_callback_begin(&active,&w,(uintptr_t)work_cb);
    complete_on_step=&active;requeue_on_step=&w;cancel_work_sync(&w);
    CB_CHECK(!complete_on_step && !w.pending && !seen_callback((uintptr_t)work_cb));
    ldrm_callback_begin(&active,&t,(uintptr_t)timer_cb);complete_on_step=&active;rearm_on_step=&t;
    timer_shutdown_sync(&t);CB_CHECK(!complete_on_step && !t.pending && t.shutdown);
    ldrm.platform=original;
    CB_CHECK(!ldrm_callbacks_pending());
    return 0;
}
int ciuki_test_kmod_callbacks(void) {return linuxdrm_call(callback_tests,NULL);}
