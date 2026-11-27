/* SPDX-License-Identifier: MIT
 * fx-bc-ux1 (BT-14): Welcome to CiukiOS, the first-run welcome of Windows 98
 * ("Welcome to Windows 98": Register Now, Connect to the Internet, Discover
 * Windows 98, Maintain Your Computer, and "Show this screen each time
 * Windows 98 starts"; Windows 98 Getting Started Guide ch. 3, Resource Kit
 * wrkappd_3.htm [Registry.Welcome] and wrkc27_2.htm). It opens after the
 * desktop starts while the user's setting is on (the desktop's startup list,
 * as the Run entry "Welcome" of Windows 98) and from Programs > Accessories >
 * System Tools > Welcome to CiukiOS or Run "welcome".
 *   Register Now      records the user's name and organization, which System
 *                     Properties shows as "Registered to"; nothing is sent.
 *   Connect to the Internet   opens Internet Properties (Connections).
 *   Discover CiukiOS  a tour of the desktop, files, programs and games, the
 *                     Internet and Help, in this window.
 *   Maintain Your Computer    opens the Maintenance Wizard.
 * Decisions and sources: docs/validation/fx-bc-ux1.md. */
#ifndef CIUKI_ACC_WELCOME_H
#define CIUKI_ACC_WELCOME_H
#include "acc.h"
#include "../desktop/welcome_policy.h"
#define WELCOME_W 600
#define WELCOME_H 400
#define WELCOME_TOUR_PAGES 6
enum welcome_page { WELCOME_HOME, WELCOME_REGISTER, WELCOME_TOUR };
enum welcome_item { WELCOME_ITEM_REGISTER, WELCOME_ITEM_INTERNET, WELCOME_ITEM_TOUR, WELCOME_ITEM_MAINTAIN, WELCOME_ITEMS };
struct welcome_registration { char owner[WELCOME_FIELD], organization[WELCOME_FIELD]; };
struct welcome_host {
    void *ctx;
    int (*load)(void *, int *show, struct welcome_registration *);    /* 0 or -errno; missing values keep the defaults */
    int (*save_show)(void *, int show);
    int (*save_registration)(void *, const struct welcome_registration *);
    int (*launch)(void *, const char *program, const char *argument); /* a DESK_LAUNCH request */
};
enum { WELCOME_TITLE = 700, WELCOME_TAGLINE, WELCOME_ITEM_BASE = 710, WELCOME_TEXT = 720, WELCOME_SHOW, WELCOME_CLOSE,
       WELCOME_OWNER_LABEL, WELCOME_OWNER, WELCOME_ORG_LABEL, WELCOME_ORG, WELCOME_SAVE, WELCOME_BACK, WELCOME_NEXT,
       WELCOME_CONTENTS, WELCOME_D_INFO = 760 };
struct welcome_app {
    struct du_ui *ui; const struct welcome_host *host;
    enum welcome_page page;
    int item, tour, show, closing;
    struct welcome_registration registration;
    char text[900];
};
extern const char *const welcome_item_labels[WELCOME_ITEMS];
unsigned welcome_tour_count(void);
const char *welcome_tour_title(unsigned);
const char *welcome_tour_text(unsigned);
void welcome_attach(struct welcome_app *, struct du_ui *, const struct welcome_host *);
void welcome_event(struct du_ui *, const struct du_event *, void *);
void welcome_paint(struct du_ui *, void *);
/* Runs one of the four items (the same as clicking it). */
void welcome_activate(struct welcome_app *, enum welcome_item);
#endif
