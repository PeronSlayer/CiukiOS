/* Boot 167: 8622 launcher show, 8693 game hide with capture,
 * 8701 800x600 CDS, 8774 640x480 CDS, 8844/8870 repeated show,
 * 9378..9453 six menu click pairs. Numeric records only. */
static void hlmenu6_round2(const char *only)
{
    setup();d.time_ns=NULL;d.now_ns=1000000000ull;
    int root=peer(10,42),helper=create_at(root,20,1,DESK_V3_POPUP,0,0,640,480);
    int game=create_at(root,21,2,DESK_V3_POPUP,0,0,800,600);
    df_tid(root,helper,69633,101);df_tid(root,game,69677,101);
    d.v3_lease=seam_lease;d.v3_present_pause=seam_pause;
    d.lease_route=fake_lease_route;route_count=0;route_error=0;
    seam_sets=seam_restores=seam_composes=seam_blacks=seam_resumes=0;seam_refuse=0;
    desk_focus(&d,helper);
    struct ciuki_message m;
    if(!strcmp(only,"restore-intent")) {
        int foreign=peer(30,99),other=create(foreign,31,1,1,DESK_V3_POPUP,0);
        desk_focus(&d,helper);
        d.clients[helper].v3_style|=DESK_V3_NOTASK|DESK_V3_FRAME_EXACT;
        seam_request_flags(root,1,640,480,DESK_V3_LEASE_CARRIER);
        desk_focus(&d,game);seam_request_flags(root,2,800,600,1|DESK_V3_LEASE_CDS);
        assert(!d.clients[helper].v3_lease_wanted && d.clients[game].v3_lease_wanted);
        d.clients[other].v3_lease_wanted=1; /* dormant, another process */
        msg(&m,DESK_V3_LEASE,16,1,1);m.sender_pid=99;desk_put32(m.data+16,DESK_V3_LEASE_RESTORE);
        assert(desk_v3_receive(&d,foreign,&m)==-EACCES);
        assert(d.v3_lease_state==1 && d.clients[game].v3_lease_wanted);
        d.v3_reactivate_pending=helper+1;
        m.sender_pid=42;assert(!desk_v3_receive(&d,root,&m));flush();
        assert(!d.v3_lease_state && seam_restores==1);
        unsigned sets=seam_sets;
        desk_focus(&d,game);desk_v3_reactivate(&d,game);flush();
        desk_focus(&d,helper);desk_v3_reactivate(&d,helper);flush();
        printf("TRACE fx-hlmenu6 r2 restore-intent wanted=%u regrants=%u other_wanted=%u black=%u\n",
            d.clients[game].v3_lease_wanted,seam_sets-sets,d.clients[other].v3_lease_wanted,seam_blacks);fflush(stdout);
        assert(!d.clients[game].v3_lease_wanted && !d.clients[game].v3_lease_cds &&
            !d.clients[game].v3_lease_keep && !d.v3_reactivate_pending && seam_sets==sets);
        assert(d.clients[other].v3_lease_wanted && !seam_blacks);
        d.clients[other].v3_lease_wanted=0;desk_drop_client(&d,foreign);
    } else {
        int leased=strstr(only,"ordinary")==NULL;
        if(leased) {
            seam_request_flags(root,2,800,600,1);
            d.clients[game].v3_cds_borrower=1; /* renderer-owned front, not the GDI route exemption */
        }
        /* A helper carries ordinary clip and nonexclusive relative input.
         * Its capture must end on hide, but not the input's clip/relative. */
        msg(&m,DESK_V3_POINTER,20,1,1);m.sender_pid=42;
        desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_RELATIVE);
        desk_put32(m.data+20,10);desk_put32(m.data+24,20);
        desk_put32(m.data+28,200);desk_put32(m.data+32,100);
        assert(!desk_v3_receive(&d,root,&m));
        struct desk_box clip=d.clients[helper].v3_clip;
        if (!strstr(only,"foreground")) desk_focus(&d,game);
        assert(d.v3_pointer_window==helper+1);
        place_state(root,helper,strstr(only,"minimize") ? 1 : 2);desk_lease_route_tick(&d);flush();
        assert(d.focus==game);
        int owner=d.v3_pointer_window-1;
        printf("TRACE fx-hlmenu6 r2 %s pointer=%d flags=%u route=%s\n",only,owner,
            owner>=0 ? d.clients[owner].v3_pointer : 0,desk_lease_route_state(&d));fflush(stdout);
        assert(owner>=0 && d.clients[owner].v3_pointer==(DESK_V3_CLIP|DESK_V3_RELATIVE));
        assert(!memcmp(&clip,&d.clients[owner].v3_clip,sizeof(clip)));
        if(leased) {
            assert(route_count && route_calls[route_count-1].window==2);
            assert((route_calls[route_count-1].flags&(CIUKI_INPUT_LEASE_CLIP|CIUKI_INPUT_LEASE_RELATIVE))==
                (CIUKI_INPUT_LEASE_CLIP|CIUKI_INPUT_LEASE_RELATIVE));
        }
        /* Moving to another input still drops the shared state. */
        int other=create_at(root,22,3,DESK_V3_POPUP,0,0,800,600);df_tid(root,other,69680,202);
        desk_focus(&d,game);desk_focus(&d,other);assert(!d.v3_pointer_window);
        d.clients[game].v3_lease_wanted=0;desk_v3_revoke(&d);
    }
    desk_drop_client(&d,root);flush();cleanup();
    puts("PASS fx-hlmenu6 r2 desktop");
}
static void hlmenu6_transition(unsigned step)
{
    uint64_t hold_ns=d.v3_mode_hold_until>d.now_ns ? d.v3_mode_hold_until-d.now_ns : 0;
    printf("TRACE fx-hlmenu6 desktop step=%u black=%u software_hold_ms=%llu\n",
        step,seam_blacks,(unsigned long long)((hold_ns+999999ull)/1000000ull));fflush(stdout);
    /* The hardware callback is instantaneous in this fixture. Count only
     * requested black compositions and the production software deadline. */
    assert(!seam_blacks && !hold_ns);
}
static void hlmenu6_sequences(const char *only)
{
    setup();d.time_ns=NULL;d.now_ns=1000000000ull;
    int root=peer(10,42),menu=create_at(root,20,1,DESK_V3_POPUP,0,0,640,480);
    int game=create_at(root,21,2,DESK_V3_POPUP,0,0,1024,768);
    df_tid(root,menu,69633,101);df_tid(root,game,69677,101);
    d.v3_lease=seam_lease;d.v3_present_pause=seam_pause;
    d.lease_route=fake_lease_route;route_count=0;route_error=0;
    seam_sets=seam_restores=seam_composes=seam_blacks=seam_resumes=0;seam_refuse=0;
    desk_focus(&d,game);seam_request_flags(root,2,1024,768,1|DESK_V3_LEASE_CDS);
    hlmenu6_transition(0);
    struct ciuki_message m;msg(&m,DESK_V3_POINTER,20,2,1);m.sender_pid=42;
    desk_put32(m.data+16,DESK_V3_CAPTURE);assert(!desk_v3_receive(&d,root,&m));
    desk_lease_route_tick(&d);route_count=0;
    place_state(root,menu,0);desk_focus(&d,menu);
    /* Boot 167's retained renderer capture while the launcher is active. */
    assert(!desk_v3_receive(&d,root,&m));assert(d.v3_pointer_window==game+1);
    place_state(root,game,2);
    desk_v3_present_update(&d);desk_lease_route_tick(&d);flush();
    hlmenu6_transition(1);
    /* 8701 and 8774: the intervening 800x600 and 640x480 requests precede
     * the returned-menu clicks, rather than following the input check. */
    unsigned sets=seam_sets;
    seam_request_flags(root,1,800,600,1|DESK_V3_LEASE_CDS);
    hlmenu6_transition(2);
    seam_request_flags(root,1,640,480,1|DESK_V3_LEASE_CDS);
    hlmenu6_transition(3);
    desk_v3_present_update(&d);desk_lease_route_tick(&d);flush();
    assert(seam_sets==sets+2 && !seam_restores && !seam_blacks);
    if(!strcmp(only,"input")) {
        printf("TRACE fx-hlmenu6 desktop return route=%s pointer=%d target=%u black=%u\n",
            desk_lease_route_state(&d),d.v3_pointer_window,
            route_count ? route_calls[route_count-1].window : 0,seam_blacks);fflush(stdout);
        assert(!d.v3_pointer_window && !strcmp(desk_lease_route_state(&d),"armed-cover"));
        assert(route_count && route_calls[route_count-1].window==1);
        assert(!d.clients[menu].minimized && d.clients[game].minimized);
        place_state(root,game,0);assert(!desk_v3_receive(&d,root,&m));
        place_state(root,game,1);desk_lease_route_tick(&d);
        assert(!d.v3_pointer_window && !strcmp(desk_lease_route_state(&d),"armed-cover"));
    } else {
        /* Explicit CDS(NULL) is a restore, distinct from an in-place CDS.
         * No hardware elapsed time is invented by this protocol fixture. */
        msg(&m,DESK_V3_LEASE,16,1,1);m.sender_pid=42;desk_put32(m.data+16,DESK_V3_LEASE_RESTORE);
        assert(!desk_v3_receive(&d,root,&m));flush();
        hlmenu6_transition(4);
        printf("TRACE fx-hlmenu6 desktop restore state=%u restores=%u black=%u\n",
            d.v3_lease_state,seam_restores,seam_blacks);fflush(stdout);
        assert(!d.v3_lease_state && seam_restores==1 && !seam_blacks && !d.v3_mode_hold_until);
    }
    desk_drop_client(&d,root);flush();cleanup();
    puts("PASS fx-hlmenu6 desktop boot167");
}
