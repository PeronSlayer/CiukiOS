/* Private native DDX read-only streams and integer option scanner.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_IO_H
#define XDDX_IO_H
#include <stddef.h>
struct xddx_file;
int xddx_file_open(const char *, int, ...);
long xddx_file_read(int, void *, size_t);
int xddx_file_close(int);
struct xddx_file *xddx_fopen(const char *, const char *);
size_t xddx_fread(void *, size_t, size_t, struct xddx_file *);
char *xddx_fgets(char *, int, struct xddx_file *);
int xddx_fclose(struct xddx_file *);
void xddx_io_release(unsigned long owner); /* ~0UL releases all owners */
int xddx_scan_integers(const char *, const char *, ...);
unsigned long xddx_strtoul(const char *, char **, int);
#endif
