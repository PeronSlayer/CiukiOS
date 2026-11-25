/* DDC2 transport through the pinned X server I2C module. No GPU recipes.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "services.h"
#include <ciuki/edid.h>
#include <string.h>

/* Integer adaptation of xorg-server 1.7.7 DDCModeDoInterlaceQuirks.
 * Copyright 2006 Luc Verhaegen.
 * Copyright 2008 Red Hat, Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sub license,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */
static void detailed_interlace(DisplayModePtr m)
{
    static const unsigned cea[][2] = {
        {1920,1080}, {720,480}, {1440,480}, {2880,480},
        {720,576}, {1440,576}, {2880,576}
    };
    for (unsigned i=0;i<sizeof(cea)/sizeof(*cea);i++) {
        if ((unsigned)m->HDisplay!=cea[i][0] || (unsigned)m->VDisplay!=cea[i][1]/2) continue;
        m->VDisplay*=2; m->VSyncStart*=2; m->VSyncEnd*=2;
        m->VTotal=m->VTotal*2|1;
    }
    m->Flags|=V_INTERLACE;
}

xf86MonPtr xf86DoEDID_DDC1(int index, DDC1SetSpeedProc speed, unsigned int (*read)(ScrnInfoPtr))
{ return NULL; }
xf86MonPtr xf86DoEEDID(int index,I2CBusPtr bus,Bool complete)
{
    if (!bus) return NULL;
    I2CDevRec device={.DevName="DDC2",.SlaveAddr=0xa0,.pI2CBus=bus};
    if (!xf86I2CDevInit(&device)) return NULL;
    enum { MAX_BLOCKS=8 };
    uint8_t *bytes=xcalloc(MAX_BLOCKS,128);
    uint8_t offset=0;
    Bool ok=bytes && xf86I2CWriteRead(&device,&offset,1,bytes,128);
    if(!ok || !ciuki_edid_valid(bytes) || !xddx_current || xddx_current->fault) {
        xf86DestroyI2CDevRec(&device,FALSE);xfree(bytes);return NULL;
    }
    unsigned blocks=1,wanted=complete?(unsigned)bytes[126]+1u:1u;
    /* E-DDC's segment-pointer device is needed only beyond block 1. The
     * cap bounds boot time and storage; incomplete raw data is not labelled
     * MONITOR_EDID_COMPLETE_RAWDATA. Unknown extensions remain available to
     * consumers, without inventing GPU-specific panel policy. */
    I2CDevRec segment={.DevName="E-DDC segment",.SlaveAddr=0x60,.pI2CBus=bus};
    bool segment_open=false;
    for(;blocks<wanted && blocks<MAX_BLOCKS;blocks++) {
        if(blocks>=2 && !(blocks&1)) {
            if(!segment_open)segment_open=xf86I2CDevInit(&segment);
            uint8_t number=(uint8_t)(blocks/2);
            if(!segment_open || !xf86I2CWriteRead(&segment,&number,1,NULL,0))break;
        }
        offset=(uint8_t)((blocks&1)*128);
        if(!xf86I2CWriteRead(&device,&offset,1,bytes+blocks*128,128) ||
           !ciuki_edid_checksum(bytes+blocks*128))break;
    }
    if(segment_open) {
        uint8_t zero=0; (void)xf86I2CWriteRead(&segment,&zero,1,NULL,0);
        xf86DestroyI2CDevRec(&segment,FALSE);
    }
    xf86DestroyI2CDevRec(&device,FALSE);
    xf86MonPtr mon=xcalloc(1,sizeof(*mon));
    if(!mon){xfree(bytes);return NULL;}
    mon->rawData=bytes;mon->scrnIndex=index;mon->no_sections=(int)blocks-1;
    if(blocks==(unsigned)bytes[126]+1u)mon->flags|=MONITOR_EDID_COMPLETE_RAWDATA;
    return mon;
}
xf86MonPtr xf86DoEDID_DDC2(int index,I2CBusPtr bus)
{ return xf86DoEEDID(index,bus,FALSE); }
xf86MonPtr xf86PrintEDID(xf86MonPtr mon) { return mon; }
Bool xf86SetDDCproperties(ScrnInfoPtr s,xf86MonPtr mon)
{
    if (!s || !s->monitor || !mon || !mon->rawData || !ciuki_edid_valid(mon->rawData)) return FALSE;
    /* Preserve detailed EDID timings as server monitor modes. Defaults remain
     * in the list, behind these monitor-provided modes (M_T_DRIVER). */
    s->monitor->DDC=mon;
    for(unsigned block=0;block<=(unsigned)mon->no_sections;block++) {
      const uint8_t *raw=mon->rawData+block*128;
      unsigned first=block?raw[2]:54,last=block?127:126;
      if(block && (raw[0]!=2 || first<4 || first>127))continue;
      for (unsigned at=first;at+18<=last;at+=18) {
        const uint8_t *d=raw+at;
        unsigned w=d[2]|(unsigned)(d[4]&240)<<4, h=d[5]|(unsigned)(d[7]&240)<<4;
        /* DDCModeFromDetailedTiming rejects tiny and stereo timings. */
        if (!(d[0]|d[1]) || (d[17]&0x60) || w<64 || h<64) continue;
        unsigned hb=d[3]|(unsigned)(d[4]&15)<<8, vb=d[6]|(unsigned)(d[7]&15)<<8;
        unsigned hs=d[8]|(unsigned)(d[11]&192)<<2, he=d[9]|(unsigned)(d[11]&48)<<4;
        unsigned vs=(d[10]>>4)|(unsigned)(d[11]&12)<<2, ve=(d[10]&15)|(unsigned)(d[11]&3)<<4;
        if (!hs || !he || hs+he>hb || !vs || !ve || vs+ve>vb) continue;
        DisplayModePtr m=xcalloc(1,sizeof(*m));
        if (!m) return FALSE;
        m->name="EDID"; m->status=MODE_OK; m->type=M_T_DRIVER;
        m->Clock=(d[0]|(unsigned)d[1]<<8)*10;
        m->HDisplay=w; m->HSyncStart=w+hs; m->HSyncEnd=w+hs+he; m->HTotal=w+hb;
        m->VDisplay=h; m->VSyncStart=h+vs; m->VSyncEnd=h+vs+ve; m->VTotal=h+vb;
        m->Flags=((d[17]&2)?V_PHSYNC:V_NHSYNC)|((d[17]&4)?V_PVSYNC:V_NVSYNC);
        if (d[17]&128) detailed_interlace(m);
        m->next=s->monitor->Modes;
        if (m->next) m->next->prev=m;
        s->monitor->Modes=m;
    }
    }
    return TRUE;
}
