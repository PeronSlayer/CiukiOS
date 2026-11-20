/* fx-pif: a DOS window's Windows 98 PIF settings in the production desktop
 * (protocol DOS_POLICY): Run, the exclusive mouse, the Windows shortcut keys
 * given to the program, the screen saver, the program shortcut keys (running
 * window and stored profiles), the DOS Box command argument and Files'
 * settings launch. Included by shell_launch_test.c. SPDX-License-Identifier: MIT */
static int pif_policy_message(struct ciuki_message *m, uint32_t flags, uint32_t keys, uint32_t hotkey, uint32_t run, unsigned length)
{
    desk_message(m,DESK_DOS_POLICY,length); m->data[0]=DESK_SHELL_VERSION;
    desk_put32(m->data+4,flags); desk_put32(m->data+8,keys); desk_put32(m->data+12,hotkey); desk_put32(m->data+16,run);
    struct desk_packet p; return desk_parse(m,1,NULL,&p);
}
static void pif_policy(struct desktop *d, int index, uint32_t pid, uint32_t flags, uint32_t keys, uint32_t hotkey, uint32_t run)
{ struct ciuki_message m; assert(pif_policy_message(&m,flags,keys,hotkey,run,20)); v2(d,index,pid,&m); }
static void pif_key(struct desktop *d, int code, int value)
{ struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=value}; desk_input(d,&e); }
static unsigned pif_keys_routed(const struct desktop *d, int index, int code)
{
    static struct desk_packet r[DESK_TX_MAX]; unsigned n=queued(d,index,DESK_KEY,r), hits=0;
    for (unsigned k=0;k<n;k++) hits+=r[k].event.code==code && r[k].event.value==1;
    return hits;
}
#define PIF_ALT 0x38
static const struct desk_program *pif_program(const struct desktop *d, const char *name)
{ for (unsigned k=0;k<d->program_count;k++) if (!strcmp(d->programs[k].name,name)) return &d->programs[k]; assert(0); return NULL; }
static int pif_client(const struct desktop *d, uint32_t pid)
{ for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].channel>=0 && d->clients[k].pid==pid) return k; return -1; }
static void test_fx_pif_desktop(void)
{
    /* The wire: flags 0..3, keys within the PIF key bits, a Ctrl or Alt
     * shortcut key, Run 0..2, exactly 20 bytes from a client. */
    struct ciuki_message m;
    assert(pif_policy_message(&m,3,CIUKI_DOSVM_KEYS,'D'|0x600u,2,20) && pif_policy_message(&m,0,0,0,0,20));
    assert(!pif_policy_message(&m,4,0,0,0,20) && !pif_policy_message(&m,0,0x10,0,0,20) && !pif_policy_message(&m,0,0,0,3,20));
    assert(!pif_policy_message(&m,0,0,'D'|0x100u,0,20) && !pif_policy_message(&m,0,0,0x1000u|'D',0,20) && !pif_policy_message(&m,0,0,0x600u,0,20));
    assert(!pif_policy_message(&m,0,0,0,0,24) && !pif_policy_message(&m,0,0,0,0,16));
    { struct desk_packet p; pif_policy_message(&m,0,0,0,0,20); assert(!desk_parse(&m,0,NULL,&p)); }   /* client to desktop only */

    static struct desktop d;
    fake_reset(); next_pair=100; pid_source=900; desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    d.launch=launch_program; d.terminate=fake_terminate; d.authority_fd=-1;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    desk_program_add(&d,"dosbox",elf,sizeof(elf)); desk_program_add(&d,"files",elf,sizeof(elf)); desk_program_add(&d,"demo",elf,sizeof(elf));
    /* A DOS program's launch: the DOS Box gets the command it types, so the
     * program's profile and PIF apply (desk_w32_dos_command, Files, shortcuts). */
    expect_dosbox[0]="C:\\GAMES\\X.EXE -y"; unsigned spawns=dosbox_spawns;
    int box_pid=desk_task_launch(&d,"dosbox","C:\\GAMES\\X.EXE -y"); assert(box_pid>0 && dosbox_spawns==spawns+1);
    expect_dosbox[0]=NULL;
    int box=pif_client(&d,(uint32_t)box_pid); assert(box>=0 && d.clients[box].dosbox && !d.clients[box].dos_policy);
    /* Run maximised arrives before CREATE_WINDOW; Alt+Tab, Ctrl+Esc, Alt+Space,
     * Alt+Esc and PrtSc go to the program; exclusive mouse; no screen saver. */
    message_for(&d,box,(uint32_t)box_pid,DESK_HELLO,4);
    uint32_t given=CIUKI_DOSVM_KEY_ALT_TAB|CIUKI_DOSVM_KEY_CTRL_ESC|CIUKI_DOSVM_KEY_ALT_SPACE|CIUKI_DOSVM_KEY_ALT_ESC|CIUKI_DOSVM_KEY_PRTSC;
    pif_policy(&d,box,(uint32_t)box_pid,DESK_DOS_EXCLUSIVE,CIUKI_DOSVM_KEYS&~given,'D'|0x600u,2);
    assert(d.clients[box].dos_policy && d.clients[box].initial_show==3 && d.clients[box].dos_hotkey==('D'|0x600u));
    fake_surface(120,640,480,0x0000aa);
    desk_message(&m,DESK_CREATE_WINDOW,16+3); m.fd_count=1; m.fds[0]=120;
    desk_put32(m.data+4,640); desk_put32(m.data+8,480); desk_put32(m.data+12,3); memcpy(m.data+16,"DOS",3);
    v2(&d,box,(uint32_t)box_pid,&m);
    struct desk_box work=desk_work_area(&d);
    assert(d.clients[box].window && !d.clients[box].resizable && d.clients[box].frame.x==work.x && d.clients[box].frame.y==work.y &&
           !d.clients[box].initial_show && d.focus==box);
    /* fx-deskopen: its first frame (a launched window is neither on the screen nor under the pointer before it). */
    desk_message(&m,DESK_DAMAGE,20); desk_put32(m.data+4,0); desk_put32(m.data+8,0); desk_put32(m.data+12,640); desk_put32(m.data+16,480);
    v2(&d,box,(uint32_t)box_pid,&m); assert(!d.clients[box].awaiting_frame && desk_scene_visible(&d,&d.clients[box]));
    /* Exclusive mode: the focused DOS window holds the pointer, clipped to
     * its client area and hidden; motion beyond it reaches the program clamped. */
    struct desk_box content=desk_content(&d.clients[box]);
    assert(d.v3_pointer_window==box+1 && (d.clients[box].v3_pointer&(DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_HIDDEN))==(DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_HIDDEN));
    drain(&d,box);
    struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=4000,.value2=4000}; desk_input(&d,&motion);
    assert(d.mouse_x==content.x+content.w-1 && d.mouse_y==content.y+content.h-1 && d.v3_cursor_hidden);
    { static struct desk_packet r[DESK_TX_MAX]; unsigned n=queued(&d,box,DESK_MOTION,r);
      assert(n && r[n-1].event.value==content.w-1 && r[n-1].event.value2==content.h-1); }
    /* The keys given to the program reach it; the desktop does nothing. */
    drain(&d,box);
    pif_key(&d,PIF_ALT,1); pif_key(&d,DU_KEY_TAB,1); pif_key(&d,DU_KEY_TAB,0);
    assert(!d.sh.switcher && pif_keys_routed(&d,box,DU_KEY_TAB)==1 && pif_keys_routed(&d,box,PIF_ALT)==1 && d.v3_pointer_window==box+1);
    pif_key(&d,DU_KEY_SPACE,1); pif_key(&d,DU_KEY_SPACE,0); assert(!d.sh.levels && pif_keys_routed(&d,box,DU_KEY_SPACE)==1);
    pif_key(&d,DU_KEY_ESC,1); pif_key(&d,DU_KEY_ESC,0); assert(d.focus==box && pif_keys_routed(&d,box,DU_KEY_ESC)==1);
    pif_key(&d,PIF_ALT,0);
    pif_key(&d,0x1d,1); pif_key(&d,DU_KEY_ESC,1); pif_key(&d,DU_KEY_ESC,0); pif_key(&d,0x1d,0);
    assert(!d.sh.levels && pif_keys_routed(&d,box,DU_KEY_ESC)==2);
    pif_key(&d,CIUKI_KEY_PRINTSCREEN,1); pif_key(&d,CIUKI_KEY_PRINTSCREEN,0); assert(pif_keys_routed(&d,box,CIUKI_KEY_PRINTSCREEN)==1);
    /* The screen saver does not start while this program is in the foreground. */
    d.sh.cfg.saver_enabled=1; d.sh.cfg.saver_seconds=1; d.saver_idle=1; d.now_ns=5000000000ull;
    desk_saver_tick(&d); assert(!d.saver_active);
    /* Windows keeps every key again: Alt+Tab is the switcher and frees the pointer. */
    pif_policy(&d,box,(uint32_t)box_pid,DESK_DOS_EXCLUSIVE|DESK_DOS_SAVER,CIUKI_DOSVM_KEYS,'D'|0x600u,0);
    drain(&d,box);
    pif_key(&d,PIF_ALT,1); pif_key(&d,DU_KEY_TAB,1);
    assert(d.sh.switcher && !d.v3_pointer_window && !pif_keys_routed(&d,box,DU_KEY_TAB));
    pif_key(&d,DU_KEY_TAB,0); pif_key(&d,PIF_ALT,0); assert(!d.sh.switcher && d.focus==box && !d.v3_pointer_window);
    /* A click in the window takes the pointer back (Windows 98 exclusive mode). */
    d.mouse_x=content.x+10; d.mouse_y=content.y+10;
    struct ciuki_input_event click={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
    desk_input(&d,&click); click.value=0; desk_input(&d,&click);
    assert(d.v3_pointer_window==box+1);
    d.saver_idle=1; d.now_ns=9000000000ull; desk_saver_tick(&d); assert(d.saver_active);   /* SAVER allowed now */
    { struct ciuki_input_event wake={.type=CIUKI_INPUT_KEY,.code=0x2a,.value=1}; assert(desk_saver_input(&d,&wake)); d.saver_idle=d.now_ns; }
    /* The shortcut key of the running program: another window has the focus. */
    pid_source=950; int demo_pid=launch_program(&d,pif_program(&d,"demo"));
    assert(demo_pid==950); int demo=pif_client(&d,950); assert(demo>=0);
    window(&d,demo,950,121,"Demo"); assert(d.focus==demo && !d.v3_pointer_window);       /* focus away: released */
    /* A DOS_POLICY from another program changes nothing. */
    pif_policy(&d,demo,950,DESK_DOS_EXCLUSIVE,0,'Q'|0x600u,2); assert(!d.clients[demo].dos_policy);
    pif_key(&d,0x1d,1); pif_key(&d,PIF_ALT,1); pif_key(&d,CIUKI_KEY_D,1); pif_key(&d,CIUKI_KEY_D,0);
    pif_key(&d,PIF_ALT,0); pif_key(&d,0x1d,0);
    assert(d.focus==box && d.v3_pointer_window==box+1);
    desk_minimize(&d,box); assert(d.clients[box].minimized && d.focus!=box);
    pif_key(&d,0x1d,1); pif_key(&d,PIF_ALT,1); pif_key(&d,CIUKI_KEY_D,1); pif_key(&d,CIUKI_KEY_D,0);
    pif_key(&d,PIF_ALT,0); pif_key(&d,0x1d,0);
    assert(!d.clients[box].minimized && d.focus==box);
    /* Run minimised: the DOS Box states it once its program's command is
     * typed (the VM takes typed keys only with the focus); the desktop
     * minimises the window once, and a repeated policy changes nothing. */
    pif_policy(&d,box,(uint32_t)box_pid,DESK_DOS_SAVER,CIUKI_DOSVM_KEYS,'D'|0x600u,1);
    assert(d.clients[box].minimized && d.focus!=box && d.clients[box].dos_run==1);
    pif_policy(&d,box,(uint32_t)box_pid,DESK_DOS_SAVER,CIUKI_DOSVM_KEYS,'D'|0x600u,1); assert(d.clients[box].minimized);
    desk_minimize(&d,box); assert(!d.clients[box].minimized && d.focus==box);
    pif_policy(&d,box,(uint32_t)box_pid,DESK_DOS_EXCLUSIVE|DESK_DOS_SAVER,CIUKI_DOSVM_KEYS,'D'|0x600u,1); assert(!d.clients[box].minimized);
    /* A stored profile's shortcut key starts its program (the links worker's scan). */
    d.dos_hotkeys[0]=(struct desk_dos_hotkey){'K'|0x600u,"C:\\KEEN\\KEEN1.EXE -x","KEEN1"}; d.dos_hotkey_count=1;
    expect_dosbox[0]="--name=KEEN1"; expect_dosbox[1]="C:\\KEEN\\KEEN1.EXE -x"; spawns=dosbox_spawns;
    pif_key(&d,0x1d,1); pif_key(&d,PIF_ALT,1); pif_key(&d,CIUKI_KEY_K,1); pif_key(&d,CIUKI_KEY_K,0);
    pif_key(&d,PIF_ALT,0); pif_key(&d,0x1d,0);
    assert(dosbox_spawns==spawns+1);
    expect_dosbox[0]=expect_dosbox[1]=NULL;
    /* A running program's key wins over the stored one. */
    d.dos_hotkeys[0].hotkey='D'|0x600u; spawns=dosbox_spawns; desk_focus(&d,demo);
    pif_key(&d,0x1d,1); pif_key(&d,PIF_ALT,1); pif_key(&d,CIUKI_KEY_D,1); pif_key(&d,CIUKI_KEY_D,0);
    pif_key(&d,PIF_ALT,0); pif_key(&d,0x1d,0);
    assert(dosbox_spawns==spawns && d.focus==box);
    d.dos_hotkey_count=0;
    /* Files opens a DOS program's PIF pages in the DOS Box sheet; nobody else may. */
    pid_source=960; int files_pid=launch_program(&d,pif_program(&d,"files"));
    int files=pif_client(&d,(uint32_t)files_pid); assert(files>=0 && d.clients[files].program==DESK_APP_FILES);
    window(&d,files,(uint32_t)files_pid,122,"Files");
    expect_dosbox[0]="--settings=/GAMES/X.EXE"; spawns=dosbox_spawns;
    assert(launch_request(&d,files,(uint32_t)files_pid,"dosbox","--settings=/GAMES/X.EXE")>0 && dosbox_spawns==spawns+1);
    expect_dosbox[0]=NULL;
    assert(launch_request(&d,files,(uint32_t)files_pid,"dosbox","--settings=GAMES/X.EXE")==-EPERM);
    assert(launch_request(&d,files,(uint32_t)files_pid,"dosbox","C:\\GAMES\\X.EXE")==-EPERM);
    assert(launch_request(&d,demo,950,"dosbox","--settings=/GAMES/X.EXE")==-EPERM);
    drop_all(&d); fake_reset();
    puts("PASS fx-pif desktop: DOS_POLICY wire and authority, Run maximised at the work area's corner, exclusive mouse capture/clip/hide, "
         "given Windows keys routed, screen saver held, shortcut keys switch to or start the program, DOS Box command argument, Files settings launch");
}
