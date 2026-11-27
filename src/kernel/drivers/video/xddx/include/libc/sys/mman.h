#ifndef XDDX_MMAN_H
#define XDDX_MMAN_H
#include <stddef.h>
#include <stdint.h>
typedef int64_t off_t;
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_FAILED ((void *)-1)
void *xddx_mmap(void *, size_t, int, int, int, off_t);
int xddx_munmap(void *, size_t);
#define mmap xddx_mmap
#define munmap xddx_munmap
#endif
