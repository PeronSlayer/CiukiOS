/* Actual WNetConnectionDialog -> modal USER dialog -> MPR control record.
 * The host's existing thread seam executes the finite worker deterministically.
 * SPDX-License-Identifier: MIT */
#include <w32/mpr.h>
#include <ciuki/abi.h>
static BOOL mpr_running,mpr_busy;
static unsigned mpr_calls;
/* fx-bc-nw4: what the map request must carry (the save box is checked by default). */
static unsigned mpr_expected=CIUKI_NETWORK_REMEMBER|CIUKI_NETWORK_SAVE_PASSWORD;
void W32API Sleep(DWORD ms) { (void)ms; }
int w32_copy_string(char *out,DWORD cap,const char *s)
{ DWORD n=(DWORD)strlen(s);if(n>=cap)return 0;memcpy(out,s,n+1);return 1; }
BOOL u32_host_thread_start(DWORD(W32API *entry)(void *),void *arg)
{ if(!mpr_running)return 0;entry(arg);return 1; }
DWORD mpr_control(struct ciuki_network_mapping *q)
{
    if(q->operation==CIUKI_NETWORK_BROWSE) {
        CHECK(mpr_running&&!strcmp(q->target,"\\\\server"));
        if(q->index>=2)return 2250;
        strcpy(q->target,q->index?"\\\\server\\Games":"\\\\server\\Data");return 0;
    }
    CHECK(mpr_running&&q->letter=='Z');mpr_calls++;
    if(q->operation==CIUKI_NETWORK_MAP) {
        CHECK(!strcmp(q->target,"\\\\server\\share")&&!strcmp(q->user,"owner")&&!strcmp(q->password,"secret"));
        CHECK(q->flags==mpr_expected);memset(q->password,0,sizeof(q->password));return 0;
    }
    CHECK(q->operation==CIUKI_NETWORK_DISCONNECT);return mpr_busy?2401:0;
}
/* fx-bc-nw3 password-list reads; the dialogs never read the list. */
DWORD mpr_cache_get(struct ciuki_network_mapping *q) { (void)q;CHECK(!"password-list read from a dialog");return 5; }
static void mpr_cancel_script(HWND h,UINT why,UINT step)
{
    (void)why;
    if(step==0) {
        CHECK(GetDlgItem(h,101)&&GetDlgItem(h,104)&&GetDlgItem(h,108));
        CHECK(GetWindowLongA(GetDlgItem(h,104),GWL_STYLE)&ES_PASSWORD);
        char label[96];CHECK(GetDlgItemTextA(h,108,label,sizeof(label))&&!strcmp(label,"Save this password in your password list"));
        CHECK(IsDlgButtonChecked(h,108)==1&&IsWindowEnabled(GetDlgItem(h,108)));
        SetDlgItemTextA(h,102,"\\\\server\\share");SetDlgItemTextA(h,103,"owner");
        SetDlgItemTextA(h,104,"Secret1");frame("mpr-map-masked");
        SetDlgItemTextA(h,104,"Another");frame("mpr-map-mask-equivalent");
        key(VK_ESCAPE);
    } else CHECK(!"Map dialog did not cancel");
}
static void mpr_apply_script(HWND h,UINT why,UINT step)
{
    (void)why;CHECK(step==0);
    SetDlgItemTextA(h,102,"\\\\server\\share");SetDlgItemTextA(h,103,"owner");SetDlgItemTextA(h,104,"secret");
    SendMessageA(h,WM_COMMAND,IDOK,0);
    char password[128];CHECK(!GetDlgItemTextA(h,104,password,sizeof(password)));
}
static void mpr_browse_script(HWND h,UINT why,UINT step)
{
    (void)why;
    if(!step) { SetDlgItemTextA(h,102,"\\\\server");SendMessageA(h,WM_COMMAND,107,0); }
    else if(step==1) {
        CHECK(SendDlgItemMessageA(h,102,CB_GETCOUNT,0,0)==2);frame("mpr-browse");
        SendDlgItemMessageA(h,102,CB_SHOWDROPDOWN,0,0);key(VK_ESCAPE);
    } else CHECK(!"Browse dialog did not cancel");
}
static void mpr_disconnect_script(HWND h,UINT why,UINT step)
{
    (void)why;
    if(step==0) { frame("mpr-disconnect");SendMessageA(h,WM_COMMAND,IDOK,0); }
    else if(step==1) { char status[256];CHECK(GetDlgItemTextA(h,106,status,sizeof(status)));
        CHECK(strstr(status,"Close files"));frame("mpr-disconnect-busy");key(VK_ESCAPE); }
    else CHECK(!"Disconnect dialog did not cancel");
}
extern DWORD mpr_restore_dialog(HWND,const NETRESOURCEA *,DWORD,const char *);
static void mpr_restore_script(HWND h,UINT why,UINT step)
{
    (void)why;CHECK(!step);char name[128],drive[4],folder[128];
    CHECK(!IsWindowEnabled(GetDlgItem(h,101))&&!IsWindowEnabled(GetDlgItem(h,102)));
    CHECK(!IsWindowEnabled(GetDlgItem(h,105))&&!IsWindowEnabled(GetDlgItem(h,107)));
    CHECK(GetDlgItemTextA(h,101,drive,sizeof(drive))&&!strcmp(drive,"Z:"));
    CHECK(GetDlgItemTextA(h,102,folder,sizeof(folder))&&!strcmp(folder,"\\\\server\\share"));
    CHECK(GetDlgItemTextA(h,103,name,sizeof(name))&&!strcmp(name,"owner"));
    SetDlgItemTextA(h,104,"secret");CHECK(IsWindowEnabled(GetDlgItem(h,108))&&IsDlgButtonChecked(h,108)==1);
    CheckDlgButton(h,108,0);frame("mpr-restore");SendMessageA(h,WM_COMMAND,IDOK,0);
}
static void test_mpr_dialogs(void)
{
    u32_screen_w=800;u32_screen_h=600;
    HWND owner=owner_window("Network",WS_CAPTION|WS_SYSMENU,600,420);mpr_running=1;
    script(mpr_cancel_script);CHECK(WNetConnectionDialog(owner,1)==~0u&&!mpr_calls);
    script(mpr_apply_script);CHECK(!WNetConnectionDialog(owner,1)&&mpr_calls==1);
    script(mpr_browse_script);CHECK(WNetConnectionDialog(owner,1)==~0u&&mpr_calls==1);
    mpr_busy=1;script(mpr_disconnect_script);CHECK(WNetDisconnectDialog(owner,1)==~0u&&mpr_calls==2);
    NETRESOURCEA restore={.dwType=1,.lpLocalName="Z:",.lpRemoteName="\\\\server\\share"};
    mpr_expected=CIUKI_NETWORK_REMEMBER; /* the restore script clears the save box */
    script(mpr_restore_script);CHECK(!mpr_restore_dialog(owner,&restore,CONNECT_UPDATE_PROFILE,"owner")&&mpr_calls==3);
    script(0);mpr_running=0;CHECK(IsWindowEnabled(owner));DestroyWindow(owner);
}
