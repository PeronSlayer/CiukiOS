/* f1-97: the desktop's one-line 2D acceleration log record (production
 * accel_notice in apps/desktop/desktop.c), no display or disk.
 * SPDX-License-Identifier: MIT */
/* fx-idlework2: the extracted range also holds fx-idlework's clock-edge
 * helper (clock_gettime) and the ScanDisk watch flag. */
#define _POSIX_C_SOURCE 200809L
#include <ciuki/abi.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"accel-notice:%d: %s\n",__LINE__,#c);exit(1); } } while (0)
#define __i386__
struct desktop { uint64_t now_ns; };
static struct ciuki_devices_info inventory;
static unsigned queries, records;
static int query_error;
static char last_text[320];
static int ciuki_devices(struct ciuki_devices_info *out)
{
    CHECK(out->version==CIUKI_DEVICES_VERSION && out->size==sizeof(*out)); queries++;
    if (query_error) return -1;
    *out=inventory; return 0;
}
/* A notification call in the extracted code is a compile error: no card API
 * is provided. Only the production logging hook is stubbed. */
static void accel_notice_log(const char *text)
{
    snprintf(last_text,sizeof(last_text),"%s",text); records++;
}
/* fx-notify: the inventory read also reports missing drivers, once. */
static unsigned device_reports;
static void desk_shell_notify_devices(struct desktop *d,const struct ciuki_device_record *devices,unsigned count)
{ (void)d; (void)devices; CHECK(count<=CIUKI_DEVICES_MAX); device_reports++; }
#include "latency_accel_notice.inc"
static void record(unsigned state,const char *reason)
{
    memset(&inventory,0,sizeof(inventory));
    struct ciuki_device_record *v=&inventory.devices[0];
    snprintf(v->driver,sizeof(v->driver),"fat"); snprintf(v->reason,sizeof(v->reason),"%s","unrelated");
    v=&inventory.devices[1]; v->state=state; v->id=CIUKI_DEVICE_ACCELERATOR_ID;
    v->accel_ready=state==CIUKI_DEVICE_READY;
    v->native_used=!strcmp(reason,"accelerated");
    strcpy(v->driver_display_name,"Recording adapter");
    snprintf(v->driver,sizeof(v->driver),"savage2d"); snprintf(v->reason,sizeof(v->reason),"%s",reason);
    inventory.count=2;
}
static int notice_at(struct desktop *d,uint64_t ns) { d->now_ns=ns; return accel_notice(d); }
int main(void)
{
    struct desktop d={.now_ns=5000000000ull};
    char text[160];
    /* fx-idlework2: the minute edge is at most a minute (+1 ms) away; no scan watched. */
    CHECK(desktop_clock_edge_ns(0)<=60001000000ull && desktop_clock_edge_ns(1)<=1001000000ull && !storage_scan_watched());
    /* f2-92: YES only once the engine has drawn; OK (drawing: software) before. */
    accel_notice_text(text,sizeof(text),1,1,"accelerated","Recording adapter");
    CHECK(!strcmp(text,"2D acceleration: YES \xE2\x80\x94 Recording adapter"));
    accel_notice_text(text,sizeof(text),1,0,"engine_ok_drawing_software","Recording adapter");
    CHECK(!strcmp(text,"2D engine: OK (drawing: software)"));
    accel_notice_text(text,sizeof(text),0,0,"bci_test_readback_failed","Recording adapter");
    CHECK(!strcmp(text,"2D engine: NO (bci_test_readback_failed)"));
    accel_notice_text(text,sizeof(text),0,0,"","Recording adapter");
    CHECK(strstr(text,"(unknown)"));
    record(CIUKI_DEVICE_READY,"pending");
    CHECK(!notice_at(&d,1000000000ull) && !records);
    CHECK(!notice_at(&d,60500000000ull) && !records);
    CHECK(notice_at(&d,61000000000ull)==1 && !records);
    memset(&accel_notice_state,0,sizeof(accel_notice_state));
    record(CIUKI_DEVICE_READY,"accelerated");
    CHECK(notice_at(&d,5000000000ull)==1 && records==1);
    CHECK(device_reports==1);   /* fx-notify: missing drivers reported once, from the first inventory */
    CHECK(!strcmp(last_text,"2D acceleration: YES \xE2\x80\x94 Recording adapter"));
    CHECK(notice_at(&d,6000000000ull)==1 && records==1);
    record(CIUKI_DEVICE_QUARANTINED,"runtime_failure");
    CHECK(notice_at(&d,7000000000ull)==1 && records==1);
    /* Ready but unused: 3 s for the first engine draw, polled twice a second. */
    memset(&accel_notice_state,0,sizeof(accel_notice_state));
    record(CIUKI_DEVICE_READY,"engine_ok_drawing_software");
    unsigned before=queries;
    CHECK(notice_at(&d,20000000000ull)==0 && notice_at(&d,20100000000ull)==0 && queries==before+1);
    CHECK(notice_at(&d,20600000000ull)==0 && records==1);
    record(CIUKI_DEVICE_READY,"accelerated");             /* drew meanwhile */
    CHECK(notice_at(&d,21200000000ull)==1 && records==2 && strstr(last_text,"YES"));
    memset(&accel_notice_state,0,sizeof(accel_notice_state));
    record(CIUKI_DEVICE_READY,"engine_ok_drawing_software");
    CHECK(notice_at(&d,30000000000ull)==0 && notice_at(&d,31000000000ull)==0 && notice_at(&d,33100000000ull)==1);
    CHECK(records==3 && !strcmp(last_text,"2D engine: OK (drawing: software)"));
    memset(&accel_notice_state,0,sizeof(accel_notice_state));
    record(CIUKI_DEVICE_QUARANTINED,"unsupported_device");
    CHECK(notice_at(&d,40000000000ull)==1 && records==4);
    CHECK(!strcmp(last_text,"2D engine: NO (unsupported_device)"));
    /* No driver for the adapter (standard VGA): finished without a card. */
    memset(&accel_notice_state,0,sizeof(accel_notice_state));
    record(CIUKI_DEVICE_QUARANTINED,"no_driver");
    CHECK(notice_at(&d,45000000000ull)==1 && records==4);
    /* No record yet: the activation decides later; give up after 60 s. */
    memset(&accel_notice_state,0,sizeof(accel_notice_state));
    inventory.count=1;
    CHECK(notice_at(&d,50000000000ull)==0 && notice_at(&d,80000000000ull)==0 && notice_at(&d,110000000000ull)==1 && records==4);
    memset(&accel_notice_state,0,sizeof(accel_notice_state));
    query_error=1;                                  /* retried twice, then given up */
    before=queries;
    CHECK(notice_at(&d,120000000000ull)==0 && notice_at(&d,121000000000ull)==0 && notice_at(&d,122000000000ull)==1 &&
          records==4 && queries==before+3);
    CHECK(device_reports==1);   /* missing-driver reporting remains once per session */
    printf("desktop accel notice: YES only after an engine draw, OK (drawing: software), NO (<reason>), late decision, no cards, once per session PASS\n");
    return 0;
}
