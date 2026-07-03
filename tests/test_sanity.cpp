#include <gtest/gtest.h>
#include <femto/version.hpp>

TEST(Sanity, ProjectCompilesAndLinks) {
    EXPECT_STREQ(femto::VERSION, "0.1.0");
}

TEST(Sanity, ArithmeticStillWorks) {
    EXPECT_EQ(2 + 2, 4);
}
