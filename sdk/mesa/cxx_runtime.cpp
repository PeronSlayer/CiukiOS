/* SPDX-License-Identifier: MIT
 * Mesa uses no exceptions, RTTI, C++ standard library or static destructors. */
#include <stdlib.h>
#include <stddef.h>
void *operator new(size_t bytes) { void *p=malloc(bytes); if (!p) abort(); return p; }
void *operator new[](size_t bytes) { return operator new(bytes); }
void operator delete(void *p) throw() { free(p); }
void operator delete[](void *p) throw() { free(p); }
extern "C" void __cxa_pure_virtual(void) { abort(); }
