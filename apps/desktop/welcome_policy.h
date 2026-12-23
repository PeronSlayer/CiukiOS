/* SPDX-License-Identifier: MIT -- desktop-private, no SDK ABI.
 * fx-bc-ux1: the shared rules of Welcome to CiukiOS (BT-14) and CiukiOS
 * Update (SY-14) between the desktop and the two programs.
 *  - The user's "Show this screen each time CiukiOS starts" setting lives in
 *    the per-user Desktop registry root (registry contract: Desktop binds to
 *    the profile), the place of Windows 98's Run value "Welcome" (Resource
 *    Kit wrkappd_3.htm [Registry.Welcome]). Welcome has no registration
 *    (fx-noregister); the registered owner values below are only read, by
 *    System Properties > General, which shows them when present.
 *  - The desktop admits a DESK_LAUNCH from these programs only for the
 *    fixed requests below (client.c), as it does for every other client. */
#ifndef CIUKI_DESK_WELCOME_POLICY_H
#define CIUKI_DESK_WELCOME_POLICY_H
#include <string.h>
#define WELCOME_KEY "Desktop\\Welcome"               /* l10n-ignore: registry key */
#define WELCOME_SHOW_VALUE "Show"                    /* l10n-ignore: bool, absent = shown */
#define WELCOME_REGISTRATION_KEY "Desktop\\Registration"   /* l10n-ignore: registry key, read by System Properties */
#define WELCOME_OWNER_VALUE "Owner"                  /* l10n-ignore */
#define WELCOME_ORGANIZATION_VALUE "Organization"    /* l10n-ignore */
/* Welcome's buttons: Connect to the Internet (Internet Properties) and
 * Maintain Your Computer (the Maintenance Wizard). Help topics already reach
 * every client through desk_help_argument. */
static inline int desk_welcome_launch(const char *application, const char *title, const char *argument)
{
    if (!application || strcmp(application, "welcome") || !title || !argument) return 0;
    return (!strcmp(title, "control") && !strcmp(argument, "--panel=internet")) ||
           (!strcmp(title, "schedtask") && !strcmp(argument, "--maintenance"));
}
/* CiukiOS Update's Restart Now: the desktop's orderly restart (programs are
 * asked first), the same path as the update notification's Restart now. */
static inline int desk_update_restart(const char *application, const char *title, const char *argument)
{
    return application && title && argument && !strcmp(application, "update") && !strcmp(title, "restart") && !argument[0];
}
/* launch_prepare forwards the argument to a program the desktop does not
 * otherwise give one: only these fixed options. */
static inline int desk_welcome_argument(const char *program, const char *argument)
{
    return program && argument && ((!strcmp(program, "schedtask") && !strcmp(argument, "--maintenance")) ||
                                   /* fx-updatedist: the Automatic Updates notification's Install and Download */
                                   (!strcmp(program, "update") && !strcmp(argument, "--page=install")) ||
                                   /* fx-startcollect: Collect logs for CiukiOS (fx-testerlogs): System Tools, the
                                    * program-fault and shut-down dialogs, Help and the Hardware Report button
                                    * (client.c collect_logs) start hwreport with it; without this the Hardware
                                    * Report window opened instead (the seeded shortcut's argv was forwarded). */
                                   (!strcmp(program, "hwreport") && !strcmp(argument, "--collect")));
}
#endif
