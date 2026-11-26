/* Native X atom and pending root-property platform services.
 * SPDX-License-Identifier: MIT
 * Semantics: X server 1.7.7 dix/atom.c and xf86Helper.c. No X client ABI.
 * Storage and bounded failure are CiukiOS glue, with no hardware programming. */
#include "xddx.h"
#include <string.h>

/* X11 protocol atom numbers 1..68 (Xatom.h). */
static const char *const predefined[] = {
    "PRIMARY",
    "SECONDARY",
    "ARC",
    "ATOM",
    "BITMAP",
    "CARDINAL",
    "COLORMAP",
    "CURSOR",
    "CUT_BUFFER0",
    "CUT_BUFFER1",
    "CUT_BUFFER2",
    "CUT_BUFFER3",
    "CUT_BUFFER4",
    "CUT_BUFFER5",
    "CUT_BUFFER6",
    "CUT_BUFFER7",
    "DRAWABLE",
    "FONT",
    "INTEGER",
    "PIXMAP",
    "POINT",
    "RECTANGLE",
    "RESOURCE_MANAGER",
    "RGB_COLOR_MAP",
    "RGB_BEST_MAP",
    "RGB_BLUE_MAP",
    "RGB_DEFAULT_MAP",
    "RGB_GRAY_MAP",
    "RGB_GREEN_MAP",
    "RGB_RED_MAP",
    "STRING",
    "VISUALID",
    "WINDOW",
    "WM_COMMAND",
    "WM_HINTS",
    "WM_CLIENT_MACHINE",
    "WM_ICON_NAME",
    "WM_ICON_SIZE",
    "WM_NAME",
    "WM_NORMAL_HINTS",
    "WM_SIZE_HINTS",
    "WM_ZOOM_HINTS",
    "MIN_SPACE",
    "NORM_SPACE",
    "MAX_SPACE",
    "END_SPACE",
    "SUPERSCRIPT_X",
    "SUPERSCRIPT_Y",
    "SUBSCRIPT_X",
    "SUBSCRIPT_Y",
    "UNDERLINE_POSITION",
    "UNDERLINE_THICKNESS",
    "STRIKEOUT_ASCENT",
    "STRIKEOUT_DESCENT",
    "ITALIC_ANGLE",
    "X_HEIGHT",
    "QUAD_WIDTH",
    "WEIGHT",
    "POINT_SIZE",
    "RESOLUTION",
    "COPYRIGHT",
    "NOTICE",
    "FONT_NAME",
    "FAMILY_NAME",
    "FULL_NAME",
    "CAP_HEIGHT",
    "WM_CLASS",
    "WM_TRANSIENT_FOR",
};
#define PREDEFINED_COUNT (sizeof(predefined) / sizeof(*predefined))
#define ATOM_LIMIT 1024u
#define ATOM_NAME_LIMIT 4096u
#define BAD_ATOM 5 /* X protocol BadAtom */

struct atom_name {
    struct atom_name *next;
    Atom id;
    unsigned length;
    char name[];
};
struct root_property {
    struct root_property *next;
    Atom property, type;
    int format;
    unsigned long length;
    void *value;
};

Atom MakeAtom(const char *string, unsigned length, Bool makeit)
{
    struct xddx *p = xddx_current;
    if (!p || !string || length > ATOM_NAME_LIMIT) return None;
    for (unsigned i = 0; i < PREDEFINED_COUNT; i++)
        if (strlen(predefined[i]) == length && !memcmp(string, predefined[i], length)) return i + 1;
    for (struct atom_name *a = p->atoms; a; a = a->next)
        if (a->length == length && !memcmp(a->name, string, length)) return a->id;
    if (!makeit || p->atom_count == ATOM_LIMIT) return None;
    unsigned long owner = p->alloc_owner;
    p->alloc_owner = 0;
    struct atom_name *a = xddx_alloc(sizeof(*a) + length + 1, 0);
    p->alloc_owner = owner;
    if (!a) return None;
    a->id = PREDEFINED_COUNT + ++p->atom_count;
    a->length = length;
    memcpy(a->name, string, length);
    a->name[length] = 0;
    a->next = p->atoms;
    p->atoms = a;
    return a->id;
}

Bool ValidAtom(Atom atom)
{
    return xddx_current && atom && atom <= PREDEFINED_COUNT + xddx_current->atom_count;
}
const char *NameForAtom(Atom atom)
{
    if (!ValidAtom(atom)) return NULL;
    if (atom <= PREDEFINED_COUNT) return predefined[atom - 1];
    for (struct atom_name *a = xddx_current->atoms; a; a = a->next)
        if (a->id == atom) return a->name;
    return NULL;
}

/* Validate/preallocate the whole batch before changing a live property. */
int xddx_root_properties_set(int index, const struct xddx_property_update *updates, unsigned count)
{
    struct xddx *p = xddx_current;
    struct root_property *nodes[2] = {0};
    bool fresh[2] = {0};
    int result = Success;
    if (!p || index < 0 || (unsigned)index >= XDDX_MAX_SCREENS || !xf86Screens[index]) return BadMatch;
    if (count > 2 || (count && !updates)) return BadValue;
    for (unsigned n = 0; n < count; n++) {
        const struct xddx_property_update *u = &updates[n];
        if (!ValidAtom(u->property) || !ValidAtom(u->type)) { result = BAD_ATOM; goto fail; }
        if (u->format != 8 && u->format != 16 && u->format != 32) { result = BadValue; goto fail; }
        unsigned long unit = (unsigned)u->format / 8;
        if (u->length > (~0ul) / unit) { result = BadValue; goto fail; }
        /* Never read a block header for a caller's foreign pointer. */
        if ((u->length && !u->value) || (u->value &&
            (!xddx_allocation_bytes(u->value) || xddx_allocation_bytes(u->value) < u->length * unit))) {
            result = BadMatch; goto fail;
        }
        for (unsigned k = 0; k < n; k++)
            if (updates[k].property == u->property || (u->value && updates[k].value == u->value)) {
                result = BadMatch; goto fail;
            }
        struct root_property *r = p->properties[index];
        while (r && r->property != u->property) r = r->next;
        /* One transferred value may never belong to two pending properties. */
        if (u->value) for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
            for (struct root_property *other = p->properties[i]; other; other = other->next)
                if (other != r && other->value == u->value) { result = BadMatch; goto fail; }
        if (!r) {
            unsigned long owner = p->alloc_owner;
            p->alloc_owner = (unsigned)index + 1;
            r = xddx_alloc(sizeof(*r), 1);
            p->alloc_owner = owner;
            if (!r) { result = BadAlloc; goto fail; }
            r->property = u->property;
            fresh[n] = true;
        }
        nodes[n] = r;
    }
    struct root_property *tail = p->properties[index];
    while (tail && tail->next) tail = tail->next;
    for (unsigned n = 0; n < count; n++) {
        struct root_property *r = nodes[n];
        const struct xddx_property_update *u = &updates[n];
        if (fresh[n]) {
            if (tail) tail->next = r; else p->properties[index] = r;
            tail = r;
        }
        if (r->value != u->value) xddx_free(r->value);
        if (u->value) (void)xddx_allocation_set_owner(u->value, (unsigned)index + 1);
        r->type = u->type; r->format = u->format; r->length = u->length; r->value = u->value;
    }
    return Success;
fail:
    for (unsigned n = 0; n < count; n++) if (fresh[n]) xddx_free(nodes[n]);
    return result;
}

int xf86RegisterRootWindowProperty(int index, Atom property, Atom type,
                                   int format, unsigned long length, pointer value)
{
    const struct xddx_property_update update = {property, type, format, length, value};
    return xddx_root_properties_set(index, &update, 1);
}

const void *xddx_root_property(int index, Atom property, Atom *type,
                               int *format, unsigned long *length)
{
    struct xddx *p = xddx_current;
    if (!p || index < 0 || (unsigned)index >= XDDX_MAX_SCREENS) return NULL;
    for (struct root_property *r = p->properties[index]; r; r = r->next)
        if (r->property == property) {
            if (type) *type = r->type;
            if (format) *format = r->format;
            if (length) *length = r->length;
            return r->value;
        }
    return NULL;
}

void xddx_properties_forget_screen(int index)
{
    struct xddx *p = xddx_current;
    if (!p || index < 0 || (unsigned)index >= XDDX_MAX_SCREENS) return;
    struct root_property *r = p->properties[index];
    p->properties[index] = NULL;
    while (r) {
        struct root_property *next = r->next;
        xddx_free(r->value);
        xddx_free(r);
        r = next;
    }
}
