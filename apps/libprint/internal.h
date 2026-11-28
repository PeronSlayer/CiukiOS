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
#endif
