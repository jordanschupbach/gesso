// The harness itself.
#include "test.h"
#include <cstdint>
#include <limits>
#include <vector>

TEST(equal_compares_integers_by_value) {
    CHECK(test::equal(3, std::size_t{3}));
    CHECK(!test::equal(-1, std::numeric_limits<unsigned>::max()));
    CHECK(!test::equal(-1, std::numeric_limits<unsigned long long>::max()));
    CHECK(test::equal(-1, -1LL));
}

TEST(equal_uses_operator_for_other_types) {
    CHECK(test::equal(std::string("a"), "a"));
    CHECK(!test::equal(std::vector<int>{1, 2}, std::vector<int>{1, 3}));
}

TEST(near_respects_tolerance) {
    double inf = std::numeric_limits<double>::infinity(), nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(test::near(1.0, 1.05, 0.1));
    CHECK(!test::near(1.0, 1.2, 0.1));
    CHECK(test::near(inf, inf, 0));
    CHECK(!test::near(inf, -inf, 1));
    CHECK(!test::near(nan, nan, 1));
}

TEST(show_formats_values) {
    enum class E { a, b };
    CHECK_EQ(test::show(std::uint8_t{65}), "65");
    CHECK_EQ(test::show(true), "true");
    CHECK_EQ(test::show(0.5f), "0.5");
    CHECK_EQ(test::show(E::b), "1");
    CHECK_EQ(test::show("text"), "\"text\"");
    CHECK_EQ(test::show(std::vector<int>{}), "(no text form)");
}
