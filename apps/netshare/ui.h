/* SPDX-License-Identifier: MIT; private UI/host replay interface. */
#ifndef CIUKI_NETSHARE_UI_H
#define CIUKI_NETSHARE_UI_H
#include "share.h"
#include "../libdeskui/deskui.h"
#include "../libdeskui/job.h"
#include "../libprint/print.h"
enum { S_TABS=5000,S_FILES,S_PRINTERS,S_BROWSE,S_COMPUTER,S_GROUP,S_COMMENT,S_APPLY,S_REFRESH,
       S_LIST,S_NEW,S_REMOVE,S_NAME,S_PATH,S_REMARK,S_TYPE,S_ACCESS,S_READ_PASS,S_FULL_PASS,S_CLEAR,
       S_SAVE,S_STATUS,S_PEERS,S_OPEN,S_PRINTER,S_BACK,S_WINS1,S_WINS2,S_ENTIRE,S_NETWORK_BACK };
struct ns_ui {
    struct du_ui *ui;
    struct ns_config config,work;
    struct ns_browser browser,found;
    struct cp_config printer_config;
    struct du_job job;
    const char *config_path,*cache_path;
    struct du_item tabs[3],shares[NS_SHARES],peers[NS_PEERS],modes[3],types[2],printers[8];
    char printer_names[8][64],read_password[15],full_password[15];
    char initial[NS_PATH];
    unsigned ids[NS_SHARES],peer_ids[NS_PEERS],page,selected;
    int loaded,error,operation,editing,entire;
    char requested[16];
    uint64_t refresh_at;
    int (*open)(void *,const char *);
    void *host;
};
void ns_ui_setup(struct ns_ui *,struct du_ui *,const char *,const char *);
void ns_ui_event(struct du_ui *,const struct du_event *,void *);
void ns_ui_idle(void *);
void ns_ui_destroy(struct ns_ui *);
#endif
