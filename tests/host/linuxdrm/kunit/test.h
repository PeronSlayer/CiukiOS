/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the subset of Linux v6.1.100 KUnit (include/kunit/
 * test.h, lib/kunit/test.c) that the vendored upstream KUnit suites of the
 * shared DRM layer use, for the host tests (tests/host/test_linuxdrm.py).
 * Semantics follow upstream: a failed expectation marks the case failed
 * and continues; a failed assertion or KUNIT_FAIL marks it failed, and an
 * assertion aborts the case (kunit_try_catch: here a longjmp back to the
 * runner, linuxdrm_kunit.c). Suites register with kunit_test_suite. */
#ifndef CIUKI_LINUXDRM_KUNIT_TEST_H
#define CIUKI_LINUXDRM_KUNIT_TEST_H
#include <ciuki_linuxdrm.h>

struct kunit {
    const char *name;
    int status;              /* 0 passed, 1 failed */
    unsigned failures;
    void *abort_frame;       /* runner's jmp_buf */
    void *priv;
};
struct kunit_case {
    void (*run_case)(struct kunit *test);
    const char *name;
};
struct kunit_suite {
    const char name[256];
    int (*suite_init)(struct kunit_suite *suite);
    void (*suite_exit)(struct kunit_suite *suite);
    int (*init)(struct kunit *test);
    void (*exit)(struct kunit *test);
    struct kunit_case *test_cases;
};
#define KUNIT_CASE(test_name) { .run_case = test_name, .name = #test_name }
void ciuki_kunit_fail(struct kunit *test, const char *file, int line, int abort, const char *fmt, ...) __printf(5, 6);
#define kunit_test_suite(suite) \
    struct kunit_suite *const __PASTE(ciuki_kunit_suite_, CIUKI_LDRM_UNIT) = &(suite)
#define kunit_info(test, fmt, ...) printk(KERN_INFO "    # %s: " fmt, (test)->name, ##__VA_ARGS__)
#define kunit_warn(test, fmt, ...) printk(KERN_WARNING "    # %s: " fmt, (test)->name, ##__VA_ARGS__)
#define kunit_err(test, fmt, ...) printk(KERN_ERR "    # %s: " fmt, (test)->name, ##__VA_ARGS__)
#define KUNIT_FAIL(test, fmt, ...) ciuki_kunit_fail((test), __FILE__, __LINE__, 0, fmt, ##__VA_ARGS__)
#define CIUKI_KUNIT_CHECK(test, abort, cond, text, fmt, ...) do { \
        if (!(cond)) ciuki_kunit_fail((test), __FILE__, __LINE__, (abort), "%s " fmt, text, ##__VA_ARGS__); \
    } while (0)
#define KUNIT_EXPECT_TRUE(test, c) CIUKI_KUNIT_CHECK(test, 0, (c), "Expected " #c " to be true", "")
#define KUNIT_EXPECT_FALSE(test, c) CIUKI_KUNIT_CHECK(test, 0, !(c), "Expected " #c " to be false", "")
#define KUNIT_ASSERT_TRUE(test, c) CIUKI_KUNIT_CHECK(test, 1, (c), "Asserted " #c " to be true", "")
#define KUNIT_ASSERT_FALSE(test, c) CIUKI_KUNIT_CHECK(test, 1, !(c), "Asserted " #c " to be false", "")
#define KUNIT_EXPECT_TRUE_MSG(test, c, fmt, ...) CIUKI_KUNIT_CHECK(test, 0, (c), "Expected " #c, fmt, ##__VA_ARGS__)
#define KUNIT_EXPECT_FALSE_MSG(test, c, fmt, ...) CIUKI_KUNIT_CHECK(test, 0, !(c), "Expected !" #c, fmt, ##__VA_ARGS__)
#define KUNIT_ASSERT_TRUE_MSG(test, c, fmt, ...) CIUKI_KUNIT_CHECK(test, 1, (c), "Asserted " #c, fmt, ##__VA_ARGS__)
#define KUNIT_ASSERT_FALSE_MSG(test, c, fmt, ...) CIUKI_KUNIT_CHECK(test, 1, !(c), "Asserted !" #c, fmt, ##__VA_ARGS__)
#define KUNIT_EXPECT_EQ(test, a, b) CIUKI_KUNIT_CHECK(test, 0, (a) == (b), "Expected " #a " == " #b, "")
#define KUNIT_EXPECT_NE(test, a, b) CIUKI_KUNIT_CHECK(test, 0, (a) != (b), "Expected " #a " != " #b, "")
#define KUNIT_ASSERT_EQ(test, a, b) CIUKI_KUNIT_CHECK(test, 1, (a) == (b), "Asserted " #a " == " #b, "")
#define KUNIT_ASSERT_NE(test, a, b) CIUKI_KUNIT_CHECK(test, 1, (a) != (b), "Asserted " #a " != " #b, "")
#define KUNIT_EXPECT_NULL(test, p) KUNIT_EXPECT_TRUE(test, (p) == NULL)
#define KUNIT_EXPECT_NOT_NULL(test, p) KUNIT_EXPECT_TRUE(test, (p) != NULL)
#define KUNIT_ASSERT_NOT_ERR_OR_NULL(test, p) KUNIT_ASSERT_TRUE(test, !IS_ERR_OR_NULL(p))
#endif
