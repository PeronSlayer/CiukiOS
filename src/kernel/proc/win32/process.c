/* CreateProcess image search and private preparation/publication transaction.
 * The command line is copied as one string for a Win32 child; a native
 * (ELF) child gets it split into argv (native_arguments).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/files.h>
#include <ciuki/desktop.h>
#include <ciuki/kernel.h>
#include <ciuki/security.h>
#include <ciuki/w32_core.h>
#include <ciuki/w32_objects.h>
extern uint32_t w32_native_path(struct process *, const char *, char *, char *);
static int process_string(uint32_t va, char *out, unsigned cap) {
  if (!va)
    return -EINVAL;
  for (unsigned i = 0; i < cap; i++) {
    if (va > UINT32_MAX - i || copy_from_user(out + i, va + i, 1))
      return -EFAULT;
    if (!out[i])
      return 0;
  }
  return -ENAMETOOLONG;
}
/* fx-instacc round 4 (finding 4): the search order and the ACP conversion
 * of PATH live in src/shared/w32_image_search.h, shared with kernel32's
 * module token and the REGISTRY broker's restart journals (which bind the
 * image a RunOnce launch opens). Unchanged order and errors. */
#define W32_IMAGE_PATH_BYTES FS_PATH_BYTES
#include "../../../shared/w32_image_search.h"
static int ansi_utf8(const char *text,unsigned n,char *out,unsigned cap) {
  return w32_acp_utf8(text,n,out,cap);
}
/* fx-installcompat: the image a search found is named by its fully
 * qualified drive path, completed in the parent's context where the search
 * opened it. Windows does the same: CreateProcess searches "the current
 * directory for the parent process", and "the operating system may prepend
 * a fully qualified path to an executable name that is provided without a
 * fully qualified path" (Microsoft Learn, CreateProcessA); GetModuleFileNameA
 * "retrieves the fully qualified path for the file".
 * The resolved name becomes the child's image path (PEB ImagePathName,
 * GetModuleFileName, the next CreateProcess "directory from which the
 * application loaded", the IS5 bootstrap's sibling probes and the Win16
 * host's application directory), all read in the child's own current
 * directory, which lpCurrentDirectory may have changed. A relative name
 * would then name another file or none: Worms Armageddon's CD SETUP.EXE runs
 * "install.exe" with lpCurrentDirectory INSTALL\. Drive-qualified names and
 * the builtin native namespace ("/System/...", a single leading slash) are
 * already absolute and stay verbatim; a name the path service cannot
 * complete keeps the searched spelling, as before. */
static void qualified_image(struct process *p, char *resolved) {
  if (resolved[0] && resolved[1] == ':' && (resolved[2] == '\\' || resolved[2] == '/'))
    return;
  if (resolved[0] == '/' && resolved[1] != '/' && resolved[1] != '\\')
    return;
  if ((resolved[0] == '\\' || resolved[0] == '/') && (resolved[1] == '\\' || resolved[1] == '/'))
    return; /* UNC: already qualified */
  char *native = w32_alloc(CIUKI_PATH_MAX + FS_PATH_BYTES);
  if (!native)
    return;
  char *full = native + CIUKI_PATH_MAX;
  if (!w32_native_path(p, resolved, native, full) && full[0] && strlen(full) < FS_PATH_BYTES)
    memcpy(resolved, full, strlen(full) + 1);
  w32_free(native, CIUKI_PATH_MAX + FS_PATH_BYTES);
}
static int executable(struct process *p, const char *image, const char *env,
                      char *resolved, struct ciuki_file *file, bool exact) {
  /* fx-inst-engines: a CiukiOS native program ("/Programs/ciuknote", the
   * builtin namespace of qualified_image, a single leading slash) has no
   * extension. The file associations name them (apps/w32srv/defaults.c:
   * txtfile "/Programs/ciuknote" "%1"), so ShellExecute of a readme from a
   * Win32 setup reaches here; the name as given is tried before the Windows
   * rule's ".exe", which would name a file that does not exist. The
   * application directory is the parent's image directory, then the
   * parent's current directory, the Windows directories and PATH. */
  const char *path = 0;
  for (const char *v = env; *v; v += strlen(v) + 1)
    if ((v[0] == 'P' || v[0] == 'p') && (v[1] == 'A' || v[1] == 'a') &&
        (v[2] == 'T' || v[2] == 't') && (v[3] == 'H' || v[3] == 'h') &&
        v[4] == '=') {
      path = v + 5;
      break;
    }
  struct w32_image_search *search = w32_alloc(sizeof(*search));
  if (!search)
    return -ENOMEM;
  /* fx-instacc round 5 (D9): lpApplicationName (kernel32's
   * W32_SPAWN_EXPLICIT_IMAGE) names the image exactly: no default extension,
   * no search; a relative name opens in the caller's current directory. */
  int e = exact ? w32_image_begin_exact(search, image)
                : w32_image_begin(search, image, p->w32_source_name, path);
  if (e) {
    w32_free(search, sizeof(*search));
    return e;
  }
  e = -ENOENT;
  for (;;) {
    int r = w32_image_next(search, resolved, FS_PATH_BYTES);
    if (r < 0) { e = r; break; }
    if (!r) break;
    e = w32_loader_exec_open(p, resolved, file); /* fx-dllcache2 */
    if (e != -ENOENT && e != -ENOTDIR)
      break;
  }
  w32_free(search, sizeof(*search));
  return e;
}
/* fx-inst-engines: the arguments of a native (ELF) child started through
 * CreateProcess. A Win32 caller passes one command line; a native program
 * reads argv. The first token (the image as the caller spelled it) is
 * skipped, the rest is split by the Microsoft C runtime rules that
 * CommandLineToArgvW documents (Microsoft Learn, "Parsing C command-line
 * arguments": white space separates, double quotes group, 2n backslashes
 * before a quote give n and open/close the group, 2n+1 give n and a literal
 * quote, other backslashes are literal). Each argument is converted from the
 * ANSI code page (CP1252, ansi_utf8 as for PATH) to UTF-8, and one that is a drive
 * path ("C:\\...") becomes the native path the program opens, as the
 * desktop's own launcher passes native paths. Before, the child got only its
 * image name: "/Programs/ciuknote" "C:\\...\\readme.txt" opened no file. */
static int native_arguments(struct process *p, const char *command,
                            struct proc_strings *strings) {
  char *buffer = w32_alloc(32768 * 4 + FS_PATH_BYTES + CIUKI_PATH_MAX);
  if (!buffer)
    return -ENOMEM;
  char *arg = buffer, *utf8 = buffer + 32768, *full = utf8 + 32768 * 3,
       *native = full + FS_PATH_BYTES;
  const char *q = command;
  while (*q == ' ' || *q == '\t')
    q++;
  if (*q == '"') {
    q++;
    while (*q && *q != '"')
      q++;
    if (*q)
      q++;
  } else
    while (*q && *q != ' ' && *q != '\t')
      q++;
  int err = 0;
  for (;;) {
    while (*q == ' ' || *q == '\t')
      q++;
    if (!*q)
      break;
    unsigned at = 0;
    bool quoted = false;
    while (*q && (quoted || (*q != ' ' && *q != '\t'))) {
      unsigned slashes = 0;
      while (*q == '\\') {
        slashes++;
        q++;
      }
      if (*q == '"') {
        for (unsigned i = 0; i < slashes / 2 && at < 32767; i++)
          arg[at++] = '\\';
        if (slashes & 1) {
          if (at < 32767)
            arg[at++] = '"';
        } else if (quoted && q[1] == '"') {
          if (at < 32767)
            arg[at++] = '"';
          q++;
        } else
          quoted = !quoted;
        q++;
        continue;
      }
      for (unsigned i = 0; i < slashes && at < 32767; i++)
        arg[at++] = '\\';
      if (*q && (quoted || (*q != ' ' && *q != '\t'))) {
        if (at < 32767)
          arg[at++] = *q;
        q++;
      }
    }
    arg[at] = 0;
    err = ansi_utf8(arg, at, utf8, 32768 * 3);
    if (err)
      break;
    const char *text = utf8;
    if (((utf8[0] | 0x20) >= 'a' && (utf8[0] | 0x20) <= 'z') && utf8[1] == ':' &&
        (utf8[2] == '\\' || utf8[2] == '/') && strlen(utf8) < FS_PATH_BYTES &&
        !w32_native_path(p, utf8, native, full))
      text = native;
    err = proc_strings_add(strings, text, (uint32_t)strlen(text) + 1, false);
    if (err)
      break;
  }
  w32_free(buffer, 32768 * 4 + FS_PATH_BYTES + CIUKI_PATH_MAX);
  return err;
}
/* fx-dosfromwin: the command interpreter. Windows 98 programs run batch
 * steps as "command.com /c ..." or through COMSPEC (the C runtime's
 * system(), Microsoft KB Q150956's CONSPAWN sample), and Wine starts a batch
 * file as "COMSPEC /s/c" (dlls/kernelbase/process.c create_cmd_process).
 * CiukiOS's interpreter is the DOS session's own (FreeCOM), not a native
 * file: when the search finds no COMMAND.COM, the name is the one COMSPEC
 * gives (or Windows 98's C:\WINDOWS\COMMAND.COM for a bare name), and the
 * child is the DOS agent with --shell, which runs the command line in a DOS
 * window's interpreter. A COMMAND.COM that exists is an ordinary DOS
 * program. */
static int dos_shell(struct process *p, const char *image, const char *env,
                     char *resolved, struct ciuki_file *file) {
  const char *name = image;
  bool explicit = false;
  for (const char *q = image; *q; q++)
    if (*q == '/' || *q == '\\' || *q == ':')
      explicit = true;
  if (!explicit) {
    name = "C:\\WINDOWS\\COMMAND.COM";
    for (const char *v = env; *v; v += strlen(v) + 1)
      if ((v[0] | 32) == 'c' && (v[1] | 32) == 'o' && (v[2] | 32) == 'm' &&
          (v[3] | 32) == 's' && (v[4] | 32) == 'p' && (v[5] | 32) == 'e' &&
          (v[6] | 32) == 'c' && v[7] == '=' && w32_dos_shell_name(v + 8) &&
          strlen(v + 8) < FS_PATH_BYTES) {
        bool quoted = false;
        for (const char *q = v + 8; *q; q++)
          quoted |= *q == '"';
        if (!quoted)
          name = v + 8;
      }
  }
  if (strlen(name) >= FS_PATH_BYTES)
    return -ENAMETOOLONG;
  memcpy(resolved, name, strlen(name) + 1);
  return w32_loader_exec_open(p, W32_DOS_AGENT, file);
}
/* fx-instacc round 6 (third review, item 9): lpApplicationName names one
 * file exactly ("The function will not use the search path", Microsoft
 * Learn CreateProcessA; Wine 10.0 kernelbase CreateProcessInternalW passes
 * a non-NULL app_name through without get_file_name). The virtual
 * interpreter stands in only for the interpreter's own documented
 * identity, which has no native file on CiukiOS: Windows 98's
 * C:\WINDOWS\COMMAND.COM and the COMSPEC CiukiOS publishes to Win32
 * programs, C:\WINDOWS\COMMAND\COMMAND.COM (spawn.c credential_environment,
 * sdk/win32/services/start.c). The name is completed in the caller's
 * current directory first; any other explicit name keeps its open error
 * (C:\missing\COMMAND.COM: error 2, never the DOS agent). */
static bool canonical_interpreter(struct process *p, const char *image) {
  static const char *const names[] = {"C:\\WINDOWS\\COMMAND.COM",
                                      "C:\\WINDOWS\\COMMAND\\COMMAND.COM"};
  char *native = w32_alloc(CIUKI_PATH_MAX + FS_PATH_BYTES);
  if (!native)
    return false;
  char *full = native + CIUKI_PATH_MAX;
  const char *name = image;
  bool ok = false;
  if (!(((image[0] | 32) >= 'a' && (image[0] | 32) <= 'z') && image[1] == ':' &&
        (image[2] == '\\' || image[2] == '/'))) {
    if (w32_native_path(p, image, native, full) || !full[0])
      goto done;
    name = full;
  }
  for (unsigned i = 0; i < sizeof(names) / sizeof(*names) && !ok; i++) {
    const char *a = name, *b = names[i];
    for (;; a++, b++) {
      char x = *a == '/' ? '\\' : *a, y = *b;
      if (x >= 'a' && x <= 'z')
        x = (char)(x - 'a' + 'A');
      if (x != y)
        break;
      if (!x) {
        ok = true;
        break;
      }
    }
  }
done:
  w32_free(native, CIUKI_PATH_MAX + FS_PATH_BYTES);
  return ok;
}
uint32_t w32_process_call(struct proc_thread *t,
                          struct ciuki_w32_spawn_args *a) {
  uint32_t priority = a->flags & W32_SPAWN_PRIORITY_FLAGS;
  /* advpack's waited child uses DEFAULT_ERROR_MODE and NEW_PROCESS_GROUP.
   * fx-peimage round 2: the error mode is the kernel's (W32_S_ERROR_MODE),
   * inherited unless DEFAULT_ERROR_MODE (below). fx-oopcom: combase starts
   * RPCSS and LocalServer32 EXEs with DETACHED_PROCESS; refusing it made
   * every CLSCTX_LOCAL_SERVER activation fail with E_INVALIDARG (the
   * InstallShield 6 engine "could not be launched"). */
  if ((a->flags & ~W32_SPAWN_CREATION_FLAGS) ||
      (priority && (priority & (priority - 1)))) {
    a->error = 87;
    w32_protect_spawn(t, a->flags, 87, 0); /* fx-safedisc round 6: DEBUG_PROCESS lands here */
    return 0;
  }
  bool realtime=priority==0x100;
  if (realtime) priority=0x80;
  if (!priority)
    priority = t->process->w32 && t->process->w32->priority_class == 0x40
                   ? 0x40
                   : 0x20;
  char *buffer = w32_alloc(32768 * 3 + FS_PATH_BYTES * 2 + CIUKI_PATH_MAX);
  if (!buffer) {
    a->error = 8;
    return 0;
  }
  char *command = buffer, *env = buffer + 32768, *image = env + 32768,
       *resolved = image + FS_PATH_BYTES, *directory = resolved + FS_PATH_BYTES,
       *shell_command = directory + CIUKI_PATH_MAX;
  struct ciuki_w32_startup startup = {0};
  char title[260] = {0};
  int startup_error =
      a->startup ? copy_from_user(&startup, a->startup, sizeof(startup)) : 0;
  if (!startup_error && startup.title)
    startup_error = process_string(startup.title, title, sizeof(title));
  struct process *child = 0;
  struct proc_strings *strings = 0;
  struct ciuki_file file = {0};
  uint32_t ph = 0, th = 0;
  int err =
      startup_error ? startup_error : process_string(a->image, image, FS_PATH_BYTES);
  if (!err)
    err = process_string(a->command, command, 32768);
  if (!err)
    err = copy_from_user(env, a->environment, a->environment_bytes);
  if (!err && (env[a->environment_bytes - 1] || env[a->environment_bytes - 2]))
    err = -EINVAL;
  bool explicit_image = (a->handle_flags & W32_SPAWN_EXPLICIT_IMAGE) != 0;
  if (!err)
    err = executable(t->process, image, env, resolved, &file, explicit_image);
  bool shell = false;
  if (err == -ENOENT && w32_dos_shell_name(image) &&
      (!explicit_image || canonical_interpreter(t->process, image))) {
    shell = true;
    err = dos_shell(t->process, image, env, resolved, &file);
  }
  if (!err)
    qualified_image(t->process, resolved);
  if (!err && shell) {
    err = w32_dos_command(shell_command, 32768, true, resolved, command);
    if (!err)
      klog("[win32] dos agent shell=%s", resolved);
  }
  if (!err)
    err = proc_prepare(t->process, &child);
  /* fx-bc-ax8: STARTF_USESTDHANDLES over native descriptors (anonymous
   * pipes): the parent names which of its descriptors become 0-2. */
  struct ciuki_spawn_fd std_map[3];
  uint32_t std_count = 0;
  if (a->handle_flags & W32_SPAWN_STD_MAP)
    for (uint32_t target = 0; target < 3; target++) {
      uint32_t source = W32_SPAWN_STD_SOURCE(a->handle_flags, target);
      if (source != W32_SPAWN_STD_NONE)
        std_map[std_count++] = (struct ciuki_spawn_fd){(int32_t)source, (int32_t)target};
    }
  if (!err)
    err = proc_inherit(child, t->process, std_count ? std_map : 0, std_count);
  if (!err && a->directory) {
    char *full = image;
    err = process_string(a->directory, image, FS_PATH_BYTES);
    if (!err) {
      uint32_t error = w32_native_path(t->process, image, directory, full);
      if (error) {
        a->error = error;
        err = -EINVAL;
      }
    }
    if (!err)
      err = px_chdir(child, directory);
  }
  if (!err) {
    strings = proc_strings_new();
    if (!strings)
      err = -ENOMEM;
  }
  if (!err && shell)
    err = proc_strings_add(strings, W32_DOS_AGENT, sizeof(W32_DOS_AGENT), false);
  else if (!err)
    err = proc_strings_add(strings, resolved, (uint32_t)strlen(resolved) + 1,
                           false);
  /* fx-dosfromwin: a DOS name (.COM, .PIF, .BAT) goes to the personality
   * too, which starts the DOS agent for it. */
  bool pe = !err && (w32_is_pe(&file) || w32_dos_named(&file, resolved));
  /* Native user-return does not yet have the Win32 suspension hook. */
  if (!err && !pe && (a->flags & 4)) {
    a->error = 120;
    klog("[win32] start check=elf-create-suspended error=120");
    err = -EINVAL;
  }
  if (!err && pe)
    err = proc_strings_add(strings, shell ? shell_command : command,
                           (uint32_t)strlen(shell ? shell_command : command) + 1,
                           false);
  else if (!err)
    err = native_arguments(t->process, command, strings);
  if (!err)
    for (unsigned at = 0; at < a->environment_bytes && env[at];) {
      unsigned n = (unsigned)strlen(env + at) + 1;
      err = proc_strings_add(strings, env + at, n, true);
      if (err)
        break;
      at += n;
    }
  if (!err) {
    proc_set_name(child, resolved);
    if (pe)
      err = w32_spawn(child, &file, strings, t->mask);
    else {
      struct elf_image im;
      err = elf_validate(&file, &im);
      if (!err)
        err = elf_load(&file, &im, child->memory);
      struct proc_thread *main = 0;
      if (!err)
        err = proc_thread_prepare(child, im.entry, 0, 0,
                                  CIUKI_THREAD_STACK_DEFAULT, 0, t->mask, true,
                                  &main);
      uint32_t esp = 0;
      if (!err)
        err =
            proc_stack_build(child->memory, strings, im.entry, main->tls, &esp);
      if (!err)
        task_native_frame(main->task, esp);
    }
  }
  if (!err && a->inherit && pe) {
    a->error = w32_handles_inherit(child, t->process);
    if (a->error)
      err = -ENOMEM;
  }
  if (!err && pe && a->startup) {
    struct ciuki_w32_parameters_v3 v = {.startup = startup};
    uint32_t prior = 0, address = 0;
    err = ua_read(child->memory, &prior, child->w32_peb + 0x10, 4);
    if (!err)
      err = ua_read(child->memory, &v.inherited, prior, sizeof(v.inherited));
    if (!err)
      err =
          w32_map_system(child->memory, sizeof(v) + sizeof(title), 0, &address);
    v.inherited.core.version = 3;
    v.inherited.core.size = sizeof(v);
    v.startup.title = title[0] ? address + sizeof(v) : 0;
    if (!err)
      err = ua_write(child->memory, address, &v, sizeof(v));
    if (!err && title[0])
      err = ua_write(child->memory, address + sizeof(v), title,
                     (uint32_t)strlen(title) + 1);
    if (!err)
      err = ua_write(child->memory, child->w32_peb + 0x10, &address, 4);
  }
  struct proc_thread *main = 0;
  for (unsigned i = 0; !err && i < CIUKI_THREAD_MAX; i++) {
    struct proc_thread *v = proc_thread_slot(i);
    if (v && v->process == child) {
      main = v;
      break;
    }
  }
  if (!err && (!main || t->process->state != PROC_LIVE))
    err = -EINTR;
  if (!err && w32_process_init(child))
    err = -ENOMEM;
  if (!err && !pe) {
    w32_service_delegate(t->process, child, resolved);
    a->error = w32_native_desktop(child);
    if (a->error) err = -EACCES;
  }
  /* f5-19b P6: attachment is honoured only for the group's host. */
  if (!err && (a->flags & W32_SPAWN_WIN16_ATTACH)) w32_win16_attach(child, t->process);
  if (!err) {
    a->error = w32_handle_install(t->process, child->w32->identity, ~0u,
                                  !!(a->handle_flags & 1), &ph);
    if (a->error)
      err = -ENOMEM;
  }
  if (!err && !pe && w32_thread_objects_init(main))
    err = -ENOMEM;
  if (!err) {
    a->error = w32_handle_install(t->process, main->w32->identity, ~0u,
                                  !!(a->handle_flags & 2), &th);
    if (a->error)
      err = -ENOMEM;
  }
  if (!err && (t->process->state!=PROC_LIVE || !security_process_live(child) || !t->process->w32 || t->process->w32->closing)) err=-EINTR;
  if (!err) {
    child->w32->priority_class = priority;
    /* fx-peimage round 2: "A child process inherits the error mode of its
     * parent process" unless CREATE_DEFAULT_ERROR_MODE (Microsoft
     * SetErrorMode, CreateProcess process creation flags). */
    child->w32->error_mode = (a->flags & 0x04000000u) || !t->process->w32 ? 0 : t->process->w32->error_mode;
    /* fx-safedisc round 6: the SafeDisc process's children are traced. */
    child->w32->protect_trace = w32_protect_traced(t->process);
    /* FORCEOFF wins if both flags are supplied; each child owns its state. */
    if (startup.flags & 0x80u) child->w32->launch_feedback_until = 0;
    else if (startup.flags & 0x40u) child->w32->launch_feedback_until = w32_now() + 5000;
    task_set_base(main->task, proc_priority_kind(priority, 0),
                  (unsigned)proc_priority_win32(priority, 0, false));
    if (pe && (a->flags & 4))
      main->w32->suspend = 1;
    /* NEW_CONSOLE takes precedence over NEW_PROCESS_GROUP. */
    proc_publish(child, (a->flags & 0x200u) && !(a->flags & 0x10u)
                            ? CIUKI_SPAWN_NEW_GROUP : 0);
    if (!pe && child->w32->endpoint[0]) {
      /* The prepared child was deliberately invisible to ACCEPT. Wake
       * the server again now that publication makes the link admissible. */
      channel_service_offered(true, W32_SERVICE_DESKTOP);
      w32_service_wake();
    }
    if (realtime) klog("[win32] start pid=%u prio=realtime→high",child->pid);
    a->pid = child->pid;
    a->tid = main->tid;
    a->process_handle = ph;
    a->thread_handle = th;
    child = 0;
  }
  if (err) {
    if (th)
      w32_handle_close(t->process, th);
    if (ph)
      w32_handle_close(t->process, ph);
    if (!a->error)
      a->error = err == -ENOENT                                     ? 2
                 : err == -ENOTDIR                                  ? 3
                 : err == -EACCES || err == -EPERM || err == -EROFS ? 5
                 : err == -ENOMEM                                   ? 8
                 : err == -ENOEXEC                                  ? 193
                 : err == -ENOTSUP                                  ? 50 /* f5-19b: win16-member-launch */
                 : err == -EFAULT                                   ? 998
                 : err == -EINTR                                    ? 995
                 : err == -EIO                                      ? 1117
                 : err == -ENAMETOOLONG                             ? 206
                                                                    : 87;
  }
  if (child)
    proc_discard(child);
  if (file.close)
    file.close(file.cookie);
  proc_strings_free(strings);
  w32_free(buffer, 32768 * 3 + FS_PATH_BYTES * 2 + CIUKI_PATH_MAX);
  w32_protect_spawn(t, a->flags, a->error, a->error ? 0 : a->pid); /* fx-safedisc round 6 */
  return 0;
}
