#include "lsm/slice.h"
#include <gtest/gtest.h>

namespace zephyrkv {

TEST(SliceTest, DefaultConstructor) {
    Slice s;
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0u);
    EXPECT_EQ(s.ToString(), "");
}

TEST(SliceTest, ConstructFromCString) {
    Slice s("hello");
    EXPECT_EQ(s.size(), 5u);
    EXPECT_EQ(s.ToString(), "hello");
}

TEST(SliceTest, ConstructFromStdString) {
    std::string str = "world";
    Slice s(str);
    EXPECT_EQ(s.size(), 5u);
    EXPECT_EQ(s.data(), str.data());
}

TEST(SliceTest, ConstructFromDataAndSize) {
    const char* data = "abcdef";
    Slice s(data, 3);
    EXPECT_EQ(s.size(), 3u);
    EXPECT_EQ(s.ToString(), "abc");
}

TEST(SliceTest, IndexOperator) {
    Slice s("abc");
    EXPECT_EQ(s[0], 'a');
    EXPECT_EQ(s[1], 'b');
    EXPECT_EQ(s[2], 'c');
}

TEST(SliceTest, RemovePrefix) {
    Slice s("hello world");
    s.RemovePrefix(6);
    EXPECT_EQ(s.ToString(), "world");
}

TEST(SliceTest, CompareEqual) {
    Slice a("abc");
    Slice b("abc");
    EXPECT_EQ(a.Compare(b), 0);
}

TEST(SliceTest, CompareLess) {
    Slice a("abc");
    Slice b("abd");
    EXPECT_LT(a.Compare(b), 0);
}

TEST(SliceTest, CompareGreater) {
    Slice a("abd");
    Slice b("abc");
    EXPECT_GT(a.Compare(b), 0);
}

TEST(SliceTest, CompareDifferentLengths) {
    Slice a("abc");
    Slice b("abcd");
    EXPECT_LT(a.Compare(b), 0);

    Slice c("abcd");
    Slice d("abc");
    EXPECT_GT(c.Compare(d), 0);
}

TEST(SliceTest, ComparisonOperators) {
    Slice a("apple");
    Slice b("banana");
    Slice c("apple");

    EXPECT_TRUE(a == c);
    EXPECT_TRUE(a != b);
    EXPECT_TRUE(a < b);
    EXPECT_TRUE(b > a);
    EXPECT_TRUE(a <= c);
    EXPECT_TRUE(a >= c);
    EXPECT_TRUE(a <= b);
}

TEST(SliceTest, StartsWith) {
    Slice s("hello world");
    EXPECT_TRUE(s.StartsWith(Slice("hello")));
    EXPECT_TRUE(s.StartsWith(Slice("")));
    EXPECT_TRUE(s.StartsWith(s));
    EXPECT_FALSE(s.StartsWith(Slice("world")));
}

TEST(SliceTest, EmptySlice) {
    Slice empty("");
    Slice also_empty;
    EXPECT_EQ(empty.Compare(also_empty), 0);
    EXPECT_TRUE(empty == also_empty);
}

TEST(SliceTest, BinaryData) {
    std::string data("\x00\x01\x02\x03", 4);
    Slice s(data);
    EXPECT_EQ(s.size(), 4u);
    EXPECT_EQ(s[0], '\x00');
    EXPECT_EQ(s[3], '\x03');
}

}  // namespace zephyrkv
