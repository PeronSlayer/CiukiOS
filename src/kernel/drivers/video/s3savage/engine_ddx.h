/* Private resource-owner binding. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SAVAGE_ENGINE_DDX_H
#define CIUKI_SAVAGE_ENGINE_DDX_H
struct savage2d;
void savage2d_wait_point(void);
int savage_engine_ddx_start(struct savage2d *);
#endif
