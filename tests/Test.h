#pragma once
// Minimal harness: one executable, one CTest entry per suite.
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace test {
struct Case {
    const char* suite;
    const char* name;
    void (*run)();
};
std::vector<Case>& cases();
struct Registration {
    Registration(const char* suite, const char* name, void (*run)()) {
        cases().push_back({suite, name, run});
    }
};
void fail(const char* file, int line, const std::string& message);
template <class A, class B>
void equal(const A& actual, const B& expected, const char* text, const char* file, int line) {
    if (actual == expected)
        return;
    std::cerr << file << ':' << line << ": " << text << "\n  actual:   " << actual
              << "\n  expected: " << expected << '\n';
    fail(nullptr, 0, {});
}
} // namespace test
#define TEST(suite, name)                                                                          \
    static void suite##_##name();                                                                  \
    static const test::Registration suite##_##name##_registration{#suite, #name, suite##_##name};  \
    static void suite##_##name()
#define CHECK(condition)                                                                           \
    ((condition) ? void() : test::fail(__FILE__, __LINE__, "CHECK(" #condition ")"))
#define CHECK_EQUAL(actual, expected)                                                              \
    test::equal((actual), (expected), #actual " == " #expected, __FILE__, __LINE__)
