/* Private original client-library endpoint; all records stay in the owner. */
#ifndef CHROME_XVMC_CLIENT_H
#define CHROME_XVMC_CLIENT_H
#include "xddx.h"
#include <X11/extensions/XvMC.h>
struct chrome_xvmc_connection;
struct chrome_dri_release { struct chrome_dri_release *next; XID id; };
struct chrome_xvmc_client_transport {
    ScrnInfoPtr scrn;
    ClientPtr client;
    void *ctx;
    int (*protocol)(void *, void *, unsigned, void *, unsigned, unsigned *);
    bool (*ready)(void *);
    XID (*alloc_id)(void *);          /* XAllocID in the client's range; 0 when exhausted */
    /* Reserve before DRICreateContext; the endpoint owns this xalloc record
     * until release_dri links it for completion after the DIX guard. */
    struct chrome_dri_release *(*reserve_dri)(void *, XID);
    bool (*release_dri)(void *, struct chrome_dri_release *);
};
int chrome_xvmc_normal_create(const struct chrome_xvmc_client_transport *, XID,
    XID, int, unsigned, unsigned, unsigned, struct chrome_xvmc_connection **);
int chrome_xvmc_pro_create(const struct chrome_xvmc_client_transport *, XID,
    XID, int, unsigned, unsigned, unsigned, struct chrome_xvmc_connection **);
/* Called inside the real DIX pre-unlink device destructor. A refused BO
 * release retains this record; the original destructor is retried in place. */
int chrome_xvmc_normal_destroy(struct chrome_xvmc_connection *);
int chrome_xvmc_pro_destroy(struct chrome_xvmc_connection *);
/* Link of an endpoint left unattached by a refused DIX retirement during
 * creation; the application keeps it and retires it at file close. */
struct chrome_xvmc_connection **chrome_xvmc_normal_link(struct chrome_xvmc_connection *);
struct chrome_xvmc_connection **chrome_xvmc_pro_link(struct chrome_xvmc_connection *);
int chrome_xvmc_normal_drawable(struct chrome_xvmc_connection *,PixmapPtr,RegionPtr,
    bool (*)(void *),void *,Bool *);
int chrome_xvmc_pro_drawable(struct chrome_xvmc_connection *,PixmapPtr,RegionPtr,
    bool (*)(void *),void *,Bool *);
int chrome_xvmc_normal_child(struct chrome_xvmc_connection *,XID,bool,unsigned,unsigned,int,void **);
int chrome_xvmc_pro_child(struct chrome_xvmc_connection *,XID,bool,unsigned,unsigned,int,void **);
int chrome_xvmc_normal_child_destroy(void *);
int chrome_xvmc_pro_child_destroy(void *);
#endif
