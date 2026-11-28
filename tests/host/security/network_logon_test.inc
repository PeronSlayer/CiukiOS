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
/* fx-pointprint c23: the key of the user's password list handed to the kernel after the staged logon (network_key hook). */
static unsigned key_calls;static uint32_t key_uid;static uint64_t key_attempt;static uint8_t key_seen[32];
static int account_key(void *ctx,uint32_t uid,uint64_t attempt,const uint8_t key[32])
{ (void)ctx;key_calls++;key_uid=uid;key_attempt=attempt;memcpy(key_seen,key,32);return 0; }
static void pwl_key_vectors(void)
{
    /* an independent PBKDF2-HMAC-SHA-256 (Python hashlib) of the password with salt SHA-256("CiukiOS password list v1" || account salt || uid LE)[0..16) */
    struct acct_record r={.uid=1000};for(unsigned i=0;i<16;i++)r.salt[i]=(uint8_t)i;
    uint8_t key[32],other[32],want[32];
    static const char hex[]="f33baaf2c67e265253e6276b4888bc8f457995e90d21d2cef2a7b624fc2de639";
    for(unsigned i=0;i<32;i++){unsigned hi=(unsigned)(hex[2*i]<='9'?hex[2*i]-'0':hex[2*i]-'a'+10),lo=(unsigned)(hex[2*i+1]<='9'?hex[2*i+1]-'0':hex[2*i+1]-'a'+10);want[i]=(uint8_t)(hi<<4|lo);}
    assert(!acct_pwl_key("domainpass1",&r,key) && !memcmp(key,want,32));
    /* not the verifier (another salt), stable, and different for another password, uid or salt */
    uint8_t verifier[32];assert(!acct_derive("domainpass1",r.salt,ACCT_ITERATIONS,verifier) && memcmp(key,verifier,32));
    assert(!acct_pwl_key("domainpass1",&r,other) && !memcmp(key,other,32));
    assert(!acct_pwl_key("domainpass2",&r,other) && memcmp(key,other,32));
    assert(!acct_pwl_key("",&r,other) && memcmp(key,other,32));
    r.uid=1001;assert(!acct_pwl_key("domainpass1",&r,other) && memcmp(key,other,32));r.uid=1000;
    r.salt[0]^=1;assert(!acct_pwl_key("domainpass1",&r,other) && memcmp(key,other,32));
    assert(acct_pwl_key(NULL,&r,other)==-EINVAL && acct_pwl_key("x",NULL,other)==-EINVAL && acct_pwl_key("x",&r,NULL)==-EINVAL);
    acct_wipe(key,sizeof(key));acct_wipe(other,sizeof(other));
}
/* fx-pointprint c24: the password list follows the user's own password change (network_rekey hook): old key from the old password and old salt, new key
 * from the new password and new salt, handed over once after the commit; refused change, administrator reset and a service without the hook hand none. */
static unsigned rekey_calls;static uint32_t rekey_uid;static uint8_t rekey_old[32],rekey_new[32];
static int account_rekey(void *ctx,uint32_t uid,const uint8_t o[32],const uint8_t n[32])
{ (void)ctx;rekey_calls++;rekey_uid=uid;memcpy(rekey_old,o,32);memcpy(rekey_new,n,32);return 0; }
static const struct acct_record *record_of(const struct acct_service *s,uint32_t uid)
{ for(unsigned i=0;i<s->db.count;i++)if(s->db.records[i].uid==uid)return &s->db.records[i];return NULL; }
static void network_rekey_boundary(void)
{
    struct fake f;fake_init(&f);struct acct_service s;fake_boot(&f,&s);
    struct acct_request q;struct acct_response r;
    password(&s,1000,"","firstpass1");create_user(&s,"Bob",1,ACCT_STANDARD);
    assert(!rekey_calls);                                              /* no hook: nothing handed over, nothing pending */
    s.store.kernel.network_rekey=account_rekey;
    struct acct_record before=*record_of(&s,1000);uint8_t want_old[32],want_new[32];
    assert(!acct_pwl_key("firstpass1",&before,want_old));
    f.now+=1001;password(&s,1000,"firstpass1","secondpass2");                      /* own change, old password proved */
    const struct acct_record *after=record_of(&s,1000);assert(after && memcmp(after->salt,before.salt,16));      /* a new salt: the new key needs it */
    assert(!acct_pwl_key("secondpass2",after,want_new));
    assert(rekey_calls==1 && rekey_uid==1000 && !memcmp(rekey_old,want_old,32) && !memcmp(rekey_new,want_new,32) && memcmp(rekey_old,rekey_new,32));
    assert(!s.rekey.pending && azero((const uint8_t *)&s.rekey,sizeof(s.rekey)));                                 /* the keys are wiped after the call */
    /* a wrong old password changes nothing and hands over nothing */
    f.now+=1001;fake_request(&q,ACCT_PASSWORD,s.db.generation,1000,NULL,"thirdpass3");strcpy(q.old_password,"wrong");
    assert(fake_run(&s,1,&q,&r)==-EACCES && rekey_calls==1 && azero((const uint8_t *)&s.rekey,sizeof(s.rekey)));
    /* an administrator's reset of another account has no old password: no re-key (the list becomes unreadable, as after a reset in Windows 98) */
    f.now+=1001;password(&s,1001,NULL,"bobsnewpass1");
    assert(rekey_calls==1 && azero((const uint8_t *)&s.rekey,sizeof(s.rekey)));
    /* the next own change re-keys again, from the key of the password that is now current */
    uint8_t second[32];assert(!acct_pwl_key("secondpass2",record_of(&s,1000),second));
    f.now+=1001;password(&s,1000,"secondpass2","thirdpass3");
    assert(rekey_calls==2 && !memcmp(rekey_old,second,32) && !acct_pwl_key("thirdpass3",record_of(&s,1000),want_new) && !memcmp(rekey_new,want_new,32));
    acct_service_close(&s);fake_destroy(&f);
    puts("PASS ACCOUNT password change: the stored password list follows the user's own change (old key from the old salt, new key from the new), refused change and reset hand none, keys wiped");
}
static void network_logon_boundary(void)
{
    pwl_key_vectors();
    struct fake f;fake_init(&f);struct acct_service s;fake_boot(&f,&s);
    password(&s,1000,"","domainpass1");s.store.kernel.network_logon=account_domain;s.store.kernel.network_key=account_key;
    struct acct_request q;struct acct_response r;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"wrongpass");
    assert(fake_run(&s,0,&q,&r)==-EACCES && !domain_calls && !key_calls);f.now+=1001;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(!fake_run(&s,0,&q,&r) && domain_calls==1 && !domain_cancels && a32(f.last_outcome+68)==1);
    {   /* the key is derived from the password just verified, for this user and attempt, and handed over once */
        const struct acct_record *rec=NULL;for(unsigned i=0;i<s.db.count;i++)if(s.db.records[i].uid==1000)rec=&s.db.records[i];
        uint8_t want[32];assert(rec && !acct_pwl_key("domainpass1",rec,want));
        assert(key_calls==1 && key_uid==1000 && key_attempt && !memcmp(key_seen,want,32));acct_wipe(want,sizeof(want));
    }
    f.locked_session=7;f.intended_uid=1000;
    fake_request(&q,ACCT_UNLOCK,s.db.generation,1000,NULL,"domainpass1");
    assert(!fake_run(&s,0,&q,&r) && domain_calls==1 && key_calls==1);f.locked_session=0;
    f.peers[0].subject.safe_mode=1;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(!fake_run(&s,0,&q,&r) && domain_calls==1 && key_calls==1);f.peers[0].subject.safe_mode=0;
    /* Default local fallback is accepted by the network seam; an enforced
     * policy returns a typed failure instead of a session credential. */
    domain_error=-ENETUNREACH;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(fake_run(&s,0,&q,&r)==-ENETUNREACH && domain_calls==2 && domain_cancels==1 && a32(f.last_outcome+68)==4 && key_calls==1);   /* a refused network stage hands no key over */
    assert(azero(f.last_outcome+96,208));
    domain_error=0;f.fail_outcome=1;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(fake_run(&s,0,&q,&r)==-EAGAIN && domain_calls==3 && domain_cancels==2);
    f.fail_outcome=0;domain_stale=1;
    fake_request(&q,ACCT_AUTH,s.db.generation,1000,NULL,"domainpass1");
    assert(fake_run(&s,0,&q,&r)==-EAGAIN && domain_calls==4 && domain_cancels==3);
    assert(key_calls==3 && !s.active.occupied && !s.pending.occupied);   /* staged twice more; the kernel drops those keys with the cancelled records */
    acct_service_close(&s);fake_destroy(&f);
    puts("PASS ACCOUNT domain hook: authenticated user/attempt only, local refusal and unlock do not dial, require-validation blocks credential outcome, stale and undelivered jobs cancelled, secret request storage retired");
}
