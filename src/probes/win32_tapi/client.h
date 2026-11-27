/* TAPI client fixture entry shared by TAPICLIENT.EXE and the host model.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_TAPI_CLIENT_H
#define CIUKI_TAPI_CLIENT_H
int tapi_client_run(const char *number, void (*print)(const char *));
#endif
