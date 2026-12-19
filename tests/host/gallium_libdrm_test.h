/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2: the seam between the two halves of the libdrm
 * personality's end-to-end host test (gallium_libdrm_test.c, the user
 * process; gallium_libdrm_kernel.c, the kernel). */
#ifndef GALLIUM_LIBDRM_TEST_H
#define GALLIUM_LIBDRM_TEST_H
#include <stdint.h>
struct ciuki_w32_render3d_args;
void kernel_up(void);
/* The next layouts report this family and card heap size. */
void kernel_layout(uint32_t driver, uint32_t heap_bytes);
unsigned kernel_files_open(void);
unsigned kernel_objects(void);
unsigned kernel_controls(void);
int kernel_client_open(void);
unsigned kernel_render_clients(void);   /* fx-drmrender */
void kernel_revoke(void);
void kernel_reap(void);
/* The W32_RENDER3D system call: the cm_exchange of sdk/mesa/device.c. */
int kernel_transport(void *opaque, struct ciuki_w32_render3d_args *a, void *data);
void kernel_down(void);
/* User half (gallium_libdrm_device.c): sdk/mesa/device.c on the lease the
 * test opens (token 4, generation 7, 640x480, 32-bit colour, 24-bit depth). */
struct cm_device;
struct cm_display;
struct cm_device *t_device_open(int probe);
uint32_t t_device_driver(const struct cm_device *);
/* The context's display (cm_device_context hands it to cm_create). */
const struct cm_display *t_device_context(struct cm_device *, int double_buffer, unsigned alpha, unsigned stencil);
void t_device_close(struct cm_device *);
/* fx-gpuhist round 24: cm_device_window_present (the module's cm_driver
 * flag) and cm_device_present_window (opengl32's windowed swap). */
int t_device_window_present(const struct cm_device *);
int t_device_present_window(struct cm_device *, unsigned plane);
#endif
