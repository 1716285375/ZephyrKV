#include "db/db_impl.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <string>
#include <vector>

namespace zephyrkv {

namespace {

class TempDir {
public:
    TempDir() {
        path_ = std::filesystem::temp_directory_path() / "zephyrkv_db_test";
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() { std::filesystem::remove_all(path_); }
    std::string Path() const { return path_.string(); }
private:
    std::filesystem::path path_;
};

}  // namespace

// ---------- Basic Open/Put/Get ----------

TEST(DBTest, OpenAndClose) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    DBImpl* db = nullptr;
    Status s = DBImpl::Open(opts, &db);
    ASSERT_TRUE(s.ok()) << s.ToString();
    ASSERT_NE(db, nullptr);
    delete db;
}

TEST(DBTest, PutAndGet) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    ASSERT_TRUE(db->Put("key1", "value1").ok());
    ASSERT_TRUE(db->Put("key2", "value2").ok());
    ASSERT_TRUE(db->Put("key3", "value3").ok());

    std::string val;
    ASSERT_TRUE(db->Get("key1", &val).ok());
    EXPECT_EQ(val, "value1");

    ASSERT_TRUE(db->Get("key2", &val).ok());
    EXPECT_EQ(val, "value2");

    ASSERT_TRUE(db->Get("key3", &val).ok());
    EXPECT_EQ(val, "value3");

    // Non-existent key.
    EXPECT_TRUE(db->Get("missing", &val).IsNotFound());

    delete db;
}

TEST(DBTest, Overwrite) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    ASSERT_TRUE(db->Put("key", "v1").ok());
    std::string val;
    ASSERT_TRUE(db->Get("key", &val).ok());
    EXPECT_EQ(val, "v1");

    // Overwrite the same key.
    ASSERT_TRUE(db->Put("key", "v2").ok());
    ASSERT_TRUE(db->Get("key", &val).ok());
    EXPECT_EQ(val, "v2");

    delete db;
}

// ---------- Delete ----------

TEST(DBTest, Delete) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    ASSERT_TRUE(db->Put("k1", "v1").ok());
    ASSERT_TRUE(db->Delete("k1").ok());

    std::string val;
    EXPECT_TRUE(db->Get("k1", &val).IsNotFound());

    // Delete a non-existent key (should not error).
    ASSERT_TRUE(db->Delete("no_such_key").ok());

    delete db;
}

// ---------- MemTable Flush to SSTable ----------

TEST(DBTest, FlushToSSTable) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 512;  // Very small → forces flush quickly

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    // Write enough data to trigger at least one flush.
    const int N = 100;
    for (int i = 0; i < N; ++i) {
        char key[32], val[64];
        snprintf(key, sizeof(key), "flush_key_%06d", i);
        snprintf(val, sizeof(val), "flush_value_%06d", i);
        Status s = db->Put(key, val);
        ASSERT_TRUE(s.ok()) << "Put failed at i=" << i << ": " << s.ToString();
    }

    // Verify all data is readable (from MemTable or SSTable).
    for (int i = 0; i < N; ++i) {
        char key[32], expected_val[64];
        snprintf(key, sizeof(key), "flush_key_%06d", i);
        snprintf(expected_val, sizeof(expected_val), "flush_value_%06d", i);
        std::string got;
        Status s = db->Get(key, &got);
        ASSERT_TRUE(s.ok()) << "Get failed for key=" << key << ": " << s.ToString();
        EXPECT_EQ(got, expected_val);
    }

    // Check that .sst files were created on disk.
    int sst_count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(tmp.Path())) {
        if (entry.path().extension() == ".sst") ++sst_count;
    }
    EXPECT_GT(sst_count, 0) << "Expected at least one SSTable to be flushed";

    delete db;
}

// ---------- Persistence (WAL Recovery) ----------

TEST(DBTest, WALRecovery) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    // First session: write data.
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        ASSERT_TRUE(db->Put("persist_a", "alpha").ok());
        ASSERT_TRUE(db->Put("persist_b", "beta").ok());
        ASSERT_TRUE(db->Put("persist_c", "gamma").ok());
        delete db;
    }

    // Second session: reopen and read.
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

        std::string val;
        ASSERT_TRUE(db->Get("persist_a", &val).ok());
        EXPECT_EQ(val, "alpha");

        ASSERT_TRUE(db->Get("persist_b", &val).ok());
        EXPECT_EQ(val, "beta");

        ASSERT_TRUE(db->Get("persist_c", &val).ok());
        EXPECT_EQ(val, "gamma");

        delete db;
    }
}

// ---------- Persistence across flush ----------

TEST(DBTest, PersistenceAcrossFlush) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;  // Tiny → force flush

    // First session: write enough to flush to SSTable.
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        for (int i = 0; i < 50; ++i) {
            char key[32], val[64];
            snprintf(key, sizeof(key), "pf_%06d", i);
            snprintf(val, sizeof(val), "val_%06d", i);
            ASSERT_TRUE(db->Put(key, val).ok());
        }
        delete db;
    }

    // Second session: verify data survives via SSTable + WAL recovery.
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        for (int i = 0; i < 50; ++i) {
            char key[32], expected[64];
            snprintf(key, sizeof(key), "pf_%06d", i);
            snprintf(expected, sizeof(expected), "val_%06d", i);
            std::string got;
            Status s = db->Get(key, &got);
            ASSERT_TRUE(s.ok()) << "key=" << key << " : " << s.ToString();
            EXPECT_EQ(got, expected);
        }
        delete db;
    }
}

// ---------- MANIFEST recovery ----------

TEST(DBTest, ManifestRecovery) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    // Verify CURRENT and MANIFEST files are created.
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        ASSERT_TRUE(db->Put("mk", "mv").ok());
        delete db;
    }

    EXPECT_TRUE(std::filesystem::exists(tmp.Path() + "/CURRENT"));
    EXPECT_TRUE(std::filesystem::exists(tmp.Path() + "/MANIFEST"));
}

// ---------- Many keys ----------

TEST(DBTest, ManyKeys) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 1024;

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    const int N = 500;
    for (int i = 0; i < N; ++i) {
        char key[32], val[64];
        snprintf(key, sizeof(key), "many_%06d", i);
        snprintf(val, sizeof(val), "data_%06d", i);
        ASSERT_TRUE(db->Put(key, val).ok());
    }

    for (int i = 0; i < N; ++i) {
        char key[32], expected[64];
        snprintf(key, sizeof(key), "many_%06d", i);
        snprintf(expected, sizeof(expected), "data_%06d", i);
        std::string got;
        ASSERT_TRUE(db->Get(key, &got).ok()) << "key=" << key;
        EXPECT_EQ(got, expected);
    }

    delete db;
}

// ---------- Version Edit encode/decode roundtrip ----------

TEST(DBTest, VersionEditRoundTrip) {
    VersionEdit edit;
    edit.SetNextFileNumber(42);
    edit.SetLastSequence(100);
    edit.SetLogNumber(7);

    FileMetaData meta;
    meta.file_number = 10;
    meta.file_size = 2048;
    meta.smallest_key = "aaa";
    meta.largest_key = "zzz";
    edit.AddFile(0, meta);
    edit.RemoveFile(1, 5);

    std::string encoded = edit.EncodeTo();
    VersionEdit decoded;
    Status s = decoded.DecodeFrom(encoded);
    ASSERT_TRUE(s.ok()) << s.ToString();

    EXPECT_TRUE(decoded.has_next_file_number);
    EXPECT_EQ(decoded.next_file_number, 42u);
    EXPECT_TRUE(decoded.has_last_sequence);
    EXPECT_EQ(decoded.last_sequence, 100u);
    EXPECT_TRUE(decoded.has_log_number);
    EXPECT_EQ(decoded.log_number, 7u);
    ASSERT_EQ(decoded.new_files.size(), 1u);
    EXPECT_EQ(decoded.new_files[0].level, 0);
    EXPECT_EQ(decoded.new_files[0].meta.file_number, 10u);
    EXPECT_EQ(decoded.new_files[0].meta.file_size, 2048u);
    EXPECT_EQ(decoded.new_files[0].meta.smallest_key, "aaa");
    EXPECT_EQ(decoded.new_files[0].meta.largest_key, "zzz");
    ASSERT_EQ(decoded.deleted_files.size(), 1u);
    EXPECT_EQ(decoded.deleted_files[0].level, 1);
    EXPECT_EQ(decoded.deleted_files[0].file_number, 5u);
}

// ---------- Version Apply ----------

TEST(DBTest, VersionApply) {
    Version ver;

    // Add two L0 files.
    VersionEdit e1;
    FileMetaData m1;
    m1.file_number = 3; m1.file_size = 100;
    m1.smallest_key = "a"; m1.largest_key = "m";
    e1.AddFile(0, m1);

    FileMetaData m2;
    m2.file_number = 5; m2.file_size = 200;
    m2.smallest_key = "d"; m2.largest_key = "z";
    e1.AddFile(0, m2);

    ver.Apply(e1);
    ASSERT_EQ(ver.GetFiles(0).size(), 2u);
    // L0 sorted by file_number descending (newest first).
    EXPECT_EQ(ver.GetFiles(0)[0].file_number, 5u);
    EXPECT_EQ(ver.GetFiles(0)[1].file_number, 3u);

    // Remove one file.
    VersionEdit e2;
    e2.RemoveFile(0, 3);
    ver.Apply(e2);
    ASSERT_EQ(ver.GetFiles(0).size(), 1u);
    EXPECT_EQ(ver.GetFiles(0)[0].file_number, 5u);
}

}  // namespace zephyrkv
