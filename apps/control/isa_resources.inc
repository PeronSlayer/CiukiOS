/* Windows 98 Resources page, backed by call 109. The inventory's current
 * tuple and the editable restart configuration remain separate.
 * SPDX-License-Identifier: MIT */
enum { ISA_SHEET=9850,ISA_AUTO,ISA_CONFIG,ISA_LIST,ISA_CHANGE,ISA_VALUE,ISA_NOTE };
static void isa_resources_sheet(struct cp_app *a);
static int isa_resources_event(struct cp_app *,const struct du_event *);
static void isa_resources_changed(struct du_ui *u,const struct du_event *e,void *context)
{ (void)u;(void)isa_resources_event(context,e); }
static int isa_call(struct cp_app *a,unsigned action)
{
    a->isa_resources.action=action;
    return a->host.isa_resources?a->host.isa_resources(a->host.ctx,&a->isa_resources):-ENOSYS;
}
static void isa_resources_error(struct cp_app *a,int e)
{
    hw_message(a,_("Resources"),e==-EPERM?_("Administrator rights are required to change device resources."):
               e==-EBUSY?_("This configuration conflicts with another device. Choose different settings."):
               e==-ESTALE?_("The device changed. Refresh Device Manager and open its properties again."):
               _("The resource settings could not be saved."),DU_DLG_ICON_ERROR);
}
static int isa_resources_open(struct cp_app *a,const struct ciuki_device_record *d)
{
    struct ciuki_isa_resources *r=&a->isa_resources;
    *r=(struct ciuki_isa_resources){.version=CIUKI_ISA_RESOURCES_VERSION,.size=sizeof(*r),.index=d->id-CIUKI_ISA_DEVICE_BASE};
    uint32_t key[8]={d->bus,d->slot,d->function,d->vendor,d->device,d->sub_vendor,d->sub_device,d->revision};
    memcpy(r->key,key,sizeof(key));
    int e=isa_call(a,CIUKI_ISA_RES_STATE);
    if(e) { isa_resources_error(a,e);return 1; }
    struct ciuki_isa_resources current=*r;current.action=CIUKI_ISA_RES_CURRENT;
    e=a->host.isa_resources(a->host.ctx,&current);
    if(e) { isa_resources_error(a,e);return 1; }
    a->isa_current_count=current.count<CIUKI_ISA_DEVICE_RESOURCES?current.count:CIUKI_ISA_DEVICE_RESOURCES;
    memcpy(a->isa_current,current.item,a->isa_current_count*sizeof(*current.item));
    a->isa_automatic=!(r->flags&CIUKI_ISA_RES_FORCED);a->isa_entry=0;
    isa_resources_sheet(a);return 1;
}
static int isa_resources_accept(struct du_ui *u,int button,void *context)
{
    struct cp_app *a=context;
    if(button==1) return 0;
    int e=isa_call(a,a->isa_automatic?CIUKI_ISA_RES_AUTOMATIC:CIUKI_ISA_RES_SAVE);
    if(e) return du_dialog_problem(u,DU_DLG_ICON_ERROR,e==-EPERM?_("Administrator rights are required to change device resources."):
                                e==-EBUSY?_("This configuration conflicts with another device. Choose different settings."):
                                _("The resource settings could not be saved."));
    du_set_text(&u->dialog.items[9],_("Restart the computer to use the saved resource settings."));
    return button==2;
}
static void isa_resources_sheet(struct cp_app *a)
{
    struct ciuki_isa_resources *r=&a->isa_resources;
    static struct du_item tabs[1];tabs[0].text[0]=_("Resources");
    du_property_sheet(a->ui,ISA_SHEET,_("Device Resources"),520,400,tabs,1);
    a->ui->dialog.changed=isa_resources_changed;a->ui->dialog.sheet_ctx=a;
    a->ui->dialog.accept=isa_resources_accept;a->ui->dialog.accept_ctx=a;
    struct du_widget *w=du_property_control(a->ui,4,DU_CHECKBOX,ISA_AUTO,(struct du_rect){24,46,460,24},_("Use automatic settings"));
    w->value=a->isa_automatic;
    w->disabled=!r->configs && a->isa_automatic;
    w=du_property_control(a->ui,5,DU_COMBO,ISA_CONFIG,(struct du_rect){24,80,460,24},"");
    unsigned configs=r->configs<16?r->configs:16;
    for(unsigned i=0;i<configs;i++) {
        snprintf(a->isa_config_names[i],sizeof(a->isa_config_names[i]),_("Basic configuration %04u"),i);
        a->isa_configs[i]=(struct du_item){.text={a->isa_config_names[i]},.selected=r->config==i};
    }
    w->items=a->isa_configs;w->count=configs;w->active=r->config<configs?r->config:0;w->disabled=a->isa_automatic || !configs;
    w=du_property_control(a->ui,6,DU_LISTVIEW,ISA_LIST,(struct du_rect){24,116,460,134},"");
    for(unsigned i=0;i<r->count && i<CIUKI_ISA_DEVICE_RESOURCES;i++) {
        const struct ciuki_isa_resource_item *x=&r->item[i];
        const char *kind=x->type==CIUKI_ISA_RES_IO?_("I/O range"):x->type==CIUKI_ISA_RES_MEM?_("Memory range"):
                         x->type==CIUKI_ISA_RES_IRQ?_("Interrupt request"):_("DMA channel");
        if(x->type==CIUKI_ISA_RES_IO || x->type==CIUKI_ISA_RES_MEM)
            snprintf(a->isa_values[i],sizeof(a->isa_values[i]),"%08X - %08X",x->start,x->start+x->length-1);
        else snprintf(a->isa_values[i],sizeof(a->isa_values[i]),"%u",x->start);
        a->isa_items[i]=(struct du_item){.text={kind,a->isa_values[i]},.selected=a->isa_entry==i};
    }
    w->items=a->isa_items;w->count=r->count;w->active=a->isa_entry;
    w->view=DU_DETAILS;w->column_count=2;
    w->columns[0]=(struct du_column){_("Resource type"),230,0};
    w->columns[1]=(struct du_column){_("Setting"),210,0};
    w=du_property_control(a->ui,7,DU_BUTTON,ISA_CHANGE,(struct du_rect){24,260,152,24},_("Change Setting..."));
    w->disabled=a->isa_automatic || r->config>=r->configs || !r->count;
    du_property_control(a->ui,9,DU_LABEL,ISA_NOTE,(struct du_rect){24,294,460,40},
        r->flags&CIUKI_ISA_RES_RESTART?_("Restart the computer to use the saved resource settings."):
        _("Manual resource settings must agree with the device's hardware configuration."));
}
static void isa_resource_value(struct cp_app *a)
{
    struct ciuki_isa_resources copy=a->isa_resources,*r=&copy;
    r->entry=a->isa_entry;r->cursor=a->isa_cursor;r->action=CIUKI_ISA_RES_VALUE;
    int e=a->host.isa_resources(a->host.ctx,r);
    if(e) { isa_resources_error(a,e);return; }
    if(!r->next) { a->isa_cursor=0;r->cursor=0;e=a->host.isa_resources(a->host.ctx,r); }
    if(e || !r->next) { isa_resources_error(a,e?e:-EINVAL);return; }
    a->isa_candidate=r->item[a->isa_entry];a->isa_next=r->next;
    char body[256];snprintf(body,sizeof(body),_("Setting: %08X - %08X\n%s"),r->start,r->start+r->length-1,
                           r->conflict?_("* Conflicts with another device."):_("No conflicting device found."));
    bool current=false;
    for(unsigned i=0;i<a->isa_current_count;i++) {
        const struct ciuki_isa_resource_item *x=&a->isa_current[i],*v=&a->isa_candidate;
        if(x->type==v->type && x->start==v->start && x->length==v->length) current=true;
    }
    char marked[260];snprintf(marked,sizeof(marked),"%s%s",current?"# ":"",body);
    const char *buttons[]={_("Use setting"),_("Next setting"),_("Cancel")};
    du_message(a->ui,ISA_VALUE,_("Change Setting"),marked,DU_DLG_ICON_INFO,buttons,3,0,2);
}
static int isa_resources_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id<ISA_SHEET || e->id>ISA_NOTE) return 0;
    struct ciuki_isa_resources *r=&a->isa_resources;
    if(e->id==ISA_AUTO && e->type==DU_EV_CHANGE) {
        a->isa_automatic=!!a->ui->dialog.items[4].value;
        if(!a->isa_automatic && r->config>=r->configs && r->configs) { r->config=0;(void)isa_call(a,CIUKI_ISA_RES_CONFIG); }
        isa_resources_sheet(a);
    } else if(e->id==ISA_CONFIG && (e->type==DU_EV_SELECT || e->type==DU_EV_CHANGE) && e->index>=0) {
        r->config=(unsigned)e->index;int error=isa_call(a,CIUKI_ISA_RES_CONFIG);
        if(error) isa_resources_error(a,error);else { a->isa_entry=0;isa_resources_sheet(a); }
    } else if(e->id==ISA_LIST && (e->type==DU_EV_SELECT || e->type==DU_EV_OPEN) && e->index>=0 && (unsigned)e->index<r->count) {
        a->isa_entry=(unsigned)e->index;
    } else if(e->id==ISA_CHANGE && e->type==DU_EV_ACTIVATE) {
        a->isa_cursor=0;isa_resource_value(a);
    } else if(e->id==ISA_VALUE && e->type==DU_EV_DIALOG) {
        if(e->index==1) { a->isa_cursor=a->isa_next;isa_resource_value(a); }
        else { if(!e->index) r->item[a->isa_entry]=a->isa_candidate;isa_resources_sheet(a); }
    }
    return 1;
}
