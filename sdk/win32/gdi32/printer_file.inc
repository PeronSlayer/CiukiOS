/* Win98 Print-to-File asks for a filename before publishing the spool job.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
IMPORT void *W32API LoadLibraryA(const char *);
IMPORT void *W32API GetProcAddress(void *,const char *);
static void *printer_user_proc(const char *name) {
  void *m=LoadLibraryA("user32.dll"); return m ? GetProcAddress(m,name) : 0;
}
static int printer_output_file(char filename[260]) {
  struct {
    DWORD size;
    void *owner,*instance;
    const char *filter;
    char *custom_filter;
    DWORD max_custom,index;
    char *file;
    DWORD max_file;
    char *title;
    DWORD max_title;
    const char *directory,*caption;
    DWORD flags;
    uint16_t offset,extension;
    const char *default_extension;
    intptr_t user;
    void *hook;
    const char *template;
  } dialog={0}; /* OPENFILENAME_SIZE_VERSION_400 on the PE32 target. */
  void *module=LoadLibraryA("comdlg32.dll");
  BOOL(W32API *save)(void *)=module ? GetProcAddress(module,"GetSaveFileNameA") : 0;
  DWORD(W32API *error)(void)=module ? GetProcAddress(module,"CommDlgExtendedError") : 0;
  if (!save) return fail(120);
  void *(W32API *active)(void)=printer_user_proc("GetActiveWindow");
  dialog.size=sizeof(dialog);dialog.owner=active ? active() : 0;
  dialog.filter="Printer files (*.prn)\0*.prn\0All files (*.*)\0*.*\0\0";
  dialog.index=1;dialog.file=filename;dialog.max_file=260;
  dialog.caption="Print to File";dialog.default_extension="prn";
  dialog.flags=0x8080e; /* Explorer, path exists, overwrite, hide RO, keep cwd. */
  if (!save(&dialog)) return fail(error && error() ? 87 : 1223);
  return *filename ? 1 : fail(87);
}
