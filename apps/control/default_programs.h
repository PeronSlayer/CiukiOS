/* SPDX-License-Identifier: MIT
 * cpaudit: Control Panel > Programs > Default Programs, the Windows XP SP1
 * "Set Program Access and Defaults" Custom configuration for the activities
 * CiukiOS has programs for: the Web browser, the e-mail program and the
 * music player. Candidates are the built-in programs and the clients that
 * installers register under Software\Clients\<type> (Microsoft Learn,
 * "Registering Programs with Client Types"); a choice records the client
 * for this user (HKCU\Software\Clients\<type>, read first by the Send To
 * Mail Recipient resolver) and points the shared file associations (HKCR:
 * http, https, .htm, .html; .wav, .mp3, .ogg) at the program, through the
 * same G8 association service as Files' File Types. Every call runs on a
 * Control Panel worker; nothing here touches the UI. */
#ifndef CIUKI_CONTROL_DEFAULT_PROGRAMS_H
#define CIUKI_CONTROL_DEFAULT_PROGRAMS_H
#include <stdint.h>
/* Registry roots, as sdk/win32/include/w32/server.h (W32R_HKCR...). */
#define CP_DEFAULTS_HKCR 0x80000000u
#define CP_DEFAULTS_HKCU 0x80000001u
#define CP_DEFAULTS_HKLM 0x80000002u
enum { CP_DEFAULT_BROWSER, CP_DEFAULT_MAIL, CP_DEFAULT_MEDIA, CP_DEFAULT_KINDS };
#define CP_DEFAULT_CHOICES 12u
struct cp_default_choice {
    char id[128];      /* Software\Clients\<type> subkey; a built-in program's name */
    char label[128];   /* the client's display name (built-ins: English msgid) */
    char program[264]; /* the image its associations start; "" for a mail client */
    unsigned builtin;  /* a CiukiOS program (label translated by the panel) */
    unsigned current_only; /* the present association names no listed program */
};
struct cp_defaults_view {
    struct cp_default_choice choices[CP_DEFAULT_KINDS][CP_DEFAULT_CHOICES];
    unsigned count[CP_DEFAULT_KINDS];
    int current[CP_DEFAULT_KINDS]; /* index into choices, -1 none */
    int results[CP_DEFAULT_KINDS]; /* last apply: 0 saved, 1 unchanged, -errno */
    int error;                     /* read: 0 or -errno */
    unsigned applied;              /* the view answers an apply */
};
struct cp_defaults_ops {
    void *ctx;
    int (*get)(void *, uint32_t root, const char *key, const char *name, char *out, unsigned cap);
    int (*set)(void *, uint32_t root, const char *key, const char *name, const char *value);
    int (*enumerate)(void *, uint32_t root, const char *key, unsigned index, char *out, unsigned cap);
    int (*associate)(void *, const char *file, const char *program); /* fm_associate */
    int (*exists)(void *, const char *program);                       /* 1 installed */
};
/* Fills the view (choices and the current default of each activity). */
int cp_defaults_read(const struct cp_defaults_ops *, struct cp_defaults_view *);
/* Applies selected[k] (index into the view's choices, -1 keep) and reads the
 * view again; results[k] tells each activity's outcome. 0 when every
 * activity saved or was unchanged, else the first -errno. */
int cp_defaults_apply(const struct cp_defaults_ops *, struct cp_defaults_view *, const int selected[CP_DEFAULT_KINDS]);
/* The program token of a command line ("\"C:\\x\\y.exe\" %1" -> C:\x\y.exe). */
int cp_defaults_program(const char *command, char *out, unsigned cap);
#endif
