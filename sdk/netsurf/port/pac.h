/* Isolated automatic proxy scripts. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PAC_H
#define CIUKI_PAC_H
#include <stddef.h>
#define CIUKI_PAC_SCRIPT_MAX 65536u
#define CIUKI_PAC_ROUTES 8u
struct ciuki_pac_route { char host[254]; unsigned port; };
struct ciuki_pac_routes { unsigned count; struct ciuki_pac_route route[CIUKI_PAC_ROUTES]; };
/* resolver returns an IPv4 dotted address or failure; never supplies secrets.
 * Call in a worker if the resolver can block. */
typedef int (*ciuki_pac_resolve)(void *,const char *,char [16]);
int ciuki_pac_evaluate(const char *,size_t,const char *,const char *,ciuki_pac_resolve,void *,struct ciuki_pac_routes *);
int ciuki_pac_parse(const char *,struct ciuki_pac_routes *);
#endif
