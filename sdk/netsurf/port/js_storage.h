/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-js: persistent localStorage (HTML Living Standard, "The localStorage getter" and "Web storage
 * quota", https://html.spec.whatwg.org/multipage/webstorage.html).  One file per origin under
 * <profile>\LocalStorage: the first line is the origin, the rest is the JSON text of its items.  The file name is
 * the 8-hex-digit FNV-1a hash of the origin with a probe number as extension (8.3 safe); the origin line settles
 * hash collisions.  Bounds: 12 MiB per file (the 5 MiB quota of the script side, as UTF-16 code units doubled,
 * is at most 7.9 MiB of UTF-8 text), 16 origins per hash.  Without a profile folder (the bootstrap desktop's
 * read-only system folder) nothing is stored and the script keeps the items in memory.
 */
#ifndef CIUKI_JS_STORAGE_H
#define CIUKI_JS_STORAGE_H
#include <stdbool.h>
#include <stddef.h>

#define CIUKI_JS_STORAGE_FILE_MAX (12u * 1024u * 1024u)

/* The JSON text stored for `origin` (malloc'ed, NUL terminated, *length set), or NULL when there is none. */
char *ciuki_js_storage_load(const char *origin, size_t *length);

/* Replace the JSON text stored for `origin`. 0 on success, -1 when it cannot be stored (too large, no profile
 * folder, I/O error). The file is written to a temporary name and renamed. */
int ciuki_js_storage_save(const char *origin, const char *json, size_t length);

/* Streaming save, so that no second copy of the whole text exists in memory: begin, one put per item (key and
 * value as UTF-8; JSON string escaping is done here), end. end(commit=false) discards the temporary file. The
 * file is written under a temporary name and renamed on a successful end. */
struct ciuki_js_storage_writer;
struct ciuki_js_storage_writer *ciuki_js_storage_begin(const char *origin);
int ciuki_js_storage_put(struct ciuki_js_storage_writer *w, const char *key, size_t key_length, const char *value, size_t value_length);
int ciuki_js_storage_end(struct ciuki_js_storage_writer *w, bool commit);

/* Parse the file stored for `origin` (the JSON object of strings this file format holds) and call `item` once per
 * key/value pair, as UTF-8; no copy of the whole text exists. 0 on success, -1 when there is no file or it is not
 * valid (item may already have been called), -2 when `item` returned non-zero. */
int ciuki_js_storage_each(const char *origin, int (*item)(void *context, const char *key, size_t key_length,
		const char *value, size_t value_length), void *context);

/* The size in bytes of the file stored for `origin` (0 when none). */
size_t ciuki_js_storage_size(const char *origin);

/* A stamp that changes whenever the stored text of `origin` changes (modification time, size and the number of
 * saves this process made); 0 when nothing is stored. Another window of the same origin writing the file changes
 * it (another process writing within the same modification tick with the same size is not noticed). */
double ciuki_js_storage_stamp(const char *origin);

#endif
