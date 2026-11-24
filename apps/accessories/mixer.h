/* SPDX-License-Identifier: MIT
 * Volume Control: master and device playback/recording lines.
 * Reading uses the public read-only /dev/mixer;
 * changes go to the desktop (DESK_MIXER_SET), which holds the delegated
 * control handle and saves a session's levels in the user's profile
 * (Desktop\Audio); the machine default stays C:\SYSTEM\AUDIO.CFG and
 * System\Audio, written only outside a user session (sec-k04). */
#ifndef CIUKI_ACC_MIXER_H
#define CIUKI_ACC_MIXER_H
#include "acc.h"
#include <ciuki/abi.h>
#include <errno.h>
struct mixer_backend {
    int (*get)(void *ctx, struct ciuki_mixer_master *);                 /* 0 or -errno */
    int (*set)(void *ctx, uint32_t left, uint32_t right, uint32_t mute); /* 0 when sent, or -errno */
    void *ctx;
    int (*line_get)(void *,struct ciuki_mixer_line *);
    int (*line_set)(void *,const struct ciuki_mixer_line *);
};
/* Volume 0..100 and balance -100 (left) .. 100 (right) to channel levels and back. */
void mixer_split(int volume, int balance, uint32_t *left, uint32_t *right);
void mixer_join(uint32_t left, uint32_t right, int *volume, int *balance);
#define MIXER_W 624
#define MIXER_H 352
struct mixer_app {
    struct du_ui *ui; const struct mixer_backend *backend;
    struct ciuki_mixer_master master; int available, error;
    int volume, balance, mute, pending, waiting;
    int boost,boost_available;
    int other, properties_mode;
    int advanced_enabled;
    unsigned advanced_available;
    unsigned visible[3], draft_visible[3];
    struct ciuki_mixer_line advanced[3];
    struct du_item device_item;
    char device_name[96];
    int unsaved_error; uint32_t unsaved_levels;   /* the desktop's failed profile save of this window's change */
    char status[96];
    struct ciuki_mixer_line lines[6];
    int line_volume[6],line_balance[6],recording;
    unsigned line_pending;
    struct du_menu menus[2]; struct du_menu_item options_items[5], help_items[1];
    void (*quit)(void *host); void *host;   /* Options > Exit */
};
enum { MX_M_REFRESH = 1, MX_M_ABOUT, MX_VOLUME = 100, MX_BALANCE, MX_MUTE, MX_LEVEL, MX_STATUS, MX_GROUP, MX_BGROUP,
       MX_LEFT, MX_RIGHT, MX_MODE = 140, MX_BOOST, MX_LINE_BASE = 200, MX_T_APPLY = 1, MX_T_POLL = 2, MX_M_EXIT = 3, MX_M_PROPERTIES, MX_M_ADVANCED, MX_D_PROPERTIES=300, MX_D_ADVANCED,
       MX_DEVICE, MX_PLAYBACK, MX_RECORDING, MX_OTHER, MX_VISIBLE_BASE=320, MX_ADV_BASE=340, MX_OTHER_OPEN=350, MX_OTHER_HINT, MX_MASTER_ADV };
/* fx-areafix2 item 7: a master the kernel applied for the user session
 * (audio_dev.c audio_master_apply, sec-k04): not a machine-default save,
 * which the kernel reports as -EOPNOTSUPP; the session keeps it. */
static inline int mixer_session_scope(const struct ciuki_mixer_master *m)
{ return m->save_state == CIUKI_MIXER_UNSAVED && m->save_error == -EOPNOTSUPP; }
void mixer_attach(struct mixer_app *, struct du_ui *, const struct mixer_backend *);
void mixer_refresh(struct mixer_app *);                    /* reads the master record */
void mixer_result(struct mixer_app *, int result);         /* the desktop's answer to a change */
void mixer_event(struct du_ui *, const struct du_event *, void *);
#endif
