/* Private original DRI drawable cache over a held native clip snapshot. */
#ifndef CHROME_NATIVE_DRAWABLE_H
#define CHROME_NATIVE_DRAWABLE_H
#include "xddx.h"
struct chrome_xvmc_drawables;
struct chrome_xvmc_drawables *chrome_xvmc_drawables_create(void);
int chrome_xvmc_drawable(struct chrome_xvmc_drawables **, PixmapPtr, RegionPtr,
                         bool (*ready)(void *), void *, Bool *touched);
void chrome_xvmc_drawables_destroy(struct chrome_xvmc_drawables *);
#endif
