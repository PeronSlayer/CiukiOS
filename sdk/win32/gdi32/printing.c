/* Shared native spool producer and scalar printer DCs. No Windows driver DLLs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../apps/libprint/print.h"
#include "../../../apps/libprint/areatest_root.h"
#include "internal.h"
#include "../../../apps/libprint/owner.h"
#include "../../../apps/libprint/details.h"
#include "../../../apps/libprint/port.h"
#include "../../../apps/libprint/drvtech.h"   /* fx-pointprint c30 */
int gdi_printer_prompt(DWORD,const char *,struct cp_page *,unsigned);
#include <w32/printing.h>
#include <w32/server.h>
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
#define IMPORT __declspec(dllimport)
#else
#define IMPORT extern
#endif
IMPORT void *W32API CreateFileA(const char *, DWORD, DWORD, void *, DWORD,
                                DWORD, void *);
IMPORT BOOL W32API ReadFile(void *, void *, DWORD, DWORD *, void *);
IMPORT BOOL W32API WriteFile(void *, const void *, DWORD, DWORD *, void *);
IMPORT BOOL W32API CloseHandle(void *);
IMPORT BOOL W32API FlushFileBuffers(void *);
IMPORT BOOL W32API CreateDirectoryA(const char *, void *);
IMPORT BOOL W32API RemoveDirectoryA(const char *);
IMPORT BOOL W32API DeleteFileA(const char *);
IMPORT BOOL W32API MoveFileA(const char *, const char *);
IMPORT DWORD W32API GetLastError(void);
IMPORT DWORD W32API GetCurrentProcessId(void);
IMPORT DWORD W32API GetTickCount(void);
IMPORT void W32API GetSystemTime(W32_PRINT_TIME *);
IMPORT DWORD W32API GetFullPathNameA(const char *, DWORD, char *, char **);
IMPORT DWORD W32API GetEnvironmentVariableA(const char *, char *, DWORD); /* sec-user-05 */
IMPORT void *W32API LoadLibraryA(const char *);
IMPORT void *W32API GetProcAddress(void *, const char *);
#define BAD_FILE ((void *)(intptr_t)-1)
#define HANDLES 16u
struct printer_handle {
  unsigned used, generation, index, page, failed, emf;
  struct cp_printer printer;
  struct cp_job job;
  void *file;
  struct cp_details details;
};
struct printer_dc {
  void *handle;
  unsigned width, height, pitch, size, page, document;
  char output[CP_PATH];
  char *text;
  unsigned columns, rows;
};
static struct printer_handle handles[HANDLES];
static int local_copy(char *out, unsigned cap, const char *in) {
  unsigned n = w32_strlen(in);
  if (n >= cap)
    return 0;
  w32_copy(out, in, n + 1);
  return 1;
}
static int fail(unsigned error) {
  SetLastError(error);
  return 0;
}
static int narrow(char *out, unsigned cap, const WCHAR *in) {
  unsigned i = 0;
  if (in)
    for (; i + 1 < cap && in[i]; i++) {
      int c = gdi_cp1252_ansi(in[i]);
      if (c < 0)
        return fail(1113);
      out[i] = (char)c;
    }
  if (in && in[i])
    return fail(206);
  out[i] = 0;
  return 1;
}
static int copy_name(char *out, unsigned cap, const char *in) {
  if (!in)
    in = "";
  return local_copy(out, cap, in) ? 1 : fail(206);
}
static int output_path(char out[CP_PATH], const char *input) {
  out[0] = 0;
  if (!input || !*input)
    return 1;
  char full[260];
  DWORD n = GetFullPathNameA(input, sizeof(full), full, 0);
  if (!n)
    return 0;
  if (n >= sizeof(full))
    return fail(206);
  if (n < 3 || full[1] != ':' || (full[2] != '/' && full[2] != '\\'))
    return fail(123);
  unsigned at = 0;
  char drive = full[0];
  if (drive >= 'a' && drive <= 'z')
    drive -= 32;
  if (drive < 'A' || drive > 'Z')
    return fail(15);
  if (drive != 'C') {
    local_copy(out, CP_PATH, "/mnt/X");
    out[5] = drive;
    at = 6;
  }
  for (unsigned i = 2; i < n; i++) {
    DWORD ch = gdi_cp1252_unicode((uint8_t)full[i]);
    if (ch == '\\')
      ch = '/';
    unsigned count = ch < 128 ? 1 : ch < 2048 ? 2 : 3;
    if (at + count >= CP_PATH)
      return fail(206);
    if (count == 1)
      out[at++] = (char)ch;
    else if (count == 2) {
      out[at++] = (char)(0xc0 | (ch >> 6));
      out[at++] = (char)(0x80 | (ch & 63));
    } else {
      out[at++] = (char)(0xe0 | (ch >> 12));
      out[at++] = (char)(0x80 | ((ch >> 6) & 63));
      out[at++] = (char)(0x80 | (ch & 63));
    }
  }
  out[at] = 0;
  return 1;
}
static int io_write(void *file, const void *p, DWORD n) {
  DWORD put = 0;
  return WriteFile(file, p, n, &put, 0) && put == n;
}
static int read_record(const char *path, void *out, DWORD size) {
  void *f = CreateFileA(path, 0x80000000u, 3, 0, 3, 0, 0);
  if (f == BAD_FILE)
    return 0;
  DWORD got = 0;
  int ok = ReadFile(f, out, size, &got, 0) && got == size;
  CloseHandle(f);
  return ok;
}
/* fx-bc-w32q round 5: the printer sections of WIN.INI. Windows 95/98 keep
 * every installed printer in WIN.INI as [Devices] name=driver,port and
 * [PrinterPorts] name=driver,port,15,45 (the transmission-retry and
 * device-not-selected timeouts), and the default one as [windows]
 * device=name,driver,port; 16-bit and older 32-bit programs, and Wine's
 * COMDLG32 tests, read them with GetProfileString (Microsoft Windows 98
 * Resource Kit, WIN.INI [windows] and [PrinterPorts]; Microsoft Learn,
 * "Printer Information in WIN.INI"; Wine 10.0 dlls/winspool.drv/info.c
 * set_devices_and_printerports writes the same entries for each printer
 * it loads). The driver is the module PRINTER_INFO_2/DRIVER_INFO name the
 * DEVNAMES of PrintDlg carry (driver_info: gdi32.dll). Synchronised from
 * the spooler configuration on each load (native Printers and other
 * processes can replace the shared record while this process runs); an
 * entry is written only when it differs, and entries of this driver whose
 * printer is gone are removed. */
#define PROFILE_DRIVER "gdi32.dll"
/* kernel32's profile functions, found as font.c finds them. */
static DWORD(W32API *profile_get)(const char *, const char *, const char *, char *, DWORD);
static BOOL(W32API *profile_put)(const char *, const char *, const char *);
static DWORD GetProfileStringA(const char *s, const char *k, const char *d, char *o, DWORD n) {
  if (!profile_get) {
    if (n)
      o[0] = 0;
    return 0;
  }
  return profile_get(s, k, d, o, n);
}
static BOOL WriteProfileStringA(const char *s, const char *k, const char *v) {
  return profile_put ? profile_put(s, k, v) : 0;
}
static void profile_entry(const char *section, const char *key, const char *value) {
  char now[CP_PATH + 96];
  GetProfileStringA(section, key, "", now, sizeof(now));
  if (value ? w32_stricmp(now, value) : now[0] != 0)
    WriteProfileStringA(section, key, value);
}
static void profile_join(char *out, unsigned cap, const char *a, const char *b, const char *c) {
  unsigned n = 0;
  const char *parts[3] = {a, b, c};
  for (unsigned k = 0; k < 3; k++) {
    if (!parts[k])
      continue;
    if (k && n + 1 < cap)
      out[n++] = ',';
    for (const char *s = parts[k]; *s && n + 1 < cap; s++)
      out[n++] = *s;
  }
  out[n] = 0;
}
static int profile_ours(const char *value) {
  const char *driver = PROFILE_DRIVER;
  while (*driver && *value && (*driver | 32) == (*value | 32)) {
    driver++;
    value++;
  }
  return !*driver && *value == ',';
}
static void profile_lookup(void) {
  void *k = LoadLibraryA("kernel32.dll");
  if (k) {
    *(void **)&profile_get = GetProcAddress(k, "GetProfileStringA");
    *(void **)&profile_put = GetProcAddress(k, "WriteProfileStringA");
  }
}
static void profile_sync(const struct cp_config *c) {
  if (!c)
    return;
  if (!profile_get || !profile_put) {
    gdi_outside_lock(profile_lookup); /* fx-hltrain round 2 */
    if (!profile_get || !profile_put)
      return;
  }
  char line[CP_PATH + 96];
  for (unsigned i = 0; i < CP_PRINTERS; i++) {
    const struct cp_printer *p = &c->printers[i];
    if (!p->present || !p->name[0])
      continue;
    profile_join(line, sizeof(line), PROFILE_DRIVER, p->port, 0);
    profile_entry("Devices", p->name, line);
    profile_join(line, sizeof(line), PROFILE_DRIVER, p->port, "15,45");
    profile_entry("PrinterPorts", p->name, line);
  }
  /* Entries of this driver for printers no longer configured. */
  static const char *const sections[2] = {"Devices", "PrinterPorts"};
  char *keys = gdi_alloc(4096);
  for (unsigned s = 0; keys && s < 2; s++) {
    DWORD n = GetProfileStringA(sections[s], 0, "", keys, 4096);
    for (DWORD at = 0; at < n && keys[at];) {
      const char *key = keys + at;
      DWORD len = 0;
      while (key[len])
        len++;
      int known = 0;
      for (unsigned i = 0; i < CP_PRINTERS; i++)
        if (c->printers[i].present && !w32_stricmp(c->printers[i].name, key))
          known = 1;
      GetProfileStringA(sections[s], key, "", line, sizeof(line));
      if (!known && profile_ours(line))
        WriteProfileStringA(sections[s], key, 0);
      at += len + 1;
    }
  }
  if (keys)
    gdi_free(keys, 4096);
  const struct cp_printer *d = &c->printers[c->default_printer];
  if (d->present && d->name[0]) {
    profile_join(line, sizeof(line), d->name, PROFILE_DRIVER, d->port);
    profile_entry("windows", "device", line);
  } else {
    GetProfileStringA("windows", "device", "", line, sizeof(line));
    const char *driver = line;
    while (*driver && *driver != ',')
      driver++;
    if (*driver && profile_ours(driver + 1))
      profile_entry("windows", "device", 0);
  }
}
static int areatest_print_root(char out[200]) {
  DWORD n=GetEnvironmentVariableA("CIUKI_AREATEST_PRINT_ROOT",out,200);
  return n && n<200 && cp_areatest_root_valid(out);
}
static int printer_config_read(const char *leaf,void *data,DWORD size) {
  char root[200],path[240];
  if(!areatest_print_root(root))local_copy(root,sizeof(root),CP_ROOT);
  local_copy(path,sizeof(path),root);
  unsigned n=w32_strlen(path);local_copy(path+n,sizeof(path)-n,leaf);
  return read_record(path,data,size);
}
/* Regional paper remains independent of the UI language and driver binding. */
static int locale_info_looked;
static int(W32API *locale_info)(DWORD,DWORD,char *,int);
static void locale_info_lookup(void){
  void *kernel=LoadLibraryA("kernel32.dll");
  if(kernel)*(void **)&locale_info=GetProcAddress(kernel,"GetLocaleInfoA");
  locale_info_looked=1;
}
static void regional_paper(struct cp_page *page) {
  char value[16]={0};
  if(!locale_info_looked)gdi_outside_lock(locale_info_lookup); /* fx-hltrain round 2 */
  int a4=locale_info && locale_info(0x400,0x100a,value,sizeof(value))>1 && value[0]=='9' && !value[1];
  page->width=a4?595:612;page->height=a4?842:792;
}
static int config_lock(int user);
static void config_unlock(int user);
static BOOL save_side(int user,const struct cp_config_file *f);
static void job_root(char out[200]);
/* fx-pointprint continuation 19: the user's side of the printer list (<queue>/connections, print.h struct cp_config_file) lives in
 * the session's own queue folder, next to its jobs. */
static int user_config_read(const char *leaf,void *data,DWORD size) {
  char root[200],path[240];
  job_root(root);
  local_copy(path,sizeof(path),root);
  unsigned n=w32_strlen(path);local_copy(path+n,sizeof(path)-n,leaf);
  return read_record(path,data,size);
}
static int printers_valid(const struct cp_printer *list,unsigned count) {
  for (unsigned i = 0; i < count; i++) {
    const struct cp_printer *p = &list[i];
    if (!p->present)
      continue;
    unsigned width = p->page.landscape ? p->page.height : p->page.width;
    unsigned height = p->page.landscape ? p->page.width : p->page.height;
    if (p->driver > CP_PCL || p->name[63] || p->port[CP_PATH - 1] ||
        p->page.width < 144 || p->page.height < 144 || p->page.width > 2448 ||
        p->page.height > 2448 || p->page.landscape > 1 || !p->page.copies ||
        p->page.copies > 99 || p->page.left >= width ||
        p->page.right >= width - p->page.left || p->page.top >= height ||
        p->page.bottom >= height - p->page.top ||
        (p->page.last && p->page.last < p->page.first))
      return 0;
  }
  return 1;
}
/* One stored side with the native writer's recovery rule (.bak/.tmp): 1 loaded, 0 failed with the last error set. */
static int side_read(int user,const char *name,struct cp_config_file *f) {
  char leaf[40];
  unsigned n=w32_strlen(name);
  if(n+8>sizeof(leaf))return fail(206);
  leaf[0]='/';local_copy(leaf+1,sizeof(leaf)-1,name);
  int (*get)(const char *,void *,DWORD)=user?user_config_read:printer_config_read;
  int loaded=get(leaf,f,sizeof(*f));
  if (!loaded && GetLastError() == 2) {
    char bak[48],tmp[48];
    local_copy(bak,sizeof(bak),leaf);local_copy(bak+n+1,sizeof(bak)-n-1,".bak");
    local_copy(tmp,sizeof(tmp),leaf);local_copy(tmp+n+1,sizeof(tmp)-n-1,".tmp");
    if(get(bak,f,sizeof(*f))){
      /* Native record replacement keeps the previous complete configuration. */
      if (!get(tmp,f,sizeof(*f)))
        get(bak,f,sizeof(*f));
      loaded = 1;
    }
  }
  return loaded;
}
/* Migrate one stored side. locked is -1 with neither lock held, else the side the caller owns. */
static int paper_read(int user,struct cp_config_file *f,int locked) {
  int migrate=0;
  for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++)migrate|=cp_paper_migrate(&f->printers[i]);
  char root[200];int isolated=areatest_print_root(root);
  if(migrate && locked<0 && !isolated){
    if(config_lock(user)){
      int ok=side_read(user,user?"connections":"printers",f);
      if(ok && (f->magic!=(user?CP_USER_MAGIC:CP_CONFIG_MAGIC) || f->version!=1 ||
         (user ? (f->default_printer!=CP_NO_SLOT && f->default_printer>=CP_PRINTERS) : f->default_printer>=CP_MACHINE_PRINTERS) ||
         !printers_valid(f->printers,CP_MACHINE_PRINTERS)))ok=fail(13);
      if(ok)ok=paper_read(user,f,user);
      DWORD error=GetLastError();config_unlock(user);SetLastError(error);return ok;
    }
    if(GetLastError()!=5 && GetLastError()!=19)return 0;
  }
  for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++)if(f->printers[i].present&CP_PAPER_AUTO)regional_paper(&f->printers[i].page);
  if(!printers_valid(f->printers,CP_MACHINE_PRINTERS))return fail(13);
  if(migrate && locked==user && !isolated && !save_side(user,f) && GetLastError()!=5 && GetLastError()!=19)return 0;
  return 1;
}
static struct cp_config *config_read(int locked) {

  struct cp_config *c = gdi_alloc(sizeof(*c));
  struct cp_config_file *sides = gdi_alloc(2 * sizeof(*sides));
  if (!c || !sides) {
    if(c)gdi_free(c,sizeof(*c));
    if(sides)gdi_free(sides,2*sizeof(*sides));
    fail(8);
    return 0;
  }
  struct cp_config_file *m=sides,*u=sides+1;
  int bad = 0;
  if (!side_read(0,"printers",m) || m->magic != CP_CONFIG_MAGIC || m->version != 1 ||
      m->default_printer >= CP_MACHINE_PRINTERS)
    bad = 1801;
  else {
    int any = 0;
    for (unsigned i = 0; i < CP_MACHINE_PRINTERS; i++)
      any |= m->printers[i].present;
    if (!m->printers[m->default_printer].present && any)
      bad = 1801;
  }
  int has_user = 0;
  if (!bad) {
    if (side_read(1,"connections",u)) {
      if (u->magic != CP_USER_MAGIC || u->version != 1 ||
          (u->default_printer != CP_NO_SLOT && u->default_printer >= CP_PRINTERS))
        bad = 1801;
      has_user = 1;
    } else if (GetLastError() != 2 && GetLastError() != 3) {
      bad = 1801;   /* an unreadable record is not an empty list */
    }
  }
  if (!bad && (!printers_valid(m->printers,CP_MACHINE_PRINTERS) || (has_user && !printers_valid(u->printers,CP_USER_PRINTERS))))
    bad = 13;
  if (bad) {
    gdi_free(c, sizeof(*c));
    gdi_free(sides, 2 * sizeof(*sides));
    fail(bad);
    return 0;
  }
  if(!paper_read(0,m,locked) || (has_user && !paper_read(1,u,locked))){
    gdi_free(c,sizeof(*c));gdi_free(sides,2*sizeof(*sides));return 0;
  }
  cp_view_merge(c, m, has_user ? u : 0);
  gdi_free(sides, 2 * sizeof(*sides));
  char test_root[200];
  if(!areatest_print_root(test_root))profile_sync(c);
  return c;
}
static struct cp_config *config_load(void) { return config_read(-1); }
/* fx-pointprint continuation 18: a printer bound to an external (Point and Print) driver. The print path of this layer is the
 * native one (no driver DLLs), so GDI output and EMF jobs for such a printer wait for a driver host: they fail with
 * ERROR_UNKNOWN_PRINTER_DRIVER (1797). RAW jobs, OpenPrinter and the other calls are unaffected. The file is
 * <config>/pointprint.bind (apps/libprint/binding.h); a damaged file also refuses (the binding is unknown). */
static int slot_is_user(unsigned slot) { return slot >= CP_MACHINE_PRINTERS; }
static int bind_path(char out[240],int user) {
  char root[200];
  if(user)job_root(root);else if(!areatest_print_root(root))local_copy(root,sizeof(root),CP_ROOT);
  local_copy(out,240,root);
  unsigned n=w32_strlen(out);local_copy(out+n,240-n,"/" CP_BIND_FILE);
  return 1;
}
/* The file's bytes (a missing file is empty): 0 failure, else 1; *n set. buf holds CP_BIND_BYTES+1. */
static int bind_read(char *buf,size_t *n,int user) {
  char path[240];bind_path(path,user);*n=0;
  void *f=CreateFileA(path,0x80000000u,3,0,3,0,0);
  if(f==BAD_FILE){
    DWORD e=GetLastError();
    if(e==2 || e==3)return 1;
    return 0;
  }
  DWORD got=0,total=0;int ok=1;
  while(ok){
    ok=ReadFile(f,buf+total,CP_BIND_BYTES+1-total,&got,0);
    if(!ok || !got)break;
    total+=got;
    if(total>CP_BIND_BYTES){ok=0;fail(13);break;}
  }
  CloseHandle(f);*n=total;return ok;
}
static int printer_binding(unsigned index,const char *name,struct cp_binding *b) {
  char *buf=gdi_alloc(CP_BIND_BYTES+1);
  if(!buf)return -1;
  size_t n=0;
  int r=bind_read(buf,&n,slot_is_user(index)) ? cp_bind_lookup(buf,n,index,name,b) : -1;
  gdi_free(buf,CP_BIND_BYTES+1);
  return r<0 ? -1 : r==0;
}
static int printer_bound(unsigned index,const char *name) { struct cp_binding b; return printer_binding(index,name,&b); }
/* fx-pointprint c30: the cached PostScript answer of the bound generation (apps/libprint/drvtech.h), in the user's queue
 * folder where the render mode writes it: 1 PostScript, 0 not PostScript, -1 unknown. */
static int tech_cached(const struct cp_binding *b) {
  char root[200],path[240];job_root(root);local_copy(path,sizeof(path),root);
  unsigned n=w32_strlen(path);local_copy(path+n,sizeof(path)-n,"/" CP_TECH_FILE);
  void *f=CreateFileA(path,0x80000000u,3,0,3,0,0);
  if(f==BAD_FILE)return -1;
  char *buf=gdi_alloc(CP_TECH_BYTES);
  DWORD got=0,total=0;int ok=buf!=0;
  while(ok && total<CP_TECH_BYTES && ReadFile(f,buf+total,CP_TECH_BYTES-total,&got,0) && got)total+=got;
  CloseHandle(f);
  int r=ok && total<CP_TECH_BYTES ? cp_tech_lookup(buf,total,b->digest,b->model) : -1;
  if(buf)gdi_free(buf,CP_TECH_BYTES);
  return r;
}
/* The binding of a slot ends with its printer (DeletePrinter) or before another printer takes the slot (AddPrinter). */
static void bind_drop(unsigned slot) {
  char *buf=gdi_alloc(CP_BIND_BYTES+1),*out=gdi_alloc(CP_BIND_BYTES+CP_BIND_LINE);
  if(buf && out){
    size_t n=0;int overflow=0;
    int user=slot_is_user(slot);
    if(bind_read(buf,&n,user) && n){
      size_t o=cp_bind_filter(buf,n,slot,0,out,CP_BIND_BYTES+CP_BIND_LINE,&overflow);
      char path[240],tmp[250],bak[250];bind_path(path,user);
      local_copy(tmp,sizeof(tmp),path);local_copy(tmp+w32_strlen(tmp),sizeof(tmp)-w32_strlen(tmp),".tmp");
      local_copy(bak,sizeof(bak),path);local_copy(bak+w32_strlen(bak),sizeof(bak)-w32_strlen(bak),".bak");
      if(!overflow){
        if(!o){DeleteFileA(path);DeleteFileA(bak);DeleteFileA(tmp);}
        else{
          void *f=CreateFileA(tmp,0x40000000u,0,0,2,0,0);
          if(f!=BAD_FILE){
            int ok=io_write(f,out,(DWORD)o) && FlushFileBuffers(f);
            if(!CloseHandle(f))ok=0;
            if(ok){DeleteFileA(bak);if(MoveFileA(path,bak) || GetLastError()==2 || GetLastError()==3){if(MoveFileA(tmp,path))DeleteFileA(bak);}}
            else DeleteFileA(tmp);
          }
        }
      }
    }
  }
  if(buf)gdi_free(buf,CP_BIND_BYTES+1);
  if(out)gdi_free(out,CP_BIND_BYTES+CP_BIND_LINE);
}
static int select_printer(const struct cp_config *c, const char *name) {
  if (!name || !*name)
    return c->printers[c->default_printer].present ? (int)c->default_printer
                                                   : -1;
  for (unsigned i = 0; i < CP_PRINTERS; i++)
    if (c->printers[i].present && (!w32_stricmp(name, c->printers[i].name) || !w32_stricmp(name,c->printers[i].port)))
      return (int)i;
  return -1;
}
/* sec-user-05 (user-security-contract.md 8.2; sec-k05 open item): a profile
 * session's jobs go to its own queue, <USERPROFILE>\Settings\Spool, which
 * that session's native worker services (apps/libprint/print.c); the printer
 * configuration stays the machine's CP_ROOT. Without a profile the machine
 * queue CP_ROOT remains. */
static void job_root(char out[200]) {
  if(areatest_print_root(out))return;
  char profile[160];
  DWORD n = GetEnvironmentVariableA("USERPROFILE", profile, sizeof(profile));
  int valid = n >= 4 && n < sizeof(profile) - 16 && profile[1] == ':' &&
              (profile[2] == '\\' || profile[2] == '/');
  for (DWORD i = 0; valid && i + 1 < n; i++)
    if (profile[i] == '.' && profile[i + 1] == '.')
      valid = 0;
  if (!valid) {
    local_copy(out, 200, CP_ROOT);
    return;
  }
  local_copy(out, 200, profile);
  local_copy(out + n, 200 - n, "/Settings/Spool");
}
static void job_path(char *out, unsigned id, const char *leaf) {
  char root[200], slot[] = "/j000";
  job_root(root);
  slot[2] = (char)('0' + id / 100);
  slot[3] = (char)('0' + id / 10 % 10);
  slot[4] = (char)('0' + id % 10);
  unsigned at = w32_strlen(root);
  local_copy(out, 300, root);
  local_copy(out + at, 300 - at, slot);
  at += sizeof(slot) - 1;
  if (leaf) {
    local_copy(out + at, 300 - at, "/");
    local_copy(out + at + 1, 300 - at - 1, leaf);
  }
}
static void producer_owner(struct cp_owner *pid){
  w32_fill(pid,0,sizeof(*pid));pid->pid=GetCurrentProcessId();pid->magic=CP_OWNER_MAGIC;
    struct {struct w32r_request h;char empty[2];} request={.h={.version=W32R_VERSION,.op=W32R_PROCESS_OWNER,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply reply;DWORD used=0;
    if(!w32_server_exchange(&request,sizeof(request.h)+2,&reply,sizeof(reply),&used) &&
       used==sizeof(reply) && reply.version==W32R_VERSION && !reply.error && reply.key==pid->pid && reply.disposition){
      char digits[10];unsigned count=0,epoch=reply.disposition;
      do{digits[count++]=(char)('0'+epoch%10);epoch/=10;}while(epoch);
      local_copy(pid->boot,sizeof(pid->boot),"boot-");for(unsigned i=0;i<count;i++)pid->boot[5+i]=digits[count-i-1];
    }
}
static void notify_worker(void){
  char test_root[200];if(areatest_print_root(test_root))return;
  DWORD saved=GetLastError(),used=0;
  struct {struct w32r_request h;char empty[2];} request={.h={.version=W32R_VERSION,.op=W32R_PRINT_NOTIFY,.path_bytes=1,.name_bytes=1}};
  struct w32r_reply reply;(void)w32_server_exchange(&request,sizeof(request.h)+2,&reply,sizeof(reply),&used);SetLastError(saved);
}
/* The profile queue and its Settings parent exist before a slot is made. */
static void job_queue_ready(void) {
  char root[200];
  job_root(root);
  unsigned n = w32_strlen(root);
  if (n > 6 && !w32_stricmp(root + n - 6, "/Spool")) {
    root[n - 6] = 0;
    CreateDirectoryA(root, 0);
    root[n - 6] = '/';
  }
  CreateDirectoryA(root, 0);
}
static struct printer_handle *lookup(void *h) {
  uintptr_t v = (uintptr_t)h;
  unsigned i = (unsigned)(v & 31u);
  if (!i || i > HANDLES || !handles[i - 1].used ||
      (v >> 5) != handles[i - 1].generation) {
    fail(6);
    return 0;
  }
  return &handles[i - 1];
}
BOOL W32API OpenPrinterA(char *name, void **out, void *defaults) {
  GDI_GUARD;
  (void)defaults;
  if (!out)
    return fail(87);
  *out = 0;
  struct cp_config *c = config_load();
  if (!c)
    return 0;
  int index = select_printer(c, name);
  if (index < 0) {
    gdi_free(c, sizeof(*c));
    return fail(1801);
  }
  for (unsigned i = 0; i < HANDLES; i++)
    if (!handles[i].used) {
      unsigned generation = handles[i].generation + 1;
      if (!generation || generation >= 0x4000000u)
        generation = 1;
      handles[i] = (struct printer_handle){.used = 1,
                                           .generation = generation,
                                           .index = (unsigned)index,
                                           .printer = c->printers[index]};
      *out = (void *)(uintptr_t)((generation << 5) | (i + 1));
      gdi_free(c, sizeof(*c));
      return 1;
    }
  gdi_free(c, sizeof(*c));
  return fail(8);
}
BOOL W32API OpenPrinterW(WCHAR *name, void **out, void *defaults) {
  char n[CP_PATH];
  if (!narrow(n, sizeof(n), name))
    return 0;
  return OpenPrinterA(n, out, defaults);
}
BOOL W32API AbortPrinter(void *handle) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if (h->file) {
    CloseHandle(h->file);
    h->file = 0;
  }
  if (h->job.id) {
    char path[300];
    const char *extra[] = {"owner", "type", "details"};
    for(unsigned i=0;i<3;i++){job_path(path,h->job.id,extra[i]);DeleteFileA(path);}
    job_path(path, h->job.id, "data");
    DeleteFileA(path);
    job_path(path, h->job.id, "job.tmp");
    DeleteFileA(path);
    job_path(path, h->job.id, 0);
    RemoveDirectoryA(path);
  }
  h->job = (struct cp_job){0};
  h->page = h->failed = 0;
  return 1;
}
BOOL W32API ClosePrinter(void *handle) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  AbortPrinter(handle);
  h->used = 0;
  return 1;
}
DWORD W32API StartDocPrinterA(void *handle, DWORD level, const void *info) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  const DOC_INFO_1A *d = info;
  if (!h)
    return 0;
  if (level != 1 || !d || h->job.id)
    return fail(87);
  int emf=d->pDatatype && !w32_stricmp(d->pDatatype,"EMF");
  if (d->pDatatype && w32_stricmp(d->pDatatype, "RAW") && !emf)
    return fail(1804);
  /* fx-pointprint c28: GDI output (EMF) of a printer bound to an installed Windows driver is rendered by that driver in the
   * spooler's driver host (apps/libprint/w16render.c), as Windows 98's spooler plays EMF through the printer driver; only an
   * unreadable binding (the driver is unknown) is refused. RAW data passes to the port unchanged. */
  if (emf && printer_bound(h->index, h->printer.name) < 0)
    return fail(1797);
  struct cp_job job = {.magic = CP_JOB_MAGIC,
                       .version = 1,
                       .printer = h->index,
                       .state = CP_QUEUED,
                       .page = h->printer.page};
  if (!copy_name(job.title, sizeof(job.title),
                 d->pDocName ? d->pDocName : "Document") ||
      !output_path(job.target, d->pOutputFile))
    return 0;
  char path[300];
  job_queue_ready(); /* sec-user-05 */
  for (unsigned id = 1; id <= CP_JOBS; id++) {
    job_path(path, id, 0);
    if (!CreateDirectoryA(path, 0)) {
      DWORD err = GetLastError();
      if (err != 183 && err != 80)
        return 0;
      continue;
    }
    job.id = id;
    h->job=job;h->emf=emf;
    w32_fill(&h->details,0,sizeof(h->details));h->details.magic=CP_DETAILS_MAGIC;
    W32_PRINT_TIME stamp;GetSystemTime(&stamp);w32_copy(h->details.submitted,&stamp,sizeof(stamp));
    DWORD len=GetEnvironmentVariableA("USERNAME",h->details.user,sizeof(h->details.user));
    if(!len || len>=sizeof(h->details.user))local_copy(h->details.user,sizeof(h->details.user),"User");
    len=GetEnvironmentVariableA("COMPUTERNAME",h->details.machine,sizeof(h->details.machine));
    if(!len || len>=sizeof(h->details.machine))local_copy(h->details.machine,sizeof(h->details.machine),"CiukiOS");
    job_path(path,id,"owner");
    void *owner=CreateFileA(path,0x40000000u,0,0,1,0,0);
    struct cp_owner pid;producer_owner(&pid);
    if(owner==BAD_FILE){AbortPrinter(handle);return 0;}
    int saved=io_write(owner,&pid,sizeof(pid)) && FlushFileBuffers(owner);
    if(!CloseHandle(owner))saved=0;
    if(saved && emf){
      job_path(path,id,"type");
      owner=CreateFileA(path,0x40000000u,0,0,1,0,0);
      if(owner==BAD_FILE)saved=0;
      else {saved=io_write(owner,"E",1) && FlushFileBuffers(owner);if(!CloseHandle(owner))saved=0;}
    }
    if(!saved){AbortPrinter(handle);return 0;}
    job_path(path, id, "data");
    h->file = CreateFileA(path, 0x40000000u, 0, 0, 1, 0, 0);
    h->job = job;
    if (h->file == BAD_FILE) {
      h->file = 0;
      AbortPrinter(handle);
      return 0;
    }
    return id;
  }
  return fail(61);
}
DWORD W32API StartDocPrinterW(void *h, DWORD level, const void *info) {
  const DOC_INFO_1W *d = info;
  if (!d)
    return fail(87);
  char title[CP_TITLE], output[CP_PATH], type[32];
  if (!narrow(title, sizeof(title), d->pDocName) ||
      !narrow(output, sizeof(output), d->pOutputFile) ||
      !narrow(type, sizeof(type), d->pDatatype))
    return 0;
  DOC_INFO_1A a = {d->pDocName ? title : 0, d->pOutputFile ? output : 0,
                   d->pDatatype ? type : 0};
  return StartDocPrinterA(h, level, &a);
}
BOOL W32API StartPagePrinter(void *handle) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if (!h->file || h->page || h->failed)
    return fail(1906);
  h->page = 1;
  return 1;
}
BOOL W32API EndPagePrinter(void *handle) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if (!h->page || h->failed)
    return fail(1906);
  h->page = 0;h->details.pages++;
  return 1;
}
BOOL W32API WritePrinter(void *handle, const void *data, DWORD bytes,
                         DWORD *written) {
  GDI_GUARD;
  if (written)
    *written = 0;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if (!written || (!data && bytes) || !h->file || h->failed)
    return fail(87);
  if (bytes > CP_MAX_BYTES - h->job.bytes) {
    h->failed = 1;
    return fail(112);
  }
  DWORD put = 0;
  int ok = WriteFile(h->file, data, bytes, &put, 0);
  h->job.bytes += put;
  *written = put;
  if (!ok || put != bytes) {
    h->failed = 1;
    return fail(29);
  }
  return 1;
}
/* fx-pointprint c29: PostScript printers as Windows 98 prints to them: "output to PostScript printers spools as
 * PostScript-language raw printer data" (Windows 98 Resource Kit ch. 11), produced by the driver while the application
 * prints. At EndDocPrinter the EMF of a printer bound to an installed driver is offered to that driver in this process's
 * session: the spooler program runs as a child in its render mode ("/System/printspool --render-postscript - <printer>
 * <EMF> <output> <title> <width> <height> <landscape>", apps/libprint/w16render.c cp_render_postscript_command), and only a
 * PostScript driver (GETTECHNOLOGY) renders. Exit 0 with output: the job becomes RAW (its data is the PostScript, the type
 * record goes). Any other outcome (3: not a PostScript driver; no process service; a failure) keeps the EMF, which the
 * spooler plays through the driver as before, so the job is never lost here. Bounded by 11 minutes (the render's own 10
 * plus a margin). */
struct w32_startup { DWORD cb; char *reserved, *desktop, *title; DWORD x, y, cx, cy, cx_chars, cy_chars, fill, flags;
                     uint16_t show, reserved2; void *reserved3, *in, *out, *err; };
struct w32_process_info { void *process, *thread; DWORD pid, tid; };
static void append(char *out, unsigned cap, const char *s) { unsigned n = w32_strlen(out); local_copy(out + n, cap - n, s); }
static void append_number(char *out, unsigned cap, unsigned v)
{
  char digits[12]; unsigned n = 0;
  do { digits[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < sizeof(digits));
  char text[12]; for (unsigned k = 0; k < n; k++) text[k] = digits[n - 1 - k]; text[n] = 0; append(out, cap, text);
}
static struct {
  int looked;
  BOOL (W32API *create)(const char *, char *, void *, void *, BOOL, DWORD, void *, const char *, struct w32_startup *,
                        struct w32_process_info *);
  DWORD (W32API *wait)(void *, DWORD);
  BOOL (W32API *code)(void *, DWORD *);
  BOOL (W32API *terminate)(void *, unsigned);
} prerender;
static void prerender_lookup(void) {
  void *k = LoadLibraryA("kernel32.dll");
  if (k) {
    *(void **)&prerender.create = GetProcAddress(k, "CreateProcessA");
    *(void **)&prerender.wait = GetProcAddress(k, "WaitForSingleObject");
    *(void **)&prerender.code = GetProcAddress(k, "GetExitCodeProcess");
    *(void **)&prerender.terminate = GetProcAddress(k, "TerminateProcess");
  }
  prerender.looked = 1;
}
static void postscript_prerender(struct printer_handle *h) {
  struct cp_binding binding;
  if (!h->emf || printer_binding(h->index, h->printer.name, &binding) != 1) return;
  if (tech_cached(&binding) == 0) return;          /* c30: known not to be a PostScript driver: the EMF stays, no host start */
  if (!prerender.looked) gdi_outside_lock(prerender_lookup); /* fx-hltrain round 2 */
  BOOL (W32API *create)(const char *, char *, void *, void *, BOOL, DWORD, void *, const char *, struct w32_startup *,
                        struct w32_process_info *) = prerender.create;
  DWORD (W32API *wait)(void *, DWORD) = prerender.wait;
  BOOL (W32API *code)(void *, DWORD *) = prerender.code;
  BOOL (W32API *terminate)(void *, unsigned) = prerender.terminate;
  if (!create || !wait || !code) return;
  char input[300], output[300], type[300];
  static char command[1200];
  job_path(input, h->job.id, "data"); job_path(output, h->job.id, "data.ps"); job_path(type, h->job.id, "type");
  for (const char *c = h->job.title; *c; c++) if (*c == '"') return;     /* the title is one quoted argument */
  command[0] = 0;
  append(command, sizeof(command), "\"/System/printspool\" --render-postscript - ");
  append_number(command, sizeof(command), h->index);
  append(command, sizeof(command), " \""); append(command, sizeof(command), input);
  append(command, sizeof(command), "\" \""); append(command, sizeof(command), output);
  append(command, sizeof(command), "\" \""); append(command, sizeof(command), h->job.title[0] ? h->job.title : "Document");
  append(command, sizeof(command), "\" ");
  append_number(command, sizeof(command), h->job.page.width); append(command, sizeof(command), " ");
  append_number(command, sizeof(command), h->job.page.height); append(command, sizeof(command), " ");
  append_number(command, sizeof(command), h->job.page.landscape);
  DeleteFileA(output);
  struct w32_startup startup; w32_fill(&startup, 0, sizeof(startup)); startup.cb = sizeof(startup);
  struct w32_process_info info; w32_fill(&info, 0, sizeof(info));
  if (!create("/System/printspool", command, 0, 0, 0, 0x08000000u, 0, 0, &startup, &info)) return;   /* CREATE_NO_WINDOW */
  DWORD result = 1;
  if (wait(info.process, 11u * 60u * 1000u) != 0) { if (terminate) terminate(info.process, 1); }
  else if (!code(info.process, &result)) result = 1;
  CloseHandle(info.process); if (info.thread) CloseHandle(info.thread);
  void *f = result ? BAD_FILE : CreateFileA(output, 0x80000000u, 1, 0, 3, 0, 0);
  DWORD bytes = 0, got = 0; static uint8_t chunk[4096];
  if (f != BAD_FILE) {
    while (bytes <= CP_MAX_BYTES && ReadFile(f, chunk, sizeof(chunk), &got, 0) && got) bytes += got;   /* the size */
    CloseHandle(f);
  }
  if (f == BAD_FILE || !bytes || bytes > CP_MAX_BYTES || !DeleteFileA(type)) { DeleteFileA(output); return; }
  if (!DeleteFileA(input) || !MoveFileA(output, input)) { h->failed = 1; return; }
  h->job.bytes = bytes; h->emf = 0;
}
BOOL W32API EndDocPrinter(void *handle) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if (!h->file || h->page || h->failed)
    return fail(1906);
  if (!FlushFileBuffers(h->file)) {
    h->failed = 1;
    return 0;
  }
  if (!CloseHandle(h->file)) {
    h->file = 0;
    h->failed = 1;
    return 0;
  }
  h->file = 0;
  postscript_prerender(h);
  if (h->failed) return 0;
  char tmp[300], final[300];
  job_path(tmp,h->job.id,"details");
  void *metadata=CreateFileA(tmp,0x40000000u,0,0,2,0,0);
  if(metadata==BAD_FILE){h->failed=1;return 0;}
  int complete=io_write(metadata,&h->details,sizeof(h->details)) && FlushFileBuffers(metadata);
  if(!CloseHandle(metadata))complete=0;
  if(!complete){h->failed=1;return 0;}
  job_path(tmp, h->job.id, "job.tmp");
  job_path(final, h->job.id, "job");
  void *f = CreateFileA(tmp, 0x40000000u, 0, 0, 1, 0, 0);
  if (f == BAD_FILE) {
    h->failed = 1;
    return 0;
  }
  int ok = io_write(f, &h->job, sizeof(h->job)) && FlushFileBuffers(f);
  if (!CloseHandle(f))
    ok = 0;
  if (!ok || !MoveFileA(tmp, final)) {
    h->failed = 1;
    return 0;
  }
  h->job = (struct cp_job){0};notify_worker();
  return 1;
}
static DWORD str_bytes(const char *s, int wide) {
  return (w32_strlen(s) + 1) * (wide ? 2u : 1u);
}
static void *pack_string(uint8_t **next, const char *s, int wide) {
  uint8_t *out = *next;
  if (wide)
    for (unsigned i = 0;; i++) {
      WCHAR c = (WCHAR)gdi_cp1252_unicode((uint8_t)s[i]);
      w32_put16(*next, c);
      *next += 2;
      if (!s[i])
        break;
    }
  else {
    DWORD n = str_bytes(s, 0);
    w32_copy(*next, s, n);
    *next += n;
  }
  return out;
}
static void write_mode(void *,const struct cp_printer *,const struct cp_page *,int);
static int network_port(const char *s){return (s[0]=='/' && s[1]=='/') || (s[0]=='\\' && s[1]=='\\');}
static DWORD record_size(DWORD level) {
  return level == 2   ? sizeof(PRINTER_INFO_2A)
         : level == 1 ? sizeof(PRINTER_INFO_1A)
         : level == 4 ? sizeof(PRINTER_INFO_4A)
         : level == 5 ? sizeof(PRINTER_INFO_5A)
                      : 0;
}
static DWORD printer_mode_size(int wide) { return wide ? 220u : 156u; }
static DWORD printer_bytes(const struct cp_printer *p, DWORD level, int wide) {
  DWORD size=record_size(level) +
         (level == 2 ? (str_bytes("", wide) * 5 + str_bytes(p->port, wide) +
                        str_bytes("CiukiOS native", wide) +
                        str_bytes("winprint", wide) + str_bytes("RAW", wide))
                     : 0) +
         str_bytes(p->name, wide) + str_bytes(level == 5 ? p->port : "", wide) +
         (level == 1 ? str_bytes("CiukiOS native printer", wide) : 0);
  return level==2?((size+3)&~3u)+printer_mode_size(wide):size;
}
static unsigned printer_jobs(unsigned index) {
  unsigned count = 0;
  for (unsigned id = 1; id <= CP_JOBS; id++) {
    char path[300];
    struct cp_job job;
    job_path(path, id, "job");
    if (read_record(path, &job, sizeof(job)) && job.magic == CP_JOB_MAGIC &&
        job.version == 1 && job.printer == index)
      count++;
  }
  return count;
}
static int printer_offline(unsigned index){
  char path[]=CP_ROOT "/offline0.bak";path[sizeof(path)-6]=(char)('0'+index);
  char backup[sizeof(path)];w32_copy(backup,path,sizeof(path));path[sizeof(path)-5]=0;
  void *file=CreateFileA(path,0x80000000u,3,0,3,0,0);
  if(file==BAD_FILE)file=CreateFileA(backup,0x80000000u,3,0,3,0,0);
  if(file==BAD_FILE)return 0;
  CloseHandle(file);return 1;
}
static void pack_printer(void *out, uint8_t **next, const struct cp_printer *p,
                         DWORD level, int wide, int def, unsigned index) {
  int offline=printer_offline(index);
  DWORD attrs = (network_port(p->port)?PRINTER_ATTRIBUTE_NETWORK:PRINTER_ATTRIBUTE_LOCAL) | (def ? PRINTER_ATTRIBUTE_DEFAULT : 0) |
    (offline?PRINTER_ATTRIBUTE_WORK_OFFLINE:0);
  void *name = pack_string(next, p->name, wide);
  void *extra = pack_string(next, level == 5 ? p->port : "", wide);
  if (level == 2) {
    PRINTER_INFO_2A *r = out;
    w32_fill(r, 0, sizeof(*r));
    r->pPrinterName = name;
    r->pServerName = extra;
    r->pShareName = pack_string(next, "", wide);
    r->pPortName = pack_string(next, p->port, wide);
    r->pDriverName = pack_string(next, "CiukiOS native", wide);
    r->pComment = pack_string(next, "", wide);
    r->pLocation = pack_string(next, "", wide);
    r->pSepFile = pack_string(next, "", wide);
    r->pPrintProcessor = pack_string(next, "winprint", wide);
    r->pDatatype = pack_string(next, "RAW", wide);
    r->pParameters = pack_string(next, "", wide);
    r->Attributes = attrs;
    r->Priority = r->DefaultPriority = 1;
    r->Status = (p->paused ? 1u : 0u)|(offline?0x80u:0u);
    r->cJobs = printer_jobs(index);
    *next=(uint8_t *)(((uintptr_t)*next+3)&~(uintptr_t)3);r->pDevMode=*next;
    write_mode(*next,p,&p->page,wide);*next+=printer_mode_size(wide);
  }
  if (level == 1) {
    PRINTER_INFO_1A *r = out;
    r->Flags = 0;
    r->pName = name;
    r->pComment = extra;
    r->pDescription = pack_string(next, "CiukiOS native printer", wide);
  }
  if (level == 4) {
    PRINTER_INFO_4A *r = out;
    r->pPrinterName = name;
    r->pServerName = extra;
    r->Attributes = attrs;
  }
  if (level == 5) {
    PRINTER_INFO_5A *r = out;
    r->pPrinterName = name;
    r->pPortName = extra;
    r->Attributes = attrs;
    r->DeviceNotSelectedTimeout = 15000;
    r->TransmissionRetryTimeout = 45000;
  }
}
static BOOL enum_printers(DWORD flags, const void *name, DWORD level, void *out,
                          DWORD bytes, DWORD *needed, DWORD *returned,
                          int wide) {
  if (!needed || !returned)
    return fail(87);
  *needed = *returned = 0;
  if (!record_size(level))
    return fail(124);
  if (name || flags & ~(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS |
                        PRINTER_ENUM_DEFAULT))
    return fail(50);
  if (!(flags & (PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS | PRINTER_ENUM_DEFAULT)))
    return 1;
  struct cp_config *c = config_load();
  if (!c)
    return 0;
  unsigned count = 0;
  for (unsigned i = 0; i < CP_PRINTERS; i++)
    if (c->printers[i].present &&
        ((flags & (PRINTER_ENUM_LOCAL|PRINTER_ENUM_DEFAULT)) || network_port(c->printers[i].port)) &&
        (!(flags & PRINTER_ENUM_DEFAULT) || i == c->default_printer)) {
      count++;
      *needed += printer_bytes(&c->printers[i], level, wide);
    }
  if (bytes < *needed || (!out && *needed)) {
    gdi_free(c, sizeof(*c));
    return fail(122);
  }
  if (!count) {
    gdi_free(c, sizeof(*c));
    return 1;
  }
  uint8_t *next = (uint8_t *)out + record_size(level) * count;
  for (unsigned i = 0; i < CP_PRINTERS; i++)
    if (c->printers[i].present &&
        ((flags & (PRINTER_ENUM_LOCAL|PRINTER_ENUM_DEFAULT)) || network_port(c->printers[i].port)) &&
        (!(flags & PRINTER_ENUM_DEFAULT) || i == c->default_printer)) {
      pack_printer((uint8_t *)out + record_size(level) * (*returned), &next,
                   &c->printers[i], level, wide, i == c->default_printer, i);
      (*returned)++;
    }
  gdi_free(c, sizeof(*c));
  return 1;
}
BOOL W32API EnumPrintersA(DWORD f, char *n, DWORD l, void *b, DWORD s, DWORD *z,
                          DWORD *r) {
  GDI_GUARD;
  return enum_printers(f, n, l, b, s, z, r, 0);
}
BOOL W32API EnumPrintersW(DWORD f, WCHAR *n, DWORD l, void *b, DWORD s,
                          DWORD *z, DWORD *r) {
  GDI_GUARD;
  return enum_printers(f, n, l, b, s, z, r, 1);
}
/* EnumPorts lists the native spool queue's output devices, /dev/lpt0 to
 * /dev/lpt2 (the Printers port list), spelled exactly as PRINTER_INFO_2/5
 * report pPortName. Print to file names a path, not a port. Local server
 * only (NULL or empty name), levels 1 and 2, exact required-size reporting.
 * The InstallShield 5 engine imports EnumPortsA. */
#define NATIVE_PORTS 3u
static const char *const native_ports[NATIVE_PORTS] = {"/dev/lpt0", "/dev/lpt1",
                                                       "/dev/lpt2"};
static const char *const port_descriptions[NATIVE_PORTS] = {
    "Printer Port (LPT1)", "Printer Port (LPT2)", "Printer Port (LPT3)"};
static BOOL enum_ports(int remote, DWORD level, void *out, DWORD bytes,
                       DWORD *needed, DWORD *returned, int wide) {
  if (!needed || !returned)
    return fail(87);
  *needed = *returned = 0;
  if (level != 1 && level != 2)
    return fail(124);
  if (remote)
    return fail(50);
  DWORD record = level == 1 ? sizeof(PORT_INFO_1A) : sizeof(PORT_INFO_2A);
  for (unsigned i = 0; i < NATIVE_PORTS; i++)
    *needed += record + str_bytes(native_ports[i], wide) +
               (level == 2 ? str_bytes("CiukiOS native", wide) +
                                 str_bytes(port_descriptions[i], wide)
                           : 0);
  if (bytes < *needed || !out)
    return fail(122);
  uint8_t *next = (uint8_t *)out + record * NATIVE_PORTS;
  for (unsigned i = 0; i < NATIVE_PORTS; i++) {
    void *port = pack_string(&next, native_ports[i], wide);
    if (level == 1) {
      ((PORT_INFO_1A *)out)[i].pName = port;
    } else {
      PORT_INFO_2A *r = (PORT_INFO_2A *)out + i;
      r->pPortName = port;
      r->pMonitorName = pack_string(&next, "CiukiOS native", wide);
      r->pDescription = pack_string(&next, port_descriptions[i], wide);
      r->fPortType = PORT_TYPE_WRITE;
      r->Reserved = 0;
    }
    (*returned)++;
  }
  return 1;
}
BOOL W32API EnumPortsA(char *n, DWORD l, void *b, DWORD s, DWORD *z, DWORD *r) {
  GDI_GUARD;
  return enum_ports(n && *n, l, b, s, z, r, 0);
}
BOOL W32API EnumPortsW(WCHAR *n, DWORD l, void *b, DWORD s, DWORD *z,
                       DWORD *r) {
  GDI_GUARD;
  return enum_ports(n && *n, l, b, s, z, r, 1);
}
static BOOL get_default(void *out, DWORD *size, int wide) {
  if (!size)
    return fail(87);
  struct cp_config *c = config_load();
  if (!c)
    return 0;
  int index = select_printer(c, 0);
  if (index < 0) {
    gdi_free(c, sizeof(*c));
    return fail(2);   /* ERROR_FILE_NOT_FOUND: no default printer (Microsoft Learn GetDefaultPrinter) */
  }
  const char *name = c->printers[index].name;
  DWORD n = w32_strlen(name) + 1, old = *size;
  *size = n;
  if (!out || old < n) {
    gdi_free(c, sizeof(*c));
    return fail(122);
  }
  uint8_t *next = out;
  pack_string(&next, name, wide);
  gdi_free(c, sizeof(*c));
  return 1;
}
BOOL W32API GetDefaultPrinterA(char *out, DWORD *n) {
  GDI_GUARD;
  return get_default(out, n, 0);
}
BOOL W32API GetDefaultPrinterW(WCHAR *out, DWORD *n) {
  GDI_GUARD;
  return get_default(out, n, 1);
}
/* The lock and the record of one side: the machine list (CP_ROOT) or the user's connections (the session queue folder). */
static int side_path(char *out,unsigned cap,int user,const char *leaf) {
  char root[200];
  DWORD saved=GetLastError();   /* looking up the environment must not replace the caller's error */
  if(user)job_root(root);else if(!areatest_print_root(root))local_copy(root,sizeof(root),CP_ROOT);
  SetLastError(saved);
  unsigned n=w32_strlen(root),k=w32_strlen(leaf);
  if(n+1+k>=cap)return 0;
  local_copy(out,cap,root);out[n]='/';local_copy(out+n+1,cap-n-1,leaf);
  return 1;
}
static int config_lock(int user) {
  char test_root[200],lock[260],owner[272];
  if(!user && areatest_print_root(test_root))return fail(50);
  if(!side_path(lock,sizeof(lock),user,user?"connections.lock":"config.lock"))return fail(206);
  local_copy(owner,sizeof(owner),lock);local_copy(owner+w32_strlen(owner),sizeof(owner)-w32_strlen(owner),"/owner");
  if (!CreateDirectoryA(lock, 0)) {
    DWORD error=GetLastError();return fail(error==5 || error==19 ? error : 170);
  }
  struct cp_owner pid;producer_owner(&pid);
  void *f = CreateFileA(owner, 0x40000000u, 0, 0, 1, 0, 0);
  int ok = f != BAD_FILE && io_write(f, &pid, sizeof(pid)) && FlushFileBuffers(f);
  if (f != BAD_FILE && !CloseHandle(f))
    ok = 0;
  if (!ok) {
    DeleteFileA(owner);
    RemoveDirectoryA(lock);
  }
  return ok;
}
static void config_unlock(int user) {
  char lock[260],owner[272];
  if(!side_path(lock,sizeof(lock),user,user?"connections.lock":"config.lock"))return;
  local_copy(owner,sizeof(owner),lock);local_copy(owner+w32_strlen(owner),sizeof(owner)-w32_strlen(owner),"/owner");
  DeleteFileA(owner);
  RemoveDirectoryA(lock);
}
/* Replaces one side's record (temporary file, backup, rename: the native writer's protocol). */
static BOOL save_side(int user,const struct cp_config_file *f) {
  char path[260],tmp[270],bak[270];
  if(!side_path(path,sizeof(path),user,user?"connections":"printers"))return fail(206);
  local_copy(tmp,sizeof(tmp),path);local_copy(tmp+w32_strlen(tmp),sizeof(tmp)-w32_strlen(tmp),".tmp");
  local_copy(bak,sizeof(bak),path);local_copy(bak+w32_strlen(bak),sizeof(bak)-w32_strlen(bak),".bak");
  void *h = CreateFileA(tmp, 0x40000000u, 0, 0, 2, 0, 0);
  if (h == BAD_FILE)
    return 0;
  struct cp_config_file *saved=gdi_alloc(sizeof(*saved));
  int ok=saved!=0;
  if(saved){
    *saved=*f;
    for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++)if(saved->printers[i].present)saved->printers[i].present|=CP_PAPER_KNOWN;
    ok=io_write(h,saved,sizeof(*saved)) && FlushFileBuffers(h);
    gdi_free(saved,sizeof(*saved));
  }
  if (!CloseHandle(h))
    ok = 0;
  if (!ok) {
    DeleteFileA(tmp);
    return 0;
  }
  DeleteFileA(bak);
  if (!MoveFileA(path, bak) && GetLastError() != 2)
    return 0;
  if (!MoveFileA(tmp, path))
    return 0;
  DeleteFileA(bak);
  return 1;
}
/* Saves the side that holds `slot` (a slot of the machine list, or of the user's: CP_NO_SLOT for the user's default alone).
 * Each side keeps its own default: c->machine_default / c->user_default, as the merge found them. */
static BOOL save_config(struct cp_config *c,unsigned slot) {
  struct cp_config_file *f = gdi_alloc(sizeof(*f));
  if (!f)
    return fail(8);
  w32_fill(f, 0, sizeof(*f));
  int user = slot == CP_NO_SLOT || slot_is_user(slot);
  if (user) {
    f->magic = CP_USER_MAGIC; f->version = 1;
    for (unsigned i = 0; i < CP_USER_PRINTERS; i++)
      f->printers[i] = c->printers[CP_MACHINE_PRINTERS + i];
    f->default_printer = c->user_default < CP_PRINTERS && c->printers[c->user_default].present ? c->user_default : CP_NO_SLOT;
  } else {
    f->magic = CP_CONFIG_MAGIC; f->version = 1;
    for (unsigned i = 0; i < CP_MACHINE_PRINTERS; i++)
      f->printers[i] = c->printers[i];
    unsigned d = c->machine_default < CP_MACHINE_PRINTERS && f->printers[c->machine_default].present ? c->machine_default : CP_MACHINE_PRINTERS;
    for (unsigned i = 0; d == CP_MACHINE_PRINTERS && i < CP_MACHINE_PRINTERS; i++)
      if (f->printers[i].present)
        d = i;
    f->default_printer = d == CP_MACHINE_PRINTERS ? 0 : d;
  }
  int ok = save_side(user, f);
  gdi_free(f, sizeof(*f));
  if (!ok)
    return 0;
  profile_sync(c);
  notify_worker();return 1;
}
BOOL W32API SetDefaultPrinterA(const char *name) {
  GDI_GUARD;
  /* The default printer is the user's own choice (Windows XP keeps it in HKCU), stored in the user's list. */
  if (!config_lock(1))
    return 0;
  struct cp_config *c = config_read(1);
  if (!c) {
    config_unlock(1);
    return 0;
  }
  int index = select_printer(c, name);
  if (index < 0) {
    gdi_free(c, sizeof(*c));
    config_unlock(1);
    return fail(1801);
  }
  c->default_printer = c->user_default = (unsigned)index;
  int ok = save_config(c, CP_NO_SLOT);
  gdi_free(c, sizeof(*c));
  config_unlock(1);
  return ok;
}
BOOL W32API SetDefaultPrinterW(const WCHAR *name) {
  char n[64];
  return narrow(n, sizeof(n), name) ? SetDefaultPrinterA(n) : 0;
}
static BOOL get_printer(void *handle, DWORD level, void *out, DWORD bytes,
                        DWORD *needed, int wide) {
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if (!needed)
    return fail(87);
  *needed = 0;
  if (!record_size(level))
    return fail(124);
  struct cp_config *c = config_load();
  if (!c)
    return 0;
  if (!c->printers[h->index].present) {
    gdi_free(c, sizeof(*c));
    return fail(1801);
  }
  const struct cp_printer *p = &c->printers[h->index];
  *needed = printer_bytes(p, level, wide);
  if (!out || bytes < *needed) {
    gdi_free(c, sizeof(*c));
    return fail(122);
  }
  uint8_t *next = (uint8_t *)out + record_size(level);
  pack_printer(out, &next, p, level, wide, h->index == c->default_printer,
               h->index);
  gdi_free(c, sizeof(*c));
  return 1;
}

BOOL W32API GetPrinterA(void *h, DWORD l, void *b, DWORD s, DWORD *n) {
  GDI_GUARD;
  return get_printer(h, l, b, s, n, 0);
}
BOOL W32API GetPrinterW(void *h, DWORD l, void *b, DWORD s, DWORD *n) {
  GDI_GUARD;
  return get_printer(h, l, b, s, n, 1);
}
static int device_mode(struct cp_page *,const void *,int);
static int paper_specified(const void *mode,int wide) {
  return mode && (w32_u32((const uint8_t *)mode+(wide?68:36)+4)&14u);
}
static int printer_page_valid(const struct cp_printer *,const struct cp_page *);
static BOOL set_printer(void *handle,DWORD level,void *data,DWORD command,int wide) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if((level==2 || level==5) && data && !command){
    const char *name=level==2?((PRINTER_INFO_2A *)data)->pPrinterName:((PRINTER_INFO_5A *)data)->pPrinterName;
    const char *port=level==2?((PRINTER_INFO_2A *)data)->pPortName:((PRINTER_INFO_5A *)data)->pPortName;
    DWORD attributes=level==2?((PRINTER_INFO_2A *)data)->Attributes:((PRINTER_INFO_5A *)data)->Attributes;
    if(level==5){const PRINTER_INFO_5A *p=data;if((p->DeviceNotSelectedTimeout && p->DeviceNotSelectedTimeout!=15000) || (p->TransmissionRetryTimeout && p->TransmissionRetryTimeout!=45000))return fail(50);}
    char new_name[64],new_port[CP_PATH];
    int user=slot_is_user(h->index);
    if(!config_lock(user))return 0;
    struct cp_config *c=config_read(user);if(!c){config_unlock(user);return 0;}
    struct cp_printer *p=&c->printers[h->index];int ok=1;
    if(name){ok=wide?narrow(new_name,sizeof(new_name),(const WCHAR *)name):copy_name(new_name,sizeof(new_name),name);if(ok && !new_name[0])ok=fail(87);if(ok)local_copy(p->name,sizeof(p->name),new_name);}
    if(ok && port){ok=wide?narrow(new_port,sizeof(new_port),(const WCHAR *)port):copy_name(new_port,sizeof(new_port),port);if(ok && !cp_port_syntax(new_port,w32_strlen(new_port)))ok=fail(87);if(ok)local_copy(p->port,sizeof(p->port),new_port);}
    if(ok && level==2){
      const PRINTER_INFO_2A *info=data;
      if((info->Priority && info->Priority!=1) || (info->DefaultPriority && info->DefaultPriority!=1) || info->StartTime || info->UntilTime || info->pSecurityDescriptor)ok=fail(50);
      if(ok && info->pDevMode){ok=device_mode(&p->page,info->pDevMode,wide) && printer_page_valid(p,&p->page);if(ok && paper_specified(info->pDevMode,wide))p->present&=~CP_PAPER_AUTO;}
    }
    if(ok)for(unsigned i=0;i<CP_PRINTERS;i++)if(i!=h->index && c->printers[i].present && !w32_stricmp(c->printers[i].name,p->name)){ok=fail(1802);break;}
    if(ok)ok=save_config(c,h->index);if(ok)h->printer=*p;gdi_free(c,sizeof(*c));config_unlock(user);
    if(!ok)return 0;
    PRINTER_INFO_4A offline={.Attributes=attributes};return set_printer(handle,4,&offline,0,0);
  }
  if(level==4 && data && !command){
    /* The native spooler is the authority for this shared offline switch. */
    DWORD attributes=((PRINTER_INFO_4A *)data)->Attributes;
    int user=slot_is_user(h->index);
    if(!config_lock(user))return 0;
    char leaf[24]="offline",backup_leaf[28],path[260],backup[270];
    unsigned at=7;if(h->index>=10)leaf[at++]=(char)('0'+h->index/10);leaf[at++]=(char)('0'+h->index%10);leaf[at]=0;
    local_copy(backup_leaf,sizeof(backup_leaf),leaf);local_copy(backup_leaf+at,sizeof(backup_leaf)-at,".bak");
    if(!side_path(path,sizeof(path),user,leaf) || !side_path(backup,sizeof(backup),user,backup_leaf)){config_unlock(user);return fail(206);}
    if(!(attributes&PRINTER_ATTRIBUTE_WORK_OFFLINE)){
      int ok=DeleteFileA(path) || GetLastError()==2;
      if(!DeleteFileA(backup) && GetLastError()!=2)ok=0;
      config_unlock(user);if(ok)notify_worker();return ok;
    }
    void *file=CreateFileA(path,0x40000000u,0,0,2,0,0);if(file==BAD_FILE){config_unlock(user);return 0;}
    int ok=io_write(file,"1",1) && FlushFileBuffers(file);if(!CloseHandle(file))ok=0;config_unlock(user);if(ok)notify_worker();return ok;
  }
  if (level || data || command < 1 || command > 3)
    return fail(87);
  if (command == 3) {
    for (unsigned id = 1; id <= CP_JOBS; id++) {
      char path[300];
      struct cp_job job;
      job_path(path, id, "job");
      if (!read_record(path, &job, sizeof(job)) || job.magic != CP_JOB_MAGIC ||
          job.printer != h->index)
        continue;
      job_path(path, id, "ctl");
      void *f = CreateFileA(path, 0x40000000u, 0, 0, 2, 0, 0);
      if (f == BAD_FILE)
        return 0;
      int ok = io_write(f, "c", 1);
      if (!CloseHandle(f))
        ok = 0;
      if (!ok)
        return 0;
    }
    notify_worker();return 1;
  }
  int user = slot_is_user(h->index);
  if (!config_lock(user))
    return 0;
  struct cp_config *c = config_read(user);
  if (!c) {
    config_unlock(user);
    return 0;
  }
  c->printers[h->index].paused = command == 1;
  int ok = save_config(c, h->index);
  if (ok)
    h->printer = c->printers[h->index];
  gdi_free(c, sizeof(*c));
  config_unlock(user);
  return ok;
}
BOOL W32API SetPrinterA(void *h,DWORD l,void *d,DWORD c){return set_printer(h,l,d,c,0);}
BOOL W32API SetPrinterW(void *h,DWORD l,void *d,DWORD c){return set_printer(h,l,d,c,1);}
/* fx-bc-net7 round 4: AddPrinter and EnumPrinterDrivers, so that Windows 98
 * network printing works from programs (WshNetwork.AddWindowsPrinterConnection,
 * installers): one installed driver, "CiukiOS native" (what GetPrinterDriver
 * and PRINTER_INFO_2.pDriverName report), environment "Windows 4.0"; a new
 * printer is a native-spooler printer (apps/libprint cp_add_printer rules:
 * unique name below 64 characters, a valid native or \\server\share port, eight
 * printers at most) with the native text driver and the default page, or the
 * page of PRINTER_INFO_2.pDevMode. Microsoft Learn AddPrinter: level 2 only,
 * pPrinterName, pPortName, pDriverName and pPrintProcessor required,
 * ERROR_PRINTER_ALREADY_EXISTS (1802), ERROR_UNKNOWN_PRINTER_DRIVER (1797),
 * ERROR_UNKNOWN_PRINTPROCESSOR (1798); the result is a printer handle. */
#define NATIVE_DRIVER "CiukiOS native"
static BOOL driver_record(DWORD level,void *out,DWORD bytes,DWORD *needed,int wide){
  DWORD record=level==1?sizeof(DRIVER_INFO_1A):level==2?sizeof(DRIVER_INFO_2A):level==3?sizeof(DRIVER_INFO_3A):0;
  if(!record)return fail(124);
  const char *strings[]={NATIVE_DRIVER,"Windows 4.0","C:\\Windows\\System\\gdi32.dll","","C:\\Windows\\System\\gdi32.dll"};
  DWORD size=record+str_bytes(strings[0],wide);
  if(level>=2)for(unsigned j=1;j<5;j++)size+=str_bytes(strings[j],wide);
  if(level==3)size+=str_bytes("",wide)*3+(wide?2:1)+str_bytes("RAW",wide);
  *needed=size;if(!out || bytes<size)return fail(122);
  w32_fill(out,0,record);uint8_t *next=(uint8_t *)out+record;
  if(level==1){((DRIVER_INFO_1A *)out)->pName=pack_string(&next,strings[0],wide);return 1;}
  DRIVER_INFO_2A *d=out;d->cVersion=0;d->pName=pack_string(&next,strings[0],wide);d->pEnvironment=pack_string(&next,strings[1],wide);
  d->pDriverPath=pack_string(&next,strings[2],wide);d->pDataFile=pack_string(&next,strings[3],wide);d->pConfigFile=pack_string(&next,strings[4],wide);
  if(level==3){DRIVER_INFO_3A *r=out;r->pHelpFile=pack_string(&next,"",wide);r->pDependentFiles=pack_string(&next,"",wide);(void)pack_string(&next,"",wide);
    r->pMonitorName=pack_string(&next,"",wide);r->pDefaultDataType=pack_string(&next,"RAW",wide);}
  return 1;
}
static BOOL enum_drivers(int remote,const char *environment,DWORD level,void *out,DWORD bytes,DWORD *needed,DWORD *returned,int wide){
  if(!needed || !returned)return fail(87);
  *needed=*returned=0;
  if(remote)return fail(1801);
  if(environment && *environment && w32_stricmp(environment,"Windows 4.0") && w32_stricmp(environment,"Windows x86") && w32_stricmp(environment,"all"))return fail(1805);
  if(!driver_record(level,out,bytes,needed,wide))return 0;
  *returned=1;return 1;
}
BOOL W32API EnumPrinterDriversA(char *n,char *e,DWORD l,void *b,DWORD s,DWORD *z,DWORD *r){GDI_GUARD;return enum_drivers(n && *n,e,l,b,s,z,r,0);}
BOOL W32API EnumPrinterDriversW(WCHAR *n,WCHAR *e,DWORD l,void *b,DWORD s,DWORD *z,DWORD *r){
  GDI_GUARD;char env[64];if(!narrow(env,sizeof(env),e))return 0;return enum_drivers(n && *n,e?env:0,l,b,s,z,r,1);
}
static void *add_printer(int remote,DWORD level,const void *data,int wide,int user){
  if(remote){fail(1801);return 0;}
  if(level!=2){fail(124);return 0;}
  const PRINTER_INFO_2A *info=data;
  if(!info){fail(87);return 0;}
  char name[64],port[CP_PATH],driver[64],processor[64];
  int ok=wide?narrow(name,sizeof(name),(const WCHAR *)info->pPrinterName) && narrow(port,sizeof(port),(const WCHAR *)info->pPortName) &&
             narrow(driver,sizeof(driver),(const WCHAR *)info->pDriverName) && narrow(processor,sizeof(processor),(const WCHAR *)info->pPrintProcessor)
            :copy_name(name,sizeof(name),info->pPrinterName) && copy_name(port,sizeof(port),info->pPortName) &&
             copy_name(driver,sizeof(driver),info->pDriverName) && copy_name(processor,sizeof(processor),info->pPrintProcessor);
  if(!ok)return 0;
  if(!name[0] || !info->pPortName || !info->pDriverName || !info->pPrintProcessor){fail(87);return 0;}
  for(const char *q=name;*q;q++)if((unsigned char)*q<32 || *q=='\\' || *q==','){fail(1801);return 0;}   /* ERROR_INVALID_PRINTER_NAME */
  if(w32_stricmp(driver,NATIVE_DRIVER)){fail(1797);return 0;}
  if(w32_stricmp(processor,"WinPrint")){fail(1798);return 0;}
  if(!cp_port_syntax(port,w32_strlen(port))){fail(87);return 0;}
  if(info->pSecurityDescriptor || (info->Priority && info->Priority!=1) || (info->DefaultPriority && info->DefaultPriority!=1) || info->StartTime || info->UntilTime){fail(50);return 0;}
  /* AddPrinter makes a machine printer (administrator); a captured network port is the user's own connection. */
  if(!config_lock(user))return 0;
  struct cp_config *c=config_read(user);
  if(!c){config_unlock(user);return 0;}
  unsigned slot=CP_PRINTERS;
  for(unsigned i=0;i<CP_PRINTERS && ok;i++){
    if(c->printers[i].present && !w32_stricmp(c->printers[i].name,name))ok=fail(1802);
    else if(!c->printers[i].present && slot==CP_PRINTERS && (i>=CP_MACHINE_PRINTERS)==(user!=0))slot=i;
  }
  if(ok && slot==CP_PRINTERS)ok=fail(8);
  if(ok){
    struct cp_printer *p=&c->printers[slot];w32_fill(p,0,sizeof(*p));
    p->present=CP_PRESENT|CP_PAPER_AUTO|CP_PAPER_KNOWN;p->driver=CP_TEXT;local_copy(p->name,sizeof(p->name),name);local_copy(p->port,sizeof(p->port),port);
    p->page=(struct cp_page){612,792,0,36,36,36,36,1,0,0};   /* cp_page_default (apps/libprint/print.c) */
    regional_paper(&p->page);
    if(info->pDevMode){ok=device_mode(&p->page,info->pDevMode,wide) && printer_page_valid(p,&p->page);if(ok && paper_specified(info->pDevMode,wide))p->present&=~CP_PAPER_AUTO;}
    if(ok && !cp_config_has_default(c)){c->default_printer=slot;if(!user)c->machine_default=slot;}   /* the first printer becomes the default */
    if(ok)bind_drop(slot);   /* a slot freed by a deletion carries no binding into the new printer */
    if(ok)ok=save_config(c,slot);
  }
  gdi_free(c,sizeof(*c));config_unlock(user);
  void *handle=0;
  if(ok && !OpenPrinterA(name,&handle,0))return 0;
  return ok?handle:0;
}
void *W32API AddPrinterA(char *n,DWORD l,void *d){GDI_GUARD;return add_printer(n && *n,l,d,0,0);}
void *W32API AddPrinterW(WCHAR *n,DWORD l,void *d){GDI_GUARD;return add_printer(n && *n,l,d,1,0);}
/* fx-pointprint continuation 19 (docs/design/printing-point-and-print.md, "Winspool relay"): AddPrinterConnection and
 * AddPrinterDriver(Ex) reach the Point and Print installer through the session server (W32R_PRINT_CONNECT), which hands the
 * request to the desktop; the Printers program shows the consent, the media prompts and the driver copy, and the SYSTEM
 * broker installs. The call returns when that ends, as Windows' own does (its Point and Print prompts are modal to the
 * caller): the wait for the desktop to take the request is bounded, the wait for the user is not. Windows 98 SE winspool:
 * AddPrinterConnection(pName) with "\\server\printer"; AddPrinterDriver(pName, Level, DRIVER_INFO_2/3), pName NULL for
 * this machine. */
static int driver_environment(const char *environment);
unsigned gdi_printer_relay_wait_ms=30000u;
static void (W32API *relay_sleep)(DWORD);
static void relay_sleep_lookup(void){void *k=LoadLibraryA("kernel32.dll");if(k)*(void **)&relay_sleep=GetProcAddress(k,"Sleep");}
static void relay_pause(void){
  if(!relay_sleep)gdi_outside_lock(relay_sleep_lookup); /* fx-hltrain round 2 */
  if(relay_sleep)relay_sleep(100);
}
static DWORD relay_call(unsigned index,uint32_t key,uint32_t flags,const char *path,const char *name,struct w32r_reply *reply){
  struct {struct w32r_request h;char tail[W32R_PC_PATH+W32R_PC_NAME];} q;
  unsigned pl=w32_strlen(path)+1,nl=w32_strlen(name)+1;
  if(pl>W32R_PC_PATH || nl>W32R_PC_NAME)return 87;
  w32_fill(&q,0,sizeof(q.h));
  q.h.version=W32R_VERSION;q.h.op=W32R_PRINT_CONNECT;q.h.key=key;q.h.index=index;q.h.flags=flags;q.h.path_bytes=pl;q.h.name_bytes=nl;
  w32_copy(q.tail,path,pl);w32_copy(q.tail+pl,name,nl);
  DWORD used=0;
  if(w32_server_exchange(&q,(DWORD)(sizeof(q.h)+pl+nl),reply,sizeof(*reply),&used) || used!=sizeof(*reply) || reply->version!=W32R_VERSION)return 1722;   /* RPC_S_SERVER_UNAVAILABLE */
  return reply->error;
}
static BOOL relay_run(unsigned index,const char *path,const char *name,DWORD flags){
  struct w32r_reply r;
  DWORD e=relay_call(index,0,flags,path,name,&r);
  if(e)return fail(e);
  const uint32_t token=r.key;const DWORD started=GetTickCount();
  for(;;){
    e=relay_call(W32R_PC_STATUS,token,0,"","",&r);
    if(e)return fail(e);
    if(r.disposition==W32R_PC_FINISHED)return r.type?fail(r.type):1;
    if(r.disposition==W32R_PC_QUEUED && GetTickCount()-started>=gdi_printer_relay_wait_ms){   /* nobody took it: no desktop to show the prompts */
      (void)relay_call(W32R_PC_CANCEL,token,0,"","",&r);return fail(1722);
    }
    relay_pause();
  }
}
static BOOL add_connection(const char *name){
  if(!name || !*name || w32_strlen(name)>=W32R_PC_PATH)return fail(1801);
  struct cp_config *c=config_load();
  if(c){
    int present=0;
    for(unsigned i=0;i<CP_PRINTERS && !present;i++)present=c->printers[i].present && !w32_stricmp(c->printers[i].port,name);
    gdi_free(c,sizeof(*c));
    if(present)return 1;   /* already connected: Windows reports success */
  }
  return relay_run(W32R_PC_CONNECT,name,"",0);
}
BOOL W32API AddPrinterConnectionA(char *name){GDI_GUARD;return add_connection(name);}
BOOL W32API AddPrinterConnectionW(WCHAR *name){
  GDI_GUARD;
  char n[W32R_PC_PATH];
  if(!name || !*name)return fail(1801);
  return narrow(n,sizeof(n),name) ? add_connection(n) : 0;
}
#define APD_VALID 0x1fu   /* APD_STRICT_UPGRADE .. APD_COPY_FROM_DIRECTORY */
/* The driver's files are named by DRIVER_INFO_2/3 and already sit in a directory the caller can read: the directory of
 * pDriverPath is the source (it holds the INF the installer reads). */
static BOOL add_driver(int remote,DWORD level,const char *name,const char *environment,const char *driver_path,DWORD copy,int ex){
  if(remote)return fail(1801);
  if(level!=2 && level!=3)return fail(124);
  if(!name || !*name || !driver_path || !*driver_path)return fail(87);
  if(!driver_environment(environment))return fail(1805);
  if(copy & ~APD_VALID)return fail(87);
  if(!w32_stricmp(name,NATIVE_DRIVER))return 1;   /* the system's own driver is always installed */
  unsigned n=w32_strlen(driver_path),at=n;
  while(at && driver_path[at-1]!='\\')at--;
  if(at<2 || at>=W32R_PC_PATH-1 || w32_strlen(name)>=W32R_PC_NAME)return fail(at<2 ? 87 : 206);
  char dir[W32R_PC_PATH];
  w32_copy(dir,driver_path,at);dir[at]=0;
  if(at>3)dir[at-1]=0;   /* "C:\DRV\x.dll" names "C:\DRV"; the root keeps its separator */
  return relay_run(W32R_PC_DRIVER,dir,name,ex?W32R_PC_EX:0);
}
BOOL W32API AddPrinterDriverExA(char *server,DWORD level,void *info,DWORD copy){
  GDI_GUARD;
  const DRIVER_INFO_2A *d=info;
  if(!d)return fail(87);
  return add_driver(server && *server,level,d->pName,d->pEnvironment,d->pDriverPath,copy,1);
}
BOOL W32API AddPrinterDriverA(char *server,DWORD level,void *info){
  GDI_GUARD;
  const DRIVER_INFO_2A *d=info;
  if(!d)return fail(87);
  return add_driver(server && *server,level,d->pName,d->pEnvironment,d->pDriverPath,0,0);
}
static BOOL add_driver_w(WCHAR *server,DWORD level,void *info,DWORD copy,int ex){
  const DRIVER_INFO_2W *d=info;
  char name[W32R_PC_NAME+8],environment[64],path[W32R_PC_PATH];
  if(!d)return fail(87);
  if(!d->pName || !d->pDriverPath)return fail(87);
  if(!narrow(name,sizeof(name),d->pName) || !narrow(path,sizeof(path),d->pDriverPath))return 0;
  if(d->pEnvironment && !narrow(environment,sizeof(environment),d->pEnvironment))return 0;
  return add_driver(server && *server,level,name,d->pEnvironment?environment:0,path,copy,ex);
}
BOOL W32API AddPrinterDriverExW(WCHAR *server,DWORD level,void *info,DWORD copy){GDI_GUARD;return add_driver_w(server,level,info,copy,1);}
BOOL W32API AddPrinterDriverW(WCHAR *server,DWORD level,void *info){GDI_GUARD;return add_driver_w(server,level,info,0,0);}

/* fx-bc-net7 round 4: Capture Printer Port from Win32 (Windows 98:
 * WNetAddConnection2 of a print resource with lpLocalName "LPT1", and
 * WshNetwork.AddWindowsPrinterConnection's port): CiukiDOS-mode output to LPTn
 * goes to the printer whose port is the network path; without such a
 * printer one is added, named after the path, with the native driver. The
 * record is <queue>/capture, struct cp_capture, exactly as apps/libprint
 * cp_capture_set writes it and src/kernel/vm/dosvm_print.c reads it.
 * remote NULL ends the capture of the port. */
static int capture_port(const char *local){
  if(!local || (local[0]|32)!='l' || (local[1]|32)!='p' || (local[2]|32)!='t' || local[3]<'1' || local[3]>'3' || (local[4] && (local[4]!=':' || local[5])))return -1;
  return local[3]-'1';
}
static int capture_path(char out[220],const char *leaf){
  char root[200];job_root(root);unsigned n=w32_strlen(root);
  return n+1+w32_strlen(leaf)<220 && local_copy(out,220,root) && local_copy(out+n,220-n,"/") && local_copy(out+n+1,220-n-1,leaf);
}
static int capture_load(struct cp_capture *c){
  char path[220];
  if(!capture_path(path,"capture"))return 0;
  if(!read_record(path,c,sizeof(*c)) || (c->magic!=CP_CAPTURE_MAGIC && c->magic!=CP_CAPTURE_MAGIC_V1)){
    *c=(struct cp_capture){CP_CAPTURE_MAGIC,{CP_PRINTERS,CP_PRINTERS,CP_PRINTERS}};
  }else if(c->magic==CP_CAPTURE_MAGIC_V1){
    /* An earlier record: "no printer" was 8 and its slots were machine slots (print.h). */
    for(unsigned i=0;i<3;i++)if(c->printer[i]>=8)c->printer[i]=CP_PRINTERS;
    c->magic=CP_CAPTURE_MAGIC;
  }
  for(unsigned i=0;i<3;i++)if(c->printer[i]>CP_PRINTERS)c->printer[i]=CP_PRINTERS;
  return 1;
}
static int capture_save(const struct cp_capture *c){
  char path[220],tmp[220],backup[220];
  if(!capture_path(path,"capture") || !capture_path(tmp,"capture.tmp") || !capture_path(backup,"capture.bak"))return fail(206);
  char root[200];job_root(root);CreateDirectoryA(root,0);
  void *f=CreateFileA(tmp,0x40000000u,0,0,2,0,0);
  if(f==BAD_FILE)return 0;
  int ok=io_write(f,c,sizeof(*c)) && FlushFileBuffers(f);
  if(!CloseHandle(f))ok=0;
  if(!ok){DeleteFileA(tmp);return 0;}
  DeleteFileA(backup);
  if(!MoveFileA(path,backup) && GetLastError()!=2){DeleteFileA(tmp);return 0;}
  if(!MoveFileA(tmp,path)){MoveFileA(backup,path);return 0;}
  DeleteFileA(backup);notify_worker();return 1;
}
BOOL W32API CiukiCapturePrinterPortA(const char *local,const char *remote){
  GDI_GUARD;
  int port=capture_port(local);
  if(port<0)return fail(1200);                               /* ERROR_BAD_DEVICE */
  struct cp_capture capture;if(!capture_load(&capture))return 0;
  if(!remote){capture.printer[port]=CP_PRINTERS;return capture_save(&capture);}
  if(!cp_port_is_network(remote) || !cp_port_syntax(remote,w32_strlen(remote)))return fail(67);   /* ERROR_BAD_NET_NAME */
  struct cp_config *c=config_load();if(!c)return 0;
  unsigned found=CP_PRINTERS;
  for(unsigned i=0;i<CP_PRINTERS && found==CP_PRINTERS;i++)if(c->printers[i].present && !w32_stricmp(c->printers[i].port,remote))found=i;
  gdi_free(c,sizeof(*c));
  if(found==CP_PRINTERS){
    char name[64];if(!local_copy(name,sizeof(name),remote)){const char *share=remote+w32_strlen(remote);while(share>remote && share[-1]!='\\' && share[-1]!='/')share--;if(!local_copy(name,sizeof(name),share))return fail(206);}
    PRINTER_INFO_2A info={0};info.pPrinterName=name;info.pPortName=(char *)remote;info.pDriverName=NATIVE_DRIVER;info.pPrintProcessor="WinPrint";info.pDatatype="RAW";
    for(char *q=name;*q;q++)if(*q=='\\' || *q==',')*q='/';
    void *h=add_printer(0,2,&info,0,1);if(!h)return 0;   /* a captured network printer is this user's connection */
    ClosePrinter(h);
    if(!(c=config_load()))return 0;
    for(unsigned i=0;i<CP_PRINTERS && found==CP_PRINTERS;i++)if(c->printers[i].present && !w32_stricmp(c->printers[i].port,remote))found=i;
    gdi_free(c,sizeof(*c));
    if(found==CP_PRINTERS)return fail(1801);
  }
  capture.printer[port]=found;
  return capture_save(&capture);
}
/* The network path LPTn is captured to, for WNetGetConnection/WNetEnumResource. */
BOOL W32API CiukiPrinterPortCaptureA(const char *local,char *remote,DWORD capacity){
  GDI_GUARD;
  int port=capture_port(local);
  if(port<0 || !remote)return fail(1200);
  struct cp_capture capture;if(!capture_load(&capture))return 0;
  if(capture.printer[port]>=CP_PRINTERS)return fail(2250);  /* ERROR_NOT_CONNECTED */
  struct cp_config *c=config_load();if(!c)return 0;
  const struct cp_printer *p=&c->printers[capture.printer[port]];
  int ok=p->present && cp_port_is_network(p->port) ? (local_copy(remote,capacity,p->port)?1:fail(234)) : fail(2250);
  gdi_free(c,sizeof(*c));
  return ok;
}
static int device_mode(struct cp_page *page, const void *input, int wide) {
  if (!input)
    return 1;
  const uint8_t *m = input;
  unsigned base = wide ? 68 : 36;
  if (w32_u16(m + base) < base + 24)
    return fail(13);
  DWORD fields = w32_u32(m + base + 4);
  if (fields & 1u) {
    unsigned n = w32_u16(m + base + 8);
    if (n != 1 && n != 2)
      return fail(87);
    page->landscape = n == 2;
  }
  if (fields & 2u) {
    unsigned paper = w32_u16(m + base + 10);
    switch (paper) {
    case 1:
      page->width = 612;
      page->height = 792;
      break;
    case 5:
      page->width = 612;
      page->height = 1008;
      break;
    case 9:
      page->width = 595;
      page->height = 842;
      break;
    case 256: /* DMPAPER_USER requires both explicit dimensions. */
      if ((fields&12u)!=12u) return fail(87);
      break;
    default:
      return fail(50);
    }
  }
  if (fields & 4u)
    page->height = ((unsigned)w32_u16(m + base + 12) * 72 +127) / 254;
  if (fields & 8u)
    page->width = ((unsigned)w32_u16(m + base + 14) * 72 +127) / 254;
  if ((fields & 16u) && w32_u16(m + base + 16) != 100)
    return fail(50);
  if (fields & 0x100u)
    page->copies = w32_u16(m + base + 18);
  if (page->width < 144 || page->height < 144 || page->width > 2448 ||
      page->height > 2448 || !page->copies || page->copies > 99)
    return fail(87);
  return 1;
}
/* DEVMODE uses fixed Windows offsets; no host pointer layout is involved. */
static int printer_page_valid(const struct cp_printer *printer,const struct cp_page *p){
  unsigned w=p->landscape?p->height:p->width,h=p->landscape?p->width:p->height;
  if(p->left>=w || p->right>=w-p->left || p->top>=h || p->bottom>=h-p->top)return fail(87);
  if(printer->driver==CP_PCL && !((p->width==612 && (p->height==792 || p->height==1008)) || (p->width==595 && p->height==842)))return fail(50);
  return 1;
}
/* One DEVMODE writer serves PRINTER_INFO_2, JOB_INFO_2, DocumentProperties
 * and DeviceCapabilities (fx-bc-w32a fields, fx-bc-pr per-job page). Named
 * papers carry their canonical .1 mm sizes so A4 stays 2100 x 2970; PCL has
 * no custom paper, so it does not declare the length/width members. */
static DWORD mode_fields(const struct cp_printer *printer) {
  return printer->driver==CP_PCL ? 0xef13u : 0xef1fu;
}
static void mode_page(uint8_t *m,const struct cp_page *p,int wide) {
  unsigned base=wide?68:36;
  unsigned paper=p->width==612 && p->height==792?1:p->width==612 && p->height==1008?5:p->width==595 && p->height==842?9:256;
  w32_put16(m+base+8,p->landscape?2:1);
  w32_put16(m+base+10,paper);
  w32_put16(m+base+12,paper==1?2794:paper==5?3556:paper==9?2970:(p->height*254+36)/72);
  w32_put16(m+base+14,paper==9?2100:paper!=256?2159:(p->width*254+36)/72);
  w32_put16(m+base+18,p->copies?p->copies:1);
}
static void write_mode(void *out,const struct cp_printer *printer,const struct cp_page *p,int wide) {
  unsigned base=wide?68:36;
  uint8_t *m=out;w32_fill(m,0,printer_mode_size(wide));
  for(unsigned i=0;i<31 && printer->name[i];i++){
    if(wide)w32_put16(m+2*i,gdi_cp1252_unicode((uint8_t)printer->name[i]));else m[i]=(uint8_t)printer->name[i];
  }
  w32_put16(m+base-4,0x401);w32_put16(m+base-2,0x100);w32_put16(m+base,printer_mode_size(wide));
  w32_put32(m+base+4,mode_fields(printer));
  mode_page(m,p,wide);
  w32_put16(m+base+16,100);
  w32_put16(m+base+20,7);   /* DMBIN_AUTO */
  w32_put16(m+base+22,96);  /* scalar printer DC resolution */
  w32_put16(m+base+24,1);   /* monochrome device */
  w32_put16(m+base+26,1);   /* simplex */
  w32_put16(m+base+28,96);
  w32_put16(m+base+30,2);   /* rasterize TrueType */
}
/* DocumentProperties may name the printer without a handle (Wine/COMDLG32). */
static int printer_named(const char *name,struct cp_printer *out) {
  if(!name || !*name)return fail(1801);
  struct cp_config *c=config_load();if(!c)return 0;
  int found=0;
  for(unsigned i=0;i<CP_PRINTERS;i++)if(c->printers[i].present && !w32_stricmp(name,c->printers[i].name)){*out=c->printers[i];found=1;break;}
  gdi_free(c,sizeof(*c));
  return found?1:fail(1801);
}
static LONG document_properties(void *owner,void *handle,const char *name,void *out,const void *in,DWORD flags,int wide) {
  struct cp_printer printer;
  if(handle){
    /* Read the shared configuration: a DM_UPDATE through another handle
     * is the current default for every open handle. */
    gdi_lock();struct printer_handle *h=lookup(handle);
    struct cp_config *c=h?config_load():0;
    int loaded=c!=0,present=c && c->printers[h->index].present;
    if(present)printer=c->printers[h->index];
    if(c)gdi_free(c,sizeof(*c));gdi_unlock(0);
    if(!present){if(loaded)fail(1801);return -1;}
    if(name && *name && w32_stricmp(name,printer.name) && w32_stricmp(name,printer.port)){fail(1801);return -1;}
  }else if(!printer_named(name,&printer))return -1;
  if(!flags)return (LONG)printer_mode_size(wide);
  if(flags&~15u || ((flags&2u) && !out) || ((flags&8u) && !in)){fail(87);return -1;}
  uint8_t mode[220];write_mode(mode,&printer,&printer.page,wide);
  unsigned base=wide?68:36;
  if(flags&8u){
    const uint8_t *src=in;
    unsigned size=w32_u16(src+base);
    if(size<base+24 || w32_u16(src+base+2)){fail(13);return -1;}
    DWORD fields=w32_u32(src+base+4);
    /* Each declared member must lie inside dmSize, including old Win3.x modes. */
    static const DWORD bits[]={1,2,4,8,16,0x100,0x200,0x400,0x800,0x1000,0x2000,0x4000,0x8000};
    for(unsigned i=0;i<13;i++)if(fields&bits[i]){
      if(size<base+10+2*i){fail(13);return -1;}
      w32_copy(mode+base+8+2*i,src+base+8+2*i,2);
    }
    unsigned orientation=w32_u16(mode+base+8),paper=w32_u16(mode+base+10);
    unsigned copies=w32_u16(mode+base+18);
    if((orientation!=1 && orientation!=2) || (paper!=1 && paper!=5 && paper!=9 && paper!=256) ||
       !copies || copies>99 || w32_u16(mode+base+16)!=100 ||
       w32_u16(mode+base+20)!=7 || (int16_t)w32_u16(mode+base+22)>96 ||
       w32_u16(mode+base+24)!=1 || w32_u16(mode+base+26)!=1 ||
       w32_u16(mode+base+28)!=96 || w32_u16(mode+base+32)!=0){fail(87);return -1;}
    /* Choosing a named paper overrides stale dimensions unless the caller
     * explicitly supplies custom dimensions. */
    if((fields&2u) && !(fields&12u) && paper!=256){
      w32_put16(mode+base+12,paper==1?2794:paper==5?3556:2970);
      w32_put16(mode+base+14,paper==9?2100:2159);
    }
    if(w32_u16(mode+base+12)<508 || w32_u16(mode+base+12)>8636 ||
       w32_u16(mode+base+14)<508 || w32_u16(mode+base+14)>8636){fail(87);return -1;}
    int quality=(int16_t)w32_u16(mode+base+22);
    if(!quality || quality< -4){fail(87);return -1;}
    if(quality<0)w32_put16(mode+base+22,96);
  }
  struct cp_page page=printer.page;
  if(!device_mode(&page,mode,wide) || !printer_page_valid(&printer,&page))return -1;
  if(flags&4u){
    int result=gdi_printer_prompt((DWORD)(uintptr_t)owner,printer.name,&page,printer.driver);
    if(result!=1)return result;
    if(!printer_page_valid(&printer,&page))return -1;
    mode_page(mode,&page,wide);
  }
  if(flags&1u){
    /* Which side holds the printer decides which record and lock the change needs. */
    unsigned where=CP_PRINTERS;
    struct cp_config *probe=config_load();
    if(probe){for(unsigned i=0;i<CP_PRINTERS;i++)if(probe->printers[i].present && !w32_stricmp(probe->printers[i].name,printer.name)){where=i;break;}gdi_free(probe,sizeof(*probe));}
    if(where==CP_PRINTERS){fail(1801);return -1;}
    int user=slot_is_user(where);
    if(!config_lock(user))return -1;
    struct cp_config *c=config_read(user);
    int found=0,ok=0;
    if(c){
      for(unsigned i=0;i<CP_PRINTERS;i++)if(c->printers[i].present && !w32_stricmp(c->printers[i].name,printer.name)){
        c->printers[i].page=page;c->printers[i].present&=~CP_PAPER_AUTO;found=1;where=i;break;
      }
      if(found)ok=save_config(c,where);else fail(1801);
      gdi_free(c,sizeof(*c));
    }
    config_unlock(user);
    if(!ok)return -1;
    if(handle){gdi_lock();struct printer_handle *h=lookup(handle);if(h)h->printer.page=page;gdi_unlock(0);}
  }
  if(flags&2u)w32_copy(out,mode,printer_mode_size(wide));
  return 1;
}
LONG W32API DocumentPropertiesA(void *owner,void *h,char *name,void *out,void *in,DWORD f){
  return document_properties(owner,h,name,out,in,f,0);
}
LONG W32API DocumentPropertiesW(void *owner,void *h,WCHAR *name,void *out,void *in,DWORD f){
  char n[CP_PATH];if(name && !narrow(n,sizeof(n),name))return -1;
  return document_properties(owner,h,name?n:0,out,in,f,1);
}
BOOL W32API PrinterProperties(void *owner,void *h){return document_properties(owner,h,0,0,0,5,0)==1;}
LONG W32API AdvancedDocumentPropertiesA(void *owner,void *h,char *n,void *o,void *i){return document_properties(owner,h,n,o,i,i?14:6,0);}
LONG W32API AdvancedDocumentPropertiesW(void *owner,void *h,WCHAR *n,void *o,void *i){return DocumentPropertiesW(owner,h,n,o,i,i?14:6);}
static int capabilities(const char *name,const char *port,unsigned cap,void *out,const void *mode,int wide){
  struct cp_config *c=config_load();if(!c)return -1;
  int i=select_printer(c,name);
  if(i<0 || (port && *port && w32_stricmp(port,c->printers[i].port))){gdi_free(c,sizeof(*c));fail(1801);return -1;}
  struct cp_printer p=c->printers[i];gdi_free(c,sizeof(*c));
  if(!device_mode(&p.page,mode,wide))return -1;
  static const uint16_t ids[]={1,5,9};
  static const int sizes[3][2]={{2159,2794},{2159,3556},{2100,2970}};
  static const char *const names[]={"Letter","Legal","A4"};
  switch(cap){
    case 1:return (int)mode_fields(&p); /* DC_FIELDS */
    case 2:if(out)for(unsigned j=0;j<3;j++)w32_put16((uint8_t *)out+2*j,ids[j]);return 3;
    case 3:if(out)for(unsigned j=0;j<3;j++)for(unsigned k=0;k<2;k++)w32_put32((uint8_t *)out+8*j+4*k,(DWORD)sizes[j][k]);return 3;
    case 4:return 144*254/72|(144*254/72)<<16;
    case 5:return 2448*254/72|(2448*254/72)<<16;
    case 6:if(out)w32_put16(out,7);return 1; /* DMBIN_AUTO */
    case 7:case 9:case 14:case 19:case 22:case 32:return 0; /* duplex, extra bytes, file dependencies, orientation, collate, colour */
    case 8:return (int)printer_mode_size(wide);
    case 10:return 0x401;
    case 11:return 0x100;
    case 13:if(out){w32_put32(out,96);w32_put32((uint8_t *)out+4,96);}return 1;
    case 15:return 2; /* DCTT_BITMAP */
    case 12:case 16:{
      unsigned count=cap==12?1:3,chars=cap==12?24:64;
      if(out){w32_fill(out,0,count*chars*(wide?2:1));for(unsigned j=0;j<count;j++){
        const char *n=cap==12?"Automatic":names[j];
        for(unsigned k=0;n[k];k++)if(wide)w32_put16((uint8_t *)out+2*(j*chars+k),(uint8_t)n[k]);else ((char *)out)[j*chars+k]=n[k];
      }}return (int)count;
    }
    case 17:return 90;
    case 18:return 99;
    case 20:return 1; /* DC_TRUETYPE */
    default:fail(50);return -1;
  }
}
int W32API DeviceCapabilitiesA(const char *n,const char *p,uint16_t c,char *o,const void *m){
  GDI_GUARD;return capabilities(n,p,c,o,m,0);
}
int W32API DeviceCapabilitiesW(const WCHAR *n,const WCHAR *p,uint16_t c,WCHAR *o,const void *m){
  GDI_GUARD;char name[CP_PATH],port[CP_PATH];if(!narrow(name,sizeof(name),n)||!narrow(port,sizeof(port),p))return -1;
  return capabilities(n?name:0,p?port:0,c,o,m,1);
}
static BOOL driver_info(void *handle,const char *environment,DWORD level,void *out,DWORD bytes,DWORD *needed,int wide){
  if(!lookup(handle))return 0;
  if(!needed)return fail(87);*needed=0;
  if(environment && *environment && w32_stricmp(environment,"Windows 4.0") && w32_stricmp(environment,"Windows x86"))return fail(1805);
  DWORD record=level==1?sizeof(DRIVER_INFO_1A):level==2?sizeof(DRIVER_INFO_2A):level==3?sizeof(DRIVER_INFO_3A):level==5?sizeof(DRIVER_INFO_5A):0;
  if(!record)return fail(124);
  const char *strings[]={"CiukiOS native","Windows 4.0","C:\\Windows\\System\\gdi32.dll","","C:\\Windows\\System\\gdi32.dll","","","","RAW"};
  unsigned count=level==1?1:level==3?9:5;
  DWORD size=record;for(unsigned j=0;j<count;j++)size+=str_bytes(strings[j],wide);
  if(level==3)size+=wide?2:1; /* empty dependent-files MULTI_SZ has two NULs */
  *needed=size;if(!out || bytes<size)return fail(122);
  w32_fill(out,0,record);uint8_t *next=(uint8_t *)out+record;
  if(level==1){((DRIVER_INFO_1A *)out)->pName=pack_string(&next,strings[0],wide);return 1;}
  DRIVER_INFO_2A *d=out;d->cVersion=0; /* Windows 4.0 universal native driver */
  d->pName=pack_string(&next,strings[0],wide);d->pEnvironment=pack_string(&next,strings[1],wide);
  d->pDriverPath=pack_string(&next,strings[2],wide);d->pDataFile=pack_string(&next,strings[3],wide);d->pConfigFile=pack_string(&next,strings[4],wide);
  if(level==3){
    DRIVER_INFO_3A *r=out;r->pHelpFile=pack_string(&next,"",wide);
    r->pDependentFiles=pack_string(&next,"",wide);(void)pack_string(&next,"",wide);
    r->pMonitorName=pack_string(&next,"",wide);r->pDefaultDataType=pack_string(&next,"RAW",wide);
  }else if(level==5){DRIVER_INFO_5A *r=out;r->dwConfigVersion=r->dwDriverVersion=0x100;}
  return 1;
}
BOOL W32API GetPrinterDriverA(void *h,char *env,DWORD l,void *o,DWORD b,DWORD *n){GDI_GUARD;return driver_info(h,env,l,o,b,n,0);}
BOOL W32API GetPrinterDriverW(void *h,WCHAR *env,DWORD l,void *o,DWORD b,DWORD *n){GDI_GUARD;char e[64];if(!narrow(e,sizeof(e),env))return 0;return driver_info(h,env?e:0,l,o,b,n,1);}
HDC gdi_printer_reset(HDC dc,const void *mode,int wide){
  struct dc *d=gdi_dc(dc);if(!d || !d->printer){fail(6);return 0;}
  struct printer_dc *p=d->printer;struct printer_handle *h=lookup(p->handle);
  if(p->page){fail(1906);return 0;}
  struct cp_page page=h->printer.page;if(!device_mode(&page,mode,wide) || !printer_page_valid(&h->printer,&page))return 0;
  unsigned w=(page.landscape?page.height:page.width)*4/3,height=(page.landscape?page.width:page.height)*4/3;
  unsigned pitch=(w+7)/8,size=pitch*height,cols=w/8,rows=height/16;
  uint8_t *bits=gdi_alloc(size);if(!bits)return 0;
  char *text=p->text?gdi_alloc(cols*rows):0;
  if(p->text && !text){gdi_free(bits,size);return 0;}
  w32_fill(bits,255,size);
  gdi_free(d->surface.bits,p->size);gdi_free(p->text,p->columns*p->rows);
  p->text=text;p->width=w;p->height=height;p->pitch=pitch;p->size=size;p->columns=cols;p->rows=rows;
  d->surface.bits=bits;d->surface.width=w;d->surface.height=height;d->surface.pitch=pitch;d->surface.size=size;
  h->printer.page=page;if(h->job.id)h->job.page=page;
  gdi_dc_reset_state(d);
  return dc;
}

HDC gdi_printer_create(const char *driver, const char *device,
                       const char *output, const void *mode, int wide) {
  (void)driver; /* The installed printer selects its native driver. */
  void *handle = 0;
  if (!OpenPrinterA((char *)device, &handle, 0))
    return 0;
  struct printer_handle *h = lookup(handle);
  if (printer_bound(h->index, h->printer.name) < 0) {       /* the binding is unreadable: the driver is unknown */
    ClosePrinter(handle);
    fail(1797);
    return 0;
  }
  if (!device_mode(&h->printer.page, mode, wide) || !printer_page_valid(&h->printer,&h->printer.page)) {
    ClosePrinter(handle);
    return 0;
  }
  struct printer_dc *p = gdi_alloc(sizeof(*p));
  if (!p) {
    ClosePrinter(handle);
    return 0;
  }
  if (!copy_name(p->output, sizeof(p->output), output && !w32_stricmp(output,"FILE:") ? "FILE:" : "")) {
    gdi_free(p, sizeof(*p));
    ClosePrinter(handle);
    return 0;
  }
  p->handle = handle;
  p->width = h->printer.page.width * 4 / 3;
  p->height = h->printer.page.height * 4 / 3;
  if (h->printer.page.landscape) {
    unsigned n = p->width;
    p->width = p->height;
    p->height = n;
  }
  p->pitch = (p->width + 7) / 8;
  p->size = p->pitch * p->height;
  if (h->printer.driver == CP_TEXT) {
    p->columns = p->width / 8;
    p->rows = p->height / 16;
    p->text = gdi_alloc(p->columns * p->rows);
    if (!p->text) {
      gdi_free(p, sizeof(*p));
      ClosePrinter(handle);
      return 0;
    }
  }

  uint8_t *bits = gdi_alloc(p->size);
  if (!bits) {
    gdi_free(p->text, p->columns * p->rows);
    gdi_free(p, sizeof(*p));
    ClosePrinter(handle);
    return 0;
  }
  w32_fill(bits, 255, p->size);
  struct w32_dib surface = {.bits = bits,
                            .size = p->size,
                            .width = p->width,
                            .height = p->height,
                            .pitch = p->pitch,
                            .bpp = 1,
                            .top_down = 1,
                            .color_count = 2,
                            .colors = {0, 0xffffff}};
  HDC dc = w32_gdi_surface_dc(&surface, (POINT){0, 0}, 0, 0);
  if (!dc) {
    gdi_free(bits, p->size);
    gdi_free(p->text, p->columns * p->rows);
    gdi_free(p, sizeof(*p));
    ClosePrinter(handle);
    return 0;
  }
  gdi_dc(dc)->printer = p;
  return dc;
}
void gdi_printer_free(struct dc *d) {
  struct printer_dc *p = d->printer;
  if (!p)
    return;
  ClosePrinter(p->handle);
  gdi_free(p->text, p->columns * p->rows);
  gdi_free(d->surface.bits, p->size);
  gdi_free(p, sizeof(*p));
  d->printer = 0;
}
void gdi_printer_exit(void) {
  for (unsigned i = 0; i < HANDLES; i++)
    if (handles[i].used)
      ClosePrinter((void *)(uintptr_t)((handles[i].generation << 5) | (i + 1)));
}
int gdi_printer_caps(struct dc *d, int cap) {
  struct printer_dc *p = d->printer;
  switch (cap) {
  case 0:
    return 0x400;
  case 2:
    return 2;
  case 4:
  case 6:
  {
    const struct cp_page *page=&lookup(p->handle)->printer.page;
    unsigned points=(cap==4)^page->landscape?page->width:page->height;
    return (int)((points*254+360)/720);
  }
  case 8:
  case 110:
    return (int)p->width;
  case 10:
  case 111:
    return (int)p->height;
  case 12:
  case 14:
    return 1;
  case 24:
    return 2;
  case 28:
    return 0x3e;
  case 30:
    return 0x1e;
  case 32:
    return 0x7f;
  case 34:
    return 0x1ff;
  case 38:
    return 0x8e99;
  case 88:
  case 90:
    return 96;
  case 112:
  case 113:
    return 0;
  case 114:
  case 115:
    return 100;
  default:
    return 0;
  }
}
static int print_write(struct printer_dc *p, const void *data, unsigned bytes) {
  DWORD put;
  return WritePrinter(p->handle, data, bytes, &put);
}
static int print_string(struct printer_dc *p, const char *s) {
  return print_write(p, s, w32_strlen(s));
}
static int print_number(struct printer_dc *p, unsigned n) {
  char digits[12];
  unsigned i = sizeof(digits);
  do {
    digits[--i] = (char)('0' + n % 10);
    n /= 10;
  } while (n);
  return print_write(p, digits + i, sizeof(digits) - i);
}
static int start_doc(HDC dc, const void *info) {
  GDI_GUARD;
  struct dc *d = gdi_dc(dc);
  const DOCINFOA *doc = info;
  if (!d || !d->printer) {
    fail(6);
    return -1;
  }
  struct printer_dc *p = d->printer;
  if (!doc || doc->cbSize < (int)sizeof(*doc) || doc->fwType || p->document ||
      (doc->lpszDatatype && w32_stricmp(doc->lpszDatatype, "RAW") && w32_stricmp(doc->lpszDatatype,"EMF"))) {
    fail(87);
    return -1;
  }
  /* fx-pointprint c28: a printer bound to an installed Windows driver always spools EMF from a DC: the driver host renders
   * it (CiukiOS's own PCL/PostScript output would bypass the driver). */
  const struct printer_handle *bound_handle = lookup(p->handle);
  int bound = printer_bound(bound_handle->index, bound_handle->printer.name) == 1;
  DOC_INFO_1A raw = {doc->lpszDocName,
                     doc->lpszOutput ? doc->lpszOutput
                                     : (p->output[0] ? p->output : 0),
                     bound ? "EMF" : doc->lpszDatatype ? doc->lpszDatatype :
                       bound_handle->printer.driver!=CP_POSTSCRIPT ? "EMF" : "RAW"};
  DWORD id = StartDocPrinterA(p->handle, 1, &raw);
  if (!id)
    return -1;
  p->document = 1;
  struct printer_handle *h = lookup(p->handle);
  if (h->printer.driver == CP_POSTSCRIPT && !h->emf &&
      !print_string(p, "%!PS-Adobe-3.0\n")) {
    AbortDoc(dc);
    return -1;
  }
  if (h->printer.driver == CP_PCL && !h->emf && !print_string(p, "\033E")) {
    AbortDoc(dc);
    return -1;
  }
  return (int)id;
}
#include "printer_file.inc"
int W32API StartDocA(HDC dc, const void *info) {
  DOCINFOA copy;
  BOOL prompt=0;
  {
    GDI_GUARD;
    struct dc *d=gdi_dc(dc); const DOCINFOA *doc=info;
    if (!d || !d->printer) { fail(6);return -1; }
    struct printer_dc *printer=d->printer;
    if (!doc || doc->cbSize<(int)sizeof(*doc) || doc->fwType || printer->document ||
        (doc->lpszDatatype && w32_stricmp(doc->lpszDatatype,"RAW") && w32_stricmp(doc->lpszDatatype,"EMF"))) { fail(87);return -1; }
    copy=*doc;
    const char *out=copy.lpszOutput ? copy.lpszOutput : printer->output;
    prompt=out && !w32_stricmp(out,"FILE:");
    /* fx-bc-w32q round 5: the application's AbortProc is asked before the
     * document starts (Wine 10.0 dlls/gdi32/dc.c StartDocW: a FALSE answer
     * returns 0) and while a page is spooled (EndPage, as Windows 9x GDI
     * does while it bands a page), never by StartPage: Wine's comdlg32
     * printdlg test "AbortProc got called unexpectedly by StartPage". */
    if (d->abort_proc && !d->abort_proc(dc,0)) return 0;
  }
  char filename[260]={0};
  if (prompt) {
    if (!printer_output_file(filename)) return -1;
    copy.lpszOutput=filename;
  }
  return start_doc(dc,&copy);
}
int W32API StartDocW(HDC dc, const void *info) {
  const DOCINFOW *w = info;
  if (!w || w->cbSize < (int)sizeof(*w)) {
    fail(87);
    return -1;
  }
  char title[CP_TITLE], out[CP_PATH], type[32];
  if (!narrow(title, sizeof(title), w->lpszDocName) ||
      !narrow(out, sizeof(out), w->lpszOutput) ||
      !narrow(type, sizeof(type), w->lpszDatatype))
    return -1;
  DOCINFOA a = {sizeof(a), w->lpszDocName ? title : 0, w->lpszOutput ? out : 0,
                w->lpszDatatype ? type : 0, w->fwType};
  return StartDocA(dc, &a);
}
int W32API StartPage(HDC dc) {
  GDI_GUARD;
  struct dc *d = gdi_dc(dc);
  if (!d || !d->printer) {
    fail(6);
    return -1;
  }
  struct printer_dc *p = d->printer;
  if (!p->document || p->page || !StartPagePrinter(p->handle)) {
    fail(1906);
    return -1;
  }
  w32_fill(d->surface.bits, 255, p->size);
  if (p->text)
    w32_fill(p->text, ' ', p->columns * p->rows);
  p->page = 1;
  return 1;
}
static void print_emf_geometry(uint8_t header[88],const struct printer_dc *p){
  const struct cp_page *page=&lookup(p->handle)->printer.page;
  unsigned w=page->landscape?page->height:page->width;
  unsigned h=page->landscape?page->width:page->height;
  w32_put32(header+16,p->width-1);w32_put32(header+20,p->height-1);
  /* Physical paper must survive the lossy points-to-pixels conversion.
   * rclFrame is in .01 mm; szlDevice remains the raster's pixel size. */
  w32_put32(header+32,(w*2540+36)/72);w32_put32(header+36,(h*2540+36)/72);
  w32_put32(header+72,p->width);w32_put32(header+76,p->height);
  w32_put32(header+80,(w*254+360)/720);w32_put32(header+84,(h*254+360)/720);
}
static int print_text_emf(struct printer_dc *p){
  unsigned total=108,records=2;
  for(unsigned y=0;y<p->rows;y++){
    unsigned n=p->columns;while(n && p->text[y*p->columns+n-1]==' ')n--;
    if(n){total+=76+((n+3)&~3u);records++;}
  }
  uint8_t header[88]={0};w32_put32(header,1);w32_put32(header+4,88);
  print_emf_geometry(header,p);
  w32_put32(header+40,0x464d4520);w32_put32(header+44,0x10000);
  w32_put32(header+48,total);w32_put32(header+52,records);w32_put16(header+56,1);
  if(!print_write(p,header,sizeof(header)))return 0;
  for(unsigned y=0;y<p->rows;y++){
    unsigned n=p->columns;while(n && p->text[y*p->columns+n-1]==' ')n--;if(!n)continue;
    uint8_t record[76]={0},zero[3]={0};w32_put32(record,83);w32_put32(record+4,76+((n+3)&~3u));
    w32_put32(record+16,p->width-1);w32_put32(record+20,p->height-1);
    w32_put32(record+24,1);w32_put32(record+28,0x3f800000);w32_put32(record+32,0x3f800000);
    w32_put32(record+40,y*16);w32_put32(record+44,n);w32_put32(record+48,76);
    if(!print_write(p,record,sizeof(record)) || !print_write(p,p->text+y*p->columns,n) || !print_write(p,zero,((n+3)&~3u)-n))return 0;
  }
  uint8_t eof[20]={0};w32_put32(eof,14);w32_put32(eof+4,20);w32_put32(eof+16,20);return print_write(p,eof,sizeof(eof));
}
static int print_emf_page(struct printer_dc *p,const struct dc *d){
  /* Tile large pages so every standard DIB record fits the existing native
   * player's input limits. The physical frame and all drawing coordinates
   * still cover the entire paper, including Legal and landscape pages. */
  unsigned total=108,records=2;
  for(unsigned x=0;x<p->width;){
    unsigned w=p->width-x;if(w>2048)w=2048;
    unsigned limit=1048576u/w;if(limit>2048)limit=2048;
    for(unsigned y=0;y<p->height;){unsigned h=p->height-y;if(h>limit)h=limit;
      total+=128+(w+31)/32*4*h;records++;y+=h;}
    x+=w;
  }
  uint8_t header[88]={0},eof[20]={0};
  w32_put32(header,1);w32_put32(header+4,88);
  print_emf_geometry(header,p);
  w32_put32(header+40,0x464d4520);w32_put32(header+44,0x10000);
  w32_put32(header+48,total);w32_put32(header+52,records);w32_put16(header+56,1);
  int ok=print_write(p,header,sizeof(header));
  for(unsigned x=0;ok && x<p->width;){
    unsigned w=p->width-x;if(w>2048)w=2048;
    unsigned limit=1048576u/w;if(limit>2048)limit=2048;
    for(unsigned y=0;ok && y<p->height;){
      unsigned height=p->height-y;if(height>limit)height=limit;
      unsigned stride=(w+31)/32*4,bits=stride*height,rowbytes=(w+7)/8;
      uint8_t record[128]={0};
      w32_put32(record,81);w32_put32(record+4,128+bits);
      w32_put32(record+8,x);w32_put32(record+12,y);w32_put32(record+16,x+w-1);w32_put32(record+20,y+height-1);
      w32_put32(record+24,x);w32_put32(record+28,y);
      w32_put32(record+40,w);w32_put32(record+44,height);
      w32_put32(record+48,80);w32_put32(record+52,48);w32_put32(record+56,128);w32_put32(record+60,bits);
      w32_put32(record+68,0xcc0020);w32_put32(record+72,w);w32_put32(record+76,height);
      w32_put32(record+80,40);w32_put32(record+84,w);w32_put32(record+88,0u-height);
      w32_put16(record+92,1);w32_put16(record+94,1);w32_put32(record+100,bits);
      w32_put32(record+112,2);w32_put32(record+124,0xffffff);
      ok=print_write(p,record,sizeof(record));
      static const uint8_t padding[3]={0};
      for(unsigned row=0;ok && row<height;row++)
        ok=print_write(p,d->surface.bits+(y+row)*p->pitch+x/8,rowbytes) && print_write(p,padding,stride-rowbytes);
      y+=height;
    }
    x+=w;
  }
  w32_put32(eof,14);w32_put32(eof+4,20);w32_put32(eof+16,20);
  return ok && print_write(p,eof,sizeof(eof));
}
int W32API EndPage(HDC dc) {
  GDI_GUARD;
  struct dc *d = gdi_dc(dc);
  if (!d || !d->printer) {
    fail(6);
    return -1;
  }
  struct printer_dc *p = d->printer;
  if (!p->page) {
    fail(1906);
    return -1;
  }
  if (d->abort_proc && !d->abort_proc(dc, 0)) {
    AbortDoc(dc);
    fail(63);
    return -1;
  }
  struct printer_handle *h = lookup(p->handle);
  int ok = 1;
  if(h->emf){
    ok=h->printer.driver==CP_TEXT?print_text_emf(p):print_emf_page(p,d);
  } else if (h->printer.driver == CP_TEXT) {
    unsigned last = p->rows;
    while (last) {
      unsigned x;
      for (x = 0; x < p->columns; x++)
        if (p->text[(last - 1) * p->columns + x] != ' ')
          break;
      if (x < p->columns)
        break;
      last--;
    }
    for (unsigned y = 0; ok && y < last; y++) {
      unsigned n = p->columns;
      while (n && p->text[y * p->columns + n - 1] == ' ')
        n--;
      ok = print_write(p, p->text + y * p->columns, n) &&
           print_string(p, "\r\n");
    }
    if (ok)
      ok = print_string(p, "\f");
  } else if (h->printer.driver == CP_POSTSCRIPT) {
    unsigned paper_width = h->printer.page.landscape ? h->printer.page.height
                                                     : h->printer.page.width;
    unsigned paper_height = h->printer.page.landscape ? h->printer.page.width
                                                      : h->printer.page.height;
    ok = print_string(p, "<< /PageSize [") && print_number(p, paper_width) &&
         print_string(p, " ") && print_number(p, paper_height) &&
         print_string(p, "] >> setpagedevice\ngsave\n") &&
         print_number(p, paper_width) && print_string(p, " ") &&
         print_number(p, paper_height) && print_string(p, " scale\n") &&
         print_number(p, p->width) && print_string(p, " ") &&
         print_number(p, p->height) && print_string(p, " 1 [") &&
         print_number(p, p->width) && print_string(p, " 0 0 -") &&
         print_number(p, p->height) && print_string(p, " 0 ") &&
         print_number(p, p->height) && print_string(p, "]\n{currentfile ") &&
         print_number(p, p->pitch) &&
         print_string(p, " string readhexstring pop} image\n");
    static const char hex[] = "0123456789abcdef";
    char row[512];
    unsigned at = 0;
    for (unsigned i = 0; ok && i < p->size; i++) {
      unsigned b = d->surface.bits[i];
      row[at++] = hex[b >> 4];
      row[at++] = hex[b & 15];
      if (at == sizeof(row)) {
        ok = print_write(p, row, at);
        at = 0;
      }
    }
    if (ok && at)
      ok = print_write(p, row, at);
    if (ok)
      ok = print_string(p, "\ngrestore showpage\n");
  } else {
    /* Standard PCL5 raster resolutions include 100 DPI, not GDI's 96.
     * Resample the logical page so its physical dimensions remain constant. */
    unsigned width = (p->width * 100 + 95) / 96,
             height = (p->height * 100 + 95) / 96;
    unsigned pitch = (width + 7) / 8;
    unsigned paper =
        h->printer.page.width == 612 && h->printer.page.height == 792    ? 2
        : h->printer.page.width == 612 && h->printer.page.height == 1008 ? 3
        : h->printer.page.width == 595 && h->printer.page.height == 842  ? 26
                                                                         : 0;
    if (paper)
      ok = print_string(p, "\033&l") && print_number(p, paper) &&
           print_string(p, "A");
    ok = ok && print_string(p, "\033&l") &&
         print_number(p, h->printer.page.landscape ? 1 : 0) &&
         print_string(p, "O");
    ok = ok && print_string(p, "\033*t100R\033*r") && print_number(p, width) &&
         print_string(p, "S\033*r1A\033*b0M");
    uint8_t row[512];
    for (unsigned y = 0; ok && y < height; y++) {
      w32_fill(row, 0, pitch);
      for (unsigned x = 0; x < width; x++)
        if (!w32_dib_raw(&d->surface, (int)(x * 96 / 100), (int)(y * 96 / 100)))
          row[x / 8] |= (uint8_t)(0x80u >> (x & 7));
      ok = print_string(p, "\033*b") && print_number(p, pitch) &&
           print_string(p, "W") && print_write(p, row, pitch);
    }
    if (ok)
      ok = print_string(p, "\033*rB\f");
  }
  if (!ok || !EndPagePrinter(p->handle))
    return -1;
  p->page = 0;
  return 1;
}
int W32API EndDoc(HDC dc) {
  GDI_GUARD;
  struct dc *d = gdi_dc(dc);
  if (!d || !d->printer) {
    fail(6);
    return -1;
  }
  struct printer_dc *p = d->printer;
  if (!p->document || p->page || !EndDocPrinter(p->handle)) {
    fail(1906);
    return -1;
  }
  p->document = 0;
  return 1;
}
int W32API AbortDoc(HDC dc) {
  GDI_GUARD;
  struct dc *d = gdi_dc(dc);
  if (!d || !d->printer) {
    fail(6);
    return -1;
  }
  struct printer_dc *p = d->printer;
  if (!AbortPrinter(p->handle))
    return -1;
  p->document = p->page = 0;
  return 1;
}
static DWORD job_status(unsigned state) {
  return state == CP_PAUSED     ? JOB_STATUS_PAUSED
         : state == CP_PRINTING ? JOB_STATUS_PRINTING
         : state == CP_OFFLINE  ? JOB_STATUS_OFFLINE
         : state == CP_ERROR    ? JOB_STATUS_ERROR
                                : 0;
}
static int get_job(struct printer_handle *h, unsigned id, struct cp_job *job) {
  char path[300];
  if (!id || id > CP_JOBS)
    return 0;
  job_path(path, id, "job");
  return read_record(path, job, sizeof(*job)) && job->magic == CP_JOB_MAGIC &&
         job->version == 1 && job->id == id && job->printer == h->index &&
         !job->title[CP_TITLE - 1];
}
static void job_details(unsigned id,struct cp_details *out){
  char path[300];job_path(path,id,"details");
  if(!read_record(path,out,sizeof(*out)) || out->magic!=CP_DETAILS_MAGIC ||
     out->user[63] || out->machine[63])w32_fill(out,0,sizeof(*out));
}
static const char *job_datatype(unsigned id){
  char path[300],type=0;job_path(path,id,"type");return read_record(path,&type,1) && type=='E'?"EMF":"RAW";
}
/* Optional files can change when a worker finishes and a producer reuses a
 * slot. Keep every variable-length value used by sizing and packing in one
 * request-local snapshot; never reread those files after checking capacity. */
struct job_snapshot {
  struct cp_job job;
  struct cp_details details;
  const char *datatype;
};
static void snapshot_job(struct job_snapshot *out,const struct cp_job *job){
  out->job=*job;
  job_details(job->id,&out->details);
  out->datatype=job_datatype(job->id);
}
static DWORD job_record(DWORD level){return level==1?sizeof(JOB_INFO_1A):level==2?sizeof(JOB_INFO_2A):0;}
static DWORD job_bytes(struct printer_handle *h,const struct job_snapshot *snapshot,DWORD level,int wide){
  const struct cp_job *j=&snapshot->job;const struct cp_details *d=&snapshot->details;
  DWORD size=job_record(level)+str_bytes(h->printer.name,wide)+str_bytes(j->title,wide)+
    str_bytes(snapshot->datatype,wide)+str_bytes(d->machine,wide)+str_bytes(d->user,wide)+str_bytes("",wide);
  if(level==2){size+=str_bytes(d->user,wide)+str_bytes("winprint",wide)+str_bytes("",wide)+str_bytes("CiukiOS native",wide);size=(size+3)&~3u;size+=wide?220:156;}
  return size;
}
static void pack_job(void *out,uint8_t **next,struct printer_handle *h,const struct job_snapshot *snapshot,DWORD level,int wide,unsigned position){
  const struct cp_job *j=&snapshot->job;const struct cp_details *d=&snapshot->details;
  w32_fill(out,0,job_record(level));
  void *printer=pack_string(next,h->printer.name,wide),*title=pack_string(next,j->title,wide),*type=pack_string(next,snapshot->datatype,wide);
  void *machine=pack_string(next,d->machine,wide),*user=pack_string(next,d->user,wide),*status=pack_string(next,"",wide);
  if(level==1){
    JOB_INFO_1A *r=out;r->JobId=j->id;r->pPrinterName=printer;r->pDocument=title;r->pDatatype=type;
    r->pMachineName=machine;r->pUserName=user;r->pStatus=status;r->Status=job_status(j->state);r->Priority=1;r->Position=position;
    r->TotalPages=d->pages;r->PagesPrinted=d->pages*j->completed;w32_copy(&r->Submitted,d->submitted,sizeof(r->Submitted));
  }else{
    JOB_INFO_2A *r=out;r->JobId=j->id;r->pPrinterName=printer;r->pDocument=title;r->pDatatype=type;
    r->pMachineName=machine;r->pUserName=user;r->pStatus=status;r->Status=job_status(j->state);r->Priority=1;r->Position=position;
    r->TotalPages=d->pages;r->PagesPrinted=d->pages*j->completed;r->Size=j->bytes;w32_copy(&r->Submitted,d->submitted,sizeof(r->Submitted));
    r->pNotifyName=pack_string(next,d->user,wide);r->pPrintProcessor=pack_string(next,"winprint",wide);
    r->pParameters=pack_string(next,"",wide);r->pDriverName=pack_string(next,"CiukiOS native",wide);
    *next=(uint8_t *)(((uintptr_t)*next+3)&~(uintptr_t)3);r->pDevMode=*next;
    write_mode(*next,&h->printer,&j->page,wide);*next+=wide?220:156;
  }
}
static BOOL enum_jobs(void *handle,DWORD first,DWORD count,DWORD level,void *out,DWORD bytes,DWORD *needed,DWORD *returned,int wide){
  struct printer_handle *h=lookup(handle);if(!h)return 0;
  if(!needed || !returned)return fail(87);*needed=*returned=0;
  DWORD record=job_record(level);if(!record)return fail(124);
  struct job_snapshot *jobs=gdi_alloc(sizeof(*jobs)*CP_JOBS);if(!jobs)return fail(8);
  struct cp_job job;unsigned position=0,n=0;
  for(unsigned id=1;id<=CP_JOBS;id++)if(get_job(h,id,&job)){
    if(position++<first)continue;if(n>=count)break;
    snapshot_job(&jobs[n],&job);*needed+=job_bytes(h,&jobs[n],level,wide);n++;
  }
  if(*needed && (!out || bytes<*needed)){gdi_free(jobs,sizeof(*jobs)*CP_JOBS);return fail(122);}
  uint8_t *next=n?(uint8_t *)out+record*n:0;
  for(unsigned i=0;i<n;i++)pack_job((uint8_t *)out+record*i,&next,h,&jobs[i],level,wide,first+i+1);
  *returned=n;gdi_free(jobs,sizeof(*jobs)*CP_JOBS);return 1;
}
static BOOL query_job(void *handle,DWORD id,DWORD level,void *out,DWORD bytes,DWORD *needed,int wide){
  struct printer_handle *h=lookup(handle);if(!h)return 0;
  if(!needed)return fail(87);*needed=0;
  if(!job_record(level))return fail(124);
  struct cp_job job;if(!get_job(h,id,&job))return fail(87);
  struct job_snapshot snapshot;snapshot_job(&snapshot,&job);
  *needed=job_bytes(h,&snapshot,level,wide);if(!out || bytes<*needed)return fail(122);
  uint8_t *next=(uint8_t *)out+job_record(level);unsigned position=1;
  for(unsigned n=1;n<id;n++){struct cp_job before;if(get_job(h,n,&before))position++;}
  pack_job(out,&next,h,&snapshot,level,wide,position);return 1;
}
BOOL W32API GetJobA(void *h,DWORD id,DWORD l,void *b,DWORD n,DWORD *needed){GDI_GUARD;return query_job(h,id,l,b,n,needed,0);}
BOOL W32API GetJobW(void *h,DWORD id,DWORD l,void *b,DWORD n,DWORD *needed){GDI_GUARD;return query_job(h,id,l,b,n,needed,1);}
BOOL W32API EnumJobsA(void *h, DWORD f, DWORD n, DWORD l, void *b, DWORD s,
                      DWORD *z, DWORD *r) {
  GDI_GUARD;
  return enum_jobs(h, f, n, l, b, s, z, r, 0);
}
BOOL W32API EnumJobsW(void *h, DWORD f, DWORD n, DWORD l, void *b, DWORD s,
                      DWORD *z, DWORD *r) {
  GDI_GUARD;
  return enum_jobs(h, f, n, l, b, s, z, r, 1);
}
BOOL W32API SetJobA(void *handle, DWORD id, DWORD level, void *data,
                    DWORD command) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  if (level || data ||
      (command != JOB_CONTROL_PAUSE && command != JOB_CONTROL_RESUME &&
       command != JOB_CONTROL_CANCEL && command != JOB_CONTROL_DELETE && command != JOB_CONTROL_RESTART))
    return fail(87);
  struct cp_job job;
  if (!get_job(h, id, &job))
    return fail(87);
  char path[300];
  job_path(path, id, "ctl");
  void *f = CreateFileA(path, 0x40000000u, 0, 0, 2, 0, 0);
  if (f == BAD_FILE)
    return 0;
  const char c = command == JOB_CONTROL_PAUSE    ? 'p'
                 : command == JOB_CONTROL_RESUME ? 'r'
                                                 : command == JOB_CONTROL_RESTART ? 's' : 'c';
  int ok = io_write(f, &c, 1) && FlushFileBuffers(f);
  if (!CloseHandle(f))
    ok = 0;
  if(ok)notify_worker();return ok;
}
BOOL W32API SetJobW(void *h, DWORD id, DWORD l, void *d, DWORD c) {
  return SetJobA(h, id, l, d, c);
}

/* The generic text-only driver places characters on an 8 by 16 logical-pixel grid.
 * Graphics remain unavailable on this device; PS/PCL use the scalar surface. */
int gdi_printer_text(struct dc *d, int x, int y, unsigned flags,
                     const RECT *rect, const void *text, unsigned count,
                     const int *dx, int wide) {
  struct printer_dc *p = d->printer;
  if (!p || !p->text)
    return -1;
  if (!p->page || (flags & ETO_GLYPH_INDEX))
    return fail(50);
  POINT at = {x, y};
  if (!gdi_transform(d, &at, 1, 0))
    return 0;
  RECT clip = {0, 0, (LONG)p->width, (LONG)p->height};
  if ((flags & ETO_CLIPPED) && rect)
    clip = gdi_rect(d, *rect);
  int64_t advance = 0;
  for (unsigned i = 0; i < count; i++) {
    int64_t px = (int64_t)at.x + (dx ? advance : (int64_t)i * 8);
    int py = at.y;
    unsigned ch = wide ? ((const WCHAR *)text)[i] : ((const uint8_t *)text)[i];
    int c = wide ? gdi_cp1252_ansi(ch) : (int)ch;
    if (px >= clip.left && px < clip.right && py >= clip.top &&
        py < clip.bottom && px >= 0 && py >= 0 &&
        (unsigned)(px / 8) < p->columns && (unsigned)(py / 16) < p->rows)
      p->text[(unsigned)(py / 16) * p->columns + (unsigned)(px / 8)] =
          (char)(c >= 32 ? c : '?');
    if (dx)
      advance += dx[i];
  }
  return 1;
}

/* ---- fx-inst-sysfacts round 2: the Windows 98 SE WINSPOOL deletions and
 * the driver directory (Adobe Acrobat's uninstaller and the DirectX 8.1
 * SETUPAPI.DLL import them). Semantics after Wine 10.0
 * dlls/winspool.drv/info.c (DeletePrinter, DeletePrinterDriverExW,
 * DeletePortW, DeleteMonitorW, GetPrinterDriverDirectoryW) over the CiukiOS
 * printer list; error codes as Microsoft documents them. */
/* DeletePrinter: the printer the handle names leaves the list; the handle
 * stays valid until ClosePrinter. A deleted default printer passes the
 * default to the first remaining one. */
BOOL W32API DeletePrinter(void *handle) {
  GDI_GUARD;
  struct printer_handle *h = lookup(handle);
  if (!h)
    return 0;
  int user = slot_is_user(h->index);
  if (!config_lock(user))
    return 0;
  struct cp_config *c = config_read(user);
  if (!c) {
    config_unlock(user);
    return 0;
  }
  int ok = h->index < CP_PRINTERS && c->printers[h->index].present &&
           !w32_stricmp(c->printers[h->index].name, h->printer.name);
  if (!ok)
    fail(1801);                                     /* ERROR_INVALID_PRINTER_NAME */
  else {
    c->printers[h->index].present = 0;
    /* The default falls to the next choice: the user's own, then the machine's, then the first printer; the last printer
     * may go (continuation 19: Windows lets the user delete every printer). */
    if (user) {
      if (c->user_default == h->index)
        c->user_default = CP_NO_SLOT;
    } else if (c->machine_default == h->index) {
      c->machine_default = 0;
      for (unsigned i = 0; i < CP_MACHINE_PRINTERS; i++)
        if (c->printers[i].present) {
          c->machine_default = i;
          break;
        }
    }
    ok = save_config(c, h->index);
    if (ok)
      bind_drop(h->index);                          /* its driver binding ends with it (continuation 18) */
  }
  gdi_free(c, sizeof(*c));
  config_unlock(user);
  return ok;
}
static int driver_environment(const char *environment) {
  return !environment || !*environment || !w32_stricmp(environment, "Windows 4.0") ||
         !w32_stricmp(environment, "Windows x86");
}
/* DeletePrinterDriver: only the CiukiOS native driver is installed; another
 * name is ERROR_UNKNOWN_PRINTER_DRIVER (1797), the native driver is a system
 * component: in use by a printer it is ERROR_PRINTER_DRIVER_IN_USE (3001),
 * otherwise its files stay and the call succeeds. */
static BOOL delete_driver(int remote, const char *environment, const char *driver) {
  if (remote)
    return fail(1801);
  if (!driver_environment(environment))
    return fail(1805);                              /* ERROR_INVALID_ENVIRONMENT */
  if (!driver || w32_stricmp(driver, NATIVE_DRIVER))
    return fail(1797);
  struct cp_config *c = config_load();
  if (!c)
    return 0;
  int used = 0;
  for (unsigned i = 0; i < CP_PRINTERS; i++)
    used |= c->printers[i].present;
  gdi_free(c, sizeof(*c));
  return used ? fail(3001) : 1;
}
BOOL W32API DeletePrinterDriverA(char *server, char *environment, char *driver) {
  GDI_GUARD;
  return delete_driver(server && *server, environment, driver);
}
BOOL W32API DeletePrinterDriverW(WCHAR *server, WCHAR *environment, WCHAR *driver) {
  GDI_GUARD;
  char e[64], d[64];
  if (!narrow(e, sizeof(e), environment) || !narrow(d, sizeof(d), driver))
    return 0;
  return delete_driver(server && *server, environment ? e : 0, driver ? d : 0);
}
/* DeletePort/DeleteMonitor: the native parallel ports and their monitor
 * belong to the system and are not removed (ERROR_ACCESS_DENIED); another
 * name is ERROR_UNKNOWN_PORT (1796) / ERROR_UNKNOWN_PRINT_MONITOR (3000). */
static BOOL delete_port(int remote, const char *port) {
  if (remote)
    return fail(1801);
  if (!port || !*port)
    return fail(87);
  for (unsigned i = 0; i < NATIVE_PORTS; i++)
    if (!w32_stricmp(port, native_ports[i]))
      return fail(5);
  return fail(1796);
}
BOOL W32API DeletePortA(char *server, void *window, char *port) {
  GDI_GUARD;
  (void)window;
  return delete_port(server && *server, port);
}
BOOL W32API DeletePortW(WCHAR *server, void *window, WCHAR *port) {
  GDI_GUARD;
  (void)window;
  char p[CP_PATH];
  if (!port)
    return fail(87);
  return narrow(p, sizeof(p), port) && delete_port(server && *server, p);
}
static BOOL delete_monitor(int remote, const char *environment, const char *monitor) {
  if (remote)
    return fail(1801);
  if (!driver_environment(environment))
    return fail(1805);
  if (!monitor || !*monitor)
    return fail(87);
  return fail(w32_stricmp(monitor, "CiukiOS native") ? 3000 : 5);
}
BOOL W32API DeleteMonitorA(char *server, char *environment, char *monitor) {
  GDI_GUARD;
  return delete_monitor(server && *server, environment, monitor);
}
BOOL W32API DeleteMonitorW(WCHAR *server, WCHAR *environment, WCHAR *monitor) {
  GDI_GUARD;
  char e[64], m[64];
  if (!narrow(e, sizeof(e), environment) || !narrow(m, sizeof(m), monitor))
    return 0;
  return delete_monitor(server && *server, environment ? e : 0, monitor ? m : 0);
}
/* GetPrinterDriverDirectory: Windows 9x keeps printer drivers in the system
 * directory (C:\WINDOWS\SYSTEM); level 1 only (ERROR_INVALID_LEVEL), the
 * needed size in bytes, ERROR_INSUFFICIENT_BUFFER for a short buffer. */
static BOOL driver_directory(int remote, const char *environment, DWORD level, void *out,
                             DWORD bytes, DWORD *needed, int wide) {
  static const char directory[] = "C:\\WINDOWS\\SYSTEM";
  if (remote)
    return fail(1801);
  if (!driver_environment(environment))
    return fail(1805);
  if (level != 1)
    return fail(124);
  DWORD size = str_bytes(directory, wide);
  if (needed)
    *needed = size;
  if (!out || bytes < size)
    return fail(122);
  uint8_t *next = out;
  (void)pack_string(&next, directory, wide);
  return 1;
}
BOOL W32API GetPrinterDriverDirectoryA(char *server, char *environment, DWORD level, void *out,
                                       DWORD bytes, DWORD *needed) {
  GDI_GUARD;
  return driver_directory(server && *server, environment, level, out, bytes, needed, 0);
}
BOOL W32API GetPrinterDriverDirectoryW(WCHAR *server, WCHAR *environment, DWORD level, void *out,
                                       DWORD bytes, DWORD *needed) {
  GDI_GUARD;
  char e[64];
  if (!narrow(e, sizeof(e), environment))
    return 0;
  return driver_directory(server && *server, environment ? e : 0, level, out, bytes, needed, 1);
}
