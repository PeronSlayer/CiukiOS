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
    /* fx-areafix1 (LIFE), trial run d040c98b acc.lua/acc.tcc launch_refused
     * errno=1: a console program from the Start menu, Run or the self-test
     * opens in the Terminal ("--run=<name>" and its arguments); the self-test
     * driver, Setup helpers, Win32 programs and windowed programs do not. */
    assert(desk_program_console("lua") && desk_program_console("tcc") && desk_program_console("hello") &&
           desk_program_console("libc_smoke"));
    assert(!desk_program_console("some-third-party-program"));   /* unknown: keeps its window channel */
    assert(!desk_program_console("areatest") && !desk_program_console("files") && !desk_program_console("terminal") &&
           !desk_program_console("dialer") && !desk_program_console("cdplayer") && !desk_program_console("calc") &&
           !desk_program_console("/Programs/lua") && !desk_program_console(""));
    desk_program_add(&d,"terminal",elf,sizeof(elf)); desk_program_add(&d,"lua",elf,sizeof(elf));
    areatest_spawns=0;
    assert(desk_task_launch(&d,"lua",NULL)>0 && areatest_spawns==1 && areatest_argc==3);
    assert(!strcmp(areatest_argv[0],"terminal") && !strcmp(areatest_argv[1],"--channel-fd=3") && !strcmp(areatest_argv[2],"--run=lua"));
    const char *words[]={"/Documents/game.lua","fast"};
    assert(desk_task_launch_args(&d,"lua",words,2)>0 && areatest_spawns==2 && areatest_argc==5);
    assert(!strcmp(areatest_argv[2],"--run=lua") && !strcmp(areatest_argv[3],"/Documents/game.lua") && !strcmp(areatest_argv[4],"fast"));
    assert(desk_task_launch(&d,"lua","/Documents/game.lua")>0 && areatest_argc==4 && !strcmp(areatest_argv[3],"/Documents/game.lua"));
    puts("PASS fx-areafix1 console programs: Lua and TCC open in the Terminal (--run=<name> and arguments); helpers and windowed programs do not");
    drop_all(&d); desk_render_release(&d); fake_reset();
    puts("PASS atfix areatest launch: the desktop's request reaches the child's argv (id, time, only, standby) through the production launcher");
}
