/* SPDX-License-Identifier: MIT */
#ifndef CIUKNOTE_FONTS_H
#define CIUKNOTE_FONTS_H
#include "app.h"
/* Catalog and font lifetime belong to this editor instance. NULL directories
 * select the installed OS store. Tests supply real font fixture directories. */
int cn_fonts_setup(struct cn_app *, const char *directory, const char *settings);
void cn_fonts_shutdown(struct cn_app *);
#endif
