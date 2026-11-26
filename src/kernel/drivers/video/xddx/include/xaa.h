/* Shared XAA internal declarations from 1.7.7 xaalocal.h; MIT. */
#ifndef CIUKI_XAA_WRAP_H
#define CIUKI_XAA_WRAP_H
#include_next "xaa.h"
typedef XAACacheInfoPtr (*XAACachePlanarMonoStippleProc)(ScrnInfoPtr,PixmapPtr);
XAACachePlanarMonoStippleProc XAAGetCachePlanarMonoStipple(void);
#define GET_XAAINFORECPTR_FROM_GC(gc) xddx_xaa_info(xf86ScreenToScrn((gc)->pScreen))
#endif
