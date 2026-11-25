/* SPDX-License-Identifier: MIT
 * fx-testerlogs round 3: the reproductions of the second design-conformance
 * review (build/codex/review-testerlogs-2.md: P1-1 to P1-5 and the bundle
 * parts of P2-8, P2-9 and P2-10), plus the round-3 class audit ("audit":
 * the per-user folders Windows 98 keeps in the Windows folder, Resource Kit
 * ch. 7), as one table-driven host test. Like the
 * round-2 file (testerlogs_review_test.c) it uses only the interface the
 * round-2 sources already have (hr_scrub_line, hr_identity_add,
 * hr_identity_protect, hr_bundle_plan, hr_bundle_write), so the same file
 * builds against those sources and shows which findings were open there:
 * every case prints PASS or FAIL and the exit status is the number of
 * failures. Checks of the round-3 interface (programs with provenance,
 * hr_identity_protect_report, hr_bundle_plan_failed, the ownership ledger)
 * build only when HR_ID_PROGRAMS exists. */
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
    printf("%s %s: %s%s%s\n", ok ? "PASS" : "FAIL", finding, what, detail && !ok ? " -> " : "", detail && !ok ? detail : "");
}
static struct hr_identity names;
static const char *scrub(const char *line)
{
    static char out[8192]; size_t n=0;
    if (hr_scrub_line(&names, line, strlen(line), out, sizeof(out)-1, &n, NULL)) n=0;
    out[n]=0; return out;
}
/* The line must not contain any of the secrets and must contain every kept string. */
static void expect(const char *finding, const char *line, const char *const *secrets, const char *const *kept)
{
    const char *out=scrub(line);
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
 * keeps. Round 5 updates the program-name expectations; the personal-data
 * cases keep their account, path, address and free-text checks. */
static void privacy(void)
{
    memset(&names, 0, sizeof(names));
    hr_identity_add(&names, HR_ID_USER, "Mario");
    hr_identity_add(&names, HR_ID_COMPUTER, "STUDIO");
#ifdef HR_ID_PROGRAMS
    /* What the collector finds under the program roots on a tester's machine. */
    hr_identity_program(&names, "/Program Files/Valve/hl.exe");
    hr_identity_program(&names, "quake3.exe");
    hr_identity_program(&names, "/Programs/desktop");
    hr_identity_program(&names, "/Windows/System/opengl32.dll");
#endif
    /* P1-1: only the tags of CiukiOS components keep their prose. */
    expect("P1-1", "[console] [chat] alice says my password is sunflower", LIST("alice", "password", "sunflower"), LIST("[console] <program output"));
    expect("P1-1", "[user 97] [chat] alice says my password is sunflower", LIST("alice", "sunflower"), LIST("[user 97] <program output"));
    expect("P1-1", "[blackbox] [console] [notes] alice sunflower", LIST("alice", "sunflower"), LIST("[blackbox] [console]"));
    expect("P1-1", "[chat] alice says my password is sunflower", LIST("alice", "password", "sunflower"), LIST("[chat]"));
    expect("P1-1", "[chat] [desktop] alice says sunflower", LIST("alice", "sunflower"), NULL);
    expect("P1-1", "[desktop] launch [chat] alice sunflower", LIST("alice", "sunflower"), LIST("[desktop]"));
    expect("P1-1", "[mail] count=3 result=0 bob says hi", LIST("bob", "says"), LIST("[mail] <5 fields>"));   /* round 4: no schema for [mail] */
    expect("P1-1", "[console] [desktop] start pid=7 result=0", NULL, LIST("[console] [desktop] start pid=7 result=0"));
    expect("P1-1", "[ata3] fault unit=0 command=c8 status=51", NULL, LIST("[ata3] fault unit=0 command=c8 status=51"));
    /* Round 5 supersedes P1-2: program names do not need provenance.
     * Known account identities (Mario below) still remain private. */
    expect("P1-2", "Executable: alice_diary.exe", NULL, LIST("Executable: alice_diary.exe"));
    expect("P1-2", "Program: alice_diary.exe (PID 7, thread 7)", NULL, LIST("Program: alice_diary.exe (PID 7, thread 7)"));
    expect("P1-2", "Module: alice_diary.exe + 00001234", NULL, LIST("Module: alice_diary.exe + 00001234"));
    expect("P1-2", "[win32] start pid=5 exe=alice_diary.exe pe=00400000:0001", NULL, LIST("exe=alice_diary.exe pe=00400000:0001"));
    expect("P1-2", "[win32] crash pid=5 tid=5 code=c0000005 module=alice_diary.exe+00001234 eip=00401234", NULL, LIST("module=alice_diary.exe+00001234"));
    expect("P1-2", "[fault] native pid=7 tid=7 name=alice_diary vector=14 error=4", NULL, LIST("name=alice_diary vector=14"));
    expect("P1-2", "[cpu] task=alice_di#2 busy_ms=3 top=alice_diary.exe", NULL, LIST("[cpu] task=alice_di#2", "top=alice_diary.exe"));   /* round 4: the real form is task=%s#%u */   /* round 4: busy_ms is no [cpu] key */
    expect("P1-2", "[desktop] launch alice_diary.exe now", LIST("alice"), LIST("[desktop]"));
    expect("P1-2", "[storage] holder=files task=storage-writer busy_ms=3", NULL, LIST("task=storage-writer"));
    expect("P1-2", "[cpu] task=usb-00:1d.0#3 busy_ms=1 top=usb-alice.exe", NULL, LIST("task=usb-00:1d.0#3", "top=usb-alice.exe"));
    expect("P1-2", "[desktop] start app=Diario Segreto pid=12", NULL, LIST("app=Diario Segreto pid=12"));
    expect("P1-2", "[win32] start pid=5 exe=C:\\Program Files\\Valve\\hl.exe pe=1", NULL, LIST("exe=C:\\Program Files\\Valve\\hl.exe"));
#ifdef HR_ID_PROGRAMS
    expect("P1-2", "Executable: hl.exe", NULL, LIST("Executable: hl.exe"));
    expect("P1-2", "[cpu] task=quake3.e#4 busy_ms=3 top=desktop", NULL, LIST("task=quake3.e#4", "top=desktop"));
    expect("P1-2", "[desktop] launch quake3.exe with opengl32.dll", NULL, LIST("[desktop]"));   /* round 4: no such [desktop] format */
    expect("P1-2", "Executable: MarioKart.exe", LIST("Mario"), LIST("Executable: <program>.exe"));
#endif
    /* P1-3: personal fields have no numeric exception; numeric names stay known. */
    expect("P1-3", "[login] user=123456 password=0 text=0", LIST("123456", "password=0", "text=0"), LIST("[login] <3 fields>"));
    expect("P1-3", "[logon] user=4711 account=0 nick=- result=0", LIST("4711", "account=0", "nick=-"), LIST("result=0"));
    hr_identity_add(&names, HR_ID_USER, "123456");
    hr_identity_add(&names, HR_ID_COMPUTER, "7781");
    expect("P1-3", "[desktop] owner 123456 logged on at 7781", LIST("123456", "7781"), LIST("[desktop]"));
    /* P1-4: host names of any valid form, everywhere. */
    expect("P1-4", "[net] resolver alice.zip", LIST("alice"), LIST("[net] resolver <text>"));
    expect("P1-4", "[files] open alice.zip", LIST("alice"), LIST("[files]"));
    expect("P1-4", "[desktop] fetched example.com page", LIST("example.com"), LIST("[desktop]"));
    expect("P1-4", "[desktop] resolver photos.mov", LIST("photos.mov"), NULL);
    expect("P1-4", "[areatest] check games.worms result=pass", NULL, LIST("games.worms"));
    expect("P1-4", "[files] save file=BOOT.LOG path=/Games/Worms/WA.EXE", NULL, LIST("path=/Games/Worms/WA.EXE"));
    /* P1-5: UNC computer and share names. */
    expect("P1-5", "[files] open \\\\alice-pc\\photos\\secret.txt", LIST("alice", "photos", "secret"), LIST("[files]"));
    expect("P1-5", "[files] open //alice-pc/photos/2026/secret.txt now", LIST("alice", "photos", "secret", "2026"), LIST("[files]"));
    expect("P1-5", "[netshare] map path=\\\\nas\\famiglia result=0", LIST("nas", "famiglia"), LIST("[netshare]"));
    expect("P1-5", "[win32] open \\\\.\\PhysicalDrive0 result=0", NULL, LIST("result=0"));
    expect("P1-5", "[win32] open \\\\?\\UNC\\alice-pc\\photos\\secret.txt result=0", LIST("alice", "photos", "secret"), LIST("result=0"));
    expect("P1-5", "[win32] open \\\\?\\C:\\CiukiOS\\Users\\Mario\\Documents\\x.doc result=0", LIST("Mario"), LIST("result=0"));
    expect("P1-5", "[files] open \\\\fe80::1\\photos\\x.jpg", LIST("photos", "fe80"), LIST("[files]"));
    /* The same class: link addresses of the network records (IPX node = MAC). */
    expect("P1-5", "[dos-ipx] vm=1 gen=2 event=tx count=3 src=000c29abcdef dst=00a0c9123456", LIST("000c29abcdef", "00a0c9123456"), LIST("event=tx count=3"));
    expect("P1-5", "[net] ipx peer 00000001.000c29abcdef:4000 up", LIST("000c29abcdef"), LIST("[net]"));
    /* Class audit (round 3): the per-user folders Windows 98 keeps in the
     * Windows folder itself (Resource Kit ch. 7 and ch. 5) are user folders,
     * not program files; the system files beside them stay. */
    expect("audit", "[win32] open C:\\WINDOWS\\Desktop\\lettera_banca.doc result=0", LIST("lettera"), LIST("result=0"));
    expect("audit", "[win32] open C:\\WINDOWS\\Recent\\Estratto conto.lnk result=0", LIST("Estratto"), LIST("result=0"));
    expect("audit", "[win32] open C:\\WINDOWS\\Cookies\\rossi@example[1].txt result=0", LIST("rossi", "example"), LIST("result=0"));
    expect("audit", "[win32] open C:\\WINDOWS\\Start Menu\\Programs\\Diario segreto.lnk result=0", LIST("Diario"), LIST("[win32]"));
    expect("audit", "[win32] open C:\\WINDOWS\\TEMP\\Preventivo Rossi.tmp result=0", LIST("Preventivo", "Rossi"), LIST("result=0"));
    expect("audit", "[desktop] open /Windows/Desktop/foto_mare.jpg", LIST("foto_mare"), LIST("[desktop]"));
    expect("audit", "[win32] load C:\\WINDOWS\\SYSTEM\\KERNEL32.DLL result=0", NULL, LIST("[win32]", "result=0"));
#ifdef HR_ID_PROGRAMS
    verdict("audit", "the program walks skip per-user folders", hr_program_folder_skip("Desktop") && hr_program_folder_skip("PROFILES") &&
            hr_program_folder_skip("Temporary Internet Files") && !hr_program_folder_skip("SYSTEM") && !hr_program_folder_skip("Valve"), NULL);
#endif
#ifdef HR_ID_PROGRAMS
    /* P2-6 (the filter side): the hardware values of a generated report. */
    struct hr_identity *report=calloc(1,sizeof(*report));
    hr_identity_add(report, HR_ID_USER, "IBM");
    static const char text[]="CiukiOS Hardware Report\n[CPU]\nVendor: GenuineIntel\n\n[SMBIOS]\nVendor: IBM\nBIOS vendor: IBM\n\n[PCI devices]\nName: IBM\n";
    int ok=report && !hr_identity_protect_report(report, text, sizeof(text)-1) && report->hardware_count==2;
    char out[256]; size_t n=0;
    ok=ok && !hr_scrub_line(report, "Vendor: IBM", 11, out, sizeof(out), &n, NULL) && n==11 && !memcmp(out, "Vendor: IBM", 11);
    ok=ok && !hr_scrub_line(report, "Owner: IBM", 10, out, sizeof(out), &n, NULL) && n>=3 && n<sizeof(out) && (out[n]=0, !strstr(out, "IBM"));   /* round 4: no schema text */
    verdict("P2-6", "report hardware values protected, other labels filtered", ok, NULL);
    free(report);
    /* The installed-programs ledger (apps/control/programs_owned.inc layout). */
    static unsigned char own[600+2*272];
    memset(own, 0, sizeof(own)); memcpy(own, "CIUKOWN1", 8); own[596]=2;
    snprintf((char *)own+600, 260, "/mnt/e/Custom/Example/APP.EXE"); snprintf((char *)own+600+272, 260, "/mnt/e/Custom/readme.txt");
    struct hr_identity *ledger=calloc(1,sizeof(*ledger));
    ok=ledger && !hr_identity_programs_own(ledger, own, sizeof(own)) && ledger->program_count==1 && !strcmp(ledger->programs[0], "APP.EXE") &&
       hr_identity_programs_own(ledger, own, 100)==-EINVAL && hr_program_file("hl.exe") && hr_program_file("desktop") && !hr_program_file("a.txt");
    verdict("P1-2", "installed-programs ledger record read, program files only", ok, NULL);
    free(ledger);
#endif
}

/* ---- bundle (P2-8, P2-9, P2-10) ---- */
struct source { const char *name, *data; size_t size; int size_error, read_error; int list_bytes_zero; };
struct fake { struct source s[16]; unsigned count; int list_error_at; int list_error; };
static struct source *src(struct fake *f, const char *name)
{ for (unsigned i=0;i<f->count;i++) if (!strcmp(f->s[i].name,name)) return &f->s[i]; return NULL; }
static int fake_size(void *ctx, const char *name, uint64_t *bytes)
{ struct source *s=src(ctx,name); if (!s) return -ENOENT; if (s->size_error) return s->size_error; *bytes=s->size; return 0; }
static int fake_read(void *ctx, const char *name, uint64_t offset, void *buf, size_t cap, size_t *got)
{
    struct source *s=src(ctx,name); *got=0;
    if (!s) return -ENOENT;
    if (s->read_error) return s->read_error;
    if (offset>=s->size) return 0;
    size_t n=s->size-(size_t)offset<cap ? s->size-(size_t)offset : cap;
    memcpy(buf,s->data+offset,n); *got=n; return 0;
}
static int fake_list(void *ctx, unsigned index, char leaf[64], uint64_t *bytes)
{
    struct fake *f=ctx; unsigned seen=0;
    if (f->list_error && (int)index==f->list_error_at) return f->list_error;
    for (unsigned i=0;i<f->count;i++) {
        if (strncmp(f->s[i].name,"log:",4)) continue;
        if (seen++!=index) continue;
        snprintf(leaf,64,"%s",f->s[i].name+4); *bytes=f->s[i].list_bytes_zero ? 0 : f->s[i].size; return 0;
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
static int run(struct fake *f, struct hr_bundle_plan *p, struct sink *s, struct hr_bundle_result *r, unsigned mode)
{
    struct hr_bundle_io io={f,fake_size,fake_read,fake_list};
    struct hr_zip_sink k={s,sink_write};
    int e=hr_bundle_plan(&io,mode,HR_BUNDLE_FULL,p);
    return e ? e : hr_bundle_write(p,&io,NULL,NULL,0,&k,0,NULL,r);
}
static void bundle(void)
{
    static struct fake f; static struct hr_bundle_plan p; struct hr_bundle_result r; struct sink s={0};
    /* P2-8: a listed crash report that cannot be read (the Rescue adapter
     * listed it with size 0) is failed with its error, never "ok size=0". */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","Ciuki VMM F0 build 9\n[ata] count=1\n");
    add(&f,"log:CRASH0.TXT","CiukiOS crash sequence=1\n");
    struct source *c=src(&f,"log:CRASH0.TXT"); c->size_error=-EIO; c->read_error=-EIO; c->list_bytes_zero=1;
    int e=run(&f,&p,&s,&r,HR_MODE_RESCUE);
    char *m=e ? NULL : entry(&s,"MANIFEST.TXT");
    verdict("P2-8","unreadable crash report failed with its error in MANIFEST.TXT",
            m && strstr(m,"failed   CRASH/CRASH0.TXT") && strstr(m,"error -5") && !strstr(m,"ok       CRASH/CRASH0.TXT") && r.failed>=1,m);
    free(m); free(s.p); s=(struct sink){0};
    /* P2-9: BOOT.LOG unreadable, BOOT.L01 readable: the segment is collected. */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","x"); src(&f,"log:BOOT.LOG")->size_error=-EIO; src(&f,"log:BOOT.LOG")->read_error=-EIO;
    add(&f,"log:BOOT.L01","[bootlog] segment seq=1 ms=5\n[display] recovery step=hardware-reset result=0\n[power] shutdown stage=disk kind=off\n");
    e=run(&f,&p,&s,&r,HR_MODE_RESCUE);
    m=e ? NULL : entry(&s,"MANIFEST.TXT"); char *seg=e ? NULL : entry(&s,"BOOT/BOOT.L01");
    verdict("P2-9","readable segment of an unreadable BOOT.LOG collected",
            m && seg && strstr(seg,"[display] recovery step=hardware-reset result=0") && strstr(m,"failed   BOOT/BOOT.LOG") && strstr(m,"ok       BOOT/BOOT.L01") &&
            strstr(m,"boot 0 BOOT.LOG end=clean kept=1"),m);
    free(m); free(seg); free(s.p); s=(struct sink){0};
    /* P2-10 (the plan's own listing): a listing error is named, not dropped. */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","Ciuki VMM F0 build 9\n[ata] count=1\n");
    add(&f,"log:CRASH0.TXT","CiukiOS crash sequence=1\n");
    f.list_error_at=1; f.list_error=-EIO;
    e=run(&f,&p,&s,&r,HR_MODE_DESKTOP);
    m=e ? NULL : entry(&s,"MANIFEST.TXT");
    verdict("P2-10","a failed LOGS listing named in MANIFEST.TXT",m && strstr(m,"dir:log:") && strstr(m,"error -5") && r.failed>=1,m);
    free(m); free(s.p); s=(struct sink){0};
#ifdef HR_ID_PROGRAMS
    /* P2-10 (an adapter's enumeration): hr_bundle_plan_failed. */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","Ciuki VMM F0 build 9\n[ata] count=1\n");
    struct hr_bundle_io io={&f,fake_size,fake_read,fake_list};
    struct hr_zip_sink k={&s,sink_write};
    e=hr_bundle_plan(&io,HR_MODE_RESCUE,HR_BUNDLE_FULL,&p);
    e=e ? e : hr_bundle_plan_failed(&p,"CRASH/","dir:profiles:CiukiOS/Users",-EIO,NULL);
    e=e ? e : hr_bundle_plan_failed(&p,"CRASH/","dir:profiles",0,"3 more profiles not listed");
    e=e ? e : hr_bundle_write(&p,&io,NULL,NULL,0,&k,0,NULL,&r);
    m=e ? NULL : entry(&s,"MANIFEST.TXT");
    verdict("P2-10","adapter enumeration failures and limits in MANIFEST.TXT",m && strstr(m,"failed   CRASH/") && strstr(m,"dir:profiles:CiukiOS/Users") &&
            strstr(m,"cannot be listed (error -5)") && strstr(m,"omitted  CRASH/") && strstr(m,"3 more profiles not listed") && r.failed==1 && r.omitted==1,m);
    free(m); free(s.p);
#endif
}
int main(void)
{
    privacy();
    bundle();
    printf("%u of %u review cases failed\n",failures,cases);
    return (int)failures;
}
