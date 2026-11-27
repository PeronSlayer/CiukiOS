/* SPDX-License-Identifier: MIT -- included by desktop_folder_test.c */
static void cxdeskicons_cases(const char *frames,const char *portrait)
{
    poll_frame=pthread_self(); out=NULL; di_out=frames; fake_reset(); fake_image_tree();
    (void)fake_create(DESK_FOLDER,FM_DIR); fake_file(DESK_FOLDER "/Keep.txt",8,1);
    desk_init(&d,&fake_ops,1024,768); d.launch=launch; d.icon=du_icon_argb;
    d.pixels=calloc(1024*768,4); assert(d.pixels);
    if(portrait) {
        d.portrait=malloc(256*256*4); assert(d.portrait); FILE *f=fopen(portrait,"rb");
        assert(f && fread((void *)d.portrait,4,256*256,f)==256*256 && !fclose(f));
    }
    desk_shell_enable(&d); assert(!desk_folder_init(&d,&fake_vfs));
    d.pictures_exists=1; d.sh.cfg.icon_auto_arrange=1; desk_folder_changed(&d);
    const int count=d.sh.icon_count; assert(count>=6); int ordinary=named("Keep.txt"); assert(ordinary>=3);
    dit_frame("desktop-icons-all");
    for(unsigned mask=0;mask<32;mask++) {
        for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) d.sh.cfg.system_icon_hidden[i]=!!(mask&(1u<<i));
        desk_shell_apply(&d); assert(d.sh.icon_count==count && named("Keep.txt")==ordinary);
        unsigned hidden=0,marked=0;
        d.focus=-1; key(DU_KEY_HOME);
        assert(d.sh.icon_selected>=0 && !d.sh.icons[d.sh.icon_selected].hidden);
        key(DU_KEY_END); assert(!d.sh.icons[d.sh.icon_selected].hidden);
        desk_shell_key(&d,0x1d,1); key(0x1e); desk_shell_key(&d,0x1d,0);
        for(int k=0;k<count;k++) {
            struct sh_icon *ic=&d.sh.icons[k];
            if(ic->system_icon) assert(ic->hidden==!!(mask&(1u<<(ic->system_icon-1))));
            if(ic->hidden) { hidden++; assert(!desk_shell_icon_marked(&d,k) && !ic->box.w && !ic->box.h); }
            else { marked+=desk_shell_icon_marked(&d,k); assert(ic->box.w>0 && ic->box.h>0);
                for(int j=0;j<k;j++) if(!d.sh.icons[j].hidden) assert(ic->box.x!=d.sh.icons[j].box.x || ic->box.y!=d.sh.icons[j].box.y);
            }
        }
        assert(marked==(unsigned)count-hidden && !d.sh.icons[ordinary].hidden);
        cache_equivalent();
        if(mask==5 || mask==31) dit_frame(mask==5 ? "desktop-icons-some" : "desktop-icons-files-only");
    }
    /* Free arrangement keeps every visible item's manually saved position. */
    for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) d.sh.cfg.system_icon_hidden[i]=0;
    desk_shell_apply(&d);
    struct desk_box *positions=malloc((size_t)count*sizeof(*positions)); assert(positions);
    for(int k=0;k<count;k++) positions[k]=d.sh.icons[k].box;
    d.sh.cfg.icon_auto_arrange=0;
    for(unsigned mask=0;mask<32;mask++) {
        for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) d.sh.cfg.system_icon_hidden[i]=!!(mask&(1u<<i));
        desk_shell_apply(&d);
        for(int k=0;k<count;k++) if(!d.sh.icons[k].hidden) assert(!memcmp(&positions[k],&d.sh.icons[k].box,sizeof(*positions)));
    }
    free(positions);
    /* All-icons is a separate presentation switch; its menu checks the current state. */
    desk_menu_open(&d,SH_MENU_ARRANGE,320,240);
    int toggle=-1;
    for(int i=0;i<d.sh.menus[0].count;i++) if(d.sh.menus[0].items[i].action==SH_ACT_ICONS_SHOW) toggle=i;
    assert(toggle>=0 && (d.sh.menus[0].items[toggle].flags&SH_ITEM_CHECKED));
    d.sh.menus[0].hot=toggle; key(DU_KEY_ENTER); assert(!d.sh.cfg.desktop_icons);
    for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) assert(d.sh.cfg.system_icon_hidden[i]);
    desk_menu_open(&d,SH_MENU_ARRANGE,320,240); assert(!(d.sh.menus[0].items[toggle].flags&SH_ITEM_CHECKED));
    d.sh.menus[0].hot=toggle; key(DU_KEY_ENTER); assert(d.sh.cfg.desktop_icons);
    assert(named("Keep.txt")==ordinary && fake_lookup(DESK_FOLDER "/Keep.txt")>=0);
    d.focus=-1; d.sh.icon_selected=ordinary; d.sh.icons[ordinary].selected=1;
    key(DU_KEY_DELETE); desk_folder_service(&d); assert(d.sh.confirm==SH_CONFIRM_DELETE); key(DU_KEY_ESC);
    assert(fake_lookup(DESK_FOLDER "/Keep.txt")>=0);
    desk_folder_destroy(&d); sh_icons_free(&d); free(d.sh.wall); free(d.sh.background); free((void *)d.portrait); free(d.pixels);
    puts("PASS fx-cxdeskicons: all 32 visibility combinations in automatic and free arrangements, fixed file indices, keyboard, cache, all-icons toggle and ordinary Delete");
}
