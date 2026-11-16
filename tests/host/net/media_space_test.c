/* SPDX-License-Identifier: MIT -- native media space for a mapped IFS drive. */
#include "../desktop/replay_base.h"
#include "../../../src/kernel/drivers/media_network.h"
#include <assert.h>
static int status, calls;
static struct np_volume result;
int np_volume(struct np_router *router,struct np_identity who,const char *path,struct np_volume *out)
{
    assert(router && who.uid==17 && who.session==23 && !strcmp(path,"Z:\\"));
    calls++; *out=result; return status;
}
int main(void)
{
    static struct np_router router;
    struct ciuki_credential credential={.uid=17,.session_id=23};
    struct ciuki_media_space space={.version=1,.size=sizeof(space),.drive=25};
    result=(struct np_volume){.total=400000,.available=120000,.cluster_bytes=1000};
    assert(!media_network_space(&router,&credential,25,&space));
    assert(calls==1 && space.cluster_bytes==1000 && space.total_clusters==400 && space.free_clusters==120);
    status=-ENOTCONN; assert(media_network_space(&router,&credential,25,&space)==-ENOTCONN);
    status=0; result.cluster_bytes=0; assert(media_network_space(&router,&credential,25,&space)==-EOVERFLOW);
    result.cluster_bytes=1; result.total=UINT64_C(1)<<32; assert(media_network_space(&router,&credential,25,&space)==-EOVERFLOW);
    result.total=100; result.available=101; assert(media_network_space(&router,&credential,25,&space)==-EOVERFLOW);
    credential.session_id=0; int before=calls;
    assert(media_network_space(&router,&credential,25,&space)==-ENOENT && calls==before);
    puts("PASS mapped media space: session identity, actual provider capacity/free, offline, malformed and overflowing replies");
    fflush(stdout);
    return 0;
}
