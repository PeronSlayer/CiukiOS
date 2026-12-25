/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the complete, unmodified Linux v6.12 drivers/pcmcia/cistpl.c
 * (third_party/linux-pcmcia-6.12, git blob d018f36f3a89), compiled under the
 * port's private Linux API (pcmcia_linux.h). No upstream line is changed;
 * the warnings below are those Linux's own build does not enable
 * (scripts/Makefile.extrawarn, Makefile: -Wno-pointer-sign,
 * -Wno-sign-compare, -Wno-unused-*). */
#define PCL_UNIT cistpl
#include "pcmcia_linux.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wgnu-variable-sized-type-not-at-end"
#include "../../../../third_party/linux-pcmcia-6.12/drivers/pcmcia/cistpl.c"
#pragma clang diagnostic pop

/* NDIS's attribute space is not limited to the CIS tuple region. This is
 * the donor's direct-attribute window walk without its 512-byte CIS parser
 * guard. Offsets/counts are compacted (only even physical bytes). The
 * caller holds ops_mutex and the bound insertion's in-flight reference.
 * No source line or external symbol of the included donor is replaced. */
unsigned pcc_attribute_window(struct pcmcia_socket *s,bool write,u_int offset,void *buffer,u_int bytes)
{
    if(!buffer || !bytes || offset>UINT_MAX/2u || bytes-1u>UINT_MAX/2u-offset || !s->map_size) return 0;
    u_int address=offset*2u,done=0;
    u_int flags=MAP_ACTIVE|MAP_ATTRIB|(cis_width?MAP_16BIT:0);
    while(done<bytes) {
        u_int card_offset=address&~(s->map_size-1u);
        u_char __iomem *base=set_cis_map(s,card_offset,flags);
        if(!base) break;
        u_int in_window=address&(s->map_size-1u);
        do {
            u_char *p=(u_char *)buffer+done;
            if(write) writeb(*p,base+in_window);else *p=readb(base+in_window);
            done++;in_window+=2u;address+=2u;
        } while(done<bytes && in_window<s->map_size);
    }
    return done;
}
