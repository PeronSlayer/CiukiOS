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
#include "console_program.h"   /* fx-areafix-life2 */
static void test_selftest_shell_open(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    struct links_worker *previous=links_worker,*w=calloc(1,sizeof(*w)); assert(w);
    assert(!pthread_mutex_init(&w->mutex,NULL) && !pthread_cond_init(&w->changed,NULL));
    links_worker=w; w->desktop=&d; d.open_path=shell_open_path;
    fake_channel(90); int driver=desk_add_client(&d,90); assert(driver>=0);
    d.clients[driver].pid=77; d.clients[driver].hello=1;
    d.clients[driver].version=DESK_SHELL_VERSION; d.clients[driver].selftest=1;
    const char *paths[]={"/Documents/fixture.exe","/Documents/recipe.lnk","/Documents/game.bat"};
    for (unsigned k=0;k<3;k++) {
        struct ciuki_message request; unsigned len=(unsigned)strlen(paths[k]);
        desk_message(&request,DESK_LAUNCH,26+len);
        desk_put32(request.data+4,200+k); desk_put32(request.data+8,10);
        memcpy(request.data+12,"shell-open",10); desk_put32(request.data+22,len);
        memcpy(request.data+26,paths[k],len);
        drain(&d,driver); v2(&d,driver,77,&request);
        assert(w->launch_requested==4 && w->requested_origin==DESK_LAUNCH_SELFTEST);
        assert(w->open_requested && w->open_request.origin==DESK_LAUNCH_SELFTEST &&
               !queued(&d,driver,DESK_TASK_RESULT,NULL));
        /* Complete the worker mailbox, then control and clean up its child.
         * The adapter suite separately checks this origin through the broker. */
        w->launch_requested=0; w->completed_origin=w->requested_origin; w->requested_origin=0;
        w->completed=1; w->result=k==2 ? -ENOENT : 800+(int)k; w->open_missing=k==2;
        unsigned origin=w->completed_origin;
        links_service(&d);
        struct desk_packet replies[DESK_TX_MAX];
        assert(queued(&d,driver,DESK_TASK_RESULT,replies)==1 && replies[0].serial==200+k &&
               replies[0].request==DESK_LAUNCH && replies[0].result==(k==2 ? -ENOENT : 800+(int)k));
        if (k!=2) {
            int fixture=driver+1; struct desk_client *c=&d.clients[fixture];
            c->channel=91; c->pid=800+k; c->w32_client=1; c->launch_origin=origin;
            assert(!desk_areatest_interrupted(&d));
            memset(c,0,sizeof(*c)); c->channel=c->surface=-1;
        }
        assert(!w->open_requested && !w->completed);
    }
    drop_all(&d); desk_render_release(&d); fake_reset(); links_worker=previous;
    pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->mutex); free(w);
    puts("PASS fx-fglock shell-open self-test: deferred reply, absolute EXE/recipe/DOS provenance, controls and cleanup");
}
static void test_areatest_launch(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.authority_fd=-1;
    desk_program_add(&d,"areatest",elf,sizeof(elf));
    struct at_request q={.id="0aef82bf",.time=1795125960ull,.only="menu.start,gfx.gl",.standby=1};
    pid_source=700;
    uint32_t busy_pid=0;
    assert(!desk_areatest_busy(&d,&busy_pid) && !busy_pid);
    d.v3_lease_state=1; d.v3_lease_pid=999;
    assert(!strcmp(desk_areatest_busy(&d,&busy_pid),"display-lease") && busy_pid==999);
    assert(desk_areatest_start(&d,&q)==-EBUSY && !areatest_spawns && !desk_areatest_claim("areatest"));
    assert(desk_areatest_launch(&d,"files",NULL)==-EBUSY);
    d.v3_lease_state=d.v3_lease_pid=0;
    d.sh.lowres.memory.fullscreen=1;
    assert(!strcmp(desk_areatest_busy(&d,&busy_pid),"dos-fullscreen"));
    assert(desk_areatest_start(&d,&q)==-EBUSY && !areatest_spawns);
    d.sh.lowres.memory.fullscreen=0;
    struct desk_client *game=&d.clients[DESK_CLIENTS-1];
    game->channel=99; game->pid=999; game->launch_origin=DESK_LAUNCH_GAME;
    assert(!strcmp(desk_areatest_busy(&d,&busy_pid),"user-session") && busy_pid==999);
    assert(desk_areatest_start(&d,&q)==-EBUSY && !areatest_spawns);
    game->launch_origin=DESK_LAUNCH_RUN; game->fg_grant_ns=1; game->w32_client=1; game->minimized=1;
    assert(desk_areatest_start(&d,&q)==-EBUSY);   /* Alt+Tab does not end a game */
    game->launch_origin=DESK_LAUNCH_SELFTEST;
    assert(!desk_areatest_busy(&d,&busy_pid));   /* the test's own child is not a user's session */
    d.v3_lease_state=1; d.v3_lease_pid=999;
    assert(!desk_areatest_interrupted(&d));   /* the battery may switch its own fixture */
    game->launch_origin=DESK_LAUNCH_RUN;
    assert(desk_areatest_interrupted(&d));
    d.v3_lease_state=d.v3_lease_pid=0;
    game->launch_origin=DESK_LAUNCH_SCHEDULE;
    assert(!desk_areatest_busy(&d,&busy_pid));
    memset(game,0,sizeof(*game)); game->channel=game->surface=-1;
    int pid=desk_areatest_start(&d,&q);
    assert(pid==700 && areatest_spawns==1);
    puts("PASS fx-fglock self-test deferral: exclusive lease, DOS fullscreen, live/minimized user game, retry after exit, test and scheduled children excluded");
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
    /* fx-isoclean: both installed GL self-tests retain the bare launch name,
     * system path, window channel and benchmark arguments. */
    desk_program_add(&d,"gfxdemo",elf,sizeof(elf));
    const char *fullscreen[]={"--benchmark","5","--fullscreen"};
    const char *windowed[]={"--benchmark","3"};
    assert(desk_task_launch_args(&d,"gfxdemo",fullscreen,3)>0);
    assert(desk_task_launch_args(&d,"gfxdemo",windowed,2)>0);
    puts("PASS fx-isoclean gfxdemo: hidden system helper launches both installed GL self-tests");
    /* fx-areafix1 (LIFE), trial run d040c98b acc.lua/acc.tcc launch_refused
     * errno=1: a console program from the Start menu, Run or the self-test
     * opens in the Terminal ("--run=<name>" and its arguments); the self-test
     * driver, Setup helpers, Win32 programs and windowed programs do not. */
    assert(desk_program_console("lua") && desk_program_console("tcc"));
    assert(!desk_program_console("hello") && !desk_program_console("libc_smoke") && !desk_program_console("gfxdemo"));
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
    /* fx-areafix-life2: Close on exit. The console window closes when the
     * program ends (Windows 98) unless the program's own default (TCC and the
     * explicitly launched libc smoke test: console_program.h) or the shortcut's
     * setting keeps it; an explicit Start in is kept (--keep-directory). */
    for (size_t k=0;k<sizeof(desk_console_programs)/sizeof(desk_console_programs[0]);k++)
        assert(desk_program_console(desk_console_programs[k].name) ||
               !strcmp(desk_console_programs[k].name,"libc_smoke")); /* hidden probe retains explicit console defaults */
    assert(desk_console_program_find("lua") && !desk_console_program_find("terminal") && !desk_console_program_find("/Programs/lua"));
    assert(desk_console_program_target("/Programs/tcc") && !desk_console_program_target("/Documents/tcc") && !desk_console_program_target("/Programs/x/tcc"));
    assert(!desk_console_keep_open("lua",DESK_LINK_CONSOLE_DEFAULT) && desk_console_keep_open("tcc",DESK_LINK_CONSOLE_DEFAULT) &&
           !desk_console_keep_open("hello",DESK_LINK_CONSOLE_DEFAULT) && desk_console_keep_open("libc_smoke",DESK_LINK_CONSOLE_DEFAULT) &&
           desk_console_keep_open("lua",DESK_LINK_CONSOLE_KEEP) && !desk_console_keep_open("tcc",DESK_LINK_CONSOLE_CLOSE) &&
           !desk_console_keep_open("unknown",DESK_LINK_CONSOLE_DEFAULT));
    desk_program_add(&d,"tcc",elf,sizeof(elf));
    assert(desk_task_launch(&d,"tcc",NULL)>0 && areatest_argc==4 && !strcmp(areatest_argv[2],"--keep-open") && !strcmp(areatest_argv[3],"--run=tcc"));
    d.launch_console=DESK_LINK_CONSOLE_CLOSE;
    assert(desk_task_launch(&d,"tcc",NULL)>0 && areatest_argc==3 && !strcmp(areatest_argv[2],"--run=tcc"));
    d.launch_console=DESK_LINK_CONSOLE_KEEP; d.launch_cwd="/Documents/Projects";
    assert(desk_task_launch(&d,"lua",NULL)>0 && areatest_argc==5 && !strcmp(areatest_argv[2],"--keep-open") &&
           !strcmp(areatest_argv[3],"--keep-directory") && !strcmp(areatest_argv[4],"--run=lua"));
    d.launch_console=DESK_LINK_CONSOLE_DEFAULT; d.launch_cwd=NULL;
    /* The fallback shortcut route (no link worker) carries the record's setting and Start in. */
    static struct desk_launch_record link;
    memset(&link,0,sizeof(link)); strcpy(link.label,"Lua"); strcpy(link.target,"/Programs/lua"); strcpy(link.directory,"/Documents"); link.show=1;
    link.console=DESK_LINK_CONSOLE_KEEP;
    assert(desk_shell_open_record(&d,&link,0)>0 && areatest_argc==5 && !strcmp(areatest_argv[2],"--keep-open") &&
           !strcmp(areatest_argv[3],"--keep-directory") && !strcmp(areatest_argv[4],"--run=lua") && !d.launch_console && !d.launch_cwd);
    /* The .lnk codec keeps Close on exit in bits 16-17 of the hotkey word. */
    static uint8_t bytes[DESK_LINK_BYTES]; static struct desk_launch_record back;
    link.hotkey=0x0641; link.console=DESK_LINK_CONSOLE_CLOSE;
    unsigned n=desk_link_encode(&link,bytes,sizeof(bytes));
    assert(n && bytes[36]==0x41 && bytes[37]==0x06 && bytes[38]==1 && !bytes[39]);
    assert(desk_link_decode(bytes,n,&back) && back.hotkey==0x0641 && back.console==DESK_LINK_CONSOLE_CLOSE && !memcmp(&back,&link,sizeof(back)));
    bytes[38]=3; assert(!desk_link_decode(bytes,n,&back));      /* not a Close on exit value */
    bytes[38]=4; assert(!desk_link_decode(bytes,n,&back));      /* unknown bits */
    bytes[38]=0; assert(desk_link_decode(bytes,n,&back) && back.console==DESK_LINK_CONSOLE_DEFAULT);   /* a link written before: the default */
    link.console=3; assert(!desk_link_encode(&link,bytes,sizeof(bytes)));
    puts("PASS fx-areafix-life2 Close on exit: console windows close when the program ends; TCC and the explicitly launched libc smoke test keep theirs; the shortcut setting and Start in reach the Terminal; the .lnk keeps the setting");
    drop_all(&d); desk_render_release(&d); fake_reset();
    puts("PASS atfix areatest launch: the desktop's request reaches the child's argv (id, time, only, standby) through the production launcher");
}
