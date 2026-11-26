/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 5 (point 4): the Voodoo Graphics settings file.
 *
 * 3dfx's Voodoo Graphics Display Properties sheet (3DFXPS.DLL, Voodoo
 * Graphics driver kit 3.01.00, rkvg.exe SHA-256 1858b298...b83b; 3DFXPS.DLL
 * SHA-256 4124517f...8ee6) hands its Glide settings to Glide through the
 * environment, because Glide sst1 reads only the environment (sst1 init/
 * sst1init.h:60 GETENV = sst1InitGetenv/getenv; no registry reader): its
 * Apply writes "%WINDIR%\glideenv.bat" (fopen "w") with
 *     SET SST_RGAMMA=%.1f / SET SST_GGAMMA=%.1f / SET SST_BGAMMA=%.1f
 *     SET SST_SCREENREFRESH=%d
 *     SET FX_GLIDE_SWAPINTERVAL=%d          (1 "Sync Glide to refresh", 0 not)
 * and, after asking ("Your AUTOEXEC.BAT file needs to be modified in order
 * for Glide(tm) to be aware of the changes you have made"), appends
 * "REM Added by the 3Dfx display properties control panel." and
 * "call %WINDIR%\glideenv.bat" to C:\AUTOEXEC.BAT, so every Windows program
 * started after the next boot carries the variables. CiukiOS's Windows
 * programs do not take their environment from AUTOEXEC.BAT (apps/desktop/
 * protocol.h DESK_SETTING_ENVIRONMENT, fx-sshchk round 8): the board's
 * client libraries (the Voodoo Graphics Glide game DLLs and OpenGL module)
 * read the file themselves when a program starts using them
 * (init_sst1.c cm_voodoo_glide_glideenv), before Glide reads its
 * environment (grGlideInit's _GlideInitEnvironment, sst1 gpci.c; the init
 * library's getenv at grSstWinOpen; fxMesa's FX_GLIDE_SWAPINTERVAL at
 * context creation, Mesa 6.2.1 fxapi.c:573-577).
 *
 * The lines follow COMMAND.COM's SET as a batch file runs it: "SET
 * name=value", the command word in any case after optional blanks or '@',
 * the name upper-cased (COMMAND.COM stores names in upper case), the value
 * the rest of the line; a later SET of a name replaces an earlier one; a
 * line with another command, REM, a label or an empty value sets nothing.
 * Only the names Glide and fxMesa read (prefixes SST_ and FX_) are taken.
 * A name the process already has keeps its value, as a SET a program or a
 * batch file made after AUTOEXEC.BAT wins over AUTOEXEC.BAT's.
 *
 * Pure: no file or environment access; the callers pass the text and the
 * environment functions (init_sst1.c; the host tests; the Control Panel's
 * page reads the same lines, apps/control/voodoo_settings.inc). */
#ifndef CM_VOODOO_GLIDEENV_H
#define CM_VOODOO_GLIDEENV_H

#define CG_GLIDEENV_LEAF "GLIDEENV.BAT"
#define CG_GLIDEENV_MAX_BYTES 4096u          /* a larger file is not read */
#define CG_GLIDEENV_NAME_MAX 64u             /* bytes with the terminator */
#define CG_GLIDEENV_VALUE_MAX 128u
#define CG_GLIDEENV_NAMES_MAX 32u            /* distinct names applied */

static inline int cg_glideenv_blank(char c) { return c == ' ' || c == '\t'; }
static inline char cg_glideenv_upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c; }
static inline int cg_glideenv_name_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}
static inline int cg_glideenv_prefix(const char *name)
{
    return (name[0] == 'S' && name[1] == 'S' && name[2] == 'T' && name[3] == '_') ||
           (name[0] == 'F' && name[1] == 'X' && name[2] == '_');
}

/* The next "SET SST_*|FX_*=value" line of text[*at..bytes). 1 with name
 * (upper case) and value filled, 0 at the end. *at moves past the line. */
static inline int cg_glideenv_next(const char *text, unsigned bytes, unsigned *at, char name[CG_GLIDEENV_NAME_MAX],
                            char value[CG_GLIDEENV_VALUE_MAX])
{
    while (*at < bytes) {
        unsigned i = *at, end = i;
        while (end < bytes && text[end] != '\n' && text[end] != '\r' && text[end] != 0x1a) end++;
        *at = end < bytes ? end + 1u : end;
        while (i < end && (cg_glideenv_blank(text[i]) || text[i] == '@')) i++;
        if (end - i < 4u || cg_glideenv_upper(text[i]) != 'S' || cg_glideenv_upper(text[i + 1]) != 'E' ||
            cg_glideenv_upper(text[i + 2]) != 'T' || !cg_glideenv_blank(text[i + 3]))
            continue;
        i += 4u;
        while (i < end && cg_glideenv_blank(text[i])) i++;
        unsigned n = 0;
        while (i < end && cg_glideenv_name_char(text[i]) && n + 1u < CG_GLIDEENV_NAME_MAX)
            name[n++] = cg_glideenv_upper(text[i++]);
        name[n] = 0;
        if (!n || i >= end || text[i] != '=' || !cg_glideenv_prefix(name)) continue;
        i++;
        unsigned v = 0;
        while (i < end && v + 1u < CG_GLIDEENV_VALUE_MAX) value[v++] = text[i++];
        if (i < end) continue;                          /* longer than a value Glide reads: skipped */
        value[v] = 0;
        if (!v) continue;                               /* "SET X=" removes X: nothing to add */
        return 1;
    }
    return 0;
}

static inline int cg_glideenv_same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
/* Apply text to the environment: get(ctx, name) answers whether the
 * process has the name (non-NULL), put(ctx, name, value) sets it (0 on
 * success). Names present before the call keep their values; within the
 * file the last SET of a name wins. Returns the names set. */
typedef const char *(*cg_glideenv_get)(void *ctx, const char *name);
typedef int (*cg_glideenv_put)(void *ctx, const char *name, const char *value);
static inline unsigned cg_glideenv_apply(const char *text, unsigned bytes, cg_glideenv_get get, cg_glideenv_put put, void *ctx)
{
    char mine[CG_GLIDEENV_NAMES_MAX][CG_GLIDEENV_NAME_MAX], name[CG_GLIDEENV_NAME_MAX], value[CG_GLIDEENV_VALUE_MAX];
    unsigned owned = 0, at = 0;
    if (!text || !get || !put) return 0;
    if (bytes > CG_GLIDEENV_MAX_BYTES) return 0;
    while (cg_glideenv_next(text, bytes, &at, name, value)) {
        unsigned k = 0;
        while (k < owned && !cg_glideenv_same(mine[k], name)) k++;
        if (k == owned) {
            if (get(ctx, name) || owned == CG_GLIDEENV_NAMES_MAX) continue;   /* inherited: kept */
            for (unsigned c = 0; c < CG_GLIDEENV_NAME_MAX; c++) mine[owned][c] = name[c];
            owned++;
        }
        (void)put(ctx, name, value);
    }
    return owned;
}
#endif
