/* fx-l10n: the NetSurf front end's text domain (docs/design/localization.md).
 * Include from .c/.inc files only. The port files are also copied into the
 * NetSurf tree (frontends/framebuffer/ciuki), which builds with -I<ROOT>.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_L10N_H
#define CIUKI_NETSURF_L10N_H
#define CIUKI_TEXT_DOMAIN "netsurf"
#if __has_include("../../libciuki/intl_runtime.h")
#include "../../libciuki/intl_runtime.h"
#else
#include "sdk/libciuki/intl_runtime.h"
#endif
#endif
