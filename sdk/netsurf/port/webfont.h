/* SPDX-License-Identifier: MIT
 * fx-browser2-webfonts: downloaded font faces of the documents (CSS Fonts 4
 * @font-face), registered by content/handlers/html/webfont.c and chosen by
 * font.c when a box's font-family list names them. */
#ifndef CIUKI_NETSURF_WEBFONT_H
#define CIUKI_NETSURF_WEBFONT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Process-wide bounds: faces and decoded font bytes. A window process shows
 * one document at a time; faces are kept for later pages of the same site. */
#define CIUKI_WEBFONT_FACES 64
#define CIUKI_WEBFONT_BYTES (6u * 1024u * 1024u)

/* Register a face (WOFF2, WOFF, TrueType/OpenType bytes). Faces with the same
 * family (ASCII case-insensitive), weight and style form one glyph chain in
 * registration order, which serves unicode-range subsets. Returns 0, or -1
 * (bad data, bounds reached, out of memory).
 * \a ranges are the face's unicode-range as inclusive code point pairs (CSS
 * Fonts 4 section 4.5); none means every code point. */
int ciuki_webfont_add(const char *family, int weight, bool italic,
		const uint32_t *ranges, unsigned n_ranges,
		const uint8_t *data, size_t length);

/* Number of registered faces (tests, diagnostics). */
unsigned ciuki_webfont_count(void);
#endif
