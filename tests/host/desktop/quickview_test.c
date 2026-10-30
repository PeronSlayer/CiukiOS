/* CiukiOS Quick View host tests (FM-32): the previewable types, text
 * normalisation and layout, the executable summary, the bounded preview of a
 * large file, the window (text, picture, program, error), Open File for
 * Editing, a dropped file, renders. SPDX-License-Identifier: MIT */
#include "quickview.h"
#include "acc_test.h"
#include <errno.h>
#include <sys/stat.h>
int setenv(const char *, const char *, int);

static char root[512];
static const char *put(const char *name, const void *data, size_t length)
{
    static char path[8][768]; static unsigned turn;
    char *p = path[turn++ % 8];
    snprintf(p, sizeof(path[0]), "%s/%s", root, name);
    FILE *f = fopen(p, "wb"); assert(f); assert(fwrite(data, 1, length, f) == length); fclose(f);
    return p;
}
static void le16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void le32(uint8_t *p, uint32_t v) { le16(p, v & 0xffff); le16(p + 2, v >> 16); }

/* A PE32 with an RT_VERSION resource: FileVersion 1.2.3.4, ProductVersion 5.6.7.8,
 * CompanyName "Caf\u00e9" (the fixture of files_version_test.c). */
static unsigned char pe_file[1536];
static void pe16(unsigned at,unsigned n) { pe_file[at]=(unsigned char)n; pe_file[at+1]=(unsigned char)(n>>8); }
static void pe32(unsigned at,uint32_t n) { pe16(at,n); pe16(at+2,n>>16); }
static unsigned pe_align4(unsigned at) { return (at+3)&~3u; }
static unsigned pe_key(unsigned at,const char *name)
{
    for (unsigned i=0;;i++) { pe16(at+i*2,(unsigned char)name[i]); if (!name[i]) return at+(i+1)*2; }
}
static void pe_fixture(void)
{
    memset(pe_file,0,sizeof(pe_file)); pe_file[0]='M'; pe_file[1]='Z'; pe32(60,64);
    pe32(64,0x4550); pe16(68,0x14c); pe16(70,1); pe16(84,224); pe16(88,0x10b);
    pe32(64+116,16); pe32(64+136,0x1000); pe32(64+140,512);
    pe32(312+12,0x1000); pe32(312+16,512); pe32(312+20,512);
    pe16(512+14,1); pe32(512+16,16); pe32(512+20,0x80000018);
    pe16(512+24+14,1); pe32(512+40,1); pe32(512+44,0x80000030);
    pe16(512+48+14,1); pe32(512+64,1033); pe32(512+68,80);
    pe32(512+80,0x1100);
    unsigned root=768; pe16(root+2,52); unsigned fixed=pe_align4(pe_key(root+6,"VS_VERSION_INFO"));
    assert(fixed==root+40); pe32(fixed,0xfeef04bd); pe32(fixed+4,0x10000);
    pe32(fixed+8,0x10002); pe32(fixed+12,0x30004); pe32(fixed+16,0x50006); pe32(fixed+20,0x70008);
    unsigned strings=fixed+52; pe16(strings+4,1); unsigned table=pe_align4(pe_key(strings+6,"StringFileInfo"));
    pe16(table+4,1); unsigned company=pe_align4(pe_key(table+6,"040904B0"));
    pe16(company+4,1); pe16(company+2,5); unsigned value=pe_align4(pe_key(company+6,"CompanyName"));
    pe16(value,'C'); pe16(value+2,'a'); pe16(value+4,'f'); pe16(value+6,0xe9); pe16(value+8,0);
    unsigned end=value+10; pe16(company,end-company); pe16(table,end-table); pe16(strings,end-strings); pe16(root,end-root);
    pe32(512+84,end-root);
}
static char edited_program[32], edited_path[768]; static int edits;
static int edit(void *host, const char *program, const char *path)
{
    (void)host; edits++;
    snprintf(edited_program, sizeof(edited_program), "%s", program); snprintf(edited_path, sizeof(edited_path), "%s", path);
    return 0;
}

int main(int argc, char **argv)
{
    assert(argc >= 2);
    snprintf(root, sizeof(root), "%s", argv[1]);
    const char *folder = argc > 2 ? argv[2] : NULL;
    setenv("HOME", root, 1);

    /* Which files offer Quick View: by extension, case-insensitive; never a bare dot name. */
    assert(desk_quickview_kind("/Documents/README.TXT") == DESK_QV_TEXT && desk_quickview_kind("/a/b/autoexec.bat") == DESK_QV_TEXT);
    assert(desk_quickview_kind("/Pictures/Ciuki.PNG") == DESK_QV_IMAGE && desk_quickview_kind("/x.jpeg") == DESK_QV_IMAGE);
    assert(desk_quickview_kind("/Programs/SETUP.EXE") == DESK_QV_EXE && desk_quickview_kind("/w/MFC42.DLL") == DESK_QV_EXE);
    assert(desk_quickview_kind("/Music/song.mp3") == DESK_QV_NONE && desk_quickview_kind("/Documents/.txt") == DESK_QV_NONE);
    assert(desk_quickview_kind("/Documents/notes") == DESK_QV_NONE && desk_quickview_kind("/a.b/file") == DESK_QV_NONE);
    assert(desk_quickview_kind("") == DESK_QV_NONE && desk_quickview_kind(NULL) == DESK_QV_NONE);

    /* Text: CR LF and CR become LF, NUL a space; tabs advance to multiples of 8; Page view wraps at 80 columns. */
    struct qv_text t = {0};
    const char sample[] = "one\r\ntwo\rthree\0four\n\tx";
    assert(!qv_text_set(&t, (const uint8_t *)sample, sizeof(sample) - 1, sizeof(sample) - 1));
    assert(!t.truncated && !strcmp(t.text, "one\ntwo\nthree four\n\tx"));
    assert(!qv_text_layout(&t, 0) && t.count == 4 && t.maxcol == 10);
    size_t s, e; qv_text_line(&t, 2, &s, &e); assert(e - s == 10 && !memcmp(t.text + s, "three four", 10));
    qv_text_free(&t);
    char words[400] = ""; for (int i = 0; i < 30; i++) strcat(words, "abcdefghi ");
    assert(!qv_text_set(&t, (const uint8_t *)words, strlen(words), strlen(words)));
    assert(!qv_text_layout(&t, 0) && t.count == 1);
    assert(!qv_text_layout(&t, QV_PAGE_COLUMNS) && t.count == 4);
    qv_text_line(&t, 0, &s, &e); assert(e - s <= QV_PAGE_COLUMNS);
    qv_text_line(&t, 1, &s, &e); assert(t.text[s] == 'a');   /* every visual line starts on a word */
    qv_text_free(&t);

    /* A Win32 console program: MZ, the PE header at 0x80, i386, CUI 4.0, three sections. */
    uint8_t exe[1024] = {0};
    exe[0] = 'M'; exe[1] = 'Z'; le32(exe + 60, 0x80);
    uint8_t *nt = exe + 0x80; memcpy(nt, "PE\0\0", 4);
    le16(nt + 4, 0x14c); le16(nt + 6, 3); le32(nt + 8, 0x35000000u); le16(nt + 20, 224); le16(nt + 22, 0x0102);
    le16(nt + 24, 0x10b); le32(nt + 40, 0x1234); le16(nt + 64, 4); le16(nt + 72, 4); le32(nt + 80, 0x9000);
    le16(nt + 92, 3);
    const char *program = put("TOOL.EXE", exe, sizeof(exe));
    char summary[QV_SUMMARY];
    assert(!qv_exe_summary(program, NULL, summary, sizeof(summary)));
    assert(strstr(summary, "File:\tTOOL.EXE") && strstr(summary, "Size:\t1024 bytes"));
    assert(strstr(summary, "Win32 (PE) program") && strstr(summary, "Intel 386 (x86)") && strstr(summary, "Windows console (CUI), version 4.0"));
    assert(strstr(summary, "Sections:\t3") && strstr(summary, "Entry point:\t0x00001234") && strstr(summary, "no readable version resource"));
    uint8_t dos[128] = {'M', 'Z'};                                  /* a DOS program: MZ and no new header */
    const char *dosexe = put("GAME.EXE", dos, sizeof(dos));
    assert(!qv_exe_summary(dosexe, NULL, summary, sizeof(summary)) && strstr(summary, "MS-DOS executable (MZ)"));
    const char *fake = put("NOTREAL.EXE", "This is text.\n", 14);
    assert(!qv_exe_summary(fake, NULL, summary, sizeof(summary)) && strstr(summary, "does not begin with an MZ header"));

    /* Files: a short text, a large text (partial preview), a 2x2 BMP, an unsupported type, a missing file. */
    const char *text = put("README.TXT", "Quick View\tpreview\r\nSecond line\r\n", 33);
    size_t big_len = QV_TEXT_MAX + 4096; char *big = malloc(big_len); assert(big);
    for (size_t i = 0; i < big_len; i++) big[i] = i % 64 == 63 ? '\n' : (char)('a' + i % 26);
    const char *large = put("LARGE.LOG", big, big_len); free(big);
    uint8_t bmp[70] = {'B', 'M'}; le32(bmp + 2, 70); le32(bmp + 10, 54); le32(bmp + 14, 40); le32(bmp + 18, 2); le32(bmp + 22, 2);
    le16(bmp + 26, 1); le16(bmp + 28, 24); le32(bmp + 34, 16);
    for (int i = 0; i < 16; i++) bmp[54 + i] = (uint8_t)(i * 15);
    const char *picture = put("TINY.BMP", bmp, sizeof(bmp));
    const char *song = put("SONG.MP3", "ID3", 3);
    char missing[768]; snprintf(missing, sizeof(missing), "%s/GONE.TXT", root);

    static uint32_t pixels[QV_W * QV_H];
    static struct du_ui ui; static struct qv_app app;
    du_init(&ui, pixels, QV_W, QV_H);
    assert(!qv_attach(&app, &ui));
    app.edit = edit;
    assert(app.content == QV_EMPTY && strstr(du_get(&ui, QV_STATUS)->text, "choose a file in Files"));
    assert(app.file_items[0].flags & DU_ITEM_DISABLED);

    assert(!qv_open(&app, text) && app.content == QV_TEXT && app.text.count == 2 && !app.note[0]);
    assert(strstr(du_get(&ui, QV_STATUS)->text, "README.TXT") && strstr(du_get(&ui, QV_STATUS)->text, "Line 1 of 2"));
    assert(!(app.file_items[0].flags & DU_ITEM_DISABLED) && !(app.view_items[0].flags & DU_ITEM_DISABLED));
    du_render(&ui); at_save(folder, "quickview-text", &ui);
    /* Font steps from the keyboard and the menu, bounded at both ends. */
    qv_event(&ui, &(struct du_event){.type = DU_EV_KEY, .ch = '+'}, &app); assert(app.font == 1);
    for (int i = 0; i < 6; i++) qv_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = QV_M_IN}, &app);
    assert(app.font == QV_FONT_STEPS - 1 && (app.view_items[0].flags & DU_ITEM_DISABLED));
    for (int i = 0; i < 6; i++) qv_event(&ui, &(struct du_event){.type = DU_EV_KEY, .ch = '-'}, &app);
    assert(app.font == 0 && (app.view_items[1].flags & DU_ITEM_DISABLED));
    /* Page view toggles, wraps and shows its check mark. */
    qv_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = QV_M_PAGE}, &app);
    assert(app.page && (app.view_items[3].flags & DU_ITEM_CHECKED) && strstr(du_get(&ui, QV_STATUS)->text, "Page view"));
    du_render(&ui); at_save(folder, "quickview-page", &ui);
    qv_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = QV_M_PAGE}, &app); assert(!app.page);
    /* Open File for Editing hands the file to its registered program. */
    qv_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = QV_M_EDIT}, &app);
    assert(edits == 1 && edited_program[0] && !strcmp(edited_path, text));

    /* A large text: the first QV_TEXT_MAX bytes, a notice, and scrolling to the end of the preview. */
    assert(!qv_open(&app, large) && app.content == QV_TEXT && app.text.truncated && app.text.len <= QV_TEXT_MAX);
    assert(strstr(app.note, "Partial preview") && strstr(du_get(&ui, QV_STATUS)->text, "Partial preview"));
    qv_event(&ui, &(struct du_event){.type = DU_EV_KEY, .key = DU_KEY_END}, &app);
    assert(app.top > 0 && app.top + 40 >= app.text.count && app.top + 20 < app.text.count);   /* the last page, about 30 rows */
    qv_event(&ui, &(struct du_event){.type = DU_EV_KEY, .key = DU_KEY_HOME}, &app); assert(app.top == 0);

    /* A picture through the Image Viewer's decoder; text-only commands are disabled. */
    assert(!qv_open(&app, picture) && app.content == QV_IMAGE && app.image.width == 2 && app.image.height == 2);
    assert(strstr(du_get(&ui, QV_STATUS)->text, "TINY.BMP") && (app.view_items[0].flags & DU_ITEM_DISABLED));
    du_render(&ui); at_save(folder, "quickview-picture", &ui);
    edits = 0; qv_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = QV_M_EDIT}, &app);
    assert(edits == 1 && !strcmp(edited_path, picture));

    /* A program: its header summary; no program edits an executable. */
    assert(!qv_open(&app, program) && app.content == QV_SUMMARY_TEXT && app.text.count > 5);
    assert(app.file_items[0].flags & DU_ITEM_DISABLED);
    edits = 0; qv_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = QV_M_EDIT}, &app); assert(!edits);
    du_render(&ui); at_save(folder, "quickview-program", &ui);

    /* A program with a version resource: the summary adds it (the PE32 reader shared with Files). */
    app.version = fm_native_version; pe_fixture();
    const char *versioned = put("VERSIONED.EXE", pe_file, sizeof(pe_file));
    assert(!qv_open(&app, versioned) && app.content == QV_SUMMARY_TEXT);
    assert(strstr(app.text.text, "Version information:") && strstr(app.text.text, "1.2.3.4") && strstr(app.text.text, "Caf\xc3\xa9"));
    /* Errors stay in the window, never crash it. */
    assert(qv_open(&app, song) == -ENOEXEC && app.content == QV_EMPTY && strstr(app.error, "no viewer for this type"));
    assert(qv_open(&app, missing) == -ENOENT && app.content == QV_EMPTY && strstr(app.error, "not found"));
    assert(qv_open(&app, root) != 0 && app.content == QV_EMPTY);
    /* fx-shotfix1: each failure names its own kind of file, a program is never "not a supported picture". */
    char gone_exe[768]; snprintf(gone_exe, sizeof(gone_exe), "%s/GONE.EXE", root);
    assert(qv_open(&app, gone_exe) == -ENOENT && strstr(app.error, "GONE.EXE: the file was not found") && !strstr(app.error, "picture"));
    const char *bad_picture = put("BAD.PNG", "not a png at all", 16);
    assert(qv_open(&app, bad_picture) != 0 && strstr(app.error, "BAD.PNG: ") && strstr(app.error, "supported picture"));
    char folder_exe[768]; snprintf(folder_exe, sizeof(folder_exe), "%s/FOLDER.EXE", root); assert(!mkdir(folder_exe, 0700));
    assert(qv_open(&app, folder_exe) == -EISDIR && strstr(app.error, "this is a folder") && !strstr(app.error, "picture"));
    /* DOS-style names from Start > Run map to the native paths the other programs open. */
    char native[64];
    assert(acc_native_path("C:\\WINDOWS\\CDPLAYER.EXE", native, sizeof(native)) == 1 && !strcmp(native, "/WINDOWS/CDPLAYER.EXE"));
    assert(acc_native_path("d:/Games//Doom/DOOM.EXE", native, sizeof(native)) == 1 && !strcmp(native, "/mnt/d/Games/Doom/DOOM.EXE"));
    assert(acc_native_path("C:", native, sizeof(native)) == 1 && !strcmp(native, "/"));
    assert(acc_native_path("D:\\Games\\.\\Doom\\..\\Quake\\QUAKE.EXE", native, sizeof(native)) == 1 && !strcmp(native, "/mnt/d/Games/Quake/QUAKE.EXE"));
    assert(acc_native_path("D:\\..\\..\\WINDOWS\\CDPLAYER.EXE", native, sizeof(native)) == 1 && !strcmp(native, "/mnt/d/WINDOWS/CDPLAYER.EXE"));
    assert(acc_native_path("D:/Games/../../..", native, sizeof(native)) == 1 && !strcmp(native, "/mnt/d/"));
    assert(acc_native_path("C:/../Games/./Doom/../..", native, sizeof(native)) == 1 && !strcmp(native, "/"));
    assert(acc_native_path("C:/Games/../WINDOWS/X.EXE", native, sizeof(native)) == 1 && !strcmp(native, "/WINDOWS/X.EXE"));
    assert(acc_native_path("D:/..hidden/.../x", native, sizeof(native)) == 1 && !strcmp(native, "/mnt/d/..hidden/.../x"));
    assert(acc_native_path("/WINDOWS/CDPLAYER.EXE", native, sizeof(native)) == 0 && !strcmp(native, "/WINDOWS/CDPLAYER.EXE"));
    assert(acc_native_path("C:\\" "0123456789012345678901234567890123456789012345678901234567890123456789", native, sizeof(native)) < 0);
    {   char *argv[] = {"quickview", "C:\\WINDOWS\\CDPLAYER.EXE"}; int channel, test; const char *path;
        assert(!acc_args(2, argv, "quickview", &channel, &test, &path) && !strcmp(path, "/WINDOWS/CDPLAYER.EXE")); }
    {   char long_path[600]; memset(long_path, 'a', sizeof(long_path));
        memcpy(long_path, "D:\\", 3); long_path[sizeof(long_path)-1] = 0;
        char *argv[] = {"quickview", long_path}; int channel, test; const char *path;
        assert(acc_args(2, argv, "quickview", &channel, &test, &path) == 2);
        long_path[0] = '/'; long_path[1] = 'a';
        assert(acc_args(2, argv, "quickview", &channel, &test, &path) == 2); }
    du_render(&ui);

    /* A file dropped onto the window replaces the preview. */
    char drag[1024]; int n = snprintf(drag, sizeof(drag), "X\nF%s\n", text);
    const char *source = put("DRAG.DAT", drag, (size_t)n);
    assert(!du_drop_source(source));
    qv_event(&ui, &(struct du_event){.type = DU_EV_DROPFILES}, &app);
    assert(app.content == QV_TEXT && !strcmp(app.path, text));

    /* Resize keeps the preview and the status bar at the bottom. */
    uint32_t *wide = calloc(760 * 520 + 1, 4); assert(wide);
    wide[760 * 520] = 0xdeadbeef;
    du_resize(&ui, wide, 760, 520);
    assert(du_get(&ui, QV_STATUS)->box.y == 500 && app.content == QV_TEXT);
    du_render(&ui); assert(wide[760 * 520] == 0xdeadbeef);
    du_resize(&ui, pixels, QV_W, QV_H); free(wide);
    qv_detach(&app);
    puts("quickview: PASS");
    return 0;
}
