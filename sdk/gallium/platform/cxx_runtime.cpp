// SPDX-License-Identifier: MIT
// fx-gpuplat round 4: the runtime half of the i686 profiles' C++ subset
// (sdk/gallium/compat/cxx/README.md): global operator new/delete over the C
// library's malloc/free (no exceptions: exhaustion aborts, as the classic
// recipe's sdk/mesa/cxx_runtime.cpp does), the pure-virtual trap of each
// C++ ABI, the ELF DSO handle of __cxa_atexit, and the ostream of <ostream>.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <new>
#include <ostream>

namespace std {
const nothrow_t nothrow{};
ostream cout(1), cerr(2);

void ostream::put(const char *format, ...) {
    FILE *f = stream == 1 ? stdout : stderr;
    va_list ap;
    va_start(ap, format);
    vfprintf(f, format, ap);
    va_end(ap);
    pending_width = 0;
}
ostream &ostream::operator<<(const char *s) { put("%*s", pending_width, s ? s : "(null)"); return *this; }
ostream &ostream::operator<<(char c) { put("%*c", pending_width, c); return *this; }
ostream &ostream::operator<<(int v) { put("%*d", pending_width, v); return *this; }
ostream &ostream::operator<<(unsigned v) { put("%*u", pending_width, v); return *this; }
ostream &ostream::operator<<(long v) { put("%*ld", pending_width, v); return *this; }
ostream &ostream::operator<<(unsigned long v) { put("%*lu", pending_width, v); return *this; }
ostream &ostream::operator<<(long long v) { put("%*lld", pending_width, v); return *this; }
ostream &ostream::operator<<(unsigned long long v) { put("%*llu", pending_width, v); return *this; }
// The default floating-point format of an ostream is %g with precision 6.
ostream &ostream::operator<<(double v) { put("%*g", pending_width, v); return *this; }
ostream &ostream::operator<<(const void *p) { put("%*p", pending_width, p); return *this; }
ostream &ostream::flush() { fflush(stream == 1 ? stdout : stderr); return *this; }
ostream &endl(ostream &os) { return (os << '\n').flush(); }
}

void *operator new(std::size_t bytes) {
    void *p = malloc(bytes ? bytes : 1);
    if (!p)
        abort();
    return p;
}
void *operator new[](std::size_t bytes) { return operator new(bytes); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, std::size_t) noexcept { free(p); }
void operator delete[](void *p, std::size_t) noexcept { free(p); }

// Itanium C++ ABI (both profiles: i686 ELF, and the PE profile's MinGW
// target): a call through a pure virtual slot.
extern "C" void __cxa_pure_virtual(void) { abort(); }
#if !defined(CIUKI_GALLIUM_PE)
// The DSO handle __cxa_atexit registrations of static destructors name (the
// static program is one DSO; crtbegin, which defines it on Linux, is not
// linked). The PE module defines its own (platform/pe_runtime.c).
extern "C" { __attribute__((visibility("hidden"))) void *__dso_handle = &__dso_handle; }
#endif
