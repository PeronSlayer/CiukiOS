/* Freestanding declarations for the unmodified upstream sources. */
#ifndef CIUKI_LWIP_STRING_H
#define CIUKI_LWIP_STRING_H
#include <stddef.h>
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
static inline char *strchr(const char *s,int c) {do {if(*s==(char)c)return (char *)s;}while(*s++);return NULL;}
static inline void *memchr(const void *v,int c,size_t n) {const unsigned char *s=v;while(n--) {if(*s==(unsigned char)c)return (void *)s;s++;}return NULL;}
static inline char *strrchr(const char *s,int c) {char *r=NULL;do {if(*s==(char)c)r=(char *)s;}while(*s++);return r;}
int strncmp(const char *, const char *, size_t);
static inline char *strstr(const char *s,const char *n) {size_t len=strlen(n);for(;*s;s++)if(!strncmp(s,n,len))return (char *)s;return len ? NULL : (char *)s;}
static inline char *strcpy(char *d,const char *s) {char *r=d;while((*d++=*s++)) {}return r;}
static inline char *strncpy(char *d,const char *s,size_t n) {char *r=d;while(n--) {if(*s)*d++=*s++;else *d++=0;}return r;}
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
#endif
