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
        return (d->class_id==CIUKI_DEVICE_NETWORK || d->class_id==CIUKI_DEVICE_SYSTEM) &&
            (d->bus_type==CIUKI_BUS_PCI || d->bus==NDP_DEVICE_NONPCI) &&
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
static void root_models_open(struct cp_app *a);
static void preview(struct cp_app *a)
{
    if(a->pack_index>=a->pack_count) { message(a,_("No more INF packages in this location. Select another folder or CD.")); return; }
    if(!a->pack) a->pack=calloc(1,sizeof(*a->pack));
    if(!a->pack) { message(a,_("Not enough memory to preview the package.")); return; }
    /* Round 27: a bus driver's child takes the Net INF that matches its own IDs. */
    int r=a->pack_for_root?
        a->host.pack_preview_root(a->host.ctx,a->pack,a->pack_root,a->pack_names[a->pack_index],&a->pack_root_models[a->pack_root_selected],
                                 a->pack_disk[0]?a->pack_disk:NULL,a->pack_media_cancelled?DP_MEDIA_CANCELLED:0,a->pack_reason):
        a->pack_for_child?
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
        snprintf(body+at,sizeof(body)-at,"%s",a->pack_for_root?
                 _("\nAfter installation, check the adapter's Resources settings against its jumpers or setup utility."):
                 ndp_device_nonpci(&a->pack_device)?_("\nDevice Manager shows the adapter's state after installation."):
                 _("\nNative driver remains the default."));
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
    if(!r && a->pack_for_root) cp_legacy_installed(a);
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
/* fx-ndis round 33 (agent A, lead decision 7): Windows' restart prompt
 * (shell32 RestartDialog, "System Settings Change", Yes/No; Windows 98 SE
 * shell32.dll strings 4272 and 4274) after a network component change that
 * completes after a restart (an image of its driver still held by device
 * objects: NETCFG_S_REBOOT). Yes restarts as ExitWindowsEx(EWX_REBOOT)
 * does (the shell asks the programs first); No keeps the change pending. */
void cp_restart_prompt(struct cp_app *a)
{
    const char *const buttons[]={_("Yes"),_("No")};
    du_message(a->ui,CP_PACK_RESTART,_("System Settings Change"),
               _("You must restart your computer before the new settings will take effect.\n\nDo you want to restart your computer now?"),
               DU_DLG_ICON_QUESTION,buttons,2,0,1);
}
static void restart_owed(struct cp_app *a)
{ if(a->host.pack_restart && a->host.pack_restart(a->host.ctx)==1) cp_restart_prompt(a); }
static void havedisk_start(struct cp_app *a,const char *cls);
void cp_pack_poll(struct cp_app *a)
{
    /* fx-ndis round 33 (agent D): a notify object's SelectAndInstall asks
     * for Have Disk while the installation runs. */
    char cls[16];
    if(a->pack_busy && !a->netc_havedisk && a->host.pack_havedisk_pending && a->host.pack_havedisk_pending(a->host.ctx,cls)==1)
        havedisk_start(a,cls);
    if(!a->pack_busy || !cp_job_ready(&a->pack_job)) return;
    cp_job_finish(&a->pack_job);
    a->pack_busy=0;
    memcpy(a->pack_reason,a->pack_job_reason,sizeof(a->pack_reason));a->pack_reason[sizeof(a->pack_reason)-1]=0;
    if(du_dialog_id(a->ui)==CP_PACK_PROGRESS) du_dialog_close(a->ui);
    cp_pack_buttons(a);
    if(a->pack_removing) message(a,a->pack_reason);
    else installed(a,a->pack_result);
    restart_owed(a);                                                       /* round 33 */
    a->pack_removing=0;
    if(a->close_pending) (void)cp_close(a);
}
/* ---- fx-ndis round 31 (lead decision 3): network components ---- */
int cp_netc_available(const struct cp_app *a)
{ return a->host.pack_scan && a->host.pack_component_models && a->host.pack_preview_component && a->host.pack_install && !a->pack_busy; }
static void netc_message(struct cp_app *a,const char *text)
{ du_message(a->ui,CP_NETC_PREVIEW,_("Select Network Component"),text,DU_DLG_ICON_INFO,NULL,0,0,0);a->netc_index=a->netc_count; }
/* ---- fx-ndis round 33 (agent D, lead decision 5): list boxes ----
 * Every choice of the panel is a list box in a dialog with OK (or the
 * action's name) and Cancel, as Windows 98's network dialogs are
 * (netc_choice.h); the list holds every entry. label(a, i, out, cap) names
 * entry i; describe, when set, gives the text shown below the list for the
 * selected entry (Windows 98's "Description" box of the component type). */
typedef void (*netc_label_fn)(struct cp_app *,unsigned,char *,size_t);
typedef const char *(*netc_describe_fn)(unsigned);
static netc_describe_fn netc_describe;
#define NETC_LIST_W 440
#define NETC_LIST_H 288
static void netc_list_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct cp_app *a=ctx;
    if(e->id!=CP_NETC_LIST || (e->type!=DU_EV_SELECT && e->type!=DU_EV_OPEN)) return;
    a->netc_list_choice=netc_select(a->netc_list_choice,e->index,a->netc_list_count);
    for(unsigned i=0;i<a->netc_list_count;i++) a->netc_list_items[i].selected=(uint8_t)((int)i==a->netc_list_choice);
    if(netc_describe && u->dialog.count>5 && a->netc_list_choice>=0) du_set_text(&u->dialog.items[5],netc_describe((unsigned)a->netc_list_choice));
    /* A double click is OK (its first button), as in a Windows list box dialog. */
    if(e->type==DU_EV_OPEN && a->netc_list_choice>=0 && u->dialog.count) du_post(u,DU_EV_ACTIVATE,u->dialog.items[0].id,0);
}
static void netc_list(struct cp_app *a,int id,const char *title,const char *prompt,const char *column,const char *ok,
                      unsigned total,netc_label_fn label,netc_describe_fn describe)
{
    free(a->netc_list_items);free(a->netc_list_text);
    a->netc_list_items=calloc(total?total:1,sizeof(*a->netc_list_items));
    a->netc_list_text=calloc(total?total:1,sizeof(*a->netc_list_text));
    a->netc_list_count=0;a->netc_list_choice=-1;
    if(!a->netc_list_items || !a->netc_list_text) { netc_message(a,_("Not enough memory to list the network components."));return; }
    for(unsigned i=0;i<total;i++) {
        label(a,i,a->netc_list_text[i],sizeof(a->netc_list_text[i]));
        a->netc_list_items[i]=(struct du_item){.text={a->netc_list_text[i]}};
    }
    a->netc_list_count=total;a->netc_list_choice=total?0:-1;
    if(total) a->netc_list_items[0].selected=1;
    const char *buttons[]={ok,_("Cancel")};
    if(du_form_dialog(a->ui,id,title,prompt,NETC_LIST_W,NETC_LIST_H,buttons,2,1)==DU_DIALOG_REFUSED) return;
    netc_describe=describe;
    a->ui->dialog.changed=netc_list_changed;a->ui->dialog.sheet_ctx=a;
    struct du_widget *w=du_property_control(a->ui,4,DU_LISTVIEW,CP_NETC_LIST,(struct du_rect){16,36,NETC_LIST_W-32,describe?136:180},"");
    if(!w) return;
    w->items=a->netc_list_items;w->count=total;w->active=0;
    w->view=DU_DETAILS;w->column_count=1;w->inactive_selection=1;
    w->columns[0]=(struct du_column){column,NETC_LIST_W-32-22,0};
    if(describe) du_property_control(a->ui,5,DU_LABEL,CP_NETC_LIST+1000,(struct du_rect){16,180,NETC_LIST_W-32,48},total?describe(0):"");
    a->ui->dialog.focus=4;
}
static void root_model_label(struct cp_app *a,unsigned i,char *out,size_t cap)
{
    const struct dp_root_model *m=&a->pack_root_models[i];char manufacturer[384],model[384];
    ciuki_ansi_label_utf8(m->manufacturer_name,sizeof(m->manufacturer_name),manufacturer,sizeof(manufacturer));
    ciuki_ansi_label_utf8(m->name,sizeof(m->name),model,sizeof(model));
    snprintf(out,cap,"%.70s / %.110s",manufacturer,model);
}
static void root_models_open(struct cp_app *a)
{
    free(a->pack_root_models);a->pack_root_models=NULL;a->pack_root_count=0;
    for(;a->pack_index<a->pack_count;a->pack_index++) {
        int n=a->host.pack_root_models(a->host.ctx,a->pack_root,a->pack_names[a->pack_index],&a->pack_root_models,a->pack_reason);
        if(n<0) {
            char body[DU_DIALOG_TEXT];snprintf(body,sizeof(body),_("INF: %s\n\nCannot install: %s"),a->pack_names[a->pack_index],a->pack_reason);
            const char *buttons[]={_("Next INF"),_("Cancel")};a->pack_valid=0;
            du_message(a->ui,CP_PACK_PREVIEW,_("Install driver from pack"),body,DU_DLG_ICON_INFO,buttons,2,0,1);return;
        }
        if(!n) continue;
        a->pack_root_count=(unsigned)n;
        netc_list(a,CP_PACK_ROOT_MODELS,_("Select Network Adapter"),_("Select the manufacturer and model of your legacy adapter:"),
                  _("Manufacturer / Network adapter"),_("Next >"),(unsigned)n,root_model_label,NULL);
        du_property_control(a->ui,5,DU_BUTTON,CP_PACK_ROOT_NEXT,(struct du_rect){16,224,130,24},_("Next INF"));
        return;
    }
    message(a,_("No network adapter models were found in this location. Choose Have Disk to select another folder."));
}
void cp_pack_add_legacy(struct cp_app *a)
{
    if(a->pack_busy || !a->host.pack_root_models || !a->host.pack_preview_root || !a->host.pack_scan || !a->host.pack_install) return;
    a->pack_for_root=1;a->pack_for_child=0;a->pack_component=0;a->pack_show_installed=0;a->pack_valid=0;
    du_input_box(a->ui,CP_PACK_LOCATION,_("Install From Disk"),_("Folder or mounted CD containing the adapter's INF:"),
                 a->pack_root[0]?a->pack_root:"/media");
}
static int netc_chosen(const struct cp_app *a,int button) { return netc_pick(button,a->netc_list_choice,a->netc_list_count); }
/* Windows 98's "Select Network Component Type": Client, Adapter, Protocol,
 * Service, each with its description (round 32: clients install like
 * protocols). */
static const char *const netc_classes[]={"NetClient","Net","NetTrans","NetService"}; /* l10n-ignore: INF class names */
static void type_label(struct cp_app *a,unsigned i,char *out,size_t cap)
{
    (void)a;const char *names[]={_("Client"),_("Adapter"),_("Protocol"),_("Service")};
    snprintf(out,cap,"%s",i<4?names[i]:"");
}
static const char *type_description(unsigned i)
{
    switch(i) {
    case 0: return _("A network client lets you connect to computers and use their files and printers.");
    case 1: return _("A network adapter connects your computer to a network; here, a virtual adapter of an intermediate driver.");
    case 2: return _("A protocol is the 'language' a computer uses. Computers must use the same protocol to communicate.");
    default: return _("A network service lets you share your files, printers and other resources with other computers.");
    }
}
void cp_netc_add(struct cp_app *a)
{
    if(!cp_netc_available(a)) return;
    netc_list(a,CP_NETC_TYPE,_("Select Network Component Type"),_("Click the type of network component you want to install:"),
              _("Network component type"),_("Add..."),4,type_label,type_description);
}
/* Windows 98's "Select Network <class>" title for the class. */
static const char *class_title(const char *cls)
{
    if(cls && !strcmp(cls,"NetClient")) return _("Select Network Client");
    if(cls && !strcmp(cls,"Net")) return _("Select Network adapters");
    if(cls && !strcmp(cls,"NetService")) return _("Select Network Service");
    return _("Select Network Protocol");
}
static void model_label(struct cp_app *a,unsigned i,char *out,size_t cap)
{
    const struct dp_model *m=&a->netc_models[i].model;char name[384];
    ciuki_ansi_label_utf8(m->name[0]?m->name:m->id,sizeof(m->name),name,sizeof(name));
    snprintf(out,cap,"%.150s",name);
}
/* The folder's models of the selected class, in a list box. */
static void models_list(struct cp_app *a)
{
    netc_list(a,CP_NETC_MODELS,class_title(a->netc_class),_("Click the network component that you want to install, then click OK."),
              _("Models"),_("OK"),a->netc_count,model_label,NULL);
}
static void netc_preview(struct cp_app *a)
{
    if(a->netc_index>=a->netc_count) { netc_message(a,_("No more network components of this type in this location."));return; }
    if(!a->pack) a->pack=calloc(1,sizeof(*a->pack));
    if(!a->pack) { netc_message(a,_("Not enough memory to preview the package."));return; }
    const struct cp_netc_model *n=&a->netc_models[a->netc_index];
    int r=a->host.pack_preview_component(a->host.ctx,a->pack,a->pack_root,a->pack_names[n->inf],n->model.id,a->pack_reason);
    a->pack_valid=!r;a->pack_component=1;a->pack_for_root=0;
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
    /* Round 33: Back returns to the list of the folder's models. */
    const char *const valid[]={_("Install"),_("Back"),_("Cancel")};
    const char *const rejected[]={_("Back"),_("Cancel")};
    du_message(a->ui,CP_NETC_PREVIEW,class_title(a->netc_class),body,DU_DLG_ICON_INFO,r?rejected:valid,r?2:3,0,r?1:2);
}
/* The folder's INF models of the selected class (bounded: 32 INFs, as the
 * Device Manager scan, and 64 models). */
static int netc_models_read(struct cp_app *a)
{
    a->pack_count=a->host.pack_scan(a->host.ctx,a->pack_root,a->pack_names,32);
    free(a->netc_models);a->netc_models=calloc(64,sizeof(*a->netc_models));a->netc_count=a->netc_index=0;
    if(!a->netc_models) return -ENOMEM;
    if(a->pack_count<=0) return -ENOENT;
    struct dp_model found[16];char why[160];
    for(int i=0;i<a->pack_count && a->netc_count<64;i++) {
        int n=a->host.pack_component_models(a->host.ctx,a->pack_root,a->pack_names[i],a->netc_class,found,16,why);
        for(int k=0;k<n && a->netc_count<64;k++) { a->netc_models[a->netc_count].inf=(unsigned)i;a->netc_models[a->netc_count].model=found[k];a->netc_count++; }
    }
    return a->netc_count?0:-ESRCH;
}
static const char *models_problem(int e)
{
    return e==-ENOMEM?_("Not enough memory to preview the package."):
           e==-ENOENT?_("No readable INF packages found, or the folder exceeds the bounded scan limit."):
                      _("This location has no network component of the selected type.");
}
static void netc_scan(struct cp_app *a)
{
    int e=netc_models_read(a);
    if(e) netc_message(a,models_problem(e));
    else models_list(a);
}
static void component_label(struct cp_app *a,unsigned i,char *out,size_t cap)
{
    char name[384];ciuki_ansi_label_utf8(a->netc_installed[i].name,sizeof(a->netc_installed[i].name),name,sizeof(name));
    snprintf(out,cap,"%.150s",name);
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
    netc_list(a,CP_NETC_REMOVE,_("Remove Network Component"),_("Select the network component to remove:"),
              _("Network components"),_("Remove"),a->netc_installed_count,component_label,NULL);
}
/* fx-ndis round 32: the Network panel's Properties of an installed
 * component, shown by its notify object's INetCfgComponentPropertyUi
 * pages (Microsoft "Creating Property Pages for the Component"); a
 * component without a notify object has none (Windows disables Properties). */
static void configure_start(struct cp_app *a,const char *package,unsigned verb,const char *target)
{
    snprintf(a->pack_configure_package,sizeof(a->pack_configure_package),"%s",package);
    snprintf(a->pack_configure_target,sizeof(a->pack_configure_target),"%s",target?target:"");
    a->pack_configure_verb=verb;a->pack_reason[0]=0;a->pack_component=1;a->pack_for_root=0;
    if(!install_start(a,2)) return;
    a->pack_removing=0;
    (void)a->host.pack_configure(a->host.ctx,a->pack_configure_package,verb,target,a->pack_reason);message(a,a->pack_reason);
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
    netc_list(a,CP_NETC_PROPERTIES,_("Network Component Properties"),_("Select the network component whose properties you want to set:"),
              _("Network components"),_("Properties"),count,component_label,NULL);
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
    snprintf(out,cap,"%.80s -> %.80s",protocol,adapter);
}
static void binding_choice(struct cp_app *a)
{
    netc_list(a,CP_NETC_BINDING,_("Network Component Properties"),_("Select the binding whose properties you want to set:"),
              _("Bindings"),_("OK"),a->netc_adapter_count+1,binding_label,NULL);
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
        const int k=netc_chosen(a,e->index);
        if(k<0 || k>3) return 1;
        a->netc_class=netc_classes[k];
        du_input_box(a->ui,CP_NETC_DISK,_("Install From Disk"),_("Copy manufacturer's files from:"),a->pack_root[0]?a->pack_root:"/media");
    } else if(e->id==CP_NETC_DISK && !e->index && e->text) {
        if(strlen(e->text)>=sizeof(a->pack_root)) { netc_message(a,_("The location is too long."));return 1; }
        strcpy(a->pack_root,e->text);a->pack_disk[0]=0;a->pack_media_cancelled=0;netc_scan(a);
    } else if(e->id==CP_NETC_MODELS) {
        const int k=netc_chosen(a,e->index);
        if(k<0) return 1;
        a->netc_index=(unsigned)k;netc_preview(a);
    } else if(e->id==CP_NETC_PREVIEW && a->netc_index<a->netc_count) {
        if(a->pack_valid && !e->index) {
            a->pack_reason[0]=0;a->pack_component=1;a->pack_for_root=0;
            if(!install_start(a,0)) return 1;
            installed(a,a->host.pack_install(a->host.ctx,a->pack,install_root(a),a->pack_reason));
        } else if((a->pack_valid && e->index==1) || (!a->pack_valid && !e->index)) models_list(a);
    } else if(e->id==CP_NETC_REMOVE && a->netc_installed_count) {
        const int k=netc_chosen(a,e->index);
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
         * INetLanConnectionUiInfo); or for none (the component's own). */
        const int k=netc_chosen(a,e->index);
        if(k<0) return 1;
        a->netc_property=(unsigned)k;
        int r=a->netc_installed[k].kind==NDP_KIND_PROTOCOL?binding_adapters(a):0;
        if(r) { netc_message(a,_("Not enough memory to list the network adapters."));return 1; }
        if(!a->netc_adapter_count) { configure_start(a,a->netc_installed[k].package,DP_CONFIGURE_PROPERTIES,NULL);return 1; }
        binding_choice(a);
    } else if(e->id==CP_NETC_BINDING && a->netc_property<a->netc_installed_count) {
        const int k=netc_chosen(a,e->index);
        if(k<0) return 1;
        configure_start(a,a->netc_installed[a->netc_property].package,DP_CONFIGURE_PROPERTIES,
                        (unsigned)k<a->netc_adapter_count?a->netc_adapters[k].guid:NULL);
    } else if(e->id==CP_NETC_CONFIRM && !e->index && a->netc_remove<a->netc_installed_count) {
        memset(&a->pack_device,0,sizeof(a->pack_device));
        a->pack_remove_child=(int)a->netc_installed[a->netc_remove].kind;a->pack_component=1;a->pack_for_root=0;a->pack_reason[0]=0;
        /* Round 32: that component's package, even beside others of its kind. */
        snprintf(a->pack_remove_package,sizeof(a->pack_remove_package),"%s",a->netc_installed[a->netc_remove].package);
        a->pack_remove_row=0;
        if(!install_start(a,1)) return 1;
        (void)remove_call(a,a->pack_reason);message(a,a->pack_reason);
    }
    return 1;
}
/* ---- fx-ndis round 33 (agent D, lead decision 5): Have Disk inside
 * SelectAndInstall ----
 * The class installer's Select dialog offers Have Disk (Microsoft
 * "SetupDiSelectDevice", DI_SHOWOEM); Windows 98 then asks "Copy
 * manufacturer's files from:" and lists that location's components of the
 * class ("Select Network Protocol" from the disk, Resource Kit chapter 17).
 * The helper's request reaches this window while the installation's
 * progress is shown: the prompt and the list stack on it, and the chosen
 * component's staged package is answered (it is installed with the
 * component that asked, in one transaction); Cancel answers nothing. */
static void havedisk_answer(struct cp_app *a,const struct dp_plan *plan)
{
    a->netc_havedisk=0;
    if(a->host.pack_havedisk_answer) a->host.pack_havedisk_answer(a->host.ctx,plan);
    free(a->netc_havedisk_plan);a->netc_havedisk_plan=NULL;
}
static void havedisk_start(struct cp_app *a,const char *cls)
{
    a->netc_class=NULL;
    for(unsigned i=0;i<4;i++) if(!strcmp(cls,netc_classes[i])) a->netc_class=netc_classes[i];
    if(!a->netc_class) { havedisk_answer(a,NULL);return; }
    a->netc_havedisk=1;
    du_dialog_nest(a->ui);
    du_input_box(a->ui,CP_NETC_HAVEDISK,_("Install From Disk"),_("Copy manufacturer's files from:"),a->pack_root[0]?a->pack_root:"/media");
}
static int havedisk_event(struct cp_app *a,const struct du_event *e)
{
    if(e->type!=DU_EV_DIALOG) return 1;
    if(e->id==CP_NETC_HAVEDISK) {
        if(e->index || !e->text || !e->text[0] || strlen(e->text)>=sizeof(a->pack_root)) { havedisk_answer(a,NULL);return 1; }
        strcpy(a->pack_root,e->text);
        int r=netc_models_read(a);
        du_dialog_nest(a->ui);
        /* Nothing to choose there: the same list, empty, says why. */
        if(r) { a->netc_count=0;netc_list(a,CP_NETC_HAVEMODELS,class_title(a->netc_class),models_problem(r),_("Models"),_("OK"),0,model_label,NULL); }
        else netc_list(a,CP_NETC_HAVEMODELS,class_title(a->netc_class),_("Click the network component that you want to install, then click OK."),
                       _("Models"),_("OK"),a->netc_count,model_label,NULL);
    } else if(e->id==CP_NETC_HAVEMODELS) {
        const int k=netc_chosen(a,e->index);
        if(k<0 || (unsigned)k>=a->netc_count) { havedisk_answer(a,NULL);return 1; }
        free(a->netc_havedisk_plan);a->netc_havedisk_plan=calloc(1,sizeof(*a->netc_havedisk_plan));
        const struct cp_netc_model *n=&a->netc_models[k];char why[160]="";
        int r=a->netc_havedisk_plan?a->host.pack_preview_component(a->host.ctx,a->netc_havedisk_plan,a->pack_root,a->pack_names[n->inf],
                                                                   n->model.id,why):-ENOMEM;
        if(!r && !a->netc_havedisk_plan->root[0]) snprintf(a->netc_havedisk_plan->root,sizeof(a->netc_havedisk_plan->root),"%s",a->pack_root);
        if(r) {
            havedisk_answer(a,NULL);
            char body[DU_DIALOG_TEXT];snprintf(body,sizeof(body),_("Component: %s\n\nCannot install: %s"),n->model.id,why);
            du_dialog_nest(a->ui);du_message(a->ui,CP_NETC_HAVEMODELS,class_title(a->netc_class),body,DU_DLG_ICON_INFO,NULL,0,0,0);
            return 1;
        }
        havedisk_answer(a,a->netc_havedisk_plan);
    }
    return 1;
}
int cp_pack_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id==CP_PACK_ROOT_HAVE_DISK && e->type==DU_EV_ACTIVATE) { cp_pack_add_legacy(a);return 1; }
    if(e->id==CP_PACK_ROOT_NEXT && e->type==DU_EV_ACTIVATE && a->pack_for_root) {
        a->pack_index++;media_reset(a);root_models_open(a);return 1;
    }
    if(e->id==CP_PACK_ROOT_MODELS && e->type==DU_EV_DIALOG) {
        if(!e->index && a->netc_list_choice>=0 && (unsigned)a->netc_list_choice<a->pack_root_count) {
            a->pack_root_selected=(unsigned)a->netc_list_choice;preview(a);
        }
        return 1;
    }
    if(a->pack_busy && a->netc_havedisk && (e->id==CP_NETC_HAVEDISK || e->id==CP_NETC_HAVEMODELS)) return havedisk_event(a,e);
    if(a->pack_busy && e->id==CP_NETC_HAVEMODELS) return 1;   /* the refusal's message closed */
    /* Round 33: System Settings Change Yes; a code-14 device's Restart Computer. */
    if((e->id==CP_PACK_RESTART || e->id==CP_PACK_NEED_RESTART) && e->type==DU_EV_DIALOG) {
        if(!e->index && a->host.restart && a->host.restart(a->host.ctx))
            message(a,_("The computer could not be restarted now. Restart it from the Start menu."));
        return 1;
    }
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
        a->pack_device=identity(d);a->pack_for_root=0;a->pack_for_child=0;a->pack_remove_child=0;a->pack_component=0;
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
                ndp_device_nonpci(&a->pack_device)?
                _("Remove this adapter's driver? The device is stopped and its installed package is removed."):
                _("Remove this adapter's imported package? The native driver remains the default."),DU_DLG_ICON_WARNING,buttons,2,1,1);
        }
    } else if(e->id==CP_PACK_LOCATION && e->type==DU_EV_DIALOG && !e->index && e->text) {
        if(strlen(e->text)>=sizeof(a->pack_root)) { message(a,_("The location is too long.")); return 1; }
        strcpy(a->pack_root,e->text); a->pack_index=0;media_reset(a);
        a->pack_count=a->host.pack_scan(a->host.ctx,a->pack_root,a->pack_names,32);
        if(a->pack_count<=0) message(a,_("No readable INF packages found, or the folder exceeds the bounded scan limit."));
        else if(a->pack_show_installed) { a->pack_show_installed=0; a->pack_valid=0; }
        else if(a->pack_for_root) root_models_open(a);
        else preview(a);
    } else if(e->id==CP_PACK_PREVIEW && e->type==DU_EV_DIALOG) {
        if(a->pack_valid && !e->index) {
            a->pack_reason[0]=0;
            if(!install_start(a,0)) return 1;
            installed(a,a->host.pack_install(a->host.ctx,a->pack,install_root(a),a->pack_reason));
        } else if(a->pack_valid && e->index==1) { a->pack_file_page=0; files(a); }
        else if((a->pack_valid && e->index==2) || (!a->pack_valid && !e->index && a->pack_index<a->pack_count)) { a->pack_index++;media_reset(a);if(a->pack_for_root) root_models_open(a);else preview(a); }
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
