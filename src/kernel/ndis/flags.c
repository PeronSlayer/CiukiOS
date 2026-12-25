/* Intel SDM Vol. 2 PUSHF/POPF/IRET/INT3; PE base relocations.
 * See docs/design/ndis-user-host.md. SPDX-License-Identifier: GPL-2.0-only */
#include "flags.h"
#include "x87.h"
#include "scan.h"
#include "userhost.h"
#include "vxd_provider.h"
#include "system_vm_native.h"
#pragma weak ndis_system_vm_native_target
#pragma weak ndis_system_vm_native_transfer
#pragma weak ndis_system_vm_native_transfer_abort
#pragma weak ndis_vxd_provider_call
#pragma weak ndis_vxd_provider_native_call
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
void ndis_flags_release(struct ndis_flag_table *t)
{
    if(!t) return;
    if(t->imports && t->import_release) t->import_release(t->import_context,t->imports,t->import_bytes);
    if(t->extra && t->import_release) t->import_release(t->import_context,t->extra,t->extra_capacity*(uint32_t)sizeof(*t->extra));
    t->extra=0;t->extra_capacity=0;t->site_allocate=0;
    t->imports=0;t->import_bytes=0;t->import_context=0;t->import_release=0;t->sealed=false;t->count=0;
}
static int site_room(struct ndis_flag_table *t)
{
    if(t->count<NDIS_FLAG_SITES+t->extra_capacity) return 1;
    if(!t->site_allocate || !t->import_release) return 0;
    uint64_t capacity=t->extra_capacity?(uint64_t)t->extra_capacity*2:256u;
    if(capacity>UINT32_MAX/sizeof(*t->extra) || capacity>UINT32_MAX-NDIS_FLAG_SITES) return 0;
    struct ndis_flag_site *extra=t->site_allocate(t->import_context,(uint32_t)(capacity*sizeof(*extra)));
    if(!extra) return 0;
    if(t->extra) {
        memcpy(extra,t->extra,t->extra_capacity*sizeof(*extra));
        t->import_release(t->import_context,t->extra,t->extra_capacity*(uint32_t)sizeof(*extra));
    }
    t->extra=extra;t->extra_capacity=(uint32_t)capacity;return 1;
}
void ndis_flags_workspace_release(struct ndis_flag_workspace *w)
{
    if(!w) return;
    if(w->grown && w->release) w->release(w->context,w->grown,w->capacity*(uint32_t)sizeof(*w->grown));
    if(w->grown && w->count>NDIS_RELOC_OPERANDS) w->count=0;
    w->grown=0;w->operand=w->initial;w->capacity=NDIS_RELOC_OPERANDS;
}
/* Room for `needed` operands: the initial array, else a grown copy. */
static int reserve(struct ndis_flag_workspace *w,uint64_t needed)
{
    if(!w->grown) { w->operand=w->initial;w->capacity=NDIS_RELOC_OPERANDS; }
    if(needed<=w->capacity) return 1;
    uint64_t capacity=(uint64_t)w->capacity*2;
    if(capacity<needed) capacity=needed;
    if(!w->allocate || capacity>UINT32_MAX/sizeof(*w->operand)) return 0;
    struct ndis_flag_operand *grown=w->allocate(w->context,(uint32_t)(capacity*sizeof(*grown)));
    if(!grown) return 0;
    memcpy(grown,w->operand,w->count*sizeof(*grown));
    if(w->grown && w->release) w->release(w->context,w->grown,w->capacity*(uint32_t)sizeof(*grown));
    w->grown=w->operand=grown;w->capacity=(unsigned)capacity;return 1;
}
static int operands(struct pe_image *p,struct ndis_flag_workspace *w)
{
    w->count=0;
    struct pe_directory d=p->dirs[5];
    if(d.rva>p->size || d.size>p->size-d.rva) return 0;
    /* Count the operands first, so the array grows once and only for an
     * image that needs it; malformed blocks are refused by the pass below.
     * Without an allocator the initial array is the limit, checked per record. */
    uint64_t records=0;
    for(uint32_t off=0;off+8<=d.size;) {
        const uint8_t *b=p->image+d.rva+off;uint32_t n=pe_u32(b+4);
        if(n<8 || (n&1) || n>d.size-off) break;
        for(uint32_t i=8;i<n;i+=2) { unsigned kind=pe_u16(b+i)>>12;if(kind) records++;if(kind==4) i+=2; }
        off+=n;
    }
    if(!reserve(w,w->allocate?records:0)) { w->error_reason="flag-relocation-memory";return 0; }
    for(uint32_t off=0;off<d.size;) {
        if(d.size-off<8) return 0;
        const uint8_t *b=p->image+d.rva+off;
        uint32_t page=pe_u32(b),n=pe_u32(b+4);
        if(n<8 || (n&1) || n>d.size-off) return 0;
        for(uint32_t i=8;i<n;i+=2) {
            unsigned e=pe_u16(b+i),kind=e>>12,bytes=kind==3?4:2;
            if(!kind) continue;
            uint32_t rva=page+(e&4095);
            if(kind>4 || page>rva || rva>p->size || bytes>p->size-rva ||
               w->count==w->capacity) return 0;
            if(kind==4) { if(n-i<4) return 0;i+=2; }
            unsigned j=w->count++;
            while(j && w->operand[j-1].rva>rva) { w->operand[j]=w->operand[j-1];j--; }
            w->operand[j].rva=rva;w->operand[j].bytes=bytes;
        }
        off+=n;
    }
    for(unsigned i=1;i<w->count;i++) if(w->operand[i].rva<
        w->operand[i-1].rva+w->operand[i-1].bytes) return 0;
    return 1;
}
static int patch_fail(struct ndis_flag_workspace *w,struct ndis_flag_table *t,
                      uint32_t rva,const char *reason)
{
    if(w) { w->error_rva=rva;w->error_reason=reason;w->prepared_image=0;ndis_flags_workspace_release(w); }
    if(t && !t->sealed) ndis_flags_release(t);
    return 0;
}
static int data_range(void *ctx,uint32_t rva,uint32_t bytes)
{
    struct ndis_flag_workspace *w=ctx;
    if(!bytes || bytes>UINT32_MAX-rva) return 0;
    uint32_t end=rva+bytes;unsigned first=0;
    while(first<w->count && w->operand[first].rva+w->operand[first].bytes<rva) first++;
    unsigned last=first;
    while(last<w->count && w->operand[last].rva<=end) {
        if(w->operand[last].rva<rva) rva=w->operand[last].rva;
        uint32_t next=w->operand[last].rva+w->operand[last].bytes;
        if(next>end) end=next;
        last++;
    }
    if(last==first) {
        if(w->count==w->capacity && !reserve(w,(uint64_t)w->count+1)) return 0;
        for(unsigned i=w->count;i>first;i--) w->operand[i]=w->operand[i-1];
        w->count++;
    } else {
        unsigned drop=last-first-1;
        for(unsigned i=last;i<w->count;i++) w->operand[i-drop]=w->operand[i];
        w->count-=drop;
    }
    w->operand[first].rva=rva;w->operand[first].bytes=end-rva;return 1;
}
/* Consult the original HIGHLOW records, not the merged exclusion list: a
 * previously recognized byte table must never manufacture pointer metadata. */
static int switch_pointers(const struct pe_image *p,uint32_t load,uint32_t jump,
                           uint32_t targets,unsigned entries)
{
    uint8_t seen[32]={0};unsigned code=0;
    struct pe_directory d=p->dirs[5];unsigned records=0;
    /* Recheck even after operands(): import binding has occurred since that
     * pass, and malformed overlapping directories must not turn a zero block
     * length into a nonreturning preparation loop. */
    if(d.rva>p->size || d.size>p->size-d.rva) return 0;
    for(uint32_t off=0;off<d.size;) {
        if(d.size-off<8) return 0;
        const uint8_t *b=p->image+d.rva+off;uint32_t page=pe_u32(b),n=pe_u32(b+4);
        if(n<8 || (n&1) || n>d.size-off) return 0;
        for(uint32_t i=8;i<n;i+=2) {
            unsigned e=pe_u16(b+i),kind=e>>12;uint32_t rva=page+(e&4095);
            if(!kind) continue;
            unsigned bytes=kind==3?4:2;
            if(kind>4 || page>rva || rva>p->size || bytes>p->size-rva ||
               ++records>d.size/2) return 0;
            if(kind==4) { if(n-i<4) return 0;i+=2;continue; }
            if(kind!=3) continue;
            if(rva==load) code|=1;
            if(rva==jump) code|=2;
            if(rva>=targets && rva-targets<entries*4 && !((rva-targets)&3)) {
                unsigned index=(rva-targets)/4;seen[index/8]|=(uint8_t)(1u<<(index&7));
            }
        }
        off+=n;
    }
    if(code!=3) return 0;
    for(unsigned i=0;i<entries;i++) if(!(seen[i/8]&(1u<<(i&7)))) return 0;
    return 1;
}
static int switch_target(const struct pe_image *p,uint32_t va,uint32_t lookup,uint32_t count,
                         uint32_t targets,uint32_t entries)
{
    if(va<p->base) return 0;
    uint32_t rva=va-p->base;
    if((rva>=lookup && rva-lookup<count) || (rva>=targets && rva-targets<entries*4)) return 0;
    for(unsigned i=0;i<p->section_count;i++)
        if((p->sections[i].flags&0x20000000u) && rva>=p->sections[i].rva &&
           rva-p->sections[i].rva<p->sections[i].span) return 1;
    return 0;
}
/* Exact 32-bit byte-remapped switch: CMP index,bound; JA default;
 * MOVZX dest,byte [index+lookup]; JMP dword [dest*4+targets]. The guarded
 * loads establish counted data extents, never an arbitrary skipped suffix.
 * fx-ndis round 20 (lead decision 4): the two other MSVC encodings of the
 * same switch, both found in the owner's pack:
 *  - Visual C++ 6 optimized (Broadcom bcm4sbe5.sys at RVA 0x3524): the
 *    zero extension as XOR dest,dest; MOV dest8,byte [index+lookup], dest
 *    one of EAX/ECX/EDX/EBX (whose low byte MOV can name), dest != index;
 *  - unoptimized builds (Intel ixgb325.sys at RVA 0x4767): the guard on a
 *    frame local, CMP dword [EBP+disp],bound; JA default; then
 *    MOV index,dword [EBP+disp] of the same local and the MOVZX form. A
 *    frame local is the function's own; the guarded value is the one
 *    loaded;
 *  - one MOV store to memory scheduled between CMP and JA (below).
 * Return 0 for other encodings, -1 for a recognized but invalid table. */
static int switch_data(struct pe_image *p,struct ndis_flag_workspace *w,
                       const struct pe_section *section,uint32_t at)
{
    const uint8_t *c=p->image+at;uint32_t left=section->rva+section->span-at;
    unsigned n,index=8,branch,dest;uint32_t bound,frame=0;int32_t delta;bool local=false;unsigned local_disp=0;
    if(left>=3 && c[0]==0x83 && (c[1]&0xf8)==0xf8 && c[2]<128) {
        n=3;index=c[1]&7;bound=c[2];
    } else if(left>=6 && c[0]==0x81 && (c[1]&0xf8)==0xf8) {
        n=6;index=c[1]&7;bound=pe_u32(c+2);
    } else if(left>=5 && c[0]==0x3d) { n=5;index=0;bound=pe_u32(c+1); }
    else if(left>=4 && c[0]==0x83 && c[1]==0x7d && c[3]<128) { local=true;local_disp=1;frame=c[2];bound=c[3];n=4; }
    else if(left>=7 && c[0]==0x81 && c[1]==0x7d) { local=true;local_disp=1;frame=c[2];bound=pe_u32(c+3);n=7; }
    else if(left>=7 && c[0]==0x83 && c[1]==0xbd && c[6]<128) { local=true;local_disp=4;frame=pe_u32(c+2);bound=c[6];n=7; }
    else if(left>=10 && c[0]==0x81 && c[1]==0xbd) { local=true;local_disp=4;frame=pe_u32(c+2);bound=pe_u32(c+6);n=10; }
    else return 0;
    /* One store the optimizer scheduled between the compare and the branch
     * (Broadcom BCMWL5.SYS UIU/A3 RVA 0x2bab6: MOV byte [EBP+2c],AL): MOV
     * r/m8,r8 or r/m32,r32 to memory changes no register and no flag. */
    if(left-n>=2 && (c[n]==0x88 || c[n]==0x89) && (c[n+1]&0xc0)!=0xc0) {
        uint32_t store=0;const char *why;
        if(!ndis_instruction_length(c+n,left-n,&store,&why) || store<2) return 0;
        n+=store;
    } else if(left-n>=1 && c[n]>=0x50 && c[n]<=0x57 && c[n]!=0x54) {
        /* fx-ndis round 21: PUSH r32 the optimizer scheduled there (Atheros
         * UIU/ar5211.sys RVA 0x51b06: CMP EDX,11h; PUSH ESI; JA; MOVZX
         * ESI,byte [EDX+lookup]): changes no flag and no register but ESP,
         * which is never the index (refused below). PUSH ESP is excluded. */
        n++;
    }
    if(left-n>=2 && c[n]==0x77) { branch=2;delta=(int8_t)c[n+1]; }
    else if(left-n>=6 && c[n]==0x0f && c[n+1]==0x87) { branch=6;delta=(int32_t)pe_u32(c+n+2); }
    else return 0;
    unsigned after_branch=n+branch;n=after_branch;
    if(local) { /* MOV index,dword [EBP+disp] of the compared local */
        if(left-n<2+local_disp || c[n]!=0x8b || (c[n+1]&0xc7)!=(local_disp==1?0x45:0x85)) return 0;
        index=(c[n+1]>>3)&7;
        if((local_disp==1?c[n+2]:pe_u32(c+n+2))!=frame) return 0;
        n+=2+local_disp;
    }
    if(index==4 || index==8) return 0;
    unsigned load;
    if(left-n>=14 && c[n]==0x0f && c[n+1]==0xb6 && (c[n+2]&0xc7)==(0x80|index)) {
        dest=(c[n+2]>>3)&7;load=n+3;n+=7;
    } else if(left-n>=15 && (c[n]==0x33 || c[n]==0x31) && (c[n+1]&0xc0)==0xc0 && ((c[n+1]>>3)&7)==(c[n+1]&7) &&
              c[n+2]==0x8a && (c[n+3]&0xc7)==(0x80|index) && ((c[n+3]>>3)&7)==(c[n+1]&7)) {
        dest=c[n+1]&7;
        if(dest>3 || dest==index) return 0; /* MOV r8 names AL/CL/DL/BL only for 0-3 */
        load=n+4;n+=8;
    } else return 0;
    if(left-n<7 || dest==4 || c[n]!=0xff || c[n+1]!=0x24 || c[n+2]!=(0x85|(dest<<3))) return 0;
    unsigned jump=n+3;n+=7;
    uint32_t lookup_va=pe_u32(c+load),targets_va=pe_u32(c+jump);
    if(bound>=4096 || lookup_va<p->base || targets_va<p->base) return -1;
    uint32_t count=bound+1,lookup=lookup_va-p->base,targets=targets_va-p->base;
    uint32_t code_end=at+n,section_end=section->rva+section->span;
    if(lookup<code_end || targets<code_end || lookup>section_end || count>section_end-lookup ||
       targets>section_end) return -1;
    unsigned entries=0;
    for(uint32_t i=0;i<count;i++) if(p->image[lookup+i]>=entries) entries=(unsigned)p->image[lookup+i]+1;
    if(entries*4>section_end-targets || (lookup<targets+entries*4 && targets<lookup+count)) return -1;
    if(!switch_pointers(p,at+load,at+jump,targets,entries)) return -1;
    int64_t default_rva=(int64_t)at+after_branch+delta;
    if(default_rva<0 || default_rva>=p->size ||
       !switch_target(p,p->base+(uint32_t)default_rva,lookup,count,targets,entries)) return -1;
    for(unsigned i=0;i<entries;i++)
        if(!switch_target(p,pe_u32(p->image+targets+i*4),lookup,count,targets,entries)) return -1;
    if(!data_range(w,lookup,count)) return -1;
    return 1;
}
/* fx-ndis round 18: data the compiler placed in a code section between two
 * functions (Marvell/SysKonnect yk51x86.sys keeps a 6-byte broadcast
 * address, ff ff ff ff ff ff 00, between int3 padding runs at RVA 0xa830):
 * bytes that do not decode, starting right after an int3 and ending at the
 * next int3. They are accepted as data only when none of them is a flag or
 * input opcode (9c, 9d, cf, 6c, 6d) and no relocation operand crosses them.
 * Sound for the IF/INS mediation: an instruction starting inside the
 * island has only island bytes before its opcode byte or reaches the int3
 * that ends it (int3 is no prefix), so its opcode is an island byte or
 * that int3: never a flag or input opcode. Every offset of the int3 run is
 * an instruction boundary, so the sweep is aligned again after it. Bounded
 * to NDIS_DATA_ISLAND bytes. Returns the int3's RVA, or 0 (refused). */
#define NDIS_DATA_ISLAND 4096u
static uint32_t data_island(const struct pe_image *p,const struct ndis_flag_workspace *w,unsigned operand,
                            const struct pe_section *s,uint32_t at,bool after_int3)
{
    uint32_t end=s->rva+s->span;
    if(!after_int3) return 0;
    for(uint32_t y=at;y<end && y-at<=NDIS_DATA_ISLAND;y++) {
        uint8_t b=p->image[y];
        if(b==0xcc) return y>at && !(operand<w->count && w->operand[operand].rva<y)?y:0;
        if(b==0x9c || b==0x9d || b==0xcf || b==0x6c || b==0x6d) return 0;
    }
    return 0;
}
/* fx-ndis round 21 (lead decision 3): read-only data the linker or the
 * compiler placed inside executable sections. Each rule names exact bytes
 * as data; the sweep resumes after them. A wrong classification can only
 * leave flag/INS opcodes of real code unpatched (IF/INS emulation
 * correctness, contained by the host's hang detection), never grant
 * privilege: the host runs at CPL3, where POPF cannot change IF and CLI,
 * STI and unpermitted port I/O fault.
 *
 * Shared helpers: the executable section holding an RVA, and whether a
 * base-relocation operand lies in [start,end). The directory was validated
 * by operands(); the walk stays bounded by its size. */
static const struct pe_section *code_section(const struct pe_image *p,uint32_t rva)
{
    for(unsigned i=0;i<p->section_count;i++) {
        const struct pe_section *s=&p->sections[i];
        if((s->flags&0x20000000u) && s->rva<=p->size && s->span<=p->size-s->rva &&
           rva>=s->rva && rva-s->rva<s->span) return s;
    }
    return 0;
}
static int relocation_inside(const struct pe_image *p,uint32_t start,uint32_t end)
{
    struct pe_directory d=p->dirs[5];
    for(uint32_t off=0;off+8<=d.size;) {
        const uint8_t *b=p->image+d.rva+off;uint32_t page=pe_u32(b),n=pe_u32(b+4);
        if(n<8 || (n&1) || n>d.size-off) return 1; /* malformed: never data */
        if(page<end && (page>=start || start-page<4096u+4u)) {
            for(uint32_t i=8;i<n;i+=2) {
                unsigned e=pe_u16(b+i),kind=e>>12;uint32_t rva=page+(e&4095);
                if(!kind) continue;
                uint32_t bytes=kind==3?4:2;
                if(kind==4) i+=2;
                if(rva<end && rva+bytes>start) return 1;
            }
        }
        off+=n;
    }
    return 0;
}
/* All-zero alignment padding after data, up to the next `align` boundary;
 * none when a nonzero byte precedes the boundary (code may start there). */
static uint32_t zero_padding(const struct pe_image *p,const struct pe_section *s,uint32_t end,uint32_t align)
{
    uint32_t limit=s->rva+s->span,next=(end+align-1)&~(align-1);
    if(next>limit || next<end) return end;
    for(uint32_t y=end;y<next;y++) if(p->image[y]) return end;
    return next;
}
/* Rule (a): a string a HIGHLOW relocation points at. UTF-16LE: two or more
 * printable characters, each followed by 00, then 00 00; ASCII: two or
 * more printable bytes (20-7e, tab, CR, LF), then 00. At most
 * NDIS_CODE_STRING characters, inside one executable section, no
 * relocation operand inside. The flag opcodes 9c/9d/cf are not printable;
 * the INS opcodes 6c/6d ('l', 'm') are, which is why such strings (Intel
 * PRO/Wireless 2100/2200/2915 trace text) must leave the sweep: decoded as
 * code they produce INS sites whose patch would corrupt the text. */
#define NDIS_CODE_STRING 4096u
static int printable(uint8_t b) { return (b>=0x20 && b<0x7f) || b=='\t' || b=='\n' || b=='\r'; }
static uint32_t code_string(const struct pe_image *p,const struct pe_section *s,uint32_t at)
{
    uint32_t limit=s->rva+s->span,n=0;
    while(n<NDIS_CODE_STRING && limit-at>=2*n+4 && printable(p->image[at+2*n]) && !p->image[at+2*n+1]) n++;
    if(n>=2 && limit-at>=2*n+2 && !p->image[at+2*n] && !p->image[at+2*n+1]) return at+2*n+2;
    n=0;
    while(n<NDIS_CODE_STRING && limit-at>n && printable(p->image[at+n])) n++;
    /* Intel SDM Vol. 2, INS and ADD: 6d 00 is INSD followed by ADD
     * bytes, so a one-byte printable run cannot establish string data. */
    if(n>=2 && limit-at>n && !p->image[at+n]) return at+n+1;
    return 0;
}
static int code_strings(struct pe_image *p,struct ndis_flag_workspace *w)
{
    struct pe_directory d=p->dirs[5];
    for(uint32_t off=0;off+8<=d.size;) {
        const uint8_t *b=p->image+d.rva+off;uint32_t page=pe_u32(b),n=pe_u32(b+4);
        if(n<8 || (n&1) || n>d.size-off) return 0;
        for(uint32_t i=8;i<n;i+=2) {
            unsigned e=pe_u16(b+i),kind=e>>12;uint32_t rva=page+(e&4095);
            if(kind==4) { i+=2;continue; }
            if(kind!=3) continue;
            uint32_t va=pe_u32(p->image+rva);
            if(va<p->base || va-p->base>=p->size) continue;
            uint32_t at=va-p->base;const struct pe_section *s=code_section(p,at);
            if(!s) continue;
            uint32_t end=code_string(p,s,at);
            if(!end || relocation_inside(p,at,end)) continue;
            end=zero_padding(p,s,end,4);
            if(!data_range(w,at,end-at)) { w->error_reason="flag-relocation-memory";return 0; }
            w->strings++;
        }
        off+=n;
    }
    return 1;
}
/* Debug directory entries (PE/COFF "Debug Directory (Image Only)", 28
 * bytes each) and the records they map (AddressOfRawData, SizeOfData)
 * inside an executable section are data, exactly as the import tables. */
#define NDIS_DEBUG_ENTRIES 64u
static int debug_data(struct pe_image *p,struct ndis_flag_workspace *w,uint32_t *record_end)
{
    struct pe_directory d=p->dirs[6];*record_end=0;
    if(!d.size) return 1;
    if(d.rva>p->size || d.size>p->size-d.rva || d.size%28 || d.size/28>NDIS_DEBUG_ENTRIES) return 0;
    if(code_section(p,d.rva) && !data_range(w,d.rva,d.size)) return 0;
    for(uint32_t off=0;off<d.size;off+=28) {
        const uint8_t *e=p->image+d.rva+off;uint32_t bytes=pe_u32(e+16),rva=pe_u32(e+20);
        if(!rva || !bytes) continue;
        if(rva>p->size || bytes>p->size-rva) return 0;
        if(!code_section(p,rva)) continue;
        if(!data_range(w,rva,bytes)) return 0;
        w->records++;
        if(rva+bytes>*record_end) *record_end=rva+bytes;
    }
    return 1;
}
/* Rule (b): the Microsoft linker's merged read-only block (.rdata merged
 * into .text; Atheros ar5211.sys/ar52119x.sys, Cisco csco21.sys, Intersil
 * AEIWLNDS.SYS): the section starts with the import address table, the
 * debug directory follows, then the constant data (Atheros: the Blowfish
 * P-array and S-boxes), and the debug record mapped last ends the block;
 * the first function follows (ar5211.sys: record 0xcf70-0xcfbe, code
 * 0xcfc0). The block is data when: the IAT directory starts the section,
 * the debug directory and the record lie in it in that order, the entry
 * point is outside, and (checked by the sweep, ndis_flags_patch) no direct
 * CALL/JMP/Jcc of the swept code lands inside. */
/* The direct branch target of a decoded instruction (E8/E9 rel32, EB and
 * 70-7f rel8, 0f 80-8f rel32, e0-e3 rel8), or 0 when it has none. */
static int branch_target(const uint8_t *c,uint32_t length,uint32_t at,uint32_t *target)
{
    int64_t t;
    if(length==5 && (c[0]==0xe8 || c[0]==0xe9)) t=(int64_t)at+5+(int32_t)pe_u32(c+1);
    else if(length==2 && (c[0]==0xeb || (c[0]>=0x70 && c[0]<=0x7f) || (c[0]>=0xe0 && c[0]<=0xe3))) t=(int64_t)at+2+(int8_t)c[1];
    else if(length==6 && c[0]==0x0f && c[1]>=0x80 && c[1]<=0x8f) t=(int64_t)at+6+(int32_t)pe_u32(c+2);
    else return 0;
    if(t<0 || t>UINT32_MAX) return 0;
    *target=(uint32_t)t;return 1;
}
/* The block's end when the debug record is not mapped (wl50nd4.sys,
 * wl50nd5.sys: AddressOfRawData 0): the lowest instruction of the section
 * reached from the entry point by direct CALL/JMP/Jcc/LOOP edges and
 * fall-through, every executable section followed. Ends of paths: RET,
 * IRET, INT3, HLT, indirect JMP, an undecodable byte. A path that strays
 * into data only lowers the result (a smaller block, a refusal), never
 * raises it. Memory: one bit per image byte and the pending targets, from
 * the workspace allocator (none: no block). Steps bounded by the image. */
static int known_data(const struct ndis_flag_workspace *w,uint32_t rva)
{
    unsigned lo=0,hi=w->count;
    while(lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if(w->operand[mid].rva+w->operand[mid].bytes<=rva) lo=mid+1; else hi=mid;
    }
    return lo<w->count && w->operand[lo].rva<=rva;
}
static int push_root(struct ndis_flag_workspace *w,uint32_t **stack,uint32_t *bytes,uint32_t depth)
{
    if((depth+1)*4u<=*bytes) return 1;
    if(*bytes>UINT32_MAX/4) return 0;
    uint32_t *grown=w->allocate(w->context,*bytes*2);
    if(!grown) return 0;
    memcpy(grown,*stack,depth*4u);w->release(w->context,*stack,*bytes);
    *stack=grown;*bytes*=2;return 1;
}
static uint32_t lowest_reached(struct pe_image *p,struct ndis_flag_workspace *w,const struct pe_section *s)
{
    if(!w->allocate || !code_section(p,p->entry)) return 0;
    uint32_t map_bytes=p->size/8+1,stack_bytes=4096,depth=0,lowest=UINT32_MAX;
    uint8_t *seen=w->allocate(w->context,map_bytes);
    uint32_t *stack=w->allocate(w->context,stack_bytes);
    if(!seen || !stack) goto done;
    memset(seen,0,map_bytes);stack[depth++]=p->entry;
    while(depth) {
        uint32_t a=stack[--depth];
        for(;;) {
            const struct pe_section *x=code_section(p,a);
            if(!x || (seen[a/8]&(1u<<(a&7)))) break;
            seen[a/8]|=(uint8_t)(1u<<(a&7));
            if(known_data(w,a)) break;
            if(x==s && a<lowest) lowest=a;
            const uint8_t *c=p->image+a;uint32_t length=0,target;const char *why;
            if(!ndis_instruction_length(c,x->rva+x->span-a,&length,&why)) break;
            unsigned k=0;
            while(k+1<length && (c[k]==0x66 || c[k]==0x67 || c[k]==0xf2 || c[k]==0xf3 || c[k]==0xf0 ||
                  c[k]==0x26 || c[k]==0x2e || c[k]==0x36 || c[k]==0x3e || c[k]==0x64 || c[k]==0x65)) k++;
            uint8_t op=c[k];
            if(op==0xc2 || op==0xc3 || op==0xca || op==0xcb || op==0xcf || op==0xcc || op==0xf4) break;
            if(op==0xff && k+1<length && (((c[k+1]>>3)&7)==4 || ((c[k+1]>>3)&7)==5)) break;
            /* A code pointer the reached code hands on: the relocated
             * imm32 of PUSH imm32 or of MOV r/m32,imm32 to memory (how a
             * driver fills NDIS_MINIPORT_CHARACTERISTICS and timer or DPC
             * routines), and MOV r32,imm32 when the next instruction stores
             * that register to memory or calls/jumps through it (the
             * optimized form of the same). Other relocated operands (memory
             * displacements, a loaded table base, .data tables) address
             * data and are no roots. */
            uint32_t imm=0;
            if(!k && c[0]==0x68 && length==5) imm=a+1;
            else if(!k && c[0]==0xc7 && length>=6 && (c[1]&0xc0)!=0xc0 && !((c[1]>>3)&7)) imm=a+length-4;
            else if(!k && c[0]>=0xb8 && c[0]<=0xbf && length==5 && x->rva+x->span-a>=7) {
                const uint8_t *next=c+5;unsigned r=c[0]&7u;
                if((next[0]==0x89 && (next[1]&0xc0)!=0xc0 && ((next[1]>>3)&7)==r) ||
                   (next[0]==0xff && (next[1]==(0xd0|r) || next[1]==(0xe0|r)))) imm=a+1;
            }
            if(imm && relocation_inside(p,imm,imm+4)) {
                uint32_t va=pe_u32(p->image+imm);
                if(va>=p->base && va-p->base<p->size && code_section(p,va-p->base) && !known_data(w,va-p->base)) {
                    if(!push_root(w,&stack,&stack_bytes,depth)) { lowest=0;goto done; }
                    stack[depth++]=va-p->base;
                }
            }
            if(!k && branch_target(c,length,a,&target)) {
                if(op==0xe9 || op==0xeb) { a=target;continue; }
                if(!push_root(w,&stack,&stack_bytes,depth)) { lowest=0;goto done; }
                stack[depth++]=target;
            }
            a+=length;
        }
    }
done:
    if(seen) w->release(w->context,seen,map_bytes);
    if(stack) w->release(w->context,stack,stack_bytes);
    return lowest==UINT32_MAX?0:lowest;
}
static int leading_block(struct pe_image *p,struct ndis_flag_workspace *w,uint32_t record_end)
{
    struct pe_directory iat=p->dirs[12],dbg=p->dirs[6];
    if(!iat.size || !dbg.size) return 1;
    const struct pe_section *s=code_section(p,iat.rva);
    if(!s || s->rva!=iat.rva || code_section(p,dbg.rva)!=s || dbg.rva<iat.rva+iat.size) return 1;
    uint32_t end;
    if(record_end) {
        if(code_section(p,record_end-1)!=s || record_end<=dbg.rva+dbg.size) return 1;
        end=zero_padding(p,s,record_end,16);
    } else {
        end=lowest_reached(p,w,s);
        if(end<=dbg.rva+dbg.size) return 1;
    }
    if(p->entry>=s->rva && p->entry<end) return 1;
    if(!data_range(w,s->rva,end-s->rva)) return 0;
    w->block_start=s->rva;w->block_end=end;return 1;
}
int ndis_flags_prepare(struct pe_image *p,struct ndis_flag_workspace *w)
{
    if(!p || !p->image || !w) return 0;
    w->prepared_image=0;w->error_rva=0;w->error_reason=0;w->block_start=w->block_end=0;w->strings=w->records=0;
    if(!operands(p,w)) {
        w->error_rva=p->dirs[5].rva;
        if(!w->error_reason) w->error_reason="flag-relocation-operands-invalid";
        ndis_flags_workspace_release(w);return 0;
    }
    /* LE executable objects also hold mutable data. Only the converted
     * image's entry/control paths are roots; subsequent actual destinations
     * pass through the same walker. No string/data heuristic applies there. */
    if(w->vxd_graph) { w->prepared_image=p->image;return 1; }
    if(!pe_import_data(p,w,data_range)) {
        w->error_rva=p->dirs[1].rva;w->error_reason="flag-import-data-invalid";ndis_flags_workspace_release(w);return 0;
    }
    uint32_t record_end;
    if(!debug_data(p,w,&record_end)) {
        w->error_rva=p->dirs[6].rva;w->error_reason="flag-debug-data-invalid";ndis_flags_workspace_release(w);return 0;
    }
    if(!code_strings(p,w)) {
        w->error_rva=p->dirs[5].rva;if(!w->error_reason) w->error_reason="flag-relocation-operands-invalid";
        ndis_flags_workspace_release(w);return 0;
    }
    if(!leading_block(p,w,record_end)) {
        w->error_rva=p->dirs[6].rva;w->error_reason="flag-relocation-memory";ndis_flags_workspace_release(w);return 0;
    }
    w->prepared_image=p->image;return 1;
}
/* fx-ndis round 33: the linear sweep of every executable section, shared by
 * the patch below and the store census (tests/host/ndis/store_census_test.c)
 * so both walk exactly the same instruction boundaries. */
int ndis_flags_sweep(struct pe_image *p,struct ndis_flag_workspace *w,ndis_flags_visit visit,void *ctx)
{
    if(!p || !p->image || !w || !visit) {
        if(w) { w->error_rva=0;w->error_reason="flag-patch-arguments"; }
        return 0;
    }
    w->error_rva=0;w->error_reason=0;
    if(w->prepared_image!=p->image && !ndis_flags_prepare(p,w)) return 0;
    w->prepared_image=0;
    for(unsigned i=0;i<p->section_count;i++) {
        const struct pe_section *s=&p->sections[i];
        if(!(s->flags&0x20000000)) continue;
        if(s->rva>p->size || s->span>p->size-s->rva) {
            w->error_rva=s->rva;w->error_reason="flag-section-bounds";ndis_flags_workspace_release(w);return 0;
        }
        unsigned operand=0;bool after_int3=false;
        for(uint32_t at=s->rva;at<s->rva+s->span;) {
            while(operand<w->count && w->operand[operand].rva+w->operand[operand].bytes<=at) operand++;
            if(operand<w->count && w->operand[operand].rva<=at) {
                uint32_t end=w->operand[operand].rva+w->operand[operand].bytes;
                /* A checked metadata span may start before this section or
                 * cross its end; only its intersection is excluded. */
                at=end<s->rva+s->span?end:s->rva+s->span;after_int3=false;continue;
            }
            /* PE raw alignment can leave an odd zero suffix. The final 00
             * at a sweep boundary cannot contain a flag opcode or prefix.
             * Never extend this exception to a truncated instruction tail. */
            if(s->rva+s->span-at==1 && p->image[at]==0) { at++;continue; }
            int structured=switch_data(p,w,s,at);
            if(structured<0) {
                w->error_rva=at;w->error_reason="flag-switch-table-invalid";ndis_flags_workspace_release(w);return 0;
            }
            if(structured) operand=0; /* insertion can merge/reorder ranges */
            uint32_t length=0;const char *why;
            if(!ndis_instruction_length(p->image+at,s->rva+s->span-at,&length,&why)) {
                uint32_t island=data_island(p,w,operand,s,at,after_int3);
                if(!island) { w->error_rva=at;w->error_reason=why;ndis_flags_workspace_release(w);return 0; }
                at=island;after_int3=false;continue;
            }
            uint32_t target;
            if(w->block_end && branch_target(p->image+at,length,at,&target) &&
               target>=w->block_start && target<w->block_end) {
                w->error_rva=at;w->error_reason="flag-data-block-branch";ndis_flags_workspace_release(w);return 0;
            }
            after_int3=length==1 && p->image[at]==0xcc;
            const char *refusal=visit(ctx,p,at,length,operand<w->count?w->operand[operand].rva:UINT32_MAX);
            if(refusal) { w->error_rva=at;w->error_reason=refusal;ndis_flags_workspace_release(w);return 0; }
            at+=length;
        }
    }
    return 1;
}
static const char *patch_visit(void *ctx,const struct pe_image *p,uint32_t at,uint32_t length,uint32_t next_operand)
{
    struct ndis_flag_table *t=ctx;
    unsigned prefix=p->image[at]==0x66?1:0;
    uint8_t op=p->image[at+prefix];
    if(op==0x9c || op==0x9d || op==0xcf) {
        if(length!=prefix+1) return "flag-instruction-prefix";
        if(!site_room(t)) return t->site_allocate?"flag-site-memory":"flag-site-capacity";
        if(next_operand<at+length) return "flag-relocation-boundary";
        *ndis_flags_site_mut(t,t->count++)=(struct ndis_flag_site){.rva=at+prefix,.opcode=op,.width=prefix?2:4,.prefix=prefix};
        return 0;
    }
    /* Other prefix combinations around a flag instruction refuse:
     * accepting them would leave a transparent IF hole. */
    unsigned k=0;
    while(k<length && (p->image[at+k]==0x66 || p->image[at+k]==0x67 ||
          p->image[at+k]==0xf0 || p->image[at+k]==0xf2 || p->image[at+k]==0xf3 ||
          p->image[at+k]==0x26 || p->image[at+k]==0x2e || p->image[at+k]==0x36 ||
          p->image[at+k]==0x3e || p->image[at+k]==0x64 || p->image[at+k]==0x65)) k++;
    if(k<length && (p->image[at+k]==0x9c || p->image[at+k]==0x9d || p->image[at+k]==0xcf))
        return "flag-instruction-prefix";
    if(k<length && (p->image[at+k]==0x6c || p->image[at+k]==0x6d)) {
        struct ndis_flag_site input={.rva=at,.opcode=p->image[at+k],.width=4,.prefix=k};
        if(length!=k+1 || k>sizeof(input.prefixes)) return "input-instruction-prefix";
        unsigned groups=0;
        for(unsigned j=0;j<k;j++) {
            uint8_t b=p->image[at+j];unsigned group;
            if(b==0x66) { group=1;input.width=2; }
            else if(b==0x67) { group=2;input.reserved|=2; }
            else if(b==0xf3) { group=4;input.reserved|=1; }
            else if(b==0x26 || b==0x2e || b==0x36 || b==0x3e || b==0x64 || b==0x65) group=8;
            else return "input-instruction-prefix";
            if(groups&group) return "input-instruction-prefix";
            groups|=group;input.prefixes[j]=b;
        }
        if(input.opcode==0x6c) input.width=1;
        if(!site_room(t)) return t->site_allocate?"flag-site-memory":"flag-site-capacity";
        if(next_operand<at+length) return "flag-relocation-boundary";
        *ndis_flags_site_mut(t,t->count++)=input;
    }
    return 0;
}
static unsigned prefixes(const uint8_t *c,unsigned n)
{
    unsigned k=0;
    while(k<n && (c[k]==0x66 || c[k]==0x67 || c[k]==0xf0 || c[k]==0xf2 || c[k]==0xf3 ||
          c[k]==0x26 || c[k]==0x2e || c[k]==0x36 || c[k]==0x3e || c[k]==0x64 || c[k]==0x65)) k++;
    return k;
}
static int graph_branch(const struct pe_image *p,const uint8_t *c,unsigned n,uint32_t at,uint32_t *target)
{
    unsigned k=prefixes(c,n),op=c[k],width=4;bool short_branch=false;
    for(unsigned j=0;j<k;j++) if(c[j]==0x66) width=2;
    k++;
    if(op==0xeb || (op>=0x70 && op<=0x7f) || (op>=0xe0 && op<=0xe3)) short_branch=true;
    else if(op==0x0f && k<n && c[k]>=0x80 && c[k]<=0x8f) k++;
    else if(op!=0xe8 && op!=0xe9) return 0;
    unsigned bytes=short_branch?1:width;if(n-k!=bytes) return -1;
    int32_t delta=bytes==1?(int8_t)c[k]:bytes==2?(int16_t)pe_u16(c+k):(int32_t)pe_u32(c+k);
    uint32_t va=p->base+at+n+(uint32_t)delta;
    if(!short_branch && width==2) va&=0xffff;
    *target=va-p->base;return 1;
}
/* Restore only host-owned trap bytes into a local decode buffer. The image
 * stays protected and no data byte is ever changed to aid discovery. */
static void original(const struct pe_image *p,const struct ndis_flag_table *t,uint32_t at,uint8_t c[15],unsigned n)
{
    memcpy(c,p->image+at,n);
    for(unsigned i=0;i<t->count;i++) {
        const struct ndis_flag_site *s=ndis_flags_site(t,i);
        if(s->rva>=at && s->rva-at<n) c[s->rva-at]=s->control_bytes?s->control[0]:
            (s->opcode==0x6c || s->opcode==0x6d)?(s->prefix?s->prefixes[0]:s->opcode):s->opcode;
    }
}
/* A bounded recursive descent. Both conditional edges and the return edge
 * of a direct CALL are walked. Every computed CALL/JMP and RET is trapped,
 * so a callback table or computed target needs no speculative data decode.
 * One byte per image byte and a grown pending-root stack are temporary,
 * quota-charged allocations, released on every outcome. */
static int graph_walk(struct pe_image *p,struct ndis_flag_table *t,struct ndis_flag_workspace *w,uint32_t root)
{
    uint8_t *seen=0;uint32_t *stack=0,stack_bytes=4096,depth=0,at=root;
    unsigned first=t->count;int ok=0;
    if(!w->allocate || !w->release || !p->size) { w->error_reason="flag-graph-memory";return 0; }
    seen=w->allocate(w->context,p->size);stack=w->allocate(w->context,stack_bytes);
    if(!seen || !stack) { w->error_reason="flag-graph-memory";goto done; }
    memset(seen,0,p->size);stack[depth++]=root;
    while(depth) {
        at=stack[--depth];
        for(;;) {
            const struct pe_section *s=code_section(p,at);
            if(!s) { w->error_reason="flag-graph-target";goto done; }
            if(seen[at]) {
                if(seen[at]==255) { w->error_reason="flag-graph-overlap";goto done; }
                break;
            }
            unsigned available=s->rva+s->span-at;if(available>15) available=15;
            uint8_t c[15];original(p,t,at,c,available);uint32_t length=0;const char *why=0;
            bool service=available>=6 && c[0]==0xcd && c[1]==0x20;
            if(service) length=6;
            else if(!ndis_instruction_length(c,available,&length,&why)) { w->error_reason=why;goto done; }
            for(unsigned j=0;j<length;j++) {
                if(seen[at+j]) { w->error_reason="flag-graph-overlap";goto done; }
                seen[at+j]=j?255:(uint8_t)length;
            }
            unsigned k=prefixes(c,length);uint8_t op=c[k];
            bool control=service || op==0xc2 || op==0xc3 || op==0x9a || op==0xea || op==0xca || op==0xcb ||
                (op==0xff && k+1<length && ((c[k+1]>>3)&7)>=2 && ((c[k+1]>>3)&7)<=5);
            unsigned existing=t->count;
            for(unsigned i=0;i<t->count;i++) {
                const struct ndis_flag_site *candidate=ndis_flags_site(t,i);
                uint32_t first_byte=candidate->rva,last_byte=first_byte+1;
                if(candidate->control_bytes) last_byte=first_byte+candidate->control_bytes;
                else if(candidate->opcode==0x6c || candidate->opcode==0x6d) last_byte+=candidate->prefix;
                else first_byte-=candidate->prefix;
                if(first_byte<at+length && last_byte>at && (candidate->rva<at || candidate->rva-at>=length)) {
                    w->error_reason="flag-graph-site-overlap";goto done;
                }
                if(candidate->rva<at || candidate->rva-at>=length) continue;
                uint32_t expected=at+((op==0x9c || op==0x9d || op==0xcf)?k:0);
                if(existing!=t->count || candidate->rva!=expected ||
                   (control!=!!candidate->control_bytes) || (!control && candidate->opcode!=op)) {
                    w->error_reason="flag-graph-site-overlap";goto done;
                }
                existing=i;
                if(!control && (op==0x9c || op==0x9d || op==0xcf) &&
                   (k!=candidate->prefix || k>1 || (k && c[0]!=0x66))) {
                    w->error_reason="flag-instruction-prefix";goto done;
                }
            }
            if(existing==t->count) {
                if(control) {
                    if(!site_room(t)) { w->error_reason="flag-site-memory";goto done; }
                    struct ndis_flag_site *site=ndis_flags_site_mut(t,t->count++);memset(site,0,sizeof(*site));
                    site->rva=at;site->opcode=op;site->control_bytes=(uint8_t)length;memcpy(site->control,c,length);
                } else {
                    const char *refusal=patch_visit(t,p,at,length,UINT32_MAX);
                    if(refusal) { w->error_reason=refusal;goto done; }
                }
            }
            if((service && (pe_u16(c+2)&0x8000u)) || op==0xea || op==0xc2 || op==0xc3 || op==0xca || op==0xcb || op==0xcf || op==0xcc || op==0xf4 ||
               (op==0xff && k+1<length && (((c[k+1]>>3)&7)==4 || ((c[k+1]>>3)&7)==5)) ||
               (op==0x0f && k+1<length && c[k+1]==0x0b)) break;
            uint32_t target;
            int branch=graph_branch(p,c,length,at,&target);
            if(branch>0) {
                if(op==0xe9 || op==0xeb) { at=target;continue; }
                if(!push_root(w,&stack,&stack_bytes,depth)) { w->error_reason="flag-graph-memory";goto done; }
                stack[depth++]=target;
            } else if(branch<0) {
                w->error_reason="flag-graph-branch-prefix";goto done;
            }
            at+=length;
        }
    }
    ok=1;
done:
    if(!ok) { t->count=first;w->error_rva=at; }
    if(seen) w->release(w->context,seen,p->size);
    if(stack) w->release(w->context,stack,stack_bytes);
    return ok;
}
static void graph_commit(struct pe_image *p,struct ndis_flag_table *t,unsigned first)
{ for(unsigned i=first;i<t->count;i++) p->image[ndis_flags_site(t,i)->rva]=0xcc; }
int ndis_flags_reach(struct ntimage *d,uint32_t address)
{
    if(!d || !ntimage_executable(d,address)) return 0;
    if(address<d->pe.base || address-d->pe.base>=d->pe.size) {
        const struct ndis_module_set *m=d->platform.modules;
        for(unsigned i=0;m && i<m->count && i<NDIS_HOST_MODULES;i++) {
            const struct ntimage *e=m->module[i].image;
            if(e && e!=d && e->loaded && address>=e->pe.base && address-e->pe.base<e->pe.size)
                return ndis_flags_reach((struct ntimage *)e,address);
        }
    }
    struct ndis_flag_table *t=d->platform.flag_table;
    if(!t || !t->graph) return 1;
    if(address<d->pe.base || address-d->pe.base>=d->pe.size || !ndis_flags_valid(d)) return 0;
    struct ndis_flag_workspace *w=d->platform.flag_workspace;
    if(!w) return 0;
    w->error_reason=0;w->error_rva=0;unsigned first=t->count;
    if(!graph_walk(&d->pe,t,w,address-d->pe.base)) return 0;
    graph_commit(&d->pe,t,first);return ndis_flags_valid(d);
}
int ndis_flags_patch(struct pe_image *p,struct ndis_flag_table *t,
                     struct ndis_flag_workspace *w,const uint8_t hash[32])
{
    if(w) { w->error_rva=0;w->error_reason=0; }
    if(!p || !p->image || !t || !w || !hash || t->sealed)
        return patch_fail(w,t,0,"flag-patch-arguments");
    t->count=0;t->base=p->base;t->size=p->size;memcpy(t->image_hash,hash,32);
    t->site_allocate=w->allocate;t->import_context=w->context;t->import_release=w->release;
    t->graph=w->vxd_graph;
    if(t->graph) {
        struct pe_directory iat=p->dirs[12];
        if(iat.rva>p->size || iat.size>p->size-iat.rva || (iat.size&3) || !w->allocate || !w->release)
            return patch_fail(w,t,iat.rva,"flag-graph-imports");
        if(iat.size) {
            t->imports=w->allocate(w->context,iat.size);
            if(!t->imports) return patch_fail(w,t,iat.rva,"flag-graph-memory");
            t->import_bytes=iat.size;t->import_context=w->context;t->import_release=w->release;
            memcpy(t->imports,p->image+iat.rva,iat.size);
        }
        if(!graph_walk(p,t,w,p->entry) || !graph_walk(p,t,w,w->vxd_exit))
            return patch_fail(w,t,w->error_rva,w->error_reason);
        graph_commit(p,t,0);w->prepared_image=0;ndis_flags_workspace_release(w);t->sealed=true;return 1;
    }
    if(!ndis_flags_sweep(p,w,patch_visit,t)) return patch_fail(w,t,w->error_rva,w->error_reason);
    /* Validate the entire sweep before mutating any code byte. */
    for(unsigned i=0;i<t->count;i++) p->image[ndis_flags_site(t,i)->rva]=0xcc;
    ndis_flags_workspace_release(w);
    t->sealed=true;return 1;
}
static int input_breakpoint(struct ndis_user_host *,struct ntimage *,struct trap_frame *,
                            const struct ndis_flag_access *,const struct ndis_flag_site *);
static int control_breakpoint(struct ndis_user_host *,struct ntimage *,struct trap_frame *,
                              const struct ndis_flag_access *,const struct ndis_flag_site *);
/* fx-ndis round 24: a host holds its driver and the export drivers of its
 * module set (ntimage.h), each with its own flag table; the image a site,
 * store or fault address lies in is the one whose table applies. */
struct ntimage *ndis_host_image_at(const struct ndis_user_host *h,uint32_t address)
{
    if(!h || !h->image) return 0;
    const struct ntimage *d=h->image;
    if(address>=d->pe.base && address-d->pe.base<d->pe.size) return h->image;
    const struct ndis_module_set *m=d->platform.modules;
    for(unsigned i=0;m && i<m->count && i<NDIS_HOST_MODULES;i++) {
        const struct ntimage *e=m->module[i].image;
        if(e && e->loaded && address>=e->pe.base && address-e->pe.base<e->pe.size) return (struct ntimage *)e; /* owned by the host */
    }
    return 0;
}
int ndis_host_flags_valid(const struct ndis_user_host *h)
{
    if(!h || !ndis_flags_valid(h->image)) return 0;
    const struct ndis_module_set *m=h->image->platform.modules;
    for(unsigned i=0;m && i<m->count && i<NDIS_HOST_MODULES;i++) if(!ndis_flags_valid(m->module[i].image)) return 0;
    return 1;
}
int ndis_flags_breakpoint(struct ndis_user_host *h,struct trap_frame *tf,const struct ndis_flag_access *a)
{
    if(!ndis_host_live(h) || !tf || tf->vector!=3 || (tf->cs&3)!=3 ||
       !a || !a->read || !a->write || !tf->eip) return 0;
    struct ntimage *d=ndis_host_image_at(h,tf->eip-1);
    if(!d) return 0;
    const struct ndis_flag_table *t=d->platform.flag_table;
    if(!t || !t->sealed || t->base!=d->pe.base || t->size!=d->pe.size ||
       memcmp(t->image_hash,d->hash,32) || tf->eip-1<t->base || !ndis_flags_valid(d)) return 0;
    uint32_t rva=tf->eip-1-t->base;
    const struct ndis_flag_site *s=0;
    for(unsigned i=0;i<t->count;i++) if(ndis_flags_site(t,i)->rva==rva) { s=ndis_flags_site(t,i);break; }
    if(!s) return 0;
    /* Target preparation can grow the overflow array of this same image. */
    const struct ndis_flag_site saved_site=*s;s=&saved_site;
    if(s->control_bytes) return control_breakpoint(h,d,tf,a,s);
    if(s->opcode==0x6c || s->opcode==0x6d) return input_breakpoint(h,d,tf,a,s);
    if(rva>=t->size || d->pe.image[rva]!=0xcc ||
       (s->prefix && (!rva || d->pe.image[rva-1]!=0x66))) return 0;
    uint8_t code[2];
    if(!a->read(a->context,tf->eip-1-s->prefix,code,1+s->prefix) ||
       code[s->prefix]!=0xcc || (s->prefix && code[0]!=0x66)) return 0;
    unsigned width=s->width;
    if(width!=2 && width!=4) return 0;
    uint8_t frame[12]={0};uint32_t flags=ndis_host_flags(h,tf->eflags);
    if(s->opcode==0x9c) {
        if(tf->user_esp<0x10000u+width) return 0;
        pe_put32(frame,flags&~0x30000u); /* PUSHFD clears RF and VM in saved copy */
        if(!a->write(a->context,tf->user_esp-width,frame,width)) return 0;
        tf->user_esp-=width;ndis_host_retired(h,tf);return 1;
    }
    unsigned bytes=s->opcode==0xcf?width*3:width;
    if(tf->user_esp<0x10000 || tf->user_esp>=0xc0000000u || bytes>0xc0000000u-tf->user_esp ||
       !a->read(a->context,tf->user_esp,frame,bytes)) return 0;
    uint32_t saved=width==2?pe_u16(frame+bytes-width):pe_u32(frame+bytes-width);
    if(saved&(0x3000u|0x4000u|0x20000u)) return 0; /* no IOPL, NT, VM */
    uint32_t next=tf->eip;
    if(s->opcode==0xcf) {
        next=width==2?pe_u16(frame):pe_u32(frame);
        uint32_t cs=width==2?pe_u16(frame+width):pe_u32(frame+width);
        struct ntimage *destination=ndis_host_image_at(h,next);
        if(cs!=tf->cs || !destination || !ndis_flags_reach(destination,next)) return 0;
    } else if(s->opcode!=0x9d) return 0;
    if(!ndis_host_restore_flags(h,saved)) return 0;
    uint32_t mask=width==2?0x0dd5u:0x240dd5u;
    if(s->opcode==0xcf && width==4) mask|=0x10000u; /* IRETD restores RF */
    tf->eflags=((tf->eflags&~mask)|(saved&mask))&~(0x3000u|0x4000u|0x20000u);
    if(h->sti_shadow) h->shadow_tf=!!(saved&0x100u);
    tf->eflags|=0x202u;tf->eip=next;tf->user_esp+=bytes;ndis_host_retired(h,tf);return 1;
}

int ndis_flags_valid(const struct ntimage *d)
{
    if(!d || !d->pe.image) return 0;
    const struct ndis_flag_table *t=d->platform.flag_table;
    if(!t || !t->sealed || t->count>NDIS_FLAG_SITES+t->extra_capacity || (t->extra_capacity && !t->extra) || t->base!=d->pe.base ||
       t->size!=d->pe.size || memcmp(t->image_hash,d->hash,32)) return 0;
    for(unsigned i=0;i<t->count;i++) {
        const struct ndis_flag_site *s=ndis_flags_site(t,i);
        if(s->control_bytes) {
            if(!t->graph || s->control_bytes>15 || s->rva>=t->size ||
               s->control_bytes>t->size-s->rva || d->pe.image[s->rva]!=0xcc ||
               memcmp(d->pe.image+s->rva+1,s->control+1,s->control_bytes-1)) return 0;
            continue;
        }
        if(s->opcode==0x6c || s->opcode==0x6d) {
            if(s->prefix>sizeof(s->prefixes) || s->rva>=t->size ||
               s->prefix>=t->size-s->rva || d->pe.image[s->rva]!=0xcc) return 0;
            unsigned groups=0,width=s->opcode==0x6c?1:4,options=0;
            for(unsigned j=0;j<s->prefix;j++) {
                uint8_t b=s->prefixes[j];unsigned group;
                if(b==0x66) { group=1;if(s->opcode==0x6d) width=2; }
                else if(b==0x67) { group=2;options|=2; }
                else if(b==0xf3) { group=4;options|=1; }
                else if(b==0x26 || b==0x2e || b==0x36 || b==0x3e || b==0x64 || b==0x65) group=8;
                else return 0;
                if(groups&group || (j && d->pe.image[s->rva+j]!=b)) return 0;
                groups|=group;
            }
            if(s->width!=width || s->reserved!=options ||
               (s->prefix && d->pe.image[s->rva+s->prefix]!=s->opcode)) return 0;
            continue;
        }
        if(s->prefix>1 || s->reserved || (s->width!=2 && s->width!=4) ||
           (s->opcode!=0x9c && s->opcode!=0x9d && s->opcode!=0xcf) ||
           s->rva>=t->size || d->pe.image[s->rva]!=0xcc ||
           (s->prefix && (!s->rva || d->pe.image[s->rva-1]!=0x66))) return 0;
    }
    return 1;
}
int ndis_flags_writable(struct ndis_user_host *h,uint32_t address,uint32_t bytes)
{
    struct ntimage *d=ndis_host_image_at(h,address);
    if(!ndis_host_live(h) || !bytes || !d || !ndis_flags_valid(d)) return 0;
    struct pe_image *p=&d->pe;
    if(address<p->base || address-p->base>p->size || bytes>p->size-(address-p->base)) return 0;
    uint32_t at=address-p->base;
    while(bytes) {
        uint32_t take=0;
        for(unsigned i=0;i<p->section_count;i++) {
            const struct pe_section *s=&p->sections[i];
            if((s->flags&0x80000000u) && at>=s->rva && at-s->rva<s->span) {
                take=s->span-(at-s->rva);break;
            }
        }
        if(!take) return 0;
        if(take>bytes) take=bytes;
        at+=take;bytes-=take;
    }
    return 1;
}
int ndis_flags_store(struct ndis_user_host *h,uint32_t address,const void *data,uint32_t bytes)
{
    if(!data || !ndis_flags_writable(h,address,bytes)) return 0;
    struct ntimage *d=ndis_host_image_at(h,address);
    struct pe_image *p=&d->pe;
    uint32_t rva=address-p->base;
    const uint8_t *in=data;const struct ndis_flag_table *t=d->platform.flag_table;
    for(unsigned i=0;i<t->count;i++) {
        const struct ndis_flag_site *s=ndis_flags_site(t,i);
        if(s->control_bytes) {
            for(unsigned k=0;k<s->control_bytes;k++) {
                uint32_t at=s->rva+k;
                if(at>=rva && at-rva<bytes && in[at-rva]!=p->image[at]) return 0;
            }
            continue;
        }
        for(unsigned k=0;k<=s->prefix;k++) {
            uint32_t at=(s->opcode==0x6c || s->opcode==0x6d)?s->rva+k:s->rva-k;
            if(at>=rva && at-rva<bytes && in[at-rva]!=p->image[at]) return 0;
        }
    }
    return pe_store(p,rva,data,bytes) && ndis_flags_valid(d);
}
/* No destination or port side effect precedes the complete preflight. These
 * sites trap BEFORE the original INS, unlike a protection fault which Intel
 * permits to occur after the device value was already consumed. */
static int input_breakpoint(struct ndis_user_host *h,struct ntimage *d,struct trap_frame *tf,
                            const struct ndis_flag_access *a,const struct ndis_flag_site *s)
{
    if(tf->eflags&0x20000u) return 0;
    struct pe_image *p=&d->pe;
    uint8_t code[5];unsigned length=s->prefix+1,width=s->width;
    uint32_t start=p->base+s->rva;
    if(!a->read(a->context,start,code,length) || code[0]!=0xcc) return 0;
    for(unsigned i=1;i<length;i++)
        if(code[i]!=(i==s->prefix?s->opcode:s->prefixes[i])) return 0;
    bool repeat=!!(s->reserved&1),short_address=!!(s->reserved&2);
    struct trap_frame next=*tf;uint32_t count=short_address?tf->ecx&0xffff:tf->ecx;
    if(!repeat || count) {
        if(!a->input || !a->probe_write) return 0;
        uint32_t address=short_address?tf->edi&0xffff:tf->edi;
        if(address>=0xc0000000u || width>0xc0000000u-address ||
           !a->probe_write(a->context,address,width)) return 0;
        /* The existing PE write boundary requires the entire store inside
         * the image. Refuse a mixed ordinary/image span before consuming I/O. */
        struct ntimage *e=ndis_host_image_at(h,address);
        if(!e) e=ndis_host_image_at(h,address+width-1u);
        if(e) {                                       /* round 24: whichever host image the store touches */
            if(!ndis_flags_writable(h,address,width)) return 0;
            const struct ndis_flag_table *t=e->platform.flag_table;
            uint32_t rva=address-e->pe.base;
            for(unsigned i=0;i<t->count;i++) {
                const struct ndis_flag_site *v=ndis_flags_site(t,i);
                uint32_t first=v->control_bytes?v->rva:(v->opcode==0x6c || v->opcode==0x6d)?v->rva:v->rva-v->prefix;
                uint32_t bytes=v->control_bytes?v->control_bytes:v->prefix+1u;
                if(first<rva+width && rva<first+bytes) return 0;
            }
        }
        uint32_t value=0;uint8_t data[4];
        if(!a->input(a->context,(uint16_t)tf->edx,width,&value)) return 0;
        pe_put32(data,value);
        if(!a->write(a->context,address,data,width)) return 0;
        uint32_t index=tf->edi+((tf->eflags&0x400u)?0u-width:width);
        next.edi=short_address?(tf->edi&0xffff0000u)|(index&0xffff):index;
        if(repeat) { count--;next.ecx=short_address?(tf->ecx&0xffff0000u)|count:count; }
    }
    next.eip=start;
    if(!repeat || !count) { next.eip+=length;ndis_host_retired(h,&next); }
    next.eflags=(next.eflags&~(0x3000u|0x20000u|0x4000u))|0x202u;
    *tf=next;return 1;
}
static uint32_t reg_get(const struct trap_frame *t,unsigned r)
{
    switch(r) {
    case 0:return t->eax;case 1:return t->ecx;case 2:return t->edx;case 3:return t->ebx;
    case 4:return t->user_esp;case 5:return t->ebp;case 6:return t->esi;default:return t->edi;
    }
}
static void reg_set(struct trap_frame *t,unsigned r,unsigned width,uint32_t v)
{
    uint32_t *p;
    switch(r&7) {
    case 0:p=&t->eax;break;case 1:p=&t->ecx;break;case 2:p=&t->edx;break;case 3:p=&t->ebx;break;
    case 4:p=&t->user_esp;break;case 5:p=&t->ebp;break;case 6:p=&t->esi;break;default:p=&t->edi;break;
    }
    if(width==4) *p=v;
    else if(width==2) *p=(*p&0xffff0000u)|(v&0xffff);
    else if(r<4) *p=(*p&~255u)|(v&255);
    else { /* AH, CH, DH, BH */
        reg_set(t,r-4,4,(reg_get(t,r-4)&~0xff00u)|((v&255)<<8));
    }
}
static uint32_t reg_value(const struct trap_frame *t,unsigned r,unsigned width)
{ return width==1 && r>=4 ? (reg_get(t,r-4)>>8)&255 : reg_get(t,r); }
/* Decoder inputs are already bounded to one architectural instruction. */
static int effective(const uint8_t *c,unsigned length,unsigned *at,const struct trap_frame *t,
                      bool address16,uint32_t *address,unsigned *reg)
{
    if(*at>=length) return 0;
    unsigned m=c[(*at)++],mod=m>>6,rm=m&7;*reg=(m>>3)&7;
    if(mod==3) return 0;
    uint32_t base=0;unsigned disp=mod==1?1:mod==2?(address16?2:4):0;
    if(address16) {
        switch(rm) {
        case 0:base=t->ebx+t->esi;break;case 1:base=t->ebx+t->edi;break;
        case 2:base=t->ebp+t->esi;break;case 3:base=t->ebp+t->edi;break;
        case 4:base=t->esi;break;case 5:base=t->edi;break;
        case 6:if(!mod) disp=2;else base=t->ebp;break;default:base=t->ebx;break;
        }
    } else if(rm==4) {
        if(*at>=length) return 0;
        unsigned sib=c[(*at)++],index=(sib>>3)&7,b=sib&7;
        if(index!=4) base=reg_get(t,index)<<(sib>>6);
        if(!mod && b==5) disp=4;else base+=reg_get(t,b);
    } else if(!mod && rm==5) disp=4;
    else base=reg_get(t,rm);
    if(disp>length-*at) return 0;
    if(disp==1) base+=(int8_t)c[*at];
    if(disp==2) base+=pe_u16(c+*at);
    if(disp==4) base+=pe_u32(c+*at);
    *at+=disp;*address=address16?base&0xffff:base;return 1;
}
static int bound_import(const struct ntimage *d,uint32_t target)
{
    const struct ndis_flag_table *t=d?d->platform.flag_table:0;
    if(!t) return 0;
    for(uint32_t off=0;off<t->import_bytes/4;off++) if(t->imports[off]==target) return 1;
    return 0;
}
static int control_target(struct ndis_user_host *h,uint32_t target)
{
    struct ntimage *d=ndis_host_image_at(h,target);
    if(d) return ndis_flags_reach(d,target);
    if(target && target==h->dispatcher_return) return 1;
    /* A converted service thunk may transfer only to a currently bound
     * import (or owned prepared code), never an arbitrary user address. */
    d=h->image;if(!d || target<0x10000 || target>=0xc0000000u) return 0;
    if(bound_import(d,target)) return 1;
    const struct ndis_module_set *m=d->platform.modules;
    for(unsigned i=0;m && i<m->count && i<NDIS_HOST_MODULES;i++)
        if(m->module[i].image && m->module[i].image->loaded && bound_import(m->module[i].image,target)) return 1;
    return 0;
}
int ndis_flags_resume(struct ndis_user_host *h,uint32_t address)
{
    if(!h || !h->image) return 0;
    struct ntimage *d=ndis_host_image_at(h,address);
    if(d && !ndis_flags_reach(d,address)) return 0;
    if(d && h->depth && h->depth<=NDIS_HOST_DEPTH) h->graph_return[h->depth-1]=0;
    if(h->depth && h->depth<=NDIS_HOST_DEPTH && h->graph_return[h->depth-1]) {
        uint32_t back=h->graph_return[h->depth-1];d=ndis_host_image_at(h,back);
        if(!d || !ndis_flags_reach(d,back)) return 0;
    }
    return 1;
}
/* Descriptors actually installed for this raw user task (arch/desc.c).
 * FS and GS select descriptors, not fixed meanings assigned to prefixes.
 * The host has no native TLS or LDT. Never resolve a kernel selector here. */
static int control_address(const struct ndis_user_host *h,uint16_t selector,uint32_t offset,
                           unsigned bytes,uint32_t *linear)
{
    uint32_t base=0,limit=UINT32_MAX;
    unsigned descriptor=selector&~3u;
    if(descriptor==(CIUKI_W32_FS_SELECTOR&~3u) && h->tib) { base=h->tib;limit=8191; }
    else if(descriptor!=0x18 && descriptor!=0x20) return 0;
    if(!bytes || offset>limit || bytes-1u>limit-offset || offset>UINT32_MAX-base) return 0;
    uint32_t at=base+offset;
    if(at<0x10000 || at>=0xc0000000u || bytes>0xc0000000u-at) return 0;
    *linear=at;return 1;
}
static uint16_t control_data_segment(const struct trap_frame *tf,const uint8_t *c,unsigned at,bool address16)
{
    unsigned m=c[at],mod=m>>6,rm=m&7;bool stack=false;
    if(address16) stack=rm==2 || rm==3 || (rm==6 && mod);
    else if(rm==4) { unsigned base=c[at+1]&7;stack=base==4 || (base==5 && mod); }
    else stack=rm==5 && mod;
    return (uint16_t)(stack?tf->user_ss:tf->ds);
}
static int control_breakpoint(struct ndis_user_host *h,struct ntimage *d,struct trap_frame *tf,
                              const struct ndis_flag_access *a,const struct ndis_flag_site *site)
{
    const struct ndis_flag_site s=*site;
    if(!s.control_bytes || s.control_bytes>15 || s.rva>d->pe.size ||
       s.control_bytes>d->pe.size-s.rva || d->pe.image[s.rva]!=0xcc) return 0;
    uint8_t live[15];uint32_t start=tf->eip-1;
    if(!a->read(a->context,start,live,s.control_bytes) || live[0]!=0xcc ||
       memcmp(live+1,s.control+1,s.control_bytes-1)) return 0;
    if(s.control_bytes==6 && s.control[0]==0xcd && s.control[1]==0x20) {
        if(!d->platform.vxd_provider || d->platform.vxd_provider->generation!=h->generation) return 0;
        struct trap_frame next=*tf;uint16_t service=pe_u16(s.control+2),device=pe_u16(s.control+4);
        uint32_t target=start+6;
        if(service&0x8000) {
            uint8_t back[4];uint32_t sp=next.user_esp;
            if(sp<0x10000 || sp>=0xc0000000u-4 || !a->read(a->context,sp,back,4)) return 0;
            target=pe_u32(back);if(!control_target(h,target)) return 0;
        }
#ifdef CIUKI_NDIS_HOST_MODEL
        if(!ndis_vxd_provider_call || !ndis_vxd_provider_call(d->platform.vxd_provider,device,service&0x7fff,&next)) return 0;
#else
        if(!ndis_vxd_provider_native_call ||
           !ndis_vxd_provider_native_call(h,d->platform.vxd_provider,device,service&0x7fff,&next)) return 0;
#endif
        next.eip=target;if(service&0x8000) next.user_esp+=4;
        ndis_host_retired(h,&next);*tf=next;return 1;
    }
    const uint8_t *c=s.control;unsigned k=prefixes(c,s.control_bytes),width=4;
    bool address16=false;unsigned override=0;
    for(unsigned j=0;j<k;j++) {
        if(c[j]==0x66) width=2;if(c[j]==0x67) address16=true;
        if(c[j]==0xf0) return 0;
        if(c[j]==0x26 || c[j]==0x2e || c[j]==0x36 || c[j]==0x3e || c[j]==0x64 || c[j]==0x65) override=c[j];
    }
    if(k>=s.control_bytes) return 0;
    unsigned op=c[k++];uint32_t target=0,new_sp=tf->user_esp;bool call=false,far=false;
    uint16_t selector=(uint16_t)tf->cs;
    /* Every callback stack installed by native.c uses the flat DPL3 data
     * descriptor. A changed SS must not redirect a mediated stack access. */
    if(tf->user_ss!=0x23 || tf->cs!=0x1b) return 0;
    if(op==0xc2 || op==0xc3 || op==0xca || op==0xcb) {
        uint8_t value[8];far=op==0xca || op==0xcb;unsigned bytes=width*(far?2u:1u);uint32_t address;
        if(!control_address(h,(uint16_t)tf->user_ss,new_sp,bytes,&address) ||
           !a->read(a->context,address,value,bytes)) return 0;
        target=width==2?pe_u16(value):pe_u32(value);if(far) selector=pe_u16(value+width);new_sp+=bytes;
        unsigned discard=(op==0xc2 || op==0xca)?pe_u16(c+k):0;
        if(discard>0xc0000000u-new_sp) return 0;new_sp+=discard;
    } else if(op==0x9a || op==0xea) {
        far=true;call=op==0x9a;
        if(width+2u>s.control_bytes-k) return 0;
        target=width==2?pe_u16(c+k):pe_u32(c+k);selector=pe_u16(c+k+width);
    } else if(op==0xff && k<s.control_bytes) {
        unsigned m=c[k],kind=(m>>3)&7;
        if(kind<2 || kind>5) return 0;call=kind==2 || kind==3;far=kind==3 || kind==5;
        if((m>>6)==3) { if(far) return 0;target=reg_get(tf,m&7); }
        else {
            uint32_t address;unsigned reg;uint16_t data=control_data_segment(tf,c,k,address16);
            switch(override) {
            case 0x26:data=(uint16_t)tf->es;break;case 0x2e:data=(uint16_t)tf->cs;break;
            case 0x36:data=(uint16_t)tf->user_ss;break;case 0x3e:data=(uint16_t)tf->ds;break;
            case 0x64:data=(uint16_t)tf->fs;break;case 0x65:data=(uint16_t)tf->gs;break;
            default:break;
            }
            if(!effective(c,s.control_bytes,&k,tf,address16,&address,&reg)) return 0;
            uint8_t value[6];unsigned bytes=width+(far?2u:0u);
            if(!control_address(h,data,address,bytes,&address) || !a->read(a->context,address,value,bytes)) return 0;
            target=width==2?pe_u16(value):pe_u32(value);if(far) selector=pe_u16(value+width);
        }
        if(width==2) target&=0xffff;
    } else return 0;
    /* Same-privilege nonconforming code: the only executable descriptor
     * owned by this host is its actual flat user CS. No call gate or task
     * switch can escape the driver process through a foreign selector. */
    /* CALL/JMP permit RPL <= CPL and set CS.RPL = CPL. RET requires
     * return RPL >= CPL; only the same privilege exists in this host. */
    bool client=far && ndis_system_vm_native_target && ndis_system_vm_native_target(h,selector,target);
    if((!client && (selector&~3u)!=0x18) || ((op==0xca || op==0xcb) && (selector&3u)!=3)) return 0;
    unsigned pushed=width*(far?2u:1u);
    if(call && (new_sp<0x10000u+pushed || !a->probe_write ||
       !a->probe_write(a->context,new_sp-pushed,pushed))) return 0;
    uint32_t imported_return=0;
    if(!client && !ndis_host_image_at(h,target) && target!=h->dispatcher_return) {
        imported_return=start+s.control_bytes;
        if(!call) {
            uint8_t value[4];
            if(new_sp<0x10000 || new_sp>=0xc0000000u || width>0xc0000000u-new_sp ||
               !a->read(a->context,new_sp,value,width)) return 0;
            imported_return=width==2?pe_u16(value):pe_u32(value);
        }
        struct ntimage *back=ndis_host_image_at(h,imported_return);
        if(imported_return!=h->dispatcher_return && (!back || !ndis_flags_reach(back,imported_return))) return 0;
    }
    if(!client && !control_target(h,target)) return 0;
    if(client && (!ndis_system_vm_native_transfer || !ndis_system_vm_native_transfer_abort ||
                  !ndis_system_vm_native_transfer(h,selector,target,width))) return 0;
    if(call) {
        uint8_t value[8]={0};pe_put32(value,start+s.control_bytes);
        if(far) pe_put16(value+width,(uint16_t)tf->cs);
        if(!a->write(a->context,new_sp-pushed,value,pushed)) {
            if(client) ndis_system_vm_native_transfer_abort(h);return 0;
        }
        new_sp-=pushed;
    }
    if(imported_return && imported_return!=h->dispatcher_return && h->depth && h->depth<=NDIS_HOST_DEPTH)
        h->graph_return[h->depth-1]=imported_return;
    tf->eip=target;tf->cs=selector|3u;tf->user_esp=new_sp;ndis_host_retired(h,tf);return 1;
}
static uint32_t alu(struct trap_frame *tf,unsigned op,uint32_t x,uint32_t y,unsigned width)
{
    uint32_t mask=width==4?UINT32_MAX:(1u<<(width*8))-1,sign=1u<<(width*8-1);
    x&=mask;y&=mask;
    unsigned carry=(op==2 || op==3)?tf->eflags&1:0;
    uint64_t wide;uint32_t z,flags=0;
    if(op==0 || op==2) {
        wide=(uint64_t)x+y+carry;z=(uint32_t)wide&mask;
        if(wide>mask) flags|=1;
        if((~(x^y)&(x^z))&sign) flags|=0x800;
        if((x^y^z)&16) flags|=16;
    } else if(op==3 || op==5 || op==7) {
        wide=(uint64_t)y+carry;z=(x-(uint32_t)wide)&mask;
        if(x<wide) flags|=1;
        if(((x^y)&(x^z))&sign) flags|=0x800;
        if((x^y^z)&16) flags|=16;
    } else { z=op==1?x|y:op==4?x&y:x^y; }
    if(!z) flags|=0x40;
    if(z&sign) flags|=0x80;
    unsigned parity=z&255;parity^=parity>>4;parity^=parity>>2;parity^=parity>>1;
    if(!(parity&1)) flags|=4;
    tf->eflags=(tf->eflags&~0x8d5u)|flags;return z;
}
static bool condition(unsigned cc,uint32_t flags)
{
    bool value=false,cf=!!(flags&1),zf=!!(flags&0x40),sf=!!(flags&0x80),of=!!(flags&0x800);
    switch(cc>>1) {
    case 0:value=of;break;case 1:value=cf;break;case 2:value=zf;break;
    case 3:value=cf||zf;break;case 4:value=sf;break;case 5:value=!!(flags&4);break;
    case 6:value=sf!=of;break;case 7:value=zf||(sf!=of);break;
    }
    return value^!!(cc&1);
}
static uint32_t shift(struct trap_frame *tf,unsigned op,uint32_t value,unsigned count,unsigned width)
{
    unsigned bits=width*8,masked=count&31,n=masked;
    uint32_t mask=width==4?UINT32_MAX:(1u<<bits)-1,sign=1u<<(bits-1);
    value&=mask;uint32_t original=value;unsigned cf=tf->eflags&1;
    if(op<2) n%=bits;
    else if(op<4) n%=bits+1;
    if(!n) {
        if(masked && op<2) tf->eflags=(tf->eflags&~1u)|(op==0?value&1:!!(value&sign));
        return value;
    }
    for(unsigned i=0;i<n;i++) {
        unsigned bit;
        if(op==0 || op==2 || op==4 || op==6) {
            bit=!!(value&sign);value=(value<<1)&mask;
            if(op==0) value|=bit;else if(op==2) value|=cf;
        } else {
            bit=value&1;value>>=1;
            if(op==1) value|=bit?sign:0;else if(op==3) value|=cf?sign:0;
            else if(op==7) value|=original&sign;
        }
        cf=bit;
    }
    tf->eflags=(tf->eflags&~1u)|cf;
    if(op>=4) {
        /* AF is undefined. Preserve it; publish the defined S/Z/P flags. */
        unsigned parity=value&255;parity^=parity>>4;parity^=parity>>2;parity^=parity>>1;
        tf->eflags=(tf->eflags&~0xc4u)|(!value?0x40u:0)|((value&sign)?0x80u:0)|(!(parity&1)?4u:0);
    }
    if(masked==1) {
        bool of=op==5?!!(original&sign):op==7?false:
            (op==1 || op==3)?!!(value&sign)^!!(value&(sign>>1)):!!(value&sign)^!!cf;
        tf->eflags=(tf->eflags&~0x800u)|(of?0x800u:0);
    }
    return value;
}
static uint32_t double_shift(struct trap_frame *tf,bool right,uint32_t value,uint32_t source,
                             unsigned count,unsigned width)
{
    unsigned bits=width*8,n=count&31;
    uint32_t mask=width==4?UINT32_MAX:0xffffu,sign=1u<<(bits-1);
    value&=mask;source&=mask;
    if(!n) return value;
    uint32_t original=value;unsigned cf=0;
    /* Intel leaves 16-bit counts above 16 undefined. Continue these bounded
     * steps there too, without relying on a host CPU's undefined result. */
    for(unsigned i=0;i<n;i++) {
        if(right) {
            cf=value&1;value=(value>>1)|((source&1)?sign:0);source>>=1;
        } else {
            cf=!!(value&sign);value=((value<<1)|!!(source&sign))&mask;source=(source<<1)&mask;
        }
    }
    unsigned parity=value&255;parity^=parity>>4;parity^=parity>>2;parity^=parity>>1;
    tf->eflags=(tf->eflags&~0xc5u)|cf|(!value?0x40u:0)|((value&sign)?0x80u:0)|(!(parity&1)?4u:0);
    if(n==1) tf->eflags=(tf->eflags&~0x800u)|(((original^value)&sign)?0x800u:0);
    return value;
}
int ndis_flags_page_fault(struct ndis_user_host *h,struct trap_frame *tf,uint32_t fault,
                          const struct ndis_flag_access *a)
{
    if(!ndis_host_live(h) || !tf || tf->vector!=14 || (tf->err&31)!=7 ||
       (tf->cs&3)!=3 || (tf->eflags&0x20000) || !a || !a->read) return 0;
    struct ntimage *d=ndis_host_image_at(h,fault);
    if(!d || !ndis_flags_valid(d)) return 0;
    struct pe_image *p=&d->pe;
    /* A formerly executable INIT boundary page can contain only live writable
     * data after retirement. It stays protected, and still needs mediation.
     * PF error bits prove protection; pe_store enforces current section writes. */
    if(fault<p->base || fault-p->base>=p->size) return 0;
    uint8_t c[15];unsigned length;
    for(length=1;length<=15;length++) {
        if(tf->eip>0xbfffffffu-(length-1) || !a->read(a->context,tf->eip+length-1,c+length-1,1)) return 0;
        uint32_t n=0;const char *why=0;
        if(ndis_instruction_length(c,length,&n,&why)) break;
        if(!why || strncmp(why,"instruction-truncated",22)) return 0;
    }
    if(length>15) return 0;
    struct trap_frame next=*tf;
    unsigned at=0,width=4,rep=0;bool address16=false,lock=false;
    for(;at<length;at++) {
        uint8_t b=c[at];
        if(b==0x66) width=2;else if(b==0x67) address16=true;
        else if(b==0xf3 || b==0xf2) rep=b;else if(b==0xf0) lock=true;
        else if(b==0x26 || b==0x2e || b==0x36 || b==0x3e) { /* flat user selectors */ }
        else break; /* FS/GS need a segment-base service; never guess. */
    }
    if(at>=length) return 0;
    unsigned op=c[at++],reg=0;uint32_t address=0,value=0,old=0,high=0;bool read_old=false;
    if(op>=0xd8 && op<=0xdf) {
        bool small=width==2;
        if(lock || rep || at>=length || !a->x87 || !a->x87_commit || !a->probe_write) return 0;
        unsigned modrm=c[at];width=ndis_x87_store_bytes(op,modrm,small);
        if(!width || !effective(c,length,&at,tf,address16,&address,&reg) || at!=length ||
           fault<address || fault-address>=width || !a->probe_write(a->context,address,width)) return 0;
        uint8_t state[108],data[108];
        if(!a->read(a->context,address,data,width)) return 0;
        int r=a->x87(a->context,op,modrm,small,tf,address,state,data);
        if(r==2) return 3;                  /* dispatch #MF at the original EIP */
        if(r!=1 || !ndis_flags_store(h,address,data,width)) return 0;
        a->x87_commit(a->context,state);
        next.eip+=length;ndis_host_retired(h,&next);*tf=next;return 1;
    }
    if(op==0xc8) { /* ENTER: stage ordered pushes, including overlapping reads. */
        if(lock || rep || length-at!=3 || !a->probe_write) return 0;
        unsigned allocation=pe_u16(c+at),level=c[at+2]&31u;
        unsigned bytes=(level?level+1:1)*width;
        if(tf->user_esp>0xc0000000u || tf->user_esp<bytes+allocation) return 0;
        address=tf->user_esp-bytes;uint32_t final=address-allocation;
        if((fault<address || fault-address>=bytes) && (fault<final || fault-final>=width)) return 0;
        if(!a->probe_write(a->context,final,width)) return 0;
        uint8_t frame[128];uint32_t initial=tf->user_esp-width;
        if(width==2) pe_put16(frame+bytes-width,(uint16_t)tf->ebp);
        else pe_put32(frame+bytes-width,tf->ebp);
        for(unsigned i=1;i<level;i++) {
            if(tf->ebp<i*width || tf->ebp-i*width>0xc0000000u-width) return 0;
            uint32_t source=tf->ebp-i*width;uint8_t *out=frame+bytes-(i+1)*width;
            for(unsigned k=0;k<width;k++) {
                uint32_t from=source+k;
                if(from>=tf->user_esp-i*width && from<tf->user_esp)
                    out[k]=frame[from-address]; /* earlier simulated pushes */
                else if(!a->read(a->context,from,out+k,1)) return 0;
            }
        }
        if(level) {
            if(width==2) pe_put16(frame,(uint16_t)initial);else pe_put32(frame,initial);
        }
        if(!ndis_flags_store(h,address,frame,bytes)) return 0;
        reg_set(&next,5,width,initial);next.user_esp=final;next.eip+=length;
        ndis_host_retired(h,&next);
        next.eflags=(next.eflags&~(0x3000u|0x20000u|0x4000u))|0x202u;
        *tf=next;return 1;
    }
    if((op>=0x50 && op<=0x57) || op==0x68 || op==0x6a || op==0xe8 ||
       (op==0xff && at<length && (((c[at]>>3)&7)==2 || ((c[at]>>3)&7)==6))) {
        /* Read every source, including ESP-relative memory and PUSH ESP,
         * before changing the stack. Near CALL pushes its next EIP. */
        if(lock || rep || tf->user_esp<width) return 0;
        bool call=op==0xe8;uint32_t target=tf->eip+length;
        if(op>=0x50 && op<=0x57) value=reg_get(tf,op-0x50);
        else if(op==0x68 || op==0xe8) {
            if(width!=length-at) return 0;
            uint32_t immediate=width==2?pe_u16(c+at):pe_u32(c+at);at+=width;
            if(call) target+=width==2?(uint32_t)(int32_t)(int16_t)immediate:immediate;
            else value=immediate;
        } else if(op==0x6a) {
            if(at+1!=length) return 0;
            value=(uint32_t)(int32_t)(int8_t)c[at++];
        } else {
            call=((c[at]>>3)&7)==2;
            if((c[at]>>6)==3) value=reg_get(tf,c[at++]&7);
            else {
                uint32_t from;uint8_t data[4]={0};
                if(!effective(c,length,&at,tf,address16,&from,&reg) || !a->read(a->context,from,data,width)) return 0;
                value=pe_u32(data);
            }
            if(call) target=value;
        }
        if(at!=length) return 0;
        if(call) {
            if(width==2) target&=0xffff;
            /* No kernel/supervisor EIP is supplied by an emulated transfer. */
            if(target>0xbfffffffu) return 0;
            value=tf->eip+length;
        }
        uint8_t data[4];if(width==2) pe_put16(data,(uint16_t)value);else pe_put32(data,value);
        address=tf->user_esp-width;
        if(fault<address || fault-address>=width || !ndis_flags_store(h,address,data,width)) return 0;
        next.user_esp=address;next.eip=target;ndis_host_retired(h,&next);
        next.eflags=(next.eflags&~(0x3000u|0x20000u|0x4000u))|0x202u;
        *tf=next;return 1;
    }
    if(op==0x60) { /* PUSHA/PUSHAD: one complete, bounded stack frame. */
        unsigned bytes=8*width;uint8_t frame[32];
        if(lock || rep || at!=length || tf->user_esp<bytes) return 0;
        address=tf->user_esp-bytes;
        if(fault<address || fault-address>=bytes) return 0;
        for(unsigned i=0;i<8;i++) {
            uint32_t v=reg_get(tf,7-i); /* low address: DI,SI,BP,original SP,... */
            if(width==2) pe_put16(frame+i*width,(uint16_t)v);
            else pe_put32(frame+i*width,v);
        }
        if(!ndis_flags_store(h,address,frame,bytes)) return 0;
        next.user_esp=address;next.eip+=length;ndis_host_retired(h,&next);
        next.eflags=(next.eflags&~(0x3000u|0x20000u|0x4000u))|0x202u;
        *tf=next;return 1;
    }
    if(op==0x0f && at<length && (c[at]==0x00 || c[at]==0x01)) {
        /* fx-ndis round 33 (the store census, tests/host/ndis/store_census_test.c):
         * SLDT/STR (0F 00 /0 /1) and SGDT/SIDT/SMSW (0F 01 /0 /1 /4) to memory,
         * which CPL3 executes when CR4.UMIP is clear (Intel SDM Vol. 2B, SLDT,
         * STR, SMSW: a memory destination always receives 16 bits whatever the
         * operand size; SGDT/SIDT: six bytes, the 16-bit limit then the base;
         * with a 16-bit operand size the current SDM stores the full 32-bit
         * base, older editions a 24-bit base and a zero byte, so the service
         * executes the instruction's own operand size). LOCK is #UD; REP/REPNE
         * are reserved. The values are those the faulting thread would store
         * on this CPU (a->system). */
        unsigned second=c[at++],which;const bool operand16=width==2;
        if(lock || rep || !a->system || at>=length) return 0;
        unsigned ext=(c[at]>>3)&7;
        if(second==0x00 && ext<=1) which=ext;
        else if(second==0x01 && ext<=1) which=2+ext;
        else if(second==0x01 && ext==4) which=4;
        else return 0;
        if(!effective(c,length,&at,tf,address16,&address,&reg) || at!=length) return 0;
        width=which==2 || which==3?6:2;
        uint8_t data[6]={0};
        if(fault<address || fault-address>=width || address<p->base || address-p->base>p->size ||
           width>p->size-(address-p->base) || !a->system(a->context,which,operand16,data) ||
           !ndis_flags_store(h,address,data,width)) return 0;
        next.eip+=length;ndis_host_retired(h,&next);
        next.eflags=(next.eflags&~(0x3000u|0x20000u|0x4000u))|0x202u;
        *tf=next;return 1;
    }
    bool string=op==0xa4 || op==0xa5 || op==0xaa || op==0xab;
    if(rep && (!string || rep!=0xf3)) return 0;
    if(string) {
        if(lock || (rep && !(address16?tf->ecx&0xffff:tf->ecx))) return 0;
        if(!(op&1)) width=1;
        address=address16?tf->edi&0xffff:tf->edi;
        value=reg_value(tf,0,width);
        if(op==0xa4 || op==0xa5) {
            uint8_t src[4]={0};uint32_t from=address16?tf->esi&0xffff:tf->esi;
            if(!a->read(a->context,from,src,width)) return 0;
            value=pe_u32(src);
            reg_set(&next,6,address16?2:4,tf->esi+((tf->eflags&0x400)?0u-width:width));
        }
        reg_set(&next,7,address16?2:4,tf->edi+((tf->eflags&0x400)?0u-width:width));
        if(rep) reg_set(&next,1,address16?2:4,tf->ecx-1);
    } else if(op==0xa2 || op==0xa3) {
        if(lock) return 0;
        if(op==0xa2) width=1;
        unsigned n=address16?2:4;if(n>length-at) return 0;
        address=n==2?pe_u16(c+at):pe_u32(c+at);at+=n;value=reg_value(tf,0,width);
    } else {
        bool two=op==0x0f;
        if(two) { if(at>=length) return 0;op=0x100+c[at++]; }
        if(op==0x88 || op==0xc6 || op==0x86 || op==0x80 || op==0xf6 || op==0xfe ||
           op==0x1b0 || op==0x1c0 || op==0xc0 || op==0xd0 || op==0xd2 ||
           (op>=0x190 && op<=0x19f) || (op<0x40 && !(op&1))) width=1;
        struct trap_frame ea=*tf;
        /* POP r/m computes an ESP-based destination after popping. */
        if(op==0x8f) ea.user_esp+=width;
        if(!effective(c,length,&at,&ea,address16,&address,&reg)) return 0;
        value=reg_value(tf,reg,width);
        if(op==0x1ab || op==0x1b3 || op==0x1bb) {
            int32_t bit=width==2?(int16_t)value:(int32_t)value;
            /* Signed bit-string index uses floor division, including -1. */
            int32_t word=bit/(int32_t)(width*8);
            if(bit<0 && bit%(int32_t)(width*8)) word--;
            address+=(uint32_t)word*width;
        }
        if(op==0xc6 || op==0xc7 || op==0x80 || op==0x81 || op==0x83) {
            unsigned n=(op==0xc6 || op==0x80 || op==0x83)?1:width;
            if(n>length-at) return 0;
            value=n==1?c[at]:n==2?pe_u16(c+at):pe_u32(c+at);
            if(op==0x83) value=(uint32_t)(int32_t)(int8_t)value;
            at+=n;
        }
        if(op>=0x190 && op<=0x19f) {
            if(lock) return 0;
            value=condition(op&15,tf->eflags);
        } else if(op==0x1c7) {
            uint8_t src[8];
            if(width!=4 || reg!=1 || !a->read(a->context,address,src,8)) return 0;
            width=8;value=pe_u32(src);high=pe_u32(src+4);
            bool equal=tf->eax==value && tf->edx==high;
            next.eflags=(next.eflags&~0x40u)|(equal?0x40u:0);
            if(equal) { value=tf->ebx;high=tf->ecx; }
            else { next.eax=value;next.edx=high; }
        } else if(op==0x88 || op==0x89 || op==0xc6 || op==0xc7) {
            if(lock || ((op==0xc6 || op==0xc7) && reg)) return 0;
        } else if(op==0x8f) {
            uint8_t src[4]={0};
            if(lock || reg || !a->read(a->context,tf->user_esp,src,width)) return 0;
            value=pe_u32(src);next.user_esp+=width;
        } else read_old=true;
        if(read_old) {
            uint8_t src[4]={0};if(!a->read(a->context,address,src,width)) return 0;
            old=pe_u32(src);
            if(op<0x38 && (op&7)<=1) value=alu(&next,op>>3,old,value,width);
            else if(op==0x80 || op==0x81 || op==0x83) {
                if(reg==7) return 0; /* CMP cannot have caused this write fault */
                value=alu(&next,reg,old,value,width);
            } else if(op==0x86 || op==0x87) reg_set(&next,reg,width,old);
            else if(op==0xc0 || op==0xc1 || (op>=0xd0 && op<=0xd3)) {
                if(lock) return 0;
                unsigned count=op==0xc0 || op==0xc1 ? (at<length?c[at++]:256) :
                    op==0xd0 || op==0xd1 ? 1 : tf->ecx&255;
                if(count==256) return 0;
                value=shift(&next,reg,old,count,width);
            } else if(op==0x1a4 || op==0x1a5 || op==0x1ac || op==0x1ad) {
                if(lock) return 0;
                unsigned count=tf->ecx&255;
                if(!(op&1)) { if(at>=length) return 0;count=c[at++]; }
                value=double_shift(&next,!!(op&8),old,value,count,width);
            } else if(op==0x1ab || op==0x1b3 || op==0x1bb || op==0x1ba) {
                unsigned bit=value;
                if(op==0x1ba) { if(reg<5 || at>=length) return 0;bit=c[at++]; }
                uint32_t mask=1u<<(bit&(width*8-1));
                next.eflags=(next.eflags&~1u)|!!(old&mask);
                unsigned kind=op==0x1ba?reg:op==0x1ab?5:op==0x1b3?6:7;
                value=kind==5?old|mask:kind==6?old&~mask:old^mask;
            }
            else if(op==0x1c0 || op==0x1c1) { value=alu(&next,0,old,value,width);reg_set(&next,reg,width,old); }
            else if(op==0x1b0 || op==0x1b1) {
                uint32_t mask=width==4?UINT32_MAX:(1u<<(width*8))-1;
                alu(&next,5,reg_value(tf,0,width),old,width);
                if((reg_value(tf,0,width)&mask)!=old) { reg_set(&next,0,width,old);value=old; }
            } else if((op==0xfe || op==0xff) && reg<=1) {
                value=alu(&next,reg?5:0,old,1,width);next.eflags=(next.eflags&~1u)|(tf->eflags&1);
            } else if((op==0xf6 || op==0xf7) && (reg==2 || reg==3)) {
                value=reg==2?~old:alu(&next,5,0,old,width);
            } else return 0;
        }
    }
    if(at!=length || fault<address || fault-address>=width || address<p->base ||
       address-p->base>p->size || width>p->size-(address-p->base)) return 0;
    uint8_t data[8];pe_put32(data,value);pe_put32(data+4,high);
    /* No interrupt disable: one UP host and one element, no foreign callback
     * can run until the trap returns. LOCK is atomic against this host's ISR. */
    if(!ndis_flags_store(h,address,data,width)) return 0;
    if(!rep || !(address16?next.ecx&0xffff:next.ecx)) {
        next.eip+=length;ndis_host_retired(h,&next);
    }
    next.eflags=(next.eflags&~(0x3000u|0x20000u|0x4000u))|0x202u;
    *tf=next;return 1;
}
