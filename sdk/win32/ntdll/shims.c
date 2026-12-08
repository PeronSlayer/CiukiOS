/* Original bounded compatibility database. SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shims.h>
const char *const w32_shim_names[W32_SHIM_COUNT]={"version","ddraw-555","ddraw-scale","ddraw-windowed",
    "heap-zero","heap-pad","memstatus-cap","io-pit","io-gameport","dll-native","fpu-cw","w-stubs","ddraw-wined3d","secdrv"};
const uint32_t w32_shim_versions[W32_SHIM_COUNT]={1,1,1,1,1,1,1,1,1,1,1,1,1,1};
struct ciuki_w32_compat w32_shims;
const struct ciuki_w32_compat *w32_shim_current(void){return &w32_shims;}
static int compare_n(const char *a,const char *b,unsigned n,int fold){
    for(unsigned i=0;i<n;i++){unsigned x=(uint8_t)a[i],y=(uint8_t)b[i];
        if(fold){if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;}
        if(x!=y)return x<y?-1:1;if(!x)return 0;
    }return 0;
}
static int number(const char *s,uint32_t *out) {
    uint32_t n=0,base=10;unsigned i=0;
    if(s[0]=='0'&&s[1]=='x'){base=16;i=2;}
    if(!s[i])return 0;
    for(;s[i];i++){
        unsigned c=(uint8_t)s[i],v=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:16;
        if(v>=base||n>(UINT32_MAX-v)/base)return 0;
        n=n*base+v;
    }
    *out=n;return 1;
}
static int names(const char *s,int dll) {
    if(!*s)return 0;
    unsigned count=0;
    for(const char *p=s;;){
        const char *q=p;while(*q&&*q!='|'){
            unsigned c=(uint8_t)*q;
            if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||(!dll&&(c=='@'||c=='?'||c=='$'))))return 0;
            q++;
        }
        unsigned n=(unsigned)(q-p);
        if(!n||n>127||++count>16)return 0;
        if(dll){
            if(n<5||compare_n(q-4,".dll",4,1))return 0;
            const char *core[]={"ntdll.dll","kernel32.dll","user32.dll","gdi32.dll"};
            for(unsigned j=0;j<4;j++)if(w32_strlen(core[j])==n&&!compare_n(p,core[j],n,1))return 0;
        }else if(q[-1]!='W')return 0;
        if(!*q)return 1;
        p=q+1;
    }
}
static int parameter(unsigned id,char *p,struct ciuki_w32_compat *c) {
    uint32_t n;
    switch(id){
    case W32_SH_VERSION:{
        const char *v[]={"95","me","nt4","2000","xp"};
        for(unsigned i=0;i<5;i++)if(!w32_strcmp(p,v[i])){c->version=i+1;return 1;}return 0;
    }
    case W32_SH_HEAP_PAD:if(!number(p,&n)||n>65536)return 0;c->heap_pad=n;return 1;
    case W32_SH_MEMSTATUS_CAP:if(!number(p,&n)||!n||n>4096)return 0;c->memory_mib=n;return 1;
    case W32_SH_FPU_CW:
        if(!number(p,&n)||n>65535||(n&~0x1f7fu)||(n&0x300)==0x100||!(n&0x40))return 0;
        c->fpu_cw=n;return 1;
    case W32_SH_DDRAW_SCALE:
        if(number(p,&n)&&n&&n<=8){c->scale=n;return 1;}
        if(compare_n(p,"mode:",5,1))return 0;
        {char *x=p+5;while(*x&&*x!='x')x++;if(!*x)return 0;*x++=0;
        if(!number(p+5,&c->width)||!number(x,&c->height)||c->width<320||c->width>2048||c->height<200||c->height>2048)return 0;return 1;}
    case W32_SH_DLL_NATIVE:return names(p,1)&&w32_copy_string(c->native_dlls,sizeof(c->native_dlls),p);
    case W32_SH_W_STUBS:return names(p,0)&&w32_copy_string(c->w_exports,sizeof(c->w_exports),p);
    /* fx-d3dinteg: no parameter, the whole process; (a.dll|b.dll), only the
     * static ddraw.dll imports of those modules (Half-Life's hw.dll). */
    case W32_SH_DDRAW_WINED3D:return !*p||(names(p,1)&&w32_copy_string(c->ddraw_importers,sizeof(c->ddraw_importers),p));
    default:return !*p;
    }
}
int w32_shim_list(const char *s,struct ciuki_w32_compat *out) {
    struct ciuki_w32_compat c={0};
    if(!s||w32_strlen(s)>=W32_SHIM_LINE_MAX)return 0;
    while(*s){
        char name[64],arg[513];unsigned n=0;
        while(*s&&*s!='@'){if(n+1>=sizeof(name))return 0;name[n++]=*s++;}name[n]=0;
        if(*s++!='@')return 0;
        char version[16];n=0;
        while(*s&&*s!='('&&*s!=','){if(n+1>=sizeof(version))return 0;version[n++]=*s++;}version[n]=0;
        uint32_t v;if(!number(version,&v))return 0;
        unsigned id=0;while(id<W32_SHIM_COUNT&&w32_strcmp(name,w32_shim_names[id]))id++;
        if(id==W32_SHIM_COUNT||v!=w32_shim_versions[id]||(c.mask&W32_SHIM_BIT(id)))return 0;
        n=0;arg[0]=0;
        if(*s=='('){s++;while(*s&&*s!=')'){if(n+1>=sizeof(arg))return 0;arg[n++]=*s++;}arg[n]=0;if(*s++!=')')return 0;}
        if(!parameter(id,arg,&c))return 0;c.mask|=W32_SHIM_BIT(id);
        if(*s&&*s!=',')return 0;
        if(*s==','){s++;if(!*s)return 0;}
    }
    *out=c;return 1;
}
/* fx-hlplay-gl: an entry's registry-once value stays in the input text; the
 * entry keeps its offset and length, so this parser's frame stays small.
 * fx-peimage round 2: the Windows compatibility attributes (apphelp
 * SdbGetFileAttributes) as keys: CheckSum (IMAGE_OPTIONAL_HEADER.CheckSum,
 * SDB PE_CHECKSUM), bin-file-version / bin-product-version (VS_FIXEDFILEINFO,
 * SDB BIN_FILE_VERSION / BIN_PRODUCT_VERSION, four decimal parts a.b.c.d)
 * and the version resource strings under their VS_VERSIONINFO names
 * (CompanyName, FileDescription, FileVersion, InternalName,
 * OriginalFilename, ProductName, ProductVersion; compared case-insensitively,
 * values kept in the text like registry-once). */
#define KEY_STAMP 1u
#define KEY_IMAGE 2u
#define KEY_SIZE 4u
#define KEY_SHA256 8u
#define KEY_SHIMS 16u
#define KEY_REGISTRY 32u
#define KEY_CHECKSUM 64u
#define KEY_FILE_VERSION 128u
#define KEY_PRODUCT_VERSION 256u
#define KEY_STRING(i) (512u << (i))
#define KEY_STRINGS (KEY_STRING(W32_SHIM_STRINGS) - KEY_STRING(0))
/* fx-safedisc round 4: protection=safedisc2, the executable carries the
 * SafeDisc 2 wrapper's sections (W32_SHIM_ID_SAFEDISC2): a header attribute,
 * as apphelp matches an executable by its name and file attributes. */
#define KEY_PROTECTION (KEY_STRING(W32_SHIM_STRINGS) << 1)
#define KEY_HEADER (KEY_STAMP | KEY_IMAGE | KEY_CHECKSUM | KEY_FILE_VERSION | KEY_PRODUCT_VERSION | KEY_STRINGS | KEY_PROTECTION)
#define KEY_IDENTITY (KEY_HEADER | KEY_SIZE | KEY_SHA256)
const char *const w32_shim_string_names[W32_SHIM_STRINGS]={"CompanyName","FileDescription","FileVersion",
    "InternalName","OriginalFilename","ProductName","ProductVersion"};
struct entry {char exe[128],hash[65];uint32_t stamp,image,bytes,keys,reg_at,reg_len,checksum,file_version[2],product_version[2];
    uint32_t str_at[W32_SHIM_STRINGS],str_len[W32_SHIM_STRINGS];struct ciuki_w32_compat settings;};
static const char *base_name(const char *s){const char *b=s;for(;*s;s++)if(*s=='/'||*s=='\\')b=s+1;return b;}
static int same_registry(const char *a,const uint8_t *b,uint32_t n){
    if(w32_strlen(a)!=n)return 0;
    for(uint32_t i=0;i<n;i++)if((uint8_t)a[i]!=b[i])return 0;
    return 1;
}
/* A string key's value (text, len) against the identity's string. */
static int same_string(const uint8_t *text,uint32_t len,const char *value){
    if(w32_strlen(value)!=len)return 0;
    for(uint32_t i=0;i<len;i++){unsigned x=text[i],y=(uint8_t)value[i];
        if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y)return 0;}
    return 1;
}
static int header_mismatch(const struct entry *e,const uint8_t *text,const struct w32_shim_identity *id){
    if(((e->keys&KEY_STAMP)&&e->stamp!=id->timestamp)||((e->keys&KEY_IMAGE)&&e->image!=id->image_size))return 1;
    if((e->keys&KEY_CHECKSUM)&&(!(id->attributes&W32_SHIM_ID_CHECKSUM)||e->checksum!=id->checksum))return 1;
    if((e->keys&KEY_PROTECTION)&&!(id->attributes&W32_SHIM_ID_SAFEDISC2))return 1;
    if((e->keys&(KEY_FILE_VERSION|KEY_PRODUCT_VERSION))&&!(id->attributes&W32_SHIM_ID_VERSION))return 1;
    if((e->keys&KEY_FILE_VERSION)&&(e->file_version[0]!=id->file_version[0]||e->file_version[1]!=id->file_version[1]))return 1;
    if((e->keys&KEY_PRODUCT_VERSION)&&(e->product_version[0]!=id->product_version[0]||e->product_version[1]!=id->product_version[1]))return 1;
    for(unsigned i=0;i<W32_SHIM_STRINGS;i++)
        if((e->keys&KEY_STRING(i))&&(!(id->attributes&W32_SHIM_ID_STRINGS)||!same_string(text+e->str_at[i],e->str_len[i],id->strings[i])))return 1;
    return 0;
}
static int match_entry(const struct entry *e,const uint8_t *text,const struct w32_shim_identity *id,struct w32_shim_match *m) {
    if(!(e->keys&KEY_SHIMS)||!(e->keys&KEY_IDENTITY))return 0;
    /* A demand-paged image has no SHA-256 (fx-peimage round 2): a sha256 key
     * neither matches it nor counts as a conflict. */
    if(!w32_stricmp(e->exe,base_name(id->exe))&&(e->keys&KEY_SHA256)&&id->sha256[0]&&w32_stricmp(e->hash,id->sha256))m->conflicts++;
    if(w32_stricmp(e->exe,base_name(id->exe))||header_mismatch(e,text,id)||
        ((e->keys&KEY_SIZE)&&e->bytes!=id->file_size)||((e->keys&KEY_SHA256)&&(!id->sha256[0]||w32_stricmp(e->hash,id->sha256))))return 1;
    /* sha256 4; two or more header attributes 3; one 2; file-size alone 1. */
    uint32_t header=e->keys&KEY_HEADER,rank=e->keys&KEY_SHA256?4:header&(header-1)?3:header?2:1;
    if(m->rank){
        const uint8_t *a=(const void *)&m->settings,*b=(const void *)&e->settings;
        unsigned differ=!same_registry(m->registry,text+e->reg_at,e->reg_len);
        for(unsigned i=0;!differ&&i<sizeof(e->settings);i++)if(a[i]!=b[i])differ=1;
        if(differ)m->conflicts++;
    }
    if(rank>m->rank){
        m->rank=rank;m->settings=e->settings;
        w32_fill(m->registry,0,sizeof(m->registry));w32_copy(m->registry,text+e->reg_at,e->reg_len);
    }
    return 1;
}
static int parse(const void *input,uint32_t bytes,const struct w32_shim_identity *id,struct w32_shim_match *m) {
    if(bytes>W32_SHIM_TEXT_MAX||(!input&&bytes)||!id||!id->exe)return 0;
    const uint8_t *text=input;struct entry e={0};unsigned entries=0;
    for(uint32_t at=0;at<bytes;){
        char line[W32_SHIM_LINE_MAX];unsigned n=0;uint32_t start=at;
        while(at<bytes&&text[at]!='\n'){
            unsigned c=text[at++];if(c=='\r'){if(at<bytes&&text[at]=='\n')break;return 0;}
            if((c<32&&c!='\t')||c>126||n+1>=sizeof(line))return 0;line[n++]=(char)c;
        }
        if(at<bytes&&text[at]=='\n')at++;
        while(n&&(line[n-1]==' '||line[n-1]=='\t'))n--;line[n]=0;
        char *p=line;while(*p==' '||*p=='\t')p++;
        if(!*p||*p==';'||*p=='#')continue;
        n=w32_strlen(p);
        if(*p=='['){
            if(entries&&!match_entry(&e,text,id,m))return 0;
            if(++entries>256||n<3||p[n-1]!=']'||n-2>=sizeof(e.exe))return 0;
            w32_fill(&e,0,sizeof(e));p[n-1]=0;
            for(char *q=p+1;*q;q++)if(*q=='/'||*q=='\\'||*q==':'||*q=='['||*q==']')return 0;
            w32_copy_string(e.exe,sizeof(e.exe),p+1);continue;
        }
        if(!entries)return 0;
        char *v=p;while(*v&&*v!='=')v++;if(!*v)return 0;
        char *tail=v;while(tail>p&&(tail[-1]==' '||tail[-1]=='\t'))tail--;*tail=0;v++;
        while(*v==' '||*v=='\t')v++;
        unsigned bit=!w32_strcmp(p,"TimeDateStamp")?KEY_STAMP:!w32_strcmp(p,"SizeOfImage")?KEY_IMAGE:
            !w32_strcmp(p,"file-size")?KEY_SIZE:!w32_strcmp(p,"sha256")?KEY_SHA256:!w32_strcmp(p,"shims")?KEY_SHIMS:
            !w32_strcmp(p,"registry-once")?KEY_REGISTRY:!w32_strcmp(p,"CheckSum")?KEY_CHECKSUM:
            !w32_strcmp(p,"bin-file-version")?KEY_FILE_VERSION:!w32_strcmp(p,"bin-product-version")?KEY_PRODUCT_VERSION:
            !w32_strcmp(p,"protection")?KEY_PROTECTION:0;
        for(unsigned i=0;!bit&&i<W32_SHIM_STRINGS;i++)if(!w32_strcmp(p,w32_shim_string_names[i]))bit=KEY_STRING(i);
        if(!bit||(e.keys&bit))return 0;e.keys|=bit;
        if(bit==KEY_SHIMS){if(!w32_shim_list(v,&e.settings))return 0;}
        else if(bit==KEY_PROTECTION){if(w32_strcmp(v,"safedisc2"))return 0;}
        else if(bit&KEY_STRINGS){
            /* The line is a byte copy of the text from START. */
            unsigned i=0;while(KEY_STRING(i)!=bit)i++;
            uint32_t len=w32_strlen(v);if(!len||len>=W32_SHIM_STRING_MAX)return 0;
            e.str_at[i]=start+(uint32_t)(v-line);e.str_len[i]=len;
        }
        else if(bit&(KEY_FILE_VERSION|KEY_PRODUCT_VERSION)){
            uint32_t part[4],*out=bit==KEY_FILE_VERSION?e.file_version:e.product_version;
            for(unsigned i=0;i<4;i++){
                char *q=v;while(*q>='0'&&*q<='9')q++;
                char end=*q;*q=0;
                if(q==v||(end!=(i<3?'.':0))||!number(v,&part[i])||part[i]>65535)return 0;
                v=q+1;
            }
            out[0]=part[0]<<16|part[1];out[1]=part[2]<<16|part[3];
        }
        else if(bit==KEY_REGISTRY){
            /* The line is a byte copy of the text from START. */
            uint32_t len=w32_strlen(v);
            if(!w32_shim_registry_valid(v,len))return 0;
            e.reg_at=start+(uint32_t)(v-line);e.reg_len=len;
        }
        else if(bit==KEY_SHA256){
            if(w32_strlen(v)!=64)return 0;
            for(unsigned i=0;i<64;i++){unsigned c=(uint8_t)v[i];if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return 0;}
            w32_copy(e.hash,v,65);
        }else if(!number(v,bit==KEY_STAMP?&e.stamp:bit==KEY_IMAGE?&e.image:bit==KEY_CHECKSUM?&e.checksum:&e.bytes))return 0;
    }
    if(entries&&!match_entry(&e,text,id,m))return 0;
    return 1;
}
/* ---- fx-peimage round 2: the version resource fields of the identity ----
 * VS_VERSIONINFO as Microsoft documents it (VS_VERSIONINFO, VS_FIXEDFILEINFO,
 * StringFileInfo, StringTable, String, VarFileInfo, Var): each block is
 * wLength, wValueLength, wType (1: text, wValueLength in WCHARs), a
 * NUL-terminated UTF-16 key, padding to 32 bits, the value, padding, the
 * children. The strings come from the StringTable of the first
 * VarFileInfo\Translation entry (the language and code page
 * GetFileVersionInfo users query), else the first table. A copy cut at
 * W32_COMPAT_VERSION_BYTES ends every block at its end. */
struct vblock {uint32_t end,key,key_chars,value,value_bytes,children;};
static uint32_t v16(const uint8_t *d,uint32_t at){return d[at]|(uint32_t)d[at+1]<<8;}
static uint32_t v32(const uint8_t *d,uint32_t at){return v16(d,at)|v16(d,at+2)<<16;}
static int vblock(const uint8_t *d,uint32_t at,uint32_t end,struct vblock *b){
    if(at>end||end-at<6)return 0;
    uint32_t len=v16(d,at),vlen=v16(d,at+2),type=v16(d,at+4);
    if(len<6||type>1)return 0;
    b->end=len<end-at?at+len:end;
    uint32_t k=at+6;b->key=k;
    while(k+2<=b->end&&v16(d,k))k+=2;
    if(k+2>b->end)return 0;
    b->key_chars=(k-b->key)/2;
    b->value=(k+2+3)&~3u;if(b->value>b->end)b->value=b->end;
    b->value_bytes=type?vlen*2:vlen;if(b->value_bytes>b->end-b->value)b->value_bytes=b->end-b->value;
    b->children=(b->value+b->value_bytes+3)&~3u;if(b->children>b->end)b->children=b->end;
    return 1;
}
static uint32_t vnext(const struct vblock *b){return (b->end+3)&~3u;}
static int vkey(const uint8_t *d,const struct vblock *b,const char *name){
    uint32_t n=w32_strlen(name);if(b->key_chars!=n)return 0;
    for(uint32_t i=0;i<n;i++){unsigned c=v16(d,b->key+2*i),x=(uint8_t)name[i];
        if(c>='A'&&c<='Z')c+=32;if(x>='A'&&x<='Z')x+=32;if(c!=x)return 0;}
    return 1;
}
static void vtext(const uint8_t *d,const struct vblock *b,char *out){
    uint32_t n=0;
    for(uint32_t i=0;i+1<b->value_bytes&&n+1<W32_SHIM_STRING_MAX;i+=2){
        unsigned c=v16(d,b->value+i);if(!c)break;out[n++]=c>=32&&c<127?(char)c:'?';}
    while(n&&out[n-1]==' ')n--;out[n]=0;
}
void w32_shim_version_info(const void *data,uint32_t bytes,struct w32_shim_identity *id){
    const uint8_t *d=data;struct vblock root,b,c;
    id->attributes&=~(W32_SHIM_ID_VERSION|W32_SHIM_ID_STRINGS);
    w32_fill(id->strings,0,sizeof(id->strings));
    w32_fill(id->file_version,0,sizeof(id->file_version));w32_fill(id->product_version,0,sizeof(id->product_version));
    if(!d||!vblock(d,0,bytes,&root)||!vkey(d,&root,"VS_VERSION_INFO"))return;
    if(root.value_bytes>=52&&v32(d,root.value)==0xfeef04bdu){
        id->file_version[0]=v32(d,root.value+8);id->file_version[1]=v32(d,root.value+12);
        id->product_version[0]=v32(d,root.value+16);id->product_version[1]=v32(d,root.value+20);
        id->attributes|=W32_SHIM_ID_VERSION;
    }
    char want[9]={0};
    for(uint32_t at=root.children;vblock(d,at,root.end,&b);at=vnext(&b)){
        if(!vkey(d,&b,"VarFileInfo"))continue;
        for(uint32_t k=b.children;vblock(d,k,b.end,&c);k=vnext(&c))
            if(vkey(d,&c,"Translation")&&c.value_bytes>=4&&!want[0]){
                static const char hex[]="0123456789abcdef";
                uint32_t pair=v16(d,c.value)<<16|v16(d,c.value+2);
                for(unsigned i=0;i<8;i++)want[i]=hex[(pair>>(28-4*i))&15];
            }
    }
    uint32_t table=0;int found=0;
    for(uint32_t at=root.children;vblock(d,at,root.end,&b);at=vnext(&b)){
        if(!vkey(d,&b,"StringFileInfo"))continue;
        for(uint32_t k=b.children;vblock(d,k,b.end,&c);k=vnext(&c)){
            if(!found){table=k;found=1;}
            if(want[0]&&vkey(d,&c,want)){table=k;found=2;break;}
        }
        if(found==2)break;
    }
    struct vblock strings;
    if(!found||!vblock(d,table,root.end,&strings))return;
    id->attributes|=W32_SHIM_ID_STRINGS;
    for(uint32_t at=strings.children;vblock(d,at,strings.end,&b);at=vnext(&b))
        for(unsigned i=0;i<W32_SHIM_STRINGS;i++)
            if(!id->strings[i][0]&&vkey(d,&b,w32_shim_string_names[i]))vtext(d,&b,id->strings[i]);
}
/* OUT is all zero unless the whole database is valid. */
int w32_shim_parse(const void *input,uint32_t bytes,const struct w32_shim_identity *id,struct w32_shim_match *out) {
    if(!out)return 0;
    w32_fill(out,0,sizeof(*out));
    if(parse(input,bytes,id,out))return 1;
    w32_fill(out,0,sizeof(*out));return 0;
}
static int in_list(const char *list,const char *name,int fold){
    unsigned n=w32_strlen(name);
    for(const char *p=list;*p;){const char *q=p;while(*q&&*q!='|')q++;
        if((unsigned)(q-p)==n&&!compare_n(p,name,n,fold))return 1;
        p=*q?q+1:q;
    }return 0;
}
int w32_shim_native(const char *name){return in_list(w32_shims.native_dlls,name,1);}
/* fx-d3dinteg: 1 when MODULE's ddraw.dll imports go to Wine's DirectDraw. */
int w32_shim_ddraw_importer(const char *module){
    return (w32_shims.mask&W32_SHIM_BIT(W32_SH_DDRAW_WINED3D))&&module&&
        w32_shims.ddraw_importers[0]&&in_list(w32_shims.ddraw_importers,module,1);
}
int w32_shim_w_stub(const char *name){return in_list(w32_shims.w_exports,name,0);}
static int add(char *out,uint32_t cap,unsigned *at,const char *s){unsigned n=w32_strlen(s);if(*at>=cap||n>=cap-*at)return 0;w32_copy(out+*at,s,n+1);*at+=n;return 1;}
static void decimal(char out[16],uint32_t n){char tmp[16];unsigned k=0,j=0;do{tmp[k++]=(char)('0'+n%10);n/=10;}while(n);while(k)out[j++]=tmp[--k];out[j]=0;}
int w32_shim_format(const struct ciuki_w32_compat *c,char *out,uint32_t cap){
    unsigned at=0;if(!cap)return 0;out[0]=0;
    for(unsigned i=0;i<W32_SHIM_COUNT;i++)if(c->mask&W32_SHIM_BIT(i)){
        if(at&&!add(out,cap,&at,","))return 0;
        if(!add(out,cap,&at,w32_shim_names[i])||!add(out,cap,&at,"@1"))return 0;
        char n[16];const char *p=0;
        if(i==W32_SH_VERSION){const char *v[]={"","95","me","nt4","2000","xp"};if(c->version>5)return 0;p=v[c->version];}
        else if(i==W32_SH_DLL_NATIVE)p=c->native_dlls;
        else if(i==W32_SH_W_STUBS)p=c->w_exports;
        else if(i==W32_SH_DDRAW_WINED3D&&c->ddraw_importers[0])p=c->ddraw_importers;
        else if(i==W32_SH_HEAP_PAD||i==W32_SH_MEMSTATUS_CAP||i==W32_SH_FPU_CW){decimal(n,i==W32_SH_HEAP_PAD?c->heap_pad:i==W32_SH_MEMSTATUS_CAP?c->memory_mib:c->fpu_cw);p=n;}
        else if(i==W32_SH_DDRAW_SCALE){
            if(c->scale){decimal(n,c->scale);p=n;}
            else {if(!add(out,cap,&at,"(mode:"))return 0;decimal(n,c->width);if(!add(out,cap,&at,n)||!add(out,cap,&at,"x"))return 0;decimal(n,c->height);if(!add(out,cap,&at,n)||!add(out,cap,&at,")"))return 0;}
        }
        if(p&&(!add(out,cap,&at,"(")||!add(out,cap,&at,p)||!add(out,cap,&at,")")))return 0;
    }
    return 1;
}
void w32_shim_version(struct ciuki_w32_identity *a){
    if(!(w32_shims.mask&W32_SHIM_BIT(W32_SH_VERSION)))return;
    const uint32_t versions[5][4]={{4,0,950,1},{4,90,3000,1},{4,0,1381,2},{5,0,2195,2},{5,1,2600,2}};
    if(!w32_shims.version||w32_shims.version>5)return;
    const uint32_t *v=versions[w32_shims.version-1];a->major=v[0];a->minor=v[1];a->build=v[2];a->platform=v[3];
    a->get_version=v[0]|v[1]<<8|((v[3]^2u)&3u)<<30|(v[3]==2?(v[2]&0x3fff)<<16:0);w32_fill(a->csd,0,sizeof(a->csd));
}
/* A typed W21 failure: one diagnostic per export, the last error of
 * CONVENTION (5 ERROR_ACCESS_DENIED; fx-winpos: 7 keeps it, as the Windows
 * function fails without setting it, 8 E_PROP_ID_UNSUPPORTED and 9 E_HANDLE,
 * UXTHEME's answers without an active theme; otherwise
 * ERROR_CALL_NOT_IMPLEMENTED) and its return value. */
uint32_t w32_shim_stub(volatile uint32_t *once,const char *dll,const char *name,uint32_t convention){
    if(!__atomic_exchange_n(once,1,__ATOMIC_RELAXED))w32_diag("stub",dll,name);
    if(convention!=7)
        NtCurrentTeb()->LastErrorValue=convention==5?5:convention==8?0x80070490u:convention==9?0x80070006u:120;
    return convention==1?0x80004001u:convention==2?8:convention==3?120:convention==4?UINT32_MAX:convention==6?0x7fffffffu:0;
}
/* fx-hlplay-gl: registry-once. One item is "HKCU\<key>\<value>=dword:<n>" or
 * "HKCU\<key>\<value>=sz:<text>"; items are joined by ';'. Only the current
 * user's hive: a Windows 98 program keeps its per-user choices there, and a
 * Standard user can write it. Names use letters, digits, space and _-.;
 * text values are printable without ';'. */
char w32_shim_registry[W32_SHIM_REGISTRY_MAX];
char w32_shim_registry_marker[160];
static int name_char(unsigned c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c==' '||c=='_'||c=='-'||c=='.';}
struct registry_item {const char *key,*name,*data;uint32_t key_len,name_len,data_len,dword,type;};
/* The item at S (N bytes, no ';'), or 0. */
static int registry_item(const char *s,uint32_t n,struct registry_item *it){
    if(n<6||compare_n(s,"HKCU\\",5,0))return 0;
    uint32_t eq=5;while(eq<n&&s[eq]!='=')eq++;
    if(eq==n)return 0;
    uint32_t last=eq;while(last>5&&s[last-1]!='\\')last--;
    if(last<=6)return 0; /* a key path and a value name are both required */
    for(uint32_t i=5,run=0;i<eq;i++){
        unsigned c=(uint8_t)s[i];
        if(c=='\\'){if(!run)return 0;run=0;continue;}
        if(!name_char(c)||++run>64)return 0;
    }
    if(eq-last<1)return 0;
    it->key=s+5;it->key_len=last-1-5;it->name=s+last;it->name_len=eq-last;
    if(it->key_len>=128)return 0;
    const char *v=s+eq+1;uint32_t m=n-eq-1;
    if(m>=6&&!compare_n(v,"dword:",6,0)){
        char digits[16];if(m-6<1||m-6>=sizeof(digits))return 0;
        w32_copy(digits,v+6,m-6);digits[m-6]=0;
        if(!number(digits,&it->dword))return 0;
        it->type=4;it->data=0;it->data_len=0;return 1;
    }
    if(m>=3&&!compare_n(v,"sz:",3,0)){
        if(m-3>64)return 0;
        for(uint32_t i=3;i<m;i++){unsigned c=(uint8_t)v[i];if(c<32||c>126)return 0;}
        it->type=1;it->data=v+3;it->data_len=m-3;return 1;
    }
    return 0;
}
int w32_shim_registry_valid(const char *s,uint32_t n){
    if(!s||!n||n>=W32_SHIM_REGISTRY_MAX)return 0;
    unsigned items=0;
    for(uint32_t at=0;at<=n;){
        uint32_t end=at;while(end<n&&s[end]!=';')end++;
        struct registry_item it;
        if(++items>W32_SHIM_REGISTRY_ITEMS||!registry_item(s+at,end-at,&it))return 0;
        at=end+1;
    }
    return 1;
}
/* "<exe>:<TimeDateStamp>:<FNV-1a of the value>", so a changed entry applies
 * once more and another program's entry never counts as this one's. */
int w32_shim_registry_marker_name(char *out,uint32_t cap,const char *exe,uint32_t stamp,const char *spec){
    static const char hex[]="0123456789abcdef";
    const char *b=exe?base_name(exe):"";
    uint32_t h=2166136261u;for(const char *p=spec;p&&*p;p++)h=(h^(uint8_t)*p)*16777619u;
    uint32_t n=w32_strlen(b);
    if(!out||!*b||n>127||cap<n+19)return 0;
    for(uint32_t i=0;i<n;i++){unsigned c=(uint8_t)b[i];out[i]=(char)(c>='A'&&c<='Z'?c+32:c);}
    out[n++]=':';
    for(int i=7;i>=0;i--)out[n++]=hex[(stamp>>(i*4))&15];
    out[n++]=':';
    for(int i=7;i>=0;i--)out[n++]=hex[(h>>(i*4))&15];
    out[n]=0;return 1;
}
#define W32_HKCU 0x80000001u
#define W32_KEY_WRITE_READ 0x2001fu /* KEY_READ|KEY_WRITE */
/* Writes every item, then the marker; nothing when the marker exists. A
 * failed item leaves no marker, so the next start tries again. */
int w32_shim_registry_apply(const char *spec,const char *marker,const struct w32_shim_registry_api *api){
    if(!spec||!*spec)return W32_SHIM_REGISTRY_NONE;
    if(!marker||!*marker||!api||!api->create||!api->query||!api->set||!api->close||
       !w32_shim_registry_valid(spec,w32_strlen(spec)))return W32_SHIM_REGISTRY_FAILED;
    uint32_t key=0,disposition=0,type=0,value=0,size=sizeof(value);
    if(api->create(W32_HKCU,W32_SHIM_REGISTRY_MARKER,0,0,0,W32_KEY_WRITE_READ,0,&key,&disposition))
        return W32_SHIM_REGISTRY_FAILED;
    int present=!api->query(key,marker,0,&type,(uint8_t *)&value,&size);
    api->close(key);
    if(present)return W32_SHIM_REGISTRY_PRESENT;
    uint32_t n=w32_strlen(spec);
    for(uint32_t at=0;at<=n;){
        uint32_t end=at;while(end<n&&spec[end]!=';')end++;
        struct registry_item it;
        if(!registry_item(spec+at,end-at,&it))return W32_SHIM_REGISTRY_FAILED;
        char path[128],name[65];uint8_t data[68];
        w32_copy(path,it.key,it.key_len);path[it.key_len]=0;
        w32_copy(name,it.name,it.name_len);name[it.name_len]=0;
        uint32_t bytes;
        if(it.type==4){w32_put32(data,it.dword);bytes=4;}
        else {w32_copy(data,it.data,it.data_len);data[it.data_len]=0;bytes=it.data_len+1;}
        if(api->create(W32_HKCU,path,0,0,0,W32_KEY_WRITE_READ,0,&key,&disposition))return W32_SHIM_REGISTRY_FAILED;
        LONG e=api->set(key,name,0,it.type,data,bytes);
        api->close(key);
        if(e)return W32_SHIM_REGISTRY_FAILED;
        at=end+1;
    }
    if(api->create(W32_HKCU,W32_SHIM_REGISTRY_MARKER,0,0,0,W32_KEY_WRITE_READ,0,&key,&disposition))
        return W32_SHIM_REGISTRY_FAILED;
    value=1;uint8_t one[4];w32_put32(one,value);
    LONG e=api->set(key,marker,0,4,one,4);
    api->close(key);
    return e?W32_SHIM_REGISTRY_FAILED:W32_SHIM_REGISTRY_APPLIED;
}
