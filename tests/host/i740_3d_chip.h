/* SPDX-License-Identifier: MIT
 * CiukiOS host fixture (fx-i740 round 3): see i740_3d_chip.c. */
#ifndef CIUKI_I740_3D_CHIP_H
#define CIUKI_I740_3D_CHIP_H
#include <stdint.h>
#include "../../src/kernel/drivers/video/i740/i740_3d_verify.h"
void i740_chip3d_bind(const struct i740_3d_binding *, uint8_t *local, const uint8_t *texture);
int i740_chip3d_run(const uint32_t *words, unsigned dwords);
unsigned i740_chip3d_violations(void);
unsigned i740_chip3d_pixels(void);
void i740_chip3d_screen(uint32_t offset, uint32_t pitch, uint32_t width, uint32_t height);   /* fx-i740win */
unsigned i740_chip3d_screen_writes(void);
#endif
