/* Boot 164: production desktop protocol, GDI holder pages and replacement. */
static void hlmenu5_pointer_owner(void)
{
    setup(); d.time_ns=NULL; d.now_ns=1000000000ull;
    int root=peer(10,42),a=create_at(root,20,1,DESK_V3_POPUP,0,0,640,480);
    int b=create_at(root,21,2,DESK_V3_POPUP,80,40,480,360);
    df_tid(root,a,101,101); df_tid(root,b,102,101);
    d.v3_lease=seam_lease; d.v3_present_pause=seam_pause;
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    seam_sets=seam_restores=seam_composes=seam_blacks=seam_resumes=0;seam_refuse=0;
    desk_focus(&d,a);seam_request(root,1,640,480,0);
    /* A non-exclusive relative request carries CLIP, as USER's pointer
     * publisher does; bare RELATIVE is invalid on the v3 wire. */
    const unsigned settings[]={DESK_V3_CLIP,DESK_V3_CLIP|DESK_V3_RELATIVE,DESK_V3_CLIP|DESK_V3_RELATIVE};
    for(unsigned k=0;k<sizeof(settings)/sizeof(*settings);k++) {
        desk_focus(&d,a);
        struct ciuki_message m;msg(&m,DESK_V3_POINTER,20,1,1);m.sender_pid=42;
        desk_put32(m.data+16,settings[k]);
        desk_put32(m.data+28,k==1 ? 640 : 30);desk_put32(m.data+32,k==1 ? 480 : 20);
        assert(!desk_v3_receive(&d,root,&m));
        desk_lease_route_tick(&d);route_count=0;
        desk_focus(&d,b);desk_lease_route_tick(&d);
        assert(d.v3_pointer_window==a+1 && route_count==1);
        const struct ciuki_input_lease *s=&route_calls[0];
        assert((s->flags&(CIUKI_INPUT_LEASE_ARM|CIUKI_INPUT_LEASE_COVER))==
               (CIUKI_INPUT_LEASE_ARM|CIUKI_INPUT_LEASE_COVER));
        assert(!!(s->flags&CIUKI_INPUT_LEASE_CLIP)==!!(settings[k]&DESK_V3_CLIP));
        assert(!!(s->flags&CIUKI_INPUT_LEASE_RELATIVE)==!!(settings[k]&DESK_V3_RELATIVE));
        struct desk_box origin=desk_content(&d.clients[b]),clip=d.clients[a].v3_clip;
        assert(s->window==2 && s->origin_x==origin.x && s->origin_y==origin.y);
        if(settings[k]&DESK_V3_CLIP)
            assert(s->clip_x==clip.x && s->clip_y==clip.y && s->clip_w==clip.w && s->clip_h==clip.h);
        printf("TRACE fx-hlmenu5 M2 owner=1 focus=2 clip=%u relative=%u disarms=0\n",
               !!(s->flags&CIUKI_INPUT_LEASE_CLIP),!!(s->flags&CIUKI_INPUT_LEASE_RELATIVE));
        fflush(stdout);
    }
    desk_drop_client(&d,root);flush();cleanup();
    puts("PASS fx-hlmenu5 M2: COVER target B retains same-thread A's clip and non-exclusive relative input");
}
static void hlmenu5_step(const char *step)
{
    desk_v3_present_update(&d); desk_lease_route_tick(&d); flush();
    unsigned disarms=0;
    for (unsigned k=0;k<route_count;k++) if (!(route_calls[k].flags&CIUKI_INPUT_LEASE_ARM)) disarms++;
    printf("TRACE fx-hlmenu5 desktop %s disarms=%u composes=%u black=%u route=%s\n",
        step,disarms,seam_composes,seam_blacks,desk_lease_route_state(&d));
    fflush(stdout);
    assert(!disarms && !seam_composes && !seam_blacks && !d.v3_lease_composed && !d.v3_mode_hold_until);
    assert(!strcmp(desk_lease_route_state(&d),"armed-cover"));
    route_count=0;
}
static void hlmenu5_sequences(void)
{
    setup(); d.time_ns=NULL; d.now_ns=1000000000ull;
    int root=peer(10,42),menu=create_at(root,20,1,DESK_V3_POPUP,0,0,640,480);
    df_tid(root,menu,101,101);
    d.v3_lease=seam_lease; d.v3_present_pause=seam_pause;
    d.lease_route=fake_lease_route; route_count=0; route_error=0;
    seam_sets=seam_restores=seam_composes=seam_blacks=seam_resumes=0;seam_refuse=0;
    desk_focus(&d,menu);seam_request(root,1,640,480,0);
    hlmenu5_step("launch");
    int video=create_at(root,21,2,DESK_V3_POPUP,80,40,480,360);
    df_tid(root,video,102,202);desk_focus(&d,video);
    hlmenu5_step("intro-video");
    for(unsigned frame=0;frame<3;frame++)hlmenu5_step("intro-frame");
    place_state(root,video,2);desk_focus(&d,menu);hlmenu5_step("intro-close");
    int page=create_at(root,22,3,DESK_V3_POPUP,0,0,640,480);
    df_tid(root,page,103,101);desk_focus(&d,page);hlmenu5_step("load-game");
    place_state(root,page,2);desk_focus(&d,menu);hlmenu5_step("load-close");
    int game=create_at(root,23,4,DESK_V3_POPUP,0,0,800,600);
    df_tid(root,game,104,101);desk_focus(&d,game);seam_request(root,4,800,600,0);
    hlmenu5_step("menu-game");
    /* Menu shown before game hides, then the CDS carrier replaces in place. */
    place_state(root,menu,0);desk_focus(&d,menu);place_state(root,game,2);
    hlmenu5_step("game-menu-visible");
    int carrier=create_size(root,24,5,1,DESK_V3_POPUP|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT,0,32,32);
    df_tid(root,carrier,105,101);desk_focus(&d,menu);
    d.clients[game].v3_cds_borrower=1; /* A previous GL tuple is not a borrower of the menu mode. */
    seam_request_flags(root,5,640,480,DESK_V3_LEASE_CARRIER);
    assert(!d.clients[game].v3_cds_borrower);
    hlmenu5_step("game-menu-replace");
    assert(d.v3_lease_generation==3 && seam_sets==3 && !seam_restores);
    /* Page focus need not cover the screen. USER receives clicks directly. */
    place_state(root,video,0);desk_focus(&d,video);hlmenu5_step("return-popup-clicks");
    desk_drop_client(&d,root);flush();cleanup();
    puts("PASS fx-hlmenu5 desktop boot164: launch, AVI, Load Game, replacement, return clicks");
}
