/* Freestanding C library subset for the DDX ports (kernel build
 * only; host tests use the system headers). SPDX-License-Identifier: MIT */
#ifndef CIUKI_DDX_STRING_H
#define CIUKI_DDX_STRING_H
#include <stddef.h>
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
/* fx-svga round 2 (xf86-video-vmware vmware.c, vmware_common.c) and
 * fx-ddxsis (xf86-video-sis 0.12.0) */
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
void bzero(void *, size_t);
char *strstr(const char *, const char *);
int strcasecmp(const char *, const char *); /* <strings.h>, "C" locale */
char *strerror(int);
int strncasecmp(const char *, const char *, size_t);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strcpy(char *, const char *);
char *strcat(char *, const char *);
char *strstr(const char *, const char *);
#endif
