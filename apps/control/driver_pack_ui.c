/* Device Manager local pack workflow. SPDX-License-Identifier: GPL-2.0-only */
#include "control.h"
#include "netc_choice.h"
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
        /* fx-ndis round 27: also a System device: a function a WDM bus
         * package serves (nForce networking is PCI class 06/80), or the
         * parent of a selected bus child. */
        return (d->class_id==CIUKI_DEVICE_NETWORK || d->class_id==CIUKI_DEVICE_SYSTEM) && d->bus_type==CIUKI_BUS_PCI &&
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
    int eligible=d && d->state!=CIUKI_DEVICE_QUARANTINED && !a->pack_busy;
    if(install) install->disabled=!eligible || !a->host.pack_scan || !a->host.pack_preview || !a->host.pack_install;
    /* Round 28 (lead decision 1): a child row's package is removable when
     * one is installed and bound to it (Windows' Uninstall on that devnode). */
    const struct ciuki_bus_child *child=a->selected_child?cp_bus_child(a,(unsigned)a->selected_child-1,NULL):NULL;
    if(remove) remove->disabled=!eligible || !a->host.pack_remove || (a->selected_child && (!child || !(child->flags&CIUKI_BUS_CHILD_DRIVER)));
    if(install && a->selected_child && !a->host.pack_preview_child) install->disabled=1;
    /* fx-ndis round 32: a virtual adapter row: Remove (its intermediate
     * driver's notify object removes it, as Windows' Uninstall does). */
    if(a->selected_virtual && (unsigned)a->selected_virtual<=a->virtual_count) {
        if(install) install->disabled=1;
        if(remove) remove->disabled=a->pack_busy || !a->host.pack_configure;
    }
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
        /* Round 12: the destination's own (long, ANSI) name and folder.
         * Round 18: the Win32 folder (outside the Windows folder too);
         * round 19: on any volume, DIRID 1 the media folder. */
        char leaf[200],ansi[300],where[480];
        bool dest=d && d->dirid && !ndp_destination_win32(m,d->dirid,d->subdir,"",ansi,sizeof(ansi));
        ciuki_ansi_label_utf8(ndp_destination_name(m,i),64,leaf,sizeof(leaf));
        if(dest) ciuki_ansi_label_utf8(ansi,sizeof(ansi),where,sizeof(where));
        int n=dest?snprintf(body+at,sizeof(body)-at,"%s  (%s)\n",leaf,where):
                   snprintf(body+at,sizeof(body)-at,"%s\n",m->files[i].name);
        if(n<0 || (size_t)n>=sizeof(body)-at) break;
        at+=(size_t)n;
    }
    for(unsigned i=0;!a->pack_file_page && m->version>=5 && i<m->delete_count;i++) {
        char ansi[300],where[480];
        if(ndp_destination_win32(m,m->deletes[i].dirid,m->deletes[i].subdir,m->deletes[i].name,ansi,sizeof(ansi))) continue;
        ciuki_ansi_label_utf8(ansi,sizeof(ansi),where,sizeof(where));
        int n=snprintf(body+at,sizeof(body)-at,_("Deleted: %s%s\n"),where,"");
        if(n<0 || (size_t)n>=sizeof(body)-at) break;
        at+=(size_t)n;
    }
    if(!at) snprintf(body,sizeof(body),_("No files."));
    const char *const more[]={_("Next files"),_("Back")},*const last[]={_("Back")};
    du_message(a->ui,CP_PACK_FILES,_("Driver package files"),body,DU_DLG_ICON_INFO,end<m->file_count?more:last,end<m->file_count?2:1,0,end<m->file_count?1:0);
}
/* fx-ndis round 18 (lead decision 1): Windows 98 Setup's "Insert Disk"
 * prompt for a Windows 98 file missing from the media (SetupPromptForDisk:
 * the disk's description, the file, and a "Copy files from" location the
 * user may change; Wine 10.0 setupapi dialog.c). OK previews again with
 * the files read from that location; Cancel installs the INF's NT driver,
 * as before round 18, when the INF has one. */
static void insert_disk(struct cp_app *a)
{
    char disk[300],file[600],prompt[DU_DIALOG_TEXT];
    ciuki_ansi_label_utf8(a->pack->need_disk,sizeof(a->pack->need_disk),disk,sizeof(disk));
    ciuki_ansi_label_utf8(a->pack->need_file,sizeof(a->pack->need_file),file,sizeof(file));
    if(!disk[0]) snprintf(disk,sizeof(disk),"%s",_("the driver disk"));
    if(!a->pack_disk[0])
        snprintf(prompt,sizeof(prompt),_("Please insert the disk labeled '%s', and then click OK.\n\nThe Windows 98 file '%s' is needed. "
                 "Choose Cancel to install the INF's Windows NT driver instead, if it has one.\n\nCopy files from:"),disk,file);
    else
        snprintf(prompt,sizeof(prompt),_("The file '%s' on %s cannot be found in that location.\n\nInsert %s, or type the folder that "
                 "holds the file, and then click OK. Choose Cancel to install the INF's Windows NT driver instead, if it has one."),file,disk,disk);
    du_input_box(a->ui,CP_PACK_DISK,_("Insert Disk"),prompt,a->pack->need_path);
}
/* Another INF or location: no disk answer carries over. */
static void media_reset(struct cp_app *a) { a->pack_disk[0]=0;a->pack_media_cancelled=0; }
/* The folder the installation reads its sources from (round 18). */
static const char *install_root(const struct cp_app *a) { return a->pack && a->pack->root[0]?a->pack->root:a->pack_root; }
static void preview(struct cp_app *a)
{
    if(a->pack_index>=a->pack_count) { message(a,_("No more INF packages in this location. Select another folder or CD.")); return; }
    if(!a->pack) a->pack=calloc(1,sizeof(*a->pack));
    if(!a->pack) { message(a,_("Not enough memory to preview the package.")); return; }
    /* Round 27: a bus driver's child takes the Net INF that matches its own IDs. */
    int r=a->pack_for_child?
        a->host.pack_preview_child(a->host.ctx,a->pack,a->pack_root,a->pack_names[a->pack_index],&a->pack_device,a->pack_child.hardware_ids,
                                   a->pack_child.compatible_ids[0]?a->pack_child.compatible_ids:NULL,a->pack_disk[0]?a->pack_disk:NULL,
                                   a->pack_media_cancelled?DP_MEDIA_CANCELLED:0,a->pack_reason):
        a->host.pack_preview(a->host.ctx,a->pack,a->pack_root,a->pack_names[a->pack_index],&a->pack_device,
                             a->pack_disk[0]?a->pack_disk:NULL,a->pack_media_cancelled?DP_MEDIA_CANCELLED:0,a->pack_reason);
    a->pack_valid=!r;
    if(r==DP_NEED_MEDIA) { insert_disk(a);return; }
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
/* The installation's outcome, synchronous or from the worker. */
static void installed(struct cp_app *a,int r)
{
    if(r && !a->pack_reason[0]) snprintf(a->pack_reason,sizeof(a->pack_reason),_("The package could not be installed."));
    /* fx-notify section 8: "Device installed", Device Manager as its action. */
    if(!r && a->host.notify && a->pack_component) {
        char body[192],name[384];
        ciuki_ansi_label_utf8(a->pack->manifest.name,sizeof(a->pack->manifest.name),name,sizeof(name));
        /* Round 32 (hot binding): a protocol binds the running adapters at once. */
        if(!strncmp(a->pack->manifest.class_name,NDP_NETTRANS_CLASS,sizeof(a->pack->manifest.class_name)) ||
           a->pack->manifest.tail.kind==NDP_KIND_VIRTUAL)
            snprintf(body,sizeof(body),_("%.96s is installed and bound to the running network adapters."),name);
        else snprintf(body,sizeof(body),_("%.96s is installed."),name);
        a->host.notify(a->host.ctx,_("Network component installed"),body,"computer","device.added","network","Network"); /* l10n-ignore: notification identity */
    } else if(!r && a->host.notify) {
        const struct ciuki_device_record *d=selected(a);char body[160];
        if(d && d->name[0]) snprintf(body,sizeof(body),_("The driver for %.64s is installed. Device Manager shows its state."),d->name);
        else snprintf(body,sizeof(body),"%s",_("The driver for this device is installed. Device Manager shows its state."));
        a->host.notify(a->host.ctx,_("Device installed"),body,"computer","device.added","devices","Device Manager"); /* l10n-ignore: notification identity */
    }
    message(a,a->pack_reason);
}
/* fx-ndis round 32: a removal names the package exactly when the host can
 * (struct ndp_removal_v2): a network component by its package, a bus
 * devnode by its row, any other by the package of that kind. */
static int remove_call(struct cp_app *a,char reason[160])
{
    if(a->host.pack_remove_exact)
        return a->host.pack_remove_exact(a->host.ctx,&a->pack_device,a->pack_remove_child,
                                         a->pack_remove_package[0]?a->pack_remove_package:NULL,
                                         a->pack_remove_row?&a->pack_child:NULL,reason);
    return a->host.pack_remove(a->host.ctx,&a->pack_device,a->pack_remove_child,reason);
}
/* fx-ndis round 14 (lead decision 2): the installation runs on a worker
 * behind a progress dialog. A device co-installer may show its own dialog
 * and wait for the user, as in Windows; SetupAPI has no deadline, so the
 * only way to end a co-installer that never returns is this Cancel, which
 * ends the helper and leaves the system unchanged. */
static void install_work(void *arg)
{
    struct cp_app *a=arg;
    /* Round 14 (lead decision 5): a removal runs the installed package's
     * co-installers for DIF_REMOVE the same way. */
    /* Round 32: 2, a component's reconfiguration by its notify object. */
    a->pack_result=a->pack_removing==2?a->host.pack_configure(a->host.ctx,a->pack_configure_package,a->pack_configure_verb,
                                                              a->pack_configure_target[0]?a->pack_configure_target:NULL,a->pack_job_reason):
                   a->pack_removing?remove_call(a,a->pack_job_reason):
                                    a->host.pack_install(a->host.ctx,a->pack,install_root(a),a->pack_job_reason);
}
static void install_progress(struct cp_app *a)
{
    if(a->pack_removing==2) {
        du_progress(a->ui,CP_PACK_PROGRESS,_("Network component"),a->pack_cancelled?
            _("Cancelling. The component's setup is being stopped; no change will be made."):
            _("The component's own setup is running and may show its settings in its own window.\n\nChoose Cancel to stop it; no change will be made."),0,0);
        return;
    }
    if(a->pack_removing) {
        du_progress(a->ui,CP_PACK_PROGRESS,_("Remove driver package"),a->pack_cancelled?
            _("Cancelling the removal. The device co-installer is being stopped; no change will be made."):
            _("Removing the driver. A device co-installer may ask questions in its own window.\n\nChoose Cancel to stop the removal; no change will be made."),0,0);
        return;
    }
    du_progress(a->ui,CP_PACK_PROGRESS,_("Install driver from pack"),a->pack_cancelled?
        _("Cancelling the installation. The device co-installer is being stopped; no change will be made."):
        _("Installing the driver. A device co-installer may ask questions in its own window.\n\nChoose Cancel to stop the installation; no change will be made."),0,0);
}
static int install_start(struct cp_app *a,int removing)
{
    if(!a->host.pack_cancel) return -ENOSYS;
    a->pack_removing=removing;
    a->pack_cancelled=0;a->pack_result=0;a->pack_job_reason[0]=0;
    a->host.pack_cancel(a->host.ctx,0);
    if(cp_job_start(&a->pack_job,install_work,a,a->host.job_notify,a->host.ctx)) return -EAGAIN;
    a->pack_busy=1;cp_pack_buttons(a);install_progress(a);
    return 0;
}
void cp_pack_poll(struct cp_app *a)
{
    if(!a->pack_busy || !cp_job_ready(&a->pack_job)) return;
    cp_job_finish(&a->pack_job);
    a->pack_busy=0;
    memcpy(a->pack_reason,a->pack_job_reason,sizeof(a->pack_reason));a->pack_reason[sizeof(a->pack_reason)-1]=0;
    if(du_dialog_id(a->ui)==CP_PACK_PROGRESS) du_dialog_close(a->ui);
    cp_pack_buttons(a);
    if(a->pack_removing) message(a,a->pack_reason);
    else installed(a,a->pack_result);
    a->pack_removing=0;
    if(a->close_pending) (void)cp_close(a);
}
/* ---- fx-ndis round 31 (lead decision 3): network components ---- */
int cp_netc_available(const struct cp_app *a)
{ return a->host.pack_scan && a->host.pack_component_models && a->host.pack_preview_component && a->host.pack_install && !a->pack_busy; }
static void netc_message(struct cp_app *a,const char *text)
{ du_message(a->ui,CP_NETC_PREVIEW,_("Select Network Component"),text,DU_DLG_ICON_INFO,NULL,0,0,0);a->netc_index=a->netc_count; }
void cp_netc_add(struct cp_app *a)
{
    if(!cp_netc_available(a)) return;
    /* Windows 98's "Select Network Component Type": Client, Adapter,
     * Protocol, Service (round 32: clients install like protocols). */
    const char *const buttons[]={_("Client"),_("Adapter"),_("Protocol"),_("Service"),_("Cancel")};
    du_message(a->ui,CP_NETC_TYPE,_("Select Network Component Type"),
               _("Click the type of network component you want to install:\n\nClient: a network client.\n"
                 "Adapter: a virtual network adapter of an intermediate driver.\n"
                 "Protocol: a network protocol, such as an intermediate driver's protocol.\nService: a network service."),
               DU_DLG_ICON_QUESTION,buttons,5,2,4);
}
static void netc_preview(struct cp_app *a)
{
    if(a->netc_index>=a->netc_count) { netc_message(a,_("No more network components of this type in this location."));return; }
    if(!a->pack) a->pack=calloc(1,sizeof(*a->pack));
    if(!a->pack) { netc_message(a,_("Not enough memory to preview the package."));return; }
    const struct cp_netc_model *n=&a->netc_models[a->netc_index];
    int r=a->host.pack_preview_component(a->host.ctx,a->pack,a->pack_root,a->pack_names[n->inf],n->model.id,a->pack_reason);
    a->pack_valid=!r;a->pack_component=1;
    char body[DU_DIALOG_TEXT];size_t at=0;
    if(r) snprintf(body,sizeof(body),_("INF: %s\nComponent: %s\n\nCannot install: %s"),a->pack_names[n->inf],n->model.id,a->pack_reason);
    else {
        struct ndp_manifest *m=&a->pack->manifest;char name[384],provider[384];
        ciuki_ansi_label_utf8(m->name,sizeof(m->name),name,sizeof(name));
        ciuki_ansi_label_utf8(m->provider,sizeof(m->provider),provider,sizeof(provider));
        int k=snprintf(body,sizeof(body),_("Component: %s\nProvider: %s\nVersion: %s\nComponent ID: %s\nService: %s\nFiles:\n"),
                       name,provider,m->driver_version,m->hardware_id,m->service);
        at=k>0 && (size_t)k<sizeof(body)?(size_t)k:sizeof(body)-1;
        for(unsigned i=0;i<m->file_count && at<sizeof(body)-1;i++) {
            k=snprintf(body+at,sizeof(body)-at,"%s%s",i?", ":"",m->files[i].name);
            if(k<0 || (size_t)k>=sizeof(body)-at) { at=sizeof(body)-1;break; }
            at+=(size_t)k;
        }
        if(ndp_notify_helper(m)>=0 && at<sizeof(body)-1)
            snprintf(body+at,sizeof(body)-at,"%s",_("\nIts notify object runs during the installation and may ask questions in its own window."));
    }
    const char *const valid[]={_("Install"),_("Next"),_("Cancel")};
    const char *const rejected[]={_("Next"),_("Cancel")};
    du_message(a->ui,CP_NETC_PREVIEW,_("Select Network Component"),body,DU_DLG_ICON_INFO,r?rejected:valid,r?2:3,0,r?1:2);
}
/* The folder's INF models of the selected class (bounded: 32 INFs, as the
 * Device Manager scan, and 64 models). */
static void netc_scan(struct cp_app *a)
{
    a->pack_count=a->host.pack_scan(a->host.ctx,a->pack_root,a->pack_names,32);
    free(a->netc_models);a->netc_models=calloc(64,sizeof(*a->netc_models));a->netc_count=a->netc_index=0;
    if(!a->netc_models) { netc_message(a,_("Not enough memory to preview the package."));return; }
    if(a->pack_count<=0) { netc_message(a,_("No readable INF packages found, or the folder exceeds the bounded scan limit."));return; }
    struct dp_model found[16];char why[160];
    for(int i=0;i<a->pack_count && a->netc_count<64;i++) {
        int n=a->host.pack_component_models(a->host.ctx,a->pack_root,a->pack_names[i],a->netc_class,found,16,why);
        for(int k=0;k<n && a->netc_count<64;k++) { a->netc_models[a->netc_count].inf=(unsigned)i;a->netc_models[a->netc_count].model=found[k];a->netc_count++; }
    }
    if(!a->netc_count) { netc_message(a,_("This location has no network component of the selected type."));return; }
    netc_preview(a);
}
/* fx-ndis round 32 (agent I): a choice among any number of entries
 * (netc_choice.h), from a->netc_page. */
typedef void (*netc_label_fn)(struct cp_app *,unsigned,char *,size_t);
static void netc_choose(struct cp_app *a,int id,const char *title,const char *prompt,unsigned total,netc_label_fn label)
{
    const char *buttons[4];char labels[3][160];
    if(a->netc_page>=total) a->netc_page=0;
    const unsigned more=netc_more(total),shown=netc_shown(total);
    for(unsigned i=0;i<shown;i++) { label(a,netc_entry(a->netc_page,i,total),labels[i],sizeof(labels[i]));buttons[i]=labels[i]; }
    if(more) buttons[shown]=_("More...");
    buttons[shown+more]=_("Cancel");
    du_message(a->ui,id,title,prompt,DU_DLG_ICON_QUESTION,buttons,shown+more+1,0,(int)(shown+more));
}
static int netc_chosen(struct cp_app *a,int button,unsigned total) { return netc_pick(&a->netc_page,button,total); }
static void component_label(struct cp_app *a,unsigned i,char *out,size_t cap)
{
    char name[384];ciuki_ansi_label_utf8(a->netc_installed[i].name,sizeof(a->netc_installed[i].name),name,sizeof(name));
    snprintf(out,cap,"%.60s",name);
}
static void remove_choice(struct cp_app *a)
{
    netc_choose(a,CP_NETC_REMOVE,_("Remove Network Component"),_("Select the network component to remove:"),a->netc_installed_count,
                component_label);
}
void cp_netc_remove(struct cp_app *a)
{
    if(!a->host.pack_components || !a->host.pack_remove || a->pack_busy) return;
    int n=a->host.pack_components(a->host.ctx,a->netc_installed,CP_COMPONENTS);
    a->netc_installed_count=n>0?(unsigned)n:0;
    if(!a->netc_installed_count) {
        du_message(a->ui,CP_NETC_REMOVE,_("Remove Network Component"),_("No network protocol or virtual adapter is installed from a driver pack."),
                   DU_DLG_ICON_INFO,NULL,0,0,0);
        return;
    }
    /* One button per installed component, paged (round 32, agent I), then Cancel. */
    a->netc_page=0;remove_choice(a);
}
/* fx-ndis round 32: the Network panel's Properties of an installed
 * component, shown by its notify object's INetCfgComponentPropertyUi
 * pages (Microsoft "Creating Property Pages for the Component"); a
 * component without a notify object has none (Windows disables Properties). */
static void configure_start(struct cp_app *a,const char *package,unsigned verb,const char *target)
{
    snprintf(a->pack_configure_package,sizeof(a->pack_configure_package),"%s",package);
    snprintf(a->pack_configure_target,sizeof(a->pack_configure_target),"%s",target?target:"");
    a->pack_configure_verb=verb;a->pack_reason[0]=0;a->pack_component=1;
    if(!install_start(a,2)) return;
    a->pack_removing=0;
    (void)a->host.pack_configure(a->host.ctx,a->pack_configure_package,verb,target,a->pack_reason);message(a,a->pack_reason);
}
static void properties_choice(struct cp_app *a)
{
    netc_choose(a,CP_NETC_PROPERTIES,_("Network Component Properties"),_("Select the network component whose properties you want to set:"),
                a->netc_installed_count,component_label);
}
void cp_netc_properties(struct cp_app *a)
{
    if(!a->host.pack_components || !a->host.pack_configure || a->pack_busy) return;
    int n=a->host.pack_components(a->host.ctx,a->netc_installed,CP_COMPONENTS);
    unsigned count=0;
    for(int i=0;i<n;i++) if(a->netc_installed[i].notify && a->netc_installed[i].kind==NDP_KIND_PROTOCOL) a->netc_installed[count++]=a->netc_installed[i];
    a->netc_installed_count=count;
    if(!count) {
        du_message(a->ui,CP_NETC_PROPERTIES,_("Network Component Properties"),
                   _("No installed network component from a driver pack has properties to set."),DU_DLG_ICON_INFO,NULL,0,0,0);
        return;
    }
    a->netc_page=0;properties_choice(a);
}
/* Round 32 (agent I): the bindings of component netc_property, one entry
 * per installed adapter ("<component> -> <adapter>", as Windows 98's
 * Network list names a binding), then "All adapters" (no LAN connection
 * context). */
static void binding_label(struct cp_app *a,unsigned i,char *out,size_t cap)
{
    if(i>=a->netc_adapter_count) { snprintf(out,cap,"%s",_("All adapters"));return; }
    char protocol[384],adapter[384];
    ciuki_ansi_label_utf8(a->netc_installed[a->netc_property].name,sizeof(a->netc_installed[a->netc_property].name),protocol,sizeof(protocol));
    ciuki_ansi_label_utf8(a->netc_adapters[i].name,sizeof(a->netc_adapters[i].name),adapter,sizeof(adapter));
    snprintf(out,cap,"%.40s -> %.40s",protocol,adapter);
}
static void binding_choice(struct cp_app *a)
{
    netc_choose(a,CP_NETC_BINDING,_("Network Component Properties"),_("Select the binding whose properties you want to set:"),
                a->netc_adapter_count+1,binding_label);
}
/* Every installed adapter (the list is as long as the store says, bounded
 * only by memory, as the rest of the panel's lists): 0, or -errno. */
static int binding_adapters(struct cp_app *a)
{
    free(a->netc_adapters);a->netc_adapters=NULL;a->netc_adapter_count=0;
    int n=a->host.pack_adapters?a->host.pack_adapters(a->host.ctx,NULL,0):0;
    if(n<=0) return n;
    struct cp_netc_adapter *list=calloc((size_t)n,sizeof(*list));
    if(!list) return -ENOMEM;
    int got=a->host.pack_adapters(a->host.ctx,list,(unsigned)n);
    if(got<0) { free(list);return got; }
    a->netc_adapters=list;a->netc_adapter_count=(unsigned)(got<n?got:n);
    return 0;
}
static int netc_event(struct cp_app *a,const struct du_event *e)
{
    if(e->type!=DU_EV_DIALOG) return 1;
    if(e->id==CP_NETC_TYPE) {
        static const char *const classes[]={"NetClient","Net","NetTrans","NetService"}; /* l10n-ignore: INF class names */
        if(e->index<0 || e->index>3) return 1;
        a->netc_class=classes[e->index];
        du_input_box(a->ui,CP_NETC_DISK,_("Install From Disk"),_("Copy manufacturer's files from:"),a->pack_root[0]?a->pack_root:"/media");
    } else if(e->id==CP_NETC_DISK && !e->index && e->text) {
        if(strlen(e->text)>=sizeof(a->pack_root)) { netc_message(a,_("The location is too long."));return 1; }
        strcpy(a->pack_root,e->text);a->pack_disk[0]=0;a->pack_media_cancelled=0;netc_scan(a);
    } else if(e->id==CP_NETC_PREVIEW && a->netc_index<a->netc_count) {
        if(a->pack_valid && !e->index) {
            a->pack_reason[0]=0;a->pack_component=1;
            if(!install_start(a,0)) return 1;
            installed(a,a->host.pack_install(a->host.ctx,a->pack,install_root(a),a->pack_reason));
        } else if((a->pack_valid && e->index==1) || (!a->pack_valid && !e->index)) { a->netc_index++;netc_preview(a); }
    } else if(e->id==CP_NETC_REMOVE && a->netc_installed_count) {
        /* Round 32 (agent I): the entry the paged choice names. */
        const int k=netc_chosen(a,e->index,a->netc_installed_count);
        if(k==-2) { remove_choice(a);return 1; }
        if(k<0) return 1;
        a->netc_remove=(unsigned)k;
        const char *const buttons[]={_("Remove"),_("Cancel")};
        du_message(a->ui,CP_NETC_CONFIRM,_("Remove Network Component"),
                   _("Remove this network component? Its driver is unbound from the network adapters and unloaded."),
                   DU_DLG_ICON_WARNING,buttons,2,1,1);
    } else if(e->id==CP_NETC_PROPERTIES && a->netc_installed_count) {
        /* Round 32: a protocol's Properties for one of its bindings, as
         * Windows 98's Network panel lists "<protocol> -> <adapter>" and
         * Windows 2000/XP open it from the adapter's LAN connection (the
         * notify object's SetContext receives that connection,
         * INetLanConnectionUiInfo); or for none (the component's own).
         * Agent I: every component and every adapter, paged. */
        const int k=netc_chosen(a,e->index,a->netc_installed_count);
        if(k==-2) { properties_choice(a);return 1; }
        if(k<0) return 1;
        a->netc_property=(unsigned)k;
        int r=a->netc_installed[k].kind==NDP_KIND_PROTOCOL?binding_adapters(a):0;
        if(r) { netc_message(a,_("Not enough memory to list the network adapters."));return 1; }
        if(!a->netc_adapter_count) { configure_start(a,a->netc_installed[k].package,DP_CONFIGURE_PROPERTIES,NULL);return 1; }
        a->netc_page=0;binding_choice(a);
    } else if(e->id==CP_NETC_BINDING && a->netc_property<a->netc_installed_count) {
        const int k=netc_chosen(a,e->index,a->netc_adapter_count+1);
        if(k==-2) { binding_choice(a);return 1; }
        if(k<0) return 1;
        configure_start(a,a->netc_installed[a->netc_property].package,DP_CONFIGURE_PROPERTIES,
                        (unsigned)k<a->netc_adapter_count?a->netc_adapters[k].guid:NULL);
    } else if(e->id==CP_NETC_CONFIRM && !e->index && a->netc_remove<a->netc_installed_count) {
        memset(&a->pack_device,0,sizeof(a->pack_device));
        a->pack_remove_child=(int)a->netc_installed[a->netc_remove].kind;a->pack_component=1;a->pack_reason[0]=0;
        /* Round 32: that component's package, even beside others of its kind. */
        snprintf(a->pack_remove_package,sizeof(a->pack_remove_package),"%s",a->netc_installed[a->netc_remove].package);
        a->pack_remove_row=0;
        if(!install_start(a,1)) return 1;
        (void)remove_call(a,a->pack_reason);message(a,a->pack_reason);
    }
    return 1;
}
int cp_pack_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id>=CP_NETC_TYPE && e->id<=CP_NETC_LAST && !a->pack_busy) return netc_event(a,e);
    if(e->id<CP_PACK_INSTALL || e->id>CP_NETC_LAST) return 0;
    if(a->pack_busy) {
        /* Only the progress dialog's Cancel (or Esc) acts while it runs. */
        if(e->id==CP_PACK_PROGRESS && e->type==DU_EV_DIALOG && !a->pack_cancelled) {
            a->pack_cancelled=1;a->host.pack_cancel(a->host.ctx,1);
        }
        if(a->pack_busy && du_dialog_id(a->ui)!=CP_PACK_PROGRESS) install_progress(a);
        return 1;
    }
    if(e->id==CP_PACK_DETAILS && e->type==DU_EV_ACTIVATE) {
        const struct ciuki_device_record *d=selected(a);if(!d || !a->host.pack_details) return 1;
        if(!a->pack) a->pack=calloc(1,sizeof(*a->pack));
        struct ndp_device device=identity(d);
        if(!a->pack || a->host.pack_details(a->host.ctx,&device,&a->pack->manifest)) { message(a,_("No installed driver package is available."));return 1; }
        a->pack_deleted_by[0]=0;
        if(a->host.pack_service_deleted && a->host.pack_service_deleted(a->host.ctx,&device,a->pack_deleted_by)!=1) a->pack_deleted_by[0]=0;
        a->pack_valid=1;a->pack_show_installed=1;a->pack_file_page=0;files(a);return 1;
    }
    /* fx-ndis round 32: Remove on a virtual adapter row. Windows refuses it
     * for a component its INF marks NCF_NOT_USER_REMOVABLE ("Component
     * cannot be removed by the user (for example, through Control Panel or
     * Device Manager)", Microsoft "INF DDInstall Section in a Network INF
     * File"); otherwise the network class installer removes it and its
     * intermediate driver's notify object is told (ncx_run_component_removal). */
    if(e->id==CP_PACK_REMOVE && e->type==DU_EV_ACTIVATE && a->selected_virtual && (unsigned)a->selected_virtual<=a->virtual_count) {
        const struct cp_virtual_adapter *v=&a->virtual_adapters[a->selected_virtual-1];
        if(v->characteristics&NDP_NCF_NOT_USER_REMOVABLE)
            message(a,_("This virtual adapter cannot be removed here: its driver marks it as not removable by the user. "
                        "Remove it with its intermediate driver's properties in the Network control panel."));
        else if(!v->notify || !a->host.pack_configure) message(a,_("This virtual adapter's intermediate driver has no notify object to remove it."));
        else {
            const char *const buttons[]={_("Remove"),_("Cancel")};
            du_message(a->ui,CP_PACK_CONFIRM_REMOVE,_("Remove driver package"),
                       _("Remove this virtual adapter? Its intermediate driver's notify object removes it."),
                       DU_DLG_ICON_WARNING,buttons,2,1,1);
        }
        return 1;
    }
    if(e->id==CP_PACK_CONFIRM_REMOVE && e->type==DU_EV_DIALOG && !e->index && a->selected_virtual && (unsigned)a->selected_virtual<=a->virtual_count) {
        const struct cp_virtual_adapter *v=&a->virtual_adapters[a->selected_virtual-1];
        configure_start(a,v->package,DP_CONFIGURE_DEINSTALL,v->guid);
        return 1;
    }
    if((e->id==CP_PACK_INSTALL || e->id==CP_PACK_REMOVE) && e->type==DU_EV_ACTIVATE) {
        const struct ciuki_device_record *d=selected(a); if(!d || d->state==CIUKI_DEVICE_QUARANTINED) return 1;
        a->pack_device=identity(d);a->pack_for_child=0;a->pack_remove_child=0;a->pack_component=0;
        a->pack_remove_package[0]=0;a->pack_remove_row=0;
        const struct ciuki_bus_child *child=a->selected_child?cp_bus_child(a,(unsigned)a->selected_child-1,NULL):NULL;
        if(child && e->id==CP_PACK_INSTALL) {
            if(!a->host.pack_preview_child) { message(a,_("Driver installation for this device is unavailable."));return 1; }
            a->pack_child=*child;a->pack_for_child=1;
        } else if(child) {
            /* Round 28: the child's own package (the bus package stays). */
            if(!(child->flags&CIUKI_BUS_CHILD_DRIVER)) { message(a,_("No driver is installed for this device."));return 1; }
            /* Round 32: a devnode a bus package drives: that package, named
             * by the row's IDs (the function's bus package stays). */
            if(child->flags&CIUKI_BUS_CHILD_BUS) { a->pack_child=*child;a->pack_remove_row=1; }
            else a->pack_remove_child=1;
        }
        if(e->id==CP_PACK_INSTALL && a->host.pack_scan && a->host.pack_preview && a->host.pack_install) {
            a->pack_show_installed=0;
            du_input_box(a->ui,CP_PACK_LOCATION,_("Install driver from pack"),_("Pack folder or mounted CD location:"),a->pack_root[0]?a->pack_root:"/media");
        } else if(e->id==CP_PACK_REMOVE && a->host.pack_remove) {
            const char *const buttons[]={_("Remove"),_("Cancel")};
            du_message(a->ui,CP_PACK_CONFIRM_REMOVE,_("Remove driver package"),a->pack_remove_row?
                _("Remove this bus device's driver? The devices it found are removed with it; the parent bus driver keeps running."):
                a->pack_remove_child?
                _("Remove this device's driver? The device is stopped first; the bus driver keeps running and the device stays listed without a driver."):
                _("Remove this adapter's imported package? The native driver remains the default."),DU_DLG_ICON_WARNING,buttons,2,1,1);
        }
    } else if(e->id==CP_PACK_LOCATION && e->type==DU_EV_DIALOG && !e->index && e->text) {
        if(strlen(e->text)>=sizeof(a->pack_root)) { message(a,_("The location is too long.")); return 1; }
        strcpy(a->pack_root,e->text); a->pack_index=0;media_reset(a);
        a->pack_count=a->host.pack_scan(a->host.ctx,a->pack_root,a->pack_names,32);
        if(a->pack_count<=0) message(a,_("No readable INF packages found, or the folder exceeds the bounded scan limit."));
        else if(a->pack_show_installed) { a->pack_show_installed=0; a->pack_valid=0; }
        else preview(a);
    } else if(e->id==CP_PACK_PREVIEW && e->type==DU_EV_DIALOG) {
        if(a->pack_valid && !e->index) {
            a->pack_reason[0]=0;
            if(!install_start(a,0)) return 1;
            installed(a,a->host.pack_install(a->host.ctx,a->pack,install_root(a),a->pack_reason));
        } else if(a->pack_valid && e->index==1) { a->pack_file_page=0; files(a); }
        else if((a->pack_valid && e->index==2) || (!a->pack_valid && !e->index && a->pack_index<a->pack_count)) { a->pack_index++;media_reset(a);preview(a); }
    } else if(e->id==CP_PACK_DISK && e->type==DU_EV_DIALOG) {
        /* OK with a location: read the missing files there; Cancel (or an
         * empty or oversized location): the NT install, as Windows 98's
         * Cancel ends its copy of the Windows 98 files. */
        if(!e->index && e->text && e->text[0] && strlen(e->text)<sizeof(a->pack_disk)) strcpy(a->pack_disk,e->text);
        else a->pack_media_cancelled=1;
        preview(a);
    } else if(e->id==CP_PACK_FILES && e->type==DU_EV_DIALOG && a->pack_valid) {
        if(!e->index && (a->pack_file_page+1)*12<a->pack->manifest.file_count) { a->pack_file_page++; files(a); }
        else if(a->pack_show_installed) { a->pack_show_installed=0;a->pack_valid=0; }
        else preview(a);
    } else if(e->id==CP_PACK_CONFIRM_REMOVE && e->type==DU_EV_DIALOG && !e->index) {
        a->pack_reason[0]=0;
        if(!install_start(a,1)) return 1;
        (void)remove_call(a,a->pack_reason); message(a,a->pack_reason);
    }
    return 1;
}
