/* SPDX-License-Identifier: MIT
 * Browser area round 5 (lead decision 2026-11-20): Bookmarks.html read off
 * the UI thread. When another window replaced the file, the profile's
 * refresh thread (profile.c) reads it and parses it into these records;
 * the UI thread then builds NetSurf's hotlist from them
 * (desktop/hotlist.c ciuki_hotlist_init_records, patch 0068) instead of
 * reading and parsing the file itself (hotlist_init: libdom over hubbub,
 * whose interned strings are the UI thread's).
 *
 * The parser accepts exactly the format NetSurf writes (desktop/hotlist.c
 * hotlist_export: an HTML 4.01 document whose body holds one <ul>; an entry
 * is <li><a href="URL">TITLE</a></li>, a folder <h4>TITLE</h4> followed by
 * its <ul>, <ul id="default"> for the default folder; text in ISO-8859-1
 * with the character references utf8_to_html writes) and yields the tree
 * hotlist_load builds from it. Anything else (other elements, unknown
 * entities, unquoted attributes, a <ul> without its <h4>, empty titles,
 * CR or NUL bytes, deeper than CIUKI_BOOKMARK_DEPTH) is "not handled": the
 * UI thread then reads the file as before. */
#ifndef CIUKI_NETSURF_BOOKMARK_RECORDS_H
#define CIUKI_NETSURF_BOOKMARK_RECORDS_H
#include <stdbool.h>
#include <stddef.h>
enum { CIUKI_BOOKMARK_ENTRY, CIUKI_BOOKMARK_FOLDER, CIUKI_BOOKMARK_LEAVE };
#define CIUKI_BOOKMARK_DEPTH 32
struct ciuki_bookmark_record {
    unsigned char kind;
    bool default_folder;      /* a folder written as <ul id="default"> */
    const char *title;        /* UTF-8; entries and folders */
    const char *url;          /* entries */
};
struct ciuki_bookmark_list {
    struct ciuki_bookmark_record *records;
    size_t count;
    char *text;               /* the strings' storage */
};
/* 0: parsed; 1: not handled (the caller reads the file the old way);
 * -1: out of memory (errno). out is empty unless 0 is returned. */
int ciuki_bookmarks_parse(const char *data, size_t length, struct ciuki_bookmark_list *out);
void ciuki_bookmarks_free(struct ciuki_bookmark_list *list);
#endif
