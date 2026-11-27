/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_HELPFILE_H
#define CIUKI_HELPFILE_H
#include <stddef.h>
#include <stdint.h>
#define HF_INPUT_LIMIT (16u * 1024u * 1024u)
#define HF_TEXT_LIMIT 60000u
#define HF_PAGE_LIMIT (1024u * 1024u)
#define HF_STORAGE_LIMIT (8u * 1024u * 1024u)
#define HF_TOPICS 1024u
#define HF_LINKS 128u
#define HF_KEYWORDS 4096u
#define HF_TOC 2048u
#define HF_RUNS 4096u
#define HF_IMAGES 128u
#define HF_IMAGE_PIXELS (1024u * 1024u)
enum { HF_BOLD=1, HF_ITALIC=2, HF_UNDERLINE=4, HF_STRIKE=8, HF_MONO=16 };
struct hf_style { uint32_t color; unsigned size, flags; };
struct hf_run { size_t position; struct hf_style style; };
struct hf_image {
    size_t position;
    char source[256], alt[128];
    uint8_t *rgba;
    unsigned width, height, display_width, display_height;
    int error;
};
struct hf_link { size_t start, end; char target[256]; };
struct hf_anchor { char name[128]; size_t position; };
struct hf_page {
    char name[256], title[128]; char *text; size_t length;
    uint32_t address, reference;
    uint32_t browse_next, browse_prev;
    struct hf_link *links; unsigned link_count;
    struct hf_anchor *anchors; unsigned anchor_count;
    struct hf_run *runs; unsigned run_count;
    struct hf_image *images; unsigned image_count;
};
/* table: the WinHelp keyword footnote letter (|xWBTREE/|xWDATA; 'K' is the Index, 'A' the ALink table, other
 * letters are HELP_MULTIKEY tables). CHM index keywords use 'K'. */
struct hf_keyword { char name[128]; unsigned page; char table; };
struct hf_context { uint32_t id, address; };
struct hf_toc { char title[128]; int page; unsigned depth; };
struct hf_document {
    unsigned format, count, keyword_count, context_count, hash_count, home;
    size_t storage, metadata;
    uint8_t *input; size_t input_size;
    struct hf_page *pages;
    struct hf_keyword *keywords;
    struct hf_context *contexts, *hashes;
    struct hf_toc *toc; unsigned toc_count;
    char source[256];
    void *archive;
    struct hf_style fonts[256]; unsigned font_count;
};
uint16_t hf_u16(const void *);
uint32_t hf_u32(const void *);
int hf_range(size_t total, size_t offset, size_t length);
int hf_open(struct hf_document **, const void *, size_t);
int hf_open_file(struct hf_document **, const char *);
void hf_close(struct hf_document *);
int hf_add_page(struct hf_document *, const char *, const char *);
int hf_add_keyword(struct hf_document *, const char *, unsigned);
int hf_add_table_keyword(struct hf_document *, char table, const char *, unsigned);
int hf_page_text(struct hf_document *, unsigned, const void *, size_t);
int hf_page_load(struct hf_document *, unsigned);
int hf_page_images(struct hf_document *, unsigned);
/* Literal case-insensitive search without modifying the document cache. */
int hf_page_matches(struct hf_document *, unsigned, const char *);
int hf_find(struct hf_document *, const char *);
int hf_context(struct hf_document *, uint32_t);
int hf_hash(struct hf_document *, uint32_t);
int hf_keyword(struct hf_document *, const char *, int prefix);
/* WinHelp keyword lookup (HELP_KEY, HELP_PARTIALKEY, HELP_MULTIKEY, KLink/ALink): `names` holds keywords
 * separated by semicolons. Returns the first matching page or -ENOENT; *topics (optional) receives the
 * number of distinct pages found, capped at 2, so 2 means "more than one topic: show the Index". */
int hf_table_keyword(struct hf_document *, char table, const char *names, int prefix, unsigned *topics);
int hf_macro(struct hf_document *, const char *, unsigned current);
uint32_t hf_context_hash(const char *);
int hf_markup(struct hf_page *, const char *, size_t, int sitemap, struct hf_document *);
int hf_hlp_open(struct hf_document *);
int hf_chm_open(struct hf_document *);
int hf_chm_load(struct hf_document *, unsigned);
int hf_chm_read(struct hf_document *, unsigned, struct hf_page *);
int hf_chm_images(struct hf_document *, unsigned);
void hf_chm_close(struct hf_document *);
void hf_page_clear(struct hf_page *);
size_t hf_page_metadata(const struct hf_page *);
int hf_run_add(struct hf_page *, size_t, struct hf_style);
int hf_image_add(struct hf_page *, size_t, const char *, const char *);
int hf_image_decode(struct hf_document *, struct hf_image *, const void *, size_t);
int hf_member_path(char out[256], const char *base, const char *target);
#endif
