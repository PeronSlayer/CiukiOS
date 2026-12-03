/* Native callers of the pinned BO library. Private server interface. MIT.
 * Only the stream type differs from a process's stdio FILE; BO records and
 * all function declarations are the unchanged original library header. */
#ifndef CIUKI_INTEL_NATIVE_BUFMGR_H
#define CIUKI_INTEL_NATIVE_BUFMGR_H
#include <stdio.h>
struct xddx_file;
#ifndef FILE
#define FILE struct xddx_file
#include "intel_bufmgr.h"
#undef FILE
#else
#include "intel_bufmgr.h"
#endif
#endif
