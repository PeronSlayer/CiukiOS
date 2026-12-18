/* SPDX-License-Identifier: MIT
 * fx-testerlogs: the log collection plan and the ZIP it writes (bundle.h).
 *
 * Windows 98 model (Resource Kit, ch. 27 "Troubleshooting Tools", Table
 * 27.1, build/rskt/wrkc27_2.htm): System Information saves a snapshot of the
 * hardware, devices and drivers (File > Save), Dr. Watson keeps one log per
 * application fault (\Windows\Drwatson\*.wlg) and the Windows Report Tool
 * gathers both for a support provider. "Logged (\Bootlog.txt)" keeps the
 * startup records (ch. 5 "System Startup Files", wrkc05_4.htm; ch. 27
 * "Troubleshooting Procedures", wrkc27_3.htm). CiukiOS gathers the same
 * classes into one saved archive. This builder has no network operations;
 * the open collector owns upload consent and transfer (fx-logupload). */
#include "bundle.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fold(int c) { return c>='a' && c<='z' ? c-32 : c; }
static int same(const char *a,const char *b)
{
    while (*a && *b && fold((unsigned char)*a)==fold((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}
static const char *const boot_main[3]={"BOOT.LOG","BOOT1.LOG","BOOT2.LOG"};
static const char *const boot_base[3]={"BOOT","BOOT1","BOOT2"};
/* "BOOT1.L07": the boot (0..2) and the segment number, -1 otherwise. */
static int segment_of(const char *leaf,unsigned *number)
{
    for (int k=2;k>=0;k--) {
        size_t n=strlen(boot_base[k]);
        int match=1;
        for (size_t i=0;i<n && match;i++) match=leaf[i] && fold((unsigned char)leaf[i])==boot_base[k][i];
        if (!match || leaf[n]!='.' || fold((unsigned char)leaf[n+1])!='L') continue;
        const char *d=leaf+n+2;
        if (d[0]<'0' || d[0]>'9' || d[1]<'0' || d[1]>'9' || d[2]) continue;
        *number=(unsigned)((d[0]-'0')*10+(d[1]-'0'));
        return k;
    }
    return -1;
}
/* CRASHn.TXT / WCRASHn.TXT, possibly held below Users/u<8 hex>/, or
 * "ulog:"/"plog:N:" scoped. */
static int crash_leaf(const char *leaf)
{
    const char *base=strrchr(leaf,'/'); base=base ? base+1 : leaf;
    const char *scheme=strrchr(base,':'); if (scheme) base=scheme+1;
    const char *p=base;
    if (fold((unsigned char)*p)=='W') p++;
    if (strncmp(p,"CRASH",5) && strncmp(p,"crash",5)) return 0;
    p+=5;
    if (*p<'0' || *p>'9') return 0;
    while (*p>='0' && *p<='9') p++;
    return same(p,".TXT");
}
/* Sources stop HR_BUNDLE_MARKERS short of the table: those slots are kept
 * for the markers that name what could not be planned (marker()). */
static struct hr_bundle_item *slot(struct hr_bundle_plan *p,const char *zip,const char *source,unsigned kind,unsigned boot,unsigned limit)
{
    if (p->count>=limit) return NULL;
    struct hr_bundle_item *it=&p->items[p->count++];
    memset(it,0,sizeof(*it));
    snprintf(it->zip_name,sizeof(it->zip_name),"%s",zip);
    snprintf(it->source,sizeof(it->source),"%s",source);
    it->kind=(uint8_t)kind; it->boot=(uint8_t)boot; it->state=HR_ITEM_PLANNED;
    return it;
}
static struct hr_bundle_item *add(struct hr_bundle_plan *p,const char *zip,const char *source,unsigned kind,unsigned boot)
{ return slot(p,zip,source,kind,boot,HR_BUNDLE_ITEMS-HR_BUNDLE_MARKERS); }
static void window(struct hr_bundle_item *it,uint64_t head,uint64_t tail)
{
    if (head+tail>=it->size) { it->head=it->size; it->tail=0; }
    else { it->head=head; it->tail=tail; }
}
/* Probes a planned source: MISSING (ENOENT), FAILED (another error) or its size. */
static int probe(const struct hr_bundle_io *io,struct hr_bundle_item *it,struct hr_bundle_plan *p)
{
    uint64_t size=0; int e=io->size(io->ctx,it->source,&size);
    if (e==-ENOENT) { it->state=HR_ITEM_MISSING; snprintf(it->note,sizeof(it->note),"not present"); p->missing++; return e; } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    if (e) { it->state=HR_ITEM_FAILED; it->error=e; snprintf(it->note,sizeof(it->note),"cannot be read (error %d)",e); return e; } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    it->size=size; return 0;
}
static int read_all(const struct hr_bundle_io *io,const char *source,uint64_t offset,char *buf,size_t cap,size_t *length)
{
    size_t used=0;
    while (used<cap) {
        size_t got=0; int e=io->read(io->ctx,source,offset+used,buf+used,cap-used,&got);
        if (e) { *length=used; return e; }
        if (!got) break;
        used+=got;
    }
    *length=used; return 0;
}
/* A record at the start of a line ("[tag] ..."), not one replayed from the
 * black box ("[blackbox] [tag] ..."), which describes an earlier boot. */
static const char *record(const char *text,size_t n,const char *key)
{
    size_t k=strlen(key);
    for (size_t at=0;at<n;) {
        size_t end=at; while (end<n && text[end]!='\n') end++;
        if (end-at>=k && !memcmp(text+at,key,k)) return text+at;
        at=end+1;
    }
    return NULL;
}
static int contains(const char *from,const char *to,const char *needle)
{
    size_t k=strlen(needle);
    for (const char *q=from;q+k<=to;q++) if (!memcmp(q,needle,k)) return 1;
    return 0;
}
static const char *eol_of(const char *line,const char *limit)
{ while (line<limit && *line!='\n') line++; return line; }
static void line_copy(char *out,size_t cap,const char *line,const char *limit)
{
    size_t n=0; while (line+n<limit && line[n]!='\n' && line[n]!='\r') n++;
    struct hr_scrub_counts ignored={{0},0}; size_t written=0;
    if (hr_scrub_line(NULL,line,n,out,cap-1,&written,&ignored)) written=0;
    out[written]=0;
}
/* How boot k ended, from the next boot's log (head = its first bytes):
 * fx-hangdiag's "[hangdiag] previous boot: ... end=N" (1 clean, 2 hardware
 * watchdog reset, 3 unclean end) and power_stage.c's "[power] previous
 * shutdown ..." (record=none: no shutdown record; final=1: the disk fence
 * was entered). */
static unsigned classify_from_next(const char *head,size_t n,char *reason,size_t cap)
{
    const char *h=record(head,n,"[hangdiag] previous boot:");
    if (h) {
        const char *limit=head+n, *e=h;
        while (e<limit && *e!='\n' && memcmp(e," end=",5)) e++;
        if (e+5<limit && *e==' ' && e[5]>='1' && e[5]<='3') {
            line_copy(reason,cap,h,limit);
            return e[5]=='1' ? HR_BOOT_CLEAN : HR_BOOT_FAILED;
        }
    }
    const char *pw=record(head,n,"[power] previous shutdown ");
    if (pw) {
        const char *eol=eol_of(pw,head+n);
        line_copy(reason,cap,pw,head+n);
        if (contains(pw,eol,"record=none")) return HR_BOOT_FAILED;
        if (contains(pw,eol,"final=1")) return HR_BOOT_CLEAN;
        if (contains(pw,eol,"final=0")) return HR_BOOT_FAILED;
    }
    snprintf(reason,cap,"no end record in the next boot's log"); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    return HR_BOOT_UNKNOWN;
}
/* Rescue: how the installed system's last boot ended, from its own tail
 * (the shutdown stage records reach the boot log only while it is open). */
static unsigned classify_own_tail(const char *tail,size_t n,char *reason,size_t cap)
{
    static const char key[]="[power] shutdown stage=";
    const char *last=NULL, *limit=tail+n;
    for (const char *p=tail;p<limit;) {
        const char *found=record(p,(size_t)(limit-p),key);
        if (!found) break;
        last=found; p=eol_of(found,limit)+1;
    }
    if (!last) { snprintf(reason,cap,"no shutdown record (stopped, hung, lost power or still running)"); return HR_BOOT_UNKNOWN; } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    line_copy(reason,cap,last,limit);
    const char *v=last+sizeof(key)-1;
    return v+4<=limit && !memcmp(v,"disk",4) && (v+4==limit || v[4]==' ' || v[4]=='\n' || v[4]=='\r') ? HR_BOOT_CLEAN : HR_BOOT_FAILED;
}
struct segment { unsigned boot, number; uint32_t sequence; uint64_t bytes; int error; char leaf[16]; };

int hr_bundle_plan(const struct hr_bundle_io *io,unsigned mode,unsigned level,struct hr_bundle_plan *p)
{
    if (!io || !io->size || !io->read || !p || mode>HR_MODE_RESCUE || level>HR_BUNDLE_COMPACT) return -EINVAL;
    memset(p,0,sizeof(*p)); p->mode=mode; p->level=level;
    enum { HEAD_PROBE=128u*1024u, TAIL_PROBE=64u*1024u };
    char *scratch=malloc(HEAD_PROBE);
    struct segment *segments=calloc(48,sizeof(*segments));
    if (!scratch || !segments) { free(scratch); free(segments); return -ENOMEM; }
    uint64_t main_size[3]={0}; int main_error[3]={0};
    for (unsigned k=0;k<3;k++) {
        char source[32]; snprintf(source,sizeof(source),"log:%s",boot_main[k]);
        main_error[k]=io->size(io->ctx,source,&main_size[k]);
    }
    /* Segments and the other machine logs, as the LOGS folder lists them.
     * Round 3: a listing error and the entries over the plan's limits are
     * named in the manifest (after the boots, below), never dropped. */
    unsigned count=0, segments_over=0, crashes_over=0; int list_error=0;
    char crash[24][64]; unsigned crashes=0;
    for (unsigned i=0;io->list && i<1024;i++) {
        char leaf[64]; uint64_t bytes=0;
        int e=io->list(io->ctx,i,leaf,&bytes);
        if (e) { if (e!=-ENOENT) list_error=e; break; }
        leaf[63]=0;
        unsigned number=0; int boot=segment_of(leaf,&number);
        if (boot>=0 && count>=48) segments_over++;
        else if (boot<0 && crash_leaf(leaf) && crashes>=24) crashes_over++;
        else if (boot>=0) {
            struct segment *s=&segments[count];
            s->boot=(unsigned)boot; s->number=number; s->bytes=bytes; snprintf(s->leaf,sizeof(s->leaf),"%s",leaf);
            /* "[bootlog] segment seq=<n> ms=<uptime>" (boot-log-publication.md, fx-t23logs D2). */
            char source[32], head[48]; size_t got=0; snprintf(source,sizeof(source),"log:%s",leaf);
            static const char key[]="[bootlog] segment seq=";
            /* Round 2 (review finding 10): a segment whose header cannot be
             * read is kept and listed as failed; only a readable header that
             * is not ours ("not a segment") leaves the file out. */
            int e=read_all(io,source,0,head,sizeof(head)-1,&got);
            if (e) { s->error=e; s->sequence=UINT32_MAX; count++; continue; }
            if (got<sizeof(key) || memcmp(head,key,sizeof(key)-1)) continue;
            head[got]=0; s->sequence=(uint32_t)strtoul(head+sizeof(key)-1,NULL,10);
            count++;
        } else if (crash_leaf(leaf)) {
            snprintf(crash[crashes++],sizeof(crash[0]),"%s",leaf);
        }
    }
    for (unsigned i=1;i<count;i++)   /* by boot, then sequence */
        for (unsigned j=i;j && (segments[j-1].boot>segments[j].boot ||
             (segments[j-1].boot==segments[j].boot && segments[j-1].sequence>segments[j].sequence));j--) {
            struct segment t=segments[j]; segments[j]=segments[j-1]; segments[j-1]=t;
        }
    for (unsigned i=0;i<count;i++) p->boot_segments[segments[i].boot]++;
    /* Round 3 (P2-9): a boot is there when its main log or a segment is;
     * an unreadable main log does not discard its readable segments. */
    int present[3];
    for (unsigned k=0;k<3;k++) {
        present[k]=!main_error[k] || p->boot_segments[k];
        p->boot_end[k]=present[k] ? HR_BOOT_UNKNOWN : HR_BOOT_ABSENT;
    }
    /* How each kept boot ended. */
    for (unsigned k=1;k<3;k++) {
        if (!present[k]) { snprintf(p->boot_reason[k],sizeof(p->boot_reason[k]),"not present"); continue; } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
        size_t got=0; char source[32]; snprintf(source,sizeof(source),"log:%s",boot_main[k-1]);
        if (main_error[k-1] || read_all(io,source,0,scratch,HEAD_PROBE,&got)) {
            p->boot_end[k]=HR_BOOT_UNKNOWN; snprintf(p->boot_reason[k],sizeof(p->boot_reason[k]),"the next boot's log is not readable"); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
        } else p->boot_end[k]=(uint8_t)classify_from_next(scratch,got,p->boot_reason[k],sizeof(p->boot_reason[k]));
    }
    int newest0=-1;   /* the newest readable segment of boot 0 */
    for (unsigned i=0;i<count;i++) if (!segments[i].boot && !segments[i].error) newest0=(int)i;
    if (!present[0]) snprintf(p->boot_reason[0],sizeof(p->boot_reason[0]),"not present (error %d)",main_error[0]); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    else if (mode!=HR_MODE_RESCUE) { p->boot_end[0]=HR_BOOT_RUNNING; snprintf(p->boot_reason[0],sizeof(p->boot_reason[0]),"this boot (running)"); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    else if (main_error[0] && newest0<0) {
        p->boot_end[0]=HR_BOOT_UNKNOWN; snprintf(p->boot_reason[0],sizeof(p->boot_reason[0]),"its log is not readable"); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    } else {
        /* Its newest file: the last segment of boot 0, or BOOT.LOG. */
        char source[32]; uint64_t size=main_size[0];
        snprintf(source,sizeof(source),"log:%s",boot_main[0]);
        if (newest0>=0) { snprintf(source,sizeof(source),"log:%s",segments[newest0].leaf); size=segments[newest0].bytes; }
        uint64_t from=size>TAIL_PROBE ? size-TAIL_PROBE : 0; size_t got=0;
        if (read_all(io,source,from,scratch,(size_t)(size-from),&got)) {
            p->boot_end[0]=HR_BOOT_UNKNOWN; snprintf(p->boot_reason[0],sizeof(p->boot_reason[0]),"its log is not readable"); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
        } else p->boot_end[0]=(uint8_t)classify_own_tail(scratch,got,p->boot_reason[0],sizeof(p->boot_reason[0]));
    }
    free(scratch);
    /* Current and previous boot always; the older one only when it is the
     * last failed boot (the previous one did not fail and it did not end
     * cleanly). */
    p->boot_kept[0]=(uint8_t)present[0];
    p->boot_kept[1]=(uint8_t)present[1];
    p->boot_kept[2]=present[2] && p->boot_end[1]!=HR_BOOT_FAILED && p->boot_end[2]!=HR_BOOT_CLEAN;
    for (unsigned k=0;k<3;k++) {
        char zip[HR_ZIP_NAME], source[32];
        snprintf(zip,sizeof(zip),"BOOT/%s",boot_main[k]); snprintf(source,sizeof(source),"log:%s",boot_main[k]);
        struct hr_bundle_item *m=add(p,zip,source,HR_ITEM_LOG,k);
        if (!m) break;
        if (main_error[k]) {
            m->state=main_error[k]==-ENOENT ? HR_ITEM_MISSING : HR_ITEM_FAILED; m->error=main_error[k];
            if (main_error[k]==-ENOENT) p->missing++;
            snprintf(m->note,sizeof(m->note),main_error[k]==-ENOENT ? "not present" : "cannot be read (error %d)",main_error[k]); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
            if (!present[k]) continue;
        } else m->size=main_size[k];
        unsigned first=p->count, segs=0;
        for (unsigned i=0;i<count;i++) if (segments[i].boot==k) {
            snprintf(zip,sizeof(zip),"BOOT/%s",segments[i].leaf); snprintf(source,sizeof(source),"log:%s",segments[i].leaf);
            struct hr_bundle_item *s=add(p,zip,source,HR_ITEM_LOG,k);
            if (!s) break;
            s->size=segments[i].bytes; s->sequence=segments[i].sequence; segs++;
            if (segments[i].error) {
                s->state=HR_ITEM_FAILED; s->error=segments[i].error;
                snprintf(s->note,sizeof(s->note),"cannot be read (error %d)",segments[i].error); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
            }
        }
        if (!p->boot_kept[k]) {
            if (m->state==HR_ITEM_PLANNED) { m->state=HR_ITEM_OMITTED; snprintf(m->note,sizeof(m->note),"not the last failed boot"); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
            for (unsigned i=first;i<first+segs;i++) if (p->items[i].state==HR_ITEM_PLANNED) { p->items[i].state=HR_ITEM_OMITTED; snprintf(p->items[i].note,sizeof(p->items[i].note),"not the last failed boot"); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
            continue;
        }
        if (level==HR_BUNDLE_COMPACT) {
            /* The protected prefix (black-box replay, startup) and the newest records. */
            if (m->state==HR_ITEM_PLANNED) window(m,HR_BUNDLE_HEAD,segs ? 0 : HR_BUNDLE_TAIL);
            unsigned newest=first+segs;   /* the newest readable segment */
            for (unsigned i=first;i<first+segs;i++) if (p->items[i].state==HR_ITEM_PLANNED) newest=i;
            for (unsigned i=first;i<first+segs;i++) {
                struct hr_bundle_item *s=&p->items[i];
                if (s->state!=HR_ITEM_PLANNED) continue;
                if (i==newest) window(s,0,HR_BUNDLE_TAIL);
                else { s->state=HR_ITEM_OMITTED; snprintf(s->note,sizeof(s->note),"compact collection"); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
            }
        } else {
            uint64_t used=0;
            if (m->state==HR_ITEM_PLANNED) { window(m,m->size,0); used=m->size; }
            for (unsigned i=first+segs;i-->first;) {   /* newest first */
                struct hr_bundle_item *s=&p->items[i];
                if (s->state!=HR_ITEM_PLANNED) continue;
                if (used+s->size<=HR_BUNDLE_BOOT_MAX && s->size<=HR_ZIP_ENTRY_MAX/2) { window(s,s->size,0); used+=s->size; }
                else { s->state=HR_ITEM_OMITTED; snprintf(s->note,sizeof(s->note),"over the %u MB budget",HR_BUNDLE_BOOT_MAX>>20); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
            }
        }
    }
    free(segments);
    static const struct { const char *zip, *source; } fixed[]={
        {"LOGS/SCANDISK.LOG","log:SCANDISK.LOG"}, {"LOGS/SFC.LOG","log:SFC.LOG"},
        {"LOGS/SETUP.LOG","file:/System/SETUP.LOG"},
        {"SELFTEST/SELFTEST.LOG","log:SELFTEST.LOG"}, {"SELFTEST/AREAREPORT.TXT","file:/Documents/SelfTest/AREAREPORT.TXT"},
        {"SYSTEM/BUILD.TXT","file:/System/BUILD.TXT"}, {"SYSTEM/BASE.TXT","update:BASE.TXT"},   /* fx-updatedist round 7: SYSTEM-only, read by the kernel */
    };
    uint64_t other=level==HR_BUNDLE_COMPACT ? HR_BUNDLE_COMPACT_OTHER : HR_BUNDLE_OTHER_MAX;
    unsigned unplanned=0;
    for (unsigned i=0;i<sizeof(fixed)/sizeof(*fixed);i++) {
        struct hr_bundle_item *it=add(p,fixed[i].zip,fixed[i].source,HR_ITEM_TEXT,255);
        if (!it) { unplanned++; continue; }
        if (!probe(io,it,p)) window(it,other/2,other/2);
    }
    /* Dr. Watson's place: the crash reports (fault-reporting.md, CRASHn.TXT
     * native and WCRASHn.TXT Win32, held ones below Users/u<uid>/). Round 3
     * (P2-8): each one is probed like every other source, so an unreadable
     * report is failed with its error, never an empty success. */
    for (unsigned i=0;i<crashes;i++) {
        char zip[HR_ZIP_NAME], source[96];
        const char *leaf=crash[i], *slash=strrchr(leaf,'/'), *scheme=strchr(leaf,':'), *last=strrchr(leaf,':');
        const char *base=slash ? slash+1 : last ? last+1 : leaf;
        if (slash && slash-leaf>=15 && !strncmp(leaf,"Users/u",7)) snprintf(zip,sizeof(zip),"CRASH/%.9s-%s",leaf+6,base);
        else if (scheme && !strncmp(leaf,"ulog:",5)) snprintf(zip,sizeof(zip),"CRASH/USER-%s",base);
        else if (scheme && !strncmp(leaf,"plog:",5) && last>leaf+5) snprintf(zip,sizeof(zip),"CRASH/P%.*s-%s",(int)(last-leaf-5),leaf+5,base);
        else snprintf(zip,sizeof(zip),"CRASH/%s",base);
        snprintf(source,sizeof(source),"%s%s",scheme ? "" : "log:",leaf);
        struct hr_bundle_item *it=add(p,zip,source,HR_ITEM_TEXT,255);
        if (!it) { crashes_over+=crashes-i; break; }   /* round 4 (finding 9): named below, never dropped */
        if (!probe(io,it,p)) window(it,other/2,other/2);
    }
    /* Round 3 (P2-10): what the listing could not deliver. */
    if (list_error) (void)hr_bundle_plan_failed(p,"LOGS/","dir:log:",list_error,NULL);
    if (segments_over) { char note[40]; snprintf(note,sizeof(note),"%u more segments not listed",segments_over); (void)hr_bundle_plan_failed(p,"BOOT/","dir:log:",0,note); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    if (crashes_over) { char note[40]; snprintf(note,sizeof(note),"%u more crash reports not listed",crashes_over); (void)hr_bundle_plan_failed(p,"CRASH/","dir:log:",0,note); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    if (unplanned) { char note[40]; snprintf(note,sizeof(note),"%u fixed files not planned (full)",unplanned); (void)hr_bundle_plan_failed(p,"LOGS/","plan:",0,note); } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    for (unsigned i=0;i<p->count;i++) if (p->items[i].state==HR_ITEM_PLANNED) p->raw+=p->items[i].head+p->items[i].tail;
    /* Estimate: kernel records compress about 5:1 with the fixed-Huffman
     * DEFLATE (measured on trial logs, docs/validation/fx-testerlogs.md);
     * the upper bound assumes 2:1 plus headers and the generated texts. */
    p->estimate=p->raw/5+(uint64_t)p->count*128u+96u*1024u;
    p->upper=p->raw/2+(uint64_t)p->count*256u+256u*1024u;
    return 0;
}

int hr_bundle_plan_failed(struct hr_bundle_plan *p,const char *zip,const char *source,int error,const char *note)
{
    if (!p || !zip || !source || error>0) return -EINVAL;
    /* Round 4 (finding 9): markers use the reserved slots; past them each
     * one is still counted (MANIFEST.TXT "more failures not recorded"). */
    struct hr_bundle_item *it=slot(p,zip,source,HR_ITEM_TEXT,255,HR_BUNDLE_ITEMS);
    if (!it) { p->unrecorded++; return -ENOSPC; }
    it->state=error ? HR_ITEM_FAILED : HR_ITEM_OMITTED; it->error=error;
    if (note) snprintf(it->note,sizeof(it->note),"%s",note);
    else snprintf(it->note,sizeof(it->note),error ? "cannot be listed (error %d)" : "not listed",error); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    return 0;
}

/* ---- writer ---- */
#define LINE_MAX_BYTES 4096u
#define CHUNK_BYTES (64u*1024u)
#define DIGEST_BOOT (48u*1024u)
#define RING_LINES 40u
#define RING_LINE 320u
enum { CLASS_DISPLAY, CLASS_3D, CLASS_AUDIO, CLASS_NETWORK, CLASSES };
struct ring { unsigned next, used; char line[RING_LINES][RING_LINE]; };
struct writer {
    const struct hr_bundle_io *io;
    const struct hr_identity *id;
    struct hr_zip zip;
    struct hr_bundle_result *r;
    const struct hr_bundle_progress *progress;
    struct hr_bundle_plan *plan;
    unsigned index;
    int cancelled;           /* Cancel seen while reading an entry */
    uint64_t done;
    char *chunk, *carry; size_t carry_n;
    /* Round 4 (review-testerlogs-3 P1-7): a line split for length; its later
     * pieces are filtered as the classification of its first one. */
    struct hr_scrub_state state; int continued;
    char *out; size_t out_n, out_cap; int out_error;
    char *records[3]; size_t records_n[3]; int records_full[3];
    struct ring *rings;
    const struct hr_zip_sink *sink;
    int finishing;
};
static int bundle_output(void *ctx,const void *data,size_t bytes)
{
    struct writer *w=ctx;
    if (w->finishing && w->progress && w->progress->step)
        w->progress->step(w->progress->ctx,HR_PROGRESS_FINALISING,w->plan->count,w->done,w->plan->raw);
    if (w->progress && w->progress->cancel && *w->progress->cancel) return -ECANCELED;
    return w->sink->write(w->sink->ctx,data,bytes);
}
static int grow(struct writer *w,size_t need)
{
    if (w->out_n+need<=w->out_cap) return 0;
    size_t cap=w->out_cap ? w->out_cap : 64u*1024u;
    while (cap<w->out_n+need) cap+=cap/2;
    if (cap>HR_ZIP_ENTRY_MAX) cap=HR_ZIP_ENTRY_MAX;
    if (cap<w->out_n+need) return -EFBIG;
    char *p=realloc(w->out,cap); if (!p) return -ENOMEM;
    w->out=p; w->out_cap=cap; return 0;
}
static void emit(struct writer *w,const char *text)
{
    size_t n=strlen(text);
    if (w->out_error || (w->out_error=grow(w,n))) return;
    memcpy(w->out+w->out_n,text,n); w->out_n+=n;
}
static int tagged(const char *line,size_t n,const char *tag)
{
    size_t k=strlen(tag);
    return n>=k && !memcmp(line,tag,k);
}
static void digest(struct writer *w,unsigned boot,const char *line,size_t n)
{
    if (boot<3) {
        int keep=tagged(line,n,"[blackbox]") || tagged(line,n,"[hangdiag]") || tagged(line,n,"[bootstat]") ||
                 tagged(line,n,"[fault]") || tagged(line,n,"[hungtask]") || tagged(line,n,"[power] previous") ||
                 tagged(line,n,"[power] shutdown") || tagged(line,n,"[asd]") || tagged(line,n,"[supervisor]");
        for (size_t i=0;!keep && i+5<=n;i++) keep=!memcmp(line+i,"PANIC",5) || (i+6<=n && !memcmp(line+i,"panic ",6));
        if (keep && !w->records_full[boot]) {
            if (!w->records[boot]) w->records[boot]=malloc(DIGEST_BOOT);
            if (!w->records[boot] || w->records_n[boot]+n+1>DIGEST_BOOT) w->records_full[boot]=1;
            else { memcpy(w->records[boot]+w->records_n[boot],line,n); w->records_n[boot]+=n; w->records[boot][w->records_n[boot]++]='\n'; }
        }
    }
    if (boot!=0 || !w->rings) return;
    static const char *const display[]={"[display]","[accel]","[vesa]","[agp]","[asd]",
        /* the display drivers' own record tags (exact-line exemption in tests/host/test_display_driver_names.py) */
        "[savage-ddx]","[mach64]","[s3virge]","[tdfx]",
        0};
    static const char *const three[]={"[3d]","[render3d]","[drm]","[opengl]",0};
    static const char *const audio[]={"[audio]","[ac97]","[sb16]","[emu10k1]","[cmipci]","[maestro]",0};
    static const char *const network[]={"[net]","[ndis]","[network]",0};
    static const char *const *const classes[CLASSES]={display,three,audio,network};
    for (unsigned c=0;c<CLASSES;c++) for (unsigned i=0;classes[c][i];i++) if (tagged(line,n,classes[c][i])) {
        struct ring *r=&w->rings[c]; size_t k=n<RING_LINE-1 ? n : RING_LINE-1;
        memcpy(r->line[r->next],line,k); r->line[r->next][k]=0;
        r->next=(r->next+1)%RING_LINES; if (r->used<RING_LINES) r->used++;
        return;
    }
}
static void line_out(struct writer *w,const char *line,size_t n,unsigned boot,int continuation)
{
    if (w->out_error) return;
    size_t need=n*4u+64u, written=0;
    if ((w->out_error=grow(w,need))) return;
    int e=hr_scrub_piece(w->id,&w->state,continuation,line,n,w->out+w->out_n,w->out_cap-w->out_n-1,&written,&w->r->counts);
    if (e) { w->out_error=e; return; }
    digest(w,boot,w->out+w->out_n,written);
    w->out_n+=written; w->out[w->out_n++]='\n';
}
static void feed(struct writer *w,const char *data,size_t n,unsigned boot,int *skip_partial)
{
    for (size_t at=0;at<n;) {
        const char *nl=memchr(data+at,'\n',n-at);
        size_t end=nl ? (size_t)(nl-data) : n;
        if (*skip_partial) { if (nl) *skip_partial=0; at=end+1; continue; }
        size_t piece=end-at;
        if (w->carry_n+piece>LINE_MAX_BYTES) { /* an overlong line is split, never lost */
            size_t room=LINE_MAX_BYTES-w->carry_n;
            memcpy(w->carry+w->carry_n,data+at,room); w->carry_n+=room; at+=room;
            line_out(w,w->carry,w->carry_n,boot,w->continued); w->carry_n=0; w->continued=1; continue;
        }
        memcpy(w->carry+w->carry_n,data+at,piece); w->carry_n+=piece;
        if (!nl) break;
        size_t k=w->carry_n; if (k && w->carry[k-1]=='\r') k--;
        line_out(w,w->carry,k,boot,w->continued); w->carry_n=0; w->continued=0;
        at=end+1;
    }
}
static void tick(struct writer *w,uint64_t bytes)
{
    w->done+=bytes;
    if (w->progress && w->progress->step) w->progress->step(w->progress->ctx,w->index,w->plan->count,w->done,w->plan->raw);
}
static int cancelled(const struct writer *w)
{ return w->progress && w->progress->cancel && *w->progress->cancel; }
/* Reads one window; returns 0, the read error (what was read is kept),
 * SPAN_SHORT when the source ended before the planned end (review finding
 * 11: a file shorter than listed is partial, never complete) or
 * -ECANCELED. */
#define SPAN_SHORT 1
static int span(struct writer *w,struct hr_bundle_item *it,uint64_t from,uint64_t to,int skip_first)
{
    int skip=skip_first;
    for (uint64_t at=from;at<to;) {
        if (cancelled(w)) return -ECANCELED;
        size_t want=to-at>CHUNK_BYTES ? CHUNK_BYTES : (size_t)(to-at), got=0;
        int e=w->io->read(w->io->ctx,it->source,at,w->chunk,want,&got);
        if (e) return e;
        if (!got) return SPAN_SHORT; /* shorter than planned: a file truncated meanwhile */
        feed(w,w->chunk,got,it->boot,&skip);
        it->taken+=got; at+=got; tick(w,got);
        if (w->out_error) break;
    }
    return 0;
}
static void item(struct writer *w,struct hr_bundle_item *it)
{
    w->out_n=0; w->carry_n=0; w->out_error=0; w->continued=0;
    int e=0;
    if (it->tail) {
        e=span(w,it,0,it->head,0);
        w->carry_n=0; w->continued=0; /* the partial line at the cut */
        if (!e) {
            char marker[128];
            snprintf(marker,sizeof(marker),it->head ? "[... %llu bytes in the middle of this file are not included ...]\n" : /* l10n-ignore: archive text */
                     "[... the first %llu bytes of this file are not included ...]\n", /* l10n-ignore: archive text */
                     (unsigned long long)(it->size-it->head-it->tail));
            emit(w,marker);
            e=span(w,it,it->size-it->tail,it->size,1);
        }
    } else e=span(w,it,0,it->head,0);
    if (w->carry_n && !w->out_error) { line_out(w,w->carry,w->carry_n,it->boot,w->continued); w->carry_n=0; }
    w->continued=0;
    if (e==-ECANCELED) { w->cancelled=1; return; }
    if (e==SPAN_SHORT) {
        char marker[160];
        snprintf(marker,sizeof(marker),"[... the file ended after %llu of %llu bytes: the rest of this file is missing ...]\n", /* l10n-ignore: archive text */
                 (unsigned long long)it->taken,(unsigned long long)(it->head+it->tail));
        w->out_error=0; emit(w,marker);
        it->state=HR_ITEM_PARTIAL; snprintf(it->note,sizeof(it->note),"shorter than listed (%llu bytes read)",(unsigned long long)it->taken); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    } else if (e) {
        char marker[128];
        snprintf(marker,sizeof(marker),"[... read error %d after %llu bytes: the rest of this file is missing ...]\n", /* l10n-ignore: archive text */
                 e,(unsigned long long)it->taken);
        w->out_error=0; emit(w,marker);
        it->state=HR_ITEM_PARTIAL; it->error=e; snprintf(it->note,sizeof(it->note),"read error %d",e); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    }
    if (w->out_error==-EFBIG) {
        w->out_error=0; emit(w,"[... collection limit reached: the rest of this file is not included ...]\n"); /* l10n-ignore: archive text */
        it->state=HR_ITEM_PARTIAL; snprintf(it->note,sizeof(it->note),"entry size limit"); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
    }
    if (w->out_error) {
        it->state=HR_ITEM_FAILED; it->error=w->out_error; snprintf(it->note,sizeof(it->note),"not collected (error %d)",w->out_error); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
        w->r->failed++; return;
    }
    uint32_t stored=0;
    int z=hr_zip_add(&w->zip,it->zip_name,w->out,w->out_n,&stored);
    if (z) {
        it->state=HR_ITEM_FAILED; it->error=z; snprintf(it->note,sizeof(it->note),"not written (error %d)",z); /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
        w->r->failed++; return;
    }
    it->stored=stored; it->written=(uint32_t)w->out_n;
    if (it->state==HR_ITEM_PLANNED) it->state=HR_ITEM_DONE;
    if (it->state==HR_ITEM_PARTIAL) w->r->partial++;
    w->r->written++;
}
static int add_text(struct writer *w,const char *name,const char *text,size_t n)
{
    uint32_t stored=0; int e=hr_zip_add(&w->zip,name,text,n,&stored);
    if (!e) { w->r->written++; w->r->bytes+=stored; }
    return e;
}
static const char *state_name(unsigned s)
{
    static const char *const names[]={"planned","ok","partial","missing","failed","omitted"};
    return s<6 ? names[s] : "unknown";
}
static const char *end_name(unsigned e)
{
    static const char *const names[]={"unknown","running","clean","failed","absent"};
    return e<5 ? names[e] : "unknown";
}
static const char *mode_name(unsigned m)
{ return m==HR_MODE_RESCUE ? "rescue (Setup CD, installed disk read-only)" : m==HR_MODE_SAFE ? "safe mode" : "desktop"; } /* l10n-ignore: MANIFEST.TXT and README.TXT are English */
struct text { char *p; size_t n, cap; };
static void addf(struct text *t,const char *fmt,...) __attribute__((format(printf,2,3)));
static void addf(struct text *t,const char *fmt,...)
{
    if (t->n>=t->cap) return;
    va_list ap; va_start(ap,fmt); int k=vsnprintf(t->p+t->n,t->cap-t->n,fmt,ap); va_end(ap);
    if (k<0) return;
    t->n=(size_t)k>=t->cap-t->n ? t->cap-1 : t->n+(size_t)k;
}
int hr_bundle_summary(const struct hr_bundle_plan *p,char *out,size_t cap)
{
    if (!p || !out || cap<64) return -EINVAL;
    struct text t={out,0,cap}; out[0]=0;
    addf(&t,"CiukiOS log collection\r\n\r\nIncluded:\r\n"); /* l10n-ignore: archive text */
    addf(&t,"- the hardware report (processor, memory, devices and drivers, build identity)\r\n"); /* l10n-ignore: archive text */
    static const char *const which[3]={"the boot this collection ran in","the previous boot","the boot before it"}; /* l10n-ignore: archive text */
    if (p->mode==HR_MODE_RESCUE) addf(&t,"- the boot logs of the installed system (read from its disk; the last one is the boot that failed)\r\n"); /* l10n-ignore: archive text */
    for (unsigned k=0;k<3;k++) if (p->boot_kept[k])
        addf(&t,"- %s: %s, %s%s\r\n",boot_main[k],p->mode==HR_MODE_RESCUE ? (k ? which[k] : "the last boot of the installed system") : which[k], /* l10n-ignore: archive text */
             end_name(p->boot_end[k]),p->level==HR_BUNDLE_COMPACT ? " (start and end only)" : ""); /* l10n-ignore: archive text */
    addf(&t,"- black-box, panic, hang, startup-status and crash records found in them\r\n" /* l10n-ignore: archive text */
            "- the ScanDisk, System File Checker and Setup logs and the last self-test reports, when present\r\n" /* l10n-ignore: archive text */
            "- display, 3D, audio and network driver states and the installed build identity\r\n\r\n" /* l10n-ignore: archive text */
            "Removed or replaced before saving: user and computer names, profile paths and the names of\r\n" /* l10n-ignore: archive text */
            "files in user folders, IP and MAC addresses, network and share names, e-mail, IRC and Telegram\r\n" /* l10n-ignore: archive text */
            "identifiers, web addresses and host names, the names of programs that are not installed,\r\n" /* l10n-ignore: archive text */
            "what programs printed and anything typed (titles, commands, keys).\r\n" /* l10n-ignore: archive text */
            "Only the open Collect logs window, with its send box checked, can send this scrubbed ZIP\r\n" /* l10n-ignore: archive text */
            "to ciukios.com after saving. The saved file is kept even if upload fails or is canceled.\r\n"); /* l10n-ignore: archive text */
    return 0;
}
static void manifest(struct writer *w,char *buf,size_t cap,int64_t seconds)
{
    struct text t={buf,0,cap}; buf[0]=0;
    const struct hr_bundle_plan *p=w->plan;
    uint16_t date=0,clock=0; hr_dos_time(seconds,&date,&clock);
    addf(&t,"CiukiOS log collection manifest\r\nformat=1\r\ncollected=%04u-%02u-%02u %02u:%02u UTC\r\nmode=%s\r\nlevel=%s\r\n", /* l10n-ignore: archive text */
         1980u+(date>>9),(date>>5)&15u,date&31u,clock>>11,(clock>>5)&63u,mode_name(p->mode),p->level==HR_BUNDLE_COMPACT ? "compact" : "full");
    for (unsigned k=0;k<3;k++) {
        /* The reason quotes a record: filtered again with the known names. */
        char reason[256]; size_t n=0;
        if (hr_scrub_line(w->id,p->boot_reason[k],strlen(p->boot_reason[k]),reason,sizeof(reason)-1,&n,NULL)) n=0;
        reason[n]=0;
        addf(&t,"boot %u %s end=%s kept=%u segments=%u: %s\r\n",k,boot_main[k],end_name(p->boot_end[k]),p->boot_kept[k], /* l10n-ignore: archive text */
             p->boot_segments[k],reason);
    }
    addf(&t,"\r\nitems (state name source size read written stored note):\r\n"); /* l10n-ignore: archive text */
    for (unsigned i=0;i<p->count;i++) {
        const struct hr_bundle_item *it=&p->items[i];
        addf(&t,"%-8s %-26s %-40s size=%llu read=%llu written=%u stored=%u%s%s\r\n",state_name(it->state),it->zip_name,it->source,
             (unsigned long long)it->size,(unsigned long long)it->taken,it->written,it->stored,it->note[0] ? " " : "",it->note);
    }
    addf(&t,"\r\nprivacy filter replacements:"); /* l10n-ignore: archive text */
    for (unsigned k=0;k<HR_SCRUB_KINDS;k++) addf(&t," %s=%u",hr_scrub_names[k],w->r->counts.kind[k]);
    if (p->unrecorded) addf(&t,"%u more sources could not be planned or listed (no room left to name them)\r\n",p->unrecorded); /* l10n-ignore: archive text */
    addf(&t,"\r\nlines=%u written=%u partial=%u missing=%u failed=%u omitted=%u\r\n",w->r->counts.lines,w->r->written+1, /* l10n-ignore: archive text */
         w->r->partial,w->r->missing,w->r->failed,w->r->omitted);
}
int hr_bundle_write(struct hr_bundle_plan *p,const struct hr_bundle_io *io,const struct hr_identity *id,
                    const struct hr_bundle_extra *extras,unsigned extra_count,const struct hr_zip_sink *sink,
                    int64_t seconds,const struct hr_bundle_progress *progress,struct hr_bundle_result *r)
{
    if (!p || !io || !io->read || !sink || !sink->write || !r || (extra_count && !extras)) return -EINVAL;
    memset(r,0,sizeof(*r));
    struct writer *w=calloc(1,sizeof(*w));
    if (!w) return r->error=-ENOMEM;
    w->io=io; w->id=id; w->r=r; w->progress=progress; w->plan=p; w->sink=sink;
    w->chunk=malloc(CHUNK_BYTES); w->carry=malloc(LINE_MAX_BYTES); w->rings=calloc(CLASSES,sizeof(*w->rings));
    struct hr_zip_sink checked={w,bundle_output};
    hr_zip_begin(&w->zip,&checked,seconds);
    int e=!w->chunk || !w->carry ? -ENOMEM : w->zip.error;
    for (unsigned i=0;!e && i<p->count;i++) {
        struct hr_bundle_item *it=&p->items[i];
        w->index=i;
        if (it->state==HR_ITEM_MISSING) { r->missing++; continue; }
        if (it->state==HR_ITEM_FAILED) { r->failed++; continue; }
        if (it->state==HR_ITEM_OMITTED) { r->omitted++; continue; }
        if (cancelled(w)) { e=-ECANCELED; break; }
        item(w,it);
        if (w->zip.error) e=w->zip.error;
        /* Review finding 12: Cancel pressed while this entry was read stops
         * here, whatever entry it was (the last one included). */
        if (!e && (w->cancelled || cancelled(w))) e=-ECANCELED;
    }
    w->finishing=1;
    if (!e && progress && progress->step) progress->step(progress->ctx,HR_PROGRESS_FINALISING,p->count,w->done,p->raw);
    if (!e && cancelled(w)) e=-ECANCELED;
    /* Generated texts: the hardware report, live states (filtered again). */
    for (unsigned i=0;!e && i<extra_count;i++) {
        if (cancelled(w)) { e=-ECANCELED; break; }
        const struct hr_bundle_extra *x=&extras[i];
        char note[160]; const char *text=x->text; size_t n=x->length;
        if (x->error || !text) {
            snprintf(note,sizeof(note),"Not collected: error %d.\r\n",x->error ? x->error : -ENOENT); /* l10n-ignore: archive text */
            text=note; n=strlen(note); r->missing++;
        }
        size_t cap=n*4u+4096u; if (cap>HR_ZIP_ENTRY_MAX) cap=HR_ZIP_ENTRY_MAX;
        char *clean=malloc(cap); size_t written=0;
        if (!clean) { r->failed++; continue; }
        int s=hr_scrub_text(id,text,n,clean,cap,&written,&r->counts);
        if (s && s!=-EFBIG) { free(clean); r->failed++; continue; }
        e=add_text(w,x->zip_name,clean,written);
        free(clean);
        if (e && e!=-EEXIST && e!=-EINVAL) break;
        e=0;
    }
    /* Digests: the records that matter first, and the last driver states. */
    if (!e) {
        size_t cap=3u*DIGEST_BOOT+4096u; char *buf=malloc(cap);
        if (buf) {
            struct text t={buf,0,cap}; buf[0]=0;
            addf(&t,"Black-box, panic, hang, startup-status and fault records, by boot log.\r\n" /* l10n-ignore: archive text */
                    "[blackbox] lines in a boot's log were replayed from the raw sectors: they are the last records of the boot before it.\r\n"); /* l10n-ignore: archive text */
            for (unsigned k=0;k<3;k++) {
                if (!p->boot_kept[k]) continue;
                addf(&t,"\r\n== %s (%s)%s ==\r\n",boot_main[k],end_name(p->boot_end[k]),w->records_full[k] ? ", first 48 KB" : ""); /* l10n-ignore: archive text */
                if (w->records[k]) { size_t k2=w->records_n[k]; if (k2>t.cap-t.n-1) k2=t.cap-t.n-1; memcpy(t.p+t.n,w->records[k],k2); t.n+=k2; t.p[t.n]=0; }
                else addf(&t,"(none)\r\n"); /* l10n-ignore: archive text */
            }
            e=add_text(w,"STATE/RECORDS.TXT",buf,t.n);
            if (!e && w->rings) {
                static const char *const titles[CLASSES]={"Display","3D","Audio","Network"}; /* l10n-ignore: archive text */
                t.n=0; buf[0]=0;
                addf(&t,"Driver states: the last records of each class in %s.\r\n",p->boot_kept[0] ? boot_main[0] : "(no current boot log)"); /* l10n-ignore: archive text */
                for (unsigned c=0;c<CLASSES;c++) {
                    const struct ring *g=&w->rings[c];
                    addf(&t,"\r\n== %s ==\r\n",titles[c]);
                    if (!g->used) addf(&t,"(no records)\r\n"); /* l10n-ignore: archive text */
                    for (unsigned i=0;i<g->used;i++) addf(&t,"%s\r\n",g->line[(g->next+RING_LINES-g->used+i)%RING_LINES]);
                }
                e=add_text(w,"STATE/DRIVERS.TXT",buf,t.n);
            }
            if (!e) {
                (void)hr_bundle_summary(p,buf,cap);
                size_t n=strlen(buf);
                snprintf(buf+n,cap-n,"\r\nSend this file as described in the CiukiOS beta release notes, section \"How to report a problem\".\r\n" /* l10n-ignore: archive text */
                         "MANIFEST.TXT lists every file, what was left out and why.\r\n"); /* l10n-ignore: archive text */
                e=add_text(w,"README.TXT",buf,strlen(buf));
            }
            if (!e) {
                size_t mcap=64u*1024u; char *m=malloc(mcap);
                if (!m) e=-ENOMEM;
                else { manifest(w,m,mcap,seconds); e=add_text(w,"MANIFEST.TXT",m,strlen(m)); free(m); }
            }
            free(buf);
        } else e=-ENOMEM;
    }
    /* The last moment before the archive is complete (the caller publishes it after this). */
    if (!e && cancelled(w)) e=-ECANCELED;
    if (!e) e=hr_zip_end(&w->zip);
    if (!e && cancelled(w)) e=-ECANCELED;
    r->bytes=w->zip.offset;
    for (unsigned k=0;k<3;k++) free(w->records[k]);
    free(w->rings); free(w->chunk); free(w->carry); free(w->out); free(w);
    return r->error=e;
}

/* ---- Rescue: raw records of the installed partition (bundle.h) ---- */
#include <ciuki/blackbox.h>
#include <ciuki/bootstat.h>
static uint16_t raw16(const uint8_t *p) { return (uint16_t)(p[0]|p[1]<<8); }
static uint32_t raw32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint64_t raw_serial(const uint8_t *b) { return (uint64_t)raw32(b+4)|((uint64_t)raw32(b+8)<<32); }
/* blackbox.c record(): CBR1, a nonzero serial, at most 480 bytes, CRC-32 of bytes 0-507. */
static int raw_record(const uint8_t *b)
{ return !memcmp(b,"CBR1",4) && raw_serial(b) && raw16(b+12)<=480u && raw32(b+508)==hr_crc32_update(0,b,508); }
static void class_names(struct text *t,uint8_t mask)
{
    if (!mask) { addf(t,"none"); return; } /* l10n-ignore: archive text */
    int first=1;
    for (unsigned c=0;c<BOOTSTAT_CLASSES;c++) if (mask&(1u<<c)) { addf(t,"%s%s",first ? "" : ",",bootstat_class_name(c)); first=0; }
}
int hr_raw_records(const struct hr_raw_io *io,char *out,size_t cap,size_t *length)
{
    if (!io || !io->read || !out || cap<512 || !length) return -EINVAL;
    *length=0;
    uint8_t *ring=malloc(512u*BLACKBOX_SECTORS), *b=malloc(512);
    if (!ring || !b) { free(ring); free(b); return -ENOMEM; }
    struct text t={out,0,cap}; out[0]=0;
    /* The same volume checks as blackbox_bind(): a CiukiOS FAT32 system
     * volume with the 160 reserved sectors (cd-setup-plan.md). */
    int e=io->read(io->ctx,0,1,b);
    if (!e && (raw16(b+11)!=512 || raw16(b+14)!=BLACKBOX_RESERVED || raw16(b+22) || raw16(b+48)!=1 || raw16(b+50)!=6 ||
               raw16(b+510)!=0xaa55)) e=-ENOENT;
    if (e) { free(ring); free(b); return e; }
    addf(&t,"Raw records of the installed system, read by Setup's Rescue: the boot status (partition sector %u) and\r\n" /* l10n-ignore: archive text */
            "the black box (sectors %u-%u). They are what a next boot would replay into its log.\r\n\r\n", /* l10n-ignore: archive text */
         BOOTSTAT_SECTOR,BLACKBOX_FIRST,BLACKBOX_RESERVED-1u);
    e=io->read(io->ctx,BOOTSTAT_SECTOR,1,b);
    struct bootstat_record r;
    if (e) addf(&t,"[bootstat] raw sector=%u unreadable error=%d\r\n",BOOTSTAT_SECTOR,e); /* l10n-ignore: archive text */
    else if (bootstat_decode(b,&r)) {
        addf(&t,"[bootstat] raw version=%u start_in_progress=%u boots=%u completed=%u failures=%u active=",r.version,r.state,r.boots,r.completed,r.failures); /* l10n-ignore: archive text */
        class_names(&t,r.active); addf(&t," blamed="); class_names(&t,r.blamed); /* l10n-ignore: archive text */
        addf(&t," disabled="); class_names(&t,r.disabled); addf(&t," skipped="); class_names(&t,r.skipped); /* l10n-ignore: archive text */
        addf(&t," request=0x%02x update_state=%u update_fails=%u update_limit=%u update_flags=0x%x update_generation=%u auto_restarts=%u fail_count=", /* l10n-ignore: archive text */
             r.request,r.update_state,r.update_fails,r.update_limit,r.update_flags,r.update_generation,r.auto_restarts);
        for (unsigned c=0;c<BOOTSTAT_CLASSES;c++) addf(&t,"%s%u",c ? "," : "",r.fail_count[c]);
        addf(&t,"\r\n");
    } else addf(&t,"[bootstat] raw sector=%u %s\r\n",BOOTSTAT_SECTOR,bootstat_blank(b) ? "blank (no start recorded yet)" : "not a valid CBS1 record"); /* l10n-ignore: archive text */
    e=io->read(io->ctx,BLACKBOX_DESCRIPTOR,1,b);
    if (e) addf(&t,"[blackbox] raw descriptor sector=%u unreadable error=%d\r\n",BLACKBOX_DESCRIPTOR,e); /* l10n-ignore: archive text */
    else if (memcmp(b,"CBB1",4) || raw32(b+4)!=1 || raw32(b+8)!=BLACKBOX_FIRST || raw32(b+12)!=BLACKBOX_SECTORS ||
             raw32(b+508)!=hr_crc32_update(0,b,508)) addf(&t,"[blackbox] raw descriptor sector=%u not valid: no black box\r\n",BLACKBOX_DESCRIPTOR); /* l10n-ignore: archive text */
    else {
        /* One read for the ring; a failing range is read again sector by
         * sector so one bad sector costs only its own records. */
        uint8_t ok[BLACKBOX_SECTORS]; memset(ok,1,sizeof(ok));
        unsigned bad=0;
        if (io->read(io->ctx,BLACKBOX_FIRST,BLACKBOX_SECTORS,ring))
            for (unsigned i=0;i<BLACKBOX_SECTORS;i++) if ((e=io->read(io->ctx,BLACKBOX_FIRST+i,1,ring+512u*i))) {
                ok[i]=0; bad++; addf(&t,"[blackbox] raw sector=%u unreadable error=%d\r\n",BLACKBOX_FIRST+i,e); /* l10n-ignore: archive text */
            }
        uint64_t max=0, numbers[BLACKBOX_SECTORS];
        for (unsigned i=0;i<BLACKBOX_SECTORS;i++) {
            const uint8_t *q=ring+512u*i; numbers[i]=0;
            if (ok[i] && raw_record(q) && (raw_serial(q)-1)%BLACKBOX_SECTORS==i) { numbers[i]=raw_serial(q); if (numbers[i]>max) max=numbers[i]; }
        }
        uint64_t low=max>=BLACKBOX_SECTORS ? max-BLACKBOX_SECTORS+1 : 1;
        unsigned records=0;
        for (uint64_t seq=low;seq && seq<=max;seq++) {
            unsigned i=(unsigned)((seq-1)%BLACKBOX_SECTORS);
            if (numbers[i]!=seq) continue;
            const uint8_t *q=ring+512u*i; unsigned n=raw16(q+12);
            char line[512]; unsigned used=0;
            for (unsigned j=0;j<n;j++) {
                uint8_t ch=q[16+j];
                if (ch!='\n') line[used++]=(char)(ch>=32 && ch<127 ? ch : ch=='\t' ? ' ' : '?');
                if (ch=='\n' || j+1==n) { if (used) addf(&t,"[blackbox] %.*s\r\n",(int)used,line); used=0; }
            }
            records++;
        }
        addf(&t,"[blackbox] raw records=%u newest_serial=%llu unreadable_sectors=%u\r\n",records,(unsigned long long)max,bad); /* l10n-ignore: archive text */
    }
    free(ring); free(b);
    *length=t.n; return 0;
}
