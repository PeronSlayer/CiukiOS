/* libdrm-intel 2.4.33 on the single native XDDX runtime. MIT. */
#ifndef CIUKI_INTEL_BUFMGR_PLATFORM_H
#define CIUKI_INTEL_BUFMGR_PLATFORM_H
#define HAVE_LIBDRM_ATOMIC_PRIMITIVES 1
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "xddx_libdrm.h"
#undef errno
#define errno (*xddx_errno_location())
int *xddx_errno_location(void);
#undef malloc
#undef calloc
#undef realloc
#undef free
#define malloc xddx_libdrm_malloc
#define calloc xddx_libdrm_calloc
#define realloc xddx_libdrm_realloc
#define free xddx_free
#define abort xddx_libdrm_abort
#define getenv xddx_libdrm_getenv
#define strtod xddx_strtod
#define ffs __builtin_ffs
#define clock_gettime xddx_libdrm_clock_gettime
#define getuid xddx_libdrm_getuid
#define geteuid xddx_libdrm_getuid
#define ioctl xddx_libdrm_ioctl
#undef mmap
#undef munmap
#define mmap xddx_mmap
#define munmap xddx_munmap
#define FILE struct xddx_file
#undef stdout
#undef stderr
#define stdout XDDX_STDOUT
#define stderr XDDX_STDERR
#define fprintf xddx_fprintf
#define vfprintf xddx_vfprintf
#define printf xddx_libdrm_printf
#define fopen xddx_fopen
#define fclose xddx_fclose
#define fwrite xddx_fwrite
#define fflush xddx_fflush
#define pci_system_init xddx_libdrm_pci_init
#define pci_system_cleanup xddx_libdrm_pci_fini
#define pci_device_probe xddx_libdrm_pci_probe
#endif
