/* sec-user-05 H11: per-user mixer preferences on the production desktop
 * settings-worker store (apps/desktop/master_storage.c over libreg). A
 * profile session saves its levels in its own Desktop root (beside the
 * CIUKI_PROFILE_SETTINGS desktop.cfg file, fx-endsave) and never writes the machine System root that the
 * kernel reads at boot; a profile-less bootstrap desktop keeps the machine
 * root; session start re-applies the saved levels through the control fd.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../apps/desktop/sound_storage.h"
#include "../../../apps/desktop/settings_io.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
static unsigned checks;
static struct ciuki_mixer_master applied_master;
static struct ciuki_mixer_line applied_lines[8];
static unsigned masters, lines;
static int apply(int fd, unsigned line, void *record, size_t n)
{
    CHECK(fd == 41);
    if (line) { CHECK(n == sizeof(struct ciuki_mixer_line) && lines < 8); memcpy(&applied_lines[lines++], record, n); }
    else { CHECK(n == sizeof(struct ciuki_mixer_master)); memcpy(&applied_master, record, n); masters++; }
    return 0;
}
/* apps/desktop/settings_io.c: the desktop settings writer's durable replace. */
int cfg_write_at(const char *path, const char *temporary, const char *text, size_t n);
static int is_dir(const char *path) { struct stat st; return !stat(path, &st) && S_ISDIR(st.st_mode); }
static int is_file(const char *path) { struct stat st; return !stat(path, &st) && S_ISREG(st.st_mode); }
static int exists(const char *dir, const char *leaf)
{
    char path[512]; struct stat st;
    snprintf(path, sizeof(path), "%s/%s", dir, leaf);
    return !stat(path, &st);
}
int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    CHECK(argc == 2);
    char machine[256], bootstrap[256], profile[256], folder[300], settings[320], temporary[320];
    snprintf(machine, sizeof(machine), "%s/machine", argv[1]);
    snprintf(bootstrap, sizeof(bootstrap), "%s/bootstrap", argv[1]);
    snprintf(profile, sizeof(profile), "%s/profile", argv[1]);
    /* The kernel's layout (spawn.c): CIUKI_PROFILE_SETTINGS is the desktop.cfg
     * FILE in <profile>/Settings, which the desktop replaces at every save. */
    snprintf(folder, sizeof(folder), "%s/profile/Settings", argv[1]);
    snprintf(settings, sizeof(settings), "%s/desktop.cfg", folder);
    snprintf(temporary, sizeof(temporary), "%s/desktop.new", folder);
    CHECK(!mkdir(machine, 0700) && !mkdir(bootstrap, 0700) && !mkdir(profile, 0700) && !mkdir(folder, 0700));
    /* Profile-less bootstrap desktop: the machine root, as before. */
    unsetenv("CIUKI_PROFILE_SETTINGS");
    CHECK(!master_preference_save(bootstrap, 30, 40, 0) && exists(bootstrap, "System.reg"));
    CHECK(mixer_preferences_restore(41, apply) == 0 && !masters);
    /* A profile session: its own Desktop root only. */
    setenv("CIUKI_PROFILE_SETTINGS", settings, 1);
    CHECK(!master_preference_save(machine, 55, 60, 1));
    struct ciuki_mixer_line line = {.version = 1, .size = sizeof(line), .line = 1, .left = 10, .right = 20};
    CHECK(!line_preference_save(machine, &line));
    struct ciuki_mixer_line rec = {.version = 1, .size = sizeof(rec), .line = 3, .recording = 1, .left = 70, .right = 71,
                                   .selected = 1};
    CHECK(!line_preference_save(machine, &rec));
    CHECK(!exists(machine, "System.reg") && exists(folder, "Desktop.reg"));
    /* fx-endsave: the personal root never turns the settings file name into
     * a directory, so the desktop's log-off save still replaces desktop.cfg
     * (it failed with EISDIR, "Settings not saved: Is a directory (21)"). */
    CHECK(!is_dir(settings));
    CHECK(cfg_write_at(settings, temporary, "theme=platinum\n", 15) == 0 && is_file(settings));
    CHECK(cfg_write_at(settings, temporary, "theme=ciuki-blue\n", 17) == 0 && is_file(settings));
    CHECK(personal_root_repair(settings) == 0 && is_file(settings));   /* a healthy profile: nothing to do */
    /* Session start re-applies exactly the saved levels. */
    CHECK(mixer_preferences_restore(41, apply) == 3 && masters == 1 && lines == 2);
    CHECK(applied_master.left == 55 && applied_master.right == 60 && applied_master.mute == 1 &&
          applied_master.version == 1 && applied_master.size == sizeof(applied_master) && !applied_master.save_state);
    CHECK(applied_lines[0].line == 1 && !applied_lines[0].recording && applied_lines[0].left == 10 &&
          applied_lines[0].right == 20 && !applied_lines[0].selected);
    CHECK(applied_lines[1].line == 3 && applied_lines[1].recording && applied_lines[1].left == 70 &&
          applied_lines[1].right == 71 && applied_lines[1].selected);
    /* An unselected input retains its own stereo level across a fresh read
     * of the root, without replacing the saved CD selection or level. */
    rec.line=CIUKI_MIXER_MIC; rec.left=33; rec.right=34; rec.selected=0;
    CHECK(!line_preference_save(machine,&rec)); masters=lines=0;
    CHECK(mixer_preferences_restore(41,apply)==4 && masters==1 && lines==3);
    CHECK(applied_lines[1].line==CIUKI_MIXER_MIC && applied_lines[1].left==33 && applied_lines[1].right==34 && !applied_lines[1].selected);
    CHECK(applied_lines[2].line==CIUKI_MIXER_CD && applied_lines[2].left==70 && applied_lines[2].right==71 && applied_lines[2].selected);
    /* The former Recording integer is upgraded only when the new complete
     * recording value is absent; it must survive an unrelated input save. */
    char legacy[300], legacy_root[320], legacy_temp[320], legacy_settings[320];
    snprintf(legacy,sizeof(legacy),"%s/legacy",argv[1]); CHECK(!mkdir(legacy,0700));
    snprintf(legacy_root,sizeof(legacy_root),"%s/Desktop.reg",legacy);
    snprintf(legacy_temp,sizeof(legacy_temp),"%s/Desktop.new",legacy);
    snprintf(legacy_settings,sizeof(legacy_settings),"%s/desktop.cfg",legacy);
    const char legacy_text[]="[Desktop\\Audio]\nRecording=83899688\n"; /* Mic, 40/53 */
    CHECK(!cfg_write_at(legacy_root,legacy_temp,legacy_text,sizeof(legacy_text)-1));
    setenv("CIUKI_PROFILE_SETTINGS",legacy_settings,1); masters=lines=0;
    CHECK(mixer_preferences_restore(41,apply)==1 && lines==1 && applied_lines[0].line==CIUKI_MIXER_MIC && applied_lines[0].left==40 && applied_lines[0].right==53);
    rec.line=CIUKI_MIXER_LINE; rec.left=60; rec.right=61;
    CHECK(!line_preference_save(machine,&rec)); masters=lines=0;
    CHECK(mixer_preferences_restore(41,apply)==2 && lines==2);
    CHECK(applied_lines[0].line==CIUKI_MIXER_MIC && applied_lines[0].left==40 && applied_lines[0].right==53 && applied_lines[0].selected);
    CHECK(applied_lines[1].line==CIUKI_MIXER_LINE && applied_lines[1].left==60 && applied_lines[1].right==61 && !applied_lines[1].selected);
    /* Another profile has nothing saved: the machine default stays in force. */
    char other[300]; snprintf(other, sizeof(other), "%s/other", argv[1]); CHECK(!mkdir(other, 0700));
    char other_settings[320]; snprintf(other_settings,sizeof(other_settings),"%s/desktop.cfg",other);
    setenv("CIUKI_PROFILE_SETTINGS", other_settings, 1); masters = lines = 0;
    CHECK(mixer_preferences_restore(41, apply) == 0 && !masters && !lines);
    CHECK(master_preference_save(machine, 101, 0, 0) == -1 && errno == EINVAL);
    /* fx-endsave: a profile saved by the sec-user-05 layout. desktop.cfg is a
     * directory holding the personal root; the session start repair moves the
     * root beside it and gives the file name back; the levels survive. */
    char old_profile[300], old_folder[320], old_settings[340], old_temp[340], stray[360];
    snprintf(old_profile, sizeof(old_profile), "%s/old", argv[1]);
    snprintf(old_folder, sizeof(old_folder), "%s/Settings", old_profile);
    snprintf(old_settings, sizeof(old_settings), "%s/desktop.cfg", old_folder);
    snprintf(old_temp, sizeof(old_temp), "%s/desktop.new", old_folder);
    CHECK(!mkdir(old_profile, 0700) && !mkdir(old_folder, 0700) && !mkdir(old_settings, 0700));
    {
        /* The defect's layout, written by the production save: a settings
         * name one level down makes old_settings the personal root. */
        char inner[360]; snprintf(inner, sizeof(inner), "%s/x.cfg", old_settings);
        setenv("CIUKI_PROFILE_SETTINGS", inner, 1);
        CHECK(!master_preference_save(machine, 21, 22, 0));
    }
    snprintf(stray, sizeof(stray), "%s/Desktop.reg", old_settings);
    CHECK(is_file(stray) && is_dir(old_settings));
    CHECK(cfg_write_at(old_settings, old_temp, "theme=platinum\n", 15) == EISDIR);   /* the trial's failure */
    CHECK(personal_root_repair(old_settings) == 1);
    CHECK(!is_dir(old_settings) && !is_file(stray) && exists(old_folder, "Desktop.reg"));
    CHECK(cfg_write_at(old_settings, old_temp, "theme=platinum\n", 15) == 0 && is_file(old_settings));
    setenv("CIUKI_PROFILE_SETTINGS", old_settings, 1); masters = lines = 0;
    CHECK(mixer_preferences_restore(41, apply) == 1 && masters == 1 && applied_master.left == 21 && applied_master.right == 22);
    CHECK(personal_root_repair(old_settings) == 0);
    /* A stray directory that holds anything else is set aside, never deleted. */
    char kept[340], kept_file[360], aside[360];
    snprintf(kept, sizeof(kept), "%s/kept.cfg", old_folder);
    snprintf(kept_file, sizeof(kept_file), "%s/notes.txt", kept);
    snprintf(aside, sizeof(aside), "%s.old/notes.txt", kept);
    CHECK(!mkdir(kept, 0700));
    { FILE *f = fopen(kept_file, "w"); CHECK(f && fputs("x", f) >= 0 && !fclose(f)); }
    CHECK(personal_root_repair(kept) == 1 && !is_dir(kept) && is_file(aside));
    /* A second repair must keep the first backup and its contents. */
    CHECK(!mkdir(kept, 0700));
    { FILE *f = fopen(kept_file, "w"); CHECK(f && fputs("new", f) >= 0 && !fclose(f)); }
    CHECK(personal_root_repair(kept) == 1 && is_file(aside));
    snprintf(aside, sizeof(aside), "%s.old.1/notes.txt", kept);
    CHECK(is_file(aside));
    /* An empty .old directory is also an existing backup, never overwritten. */
    snprintf(kept, sizeof(kept), "%s/empty-backup.cfg", old_folder);
    snprintf(aside, sizeof(aside), "%s.old", kept);
    CHECK(!mkdir(kept,0700) && !mkdir(aside,0700));
    snprintf(kept_file,sizeof(kept_file),"%s/notes.txt",kept);
    { FILE *f=fopen(kept_file,"w"); CHECK(f && fputs("kept",f)>=0 && !fclose(f)); }
    CHECK(personal_root_repair(kept)==1 && is_dir(aside));
    snprintf(aside,sizeof(aside),"%s.old.1/notes.txt",kept); CHECK(is_file(aside));
    /* Exhaustion is a reported repair failure, never loss of older content. */
    snprintf(kept,sizeof(kept),"%s/full.cfg",old_folder);
    CHECK(!mkdir(kept,0700));
    snprintf(kept_file,sizeof(kept_file),"%s/notes.txt",kept);
    { FILE *f=fopen(kept_file,"w"); CHECK(f && fputs("kept",f)>=0 && !fclose(f)); }
    for (unsigned slot=0;slot<100;slot++) {
        if (slot) snprintf(aside,sizeof(aside),"%s.old.%u",kept,slot);
        else snprintf(aside,sizeof(aside),"%s.old",kept);
        CHECK(!mkdir(aside,0700));
    }
    CHECK(personal_root_repair(kept)==-1 && errno==EEXIST && is_file(kept_file));
    /* End-session drains the real settings writer for every account type.
     * The store is permission-neutral: the kernel owns account access checks.
     * Give each profile its own directory collision and saved mixer levels. */
    const char *accounts[]={"administrator","user","guest"};
    for (unsigned i=0;i<3;i++) {
        char account[256],cfg[300],temp[300];
        snprintf(account,sizeof(account),"%s/%s",argv[1],accounts[i]);
        snprintf(cfg,sizeof(cfg),"%s/desktop.cfg",account);
        snprintf(temp,sizeof(temp),"%s/desktop.new",account);
        CHECK(!mkdir(account,0700) && !mkdir(cfg,0700));
        setenv("CIUKI_PROFILE_SETTINGS",cfg,1);
        CHECK(personal_root_repair(cfg)==1);
        CHECK(!master_preference_save(machine,30+i,40+i,0));
        struct cfg_writer writer={0};
        CHECK(!cfg_writer_start(&writer,cfg,temp));
        CHECK(!cfg_writer_submit(&writer,"clock_24h=1\n",12));
        cfg_writer_stop(&writer); CHECK(is_file(cfg) && !writer.error);
        CHECK(!cfg_write_at(cfg,temp,"clock_24h=0\n",12));
        CHECK(personal_root_repair(cfg)==0);
        masters=lines=0; CHECK(mixer_preferences_restore(41,apply)==1 && applied_master.left==30+i);
    }
    puts("PASS fx-settingsdir: administrator/user/guest end-session writer drains after directory repair; occupied and empty backups survive");
    printf("H11 mixer preferences: profile session saves to its own Desktop root only, machine root untouched, session start restores master/source/recording; bootstrap keeps the machine root; checks=%u PASS\n", checks);
    printf("fx-endsave personal root: Desktop.reg beside desktop.cfg, settings file replaceable after mixer saves, sec-user-05 layout repaired (EISDIR before, saved after, levels kept, other content set aside) PASS\n");
    fflush(stdout);
    return 0;
}
