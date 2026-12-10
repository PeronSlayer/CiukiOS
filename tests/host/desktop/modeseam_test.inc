/* Boot 162's mode lifecycle on the production desktop protocol/session. */
static unsigned seam_sets,seam_restores,seam_composes,seam_blacks,seam_resumes;
static int seam_refuse; /* fx-modeseam round 2: the kernel refuses the next grant */
static int seam_pause(struct desktop *dd,int pause)
{
    assert(dd==&d && d.v3_lease_state==1);
    if(pause==2)seam_blacks++;
    else if(pause==1)seam_composes++;
    else seam_resumes++;
    return 0;
}
static int seam_lease(struct desktop *dd,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t gen)
{
    assert(dd==&d && pid==42);
    if(acquire && seam_refuse){int e=seam_refuse;seam_refuse=0;return e;}
    if(acquire){
        seam_sets++;
        d.v3_lease_tuple=(struct desk_lease_tuple){.token=seam_sets,.generation=gen,.mode=seam_sets,
            .scale=1,.surface={w,h,w*2,w*h*2,CIUKI_PRESENT_RGB565},.native_width=w,.native_height=h,.native_bpp=16};
    }else seam_restores++;
    assert(bpp==16);return 0;
}
static void seam_request_flags(int root,unsigned id,unsigned w,unsigned h,unsigned flags)
{
    struct ciuki_message m;msg(&m,DESK_V3_LEASE,16,id,1);m.sender_pid=42;
    if(flags){desk_put32(m.data+16,flags);desk_put32(m.data+20,w);desk_put32(m.data+24,h);desk_put32(m.data+28,16);}
    assert(!desk_v3_receive(&d,root,&m));flush();
}
static void seam_request(int root,unsigned id,unsigned w,unsigned h,int release)
{ seam_request_flags(root,id,w,h,release ? 0u : 1u); }
/* fx-modeseam round 2 (review M1, H2). */
static int seam_session(int *game,int *console)
{
    setup();d.time_ns=NULL;d.now_ns=1000000000ull;
    int root=peer(10,42);*game=create(root,20,1,1,DESK_V3_POPUP,0);
    *console=create(root,22,3,1,0,0);
    df_tid(root,*game,101,101);df_tid(root,*console,103,202);
    d.v3_lease=seam_lease;d.v3_present_pause=seam_pause;
    seam_sets=seam_restores=seam_composes=seam_blacks=seam_resumes=0;seam_refuse=0;
    place_state(root,*console,0);place_state(root,*game,0);
    /* Quake III's mode is ChangeDisplaySettings (the process's: fx-deskfocus
     * Decision 2 keeps it across its threads' activations). */
    desk_focus(&d,*game);seam_request_flags(root,1,640,480,1u|DESK_V3_LEASE_CDS);
    assert(d.v3_lease_state==1 && seam_sets==1);
    return root;
}
/* M1, fx-u13glerror: the lease drawable hides while a window of another
 * thread of the program is shown (Quake III's error console beside its
 * OpenGL window): composed at once in the held mode, no black hold, no
 * revoke; the drawable's return resumes direct frames, same tuple. */
static void modeseam_m1_console(void)
{
    int game,console,root=seam_session(&game,&console);
    uint32_t token=d.v3_lease_tuple.token;
    place_state(root,game,2);desk_v3_present_update(&d);flush();
    if(!d.v3_lease_composed)fprintf(stderr,"M1 console: composed=%u composes=%u blacks=%u hold=%llu\n",
        d.v3_lease_composed,seam_composes,seam_blacks,(unsigned long long)d.v3_mode_hold_until);
    assert(d.v3_lease_composed && seam_composes==1 && !d.v3_mode_hold_until && !seam_blacks);
    assert(d.v3_lease_state==1 && d.v3_lease_tuple.token==token && !seam_restores);
    place_state(root,game,0);desk_focus(&d,game);desk_v3_present_update(&d);flush();
    assert(!d.v3_lease_composed && seam_resumes==1 && d.v3_lease_tuple.token==token && !seam_restores);
    puts("PASS fx-modeseam desktop M1: other-thread console composed at once over the hidden drawable, resume keeps the tuple");
    desk_drop_client(&d,root);flush();cleanup();
}
/* M1: a window of the drawable's own thread (Half-Life's menu dialog,
 * boot 162) is the program's next mode: black hold, no composition while a
 * new mode may come. When the hold expires with that window still shown
 * (no new mode came), it is composed in the program's mode: the lease is
 * kept (hiding a window does not end the mode) and no hold starts again.
 * When the program's last window hides, the hold expires into the return,
 * and activating its windows again grants nothing (no regrant loop). */
static void modeseam_m1_dialog(void)
{
    int game,console,root=seam_session(&game,&console);
    int dialog=create(root,23,4,1,DESK_V3_POPUP,0);df_tid(root,dialog,104,101);place_state(root,dialog,0);
    place_state(root,console,2);desk_focus(&d,game);desk_v3_present_update(&d);flush();
    assert(d.v3_lease_state==1 && !d.v3_lease_composed && desk_scene_visible(&d,&d.clients[dialog]));
    uint32_t token=d.v3_lease_tuple.token;
    unsigned composes=seam_composes,blacks=seam_blacks;
    place_state(root,game,2);desk_v3_present_update(&d);flush();
    if(d.v3_lease_composed || seam_blacks!=blacks+1 || seam_composes!=composes)
        fprintf(stderr,"M1 dialog: state=%u composed=%u composes=%u/%u blacks=%u/%u hold=%llu\n",d.v3_lease_state,
            d.v3_lease_composed,seam_composes,composes,seam_blacks,blacks,(unsigned long long)d.v3_mode_hold_until);
    assert(!d.v3_lease_composed && d.v3_mode_hold_until && seam_blacks==blacks+1 && seam_composes==composes);
    d.now_ns=d.v3_mode_hold_until-1;desk_v3_present_update(&d);flush();
    assert(d.v3_mode_hold_until && !d.v3_lease_composed && seam_composes==composes);
    d.now_ns++;desk_v3_present_update(&d);flush();
    if(!d.v3_lease_composed)fprintf(stderr,"M1 dialog expiry: state=%u composed=%u restores=%u\n",d.v3_lease_state,
        d.v3_lease_composed,seam_restores);
    assert(d.v3_lease_state==1 && d.v3_lease_tuple.token==token && d.v3_lease_composed && !d.v3_mode_hold_until);
    assert(seam_composes==composes+1 && seam_blacks==blacks+1 && !seam_restores && d.clients[game].v3_lease_wanted);
    for(unsigned again=0;again<3;again++){   /* no new hold while the dialog stays shown */
        d.now_ns+=W32_DISPLAY_GRACE_MS*1000000ull;desk_v3_present_update(&d);flush();
    }
    assert(d.v3_lease_state==1 && d.v3_lease_composed && seam_composes==composes+1 && seam_blacks==blacks+1);
    assert(seam_sets==1 && !seam_restores && !d.v3_mode_hold_until);
    puts("PASS fx-modeseam desktop M1: same-thread dialog held black, then composed in the program's mode at expiry, lease kept");
    /* The dialog hides while the program stays active (focus moving to
     * another application revokes at once, fx-alttab): the hold restarts. */
    d.clients[dialog].minimized=2;desk_v3_present_update(&d);flush();
    if(!d.v3_mode_hold_until || seam_blacks!=blacks+2)fprintf(stderr,"M1 last hide: state=%u composed=%u hold=%llu blacks=%u/%u "
        "restores=%u dialog=%d game=%d console=%d\n",d.v3_lease_state,d.v3_lease_composed,(unsigned long long)d.v3_mode_hold_until,
        seam_blacks,blacks,seam_restores,desk_scene_visible(&d,&d.clients[dialog]),desk_scene_visible(&d,&d.clients[game]),
        desk_scene_visible(&d,&d.clients[console]));
    assert(d.v3_mode_hold_until && seam_blacks==blacks+2 && !seam_restores);
    d.now_ns=d.v3_mode_hold_until;desk_v3_present_update(&d);flush();
    assert(!d.v3_lease_state && seam_restores==1);
    for(unsigned again=0;again<3;again++){
        desk_focus(&d,dialog);desk_focus(&d,game);desk_v3_present_update(&d);flush();
        d.now_ns+=W32_DISPLAY_GRACE_MS*1000000ull;desk_v3_present_update(&d);flush();
    }
    if(seam_sets!=1)fprintf(stderr,"M1 regrant loop: sets=%u restores=%u\n",seam_sets,seam_restores);
    assert(seam_sets==1 && seam_restores==1 && !d.v3_lease_state && !d.clients[game].v3_lease_wanted);
    puts("PASS fx-modeseam desktop M1: last window hidden, hide expiry ends the mode, activation regrants nothing");
    desk_drop_client(&d,root);flush();cleanup();
}
/* H2: another window of the program asks for the next mode while the
 * drawable holds its mode (a CDS carrier beside a DirectDraw window); the
 * kernel refuses before the scanout changed and keeps the old tuple black.
 * The desktop resumes it: the program keeps its mode. */
static void modeseam_h2_resume(void)
{
    setup();d.time_ns=NULL;d.now_ns=1000000000ull;
    int root=peer(10,42),game=create(root,20,1,1,DESK_V3_POPUP,0);
    int carrier=create_size(root,21,2,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
    df_tid(root,game,101,101);df_tid(root,carrier,102,101);
    d.v3_lease=seam_lease;d.v3_present_pause=seam_pause;
    seam_sets=seam_restores=seam_composes=seam_blacks=seam_resumes=0;seam_refuse=0;
    desk_focus(&d,game);seam_request(root,1,640,480,0);
    uint32_t token=d.v3_lease_tuple.token;
    seam_refuse=-EIO;
    struct ciuki_message m;msg(&m,DESK_V3_LEASE,16,2,1);m.sender_pid=42;
    desk_put32(m.data+16,DESK_V3_LEASE_CARRIER);desk_put32(m.data+20,800);desk_put32(m.data+24,600);desk_put32(m.data+28,16);
    int refused=desk_v3_receive(&d,root,&m);flush();   /* the RESULT carries the refusal to USER */
    if(seam_resumes!=1)fprintf(stderr,"H2 desktop: resumes=%u state=%u hold=%llu\n",seam_resumes,d.v3_lease_state,
        (unsigned long long)d.v3_mode_hold_until);
    assert(d.v3_lease_state==1 && d.v3_lease_tuple.token==token && d.v3_lease_window==d.clients[game].window_id);
    assert(seam_resumes==1 && !seam_restores && !d.v3_mode_hold_until && !d.v3_lease_composed);
    printf("PASS fx-modeseam desktop H2: refused replacement (result %d) resumes the kept mode and tuple\n",refused);
    desk_drop_client(&d,root);flush();cleanup();
}
static void modeseam_round2(void)
{ modeseam_m1_console();modeseam_m1_dialog();modeseam_h2_resume(); }
static void modeseam_sequences(void)
{
    setup();d.time_ns=NULL;d.now_ns=1000000000ull;
    int root=peer(10,42),game=create(root,20,1,1,DESK_V3_POPUP,0);
    int menu=create(root,21,2,1,DESK_V3_POPUP,0);
    /* Trial boot 162: Half-Life's game window 67629 and its menu dialog
     * 67585 are windows of one GUI thread (tid 74). */
    df_tid(root,game,67629,74);df_tid(root,menu,67585,74);
    d.v3_lease=seam_lease;d.v3_present_pause=seam_pause;
    seam_sets=seam_restores=seam_composes=seam_blacks=seam_resumes=0;seam_refuse=0;
    desk_focus(&d,game);
    seam_request(root,1,1024,768,0);
    seam_request(root,1,0,0,1);
    assert(d.v3_mode_released && d.v3_mode_hold_until && !seam_restores);
    uint64_t deadline=d.v3_mode_hold_until;
    d.now_ns+=400000000;desk_v3_present_update(&d);
    assert(d.v3_mode_hold_until==deadline); /* polls never prolong a release */
    seam_request(root,2,800,600,0);
    assert(d.v3_lease_state==1 && !d.v3_mode_hold_until && !seam_restores);
    seam_request(root,2,0,0,1);seam_request(root,2,640,480,0);
    assert(seam_sets==3 && !seam_restores && !seam_composes);
    puts("PASS fx-modeseam desktop launch: 3 requested sets, 0 desktop restores/composes");
    seam_request(root,2,0,0,1);seam_request(root,1,1024,768,0);
    assert(seam_sets==4 && !seam_restores && !seam_composes);
    puts("PASS fx-modeseam desktop menu-game: 1 requested set, 0 desktop restores/composes");
    desk_focus(&d,menu); /* same process keeps its display ownership */
    d.clients[game].minimized=2;desk_v3_present_update(&d);
    assert(d.v3_mode_hold_until && !d.v3_lease_composed && !seam_composes);
    seam_request(root,1,0,0,1);d.now_ns+=1147000000ull;
    seam_request(root,2,800,600,0);seam_request(root,2,0,0,1);seam_request(root,2,640,480,0);
    assert(seam_sets==6 && !seam_restores && !seam_composes);
    puts("PASS fx-modeseam desktop game-menu: hide + 1147ms gap, 2 requested sets, 0 desktop restores/composes");
    seam_request(root,2,0,0,1);deadline=d.v3_mode_hold_until;
    d.now_ns=deadline-1;desk_v3_present_update(&d);assert(!seam_restores);
    d.now_ns=deadline;desk_v3_present_update(&d);
    assert(seam_restores==1 && !d.v3_lease_state);
    unsigned presents=fake_presents;
    assert(!desk_redraw(&d) && fake_presents==presents+1);
    puts("PASS fx-modeseam desktop grace: restores once at 1500ms, no poll extension");
    seam_request(root,2,640,480,0);seam_request(root,2,0,0,1);
    int other=create(peer(11,84),30,1,1,DESK_V3_OVERLAPPED,0);
    desk_focus(&d,other);
    assert(seam_restores==2 && !d.v3_lease_state);
    puts("PASS fx-modeseam desktop deactivation: another process cancels the grace immediately");
    cleanup();
    modeseam_round2();
}
