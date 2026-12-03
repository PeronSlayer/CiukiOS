/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRINT_INTERNAL_H
#define CIUKI_PRINT_INTERNAL_H
#include "print.h"
#include <stdio.h>
int cp_bound_check(const char *root, unsigned printer, const char *name);
FILE *cp_tempfile(const char *, char *, size_t);
void cp_tempclose(FILE *, const char *);
void cp_temp_remove(const char *);
int cp_render_image(FILE *, unsigned, const uint32_t *, unsigned, unsigned, const struct cp_page *);
/* Only printspool links the decoder; ordinary queue producers stay small. */
int cp_emf_replay(const char *, const char *, unsigned, const struct cp_page *);
/* fx-pointprint c30: cp_submit_emf for a producer that already consulted cp_bound_driver_host for this printer (render.c), so
 * the hook is asked once per native document (c30 decision 3). */
int cp_submit_emf_hooked(const char *root, unsigned printer, const char *title, const void *data, size_t bytes, const struct cp_page *, const char *target);
/* fx-pointprint c30: the cached PostScript answer of an installed driver generation (drvtech.h), in the user's side of root:
 * cp_tech_get 1 PostScript, 0 not PostScript, -1 unknown; cp_tech_put 0 stored, -1 not stored (errno; EBUSY: lock held). */
int cp_tech_get(const char *root, const struct cp_binding *);
int cp_tech_put(const char *root, const struct cp_binding *, int postscript);
#endif
