/* atfix: the area self-test's launch, from the desktop's request to the
 * child's argv to areatest main's request parser.
 *
 * The defect: desk_areatest_poll started /Programs/areatest with
 * desk_task_launch(d, "areatest", "--request=<id>"). launch_prepare
 * (desktop.c) appends that single argument only for programs that take a
 * file or a page, so the child got argv = {areatest} and areatest main()
 * printed "No self-test request for this run.". This test runs the production
 * desk_areatest_start, the production launcher and the production parser.
 * Included by shell_launch_test.c (spawn seam).
 * SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/model.h"
static void test_areatest_launch(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.authority_fd=-1;
    desk_program_add(&d,"areatest",elf,sizeof(elf));
    struct at_request q={.id="0aef82bf",.time=1795125960ull,.only="menu.start,gfx.gl",.standby=1};
    pid_source=700;
    int pid=desk_areatest_start(&d,&q);
    assert(pid==700 && areatest_spawns==1);
    /* the child's argv, parsed the way areatest main() parses it */
    char *child[9]; assert(areatest_argc>=5);
    for (int i=0;i<areatest_argc;i++) child[i]=areatest_argv[i];
    child[areatest_argc]=NULL;
    assert(!strcmp(child[0],"areatest"));
    struct at_request got; char *rest[16]; int count=0;
    assert(!at_request_from_args(&got,areatest_argc,child,rest,&count));
    assert(!strcmp(got.id,q.id) && got.time==q.time && !strcmp(got.only,q.only) && got.standby==1);
    assert(count==1 && !strcmp(rest[0],"areatest"));  /* nothing the accessory parser (acc_args) would refuse */
    /* a request without only/standby, and the stale single-argument form */
    struct at_request plain={.id="0aef82c0",.time=7};
    assert(desk_areatest_start(&d,&plain)>0);
    for (int i=0;i<areatest_argc;i++) child[i]=areatest_argv[i];
    assert(!at_request_from_args(&got,areatest_argc,child,rest,&count) && !got.only[0] && !got.standby && got.time==7);
    char *stale[]={"areatest","--request=0aef82bf"};
    assert(at_request_from_args(&got,2,stale,rest,&count)==-1);        /* the old argv carried no time */
    char *bare[]={"areatest"};
    assert(at_request_from_args(&got,1,bare,rest,&count)==-1);
    /* the cause itself: the single-argument launcher drops the word for this program */
    assert(desk_task_launch(&d,"areatest","--request=0aef82bf")>0);
    assert(areatest_argc==1 || !strstr(areatest_argv[areatest_argc-1],"--request="));
    drop_all(&d); desk_render_release(&d); fake_reset();
    puts("PASS atfix areatest launch: the desktop's request reaches the child's argv (id, time, only, standby) through the production launcher");
}
