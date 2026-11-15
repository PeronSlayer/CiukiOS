/* SPDX-License-Identifier: MIT
 * WordPad RTF and plain text readers and writers (rich.h).
 *
 * Source: Microsoft, "Rich Text Format (RTF) Specification" 1.6 (Word 97/2000
 * control words) and 1.9.1 (Word 2007; the last version). Supported: the
 * header (\ansi \ansicpg \deff), the font and colour tables, \f \fs \cf
 * \b \i \ul \strike \plain, \pard \par \line \tab \ql \qc \qr \li \ri \fi
 * \tx, the character escapes (\'hh, \uN with \ucN, \bullet, quotes and dashes,
 * \~ \- \_) and the bullet forms WordPad and Word write (\pntext with \pn
 * \pnlvlblt, \listtext). Pictures and objects are skipped and counted in the
 * report; unknown control words and destinations are ignored as the
 * specification requires.
 *
 * G28b: pictures (\pict with \pngblip, \jpegblip, \dibitmap, \emfblip,
 * \wmetafile, \macpict; hex or \bin data, \picw \pich \picwgoal \pichgoal
 * \picscalex \picscaley) and objects (\object \objemb \objlink \objautlink
 * with \objclass, \objdata and the \result picture) are kept in the document
 * and written back; \shppict is read, \nonshppict is skipped; \qj justifies. */
#ifdef CIUKI_USER_RICH
#include "../../sdk/win32/user32/rich_port.h"
#else
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#endif
#include "rich.h"

/* ---- reader ------------------------------------------------------------------ */

enum { DEST_BODY, DEST_SKIP, DEST_FONT, DEST_COLOR, DEST_LIST, DEST_PN, DEST_PICT, DEST_OBJCLASS, DEST_OBJDATA, DEST_RESULT };
#define DEPTH 64
#define FONT_NUMBERS 256
#define LIST_TEXT 48

struct gstate {
    int dest, uc, fnum, cf, fs, nonshp, tab_align;
    unsigned flags;
    struct wp_pattr p;
};
#define PIC_MAX (48u << 20)
struct blob { uint8_t *p; size_t n, cap; int nib; int over; };
struct pict_build {
    int active, depth; unsigned kind, unsupported; struct blob b;
    int w, h, wg, hg, sx, sy, mode;   /* \picw \pich (source units), \picwgoal \pichgoal (twips), scale percent */
};
struct obj_build {
    int active, depth; unsigned kind; char cls[32]; size_t cls_len; struct blob data; struct wp_pic *result; int w, h, sx, sy;
};
struct rd {
    struct pict_build pic; struct obj_build obj;
    struct wp_doc *doc; struct wp_report *rep;
    const unsigned char *s; size_t n, i;
    struct gstate st[DEPTH]; int depth, over;
    int fmap[FONT_NUMBERS], cmap[FONT_NUMBERS], deff;
    char fname[40]; size_t flen; int fnum, ffam;
    int cred, cgreen, cblue, chave; unsigned ccount;
    char lbuf[LIST_TEXT]; size_t llen; int ltab;
    int pn_parent, skip, star, last_par, err;
    uint32_t hi;                 /* a high surrogate waiting for its low half */
};

static struct gstate *cur(struct rd *r) { return &r->st[r->depth]; }

/* The character attributes of the current group, resolved against the document tables. */
static struct wp_cattr attr_of(struct rd *r)
{
    const struct gstate *g = cur(r);
    int f = g->fnum >= 0 ? g->fnum : r->deff;
    struct wp_cattr a = {0, 0, 0, 0, 0, 0};
    a.font = (uint8_t)(f >= 0 && f < FONT_NUMBERS && r->fmap[f] >= 0 ? r->fmap[f] : 0);
    a.color = (uint8_t)(g->cf >= 0 && g->cf < FONT_NUMBERS && r->cmap[g->cf] >= 0 ? r->cmap[g->cf] : 0);
    a.flags = (uint8_t)g->flags;
    a.size = (uint16_t)(g->fs < WP_SIZE_MIN ? WP_SIZE_MIN : g->fs > WP_SIZE_MAX ? WP_SIZE_MAX : g->fs);
    return a;
}
static void body(struct rd *r, const char *s, size_t n)
{
    if (r->err || !n) return;
    struct wp_cattr a = attr_of(r);
    r->doc->paras[r->doc->npara - 1].a = cur(r)->p;
    int e = wp_append(r->doc, s, n, &a);
    if (e) r->err = e;
    r->last_par = 0;
}
static void emit_cp(struct rd *r, uint32_t cp);

/* ---- pictures and objects ---- */
static int blob_put(struct blob *b, uint8_t v)
{
    if (b->over) return 0;
    if (b->n >= PIC_MAX) { b->over = 1; return 0; }
    if (b->n == b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        uint8_t *q = realloc(b->p, c);
        if (!q) { b->over = 1; return -ENOMEM; }
        b->p = q; b->cap = c;
    }
    b->p[b->n++] = v;
    return 0;
}
static void blob_free(struct blob *b) { free(b->p); memset(b, 0, sizeof(*b)); }
static int hexval(int c);
static void blob_hex(struct blob *b, uint32_t cp)
{
    int v = cp < 128 ? hexval((int)cp) : -1;
    if (v < 0) return;
    if (b->nib < 0) b->nib = v;
    else { blob_put(b, (uint8_t)(b->nib * 16 + v)); b->nib = -1; }
}
static void pict_start(struct rd *r)
{
    blob_free(&r->pic.b);
    memset(&r->pic, 0, sizeof(r->pic));
    r->pic.active = 1; r->pic.depth = r->depth; r->pic.b.nib = -1; r->pic.sx = r->pic.sy = 100;
}
/* The picture of the finished \pict group, or NULL (an unsupported kind or no data is counted). */
static struct wp_pic *pict_finish(struct rd *r)
{
    struct pict_build *pb = &r->pic;
    struct wp_pic *p = NULL;
    pb->active = 0;
    if (!pb->b.n || !pb->kind || pb->b.over) { r->rep->skipped_pictures++; if (pb->unsupported || (pb->b.n && !pb->kind)) r->rep->unsupported_pictures++; blob_free(&pb->b); return NULL; }
    p = wp_pic_new(pb->kind, pb->b.p, pb->b.n);
    blob_free(&pb->b);
    if (!p) { r->err = -ENOMEM; return NULL; }
    if (pb->kind == WP_PIC_WMF) { p->meta_mode = pb->mode ? pb->mode : 8; p->meta_x = pb->w; p->meta_y = pb->h; }
    if (pb->wg > 0 && pb->hg > 0 && pb->wg <= (1 << 20) && pb->hg <= (1 << 20)) { p->goalw = pb->wg; p->goalh = pb->hg; }
    else if (pb->w > 0 && pb->h > 0 && (pb->kind == WP_PIC_WMF || pb->kind == WP_PIC_EMF || pb->kind == WP_PIC_PICT)) {
        p->goalw = (int32_t)((int64_t)pb->w * 1440 / 2540); p->goalh = (int32_t)((int64_t)pb->h * 1440 / 2540);   /* 0.01 mm */
    }
    p->scalex = (uint16_t)(pb->sx < 1 ? 100 : pb->sx > 1000 ? 1000 : pb->sx);
    p->scaley = (uint16_t)(pb->sy < 1 ? 100 : pb->sy > 1000 ? 1000 : pb->sy);
    return p;
}
static void put_pic(struct rd *r, struct wp_pic *p, int is_object)
{
    if (r->err) { wp_pic_unref(p); return; }
    r->doc->paras[r->doc->npara - 1].a = cur(r)->p;
    struct wp_cattr a = attr_of(r);
    int id = wp_pic_attach(r->doc, p);
    if (id == -EFBIG) { if (is_object) r->rep->skipped_objects++; else r->rep->skipped_pictures++; return; }
    if (id < 0) { r->err = id; return; }
    a.pic = (uint16_t)id;
    int e = wp_append(r->doc, WP_PIC_MARK, WP_PIC_MARK_LEN, &a);
    if (e) r->err = e;
    else if (is_object) r->rep->kept_objects++; else r->rep->kept_pictures++;
    r->last_par = 0;
}
static void obj_start(struct rd *r)
{
    blob_free(&r->obj.data); wp_pic_unref(r->obj.result);
    memset(&r->obj, 0, sizeof(r->obj));
    r->obj.active = 1; r->obj.depth = r->depth; r->obj.data.nib = -1; r->obj.kind = WP_OBJ_EMB; r->obj.sx = r->obj.sy = 100;
}
static void obj_finish(struct rd *r)
{
    struct obj_build *ob = &r->obj;
    struct wp_pic *p = ob->result;
    ob->active = 0; ob->result = NULL;
    if (!p && !ob->data.n) { blob_free(&ob->data); r->rep->skipped_objects++; return; }
    if (!p) {
        p = wp_pic_new(WP_PIC_NONE, NULL, 0);
        if (!p) { blob_free(&ob->data); r->err = -ENOMEM; return; }
        p->goalw = ob->w > 0 ? ob->w : 1440; p->goalh = ob->h > 0 ? ob->h : 720;
    }
    if (ob->data.n && !ob->data.over) { p->objdata = ob->data.p; p->objlen = (uint32_t)ob->data.n; ob->data.p = NULL; }
    blob_free(&ob->data);
    p->objkind = (uint8_t)ob->kind;
    memcpy(p->cls, ob->cls, sizeof(p->cls));
    if (ob->w > 0 && ob->h > 0 && !p->goalw) { p->goalw = ob->w; p->goalh = ob->h; }
    put_pic(r, p, 1);
}

/* \uN: UTF-16 code units; a surrogate pair is one character, a lone half is U+FFFD. */
static void emit_u(struct rd *r, int v)
{
    uint32_t cp = (uint32_t)(v < 0 ? v + 65536 : v) & 0xffff;
    if (cp >= 0xd800 && cp < 0xdc00) {
        if (r->hi) { r->hi = 0; emit_cp(r, 0xfffd); }
        r->hi = cp;
        return;
    }
    if (cp >= 0xdc00 && cp < 0xe000) {
        if (r->hi) { cp = 0x10000 + ((r->hi - 0xd800) << 10) + (cp - 0xdc00); r->hi = 0; }
        else cp = 0xfffd;
    }
    emit_cp(r, cp);
}
static void emit_cp(struct rd *r, uint32_t cp)
{
    char b[4]; unsigned n;
    if (r->skip > 0) { r->skip--; return; }
    if (r->hi) { r->hi = 0; emit_cp(r, 0xfffd); }
    if ((cp < 32 && cp != '\t') || cp == 127) return;   /* control characters never reach the text */
    int d = cur(r)->dest;
    if (d == DEST_PICT) { blob_hex(&r->pic.b, cp); return; }
    if (d == DEST_OBJDATA) { blob_hex(&r->obj.data, cp); return; }
    if (d == DEST_OBJCLASS) { if (cp >= 32 && cp < 127 && r->obj.cls_len < sizeof(r->obj.cls) - 1) r->obj.cls[r->obj.cls_len++] = (char)cp; return; }
    if (d == DEST_RESULT) return;
    if (cp == 0xfffc) return;   /* U+FFFC belongs to pictures */
    if (d == DEST_FONT) {
        if (cp == ';') {
            struct wp_doc *doc = r->doc;
            while (r->flen && r->fname[r->flen - 1] == ' ') r->flen--;
            r->fname[r->flen] = 0;
            if (r->fnum >= 0 && r->fnum < FONT_NUMBERS) {
                int idx = -1;
                if (r->flen && (r->flen == 6 && !strncmp(r->fname, "Symbol", 6))) idx = WP_SANS;   /* only bullets use it: not a font of the document */
                else if (r->flen) {
                    unsigned fam = wp_family_for_name(r->fname);
                    if (fam == WP_SANS) fam = r->ffam == 1 ? WP_SERIF : r->ffam == 2 ? WP_MONO : WP_SANS;
                    idx = wp_font_add(doc, r->fname, fam);
                    if (idx < 0) idx = (int)fam;
                } else idx = r->ffam == 1 ? WP_SERIF : r->ffam == 2 ? WP_MONO : -1;
                r->fmap[r->fnum] = idx;
            }
            r->flen = 0; r->ffam = 0; r->fnum = -1;
        } else if (cp >= 32 && cp < 127 && r->flen < sizeof(r->fname) - 1) r->fname[r->flen++] = (char)cp;
        return;
    }
    if (d == DEST_COLOR) {
        if (cp != ';') return;
        if (r->ccount < FONT_NUMBERS) {
            uint32_t rgb = (uint32_t)(r->cred & 255) << 16 | (uint32_t)(r->cgreen & 255) << 8 | (uint32_t)(r->cblue & 255);
            r->cmap[r->ccount] = r->chave ? wp_color_add(r->doc, rgb) : 0;
            r->ccount++;
        }
        r->cred = r->cgreen = r->cblue = r->chave = 0;
        return;
    }
    if (d == DEST_SKIP || d == DEST_PN) return;
    n = wp_utf8_put(b, cp);
    if (d == DEST_LIST) { if (r->llen + n < sizeof(r->lbuf)) { memcpy(r->lbuf + r->llen, b, n); r->llen += n; } return; }
    body(r, b, n);
}
static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

static int is_bullet(const char *s, size_t n)
{
    uint32_t cp = 0;
    if (!n) return 0;
    if ((unsigned char)s[0] < 0x80) cp = (unsigned char)s[0];
    else if (n >= 2 && ((unsigned char)s[0] & 0xe0) == 0xc0) cp = ((unsigned)(s[0] & 31) << 6) | (s[1] & 63);
    else if (n >= 3 && ((unsigned char)s[0] & 0xf0) == 0xe0) cp = ((unsigned)(s[0] & 15) << 12) | ((unsigned)(s[1] & 63) << 6) | (s[2] & 63);
    return cp == 0xb7 || cp == 0x2022 || cp == 0xf0b7 || cp == '*' || cp == 0x25cf || cp == 0x25aa;
}
static void make_bullet(struct wp_pattr *p)
{
    p->bullet = 1;
    if (!p->left && !p->first) { p->left = 360; p->first = -360; }
}

static void destination(struct rd *r, const char *w)
{
    static const char *const skip[] = {"stylesheet", "info", "header", "headerl", "headerr", "headerf", "footer", "footerl",
        "footerr", "footerf", "footnote", "listtable", "listoverridetable", "rsidtbl", "generator", "themedata",
        "colorschememapping", "latentstyles", "datastore", "xmlnstbl", "pgptbl", "revtbl", "userprops",
        "upr", "fldinst", "sp", "shp", "shpgrp", "pnseclvl", "fontemb", "filetbl", "private", "xe", "tc", "txe", "comment"};
    struct gstate *g = cur(r);
    if (!strcmp(w, "fonttbl")) { g->dest = DEST_FONT; r->flen = 0; r->fnum = -1; r->ffam = 0; return; }
    if (!strcmp(w, "colortbl")) { g->dest = DEST_COLOR; r->cred = r->cgreen = r->cblue = r->chave = 0; r->ccount = 0; return; }
    if (!strcmp(w, "pntext") || !strcmp(w, "listtext")) { g->dest = DEST_LIST; r->llen = 0; r->ltab = 0; return; }
    if (!strcmp(w, "pn")) { g->dest = DEST_PN; r->pn_parent = r->depth - 1; return; }
    if (!strcmp(w, "pict") && g->dest == DEST_SKIP) { if (!g->nonshp) r->rep->skipped_pictures++; return; }   /* inside a skipped part: nothing to build */
    if (!strcmp(w, "nonshppict")) { g->dest = DEST_SKIP; g->nonshp = 1; return; }   /* the fallback copy of a \shppict picture */
    if (!strcmp(w, "pict")) { pict_start(r); g->dest = DEST_PICT; return; }
    if (!strcmp(w, "object")) { obj_start(r); g->dest = DEST_BODY; return; }
    if (!strcmp(w, "result") && r->obj.active) { g->dest = DEST_RESULT; return; }
    if (!strcmp(w, "shp")) { r->rep->skipped_objects++; g->dest = DEST_SKIP; return; }
    for (unsigned i = 0; i < sizeof(skip) / sizeof(*skip); i++) if (!strcmp(w, skip[i])) { g->dest = DEST_SKIP; return; }
}

static void word(struct rd *r, const char *w, int has, int v)
{
    struct gstate *g = cur(r);
    int on = !has || v != 0;
    if (r->star) {
        r->star = 0;
        if (!strcmp(w, "pn")) { destination(r, w); return; }
        if (!strcmp(w, "shppict")) return;   /* Word 2000 and later: the picture, with a \nonshppict fallback */
        if (r->obj.active && !strcmp(w, "objclass")) { g->dest = DEST_OBJCLASS; r->obj.cls_len = 0; r->obj.cls[0] = 0; return; }
        if (r->obj.active && !strcmp(w, "objdata")) { g->dest = DEST_OBJDATA; return; }
        if (g->dest != DEST_SKIP) g->dest = DEST_SKIP;   /* ignorable destination the reader does not know */
        return;
    }
    if (g->dest == DEST_PICT) {
        struct pict_build *pb = &r->pic;
        if (!strcmp(w, "pngblip")) pb->kind = WP_PIC_PNG;
        else if (!strcmp(w, "jpegblip")) pb->kind = WP_PIC_JPEG;
        else if (!strcmp(w, "dibitmap")) pb->kind = WP_PIC_DIB;
        else if (!strcmp(w, "emfblip")) pb->kind = WP_PIC_EMF;
        else if (!strcmp(w, "wmetafile")) { pb->kind = WP_PIC_WMF; pb->mode = v; }
        else if (!strcmp(w, "macpict")) pb->kind = WP_PIC_PICT;
        else if (!strcmp(w, "wbitmap") || !strcmp(w, "pmmetafile")) pb->unsupported = 1;
        else if (!strcmp(w, "picw")) pb->w = v;
        else if (!strcmp(w, "pich")) pb->h = v;
        else if (!strcmp(w, "picwgoal")) pb->wg = v;
        else if (!strcmp(w, "pichgoal")) pb->hg = v;
        else if (!strcmp(w, "picscalex")) pb->sx = v;
        else if (!strcmp(w, "picscaley")) pb->sy = v;
        return;
    }
    if (g->dest == DEST_RESULT) { destination(r, w); return; }
    if (g->dest == DEST_PN) {
        if (!strcmp(w, "pnlvlblt") && r->pn_parent >= 0) make_bullet(&r->st[r->pn_parent].p);
        return;
    }
    if (g->dest == DEST_FONT) {
        if (!strcmp(w, "f")) { r->fnum = v; r->flen = 0; }
        else if (!strcmp(w, "froman")) r->ffam = 1;
        else if (!strcmp(w, "fmodern")) r->ffam = 2;
        else if (!strcmp(w, "fswiss") || !strcmp(w, "fnil") || !strcmp(w, "fscript") || !strcmp(w, "fdecor") ||
                 !strcmp(w, "ftech") || !strcmp(w, "fbidi")) r->ffam = 0;
        return;
    }
    if (g->dest == DEST_COLOR) {
        if (!strcmp(w, "red")) { r->cred = v; r->chave = 1; }
        else if (!strcmp(w, "green")) { r->cgreen = v; r->chave = 1; }
        else if (!strcmp(w, "blue")) { r->cblue = v; r->chave = 1; }
        return;
    }
    if (g->dest == DEST_LIST) {
        if (!strcmp(w, "tab")) r->ltab = 1;
        else if (!strcmp(w, "bullet")) emit_cp(r, 0x2022);
        else if (!strcmp(w, "u")) { emit_u(r, v); r->skip = g->uc; }
        return;
    }
    if (!strcmp(w, "u")) {
        if (g->dest == DEST_BODY && has) { emit_u(r, v); r->skip = g->uc; }
        return;
    }
    if (g->dest == DEST_SKIP) { destination(r, w); return; }   /* a nested pict or object still counts */
    if (!strcmp(w, "uc")) { g->uc = v < 0 ? 0 : v > 8 ? 8 : v; return; }
    if (!strcmp(w, "paperw") || !strcmp(w, "paperh") || !strcmp(w, "margl") ||
        !strcmp(w, "margr") || !strcmp(w, "margt") || !strcmp(w, "margb") || !strcmp(w, "landscape")) {
        struct wp_page_setup *p = &r->doc->page;
        if (!strcmp(w, "paperw")) p->paper_w = v;
        else if (!strcmp(w, "paperh")) p->paper_h = v;
        else if (!strcmp(w, "margl")) p->left = v;
        else if (!strcmp(w, "margr")) p->right = v;
        else if (!strcmp(w, "margt")) p->top = v;
        else if (!strcmp(w, "margb")) p->bottom = v;
        else p->landscape = on;
        r->doc->has_page = 1;
        return;
    }
    if (!strcmp(w, "par") || !strcmp(w, "row") || !strcmp(w, "sect")) {
        if (r->err) return;
        r->doc->paras[r->doc->npara - 1].a = g->p;
        struct wp_cattr a = attr_of(r);
        int e = wp_append(r->doc, "\n", 1, &a);
        if (e) r->err = e;
        r->last_par = 1;
    }
    else if (!strcmp(w, "line")) { body(r, "\v", 1); }
    else if (!strcmp(w, "tab") || !strcmp(w, "cell")) body(r, "\t", 1);
    else if (!strcmp(w, "pard")) { g->p = wp_default_pattr(); g->tab_align = WP_TAB_LEFT; }
    else if (!strcmp(w, "plain")) { g->fnum = -1; g->fs = 24; g->flags = 0; g->cf = 0; }
    else if (!strcmp(w, "b")) g->flags = on ? g->flags | WP_BOLD : g->flags & ~(unsigned)WP_BOLD;
    else if (!strcmp(w, "i")) g->flags = on ? g->flags | WP_ITALIC : g->flags & ~(unsigned)WP_ITALIC;
    else if (!strcmp(w, "strike")) g->flags = on ? g->flags | WP_STRIKE : g->flags & ~(unsigned)WP_STRIKE;
#ifdef CIUKI_USER_RICH
    else if (!strcmp(w, "protect")) g->flags = on ? g->flags | 16u : g->flags & ~16u;
#endif
    else if (!strcmp(w, "ul") || !strcmp(w, "uld") || !strcmp(w, "uldb") || !strcmp(w, "ulw") || !strcmp(w, "ulth") ||
             !strcmp(w, "ulwave") || !strcmp(w, "uldash") || !strcmp(w, "uldashd") || !strcmp(w, "uldashdd") || !strcmp(w, "ulhwave"))
        g->flags = on ? g->flags | WP_UNDERLINE : g->flags & ~(unsigned)WP_UNDERLINE;
    else if (!strcmp(w, "ulnone")) g->flags &= ~(unsigned)WP_UNDERLINE;
    else if (!strcmp(w, "f")) g->fnum = has ? v : -1;
    else if (!strcmp(w, "fs")) g->fs = has ? v : 24;
    else if (!strcmp(w, "cf")) g->cf = has && v >= 0 ? v : 0;
    else if (!strcmp(w, "ql")) g->p.align = WP_LEFT;
    else if (!strcmp(w, "qj")) g->p.align = WP_JUSTIFY;
    else if (!strcmp(w, "qc")) g->p.align = WP_CENTER;
    else if (!strcmp(w, "qr")) g->p.align = WP_RIGHT;
    else if (!strcmp(w, "li") || !strcmp(w, "lin")) g->p.left = v < 0 ? 0 : v > WP_INDENT_MAX ? WP_INDENT_MAX : v;
    else if (!strcmp(w, "ri") || !strcmp(w, "rin")) g->p.right = v < 0 ? 0 : v > WP_INDENT_MAX ? WP_INDENT_MAX : v;
    else if (!strcmp(w, "fi")) g->p.first = v < -WP_INDENT_MAX ? -WP_INDENT_MAX : v > WP_INDENT_MAX ? WP_INDENT_MAX : v;
    else if (!strcmp(w, "tqc")) g->tab_align = WP_TAB_CENTER;
    else if (!strcmp(w, "tqr")) g->tab_align = WP_TAB_RIGHT;
    else if (!strcmp(w, "tqdec")) g->tab_align = WP_TAB_DECIMAL;
    else if (!strcmp(w, "tql")) g->tab_align = WP_TAB_LEFT;
    else if (!strcmp(w, "tx")) {
        if (has && v > 0 && v <= WP_INDENT_MAX && g->p.ntabs < WP_TABS && (!g->p.ntabs || v > g->p.tabs[g->p.ntabs - 1])) {
            g->p.tabs[g->p.ntabs] = v;
            g->p.tab_align[g->p.ntabs++] = (uint8_t)g->tab_align;
        }
        g->tab_align = WP_TAB_LEFT;
    }
    else if (!strcmp(w, "deff")) r->deff = has ? v : 0;
    else if (!strcmp(w, "ansicpg")) { if (has && v != 1252) r->rep->unknown_charset++; }
    else if (!strcmp(w, "mac") || !strcmp(w, "pc") || !strcmp(w, "pca")) r->rep->unknown_charset++;
    else if (r->obj.active && r->depth == r->obj.depth && !strcmp(w, "objemb")) r->obj.kind = WP_OBJ_EMB;
    else if (r->obj.active && r->depth == r->obj.depth && !strcmp(w, "objlink")) r->obj.kind = WP_OBJ_LINK;
    else if (r->obj.active && r->depth == r->obj.depth && !strcmp(w, "objautlink")) r->obj.kind = WP_OBJ_AUTLINK;
    else if (r->obj.active && r->depth == r->obj.depth && !strcmp(w, "objw")) r->obj.w = v;
    else if (r->obj.active && r->depth == r->obj.depth && !strcmp(w, "objh")) r->obj.h = v;
    else if (r->obj.active && r->depth == r->obj.depth && !strcmp(w, "objscalex")) r->obj.sx = v;
    else if (r->obj.active && r->depth == r->obj.depth && !strcmp(w, "objscaley")) r->obj.sy = v;
    else if (!strcmp(w, "bullet")) body(r, "\xe2\x80\xa2", 3);
    else if (!strcmp(w, "endash")) body(r, "\xe2\x80\x93", 3);
    else if (!strcmp(w, "emdash")) body(r, "\xe2\x80\x94", 3);
    else if (!strcmp(w, "lquote")) body(r, "\xe2\x80\x98", 3);
    else if (!strcmp(w, "rquote")) body(r, "\xe2\x80\x99", 3);
    else if (!strcmp(w, "ldblquote")) body(r, "\xe2\x80\x9c", 3);
    else if (!strcmp(w, "rdblquote")) body(r, "\xe2\x80\x9d", 3);
    else if (!strcmp(w, "enspace") || !strcmp(w, "emspace") || !strcmp(w, "qmspace")) body(r, " ", 1);
    else destination(r, w);
}

static void close_group(struct rd *r)
{
    struct gstate done = *cur(r);
    int ends_pict = r->pic.active && r->depth == r->pic.depth, ends_obj = r->obj.active && r->depth == r->obj.depth;
    r->depth--;
    r->skip = 0;
    if (ends_pict) {
        struct wp_pic *p = pict_finish(r);
        if (p && r->obj.active) { wp_pic_unref(r->obj.result); r->obj.result = p; r->rep->skipped_pictures += 0; }
        else if (p) put_pic(r, p, 0);
    }
    if (ends_obj) obj_finish(r);
    if (done.dest == DEST_LIST) {
        struct gstate *g = cur(r);
        if (is_bullet(r->lbuf, r->llen)) make_bullet(&g->p);
        else {
            if (r->llen) body(r, r->lbuf, r->llen);
            if (r->ltab) body(r, "\t", 1);
        }
        r->llen = 0; r->ltab = 0;
    }
}

int wp_is_rtf(const char *buf, size_t n)
{
    return (n >= 5 && !memcmp(buf, "{\\rtf", 5)) ||
           (n >= 6 && !memcmp(buf, "{\\urtf", 6));
}

int wp_rtf_read(struct wp_doc *doc, const char *buf, size_t n, struct wp_report *rep)
{
    struct wp_report none;
    if (!rep) rep = &none;
    memset(rep, 0, sizeof(*rep));
    if (!wp_is_rtf(buf, n)) return -EINVAL;
    struct rd *r = calloc(1, sizeof(*r));
    if (!r) return -ENOMEM;
    struct wp_doc work;
    int e = wp_init(&work);
    if (e) { free(r); return e; }
    r->doc = &work; r->rep = rep; r->s = (const unsigned char *)buf; r->n = n; r->pn_parent = -1; r->deff = 0;
    for (int i = 0; i < FONT_NUMBERS; i++) r->fmap[i] = r->cmap[i] = -1;
    r->st[0] = (struct gstate){.dest=DEST_BODY, .uc=1, .fnum=-1, .fs=24, .p=wp_default_pattr()};
    while (r->i < r->n && !r->err) {
        unsigned c = r->s[r->i++];
        if (c == '{') {
            r->skip = 0;
            if (r->depth >= DEPTH - 1) { r->over++; continue; }
            r->st[r->depth + 1] = r->st[r->depth]; r->depth++;
        } else if (c == '}') {
            r->skip = 0;
            if (r->over) { r->over--; continue; }
            if (r->depth) close_group(r);
        } else if (c == '\\') {
            if (r->i >= r->n) break;
            c = r->s[r->i++];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
                char w[34]; size_t k = 0; int has = 0, neg = 0; long v = 0;
                w[k++] = (char)c;
                while (r->i < r->n && ((r->s[r->i] | 32) >= 'a' && (r->s[r->i] | 32) <= 'z')) {
                    if (k < sizeof(w) - 1) w[k++] = (char)r->s[r->i];
                    r->i++;
                }
                w[k] = 0;
                if (r->i < r->n && r->s[r->i] == '-') { neg = 1; r->i++; }
                while (r->i < r->n && r->s[r->i] >= '0' && r->s[r->i] <= '9') {
                    has = 1; if (v < (1L << 24)) v = v * 10 + (r->s[r->i] - '0');
                    r->i++;
                }
                if (neg && !has) neg = 0;
                if (neg) v = -v;
                if (r->i < r->n && r->s[r->i] == ' ') r->i++;
                if (!strcmp(w, "bin") && has && v > 0) {
                    size_t skip = (size_t)v < r->n - r->i ? (size_t)v : r->n - r->i;
                    int d = cur(r)->dest;
                    if (d == DEST_PICT || d == DEST_OBJDATA) {
                        struct blob *b = d == DEST_PICT ? &r->pic.b : &r->obj.data;
                        for (size_t k = 0; k < skip; k++) blob_put(b, r->s[r->i + k]);
                    }
                    r->i += skip;
                    continue;
                }
                word(r, w, has, (int)v);
            } else if (c == '\'') {
                int hi = r->i < r->n ? hexval(r->s[r->i]) : -1, lo = r->i + 1 < r->n ? hexval(r->s[r->i + 1]) : -1;
                if (hi >= 0 && lo >= 0) { r->i += 2; emit_cp(r, wp_cp1252((unsigned)(hi * 16 + lo))); }
            } else if (c == '\\' || c == '{' || c == '}') emit_cp(r, c);
            else if (c == '~') emit_cp(r, 0xa0);
            else if (c == '_') emit_cp(r, '-');
            else if (c == '*') r->star = 1;
            else if (c == '\r' || c == '\n') {
                if (c == '\r' && r->i < r->n && r->s[r->i] == '\n') r->i++;
                if (cur(r)->dest == DEST_BODY) word(r, "par", 0, 0);
            }
        } else if (c == '\r' || c == '\n') {
        } else if (c >= 0x80) emit_cp(r, wp_cp1252(c));
        else if (c >= 32 || c == '\t') emit_cp(r, c);
    }
    blob_free(&r->pic.b); blob_free(&r->obj.data); wp_pic_unref(r->obj.result);   /* a truncated file leaves partial pictures */
    e = r->err;
    if (work.has_page && work.page.landscape && work.page.paper_w > work.page.paper_h) {
        int w = work.page.paper_w; work.page.paper_w = work.page.paper_h; work.page.paper_h = w;
    }
    if (work.has_page && !wp_page_valid(&work.page)) work.has_page = 0;
    if (!e && r->last_par && work.len && work.text[work.len - 1] == '\n') e = wp_delete(&work, work.len - 1, work.len);
    free(r);
    if (e) { wp_free(&work); return e; }
    wp_free(doc); *doc = work;
    return 0;
}

/* ---- writer -------------------------------------------------------------------- */

struct sb { char *p; size_t n, cap; int err; unsigned col; };
static void put(struct sb *b, const char *s, size_t n)
{
    if (b->err) return;
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + n + 1) c *= 2;
        char *q = realloc(b->p, c);
        if (!q) { b->err = -ENOMEM; return; }
        b->p = q; b->cap = c;
    }
    memcpy(b->p + b->n, s, n); b->n += n; b->col += (unsigned)n;
    b->p[b->n] = 0;
}
static void puts_(struct sb *b, const char *s) { put(b, s, strlen(s)); }
static void putf(struct sb *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(struct sb *b, const char *fmt, ...)
{
    char t[96]; __builtin_va_list ap;
    __builtin_va_start(ap, fmt); int k = vsnprintf(t, sizeof(t), fmt, ap); __builtin_va_end(ap);
    if (k > 0) put(b, t, (size_t)(k < (int)sizeof(t) ? k : (int)sizeof(t) - 1));
}
static void token(struct sb *b) { if (b->col >= 200) { put(b, "\n", 1); b->col = 0; } }

static int to_cp1252(uint32_t cp)
{
    if (cp < 0x80 || (cp >= 0xa0 && cp <= 0xff)) return (int)cp;
    for (unsigned c = 0x80; c < 0xa0; c++) if (wp_cp1252(c) == cp && cp) return (int)c;
    return -1;
}
static void put_text(struct sb *b, const char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned c = (unsigned char)s[i];
        uint32_t cp; unsigned k = 1;
        if (c < 0x80) cp = c;
        else {
            k = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2;
            if (i + k > n) { k = 1; cp = 0xfffd; }
            else {
                cp = c & (0xffu >> (k + 1));
                for (unsigned j = 1; j < k; j++) cp = cp << 6 | ((unsigned char)s[i + j] & 63);
            }
        }
        i += k;
        token(b);
        if (cp == '\t') puts_(b, "\\tab ");
        else if (cp == WP_SOFT_BREAK) puts_(b, "\\line ");
        else if (cp == '\\' || cp == '{' || cp == '}') { char t[2] = {'\\', (char)cp}; put(b, t, 2); }
        else if (cp >= 32 && cp < 127) { char t = (char)cp; put(b, &t, 1); }
        else if (cp < 32) continue;
        else {
            int m = to_cp1252(cp);
            if (m >= 0) putf(b, "\\'%02x", (unsigned)m);
            else if (cp < 0x10000) putf(b, "\\u%d?", (int)(cp > 32767 ? (int)cp - 65536 : (int)cp));
            else {
                uint32_t v = cp - 0x10000, hi = 0xd800 + (v >> 10), lo = 0xdc00 + (v & 0x3ff);
                putf(b, "\\u%d?\\u%d?", (int)hi - 65536, (int)lo - 65536);
            }
        }
    }
}
static void clean_name(char *out, const char *name)
{
    size_t k = 0;
    for (; name[k] && k < 31; k++) {
        unsigned char c = (unsigned char)name[k];
        out[k] = c < 32 || c > 126 || c == ';' || c == '{' || c == '}' || c == '\\' ? ' ' : (char)c;
    }
    out[k] = 0;
}
/* Words that turn `from` into `to`, then one delimiter space when any was written. */
static void delta(struct sb *b, struct wp_cattr *from, const struct wp_cattr *to)
{
    unsigned before = (unsigned)b->n;
    if (from->font != to->font) { token(b); putf(b, "\\f%u", to->font); }
    if (from->size != to->size) { token(b); putf(b, "\\fs%u", to->size); }
    if (from->color != to->color) { token(b); putf(b, "\\cf%u", to->color); }
    static const struct { unsigned bit; const char *on, *off; } flags[] = {
        {WP_BOLD, "\\b", "\\b0"}, {WP_ITALIC, "\\i", "\\i0"}, {WP_UNDERLINE, "\\ul", "\\ulnone"}, {WP_STRIKE, "\\strike", "\\strike0"}};
    for (unsigned i = 0; i < 4; i++)
        if ((from->flags ^ to->flags) & flags[i].bit) { token(b); puts_(b, to->flags & flags[i].bit ? flags[i].on : flags[i].off); }
#ifdef CIUKI_USER_RICH
    if ((from->flags ^ to->flags) & 16u) { token(b); puts_(b, to->flags & 16u ? "\\protect" : "\\protect0"); }
#endif
    if (b->n != before) put(b, " ", 1);
    *from = *to;
}

static void put_hex(struct sb *b, const uint8_t *p, size_t n)
{
    static const char digits[] = "0123456789abcdef";
    char line[130];
    for (size_t i = 0; i < n;) {
        size_t k = 0;
        for (; i < n && k < 128; i++) { line[k++] = digits[p[i] >> 4]; line[k++] = digits[p[i] & 15]; }
        line[k++] = '\n';
        put(b, line, k);
    }
    b->col = 0;
}
/* One \pict group for a picture's bytes (its own, or the result picture of an object). */
static void put_picture(struct sb *b, const struct wp_pic *p)
{
    static const char *const kinds[] = {"", "\\pngblip", "\\jpegblip", "\\dibitmap0", "\\wmetafile8", "\\emfblip", "\\macpict"};
    int gw = p->goalw, gh = p->goalh;
    if (gw <= 0 || gh <= 0) { gw = p->pw ? (int)p->pw * 15 : 1440; gh = p->ph ? (int)p->ph * 15 : 1440; }
    unsigned pw = p->pw, ph = p->ph;
    if (p->kind == WP_PIC_WMF || p->kind == WP_PIC_EMF || p->kind == WP_PIC_PICT) { pw = (unsigned)((int64_t)gw * 2540 / 1440); ph = (unsigned)((int64_t)gh * 2540 / 1440); }
    else if (!pw || !ph) { pw = (unsigned)gw / 15; ph = (unsigned)gh / 15; }
    if (p->kind == WP_PIC_WMF) {
        putf(b, "{\\pict\\wmetafile%d\\picw%d\\pich%d\\picwgoal%d\\pichgoal%d", p->meta_mode,
             p->meta_x ? p->meta_x : (int)pw, p->meta_y ? p->meta_y : (int)ph, gw, gh);
    } else putf(b, "{\\pict%s\\picw%u\\pich%u\\picwgoal%d\\pichgoal%d", kinds[p->kind], pw, ph, gw, gh);
    if (p->scalex != 100) putf(b, "\\picscalex%u", p->scalex);
    if (p->scaley != 100) putf(b, "\\picscaley%u", p->scaley);
    put(b, "\n", 1);
    put_hex(b, p->data, p->len);
    puts_(b, "}");
}
static void write_pic(struct sb *b, const struct wp_pic *p)
{
    if (!p->objkind) { if (p->kind && p->len) put_picture(b, p); return; }
    int gw = p->goalw > 0 ? p->goalw : 1440, gh = p->goalh > 0 ? p->goalh : 720;
    char cls[32]; clean_name(cls, p->cls);
    putf(b, "{\\object%s{\\*\\objclass %s}\\objw%d\\objh%d", p->objkind == WP_OBJ_LINK ? "\\objlink" : p->objkind == WP_OBJ_AUTLINK ? "\\objautlink" : "\\objemb", cls, gw, gh);  /* l10n-ignore */
    if (p->objlen) {
        puts_(b, "{\\*\\objdata\n");
        /* RTF's counted binary form keeps a full PCM media object within the
         * existing document limit; the reader already handles \\bin payloads. */
        if(!strcmp(p->cls,"CiukiOS.Media.1")){putf(b,"\\bin%u ",p->objlen);put(b,(const char *)p->objdata,p->objlen);}
        else put_hex(b,p->objdata,p->objlen);
        puts_(b, "}");
    }
    if (p->kind && p->len) { puts_(b, "{\\result "); put_picture(b, p); puts_(b, "}"); }
    puts_(b, "}");
}

int wp_rtf_write(const struct wp_doc *d, char **out, size_t *len)
{
    *out = NULL; *len = 0;
    if (d->has_page && !wp_page_valid(&d->page)) return -EINVAL;
    struct sb b = {0};
    unsigned symbol = d->nfonts;
    puts_(&b, "{\\rtf1\\ansi\\ansicpg1252\\deff0\\deflang1033\n{\\fonttbl");
    for (unsigned i = 0; i < d->nfonts; i++) {
        char name[32]; clean_name(name, d->fonts[i].name);
        putf(&b, "{\\f%u\\%s\\fcharset0 %s;}", i, d->fonts[i].family == WP_SERIF ? "froman" : d->fonts[i].family == WP_MONO ? "fmodern" : "fswiss", name);  /* l10n-ignore */
    }
    putf(&b, "{\\f%u\\fnil\\fcharset2 Symbol;}}\n{\\colortbl ;", symbol);  /* l10n-ignore */
    for (unsigned i = 1; i < d->ncolors; i++)
        putf(&b, "\\red%u\\green%u\\blue%u;", (d->colors[i] >> 16) & 255, (d->colors[i] >> 8) & 255, d->colors[i] & 255);
    puts_(&b, "}\n\\viewkind4\\uc1 ");
    if (d->has_page) {
        const struct wp_page_setup *p = &d->page;
        putf(&b, "\\paperw%d\\paperh%d\\margl%d\\margr%d\\margt%d\\margb%d",
             p->landscape ? p->paper_h : p->paper_w, p->landscape ? p->paper_w : p->paper_h,
             p->left, p->right, p->top, p->bottom);
        if (p->landscape) puts_(&b, "\\landscape");
        puts_(&b, "\n");
    }
    struct wp_cattr now = {0, 0, 0, 0, 24, 0};
    unsigned ri = 0; size_t roff = 0, at = 0;
    for (unsigned p = 0; p < d->npara; p++) {
        const struct wp_pattr *a = &d->paras[p].a;
        size_t plen = d->paras[p].len, tl = p + 1 < d->npara ? plen - 1 : plen;
        puts_(&b, "\\pard");
        if (a->bullet) putf(&b, "{\\pntext\\f%u\\'B7\\tab}{\\*\\pn\\pnlvlblt\\pnf%u\\pnindent0{\\pntxtb\\'B7}}", symbol, symbol);
        if (a->align == WP_CENTER) puts_(&b, "\\qc"); else if (a->align == WP_RIGHT) puts_(&b, "\\qr"); else if (a->align == WP_JUSTIFY) puts_(&b, "\\qj");
        if (a->first) putf(&b, "\\fi%d", (int)a->first);
        if (a->left) putf(&b, "\\li%d", (int)a->left);
        if (a->right) putf(&b, "\\ri%d", (int)a->right);
        for (unsigned t = 0; t < a->ntabs; t++) {
            static const char *const align[] = {"", "\\tqc", "\\tqr", "\\tqdec"};
            putf(&b, "%s\\tx%d", align[a->tab_align[t] <= WP_TAB_DECIMAL ? a->tab_align[t] : 0], (int)a->tabs[t]);
        }
        put(&b, " ", 1);
        size_t left = tl;
        while (left) {
            while (ri < d->nruns && roff == d->runs[ri].len) { ri++; roff = 0; }
            if (ri >= d->nruns) break;
            size_t take = d->runs[ri].len - roff;
            if (take > left) take = left;
            if (d->runs[ri].a.pic) {   /* a picture: whole U+FFFC characters, each written as its own group */
                struct wp_cattr plain = d->runs[ri].a; plain.pic = 0;
                delta(&b, &now, &plain);
                const struct wp_pic *pic = d->runs[ri].a.pic <= d->npics ? d->pics[d->runs[ri].a.pic - 1] : NULL;
                for (size_t k = 0; k + WP_PIC_MARK_LEN <= take; k += WP_PIC_MARK_LEN) if (pic) write_pic(&b, pic);
            } else {
                delta(&b, &now, &d->runs[ri].a);
                put_text(&b, d->text + at, take);
            }
            at += take; roff += take; left -= take;
        }
        if (p + 1 < d->npara) {   /* the paragraph mark carries a character format too */
            while (ri < d->nruns && roff == d->runs[ri].len) { ri++; roff = 0; }
            if (ri < d->nruns) { delta(&b, &now, &d->runs[ri].a); roff++; }
            at++;
        }
        puts_(&b, "\\par\n"); b.col = 0;
    }
    puts_(&b, "}\n");
    if (b.err) { free(b.p); return b.err; }
    *out = b.p; *len = b.n;
    return 0;
}

/* ---- plain text ---------------------------------------------------------------- */

/* Microsoft CP850 DOS Latin-1 mapping (Unicode MAPPINGS/VENDORS/MICSFT/PC/CP850.TXT).
 * DOS text has no signature: the Open filter must select its code page. */
static const uint16_t dos850[128] = {
    0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7,
    0x00ea, 0x00eb, 0x00e8, 0x00ef, 0x00ee, 0x00ec, 0x00c4, 0x00c5,
    0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9,
    0x00ff, 0x00d6, 0x00dc, 0x00f8, 0x00a3, 0x00d8, 0x00d7, 0x0192,
    0x00e1, 0x00ed, 0x00f3, 0x00fa, 0x00f1, 0x00d1, 0x00aa, 0x00ba,
    0x00bf, 0x00ae, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00c1, 0x00c2, 0x00c0,
    0x00a9, 0x2563, 0x2551, 0x2557, 0x255d, 0x00a2, 0x00a5, 0x2510,
    0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x00e3, 0x00c3,
    0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x00a4,
    0x00f0, 0x00d0, 0x00ca, 0x00cb, 0x00c8, 0x0131, 0x00cd, 0x00ce,
    0x00cf, 0x2518, 0x250c, 0x2588, 0x2584, 0x00a6, 0x00cc, 0x2580,
    0x00d3, 0x00df, 0x00d4, 0x00d2, 0x00f5, 0x00d5, 0x00b5, 0x00fe,
    0x00de, 0x00da, 0x00db, 0x00d9, 0x00fd, 0x00dd, 0x00af, 0x00b4,
    0x00ad, 0x00b1, 0x2017, 0x00be, 0x00b6, 0x00a7, 0x00f7, 0x00b8,
    0x00b0, 0x00a8, 0x00b7, 0x00b9, 0x00b3, 0x00b2, 0x25a0, 0x00a0,
};

int wp_text_read_as(struct wp_doc *d, const char *buf, size_t n, enum wp_text_encoding encoding)
{
    if (encoding < WP_TEXT_AUTO || encoding > WP_TEXT_DOS) return -EINVAL;
    const unsigned char *s = (const unsigned char *)buf;
    int wide = n >= 2 && ((s[0] == 0xff && s[1] == 0xfe) || (s[0] == 0xfe && s[1] == 0xff));
    int be = wide && s[0] == 0xfe;
    if (wide) encoding = WP_TEXT_UTF16;
    size_t skip = wide ? 2 : n >= 3 && !memcmp(buf, "\xef\xbb\xbf", 3) ? 3 : 0;
    s += skip; n -= skip;
    if (encoding == WP_TEXT_UTF16 && (n & 1)) return -EILSEQ;
    struct sb conv = {0};
    if (encoding == WP_TEXT_UTF16 || encoding == WP_TEXT_DOS) {
        for (size_t i = 0; i < n;) {
            uint32_t cp;
            if (encoding == WP_TEXT_DOS) { unsigned ch = s[i++]; cp = ch < 128 ? ch : dos850[ch - 128]; }
            else {
                cp = be ? (unsigned)s[i] << 8 | s[i + 1] : s[i] | (unsigned)s[i + 1] << 8; i += 2;
                if (cp >= 0xd800 && cp <= 0xdbff) {
                    if (n - i < 2) { free(conv.p); return -EILSEQ; }
                    unsigned lo = be ? (unsigned)s[i] << 8 | s[i + 1] : s[i] | (unsigned)s[i + 1] << 8;
                    if (lo < 0xdc00 || lo > 0xdfff) { free(conv.p); return -EILSEQ; }
                    cp = 0x10000 + ((cp - 0xd800) << 10) + lo - 0xdc00; i += 2;
                } else if (cp >= 0xdc00 && cp <= 0xdfff) { free(conv.p); return -EILSEQ; }
            }
            char one[4]; unsigned k = wp_utf8_put(one, cp); put(&conv, one, k);
            if (conv.err || conv.n > WP_LIMIT * 2u) { int e = conv.err ? conv.err : -EFBIG; free(conv.p); return e; }
        }
    } else {
        int utf8 = 1;
        for (size_t i = 0; i < n && utf8;) {
            unsigned c = s[i], k = c < 0x80 ? 1 : c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
            if (!k || n - i < k) { utf8 = 0; break; }
            for (unsigned j = 1; j < k; j++) if ((s[i + j] & 0xc0) != 0x80) utf8 = 0;
            if (k > 1 && ((c == 0xe0 && s[i+1] < 0xa0) || (c == 0xed && s[i+1] >= 0xa0) ||
                          (c == 0xf0 && s[i+1] < 0x90) || (c == 0xf4 && s[i+1] >= 0x90))) utf8 = 0;
            i += k;
        }
        if (!utf8 && encoding == WP_TEXT_UTF8) return -EILSEQ;
        for (size_t i = 0; i < n; i++) {
            if (utf8) put(&conv, (const char *)s + i, 1);
            else { char one[4]; unsigned k = wp_utf8_put(one, wp_cp1252(s[i]) ? wp_cp1252(s[i]) : (s[i] ? 0xfffd : 0)); put(&conv, one, k); }
        }
        encoding = WP_TEXT_UTF8; /* Existing ANSI input is saved as lossless UTF-8. */
    }
    char *text = NULL; size_t len = 0;
    int e = conv.err ? conv.err : wp_sanitize(conv.p ? conv.p : "", conv.n, &text, &len);
    free(conv.p);
    if (e) return e;
    if (len > WP_LIMIT) { free(text); return -EFBIG; }
    struct wp_doc work;
    e = wp_init(&work);
    if (!e) { struct wp_cattr a = wp_default_cattr(); e = wp_append(&work, text, len, &a); }
    free(text);
    if (e) { wp_free(&work); return e; }
    work.text_encoding = encoding;
    wp_free(d); *d = work;
    return 0;
}
int wp_text_read(struct wp_doc *d, const char *buf, size_t n)
{ return wp_text_read_as(d, buf, n, WP_TEXT_AUTO); }

int wp_text_write(const struct wp_doc *d, char **out, size_t *len, int crlf)
{
    size_t extra = 0;
    if (crlf) for (size_t i = 0; i < d->len; i++) extra += d->text[i] == '\n' || d->text[i] == WP_SOFT_BREAK;
    char *o = malloc(d->len + extra + 1);
    if (!o) return -ENOMEM;
    size_t w = 0;
    for (size_t i = 0; i < d->len; i++) {
        char c = d->text[i];
        if ((unsigned char)c == 0xef && i + 2 < d->len && !memcmp(d->text + i, WP_PIC_MARK, WP_PIC_MARK_LEN)) { i += 2; continue; }   /* pictures are not text */
        if (c == WP_SOFT_BREAK) c = '\n';
        if (c == '\n' && crlf) o[w++] = '\r';
        o[w++] = c;
    }
    o[w] = 0; *out = o; *len = w;
    return 0;
}

int wp_text_write_as(const struct wp_doc *d, char **out, size_t *len, int crlf, enum wp_text_encoding encoding)
{
    *out = NULL; *len = 0;
    if (encoding < WP_TEXT_AUTO || encoding > WP_TEXT_DOS) return -EINVAL;
    if (encoding == WP_TEXT_AUTO || encoding == WP_TEXT_UTF8) return wp_text_write(d, out, len, crlf);
    char *plain = NULL; size_t n = 0;
    int e = wp_text_write(d, &plain, &n, crlf);
    if (e) return e;
    struct sb b = {0};
    if (encoding == WP_TEXT_UTF16) put(&b, "\xff\xfe", 2);
    for (size_t i = 0; i < n && !b.err;) {
        unsigned c = (unsigned char)plain[i++]; uint32_t cp = c;
        unsigned k = c < 128 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (k) { cp = c & (0x7fu >> k); for (unsigned j = 0; j < k; j++) cp = cp << 6 | ((unsigned char)plain[i++] & 63); }
        if (encoding == WP_TEXT_DOS) {
            int ch = cp < 128 ? (int)cp : -1;
            for (unsigned j = 0; ch < 0 && j < 128; j++) if (dos850[j] == cp) ch = (int)j + 128;
            if (ch < 0) { b.err = -EILSEQ; break; }
            char byte = (char)ch; put(&b, &byte, 1);
        } else {
            uint16_t hi = (uint16_t)cp, lo = 0; unsigned bytes = 2;
            if (cp > 0xffff) { cp -= 0x10000; hi = (uint16_t)(0xd800 | cp >> 10); lo = (uint16_t)(0xdc00 | (cp & 1023)); bytes = 4; }
            char pair[4] = {(char)hi, (char)(hi >> 8), (char)lo, (char)(lo >> 8)}; put(&b, pair, bytes);
        }
    }
    free(plain);
    if (b.err) { free(b.p); return b.err; }
    if (!b.p) { b.p = calloc(1, 1); if (!b.p) return -ENOMEM; }
    *out = b.p; *len = b.n; return 0;
}
