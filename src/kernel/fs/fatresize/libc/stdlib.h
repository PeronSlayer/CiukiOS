/* Freestanding <stdlib.h> for the vendored parted resizer. The resizer
 * allocates with ped_malloc and releases with free(); exit() abandons the
 * operation (port note C2). */
#ifndef CIUKI_FATRESIZE_STDLIB_H
#define CIUKI_FATRESIZE_STDLIB_H
#include <stddef.h>
void ped_free(void *);
#define free(p) ped_free(p)
_Noreturn void ped_abort_exit(int);
#define exit(c) ped_abort_exit(c)
#define EXIT_FAILURE 1
#define EXIT_SUCCESS 0
#endif
