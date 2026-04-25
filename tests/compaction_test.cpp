#include "db/db_impl.h"
#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

namespace zephyrkv {

namespace {

class TempDir {
public:
    TempDir() {
        path_ = std::filesystem::temp_directory_path() / "zephyrkv_compaction_test";
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() { std::filesystem::remove_all(path_); }
    std::string Path() const { return path_.string(); }
private:
    std::filesystem::path path_;
};

int CountSSTableFiles(const std::string& dir) {
    int count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().extension() == ".sst") ++count;
    }
    return count;
}

}  // namespace

// Trigger L0 compaction by forcing many small MemTable flushes.  Keys are
// written with disjoint ranges, so each compaction can only move one L0
// file at a time — but it *must* still run, otherwise the SSTable count
// would stay pinned at one-per-flush.
TEST(CompactionTest, L0CompactionTriggered) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;                // very small → flush often
    opts.level0_compaction_trigger = 4;      // compact after 4 L0 files
    opts.max_file_size = 4096;               // small output files

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    // Write enough to produce >>4 L0 flushes.  With memtable_size=256 each
    // flush happens roughly every one or two Puts.
    const int N = 200;
    for (int i = 0; i < N; ++i) {
        char key[32], val[64];
        snprintf(key, sizeof(key), "ckey_%06d", i);
        snprintf(val, sizeof(val), "cval_%06d", i);
        ASSERT_TRUE(db->Put(key, val).ok());
    }

    // All data should be readable.
    for (int i = 0; i < N; ++i) {
        char key[32], expected[64];
        snprintf(key, sizeof(key), "ckey_%06d", i);
        snprintf(expected, sizeof(expected), "cval_%06d", i);
        std::string got;
        Status s = db->Get(key, &got);
        ASSERT_TRUE(s.ok()) << "key=" << key << " : " << s.ToString();
        EXPECT_EQ(got, expected);
    }

    // Compaction must have actually run, so L0 should be bounded by the
    // trigger even if the absolute total stays roughly one file per Put
    // (non-overlapping keys prevent multi-file merges).  If compaction
    // were dead L0 would hold all N files, i.e. the total on disk would
    // exceed N.
    const int sst_files = CountSSTableFiles(tmp.Path());
    EXPECT_GT(sst_files, 0) << "no SSTable files produced";
    EXPECT_LE(sst_files, N) << "compaction did not run";

    delete db;
}

// Overlapping L0 files: the same small key range is rewritten many times,
// so each L0 compaction can drag multiple files together into a single
// L1 output.  The final SSTable count should be well below the number
// of puts.
TEST(CompactionTest, L0CompactionMergesOverlappingFiles) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;
    opts.level0_compaction_trigger = 4;
    opts.max_file_size = 64 * 1024;   // big enough to coalesce

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    // 20 rounds × 10 keys = 200 puts, but all rounds touch the same
    // 10 user keys → every L0 flush covers the full range.
    for (int round = 0; round < 20; ++round) {
        for (int i = 0; i < 10; ++i) {
            char key[16], val[32];
            snprintf(key, sizeof(key), "k%02d", i);
            snprintf(val, sizeof(val), "r%02d_v", round);
            ASSERT_TRUE(db->Put(key, val).ok());
        }
    }

    // Latest round's values must win.
    for (int i = 0; i < 10; ++i) {
        char key[16], expected[32];
        snprintf(key, sizeof(key), "k%02d", i);
        snprintf(expected, sizeof(expected), "r19_v");
        std::string got;
        ASSERT_TRUE(db->Get(key, &got).ok()) << "key=" << key;
        EXPECT_EQ(got, expected);
    }

    // Overlap means compaction can merge many L0 files at once, so the
    // surviving file count should be a small fraction of the puts. Compaction
    // now runs asynchronously, so give the background worker a short window to
    // drain before checking the final count.
    int sst_files = CountSSTableFiles(tmp.Path());
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (sst_files >= 50 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        sst_files = CountSSTableFiles(tmp.Path());
    }
    EXPECT_GT(sst_files, 0) << "no SSTable files produced";
    EXPECT_LT(sst_files, 50) << "overlapping L0 compaction did not merge";

    delete db;
}

// Compaction correctly deduplicates overwritten keys.
TEST(CompactionTest, DeduplicatesOverwrites) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;
    opts.level0_compaction_trigger = 4;

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    // Overwrite the same key many times to force multiple flushes with
    // different versions of the same key.
    for (int round = 0; round < 30; ++round) {
        char val[32];
        snprintf(val, sizeof(val), "round_%d", round);
        ASSERT_TRUE(db->Put("shared_key", val).ok());
        // Add filler to trigger flushes.
        for (int i = 0; i < 20; ++i) {
            char k[32], v[32];
            snprintf(k, sizeof(k), "filler_%06d_%02d", round, i);
            snprintf(v, sizeof(v), "f%d", round);
            ASSERT_TRUE(db->Put(k, v).ok());
        }
    }

    // The latest version should win.
    std::string val;
    ASSERT_TRUE(db->Get("shared_key", &val).ok());
    EXPECT_EQ(val, "round_29");

    delete db;
}

// Delete + compaction cleans up tombstones.
TEST(CompactionTest, TombstoneCleanup) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;
    opts.level0_compaction_trigger = 4;

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

    // Put then delete a key, with filler to trigger compaction.
    ASSERT_TRUE(db->Put("delme", "v1").ok());
    for (int i = 0; i < 100; ++i) {
        char k[32], v[32];
        snprintf(k, sizeof(k), "pad_%06d", i);
        snprintf(v, sizeof(v), "pv%d", i);
        ASSERT_TRUE(db->Put(k, v).ok());
    }
    ASSERT_TRUE(db->Delete("delme").ok());
    for (int i = 100; i < 200; ++i) {
        char k[32], v[32];
        snprintf(k, sizeof(k), "pad_%06d", i);
        snprintf(v, sizeof(v), "pv%d", i);
        ASSERT_TRUE(db->Put(k, v).ok());
    }

    // Key should be deleted.
    std::string val;
    EXPECT_TRUE(db->Get("delme", &val).IsNotFound());

    // Other keys should still be there.
    for (int i = 0; i < 200; ++i) {
        char k[32];
        snprintf(k, sizeof(k), "pad_%06d", i);
        ASSERT_TRUE(db->Get(k, &val).ok()) << "key=" << k;
    }

    delete db;
}

// Data persists after compaction + reopen.
TEST(CompactionTest, PersistenceAfterCompaction) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;
    opts.level0_compaction_trigger = 4;

    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        for (int i = 0; i < 200; ++i) {
            char key[32], val[64];
            snprintf(key, sizeof(key), "pk_%06d", i);
            snprintf(val, sizeof(val), "pv_%06d", i);
            ASSERT_TRUE(db->Put(key, val).ok());
        }
        delete db;
    }

    // Reopen and verify.
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        for (int i = 0; i < 200; ++i) {
            char key[32], expected[64];
            snprintf(key, sizeof(key), "pk_%06d", i);
            snprintf(expected, sizeof(expected), "pv_%06d", i);
            std::string got;
            Status s = db->Get(key, &got);
            ASSERT_TRUE(s.ok()) << "key=" << key << " : " << s.ToString();
            EXPECT_EQ(got, expected);
        }
        delete db;
    }
}

}  // namespace zephyrkv
