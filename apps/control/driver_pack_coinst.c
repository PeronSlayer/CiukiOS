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
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "l10n.h"
#define HELPER_PROGRAM "C:\\System\\Win32\\ndhelper.exe"
/* A native path as the Win32 personality names it: the VFS root is drive
 * C:, '/' becomes '\', UTF-8 becomes the system ANSI code page (the
 * helper reads its command line with GetCommandLineA). */
int dp_win32_path(const char *native,char *out,size_t cap)
{
    char ansi[NDH_PATH];
    if(!native || native[0]!='/' || !out || cap<4 || !ciuki_reg_name_convert(native,1,ansi,sizeof(ansi))) return -EINVAL;
    size_t n=strlen(ansi);if(n+2>=cap || n+2>=NDH_PATH) return -ENAMETOOLONG;
    out[0]='C';out[1]=':';
    for(size_t i=0;i<=n;i++) out[2+i]=ansi[i]=='/'?'\\':ansi[i];
    return 0;
}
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
    (void)o->remove(o->ctx,dir,1);
}
/* Start ndhelper.exe, wait for it (the user may Cancel: no deadline, round
 * 14 decision 2) and end the capture. reason set on failure. */
static int run_helper(const struct dp_coinst_ops *o,const char *line,int removal,char reason[160])
{
    intptr_t child;uint8_t reply[64];
    int e=o->spawn(o->ctx,line,&child);
    if(e) { snprintf(reason,160,"%s",_("The device co-installer could not be started. No change was made."));return e; }
    int status=0;
    e=o->wait(o->ctx,child,1,&status);
    if(e==-ECANCELED) {
        o->kill(o->ctx,child);(void)o->wait(o->ctx,child,0,&status);
        snprintf(reason,160,"%s",removal?_("The removal was cancelled. No change was made."):_("The installation was cancelled. No change was made."));
        return e;
    }
    if(!e && status) e=-EIO;
    if(e) { snprintf(reason,160,"%s",_("The device co-installer failed. No change was made."));return e; }
    e=o->request(o->ctx,RB_NDP_CAPTURE_END,0,reply);
    if(e) snprintf(reason,160,"%s",e==-E2BIG?_("The co-installers changed more registry values than a driver package can record."):
                   removal?_("The device co-installer did not complete the removal. No change was made."):
                           _("The device co-installer did not complete the installation. No change was made."));
    return e;
}
int dp_coinstall(const struct dp_coinst_ops *o,const struct dp_plan *plan,const char *root,const char *temp,char reason[160])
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
