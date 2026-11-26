/* Pinned resource class bits; no X client resource database. */
#ifndef XDDX_RESOURCE_H
#define XDDX_RESOURCE_H
#include "xddx_dix.h"
typedef unsigned long RESTYPE;
#define RC_DRAWABLE ((RESTYPE)1 << 30)
#define RC_NEVERRETAIN ((RESTYPE)1 << 29)
#define RT_PIXMAP ((RESTYPE)2 | RC_DRAWABLE)
#define RT_GC ((RESTYPE)3)
#define RT_NONE ((RESTYPE)0)
/* The native profile does not allocate dynamic X resource classes. */
#define TypeMask (((RESTYPE)1 << 29) - 1)
#endif
