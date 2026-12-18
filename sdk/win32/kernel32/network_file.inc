/* Windows 9x file opens ask the user-mode network provider to authenticate
 * before retrying an open which failed without creating a handle.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/mpr.h>
#include <ciuki/dosdevice.h>
extern HANDLE W32API LoadLibraryA(const char *) __attribute__((weak));
extern HANDLE W32API GetModuleHandleA(const char *) __attribute__((weak));
extern void *W32API GetProcAddress(HANDLE,const char *) __attribute__((weak));
static void *file_network_proc(const char *dll,const char *name)
{
  HANDLE module=GetModuleHandleA ? GetModuleHandleA(dll) : 0;
  if(!module && LoadLibraryA)module=LoadLibraryA(dll);
  return module && GetProcAddress ? GetProcAddress(module,name) : 0;
}
/* fx-cfgloss round 2 (review r1 #9): PRN and LPT1-LPT3 in every form
 * Windows reads as the port (PRN, LPT1:, lpt1.txt, C:\x\LPT2, \\.\LPT1) go
 * to the port's capture, one classifier with the kernel (ciuki/dosdevice.h).
 * A name in a missing folder is no port: the kernel answers it
 * ERROR_PATH_NOT_FOUND. port receives "LPTn". */
static int file_lpt(const char *s,char port[5])
{
  struct ciuki_dos_device d;
  if (!ciuki_dos_device_name(s,&d) || d.kind!=CIUKI_DOSDEV_LPT || d.unit>3) return 0;
  if (!d.device_path && d.offset) {
    char folder[260];
    if (d.offset>=sizeof(folder)) return 0;
    w32_copy(folder,s,d.offset);
    folder[d.offset]=0;
    DWORD attributes=GetFileAttributesA(folder);
    if (attributes==~0u || !(attributes&0x10u)) return 0;
  }
  w32_copy(port,"LPT1",5);
  port[3]=(char)('0'+d.unit);
  return 1;
}
static int file_captured(const char *name,char remote[778])
{
  char port[5];
  if (!file_lpt(name,port)) return 0;
  BOOL(W32API *get)(const char *,char *,DWORD)=file_network_proc("gdi32.dll","CiukiPrinterPortCaptureA");
  return get && get(port,remote,778);
}
static int file_drive_name(const char *name)
{ return name&&name[0]&&name[1]==':'&&(name[2]=='\\'||name[2]=='/'||!name[2]); }
static DWORD file_drive_state(const char *name)
{
  DWORD(W32API *get)(const char *,char *,DWORD *)=file_network_proc("mpr.dll","WNetGetConnectionA");
  if(!get)return 2250;
  char drive[3]={name[0],':',0},remote[1040];DWORD n=sizeof(remote);return get(drive,remote,&n);
}
static DWORD file_restore_drive(const char *name)
{
  DWORD(W32API *restore)(HWND,const char *)=file_network_proc("mpr.dll","WNetRestoreConnectionA");
  char drive[3]={name[0],':',0};return restore?restore(0,drive):5;
}
/* Restore a known disconnected drive before attempting the open. A lost
 * OPEN reply may already have created/truncated a file and must not replay. */
static DWORD file_prepare_drive(const char *name)
{ return file_drive_name(name)&&file_drive_state(name)==1201?file_restore_drive(name):0; }
static DWORD file_authenticate(const char *name,DWORD access)
{
  if (!name) return 5;
  if(file_drive_name(name))return file_drive_state(name)==1201?file_restore_drive(name):5;
  if (!((name[0]=='\\'||name[0]=='/') && name[1]==name[0])) return 5;
  if((name[2]=='.'||name[2]=='?')&&(name[3]=='\\'||name[3]=='/'))return 5;
  char root[778];unsigned n=2;root[0]=root[1]='\\';
  while (name[n] && name[n]!='\\' && name[n]!='/') { root[n]=name[n];n++;if(n+1==sizeof(root))return 206; }
  if (n==2 || !name[n]) return 5;
  root[n++]='\\';unsigned share=n;
  while (name[n] && name[n]!='\\' && name[n]!='/') { root[n]=name[n];n++;if(n+1==sizeof(root))return 206; }
  if(n==share)return 5;root[n]=0;
  NETRESOURCEA resource={.dwType=!name[n]&&(access&0x40000000u)?RESOURCETYPE_PRINT:RESOURCETYPE_DISK,.lpRemoteName=root};
  DWORD(W32API *add)(HWND,const NETRESOURCEA *,const char *,const char *,DWORD)=file_network_proc("mpr.dll","WNetAddConnection3A");
  return add ? add(0,&resource,0,0,CONNECT_INTERACTIVE) : 5;
}
