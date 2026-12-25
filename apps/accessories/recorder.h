/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_RECORDER_H
#define CIUKI_RECORDER_H
#include "acc.h"
#include "recorder_wav.h"
#define REC_W 480
#define REC_H 334
enum { REC_RECORD=1600, REC_PLAY, REC_STOP, REC_SAVE, REC_OPEN, REC_NEW,
    REC_REVERSE, REC_LOUDER, REC_QUIETER, REC_TRIM_BEFORE, REC_TRIM_AFTER,
    REC_POSITION, REC_SOURCE, REC_GAIN, REC_STATUS, REC_D_SAVE, REC_D_OPEN,
    REC_D_CLOSE, REC_TICK, REC_RATE_CHOICE, REC_CHANNELS, REC_BITS, REC_PROPERTIES,
    REC_FASTER, REC_SLOWER, REC_ECHO, REC_INSERT, REC_MIX, REC_D_INSERT, REC_D_MIX, REC_EXIT, REC_COPY_OBJECT,
    REC_SAVE_FILE, REC_REVERT, REC_D_PROMPT, REC_PASTE_INSERT, REC_PASTE_MIX, REC_AUDIO_PROPERTIES, REC_HELP, REC_ABOUT, REC_CONVERT, REC_D_CONVERT, REC_FORMAT_SCOPE,
    REC_CONVERT_RATE, REC_CONVERT_CHANNELS, REC_CONVERT_CODEC };   /* fx-area-accessories: File > Save, File > Revert, the "Save changes?" prompt of New/Open */
struct recorder_backend {
    int (*start)(void *, unsigned source, unsigned gain);
    int (*read)(void *, int16_t *stereo, unsigned frames);
    int (*write)(void *, const int16_t *stereo, unsigned frames);
    int (*stop)(void *);
    void *ctx;
};
struct recorder_app {
    struct du_ui *ui; struct du_window *window;
    struct recorder_backend backend;
    int16_t *pcm;
    struct rec_gsm *compressed;
    unsigned frames, position, source, gain, inputs;
    struct rec_wav_format file_format, save_format, draft_format;
    int format_scope;
    struct du_item scope_items[2], conversion_rates[8];
    unsigned conversion_custom_rate;
    char conversion_rate_text[32];
    unsigned file_frames;
    struct du_item rate_items[8];
    struct du_item source_items[4]; unsigned source_map[4];   /* upd13b: the Source list, input of each row */
    char custom_rate[32];
    int recording, playing, dirty, closing, pending_action, after_save;
    char status[160], path[256];
    int (*audio_properties)(void *);
    void *properties_ctx;
    struct du_menu menus[4];
    struct du_menu_item file_menu[7], edit_menu[8], effects_menu[6], help_menu[2];
};
void recorder_attach(struct recorder_app *, struct du_ui *, struct du_window *, const struct recorder_backend *);
void recorder_inputs(struct recorder_app *, unsigned mask, unsigned preferred);
void recorder_destroy(struct recorder_app *);
void recorder_pump(struct recorder_app *);
void recorder_event(struct du_ui *, const struct du_event *, void *);
int recorder_close(struct recorder_app *);
int recorder_copy_object(struct recorder_app *);
int recorder_save(struct recorder_app *, const char *);
int recorder_open(struct recorder_app *, const char *);
int recorder_paste(struct recorder_app *, int mix);
int recorder_convert(struct recorder_app *, const struct rec_wav_format *);
int recorder_splice(struct recorder_app *, const char *, int mix);
#endif
