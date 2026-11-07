/* Freestanding declarations for the unmodified upstream sources. */
#ifndef CIUKI_LWIP_STRING_H
#define CIUKI_LWIP_STRING_H
#include <stddef.h>
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
/* strtol/strstr/strrchr are the arch/cc.h ciuki_lwip_* helpers. */
static inline char *strchr(const char *s,int c) {do {if(*s==(char)c)return (char *)s;}while(*s++);return NULL;}
static inline void *memchr(const void *v,int c,size_t n) {const unsigned char *s=v;while(n--) {if(*s==(unsigned char)c)return (void *)s;s++;}return NULL;}
int strncmp(const char *, const char *, size_t);
static inline char *strcpy(char *d,const char *s) {char *r=d;while((*d++=*s++)) {}return r;}
static inline char *strncpy(char *d,const char *s,size_t n) {char *r=d;while(n--) {if(*s)*d++=*s++;else *d++=0;}return r;}
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
#endif
