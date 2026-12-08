/* fx-m64true round 2 (lead directive item 3, decision 4): the display
 * driver's preferred default mode that failed its test is not applied again
 * on later boots, as Windows keeps display settings that failed its test
 * from being applied (Windows 98 Resource Kit, chapter 24 "Configuring
 * Display Resolution and Colors": settings changed without a reboot are
 * applied only after the driver accepts them; Automatic Skip Driver,
 * chapter 27, keeps a device off after a start that did not end).
 *
 * One machine record, /system/settings/display-default.cfg (the SETTINGS
 * folder, written atomically with fsync by cfg_write_at):
 *   schema=1
 *   state=attempt|failed
 *   mode=<width>x<height>x<bpp>
 *   pci=<vvvv>:<dddd>
 *   vram=<bytes>
 *   build=<kernel release>
 *   boot=<start number>      (round 4, optional: absent or 0 = unknown)
 * "attempt" is written before the desktop applies a natively set default
 * (CIUKI_DISPLAY_MODE_NATIVE|PREFERRED) and removed, durably, on the first
 * user input after a complete frame showed it (round 3); the kernel's
 * firmware fallback turns it into "failed" when the driver struck the mode,
 * and an attempt left by a boot that never got that far counts as failed. A record
 * whose adapter (PCI id, video memory) or kernel build (the display driver
 * is part of it) differs from this boot's is removed: new hardware or a new
 * driver gets its default tested again. Pure functions, host-tested by
 * tests/host/desktop/display_modes_test.c. */
#ifndef CIUKI_DESK_DISPLAY_DEFAULT_H
#define CIUKI_DESK_DISPLAY_DEFAULT_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/abi.h>

#define DESK_DISPLAY_DEFAULT_PATH "/system/settings/display-default.cfg"
#define DESK_DISPLAY_DEFAULT_TEMP "/system/settings/display-default.new"
#define DESK_DISPLAY_DEFAULT_TEXT 256u
enum { DESK_DD_NONE, DESK_DD_ATTEMPT, DESK_DD_FAILED };
/* What the start decision asks the caller to do with the record. */
enum { DESK_DD_KEEP, DESK_DD_REMOVE, DESK_DD_WRITE };
struct desk_display_default {
    int state;
    unsigned width, height, bpp;
    unsigned vendor, device;
    uint32_t vram;
    char build[64];
    uint32_t boot;      /* round 4 (review R3): this start's number (recovery status "boots"), 0 unknown */
};

static inline int desk_dd_number(const char *s, size_t n, unsigned base, uint32_t *out)
{
    uint64_t v=0;
    if (!n || n>10) return -1;
    for (size_t i=0;i<n;i++) {
        unsigned c=(unsigned char)s[i], digit;
        if (c>='0' && c<='9') digit=c-'0';
        else if (base==16 && c>='a' && c<='f') digit=c-'a'+10;
        else return -1;
        v=v*base+digit;
        if (v>UINT32_MAX) return -1;
    }
    *out=(uint32_t)v;
    return 0;
}
/* 0 parsed, -1 malformed (the caller removes a malformed record). */
static inline int desk_dd_parse(const char *text, size_t n, struct desk_display_default *r)
{
    memset(r,0,sizeof(*r));
    unsigned seen=0;
    for (size_t at=0;at<n;) {
        size_t end=at;
        while (end<n && text[end]!='\n') end++;
        if (end==n) return -1;
        const char *line=text+at; size_t len=end-at;
        const char *eq=memchr(line,'=',len);
        if (!eq) return -1;
        size_t key=(size_t)(eq-line); const char *v=eq+1; size_t vn=len-key-1;
        uint32_t a,b,c;
        if (key==6 && !memcmp(line,"schema",6)) {
            if (vn!=1 || v[0]!='1') return -1;
            seen|=1;
        } else if (key==5 && !memcmp(line,"state",5)) {
            if (vn==7 && !memcmp(v,"attempt",7)) r->state=DESK_DD_ATTEMPT;
            else if (vn==6 && !memcmp(v,"failed",6)) r->state=DESK_DD_FAILED;
            else return -1;
            seen|=2;
        } else if (key==4 && !memcmp(line,"mode",4)) {
            const char *x1=memchr(v,'x',vn); if (!x1) return -1;
            const char *x2=memchr(x1+1,'x',vn-(size_t)(x1+1-v)); if (!x2) return -1;
            if (desk_dd_number(v,(size_t)(x1-v),10,&a) || desk_dd_number(x1+1,(size_t)(x2-x1-1),10,&b) ||
                desk_dd_number(x2+1,vn-(size_t)(x2+1-v),10,&c) || !a || !b || (c!=16 && c!=24 && c!=32) ||
                a>65535 || b>65535) return -1;
            r->width=a; r->height=b; r->bpp=c; seen|=4;
        } else if (key==3 && !memcmp(line,"pci",3)) {
            if (vn!=9 || v[4]!=':' || desk_dd_number(v,4,16,&a) || desk_dd_number(v+5,4,16,&b)) return -1;
            r->vendor=a; r->device=b; seen|=8;
        } else if (key==4 && !memcmp(line,"vram",4)) {
            if (desk_dd_number(v,vn,10,&a)) return -1;
            r->vram=a; seen|=16;
        } else if (key==5 && !memcmp(line,"build",5)) {
            if (vn>=sizeof(r->build)) return -1;
            for (size_t i=0;i<vn;i++) if ((unsigned char)v[i]<0x20 || (unsigned char)v[i]>0x7e) return -1;
            memcpy(r->build,v,vn); r->build[vn]=0; seen|=32;
        } else if (key==4 && !memcmp(line,"boot",4)) {
            if (desk_dd_number(v,vn,10,&a)) return -1;
            r->boot=a;
        } else return -1;
        at=end+1;
    }
    return seen==63 ? 0 : -1;
}
static inline int desk_dd_format(const struct desk_display_default *r, char *out, size_t cap)
{
    int n=snprintf(out,cap,"schema=1\nstate=%s\nmode=%ux%ux%u\npci=%04x:%04x\nvram=%u\nbuild=%s\nboot=%u\n",
        r->state==DESK_DD_FAILED ? "failed" : "attempt",r->width,r->height,r->bpp,r->vendor&0xffffu,
        r->device&0xffffu,(unsigned)r->vram,r->build,(unsigned)r->boot);
    return n>0 && (size_t)n<cap ? n : -1;
}
/* The same adapter and display driver: PCI id, video memory and kernel
 * build (the drivers are built with it). */
static inline int desk_dd_same_identity(const struct desk_display_default *r,
                                        const struct ciuki_display_info *info, const char *build)
{
    return r->vendor==info->pci_vendor && r->device==info->pci_device && r->vram==info->vram_bytes &&
           !strncmp(r->build,build ? build : "",sizeof(r->build));
}
static inline void desk_dd_identity(struct desk_display_default *r, const struct ciuki_display_info *info,
                                    const char *build)
{
    r->vendor=info->pci_vendor; r->device=info->pci_device; r->vram=info->vram_bytes;
    snprintf(r->build,sizeof(r->build),"%s",build ? build : "");
}
/* The start decision for a desktop with no saved choice. Returns the mode to
 * apply (0: none) and sets *action for the record (with *next to write) and
 * *skipped when a failed default was passed over. The alternative to a
 * failed default is the firmware 16 bpp mode of its size (the kernel's own
 * fallback, Windows 98 Setup's High Color), never another native mode.
 * Round 4 (review R3): boot is this start's number (the recovery status's
 * "boots", 0 when unknown). An attempt that this very start wrote is no
 * unfinished attempt of an earlier one: a desktop PID 1 restarted within
 * the same start (power_end.c) finds the native mode still in force, so it
 * *resumed the attempt (*resumed=1, the record kept, no mode to set) and
 * the user's first real press still ends it. An attempt of this start whose
 * mode is no longer in force (the kernel fell back) stays failed. */
static inline uint16_t desk_dd_choose(const struct ciuki_display_info *info, const struct desk_display_default *record,
                                      int have, const char *build, unsigned boot, int *action,
                                      struct desk_display_default *next, int *skipped, int *resumed)
{
    const struct desk_display_default copy=*record, *rec=&copy;   /* next may alias record */
    *action=DESK_DD_KEEP; *skipped=0; *resumed=0;
    memset(next,0,sizeof(*next));
    const struct ciuki_display_mode *preferred=0;
    for (unsigned i=0;i<info->mode_count && i<CIUKI_DISPLAY_MAX_MODES;i++)
        if (info->modes[i].linear & CIUKI_DISPLAY_MODE_PREFERRED) { preferred=&info->modes[i]; break; }
    if (have && !desk_dd_same_identity(rec,info,build)) { *action=DESK_DD_REMOVE; have=0; }
    if (!preferred) return 0;
    int failed=have && (rec->state==DESK_DD_ATTEMPT || rec->state==DESK_DD_FAILED) &&
        rec->width==preferred->width && rec->height==preferred->height && rec->bpp==preferred->bpp;
    /* Round 2 (review F2): the resume asks for the native mode itself in force. The kernel always fills "current"
     * (display.c), and a firmware mode of the native geometry (the 16 bpp fallback of the same size, which can be
     * marked preferred too) must not look like the attempt's mode: the native mode that just failed would be re-armed. */
    if (failed && boot && rec->state==DESK_DD_ATTEMPT && rec->boot==boot &&
        (preferred->linear & CIUKI_DISPLAY_MODE_NATIVE) && preferred->current) {
        memset(next,0,sizeof(*next));
        *next=*rec; *resumed=1;
        return 0;
    }
    if (failed) {
        *skipped=1;
        if (rec->state==DESK_DD_ATTEMPT) { *next=*rec; next->state=DESK_DD_FAILED; *action=DESK_DD_WRITE; }
        for (unsigned i=0;i<info->mode_count && i<CIUKI_DISPLAY_MAX_MODES;i++) {
            const struct ciuki_display_mode *m=&info->modes[i];
            if (!(m->linear & CIUKI_DISPLAY_MODE_LINEAR) || (m->linear & (CIUKI_DISPLAY_MODE_NATIVE|CIUKI_DISPLAY_MODE_X1R5G5B5)) || m->bpp!=16 ||
                m->width!=preferred->width || m->height!=preferred->height) continue;
            if (m->current || (m->width==info->width && m->height==info->height && m->bpp==info->bpp && m->pitch==info->pitch))
                return 0;
            return m->id;
        }
        return 0;
    }
    if (preferred->current || (preferred->width==info->width && preferred->height==info->height &&
        preferred->bpp==info->bpp && preferred->pitch==info->pitch)) return 0;
    if (preferred->linear & CIUKI_DISPLAY_MODE_NATIVE) {
        next->state=DESK_DD_ATTEMPT; next->width=preferred->width; next->height=preferred->height;
        next->bpp=preferred->bpp; desk_dd_identity(next,info,build); next->boot=boot;
        *action=DESK_DD_WRITE;
    }
    return preferred->id;
}
/* fx-m64true round 3 (review F2b): was the record's native mode struck?
 * The display driver withdraws a native mode that failed its functional
 * check from the inventory (and offers none once its engine is
 * quarantined); a refusal that is no fault (out of memory, busy, a lease
 * it could not take) leaves the mode listed. Only a struck mode is
 * recorded as failed. */
static inline int desk_dd_struck(const struct ciuki_display_info *info, const struct desk_display_default *r)
{
    for (unsigned i=0;i<info->mode_count && i<CIUKI_DISPLAY_MAX_MODES;i++) {
        const struct ciuki_display_mode *m=&info->modes[i];
        if ((m->linear & CIUKI_DISPLAY_MODE_NATIVE) && m->width==r->width && m->height==r->height && m->bpp==r->bpp)
            return 0;
    }
    return 1;
}
/* Round 3 (review F1): the attempt ends when the user has handled the
 * picture, not when a frame was committed: the first user input after the
 * first complete frame of the default (the desktop's first_input_handled).
 * A panel left dark shows no picture to act on; the user powers off, the
 * attempt stays, and the next boot uses the firmware 16 bpp mode.
 * desk_dd_settle runs once per desktop turn with the frame commit's
 * outcome (+1 the default shown, -1 the kernel's fallback replaced it, 0
 * none) and the desktop's count of confirming inputs (desk_dd_confirms,
 * round 4: real hardware presses only). */
/* Round 4 (review R3): this start's number for the record: the recovery status's boot counter, which the boot
 * status record bumps once per start and never reuses (bootstat.c refuses to bind rather than publish an
 * identity reused across starts); 0 when the status is unavailable or not valid. */
static inline unsigned desk_dd_boot_number(int have, const struct ciuki_recovery_status *s)
{
    return have && (s->flags & CIUKI_RECOVERY_VALID) ? s->boots : 0;
}
/* Round 4 (review R2): what confirms the picture. Only a press the user made
 * on real hardware: a key press (value 1, not a release or an auto-repeat)
 * or a button press, from the kernel's native, firmware or USB input source
 * (ciuki/input.h INPUT_NATIVE, INPUT_FIRMWARE, INPUT_USB). Not pointer
 * motion (a touchpad brushed to wake a dark panel), not the release of a
 * key pressed before the picture, and not the desktop's own or the
 * accessibility layer's synthesised events (MouseKeys, SerialKeys, text
 * injection: source DESK_ACCESS_SOURCE or 2 with type TEXT). */
static inline int desk_dd_confirms(const struct ciuki_input_event *in)
{
    if (!in || in->source<1 || in->source>3) return 0;
    return (in->type==CIUKI_INPUT_KEY && in->value==1) || (in->type==CIUKI_INPUT_BUTTON && in->value);
}
enum { DESK_DD_SETTLE_NONE, DESK_DD_SETTLE_SHOWN, DESK_DD_SETTLE_CONFIRMED, DESK_DD_SETTLE_REPLACED };
struct desk_dd_pending {
    int armed, shown;
    uint64_t inputs;     /* confirming inputs when the frame showed the default */
};
static inline int desk_dd_settle(struct desk_dd_pending *p, int outcome, uint64_t inputs)
{
    if (!p->armed) return DESK_DD_SETTLE_NONE;
    if (outcome<0) { p->armed=p->shown=0; return DESK_DD_SETTLE_REPLACED; }
    if (outcome>0 && !p->shown) { p->shown=1; p->inputs=inputs; return DESK_DD_SETTLE_SHOWN; }
    if (p->shown && inputs!=p->inputs) { p->armed=p->shown=0; return DESK_DD_SETTLE_CONFIRMED; }
    return DESK_DD_SETTLE_NONE;
}
#endif
