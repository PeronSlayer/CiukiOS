/* Production desktop poll against retained inventory, no display or disk. */
#include <ciuki/abi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"notice:%d: %s\n",__LINE__,#c);exit(1); } } while (0)
#define __i386__
#define DU_DLG_ICON_ERROR 2
#define SH_NOTIFY_DETAILS 0
#define SH_NOTIFY_SCANDISK 10
#define NC_NORMAL 1
/* fx-l10n: the extracted desktop code marks its texts with _(); the English
 * catalog is the identity (ciuki/intl.h). */
#define _(msgid) (msgid)
struct desktop { struct { int gate; } sh; };
static struct ciuki_devices_info inventory;
static unsigned queries, notices;
static int query_error;
static char last[320];
static struct ciuki_scan_progress scans[26];
static unsigned scan_notices,scan_actions;
static char last_key[16],last_label[24];
static char last_scan[320];
static int ciuki_scan_progress(unsigned drive,unsigned action,struct ciuki_scan_progress *out)
{
    CHECK(drive<26);
    if (action!=CIUKI_SCAN_QUERY) { scan_actions++;scans[drive].state=action==CIUKI_SCAN_SKIP ? CIUKI_SCAN_SKIPPED : CIUKI_SCAN_CHECKING; }
    *out=scans[drive];return 0;
}
static void desk_shell_notify_system(struct desktop *d,int kind,int urgency,const char *title,const char *text,const char *key,const char *label)
{
    CHECK(!d->sh.gate && kind==SH_NOTIFY_SCANDISK && urgency==NC_NORMAL && !strcmp(title,"ScanDisk"));
    snprintf(last,sizeof(last),"%s",text);snprintf(last_key,sizeof(last_key),"%s",key);
    snprintf(last_scan,sizeof(last_scan),"%s",text);
    snprintf(last_label,sizeof(last_label),"%s",label);scan_notices++;
}
static int ciuki_devices(struct ciuki_devices_info *out)
{
    CHECK(out->version==CIUKI_DEVICES_VERSION && out->size==sizeof(*out));queries++;
    if (query_error) return -1;
    *out=inventory;return 0;
}
static void desk_shell_notify(struct desktop *d,const char *title,const char *text,int icon,int action)
{
    CHECK(!d->sh.gate && (!strcmp(title,"Storage is read-only") || !strcmp(title,"ScanDisk")) && icon==2 && action==0);
    snprintf(last,sizeof(last),"%s",text);notices++;
}
/* fx-idlework2: desktop.c declares the watched-scan mask just before storage_poll. */
static uint32_t storage_watched;
#include "latency_storage_notice.inc"
int main(void)
{
    struct desktop d={0};
    d.sh.gate=1;storage_poll(&d,0);CHECK(!queries);d.sh.gate=0;
    query_error=1;storage_poll(&d,0);CHECK(queries==1 && !notices);
    storage_poll(&d,1999999999);CHECK(queries==1);
    query_error=0;inventory.count=2;
    scans[3]=(struct ciuki_scan_progress){.state=CIUKI_SCAN_READY,.percent=100};
    inventory.devices[0]=(struct ciuki_device_record){.id=0x41002};
    strcpy(inventory.devices[0].driver,"fat");strcpy(inventory.devices[0].name,"C: read-only volume");
    strcpy(inventory.devices[0].reason,"chain_bounds; cluster=8192; file=BOOT.LOG");
    inventory.devices[1]=inventory.devices[0];inventory.devices[1].id=0x41004;
    strcpy(inventory.devices[1].name,"E: read-only volume");
    storage_poll(&d,2000000000);CHECK(queries==2 && notices==1);
    CHECK(scan_notices==1 && strstr(last_scan,"D:") && strstr(last_scan,"now save"));
    CHECK(strstr(last,"C:") && strstr(last,"chain_bounds; cluster=8192; file=BOOT.LOG"));
    storage_poll(&d,4000000000);CHECK(notices==2 && strstr(last,"E:"));
    storage_poll(&d,6000000000);CHECK(notices==2);
    strcpy(inventory.devices[0].reason,"device_quarantined; cluster=8192; file=BOOT.LOG");
    storage_poll(&d,8000000000);CHECK(notices==3 && strstr(last,"device_quarantined"));
    inventory.count=0;storage_poll(&d,10000000000);CHECK(notices==3);
    inventory.count=1;storage_poll(&d,12000000000);CHECK(notices==4);
    scans[2]=(struct ciuki_scan_progress){.state=CIUKI_SCAN_CHECKING,.percent=17};
    storage_poll(&d,14000000000);CHECK(scan_notices==2 && notices==4);
    CHECK(strstr(last,"C:") && strstr(last,"17%") && strstr(last,"until the check finishes"));
    CHECK(!strcmp(last_key,"skip:C") && !strcmp(last_label,"Skip"));
    storage_poll(&d,16000000000);CHECK(scan_notices==2);
    desk_storage_scan(&d,2,CIUKI_SCAN_SKIP);
    storage_poll(&d,18000000000);CHECK(scan_notices==3 && strstr(last,"consistency check is running") && !strcmp(last_key,"start:C"));
    desk_storage_scan(&d,2,CIUKI_SCAN_START);
    scans[2].percent=63;storage_poll(&d,20000000000);CHECK(scan_notices==4 && strstr(last,"63%"));
    inventory.count=0;scans[2].state=CIUKI_SCAN_READY;scans[2].percent=100;
    storage_poll(&d,22000000000);CHECK(scan_notices==5 && strstr(last,"now save") && scan_actions==2);
    storage_poll(&d,24000000000);CHECK(scan_notices==5);
    inventory.count=1;scans[2].state=CIUKI_SCAN_FAILED;
    storage_poll(&d,26000000000);CHECK(scan_notices==6 && strstr(last,"could not finish") && !strcmp(last_key,"open:C"));
    /* fx-diskresize: Skip runs the proof only; the drive is then writable
     * (dirty kept) and the notice says so instead of "stays read-only". */
    scans[2]=(struct ciuki_scan_progress){.state=CIUKI_SCAN_SKIPPED,.percent=40};
    storage_poll(&d,28000000000);CHECK(scan_notices==7 && strstr(last_scan,"40%") && !strcmp(last_key,"start:C"));
    scans[2].percent=100;
    storage_poll(&d,30000000000);
    CHECK(scan_notices==8 && strstr(last_scan,"used normally") && !strstr(last_scan,"read-only") && !strcmp(last_key,"open:C"));
    inventory.count=0;storage_poll(&d,32000000000);CHECK(scan_notices==8);
    puts("desktop storage: live reason/file/cluster notification, gate silence, two-second polling, query failure recovery, deduplication and a new cause/session PASS");
    return 0;
}
