/* fx-midisf: SoundFont 2 trust boundary before TinySoundFont sees a byte,
 * the per-user/system catalogue and the MIDI settings file.
 * Rules: SoundFont 2.01 Technical Specification (E-mu/Creative, 1998)
 * sections 3.3 (structurally unsound files are rejected), 4 (RIFF levels,
 * fixed INFO/sdta/pdta and pdta sub-chunk order), 5 (ifil mandatory and four
 * bytes; INAM ignored when missing), 6.1 (smpl), 7 (hydra record sizes,
 * monotonic bag indices matching the terminal records, instrument/sample
 * indices below the terminal record), 10.2/10.3 (unknown INFO chunks and
 * unknown enumerators ignored, other unknown chunks are errors).
 * docs/validation/fx-midisf.md lists the decisions. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "soundfont.h"
#include "profile.h"
#include "../control/profile_lock.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
static unsigned u16(const uint8_t *p) { return p[0]+256u*p[1]; }
static uint32_t u32(const uint8_t *p) { return u16(p)+65536u*u16(p+2); }
/* One reader over a memory image or a file descriptor. */
struct src { const uint8_t *mem; int fd; uint64_t size; };
static int src_read(const struct src *s,uint64_t at,void *buf,size_t n)
{
    if(at>s->size || n>s->size-at)return -EINVAL;
    if(s->mem){memcpy(buf,s->mem+at,n);return 0;}
    for(size_t done=0;done<n;) {
        ssize_t r=pread(s->fd,(uint8_t *)buf+done,n-done,(off_t)(at+done));
        if(r<0){if(errno==EINTR)continue;return -errno;}
        if(!r)return -EIO;
        done+=(size_t)r;
    }
    return 0;
}
static const char ids[9][5]={"phdr","pbag","pmod","pgen","inst","ibag","imod","igen","shdr"};
static const unsigned widths[9]={38,4,10,4,22,4,10,4,46};
struct layout {
    uint64_t pdta_at,pdta_len;
    uint32_t samples,table_at[9],table_len[9];
    uint32_t version,ifil_at,sdta_at,smpl_at,smpl_bytes,expanded;
};
/* RIFF levels 0-2 (spec section 4): only headers, ifil and INAM are read. */
static int walk(const struct src *s,struct layout *l,struct sf_info *info)
{
    uint8_t h[12];
    if(s->size<12 || s->size>SF_MAX_BYTES)return s->size>SF_MAX_BYTES ? -EFBIG : -EINVAL;
    int e=src_read(s,0,h,12);if(e)return e;
    if(memcmp(h,"RIFF",4) || memcmp(h+8,"sfbk",4) || u32(h+4)!=s->size-8)return -EINVAL;
    static const char lists[3][5]={"INFO","sdta","pdta"};
    unsigned list=0,chunks=0,ifil=0,smpl=0;
    for(uint64_t at=12;at<s->size;list++) {
        if(list==3 || s->size-at<12)return -EINVAL;
        if((e=src_read(s,at,h,12)))return e;
        uint32_t n=u32(h+4);
        if(memcmp(h,"LIST",4) || n<4 || n>s->size-at-8 || (n&1u) || memcmp(h+8,lists[list],4))return -EINVAL;
        uint64_t end=at+8+n;unsigned table=0;
        if(list==2){l->pdta_at=at+12;l->pdta_len=n-4;if(l->pdta_len>SF_MAX_PDTA)return -EFBIG;}
        for(uint64_t k=at+12;k<end;) {
            uint8_t c[8];
            if(end-k<8 || ++chunks>4096)return -EINVAL;
            if((e=src_read(s,k,c,8)))return e;
            uint32_t len=u32(c+4);uint64_t body=k+8;
            if(len>end-body || (len&1u)>end-body-len)return -EINVAL;
            if(list==0 && !memcmp(c,"ifil",4)) {
                uint8_t v[4];
                if(ifil++ || len!=4 || (e=src_read(s,body,v,4)))return e ? e : -EINVAL;
                l->version=u16(v);l->ifil_at=(uint32_t)body;
                if(l->version!=2 && l->version!=3)return -EINVAL;
            }else if(list==0 && !memcmp(c,"INAM",4)) {
                uint8_t v[256];
                if(len && len<=sizeof(v) && !(e=src_read(s,body,v,len)) && memchr(v,0,len)) {
                    size_t copy=strnlen((const char *)v,len);if(copy>=sizeof(info->name))copy=sizeof(info->name)-1;
                    memcpy(info->name,v,copy);info->name[copy]=0;
                    for(char *p=info->name;*p;p++)if((unsigned char)*p<32 || (unsigned char)*p>126)*p='?';
                }else if(e)return e;
                /* Missing/unterminated/overlong INAM: ignored (section 5.3). */
            }else if(list==1) {
                if(!memcmp(c,"smpl",4)) {
                    if(smpl++ || !len || (l->version==2 && (len&1)))return -EINVAL;
                    l->samples=len/2;l->smpl_at=(uint32_t)body;l->smpl_bytes=len;l->sdta_at=(uint32_t)at;
                }
                else if(memcmp(c,"sm24",4))return -EINVAL; /* sm24: 2.04 low bytes, unused */
            }else if(list==2) {
                /* Nine mandatory sub-chunks in fixed order (section 7.1). */
                if(table==9 || memcmp(c,ids[table],4) || !len || len%widths[table] || len/widths[table]>65536)return -EINVAL;
                l->table_at[table]=(uint32_t)(body-l->pdta_at);l->table_len[table]=len;table++;
            }
            k=body+len+(len&1u);
        }
        if(list==2 && table!=9)return -EINVAL;
        at=end;
    }
    if(list!=3 || !ifil || !smpl)return -EINVAL;
    return 0;
}
static int monotone(const uint8_t *p,unsigned n,unsigned stride,unsigned offset,unsigned limit)
{
    unsigned last=0;
    for(unsigned i=0;i<n;i++){unsigned v=u16(p+i*stride+offset);if(v<last || v>limit)return -EINVAL;last=v;}
    return last==limit ? 0 : -EINVAL;
}
/* Hydra (section 7) on the pdta body. */
/* Ogg framing (Xiph): single mono Vorbis stream per SF3 sample. Count frames
 * from EOS, never a compressed-byte heuristic. Bounds precede every read. */
static int ogg_info(const struct src *src,uint32_t start,uint32_t end,uint32_t rate,uint32_t *frames)
{
    uint32_t seq=0,serial=0,last=0;int continued=0,eos=0;
    while(start<end) {
        uint8_t h[282];int e;
        if(end-start<27 || (e=src_read(src,start,h,27)))return -EINVAL;
        unsigned segments=h[26];
        if(memcmp(h,"OggS",4) || h[4] || h[5]&~7u || end-start<27u+segments ||
           (e=src_read(src,start+27,h+27,segments)))return -EINVAL;
        unsigned payload=0;for(unsigned i=0;i<segments;i++)payload+=h[27+i];
        unsigned page=27+segments+payload;
        if(page>end-start || !segments || u32(h+18)!=seq || !!(h[5]&1)!=continued || eos)return -EINVAL;
        if(!seq) {
            uint8_t id[30];serial=u32(h+14);
            if(h[5]!=2 || h[27]!=30 || payload<30 ||
               src_read(src,start+27+segments,id,30) || memcmp(id,"\1vorbis",7) ||
               u32(id+7) || id[11]!=1 || u32(id+12)!=rate || !(id[29]&1))return -EINVAL;
        }else if(h[5]&2 || u32(h+14)!=serial)return -EINVAL;
        continued=h[26+segments]==255;
        if(h[5]&4) {
            if(continued || u32(h+10) || !u32(h+6) || start+page!=end)return -EINVAL;
            last=u32(h+6);eos=1;
        }
        start+=page;seq++;
    }
    if(!eos || !last)return -EINVAL;
    *frames=last;return 0;
}
static int hydra(const struct src *src,const uint8_t *pdta,struct layout *l,struct sf_info *info)
{
    const uint8_t *t[9];unsigned n[9];
    for(unsigned i=0;i<9;i++){t[i]=pdta+l->table_at[i];n[i]=l->table_len[i]/widths[i];}
    if(n[0]<2 || n[4]<2 || n[8]<2)return -EINVAL;
    if(monotone(t[0],n[0],38,24,n[1]-1) || monotone(t[4],n[4],22,20,n[5]-1) ||
       monotone(t[1],n[1],4,0,n[3]-1) || monotone(t[1],n[1],4,2,n[2]-1) ||
       monotone(t[5],n[5],4,0,n[7]-1) || monotone(t[5],n[5],4,2,n[6]-1))return -EINVAL;
    /* Instrument (41) and sampleID (53) generators reference records below
     * the terminal one. Unknown generators are ignored (section 10.3). The
     * preset regions TinySoundFont will expand are bounded before it runs. */
    /* TinySoundFont allocates for every sampleID, including repetitions in
     * one bag. Prefix counts bound expansion in linear time even when many
     * presets reference the same large instrument. Ignoring key/velocity
     * filters deliberately overestimates the loader's allocation. */
    uint32_t *samples=calloc(n[7],sizeof(*samples));if(!samples)return -ENOMEM;
    for(unsigned i=0;i+1<n[7];i++) {
        unsigned sample=u16(t[7]+i*4)==53;
        if(sample && u16(t[7]+i*4+2)+1u>=n[8]){free(samples);return -EINVAL;}
        samples[i+1]=samples[i]+sample;
    }
    uint64_t regions=0;int expansion_error=0;
    for(unsigned i=0;i+1<n[3];i++) if(u16(t[3]+i*4)==41) {
        unsigned value=u16(t[3]+i*4+2);if(value+1>=n[4]){expansion_error=-EINVAL;break;}
        unsigned first=u16(t[4]+value*22+20),last=u16(t[4]+(value+1)*22+20);
        regions+=samples[u16(t[5]+last*4)]-samples[u16(t[5]+first*4)];
        if(regions>SF_MAX_REGIONS){expansion_error=-EFBIG;break;}
    }
    free(samples);if(expansion_error)return expansion_error;
    uint64_t expanded=0;
    for(unsigned i=0;i+1<n[8];i++) {
        const uint8_t *s=t[8]+i*46;uint32_t start=u32(s+20),end=u32(s+24),lo=u32(s+28),hi=u32(s+32),rate=u32(s+36);
        unsigned type=u16(s+44);
        /* ROM samples (bit 15) need a sound ROM that does not exist here;
         * a zero rate is illegal and the borrowed bank cannot be patched. */
        unsigned base=type&~0x10u;
        if(!rate || (base!=1 && base!=2 && base!=4 && base!=8) ||
           (base!=1 && u16(s+42)+1u>=n[8]) || start>=end)return -EINVAL;
        if(type&0x10u) {
            uint32_t frames;
            if(l->version!=3 || end>l->smpl_bytes ||
               ogg_info(src,l->smpl_at+start,l->smpl_at+end,rate,&frames) ||
               lo>hi || hi>frames)return -EINVAL;
            expanded+=(uint64_t)frames+46;
        }else {
            if(end>l->samples || lo>l->samples || hi>l->samples)return -EINVAL;
            if(l->version==3 && (lo<start || lo>hi || hi>end))return -EINVAL;
            expanded+=(uint64_t)(end-start)+46;
        }
        if(expanded>SF_MAX_BYTES/2)return -EFBIG;
    }
    if(l->version==3)l->expanded=(uint32_t)expanded;
    info->presets=n[0]-1;info->regions=(uint32_t)regions;
    return 0;
}
static int admit(struct sf_info *info,uint64_t available)
{
    info->need+=(uint64_t)info->bytes+(uint64_t)info->regions*SF_REGION_BYTES+(uint64_t)info->presets*SF_PRESET_BYTES+SF_HEADROOM;
    return available<info->need ? -ENOMEM : 0;
}
static int check(const struct src *s,const uint8_t *pdta_mem,uint64_t available,struct sf_info *out)
{
    struct layout l={0};struct sf_info info={.bytes=(uint32_t)(s->size>SF_MAX_BYTES ? 0 : s->size)};
    int e=walk(s,&l,&info);if(e)return e;
    uint8_t *copy=NULL;const uint8_t *pdta=pdta_mem;
    if(!pdta) {
        copy=malloc(l.pdta_len ? l.pdta_len : 1);if(!copy)return -ENOMEM;
        if((e=src_read(s,l.pdta_at,copy,l.pdta_len))){free(copy);return e;}
        pdta=copy;
    }else pdta+=l.pdta_at;
    e=hydra(s,pdta,&l,&info);free(copy);
    if(!e && l.version==3) {
        uint64_t expanded=s->size-l.smpl_bytes-(l.smpl_bytes&1u)+(uint64_t)l.expanded*2;
        if(expanded>SF_MAX_BYTES)return -EFBIG;
        info.need=expanded+l.pdta_len; /* peak: normalized bank plus TSF's hydra copy */
    }
    if(!e)e=admit(&info,available);
    if(!e && out)*out=info;
    return e;
}
int sf_validate(const void *data,size_t bytes,uint64_t available,struct sf_info *out)
{
    if(bytes>SF_MAX_BYTES)return -EFBIG;
    if(!data || !out)return -EINVAL;
    struct src s={data,-1,bytes};return check(&s,data,available,out);
}
static int open_bank(const char *path,int *fd,struct stat *st)
{
    *fd=open(path,O_RDONLY|O_CLOEXEC);if(*fd<0)return -errno;
    int e=fstat(*fd,st) ? -errno : 0;
    if(!e && !S_ISREG(st->st_mode))e=-EINVAL;
    if(!e && (uint64_t)st->st_size>SF_MAX_BYTES)e=-EFBIG;
    if(e){close(*fd);*fd=-1;}
    return e;
}
int sf_probe(const char *path,uint64_t available,struct sf_info *out)
{
    int fd;struct stat st;int e=open_bank(path,&fd,&st);if(e)return e;
    struct src s={NULL,fd,(uint64_t)st.st_size};e=check(&s,NULL,available,out);
    close(fd);return e;
}
int sf_read(const char *path,uint64_t available,void **out,struct sf_info *info)
{
    *out=NULL;int fd;struct stat st;int e=open_bank(path,&fd,&st);if(e)return e;
    size_t size=(size_t)st.st_size;
    /* The bank itself must fit before it is read; the full need follows. */
    if(available<(uint64_t)size+SF_HEADROOM){close(fd);return size<12 ? -EINVAL : -ENOMEM;}
    uint8_t *p=malloc(size ? size : 1);if(!p){close(fd);return -ENOMEM;}
    struct src s={NULL,fd,size};e=src_read(&s,0,p,size);close(fd);
    if(!e)e=sf_validate(p,size,available,info);
    if(e)free(p);else *out=p;
    return e;
}
static void put32(uint8_t *p,uint32_t n)
{p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);p[2]=(uint8_t)(n>>16);p[3]=(uint8_t)(n>>24);}
int sf_expand(const void *data,size_t size,void **out,unsigned *bytes,
              int (*decode)(const uint8_t *,unsigned,unsigned,int16_t *,unsigned))
{
    if(!out || !bytes || !decode)return -EINVAL;
    *out=NULL;*bytes=0;
    struct sf_info info;int e=sf_validate(data,size,UINT64_MAX,&info);if(e)return e;
    struct src src={data,-1,size};struct layout l={0};
    if((e=walk(&src,&l,&info)))return e;
    if(l.version==2)return 0;
    if((e=hydra(&src,(const uint8_t *)data+l.pdta_at,&l,&info)))return e;
    uint32_t pcm=l.expanded*2,oldtail=l.smpl_at+l.smpl_bytes+(l.smpl_bytes&1u);
    uint32_t newtail=l.smpl_at+pcm,total=newtail+(uint32_t)size-oldtail;
    if(total>SF_MAX_BYTES)return -EFBIG;
    uint8_t *next=calloc(1,total);if(!next)return -ENOMEM;
    memcpy(next,data,l.smpl_at);memcpy(next+newtail,(const uint8_t *)data+oldtail,size-oldtail);
    put32(next+4,total-8);next[l.ifil_at]=2;next[l.ifil_at+1]=0;
    put32(next+l.sdta_at+4,u32(next+l.sdta_at+4)-l.smpl_bytes-(l.smpl_bytes&1u)+pcm);
    put32(next+l.smpl_at-4,pcm);
    uint8_t *sh=next+newtail+(l.pdta_at-oldtail)+l.table_at[8];
    unsigned count=l.table_len[8]/46,at=0;
    for(unsigned i=0;i+1<count;i++) {
        uint8_t *s=sh+i*46;uint32_t start=u32(s+20),end=u32(s+24),lo=u32(s+28),hi=u32(s+32),frames;
        unsigned type=u16(s+44);
        if(type&0x10) {
            e=ogg_info(&src,l.smpl_at+start,l.smpl_at+end,u32(s+36),&frames);
            if(!e)e=decode((const uint8_t *)data+l.smpl_at+start,end-start,u32(s+36),
                            (int16_t *)(void *)(next+l.smpl_at)+at,frames);
        }else {
            frames=end-start;
            if(lo<start || hi>end)e=-EINVAL;
            else {memcpy(next+l.smpl_at+at*2,(const uint8_t *)data+l.smpl_at+start*2,frames*2);lo-=start;hi-=start;}
        }
        if(e){free(next);return e;}
        put32(s+20,at);put32(s+24,at+frames);put32(s+28,at+lo);put32(s+32,at+hi);
        s[44]=(uint8_t)(type&~0x10u);at+=frames+46;
    }
    memset(sh+(count-1)*46,0,46);memcpy(sh+(count-1)*46,"EOS",3);
    *out=next;*bytes=total;return 0;
}
static int is_sf(const char *s)
{size_t n=strlen(s);return n>4 && (!strcasecmp(s+n-4,".sf2") || !strcasecmp(s+n-4,".sf3"));}
static int child(const char *dir,const char *path)
{ size_t n=dir ? strlen(dir) : 0;return n && !strncmp(dir,path,n) && path[n]=='/' && path[n+1] && !strchr(path+n+1,'/') && !strstr(path+n+1,".."); }
int sf_builtin(const struct sf_store *s,const char *path)
{
    if(!child(s->system_dir,path))return 0;
    const char *leaf=strrchr(path,'/')+1;
    return !strcasecmp(leaf,"FluidR3_GM.sf3") || !strcasecmp(leaf,"FluidR3_GM.sf2") || !strcasecmp(leaf,"FluidR3_Ciuki.sf2");
}
void sf_session_store(struct sf_store *s,char user[200],char settings[260],int admin)
{
    const char *profile=profile_data(user,200,"SoundFonts",1);
    if(profile)snprintf(settings,260,"%s/midi.cfg",profile);
    else snprintf(settings,260,"/system/settings/midi.cfg");
    *s=(struct sf_store){SF_SYSTEM_DIR,profile,SF_LEGACY_DIR,settings,admin};
}
int sf_catalog(const struct sf_store *s,struct sf_entry *out,unsigned capacity)
{
    unsigned used=0,system_count=0;const char *dirs[]={s->system_dir,s->user_dir,s->legacy_dir};
    static const unsigned where[]={SF_SYSTEM,SF_USER,SF_LEGACY};
    for(unsigned d=0;d<3 && used<capacity;d++) {
        if(!dirs[d])continue;DIR *dir=opendir(dirs[d]);if(!dir)continue;struct dirent *entry;
        while(used<capacity && (entry=readdir(dir))) {
            if(!is_sf(entry->d_name))continue;
            /* An old copy in the compatibility folder never shadows the system bank. */
            int duplicate=0;
            if(where[d]==SF_LEGACY)for(unsigned i=0;i<system_count;i++) {
                const char *leaf=strrchr(out[i].path,'/');if(leaf && !strcasecmp(leaf+1,entry->d_name))duplicate=1;
            }
            if(duplicate)continue;
            struct sf_entry next={.location=where[d]};
            if(snprintf(next.path,sizeof(next.path),"%s/%s",dirs[d],entry->d_name)>=(int)sizeof(next.path))continue;
            next.builtin=where[d]==SF_SYSTEM && sf_builtin(s,next.path);
            if(sf_probe(next.path,UINT64_MAX,&next.info))continue;
            if(next.builtin && !strcasecmp(entry->d_name,"FluidR3_GM.sf3"))
                snprintf(next.info.name,sizeof(next.info.name),"FluidR3_GM.sf3");
            if(!next.info.name[0]) {
                size_t n=strlen(entry->d_name)-4;if(n>=sizeof(next.info.name))n=sizeof(next.info.name)-1;
                memcpy(next.info.name,entry->d_name,n);next.info.name[n]=0;
            }
            out[used++]=next;
        }
        closedir(dir);
        if(where[d]==SF_SYSTEM)system_count=used;
    }
    return (int)used;
}
void sf_options_default(struct sf_options *o) { *o=(struct sf_options){.gain=SF_DEFAULT_GAIN,.reverb=1}; }
static int options_read(const char *path,struct sf_options *out)
{
    FILE *f=fopen(path,"rb");if(!f)return -errno;
    char line[300];struct sf_options next={0};int e=0;
    if(!fgets(line,sizeof(line),f) || strcmp(line,"CiukiSoundFont1\n") || !fgets(next.path,sizeof(next.path),f))e=-EINVAL;
    if(!e) {size_t n=strlen(next.path);if(!n || next.path[n-1]!='\n')e=-EINVAL;else next.path[n-1]=0;}
    if(!e && (!fgets(line,sizeof(line),f) || sscanf(line,"%u %u %u",&next.gain,&next.reverb,&next.chorus)!=3 ||
              next.gain>100 || next.reverb>1 || next.chorus>1))e=-EINVAL;
    if(ferror(f))e=-EIO;fclose(f);if(!e)*out=next;return e;
}
int sf_options_load(const struct sf_store *s,struct sf_options *out)
{
    sf_options_default(out);struct sf_options next;
    int e=options_read(s->settings,&next);
    if(!e){*out=next;return 0;}
    char backup[300];
    if(snprintf(backup,sizeof(backup),"%s.bak",s->settings)>=(int)sizeof(backup))return -ENAMETOOLONG;
    int saved=options_read(backup,&next);
    if(!saved){*out=next;return 0;}
    return e==-ENOENT && saved==-ENOENT ? 0 : e==-ENOENT ? saved : e;
}
static int parent_dir(const char *path)
{
    char dir[260];const char *slash=strrchr(path,'/');
    if(!slash || slash==path || (size_t)(slash-path)>=sizeof(dir))return 0;
    memcpy(dir,path,(size_t)(slash-path));dir[slash-path]=0;
    return mkdir(dir,0700) && errno!=EEXIST ? -errno : 0;
}
static int options_write(int fd,const struct sf_options *o)
{
    FILE *f=fdopen(fd,"wb");if(!f){int e=-errno;close(fd);return e;}
    int e=fprintf(f,"CiukiSoundFont1\n%s\n%u %u %u\n",o->path,o->gain,o->reverb,o->chorus)<0 ? -EIO : 0;
    if(!e && (fflush(f) || fsync(fd)))e=-errno;if(fclose(f) && !e)e=-errno;
    return e;
}
static int options_sync(const char *path,const char *directory)
{
    int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
    int e=fsync(fd) ? -errno : 0;if(close(fd) && !e)e=-errno;
#ifndef __CIUKIOS__
    /* Native file fsync flushes the volume's namespace metadata too. */
    if(!e){fd=open(directory,O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
        e=fsync(fd) ? -errno : 0;if(close(fd) && !e)e=-errno;}
#else
    (void)directory;
#endif
    return e;
}
int sf_options_save(const struct sf_store *s,const struct sf_options *o)
{
    if(o->gain>100 || o->reverb>1 || o->chorus>1 || !memchr(o->path,0,sizeof(o->path)) || strchr(o->path,'\n') || strchr(o->path,'\r'))return -EINVAL;
    char temp[300],backup[300],directory[260];
    if(snprintf(temp,sizeof(temp),"%s.new.XXXXXX",s->settings)>=(int)sizeof(temp) ||
       snprintf(backup,sizeof(backup),"%s.bak",s->settings)>=(int)sizeof(backup) ||
       snprintf(directory,sizeof(directory),"%s",s->settings)>=(int)sizeof(directory))return -ENAMETOOLONG;
    char *slash=strrchr(directory,'/');if(slash){if(slash==directory)slash[1]=0;else *slash=0;}else strcpy(directory,".");
    int e=parent_dir(s->settings);if(e)return e;
    struct internet_profile_lock lock;
    if(internet_profile_lock(directory,&lock))return -errno;
    int fd=mkstemp(temp);if(fd<0){e=-errno;goto done;}
    e=options_write(fd,o);if(e)goto discard;
    struct sf_options previous;
    int current=options_read(s->settings,&previous);
    if(current && current!=-ENOENT && current!=-EINVAL){e=current;goto discard;}
    if(!current) {
        /* The primary stays untouched until this independent copy is durable.
         * A damaged/missing primary never overwrites the sole good backup. */
        fd=open(backup,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
        if(fd<0){e=-errno;goto discard;}
        e=options_write(fd,&previous);if(!e)e=options_sync(backup,directory);
        if(e)goto discard;
    }
    if(rename(temp,s->settings)){e=-errno;goto discard;}
    e=options_sync(s->settings,directory);
    goto done;
discard:
    unlink(temp); /* only the file created by this writer */
done:
    internet_profile_unlock(&lock);return e;
}
const char *sf_default_bank(const struct sf_store *store,uint64_t total,uint64_t available,char *out,size_t cap)
{
    (void)total;(void)available; /* loading still enforces the measured memory budget */
    const char *names[]={"FluidR3_Ciuki.sf2"};
    const char *dirs[]={store->system_dir,store->legacy_dir};
    for(unsigned n=0;n<1;n++)for(unsigned d=0;d<2;d++) {
        if(!dirs[d])continue;
        struct stat st;
        if(snprintf(out,cap,"%s/%s",dirs[d],names[n])<(int)cap && !stat(out,&st) && S_ISREG(st.st_mode))return out;
    }
    if(cap)out[0]=0;
    return NULL;
}
int sf_install(const struct sf_store *s,const char *source,int system,uint64_t available)
{
    if(system && !s->admin)return -EACCES;
    const char *dir=system ? s->system_dir : s->user_dir;if(!dir)return -EACCES;
    const char *leaf=strrchr(source,'/');leaf=leaf ? leaf+1 : source;
    if(!is_sf(leaf) || strchr(leaf,'\\') || strchr(leaf,':') || strstr(leaf,".."))return -EINVAL;
    struct sf_info info;int e=sf_probe(source,available,&info);if(e)return e;
    if(mkdir(dir,system ? 0755 : 0700) && errno!=EEXIST)return -errno;
    char path[260],part[270];
    if(snprintf(path,sizeof(path),"%s/%s",dir,leaf)>=(int)sizeof(path) ||
       snprintf(part,sizeof(part),"%s.part",path)>=(int)sizeof(part))return -ENAMETOOLONG;
    struct stat st;if(!stat(path,&st))return -EEXIST; /* never replace a live bank (FAT: no links) */
    int in;if((e=open_bank(source,&in,&st)))return e;
    (void)unlink(part);
    int fd=open(part,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,system ? 0644 : 0600);
    if(fd<0){e=-errno;close(in);return e;}
    /* Streamed in 64 KiB blocks: a 150 MB bank never needs 150 MB here. */
    static uint8_t block[65536];uint64_t copied=0;
    while(!e) {
        ssize_t n=read(in,block,sizeof(block));
        if(n<0){if(errno==EINTR)continue;e=-errno;break;}
        if(!n)break;
        for(ssize_t at=0;at<n && !e;) {ssize_t w=write(fd,block+at,(size_t)(n-at));if(w<=0)e=w<0 ? -errno : -EIO;else at+=w;}
        copied+=(uint64_t)n;if(copied>SF_MAX_BYTES)e=-EFBIG;
    }
    close(in);
    if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
    /* The copy itself is what loads later: validate it, then publish. */
    struct sf_info copy;
    if(!e && copied!=info.bytes)e=-EIO;
    if(!e)e=sf_probe(part,UINT64_MAX,&copy);
    if(!e && !stat(path,&st))e=-EEXIST;
    if(!e && rename(part,path))e=-errno;
    if(e)unlink(part);
    return e;
}
int sf_remove(const struct sf_store *s,const char *path)
{
    int system=child(s->system_dir,path);
    if(system ? !s->admin : !child(s->user_dir,path))return -EACCES;
    if(sf_builtin(s,path))return -EPERM;
    if(!is_sf(path))return -EINVAL;
    struct sf_options o;int e=sf_options_load(s,&o);if(e)return e;
    if(!strcmp(o.path,path)) {o.path[0]=0;e=sf_options_save(s,&o);if(e)return e;}
    return unlink(path) ? -errno : 0;
}

/* MIDI schemes share the existing settings I/O implementation and build unit. */
#include "midi_config.h"
void mc_default(struct mc_config *c)
{ memset(c,0,sizeof(*c));c->count=1;strcpy(c->schemes[0].name,"Default"); }
static int mc_text(const char *s,size_t n,int empty)
{
    const char *end=memchr(s,0,n);if(!end || (!empty && end==s))return 0;
    for(;s<end;s++)if((unsigned char)*s<32 || (unsigned char)*s==127)return 0;
    return 1;
}
static int mc_valid(const struct mc_config *c)
{
    if(c->present>1 || c->custom>1 || !c->count || c->count>MC_SCHEMES || c->selected>=c->count || c->instruments>MC_INSTRUMENTS || c->single>0x7fffffffu)return 0;
    for(unsigned i=0;i<c->count;i++) {
        if(!mc_text(c->schemes[i].name,64,0))return 0;
        for(unsigned j=0;j<16;j++)if(c->schemes[i].channel[j]>0x7fffffffu)return 0;
        for(unsigned j=0;j<i;j++)if(!strcasecmp(c->schemes[i].name,c->schemes[j].name))return 0;
    }
    for(unsigned i=0;i<c->instruments;i++) {
        if(c->instrument[i].endpoint<=1 || c->instrument[i].endpoint>0x7fffffffu || !mc_text(c->instrument[i].name,64,0) || !mc_text(c->instrument[i].definition,260,1))return 0;
        for(unsigned j=0;j<i;j++)if(!strcasecmp(c->instrument[i].name,c->instrument[j].name))return 0;
    }
    return 1;
}
/* Fixed little-endian, versioned records; never serialize C padding. */
static int mc_word(FILE *f,uint32_t *v,int save)
{
    unsigned char b[4];
    if(save){for(unsigned i=0;i<4;i++)b[i]=(unsigned char)(*v>>(8*i));return fwrite(b,1,4,f)==4 ? 0 : -EIO;}
    if(fread(b,1,4,f)!=4)return -EINVAL;*v=u32(b);return 0;
}
static int mc_io(FILE *f,struct mc_config *c,int save)
{
    const char magic[]="CiukiMM1";if(save){if(fwrite(magic,1,8,f)!=8)return -EIO;}
    else {char got[8];if(fread(got,1,8,f)!=8 || memcmp(got,magic,8))return -EINVAL;}
    uint32_t h[]={c->custom,c->single,c->count,c->selected,c->instruments};
    for(unsigned i=0;i<5;i++)if(mc_word(f,&h[i],save))return -EINVAL;
    if(!save){c->custom=h[0];c->single=h[1];c->count=h[2];c->selected=h[3];c->instruments=h[4];}
    if(!c->count || c->count>MC_SCHEMES || c->instruments>MC_INSTRUMENTS)return -EINVAL;
    for(unsigned i=0;i<c->count;i++) {
        if((save ? fwrite(c->schemes[i].name,1,64,f) : fread(c->schemes[i].name,1,64,f))!=64)return -EINVAL;
        for(unsigned j=0;j<16;j++)if(mc_word(f,&c->schemes[i].channel[j],save))return -EINVAL;
    }
    for(unsigned i=0;i<c->instruments;i++) {
        struct mc_instrument *a=&c->instrument[i];
        if((save ? fwrite(a->name,1,64,f) : fread(a->name,1,64,f))!=64 || mc_word(f,&a->endpoint,save) ||
           (save ? fwrite(a->definition,1,260,f) : fread(a->definition,1,260,f))!=260)return -EINVAL;
    }
    return !save && fgetc(f)!=EOF ? -EINVAL : 0;
}
int mc_load(const char *path,struct mc_config *out)
{
    mc_default(out);FILE *f=fopen(path,"rb");if(!f)return errno==ENOENT ? 0 : -errno;
    struct mc_config *c=calloc(1,sizeof(*c));if(!c){fclose(f);return -ENOMEM;}
    int e=mc_io(f,c,0);c->present=1;if(!e && !mc_valid(c))e=-EINVAL;
    if(ferror(f))e=-EIO;if(fclose(f) && !e)e=-EIO;if(!e)*out=*c;free(c);return e;
}
int mc_save(const char *path,const struct mc_config *c)
{
    if(!mc_valid(c))return -EINVAL;
    char temp[300];if(snprintf(temp,sizeof(temp),"%s.new",path)>=(int)sizeof(temp))return -ENAMETOOLONG;
    int e=parent_dir(path);if(e)return e;
    (void)unlink(temp);int fd=open(temp,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return -errno;
    FILE *f=fdopen(fd,"wb");if(!f){e=-errno;close(fd);unlink(temp);return e;}
    struct mc_config *copy=malloc(sizeof(*copy));
    if(!copy)e=-ENOMEM;else{*copy=*c;e=mc_io(f,copy,1);free(copy);}
    if(!e && (fflush(f) || fsync(fd)))e=-errno;if(fclose(f) && !e)e=-errno;
    if(!e && rename(temp,path))e=-errno;if(e)unlink(temp);return e;
}
