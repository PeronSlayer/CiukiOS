/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i740 round 6: the host memory behind agp_sparse_native_test.c's CiukiOS
 * mappings (the production proc/uaddr.c decides every mmap/mprotect/munmap;
 * Linux only holds the bytes device.c writes). Its own unit: <sys/mman.h>
 * and the kernel's ciuki/abi.h define the same names. */
#include <stddef.h>
#include <sys/mman.h>
void *agp_host_reserve(size_t bytes)
{
    void *p = mmap(NULL, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
int agp_host_protect(void *p, size_t bytes, int prot) { return mprotect(p, bytes, prot); }
int agp_host_release(void *p, size_t bytes) { return munmap(p, bytes); }
