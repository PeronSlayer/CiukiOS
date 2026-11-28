/* G28b: formatted documents through the production spooler: PostScript, PCL and text-only printers, page ranges, validation.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "../../../apps/libprint/print.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The stored records keep their layout (shared with the kernel DOS capture, src/kernel/vm/dosvm_print.c, and the Win32 spooler bridge). */
_Static_assert(sizeof(struct cp_page) == 40, "cp_page record");
_Static_assert(sizeof(struct cp_job) == 424, "cp_job record");
_Static_assert(sizeof(struct cp_printer) == 4 * 3 + 64 + 256 + 40, "cp_printer record");
_Static_assert(sizeof(struct cp_config_file) == 12 + 8 * (4 * 3 + 64 + 256 + 40), "stored printer list record (machine list and user connections)");
static char *slurp(const char *root, int id, size_t *n)
{
    char path[512]; snprintf(path, sizeof(path), "%s/j%03d/data", root, id);
    FILE *f = fopen(path, "rb"); assert(f);
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)len + 1); assert(fread(b, 1, (size_t)len, f) == (size_t)len); fclose(f);
    b[len] = 0; *n = (size_t)len; return b;
}
static int has(const char *hay, size_t n, const char *needle) { return memmem(hay, n, needle, strlen(needle)) != NULL; }   /* raster data has NUL bytes */
static unsigned count(const char *hay, size_t n, const char *needle)
{
    unsigned c = 0; size_t k = strlen(needle);
    for (size_t i = 0; i + k <= n; i++) if (!memcmp(hay + i, needle, k)) c++;
    return c;
}
static void driver(const char *root, unsigned kind)
{
    struct cp_config *cfg = malloc(sizeof(*cfg)); assert(cfg && !cp_config_load(root, cfg));
    cfg->printers[0].driver = kind; assert(!cp_config_save(root, cfg)); free(cfg);
}
static struct cp_doc make(void)
{
    static const char text[] = "Hello (World) \\ caf\xc3\xa9 \xe2\x82\xac \xe2\x80\xa2 \xe4\xb8\xad";
    struct cp_doc d; memset(&d, 0, sizeof(d));
    d.pages = 2; d.nops = 4;
    d.ops = calloc(4, sizeof(*d.ops));
    d.text = malloc(sizeof(text)); memcpy(d.text, text, sizeof(text)); d.text_bytes = sizeof(text) - 1;
    d.ops[0] = (struct cp_op){.kind = CP_OP_TEXT, .family = 0, .flags = 1, .size = 24, .page = 1, .x = 1080, .y = 1500, .rgb = 0xff0000, .offset = 0, .length = (uint32_t)d.text_bytes};
    d.ops[1] = (struct cp_op){.kind = CP_OP_RULE, .page = 1, .x = 1080, .y = 1600, .w = 3000, .h = 15, .rgb = 0};
    d.images = calloc(1, sizeof(*d.images)); d.nimages = 1;
    d.images[0].width = 2; d.images[0].height = 2; d.images[0].pixels = malloc(16);
    uint32_t px[4] = {0xff0000, 0x00ff00, 0x0000ff, 0xffffff}; memcpy(d.images[0].pixels, px, 16);
    d.ops[2] = (struct cp_op){.kind = CP_OP_IMAGE, .page = 1, .x = 1080, .y = 2000, .w = 1440, .h = 1440, .offset = 0};
    d.ops[3] = (struct cp_op){.kind = CP_OP_TEXT, .family = 1, .flags = 3, .size = 21, .page = 2, .x = 1080, .y = 1500, .offset = 7, .length = 5};   /* "World" */
    d.plain = strdup("plain text of the document\r\n"); d.plain_bytes = strlen(d.plain);
    return d;
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *root = argv[1];
    assert(!cp_init(root));
    struct cp_doc d = make();
    size_t n; char *out;
    /* PostScript: the base-14 faces re-encoded, escapes, colours, a rule, an image, one showpage per page */
    driver(root, CP_POSTSCRIPT);
    int id = cp_submit_doc(root, CP_PRINTERS, "Test", &d, NULL, NULL); assert(id > 0);
    out = slurp(root, id, &n);
    assert(!strncmp(out, "%!PS-Adobe-3.0\n<< /PageSize [", 29) && strstr(out, "/Helvetica-Bold /F1 relatin") && strstr(out, "/Times-BoldItalic /F7 relatin") && strstr(out, "/Courier /F8 relatin"));
    assert(strstr(out, "/F1 findfont 12.0 scalefont setfont") && strstr(out, "1.000 0.000 0.000 setrgbcolor"));
    assert(strstr(out, "(Hello \\(World\\) \\\\ caf\\351 ? \\267 ?) show"));   /* escapes; e acute; the Euro has no ISOLatin1 glyph; the bullet is a periodcentered */
    assert(strstr(out, " rectfill") && strstr(out, "colorimage\nff000000ff00\n0000ffffffff\n") && strstr(out, "2 2 8 [2 0 0 -2 0 2]"));
    assert(count(out, n, "showpage\n") == 2 && strstr(out, "%%EOF"));
    /* the baseline of the first text: 1500 twips from the top is 75 pt; the page is 842 pt tall or Letter: from the printer's page */
    assert(strstr(out, "54.00 "));
    free(out);
    /* a page range prints only those pages */
    struct cp_page page; cp_page_default(&page); page.first = 2; page.last = 2;
    id = cp_submit_doc(root, CP_PRINTERS, "Range", &d, &page, NULL); assert(id > 0);
    out = slurp(root, id, &n); assert(count(out, n, "showpage\n") == 1 && !strstr(out, "(Hello") && strstr(out, "(World) show") && strstr(out, "/F7 findfont 10.5 scalefont setfont")); free(out);
    /* PCL: scalable faces, positions in dots, a rectangle, a raster, a form feed per page */
    driver(root, CP_PCL);
    id = cp_submit_doc(root, CP_PRINTERS, "Pcl", &d, NULL, NULL); assert(id > 0);
    out = slurp(root, id, &n);
    assert(!strncmp(out, "\033E\033&l0O", 7) && has(out, n, "\033(19U") && has(out, n, "\033(s1p12.0v0s3b4148T") && has(out, n, "\033(s1p10.5v1s3b4101T"));
    assert(has(out, n, "\033*p225x312Y") && has(out, n, "\033*c0P") && has(out, n, "\033*t75R") && count(out, n, "\f") == 2 && n > 100 && out[n - 2] == '\033' && out[n - 1] == 'E');
    assert(has(out, n, "caf\xe9 \x80 \x95 ?"));   /* Windows-1252: e acute, Euro, bullet, and the unknown character */
    free(out);
    /* a text-only printer prints the plain rendering */
    driver(root, CP_TEXT);
    id = cp_submit_doc(root, CP_PRINTERS, "Text", &d, NULL, NULL); assert(id > 0);
    out = slurp(root, id, &n); assert(strstr(out, "plain text of the document") && !strstr(out, "Hello")); free(out);   /* the text path of G31 */
    struct cp_doc noplain = d; noplain.plain = NULL;
    assert(cp_submit_doc(root, CP_PRINTERS, "Text", &noplain, NULL, NULL) < 0 && errno == EINVAL);
    /* validation: unsorted pages, a bad text range, a bad image index, no pages */
    driver(root, CP_POSTSCRIPT);
    struct cp_op swap = d.ops[0]; d.ops[0].page = 2; assert(cp_submit_doc(root, CP_PRINTERS, "x", &d, NULL, NULL) < 0); d.ops[0] = swap;
    d.ops[0].length = 9999; assert(cp_submit_doc(root, CP_PRINTERS, "x", &d, NULL, NULL) < 0); d.ops[0].length = (uint32_t)d.text_bytes;
    d.ops[2].offset = 5; assert(cp_submit_doc(root, CP_PRINTERS, "x", &d, NULL, NULL) < 0); d.ops[2].offset = 0;
    d.pages = 0; assert(cp_submit_doc(root, CP_PRINTERS, "x", &d, NULL, NULL) < 0); d.pages = 2;
    assert(cp_submit_doc(root, CP_PRINTERS, "ok", &d, NULL, NULL) > 0);
    /* fx-gap61 CD-3: Collate. Three copies of a two-page document: collated is the whole document repeated by the worker
     * (job copies 3, 1 2 1 2 1 2); uncollated is each page emitted three times in place (job copies 1, 1 1 1 2 2 2). */
    {
        struct cp_page three; cp_page_default(&three); three.copies = 3;
        struct cp_submit_options unc = {.uncollated = 1, .source = CP_SOURCE_PRINTER};
        struct cp_job job;
        const char *first_mark = "(Hello", *second_mark = "(World";
        for (unsigned kind = CP_POSTSCRIPT; kind <= CP_PCL; kind++) {
            driver(root, kind);
            id = cp_submit_doc_ex(root, CP_PRINTERS, "Collated", &d, &three, NULL, NULL); assert(id > 0);
            assert(!cp_job_read(root, (unsigned)id, &job) && job.page.copies == 3);
            out = slurp(root, id, &n); assert(count(out, n, kind == CP_PCL ? "\f" : "showpage\n") == 2); free(out);
            id = cp_submit_doc_ex(root, CP_PRINTERS, "Uncollated", &d, &three, NULL, &unc); assert(id > 0);
            assert(!cp_job_read(root, (unsigned)id, &job) && job.page.copies == 1);
            out = slurp(root, id, &n);
            assert(count(out, n, kind == CP_PCL ? "\f" : "showpage\n") == 6);
            if (kind == CP_POSTSCRIPT) {
                const char *at = out; unsigned seen_first = 0, seen_second = 0;
                while ((at = strstr(at, "show\n"))) {
                    const char *line = at; while (line > out && line[-1] != '\n') line--;
                    if (!strncmp(strstr(line, "(") ? strstr(line, "(") : "", first_mark, 6)) { assert(!seen_second); seen_first++; }
                    else if (!strncmp(strstr(line, "(") ? strstr(line, "(") : "", second_mark, 6)) { assert(seen_first == 3); seen_second++; }
                    at += 5;
                }
                assert(seen_first == 3 && seen_second == 3);
                assert(strstr(out, "/F1 findfont") && strstr(out, "%%EOF") && !strncmp(out, "%!PS-Adobe-3.0\n<< /PageSize [", 29));
                assert(count(out, n, "%%EOF") == 1 && count(out, n, "/Helvetica-Bold /F1 relatin") == 1);   /* header and trailer once */
            } else {
                assert(count(out, n, "\033(19U") == 1 && count(out, n, "\033(s1p12.0v0s3b4148T") == 3 && count(out, n, "\033(s1p10.5v1s3b4101T") == 3);
                assert(out[n - 2] == '\033' && out[n - 1] == 'E' && count(out, n, "\033E") == 2);   /* one reset at the start, one at the end */
            }
            free(out);
            /* a page range keeps its meaning: page 2 only, three times */
            struct cp_page range = three; range.first = 2; range.last = 2;
            id = cp_submit_doc_ex(root, CP_PRINTERS, "Range", &d, &range, NULL, &unc); assert(id > 0);
            out = slurp(root, id, &n); assert(count(out, n, kind == CP_PCL ? "\f" : "showpage\n") == 3 && !strstr(out, "Hello")); free(out);
        }
        /* a single copy needs no rewriting; one copy uncollated is the same stream */
        struct cp_page one; cp_page_default(&one);
        id = cp_submit_doc_ex(root, CP_PRINTERS, "One", &d, &one, NULL, &unc); assert(id > 0);
        assert(!cp_job_read(root, (unsigned)id, &job) && job.page.copies == 1);
        /* text-only printer and the text path: two form-feed pages, two copies each */
        driver(root, CP_TEXT);
        static const char pages[] = "page one\fpage two";
        struct cp_page two; cp_page_default(&two); two.copies = 2;
        id = cp_submit_text_ex(root, CP_PRINTERS, "T", pages, sizeof(pages) - 1, &two, NULL, &unc); assert(id > 0);
        assert(!cp_job_read(root, (unsigned)id, &job) && job.page.copies == 1);
        out = slurp(root, id, &n);
        {
            const char *a = strstr(out, "page one"), *b = a ? strstr(a + 1, "page one") : NULL, *c = b ? strstr(b + 1, "page two") : NULL, *e = c ? strstr(c + 1, "page two") : NULL;
            assert(a && b && c && e && !strstr(e + 1, "page") && count(out, n, "\f") == 4 && b < c);
        }
        free(out);
        id = cp_submit_text_ex(root, CP_PRINTERS, "T", pages, sizeof(pages) - 1, &two, NULL, NULL); assert(id > 0);
        assert(!cp_job_read(root, (unsigned)id, &job) && job.page.copies == 2);
        out = slurp(root, id, &n); assert(count(out, n, "page one") == 1 && count(out, n, "\f") == 2); free(out);
        /* Paper source: PostScript setpagedevice and PCL Esc & l # H; nothing for automatic or a text printer */
        driver(root, CP_POSTSCRIPT);
        struct { unsigned source; const char *ps; } ps[] = {{CP_SOURCE_AUTO, NULL}, {CP_SOURCE_UPPER, "<< /MediaPosition 0 >> setpagedevice\n"},
            {CP_SOURCE_LOWER, "<< /MediaPosition 1 >> setpagedevice\n"}, {CP_SOURCE_MANUAL, "<< /ManualFeed true >> setpagedevice\n"}};
        for (unsigned k = 0; k < 4; k++) {
            struct cp_submit_options o = {.source = ps[k].source};
            id = cp_submit_doc_ex(root, CP_PRINTERS, "S", &d, NULL, NULL, &o); assert(id > 0);
            out = slurp(root, id, &n); assert(ps[k].ps ? strstr(out, ps[k].ps) != NULL : !strstr(out, "MediaPosition") && !strstr(out, "ManualFeed")); free(out);
            uint32_t px[4] = {0xff0000, 0, 0, 0xffffff};
            id = cp_submit_image_ex(root, CP_PRINTERS, "I", px, 2, 2, NULL, NULL, &o); assert(id > 0);
            out = slurp(root, id, &n); assert(ps[k].ps ? strstr(out, ps[k].ps) != NULL : !strstr(out, "MediaPosition") && !strstr(out, "ManualFeed")); free(out);
        }
        driver(root, CP_PCL);
        const char *pcl[] = {"", "\033&l1H", "\033&l4H", "\033&l2H"};
        for (unsigned k = 0; k < 4; k++) {
            struct cp_submit_options o = {.source = k};
            id = cp_submit_doc_ex(root, CP_PRINTERS, "S", &d, NULL, NULL, &o); assert(id > 0);
            out = slurp(root, id, &n); assert(k ? has(out, n, pcl[k]) : !has(out, n, "&l1H") && !has(out, n, "&l2H") && !has(out, n, "&l4H")); free(out);
            id = cp_submit_text_ex(root, CP_PRINTERS, "S", "text", 4, NULL, NULL, &o); assert(id > 0);
            out = slurp(root, id, &n); assert(k ? has(out, n, pcl[k]) : !has(out, n, "&l1H")); free(out);
        }
        driver(root, CP_TEXT);
        struct cp_submit_options manual = {.source = CP_SOURCE_MANUAL};
        id = cp_submit_text_ex(root, CP_PRINTERS, "S", "text", 4, NULL, NULL, &manual); assert(id > 0);
        out = slurp(root, id, &n); assert(!has(out, n, "&l2H") && !has(out, n, "ManualFeed")); free(out);
        /* The printer's default source (extension record) applies when the caller names none, and only to that printer name */
        struct cp_ext *x = malloc(sizeof(*x)); assert(x && !cp_ext_load(root, x) && !x->printers[0].name[0]);
        struct cp_config *cfg = malloc(sizeof(*cfg)); assert(cfg && !cp_config_load(root, cfg));
        char name[64]; snprintf(name, sizeof(name), "%s", cfg->printers[0].name);
        assert(cp_ext_set(root, 0, name, "Hall printer\x01", CP_SOURCE_LOWER) < 0 && errno == EINVAL);   /* control characters */
        assert(cp_ext_set(root, 0, name, "Hall printer", CP_SOURCES) < 0 && errno == EINVAL);
        assert(!cp_ext_set(root, 0, name, "Hall printer", CP_SOURCE_LOWER));
        assert(!cp_ext_load(root, x) && !strcmp(x->printers[0].comment, "Hall printer") && x->printers[0].source == CP_SOURCE_LOWER);
        assert(cp_ext_for(x, cfg, 0) == &x->printers[0] && !cp_ext_for(x, cfg, 1));
        driver(root, CP_PCL);
        id = cp_submit_doc_ex(root, CP_PRINTERS, "Default", &d, NULL, NULL, NULL); assert(id > 0);
        out = slurp(root, id, &n); assert(has(out, n, "\033&l4H")); free(out);
        id = cp_submit_doc(root, CP_PRINTERS, "Default", &d, NULL, NULL); assert(id > 0);   /* the plain call too */
        out = slurp(root, id, &n); assert(has(out, n, "\033&l4H")); free(out);
        struct cp_submit_options explicit_auto = {.source = CP_SOURCE_AUTO};
        id = cp_submit_doc_ex(root, CP_PRINTERS, "Auto", &d, NULL, NULL, &explicit_auto); assert(id > 0);
        out = slurp(root, id, &n); assert(!has(out, n, "&l4H")); free(out);
        /* a renamed printer inherits nothing */
        cfg->printers[0].driver = CP_PCL; snprintf(cfg->printers[0].name, sizeof(cfg->printers[0].name), "Renamed"); assert(!cp_config_save(root, cfg));
        assert(!cp_config_load(root, cfg) && !cp_ext_for(x, cfg, 0));
        id = cp_submit_doc(root, CP_PRINTERS, "Renamed", &d, NULL, NULL); assert(id > 0);
        out = slurp(root, id, &n); assert(!has(out, n, "&l4H")); free(out);
        snprintf(cfg->printers[0].name, sizeof(cfg->printers[0].name), "%s", name); assert(!cp_config_save(root, cfg));
        /* a damaged record reports EINVAL, leaves defaults, and is replaced by the next set */
        char file[512]; snprintf(file, sizeof(file), "%s/printers.ext", root);
        FILE *f = fopen(file, "wb"); assert(f && fwrite("garbage", 1, 7, f) == 7 && !fclose(f));
        assert(cp_ext_load(root, x) < 0 && errno == EIO && !x->printers[0].name[0]);
        f = fopen(file, "wb"); assert(f); memset(x, 0x55, sizeof(*x)); assert(fwrite(x, 1, sizeof(*x), f) == sizeof(*x) && !fclose(f));
        assert(cp_ext_load(root, x) < 0 && errno == EINVAL && !x->printers[0].name[0]);
        assert(!cp_ext_set(root, 0, name, "", CP_SOURCE_AUTO) && !cp_ext_load(root, x) && !x->printers[0].comment[0]);
        free(x); free(cfg);
    }
    cp_doc_free(&d); cp_doc_free(&d);   /* idempotent */
    puts("PASS printing doc");
    return 0;
}
