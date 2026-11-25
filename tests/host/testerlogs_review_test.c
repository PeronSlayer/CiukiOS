/* SPDX-License-Identifier: MIT
 * fx-testerlogs round 2: the reproductions of the design-conformance review
 * (build/codex/review-testerlogs-1.md, findings 1-5 and 10-12) as one
 * table-driven host test. It uses only the round-1 interface of bundle.h
 * (hr_scrub_line, hr_bundle_plan, hr_bundle_write), so the same file builds
 * against the round-1 sources and shows which findings were open there:
 * every case prints PASS or FAIL and the exit status is the number of
 * failures. Round-2-only checks (protected hardware strings) build only when
 * HR_ID_HARDWARE exists. */
#include "../../apps/hwreport/bundle.h"
#include "../../sdk/libzip/ciukizip.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned failures, cases;
static void verdict(const char *finding, const char *what, int ok, const char *detail)
{
    cases++;
    if (!ok) failures++;
    printf("%s finding %s: %s%s%s\n", ok ? "PASS" : "FAIL", finding, what, detail && !ok ? " -> " : "", detail && !ok ? detail : "");
}
static struct hr_identity names;
static const char *scrub(const struct hr_identity *id, const char *line)
{
    static char out[8192]; size_t n=0;
    if (hr_scrub_line(id, line, strlen(line), out, sizeof(out)-1, &n, NULL)) n=0;
    out[n]=0; return out;
}
/* The line must not contain any of the secrets and must contain every kept string. */
static void expect(const char *finding, const char *line, const char *const *secrets, const char *const *kept)
{
    const char *out=scrub(&names, line);
    int ok=1;
    for (unsigned i=0; secrets && secrets[i]; i++) if (strstr(out, secrets[i])) ok=0;
    for (unsigned i=0; kept && kept[i]; i++) if (!strstr(out, kept[i])) ok=0;
    char what[96]; snprintf(what, sizeof(what), "%.80s", line);
    verdict(finding, what, ok, out);
}
#define LIST(...) ((const char *const []){__VA_ARGS__, NULL})

/* Round 4 (review-testerlogs-3, the filter becomes an allow-list): a line
 * that is not a format the sources write keeps only its tag and declared
 * keys, so the keep lists of the synthetic fixtures below name what round 4
 * keeps; every secrets list is as round 2 wrote it. */
static void privacy(void)
{
    memset(&names, 0, sizeof(names));
    hr_identity_add(&names, HR_ID_USER, "Mario");
    hr_identity_add(&names, HR_ID_USER, "Downloads");     /* an account named like a profile folder */
    hr_identity_add(&names, HR_ID_USER, "IBM");           /* an account named like a hardware vendor */
    hr_identity_add(&names, HR_ID_COMPUTER, "STUDIO");
#ifdef HR_ID_PROGRAMS
    /* Round 3 (review-testerlogs-2 P1-2): file names of programs and modules
     * stay only with provenance; these are under the program roots here. */
    hr_identity_program(&names, "/Games/Quake3/quake3.exe");
    hr_identity_program(&names, "/Windows/System/opengl32.dll");
#endif
    /* 1: console text, Win32 window classes, crash-report program names. */
    expect("1", "[console] Ciao Giulia, la mia password e segreto", LIST("Giulia", "segreto", "Ciao"), LIST("[console]"));
    expect("1", "[blackbox] [console] Cara Anna ti scrivo", LIST("Anna", "Cara"), LIST("[blackbox] [console]"));
    expect("1", "[console] [desktop] start pid=7 result=0", NULL, LIST("[console] [desktop] start pid=7 result=0"));
    expect("1", "[win32] window pid=40 hwnd=00010002 event=show title=\"Lettera\" class=\"AnnaDiaryWindow\"",
           LIST("Lettera", "AnnaDiary"), LIST("pid=40", "event=show"));
    expect("1", "Executable: Lettera_per_Anna.exe", LIST("Lettera", "Anna"), LIST("Executable: ", ".exe"));
    expect("1", "Program: Fattura Bianchi.exe (PID 7, thread 7)", LIST("Fattura", "Bianchi"), LIST("Program: ", "(PID 7, thread 7)"));
    expect("1", "[storage] holder=AnnaBianchi result=-16", LIST("AnnaBianchi"), LIST("result=-16"));
    /* 2: keystrokes and typed numbers. */
    expect("2", "[input] usb key usage=04 set1=01e down=1 addr=2 interface=0", LIST("usage=04", "set1=01e"), LIST("addr=2", "interface=0"));
    expect("2", "[input] usb drop reason=queue type=1 set1=02a value=1 generation=3", LIST("set1=02a"), LIST("reason=queue"));
    expect("2", "[input] ps2 resync reason=parity byte=1e pos=1 held=2a count=3", LIST("byte=1e", "held=2a"), LIST("count=3"));
    expect("2", "[fwdelivery] bda_head=001e bda_tail=0020 mouse_head=1 mouse_tail=1 mouse_lost=0 port60=12 last_status=1c last_byte=9e",
           LIST("last_byte=9e"), LIST("mouse_lost=0"));
    expect("2", "[desktop] edit text=1234 pid=9", LIST("1234"), LIST("pid=9"));
    expect("2", "[login] password=4711 pin=0815 next=1", LIST("4711", "0815"), LIST("[login] <3 fields>"));   /* round 4: no schema for [login] */
    expect("2", "[pci] master device=00:1e.0 command=0147 class=060400", NULL, LIST("device=00:1e.0", "command=0147"));   /* round 4: class= is not a key of this record */
    expect("2", "[optical] media channel=1 unit=0 stage=sense opcode=03 key=05 asc=24 ascq=00", NULL, LIST("key=05", "asc=24"));
    /* 3: path fields, account components. */
    expect("3", "[storage] file=/CiukiOS/Users/Mario/Documents/Tax,Salary.txt result=-5", LIST("Tax", "Salary"), LIST("result=-5", "file=<path>"));   /* round 4: outside the roots, <path> */
    expect("3", "[files] open C:\\CiukiOS\\Users\\Mario\\Documents\\Conto d'Anna (2026).doc", LIST("Conto", "Anna", "2026", "Mario"), LIST("[files]"));   /* round 4: no such format: tag only */
    expect("3", "[files] open C:\\CiukiOS\\Users\\Downloads\\Pictures\\mare.jpg", LIST("Downloads", "mare"), LIST("[files]"));
    expect("3", "[desktop] wallpaper /Users/Downloads/Desktop/x.bmp", LIST("Downloads", "x.bmp"), LIST("[desktop] <text>"));
    expect("3", "[files] copy \"/CiukiOS/Users/Mario/Documents/Lista; spesa.txt\" done=1", LIST("Lista", "spesa"), LIST("[files]"));
    /* 4: address forms. */
    expect("4", "[mail] from \"alice.smith\"@example.com ok=1", LIST("alice", "smith", "example.com"), LIST("[mail] <3 fields>"));
    expect("4", "[mail] to bob.o'neil+tag@private.example.cloud ok=1", LIST("bob", "neil", "private.example", "example.cloud"), LIST("[mail] <"));
    expect("4", "[net] resolve private.example.cloud result=0", LIST("private.example.cloud", "example.cloud"), LIST("[net]"));
    expect("4", "[net] resolve photos.example.photography ok=1", LIST("photos.example"), LIST("[net]"));
    expect("4", "[net] peer=2001:db8:1234:5678:abcd:ef01:192.0.2.1 port=443", LIST("2001:db8", "1234:5678", "ef01", "192.0.2.1"), LIST("port=443"));
    expect("4", "[net] mapped ::ffff:192.168.1.2 port=80", LIST("ffff", "192.168.1.2"), LIST("port=80"));
    expect("4", "[net] link 000c.29ab.cdef up", LIST("000c.29ab", "cdef"), LIST("[net]"));
    expect("4", "[netsurf] relay bob@[192.168.1.5] ok", LIST("bob", "192.168.1.5"), LIST("[netsurf]"));   /* round 3: a CiukiOS tag (P1-1) */
    /* Round 4: this line is no [pci] format: only its tag stays. */
    expect("4", "[pci] 00:1f.2 8086:24ca class=01:01:8a irq=11 version=1.2.3.4 opengl32.dll BOOT.L01 quake3.exe uptime 20:40:47", NULL,
           LIST("[pci]"));
#ifdef HR_ID_PROGRAMS
    expect("4", "[pci] mapped opengl32.dll for quake3.exe", NULL, LIST("[pci]"));   /* round 4: no such [pci] format */
#endif
    /* 5: a known name never replaces a hardware vendor/product/model field. */
    expect("5", "[smbios] version=2.3 vendor=\"IBM\" product=\"2647LG4\" version=\"1.0\" type1=1", NULL, LIST("vendor=\"IBM\"", "product=\"2647LG4\""));
    expect("5", "[usb-storage] inquiry addr=2 type=00 vendor=\"IBM\" product=\"STUDIO Flash\" rev=\"1.00\"", NULL, LIST("vendor=\"IBM\"", "product=\"STUDIO Flash\""));
    expect("5", "[desktop] owner IBM logged in", LIST("IBM"), LIST("[desktop]"));
#ifdef HR_ID_HARDWARE
    /* Round 2, beyond the review: a name inside a word, control bytes in a hardware value. */
    expect("1", "[desktop] launch MarioGame and SuperMario64 now", LIST("Mario"), LIST("[desktop]"));
    expect("1", "[storage] owner=mario_rossi holder=mario2 result=0", LIST("mario"), LIST("result=0"));
    expect("1", "[desktop] marker set by mariolina", LIST("mariolina"), LIST("[desktop]"));   /* round 4: prose of no fixed text */
    expect("5", "[audio] name=AD1881A\x01x codec=1", LIST("\x01"), LIST("codec=1"));
    hr_identity_protect(&names, "IBM");
    expect("5", "Vendor: IBM", NULL, LIST("Vendor: IBM"));
    expect("5", "BIOS vendor: IBM", NULL, LIST("BIOS vendor: IBM"));
    expect("5", "Owner: IBM Rossi", LIST("IBM"), NULL);
    expect("5", "Owner: IBM", LIST("IBM"), NULL);          /* not a hardware label (round 4: no schema text) */
    expect("5", "Produttore: IBM", NULL, LIST("Produttore: IBM"));          /* the Italian report */
#endif
    /* fx-hwhook: generated JSON has the same hardware policy as tagged
     * records, while free text still loses personal data. */
    expect("hwhook", "\"smbios\":{\"vendor\":\"IBM\",\"product\":\"Board\",\"owner\":\"IBM\"},",
           LIST("\"owner\":\"IBM\""), LIST("\"vendor\":\"IBM\"", "\"<key>\":\"<value>\""));
    hr_identity_add(&names,HR_ID_USER,"ffff");
    hr_identity_add(&names,HR_ID_USER,"pci");
    expect("hwhook", "{\"id\":1,\"bus\":\"pci\",\"vendor\":\"5333\",\"device\":\"ffff\",\"name\":\"IBM\",\"binding\":\"owner Mario ip=10.0.0.7\"},",
           LIST("Mario","10.0.0.7"), LIST("\"bus\":\"pci\"", "\"device\":\"ffff\"", "\"name\":\"IBM\"", "\"binding\":\"<text>\""));
    expect("hwhook", "{\"id\":1,\"kind\":\"device\",\"reason\":\"/Users/Mario/Documents/tax.txt\"}",
           LIST("Mario","tax"), LIST("\"reason\":\"<text>\""));
    /* A borrowed line has no terminating NUL, as in bundle.c line_out(). */
    const char bounded[]={'{','"','i','d','"',':','1','}'};
    char output[64]; size_t length=0;
    verdict("hwhook","bounded JSON line",!hr_scrub_line(&names,bounded,sizeof(bounded),output,sizeof(output),&length,NULL) &&
            length==sizeof(bounded) && !memcmp(output,bounded,length),NULL);

}

/* ---- bundle failure paths (10-12) ---- */
struct source { const char *name, *data; size_t size, served; int read_error, size_error; int header_error; int cancel_at_read; };
struct fake { struct source s[16]; unsigned count; volatile int *cancel; };
static struct source *src(struct fake *f, const char *name)
{ for (unsigned i=0;i<f->count;i++) if (!strcmp(f->s[i].name,name)) return &f->s[i]; return NULL; }
static int fake_size(void *ctx, const char *name, uint64_t *bytes)
{ struct source *s=src(ctx,name); if (!s) return -ENOENT; if (s->size_error) return s->size_error; *bytes=s->size; return 0; }
static int fake_read(void *ctx, const char *name, uint64_t offset, void *buf, size_t cap, size_t *got)
{
    struct fake *f=ctx; struct source *s=src(f,name); *got=0;
    if (!s) return -ENOENT;
    if (s->header_error && offset==0 && cap<=64) return s->header_error;     /* the plan's header probe */
    if (s->cancel_at_read && f->cancel) *f->cancel=1;                          /* the tester presses Cancel meanwhile */
    size_t have=s->served ? s->served : s->size;                               /* served < size: EOF early */
    if (offset>=have) return 0;
    size_t n=have-(size_t)offset<cap ? have-(size_t)offset : cap;
    memcpy(buf,s->data+offset,n); *got=n; return 0;
}
static int fake_list(void *ctx, unsigned index, char leaf[64], uint64_t *bytes)
{
    struct fake *f=ctx; unsigned seen=0;
    for (unsigned i=0;i<f->count;i++) {
        if (strncmp(f->s[i].name,"log:",4)) continue;
        if (seen++!=index) continue;
        snprintf(leaf,64,"%s",f->s[i].name+4); *bytes=f->s[i].size; return 0;
    }
    return -ENOENT;
}
static void add(struct fake *f, const char *name, const char *data)
{ f->s[f->count++]=(struct source){.name=name,.data=data,.size=strlen(data)}; }
struct sink { char *p; size_t n; };
static int sink_write(void *ctx, const void *data, size_t n)
{ struct sink *s=ctx; char *p=realloc(s->p,s->n+n); if (!p) return -ENOMEM; s->p=p; memcpy(p+s->n,data,n); s->n+=n; return 0; }
static char *entry(const struct sink *s, const char *name)
{
    ciukizip *z=NULL; if (ciukizip_open_mem(&z,s->p,s->n,NULL)!=CIUKIZIP_OK) return NULL;
    ciukizip_entry e; char *out=NULL;
    if (ciukizip_locate(z,name,1,&e)==CIUKIZIP_OK) {
        out=malloc(e.uncompressed_size+1); size_t got=0;
        if (out && ciukizip_extract(z,NULL,out,e.uncompressed_size+1,&got)==CIUKIZIP_OK) out[got]=0; else { free(out); out=NULL; }
    }
    ciukizip_close(z); return out;
}
static void bundle(void)
{
    static struct fake f; static struct hr_bundle_plan p; struct hr_bundle_result r;
    /* 10: a boot-log segment whose header cannot be read is kept and reported. */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","Ciuki VMM F0 build 9\n[ata] count=1\n");
    add(&f,"log:BOOT.L01","[bootlog] segment seq=1 ms=5\n[ata] count=2\n");
    add(&f,"log:BOOT.L02","[bootlog] segment seq=2 ms=9\n[ata] count=3\n");
    src(&f,"log:BOOT.L02")->header_error=-EIO;
    struct hr_bundle_io io={&f,fake_size,fake_read,fake_list};
    struct sink s={0}; struct hr_zip_sink k={&s,sink_write};
    int e=hr_bundle_plan(&io,HR_MODE_DESKTOP,HR_BUNDLE_FULL,&p);
    e=e ? e : hr_bundle_write(&p,&io,NULL,NULL,0,&k,0,NULL,&r);
    char *m=e ? NULL : entry(&s,"MANIFEST.TXT");
    verdict("10","unreadable segment header listed as failed in MANIFEST.TXT",m && strstr(m,"BOOT.L02") && strstr(m,"error -5") && r.failed+r.partial>=1,m);
    free(m); free(s.p); s=(struct sink){0};
    /* 11: a source that ends before its planned size is partial, with the marker. */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","Ciuki VMM F0 build 9\n[ata] count=1\n");
    add(&f,"log:SCANDISK.LOG","ABCDEFGHIJKLM"); src(&f,"log:SCANDISK.LOG")->served=6;
    e=hr_bundle_plan(&io,HR_MODE_DESKTOP,HR_BUNDLE_FULL,&p);
    e=e ? e : hr_bundle_write(&p,&io,NULL,NULL,0,&k,0,NULL,&r);
    m=e ? NULL : entry(&s,"MANIFEST.TXT"); char *log=e ? NULL : entry(&s,"LOGS/SCANDISK.LOG");
    verdict("11","EOF before the planned size reported as partial with a marker",
            m && log && strstr(m,"partial  LOGS/SCANDISK.LOG") && r.partial==1 && strstr(log,"ABCDEF") && strstr(log,"missing"),m);
    free(m); free(log); free(s.p); s=(struct sink){0};
    /* 12: Cancel pressed while the last source is read stops before publication. */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","Ciuki VMM F0 build 9\n[ata] count=1\n");
    add(&f,"log:CRASH0.TXT","CiukiOS crash sequence=1\nPID: 7 TID: 7\n"); src(&f,"log:CRASH0.TXT")->cancel_at_read=1;
    volatile int cancel=0; f.cancel=&cancel;
    struct hr_bundle_progress prog={NULL,NULL,&cancel};
    e=hr_bundle_plan(&io,HR_MODE_DESKTOP,HR_BUNDLE_FULL,&p);
    int last=-1; for (unsigned i=0;i<p.count;i++) if (p.items[i].state==HR_ITEM_PLANNED) last=(int)i;
    int crash_last=last>=0 && !strcmp(p.items[last].source,"log:CRASH0.TXT");
    e=e ? e : hr_bundle_write(&p,&io,NULL,NULL,0,&k,0,&prog,&r);
    verdict("12","Cancel during the last source returns ECANCELED",crash_last && e==-ECANCELED && r.error==-ECANCELED,crash_last ? "archive completed" : "fixture order");
    free(s.p);
}
int main(void)
{
    privacy();
    bundle();
    printf("%u of %u review cases failed\n",failures,cases);
    return (int)failures;
}
