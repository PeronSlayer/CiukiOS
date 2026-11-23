/* fx-folderids host fixture: the layout fact and the expected machine paths
 * of the kernel's folder-ID helper (src/kernel/include/ciuki/folder_path.h).
 *
 * Including this header in a kernel host test does two things:
 *  - native_layout_active() answers from CIUKI_FIXTURE_NATIVE ("1": a native
 *    layout, anything else: a layout-0 volume);
 *  - before main, the program runs ITSELF a second time with
 *    CIUKI_FIXTURE_NATIVE=1 (a child that must exit 0, run to completion
 *    first and sequentially, so the two runs never share a temporary file),
 *    then continues as the layout-0 run. Set CIUKI_FIXTURE_NATIVE=0 or 1 to
 *    run a single layout.
 * A test names a path it expects the code to touch with fixture_folder()
 * or fixture_settings(), never with a literal. A test that already owns a
 * layout switch (its own native_layout_active) does not include this header.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FOLDER_FIXTURE_H
#define CIUKI_FOLDER_FIXTURE_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/shared/native_locations.h"
/* The kernel headers the tests include redefine names <unistd.h> and
 * <sys/wait.h> use (errno-style macros), so the few calls the re-run needs are
 * declared here with the glibc prototypes (pid_t int, ssize_t long). */
extern int fork(void);
extern int execv(const char *, char *const[]);
extern int waitpid(int, int *, int);
extern long readlink(const char *, char *, unsigned long);
extern void _exit(int);
extern int setenv(const char *, const char *, int);

static inline bool fixture_native(void)
{
    const char *value = getenv("CIUKI_FIXTURE_NATIVE");
    return value && value[0] == '1';
}
bool native_layout_active(void);
bool native_layout_active(void) { return fixture_native(); }
/* "<drive><machine folder of id>/<leaf>" in a small ring of buffers. */
static inline const char *fixture_folder_on(const char *drive, uint32_t id, const char *leaf)
{
    static char ring[8][160];
    static unsigned at;
    char *out = ring[at++ & 7];
    const char *folder = nl_name_machine_path(id, fixture_native());
    snprintf(out, sizeof(ring[0]), "%s%s/%s", drive, folder ? folder : "?", leaf);
    return out;
}
static inline const char *fixture_folder(uint32_t id, const char *leaf)
{ return fixture_folder_on("C:", id, leaf); }
static inline const char *fixture_dir(uint32_t id)
{
    static char ring[4][96];
    static unsigned at;
    char *out = ring[at++ & 3];
    const char *folder = nl_name_machine_path(id, fixture_native());
    snprintf(out, sizeof(ring[0]), "C:%s", folder ? folder : "?");
    return out;
}
static inline const char *fixture_settings(const char *leaf) { return fixture_folder(50, leaf); }
static inline const char *fixture_settings_nodrive(const char *leaf) { return fixture_folder_on("", 50, leaf); }

__attribute__((constructor)) static void fixture_run_native_layout(int argc, char **argv)
{
    (void)argc;
    if (getenv("CIUKI_FIXTURE_NATIVE")) return;
    fflush(NULL);
    int child = fork();
    if (child < 0) { perror("fork"); _exit(2); }
    if (!child) {
        char path[4096];
        long n = readlink("/proc/self/exe", path, sizeof(path) - 1);
        if (n <= 0) _exit(127);
        path[n] = 0;
        setenv("CIUKI_FIXTURE_NATIVE", "1", 1);
        execv(path, argv);
        _exit(127);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child || (status & 0x7f) || ((status >> 8) & 0xff)) {
        fprintf(stderr, "FAIL: the native-layout run of %s did not pass (status %d)\n", argv[0], status);
        _exit(1);
    }
    setenv("CIUKI_FIXTURE_NATIVE", "0", 1);
}
#endif
