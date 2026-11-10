/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_SOUND_STORAGE_H
#define CIUKI_SOUND_STORAGE_H
#include "sounds.h"
#include <ciuki/registry.h>
#include "../../sdk/sysroot-overlay/include/ciuki/audio_preference.h"
struct ciuki_mixer_line;
int line_preference_save(const char *,const struct ciuki_mixer_line *);
int master_preference_save(const char *directory, unsigned left, unsigned right, unsigned mute);
/* sec-user-05: re-apply the session's saved mixer levels at session start;
 * apply(fd, 0 master / 1 line, record, bytes) is the control devctl. */
int mixer_preferences_restore(int fd, int (*apply)(int, unsigned, void *, size_t));
/* fx-endsave: the personal Desktop root is <dir of settings>/Desktop.reg.
 * Moves a root that the sec-user-05 layout left at <settings>/Desktop.reg
 * (settings made a directory) to its place and frees the settings file name.
 * 1 repaired, 0 nothing to do, -1 with errno. */
int personal_root_repair(const char *settings);
/* Paths are explicit for host fixtures; production uses SOUND_CFG,
 * SOUND_LEGACY_CFG and REG_DIRECTORY. fx-settings-save: in a session
 * (personal_dir.h) the scheme is read from and saved to the user's personal
 * Desktop root; `registry` is the profile-less fallback and the machine
 * copy a first read adopts (the only time a load writes). */
int sound_load_at(struct sound_scheme *, const char *cfg, const char *legacy, const char *registry);
int sound_save_at(const struct sound_scheme *, const char *registry);
int sound_scheme_list_at(const char *directory, char names[][SOUND_SCHEME_NAME], unsigned capacity);
int sound_scheme_at(const char *directory, unsigned operation, const char *name, struct sound_scheme *);
/* fx-settings-save: user folder first, then the machine folder (listing,
 * loading); saves go to the user folder (machine when user is NULL); a
 * delete removes the user's own scheme, else the machine one (EACCES for a
 * standard user). user: sound_scheme_user_directory(), NULL without a
 * session profile. */
const char *sound_scheme_user_directory(char *out, size_t cap);
int sound_scheme_list_in(const char *user, const char *machine, char names[][SOUND_SCHEME_NAME], unsigned capacity);
int sound_scheme_in(const char *user, const char *machine, unsigned operation, const char *name, struct sound_scheme *);
int sound_validate_file(const char *path);
#endif
