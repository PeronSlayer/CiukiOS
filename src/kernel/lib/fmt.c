/* Minimal bounded formatter: %s %c %d %i %u %x %X %p %%, the l/ll length
 * modifiers, the '-', '0' and '#' flags ('#' only changes %x/%X: a nonzero
 * value gets 0x/0X, C11 7.21.6.1p6), a field width and a precision, each a
 * decimal number or '*' taken from the arguments (C11 7.21.6.1). A string's
 * precision is the most bytes it reads, so "%.15s" prints a fixed-size name
 * that need not be terminated; an integer's is its minimum digit count.
 * An unknown conversion prints itself and consumes no argument.
 * Always NUL-terminates. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>

struct out {
    char *buf;
    size_t size, len;
};

static void put(struct out *o, char c)
{
    if (o->len + 1 < o->size)
        o->buf[o->len] = c;
    o->len++;
}

static void pad(struct out *o, char c, int n)
{
    while (n-- > 0)
        put(o, c);
}

/* Width pads with spaces (left or right) or, for the '0' flag without a
 * precision, with zeros after the sign or the 0x prefix; precision is the
 * minimum digits. alt: the '#' flag of %x/%X, a 0x/0X prefix on nonzero. */
static void put_num(struct out *o, uint64_t v, unsigned base, int width, int precision, char fill,
                    bool left, bool upper, bool neg, bool alt)
{
    char tmp[24];
    int n = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    bool prefix = alt && base == 16 && v;
    if (v || precision != 0)
        do {
            tmp[n++] = digits[v % base];
            v /= base;
        } while (v && n < (int)sizeof(tmp));
    int zeros = precision > n ? precision - n : 0;
    int body = n + zeros + (neg ? 1 : 0) + (prefix ? 2 : 0);
    if (!left && fill == ' ')
        pad(o, ' ', width - body);
    if (neg)
        put(o, '-');
    if (prefix) {
        put(o, '0');
        put(o, upper ? 'X' : 'x');
    }
    if (!left && fill == '0')
        pad(o, '0', width - body);
    pad(o, '0', zeros);
    while (n)
        put(o, tmp[--n]);
    if (left)
        pad(o, ' ', width - body);
}

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            put(&o, *fmt);
            continue;
        }
        const char *start = fmt++;
        char fill = ' ';
        bool left = false, alt = false;
        int width = 0, precision = -1, lng = 0;
        for (;; fmt++) {
            if (*fmt == '0') fill = '0';
            else if (*fmt == '-') left = true;
            else if (*fmt == '#') alt = true;
            else break;
        }
        if (*fmt == '*') {
            width = va_arg(ap, int);
            if (width < 0) { left = true; width = width == INT32_MIN ? INT32_MAX : -width; }
            fmt++;
        } else
            while (*fmt >= '0' && *fmt <= '9')
                width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            if (*fmt == '*') {
                precision = va_arg(ap, int); /* negative: as if omitted */
                fmt++;
            } else
                while (*fmt >= '0' && *fmt <= '9')
                    precision = precision * 10 + (*fmt++ - '0');
        }
        if (left)
            fill = ' ';
        /* Bounded work for any argument: no record is 64 KiB wide. */
        if (width > 65535)
            width = 65535;
        if (precision > 65535)
            precision = 65535;
        while (*fmt == 'l') {
            lng++;
            fmt++;
        }
        switch (*fmt) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            int l = 0;
            while ((precision < 0 || l < precision) && s[l])
                l++;
            if (!left)
                pad(&o, ' ', width - l);
            for (int i = 0; i < l; i++)
                put(&o, s[i]);
            if (left)
                pad(&o, ' ', width - l);
            break;
        }
        case 'c':
            if (!left)
                pad(&o, ' ', width - 1);
            put(&o, (char)va_arg(ap, int));
            if (left)
                pad(&o, ' ', width - 1);
            break;
        case 'd':
        case 'i': {
            int64_t v = lng >= 2 ? va_arg(ap, int64_t) : va_arg(ap, int);
            put_num(&o, v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v, 10, width, precision,
                    precision >= 0 ? ' ' : fill, left, false, v < 0, false);
            break;
        }
        case 'u': {
            uint64_t v = lng >= 2 ? va_arg(ap, uint64_t) : va_arg(ap, unsigned);
            put_num(&o, v, 10, width, precision, precision >= 0 ? ' ' : fill, left, false, false, false);
            break;
        }
        case 'x':
        case 'X': {
            uint64_t v = lng >= 2 ? va_arg(ap, uint64_t) : va_arg(ap, unsigned);
            put_num(&o, v, 16, width, precision, precision >= 0 ? ' ' : fill, left, *fmt == 'X', false, alt);
            break;
        }
        case 'p':
            put_num(&o, (uintptr_t)va_arg(ap, void *), 16, 8, -1, '0', false, false, false, false);
            break;
        case '%':
            put(&o, '%');
            break;
        default:
            /* Unknown: the whole specification verbatim, no argument used. */
            while (start < fmt)
                put(&o, *start++);
            if (*fmt)
                put(&o, *fmt);
            else
                fmt--;
            break;
        }
    }
    if (size)
        o.buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}

int ksnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
