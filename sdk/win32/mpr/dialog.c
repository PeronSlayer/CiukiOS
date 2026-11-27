/* Win9x map/disconnect sheet using USER's real modal dialog/controls. SMB
 * waits run on a worker, leaving the dialog's message pump responsive.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/controls.h>
#include <w32/ui_language.h>
enum { DRIVE=101,FOLDER,USER,PASSWORD,REMEMBER,STATUS,BROWSE,SAVE,FINISHED=0x8061 };
struct sheet { HWND window;BOOL disconnect,busy,browsing,restoring,save,authentication;DWORD flags,result,type;HANDLE worker;char drive[6],target[1040],user[256],password[128];
    char **resources;unsigned resource_count,resource_capacity; };
static void free_resources(struct sheet *s)
{ for(unsigned i=0;i<s->resource_count;i++)mpr_free(s->resources[i]);mpr_free(s->resources);s->resources=0;s->resource_count=s->resource_capacity=0; }
static DWORD browse_resources(struct sheet *s)
{
    char server[1040];unsigned n=0;
    if(s->target[0]=='\\'&&s->target[1]=='\\') {
        n=2;while(s->target[n]&&s->target[n]!='\\'&&n+1<sizeof(server)) { server[n]=s->target[n];n++; }
        server[0]=server[1]='\\';server[n]=0;
    }
    NETRESOURCEA container={.lpRemoteName=n?server:"Microsoft Windows Network"};HANDLE enumeration;
    DWORD e=WNetOpenEnumA(RESOURCE_GLOBALNET,s->type,n?RESOURCEUSAGE_CONNECTABLE:RESOURCEUSAGE_CONTAINER,&container,&enumeration);
    if(e)return e;
    void *buffer=mpr_alloc(16384);if(!buffer) { WNetCloseEnum(enumeration);return 8; }
    for(;;) {
        DWORD bytes=16384,count=~0u;e=WNetEnumResourceA(enumeration,&count,buffer,&bytes);
        if(e==259) { e=0;break; }if(e)break;
        NETRESOURCEA *rows=buffer;
        for(unsigned i=0;!e&&i<count;i++) {
            if(s->resource_count==s->resource_capacity) {
                unsigned capacity=s->resource_capacity?s->resource_capacity*2:8;
                if(capacity>2048) { e=8;break; }
                char **next=mpr_alloc(capacity*sizeof(*next));if(!next) { e=8;break; }
                if(s->resource_count)w32_copy(next,s->resources,s->resource_count*sizeof(*next));mpr_free(s->resources);s->resources=next;s->resource_capacity=capacity;
            }
            DWORD length=w32_strlen(rows[i].lpRemoteName)+1;char *name=mpr_alloc(length);if(!name) { e=8;break; }
            w32_copy(name,rows[i].lpRemoteName,length);s->resources[s->resource_count++]=name;
        }if(e)break;
    }mpr_free(buffer);WNetCloseEnum(enumeration);return e;
}
static void put16(uint8_t *p,unsigned v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static void put32(uint8_t *p,DWORD v) { for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8)); }
static unsigned text(uint8_t *p,unsigned at,const char *s)
{ do { put16(p+at,(uint8_t)*s);at+=2; }while(*s++);return at; }
static unsigned control(uint8_t *p,unsigned at,unsigned id,unsigned klass,DWORD style,int x,int y,int width,int height,const char *label)
{
    at=(at+3)&~3u;put32(p+at,style|WS_CHILD|WS_VISIBLE);put32(p+at+4,0);
    put16(p+at+8,(unsigned)x);put16(p+at+10,(unsigned)y);put16(p+at+12,(unsigned)width);put16(p+at+14,(unsigned)height);put16(p+at+16,id);
    put16(p+at+18,0xffff);put16(p+at+20,klass);at=text(p,at+22,label);put16(p+at,0);return at+2;
}
static void template(uint8_t *p,BOOL disconnect,BOOL printer)
{
    put32(p,WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER);put16(p+8,disconnect?5:15);
    put16(p+14,300);put16(p+16,disconnect?94:218);
    unsigned at=text(p,22,printer?(disconnect?W32_TEXT("End Capture","Termina cattura"):W32_TEXT("Capture Printer Port","Cattura porta stampante")):
        disconnect?W32_TEXT("Disconnect Network Drive","Disconnetti unit\xe0 di rete"):W32_TEXT("Map Network Drive","Connetti unit\xe0 di rete"));
    at=control(p,at,200,0x82,0,10,14,50,12,printer?W32_TEXT("Device:","Dispositivo:"):W32_TEXT("Drive:","Unit\xe0:"));
    at=control(p,at,DRIVE,0x81,WS_TABSTOP|0x800000,65,12,48,14,"");
    if(!disconnect) {
        at=control(p,at,201,0x82,0,10,38,50,12,W32_TEXT("Folder:","Cartella:"));
        at=control(p,at,FOLDER,0x85,WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWN|CBS_AUTOHSCROLL,65,36,164,88,"");
        at=control(p,at,BROWSE,0x80,WS_TABSTOP,234,36,53,14,W32_TEXT("Browse...","Sfoglia..."));
        at=control(p,at,202,0x82,0,10,64,50,12,W32_TEXT("User name:","Nome utente:"));
        at=control(p,at,USER,0x81,WS_TABSTOP|0x800000|0x80,65,62,222,14,"");
        at=control(p,at,203,0x82,0,10,90,50,12,"Password:");
        at=control(p,at,PASSWORD,0x81,WS_TABSTOP|0x800000|0x80|0x20,65,88,222,14,"");
        at=control(p,at,REMEMBER,0x80,WS_TABSTOP|BS_AUTOCHECKBOX,65,112,222,14,W32_TEXT("Reconnect at logon","Riconnetti all'accesso"));
        /* fx-bc-nw4: Windows 98 "Enter Network Password" box; the kernel
         * keeps the password in the user's list once the server accepts it. */
        at=control(p,at,SAVE,0x80,WS_TABSTOP|BS_AUTOCHECKBOX,65,128,222,14,
            W32_TEXT("Save this password in your password list","Salva questa password nell'elenco password"));
        at=control(p,at,204,0x82,0,65,148,222,12,W32_TEXT("Example: \\\\computer\\share","Esempio: \\\\computer\\condivisione"));
    }
    int bottom=disconnect?50:172;
    at=control(p,at,STATUS,0x82,0,10,bottom,278,16,"");
    at=control(p,at,IDOK,0x80,WS_TABSTOP|BS_DEFPUSHBUTTON,170,bottom+22,56,16,"OK");
    (void)control(p,at,IDCANCEL,0x80,WS_TABSTOP,232,bottom+22,56,16,W32_TEXT("Cancel","Annulla"));
}
static void password_template(uint8_t *p)
{
    put32(p,WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER);put16(p+8,10);
    put16(p+14,330);put16(p+16,156);
    unsigned at=text(p,22,W32_TEXT("Enter Network Password","Immissione password di rete"));
    at=control(p,at,201,0x82,0,10,12,65,12,W32_TEXT("Resource:","Risorsa:"));
    at=control(p,at,FOLDER,0x81,0x800000|0x80|0x800,80,10,238,14,"");
    at=control(p,at,202,0x82,0,10,36,65,12,W32_TEXT("User name:","Nome utente:"));
    at=control(p,at,USER,0x81,WS_TABSTOP|0x800000|0x80,80,34,238,14,"");
    at=control(p,at,203,0x82,0,10,60,65,12,"Password:");
    at=control(p,at,PASSWORD,0x81,WS_TABSTOP|0x800000|0x80|0x20,80,58,238,14,"");
    at=control(p,at,SAVE,0x80,WS_TABSTOP|BS_AUTOCHECKBOX,10,82,308,14,
        W32_TEXT("Save this password in your password list","Salva questa password nell'elenco password"));
    at=control(p,at,STATUS,0x82,0,10,104,308,16,"");
    at=control(p,at,IDOK,0x80,WS_TABSTOP|BS_DEFPUSHBUTTON,200,130,56,16,"OK");
    (void)control(p,at,IDCANCEL,0x80,WS_TABSTOP,262,130,56,16,W32_TEXT("Cancel","Annulla"));
}
static DWORD W32API connect_worker(void *arg)
{
    struct sheet *s=arg;
    if(s->browsing)s->result=browse_resources(s);
    else if(s->disconnect)s->result=WNetCancelConnection2A(s->drive,CONNECT_UPDATE_PROFILE,0);
    else {
        NETRESOURCEA resource={.dwType=s->type,.lpLocalName=s->drive[0]?s->drive:0,.lpRemoteName=s->target};
        s->result=mpr_add_connection(&resource,s->password,s->user,s->flags&~(CONNECT_INTERACTIVE|CONNECT_PROMPT),s->save);
    }
    mpr_erase(s->password,sizeof(s->password));PostMessageA(s->window,FINISHED,0,0);return 0;
}
static intptr_t W32API procedure(HWND h,UINT message,WPARAM w,LPARAM l)
{
    struct sheet *s=(struct sheet *)GetPropA(h,"CiukiMpr");
    if(message==WM_INITDIALOG) {
        s=(void *)l;s->window=h;if(!SetPropA(h,"CiukiMpr",s)) { EndDialog(h,8);return 1; }
        SetDlgItemTextA(h,DRIVE,s->drive);if(!s->disconnect) {
            SetDlgItemTextA(h,FOLDER,s->target);SetDlgItemTextA(h,USER,s->user);
            if(!s->authentication)SendDlgItemMessageA(h,FOLDER,CB_LIMITTEXT,1039,0);SendDlgItemMessageA(h,USER,0xc5,255,0);
            SendDlgItemMessageA(h,PASSWORD,0xc5,127,0);CheckDlgButton(h,REMEMBER,!!(s->flags&CONNECT_UPDATE_PROFILE));
            CheckDlgButton(h,SAVE,1); /* checked, as the Windows 98 password box and Files */
        }SendDlgItemMessageA(h,DRIVE,0xc5,s->type==RESOURCETYPE_PRINT?5:2,0);
        if(s->restoring) { EnableWindow(GetDlgItem(h,DRIVE),0);EnableWindow(GetDlgItem(h,FOLDER),0);
            EnableWindow(GetDlgItem(h,BROWSE),0);EnableWindow(GetDlgItem(h,REMEMBER),0); }
        return 1;
    }
    if(!s)return 0;
    if(message==FINISHED) {
        if(s->worker) { WaitForSingleObject(s->worker,~0u);CloseHandle(s->worker);s->worker=0; }s->busy=0;
        EnableWindow(GetDlgItem(h,IDOK),1);EnableWindow(GetDlgItem(h,IDCANCEL),1);EnableWindow(GetDlgItem(h,BROWSE),!s->restoring);
        if(s->browsing) {
            s->browsing=0;
            if(!s->result) {
                SendDlgItemMessageA(h,FOLDER,CB_RESETCONTENT,0,0);
                for(unsigned i=0;i<s->resource_count;i++)SendDlgItemMessageA(h,FOLDER,CB_ADDSTRING,0,(LPARAM)s->resources[i]);
                SetDlgItemTextA(h,STATUS,s->resource_count?W32_TEXT("Select a folder from the list.","Selezionare una cartella dall'elenco."):
                    W32_TEXT("No shared folders were returned by this computer.","Il computer non ha restituito cartelle condivise."));
                if(s->resource_count)SendDlgItemMessageA(h,FOLDER,CB_SHOWDROPDOWN,1,0);
            } else SetDlgItemTextA(h,STATUS,W32_TEXT("Enter \\\\computer and check its network connection.","Immettere \\\\computer e verificarne la connessione di rete."));
            free_resources(s);return 1;
        }
        if(!s->result)EndDialog(h,0);
        else SetDlgItemTextA(h,STATUS,s->result==2401?W32_TEXT("Close files on this drive before disconnecting.","Chiudere i file di questa unit\xe0 prima di disconnetterla."):
            s->result==5||s->result==86?W32_TEXT("The user name or password was not accepted.","Il nome utente o la password non sono stati accettati."):
            s->result==85?W32_TEXT("This drive letter is already in use.","La lettera di unit\xe0 \xe8 gi\xe0 in uso."):
            s->result==1200?W32_TEXT("Enter a drive letter, for example Z:.","Immettere una lettera di unit\xe0, ad esempio Z:."):
            W32_TEXT("The connection failed. Check the network folder.","Connessione non riuscita. Verificare la cartella di rete."));
        return 1;
    }
    if(message==WM_CLOSE||(message==WM_COMMAND&&(w&0xffff)==IDCANCEL)) {
        if(!s->busy)EndDialog(h,-1);return 1;
    }
    if(message==WM_COMMAND&&((w&0xffff)==IDOK||(w&0xffff)==BROWSE)) {
        if(s->busy || (s->restoring&&(w&0xffff)==BROWSE))return 1;
        if(!s->authentication)GetDlgItemTextA(h,DRIVE,s->drive,sizeof(s->drive));
        if(!s->disconnect) {
            GetDlgItemTextA(h,FOLDER,s->target,sizeof(s->target));GetDlgItemTextA(h,USER,s->user,sizeof(s->user));
            GetDlgItemTextA(h,PASSWORD,s->password,sizeof(s->password));SetDlgItemTextA(h,PASSWORD,"");
            if(!s->authentication)s->flags=IsDlgButtonChecked(h,REMEMBER)?CONNECT_UPDATE_PROFILE:0;s->save=IsDlgButtonChecked(h,SAVE)==1;
        }
        s->browsing=(w&0xffff)==BROWSE;
        s->busy=1;EnableWindow(GetDlgItem(h,IDOK),0);EnableWindow(GetDlgItem(h,IDCANCEL),0);EnableWindow(GetDlgItem(h,BROWSE),0);SetDlgItemTextA(h,STATUS,s->browsing?W32_TEXT("Browsing...","Ricerca in corso..."):W32_TEXT("Connecting...","Connessione in corso..."));
        s->worker=CreateThread(0,0,connect_worker,s,0,0);
        if(!s->worker) { s->result=8;mpr_erase(s->password,sizeof(s->password));PostMessageA(h,FINISHED,0,0); }
        return 1;
    }
    if(message==WM_DESTROY) { RemovePropA(h,"CiukiMpr");return 1; }return 0;
}
static DWORD dialog(HWND owner,BOOL disconnect,const NETRESOURCEA *resource,DWORD flags,const char *user)
{
    struct sheet *s=mpr_alloc(sizeof(*s));uint8_t *raw=mpr_alloc(2048);
    if(!s||!raw) { mpr_free(s);mpr_free(raw);return 8; }
    s->disconnect=disconnect;s->restoring=user!=0;s->flags=flags;s->type=RESOURCETYPE_DISK;s->drive[0]='Z';s->drive[1]=':';
    if(resource) {
        s->type=resource->dwType;
        if(s->type==RESOURCETYPE_PRINT)w32_copy_string(s->drive,sizeof(s->drive),"LPT1:");
        if(resource->lpLocalName&&!w32_copy_string(s->drive,sizeof(s->drive),resource->lpLocalName)) { mpr_free(s);mpr_free(raw);return 1200; }
        if(resource->lpRemoteName&&!w32_copy_string(s->target,sizeof(s->target),resource->lpRemoteName)) { mpr_free(s);mpr_free(raw);return 206; }
    }
    if(user&&!w32_copy_string(s->user,sizeof(s->user),user)) { mpr_free(s);mpr_free(raw);return 206; }
    template(raw,disconnect,s->type==RESOURCETYPE_PRINT);intptr_t result=DialogBoxIndirectParamA(0,(DLGTEMPLATE *)raw,owner,procedure,(LPARAM)s);
    free_resources(s);mpr_erase(s,sizeof(*s));mpr_free(s);mpr_free(raw);return (DWORD)result;
}

DWORD mpr_dialog(HWND owner,BOOL disconnect,const NETRESOURCEA *resource,DWORD flags)
{ return dialog(owner,disconnect,resource,flags,0); }
DWORD mpr_restore_dialog(HWND owner,const NETRESOURCEA *resource,DWORD flags,const char *user)
{ return dialog(owner,0,resource,flags,user); }
DWORD mpr_password_dialog(HWND owner,const NETRESOURCEA *resource,DWORD flags,const char *user)
{
    struct sheet *s=mpr_alloc(sizeof(*s));uint8_t *raw=mpr_alloc(2048);
    if(!s||!raw) { mpr_free(s);mpr_free(raw);return 8; }
    s->authentication=1;s->flags=flags;s->type=resource->dwType;
    DWORD e=0;
    if(!w32_copy_string(s->target,sizeof(s->target),resource->lpRemoteName))e=206;
    if(resource->lpLocalName&&!w32_copy_string(s->drive,sizeof(s->drive),resource->lpLocalName))e=1200;
    if(user&&!w32_copy_string(s->user,sizeof(s->user),user))e=206;
    if(!e) { password_template(raw);e=(DWORD)DialogBoxIndirectParamA(0,(DLGTEMPLATE *)raw,owner,procedure,(LPARAM)s); }
    free_resources(s);mpr_erase(s,sizeof(*s));mpr_free(s);mpr_free(raw);return e==~0u?1223:e;
}
