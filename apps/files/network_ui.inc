/* Map/Disconnect Network Drive through the real toolkit and scan worker.
 * SPDX-License-Identifier: MIT */
static void network_secret_clear(char *p,size_t n)
{ volatile char *v=p;while(n--)*v++=0; }
static void network_paint(struct du_ui *u,void *ctx)
{
    struct files_app *a=ctx;
    static const char *const labels[]={N_("Drive:"),N_("Folder:"),N_("User name:"),N_("Password:"),N_("Domain:")};
    static const char *const resource_labels[]={N_("Drive:"),N_("Resource:"),N_("User name:"),N_("Password:"),N_("Domain:")};
    unsigned count=a->network.disconnect?1:5;
    for(unsigned i=0;i<count;i++) {
        struct du_rect box=u->dialog.items[4+i].box;
        du_text(&u->canvas,u->dialog.box.x+20,box.y+5,_(a->network.device_less ? resource_labels[i] : labels[i]),DU_INK);
    }
    if(a->network.device_less) {
        struct du_rect box=u->dialog.items[9].box;
        du_text(&u->canvas,u->dialog.box.x+20,box.y+30,_("You must supply a password to make this connection."),DU_INK);
    } else if(!a->network.disconnect) {
        struct du_rect box=u->dialog.items[10].box;
        du_text(&u->canvas,u->dialog.box.x+20,box.y+30,_("Example: \\\\computer\\share"),DU_INK);
    }
}
static int network_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;
    if(button==1) { network_secret_clear(u->dialog.items[7].text,sizeof(u->dialog.items[7].text));return 0; }
    struct files_network_request *q=&a->network;
    const char *drive=u->dialog.items[4].text;int letter=drive[0];if(letter>='a'&&letter<='z')letter-=32;
    int invalid=!q->device_less&&(letter<'D'||letter>'Z'||(drive[1]&&drive[1]!=':')||(drive[1]&&drive[2]));
    if(!q->disconnect && (!u->dialog.items[5].text[0]||strlen(u->dialog.items[5].text)>=sizeof(q->unc) ||
        strlen(u->dialog.items[6].text)>=sizeof(q->user)||strlen(u->dialog.items[7].text)>=sizeof(q->password)||strlen(u->dialog.items[8].text)>=sizeof(q->domain)))invalid=1;
    if(invalid) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Enter a drive from D: to Z: and a network folder."));
    if(!q->device_less) { q->drive[0]=(char)letter;q->drive[1]=':';q->drive[2]=0; }
    if(!q->disconnect) {
        strcpy(q->unc,u->dialog.items[5].text);strcpy(q->user,u->dialog.items[6].text);
        strcpy(q->password,u->dialog.items[7].text);strcpy(q->domain,u->dialog.items[8].text);q->remember=u->dialog.items[9].value;
        if(!q->device_less)q->save_password=u->dialog.items[10].value;
    }
    int r=scan_submit(a,SCAN_NETWORK,NULL,0);
    network_secret_clear(q->password,sizeof(q->password));network_secret_clear(u->dialog.items[7].text,sizeof(u->dialog.items[7].text));
    if(r) return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot start the network request: %s"),reason(r));
    return 0;
}
static void network_dialog(struct files_app *a,int disconnect)
{
    if(a->loading||a->job_active||a->reading)return;
    struct files_network_request *q=&a->network;q->disconnect=disconnect;
    if(disconnect||q->reconnect)q->device_less=0;
    if(!q->drive[0]&&!q->device_less)strcpy(q->drive,"Z:");
    if(disconnect) { char drive=fm_drive_letter(a->model.path);if(drive>='D'&&drive<='Z')q->drive[0]=drive; }
    static struct du_item page[]={{.text={N_("Connection")}}};
    page[0].text[0]=_(page[0].text[0]);
    du_property_sheet(a->ui,D_NETWORK,disconnect?_("Disconnect Network Drive"):q->device_less?_("Enter Network Password"):q->reconnect?_("Reconnect Network Drive"):_("Map Network Drive"),520,disconnect?190:q->device_less?376:396,page,1);
    struct du_dialog *d=&a->ui->dialog;d->accept=network_accept;d->accept_ctx=a;d->paint=network_paint;d->sheet_ctx=a;d->items[2].hidden=1;
    const char *texts[]={q->drive,q->unc,q->user,"",q->domain};
    for(unsigned i=0;i<(disconnect?1u:5u);i++) {
        struct du_widget *w=du_property_control(a->ui,4+i,DU_EDIT,760+(int)i,(struct du_rect){132,60+(int)i*32,360,23},texts[i]);
        if((q->reconnect&&i!=3)||(q->device_less&&i<2))w->disabled=1;
        if(i==3) { w->secret=1;w->help=_("Type the share or account password. Select Save to use it next time.");strcpy(w->tip,_("Password")); }
    }
    if(!disconnect) {
        struct du_widget *remember=du_property_control(a->ui,9,DU_CHECKBOX,765,(struct du_rect){132,220,360,23},
            q->device_less?_("&Save this password in your password list"):_("&Reconnect next time"));
        remember->value=q->remember;remember->disabled=q->reconnect;
        if(!q->device_less)du_property_control(a->ui,10,DU_CHECKBOX,766,(struct du_rect){132,246,360,23},
            _("&Save this password in your password list"))->value=q->save_password;
    }
    d->focus=q->reconnect||q->device_less?7:4;
}
