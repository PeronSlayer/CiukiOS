/* Telephony core shared by tapi32.dll, the Phone Dialer, the Telephony and
 * Modems Control Panel helper and the host tests. It is freestanding C: no
 * CRT, no Win32 imports; storage and modem I/O go through callbacks.
 *
 * Data model (Windows 98 TAPI 2.1 / Unimodem, see
 * docs/validation/fx-tapi.md):
 *  - dialing locations and calling cards are per user, under
 *    HKCU\Software\Microsoft\Windows\CurrentVersion\Telephony\{Locations,Cards}
 *    (KB 231302); HKLM\...\Telephony\Locations is the machine default used
 *    to seed a user without locations;
 *  - modems are Unimodem class keys
 *    HKLM\System\CurrentControlSet\Services\Class\Modem\NNNN with the INF
 *    command subkeys Init, Settings, Responses, Hangup, Answer, Monitor and
 *    the binary Default (REGDEVSETTINGS) and DCB values.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_TAPI_CORE_H
#define CIUKI_TAPI_CORE_H
#include <stdint.h>
#include <stddef.h>

#define TC_LOCATIONS 32
#define TC_CARDS 32
#define TC_MODEMS 8
#define TC_NAME 64
#define TC_SHORT 16
#define TC_RULE 96
#define TC_LIST 128
#define TC_ADDRESS 256
#define TC_COMMAND 80

#define TC_HKLM 0
#define TC_HKCU 1
#define TC_REG_SZ 1u
#define TC_REG_BINARY 3u
#define TC_REG_DWORD 4u

#define TC_KEY_TELEPHONY "Software\\Microsoft\\Windows\\CurrentVersion\\Telephony"
#define TC_KEY_LOCATIONS TC_KEY_TELEPHONY "\\Locations"
#define TC_KEY_CARDS TC_KEY_TELEPHONY "\\Cards"
#define TC_KEY_REQUESTS TC_KEY_TELEPHONY "\\Requests"
#define TC_KEY_HANDOFF TC_KEY_TELEPHONY "\\HandoffPriorities"
#define TC_KEY_MODEMS "System\\CurrentControlSet\\Services\\Class\\Modem"

/* Location flags (registry value Flags). PULSE is LINELOCATIONOPTION_PULSEDIAL. */
#define TC_LOC_PULSE 0x00000001u
#define TC_LOC_USE_CARD 0x00000002u        /* "Dial using Calling Card" */
#define TC_LOC_CANCEL_WAITING 0x00000004u  /* "To disable call waiting, dial" */
#define TC_LOC_ALWAYS_AREA 0x00000008u     /* Area Code Rules: always dial the area code */
#define TC_LOC_KNOWN 0x0000000fu

/* Translate options and results: identical to LINETRANSLATEOPTION_ and
 * LINETRANSLATERESULT_ (tapi.h). */
#define TC_OPT_CARDOVERRIDE 0x1u
#define TC_OPT_CANCELCALLWAITING 0x2u
#define TC_OPT_FORCELOCAL 0x4u
#define TC_OPT_FORCELD 0x8u
#define TC_RES_CANONICAL 0x1u
#define TC_RES_INTERNATIONAL 0x2u
#define TC_RES_LONGDISTANCE 0x4u
#define TC_RES_LOCAL 0x8u
#define TC_RES_INTOLLLIST 0x10u
#define TC_RES_NOTINTOLLLIST 0x20u
#define TC_RES_DIALBILLING 0x40u
#define TC_RES_DIALQUIET 0x80u
#define TC_RES_DIALDIALTONE 0x100u
#define TC_RES_DIALPROMPT 0x200u

/* Error codes of the core (negative). */
#define TC_OK 0
#define TC_ENOENT (-2)
#define TC_EIO (-5)
#define TC_ENOMEM (-12)
#define TC_EINVAL (-22)
#define TC_ENOSPC (-28)
#define TC_ERANGE (-34)
#define TC_ECARD (-100)
#define TC_ELOCATION (-101)
#define TC_ECOUNTRY (-102)
#define TC_EADDRESS (-103)

struct tc_country {
    uint32_t id, code;
    const char *name, *trunk, *international;
    const char *same, *ld, *intl; /* TAPI rules: E country, F area, G subscriber */
};
struct tc_location {
    uint32_t id, country_id, flags, card_id;
    char name[TC_NAME], area[TC_SHORT];
    char local_access[TC_SHORT], ld_access[TC_SHORT], cancel_waiting[TC_SHORT];
    char toll_prefixes[TC_LIST];   /* Area Code Rules: dial 1 for these prefixes (comma list) */
    char no_ld_areas[TC_LIST];     /* Area Code Rules: do not dial 1 for these area codes */
};
struct tc_card {
    uint32_t id, flags; /* LINECARDOPTION_PREDEFINED / HIDDEN */
    char name[TC_NAME], number[TC_SHORT * 2];
    char local[TC_RULE], ld[TC_RULE], intl[TC_RULE];
};
struct tc_settings {
    uint32_t current_id, next_location_id, next_card_id;
    unsigned locations, cards;
    struct tc_location location[TC_LOCATIONS];
    struct tc_card card[TC_CARDS];
};

/* Unimodem REGDEVSETTINGS options (mcx.h MDM_*) */
#define TC_MDM_COMPRESSION 0x00000001u
#define TC_MDM_ERROR_CONTROL 0x00000002u
#define TC_MDM_FORCED_EC 0x00000004u
#define TC_MDM_CELLULAR 0x00000008u
#define TC_MDM_FLOWCONTROL_HARD 0x00000010u
#define TC_MDM_FLOWCONTROL_SOFT 0x00000020u
#define TC_MDM_CCITT_OVERRIDE 0x00000040u
#define TC_MDM_SPEED_ADJUST 0x00000080u
#define TC_MDM_TONE_DIAL 0x00000100u
#define TC_MDM_BLIND_DIAL 0x00000200u
#define TC_MDM_V23_OVERRIDE 0x00000400u
/* UMDEVCFGHDR fwOptions */
#define TC_CFG_TERMINAL_PRE 0x0001u
#define TC_CFG_TERMINAL_POST 0x0002u
#define TC_CFG_MANUAL_DIAL 0x0004u
#define TC_CFG_LAUNCH_LIGHTS 0x0008u

enum { TC_SET_PREFIX, TC_SET_TERMINATOR, TC_SET_DIAL_PREFIX, TC_SET_DIAL_SUFFIX, TC_SET_TONE, TC_SET_PULSE,
       TC_SET_BLIND_OFF, TC_SET_BLIND_ON, TC_SET_VOL_LOW, TC_SET_VOL_MED, TC_SET_VOL_HIGH,
       TC_SET_MODE_OFF, TC_SET_MODE_DIAL, TC_SET_MODE_ON, TC_SET_MODE_SETUP,
       TC_SET_FLOW_OFF, TC_SET_FLOW_HARD, TC_SET_FLOW_SOFT,
       TC_SET_EC_OFF, TC_SET_EC_ON, TC_SET_EC_FORCED, TC_SET_COMP_OFF, TC_SET_COMP_ON,
       TC_SET_MOD_CCITT, TC_SET_MOD_BELL, TC_SET_CELL_OFF, TC_SET_CELL_ON,
       TC_SET_CALL_SETUP, TC_SET_INACTIVITY, TC_SETTINGS };
extern const char *const tc_setting_names[TC_SETTINGS];

struct tc_response { char text[48]; uint8_t state, options; uint32_t dce, dte; };
#define TC_RESPONSES 48
/* MSS response states (Unimodem Responses binary first byte) */
enum { TC_MSS_OK, TC_MSS_LOOP, TC_MSS_CONNECT, TC_MSS_ERROR, TC_MSS_NOCARRIER, TC_MSS_NODIALTONE,
       TC_MSS_BUSY, TC_MSS_NOANSWER, TC_MSS_RING };

struct tc_modem {
    char key[8];                    /* "0000" */
    char name[TC_NAME];             /* FriendlyName */
    char model[TC_NAME];            /* DriverDesc */
    char manufacturer[TC_NAME];
    char port[TC_SHORT];            /* AttachedTo: COM1..COM4 */
    char extra[TC_COMMAND];         /* UserInit, without "AT" */
    char inf[TC_NAME];              /* InfPath (informational) */
    /* REGDEVSETTINGS ("Default") */
    uint32_t call_setup_fail, inactivity, volume, speaker_mode, options;
    /* DCB essentials */
    uint32_t baud;
    uint8_t data_bits, parity, stop_bits; /* parity 0..4, stop 0=1,2=2 */
    uint8_t append_log;
    uint16_t cfg_options, wait_bong;      /* UMDEVCFG header */
    /* Properties (MODEMDEVCAPS subset from the INF) */
    uint32_t dial_caps, max_call_setup, max_inactivity, volume_caps, mode_caps, option_caps, max_dte, max_dce;
    char init[4][TC_COMMAND]; unsigned inits;
    char reset[TC_COMMAND], hangup[TC_COMMAND], answer[TC_COMMAND], monitor[TC_COMMAND];
    char settings[TC_SETTINGS][TC_SHORT];
    struct tc_response response[TC_RESPONSES]; unsigned responses;
};

/* Registry access. root is TC_HKLM or TC_HKCU. get returns 0 or TC_ENOENT;
 * *size is the capacity in and the length out. enum_keys returns 0, or 1
 * after the last subkey. delete_tree removes a key with its subkeys. */
struct tc_registry {
    void *ctx;
    int (*get)(void *, int, const char *, const char *, uint32_t *, void *, uint32_t *);
    int (*set)(void *, int, const char *, const char *, uint32_t, const void *, uint32_t);
    int (*enum_keys)(void *, int, const char *, unsigned, char *, unsigned);
    int (*delete_tree)(void *, int, const char *);
    int (*delete_value)(void *, int, const char *, const char *);
    /* returns 0, or 1 after the last value; *size as for get */
    int (*enum_values)(void *, int, const char *, unsigned, char *, unsigned, uint32_t *, void *, uint32_t *);
};

/* Strings (freestanding helpers) */
unsigned tc_len(const char *);
void tc_copy(char *, unsigned, const char *);
void tc_append(char *, unsigned, const char *);
int tc_equal_nocase(const char *, const char *);
int tc_starts_nocase(const char *, const char *);
void tc_fill(void *, int, unsigned);
void tc_move(void *, const void *, unsigned);
void tc_utoa(char *, unsigned, uint32_t);
int tc_atou(const char *, uint32_t *);

/* Countries */
unsigned tc_country_count(void);
const struct tc_country *tc_country_at(unsigned);
const struct tc_country *tc_country_by_id(uint32_t);
const struct tc_country *tc_country_by_code(uint32_t);
uint32_t tc_country_from_lcid(uint32_t);

/* Locations and cards */
void tc_defaults(struct tc_settings *, uint32_t country_id);
int tc_load(const struct tc_registry *, struct tc_settings *, uint32_t default_country);
int tc_save(const struct tc_registry *, const struct tc_settings *);
struct tc_location *tc_location_by_id(struct tc_settings *, uint32_t);
const struct tc_location *tc_current(const struct tc_settings *);
struct tc_card *tc_card_by_id(struct tc_settings *, uint32_t);
int tc_location_add(struct tc_settings *, const char *name, uint32_t *id);
int tc_location_remove(struct tc_settings *, uint32_t id);
int tc_card_add(struct tc_settings *, const char *name, uint32_t *id);
int tc_card_remove(struct tc_settings *, uint32_t id);
int tc_location_valid(const struct tc_location *);
int tc_card_valid(const struct tc_card *);
int tc_rule_valid(const char *);

/* Address translation (lineTranslateAddress) */
struct tc_translation {
    char dialable[TC_ADDRESS], displayable[TC_ADDRESS];
    uint32_t current_country, dest_country, results;
};
int tc_translate(const struct tc_settings *, const char *address, uint32_t card_override,
                 uint32_t options, struct tc_translation *);
/* Phone Dialer: typed number -> canonical address for the current location */
int tc_canonical(const struct tc_settings *, const char *typed, char *out, unsigned cap);
int tc_dial_digits(const char *address, char *out, unsigned cap);

/* Modems */
void tc_modem_standard(struct tc_modem *, uint32_t dce);
int tc_modem_load(const struct tc_registry *, const char *key, struct tc_modem *);
int tc_modem_list(const struct tc_registry *, struct tc_modem *, unsigned cap);
int tc_modem_save(const struct tc_registry *, const struct tc_modem *);
int tc_modem_remove(const struct tc_registry *, const char *key);
int tc_modem_new_key(const struct tc_registry *, char key[8]);
int tc_modem_valid(const struct tc_modem *);
/* Unimodem INF ("Have Disk"): model names and installation into a modem */
int tc_inf_models(const char *inf, unsigned length, char names[][TC_NAME], unsigned cap);
int tc_inf_install(const char *inf, unsigned length, unsigned model, struct tc_modem *);
/* Standard Modem Types list of the Install New Modem wizard */
unsigned tc_standard_count(void);
const char *tc_standard_name(unsigned);
uint32_t tc_standard_speed(unsigned);

/* AT conversation. read_line returns 1 with a line, 0 on timeout, <0 on I/O
 * error. cancelled() is polled between commands and while waiting. */
struct tc_io {
    void *ctx;
    int (*write)(void *, const char *, unsigned);
    int (*read_line)(void *, char *, unsigned, uint32_t timeout_ms);
    int (*cancelled)(void *);
    int (*dtr)(void *, int);
    void (*log)(void *, int outgoing, const char *);
    void (*progress)(void *, unsigned stage);
    void (*sleep)(void *, uint32_t ms);
};
enum { TC_STAGE_INIT = 1, TC_STAGE_DIALTONE, TC_STAGE_DIALING, TC_STAGE_PROCEEDING, TC_STAGE_CONNECTED };
enum { TC_CALL_OK = 0, TC_CALL_BUSY = 1, TC_CALL_NOANSWER, TC_CALL_NODIALTONE, TC_CALL_NOCARRIER,
       TC_CALL_ERROR, TC_CALL_TIMEOUT, TC_CALL_CANCELLED, TC_CALL_IO, TC_CALL_BADADDRESS, TC_CALL_RING };
struct tc_connect { uint32_t dce, dte, options; char text[48]; };
int tc_build_init(const struct tc_modem *, unsigned index, char *out, unsigned cap);
int tc_build_settings(const struct tc_modem *, char *out, unsigned cap);
int tc_build_dial(const struct tc_modem *, const char *digits, int voice, unsigned part, char *out, unsigned cap);
int tc_classify(const struct tc_modem *, const char *line, struct tc_connect *);
int tc_modem_prepare(const struct tc_modem *, const struct tc_io *);
int tc_modem_dial(const struct tc_modem *, const struct tc_io *, const char *dialable, int voice, struct tc_connect *);
int tc_modem_dial_digits(const struct tc_modem *, const struct tc_io *, const char *dialable, int voice, int more, struct tc_connect *);
int tc_modem_offhook(const struct tc_modem *, const struct tc_io *);
int tc_modem_answer(const struct tc_modem *, const struct tc_io *, struct tc_connect *);
int tc_modem_monitor(const struct tc_modem *, const struct tc_io *);
int tc_modem_hangup(const struct tc_modem *, const struct tc_io *);
int tc_modem_identify(const struct tc_io *, char *out, unsigned cap);
#define TC_DIAL_PART 40
#endif
