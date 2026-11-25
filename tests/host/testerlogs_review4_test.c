/* SPDX-License-Identifier: MIT
 * fx-testerlogs round 4: the reproductions of the third design-conformance
 * review (build/codex/review-testerlogs-3.md, P1 findings 1-7 and the
 * bundle part of finding 9) and the lead's round-4 items, as one
 * table-driven host test: every case prints PASS or FAIL, the exit status
 * is the number of failures. The privacy cases use only hr_scrub_line and
 * hr_bundle_write, so the same file builds against the round-3 sources
 * (where the reproductions fail); round-4-only checks build when
 * HR_BUNDLE_MARKERS exists.
 *
 * With --filter it reads lines on standard input and writes each filtered
 * line (the identity: user "alice", computer "STUDIO", programs ddraw.dll
 * and quake3.exe): tests/host/test_testerlogs.py feeds it the generated
 * fuzz of every schema key. */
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
    static char out[16384]; size_t n=0;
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
static void identity(void)
{
    memset(&names, 0, sizeof(names));
    hr_identity_add(&names, HR_ID_USER, "alice");
    hr_identity_add(&names, HR_ID_COMPUTER, "STUDIO");
#ifdef HR_ID_PROGRAMS
    hr_identity_program(&names, "/Windows/System/ddraw.dll");
    hr_identity_program(&names, "/Games/Quake3/quake3.exe");
#endif
}

/* The review's reproductions as it ran them: no known name at all. */
static void expect_anon(const char *finding, const char *line, const char *const *secrets, const char *const *kept)
{
    static char out[16384]; size_t n=0;
    if (hr_scrub_line(NULL, line, strlen(line), out, sizeof(out)-1, &n, NULL)) n=0;
    out[n]=0;
    int ok=1;
    for (unsigned i=0; secrets && secrets[i]; i++) if (strstr(out, secrets[i])) ok=0;
    for (unsigned i=0; kept && kept[i]; i++) if (!strstr(out, kept[i])) ok=0;
    char what[96]; snprintf(what, sizeof(what), "(no names) %.69s", line);
    verdict(finding, what, ok, out);
}
static void privacy(void)
{
    expect_anon("P1-1", "[console] sectest alice says my password is sunflower", LIST("alice", "password", "sunflower"), NULL);
    expect_anon("P1-2", "[chat] status=sunflower owner=alice", LIST("sunflower", "alice"), NULL);
    expect_anon("P1-3", "[win32] demand pid=7 op=library dll=alice_diary.dll symbol=- ok=1", NULL, LIST("dll=alice_diary.dll symbol=- ok=1")); /* round 5 */
    expect_anon("P1-3", "[win32] symbol=alice@private.example.net", LIST("alice", "private"), NULL);
    expect_anon("P1-4", "[build] version=1.alice.zip", LIST("alice"), NULL);
    expect_anon("P1-4", "[desktop] contact=alice.smith@example.net", LIST("alice", "smith"), NULL);
    expect_anon("P1-5", "[win32] exe=C:\\Windows\\..\\Users\\alice\\Documents\\diary.exe", LIST("alice", "Documents"), NULL);
    identity();
    /* 1: no prefix is trusted; "sectest" output matches its schema like a tag. */
    expect("P1-1", "[console] sectest alice says my password is sunflower", LIST("alice", "password", "sunflower", "says"), LIST("[console] sectest"));
    expect("P1-1", "[console] ciuki-update alice says my password is sunflower", LIST("alice", "password", "sunflower"), LIST("[console] <program output"));
    expect("P1-1", "sectest check=own-profile expect=deny result=-13 verdict=pass", NULL, LIST("check=own-profile expect=deny result=-13 verdict=pass"));
    /* 2: an unknown record keeps only its tag and a field count. */
    expect("P1-2", "[chat] status=sunflower owner=alice", LIST("sunflower", "alice", "status", "owner"), LIST("[chat] <2 fields>"));
    expect("P1-2", "[chat] sunflower", LIST("sunflower"), LIST("[chat] <1 field>"));
    /* Round 5: diagnostic names stay without provenance, while known
     * account names and addresses inside them remain private. */
    expect("P1-3", "[win32] demand pid=7 op=library dll=alice_diary.dll symbol=- ok=1", LIST("alice", "diary"), LIST("dll=<program>.dll", "ok=1"));
    expect("P1-3", "[win32] demand pid=7 op=library dll=alice_diary.dll symbol=AliceSecretExport ok=1", LIST("alice", "Alice", "Secret"), LIST("symbol=<symbol>"));
    expect("P1-3", "[win32] symbol=alice@private.example.net", LIST("alice", "private", "example"), NULL);
    expect("P1-3", "[win32] demand pid=7 op=library dll=ddraw.dll symbol=DirectDrawCreateEx ok=1", NULL,
           LIST("dll=ddraw.dll symbol=DirectDrawCreateEx ok=1"));
    /* 4: no raw-value shortcut: versions by grammar, addresses in any key. */
    expect("P1-4", "[build] version=1.alice.zip", LIST("alice", ".zip"), NULL);
    expect("P1-4", "[desktop] contact=alice.smith@example.net", LIST("alice", "smith", "example"), NULL);
    expect("P1-4", "[netlog] hello boot_id=1 build=1.0-beta.53 boots=3 identity=alice42", LIST("alice"), LIST("build=1.0-beta.53"));
    /* 5: a path is under the roots only after "." and ".." are resolved. */
    expect("P1-5", "[win32] exe=C:\\Windows\\..\\Users\\alice\\Documents\\diary.exe", LIST("alice", "Documents", "Users"), LIST("<path>/diary.exe"));
    expect("P1-5", "[win32] start pid=5 exe=C:\\Windows\\..\\Users\\alice\\Documents\\diary.exe pe=00400000:0001", LIST("alice", "Documents"),
           LIST("exe=<path>/diary.exe pe=00400000:0001"));
    expect("P1-5", "[win32] start pid=5 exe=C:\\Windows\\System\\..\\Command\\cmd.exe pe=00400000:0001", NULL,
           LIST("exe=C:\\Windows\\Command\\cmd.exe"));
    /* 6: every account name of length >= 1 is an identity. */
    struct hr_identity one; memset(&one, 0, sizeof(one));
    verdict("P1-6", "a one-character account name is added", !hr_identity_add(&one, HR_ID_USER, "7") && one.count==1, NULL);
    hr_identity_add(&names, HR_ID_USER, "7");
    expect("P1-6", "[desktop] owner 7 logged on", LIST(" 7 ", "owner", "logged"), LIST("[desktop]"));
    /* Lead item: CiukiOS's own file names stay where a file name is a value. */
    expect("lead", "[storage] shutdown busy drive=C holder=namespace pid=9 process=files owner=files file=BOOT.L01 result=-16", NULL,
           LIST("file=BOOT.L01 result=-16"));
    expect("lead", "[storage] shutdown busy drive=C holder=namespace pid=9 process=files owner=files file=diario.txt result=-16",
           LIST("diario"), LIST("file=<name>.txt result=-16"));
#ifdef HR_BUNDLE_MARKERS
    verdict("lead", "own file names", hr_own_file_name("BOOT.LOG",8) && hr_own_file_name("boot.l07",8) && hr_own_file_name("CIUKIL42.ZIP",12) &&
            hr_own_file_name("CIUK0A1F.TMP",12) && hr_own_file_name("WCRASH3.TXT",11) && !hr_own_file_name("BOOT.LXX",8) &&
            !hr_own_file_name("diario.txt",10), NULL);
    /* Lead item: the Uninstall key's command lines give provenance. */
    struct hr_identity u; memset(&u, 0, sizeof(u));
    int ok=!hr_identity_program_command(&u, "\"C:\\Games\\Worms Armageddon\\WA.exe\" /uninstall") &&
           !hr_identity_program_command(&u, "C:\\Program Files\\Sierra\\Half-Life\\hl.exe,0") &&
           !hr_identity_program_command(&u, "C:\\WINDOWS\\UNINST.EXE -f\"C:\\Games\\X\\DeIsL1.isu\"") &&
           !hr_identity_program_command(&u, "notes.txt") && u.program_count==3 &&
           !strcmp(u.programs[0], "WA.exe") && !strcmp(u.programs[1], "hl.exe") && !strcmp(u.programs[2], "UNINST.EXE");
    verdict("lead", "Uninstall command lines: quoted, icon index, arguments", ok, NULL);
    /* 7: a continuation of a split line keeps its first part's classification. */
    struct hr_scrub_state state={0}; char out[8192]; size_t w=0;
    static char head[4096+16]; memcpy(head, "[console] ", 10); memset(head+10, 'x', 4086); head[4096]=0;
    ok=!hr_scrub_piece(&names, &state, 0, head, 4096, out, sizeof(out), &w, NULL);
    const char *tail="alice says my password is sunflower";
    ok=ok && !hr_scrub_piece(&names, &state, 1, tail, strlen(tail), out, sizeof(out), &w, NULL);
    out[w]=0;
    verdict("P1-7", "the continuation of [console] output is program output", ok && strstr(out, "<program output") && !strstr(out, "alice"), out);
    static char head2[4096+16]; memcpy(head2, "[win32] demand pid=7 op=library dll=ddraw.dll symbol=", 53); memset(head2+53, 'A', 4096-53);
    state=(struct hr_scrub_state){0};
    ok=!hr_scrub_piece(&names, &state, 0, head2, 4096, out, sizeof(out), &w, NULL);
    tail="alice_secret ok=1 note=alice";
    ok=ok && !hr_scrub_piece(&names, &state, 1, tail, strlen(tail), out, sizeof(out), &w, NULL);
    out[w]=0;
    verdict("P1-7", "the continuation of a record is filtered as that record", ok && !strstr(out, "alice"), out);
#endif
}

/* ---- the bundle writer (P1-7) and the plan's capacity (P2-9) ---- */
struct source { const char *name; char *data; size_t size; };
struct fake { struct source s[96]; unsigned count; int list_error_at, list_error; };
static struct source *src(struct fake *f, const char *name)
{ for (unsigned i=0;i<f->count;i++) if (!strcmp(f->s[i].name,name)) return &f->s[i]; return NULL; }
static int fake_size(void *ctx, const char *name, uint64_t *bytes)
{ struct source *s=src(ctx,name); if (!s) return -ENOENT; *bytes=s->size; return 0; }
static int fake_read(void *ctx, const char *name, uint64_t offset, void *buf, size_t cap, size_t *got)
{
    struct source *s=src(ctx,name); *got=0;
    if (!s) return -ENOENT;
    if (offset>=s->size) return 0;
    size_t n=s->size-(size_t)offset<cap ? s->size-(size_t)offset : cap;
    memcpy(buf,s->data+offset,n); *got=n; return 0;
}
static int fake_list(void *ctx, unsigned index, char leaf[64], uint64_t *bytes)
{
    struct fake *f=ctx;
    if (f->list_error && (int)index==f->list_error_at) return f->list_error;
    unsigned seen=0;
    for (unsigned i=0;i<f->count;i++) {
        if (strncmp(f->s[i].name,"log:",4)) continue;
        if (seen++!=index) continue;
        snprintf(leaf,64,"%s",f->s[i].name+4); *bytes=f->s[i].size; return 0;
    }
    return -ENOENT;
}
static void add(struct fake *f, const char *name, const char *data)
{
    char *copy=strdup(data), *n=strdup(name);
    f->s[f->count++]=(struct source){n,copy,strlen(data)};
}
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
static void release(struct fake *f)
{ for (unsigned i=0;i<f->count;i++) { free((char *)f->s[i].name); free(f->s[i].data); } f->count=0; }
static void bundle(void)
{
    static struct fake f; static struct hr_bundle_plan p; struct hr_bundle_result r; struct sink s={0};
    struct hr_bundle_io io={&f,fake_size,fake_read,fake_list};
    struct hr_zip_sink k={&s,sink_write};
    /* P1-7, through the bundle writer: one console line of 4,086 'x' and a
     * secret after the 4,096-byte split. */
    memset(&f,0,sizeof(f));
    char *line=malloc(10+4086+64); memcpy(line,"[console] ",10); memset(line+10,'x',4086);
    strcpy(line+10+4086,"alice says my password is sunflower\n");
    char *boot=malloc(strlen(line)+64); sprintf(boot,"Ciuki VMM F0 build 9\n%s[ata] count=1\n",line);
    add(&f,"log:BOOT.LOG",boot); free(line); free(boot);
    int e=hr_bundle_plan(&io,HR_MODE_DESKTOP,HR_BUNDLE_FULL,&p);
    if (!e) e=hr_bundle_write(&p,&io,&names,NULL,0,&k,0,NULL,&r);
    char *out=e ? NULL : entry(&s,"BOOT/BOOT.LOG");
    verdict("P1-7","a line split for length: no secret in the archive",out && !strstr(out,"alice") && !strstr(out,"sunflower") &&
            strstr(out,"[ata] count=1"),out ? "secret or record missing" : "no BOOT.LOG");
    free(out); free(s.p); s=(struct sink){0}; release(&f);
#ifdef HR_BUNDLE_MARKERS
    /* P2-9: 48 segments and 24 crash reports listed, then -EIO: every crash
     * report is planned or named as omitted, and the listing error is named. */
    memset(&f,0,sizeof(f));
    add(&f,"log:BOOT.LOG","Ciuki VMM F0 build 9\n[ata] count=1\n");
    for (unsigned i=1;i<=48;i++) {
        char name[32], data[64]; snprintf(name,sizeof(name),"log:BOOT.L%02u",i); snprintf(data,sizeof(data),"[bootlog] segment seq=%u ms=5\n[ata] count=1\n",i);
        add(&f,name,data);
    }
    for (unsigned i=0;i<24;i++) { char name[32]; snprintf(name,sizeof(name),"log:CRASH%u.TXT",i); add(&f,name,"CiukiOS crash sequence=1\n"); }
    f.list_error_at=73; f.list_error=-EIO;   /* after the 73 entries */
    e=hr_bundle_plan(&io,HR_MODE_RESCUE,HR_BUNDLE_FULL,&p);
    if (!e) e=hr_bundle_write(&p,&io,&names,NULL,0,&k,0,NULL,&r);
    char *m=e ? NULL : entry(&s,"MANIFEST.TXT");
    unsigned planned=0, named=0;
    for (unsigned i=0;i<p.count;i++) if (!strncmp(p.items[i].zip_name,"CRASH/CRASH",11)) planned++;
    const char *more=m ? strstr(m,"more crash reports not listed") : NULL;
    /* the note is "<N> more crash reports not listed": read N */
    if (more) { const char *d=more-1; while (d>m && *d==' ') d--; while (d>m && d[-1]>='0' && d[-1]<='9') d--; named=(unsigned)strtoul(d,NULL,10); }
    verdict("P2-9","a full plan names every crash report it could not take and the listing error",
            m && strstr(m,"error -5") && planned+named==24 && !p.unrecorded, m);
    free(m); free(s.p); s=(struct sink){0}; release(&f);
#endif
}

int main(int argc, char **argv)
{
    if (argc>1 && !strcmp(argv[1],"--filter")) {
        identity();
        static char line[16384];
        while (fgets(line,sizeof(line),stdin)) {
            size_t n=strlen(line); while (n && (line[n-1]=='\n' || line[n-1]=='\r')) line[--n]=0;
            puts(scrub(line));
        }
        return 0;
    }
    privacy();
    bundle();
    printf("%u of %u review cases failed\n", failures, cases);
    return (int)failures;
}
