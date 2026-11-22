/* fx-usbstick round 2 (I2): an observer of package D2's side of the card
 * reader interface (src/kernel/fs/mount.c). Linked with
 *   -Wl,--wrap=storage_removable_media_changed,--wrap=storage_add_removable_bounded
 * (tests/host/usb/storage_run.sh, ehci_run.sh): the driver's calls reach
 * these functions, which record them (count, capacity, generation, the
 * capacity of each call in order), run a test hook at each media-change
 * call (the device observed between the calls) and, unless a test forces
 * a result, forward to the real mount.c functions. The end-to-end test
 * (usb_e2e_test.c) links mount.c without this file.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/storage.h>
unsigned stub_media_changed_calls, stub_empty_letters;
uint64_t stub_media_changed_capacity;
uint32_t stub_media_changed_generation, stub_media_changed_lbs;
int stub_media_changed_force; /* nonzero: returned without calling mount.c */
/* The capacity of every call in order (the last 8), and a hook called at
 * the start of each call (a test observes the device between them). */
uint64_t stub_media_changed_log[8];
void (*stub_media_changed_hook)(struct blkdev *);
int __real_storage_add_removable_bounded(struct storage *, struct blkdev *,
                                         bool (*)(void *), void (*)(void *), void *);
int __real_storage_removable_media_changed(struct storage *, struct blkdev *,
                                           bool (*)(void *), void (*)(void *), void *);
int __wrap_storage_add_removable_bounded(struct storage *, struct blkdev *,
                                         bool (*)(void *), void (*)(void *), void *);
int __wrap_storage_removable_media_changed(struct storage *, struct blkdev *,
                                           bool (*)(void *), void (*)(void *), void *);
int __wrap_storage_add_removable_bounded(struct storage *s, struct blkdev *dev,
                                         bool (*cancel)(void *), void (*pause)(void *), void *ctx)
{
    if (dev && !dev->capacity) stub_empty_letters++;
    return __real_storage_add_removable_bounded(s,dev,cancel,pause,ctx);
}
int __wrap_storage_removable_media_changed(struct storage *s, struct blkdev *dev,
                                           bool (*cancel)(void *), void (*pause)(void *), void *ctx)
{
    if (stub_media_changed_hook) stub_media_changed_hook(dev);
    stub_media_changed_log[stub_media_changed_calls%8]=dev->capacity;
    stub_media_changed_calls++;
    stub_media_changed_capacity=dev->capacity;
    stub_media_changed_generation=dev->media_generation;
    stub_media_changed_lbs=dev->logical_block_size;
    if (stub_media_changed_force) return stub_media_changed_force;
    return __real_storage_removable_media_changed(s,dev,cancel,pause,ctx);
}
