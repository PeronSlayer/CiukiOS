/* Per-call reentrancy/heap transport for the unmodified Newlib algorithms.
 * No FPU, global conversion cache or chip policy. MIT. */
#include "numeric_config.h"
#include "xddx.h"
#include <limits.h>
struct numeric_allocation { struct numeric_allocation *next; };
static struct _reent *running_numeric;
void xddx_numeric_fail(void) { __builtin_longjmp(running_numeric->jump, 1); }
void *xddx_numeric_calloc(struct _reent *r, size_t n, size_t size)
{
    if (size && n > ((size_t)-1 - sizeof(struct numeric_allocation)) / size)
        xddx_numeric_fail();
    struct numeric_allocation *a = xddx_calloc(1, sizeof(*a) + n * size);
    if (!a) xddx_numeric_fail();
    a->next = r->allocations; r->allocations = a;
    return a + 1;
}
static void finish(struct _reent *r, struct _reent *outer)
{
    while (r->allocations) { struct numeric_allocation *a = r->allocations;
        r->allocations = a->next; xfree(a); }
    xfree(r); running_numeric = outer;
}
extern double xddx_num_strtod_r(struct _reent *, const char *, char **);
extern char *xddx_num_dtoa_r(struct _reent *, double, int, int, int *, int *, char **);
double xddx_strtod(const char *text, char **end)
{
    if (end) *end = (char *)text;
    if (!text) { *xddx_errno_location() = 22; return 0; }
    struct _reent *r = xddx_calloc(1, sizeof(*r)), *outer = running_numeric;
    if (!r) { *xddx_errno_location() = 12; return 0; }
    running_numeric = r;
    double value = 0;
    if (__builtin_setjmp(r->jump)) *xddx_errno_location() = 12;
    else value = xddx_num_strtod_r(r, text, end);
    finish(r, outer); return value;
}
int xddx_format_fixed(char *out, size_t size, double value, unsigned precision)
{
    if (size && out) *out = 0;
    if ((size && !out) || precision > INT_MAX - 400u) return -22;
    struct _reent *r = xddx_calloc(1, sizeof(*r)), *outer = running_numeric;
    if (!r) return -12;
    running_numeric = r;
    if (__builtin_setjmp(r->jump)) { finish(r, outer); return -12; }
    int decimal, negative;
    char *end;
    char *digits = xddx_num_dtoa_r(r, value, 3, (int)precision, &decimal, &negative, &end);
    size_t n = 0;
#define PUT(c) do { if (n + 1 < size) out[n] = (char)(c); n++; } while (0)
    if (negative) PUT('-');
    if (decimal == 9999) {
        const char *special = digits[0] == 'I' ? "inf" : "nan";
        while (*special) PUT(*special++);
    } else {
        int length = (int)(end - digits);
        if (decimal <= 0) PUT('0');
        for (int i = 0; i < decimal; i++) PUT(i < length ? digits[i] : '0');
        if (precision) PUT('.');
        for (unsigned i = 0; i < precision; i++) {
            int index = decimal + (int)i;
            PUT(index >= 0 && index < length ? digits[index] : '0');
        }
    }
    if (size) out[n < size ? n : size - 1] = 0;
#undef PUT
    finish(r, outer); return (int)n;
}
