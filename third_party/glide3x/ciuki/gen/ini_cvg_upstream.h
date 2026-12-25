/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Parsing code for grabbing information from "voodoo2.ini" initialization file
**
*/

/* MODIFIED by CiukiOS on 2026-12-03, license section 3.2(d):
 * complete original parser functions and DAC interpreter/search;
 * private context, bounded memory/text, checked fields/stack/I/O.
 * See ciuki/PATCHES.md. Original vendored bytes are unchanged. */

typedef struct {
    unsigned char type;
    unsigned char addr;
    FxU32 data;
    FxU32 mask;
    void *nextRdWr;
} sst1InitDacRdWrStruct;

typedef struct {
    FxU32 width;
    FxU32 height;
    FxU32 refresh;
    FxU32 video16BPP;
    sst1InitDacRdWrStruct *setVideoRdWr;
    void *nextSetVideo;
} sst1InitDacSetVideoStruct;

typedef struct {
    FxU32 frequency;
    sst1InitDacRdWrStruct *setMemClkRdWr;
    void *nextSetMemClk;
} sst1InitDacSetMemClkStruct;

typedef struct {
    FxU32 video16BPP;
    sst1InitDacRdWrStruct *setVideoModeRdWr;
    void *nextSetVideoMode;
} sst1InitDacSetVideoModeStruct;

typedef struct {
    char dacManufacturer[100];
    char dacDevice[100];
    sst1InitDacRdWrStruct *detect;
    sst1InitDacSetVideoStruct *setVideo;
    sst1InitDacSetMemClkStruct *setMemClk;
    sst1InitDacSetVideoModeStruct *setVideoMode;
    void *nextDac;
} sst1InitDacStruct;

#define kMaxEnvVarLen 100
#define kMaxEnvValLen 256
typedef struct {
    char envVariable[kMaxEnvVarLen];
    char envValue[kMaxEnvValLen];
    void *nextVar;
} sst1InitEnvVarStruct;


#define DACRDWR_TYPE_WR                    0
#define DACRDWR_TYPE_RDMODWR               1
#define DACRDWR_TYPE_RDNOCHECK             2
#define DACRDWR_TYPE_RDCHECK               3
#define DACRDWR_TYPE_RDPUSH                4
#define DACRDWR_TYPE_WRMOD_POP             5
#define DACRDWR_MAX_PUSH    16

#include "../ini_platform.h"

static int sst1_isspace(struct cg_ini *c, int ch);

static int sst1InitFgetc(struct cg_ini *c, struct ini_file *stream);

static int sst1InitFgets(struct cg_ini *c, char *string, struct ini_file *stream);

static void sst1InitToLower(struct cg_ini *c, char *string);

static int sst1InitParseFieldCfg(struct cg_ini *c, char *string);

static int sst1InitParseDacRdWr(struct cg_ini *c, char *string, sst1InitDacRdWrStruct *dacRdWrPtr);

static int sst1InitParseDacRdWrString(struct cg_ini *c, char *string, sst1InitDacStruct *dacBase);

static int sst1InitParseSetVideoString(struct cg_ini *c, char *string, sst1InitDacStruct *dacBase);

static int sst1InitParseSetMemClkString(struct cg_ini *c, char *string,
  sst1InitDacStruct *dacBase);

static int sst1InitParseSetVideoModeString(struct cg_ini *c, char *string,
  sst1InitDacStruct *dacBase);

static int sst1InitParseFieldDac(struct cg_ini *c, char *string);

static FxBool sst1InitExecuteDacRdWr(struct cg_ini *c, void *sstbase, sst1InitDacRdWrStruct
  *dacRdWrBase);

static FxBool sst1InitDacDetectINI(struct cg_ini *c, void *sstbase);

static int sst1_isspace(struct cg_ini *c, int ch)
{
    (void)c;
    switch(ch) {
    case ' ':  case '\t':
    case '\n': case '\r':
    case '\f': case '\v': return 1;
    }
    return 0;
}

static int sst1InitFgetc(struct cg_ini *c, struct ini_file *stream)
{
    int charRead, charReadL;
    int inComment;

    inComment = 0;
    while(1) {
        charRead = ini_fgetc(c, stream);
        if(inComment == 1) {
            if(charRead <= 0)
                return(0);
            else if(charRead == '\n')
                inComment = 0;
            c->column = 0;
            c->validChars = 0;
            continue;
        } else if(c->column == 0 && charRead == '#') {
            /* Comment line */
            inComment = 1;
            c->column = 0;
            c->validChars = 0;
        } else if(charRead <= 0) {
                return(0);
        } else {
            if(charRead == '\n') {
                if(c->validChars > 0) {
                    c->validChars = 0;
                    c->column = 0;
                    return(charRead);
                } else
                    continue;
            } else {
                if(sst1_isspace(c, charRead))
                    continue;
                c->validChars++;
                c->column++;
                charReadL = charRead;
                if (charReadL >= 'a' && charReadL <= 'z')
                    charReadL -= ('a'-'A');
                return(charReadL);
            }
        }
    }
}

static int sst1InitFgets(struct cg_ini *c, char *string, struct ini_file *stream)
{
    int validChars = 0;
    char *ptr = string;
    int charRead;

    while(0 != ((charRead = sst1InitFgetc(c, stream)))) {
        if (validChars >= c->line_bytes - 2) { c->error = -22; return 0; }
        *ptr++ = (char) charRead;
        validChars++;
        if(charRead == '\n') {
            *ptr = 0;
            break;
        }
    }
    if (validChars && ptr[-1] != '\n') *ptr++ = '\n';
    *ptr = 0;
    return(validChars);
}

static void sst1InitToLower(struct cg_ini *c, char *string)
{
    (void)c;
    char *ptr = string;

    while(*ptr) {
        if (*ptr >= 'A' && *ptr <= 'Z')
            *ptr += ('a'-'A');
        ptr++;
    }
}

static int sst1InitParseFieldCfg(struct cg_ini *c, char *string)
{
    char *envName, *envVal;
    sst1InitEnvVarStruct *envVarsPtr;

    if((envName = ini_token(c, string, "=")) == NULL)
        return(0);
    if((envVal = ini_token(c, NULL, "=")) == NULL)
        /* Valid environment variable, NULL value */
        return(1);

    /* .ini canonical form is now lower case */
    if (!c->sst1) sst1InitToLower(c, envName);
    sst1InitToLower(c, envVal);

    if (strlen(envName) >= kMaxEnvVarLen || strlen(envVal) >= kMaxEnvValLen) return 0;
    if(c->envVarsBase == NULL) {
        if((envVarsPtr = ini_alloc(c, sizeof(sst1InitEnvVarStruct))) == NULL)
            return(0);
        c->envVarsBase = envVarsPtr;
    } else {
        envVarsPtr = c->envVarsBase;
        while(1) {
            if(envVarsPtr->nextVar == NULL)
                break;
            else
               envVarsPtr = envVarsPtr->nextVar;
        }
        if((envVarsPtr->nextVar = ini_alloc(c, sizeof(sst1InitEnvVarStruct))) == NULL)
            return(0);
        envVarsPtr = envVarsPtr->nextVar;
    }
    envVarsPtr->nextVar = NULL;
    strcpy(envVarsPtr->envVariable, envName);
    strcpy(envVarsPtr->envValue, envVal);

    return(1);
}

static int sst1InitParseDacRdWr(struct cg_ini *c, char *string, sst1InitDacRdWrStruct *dacRdWrPtr)
{
    char *addr, *data, *mask, *addrDataCmd;
    char *stringCpy = ini_scratch(c, string);
    if (!stringCpy) return 0;
    int i1, i2, i3;

    if (strlen(string) < 6) return ini_scratch_end(c, stringCpy, 0);
    strcpy(stringCpy, string);

    if(stringCpy[5] == '(') {
        stringCpy[5] = 0;
        addrDataCmd = &stringCpy[6];
    } else if(strlen(string) > 7 && stringCpy[7] == '(') {
        stringCpy[7] = 0;
        addrDataCmd = &stringCpy[8];
    } else if(strlen(string) > 8 && stringCpy[8] == '(') {
        stringCpy[8] = 0;
        addrDataCmd = &stringCpy[9];
    } else if(strlen(string) > 9 && stringCpy[9] == '(') {
        stringCpy[9] = 0;
        addrDataCmd = &stringCpy[10];
    } else
        return ini_scratch_end(c, stringCpy, (0));

    if(!strcmp(stringCpy, "dacwr")) {
        if((addr = ini_token(c, addrDataCmd, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if((data = ini_token(c, NULL, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(data[strlen(data)-1] != ')')
            return ini_scratch_end(c, stringCpy, (0));
        data[strlen(data)-1] = '\0';
        dacRdWrPtr->type = DACRDWR_TYPE_WR;
        if (ini_scan(addr, "%i", &i1) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        if (ini_scan(data, "%i", &i2) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        dacRdWrPtr->addr = i1;
        dacRdWrPtr->data = i2;
    } else if(!strcmp(stringCpy, "dacwrpop")) {
        if((addr = ini_token(c, addrDataCmd, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if((mask = ini_token(c, NULL, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if((data = ini_token(c, NULL, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(data[strlen(data)-1] != ')')
            return ini_scratch_end(c, stringCpy, (0));
        data[strlen(data)-1] = 0;
        dacRdWrPtr->type = DACRDWR_TYPE_WRMOD_POP;
        if (ini_scan(addr, "%i", &i1) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        if (ini_scan(mask, "%i", &i2) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        if (ini_scan(data, "%i", &i3) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        dacRdWrPtr->addr = i1;
        dacRdWrPtr->mask = i2;
        dacRdWrPtr->data = i3;
    } else if(!strcmp(stringCpy, "dacrdwr")) {
        if((addr = ini_token(c, addrDataCmd, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if((mask = ini_token(c, NULL, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if((data = ini_token(c, NULL, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(data[strlen(data)-1] != ')')
            return ini_scratch_end(c, stringCpy, (0));
        data[strlen(data)-1] = 0;
        dacRdWrPtr->type = DACRDWR_TYPE_RDMODWR;
        if (ini_scan(addr, "%i", &i1) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        if (ini_scan(mask, "%i", &i2) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        if (ini_scan(data, "%i", &i3) != 1)
            return ini_scratch_end(c, stringCpy, (0));
        dacRdWrPtr->addr = i1;
        dacRdWrPtr->mask = i2;
        dacRdWrPtr->data = i3;
    } else if(!strcmp(stringCpy, "dacrd")) {
        if((addr = ini_token(c, addrDataCmd, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(addr[strlen(addr)-1] == ')') {
            dacRdWrPtr->type = DACRDWR_TYPE_RDNOCHECK;
            addr[strlen(addr)-1] = 0;
            if (ini_scan(addr, "%i", &i1) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr->addr = i1;
        } else {
            dacRdWrPtr->type = DACRDWR_TYPE_RDCHECK;
            if((data = ini_token(c, NULL, ",")) == NULL)
                return ini_scratch_end(c, stringCpy, (0));
            if(data[strlen(data)-1] != ')')
                return ini_scratch_end(c, stringCpy, (0));
            data[strlen(data)-1] = 0;
            if (ini_scan(addr, "%i", &i1) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            if (ini_scan(data, "%i", &i2) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr->addr = i1;
            dacRdWrPtr->data = i2;
        }
    } else if(!strcmp(stringCpy, "dacrdpush")) {
        if((addr = ini_token(c, addrDataCmd, ",")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(addr[strlen(addr)-1] == ')') {
            dacRdWrPtr->type = DACRDWR_TYPE_RDPUSH;
            addr[strlen(addr)-1] = 0;
            if (ini_scan(addr, "%i", &i1) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr->addr = i1;
        } else
            return ini_scratch_end(c, stringCpy, (0));
    } else {
        return ini_scratch_end(c, stringCpy, (0));
    }

    if (i1 < 0 || i1 > 3) return ini_scratch_end(c, stringCpy, 0);
    return ini_scratch_end(c, stringCpy, (1));
}

static int sst1InitParseDacRdWrString(struct cg_ini *c, char *string, sst1InitDacStruct *dacBase)
{
    int cntr = 0;
    int i;
    sst1InitDacRdWrStruct *dacRdWrPtr;
    char *dacRdWrCmd;
    char *stringCpy = ini_scratch(c, string);
    if (!stringCpy) return 0;

    while(1) {
        strcpy(stringCpy, string);
        if((dacRdWrCmd = ini_token(c, stringCpy, ";")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(cntr == 0) {
            if(!(dacBase->detect = ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr = dacBase->detect;
        } else {
            for(i=0; i<(cntr-1); i++) {
                if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                    return ini_scratch_end(c, stringCpy, (0));
            }
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL) {
                break;
            }
            if(!(dacRdWrPtr->nextRdWr = ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));

            dacRdWrPtr = dacRdWrPtr->nextRdWr;
        }
        dacRdWrPtr->nextRdWr = NULL;
        if(!sst1InitParseDacRdWr(c, dacRdWrCmd, dacRdWrPtr))
            return ini_scratch_end(c, stringCpy, (0));
        cntr++;
    }
    return ini_scratch_end(c, stringCpy, (1));
}

static int sst1InitParseSetVideoString(struct cg_ini *c, char *string, sst1InitDacStruct *dacBase)
{
    int cntr = 0;
    int i;
    sst1InitDacRdWrStruct *dacRdWrPtr;
    sst1InitDacSetVideoStruct *dacSetVideoPtr;
    char *dacRdWrCmd;
    char *stringCpy = ini_scratch(c, string);
    if (!stringCpy) return 0;

    while(1) {
        strcpy(stringCpy, string);
        if((dacRdWrCmd = ini_token(c, stringCpy, ";")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(cntr == 0) {
            if(!dacBase->setVideo) {
                if(!(dacBase->setVideo =
                  ini_alloc(c, sizeof(sst1InitDacSetVideoStruct))))
                    return ini_scratch_end(c, stringCpy, (0));
                dacSetVideoPtr = dacBase->setVideo;
            } else {
                dacSetVideoPtr = dacBase->setVideo;
                while(1) {
                    if(!dacSetVideoPtr->nextSetVideo)
                        break;
                    dacSetVideoPtr = dacSetVideoPtr->nextSetVideo;
                }
                if(!(dacSetVideoPtr->nextSetVideo =
                   ini_alloc(c, sizeof(sst1InitDacSetVideoStruct))))
                    return ini_scratch_end(c, stringCpy, (0));
                dacSetVideoPtr = dacSetVideoPtr->nextSetVideo;
            }
            dacSetVideoPtr->nextSetVideo = NULL;
            /* Width */
            if (ini_scan(dacRdWrCmd, "%i", &dacSetVideoPtr->width) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            /* Height */
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                return ini_scratch_end(c, stringCpy, (0));
            if (ini_scan(dacRdWrCmd, "%i", &dacSetVideoPtr->height) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            /* Refresh */
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                return ini_scratch_end(c, stringCpy, (0));
            if (ini_scan(dacRdWrCmd, "%i", &dacSetVideoPtr->refresh) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            /* video16BPP */
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                return ini_scratch_end(c, stringCpy, (0));
            if (ini_scan(dacRdWrCmd, "%i", &dacSetVideoPtr->video16BPP) != 1)
                return ini_scratch_end(c, stringCpy, (0));
            /* First DacRdWr */
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                return ini_scratch_end(c, stringCpy, (0));
            if(!(dacSetVideoPtr->setVideoRdWr =
               ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr = dacSetVideoPtr->setVideoRdWr;
        } else {
            for(i=0; i<(cntr+3); i++) {
                if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                    return ini_scratch_end(c, stringCpy, (0));
            }
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL) {
                break;
            }
            if(!(dacRdWrPtr->nextRdWr = ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr = dacRdWrPtr->nextRdWr;
        }
        dacRdWrPtr->nextRdWr = NULL;
        if(!sst1InitParseDacRdWr(c, dacRdWrCmd, dacRdWrPtr))
            return ini_scratch_end(c, stringCpy, (0));
        cntr++;
    }
    return ini_scratch_end(c, stringCpy, (1));
}

static int sst1InitParseSetMemClkString(struct cg_ini *c, char *string,
  sst1InitDacStruct *dacBase)
{
    int cntr = 0;
    int i;
    sst1InitDacRdWrStruct *dacRdWrPtr;
    sst1InitDacSetMemClkStruct *dacSetMemClkPtr;
    char *dacRdWrCmd;
    char *stringCpy = ini_scratch(c, string);
    if (!stringCpy) return 0;

    while(1) {
        strcpy(stringCpy, string);
        if((dacRdWrCmd = ini_token(c, stringCpy, ";")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(cntr == 0) {
            if(!dacBase->setMemClk) {
                if(!(dacBase->setMemClk =
                  ini_alloc(c, sizeof(sst1InitDacSetMemClkStruct))))
                    return ini_scratch_end(c, stringCpy, (0));
                dacSetMemClkPtr = dacBase->setMemClk;
            } else {
                dacSetMemClkPtr = dacBase->setMemClk;
                while(1) {
                    if(!dacSetMemClkPtr->nextSetMemClk)
                        break;
                    dacSetMemClkPtr = dacSetMemClkPtr->nextSetMemClk;
                }
                if(!(dacSetMemClkPtr->nextSetMemClk =
                   ini_alloc(c, sizeof(sst1InitDacSetMemClkStruct))))
                    return ini_scratch_end(c, stringCpy, (0));
                dacSetMemClkPtr = dacSetMemClkPtr->nextSetMemClk;
            }
            dacSetMemClkPtr->nextSetMemClk = NULL;
            /* Frequency */
            if (ini_scan(dacRdWrCmd, "%i", &dacSetMemClkPtr->frequency) != 1)
              return ini_scratch_end(c, stringCpy, (0));

            /* First DacRdWr */
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                return ini_scratch_end(c, stringCpy, (0));
            if(!(dacSetMemClkPtr->setMemClkRdWr =
               ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr = dacSetMemClkPtr->setMemClkRdWr;
        } else {
            for(i=0; i<(cntr); i++) {
                if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                    return ini_scratch_end(c, stringCpy, (0));
            }
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL) {
                break;
            }
            if(!(dacRdWrPtr->nextRdWr = ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr = dacRdWrPtr->nextRdWr;
        }
        dacRdWrPtr->nextRdWr = NULL;
        if(!sst1InitParseDacRdWr(c, dacRdWrCmd, dacRdWrPtr))
            return ini_scratch_end(c, stringCpy, (0));
        cntr++;
    }
    return ini_scratch_end(c, stringCpy, (1));
}

static int sst1InitParseSetVideoModeString(struct cg_ini *c, char *string,
  sst1InitDacStruct *dacBase)
{
    int cntr = 0;
    int i;
    sst1InitDacRdWrStruct *dacRdWrPtr;
    sst1InitDacSetVideoModeStruct *dacSetVideoModePtr;
    char *dacRdWrCmd;
    char *stringCpy = ini_scratch(c, string);
    if (!stringCpy) return 0;

    while(1) {
        strcpy(stringCpy, string);
        if((dacRdWrCmd = ini_token(c, stringCpy, ";")) == NULL)
            return ini_scratch_end(c, stringCpy, (0));
        if(cntr == 0) {
            if(!dacBase->setVideoMode) {
                if(!(dacBase->setVideoMode =
                  ini_alloc(c, sizeof(sst1InitDacSetVideoModeStruct))))
                    return ini_scratch_end(c, stringCpy, (0));
                dacSetVideoModePtr = dacBase->setVideoMode;
            } else {
                dacSetVideoModePtr = dacBase->setVideoMode;
                while(1) {
                    if(!dacSetVideoModePtr->nextSetVideoMode)
                        break;
                    dacSetVideoModePtr = dacSetVideoModePtr->nextSetVideoMode;
                }
                if(!(dacSetVideoModePtr->nextSetVideoMode =
                   ini_alloc(c, sizeof(sst1InitDacSetVideoModeStruct))))
                    return ini_scratch_end(c, stringCpy, (0));
                dacSetVideoModePtr = dacSetVideoModePtr->nextSetVideoMode;
            }
            dacSetVideoModePtr->nextSetVideoMode = NULL;
            /* video16BPP */
            if (ini_scan(dacRdWrCmd, "%i", &dacSetVideoModePtr->video16BPP) != 1)
              return ini_scratch_end(c, stringCpy, (0));

            /* First DacRdWr */
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                return ini_scratch_end(c, stringCpy, (0));
            if(!(dacSetVideoModePtr->setVideoModeRdWr =
               ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr = dacSetVideoModePtr->setVideoModeRdWr;
        } else {
            for(i=0; i<(cntr); i++) {
                if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL)
                    return ini_scratch_end(c, stringCpy, (0));
            }
            if((dacRdWrCmd = ini_token(c, NULL, ";")) == NULL) {
                break;
            }
            if(!(dacRdWrPtr->nextRdWr = ini_alloc(c, sizeof(sst1InitDacRdWrStruct))))
                return ini_scratch_end(c, stringCpy, (0));
            dacRdWrPtr = dacRdWrPtr->nextRdWr;
        }
        dacRdWrPtr->nextRdWr = NULL;
        if(!sst1InitParseDacRdWr(c, dacRdWrCmd, dacRdWrPtr))
            return ini_scratch_end(c, stringCpy, (0));
        cntr++;
    }
    return ini_scratch_end(c, stringCpy, (1));
}

static int sst1InitParseFieldDac(struct cg_ini *c, char *string)
{
    char *dacFieldReference, *dacFieldValue;


    if((dacFieldReference = ini_token(c, string, "=")) == NULL)
        return(0);
    if(!strcmp(dacFieldReference, "MANUFACTURER")) {
        /* Add new dac device */
        if(c->dacStructBase == NULL) {
            if((c->parse_dac = ini_alloc(c, sizeof(sst1InitDacStruct))) == NULL)
                return(0);
            c->dacStructBase = c->parse_dac;
        } else {
            c->parse_dac = c->dacStructBase;
            while(1) {
                if(c->parse_dac->nextDac == NULL)
                    break;
                else
                   c->parse_dac = c->parse_dac->nextDac;
            }
            if((c->parse_dac->nextDac = ini_alloc(c, sizeof(sst1InitDacStruct))) == NULL)
                return(0);
            c->parse_dac = c->parse_dac->nextDac;
        }
        c->parse_dac->nextDac = NULL;
        c->parse_dac->dacManufacturer[0] = 0;
        c->parse_dac->dacDevice[0] = 0;
        c->parse_dac->detect = NULL;
        c->parse_dac->setVideo = NULL;
        c->parse_dac->setMemClk = NULL;
        c->parse_dac->setVideoMode = NULL;
        if((dacFieldValue = ini_token(c, (char *) NULL, "=")) == NULL)
            return(0);
        if (strlen(dacFieldValue) >= sizeof(c->parse_dac->dacManufacturer)) return 0;
        strcpy(c->parse_dac->dacManufacturer, dacFieldValue);
    } else if (!c->parse_dac) return 0;
    else if(!strcmp(dacFieldReference, "DEVICE")) {
        if((dacFieldValue = ini_token(c, NULL, "=")) == NULL)
            return(0);
        if (strlen(dacFieldValue) >= sizeof(c->parse_dac->dacDevice)) return 0;
        strcpy(c->parse_dac->dacDevice, dacFieldValue);
    } else if(!strcmp(dacFieldReference, "DETECT")) {
        if((dacFieldValue = ini_token(c, NULL, "=")) == NULL)
            return(0);
        sst1InitToLower(c, dacFieldValue);
        if(!sst1InitParseDacRdWrString(c, dacFieldValue, c->parse_dac))
            return(0);
    } else if(!strcmp(dacFieldReference, "SETVIDEO")) {
        if((dacFieldValue = ini_token(c, NULL, "=")) == NULL)
            return(0);
        sst1InitToLower(c, dacFieldValue);
        if(!sst1InitParseSetVideoString(c, dacFieldValue, c->parse_dac))
            return(0);
    } else if(!strcmp(dacFieldReference, "SETMEMCLK")) {
        if((dacFieldValue = ini_token(c, NULL, "=")) == NULL)
            return(0);
        sst1InitToLower(c, dacFieldValue);
        if(!sst1InitParseSetMemClkString(c, dacFieldValue, c->parse_dac))
            return(0);
    } else if(!strcmp(dacFieldReference, "SETVIDEOMODE")) {
        if((dacFieldValue = ini_token(c, NULL, "=")) == NULL)
            return(0);
        sst1InitToLower(c, dacFieldValue);
        if(!sst1InitParseSetVideoModeString(c, dacFieldValue, c->parse_dac))
            return(0);
    } else
        return(0);

    return(1);
}

static FxBool sst1InitExecuteDacRdWr(struct cg_ini *c, void *sstbase, sst1InitDacRdWrStruct
  *dacRdWrBase)
{
    (void)sstbase;
    sst1InitDacRdWrStruct *dacRdWrPtr = dacRdWrBase;
    FxU32 data;
    FxBool retVal = FXTRUE;
    int helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;

    FxU32 saved_stack[DACRDWR_MAX_PUSH];
    int saved_ptr = c->stack_ptr;
    memcpy(saved_stack, c->stack, sizeof(saved_stack));
    while(dacRdWrPtr && !c->error) {
        if(dacRdWrPtr->type == DACRDWR_TYPE_WR) {
            ini_dac_write(c, dacRdWrPtr->addr, dacRdWrPtr->data);
        } else if(dacRdWrPtr->type == DACRDWR_TYPE_RDMODWR) {
            data = ini_dac_read(c, dacRdWrPtr->addr);
            if(helper)
                INIT_PRINTF(("dacRdWr(Read=0x%x)\n", data));
            data &= dacRdWrPtr->mask;
            ini_dac_write(c, dacRdWrPtr->addr, (data | dacRdWrPtr->data));
        } else if(dacRdWrPtr->type == DACRDWR_TYPE_WRMOD_POP) {
            if(c->stack_ptr <= 0) {
                retVal = FXFALSE;
                break;
            }
            data = c->stack[--c->stack_ptr];
            if(helper)
                INIT_PRINTF(("dacWrModPop(Stack=0x%x,Mask=0x%x)\n", data,
                    dacRdWrPtr->mask));
            data &= dacRdWrPtr->mask;
            ini_dac_write(c, dacRdWrPtr->addr, (data | dacRdWrPtr->data));
        } else if(dacRdWrPtr->type == DACRDWR_TYPE_RDNOCHECK) {
            ini_dac_read(c, dacRdWrPtr->addr);
        } else if(dacRdWrPtr->type == DACRDWR_TYPE_RDPUSH) {
            if (c->stack_ptr >= DACRDWR_MAX_PUSH) { retVal = FXFALSE; break; }
            data = ini_dac_read(c, dacRdWrPtr->addr);
            c->stack[c->stack_ptr++] = data;
            if(c->stack_ptr > DACRDWR_MAX_PUSH) {
                retVal = FXFALSE;
                break;
            }
        } else if(dacRdWrPtr->type == DACRDWR_TYPE_RDCHECK) {
            if(ini_dac_read(c, dacRdWrPtr->addr) != dacRdWrPtr->data) {
                retVal = FXFALSE;
                break;
            }
        } else {
            retVal = FXFALSE;
            break;
        }
        dacRdWrPtr = dacRdWrPtr->nextRdWr;
    }
    if (!retVal || c->error) {
        memcpy(c->stack, saved_stack, sizeof(saved_stack));
        c->stack_ptr = saved_ptr;
    }
    return(retVal && !c->error);
}

static FxBool sst1InitDacDetectINI(struct cg_ini *c, void *sstbase)
{
    (void)sstbase;
    sst1InitDacStruct *dacPtr;
    FxU32 j;
    FxBool retVal = FXFALSE;

    c->iniDac = NULL;
    dacPtr = c->dacStructBase;
    while(dacPtr && !c->error) {
        if(dacPtr->detect) {
            /* Loop multiple times, as some DACs go into never-never land... */
            for(j=0; j<100 && !c->error; j++) {
                if((retVal = sst1InitExecuteDacRdWr(c, sstbase, dacPtr->detect))
                  == FXTRUE) {
                    c->iniDac = dacPtr;
                    break;
                }
            }
            if(retVal == FXTRUE)
                break;
        }
        dacPtr = dacPtr->nextDac;
    }
    return(retVal);
}
