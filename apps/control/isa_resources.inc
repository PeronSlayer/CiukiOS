/* Windows 98 Resources page, backed by call 109. The inventory's current
 * tuple and the editable restart configuration remain separate.
 * SPDX-License-Identifier: MIT */
enum { ISA_SHEET=9850,ISA_AUTO,ISA_CONFIG,ISA_LIST,ISA_CHANGE,ISA_VALUE,ISA_NOTE,ISA_VALUES,ISA_INFO };
struct cp_isa_choice { struct ciuki_isa_resource_item item; unsigned conflict; char text[160]; };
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
static int isa_resources_pending(struct cp_app *a,const struct ciuki_device_record *d)
{
    struct ciuki_isa_resources r={.version=CIUKI_ISA_RESOURCES_VERSION,.size=sizeof(r),.action=CIUKI_ISA_RES_STATE,
        .index=d->id-CIUKI_ISA_DEVICE_BASE};
    const uint32_t key[8]={d->bus,d->slot,d->function,d->vendor,d->device,d->sub_vendor,d->sub_device,d->revision};
    memcpy(r.key,key,sizeof(key));
    return a->host.isa_resources && !a->host.isa_resources(a->host.ctx,&r) && (r.flags&CIUKI_ISA_RES_RESTART || r.problem==14);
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
    struct ciuki_isa_resources current=a->isa_resources;current.action=CIUKI_ISA_RES_CURRENT;
    if(!a->host.isa_resources(a->host.ctx,&current) && current.count<=CIUKI_ISA_DEVICE_RESOURCES) {
        a->isa_current_count=current.count;memcpy(a->isa_current,current.item,current.count*sizeof(*current.item));
    }
    du_set_text(&u->dialog.items[9],a->isa_resources.flags&CIUKI_ISA_RES_RESTART?
                _("Restart the computer to use the saved resource settings."):
                _("The resource settings were applied to the device."));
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
static void isa_value_text(char *out,size_t cap,const struct ciuki_isa_resource_item *v)
{
    /* Attributes are deliberately kept alongside the number: two legal
     * choices at the same address may have different decode/width/mode. */
    if(v->type==CIUKI_ISA_RES_IO) {
        const char *decode[]={_("16-bit decode"),_("10-bit decode"),_("12-bit decode"),_("positive decode")};
        snprintf(out,cap,"%08X - %08X  (%s, %s)",v->start,v->start+v->length-1,decode[v->flags&3u],
                 v->flags&4u?_("memory mapped"):_("I/O ports"));
    } else if(v->type==CIUKI_ISA_RES_MEM)
        snprintf(out,cap,"%08X - %08X  (%s, %s%s%s%s)",v->start,v->start+v->length-1,
                 (v->flags&3u)==1?_("read-only"):(v->flags&3u)==2?_("write-only"):_("read/write"),
                 v->flags&32u?_("32-bit"):_("24-bit"),v->flags&4u?_(", combined writes"):"",
                 v->flags&8u?_(", cacheable"):"",v->flags&16u?_(", prefetchable"):"");
    else if(v->type==CIUKI_ISA_RES_IRQ)
        snprintf(out,cap,"%u  (%s, %s)",v->start,v->flags&1u?_("level"):_("edge"),v->flags&2u?_("shared"):_("exclusive"));
    else snprintf(out,cap,"%u  (%s, %s)",v->start,(v->flags&3u)==1?_("16-bit"):(v->flags&3u)==2?_("32-bit"):_("8-bit"),
                  v->flags&4u?_("bus master"):_("DMA"));
}
static void isa_value_information(struct cp_app *a)
{
    const struct cp_isa_choice *c=&a->isa_choices[a->isa_choice_selected];
    du_set_text(&a->ui->dialog.items[6],c->conflict?_("* Conflicts with another device."):_("No conflicting device found."));
    du_invalidate_widget(a->ui,ISA_INFO);
}
static int isa_value_accept(struct du_ui *u,int button,void *context)
{
    struct cp_app *a=context;(void)u;
    if(button==0 && a->isa_choice_selected<a->isa_choice_count)
        a->isa_resources.item[a->isa_entry]=a->isa_choices[a->isa_choice_selected].item;
    return 0;
}
static void isa_resource_value(struct cp_app *a)
{
    size_t capacity=0;a->isa_choice_count=0;a->isa_choice_selected=0;
    free(a->isa_choices);a->isa_choices=NULL;free(a->isa_choice_items);a->isa_choice_items=NULL;
    struct ciuki_isa_resources r=a->isa_resources;
    r.entry=a->isa_entry;r.cursor=0;r.action=CIUKI_ISA_RES_VALUE;
    for(;;) {
        int e=a->host.isa_resources(a->host.ctx,&r);
        if(e) { isa_resources_error(a,e);return; }
        if(!r.next) break;
        if(r.next<=r.cursor) { isa_resources_error(a,-EINVAL);return; }
        if(a->isa_choice_count==capacity) {
            size_t next=capacity?capacity*2u:16u;
            if(next<capacity || next>UINT32_MAX || next>SIZE_MAX/sizeof(*a->isa_choices)) { isa_resources_error(a,-ENOMEM);return; }
            void *memory=realloc(a->isa_choices,next*sizeof(*a->isa_choices));
            if(!memory) { isa_resources_error(a,-ENOMEM);return; }
            a->isa_choices=memory;capacity=next;
        }
        struct cp_isa_choice *c=&a->isa_choices[a->isa_choice_count];
        c->item=r.item[a->isa_entry];c->conflict=r.conflict;
        bool current=false;
        for(unsigned i=0;i<a->isa_current_count;i++)
            if(!memcmp(&a->isa_current[i],&c->item,sizeof(c->item))) current=true;
        char value[140];isa_value_text(value,sizeof(value),&c->item);
        snprintf(c->text,sizeof(c->text),"%s%s%s",current?"# ":"",c->conflict?"* ":"",value);
        if(!memcmp(&a->isa_resources.item[a->isa_entry],&c->item,sizeof(c->item))) a->isa_choice_selected=a->isa_choice_count;
        a->isa_choice_count++;r.cursor=r.next;
    }
    if(!a->isa_choice_count) { isa_resources_error(a,-EINVAL);return; }
    a->isa_choice_items=calloc(a->isa_choice_count,sizeof(*a->isa_choice_items));
    if(!a->isa_choice_items) { isa_resources_error(a,-ENOMEM);return; }
    for(unsigned i=0;i<a->isa_choice_count;i++) a->isa_choice_items[i]=(struct du_item){.text={a->isa_choices[i].text},.selected=i==a->isa_choice_selected};
    static struct du_item tabs[1];tabs[0].text[0]=_("Setting");
    du_property_sheet(a->ui,ISA_VALUE,_("Change Setting"),520,360,tabs,1);
    a->ui->dialog.changed=isa_resources_changed;a->ui->dialog.sheet_ctx=a;
    a->ui->dialog.accept=isa_value_accept;a->ui->dialog.accept_ctx=a;
    a->ui->dialog.buttons=2;
    a->ui->dialog.items[0].box=a->ui->dialog.items[1].box;a->ui->dialog.items[1].box=a->ui->dialog.items[2].box;
    a->ui->dialog.items[2].hidden=a->ui->dialog.items[2].disabled=1;
    du_property_control(a->ui,4,DU_LABEL,ISA_NOTE,(struct du_rect){24,46,460,24},_("# Current setting    * Conflicting setting"));
    struct du_widget *w=du_property_control(a->ui,5,DU_LISTVIEW,ISA_VALUES,(struct du_rect){24,76,460,156},"");
    w->items=a->isa_choice_items;w->count=a->isa_choice_count;w->active=a->isa_choice_selected;w->view=DU_DETAILS;
    w->column_count=1;w->columns[0]=(struct du_column){_("Value (mode / width / attributes)"),436,0};
    du_property_control(a->ui,6,DU_LABEL,ISA_INFO,(struct du_rect){24,244,460,40},"");
    isa_value_information(a);
}
static int isa_resources_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id<ISA_SHEET || e->id>ISA_INFO) return 0;
    struct ciuki_isa_resources *r=&a->isa_resources;
    if(e->id==ISA_AUTO && e->type==DU_EV_CHANGE) {
        a->isa_automatic=!!a->ui->dialog.items[4].value;
        if(!a->isa_automatic && r->config>=r->configs && r->configs) { r->config=0;(void)isa_call(a,CIUKI_ISA_RES_CONFIG); }
        isa_resources_sheet(a);
    } else if(e->id==ISA_CONFIG && (e->type==DU_EV_SELECT || e->type==DU_EV_CHANGE) && e->index>=0) {
        struct ciuki_isa_resources before=*r;r->config=(unsigned)e->index;int error=isa_call(a,CIUKI_ISA_RES_CONFIG);
        if(error) { *r=before;isa_resources_error(a,error); }else { a->isa_entry=0;isa_resources_sheet(a); }
    } else if(e->id==ISA_LIST && (e->type==DU_EV_SELECT || e->type==DU_EV_OPEN) && e->index>=0 && (unsigned)e->index<r->count) {
        a->isa_entry=(unsigned)e->index;
    } else if(e->id==ISA_CHANGE && e->type==DU_EV_ACTIVATE) {
        isa_resource_value(a);
    } else if(e->id==ISA_VALUES && (e->type==DU_EV_SELECT || e->type==DU_EV_OPEN) && e->index>=0 && (unsigned)e->index<a->isa_choice_count) {
        a->isa_choice_selected=(unsigned)e->index;isa_value_information(a);
    } else if(e->id==ISA_VALUE && e->type==DU_EV_DIALOG) {
        isa_resources_sheet(a);
    }
    return 1;
}
