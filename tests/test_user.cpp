#include <gtest/gtest.h>

#include "user.hpp"

TEST(ParseUser, AcceptsValidIds) {
    EXPECT_EQ(parse_user("/ws?user=42"), "42");
    EXPECT_EQ(parse_user("/ws?user=a_b-C"), "a_b-C");
}

TEST(ParseUser, RejectsEverythingElse) {
    EXPECT_FALSE(parse_user("/ws"));
    EXPECT_FALSE(parse_user("/ws?user="));
    EXPECT_FALSE(parse_user("/ws?user=a*"));
    EXPECT_FALSE(parse_user("/ws?user=" + std::string(65, 'a')));
}
