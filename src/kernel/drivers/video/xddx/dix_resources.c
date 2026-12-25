/* Native DIX resource storage for historical DRI on the shared X server.
 * Semantics: pinned xorg-server 1.7.7 dix/resource.c, see the design record.
 * Kernel caller authenticates clients; XID possession grants no GPU access.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "resource.h"
#include "xddx_legacy.h"
#include "xddx_events.h"   /* serverClient */
extern int xddx_glx_client_close(ClientPtr) __attribute__((weak));

#define NATIVE_TYPES 64u
#define NATIVE_RESOURCES 4096u
#define NATIVE_CLIENTS 256u
struct resource_entry {
    struct resource_entry *next;
    XID id;
    RESTYPE type;
    pointer value;
    unsigned long owner;
    Bool pending;
};
struct xddx_resource_db {
    struct resource_entry *head;
    DeleteType destructors[NATIVE_TYPES];
    Bool (*guards[NATIVE_TYPES])(pointer, XID);
    void (*finishes[NATIVE_TYPES])(void);
    unsigned types, count, draining, dispatch, reservations;
    Bool guard;
    struct { Bool live, closing; XID serial; ClientPtr identity; uint64_t generation; } clients[NATIVE_CLIENTS];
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
    if (!db || !destructor || db->draining || db->guard || db->types == NATIVE_TYPES) return RT_NONE;
    RESTYPE type = db->types++;
    db->destructors[type] = destructor;
    return type;
}
Bool xddx_resource_guard(RESTYPE type, Bool (*guard)(pointer, XID))
{ return xddx_resource_guard_scope(type, guard, NULL); }
Bool xddx_resource_guard_scope(RESTYPE type, Bool (*guard)(pointer, XID), void (*finish)(void))
{
    struct xddx_resource_db *db = database(FALSE);
    RESTYPE index = type & TypeMask;
    if (!db || db->guard || db->dispatch || db->draining || index >= db->types ||
        !db->destructors[index] || (finish && !guard)) return FALSE;
    db->guards[index] = guard;
    db->finishes[index] = finish;
    return TRUE;
}
Bool InitClientResources(ClientPtr client)
{
    struct xddx_resource_db *db = database(TRUE);
    if (!db || db->draining || db->guard || db->dispatch || !client || client->index < 0 ||
        client->index >= (int)NATIVE_CLIENTS || db->clients[client->index].live ||
        db->clients[client->index].closing || db->clients[client->index].generation == UINT64_MAX) return FALSE;
    db->clients[client->index].live = TRUE;
    db->clients[client->index].identity = client;
    db->clients[client->index].generation++;
    return TRUE;
}
Bool xddx_client_active(ClientPtr client)
{
    struct xddx_resource_db *db = database(FALSE);
    return db && client && client->index > 0 && client->index < (int)NATIVE_CLIENTS &&
        db->clients[client->index].live && !db->clients[client->index].closing &&
        db->clients[client->index].identity == client;
}
Bool xddx_client_closing(ClientPtr client)
{
    struct xddx_resource_db *db = database(FALSE);
    return db && client && client->index > 0 && client->index < (int)NATIVE_CLIENTS &&
        db->clients[client->index].closing && db->clients[client->index].identity == client;
}
Bool LegalNewID(XID id, ClientPtr client)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!xddx_client_active(client) || !valid_id(id) || (id & SERVER_BIT) ||
        CLIENT_ID(id) != (unsigned)client->index) return FALSE;
    for (struct resource_entry *r = db->head; r; r = r->next) if (r->id == id) return FALSE;
    if (xddx_legacy_id_exists(id)) return FALSE;
    return TRUE;
}
uint64_t xddx_client_generation(unsigned index)
{
    struct xddx_resource_db *db = database(FALSE);
    return db && index < NATIVE_CLIENTS && db->clients[index].live ?
        db->clients[index].generation : 0;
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
    /* As upstream resource.c, registration transfers ownership even on
     * failure. Request entry points exclude resources_busy(), so draining
     * and guard callbacks cannot register resources or re-enter destructors.
     * Those programming errors refuse without recursion (never panic). */
    if (!db || db->draining || db->guard || !destructor) return FALSE;
    Bool refused = !valid_id(id) || (type & ~(TypeMask | RC_DRAWABLE | RC_NEVERRETAIN));
    if (!refused) refused = !db->clients[CLIENT_ID(id)].live || db->clients[CLIENT_ID(id)].closing;
    for (struct resource_entry *r = db->head; r; r = r->next)
        if (r->id == id && r->type == type) refused = TRUE;
    struct resource_entry *r = !refused && db->count < NATIVE_RESOURCES ? xddx_global_alloc(sizeof(*r), 0) : NULL;
    if (!r) { db->dispatch++; destructor(value, id); db->dispatch--; return FALSE; }
    *r = (struct resource_entry){.next=db->head, .id=id, .type=type, .value=value,
                                 .owner=xddx_current->alloc_owner};
    db->head = r;
    db->count++;
    return TRUE;
}
pointer xddx_resource_reserve(XID id, RESTYPE type)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->draining || db->guard || !valid_id(id) || !destructor_for(db, type) ||
        (type & ~(TypeMask | RC_DRAWABLE | RC_NEVERRETAIN)) ||
        !db->clients[CLIENT_ID(id)].live || db->clients[CLIENT_ID(id)].closing ||
        db->count >= NATIVE_RESOURCES) return NULL;
    for (struct resource_entry *r = db->head; r; r = r->next)
        if (r->id == id && r->type == type) return NULL;
    struct resource_entry *r = xddx_global_alloc(sizeof(*r), 0);
    if (!r) return NULL;
    *r = (struct resource_entry){.next=db->head, .id=id, .type=type,
                                 .owner=xddx_current->alloc_owner, .pending=TRUE};
    db->head = r;
    db->count++;
    db->reservations++;
    return r;
}
Bool xddx_resource_commit(pointer ticket, pointer value)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->guard || !ticket || !value) return FALSE;
    for (struct resource_entry *r = db->head; r; r = r->next) if (r == ticket && r->pending) {
        r->value = value;
        r->pending = FALSE;
        db->reservations--;
        return TRUE;
    }
    return FALSE;
}
Bool xddx_resource_cancel(pointer ticket)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->guard || !ticket) return FALSE;
    for (struct resource_entry **link = &db->head; *link; link = &(*link)->next) {
        struct resource_entry *r = *link;
        if (r != ticket || !r->pending) continue;
        *link = r->next;
        db->count--;
        db->reservations--;
        xfree(r);
        return TRUE;
    }
    return FALSE;
}
pointer LookupIDByType(XID id, RESTYPE type)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || !valid_id(id) || !db->clients[CLIENT_ID(id)].live) return NULL;
    for (struct resource_entry *r = db->head; r; r = r->next)
        if (r->id == id && r->type == type && !r->pending) return r->value;
    return NULL;
}
/* dix/resource.c 1.7.7 697-724 LookupClientResourceComplex: the first of
 * the client's resources (serverClient when NULL) of the type, or of any
 * type for RT_NONE, that func accepts. The next entry is taken before func
 * runs: hw/xfree86/dri/dri.c DRIDestroyDrawableCB frees the matched
 * resource from inside it ("workaround func freeing the type as DRI1
 * does"). A creation's pending ticket is not a resource yet. fx-intelops
 * round 5. */
/* fx-vialand: fx-chromefin defined the same whole upstream loop over the
 * native database's single bucket (saving next and value before the
 * callback: DRI deletes the current type), refusing an unregistered
 * client; this one definition keeps that check. */
pointer LookupClientResourceComplex(ClientPtr client, RESTYPE type, FindComplexResType func, pointer cdata)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!client) client = serverClient;
    unsigned index = client ? (unsigned)client->index : 0;   /* NULL: the server's own (fx-chromefin) */
    if (!db || !func || index >= NATIVE_CLIENTS || (index && !xddx_client_active(client))) return NULL;
    struct resource_entry *next;
    for (struct resource_entry *r = db->head; r; r = next) {
        next = r->next;
        if (r->pending || CLIENT_ID(r->id) != index || (type && r->type != type)) continue;
        pointer value = r->value;
        if (func(value, r->id, cdata)) return value;
    }
    return NULL;
}
/* dix/resource.c 1.7.7 857-885 dixLookupResourceByType over the native
 * database (fx-intelops round 3: xf86-video-intel 2.21.15 uxa/intel_dri.c
 * get_resource): an exact (id, type) match, BadValue when absent; with a
 * client, its errorValue is the ID and XACE admits (no security
 * extension). The value is stored only on success, as upstream. */
int dixLookupResourceByType(pointer *result, XID id, RESTYPE rtype, ClientPtr client, Mask mode)
{
    (void)mode;
    *result = NULL;
    pointer value = LookupIDByType(id, rtype);
    if (!value) return BadValue;
    if (client) client->errorValue = id;
    *result = value;
    return Success;
}
/* Unlink before invoking arbitrary extension code. A callback can delete
 * other resources, allocate, or recursively free this ID. Keep no cursor
 * into a list a callback may have modified. */
static Bool remove_entry(struct xddx_resource_db *db, struct resource_entry **link, Bool skip)
{
    struct resource_entry *r = *link;
    if (r->pending) return FALSE; /* creation owns the preallocated ticket */
    Bool (*guard)(pointer, XID) = db->guards[r->type & TypeMask];
    void (*finish)(void) = db->finishes[r->type & TypeMask];
    if (!skip && guard) {
        db->guard = TRUE;
        Bool allowed = guard(r->value, r->id);
        db->guard = FALSE;
        if (!allowed) return FALSE;
    }
    *link = r->next;
    db->count--;
    DeleteType destructor = destructor_for(db, r->type);
    pointer value = r->value;
    XID id = r->id;
    xfree(r);
    if (!skip && destructor) {
        db->dispatch++;
        destructor(value, id);
        if (finish) finish();
        db->dispatch--;
    }
    return TRUE;
}
void FreeResourceByType(XID id, RESTYPE type, Bool skip)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->guard || !valid_id(id)) return;
    for (struct resource_entry **link = &db->head; *link; link = &(*link)->next)
        if ((*link)->id == id && (*link)->type == type) { remove_entry(db, link, skip); return; }
}
void FreeResource(XID id, RESTYPE skip_type)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->guard || !valid_id(id)) return;
    db->draining++;
    for (;;) {
        struct resource_entry **link = &db->head;
        while (*link && (*link)->id != id) link = &(*link)->next;
        if (!*link) break;
        if (!remove_entry(db, link, (*link)->type == skip_type)) break;
    }
    db->draining--;
}
void FreeClientResources(ClientPtr client)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->guard || db->dispatch || db->reservations ||
        (!xddx_client_active(client) && !xddx_client_closing(client))) return;
    /* Refuse new resources for this client before invoking any destructor. */
    db->clients[client->index].closing = TRUE;
    if (xddx_glx_client_close && xddx_glx_client_close(client)) return;
    if (xddx_current->historical_dri_client_drain) {
        /* File cleanup must precede even the FIRST destructor, and must
         * still run when the client's last context was deleted earlier.
         * No callback may recycle this client or mutate its resources. */
        db->guard = TRUE;
        int e = xddx_current->historical_dri_client_drain(
            xddx_current->historical_dri_backend, client, db->clients[client->index].generation);
        db->guard = FALSE;
        if (e) return;
    }
    for (;;) {
        struct resource_entry **link = &db->head;
        while (*link && CLIENT_ID((*link)->id) != (unsigned)client->index) link = &(*link)->next;
        if (!*link) break;
        if (!remove_entry(db, link, FALSE)) return; /* identity/records retained; caller must retry */
    }
    db->clients[client->index].closing = FALSE;
    db->clients[client->index].live = FALSE;
    db->clients[client->index].identity = NULL;
}
XID FakeClientID(int client)
{
    struct xddx_resource_db *db = database(TRUE);
    if (!db || db->draining || db->guard || client < 0 || client >= (int)NATIVE_CLIENTS ||
        !db->clients[client].live || db->clients[client].closing) return 0;
    /* Never wrap a namespace within one client lifetime, even after deletion.
     * This prevents a stale callback/reference acquiring a later object. */
    if (db->clients[client].serial == RESOURCE_ID_MASK) return 0;
    return SERVER_BIT | ((XID)client << CLIENTOFFSET) | ++db->clients[client].serial;
}
void xddx_resources_release(unsigned long owner)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->dispatch || db->guard || db->reservations) return;
    db->draining++;
    for (;;) {
        struct resource_entry **link = &db->head;
        while (*link && owner != ~0ul && (*link)->owner != owner) link = &(*link)->next;
        if (!*link) break;
        if (!remove_entry(db, link, FALSE)) break;
    }
    db->draining--;
}
void xddx_resources_reset(void)
{
    struct xddx_resource_db *db = database(FALSE);
    if (!db || db->dispatch || db->draining || db->guard) return;
    xddx_resources_release(~0ul);
    /* Only reset when callbacks have returned. Recursive reset is refused. */
    if (db->draining || db->head) return;
    xddx_current->resource_db = NULL;
    xfree(db);
}
Bool xddx_resources_busy(void)
{
    struct xddx_resource_db *db = database(FALSE);
    return db && (db->dispatch || db->draining || db->guard || db->reservations);
}
Bool xddx_resources_pending(unsigned long owner)
{
    struct xddx_resource_db *db = database(FALSE);
    for (struct resource_entry *r = db ? db->head : NULL; r; r = r->next)
        if (owner == ~0ul || r->owner == owner) return TRUE;
    return FALSE;
}
