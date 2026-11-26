/* i740 1.3.6 configuration for the shared X server 1.7.7. MIT. */
#ifndef CIUKI_I740_CONFIG_H
#define CIUKI_I740_CONFIG_H
#define XSERVER_LIBPCIACCESS 1
#define PACKAGE_VERSION_MAJOR 1
#define PACKAGE_VERSION_MINOR 3
#define PACKAGE_VERSION_PATCHLEVEL 6
#define VERSION "1.3.6"
#define HAVE_XAA_H 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#include "xddx_dix.h"
int ciuki_i740_wait(void *, unsigned, unsigned);
int ciuki_i740_fault(void);
int ciuki_i740_keep(void);
int ciuki_i740_attach(void *);
int ciuki_i740_probe(void);
void ciuki_i740_video_fini(void *);
void ciuki_i740_save_cursor(void *);
int ciuki_i740_save_cursor_bits(void *);
int ciuki_i740_restore_cursor(void *);
void ciuki_i740_restore_check(void *);
#endif
