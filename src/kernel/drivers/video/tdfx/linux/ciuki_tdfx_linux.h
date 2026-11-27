/* SPDX-License-Identifier: MIT
 * Private Linux service header for the unmodified Linux tdfx DRM module
 * (third_party/linux-dri1-drm/tdfx/tdfx_drv.c, Linux v6.2, the last release
 * that shipped drivers/gpu/drm/tdfx; removed in v6.3). The module is a
 * DRIVER_LEGACY registration without ioctls of its own: its driver record
 * (name, description, date, version 1.0.0) and its PCI id table are what
 * it contributes. drm_legacy_pci_init records them for the CiukiOS DRM glue;
 * the file operations are never called (CiukiOS has no Linux fd, mmap or
 * DRM lock). Seen only by mesa_linux.c, never by CiukiOS drm/drm.h users. */
#ifndef CIUKI_TDFX_LINUX_H
#define CIUKI_TDFX_LINUX_H
#include <stdint.h>
#include <stddef.h>
#define __init
#define __exit
#define THIS_MODULE ((void *)0)
#define MODULE_AUTHOR(x) extern const char tdfx_linux_module_author[]
#define MODULE_DESCRIPTION(x) extern const char tdfx_linux_module_description[]
#define MODULE_LICENSE(x) extern const char tdfx_linux_module_license[]
/* module_init/module_exit become the module's two entry points for the
 * glue (mesa_linux.c); the extern declaration takes the source's ';'. */
#define module_init(fn) int tdfx_linux_module_init(void) { return fn(); } extern int tdfx_linux_module_init_done
#define module_exit(fn) void tdfx_linux_module_exit(void) { fn(); } extern int tdfx_linux_module_exit_done
int tdfx_linux_module_init(void);
void tdfx_linux_module_exit(void);
#define PCI_ANY_ID (~0u)
#define DRIVER_LEGACY (1u << 31)
struct pci_device_id {
    uint32_t vendor, device, subvendor, subdevice, class, class_mask;
    unsigned long driver_data;
};
struct file;
struct inode;
struct vm_area_struct;
struct poll_table_struct;
struct file_operations {
    void *owner;
    int (*open)(struct inode *, struct file *);
    int (*release)(struct inode *, struct file *);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    unsigned int (*poll)(struct file *, struct poll_table_struct *);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    long long (*llseek)(struct file *, long long, int);
};
struct drm_driver {
    uint32_t driver_features;
    const struct file_operations *fops;
    const char *name, *desc, *date;
    int major, minor, patchlevel;
};
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
};
/* Never reached: the module's fops are a Linux character device. */
static inline int drm_open(struct inode *i, struct file *f) { (void)i; (void)f; return -19; }
static inline int drm_release(struct inode *i, struct file *f) { (void)i; (void)f; return -19; }
static inline long drm_ioctl(struct file *f, unsigned int c, unsigned long a) { (void)f; (void)c; (void)a; return -19; }
static inline int drm_legacy_mmap(struct file *f, struct vm_area_struct *v) { (void)f; (void)v; return -19; }
static inline unsigned int drm_poll(struct file *f, struct poll_table_struct *w) { (void)f; (void)w; return 0; }
static inline long drm_compat_ioctl(struct file *f, unsigned int c, unsigned long a) { (void)f; (void)c; (void)a; return -19; }
static inline long long noop_llseek(struct file *f, long long o, int w) { (void)f; (void)w; return o; }
int drm_legacy_pci_init(const struct drm_driver *, struct pci_driver *);
void drm_legacy_pci_exit(const struct drm_driver *, struct pci_driver *);
#endif
