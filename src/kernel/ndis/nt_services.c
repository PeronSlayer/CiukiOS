/* Exact NT/HAL union for the three UIU hashes, not the broad pack union.
 * Unsupported objects fault this adapter; optional absent files return NT
 * errors. No fallback success stubs. SPDX-License-Identifier: GPL-2.0-only */
#include "nt_services.h"
#include "user_memory.h"
#include <ciuki/kernel.h>
struct spec { const char *module,*name; enum ndis_abi abi; uint16_t bytes; unsigned args; };
#define N(n,a,b,c) {"NTOSKRNL.EXE",n,a,b,c}
#define H(n,a,b,c) {"HAL.DLL",n,a,b,c}
static const struct spec specs[]={
    N("InterlockedPopEntrySList",NDIS_ABI_FASTCALL,0,1),
    N("InterlockedPushEntrySList",NDIS_ABI_FASTCALL,0,2),
    N("IoFreeMdl",NDIS_ABI_STDCALL,4,1),
    N("IofCompleteRequest",NDIS_ABI_FASTCALL,0,2),
    N("KeBugCheckEx",NDIS_ABI_STDCALL,20,5),
    N("KeInitializeSpinLock",NDIS_ABI_STDCALL,4,1),
    N("KeQueryTimeIncrement",NDIS_ABI_STDCALL,0,0),
    N("KefAcquireSpinLockAtDpcLevel",NDIS_ABI_FASTCALL,0,1),
    N("KefReleaseSpinLockFromDpcLevel",NDIS_ABI_FASTCALL,0,1),
    N("MmMapLockedPagesSpecifyCache",NDIS_ABI_STDCALL,24,6),
    N("RtlAppendUnicodeStringToString",NDIS_ABI_STDCALL,8,2),
    N("RtlCopyUnicodeString",NDIS_ABI_STDCALL,8,2),
    N("RtlInitUnicodeString",NDIS_ABI_STDCALL,8,2),
    N("WRITE_REGISTER_UCHAR",NDIS_ABI_STDCALL,8,2),
    N("WRITE_REGISTER_ULONG",NDIS_ABI_STDCALL,8,2),
    N("WRITE_REGISTER_USHORT",NDIS_ABI_STDCALL,8,2),
    N("ZwClose",NDIS_ABI_STDCALL,4,1),
    N("ZwOpenFile",NDIS_ABI_STDCALL,24,6),
    N("_alldiv",NDIS_ABI_STDCALL,16,4),
    N("_allmul",NDIS_ABI_STDCALL,16,4),
    N("strncpy",NDIS_ABI_CDECL,0,3),
    H("KeGetCurrentIrql",NDIS_ABI_STDCALL,0,0),
    H("KeStallExecutionProcessor",NDIS_ABI_STDCALL,4,1),
    H("KfAcquireSpinLock",NDIS_ABI_FASTCALL,0,1),
    H("KfReleaseSpinLock",NDIS_ABI_FASTCALL,0,2),
    H("READ_PORT_UCHAR",NDIS_ABI_STDCALL,4,1),
    H("READ_PORT_ULONG",NDIS_ABI_STDCALL,4,1),
    H("READ_PORT_USHORT",NDIS_ABI_STDCALL,4,1),
    H("WRITE_PORT_UCHAR",NDIS_ABI_STDCALL,8,2),
    H("WRITE_PORT_ULONG",NDIS_ABI_STDCALL,8,2),
    H("WRITE_PORT_USHORT",NDIS_ABI_STDCALL,8,2),
    N("KeInitializeEvent",NDIS_ABI_STDCALL,12,3),
    N("KeSetEvent",NDIS_ABI_STDCALL,12,3),
    N("KeResetEvent",NDIS_ABI_STDCALL,4,1),
    N("KeWaitForSingleObject",NDIS_ABI_STDCALL,20,5),
    N("KeWaitForMultipleObjects",NDIS_ABI_STDCALL,32,8),
    N("KeInitializeSemaphore",NDIS_ABI_STDCALL,12,3),
    N("KeReleaseSemaphore",NDIS_ABI_STDCALL,16,4),
    H("KfRaiseIrql",NDIS_ABI_FASTCALL,0,1),
    H("KfLowerIrql",NDIS_ABI_FASTCALL,0,1),
    N("RtlEqualUnicodeString",NDIS_ABI_STDCALL,12,3),
    /* fx-ndis round 10: callback objects (\\Callback\\PowerState), object
     * references, bounded CRT helpers, firmware sections and power queries.
     * Appended so earlier operation numbers stay stable. */
    N("ExCreateCallback",NDIS_ABI_STDCALL,16,4),
    N("ExRegisterCallback",NDIS_ABI_STDCALL,12,3),
    N("ExUnregisterCallback",NDIS_ABI_STDCALL,4,1),
    N("ExNotifyCallback",NDIS_ABI_STDCALL,12,3),
    N("ObfReferenceObject",NDIS_ABI_FASTCALL,0,1),
    N("ObfDereferenceObject",NDIS_ABI_FASTCALL,0,1),
    N("strncmp",NDIS_ABI_CDECL,0,3),
    N("wcslen",NDIS_ABI_CDECL,0,1),
    N("ZwOpenSection",NDIS_ABI_STDCALL,12,3),
    N("ZwMapViewOfSection",NDIS_ABI_STDCALL,40,10),
    N("ZwUnmapViewOfSection",NDIS_ABI_STDCALL,8,2),
    N("ZwPowerInformation",NDIS_ABI_STDCALL,20,5)
};
#undef N
#undef H
int ndis_nt_veneers(void *page,uint32_t bytes,uint32_t base,uint32_t tick,
                     struct ndis_user_export *out,unsigned capacity,unsigned *count)
{
    const unsigned functions=sizeof(specs)/sizeof(specs[0]);
    if(!page || !out || !count || capacity<functions+1 || bytes<functions*32 ||
       base<0x10000 || base>=0xc0000000 || bytes>0xc0000000-base || tick<0x10000 || tick>0xbffffff4) return 0;
    size_t total;const struct ndis_export *table=ndis_exports(&total);
    *count=0;
    for(unsigned i=0;i<functions;i++) {
        const struct spec *s=&specs[i];
        const struct ndis_export *e=ndis_export_find(table,total,s->module,s->name,0);
        if(!e || e->abi!=s->abi || e->stack_bytes!=s->bytes) return 0;
        if(!e->implemented) continue;
        uint8_t *p=(uint8_t *)page+i*32;unsigned n=0;p[n++]=0x53; /* push ebx */
        if(s->abi==NDIS_ABI_FASTCALL) { p[n++]=0x52;p[n++]=0x51;p[n++]=0x89;p[n++]=0xe1; }
        else { p[n++]=0x8d;p[n++]=0x4c;p[n++]=0x24;p[n++]=8; }
        p[n++]=0xbb;pe_put32(p+n,i);n+=4;
        p[n++]=0xb8;pe_put32(p+n,0x4e440009);n+=4;
        p[n++]=0xcd;p[n++]=0x80;
        if(s->abi==NDIS_ABI_FASTCALL) { p[n++]=0x83;p[n++]=0xc4;p[n++]=8; }
        p[n++]=0x5b;
        if(s->abi!=NDIS_ABI_CDECL && s->bytes) { p[n++]=0xc2;pe_put16(p+n,s->bytes);n+=2; }
        else p[n++]=0xc3;
        out[(*count)++]=(struct ndis_user_export){e,base+i*32,n};
    }
    const struct ndis_export *e=ndis_export_find(table,total,"NTOSKRNL.EXE","KeTickCount",0);
    if(!e || !e->implemented || e->kind!=NDIS_DATA) return 0;
    out[(*count)++]=(struct ndis_user_export){e,tick,12};return 1;
}
static uint64_t fault(struct ndis_nt_services *s,const char *why)
{
    struct ndis_nt_runtime *r=s?s->runtime:0;
    if(r) ndis_host_stop(r->host,why,0,0,r->ops.now(r->ops.context)/10);
    return NDIS_NT_INVALID;
}
static int rd(struct ndis_nt_services *s,uint32_t at,void *out,uint32_t bytes)
{ return s->runtime->ops.read(s->runtime->ops.context,at,out,bytes); }
static int wr(struct ndis_nt_services *s,uint32_t at,const void *in,uint32_t bytes)
{ return s->runtime->ops.write(s->runtime->ops.context,at,in,bytes); }
static uint64_t divide(struct ndis_nt_services *s,uint64_t a,uint64_t b)
{
    if(!b || (a==0x8000000000000000ull && b==UINT64_MAX)) return fault(s,"nt-alldiv");
    bool neg=!!(a>>63)^!!(b>>63);if(a>>63) a=0-a;if(b>>63) b=0-b;
    uint64_t q=0,rem=0;
    for(unsigned bit=64;bit--;) {
        bool carry=!!(rem>>63);rem=(rem<<1)|((a>>bit)&1);
        if(carry || rem>=b) { rem-=b;q|=1ull<<bit; }
    }
    return neg?0-q:q;
}
/* ZwPowerInformation records (Microsoft CallNtPowerInformation levels 0, 1,
 * 4, 5 and 8; winnt.h SYSTEM_POWER_POLICY, SYSTEM_POWER_CAPABILITIES and
 * SYSTEM_BATTERY_STATE). Only cached provider facts and the settings the
 * console desktop reported are used; unknown battery values use the
 * BATTERY_UNKNOWN_* encodings. ReactOS NtPowerInformation for the input/size
 * statuses (it leaves levels 0, 1 and 8 unimplemented). */
#define NT_STATUS_NOT_IMPLEMENTED 0xc0000002u
#define NT_STATUS_BUFFER_TOO_SMALL 0xc0000023u
/* winnt.h (Wine; Microsoft POWER_ACTION_POLICY, SYSTEM_POWER_LEVEL). */
enum { NT_POWER_ACTION_NONE=0, NT_POWER_ACTION_SLEEP=2, NT_POWER_ACTION_HIBERNATE=3, NT_POWER_ACTION_SHUTDOWN_OFF=6 };
enum { NT_POWER_SYSTEM_UNSPECIFIED=0, NT_POWER_SYSTEM_SLEEPING1=2, NT_POWER_SYSTEM_HIBERNATE=5 };
#define NT_POWER_ACTION_QUERY_ALLOWED 0x1u
#define NT_POWER_ACTION_UI_ALLOWED 0x2u
#define NT_POWER_ACTION_OVERRIDE_APPS 0x4u
#define NT_POWER_ACTION_LOCK_CONSOLE 0x20000000u
#define NT_POWER_LEVEL_USER_NOTIFY_TEXT 0x1u
#define NT_POWER_LEVEL_USER_NOTIFY_SOUND 0x2u
#define NT_WINLOGON_LOCK_ON_SLEEP 0x1u
#define NT_DISCHARGE_POLICY_CRITICAL 0u
#define NT_DISCHARGE_POLICY_LOW 1u
void ndis_nt_power_defaults(const struct ndis_nt_power_facts *f,struct ciuki_power_policy2 *out)
{
    /* power_policy.c builtin[]: {standby, monitor, disks} per source. */
    static const uint32_t schemes[3][2][3]={{{1200,900,0},{1200,900,0}},{{1200,900,0},{300,120,0}},{{0,900,0},{0,900,0}}};
    unsigned k=f && f->batteries?1:f && f->apm?2:0;
    *out=(struct ciuki_power_policy2){.power_button=CIUKI_POWER_ACTION_SHUTDOWN,.lid=CIUKI_POWER_ACTION_NONE,
        .settings=CIUKI_POWER_SETTINGS_HIBERNATE,
        .low={1,10,CIUKI_POWER_ACTION_NONE,CIUKI_POWER_ALARM_MESSAGE},
        .critical={1,3,CIUKI_POWER_ACTION_STANDBY,CIUKI_POWER_ALARM_SOUND|CIUKI_POWER_ALARM_MESSAGE}};
    for(unsigned i=0;i<2;i++) {
        out->standby_seconds[i]=schemes[k][i][0];out->monitor_seconds[i]=schemes[k][i][1];out->disk_timeout[i]=schemes[k][i][2];
    }
}
static void put_action(uint8_t *at,uint32_t action,uint32_t flags,uint32_t event)
{ pe_put32(at,action);pe_put32(at+4,flags);pe_put32(at+8,event); }
/* A CiukiOS action as Windows' POWER_ACTION, with CiukiOS's fallback: an
 * unavailable Stand by or Hibernate shuts down (power_policy.c). */
static uint32_t nt_action(const struct ndis_nt_power_facts *f,bool hibernate,uint32_t action)
{
    if(action==CIUKI_POWER_ACTION_STANDBY) return f->standby?NT_POWER_ACTION_SLEEP:NT_POWER_ACTION_SHUTDOWN_OFF;
    if(action==CIUKI_POWER_ACTION_HIBERNATE) return hibernate?NT_POWER_ACTION_HIBERNATE:NT_POWER_ACTION_SHUTDOWN_OFF;
    return action==CIUKI_POWER_ACTION_SHUTDOWN?NT_POWER_ACTION_SHUTDOWN_OFF:NT_POWER_ACTION_NONE;
}
static uint32_t action_flags(uint32_t nt,bool password)
{
    uint32_t flags=nt?NT_POWER_ACTION_QUERY_ALLOWED|NT_POWER_ACTION_UI_ALLOWED:0;
    if(password && (nt==NT_POWER_ACTION_SLEEP || nt==NT_POWER_ACTION_HIBERNATE)) flags|=NT_POWER_ACTION_LOCK_CONSOLE;
    return flags;
}
static void policy_record(const struct ndis_nt_power_facts *f,unsigned source,uint8_t *out)
{
    struct ciuki_power_policy2 d;const struct ciuki_power_policy2 *p=&f->settings;
    if(!f->settings_valid) { ndis_nt_power_defaults(f,&d);p=&d; }
    bool hibernate=f->hibernate && (p->settings&CIUKI_POWER_SETTINGS_HIBERNATE);
    bool password=(p->settings&CIUKI_POWER_SETTINGS_PASSWORD)!=0;
    uint32_t sleepiest=hibernate?NT_POWER_SYSTEM_HIBERNATE:f->standby?NT_POWER_SYSTEM_SLEEPING1:NT_POWER_SYSTEM_UNSPECIFIED;
    uint32_t lightest=f->standby?NT_POWER_SYSTEM_SLEEPING1:sleepiest;
    pe_put32(out,1); /* Revision (powrprof's policy revision) */
    uint32_t a=nt_action(f,hibernate,p->power_button);put_action(out+4,a,action_flags(a,password),0);
    /* No sleep-button setting: a sleep key is a Stand by request (G11 PW-8). */
    a=f->standby?NT_POWER_ACTION_SLEEP:NT_POWER_ACTION_NONE;put_action(out+16,a,action_flags(a,password),0);
    a=nt_action(f,hibernate,p->lid);put_action(out+28,a,action_flags(a,password),0);
    pe_put32(out+40,NT_POWER_SYSTEM_UNSPECIFIED); /* LidOpenWake: no CiukiOS setting; firmware decides */
    /* Idle: the desktop's "System standby" timer, only while Stand by is available. */
    uint32_t idle=f->standby?p->standby_seconds[source]:0;
    a=idle?NT_POWER_ACTION_SLEEP:NT_POWER_ACTION_NONE;put_action(out+48,a,action_flags(a,password),0);
    pe_put32(out+60,idle);
    out[64]=0;out[65]=0; /* IdleSensitivity: input inactivity, no activity threshold; PO_THROTTLE_NONE */
    pe_put32(out+68,lightest);pe_put32(out+72,sleepiest);pe_put32(out+76,lightest);
    pe_put32(out+80,password?NT_WINLOGON_LOCK_ON_SLEEP:0);
    pe_put32(out+88,0);  /* DozeS4Timeout: no standby-to-hibernate timer */
    pe_put32(out+92,3);  /* BroadcastCapacityResolution: PBT_APMPOWERSTATUSCHANGE in 3 % steps (G11) */
    const struct ciuki_power_alarm_policy *alarm[2]={&p->critical,&p->low};
    for(unsigned i=0;i<2;i++) {
        uint8_t *level=out+96+(i==0?NT_DISCHARGE_POLICY_CRITICAL:NT_DISCHARGE_POLICY_LOW)*24;
        level[0]=alarm[i]->enabled!=0;pe_put32(level+4,alarm[i]->level);
        a=nt_action(f,hibernate,alarm[i]->action);
        put_action(level+8,a,(a?NT_POWER_ACTION_UI_ALLOWED:0)|(alarm[i]->flags&CIUKI_POWER_ALARM_FORCE?NT_POWER_ACTION_OVERRIDE_APPS:0),
                   (alarm[i]->flags&CIUKI_POWER_ALARM_MESSAGE?NT_POWER_LEVEL_USER_NOTIFY_TEXT:0)|
                   (alarm[i]->flags&CIUKI_POWER_ALARM_SOUND?NT_POWER_LEVEL_USER_NOTIFY_SOUND:0));
        pe_put32(level+20,a==NT_POWER_ACTION_SLEEP || a==NT_POWER_ACTION_HIBERNATE?lightest:NT_POWER_SYSTEM_UNSPECIFIED);
    }
    pe_put32(out+192,p->monitor_seconds[source]);
    pe_put32(out+212,p->disk_timeout[source]);
    out[217]=100;out[218]=100;out[219]=100; /* the processor is never throttled */
}
uint32_t ndis_nt_power_record(const struct ndis_nt_power_facts *f,uint32_t level,uint8_t out[NDIS_NT_POWER_RECORD],uint32_t *bytes)
{
    struct ndis_nt_power_facts none={.ac=1};if(!f) f=&none;
    for(unsigned i=0;i<NDIS_NT_POWER_RECORD;i++) out[i]=0;
    unsigned present=0;
    for(unsigned i=0;i<f->batteries && i<NDIS_NT_POWER_BATTERIES;i++) if(f->battery[i].present==1) present++;
    if(level==0 || level==1 || level==8) {
        /* Level 8 is the policy of the source in use: battery only when the
         * provider reports the AC line off (unknown is mains). */
        *bytes=NDIS_NT_POWER_RECORD;policy_record(f,level==8?(f->ac==0?1u:0u):level,out);return 0;
    }
    if(level==4) {
        *bytes=0x4c;
        out[0]=f->acpi;           /* PowerButtonPresent: ACPI fixed or control-method button */
        out[2]=f->lid;            /* LidPresent */
        out[3]=f->standby;        /* SystemS1: CiukiOS Stand by retains context */
        out[6]=f->hibernate;out[7]=f->soft_off; /* SystemS4, SystemS5 */
        out[8]=f->hibernate;      /* HiberFilePresent */
        out[11]=f->apm;           /* ApmPresent */
        out[0x1e]=present!=0;     /* SystemBatteriesPresent; BatteriesAreShortTerm FALSE */
        return 0;
    }
    if(level!=5) return NT_STATUS_NOT_IMPLEMENTED;
    *bytes=0x20;
    bool charging=false,discharging=false,capacity=present!=0,rate=present!=0,time=present!=0;
    uint32_t full=0,remaining=0,seconds=0;int64_t watts=0;
    for(unsigned i=0;i<f->batteries && i<NDIS_NT_POWER_BATTERIES;i++) {
        const __typeof__(f->battery[0]) *b=&f->battery[i];
        if(b->present!=1) continue;
        if(b->state<=0xff) { charging|=(b->state&2)!=0;discharging|=(b->state&1)!=0; }
        uint32_t scale=b->unit==0?1:b->unit==1 && b->voltage<UINT32_MAX?b->voltage:0;
        uint64_t f_mwh=(uint64_t)b->full*scale/(b->unit==1?1000:1),r_mwh=(uint64_t)b->remaining*scale/(b->unit==1?1000:1);
        if(b->unit==2) { f_mwh=100;r_mwh=b->remaining; } /* APM: percent only */
        if(!scale && b->unit!=2) capacity=false;
        if(b->full==UINT32_MAX || b->remaining==UINT32_MAX || f_mwh>UINT32_MAX || r_mwh>UINT32_MAX ||
           full>UINT32_MAX-f_mwh || remaining>UINT32_MAX-r_mwh) capacity=false;
        else { full+=(uint32_t)f_mwh;remaining+=(uint32_t)r_mwh; }
        if(b->unit!=0 || b->rate==UINT32_MAX) rate=false;
        else watts+=b->state<=0xff && (b->state&1)?-(int64_t)b->rate:(int64_t)b->rate;
        if(b->seconds==UINT32_MAX) time=false;else seconds+=b->seconds;
    }
    out[0]=f->ac==1 || (f->ac>2 && !present);   /* AcOnLine */
    out[1]=present!=0;out[2]=charging;out[3]=discharging;
    uint32_t fields[6]={capacity?full:UINT32_MAX,capacity?remaining:UINT32_MAX,
        rate && watts>=INT32_MIN && watts<=INT32_MAX?(uint32_t)(int32_t)watts:0x80000000u,
        time && out[3]?seconds:UINT32_MAX,0,0};
    for(unsigned i=0;i<6;i++) pe_put32(out+8+i*4,fields[i]);
    return 0;
}
static uint64_t power_information(struct ndis_nt_services *s,const uint32_t *a)
{
    if(s->runtime->host->irql) return fault(s,"nt-power-irql");
    struct ndis_nt_power_facts facts={.ac=1};uint8_t record[NDIS_NT_POWER_RECORD];uint32_t bytes=0;
    if(s->power && !s->power(s->context,&facts)) facts=(struct ndis_nt_power_facts){.ac=UINT32_MAX};
    uint32_t status=ndis_nt_power_record(&facts,a[0],record,&bytes);
    if(status) return status;
    /* Levels 0 and 1 with an input buffer set the system power policy
     * (CallNtPowerInformation); a driver changing the user's settings is
     * not implemented. Level 8 and the others take no input. */
    if((a[0]==0 || a[0]==1) && (a[1] || a[2])) return NT_STATUS_NOT_IMPLEMENTED;
    if(a[1] || a[2]) return NDIS_NT_INVALID;
    if(a[4]<bytes) return NT_STATUS_BUFFER_TOO_SMALL;
    return wr(s,a[3],record,bytes)?0:fault(s,"nt-power-output");
}
/* ZwOpenSection/ZwMapViewOfSection/ZwUnmapViewOfSection (Microsoft wdm
 * pages): the only named section is \\Device\\PhysicalMemory. Views are page
 * granular (offset rounded down, size rounded up and written back). Served:
 * firmware pages read-only, the host's own pool runs (its allocations and
 * common buffers) and its own device's memory BARs, read-only or read-write
 * as the protection and the section access allow. Other RAM is refused with
 * STATUS_ACCESS_DENIED and a record naming the driver and the range, so a
 * driver that needs more shows up in the log (lead decision, round 11). */
#define NT_STATUS_ACCESS_DENIED 0xc0000022u
#define NT_STATUS_OBJECT_NAME_NOT_FOUND 0xc0000034u
#define NT_STATUS_CONFLICTING_ADDRESSES 0xc0000018u
#define NT_STATUS_NOT_MAPPED_VIEW 0xc0000019u
#define NT_STATUS_INVALID_VIEW_SIZE 0xc000001fu
#define NT_STATUS_INVALID_PAGE_PROTECTION 0xc0000045u
#define NT_STATUS_SECTION_PROTECTION 0xc000004eu
#define NT_STATUS_INSUFFICIENT_RESOURCES 0xc000009au
#define NT_CURRENT_PROCESS 0xffffffffu
static int section_index(struct ndis_nt_services *s,uint32_t handle)
{ for(unsigned i=0;i<NDIS_NT_SECTIONS;i++) if(s->section[i].live && s->section[i].value==handle) return (int)i;return -1; }
static uint64_t open_section(struct ndis_nt_services *s,const uint32_t *a)
{
    static const char physical[]="\\Device\\PhysicalMemory";
    uint32_t oa[6];struct ndis_nt_string name;uint16_t text[sizeof(physical)-1];
    if(s->runtime->host->irql || !rd(s,a[2],oa,sizeof(oa))) return fault(s,"nt-section-open");
    if(oa[0]!=24 || (oa[3]&~0x7f2u)) return NDIS_NT_INVALID;
    if(oa[1]) return 0xc0000008u;
    if(!oa[2] || !rd(s,oa[2],&name,8) || (name.length&1) || name.length>name.maximum) return fault(s,"nt-section-name");
    bool match=name.length==2*(sizeof(physical)-1);
    if(match && !rd(s,name.buffer,text,name.length)) return fault(s,"nt-section-name");
    for(unsigned i=0;match && i<sizeof(physical)-1;i++) {
        unsigned x=text[i],y=(uint8_t)physical[i];
        if(oa[3]&0x40) { if(x>='a' && x<='z') x-=32;if(y>='a' && y<='z') y-=32; }
        if(x!=y) match=false;
    }
    if(!match) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    /* SECTION_QUERY/MAP_WRITE/MAP_READ/MAP_EXECUTE/EXTEND_SIZE, the standard
     * rights, MAXIMUM_ALLOWED and the generic rights (winnt.h); MAP_WRITE or
     * GENERIC_WRITE/ALL permit PAGE_READWRITE views of the served classes. */
    if(a[1]&~(0x1fu|0x1f0000u|0x02000000u|0xf0000000u)) return NT_STATUS_ACCESS_DENIED;
    unsigned slot=0;while(slot<NDIS_NT_SECTIONS && s->section[slot].live) slot++;
    if(slot==NDIS_NT_SECTIONS || s->next_handle==UINT32_MAX) return NT_STATUS_INSUFFICIENT_RESOURCES;
    uint32_t handle=s->next_handle+1;
    if(!wr(s,a[0],&handle,4)) return fault(s,"nt-section-output");
    s->next_handle=handle;s->section[slot].value=handle;s->section[slot].access=a[1];s->section[slot].live=true;return 0;
}
#define NT_SECTION_WRITE (0x2u|0x40000000u|0x10000000u|0x02000000u) /* MAP_WRITE, GENERIC_WRITE/ALL, MAXIMUM_ALLOWED */
/* First free page-aligned hole of the view space (views kept disjoint). */
static uint32_t view_address(const struct ndis_nt_services *s,uint32_t bytes)
{
    uint32_t at=NDIS_NT_VIEW_BASE;
    for(bool moved=true;moved;) {
        moved=false;
        for(unsigned i=0;i<NDIS_NT_VIEWS;i++) if(s->view[i].live && at<s->view[i].va+s->view[i].bytes && s->view[i].va<at+bytes)
            { at=s->view[i].va+s->view[i].bytes;moved=true; }
        if(at-NDIS_NT_VIEW_BASE>NDIS_NT_VIEW_SPACE-bytes) return 0;
    }
    return at;
}
static uint64_t map_section(struct ndis_nt_services *s,const uint32_t *a)
{
    uint32_t base,offset[2]={0,0},size;
    if(s->runtime->host->irql || !rd(s,a[2],&base,4) || (a[5] && !rd(s,a[5],offset,8)) || !rd(s,a[6],&size,4))
        return fault(s,"nt-section-map"); /* SectionOffset is optional: NULL maps from 0 */
    int section=section_index(s,a[0]);
    if(section<0 || a[1]!=NT_CURRENT_PROCESS) return 0xc0000008u;
    if(a[7]<1 || a[7]>2) return NDIS_NT_INVALID; /* ViewShare or ViewUnmap */
    uint32_t protect=a[9]&~0x200u; /* PAGE_NOCACHE follows the served class */
    if(protect!=0x02u && protect!=0x04u) return (protect&0xffu)==0x08u || (protect&0xffu)==0x40u?
        NT_STATUS_SECTION_PROTECTION:NT_STATUS_INVALID_PAGE_PROTECTION;
    bool write=protect==0x04u; /* PAGE_READWRITE needs map-read and map-write access */
    if(!(s->section[section].access&(0x4u|0x80000000u|0x10000000u|0x02000000u))) return NT_STATUS_ACCESS_DENIED;
    if(write && !(s->section[section].access&NT_SECTION_WRITE)) return NT_STATUS_ACCESS_DENIED;
    if(base) return NT_STATUS_CONFLICTING_ADDRESSES;
    if(!size) return NT_STATUS_INVALID_VIEW_SIZE;
    uint32_t delta=offset[0]&4095u,first=offset[0]-delta;
    if(offset[1] || size>NDIS_NT_VIEW_SPACE || delta+size>NDIS_NT_VIEW_SPACE) return NT_STATUS_INSUFFICIENT_RESOURCES;
    uint32_t bytes=(delta+size+4095u)&~4095u;
    if(bytes>UINT32_MAX-first) return NT_STATUS_INVALID_VIEW_SIZE;
    unsigned slot=0;while(slot<NDIS_NT_VIEWS && s->view[slot].live) slot++;
    uint32_t va=slot<NDIS_NT_VIEWS?view_address(s,bytes):0;
    if(!va) return NT_STATUS_INSUFFICIENT_RESOURCES;
    int run=ndis_nt_pool_run_of(s->runtime,first,bytes);
    unsigned kind=run>=0?NDIS_NT_VIEW_POOL:s->classify?s->classify(s->context,first,bytes):NDIS_NT_VIEW_NONE;
    if(kind==NDIS_NT_VIEW_NONE || (kind==NDIS_NT_VIEW_FIRMWARE && write) || !s->install ||
       s->install(s->context,kind,first,bytes,va,write,true)) {
        if(s->refused) s->refused(s->context,first,bytes,write);
        return NT_STATUS_ACCESS_DENIED;
    }
    if(run>=0 && !ndis_nt_pool_view(s->runtime,(unsigned)run,true)) {
        (void)s->install(s->context,kind,first,bytes,va,write,false);return NT_STATUS_INSUFFICIENT_RESOURCES;
    }
    s->view[slot].va=va;s->view[slot].physical=first;s->view[slot].bytes=bytes;s->view[slot].kind=(uint8_t)kind;
    s->view[slot].run=run>=0?(uint32_t)run:UINT32_MAX;s->view[slot].write=write;s->view[slot].live=true;
    offset[0]=first;
    if(!wr(s,a[2],&va,4) || (a[5] && !wr(s,a[5],offset,8)) || !wr(s,a[6],&bytes,4)) return fault(s,"nt-section-output");
    return 0;
}
static uint64_t unmap_section(struct ndis_nt_services *s,const uint32_t *a)
{
    if(s->runtime->host->irql) return fault(s,"nt-section-unmap");
    if(a[0]!=NT_CURRENT_PROCESS) return 0xc0000008u;
    for(unsigned i=0;i<NDIS_NT_VIEWS;i++) if(s->view[i].live && a[1]>=s->view[i].va && a[1]-s->view[i].va<s->view[i].bytes) {
        if(!s->install || s->install(s->context,s->view[i].kind,s->view[i].physical,s->view[i].bytes,s->view[i].va,s->view[i].write,false))
            return fault(s,"nt-section-revoke");
        if(s->view[i].kind==NDIS_NT_VIEW_POOL && !ndis_nt_pool_view(s->runtime,s->view[i].run,false))
            return fault(s,"nt-section-pool-view");
        s->view[i].live=false;return 0;
    }
    return NT_STATUS_NOT_MAPPED_VIEW;
}
/* Bounded cdecl CRT helpers. MSVC strncmp compares unsigned bytes and stops
 * at the first difference, NUL or count; a comparison longer than the bound
 * is a contained fault, never a truncated answer. */
#define CRT_BOUND 65536u
static uint64_t crt_strncmp(struct ndis_nt_services *s,uint32_t left,uint32_t right,uint32_t count)
{
    for(uint32_t i=0;i<count;i++) {
        uint8_t x,y;
        if(i==CRT_BOUND || left>UINT32_MAX-i || right>UINT32_MAX-i ||
           !rd(s,left+i,&x,1) || !rd(s,right+i,&y,1)) return fault(s,"nt-strncmp-bounds");
        if(x!=y) return (uint32_t)((int32_t)x-(int32_t)y);
        if(!x) break;
    }
    return 0;
}
static uint64_t crt_wcslen(struct ndis_nt_services *s,uint32_t text)
{
    for(uint32_t i=0;i<CRT_BOUND;i++) {
        uint16_t c;
        if(text>UINT32_MAX-2*i || !rd(s,text+2*i,&c,2)) return fault(s,"nt-wcslen-bounds");
        if(!c) return i;
    }
    return fault(s,"nt-wcslen-bounds");
}
uint64_t ndis_nt_service(struct ndis_nt_services *s,uint32_t op,uint32_t arguments)
{
    if(!s || !s->runtime || !ndis_host_live(s->runtime->host)) return NDIS_NT_CANCELLED;
    struct ndis_nt_runtime *r=s->runtime;uint32_t a[10]={0};
    if(op>=sizeof(specs)/sizeof(specs[0]) || (specs[op].args && !rd(s,arguments,a,specs[op].args*4))) return fault(s,"nt-service-arguments");
    uint8_t old=0;
    switch(op) {
    case 0:case 1: {
        uint8_t header[8];uint32_t next;
        if((a[0]&7) || !rd(s,a[0],header,8)) return fault(s,"nt-slist-header");
        uint32_t first=pe_u32(header);uint16_t depth=pe_u16(header+4),seq=pe_u16(header+6);
        if(op==1) {
            if(!a[1] || depth==65535 || !wr(s,a[1],&first,4)) return fault(s,"nt-slist-push");
            next=a[1];depth++;
        } else {
            if(!first) return 0;
            if(!depth || !rd(s,first,&next,4)) return fault(s,"nt-slist-pop");depth--;
        }
        pe_put32(header,next);pe_put16(header+4,depth);pe_put16(header+6,(uint16_t)(seq+1));
        if(!wr(s,a[0],header,8)) return fault(s,"nt-slist-write");return first;
    }
    case 2:return ndis_nt_free_mdl(r,a[0])?0:NDIS_NT_INVALID;
    case 3:
        if(r->host->irql>2) return fault(s,"nt-irp-irql");
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(r->lock[i].held) return fault(s,"nt-irp-spinlock");
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->irp[i].live && s->irp[i].address==a[0] &&
            s->irp[i].generation==r->host->generation) {
            uint32_t status[2];
            if(!rd(s,s->irp[i].status_address,status,8) || status[0]==0x103 ||
               status[1]>s->irp[i].maximum_information) return fault(s,"nt-irp-status");
            void (*complete)(void *,int32_t,uint32_t)=s->irp[i].complete;void *ctx=s->irp[i].context;
            s->irp[i].live=false;complete(ctx,(int32_t)status[0],status[1]);return 0;
        }
        return fault(s,"nt-irp-not-owned");
    case 4:return fault(s,"driver-bugcheck");
    case 5:return ndis_nt_lock_init(r,a[0])?0:NDIS_NT_INVALID;
    case 6:return 10000; /* actual PIT service: 1 ms in 100 ns units */
    case 7:return ndis_nt_lock(r,a[0],true,&old)?0:NDIS_NT_INVALID;
    case 8:return ndis_nt_unlock(r,a[0],true,0)?0:NDIS_NT_INVALID;
    case 9:
        if(a[4]) return fault(s,"nt-mdl-bugcheck-policy");
        return ndis_nt_map_mdl(r,a[0],a[1],a[2],a[3]);
    case 10:return ndis_nt_unicode_append(r,a[0],a[1],true);
    case 11:
        if(!a[1]) { struct ndis_nt_string empty;
            if(!rd(s,a[0],&empty,8)) return fault(s,"nt-unicode-null");
            empty.length=0;return wr(s,a[0],&empty,8)?0:fault(s,"nt-unicode-null"); }
        return ndis_nt_unicode_append(r,a[0],a[1],false);
    case 12: {
        uint32_t length=0;uint16_t ch=0;
        if(a[1]) for(;;) {
            if(length>=4096 || a[1]>UINT32_MAX-length || !rd(s,a[1]+length,&ch,2)) return fault(s,"nt-unicode-init");
            if(!ch) break;length+=2;
        }
        struct ndis_nt_string str={(uint16_t)length,a[1]?(uint16_t)(length+2):0,a[1]};
        return wr(s,a[0],&str,8)?0:fault(s,"nt-unicode-init-write");
    }
    case 13:case 14:case 15: {
        unsigned width=op==13?1:op==14?4:2;
        return s->mmio && s->mmio(s->context,a[0],width,a[1])?0:fault(s,"nt-mmio-ownership");
    }
    case 16: {
        if(r->host->irql) return fault(s,"nt-file-irql");
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->handle[i].live && s->handle[i].value==a[0]) { s->handle[i].live=false;return 0; }
        int section=section_index(s,a[0]); /* views outlive their section handle */
        if(section>=0) { s->section[section].live=false;return 0; }
        return 0xc0000008u;
    }
    case 17: {
        if(r->host->irql) return fault(s,"nt-file-irql");
        uint32_t attrs[6];struct ndis_nt_string name;
        /* Only declared read-only support files; no root handle, arbitrary
         * device namespace, writes, delete-on-close or kernel handles. */
        if(!rd(s,a[2],attrs,24) || attrs[0]!=24 || attrs[1] || !rd(s,attrs[2],&name,8) ||
           (name.length&1) || name.length>name.maximum || name.length>512) return NDIS_NT_INVALID;
        uint32_t status=NDIS_NT_NOT_FOUND,handle=0,information=0;
        if(a[1]&~(0x80000000u|0x00120089u) || a[5]&~(0x20u|0x40u|0x4000u) || a[4]&~7u) status=0xc0000022u;
        else for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->file[i].present && s->file[i].bytes==name.length) {
            bool same=true;uint16_t left,right;
            for(unsigned j=0;j<name.length;j+=2) {
                if(!rd(s,name.buffer+j,&left,2)) { same=false;break; }
                right=s->file[i].name[j/2];
                if(attrs[3]&0x40) { if(left>='a' && left<='z') left-=32;if(right>='a' && right<='z') right-=32; }
                if(left!=right) { same=false;break; }
            }
            unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->handle[slot].live) slot++;
            bool sharing=true;
            for(unsigned j=0;j<NDIS_NT_OBJECTS;j++) if(s->handle[j].live && s->handle[j].file==i &&
                (!(a[4]&1) || !(s->handle[j].share&1))) sharing=false;
            if(same && !sharing) { status=0xc0000043u;break; }
            if(same && s->next_handle<UINT32_MAX && slot<NDIS_NT_OBJECTS) {
                handle=++s->next_handle;s->handle[slot].value=handle;s->handle[slot].file=i;s->handle[slot].live=true;
                s->handle[slot].share=a[4];
                status=0;information=1;break;
            }
            if(same) { status=0xc000009au;break; }
        }
        uint32_t iosb[2]={status,information};
        if(!wr(s,a[0],&handle,4) || !wr(s,a[3],iosb,8)) return fault(s,"nt-file-output");return status;
    }
    case 18:return divide(s,(uint64_t)a[0]|(uint64_t)a[1]<<32,(uint64_t)a[2]|(uint64_t)a[3]<<32);
    case 19:return ((uint64_t)a[0]|(uint64_t)a[1]<<32)*((uint64_t)a[2]|(uint64_t)a[3]<<32);
    case 20: {
        if(a[2]>4096 || a[0]>UINT32_MAX-a[2] || a[1]>UINT32_MAX-a[2]) return fault(s,"nt-strncpy-bounds");
        bool end=false;for(uint32_t i=0;i<a[2];i++) {
            uint8_t ch=0;if(!end && !rd(s,a[1]+i,&ch,1)) return fault(s,"nt-strncpy-source");
            if(!ch) end=true;if(!wr(s,a[0]+i,&ch,1)) return fault(s,"nt-strncpy-destination");
        }
        return a[0];
    }
    case 21:return r->host->irql;
    case 22:
        return s->stall && !s->stall(s->context,a[0])?0:fault(s,"nt-stall-unqualified");
    case 23:return ndis_nt_lock(r,a[0],false,&old)?old:NDIS_NT_INVALID;
    case 24:return ndis_nt_unlock(r,a[0],false,(uint8_t)a[1])?0:NDIS_NT_INVALID;
    case 31:return a[1]<=1 && ndis_nt_event_init(r,a[0],a[1]==0,(int32_t)a[2],1)?0:fault(s,"nt-event-init");
    case 32:case 33: {
        int32_t previous;
        if(op==32 && (a[2] || !ndis_nt_event_set(r,a[0],1,&previous))) return fault(s,"nt-event-set");
        if(op==33 && !ndis_nt_event_reset(r,a[0],&previous)) return fault(s,"nt-event-reset");
        return (uint32_t)previous;
    }
    case 34:case 35: {
        uint32_t objects[NDIS_NT_OBJECTS];unsigned count=op==34?1:a[0];
        uint32_t timeout=op==34?a[4]:a[6];int64_t due;
        if((op==34 && (a[2] || a[3])) || (op==35 && (a[2]>1 || a[4] || a[5])) ||
           !count || count>NDIS_NT_OBJECTS || (count>3 && !a[7]) ||
           (timeout && !rd(s,timeout,&due,8))) return fault(s,"nt-wait-arguments");
        if(op==34) objects[0]=a[0];
        else if(!rd(s,a[1],objects,count*4)) return fault(s,"nt-wait-objects");
        return ndis_nt_wait_begin(r,objects,count,op==35 && a[2]==0,timeout?&due:0,false);
    }
    case 36:return ndis_nt_event_init(r,a[0],false,(int32_t)a[1],(int32_t)a[2])?0:fault(s,"nt-semaphore-init");
    case 37: {
        int32_t previous;
        if(a[3] || !ndis_nt_event_set(r,a[0],(int32_t)a[2],&previous)) return fault(s,"nt-semaphore-release");
        return (uint32_t)previous;
    }
    case 38:
        return ndis_nt_raise(r,(uint8_t)a[0],&old)?old:NDIS_NT_INVALID;
    case 39:
        return ndis_nt_lower(r,(uint8_t)a[0])?0:NDIS_NT_INVALID;
    case 40: {
        bool equal;
        return ndis_nt_unicode_equal(r,a[0],a[1],(a[2]&255)!=0,&equal)?equal:fault(s,"nt-equal-unicode");
    }
    case 41:return ndis_nt_callback_create(r,a[0],a[1],(a[2]&255)!=0,(a[3]&255)!=0);
    case 42:return ndis_nt_callback_register(r,a[0],a[1],a[2]);
    case 43:return ndis_nt_callback_unregister(r,a[0])?0:NDIS_NT_INVALID;
    case 44:return ndis_nt_callback_notify(r,a[0],a[1],a[2]);
    case 45:case 46: {
        uint32_t count;
        return ndis_nt_object_reference(r,a[0],op==45,&count)?count:NDIS_NT_INVALID;
    }
    case 47:return crt_strncmp(s,a[0],a[1],a[2]);
    case 48:return crt_wcslen(s,a[0]);
    case 49:return open_section(s,a);
    case 50:return map_section(s,a);
    case 51:return unmap_section(s,a);
    case 52:return power_information(s,a);
    default: {
        unsigned width=(op==25 || op==28)?1:(op==26 || op==29)?4:2;bool ok=false;
        uint32_t result=s->port?s->port(s->context,a[0],width,op>=28,a[1],&ok):0;
        return ok?result:fault(s,"nt-port-ownership");
    }
    }
}

int ndis_nt_irp_register(struct ndis_nt_services *s,uint32_t address,uint32_t status_address,
                         uint32_t maximum,void *ctx,void (*complete)(void *,int32_t,uint32_t))
{
    uint32_t status[2];
    if(!s || !s->runtime || !ndis_host_live(s->runtime->host) || !complete || !address ||
       !rd(s,status_address,status,8)) return 0;
    unsigned slot=NDIS_NT_OBJECTS;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        if(s->irp[i].live && s->irp[i].address==address) return 0;
        if(!s->irp[i].live && slot==NDIS_NT_OBJECTS) slot=i;
    }
    if(slot==NDIS_NT_OBJECTS) return 0;
    s->irp[slot]=(struct ndis_nt_irp){address,status_address,s->runtime->host->generation,maximum,ctx,complete,true};return 1;
}
void ndis_nt_services_stop(struct ndis_nt_services *s)
{
    if(!s) return;
    for(unsigned i=0;i<NDIS_NT_SECTIONS;i++) s->section[i].live=false;
    /* Views stay borrowed in the retained address space until it is
     * destroyed; nothing is freed through them, and a pool view keeps its
     * run's reference (the run is retained with the host). */
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        s->handle[i].live=false;
        if(s->irp[i].live) {
            s->irp[i].live=false;
            s->irp[i].complete(s->irp[i].context,(int32_t)NDIS_NT_CANCELLED,0);
        }
    }
}
