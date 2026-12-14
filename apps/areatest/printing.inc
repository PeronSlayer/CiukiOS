/* The queue and every output belong to this check; no installed printer,
 * default, port, WIN.INI entry or spooler service is changed. SPDX-License-Identifier: MIT */
#include "../libprint/print.h"
static int ui_print_prepare(void)
{
    ui_path("Print",ui.print_root,sizeof(ui.print_root));
    if(mkdir(ui.print_root,0700))return -errno;
    if(cp_init(ui.print_root))return -errno;
    static const char *const names[]={"Area Text","Area PS","Area PCL"};
    static const char *const files[]={"text.out","ps.out","pcl.out"};
    /* about 6 KiB since the printer list holds the user's connections too (continuation 19): not on a 4 KiB frame */
    struct cp_config *config=calloc(1,sizeof(*config));
    if(!config)return -ENOMEM;
    config->magic=CP_CONFIG_MAGIC;config->version=1;config->default_printer=1;
    for(unsigned i=0;i<3;i++) {
        struct cp_printer *p=&config->printers[i];p->present=1;p->driver=i;cp_page_default(&p->page);
        snprintf(p->name,sizeof(p->name),"%s",names[i]);
        snprintf(p->port,sizeof(p->port),"%s/%s",ui.print_root,files[i]);
    }
    int saved=cp_config_save(ui.print_root,config),error=errno;
    free(config);
    if(saved)return -error;
    ui.printing=1;return 0;
}
static int ui_print_drain(struct app *a)
{
    uint64_t t=du_now();
    for(;;) {
        unsigned offline=0;
        int e=cp_service_next(ui.print_root,&offline);
        if(e<0 || offline)return e<0 ? -errno:-EIO;
        unsigned ids[CP_JOBS];int left=cp_job_ids(ui.print_root,ids);
        if(left<0)return -errno;
        if(!left)return 0;
        if(!e || elapsed_ms(t)>=60000 || a->closed)return -ETIMEDOUT;
        sleep_ms(a,1);
    }
}
static int ui_print_drivers(struct app *a)
{
    static const char text[]="AreaPrint42";
    for(unsigned i=0;i<3;i++)if(cp_submit_text(ui.print_root,i,"CiukiOS area print check",text,sizeof(text)-1,NULL,NULL)<=0)return -errno;
    return ui_print_drain(a);
}
