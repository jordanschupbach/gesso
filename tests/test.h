// The unit test harness. A test file includes this and defines tests:
//
//     TEST(clamp_limits_both_ends) {
//         CHECK(clamp(5, 0, 3) == 3);
//         CHECK_EQ(clamp(-1, 0, 3), 0);           // also prints both values
//         CHECK_NEAR(length({3, 4}), 5.0, 1e-6);  // within a tolerance
//     }
//
// A failed check does not end its test.
#pragma once
#include <cmath>
#include <concepts>
#include <cstdio>
#include <string>
#include <string_view>
#include <type_traits>

namespace test {

struct Case {
    const char *name;
    void (*run)();
    Case *next = nullptr;
    Case(const char *name, void (*run)());
};

void report(bool ok, const char *file, int line, const std::string &message);

template <class T> constexpr bool negative(T v) {
    if constexpr (std::is_signed_v<T>) return v < 0;
    else return false;
}

// ==, except that integers compare by value: -1 is not 4294967295u.
template <class A, class B> bool equal(const A &a, const B &b) {
    if constexpr (std::integral<A> && std::integral<B>)
        return negative(a) == negative(b) &&
               static_cast<unsigned long long>(a) == static_cast<unsigned long long>(b);
    else return a == b;
}

// False for NaN.
inline bool near(double a, double b, double tolerance) { return a == b || std::fabs(a - b) <= tolerance; }

template <class T> std::string show(const T &v) {
    if constexpr (std::same_as<T, bool>) return v ? "true" : "false";
    else if constexpr (std::integral<T>) return std::to_string(v); // bytes too: they are mostly colors
    else if constexpr (std::is_enum_v<T>) return show(static_cast<std::underlying_type_t<T>>(v));
    else if constexpr (std::floating_point<T>) {
        char s[40];
        std::snprintf(s, sizeof s, "%.*g", std::same_as<T, float> ? 9 : 17, static_cast<double>(v));
        return s;
    } else if constexpr (std::convertible_to<const T &, std::string_view>)
        return '"' + std::string(std::string_view(v)) + '"';
    else return "(no text form)";
}

template <class A, class B>
void check_equal(const A &a, const B &b, const char *file, int line, const char *text) {
    bool ok = equal(a, b);
    report(ok, file, line, ok ? "" : std::string(text) + ": " + show(a) + " != " + show(b));
}

inline void check_near(double a, double b, double tolerance, const char *file, int line, const char *text) {
    bool ok = near(a, b, tolerance);
    report(ok, file, line,
           ok ? "" : std::string(text) + ": " + show(a) + " is not within " + show(tolerance) + " of " + show(b));
}

} // namespace test

#define TEST(name)                                           \
    static void test_##name();                               \
    static test::Case case_##name(#name, test_##name);       \
    static void test_##name()

#define CHECK(...) test::report(static_cast<bool>(__VA_ARGS__), __FILE__, __LINE__, #__VA_ARGS__)
#define CHECK_EQ(a, b) test::check_equal(a, b, __FILE__, __LINE__, #a " == " #b)
#define CHECK_NEAR(a, b, tolerance) test::check_near(a, b, tolerance, __FILE__, __LINE__, #a " ~ " #b)
