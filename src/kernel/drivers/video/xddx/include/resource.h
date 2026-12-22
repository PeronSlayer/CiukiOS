/* Private native DIX resource services. Serialized by the display owner. */
#ifndef XDDX_RESOURCE_H
#define XDDX_RESOURCE_H
#include "xddx_dix.h"
typedef unsigned long RESTYPE;
typedef int (*DeleteType)(pointer, XID);
#define RC_DRAWABLE ((RESTYPE)1 << 30)
#define RC_NEVERRETAIN ((RESTYPE)1 << 29)
#define RT_PIXMAP ((RESTYPE)2 | RC_DRAWABLE)
#define RT_GC ((RESTYPE)3)
#define RT_NONE ((RESTYPE)0)
#define RT_WINDOW ((RESTYPE)1 | RC_DRAWABLE)
#define TypeMask (((RESTYPE)1 << 29) - 1)
#define CLIENTOFFSET 21
#define RESOURCE_ID_MASK ((XID)0x001fffff)
#define SERVER_BIT ((XID)0x40000000)
#define CLIENT_ID(id) ((unsigned)(((id) >> CLIENTOFFSET) & 255u))
/* Native server supports the X11 256-client ID partition. No socket or
 * client authentication is provided here; callers establish that authority. */
RESTYPE CreateNewResourceType(DeleteType);
/* Optional native GPU guard, BEFORE unlink/destruction. On refusal the
 * resource, client identity and borrowed records remain pinned for retry.
 * It may query records, never mutate/reenter this database. */
Bool xddx_resource_guard(RESTYPE, Bool (*)(pointer, XID));
/* Paired guard: finish runs once after the destructor, under the same
 * reservation, only when the guard succeeded. It cannot borrow the value
 * (the destructor may have freed it). Nested deletions pair independently. */
Bool xddx_resource_guard_scope(RESTYPE, Bool (*)(pointer, XID), void (*finish)(void));
Bool InitClientResources(ClientPtr);
/* InitClientResources is called only for a kernel-authenticated frontend
 * client. Pointer identity prevents an index copied from another client
 * from gaining its namespace; neither API grants GPU ownership. */
Bool xddx_client_active(ClientPtr);
Bool xddx_client_closing(ClientPtr);
Bool LegalNewID(XID, ClientPtr);
uint64_t xddx_client_generation(unsigned index);
Bool AddResource(XID, RESTYPE, pointer);
/* Native GPU creation transaction. Reserve BEFORE creating GPU state;
 * commit cannot allocate. An uncommitted ticket pins the owner/database
 * and refuses deletion; cancel releases only an uncommitted ticket.
 * Opaque tickets are validated against this database before dereferencing.
 * No callback may keep a ticket after commit/cancel. */
pointer xddx_resource_reserve(XID, RESTYPE);
Bool xddx_resource_commit(pointer ticket, pointer value);
Bool xddx_resource_cancel(pointer ticket);
pointer LookupIDByType(XID, RESTYPE);
/* dix/resource.c 1.7.7 697-724 (fx-intelops round 5: hw/xfree86/dri/dri.c
 * DRIDestroyDrawable). */
/* dix/resource.c 1.7.7 query; the callback may remove the current entry. */
/* (fx-chromefin's declaration, merged into this one by fx-vialand.) */
typedef Bool (*FindComplexResType)(pointer, XID, pointer);
pointer LookupClientResourceComplex(ClientPtr, RESTYPE, FindComplexResType, pointer);
void FreeResourceByType(XID, RESTYPE, Bool);
void FreeResource(XID, RESTYPE);
void FreeClientResources(ClientPtr);
XID FakeClientID(int);
/* Before screen records/allocators disappear; only after owner drain. */
void xddx_resources_release(unsigned long owner);
void xddx_resources_reset(void);
Bool xddx_resources_busy(void);
Bool xddx_resources_pending(unsigned long owner);
#endif
