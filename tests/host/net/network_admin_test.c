/* Reuse the full shared-router regression, then prove the added contract.
 * SPDX-License-Identifier: MIT */
#define main prior_router_main
#include "network_provider_test.c"
#undef main
static unsigned policy_saves,password_calls;static int policy_error;
static int policy(void *ctx,uint32_t installed,uint32_t bindings,uint32_t generation)
{assert(ctx && installed<=3 && bindings<=3 && generation);policy_saves++;return policy_error;}
static int password(void *ctx,const char *server,const char *user,const char *old,const char *replacement)
{assert(ctx && !strcmp(server,"server") && !strcmp(user,"owner") && !strcmp(replacement,"new"));password_calls++;return strcmp(old,"secret") ? -EACCES : 0;}
int main(void)
{
    assert(!prior_router_main());struct np_router r;struct backend b={0};struct np_identity who={1000,5};
    np_init(&r,(struct np_host){&b,occupied,save_provider,0});assert(!np_register(&r,&ops,&b));assert(!np_password_register(&r,ops.name,password));
    uint32_t installed,bindings,generation;np_configuration(&r,&installed,&bindings,&generation);assert(installed==3 && bindings==3 && generation==1);
    policy_error=-ENOSPC;assert(np_configure(&r,0,0,generation,policy,&b)==-ENOSPC);np_configuration(&r,&installed,&bindings,&generation);assert(installed==3 && generation==1);
    policy_error=0;assert(!np_configure(&r,0,0,generation,policy,&b));assert(np_configure(&r,3,3,generation,policy,&b)==-EAGAIN);
    assert(np_password_change(&r,who,"server","owner","secret","new")==-ENETDOWN);
    assert(!np_configure(&r,3,1,2,policy,&b));
    struct np_mapping m={.letter='Z',.target="\\\\server\\share",.user="owner"};assert(!np_map(&r,who,&m,"secret"));
    assert(np_configure(&r,0,0,3,policy,&b)==-EBUSY);
    assert(np_password_change(&r,who,"server","owner","wrong","new")==-EACCES);
    assert(!np_password_change(&r,who,"server","owner","secret","new"));assert(password_calls==2);
    struct np_info info;assert(np_stat(&r,who,"Z:\\file",&info)==-ENOTCONN);
    assert(!np_disconnect(&r,who,'Z',0));assert(!np_configure(&r,0,0,3,policy,&b));
    assert(!np_configure(&r,3,1,4,policy,&b));
    m.flags=NP_REMEMBER;assert(!np_map(&r,who,&m,"secret"));
    assert(!np_disconnect(&r,who,'Z',0));
    bool connected;assert(!np_query(&r,who,0,&m,&connected) && !connected);
    assert(!np_configure(&r,0,0,5,policy,&b));
    assert(!np_query(&r,who,0,&m,&connected) && !connected && m.letter=='Z');
    assert(np_reconnect(&r,who,'Z',"secret")==-ENETDOWN);
    assert(!np_configure(&r,3,1,6,policy,&b));
    assert(!np_disconnect(&r,who,'Z',NP_REMEMBER));
    m.flags=0;assert(!np_map(&r,who,&m,"secret"));
    int h=np_open(&r,who,"Z:\\file",0,&info);assert(h>0);
    assert(!np_disconnect(&r,who,'Z',NP_FORCE));
    assert(np_configure(&r,0,0,7,policy,&b)==-EBUSY);
    assert(!np_close(&r,who,h));assert(!np_configure(&r,0,0,7,policy,&b));
    np_destroy(&r);assert(policy_saves==8);assert(!allocations);puts("PASS MPR administration: serialized durable bindings, stale/busy/save refusal, remote password callback and credential retirement");return 0;
}
