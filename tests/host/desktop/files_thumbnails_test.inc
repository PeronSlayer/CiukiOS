/* SPDX-License-Identifier: MIT
 * Replay the real Files worker; a gate makes placeholder publication deterministic. */
static int thumb_hold,thumb_entered,thumb_opens;
static pthread_t thumb_ui_thread;
static int thumb_open(void *ctx,const char *path,int flags)
{
    if (!flags && strstr(path,"/Thumbs/") && !pthread_equal(pthread_self(),thumb_ui_thread)) {
        __atomic_add_fetch(&thumb_opens,1,__ATOMIC_RELAXED);
        __atomic_store_n(&thumb_entered,1,__ATOMIC_RELEASE);
        while (__atomic_load_n(&thumb_hold,__ATOMIC_ACQUIRE)) {
            struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
        }
    }
    return fake_vfs.open(ctx,path,flags);
}
static void thumb_tick(void)
{
    struct du_event tick={.type=DU_EV_TICK,.id=3}; raw_files_event(&ui,&tick,&app);
}
static void thumb_wait(unsigned previews)
{
    for (unsigned turn=0;turn<5000;turn++) {
        thumb_tick();
        unsigned ready=0;
        for (unsigned i=0;LIST()->previews && i<LIST()->count;i++) ready+=LIST()->previews[i]!=NULL;
        if (ready==previews) return;
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    assert(!"thumbnail worker timed out");
}
static void thumbnail_tests(const char *fixtures)
{
    assert(fixtures);
    fake_image_tree(); fake_create("/Documents/Thumbs",FM_DIR);
    const char *names[]={"Landscape.BMP","Landscape.PNG","Landscape.JPG","Landscape.GIF","Oversized.PNG"};
    for (unsigned i=0;i<5;i++) {
        char path[1200]; snprintf(path,sizeof(path),"%s/%s",fixtures,names[i]);
        FILE *f=fopen(path,"rb"); assert(f);
        snprintf(path,sizeof(path),"/Documents/Thumbs/%s",names[i]);
        int node=fake_file(path,0,0); assert(node>=0);
        size_t bytes=fread(fake_nodes[node].data,1,FAKE_DATA,f); assert(bytes && !ferror(f));
        fake_nodes[node].meta.size=bytes; fclose(f);
    }
    int huge=fake_file("/Documents/Thumbs/TooBig.BMP",64,0); assert(huge>=0);
    fake_nodes[huge].meta.size=4u*1024u*1024u+1;
    fake_file("/Documents/Thumbs/Broken.GIF",50,0);
    fake_file("/Documents/Thumbs/Program.exe",50,0);
    fake_create("/Documents/Thumbs/Folder",FM_DIR);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    struct fm_vfs fs=fake_vfs; fs.open=thumb_open;
    thumb_ui_thread=pthread_self(); thumb_entered=thumb_opens=0; thumb_hold=1;
    assert(!files_setup(&app,&ui,&fs,"/Documents/Thumbs"));
    activate(373); assert(LIST()->view==DU_THUMBS && !app.loading && LIST()->count==9);
    thumb_tick();
    for (unsigned turn=0;!__atomic_load_n(&thumb_entered,__ATOMIC_ACQUIRE) && turn<5000;turn++) {
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    assert(__atomic_load_n(&thumb_entered,__ATOMIC_ACQUIRE));
    for (unsigned i=0;i<LIST()->count;i++) assert(!LIST()->previews[i] && app.rows[i].icon32);
    dump("thumbnails-pending");
    /* The real UI continues to render and navigate the grid while I/O is blocked. */
    fm_select(&app.model,0,0); files_update(&app);
    unsigned cols=0; struct du_rect first=du_list_row(LIST(),0);
    for (unsigned i=0;i<LIST()->count;i++) if (du_list_row(LIST(),i).y==first.y) cols++;
    assert(first.w==96 && first.h==96 && cols>=2);
    key(DU_KEY_RIGHT); assert(app.model.active==1);
    key(DU_KEY_DOWN); assert(app.model.active==1+cols);
    key(DU_KEY_LEFT); assert(app.model.active==cols);
    __atomic_store_n(&thumb_hold,0,__ATOMIC_RELEASE);
    thumb_wait(4);
    int bmp=list_find("Landscape.BMP"); assert(bmp>=0);
    const uint32_t *preview=LIST()->previews[bmp]; assert(preview);
    /* 2:1 landscape uses 64 x 32 pixels centred in the transparent square. */
    assert(!preview[15*64+32] && (preview[16*64+32]>>24)==255 &&
           (preview[47*64+32]>>24)==255 && !preview[48*64+32]);
    for (unsigned i=0;i<5;i++) {
        int at=list_find(names[i]); assert(at>=0);
        assert((LIST()->previews[at]!=NULL)==(i<4));
    }
    assert(!LIST()->previews[list_find("TooBig.BMP")] && !LIST()->previews[list_find("Broken.GIF")]);
    dump("thumbnails-ready");
    /* Complete negative requests too, then a warm revisit must perform no reads. */
    for (unsigned turn=0;turn<100;turn++) {
        thumb_tick(); struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    int opened=__atomic_load_n(&thumb_opens,__ATOMIC_RELAXED);
    assert(opened==6); /* four pictures, malformed GIF and oversized pixel dimensions; TooBig is rejected before open. */
    activate(18); activate(373); /* Large Icons, Thumbnails. */
    for (unsigned turn=0;turn<10;turn++) thumb_tick();
    assert(LIST()->previews[bmp]==preview && __atomic_load_n(&thumb_opens,__ATOMIC_RELAXED)==opened);
    /* A size/mtime change invalidates a successful entry and queues the new key. */
    fake_nodes[fake_lookup("/Documents/Thumbs/Landscape.BMP")].meta.modified++;
    app.model.entries[bmp].meta.modified++; files_update(&app);
    assert(!LIST()->previews[bmp]); thumb_wait(4);
    assert(__atomic_load_n(&thumb_opens,__ATOMIC_RELAXED)==opened+1);
    /* Marquee uses thumbnail select bounds, including plain/Ctrl/Shift. */
    fm_select_none(&app.model); files_update(&app);
    struct du_rect body=du_list_body(LIST()),label=du_list_label(LIST(),0);
    clock_ns+=600000000ull;
    band(body.x+body.w-4,body.y+body.h-4,label.x+2,label.y+2,0);
    assert(LIST()->band && fm_selected(&app.model,NULL)>0); dump("thumbnails-band"); release(1);
    unsigned selected=fm_selected(&app.model,NULL);
    clock_ns+=600000000ull;
    band(body.x+body.w-4,body.y+body.h-4,label.x+2,label.y+2,DU_KEY_LCTRL); release(1);
    assert(!fm_selected(&app.model,NULL));
    clock_ns+=600000000ull;
    band(body.x+body.w-4,body.y+body.h-4,label.x+2,label.y+2,DU_KEY_LSHIFT); release(1);
    assert(fm_selected(&app.model,NULL)==selected);
    /* Drag dispatch is the same list-widget path as Large Icons. */
    app.drag_begin=on_begin;
    label=du_list_label(LIST(),(unsigned)bmp); clock_ns+=600000000ull;
    int before=drag_begins;
    motion(label.x+2,label.y+2); press(1); motion(label.x+10,label.y+2);
    assert(drag_begins==before+1); release(1);
    assert(fake_lookup("/Documents/Thumbs/Thumbs.db")<0);
    files_destroy(&app); fake_assert_clean();
    puts("PASS FM-1 Thumbnails: 96 px cells, worker placeholders, BMP/PNG/JPEG/GIF aspect, bounds, negative/warm cache, mtime invalidation, grid, band and drag");
}
