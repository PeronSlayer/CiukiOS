/* Native DDC capability: upstream 1.7.7 I2C and EDID services, shared by
 * every family selecting XDDX_NATIVE_DDC. SPDX-License-Identifier: MIT */
#define _PARSE_EDID_
#include "xddx.h"
#include "xf86DDC.h"
#include "xf86Modes.h"
#include <sys/time.h>
#include <string.h>
#define X_GETTIMEOFDAY(v) gettimeofday((v), NULL)
#define fabs __builtin_fabs
/* There is no X SIGIO input handler in this serialized kernel provider. */
static int xf86BlockSIGIO(void) { return 0; }
static void xf86UnblockSIGIO(int previous) { (void)previous; }
static int monitor_strcmp(const char *a, const char *b)
{ while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
#define strcmp monitor_strcmp
static int monitor_name_to(char *out, size_t n, const char *format, int width, int height)
{
    (void)format;
    char buf[32], digits[16]; unsigned at=0;
    unsigned sizes[2]={(unsigned)width,(unsigned)height};
    for (unsigned i=0;i<2;i++) {
        unsigned v=sizes[i],count=0;
        do { digits[count++]=(char)('0'+v%10);v/=10; } while(v);
        while(count)buf[at++]=digits[--count];
        if (!i)buf[at++]='x';
    }
    for(unsigned i=0;i<at && i+1<n;i++)out[i]=buf[i];
    if(n)out[at<n?at:n-1]=0;
    return (int)at;
}
static char *monitor_name(const char *format,int width,int height)
{
    char *name=xalloc(32);
    if(name)monitor_name_to(name,32,format,width,height);
    return name;
}
static char *monitor_strdup(const char *s)
{ size_t n=strlen(s)+1;char *p=xalloc(n);if(p)memcpy(p,s,n);return p; }
#define xnfstrdup monitor_strdup
#define XNFprintf monitor_name
#define snprintf monitor_name_to
void xf86DeleteMode(DisplayModePtr *head,DisplayModePtr mode)
{
    if(mode->prev)mode->prev->next=mode->next;else *head=mode->next;
    if(mode->next)mode->next->prev=mode->prev;
    xfree(mode->name);xfree(mode);
}
void xf86PrintModeline(int screen,DisplayModePtr mode){(void)screen;(void)mode;}
/* GTF's nearest-even rint without a host libm or kernel FPU dependency. */
static double monitor_rint(double value)
{
    union {double d;uint64_t u;} v={value};
    unsigned exponent=(unsigned)(v.u>>52)&2047;
    if(exponent>=1075)return value;
    uint64_t sign=v.u&0x8000000000000000ull,magnitude=v.u&0x7fffffffffffffffull;
    if(exponent<1023){v.u=sign|(magnitude>0x3fe0000000000000ull?0x3ff0000000000000ull:0);return v.d;}
    unsigned shift=1075-exponent;uint64_t mask=(1ull<<shift)-1,half=1ull<<(shift-1),rest=magnitude&mask;
    magnitude&=~mask;
    if(rest>half || (rest==half && (magnitude&(half<<1))))magnitude+=half<<1;
    v.u=sign|magnitude;return v.d;
}
#define rint monitor_rint
#define SYNC_TOLERANCE 0.01
#include "gen/xf86Modes-selected.c.inc"
#include "gen/xf86cvt.c.inc"
#include "gen/xf86gtf.c.inc"
#include "gen/xf86i2c.c.inc"
#include "gen/ddc.c.inc"
#include "gen/interpret_edid.c.inc"
#include "gen/xf86EdidModes.c.inc"

Bool xddx_monitor_mode_allowed(ScrnInfoPtr scrn, DisplayModePtr mode)
{
    MonPtr mon=scrn->monitor;
    if(!mon || !mon->DDC)return TRUE;
    DisplayModePtr next=mode->next;
    mode->next=NULL;
    xf86ValidateModesSync(scrn,mode,mon);
    mode->next=next;
    return mode->status==MODE_OK && (!mon->maxPixClock || mode->Clock<=mon->maxPixClock);
}

/* Clear registrations before the X allocation owner is freed; the next
 * server generation must never walk an old I2C bus/device list. */
void xddx_monitor_forget(int screen)
{
    I2CBusPtr *at = &I2CBusList;
    while (*at) {
        if (screen < 0 || (*at)->scrnIndex == screen) *at = (*at)->NextBus;
        else at = &(*at)->NextBus;
    }
}
