/* fx-ndis round 13 (lead decision 1): Device Manager's part of a device
 * co-installer run. For a package whose INF registers CoInstallers32 DLLs
 * (NDP v7 helpers), SetupAPI calls them at each installation request
 * (Microsoft "Co-installer Operation"); CiukiOS runs them before the SYSTEM
 * transaction commits:
 *
 *   1. RB_NDP_CAPTURE: the REGISTRY broker verifies the staged INF-only
 *      package, opens the capture view and answers its join token;
 *   2. the helper's files (the INF and each co-installer DLL) are copied,
 *      verified against the manifest, into a private folder of the
 *      administrator's temporary directory;
 *   3. ndhelper.exe runs as the administrator with the token (it joins the
 *      view, runs DIF_REGISTER_COINSTALLERS, DIF_INSTALLINTERFACES,
 *      DIF_INSTALLDEVICE, DIF_NEWDEVICEWIZARD_FINISHINSTALL and
 *      DIF_DESTROYPRIVATEDATA in SetupAPI's order and exits);
 *   4. RB_NDP_CAPTURE_END: the broker records the net registry changes;
 *   5. the caller's EXECUTE applies the package with exactly that record.
 *
 * Any failure (refused capture, unreadable or changed file, a helper that
 * fails or crashes, an END refusal) or the user's Cancel aborts the
 * capture: nothing was installed. There is no deadline (round 14, lead
 * decision 2): SetupAPI has none, and a co-installer may wait on its own
 * dialog; the installer UI offers Cancel, which ends the helper. The private folder is removed
 * in every case. SPDX-License-Identifier: GPL-2.0-only */
#include "driver_pack.h"
#include "../../sdk/private/registry_protocol.h"
#include "../../sdk/private/registry_names.h"
#include "../ndhelper/command.h"
#include "../ndhelper/netcfg_list.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "l10n.h"
#define HELPER_PROGRAM "C:\\System\\Win32\\ndhelper.exe"
/* dp_win32_path: driver_pack.c (round 17: shared with DIRID 1's media). */
static void hex(char *out,const uint8_t *bytes,unsigned n)
{ static const char digits[]="0123456789abcdef";for(unsigned i=0;i<n;i++) { out[2*i]=digits[bytes[i]>>4];out[2*i+1]=digits[bytes[i]&15]; }out[2*n]=0; }
static int inf_index(const struct ndp_manifest *m)
{
    for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->files[i].name,m->inf)) return (int)i;
    return -1;
}
/* Extract each file once under its destination name (the INF under its
 * own name): co-installers find themselves and their siblings by the name
 * SetupAPI copied them to. */
static int extract(const struct dp_coinst_ops *o,const struct dp_plan *plan,const char *root,const char *dir,
                   unsigned file,const char *name,unsigned *done,unsigned *count)
{
    for(unsigned k=0;k<*count;k++) if(done[k]==file) return 0;
    int e=o->extract(o->ctx,plan,file,root,dir,name);
    if(!e) done[(*count)++]=file;
    return e;
}
static void cleanup(const struct dp_coinst_ops *o,const struct dp_plan *plan,const char *dir,const unsigned *done,unsigned count)
{
    const struct ndp_manifest *m=&plan->manifest;
    for(unsigned k=0;k<count;k++) {
        char path[DP_PATH];int inf=(int)done[k]==inf_index(m);
        if(snprintf(path,sizeof(path),"%s/%s",dir,inf?m->files[done[k]].name:ndp_destination_name(m,done[k]))<(int)sizeof(path))
            (void)o->remove(o->ctx,path,0);
    }
    /* Round 31: a notify object's component list. */
    char list[DP_PATH];
    if(ndp_notify_helper(m)>=0 && snprintf(list,sizeof(list),"%s/netcfg.lst",dir)<(int)sizeof(list)) (void)o->remove(o->ctx,list,0);
    (void)o->remove(o->ctx,dir,1);
}
/* fx-ndis round 33 (agent D, lead decision 5): a notify object's
 * SelectAndInstall asked for Have Disk (netcfg_list.h): the Control Panel
 * browses and answers with the chosen component, or CANCEL. 0, or -errno
 * (the helper is then ended: nothing changes). */
static int have_disk_serve(const struct dp_coinst_ops *o,const char *dir)
{
    char path[DP_PATH],text[64];size_t got=0;unsigned cls=0;
    if(snprintf(path,sizeof(path),"%s/" NCX_HAVEDISK_REQUEST,dir)>=(int)sizeof(path)) return -ENAMETOOLONG;
    int e=o->read_file(o->ctx,path,text,sizeof(text),&got);
    if(e==-ENOENT) return 0;
    (void)o->remove(o->ctx,path,0);
    static const char *const classes[NCX_CLASSES]={"Net","NetTrans","NetClient","NetService"}; /* l10n-ignore: INF class names */
    if(!e && ncx_havedisk_request_parse(text,got,&cls)) e=-EPROTO;
    char *answer=e?NULL:malloc(NCX_LIST_MAX);
    if(!e && !answer) e=-ENOMEM;
    int n=e?e:o->have_disk(o->ctx,classes[cls],answer,NCX_LIST_MAX);
    size_t bytes=n>0?(size_t)n:0;
    /* Cancel (or nothing chosen): the helper's dialog stays, as Windows' does. */
    if(!e && n<=0) { bytes=ncx_havedisk_answer_begin(answer,NCX_LIST_MAX);bytes=bytes?ncx_havedisk_answer_end(answer,bytes,NCX_LIST_MAX,1):0; }
    if(!e && !bytes) e=-E2BIG;
    if(!e && snprintf(path,sizeof(path),"%s/" NCX_HAVEDISK_ANSWER,dir)>=(int)sizeof(path)) e=-ENAMETOOLONG;
    if(!e) e=o->write_file(o->ctx,path,answer,bytes);
    free(answer);
    return e;
}
/* Start ndhelper.exe, wait for it (the user may Cancel: no deadline, round
 * 14 decision 2) and end the capture. reason set on failure. dir (a notify
 * object's run): its private folder, where Have Disk requests arrive. */
static int run_helper_in(const struct dp_coinst_ops *o,const char *line,int removal,const char *dir,char reason[160])
{
    intptr_t child;uint8_t reply[64];
    int e=o->spawn(o->ctx,line,&child);
    if(e) { snprintf(reason,160,"%s",_("The device co-installer could not be started. No change was made."));return e; }
    int status=0;
    if(dir && o->have_disk && o->wait_step && o->read_file) {
        for(;;) {
            int r=o->wait_step(o->ctx,child,&status);
            if(r==1) { e=0;break; }
            if(r<0) { e=r;break; }
            if((r=have_disk_serve(o,dir))) {
                o->kill(o->ctx,child);(void)o->wait(o->ctx,child,0,&status);
                snprintf(reason,160,"%s",_("The component chosen from the disk could not be offered. No change was made."));
                return r;
            }
        }
    } else e=o->wait(o->ctx,child,1,&status);
    if(e==-ECANCELED) {
        o->kill(o->ctx,child);(void)o->wait(o->ctx,child,0,&status);
        snprintf(reason,160,"%s",removal?_("The removal was cancelled. No change was made."):_("The installation was cancelled. No change was made."));
        return e;
    }
    /* Round 32: ndhelper's status 4, the user closed the component's
     * properties with Cancel (or it has none): nothing to record. */
    if(!e && status==4) { snprintf(reason,160,"%s",_("No change was made."));return -EALREADY; }
    if(!e && status) e=-EIO;
    if(e) { snprintf(reason,160,"%s",_("The device co-installer failed. No change was made."));return e; }
    e=o->request(o->ctx,RB_NDP_CAPTURE_END,0,reply);
    /* Round 33 (agent D): another component's settings, recorded under it. */
    (void)dir;
    if(!e && o->capture_ended) o->capture_ended(o->ctx,reply);
    if(e==-EXDEV) { snprintf(reason,160,"%s",_("The settings of more than one other network component were changed. No change was made."));return e; }
    if(e) snprintf(reason,160,"%s",e==-E2BIG?_("The co-installers changed more registry values than a driver package can record."):
                   removal?_("The device co-installer did not complete the removal. No change was made."):
                           _("The device co-installer did not complete the installation. No change was made."));
    return e;
}
static int run_helper(const struct dp_coinst_ops *o,const char *line,int removal,char reason[160])
{ return run_helper_in(o,line,removal,NULL,reason); }
/* fx-ndis round 31 (lead decision 3): the notify object's component list
 * (driver_pack.h). */
static void lower_copy(char *out,size_t cap,const char *text)
{ size_t i=0;for(;text[i] && i+1<cap;i++) out[i]=(char)(text[i]>='A' && text[i]<='Z'?text[i]+32:text[i]);out[i]=0; }
static int set_guid(struct ncx_component_desc *d,const char guid[39])
{ return ncx_guid_parse(guid,&d->instance)?0:-EINVAL; }
static void ranges(const struct ndp_manifest *m,struct ncx_component_desc *d)
{
    if(!ndp_interface_range(m,1,d->upper,sizeof(d->upper))) d->upper[0]=0;
    if(!ndp_interface_range(m,0,d->lower,sizeof(d->lower))) d->lower[0]=0;
}
/* fx-ndis round 32: a value of a protocol's private view (exactly that
 * key), as text or as a DWORD. */
#define NDP_VIEW_INSTANCE_BYTES (sizeof(NDP_VIEW_INSTANCE)+39u)
static int instance_text(const struct ndp_manifest *m,const char *key,const char *name,char *out,size_t cap)
{
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view v;
        if(!ndp_value_at(m,i,&v) || strcasecmp(v.key,key) || strcasecmp(v.name,name)) continue;
        if(v.type!=NDP_STRING || !v.bytes || v.data[v.bytes-1] || v.bytes>cap) return 0;
        memcpy(out,v.data,v.bytes);return 1;
    }
    return 0;
}
static int instance_dword(const struct ndp_manifest *m,const char *key,const char *name,uint32_t *out)
{
    for(unsigned i=0;i<m->parameter_count;i++) {
        struct ndp_value_view v;
        if(!ndp_value_at(m,i,&v) || strcasecmp(v.key,key) || strcasecmp(v.name,name)) continue;
        if(v.type!=NDP_DWORD || v.bytes!=4) return 0;
        *out=(uint32_t)v.data[0]|(uint32_t)v.data[1]<<8|(uint32_t)v.data[2]<<16|(uint32_t)v.data[3]<<24;return 1;
    }
    return 0;
}
uint32_t dp_component_characteristics(const struct ndp_manifest *m,uint32_t fallback)
{ uint32_t c;return m && instance_dword(m,"adapter/","Characteristics",&c)?c:fallback; }
/* fx-ndis round 32 (agent I): a component package's NetCfg class, from the
 * setup class its INF named (NetTrans when the record predates round 32). */
static unsigned component_class(const struct ndp_manifest *m)
{
    if(!strcasecmp(m->class_name,NDP_NETCLIENT_CLASS)) return NCX_CLASS_NETCLIENT;
    if(!strcasecmp(m->class_name,NDP_NETSERVICE_CLASS)) return NCX_CLASS_NETSERVICE;
    return NCX_CLASS_NETTRANS;
}
/* A network component (protocol, client or service): its NetCfg instance,
 * its service and Parameters key (ReactOS OpenParamKey:
 * Services\<bind name>\Parameters). */
static int component_line(const struct ndp_manifest *m,struct ncx_component_desc *d,char *out,size_t *at,size_t cap)
{
    char guid[39];
    memset(d,0,sizeof(*d));d->cls=component_class(m);lower_copy(d->id,sizeof(d->id),m->hardware_id);
    snprintf(d->bind_name,sizeof(d->bind_name),"%s",m->service);
    snprintf(d->param_key,sizeof(d->param_key),"System\\CurrentControlSet\\Services\\%s\\Parameters",m->service);
    snprintf(d->display,sizeof(d->display),"%s",m->name);ranges(m,d);
    d->characteristics=dp_component_characteristics(m,0);
    ndp_component_guid(m->package,guid);
    int e=set_guid(d,guid);
    if(!e && !(*at=ncx_list_line(out,*at,cap,'C',d))) e=-E2BIG;
    return e;
}
int dp_netcfg_list(const struct ndp_manifest *protocol,struct ndp_manifest *const *installed,unsigned count,char *out,size_t cap)
{ return dp_netcfg_list_ex(protocol,installed,count,out,cap,NULL); }
int dp_netcfg_list_ex(const struct ndp_manifest *protocol,struct ndp_manifest *const *installed,unsigned count,char *out,size_t cap,
                      int *line_of)
{
    if(!protocol || !out || !cap || protocol->tail.kind!=NDP_KIND_PROTOCOL || (count && !installed)) return -EINVAL;
    for(unsigned i=0;line_of && i<count;i++) line_of[i]=-1;
    struct ncx_component_desc *d=calloc(1,sizeof(*d));if(!d) return -ENOMEM;
    size_t at=0;int e=0;char guid[39];unsigned lines=0;
    /* The component itself first (round 32, agent I: its own class). */
    e=component_line(protocol,d,out,&at,cap);lines+=!e;
    /* The adapters, numbered as driver keys 0000, 0001, ... */
    unsigned adapters=0,virtuals=0;
    for(unsigned i=0;!e && i<count;i++) {
        const struct ndp_manifest *m=installed[i];
        if(!m) continue;
        if(m->tail.kind==NDP_KIND_VIRTUAL) { virtuals++;continue; }
        if(m->tail.kind!=NDP_KIND_MINIPORT && m->tail.kind!=NDP_KIND_CHILD) continue;
        memset(d,0,sizeof(*d));d->cls=NCX_CLASS_NET;d->characteristics=NCX_NCF_PHYSICAL;
        lower_copy(d->id,sizeof(d->id),m->hardware_id);ndp_adapter_guid(&m->device,guid);
        snprintf(d->bind_name,sizeof(d->bind_name),"%s",guid);dp_instance_id(&m->device,d->devnode);
        snprintf(d->param_key,sizeof(d->param_key),"System\\CurrentControlSet\\Control\\Class\\%s\\%04u",NDP_NET_CLASS_GUID,adapters++);
        snprintf(d->display,sizeof(d->display),"%s",m->name);ranges(m,d);
        e=set_guid(d,guid);
        if(!e && !(at=ncx_list_line(out,at,cap,'C',d))) e=-E2BIG;
        if(!e && line_of) line_of[i]=(int)lines;
        lines+=!e;
    }
    /* The virtual adapter slots, slot n of the (n mod count)th virtual
     * package. Round 32: a slot the protocol's notify object already filled
     * (its "instance/{GUID}" record) is an installed virtual adapter, a C
     * line INetCfg enumerates (and the notify object may DeInstall), named
     * and typed by the values its INetCfgClassSetup::Install wrote. */
    for(unsigned n=0;!e && virtuals && n<NDP_VIRTUAL_SLOTS;n++) {
        const struct ndp_manifest *m=NULL;
        for(unsigned i=0,k=0;i<count && !m;i++) if(installed[i] && installed[i]->tail.kind==NDP_KIND_VIRTUAL && k++==n%virtuals) m=installed[i];
        char number[5],view[NDP_VIEW_INSTANCE_BYTES],id[96]="",display[128]="";
        memset(d,0,sizeof(*d));d->cls=NCX_CLASS_NET;ndp_virtual_slot(protocol->package,n,guid,number);
        snprintf(view,sizeof(view),NDP_VIEW_INSTANCE "%s",guid);
        const int filled=instance_text(protocol,view,"ComponentId",id,sizeof(id));
        if(filled) {
            /* Its own virtual package, by the ComponentId it was installed as. */
            for(unsigned i=0;i<count;i++) if(installed[i] && installed[i]->tail.kind==NDP_KIND_VIRTUAL && !strcasecmp(installed[i]->hardware_id,id)) m=installed[i];
            (void)instance_text(protocol,view,"DriverDesc",display,sizeof(display));
        }
        d->characteristics=dp_component_characteristics(m,NCX_NCF_VIRTUAL);
        uint32_t own;if(filled && instance_dword(protocol,view,"Characteristics",&own)) d->characteristics=own;
        lower_copy(d->id,sizeof(d->id),filled?id:m->hardware_id);
        snprintf(d->bind_name,sizeof(d->bind_name),"%s",guid);snprintf(d->devnode,sizeof(d->devnode),"ROOT\\NET\\%04u",n);
        snprintf(d->param_key,sizeof(d->param_key),"System\\CurrentControlSet\\Control\\Class\\%s\\%s",NDP_NET_CLASS_GUID,number);
        snprintf(d->display,sizeof(d->display),"%s",display[0]?display:m->name);ranges(m,d);
        e=set_guid(d,guid);
        if(!e && !(at=ncx_list_line(out,at,cap,filled?'C':'I',d))) e=-E2BIG;
        lines+=!e && filled;
    }
    /* Round 32 (agent I): every other installed network component, as
     * INetCfg::EnumComponents lists every installed one; at most what a
     * session holds (NCX_COMPONENTS C lines), the rest not listed. */
    for(unsigned i=0;!e && i<count;i++) {
        const struct ndp_manifest *m=installed[i];
        if(!m || m->tail.kind!=NDP_KIND_PROTOCOL || !strcmp(m->package,protocol->package)) continue;
        if(lines>=NCX_COMPONENTS) break;
        e=component_line(m,d,out,&at,cap);
        if(!e && line_of) line_of[i]=(int)lines;
        lines+=!e;
    }
    free(d);
    return e?e:(int)at;
}
/* fx-ndis round 32 (agent I): the notify object DLL of every other listed
 * component that has one, a verified copy from its package's store folder
 * in its own subfolder of the private folder (dir/c<line>/<its name>: two
 * components may ship a DLL of the same name), named by an N line so
 * INetCfgComponent::RaisePropertyUi on that component creates its own
 * object (Microsoft "Displaying and Changing Properties"; ReactOS 0.4.15
 * CreateNotificationObject). A component whose DLL cannot be prepared gets
 * no N line (it shows no property UI); the run goes on. */
struct other_dll { unsigned line;char name[64]; };   /* a destination name (package.h: 64 bytes) */
static void others_remove(const struct dp_coinst_ops *o,const char *dir,const struct other_dll *others,unsigned count)
{
    for(unsigned k=0;k<count;k++) {
        char sub[DP_PATH],path[DP_PATH];
        if(snprintf(sub,sizeof(sub),"%s/c%u",dir,others[k].line)>=(int)sizeof(sub)) continue;
        if(others[k].name[0] && snprintf(path,sizeof(path),"%s/%s",sub,others[k].name)<(int)sizeof(path)) (void)o->remove(o->ctx,path,0);
        (void)o->remove(o->ctx,sub,1);
    }
}
static size_t other_notify_lines(const struct dp_coinst_ops *o,struct ndp_manifest *const *installed,unsigned n,const int *line_of,
                                 const char *dir,char *list,size_t bytes,struct other_dll *others,unsigned *count)
{
    *count=0;
    if(!o->extract_installed || !line_of) return bytes;
    for(unsigned i=0;i<n && *count<NCX_COMPONENTS;i++) {
        const struct ndp_manifest *m=installed[i];int h=m?ndp_notify_helper(m):-1;char clsid[39];struct ncx_guid g;
        if(line_of[i]<=0 || h<0 || !ndp_notify_clsid(m,clsid) || !ncx_guid_parse(clsid,&g)) continue;
        const unsigned file=m->helpers[h].file;const char *name=ndp_destination_name(m,file);
        char sub[DP_PATH],native[DP_PATH],win32[NCX_PATH];
        if(!name || snprintf(sub,sizeof(sub),"%s/c%d",dir,line_of[i])>=(int)sizeof(sub) ||
           snprintf(native,sizeof(native),"%s/%s",sub,name)>=(int)sizeof(native) || o->make_dir(o->ctx,sub)) continue;
        others[*count]=(struct other_dll){.line=(unsigned)line_of[i]};(*count)++;
        if(strlen(name)>=sizeof(others[0].name) || o->extract_installed(o->ctx,m,file,sub,name)) continue;
        snprintf(others[*count-1].name,sizeof(others[0].name),"%s",name);
        size_t at;
        if(dp_win32_path(native,win32,sizeof(win32)) || !(at=ncx_list_notify_line(list,bytes,NCX_LIST_MAX,(unsigned)line_of[i],&g,win32))) continue;
        bytes=at;
    }
    return bytes;
}
/* The notify object's run (helper index h): its DLL extracted with the
 * component list beside it, then ndhelper.exe notify/unnotify. */
static int notify_run(const struct dp_coinst_ops *o,const struct dp_plan *plan,const struct ndp_manifest *m,const char *root,
                      const char *dir,int h,unsigned verb,const char *target,struct ndh_command *c,char *line,unsigned *done,unsigned *count,
                      char reason[160])
{
    const int removal=verb==2;
    if(!o->installed || !o->write_file || !ndp_notify_clsid(m,c->clsid)) {
        snprintf(reason,160,"%s",_("The protocol's notify object cannot be run. No change was made."));return -EINVAL;
    }
    struct ndp_manifest **installed=NULL;int n=o->installed(o->ctx,&installed);
    char *list=n<0?NULL:malloc(NCX_LIST_MAX);
    int *line_of=n>0?calloc((size_t)n,sizeof(*line_of)):NULL;
    /* Round 32 (agent I): the other components' notify object copies. */
    struct other_dll *others=calloc(NCX_COMPONENTS,sizeof(*others));unsigned other_count=0;
    int e=n<0?n:list && others && (!n || line_of)?0:-ENOMEM;
    /* Round 32: a reconfiguration lists the installed record's virtual
     * adapters (the re-staged INF-only plan has none of its own). */
    const struct ndp_manifest *self=m;
    for(int i=0;verb>=3 && i<n;i++) if(installed[i] && installed[i]->tail.kind==m->tail.kind && !strcmp(installed[i]->package,m->package)) self=installed[i];
    if(!e) { e=dp_netcfg_list_ex(self,installed,(unsigned)n,list,NCX_LIST_MAX,line_of);if(e>0) { size_t bytes=(size_t)e;e=0;
        /* Round 32 (agent I): the other components' notify objects (N lines). */
        bytes=other_notify_lines(o,installed,(unsigned)n,line_of,dir,list,bytes,others,&other_count);
        char path[DP_PATH];
        if(snprintf(path,sizeof(path),"%s/netcfg.lst",dir)>=(int)sizeof(path)) e=-ENAMETOOLONG;
        if(!e) e=o->write_file(o->ctx,path,list,bytes);
        if(!e) e=dp_win32_path(path,c->list,sizeof(c->list));
    } }
    for(int i=0;i<n;i++) free(installed[i]);
    free(installed);free(list);free(line_of);
    const char *name=ndp_destination_name(m,m->helpers[h].file);
    char native[DP_PATH];
    if(!e && !removal) {
        e=extract(o,plan,root,dir,m->helpers[h].file,name,done,count);
        if(!e && snprintf(native,sizeof(native),"%s/%s",dir,name)>=(int)sizeof(native)) e=-ENAMETOOLONG;
        if(!e) e=dp_win32_path(native,c->dll[0],sizeof(c->dll[0]));
    } else if(!e && (!name || snprintf(c->dll[0],sizeof(c->dll[0]),"C:\\WINDOWS\\SYSTEM\\%s",name)>=(int)sizeof(c->dll[0]))) e=-ENAMETOOLONG;
    c->notify=verb;c->removal=(unsigned)removal;c->count=1;
    if(!e && target && snprintf(c->target,sizeof(c->target),"%s",target)>=(int)sizeof(c->target)) e=-EINVAL;
    if(e) { snprintf(reason,160,"%s",_("The protocol's notify object could not be prepared. No change was made."));goto out; }
    if(!ndh_format(HELPER_PROGRAM,c,line,NDH_COMMAND)) {
        snprintf(reason,160,"%s",_("The package location cannot be passed to the co-installer."));e=-ENAMETOOLONG;goto out;
    }
    e=run_helper_in(o,line,removal,dir,reason);
 out:
    if(others) others_remove(o,dir,others,other_count);
    /* Round 33: a Have Disk exchange the helper left. */
    char left[DP_PATH];
    if(o->have_disk) {
    if(snprintf(left,sizeof(left),"%s/" NCX_HAVEDISK_REQUEST,dir)<(int)sizeof(left)) (void)o->remove(o->ctx,left,0);
    if(snprintf(left,sizeof(left),"%s/" NCX_HAVEDISK_ANSWER,dir)<(int)sizeof(left)) (void)o->remove(o->ctx,left,0);
    if(snprintf(left,sizeof(left),"%s/havedisk.tmp",dir)<(int)sizeof(left)) (void)o->remove(o->ctx,left,0);
    }
    free(others);
    return e;
}
static int coinstall(const struct dp_coinst_ops *o,const struct dp_plan *plan,const char *root,const char *temp,
                     unsigned verb,const char *target,char reason[160]);
int dp_coinstall(const struct dp_coinst_ops *o,const struct dp_plan *plan,const char *root,const char *temp,char reason[160])
{ return coinstall(o,plan,root,temp,1,NULL,reason); }
/* fx-ndis round 32: driver_pack.h. */
int dp_configure(const struct dp_coinst_ops *o,const struct dp_plan *plan,const char *root,const char *temp,
                 unsigned verb,const char *target,char reason[160])
{
    if(!reason) return -EINVAL;
    reason[0]=0;
    if(!plan || (verb!=DP_CONFIGURE_PROPERTIES && verb!=DP_CONFIGURE_DEINSTALL) || (verb==DP_CONFIGURE_DEINSTALL && (!target || !*target)) ||
       ndp_notify_helper(&plan->manifest)<0) {
        snprintf(reason,160,"%s",_("The protocol's notify object cannot be run. No change was made."));return -EINVAL;
    }
    return coinstall(o,plan,root,temp,verb,target && *target?target:NULL,reason);
}
static int coinstall(const struct dp_coinst_ops *o,const struct dp_plan *plan,const char *root,const char *temp,
                     unsigned verb,const char *target,char reason[160])
{
    if(!reason) return -EINVAL;
    reason[0]=0;
    const struct ndp_manifest *m=plan?&plan->manifest:NULL;
    if(!o || !m || !root || !temp || temp[0]!='/' || m->version<7 || !m->helper_count || m->helper_count>NDH_HELPERS) {
        snprintf(reason,160,"%s",_("Invalid driver package location or selection."));return -EINVAL;
    }
    int inf=inf_index(m);
    if(inf<0) { snprintf(reason,160,"%s",_("The package INF is not one of its files."));return -EINVAL; }
    uint8_t reply[64];
    int e=o->request(o->ctx,RB_NDP_CAPTURE,1,reply);
    if(e) { snprintf(reason,160,"%s",e==-EBUSY?_("Another device installation is running. Try again when it ends."):
                                     _("The device co-installers could not be prepared. No change was made."));return e; }
    if(rb_get32(reply+8)!=m->helper_count || memcmp(reply+32,m->seal,32)) { e=-EPROTO;goto abort; }
    struct ndh_command *c=calloc(1,sizeof(*c));char *line=malloc(NDH_COMMAND);
    if(!c || !line) { free(c);free(line);e=-ENOMEM;snprintf(reason,160,"%s",_("Not enough memory to install the package."));goto abort; }
    memcpy(c->token,reply+16,NDH_TOKEN);dp_instance_id(&m->device,c->instance);
    char dir[DP_PATH],token[2*NDH_TOKEN+1];hex(token,c->token,4);
    unsigned done[NDP_FILES],count=0;int made=0;
    if(snprintf(dir,sizeof(dir),"%s/ndh%s",strcmp(temp,"/")?temp:"",token)>=(int)sizeof(dir)) { e=-ENAMETOOLONG;goto files; }
    e=o->make_dir(o->ctx,dir);made=!e;
    /* Round 31: a protocol's notify object instead of device co-installers. */
    int h=ndp_notify_helper(m);
    if(h>=0) {
        if(!e) e=notify_run(o,plan,m,root,dir,h,verb,target,c,line,done,&count,reason);
        else snprintf(reason,160,"%s",_("The protocol's notify object could not be prepared. No change was made."));
        goto files;
    }
    char native[DP_PATH];
    if(!e) e=extract(o,plan,root,dir,(unsigned)inf,m->files[inf].name,done,&count);
    if(!e && snprintf(native,sizeof(native),"%s/%s",dir,m->files[inf].name)>=(int)sizeof(native)) e=-ENAMETOOLONG;
    if(!e) e=dp_win32_path(native,c->inf,sizeof(c->inf));
    for(unsigned i=0;!e && i<m->helper_count;i++) {
        const struct ndp_helper *h=&m->helpers[i];const char *name=ndp_destination_name(m,h->file);
        e=extract(o,plan,root,dir,h->file,name,done,&count);
        if(!e && snprintf(native,sizeof(native),"%s/%s",dir,name)>=(int)sizeof(native)) e=-ENAMETOOLONG;
        if(!e) e=dp_win32_path(native,c->dll[i],sizeof(c->dll[i]));
        if(!e) snprintf(c->entry[i],sizeof(c->entry[i]),"%s",h->entry);
        c->phase[i]=ndp_helper_phases(m,i);   /* round 14 (lead decision 8) */
        c->count=i+1;
    }
    if(e) { snprintf(reason,160,"%s",_("The co-installer files could not be read from the package location. No change was made."));goto files; }
    if(!ndh_format(HELPER_PROGRAM,c,line,NDH_COMMAND)) { e=-ENAMETOOLONG;snprintf(reason,160,"%s",_("The package location cannot be passed to the co-installer."));goto files; }
    e=run_helper(o,line,0,reason);
 files:
    if(made) cleanup(o,plan,dir,done,count);
    memset(c,0,sizeof(*c));free(c);free(line);
    if(!e) return 0;
 abort:
    if(!reason[0]) snprintf(reason,160,"%s",_("The device co-installers could not be prepared. No change was made."));
    (void)o->request(o->ctx,RB_NDP_CAPTURE_ABORT,0,reply);
    return e;
}
/* fx-ndis round 14 (lead decision 5): before the removal transaction,
 * SetupDiCallClassInstaller(DIF_REMOVE) over the installed device's
 * CoInstallers32 list (the helpers with NDP_HELPER_INSTALLED), loaded from
 * their installed copies in the system directory (C:\WINDOWS\SYSTEM, as
 * GetSystemDirectory names it; Wine's call_coinstallers loads from there).
 * The broker's removal capture holds the installed device; its END keeps
 * the co-installers' global changes for the removal's EXECUTE. A package
 * with no such helper needs no run (0, nothing requested). */
int dp_coinstall_remove(const struct dp_coinst_ops *o,const struct ndp_manifest *m,char reason[160])
{
    if(!reason) return -EINVAL;
    reason[0]=0;
    if(!o || !m || m->version<7 || m->helper_count>NDH_HELPERS) {
        snprintf(reason,160,"%s",_("Invalid driver package location or selection."));return -EINVAL;
    }
    unsigned installed=0;
    for(unsigned i=0;i<m->helper_count;i++) if(ndp_helper_phases(m,i)&NDP_HELPER_INSTALLED) installed++;
    if(!installed) return 0;
    uint8_t reply[64];
    int e=o->request(o->ctx,RB_NDP_CAPTURE,1,reply);
    if(e) { snprintf(reason,160,"%s",e==-EBUSY?_("Another device installation is running. Try again when it ends."):
                                     _("The device co-installers could not be prepared. No change was made."));return e; }
    struct ndh_command *c=NULL;char *line=NULL;
    if(rb_get32(reply+8)!=m->helper_count || memcmp(reply+32,m->seal,32)) { e=-EPROTO;goto abort; }
    c=calloc(1,sizeof(*c));line=malloc(NDH_COMMAND);
    if(!c || !line) { e=-ENOMEM;snprintf(reason,160,"%s",_("Not enough memory to install the package."));goto abort; }
    memcpy(c->token,reply+16,NDH_TOKEN);dp_instance_id(&m->device,c->instance);c->removal=1;
    for(unsigned i=0;i<m->helper_count;i++) if(ndp_helper_phases(m,i)&NDP_HELPER_INSTALLED) {
        const char *name=ndp_destination_name(m,m->helpers[i].file);
        if(!name || snprintf(c->dll[c->count],sizeof(c->dll[0]),"C:\\WINDOWS\\SYSTEM\\%s",name)>=(int)sizeof(c->dll[0])) { e=-ENAMETOOLONG;goto abort; }
        snprintf(c->entry[c->count],sizeof(c->entry[0]),"%s",m->helpers[i].entry);
        c->phase[c->count]=ndp_helper_phases(m,i);c->count++;
    }
    if(!ndh_format(HELPER_PROGRAM,c,line,NDH_COMMAND)) { e=-ENAMETOOLONG;snprintf(reason,160,"%s",_("The package location cannot be passed to the co-installer."));goto abort; }
    e=run_helper(o,line,1,reason);
    if(!e) { memset(c,0,sizeof(*c));free(c);free(line);return 0; }
 abort:
    if(!reason[0]) snprintf(reason,160,"%s",_("The device co-installers could not be prepared. No change was made."));
    (void)o->request(o->ctx,RB_NDP_CAPTURE_ABORT,0,reply);
    if(c) memset(c,0,sizeof(*c));
    free(c);free(line);return e;
}
/* fx-ndis round 31 (lead decision 3): the installed protocol's notify
 * object for its removal (fInstalling FALSE, INetCfgComponentSetup::
 * Removing, NCN_REMOVE for its paths, ApplyRegistryChanges), from its
 * installed DIRID 11 copy, with the component list in a private folder of
 * temp; then DIF_REMOVE's default handler removes the component's key. */
int dp_notify_remove(const struct dp_coinst_ops *o,const struct ndp_manifest *m,const char *temp,char reason[160])
{
    if(!reason) return -EINVAL;
    reason[0]=0;
    int h=m?ndp_notify_helper(m):-1;
    if(!o || h<0 || !temp || temp[0]!='/') { snprintf(reason,160,"%s",_("Invalid driver package location or selection."));return -EINVAL; }
    uint8_t reply[64];
    int e=o->request(o->ctx,RB_NDP_CAPTURE,1,reply);
    if(e) { snprintf(reason,160,"%s",e==-EBUSY?_("Another device installation is running. Try again when it ends."):
                                     _("The protocol's notify object could not be prepared. No change was made."));return e; }
    struct ndh_command *c=calloc(1,sizeof(*c));char *line=malloc(NDH_COMMAND);
    char dir[DP_PATH],token[2*NDH_TOKEN+1];unsigned done[NDP_FILES],count=0;int made=0;
    if(!c || !line) { e=-ENOMEM;snprintf(reason,160,"%s",_("Not enough memory to install the package."));goto out; }
    if(rb_get32(reply+8)!=m->helper_count || memcmp(reply+32,m->seal,32)) { e=-EPROTO;goto out; }
    memcpy(c->token,reply+16,NDH_TOKEN);hex(token,c->token,4);
    if(snprintf(dir,sizeof(dir),"%s/ndh%s",strcmp(temp,"/")?temp:"",token)>=(int)sizeof(dir)) { e=-ENAMETOOLONG;goto out; }
    e=o->make_dir(o->ctx,dir);made=!e;
    if(!e) e=notify_run(o,NULL,m,NULL,dir,h,2,NULL,c,line,done,&count,reason);
 out:
    if(made) {
        char list[DP_PATH];
        if(snprintf(list,sizeof(list),"%s/netcfg.lst",dir)<(int)sizeof(list)) (void)o->remove(o->ctx,list,0);
        (void)o->remove(o->ctx,dir,1);
    }
    if(c) memset(c,0,sizeof(*c));
    free(c);free(line);
    if(!e) return 0;
    if(!reason[0]) snprintf(reason,160,"%s",_("The protocol's notify object could not be prepared. No change was made."));
    (void)o->request(o->ctx,RB_NDP_CAPTURE_ABORT,0,reply);
    return e;
}
/* fx-ndis round 33 (agent D, lead decision 5): driver_pack.h. */
int dp_component_by_guid(struct ndp_manifest *const *installed,unsigned count,const uint8_t guid[16])
{
    for(unsigned i=0;installed && guid && i<count;i++) {
        const struct ndp_manifest *m=installed[i];char text[39];struct ncx_guid g;
        if(!m || !ndp_root_kind(m->tail.kind)) continue;
        ndp_component_guid(m->package,text);
        if(ncx_guid_parse(text,&g) && sizeof(g)==16 && !memcmp(&g,guid,16)) return (int)i;
    }
    return -1;
}
/* fx-ndis round 33 (agent D, lead decision 5): driver_pack.h. */
int dp_havedisk_answer(const struct ndp_manifest *chosen,const struct ndp_manifest *protocol,char *out,size_t cap)
{
    if(!chosen || !out || !ndp_root_kind(chosen->tail.kind)) return -EINVAL;
    size_t at=ncx_havedisk_answer_begin(out,cap);
    if(!at) return -E2BIG;
    struct ncx_component_desc *d=calloc(1,sizeof(*d));if(!d) return -ENOMEM;
    int e=0;
    if(chosen->tail.kind==NDP_KIND_PROTOCOL) {
        size_t next=at;
        e=component_line(chosen,d,out,&next,cap);
        /* component_line writes a C line: the same fields as an I line. */
        if(!e) out[at]='I';
        at=next;
    } else {
        /* A virtual adapter: the protocol's pre-assigned slots (the
         * adapter's driver keys), each an instance it may install. */
        if(!protocol || protocol->tail.kind!=NDP_KIND_PROTOCOL) e=-EINVAL;
        for(unsigned n=0;!e && n<NDP_VIRTUAL_SLOTS;n++) {
            char guid[39],number[5];
            memset(d,0,sizeof(*d));d->cls=NCX_CLASS_NET;ndp_virtual_slot(protocol->package,n,guid,number);
            lower_copy(d->id,sizeof(d->id),chosen->hardware_id);d->characteristics=dp_component_characteristics(chosen,NCX_NCF_VIRTUAL);
            snprintf(d->bind_name,sizeof(d->bind_name),"%s",guid);snprintf(d->devnode,sizeof(d->devnode),"ROOT\\NET\\%04u",n);
            snprintf(d->param_key,sizeof(d->param_key),"System\\CurrentControlSet\\Control\\Class\\%s\\%s",NDP_NET_CLASS_GUID,number);
            snprintf(d->display,sizeof(d->display),"%s",chosen->name);ranges(chosen,d);
            e=set_guid(d,guid);
            size_t next=0;
            if(!e && !(next=ncx_list_line(out,at,cap,'I',d))) e=-E2BIG;
            if(!e) at=next;
        }
    }
    free(d);
    if(!e && !(at=ncx_havedisk_answer_end(out,at,cap,0))) e=-E2BIG;
    return e?e:(int)at;
}
