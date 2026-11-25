# C++ subset of the CiukiOS i686 Gallium profiles

fx-gpuplat round 4 (docs/design/gpu-platform-complete.md 13.3). Neither
CiukiOS profile has a C++ standard library: the SDK sysroot is C only
(newlib), and the PE profile imports only msvcrt.dll's C runtime. Mesa
21.3.9's 120 C++ units of the Gallium core use exceptions, RTTI and the
library nowhere except in the names below (grep of the vendored units and
headers, 2026-11-25), so these headers supply exactly those names, as
ISO C++14 specifies them, for those uses:

| Header | Names | Users |
| --- | --- | --- |
| `<new>` | placement `operator new`/`delete` | glsl/glsl_symbol_table.h, every `new (ctx) T` |
| `<type_traits>` | `underlying_type(_t)`, `remove_reference(_t)`, `enable_if`, `is_same` | util/enum_operators.h |
| `<algorithm>` | `sort` (with and without a comparator), `min`, `max`, `swap` | st_glsl_to_tgsi.cpp, _array_merge.cpp, _temprename.cpp |
| `<vector>` | `vector`: `push_back`, `pop_back`, `back`, `size`, `empty`, `end`, `operator[]`, iteration | glsl/lower_precision.cpp |
| `<string>` | `string`: construction from `const char *`, `find_first_of`, `operator[]`, `npos` | util/u_printf.cpp |
| `<memory>` | `unique_ptr<T[]>`, `make_unique<T[]>` | st_glsl_to_tgsi_array_merge.cpp |
| `<limits>` | `numeric_limits<T>::max/min` for the integer types | st_glsl_to_tgsi_temprename.cpp |
| `<iosfwd>`, `<ostream>`, `<iostream>`, `<iomanip>`, `<ios>` | `ostream` with `<<` of characters, strings, integers, floating point and pointers; `cerr`; `setw`; `endl` | the st_glsl_to_tgsi debug printers |
| `<cstdlib>`, `<cassert>`, `<cstring>`, `<cstdio>`, `<cstdint>`, `<cmath>`, `<cstddef>`, `<utility>` | the C library names in `std` | st_glsl_to_tgsi_temprename.cpp (`std::qsort`), texcompress_astc.cpp |
| `<thread>` | nothing: u_qsort.cpp includes it for `thread_local`, a language keyword | util/u_qsort.cpp (not linked: both profiles have `qsort_r`) |

`sort` is an introsort-free heap sort (O(n log n), no recursion, the
comparator is called as `comp(a, b)` meaning a < b), which satisfies the
standard's requirements (not stable, as `std::sort` is not). The
`ostream` writes to a C `FILE *` (`cerr` is `stderr`). Out-of-memory in
`vector`/`string` growth aborts, the behaviour of the profiles'
`operator new` (no exceptions). Runtime parts: `sdk/gallium/platform/cxx_runtime.cpp`.
Host tests: `tests/host/gallium_cxx_subset_test.cpp` (run by
`tests/host/test_gallium_profiles.py`) compiles the subset as the profiles
compile Mesa's C++ (`-nostdinc++ -fno-exceptions -fno-rtti`), links it with
`cxx_runtime.cpp` and no C++ library, and checks it against the C library
(`qsort`, `strchr`, `<limits.h>`) and literal expectations.
