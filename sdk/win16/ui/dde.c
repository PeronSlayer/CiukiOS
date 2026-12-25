/* DDE, WM_DROPFILES and global-block ownership between 16-bit and native.
 *
 * Contract P5 class 8 (win16-subsystem-contract.md) and the fx-bc-w16c
 * round 4 amendment. INITIATE, TERMINATE, UNADVISE and REQUEST map the
 * window handle only; ADVISE, DATA and POKE copy the 16-bit global block
 * into a native GMEM_DDESHARE block and repack with PackDDElParam; EXECUTE
 * moves the command block between the Win16 lParam high word and the Win32
 * lParam; ACK tells an atom from a handle (Wine 10.0
 * dlls/user.exe16/message.c, convert_handle_16_to_32/32_to_16).
 *
 * Wine never frees the copies (its FIXMEs). Here every copy is a ledger
 * entry pairing the ORIGINAL block (owned by the sender's world) with the
 * bridge COPY (handed to the receiver's world), and the bridge frees the
 * block that the DDE rules give to nobody (Microsoft, WM_DDE_DATA,
 * WM_DDE_POKE, WM_DDE_ADVISE, WM_DDE_EXECUTE and WM_DDE_ACK remarks):
 *  - identity: a block crossing back to its own world is the original
 *    again; the copy is freed when that message is consumed;
 *  - ACK: a positive ACK that transfers ownership (ADVISE always, DATA and
 *    POKE with fRelease) means the receiver owns the copy: the bridge frees
 *    the original the sender believes freed. A negative ACK, or a positive
 *    one without fRelease, leaves the original with the sender: the bridge
 *    frees the copy. The ACK of an EXECUTE frees the copy (the client frees
 *    its own command block);
 *  - DATA without fAckReq and with fRelease: the receiver owns the copy at
 *    once, the original is freed when the message is consumed (16-bit
 *    receiver) or posted (native receiver, including this process);
 *  - a failed post frees the copy made for it (the poster keeps its block);
 *  - a 16-bit GlobalFree of an original frees its copy; a TERMINATE
 *    consumed by a 16-bit window frees the guest copies its partner left;
 *    host teardown frees every native copy still held;
 *  - a message's receiver rules apply only to transfers that existed when
 *    the message was converted (fx-hostfix round 2). A window procedure can
 *    free the block it received (the server's hOptions after a positive ACK
 *    to ADVISE) and post new DATA whose copy the native heap places at the
 *    freed copy's address; matched by that address when the procedure
 *    returns, the new DATA's copy was freed before its receiver got it.
 * WM_DROPFILES converts DROPFILES and DROPFILESTRUCT16 (Wine 10.0
 * dlls/shell.dll16/shell.c); the receiver frees with DragFinish.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
enum {ORIGIN_GUEST=1,ORIGIN_NATIVE=2};
enum {FLAG_RELEASE=1,FLAG_ACKREQ=2};
enum {FREE_COPY,FREE_ORIGINAL};
static uintptr_t function(struct w16ui *c,const char *module,const char *name) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,module,name):0;
    if(!f)w16ui_fail(c,127,"win16-dde-native-export");return f;
}
typedef HANDLE(W32API *alloc_fn)(unsigned,uint32_t);typedef void *(W32API *lock_fn)(HANDLE);
typedef int(W32API *unlock_fn)(HANDLE);typedef HANDLE(W32API *free_fn)(HANDLE);typedef uint32_t(W32API *size_fn)(HANDLE);
void w16ui_native_free(struct w16ui *c,uintptr_t block) {
    uintptr_t f=function(c,"kernel32.dll","GlobalFree");
    if(f && block)((free_fn)f)((HANDLE)block);
}
void w16ui_guest_free(struct w16ui *c,uint16_t guest) {
    uint32_t a[1]={guest},ignored;
    if(guest && c->ops.kernel)(void)c->ops.kernel(c->opaque,17,a,&ignored);
}
uint32_t w16ui_native_size(struct w16ui *c,uintptr_t block) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,"kernel32.dll","GlobalSize"):0;
    return f && block?((size_fn)f)((HANDLE)block):0;
}
/* A 16-bit global block copied into a new native block of the same size. */
int w16ui_block_to32(struct w16ui *c,uint16_t guest,unsigned flags,uintptr_t *native) {
    *native=0;
    if(!c->ops.global_lock || !c->ops.global_unlock)return w16ui_fail(c,50,"win16-global-lock-unbound");
    uint32_t far,bytes;if(!c->ops.global_lock(c->opaque,guest,&far,&bytes))return w16ui_fail(c,6,"win16-transfer-guest-handle");
    uintptr_t a=function(c,"kernel32.dll","GlobalAlloc"),l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    HANDLE h=0;int ok=0;
    if(a && l && u && bytes && bytes<=W16UI_TRANSFER_LIMIT){h=((alloc_fn)a)(flags,bytes);void *data=h?((lock_fn)l)(h):0;
        if(data){ok=w16ui_read_huge(c,far,data,bytes);((unlock_fn)u)(h);}}
    c->ops.global_unlock(c->opaque,guest);
    if(!ok){if(h)w16ui_native_free(c,(uintptr_t)h);return w16ui_fail(c,bytes>W16UI_TRANSFER_LIMIT?8:487,"win16-transfer-block-copy");}
    *native=(uintptr_t)h;return 1;
}
/* A guest block allocated (KERNEL.GlobalAlloc, owner: the current task)
 * and filled with bytes. */
int w16ui_guest_alloc(struct w16ui *c,unsigned flags,const void *bytes,uint32_t size,uint16_t *guest) {
    *guest=0;
    if(!c->ops.kernel || !c->ops.global_lock || !c->ops.global_unlock)return w16ui_fail(c,50,"win16-global-heap-unbound");
    if(!size || size>W16UI_TRANSFER_LIMIT)return w16ui_fail(c,8,"win16-transfer-block-size");
    uint32_t a[2]={flags,size},h=0,far,bytes_out;
    if(!c->ops.kernel(c->opaque,15,a,&h) || !h)return w16ui_fail(c,8,"win16-transfer-guest-alloc");
    if(!c->ops.global_lock(c->opaque,(uint16_t)h,&far,&bytes_out)){w16ui_guest_free(c,(uint16_t)h);return w16ui_fail(c,6,"win16-transfer-guest-lock");}
    int ok=w16ui_write_huge(c,far,bytes,size);c->ops.global_unlock(c->opaque,(uint16_t)h);
    if(!ok){w16ui_guest_free(c,(uint16_t)h);return 0;}
    *guest=(uint16_t)h;return 1;
}
int w16ui_block_to16(struct w16ui *c,uintptr_t native,unsigned flags,uint16_t *guest) {
    *guest=0;
    uintptr_t l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    uint32_t bytes=w16ui_native_size(c,native);if(!l || !u)return 0;
    if(!bytes)return w16ui_fail(c,6,"win16-transfer-native-handle");
    const void *data=((lock_fn)l)((HANDLE)native);if(!data)return w16ui_fail(c,6,"win16-transfer-native-handle");
    int ok=w16ui_guest_alloc(c,flags,data,bytes,guest);((unlock_fn)u)((HANDLE)native);return ok;
}
/* Microsoft Windows 3 Developer's Workshop, ch. 6 "GDI Objects": Value
 * carries a shared GDI handle. CF_METAFILEPICT carries its picture handle
 * and the owner must also delete the nested metafile (standard formats).
 * The picture and metafile conversions match Wine gdi.exe16/metafile.c
 * and user.exe16/user.c; every new resource follows this message's ledger. */
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put32(uint8_t *p,uint32_t value){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(value>>(8*i));}
static void graphic_free(struct w16ui *c,struct w16ui_transfer *t,int native) {
    if(native) {
        if(t->native_mf) {
            uintptr_t f=function(c,"gdi32.dll","DeleteMetaFile");
            if(f)((int(W32API *)(uint32_t))f)(t->native_mf);
        }
        if(t->native_pict)w16ui_native_free(c,t->native_pict);
        t->native_mf=0;t->native_pict=0;
    } else {
        uint16_t pict=t->guest_pict,bits=t->guest_mf;t->guest_pict=t->guest_mf=0;
        w16ui_guest_free(c,bits);w16ui_guest_free(c,pict);
    }
}
static int picture32(struct w16ui *c,uint16_t guest,struct w16ui_transfer *t) {
    uint32_t far,bytes;uint8_t pict[8],header[18];
    if(!c->ops.global_lock(c->opaque,guest,&far,&bytes))return w16ui_fail(c,6,"win16-dde-picture");
    int ok=bytes>=8 && w16ui_read(c,far,pict,8);c->ops.global_unlock(c->opaque,guest);if(!ok)return 0;
    t->guest_pict=guest;t->guest_mf=(uint16_t)(pict[6]|pict[7]<<8);
    if(!c->ops.global_lock(c->opaque,t->guest_mf,&far,&bytes))return w16ui_fail(c,6,"win16-dde-metafile");
    ok=bytes>=18 && w16ui_read(c,far,header,18);
    uint32_t words=ok?get32(header+6):0;
    uint8_t *bits=words>=9 && words<=bytes/2 && words<=W16UI_TRANSFER_LIMIT/2?c->ops.allocate(c->opaque,words*2):0;
    ok=bits && w16ui_read_huge(c,far,bits,words*2);c->ops.global_unlock(c->opaque,t->guest_mf);
    uintptr_t set=function(c,"gdi32.dll","SetMetaFileBitsEx");
    if(ok && set)t->native_mf=((uint32_t(W32API *)(uint32_t,const uint8_t *))set)(words*2,bits);
    if(bits)c->ops.release(c->opaque,bits);
    if(!t->native_mf)return w16ui_fail(c,13,"win16-dde-metafile");
    uintptr_t a=function(c,"kernel32.dll","GlobalAlloc"),l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    if(a && l && u)t->native_pict=(uintptr_t)((alloc_fn)a)(0x2042,16);
    uint8_t *out=t->native_pict?((lock_fn)l)((HANDLE)t->native_pict):0;
    if(!out)return w16ui_fail(c,8,"win16-dde-picture");
    for(unsigned i=0;i<3;i++)put32(out+i*4,(uint32_t)(int32_t)(int16_t)(pict[i*2]|pict[i*2+1]<<8));
    put32(out+12,t->native_mf);((unlock_fn)u)((HANDLE)t->native_pict);return 1;
}
static int picture16(struct w16ui *c,uintptr_t native,struct w16ui_transfer *t) {
    uintptr_t l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock"),g=function(c,"gdi32.dll","GetMetaFileBitsEx");
    if(!l || !u || !g || w16ui_native_size(c,native)<16)return w16ui_fail(c,13,"win16-dde-picture");
    const uint8_t *in=((lock_fn)l)((HANDLE)native);if(!in)return w16ui_fail(c,6,"win16-dde-picture");
    uint8_t pict[8];for(unsigned i=0;i<3;i++){pict[i*2]=in[i*4];pict[i*2+1]=in[i*4+1];}
    t->native_pict=native;t->native_mf=get32(in+12);((unlock_fn)u)((HANDLE)native);
    typedef uint32_t(W32API *bits_fn)(uint32_t,uint32_t,void *);
    uint32_t size=((bits_fn)g)(t->native_mf,0,0);
    uint8_t *bits=size && size<=W16UI_TRANSFER_LIMIT?c->ops.allocate(c->opaque,size):0;
    int ok=bits && ((bits_fn)g)(t->native_mf,size,bits)==size && w16ui_guest_alloc(c,0x2002,bits,size,&t->guest_mf);
    if(bits)c->ops.release(c->opaque,bits);if(!ok)return w16ui_fail(c,8,"win16-dde-metafile");
    pict[6]=(uint8_t)t->guest_mf;pict[7]=(uint8_t)(t->guest_mf>>8);
    return w16ui_guest_alloc(c,0x2002,pict,8,&t->guest_pict);
}
/* Rewrite only the handle in DATA/POKE Value, preserving the flags, format
 * and any trailing bytes. Native HANDLE width follows the host model. */
static int graphics32(struct w16ui *c,unsigned message,uintptr_t *block,struct w16ui_transfer *t) {
    if(message!=0x3e5 && message!=0x3e7)return 1;
    uintptr_t l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock"),a=function(c,"kernel32.dll","GlobalAlloc");
    uint32_t size=w16ui_native_size(c,*block);if(!l || !u || !a || size<4)return w16ui_fail(c,13,"win16-dde-data");
    const uint8_t *in=((lock_fn)l)((HANDLE)*block);if(!in)return w16ui_fail(c,6,"win16-dde-data");
    unsigned format=in[2]|in[3]<<8;int pict=format==3 || format==0x83,gdi=format==2 || format==9 || format==0x82,ok=1;
    if(format==14 || format==0x8e){((unlock_fn)u)((HANDLE)*block);return w16ui_fail(c,50,"win16-dde-enhmetafile");}
    if(!pict && !gdi){((unlock_fn)u)((HANDLE)*block);return 1;}
    uintptr_t handle=0;uint16_t guest=size>=6?(uint16_t)(in[4]|in[5]<<8):0;
    if(size<6 || size>W16UI_TRANSFER_LIMIT-(sizeof(uintptr_t)-2))ok=0;
    else if(guest) {
        if(pict){ok=picture32(c,guest,t);handle=t->native_pict;}
        else ok=w16ui_handle32(c,W16UI_GDI,guest,&handle);
    }
    HANDLE copy=ok?((alloc_fn)a)(0x2042,size-2+sizeof(handle)):0;uint8_t *out=copy?((lock_fn)l)(copy):0;
    if(out){for(unsigned i=0;i<4;i++)out[i]=in[i];for(unsigned i=0;i<sizeof(handle);i++)out[4+i]=(uint8_t)(handle>>(8*i));
        for(uint32_t i=6;i<size;i++)out[sizeof(handle)+i-2]=in[i];((unlock_fn)u)(copy);}
    ((unlock_fn)u)((HANDLE)*block);
    if(!out){if(copy)w16ui_native_free(c,(uintptr_t)copy);return w16ui_fail(c,13,"win16-dde-graphics");}
    w16ui_native_free(c,*block);*block=(uintptr_t)copy;return 1;
}
static int graphics16(struct w16ui *c,unsigned message,uintptr_t native,uint16_t *guest,struct w16ui_transfer *t) {
    if(message!=0x3e5 && message!=0x3e7)return w16ui_block_to16(c,native,0x2002,guest);
    uintptr_t l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    uint32_t size=w16ui_native_size(c,native);if(!l || !u || size<4 || size>W16UI_TRANSFER_LIMIT)return w16ui_fail(c,13,"win16-dde-data");
    const uint8_t *in=((lock_fn)l)((HANDLE)native);if(!in)return w16ui_fail(c,6,"win16-dde-data");
    unsigned format=in[2]|in[3]<<8;int pict=format==3 || format==0x83,gdi=format==2 || format==9 || format==0x82;
    if(format==14 || format==0x8e){((unlock_fn)u)((HANDLE)native);return w16ui_fail(c,50,"win16-dde-enhmetafile");}
    int ok;uint16_t handle=0;
    if(!pict && !gdi)ok=w16ui_guest_alloc(c,0x2002,in,size,guest);
    else {
        uintptr_t value=0;ok=size>=4+sizeof(value);
        if(ok)for(unsigned i=0;i<sizeof(value);i++)value|=(uintptr_t)in[4+i]<<(8*i);
        if(ok && value) {
            if(pict){ok=picture16(c,value,t);handle=t->guest_pict;}
            else ok=w16ui_handle16(c,W16UI_GDI,value,&handle);
        }
        uint32_t bytes=ok?size-sizeof(value)+2:0;uint8_t *out=ok?c->ops.allocate(c->opaque,bytes):0;
        if(out) {
            for(unsigned i=0;i<4;i++)out[i]=in[i];out[4]=(uint8_t)handle;out[5]=(uint8_t)(handle>>8);
            for(uint32_t i=4+sizeof(value);i<size;i++)out[i-sizeof(value)+2]=in[i];
            ok=w16ui_guest_alloc(c,0x2002,out,bytes,guest);c->ops.release(c->opaque,out);
        } else ok=0;
    }
    ((unlock_fn)u)((HANDLE)native);return ok || w16ui_fail(c,13,"win16-dde-graphics");
}
static int native_receiver(struct w16ui *c,uintptr_t hwnd) {
    /* Win16-created windows include native predefined controls. Their
     * messages must keep identity until the Win16 dequeue/callback. */
    for(unsigned i=0;i<W16UI_HANDLES;i++)if(c->handles[i].used==1 && c->handles[i].win16 && c->handles[i].kind==W16UI_WINDOW && c->handles[i].native==hwnd)return 0;
    uintptr_t t=c->ops.resolve?c->ops.resolve(c->opaque,"user32.dll","GetWindowThreadProcessId"):0;
    uintptr_t p=c->ops.resolve?c->ops.resolve(c->opaque,"kernel32.dll","GetCurrentProcessId"):0;
    if(!hwnd)return 1;
    uint32_t pid=0;if(t)((uint32_t(W32API *)(HWND,uint32_t *))t)((HWND)hwnd,&pid);
    if(p && pid && pid!=((uint32_t(W32API *)(void))p)())return 1;
    uintptr_t get=c->ops.resolve?c->ops.resolve(c->opaque,"user32.dll","GetWindowLongA"):0;
    uintptr_t proc=get?(uintptr_t)(uint32_t)((int32_t(W32API *)(HWND,int))get)((HWND)hwnd,-4):0;
    for(unsigned i=0;proc && i<W16UI_CALLBACKS;i++)if(c->callbacks[i].used==1 && c->callbacks[i].native==proc)return 0;
    return 1;
}
static unsigned guest_flags(struct w16ui *c,uint16_t guest) {
    uint32_t far,bytes;uint16_t word=0;
    if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,guest,&far,&bytes))return 0;
    if(bytes>=2)(void)c->ops.read(c->opaque,far,&word,2);c->ops.global_unlock(c->opaque,guest);
    return (word&0x2000?FLAG_RELEASE:0)|(word&0x8000?FLAG_ACKREQ:0);
}
static unsigned native_flags(struct w16ui *c,uintptr_t native) {
    uintptr_t l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    if(!l || !u || w16ui_native_size(c,native)<2)return 0;
    const uint8_t *p=((lock_fn)l)((HANDLE)native);if(!p)return 0;
    unsigned word=p[0]|p[1]<<8;((unlock_fn)u)((HANDLE)native);
    return (word&0x2000?FLAG_RELEASE:0)|(word&0x8000?FLAG_ACKREQ:0);
}
static int slot_new(struct w16ui *c) {
    for(int i=0;i<W16UI_TRANSFERS;i++)if(!c->transfers[i].live)return i;
    return -1;
}
static void retire(struct w16ui *c,int i,int which) {
    struct w16ui_transfer *t=&c->transfers[i];if(!t->live)return;
    int free_native=(t->origin==ORIGIN_GUEST)==(which==FREE_COPY);
    uintptr_t native=t->native;uint16_t guest=t->guest;t->live=0;
    /* An original can back several independent copies. Remove all cleanup
     * obligations for that original before freeing its recyclable handle. */
    if(which==FREE_ORIGINAL)for(int n=0;n<W16UI_TRANSFERS;n++)if(c->transfers[n].live && c->transfers[n].origin==t->origin) {
        if(free_native && c->transfers[n].native==native){c->transfers[n].native=0;c->transfers[n].native_pict=0;c->transfers[n].native_mf=0;}
        if(!free_native && c->transfers[n].guest==guest){c->transfers[n].guest=0;c->transfers[n].guest_pict=c->transfers[n].guest_mf=0;}
        if(free_native) {
            if(t->native_pict && c->transfers[n].native_pict==t->native_pict)c->transfers[n].native_pict=0;
            if(t->native_mf && c->transfers[n].native_mf==t->native_mf)c->transfers[n].native_mf=0;
        } else {
            if(t->guest_pict && c->transfers[n].guest_pict==t->guest_pict)c->transfers[n].guest_pict=0;
            if(t->guest_mf && c->transfers[n].guest_mf==t->guest_mf)c->transfers[n].guest_mf=0;
        }
    }
    graphic_free(c,t,free_native);
    if(free_native){if(native)w16ui_native_free(c,native);}else if(guest)w16ui_guest_free(c,guest);
}
static int by_guest(struct w16ui *c,uint16_t g){for(int i=0;i<W16UI_TRANSFERS;i++)if(c->transfers[i].live && c->transfers[i].guest==g)return i;return -1;}
static int by_native(struct w16ui *c,uintptr_t n){for(int i=0;i<W16UI_TRANSFERS;i++)if(c->transfers[i].live && c->transfers[i].native==n)return i;return -1;}
/* Recorded at or before serial `bound` (modulo 2^32). */
static int recorded_by(const struct w16ui_transfer *t,uint32_t bound){return (int32_t)(bound-t->serial)>=0;}
static int by_native_bound(struct w16ui *c,uintptr_t n,uint32_t bound){
    for(int i=0;i<W16UI_TRANSFERS;i++)if(c->transfers[i].live && c->transfers[i].native==n && recorded_by(&c->transfers[i],bound))return i;
    return -1;
}
static int record(struct w16ui *c,unsigned origin,unsigned message,uint16_t guest,uintptr_t native,uintptr_t sender,uintptr_t receiver,uint16_t item,unsigned flags,struct w16ui_transfer *resources) {
    int i=slot_new(c);
    if(i<0){graphic_free(c,resources,origin==ORIGIN_GUEST);if(origin==ORIGIN_GUEST)w16ui_native_free(c,native);else w16ui_guest_free(c,guest);return w16ui_fail(c,8,"win16-transfer-ledger");}
    c->transfers[i]=*resources;
    struct w16ui_transfer *t=&c->transfers[i];t->native=native;t->sender=sender;t->receiver=receiver;t->guest=guest;t->item=item;
    t->message=(uint16_t)message;t->live=1;t->origin=(uint8_t)origin;t->flags=(uint8_t)flags;t->remote=(uint8_t)native_receiver(c,receiver);
    t->serial=++c->dde_serial;
    return i+1;
}
/* Only a message crossing back to its original world keeps identity.
 * Independent sends of one source block require independent copies. */
static int to32(struct w16ui *c,unsigned message,uint16_t guest,uintptr_t sender,uintptr_t receiver,uint16_t item,uintptr_t *native) {
    for(int i=0;i<W16UI_TRANSFERS;i++) {
        struct w16ui_transfer *t=&c->transfers[i];
        if(t->live && t->origin==ORIGIN_NATIVE && t->guest==guest && t->native && t->message==message && t->sender==sender && t->receiver==receiver && t->item==item){*native=t->native;return 1;}
    }
    uintptr_t n;if(message==0x233){if(!w16ui_drop_to32(c,guest,&n))return 0;}
    else if(!w16ui_block_to32(c,guest,0x2042,&n))return 0;
    struct w16ui_transfer resources={0};
    if(!graphics32(c,message,&n,&resources)){graphic_free(c,&resources,1);w16ui_native_free(c,n);return 0;}
    unsigned flags=message==0x3e5 || message==0x3e7?guest_flags(c,guest):message==0x3e2?FLAG_ACKREQ:0;
    int index=record(c,ORIGIN_GUEST,message,guest,n,sender,receiver,item,flags,&resources);if(!index)return 0;
    c->dde_fresh=index;*native=n;return 1;
}
static int to16(struct w16ui *c,unsigned message,uintptr_t native,uintptr_t sender,uintptr_t receiver,uint16_t item,uint16_t *guest) {
    for(int i=0;i<W16UI_TRANSFERS;i++) {
        struct w16ui_transfer *t=&c->transfers[i];
        if(t->live && t->origin==ORIGIN_GUEST && t->native==native && t->guest && t->message==message && t->sender==sender && t->receiver==receiver && t->item==item){*guest=t->guest;return 1;}
    }
    struct w16ui_transfer resources={0};uint16_t g;
    if(message==0x233){if(!w16ui_drop_to16(c,native,&g))return 0;}
    else if(!graphics16(c,message,native,&g,&resources)){graphic_free(c,&resources,0);return 0;}
    unsigned flags=message==0x3e5 || message==0x3e7?native_flags(c,native):message==0x3e2?FLAG_ACKREQ:0;
    if(!record(c,ORIGIN_NATIVE,message,g,native,sender,receiver,item,flags,&resources))return 0;
    *guest=g;return 1;
}
static int atom(struct w16ui *c,uintptr_t value) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,"kernel32.dll","GlobalGetAtomNameA"):0;
    char buffer[256];return f && value && value<=65535 && ((unsigned(W32API *)(uint16_t,char *,int))f)((uint16_t)value,buffer,sizeof buffer)>0;
}
static int guest_handle(struct w16ui *c,uint16_t value) {
    uint32_t far,bytes;if(!value || !c->ops.global_lock || !c->ops.global_lock(c->opaque,value,&far,&bytes))return 0;
    c->ops.global_unlock(c->opaque,value);return bytes!=0;
}
/* The ACK of a DATA, POKE or ADVISE closes the matching transfer. */
static int ack_match(struct w16ui *c,unsigned origin,uintptr_t sender,uintptr_t receiver,uint16_t item,uint32_t bound) {
    for(int i=0;i<W16UI_TRANSFERS;i++) {
        const struct w16ui_transfer *t=&c->transfers[i];
        if(t->live && recorded_by(t,bound) && t->origin==origin && t->sender==sender && t->receiver==receiver && t->item==item &&
           (t->message==0x3e2 || t->message==0x3e5 || t->message==0x3e7))return i;
    }
    return -1;
}
static void ack_close(struct w16ui *c,int i,unsigned status) {
    const struct w16ui_transfer *t=&c->transfers[i];
    int owned=(status&0x8000) && (t->message==0x3e2 || (t->flags&FLAG_RELEASE));
    retire(c,i,owned?FREE_ORIGINAL:FREE_COPY);
}
int w16ui_dde32(struct w16ui *c,const struct w16ui_message *m,struct w16ui_call *out,int post) {
    uintptr_t sender;c->dde_fresh=0;c->dde_ack=0;
    if(m->message==0x233) {
        uintptr_t n;if(!m->wparam)return w16ui_fail(c,6,"win16-drop-handle");
        if(!to32(c,0x233,m->wparam,0,(uintptr_t)out->hwnd,0,&n))return 0;
        out->wparam=n;out->lparam=0;return 1;
    }
    if(!w16ui_handle32(c,W16UI_WINDOW,m->wparam,&sender))return 0;
    out->wparam=sender;out->lparam=(LPARAM)m->lparam;
    unsigned msg=m->message;uint16_t lo=(uint16_t)m->lparam,hi=(uint16_t)(m->lparam>>16);
    if(msg==0x3e0 || msg==0x3e1 || msg==0x3e3 || msg==0x3e6)return 1;
    uintptr_t pack=function(c,"user32.dll","PackDDElParam");if(!pack)return 0;
    typedef intptr_t(W32API *pack_fn)(unsigned,uintptr_t,uintptr_t);
    if(msg==0x3e8) {
        uintptr_t n;if(!hi)return w16ui_fail(c,6,"win16-dde-execute-block");
        if(!to32(c,0x3e8,hi,sender,(uintptr_t)out->hwnd,0,&n))return 0;
        out->lparam=(LPARAM)n;return 1;
    }
    if(msg==0x3e2 || msg==0x3e5 || msg==0x3e7) {
        uintptr_t n=0;if(lo && !to32(c,msg,lo,sender,(uintptr_t)out->hwnd,hi,&n))return 0;
        out->lparam=((pack_fn)pack)(msg,n,hi);if(!out->lparam){w16ui_dde_posted(c,out,0);return w16ui_fail(c,8,"win16-dde-pack");}
        return 1;
    }
    if(msg!=0x3e4)return w16ui_fail(c,50,"win16-dde-message");
    /* A sent ACK answers WM_DDE_INITIATE with two atoms, unpacked; a
     * posted one (also when its receiver dispatches it) is packed. */
    if(!post && !c->dde_dispatch)return 1;
    uintptr_t value=hi;
    int i=hi?by_guest(c,hi):-1;
    if(i>=0 && c->transfers[i].message==0x3e8) {
        value=c->transfers[i].native;
        if(c->transfers[i].origin==ORIGIN_NATIVE)c->dde_ack=i+1;   /* server's ACK: copy freed once posted */
    } else if((i=ack_match(c,ORIGIN_NATIVE,(uintptr_t)out->hwnd,sender,hi,c->dde_serial))>=0) {
        c->dde_ack=i+1;c->dde_ack_status=lo;
    } else if(hi && !atom(c,hi) && guest_handle(c,hi)) {
        /* Wine: a value that is a handle and not an atom is a command block. */
        if(!to32(c,0x3e8,hi,sender,(uintptr_t)out->hwnd,0,&value))return 0;
    }
    out->lparam=((pack_fn)pack)(0x3e4,lo,value);if(!out->lparam){w16ui_dde_posted(c,out,0);return w16ui_fail(c,8,"win16-dde-pack");}
    return 1;
}
/* After PostMessage of a converted DDE message: success applies the ACK
 * rule and the no-ACK DATA rule; failure frees what the post created. */
void w16ui_dde_posted(struct w16ui *c,const struct w16ui_call *a,int ok) {
    if(a->message!=0x233 && (a->message<0x3e0 || a->message>0x3e8))return;
    int fresh=c->dde_fresh,ack=c->dde_ack;c->dde_fresh=c->dde_ack=0;
    if(!ok) {
        if(a->message!=0x233 && a->message!=0x3e8 && a->message!=0x3e0 && a->message!=0x3e1 && a->message!=0x3e3 && a->message!=0x3e6) {
            uintptr_t f=function(c,"user32.dll","FreeDDElParam");
            if(f)((int(W32API *)(unsigned,intptr_t))f)(a->message,a->lparam);
        }
        if(fresh)retire(c,fresh-1,FREE_COPY);
        return;
    }
    if(ack) {
        struct w16ui_transfer *t=&c->transfers[ack-1];
        if(t->message==0x3e8)retire(c,ack-1,FREE_COPY);else ack_close(c,ack-1,c->dde_ack_status);
    }
    if(fresh && a->message==0x3e5) {
        struct w16ui_transfer *t=&c->transfers[fresh-1];
        if(t->live && t->remote && !(t->flags&FLAG_ACKREQ) && (t->flags&FLAG_RELEASE))retire(c,fresh-1,FREE_ORIGINAL);
    }
    if(fresh && a->message==0x233 && c->transfers[fresh-1].remote)retire(c,fresh-1,FREE_ORIGINAL);
}
int w16ui_dde16(struct w16ui *c,const struct w16ui_call *a,struct w16ui_message *m) {
    if(!w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)a->hwnd,&m->hwnd))return 0;
    m->message=(uint16_t)a->message;
    if(a->message==0x233) {
        uint16_t g;if(!to16(c,0x233,a->wparam,0,(uintptr_t)a->hwnd,0,&g))return 0;
        m->wparam=g;m->lparam=0;return 1;
    }
    if(!w16ui_handle16(c,W16UI_WINDOW,a->wparam,&m->wparam))return 0;
    m->lparam=(uint32_t)a->lparam;
    unsigned msg=(unsigned)a->message;
    /* Two words; a 64-bit host model sign-extends the 32-bit lParam. */
    if(msg==0x3e0 || msg==0x3e1 || msg==0x3e3 || msg==0x3e6)return 1;
    if(msg==0x3e8) {
        uint16_t g;if(!a->lparam)return w16ui_fail(c,6,"win16-dde-execute-block");
        if(!to16(c,0x3e8,(uintptr_t)a->lparam,a->wparam,(uintptr_t)a->hwnd,0,&g))return 0;
        m->lparam=(uint32_t)g<<16;return 1;
    }
    uintptr_t lo=0,hi=0,f=function(c,"user32.dll","UnpackDDElParam");if(!f)return 0;
    typedef int(W32API *fn)(unsigned,intptr_t,uintptr_t *,uintptr_t *);
    if(!((fn)f)(msg,a->lparam,&lo,&hi))return w16ui_fail(c,87,"win16-dde-unpack");
    if(msg==0x3e2 || msg==0x3e5 || msg==0x3e7) {
        uint16_t g=0;if(lo && !to16(c,msg,lo,a->wparam,(uintptr_t)a->hwnd,(uint16_t)hi,&g))return 0;
        m->lparam=g|(uint32_t)(hi&65535)<<16;return 1;
    }
    if(msg!=0x3e4)return w16ui_fail(c,50,"win16-dde-message");
    int i=hi?by_native(c,hi):-1;
    if(i>=0 && c->transfers[i].message==0x3e8){m->lparam=(lo&65535)|((uint32_t)c->transfers[i].guest<<16);return 1;}
    /* Native handles are flat addresses above 64 KiB; atoms are words. */
    if(hi>65535 && w16ui_native_size(c,hi)) {
        uint16_t g;if(!to16(c,0x3e8,hi,a->wparam,(uintptr_t)a->hwnd,0,&g))return 0;
        m->lparam=(lo&65535)|((uint32_t)g<<16);return 1;
    }
    m->lparam=(lo&65535)|((uint32_t)(hi&65535)<<16);return 1;
}
/* A 16-bit window consumed a native DDE message (GetMessage removal or the
 * return of its window procedure): the receiver-side rules, for the
 * transfers recorded by `bound` (the message's conversion). */
static void consumed(struct w16ui *c,const struct w16ui_call *a,uint32_t bound) {
    unsigned msg=(unsigned)a->message;
    if(msg==0x233) {
        int i=by_native_bound(c,a->wparam,bound);if(i<0)return;
        retire(c,i,c->transfers[i].origin==ORIGIN_GUEST?FREE_COPY:FREE_ORIGINAL);return;
    }
    if(msg==0x3e1) {
        for(int i=0;i<W16UI_TRANSFERS;i++) {
            const struct w16ui_transfer *t=&c->transfers[i];
            if(t->live && recorded_by(t,bound) && t->origin==ORIGIN_NATIVE && t->sender==a->wparam && t->receiver==(uintptr_t)a->hwnd)retire(c,i,FREE_COPY);
        }
        return;
    }
    /* An EXECUTE entry lives until its ACK carries the block back. */
    if(msg==0x3e8)return;
    if(msg!=0x3e2 && msg!=0x3e4 && msg!=0x3e5 && msg!=0x3e7)return;
    uintptr_t lo=0,hi=0,f=function(c,"user32.dll","UnpackDDElParam");
    if(!f || !((int(W32API *)(unsigned,intptr_t,uintptr_t *,uintptr_t *))f)(msg,a->lparam,&lo,&hi))return;
    if(msg==0x3e4) {
        int i=hi?by_native_bound(c,hi,bound):-1;
        if(i>=0 && c->transfers[i].message==0x3e8){if(c->transfers[i].origin==ORIGIN_GUEST)retire(c,i,FREE_COPY);return;}
        if((i=ack_match(c,ORIGIN_GUEST,(uintptr_t)a->hwnd,a->wparam,(uint16_t)hi,bound))>=0)ack_close(c,i,(unsigned)lo);
        return;
    }
    int i=lo?by_native_bound(c,lo,bound):-1;if(i<0)return;
    struct w16ui_transfer *t=&c->transfers[i];
    if(t->origin==ORIGIN_GUEST)retire(c,i,FREE_COPY);
    else if(msg==0x3e5 && !(t->flags&FLAG_ACKREQ) && (t->flags&FLAG_RELEASE))retire(c,i,FREE_ORIGINAL);
}
static void free_param(struct w16ui *c,const struct w16ui_call *a) {
    unsigned msg=(unsigned)a->message;
    if(msg!=0x3e2 && msg!=0x3e4 && msg!=0x3e5 && msg!=0x3e7)return;
    uintptr_t f=function(c,"user32.dll","FreeDDElParam");
    if(f)((int(W32API *)(unsigned,intptr_t))f)(msg,a->lparam);
}
void w16ui_dde_finish(struct w16ui *c,const struct w16ui_call *a,uint32_t bound) {
    if(a->message!=0x233 && (a->message<0x3e0 || a->message>0x3e8))return;
    consumed(c,a,bound);free_param(c,a);
}
/* GetMessage converts and removes with no guest code between: every transfer counts. */
void w16ui_dde_dequeue(struct w16ui *c,const struct w16ui_call *a) {
    if(a->message!=0x233 && (a->message<0x3e0 || a->message>0x3e8))return;
    consumed(c,a,c->dde_serial);free_param(c,a);
}
/* KERNEL.GlobalFree of a 16-bit original: its native copy goes with it. */
void w16ui_dde_guest_freed(struct w16ui *c,uint16_t guest) {
    for(int i=0;i<W16UI_TRANSFERS;i++)if(c->transfers[i].live && c->transfers[i].guest==guest) {
        if(c->transfers[i].origin==ORIGIN_GUEST)retire(c,i,FREE_COPY);
        else c->transfers[i].guest=0; /* keep the original's pending ACK obligation */
    }
    for(int i=0;i<W16UI_TRANSFERS;i++)if(c->transfers[i].live) {
        if(c->transfers[i].guest_pict==guest)c->transfers[i].guest_pict=0;
        if(c->transfers[i].guest_mf==guest)c->transfers[i].guest_mf=0;
    }
    for(unsigned i=0;i<sizeof(c->clipboard)/sizeof(c->clipboard[0]);i++)
        if(c->clipboard[i].live && c->clipboard[i].guest==guest)c->clipboard[i].live=0;
}
void w16ui_dde_shutdown(struct w16ui *c) {
    for(unsigned i=0;i<sizeof(c->clipboard)/sizeof(c->clipboard[0]);i++)c->clipboard[i].live=0;
    for(int i=0;i<W16UI_TRANSFERS;i++)if(c->transfers[i].live) {
        c->transfers[i].live=0;
        if(c->transfers[i].origin==ORIGIN_GUEST){graphic_free(c,&c->transfers[i],1);w16ui_native_free(c,c->transfers[i].native);}
    }
}
/* DROPFILES (Win32: DWORD pFiles, POINT pt, BOOL fNC, BOOL fWide) <->
 * DROPFILESTRUCT16 (WORD wSize, POINT16 ptMousePos, BOOL16 fInNonClientArea),
 * each followed by a double-NUL-terminated file list. */
int w16ui_drop_to16(struct w16ui *c,uintptr_t native,uint16_t *guest) {
    uintptr_t l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    uint32_t bytes=w16ui_native_size(c,native);if(!l || !u)return 0;
    if(bytes<20 || bytes>W16UI_TRANSFER_LIMIT)return w16ui_fail(c,6,"win16-drop-native-block");
    const uint8_t *p=((lock_fn)l)((HANDLE)native);if(!p)return w16ui_fail(c,6,"win16-drop-native-block");
    uint32_t files=p[0]|p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24,wide=p[16]|p[17]<<8;
    int32_t x=(int32_t)(p[4]|p[5]<<8|(uint32_t)p[6]<<16|(uint32_t)p[7]<<24),y=(int32_t)(p[8]|p[9]<<8|(uint32_t)p[10]<<16|(uint32_t)p[11]<<24);
    uint8_t *out=c->ops.allocate?c->ops.allocate(c->opaque,bytes+8):0;int ok=0;uint32_t n=8;
    if(out && files>=20 && files<bytes) {
        out[0]=8;out[1]=0;out[2]=(uint8_t)x;out[3]=(uint8_t)(x>>8);out[4]=(uint8_t)y;out[5]=(uint8_t)(y>>8);out[6]=p[12]?1:0;out[7]=0;
        uint32_t at=files,step=wide?2:1,run=0;
        while(at+step<=bytes && n<bytes+7) {
            unsigned ch=wide?(unsigned)(p[at]|p[at+1]<<8):p[at];at+=step;
            if(wide) {
                if(ch>=0xd800 && ch<=0xdbff && at+2<=bytes && (p[at+1]&0xfc)==0xdc)at+=2;
                ch=w16ui_ansi((uint16_t)ch);
            }
            out[n++]=(uint8_t)ch;
            if(!ch){if(!run){ok=1;break;}run=0;}else run++;
        }
    }
    ((unlock_fn)u)((HANDLE)native);
    if(!ok){if(out)c->ops.release(c->opaque,out);return w16ui_fail(c,87,"win16-drop-native-list");}
    ok=w16ui_guest_alloc(c,0x2042,out,n,guest);c->ops.release(c->opaque,out);return ok;
}
int w16ui_drop_to32(struct w16ui *c,uint16_t guest,uintptr_t *native) {
    if(!c->ops.global_lock || !c->ops.global_unlock)return w16ui_fail(c,50,"win16-global-lock-unbound");
    uint32_t far,bytes;if(!c->ops.global_lock(c->opaque,guest,&far,&bytes))return w16ui_fail(c,6,"win16-drop-guest-block");
    uint8_t *in=bytes>=8 && bytes<=W16UI_TRANSFER_LIMIT && c->ops.allocate?c->ops.allocate(c->opaque,bytes):0;
    int ok=in && w16ui_read_huge(c,far,in,bytes);c->ops.global_unlock(c->opaque,guest);
    uint32_t start=ok?(uint32_t)(in[0]|in[1]<<8):0,end=start;
    if(ok && (start<8 || start>=bytes))ok=0;
    for(uint32_t run=0;ok;end++) {
        if(end>=bytes){ok=0;break;}
        if(!in[end]){if(!run){end++;break;}run=0;}else run++;
    }
    uintptr_t a=function(c,"kernel32.dll","GlobalAlloc"),l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    HANDLE h=0;
    if(ok && a && l && u && (h=((alloc_fn)a)(0x2042,20+end-start))) {
        uint8_t *p=((lock_fn)l)(h);
        if(p) {
            int32_t x=(int16_t)(in[2]|in[3]<<8),y=(int16_t)(in[4]|in[5]<<8);
            p[0]=20;p[4]=(uint8_t)x;p[5]=(uint8_t)(x>>8);p[6]=(uint8_t)(x>>16);p[7]=(uint8_t)(x>>24);
            p[8]=(uint8_t)y;p[9]=(uint8_t)(y>>8);p[10]=(uint8_t)(y>>16);p[11]=(uint8_t)(y>>24);p[12]=(in[6]|in[7])?1:0;
            for(uint32_t i=start;i<end;i++)p[20+i-start]=in[i];
            ((unlock_fn)u)(h);
        } else {w16ui_native_free(c,(uintptr_t)h);h=0;}
    }
    if(in)c->ops.release(c->opaque,in);
    if(!h)return w16ui_fail(c,87,"win16-drop-guest-list");
    *native=(uintptr_t)h;return 1;
}
