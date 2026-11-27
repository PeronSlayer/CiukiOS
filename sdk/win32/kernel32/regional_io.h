/* G24: NLS snapshots the same bounded settings file as native setlocale.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifdef W32_HOST_MODEL
void k32_regional_host(struct regional *) __attribute__((weak));
/* fx-gap61 w32r3: the host model stores SetLocaleInfo values through this hook (0 or a Win32 error). */
DWORD k32_regional_store_host(unsigned, const char *) __attribute__((weak));
static inline DWORD k32_regional_store(unsigned field, const char *value)
{ return k32_regional_store_host ? k32_regional_store_host(field, value) : 50; }
static inline void k32_regional(struct regional *r)
{ reg_defaults(r,0); if(k32_regional_host) k32_regional_host(r); reg_sanitize(r); }
#else
/* fx-gap61 w32r3: a value SetLocaleInfo handed to the desktop (CiukiRegionalSet of USER32) is
 * visible here at once, over the profile's file, until that file shows it too (the desktop saves
 * its settings a moment later) or K32_OVERLAY_MS have passed. */
#define K32_OVERLAY_MAX 8u
#define K32_OVERLAY_MS 5000u
static struct { int used; DWORD at; unsigned field; char value[REG_VALUE]; } k32_overlay[K32_OVERLAY_MAX];
extern DWORD W32API GetTickCount(void);
extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API LoadLibraryA(const char *);
extern BOOL W32API FreeLibrary(HANDLE);
extern void *W32API GetProcAddress(HANDLE, const char *);
static inline void k32_overlay_apply(struct regional *r)
{
  DWORD now = GetTickCount();
  for (unsigned i = 0; i < K32_OVERLAY_MAX; i++) {
    if (!k32_overlay[i].used) continue;
    if (now - k32_overlay[i].at > K32_OVERLAY_MS || reg_eq(r->value[k32_overlay[i].field], k32_overlay[i].value)) {
      k32_overlay[i].used = 0;
      continue;
    }
    reg_copy(r->value[k32_overlay[i].field], k32_overlay[i].value);
  }
}
static inline void k32_regional_forget(void);
static inline DWORD k32_regional_store(unsigned field, const char *value)
{
  HANDLE user = GetModuleHandleA("user32.dll");
  int loaded = 0;
  if (!user) { user = LoadLibraryA("user32.dll"); loaded = 1; }
  if (!user) return 1062;   /* ERROR_SERVICE_NOT_ACTIVE: no desktop connection to ask */
  BOOL (W32API *set)(DWORD, const char *) = (BOOL (W32API *)(DWORD, const char *))GetProcAddress(user, "CiukiRegionalSet");
  DWORD e = 120;
  if (set) e = set(field, value) ? 0 : (GetLastError() ? GetLastError() : 87);
  if (set && e == 0) {
    unsigned slot = 0;
    for (unsigned i = 0; i < K32_OVERLAY_MAX; i++)
      if (!k32_overlay[i].used || k32_overlay[i].field == field) { slot = i; break; } else if (k32_overlay[i].at < k32_overlay[slot].at) slot = i;
    k32_overlay[slot].used = 1; k32_overlay[slot].at = GetTickCount(); k32_overlay[slot].field = field;
    reg_copy(k32_overlay[slot].value, value);
    k32_regional_forget();   /* fx-b4inst: the next query reads the files again */
  }
  if (loaded) FreeLibrary(user);
  return e;
}
/* 1 when the file was read or is absent, 0 when reading failed. */
static int k32_regional_file(struct regional *r,const char *path)
{
  HANDLE file=CreateFileA(path,0x80000000u,7,0,3,0,0);
  if(file==K32_INVALID) return 1;
  char bytes[256],line[160]; unsigned used=0,total=0; int long_line=0,ok=1;
  for(;;) {
    DWORD got=0;
    if(!ReadFile(file,bytes,sizeof(bytes),&got,0)) { ok=0; break; }
    if(!got) break;
    total+=got; if(total>REG_FILE_MAX) { ok=0; break; }
    for(DWORD i=0;i<got;i++) {
      if(bytes[i]=='\n') {
        if(!long_line) { line[used]=0; reg_line(r,line); }
        used=0; long_line=0;
      } else if(used+1<sizeof(line)) line[used++]=bytes[i]; else long_line=1;
    }
  }
  if(ok && used && !long_line) { line[used]=0; reg_line(r,line); }
  CloseHandle(file);
  return ok;
}
/* fx-settings-save: the machine file gives the defaults and the user's
 * own Settings\desktop.cfg (Control Panel > Regional Settings) overrides
 * them, as HKCU\Control Panel\International overrides the defaults on
 * Windows (Windows 98 Resource Kit, Table 31.11); before, a Win32 program
 * saw only the machine file. */
static inline void k32_regional_files(struct regional *r)
{
  reg_defaults(r,0);
  /* C is the system volume even when a program changes its current drive. */
  if(!k32_regional_file(r,"C:\\system\\settings\\desktop.cfg")) reg_defaults(r,0);
  char own[224]; DWORD n=GetEnvironmentVariableA("USERPROFILE",own,sizeof(own)-24);
  if(n && n<sizeof(own)-24) {
    static const char leaf[]="\\Settings\\desktop.cfg";
    for(unsigned i=0;i<sizeof(leaf);i++) own[n+i]=leaf[i];
    struct regional machine=*r;
    if(!k32_regional_file(r,own)) *r=machine;
  }
}
/* fx-b4inst: what the two files said is kept in the process for K32_REGIONAL_FRESH_MS.
 * Windows answers a locale query from memory: GetUserDefaultLCID "Returns the locale identifier for the user
 * default locale" (Microsoft Learn), a value KERNEL32 holds (Wine 10.0 dlls/kernelbase/locale.c: `static LCID
 * user_lcid;`, set once in init_locale), and the user's overrides of HKCU\Control Panel\International are read
 * from the registry once and kept (same file, struct registry_entry: `enum { NOT_CACHED, CACHED, MISSING }
 * status; WCHAR data[80];`, locale_return_reg_string). Here every query opened and read the machine file and
 * asked for the user's, also GetThreadLocale, GetUserDefaultLCID and every call that resolves
 * LOCALE_USER_DEFAULT (CompareString, LCMapString, GetLocaleInfo, the date and number formats). A Delphi
 * program asks for its thread's locale in every string comparison: Ghost Installer Studio made about 170 such
 * queries a second (acceptance run 447c5901, image f0ef0899: `[win32] file-fail ... Settings\desktop.cfg ...
 * repeated=336` every 2 s, 1,350 opens and 1,600 reads per 4 s, 66 % of the processor), 70 s between its
 * splash screen and its first window and 12 s to build its language dialog.
 * The snapshot is the files' content; the SetLocaleInfo overlay and the checks are applied to each answer as
 * before. A value changed in the Control Panel reaches a running program at its next query after the
 * interval (the desktop writes the profile's file a moment after the change, as the overlay above already
 * assumes), a value the program sets itself at once (the overlay; k32_regional_store also drops the snapshot).
 * Two threads that ask together both read the files; neither waits for the other. */
#define K32_REGIONAL_FRESH_MS 250u
static struct { int busy, valid; DWORD at; struct regional files; } k32_regional_kept;
static inline int k32_regional_take(void)
{ return !__atomic_exchange_n(&k32_regional_kept.busy,1,__ATOMIC_ACQUIRE); }
static inline void k32_regional_give(void)
{ __atomic_store_n(&k32_regional_kept.busy,0,__ATOMIC_RELEASE); }
/* Never waits: a snapshot another thread is storing at this instant may stay for one interval. */
static inline void k32_regional_forget(void)
{
  int held=k32_regional_take();
  __atomic_store_n(&k32_regional_kept.valid,0,__ATOMIC_RELEASE);
  if(held) k32_regional_give();
}
static inline void k32_regional(struct regional *r)
{
  DWORD saved=GetLastError(), now=GetTickCount();
  int kept=0;
  if(k32_regional_take()) {
    if(k32_regional_kept.valid && (DWORD)(now-k32_regional_kept.at)<K32_REGIONAL_FRESH_MS) { *r=k32_regional_kept.files; kept=1; }
    k32_regional_give();
  }
  if(!kept) {
    k32_regional_files(r);
    if(k32_regional_take()) {
      k32_regional_kept.files=*r; k32_regional_kept.at=now; k32_regional_kept.valid=1;
      k32_regional_give();
    }
  }
  k32_overlay_apply(r);
  reg_sanitize(r); SetLastError(saved);
}
#endif

/* fx-l10n: the UI language (docs/design/localization.md 5.4). Windows keeps
 * it apart from the regional formats: the user's choice (the profile's
 * Settings\desktop.cfg, ui_language=), else the machine default
 * (C:\system\settings\desktop.cfg), else English. 1 = Italian. */
#include "../../libciuki/intl_model.h"
#ifdef W32_HOST_MODEL
int k32_ui_language_host(int system) __attribute__((weak));
static inline int k32_ui_language(int system)
{ return k32_ui_language_host ? k32_ui_language_host(system) : 0; }
#else
static inline int k32_cfg_language(const char *path)
{
  HANDLE file=CreateFileA(path,0x80000000u,7,0,3,0,0);
  if(file==K32_INVALID) return -1;
  char local[4096]; unsigned used=0; int found=-1, ok=1;
  for(;;) {
    DWORD got=0;
    if(!ReadFile(file,local+used,(DWORD)(sizeof(local)-used),&got,0)) { ok=0; break; }
    if(!got) break;
    used+=got;
    if(used==sizeof(local)) {     /* keep the last partial line, scan the complete ones */
      unsigned cut=used; while(cut && local[cut-1]!='\n') cut--;
      if(!cut) { ok=0; break; }   /* a 4 KiB line is not a settings line */
      int id=cim_cfg_language(local,cut); if(id>=0) found=id;
      for(unsigned i=cut;i<used;i++) local[i-cut]=local[i];
      used-=cut;
    }
  }
  if(ok && used) { int id=cim_cfg_language(local,used); if(id>=0) found=id; }
  CloseHandle(file);
  return ok ? found : -1;
}
static inline int k32_ui_language(int system)
{
  /* Read once per process (FindResource asks on every call); like Windows,
   * a new choice applies to programs started after it. */
  static volatile int cached[2]={-1,-1};
  if(cached[!!system]>=0) return cached[!!system];
  DWORD saved=GetLastError(); int id=-1;
  if(!system) {
    char root[200]; DWORD n=GetEnvironmentVariableA("USERPROFILE",root,sizeof(root)-24);
    if(n && n<sizeof(root)-24) {
      static const char leaf[]="\\Settings\\desktop.cfg";
      for(unsigned i=0;i<sizeof(leaf);i++) root[n+i]=leaf[i];
      id=k32_cfg_language(root);
    }
  }
  if(id<0) id=k32_cfg_language("C:\\system\\settings\\desktop.cfg");
  SetLastError(saved);
  cached[!!system]=id==1;
  return id==1;
}
#endif
