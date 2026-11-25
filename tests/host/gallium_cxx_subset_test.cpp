// SPDX-License-Identifier: MIT
// fx-gpuplat round 4: host test of the i686 profiles' C++ subset
// (sdk/gallium/compat/cxx, README.md) and its runtime
// (sdk/gallium/platform/cxx_runtime.cpp), compiled as the profiles compile
// Mesa's C++ (-nostdinc++, -fno-exceptions, -fno-rtti) and linked without
// a C++ standard library (-nostdlib++). References are the C library
// (qsort, strchr, <limits.h>, <stdint.h>) and literal expectations; the
// ostream output is compared by tests/host/test_gallium_profiles.py.
#undef NDEBUG
#include <cassert>
#include <limits.h>
#include <algorithm>
#include <iostream>
#include <iomanip>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int plain(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}
enum class Small : unsigned char { A = 1 };
struct Counted {
    static int live;
    int v;
    explicit Counted(int x) : v(x) { live++; }
    Counted(const Counted &o) : v(o.v) { live++; }
    ~Counted() { live--; }
};
int Counted::live;

int main() {
    uint32_t state = 12345;
    for (int n = 0; n <= 200; n++) {
        std::vector<int> v;
        int ref[200];
        for (int i = 0; i < n; i++) {
            state = state * 1103515245u + 12345u;
            v.push_back((int)(state >> 16) % 50 - 25);
            ref[i] = v.back();
        }
        std::sort(v.begin(), v.end());
        qsort(ref, (size_t)n, sizeof(int), plain);
        assert((int)v.size() == n && (n == 0) == v.empty());
        for (int i = 0; i < n; i++) assert(v[(size_t)i] == ref[i]);
        std::sort(v.begin(), v.end(), [](int a, int b) { return a > b; });
        for (int i = 0; i < n; i++) assert(v[(size_t)i] == ref[n - 1 - i]);
        while (!v.empty()) v.pop_back();
    }
    assert(std::min(3, 4) == 3 && std::max(3, 4) == 4);
    int a = 1, b = 2;
    std::swap(a, b);
    assert(a == 2 && b == 1);
    {
        std::vector<Counted> c;
        for (int i = 0; i < 100; i++) c.push_back(Counted(i));
        int sum = 0;
        for (const Counted &x : c) sum += x.v;
        assert(sum == 4950 && Counted::live == 100);
    }
    assert(Counted::live == 0);
    std::string s("glsl,tgsi;nir");
    assert(s.find_first_of(",;") == 4 && s[5] == 't' && s.find_first_of("#") == std::string::npos);
    assert((size_t)(strchr("glsl,tgsi;nir", ',') - "glsl,tgsi;nir") == s.find_first_of(","));
    std::unique_ptr<int[]> p = std::make_unique<int[]>(16);
    for (int i = 0; i < 16; i++) assert(p[(size_t)i] == 0);
    p[3] = 7;
    std::unique_ptr<int[]> q = std::move(p);
    assert(!p && q && q[3] == 7);
    assert(std::numeric_limits<int>::max() == INT_MAX && std::numeric_limits<int>::min() == INT_MIN);
    assert(std::numeric_limits<unsigned>::max() == UINT_MAX && std::numeric_limits<int64_t>::min() == INT64_MIN);
    static_assert(std::is_same<std::underlying_type_t<Small>, unsigned char>::value, "underlying_type");
    static_assert(std::is_same<std::remove_reference_t<int &&>, int>::value, "remove_reference");
    static_assert(std::is_enum<Small>::value && !std::is_enum<int>::value, "is_enum");
    int *placed = new (&a) int(42);
    assert(placed == &a && a == 42);
    std::cout << "CXX " << std::setw(4) << 7 << ' ' << -3 << ' ' << 2.5 << ' ' << "text" << std::endl;
    return 0;
}
