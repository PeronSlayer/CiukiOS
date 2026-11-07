static int certificate_start(void *ctx,const struct cp_cert_request *q)
{
    struct cp_main *m=ctx;if(m->cert_job.started)return -EBUSY;m->cert_request=*q;
    return cp_job_start(&m->cert_job,certificate_work,m,notify_completion,m);
}
