#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "../desktop/utf8_match.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "reserved_name.h"
/* SPDX-License-Identifier: MIT
 * Files model. Paths are absolute POSIX paths; FAT names compare without case. */
#include "model.h"
#include "operations.h"
#include "launch_arguments.h"
#include "system_disk.h"
#include "entry_order.h"
#include "text.h"
#include "../desktop/catalog.h"
#include "../desktop/profile.h"
#include "../desktop/personal_dir.h"
#include "../desktop/system_folders.h"
#if defined(__ciuki__) || defined(__i386__)
#include <ciuki/media.h>
#include <ciuki/proc.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#else
/* Avoid mixing the target ABI's sysconf constants with glibc unistd.h. */
extern int getpid(void);
#endif
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <limits.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <locale.h>
#include "l10n.h"

static unsigned fold(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int rb_job_begin(struct fm_job *);
static void rb_job_finish(struct fm_job *);
static void rb_job_free(struct fm_job *);
static int rb_export_attach(struct fm_job *);
static void undo_root(struct fm_job *, const struct fm_frame *);
static void undo_finish(struct fm_job *);
static int undo_copying(const struct fm_job *);
static int undo_copy_prepare(struct fm_job *,const struct fm_frame *);
static int undo_copy_mark(struct fm_job *,const struct fm_frame *);
static void undo_copy_abort(struct fm_job *);
static int undo_lock(const struct fm_vfs *);
static void undo_unlock(struct fm_job *);
static void undo_forget(struct fm_job *, const char *);
static int undo_owner(uint32_t, uint32_t *, uint64_t *);
static int undo_guard(unsigned);
static int op_reg_error(uint32_t);
static int compare(const char *a, const char *b)
{
    size_t x=0,y=0;
    while (a[x] && b[y]) {
        /* filesperf: two ASCII bytes fold by arithmetic (same order as the general path below). */
        unsigned char ba=(unsigned char)a[x], bb=(unsigned char)b[y];
        if (ba<0x80 && bb<0x80) {
            unsigned xa=ba>='A' && ba<='Z' ? ba+32u : ba, xb=bb>='A' && bb<='Z' ? bb+32u : bb;
            if (xa!=xb) return xa<xb ? -1 : 1;
            x++; y++; continue;
        }
        unsigned ca=ciuki_match_fold(ciuki_match_next(a,&x)), cb=ciuki_match_fold(ciuki_match_next(b,&y));
        if (ca!=cb) return ca<cb ? -1 : 1;
    }
    return (unsigned char)a[x]-(unsigned char)b[y];
}
int fm_same_path(const char *a, const char *b) { return !compare(a, b); }
const char *fm_basename(const char *path) { const char *p = strrchr(path, '/'); return p ? p + 1 : path; }

/* fx-17b: /mnt/<letter> is a drive for A:, B: (floppies) and D:..Z:;
 * C: is "/", and /mnt/c is never published by the kernel. */
static int mnt_letter(const char *path)
{
    if (strncmp(path, "/mnt/", 5)) return 0;
    unsigned c = fold((unsigned char)path[5]);
    return c >= 'a' && c <= 'z' && c != 'c' && (!path[6] || path[6] == '/') ? (int)c : 0;
}
static size_t unc_root(const char *path)
{
    if(path[0]!='/'||path[1]!='/')return 0;
    const char *share=strchr(path+2,'/');if(!share||share==path+2||!share[1]||share[1]=='/')return 0;
    const char *end=strchr(share+1,'/');return end?(size_t)(end-path):strlen(path);
}
int fm_drive_root(const char *path)
{
    size_t root=unc_root(path);
    return !strcmp(path, "/") || (mnt_letter(path) && !path[6]) || (root&&!path[root]);
}

int fm_volume(const char *path)
{
    if (!path || path[0] != '/') return 0;
    if(unc_root(path))return FM_VOLUME_NETWORK;
    if (!strncmp(path,FM_DOS_ROOT,sizeof(FM_DOS_ROOT)-1) && (!path[sizeof(FM_DOS_ROOT)-1] || path[sizeof(FM_DOS_ROOT)-1]=='/')) return 0;
    int c = mnt_letter(path);
    return c ? c - 'a' + 'A' : 'C';
}

unsigned fm_drop_effect(int source_volume, int target_volume, unsigned keys, unsigned allowed)
{
    allowed &= FM_EFFECTS;
    if (!target_volume) return FM_EFFECT_NONE;
    unsigned wanted;
    if ((keys & (FM_KEY_CTRL | FM_KEY_SHIFT)) == (FM_KEY_CTRL | FM_KEY_SHIFT) || (keys & FM_KEY_ALT)) wanted = FM_EFFECT_LINK;
    else if (keys & FM_KEY_SHIFT) wanted = FM_EFFECT_MOVE;
    else if (keys & FM_KEY_CTRL) wanted = FM_EFFECT_COPY;
    else {
        wanted = source_volume && source_volume != FM_VOLUME_NETWORK && source_volume == target_volume ? FM_EFFECT_MOVE : FM_EFFECT_COPY;
        if (!(allowed & wanted)) wanted = allowed & FM_EFFECT_COPY ? FM_EFFECT_COPY : allowed & FM_EFFECT_MOVE ? FM_EFFECT_MOVE : allowed & FM_EFFECT_LINK;
        return wanted;
    }
    return allowed & wanted ? wanted : FM_EFFECT_NONE;
}

unsigned fm_drop_items_effect(char *const *paths, const char *types, unsigned count,
                              int target_volume, unsigned keys, unsigned allowed)
{
    if (!paths || !types || !count) return FM_EFFECT_NONE;
    for (unsigned i=0;i<count;i++) if (types[i]=='S') {
        if (keys&(FM_KEY_CTRL|FM_KEY_SHIFT)) {
            if ((keys&(FM_KEY_CTRL|FM_KEY_SHIFT))!=(FM_KEY_CTRL|FM_KEY_SHIFT)) return FM_EFFECT_NONE;
        }
        return target_volume && (allowed&FM_EFFECT_LINK) ? FM_EFFECT_LINK : FM_EFFECT_NONE;
    }
    if (!(keys & (FM_KEY_CTRL | FM_KEY_SHIFT | FM_KEY_ALT)) && target_volume && target_volume!=FM_VOLUME_NETWORK &&
        fm_volume(paths[0])!=FM_VOLUME_NETWORK && (allowed & FM_EFFECT_LINK)) {
        unsigned programs = 0;
        for (unsigned i = 0; i < count; i++) {
            if (!paths[i] || types[i] != 'F') break;
            const char *name = fm_basename(paths[i]), *ext = strrchr(name, '.');
            int program = ext && (!compare(ext,".exe") || !compare(ext,".com") ||
                                  !compare(ext,".bat") || !compare(ext,".pif"));
            /* Installed native executables have no extension. Never inspect
             * file contents from the pointer-motion path. */
            if (!program && !strncmp(paths[i],"/Programs/",10) && !strchr(paths[i]+10,'/')) program = 1;
            if (!program) break;
            programs++;
        }
        if (programs == count) return FM_EFFECT_LINK;
    }
    return fm_drop_effect(fm_volume(paths[0]),target_volume,keys,allowed);
}
unsigned fm_drop_paths_effect(char *const *paths,const char *types,unsigned count,
                              const char *destination,unsigned keys,unsigned allowed)
{
    int target=fm_volume(destination);
    if (count && paths && types && target==FM_VOLUME_NETWORK &&
        !(keys&(FM_KEY_CTRL|FM_KEY_SHIFT|FM_KEY_ALT))) {
        size_t root=unc_root(destination); int same=root!=0;
        for (unsigned i=0;i<count && same;i++) {
            size_t n=unc_root(paths[i]);
            same=n==root && types[i]!='S';
            if (same) { char a[FM_PATH],b[FM_PATH]; memcpy(a,paths[i],n);a[n]=0;memcpy(b,destination,root);b[root]=0;same=fm_same_path(a,b); }
        }
        if (same && (allowed&FM_EFFECT_MOVE)) return FM_EFFECT_MOVE;
    }
    return fm_drop_items_effect(paths,types,count,target,keys,allowed);
}

int fm_drop_check(char *const *sources, unsigned count, const char *destination, unsigned effect)
{
    if (!count || !destination || destination[0] != '/') return -EINVAL;
    unsigned already = 0;
    for (unsigned i = 0; i < count; i++) {
        if (sources[i][0] != '/' || !strcmp(sources[i], "/")) return -EINVAL;
        if ((effect & (FM_EFFECT_COPY | FM_EFFECT_MOVE)) && fm_beneath(destination, sources[i])) return -EINVAL;
        char parent[FM_PATH];
        if (!fm_parent(parent, sources[i]) && fm_same_path(parent, destination)) already++;
    }
    return effect == FM_EFFECT_MOVE && already == count ? -EEXIST : 0;
}

/* G2: the Recycle Bin's folder is a system folder at every volume root;
 * fx-sshchk item 7 and round 4: dev, mnt and tmp at the root of C:. The one
 * rule shared with the toolkit's Open/Save dialogs (system_folders.h). */
int fm_hidden(const char *parent, const char *name)
{
    return desk_system_folder(parent, name);
}

uint32_t fm_internal_attributes(const char *path)
{
    char parent[FM_PATH];
    if (!path || path[0] != '/' || !path[1] || fm_parent(parent, path)) return 0;
    return fm_hidden(parent, fm_basename(path)) ? FM_ATTR_INTERNAL : 0;
}
int fm_internal_shown(int show_hidden, int hide_system) { return !desk_view_hides(FM_ATTR_INTERNAL, show_hidden, hide_system); }
int fm_listing_hides(const char *parent, const char *name, uint32_t attributes, int show_hidden, int hide_system)
{
    if (parent && fm_hidden(parent, name)) attributes |= FM_ATTR_INTERNAL;
    return desk_view_hides(attributes, show_hidden, hide_system);
}

/* Presentation conversion only: no filesystem calls or case folding of names.
 * Drive-relative paths (C:folder) are unsupported; C: alone denotes its root. */
int fm_posix_path(char *out, const char *in)
{
    if (!in) return -EINVAL;
    if (!strncmp(in,"zip:/",5)) {
        size_t n=strlen(in);
        if (n>=FM_PATH) return -ENAMETOOLONG;
        if (!strchr(in+4,'|')) return -EINVAL;
        memmove(out,in,n+1); return 0;
    }
    char path[FM_PATH]; size_t used = 0;
    const char *p = in;
    if (!strncasecmp(in,"CiukiDOS C:",11)) {
        int n=snprintf(path,sizeof(path),FM_DOS_ROOT "/%s",in+11);
        if (n<0 || (size_t)n>=sizeof(path)) return -ENAMETOOLONG;
        return fm_posix_path(out,path);
    }
    if (!*in || !compare(in, "Computer")) { out[0] = 0; return 0; }  /* l10n-ignore */
    if (!compare(in, "Recycle Bin") || !compare(in, FM_RECYCLE)) { strcpy(out, FM_RECYCLE); return 0; }  /* l10n-ignore */
    /* fx-explorer: the namespace folders by their English names. */
    static const char *const junction_names[][2]={{"Control Panel",FM_CONTROL},{"Printers",FM_PRINTERS},  /* l10n-ignore */
        {"Network Neighborhood",FM_NETWORK},{"Entire Network",FM_ENTIRE_NETWORK}};  /* l10n-ignore */
    for (unsigned i=0;i<4;i++) if (!compare(in,junction_names[i][0])) { strcpy(out,junction_names[i][1]); return 0; }
    if (fm_is_namespace(in) && in[1]==':') {
        size_t n=strlen(in); if (n>=FM_PATH) return -ENAMETOOLONG;
        memcpy(out,in,n+1); return 0;
    }
    int unc=(in[0]=='/'||in[0]=='\\')&&(in[1]=='/'||in[1]=='\\');
    if(unc) {
        path[used++]='/';path[used++]='/';p+=2;
        if(!*p||*p=='/'||*p=='\\')return -EINVAL;
    }
    else if (in[0] != '/' && in[1] == ':') {
        unsigned drive = fold((unsigned char)in[0]);
        if (drive < 'a' || drive > 'z' || (in[2] && in[2] != '/' && in[2] != '\\')) return -EINVAL;
        if (drive != 'c') { memcpy(path, "/mnt/", 5); path[5] = (char)drive; used = 6; }
        p += 2;
    } else if (in[0] != '/') return -EINVAL;
    if(!unc)path[used++] = '/';
    for (; *p; p++) {
        char c = *p == '\\' ? '/' : *p;
        if (c == '/' && path[used - 1] == '/') continue;
        if (used + 1 >= sizeof(path)) return -ENAMETOOLONG;
        path[used++] = c;
    }
    while (used > 1 && path[used - 1] == '/') used--;
    path[used] = 0;
    /* fx-explorer: \\NAME alone is the server, whose shares Explorer lists. */
    if(unc&&!unc_root(path)&&strchr(path+2,'/'))return -EINVAL;
    memcpy(out, path, used + 1);
    return 0;
}

int fm_display_path(char *out, const char *in)
{
    char path[FM_PATH];
    int r = fm_posix_path(path, in);
    if (r) return r;
    if (!path[0]) { strcpy(out, "Computer"); return 0; }  /* l10n-ignore */
    if (!compare(path, FM_RECYCLE)) { strcpy(out, "Recycle Bin"); return 0; }  /* l10n-ignore */
    if (!compare(path, FM_CONTROL)) { strcpy(out, "Control Panel"); return 0; }  /* l10n-ignore */
    if (!compare(path, FM_PRINTERS)) { strcpy(out, "Printers"); return 0; }  /* l10n-ignore */
    if (!compare(path, FM_NETWORK)) { strcpy(out, "Network Neighborhood"); return 0; }  /* l10n-ignore */
    if (!compare(path, FM_ENTIRE_NETWORK)) { strcpy(out, "Entire Network"); return 0; }  /* l10n-ignore */
    if (fm_beneath(path, FM_ENTIRE_NETWORK)) { snprintf(out, FM_PATH, "%s", fm_basename(path)); return 0; }
    if (path[0]=='/' && path[1]=='/' && !unc_root(path)) { for(size_t i=0;i<=strlen(path);i++)out[i]=path[i]=='/'?'\\':path[i];return 0; }
    if(unc_root(path)) { for(size_t i=0;i<=strlen(path);i++)out[i]=path[i]=='/'?'\\':path[i];return 0; }
    if (!strncmp(path,FM_DOS_ROOT,sizeof(FM_DOS_ROOT)-1) && (!path[sizeof(FM_DOS_ROOT)-1] || path[sizeof(FM_DOS_ROOT)-1]=='/')) {
        const char *tail=path+sizeof(FM_DOS_ROOT)-1; if (*tail=='/') tail++;
        size_t n=strlen(tail); if (n+14>FM_PATH) return -ENAMETOOLONG;
        strcpy(out,"CiukiDOS C:\\"); size_t at=strlen(out);   /* l10n-ignore: product name and drive letter, the same in every language */
        for (size_t i=0;i<=n;i++) out[at+i]=tail[i]=='/' ? '\\' : tail[i];
        return 0;
    }
    const char *p = path + 1; char drive = 'C';
    if (mnt_letter(path)) {
        drive = (char)(fold((unsigned char)path[5]) - 'a' + 'A');
        p = path + 6; if (*p == '/') p++;
    }
    size_t n = strlen(p);
    if (n + 4 > FM_PATH) return -ENAMETOOLONG;
    out[0] = drive; out[1] = ':'; out[2] = '\\';
    for (size_t i = 0; i <= n; i++) out[i + 3] = p[i] == '/' ? '\\' : p[i];
    return 0;
}

/* fx-17: the drive a POSIX path lives on, by the same /mnt/<letter> rule as
 * fm_display_path. Pure string work: no filesystem call on the UI thread. */
char fm_drive_letter(const char *path)
{
    if (!path || path[0] != '/') return 0;
    int volume=fm_volume(path);return volume>='A' && volume<='Z' ? (char)volume : 0;
}
static int collect_volume(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct fm_volume_set *v = ctx;
    unsigned letter = fold((unsigned char)name[0]);
    if (meta->type != FM_DIR || !name[0] || name[1] || letter < 'a' || letter > 'z' || letter == 'c') return 0;
    uint32_t bit = 1u << (letter - 'a');
    if (v->seen & bit) return 0;
    v->seen |= bit;
    v->meta[letter - 'a'] = *meta;
    return 0;
}
int fm_volumes_read(const struct fm_vfs *fs, struct fm_volume_set *v)
{
    memset(v, 0, sizeof(*v));
    int r = fs->stat_path(fs->ctx, "/", &v->root);
    if (r) return r;
    r = fs->list(fs->ctx, "/mnt", FM_LIST_NAMES_ONLY, collect_volume, v);
    return r && r != -ENOENT ? r : 0;
}

/* fx-17b: slots lists drives that exist without a mounted medium (a floppy
 * drive with no diskette: Windows 98 My Computer always shows A:). Such an
 * entry has dev 0. Order: A:, B:, C:, then D:..Z:. */
int fm_volumes_emit(const struct fm_volume_set *v, uint32_t slots, fm_emit emit, void *ctx)
{
    int r;
    for (unsigned letter = 'a'; letter <= 'z'; letter++) {
        char drive[] = {(char)(letter - 'a' + 'A'), ':', 0};
        if (letter == 'c') { if ((r = emit("C:", &v->root, ctx))) return r; continue; }
        uint32_t bit = 1u << (letter - 'a');
        if (v->seen & bit) { if ((r = emit(drive, &v->meta[letter - 'a'], ctx))) return r; }
        else if (slots & bit) { struct fm_meta absent = {.type = FM_DIR}; if ((r = emit(drive, &absent, ctx))) return r; }
    }
    return 0;
}
int fm_volumes_slots(const struct fm_vfs *fs, uint32_t slots, fm_emit emit, void *ctx)
{
    struct fm_volume_set v;
    int r = fm_volumes_read(fs, &v);
    return r ? r : fm_volumes_emit(&v, slots, emit, ctx);
}
int fm_volumes(const struct fm_vfs *fs, fm_emit emit, void *ctx) { return fm_volumes_slots(fs, 0, emit, ctx); }

static const char *const computer_names[]={"Control Panel","Printers","Dial-Up Networking","Scheduled Tasks"};  /* l10n-ignore */
static const char *const computer_programs[]={"control","printers","dialup","schedtask"};
const char *fm_computer_program(const struct fm_model *m,unsigned index)
{
    if (m->path[0] || m->searching || index>=m->count || m->entries[index].meta.type!=FM_OTHER) return NULL;
    for (unsigned i=0;i<sizeof(computer_names)/sizeof(*computer_names);i++) if (!strcmp(m->entries[index].name,computer_names[i])) return computer_programs[i];
    return NULL;
}

int fm_entry_path(const struct fm_model *m, unsigned index, char *out)
{
    if (index >= m->count) return -ENOENT;
    if (fm_computer_program(m,index) || m->entries[index].shell) return -EPERM;
    if (m->entries[index].result) {
        unsigned n = m->entries[index].result - 1;
        if (n >= m->result_count || !m->result_paths || !m->result_paths[n]) return -ENOENT;
        strcpy(out, m->result_paths[n]); return 0;
    }
    if (m->entries[index].bin) {   /* G2: a Recycle Bin item is addressed by its stored path */
        const struct rb_item *item = rb_entry_item(m, &m->entries[index]);
        char dir[FM_PATH];
        if (!item || rb_item_dir(item, dir)) return -ENOENT;
        return fm_join(out, dir, item->stored);
    }
    if (m->path[0] && m->fs.physical) {   /* sec-user-05: merged view */
        char view[FM_PATH]; int r = fm_join(view, m->path, m->entries[index].name);
        return r ? r : m->fs.physical(m->fs.ctx, view, out);
    }
    return m->path[0] ? fm_join(out, m->path, m->entries[index].name) : fm_posix_path(out, m->entries[index].name);
}

int fm_valid_name(const char *name)
{
    if (!*name || !strcmp(name, ".") || !strcmp(name, "..")) return -EINVAL;
    /* FAT names are limited in UCS-2 characters, not UTF-8 bytes. Match the
     * native decoder: reject malformed, overlong and surrogate encodings. */
    unsigned units=0;
    for (const unsigned char *p=(const unsigned char *)name; *p;) {
        unsigned c=*p++;
        if (c>=0xc2 && c<=0xdf) {
            if ((*p&0xc0)!=0x80) return -EILSEQ;
            c=(c&31u)<<6; c|=*p++&63u;
        } else if (c>=0xe0 && c<=0xef) {
            unsigned lead=c;
            if ((*p&0xc0)!=0x80 || (lead==0xe0 && *p<0xa0) || (lead==0xed && *p>=0xa0)) return -EILSEQ;
            c=(c&15u)<<6; c|=*p++&63u;
            if ((*p&0xc0)!=0x80) return -EILSEQ;
            c=(c<<6)|(*p++&63u);
        } else if (c>=0x80) return -EILSEQ;
        if (c>=0xfffe) return -EILSEQ;
        if (c<32 || c==127 || (c<128 && strchr("\\/:*?\"<>|",(int)c))) return -EINVAL;
        if (++units>255) return -ENAMETOOLONG;
    }
    size_t n = strlen(name);
    if (name[n - 1] == ' ' || name[n - 1] == '.') return -EINVAL;
    if (ciuki_reserved_device_name(name)) return -EINVAL;   /* fx-f9update round 4: one rule with Mail (reserved_name.h) */
    return 0;
}

int fm_operation_result(const char *operation,const char *path,int result)
{
    if (result<0) {
        char clean[FM_PATH];unsigned i=0;int saved=errno;
        for (;path && path[i] && i+1<sizeof(clean);i++)
            clean[i]=(unsigned char)path[i]<32 || path[i]==127 ? '?' : path[i];
        clean[i]=0;
        fprintf(stderr,"[files] op=%s path=%s errno=%d\n",operation,clean,-result);
        errno=saved;
    }
    return result;
}

/* One name component under parent. fx-f9update round 2 (review r1 finding 1):
 * a component never holds '\' or ':' (Windows separators and the drive or
 * stream mark), so a joined path never depends on the C runtime or the
 * kernel refusing them. */
int fm_join(char *out, const char *parent, const char *name)
{
    if (!*name || strpbrk(name, "/\\:") || !strcmp(name, ".") || !strcmp(name, "..")) return -EINVAL;
    size_t n = strlen(parent), m = strlen(name);
    if (n + m + 2 > FM_PATH || m >= FM_NAME) return -ENAMETOOLONG;
    memmove(out, parent, n);
    if (!n || parent[n - 1] != '/') out[n++] = '/';
    memcpy(out + n, name, m + 1);
    return 0;
}

int fm_parent(char *out, const char *path)
{
    size_t n = strlen(path);
    if (n >= FM_PATH) return -ENAMETOOLONG;
    memmove(out, path, n + 1);
    size_t root=unc_root(out);if(root&&n==root)return 0;
    char *slash = strrchr(out, '/');
    if (!slash) return -EINVAL;
    if (slash == out) out[1] = 0; else *slash = 0;
    return 0;
}

int fm_beneath(const char *path, const char *parent)
{
    size_t n = strlen(parent);
    if (n == 1 && parent[0] == '/') return path[0] == '/';
    for (size_t i = 0; i < n; i++) if (fold((unsigned char)path[i]) != fold((unsigned char)parent[i])) return 0;
    return !path[n] || path[n] == '/';
}

static const char *suffix(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && dot != name && dot[1] ? dot + 1 : NULL;
}

static const struct { const char *ext, *type; enum fm_kind kind; } types[] = {
    {"txt", N_("Text Document"), FM_KIND_TEXT}, {"md", N_("Markdown Document"), FM_KIND_TEXT},
    {"log", N_("Log File"), FM_KIND_TEXT}, {"cfg", N_("Configuration Settings"), FM_KIND_TEXT},
    {"ini", N_("Configuration Settings"), FM_KIND_TEXT}, {"conf", N_("Configuration Settings"), FM_KIND_TEXT},
    {"csv", N_("CSV Document"), FM_KIND_TEXT}, {"json", N_("JSON Document"), FM_KIND_TEXT},
    {"lua", N_("Lua Script"), FM_KIND_SCRIPT}, {"c", N_("C Source File"), FM_KIND_SCRIPT},
    {"h", N_("C Header File"), FM_KIND_SCRIPT}, {"asm", N_("Assembly Source File"), FM_KIND_SCRIPT},
    {"bat", N_("MS-DOS Batch File"), FM_KIND_SCRIPT}, {"sh", N_("Shell Script"), FM_KIND_SCRIPT},
    {"htm", N_("HTML Document"), FM_KIND_TEXT}, {"html", N_("HTML Document"), FM_KIND_TEXT},
    {"bmp", N_("Bitmap Image"), FM_KIND_IMAGE}, {"png", N_("PNG Image"), FM_KIND_IMAGE},
    {"tif", N_("TIFF Image"), FM_KIND_IMAGE}, {"tiff", N_("TIFF Image"), FM_KIND_IMAGE},
    {"xrgb", N_("XRGB Image"), FM_KIND_IMAGE}, {"pcx", N_("PCX Image"), FM_KIND_IMAGE},
    {"mp3", N_("MP3 Audio"), FM_KIND_AUDIO}, {"ogg", N_("Ogg Vorbis Audio"), FM_KIND_AUDIO},
    {"m3u", N_("Music Playlist"), FM_KIND_AUDIO},
    {"wav", N_("Wave Sound"), FM_KIND_AUDIO}, {"mid", N_("MIDI Sequence"), FM_KIND_AUDIO},
    {"rmi", N_("MIDI Sequence"), FM_KIND_AUDIO}, {"sf2", N_("SoundFont Bank"), FM_KIND_FILE},
    {"sf3", N_("SoundFont Bank"), FM_KIND_FILE},
    {"com", N_("MS-DOS Application"), FM_KIND_APP}, {"exe", N_("Application"), FM_KIND_APP},
    {"elf", N_("ELF Program"), FM_KIND_FILE}, {"img", N_("Disk Image"), FM_KIND_FILE},
    {"lnk", N_("Shortcut"), FM_KIND_FILE}, {"pif", N_("MS-DOS Shortcut"), FM_KIND_APP},
    {"iso", N_("CD-ROM Image"), FM_KIND_FILE}, {"zip", N_("ZIP Archive"), FM_KIND_FILE},
    {"cup", N_("CiukiOS Update Package"), FM_KIND_FILE},   /* fx-updatedist: opens in CiukiOS Update (HKCR\.cup) */
};

/* filesperf: index of the registered type of an extension, or -1. Every table
 * extension is at most four ASCII letters or digits, so a longer or non-ASCII
 * suffix is looked up only when it could fold onto one (the general compare);
 * the usual case (a library, a driver, a number) costs one lower-casing and
 * one first-letter test per row instead of forty Unicode folds. */
static int type_index(const char *ext)
{
    size_t n = strlen(ext);
    int ascii = 1;
    for (size_t i = 0; i < n; i++) if ((unsigned char)ext[i] >= 0x80) { ascii = 0; break; }
    if (ascii) {
        char low[8];
        if (n > 4) return -1;
        for (size_t i = 0; i <= n; i++) low[i] = (char)(ext[i] >= 'A' && ext[i] <= 'Z' ? ext[i] + 32 : ext[i]);
        for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++)
            if (types[i].ext[0] == low[0] && !strcmp(types[i].ext, low)) return (int)i;
        return -1;
    }
    /* fx-f9update round 5: a non-ASCII suffix is compared by the registry's rule (sdk/libreg/extfold.h), the one HKCR
     * applies to the same name. fx-regcase: that rule is Windows' (no non-ASCII character equals an ASCII letter),
     * so "x.\u017Fh" and "x.ln\u212A" reach no type here, as on Windows XP. */
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) if (ciuki_reg_name_is(ext, types[i].ext)) return (int)i;
    return -1;
}

enum fm_kind fm_kind(const struct fm_entry *e)
{
    if (e->meta.type == FM_DIR) return FM_KIND_FOLDER;
    if (e->meta.exec) return FM_KIND_APP;
    const char *ext = suffix(e->name);
    int at = ext ? type_index(ext) : -1;
    return at >= 0 ? types[at].kind : FM_KIND_FILE;
}

int fm_hidden_extension(const struct fm_model *m,const struct fm_entry *e)
{
    if (e->meta.type!=FM_FILE) return 0;
    const char *ext=strrchr(e->name,'.');
    if (!ext || ext==e->name) return 0;
    return ciuki_reg_name_is(ext+1,"lnk") || (m->hide_extensions && (e->registered || fm_kind(e)!=FM_KIND_FILE));
}

const char *fm_type_name(const struct fm_entry *e, char *buffer, size_t size)
{
    if (e->meta.type == FM_DIR) return e->meta.attributes & FM_ATTR_VIEW ? _("Folder Shortcut") : _("File Folder");
    if (e->meta.type != FM_FILE) return _("Device");
    if (fm_entry_type(e)[0]) return e->registered_type;
    if (e->meta.exec) return _("Application");
    const char *ext = suffix(e->name);
    if (!ext) return _("File");
    int at = type_index(ext);
    if (at >= 0) return _(types[at].type);
    char upper[9]; size_t n = 0;
    for (; ext[n] && n + 6 < size && n < 8; n++) upper[n] = (char)(ext[n] >= 'a' && ext[n] <= 'z' ? ext[n] - 32 : ext[n]);
    upper[n] = 0;
    snprintf(buffer, size, _("%s File"), upper);
    return buffer;
}

struct listing { struct fm_entry *entries; unsigned count, capacity; struct rb_item *bin; unsigned bin_count;
                 struct fm_shells shells;   /* fx-explorerperf round 2: compact (model.h) */
                 /* fx-bigfolders: fm_model.progress of a plain folder listing; next_progress: the count of the next call */
                 int (*progress)(void *, const char *, const struct fm_entry *, unsigned, const struct rb_item *); void *progress_ctx;
                 const char *path; unsigned next_progress;
                 uint32_t *fold_slots; unsigned fold_mask; };   /* fx-explorerperf: collect_shell's names by folded hash */
static int rb_list_into(const struct fm_vfs *fs, uint32_t fixed, struct listing *l);
static int collect(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct listing *l = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (!*name || strlen(name) >= FM_NAME || strchr(name, '/')) return -EIO;
    if (l->count >= FM_LISTING_MAX) return -E2BIG;
    if (l->count == l->capacity) {
        unsigned cap = l->capacity ? l->capacity * 2 : 32;
        if (cap > FM_LISTING_MAX) cap = FM_LISTING_MAX;
        struct fm_entry *p = fm_entries_resize(l->entries, cap);
        if (!p) return -ENOMEM;
        l->entries = p; l->capacity = cap;
    }
    struct fm_entry *e = &l->entries[l->count++];
    memset(e, 0, sizeof(*e)); e->meta = *meta;
    if (!(e->name = fm_entries_name(l->entries, name))) { l->count--; return -ENOMEM; }
    if (l->progress && l->count >= l->next_progress) {
        l->next_progress = l->count > FM_LISTING_MAX / FM_PROGRESS_GROWTH ? FM_LISTING_MAX : l->count * FM_PROGRESS_GROWTH;
        int r = l->progress(l->progress_ctx, l->path, l->entries, l->count, NULL);
        /* fx-explorerperf round 3: a positive answer is "not yet: again at that count" (model.h) */
        if (r > 0) { l->next_progress = (unsigned)r > l->count ? (unsigned)r : l->count + 1; return 0; }
        return r;
    }
    return 0;
}
static int collect_walk(const char *name, const struct fm_meta *meta, void *ctx)
{ return meta->attributes & FM_ATTR_VIEW ? 0 : collect(name,meta,ctx); }
static int listing(struct fm_vfs *fs, const char *path, struct listing *l)
{
    memset(l, 0, sizeof(*l));
    int r = fs->list(fs->ctx, path, FM_LIST_METADATA, collect_walk, l);
    if (r) { fm_entries_free(l->entries); memset(l, 0, sizeof(*l)); }
    return r;
}

/* Walks include hidden files, but skip namespace views. Browsers use collect
 * directly and continue to show views as folders. */
/* fx-explorer: shell namespace items become entries with a record behind
 * them. Names stay unique so refresh and selection keep their identity. */
/* fx-explorerperf: a hash of a name's characters folded exactly as compare() folds them, so names compare() finds
 * equal hash alike: a namespace listing (a compressed folder of 4,000 members) finds a repeated name through it
 * instead of comparing every new item with every earlier one (8 million comparisons for 4,000 items). */
static uint32_t fold_hash(const char *s)
{
    uint32_t h = 2166136261u; size_t i = 0;
    while (s[i]) {
        unsigned char b = (unsigned char)s[i]; unsigned c;
        if (b < 0x80) { c = b >= 'A' && b <= 'Z' ? b + 32u : b; i++; }
        else c = ciuki_match_fold(ciuki_match_next(s, &i));
        h = (h ^ c) * 16777619u;
    }
    return h;
}
static int fold_slots_grow(struct listing *l)
{
    unsigned cap = l->fold_mask ? (l->fold_mask + 1) * 2 : 256;
    uint32_t *slots = calloc(cap, sizeof(*slots)); if (!slots) return -ENOMEM;
    for (unsigned i = 0; i < l->count; i++) {
        unsigned at = fold_hash(l->entries[i].name) & (cap - 1);
        while (slots[at]) at = (at + 1) & (cap - 1);
        slots[at] = i + 1;
    }
    free(l->fold_slots); l->fold_slots = slots; l->fold_mask = cap - 1; return 0;
}
static int collect_shell(void *ctx, const struct fm_shell_item *item)
{
    struct listing *l = ctx;
    if (!item || !item->name[0] || strlen(item->name) >= FM_NAME) return -EIO;
    /* The entry name is only a key: a displayed name may contain '/' ("Add/
     * Remove Programs", "Generic / Text Only"); rows show item->name. */
    char key[FM_NAME]; snprintf(key, sizeof(key), "%s", item->name);
    for (char *p = key; *p; p++) if (*p == '/') *p = '\\';
    unsigned hash_at = 0; int hashed = l->count >= 32;
    if (hashed && (!l->fold_slots || 2u * (l->count + 1) > l->fold_mask + 1) && fold_slots_grow(l)) return -ENOMEM;
    if (hashed) {
        for (hash_at = fold_hash(key) & l->fold_mask; l->fold_slots[hash_at]; hash_at = (hash_at + 1) & l->fold_mask)
            if (!compare(l->entries[l->fold_slots[hash_at] - 1].name, key)) return 0;
    } else for (unsigned i = 0; i < l->count; i++) if (!compare(l->entries[i].name, key)) return 0;
    if (l->shells.count >= FM_LISTING_MAX) return -E2BIG;
    struct fm_meta meta = {.type = item->target[0] || item->folder ? FM_DIR : FM_OTHER};
    unsigned before = l->count;
    int r = collect(key, &meta, l);
    if (r) return r;
    if (l->count == before) return 0;   /* "." and ".." are not entries */
    if ((r = fm_shells_add(&l->shells, item))) { l->count--; return r; }   /* the entry's name stays in the pool, unused */
    if (hashed) l->fold_slots[hash_at] = l->count;   /* the entry collect() appended */
    l->entries[l->count - 1].shell = l->shells.count;
    return 0;
}
static void listing_free(struct listing *l) { fm_entries_free(l->entries); free(l->bin); fm_shells_free(&l->shells); free(l->fold_slots); memset(l, 0, sizeof(*l)); }
/* ---- fx-explorerperf round 2: compact namespace items (model.h struct fm_shells) ---- */
void fm_shells_free(struct fm_shells *s) { if (!s) return; free(s->record); free(s->pool); memset(s, 0, sizeof(*s)); }
size_t fm_shells_bytes(const struct fm_shells *s) { return s ? (size_t)s->capacity * sizeof(*s->record) + s->size : 0; }
static const char *shell_field(const struct fm_shell_item *item, unsigned k)
{
    switch (k) {
    case FM_SHELL_NAME: return item->name;
    case FM_SHELL_TARGET: return item->target;
    case FM_SHELL_PROGRAM: return item->program;
    case FM_SHELL_ICON: return item->icon;
    case FM_SHELL_TYPE: return item->type;
    case FM_SHELL_COMMENT: return item->comment;
    default: return item->argument[k - FM_SHELL_ARGUMENT];
    }
}
#define SHELL_FIELD_SIZE(f) sizeof(((struct fm_shell_item *)0)->f)
static size_t shell_field_size(unsigned k)
{
    switch (k) {
    case FM_SHELL_NAME: return SHELL_FIELD_SIZE(name);
    case FM_SHELL_TARGET: return SHELL_FIELD_SIZE(target);
    case FM_SHELL_PROGRAM: return SHELL_FIELD_SIZE(program);
    case FM_SHELL_ICON: return SHELL_FIELD_SIZE(icon);
    case FM_SHELL_TYPE: return SHELL_FIELD_SIZE(type);
    case FM_SHELL_COMMENT: return SHELL_FIELD_SIZE(comment);
    default: return SHELL_FIELD_SIZE(argument[0]);
    }
}
int fm_shells_add(struct fm_shells *s, const struct fm_shell_item *item)
{
    if (s->count == s->capacity) {
        unsigned cap = s->capacity ? s->capacity * 2 : 16;
        if (cap > FM_LISTING_MAX) return -E2BIG;
        struct fm_shell_record *p = realloc(s->record, (size_t)cap * sizeof(*p));
        if (!p) return -ENOMEM;
        s->record = p; s->capacity = cap;
    }
    struct fm_shell_record *r = &s->record[s->count];
    uint32_t used = s->used, recent[FM_SHELL_TEXTS][2];
    memcpy(recent, s->recent, sizeof(recent));
    for (unsigned k = 0; k < FM_SHELL_TEXTS; k++) {
        const char *text = shell_field(item, k); size_t n = strnlen(text, shell_field_size(k));
        if (n >= shell_field_size(k)) { s->used = used; memcpy(s->recent, recent, sizeof(recent)); return -EIO; }   /* not terminated: the provider's bug */
        if (!n) { r->text[k] = 0; continue; }
        /* the texts the last items used (a compressed folder's two types and icons alternate) are shared */
        if (s->recent[k][0] && !strcmp(s->pool + s->recent[k][0], text)) { r->text[k] = s->recent[k][0]; continue; }
        if (s->recent[k][1] && !strcmp(s->pool + s->recent[k][1], text)) {
            r->text[k] = s->recent[k][1]; s->recent[k][1] = s->recent[k][0]; s->recent[k][0] = r->text[k]; continue;
        }
        if ((uint64_t)s->used + n + 1 > UINT32_MAX) { s->used = used; memcpy(s->recent, recent, sizeof(recent)); return -E2BIG; }
        if (!s->size || s->used + n + 1 > s->size) {
            uint64_t size = s->size ? s->size : 1024;
            while (size < (uint64_t)s->used + n + 1) size *= 2;
            if (size > UINT32_MAX) size = UINT32_MAX;
            char *pool = realloc(s->pool, (size_t)size);
            if (!pool) { s->used = used; memcpy(s->recent, recent, sizeof(recent)); return -ENOMEM; }
            if (!s->size) { pool[0] = 0; if (!s->used) s->used = 1; }   /* offset 0 is "" */
            s->pool = pool; s->size = (uint32_t)size;
        }
        r->text[k] = s->used; memcpy(s->pool + s->used, text, n + 1); s->used += (uint32_t)n + 1;
        s->recent[k][1] = s->recent[k][0]; s->recent[k][0] = r->text[k];
    }
    r->rank = item->rank; r->folder = item->folder;
    s->count++;
    return 0;
}
int fm_shells_dup(struct fm_shells *to, const struct fm_shells *from)
{
    memset(to, 0, sizeof(*to));
    if (!from->count) return 0;
    to->record = malloc((size_t)from->count * sizeof(*to->record));
    to->pool = from->size ? malloc(from->used) : NULL;
    if (!to->record || (from->size && !to->pool)) { fm_shells_free(to); return -ENOMEM; }
    memcpy(to->record, from->record, (size_t)from->count * sizeof(*to->record));
    if (from->size) memcpy(to->pool, from->pool, from->used);
    to->count = to->capacity = from->count; to->used = to->size = from->size ? from->used : 0;
    return 0;
}
/* The same items in the same order (two listings built from the same data store the same records and pool). */
int fm_shells_same(const struct fm_shells *a, const struct fm_shells *b)
{
    if (a->count != b->count) return 0;
    if (!a->count) return 1;
    if (!memcmp(a->record, b->record, (size_t)a->count * sizeof(*a->record)) && a->used == b->used && (!a->used || !memcmp(a->pool, b->pool, a->used))) return 1;
    for (unsigned i = 0; i < a->count; i++) {
        const struct fm_shell_record *x = &a->record[i], *y = &b->record[i];
        if (x->rank != y->rank || x->folder != y->folder) return 0;
        for (unsigned k = 0; k < FM_SHELL_TEXTS; k++) if (strcmp(x->text[k] ? a->pool + x->text[k] : "", y->text[k] ? b->pool + y->text[k] : "")) return 0;
    }
    return 1;
}
static const char *shell_text(const struct fm_model *m, unsigned record, unsigned k)
{ uint32_t at = m->shells.record[record].text[k]; return at ? m->shells.pool + at : ""; }
/* The model takes a listing's items; the views ring exists whenever items do (fm_entry_shell never fails for one). */
static int shells_install(struct fm_model *m, struct fm_shells *s)
{
    if (s->count && !m->shell_views && !(m->shell_views = calloc(1, sizeof(*m->shell_views)))) return -ENOMEM;
    fm_shells_free(&m->shells); m->shells = *s; m->shell_count = s->count; memset(s, 0, sizeof(*s));
    return 0;
}
int fm_is_namespace(const char *path)
{
    if (!path) return 0;
    if (!strncmp(path,"zip:/",5) && strchr(path+4,'|')) return 1;
    static const char *const roots[] = {FM_CONTROL, FM_PRINTERS, FM_NETWORK};
    for (unsigned i = 0; i < 3; i++) if (!compare(path, roots[i]) || fm_beneath(path, roots[i])) return 1;
    return path[0] == '/' && path[1] == '/' && path[2] && path[2] != '/' && !strchr(path + 2, '/');
}
int fm_namespace_claim(const struct fm_model *m, const char *path, int *augment)
{
    int dummy; if (!augment) augment = &dummy;
    for (unsigned i = 0; m && path && i < m->namespace_count; i++) {
        *augment = 0;
        if (m->namespaces[i].claims && m->namespaces[i].claims(m->namespaces[i].ctx, path, augment) > 0) return (int)i + 1;
    }
    *augment = 0; return 0;
}
const char *fm_entry_shell_text(const struct fm_model *m, unsigned index, unsigned field)
{
    if (!m || index >= m->count || !m->entries[index].shell || m->entries[index].shell > m->shell_count || field >= FM_SHELL_TEXTS) return NULL;
    return shell_text(m, m->entries[index].shell - 1, field);
}
const struct fm_shell_item *fm_entry_shell(const struct fm_model *m, unsigned index)
{
    if (!m || index >= m->count || !m->entries[index].shell || m->entries[index].shell > m->shell_count || !m->shell_views) return NULL;
    /* fx-explorerperf round 2: composed from the compact record into the next of FM_SHELL_VIEWS views (a caller uses
     * an item while it handles it; none keeps more than FM_SHELL_VIEWS at once) */
    unsigned record = m->entries[index].shell - 1;
    struct fm_shell_item *v = &m->shell_views->item[m->shell_views->next++ % FM_SHELL_VIEWS];
    for (unsigned k = 0; k < FM_SHELL_TEXTS; k++) {
        const char *text = shell_text(m, record, k); size_t n = strlen(text), cap = shell_field_size(k);
        if (n >= cap) n = cap - 1;
        char *field = (char *)shell_field(v, k); memcpy(field, text, n); field[n] = 0;
    }
    v->rank = m->shells.record[record].rank; v->folder = m->shells.record[record].folder;
    return v;
}
static int browser_listing(const struct fm_model *m, struct fm_vfs *fs, const char *path, uint32_t fixed, struct listing *l, uint32_t slots, int show_hidden, int hide_system)
{
    int r, augment = 0, provider = fm_namespace_claim(m, path, &augment);
    if (provider) {
        const struct fm_namespace *ns = &m->namespaces[provider - 1];
        memset(l, 0, sizeof(*l));
        r = ns->list ? ns->list(ns->ctx, path, fs, collect_shell, l) : -ENOSYS;
        free(l->fold_slots); l->fold_slots = NULL; l->fold_mask = 0;
        if (r) { listing_free(l); return r; }
        if (!augment) { fm_registered_types(l->entries, l->count); return 0; }
        struct listing files;
        memset(&files, 0, sizeof(files));
        r = fs->list(fs->ctx, path, FM_LIST_NAMES_ONLY, collect, &files);
        if (r) { listing_free(&files); listing_free(l); return r; }
        /* fx-bigfolders: a file is compared with the namespace items only (a folder's own names are unique), so a
         * Desktop of 50,000 files costs 50,000 x (a few items), not 50,000^2 / 2 comparisons. */
        const unsigned items = l->count;
        for (unsigned i = 0; !r && i < files.count; i++) {
            const struct fm_entry *e = &files.entries[i];
            if (fm_listing_hides(path, e->name, e->meta.attributes, show_hidden, hide_system)) continue;
            int duplicate = 0;
            for (unsigned j = 0; j < items && !duplicate; j++) if (!compare(l->entries[j].name, e->name)) duplicate = 1;
            if (!duplicate) r = collect(e->name, &e->meta, l);
        }
        listing_free(&files);
        if (r) { listing_free(l); return r; }
        fm_registered_types(l->entries, l->count);
        for (unsigned i = 0; i < l->count; i++) if (l->entries[i].shell) l->entries[i].registered = 0;
        return 0;
    }
    if (fm_is_namespace(path)) { memset(l, 0, sizeof(*l)); return -ENOENT; }
    if (fm_is_recycle(path)) {
        memset(l, 0, sizeof(*l));
        /* fx-bigfolders round 3: a large bin shows its first items while the rest is read, as a folder */
        if (m && m->progress) { l->progress = m->progress; l->progress_ctx = m->progress_ctx; l->path = path; l->next_progress = FM_PROGRESS_FIRST; }
        return rb_list_into(fs, fixed, l);   /* its entries are never hidden */
    }
    if (!path[0]) {
        memset(l, 0, sizeof(*l));
        r = m && m->volumes ? fm_volumes_emit(m->volumes, slots, collect, l) : fm_volumes_slots(fs, slots, collect, l);
        struct fm_meta launcher={.type=FM_OTHER};
        for (unsigned i=0;!r && i<sizeof(computer_names)/sizeof(*computer_names);i++) r=collect(computer_names[i],&launcher,l);
        if (r) { fm_entries_free(l->entries); memset(l, 0, sizeof(*l)); }
    } else {
        memset(l, 0, sizeof(*l));
        if (m && m->progress) { l->progress = m->progress; l->progress_ctx = m->progress_ctx; l->path = path; l->next_progress = FM_PROGRESS_FIRST; }
        r = fs->list(fs->ctx, path, FM_LIST_NAMES_ONLY, collect, l);
        if (r) { fm_entries_free(l->entries); memset(l, 0, sizeof(*l)); }
        l->progress = NULL;
    }
    if (!r) {
        unsigned count = 0;
        for (unsigned i = 0; i < l->count; i++)
            if (!fm_listing_hides(path, l->entries[i].name, l->entries[i].meta.attributes, show_hidden, hide_system)) {
                if (count != i) l->entries[count] = l->entries[i];   /* filesperf: no 1,192-byte self copy per kept entry */
                count++;
            }
        l->count = count;
        fm_registered_types(l->entries,l->count);
    }
    return r;
}

struct resolve { const char *want; char *found; };
static int match(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct resolve *r = ctx;
    if (meta->type == FM_DIR && !compare(name, r->want) && !r->found[0]) snprintf(r->found, FM_NAME, "%s", name);
    return 0;
}

/* Lexical normalisation, then each component takes its stored spelling. */
int fm_canonical(const struct fm_vfs *fs, const char *in, char *out)
{
    if (in && fm_is_recycle(in)) { strcpy(out, FM_RECYCLE); return 0; }
    if (in && fm_is_namespace(in) && strlen(in) < FM_PATH) { if (out != in) strcpy(out, in); return 0; }
    if (!in || in[0] != '/' || strlen(in) >= FM_PATH) return in && in[0] && in[0] != '/' ? -ENOENT : -EINVAL;
    char result[FM_PATH] = "/";size_t root=unc_root(in);
    if (!strncmp(in,FM_DOS_ROOT,sizeof(FM_DOS_ROOT)-1) && (!in[sizeof(FM_DOS_ROOT)-1] || in[sizeof(FM_DOS_ROOT)-1]=='/')) root=sizeof(FM_DOS_ROOT)-1;
    if(in[1]=='/'&&!root)return -EINVAL;
    if(root) { memcpy(result,in,root);result[root]=0; }
    for (const char *p = in+(root?root:0); *p;) {
        while (*p == '/') p++;
        size_t n = strcspn(p, "/");
        if (!n) break;
        char part[FM_NAME];
        if (n >= sizeof(part)) return -ENAMETOOLONG;
        memcpy(part, p, n); part[n] = 0; p += n;
        if (!strcmp(part, ".")) continue;
        if (!strcmp(part, "..")) { if(root&&strlen(result)==root)return -EACCES;fm_parent(result, result); continue; }
        char found[FM_NAME] = ""; struct resolve r = {part, found};
        int e = fs->list(fs->ctx, result, FM_LIST_NAMES_ONLY, match, &r);
        if (e) return e;
        char next[FM_PATH];
        if (!found[0]) {
            /* fx-areafix1 (LIFE): a kernel view (layout 1, docs/validation/fx-layout.md R3-2/R3-7:
             * /Documents -> /CiukiOS/Shared/Documents, /tmp, /System) resolves on lookup but is
             * not an entry of its parent's listing. Trial run d040c98b: "files /Documents" said
             * "Cannot find" and fell back to C:\. A directory the lookup resolves keeps the
             * spelling given; a name that resolves to nothing stays ENOENT. */
            struct fm_meta view;
            if ((e = fm_join(next, result, part))) return e;
            if (fs->stat_path(fs->ctx, next, &view) || view.type != FM_DIR) return -ENOENT;
            strcpy(result, next);
            continue;
        }
        if ((e = fm_join(next, result, found))) return e;
        strcpy(result, next);
    }
    struct fm_meta meta;
    int e = fs->stat_path(fs->ctx, result, &meta);
    if (e) return e;
    if (meta.type != FM_DIR) return -ENOTDIR;
    strcpy(out, result);
    return 0;
}

/* filesperf3: the process's registered type names, one immutable copy each (fm_entry.registered_type). The
 * registry holds tens of file types; the table is bounded and a name past its end shows the generic type. */
#define FM_TYPE_NAMES 1024u
static struct { pthread_mutex_t lock; const char *names[FM_TYPE_NAMES]; unsigned count; } fm_types = {.lock = PTHREAD_MUTEX_INITIALIZER};
const char *fm_type_intern(const char *name)
{
    if (!name || !name[0]) return "";
    pthread_mutex_lock(&fm_types.lock);
    const char *found = NULL;
    for (unsigned i = 0; i < fm_types.count && !found; i++) if (!strcmp(fm_types.names[i], name)) found = fm_types.names[i];
    if (!found && fm_types.count < FM_TYPE_NAMES && (found = strdup(name))) fm_types.names[fm_types.count++] = found;
    pthread_mutex_unlock(&fm_types.lock);
    return found;
}
/* fx-sshchk round 6: "Hide protected operating system files" is on by
 * default, as Windows (ShowSuperHidden 0). */
void fm_init(struct fm_model *m, const struct fm_vfs *fs) { memset(m, 0, sizeof(*m)); m->fs = *fs; strcpy(m->path, "/"); m->hide_system = 1; }

void fm_clipboard_clear(struct fm_model *m)
{
    for (unsigned i = 0; i < m->clipboard_count; i++) free(m->clipboard[i]);
    free(m->clipboard); m->clipboard = NULL; m->clipboard_count = 0; m->cut = 0;
}
/* ---- filesperf4: entry arrays with their name pool ----
 * The pool is a list of chunks owned by a header placed just before the array, so the array and its names are one
 * object whichever structure holds the pointer. Chunks never move (a grown array keeps its names) and double from
 * 1 KiB to 16 KiB, so a 17-entry folder costs one small chunk and a 1,103-name folder two or three. */
#define FM_POOL_FIRST 1024u
#define FM_POOL_MAX 16384u
#define FM_HEAD_MAGIC 0x464d4e50u
struct fm_name_chunk { struct fm_name_chunk *next; size_t used, size; char text[]; };
struct fm_entries_head { struct fm_name_chunk *chunks; size_t total; uint32_t magic; };
#define FM_HEAD_BYTES ((sizeof(struct fm_entries_head) + 15u) & ~(size_t)15u)
static struct fm_entries_head *head_of(const struct fm_entry *entries)
{
    struct fm_entries_head *h = (struct fm_entries_head *)((char *)entries - FM_HEAD_BYTES);
    if (h->magic != FM_HEAD_MAGIC) abort();   /* an array that was not allocated by fm_entries_resize */
    return h;
}
struct fm_entry *fm_entries_resize(struct fm_entry *entries, unsigned capacity)
{
    if (capacity > FM_LISTING_MAX) return NULL;   /* fx-bigfolders: keeps the byte count inside 32 bits of size_t */
    struct fm_entries_head *old = entries ? head_of(entries) : NULL;
    struct fm_entries_head *h = realloc(old, FM_HEAD_BYTES + (size_t)capacity * sizeof(struct fm_entry));
    if (!h) return NULL;
    if (!old) { memset(h, 0, sizeof(*h)); h->magic = FM_HEAD_MAGIC; }
    return (struct fm_entry *)((char *)h + FM_HEAD_BYTES);
}
const char *fm_entries_name(struct fm_entry *entries, const char *name)
{
    struct fm_entries_head *h = head_of(entries);
    size_t n = strlen(name) + 1;
    struct fm_name_chunk *c = h->chunks;
    if (!c || c->size - c->used < n) {
        size_t size = c ? c->size * 2 : FM_POOL_FIRST;
        if (size > FM_POOL_MAX) size = FM_POOL_MAX;
        if (size < n) size = n;
        struct fm_name_chunk *fresh = malloc(sizeof(*fresh) + size);
        if (!fresh) return NULL;
        fresh->next = h->chunks; fresh->used = 0; fresh->size = size; h->chunks = c = fresh; h->total += size;
    }
    char *at = c->text + c->used; memcpy(at, name, n); c->used += n;
    return at;
}
struct fm_entry *fm_entries_dup(const struct fm_entry *entries, unsigned count, unsigned capacity)
{
    if (capacity < count) capacity = count;
    struct fm_entry *copy = fm_entries_resize(NULL, capacity);
    if (!copy) return NULL;
    for (unsigned i = 0; i < count; i++) {
        copy[i] = entries[i];
        if (!(copy[i].name = fm_entries_name(copy, entries[i].name))) { fm_entries_free(copy); return NULL; }
    }
    return copy;
}
void fm_entries_free(struct fm_entry *entries)
{
    if (!entries) return;
    struct fm_entries_head *h = head_of(entries);
    for (struct fm_name_chunk *c = h->chunks, *next; c; c = next) { next = c->next; free(c); }
    h->magic = 0;
    free(h);
}
size_t fm_entries_pool_bytes(const struct fm_entry *entries) { return entries ? head_of(entries)->total : 0; }
/* ---- fx-bigfolders: exact-name index of an entry array (open addressing, FNV-1a, at most half full) ---- */
uint32_t fm_name_hash(const char *name)
{
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) hash = (hash ^ *p) * 16777619u;
    return hash;
}
static int name_index_size(struct fm_name_index *x, unsigned count)
{
    unsigned size = 64;
    while (size < 2u * count && size < (FM_LISTING_MAX << 1)) size <<= 1;
    uint32_t *slots = calloc(size, sizeof(*slots));
    if (!slots) return -ENOMEM;
    free(x->slots); x->slots = slots; x->mask = size - 1; x->count = 0;
    return 0;
}
static void name_index_put(struct fm_name_index *x, const struct fm_entry *entries, unsigned i)
{
    unsigned slot = fm_name_hash(entries[i].name) & x->mask;
    while (x->slots[slot]) slot = (slot + 1) & x->mask;
    x->slots[slot] = i + 1; x->count++;
}
int fm_name_index_build(struct fm_name_index *x, const struct fm_entry *entries, unsigned count)
{
    memset(x, 0, sizeof(*x));
    if (count > FM_LISTING_MAX || name_index_size(x, count)) return -ENOMEM;
    for (unsigned i = 0; i < count; i++) name_index_put(x, entries, i);
    return 0;
}
int fm_name_index_reserve(struct fm_name_index *x, unsigned count)
{
    memset(x, 0, sizeof(*x));
    return count > FM_LISTING_MAX ? -E2BIG : name_index_size(x, count);
}
int fm_name_index_add(struct fm_name_index *x, const struct fm_entry *entries, unsigned i)
{
    if (i >= FM_LISTING_MAX) return -E2BIG;
    if (!x->slots || 2u * (x->count + 1) > x->mask + 1) {   /* grow: every earlier entry (0..i-1) goes in again */
        struct fm_name_index grown = {0};
        if (name_index_size(&grown, 2u * (x->count + 1))) return -ENOMEM;
        for (unsigned k = 0; x->slots && k <= x->mask; k++) if (x->slots[k]) name_index_put(&grown, entries, x->slots[k] - 1);
        free(x->slots); *x = grown;
    }
    name_index_put(x, entries, i);
    return 0;
}
int fm_name_index_find(const struct fm_name_index *x, const struct fm_entry *entries, const char *name)
{
    if (!x->slots) return -1;
    for (unsigned slot = fm_name_hash(name) & x->mask; x->slots[slot]; slot = (slot + 1) & x->mask)
        if (!strcmp(entries[x->slots[slot] - 1].name, name)) return (int)x->slots[slot] - 1;
    return -1;
}
void fm_name_index_free(struct fm_name_index *x) { free(x->slots); memset(x, 0, sizeof(*x)); }
void fm_result_paths_free(char **paths, unsigned count) { for (unsigned i = 0; paths && i < count; i++) free(paths[i]); free(paths); }
void fm_destroy(struct fm_model *m) { fm_entries_free(m->entries); free(m->bin); fm_shells_free(&m->shells); free(m->shell_views); fm_result_paths_free(m->result_paths, m->result_count); fm_clipboard_clear(m); memset(m, 0, sizeof(*m)); }

static int result_location_order(const char *a, const char *b)
{
    size_t na = (size_t)(strrchr(a, '/') - a), nb = (size_t)(strrchr(b, '/') - b), i = 0;
    while (i < na && i < nb) {
        int difference = (int)fold((unsigned char)a[i]) - (int)fold((unsigned char)b[i]);
        if (difference) return difference;
        i++;
    }
    return na < nb ? -1 : na > nb;
}

/* G2: in the Recycle Bin the name is the original one and two more keys exist:
 * 4 the original location, 5 the deletion time. */
static int order(const struct fm_model *m, const struct fm_entry *a, const struct fm_entry *b, unsigned column, int descending)
{
    /* fx-explorer: namespace items precede files (the Desktop's My Computer,
     * Network Neighborhood...), lower ranks first ("Entire Network", "Add
     * Printer"); equal ranks follow the chosen column like other items. */
    if (!!a->shell != !!b->shell) return a->shell ? -1 : 1;
    if (a->shell && b->shell && a->shell <= m->shell_count && b->shell <= m->shell_count) {
        unsigned ra = m->shells.record[a->shell - 1].rank, rb = m->shells.record[b->shell - 1].rank;
        if (ra != rb) return ra < rb ? -1 : 1;
        if (column == 2) { int r = compare(shell_text(m, a->shell - 1, FM_SHELL_TYPE), shell_text(m, b->shell - 1, FM_SHELL_TYPE)); if (r) return descending ? -r : r; }
        int r = compare(a->name, b->name); return descending && column == 0 ? -r : r;
    }
    if (a->meta.type == FM_DIR && b->meta.type != FM_DIR) return -1;
    if (a->meta.type != FM_DIR && b->meta.type == FM_DIR) return 1;
    int result = 0;
    if (!m->path[0] && (column==1 || column==3)) {
        unsigned bit=column==1 ? 1u : 2u;
        int known_a=!!(a->volume_known&bit),known_b=!!(b->volume_known&bit);
        if (known_a!=known_b) return known_a ? -1 : 1;
        uint64_t va=column==1 ? a->volume_total : a->volume_free;
        uint64_t vb=column==1 ? b->volume_total : b->volume_free;
        int result=known_a && va!=vb ? (va<vb ? -1 : 1) : compare(a->name,b->name);
        return descending ? -result : result;
    }
    if (a->bin && b->bin) {
        const struct rb_item *ia = rb_entry_item(m, a), *ib = rb_entry_item(m, b);
        if (!ia || !ib) return compare(a->name, b->name);
        if (column == 4) result = rb_item_compare_location(ia, ib);
        else if (column == 5) result = ia->deleted < ib->deleted ? -1 : ia->deleted > ib->deleted;
        else if (column == 1) result = a->meta.size < b->meta.size ? -1 : a->meta.size > b->meta.size;
        else if (column == 2) { char x[32], y[32]; result = compare(fm_type_name(a, x, sizeof(x)), fm_type_name(b, y, sizeof(y))); }
        else if (column == 3) result = a->meta.modified < b->meta.modified ? -1 : a->meta.modified > b->meta.modified;
        if (!result) result = compare(rb_item_leaf(ia), rb_item_leaf(ib));
        if (!result) result = (int)a->bin - (int)b->bin;
        return descending ? -result : result;
    }
    if (column == FM_SORT_LOCATION && a->result && b->result) result = result_location_order(m->result_paths[a->result-1], m->result_paths[b->result-1]);
    else if (column == 4) result = a->meta.attributes < b->meta.attributes ? -1 : a->meta.attributes > b->meta.attributes;
    else result = fm_entry_order(a,b,column);
    if (!result) result = fm_entry_order(a,b,0);
    return descending ? -result : result;
}

struct sort_context { const struct fm_model *model; unsigned column; int descending; };
static int entry_order(const void *a, const void *b, const void *context)
{
    const struct sort_context *c=context;
    return order(c->model,a,b,c->column,c->descending);
}

/* filesperf: the same stable bottom-up merge sort as fm_stable_sort, but over an
 * index array; the 1,192-byte entries move once, in place, by cycle leaders.
 * fm_stable_sort copied every entry twice per pass (about 29 MB of memcpy for the
 * 1,103 entries of WINDOWS/SYSTEM, ~100 ms of T23 time, twice per folder
 * change: the worker and the publication). Allocation failure leaves the
 * array untouched. Equal keys retain their order. */
/* fx-bigfolders: a plain folder's Name, Size and Modified orders compare compact keys first: the folders-first rank, the
 * column's value and the name's first 16 bytes ASCII-folded (strcasecmp's order, big-endian, NUL-padded); only keys that
 * are equal fall back to the full order(). The merge then reads a 32-byte key array instead of chasing every comparison
 * into the 156-byte entries (a Name sort of 50,000 entries: 400 ms of T23 time before). */
struct fm_sort_key { uint64_t value, prefix0, prefix1; uint32_t rank; };
#define sort_key fm_sort_key
static uint64_t fold_word(const char *name, size_t *at)
{
    uint64_t w = 0;
    for (unsigned k = 0; k < 8; k++) {
        unsigned char c = (unsigned char)name[*at];
        if (c) (*at)++;
        w = w << 8 | (c >= 'A' && c <= 'Z' ? c + 32u : c);
    }
    return w;
}
static struct sort_key *sort_keys(const struct fm_model *m, unsigned column)
{
    if ((column != 0 && column != 1 && column != 3) || !m->path[0] || m->shell_count || m->bin_count) return NULL;
    struct sort_key *keys = malloc((size_t)m->count * sizeof(*keys));
    for (unsigned i = 0; keys && i < m->count; i++) {
        const struct fm_entry *e = &m->entries[i]; size_t at = 0;
        if (e->shell || e->bin) { free(keys); return NULL; }
        keys[i].rank = e->meta.type == FM_DIR ? 0u : 1u;
        keys[i].value = column == 1 ? e->meta.size : column == 3 ? (uint64_t)e->meta.modified ^ (1ull << 63) : 0;
        keys[i].prefix0 = fold_word(e->name, &at); keys[i].prefix1 = fold_word(e->name, &at);
    }
    return keys;
}
static int key_order(const struct sort_key *x, const struct sort_key *y, const struct fm_entry *a, const struct fm_entry *b, const struct sort_context *c)
{
    if (x->rank != y->rank) return x->rank < y->rank ? -1 : 1;   /* folders first in both directions, as order() */
    int r = x->value != y->value ? (x->value < y->value ? -1 : 1) : x->prefix0 != y->prefix0 ? (x->prefix0 < y->prefix0 ? -1 : 1) :
            x->prefix1 != y->prefix1 ? (x->prefix1 < y->prefix1 ? -1 : 1) : 0;
    if (!r) return order(c->model, a, b, c->column, c->descending);
    return c->descending ? -r : r;
}
static int sort_entries_indexed(struct fm_entry *entries, unsigned count, const struct sort_context *context, unsigned *order)
{
    if (count < 2) return 1;
    if (count > UINT_MAX / (2 * sizeof(unsigned))) return 0;
    unsigned *index = malloc((size_t)count * 2 * sizeof(*index));
    struct fm_entry *hold = malloc(sizeof(*hold));
    if (!index || !hold) { free(index); free(hold); return 0; }
    unsigned *temp = index + count;
    struct sort_key *keys = context->model->entries == entries && context->model->count == count ? sort_keys(context->model, context->column) : NULL;
    for (unsigned i = 0; i < count; i++) index[i] = i;
    for (unsigned span = 1; span < count;) {
        for (unsigned start = 0; start < count;) {
            unsigned middle = start + (span < count - start ? span : count - start);
            unsigned end = middle + (span < count - middle ? span : count - middle);
            unsigned left = start, right = middle;
            if (keys) for (unsigned i = start; i < end; i++)
                temp[i] = left < middle && (right == end || key_order(keys + index[left], keys + index[right], entries + index[left], entries + index[right], context) <= 0) ? index[left++] : index[right++];
            else for (unsigned i = start; i < end; i++)
                temp[i] = left < middle && (right == end || entry_order(entries + index[left], entries + index[right], context) <= 0) ? index[left++] : index[right++];
            memcpy(index + start, temp + start, (end - start) * sizeof(*index));
            start = end;
        }
        if (span > count / 2) break;
        span *= 2;
    }
    free(keys);
    if (order) memcpy(order, index, (size_t)count * sizeof(*order));   /* fx-bigfolders: the caller's rows follow (fm_sort_order) */
    /* entries[i] = old entries[index[i]]: walk each cycle once, marking visited slots with their own number. */
    for (unsigned i = 0; i < count; i++) {
        if (index[i] == i) continue;
        memcpy(hold, entries + i, sizeof(*hold));
        unsigned at = i;
        while (index[at] != i) { unsigned from = index[at]; memcpy(entries + at, entries + from, sizeof(*hold)); index[at] = at; at = from; }
        memcpy(entries + at, hold, sizeof(*hold)); index[at] = at;
    }
    free(index); free(hold);
    return 1;
}

int fm_sort_order(struct fm_model *m, unsigned column, int descending, unsigned *order)
{
    if (order) for (unsigned i = 0; i < m->count; i++) order[i] = i;
    if (column > FM_SORT_LOCATION) return 0;
    if ((column == 5 && !fm_is_recycle(m->path)) || (column == FM_SORT_LOCATION && !m->searching)) column = 0;
    m->sort = column; m->descending = descending;
    if (m->count < 2) return 0;
    /* Stable bottom-up merge sort; focus/anchor follow entries, not indices. */
    unsigned active_result = m->active < m->count ? m->entries[m->active].result : 0;
    unsigned anchor_result = m->anchor < m->count ? m->entries[m->anchor].result : 0;
    char active[FM_NAME] = "", anchor[FM_NAME] = "";
    if (m->active < m->count) strcpy(active, m->entries[m->active].name);
    if (m->anchor < m->count) strcpy(anchor, m->entries[m->anchor].name);
    struct sort_context context={m,column,descending};
    if (!sort_entries_indexed(m->entries,m->count,&context,order)) return -ENOMEM;
    /* fx-bigfolders: focus and anchor follow their entries through the permutation when it is at hand */
    unsigned old_active = m->active, old_anchor = m->anchor; int moved_active = 0, moved_anchor = 0;
    if (order) for (unsigned i = 0; i < m->count; i++) {
        if (order[i] == old_active && !active_result) { m->active = i; moved_active = 1; }
        if (order[i] == old_anchor && !anchor_result) { m->anchor = i; moved_anchor = 1; }
    }
    for (unsigned i = 0; i < m->count && (!moved_active || !moved_anchor); i++) {
        if (!moved_active && (active_result ? m->entries[i].result == active_result : !strcmp(active, m->entries[i].name))) m->active = i;
        if (!moved_anchor && (anchor_result ? m->entries[i].result == anchor_result : !strcmp(anchor, m->entries[i].name))) m->anchor = i;
    }
    return 0;
}
void fm_sort(struct fm_model *m, unsigned column, int descending) { (void)fm_sort_order(m, column, descending, NULL); }
/* fx-bigfolders round 3: sort_entries_indexed's merge, resumable (struct fm_sort_job, model.h). Phase 0 builds the
 * compact keys (when the column has them), phase 1 merges runs of `span` from order into temp a slice at a time;
 * each finished pass swaps the two arrays, as the one-shot sort copies temp back. */
static unsigned sort_job_column(const struct fm_model *m, unsigned column)
{
    if ((column == 5 && !fm_is_recycle(m->path)) || (column == FM_SORT_LOCATION && !m->searching)) column = 0;
    return column;
}
int fm_sort_job_start(struct fm_sort_job *j, const struct fm_model *m, unsigned column, int descending)
{
    memset(j, 0, sizeof(*j));
    j->column = column > FM_SORT_LOCATION ? m->sort : sort_job_column(m, column); j->descending = descending;
    j->entries = m->entries; j->count = m->count;
    if (j->count > UINT_MAX / (2 * sizeof(unsigned))) return -ENOMEM;
    j->order = malloc(((size_t)j->count + 1) * 2 * sizeof(*j->order));
    if (!j->order) return -ENOMEM;
    j->temp = j->order + j->count + 1;
    for (unsigned i = 0; i < j->count; i++) j->order[i] = i;
    if ((j->column == 0 || j->column == 1 || j->column == 3) && m->path[0] && !m->shell_count && !m->bin_count && j->count > 1) {
        j->keys = malloc((size_t)j->count * sizeof(*j->keys));   /* NULL: compared through order() only */
    }
    j->phase = j->keys ? 0 : 1; j->span = 1;
    return 0;
}
int fm_sort_job_step(struct fm_sort_job *j, const struct fm_model *m, unsigned budget)
{
    if (!j->order) return -EINVAL;
    if (m->entries != j->entries || m->count != j->count) return -ESTALE;
    if (j->phase == 2) return 1;
    const struct fm_entry *entries = m->entries; unsigned count = j->count;
    struct sort_context context = {m, j->column, j->descending};
    unsigned work = 0;
    while (j->phase == 0 && work < budget) {   /* the keys, as sort_keys */
        if (j->built >= count) { j->phase = 1; break; }
        const struct fm_entry *e = &entries[j->built]; size_t at = 0;
        if (e->shell || e->bin) { free(j->keys); j->keys = NULL; j->phase = 1; break; }
        struct sort_key *k = &j->keys[j->built++];
        k->rank = e->meta.type == FM_DIR ? 0u : 1u;
        k->value = j->column == 1 ? e->meta.size : j->column == 3 ? (uint64_t)e->meta.modified ^ (1ull << 63) : 0;
        k->prefix0 = fold_word(e->name, &at); k->prefix1 = fold_word(e->name, &at);
        work += 6;   /* a key reads its entry and name (two cache misses on the T23): about six merged elements */
    }
    while (j->phase == 1 && work < budget) {
        if (count < 2 || j->span >= count) { j->phase = 2; break; }
        if (j->at == j->end) {   /* the next pair of runs */
            if (j->start >= count) {   /* a pass is complete: what was merged is the order */
                unsigned *t = j->order; j->order = j->temp; j->temp = t;
                if (j->span > count / 2) { j->phase = 2; break; }
                j->span *= 2; j->start = 0; j->at = j->end = 0;
                continue;
            }
            j->middle = j->start + (j->span < count - j->start ? j->span : count - j->start);
            j->end = j->middle + (j->span < count - j->middle ? j->span : count - j->middle);
            j->left = j->start; j->right = j->middle; j->at = j->start;
            j->start = j->end;
            continue;
        }
        unsigned *index = j->order, *temp = j->temp;
        /* without compact keys a comparison is the full order() (names, a bin record's path): four units */
        unsigned weight = j->keys ? 1u : 4u, room = (budget - work + weight - 1) / weight;
        unsigned n = j->end - j->at; if (n > room) n = room;
        unsigned stop = j->at + n;
        if (j->keys) for (; j->at < stop; j->at++)
            temp[j->at] = j->left < j->middle && (j->right == j->end || key_order(j->keys + index[j->left], j->keys + index[j->right], entries + index[j->left], entries + index[j->right], &context) <= 0) ? index[j->left++] : index[j->right++];
        else for (; j->at < stop; j->at++)
            temp[j->at] = j->left < j->middle && (j->right == j->end || entry_order(entries + index[j->left], entries + index[j->right], &context) <= 0) ? index[j->left++] : index[j->right++];
        work += n * weight;
    }
    return j->phase == 2;
}
void fm_sort_job_free(struct fm_sort_job *j)
{
    if (!j) return;
    void *block = j->order && j->temp ? (j->order < j->temp ? (void *)j->order : (void *)j->temp) : j->order;
    free(block); free(j->keys); memset(j, 0, sizeof(*j));
}
int fm_entries_take_names(struct fm_entry *to, struct fm_entry *from)
{
    if (!to || !from || to == from) return -EINVAL;
    struct fm_entries_head *t = head_of(to), *f = head_of(from);
    if (t->chunks) return -EINVAL;
    t->chunks = f->chunks; t->total = f->total; f->chunks = NULL; f->total = 0;
    return 0;
}

#include "search.inc"

/* The model takes a listing as the shown folder: the state change of load(), shared with the folder cache. */
static int install_listing(struct fm_model *m, const char *path, struct listing *l, int sorted)
{
    if (l->shells.count && !m->shell_views && !(m->shell_views = calloc(1, sizeof(*m->shell_views)))) return -ENOMEM;   /* nothing changed */
    fm_entries_free(m->entries); free(m->bin);
    fm_result_paths_free(m->result_paths, m->result_count); m->result_paths = NULL; m->result_count = 0; m->searching = 0;
    m->entries = l->entries; m->count = l->count; m->capacity = l->capacity; m->bin = l->bin; m->bin_count = l->bin_count;
    (void)shells_install(m, &l->shells);   /* cannot fail: the views exist */
    m->active = m->anchor = 0; m->find_length = 0; m->find[0] = 0;
    /* Key 4 changes meaning across the bin boundary; do not carry it over. */
    if (m->sort > 3 && fm_is_recycle(m->path) != fm_is_recycle(path)) m->sort = 0;
    if (path != m->path) snprintf(m->path, sizeof(m->path), "%s", path);
    if (!sorted) fm_sort(m, m->sort, m->descending);
    m->active = m->anchor = 0;   /* a fresh listing starts on its first row, not on the entry that was first before sorting */
    return 0;
}
static int load(struct fm_model *m, const char *path)
{
    struct listing l;
    int r = browser_listing(m, &m->fs, path, m->fixed, &l, m->drive_slots, m->show_hidden, m->hide_system);
    if (r) return r;
    if ((r = install_listing(m, path, &l, 0))) listing_free(&l);
    return r;
}
/* Going up selects the folder that was left, as Explorer does. */
static void select_left_folder(struct fm_model *m, const char *previous, const char *canonical)
{
    /* fx-explorerkeys: the first folder a window shows was not reached from another (fm_init's "/" is no folder
     * left): opening My Computer chooses nothing, as Windows 98. */
    if (!m->history_count) return;
    if (!canonical[0] && previous[0]) {
        char drive[FM_PATH];
        if (!fm_display_path(drive, previous)) { drive[2] = 0; fm_select_name(m, drive, 0); }
    } else if (fm_beneath(previous, canonical) && !fm_same_path(previous, canonical)) {
        const char *rest = previous + strlen(canonical) + (strlen(canonical) > 1);
        char child[FM_NAME]; size_t n = strcspn(rest, "/");
        if (n < sizeof(child)) { memcpy(child, rest, n); child[n] = 0; fm_select_name(m, child, 0); }
    } else if (!fm_same_path(previous, canonical)) {
        /* fx-explorerkeys: Up from a shell object (My Computer, Network Neighborhood, a server) selects that object
         * in the folder shown (its namespace item), as Explorer does for any folder left. */
        for (unsigned i = 0; i < m->count; i++) {
            const struct fm_shell_item *item = fm_entry_shell(m, i);
            if (item && item->folder && fm_same_path(item->target, previous)) { fm_select(m, i, 0); break; }
        }
    }
}
static void history_push(struct fm_model *m, const char *canonical)
{
    if (m->history_count && !strcmp(m->history[m->history_at], canonical)) return;
    m->history_count = m->history_count ? m->history_at + 1 : 0;
    if (m->history_count == FM_HISTORY) { memmove(m->history, m->history + 1, (FM_HISTORY - 1) * FM_PATH); m->history_count--; }
    m->history_at = m->history_count;
    strcpy(m->history[m->history_count++], canonical);
}

int fm_navigate(struct fm_model *m, const char *path)
{
    char canonical[FM_PATH];
    int r = fm_posix_path(canonical, path);
    if (r) return r;
    if (!canonical[0] || fm_same_path(canonical, "/mnt")) canonical[0] = 0;
    else if (fm_is_recycle(canonical)) strcpy(canonical, FM_RECYCLE);
    else if (fm_is_namespace(canonical)) { if (!fm_namespace_claim(m, canonical, NULL)) return -ENOENT; }
    else r = fm_canonical(&m->fs, canonical, canonical);
    if (r) return r;
    if (fm_same_path(canonical, "/mnt")) canonical[0] = 0;
    char previous[FM_PATH]; strcpy(previous, m->path);
    if ((r = load(m, canonical))) return r;
    select_left_folder(m, previous, canonical);
    history_push(m, canonical);
    return 0;
}

/* filesperf: the folder cache hands back a listing it kept when the folder was left.
 * The model ends in the state fm_navigate / fm_history leave after reading the same
 * listing (entries unselected, history, the left folder selected), without any I/O.
 * `entries` becomes the model's array (and is freed by it); `sorted` says it is
 * already ordered by the model's current sort. */
static int adopt_entries(struct fm_model *m, const char *path, struct fm_entry *entries, unsigned count, struct fm_shells *shells, int sorted)
{
    struct listing l = {.entries = entries, .count = count, .capacity = count};
    if (shells) l.shells = *shells;
    int r = install_listing(m, path, &l, sorted);
    if (r) return r;   /* the caller still owns entries and shells */
    if (shells) memset(shells, 0, sizeof(*shells));
    for (unsigned i = 0; i < count; i++) { entries[i].selected = 0; entries[i].result = 0; }
    return 0;
}
/* fx-explorerperf round 2: a kept compressed folder (zip:<archive>|<folder>/) comes back with its items. */
static int adopt_location(const char *path, const struct fm_shells *shells)
{
    if (!path) return 0;
    if (shells && shells->count) return !strncmp(path, "zip:/", 5) && strchr(path + 4, '|');
    return path[0] == '/' && !fm_is_namespace(path) && !fm_is_recycle(path);
}
int fm_navigate_adopt_shells(struct fm_model *m, const char *canonical, struct fm_entry *entries, unsigned count, struct fm_shells *shells, int sorted)
{
    if (!adopt_location(canonical, shells) || !entries) return -EINVAL;
    char previous[FM_PATH]; strcpy(previous, m->path);
    char target[FM_PATH]; snprintf(target, sizeof(target), "%s", canonical);
    int r = adopt_entries(m, target, entries, count, shells, sorted);
    if (r) return r;
    select_left_folder(m, previous, target);
    history_push(m, target);
    return 0;
}
int fm_navigate_adopt(struct fm_model *m, const char *canonical, struct fm_entry *entries, unsigned count, int sorted)
{ return fm_navigate_adopt_shells(m, canonical, entries, count, NULL, sorted); }
int fm_navigate_adopt_bin(struct fm_model *m, struct fm_entry *entries, unsigned count, struct rb_item *bin, unsigned bin_count)
{
    if (!entries || !bin) return -EINVAL;
    struct listing l = {.entries = entries, .count = count, .capacity = count, .bin = bin, .bin_count = bin_count};
    for (unsigned i = 0; i < count; i++) { entries[i].selected = 0; entries[i].result = 0; }
    (void)install_listing(m, FM_RECYCLE, &l, 1);   /* no items: cannot fail */
    history_push(m, FM_RECYCLE);
    return 0;
}
int fm_history_adopt_shells(struct fm_model *m, int delta, struct fm_entry *entries, unsigned count, struct fm_shells *shells, int sorted)
{
    int n = (int)m->history_at + delta;
    if (n < 0 || (unsigned)n >= m->history_count || !entries) return -ENOENT;
    char previous[FM_PATH], target[FM_PATH]; strcpy(previous, m->path); strcpy(target, m->history[n]);
    if (!adopt_location(target, shells)) return target[0] == '/' || (shells && shells->count) ? -EINVAL : -ENOENT;
    int r = adopt_entries(m, target, entries, count, shells, sorted);
    if (r) return r;
    m->history_at = (unsigned)n;
    select_left_folder(m, previous, m->path);
    return 0;
}
int fm_history_adopt(struct fm_model *m, int delta, struct fm_entry *entries, unsigned count, int sorted)
{ return fm_history_adopt_shells(m, delta, entries, count, NULL, sorted); }

int fm_refresh(struct fm_model *m)
{
    if (m->searching) return fm_search(m, &m->query);
    struct listing l;
    int r = browser_listing(m, &m->fs, m->path, m->fixed, &l, m->drive_slots, m->show_hidden, m->hide_system);
    if (r) return r;
    char active[FM_NAME] = "";
    if (m->active < m->count) strcpy(active, m->entries[m->active].name);
    /* fx-bigfolders: the selection follows the names through one hash index (a 50,000-entry folder compared every
     * new name with every old one: 2.5 x 10^9 comparisons). Without memory for the index nothing stays selected. */
    struct fm_name_index index;
    if (!fm_name_index_build(&index, m->entries, m->count)) {
        for (unsigned i = 0; i < l.count; i++) {
            int j = fm_name_index_find(&index, m->entries, l.entries[i].name);
            if (j >= 0) l.entries[i].selected = m->entries[j].selected;
        }
        fm_name_index_free(&index);
    }
    if (l.shells.count && !m->shell_views && !(m->shell_views = calloc(1, sizeof(*m->shell_views)))) { listing_free(&l); return -ENOMEM; }
    fm_entries_free(m->entries); free(m->bin);
    m->entries = l.entries; m->count = l.count; m->capacity = l.capacity; m->bin = l.bin; m->bin_count = l.bin_count; m->active = m->anchor = 0;
    (void)shells_install(m, &l.shells);
    for (unsigned i = 0; i < m->count; i++) if (!strcmp(active, m->entries[i].name)) m->active = m->anchor = i;
    fm_sort(m, m->sort, m->descending);
    return 0;
}

int fm_history(struct fm_model *m, int delta)
{
    int n = (int)m->history_at + delta;
    if (n < 0 || (unsigned)n >= m->history_count) return -ENOENT;
    char previous[FM_PATH]; strcpy(previous, m->path);
    int r = load(m, m->history[n]);
    if (r) return r;
    m->history_at = (unsigned)n;
    select_left_folder(m, previous, m->path);
    return 0;
}

/* The location Up shows from `from`: 0 and out, or 1 at the top. */
int fm_up_path(const struct fm_model *m, const char *from, char out[FM_PATH])
{
    /* fx-explorer: a provider names its folders' parents (Network
     * Neighborhood above a server, the Desktop above Computer). */
    for (unsigned i = 0; i < m->namespace_count; i++) {
        int r = m->namespaces[i].parent ? m->namespaces[i].parent(m->namespaces[i].ctx, from, out) : -ENOENT;
        if (r > 0) return 1;   /* the namespace root (the Desktop) */
        if (!r) return 0;
    }
    if (!from[0]) return 1;
    if (from[0] == '/' && from[1] == '/' && unc_root(from) == strlen(from)) {
        size_t n = (size_t)(strchr(from + 2, '/') - from); memcpy(out, from, n); out[n] = 0;
        if (fm_namespace_claim(m, out, NULL)) return 0;
    }
    if (fm_drive_root(from) || fm_is_recycle(from) || !strcmp(from, FM_CONTROL) || !strcmp(from, FM_PRINTERS)) { out[0] = 0; return 0; }
    if (strlen(from) >= FM_PATH) return 1;
    return fm_parent(out, from) ? 1 : 0;
}
int fm_up(struct fm_model *m)
{
    char path[FM_PATH], from[FM_PATH]; strcpy(from, m->path);
    return fm_up_path(m, from, path) ? 0 : fm_navigate(m, path);
}

void fm_select(struct fm_model *m, unsigned index, unsigned modifiers)
{
    if (index >= m->count) return;
    m->active = index;
    if (modifiers & 1) {
        if (m->anchor >= m->count) m->anchor = index;
        unsigned first = index < m->anchor ? index : m->anchor, last = index > m->anchor ? index : m->anchor;
        for (unsigned i = 0; i < m->count; i++)
            if (!(modifiers & 2) || (i >= first && i <= last)) m->entries[i].selected = i >= first && i <= last;
    } else if (modifiers & 2) { m->entries[index].selected = !m->entries[index].selected; m->anchor = index; }
    else { for (unsigned i = 0; i < m->count; i++) m->entries[i].selected = i == index; m->anchor = index; }
}

void fm_focus(struct fm_model *m, unsigned index) { if (index < m->count) m->active = index; }
void fm_select_all(struct fm_model *m, int invert)
{ for (unsigned i = 0; i < m->count; i++) m->entries[i].selected = invert ? !m->entries[i].selected : 1; }
void fm_select_none(struct fm_model *m) { for (unsigned i = 0; i < m->count; i++) m->entries[i].selected = 0; }

int fm_select_name(struct fm_model *m, const char *name, int add)
{
    for (unsigned i = 0; i < m->count; i++) if (!compare(m->entries[i].name, name)) {
        if (add) { m->entries[i].selected = 1; m->active = i; if (m->anchor >= m->count) m->anchor = i; }
        else fm_select(m, i, 0);
        return (int)i;
    }
    return -ENOENT;
}

unsigned fm_selected(const struct fm_model *m, uint64_t *bytes)
{
    unsigned n = 0; uint64_t total = 0;
    for (unsigned i = 0; i < m->count; i++) if (m->entries[i].selected) {
        n++; if (m->entries[i].meta.type == FM_FILE) total += m->entries[i].meta.size;
    }
    if (bytes) *bytes = total;
    return n;
}

int fm_find_begin(struct fm_model *m, unsigned ch, uint64_t now, struct fm_find_scan *f)
{
    if (ch<32 || ch==127 || ch>0x10ffff || (ch>=0xd800 && ch<=0xdfff) || !m->count) return -EINVAL;
    char encoded[5];unsigned bytes=ciuki_input_utf8(ch,encoded);if(!bytes)return -EINVAL;
    int fresh=now>m->find_deadline || !m->find_length || m->find_length+bytes>=sizeof(m->find);
    if (fresh)m->find_length=0;
    memcpy(m->find+m->find_length,encoded,bytes);m->find_length+=bytes;m->find[m->find_length]=0;
    m->find_deadline=now+1000000000u;
    /* One shared Latin type-ahead (apps/desktop/utf8_match.h): case pairs
     * including accented letters; a repeated letter cycles its matches. */
    size_t need=ciuki_match_repeated(m->find,m->find_length);
    /* fx-uninst32: a listing nothing was chosen in yet (focus on its first row, no selection: what fm_navigate
     * leaves) has no current row, so the search starts at row 0 and row 0 can match. Windows: a list view
     * without a focused item (Wine comctl32/listview.c LISTVIEW_ProcessLetterKeys, startidx = 0). The first
     * letter used to skip row 0 for the next row starting with it. */
    int none=!m->active && !m->anchor && !m->entries[0].selected;
    f->start=none ? 0 : fresh || need<m->find_length ? m->active+1 : m->active;
    f->need=(unsigned)need; f->done=0;
    return 0;
}
int fm_find_scan(struct fm_model *m, struct fm_find_scan *f, unsigned budget, const char *(*display)(void *, unsigned), void *ctx)
{
    if (!m->count) return -ENOENT;
    for (unsigned n=0;f->done<m->count && n<budget;f->done++,n++) {
        unsigned i=(f->start+f->done)%m->count;
        const struct rb_item *bin=rb_entry_item(m,&m->entries[i]);
        const char *name=display ? display(ctx,i) : bin ? rb_item_leaf(bin) : m->entries[i].name;
        if(ciuki_match_prefix(name,m->find,f->need)) {fm_select(m,i,0);return (int)i;}
    }
    return f->done<m->count ? -EAGAIN : -ENOENT;
}
int fm_find_display(struct fm_model *m, unsigned ch, uint64_t now,
                    const char *(*display)(void *,unsigned), void *ctx)
{
    struct fm_find_scan f;
    int r=fm_find_begin(m,ch,now,&f);
    return r ? r : fm_find_scan(m,&f,UINT_MAX,display,ctx);
}
int fm_find(struct fm_model *m, unsigned ch, uint64_t now)
{ return fm_find_display(m,ch,now,NULL,NULL); }

int fm_clipboard(struct fm_model *m, int cut)
{
    if (!m->path[0] || fm_is_recycle(m->path)) return -EPERM;
    unsigned count = fm_selected(m, NULL);
    if (!count) return -ENOENT;
    char **paths = calloc(count, sizeof(*paths));
    if (!paths) return -ENOMEM;
    unsigned next = 0; int r = 0;
    for (unsigned i = 0; i < m->count && !r; i++) if (m->entries[i].selected) {
        paths[next] = malloc(FM_PATH);
        if (!paths[next]) { r = -ENOMEM; break; }
        r = fm_entry_path(m, i, paths[next++]);
    }
    if (r) { for (unsigned i = 0; i < count; i++) free(paths[i]); free(paths); return r; }
    fm_clipboard_clear(m);
    m->clipboard = paths; m->clipboard_count = count; m->cut = cut;
    return 0;
}

int fm_unique(struct fm_model *m, const char *base, const char *ext, char *out)
{
    if (!m->path[0] || fm_is_recycle(m->path) || fm_is_namespace(m->path)) return -EPERM;
    for (unsigned n = 1; n < 1000; n++) {
        char name[FM_NAME], path[FM_PATH]; struct fm_meta meta;
        int length=n==1 ? snprintf(name,sizeof(name),"%s%s",base,ext) :
            snprintf(name,sizeof(name),"%s (%u)%s",base,n,ext);
        if (length<0 || length>=(int)sizeof(name)) return -ENAMETOOLONG;
        int r = fm_join(path, m->path, name);
        if (r) return r;
        r = m->fs.stat_path(m->fs.ctx, path, &meta);
        if (r == -ENOENT) { strcpy(out, name); return 0; }
        if (r) return r;
    }
    return -EEXIST;
}

static int create_item(struct fm_model *m, const char *name, int directory)
{
    m->mutation_done=0;
    if (!m->path[0] || fm_is_recycle(m->path)) return -EPERM;
    char path[FM_PATH];
    int r = fm_valid_name(name);
    if (!r) r = fm_join(path, m->path, name);
    if (r) return r;
    if (directory) r = m->fs.mkdir(m->fs.ctx, path);
    else {
        int fd = m->fs.open(m->fs.ctx, path, 1);
        if (fd < 0) return fd;
        r = m->fs.sync(m->fs.ctx, fd);
        int closed = m->fs.close(m->fs.ctx, fd);
        if (!r) r = closed;
        if (r) m->fs.unlink(m->fs.ctx, path);
    }
    if (!r) { m->mutation_done=1; r = fm_refresh(m); if (!r) fm_select_name(m, name, 0); }
    return r;
}
int fm_create(struct fm_model *m,const char *name,int directory)
{
    char path[FM_PATH];if (fm_join(path,m->path,name)) snprintf(path,sizeof(path),"%s",m->path);
    return fm_operation_result(directory?"new-folder":"new-file",path,create_item(m,name,directory));
}

/* fx-renameedit round 2: the rename of source (a path) to name in the same folder, shared by the list
 * (rename_item) and the Explorer tree, whose folders need not be listed in this folder. */
static int rename_source(struct fm_model *m, const char *source, const char *name)
{
    m->mutation_done=0;
    char target[FM_PATH], parent[FM_PATH];
    int r = fm_valid_name(name);
    if (!r) r = fm_parent(parent, source);
    if (!r && fm_is_recycle(parent)) r = -EPERM;   /* the bin keeps its items as stored (G2) */
    if (!r) r = fm_join(target, parent, name);
    if (r) return r;
    if (!strcmp(fm_basename(source), name)) return 0;
    struct fm_meta meta;
    r = m->fs.stat_path(m->fs.ctx, target, &meta);
    if (!r) {
        /* The filesystem owns case/alias equivalence (including Unicode).
         * A different spelling is safe only when it names this same object;
         * ASCII folding must never permit overwriting a distinct file. */
        struct fm_meta original;int e=m->fs.stat_path(m->fs.ctx,source,&original);
        if (e) return e;
        if (!meta.ino || meta.ino!=original.ino || meta.dev!=original.dev) return -EEXIST;
    }
    if (r && r != -ENOENT) return r;
    r = m->fs.rename(m->fs.ctx, source, target);
    if (!r) m->mutation_done=1;
    return r;
}
static int rename_item(struct fm_model *m, unsigned index, const char *name)
{
    m->mutation_done=0;
    if (!m->path[0] || fm_is_recycle(m->path)) return -EPERM;
    if (index >= m->count) return -ENOENT;
    char source[FM_PATH];
    int r = fm_valid_name(name);
    if (!r) r = fm_entry_path(m, index, source);
    if (r) return r;
    if (!strcmp(m->entries[index].name, name)) return 0;
    r = rename_source(m, source, name);
    if (!r && !m->searching) { r = fm_refresh(m); if (!r) fm_select_name(m, name, 0); }
    return r;
}
int fm_rename(struct fm_model *m,unsigned index,const char *name)
{
    char path[FM_PATH];if (fm_entry_path(m,index,path)) snprintf(path,sizeof(path),"%s",m->path);
    return fm_operation_result("rename",path,rename_item(m,index,name));
}

/* ---- incremental jobs ---- */
static void free_frame(struct fm_frame *f) { fm_entries_free(f->entries); memset(f, 0, sizeof(*f)); }
static int cleanup(struct fm_job *j)
{
    int error = 0, r;
    if (j->input >= 0) { r = j->fs.close(j->fs.ctx, j->input); j->input = -1; if (r) error = r; }
    if (j->output >= 0) { r = j->fs.close(j->fs.ctx, j->output); j->output = -1; if (r && !error) error = r; }
    if (*j->temporary) {
        r = j->fs.unlink(j->fs.ctx, j->temporary);
        if (r && r != -ENOENT && !error) error = r;
        if (!r || r == -ENOENT) j->temporary[0] = 0;
    }
    return error;
}
/* fx-17: a medium removed mid-job surfaces as EIO/ENOENT on its paths; its
 * drive root then disappears once the device worker unpublishes it (the
 * USB port scan runs every 250 ms). Name that drive instead of a generic
 * disk error. Only /mnt/<letter> drives are removable; C: never vanishes. */
static int root_gone(struct fm_job *j, const char *path)
{
    char letter = fm_drive_letter(path);
    if (!letter || letter == 'C') return 0;
    char root[8]; snprintf(root, sizeof(root), "/mnt/%c", (char)(letter - 'A' + 'a'));
    struct fm_meta meta;
    for (unsigned attempt = 0; attempt < 8; attempt++) {
        int r = j->fs.stat_path(j->fs.ctx, root, &meta);
        if (r == -ENOENT || r == -ENODEV || r == -ENXIO) return letter;
        if (!r) return 0;
        struct timespec delay = {.tv_sec = 0, .tv_nsec = 250000000};
        while (nanosleep(&delay, &delay) && errno == EINTR) {}
    }
    return letter; /* the root itself keeps failing: the medium is unusable */
}
static void classify(struct fm_job *j, int r)
{
    if (r != -EIO && r != -ENOENT && r != -ENODEV && r != -ENXIO
#ifdef ESTALE
        && r != -ESTALE
#endif
#ifdef ENOMEDIUM
        && r != -ENOMEDIUM
#endif
        ) return;
    const char *source = j->depth ? j->frames[j->depth - 1].source : j->next ? j->sources[j->next - 1] : NULL;
    const char *target = j->depth ? j->frames[j->depth - 1].target : NULL;
    int gone = source ? root_gone(j, source) : 0;
    if (!gone && target && target[0]) gone = root_gone(j, target);
    j->gone = (char)gone;
}
static int fail(struct fm_job *j, int r)
{
    if (j->cancel) {
        int error=cleanup(j);
        j->error=j->cleanup_error=-error;
        j->state=error ? FM_FAILED : FM_CANCELLED;
        return error;
    }
    const char *path=j->depth ? j->frames[j->depth-1].source :
        j->next && j->next<=j->count ? j->sources[j->next-1] : j->count ? j->sources[0] : j->destination;
    fm_operation_result(j->kind==FM_COPY?"copy":j->kind==FM_MOVE?"move":j->kind==FM_DELETE?"delete":"properties",path,r);
    j->error = -r; classify(j, r);
    j->cleanup_error = -cleanup(j); j->state = FM_FAILED; return r;
}
/* Retry exactly the refused call. The worker callback sleeps without holding
 * its mailbox lock across I/O; frames, descriptors and short-I/O offsets stay
 * owned by that worker until Retry or Cancel. Never retry a failed close. */
static int job_retry(struct fm_job *j, int error)
{
    if (!j->retry_io || j->cancel) return 0;
    if (error!=-EBUSY && error!=-EROFS && error!=-ENOSPC && error!=-EACCES && error!=-EPERM) return 0;
    int again=j->retry_io(j->retry_ctx,error);
    if (!again) j->cancel=1;
    return again;
}
#define JOB_IO(j, result, operation) do { (result)=(operation); } while ((result)<0 && job_retry((j),(result)))
/* The complete copy is already published: failing to remove the source is
 * reported as a kept original, never as a failed copy (Windows 98 Explorer
 * performs a cross-volume move as copy, then delete). */
static void keep_source(struct fm_job *j, const char *source, int r, int folder)
{
    fm_operation_result("move-remove-source",source,r);
    if (folder) j->kept_folders++; else j->kept++;
    if (!j->kept_error) { j->kept_error = -r; snprintf(j->kept_source, sizeof(j->kept_source), "%s", source); }
    struct fm_kept *item = malloc(sizeof(*item) + strlen(source) + 1);
    if (item) {
        item->next = NULL; item->error = -r; strcpy(item->source, source);
        if (j->kept_tail) j->kept_tail->next = item; else j->kept_items = item;
        j->kept_tail = item;
    }
    /* Out of memory must never discard an already published copy. The
     * first name and total counts above remain available without allocation. */
}
static void pop(struct fm_job *j)
{
    struct fm_frame *f = &j->frames[j->depth - 1];
    if (j->depth == 1 && j->record_undo) undo_root(j, f);
    if (j->depth == 1 && (j->kind == FM_COPY || j->kind == FM_MOVE) && j->created_count < FM_CREATED && f->target[0])
        snprintf(j->created[j->created_count++], FM_NAME, "%s", fm_basename(f->target));
    free_frame(&j->frames[--j->depth]);
    j->items_done++;
    if (!j->depth) {
        j->completed++;
        /* G2: an item that finished without anything skipped inside it. */
        if (j->bin && j->bin->done && j->next && j->skipped == j->bin->start_skips) j->bin->done[j->next - 1] = 1;
    }
}
static int push(struct fm_job *j, const char *source, const char *target)
{
    if (j->depth == FM_DEPTH) return -ENAMETOOLONG;
    struct fm_frame *f = &j->frames[j->depth++];
    memset(f, 0, sizeof(*f)); strcpy(f->source, source);
    if (target) strcpy(f->target, target);
    return 0;
}

static int job_start(struct fm_job *j, const struct fm_vfs *fs, enum fm_job_kind kind, char *const *paths, unsigned n, const char *destination)
{
    memset(j, 0, sizeof(*j)); j->input = j->output = -1; j->fs = *fs; j->kind = kind;
    j->chunk = FM_CHUNK;
    if (!n || n > FM_LISTING_MAX) return -EINVAL;   /* fx-bigfolders: any selection (Select All of a large folder) */
    if ((kind == FM_COPY || kind == FM_MOVE) && (!destination || strlen(destination) >= FM_PATH)) return -EINVAL;
    if (destination) strcpy(j->destination, destination);
    j->sources = calloc(n, sizeof(*j->sources));
    if (!j->sources) return -ENOMEM;
    j->totals = calloc(n, sizeof(*j->totals));
    if (!j->totals) { fm_job_destroy(j); return -ENOMEM; }
    j->count = n;
    for (unsigned i = 0; i < n; i++) {
        if (paths[i][0] != '/' || strlen(paths[i]) >= FM_PATH) { fm_job_destroy(j); return -EINVAL; }
        j->sources[i] = malloc(strlen(paths[i]) + 1);
        if (!j->sources[i]) { fm_job_destroy(j); return -ENOMEM; }
        strcpy(j->sources[i], paths[i]);
        /* Never copy or move a folder into itself or a descendant. */
        if ((kind == FM_COPY || kind == FM_MOVE) && fm_beneath(destination, paths[i])) { fm_job_destroy(j); return -EINVAL; }
        if (!strcmp(paths[i], "/") && kind != FM_PROPERTIES) { fm_job_destroy(j); return -EBUSY; }
    }
    if (kind == FM_COPY || kind == FM_MOVE) {
        j->buffer = malloc(FM_WRITE_BATCH);
        if (!j->buffer) { fm_job_destroy(j); return -ENOMEM; }
    }
    j->counting = kind != FM_PROPERTIES;
    j->state = FM_RUNNING;
    return 0;
}
int fm_job_start(struct fm_job *j, const struct fm_vfs *fs, enum fm_job_kind kind, char *const *paths, unsigned n, const char *destination)
{
    int r=job_start(j,fs,kind,paths,n,destination);
    if (!r && (kind==FM_COPY || kind==FM_MOVE)) {
        r=rb_export_attach(j);
        if (r) fm_job_destroy(j);
    }
    return r;
}

static void metadata(struct fm_job *j, struct fm_frame *f)
{
    if (!j->fs.metadata) { j->metadata_warnings++; return; }
    if (j->fs.metadata(j->fs.ctx, f->target, &f->meta)) j->metadata_warnings++;
}

static int begin_file(struct fm_job *j, struct fm_frame *f)
{
    JOB_IO(j,j->input,j->fs.open(j->fs.ctx, f->source, 0));
    if (j->input < 0) { int r = j->input; j->input = -1; return r; }
    char parent[FM_PATH];
    fm_parent(parent, f->target);
    for (unsigned attempt = 0; attempt < 32; attempt++) {
        char name[64]; snprintf(name, sizeof(name), ".ciuki-copy-%u.tmp", ++j->serial);
        int r = fm_join(j->temporary, parent, name);
        if (r) { j->temporary[0] = 0; return r; }
        JOB_IO(j,j->output,j->fs.open(j->fs.ctx, j->temporary, 1));
        if (j->output >= 0) break;
        r = j->output; j->output = -1; j->temporary[0] = 0;
        if (r != -EEXIST) return r;
    }
    if (j->output < 0) return -EEXIST;
    j->used = j->written = 0; j->eof = 0; j->file_bytes = 0; f->phase = 1;
    return 0;
}

/* Copying beside the source picks "Copy of NAME", as Explorer does. */
static int copy_name(struct fm_job *j, const char *source, char *target)
{
    const char *base = fm_basename(source);
    for (unsigned n = 1; n < 1000; n++) {
        char name[FM_NAME]; struct fm_meta meta;
        if (n == 1) snprintf(name, sizeof(name), _("Copy of %s"), base);
        else snprintf(name, sizeof(name), _("Copy (%u) of %s"), n, base);
        int r = fm_join(target, j->destination, name);
        if (r) return r;
        r = j->fs.stat_path(j->fs.ctx, target, &meta);
        if (r == -ENOENT) return 0;
        if (r) return r;
    }
    return -EEXIST;
}

/* fx-19: a multi-item move to the Trash picks a free name per item, as
 * fm_unique does for the single-item desktop Delete ("name (2)"). */
static int trash_target(struct fm_job *j, const char *source, char *target)
{
    const char *base = fm_basename(source);
    for (unsigned n = 1; n < 1000; n++) {
        char name[FM_NAME]; struct fm_meta meta;
        if (n == 1) snprintf(name, sizeof(name), "%s", base);
        else snprintf(name, sizeof(name), "%s (%u)", base, n);
        int r = fm_join(target, j->destination, name);
        if (r) return r;
        r = j->fs.stat_path(j->fs.ctx, target, &meta);
        if (r == -ENOENT) return 0;
        if (r) return r;
    }
    return -EEXIST;
}

/* Resolve links in every component, including an ancestor of the selection
 * or destination. link_target already follows a chain through the kernel's
 * bounded resolver; no process-wide chdir or current directory is changed. */
static int final_path(const struct fm_vfs *fs, const char *path, char out[FM_PATH])
{
    if (!fs->link_target) { strcpy(out, path); return 0; }
    size_t used = path[1] == '/' ? 2 : 1;
    memcpy(out, path, used); out[used] = 0;
    const char *p = path + used;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *end = strchr(p, '/');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n == 1 && p[0] == '.') { p += n; continue; }
        if (n == 2 && p[0] == '.' && p[1] == '.') {
            if (fm_parent(out, out)) return -EINVAL;
            used = strlen(out); p += n; continue;
        }
        if (used && out[used - 1] != '/') {
            if (used + 1 >= FM_PATH) return -ENAMETOOLONG;
            out[used++] = '/';
        }
        if (n >= FM_PATH - used) return -ENAMETOOLONG;
        memcpy(out + used, p, n); used += n; out[used] = 0;
        char target[FM_PATH] = "";
        /* A server alone is a shell location, not a filesystem entry. */
        int r = out[1] == '/' && !unc_root(out) ? -EINVAL : fs->link_target(fs->ctx, out, target);
        if (!r) {
            if (target[0] != '/' || !memchr(target, 0, sizeof(target))) return -EIO;
            strcpy(out, target); used = strlen(out);
        } else if (r != -EINVAL) return r;
        p += n;
    }
    return 0;
}
/* The UNC server prefix of a path ("//server"), 0 for a local path. */
static size_t unc_server_length(const char *p)
{
    if (p[0] != '/' || p[1] != '/') return 0;
    const char *end = strchr(p + 2, '/');
    return end ? (size_t)(end - p) : strlen(p);
}
static int same_server(const char *a, const char *b)
{
    size_t la = unc_server_length(a), lb = unc_server_length(b);
    if (!la || !lb) return !la && !lb;
    return la == lb && !strncasecmp(a, b, la);
}
static int copy_subtree(struct fm_job *j, const char *source)
{
    int r = 0;
    if (!j->resolved_destination[0]) {
        r = final_path(&j->fs, j->destination, j->resolved_destination);
        /* Review r1 finding 1: a junction or directory symlink on a network
         * share is resolved by its server; the provider answers EOPNOTSUPP.
         * It cannot hold a local path, so it only matters when both sides
         * are on the same server. */
        if (r == -EOPNOTSUPP) {
            snprintf(j->resolved_destination, sizeof(j->resolved_destination), "%s", j->destination);
            j->destination_unresolved = 1; r = 0;
        }
        if (r) return r;
    }
    char resolved[FM_PATH];
    r = final_path(&j->fs, source, resolved);
    int unresolved = r == -EOPNOTSUPP;
    if (unresolved) { snprintf(resolved, sizeof(resolved), "%s", source); r = 0; }
    if (r) return r;
    if (unresolved || j->destination_unresolved)
        return same_server(j->resolved_destination, resolved) ? -EOPNOTSUPP : 0;   /* same server: an overlap cannot be ruled out */
    if (fm_beneath(j->resolved_destination, resolved)) { j->subtree = 1; return -EINVAL; }
    return 0;
}

/* Count using directory metadata, never opening/sniffing file contents.
 * The same bounded stack is reused by the mutation pass. */
static int count_step(struct fm_job *j)
{
    if (!j->depth) {
        if (j->next == j->count) {
            j->next = 0;
            if (j->bin) { int r = rb_job_begin(j); if (r) return fail(j, r); }   /* G2: sizes known, reserve names */
            j->counting = 0; return 1;
        }
        int r = push(j, j->sources[j->next++], NULL);
        if (r) return fail(j, r);
    }
    struct fm_frame *f = &j->frames[j->depth-1];
    struct fm_totals *t = &j->totals[j->next-1];
    if (!f->phase) {
        if (j->depth == 1) {
            int r; JOB_IO(j,r,j->fs.stat_path(j->fs.ctx, f->source, &f->meta));
            if (r) return fail(j, r);
        }
        if (f->meta.type == FM_OTHER) return fail(j, -ENOTSUP);
        if (f->meta.attributes & FM_ATTR_VIEW) return fail(j, -EBUSY);
        if (j->kind == FM_COPY && f->meta.type == FM_DIR &&
            (j->depth == 1 || FM_REPARSE_DIR(&f->meta))) {
            if (FM_REPARSE_DIR(&f->meta) && !j->fs.link_target) return fail(j, -EOPNOTSUPP);
            int r = copy_subtree(j, f->source);
            if (r) return fail(j, r);
        }
        j->total_items++; t->items++;
        /* fx-ntfsbeta: a reparse-point folder is one item, never entered.
         * fx-ntfsreparse: a copy enters it (the kernel follows the link). */
        if (f->meta.type == FM_FILE || (FM_REPARSE_DIR(&f->meta) && j->kind != FM_COPY)) {
            if (FM_REPARSE_DIR(&f->meta) && j->depth > 1) t->links++;
            j->total_bytes += f->meta.size; t->bytes += f->meta.size;
            free_frame(&j->frames[--j->depth]); return 1;
        }
        struct listing l;
        int r; JOB_IO(j,r,listing(&j->fs, f->source, &l));
        if (r) return fail(j, r);
        f->entries = l.entries; f->count = l.count; f->phase = 2;
        return 1;
    }
    if (f->next < f->count) {
        struct fm_entry *e = &f->entries[f->next++]; char source[FM_PATH];
        int r = fm_join(source, f->source, e->name);
        if (!r) r = push(j, source, NULL);
        if (r) return fail(j, r);
        j->frames[j->depth-1].meta = e->meta;
    } else free_frame(&j->frames[--j->depth]);
    return 1;
}

static int interrupted(void)
{
    struct timespec delay = {.tv_sec=0, .tv_nsec=1000000};
    while (nanosleep(&delay, &delay) && errno == EINTR) {}
    return 1;
}

static int job_step(struct fm_job *j);
int fm_job_step(struct fm_job *j)
{
    if (j->state == FM_RUNNING && !j->cancel && j->record_undo && !j->undo_locked &&
        !(j->kind == FM_COPY && j->counting)) {
        int e = undo_lock(&j->fs);
        if (e == -EEXIST) { /* yield while another worker owns publication/execution */
            struct timespec delay={.tv_nsec=25000000}; nanosleep(&delay,NULL); return 0;
        }
        if (e) return fail(j,e);
        j->undo_locked=1;
    }
    int r = job_step(j);
    /* G2: the Recycle Bin's records follow the items that really moved. */
    if (j->bin && j->state != FM_RUNNING && j->state != FM_REPLACE && j->state != FM_IDLE) rb_job_finish(j);
    if (j->state == FM_DONE || j->state == FM_CANCELLED || j->state == FM_FAILED) undo_finish(j);
    return r;
}
static int job_step(struct fm_job *j)
{
    if (j->state != FM_RUNNING) return 0;
    if (j->cancel) {
        int r = cleanup(j);
        j->cleanup_error = -r; j->state = r ? FM_FAILED : FM_CANCELLED;
        if (r) j->error = -r;
        return r;
    }
    if (j->counting) return count_step(j);
    if (!j->depth) {
        if (j->next == j->count) { j->state = FM_DONE; return 0; }
        j->undo_unsafe=0; j->undo_declined=0; j->undo_skips=j->skipped; j->undo_kept=j->kept; j->undo_folders=j->kept_folders;
        const char *source = j->sources[j->next++];
        char target[FM_PATH] = ""; int r = 0;
        if (j->bin) {
            j->bin->start_skips = j->skipped;
            if (j->bin->refused && j->bin->refused[j->next - 1]) {   /* not for the bin, not deleted either */
                j->skipped++; j->completed++; j->bytes += j->totals[j->next - 1].bytes; j->items_done += j->totals[j->next - 1].items;
                return 1;
            }
        }
        if ((j->kind == FM_COPY || j->kind == FM_MOVE) && !j->destination_known) {
            struct fm_meta where;
            j->destination_known = j->fs.stat_path(j->fs.ctx, j->destination, &where) ? -1 : 1;
            if (j->destination_known > 0) j->destination_dev = where.dev;
        }
        if (j->kind == FM_COPY || j->kind == FM_MOVE) {
            if (j->targets) { snprintf(target, sizeof(target), "%s", j->targets[j->next - 1]); r = 0; }
            else if (j->bin && j->bin->target && j->bin->target[j->next - 1]) { snprintf(target, sizeof(target), "%s", j->bin->target[j->next - 1]); r = 0; }
            else r = j->trash == 2 ? trash_target(j, source, target) : fm_join(target, j->destination, j->trash ? j->trash_name : fm_basename(source));
            if (!r && !j->targets && fm_same_path(target, source)) {
                if (j->kind == FM_MOVE) { j->completed++; j->bytes += j->totals[j->next-1].bytes; j->items_done += j->totals[j->next-1].items; return 1; }
                r = copy_name(j, source, target);
            }
        }
        if (!r && j->record_undo) { undo_forget(j,source); if (target[0]) undo_forget(j,target); }
        if (!r) r = push(j, source, target);
        if (r) return fail(j, r);
    }
    struct fm_frame *f = &j->frames[j->depth - 1];
    int r;
    if (!f->phase) {
        JOB_IO(j,r,j->fs.stat_path(j->fs.ctx, f->source, &f->meta));
        if (r) return fail(j, r);
        if (f->meta.attributes & FM_ATTR_VIEW) return fail(j, -EBUSY);
        if (j->undoing && j->kind==FM_MOVE && fm_same_path(f->source,f->target)) {
            JOB_IO(j,r,j->fs.rename(j->fs.ctx,f->source,f->target)); if (r) return fail(j,r); pop(j); return 1;
        }
        if (f->meta.type == FM_OTHER) return fail(j, -ENOTSUP);
        if (j->kind == FM_DELETE && j->bin && j->depth == 1 && j->bin->target && j->bin->target[j->next - 1]) {
            /* G2: into the Recycle Bin: a rename inside the volume, never a copy. */
            JOB_IO(j,r,j->fs.rename(j->fs.ctx, f->source, j->bin->target[j->next - 1]));
            if (r) return fail(j, r);
            if (f->meta.type == FM_FILE) { j->files++; j->bytes += f->meta.size; }
            else { j->folders++; j->bytes += j->totals[j->next - 1].bytes; j->items_done += j->totals[j->next - 1].items - 1; }
            j->bin->recycled++;
            pop(j); return 1;
        }
        if (j->kind == FM_PROPERTIES) {
            if (f->meta.type == FM_FILE) {
                j->allocated += f->meta.allocated;
                if (!f->meta.allocated_known) j->allocated_unknown = 1;
            }
            if (j->depth == 1 && j->next == 1) j->property_meta = f->meta;
            if (f->meta.type == FM_FILE) { j->files++; j->bytes += f->meta.size; pop(j); return 1; }
            if (j->depth > 1) j->folders++;
            if (FM_REPARSE_DIR(&f->meta)) { pop(j); return 1; }   /* fx-ntfsbeta: never entered */
        } else if (j->kind == FM_DELETE && f->meta.type == FM_FILE) {
            JOB_IO(j,r,j->fs.unlink(j->fs.ctx, f->source));
            if (r) return fail(j, r);
            j->files++; pop(j); return 1;
        } else if (FM_REPARSE_DIR(&f->meta) && j->kind == FM_DELETE) {
            /* fx-ntfsbeta: a junction is removed as a link, never entered:
             * its target's files stay, as RemoveDirectory removes a junction
             * whatever its target holds (Microsoft Learn, RemoveDirectoryW). */
            JOB_IO(j,r,j->fs.rmdir(j->fs.ctx, f->source));
            if (r) return fail(j, r);
            j->folders++; pop(j); return 1;
        } else if (j->kind == FM_COPY || j->kind == FM_MOVE) {
            /* fx-ntfsreparse: a copy of a junction copies what it points to,
             * into an ordinary folder, as Windows XP Explorer does (the kernel
             * follows junctions and symbolic links). A move never enters one:
             * the copy-and-delete of a move to another volume would delete
             * the target's files through it (RemoveDirectory acts on the
             * link only), so a junction inside such a move is refused before
             * anything is created at the destination; a move by rename (same
             * volume) still takes it below (fx-ntfsbeta round 2). */
            if (FM_REPARSE_DIR(&f->meta) && j->kind == FM_MOVE && j->depth > 1) return fail(j, -EOPNOTSUPP);
            JOB_IO(j,r,j->fs.stat_path(j->fs.ctx, f->target, &f->existing));
            f->exists = !r;
            if (f->exists && (f->existing.attributes & FM_ATTR_VIEW)) return fail(j,-EBUSY);
            if (j->undoing && f->exists) return fail(j, -EEXIST);
            if (r && r != -ENOENT) return fail(j, r);
            if (f->exists && f->existing.dev == f->meta.dev && f->existing.ino == f->meta.ino) return fail(j, -EINVAL);
            if (f->exists && f->existing.type != f->meta.type) return fail(j, f->meta.type == FM_DIR ? -ENOTDIR : -EISDIR);
            if (f->exists && !f->approved && !j->yes_all) { j->prompt_dir = f->meta.type == FM_DIR; j->state = FM_REPLACE; return 0; }
            if (f->exists) j->undo_unsafe = 1;
            if(j->depth==1) { r=undo_copy_prepare(j,f);if(r)return fail(j,r); }
            if (j->kind == FM_MOVE && !undo_copying(j) && (f->meta.type == FM_FILE || (j->depth == 1 && !f->exists))) {
                /* Cross-volume/read-only relabel refusals still take the
                 * established copy+delete path. A same-volume in-use refusal
                 * can be retried without replaying completed siblings. */
                int other = j->destination_known > 0 && f->meta.dev != j->destination_dev;
                do { r = j->fs.rename(j->fs.ctx, f->source, f->target); }
                while (!other && r!=-EACCES && r!=-EPERM && r<0 && job_retry(j,r));
                if (j->cancel) return fail(j,r);
                if (!r) {
                    if (f->meta.type == FM_FILE) { j->files++; j->bytes += f->meta.size; }
                    else { j->folders++; j->bytes += j->totals[j->next-1].bytes; j->items_done += j->totals[j->next-1].items-1; }
                    pop(j); return 1;
                }
                /* OWNER can refuse a same-volume relabel even when reading,
                 * creating and removing are individually authorized. Use
                 * those ordinary operations, with the same kept-source
                 * handling as a cross-volume move; never bypass their ACLs.
                 * A read-only source may refuse before comparing volumes. */
                if (r != -EXDEV && r != -EACCES && r != -EPERM &&
                    !(other && (r == -EROFS || r == -EBUSY))) return fail(j, r);
            }
            /* fx-ntfsbeta round 2: a junction the rename did not move (another
             * volume, an existing target to merge into) is never entered.
             * fx-ntfsreparse (review L7): nor a folder holding one (the count
             * pass found it), refused before anything of it is created. */
            if (FM_REPARSE_DIR(&f->meta) && j->kind == FM_MOVE) return fail(j, -EOPNOTSUPP);
            if (j->kind == FM_MOVE && j->depth == 1 && f->meta.type == FM_DIR && j->totals[j->next-1].links)
                return fail(j, -EOPNOTSUPP);
            if (f->meta.type == FM_FILE) { r = begin_file(j, f); if (r) return fail(j, r); return 1; }
            if (!f->exists) {
                JOB_IO(j,r,j->fs.mkdir(j->fs.ctx, f->target)); if (r) return fail(j, r);
                r=undo_copy_mark(j,f);if(r)return fail(j,r);
            }
            j->folders++;
        }
        struct listing l;
        JOB_IO(j,r,listing(&j->fs, f->source, &l));
        if (r) return fail(j, r);
        f->entries = l.entries; f->count = l.count; f->phase = 2;
        return 1;
    }
    if (f->phase == 1) {
        unsigned capacity = j->batch && j->batch <= FM_WRITE_BATCH ? j->batch : FM_WRITE_BATCH;
        if (j->written < j->used && (j->eof || j->used >= capacity || j->written)) {
            JOB_IO(j,r,j->fs.write(j->fs.ctx, j->output, j->buffer + j->written, j->used - j->written));
            if (r == -EINTR) return interrupted();
            if (r <= 0) return fail(j, r ? r : -EIO);
            if ((unsigned)r > j->used - j->written) return fail(j, -EIO);
            j->written += (unsigned)r; j->bytes += (unsigned)r; j->file_bytes += (unsigned)r;
            if (j->written == j->used) j->used = j->written = 0;
            return 1;
        }
        if (!j->eof) {
            unsigned chunk = j->chunk && j->chunk <= FM_CHUNK ? j->chunk : FM_CHUNK;
            if (chunk > capacity - j->used) chunk = capacity - j->used;
            JOB_IO(j,r,j->fs.read(j->fs.ctx, j->input, j->buffer + j->used, chunk));
            if (r == -EINTR) return interrupted();
            if (r < 0) return fail(j, r);
            if ((unsigned)r > chunk) return fail(j, -EIO);
            if (r) { j->used += (unsigned)r; return 1; }
            j->eof = 1;
            if (j->used) return 1;
        }
        JOB_IO(j,r,j->fs.sync(j->fs.ctx, j->output));
        if (r) return fail(j, r);
        r = j->fs.close(j->fs.ctx, j->output); j->output = -1;
        if (r) return fail(j, r);
        r = j->fs.close(j->fs.ctx, j->input); j->input = -1;
        if (r) return fail(j, r);
        struct fm_meta current;
        JOB_IO(j,r,j->fs.stat_path(j->fs.ctx, f->target, &current));
        if (!f->exists && !r) { j->undo_unsafe=1; if (j->undoing) return fail(j,-EEXIST); f->exists = 1; f->existing = current; j->prompt_dir = 0; j->state = FM_REPLACE; f->phase = 3; return 0; }
        if (r && r != -ENOENT) return fail(j, r);
        f->phase = 3;
    }
    if (f->phase == 3) {
        /* POSIX rename publishes the complete copy, replacing atomically. */
        JOB_IO(j,r,j->fs.rename(j->fs.ctx, j->temporary, f->target));
        if (r) return fail(j, r);
        j->temporary[0] = 0;
        r=undo_copy_mark(j,f);if(r)return fail(j,r);
        metadata(j, f);
        /* Publication succeeded. Preserve the existing kept-source outcome
         * and continue the selection if removing the original is refused. */
        if (j->kind == FM_MOVE && !undo_copying(j)) { r = j->fs.unlink(j->fs.ctx, f->source); if (r) keep_source(j, f->source, r, 0); }
        j->files++; pop(j);
        return 1;
    }
    if (f->next < f->count) {
        struct fm_entry *e = &f->entries[f->next++];
        char source[FM_PATH], target[FM_PATH] = "";
        r = fm_join(source, f->source, e->name);
        if (!r && (j->kind == FM_COPY || j->kind == FM_MOVE)) r = fm_join(target, f->target, e->name);
        if (!r && j->record_undo) { undo_forget(j,source); if (target[0]) undo_forget(j,target); }
        if (!r) r = push(j, source, target);
        if (r) return fail(j, r);
        return 1;
    }
    if (j->kind == FM_DELETE || (j->kind == FM_MOVE && !j->skip_seen && !undo_copying(j))) {
        if (j->kind==FM_DELETE) { JOB_IO(j,r,j->fs.rmdir(j->fs.ctx, f->source)); }
        else r = j->fs.rmdir(j->fs.ctx, f->source);
        /* A folder whose files were kept, or whose medium refuses removal,
         * stays beside its complete copy. */
        if (r && j->kind == FM_MOVE && (j->kept || j->kept_folders || r == -EROFS || r == -EACCES || r == -EPERM || r == -EBUSY))
            keep_source(j, f->source, r, 1);
        else if (r) return fail(j, r);
        if (j->kind == FM_DELETE) j->folders++;
    }
    if (j->kind == FM_COPY || j->kind == FM_MOVE) metadata(j, f);
    pop(j);
    return 1;
}
#undef JOB_IO

void fm_job_answer(struct fm_job *j, enum fm_replace answer)
{
    if (j->state != FM_REPLACE) return;
    j->state = FM_RUNNING;
    if (answer == FM_CANCEL) { j->cancel = 1; return; }
    if (answer == FM_NO) {
        int r = cleanup(j);
        if (r) { fail(j, r); return; }
        j->skip_seen = 1; j->skipped++;
        if (j->depth == 1) j->undo_declined = 1;   /* the root itself: nothing of it changed */
        j->frames[j->depth - 1].target[0] = 0;
        pop(j);
        return;
    }
    j->frames[j->depth - 1].approved = 1;
    if (answer == FM_YES_ALL) j->yes_all = 1;
}

void fm_job_cancel(struct fm_job *j) { j->cancel = 1; if (j->state == FM_REPLACE) j->state = FM_RUNNING; }

void fm_job_destroy(struct fm_job *j)
{
    if (j->fs.close) cleanup(j);
    undo_copy_abort(j);
    for (unsigned i = 0; i < j->depth; i++) free_frame(&j->frames[i]);
    for (unsigned i = 0; i < j->count; i++) free(j->sources ? j->sources[i] : NULL);
    free(j->sources);
    free(j->totals);
    free(j->buffer);
    while (j->kept_items) { struct fm_kept *next = j->kept_items->next; free(j->kept_items); j->kept_items = next; }
    if (j->targets) { for (unsigned i=0;i<j->count;i++) free(j->targets[i]); free(j->targets); }
    undo_unlock(j);
    if (j->undo) { fm_undo_free(j->undo); free(j->undo); }
    rb_job_free(j);
    memset(j, 0, sizeof(*j)); j->input = j->output = -1;
}

#include "recycle.inc"
#include "operations.inc"
#include "system_disk.inc"
#include "cleanup.inc"
