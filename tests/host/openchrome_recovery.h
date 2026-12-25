/* Production fbdev and owner seams for the complete teardown composition.
 * SPDX-License-Identifier: MIT */
#ifndef CHROME_RECOVERY_H
#define CHROME_RECOVERY_H
#include <ciuki/fbdev.h>
#include <ciuki/display_batch.h>
struct uc3d_device;
struct uc_engine;
void chrome_recovery_init(const struct fb_device *,const struct accel_ops *,void (*)(const char *));
void chrome_recovery_begin(void);
void chrome_recovery_finish(void);
int chrome_recovery_enter(uint32_t);
void chrome_recovery_leave(void);
bool chrome_recovery_stop_task(void);
void chrome_recovery_foreign(bool);
void chrome_recovery_stop_probe(int (*)(void *),void *);
void chrome_recovery_quarantine(void);
void chrome_recovery_mode(void);
/* fx-recland: the presenter draws on the CPU (fbdev_cpu_ready, fbdev_fill). */
void chrome_recovery_cpu_present(void);
void chrome_owner_device(struct uc3d_device *,void *,int,gen_t);
/* openchrome_recovery_driver.c: the production unichrome/driver.c. */
struct pci_func;
struct uc_engine *chrome_driver_engine(void);
struct uc_engine *chrome_driver_activate(const struct fb_device *,const struct pci_func *,uint32_t);
void chrome_driver_exit(void);
bool chrome_driver_resident_live(void);
#endif
