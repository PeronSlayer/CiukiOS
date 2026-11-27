/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine 10.0 dlls/ntdll/rtlstr.c IP conversion helpers.
 * Copyright (C) 1996-1998 Marcus Meissner
 * Copyright (C) 2000 Alexandre Julliard; 2003 Thomas Mertes
 * CiukiOS glue: private types, freestanding numeric/format functions and
 * core memory primitives. Check the zero-run bound before dereferencing it.
 * No IPv6 socket or network-stack capability is implied by text conversion.
 */
#include <w32/ntdll.h>
#include <stdarg.h>
typedef int BOOL;
typedef uint16_t USHORT;
typedef struct { union { uint8_t Byte[16]; uint16_t Word[8]; } u; } IN6_ADDR;
#define TRUE 1
#define FALSE 0
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define s6_words u.Word
#define min(a,b) ((a)<(b)?(a):(b))
#define ip_swap16(x) ((uint16_t)(((uint16_t)(x)<<8)|((uint16_t)(x)>>8)))
#define memmove(d,s,n) w32_copy(d,s,n)
#define memset(d,c,n) w32_fill(d,c,n)
#define strcpy(d,s) w32_copy(d,s,w32_strlen(s)+1)
#define wcstoul ip_wcstoul
static ULONG ip_wcstoul(const WCHAR *p,WCHAR **end,int base)
{
    ULONG n=0;
    if (base==16 && p[0]=='0' && (p[1]=='x' || p[1]=='X') &&
        ((p[2]>='0' && p[2]<='9') || (p[2]>='a' && p[2]<='f') || (p[2]>='A' && p[2]<='F'))) p+=2;
    for (;;) {
        unsigned digit=*p>='0' && *p<='9' ? *p-'0' : *p>='a' && *p<='f' ? *p-'a'+10 : *p>='A' && *p<='F' ? *p-'A'+10 : 16;
        if (digit>=(unsigned)base) break;
        if (n>(UINT32_MAX-digit)/(unsigned)base) n=UINT32_MAX;
        else n=n*(unsigned)base+digit;
        p++;
    }
    *end=(WCHAR *)p; return n;
}
static int ip_sprintf(char *p,const char *format,...)
{
    va_list ap; int n;
    va_start(ap,format); n=_vsnprintf(p,64,format,ap); va_end(ap); return n;
}
static const signed char hex_table[] =
{
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, /* 0x00-0x0F */
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, /* 0x10-0x1F */
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, /* 0x20-0x2F */
     0,  1,  2,  3,  4,  5,  6,  7,  8,  9, -1, -1, -1, -1, -1, -1, /* 0x30-0x3F */
    -1, 10, 11, 12, 13, 14, 15, -1, -1, -1, -1, -1, -1, -1, -1, -1, /* 0x40-0x4F */
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, /* 0x50-0x5F */
    -1, 10, 11, 12, 13, 14, 15                                      /* 0x60-0x66 */
};

static BOOL parse_ipv4_component(const WCHAR **str, BOOL strict, ULONG *value)
{
    int base = 10, d;
    WCHAR c;
    ULONG cur_value, prev_value = 0;
    BOOL success = FALSE;

    if (**str == '.')
    {
        *str += 1;
        return FALSE;
    }

    if ((*str)[0] == '0')
    {
        if ((*str)[1] == 'x' || (*str)[1] == 'X')
        {
            *str += 2;
            if (strict) return FALSE;
            base = 16;
        }
        else if ((*str)[1] >= '0' && (*str)[1] <= '9')
        {
            *str += 1;
            if (strict) return FALSE;
            base = 8;
        }
    }

    for (cur_value = 0; **str; *str += 1)
    {
        c = **str;
        if (c >= ARRAY_SIZE(hex_table)) break;
        d = hex_table[c];
        if (d == -1 || d >= base) break;
        cur_value = cur_value * base + d;
        success = TRUE;
        if (cur_value < prev_value) return FALSE; /* overflow */
        prev_value = cur_value;
    }

    if (success) *value = cur_value;
    return success;
}
static BOOL parse_ipv6_component(const WCHAR **str, int base, ULONG *value)
{
    WCHAR *terminator;
    if (**str >= ARRAY_SIZE(hex_table) || hex_table[**str] == -1) return FALSE;
    *value = min(wcstoul(*str, &terminator, base), 0x7FFFFFFF);
    if (*terminator == '0') terminator++; /* "0x" but nothing valid after */
    else if (terminator == *str) return FALSE;
    *str = terminator;
    return TRUE;
}

static NTSTATUS ipv6_string_to_address(const WCHAR *str, BOOL ex,
                                       const WCHAR **terminator, IN6_ADDR *address, ULONG *scope, USHORT *port)
{
    BOOL expecting_port = FALSE, has_0x = FALSE, too_big = FALSE;
    int n_bytes = 0, n_ipv4_bytes = 0, gap = -1;
    ULONG ip_component, scope_component = 0, port_component = 0;
    const WCHAR *prev_str;

    if (str[0] == '[')
    {
        if (!ex) goto error;
        expecting_port = TRUE;
        str++;
    }

    if (str[0] == ':')
    {
        if (str[1] != ':') goto error;
        str++;
        address->u.Word[0] = 0;
    }

    for (;;)
    {
        if (!n_ipv4_bytes && *str == ':')
        {
            /* double colon */
            if (gap != -1) goto error;
            str++;
            prev_str = str;
            gap = n_bytes;
            if (n_bytes == 14 || !parse_ipv6_component(&str, 16, &ip_component)) break;
            str = prev_str;
        }
        else
        {
            prev_str = str;
        }

        if (!n_ipv4_bytes && n_bytes <= (gap != -1 ? 10 : 12))
        {
            if (parse_ipv6_component(&str, 10, &ip_component) && *str == '.')
                n_ipv4_bytes = 1;
            str = prev_str;
        }

        if (n_ipv4_bytes)
        {
            /* IPv4 component */
            if (!parse_ipv6_component(&str, 10, &ip_component)) goto error;
            if (str - prev_str > 3 || ip_component > 255)
            {
                too_big = TRUE;
            }
            else
            {
                if (*str != '.' && (n_ipv4_bytes < 4 || (n_bytes < 15 && gap == -1))) goto error;
                address->u.Byte[n_bytes] = ip_component;
                n_bytes++;
            }
            if (n_ipv4_bytes == 4 || *str != '.') break;
            n_ipv4_bytes++;
        }
        else
        {
            /* IPv6 component */
            if (!parse_ipv6_component(&str, 16, &ip_component)) goto error;
            if (prev_str[0] == '0' && (prev_str[1] == 'x' || prev_str[1] == 'X'))
            {
                /* Windows "feature": the last IPv6 component can start with "0x" and be longer than 4 digits */
                if (terminator) *terminator = prev_str + 1; /* Windows says that the "x" is the terminator */
                if (n_bytes < 14 && gap == -1) return STATUS_INVALID_PARAMETER;
                address->u.Word[n_bytes/2] = ip_swap16(ip_component);
                n_bytes += 2;
                has_0x = TRUE;
                goto fill_gap;
            }
            if (*str != ':' && n_bytes < 14 && gap == -1) goto error;
            if (str - prev_str > 4)
                too_big = TRUE;
            else
                address->u.Word[n_bytes/2] = ip_swap16(ip_component);
            n_bytes += 2;
            if (*str != ':' || (gap != -1 && str[1] == ':')) break;
        }
        if (n_bytes == (gap != -1 ? 14 : 16)) break;
        if (too_big) return STATUS_INVALID_PARAMETER;
        str++;
    }

    if (terminator) *terminator = str;
    if (too_big) return STATUS_INVALID_PARAMETER;

fill_gap:
    if (gap == -1)
    {
        if (n_bytes < 16) goto error;
    }
    else
    {
        memmove(address->u.Byte + 16 - (n_bytes - gap), address->u.Byte + gap, n_bytes - gap);
        memset(address->u.Byte + gap, 0, 16 - n_bytes);
    }

    if (ex)
    {
        if (has_0x) goto error;

        if (*str == '%')
        {
            str++;
            if (!parse_ipv4_component(&str, TRUE, &scope_component)) goto error;
        }

        if (expecting_port)
        {
            if (*str != ']') goto error;
            str++;
            if (*str == ':')
            {
                str++;
                if (!parse_ipv4_component(&str, FALSE, &port_component)) goto error;
                if (!port_component || port_component > 0xFFFF || *str) goto error;
                port_component = ip_swap16(port_component);
            }
        }
    }

    if (!terminator && *str) return STATUS_INVALID_PARAMETER;

    if (scope) *scope = scope_component;
    if (port) *port = port_component;

    return STATUS_SUCCESS;

error:
    if (terminator) *terminator = str;
    return STATUS_INVALID_PARAMETER;
}

static BOOL is_ipv4_in_ipv6(const IN6_ADDR *address)
{
    if (address->s6_words[5] == ip_swap16(0x5efe) && (address->s6_words[4] & ~ip_swap16(0x200)) == 0)
        return TRUE;
    if (address->u.Word[0] || address->u.Word[1] || address->u.Word[2] || address->u.Word[3])
        return FALSE;
    if (address->s6_words[4] != 0 && address->s6_words[4] != 0xffff)
        return FALSE;
    if (address->s6_words[4] == 0 && address->s6_words[5] != 0 && address->s6_words[5] != 0xffff)
        return FALSE;
    if (address->s6_words[4] == 0xffff && address->s6_words[5] != 0)
        return FALSE;
    if (address->s6_words[6] == 0)
        return FALSE;
    return TRUE;
}

/***********************************************************************
 * RtlIpv6AddressToStringExA [NTDLL.@]
 */
static NTSTATUS format_ipv6(const IN6_ADDR *address, ULONG scope, USHORT port,
                                          char *str, ULONG *size)
{
    char buffer[64], *p = buffer;
    int i, len, gap = -1, gap_len = 1, ipv6_end = 8;
    ULONG needed;
    NTSTATUS ret;


    if (!address || !str || !size)
        return STATUS_INVALID_PARAMETER;

    if (is_ipv4_in_ipv6(address))
        ipv6_end = 6;

    for (i = 0; i < ipv6_end; i++)
    {
        len = 0;
        while (i < ipv6_end && !address->s6_words[i])
        {
            i++;
            len++;
        }
        if (len > gap_len)
        {
            gap = i - len;
            gap_len = len;
        }
    }

    if (port) p += ip_sprintf(p, "[");

    i = 0;
    while (i < ipv6_end)
    {
        if (i == gap)
        {
            p += ip_sprintf(p, ":");
            i += gap_len;
            if (i == ipv6_end) p += ip_sprintf(p, ":");
            continue;
        }
        if (i > 0) p += ip_sprintf(p, ":");
        p += ip_sprintf(p, "%x", ip_swap16(address->s6_words[i]));
        i++;
    }

    if (ipv6_end == 6)
    {
        if (p[-1] != ':') p += ip_sprintf(p, ":");
        p += ip_sprintf(p, "%u.%u.%u.%u", address->u.Byte[12], address->u.Byte[13], address->u.Byte[14], address->u.Byte[15]);
    }

    if (scope) p += ip_sprintf(p, "%%%lu", scope);

    if (port) p += ip_sprintf(p, "]:%u", ip_swap16(port));

    needed = p - buffer + 1;

    if (*size >= needed)
    {
        strcpy(str, buffer);
        ret = STATUS_SUCCESS;
    }
    else
    {
        ret = STATUS_INVALID_PARAMETER;
    }

    *size = needed;
    return ret;
}


NTSTATUS W32API RtlIpv6StringToAddressW(const WCHAR *str,const WCHAR **terminator,void *address)
{
    if (!str || !address) return STATUS_INVALID_PARAMETER;
    return ipv6_string_to_address(str,FALSE,terminator,address,NULL,NULL);
}
NTSTATUS W32API RtlIpv6AddressToStringExW(const void *address,ULONG scope,USHORT port,WCHAR *str,ULONG *size)
{
    char ascii[64]; NTSTATUS status; ULONG i;
    if (!str || !size) return STATUS_INVALID_PARAMETER;
    status=format_ipv6(address,scope,port,ascii,size);
    if (!status) for (i=0;i<*size;i++) str[i]=(unsigned char)ascii[i];
    return status;
}
