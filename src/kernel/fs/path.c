/* Unicode simple uppercase and CP437 tables generated with Python Unicode 16.0.0.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "path.h"
static const uint16_t cp437[128]={
    0xc7,0xfc,0xe9,0xe2,0xe4,0xe0,0xe5,0xe7,
    0xea,0xeb,0xe8,0xef,0xee,0xec,0xc4,0xc5,
    0xc9,0xe6,0xc6,0xf4,0xf6,0xf2,0xfb,0xf9,
    0xff,0xd6,0xdc,0xa2,0xa3,0xa5,0x20a7,0x192,
    0xe1,0xed,0xf3,0xfa,0xf1,0xd1,0xaa,0xba,
    0xbf,0x2310,0xac,0xbd,0xbc,0xa1,0xab,0xbb,
    0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,
    0x2555,0x2563,0x2551,0x2557,0x255d,0x255c,0x255b,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x255e,0x255f,
    0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x2567,
    0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256b,
    0x256a,0x2518,0x250c,0x2588,0x2584,0x258c,0x2590,0x2580,
    0x3b1,0xdf,0x393,0x3c0,0x3a3,0x3c3,0xb5,0x3c4,
    0x3a6,0x398,0x3a9,0x3b4,0x221e,0x3c6,0x3b5,0x2229,
    0x2261,0xb1,0x2265,0x2264,0x2320,0x2321,0xf7,0x2248,
    0xb0,0x2219,0xb7,0x221a,0x207f,0xb2,0x25a0,0xa0,
};
static const uint16_t cp850[128]={
    0xc7,0xfc,0xe9,0xe2,0xe4,0xe0,0xe5,0xe7,
    0xea,0xeb,0xe8,0xef,0xee,0xec,0xc4,0xc5,
    0xc9,0xe6,0xc6,0xf4,0xf6,0xf2,0xfb,0xf9,
    0xff,0xd6,0xdc,0xf8,0xa3,0xd8,0xd7,0x192,
    0xe1,0xed,0xf3,0xfa,0xf1,0xd1,0xaa,0xba,
    0xbf,0xae,0xac,0xbd,0xbc,0xa1,0xab,0xbb,
    0x2591,0x2592,0x2593,0x2502,0x2524,0xc1,0xc2,0xc0,
    0xa9,0x2563,0x2551,0x2557,0x255d,0xa2,0xa5,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0xe3,0xc3,
    0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0xa4,
    0xf0,0xd0,0xca,0xcb,0xc8,0x131,0xcd,0xce,
    0xcf,0x2518,0x250c,0x2588,0x2584,0xa6,0xcc,0x2580,
    0xd3,0xdf,0xd4,0xd2,0xf5,0xd5,0xb5,0xfe,
    0xde,0xda,0xdb,0xd9,0xfd,0xdd,0xaf,0xb4,
    0xad,0xb1,0x2017,0xbe,0xb6,0xa7,0xf7,0xb8,
    0xb0,0xa8,0xb7,0xb9,0xb3,0xb2,0x25a0,0xa0,
};
#include "../../shared/unicode_upper.inc"
uint16_t path_upper(uint16_t c) { return cu_unicode_upper(c); }
int path_cp437(uint16_t c) {
    if (c<128) return c;
    for (unsigned i=0;i<128;i++) if (cp437[i]==c) return (int)i+128;
    return -FS_EILSEQ;
}
uint16_t path_from_cp437(uint8_t c) { return c<128 ? c : cp437[c-128]; }
int path_oem(uint16_t c,unsigned page) {
    if (page!=850) return path_cp437(c);
    if (c<128) return c;
    for (unsigned i=0;i<128;i++) if (cp850[i]==c) return (int)i+128;
    return -FS_EILSEQ;
}
uint16_t path_from_oem(uint8_t c,unsigned page) {
    return page==850 && c>=128 ? cp850[c-128] : path_from_cp437(c);
}
int path_decode(const char **sp, uint16_t *ch) {
    const uint8_t *s=(const uint8_t *)*sp; uint32_t c=*s++; unsigned n;
    if (c<0x80) { *ch=(uint16_t)c; *sp=(const char *)s; return 0; }
    if (c>=0xc2 && c<=0xdf) { c&=31; n=1; }
    else if (c>=0xe0 && c<=0xef) { c&=15; n=2; }
    else return -FS_EILSEQ;
    unsigned count=n;
    while (n--) { if ((*s&0xc0)!=0x80) return -FS_EILSEQ; c=(c<<6)|(*s++&63); }
    if ((count==2 && c<0x800) || (c>=0xd800 && c<=0xdfff) || c==0xfffe || c==0xffff) return -FS_EILSEQ;
    *ch=(uint16_t)c; *sp=(const char *)s; return 0;
}
int path_to_ucs2(const char *s, uint16_t *out, unsigned cap, unsigned *length) {
    unsigned n=0;
    while (*s) { uint16_t c; int e=path_decode(&s,&c); if (e) return e; if (n==cap) return -FS_ENAMETOOLONG; out[n++]=c; }
    *length=n; return 0;
}
int path_from_ucs2(const uint16_t *s, unsigned n, char *out, unsigned cap) {
    unsigned j=0;
    for (unsigned i=0;i<n;i++) {
        uint16_t c=s[i]; if (!c || (c>=0xd800 && c<=0xdfff) || c>=0xfffe) return -FS_EILSEQ;
        unsigned bytes=c<128 ? 1 : c<2048 ? 2 : 3;
        if (j+bytes>=cap) return -FS_ENAMETOOLONG;
        if (bytes==3) { out[j++]=(char)(0xe0|(c>>12)); out[j++]=(char)(0x80|((c>>6)&63)); }
        if (bytes==2) out[j++]=(char)(0xc0|(c>>6));
        out[j++]=(char)(bytes==1 ? c : 0x80|(c&63));
    }
    if (j>=cap) return -FS_ENAMETOOLONG;
    out[j]=0; return 0;
}
bool path_equal(const char *a, const char *b) {
    while (*a && *b) { uint16_t x,y; if (path_decode(&a,&x) || path_decode(&b,&y) || path_upper(x)!=path_upper(y)) return false; }
    return !*a && !*b;
}
bool path_wildcard(const char *p, const char *n) {
    /* DOS *.* includes extensionless files. Bounded, nonrecursive glob. */
    if (p[0]=='*' && p[1]=='.' && p[2]=='*' && !p[3]) return true;
    const char *star=0,*retry=0;
    while (*n) {
        if (*p=='*') { star=++p; retry=n; continue; }
        const char *pp=p,*nn=n; uint16_t a,b;
        if (*p && !path_decode(&pp,&a) && !path_decode(&nn,&b) && (a=='?' || path_upper(a)==path_upper(b))) { p=pp; n=nn; continue; }
        if (!star) return false;
        uint16_t c; if (path_decode(&retry,&c)) return false;
        p=star; n=retry;
    }
    while (*p=='*') p++;
    return !*p;
}
int path_validate_name(const char *s, uint16_t out[256], unsigned *n) {
    int e=path_to_ucs2(s,out,255,n); if (e) return e;
    if (!*n || out[*n-1]==' ' || out[*n-1]=='.') return -FS_EINVAL;
    for (unsigned i=0;i<*n;i++) {
        uint16_t c=out[i];
        if (c<32 || c==127 || c=='"' || c=='*' || c=='/' || c==':' || c=='<' || c=='>' || c=='?' || c=='\\' || c=='|') return -FS_EINVAL;
    }
    return 0;
}
int path_normalize(const char *s, unsigned cur, const char *cwd, unsigned *drive, char out[FS_PATH_BYTES]) {
    if (!s || cur>=26 || !*s) return -FS_EINVAL;
    /* UNC belongs to the redirector. A missing provider must not turn a
     * remote name into an identically spelled local directory. */
    if((s[0]=='/' || s[0]=='\\') && (s[1]=='/' || s[1]=='\\')) return -FS_EOPNOTSUPP;
    unsigned input_chars=0; const char *check=s;
    while (*check) { uint16_t c; int e=path_decode(&check,&c); if (e) return e; if (++input_chars>FS_PATH_CHARS) return -FS_ENAMETOOLONG; }
    *drive=cur;
    if (s[0] && s[1]==':') {
        unsigned d=(unsigned)(path_upper((uint8_t)s[0])-'A'); if (d>=26) return -FS_EINVAL;
        *drive=d; s+=2;
    }
    unsigned len=0;
    if (*s!='/' && *s!='\\') { len=(unsigned)strlen(cwd); if (len>=FS_PATH_BYTES) return -FS_ENAMETOOLONG; memcpy(out,cwd,len); }
    /* fx-cdslash: a directory with trailing separators ("/JAZZ/", from a DOS
     * CDS that 3Bh "C:\JAZZ\" left as C:\JAZZ\) is the same directory:
     * no "/JAZZ//X". */
    while (len>1 && (out[len-1]=='/' || out[len-1]=='\\')) len--;
    if (!len) out[len++]='/'; out[len]=0;
    while (*s) {
        while (*s=='/' || *s=='\\') s++;
        const char *start=s; while (*s && *s!='/' && *s!='\\') s++;
        unsigned n=(unsigned)(s-start); if (!n) break;
        if (n==1 && start[0]=='.') continue;
        if (n==2 && start[0]=='.' && start[1]=='.') { while (len>1 && out[len-1]!='/') len--; if (len>1) len--; out[len]=0; continue; }
        if (len>1) { if (len>=FS_PATH_BYTES-1) return -FS_ENAMETOOLONG; out[len++]='/'; }
        if (len+n>=FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        memcpy(out+len,start,n); len+=n; out[len]=0;
    }
    unsigned count=2; check=out;
    while (*check) { uint16_t c; int e=path_decode(&check,&c); if (e) return e; if (++count>FS_PATH_CHARS) return -FS_ENAMETOOLONG; }
    return 0;
}
