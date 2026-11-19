/* w32crash: sdk/win32/imagehlp/path.c (Wine 10.0 dbghelp/imagehlp path
 * helpers) over a host stand-in of the KERNEL32 calls it makes. The tree is
 * a real directory; "\\" maps to "/" and FindFirstFileW lists "." and ".."
 * first, as FAT and the CiukiOS kernel do.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _DEFAULT_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef void *HANDLE;
typedef int BOOL;
typedef uint32_t DWORD;
typedef uint16_t WCHAR;
#define INVALID ((HANDLE)(intptr_t)-1)
struct find_data_w {
  DWORD dwFileAttributes, times[6], nFileSizeHigh, nFileSizeLow, r0, r1;
  WCHAR cFileName[260], cAlternateFileName[14];
};
struct api_version { uint16_t MajorVersion, MinorVersion, Revision, Reserved; };
struct list_entry { struct list_entry *next, *prev; };
struct loaded_image {
  char *ModuleName; HANDLE hFile; uint8_t *MappedAddress; void *FileHeader, *LastRvaSection;
  DWORD NumberOfSections; void *Sections; DWORD Characteristics;
  uint8_t fSystemImage, fDOSImage, fReadOnly, Version; struct list_entry Links; DWORD SizeOfImage;
};

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static DWORD last_error;
void SetLastError(DWORD e) { last_error = e; }
DWORD GetLastError(void) { return last_error; }
static void host_path(const char *in, char *out) {
  size_t i = 0;
  for (; in[i] && i < 1023; i++) out[i] = in[i] == '\\' ? '/' : in[i];
  out[i] = 0;
}
static void narrow(const WCHAR *in, char *out) {
  size_t i = 0;
  for (; in[i] && i < 1023; i++) out[i] = (char)in[i];
  out[i] = 0;
}
int MultiByteToWideChar(DWORD cp, DWORD f, const char *s, int n, WCHAR *d, int cap) {
  (void)cp; (void)f; (void)n;
  int i = 0;
  for (; s[i] && i < cap - 1; i++) d[i] = (uint8_t)s[i];
  d[i] = 0;
  return i + 1;
}
int WideCharToMultiByte(DWORD cp, DWORD f, const WCHAR *s, int n, char *d, int cap, const char *x, BOOL *y) {
  (void)cp; (void)f; (void)n; (void)x; (void)y;
  int i = 0;
  for (; s[i] && i < cap - 1; i++) d[i] = (char)s[i];
  d[i] = 0;
  return i + 1;
}
struct finder { DIR *dir; char base[1024]; int dots; };
static int fill(struct finder *f, struct find_data_w *fd) {
  const char *name;
  char full[2048];
  if (f->dots < 2) name = f->dots++ ? ".." : ".";
  else {
    struct dirent *e;
    do e = readdir(f->dir); while (e && (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")));
    if (!e) return 0;
    name = e->d_name;
  }
  memset(fd, 0, sizeof(*fd));
  snprintf(full, sizeof(full), "%s/%s", f->base, name);
  struct stat st;
  if (!stat(full, &st) && S_ISDIR(st.st_mode)) fd->dwFileAttributes = 0x10;
  for (size_t i = 0; name[i] && i < 259; i++) fd->cFileName[i] = (uint8_t)name[i];
  return 1;
}
HANDLE FindFirstFileW(const WCHAR *pattern, struct find_data_w *fd) {
  char p[1024], h[1024];
  narrow(pattern, p);
  host_path(p, h);
  char *star = strrchr(h, '/');
  if (!star || strcmp(star + 1, "*.*")) { last_error = 2; return INVALID; }
  *star = 0;
  struct finder *f = calloc(1, sizeof(*f));
  strcpy(f->base, h);
  f->dir = opendir(h);
  if (!f->dir) { free(f); last_error = 3; return INVALID; }
  fill(f, fd);
  return f;
}
BOOL FindNextFileW(HANDLE h, struct find_data_w *fd) {
  if (!fill(h, fd)) { last_error = 18; return 0; }
  return 1;
}
BOOL FindClose(HANDLE h) { struct finder *f = h; closedir(f->dir); free(f); return 1; }
BOOL CreateDirectoryA(const char *path, void *sa) {
  (void)sa;
  char h[1024];
  host_path(path, h);
  if (!mkdir(h, 0700)) return 1;
  last_error = errno == EEXIST ? 183 : 3;
  return 0;
}
HANDLE CreateFileA(const char *name, DWORD a, DWORD s, void *sa, DWORD d, DWORD f, HANDLE t) {
  (void)a; (void)s; (void)sa; (void)d; (void)f; (void)t;
  char h[1024];
  host_path(name, h);
  int fd = open(h, O_RDONLY);
  if (fd < 0) { last_error = 2; return INVALID; }
  return (HANDLE)(intptr_t)(fd + 1);
}
HANDLE CreateFileW(const WCHAR *name, DWORD a, DWORD s, void *sa, DWORD d, DWORD f, HANDLE t) {
  char n[1024];
  narrow(name, n);
  return CreateFileA(n, a, s, sa, d, f, t);
}
DWORD SearchPathA(const char *path, const char *name, const char *ext, DWORD cap, char *out, char **part) {
  (void)ext; (void)part;
  char full[2048], h[2048];
  snprintf(full, sizeof(full), "%s\\%s", path ? path : ".", name);
  host_path(full, h);
  if (access(h, F_OK) || strlen(full) >= cap) { last_error = 2; return 0; }
  strcpy(out, full);
  return (DWORD)strlen(full);
}
DWORD SearchPathW(const WCHAR *path, const WCHAR *name, const WCHAR *ext, DWORD cap, WCHAR *out, WCHAR **part) {
  (void)path; (void)name; (void)ext; (void)cap; (void)out; (void)part;
  return 0;
}
void GetSystemTime(void *t) { memset(t, 0, 16); ((uint16_t *)t)[0] = 1998; }
BOOL SystemTimeToFileTime(const void *t, void *ft) { (void)t; memset(ft, 0x11, 8); return 1; }
static int touched;
BOOL SetFileTime(HANDLE h, const void *c, const void *a, const void *w) {
  (void)h; touched = !c && !a && w && ((const uint8_t *)w)[0] == 0x11; return 1;
}
HANDLE GetProcessHeap(void) { return (HANDLE)1; }
void *HeapAlloc(HANDLE h, DWORD f, size_t n) { (void)h; (void)f; return malloc(n); }
BOOL HeapFree(HANDLE h, DWORD f, void *p) { (void)h; (void)f; free(p); return 1; }
static int mapped;
BOOL MapAndLoad(const char *name, const char *path, struct loaded_image *image, BOOL dll, BOOL ro) {
  (void)path; (void)dll; (void)ro;
  if (strcmp(name, "present.dll")) { last_error = 2; return 0; }
  memset(image, 0, sizeof(*image));
  image->ModuleName = strdup(name);
  mapped++;
  return 1;
}
BOOL UnMapAndLoad(struct loaded_image *image) { free(image->ModuleName); mapped--; return 1; }

BOOL SearchTreeForFile(const char *, const char *, char *);
BOOL MakeSureDirectoryPathExists(const char *);
BOOL SymMatchFileName(const char *, const char *, char **, char **);
struct api_version *ImagehlpApiVersion(void);
struct api_version *ImagehlpApiVersionEx(struct api_version *);
BOOL TouchFileTimes(HANDLE, void *);
struct loaded_image *ImageLoad(const char *, const char *);
BOOL ImageUnload(struct loaded_image *);
HANDLE FindExecutableImage(const char *, const char *, char *);
HANDLE FindDebugInfoFileEx(const char *, const char *, char *, void *, void *);

static void touch(const char *path) { FILE *f = fopen(path, "w"); if (f) fclose(f); }

int main(int argc, char **argv) {
  if (argc != 2) return 2;
  const char *root = argv[1];
  char p[2048], buffer[260], win[1024];
  /* A tree whose first subdirectory is empty and whose match is two levels down. */
  snprintf(p, sizeof(p), "%s/Desktop", root); mkdir(p, 0700);
  snprintf(p, sizeof(p), "%s/System", root); mkdir(p, 0700);
  snprintf(p, sizeof(p), "%s/System/Macromed", root); mkdir(p, 0700);
  snprintf(p, sizeof(p), "%s/System/Macromed/SWFLASH.OCX", root); touch(p);
  snprintf(p, sizeof(p), "%s/readme.txt", root); touch(p);
  snprintf(win, sizeof(win), "%s", root);
  for (char *c = win; *c; c++) if (*c == '/') *c = '\\';

  /* SearchTreeForFile: depth first, case-insensitive leaf match, full path back. */
  memset(buffer, 0, sizeof(buffer));
  CHECK(SearchTreeForFile(win, "swflash.ocx", buffer));
  snprintf(p, sizeof(p), "%s\\System\\Macromed\\SWFLASH.OCX", win);
  CHECK(!strcmp(buffer, p));
  CHECK(SearchTreeForFile(win, "README.TXT", buffer));
  CHECK(!SearchTreeForFile(win, "absent.ocx", buffer));
  /* Wine's SymMatchFileName compares trailing characters only, so a name that
   * ends the file's name matches too (upstream behaviour, kept as ported). */
  CHECK(SearchTreeForFile(win, "flash.ocx", buffer));
  snprintf(p, sizeof(p), "%s\\absent", win);
  CHECK(!SearchTreeForFile(p, "swflash.ocx", buffer));
  CHECK(!SearchTreeForFile("", "swflash.ocx", buffer));

  /* SymMatchFileName: the trailing components match, separators equal. */
  char *fs, *ms;
  CHECK(SymMatchFileName("C:\\WINDOWS\\System\\B.TXT", "system/b.txt", &fs, &ms));
  CHECK(!SymMatchFileName("C:\\a\\b.txt", "c.txt", &fs, &ms) && *fs == 'b' && *ms == 'c');

  /* MakeSureDirectoryPathExists: every component ending in "\\"; existing ones are fine;
   * the last error is cleared when the last call found an existing directory. */
  snprintf(p, sizeof(p), "%s\\Install\\Data\\Levels\\", win);
  CHECK(MakeSureDirectoryPathExists(p));
  snprintf(p, sizeof(p), "%s/Install/Data/Levels", root);
  struct stat st;
  CHECK(!stat(p, &st) && S_ISDIR(st.st_mode));
  snprintf(p, sizeof(p), "%s\\Install\\Data\\Levels\\", win);
  last_error = 99;
  CHECK(MakeSureDirectoryPathExists(p) && last_error == 0);
  snprintf(p, sizeof(p), "%s\\Install\\Maps\\level.map", win);   /* the leaf is a file name */
  CHECK(MakeSureDirectoryPathExists(p));
  snprintf(p, sizeof(p), "%s/Install/Maps/level.map", root);
  CHECK(stat(p, &st));
  snprintf(p, sizeof(p), "%s/Install/Maps", root);
  CHECK(!stat(p, &st) && S_ISDIR(st.st_mode));

  /* Versions, TouchFileTimes, ImageLoad/ImageUnload bookkeeping, FindExecutableImage. */
  struct api_version *v = ImagehlpApiVersion(), mine = {0};
  CHECK(v->MajorVersion == 4 && v->MinorVersion == 0 && v->Revision == 2);
  CHECK(ImagehlpApiVersionEx(&mine) == &mine && mine.MajorVersion == 4 && !ImagehlpApiVersionEx(0));
  CHECK(TouchFileTimes((HANDLE)5, 0) && touched);
  struct loaded_image *image = ImageLoad("present.dll", 0);
  CHECK(image && mapped == 1 && !ImageLoad("absent.dll", 0));
  struct loaded_image stranger = {0};
  last_error = 0;
  CHECK(!ImageUnload(&stranger) && last_error == 87);
  CHECK(ImageUnload(image) && mapped == 0);
  char found[260];
  HANDLE h = FindExecutableImage("readme.txt", win, found);
  CHECK(h && h != INVALID);
  CHECK(!FindExecutableImage("absent.exe", win, found));
  CHECK(!FindDebugInfoFileEx("a.dbg", win, found, 0, 0));
  if (h && h != INVALID) close((int)(intptr_t)h - 1);
  if (failures) return 1;
  puts("imagehlp path: SearchTreeForFile, SymMatchFileName, MakeSureDirectoryPathExists, versions, TouchFileTimes, ImageLoad/ImageUnload, FindExecutableImage PASS");
  return 0;
}
