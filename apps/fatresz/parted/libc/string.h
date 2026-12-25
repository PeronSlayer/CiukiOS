/* Freestanding <string.h> for the vendored parted resizer (kernel lib/). */
#ifndef CIUKI_FATRESIZE_STRING_H
#define CIUKI_FATRESIZE_STRING_H
#include <stddef.h>
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
static inline char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
static inline char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *ped_strdup(const char *);
#define strdup(s) ped_strdup(s)
#endif
