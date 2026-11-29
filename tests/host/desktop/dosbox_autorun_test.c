#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
/* /Programs/dosbox COMMAND typing (apps/dosbox/autorun.h): line split, US set-1
 * key events decoded back by an independent US keyboard table, and the
 * resume point after a focus loss.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/dosbox/autorun.h"
#include "../../../apps/dosbox/startup.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* IBM PC/AT US layout, scan code set 1 make codes (independent of autorun.h). */
static const char *const us_rows[][3] = {
    {"\x02", "1234567890-=", "!@#$%^&*()_+"},
    {"\x10", "qwertyuiop[]", "QWERTYUIOP{}"},
    {"\x1e", "asdfghjkl;'`", "ASDFGHJKL:\"~"},
    {"\x2b", "\\zxcvbnm,./", "|ZXCVBNM<>?"},
};
static char decode(unsigned code, int shift)
{
    if (code == 0x39) return ' ';
    for (unsigned r = 0; r < sizeof(us_rows) / sizeof(us_rows[0]); r++) {
        unsigned first = (unsigned char)us_rows[r][0][0], n = (unsigned)strlen(us_rows[r][1]);
        if (code >= first && code < first + n) return us_rows[r][shift ? 2 : 1][code - first];
    }
    return 0;
}
/* Types the events into a model keyboard: Shift state, a character per key
 * down, '\n' per Enter; checks every down has its up. */
static void replay(const struct dosbox_key *keys, int count, char *out, size_t size)
{
    int shift = 0, held[0x80] = {0};
    size_t at = 0;
    for (int i = 0; i < count; i++) {
        const struct dosbox_key *k = &keys[i];
        assert(k->code > 0 && k->code < 0x80 && k->down <= 1);
        assert(held[k->code] != k->down);
        held[k->code] = k->down;
        if (k->code == CIUKI_KEY_LEFTSHIFT) { shift = k->down; continue; }
        assert(k->line_end == (k->code == CIUKI_KEY_ENTER && !k->down));
        if (!k->down) continue;
        assert(at + 1 < size);
        out[at++] = k->code == CIUKI_KEY_ENTER ? '\n' : decode(k->code, shift);
        assert(out[at - 1]);
        assert((unsigned)i == k->main && k->group <= k->main);
    }
    for (unsigned c = 0; c < 0x80; c++) assert(!held[c]);
    out[at] = 0;
}
static void typed(const char *command, const char *expect)
{
    struct dosbox_key keys[DOSBOX_KEYS_MAX];
    char out[2 * DOSBOX_COMMAND_MAX];
    int n = dosbox_command_keys(command, keys, DOSBOX_KEYS_MAX);
    assert(n > 0);
    replay(keys, n, out, sizeof(out));
    if (strcmp(out, expect)) { fprintf(stderr, "'%s' typed '%s', expected '%s'\n", command, out, expect); assert(0); }
}

int main(void)
{
    struct dosbox_key explicit_keys[(DOSBOX_KEYS_MAX*4u)];char explicit_text[512];
    struct dosbox_startup startup={"D:\\PROGRA~7\\LONGAP~9.EXE","/keep \"two words\" \"\"","E:\\WORKIN~3",0,0};
    int events=dosbox_startup_keys(&startup,explicit_keys,(DOSBOX_KEYS_MAX*4u));assert(events>0);
    replay(explicit_keys,events,explicit_text,sizeof(explicit_text));
    assert(!strcmp(explicit_text,"E:\nCD E:\\WORKIN~3\nD:\\PROGRA~7\\LONGAP~9.EXE /keep \"two words\" \"\"\n"));
    struct dosbox_profile profile;dosbox_profile_default(&profile,"C:\\OLD.EXE /saved");
    strcpy(profile.directory,"C:\\OLD");strcpy(profile.batch,"C:\\PREP.BAT");
    profile.ems=2048;profile.fast_paste=1;profile.mouse_exclusive=1;
    struct dosbox_profile saved=profile;unsigned prefix=0;
    events=dosbox_startup_profile_keys(&startup,&profile,explicit_keys,DOSBOX_KEYS_MAX*4u,&prefix);
    assert(events>0 && prefix>0 && !memcmp(&saved,&profile,sizeof(profile)));
    replay(explicit_keys,events,explicit_text,sizeof(explicit_text));
    assert(!strcmp(explicit_text,"C:\\PREP.BAT\nE:\nCD E:\\WORKIN~3\nD:\\PROGRA~7\\LONGAP~9.EXE /keep \"two words\" \"\"\n"));
    profile.dosmode.enabled=1;
    assert(dosbox_startup_profile_keys(&startup,&profile,explicit_keys,DOSBOX_KEYS_MAX*4u,&prefix)==-2);
    puts("PASS fx-os-session explicit DOS shortcut overrides saved command/arguments/cwd; policy and profile stay intact; MS-DOS mode refuses");
    char tail[127];memset(tail,'x',125);tail[125]=0;startup.arguments=tail;
    assert(dosbox_startup_keys(&startup,explicit_keys,(DOSBOX_KEYS_MAX*4u))>0);
    startup.arguments="bad|host command";assert(dosbox_startup_keys(&startup,explicit_keys,(DOSBOX_KEYS_MAX*4u))<0);
    /* fx-doslongpath: the owner's deep folder, typed as on the trial machine:
     * the 65-character directory fits the 67-byte CDS; 67 characters would not. */
    {
        struct dosbox_startup deep={"D:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES\\DUKE3D\\DUKE3D.EXE","",
                                    "D:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES\\DUKE3D",0,0};
        events=dosbox_startup_keys(&deep,explicit_keys,(DOSBOX_KEYS_MAX*4u));assert(events>0);
        replay(explicit_keys,events,explicit_text,sizeof(explicit_text));
        assert(!strcmp(explicit_text,"D:\nCD D:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES\\DUKE3D\n"
                                     "D:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES\\DUKE3D\\DUKE3D.EXE\n"));
        deep.directory="D:\\DLPDIR01\\DLPDIR02\\DLPDIR03\\DLPDIR04\\DLPDIR05\\DLPDIR06\\ABCDEF.GHI";   /* 67 */
        assert(strlen(deep.directory)==67 && dosbox_startup_keys(&deep,explicit_keys,(DOSBOX_KEYS_MAX*4u))<0);
    }
    /* fx-bc-dospipe (AX-17): a pipe types COMMAND.COM's own redirections to
     * the VM's pipe-bound names after the tail; FreeCOM's 256-byte line bound
     * holds. Before this lane the DOS Box had no pipe mode. */
    struct dosbox_startup piped={"D:\\DOCUME~1\\OLD.EXE","/a b","D:\\DOCUME~1",1,0};
    events=dosbox_startup_keys(&piped,explicit_keys,(DOSBOX_KEYS_MAX*4u));assert(events>0);
    replay(explicit_keys,events,explicit_text,sizeof(explicit_text));
    assert(!strcmp(explicit_text,"D:\nCD D:\\DOCUME~1\nD:\\DOCUME~1\\OLD.EXE /a b <C:\\CIUKI$\\IN >C:\\CIUKI$\\OUT\n"));
    piped.arguments="";events=dosbox_startup_keys(&piped,explicit_keys,(DOSBOX_KEYS_MAX*4u));assert(events>0);
    replay(explicit_keys,events,explicit_text,sizeof(explicit_text));
    assert(!strcmp(explicit_text,"D:\nCD D:\\DOCUME~1\nD:\\DOCUME~1\\OLD.EXE <C:\\CIUKI$\\IN >C:\\CIUKI$\\OUT\n"));
    static char long_name[260];memset(long_name,'A',sizeof(long_name)-1);memcpy(long_name,"D:\\",3);
    long_name[254-(sizeof(DOSBOX_PIPE_REDIRECT)-1)]=0;piped.executable=long_name;
    assert(dosbox_startup_keys(&piped,explicit_keys,(DOSBOX_KEYS_MAX*4u))>0);
    long_name[254-(sizeof(DOSBOX_PIPE_REDIRECT)-1)]='A';long_name[255-(sizeof(DOSBOX_PIPE_REDIRECT)-1)]=0;
    assert(dosbox_startup_keys(&piped,explicit_keys,(DOSBOX_KEYS_MAX*4u))<0);
    piped.pipe=0;assert(dosbox_startup_keys(&piped,explicit_keys,(DOSBOX_KEYS_MAX*4u))>0);
    /* The end of the piped command, from STATUS. */
    int32_t status=0;
    assert(!dosbox_pipe_outcome(0,CIUKI_DOSVM_RUNNING,CIUKI_DOSVM_SHELL_READY,0,0,&status));        /* typing */
    assert(!dosbox_pipe_outcome(1,CIUKI_DOSVM_RUNNING,0,0,0,&status));                              /* running */
    assert(dosbox_pipe_outcome(1,CIUKI_DOSVM_RUNNING,CIUKI_DOSVM_SHELL_READY|CIUKI_DOSVM_PROGRAM_RETURNED,
                               CIUKI_DOSVM_EXIT_VALID|0x0107,0,&status) && status==0x0107);
    assert(dosbox_pipe_outcome(1,CIUKI_DOSVM_RUNNING,CIUKI_DOSVM_SHELL_READY|CIUKI_DOSVM_PROGRAM_RETURNED,0,0,&status) && status==-EIO);
    assert(!dosbox_pipe_outcome(1,CIUKI_DOSVM_RUNNING,CIUKI_DOSVM_PROGRAM_RETURNED,CIUKI_DOSVM_EXIT_VALID,0,&status)); /* not yet at the prompt */
    assert(dosbox_pipe_outcome(1,CIUKI_DOSVM_RUNNING,CIUKI_DOSVM_SHELL_READY,0,0,&status) && status==-ENOENT);  /* never ran */
    assert(dosbox_pipe_outcome(1,CIUKI_DOSVM_RUNNING,CIUKI_DOSVM_LAUNCH_FAILED,0,11,&status) && status==-ENOEXEC);
    assert(dosbox_pipe_outcome(1,CIUKI_DOSVM_RUNNING,CIUKI_DOSVM_LAUNCH_FAILED,0,2,&status) && status==-ENOENT);
    assert(dosbox_pipe_outcome(0,CIUKI_DOSVM_STOPPED,0,0,0,&status) && status==-EIO);
    puts("PASS fx-bc-dospipe DOS Box pipe mode: redirected command line, line bound, STATUS outcome (exit word, never ran, EXEC failure, stop)");
    /* fx-dosfromwin: the session's COMMAND.COM with a Windows caller's line
     * (DOS_RUN --shell): redirection and separators are the shell's; a
     * program's tail still refuses them; CR/LF never pass. */
    struct dosbox_startup shell={"C:\\COMMAND.COM","/C D:\\SETUP\\INSTALL.BAT > LOG.TXT","D:\\SETUP",0,1};
    events=dosbox_startup_keys(&shell,explicit_keys,(DOSBOX_KEYS_MAX*4u));assert(events>0);
    replay(explicit_keys,events,explicit_text,sizeof(explicit_text));
    assert(!strcmp(explicit_text,"D:\nCD D:\\SETUP\nC:\\COMMAND.COM /C D:\\SETUP\\INSTALL.BAT > LOG.TXT\n"));
    shell.shell=0;assert(dosbox_startup_keys(&shell,explicit_keys,(DOSBOX_KEYS_MAX*4u))<0);
    shell.shell=1;shell.arguments="/C A.BAT\r\nFORMAT C:";assert(dosbox_startup_keys(&shell,explicit_keys,(DOSBOX_KEYS_MAX*4u))<0);
    shell.arguments="/C DIR | FIND \"X\"";shell.pipe=1;
    events=dosbox_startup_keys(&shell,explicit_keys,(DOSBOX_KEYS_MAX*4u));assert(events>0);
    replay(explicit_keys,events,explicit_text,sizeof(explicit_text));
    assert(!strcmp(explicit_text,"D:\nCD D:\\SETUP\nC:\\COMMAND.COM /C DIR | FIND \"X\" <C:\\CIUKI$\\IN >C:\\CIUKI$\\OUT\n"));
    puts("PASS fx-dosfromwin DOS Box shell startup: COMMAND.COM with the caller's line, redirection kept for the shell only, CR/LF refused, pipe mode");

    for (int c=32;c<=126;c++) {
        int shift=0; unsigned code=dosbox_key_for((char)c,&shift);
        assert(code && decode(code,shift)==c);
    }
    /* The Programs > Games commands (apps/desktop/catalog.h desk_games). */
    typed("\\WOLF3D\\WOLF3D.EXE", "CD \\WOLF3D\nWOLF3D.EXE\n");
    typed("\\DOOM\\DOOM.EXE -config CIUKI.CFG", "CD \\DOOM\nDOOM.EXE -config CIUKI.CFG\n");
    typed("\\QUAKE\\QUAKE.EXE", "CD \\QUAKE\nQUAKE.EXE\n");
    typed("\\WAR2\\WAR2.BAT", "CD \\WAR2\nWAR2.BAT\n");
    typed("\\DUKE3D\\DUKE3D.BAT", "CD \\DUKE3D\nDUKE3D.BAT\n");
    /* One line: no directory before the program, or not a path. */
    typed("\\RUNREC.COM \\DOOM DOOM.EXE", "\\RUNREC.COM \\DOOM DOOM.EXE\n");
    typed("DIR /W", "DIR /W\n");
    typed("\\WOLF3D\\", "\\WOLF3D\\\n");
    typed("C:\\GAMES_1\\A=B,C.EXE x", "C:\nCD \\GAMES_1\nA=B,C.EXE x\n");
    typed("E:\\SETUP\\INSTALL.COM /S", "E:\nCD \\SETUP\nINSTALL.COM /S\n");
    typed("D:\\START.COM", "D:\nCD \\\nSTART.COM\n");
    typed("\\A\\B\\C.EXE 0123456789", "CD \\A\\B\nC.EXE 0123456789\n");
    /* Refused: empty, edge spaces, untypable characters, too long. */
    struct dosbox_key keys[DOSBOX_KEYS_MAX];
    static const char *const bad[] = {"", " DIR", "DIR ", "DOOM;", "A\tB", "\xc3\xa9", "A|B", "A>B"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) assert(dosbox_command_keys(bad[i], keys, DOSBOX_KEYS_MAX) == -1);
    char longest[DOSBOX_COMMAND_MAX + 2];
    memset(longest, 'A', sizeof(longest)); longest[DOSBOX_COMMAND_MAX] = 0;
    assert(dosbox_command_keys(longest, keys, DOSBOX_KEYS_MAX) > 0);
    longest[DOSBOX_COMMAND_MAX] = 'A'; longest[DOSBOX_COMMAND_MAX + 1] = 0;
    assert(dosbox_command_keys(longest, keys, DOSBOX_KEYS_MAX) == -1);
    assert(dosbox_command_keys("DIR", keys, 8) == -1);           /* the caller's buffer is too small */
    /* Resume after a focus loss at each event of "Ab": Shift, A down/up, Shift up | b down/up | Enter. */
    int n = dosbox_command_keys("Ab", keys, DOSBOX_KEYS_MAX);
    assert(n == 8 && keys[0].code == CIUKI_KEY_LEFTSHIFT && keys[1].code == CIUKI_KEY_A && keys[4].code == CIUKI_KEY_B);
    static const unsigned resume[] = {0, 0, 4, 4, 4, 6, 6, 7, 8};
    for (unsigned i = 0; i <= 8; i++) assert(dosbox_resume(keys, 8, i) == resume[i]);
    char launched[2 * DOSBOX_COMMAND_MAX];
    n = dosbox_launch_keys("\\DOOM\\DOOM.EXE -config CIUKI.CFG", keys, DOSBOX_KEYS_MAX);
    assert(n > 0); replay(keys, n, launched, sizeof(launched));
    assert(!strcmp(launched, "CD \\DOOM\nDOOM.EXE -config CIUKI.CFG\n"));
    longest[DOSBOX_COMMAND_MAX] = 0;
    assert(dosbox_launch_keys(longest, keys, DOSBOX_KEYS_MAX) > 0);
    assert(dosbox_launch_keys("DOOM", keys, 8) == -1);
    puts("PASS dosbox autorun: \\DIR\\PROGRAM split into CD and the program, US set-1 events decode back, refusals, focus-loss resume");
    return 0;
}
