#ifndef CIUKI_LWIP_STDLIB_H
#define CIUKI_LWIP_STDLIB_H
int atoi(const char *);
/* PPP only uses positive decimal MS-CHAP errors. Saturate malformed input. */
static inline long strtol(const char *s,char **end,int base) {
    const char *p=s;unsigned long v=0;int sign=1;
    while(*p==' ' || *p=='\t')p++;
    if(*p=='-' || *p=='+') {if(*p++=='-')sign=-1;}
    if(base!=10) {if(end)*end=(char *)s;return 0;}
    const char *first=p;
    while(*p>='0' && *p<='9') {unsigned n=(unsigned)(*p++-'0');v=v>214748364u || (v==214748364u && n>7) ? 2147483647u : v*10+n;}
    if(end)*end=(char *)(p==first ? s : p);return sign<0 ? -(long)v : (long)v;
}
#endif
