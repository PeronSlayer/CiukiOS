/* Public CreateProcess A/W argument preparation. Search/publication is
 * kernel-owned. SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include "trace_checkpoint.h"
#include "../../../src/shared/w32_image_search.h"
struct startup_a {
  DWORD size;
  char *reserved, *desktop, *title;
  DWORD x, y, width, height, chars_x, chars_y, fill, flags;
  uint16_t show, reserved_bytes;
  uint8_t *reserved2;
  HANDLE input, output, error;
};
struct process_info {
  HANDLE process, thread;
  DWORD pid, tid;
};
extern BOOL k32_console_child(DWORD) __attribute__((weak));
extern BOOL k32_console_active(void) __attribute__((weak));
extern HANDLE W32API GetStdHandle(DWORD) __attribute__((weak));
extern int k32_native_std(HANDLE) __attribute__((weak));
extern int k32_native_inheritable(HANDLE) __attribute__((weak));
extern char *W32API GetCommandLineA(void);
extern char *W32API GetEnvironmentStringsA(void);
extern BOOL W32API FreeEnvironmentStringsA(char *);
BOOL W32API CreateProcessA(const char *application, char *command,
                           SECURITY_ATTRIBUTES *ps, SECURITY_ATTRIBUTES *ts,
                           BOOL inherit, DWORD flags, void *environment,
                           const char *directory, struct startup_a *startup,
                           struct process_info *out) {
  (void)ps;
  (void)ts;
  /* fx-installers: STARTUPINFO.cb is not validated by Windows (Wine
   * kernelbase CreateProcessInternalW reads the fields as given), and
   * Windows 98 has one desktop, so lpDesktop ("WinSta0\\Default" from
   * launchers written for NT) is ignored rather than refused. */
  if (!startup || !out || (!application && !command)) {
    SetLastError(87);
    return 0;
  }
  k32_trace_before("CreateProcessA",flags);
  char module[260], path[778], cwd[778];
  const char *module_start = 0, *module_end = 0;
  if (application) {
    if (!w32_copy_string(module, sizeof(module), application)) {
      SetLastError(206);
      return 0;
    }
  } else {
    /* fx-instacc round 4: the shared module-token rule
     * (src/shared/w32_image_search.h), which the REGISTRY broker's restart
     * journals apply too when they bind a RunOnce command's image. */
    const char *start, *end;
    int quoted;
    (void)w32_command_token(command, &start, &end, &quoted);
    DWORD n = (DWORD)(end - start);
    if (n + 1 >= sizeof(module)) {
      SetLastError(206);
      return 0;
    }
    if (!quoted)
      module_start = start;
    w32_copy(module, start, n);
    module[n] = 0;
    module_end = end;
    if (!n) {
      SetLastError(2);
      return 0;
    }
  }
  if (!k32_path(module, path) || (directory && !k32_path(directory, cwd)))
    return 0;
  char *owned = 0, *env = environment;
  if (!env) {
    owned = GetEnvironmentStringsA();
    if (!owned)
      return 0;
    env = owned;
  }
  if ((flags & 0x400) && environment) {
    const WCHAR *wide=environment;
    DWORD chars=0;
    while (chars<32767 && (wide[chars] || wide[chars+1])) chars++;
    if (chars==32767) { SetLastError(87); return 0; }
    chars+=2;
    owned=k32_alloc(chars);
    if (!owned) { SetLastError(8); return 0; }
    BOOL used=0;
    if (!WideCharToMultiByte(1252,0,wide,(int)chars,owned,(int)chars,0,&used) || used) {
      k32_free(owned,chars);SetLastError(1113);return 0;
    }
    env=owned;
  }
  DWORD bytes=0;
  while (bytes<32767 && env[bytes]) {
    while (bytes<32767 && env[bytes]) bytes++;
    bytes++;
  }
  bytes++;
  if (bytes<2) bytes=2;
  if (bytes>32768) {
    if (owned) { if ((flags&0x400) && environment) k32_free(owned,bytes); else FreeEnvironmentStringsA(owned); }
    SetLastError(87);return 0;
  }
  int unicode_owned=(flags&0x400) && environment;
  flags&=~0x400u;
  struct ciuki_w32_startup wire = {.x = startup->x,
                                   .y = startup->y,
                                   .width = startup->width,
                                   .height = startup->height,
                                   .chars_x = startup->chars_x,
                                   .chars_y = startup->chars_y,
                                   .fill = startup->fill,
                                   .flags = startup->flags,
                                   .show = startup->show,
                                   .input = K32_PTR(startup->input),
                                   .output = K32_PTR(startup->output),
                                   .error = K32_PTR(startup->error),
                                   .title = K32_PTR(startup->title)};
  /* fx-oopcom: neither CREATE_NEW_CONSOLE (0x10) nor DETACHED_PROCESS (0x8)
   * children share the caller's console (Microsoft Learn, Process Creation
   * Flags; Wine 10.0 dlls/kernelbase/process.c create_process_params).
   * fx-followups8: nor does a CREATE_NO_WINDOW (0x08000000) child, which gets
   * a console of its own that has no window; a DETACHED_PROCESS child gets
   * none (w32_core.h W32_STARTF_NO_CONSOLE). CREATE_NEW_CONSOLE wins over
   * both, and DETACHED over NO_WINDOW, as in Wine. The caller's own bits
   * 0x60000000 never reach the child: they are private to this hand-over. */
  wire.flags &= ~W32_STARTF_CONSOLE_PRIVATE;
  if (!(flags & 0x10u)) {
    if (flags & 0x8u) wire.flags |= W32_STARTF_NO_CONSOLE;
    else if (flags & 0x08000000u) wire.flags |= W32_STARTF_NO_WINDOW;
  }
  BOOL console_inherit=k32_console_child && k32_console_active && k32_console_active() && !(flags&0x08000018u);
  int inherit_std=0;
  if(console_inherit && inherit && !(wire.flags&0x100u) && GetStdHandle){
    wire.flags|=0x100u;
    wire.input=K32_PTR(GetStdHandle(STD_INPUT_HANDLE));
    wire.output=K32_PTR(GetStdHandle(STD_OUTPUT_HANDLE));
    wire.error=K32_PTR(GetStdHandle(STD_ERROR_HANDLE));
  }
  /* fx-bc-ax8: standard handles on native descriptors (the Terminal's
   * pipes, CreatePipe). A child without its own standard handles and without
   * a new console shares them, as console children share the parent's
   * console; explicit STARTF_USESTDHANDLES handles that are descriptors
   * become the child's descriptors 0-2 (bInheritHandles, as on Windows). */
  uint32_t std_map = 0;
  if (k32_native_std && GetStdHandle && !console_inherit && !(wire.flags & 0x100u) && !(flags & 0x18u)) {
    HANDLE std[3] = {GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE)};
    if (k32_native_std(std[0]) >= 0 || k32_native_std(std[1]) >= 0 || k32_native_std(std[2]) >= 0) {
      wire.flags |= 0x100u;
      wire.input = K32_PTR(std[0]); wire.output = K32_PTR(std[1]); wire.error = K32_PTR(std[2]);
      inherit_std = 1;
    }
  }
  if (k32_native_std && (wire.flags & 0x100u) && (inherit || inherit_std)) {
    uint32_t *slot[3] = {&wire.input, &wire.output, &wire.error};
    uint32_t mapped = 0;
    std_map = W32_SPAWN_STD_MAP;
    for (unsigned target = 0; target < 3; target++) {
      int fd = k32_native_std((HANDLE)(uintptr_t)*slot[target]);
      uint32_t source = W32_SPAWN_STD_NONE;
      /* Only an inheritable handle reaches the child (Windows: the child's
       * handle is otherwise invalid); its descriptor becomes the target. */
      if (fd >= 0 && k32_native_inheritable && k32_native_inheritable((HANDLE)(uintptr_t)*slot[target]) == 1) {
        source = (uint32_t)fd; *slot[target] = W32_NATIVE_STD_HANDLE(target); mapped = 1;
      } else if (fd >= 0) *slot[target] = 0;
      std_map |= source << (8u + 8u * target);
    }
    if (!mapped) std_map = 0;
  }
  struct ciuki_w32_spawn_args a = {
      .image = K32_PTR(path),
      .startup = K32_PTR(&wire),
      /* fx-instacc round 5 (D9): lpApplicationName is opened exactly as
       * named (no search, no default extension), not searched as the
       * NULL-application module token is. */
      .handle_flags = (ps && ps->inherit ? 1 : 0) | (ts && ts->inherit ? 2 : 0) | std_map |
                      (application ? W32_SPAWN_EXPLICIT_IMAGE : 0),
      .command = K32_PTR(command ? command : module),
      .directory = directory ? K32_PTR(cwd) : 0,
      .environment = K32_PTR(env),
      .environment_bytes = bytes,
      .inherit = !!inherit,
      .flags = flags | (console_inherit ? 4u : 0u)};
  a.header = K32_HEADER(W32_PROCESS, a);
  int32_t status;
  /* fx-inst-engines: an unquoted command line whose image is found only
   * after a split at a space ("C:\\Program Files\\X\\uninst.exe") reaches the
   * child with that name quoted, the rest unchanged: Wine 10.0
   * dlls/kernelbase/process.c get_file_name ("build a new command-line with
   * quotes" when the first word was not the file), so the child's argv[0] is
   * the whole path. Gentee's uninstaller, registered as a bare path with a
   * space, reads its log name from argv[1]. */
  char *quoted = 0;
  DWORD quoted_bytes = 0;
  for (;;) {
    status = w32_ciuki_call(&a, sizeof(a));
    if(!status && a.error==120 && console_inherit && !(flags&4u)){console_inherit=0;a.flags=flags;a.error=0;continue;}
    if (status || (a.error != 2 && a.error != 3) || !module_start)
      break;
    const char *q = module_end;
    if (!w32_command_extend(&q, 0))
      break;
    DWORD n = (DWORD)(q - module_start);
    if (n >= sizeof(module)) {
      a.error = 206;
      break;
    }
    w32_copy(module, module_start, n);
    module[n] = 0;
    module_end = q;
    if (!k32_path(module, path)) {
      if (owned) { if (unicode_owned) k32_free(owned,bytes); else FreeEnvironmentStringsA(owned); }
      if (quoted) k32_free(quoted, quoted_bytes);
      return 0;
    }
    if (!quoted) {
      DWORD length = 0;
      while (command[length]) length++;
      quoted_bytes = length + 3;
      quoted = k32_alloc(quoted_bytes);
      if (!quoted) {
        a.error = 8;
        break;
      }
    }
    /* fx-instacc round 5 (D8): the shared rule, also applied by the
     * REGISTRY broker to the RunOnce commands it hands over with their
     * bound image (src/shared/w32_image_search.h w32_command_quote). */
    if (w32_command_quote(module_start, n, module_end, quoted, quoted_bytes)) {
      a.error = 206;
      break;
    }
    a.command = K32_PTR(quoted);
    a.error = 0;
  }
  if (quoted) k32_free(quoted, quoted_bytes);
  if (owned) { if (unicode_owned) k32_free(owned,bytes); else FreeEnvironmentStringsA(owned); }
  if (!k32_status(status))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  if(console_inherit){
    BOOL attached=k32_console_child(a.pid);
    if(attached && !(flags&4u)){
      struct ciuki_w32_context_args resume={.header={1,sizeof(resume),W32_CONTEXT,0},.action=W32_CTX_RESUME,.thread=a.thread_handle};
      attached=k32_status(w32_ciuki_call(&resume,sizeof(resume)));
      if(attached&&resume.error){SetLastError(resume.error);attached=0;}
    }
    if(!attached){
      DWORD error=GetLastError();
      struct ciuki_w32_system_args stop={.header={1,sizeof(stop),W32_SYSTEM,0},.action=W32_S_TERMINATE_PROCESS,.handle=a.process_handle,.value=0xc0000142u};
      w32_ciuki_call(&stop,sizeof(stop));CloseHandle((HANDLE)(uintptr_t)a.process_handle);CloseHandle((HANDLE)(uintptr_t)a.thread_handle);SetLastError(error);return 0;
    }
  }
  *out =
      (struct process_info){(HANDLE)(uintptr_t)a.process_handle,
                            (HANDLE)(uintptr_t)a.thread_handle, a.pid, a.tid};
  return 1;
}
void W32API GetStartupInfoA(struct startup_a *out) {
  if (!out)
    return;
  struct w32_process_parameters *p =
      NtCurrentTeb()->ProcessEnvironmentBlock->ProcessParameters;
  struct startup_a s = {.size = sizeof(s),
                        .x = p->StartingX,
                        .y = p->StartingY,
                        .width = p->CountX,
                        .height = p->CountY,
                        .chars_x = p->CountCharsX,
                        .chars_y = p->CountCharsY,
                        .fill = p->FillAttribute,
                        .flags = p->WindowFlags,
                        .show = (uint16_t)p->ShowWindowFlags,
                        .input = p->StandardInput,
                        .output = p->StandardOutput,
                        .error = p->StandardError};
  *out = s;
}
/* The pointer and scalar layout is the same in STARTUPINFOA/W. Only the
 * string pointers below are Unicode in the wide form. */
void W32API GetStartupInfoW(struct startup_a *out) {
  if (!out) return;
  GetStartupInfoA(out);
  struct w32_process_parameters *p =
      NtCurrentTeb()->ProcessEnvironmentBlock->ProcessParameters;
  out->desktop = (char *)p->DesktopInfo.Buffer;
  out->title = (char *)p->WindowTitle.Buffer;
}

/* fx-installcompat: WinExec and LoadModule return once the child is ready
 * for input. Microsoft Learn, WinExec: "The WinExec function returns when the
 * started process calls the GetMessage function or a time-out limit is
 * reached"; Wine 10.0 dlls/kernel32/process.c (WinExec, LoadModule,
 * wait_input_idle) waits up to 30 seconds through USER's WaitForInputIdle
 * when user32 is loaded in the caller. Installers and autorun launchers
 * look for the child's window or start a DDE conversation right after
 * the call. A console child answers at once (ERROR_NOT_GUI_PROCESS); a
 * GUI-subsystem child that has not created its message queue yet is not idle:
 * the wait goes on until its first GetMessage, PeekMessage or WaitMessage
 * with nothing pending, its exit or the 30 seconds (fx-inst-acceptance;
 * Windows 95/98 WinExec waits for the first GetMessage). */
/* Weak for the hosted kernel32 harnesses that link only this unit's peers. */
extern HANDLE W32API GetModuleHandleA(const char *) __attribute__((weak));
extern void *W32API GetProcAddress(HANDLE, const char *) __attribute__((weak));
static void wait_input_idle(HANDLE process) {
  HANDLE user = GetModuleHandleA && GetProcAddress ? GetModuleHandleA("user32.dll") : 0;
  DWORD(W32API * wait)(HANDLE, DWORD) =
      user ? (DWORD(W32API *)(HANDLE, DWORD))GetProcAddress(user, "WaitForInputIdle") : 0;
  if (wait) {
    DWORD error = GetLastError();
    wait(process, 30000);
    SetLastError(error);
  }
}
static DWORD started(struct process_info *info) {
  wait_input_idle(info->process);
  CloseHandle(info->process);
  CloseHandle(info->thread);
  return 33;
}
DWORD W32API WinExec(const char *command, unsigned show) {
  struct startup_a startup = {
      .size = sizeof(startup), .flags = 1, .show = (uint16_t)show};
  struct process_info info;
  if (!CreateProcessA(0, (char *)command, 0, 0, 0, 0, 0, 0, &startup, &info)) {
    DWORD error = GetLastError();
    return error < 32 ? error : 11;
  }
  return started(&info);
}
/* fx-installcompat: LoadModule (Microsoft Learn: "provided only for
 * compatibility with 16-bit versions of Windows"; LOADPARMS32 = environment,
 * Pascal-style command tail with its length byte, two-WORD show block,
 * reserved; a name without a path is searched in the CreateProcess order).
 * Wine 10.0 dlls/kernel32/process.c: the module is the first match of the
 * CreateProcess search with ".exe", then the name as given; the command line
 * is that name, a space and the tail; the show command applies when given.
 * The resolved name is quoted so a long name with spaces stays one token
 * (our CreateProcess takes the module from lpApplicationName either way). */
struct load_parameters {
  void *environment;
  const uint8_t *tail;
  const uint16_t *show;
  DWORD reserved;
};
extern DWORD W32API SearchPathA(const char *, const char *, const char *, DWORD,
                                char *, char **) __attribute__((weak));
DWORD W32API LoadModule(const char *name, void *block) {
  const struct load_parameters *parameters = block;
  if (!name)
    return 2;
  if (!parameters || !parameters->tail)
    return 87;
  if (!SearchPathA)
    return 2;
  char file[260];
  DWORD n = SearchPathA(0, name, ".exe", sizeof(file), file, 0);
  if (!n || n >= sizeof(file))
    n = SearchPathA(0, name, 0, sizeof(file), file, 0);
  if (!n || n >= sizeof(file)) {
    DWORD error = n ? 206 : GetLastError();
    return error && error < 32 ? error : 2;
  }
  DWORD length = parameters->tail[0];
  char command[sizeof(file) + 256 + 4];
  command[0] = '"';
  w32_copy(command + 1, file, n);
  command[n + 1] = '"';
  command[n + 2] = ' ';
  w32_copy(command + n + 3, parameters->tail + 1, length);
  command[n + 3 + length] = 0;
  struct startup_a startup = {.size = sizeof(startup)};
  if (parameters->show) {
    startup.flags = 1;
    startup.show = parameters->show[1];
  }
  struct process_info info;
  DWORD result;
  if (CreateProcessA(file, command, 0, 0, 0, 0, parameters->environment, 0,
                     &startup, &info))
    result = started(&info);
  else {
    result = GetLastError();
    if (result >= 32)
      result = 11;
  }
  return result;
}
