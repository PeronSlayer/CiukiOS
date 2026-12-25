/* Host execution of the freestanding x86 ntdll helpers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/base.h>
#include <assert.h>
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define CLASSIFY(x) int xp_##x(int);
CLASSIFY(isupper) CLASSIFY(islower) CLASSIFY(isdigit) CLASSIFY(isspace)
CLASSIFY(iscntrl) CLASSIFY(isalpha) CLASSIFY(isalnum) CLASSIFY(ispunct)
CLASSIFY(isgraph) CLASSIFY(isprint) CLASSIFY(isxdigit) CLASSIFY(isascii)
CLASSIFY(toascii) CLASSIFY(iscsym) CLASSIFY(iscsymf) CLASSIFY(lower)
CLASSIFY(upper) CLASSIFY(tolower) CLASSIFY(toupper) CLASSIFY(abs)
#undef CLASSIFY
#define STRING(prefix, t) \
    ULONG prefix##len(const t *); \
    t *prefix##cpy(t *, const t *); \
    t *prefix##ncpy(t *, const t *, ULONG); \
    t *prefix##cat(t *, const t *); \
    t *prefix##ncat(t *, const t *, ULONG); \
    int prefix##ncmp(const t *, const t *, ULONG); \
    t *prefix##chr(const t *, int); \
    t *prefix##rchr(const t *, int); \
    ULONG prefix##spn(const t *, const t *); \
    ULONG prefix##cspn(const t *, const t *); \
    t *prefix##pbrk(const t *, const t *); \
    t *prefix##str(const t *, const t *);
STRING(xp_str,char)
STRING(xp_wcs,WCHAR)
#undef STRING
int xp_wcscmp(const WCHAR *, const WCHAR *);
char *xp_strlwr(char *);
char *xp_strupr(char *);
int xp_strnicmp(const char *,const char *,ULONG);
int xp_memcmp(const void *,const void *,ULONG);
int xp_memicmp(const void *,const void *,ULONG);
void *xp_memchr(const void *,int,ULONG);
void *xp_memccpy(void *,const void *,int,ULONG);
LONG xp_atoi(const char *);
LONG xp_wtoi(const WCHAR *);
int64_t xp_atoi64(const char *);
int64_t xp_wtoi64(const WCHAR *);
char *xp_itoa(LONG,char *,unsigned);
char *xp_ultoa(ULONG,char *,unsigned);
char *xp_i64toa(int64_t,char *,unsigned);
char *xp_ui64toa(uint64_t,char *,unsigned);
WCHAR *xp_itow(LONG,WCHAR *,unsigned);
WCHAR *xp_ultow(ULONG,WCHAR *,unsigned);
WCHAR *xp_i64tow(int64_t,WCHAR *,unsigned);
WCHAR *xp_ui64tow(uint64_t,WCHAR *,unsigned);
int64_t RtlConvertLongToLargeInteger(LONG);
uint64_t RtlConvertUlongToLargeInteger(ULONG);
int64_t RtlEnlargedIntegerMultiply(LONG,LONG);
uint64_t RtlEnlargedUnsignedMultiply(ULONG,ULONG);
uint64_t RtlExtendedIntegerMultiply(uint64_t,LONG);
uint64_t RtlLargeIntegerAdd(uint64_t,uint64_t);
uint64_t RtlLargeIntegerSubtract(uint64_t,uint64_t);
uint64_t RtlLargeIntegerNegate(uint64_t);
uint64_t RtlLargeIntegerShiftLeft(uint64_t,ULONG);
uint64_t RtlLargeIntegerShiftRight(uint64_t,ULONG);
int64_t RtlLargeIntegerArithmeticShift(int64_t,ULONG);
uint64_t RtlLargeIntegerDivide(uint64_t,uint64_t,uint64_t *);
ULONG RtlEnlargedUnsignedDivide(uint64_t,ULONG,ULONG *);
int64_t RtlExtendedLargeIntegerDivide(int64_t,LONG,LONG *);
uint64_t RtlExtendedMagicDivide(int64_t,uint64_t,ULONG);

static void characters(void) {
    for (int c = -1; c < 256; c++) {
#define COMPARE(f) assert(!!xp_##f(c) == !!f(c))
        COMPARE(isupper); COMPARE(islower); COMPARE(isdigit); COMPARE(isspace);
        COMPARE(iscntrl); COMPARE(isalpha); COMPARE(isalnum); COMPARE(ispunct);
        COMPARE(isgraph); COMPARE(isprint); COMPARE(isxdigit);
#undef COMPARE
        assert(xp_isascii(c)==((unsigned)c<128) && xp_toascii(c)==(c&127));
        assert(xp_iscsym(c)==(isalnum(c)||c=='_') && xp_iscsymf(c)==(isalpha(c)||c=='_'));
        assert(xp_lower(c)==c+32 && xp_upper(c)==c-32);
        assert(xp_tolower(c)==tolower(c) && xp_toupper(c)==toupper(c));
    }
    assert(xp_abs(-3)==3 && xp_abs(INT_MIN)==INT_MIN);
}
static void strings(void) {
    char a[72]="!", tmp[8]=".";
    assert(xp_strcpy(a,"ab")==a && xp_strcat(a,"c")==a && xp_strncat(a,"abc",2)==a);
    assert(!strcmp(a,"abcab") && xp_strncmp(a,"abc",3)==0 && xp_strncmp("\xff","a",1)>0);
    assert(xp_strchr(a,'a')==a && xp_strrchr(a,'a')==a+3 && xp_strchr(a,0)==a+5);
    assert(xp_strspn(a,"ba")==2 && xp_strcspn(a,"dc")==2 && xp_strpbrk(a,"dc")==a+2);
    assert(xp_strstr(a,"ca")==a+2 && xp_strstr(a,"")==a && !xp_strstr(a,"bcd"));
    assert(xp_strncpy(tmp,"x",4)==tmp && !memcmp(tmp,"x\0\0\0",4));
    assert(!strcmp(xp_strupr(a),"ABCAB") && !strcmp(xp_strlwr(a),"abcab"));
    assert(!xp_strnicmp(a,"ABc!",3) && xp_memcmp("a\0b","a\0c",3)<0);
    assert(xp_memchr(a,'c',2)==0 && xp_memchr(a,'c',3)==a+2);
    assert(xp_memccpy(tmp,a,'b',4)==tmp+2 && !strcmp(tmp,"ab"));
    assert(xp_memicmp("A\0b","a\0C",3)<0 && !xp_memicmp("aB","Ab",2));
    WCHAR w[72], s[]={'x',0x401,0}, t[]={'x',0};
    assert(xp_wcscpy(w,s)==w && xp_wcscat(w,t)==w && xp_wcsncat(w,s,1)==w);
    assert(xp_wcslen(w)==4 && xp_wcscmp(w,s)>0 && !xp_wcsncmp(w,s,2));
    assert(xp_wcschr(w,0x401)==w+1 && xp_wcsrchr(w,'x')==w+3 && xp_wcschr(w,0)==w+4);
    assert(xp_wcsspn(w,s)==4 && xp_wcscspn(w,s+1)==1 && xp_wcspbrk(w,s+1)==w+1);
    assert(xp_wcsstr(w,s+1)==w+1 && xp_wcsncpy(w,t,4)==w && !w[2] && !w[3]);
    assert(xp_atoi(" -23z")==-23 && xp_atoi64(xp_i64toa(INT64_MIN,a,10))==INT64_MIN);
    assert(!strcmp(a,"-9223372036854775808") && !strcmp(xp_itoa(-1,a,16),"ffffffff"));
    assert(!strcmp(xp_ultoa(UINT32_MAX,a,10),"4294967295"));
    assert(!strcmp(xp_ui64toa(UINT64_MAX,a,16),"ffffffffffffffff"));
    assert(xp_wtoi(xp_itow(INT_MIN,w,10))==INT_MIN && xp_wtoi64(xp_i64tow(INT64_MIN,w,10))==INT64_MIN);
    assert(xp_wcslen(xp_ui64tow(UINT64_MAX,w,2))==64 && xp_wcslen(xp_ultow(UINT32_MAX,w,2))==32);
}
static void arithmetic(void) {
    assert(RtlConvertLongToLargeInteger(-1)==-1 && RtlConvertUlongToLargeInteger(UINT32_MAX)==UINT32_MAX);
    assert(RtlEnlargedIntegerMultiply(INT_MIN,-1)==2147483648ll);
    assert(RtlEnlargedUnsignedMultiply(UINT32_MAX,UINT32_MAX)==0xfffffffe00000001ull);
    assert(RtlExtendedIntegerMultiply(UINT64_MAX,-2)==2);
    assert(!RtlLargeIntegerAdd(UINT64_MAX,1) && RtlLargeIntegerSubtract(0,1)==UINT64_MAX);
    assert(RtlLargeIntegerNegate(UINT64_MAX)==1 && RtlLargeIntegerShiftLeft(3,65)==6);
    assert(RtlLargeIntegerShiftRight(UINT64_MAX,63)==1 && RtlLargeIntegerArithmeticShift(-1,63)==-1);
    uint64_t rem, x=UINT64_MAX;
    ULONG u;
    LONG l;
    assert(RtlLargeIntegerDivide(x,11,&rem)==x/11 && rem==x%11);
    assert(RtlEnlargedUnsignedDivide(0x100000001ull,2,&u)==0x80000000 && u==1);
    assert(RtlExtendedLargeIntegerDivide(-22,7,&l)==-3 && l==-1);
    for (unsigned i=0; i<4096; i++) {
        x = x * 6364136223846793005ull + 1;
        uint64_t factor = (x ^ (x >> 31)) * 1099511628211ull;
        uint64_t n = (int64_t)x < 0 ? 0 - x : x;
        uint64_t q = ((__uint128_t)n * factor) >> (64 + i%64);
        assert(RtlExtendedMagicDivide(x,factor,i%64)==((int64_t)x<0 ? 0-q : q));
    }
}
int main(void) {
    characters();
    strings();
    arithmetic();
    puts("PASS XP CRT and RTL arithmetic");
    return 0;
}
