/* Guest VBE tuples and their optional physical counterparts.
 * Only the four legacy tuples have native DMT programming sequences.
 * Other tuples use BIOS modes or the scaled VM-buffer presenter.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_VIDEO_MODES_H
#define CIUKI_DOS_VIDEO_MODES_H
#include <stdint.h>
#include <ciuki/boot_info.h>
struct dos_video_mode {
    uint16_t number, width, height, pitch;
    uint8_t bpp;
    uint32_t clock_khz;
    uint16_t firmware_mode; /* zero: VM-only or the legacy provider sequence */
};
#define DOS_VBE_BYTES (16u * 1024u * 1024u)
#define DOS_VBE_LEGACY_BYTES (1024u * 1024u)
/* A VM-local physical token, never a host BAR or firmware pointer. */
#define DOS_VBE_PHYS 0xE0000000u
/* IDs name resolution/depth tuples from the immutable boot inventory.
 * Group zero is the boot desktop size, so it survives a full table. The
 * existing window presenter supplies formats without an exact hardware
 * counterpart; firmware_mode stays zero for those VM-only formats. */
#define DOS_VBE_DETECTED_FIRST 0x140u
#define DOS_VBE_DETECTED_COUNT 192u
#include <ciuki/ckm_export.h>
/* Defined by core/display.c; module exports (CIRRUS.CKM's mode provider). */
CKM_EXPORT extern const struct dos_video_mode *dos_video_hardware_mode(uint16_t) __attribute__((weak));
extern int dos_video_hardware_available(uint16_t) __attribute__((weak));
/* Exact BIOS IDs take precedence over the historical synthetic aliases. */
CKM_EXPORT extern const struct dos_video_mode *dos_video_firmware_mode(uint16_t) __attribute__((weak));
/* fx-vbefull: the firmware's own answers, from the loader's boot capture
 * (core/vbe_firmware.c, ciuki/vbe_firmware.h): the complete 256-byte
 * ModeInfoBlock (VBE Function 01h) of a firmware table ID, and the
 * VbeInfoBlock's OemProductRev string ("" when the firmware has none). NULL
 * when the loader gave no capture, or none for that mode. */
extern const uint8_t *dos_video_firmware_info(uint16_t) __attribute__((weak));
extern const char *dos_video_firmware_revision(void) __attribute__((weak));
static inline int dos_video_detected_mode(const struct ciuki_boot_display *d,uint16_t current,
                                          uint16_t number,struct dos_video_mode *out)
{
    if (number<DOS_VBE_DETECTED_FIRST || number>=DOS_VBE_DETECTED_FIRST+DOS_VBE_DETECTED_COUNT ||
        !d->mode_count || d->tag!=CBI_DISPLAY_TAG) return 0;
    unsigned count=d->mode_count<CBI_DISPLAY_MAX ? d->mode_count : CBI_DISPLAY_MAX;
    unsigned first=0;
    for (unsigned i=0;i<count;i++) if (d->modes[i].id==current) { first=i;break; }
    unsigned wanted=(number-DOS_VBE_DETECTED_FIRST)/4,chosen=first,group=0;
    if (wanted) {
        chosen=count;
        for (unsigned i=0;i<count;i++) {
            const struct ciuki_boot_display_mode *m=&d->modes[i];
            if (m->width<320 || m->height<200 ||
                (m->width==d->modes[first].width && m->height==d->modes[first].height)) continue;
            int duplicate=0;
            for (unsigned j=0;j<i;j++) if (d->modes[j].width==m->width && d->modes[j].height==m->height)
                duplicate=1;
            if (!duplicate && ++group==wanted) { chosen=i;break; }
        }
        if (chosen==count) return 0;
    }
    const struct ciuki_boot_display_mode *m=&d->modes[chosen];
    if (m->width<320 || m->width>2048 || m->height<200 || m->height>2048) return 0;
    static const uint8_t depths[]={8,15,16,32};
    unsigned bpp=depths[(number-DOS_VBE_DETECTED_FIRST)%4];
    unsigned pitch=(m->width*((bpp+7)/8)+3u)&~3u,firmware=0;
    for (unsigned i=0;i<count;i++) {
        const struct ciuki_boot_display_mode *v=&d->modes[i];
        if (v->width==m->width && v->height==m->height && v->bpp==bpp) {
            pitch=v->pitch;firmware=v->id;
            if (v->id==current) break;
        }
    }
    if (pitch<m->width*((bpp+7)/8) || pitch*m->height>DOS_VBE_BYTES) return 0;
    *out=(struct dos_video_mode){number,m->width,m->height,pitch,bpp,0,firmware};
    return 1;
}
static inline int dos_video_native_legacy(uint16_t mode)
{ return mode==0x101 || mode==0x103 || mode==0x111 || mode==0x114; }
static inline const struct dos_video_mode *dos_video_mode(uint16_t number)
{
    const struct dos_video_mode *physical=dos_video_firmware_mode ? dos_video_firmware_mode(number) : 0;
    if (physical) return physical;
    static const struct dos_video_mode modes[] = {
        {0x101,640,480,640,8,25175,0}, {0x103,800,600,800,8,40000,0},
        {0x111,640,480,1280,16,25175,0}, {0x114,800,600,1600,16,40000,0},
        {0x120,320,200,320,8,0,0},{0x121,320,200,640,15,0,0},
        {0x122,320,200,640,16,0,0},{0x123,320,200,1280,32,0,0},
        {0x124,320,240,320,8,0,0},{0x125,320,240,640,15,0,0},
        {0x126,320,240,640,16,0,0},{0x127,320,240,1280,32,0,0},
        {0x128,400,300,400,8,0,0},{0x129,400,300,800,15,0,0},
        {0x12a,400,300,800,16,0,0},{0x12b,400,300,1600,32,0,0},
        {0x12c,512,384,512,8,0,0},{0x12d,512,384,1024,15,0,0},
        {0x12e,512,384,1024,16,0,0},{0x12f,512,384,2048,32,0,0},
        {0x130,640,400,640,8,0,0},{0x131,640,400,1280,15,0,0},
        {0x132,640,400,1280,16,0,0},{0x133,640,400,2560,32,0,0}
    };
    for (unsigned i=0;i<sizeof(modes)/sizeof(modes[0]);i++)
        if (modes[i].number==number) return &modes[i];
    return dos_video_hardware_mode ? dos_video_hardware_mode(number) : 0;
}
static inline uint32_t dos_video_frame_us(const struct dos_video_mode *m)
{
    if (!m->clock_khz) return 16667; /* VM refresh, never claimed scanout evidence */
    unsigned pixels=m->width==640 ? 800u*525u : 1056u*628u;
    return pixels*1000u/m->clock_khz;
}
#endif
