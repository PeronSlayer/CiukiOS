/* Boot 162's mode lifecycle on the production desktop protocol/session. */
static unsigned seam_sets,seam_restores,seam_composes,seam_blacks;
static int seam_pause(struct desktop *dd,int pause)
{
    assert(dd==&d && d.v3_lease_state==1);
    if(pause==2)seam_blacks++;
    else if(pause==1)seam_composes++;
    return 0;
}
static int seam_lease(struct desktop *dd,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t gen)
{
    assert(dd==&d && pid==42);
    if(acquire){
        seam_sets++;
        d.v3_lease_tuple=(struct desk_lease_tuple){.token=seam_sets,.generation=gen,.mode=seam_sets,
            .scale=1,.surface={w,h,w*2,w*h*2,CIUKI_PRESENT_RGB565},.native_width=w,.native_height=h,.native_bpp=16};
    }else seam_restores++;
    assert(bpp==16);return 0;
}
static void seam_request(int root,unsigned id,unsigned w,unsigned h,int release)
{
    struct ciuki_message m;msg(&m,DESK_V3_LEASE,16,id,1);m.sender_pid=42;
    if(!release){desk_put32(m.data+16,1);desk_put32(m.data+20,w);desk_put32(m.data+24,h);desk_put32(m.data+28,16);}
    assert(!desk_v3_receive(&d,root,&m));flush();
}
static void modeseam_sequences(void)
{
    setup();d.time_ns=NULL;d.now_ns=1000000000ull;
    int root=peer(10,42),game=create(root,20,1,1,DESK_V3_POPUP,0);
    int menu=create(root,21,2,1,DESK_V3_POPUP,0);
    d.v3_lease=seam_lease;d.v3_present_pause=seam_pause;
    seam_sets=seam_restores=seam_composes=seam_blacks=0;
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
}
