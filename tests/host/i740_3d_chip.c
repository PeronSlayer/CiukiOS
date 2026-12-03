/* SPDX-License-Identifier: MIT
 * CiukiOS host fixture (fx-i740 round 3): the Intel740 3D chip model
 * (i740_3d_model.h) behind the register model's batch engine, in its own
 * translation unit (both models name their record struct i740_model). The
 * chip keeps its registers between batches, as the hardware does. */
#include "i740_3d_chip.h"
#include "i740_3d_model.h"

static struct i740_model chip;
static struct i740_3d_binding binding;

void i740_chip3d_bind(const struct i740_3d_binding *b, uint8_t *local, const uint8_t *texture)
{
    binding = *b;
    model_init(&chip, &binding, local, texture);
}
int i740_chip3d_run(const uint32_t *words, unsigned dwords) { return model_run(&chip, words, dwords); }
unsigned i740_chip3d_violations(void) { return chip.violations; }
unsigned i740_chip3d_pixels(void) { return chip.pixels; }
/* fx-i740win: the scanout a windowed session's present writes (i740_3d_model.h model_screen). */
void i740_chip3d_screen(uint32_t offset, uint32_t pitch, uint32_t width, uint32_t height)
{ model_screen(&chip, offset, pitch, width, height); }
unsigned i740_chip3d_screen_writes(void) { return chip.screen_writes; }
