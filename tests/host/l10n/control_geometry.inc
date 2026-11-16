/* fx-cpui browser layout across initial, rebuilt, resized and restored sizes.
 * SPDX-License-Identifier: MIT */
static void geometry_check(const char *name)
{
    const struct du_widget *tree=du_get(&u,CP_CATEGORY), *list=NULL, *status=NULL, *header=NULL;
    for (unsigned i=0;i<u.count;i++) {
        if (u.widgets[i].kind==DU_LISTVIEW) list=&u.widgets[i];
        if (u.widgets[i].kind==DU_HEADER) header=&u.widgets[i];
        if (u.widgets[i].kind==DU_STATUS) status=&u.widgets[i];
    }
    assert(tree && list && status);
    /* fx-w98ui: the right pane is the category header band, its description and the applet icons;
     * the header and the list share the pane's edges and the list ends with the category tree. */
    int ok=header && tree->box.x==8 && tree->box.y==8 && header->box.y==8 && list->box.y>header->box.y+header->box.h &&
        list->box.x==tree->box.x+tree->box.w+8 && header->box.x==list->box.x && header->box.w==list->box.w &&
        list->box.x+list->box.w==u.canvas.width-8 &&
        tree->box.h==u.canvas.height-36 && list->box.y+list->box.h==tree->box.y+tree->box.h &&
        status->box.x==0 && status->box.w==u.canvas.width && status->box.h==20 &&
        status->box.y==u.canvas.height-20 && tree->box.y+tree->box.h==status->box.y-8;
    if (!ok) printf("GEOMETRY %s tree=%d,%d,%d,%d list=%d,%d,%d,%d status=%d,%d,%d,%d\n",
        name,tree->box.x,tree->box.y,tree->box.w,tree->box.h,list->box.x,list->box.y,list->box.w,list->box.h,
        status->box.x,status->box.y,status->box.w,status->box.h);
    /* Baseline runs retain broken frames and diagnostics for review. */
    if (!getenv("CIUKI_CPUI_BASELINE")) assert(ok);
    if (!getenv("CIUKI_CPUI_BASELINE")) {
        struct du_rect body=du_list_body(tree);
        for(unsigned k=0;k<tree->count;k++) {
            struct du_rect label=du_list_label(tree,k);
            assert(label.x+label.w<=body.x+body.w-8);
            assert(label.w>=du_text_width(tree->items[k].text[0])+4);
        }
        for(int k=0;k<2;k++) {
            const struct du_widget *link=du_get(&u,CP_HOME_TASK0+k);
            assert(link && link->kind==DU_CANVAS && link->pointer_cursor==DESK_CURSOR_HAND);
            assert(link->box.w>=du_text_width(link->text)+26);
            assert(link->box.x+link->box.w<=list->box.x+list->box.w-8);
        }
        if(u.canvas.width==1018 && list->count>1) {
            struct du_rect first=du_list_row(list,0),second=du_list_row(list,1);
            assert(first.y==second.y && second.x>first.x);
        }
    }
}
static void geometry_frames(const char *folder)
{
    static const int sizes[][2]={{560,436},{561,437},{640,480},{738,540},{800,600},{1018,708}};
    for (unsigned s=0;s<sizeof(sizes)/sizeof(*sizes);s++) {
        memset(&a,0,sizeof(a));saved_n=0;
        a.host=(struct cp_host){.load=load,.save=save,.portrait=portrait};
        du_init(&u,pixels,sizes[s][0],sizes[s][1]);assert(!cp_attach(&a,&u,CP_HOME));
        for (int category=0;category<CP_CATEGORIES;category++) {
            du_post(&u,DU_EV_SELECT,CP_CATEGORY,category);
            if (!getenv("CIUKI_CPUI_BASELINE") && category==CP_CAT_APPEARANCE && ciuki_intl_language()==CIUKI_LANG_IT)
                assert(!strcmp(a.applet_items[1].text[0],"Barra delle applicazioni e menu Avvio"));
            char name[96];snprintf(name,sizeof(name),"browser-%dx%d-category%d",sizes[s][0],sizes[s][1],category);
            geometry_check(name);frame(folder,name);geometry_check(name);
        }
        static const char *const queries[]={"SoundFonts","ripetizione","WEB","nessunrisultato"};
        for(unsigned q=0;q<sizeof(queries)/sizeof(*queries);q++) {
            du_set_text(du_get(&u,CP_HOME_SEARCH),queries[q]);du_post(&u,DU_EV_CHANGE,CP_HOME_SEARCH,0);
            char name[96];snprintf(name,sizeof(name),"browser-%dx%d-search%u",sizes[s][0],sizes[s][1],q);
            frame(folder,name);
        }
        du_set_text(du_get(&u,CP_HOME_SEARCH),"");du_post(&u,DU_EV_CHANGE,CP_HOME_SEARCH,0);
        du_post(&u,DU_EV_SELECT,CP_CATEGORY,CP_CAT_APPEARANCE);
        du_focus(&u,CP_HOME_TASK0);u.focused_window=1;
        const struct du_widget *link=du_get(&u,CP_HOME_TASK0);
        struct ciuki_input_event hover={.type=CIUKI_INPUT_MOTION,.value=link->box.x+8,.value2=link->box.y+8};
        du_input(&u,&hover);
        char name[96];snprintf(name,sizeof(name),"browser-%dx%d-task-focus-hover",sizes[s][0],sizes[s][1]);
        frame(folder,name);
        cp_open(&a,CP_MOUSE);
        static struct du_menu_item popup[]={{"Fixture popup",9999,0,0,0}};
        du_popup(&u,popup,1,32,32,9999);cp_open(&a,CP_HOME);
        if (!getenv("CIUKI_CPUI_BASELINE")) assert(!u.popup && u.menu<0);
        geometry_check("applet-return");
        du_resize(&u,pixels,1018,708);geometry_check("maximize");
        cp_open(&a,CP_HOME);geometry_check("maximized-rebuild");
        du_resize(&u,pixels,sizes[s][0],sizes[s][1]);geometry_check("restore");
        cp_open(&a,CP_HOME);geometry_check("restored-rebuild");cp_detach(&a);
    }
    puts("PASS browser geometry: six sizes, eight categories, applet return, maximize/rebuild/restore");
}
