/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: LE (linear executable) VxD files, as le.h describes. */
#include "le.h"
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }
static void wr32(uint8_t *p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }
static int fail(const char **why, const char *reason) { if (why) *why = reason; return 0; }
/* [offset, offset+bytes) inside the file. */
static bool inside(const struct le_info *l, uint32_t offset, uint32_t bytes)
{ return offset <= l->file_size && bytes <= l->file_size - offset; }
static uint32_t align_page(uint32_t v) { return (v + 4095u) & ~4095u; }

bool le_is(const void *file, uint32_t bytes)
{
    const uint8_t *f = file;
    if (!f || bytes < 0x40 || f[0] != 'M' || f[1] != 'Z') return false;
    uint32_t h = rd32(f + 0x3c);
    return h >= 0x40 && h <= bytes && bytes - h >= 2 && f[h] == 'L' && f[h + 1] == 'E';
}

/* The object a page-map index (1-based) belongs to, 0 when none. */
static unsigned page_object(const struct le_info *l, uint32_t page)
{
    for (unsigned i = 0; i < l->objects; i++) {
        const struct le_object *o = &l->object[i];
        if (page >= o->first_page && page - o->first_page < o->pages) return i + 1;
    }
    return 0;
}

/* Entry ordinal -> (object, offset). Only 32-bit entries resolve; 0 when the
 * ordinal is absent, of another type or the table is malformed. */
static int entry_lookup(const struct le_info *l, uint32_t ordinal, unsigned *object, uint32_t *offset)
{
    const uint8_t *f = l->file;
    uint32_t at = l->entry_table, next = 1;
    for (unsigned bundles = 0; bundles < 65536u; bundles++) {
        if (!inside(l, at, 1)) return 0;
        uint8_t count = f[at];
        if (!count) return 0;
        if (!inside(l, at, 2)) return 0;
        uint8_t type = f[at + 1];
        at += 2;
        if (type == 0) { next += count; continue; }
        if (!inside(l, at, 2)) return 0;
        uint16_t obj = rd16(f + at);
        at += 2;
        uint32_t size = type == 1 ? 3u : type == 2 ? 5u : type == 3 ? 5u : type == 4 ? 7u : 0u;
        if (!size || !inside(l, at, size * count)) return 0;
        if (ordinal >= next && ordinal - next < count) {
            if (type != 3) return 0;
            const uint8_t *e = f + at + (ordinal - next) * 5u;
            *object = obj;
            *offset = rd32(e + 1);
            return 1;
        }
        next += count;
        at += size * count;
        if (next > 65535u) return 0;
    }
    return 0;
}

/* Name tables: length-prefixed names each followed by a 16-bit ordinal,
 * ended by a zero length. find: the name of ordinal (copied, bounded). */
static int name_of(const struct le_info *l, uint32_t at, uint32_t end, uint16_t ordinal, char *out, size_t cap)
{
    const uint8_t *f = l->file;
    for (unsigned n = 0; n < 65536u; n++) {
        if (at >= end || !inside(l, at, 1)) return 0;
        uint8_t len = f[at];
        if (!len) return 0;
        if (!inside(l, at, 3u + len) || at + 3u + len > end) return 0;
        if (rd16(f + at + 1 + len) == ordinal) {
            if ((size_t)len >= cap) return 0;
            memcpy(out, f + at + 1, len);
            out[len] = 0;
            for (size_t i = 0; i < len; i++) if ((unsigned char)out[i] < 32 || (unsigned char)out[i] > 126) return 0;
            return 1;
        }
        at += 3u + len;
    }
    return 0;
}

/* One fixup record, decoded. */
struct record {
    uint8_t source, flags;
    unsigned type;               /* target type (flags & 3) */
    uint32_t object, offset, add;/* internal target / entry ordinal in object */
    uint32_t list_at, count;     /* source offsets: count 16-bit signed values at list_at, or the single one */
    int16_t single;
};
/* Decode the record at *at, bounded by end. */
static int record_read(const struct le_info *l, uint32_t *at, uint32_t end, struct record *r)
{
    const uint8_t *f = l->file;
    uint32_t o = *at;
#define NEED(n) do { if ((n) > end - o || o > end) return 0; } while (0)
    NEED(2);
    r->source = f[o]; r->flags = f[o + 1]; o += 2;
    r->type = r->flags & 3u; r->add = 0; r->offset = 0; r->object = 0;
    if (r->flags & 0x08) return 0;           /* internal chaining: LX only */
    if (r->source & 0x20) { NEED(1); r->count = f[o]; o += 1; if (!r->count) return 0; }
    else { NEED(2); r->count = 1; r->single = (int16_t)rd16(f + o); o += 2; }
    if (r->type == 0 || r->type == 1 || r->type == 2) {
        if (r->flags & 0x40) { NEED(2); r->object = rd16(f + o); o += 2; }
        else { NEED(1); r->object = f[o]; o += 1; }
        if (r->type == 0) {
            if ((r->source & 0x0f) != 0x02) {
                if (r->flags & 0x10) { NEED(4); r->offset = rd32(f + o); o += 4; }
                else { NEED(2); r->offset = rd16(f + o); o += 2; }
            }
        } else if (r->type == 1) {
            if (r->flags & 0x80) { NEED(1); o += 1; }
            else if (r->flags & 0x10) { NEED(4); o += 4; }
            else { NEED(2); o += 2; }
        } else {
            if (r->flags & 0x10) { NEED(4); o += 4; }
            else { NEED(2); o += 2; }
        }
    } else {
        if (r->flags & 0x40) { NEED(2); r->object = rd16(f + o); o += 2; }
        else { NEED(1); r->object = f[o]; o += 1; }
    }
    if (r->flags & 0x04) {
        if (r->flags & 0x20) { NEED(4); r->add = rd32(f + o); o += 4; }
        else { NEED(2); r->add = rd16(f + o); o += 2; }
    }
    if (r->source & 0x20) { r->list_at = o; NEED(2u * r->count); o += 2u * r->count; }
#undef NEED
    *at = o;
    return 1;
}
static int16_t record_source(const struct le_info *l, const struct record *r, uint32_t i)
{ return (r->source & 0x20) ? (int16_t)rd16(l->file + r->list_at + 2u * i) : r->single; }

/* Resolve a record of a loaded object's page to its target RVA. */
static int record_target(const struct le_info *l, const struct record *r, uint32_t *rva, const char **why)
{
    unsigned object; uint32_t offset;
    if (r->type == 1 || r->type == 2) return fail(why, "le-fixup-import");
    if (r->source & 0x10) return fail(why, "le-fixup-alias");
    unsigned kind = r->source & 0x0f;
    if (kind != 0x07 && kind != 0x08) return fail(why, "le-fixup-source-type");
    if (r->type == 0) { object = r->object; offset = r->offset; }
    else if (!entry_lookup(l, r->object, &object, &offset)) return fail(why, "le-fixup-entry");
    if (!object || object > l->objects) return fail(why, "le-fixup-target-object");
    const struct le_object *t = &l->object[object - 1];
    if (!t->loaded) return fail(why, "le-fixup-real-mode-target");
    /* Any 32-bit target offset: the linker folds displacements into it
     * (Windows 98 SE lpt.vxd: FFFFFF40h, dosmgr.vxd: 400000h); the value is
     * the object's address plus it, modulo 2^32, as VMM computes it. */
    *rva = t->rva + offset + ((r->flags & 0x04) ? r->add : 0u);
    return 1;
}

/* Walk every fixup record; for records in pages of loaded objects call
 * apply (NULL: validation and counting only). */
static int fixups_walk(const struct le_info *l, int (*apply)(void *, const struct le_object *, uint32_t dest, unsigned kind, uint32_t target),
                       void *ctx, uint32_t *count, const char **why)
{
    const uint8_t *f = l->file;
    uint32_t total = 0;
    for (uint32_t page = 1; page <= l->pages; page++) {
        uint32_t a = rd32(f + l->fixup_pages + 4u * (page - 1)), b = rd32(f + l->fixup_pages + 4u * page);
        if (a > b || b > l->fixup_end - l->fixup_records) return fail(why, "le-fixup-page-table");
        uint32_t at = l->fixup_records + a, end = l->fixup_records + b;
        unsigned owner = page_object(l, page);
        if (!owner && at != end) return fail(why, "le-fixup-orphan-page");
        const struct le_object *o = owner ? &l->object[owner - 1] : 0;
        while (at < end) {
            struct record r;
            if (!record_read(l, &at, end, &r)) return fail(why, "le-fixup-record");
            if (!o || !o->loaded) continue;
            uint32_t target;
            if (!record_target(l, &r, &target, why)) return 0;
            uint32_t page_base = (page - o->first_page) * l->page_size;
            for (uint32_t i = 0; i < r.count; i++) {
                int32_t at_object = (int32_t)page_base + record_source(l, &r, i);
                if (at_object < 0 || (uint32_t)at_object > o->span || o->span - (uint32_t)at_object < 4u)
                    return fail(why, "le-fixup-source-offset");
                if (total == UINT32_MAX) return fail(why, "le-fixup-count");
                total++;
                if (apply && !apply(ctx, o, o->rva + (uint32_t)at_object, r.source & 0x0f, target))
                    return fail(why, "le-fixup-refused");
            }
        }
    }
    if (count) *count = total;
    return 1;
}

int le_parse(struct le_info *l, const void *file, uint32_t bytes, uint32_t rva_base, const char **why)
{
    if (!l) return fail(why, "le-arguments");
    memset(l, 0, sizeof(*l));
    if (!le_is(file, bytes)) return fail(why, "le-not-le");
    if (rva_base & 4095u || rva_base > LE_IMAGE_MAX) return fail(why, "le-arguments");
    const uint8_t *f = file;
    l->file = f; l->file_size = bytes;
    uint32_t h = rd32(f + 0x3c);
    l->header = h;
    if (!inside(l, h, 0xc4)) return fail(why, "le-header-truncated");
    const uint8_t *x = f + h;
    if (x[2] || x[3] || rd32(x + 4)) return fail(why, "le-byte-order-or-level");
    l->cpu = rd16(x + 8); l->os = rd16(x + 10);
    if (l->cpu < 2 || l->cpu > 4) return fail(why, "le-cpu");
    if (l->os != 4) return fail(why, "le-not-windows-386");
    l->module_flags = rd32(x + 0x10);
    uint32_t type = l->module_flags & 0x38000u;
    if (type != LE_MODULE_STATIC_VXD && type != LE_MODULE_DYNAMIC_VXD) return fail(why, "le-not-vxd");
    l->pages = rd32(x + 0x14);
    l->page_size = rd32(x + 0x28);
    l->last_page_bytes = rd32(x + 0x2c);
    if (l->page_size < LE_PAGE_MIN || l->page_size > LE_PAGE_MAX || (l->page_size & (l->page_size - 1)))
        return fail(why, "le-page-size");
    if (!l->pages || l->pages > LE_IMAGE_MAX / l->page_size) return fail(why, "le-page-count");
    if (!l->last_page_bytes || l->last_page_bytes > l->page_size) return fail(why, "le-last-page");
    uint32_t objtab = rd32(x + 0x40), objects = rd32(x + 0x44), page_map = rd32(x + 0x48);
    uint32_t restab = rd32(x + 0x58), enttab = rd32(x + 0x5c), directives = rd32(x + 0x64);
    uint32_t fpt = rd32(x + 0x68), frt = rd32(x + 0x6c), imports = rd32(x + 0x74);
    uint32_t loader = rd32(x + 0x38), fixup_size = rd32(x + 0x30);
    l->data_pages = rd32(x + 0x80);
    l->nonresident_names = rd32(x + 0x88); l->nonresident_bytes = rd32(x + 0x8c);
    l->device_id = rd16(x + 0xc0); l->ddk_version = rd16(x + 0xc2);
    if (!objects || objects > LE_OBJECTS_MAX) return fail(why, "le-object-count");
    if (directives) return fail(why, "le-module-directives");
    if (imports) return fail(why, "le-import-modules");
    /* Every table lies after the header, inside the file. */
    if (objtab > bytes - h || !inside(l, h + objtab, 24u * objects)) return fail(why, "le-object-table");
    if (page_map > bytes - h || !inside(l, h + page_map, 4u * l->pages)) return fail(why, "le-page-map");
    if (fpt > bytes - h || !inside(l, h + fpt, 4u * (l->pages + 1u))) return fail(why, "le-fixup-page-table");
    if (frt > bytes - h || !inside(l, h + frt, 0)) return fail(why, "le-fixup-record-table");
    if (restab > bytes - h || enttab > bytes - h) return fail(why, "le-name-or-entry-table");
    if (loader > bytes || fixup_size > bytes) return fail(why, "le-section-size");
    l->page_map = h + page_map; l->fixup_pages = h + fpt; l->fixup_records = h + frt;
    l->entry_table = h + enttab; l->resident_names = h + restab;
    /* The record table ends where the last page's records end. */
    uint32_t last = rd32(f + l->fixup_pages + 4u * l->pages);
    if (!inside(l, l->fixup_records, last)) return fail(why, "le-fixup-record-table");
    l->fixup_end = l->fixup_records + last;
    if (l->nonresident_bytes && !inside(l, l->nonresident_names, l->nonresident_bytes))
        return fail(why, "le-nonresident-names");
    /* Data pages: the map's page numbers index them; the file holds each. */
    if (l->data_pages > bytes) return fail(why, "le-data-pages");
    for (uint32_t i = 0; i < l->pages; i++) {
        const uint8_t *m = f + l->page_map + 4u * i;
        uint32_t number = (uint32_t)m[0] << 16 | (uint32_t)m[1] << 8 | m[2];
        uint8_t kind = m[3];
        if (kind == 3) continue;                         /* zero-filled */
        if (kind != 0) return fail(why, "le-page-type");
        if (!number || number > l->pages) return fail(why, "le-page-number");
        uint32_t size = number == l->pages ? l->last_page_bytes : l->page_size;
        uint64_t offset = (uint64_t)l->data_pages + (uint64_t)(number - 1u) * l->page_size;
        if (offset > bytes || size > bytes - offset) return fail(why, "le-page-truncated");
    }
    /* Objects: 32-bit ones are laid out, each page-aligned, in order. */
    l->objects = objects;
    uint32_t rva = rva_base;
    bool executable = false;
    for (unsigned i = 0; i < objects; i++) {
        const uint8_t *e = f + h + objtab + 24u * i;
        struct le_object *o = &l->object[i];
        o->virtual_size = rd32(e); o->flags = rd32(e + 8); o->first_page = rd32(e + 12); o->pages = rd32(e + 16);
        if (o->virtual_size > LE_IMAGE_MAX) return fail(why, "le-object-size");
        if (o->pages) {
            if (!o->first_page || o->first_page > l->pages || o->pages > l->pages - o->first_page + 1u)
                return fail(why, "le-object-pages");
            for (unsigned j = 0; j < i; j++) {
                const struct le_object *p = &l->object[j];
                if (p->pages && o->first_page < p->first_page + p->pages && p->first_page < o->first_page + o->pages)
                    return fail(why, "le-object-pages-overlap");
            }
        }
        uint32_t pages_bytes = o->pages * l->page_size;
        if (pages_bytes > LE_IMAGE_MAX) return fail(why, "le-object-size");
        o->loaded = (o->flags & LE_OBJ_BIG) && !(o->flags & LE_OBJ_RESOURCE);
        if (!o->loaded) continue;
        uint32_t span = align_page(o->virtual_size > pages_bytes ? o->virtual_size : pages_bytes);
        if (!span) span = 4096u;
        if (span > LE_IMAGE_MAX - rva) return fail(why, "le-image-size");
        o->rva = rva; o->span = span; rva += span;
        if (o->flags & LE_OBJ_EXEC) executable = true;
    }
    if (!executable) return fail(why, "le-no-code");
    l->image_size = rva;
    /* Names: the module (resident ordinal 0) and the ordinal-1 export. */
    if (!name_of(l, l->resident_names, l->entry_table > l->resident_names ? l->entry_table : bytes, 0, l->module, sizeof(l->module)))
        return fail(why, "le-module-name");
    if (l->nonresident_bytes &&
        !name_of(l, l->nonresident_names, l->nonresident_names + l->nonresident_bytes, 1, l->ddb_export, sizeof(l->ddb_export)))
        l->ddb_export[0] = 0;
    /* The DDB: export ordinal 1, a 32-bit entry in a loaded object. */
    unsigned object; uint32_t offset;
    if (!entry_lookup(l, 1, &object, &offset)) return fail(why, "le-no-ddb");
    if (!object || object > objects || !l->object[object - 1].loaded) return fail(why, "le-ddb-object");
    if (offset > l->object[object - 1].span || l->object[object - 1].span - offset < 0x38u) return fail(why, "le-ddb-bounds");
    l->ddb_object = object; l->ddb_rva = l->object[object - 1].rva + offset;
    /* Every fixup record parses; those of loaded objects resolve. */
    if (!fixups_walk(l, 0, 0, &l->fixups, why)) return 0;
    return 1;
}

struct apply_state {
    uint8_t *image; uint32_t base;
    int (*each)(void *, uint32_t, enum le_fixup_kind, uint32_t);
    void *ctx;
};
static int apply(void *ctx, const struct le_object *o, uint32_t dest, unsigned kind, uint32_t target)
{
    (void)o;
    struct apply_state *s = ctx;
    uint32_t value = s->base + target;
    if (kind == 0x08) value -= s->base + dest + 4u;
    wr32(s->image + dest, value);
    return !s->each || !s->each(s->ctx, dest, kind == 0x08 ? LE_FIXUP_RELATIVE32 : LE_FIXUP_ABSOLUTE32, target);
}

int le_load(const struct le_info *l, uint8_t *image, uint32_t image_bytes, uint32_t base,
            int (*each)(void *, uint32_t, enum le_fixup_kind, uint32_t), void *ctx, const char **why)
{
    if (!l || !l->file || !image || image_bytes < l->image_size) return fail(why, "le-arguments");
    const uint8_t *f = l->file;
    for (unsigned i = 0; i < l->objects; i++) {
        const struct le_object *o = &l->object[i];
        if (!o->loaded) continue;
        memset(image + o->rva, 0, o->span);
        for (uint32_t k = 0; k < o->pages; k++) {
            const uint8_t *m = f + l->page_map + 4u * (o->first_page - 1u + k);
            uint32_t number = (uint32_t)m[0] << 16 | (uint32_t)m[1] << 8 | m[2];
            if (m[3] == 3) continue;
            uint32_t size = number == l->pages ? l->last_page_bytes : l->page_size;
            memcpy(image + o->rva + k * l->page_size, f + l->data_pages + (number - 1u) * l->page_size, size);
        }
    }
    struct apply_state s = { image, base, each, ctx };
    return fixups_walk(l, apply, &s, 0, why);
}

unsigned le_object_at(const struct le_info *l, uint32_t rva)
{
    for (unsigned i = 0; l && i < l->objects; i++) {
        const struct le_object *o = &l->object[i];
        if (o->loaded && rva >= o->rva && rva - o->rva < o->span) return i + 1;
    }
    return 0;
}

int le_ddb(const struct le_info *l, const uint8_t *image, uint32_t base, struct le_ddb *d, const char **why)
{
    if (!l || !image || !d || !l->ddb_rva) return fail(why, "le-arguments");
    const uint8_t *p = image + l->ddb_rva;
    const struct le_object *o = &l->object[l->ddb_object - 1];
    memset(d, 0, sizeof(*d));
    d->sdk_version = rd16(p + 4); d->device_id = rd16(p + 6); d->major = p[8]; d->minor = p[9];
    uint32_t size = d->sdk_version >= 0x400 ? 0x50u : 0x38u;
    if (o->rva + o->span - l->ddb_rva < size) return fail(why, "le-ddb-bounds");
    memcpy(d->name, p + 12, 8); d->name[8] = 0;
    for (int i = 7; i >= 0 && d->name[i] == ' '; i--) d->name[i] = 0;
    for (unsigned i = 0; d->name[i]; i++) if ((unsigned char)d->name[i] < 32 || (unsigned char)d->name[i] > 126) return fail(why, "le-ddb-name");
    d->init_order = rd32(p + 0x14);
    uint32_t control = rd32(p + 0x18), table = rd32(p + 0x30), count = rd32(p + 0x34);
    if (control < base || control - base >= l->image_size) return fail(why, "le-ddb-control");
    d->control_rva = control - base;
    unsigned at = le_object_at(l, d->control_rva);
    if (!at || !(l->object[at - 1].flags & LE_OBJ_EXEC)) return fail(why, "le-ddb-control");
    if (count) {
        if (count > 4096u || table < base || table - base >= l->image_size) return fail(why, "le-ddb-services");
        uint32_t rva = table - base;
        unsigned t = le_object_at(l, rva);
        if (!t || l->object[t - 1].rva + l->object[t - 1].span - rva < 4u * count) return fail(why, "le-ddb-services");
        d->service_table_rva = rva; d->service_count = count;
    }
    return 1;
}
