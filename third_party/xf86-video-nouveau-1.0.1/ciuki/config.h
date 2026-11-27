/* Native build configuration; upstream source bytes remain unchanged. */
#ifndef CIUKI_NOUVEAU_DDX_CONFIG_H
#define CIUKI_NOUVEAU_DDX_CONFIG_H
#define PACKAGE "xf86-video-nouveau"
#define PACKAGE_VERSION "1.0.1"
#define PACKAGE_VERSION_MAJOR 1
#define PACKAGE_VERSION_MINOR 0
#define PACKAGE_VERSION_PATCHLEVEL 1
#define VERSION "1.0.1"
#define NV_MAJOR_VERSION 1
#define NV_MINOR_VERSION 0
#define NV_PATCHLEVEL 1
#define NV_DRIVER_DATE "2012-06-19"
#define NDEBUG 1
#define XF86DRI 1
#define DRI2 1
#define RENDER 1
#define PANORAMIX 1
#include "xddx_dix.h"
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "xddx_objects.h"
#include "xddx_gc.h"
#include "xddx_events.h"
#include <sys/select.h>
#define ffs __builtin_ffs
char *xddx_strdup(const char *);
#define strdup xddx_strdup
const char *NameForAtom(Atom);
void AddGeneralSocket(int);
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#include "native_libc.h"
#endif
