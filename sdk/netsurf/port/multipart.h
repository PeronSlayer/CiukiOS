/* Private bounded multipart serializer. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_MULTIPART_H
#define CIUKI_MULTIPART_H
#include <stddef.h>
struct fetch_multipart_data;
int ciuki_multipart(const struct fetch_multipart_data *,char **,size_t *,char [101]);
#endif
