/* Authored install-directory probe (fx-scinst). It makes, in order, the calls
 * of a 1998 installer's "select the install directory" dialog that browses
 * the shell namespace in a tree (the StarCraft installer's Explore.cpp, read
 * from its disassembly: SHGetFileInfoA("C:\") for the system image list,
 * SHGetDesktopFolder, IShellFolder::EnumObjects/GetAttributesOf, My Computer
 * from SHGetSpecialFolderLocation(CSIDL_DRIVES) found with CompareIDs, then
 * the drives below it), plus the destination checks such installers make on
 * Windows 98 (ProgramFilesDir, GetLogicalDrives/GetDriveType/
 * GetVolumeInformation per drive, FindFirstFile on a root, GetFileAttributes
 * of a destination that does not exist yet, CreateDirectory of nested
 * folders). It records the answers as "name=value" lines in
 * %TEMP%\DIRPROBE.LOG; the host test (test_starcraft.py) compares them with
 * the Windows 98 answers. No commercial bytes. SPDX-License-Identifier: MIT */
#include <w32/shell.h>
typedef unsigned int UINT;
extern void W32API ExitProcess(DWORD);
extern DWORD W32API GetLogicalDrives(void);
extern DWORD W32API GetDriveTypeA(const char *);
extern LONG W32API RegOpenKeyExA(DWORD, const char *, DWORD, DWORD, DWORD *);
extern LONG W32API RegQueryValueExA(DWORD, const char *, DWORD *, DWORD *, void *, DWORD *);
extern LONG W32API RegCloseKey(DWORD);
extern HRESULT W32API SHGetDesktopFolder(void **);
extern HRESULT W32API SHGetMalloc(void **);
extern uintptr_t W32API SHGetFileInfoA(const char *, DWORD, void *, UINT, UINT);

#define CALL(obj, slot, type) ((type)((*(void ***)(obj))[slot]))
typedef HRESULT (W32API *release_fn)(void *);
typedef HRESULT (W32API *enum_objects_fn)(void *, HANDLE, DWORD, void **);
typedef HRESULT (W32API *bind_fn)(void *, const void *, void *, const SHELL_GUID *, void **);
typedef HRESULT (W32API *compare_fn)(void *, uintptr_t, const void *, const void *);
typedef HRESULT (W32API *attributes_fn)(void *, UINT, const void **, DWORD *);
typedef HRESULT (W32API *display_fn)(void *, const void *, DWORD, void *);
typedef HRESULT (W32API *next_fn)(void *, ULONG, void **, ULONG *);
typedef void (W32API *free_fn)(void *, void *);
enum { RELEASE = 2, ENUM_OBJECTS = 4, BIND = 5, COMPARE = 7, ATTRIBUTES = 9, DISPLAY = 11, NEXT = 3, FREE = 5 };
static const SHELL_GUID iid_shell_folder = {0x000214e6, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

/* No C runtime: local string helpers. */
static void copy_text(char *out, DWORD cap, const char *s) {
  DWORD i = 0;
  for (; s[i] && i + 1 < cap; i++) out[i] = s[i];
  if (cap) out[i] = 0;
}
static void zero(void *p, DWORD n) { for (DWORD i = 0; i < n; i++) ((volatile uint8_t *)p)[i] = 0; }

static char log_text[8192];
static DWORD log_used;
static void put(const char *s) {
  while (*s && log_used < sizeof(log_text) - 1) log_text[log_used++] = *s++;
}
static void put_hex(DWORD v, int digits) {
  char b[9];
  for (int i = digits - 1; i >= 0; i--, v >>= 4) b[i] = "0123456789abcdef"[v & 15];
  b[digits] = 0;
  put(b);
}
static void put_dec(DWORD v) {
  char b[11]; int n = 10; b[n] = 0;
  do { b[--n] = (char)('0' + v % 10); v /= 10; } while (v);
  put(b + n);
}
static void fact(const char *name, const char *value) { put(name); put("="); put(value); put("\n"); }
static void fact_dec(const char *name, DWORD v) { put(name); put("="); put_dec(v); put("\n"); }
static void fact_hr(const char *name, HRESULT hr) { put(name); put("=0x"); put_hex((DWORD)hr, 8); put("\n"); }

/* STRRET (shtypes.h): uType 0 STRRET_WSTR, 1 STRRET_OFFSET, 2 STRRET_CSTR. */
struct strret { UINT type; union { WCHAR *wide; UINT offset; char text[260]; } u; };
static void *g_malloc;
static void strret_text(const struct strret *r, const uint8_t *pidl, char *out, DWORD cap) {
  out[0] = 0;
  if (r->type == 0 && r->u.wide) {
    DWORD i = 0;
    for (; r->u.wide[i] && i + 1 < cap; i++) out[i] = r->u.wide[i] < 128 ? (char)r->u.wide[i] : '?';
    out[i] = 0;
    if (g_malloc) CALL(g_malloc, FREE, free_fn)(g_malloc, r->u.wide);
  } else if (r->type == 1 && pidl) {
    copy_text(out, cap, (const char *)pidl + r->u.offset);
  } else if (r->type == 2) {
    copy_text(out, cap, r->u.text);
  }
}
static void pidl_free(void *pidl) { if (pidl && g_malloc) CALL(g_malloc, FREE, free_fn)(g_malloc, pidl); }

static void namespace_tree(void) {
  /* SHFILEINFOA: icon, index, attributes, display name[260], type name[80] (0x160 bytes). */
  uint8_t info[0x160];
  zero(info, sizeof(info));
  uintptr_t list = SHGetFileInfoA("C:\\", 0, info, sizeof(info), 0x4000 | 0x1); /* SYSICONINDEX|SMALLICON */
  fact("sysimagelist", list ? "1" : "0");
  void *desktop = 0;
  HRESULT hr = SHGetDesktopFolder(&desktop);
  fact_hr("desktop_folder", hr);
  fact_dec("desktop_folder_error", GetLastError());
  if (hr < 0 || !desktop) return;
  if (SHGetMalloc(&g_malloc) < 0) g_malloc = 0;
  /* The desktop's own file-system folder: GetDisplayNameOf(empty pidl, SHGDN_FORPARSING). */
  static const uint8_t empty[2] = {0, 0};
  struct strret name;
  char text[260];
  zero(&name, sizeof(name));
  hr = CALL(desktop, DISPLAY, display_fn)(desktop, empty, 0x8000, &name);
  strret_text(&name, empty, text, sizeof(text));
  fact("desktop_path", hr < 0 ? "" : text);
  void *drives = 0;
  hr = SHGetSpecialFolderLocation(0, 0x11, &drives); /* CSIDL_DRIVES */
  fact_hr("drives_location", hr);
  void *items = 0;
  int has_computer = 0;
  unsigned count = 0;
  hr = CALL(desktop, ENUM_OBJECTS, enum_objects_fn)(desktop, 0, 0x60, &items); /* FOLDERS|NONFOLDERS */
  fact_hr("desktop_enum", hr);
  while (hr >= 0 && items) {
    void *item = 0;
    ULONG got = 0;
    if (CALL(items, NEXT, next_fn)(items, 1, &item, &got) != 0 || !item) break;
    count++;
    DWORD attributes = 0xf0000000u;
    const void *one = item;
    CALL(desktop, ATTRIBUTES, attributes_fn)(desktop, 1, &one, &attributes);
    if (drives && (CALL(desktop, COMPARE, compare_fn)(desktop, 0, drives, item) & 0xffff) == 0) has_computer = 1;
    pidl_free(item);
  }
  if (items) CALL(items, RELEASE, release_fn)(items);
  fact_dec("desktop_items", count);
  fact("desktop_has_my_computer", has_computer ? "1" : "0");
  /* Expanding My Computer: its folders' parsing names (the drive roots). */
  put("drive_items=");
  void *computer = 0;
  if (drives && CALL(desktop, BIND, bind_fn)(desktop, drives, 0, &iid_shell_folder, &computer) >= 0 && computer) {
    items = 0;
    if (CALL(computer, ENUM_OBJECTS, enum_objects_fn)(computer, 0, 0x20, &items) >= 0 && items) {
      for (unsigned guard = 0; guard < 32; guard++) {
        void *item = 0;
        ULONG got = 0;
        if (CALL(items, NEXT, next_fn)(items, 1, &item, &got) != 0 || !item) break;
        zero(&name, sizeof(name));
        if (CALL(computer, DISPLAY, display_fn)(computer, item, 0x8000, &name) >= 0) {
          strret_text(&name, item, text, sizeof(text));
          put(text); put(";");
        }
        pidl_free(item);
      }
      CALL(items, RELEASE, release_fn)(items);
    }
    CALL(computer, RELEASE, release_fn)(computer);
  }
  put("\n");
  pidl_free(drives);
  CALL(desktop, RELEASE, release_fn)(desktop);
}

static void destination_checks(void) {
  DWORD key = 0, type = 0, bytes = 260;
  char value[260];
  value[0] = 0;
  if (!RegOpenKeyExA(0x80000002u, "Software\\Microsoft\\Windows\\CurrentVersion", 0, 0x20019, &key)) {
    if (RegQueryValueExA(key, "ProgramFilesDir", 0, &type, value, &bytes) || type != 1) value[0] = 0;
    RegCloseKey(key);
  }
  fact("program_files_dir", value);
  char folder[260];
  HRESULT hr = SHGetFolderPathA(0, 0x10, 0, 0, folder); /* CSIDL_DESKTOPDIRECTORY */
  fact_hr("folder_desktop_hr", hr);
  fact("folder_desktop", hr < 0 ? "" : folder);
  DWORD mask = GetLogicalDrives();
  put("logical_drives=0x"); put_hex(mask, 8); put("\n");
  char root[4];
  copy_text(root, sizeof(root), "A:\\");
  for (char d = 'A'; d <= 'Z'; d++) {
    root[0] = d;
    DWORD kind = GetDriveTypeA(root);
    if (d == 'C' || d == 'D' || d == 'Q') {
      char key_name[8];
      copy_text(key_name, sizeof(key_name), "drive_X");
      key_name[6] = d;
      fact_dec(key_name, kind);
    }
    if (!(mask & (1u << (d - 'A')))) continue;
    char label[64], fs[32];
    label[0] = fs[0] = 0;
    DWORD serial = 0, component = 0, flags = 0;
    BOOL ok = GetVolumeInformationA(root, label, sizeof(label), &serial, &component, &flags, fs, sizeof(fs));
    char letter[2];
    letter[0] = d; letter[1] = 0;
    put("volume_"); put(letter); put("=");
    put(ok ? "1" : "0"); put(","); put_dec(ok ? 0 : GetLastError()); put(","); put(fs); put("\n");
    if (d == 'C') {
      WIN32_FIND_DATAA found;
      HANDLE h = FindFirstFileA("C:\\*.*", &found);
      fact("find_root_C", h != K32_INVALID ? "1" : "0");
      if (h != K32_INVALID) FindClose(h);
    }
  }
  SetLastError(0);
  DWORD a = GetFileAttributesA("C:\\Program Files\\Starcraft");
  put("attr_missing="); put_hex(a, 8); put("\n");
  fact_dec("attr_missing_error", GetLastError());
  SetLastError(0);
  a = GetFileAttributesA("C:\\Program Files\\NoSuchFolder\\Starcraft");
  put("attr_missing_parent="); put_hex(a, 8); put("\n");
  fact_dec("attr_missing_parent_error", GetLastError());
  SetLastError(0);
  BOOL made = CreateDirectoryA("C:\\Program Files\\DirProbe\\Child", 0);
  fact("mkdir_child_first", made ? "1" : "0");
  fact_dec("mkdir_child_first_error", GetLastError());
  fact("mkdir_parent", CreateDirectoryA("C:\\Program Files\\DirProbe", 0) ? "1" : "0");
  fact("mkdir_child", CreateDirectoryA("C:\\Program Files\\DirProbe\\Child", 0) ? "1" : "0");
  SetLastError(0);
  made = CreateDirectoryA("C:\\Program Files\\DirProbe\\Child", 0);
  fact("mkdir_again", made ? "1" : "0");
  fact_dec("mkdir_again_error", GetLastError());
  RemoveDirectoryA("C:\\Program Files\\DirProbe\\Child");
  RemoveDirectoryA("C:\\Program Files\\DirProbe");
}

void W32API entry(void) {
  namespace_tree();
  destination_checks();
  char path[260];
  DWORD n = GetTempPathA(sizeof(path) - 16, path);
  DWORD status = 1;
  if (n && n < sizeof(path) - 16) {
    copy_text(path + n, sizeof(path) - n, path[n - 1] == '\\' ? "DIRPROBE.LOG" : "\\DIRPROBE.LOG");
    HANDLE h = CreateFileA(path, 0x40000000u, 0, 0, 2, 128, 0);
    if (h != K32_INVALID) {
      DWORD done = 0, at = 0;
      status = 0;
      while (!status && at < log_used) {
        DWORD n = log_used - at > 512 ? 512 : log_used - at;
        if (!WriteFile(h, log_text + at, n, &done, 0) || done != n) status = 1000 + GetLastError();
        at += n;
      }
      CloseHandle(h);
    }
  }
  ExitProcess(status);
}
