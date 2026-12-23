/* Drive-path file service. Native paths and descriptors retain their F2 ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/files.h>
#include <ciuki/vfs_hooks.h>
#include "../../fs/network_native.h"
#include <ciuki/clock.h> /* fx-bc-nw4: SetFileTime on network files (FAT local -> UTC) */
#pragma weak px_network_metadata_locked
#pragma weak px_network_handle_metadata_locked
#pragma weak px_network_lock_locked
#pragma weak np_stat
#pragma weak np_print_request
#pragma weak np_drive_mask
#pragma weak np_volume
extern bool optical_image_visible(struct vfs *, unsigned, const struct security_subject *) __attribute__((weak));
#include <ciuki/kernel.h>
#include <ciuki/w32_core.h>
#include <ciuki/dosdevice.h>
#include <ciuki/w32_objects.h>
#pragma weak w32_protect_file /* isolated filesystem host fixtures */
#include <ciuki/w32_fonts.h>
#include <ciuki/com.h>
#include <ciuki/security_device.h>
#include "latency.h"
#include "../../core/lease_perf.h"
#pragma weak com_control
#pragma weak com_rw_user
#pragma weak com_wait_event
#pragma weak com_transfer_user
/* fx-gap61 w32r2: a blocking WaitCommEvent ends when its thread is being
 * terminated or its process stops (the cancellation rule of the lock wait). */
static bool w32_comm_cancelled(void) {
  struct proc_thread *t=proc_thread_for(g_current);
  return !t || t->process->state!=PROC_LIVE || (t->w32 && t->w32->terminate_requested);
}
/* fx-w32write: largest WriteFile relayed as one native write (32 pages). */
#define W32_WRITE_RUN 131072u
/* fs/spool_ring.c; absent from host fixtures that include this file. */
extern bool spool_publication(const char *) __attribute__((weak));
extern void spool_ring(struct vfs *) __attribute__((weak));
/* sec-user-05: a profile session's own queue rings its own worker. */
extern void spool_ring_from(struct vfs *, const char *, struct process *) __attribute__((weak));
static uint32_t dos_error(int e) {
  switch (e) {
  case 0:
    return 0;
  case -ENOENT:
    return 2;
  case -ENOTDIR:
    return 3;
  case -EMFILE:
    return 4;
  case -EACCES:
  case -EPERM:
  case -EROFS:
    return 5;
  case -EAGAIN:
  case -VFS_ELOCK:
    return 33;
  case -VFS_ELOCKFULL:
    return 36;
  case -EBADF:
    return 6;
  case -EBUSY:
    return 170;
  case -ENODEV:
    return 55;
  case -ENETUNREACH:
  case -EHOSTUNREACH:
  case -ECONNREFUSED:
    return 53;
  case -ENOTCONN:
  case -ECONNRESET:
    return 64;
  case -ETIMEDOUT:
    return 121;
  case -ENXIO:
    return 21; /* fx-emptydrive: ERROR_NOT_READY, an empty CD-ROM/floppy drive */
  case -EINTR:
    return 995;
  case -EFAULT:
    return 998;
  case -ENOMEM:
    return 8;
  case -EXDEV:
    return 17;
  case -EIO:
    return 1117;
  case -ENOSPC:
    return 112;
  case -EEXIST:
    return 80;
  case -ENOTEMPTY:
    return 145;
  case -ENAMETOOLONG:
    return 206;
  case -EFBIG:
  case -EOVERFLOW:
    return 223;
  case -ENOSYS:
    return 120;
  case -EOPNOTSUPP:
    return 50;
  case -ELOOP: /* fx-ntfsreparse: more than 63 reparse points, or a loop */
    return 1921; /* ERROR_CANT_RESOLVE_FILENAME */
  default:
    return 87;
  }
}
/* fx-bc-nw3: GetDiskFreeSpace(Ex) and GetVolumeInformation on a mapped
 * drive or a UNC root ask the server (TRANS2_QUERY_FS_INFORMATION through
 * the provider). A provider without volume data keeps the DRIVE_REMOTE
 * record and answers ERROR_NOT_SUPPORTED for space, as before. */
static uint32_t remote_volume(struct vfs *v, struct np_identity id, const char *path,
                              struct ciuki_w32_disk_info *info) {
  info->type = 4;
  memcpy(info->filesystem, "CIFS", 5);
  struct np_volume vol;
  int e = VFS_PROVIDER_IO(v, np_volume(v->network, id, path, &vol));
  if (e == -EOPNOTSUPP)
    return 50;
  if (e)
    return dos_error(e);
  info->serial = vol.serial;
  info->filesystem_flags = 2u | 4u;
  info->sector_bytes = vol.sector_bytes ? vol.sector_bytes : 512;
  info->cluster_bytes = vol.cluster_bytes ? vol.cluster_bytes : info->sector_bytes;
  info->max_component = vol.max_component ? vol.max_component : 255;
  vol.label[sizeof(vol.label) - 1] = 0;
  vol.filesystem[sizeof(vol.filesystem) - 1] = 0;
  memcpy(info->label, vol.label, sizeof(info->label) < sizeof(vol.label) ? sizeof(info->label) : sizeof(vol.label));
  info->label[sizeof(info->label) - 1] = 0;
  if (vol.filesystem[0])
    memcpy(info->filesystem, vol.filesystem, sizeof(info->filesystem));
  info->free_low = (uint32_t)vol.available;
  info->free_high = (uint32_t)(vol.available >> 32);
  info->total_low = (uint32_t)vol.total;
  info->total_high = (uint32_t)(vol.total >> 32);
  return 0;
}
static int copy_path(uint32_t va, char out[FS_PATH_BYTES]) {
  if (!va)
    return -EINVAL;
  /* Pin once per short piece. Never probe the page after the terminator.
   * A short readable tail (e.g. at the user limit) still gets byte semantics. */
  for (unsigned i = 0; i < FS_PATH_BYTES;) {
    if (va > UINT32_MAX - i) return -EFAULT;
    unsigned n = PAGE_SIZE - ((va + i) & (PAGE_SIZE - 1));
    if (n > 64) n = 64;
    if (n > FS_PATH_BYTES - i) n = FS_PATH_BYTES - i;
    if (copy_from_user(out + i, va + i, n)) {
      if (n == 1 || copy_from_user(out + i, va + i, 1)) return -EFAULT;
      n = 1;
    }
    for (unsigned end = i + n; i < end; i++)
      if (!out[i]) return i ? 0 : -ENOENT;
  }
  return -ENAMETOOLONG;
}
static bool driver_destination(const char *full){
  static const char root[]="C:\\WINDOWS\\";
  for(unsigned i=0;i<sizeof(root)-1;i++)if(path_upper((uint8_t)full[i])!=(uint8_t)root[i])return false;
  unsigned n=(unsigned)strlen(full);if(n<4||full[n-4]!='.')return false;
  char ext[4];for(unsigned i=0;i<3;i++)ext[i]=(char)path_upper((uint8_t)full[n-3+i]);ext[3]=0;
  return !strncmp(ext,"VXD",4)||!strncmp(ext,"SYS",4)||!strncmp(ext,"DRV",4);
}
/* fx-safedisc round 5 (lead decision 2026-12-09): a SafeDisc 2 title
 * answered through the NT route (shim secdrv@1, w32_process.secdrv) may
 * store its own secdrv.sys, which Windows XP keeps in
 * C:\WINDOWS\System32\drivers and which drvmgt.dll copies there when needed
 * (Wine bug 30155: "secdrv.sys copied to system32\drivers" by 2.05.030;
 * the image has Windows 98's empty System32\Drivers, Resource Kit "Setup
 * Files Overview"). C:\WINDOWS\SYSTEM\DRIVERS\SECDRV.SYS is the same copy as
 * the title computes it from GetSystemDirectory, which answers Windows 98's
 * C:\WINDOWS\SYSTEM (dirs.c) whatever the version shim. The file is stored
 * and never loaded: CiukiOS loads no Windows driver, and the
 * title's \\.\Secdrv is KERNEL32's user-mode answer (ntdevice.c). The same
 * file extracted first into the Windows 98 default TEMP (C:\WINDOWS\TEMP and
 * below, the TEMP of a session without a profile) is the copy's source and is
 * stored too. Every other driver file, and secdrv.sys from any other process,
 * keeps the driver refusal. */
static bool upper_prefix(const char *full,const char *literal){
  for(;*literal;full++,literal++)if(!*full||path_upper((uint8_t)*full)!=(uint8_t)*literal)return false;
  return true;
}
static bool secdrv_file(const struct process *p,const char *full){
  if(!p->w32||!p->w32->secdrv)return false;
  static const char drivers[]="C:\\WINDOWS\\SYSTEM32\\DRIVERS\\SECDRV.SYS",system[]="C:\\WINDOWS\\SYSTEM\\DRIVERS\\SECDRV.SYS",
                    name[]="\\SECDRV.SYS";
  size_t n=strlen(full);
  if(n<sizeof(name)-1||!upper_prefix(full+n-(sizeof(name)-1),name))return false;
  return (n==sizeof(drivers)-1&&upper_prefix(full,drivers))||(n==sizeof(system)-1&&upper_prefix(full,system))||
         upper_prefix(full,"C:\\WINDOWS\\TEMP\\");
}
/* fx-cfgloss round 2: a DOS device name in any Win32 path names the
 * device, never a file (ciuki/dosdevice.h: Wine 10.0 RtlIsDosDeviceName_U;
 * Microsoft "Naming Files, Paths, and Namespaces"). Half-Life 1.1.1.0's
 * FS_FPrintf measures each line with fopen("nul:","w"); refused, every line
 * of config.cfg was dropped. out is the device node (none for the console
 * names: the console is KERNEL32's); full is "\\.\" and the name as
 * written, as RtlGetFullPathName_U returns it. */
static bool w32_device_path(const char *input, const struct ciuki_dos_device *dev,
                            char out[CIUKI_PATH_MAX], char full[FS_PATH_BYTES]) {
  memcpy(full, "\\\\.\\", 4);
  if (dev->device_path && input[2] == '?')
    full[2] = '?'; /* fx-w32files item 3: \\?\NAME keeps its prefix (Wine RtlGetFullPathName_U) */
  memcpy(full + 4, input + dev->offset, dev->length);
  full[4 + dev->length] = 0;
  out[0] = 0;
  if (dev->kind == CIUKI_DOSDEV_NUL)
    memcpy(out, "/dev/null", 10);
  else if (dev->kind == CIUKI_DOSDEV_COM || dev->kind == CIUKI_DOSDEV_LPT) {
    memcpy(out, dev->kind == CIUKI_DOSDEV_COM ? "/dev/com1" : "/dev/lpt1", 10);
    out[8] = (char)('0' + dev->unit);
  }
  return out[0] != 0;
}
uint32_t w32_native_path(struct process *p, const char *name,
                         char out[CIUKI_PATH_MAX], char full[FS_PATH_BYTES]);
/* The folder before a device name must exist (Wine 10.0
 * RtlDosPathNameToNtPathName_U is_valid_directory; CreateFile, DeleteFile,
 * GetFileAttributes, FindFirstFile... answer ERROR_PATH_NOT_FOUND). Also
 * the MS-DOS and Windows 9x "IF EXIST folder\NUL" idiom. Takes the namespace
 * lock itself: call it with no VFS lock held. */
static uint32_t device_folder(struct process *p, struct px_namespace *s, struct px_node *cwd,
                              const char *input, const struct ciuki_dos_device *dev) {
  if (dev->device_path || !dev->offset)
    return 0;
  char *buffer = w32_alloc(FS_PATH_BYTES * 2 + CIUKI_PATH_MAX);
  if (!buffer)
    return 8;
  char *prefix = buffer, *full = buffer + FS_PATH_BYTES, *native = full + FS_PATH_BYTES;
  memcpy(prefix, input, dev->offset);
  prefix[dev->offset] = 0;
  uint32_t error = w32_native_path(p, prefix, native, full) ? 3 : 0;
  if (!error) {
    vfs_lock(s->vfs, 0);
    struct px_path r;
    if (px_resolve_as_locked(s, cwd, native, false, px_process_subject(p), &r) || r.node->kind != PX_DIRECTORY)
      error = 3;
    vfs_unlock(s->vfs);
  }
  w32_free(buffer, FS_PATH_BYTES * 2 + CIUKI_PATH_MAX);
  return error;
}
/* fx-w32files item 5 (ntfsreparse review F8): Windows keeps the current
 * directory as the text it was set to (RtlSetCurrentDirectory_U stores the
 * full path name; GetCurrentDirectory returns it and RtlGetFullPathName_U
 * resolves "." and ".." against it), as the legacy tables keep the logical
 * path (vfs.c cwd_logical, chdir_link) and the DOS CDS its current path. A
 * folder entered through a junction or symbolic link keeps that text: its
 * drive is the logical one (cwd_drive), and drive_cwd is indexed by it. */
static unsigned w32_cwd_drive(struct process *p) {
  struct px_node *c = p->cwd;
  unsigned drive = c ? c->drive : 2;
  if (p->w32 && p->w32->cwd_drive < 26) {
    struct w32_cwd_text *text = p->w32->cwd_text[p->w32->cwd_drive];
    if (text && c && text->node == c)
      drive = p->w32->cwd_drive;
  }
  return drive < 26 ? drive : 2;
}
/* The record of drive's directory: node (retained here) and its native
 * logical text, or none (node 0). A failed allocation leaves none: the
 * folder's own path is answered, as before. */
static void cwd_text_set(struct process *p, unsigned drive, struct px_node *node, const char *text) {
  struct w32_cwd_text *old = p->w32->cwd_text[drive], *record = 0;
  size_t n = text ? strlen(text) : 0;
  if (node && n && n < sizeof(record->text) && p->cwd_retain && p->cwd_release &&
      (record = w32_alloc(sizeof(*record)))) {
    p->cwd_retain(node);
    record->node = node;
    memcpy(record->text, text, n + 1);
  }
  p->w32->cwd_text[drive] = record;
  if (old) {
    if (p->cwd_release)
      p->cwd_release(old->node);
    w32_free(old, sizeof(*old));
  }
}
/* fx-w32files item 4: a name after exactly \\?\ goes to the file system
 * unparsed (Microsoft Learn "Naming Files, Paths, and Namespaces": the
 * prefix tells the Windows APIs "to disable all string parsing and to send
 * the string that follows it straight to the file system"; Wine 10.0
 * ntdll/path.c RtlDosPathNameToNtPathName_U_WithStatus copies it to \??\
 * verbatim): no '/' conversion, no trimming of trailing dots or spaces, no
 * "." or ".." processing, no current directory. As Wine
 * ntdll/unix/file.c lookup_unix_name, an empty component (a duplicate
 * backslash), a "." or ".." component, a character below 32, '*', '?',
 * '<', '>', '|', '"' or '/' is ERROR_INVALID_NAME (STATUS_OBJECT_NAME_
 * INVALID). X:\... is that drive's path; UNC\server\share... is the UNC
 * name \\server\share... (\??\UNC, the redirector), returned in unc for
 * the UNC rules (W32_VERBATIM_UNC). Anything else (\\?\C: alone, a volume
 * GUID, \\?\GLOBALROOT) names no file here: ERROR_FILE_NOT_FOUND, as before.
 * The namespace keeps its own limit (FS_PATH_CHARS): a longer name is
 * ERROR_FILENAME_EXCED_RANGE. */
#define W32_VERBATIM_UNC 0xffffffffu
static uint32_t w32_verbatim_path(const char *rest, char out[CIUKI_PATH_MAX], char full[FS_PATH_BYTES],
                                  char unc[FS_PATH_BYTES], bool mask) {
  bool is_unc = path_upper((uint8_t)rest[0]) == 'U' && path_upper((uint8_t)rest[1]) == 'N' &&
                path_upper((uint8_t)rest[2]) == 'C' && rest[3] == '\\';
  bool letter = path_upper((uint8_t)rest[0]) >= 'A' && path_upper((uint8_t)rest[0]) <= 'Z' && rest[1] == ':';
  bool drive = letter && rest[2] == '\\';
  if (letter && rest[2] && !drive)
    return 123; /* \\?\C:/x: '/' is no NT separator */
  if (!is_unc && !drive)
    return 2;
  const char *body = rest + (is_unc ? 4 : 3);
  for (const char *q = body; *q;) {
    const char *s = q;
    bool wild = false;
    while (*q && *q != '\\') {
      uint8_t c = (uint8_t)*q;
      if (c < 32 || c == '<' || c == '>' || c == '|' || c == '"' || c == '/')
        return 123;
      wild |= c == '*' || c == '?';
      q++;
    }
    /* A wildcard is FindFirstFile's mask, which Wine 10.0 kernelbase
     * FindFirstFileExW splits off before the directory is looked up: it is
     * allowed in the last component of a find only (review rv-w32files
     * finding 3); any other call keeps STATUS_OBJECT_NAME_INVALID. */
    if (wild && (*q || !mask))
      return 123;
    unsigned n = (unsigned)(q - s);
    if (!n || (n == 1 && s[0] == '.') || (n == 2 && s[0] == '.' && s[1] == '.'))
      return 123;
    if (*q)
      q++;
  }
  size_t n = strlen(body);
  if (is_unc) {
    if (!n || n + 2 >= FS_PATH_BYTES)
      return n ? 206 : 123;
    unc[0] = unc[1] = '\\';
    memcpy(unc + 2, body, n + 1);
    return W32_VERBATIM_UNC;
  }
  unsigned d = (unsigned)(path_upper((uint8_t)rest[0]) - 'A');
  if (n + 3 >= FS_PATH_BYTES || n + 7 >= CIUKI_PATH_MAX)
    return 206;
  full[0] = (char)('A' + d);
  full[1] = ':';
  full[2] = '\\';
  memcpy(full + 3, body, n + 1);
  char *native = out;
  if (d != 2) {
    memcpy(out, "/mnt/", 5);
    out[5] = (char)('A' + d);
    native = out + 6;
  }
  native[0] = '/';
  for (size_t i = 0; i <= n; i++)
    native[i + 1] = body[i] == '\\' ? '/' : body[i];
  return 0;
}
/* Trim each component before lexical normalization, so ".. " is a parent.
 * UNC and device prefixes are classified before slash conversion. */
static uint32_t w32_native_path_as(struct process *p, const char *name,
                                   char out[CIUKI_PATH_MAX], char full[FS_PATH_BYTES], bool mask) {
  const char *port=name;
  if (!strncmp(port,"\\\\.\\",4)) port+=4;
  if (path_upper((uint8_t)port[0])=='C' &&
      path_upper((uint8_t)port[1])=='O' &&
      path_upper((uint8_t)port[2])=='M' && port[3]>='1' && port[3]<='8' &&
      (!port[4] || (port[4]==':' && !port[5]))) {
    memcpy(out,"/dev/com1",10); out[8]=port[3];
    memcpy(full,"COM1",5);full[3]=port[3];return 0;
  }
  char clean[FS_PATH_BYTES], cwd[CIUKI_PATH_MAX], normal[FS_PATH_BYTES];
  if (name[0] == '\\' && name[1] == '\\' && name[2] == '?' && name[3] == '\\') {
    uint32_t verbatim = w32_verbatim_path(name + 4, out, full, clean, mask);
    if (verbatim != W32_VERBATIM_UNC)
      return verbatim;
    name = clean; /* \\?\UNC\server\share: the UNC name \\server\share */
  }
  if ((name[0] == '\\' || name[0] == '/') &&
      (name[1] == '\\' || name[1] == '/'))
  {
    if(name[2]=='?' || name[2]=='.') return 2;
    size_t n=strlen(name); if(n>=CIUKI_PATH_MAX || n>=FS_PATH_BYTES) return 206;
    memcpy(full,name,n+1); memcpy(out,name,n+1);
    for(size_t i=0;i<n;i++) if(out[i]=='\\') out[i]='/';
    return 0;
  }
  unsigned at = 0;
  for (const char *q = name; *q;) {
    if (*q == '/' || *q == '\\') {
      clean[at++] = '/';
      q++;
      continue;
    }
    const char *s = q;
    while (*q && *q != '/' && *q != '\\')
      q++;
    unsigned n = (unsigned)(q - s);
    while (n && s[n - 1] == ' ')
      n--;
    if (!(n == 1 && s[0] == '.') && !(n == 2 && s[0] == '.' && s[1] == '.'))
      while (n && s[n - 1] == '.')
        n--;
    if (!n)
      return 123;
    if (at + n >= sizeof(clean))
      return 206;
    memcpy(clean + at, s, n);
    at += n;
  }
  clean[at] = 0;
  unsigned drive = w32_cwd_drive(p);
  unsigned desired = drive;
  if (clean[0] && clean[1] == ':') {
    desired = (unsigned)(path_upper((uint8_t)clean[0]) - 'A');
    if (desired >= 26)
      return 15;
  }
  struct px_node *saved = desired == drive ? p->cwd
                          : p->w32         ? p->w32->drive_cwd[desired]
                                           : 0;
  memcpy(cwd, "/", 2);
  /* Absolute drive paths need no cwd reconstruction or volume admission.
   * Retain UNC-root handling for a process whose current directory is remote. */
  const char *tail=clean+(clean[0] && clean[1]==':' ? 2 : 0);
  struct w32_cwd_text *logical = saved && p->w32 ? p->w32->cwd_text[desired] : 0;
  if (logical && logical->node == saved && *tail != '/')
    memcpy(cwd, logical->text, strlen(logical->text) + 1); /* fx-w32files item 5 */
  else if (saved && (*tail!='/' || (saved->network && !(clean[0] && clean[1]==':')))) {
    vfs_lock(saved->space->vfs, 0);
    int e = px_getcwd_locked(saved, cwd);
    vfs_unlock(saved->space->vfs);
    if (e)
      return dos_error(e);
  }
  if(saved && saved->network && cwd[0]=='/' && cwd[1]=='/' && !(clean[0] && clean[1]==':')) {
    if(clean[0]=='/') {
      unsigned at=2; while(cwd[at] && cwd[at]!='/') at++; if(cwd[at]) at++;
      while(cwd[at] && cwd[at]!='/') at++; cwd[at]=0;
    }
    int count=ksnprintf(out,CIUKI_PATH_MAX,"%s/%s",cwd,clean);
    if(count<0 || (unsigned)count>=CIUKI_PATH_MAX || (unsigned)count>=FS_PATH_BYTES) return 206;
    for(unsigned i=0;i<=(unsigned)count;i++) full[i]=out[i]=='/' ? '\\' : out[i];
    return 0;
  }
  const char *relative = desired == 2                ? cwd
                         : !strncmp(cwd, "/mnt/", 5) ? cwd + 6
                                                     : "/";
  unsigned d = drive;
  int e = path_normalize(clean, drive, relative, &d, normal);
  if (e)
    return dos_error(px_error(e));
  unsigned n = (unsigned)strlen(normal);
  if (n + 2 >= FS_PATH_BYTES)
    return 206;
  full[0] = (char)('A' + d);
  full[1] = ':';
  for (unsigned i = 0; i <= n; i++)
    full[i + 2] = normal[i] == '/' ? '\\' : normal[i];
  if (d == 2) {
    if (n >= CIUKI_PATH_MAX)
      return 206;
    memcpy(out, normal, n + 1);
  } else {
    if (n + 6 >= CIUKI_PATH_MAX)
      return 206;
    memcpy(out, "/mnt/", 5);
    out[5] = (char)('A' + d);
    memcpy(out + 6, normal, n + 1);
  }
  return 0;
}
uint32_t w32_native_path(struct process *p, const char *name,
                         char out[CIUKI_PATH_MAX], char full[FS_PATH_BYTES]) {
  return w32_native_path_as(p, name, out, full, false);
}
static bool windows_fonts(const struct px_node *n) {
  return n && n->drive==2 && n->parent && path_equal(n->entry.name,"FONTS") &&
    px_windows_directory(n->parent);
}
static bool windows_root(const struct px_node *n) {
  return px_windows_directory(n);
}
static bool optical_path(struct vfs *v,const char *full) {
  if(!full[0])return false;
  unsigned drive=(unsigned)(full[0]-'A');
  if(drive>=26 || !v->ro_volumes[drive])return false;
  const char *name=v->ro_volumes[drive]->ops->name;
  return path_equal(name,"CDFS") || path_equal(name,"ISO9660");
}
/* fx-cxcderr: CDFS refuses mutation as access denied (NT CDFS/Wine).
 * FAT's write-protected media are a different condition. Keep the native
 * EROFS contract and distinguish them only at the Win32 boundary. */
static uint32_t file_node_error(int e, const struct px_node *n) {
  return e == -EROFS && n->volume && !n->ro &&
         (n->volume->ro_reasons & FAT_RO_WRITE_PROTECTED) ? 19 : dos_error(e);
}
/* fx-w32files item 2: a move before the start of a disk file is
 * ERROR_NEGATIVE_SEEK with the pointer unchanged (Microsoft Learn
 * SetFilePointer: "If a new file pointer is a negative value, the function
 * fails, the file pointer is not moved, and the code returned by
 * GetLastError is ERROR_NEGATIVE_SEEK"; Wine 10.0 kernelbase
 * SetFilePointerEx). file_seek_locked refuses it with EINVAL before it
 * moves anything; a bad method stays ERROR_INVALID_PARAMETER. */
static uint32_t seek_error(int e, const struct ciuki_w32_file_args *a, const struct px_node *n) {
  if (e == -EINVAL && a->flags <= 2 && (int32_t)a->high < 0 && (n->kind == PX_FILE || n->network))
    return 131;
  return file_node_error(e, n);
}
static bool write_protected_fat_path(struct vfs *v, const char *full) {
  unsigned drive = full[0] ? (unsigned)(full[0] - 'A') : 26;
  return drive < 26 && v->volumes[drive] && v->volumes[drive]->readonly &&
         (v->volumes[drive]->ro_reasons & FAT_RO_WRITE_PROTECTED);
}
static uint32_t file_path_error(int e, struct vfs *v, const char *full, const char *full2) {
  return e == -EROFS && (write_protected_fat_path(v, full) || write_protected_fat_path(v, full2))
             ? 19 : dos_error(e);
}
/* fx-w32files item 1: an EFS-encrypted file (not a folder, not a link) on
 * an NTFS volume, whose content is never opened (fx-ntfsbeta): an
 * attribute-only handle opens its entry (posixpath.c open_inner). */
static bool sealed_entry(const struct px_node *n) {
  return n && n->ro && n->kind == PX_FILE && (n->entry.provider_ext & FS_RO_EXT_ENCRYPTED) &&
         !(n->entry.provider_ext & FS_RO_EXT_REPARSE);
}
/* F5 W14: the builtin store C:\System\Win32 and the personality's system
 * fonts stay read-only to Win32 processes. K-Q4 (sec-k03): on a managed
 * system volume the common prefix policy (px_policy_check_locked) replaces
 * the former Win32-only ban on all of C:\System; an unmanaged (not yet
 * provisioned) volume keeps that ban until its policy is bound. */
static bool system_managed(const struct px_node *n) {
  return n && n->drive < 26 && n->space->vfs->policy[n->drive];
}
static bool system_node(const struct px_node *n) {
  if(n && n->network) return false;
  if(n && windows_fonts(n->parent) && w32_system_font_name(n->entry.name))return true;
  bool managed = system_managed(n);
  const struct px_node *child = 0;
  while (n && n->parent && n != n->parent) {
    if (px_system_directory(n))
      return !managed || (child && path_equal(child->entry.name, "Win32"));
    child = n;
    n = n->parent;
  }
  return false;
}
static bool lexical_prefix(const char *path, const char *prefix) {
  unsigned n = (unsigned)strlen(prefix);
  if (strlen(path) < n) return false;
  for (unsigned i = 0; i < n; i++)
    if (path_upper((uint8_t)path[i]) != (uint8_t)prefix[i]) return false;
  return !path[n] || path[n] == '/';
}
static bool protected_path(struct px_namespace *s, struct px_node *cwd,
                           const char *path, const struct security_subject *subject) {
  struct px_path r;
  /* sec-k03: classified through the caller's resolver; an object the caller
   * cannot reach is never read on its behalf (the open itself denies). */
  int e = px_resolve_as_locked(s, cwd, path, true, subject, &r);
  if (!e && system_node(r.node ? r.node : r.parent))
    return true;
  if(!e && !r.node && windows_fonts(r.parent) && w32_system_font_name(r.name))return true;
  bool managed = s->root && system_managed(s->root);
  if (!e && !r.node && managed && px_system_directory(r.parent) &&
      path_equal(r.name, "Win32"))
    return true;
  /* Guard missing children as well as aliases, including a missing System. */
  if (path[0] != '/')
    return false;
  if (lexical_prefix(path, "/CIUKIOS/SYSTEM/WIN32")) return true; /* fx-layout: the layout-1 backing */
  return managed ? lexical_prefix(path, "/SYSTEM/WIN32") : lexical_prefix(path, "/SYSTEM");
}
/* fx-ntfswrite round 4: ext holds an NTFS object's FS_RO_EXT_* bits, reported
 * as FILE_ATTRIBUTE_COMPRESSED, _SPARSE_FILE, _ENCRYPTED and (fx-ntfsbeta)
 * _REPARSE_POINT (Win32
 * GetFileAttributes, GetFileAttributesEx, FindFirstFile; Wine 10.0 ntdll
 * reports the FILE_BASIC_INFORMATION attributes as they are). NORMAL (128)
 * only when no other bit is set. */
static uint32_t provider_attributes(unsigned ext) {
  return (ext & FS_RO_EXT_COMPRESSED ? 0x800u : 0) | (ext & FS_RO_EXT_SPARSE ? 0x200u : 0) |
         (ext & FS_RO_EXT_ENCRYPTED ? 0x4000u : 0) | (ext & FS_RO_EXT_REPARSE ? 0x400u : 0);
}
static void file_info(struct ciuki_w32_file_info *f, const struct fat_entry *e,
                      uint64_t size, unsigned ext) {
  memset(f, 0, sizeof(*f));
  uint32_t attributes = e->attr | provider_attributes(ext);
  f->attributes = attributes ? attributes : 128;
  f->size_low = (uint32_t)size;
  f->size_high = (uint32_t)(size >> 32);
  f->create_date = e->times.create_date;
  f->create_time = e->times.create_time;
  f->access_date = e->times.access_date;
  f->write_date = e->times.write_date;
  f->write_time = e->times.write_time;
  f->create_tenths = e->times.create_tenths;
  memcpy(f->name, e->name, sizeof(e->name));
  memcpy(f->alias, e->alias, sizeof(e->alias));
}
struct find_state {
  /* fx-cfgloss round 2: FindFirstFile of a DOS device name returned its one
   * entry; FindNextFile answers ERROR_NO_MORE_FILES. */
  bool device;
  struct vfs_find search;
  /* fx-bigfolders: the directory walk position of the search's cursor, so a
   * FindNextFile does not walk the cluster chain from the directory's start
   * (vfs_find_next_at). */
  struct fat_dir_hint hint;
};
/* fx-fslife: slow-call thresholds miss archive loaders made of tiny reads
 * and seeks. Keep lossless interval totals per file object/PID, including
 * failed calls and EOF, and flush the remainder at close. A duplicate
 * handle shares the object; a different caller starts a separately tagged
 * interval. No allocation, no path lookup and no logging under VFS locks. */
extern void w32_load_observer(const char *) __attribute__((weak));
struct load_record {
  struct w32_file_profile value;
  uint32_t file,drive;
  uint64_t size,identity;
  char name[49];
};
static void load_take_locked(struct w32_object *o, struct load_record *out) {
  struct w32_file_profile *v=&o->u.file.profile;
  if (!v->reads && !v->seeks) return;
  out->value=*v; out->file=o->id;
  const struct px_node *n=o->u.file.description->node;
  out->drive=n->drive;out->identity=n->ro?n->ro_id+1:0;
  out->size=n->network ? n->network->info.size : n->ro ? n->ro_size : n->entry.size;
  unsigned i=0;
  for (;i<sizeof(out->name)-1 && n->entry.name[i];i++) {
    unsigned char c=(unsigned char)n->entry.name[i];
    out->name[i]=c>32 && c<127 ? (char)c : '_';
  }
  out->name[i]=0;
  *v=(struct w32_file_profile){.sequence=v->sequence+1,
    .pair_offset={v->pair_offset[0],v->pair_offset[1]},.pair_bytes={v->pair_bytes[0],v->pair_bytes[1]}};
}
/* fx-gtatexconv: one read's offset and size in the interval's pattern
 * (struct w32_file_profile). GTA III's streaming thread read gta3.img at
 * OVERLAPPED offsets for minutes on the T23 (upd14j, boot 197): about 880
 * reads and 210 MB per 4 s, more than the whole archive, and the totals
 * could not tell one file read again from a progressing scan. Constant
 * work and memory per read. */
static void load_pattern_locked(struct w32_file_profile *v, uint64_t offset, uint32_t bytes) {
  if (v->pair_offset[0]!=offset || v->pair_bytes[0]!=bytes) {
    uint64_t other=v->pair_offset[1]; uint32_t other_bytes=v->pair_bytes[1], other_reads=v->pair_reads[1];
    bool known=other==offset && other_bytes==bytes;
    v->pair_offset[1]=v->pair_offset[0]; v->pair_bytes[1]=v->pair_bytes[0]; v->pair_reads[1]=v->pair_reads[0];
    v->pair_offset[0]=offset; v->pair_bytes[0]=bytes; v->pair_reads[0]=known ? other_reads : 0;
  }
  v->pair_reads[0]++;
}
/* One ReadFile or SetFilePointer in the object's interval totals; the VFS
 * namespace is held. PREVIOUS and RECORD are published after the unlock. */
static void load_account_locked(struct process *p, struct w32_object *o, const struct ciuki_w32_file_args *a,
    uint32_t error, uint32_t load_start, uint64_t load_position, uint32_t load_kernel, uint32_t load_blocked,
    uint64_t *seek_distance, struct load_record *previous, struct load_record *record) {
  struct file_description *d=o->u.file.description;
  uint32_t end=fs_now_ms(), ms=end-load_start;
  struct w32_file_profile *v=&o->u.file.profile;
  if (v->pid && v->pid!=p->pid) load_take_locked(o,previous);
  if (!v->reads && !v->seeks) { v->pid=p->pid; v->first_ms=load_start; }
  v->last_ms=end; v->wall_ms+=ms;
#ifndef FS_HOST
  if (g_current) {
    v->kernel_ms+=(uint32_t)g_current->kernel_ticks-load_kernel;
    v->blocked_ms+=(uint32_t)g_current->blocked_ticks-load_blocked;
  }
#else
  (void)load_kernel; (void)load_blocked;
#endif
  if (ms>v->max_ms) v->max_ms=ms;
  if (error) v->errors++;
  if (a->action==W32_F_READ) {
    v->reads++; v->requested+=a->bytes; v->bytes+=a->result;
    load_pattern_locked(v,a->flags&0x10000u ? (uint64_t)a->high<<32|a->low : load_position,a->bytes);
    const struct vfs_request *request=fs_request_current();
    const struct fs_read_evidence *r=request ? request->read_evidence : 0;
    if (r) { v->hits+=r->hits; v->chain_steps+=r->chain_steps; v->fat_reads+=r->fat_reads; }
    if (request && request->wait && request->wait->valid) v->wait_us+=request->wait->elapsed_us;
  } else {
    v->seeks++;
    if (!error) {
      uint64_t distance=d->position>load_position ? d->position-load_position : load_position-d->position;
      v->seek_bytes+=distance;
      *seek_distance=distance;
    }
  }
  if (d->position>v->high_position) v->high_position=d->position;
  if (end-v->first_ms>=4000) load_take_locked(o,record);
}
static void load_line(const char *line) {
  if (w32_load_observer) w32_load_observer(line);
#ifndef FS_HOST
  else klog_periodic("%s",line);
#endif
}
static void load_publish(const struct load_record *r, const char *why) {
  const struct w32_file_profile *v=&r->value;
  if (!v->reads && !v->seeks) return;
  char line[240];
  ksnprintf(line,sizeof(line),"[win32] file-load pid=%u file=%u seq=%u at=%s name=%s size=%llu start_ms=%u end_ms=%u",
    v->pid,r->file,v->sequence,why,r->name,(unsigned long long)r->size,v->first_ms,v->last_ms);
  load_line(line);
  ksnprintf(line,sizeof(line),"[win32] file-load-io pid=%u file=%u seq=%u reads=%u seeks=%u bytes=%llu requested=%llu errors=%u",
    v->pid,r->file,v->sequence,v->reads,v->seeks,(unsigned long long)v->bytes,(unsigned long long)v->requested,
    v->errors);
  load_line(line);
  ksnprintf(line,sizeof(line),"[win32] file-load-position pid=%u file=%u seq=%u seek_bytes=%llu high=%llu drive=%u file_id=%llu",
    v->pid,r->file,v->sequence,(unsigned long long)v->seek_bytes,(unsigned long long)v->high_position,r->drive,(unsigned long long)r->identity);
  load_line(line);
  ksnprintf(line,sizeof(line),"[win32] file-load-work pid=%u file=%u seq=%u ms=%u max_ms=%u kernel_ms=%u blocked_ms=%u",
    v->pid,r->file,v->sequence,v->wall_ms,v->max_ms,v->kernel_ms,v->blocked_ms);
  load_line(line);
  ksnprintf(line,sizeof(line),"[win32] file-load-cache pid=%u file=%u seq=%u cache_hits=%llu chain_steps=%llu fat_reads=%llu wait_us=%llu",
    v->pid,r->file,v->sequence,(unsigned long long)v->hits,
    (unsigned long long)v->chain_steps,(unsigned long long)v->fat_reads,(unsigned long long)v->wait_us);
  load_line(line);
  /* fx-gtatexconv: where the reads landed, for an interval with reads:
   * the last two distinct (offset, size) pairs and their reads in the
   * interval. One block read again: last_reads near reads; two blocks in
   * turn: last_reads + prev_reads near reads; a scan: last_reads 1. */
  if (!v->reads) return;
  ksnprintf(line,sizeof(line),"[win32] file-load-pattern pid=%u file=%u seq=%u last=%llu last_bytes=%u last_reads=%u prev=%llu prev_bytes=%u prev_reads=%u",
    v->pid,r->file,v->sequence,(unsigned long long)v->pair_offset[0],v->pair_bytes[0],v->pair_reads[0],
    (unsigned long long)v->pair_offset[1],v->pair_bytes[1],v->pair_reads[1]);
  load_line(line);
}
void w32_find_destroy(struct w32_object *o) {
  w32_free(o->u.section, sizeof(struct find_state));
}
/* sec-k03: the find table is attributed to the calling process's retained
 * subject, borrowed for this one synchronous call (the process outlives it). */
static struct vfs_table *temporary_table(struct vfs *v, struct process *p) {
  /* Only Find uses this table. It has no handles, relative cwd or retained
   * subject. Lend it exclusively, including across provider sleeps. */
  struct vfs_table *table = 0;
  if (p->w32 && p->w32->owner == p)
    table = __atomic_exchange_n(&p->w32->find_table, 0, __ATOMIC_ACQUIRE);
  if (!table) table = w32_alloc(sizeof(*table));
  if (table) {
    table->vfs = v;
    const struct security_subject *subject = px_process_subject(p);
    table->subject = subject == PX_KERNEL ? 0 : (struct security_subject *)subject;
    table->drive = 2;
    for (unsigned i = 0; i < 26; i++)
      memcpy(table->cwd[i], "/", 2);
  }
  return table;
}
/* fx-gap61 w32r3: the watch signals the handle's object from the mutating
 * task (under the VFS identity lock; nothing here blocks). */
extern void w32_changed_wake(void) __attribute__((weak));
static void change_signal(void *context) {
  struct w32_object *o = context;
  o->signalled = true;
  if (w32_changed_wake) w32_changed_wake();
}
void w32_change_destroy(struct w32_object *o) {
  if (o->u.change.watch) vfs_watch_remove(o->u.change.vfs, o->u.change.watch);
  o->u.change.watch = 0;
}
void w32_file_handle_close(struct process *p,struct w32_object *o) {
  struct file_description *d=o->u.file.description;
  if (!d || !d->node) return;
  struct vfs *v=d->node->space->vfs;
  struct load_record record={0};
  vfs_lock(v,0);
  load_take_locked(o,&record);
  for (unsigned i=0;i<v->range_lock_limit;i++) {
    struct vfs_range_lock *l=&v->range_locks[i];
    if (l->description==&d->lock_description && l->owner_type==VFS_OWNER_WIN32 && l->owner==p->pid)
      memset(l,0,sizeof(*l));
  }
  if (d->delete_on_close && !d->node->network && !system_node(d->node)) d->node->delete_pending=true;
  fs_event_wake(&v->volume_changed);
  vfs_unlock(v);
  load_publish(&record,"close");
}
/* fx-ntfswrite round 4: DeviceIoControl(FSCTL_GET_COMPRESSION /
 * FSCTL_SET_COMPRESSION) on a file handle, as Windows XP NTFS answers them
 * ([MS-FSA] v20250909 2.1.5.10.9 and 2.1.5.10.30; Wine 10.0 kernelbase
 * DeviceIoControl -> NtFsControlFile, ntdll error.h STATUS_INVALID_DEVICE_
 * REQUEST -> ERROR_INVALID_FUNCTION). SET runs the call-98 compression steps
 * (CIUKI_FILE_INFO_COMPRESSION_STEP) to the end, taking the namespace lock
 * for one step at a time; a thread being terminated stops between steps
 * with a consistent file (ERROR_OPERATION_ABORTED). */
static uint32_t w32_fsctl_error(int e) {
  return e == -EOPNOTSUPP ? 1 : e == -EROFS ? 19 : e == -ENOSPC ? 112 : e == -EACCES || e == -EPERM ? 5 : dos_error(e);
}
static uint32_t w32_fsctl(struct px_namespace *s, struct w32_object *o, struct ciuki_w32_file_args *a) {
  struct file_description *d = o->u.file.description;
  struct px_node *n = d->node;
  bool compression = n->ro && n->ro->ops && n->ro->ops->write && n->ro->ops->write->set_compression;
  if (a->flags == W32_FSCTL_GET_COMPRESSION) {
    if (!compression)
      return 1;
    vfs_lock(s->vfs, vfs_drive_mask(n->drive));
    struct fs_ro_node fresh;
    int e = px_ro_check_locked(n);
    if (!e)
      e = px_error(VFS_IO(s->vfs, fs_ro_refresh(n->ro, n->ro_id, &fresh)));
    vfs_unlock(s->vfs);
    if (e)
      return w32_fsctl_error(e);
    a->result = fresh.ext & FS_RO_EXT_COMPRESSED ? W32_COMPRESSION_FORMAT_LZNT1 : W32_COMPRESSION_FORMAT_NONE;
    return 0;
  }
  if (a->flags != W32_FSCTL_SET_COMPRESSION || !compression)
    return 1;
  if (a->low > W32_COMPRESSION_FORMAT_LZNT1)
    return 87;
  /* The code's required access: FILE_READ_DATA | FILE_WRITE_DATA. A folder
   * handle needs FILE_READ_DATA (FILE_LIST_DIRECTORY) and the rights of
   * call 98's path form (the writable volume, checked per step), as when
   * W32_F_OPEN refused write access on a directory (before fx-w32files). */
  bool folder = n->kind == PX_DIRECTORY;
  uint32_t need = folder ? W32_FILE_READ_DATA : W32_FILE_READ_DATA | W32_FILE_WRITE_DATA;
  if ((o->u.file.access & need) != need || system_node(n))
    return 5;
  struct ciuki_compression_step step = {.version = CIUKI_FILE_INFO_VERSION, .size = sizeof(step),
                                        .operation = CIUKI_FILE_INFO_COMPRESSION_STEP,
                                        .flags = a->low ? CIUKI_COMPRESSION_STEP_COMPRESS : 0,
                                        .units = CIUKI_COMPRESSION_STEP_UNITS};
  for (;;) {
    if (w32_comm_cancelled())
      return 995;
    vfs_lock(s->vfs, vfs_drive_mask(n->drive));
    int e = folder ? 0 : file_description_authorize_locked(d, POLICY_WRITE); /* sec-k03 */
    if (!e)
      e = px_compression_step_node_locked(n, &step);
    vfs_unlock(s->vfs);
    if (e)
      return w32_fsctl_error(e);
    if (step.state & CIUKI_COMPRESSION_STEP_DONE)
      return 0;
  }
}
/* fx-ntfswrite round 4: GetCompressedFileSize. A compressed or sparse NTFS
 * file reports what it holds on disk, any other object its size (Microsoft
 * GetCompressedFileSizeW: "the actual file size for noncompressed files"). */
static int compressed_size_locked(struct px_node *n, uint64_t *out) {
  *out = n->network ? n->network->info.size : n->ro ? n->ro_size : n->entry.size;
  if (!n->ro)
    return 0;
  struct fs_ro_node fresh;
  int e = px_error(VFS_IO(n->space->vfs, fs_ro_refresh(n->ro, n->ro_id, &fresh)));
  if (!e && (fresh.ext & FS_RO_EXT_ALLOCATED) && (fresh.ext & (FS_RO_EXT_COMPRESSED | FS_RO_EXT_SPARSE)))
    *out = fresh.allocated;
  else if (!e)
    *out = fresh.size;
  return e;
}
/* fx-scinst: a permanent record of every failing Win32 file or directory
 * call (the trial machine's StarCraft log ended in an installer message box
 * with "Error 2" and no record of the call): the Win32 API the action serves,
 * its error and its path (the normalized drive path KERNEL32 passed) or, for
 * a call on a handle, the path of the handle's file (fx-scrun; handle= when
 * the handle names no file). Two outcomes are not failures: CreateFile's
 * ERROR_ALREADY_EXISTS (183) of OPEN_ALWAYS/CREATE_ALWAYS, and FindNextFile's
 * ERROR_NO_MORE_FILES (18).
 * fx-scrun: no distinct failure is dropped (the fx-scinst rate limit of 8
 * records per 2 s dropped StarCraft's decisive ones behind six GetFileType
 * probes). A failure identical to one of the task's last W32_FAIL_SLOTS
 * distinct failures (same API, action, error and path, or handle) within
 * W32_FAIL_WINDOW_MS of that one's record is folded into a count; the next
 * record of the same failure carries it as repeated=N, and a count still
 * open when its slot is reused, when its window has passed at the task's
 * next failure, or when the thread dies (w32_fail_flush) is published as
 * "[win32] file-fail-repeat ... id= repeated=N" (id= matches its record).
 * Published after the namespace lock is released; host fixtures receive the
 * lines through w32_fail_observer. */
#define W32_FAIL_WINDOW_MS 2000u
extern void w32_fail_observer(const char *line) __attribute__((weak));
static const char *w32_fail_api_of(uint32_t action, bool path, uint32_t flags) {
  switch (action) {
  case W32_F_OPEN: return "CreateFile";
  case W32_F_READ: return "ReadFile";
  case W32_F_WRITE: return "WriteFile";
  case W32_F_SEEK: return "SetFilePointer";
  case W32_F_TRUNCATE: return "SetEndOfFile";
  case W32_F_FLUSH: return "FlushFileBuffers";
  case W32_F_STAT:
    if (path) return "GetFileAttributes";
    /* fx-scrun: the handle query KERNEL32 or NTDLL asked (W32_STAT_*). */
    switch (flags) {
    case W32_STAT_SIZE: return "GetFileSize";
    case W32_STAT_TYPE: return "GetFileType";
    case W32_STAT_DEVICE: return "DeviceIoControl";
    case W32_STAT_FINAL_PATH: return "GetFinalPathNameByHandle";
    case W32_STAT_COPY: return "CopyFile";
    case W32_STAT_NATIVE: return "NtQueryInformationFile";
    case W32_STAT_TIME: return "GetFileTime";
    default: return "GetFileInformationByHandle";
    }
  case W32_F_ATTR: return "SetFileAttributes";
  case W32_F_TIMES: return "SetFileTime";
  case W32_F_DELETE: return "DeleteFile";
  case W32_F_MOVE: return "MoveFile";
  case W32_F_MKDIR: return "CreateDirectory";
  case W32_F_RMDIR: return "RemoveDirectory";
  case W32_F_CHDIR: return "SetCurrentDirectory";
  case W32_F_CWD: return "GetCurrentDirectory";
  case W32_F_FULLPATH: return "GetFullPathName";
  case W32_F_FIRST: return "FindFirstFile";
  case W32_F_NEXT: return "FindNextFile";
  case W32_F_DISK: return "GetVolumeInformation";
  case W32_F_LOCK: return "LockFile";
  case W32_F_UNLOCK: return "UnlockFile";
  case W32_F_COMM: return "CommControl";
  case W32_F_WATCH: return "FindFirstChangeNotification";
  case W32_F_WATCH_NEXT: return "FindNextChangeNotification";
  case W32_F_FSCTL: return "DeviceIoControl";
  case W32_F_COMPRESSED_SIZE: return "GetCompressedFileSize";
  default: return "File";
  }
}
static const char *w32_fail_api(const struct ciuki_w32_file_args *a) {
  return w32_fail_api_of(a->action, a->path != 0, a->flags);
}
/* A path as a quoted field: '"' and control bytes become '?'; a path longer
 * than `cap` keeps its last bytes (the file name) after "...". */
static unsigned w32_fail_quote(char *out, unsigned cap, const char *path) {
  unsigned n = (unsigned)strlen(path), at = 0;
  const char *from = path;
  if (n >= cap) { memcpy(out, "...", 3); at = 3; from = path + n - (cap - 4); }
  for (; *from && at + 1 < cap; from++)
    out[at++] = (*from == '"' || (unsigned char)*from < 32) ? '?' : *from;
  out[at] = 0;
  return at;
}
/* fx-scrun: the drive path of the file an open handle names ("" for a
 * handle that is no file: NULL, console, pipe, event), its tail when longer
 * than `cap`: the names up to the volume root, as GetFullPathName's long
 * form builds them. */
static void w32_fail_handle_path(struct proc_thread *t, uint32_t handle, char *out, unsigned cap) {
  out[0] = 0;
  if (!handle || handle == UINT32_MAX || cap < 8) return;
  struct w32_object *o = w32_lookup(t, handle, W32_OBJ_FILE);
  if (!o) return;
  w32_retain(o);
  struct file_description *d = o->u.file.description;
  struct px_node *node = d ? d->node : 0;
  if (node && node->space && !node->network) {
    struct vfs *v = node->space->vfs;
    vfs_lock(v, 0);
    unsigned used = cap - 1;
    out[used] = 0;
    bool cut = false;
    unsigned drive = node->drive;
    while (node && node->parent && node != node->parent && !node->mountpoint) {
      unsigned n = (unsigned)strlen(node->entry.name);
      if (n + 1 + 2 > used) { cut = true; break; }
      used -= n;
      memcpy(out + used, node->entry.name, n);
      out[--used] = '\\';
      node = node->parent;
    }
    if (used == cap - 1) out[--used] = '\\';
    if (!cut && drive < 26 && used >= 2) {
      out[--used] = ':';
      out[--used] = (char)('A' + drive);
    } else if (used >= 3) {
      used -= 3;
      memcpy(out + used, "...", 3);
    }
    memmove(out, out + used, cap - used);
    vfs_unlock(v);
  }
  w32_release(o);
}
static uint32_t w32_fail_hash(uint32_t h, const void *data, unsigned n) {
  const uint8_t *b = data;
  for (unsigned i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
  return h;
}
static void w32_fail_emit(const char *line) {
  if (w32_fail_observer) w32_fail_observer(line);
#ifndef FS_HOST
  else klog_periodic("%s", line);
#endif
}
/* A folded count still open in slot i (no record will carry it). */
static void w32_fail_emit_repeats(struct task *k, unsigned i) {
  uint32_t what = k->w32_fail_what[i];
  char line[160];
  ksnprintf(line, sizeof(line), "[win32] file-fail-repeat pid=%u tid=%u api=%s action=%u error=%u id=%08x repeated=%u",
            k->w32_fail_pid, k->w32_fail_tid, w32_fail_api_of(what & 0xffu, (what >> 31) & 1u, (what >> 8) & 0xffu),
            what & 0xffu, (what >> 16) & 0x7fffu, k->w32_fail_key[i], k->w32_fail_repeats[i]);
  k->w32_fail_repeats[i] = 0;
  w32_fail_emit(line);
}
/* fx-scrun: the open counts of a Win32 thread's task when the thread dies
 * (objects.c w32_thread_died), before its process's exit record. */
void w32_fail_flush(struct task *k) {
  if (!k) return;
  for (unsigned i = 0; i < W32_FAIL_SLOTS; i++)
    if (k->w32_fail_repeats[i]) w32_fail_emit_repeats(k, i);
}
static void w32_fail_publish(struct proc_thread *t, const struct ciuki_w32_file_args *a,
                             const char *full, const char *full2) {
  if (!a->error || (a->action == W32_F_OPEN && a->error == 183) || (a->action == W32_F_NEXT && a->error == 18))
    return;
  char line[256], name[112], to[72], held[200], suffix[128];
  const char *where = full && full[0] ? full : 0;
  if (!where && a->handle) {
    w32_fail_handle_path(t, a->handle, held, sizeof(held));
    if (held[0]) where = held;
  }
  /* The failure's identity: API, action, error, path (or handle), target. */
  uint32_t flags = a->action == W32_F_STAT && !a->path ? a->flags & 0xffu : 0;
  uint32_t key = w32_fail_hash(2166136261u, &a->action, sizeof(a->action));
  key = w32_fail_hash(key, &a->error, sizeof(a->error));
  key = w32_fail_hash(key, &flags, sizeof(flags));
  if (where) key = w32_fail_hash(key, where, (unsigned)strlen(where));
  else key = w32_fail_hash(key, &a->handle, sizeof(a->handle));
  if (full2 && full2[0] && a->action == W32_F_MOVE) key = w32_fail_hash(key, full2, (unsigned)strlen(full2));
  if (!key) key = 1;
  struct task *k = g_current;
  uint32_t repeated = 0;
  if (k) {
    uint32_t now = fs_now_ms();
    if (k->w32_fail_pid != t->process->pid || k->w32_fail_tid != t->tid) {
      /* A task's records belong to one thread; a new owner starts empty. */
      for (unsigned i = 0; i < W32_FAIL_SLOTS; i++) k->w32_fail_key[i] = k->w32_fail_repeats[i] = 0;
      k->w32_fail_pid = t->process->pid; k->w32_fail_tid = t->tid;
    }
    unsigned slot = W32_FAIL_SLOTS;
    for (unsigned i = 0; i < W32_FAIL_SLOTS; i++) {
      if (k->w32_fail_key[i] == key) slot = i;
      else if (k->w32_fail_repeats[i] && now - k->w32_fail_ms[i] >= W32_FAIL_WINDOW_MS)
        w32_fail_emit_repeats(k, i);
    }
    if (slot < W32_FAIL_SLOTS && now - k->w32_fail_ms[slot] < W32_FAIL_WINDOW_MS) {
      if (k->w32_fail_repeats[slot] < UINT32_MAX) k->w32_fail_repeats[slot]++;
      return;
    }
    if (slot < W32_FAIL_SLOTS) {
      repeated = k->w32_fail_repeats[slot];
    } else {
      slot = k->w32_fail_next++ % W32_FAIL_SLOTS;
      if (k->w32_fail_repeats[slot]) w32_fail_emit_repeats(k, slot);
      k->w32_fail_key[slot] = key;
      k->w32_fail_what[slot] = (a->action & 0xffu) | flags << 8 | (a->error & 0x7fffu) << 16 | (a->path ? 1u << 31 : 0);
    }
    k->w32_fail_repeats[slot] = 0;
    k->w32_fail_ms[slot] = now;
  }
  int at = ksnprintf(line, sizeof(line), "[win32] file-fail pid=%u tid=%u api=%s action=%u error=%u",
                     t->process->pid, t->tid, w32_fail_api(a), a->action, a->error);
  if (at < 0 || (unsigned)at >= sizeof(line)) return;
  /* fx-cxdesk: reserve every required field before budgeting either quoted path. Independent
   * path caps could consume the destination tail, id and the already-cleared folded count. */
  unsigned end = 0;
  suffix[0] = 0;
  if (a->handle && !(full && full[0]))
    end += ksnprintf(suffix + end, sizeof(suffix) - end, " handle=%x", a->handle);
  if (a->action == W32_F_OPEN)
    end += ksnprintf(suffix + end, sizeof(suffix) - end, " access=%x disposition=%u flags=%x share=%x",
                    a->access, a->disposition, a->flags, a->share);
  end += ksnprintf(suffix + end, sizeof(suffix) - end, " id=%08x", key);
  if (repeated)
    end += ksnprintf(suffix + end, sizeof(suffix) - end, " repeated=%u", repeated);
  bool target = full2 && full2[0] && a->action == W32_F_MOVE;
  /* For the fixed API names and uint32_t fields above, suffix fits in 128 bytes and leaves
   * at least four bytes per path (ellipsis plus NUL), even with maximal IDs and counts. */
  unsigned budget = sizeof(line) - (unsigned)at - end - 1 - (where ? 8u : 0u) - (target ? 6u : 0u);
  unsigned path_cap = where && target ? budget / 2 + 1 : budget + 1;
  unsigned to_cap = where && target ? budget - budget / 2 + 1 : budget + 1;
  if (path_cap > sizeof(name)) path_cap = sizeof(name);
  if (to_cap > sizeof(to)) to_cap = sizeof(to);
  if (where) {
    w32_fail_quote(name, path_cap, where);
    at += ksnprintf(line + at, sizeof(line) - (unsigned)at, " path=\"%s\"", name);
  }
  if (target) {
    w32_fail_quote(to, to_cap, full2);
    at += ksnprintf(line + at, sizeof(line) - (unsigned)at, " to=\"%s\"", to);
  }
  memcpy(line + at, suffix, end + 1);
  w32_fail_emit(line);
}
/* fx-gtatexconv round 2 (lead decision 4): a record of each file a program
 * creates or truncates in its own folder (the folder of its executable and
 * the folders below it), the installation data a first run writes, so a
 * trial log shows whether such a file was created (GTA III's first-run
 * texture conversion creates MODELS\TXD.IMG with the C runtime's
 * fopen("wb"), CREATE_ALWAYS; the file-fail records name only failures):
 *   [win32] file-create pid= tid= handle= disposition= existed= creates= path="..."
 * handle= is the new handle (as the file-fail records name one); disposition= the
 * CreateFile disposition (1 CREATE_NEW, 2 CREATE_ALWAYS, 4 OPEN_ALWAYS of a
 * missing file, 5 TRUNCATE_EXISTING); existed=1 when an existing file was
 * truncated. Privacy as the file-fail records: the normalized drive path,
 * quoted by w32_fail_quote, and only inside the program's own folder (never
 * a user's documents, a drive root or another program's files). Bounded per
 * process: the first create of each of W32_CREATE_SLOTS distinct paths, the
 * same path again at 2, 4, 8, ... creates, then one file-create-limit record
 * at the first distinct path past the slots; nothing after it. */
static bool image_folder_holds(const char *image, const char *path) {
  const char *slash = 0;
  for (const char *q = image; *q; q++)
    if (*q == '/') slash = q;
  if (!slash) return false;
  unsigned n = (unsigned)(slash - image) + 1;   /* the folder with its '/' */
  if (n == 1 || (n == 7 && !strncmp(image, "/mnt/", 5))) return false;   /* a drive root */
  for (unsigned i = 0; i < n; i++)
    if (!path[i] || path_upper((uint8_t)path[i]) != path_upper((uint8_t)image[i])) return false;
  return path[n] != 0;
}
struct w32_create_note { uint32_t handle; bool valid, existed; };
static void w32_create_publish(struct proc_thread *t, const struct ciuki_w32_file_args *a, const char *full,
                               const char *path, const struct w32_create_note *note) {
  struct w32_process *w = t->process->w32;
  if (!note->valid || !w || !full[0] || !image_folder_holds(w->native_image, path)) return;
  /* One key per name whatever its case (FAT and NTFS names are not case-sensitive). */
  uint32_t key = 2166136261u;
  for (const char *q = full; *q; q++) key = (key ^ (uint8_t)path_upper((uint8_t)*q)) * 16777619u;
  if (!key) key = 1;
  /* The bookkeeping is per process; its threads may create files at once. */
  bool limit = false;
  uint32_t creates = 0;
  uint32_t flags = irq_save();
  unsigned slot = W32_CREATE_SLOTS;
  for (unsigned i = 0; i < w->create_paths && i < W32_CREATE_SLOTS; i++)
    if (w->create_keys[i] == key) slot = i;
  if (slot == W32_CREATE_SLOTS && w->create_paths >= W32_CREATE_SLOTS) {
    limit = !w->create_limited;
    w->create_limited = true;
  } else {
    if (slot == W32_CREATE_SLOTS) {
      slot = w->create_paths++;
      w->create_keys[slot] = key;
      w->create_counts[slot] = 0;
    }
    if (w->create_counts[slot] != UINT32_MAX) creates = ++w->create_counts[slot];   /* saturates */
  }
  irq_restore(flags);
  /* The fixed text and the six numbers take at most 117 bytes with the
   * closing quote and NUL (disposition is one digit after a successful
   * open, the handle at most 8 hexadecimal digits), so a quoted path of up
   * to 135 bytes keeps the line within 252 bytes of the 256-byte klog line;
   * a longer path keeps its tail (the file name). */
  char line[256], name[136];
  if (limit) {
    ksnprintf(line, sizeof(line), "[win32] file-create-limit pid=%u tid=%u paths=%u", t->process->pid, t->tid,
              (unsigned)W32_CREATE_SLOTS);
    w32_fail_emit(line);
    return;
  }
  if (!creates || (creates & (creates - 1))) return;   /* recorded at 1, 2, 4, 8, ... */
  w32_fail_quote(name, sizeof(name), full);
  int at = ksnprintf(line, sizeof(line),
                     "[win32] file-create pid=%u tid=%u handle=%x disposition=%u existed=%u creates=%u path=\"%s\"",
                     t->process->pid, t->tid, note->handle, a->disposition, note->existed ? 1u : 0u, creates, name);
  if (at < 0 || (unsigned)at >= sizeof(line)) return;
  w32_fail_emit(line);
}
/* fx-q3load: SetFilePointer, and a ReadFile of at most W32_CACHED_READ bytes
 * at the file pointer, on a FAT file. Quake III's pk3 directory scan is one
 * such pair per archive entry (unzip.c through MSVCRT: fseek, then a
 * 512-byte _read), 3,300 pairs a second on the trial machine, every byte
 * already in the cache. The complete relay below takes the namespace three
 * times for the seek and four for the read (the relay turn, the operation,
 * the reader's unlocked phase, the interval totals), with a reservation
 * request, a reader record and a nested request scope each time: about 95 us
 * per call there. Windows 98 serves both from the file's open instance and
 * VCACHE with no disk request (Resource Kit ch. 10, "Technical Notes on Disk
 * Device Support", and ch. 28, "Installable File Systems").
 * Here the call holds the namespace once. Synchronous calls on duplicated
 * handles stay serialized: that hold spans the whole operation, and a relay
 * turn in flight (win32_relay_active) sends the call to the complete path.
 * So does everything file_read_cached_locked refuses; nothing is consumed
 * then. The limit is one bounded stack relay: a larger read
 * would need several pieces, each with its own identity check, stream
 * training and sector copies, and costs no less than the complete path.
 * Returns true when the call is complete. */
#define W32_CACHED_READ KHEAP_MAX_REQUEST
#ifdef FS_HOST
bool w32_cached_handle_off; /* host replays: the complete path only (tests/host/fs/q3load_paths.c) */
#endif
static __attribute__((noinline)) bool cached_handle_call(struct proc_thread *t, struct ciuki_w32_file_args *a, struct w32_object *o,
                               struct cost_probe *cost, uint32_t *error, uint64_t *seek_distance) {
  struct process *p = t->process;
  struct file_description *d = o->u.file.description;
  struct vfs *v = d->node->space->vfs;
  bool read = a->action == W32_F_READ;
  uint32_t load_start = fs_now_ms(), load_kernel = 0, load_blocked = 0;
#ifndef FS_HOST
  if (g_current) { load_kernel = (uint32_t)g_current->kernel_ticks; load_blocked = (uint32_t)g_current->blocked_ticks; }
#endif
  struct ua_pin pin;
  uint8_t buffer[W32_CACHED_READ];
  /* fx-tdfxfin Part 14 (review r2 finding 1): this path copies to the
   * caller under the namespace lock; a buffer in a display add-in's trapped
   * window (the grLfbLock pointer, ciuki/uaddr.h ua_trap_set) takes the
   * complete path, which copies it with the lock released. */
  if (read && ua_trap_overlap(p->memory, a->buffer, a->bytes)) return false;
  if (read) {
    cost_switch(cost, COST_PIN);
    int pinned = ua_pin(p->memory, &pin, a->buffer, a->bytes, true);
    cost_switch(cost, COST_OTHER);
    if (pinned) return false; /* the complete path reports it */
  }
  struct load_record previous, record;
  /* load_take_locked supplies the whole record when it has a sample. */
  previous.value.reads = previous.value.seeks = record.value.reads = record.value.seeks = 0;
  bool served = false;
  cost_switch(cost, COST_ADMIT);
  vfs_lock(v, 0);
  cost_switch(cost, COST_OTHER);
  if (!d->win32_relay_active) {
    uint64_t load_position = d->position;
    int e = 0;
    if (!read) {
      int64_t pos = 0;
      e = file_seek_locked(d, (int64_t)(((uint64_t)a->high << 32) | a->low), a->flags, &pos);
      if (!e) { a->low = (uint32_t)pos; a->high = (uint32_t)((uint64_t)pos >> 32); }
      served = true;
    } else {
      size_t copied = 0;
      served = file_read_cached_locked(d, buffer, a->bytes, &copied);
      if (served) {
        cost_switch(cost, COST_COPY);
        if (copied && copy_to_user(a->buffer, buffer, (uint32_t)copied)) e = -EFAULT;
        cost_switch(cost, COST_OTHER);
        a->result = (uint32_t)copied; /* short at the end of the file */
      }
    }
    if (served) {
      *error = read ? file_node_error(e, d->node) : seek_error(e, a, d->node);
      load_account_locked(p, o, a, *error, load_start, load_position, load_kernel, load_blocked,
                          seek_distance, &previous, &record);
    }
  }
  vfs_unlock(v);
  if (read) {
    cost_switch(cost, COST_PIN);
    ua_unpin(p->memory, &pin);
    cost_switch(cost, COST_OTHER);
  }
  load_publish(&previous, "caller");
  load_publish(&record, "window");
  return served;
}
/* fx-cfgloss round 2: whether a DOS device exists here. NUL always does;
 * a COM or LPT port only when the machine has it (/dev/comN, /dev/lptN);
 * the console names are KERNEL32's, never a file. */
static bool device_present(struct process *p, const struct ciuki_dos_device *dev, const char *native) {
  if (dev->kind == CIUKI_DOSDEV_NUL || dev->kind >= CIUKI_DOSDEV_CON)
    return true;
  struct px_node *cwd = p->cwd;
  struct px_namespace *s = cwd->space;
  vfs_lock(s->vfs, 0);
  struct px_path r;
  bool present = !px_resolve_as_locked(s, cwd, native, false, px_process_subject(p), &r) && r.node &&
                 (r.node->kind == PX_COM || r.node->kind == PX_LPT);
  vfs_unlock(s->vfs);
  return present;
}
/* fx-cfgloss round 2: the path calls other than CreateFile and
 * GetFullPathName on a DOS device name, as Wine 10.0 dlls/kernelbase/
 * file.c runs them over its \??\ device objects (\Device\Null is the Unix
 * /dev/null, server/directory.c). Nothing reaches a volume: no API creates,
 * renames, changes or deletes a file named after a device. A port the
 * machine lacks is ERROR_FILE_NOT_FOUND (\??\COMn does not exist). dev2 is
 * MoveFile's destination; full holds "\\.\" and the name. */
static uint32_t device_name_call(struct proc_thread *t, struct ciuki_w32_file_args *a,
                                 const struct ciuki_dos_device *dev, const struct ciuki_dos_device *dev2,
                                 const char *full, const char *path, const char *path2) {
  struct process *p = t->process;
  bool present = dev->kind && device_present(p, dev, path);
  switch (a->action) {
  case W32_F_STAT:
  case W32_F_FIRST: {
    /* GetFileAttributes(Ex) answers FILE_ATTRIBUTE_ARCHIVE for any device
     * name ("NtQueryAttributesFile fails on devices, but GetFileAttributesW
     * succeeds"); FindFirstFile returns one entry, the name as written,
     * ARCHIVE, size 0 (FindFirstFileExW), then ERROR_NO_MORE_FILES. */
    struct ciuki_w32_file_info info;
    memset(&info, 0, sizeof(info));
    info.attributes = 0x20;
    memcpy(info.name, full + 4, dev->length);
    if (a->bytes != sizeof(info) || copy_to_user(a->buffer, &info, sizeof(info)))
      return 998;
    if (a->action == W32_F_STAT)
      return 0;
    struct w32_object *o = w32_object_new(W32_OBJ_FIND);
    struct find_state *state = o ? w32_alloc(sizeof(*state)) : 0;
    if (o)
      o->u.section = state;
    uint32_t error = !o || !state ? 8 : 0;
    if (!error) {
      state->device = true;
      error = w32_handle_install(p, o, 0, false, &a->result);
    }
    w32_release(o);
    return error;
  }
  case W32_F_DELETE:
    /* NtCreateFile(DELETE, FILE_DELETE_ON_CLOSE): Wine server/fd.c open_fd
     * "we can't unlink special files", STATUS_INVALID_PARAMETER. */
    return present ? 87 : 2;
  case W32_F_MKDIR:
    /* FILE_CREATE of an existing object: STATUS_OBJECT_NAME_COLLISION. */
    return present ? 183 : 2;
  case W32_F_RMDIR:
  case W32_F_CHDIR:
  case W32_F_WATCH:
    return present ? 267 : 2; /* ERROR_DIRECTORY: a device is no folder */
  case W32_F_ATTR:
  case W32_F_TIMES:
    /* SetFileAttributes: Wine fd_set_file_info fchmod()s the device node,
     * refused (STATUS_ACCESS_DENIED); a device keeps no attributes. */
    return present ? 5 : 2;
  case W32_F_COMPRESSED_SIZE:
    if (!present)
      return 2;
    a->low = a->high = 0;
    return 0;
  case W32_F_MOVE: {
    if (dev->kind)
      return present ? 5 : 2;
    /* A file renamed onto a device: STATUS_NOT_SAME_DEVICE once the source
     * exists (MoveFileWithProgressW opens the source first). */
    struct px_node *cwd = p->cwd;
    struct px_namespace *s = cwd->space;
    vfs_lock(s->vfs, 0);
    struct px_path r;
    int e = px_resolve_as_locked(s, cwd, path, false, px_process_subject(p), &r);
    vfs_unlock(s->vfs);
    if (e)
      return dos_error(e);
    return dev2->kind && device_present(p, dev2, path2) ? 17 : 2;
  }
  default:
    return present ? 1 : 2; /* ERROR_INVALID_FUNCTION */
  }
}
static uint32_t file_call(struct proc_thread *t, struct ciuki_w32_file_args *a, uint64_t *seek_distance) {
  struct process *p = t->process;
  struct px_node *cwd = p->cwd;
  if (!cwd) {
    a->error = 3;
    return 0;
  }
  struct px_namespace *s = cwd->space;
  struct w32_create_note created = {0}; /* fx-gtatexconv round 2: the file-create record */
  struct cost_probe *cost = fs_cost(); /* fx-q3io */
  cost_switch(cost, COST_SETUP);
  /* fx-q3kernel: a call on a handle names no path. Its 4,414-byte names
   * buffer was a two-page contiguous PMM run and an 8 KiB zero fill on
   * every ReadFile, WriteFile, SetFilePointer and FlushFileBuffers (the
   * setup phase, 433-724 us per call under TCG on beta-img7..11). Path
   * fields of such a call were never used by its action. */
  bool by_handle = a->action == W32_F_READ || a->action == W32_F_WRITE ||
                   a->action == W32_F_SEEK || a->action == W32_F_TRUNCATE ||
                   a->action == W32_F_FLUSH || a->action == W32_F_LOCK ||
                   a->action == W32_F_UNLOCK || a->action == W32_F_COMM ||
                   a->action == W32_F_NEXT || a->action == W32_F_WATCH_NEXT || a->action == W32_F_FSCTL ||
                   ((a->action == W32_F_STAT || a->action == W32_F_TIMES) && !a->path);
  char none[5] = {0};
  /* Keep each piece in kheap. GetLong/ShortPathName also builds the
   * reverse path in full2, even though its request has only one name. */
  const unsigned pair = FS_PATH_BYTES + CIUKI_PATH_MAX;
  bool second = !by_handle && (a->path2 || a->action == W32_F_FULLPATH);
  char *input = by_handle ? 0 : w32_alloc(FS_PATH_BYTES);
  char *names = by_handle ? 0 : w32_alloc(pair);
  char *names2 = second ? w32_alloc(pair) : 0;
  if (!by_handle && (!input || !names || (second && !names2))) {
    w32_free(input, FS_PATH_BYTES);
    w32_free(names, pair);
    w32_free(names2, pair);
    a->error = 8;
    return 0;
  }
  char *full = names ? names : none + 1, *path = names ? names + FS_PATH_BYTES : none + 3;
  char *full2 = names2 ? names2 : none + 2, *path2 = names2 ? names2 + FS_PATH_BYTES : none + 4;
  full[0] = full2[0] = 0;   /* fx-scinst: the file-fail record of a path that was never copied */
  uint32_t error = 0;
  /* fx-cfgloss round 2: every path call classifies DOS device names
   * (ciuki/dosdevice.h) before the file system sees them; GetDiskFreeSpace
   * and the volume queries keep their root-path rules. */
  struct ciuki_dos_device dev = {0}, dev2 = {0};
  bool device_names = a->action != W32_F_DISK && a->action != W32_F_CWD;
  if (a->path && !by_handle) {
    int e = copy_path(a->path, input);
    if (e)
      error = dos_error(e);
    else if (device_names && ciuki_dos_device_name(input, &dev)) {
      w32_device_path(input, &dev, path, full);
      error = device_folder(p, s, cwd, input, &dev);
    } else
      error = w32_native_path_as(p, input, path, full, a->action == W32_F_FIRST);
  } else
    path[0] = full[0] = 0;
  if (!error && a->path2 && !by_handle) {
    int e = copy_path(a->path2, input);
    if (e)
      error = dos_error(e);
    else if (device_names && ciuki_dos_device_name(input, &dev2)) {
      w32_device_path(input, &dev2, path2, full2);
      error = device_folder(p, s, cwd, input, &dev2);
    } else
      error = w32_native_path(p, input, path2, full2);
  } else
    path2[0] = 0;
  cost_switch(cost, COST_OTHER);
  if (error)
    goto done;
  /* Everything but CreateFile and GetFullPathName answers for the device
   * here, before any volume is locked or resolved. */
  if ((dev.kind || dev2.kind) && a->action != W32_F_OPEN && a->action != W32_F_FULLPATH) {
    error = device_name_call(t, a, &dev, &dev2, full, path, path2);
    goto done;
  }
  if (a->action == W32_F_CWD) {
    error = w32_native_path(p, ".", path, full);
  }
  if (a->action == W32_F_FULLPATH || a->action == W32_F_CWD) {
    /* fx-cfgloss round 2: GetFullPathName of a device name is "\\.\" and
     * the name (RtlGetFullPathName_U); GetShortPathName and GetLongPathName
     * find the device's one entry and return the path as written (Wine 10.0
     * GetLongPathNameW and GetShortPathNameW walk it with FindFirstFileW). */
    if (dev.kind && (a->flags & 3))
      memcpy(full, input, strlen(input) + 1);
    if (!error && a->action == W32_F_FULLPATH && (a->flags & 3) && !dev.kind) {
      vfs_lock(s->vfs, 0);
      struct px_path r;
      int e = px_resolve_as_locked(s, cwd, path, false, px_process_subject(p), &r);
      if (e)
        error = dos_error(e);
      else {
        unsigned used = FS_PATH_BYTES - 1;
        full2[used] = 0;
        struct px_node *node = r.node;
        while (node && node->parent && node != node->parent &&
               !node->mountpoint) {
          const char *part = (a->flags & 1) && node->entry.alias[0]
                                 ? node->entry.alias
                                 : node->entry.name;
          unsigned length = (unsigned)strlen(part);
          if (length + 1 > used) {
            error = 206;
            break;
          }
          used -= length;
          memcpy(full2 + used, part, length);
          full2[--used] = '\\';
          node = node->parent;
        }
        if (!error) {
          unsigned length = FS_PATH_BYTES - 1 - used;
          if (!length) {
            full2[--used] = '\\';
            length++;
          }
          if (length + 3 > FS_PATH_BYTES)
            error = 206;
          else {
            full[0] = (char)('A' + r.node->drive);
            full[1] = ':';
            memcpy(full + 2, full2 + used, length + 1);
          }
        }
      }
      vfs_unlock(s->vfs);
    }
    /* fx-w32files item 4: GetFullPathName keeps the \\?\ prefix of a
     * verbatim name (Wine 10.0 ntdll/path.c get_full_path_helper: a
     * DEVICE_PATH keeps its first four characters); \\?\UNC\ stays too. */
    if (!error && a->action == W32_F_FULLPATH && !(a->flags & 3) && !dev.kind && input[0] == '\\' &&
        input[1] == '\\' && input[2] == '?' && input[3] == '\\') {
      bool unc = full[0] == '\\';
      size_t length = strlen(full) - (unc ? 1 : 0), prefix = unc ? 7 : 4;
      if (length + prefix >= FS_PATH_BYTES)
        error = 206;
      else {
        memcpy(full2, "\\\\?\\UNC", prefix);
        memcpy(full2 + prefix, full + (unc ? 1 : 0), length + 1);
        memcpy(full, full2, prefix + length + 1);
      }
    }
    if (error)
      goto done;
    uint32_t n = (uint32_t)strlen(full) + 1;
    a->result = n;
    if (a->bytes < n)
      error = 122;
    else if (copy_to_user(a->buffer, full, n))
      error = 998;
    goto done;
  }
  if (a->action == W32_F_DISK) {
    struct ciuki_w32_disk_info info = {.sector_bytes = 512,
                                       .max_component = 255};
    unsigned d = full[0] ? full[0] - 'A' : w32_cwd_drive(p); /* fx-w32files item 5 */
    struct vfs *v = s->vfs;
    vfs_lock(v, 0);
    /* GetDiskFreeSpaceEx accepts a directory, not an arbitrary lexical
     * prefix on an existing drive. Other disk calls query a root/type. */
    if ((a->flags & W32_DISK_DIRECTORY) && a->path) {
      struct px_path directory;
      int e=px_resolve_as_locked(s,cwd,path,false,px_process_subject(p),&directory);
      if (e || directory.node->kind!=PX_DIRECTORY) {
        error=e ? dos_error(e) : 3;
        if (error==2) error=3;
        vfs_unlock(v); goto done;
      }
    }
    /* fx-emptydrive: GetLogicalDrives lists every drive letter, also a
     * CD-ROM or floppy drive without a medium (Windows 98 reserves one
     * letter per removable-media drive at startup). */
    for (unsigned i = 0; i < 26; i++)
      if ((v->volumes[i] || v->ro_volumes[i] || vfs_drive_slot(v, i)) &&
          (!optical_image_visible || optical_image_visible(v,i,p->subject)))
        info.drives |= 1u << i;
    struct np_identity identity={0};
    const struct ciuki_credential *credential=security_subject_credential(p->subject);
    if(credential) identity=(struct np_identity){credential->uid,credential->session_id};
    uint32_t remote=v->network && np_drive_mask ? VFS_PROVIDER_IO(v,np_drive_mask(v->network,identity)) : 0;
    /* A physical slot wins a later collision; session maps are private. */
    remote&=~info.drives;info.drives|=remote;
    bool unc=(full[0]=='\\' || full[0]=='/') && (full[1]=='\\' || full[1]=='/');
    if(unc && v->network) {
      struct np_info remote_info;
      int e=VFS_PROVIDER_IO(v,np_stat(v->network,identity,full,&remote_info));
      if(e)error=dos_error(e);
      else if(!(remote_info.attributes&16))error=3;
      else error=remote_volume(v,identity,full,&info);
    } else if (d >= 26 || !(info.drives & (1u << d)))
      error = 15;
    else if(remote&(1u<<d)) {
      char root[4]={(char)('A'+d),':','\\',0};
      error=remote_volume(v,identity,root,&info);
    } else if (!v->volumes[d] && !v->ro_volumes[d]) {
      /* Empty drive: GetDriveType still answers from the copied record;
       * volume and space queries fail with ERROR_NOT_READY. */
      info.type = vfs_drive_slot(v, d) == VFS_SLOT_OPTICAL ? 5 : 2;
      info.max_component = 0;
      error = 21;
    } else {
      vfs_reserve_locked(v, vfs_drive_mask(d));
      struct fat_volume *vol = v->volumes[d];
      struct fs_ro_volume *ro = v->ro_volumes[d];
      uint64_t free = 0, total = 0;
      if (vol) {
        int e = 0;
        if (e)
          error = dos_error(px_error(e));
        info.type = v->drive_flags[d] & VFS_DRIVE_REMOVABLE ? 2 : 3;
        info.serial = vol->volume_serial;
        info.filesystem_flags = 2u | 4u;
        info.cluster_bytes = vol->spc * 512;
        free = (uint64_t)fat_free_estimate(vol, 0) * info.cluster_bytes; /* fx-17b */
        total = (uint64_t)vol->clusters * info.cluster_bytes;
        memcpy(info.label, vol->volume_label, 12);
        memcpy(info.filesystem, vol->type == 32 ? "FAT32" : "FAT",
               vol->type == 32 ? 6 : 4);
      } else {
        info.type = path_equal(ro->ops->name, "CDFS") ||
                            path_equal(ro->ops->name, "ISO9660")
                        ? 5
                        : 3;
        info.sector_bytes = ro->dev->sector_size;
        info.cluster_bytes = info.sector_bytes;
        total = ro->sectors * info.sector_bytes;
        if (ro->writable) { /* fx-bc-ntfsw: free space of a writable NTFS volume */
          uint32_t cluster = 0;
          int e = VFS_IO(v, fs_ro_free_space(ro, &free, &cluster));
          if (e) error = dos_error(px_error(e));
          else if (cluster) info.cluster_bytes = cluster;
        }
        info.serial = fs_ro_volume_serial(ro);
        info.filesystem_flags = ro->filesystem_flags;
        fs_ro_label_copy(info.label, sizeof(info.label), ro->volume_label); /* fx-ntfsbeta round 2: whole */
        /* fx-ntfsbeta round 2: an exFAT stick answered "NTFS"; Windows'
         * exFAT driver names its file system "exFAT". */
        memcpy(info.filesystem, info.type == 5 ? "CDFS" : path_equal(ro->ops->name, "exfat") ? "exFAT" : "NTFS",
               info.type == 5 ? 5 : path_equal(ro->ops->name, "exfat") ? 6 : 5);
      }
      info.free_low = (uint32_t)free;
      info.free_high = (uint32_t)(free >> 32);
      info.total_low = (uint32_t)total;
      info.total_high = (uint32_t)(total >> 32);
    }
    vfs_unlock(v);
    if ((!error || error == 21 || (error == 50 && info.type == 4)) && (a->bytes != sizeof(info) ||
                                     copy_to_user(a->buffer, &info, sizeof(info))))
      error = 998;
    goto done;
  }
  if (a->action == W32_F_FIRST || a->action == W32_F_NEXT) {
    struct w32_object *o = 0;
    struct find_state *state = 0;
    if (a->action == W32_F_FIRST) {
      o = w32_object_new(W32_OBJ_FIND);
      if (o) {
        state = w32_alloc(sizeof(*state));
        o->u.section = state;
      }
    } else {
      o = w32_lookup(t, a->handle, W32_OBJ_FIND);
      if (o) {
        w32_retain(o);
        state = o->u.section;
      }
    }
    if (!o || !state) {
      error = o ? 8 : 6;
      w32_release(o);
      goto done;
    }
    if (a->action == W32_F_FIRST)
      state->device = false;
    else if (state->device) {
      error = 18;
      w32_release(o);
      goto done;
    }
    struct vfs_table *table = temporary_table(s->vfs, p);
    struct fat_entry *entry = w32_alloc(sizeof(*entry));
    if (!table || !entry)
      error = 8;
    else if (!px_process_subject(p)) /* sec-k03: no unattributed find table */
      error = 5;
    else {
      int e = a->action == W32_F_FIRST
                  ? vfs_find_first_at(table, full, 0x37, &state->search, entry, &state->hint)
                  : vfs_find_next_at(table, &state->search, entry, &state->hint);
      if (e)
        error = e == -FS_ENOENT ? (a->action == W32_F_FIRST ? 2 : 18)
                                : dos_error(px_error(e));
      else {
        struct ciuki_w32_file_info info;
        file_info(&info, entry, entry->size, entry->provider_times ? entry->provider_ext : 0);
        if (state->search.namespace_view) info.attributes = (info.attributes & ~128u) | CIUKI_FILE_ATTRIBUTE_REPARSE_POINT;
        /* fx-ntfsreparse: dwReserved0, the tag of a junction, symbolic link
         * or other reparse point; a namespace view presents itself as a
         * junction (IO_REPARSE_TAG_MOUNT_POINT). */
        if (state->search.namespace_view) info.reparse_tag = FS_RO_TAG_MOUNT_POINT;
        else if (entry->provider_times && (entry->provider_ext & FS_RO_EXT_REPARSE) &&
                 vfs_find_reparse_tag(s->vfs, &state->search, entry->name, &info.reparse_tag))
          info.reparse_tag = 0;
        if (a->bytes != sizeof(info) ||
            copy_to_user(a->buffer, &info, sizeof(info)))
          error = 998;
        else if (a->action == W32_F_FIRST)
          error = w32_handle_install(p, o, 0, false, &a->result);
      }
    }
    if (table && p->w32 && p->w32->owner == p) {
      table->vfs = 0;
      table->subject = 0;
      table = __atomic_exchange_n(&p->w32->find_table, table, __ATOMIC_ACQ_REL);
    }
    w32_free(table, sizeof(*table));
    w32_free(entry, sizeof(*entry));
    w32_release(o);
    goto done;
  }
  if (a->action == W32_F_WATCH) {
    /* FindFirstChangeNotification (Platform SDK January 1999; Wine 10.0
     * dlls/kernelbase/file.c opens the directory for listing, then arms a
     * notification): the directory must exist and be listable by the caller. */
    struct vfs *v = s->vfs;
    struct w32_object *o = w32_object_new(W32_OBJ_CHANGE);
    if (!o) { error = 8; goto done; }
    vfs_lock(v, 0);
    struct px_path r;
    int e = px_resolve_as_locked(s, cwd, path, false, px_process_subject(p), &r);
    if (e) {
      error = dos_error(e);
      if (error == 2) error = 3;
    } else if (r.node->kind != PX_DIRECTORY)
      error = 267;
    else if (px_policy_check_locked(r.node, px_process_subject(p), POLICY_READ))
      error = 5;
    else if (!a->flags || (a->flags & ~VFS_NOTIFY_ALL))
      error = 87;
    else {
      /* fx-gap61 w32r4: FAT, fs_ro (NTFS, CD-ROM: media changes) and network
       * directories each have their watch (vfs.h). A directory of a device
       * provider (no volume, no share) keeps a valid handle that never signals. */
      if (r.node->volume) {
        vfs_reserve_locked(v, vfs_drive_mask(r.node->drive));
        e = vfs_watch_add_locked(v, r.node->volume, r.node->entry.first, a->low != 0, a->flags, p->pid,
                                 change_signal, o, &o->u.change.watch);
      } else if (r.node->ro && r.node->drive < 26) {
        vfs_reserve_locked(v, vfs_drive_mask(r.node->drive));
        e = vfs_watch_add_ro_locked(v, r.node->drive, r.node->ro, r.node->ro_id, a->low != 0, a->flags, p->pid,
                                    change_signal, o, &o->u.change.watch);
      } else if (r.node->network) {
        e = vfs_watch_add_network(v, r.node->network->id.uid, r.node->network->id.session, r.node->network->path,
                                  r.node->network->display, a->low != 0, a->flags, p->pid, change_signal, o,
                                  &o->u.change.watch);
      }
      if (e) error = e == -FS_ENOSPC || e == -FS_ENOMEM ? 8 : e == -FS_EINVAL ? 87 : dos_error(px_error(e));
      else if (o->u.change.watch) o->u.change.vfs = v;
    }
    vfs_unlock(v);
    /* The first listing of a share, with no VFS lock held; nobody else can
     * reach the watch before the handle is installed. */
    if (!error && o->u.change.watch && o->u.change.watch->net) vfs_watch_prime_network(v, o->u.change.watch);
    if (!error) error = w32_handle_install(p, o, ~0u, false, &a->result);
    w32_release(o);
    goto done;
  }
  if (a->action == W32_F_WATCH_NEXT) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_CHANGE);
    if (!o) { error = 6; goto done; }
    o->signalled = false;
    if (o->u.change.watch) vfs_watch_rearm(o->u.change.vfs, o->u.change.watch);
    goto done;
  }
  if (a->action == W32_F_CHDIR) {
    struct px_node *old = p->cwd;
    /* Retain the old directory before the walk below may sleep on the VFS
     * lock (review rv-w32files finding 5). */
    if (p->cwd_retain)
      p->cwd_retain(old);
    /* fx-w32files item 5: the drives are the logical ones (the text's), and
     * a walk that crossed a junction or symbolic link records its text. */
    unsigned old_drive = w32_cwd_drive(p);
    bool crossed = false;
    if (!old->network) {
      vfs_lock(s->vfs, 0);
      struct px_path walked;
      crossed = !px_resolve_as_locked(s, cwd, path, false, px_process_subject(p), &walked) && walked.reparsed;
      vfs_unlock(s->vfs);
    }
    error = dos_error(px_chdir(p, path));
    if (error==2) error=3;
    if (!error && p->w32 && old_drive < 26) {
      struct px_node *previous = p->w32->drive_cwd[old_drive];
      struct px_node *now = p->cwd;
      unsigned current = full[1] == ':' && full[0] >= 'A' && full[0] <= 'Z' ? (unsigned)(full[0] - 'A') : now->drive;
      if (current >= 26)
        current = old_drive;
      cwd_text_set(p, current, crossed && !now->network ? now : 0, path);
      p->w32->cwd_drive = (uint8_t)current;
      p->w32->drive_cwd[old_drive] = current == old_drive ? 0 : old;
      if (previous && p->cwd_release)
        p->cwd_release(previous);
      if (current == old_drive) {
        if (p->cwd_release)
          p->cwd_release(old);
      } else if (current < 26) {
        struct px_node *active = p->w32->drive_cwd[current];
        p->w32->drive_cwd[current] = 0;
        if (active && p->cwd_release)
          p->cwd_release(active);
      }
    } else if (p->cwd_release)
      p->cwd_release(old);
    goto done;
  }
  if (a->action == W32_F_FSCTL) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_FILE);
    if (!o) {
      error = 6;
      goto done;
    }
    w32_retain(o);
    error = w32_fsctl(s, o, a);
    w32_release(o);
    goto done;
  }
  if (a->action == W32_F_READ || a->action == W32_F_WRITE ||
      a->action == W32_F_SEEK || a->action == W32_F_TRUNCATE ||
      a->action == W32_F_FLUSH || a->action == W32_F_LOCK || a->action == W32_F_UNLOCK || a->action == W32_F_COMM ||
      ((a->action == W32_F_STAT || a->action == W32_F_TIMES) && !a->path)) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_FILE);
    if (!o) {
      error = 6;
      goto done;
    }
    w32_retain(o);
    struct file_description *d = o->u.file.description;
    uint32_t load_start=fs_now_ms();
    uint64_t load_position=0;
#ifndef FS_HOST
    uint32_t load_kernel=g_current ? (uint32_t)g_current->kernel_ticks : 0;
    uint32_t load_blocked=g_current ? (uint32_t)g_current->blocked_ticks : 0;
#endif
    bool relay_owned=false;
    /* fx-q3load: the cached path first; false leaves the call as it was. */
    if ((a->action==W32_F_SEEK || (a->action==W32_F_READ && !(a->flags&0x10000u) && a->bytes &&
                                   a->bytes<=W32_CACHED_READ && (o->u.file.access&W32_FILE_READ_DATA))) &&
        d->node->kind==PX_FILE && !d->node->network && d->node->volume && !d->node->ro &&
#ifdef FS_HOST
        !w32_cached_handle_off &&
#endif
        true) {
      bool served=cached_handle_call(t,a,o,cost,&error,seek_distance);
      if (t->w32) { if (served) t->w32->file_cached++; else t->w32->file_handed++; }
      if (served) goto release;
    }
    if (d->node->kind==PX_FILE && a->action!=W32_F_COMM && a->action!=W32_F_LOCK && a->action!=W32_F_UNLOCK) {
      /* Synchronous calls on duplicated handles share a file pointer. Keep
       * that serialization per description while FAT drops namespace for
       * demand I/O; unrelated files and desktop transport remain runnable. */
      cost_switch(cost, COST_ADMIT);
      vfs_lock(s->vfs,0);
      int admission=vfs_file_wait_locked(s->vfs,&d->win32_relay_active);
      if (!admission) { d->win32_relay_active=true; relay_owned=true; }
      vfs_unlock(s->vfs);
      cost_switch(cost, COST_OTHER);
      if (admission) { error=dos_error(px_error(admission)); goto release; }
      load_position=d->position; /* serialized by win32_relay_active */
    }
    if (a->action == W32_F_COMM) {
      if(d->node->kind!=PX_COM) {error=6;goto release;}
      if(!security_device_session(p) && !security_device_system(p)) {error=5;goto release;}
      if(!security_process_live(p)) {error=5;goto release;}
      unsigned size=a->flags==COM_GET_LINE || a->flags==COM_SET_LINE ? sizeof(struct ciuki_com_line) :
          a->flags==COM_GET_STATUS || a->flags==COM_CLEAR_ERRORS ? sizeof(struct ciuki_com_status) :
          a->flags==COM_SET_MODEM ? sizeof(struct ciuki_com_modem) :
          a->flags==COM_PURGE ? sizeof(struct ciuki_com_purge) : a->flags==COM_IMMEDIATE ? sizeof(struct ciuki_com_immediate) :
          a->flags==COM_WAIT_EVENT ? sizeof(struct ciuki_com_event) :
          a->flags==COM_SET_CHARS || a->flags==COM_GET_CHARS ? sizeof(struct ciuki_com_chars) :
          a->flags==COM_TRANSFER ? sizeof(struct ciuki_com_transfer) : a->flags==COM_CANCEL ? sizeof(struct ciuki_com_purge) :
          a->flags==1 || a->flags==2 ? 20 : a->flags==3 || a->flags==4 ? 4 : a->flags==5 ? 0 : UINT32_MAX;
      if(size==UINT32_MAX || a->bytes!=size || (size && !a->buffer)) {error=87;goto release;}
      _Alignas(4) uint8_t record[sizeof(struct ciuki_com_status)]={0};
      int e=size ? copy_from_user(record,a->buffer,size) : 0;
      if(!e && a->flags==COM_WAIT_EVENT) {
        /* fx-gap61 w32r2: WaitCommEvent blocks here, like a COM ReadFile
         * (com_rw_user); thread termination or process stop cancels it. */
        struct ciuki_com_event ev; memcpy(&ev,record,sizeof(ev));
        e=com_wait_event ? com_wait_event(d->node->drive,d->com_generation,&ev,w32_comm_cancelled) : -ENODEV;
        /* A timed-out bounded wait returns its epoch too (the next wait carries it). */
        if(!e || e==-ETIMEDOUT || e==-ECANCELED) { memcpy(record,&ev,sizeof(ev)); int c=copy_to_user(a->buffer,record,size); if(c) e=c; }
        /* fx-gap61 w32r4: COM_CANCEL (CancelIo, CloseHandle) ended the wait: ERROR_CANCELLED. */
        a->high=o->u.file.comm_outputs;error=e==-ECANCELED ? 1223 : dos_error(e);
        goto release;
      }
      if(!e && a->flags==COM_TRANSFER) {
        /* fx-gap61 w32r4: one bounded step of an overlapped or COMMTIMEOUTS-timed
         * ReadFile/WriteFile; GENERIC_READ or GENERIC_WRITE by direction. A
         * PurgeComm abort or thread termination is ERROR_OPERATION_ABORTED, a
         * COM_CANCEL ERROR_CANCELLED; the epochs return in every case. */
        struct ciuki_com_transfer tr; memcpy(&tr,record,sizeof(tr));
        bool w=!!(tr.flags&CIUKI_COM_TRANSFER_WRITE);
        if(!(o->u.file.access&(w ? W32_CLASS_WRITE_DATA : W32_FILE_READ_DATA))) e=-EACCES;
        else e=com_transfer_user ? com_transfer_user(d,&tr,w32_comm_cancelled) : -ENODEV;
        if(!e || e==-EINTR || e==-ECANCELED) {
          memcpy(record,&tr,sizeof(tr)); int c=copy_to_user(a->buffer,record,size); if(c && !e) e=c;
        }
        a->high=o->u.file.comm_outputs;error=e==-ECANCELED ? 1223 : dos_error(e);
        goto release;
      }
      struct ua_pin pin;bool pinned=false;
      if(!e && a->flags==COM_CLEAR_ERRORS) {
        e=ua_pin(p->memory,&pin,a->buffer,size,true);pinned=!e;
      }
      if(!e && a->flags==1) memcpy(record,o->u.file.comm_timeouts,20);
      else if(!e && a->flags==2) memcpy(o->u.file.comm_timeouts,record,20);
      else if(!e && a->flags==3) memcpy(record,&o->u.file.comm_mask,4);
      else if(!e && a->flags==4) {
        /* SetCommMask: the driver records only these events from now on and
         * ends a pending WaitCommEvent (fx-gap61 w32r2). */
        struct ciuki_com_event ev={.version=CIUKI_COM_VERSION,.size=sizeof(ev)};
        memcpy(&ev.mask,record,4); ev.mask&=CIUKI_COM_EV_ALL;
        e=com_control ? com_control(d->node->drive,d->com_generation,COM_SET_EVENTS,&ev,sizeof(ev),true) : -ENODEV;
        if(!e) memcpy(&o->u.file.comm_mask,record,4);
      }
      else if(!e && a->flags>5) {
        e=com_control ? com_control(d->node->drive,d->com_generation,a->flags,record,size,
              !!(o->u.file.access&W32_CLASS_WRITE_DATA)) : -ENODEV;
        if(!e && a->flags==COM_SET_MODEM) memcpy(&o->u.file.comm_outputs,record+8,4);
      }
      if(!e && (a->flags==1 || a->flags==3 || a->flags==COM_GET_LINE || a->flags==COM_GET_STATUS || a->flags==COM_CLEAR_ERRORS || a->flags==COM_GET_CHARS))
        e=copy_to_user(a->buffer,record,size);
      if(pinned) ua_unpin(p->memory,&pin);
      a->high=o->u.file.comm_outputs;error=dos_error(e);
    } else if (a->action == W32_F_LOCK || a->action == W32_F_UNLOCK) {
      if (!(o->u.file.access & (W32_FILE_READ_DATA | W32_CLASS_WRITE_DATA)) || a->flags & ~3u) error=87;
      else {
        struct vfs *v=d->node->space->vfs;
        struct vfs_lock_owner owner={VFS_OWNER_WIN32,p->pid};
        uint64_t offset=((uint64_t)a->high<<32)|a->low;
        uint64_t length=((uint64_t)a->share<<32)|a->bytes;
        int e;
        do {
          vfs_lock(v,0);
          if(d->node->network) e=px_network_lock_locked(d,offset,length,!!(a->flags&2),a->action==W32_F_UNLOCK);
          else {
          d->lock_node=(struct vfs_node){.volume=d->node->volume,.entry=d->node->entry,
            .generation=d->node->generation,.drive=d->node->drive,.identity=d->identity,
            .ro=d->node->ro,.ro_id=d->node->ro_id};
          d->lock_description.node=&d->lock_node;
          e=vfs_description_lock_locked(v,&d->lock_description,owner,offset,length,
              !!(a->flags&2),a->action==W32_F_UNLOCK);
          }
          vfs_unlock(v);
          if ((e!=-VFS_ELOCK && !(d->node->network && (e==-EBUSY || e==-EAGAIN))) || a->action==W32_F_UNLOCK || (a->flags&1)) break;
          if (p->state!=PROC_LIVE || (t->w32 && t->w32->terminate_requested)) { e=-EINTR; break; }
          task_sleep_ms(1);
        } while (true);
        error=d->node->network && e==-EBUSY ? 33 : dos_error(e);
      }
    } else if (a->action == W32_F_READ || a->action == W32_F_WRITE) {
      bool write = a->action == W32_F_WRITE;
      bool positioned = (a->flags & 0x10000u) != 0; /* KERNEL32 io(): an OVERLAPPED offset */
      uint64_t offset = ((uint64_t)a->high << 32) | a->low;
      /* fx-w32files item 1: ReadFile needs FILE_READ_DATA, WriteFile
       * FILE_WRITE_DATA or FILE_APPEND_DATA (Wine 10.0 ntdll/unix/file.c
       * NtReadFile, NtWriteFile); an append-only handle writes at the end
       * whatever offset it names (NtWriteFile append_write:
       * FILE_WRITE_TO_END_OF_FILE). */
      if (!(o->u.file.access & (write ? W32_CLASS_WRITE_DATA : W32_FILE_READ_DATA))) {
        error = 5;
        goto release;
      }
      if (write && !(o->u.file.access & W32_FILE_WRITE_DATA)) positioned = false;
      if(d->node->kind==PX_COM) {
        int n=com_rw_user ? com_rw_user(d,a->buffer,a->bytes,write) : -ENODEV;
        if(n==-EAGAIN || n==-ETIMEDOUT) a->result=0;
        else if(n<0) error=dos_error(n);else a->result=(uint32_t)n;
        goto release;
      }
      struct ua_pin pin;
      cost_switch(cost, COST_PIN);
      int e =
          a->bytes ? ua_pin(p->memory, &pin, a->buffer, a->bytes, !write) : 0;
      cost_switch(cost, COST_OTHER);
      if (e) {
        error = dos_error(e);
        goto release;
      }
      /* fx-w32write: a WriteFile of up to W32_WRITE_RUN bytes is one native
       * write, so one FAT write transaction and one set of C2 barriers; 64 KiB
       * relay chunks made the setup's 88 KiB writes two transactions (ten
       * durable barriers). Without that much contiguous memory, 64 KiB. */
      uint32_t run = write ? W32_WRITE_RUN : BLKDEV_READ_BYTES;
      uint32_t n = a->bytes < run ? a->bytes : run;
      cost_switch(cost, COST_RELAY);
      void *buffer = n ? w32_alloc(n) : 0;
      if (n > BLKDEV_READ_BYTES && !buffer)
        buffer = w32_alloc(n = BLKDEV_READ_BYTES);
      cost_switch(cost, COST_OTHER);
      if (n && !buffer) {
        error = 8;
        if (a->bytes)
          ua_unpin(p->memory, &pin);
        goto release;
      }
      uint32_t total = 0;
      /* Only legacy read-only providers still need their volume window.
       * FAT reads use the pinned identity/private view, with no drive hold
       * across data transfer, read-ahead planning or copying to the caller. */
      uint32_t lock_mask = d->node->ro ? vfs_drive_mask(d->node->drive) : 0;
      /* fx-tdfxfin Part 14 (review r2 finding 1): a buffer in a display
       * add-in's trapped window (the grLfbLock pointer) is copied by the
       * board an operand at a time, with preemption points between bounded
       * runs that a held lock would disable. Each chunk's copy then runs
       * with the namespace lock released; the file position and offset stay
       * under it (file_io_locked), and a file's synchronous calls stay
       * serialized by its relay turn (win32_relay_active). */
      bool bounce = a->bytes && ua_trap_overlap(p->memory, a->buffer, a->bytes);
      cost_switch(cost, COST_ADMIT);
      vfs_lock(s->vfs, lock_mask);
      cost_switch(cost, COST_OTHER);
      if (write && system_node(d->node)) e=-EACCES;
      do {
        uint32_t chunk = a->bytes - total;
        if (chunk > n)
          chunk = n;
        cost_switch(cost, COST_COPY);
        if (!e && write && chunk) {
          if (bounce) vfs_unlock(s->vfs);
          e = copy_from_user(buffer, a->buffer + total, chunk);
          if (bounce) { cost_switch(cost, COST_ADMIT); vfs_lock(s->vfs, lock_mask); }
        }
        cost_switch(cost, COST_OTHER);
        size_t copied = 0;
        if (!e)
          e = file_io_locked(d, buffer, chunk, write, positioned, offset + total, &copied);
        cost_switch(cost, COST_COPY);
        if (!write && copied) {
          if (bounce) vfs_unlock(s->vfs);
          if (copy_to_user(a->buffer + total, buffer, (uint32_t)copied))
            e = -EFAULT;
          if (bounce) { cost_switch(cost, COST_ADMIT); vfs_lock(s->vfs, lock_mask); }
        }
        cost_switch(cost, COST_OTHER);
        total += (uint32_t)copied;
        if (e || copied < chunk)
          break;
      } while (total < a->bytes);
      a->result = total;
      error = file_node_error(e, d->node);
      /* fx-gtatexconv round 2 (lead decisions 1 and 2): a positioned
       * ReadFile/WriteFile (an OVERLAPPED offset) on a file.
       * - A handle opened without FILE_FLAG_OVERLAPPED moves its file
       *   pointer to offset + bytes transferred, also at end of file
       *   (Microsoft ReadFile/WriteFile, synchronous handles: "The system
       *   updates the OVERLAPPED offset and the file pointer before ReadFile
       *   returns"; fastfat read.c/write.c CurrentByteOffset = StartingVbo +
       *   bytes for FO_SYNCHRONOUS_IO; Wine 10.0 NtReadFile/NtWriteFile lseek
       *   to offset + result). An overlapped handle's pointer stays.
       * - A read of at least one byte that starts at or after the end of the
       *   file is STATUS_END_OF_FILE: ERROR_HANDLE_EOF (38) with 0 bytes for
       *   either handle kind (Wine 10.0 kernelbase ReadFile, and the
       *   Windows-run tests ntdll/tests/file.c test_read_write and
       *   kernel32/tests/file.c test_overlapped_read: FALSE with
       *   ERROR_HANDLE_EOF, "older ones return ERROR_HANDLE_EOF right away").
       *   A read crossing the end returns its short count; a 0-byte read
       *   succeeds. A read at the file pointer keeps TRUE with 0 bytes. */
      if (positioned && !e && d->node->kind == PX_FILE) {
        if (!o->u.file.overlapped)
          d->position = offset + total;
        if (!write && a->bytes && !total)
          error = 38;
      }
      vfs_unlock(s->vfs);
      cost_switch(cost, COST_RELAY);
      w32_free(buffer, n);
      cost_switch(cost, COST_PIN);
      if (a->bytes)
        ua_unpin(p->memory, &pin);
      cost_switch(cost, COST_OTHER);
    } else {
      vfs_lock(s->vfs, a->action==W32_F_SEEK && d->node->volume && !d->node->ro ?
          0 : vfs_drive_mask(d->node->drive));
      int e = 0;
      /* fx-cfgloss round 2: a handle on the null device (NUL) is a
       * character device, as on Windows: SetFilePointer(Ex) succeeds (NT
       * keeps a synchronous handle's position in its file object; the end
       * is 0, null.sys FileStandardInformation), so the C runtime's
       * text-mode "w+"/"a+" opens and CopyFile to NUL work. SetEndOfFile,
       * FlushFileBuffers and SetFileTime fail with ERROR_INVALID_FUNCTION,
       * as on Windows XP (null.sys has no flush or set-information handler;
       * review r2 finding 1). The native (POSIX) /dev/null keeps its
       * ESPIPE/EINVAL. */
      bool null_device = d->node->kind == PX_NULL;
      uint32_t null_error = 0;
      if (a->action == W32_F_SEEK && null_device) {
        int64_t distance = (int64_t)(((uint64_t)a->high << 32) | a->low);
        int64_t base = a->flags == 1 ? (int64_t)d->position : 0;
        if (a->flags > 2)
          e = -EINVAL;
        else if (distance < 0 ? -(distance + 1) >= base : distance > INT64_MAX - base) {
          e = -EINVAL;
          /* Before the start: ERROR_NEGATIVE_SEEK (Wine 10.0 SetFilePointerEx). */
          null_error = distance < 0 ? 131 : 0;
        } else {
          d->position = (uint64_t)(base + distance);
          a->low = (uint32_t)d->position;
          a->high = (uint32_t)(d->position >> 32);
        }
      } else if (a->action == W32_F_SEEK) {
        int64_t pos = 0;
        e = file_seek_locked(d, (int64_t)(((uint64_t)a->high << 32) | a->low),
                             a->flags, &pos);
        if (!e) {
          a->low = (uint32_t)pos;
          a->high = (uint32_t)((uint64_t)pos >> 32);
        }
      } else if ((a->action == W32_F_TRUNCATE || a->action == W32_F_FLUSH) && null_device) {
        e = -EINVAL;
        null_error = 1; /* ERROR_INVALID_FUNCTION */
      } else if (a->action == W32_F_TRUNCATE)
        /* fx-w32files item 1: SetEndOfFile needs FILE_WRITE_DATA (Microsoft
         * Learn SetEndOfFile: "created with the GENERIC_WRITE access right");
         * an append-only handle cannot cut the file. */
        e = system_node(d->node) || !(o->u.file.access & W32_FILE_WRITE_DATA) ? -EACCES
                                                                            : file_truncate_locked(d, d->position);
      else if (a->action == W32_F_FLUSH)
        e = file_sync_locked(d);
      else if (a->action == W32_F_TIMES) {
        struct ciuki_w32_file_info f;
        /* fx-w32files item 1: SetFileTime needs FILE_WRITE_ATTRIBUTES
         * (Microsoft Learn SetFileTime: "created using the CreateFile function
         * with the FILE_WRITE_ATTRIBUTES access right"), GENERIC_WRITE or alone. */
        if (!(o->u.file.access & W32_FILE_WRITE_ATTRIBUTES) || system_node(d->node))
          e = -EACCES;
        else if (null_device) { e = -EINVAL; null_error = 1; } /* ERROR_INVALID_FUNCTION */
        else if ((e = file_description_authorize_locked(d, POLICY_META))) { } /* sec-k03 */
        else if (a->bytes != sizeof(f) ||
                 copy_from_user(&f, a->buffer, sizeof(f)))
          e = -EFAULT;
        else if (d->node->network) {
          /* fx-bc-nw4: SetFileTime on a network file, through its handle:
           * the server's creation, access and write times (MS-CIFS 3.2.4.13). */
          struct np_info info = {0};
          int64_t utc = 0;
          if (a->flags & 1) {
            if (!clock_fat_utc(f.create_date, f.create_time, &utc)) e = -EINVAL;
            info.created = utc + f.create_tenths / 100;
            info.created_ms = (uint32_t)(f.create_tenths % 100) * 10;
            info.set |= NP_SET_CREATED;
          }
          if (!e && (a->flags & 2)) {
            if (!clock_fat_utc(f.access_date, 0, &utc)) e = -EINVAL;
            info.accessed = utc;
            info.set |= NP_SET_ACCESSED;
          }
          if (!e && (a->flags & 4)) {
            if (!clock_fat_utc(f.write_date, f.write_time, &utc)) e = -EINVAL;
            info.modified = utc;
            info.set |= NP_SET_MODIFIED;
          }
          if (!e && info.set)
            e = px_network_handle_metadata_locked(d, &info);
          if (!e)
            px_changed_locked(d->node);
        } else if (d->node->ro) {
          /* fx-bc-ntfsw: SetFileTime on a writable NTFS volume (UTC). */
          uint64_t c = a->flags & 1 ? fs_dos_filetime(f.create_date, f.create_time, f.create_tenths) : 0;
          uint64_t at = a->flags & 2 ? fs_dos_filetime(f.access_date, 0, 0) : 0;
          uint64_t w = a->flags & 4 ? fs_dos_filetime(f.write_date, f.write_time, 0) : 0;
          e = px_error(VFS_IO(s->vfs, fs_ro_set_times(d->node->ro, d->node->ro_id, c, at, w)));
          /* Round 3: both layers' nodes of this file refresh at once. */
          vfs_ro_changed_locked(s->vfs, d->node->ro, d->node->ro_id);
          if (!e)
            px_changed_locked(d->node);
        } else if (!d->node->volume)
          e = -EROFS;
        else {
          struct fat_times times = d->node->entry.times;
          if (a->flags & 1) {
            times.create_date = f.create_date;
            times.create_time = f.create_time;
            times.create_tenths = f.create_tenths;
          }
          if (a->flags & 2)
            times.access_date = f.access_date;
          if (a->flags & 4) {
            times.write_date = f.write_date;
            times.write_time = f.write_time;
          }
          e = px_error(px_fat_transaction_locked(
              d->node, d->node->parent, 0,
              (struct fat_transaction_args){.op = FAT_TX_SET_METADATA,
                                            .entry = &d->node->entry,
                                            .attr = d->node->entry.attr,
                                            .times = &times}));
          if (!e) /* fx-dosclose: SetFileTime is this handle's own change */
            vfs_description_changed_locked(s->vfs, &d->lock_description, d->node->volume);
          if (!e)
            px_changed_locked(d->node);
        }
      } else {
        struct ciuki_w32_file_info f;
        file_info(&f, &d->node->entry,
                  d->node->network ? d->node->network->info.size : d->node->ro ? d->node->ro_size : d->node->entry.size,
                  d->node->ro ? d->node->entry.provider_ext : 0);
        /* fx-cfgloss round 2: result is GetFileType's answer, FILE_TYPE_CHAR
         * (2) for a character device (NUL, COMn, LPTn, the session console:
         * Microsoft GetFileType "typically an LPT device or a console"),
         * else FILE_TYPE_DISK (1). */
        a->result = d->node->kind == PX_NULL || d->node->kind == PX_COM || d->node->kind == PX_LPT ||
                    d->node->kind == PX_CONSOLE ? 2 : 1;
        /* Snapshot validity, mount/media generation and owning location under
         * the identity lock. Expired and non-FAT identities stay zero. */
        uint32_t volume_serial;
        f.file_id = vfs_identity_file_id(s->vfs, d->identity, &volume_serial);
        f.volume_serial = volume_serial;
        /* fx-scrun: a file on a read-only provider (the CD's ISO 9660, NTFS)
         * has no FAT identity. GetFileInformationByHandle answers the volume
         * serial GetVolumeInformation reports for its drive (W32_F_DISK) and
         * the provider's node id, unique on the volume, as the file index
         * (Microsoft's CDFS gives the directory entry's offset, its FileId). */
        if (d->node->ro) {
          e = px_ro_check_locked(d->node);
          if (!e) {
            f.volume_serial = fs_ro_volume_serial(d->node->ro);
            f.file_id = d->node->ro_id + 1;
          }
        }
        if (!e && (a->bytes != sizeof(f) || copy_to_user(a->buffer, &f, sizeof(f))))
          e = -EFAULT;
      }
      error = null_error ? null_error : a->action == W32_F_SEEK ? seek_error(e, a, d->node)
                                                                : file_node_error(e, d->node);
      vfs_unlock(s->vfs);
    }
  release:
    if (cost && cost->barriers && lease_perf_path)
      lease_perf_path(p->pid,a->action,a->flags,d->node->entry.name);
    if (relay_owned) {
      struct load_record previous={0}, record={0};
      vfs_lock(s->vfs,0);
      if (w32_protect_file && d->node->ro && d->node->ro->ops &&
          (path_equal(d->node->ro->ops->name,"CDFS") || path_equal(d->node->ro->ops->name,"ISO9660")))
        w32_protect_file(t,a->handle,a->action,d->node->drive,d->node->ro_id+1,
          a->action==W32_F_SEEK ? (error?load_position:(uint64_t)a->high<<32|a->low) :
          a->flags&0x10000u ? (uint64_t)a->high<<32|a->low : load_position,
          a->bytes,a->result,error,fs_now_ms()-load_start);
      if (a->action==W32_F_READ || a->action==W32_F_SEEK)
        load_account_locked(p,o,a,error,load_start,load_position,
#ifndef FS_HOST
          load_kernel,load_blocked,
#else
          0,0,
#endif
          seek_distance,&previous,&record);
      d->win32_relay_active=false;
      fs_event_wake(&s->vfs->volume_changed);
      vfs_unlock(s->vfs);
      load_publish(&previous,"caller"); load_publish(&record,"window");
    }
    w32_release(o);
    goto done;
  }
  /* fx-cfgloss: a DOS device name resolves under /dev of the system root,
   * drive C. Round 2: decided by the name parser (dev), never by the shape
   * of full, which a forward-slash UNC name (//server/share) shares. */
  bool device_name = dev.kind != 0;
  uint32_t drives = !full[0] ? 0 : vfs_drive_mask(device_name ? 2u : (unsigned)(full[0] - 'A'));
  if (path2[0])
    drives |= vfs_drive_mask((unsigned)(full2[0] - 'A'));
  vfs_lock(s->vfs, drives);
  /* fx-installers: OPEN_ALWAYS (4) for reading an existing file opens it
   * (Microsoft Learn CreateFile: success, last error ERROR_ALREADY_EXISTS);
   * only the creation of a missing file writes. C runtime opens with
   * O_RDONLY|O_CREAT and setup engines reading their CD media use it. */
  /* fx-w32files item 1 (ntfsreparse review r1 F9): CreateFile's access
   * mask through the file generic mapping, then by class (w32_objects.h).
   * FILE_FLAG_DELETE_ON_CLOSE adds DELETE (Wine 10.0 kernelbase
   * CreateFileW). MAXIMUM_ALLOWED on an object without a security
   * descriptor is everything (Wine server/token.c check_object_access:
   * "*access = mapping.all"); the checks below then refuse it wherever a
   * write class is refused (fastfat FatCheckFileAccess: MAXIMUM_ALLOWED is
   * not in a read-only file's mask). */
  uint32_t mapped = 0;
  if (a->action == W32_F_OPEN) {
    mapped = w32_file_map_access(a->access);
    if (a->flags & 0x04000000u) mapped |= W32_DELETE;
    if (mapped & W32_MAXIMUM_ALLOWED) mapped = (mapped & ~W32_MAXIMUM_ALLOWED) | W32_FILE_ALL_ACCESS;
  }
  bool open_always_read = a->action == W32_F_OPEN && a->disposition == 4 &&
                          !(mapped & W32_CLASS_VOLUME_WRITE);
  if (open_always_read) {
    struct px_path existing;
    open_always_read = a->path && !px_resolve_as_locked(s, cwd, path, false, px_process_subject(p), &existing);
  }
  /* fx-cfgloss round 2: a device is on no volume: none of the volume
   * checks below apply (N: or L: of NUL/LPTn is no drive letter). */
  bool write = device_name ? false : a->action == W32_F_OPEN
                   ? (mapped & W32_CLASS_VOLUME_WRITE) || (a->disposition != 3 && !open_always_read)
                   : a->action == W32_F_DELETE || a->action == W32_F_MOVE ||
                         a->action == W32_F_MKDIR || a->action == W32_F_RMDIR ||
                         a->action == W32_F_ATTR || a->action == W32_F_TIMES;
  if (write && (protected_path(s, cwd, path, px_process_subject(p)) ||
                (a->path2 && protected_path(s, cwd, path2, px_process_subject(p)))))
    error = 5;
  if(write && (optical_path(s->vfs,full) ||
      (a->path2 && optical_path(s->vfs,full2))))error=5;
  if (write && !error && (write_protected_fat_path(s->vfs, full) ||
                         (a->path2 && write_protected_fat_path(s->vfs, full2)))) error=19;
  /* A parent rename must not move the pinned files outside their protected
   * namespace. New installed faces remain ordinary writable files. */
  if(write && (a->action==W32_F_MOVE || a->action==W32_F_RMDIR)) {
    struct px_path r;
    if(!px_resolve_as_locked(s,cwd,path,false,px_process_subject(p),&r) &&
       (windows_fonts(r.node) || windows_root(r.node)))error=5;
  }
  if(write&&((driver_destination(full)&&!secdrv_file(p,full))||
              (a->path2&&driver_destination(full2)&&!secdrv_file(p,full2)))){
    error=5;w32_refusal_queue(p,W32_REFUSE_DRIVER,a->path2?full2:full,5);
  }
  int e = 0;
  if (!error && a->action == W32_F_OPEN) {
    /* fx-w32files item 1: an access bit no file right maps is
     * ERROR_INVALID_PARAMETER; ACCESS_SYSTEM_SECURITY needs
     * SeSecurityPrivilege, which no process holds here:
     * ERROR_PRIVILEGE_NOT_HELD (Wine 10.0 advapi32/tests/security.c
     * test_file_security: "ACCESS_SYSTEM_SECURITY is also valid, but will
     * fail with ERROR_PRIVILEGE_NOT_HELD"). TRUNCATE_EXISTING needs write
     * data access (Microsoft Learn CreateFileW: "must open the file with
     * the GENERIC_WRITE bit set"). */
    if (!a->path || a->disposition < 1 || a->disposition > 5 ||
        a->share & ~7u || a->access & ~W32_FILE_VALID_ACCESS ||
        (a->disposition == 5 && !(mapped & W32_FILE_WRITE_DATA)))
      error = 87;
    else if (a->access & W32_ACCESS_SYSTEM_SECURITY)
      error = 1314;
    else {
      /* The description's data access: FILE_WRITE_DATA or FILE_APPEND_DATA
       * write (Wine server/fd.c FILE_UNIX_WRITE_ACCESS); FILE_APPEND_DATA
       * without FILE_WRITE_DATA writes at the end only (Microsoft Learn File
       * Access Rights Constants: "will not overwrite existing data"; Wine
       * ntdll/unix/file.c NtWriteFile append_write). Any other handle reads
       * at most, and a handle without FILE_READ_DATA reads nothing (the
       * handle checks below). */
      uint32_t flags = (mapped & W32_CLASS_WRITE_DATA)
                           ? (mapped & W32_FILE_READ_DATA) ? O_RDWR : O_WRONLY
                           : O_RDONLY;
      if ((mapped & W32_FILE_APPEND_DATA) && !(mapped & W32_FILE_WRITE_DATA)) flags |= O_APPEND;
      /* Metadata without data write access (PX_O_META, kernel-internal). */
      if ((mapped & W32_CLASS_META) && !(mapped & W32_CLASS_WRITE_DATA)) flags |= PX_O_META;
      if (a->disposition == 1)
        flags |= O_CREAT | O_EXCL;
      if (a->disposition == 2)
        flags |= O_CREAT | O_TRUNC;
      if (a->disposition == 4 && !open_always_read) /* an existing file opened for reading */
        flags |= O_CREAT;
      if (a->disposition == 5)
        flags |= O_TRUNC;
      struct px_path r;
      /* fx-netprint: CreateFile("\\\\server\\printer", GENERIC_WRITE) is a
       * print job; a printer root has nothing to resolve first. */
      bool print = !device_name && np_print_request && np_print_request(path, flags);
      /* fx-ntfsreparse: FILE_FLAG_OPEN_REPARSE_POINT (0x00200000) opens a
       * junction or symbolic link itself (PX_O_ENTRY), for its attributes. */
      bool link_entry = (a->flags & 0x00200000u) != 0;
      int probe = print || !path[0] ? -ENOENT :
                  link_entry ? px_resolve_entry_as_locked(s, cwd, path, true, px_process_subject(p), &r)
                             : px_resolve_as_locked(s, cwd, path, true, px_process_subject(p), &r);
      bool exists = !probe && r.node;
      /* fx-ntfsreparse: the folder behind a link is missing (a dangling
       * junction or symbolic link, an unmounted target volume). */
      bool link_path_missing = probe == -ENOENT && !print && path[0] && r.reparsed;
      /* fx-w32files item 1 (ntfsreparse review F9): a handle without data
       * access (0, FILE_READ_ATTRIBUTES, SYNCHRONIZE, READ_CONTROL, the
       * attribute writes) on an EFS-encrypted file this system has no key
       * for opens the file itself, never its content (Microsoft Learn
       * CreateFileW: access 0 "can query certain metadata such as file,
       * directory, or device attributes without accessing that file"). */
      bool attribute_only = !(mapped & W32_CLASS_DATA);
      if (probe == -EOPNOTSUPP && attribute_only && !link_entry && !print && path[0]) {
        struct px_path entry;
        if (!px_resolve_entry_as_locked(s, cwd, path, false, px_process_subject(p), &entry) &&
            sealed_entry(entry.node)) {
          r = entry; probe = 0; exists = true;
        }
      }
      /* FILE_FLAG_OPEN_REPARSE_POINT names a link itself; an EFS file only
       * for an attribute-only handle (with data access its open stays
       * ERROR_NOT_SUPPORTED, as before). */
      if (exists && (link_entry ? !sealed_entry(r.node) || attribute_only : sealed_entry(r.node)))
        flags |= PX_O_ENTRY;
      if(exists && r.node->kind==PX_COM && (a->share || a->disposition!=3)) error=87;
      /* fx-cfgloss: a DOS device name opens the device whatever the
       * disposition (the null device and a printer port take no create or
       * truncation); a port this machine lacks is ERROR_FILE_NOT_FOUND,
       * never a file. Round 2: the console names are KERNEL32's (a console
       * process gets its console); here there is none: ERROR_INVALID_HANDLE
       * (Wine 10.0 server/console.c CurrentIn/CurrentOut without a console).
       * FILE_FLAG_DELETE_ON_CLOSE on a device is ERROR_INVALID_PARAMETER
       * (Wine server/fd.c open_fd: "we can't unlink special files"). */
      if (device_name) {
        if (dev.kind >= CIUKI_DOSDEV_CON) error = 6;
        else if (!exists || (r.node->kind != PX_NULL && r.node->kind != PX_COM && r.node->kind != PX_LPT)) error = 2;
        else if (a->flags & 0x04000000u) error = 87;
        else if (r.node->kind == PX_NULL || r.node->kind == PX_LPT) flags &= ~(uint32_t)(O_CREAT | O_EXCL | O_TRUNC);
      }
      /* fx-gap61 w32r3: FILE_FLAG_OVERLAPPED is accepted on a COM port (Windows modem and
       * terminal programs always open it that way); KERNEL32 remembers the flag and runs
       * WaitCommEvent asynchronously only on such a handle. fx-gap61 w32r4: KERNEL32 runs
       * ReadFile/WriteFile on the COM handles it opened as bounded COM_TRANSFER steps
       * (overlapped on such a handle, COMMTIMEOUTS on every one); W32_F_READ/W32_F_WRITE
       * remain for handles it does not know (duplicated or inherited). */
      /* fx-w32files item 1: a folder opened with FILE_FLAG_BACKUP_SEMANTICS
       * takes any class (Wine 10.0 advapi32/tests/security.c
       * test_file_security, run on Windows: GENERIC_ALL and GENERIC_WRITE
       * on a directory open). It holds no data: its description only
       * reads, and the attribute writes travel as PX_O_META. */
      if (exists && (r.node->kind == PX_DIRECTORY)) {
        if (!(a->flags & 0x02000000u) || a->disposition != 3 || (a->flags&0x04000000u))
          error = 5;
        else
          flags = (flags & ~(uint32_t)(O_ACCMODE | O_APPEND | PX_O_META)) | O_DIRECTORY |
                  (mapped & W32_CLASS_META ? PX_O_META : 0u);
      }
      struct file_description *d = file_description_new(flags);
      if (!d)
        error = 8;
      else {
        d->win32=true;

        d->lock_owner=(struct vfs_lock_owner){VFS_OWNER_WIN32,p->pid};
        /* fx-w32files item 1: the sharing classes of Wine 10.0 server/fd.c
         * check_sharing: read FILE_READ_DATA|FILE_EXECUTE, write
         * FILE_WRITE_DATA|FILE_APPEND_DATA, delete DELETE; a handle with
         * none of them shares with everything (access 0). */
        d->share_access=(mapped&W32_CLASS_SHARE_READ ? 1u : 0) |
            (mapped&W32_CLASS_WRITE_DATA ? 2u : 0) | (mapped&W32_DELETE ? 4u : 0);
        d->deny = d->share_access ? (~a->share) & 7u : 0;
        d->network_open_flags=a->flags&0x04000000u ? NP_OPEN_DELETE_ON_CLOSE : 0;
        /* fx-hlacc3 round 3 (lead decision, fastfat FatOpenExistingFcb):
         * opening a running EXE or a loaded DLL for writing or deleting is
         * ERROR_SHARING_VIOLATION, with FILE_FLAG_DELETE_ON_CLOSE
         * ERROR_ACCESS_DENIED (STATUS_CANNOT_DELETE). */
        /* fx-scrun: a folder opened without FILE_FLAG_BACKUP_SEMANTICS stays
         * ERROR_ACCESS_DENIED, also while another handle shares it (the
         * StarCraft installer's CreateFile of C:\Programs answered 32). */
        /* fx-cfgloss round 2: every open of the null device is independent
         * (Wine server/fd.c open_fd keeps no inode, so no sharing check, for
         * a special file; the NT null driver checks no share access). */
        if (error || (exists && r.node->kind == PX_NULL))
          ;
        else if (exists && (d->share_access & 6u) && px_image_in_use_locked(r.node))
          error = a->flags & 0x04000000u ? 5 : 32;
        else if (exists && px_share_locked(r.node,
                                      d->share_access,
                                      d->deny))
          error = 32;
        if (!error && exists && (r.node->delete_pending ||
            (d->share_access&4 && ((r.node->entry.attr&1) || (!r.node->network && (!r.node->volume || r.node->volume->readonly)))))) error=5;
        if (!error && exists && a->disposition == 2 &&
            (r.node->entry.attr & 6) &&
            ((a->flags & 6) != (r.node->entry.attr & 6)))
          error = 5;
        if (!error)
          e = px_open_as_locked(s, cwd, path, flags, d, px_process_subject(p));
        if (!error && !e && d->node->kind==PX_FILE && d->node->volume)
          e=px_error(vfs_identity_get(s->vfs,d->node->volume,&d->node->entry,&d->identity));
        /* fx-cfgloss round 2: the new file was created with the archive
         * bit (posixpath.c open_inner); read-only, hidden and system are
         * added to it, never replace it (ReactOS VfatCreateFile:
         * "Attributes |= FILE_ATTRIBUTE_ARCHIVE" for a new file). */
        if (!error && !e && !exists && d->node->volume && (a->flags & 7)) {
          e = px_error(px_fat_transaction_locked(
              d->node, d->node->parent, 0,
              (struct fat_transaction_args){.op = FAT_TX_SET_METADATA,
                                            .entry = &d->node->entry,
                                            .attr = (uint8_t)((a->flags & 7) | 0x20)}));
          if (!e) /* fx-dosclose: the new file's attributes, this handle's change */
            vfs_description_changed_locked(s->vfs, &d->lock_description, d->node->volume);
          if (!e)
            px_changed_locked(d->node);
        }
        uint32_t mapped_error = file_path_error(e, s->vfs, full, full2);
        /* fx-ntfsreparse: a name behind a junction or symbolic link whose
         * target is missing or not mounted is ERROR_PATH_NOT_FOUND. */
        if (e == -ENOENT && link_path_missing) mapped_error = 3;
        vfs_unlock(s->vfs);
        if (!error && !e) {
          struct w32_object *o = w32_object_new(W32_OBJ_FILE);
          if (!o)
            error = 8;
          else {
            o->u.file.description = d;
            d->object.retain(&d->object);
            o->u.file.access = mapped; /* fx-w32files item 1: specific rights only */
            o->u.file.share = a->share;
            o->u.file.overlapped = (a->flags & 0x40000000u) != 0; /* FILE_FLAG_OVERLAPPED */
            o->u.file.comm_outputs = CIUKI_COM_DTR | CIUKI_COM_RTS;
            o->u.file.comm_timeouts[0] = UINT32_MAX;
            o->signalled = true;
            error = w32_handle_install(p, o, mapped, !!(a->flags & 0x10000u),
                                       &a->result);
            if (!error) d->delete_on_close=!!(a->flags&0x04000000u);
            /* fx-gtatexconv round 2: a file this open created or truncated. */
            if (!error && !device_name && d->node->kind == PX_FILE &&
                (a->disposition == 1 || a->disposition == 2 || a->disposition == 5 ||
                 (a->disposition == 4 && !exists)))
              created = (struct w32_create_note){.handle = a->result, .valid = true, .existed = exists};
            w32_release(o);
            /* fx-cfgloss round 2: opening a device reports no
             * FILE_OPENED/FILE_OVERWRITTEN (null.sys IRP_MJ_CREATE sets
             * Information 0), so CreateFileW leaves the last error 0. */
            if (!error && (a->disposition == 2 || a->disposition == 4))
              a->error = exists && !device_name ? 183 : 0;
          }
        }
        d->object.release(&d->object);
        error = error ? error : mapped_error;
        goto done;
      }
    }
  } else if (!error) {
    struct px_path r;
    switch (a->action) {
    case W32_F_STAT:
      /* fx-ntfsbeta: GetFileAttributes(Ex) of an EFS-encrypted file or a
       * reparse point answers as Windows does, without opening it. */
      e = px_resolve_entry_as_locked(s, cwd, path, false, px_process_subject(p), &r);
      /* fx-scinst: GetFileAttributes of a name whose folder is missing is
       * ERROR_PATH_NOT_FOUND (3), of a missing name in an existing folder
       * ERROR_FILE_NOT_FOUND (2): MS-DOS INT 21h AX=4300h as Windows 98 runs
       * it, and Windows NT's STATUS_OBJECT_PATH_NOT_FOUND. The resolution
       * that accepts a missing last component tells the two apart. */
      if (e == -ENOENT) {
        struct px_path folder;
        int fe = px_resolve_as_locked(s, cwd, path, true, px_process_subject(p), &folder);
        if (fe == -ENOENT || fe == -ENOTDIR) { e = 0; error = 3; }
      }
      if (!e && !error) {
        struct ciuki_w32_file_info f;
        file_info(&f, &r.node->entry,
                  r.node->network ? r.node->network->info.size : r.node->ro ? r.node->ro_size : r.node->entry.size,
                  r.node->ro ? r.node->entry.provider_ext : 0);
        if (r.view) f.attributes = (f.attributes & ~128u) | CIUKI_FILE_ATTRIBUTE_REPARSE_POINT;
        if (a->bytes != sizeof(f) || copy_to_user(a->buffer, &f, sizeof(f)))
          e = -EFAULT;
      }
      break;
    case W32_F_COMPRESSED_SIZE: {
      e = px_resolve_as_locked(s, cwd, path, false, px_process_subject(p), &r);
      uint64_t size = 0;
      if (!e)
        e = compressed_size_locked(r.node, &size);
      if (!e) {
        a->low = (uint32_t)size;
        a->high = (uint32_t)(size >> 32);
      }
      break;
    }
    case W32_F_DELETE: {
      /* f1-89 Amendment 1 item 2: the writer turn precedes the resolution,
       * so no other mutation can retire the resolved entry meanwhile. */
      uint32_t turn = 0;
      e = px_turn_take_path_locked(s, cwd, path, &turn);
      /* fx-ntfsbeta: an EFS file or a symbolic link is deleted by name. */
      if (!e) e=px_resolve_entry_as_locked(s,cwd,path,false,px_process_subject(p),&r);
      if (!e && r.node->kind!=PX_FILE) error=5;
      if (!e && !error && px_image_in_use_locked(r.node)) error=5; /* fx-hlacc3: fastfat STATUS_CANNOT_DELETE */
      if (!e && !error && px_share_locked(r.node,4,0)) error=32;
      if (!e && !error && ((r.node->entry.attr&1) || r.node->delete_pending)) error=5;
      if (!e && !error) {
        /* sec-k03: REMOVE intent authorized now; deferred to the last
         * close of this identity only, never a later path lookup. */
        e=px_delete_as_locked(r.node,px_process_subject(p));
        if (e==-EBUSY) { e=0; error=32; }
      }
      vfs_turn_drop_locked(s->vfs, turn);
      break;
    }
    case W32_F_RMDIR:
      e = px_remove_as_locked(s, cwd, path, true, px_process_subject(p));
      break;
    case W32_F_MKDIR:
      e = px_mkdir_as_locked(s, cwd, path, 0777, px_process_subject(p));
      if (e == -ENOENT) { e = 0; error = 3; }
      /* fx-acc10: CreateDirectory of an existing name fails with
       * ERROR_ALREADY_EXISTS (183), not CreateFile's CREATE_NEW
       * ERROR_FILE_EXISTS (80): Microsoft's CreateDirectory contract and
       * Wine's NT status mapping. NSIS 2.51 creates every component of
       * an install path and fails on any other code. */
      if (e == -EEXIST) { e = 0; error = 183; }
      break;
    case W32_F_MOVE:
      /* fx-ntfsbeta: both names are entries (an EFS file or a reparse point
       * is renamed, or found as an existing target, without opening it). */
      e = px_resolve_entry_as_locked(s, cwd, path2, true, px_process_subject(p), &r);
      if (!e) {
        if (r.node)
          error = 183;
        else {
          struct px_path from;
          e=px_resolve_entry_as_locked(s,cwd,path,false,px_process_subject(p),&from);
          /* fx-hlacc3 round 3: a running image may be renamed (fastfat
           * FatSetRenameInfo refuses only a mapped target being replaced). */
          if (!e && px_share_locked(from.node,4|PX_SHARE_RENAME_SOURCE,0)) error=32;
          if (!e && !error) e = px_rename_as_locked(s, cwd, path, path2, px_process_subject(p));
          if (e==-EBUSY) { e=0; error=32; }
          /* fx-acc10: an existing target is ERROR_ALREADY_EXISTS, as the
           * resolved-target check above (MoveFile without REPLACE_EXISTING). */
          if (e==-EEXIST) { e=0; error=183; }
        }
      }
      break;
    case W32_F_ATTR: {
      /* f1-89 Amendment 1 item 2: take the writer turn before resolving,
       * as px_mkdir/px_remove do; a delete can no longer retire the slot
       * between the resolution and the attribute transaction. */
      uint32_t turn = 0;
      e = px_turn_take_path_locked(s, cwd, path, &turn);
      /* fx-ntfsreparse (review L9): the name itself, an EFS file, a
       * junction or a symbolic link included (Microsoft Learn "Symbolic Link
       * Effects on File Systems Functions": SetFileAttributes acts on the
       * link), so a read-only one can be made deletable. */
      if (!e) e = px_resolve_entry_as_locked(s, cwd, path, false, px_process_subject(p), &r);
      if (!e) {
        if(r.node->network) {
          struct np_info info=r.node->network->info; info.attributes=(info.attributes&16)|(a->flags&39u);
          info.set=NP_SET_ATTRIBUTES; /* fx-bc-nw4: the write time is not rewritten */
          e=px_network_metadata_locked(r.node,&info);
        } else if (r.node->ro) {
          /* fx-bc-ntfsw: SetFileAttributes on a writable NTFS volume. */
          if (r.node->mountpoint)
            e = -EACCES;
          else if (!(e = px_policy_check_locked(r.node, px_process_subject(p), POLICY_META))) {
            e = px_error(VFS_IO(s->vfs, fs_ro_set_attr(r.node->ro, r.node->ro_id, (uint8_t)(a->flags & 39))));
            vfs_ro_changed_locked(s->vfs, r.node->ro, r.node->ro_id);
          }
        } else if (!r.node->volume)
          e = -EROFS;
        else if ((e = px_policy_check_locked(r.node, px_process_subject(p), POLICY_META))) { } /* sec-k03 */
        else
          e = px_error(px_fat_transaction_locked(
              r.node, r.node->parent, 0,
              (struct fat_transaction_args){
                  .op = FAT_TX_SET_METADATA, .entry = &r.node->entry,
                  .attr = (uint8_t)((r.node->entry.attr & 16) | (a->flags & 39))}));
        if (!e)
          px_changed_locked(r.node);
      }
      vfs_turn_drop_locked(s->vfs, turn);
      break;
    }
    default:
      e = -ENOSYS;
      break;
    }
  }
  error = error ? error : file_path_error(e, s->vfs, full, full2);
  vfs_unlock(s->vfs);
  /* A published spool record (job, control, printer configuration) rings
   * the print worker, which sleeps until then (fs/spool_ring.c). */
  if (!error && a->action == W32_F_MOVE && spool_publication && (spool_ring_from || spool_ring) &&
      spool_publication(full2)) {
    if (spool_ring_from) spool_ring_from(s->vfs, full2, t->process); /* sec-user-05 */
    else spool_ring(s->vfs);
  }
done:
  if (!by_handle && cost && cost->barriers && lease_perf_path)
    lease_perf_path(p->pid,a->action,a->flags,path);
  if (error)
    a->error = error;
  w32_fail_publish(t, a, full, full2);   /* fx-scinst */
  if (!a->error || a->error == 183)
    w32_create_publish(t, a, full, path, &created);   /* fx-gtatexconv round 2 */
  cost_switch(cost, COST_SETUP);
  if (!by_handle) {
    w32_free(input, FS_PATH_BYTES);
    w32_free(names, pair);
    w32_free(names2, pair);
  }
  cost_switch(cost, COST_OTHER);
  return 0;
}
static uint64_t win32_file_now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000u; }
static void win32_file_pause(void *arg) {
  (void)arg;
#ifdef FS_HOST
  struct timespec delay={0,1000000}; nanosleep(&delay,0);
#else
  task_sleep_ms(1);
#endif
}
/* fx-q3io: the per-phase kernel cost of a synchronous file call. Each line
 * stays under the 256-byte klog buffer. The kernel publishes a call of more
 * than 250 ms (the syscall-slow threshold), at most one per task per 4 s;
 * host fixtures receive every call through w32_cost_observer. */
#ifdef FS_HOST
static uint64_t w32_cost_now(void) {
  struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
  return (uint64_t)n.tv_sec * 1000000000u + (uint64_t)n.tv_nsec;
}
static uint32_t w32_cost_us(uint64_t v) { return (uint32_t)(v / 1000u); }
#else
#include <ciuki/timing.h>
static uint64_t w32_cost_now(void) { return ktime_cycles(); }
static uint32_t w32_cost_us(uint64_t v) { return g_tsc_per_ms ? (uint32_t)(v * 1000u / g_tsc_per_ms) : 0; }
#endif
static const char *const w32_cost_names[COST_PHASES] = {"other", "setup", "relay", "pin", "copy",
  "admit", "sync", "turn", "tx", "scan", "data", "publish", "barrier", "meta", "post", "guard"};
extern void w32_cost_observer(const char *line) __attribute__((weak));
static void w32_cost_line(const char *line) {
  if (w32_cost_observer) w32_cost_observer(line);
#ifndef FS_HOST
  else klog_periodic("%s", line);
#endif
}
static void w32_cost_publish(struct proc_thread *t, const struct ciuki_w32_file_args *a,
                             const struct cost_probe *c, uint32_t ms, uint32_t kernel_ms,
                             uint32_t blocked_ms) {
  char line[240];
  const char *kind = a->action == W32_F_WRITE ? "write" : "file";
  unsigned pid = t->process->pid, tid = t->tid, at, samples = 0;
  for (unsigned i = 0; i < COST_PHASES; i++) samples += c->ticks[i];
  ksnprintf(line, sizeof(line), "[win32] %s-cost pid=%u tid=%u name=%s action=%u bytes=%u result=%u"
            " ms=%u kernel_ms=%u blocked_ms=%u samples=%u switches=%u error=%u", kind, pid, tid,
            w32_file_name(a->action), a->action, a->bytes, a->result, ms, kernel_ms, blocked_ms,
            samples, c->switches, a->error);
  w32_cost_line(line);
  /* Microseconds per phase: the Win32/native relay, then the FAT phases. */
  at = (unsigned)ksnprintf(line, sizeof(line), "[win32] %s-cost-us pid=%u tid=%u", kind, pid, tid);
  for (unsigned i = 0; i < COST_TX && at < sizeof(line); i++)
    at += (unsigned)ksnprintf(line + at, sizeof(line) - at, " %s=%u", w32_cost_names[i], w32_cost_us(c->cycles[i]));
  w32_cost_line(line);
  at = (unsigned)ksnprintf(line, sizeof(line), "[win32] %s-cost-us-fat pid=%u tid=%u", kind, pid, tid);
  for (unsigned i = COST_TX; i < COST_PHASES && at < sizeof(line); i++)
    at += (unsigned)ksnprintf(line + at, sizeof(line) - at, " %s=%u", w32_cost_names[i], w32_cost_us(c->cycles[i]));
  w32_cost_line(line);
  at = (unsigned)ksnprintf(line, sizeof(line), "[win32] %s-cost-ticks pid=%u tid=%u", kind, pid, tid);
  for (unsigned i = 0; i < COST_PHASES && at < sizeof(line); i++)
    at += (unsigned)ksnprintf(line + at, sizeof(line) - at, " %s=%u", w32_cost_names[i], c->ticks[i]);
  w32_cost_line(line);
  /* Most-sampled 32-byte EIP buckets first: bucket<return address:samples
   * (symbolize both with addr2line -f -e build/f0/VMM.ELF). */
  at = (unsigned)ksnprintf(line, sizeof(line), "[win32] %s-cost-top pid=%u tid=%u lost=%u", kind, pid, tid,
                           c->ticks_other);
  bool shown[COST_TOP] = {false};
  for (unsigned k = 0; k < COST_TOP && at < sizeof(line); k++) {
    unsigned best = COST_TOP;
    for (unsigned i = 0; i < COST_TOP; i++)
      if (!shown[i] && c->top[i].count && (best == COST_TOP || c->top[i].count > c->top[best].count)) best = i;
    if (best == COST_TOP) break;
    shown[best] = true;
    at += (unsigned)ksnprintf(line + at, sizeof(line) - at, " %08x<%08x:%u", c->top[best].eip,
                              c->top[best].caller, c->top[best].count);
  }
  w32_cost_line(line);
  ksnprintf(line, sizeof(line), "[win32] %s-cost-pmm pid=%u tid=%u pmm_runs=%u pmm_holes=%u pmm_tentative=%u"
            " pmm_words=%u pmm_bits=%u locks=%u lock_waits=%u yields=%u donations=%u scopes=%u", kind, pid, tid,
            c->pmm_runs, c->pmm_holes, c->pmm_tentative, c->pmm_words, c->pmm_bits, c->locks, c->lock_waits,
            c->yields, c->donations, c->scopes);
  w32_cost_line(line);
  ksnprintf(line, sizeof(line), "[win32] %s-cost-cache pid=%u tid=%u lookups=%u victim_searches=%u victims=%u"
            " evict_sync=%u inline_batches=%u tx=%u publishes=%u barriers=%u barrier_bytes=%u", kind, pid, tid,
            c->lookups, c->misses, c->victims, c->evict_sync, c->inline_batches, c->tx, c->publishes,
            c->barriers, c->barrier_bytes);
  w32_cost_line(line);
}
#ifndef FS_HOST
/* fx-q3kernel: where a file-cost-window's kernel time went, for workloads
 * of many calls under the 250 ms per-call record (the VISE installer's
 * 290 calls a second, Quake III's pk3 reads): microseconds per phase (the
 * per-call record's two lines), calls per action, PMM runs and the bitmap
 * words they skipped, filesystem locks, donation-walk and scope visits. */
static void w32_cost_window_publish(struct proc_thread *t, struct w32_thread *w) {
  char line[240];
  unsigned pid = t->process->pid, tid = t->tid, at;
  at = (unsigned)ksnprintf(line, sizeof(line), "[win32] file-cost-window-us pid=%u tid=%u", pid, tid);
  for (unsigned i = 0; i < COST_TX && at < sizeof(line); i++)
    at += (unsigned)ksnprintf(line + at, sizeof(line) - at, " %s=%u", w32_cost_names[i], w32_cost_us(w->file_cycles[i]));
  klog_periodic("%s", line);
  at = (unsigned)ksnprintf(line, sizeof(line), "[win32] file-cost-window-us-fat pid=%u tid=%u", pid, tid);
  for (unsigned i = COST_TX; i < COST_PHASES && at < sizeof(line); i++)
    at += (unsigned)ksnprintf(line + at, sizeof(line) - at, " %s=%u", w32_cost_names[i], w32_cost_us(w->file_cycles[i]));
  klog_periodic("%s", line);
  const uint16_t *n = w->file_actions;
  klog_periodic("[win32] file-cost-window-ops pid=%u tid=%u open=%u read=%u write=%u seek=%u flush=%u stat=%u attr=%u"
                " times=%u delete=%u move=%u mkdir=%u find=%u other=%u", pid, tid, n[W32_F_OPEN], n[W32_F_READ],
                n[W32_F_WRITE], n[W32_F_SEEK], n[W32_F_FLUSH], n[W32_F_STAT], n[W32_F_ATTR], n[W32_F_TIMES],
                n[W32_F_DELETE], n[W32_F_MOVE], n[W32_F_MKDIR], n[W32_F_FIRST] + n[W32_F_NEXT],
                n[0] + n[W32_F_TRUNCATE] + n[W32_F_RMDIR] + n[W32_F_CHDIR] + n[W32_F_CWD] + n[W32_F_FULLPATH] +
                n[W32_F_DISK] + n[W32_F_LOCK] + n[W32_F_UNLOCK] + n[W32_F_COMM]);
  klog_periodic("[win32] file-cost-window-work pid=%u tid=%u pmm_runs=%u pmm_words=%u locks=%u donations=%u scopes=%u",
                pid, tid, w->file_pmm_runs, w->file_pmm_words, w->file_locks, w->file_donations, w->file_scopes);
  /* fx-q3load: reads and seeks the cached path served, and those it gave to the complete path. */
  klog_periodic("[win32] file-cost-window-cached pid=%u tid=%u cached=%u complete=%u", pid, tid, w->file_cached,
                w->file_handed);
}
#endif
/* Totals are cumulative, so busy and idle samples can be differenced even
 * when archives stay open or threads use different handles. No global cache
 * counters: all read evidence and cost belong to this synchronous call. */
static void process_load_publish(uint32_t pid, const struct w32_file_totals *v, const char *why) {
  char line[240];
  ksnprintf(line,sizeof(line),"[win32] process-load pid=%u seq=%u at=%s start_ms=%u end_ms=%u last_ms=%u calls=%llu opens=%llu in_flight=%u",
    pid,v->sequence,why,v->first_ms,v->report_ms,v->last_ms,(unsigned long long)v->calls,
    (unsigned long long)v->opens,v->in_flight);
  load_line(line);
  ksnprintf(line,sizeof(line),"[win32] process-load-io pid=%u seq=%u reads=%llu seeks=%llu bytes=%llu requested=%llu errors=%llu",
    pid,v->sequence,(unsigned long long)v->reads,(unsigned long long)v->seeks,(unsigned long long)v->bytes,
    (unsigned long long)v->requested,(unsigned long long)v->errors);
  load_line(line);
  ksnprintf(line,sizeof(line),"[win32] process-load-work pid=%u seq=%u wall_us=%llu kernel_ms=%llu blocked_ms=%llu wait_us=%llu seek_bytes=%llu",
    pid,v->sequence,(unsigned long long)v->wall_us,(unsigned long long)v->kernel_ms,(unsigned long long)v->blocked_ms,
    (unsigned long long)v->wait_us,(unsigned long long)v->seek_bytes);
  load_line(line);
  ksnprintf(line,sizeof(line),"[win32] process-load-cache pid=%u seq=%u cache_hits=%llu chain_steps=%llu fat_reads=%llu lookups=%llu barriers=%llu",
    pid,v->sequence,(unsigned long long)v->hits,(unsigned long long)v->chain_steps,(unsigned long long)v->fat_reads,
    (unsigned long long)v->lookups,(unsigned long long)v->barriers);
  load_line(line);
}
/* Caller holds IRQ exclusion and copies the record before logging. */
static bool process_load_take(struct w32_file_totals *v, struct w32_file_totals *out, uint32_t now, bool final) {
  bool idle=!v->in_flight && now-v->last_ms>=1000;
  if (!v->calls) return false;
  if (!final) {
    if (idle ? v->idle_reported_calls==v->calls : v->reported_calls==v->calls) return false;
    if (!idle && now-v->report_ms<4000) return false;
  }
  if (idle) v->idle_reported_calls=v->calls;
  v->sequence++; v->report_ms=now; v->reported_calls=v->calls; *out=*v;
  return true;
}
/* Archives often stay open through play. At an I/O-idle boundary drain
 * their outstanding file intervals as well. Retain one handle chunk at a
 * time, so neither the process nor its handle table is borrowed across a
 * wait/log. Duplicate handles drain the shared object only once. */
static void process_load_files(uint32_t pid, uint32_t cutoff) {
  for (unsigned c=0;c<64;c++) {
    struct w32_object *files[64]; unsigned count=0;
    uint32_t flags=irq_save();
    struct process *p=proc_find(pid);
    bool live=p && p->w32 && !p->w32->closing;
    if (live && p->w32->chunks[c]) for (unsigned i=0;i<64;i++) {
      struct w32_object *o=p->w32->chunks[c][i].object;
      if (o && o->type==W32_OBJ_FILE) { w32_retain(o); files[count++]=o; }
    }
    irq_restore(flags);
    if (!live) break;
    for (unsigned i=0;i<count;i++) {
      struct w32_object *o=files[i];
      struct file_description *d=o->u.file.description;
      if (d && d->node) {
        struct load_record record={0};
        struct vfs *v=d->node->space->vfs;
        vfs_lock(v,0);
        struct w32_file_profile *profile=&o->u.file.profile;
        if (profile->pid==pid && (int32_t)(cutoff-profile->last_ms)>=0) load_take_locked(o,&record);
        vfs_unlock(v);
        load_publish(&record,"idle");
      }
      w32_release(o);
    }
  }
}
void w32_file_load_poll(void) {
  for (unsigned i=0;i<CIUKI_PROCESS_MAX;i++) {
    struct w32_file_totals snapshot;
    uint32_t pid=0, flags=irq_save(), now=fs_now_ms();
    struct process *p=proc_at_slot(i);
    if (p && p->w32 && !p->w32->closing && process_load_take(&p->w32->file_totals,&snapshot,now,false)) pid=p->pid;
    irq_restore(flags);
    /* No borrowed process/state pointer survives an interruptible log. */
    if (pid) {
      bool idle=!snapshot.in_flight && now-snapshot.last_ms>=1000;
      process_load_publish(pid,&snapshot,idle ? "idle" : "window");
      if (idle) process_load_files(pid,snapshot.last_ms);
    }
  }
}
void w32_file_load_exit(struct process *p) {
  if (p->w32) {
    w32_free(p->w32->find_table, sizeof(struct vfs_table));
    p->w32->find_table = 0;
  }
  struct w32_file_totals snapshot;
  uint32_t flags=irq_save();
  bool have=p->w32 && process_load_take(&p->w32->file_totals,&snapshot,fs_now_ms(),true);
  irq_restore(flags);
  if (have) process_load_publish(p->pid,&snapshot,"exit");
}
static void process_load_account(struct process *p, const struct ciuki_w32_file_args *a,
    const struct fs_read_evidence *r, const struct vfs_wait_info *wait, const struct cost_probe *probe,
    uint32_t end, uint32_t kernel_ms, uint32_t blocked_ms, uint64_t seek_distance) {
  if (!p->w32) return;
  uint64_t cycles=0;
  for (unsigned i=0;i<COST_PHASES;i++) cycles+=probe->cycles[i];
  uint32_t flags=irq_save();
  struct w32_file_totals *v=&p->w32->file_totals;
  v->in_flight--;
  v->calls++; v->last_ms=end; v->wall_us+=w32_cost_us(cycles);
  v->seek_bytes+=seek_distance;
  v->kernel_ms+=kernel_ms; v->blocked_ms+=blocked_ms;
  /* OPEN_ALWAYS/CREATE_ALWAYS may succeed with ERROR_ALREADY_EXISTS. */
  if (a->action==W32_F_OPEN) { v->opens++; if (!a->result || (a->error && a->error!=183)) v->errors++; }
  else if (a->error) v->errors++;
  if (a->action==W32_F_SEEK) v->seeks++;
  if (a->action==W32_F_READ) { v->reads++; v->bytes+=a->result; v->requested+=a->bytes; }
  v->hits+=r->hits; v->chain_steps+=r->chain_steps; v->fat_reads+=r->fat_reads;
  v->lookups+=probe->lookups; v->barriers+=probe->barriers;
  if (wait->valid) v->wait_us+=wait->elapsed_us;
  irq_restore(flags);
}
uint32_t w32_file_call(struct proc_thread *t, struct ciuki_w32_file_args *a)
{
  struct vfs_wait_info wait={0};
  /* Declared before scope: remove the request before retiring its owned
   * counters, just as vfs_read() does for nested backing-file requests. */
  struct fs_read_evidence read __attribute__((cleanup(fs_read_evidence_finish)))={.bytes=a->bytes};
  struct fs_flush_evidence flush={0};
  const struct vfs_request *outer=fs_request_current();
  struct vfs_request request=outer ? *outer : (struct vfs_request){.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause};
  /* Leave operation tags to each VFS phase, as before. In particular stat
   * and lookup must retain their reader-compatible admission class. */
  request.site="win32";
  request.wait=&wait; request.read_evidence=&read; request.flush_evidence=&flush;
  /* fx-q3io: this call's cost probe; the task field lets the PMM, the
   * filesystem locks and IRQ0 charge it, and is restored before return. */
  struct cost_probe probe={.now=w32_cost_now};
  request.cost=&probe;
#ifndef FS_HOST
  struct cost_probe *saved_cost=g_current ? g_current->cost : 0;
  uint64_t kernel0=g_current ? g_current->kernel_ticks : 0, blocked0=g_current ? g_current->blocked_ticks : 0;
  uint32_t dispatches0=g_current ? g_current->dispatches : 0;
#endif
  struct fs_request_scope scope __attribute__((cleanup(fs_request_leave)));
  fs_request_enter(&scope,&request);
  uint32_t start=fs_now_ms();
  if (t->process->w32) {
    uint32_t flags=irq_save();
    struct w32_file_totals *v=&t->process->w32->file_totals;
    if (!v->calls && !v->in_flight) { v->first_ms=start; v->report_ms=start; }
    v->in_flight++;
    irq_restore(flags);
  }
  probe.mark=probe.now();
#ifndef FS_HOST
  if (g_current) __atomic_store_n(&g_current->cost,&probe,__ATOMIC_RELEASE);
#endif
  uint64_t seek_distance=0;
  uint32_t result=file_call(t,a,&seek_distance), end=fs_now_ms();
  cost_switch(&probe,COST_OTHER);
#ifndef FS_HOST
  if (g_current) __atomic_store_n(&g_current->cost,saved_cost,__ATOMIC_RELEASE);
  if (lease_perf_file) lease_perf_file(t->process->pid,a->action,probe.barriers,
      probe.barriers && g_tsc_per_ms ? probe.cycles[COST_BARRIER]*1000/g_tsc_per_ms : 0);
  uint32_t kernel_ms=g_current ? (uint32_t)(g_current->kernel_ticks-kernel0) : 0;
  uint32_t blocked_ms=g_current ? (uint32_t)(g_current->blocked_ticks-blocked0) : 0;
  probe.switches=g_current ? g_current->dispatches-dispatches0 : 0;
  bool costly=false;
  if (g_current && end-start>250) {
    if (end-g_current->w32_cost_window>=4000) { g_current->w32_cost_window=end; costly=true; }
  }
  if (costly) w32_cost_publish(t,a,&probe,end-start,kernel_ms,blocked_ms);
  /* fx-q3io: many calls under the slow threshold can still keep a thread
   * busy (a game's reads): one total per task per 4 s window of at least
   * 500 ms of file calls. */
  if (g_current) {
    struct task *k=g_current;
    struct w32_thread *w=t->w32;
    if (end-k->w32_sum_start>=4000) {
      if (k->w32_sum_ms>=500) {
        klog_periodic("[win32] file-cost-window pid=%u tid=%u start_ms=%u end_ms=%u calls=%u ms=%u max_ms=%u"
          " kernel_ms=%u chain_steps=%u fat_reads=%u lookups=%u barriers=%u",t->process->pid,t->tid,
          k->w32_sum_start,end,k->w32_sum_calls,k->w32_sum_ms,k->w32_sum_max,k->w32_sum_kernel,
          k->w32_sum_steps,k->w32_sum_fat_reads,k->w32_sum_lookups,k->w32_sum_barriers);
        if (w) w32_cost_window_publish(t,w);
      }
      k->w32_sum_start=start; k->w32_sum_calls=k->w32_sum_ms=k->w32_sum_max=k->w32_sum_kernel=0;
      k->w32_sum_steps=k->w32_sum_fat_reads=k->w32_sum_lookups=k->w32_sum_barriers=0;
      if (w) {
        memset(w->file_cycles,0,sizeof(w->file_cycles)); memset(w->file_actions,0,sizeof(w->file_actions));
        w->file_pmm_runs=w->file_pmm_words=w->file_locks=w->file_donations=w->file_scopes=0;
        w->file_cached=w->file_handed=0;
      }
    }
    if (w) {
      for (unsigned i=0;i<COST_PHASES;i++) w->file_cycles[i]+=probe.cycles[i];
      unsigned slot=a->action<sizeof(w->file_actions)/sizeof(w->file_actions[0]) ? a->action : 0;
      if (w->file_actions[slot]<UINT16_MAX) w->file_actions[slot]++;
      w->file_pmm_runs+=probe.pmm_runs; w->file_pmm_words+=probe.pmm_words;
      w->file_locks+=probe.locks; w->file_donations+=probe.donations; w->file_scopes+=probe.scopes;
    }
    k->w32_sum_calls++; k->w32_sum_ms+=end-start; k->w32_sum_kernel+=kernel_ms;
    if (end-start>k->w32_sum_max) k->w32_sum_max=end-start;
    k->w32_sum_steps+=read.chain_steps; k->w32_sum_fat_reads+=read.fat_reads;
    k->w32_sum_lookups+=probe.lookups; k->w32_sum_barriers+=probe.barriers;
  }
#else
  if (w32_cost_observer) w32_cost_publish(t,a,&probe,end-start,0,0);
#endif
  process_load_account(t->process,a,&read,&wait,&probe,end,
#ifndef FS_HOST
    kernel_ms,blocked_ms,seek_distance
#else
    0,0,seek_distance
#endif
  );
  if (outer && outer->wait && wait.valid) *outer->wait=wait;
  if (outer && outer->flush_evidence) { outer->flush_evidence->bytes+=flush.bytes; outer->flush_evidence->ms+=flush.ms; }
  extern void w32_file_observer(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t) __attribute__((weak));
  if (w32_file_observer) w32_file_observer(a->action,end-start,a->result,read.hits,wait.valid?wait.reason:0);
#ifndef FS_HOST
  if (g_current && wait.valid) g_current->w32_wait_kind=wait.reason;
  /* Never publish under namespace/cache/description locks. The syscall
   * record supplies rate-limited slow-call coverage for every operation. */
  bool log=false;
  if (g_current) {
    if (end-g_current->w32_file_window>=2000) { g_current->w32_file_window=end; g_current->w32_file_count=0; }
    if (a->action==W32_F_FLUSH || (a->action==W32_F_READ && end-start>250)) log=g_current->w32_file_count++<8;
  }
  if (log && a->action==W32_F_FLUSH)
    klog_periodic("[win32] flush pid=%u tid=%u start_ms=%u end_ms=%u ms=%u bytes=%llu barrier_ms=%u wait=%s error=%u",
      t->process->pid,t->tid,start,end,end-start,flush.bytes,flush.ms,w32_wait_name(wait.valid?wait.reason:0,0,W32_FILE),a->error);
  else if (log)
    klog_periodic("[win32] read pid=%u tid=%u start_ms=%u end_ms=%u ms=%u bytes=%u cache_hits=%u chain_steps=%u fat_reads=%u wait=%s wait_us=%llu error=%u",
      t->process->pid,t->tid,start,end,end-start,a->result,read.hits,read.chain_steps,read.fat_reads,
      w32_wait_name(wait.valid?wait.reason:0,0,W32_FILE),wait.elapsed_us,a->error);
#else
  (void)start; (void)end;
#endif
  return result;
}
