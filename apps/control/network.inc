/* Network applet: UI thread never waits for DNS, disk or TCP.
 * SPDX-License-Identifier: MIT */
enum { N_LIST=1400, N_TABS, N_AUTO, N_STATIC, N_IP, N_MASK, N_GATEWAY,
       N_DNS1, N_DNS2, N_DNS3, N_HOST, N_DOMAIN, N_ENABLED, N_MEDIA,
       N_APPLY, N_REFRESH, N_RENEW, N_RELEASE, N_TEST_NAME, N_TEST, N_FRAME, N_SHARING,
       N_ADD, N_REMOVE /* fx-ndis round 31: network components */, N_PROPERTIES /* round 32 */ };
static void network_build(struct cp_app *a);
static void network_ip(char out[16], uint32_t ip)
{ const uint8_t *b=(const void *)&ip; snprintf(out,16,"%u.%u.%u.%u",b[0],b[1],b[2],b[3]); }
static int network_parse(const char *s,uint32_t *out)
{
    uint8_t b[4];
    for (unsigned i=0;i<4;i++) {
        unsigned n=0,v=0; while (*s>='0' && *s<='9') { if (++n>3) return 0; v=v*10+(unsigned)(*s++-'0'); }
        if (!n || v>255 || (i<3 ? *s++!='.' : *s!=0)) return 0; b[i]=(uint8_t)v;
    }
    memcpy(out,b,4); return 1;
}
static void network_note(struct cp_app *a,const char *s)
{ snprintf(a->network_message,sizeof(a->network_message),"%s",s); text(a,C_STATUS,s); }
static int network_capture_edits(struct cp_app *a)
{
    if (a->network_tab!=1 || !a->network.count) return 1;
    uint32_t *values[]={&a->network_edit.address,&a->network_edit.mask,&a->network_edit.gateway,
        &a->network_edit.dns[0],&a->network_edit.dns[1],&a->network_edit.dns[2]};
    const int ids[]={N_IP,N_MASK,N_GATEWAY,N_DNS1,N_DNS2,N_DNS3};
    for (unsigned i=0;i<6;i++) {
        struct du_widget *w=du_get(a->ui,ids[i]);
        if (a->network_edit.dhcp && i<3) { *values[i]=0; continue; }
        if (!w || !w->text[0]) { *values[i]=0; continue; }
        if (!network_parse(w->text,values[i])) { network_note(a,_("Enter IPv4 addresses as four numbers from 0 to 255.")); return 0; }
    }
    struct du_widget *h=du_get(a->ui,N_HOST),*d=du_get(a->ui,N_DOMAIN);
    if (h && strlen(h->text)>=sizeof(a->network_edit.hostname)) { network_note(a,_("The host name is too long.")); return 0; }
    if (d && strlen(d->text)>=sizeof(a->network_edit.domain)) { network_note(a,_("The domain is too long.")); return 0; }
    snprintf(a->network_edit.hostname,sizeof(a->network_edit.hostname),"%s",h ? h->text : "");
    snprintf(a->network_edit.domain,sizeof(a->network_edit.domain),"%s",d ? d->text : "");
    return 1;
}
static int network_read_edits(struct cp_app *a)
{
    struct ciuki_net_config before=a->network_edit;
    if(network_capture_edits(a)) return 1;
    a->network_edit=before; return 0;
}
static int network_dirty(struct cp_app *a)
{
    if(a->network_selected>=a->network.count) return 0;
    const struct ciuki_net_control *n=&a->network.adapters[a->network_selected];
    if(memcmp(&a->network_edit,&n->config,sizeof(n->config)) || a->network_frame_type!=n->ipx_frame_type) return 1;
    if(a->network_tab==1) {
        const uint32_t values[]={n->config.address,n->config.mask,n->config.gateway,n->config.dns[0],n->config.dns[1],n->config.dns[2]};
        const int ids[]={N_IP,N_MASK,N_GATEWAY,N_DNS1,N_DNS2,N_DNS3};
        for(unsigned k=0;k<6;k++) {
            struct du_widget *w=du_get(a->ui,ids[k]); char value[16]; network_ip(value,values[k]);
            if(w && !w->disabled && strcmp(value,w->text)) return 1;
        }
        struct du_widget *w=du_get(a->ui,N_HOST);
        if(w && strcmp(w->text,n->config.hostname)) return 1;
        w=du_get(a->ui,N_DOMAIN); if(w && strcmp(w->text,n->config.domain)) return 1;
    }
    return 0;
}
static void network_sync(struct cp_app *a)
{
    if(a->page!=CP_NETWORK) return;
    struct du_widget *w=du_get(a->ui,N_APPLY);
    if(w) { int disabled=a->network_busy || !a->host.network_begin || !network_dirty(a);
        if(w->disabled!=disabled) { w->disabled=disabled; du_invalidate_widget(a->ui,w->id); } }
}
static void network_begin(struct cp_app *a,unsigned op)
{
    if (a->network_busy || !a->host.network_begin) return;
    struct ciuki_net_control record={.version=1,.size=sizeof(record),.index=a->network_selected,.config=a->network_edit};
    if (a->network_selected<a->network.count) record.generation=a->network.adapters[a->network_selected].generation;
    record.ipx_frame_type=a->network_frame_type;
    const char *name=a->network_test_name[0] ? a->network_test_name : "example.com";
    int e=a->host.network_begin(a->host.ctx,op,&record,name);
    if (e) { network_note(a,_("The network operation could not start.")); return; }
    a->network_busy=1; network_note(a,op==CP_NET_TEST ? _("Testing DNS and gateway...") : _("Reading or applying network settings..."));
}
static void network_poll(struct cp_app *a)
{
    if (a->building || !a->network_busy || !a->host.network_poll) return;
    struct cp_network_result result;
    if (a->host.network_poll(a->host.ctx,&result)<=0) return;
    a->network_busy=0; result.count=result.count>2 ? 0 : result.count;
    if(a->network_saving && (!result.count || a->network_selected>=result.count) && !result.error) result.error=-ENODEV;
    if(a->network_saving && result.error) {
        a->network_saving=a->network_accept=a->network_apply_next=0;
        a->close_pending=a->navigation_pending=0;
        network_note(a,result.message[0] ? result.message : _("Network settings could not be saved. Choose Apply to retry."));
        if(a->page==CP_NETWORK) build(a);
        return;
    }
    unsigned frame=a->network_frame_type;
    a->network=result; a->network_loaded=1;
    if (a->network_selected>=result.count) a->network_selected=0;
    if (result.count) { a->network_edit=result.adapters[a->network_selected].config; a->network_frame_type=result.adapters[a->network_selected].ipx_frame_type; }
    if(a->network_saving && a->network_apply_next && result.count) {
        a->network_apply_next=0; a->network_frame_type=frame;
        network_begin(a,CP_NET_IPX);
        if(!a->network_busy) a->network_saving=a->network_accept=0;
        if(a->page==CP_NETWORK) build(a);
        return;
    }
    if(a->network_saving) { a->network_saving=0; if(a->host.apply) (void)a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0); if(a->network_accept) a->quit=1; a->network_accept=0; }
    network_note(a,result.message[0] ? result.message : result.error ? _("Network settings could not be read or applied.") : _("Network settings are current."));
    if (a->page==CP_NETWORK) build(a);
}
static void network_field(struct cp_app *a,int id,int x,int y,const char *label,uint32_t value,int disabled)
{
    char s[16]; network_ip(s,value);
    add(a,DU_LABEL,id+100,x,y,244,14,label);
    add(a,DU_EDIT,id,x,y+15,244,22,s)->disabled=(uint8_t)disabled;
}
static void network_build(struct cp_app *a)
{
    if (!a->network_loaded && !a->network_busy) network_begin(a,CIUKI_NETCTL_GET);
    for (unsigned i=0;i<a->network.count;i++) {
        struct ciuki_net_control *n=&a->network.adapters[i];
        char description[128];const char *name=n->driver;
        if(!strcmp(n->driver,"ndis") && a->host.network_adapter_name &&
           !a->host.network_adapter_name(a->host.ctx,n,description,sizeof(description))) name=description;
        snprintf(a->network_names[i],sizeof(a->network_names[i]),"%s - %s%s",n->name,name,n->config.enabled ? "" : _(" (disabled)"));
        a->network_items[i]=(struct du_item){.text={a->network_names[i]}};
    }
    /* fx-w98ui: the machine-wide buttons (clients and bindings, services) stand beside the adapter list;
     * on the bottom row they lay over Renew and Release (x 124-312) whenever an adapter exists. */
    int side=a->host.np_begin || a->host.provider_begin;
    struct du_widget *w=add(a,DU_LISTVIEW,N_LIST,24,44,side ? 336 : 508,52,"");
    w->items=a->network_items; w->count=a->network.count; w->active=a->network_selected;
    w->view=DU_DETAILS; w->column_count=1; w->columns[0]=(struct du_column){_("Network adapters"),side ? 312 : 484,0};
    du_set_text(w,a->network_busy ? _("Reading adapters...") : _("No network adapter detected.")); w->disabled=(uint8_t)a->network_busy;
    const char *const tabs[]={_("Adapter Properties"),_("TCP/IP Properties"),_("Status"),_("IPX/SPX Properties")};
    for (unsigned i=0;i<4;i++) a->network_tabs[i]=(struct du_item){.text={tabs[i]}};
    /* fx-w98ui: the adapter tabs enclose the adapter's settings (the strip used to be 28 px tall, an
     * empty page above controls drawn outside it); with no adapter there is nothing to show in them. */
    if (!a->network.count) { add(a,DU_LABEL,1510,24,110,508,18,_("No configurable network adapter is available.")); }
    else {
        w=add(a,DU_TABS,N_TABS,16,102,524,228,""); w->items=a->network_tabs; w->count=4; w->active=a->network_tab;
        struct ciuki_net_control *n=&a->network.adapters[a->network_selected];
        char line[160],ip[16],mask[16];
        if (a->network_tab==0) {
            snprintf(line,sizeof(line),_("Driver: %s   PCI: %04x:%04x"),n->driver,n->pci_vendor,n->pci_device);
            add(a,DU_LABEL,1510,24,142,508,18,line);
            snprintf(line,sizeof(line),_("IRQ: %u   I/O: 0x%04x   MMIO: 0x%08x"),n->irq,n->io_base,n->mmio_base);
            add(a,DU_LABEL,1511,24,168,508,18,line);
            snprintf(line,sizeof(line),_("MAC: %02x:%02x:%02x:%02x:%02x:%02x"),n->mac[0],n->mac[1],n->mac[2],n->mac[3],n->mac[4],n->mac[5]);
            add(a,DU_LABEL,1512,24,194,508,18,line);
            snprintf(line,sizeof(line),_("Link: %s   Speed: %u Mb/s   Duplex: %s"),n->link==2 ? C_("link","connected") : n->link==1 ? C_("link","disconnected") : C_("link","unknown"),n->speed,n->duplex==2 ? C_("duplex","full") : n->duplex==1 ? C_("duplex","half") : C_("link","unknown"));
            add(a,DU_LABEL,1513,24,220,508,18,line);
            w=add(a,DU_CHECKBOX,N_ENABLED,24,246,340,22,_("Enable this network interface")); w->value=(int)a->network_edit.enabled;
            /* fx-cpfunc: the link mode is a drop-down list with a label (it was a push button reading
             * "Media: 10 Mb/s, half duplex" that cycled on each click, with "full"/"half" untranslated). */
            static struct du_item media_items[5];
            media_items[0]=(struct du_item){.text={_("Auto negotiation")}};
            media_items[1]=(struct du_item){.text={_("10 Mb/s, half duplex")}};
            media_items[2]=(struct du_item){.text={_("10 Mb/s, full duplex")}};
            media_items[3]=(struct du_item){.text={_("100 Mb/s, half duplex")}};
            media_items[4]=(struct du_item){.text={_("100 Mb/s, full duplex")}};
            unsigned media=a->network_edit.speed==10 ? (a->network_edit.duplex==2 ? 2u : 1u) : a->network_edit.speed==100 ? (a->network_edit.duplex==2 ? 4u : 3u) : 0u;
            add(a,DU_LABEL,1519,24,282,124,18,_("&Media type:"));
            w=add(a,DU_COMBO,N_MEDIA,152,278,196,24,""); du_combo_set(w,media_items,5,media);
            w->disabled=(uint8_t)(!(n->media_caps & (CIUKI_NET_MEDIA_10|CIUKI_NET_MEDIA_100)) || a->network_busy);
            add(a,DU_LABEL,1514,24,310,a->host.sharing_open ? 340 : 508,16,_("Resource assignments are managed by the system."));
            if (a->host.sharing_open) add(a,DU_BUTTON,N_SHARING,380,302,148,24,_("File and Print Sharing..."));
        } else if (a->network_tab==1) {
            w=add(a,DU_RADIO,N_AUTO,24,136,252,22,_("Obtain an IP address automatically")); w->value=(int)a->network_edit.dhcp;
            w=add(a,DU_RADIO,N_STATIC,284,136,248,22,_("Specify an IP address")); w->value=!a->network_edit.dhcp;
            network_field(a,N_IP,24,160,_("IP address:"),a->network_edit.address,(int)a->network_edit.dhcp);
            network_field(a,N_MASK,284,160,_("Subnet mask:"),a->network_edit.mask,(int)a->network_edit.dhcp);
            network_field(a,N_GATEWAY,24,202,_("Default gateway:"),a->network_edit.gateway,(int)a->network_edit.dhcp);
            network_field(a,N_DNS1,284,202,_("DNS server 1 (0 = automatic for DHCP):"),a->network_edit.dns[0],0);
            network_field(a,N_DNS2,24,244,_("DNS server 2:"),a->network_edit.dns[1],0);
            network_field(a,N_DNS3,284,244,_("DNS server 3:"),a->network_edit.dns[2],0);
            add(a,DU_LABEL,1515,24,286,244,14,_("Host name:")); add(a,DU_EDIT,N_HOST,24,301,244,22,a->network_edit.hostname);
            add(a,DU_LABEL,1516,284,286,244,14,_("Domain:")); add(a,DU_EDIT,N_DOMAIN,284,301,244,22,a->network_edit.domain);
        } else if (a->network_tab==3) {
            const char *const frames[]={_("Auto"),_("Ethernet 802.2"),_("Ethernet 802.3"),_("Ethernet II"),_("Ethernet SNAP")};
            static const unsigned selection[]={2,1,3,4,0};
            add(a,DU_LABEL,1510,24,144,508,18,_("IPX/SPX-compatible Protocol - Advanced"));
            add(a,DU_LABEL,1511,24,182,508,18,_("Frame type (machine setting):"));
            for(unsigned i=0;i<5;i++)a->network_frames[i]=(struct du_item){.text={frames[i]}};
            w=add(a,DU_COMBO,N_FRAME,24,210,300,26,"");
            du_combo_set(w,a->network_frames,5,selection[a->network_frame_type<=4 ? a->network_frame_type : 4]);
            add(a,DU_LABEL,1512,24,258,508,18,_("Auto detects routers; without routers it uses Ethernet 802.2."));
            add(a,DU_LABEL,1513,24,286,508,18,_("An administrator can save this setting for all adapters."));
        } else {
            network_ip(ip,n->address); network_ip(mask,n->mask);
            snprintf(line,sizeof(line),_("IP: %s   Mask: %s"),ip,mask); add(a,DU_LABEL,1510,24,140,508,18,line);
            network_ip(ip,n->gateway); snprintf(line,sizeof(line),_("Gateway: %s"),ip); add(a,DU_LABEL,1511,24,162,508,18,line);
            for (unsigned i=0;i<3;i++) { network_ip(ip,n->dns[i]); snprintf(line,sizeof(line),_("DNS %u: %s"),i+1,ip); add(a,DU_LABEL,1512+(int)i,24,180+(int)i*20,508,18,line); }
            snprintf(line,sizeof(line),_("Lease: %u s   Remaining: %u s"),n->lease_seconds,n->lease_remaining); add(a,DU_LABEL,1515,24,240,508,18,line);
            snprintf(line,sizeof(line),_("Packets sent: %llu   Received: %llu"),(unsigned long long)n->tx_packets,(unsigned long long)n->rx_packets); add(a,DU_LABEL,1516,24,260,508,18,line);
            snprintf(line,sizeof(line),_("Errors: TX %llu   RX %llu"),(unsigned long long)n->tx_errors,(unsigned long long)n->rx_errors); add(a,DU_LABEL,1517,24,280,508,18,line);
            add(a,DU_LABEL,1518,24,306,48,18,_("Name:")); add(a,DU_EDIT,N_TEST_NAME,76,302,352,22,a->network_test_name[0] ? a->network_test_name : "example.com");
            add(a,DU_BUTTON,N_TEST,440,302,88,24,_("Test"))->disabled=(uint8_t)a->network_busy;
        }
        add(a,DU_BUTTON,N_RENEW,124,336,88,24,_("Renew"))->disabled=(uint8_t)(a->network_busy || !n->config.dhcp || !n->config.enabled);
        add(a,DU_BUTTON,N_RELEASE,224,336,88,24,_("Release"))->disabled=(uint8_t)(a->network_busy || !n->config.dhcp || !n->config.enabled);
    }
    property_commands(a,N_APPLY);
    network_sync(a);
    add(a,DU_BUTTON,N_REFRESH,24,336,88,24,_("Refresh"))->disabled=(uint8_t)a->network_busy;
    /* fx-ndis round 31 (lead decision 3): Windows 98's Network dialog Add...
     * and Remove for network components (protocols, virtual adapters and
     * services from a driver pack INF). */
    if(a->host.pack_component_models) {
        /* Round 32: Add..., Remove and Properties, as Windows 98's Network dialog has them. */
        add(a,DU_BUTTON,N_ADD,324,336,60,24,_("Add..."))->disabled=(uint8_t)(a->network_busy || !cp_netc_available(a));
        add(a,DU_BUTTON,N_REMOVE,388,336,64,24,_("Remove"))->disabled=(uint8_t)(a->network_busy || !a->host.pack_components || a->pack_busy);
        add(a,DU_BUTTON,N_PROPERTIES,456,336,76,24,_("Properties"))->disabled=
            (uint8_t)(a->network_busy || !a->host.pack_components || !a->host.pack_configure || a->pack_busy);
    }
    if(a->host.np_begin)add(a,DU_BUTTON,CP_NP_OPEN,368,44,164,24,_("Clients and bindings..."))->disabled=a->network_busy;
    if(a->host.provider_begin)add(a,DU_BUTTON,CP_PROVIDER_OPEN,368,72,164,24,_("Services..."))->disabled=a->network_busy;
    if (a->network_busy) for (unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *busy=&a->ui->widgets[i];
        if (busy->id>=N_LIST && busy->id<=N_PROPERTIES) busy->disabled=1;
    }
    text(a,C_STATUS,a->network_message);
}
static int network_event(struct cp_app *a,const struct du_event *e)
{
    if (a->page!=CP_NETWORK) return 0;
    if (e->id==N_LIST && e->type==DU_EV_SELECT && !a->network_busy && e->index>=0 && (unsigned)e->index<a->network.count) {
        if(network_dirty(a)) {
            du_get(a->ui,N_LIST)->active=a->network_selected; du_invalidate_widget(a->ui,N_LIST);
            network_note(a,_("Choose Apply before selecting another adapter, or Cancel to discard changes.")); return 1;
        }
        a->network_selected=(unsigned)e->index; a->network_edit=a->network.adapters[a->network_selected].config; a->network_frame_type=a->network.adapters[a->network_selected].ipx_frame_type; build(a); return 1;
    }
    if (e->id==N_TABS && e->type==DU_EV_SELECT && e->index>=0 && e->index<4) {
        if (!network_read_edits(a)) return 1; a->network_tab=(unsigned)e->index; build(a); return 1;
    }
    if (a->network_busy) return e->id==CP_OK;
    if (e->id==N_FRAME && e->type==DU_EV_SELECT && e->index>=0 && e->index<5) {
        static const unsigned values[]={4,1,0,2,3};
        a->network_frame_type=values[e->index];return 1;
    }
    if (e->type==DU_EV_CHANGE && e->id==N_ENABLED) { a->network_edit.enabled=(uint32_t)e->index; return 1; }
    if (e->type==DU_EV_CHANGE && (e->id==N_AUTO || e->id==N_STATIC)) {
        if (!network_read_edits(a)) return 1; a->network_edit.dhcp=e->id==N_AUTO; build(a); return 1;
    }
    if (e->id==N_MEDIA && e->type==DU_EV_SELECT) {
        if (e->index<0 || e->index>4) return 1;
        unsigned mode=(unsigned)e->index;
        a->network_edit.speed=mode ? mode<3 ? 10 : 100 : 0; a->network_edit.duplex=mode ? (mode-1)%2+1 : 0; build(a); return 1;
    }
    if (e->type!=DU_EV_ACTIVATE) return 0;
    if (e->id==N_ADD) { cp_netc_add(a); return 1; }
    if (e->id==N_REMOVE) { cp_netc_remove(a); return 1; }
    if (e->id==N_PROPERTIES) { cp_netc_properties(a); return 1; }
    if (e->id==N_SHARING && a->host.sharing_open) {
        if (a->host.sharing_open(a->host.ctx)) network_note(a,_("File and Printer Sharing could not be opened."));
        return 1;
    }
    if (e->id==N_AUTO || e->id==N_STATIC) {
        if (!network_read_edits(a)) return 1; a->network_edit.dhcp=e->id==N_AUTO; build(a); return 1;
    }
    if (e->id==N_ENABLED) { struct du_widget *w=du_get(a->ui,N_ENABLED); a->network_edit.enabled=w ? (uint32_t)w->value : 0; return 1; }
    unsigned op;
    if (e->id==N_REFRESH) op=CIUKI_NETCTL_GET;
    else if (e->id==N_APPLY || e->id==CP_OK) {
        if(!network_read_edits(a)) return 1;
        if(!network_dirty(a)) { if(e->id==CP_OK) a->quit=1; return 1; }
        if(a->network_selected>=a->network.count) return 1;
        const struct ciuki_net_control *n=&a->network.adapters[a->network_selected];
        int config=memcmp(&a->network_edit,&n->config,sizeof(n->config))!=0;
        a->network_apply_next=config && a->network_frame_type!=n->ipx_frame_type;
        a->network_saving=1; a->network_accept=e->id==CP_OK;
        op=config ? CIUKI_NETCTL_SET : CP_NET_IPX;
    }
    else if (e->id==N_RENEW) op=CIUKI_NETCTL_RENEW;
    else if (e->id==N_RELEASE) op=CIUKI_NETCTL_RELEASE;
    else if (e->id==N_TEST) { struct du_widget *w=du_get(a->ui,N_TEST_NAME); snprintf(a->network_test_name,sizeof(a->network_test_name),"%s",w ? w->text : ""); op=CP_NET_TEST; }
    else return 0;
    if(!a->network_saving && network_dirty(a)) { network_note(a,_("Choose Apply before refreshing network settings, or Cancel to discard changes.")); return 1; }
    network_begin(a,op); if(a->network_saving && !a->network_busy) a->network_saving=a->network_accept=a->network_apply_next=0;
    build(a); return 1;
}
