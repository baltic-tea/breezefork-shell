#pragma once

#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace shell_test {

struct TestCase {
    const char *name;
    void (*fn)();
};

inline std::vector<TestCase> &registry() {
    static std::vector<TestCase> cases;
    return cases;
}

struct Registrar {
    Registrar(const char *name, void (*fn)()) { registry().push_back({name, fn}); }
};

inline void fail_assert(const char *expr, const char *file, int line) {
    std::ostringstream oss;
    oss << file << ":" << line << ": assertion failed: " << expr;
    throw std::runtime_error(oss.str());
}

}  // namespace shell_test

#define SHELL_CHECK(expr)                                                      \
    do {                                                                       \
        if (!(expr)) {                                                         \
            ::shell_test::fail_assert(#expr, __FILE__, __LINE__);              \
        }                                                                      \
    } while (0)

#define SHELL_TEST(fn)                                                         \
    static void fn();                                                          \
    static ::shell_test::Registrar fn##_reg(#fn, &fn);                         \
    static void fn()
