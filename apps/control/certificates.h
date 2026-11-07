/* Private applet/browser trust-store interface. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CONTROL_CERTIFICATES_H
#define CIUKI_CONTROL_CERTIFICATES_H
#define CP_CERT_MAX 16
enum { CP_CERT_ROOTS,CP_CERT_PERSONAL,CP_CERT_PEOPLE,CP_CERT_INTERMEDIATE,CP_CERT_PUBLISHERS,CP_CERT_STORES };
enum { CP_CERT_READ,CP_CERT_PREVIEW,CP_CERT_IMPORT,CP_CERT_REMOVE,CP_CERT_EXPORT };
enum { CP_CERT_OPEN=8800,CP_CERT_LIST,CP_CERT_BROWSE,CP_CERT_DELETE,CP_CERT_SAVE,
       CP_CERT_REFRESH,CP_CERT_BACK,CP_CERT_CONFIRM,CP_CERT_FILE,CP_CERT_EXPORT_FILE,CP_CERT_STORE,CP_CERT_HOST,CP_CERT_PASSWORD };
struct cp_cert_info { char id[65],name[80]; };
struct cp_cert_view {
    struct cp_cert_info rows[CP_CERT_MAX],candidate;
    unsigned count,operation;
    int error;
};
struct cp_cert_request { unsigned operation;char id[65],path[512];unsigned store;char host[254],password[128]; };
int cp_cert_root(char out[256],int create);
int cp_cert_run(const char *,const struct cp_cert_request *,struct cp_cert_view *);
#endif
