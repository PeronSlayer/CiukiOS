/* fx-midisf: private SoundFont 2/3 catalogue, trust boundary and settings,
 * shared by the desktop's MIDI worker and the Control Panel MIDI tab.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_SOUNDFONT_STORE_H
#define CIUKI_SOUNDFONT_STORE_H
#include <stddef.h>
#include <stdint.h>
#define SF_MAX_BYTES (192u*1024u*1024u)   /* the former Win32 loader's limit */
#define SF_MAX_FONTS 32u
#define SF_MAX_REGIONS 131072u
#define SF_MAX_PDTA (32u*1024u*1024u)     /* nine tables of at most 65536 records */
#define SF_REGION_BYTES 384u              /* >= sizeof(struct tsf_region), checked by the host test */
#define SF_PRESET_BYTES 64u               /* >= sizeof(struct tsf_preset) */
#define SF_HEADROOM (16u*1024u*1024u)     /* never take the last free memory */
#define SF_SYSTEM_DIR "/system/SoundFonts"
#define SF_LEGACY_DIR "/WINDOWS/SYSTEM"   /* compatibility read location only */
#define SF_DEFAULT_GAIN 70u
/* name: INAM, or empty when the bank has none (spec 2.01 section 5.3:
 * ignore the field; callers show the file name). need: resident bytes the
 * loader requires (input bank, SF3's normalized S16 bank and temporary hydra,
 * TinySoundFont's preset/region tables and the headroom). SF2 is borrowed. */
struct sf_info { char name[64]; uint32_t bytes, presets, regions; uint64_t need; };
enum { SF_USER, SF_SYSTEM, SF_LEGACY };
/* builtin: a reserved FluidR3 bank in SF_SYSTEM_DIR. The required reduced
 * bank is in SFC; the optional full bank is removed through Setup components,
 * rather than this tab's user-bank Remove action. */
struct sf_entry { struct sf_info info; char path[260]; unsigned location, builtin; };
struct sf_options { char path[260]; unsigned gain, reverb, chorus; };
struct sf_store { const char *system_dir, *user_dir, *legacy_dir, *settings; int admin; };
/* Whole bank in memory (the renderer's copy). 0, -EINVAL (structurally
 * unsound), -EFBIG (over the size/region limits) or -ENOMEM (need > available). */
int sf_validate(const void *, size_t, uint64_t available, struct sf_info *);
/* Same checks from the file, reading only the headers, INFO and pdta. */
int sf_probe(const char *, uint64_t available, struct sf_info *);
/* Reads and validates the whole bank; *out is malloc'd. */
int sf_read(const char *, uint64_t available, void **out, struct sf_info *);
/* SF3 load only: malloc one normalized SF2 with S16 PCM. SF2 returns NULL
 * (the renderer borrows its original data). Callback must decode exactly the
 * supplied mono frame count (EOS granule), with matching sample rate. */
int sf_expand(const void *, size_t, void **out, unsigned *bytes,
              int (*decode)(const uint8_t *, unsigned, unsigned, int16_t *, unsigned));
int sf_catalog(const struct sf_store *, struct sf_entry *, unsigned);
int sf_install(const struct sf_store *, const char *, int system, uint64_t available);
int sf_remove(const struct sf_store *, const char *); /* -EPERM for a builtin bank */
int sf_builtin(const struct sf_store *, const char *path);
void sf_options_default(struct sf_options *);
int sf_options_load(const struct sf_store *, struct sf_options *);
int sf_options_save(const struct sf_store *, const struct sf_options *);
/* With no explicit choice, use FluidR3_Ciuki on every RAM profile. Installing
 * the optional full bank never changes the user's default or MIDI map. */
const char *sf_default_bank(const struct sf_store *, uint64_t total_bytes, uint64_t free_bytes, char *out, size_t cap);
/* The session's store: per-user fonts and settings under the profile's
 * Application Data/SoundFonts, system fonts in SF_SYSTEM_DIR. */
void sf_session_store(struct sf_store *, char user[200], char settings[260], int admin);
#endif
