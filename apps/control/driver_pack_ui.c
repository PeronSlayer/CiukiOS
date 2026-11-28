/* Device Manager local pack workflow. SPDX-License-Identifier: GPL-2.0-only */
#include "control.h"
#include "../../sdk/private/system_ansi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "l10n.h"
static const struct ciuki_device_record *selected(struct cp_app *a)
{
    if(!a->devices_ok) return NULL;
    for(unsigned i=0;i<a->devices.count;i++) if(a->devices.devices[i].id==a->selected_device_id) {
        const struct ciuki_device_record *d=&a->devices.devices[i];
        return d->class_id==CIUKI_DEVICE_NETWORK && d->bus_type==CIUKI_BUS_PCI &&
            d->state!=CIUKI_DEVICE_ABSENT ? d : NULL;
    }
    return NULL;
}
static struct ndp_device identity(const struct ciuki_device_record *d)
{ return (struct ndp_device){d->bus,d->slot,d->function,d->vendor,d->device,d->sub_vendor,d->sub_device,d->revision}; }
void cp_pack_buttons(struct cp_app *a)
{
    struct du_widget *install=du_get(a->ui,CP_PACK_INSTALL),*remove=du_get(a->ui,CP_PACK_REMOVE);
    const struct ciuki_device_record *d=selected(a);
    int eligible=d && d->state!=CIUKI_DEVICE_QUARANTINED;
    if(install) install->disabled=!eligible || !a->host.pack_scan || !a->host.pack_preview || !a->host.pack_install;
    if(remove) remove->disabled=!eligible || !a->host.pack_remove;
    struct du_widget *details=du_get(a->ui,CP_PACK_DETAILS);
    if(details) details->disabled=!d || !a->host.pack_details;
}
static void message(struct cp_app *a,const char *text)
{ du_message(a->ui,CP_PACK_PREVIEW,_("Install driver from pack"),text,DU_DLG_ICON_INFO,NULL,0,0,0); a->pack_valid=0; a->pack_index=a->pack_count; }
static void files(struct cp_app *a)
{
    char body[DU_DIALOG_TEXT]; size_t at=0;
    struct ndp_manifest *m=&a->pack->manifest;
    unsigned first=a->pack_file_page*12,end=first+12;
    if(end>m->file_count) end=m->file_count;
    if(!a->pack_file_page && a->pack_show_installed && a->pack_deleted_by[0]) {
        int n=snprintf(body,sizeof(body),_("The driver service was deleted by the installation of %s. Update or reinstall this driver.\n\n"),a->pack_deleted_by);
        if(n>0 && (size_t)n<sizeof(body)) at=(size_t)n;
    }
    for(unsigned i=first;i<end;i++) {
        /* fx-ndis round 11: the INF-named destination, as Windows' Driver
         * File Details lists each file's installed path. */
        const struct ndp_destination *d=m->version>=5?&m->destinations[i]:NULL;
        const char *folder=d && d->dirid?ndp_dirid_folder(d->dirid):NULL;
        /* Round 12: the destination's own (long, ANSI) name and folder. */
        char leaf[200],subdir[200];
        ciuki_ansi_label_utf8(ndp_destination_name(m,i),64,leaf,sizeof(leaf));
        ciuki_ansi_label_utf8(d?d->subdir:"",64,subdir,sizeof(subdir));
        int n=folder?snprintf(body+at,sizeof(body)-at,"%s  (Windows%s%s%s%s)\n",leaf,*folder?"\\":"",folder,
                               subdir[0]?"\\":"",subdir):
                     snprintf(body+at,sizeof(body)-at,"%s\n",m->files[i].name);
        if(n<0 || (size_t)n>=sizeof(body)-at) break;
        at+=(size_t)n;
    }
    for(unsigned i=0;!a->pack_file_page && m->version>=5 && i<m->delete_count;i++) {
        const char *folder=ndp_dirid_folder(m->deletes[i].dirid);
        char leaf[200],subdir[200];
        ciuki_ansi_label_utf8(m->deletes[i].name,64,leaf,sizeof(leaf));
        ciuki_ansi_label_utf8(m->deletes[i].subdir,64,subdir,sizeof(subdir));
        int n=snprintf(body+at,sizeof(body)-at,_("Deleted: Windows%s%s%s%s\\%s\n"),folder && *folder?"\\":"",folder?folder:"",
                       subdir[0]?"\\":"",subdir,leaf);
        if(n<0 || (size_t)n>=sizeof(body)-at) break;
        at+=(size_t)n;
    }
    if(!at) snprintf(body,sizeof(body),_("No files."));
    const char *const more[]={_("Next files"),_("Back")},*const last[]={_("Back")};
    du_message(a->ui,CP_PACK_FILES,_("Driver package files"),body,DU_DLG_ICON_INFO,end<m->file_count?more:last,end<m->file_count?2:1,0,end<m->file_count?1:0);
}
static void preview(struct cp_app *a)
{
    if(a->pack_index>=a->pack_count) { message(a,_("No more INF packages in this location. Select another folder or CD.")); return; }
    if(!a->pack) a->pack=calloc(1,sizeof(*a->pack));
    if(!a->pack) { message(a,_("Not enough memory to preview the package.")); return; }
    int r=a->host.pack_preview(a->host.ctx,a->pack,a->pack_root,a->pack_names[a->pack_index],&a->pack_device,a->pack_reason);
    a->pack_valid=!r;
    char body[DU_DIALOG_TEXT]; size_t at=0;
    if(r) snprintf(body,sizeof(body),_("INF: %s\n\nCannot install: %s"),a->pack_names[a->pack_index],a->pack_reason);
    else {
        struct ndp_manifest *m=&a->pack->manifest;
        char name[384],provider[384];
        ciuki_ansi_label_utf8(m->name,sizeof(m->name),name,sizeof(name));
        ciuki_ansi_label_utf8(m->provider,sizeof(m->provider),provider,sizeof(provider));
        int n=snprintf(body,sizeof(body),_("Driver: %s\nProvider: %s\nVersion: %s\nMatching ID: %s\nService: %s\nStatus: %s\nFiles:\n"),name,provider,m->driver_version,m->hardware_id,m->service,m->reason);
        at=n>0 && (size_t)n<sizeof(body) ? (size_t)n : sizeof(body)-1;
        for(unsigned i=0;i<m->file_count && at<sizeof(body)-1;i++) {
            n=snprintf(body+at,sizeof(body)-at,"%s%s",i?", ":"",m->files[i].name);
            if(n<0 || (size_t)n>=sizeof(body)-at) { at=sizeof(body)-1; break; } at+=(size_t)n;
        }
        snprintf(body+at,sizeof(body)-at,_("\nNative driver remains the default."));
    }
    const char *const valid[]={_("Install disabled"),_("Files..."),_("Next INF"),_("Cancel")};
    const char *const qualified[]={_("Install"),_("Files..."),_("Next INF"),_("Cancel")};
    const char *const rejected[]={_("Next INF"),_("Cancel")};
    du_message(a->ui,CP_PACK_PREVIEW,_("Install driver from pack"),body,DU_DLG_ICON_INFO,r?rejected:a->pack->manifest.enabled?qualified:valid,r?2:4,r?0:3,r?1:3);
}
int cp_pack_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id<CP_PACK_INSTALL || e->id>CP_PACK_DETAILS) return 0;
    if(e->id==CP_PACK_DETAILS && e->type==DU_EV_ACTIVATE) {
        const struct ciuki_device_record *d=selected(a);if(!d || !a->host.pack_details) return 1;
        if(!a->pack) a->pack=calloc(1,sizeof(*a->pack));
        struct ndp_device device=identity(d);
        if(!a->pack || a->host.pack_details(a->host.ctx,&device,&a->pack->manifest)) { message(a,_("No installed driver package is available."));return 1; }
        a->pack_deleted_by[0]=0;
        if(a->host.pack_service_deleted && a->host.pack_service_deleted(a->host.ctx,&device,a->pack_deleted_by)!=1) a->pack_deleted_by[0]=0;
        a->pack_valid=1;a->pack_show_installed=1;a->pack_file_page=0;files(a);return 1;
    }
    if((e->id==CP_PACK_INSTALL || e->id==CP_PACK_REMOVE) && e->type==DU_EV_ACTIVATE) {
        const struct ciuki_device_record *d=selected(a); if(!d || d->state==CIUKI_DEVICE_QUARANTINED) return 1;
        a->pack_device=identity(d);
        if(e->id==CP_PACK_INSTALL && a->host.pack_scan && a->host.pack_preview && a->host.pack_install) {
            a->pack_show_installed=0;
            du_input_box(a->ui,CP_PACK_LOCATION,_("Install driver from pack"),_("Pack folder or mounted CD location:"),a->pack_root[0]?a->pack_root:"/media");
        } else if(e->id==CP_PACK_REMOVE && a->host.pack_remove) {
            const char *const buttons[]={_("Remove"),_("Cancel")};
            du_message(a->ui,CP_PACK_CONFIRM_REMOVE,_("Remove driver package"),_("Remove this adapter's imported package? The native driver remains the default."),DU_DLG_ICON_WARNING,buttons,2,1,1);
        }
    } else if(e->id==CP_PACK_LOCATION && e->type==DU_EV_DIALOG && !e->index && e->text) {
        if(strlen(e->text)>=sizeof(a->pack_root)) { message(a,_("The location is too long.")); return 1; }
        strcpy(a->pack_root,e->text); a->pack_index=0;
        a->pack_count=a->host.pack_scan(a->host.ctx,a->pack_root,a->pack_names,32);
        if(a->pack_count<=0) message(a,_("No readable INF packages found, or the folder exceeds the bounded scan limit."));
        else if(a->pack_show_installed) { a->pack_show_installed=0; a->pack_valid=0; }
        else preview(a);
    } else if(e->id==CP_PACK_PREVIEW && e->type==DU_EV_DIALOG) {
        if(a->pack_valid && !e->index) {
            int r=a->host.pack_install(a->host.ctx,a->pack,a->pack_root,a->pack_reason);
            if(r && !a->pack_reason[0]) snprintf(a->pack_reason,sizeof(a->pack_reason),_("The package could not be installed."));
            /* fx-notify section 8: "Device installed", Device Manager as its action. */
            if(!r && a->host.notify) {
                const struct ciuki_device_record *d=selected(a);char body[160];
                if(d && d->name[0]) snprintf(body,sizeof(body),_("The driver for %.64s is installed. Device Manager shows its state."),d->name);
                else snprintf(body,sizeof(body),"%s",_("The driver for this device is installed. Device Manager shows its state."));
                a->host.notify(a->host.ctx,_("Device installed"),body,"computer","device.added","devices","Device Manager"); /* l10n-ignore: notification identity */
            }
            message(a,a->pack_reason);
        } else if(a->pack_valid && e->index==1) { a->pack_file_page=0; files(a); }
        else if((a->pack_valid && e->index==2) || (!a->pack_valid && !e->index && a->pack_index<a->pack_count)) { a->pack_index++; preview(a); }
    } else if(e->id==CP_PACK_FILES && e->type==DU_EV_DIALOG && a->pack_valid) {
        if(!e->index && (a->pack_file_page+1)*12<a->pack->manifest.file_count) { a->pack_file_page++; files(a); }
        else if(a->pack_show_installed) { a->pack_show_installed=0;a->pack_valid=0; }
        else preview(a);
    } else if(e->id==CP_PACK_CONFIRM_REMOVE && e->type==DU_EV_DIALOG && !e->index) {
        (void)a->host.pack_remove(a->host.ctx,&a->pack_device,a->pack_reason); message(a,a->pack_reason);
    }
    return 1;
}
