/* Exact production callback, with only pthread startup failing at its seam.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/certificates.h"
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
struct cp_job { int started; };
struct cp_main { struct cp_job cert_job;struct cp_cert_request cert_request; };
static void certificate_work(void *ctx) { (void)ctx;assert(0); }
static void notify_completion(void *ctx) { (void)ctx;assert(0); }
static int cp_job_start(struct cp_job *job,void (*work)(void *),void *ctx,void (*notify)(void *),void *arg)
{ (void)job;(void)work;(void)ctx;(void)notify;(void)arg;return -EAGAIN; }
#include "certificate_start.inc"
int main(void)
{
    struct cp_main main={0};struct cp_cert_request q={0};strcpy(q.password,"must-be-erased");
    assert(certificate_start(&main,&q)==-EAGAIN);
    for(size_t i=0;i<sizeof(main.cert_request.password);i++)assert(main.cert_request.password[i]==0 && "failed_certificate_worker_start_erases_password");
    assert(!strcmp(q.password,"must-be-erased"));
    puts("PASS certificate worker callback: failed thread startup erases copied password");fflush(stdout);return 0;
}
