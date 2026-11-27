/* Independent grammar oracle for the H2 PCI subset. This is not the
 * production parser and does not call uc3d_verify. Rule audit:
 * Linux v6.1 via_dri1.c:511–624,751–910,915–1120.
 * The full upstream accepts other packet classes that CiukiOS forbids.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef UC3D_HOST_ORACLE_H
#define UC3D_HOST_ORACLE_H
static bool drm_h2_oracle(const uint32_t *p,size_t count)
{
    static const unsigned char nontex[]={0x00,0x10,0x11,0x12,0x13,0x14,0x15,
        0x23,0x24,0x33,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,
        0x40,0x41,0x42,0x43,0x44,0x50,0x51,0x52,0x53,0x54,0x55,0x56,0x57,0x58,
        0x70,0x71,0x78,0x79,0x7a,0x7b,0x7c,0x7d};
    static const unsigned char tex[]={0,1,2,3,4,5,6,7,8,9,0x20,0x21,0x22,0x23,
        0x2b,0x2c,0x2d,0x2e,0x2f,0x30,0x31,0x32,0x33,0x34,0x4b,0x4c,0x51,0x52,
        0x77,0x78,0x79,0x7a,0x7b,0x7c,0x7d,0x7e,0x7f,0x80,0x81,0x82,0x83,
        0x85,0x86,0x87,0x88,0x89,0x8a,0x90,0x91,0x92,0x93};
    size_t at=0;
    unsigned multitex=0;
    while (at<count) {
        if (count-at<2 || p[at++]!=0xf210f110) return false;
        uint32_t type=p[at++]>>16;
        if (!type) {
            while (at<count && (p[at]&0xfe000000)==0xec000000) {
                uint32_t b=p[at++];
                if (at==count || (p[at]&0xfe000000)!=0xee000000) return false;
                uint32_t fire=p[at++]|0x00100300;
                unsigned stride=0;
                for (unsigned bit=7;bit<=14;bit++)
                    if (b&(1u<<bit)) stride+=(bit<9 && multitex) ? 2 : 1;
                if (!stride) return false; /* no progress is never a legal fixture */
                bool fired=false;
                while (at<count) {
                    if (p[at]==fire) { at++; fired=true; if (at<count && p[at]==fire) at++; break; }
                    if (p[at]==0xf210f110 || (p[at]&0xfff00000)==0xee100000 || count-at<stride) return false;
                    at+=stride;
                }
                if (!fired) return false;
            }
            continue;
        }
        const unsigned char *table=type==1 ? nontex : tex;
        size_t length=type==1 ? sizeof(nontex) : sizeof(tex);
        if (type!=1 && type!=2 && type!=0x102 && type!=0xfe02) return false;
        while (at<count && p[at]!=0xf210f110) {
            uint32_t word=p[at++]; unsigned sub=word>>24;
            if (word==0xcccccccc || (type==1 && word==0xdddddddd)) continue;
            if (type==0xfe02) {
                if (sub) return false;
                multitex=(word>>3)&1; continue;
            }
            bool found=false;
            for (size_t i=0;i<length;i++) if (sub==table[i]) found=true;
            if (!found) return false;
            if (type==1 && (sub==0x12 || sub==0x42) && (word&0xc000)) return false;
            if (type!=1 && sub==0x7b && (word&3)==2) return false;
            if (type!=1 && sub>=0x2b && sub<=0x34 && !(sub==0x2b && (word&0x80000)) && (word&0xfffff)) return false;
        }
    }
    return true;
}
#endif
