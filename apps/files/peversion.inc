/* SPDX-License-Identifier: MIT
 * PE32 RT_VERSION reader shared by Files (Properties > Version) and Quick View
 * (FM-32). Included by apps/files/vfs.c and apps/accessories/quickview_model.c;
 * the includer provides <fcntl.h>, <unistd.h>, <sys/stat.h>, <errno.h>, <stdio.h>, <stdlib.h>
 * and <string.h>. */
/* G6: read PE32's RT_VERSION as data, never as an executable. Bounds are
 * checked before pread; no ABI, Win32 DLL or untrusted pointer is involved.
 * See docs/design/file-properties.md for Microsoft's format references. */
static uint16_t ver16(const unsigned char *p) { return (uint16_t)(p[0] | (uint16_t)p[1]<<8); }
static uint32_t ver32(const unsigned char *p) { return ver16(p) | (uint32_t)ver16(p+2)<<16; }
struct version_file { int fd; uint64_t size; uint32_t sections, count, resource, bytes; };
static int version_read(struct version_file *v,uint64_t at,void *out,size_t n)
{
    if (at>v->size || n>v->size-at) return 0;
    unsigned char *p=out;
    while (n) {
        ssize_t r=pread(v->fd,p,n,(off_t)at);
        if (r<0 && errno==EINTR) continue;
        if (r<=0) return 0;
        p+=r; at+=(uint64_t)r; n-=(size_t)r;
    }
    return 1;
}
static int version_rva(struct version_file *v,uint32_t rva,uint32_t size,uint32_t *offset)
{
    for (uint32_t i=0;i<v->count;i++) {
        unsigned char s[40]; if (!version_read(v,(uint64_t)v->sections+i*40,s,sizeof(s))) return 0;
        uint32_t va=ver32(s+12),bytes=ver32(s+16),raw=ver32(s+20);
        if (rva>=va && rva-va<=bytes && size<=bytes-(rva-va) &&
            (uint64_t)raw+rva-va<=UINT32_MAX && (uint64_t)raw+rva-va+size<=v->size) {
            *offset=raw+(rva-va); return 1;
        }
    }
    return 0;
}
static int version_resource(struct version_file *v,uint32_t at,void *out,unsigned n)
{ return at<=v->bytes && n<=v->bytes-at && version_read(v,(uint64_t)v->resource+at,out,n); }
static int version_child(struct version_file *v,uint32_t at,uint32_t id,int any,int directory,uint32_t *child)
{
    unsigned char h[16]; if (!version_resource(v,at,h,sizeof(h))) return 0;
    unsigned count=(unsigned)ver16(h+12)+ver16(h+14);
    if (count>256 || count>(v->bytes-at-16)/8) return 0;
    for (unsigned i=0;i<count;i++) {
        unsigned char e[8]; if (!version_resource(v,at+16+i*8,e,sizeof(e))) return 0;
        uint32_t name=ver32(e),value=ver32(e+4);
        if ((int)(value>>31)!=directory) continue;
        if (name==id || any) { *child=value&0x7fffffffu; return 1; }
    }
    return 0;
}
static int version_key(const unsigned char *p,unsigned n,const char *key)
{
    unsigned k=0;
    while (k*2+2<=n) { unsigned c=ver16(p+k*2); if (c!=(unsigned char)key[k]) return 0; if (!c) return 1; k++; }
    return 0;
}
static void version_string(char *out,size_t cap,const char *key,const unsigned char *p,unsigned bytes)
{
    char value[192]; unsigned n=0;
    for (unsigned i=0;i+2<=bytes && n+4<sizeof(value);i+=2) {
        unsigned c=ver16(p+i); if (!c) break;
        if (c<32 || c==127 || (c>=0xd800 && c<=0xdfff)) c='?';
        if (c<128) value[n++]=(char)c;
        else if (c<2048) { value[n++]=(char)(0xc0|(c>>6)); value[n++]=(char)(0x80|(c&63)); }
        else { value[n++]=(char)(0xe0|(c>>12)); value[n++]=(char)(0x80|((c>>6)&63)); value[n++]=(char)(0x80|(c&63)); }
    }
    value[n]=0;
    size_t used=strlen(out); if (used<cap) snprintf(out+used,cap-used,"\n%s:\t%s",key,value);
}
static int version_node(const unsigned char *p,unsigned available,unsigned depth,char *out,size_t cap)
{
    if (depth>4 || available<8) return 0;
    unsigned bytes=ver16(p),values=ver16(p+2),type=ver16(p+4),at=6;
    if (bytes<8 || bytes>available || type>1) return 0;
    while (at+2<=bytes && ver16(p+at)) at+=2;
    if (at+2>bytes) return 0;
    unsigned key_bytes=at-6+2; at=(at+5)&~3u;
    unsigned value_bytes=type ? values*2 : values;
    if (at>bytes || value_bytes>bytes-at) return 0;
    if (!depth) {
        if (type || value_bytes<52 || !version_key(p+6,key_bytes,"VS_VERSION_INFO") || ver32(p+at)!=0xfeef04bdu) return 0;
        uint32_t fm=ver32(p+at+8),fl=ver32(p+at+12),pm=ver32(p+at+16),pl=ver32(p+at+20);
        snprintf(out,cap,_("File version:\t%u.%u.%u.%u\nProduct version:\t%u.%u.%u.%u"),
            fm>>16,fm&65535,fl>>16,fl&65535,pm>>16,pm&65535,pl>>16,pl&65535);
    } else if (type && value_bytes) {
        static const char *const keys[]={"CompanyName","FileDescription","ProductName","LegalCopyright","OriginalFilename"};
        static const char *const labels[]={N_("Company"),N_("Description"),N_("Product"),N_("Copyright"),N_("Original filename")};
        for (unsigned i=0;i<5;i++) if (version_key(p+6,key_bytes,keys[i])) version_string(out,cap,_(labels[i]),p+at,value_bytes);
    }
    /* StringTable keys are eight hexadecimal digits: LANGID then code page. */
    if (depth==2 && key_bytes==18) {
        unsigned language=0; int valid=1;
        for (unsigned i=0;i<8;i++) {
            unsigned c=ver16(p+6+i*2),digit=c>='0' && c<='9' ? c-'0' : c>='A' && c<='F' ? c-'A'+10 : c>='a' && c<='f' ? c-'a'+10 : 16;
            if (digit==16) valid=0;
            if (i<4) language=(language<<4)|digit;
        }
        if (valid) {
            size_t used=strlen(out);
            if (used<cap) snprintf(out+used,cap-used,_("\nLanguage:\t0x%04X"),language);
        }
    }
    at=(at+value_bytes+3)&~3u;
    while (at+8<=bytes) {
        unsigned child=ver16(p+at);
        if (child<8 || child>bytes-at || !version_node(p+at,child,depth+1,out,cap)) return 0;
        at=(at+child+3)&~3u;
    }
    return 1;
}
int fm_native_version(const char *path,char *out,size_t cap)
{
    if (!out || !cap) return -EINVAL;
    out[0]=0; int fd=open(path,O_RDONLY); if (fd<0) return -errno;
    struct stat st; int result=-ENOENT;
    if (fstat(fd,&st) || st.st_size<64) { close(fd); return result; }
    struct version_file v={.fd=fd,.size=(uint64_t)st.st_size};
    unsigned char dos[64],nt[248],entry[16]; uint32_t pe,off,size,type,name,leaf;
    unsigned char *blob=NULL;
    if (!version_read(&v,0,dos,sizeof(dos)) || memcmp(dos,"MZ",2)) goto done;
    pe=ver32(dos+60);
    if (!version_read(&v,pe,nt,sizeof(nt)) || ver32(nt)!=0x4550 || ver16(nt+4)!=0x14c || ver16(nt+24)!=0x10b) goto done;
    unsigned optional=ver16(nt+20); v.count=ver16(nt+6);
    if (optional<224 || !v.count || v.count>96 || pe>UINT32_MAX-24-optional || ver32(nt+116)<3) goto done;
    v.sections=pe+24+optional; v.bytes=ver32(nt+140);
    if (v.bytes<16 || !version_rva(&v,ver32(nt+136),v.bytes,&v.resource) ||
        !version_child(&v,0,16,0,1,&type) || !version_child(&v,type,0,1,1,&name) ||
        !version_child(&v,name,0,1,0,&leaf) || !version_resource(&v,leaf,entry,sizeof(entry))) goto done;
    size=ver32(entry+4);
    if (size<8 || size>65535 || !version_rva(&v,ver32(entry),size,&off)) goto done;
    blob=malloc(size); if (!blob) { result=-ENOMEM; goto done; }
    if (version_read(&v,off,blob,size) && version_node(blob,size,0,out,cap)) result=0;
done:
    free(blob); close(fd); if (result) out[0]=0; return result;
}
