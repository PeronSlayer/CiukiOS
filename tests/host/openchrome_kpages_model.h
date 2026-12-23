/* Host allocation provider for the unchanged native DDX adapter. */
#ifndef OPENCHROME_KPAGES_MODEL_H
#define OPENCHROME_KPAGES_MODEL_H
#include <stddef.h>
#define CIUKI_KPAGES_H
void *chrome_kpages_alloc(size_t);
void chrome_kpages_free(void *,size_t);
#define kpages_alloc chrome_kpages_alloc
#define kpages_free chrome_kpages_free
#endif
