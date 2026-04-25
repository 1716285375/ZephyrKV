#include "lsm/status.h"
#include <gtest/gtest.h>

namespace zephyrkv {

TEST(StatusTest, OKStatus) {
    Status s = Status::OK();
    EXPECT_TRUE(s.ok());
    EXPECT_FALSE(s.IsNotFound());
    EXPECT_FALSE(s.IsCorruption());
    EXPECT_FALSE(s.IsIOError());
    EXPECT_EQ(s.ToString(), "OK");
}

TEST(StatusTest, NotFound) {
    Status s = Status::NotFound("key missing");
    EXPECT_FALSE(s.ok());
    EXPECT_TRUE(s.IsNotFound());
    EXPECT_EQ(s.ToString(), "NotFound: key missing");
}

TEST(StatusTest, Corruption) {
    Status s = Status::Corruption("bad crc");
    EXPECT_FALSE(s.ok());
    EXPECT_TRUE(s.IsCorruption());
    EXPECT_EQ(s.ToString(), "Corruption: bad crc");
}

TEST(StatusTest, IOError) {
    Status s = Status::IOError("disk full");
    EXPECT_FALSE(s.ok());
    EXPECT_TRUE(s.IsIOError());
    EXPECT_EQ(s.ToString(), "IOError: disk full");
}

TEST(StatusTest, CopySemantics) {
    Status a = Status::NotFound("x");
    Status b = a;
    EXPECT_TRUE(b.IsNotFound());
    EXPECT_EQ(b.ToString(), "NotFound: x");
}

TEST(StatusTest, MoveSemantics) {
    Status a = Status::IOError("write failed");
    Status b = std::move(a);
    EXPECT_TRUE(b.IsIOError());
    EXPECT_EQ(b.ToString(), "IOError: write failed");
}

TEST(StatusTest, DefaultIsOK) {
    Status s;
    EXPECT_TRUE(s.ok());
}

}  // namespace zephyrkv
