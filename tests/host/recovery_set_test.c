/* ST-14 private interfaces with real SHA-256 and owned transaction engine.
 * Privileged service/media boundaries are fixtures, never runtime substitutes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../apps/sysrecovery/recovery_set.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static struct sr_manifest manifest;
static uint8_t data[SR_PARTS][40000],staged[SR_PARTS][40000];
static unsigned admissions,prepares,writes,seals,aborts,applies,publishes,releases,reads,checks;
static unsigned stage_bytes[SR_PARTS];
static int revoked,source_bad,mutate_second_read,fail_prepare,fail_stage,fail_seal,fail_apply,fail_publish;
static int decision_error,decision_on_disk,decision_unknown,abort_error,admit_error;
static uintptr_t active_lease=91;
static int valid(void *p,const struct sr_identity *id)
{(void)p;checks++;assert(id->transaction==manifest.identity.transaction);return source_bad ? -ESTALE : 0;}
static int read_source(void *p,unsigned part,uint64_t at,void *out,unsigned n)
{
    (void)p;assert(part<SR_PARTS && at<=sizeof(data[part]) && n<=sizeof(data[part])-at);
    memcpy(out,data[part]+at,n);reads++;
    if(mutate_second_read && reads>8)((uint8_t *)out)[0]^=1;
    return 0;
}
static int admit(void *p,uintptr_t auth,const struct sr_manifest *m,uintptr_t *lease)
{
    (void)p;assert(auth==33 && m->identity.transaction==1);admissions++;
    if(admit_error)return admit_error;
    *lease=active_lease;return 0;
}
static int authorize(void *p,uintptr_t auth,uintptr_t lease)
{(void)p;assert(auth==33 && lease==active_lease);checks++;return revoked ? -EACCES : 0;}
static int prepare(void *p,uintptr_t lease,unsigned part,const struct sr_stream *s)
{
    (void)p;assert(lease==active_lease && s->bytes==40000);prepares++;
    return fail_prepare==(int)part+1 ? -EIO : 0;
}
static int stage(void *p,uintptr_t lease,unsigned part,uint64_t at,const void *in,unsigned n)
{
    (void)p;assert(lease==active_lease && part<SR_PARTS && at==stage_bytes[part] && n<=40000-at);
    writes++;if(fail_stage==(int)part+1)return -ENOSPC;
    memcpy(staged[part]+at,in,n);stage_bytes[part]+=n;return 0;
}
static int seal(void *p,uintptr_t lease,unsigned part,const uint8_t digest[32])
{
    (void)p;assert(lease==active_lease && stage_bytes[part]==40000);
    uint8_t actual[32];sha256(staged[part],40000,actual);assert(!memcmp(digest,actual,32));seals++;
    return fail_seal==(int)part+1 ? -EIO : 0;
}
static int abort_part(void *p,uintptr_t lease,unsigned part)
{
    (void)p;assert(lease==active_lease && part<SR_PARTS);aborts++;
    if(abort_error)return abort_error;
    stage_bytes[part]=0;return 0;
}
static int decide(void *p,uintptr_t lease,const struct sr_manifest *m)
{
    (void)p;assert(lease==active_lease && m->identity.transaction==1 && seals==4);
    /* The fixture can model a durable write whose flush reports failure. */
    return decision_error;
}
static int decision_status(void *p,uintptr_t lease,const struct sr_manifest *m)
{
    (void)p;assert(lease==active_lease && m->identity.transaction==1);
    return decision_unknown ? -EIO : decision_on_disk;
}
static int apply(void *p,uintptr_t lease,unsigned part,const struct sr_manifest *m)
{
    (void)p;assert(lease==active_lease && m->identity.transaction==1 && part<SR_PARTS && !publishes);applies++;
    return fail_apply==(int)part+1 ? -EIO : 0;
}
static int publish(void *p,uintptr_t lease,const struct sr_manifest *m)
{
    (void)p;assert(lease==active_lease && m->identity.transaction==1);publishes++;
    return fail_publish ? -EIO : 0;
}
static void release(void *p,uintptr_t lease)
{(void)p;assert(lease==active_lease);releases++;}
static const struct sr_source source={NULL,valid,read_source};
static const struct sr_restore_ops ops={NULL,admit,authorize,prepare,stage,seal,abort_part,decide,decision_status,apply,publish,release};
static void reset(void)
{
    admissions=prepares=writes=seals=aborts=applies=publishes=releases=reads=0;
    revoked=source_bad=mutate_second_read=fail_prepare=fail_stage=fail_seal=fail_apply=fail_publish=0;
    decision_error=decision_unknown=abort_error=admit_error=0;decision_on_disk=1;
    memset(stage_bytes,0,sizeof(stage_bytes));memset(&manifest,0,sizeof(manifest));
    manifest.identity=(struct sr_identity){1,42,7,8,{1,2,3}};
    for(unsigned i=0;i<SR_PARTS;i++) {
        for(unsigned j=0;j<40000;j++)data[i][j]=(uint8_t)(j*13+i);
        manifest.stream[i].bytes=40000;manifest.stream[i].generation=i==SR_ACCOUNTS ? 7 : 8;
        sha256(data[i],40000,manifest.stream[i].digest);
    }
}
static void test_restore(void)
{
    reset();struct sr_restore r={0};assert(sr_manifest_valid(&manifest));
    assert(!sr_restore_start(&r,&ops,33,&manifest,&source));
    assert(r.phase==SR_COMPLETE && !r.lease && admissions==1 && prepares==4 && writes==8 && applies==4 && publishes==1 && releases==1);
    assert(sr_restore_resume(&r)==-EINVAL);
    reset();r=(struct sr_restore){0};manifest.stream[SR_OWNERS].generation++;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EINVAL && !admissions);
    reset();r=(struct sr_restore){0};data[3][39999]^=1;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EILSEQ && !admissions && !writes);
    reset();r=(struct sr_restore){0};source_bad=1;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-ESTALE && !admissions);
    reset();r=(struct sr_restore){0};admit_error=-EPERM;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EPERM && !writes && !releases);
    reset();r=(struct sr_restore){0};mutate_second_read=1;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EILSEQ && !applies && !publishes && releases==1 && r.phase==SR_ABORTED);
    for(unsigned part=1;part<=SR_PARTS;part++)for(unsigned stage=0;stage<3;stage++) {
        reset();r=(struct sr_restore){0};
        if(stage==0)fail_prepare=(int)part;else if(stage==1)fail_stage=(int)part;else fail_seal=(int)part;
        assert(sr_restore_start(&r,&ops,33,&manifest,&source)<0);
        assert(r.phase==SR_ABORTED && aborts==part && !applies && !publishes && releases==1);
    }
    reset();r=(struct sr_restore){0};fail_stage=2;abort_error=-EIO;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EIO && r.phase==SR_ABORTING && r.lease && !releases);
    abort_error=0;assert(sr_restore_resume(&r)==-ENOSPC && r.phase==SR_ABORTED && releases==1);
    /* A failed commit-intent write may have landed. No stage is aborted
     * until status proves absence; uncertain status retains the lease. */
    reset();r=(struct sr_restore){0};decision_error=-EIO;decision_unknown=1;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EIO && r.phase==SR_DECIDING && !aborts && !releases && !applies);
    assert(sr_restore_resume(&r)==-EIO && r.phase==SR_DECIDING && !aborts);
    decision_unknown=0;
    assert(!sr_restore_resume(&r) && r.phase==SR_COMPLETE && applies==4 && releases==1);
    reset();r=(struct sr_restore){0};decision_error=-EIO;decision_on_disk=0;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EIO);
    assert(sr_restore_resume(&r)==-EIO && r.phase==SR_ABORTED && aborts==4 && !applies);
    for(unsigned part=1;part<=SR_PARTS;part++) {
        reset();r=(struct sr_restore){0};fail_apply=(int)part;
        assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EIO && r.phase==SR_COMMITTED && r.lease && !releases && !aborts);
        revoked=1;assert(sr_restore_resume(&r)==-EACCES && !releases && !publishes);
        revoked=0;fail_apply=0;assert(!sr_restore_resume(&r) && r.phase==SR_COMPLETE && applies==5 && releases==1);
    }
    reset();r=(struct sr_restore){0};fail_publish=1;
    assert(sr_restore_start(&r,&ops,33,&manifest,&source)==-EIO && r.phase==SR_COMMITTED && applies==4 && !releases);
    fail_publish=0;assert(!sr_restore_resume(&r) && applies==4 && publishes==2 && releases==1);
    puts("PASS ST-14 restore: full verification before write lease, source mutation, all staging failures, revocation, uncertain decision, partial apply and publication retry");
}
static uint8_t frozen[SR_PARTS][40000];
static unsigned freezes,thaws,closes;
static int capture_fail,thaw_error,capture_revoked;
static int capture_authorize(void *p,uintptr_t auth)
{(void)p;assert(auth==33);return capture_revoked ? -EACCES : 0;}
static int capture_freeze(void *p,uintptr_t auth,struct sr_identity *id,uintptr_t *barrier)
{(void)p;assert(auth==33);*id=manifest.identity;*barrier=77;freezes++;return 0;}
static int capture_snapshot(void *p,uintptr_t barrier,unsigned part,struct sr_stream *stream,uintptr_t *lease)
{
    (void)p;assert(barrier==77 && part<SR_PARTS);*lease=part+101;
    if(capture_fail==(int)part+1)return -EIO;
    *stream=manifest.stream[part];memcpy(frozen[part],data[part],40000);return 0;
}
static int capture_thaw(void *p,uintptr_t barrier)
{(void)p;assert(barrier==77);thaws++;return thaw_error;}
static int capture_validate(void *p,uintptr_t lease,const struct sr_identity *id,unsigned part)
{(void)p;assert(lease==part+101 && id->account_generation==7);return capture_revoked ? -ESTALE : 0;}
static int capture_read(void *p,uintptr_t lease,uint64_t at,void *out,unsigned n)
{(void)p;assert(lease>=101 && lease<105 && at<=40000 && n<=40000-at);memcpy(out,frozen[lease-101]+at,n);return 0;}
static void capture_close(void *p,uintptr_t lease)
{(void)p;assert(lease>=101 && lease<105);closes++;}
static const struct sr_capture_ops capture_ops={NULL,capture_authorize,capture_freeze,capture_snapshot,capture_thaw,capture_validate,capture_read,capture_close};
static void test_capture(void)
{
    reset();struct sr_capture c={0};struct sr_source retained;
    assert(!sr_capture_begin(&c,&capture_ops,33) && freezes==1 && thaws==1 && !closes);
    assert(!sr_capture_source(&c,&retained));
    data[3][0]^=1;assert(!sr_verify(&c.manifest,&retained)); /* live writes cannot change snapshot */
    uint8_t page[8];assert(retained.read(retained.ctx,SR_PARTS,0,page,8)==-EINVAL);
    capture_revoked=1;assert(retained.read(retained.ctx,0,0,page,8)==-EACCES);
    assert(!sr_capture_end(&c) && closes==4);capture_revoked=0;
    for(unsigned i=1;i<=SR_PARTS;i++) {
        reset();c=(struct sr_capture){0};capture_fail=(int)i;closes=0;
        assert(sr_capture_begin(&c,&capture_ops,33)==-EIO && !c.barrier && closes==i);
    }
    reset();capture_fail=0;c=(struct sr_capture){0};thaw_error=-EIO;closes=0;
    assert(sr_capture_begin(&c,&capture_ops,33)==-EIO && c.barrier && closes==4);
    thaw_error=0;assert(!sr_capture_end(&c) && !c.barrier && closes==4);
    puts("PASS ST-14 capture: coherent generation barrier, all immutable stream leases, SHA-256, revocation, every partial snapshot and failed thaw ownership");
}
static int medium_changed,wrong_set,record_kind,record_size,exchange_error;
static unsigned media_calls,media_releases;
static int media_validate(void *p,uintptr_t lease,const struct sr_media_identity *id)
{(void)p;assert(lease && id->device);return medium_changed ? -ESTALE : 0;}
static int media_record(void *p,uintptr_t lease,int write,void *data_out,unsigned cap,unsigned *n,enum sr_record_status *status)
{
    (void)p;(void)write;(void)data_out;assert(lease && cap);media_calls++;
    *n=(unsigned)record_size;*status=(enum sr_record_status)record_kind;return 0;
}
static int media_simple(void *p,uintptr_t lease){(void)p;assert(lease);return 0;}
static int media_position(void *p,uintptr_t lease,uint64_t *file,uint64_t *record)
{(void)p;assert(lease);*file=*record=0;return 0;}
static int media_exchange(void *p,uintptr_t lease,const struct sr_media_identity *expected,struct sr_media_identity *actual,uintptr_t *next)
{
    (void)p;assert(lease);if(exchange_error)return exchange_error;
    *actual=*expected;actual->generation++;if(wrong_set)actual->set[0]^=1;*next=lease+1;return 0;
}
static void media_release(void *p,uintptr_t lease){(void)p;assert(lease);media_releases++;}
static struct sr_media medium(void)
{
    struct sr_media m={.ops={NULL,media_validate,media_record,media_simple,media_simple,media_position,media_exchange,media_release},
        .identity={.set={1},.cartridge=1,.device=4,.generation=10},.lease=9};
    return m;
}
static void test_media(void)
{
    struct sr_media m=medium();uint8_t buffer[512];unsigned bytes=0;enum sr_record_status status;
    record_kind=SR_RECORD;record_size=512;
    assert(!sr_media_record(&m,1,buffer,512,&bytes,&status) && bytes==512 && status==SR_RECORD);
    record_kind=SR_FILEMARK;record_size=0;
    assert(!sr_media_record(&m,0,buffer,512,&bytes,&status) && !bytes && status==SR_FILEMARK);
    record_kind=SR_END_MEDIA;
    assert(!sr_media_record(&m,0,buffer,512,&bytes,&status) && status==SR_END_MEDIA);
    uint64_t file=7,record=8;
    assert(!sr_media_filemark(&m) && !sr_media_rewind(&m));
    assert(!sr_media_position(&m,&file,&record) && !file && !record);
    exchange_error=-ECANCELED;assert(sr_media_next(&m)==-ECANCELED && m.lease==9 && !media_releases);
    exchange_error=0;assert(!sr_media_next(&m) && m.lease==10 && m.identity.cartridge==2 && media_releases==1);
    wrong_set=1;assert(sr_media_next(&m)==-EAGAIN && m.lease==10 && m.failed && media_releases==2);
    sr_media_close(&m);assert(!m.lease && media_releases==3);
    wrong_set=0;m=medium();medium_changed=1;
    unsigned before=media_calls;assert(sr_media_record(&m,0,buffer,512,&bytes,&status)==-ESTALE && media_calls==before && !bytes);
    file=7;record=8;assert(sr_media_position(&m,&file,&record)==-ESTALE && file==7 && record==8);
    medium_changed=0;m=medium();record_kind=SR_RECORD;record_size=511;
    assert(sr_media_record(&m,1,buffer,512,&bytes,&status)==-EIO && !bytes);
    m=medium();record_kind=-1;record_size=0;
    assert(sr_media_record(&m,0,buffer,512,&bytes,&status)==-EIO);
    puts("PASS ST-14 media: record/filemark/EOM separation, generation check, short write rejection, cancelled/wrong-set exchange and lease handoff");
}
int main(void)
{
    test_restore();test_capture();test_media();printf("PASS recovery-set interfaces: %u validated boundaries\n",checks);return 0;
}
