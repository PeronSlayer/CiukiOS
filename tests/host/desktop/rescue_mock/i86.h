#ifndef CIUKI_RESCUE_MOCK_I86_H
#define CIUKI_RESCUE_MOCK_I86_H
#include <stdint.h>
/* The mock observes named inputs. Real Watcom register layout is separately
 * checked by target compilation; preserve host pointer width for ES:EDI. */
union REGS {
    struct { uint16_t ax,bx,cx,dx; } w;
    struct { uint32_t eax,ebx,ecx,edx,esi;uintptr_t edi;unsigned cflag; } x;
};
struct SREGS { uint16_t es,cs,ss,ds,fs,gs; };
void segread(struct SREGS *);
int int386(int,const union REGS *,union REGS *);
int int386x(int,const union REGS *,union REGS *,struct SREGS *);
#endif
