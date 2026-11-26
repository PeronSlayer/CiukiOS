/* Native DIX resource storage for historical DRI on the shared X server.
 * Semantics: pinned xorg-server 1.7.7 dix/resource.c, see the design record.
 * Kernel caller authenticates clients; XID possession grants no GPU access.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "resource.h"

#define NATIVE_TYPES 64u
#define NATIVE_RESOURCES 4096u
#define NATIVE_CLIENTS 256u
struct resource_entry {
    struct resource_entry *next;
    XID id;
    RESTYPE type;
    pointer value;
    unsigned long owner;
};
struct xddx_resource_db {
    struct resource_entry *head;
    DeleteType destructors[NATIVE_TYPES];
    unsigned types, count, draining, dispatch;
    struct { Bool live, closing; XID serial; } clients[NATIVE_CLIENTS];
};
static struct xddx_resource_db *database(Bool create)
{
    if (!xddx_current) return NULL;
    struct xddx_resource_db *db = xddx_current->resource_db;
    if (!db && create) {
        db = xddx_global_alloc(sizeof(*db), 1);
        if (db) {
            db->types = 10; /* RT_LASTPREDEF + 1 */
            db->clients[0].live = TRUE;
            xddx_current->resource_db = db;
        }
    }
    return db;
}
static Bool valid_id(XID id)
{
    /* XID is unsigned long in the native host view; protocol IDs are 32-bit.
     * Bit 31 is illegal. Bit 30 is the server-generated ID namespace. */
    return id && !(id & ~(XID)0x5fffffff) && (id & RESOURCE_ID_MASK);
}
RESTYPE CreateNewResourceType(DeleteType destructor)
{
    struct xddx_resource_db *db = database(TRUE);
    if (!db || !destructor || db->draining || db->types == NATIVE_TYPES) return RT_NONE;
    RESTYPE type = db->types++;
    db->destructors[type] = destructor;
    return type;
}
Bool InitClientResources(ClientPtr client)
{
    struct xddx_resource_db *db = database(TRUE);
    if (!db || db->draining || !client || client->index < 0 ||
        client->index >= (int)NATIVE_CLIENTS || db->clients[client->index].live ||
        db->clients[client->index].closing) return FALSE;
    db->clients[client->index].live = TRUE;
    return TRUE;
}
static DeleteType destructor_for(struct xddx_resource_db *db, RESTYPE type)
{
    RESTYPE index = type & TypeMask;
    return db && index < db->types ? db->destructors[index] : NULL;
}
Bool AddResource(XID id, RESTYPE type, pointer value)
{
    struct xddx_resource_db *db = database(FALSE);
    DeleteType destructor = destructor_for(db, type);
    /* Invalid registrations are programming errors, reported by refusal,
     * never FatalError. Only allocation failure consumes a valid value. */
    if (!db || db->draining || !valid_id(id) || !destructor ||
        (type & ~(TypeMask | RC_DRAWABLE | RC_NEVERRETAIN)) ||
        !db->clients[CLIENT_ID(id)].live) return FALSE;
    for (struct resource_entry *r = db->head; r; r = r->next)
        if (r->id == id && r->type == type) return FALSE;
    struct resource_entry *r = db->count < NATIVE_RESOURCES ? xddx_global_alloc(sizeof(*r), 0) : NULL;
    if (!r) { db->dispatch++; destructor(value, id); db->dispatch--; return FALSE; }
    *r = (struct resource_entry){db->head, id, type, value, xddx_current->alloc_owner};
    db->head = r;
    db->count++;
    return TRUE;
}
pointer LookupIDByType(XID id, RESTYPE type)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || !valid_id(id) || !db->clients[CLIENT_ID(id)].live) return NULL;
    for (struct resource_entry *r = db->head; r; r = r->next)
        if (r->id == id && r->type == type) return r->value;
    return NULL;
}
/* Unlink before invoking arbitrary extension code. A callback can delete
 * other resources, allocate, or recursively free this ID. Keep no cursor
 * into a list a callback may have modified. */
static void remove_entry(struct xddx_resource_db *db, struct resource_entry **link, Bool skip)
{
    struct resource_entry *r = *link;
    *link = r->next;
    db->count--;
    DeleteType destructor = destructor_for(db, r->type);
    pointer value = r->value;
    XID id = r->id;
    xfree(r);
    if (!skip && destructor) { db->dispatch++; destructor(value, id); db->dispatch--; }
}
void FreeResourceByType(XID id, RESTYPE type, Bool skip)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || !valid_id(id)) return;
    for (struct resource_entry **link = &db->head; *link; link = &(*link)->next)
        if ((*link)->id == id && (*link)->type == type) { remove_entry(db, link, skip); return; }
}
void FreeResource(XID id, RESTYPE skip_type)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || !valid_id(id)) return;
    db->draining++;
    for (;;) {
        struct resource_entry **link = &db->head;
        while (*link && (*link)->id != id) link = &(*link)->next;
        if (!*link) break;
        remove_entry(db, link, (*link)->type == skip_type);
    }
    db->draining--;
}
void FreeClientResources(ClientPtr client)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || !client || client->index < 0 || client->index >= (int)NATIVE_CLIENTS ||
        db->clients[client->index].closing) return;
    /* Refuse new resources for this client before invoking any destructor. */
    db->clients[client->index].live = FALSE;
    db->clients[client->index].closing = TRUE;
    for (;;) {
        struct resource_entry **link = &db->head;
        while (*link && CLIENT_ID((*link)->id) != (unsigned)client->index) link = &(*link)->next;
        if (!*link) break;
        remove_entry(db, link, FALSE);
    }
    db->clients[client->index].closing = FALSE;
}
XID FakeClientID(int client)
{
    struct xddx_resource_db *db = database(TRUE);
    if (!db || db->draining || client < 0 || client >= (int)NATIVE_CLIENTS || !db->clients[client].live) return 0;
    /* Never wrap a namespace within one client lifetime, even after deletion.
     * This prevents a stale callback/reference acquiring a later object. */
    if (db->clients[client].serial == RESOURCE_ID_MASK) return 0;
    return SERVER_BIT | ((XID)client << CLIENTOFFSET) | ++db->clients[client].serial;
}
void xddx_resources_release(unsigned long owner)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->dispatch) return;
    db->draining++;
    for (;;) {
        struct resource_entry **link = &db->head;
        while (*link && owner != ~0ul && (*link)->owner != owner) link = &(*link)->next;
        if (!*link) break;
        remove_entry(db, link, FALSE);
    }
    db->draining--;
}
void xddx_resources_reset(void)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->dispatch || db->draining) return;
    xddx_resources_release(~0ul);
    /* Only reset when callbacks have returned. Recursive reset is refused. */
    if (db->draining) return;
    xddx_current->resource_db = NULL;
    xfree(db);
}
Bool xddx_resources_busy(void)
{
    struct xddx_resource_db *db = database(FALSE);
    return db && (db->dispatch || db->draining);
}
