/* SPDX-License-Identifier: MIT -- private shared Explorer preferences UI.
 * General/View edit a draft until OK/Apply; File Types uses the established
 * registry editor, also used by the desktop's Folder Options command. */
static void options_page(struct files_app *a)
{
    struct du_dialog *d=&a->ui->dialog; unsigned page=d->items[3].active;
    for (unsigned i=4;i<d->count;i++)
        d->items[i].hidden=(uint8_t)(i==27 || i==28 ? page!=1 : i>=25 ? page!=0 : i<=11 ? page!=1 : i<=18 ? page!=0 : page!=2);
    du_invalidate(a->ui,d->box);
}
static void folder_options_changed(struct files_app *a,const struct du_event *e)
{
    struct du_dialog *d=&a->ui->dialog;
    if (e->type==DU_EV_SELECT) {
        if (e->id==d->items[3].id) {
            options_page(a);
            a->types_requested=d->items[3].active==2;
            types_service(a);
        }
        return;
    }
    if ((e->type==DU_EV_ACTIVATE && (e->id==819 || e->id==822)) || (e->type==DU_EV_OPEN && e->id==821)) {
        if (a->reading) return;
        unsigned selected=d->items[21].active;
        if (e->id!=822 && (!a->type_catalog || selected>=a->type_catalog->count)) return;
        snprintf(a->type_extension,sizeof(a->type_extension),"%s",e->id==822?".":a->type_catalog->names[selected].extension);
        du_dialog_close(a->ui); command(a,FILES_TYPES); return;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==810) { a->options_like=1; a->options_reset=0; }
    if (e->type==DU_EV_ACTIVATE && e->id==811) { a->options_reset=1; a->options_like=0; }
    if (e->type==DU_EV_CHANGE && e->id>=812 && e->id<=814) {
        unsigned style=(unsigned)e->id-812;
        if (style<2) {
            d->items[15].value=style==1; d->items[16].value=style==0;
            d->items[17].value=style==1;
            /* fx-gaps-b: Classic browses each folder in its own window (Windows 95). */
            d->items[25].value=style==1; d->items[26].value=style==0;
        }
    }
    if (e->type==DU_EV_CHANGE && ((e->id>=815 && e->id<=817) || e->id==825 || e->id==826)) {
        d->items[12].value=d->items[13].value=0; d->items[14].value=1;
    }
    d->items[2].disabled=0; du_invalidate(a->ui,d->box);
}
static int folder_options_accept(struct files_app *a,int button)
{
    if (button==1) return 0;
    struct du_ui *u=a->ui; struct du_dialog *d=&u->dialog;
    int hidden=a->model.show_hidden,system=a->model.hide_system,extensions=a->model.hide_extensions;
    int single=a->model.single_click,separate=a->model.separate_windows,plain=a->model.plain_ntfs;
    a->model.show_hidden=d->items[4].value; a->model.hide_system=d->items[5].value;
    a->model.hide_extensions=d->items[6].value;
    /* The shared view record carries the click and browse choices to the
     * other Files windows (fx-gaps-b reload); the navigation record below
     * keeps the per-user Folder Options. */
    a->model.single_click=d->items[15].value; a->model.separate_windows=d->items[26].value;
    a->model.plain_ntfs=!d->items[28].value;
    int error=fm_view_save(&a->model,a->attribute_column);
    if (error) {
        fm_operation_result("folder-options",a->model.path,error);
        a->model.show_hidden=hidden; a->model.hide_system=system; a->model.hide_extensions=extensions;
        a->model.single_click=single; a->model.separate_windows=separate; a->model.plain_ntfs=plain;
        return du_dialog_problem(a->ui,DU_DLG_ICON_ERROR,_("Cannot save Folder Options: %s"),ciuki_strerror(-error));
    }
    if (a->shell_state) a->shell_state(a);   /* fx-sshchk round 5: WM_SETTINGCHANGE "ShellState" */
    unsigned options=(d->items[8].value?FM_FULL_TITLE:0) | (d->items[9].value?0:FM_FORGET_VIEWS) |
        (d->items[15].value?FM_SINGLE_CLICK:0) | (d->items[17].value?FM_WEB_VIEW:0);
    /* fx-explorer: Windows 98's click style also governs the desktop icons;
     * the desktop keeps it with its own settings (DESK_SETTINGS_FOLDER_CLICK). */
    if (((a->navigation.options^options)&FM_SINGLE_CLICK) && a->click_style) a->click_style(a,!!(options&FM_SINGLE_CLICK));
    a->navigation.options=options|(a->navigation.options&FM_DEFAULT_VIEW);
    a->navigation.style=d->items[12].value?0:d->items[13].value?1:2;
    a->navigation.hidden=(a->navigation.hidden&~(unsigned)FM_SHOW_MAP_DRIVE)|(d->items[7].value?FM_SHOW_MAP_DRIVE:0);
    if (a->options_like) {
        a->navigation.defaults=*folder_view(a); a->navigation.options|=FM_DEFAULT_VIEW;
        a->navigation.defaults.path[0]=0; a->navigation.defaults.search=0;
        a->navigation.folders=0;
    } else if (a->options_reset) {
        memset(&a->navigation.defaults,0,sizeof(a->navigation.defaults)); a->navigation.folders=0;
        a->navigation.options&=~(unsigned)FM_DEFAULT_VIEW;
        W(a,W_LIST)->view=DU_DETAILS; files_sort(a,0,0);   /* fx-bigfolders round 3: the rows' texts move with their entries */
    }
    a->options_reset=a->options_like=0;
    /* fx-gaps-a: "Show pop-up description for folder and desktop items". */
    unsigned tips=d->items[27].value ? 0 : FM_HIDE_INFOTIPS;
    if ((a->navigation.hidden&FM_HIDE_INFOTIPS)!=tips) { a->navigation.hidden=(a->navigation.hidden&~(unsigned)FM_HIDE_INFOTIPS)|tips; du_tip_hide(a->ui); }
    /* fx-ntfswrite round 4: "Show encrypted or compressed NTFS files in color". */
    a->navigation.hidden=(a->navigation.hidden&~(unsigned)FM_PLAIN_NTFS)|(d->items[28].value ? 0 : FM_PLAIN_NTFS);
    a->navigation_now=1;   /* fx-explorerperf: settings every window reads are written at once (behind) */
    navigation_changed(a); files_layout(a); scan_submit(a,SCAN_REFRESH,NULL,0);
    d->items[2].disabled=1;
    return button==2;
}
static void folder_options(struct files_app *a)
{
    a->property_options=1; a->options_reset=a->options_like=0;
    du_property_sheet(a->ui,D_INFO,_("Folder Options"),560,362,option_pages,3);
    struct du_dialog *d=&a->ui->dialog; d->accept=property_accept; d->accept_ctx=a;
    d->changed=property_changed; d->sheet_ctx=a;
    static const char *const labels[]={NC_("dialog:files-options", "Show &hidden files"),NC_("dialog:files-options", "Hide protected operating &system files (Recommended)"),
        NC_("dialog:files-options", "Hide known file &extensions"),NC_("dialog:files-options", "Show &Map Network Drive button in toolbar"),
        NC_("dialog:files-options", "Display the &full path in the title bar"),NC_("dialog:files-options", "&Remember each folder's view settings")};
    int values[]={a->model.show_hidden,a->model.hide_system,a->model.hide_extensions,!!(a->navigation.hidden&FM_SHOW_MAP_DRIVE),
        !!(a->navigation.options&FM_FULL_TITLE),!(a->navigation.options&FM_FORGET_VIEWS)};
    for (unsigned i=0;i<6;i++) {
        struct du_widget *w=du_property_control(a->ui,4+i,DU_CHECKBOX,804+(int)i,(struct du_rect){24,46+(int)i*26,510,24},C_("dialog:files-options",labels[i]));
        w->value=values[i];
    }
    struct du_widget *tips=du_property_control(a->ui,27,DU_CHECKBOX,827,(struct du_rect){24,46+6*26,510,24},C_("dialog:files-options","Show pop-up &descriptions for folder items"));
    tips->value=!(a->navigation.hidden&FM_HIDE_INFOTIPS);
    /* fx-ntfswrite round 4: Windows XP's Advanced settings item, on by default. */
    struct du_widget *color=du_property_control(a->ui,28,DU_CHECKBOX,828,(struct du_rect){24,46+7*26,510,24},C_("dialog:files-options","Show encrypted or compressed &NTFS files in color"));
    color->value=!a->model.plain_ntfs;
    du_property_control(a->ui,10,DU_BUTTON,810,(struct du_rect){24,264,245,26},_("&Like Current Folder"));
    du_property_control(a->ui,11,DU_BUTTON,811,(struct du_rect){283,264,245,26},_("Reset &All Folders"));
    static const char *const styles[]={N_("&Classic style"),N_("&Web style"),N_("C&ustom")};
    for (unsigned i=0;i<3;i++) {
        struct du_widget *w=du_property_control(a->ui,12+i,DU_RADIO,812+(int)i,(struct du_rect){24,46+(int)i*24,510,24},_(styles[i]));
        w->total=1; w->value=a->navigation.style==i;
    }
    struct du_widget *w=du_property_control(a->ui,15,DU_RADIO,815,(struct du_rect){24,182,510,24},_("&Single-click to open an item (point to select)"));
    w->total=2; w->value=!!(a->navigation.options&FM_SINGLE_CLICK);
    w=du_property_control(a->ui,16,DU_RADIO,816,(struct du_rect){24,206,510,24},_("&Double-click to open an item (single click to select)"));
    w->total=2; w->value=!(a->navigation.options&FM_SINGLE_CLICK);
    w=du_property_control(a->ui,17,DU_CHECKBOX,817,(struct du_rect){24,238,510,24},_("Show folder &information in Web view"));
    w->value=!!(a->navigation.options&FM_WEB_VIEW);
    du_property_control(a->ui,18,DU_LABEL,818,(struct du_rect){24,266,510,20},_("Choose how items are selected and opened."));
    /* fx-gaps-b: Windows 98 Custom settings, "Browse folders as follows". */
    w=du_property_control(a->ui,25,DU_RADIO,825,(struct du_rect){24,126,510,24},_("Open each folder in the sa&me window"));
    w->total=3; w->value=!a->model.separate_windows;
    w=du_property_control(a->ui,26,DU_RADIO,826,(struct du_rect){24,150,510,24},_("Open each folder in its &own window"));
    w->total=3; w->value=!!a->model.separate_windows;
    du_property_control(a->ui,19,DU_BUTTON,819,(struct du_rect){24,207,245,26},_("&Edit registered file types..."));
    du_property_control(a->ui,20,DU_LABEL,820,(struct du_rect){24,40,510,20},_("Change file types, actions and icons."));
    w=du_property_control(a->ui,21,DU_LISTVIEW,821,(struct du_rect){24,66,510,130},"");
    w->view=DU_DETAILS; w->list_options|=DU_LIST_SCROLL_COLUMNS; w->selection_active=1; w->column_count=2;
    w->columns[0]=(struct du_column){_("Type"),350,0}; w->columns[1]=(struct du_column){_("Extension"),134,0};   /* fx-area-shell: a column header has no colon */
    du_property_control(a->ui,22,DU_BUTTON,822,(struct du_rect){283,207,245,26},_("&New Type..."));
    du_property_control(a->ui,23,DU_LABEL,823,(struct du_rect){24,238,510,32},"");
    du_property_control(a->ui,24,DU_LABEL,824,(struct du_rect){24,238,510,32},"");
    types_controls(a);
    d->items[2].disabled=1; options_page(a);
}
static int columns_accept(struct du_ui *u,int button,void *ctx)
{
    if (button!=0) return 0;
    struct files_app *a=ctx; unsigned bits=1;
    for (unsigned i=1;i<6;i++) if (u->dialog.items[4+i].value) bits|=1u<<i;
    folder_view(a)->columns=bits; navigation_changed(a); files_update(a); return 0;
}
static void columns_dialog(struct files_app *a)
{
    du_property_sheet(a->ui,D_COLUMNS,_("Choose Columns"),400,310,option_pages+1,1);
    struct du_dialog *d=&a->ui->dialog; d->accept=columns_accept; d->accept_ctx=a; d->items[2].disabled=1;
    static const char *const labels[]={N_("Name"),N_("Size"),N_("Type"),N_("Modified"),N_("Attributes"),N_("In Folder")};
    unsigned bits=folder_view(a)->columns;
    if (!bits) bits=15u|(a->attribute_column?16u:0u)|(a->model.searching?32u:0u);
    for (unsigned i=0;i<6;i++) {
        struct du_widget *w=du_property_control(a->ui,4+i,DU_CHECKBOX,830+(int)i,(struct du_rect){24,46+(int)i*27,350,24},_(labels[i]));
        if (!a->model.path[0] && (i==1 || i==3)) du_set_text(w,i==1?_("Capacity"):_("Free Space"));
        w->value=!!(bits&(1u<<i)); w->disabled=!i || (i==5 && !a->model.searching);
    }
}
