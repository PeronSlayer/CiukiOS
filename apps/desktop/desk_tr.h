/* fx-l10n: translation in the desktop text domain for the desktop's own
 * headers. Headers must not expand _() (the includer's domain would apply,
 * docs/design/localization.md 6.1): they mark with N_()/NC_() and translate
 * through DESK_TR()/DESK_TRC(), which always name the "desktop" domain.
 * SPDX-License-Identifier: MIT */
#ifndef DESK_TR_H
#define DESK_TR_H
#include "../../sdk/libciuki/intl_runtime.h"
#define DESK_TR(s) ciuki_dgettext("desktop", (s))
#define DESK_TRC(context, s) ciuki_dpgettext("desktop", (context), (s))
#endif
