/* SPDX-License-Identifier: MIT
 * fx-testerlogs host test: the ZIP writer read back by the XF-6 reader
 * (sdk/libzip, the reader CiukiOS itself uses), the privacy filter on
 * real-looking records, the boot selection, compact windows and every
 * failure path of the collection (absent, unreadable, short read, full
 * destination, cancel, generated text unavailable). argv[1]: a path for the
 * archive the Python runner opens with zipfile. */
#include "../../apps/hwreport/bundle.h"
#include "../../sdk/libzip/ciukizip.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- in-memory sink ---- */
struct sink { unsigned char *p; size_t n, cap, limit; int fail; };
static int sink_write(void *ctx,const void *data,size_t n)
{
    struct sink *s=ctx;
    if (s->limit && s->n+n>s->limit) return -ENOSPC;
    if (s->n+n>s->cap) { size_t cap=s->cap ? s->cap*2 : 65536; while (cap<s->n+n) cap*=2; s->p=realloc(s->p,cap); assert(s->p); s->cap=cap; }
    memcpy(s->p+s->n,data,n); s->n+=n; return 0;
}
/* ---- reading back with the XF-6 reader ---- */
struct entry { char name[64]; char *data; size_t n; };
static unsigned read_zip(const struct sink *s,struct entry *out,unsigned cap)
{
    ciukizip *z=NULL; assert(ciukizip_open_mem(&z,s->p,s->n,NULL)==CIUKIZIP_OK);
    ciukizip_entry e; unsigned count=0;
    for (int r=ciukizip_first(z,&e);r!=CIUKIZIP_E_END;r=ciukizip_next(z,&e)) {
        assert(r==CIUKIZIP_OK && e.name_safe && !e.encrypted && (e.method==0 || e.method==8));
        assert(count<cap);
        snprintf(out[count].name,sizeof(out[count].name),"%s",e.name);
        out[count].data=malloc(e.uncompressed_size+1); assert(out[count].data);
        size_t got=0; assert(ciukizip_extract(z,NULL,out[count].data,e.uncompressed_size+1,&got)==CIUKIZIP_OK);
        assert(got==e.uncompressed_size); out[count].data[got]=0; out[count].n=got;
        count++;
    }
    ciukizip_close(z); return count;
}
static const struct entry *find(const struct entry *e,unsigned n,const char *name)
{ for (unsigned i=0;i<n;i++) if (!strcmp(e[i].name,name)) return &e[i]; return NULL; }
static void free_entries(struct entry *e,unsigned n) { for (unsigned i=0;i<n;i++) free(e[i].data); }

static void test_zip(void)
{
    struct sink s={0}; struct hr_zip_sink k={&s,sink_write};
    struct hr_zip *z=malloc(sizeof(*z)); assert(z);
    hr_zip_begin(z,&k,1764027120); /* 2025-11-24 23:32 UTC */
    char big[20000]; for (unsigned i=0;i<sizeof(big);i++) big[i]="[ata] count=2 error=-5\n"[i%23];
    uint32_t stored=0;
    assert(!hr_zip_add(z,"BOOT/BOOT.LOG",big,sizeof(big),&stored) && stored<sizeof(big)/4); /* deflated */
    assert(!hr_zip_add(z,"README.TXT","hi",2,&stored) && stored==2);                      /* stored */
    assert(!hr_zip_add(z,"EMPTY.TXT","",0,NULL));
    assert(hr_zip_add(z,"README.TXT","x",1,NULL)==-EEXIST);
    assert(hr_zip_add(z,"../evil",big,1,NULL)==-EINVAL && hr_zip_add(z,"/abs",big,1,NULL)==-EINVAL);
    assert(hr_zip_add(z,"C:\\x",big,1,NULL)==-EINVAL && hr_zip_add(z,"a//b",big,1,NULL)==-EINVAL);
    assert(!hr_zip_end(z));
    struct entry e[8]; unsigned n=read_zip(&s,e,8);
    assert(n==3 && !strcmp(e[0].name,"BOOT/BOOT.LOG") && e[0].n==sizeof(big) && !memcmp(e[0].data,big,sizeof(big)));
    assert(!strcmp(e[1].data,"hi") && !e[2].n);
    free_entries(e,n);
    /* MS-DOS date/time (FAT specification section 7): 2025-11-24 23:32:00. */
    uint16_t date,clock; hr_dos_time(1764027120,&date,&clock);
    assert(date==(uint16_t)((45u<<9)|(11u<<5)|24u) && clock==(uint16_t)((23u<<11)|(32u<<5)));
    hr_dos_time(0,&date,&clock); assert(date==((0u<<9)|(1u<<5)|1u) && !clock);  /* before 1980 */
    hr_dos_time(951782400,&date,&clock); assert(date==((20u<<9)|(2u<<5)|29u));   /* 2000-02-29 */
    assert(hr_crc32_update(0,"123456789",9)==0xcbf43926u);                      /* the CRC-32 check value */
    /* A full destination: the error stops the archive and every later call. */
    struct sink f={0}; f.limit=100; struct hr_zip_sink fk={&f,sink_write};
    hr_zip_begin(z,&fk,0);
    assert(hr_zip_add(z,"A.TXT",big,sizeof(big),NULL)==-ENOSPC && hr_zip_add(z,"B.TXT","b",1,NULL)==-ENOSPC && hr_zip_end(z)==-ENOSPC);
    /* The entry limit. */
    struct sink m={0}; struct hr_zip_sink mk={&m,sink_write}; hr_zip_begin(z,&mk,0);
    for (unsigned i=0;i<HR_ZIP_ENTRIES;i++) { char name[16]; snprintf(name,sizeof(name),"F%u",i); assert(!hr_zip_add(z,name,"x",1,NULL)); }
    assert(hr_zip_add(z,"ONE.MORE","x",1,NULL)==-ENOSPC);
    free(z); free(s.p); free(f.p); free(m.p);
    puts("PASS zip writer: stored/deflated/empty entries read back by the XF-6 reader, names refused, DOS dates, CRC-32, full destination, entry limit");
}

/* ---- privacy filter ---- */
static const char *const secrets[]={"Mario","mario","MARIO","Giulia","giulia","STUDIO","ROSSI","Rossi","192.168.1.37","424242","famiglia","conti",
    "93.184.216.34","8.8.8.8","10.20.30.40","00:0c:29:ab:cd:ef","52-54-00-12-34-56","rossi-casa","example","MARIO_USB",
    "Lettera","lettera","ciao","FotoVacanze","fe80:","2001:db8","t.me/","mare.jpg","Giochi","Vacanze","04 00",
    "segreto","Pa55","ACME-PC","note.txt","sunset","Ada",0};
static void no_secret(const char *text,size_t n,const char *where)
{
    for (unsigned i=0;secrets[i];i++) {
        size_t k=strlen(secrets[i]);
        for (size_t at=0;at+k<=n;at++) if (!memcmp(text+at,secrets[i],k)) {
            fprintf(stderr,"secret '%s' left in %s: %.*s\n",secrets[i],where,(int)(n-at<120 ? n-at : 120),text+at);
            assert(!"privacy filter leak");
        }
    }
}
static void identity(struct hr_identity *id)
{
    memset(id,0,sizeof(*id));
    assert(!hr_identity_add(id,HR_ID_USER,"Mario Rossi") && !hr_identity_add(id,HR_ID_USER,"Mario"));
    assert(!hr_identity_add(id,HR_ID_COMPUTER,"STUDIO-MARIO") && !hr_identity_add(id,HR_ID_NETWORK,"ROSSI"));
    assert(!hr_identity_add(id,HR_ID_NETWORK,"FotoVacanze") && !hr_identity_add(id,HR_ID_COMPUTER,"ACME-PC"));
    unsigned before=id->count;
    /* Generic and duplicate names are not added. */
    assert(!hr_identity_add(id,HR_ID_USER,"Default") && !hr_identity_add(id,HR_ID_USER,"All Users") && !hr_identity_add(id,HR_ID_USER,""));
    /* Round 4 (review-testerlogs-3 P1-6): every name of length >= 1 is one,
     * a single letter or digit included (account_rules.h accepts them). */
    { static struct hr_identity one; memset(&one,0,sizeof(one));
      assert(!hr_identity_add(&one,HR_ID_USER,"a") && !hr_identity_add(&one,HR_ID_USER,"7") && one.count==2); }
    assert(!hr_identity_add(id,HR_ID_USER,"mario") && !hr_identity_add(id,HR_ID_COMPUTER,"ciuki"));
    assert(id->count==before && hr_identity_add(id,HR_ID_USER,"bad\nname")==-EINVAL);
    /* Round 3 (review-testerlogs-2 P1-3): a numeric name is a name. */
    assert(!hr_identity_add(id,HR_ID_USER,"424242") && id->count==before+1);
    /* Round 3 (P1-2): programs with provenance (found under the program roots). */
    assert(!hr_identity_program(id,"/Games/Quake3/quake3.exe") && !hr_identity_program(id,"/Programs/files") && id->program_count==2);
    assert(!hr_identity_program(id,"notes.txt") && id->program_count==2);
}
static const char fixture[]=
    "[ata] count=2 error=-5 status=0x51\n"
    "[net] dhcp state=bound iface=en0 ip=192.168.1.37 gw=192.168.1.1 dns=8.8.8.8 server=192.168.1.1 tries=1 suppressed=0\n"
    "[net] socket pid=12 proto=tcp local=192.168.1.37:49152 peer=93.184.216.34:443 last=rx in=3\n"
    "[net] link mac=00:0c:29:ab:cd:ef state=up alias=52-54-00-12-34-56\n"
    "[time] sntp server=time.rossi-casa.net offset_ms=12 result=ok error=0\n"
    "[win32] start pid=31 exe=C:\\CiukiOS\\Users\\Mario\\Documents\\Giochi\\hl.exe pe=00400000:0001 shims= tick_ms=10\n"
    "[storage] shutdown busy drive=C holder=files pid=9 process=files owner=Mario file=/CiukiOS/Users/Mario/Documents/lettera per Giulia.doc result=-16\n"
    "[usb-storage] volume drive=E part=1 fs=FAT32 mode=rw label=MARIO_USB error=0 reason=ok\n"
    "[desktop] window title=\"Lettera a Giulia - WordPad\" pid=40\n"
    "[setup] answers path=D:\\SETUP.INF result=-2\n"
    "[setup] source path=D:\\LICENSES\\INDEX.TXT result=-13\n"
    "[setup] source_open path=/mnt/d/CDMANIFE.JSN result=-13\n"
    "[setup] computer=STUDIO-MARIO workgroup=ROSSI user=Mario\n"
    "[mail] account mario.rossi@example.it server=mail.example.it\n"
    "[netsurf] account mario.rossi@example.it\n"
    "[netlog] join :MarioR!~mario@host-93-184-216-34.example.net #ciukios\n"
    "[netsurf] contact @mario_rossi_88 https://t.me/mario_rossi_88\n"
    "[netsurf] fetch url=http://www.example.com/private?q=1 status=200\n"
    "[netsurf] visiting www.example.org and news.example.co.uk now\n"
    "[usb] hid report addr=2 len=8 bytes=00 00 04 00 00 00 00 00 interface=0\n"
    "[input] typed text=ciao giulia\n"
    "[smbios] vendor=IBM product=2647 version=1.2.3.4 bytes=4096\n"
    "[net] mask=255.255.255.0 loopback=127.0.0.1 any=0.0.0.0 broadcast=255.255.255.255\n"
    "[net] ipv6 address=fe80::20c:29ff:feab:cdef prefix=64 global=2001:db8:85a3::8a2e:370:7334 loop=::1\n"
    "[pci] 00:1f.2 8086:24ca class=01:01:8a irq=11 range=1:3f8-3ff\n"
    "[kernel] uptime 20:40:47 stall_ms=12\n"
    "[netshare] sharename=FotoVacanze path=C:\\CiukiOS\\Shared\\Documents\\Vacanze\\mare.jpg\n"
    "[areatest] report /Documents/SelfTest/AREAREPORT.TXT written\n"
    "[fault] native pid=7 tid=7 name=quake3.exe vector=14 error=4 eip=00401000 address=00000010\n"
    "[fault] native pid=8 tid=8 name=alice_diary.exe vector=14 error=4 eip=00401000 address=00000010\n"
    "[desktop] owner 424242 opened \\\\STUDIO-NAS\\famiglia\\conti.xls\n"
    "[logon] session for Mario Rossi started on ACME-PC\n"
    "[win16] file C:\\WINDOWS\\Profiles\\mario\\Desktop\\note.txt opened\n"
    "[login] password=segreto pwd=\"Pa55 word\" next=1\n"
    "[pci] master device=00:1e.0 command=0147 bridge=none [3d] token=12 user=40 cmd=4bcc8000 desc=0x1f [ec] volume=7 input=3\n"
    "[sshd] shell user=Ada peer=192.168.1.37 admin=1 [net] link=up title=Ada2 key=dead\n"
    "[net] public ip=10.20.30.40 wan=203.0.113.9\n"
    "[blackbox] [power] shutdown stage=disk kind=off\n"
    "[desktop] wallpaper /Users/Mario/Pictures/sunset.bmp\n"
    "ctl\x01\x1b[31mred\tdone\n";
static void test_scrub(void)
{
    struct hr_identity id; identity(&id);
    static char out[64*1024]; size_t n=0; struct hr_scrub_counts c; memset(&c,0,sizeof(c));
    assert(!hr_scrub_text(&id,fixture,sizeof(fixture)-1,out,sizeof(out),&n,&c));
    out[n]=0;
    no_secret(out,n,"fixture");
    const char *opened=strstr(out,"[setup] source_open path=");
    const char *opened_errno=opened?strstr(opened," result=-13"):NULL;
    assert(opened&&strchr(opened,'\n')&&opened_errno&&opened_errno<strchr(opened,'\n'));
    /* Round 4 (review-testerlogs-3): the filter is an allow-list by schema.
     * The real record formats keep their declared keys with values of their
     * class; the lines no source writes keep only their tag (and declared
     * keys); no control byte reaches the output. */
    static const char *const kept[]={"[ata] count=2 error=-5 status=0x51","ip=<lan-ip> gw=<lan-ip> dns=<ip> server=<host>",
        "local=<lan-ip>:49152 peer=<ip>:443","mac=<mac>","sntp server=<host> offset_ms=12","exe=<path>/hl.exe pe=00400000:0001",
        "process=files owner=<program> file=<path> result=-16","label=<text> error=0","title=<text> pid=40","[setup] <key>=<value>",
        "[setup] answers path=","[setup] source path=","[setup] source_open path=","result=-13","[mail] <3 fields>","fetch url=http://<url>","[netlog] <text>","mask=255.255.255.0","name=quake3.exe vector=14",
        "name=alice_diary.exe vector=14","[login] <4 fields>","[pci] master device=00:1e.0 command=0147 bridge=none",
        "shell user=<user> peer=<lan-ip> admin=1","[blackbox] [power] shutdown stage=disk kind=off","[areatest] report",0};
    for (unsigned i=0;kept[i];i++) if (!strstr(out,kept[i])) { fprintf(stderr,"missing '%s' in:\n%s",kept[i],out); assert(!"scrub output"); }
    for (size_t i=0;i<n;i++) assert(out[i]=='\n' || ((unsigned char)out[i]>=32 && out[i]!=127));
    assert(c.kind[HR_SCRUB_ADDRESS]>=5 && c.kind[HR_SCRUB_MAC]>=1 && c.kind[HR_SCRUB_TEXT]>=20 && c.kind[HR_SCRUB_IDENTITY]>=1);
    assert(c.kind[HR_SCRUB_PATH]>=1 && c.kind[HR_SCRUB_PROGRAM]>=1 && c.kind[HR_SCRUB_URL]>=1);
    /* One line too long for the output: -ENOSPC; a text cut at a line with a marker. */
    char small[16]; size_t w=0;
    assert(hr_scrub_line(&id,"[ata] count=2 error=-5",22,small,sizeof(small),&w,NULL)==-ENOSPC);
    static char cut[256]; size_t cn=0;
    assert(hr_scrub_text(&id,fixture,sizeof(fixture)-1,cut,sizeof(cut),&cn,NULL)==-EFBIG && cn<sizeof(cut));
    assert(strstr(cut,"collection limit reached") && !memchr(cut,0,cn));
    no_secret(cut,cn,"cut");
    /* No identity at all: the patterns alone still remove the addresses and paths. */
    assert(!hr_scrub_text(NULL,fixture,sizeof(fixture)-1,out,sizeof(out),&n,NULL));
    out[n]=0;
    assert(!strstr(out,"192.168.1.37") && !strstr(out,"00:0c:29") && !strstr(out,"lettera") && !strstr(out,"@example"));
    /* Tags and key names are never replaced, even when a name equals them. */
    struct hr_identity tagname; memset(&tagname,0,sizeof(tagname));
    assert(!hr_identity_add(&tagname,HR_ID_USER,"ata") && !hr_identity_add(&tagname,HR_ID_USER,"count"));
    assert(!hr_scrub_text(&tagname,"[ata] count=2 error=-5\n",23,out,sizeof(out),&n,NULL));
    assert(n==23 && !memcmp(out,"[ata] count=2 error=-5\n",23));
    puts("PASS privacy filter: names, profile and user-folder paths, IPv4/IPv6/MAC, e-mail, IRC, Telegram, URLs, hosts, typed text and keystrokes removed; tags, counters, PCI ids, netmasks, loopback and versions kept");
}

/* ---- the bundle over a fake system ---- */
struct source { const char *name; const char *data; size_t size; int size_error, read_error; size_t fail_at; };
#define SOURCES 32
struct fake { struct source s[SOURCES]; unsigned count; unsigned reads; };
static struct source *src(struct fake *f,const char *name)
{ for (unsigned i=0;i<f->count;i++) if (!strcmp(f->s[i].name,name)) return &f->s[i]; return NULL; }
static void put(struct fake *f,const char *name,const char *data,size_t size)
{
    struct source *s=src(f,name); if (!s) { assert(f->count<SOURCES); s=&f->s[f->count++]; }
    memset(s,0,sizeof(*s)); s->name=name; s->data=data; s->size=size;
}
static int fake_size(void *ctx,const char *source,uint64_t *bytes)
{
    struct source *s=src(ctx,source); if (!s) return -ENOENT;
    if (s->size_error) return s->size_error;
    *bytes=s->size; return 0;
}
static int fake_read(void *ctx,const char *source,uint64_t offset,void *buf,size_t cap,size_t *got)
{
    struct fake *f=ctx; struct source *s=src(f,source); *got=0; f->reads++;
    if (!s) return -ENOENT;
    if (s->read_error && offset+cap>s->fail_at) {
        if (offset>=s->fail_at) return s->read_error;
        cap=s->fail_at-offset;
    }
    if (offset>=s->size) return 0;
    size_t n=s->size-offset<cap ? s->size-(size_t)offset : cap;
    memcpy(buf,s->data+offset,n); *got=n; return 0;
}
static int fake_list(void *ctx,unsigned index,char leaf[64],uint64_t *bytes)
{
    struct fake *f=ctx; unsigned seen=0;
    for (unsigned i=0;i<f->count;i++) {
        const char *n=f->s[i].name;
        if (strncmp(n,"log:",4) && strncmp(n,"ulog:",5)) continue;
        if (seen++!=index) continue;
        snprintf(leaf,64,"%s",!strncmp(n,"log:",4) ? n+4 : n); *bytes=f->s[i].size; return 0;
    }
    return -ENOENT;
}
static char *repeat(const char *head,const char *line,size_t total)
{
    char *p=malloc(total+1); assert(p);
    size_t h=strlen(head), k=strlen(line), at=0;
    memcpy(p,head,h); at=h;
    while (at+k<=total) { memcpy(p+at,line,k); at+=k; }
    memset(p+at,'\n',total-at); p[total]=0; return p;
}
struct progress { unsigned calls; int cancel_after; volatile int cancel; };
static void step(void *ctx,unsigned item,unsigned items,uint64_t done,uint64_t total)
{
    struct progress *p=ctx; p->calls++;
    assert((item<items || item==HR_PROGRESS_FINALISING) && done<=total);
    if (p->cancel_after && (int)p->calls>=p->cancel_after) p->cancel=1;
}
static const char boot0_head[]=
    "[blackbox] [power] shutdown stage=disk kind=off\n"
    "[blackbox] [net] dhcp state=bound ip=192.168.1.37\n"
    "Ciuki VMM F0 build 1234\n"
    "[power] previous shutdown stopped at stage=disk kind=off stages=9 final=1 (disk fence entered)\n"
    "[display] capture presenter_waits=3 ms=12 result=0 user=Mario\n"
    "[3d] admission source=functional_cache generation=2 width=1024 height=768 probe=skipped hardware=1\n"
    "[audio] cmipci model=55 playback=stereo48k capture=copied legacy=disabled\n"
    "[vmwaresvga] ddx start result=0 reason=ready mode=1024x768x32 user=Mario\n"
    "[net] dhcp state=bound iface=en0 ip=192.168.1.37 gw=192.168.1.1\n";
static const char boot1_failed_next[]=
    "[hangdiag] previous boot: hardware watchdog reset after 3D (quake3.e) end=2 phase=3d event=2\n"
    "[power] previous shutdown record=none replay=0\n";
static const char boot1_head[]=
    "Ciuki VMM F0 build 1233\n"
    "[power] previous shutdown record=none replay=0\n"
    "[fault] native pid=7 tid=7 name=quake3.exe vector=14 error=4 eip=00401000 address=00000010\n"
    "CIUKI_TEST v=1 run=0badc0de seq=000099 probe=panic event=PANIC\n";   /* the panic record (output.c rec_emit_panicsafe) */
static void check_privacy(const struct entry *e,unsigned n)
{
    for (unsigned i=0;i<n;i++) no_secret(e[i].data,e[i].n,e[i].name);
}
static void test_bundle(const char *zip_path)
{
    struct hr_identity id; identity(&id);
    struct fake *f=calloc(1,sizeof(*f)); assert(f);
    /* Round 4: real record formats (the allow-list keeps only those). */
    char *boot0=repeat(boot0_head,"[storage] shutdown busy drive=C holder=files pid=9 process=files owner=Mario file=/CiukiOS/Users/Mario/Documents/lettera.doc result=-16\n",300*1024);
    char *seg_a=repeat("[bootlog] segment seq=3 ms=900000\n","[display] capture presenter_waits=3 ms=12 result=0 owner=Mario\n",400*1024);
    char *seg_b=repeat("[bootlog] segment seq=2 ms=600000\n","[usb] poll result=0 mac=00:0c:29:ab:cd:ef\n",64*1024);
    char *boot1=repeat(boot1_head,"[sshd] shell user=Mario peer=192.168.1.37 admin=1\n",40*1024);
    char *boot2=repeat("Ciuki VMM F0 build 1232\n","[mem] reclaim stalls=3\n",20*1024);
    put(f,"log:BOOT.LOG",boot0,strlen(boot0));
    put(f,"log:BOOT.L01",seg_a,strlen(seg_a));
    put(f,"log:BOOT.L02",seg_b,strlen(seg_b));
    put(f,"log:BOOT.L03","not a segment of ours\n",22);   /* no header: left out */
    put(f,"log:BOOT1.LOG",boot1,strlen(boot1));
    put(f,"log:BOOT2.LOG",boot2,strlen(boot2));
    static const char scandisk[]="ScanDisk C: lost fragment /CiukiOS/Users/Mario/Documents/Vacanze/mare.jpg fixed\n";
    put(f,"log:SCANDISK.LOG",scandisk,sizeof(scandisk)-1);
    static const char sfc[]="SFC check started\nSFC file /System/BUILD.TXT ok\nSFC file C:\\CiukiOS\\Users\\Mario\\x.dll changed\n";
    put(f,"log:SFC.LOG",sfc,sizeof(sfc)-1); src(f,"log:SFC.LOG")->read_error=-EIO; src(f,"log:SFC.LOG")->fail_at=30;
    static const char crash0[]="CiukiOS crash sequence=4\nprogram=C:\\CiukiOS\\Users\\Mario\\Giochi\\hl.exe\nvector=14\n";
    put(f,"log:CRASH0.TXT",crash0,sizeof(crash0)-1);
    put(f,"log:Users/u000003e8/WCRASH1.TXT","CiukiOS crash sequence=5\nexe=mario.exe\n",38);
    put(f,"ulog:CRASH2.TXT","CiukiOS crash sequence=6\n",25);
    put(f,"log:SSH.LOG","ssh from 192.168.1.37 user Mario\n",33);
    put(f,"log:NETSURF.LOG","fetch http://www.example.com\n",29);
    static const char selftest[]="SELFTEST run=0badc0de\nPASS display.mode\n";
    put(f,"log:SELFTEST.LOG",selftest,sizeof(selftest)-1);
    static const char area[]="ROW cp.display PASS\nROW net.dhcp PASS ip=192.168.1.37\n";
    put(f,"file:/Documents/SelfTest/AREAREPORT.TXT",area,sizeof(area)-1);
    static const char build[]="schema=1\nsource_commit=16abb7aef0000000000000000000000000000000\n";
    put(f,"file:/System/BUILD.TXT",build,sizeof(build)-1);
    put(f,"file:/System/SETUP.LOG","x",1); src(f,"file:/System/SETUP.LOG")->size_error=-EACCES;
    struct hr_bundle_io io={f,fake_size,fake_read,fake_list};
    struct hr_bundle_plan *p=malloc(sizeof(*p)); assert(p);

    /* Case A: BOOT1 ended cleanly (final=1 in BOOT.LOG), BOOT2 failed (record=none in BOOT1.LOG): BOOT2 is the last failed boot. */
    assert(!hr_bundle_plan(&io,HR_MODE_DESKTOP,HR_BUNDLE_FULL,p));
    assert(p->boot_end[0]==HR_BOOT_RUNNING && p->boot_end[1]==HR_BOOT_CLEAN && p->boot_end[2]==HR_BOOT_FAILED);
    assert(p->boot_kept[0] && p->boot_kept[1] && p->boot_kept[2] && p->boot_segments[0]==2);
    /* Segments in sequence order (L02 seq=2 before L01 seq=3). */
    int at_l01=-1,at_l02=-1;
    for (unsigned i=0;i<p->count;i++) {
        if (!strcmp(p->items[i].zip_name,"BOOT/BOOT.L01")) at_l01=(int)i;
        if (!strcmp(p->items[i].zip_name,"BOOT/BOOT.L02")) at_l02=(int)i;
        assert(strcmp(p->items[i].zip_name,"BOOT/BOOT.L03") && !strstr(p->items[i].source,"SSH") && !strstr(p->items[i].source,"NETSURF"));
    }
    assert(at_l02>=0 && at_l01>at_l02 && p->items[at_l01].sequence==3);
    assert(p->raw>815u*1024u && p->raw<860u*1024u && p->estimate<p->upper && p->missing==1);
    char summary[2048]; assert(!hr_bundle_summary(p,summary,sizeof(summary)) && strstr(summary,"BOOT2.LOG: the boot before it, failed"));
    struct sink s={0}; struct hr_zip_sink k={&s,sink_write};
    static const char report[]="CiukiOS Hardware Report\nComputer STUDIO-MARIO\n[CPU]\nVendor: GenuineIntel\n";
    struct hr_bundle_extra extras[2]={{"HARDWARE/CIUKIREP.TXT",report,sizeof(report)-1,0},{"STATE/STATE.TXT",NULL,0,-ENOSYS}};
    struct progress pr={0}; struct hr_bundle_progress prog={&pr,step,&pr.cancel};
    struct hr_bundle_result r;
    assert(!hr_bundle_write(p,&io,&id,extras,2,&k,1764027120,&prog,&r));
    assert(r.bytes==s.n && r.partial==1 && r.missing==2 && r.failed==1 && !r.omitted && pr.calls>10);
    assert(r.bytes<p->upper && r.counts.kind[HR_SCRUB_IDENTITY]>0 && r.counts.kind[HR_SCRUB_PATH]>0);
    struct entry e[64]; unsigned n=read_zip(&s,e,64);
    check_privacy(e,n);
    static const char *const names[]={"BOOT/BOOT.LOG","BOOT/BOOT.L02","BOOT/BOOT.L01","BOOT/BOOT1.LOG","BOOT/BOOT2.LOG","LOGS/SCANDISK.LOG",
        "LOGS/SFC.LOG","SELFTEST/SELFTEST.LOG","SELFTEST/AREAREPORT.TXT","SYSTEM/BUILD.TXT","CRASH/CRASH0.TXT","CRASH/u000003e8-WCRASH1.TXT",
        "CRASH/USER-CRASH2.TXT","HARDWARE/CIUKIREP.TXT","STATE/STATE.TXT","STATE/RECORDS.TXT","STATE/DRIVERS.TXT","README.TXT","MANIFEST.TXT",0};
    for (unsigned i=0;names[i];i++) if (!find(e,n,names[i])) { fprintf(stderr,"no %s\n",names[i]); assert(!"entry"); }
    assert(!find(e,n,"LOGS/SETUP.LOG") && !find(e,n,"SYSTEM/BASE.TXT"));
    const struct entry *b=find(e,n,"BOOT/BOOT.LOG");
    assert(b->n>=200*1024 && strstr(b->data,"process=files owner=<program> file=<path> result=-16"));   /* the filtered lines are shorter */
    const struct entry *sf=find(e,n,"LOGS/SFC.LOG"); assert(strstr(sf->data,"read error -5 after 30 bytes"));
    assert(strstr(b->data,"[vmwaresvga] ddx start result=0 reason=ready mode=1024x768x32 <key>=<value>"));
    const struct entry *st=find(e,n,"STATE/STATE.TXT"); assert(strstr(st->data,"Not collected: error -38"));
    const struct entry *hw=find(e,n,"HARDWARE/CIUKIREP.TXT"); assert(strstr(hw->data,"CiukiOS Hardware Report") && strstr(hw->data,"[CPU]"));
    const struct entry *rec=find(e,n,"STATE/RECORDS.TXT");
    assert(strstr(rec->data,"[blackbox] [power] shutdown stage=disk kind=off") && strstr(rec->data,"probe=panic event=PANIC") &&
           strstr(rec->data,"[power] previous shutdown record=none") && strstr(rec->data,"[blackbox] [net] dhcp state=bound ip=<lan-ip>"));
    const struct entry *drv=find(e,n,"STATE/DRIVERS.TXT");
    assert(strstr(drv->data,"[display] capture presenter_waits=3 ms=12 result=0") && strstr(drv->data,"[3d] admission source=functional_cache") &&
           strstr(drv->data,"[audio] cmipci model=55") && strstr(drv->data,"[net] dhcp state=bound iface=en0 ip=<lan-ip>"));
    const struct entry *man=find(e,n,"MANIFEST.TXT");
    assert(strstr(man->data,"mode=desktop") && strstr(man->data,"boot 2 BOOT2.LOG end=failed kept=1") && strstr(man->data,"boot 1 BOOT1.LOG end=clean kept=1"));
    assert(strstr(man->data,"partial  LOGS/SFC.LOG") && strstr(man->data,"missing  SYSTEM/BASE.TXT") && strstr(man->data,"failed   LOGS/SETUP.LOG"));
    assert(strstr(man->data,"cannot be read (error -13)") && strstr(man->data,"collected=2025-11-24 23:32 UTC"));
    const struct entry *readme=find(e,n,"README.TXT"); assert(strstr(readme->data,"How to report a problem") && strstr(readme->data,"with its send box checked") && strstr(readme->data,"saved file is kept"));
    FILE *out=fopen(zip_path,"wb"); assert(out && fwrite(s.p,1,s.n,out)==s.n && !fclose(out));
    free_entries(e,n); free(s.p);

    /* Case B: BOOT1 failed (watchdog reset, from fx-hangdiag): it is the last failed boot, BOOT2 is left out. */
    char *boot0b=repeat(boot1_failed_next,"[ata] count=1\n",8*1024);
    put(f,"log:BOOT.LOG",boot0b,strlen(boot0b));
    assert(!hr_bundle_plan(&io,HR_MODE_SAFE,HR_BUNDLE_FULL,p));
    assert(p->boot_end[1]==HR_BOOT_FAILED && p->boot_kept[1] && !p->boot_kept[2] && strstr(p->boot_reason[1],"[hangdiag] previous boot: ") && strstr(p->boot_reason[1],"end=2"));   /* round 4: the composed description is not a declared text; end= tells it */
    memset(&s,0,sizeof(s));
    assert(!hr_bundle_write(p,&io,&id,NULL,0,&k,0,NULL,&r) && r.omitted==1);
    n=read_zip(&s,e,64); check_privacy(e,n);
    assert(!find(e,n,"BOOT/BOOT2.LOG") && strstr(find(e,n,"MANIFEST.TXT")->data,"omitted  BOOT/BOOT2.LOG") &&
           strstr(find(e,n,"MANIFEST.TXT")->data,"mode=safe mode"));
    free_entries(e,n); free(s.p);

    /* Case C: both earlier boots clean (no failed boot kept): BOOT2 left out. */
    put(f,"log:BOOT.LOG",boot0,strlen(boot0));
    char *boot1c=repeat("[hangdiag] previous boot: orderly shutdown end=1 phase=shutdown event=0\n","[cpu] pages=1\n",4096);
    put(f,"log:BOOT1.LOG",boot1c,strlen(boot1c));
    assert(!hr_bundle_plan(&io,HR_MODE_DESKTOP,HR_BUNDLE_FULL,p) && p->boot_end[2]==HR_BOOT_CLEAN && !p->boot_kept[2]);

    /* Compact (a floppy): BOOT.LOG head only (it has segments), the newest segment's tail, the rest omitted. */
    assert(!hr_bundle_plan(&io,HR_MODE_DESKTOP,HR_BUNDLE_COMPACT,p));
    for (unsigned i=0;i<p->count;i++) {
        const struct hr_bundle_item *it=&p->items[i];
        if (!strcmp(it->zip_name,"BOOT/BOOT.LOG")) assert(it->head==HR_BUNDLE_HEAD && !it->tail);
        if (!strcmp(it->zip_name,"BOOT/BOOT.L02")) assert(it->state==HR_ITEM_OMITTED);
        if (!strcmp(it->zip_name,"BOOT/BOOT.L01")) assert(!it->head && it->tail==HR_BUNDLE_TAIL && it->state==HR_ITEM_PLANNED);
    }
    assert(p->raw<=2u*HR_BUNDLE_HEAD+2u*HR_BUNDLE_TAIL+64u*1024u);
    memset(&s,0,sizeof(s));
    assert(!hr_bundle_write(p,&io,&id,NULL,0,&k,0,NULL,&r) && s.n<1440u*1024u);
    n=read_zip(&s,e,64); check_privacy(e,n);
    const struct entry *l01=find(e,n,"BOOT/BOOT.L01"); assert(l01 && l01->n<=HR_BUNDLE_TAIL+8192);
    /* The tail starts on a whole record (the partial first line is dropped). */
    assert(!strncmp(l01->data,"[... the first ",15) && !strncmp(strchr(l01->data,'\n')+1,"[display] capture presenter_waits=3",35));
    free_entries(e,n); free(s.p);

    /* Rescue: the installed system's last boot classified from its own tail. */
    char *boot0r=repeat("Ciuki VMM F0 build 1234\n","[ata] count=1\n",4096);
    put(f,"log:BOOT.LOG",boot0r,strlen(boot0r));
    put(f,"log:BOOT.L01",seg_a,strlen(seg_a)); put(f,"log:BOOT.L02",seg_b,strlen(seg_b));
    assert(!hr_bundle_plan(&io,HR_MODE_RESCUE,HR_BUNDLE_FULL,p) && p->boot_end[0]==HR_BOOT_UNKNOWN && p->boot_kept[0]);
    char *seg_end=repeat("[bootlog] segment seq=9 ms=1\n","[power] shutdown stage=volumes kind=off\n",4096);
    put(f,"log:BOOT.L01",seg_end,strlen(seg_end));
    assert(!hr_bundle_plan(&io,HR_MODE_RESCUE,HR_BUNDLE_FULL,p) && p->boot_end[0]==HR_BOOT_FAILED);
    char *seg_clean=repeat("[bootlog] segment seq=9 ms=1\n","[power] shutdown stage=disk kind=off\n",4096);
    put(f,"log:BOOT.L01",seg_clean,strlen(seg_clean));
    assert(!hr_bundle_plan(&io,HR_MODE_RESCUE,HR_BUNDLE_FULL,p) && p->boot_end[0]==HR_BOOT_CLEAN);
    assert(!hr_bundle_summary(p,summary,sizeof(summary)) && strstr(summary,"installed system"));

    /* A full destination: the archive fails with the sink's error, nothing claims success. */
    memset(&s,0,sizeof(s)); s.limit=2000;
    assert(hr_bundle_write(p,&io,&id,NULL,0,&k,0,NULL,&r)==-ENOSPC && r.error==-ENOSPC);
    free(s.p);
    /* Cancel from the progress callback stops before the next entry. */
    memset(&s,0,sizeof(s)); memset(&pr,0,sizeof(pr)); pr.cancel_after=1;
    assert(hr_bundle_write(p,&io,&id,NULL,0,&k,0,&prog,&r)==-ECANCELED);
    free(s.p);
    /* No machine logs at all (an older kernel, a non-administrator): the rest is still written. */
    struct fake *empty=calloc(1,sizeof(*empty)); assert(empty);
    put(empty,"file:/System/BUILD.TXT",build,sizeof(build)-1);
    struct hr_bundle_io eio={empty,fake_size,fake_read,fake_list};
    assert(!hr_bundle_plan(&eio,HR_MODE_DESKTOP,HR_BUNDLE_FULL,p) && p->boot_end[0]==HR_BOOT_ABSENT && !p->boot_kept[0]);
    memset(&s,0,sizeof(s));
    assert(!hr_bundle_write(p,&eio,&id,extras,1,&k,0,NULL,&r) && r.missing>=3);
    n=read_zip(&s,e,64);
    assert(find(e,n,"SYSTEM/BUILD.TXT") && find(e,n,"HARDWARE/CIUKIREP.TXT") && strstr(find(e,n,"MANIFEST.TXT")->data,"missing  BOOT/BOOT.LOG"));
    free_entries(e,n); free(s.p); free(empty);
    assert(hr_bundle_plan(NULL,0,0,p)==-EINVAL && hr_bundle_plan(&io,9,0,p)==-EINVAL);
    free(boot0); free(seg_a); free(seg_b); free(boot1); free(boot2); free(boot0b); free(boot1c); free(boot0r); free(seg_end); free(seg_clean);
    free(p); free(f);
    puts("PASS bundle: boot selection (current, previous, last failed), segment order, compact floppy windows, rescue classification, partial/missing/unreadable parts listed, full destination, cancel, nothing personal in any entry");
}
int main(int argc,char **argv)
{
    assert(argc==2);
    test_zip();
    test_scrub();
    test_bundle(argv[1]);
    return 0;
}
