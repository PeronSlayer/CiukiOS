/* 16-bit clipboard, SHELL drag-drop and GDI metafile adapters.
 *
 * Clipboard: Wine 10.0 dlls/user.exe16/user.c (SetClipboardData16,
 * GetClipboardData16), with the Microsoft standard-format correction:
 * CF_BITMAP, CF_DSPBITMAP and CF_PALETTE use the GDI handle map;
 * CF_GDIOBJFIRST..LAST are global blocks, CF_PRIVATEFIRST..LAST pass the value;
 * CF_METAFILEPICT converts METAFILEPICT16 (8 bytes) and its metafile bits;
 * every other format copies the global block. After SetClipboardData the
 * clipboard owns the block (Microsoft SetClipboardData remarks): the 16-bit
 * block stays in a ledger, returned again by GetClipboardData while the
 * native data is the same, and freed when replaced or emptied.
 * Drag-drop: DROPFILESTRUCT16 as Wine 10.0 dlls/shell.dll16/shell.c;
 * DragQueryPoint returns nonzero for a drop in the client area (Windows 3.1
 * SDK; Wine returns fInNonClientArea).
 * Metafiles: a 16-bit HMETAFILE is a global block holding the metafile
 * (Wine 10.0 dlls/gdi.exe16/metafile.c): native metafile objects exist
 * only for the duration of one call.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
static uintptr_t native(struct w16ui *c,const char *module,const char *name) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,module,name):0;
    if(!f)w16ui_fail(c,127,"win16-transfer-native-export");return f;
}
#define CALL(module,name,result,parameters) uintptr_t name##_address=native(c,module,#name);if(!name##_address)return 0; \
    typedef result (W32API *name##_fn) parameters;name##_fn name=(name##_fn)name##_address
typedef void *(W32API *lock_fn)(HANDLE);typedef int(W32API *unlock_fn)(HANDLE);
int w16ui_transfer_owned(const struct w16ui_export *e) {
    if(e->module[0]=='U')return e->ordinal==139 || e->ordinal==141 || e->ordinal==142 || e->ordinal==146 || e->ordinal==402;
    if(e->module[0]=='S' && e->module[1]=='H')return e->ordinal>=11 && e->ordinal<=13;
    if(e->module[0]=='G')switch(e->ordinal){case 123:case 124:case 126:case 127:case 151:case 159:case 160:case 175:case 176:case 196:case 410:return 1;}
    return 0;
}
/* The bytes of a 16-bit metafile block, checked against its header. */
static uint8_t *metafile_bits(struct w16ui *c,uint16_t hmf,uint32_t *size) {
    uint32_t far,bytes;*size=0;
    if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,hmf,&far,&bytes)){w16ui_fail(c,6,"win16-metafile-handle");return 0;}
    uint8_t header[18],*data=0;
    if(bytes>=18 && bytes<=W16UI_TRANSFER_LIMIT && w16ui_read(c,far,header,18)) {
        uint32_t words=header[6]|header[7]<<8|(uint32_t)header[8]<<16|(uint32_t)header[9]<<24;
        if(words>=9 && words<=bytes/2 && (data=c->ops.allocate(c->opaque,words*2))) {
            if(w16ui_read_huge(c,far,data,words*2))*size=words*2;
            else {c->ops.release(c->opaque,data);data=0;}
        }
    }
    c->ops.global_unlock(c->opaque,hmf);
    if(!data)w16ui_fail(c,13,"win16-metafile-bits");
    return data;
}
static int metafile32(struct w16ui *c,uint16_t hmf,uint32_t *out) {
    uint32_t size;uint8_t *bits=metafile_bits(c,hmf,&size);if(!bits)return 0;
    uintptr_t f=native(c,"gdi32.dll","SetMetaFileBitsEx");
    *out=f?((uint32_t(W32API *)(uint32_t,const uint8_t *))f)(size,bits):0;
    c->ops.release(c->opaque,bits);
    return *out || w16ui_fail(c,13,"win16-metafile-native");
}
/* A native metafile becomes a 16-bit block; the native one is deleted. */
static int metafile16(struct w16ui *c,uint32_t hmf,int keep,uint16_t *out) {
    *out=0;if(!hmf)return 1;
    uintptr_t g=native(c,"gdi32.dll","GetMetaFileBitsEx"),d=native(c,"gdi32.dll","DeleteMetaFile");if(!g || !d)return 0;
    typedef uint32_t(W32API *bits_fn)(uint32_t,uint32_t,void *);
    uint32_t size=((bits_fn)g)(hmf,0,0);uint8_t *data=size && size<=W16UI_TRANSFER_LIMIT?c->ops.allocate(c->opaque,size):0;
    int ok=data && ((bits_fn)g)(hmf,size,data)==size && w16ui_guest_alloc(c,0x2002,data,size,out);
    if(data)c->ops.release(c->opaque,data);
    if(!keep)((int(W32API *)(uint32_t))d)(hmf);
    return ok || w16ui_fail(c,8,"win16-metafile-guest");
}
static void clip_forget(struct w16ui *c,unsigned i) {
    if(!c->clipboard[i].live)return;
    c->clipboard[i].live=0;
    uint16_t g=c->clipboard[i].guest;
    if(c->clipboard[i].format==3 || c->clipboard[i].format==0x83) {
        uint32_t far,bytes;uint16_t inner=0;
        if(c->ops.global_lock && c->ops.global_lock(c->opaque,g,&far,&bytes)) {
            if(bytes>=8)(void)c->ops.read(c->opaque,far+6,&inner,2);c->ops.global_unlock(c->opaque,g);
        }
        w16ui_guest_free(c,inner);
    }
    w16ui_guest_free(c,g);
}
static int clip_sync(struct w16ui *c,int changed_here) {
    uintptr_t f=native(c,"user32.dll","GetClipboardSequenceNumber");if(!f)return 0;
    uint32_t sequence=((uint32_t(W32API *)(void))f)();
    if(!changed_here && c->clipboard_sequence_valid && c->clipboard_sequence!=sequence)
        for(unsigned i=0;i<sizeof(c->clipboard)/sizeof(c->clipboard[0]);i++)clip_forget(c,i);
    c->clipboard_sequence=sequence;c->clipboard_sequence_valid=1;return 1;
}
static int clip_slot(struct w16ui *c,unsigned format,uint16_t guest,uintptr_t data) {
    unsigned n=sizeof(c->clipboard)/sizeof(c->clipboard[0]),free_slot=n;
    for(unsigned i=0;i<n;i++) {
        if(c->clipboard[i].live && c->clipboard[i].format==format && c->clipboard[i].guest!=guest)clip_forget(c,i);
        if(c->clipboard[i].live && c->clipboard[i].format==format)c->clipboard[i].live=0;
        if(!c->clipboard[i].live && free_slot==n)free_slot=i;
    }
    if(free_slot==n)return w16ui_fail(c,8,"win16-clipboard-ledger");
    c->clipboard[free_slot].live=1;c->clipboard[free_slot].format=(uint16_t)format;
    c->clipboard[free_slot].guest=guest;c->clipboard[free_slot].native=data;return 1;
}
static int clip_available(struct w16ui *c,unsigned format) {
    for(unsigned i=0;i<sizeof(c->clipboard)/sizeof(c->clipboard[0]);i++)
        if(!c->clipboard[i].live || c->clipboard[i].format==format)return 1;
    return w16ui_fail(c,8,"win16-clipboard-ledger");
}
static int clip_system_owned(struct w16ui *c,unsigned format,uint16_t guest) {
    uint32_t a[2]={guest,0},out;
    if(!c->ops.kernel || !c->ops.kernel(c->opaque,403,a,&out) || !out)return w16ui_fail(c,6,"win16-clipboard-owner");
    if(format==3 || format==0x83) {
        uint32_t far,bytes;uint16_t inner=0;
        if(!c->ops.global_lock(c->opaque,guest,&far,&bytes))return 0;
        int ok=bytes>=8 && w16ui_read(c,far+6,&inner,2);c->ops.global_unlock(c->opaque,guest);
        if(!ok)return 0;a[0]=inner;
        if(!c->ops.kernel(c->opaque,403,a,&out) || !out)return w16ui_fail(c,6,"win16-clipboard-owner");
    }
    return 1;
}
static int gdi_format(unsigned f){return f==2 || f==9 || f==0x82;}
static int private_format(unsigned f){return f>=0x200 && f<=0x2ff;}
static int pict_format(unsigned f){return f==3 || f==0x83;}
static int set_clipboard(struct w16ui *c,unsigned format,uint16_t data,uintptr_t *out) {
    CALL("user32.dll",SetClipboardData,HANDLE,(unsigned,HANDLE));
    if(!clip_sync(c,0))return 0;
    uintptr_t value=0;int owned=0;*out=0;
    if(format==14 || format==0x8e)return w16ui_fail(c,50,"win16-clipboard-enhmetafile");
    if(data && !private_format(format) && !gdi_format(format) && !clip_available(c,format))return 0;
    if(!data || private_format(format))value=data;
    else if(gdi_format(format)){if(!w16ui_handle32(c,W16UI_GDI,data,&value))return 0;}
    else if(pict_format(format)) {
        uint32_t far,bytes;uint8_t pict[8];
        if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,data,&far,&bytes))return w16ui_fail(c,6,"win16-clipboard-handle");
        int ok=bytes>=8 && w16ui_read(c,far,pict,8);c->ops.global_unlock(c->opaque,data);
        if(!ok)return w16ui_fail(c,13,"win16-metafilepict");
        uint32_t hmf;if(!metafile32(c,(uint16_t)(pict[6]|pict[7]<<8),&hmf))return 0;
        CALL("kernel32.dll",GlobalAlloc,HANDLE,(unsigned,uint32_t));
        uintptr_t block=(uintptr_t)GlobalAlloc(0x2042,16);uint8_t *p=block?((lock_fn)native(c,"kernel32.dll","GlobalLock"))((HANDLE)block):0;
        if(!p){if(block)w16ui_native_free(c,block);((int(W32API *)(uint32_t))native(c,"gdi32.dll","DeleteMetaFile"))(hmf);return w16ui_fail(c,8,"win16-metafilepict");}
        for(unsigned i=0;i<3;i++){int32_t v=(int16_t)(pict[i*2]|pict[i*2+1]<<8);for(unsigned b=0;b<4;b++)p[i*4+b]=(uint8_t)(v>>(8*b));}
        for(unsigned b=0;b<4;b++)p[12+b]=(uint8_t)(hmf>>(8*b));
        ((unlock_fn)native(c,"kernel32.dll","GlobalUnlock"))((HANDLE)block);value=block;owned=1;
    } else {if(!w16ui_block_to32(c,data,0x2002,&value))return 0;owned=1;}
    uintptr_t stored=(uintptr_t)SetClipboardData(format,(HANDLE)value);
    if(!stored) {
        if(owned && pict_format(format)) {
            const uint8_t *p=((lock_fn)native(c,"kernel32.dll","GlobalLock"))((HANDLE)value);
            if(p){uint32_t hmf=p[12]|p[13]<<8|(uint32_t)p[14]<<16|(uint32_t)p[15]<<24;((unlock_fn)native(c,"kernel32.dll","GlobalUnlock"))((HANDLE)value);
                ((int(W32API *)(uint32_t))native(c,"gdi32.dll","DeleteMetaFile"))(hmf);}
        }
        if(owned)w16ui_native_free(c,value);
        return 1;
    }
    if(!clip_sync(c,1))return 0;
    if(owned && (!clip_system_owned(c,format,data) || !clip_slot(c,format,data,stored)))return 0;
    *out=data;return 1;
}
static int get_clipboard(struct w16ui *c,unsigned format,uintptr_t *out) {
    CALL("user32.dll",GetClipboardData,HANDLE,(unsigned));
    if(!clip_sync(c,0))return 0;
    uintptr_t value=(uintptr_t)GetClipboardData(format);*out=0;
    if(!value)return 1;
    if(format==14 || format==0x8e)return w16ui_fail(c,50,"win16-clipboard-enhmetafile");
    if(private_format(format)){*out=(uint16_t)value;return 1;}
    if(gdi_format(format)){uint16_t h;if(!w16ui_handle16(c,W16UI_GDI,value,&h))return 0;*out=h;return 1;}
    for(unsigned i=0;i<sizeof(c->clipboard)/sizeof(c->clipboard[0]);i++)
        if(c->clipboard[i].live && c->clipboard[i].format==format && c->clipboard[i].native==value) {
            uint32_t far,bytes;
            if(c->ops.global_lock(c->opaque,c->clipboard[i].guest,&far,&bytes)){c->ops.global_unlock(c->opaque,c->clipboard[i].guest);*out=c->clipboard[i].guest;return 1;}
            c->clipboard[i].live=0;   /* freed with its task: copy again */
        }
    if(!clip_available(c,format))return 0;
    uint16_t guest=0;
    if(pict_format(format)) {
        const uint8_t *p=((lock_fn)native(c,"kernel32.dll","GlobalLock"))((HANDLE)value);
        if(!p || w16ui_native_size(c,value)<16){if(p)((unlock_fn)native(c,"kernel32.dll","GlobalUnlock"))((HANDLE)value);return w16ui_fail(c,13,"win16-metafilepict");}
        uint8_t pict[8];uint32_t hmf=p[12]|p[13]<<8|(uint32_t)p[14]<<16|(uint32_t)p[15]<<24;
        for(unsigned i=0;i<3;i++){pict[i*2]=p[i*4];pict[i*2+1]=p[i*4+1];}
        ((unlock_fn)native(c,"kernel32.dll","GlobalUnlock"))((HANDLE)value);
        uint16_t bits;if(!metafile16(c,hmf,1,&bits))return 0;
        pict[6]=(uint8_t)bits;pict[7]=(uint8_t)(bits>>8);
        if(!w16ui_guest_alloc(c,0x2002,pict,8,&guest)){w16ui_guest_free(c,bits);return 0;}
    } else if(!w16ui_block_to16(c,value,0x2002,&guest))return 0;
    if(!clip_system_owned(c,format,guest) || !clip_slot(c,format,guest,value)){w16ui_guest_free(c,guest);return 0;}
    *out=guest;return 1;
}
static int drop_file(struct w16ui *c,const uint32_t *a,uintptr_t *out) {
    uint32_t far,bytes;*out=0;
    if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,(uint16_t)a[0],&far,&bytes))return w16ui_fail(c,6,"win16-drop-handle");
    uint8_t *list=bytes>=8 && bytes<=W16UI_TRANSFER_LIMIT?c->ops.allocate(c->opaque,bytes):0;
    int ok=list && w16ui_read_huge(c,far,list,bytes);c->ops.global_unlock(c->opaque,(uint16_t)a[0]);
    if(!ok){if(list)c->ops.release(c->opaque,list);return w16ui_fail(c,13,"win16-drop-block");}
    uint32_t at=list[0]|list[1]<<8,count=0,want=(uint16_t)a[1],found=0,length=0;
    while(at<bytes && list[at]) {
        uint32_t n=0;while(at+n<bytes && list[at+n])n++;
        if(at+n>=bytes)break;
        if(count==want){found=at;length=n;}
        count++;at+=n+1;
    }
    if(want==0xffff)*out=count;
    else if(want<count) {
        if(!a[2])*out=length;
        else if((uint16_t)a[3]>0) {
            uint32_t n=length<(uint32_t)(uint16_t)a[3]-1?length:(uint32_t)(uint16_t)a[3]-1;
            const char zero=0;
            ok=w16ui_write(c,a[2],list+found,n) && w16ui_write(c,a[2]+n,&zero,1);*out=n;
        }
    }
    c->ops.release(c->opaque,list);return ok;
}
/* GDI.176 PlayMetaFileRecord, Wine 10.0 gdi.exe16/metafile.c: the 16-bit
 * handle table maps to a native one around the native call and back. */
static int play_record(struct w16ui *c,const uint32_t *a) {
    uintptr_t dc;if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
    unsigned n=(uint16_t)a[3];uint16_t words[256];uint32_t table[256],size=0;
    if(n>256)return w16ui_fail(c,87,"win16-metafile-handle-table");
    if((n && !w16ui_read(c,a[1],words,n*2)) || !w16ui_read(c,a[2],&size,4))return 0;
    if(size<3 || size>32768)return w16ui_fail(c,13,"win16-metafile-record");
    uint8_t *record=c->ops.allocate(c->opaque,size*2);if(!record)return w16ui_fail(c,8,"win16-metafile-record");
    int ok=w16ui_read_huge(c,a[2],record,size*2);
    for(unsigned i=0;ok && i<n;i++){uintptr_t h=0;if(words[i] && !w16ui_handle32(c,W16UI_GDI,words[i],&h)){h=0;c->error=0;c->reason=0;}table[i]=(uint32_t)h;}
    uintptr_t f=native(c,"gdi32.dll","PlayMetaFileRecord");
    if(ok && f)((int(W32API *)(uint32_t,uint32_t *,const void *,unsigned))f)((uint32_t)dc,table,record,n);
    for(unsigned i=0;ok && f && i<n;i++)ok=w16ui_handle16(c,W16UI_GDI,table[i],&words[i]);
    if(ok && f && n)ok=w16ui_write(c,a[1],words,n*2);
    c->ops.release(c->opaque,record);return ok && f;
}
/* GDI.175 EnumMetaFile, Wine 10.0 gdi.exe16/metafile.c: one Pascal call
 * (hdc, HANDLETABLE16 FAR *, METARECORD FAR *, nObj, lParam) per record
 * of the 16-bit block; the DC's pen, brush and font are restored and the
 * objects left in the handle table deleted afterwards. */
static int enum_metafile(struct w16ui *c,const uint32_t *a,uintptr_t *out) {
    uintptr_t dc;*out=0;if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
    if(!c->ops.invoke_words)return w16ui_fail(c,50,"win16-metafile-enumeration-unbound");
    uint32_t far,bytes;uint8_t header[18];
    if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,(uint16_t)a[1],&far,&bytes))return 1;
    int ok=bytes>=18 && w16ui_read(c,far,header,18);c->ops.global_unlock(c->opaque,(uint16_t)a[1]);
    if(!ok)return 1;
    uint32_t words=header[6]|header[7]<<8|(uint32_t)header[8]<<16|(uint32_t)header[9]<<24,objects=header[10]|header[11]<<8;
    uint32_t header_words=header[2]|header[3]<<8;
    if(header_words!=9 || words<header_words || words>bytes/2)return w16ui_fail(c,13,"win16-metafile-bits");
    CALL("gdi32.dll",GetCurrentObject,uint32_t,(uint32_t,unsigned));
    CALL("gdi32.dll",SelectObject,uint32_t,(uint32_t,uint32_t));
    CALL("gdi32.dll",DeleteObject,int,(uint32_t));
    uint32_t pen=GetCurrentObject((uint32_t)dc,1),brush=GetCurrentObject((uint32_t)dc,2),font=GetCurrentObject((uint32_t)dc,6);
    uint8_t zero[512]={0};uint16_t table;
    if(objects>256 || !w16ui_guest_alloc(c,0x42,zero,objects?objects*2:2,&table))return w16ui_fail(c,8,"win16-metafile-handle-table");
    uint32_t table_far=0,table_bytes;ok=c->ops.global_lock(c->opaque,table,&table_far,&table_bytes);
    uint32_t offset=header_words*2u,result=1;
    while(ok && offset<words*2) {
        uint32_t record=((far>>16)+((offset>>16)<<3))<<16|(offset&65535),size=0;
        uint16_t args[8]={(uint16_t)a[0],(uint16_t)(table_far>>16),(uint16_t)table_far,(uint16_t)(record>>16),(uint16_t)record,
            (uint16_t)objects,(uint16_t)(a[3]>>16),(uint16_t)a[3]};
        uint32_t returned=0;
        if(words*2-offset<6 || !w16ui_read(c,record,&size,4) || size<3 || size>(words*2-offset)/2) {
            ok=w16ui_fail(c,13,"win16-metafile-record");break;
        }
        if(!c->ops.invoke_words(c->opaque,a[2],0,args,8,1,&returned)){ok=0;break;}
        if(!(uint16_t)returned){result=0;break;}
        offset+=size*2;
    }
    SelectObject((uint32_t)dc,brush);SelectObject((uint32_t)dc,pen);SelectObject((uint32_t)dc,font);
    if(table_far) {
        uint16_t handles[256];
        if(objects && w16ui_read(c,table_far,handles,objects*2))for(unsigned i=0;i<objects;i++)if(handles[i]) {
            uintptr_t h;if(w16ui_handle32(c,W16UI_GDI,handles[i],&h)){DeleteObject((uint32_t)h);(void)w16ui_forget(c,W16UI_GDI,handles[i]);}
        }
        c->ops.global_unlock(c->opaque,table);
    }
    w16ui_guest_free(c,table);
    *out=result;return ok;
}
int w16ui_transfer_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                          struct w16ui_scope *s,uintptr_t *out) {
    if(e->module[0]=='U') {
        switch(e->ordinal) {
        case 139: {
            CALL("user32.dll",EmptyClipboard,int,(void));
            *out=(uint16_t)(EmptyClipboard()!=0);
            if(*out)for(unsigned i=0;i<sizeof(c->clipboard)/sizeof(c->clipboard[0]);i++)clip_forget(c,i);
            if(*out && !clip_sync(c,1))return 0;
            return 1;
        }
        case 141:return set_clipboard(c,(uint16_t)a[0],(uint16_t)a[1],out);
        case 142:return get_clipboard(c,(uint16_t)a[0],out);
        case 146: {
            int16_t n=(int16_t)a[2];if(n<=0){*out=0;return 1;}
            char *buffer=w16ui_scope_block(c,s,(uint32_t)n);if(!buffer)return 0;
            CALL("user32.dll",GetClipboardFormatNameA,int,(unsigned,char *,int));
            int got=GetClipboardFormatNameA((uint16_t)a[0],buffer,n);*out=(uint16_t)got;
            return got<=0 || w16ui_write(c,a[1],buffer,(uint32_t)got+1u<=(uint32_t)n?(uint32_t)got+1u:(uint32_t)n);
        }
        case 402: {
            int16_t n=(int16_t)a[1];if(n<=0 || n>256){*out=(uint16_t)-1;return 1;}
            uint16_t words[256];unsigned formats[256];
            if(!w16ui_read(c,a[0],words,(uint32_t)n*2))return 0;
            for(int i=0;i<n;i++)formats[i]=words[i];
            CALL("user32.dll",GetPriorityClipboardFormat,int,(const unsigned *,int));
            *out=(uint16_t)GetPriorityClipboardFormat(formats,n);return 1;
        }
        }
    }
    if(e->module[0]=='S') {
        if(e->ordinal==11)return drop_file(c,a,out);
        if(e->ordinal==12){w16ui_guest_free(c,(uint16_t)a[0]);*out=0;return 1;}
        uint32_t far,bytes;uint8_t head[8];
        if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,(uint16_t)a[0],&far,&bytes))return w16ui_fail(c,6,"win16-drop-handle");
        int ok=bytes>=8 && w16ui_read(c,far,head,8);c->ops.global_unlock(c->opaque,(uint16_t)a[0]);
        if(!ok)return w16ui_fail(c,13,"win16-drop-block");
        *out=!(head[6]|head[7]);return w16ui_write(c,a[1],head+2,4);
    }
    uint16_t h=0;uint32_t hmf=0;
    switch(e->ordinal) {
    case 123: {
        uintptr_t dc;if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc) || !metafile32(c,(uint16_t)a[1],&hmf))return 0;
        CALL("gdi32.dll",PlayMetaFile,int,(uint32_t,uint32_t));
        *out=(uint16_t)(PlayMetaFile((uint32_t)dc,hmf)!=0);
        ((int(W32API *)(uint32_t))native(c,"gdi32.dll","DeleteMetaFile"))(hmf);return 1;
    }
    case 124: {
        /* GetMetaFile loads a disk metafile into a memory metafile block
         * (mtType 2 -> 1); gdi32 has no GetMetaFileA, the file is read here. */
        const char *name=w16ui_scope_string(c,s,a[0],0);if(!name)return 0;
        CALL("kernel32.dll",CreateFileA,HANDLE,(const char *,uint32_t,uint32_t,void *,uint32_t,uint32_t,HANDLE));
        CALL("kernel32.dll",ReadFile,int,(HANDLE,void *,uint32_t,uint32_t *,void *));
        CALL("kernel32.dll",GetFileSize,uint32_t,(HANDLE,uint32_t *));
        CALL("kernel32.dll",CloseHandle,int,(HANDLE));
        HANDLE file=CreateFileA(name,0x80000000u,1,0,3,128,0);*out=0;
        if(!file || file==(HANDLE)(intptr_t)-1)return 1;
        uint32_t bytes=GetFileSize(file,0),got=0,words=0;
        uint8_t *data=bytes>=18 && bytes<=W16UI_TRANSFER_LIMIT?c->ops.allocate(c->opaque,bytes):0;
        int ok=data && ReadFile(file,data,bytes,&got,0) && got==bytes;CloseHandle(file);
        if(ok){words=data[6]|data[7]<<8|(uint32_t)data[8]<<16|(uint32_t)data[9]<<24;
            ok=(data[0]==1 || data[0]==2) && !data[1] && data[2]==9 && !data[3] && words>=9 && words<=bytes/2;}
        if(ok){data[0]=1;ok=w16ui_guest_alloc(c,0x2002,data,words*2,&h);}
        if(data)c->ops.release(c->opaque,data);
        *out=ok?h:0;return 1;
    }
    case 126: {
        uintptr_t dc;if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        CALL("gdi32.dll",CloseMetaFile,uint32_t,(uint32_t));
        hmf=CloseMetaFile((uint32_t)dc);
        if(hmf)(void)w16ui_forget(c,W16UI_DC,(uint16_t)a[0]);
        if(!metafile16(c,hmf,0,&h))return 0;*out=h;return 1;
    }
    case 127: {
        uint32_t args[1]={(uint16_t)a[0]},result=1;
        if(!c->ops.kernel)return w16ui_fail(c,50,"win16-kernel-runtime-unbound");
        if(!c->ops.kernel(c->opaque,17,args,&result))return 0;*out=!result;return 1;
    }
    case 151: {
        const char *name=a[1]?w16ui_scope_string(c,s,a[1],0):0;if(a[1] && !name)return 0;
        if(!metafile32(c,(uint16_t)a[0],&hmf))return 0;
        CALL("gdi32.dll",CopyMetaFileA,uint32_t,(uint32_t,const char *));
        uint32_t copy=CopyMetaFileA(hmf,name);
        ((int(W32API *)(uint32_t))native(c,"gdi32.dll","DeleteMetaFile"))(hmf);
        if(!metafile16(c,copy,0,&h))return 0;*out=h;return 1;
    }
    case 159:case 160:*out=(uint16_t)a[0];return 1;
    case 175:return enum_metafile(c,a,out);
    case 176:*out=0;return play_record(c,a);
    case 196:case 410: {
        uint32_t far,bytes;uint8_t header[18];*out=0;
        if(!c->ops.global_lock || !c->ops.global_lock(c->opaque,(uint16_t)a[0],&far,&bytes))return 1;
        int ok=bytes>=18 && w16ui_read(c,far,header,18);c->ops.global_unlock(c->opaque,(uint16_t)a[0]);
        /* Wine IsValidMetaFile16: memory or disk type, 9-word header, version 300h. */
        int valid=ok && (header[0]==1 || header[0]==2) && !header[1] && header[2]==9 && !header[3] && header[4]==0 && header[5]==3;
        *out=valid?(e->ordinal==410?1:(uint16_t)a[0]):0;return 1;
    }
    }
    return w16ui_fail(c,50,"win16-transfer-export");
}
