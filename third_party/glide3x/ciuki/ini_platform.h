/* SPDX-License-Identifier: MIT. Private platform services, included after
 * the original INI record declarations by the generated view. */
#ifndef CIUKI_GLIDE_INI_PLATFORM_H
#define CIUKI_GLIDE_INI_PLATFORM_H
#define FXTRUE 1
#define FXFALSE 0
#define GETENV(name) NULL
#define INIT_PRINTF(args) ((void)0)
union ini_allocation {
    max_align_t alignment;
    struct { union ini_allocation *next; size_t bytes; } entry;
};
struct cg_ini {
    struct cg_ini_memory memory;
    union ini_allocation *allocations;
    size_t used;
    int error, sst1, column, validChars, line_bytes, stack_ptr;
    char *token;
    char *source;
    size_t source_bytes;
    sst1InitEnvVarStruct *envVarsBase;
    sst1InitDacStruct *dacStructBase, *iniDac, *parse_dac;
    uint32_t stack[DACRDWR_MAX_PUSH];
    struct cg_ini_dac dac;
    struct cg_ini_hardware hardware;
    unsigned detected_type;
    uint32_t indexed_fbiInit1_save, indexed_fbiInit2_save, indexed_cfgInitEnable;
    uint64_t status_since, status_last;
    int status_run;
    unsigned status_count;
};
struct ini_file { const unsigned char *text; size_t bytes, at; };

static void *ini_alloc(struct cg_ini *c, size_t bytes)
{
    if (c->error) return NULL;
    if (bytes > CG_INI_MAX_MEMORY - sizeof(union ini_allocation) ||
        c->used > CG_INI_MAX_MEMORY - bytes - sizeof(union ini_allocation)) {
        c->error = -12; return NULL;
    }
    union ini_allocation *p = c->memory.alloc(c->memory.ctx, sizeof(*p) + bytes);
    if (!p) { c->error = -12; return NULL; }
    p->entry.next = c->allocations; p->entry.bytes = bytes;
    c->allocations = p; c->used += sizeof(*p) + bytes;
    memset(p + 1, 0, bytes);
    return p + 1;
}
static void ini_free(struct cg_ini *c, void *ptr)
{
    union ini_allocation **link = &c->allocations;
    while (*link && (void *)(*link + 1) != ptr) link = &(*link)->entry.next;
    if (!*link) return;
    union ini_allocation *p = *link;
    *link = p->entry.next; c->used -= sizeof(*p) + p->entry.bytes;
    c->memory.free(c->memory.ctx, p);
}
static char *ini_scratch(struct cg_ini *c, const char *text)
{
    return ini_alloc(c, strlen(text) + 1);
}
static int ini_scratch_end(struct cg_ini *c, void *ptr, int result)
{
    ini_free(c, ptr);
    return result;
}
static int ini_fgetc(struct cg_ini *c, struct ini_file *f)
{
    (void)c;
    if (f->at == f->bytes) return -1;
    unsigned ch = f->text[f->at++];
    if (ch == 0x1a) { f->at = f->bytes; return -1; } /* DOS text-mode EOF */
    return (int)ch;
}
/* strtok's exact delimiter/empty-token behavior, with an instance cursor. */
static char *ini_token(struct cg_ini *c, char *text, const char *delimiters)
{
    char *p = text ? text : c->token;
    if (!p) return NULL;
    while (*p && strchr(delimiters, *p)) p++;
    if (!*p) { c->token = NULL; return NULL; }
    char *start = p;
    while (*p && !strchr(delimiters, *p)) p++;
    c->token = *p ? p + 1 : NULL;
    if (*p) *p = 0;
    return start;
}
/* scanf %i/%u with checked range/full token consumption. Original numeric
 * records are 32-bit int/FxU32; memcpy avoids aliasing unsigned fields. */
static int ini_scan(const char *text, const char *format, void *out)
{
    if (!text || !format || !out) return 0;
    int decimal_unsigned = !strcmp(format, "%u");
    if (!decimal_unsigned && strcmp(format, "%i")) return 0;
    int negative = *text == '-';
    if (*text == '-' || *text == '+') text++;
    unsigned base = 10;
    if (!decimal_unsigned && *text == '0') {
        base = 8;
        if (text[1] == 'x' || text[1] == 'X') { base = 16; text += 2; }
    }
    const char *start = text;
    uint32_t value = 0;
    while (*text) {
        unsigned digit = *text >= '0' && *text <= '9' ? (unsigned)(*text - '0') :
            *text >= 'a' && *text <= 'f' ? (unsigned)(*text - 'a') + 10u : 16u;
        if (digit >= base || value > (UINT32_MAX - digit) / base) return 0;
        value = value * base + digit; text++;
    }
    if (text == start || (!decimal_unsigned && negative && value > 0x80000000u)) return 0;
    if (negative) value = 0u - value;
    memcpy(out, &value, sizeof(value));
    return 1;
}
static uint32_t ini_dac_read(struct cg_ini *c, unsigned address)
{
    uint32_t value = 0;
    if (!c->error) c->error = c->dac.read(c->dac.ctx, address, &value);
    return value;
}
static void ini_dac_write(struct cg_ini *c, unsigned address, uint32_t value)
{
    if (!c->error) c->error = c->dac.write(c->dac.ctx, address, value);
}
#endif
