/* Production printer queue protocol over a real temporary filesystem.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define CreateFileA unused_CreateFileA
#define ReadFile unused_ReadFile
#define WriteFile unused_WriteFile
#define CloseHandle unused_CloseHandle
#define DeleteFileA unused_DeleteFileA
#define CreateDirectoryA unused_CreateDirectoryA
#define RemoveDirectoryA unused_RemoveDirectoryA
#define MoveFileA unused_MoveFileA
#define GetLastError unused_GetLastError
#define SetLastError unused_SetLastError
#define GetFullPathNameA unused_GetFullPathNameA
#define FlushFileBuffers unused_FlushFileBuffers
#define LoadLibraryA unused_LoadLibraryA
#define GetProcAddress unused_GetProcAddress
/* The test answers the spooler's session-server RPCs itself. */
#define w32_server_exchange unused_w32_server_exchange
#include "support.c"
#undef CreateFileA
#undef ReadFile
#undef WriteFile
#undef CloseHandle
#undef DeleteFileA
#undef CreateDirectoryA
#undef RemoveDirectoryA
#undef MoveFileA
#undef GetLastError
#undef SetLastError
#undef GetFullPathNameA
#undef FlushFileBuffers
#undef LoadLibraryA
#undef GetProcAddress
#undef w32_server_exchange
#include "../../../../apps/libprint/print.h"
#include "../../../../apps/libprint/internal.h"
#include "../../../../apps/libprint/details.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <w32/printing.h>
#include <pthread.h>
#include <w32/server.h>
static char root[512];
static int isolated_environment;
static char isolated_root[600];
const char *w32_host_environment(const char *name) {
  return isolated_environment && !strcmp(name,"CIUKI_AREATEST_PRINT_ROOT") ? "/Documents/SelfTest/AreaTest/Print":NULL;
}
static DWORD last_error;
static unsigned short_write,spool_rings,deny_config,deny_connections;
static unsigned print_prompt_calls,print_prompt_accept;
static HDC print_prompt_dc;
static void *prompt_gdi_thread(void *unused) {
  (void)unused;assert(GetDeviceCaps(print_prompt_dc,88)==96);return 0;
}
static BOOL W32API print_save(void *data) {
  struct {
    DWORD size;void *owner,*instance;const char *filter;char *custom;DWORD max_custom,index;
    char *file;DWORD max_file;char *title;DWORD max_title;const char *directory,*caption;
    DWORD flags;uint16_t offset,extension;const char *defext;intptr_t user;void *hook;const char *template;
  } *ofn=data;
  assert(ofn->size==sizeof(*ofn) && ofn->max_file==260 && !strcmp(ofn->caption,"Print to File") && !strcmp(ofn->defext,"prn"));
  assert((ofn->flags&0x8080a)==0x8080a);print_prompt_calls++;
  pthread_t thread;assert(!pthread_create(&thread,0,prompt_gdi_thread,0));assert(!pthread_join(thread,0));
  if (!print_prompt_accept) return 0;
  strcpy(ofn->file,"C:\\WINDOWS\\SPOOL\\selected.prn");return 1;
}
static DWORD W32API print_dialog_error(void) { return 0; }
/* Mutate optional files after the datatype read has completed. This models
 * a worker finishing a slot and another producer publishing fresh metadata
 * between sizing and packing, without a probabilistic thread race. */
static unsigned snapshot_armed,snapshot_shrink,snapshot_type_id;
static void *snapshot_type_handle;
static unsigned snapshot_details_reads[CP_JOBS+1],snapshot_type_reads[CP_JOBS+1];
static void snapshot_metadata(unsigned id,int populated){
  char p[1024];snprintf(p,sizeof(p),"%s/j%03u/details",root,id);
  if(populated){
    struct cp_details d={.magic=CP_DETAILS_MAGIC,.pages=19,.submitted={2026,11,5,6}};
    memset(d.user,'U',63);memset(d.machine,'M',63);
    FILE *f=fopen(p,"wb");assert(f && fwrite(&d,1,sizeof(d),f)==sizeof(d) && !fclose(f));
  }else assert(!unlink(p) || errno==ENOENT);
  snprintf(p,sizeof(p),"%s/j%03u/type",root,id);
  FILE *f=fopen(p,"wb");assert(f && fputc(populated?'E':'R',f)!=EOF && !fclose(f));
}
/* The session server's winspool relay (W32R_PRINT_CONNECT), scripted: every STATUS advances QUEUED -> LAUNCHED -> FINISHED. */
static struct {
  unsigned mode,calls,status_calls,starts,cancels,flags,last_index;
  uint32_t token,result,start_error;
  char path[300],name[100];
} relay;
enum {RELAY_FINISH,RELAY_STUCK,RELAY_DEAD,RELAY_BAD_REPLY};
static DWORD relay_exchange(const struct w32r_request *request,DWORD bytes,struct w32r_reply *reply){
  assert(bytes==sizeof(*request)+request->path_bytes+request->name_bytes);
  const char *path=(const char *)(request+1),*name=path+request->path_bytes;
  assert(!path[request->path_bytes-1] && !name[request->name_bytes-1] && !request->data_bytes && !request->access);
  relay.calls++;relay.last_index=request->index;*reply=(struct w32r_reply){.version=W32R_VERSION};
  if(relay.mode==RELAY_DEAD)return 1062;
  if(relay.mode==RELAY_BAD_REPLY){reply->version=2;return 0;}
  if(request->index==W32R_PC_CONNECT || request->index==W32R_PC_DRIVER){
    relay.starts++;relay.flags=request->flags;snprintf(relay.path,sizeof(relay.path),"%s",path);snprintf(relay.name,sizeof(relay.name),"%s",name);
    assert(!request->key && !request->type);
    if(relay.start_error){reply->error=relay.start_error;return 0;}
    relay.token=77;relay.status_calls=0;reply->key=relay.token;reply->disposition=W32R_PC_QUEUED;return 0;
  }
  assert(request->key==relay.token && !*path && !*name);
  if(request->index==W32R_PC_CANCEL){relay.cancels++;return 0;}
  assert(request->index==W32R_PC_STATUS);relay.status_calls++;
  if(relay.mode==RELAY_STUCK){reply->disposition=W32R_PC_QUEUED;return 0;}
  reply->disposition=relay.status_calls==1?W32R_PC_QUEUED:relay.status_calls==2?W32R_PC_LAUNCHED:W32R_PC_FINISHED;
  if(reply->disposition==W32R_PC_FINISHED)reply->type=relay.result;
  return 0;
}
DWORD w32_server_exchange(const void *in,DWORD bytes,void *out,DWORD cap,DWORD *used){
  const struct w32r_request *request=in;
  if(request->op==W32R_PRINT_CONNECT){assert(cap==sizeof(struct w32r_reply));*used=sizeof(struct w32r_reply);return relay_exchange(request,bytes,out);}
  assert(bytes==sizeof(*request)+2 && cap==sizeof(struct w32r_reply));
  assert(request->op==W32R_PROCESS_OWNER || request->op==W32R_PRINT_NOTIFY);if(request->op==W32R_PRINT_NOTIFY)spool_rings++;struct w32r_reply *reply=out;
  *reply=(struct w32r_reply){.version=W32R_VERSION,.key=GetCurrentProcessId()};*used=sizeof(*reply);return 0;
}
typedef intptr_t (*property_callback)(uintptr_t,unsigned,uintptr_t,intptr_t);
static intptr_t dialog_data;
static unsigned dialog_result=2,dialog_copies,dialog_paper,dialog_landscape;
static unsigned dialog_width,dialog_height,dialog_ended;
static intptr_t property_get(uintptr_t h,int index){assert(h==44 && index==-21);return dialog_data;}
static intptr_t property_set(uintptr_t h,int index,intptr_t data){assert(h==44 && index==-21);dialog_data=data;return 0;}
static BOOL property_end(uintptr_t h,intptr_t result){assert(h==44);dialog_ended=(unsigned)result;return 1;}
static intptr_t property_send(uintptr_t h,int id,unsigned msg,uintptr_t w,intptr_t l){
  assert(h==44 && id==100);(void)l;
  if(msg==0x14e){dialog_paper=(unsigned)w;return 0;}if(msg==0x147)return dialog_paper;
  assert(msg==0x143);return 0;
}
static BOOL property_set_int(uintptr_t h,int id,unsigned value,BOOL sign){
  assert(h==44 && !sign);if(id==103)dialog_copies=value;else if(id==104)dialog_width=value;else {assert(id==105);dialog_height=value;}return 1;
}
static unsigned property_get_int(uintptr_t h,int id,BOOL *ok,BOOL sign){
  assert(h==44 && !sign);*ok=1;return id==103?dialog_copies:id==104?dialog_width:dialog_height;
}
static BOOL property_check(uintptr_t h,int first,int last,int which){assert(h==44 && first==101 && last==102);dialog_landscape=which==102;return 1;}
static unsigned property_checked(uintptr_t h,int id){assert(h==44 && id==102);return dialog_landscape;}
static intptr_t property_dialog(void *instance,const void *bytes,uintptr_t parent,property_callback callback,intptr_t context){
  (void)parent;assert(!instance);const uint8_t *b=bytes;assert(w32_u16(b+8)==13 && w32_u16(b+14)==250);
  dialog_data=0;dialog_ended=0;assert(callback(44,0x110,0,context)==1);
  if(dialog_result==1){dialog_paper=2;assert(callback(44,0x111,100|(1u<<16),0));dialog_copies=2;dialog_landscape=1;}
  assert(callback(44,0x111,dialog_result,0) && dialog_ended==dialog_result);return dialog_ended;
}
/* comdlg32 (module 1) serves the Print-to-File prompt; user32 (module 2)
 * serves the native Paper properties dialog. */
/* fx-bc-w32q round 5: kernel32 (module 3) serves the WIN.INI profile, one
 * flat key table per section ([Devices], [PrinterPorts], [windows]). */
static struct { char section[16], key[64], value[300]; } profile[16];
static unsigned profile_writes;
static unsigned regional_paper_size=1;
static int W32API paper_locale(DWORD locale,DWORD type,char *out,int size) {
  assert(locale==0x400 && type==0x100a);
  int n=snprintf(out,(size_t)size,"%u",regional_paper_size);return n+1;
}
static DWORD W32API profile_get(const char *section, const char *key, const char *def, char *out, DWORD n) {
  DWORD at = 0;
  for (unsigned i = 0; i < 16; i++) {
    if (!profile[i].key[0] || strcasecmp(profile[i].section, section)) continue;
    if (!key) { DWORD l = (DWORD)strlen(profile[i].key) + 1; if (at + l + 1 <= n) { memcpy(out + at, profile[i].key, l); at += l; } continue; }
    if (!strcasecmp(profile[i].key, key)) { snprintf(out, n, "%s", profile[i].value); return (DWORD)strlen(out); }
  }
  if (!key) { if (at < n) out[at] = 0; return at; }
  snprintf(out, n, "%s", def);
  return (DWORD)strlen(out);
}
static BOOL W32API profile_put(const char *section, const char *key, const char *value) {
  profile_writes++;
  for (unsigned i = 0; i < 16; i++)
    if (profile[i].key[0] && !strcasecmp(profile[i].section, section) && !strcasecmp(profile[i].key, key)) {
      if (value) snprintf(profile[i].value, sizeof(profile[i].value), "%s", value);
      else profile[i].key[0] = 0;
      return 1;
    }
  for (unsigned i = 0; value && i < 16; i++)
    if (!profile[i].key[0]) {
      snprintf(profile[i].section, sizeof(profile[i].section), "%s", section);
      snprintf(profile[i].key, sizeof(profile[i].key), "%s", key);
      snprintf(profile[i].value, sizeof(profile[i].value), "%s", value);
      return 1;
    }
  return !value;
}
static unsigned abort_calls;
static int W32API count_abort(HDC dc, int code) { (void)dc; (void)code; abort_calls++; return 1; }
/* fx-pointprint c29: the process services gdi32 resolves for the PostScript prerender at EndDocPrinter. The fake
 * CreateProcessA plays "printspool --render-postscript": ps_exit 0 writes PostScript to the output argument, 3 says the
 * driver is not a PostScript driver. The process handle is a descriptor CloseHandle closes. */
static int ps_exit = -1, ps_spawns; static char ps_command[1200];
static int host_path(char *out, const char *p);
/* The layouts and tags of sdk/win32/gdi32/printing.c (STARTUPINFOA, PROCESS_INFORMATION). */
struct w32_startup { DWORD cb; char *reserved, *desktop, *title; DWORD x, y, cx, cy, cx_chars, cy_chars, fill, flags;
                     uint16_t show, reserved2; void *reserved3, *in, *out, *err; };
struct w32_process_info { void *process, *thread; DWORD pid, tid; };
static BOOL W32API fake_create(const char *app, char *command, void *pa, void *ta, BOOL inherit, DWORD flags, void *env,
                               const char *cwd, struct w32_startup *startup, struct w32_process_info *info) {
  (void)pa; (void)ta; (void)inherit; (void)flags; (void)env; (void)cwd;
  if (ps_exit < 0) return 0;
  assert(!strcmp(app, "/System/printspool") && startup && startup->cb == sizeof(*startup));
  ps_spawns++; snprintf(ps_command, sizeof(ps_command), "%s", command);
  char *at = command; char field[400]; unsigned quoted = 0;
  while ((at = strchr(at, '"'))) {             /* the 3rd quoted field is the output */
    char *end = strchr(at + 1, '"'); assert(end);
    if (++quoted == 3) {
      char host[1024]; snprintf(field, sizeof(field), "%.*s", (int)(end - at - 1), at + 1);
      assert(host_path(host, field)); FILE *f = fopen(host, "wb"); assert(f); fputs(ps_exit ? "" : "%!PS fake\n", f); fclose(f);
    }
    at = end + 1;
  }
  info->process = (void *)(uintptr_t)(open("/dev/null", O_RDONLY) + 1); info->thread = 0; return 1;
}
static DWORD W32API fake_wait(void *h, DWORD ms) { (void)h; (void)ms; return 0; }
static BOOL W32API fake_code(void *h, DWORD *code) { (void)h; *code = (DWORD)ps_exit; return 1; }
extern void test_loader_call(void); /* fx-hltrain round 2: counts loader calls made under GDI's lock (support.c) */
void *W32API LoadLibraryA(const char *name){
  test_loader_call();
  if (!strcmp(name,"kernel32.dll")) return (void *)3;
  return !strcmp(name,"comdlg32.dll")?(void *)1:!strcmp(name,"user32.dll")?(void *)2:unused_LoadLibraryA(name);
}
void *W32API GetProcAddress(void *module,const char *name){
  test_loader_call();
  if (module==(void *)3) return !strcmp(name,"GetProfileStringA") ? (void *)profile_get
                               : !strcmp(name,"WriteProfileStringA") ? (void *)profile_put
                               : !strcmp(name,"GetLocaleInfoA") ? (void *)paper_locale
                               : !strcmp(name,"CreateProcessA") ? (void *)fake_create
                               : !strcmp(name,"WaitForSingleObject") ? (void *)fake_wait
                               : !strcmp(name,"GetExitCodeProcess") ? (void *)fake_code : 0;
  if (module==(void *)1 && !strcmp(name,"GetSaveFileNameA")) return (void *)print_save;
  if (module==(void *)1 && !strcmp(name,"CommDlgExtendedError")) return (void *)print_dialog_error;
  if (module!=(void *)2) return 0;
#define PROC(n,f) if(!strcmp(name,n))return (void *)f
  PROC("DialogBoxIndirectParamA",property_dialog);PROC("SendDlgItemMessageA",property_send);
  PROC("SetDlgItemInt",property_set_int);PROC("GetDlgItemInt",property_get_int);
  PROC("CheckRadioButton",property_check);PROC("IsDlgButtonChecked",property_checked);
  PROC("EndDialog",property_end);PROC("GetWindowLongA",property_get);PROC("SetWindowLongA",property_set);
#undef PROC
  return 0;
}
DWORD W32API GetFullPathNameA(const char *s, DWORD n, char *out, char **file) {
  (void)file;
  unsigned len = (unsigned)strlen(s);
  if (len + 1 > n)
    return len + 1;
  memcpy(out, s, len + 1);
  return len;
}
void W32API SetLastError(DWORD e) { last_error = e; }
DWORD W32API GetLastError(void) { return last_error; }
static int host_path(char *out, const char *p) {
  const char test[]="/Documents/SelfTest/AreaTest/Print";
  if(!strncmp(p,test,sizeof(test)-1))return snprintf(out,1024,"%s%s",isolated_root,p+sizeof(test)-1)<1024;
  if (strncmp(p, CP_ROOT, strlen(CP_ROOT)))
    return 0;
  return snprintf(out, 1024, "%s%s", root, p + strlen(CP_ROOT)) < 1024;
}
static void host_error(void) {
  last_error = errno == EEXIST ? 183 : errno == ENOENT ? 2 : 5;
}
void *W32API CreateFileA(const char *name, DWORD access, DWORD sharing,
                         void *sa, DWORD create, DWORD flags, void *template) {
  (void)sharing;
  (void)sa;
  (void)flags;
  (void)template;
  char path[1024];
  unsigned id=0;char leaf[32];
  if(snapshot_armed && !strncmp(name,CP_ROOT,strlen(CP_ROOT)) &&
     sscanf(name+strlen(CP_ROOT),"/j%u/%31s",&id,leaf)==2 && id<=CP_JOBS){
    if(!strcmp(leaf,"details"))snapshot_details_reads[id]++;
    if(!strcmp(leaf,"type"))snapshot_type_reads[id]++;
    else id=0;
  }
  if (!host_path(path, name)) {
    last_error = 2;
    return (void *)(intptr_t)-1;
  }
  int f = (access & 0x40000000u) ? O_WRONLY : O_RDONLY;
  if (create == 1)
    f |= O_CREAT | O_EXCL;
  if (create == 2)
    f |= O_CREAT | O_TRUNC;
  int fd = open(path, f, 0600);
  if (fd < 0) {
    host_error();
    return (void *)(intptr_t)-1;
  }
  void *handle=(void *)(uintptr_t)(fd+1);
  if(snapshot_armed && id){snapshot_type_handle=handle;snapshot_type_id=id;}
  return handle;
}
BOOL W32API ReadFile(void *h, void *out, DWORD n, DWORD *got, void *ov) {
  (void)ov;
  ssize_t result = read((int)(uintptr_t)h - 1, out, n);
  *got = result < 0 ? 0 : (DWORD)result;
  if(snapshot_armed && h==snapshot_type_handle){
    snapshot_type_handle=0;snapshot_metadata(snapshot_type_id,!snapshot_shrink);
  }
  return result >= 0;
}
BOOL W32API WriteFile(void *h, const void *in, DWORD n, DWORD *put, void *ov) {
  (void)ov;
  if (short_write && n)
    n--;
  ssize_t result = write((int)(uintptr_t)h - 1, in, n);
  *put = result < 0 ? 0 : (DWORD)result;
  return result >= 0;
}
BOOL W32API FlushFileBuffers(void *h) { return !fsync((int)(uintptr_t)h - 1); }
BOOL W32API CloseHandle(void *h) { return close((int)(uintptr_t)h - 1) == 0; }
BOOL W32API DeleteFileA(const char *p) {
  char path[1024];
  if(host_path(path,p) && !unlink(path))return 1;
  host_error();return 0;
}
BOOL W32API RemoveDirectoryA(const char *p) {
  char path[1024];
  return host_path(path, p) && rmdir(path) == 0;
}
BOOL W32API CreateDirectoryA(const char *p, void *sa) {
  if((deny_config && strstr(p,"/config.lock")) || (deny_connections && strstr(p,"/connections.lock"))){SetLastError(5);return 0;}
  char path[1024];
  (void)sa;
  if (host_path(path, p) && !mkdir(path, 0700))
    return 1;
  host_error();
  return 0;
}
BOOL W32API MoveFileA(const char *a, const char *b) {
  char from[1024], to[1024];
  return host_path(from, a) && host_path(to, b) && !rename(from, to);
}
static void store_config(struct cp_config *c) {
  char path[1024];
  snprintf(path, sizeof(path), "%s/printers", root);
  FILE *f = fopen(path, "wb");
  assert(f);
  struct cp_config_file machine={.magic=CP_CONFIG_MAGIC,.version=1,.default_printer=c->default_printer};
  memcpy(machine.printers,c->printers,sizeof(machine.printers));
  assert(fwrite(&machine, sizeof(machine), 1, f) == 1);
  assert(!fclose(f));
}
static void load_job(unsigned id, struct cp_job *job) {
  char path[1024];
  snprintf(path, sizeof(path), "%s/j%03u/job", root, id);
  FILE *f = fopen(path, "rb");
  assert(f);
  assert(fread(job, sizeof(*job), 1, f) == 1);
  assert(!fclose(f));
}
static void discard_job(unsigned id) {
  char p[1024];
  const char *files[] = {"job", "data", "ctl", "job.tmp", "owner", "type", "render", "render.tmp", "details", "network-key"};
  for (unsigned i = 0; i < sizeof(files)/sizeof(files[0]); i++) {
    snprintf(p, sizeof(p), "%s/j%03u/%s", root, id, files[i]);
    unlink(p);
  }
  snprintf(p, sizeof(p), "%s/j%03u", root, id);
  assert(!rmdir(p));
}
static void snapshot_string(const void *value,const char *expected,int wide,
                            const uint8_t *buffer,DWORD bytes){
  const uint8_t *p=value;unsigned n=(unsigned)strlen(expected)+1,unit=wide?2:1;
  assert(p>=buffer && p<=buffer+bytes && n*unit<=(size_t)(buffer+bytes-p));
  for(unsigned i=0;i<n;i++){assert(p[i*unit]==(uint8_t)expected[i]);if(wide)assert(!p[i*unit+1]);}
}
static void job_snapshot_case(unsigned scenario){
  int wide=scenario&1,enumerate=(scenario>>1)&1;unsigned level=1+((scenario>>2)&1);
  snapshot_shrink=(scenario>>3)&1;
  void *handle;assert(OpenPrinterA("PostScript",&handle,0));
  unsigned ids[2],count=enumerate?2:1;
  DOC_INFO_1A doc={"Snapshot",0,"RAW"};
  for(unsigned i=0;i<count;i++){
    ids[i]=StartDocPrinterA(handle,1,&doc);assert(ids[i] && EndDocPrinter(handle));
    snapshot_metadata(ids[i],snapshot_shrink);
  }
  DWORD needed=0,returned=0;
#define SNAP_QUERY(out,cap) (enumerate ? (wide ? EnumJobsW(handle,0,2,level,out,cap,&needed,&returned) : EnumJobsA(handle,0,2,level,out,cap,&needed,&returned)) : (wide ? GetJobW(handle,ids[0],level,out,cap,&needed) : GetJobA(handle,ids[0],level,out,cap,&needed)))
  assert(!SNAP_QUERY(0,0) && last_error==122 && needed);
  DWORD capacity=needed;
  uint8_t *buffer=malloc(capacity+1024);assert(buffer);memset(buffer,0xa5,capacity+1024);
  snapshot_armed=1;
  assert(SNAP_QUERY(buffer,capacity));snapshot_armed=0;
  assert(needed==capacity && (!enumerate || returned==count));
  for(unsigned i=capacity;i<capacity+1024;i++)assert(buffer[i]==0xa5);
  char user[64]={0},machine[64]={0};
  if(snapshot_shrink){memset(user,'U',63);memset(machine,'M',63);}
  unsigned record=level==1?sizeof(JOB_INFO_1A):sizeof(JOB_INFO_2A);
  for(unsigned i=0;i<count;i++){
    assert(snapshot_details_reads[ids[i]]==1 && snapshot_type_reads[ids[i]]==1);
    JOB_INFO_1A *one=(void *)(buffer+i*record);JOB_INFO_2A *two=(void *)one;
    assert(one->JobId==ids[i]);
    snapshot_string(one->pMachineName,machine,wide,buffer,capacity);
    snapshot_string(one->pUserName,user,wide,buffer,capacity);
    snapshot_string(level==1?one->pDatatype:two->pDatatype,snapshot_shrink?"EMF":"RAW",wide,buffer,capacity);
    assert((level==1?one->TotalPages:two->TotalPages)==(snapshot_shrink?19u:0u));
    if(level==2){
      snapshot_string(two->pNotifyName,user,wide,buffer,capacity);
      assert((uint8_t *)two->pDevMode>=buffer && (uint8_t *)two->pDevMode+(wide?220:156)<=buffer+capacity);
    }
    discard_job(ids[i]);
  }
  free(buffer);assert(ClosePrinter(handle));
#undef SNAP_QUERY
  puts("PASS exact-buffer GetJob/EnumJobs metadata and datatype snapshot");
}
/* Independent physical sizes: never reconstruct paper from raster pixels. */
static void paper_replay_matrix(const struct cp_config *config) {
  const unsigned papers[][5]={{9,595,842,20990,29704},{1,612,792,21590,27940},{5,612,1008,21590,35560},
                              {0,577,811,20355,28610},{0,144,145,5080,5115},{0,2447,2448,86325,86360}};
  const unsigned printers[]={1,2,0};
  for(unsigned driver=0;driver<3;driver++)for(unsigned paper=0;paper<6;paper++)for(unsigned initial=0;initial<2;initial++){
    if(paper>=4 && driver!=1)continue; /* extreme custom sizes: text has bounded output */
    unsigned printer=printers[driver];
    uint8_t mode[156]={0};w32_put16(mode+36,156);w32_put32(mode+40,paper>=3?13:3);
    w32_put16(mode+44,initial+1);w32_put16(mode+46,papers[paper][0]);
    if(paper>=3){w32_put16(mode+48,(papers[paper][2]*254+36)/72);w32_put16(mode+50,(papers[paper][1]*254+36)/72);}
    HDC dc=CreateDCA(0,config->printers[printer].name,0,mode);
    if(!driver && paper==3){assert(!dc && last_error==50);continue;}
    assert(dc);
    DOCINFOA info={sizeof(info),"Paper matrix",0,"EMF",0};
    unsigned id=(unsigned)StartDocA(dc,&info);assert(id>0);
    for(unsigned page=0;page<2;page++){
      unsigned landscape=initial^page;
      if(page){w32_put16(mode+44,landscape+1);assert(ResetDCA(dc,mode)==dc);}
      unsigned w=papers[paper][landscape?2:1],h=papers[paper][landscape?1:2];
      assert(GetDeviceCaps(dc,4)==(int)((w*254+360)/720) && GetDeviceCaps(dc,6)==(int)((h*254+360)/720));
      assert(StartPage(dc)==1);
      if(driver==1)assert(TextOutA(dc,0,0,"Matrix",6));
      else assert(SetPixel(dc,0,0,0)!=CLR_INVALID);
      assert(EndPage(dc)==1);
    }
    assert(EndDoc(dc)==1 && DeleteDC(dc));
    char path[1024];snprintf(path,sizeof(path),"%s/j%03u/data",root,id);
    FILE *f=fopen(path,"rb");assert(f);uint8_t header[88];
    for(unsigned page=0;page<2;page++){
      unsigned landscape=initial^page,w=papers[paper][landscape?2:1],h=papers[paper][landscape?1:2];
      long start=ftell(f);assert(start>=0 && fread(header,1,88,f)==88);
      assert(w32_u32(header+32)==papers[paper][landscape?4:3]);
      assert(w32_u32(header+36)==papers[paper][landscape?3:4]);
      assert((w32_u32(header+32)*72+1270)/2540==w && (w32_u32(header+36)*72+1270)/2540==h);
      assert(w32_u32(header+72)==w*4/3 && w32_u32(header+76)==h*4/3);
      assert(!fseek(f,start+(long)w32_u32(header+48),SEEK_SET));
    }
    assert(fgetc(f)==EOF && !fclose(f));
    struct cp_job job;
    if(driver==2){
      /* Exercise complete PS replay without thousands of unrelated durable
       * delivery checkpoints for each RGB page. PCL goes through the worker. */
      assert(!cp_emf_replay(path,config->printers[printer].port,CP_POSTSCRIPT,&config->printers[printer].page));
      discard_job(id);
    }else{
      for(unsigned step=0;step<2000 && !cp_job_read(root,id,&job);step++)assert(cp_service_step(root)>=0);
      assert(cp_job_read(root,id,&job)<0);
    }
    f=fopen(config->printers[printer].port,"rb");assert(f);char prefix[128]={0};
    assert(fread(prefix,1,sizeof(prefix)-1,f)>10 && !fclose(f));
    char expected[32];snprintf(expected,sizeof(expected),"\033&l%uO\033&l%uA",initial,paper==0?26:paper==1?2:3);
    if(!driver)assert(strstr(prefix,expected));
    else if(driver==1)assert(!strcmp(prefix,"Matrix\r\n\fMatrix\r\n\f"));
    else {snprintf(expected,sizeof(expected),"/PageSize [%u %u]",papers[paper][initial?2:1],papers[paper][initial?1:2]);assert(strstr(prefix,expected));}
    assert(!unlink(config->printers[printer].port));
  }
  puts("PASS A4/Letter/Legal/custom portrait/landscape CreateDC, physical caps, ResetDC, text/raster EMF and end-to-end PCL/text/PostScript replay");
}
static void win32_port_changes(struct cp_config *config){
  for(unsigned wide=0;wide<2;wide++)for(unsigned level=2;level<=5;level+=3){
    store_config(config);void *handle=NULL;assert(OpenPrinterA("PostScript",&handle,0));
    char payload[2300],actual[2300],next[CP_PATH];memset(payload,'W',sizeof(payload));
    snprintf(next,sizeof(next),"%s/win32-next",root);
    DOC_INFO_1A doc={"Win32 port change",0,"RAW"};unsigned id=StartDocPrinterA(handle,1,&doc);DWORD put;
    assert(id && WritePrinter(handle,payload,sizeof(payload),&put) && put==sizeof(payload) && EndDocPrinter(handle));
    assert(cp_service_step(root)==1);struct cp_job job;
    assert(!cp_job_read(root,id,&job) && job.offset==1024);
    assert(!cp_job_control(root,id,CP_PAUSE) && !cp_service_step(root));
    if(wide){
      WCHAR port[CP_PATH];for(unsigned i=0;i<=strlen(next);i++)port[i]=(unsigned char)next[i];
      PRINTER_INFO_2W p2={.pPortName=port};PRINTER_INFO_5W p5={.pPortName=port};
      assert(SetPrinterW(handle,level,level==2?(void *)&p2:(void *)&p5,0));
    }else{
      PRINTER_INFO_2A p2={.pPortName=next};PRINTER_INFO_5A p5={.pPortName=next};
      assert(SetPrinterA(handle,level,level==2?(void *)&p2:(void *)&p5,0));
    }
    struct cp_config saved;assert(!cp_config_load(root,&saved) && !strcmp(saved.printers[0].port,next));
    assert(!cp_job_control(root,id,CP_RESUME));
    for(unsigned step=0;step<10 && !cp_job_read(root,id,&job);step++)assert(cp_service_step(root)>=0);
    assert(cp_job_read(root,id,&job)<0 && access(next,F_OK)<0);
    FILE *f=fopen(config->printers[0].port,"rb");
    assert(f && fread(actual,1,sizeof(actual),f)==sizeof(actual) && fgetc(f)==EOF && !fclose(f) && !memcmp(actual,payload,sizeof(actual)));
    assert(!unlink(config->printers[0].port));
    id=StartDocPrinterA(handle,1,&doc);
    assert(id && WritePrinter(handle,"new",3,&put) && EndDocPrinter(handle) && ClosePrinter(handle));
    assert(cp_service_step(root)==1 && cp_job_read(root,id,&job)<0);
    f=fopen(next,"rb");assert(f && fread(actual,1,4,f)==3 && !memcmp(actual,"new",3) && !fclose(f) && !unlink(next));
  }
  store_config(config);
  puts("PASS SetPrinterA/W levels 2/5 preserve old partial routes while subsequent jobs use the new port");
}
/* fx-bc-net7 round 4: EnumPrinterDrivers, AddPrinter and Capture Printer
 * Port (Windows 98 network printing from Win32 programs). */
BOOL W32API CiukiCapturePrinterPortA(const char *,const char *);
BOOL W32API CiukiPrinterPortCaptureA(const char *,char *,DWORD);
static void win32_network_printing(struct cp_config *config){
  store_config(config);
  DWORD needed=0,returned=7;
  assert(!EnumPrinterDriversA(0,0,2,0,0,&needed,&returned) && last_error==122 && !returned && needed>sizeof(DRIVER_INFO_2A));
  void *buf=malloc(needed);
  assert(EnumPrinterDriversA(0,"Windows 4.0",2,buf,needed,&needed,&returned) && returned==1);
  assert(!strcmp(((DRIVER_INFO_2A *)buf)->pName,"CiukiOS native") && !strcmp(((DRIVER_INFO_2A *)buf)->pEnvironment,"Windows 4.0"));
  free(buf);
  WCHAR wide_env[]={'a','l','l',0};
  assert(!EnumPrinterDriversW(0,wide_env,1,0,0,&needed,&returned) && last_error==122);
  buf=malloc(needed);assert(EnumPrinterDriversW(0,wide_env,1,buf,needed,&needed,&returned) && returned==1);
  assert(((DRIVER_INFO_1W *)buf)->pName[0]=='C' && ((DRIVER_INFO_1W *)buf)->pName[8]=='n');free(buf);
  assert(!EnumPrinterDriversA("\\\\server",0,1,0,0,&needed,&returned) && last_error==1801);
  assert(!EnumPrinterDriversA(0,"Windows NT x86",1,0,0,&needed,&returned) && last_error==1805);
  /* AddPrinter: level 2, the installed driver, WinPrint; a printer handle back */
  PRINTER_INFO_2A info={0};info.pPrinterName="Office Laser";info.pPortName="\\\\server\\laser";
  info.pDriverName="CiukiOS native";info.pPrintProcessor="WinPrint";info.pDatatype="RAW";
  assert(!AddPrinterA(0,1,&info) && last_error==124);
  assert(!AddPrinterA("\\\\server",2,&info) && last_error==1801);
  info.pDriverName="HP LaserJet 4";assert(!AddPrinterA(0,2,&info) && last_error==1797);
  info.pDriverName="CiukiOS native";info.pPrintProcessor="LPR";assert(!AddPrinterA(0,2,&info) && last_error==1798);
  info.pPrintProcessor="WinPrint";info.pPortName="relative/port";assert(!AddPrinterA(0,2,&info) && last_error==87);
  info.pPortName="\\\\server\\laser";
  regional_paper_size=9;
  void *h=AddPrinterA(0,2,&info);assert(h);
  PRINTER_INFO_2A *got=0;assert(!GetPrinterA(h,2,0,0,&needed) && last_error==122);
  got=malloc(needed);assert(GetPrinterA(h,2,got,needed,&needed) && !strcmp(got->pPrinterName,"Office Laser") && !strcmp(got->pPortName,"\\\\server\\laser"));
  assert(w32_u16((uint8_t *)got->pDevMode+46)==9);
  regional_paper_size=1;
  assert(GetPrinterA(h,2,got,needed,&needed) && w32_u16((uint8_t *)got->pDevMode+46)==1);
  /* Selecting the displayed Letter explicitly pins it across locale changes. */
  assert(SetPrinterA(h,2,got,0));regional_paper_size=9;
  assert(GetPrinterA(h,2,got,needed,&needed) && w32_u16((uint8_t *)got->pDevMode+46)==1);
  regional_paper_size=1;
  puts("PASS Win32 paper: automatic Italian A4 and US Letter, explicit Letter retained after locale change");
  free(got);assert(ClosePrinter(h));
  assert(!AddPrinterA(0,2,&info) && last_error==1802);
  struct cp_config saved;assert(!cp_config_load(root,&saved));
  unsigned laser=CP_PRINTERS;for(unsigned i=0;i<CP_PRINTERS;i++)if(saved.printers[i].present && !strcmp(saved.printers[i].name,"Office Laser"))laser=i;
  assert(laser==3 && saved.printers[laser].driver==CP_TEXT && cp_page_valid(&saved.printers[laser].page));
  WCHAR wname[]={'W','i','d','e',0},wport[]={'\\','\\','s','r','v','\\','p','s',0},wdriver[]={'C','i','u','k','i','O','S',' ','n','a','t','i','v','e',0},wproc[]={'W','i','n','P','r','i','n','t',0};
  PRINTER_INFO_2W winfo={0};winfo.pPrinterName=wname;winfo.pPortName=wport;winfo.pDriverName=wdriver;winfo.pPrintProcessor=wproc;
  h=AddPrinterW(0,2,&winfo);assert(h && ClosePrinter(h));
  /* Capture Printer Port: LPT2 to an installed network printer, LPT3 to a path without one (a printer is added) */
  assert(CiukiCapturePrinterPortA("LPT2:","\\\\SERVER\\LASER"));
  unsigned captured;assert(!cp_capture_get(root,1,&captured) && captured==laser);
  assert(!cp_capture_get(root,0,&captured) && captured==CP_PRINTERS);
  assert(CiukiCapturePrinterPortA("lpt3","\\\\server\\colour"));
  assert(!cp_config_load(root,&saved) && !cp_capture_get(root,2,&captured) && captured<CP_PRINTERS);
  assert(!strcmp(saved.printers[captured].port,"\\\\server\\colour") && !strcmp(saved.printers[captured].name,"//server/colour"));
  char remote[CP_PATH];assert(CiukiPrinterPortCaptureA("LPT2",remote,sizeof(remote)) && !strcmp(remote,"\\\\server\\laser"));
  assert(!CiukiPrinterPortCaptureA("LPT1",remote,sizeof(remote)) && last_error==2250);
  assert(!CiukiCapturePrinterPortA("LPT4","\\\\server\\laser") && last_error==1200);
  assert(!CiukiCapturePrinterPortA("LPT1","/dev/lpt0") && last_error==67);
  assert(CiukiCapturePrinterPortA("LPT2",0) && !cp_capture_get(root,1,&captured) && captured==CP_PRINTERS);
  /* eight printers at most */
  for(unsigned i=0;;i++){char name[16];snprintf(name,sizeof(name),"Extra %u",i);info.pPrinterName=name;h=AddPrinterA(0,2,&info);if(!h)break;ClosePrinter(h);}
  assert(last_error==8);
  char path[1100];snprintf(path,sizeof(path),"%s/capture",root);unlink(path);
  store_config(config);
  puts("PASS EnumPrinterDrivers, AddPrinterA/W (errors 124/1801/1797/1798/1802/8) and Capture Printer Port records for LPT1-LPT3");
}
/* fx-pointprint continuation 19: the Win32 layer sees the user's connections beside the machine list, keeps the default printer as
 * the user's choice, writes each change to the side that holds the slot, and lives with an empty list. */
static void win32_user_connections(struct cp_config *config){
  store_config(config);
  char connections[1100],machine[1100];snprintf(connections,sizeof(connections),"%s/connections",root);snprintf(machine,sizeof(machine),"%s/printers",root);
  unlink(connections);
  struct cp_config view;assert(!cp_config_load(root,&view));
  unsigned machine_count=0;for(unsigned i=0;i<CP_PRINTERS;i++)machine_count+=!!view.printers[i].present;
  unsigned char before[sizeof(struct cp_config_file)],after[sizeof(struct cp_config_file)];
  FILE *f=fopen(machine,"rb");assert(f && fread(before,1,sizeof(before),f)==sizeof(before) && !fclose(f));
  /* a connection of the native library is enumerated, found by name and counted with the machine printers */
  unsigned hp=CP_PRINTERS;assert(!cp_add_connection(root,"\\\\srv\\hp","\\\\srv\\hp",CP_TEXT,&hp) && hp==CP_MACHINE_PRINTERS);
  DWORD needed=0,returned=0;
  assert(!EnumPrintersA(PRINTER_ENUM_LOCAL,0,4,0,0,&needed,&returned) && last_error==122);
  void *buf=malloc(needed);assert(EnumPrintersA(PRINTER_ENUM_LOCAL,0,4,buf,needed,&needed,&returned) && returned==machine_count+1);free(buf);
  needed=0;assert(!EnumPrintersA(PRINTER_ENUM_CONNECTIONS,0,4,0,0,&needed,&returned) && last_error==122);
  buf=malloc(needed);assert(EnumPrintersA(PRINTER_ENUM_CONNECTIONS,0,4,buf,needed,&needed,&returned) && returned==1);free(buf);
  void *handle=0;assert(OpenPrinterA("\\\\srv\\hp",&handle,0));
  /* Win32 must migrate a connection when it is its first reader, without touching machine printers. */
  struct cp_config_file user_paper;
  f=fopen(connections,"rb");assert(f && fread(&user_paper,sizeof(user_paper),1,f)==1 && !fclose(f));
  user_paper.printers[0].present=CP_PRESENT;user_paper.printers[0].page.width=612;user_paper.printers[0].page.height=792;
  f=fopen(connections,"wb");assert(f && fwrite(&user_paper,sizeof(user_paper),1,f)==1 && !fclose(f));
  regional_paper_size=9;deny_connections=1;
  DWORD paper_bytes=0;assert(!GetPrinterA(handle,2,0,0,&paper_bytes) && last_error==122);
  PRINTER_INFO_2A *paper_info=malloc(paper_bytes);assert(paper_info);
  assert(GetPrinterA(handle,2,paper_info,paper_bytes,&paper_bytes) && w32_u16((uint8_t *)paper_info->pDevMode+46)==9);
  f=fopen(connections,"rb");assert(f && fread(&user_paper,sizeof(user_paper),1,f)==1 && !fclose(f) && user_paper.printers[0].present==CP_PRESENT);
  deny_connections=0;
  assert(GetPrinterA(handle,2,paper_info,paper_bytes,&paper_bytes));
  f=fopen(connections,"rb");assert(f && fread(&user_paper,sizeof(user_paper),1,f)==1 && !fclose(f));
  assert(user_paper.printers[0].present==(CP_PRESENT|CP_PAPER_AUTO|CP_PAPER_KNOWN) && user_paper.printers[0].page.width==595);
  w32_put32((uint8_t *)paper_info->pDevMode+40,w32_u32((uint8_t *)paper_info->pDevMode+40)&~12u);
  w32_put16((uint8_t *)paper_info->pDevMode+46,1);
  assert(SetPrinterA(handle,2,paper_info,0));
  assert(GetPrinterA(handle,2,paper_info,paper_bytes,&paper_bytes) && w32_u16((uint8_t *)paper_info->pDevMode+46)==1);
  free(paper_info);regional_paper_size=1;
  puts("PASS Win32 per-user paper: read-only migration, owning-side persistence, explicit Letter retained and machine list untouched");
  /* the default printer is the user's own choice: the machine record stays as it was */
  char name[64];DWORD length=sizeof(name);
  assert(GetDefaultPrinterA(name,&length) && strcmp(name,"\\\\srv\\hp"));
  assert(SetDefaultPrinterA("\\\\srv\\hp") && (length=sizeof(name),GetDefaultPrinterA(name,&length)) && !strcmp(name,"\\\\srv\\hp"));
  assert(!cp_config_load(root,&view) && view.default_printer==hp && view.user_default==hp);
  f=fopen(machine,"rb");assert(f && fread(after,1,sizeof(after),f)==sizeof(after) && !fclose(f));assert(!memcmp(before,after,sizeof(after)));
  /* pause and offline of a connection are the user's side */
  assert(SetPrinterA(handle,0,0,1) && !cp_config_load(root,&view) && view.printers[hp].paused && !view.printers[0].paused);
  assert(SetPrinterA(handle,0,0,2) && !cp_config_load(root,&view) && !view.printers[hp].paused);
  PRINTER_INFO_4A attributes={.Attributes=PRINTER_ATTRIBUTE_WORK_OFFLINE};
  assert(SetPrinterA(handle,4,&attributes,0) && cp_printer_is_offline(root,hp)==1 && cp_printer_is_offline(root,0)==0);
  attributes.Attributes=0;assert(SetPrinterA(handle,4,&attributes,0) && cp_printer_is_offline(root,hp)==0);
  f=fopen(machine,"rb");assert(f && fread(after,1,sizeof(after),f)==sizeof(after) && !fclose(f));assert(!memcmp(before,after,sizeof(after)));
  /* deleting the connection hands the default back to the machine's */
  assert(DeletePrinter(handle) && ClosePrinter(handle) && !cp_config_load(root,&view) && !view.printers[hp].present && view.default_printer==view.machine_default);
  assert(!OpenPrinterA("\\\\srv\\hp",&handle,0));
  /* a machine printer added by AddPrinter lands in the machine list, a captured port in the user's */
  PRINTER_INFO_2A info={0};info.pPrinterName="Machine Added";info.pPortName="/dev/lpt1";info.pDriverName="CiukiOS native";info.pPrintProcessor="WinPrint";info.pDatatype="RAW";
  void *added=AddPrinterA(0,2,&info);assert(added && ClosePrinter(added));
  assert(!cp_config_load(root,&view));unsigned machine_added=CP_PRINTERS;for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++)if(view.printers[i].present && !strcmp(view.printers[i].name,"Machine Added"))machine_added=i;
  assert(machine_added<CP_MACHINE_PRINTERS);
  assert(CiukiCapturePrinterPortA("LPT3","\\\\srv\\captured") && !cp_config_load(root,&view));
  unsigned captured_slot=CP_PRINTERS;for(unsigned i=CP_MACHINE_PRINTERS;i<CP_PRINTERS;i++)if(view.printers[i].present && !strcmp(view.printers[i].port,"\\\\srv\\captured"))captured_slot=i;
  assert(captured_slot<CP_PRINTERS && !cp_capture_get(root,2,&needed) && needed==captured_slot);
  assert(CiukiCapturePrinterPortA("LPT3",0));
  /* every printer may be deleted; the calls that need one fail as Windows does */
  for(unsigned i=0;i<CP_PRINTERS;i++)if(view.printers[i].present){
    char printer[64];snprintf(printer,sizeof(printer),"%s",view.printers[i].name);
    void *h=0;assert(OpenPrinterA(printer,&h,0) && DeletePrinter(h) && ClosePrinter(h));
  }
  assert(!cp_config_load(root,&view) && !cp_config_has_default(&view));
  returned=7;needed=0;assert(EnumPrintersA(PRINTER_ENUM_LOCAL,0,4,0,0,&needed,&returned) && !needed && !returned);
  length=sizeof(name);assert(!GetDefaultPrinterA(name,&length) && last_error==2);
  assert(!SetDefaultPrinterA("Anything") && last_error==1801);
  assert(!OpenPrinterA("PostScript",&handle,0));
  for(unsigned i=0;i<CP_PRINTERS;i++)assert(!view.printers[i].present);
  store_config(config);unlink(connections);{char capture[1100];snprintf(capture,sizeof(capture),"%s/capture",root);unlink(capture);}
  puts("PASS Win32 user connections: enumeration beside the machine list, default as the user's choice, per-side writes, delete every printer");
}
/* fx-pointprint continuation 19: AddPrinterConnection and AddPrinterDriver(Ex) through the session server's relay. */
static WCHAR *wide_text(const char *text){
  static WCHAR slots[8][300];static unsigned next;WCHAR *out=slots[next++&7u];
  unsigned i=0;for(;text[i];i++)out[i]=(unsigned char)text[i];out[i]=0;return out;
}
static void win32_relay(struct cp_config *config){
  store_config(config);
  char connections[1100];snprintf(connections,sizeof(connections),"%s/connections",root);unlink(connections);
  extern unsigned gdi_printer_relay_wait_ms;
  /* AddPrinterConnection: the request goes out whole, the call returns when the desktop reports the installation */
  memset(&relay,0,sizeof(relay));relay.mode=RELAY_FINISH;
  assert(!AddPrinterConnectionA(0) && last_error==1801 && !AddPrinterConnectionA("") && last_error==1801 && !relay.calls);
  assert(AddPrinterConnectionA("\\\\srv\\hp") && relay.starts==1 && !strcmp(relay.path,"\\\\srv\\hp") && !*relay.name && relay.status_calls==3 && !relay.cancels);
  relay.result=1223;assert(!AddPrinterConnectionW(wide_text("\\\\srv\\hp")) && last_error==1223 && !strcmp(relay.path,"\\\\srv\\hp"));      /* the user cancelled */
  relay.result=1797;assert(!AddPrinterConnectionA("\\\\srv\\hp") && last_error==1797);
  relay.status_calls=0;relay.start_error=1801;assert(!AddPrinterConnectionA("\\\\srv\\hp") && last_error==1801 && relay.status_calls==0);               /* the server refused it */
  relay.start_error=170;assert(!AddPrinterConnectionA("\\\\srv\\hp") && last_error==170);relay.start_error=0;
  {WCHAR *euro=wide_text("\\\\srv\\hxp");euro[6]=0x0416;assert(!AddPrinterConnectionW(euro) && last_error==1113);}                                                         /* not representable */
  /* a printer already connected succeeds without a request */
  unsigned slot=CP_PRINTERS;assert(!cp_add_connection(root,"hp","\\\\srv\\known",CP_TEXT,&slot));
  unsigned before=relay.starts;assert(AddPrinterConnectionA("\\\\srv\\known") && relay.starts==before);
  /* the server does not answer, answers badly, or nobody takes the request */
  relay.mode=RELAY_DEAD;assert(!AddPrinterConnectionA("\\\\srv\\hp") && last_error==1722);
  relay.mode=RELAY_BAD_REPLY;assert(!AddPrinterConnectionA("\\\\srv\\hp") && last_error==1722);
  relay.mode=RELAY_STUCK;gdi_printer_relay_wait_ms=30;relay.cancels=0;
  assert(!AddPrinterConnectionA("\\\\srv\\hp") && last_error==1722 && relay.cancels==1 && relay.last_index==W32R_PC_CANCEL);
  /* AddPrinterDriver(Ex): the INF directory is the directory of pDriverPath, only this machine, levels 2 and 3, Windows 4.0 */
  relay.mode=RELAY_FINISH;relay.result=0;gdi_printer_relay_wait_ms=30000;
  DRIVER_INFO_3A d3={.cVersion=0,.pName="HP LaserJet 4",.pEnvironment="Windows 4.0",.pDriverPath="C:\\DRV\\HPPCL5E.DRV",.pDataFile="C:\\DRV\\HPPCL5E.DRV",.pConfigFile="C:\\DRV\\HPPCL5E.DRV"};
  assert(AddPrinterDriverA(0,3,&d3) && relay.starts>=1 && !strcmp(relay.path,"C:\\DRV") && !strcmp(relay.name,"HP LaserJet 4") && relay.flags==0);
  assert(AddPrinterDriverExA(0,2,&d3,0x10) && relay.flags==W32R_PC_EX && !strcmp(relay.path,"C:\\DRV"));
  d3.pDriverPath="D:\\HPPCL5E.DRV";assert(AddPrinterDriverA("",2,&d3) && !strcmp(relay.path,"D:\\"));                                  /* the root keeps its separator */
  d3.pDriverPath="\\\\srv\\share\\drv\\x.dll";assert(AddPrinterDriverA(0,3,&d3) && !strcmp(relay.path,"\\\\srv\\share\\drv"));
  d3.pDriverPath="C:\\DRV\\HPPCL5E.DRV";
  unsigned calls=relay.calls;
  assert(!AddPrinterDriverA("\\\\server",3,&d3) && last_error==1801);
  assert(!AddPrinterDriverA(0,1,&d3) && last_error==124 && !AddPrinterDriverA(0,4,&d3) && last_error==124);
  assert(!AddPrinterDriverA(0,3,0) && last_error==87);
  d3.pEnvironment="Windows NT x86";assert(!AddPrinterDriverA(0,3,&d3) && last_error==1805);d3.pEnvironment=0;
  assert(AddPrinterDriverA(0,3,&d3));                                                                                           /* no environment: this machine's */
  calls=relay.calls;d3.pEnvironment="Windows 4.0";
  assert(!AddPrinterDriverExA(0,3,&d3,0x100) && last_error==87);
  d3.pName="";assert(!AddPrinterDriverA(0,3,&d3) && last_error==87);d3.pName="HP LaserJet 4";
  d3.pDriverPath="HPPCL5E.DRV";assert(!AddPrinterDriverA(0,3,&d3) && last_error==87);d3.pDriverPath="C:\\DRV\\HPPCL5E.DRV";
  assert(relay.calls==calls);                                                                                                     /* every refusal stays local */
  d3.pName="CiukiOS native";calls=relay.calls;assert(AddPrinterDriverA(0,3,&d3) && relay.calls==calls);d3.pName="HP LaserJet 4";   /* the system's own driver */
  relay.result=1797;assert(!AddPrinterDriverA(0,3,&d3) && last_error==1797);relay.result=0;
  DRIVER_INFO_2W w2={.cVersion=0,.pName=wide_text("PostScript Printer"),.pEnvironment=wide_text("Windows 4.0"),.pDriverPath=wide_text("E:\\PS\\PSCRIPT.DRV"),.pDataFile=wide_text("E:\\PS\\X.PPD"),.pConfigFile=wide_text("E:\\PS\\PSCRIPT.DRV")};
  assert(AddPrinterDriverW(0,2,&w2) && !strcmp(relay.path,"E:\\PS") && !strcmp(relay.name,"PostScript Printer") && relay.flags==0);
  assert(AddPrinterDriverExW(0,2,&w2,4) && relay.flags==W32R_PC_EX);
  assert(!AddPrinterDriverW(wide_text("\\\\srv"),2,&w2) && last_error==1801);
  w2.pName=0;assert(!AddPrinterDriverW(0,2,&w2) && last_error==87);
  unlink(connections);store_config(config);
  puts("PASS fx-pointprint c19 winspool relay: AddPrinterConnection and AddPrinterDriver(Ex) A/W requests, results, refusals, dead server, no desktop");
}
int main(int argc, char **argv) {
  setbuf(stdout, 0);
  assert(argc == 2 || argc == 3);
  assert(strlen(argv[1]) < sizeof(root));
  strcpy(root, argv[1]);
  assert(!mkdir(root, 0700));
  struct cp_config c = {.magic = CP_CONFIG_MAGIC, .version = 1};
  c.printers[0] =
      (struct cp_printer){.present = 1,
                          .driver = CP_POSTSCRIPT,
                          .page = {.width = 612, .height = 792, .copies = 1}};
  strcpy(c.printers[0].name, "PostScript");
  snprintf(c.printers[0].port, sizeof(c.printers[0].port), "%s/output.prn",
           root);
  c.printers[1] = c.printers[0];
  c.printers[1].driver = CP_PCL;
  strcpy(c.printers[1].name, "PCL");
  c.printers[2] = c.printers[0];
  c.printers[2].driver = CP_TEXT;
  strcpy(c.printers[2].name, "Text");
  store_config(&c);
  if(argc==3){
    job_snapshot_case((unsigned)atoi(argv[2]));
    char p[1024];snprintf(p,sizeof(p),"%s/printers",root);assert(!unlink(p) && !rmdir(root));
    test_reset();return 0;
  }
  /* Legacy printers predate paper provenance. Exercise Win32 as the first
   * reader so native loading cannot hide a missing Win32 migration. */
  regional_paper_size=9;
  c.printers[1].page.height=1008;c.printers[2].page.width=595;c.printers[2].page.height=842;
  store_config(&c);
  void *legacy_handle=0;deny_config=1;
  assert(OpenPrinterA("PostScript",&legacy_handle,0) && ClosePrinter(legacy_handle));
  deny_config=0;legacy_handle=0;
  assert(OpenPrinterA("PostScript",&legacy_handle,0));
  DWORD legacy_bytes=0;assert(!GetPrinterA(legacy_handle,2,0,0,&legacy_bytes) && last_error==122);
  PRINTER_INFO_2A *legacy_info=malloc(legacy_bytes);assert(legacy_info);
  assert(GetPrinterA(legacy_handle,2,legacy_info,legacy_bytes,&legacy_bytes));
  assert(w32_u16((uint8_t *)legacy_info->pDevMode+46)==9);
  char legacy_path[1024];snprintf(legacy_path,sizeof(legacy_path),"%s/printers",root);
  struct cp_config_file migrated;FILE *legacy_file=fopen(legacy_path,"rb");assert(legacy_file);
  assert(fread(&migrated,sizeof(migrated),1,legacy_file)==1 && !fclose(legacy_file));
  assert(migrated.printers[0].page.width==595 && migrated.printers[0].present==(CP_PRESENT|CP_PAPER_AUTO|CP_PAPER_KNOWN));
  assert(migrated.printers[1].page.height==1008 && migrated.printers[1].present==(CP_PRESENT|CP_PAPER_KNOWN));
  assert(migrated.printers[2].page.width==595 && migrated.printers[2].present==(CP_PRESENT|CP_PAPER_KNOWN));
  /* Choose Letter explicitly after migration, then reload in Italian. */
  w32_put32((uint8_t *)legacy_info->pDevMode+40,w32_u32((uint8_t *)legacy_info->pDevMode+40)&~12u);
  w32_put16((uint8_t *)legacy_info->pDevMode+46,1);
  assert(SetPrinterA(legacy_handle,2,legacy_info,0));
  assert(GetPrinterA(legacy_handle,2,legacy_info,legacy_bytes,&legacy_bytes));
  assert(w32_u16((uint8_t *)legacy_info->pDevMode+46)==1);
  assert(ClosePrinter(legacy_handle));free(legacy_info);
  puts("PASS Win32 legacy paper: first-reader migration persisted, Italian A4, explicit Legal/A4 retained, later explicit Letter never remigrated");
  regional_paper_size=1;
  for(unsigned i=0;i<3;i++){c.printers[i].present=CP_PRESENT|CP_PAPER_KNOWN;c.printers[i].page.width=612;c.printers[i].page.height=792;}
  store_config(&c);
  DWORD needed = 0, returned = 9;
  assert(!EnumPrintersA(PRINTER_ENUM_LOCAL, 0, 2, 0, 0, &needed, &returned));
  assert(last_error == 122 && returned == 0 &&
         needed > sizeof(PRINTER_INFO_2A) * 2);
  void *buf = malloc(needed + 8);
  memset(buf, 0xa5, needed + 8);
  assert(EnumPrintersA(2, 0, 2, buf, needed, &needed, &returned));
  assert(returned == 3);
  PRINTER_INFO_2A *p = buf;
  assert(!strcmp(p[0].pPrinterName, "PostScript") &&
         !strcmp(p[1].pPortName, c.printers[0].port));
  assert(!strcmp(p[0].pDatatype, "RAW"));
  assert(((uint8_t *)buf)[needed] == 0xa5);
  free(buf);
  /* EnumPorts: the native parallel devices, exact sizes, levels 1/2. */
  assert(!EnumPortsA(0, 1, 0, 0, &needed, &returned) && last_error == 122 &&
         returned == 0 && needed == 3 * sizeof(PORT_INFO_1A) + 30);
  buf = malloc(needed + 8);
  memset(buf, 0xa5, needed + 8);
  assert(!EnumPortsA(0, 1, buf, needed - 1, &needed, &returned) &&
         last_error == 122 && returned == 0);
  assert(EnumPortsA("", 1, buf, needed, &needed, &returned) && returned == 3);
  assert(!strcmp(((PORT_INFO_1A *)buf)[0].pName, "/dev/lpt0") &&
         !strcmp(((PORT_INFO_1A *)buf)[2].pName, "/dev/lpt2"));
  assert(((uint8_t *)buf)[needed] == 0xa5);
  free(buf);
  assert(!EnumPortsW(0, 2, 0, 0, &needed, &returned) && last_error == 122);
  buf = malloc(needed);
  assert(EnumPortsW(0, 2, buf, needed, &needed, &returned) && returned == 3);
  PORT_INFO_2W *port = buf;
  assert(port[1].pPortName[0] == '/' && port[1].pPortName[8] == '1' &&
         !port[1].pPortName[9] && port[1].fPortType == PORT_TYPE_WRITE &&
         port[1].pDescription[17] == '2' && !port[1].Reserved);
  free(buf);
  assert(!EnumPortsA("\\\\SERVER", 1, 0, 0, &needed, &returned) &&
         last_error == 50);
  assert(!EnumPortsA(0, 3, 0, 0, &needed, &returned) && last_error == 124);
  assert(!EnumPortsA(0, 1, 0, 0, 0, &returned) && last_error == 87);
  WCHAR wide[64];
  DWORD size = 64;
  assert(GetDefaultPrinterW(wide, &size) && size == 11 && wide[0] == 'P');
  assert(SetDefaultPrinterA("PCL"));
  size = 64;
  char name[64];
  assert(GetDefaultPrinterA(name, &size) && !strcmp(name, "PCL"));
  assert(SetDefaultPrinterA("PostScript"));
  void *handle;
  assert(!OpenPrinterA("Missing", &handle, 0) && !handle);
  assert(OpenPrinterA("PostScript", &handle, 0));
  /* fx-bc: the real COMDLG32 default and page-setup paths consume these
   * structures, not just the list of installed printer names. */
  uint8_t mode[228]; memset(mode,0xa5,sizeof(mode));
  assert(DocumentPropertiesA(0,handle,0,0,0,0)==156);
  assert(DocumentPropertiesW(0,handle,0,0,0,0)==220);
  assert(DocumentPropertiesA(0,handle,0,mode,0,2)==1);
  assert(!strcmp((char *)mode,"PostScript") && w32_u16(mode+36)==156 &&
         w32_u16(mode+38)==0 && w32_u16(mode+44)==1 && w32_u16(mode+46)==1 && mode[156]==0xa5);
  w32_put32(mode+40,0x103); w32_put16(mode+44,2); w32_put16(mode+46,9); w32_put16(mode+54,3);
  assert(DocumentPropertiesA(0,handle,0,mode,mode,10)==1);
  assert(w32_u16(mode+44)==2 && w32_u16(mode+46)==9 && w32_u16(mode+54)==3 &&
         w32_u16(mode+48)==2970 && w32_u16(mode+50)==2100);
  uint8_t unchanged[228]; memcpy(unchanged,mode,sizeof(mode));
  w32_put16(mode+54,100);
  assert(DocumentPropertiesA(0,handle,0,unchanged,mode,10)==-1 && last_error==87 && w32_u16(unchanged+54)==3);
  assert(DocumentPropertiesW(0,handle,0,mode,0,2)==1);
  assert(w32_u16(mode+68)==220 && w32_u16(mode+76)==1 && w32_u16(mode+86)==1 && mode[220]==0xa5);
  assert(DocumentPropertiesA(0,handle,0,mode,0,2)==1);
  w32_put32(mode+40,14);w32_put16(mode+46,256);w32_put16(mode+48,3000);w32_put16(mode+50,2000);
  assert(DocumentPropertiesA(0,handle,0,mode,mode,10)==1);
  HDC custom=CreateDCA("WINSPOOL","PostScript",0,mode);assert(custom);
  assert(GetDeviceCaps(custom,8)==756 && GetDeviceCaps(custom,10)==1133 && DeleteDC(custom));
  void *older_handle=0;assert(OpenPrinterA("PostScript",&older_handle,0));
  assert(DocumentPropertiesA(0,handle,0,mode,0,2)==1);
  w32_put32(mode+40,0x100);w32_put16(mode+54,2);
  assert(DocumentPropertiesA(0,handle,0,mode,mode,11)==1);
  assert(DocumentPropertiesA(0,older_handle,0,mode,0,2)==1 && w32_u16(mode+54)==2);
  w32_put32(mode+40,0x100);w32_put16(mode+54,1);
  assert(DocumentPropertiesA(0,handle,0,mode,mode,11)==1 && ClosePrinter(older_handle));
  DWORD driver_size=0;
  assert(!GetPrinterDriverA(handle,0,3,0,0,&driver_size) && last_error==122);
  uint8_t *driver=malloc(driver_size+8); memset(driver,0xa5,driver_size+8);
  assert(!GetPrinterDriverA(handle,0,3,driver,driver_size-1,&needed) && last_error==122 && driver[0]==0xa5);
  assert(GetPrinterDriverA(handle,0,3,driver,driver_size,&needed) && needed==driver_size && driver[driver_size]==0xa5);
  struct { DWORD version; void *name,*environment,*path,*data,*config,*help,*dependencies,*monitor,*datatype; } *di=(void *)driver;
  assert(strstr(di->path,"gdi32.dll") && !strcmp(di->environment,"Windows 4.0") && !strcmp(di->datatype,"RAW"));
  assert(!((char *)di->dependencies)[0] && !((char *)di->dependencies)[1]); free(driver);
  uint8_t caps[400]; memset(caps,0xa5,sizeof(caps));
  assert(DeviceCapabilitiesA("PostScript",0,2,(char *)caps,0)==3 && w32_u16(caps)==1 && w32_u16(caps+4)==9 && caps[6]==0xa5);
  assert(DeviceCapabilitiesA("PostScript",0,3,(char *)caps,0)==3 && w32_u32(caps+16)==2100 && w32_u32(caps+20)==2970 && caps[24]==0xa5);
  assert(DeviceCapabilitiesA("PostScript",0,16,(char *)caps,0)==3 && !strcmp((char *)caps,"Letter") && !strcmp((char *)caps+128,"A4"));
  assert(DeviceCapabilitiesA("PostScript",0,18,0,0)==99 && DeviceCapabilitiesA("PostScript",0,7,0,0)==0);
  assert(DeviceCapabilitiesA("Missing",0,18,0,0)==-1 && last_error==1801);
  puts("PASS fx-bc native printer DEVMODE A/W, in-place merge, driver buffer contracts, paper/bin/resolution capabilities");

  assert(DeviceCapabilitiesA("PostScript",0,2,0,0)==3);
  uint16_t paper_ids[3];assert(DeviceCapabilitiesA("PostScript",0,2,(char *)paper_ids,0)==3);
  assert(paper_ids[0]==1 && paper_ids[1]==5 && paper_ids[2]==9);
  assert(DeviceCapabilitiesA("PostScript",0,8,0,0)==156 && DeviceCapabilitiesA("PostScript",0,10,0,0)==0x401);
  assert(DeviceCapabilitiesA("PostScript",0,7,0,0)==0 && DeviceCapabilitiesA("PostScript",0,18,0,0)==99);
  uint16_t bin=0;assert(DeviceCapabilitiesA("PostScript",0,6,(char *)&bin,0)==1 && bin==7);
  char bins[24];assert(DeviceCapabilitiesA("PostScript",0,12,bins,0)==1 && !strcmp(bins,"Automatic"));
  WCHAR caps_name[]={'P','o','s','t','S','c','r','i','p','t',0},paper_names[192];
  assert(DeviceCapabilitiesW(caps_name,0,16,paper_names,0)==3 && paper_names[0]=='L' && paper_names[128]=='A');
  assert(DeviceCapabilitiesA("Missing",0,2,0,0)==-1);
  uint8_t devmode[156],merged[156];assert(DocumentPropertiesA(0,handle,0,0,0,0)==156);
  assert(DocumentPropertiesA(0,handle,0,devmode,0,2)==1 && w32_u16(devmode+36)==156);
  w32_put32(devmode+40,0x101);w32_put16(devmode+44,2);w32_put16(devmode+54,3);
  assert(DocumentPropertiesA(0,handle,0,merged,devmode,10)==1);
  assert(w32_u16(merged+44)==2 && w32_u16(merged+54)==3);
  memset(merged,0xa5,sizeof(merged));assert(DocumentPropertiesA(0,handle,0,merged,0,6)==2);
  for(unsigned i=0;i<sizeof(merged);i++)assert(merged[i]==0xa5);
  dialog_result=1;assert(DocumentPropertiesA(0,handle,0,merged,0,6)==1);
  assert(w32_u16(merged+44)==2 && w32_u16(merged+46)==9 && w32_u16(merged+54)==2);
  dialog_result=2;assert(!PrinterProperties(0,handle));
  assert(!GetPrinterDriverA(handle,0,2,0,0,&needed) && last_error==122);
  buf=malloc(needed);assert(buf);DWORD driver2_size=needed;
  assert(!GetPrinterDriverA(handle,0,2,buf,needed-1,&needed) && needed==driver2_size);
  assert(GetPrinterDriverA(handle,0,2,buf,driver2_size,&needed));
  assert(!strcmp(((DRIVER_INFO_2A *)buf)->pName,"CiukiOS native") && strstr(((DRIVER_INFO_2A *)buf)->pDriverPath,"gdi32.dll"));free(buf);
  assert(!GetPrinterDriverW(handle,0,1,0,0,&needed) && last_error==122);buf=malloc(needed);assert(buf);
  assert(GetPrinterDriverW(handle,0,1,buf,needed,&needed) && ((DRIVER_INFO_1W *)buf)->pName[0]=='C');free(buf);
  for(unsigned level=3;level<=5;level+=2){
    assert(!GetPrinterDriverA(handle,0,level,0,0,&needed) && last_error==122);
    buf=malloc(needed);assert(GetPrinterDriverA(handle,0,level,buf,needed,&needed));
    if(level==3){DRIVER_INFO_3A *d=buf;assert(!strcmp(d->pDefaultDataType,"RAW") && !d->pDependentFiles[0] && !d->pDependentFiles[1]);}
    else assert(((DRIVER_INFO_5A *)buf)->dwDriverVersion==0x100);
    free(buf);
  }
  puts("PASS printer capabilities, ANSI/Unicode driver records, exact buffers and DEVMODE merge");
  assert(!GetPrinterA(handle, 2, 0, 0, &needed) && last_error == 122);
  buf = malloc(needed);
  assert(GetPrinterA(handle, 2, buf, needed, &needed));
  assert(((PRINTER_INFO_2A *)buf)->Attributes & PRINTER_ATTRIBUTE_DEFAULT);
  assert(((PRINTER_INFO_2A *)buf)->pDevMode && w32_u16((uint8_t *)((PRINTER_INFO_2A *)buf)->pDevMode+36)==156);
  PRINTER_INFO_4A offline={.Attributes=PRINTER_ATTRIBUTE_WORK_OFFLINE};
  assert(SetPrinterA(handle,4,&offline,0));assert(GetPrinterA(handle,2,buf,needed,&needed));
  assert((((PRINTER_INFO_2A *)buf)->Attributes&PRINTER_ATTRIBUTE_WORK_OFFLINE) && (((PRINTER_INFO_2A *)buf)->Status&0x80));
  assert(cp_printer_is_offline(root,0)==1);offline.Attributes=0;assert(SetPrinterA(handle,4,&offline,0));
  assert(!cp_printer_is_offline(root,0));
  assert(GetPrinterA(handle,2,buf,needed,&needed));
  PRINTER_INFO_2A *settings=buf;assert(settings->pDevMode);
  w32_put16((uint8_t *)settings->pDevMode+54,2);assert(SetPrinterA(handle,2,settings,0));
  assert(DocumentPropertiesA(0,handle,0,devmode,0,2)==1 && w32_u16(devmode+54)==2);
  w32_put16((uint8_t *)settings->pDevMode+54,1);assert(SetPrinterA(handle,2,settings,0));
  assert(SetDefaultPrinterA("PCL"));
  assert(!cp_printer_pause(root, 0, 1));
  assert(GetPrinterA(handle, 2, buf, needed, &needed));
  assert(!(((PRINTER_INFO_2A *)buf)->Attributes & PRINTER_ATTRIBUTE_DEFAULT));
  assert(((PRINTER_INFO_2A *)buf)->Status == 1);
  assert(!cp_printer_pause(root, 0, 0));
  assert(SetDefaultPrinterA("PostScript"));
  free(buf);
  DOC_INFO_1A doc = {"RAW test", 0, "unsupported"};
  assert(!StartDocPrinterA(handle, 1, &doc) && last_error == 1804);
  doc.pDatatype = "RAW";
  unsigned id = StartDocPrinterA(handle, 1, &doc);
  assert(id);
  assert(!EndPagePrinter(handle));
  assert(StartPagePrinter(handle));
  DWORD put;
  assert(WritePrinter(handle, "abc", 3, &put) && put == 3);
  assert(!EndDocPrinter(handle));
  assert(EndPagePrinter(handle));
  assert(EndDocPrinter(handle));
  struct cp_job job;
  assert(spool_rings>0);load_job(id, &job);
  assert(job.magic == CP_JOB_MAGIC && job.bytes == 3 &&
         !strcmp(job.title, "RAW test"));
  assert(!EnumJobsA(handle, 0, 10, 1, 0, 0, &needed, &returned) &&
         last_error == 122);
  buf = malloc(needed);
  assert(EnumJobsA(handle, 0, 10, 1, buf, needed, &needed, &returned) &&
         returned == 1);
  assert(((JOB_INFO_1A *)buf)->JobId == id &&
         !strcmp(((JOB_INFO_1A *)buf)->pDocument, "RAW test"));
  free(buf);
  assert(!GetJobA(handle,id,2,0,0,&needed) && last_error==122);
  void *fulljob=malloc(needed);assert(fulljob);
  assert(!GetJobA(handle,id,2,fulljob,needed-1,&needed) && last_error==122);
  assert(GetJobA(handle,id,2,fulljob,needed,&needed));JOB_INFO_2A *j2=fulljob;
  assert(j2->JobId==id && j2->Size==3 && j2->TotalPages==1 && j2->Submitted.wYear>=2026);
  assert(!strcmp(j2->pDatatype,"RAW") && !strcmp(j2->pUserName,"User") && j2->pDevMode);
  free(fulljob);
  assert(!GetJobW(handle,id,2,0,0,&needed) && last_error==122);fulljob=malloc(needed);
  assert(GetJobW(handle,id,2,fulljob,needed,&needed) && ((JOB_INFO_2W *)fulljob)->pDocument[0]=='R');free(fulljob);
  assert(SetJobA(handle, id, 0, 0, JOB_CONTROL_PAUSE));
  char path[1024];
  snprintf(path, sizeof(path), "%s/j%03u/ctl", root, id);
  FILE *f = fopen(path, "rb");
  assert(f && fgetc(f) == 'p');
  fclose(f);
  assert(cp_service_step(root) == 0);
  load_job(id, &job);
  assert(job.state == CP_PAUSED);
  assert(SetJobA(handle, id, 0, 0, JOB_CONTROL_RESUME));
  for (unsigned step = 0; step < 100; step++) {
    int progress = cp_service_step(root);
    assert(progress >= 0);
    if (!progress)
      break;
  }
  f = fopen(c.printers[0].port, "rb");
  assert(f && fgetc(f) == 'a' && fgetc(f) == 'b' && fgetc(f) == 'c' &&
         fgetc(f) == EOF);
  fclose(f);
  assert(!unlink(c.printers[0].port));
  id = StartDocPrinterA(handle, 1, &doc);
  assert(id);
  short_write = 1;
  assert(!WritePrinter(handle, "xx", 2, &put) && put == 1);
  short_write = 0;
  assert(!EndDocPrinter(handle));
  assert(AbortPrinter(handle));
  assert(ClosePrinter(handle));
  assert(!ClosePrinter(handle));
  HDC dc = CreateDCA("WINSPOOL", "PostScript", 0, 0);
  assert(dc && GetDeviceCaps(dc, 2) == 2 && GetDeviceCaps(dc, 8) == 816 &&
         GetDeviceCaps(dc, 88) == 96);

  uint8_t reset_mode[156]={0};w32_put16(reset_mode+36,156);w32_put32(reset_mode+40,1);w32_put16(reset_mode+44,2);
  assert(SetTextColor(dc,RGB(255,0,0))!=CLR_INVALID);assert(SaveDC(dc)>0);
  assert(ResetDCA(dc,reset_mode)==dc && GetDeviceCaps(dc,8)==1056);
  assert(GetTextColor(dc)==0 && !RestoreDC(dc,-1));
  w32_put16(reset_mode+44,0);assert(!ResetDCA(dc,reset_mode) && GetDeviceCaps(dc,8)==1056);
  w32_put16(reset_mode+44,1);assert(ResetDCA(dc,reset_mode)==dc && GetDeviceCaps(dc,8)==816);
  DOCINFOA info = {sizeof(info), "GDI page", 0, 0, 0};
  assert(StartPage(dc) == -1);
  /* fx-bc-w32q round 5: the AbortProc is asked by StartDoc and EndPage,
   * never by StartPage (Wine 10.0 gdi32 StartDocW; Wine comdlg32 printdlg
   * test). WIN.INI carries the printers as Windows 9x does. */
  assert(SetAbortProc(dc, count_abort) > 0 && !abort_calls);
  id = (unsigned)StartDocA(dc, &info);
  assert(id > 0 && abort_calls == 1);
  assert(StartPage(dc) == 1 && abort_calls == 1);
  {
    char line[300];
    snprintf(line, sizeof(line), "gdi32.dll,%s/output.prn", root);
    char got[300];
    assert(profile_get("Devices", "PostScript", "", got, sizeof(got)) && !strcmp(got, line));
    assert(profile_get("Devices", "Text", "", got, sizeof(got)) && !strcmp(got, line));
    strcat(line, ",15,45");
    assert(profile_get("PrinterPorts", "PCL", "", got, sizeof(got)) && !strcmp(got, line));
    snprintf(line, sizeof(line), "PostScript,gdi32.dll,%s/output.prn", root);
    assert(profile_get("windows", "device", "", got, sizeof(got)) && !strcmp(got, line));
    unsigned writes = profile_writes;
    assert(EnumPrintersA(2, 0, 2, 0, 0, &(DWORD){0}, &(DWORD){0}) || 1);
    assert(profile_writes == writes); /* unchanged entries are not rewritten */
  }
  assert(SetPixel(dc, 0, 0, 0) != CLR_INVALID);
  assert(!ResetDCA(dc,reset_mode) && last_error==1906);
  assert(EndDoc(dc) == -1);
  assert(EndPage(dc) == 1 && abort_calls == 2);
  assert(EndDoc(dc) == 1);
  assert(DeleteDC(dc));
  load_job(id, &job);
  assert(job.bytes > 1000);
  snprintf(path, sizeof(path), "%s/j%03u/data", root, id);
  f = fopen(path, "rb");
  assert(f);
  char prefix[32] = {0};
  assert(fread(prefix, 1, 15, f) == 15 &&
         !strncmp(prefix, "%!PS-Adobe-3.0", 13));
  fclose(f);
  discard_job(id);
  dc = CreateDCA(0, "PCL", 0, 0);
  assert(dc);
  id = (unsigned)StartDocA(dc, &info);
  assert(id > 0 && StartPage(dc) == 1 && EndPage(dc) == 1 && EndDoc(dc) == 1);
  assert(DeleteDC(dc));
  load_job(id, &job);
  assert(job.bytes > 1000);
  snprintf(path, sizeof(path), "%s/j%03u/data", root, id);
  f = fopen(path, "rb");
  assert(f);
  uint8_t emf_header[88];
  assert(fread(emf_header,1,sizeof(emf_header),f)==sizeof(emf_header));fclose(f);
  assert(w32_u32(emf_header)==1 && w32_u32(emf_header+40)==0x464d4520u);
  assert(w32_u32(emf_header+48)==job.bytes && w32_u32(emf_header+52)==3);
  for(unsigned step=0;step<1000 && !cp_job_read(root,id,&job);step++)assert(cp_service_step(root)>=0);
  assert(cp_job_read(root,id,&job)<0);
  f=fopen(c.printers[1].port,"rb");assert(f);char pcl[100]={0};assert(fread(pcl,1,sizeof(pcl)-1,f)>20);fclose(f);
  assert(strstr(pcl,"\033*t75R") && strstr(pcl,"\033*r1A"));assert(!unlink(c.printers[1].port));
  uint8_t legal_mode[156]={0};w32_put16(legal_mode+36,156);w32_put32(legal_mode+40,2);w32_put16(legal_mode+46,5);
  dc=CreateDCA(0,"PCL",0,legal_mode);assert(dc);id=(unsigned)StartDocA(dc,&info);
  assert(id>0 && StartPage(dc)==1 && SetPixel(dc,0,0,0)!=CLR_INVALID && EndPage(dc)==1 && EndDoc(dc)==1 && DeleteDC(dc));
  snprintf(path,sizeof(path),"%s/j%03u/data",root,id);f=fopen(path,"rb");assert(f);
  assert(fread(emf_header,1,88,f)==88 && w32_u32(emf_header+52)==4);fclose(f);
  for(unsigned step=0;step<2000 && !cp_job_read(root,id,&job);step++)assert(cp_service_step(root)>=0);
  assert(cp_job_read(root,id,&job)<0);assert(!unlink(c.printers[1].port));
  puts("PASS tiled Legal EMF page replays within existing player limits");
  paper_replay_matrix(&c);
  win32_port_changes(&c);
  win32_network_printing(&c);
  win32_user_connections(&c);
  win32_relay(&c);
  dc = CreateDCA("WINSPOOL", "PostScript", 0, 0);
  assert(dc);
  assert(StartDocA(dc, &info) > 0);
  assert(DeleteDC(dc));
  dc = CreateDCA("WINSPOOL", "Text", 0, 0);
  assert(dc);
  id = (unsigned)StartDocA(dc, &info);
  assert(id > 0 && StartPage(dc) == 1);
  assert(TextOutA(dc, 0, 0, "Hello", 5));
  assert(TextOutA(dc, 0, 16, "World", 5));
  assert(EndPage(dc) == 1 && EndDoc(dc) == 1 && DeleteDC(dc));
  snprintf(path, sizeof(path), "%s/j%03u/data", root, id);
  f = fopen(path, "rb");
  assert(f);
  assert(fread(emf_header,1,88,f)==88 && w32_u32(emf_header+40)==0x464d4520);fclose(f);
  for(unsigned step=0;step<1000;step++){int progress=cp_service_step(root);assert(progress>=0);if(!progress)break;}
  f=fopen(c.printers[2].port,"rb");assert(f);char text[64]={0};
  assert(fread(text,1,sizeof(text)-1,f)==15 && !strcmp(text,"Hello\r\nWorld\r\n\f"));fclose(f);
  assert(cp_job_read(root,id,&job)<0);
  assert(!unlink(c.printers[2].port));
  assert(OpenPrinterA("PostScript", &handle, 0));
  doc.pOutputFile = "C:\\Documents\\file.prn";
  id = StartDocPrinterA(handle, 1, &doc);
  assert(id && EndDocPrinter(handle));
  load_job(id, &job);
  assert(!strcmp(job.target, "/Documents/file.prn"));
  assert(ClosePrinter(handle));
  discard_job(id);
  uint8_t mode_a[156] = {0};
  w32_put16(mode_a + 36, sizeof(mode_a));
  w32_put32(mode_a + 40, 3);
  w32_put16(mode_a + 44, 2);
  w32_put16(mode_a + 46, 9);
  dc = CreateDCA("WINSPOOL", "PostScript", 0, mode_a);
  assert(dc && GetDeviceCaps(dc, 8) == 1122 && GetDeviceCaps(dc, 10) == 793);
  assert(DeleteDC(dc));
  uint8_t mode_w[220] = {0};
  w32_put16(mode_w + 68, sizeof(mode_w));
  w32_put32(mode_w + 72, 0x101);
  w32_put16(mode_w + 76, 2);
  w32_put16(mode_w + 86, 3);
  WCHAR device[] = {'P', 'o', 's', 't', 'S', 'c', 'r', 'i', 'p', 't', 0};
  dc = CreateDCW(0, device, 0, mode_w);
  assert(dc && GetDeviceCaps(dc, 8) == 1056);
  assert(ResetDCW(dc,mode_w)==dc && GetDeviceCaps(dc,8)==1056);
  id = (unsigned)StartDocA(dc, &info);
  assert(id > 0 && EndDoc(dc) == 1 && DeleteDC(dc));
  load_job(id, &job);
  assert(job.page.copies == 3 && job.page.landscape == 1);
  discard_job(id);
  {char connections[1024];snprintf(connections,sizeof(connections),"%s/connections",root);unlink(connections);}   /* the capture checks made user connections */
  c.printers[3]=c.printers[1];strcpy(c.printers[3].name,"Network Laser");strcpy(c.printers[3].port,"\\\\server\\printer");store_config(&c);
  assert(!EnumPrintersA(PRINTER_ENUM_CONNECTIONS,0,4,0,0,&needed,&returned) && last_error==122);
  buf=malloc(needed);assert(EnumPrintersA(PRINTER_ENUM_CONNECTIONS,0,4,buf,needed,&needed,&returned) && returned==1);
  assert(((PRINTER_INFO_4A *)buf)->Attributes&PRINTER_ATTRIBUTE_NETWORK);free(buf);
  assert(OpenPrinterA("\\\\server\\printer",&handle,0));assert(ClosePrinter(handle));
  c.printers[0].page.landscape = 1;
  c.printers[0].page.left = 700;
  assert(cp_page_valid(&c.printers[0].page));
  store_config(&c);
  dc = CreateDCA("WINSPOOL", "PostScript", 0, 0);
  assert(dc && GetDeviceCaps(dc, 8) == 1056 && DeleteDC(dc));
  /* COMDLG32 passes the printer's own driver name and a legacy port.
   * Neither is a filename override. FILE: prompts at StartDoc, outside
   * the GDI lock (the callback joins another thread that queries GDI). */
  dc=CreateDCA("CiukiOS native","PostScript","LPT1:",0);assert(dc);
  info=(DOCINFOA){sizeof(info),"Legacy port",0,0,0};
  id=(unsigned)StartDocA(dc,&info);assert(id && EndDoc(dc)==1 && DeleteDC(dc));
  load_job(id,&job);assert(!job.target[0] && !print_prompt_calls);discard_job(id);
  print_prompt_dc=CreateDCA("CiukiOS native","PostScript","FILE:",0);assert(print_prompt_dc);
  assert(StartDocA(print_prompt_dc,&info)==-1 && last_error==1223 && print_prompt_calls==1);
  print_prompt_accept=1;
  id=(unsigned)StartDocA(print_prompt_dc,&info);assert(id && print_prompt_calls==2);
  assert(EndDoc(print_prompt_dc)==1 && DeleteDC(print_prompt_dc));
  load_job(id,&job);assert(!strcmp(job.target,"/WINDOWS/SPOOL/selected.prn"));discard_job(id);
  puts("PASS fx-bc PrintDlg driver/port tuple, FILE prompt cancel/accept, exact queued output target and no GDI lock across the dialog");
  /* fx-inst-sysfacts round 2: the Windows 98 SE deletions and the driver
   * directory (Acrobat's uninstaller, DirectX 8.1 SETUPAPI.DLL). */
  {
    char dir[64]; DWORD got = 0;
    assert(!GetPrinterDriverDirectoryA(0, 0, 1, 0, 0, &got) && last_error == 122 && got == 18);
    assert(GetPrinterDriverDirectoryA(0, "Windows 4.0", 1, dir, sizeof(dir), &got) && !strcmp(dir, "C:\\WINDOWS\\SYSTEM"));
    assert(!GetPrinterDriverDirectoryA(0, 0, 2, dir, sizeof(dir), &got) && last_error == 124);
    assert(!GetPrinterDriverDirectoryA(0, "Windows NT x86", 1, dir, sizeof(dir), &got) && last_error == 1805);
    WCHAR wdir[64];
    assert(GetPrinterDriverDirectoryW(0, 0, 1, wdir, sizeof(wdir), &got) && got == 36 && wdir[0] == 'C' && !wdir[17]);
    assert(!DeletePrinterDriverA(0, 0, "Acrobat PDFWriter") && last_error == 1797);
    assert(!DeletePrinterDriverA(0, 0, "CiukiOS native") && last_error == 3001);   /* in use */
    assert(!DeletePortA(0, 0, "C:\\Acrobat\\*.pdf") && last_error == 1796);
    assert(!DeletePortA(0, 0, "/dev/lpt0") && last_error == 5);
    assert(!DeleteMonitorA(0, 0, "PDFWriter Monitor") && last_error == 3000);
    assert(!DeleteMonitorA(0, 0, "CiukiOS native") && last_error == 5);
    void *gone;
    assert(SetDefaultPrinterA("PCL") && OpenPrinterA("PCL", &gone, 0));
    assert(DeletePrinter(gone) && ClosePrinter(gone));
    assert(!OpenPrinterA("PCL", &gone, 0) && last_error == 1801);
    DWORD size = 64; char def[64];
    assert(GetDefaultPrinterA(def, &size) && !strcmp(def, "PostScript"));   /* the first remaining one */
    assert(EnumPrintersA(2, 0, 1, 0, 0, &needed, &returned) || last_error == 122);
    puts("PASS fx-inst-sysfacts WINSPOOL: driver directory, driver/port/monitor deletion errors, DeletePrinter and default handover");
  }
  /* fx-pointprint continuation 18, amended in c28: GDI/EMF output and printer DCs of a printer bound to an installed driver are
   * accepted and spooled as EMF (the spooler's driver host renders them); only an unreadable binding refuses them
   * (ERROR_UNKNOWN_PRINTER_DRIVER); RAW and OpenPrinter pass; DeletePrinter ends the binding. */
  {
    char bind[300];snprintf(bind,sizeof(bind),"%s/pointprint.bind",root);
    static const char line[]="0 1111111111111111111111111111111111111111111111111111111111111111 Authored Laser Printer\tPostScript\n";
    FILE *f=fopen(bind,"wb");assert(f && fputs(line,f)>=0 && !fclose(f));
    void *h2=0;assert(OpenPrinterA("PostScript",&h2,0));
    DOC_INFO_1A emf={"Bound EMF",0,"EMF"},raw={"Bound RAW",0,"RAW"};
    unsigned id=StartDocPrinterA(h2,1,&emf);assert(id && AbortPrinter(h2));
    id=StartDocPrinterA(h2,1,&raw);assert(id && AbortPrinter(h2));
    {
      /* A DC of the bound PostScript printer spools EMF (type record "E"), not CiukiOS's own PostScript. */
      HDC bound=CreateDCA("WINSPOOL","PostScript",0,0);assert(bound);
      DOCINFOA doc={sizeof(doc),"Bound DC",0,"RAW",0};int job=StartDocA(bound,&doc);assert(job>0);
      char type[300];snprintf(type,sizeof(type),"%s/j%03d/type",root,job);
      FILE *t=fopen(type,"rb");char kind=0;assert(t && fread(&kind,1,1,t)==1 && kind=='E');fclose(t);
      assert(AbortDoc(bound)>0 && DeleteDC(bound));
    }
    {
      /* fx-pointprint c29: EndDocPrinter offers the bound printer's EMF to its driver in this process's session
       * (printspool --render-postscript): a PostScript driver's output becomes the job's RAW data, any other answer keeps
       * the EMF. */
      char path[300]; DWORD put;
      ps_exit = 0; unsigned ps = StartDocPrinterA(h2,1,&emf);
      assert(ps && WritePrinter(h2,"EMFDATA",7,&put) && EndDocPrinter(h2) && ps_spawns == 1);
      assert(strstr(ps_command, "\"/System/printspool\" --render-postscript - 0 \"") && strstr(ps_command, "\" \"Bound EMF\" 612 792 "));
      snprintf(path,sizeof(path),"%s/j%03u/type",root,ps); assert(access(path,F_OK));
      snprintf(path,sizeof(path),"%s/j%03u/data",root,ps); FILE *d=fopen(path,"rb"); char data[32]={0};
      assert(d && fread(data,1,sizeof(data)-1,d)==10 && !strcmp(data,"%!PS fake\n")); fclose(d);
      struct cp_job job; assert(!cp_job_read(root,ps,&job) && job.bytes==10);
      assert(!cp_job_control(root,ps,CP_CANCEL));
      for(unsigned step=0;step<200 && !cp_job_read(root,ps,&job);step++)assert(cp_service_step(root)>=0);
      assert(cp_job_read(root,ps,&job)<0);
      ps_exit = 3; ps = StartDocPrinterA(h2,1,&emf);
      assert(ps && WritePrinter(h2,"EMFDATA",7,&put) && EndDocPrinter(h2) && ps_spawns == 2);
      snprintf(path,sizeof(path),"%s/j%03u/type",root,ps); d=fopen(path,"rb"); char kind=0;
      assert(d && fread(&kind,1,1,d)==1 && kind=='E'); fclose(d);
      assert(!cp_job_read(root,ps,&job) && job.bytes==7);
      assert(!cp_job_control(root,ps,CP_CANCEL));
      for(unsigned step=0;step<200 && !cp_job_read(root,ps,&job);step++)assert(cp_service_step(root)>=0);
      assert(cp_job_read(root,ps,&job)<0);
      /* fx-pointprint c30 decision 2: the render mode's cached answer for this generation and model (apps/libprint/drvtech.h,
       * <queue>/pointprint.tech): "not PostScript" starts no process; "PostScript" still asks the driver. */
      char tech[300]; snprintf(tech,sizeof(tech),"%s/pointprint.tech",root);
      FILE *cache=fopen(tech,"wb"); assert(cache && fputs("1111111111111111111111111111111111111111111111111111111111111111 O Authored Laser Printer\n",cache)>=0 && !fclose(cache));
      ps_exit = 0; ps = StartDocPrinterA(h2,1,&emf);
      assert(ps && WritePrinter(h2,"EMFDATA",7,&put) && EndDocPrinter(h2) && ps_spawns == 2);   /* no render: the EMF stays */
      snprintf(path,sizeof(path),"%s/j%03u/type",root,ps); d=fopen(path,"rb"); kind=0;
      assert(d && fread(&kind,1,1,d)==1 && kind=='E'); fclose(d);
      assert(!cp_job_control(root,ps,CP_CANCEL));
      for(unsigned step=0;step<200 && !cp_job_read(root,ps,&job);step++)assert(cp_service_step(root)>=0);
      cache=fopen(tech,"wb"); assert(cache && fputs("1111111111111111111111111111111111111111111111111111111111111111 P Authored Laser Printer\n",cache)>=0 && !fclose(cache));
      ps = StartDocPrinterA(h2,1,&emf);
      assert(ps && WritePrinter(h2,"EMFDATA",7,&put) && EndDocPrinter(h2) && ps_spawns == 3);   /* a PostScript answer renders */
      snprintf(path,sizeof(path),"%s/j%03u/type",root,ps); assert(access(path,F_OK));
      assert(!cp_job_control(root,ps,CP_CANCEL));
      for(unsigned step=0;step<200 && !cp_job_read(root,ps,&job);step++)assert(cp_service_step(root)>=0);
      assert(!unlink(tech));
      ps_exit = -1;
      puts("PASS fx-pointprint c30 winspool: the cached PostScript answer of the bound driver generation spares the render of a non-PostScript driver");
      puts("PASS fx-pointprint c29 winspool: a PostScript driver renders at EndDocPrinter in the application's session (RAW job); other drivers keep EMF");
    }
    /* The binding follows slot AND name: a line for another name does not bind this printer. */
    f=fopen(bind,"wb");assert(f && fputs("0 1111111111111111111111111111111111111111111111111111111111111111 Authored Laser Printer\tOther\n",f)>=0 && !fclose(f));
    id=StartDocPrinterA(h2,1,&emf);assert(id && AbortPrinter(h2));
    /* A damaged file means the binding is unknown: refused, never rendered natively. */
    f=fopen(bind,"wb");assert(f && fputs("garbage\n",f)>=0 && !fclose(f));
    assert(!StartDocPrinterA(h2,1,&emf) && last_error==1797);
    id=StartDocPrinterA(h2,1,&raw);assert(id && AbortPrinter(h2));
    assert(!unlink(bind));
    id=StartDocPrinterA(h2,1,&emf);assert(id && AbortPrinter(h2));
    HDC dc=CreateDCA("WINSPOOL","PostScript",0,0);assert(dc && DeleteDC(dc));
    assert(ClosePrinter(h2));
    /* DeletePrinter ends the binding; the slot's next printer starts unbound. */
    PRINTER_INFO_2A pinfo={0};pinfo.pPrinterName="Bound Later";pinfo.pPortName="\\\\server\\bound";pinfo.pDriverName="CiukiOS native";pinfo.pPrintProcessor="WinPrint";pinfo.pDatatype="RAW";
    void *later=AddPrinterA(0,2,&pinfo);assert(later);
    struct cp_config now;assert(!cp_config_load(root,&now));unsigned slot=CP_PRINTERS;
    for(unsigned i=0;i<CP_PRINTERS;i++)if(now.printers[i].present && !strcmp(now.printers[i].name,"Bound Later"))slot=i;assert(slot<CP_PRINTERS);
    f=fopen(bind,"wb");assert(f && fprintf(f,"%u 2222222222222222222222222222222222222222222222222222222222222222 Authored Laser Printer\tBound Later\n",slot)>0 && !fclose(f));
    id=StartDocPrinterA(later,1,&emf);assert(id && AbortPrinter(later));
    assert(DeletePrinter(later) && ClosePrinter(later));
    { FILE *g=fopen(bind,"rb");if(g){char text[64]={0};assert(!fread(text,1,sizeof(text)-1,g));fclose(g);} }   /* the file is empty or gone */
    later=AddPrinterA(0,2,&pinfo);assert(later);
    id=StartDocPrinterA(later,1,&emf);assert(id && AbortPrinter(later) && ClosePrinter(later));
    puts("PASS fx-pointprint c18/c28 winspool: a bound printer spools EMF from jobs and DCs (forced EMF), RAW passes, name match, damaged file refuses (1797), DeletePrinter ends the binding");
    {char leftover[300];snprintf(leftover,sizeof(leftover),"%s/pointprint.bind",root);unlink(leftover);}
  }
  /* fx-cdx: native Printers and other processes replace the shared record
   * without calling this process's Win32 setters. Both dialog enumeration
   * and WIN.INI must observe the new names, ports and default. */
  {
    struct cp_config changed;
    assert(!cp_config_load(root, &changed));
    changed.printers[1] = changed.printers[0];
    strcpy(changed.printers[1].name, "Native network printer");
    strcpy(changed.printers[1].port, "\\\\server\\changed");
    changed.printers[0].present = 0;
    changed.default_printer = 1;
    store_config(&changed);
    assert(!EnumPrintersA(PRINTER_ENUM_LOCAL, 0, 2, 0, 0, &needed, &returned) && last_error == 122);
    buf = malloc(needed);
    assert(EnumPrintersA(PRINTER_ENUM_LOCAL, 0, 2, buf, needed, &needed, &returned));
    unsigned found = 0;
    for (unsigned i = 0; i < returned; i++) {
      PRINTER_INFO_2A *printer = (PRINTER_INFO_2A *)buf + i;
      assert(strcmp(printer->pPrinterName, "PostScript"));
      if (!strcmp(printer->pPrinterName, "Native network printer")) {
        assert(!strcmp(printer->pPortName, "\\\\server\\changed"));
        found++;
      }
    }
    assert(found == 1);
    free(buf);
    char got[300];
    assert(!profile_get("Devices", "PostScript", "", got, sizeof(got)));
    assert(!profile_get("PrinterPorts", "PostScript", "", got, sizeof(got)));
    assert(profile_get("Devices", "Native network printer", "", got, sizeof(got)) &&
           !strcmp(got, "gdi32.dll,\\\\server\\changed"));
    assert(profile_get("windows", "device", "", got, sizeof(got)) &&
           !strcmp(got, "Native network printer,gdi32.dll,\\\\server\\changed"));
    DWORD length = sizeof(got);
    assert(GetDefaultPrinterA(got, &length) && !strcmp(got, "Native network printer"));
    unsigned writes = profile_writes;
    length = sizeof(got);
    assert(GetDefaultPrinterA(got, &length) && profile_writes == writes);
    memset(changed.printers, 0, sizeof(changed.printers));
    store_config(&changed);
    assert(EnumPrintersA(PRINTER_ENUM_LOCAL, 0, 2, 0, 0, &needed, &returned) && !needed && !returned);
    assert(!profile_get("windows", "device", "", got, sizeof(got)));
    assert(!profile_get("Devices", "Native network printer", "", got, sizeof(got)));
    assert(profile_put("windows", "device", "Foreign,other.dll,LPT1:"));
    assert(EnumPrintersA(PRINTER_ENUM_LOCAL, 0, 2, 0, 0, &needed, &returned));
    assert(profile_get("windows", "device", "", got, sizeof(got)) && !strcmp(got, "Foreign,other.dll,LPT1:"));
    puts("PASS fx-cdx native printer changes refresh enumeration and WIN.INI without redundant writes");
  }
  /* Private runtime fixture: read config and publish/replay jobs in its
   * queue, with no write to the owner's WIN.INI or printer configuration. */
  snprintf(isolated_root,sizeof(isolated_root),"%s/isolated",root);
  assert(!cp_init(isolated_root));
  char private_output[700];snprintf(private_output,sizeof(private_output),"%s/output.prn",isolated_root);
  struct cp_config isolated_config={.magic=CP_CONFIG_MAGIC,.version=1};
  isolated_config.printers[0].present=1;isolated_config.printers[0].driver=CP_POSTSCRIPT;
  cp_page_default(&isolated_config.printers[0].page);strcpy(isolated_config.printers[0].name,"Area PS");
  assert(strlen(private_output)<sizeof(isolated_config.printers[0].port));strcpy(isolated_config.printers[0].port,private_output);
  assert(!cp_config_save(isolated_root,&isolated_config));
  /* An old private fixture may resolve paper, but never migrate the machine
   * spool or synchronize WIN.INI. */
  char private_config_path[700];snprintf(private_config_path,sizeof(private_config_path),"%s/printers",isolated_root);
  FILE *private_config_file=fopen(private_config_path,"wb");assert(private_config_file);
  assert(fwrite(&isolated_config,sizeof(isolated_config),1,private_config_file)==1 && !fclose(private_config_file));
  unsigned writes_before=profile_writes,rings_before=spool_rings;isolated_environment=1;
  DWORD bytes_needed=0,private_count=0;
  EnumPrintersA(2,0,4,NULL,0,&bytes_needed,&private_count);assert(bytes_needed);
  void *private_info=malloc(bytes_needed);assert(private_info);
  assert(EnumPrintersA(2,0,4,private_info,bytes_needed,&bytes_needed,&private_count) && private_count==1);free(private_info);
  HDC private_dc=CreateDCA("WINSPOOL","Area PS",NULL,NULL);assert(private_dc);
  DOCINFOA private_doc={sizeof(private_doc),"Area isolated",NULL,NULL,0};
  int private_started=StartDocA(private_dc,&private_doc);
  if(private_started<=0)fprintf(stderr,"private StartDoc=%d error=%u\n",private_started,last_error);
  assert(private_started>0);
  int private_page=StartPage(private_dc);
  if(private_page<=0)fprintf(stderr,"private StartPage=%d error=%u\n",private_page,last_error);
  assert(private_page>0);assert(Rectangle(private_dc,20,20,120,60));
  assert(EndPage(private_dc)>0 && EndDoc(private_dc)>0 && DeleteDC(private_dc));
  assert(profile_writes==writes_before && spool_rings==rings_before);isolated_environment=0;
  unsigned ids[CP_JOBS];int jobs;
  for(unsigned turn=0;(jobs=cp_job_ids(isolated_root,ids))>0 && turn<5000;turn++)assert(cp_service_step(isolated_root)>=0);
  assert(jobs==0);FILE *printed=fopen(private_output,"rb");assert(printed);assert(fgetc(printed)=='%');assert(!fclose(printed));
  assert(!unlink(private_output));
  const char *leaves[]={"printers","printers.bak","printers.tmp","printers.ext","printers.ext.bak"};
  for(unsigned k=0;k<sizeof(leaves)/sizeof(*leaves);k++){char leaf[700];snprintf(leaf,sizeof(leaf),"%s/%s",isolated_root,leaves[k]);assert(!unlink(leaf) || errno==ENOENT);}
  assert(!rmdir(isolated_root));
  puts("PASS isolated runtime print queue: GDI/EMF output, owner WIN.INI untouched");
  test_reset();
  snprintf(path, sizeof(path), "%s/printers", root);
  assert(!unlink(path));
  snprintf(path, sizeof(path), "%s/connections", root);   /* SetDefaultPrinter keeps the user's choice here */
  assert(!unlink(path) || errno==ENOENT);
  assert(!rmdir(root));
  puts("PASS G31 Win32 enumeration, shared queue, RAW, controls, faults, "
       "PS/PCL GDI lifecycle and cleanup");
  return 0;
}
