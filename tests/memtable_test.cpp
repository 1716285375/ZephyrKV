#include "memtable/memtable.h"
#include <gtest/gtest.h>
#include <string>

namespace zephyrkv {

// ---------- InternalKey encoding ----------

TEST(InternalKeyTest, BuildAndExtract) {
    auto ik = BuildInternalKey("hello", 42, kTypeValue);
    EXPECT_EQ(ExtractUserKey(ik), "hello");
    EXPECT_EQ(ExtractSequence(ik), 42u);
    EXPECT_EQ(ExtractValueType(ik), kTypeValue);
}

TEST(InternalKeyTest, DeletionType) {
    auto ik = BuildInternalKey("key", 7, kTypeDeletion);
    EXPECT_EQ(ExtractUserKey(ik), "key");
    EXPECT_EQ(ExtractSequence(ik), 7u);
    EXPECT_EQ(ExtractValueType(ik), kTypeDeletion);
}

TEST(InternalKeyTest, OrderingSameUserKey) {
    // For the same user_key, higher sequence sorts first via comparator.
    auto ik_new = BuildInternalKey("abc", 100, kTypeValue);
    auto ik_old = BuildInternalKey("abc", 1, kTypeValue);
    EXPECT_LT(InternalKeyCompare(ik_new, ik_old), 0)
        << "higher sequence should sort before lower sequence";
    EXPECT_GT(InternalKeyCompare(ik_old, ik_new), 0);
}

TEST(InternalKeyTest, OrderingDifferentUserKeys) {
    auto ik_a = BuildInternalKey("aaa", 1, kTypeValue);
    auto ik_b = BuildInternalKey("bbb", 100, kTypeValue);
    EXPECT_LT(InternalKeyCompare(ik_a, ik_b), 0)
        << "user_key 'aaa' should sort before 'bbb'";
}

// ---------- MemTable ----------

TEST(MemTableTest, PutAndGet) {
    MemTable mt;
    mt.Put("key1", "value1", 1);
    mt.Put("key2", "value2", 2);

    std::string val;
    EXPECT_TRUE(mt.Get("key1", &val).ok());
    EXPECT_EQ(val, "value1");

    EXPECT_TRUE(mt.Get("key2", &val).ok());
    EXPECT_EQ(val, "value2");
}

TEST(MemTableTest, GetNotFound) {
    MemTable mt;
    std::string val;
    EXPECT_TRUE(mt.Get("missing", &val).IsNotFound());
}

TEST(MemTableTest, UpdateReturnsNewest) {
    MemTable mt;
    mt.Put("key", "v1", 1);
    mt.Put("key", "v2", 2);
    mt.Put("key", "v3", 3);

    std::string val;
    EXPECT_TRUE(mt.Get("key", &val).ok());
    EXPECT_EQ(val, "v3");
}

TEST(MemTableTest, DeleteThenGet) {
    MemTable mt;
    mt.Put("key", "val", 1);
    mt.Delete("key", 2);

    std::string val;
    Status s = mt.Get("key", &val);
    EXPECT_TRUE(s.IsNotFound());
}

TEST(MemTableTest, DeleteThenPut) {
    MemTable mt;
    mt.Put("key", "v1", 1);
    mt.Delete("key", 2);
    mt.Put("key", "v2", 3);

    std::string val;
    EXPECT_TRUE(mt.Get("key", &val).ok());
    EXPECT_EQ(val, "v2");
}

TEST(MemTableTest, MultipleKeys) {
    MemTable mt;
    for (int i = 0; i < 100; ++i) {
        mt.Put("key" + std::to_string(i), "val" + std::to_string(i), i + 1);
    }

    for (int i = 0; i < 100; ++i) {
        std::string val;
        ASSERT_TRUE(mt.Get("key" + std::to_string(i), &val).ok());
        EXPECT_EQ(val, "val" + std::to_string(i));
    }
}

TEST(MemTableTest, IsFull) {
    MemTable mt;
    // Use a large enough threshold that the initial overhead doesn't trigger it.
    size_t threshold = 64 * 1024;  // 64 KB
    EXPECT_FALSE(mt.IsFull(threshold));

    // Insert enough data to exceed the threshold.
    for (int i = 0; i < 500; ++i) {
        mt.Put("k" + std::to_string(i), std::string(200, 'x'), i + 1);
    }
    EXPECT_TRUE(mt.IsFull(threshold));
}

TEST(MemTableTest, IteratorOrdering) {
    MemTable mt;
    mt.Put("cherry", "c", 1);
    mt.Put("apple", "a", 2);
    mt.Put("banana", "b", 3);

    auto it = mt.NewIterator();
    it.SeekToFirst();

    // Internal keys should be ordered by user_key ascending.
    std::string prev_user;
    int count = 0;
    while (it.Valid()) {
        std::string uk = ExtractUserKey(it.key());
        if (count > 0) {
            EXPECT_LT(prev_user, uk) << "Keys not in order at pos " << count;
        }
        prev_user = uk;
        it.Next();
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST(MemTableTest, IteratorWithDuplicateKeys) {
    MemTable mt;
    mt.Put("key", "v1", 1);
    mt.Put("key", "v2", 2);
    mt.Delete("key", 3);

    auto it = mt.NewIterator();
    it.SeekToFirst();

    // Should see 3 entries, newest (highest seq) first for same user_key.
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(ExtractUserKey(it.key()), "key");
    EXPECT_EQ(ExtractSequence(it.key()), 3u);  // delete tombstone
    EXPECT_EQ(ExtractValueType(it.key()), kTypeDeletion);

    it.Next();
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(ExtractSequence(it.key()), 2u);

    it.Next();
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(ExtractSequence(it.key()), 1u);

    it.Next();
    EXPECT_FALSE(it.Valid());
}

}  // namespace zephyrkv
