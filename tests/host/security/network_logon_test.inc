/* fx-netgaps: the actual ACCOUNT authentication/relay boundary.
 * SPDX-License-Identifier: MIT */
static unsigned domain_calls,domain_cancels;static int domain_error,domain_stale;
static int account_domain(void *ctx,uint32_t uid,uint64_t attempt,const char *name,const char *secret,int cancel)
{
    struct fake *f=ctx;assert(uid==1000 && attempt);
    if(cancel){domain_cancels++;assert(!*name && !*secret);return 0;}
    domain_calls++;assert(!strcmp(name,"CiukiUser") && !strcmp(secret,"domainpass1"));
    if(domain_stale)f->console_generation++;
    return domain_error;
}
static void network_logon_boundary(void)
{
    struct fake f;fake_init(&f);struct acct_service s;fake_boot(&f,&s);
    password(&s,1000,"","domainpass1");s.store.kernel.network_logon=account_domain;
    struct acct_request q;struct acct_response r;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"wrongpass");
    assert(fake_run(&s,0,&q,&r)==-EACCES && !domain_calls);f.now+=1001;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(!fake_run(&s,0,&q,&r) && domain_calls==1 && !domain_cancels && a32(f.last_outcome+68)==1);
    f.locked_session=7;f.intended_uid=1000;
    fake_request(&q,ACCT_UNLOCK,s.db.generation,1000,NULL,"domainpass1");
    assert(!fake_run(&s,0,&q,&r) && domain_calls==1);f.locked_session=0;
    f.peers[0].subject.safe_mode=1;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(!fake_run(&s,0,&q,&r) && domain_calls==1);f.peers[0].subject.safe_mode=0;
    /* Default local fallback is accepted by the network seam; an enforced
     * policy returns a typed failure instead of a session credential. */
    domain_error=-ENETUNREACH;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(fake_run(&s,0,&q,&r)==-ENETUNREACH && domain_calls==2 && domain_cancels==1 && a32(f.last_outcome+68)==4);
    assert(azero(f.last_outcome+96,208));
    domain_error=0;f.fail_outcome=1;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(fake_run(&s,0,&q,&r)==-EAGAIN && domain_calls==3 && domain_cancels==2);
    f.fail_outcome=0;domain_stale=1;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(fake_run(&s,0,&q,&r)==-EAGAIN && domain_calls==4 && domain_cancels==3);
    assert(!s.active.occupied && !s.pending.occupied);
    acct_service_close(&s);fake_destroy(&f);
    puts("PASS ACCOUNT domain hook: authenticated user/attempt only, local refusal and unlock do not dial, require-validation blocks credential outcome, stale and undelivered jobs cancelled, secret request storage retired");
}
