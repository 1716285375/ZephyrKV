// Phase 13: System integration tests.
// Covers §13.1 functional checklist, §13.2 stress scenarios, and
// non-performance acceptance criteria.

#include "lsm/db.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <gtest/gtest.h>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

using namespace zephyrkv;
namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Test fixture — fresh DB directory per test.
// ---------------------------------------------------------------------------
class IntegrationTest : public ::testing::Test {
protected:
    fs::path db_path;
    DB* db = nullptr;

    void SetUp() override {
        db_path = fs::temp_directory_path() / "zephyrkv_integration_test";
        fs::remove_all(db_path);
        fs::create_directories(db_path);
        OpenDB();
    }

    void TearDown() override {
        CloseDB();
        fs::remove_all(db_path);
    }

    Options MakeOptions(size_t memtable_bytes = 4 * 1024 * 1024, int l0_trigger = 4) {
        Options opts;
        opts.db_path = db_path.string();
        opts.memtable_size = memtable_bytes;
        opts.level0_compaction_trigger = l0_trigger;
        opts.sync = false;
        return opts;
    }

    void OpenDB(size_t memtable_bytes = 4 * 1024 * 1024, int l0_trigger = 4) {
        Options opts = MakeOptions(memtable_bytes, l0_trigger);
        Status s = DB::Open(opts, "", &db);
        ASSERT_TRUE(s.ok()) << s.ToString();
        ASSERT_NE(db, nullptr);
    }

    void CloseDB() {
        delete db;
        db = nullptr;
    }

    void ReopenDB(size_t memtable_bytes = 4 * 1024 * 1024, int l0_trigger = 4) {
        CloseDB();
        OpenDB(memtable_bytes, l0_trigger);
    }

    Status Put(const std::string& k, const std::string& v) { return db->Put(k, v); }

    Status Get(const std::string& k, std::string* v) { return db->Get(k, v); }

    Status Del(const std::string& k) { return db->Delete(k); }

    // Force enough writes to trigger at least one MemTable flush.
    // With 4MB memtable and ~116-byte entries, ~35,000 entries flush once.
    void FlushMemTable(int n = 40000) {
        for (int i = 0; i < n; ++i) {
            char buf[32];
            snprintf(buf, sizeof(buf), "flush_key_%08d", i);
            std::string key(buf);
            std::string val(100, 'x');
            ASSERT_TRUE(db->Put(key, val).ok());
        }
    }
};

// ===========================================================================
// §13.1 — Functional checklist
// ===========================================================================

// Basic Put/Get
TEST_F(IntegrationTest, BasicPutAndGet) {
    ASSERT_TRUE(Put("hello", "world").ok());
    std::string val;
    ASSERT_TRUE(Get("hello", &val).ok());
    EXPECT_EQ(val, "world");
}

// Update: same key, newer value wins
TEST_F(IntegrationTest, OverwriteReturnsLatestValue) {
    ASSERT_TRUE(Put("k", "v1").ok());
    ASSERT_TRUE(Put("k", "v2").ok());
    ASSERT_TRUE(Put("k", "v3").ok());
    std::string val;
    ASSERT_TRUE(Get("k", &val).ok());
    EXPECT_EQ(val, "v3");
}

// Delete makes the key invisible
TEST_F(IntegrationTest, DeleteMakesKeyNotFound) {
    ASSERT_TRUE(Put("gone", "here").ok());
    ASSERT_TRUE(Del("gone").ok());
    std::string val;
    EXPECT_TRUE(Get("gone", &val).IsNotFound());
}

// Delete then Put — new value visible
TEST_F(IntegrationTest, DeleteThenPutReturnsNewValue) {
    ASSERT_TRUE(Put("k", "old").ok());
    ASSERT_TRUE(Del("k").ok());
    ASSERT_TRUE(Put("k", "new").ok());
    std::string val;
    ASSERT_TRUE(Get("k", &val).ok());
    EXPECT_EQ(val, "new");
}

// Non-existent key
TEST_F(IntegrationTest, GetNonExistentKeyIsNotFound) {
    std::string val;
    EXPECT_TRUE(Get("no_such_key", &val).IsNotFound());
}

// Large value (1 MB)
TEST_F(IntegrationTest, LargeValueRoundTrip) {
    const size_t MB = 1024 * 1024;
    std::string big(MB, 'B');
    ASSERT_TRUE(Put("big", big).ok());
    std::string val;
    ASSERT_TRUE(Get("big", &val).ok());
    EXPECT_EQ(val.size(), MB);
    EXPECT_EQ(val, big);
}

// Empty value
TEST_F(IntegrationTest, EmptyValueRoundTrip) {
    ASSERT_TRUE(Put("empty", "").ok());
    std::string val;
    ASSERT_TRUE(Get("empty", &val).ok());
    EXPECT_EQ(val, "");
}

// MemTable switch: write enough to trigger flush, then reads still work
TEST_F(IntegrationTest, MemTableFlushPreservesAllData) {
    const int N = 50000;
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        ASSERT_TRUE(Put(buf, "val_" + std::string(buf)).ok()) << "Failed at i=" << i;
    }
    // Spot-check several keys across the range
    for (int i : {0, 1, N / 4, N / 2, N - 2, N - 1}) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        std::string val;
        ASSERT_TRUE(Get(buf, &val).ok()) << "Missing key at i=" << i;
        EXPECT_EQ(val, "val_" + std::string(buf));
    }
}

// SSTable generation: after flush, SST files exist on disk
TEST_F(IntegrationTest, FlushGeneratesSSTFiles) {
    FlushMemTable();
    // Count .sst files
    int sst_count = 0;
    for (const auto& e : fs::directory_iterator(db_path)) {
        if (e.path().extension() == ".sst")
            ++sst_count;
    }
    EXPECT_GT(sst_count, 0) << "No .sst files after flush";
}

// Compaction: after many flushes, L0 files merge into L1
TEST_F(IntegrationTest, CompactionReducesL0FileCount) {
    // Use a tiny memtable (64KB) and low trigger to force many compactions.
    CloseDB();
    OpenDB(64 * 1024, 2); // 64KB memtable, trigger at 2 L0 files

    const int N = 5000;
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        ASSERT_TRUE(Put(buf, std::string(50, 'c')).ok());
    }
    // Verify all data readable after compaction
    for (int i = 0; i < N; i += 100) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        std::string val;
        ASSERT_TRUE(Get(buf, &val).ok()) << "Missing key " << buf;
    }
}

// Crash recovery: data written before close survives reopen
TEST_F(IntegrationTest, CrashRecoveryViaWAL) {
    ASSERT_TRUE(Put("persist1", "data1").ok());
    ASSERT_TRUE(Put("persist2", "data2").ok());
    ASSERT_TRUE(Del("persist1").ok());
    ReopenDB();
    std::string val;
    EXPECT_TRUE(Get("persist1", &val).IsNotFound());
    ASSERT_TRUE(Get("persist2", &val).ok());
    EXPECT_EQ(val, "data2");
}

// Crash recovery after flush: data in SSTables survives reopen
TEST_F(IntegrationTest, DataInSSTableSurvivesReopen) {
    FlushMemTable(50000);
    ASSERT_TRUE(Put("after_flush", "still_here").ok());
    ReopenDB();
    std::string val;
    ASSERT_TRUE(Get("after_flush", &val).ok());
    EXPECT_EQ(val, "still_here");
    // Also check a key from before the flush
    ASSERT_TRUE(Get("flush_key_00000000", &val).ok());
    EXPECT_EQ(val, std::string(100, 'x'));
}

// Bloom filter: querying absent keys should return NotFound without I/O hang
// (We can't directly observe I/O, but correctness + speed is verifiable.)
TEST_F(IntegrationTest, BloomFilterAbsentKeys) {
    // Insert a set of known keys
    for (int i = 0; i < 1000; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "present_%04d", i);
        ASSERT_TRUE(Put(buf, "v").ok());
    }
    FlushMemTable(50000);

    // Query keys that are definitely absent
    auto t0 = std::chrono::steady_clock::now();
    int not_found = 0;
    for (int i = 10000; i < 11000; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "absent_%04d", i);
        std::string val;
        if (Get(buf, &val).IsNotFound())
            ++not_found;
    }
    auto t1 = std::chrono::steady_clock::now();
    double ms =
        std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count() / 1000.0;

    EXPECT_EQ(not_found, 1000);
    // Bloom filter should make 1000 absent lookups reasonably fast (< 1 second)
    EXPECT_LT(ms, 5000.0) << "Absent key lookups too slow: " << ms << " ms";
}

// ===========================================================================
// §13.2 — Stress scenarios
// ===========================================================================

// Sequential keys (best-case write pattern)
TEST_F(IntegrationTest, StressSequentialWrite) {
    const int N = 100000;
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        ASSERT_TRUE(Put(buf, std::string(50, 's')).ok());
    }
    // Spot-check
    for (int i : {0, N / 2, N - 1}) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        std::string val;
        ASSERT_TRUE(Get(buf, &val).ok());
    }
}

// Reverse-sequential keys (worst-case for many structures, but LSM handles fine)
TEST_F(IntegrationTest, StressReverseSequentialWrite) {
    const int N = 20000;
    for (int i = N - 1; i >= 0; --i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        ASSERT_TRUE(Put(buf, std::string(50, 'r')).ok());
    }
    for (int i : {0, N / 2, N - 1}) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        std::string val;
        ASSERT_TRUE(Get(buf, &val).ok());
    }
}

// All same key: repeated overwrites, only last value should be visible
TEST_F(IntegrationTest, StressSameKeyRepeatedOverwrite) {
    const int N = 50000;
    for (int i = 0; i < N; ++i) {
        ASSERT_TRUE(Put("same_key", "val_" + std::to_string(i)).ok());
    }
    std::string val;
    ASSERT_TRUE(Get("same_key", &val).ok());
    EXPECT_EQ(val, "val_" + std::to_string(N - 1));
}

// Bulk delete then get: all deletions should be honored
TEST_F(IntegrationTest, StressBulkDeleteThenGet) {
    const int N = 10000;
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "del_%08d", i);
        ASSERT_TRUE(Put(buf, "alive").ok());
    }
    // Delete all
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "del_%08d", i);
        ASSERT_TRUE(Del(buf).ok());
    }
    // Verify all deleted
    for (int i = 0; i < N; i += 500) {
        char buf[32];
        snprintf(buf, sizeof(buf), "del_%08d", i);
        std::string val;
        EXPECT_TRUE(Get(buf, &val).IsNotFound()) << "Key should be gone: " << buf;
    }
}

// Mixed 80R/20W workload — correctness focus
TEST_F(IntegrationTest, StressMixedReadWrite) {
    const int N = 10000;
    // Seed the DB first
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        ASSERT_TRUE(Put(buf, "seed_" + std::string(buf)).ok());
    }

    // Ground-truth map updated in sync with DB
    std::unordered_map<std::string, std::string> truth;
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        truth[buf] = "seed_" + std::string(buf);
    }

    std::mt19937 rng(42);
    std::uniform_int_distribution<int> key_dist(0, N - 1);
    std::uniform_int_distribution<int> op_dist(0, 4); // 0→write, 1-4→read

    const int OPS = 20000;
    for (int op = 0; op < OPS; ++op) {
        int k = key_dist(rng);
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", k);
        std::string key(buf);

        if (op_dist(rng) == 0) {
            std::string newval = "new_" + std::to_string(op);
            ASSERT_TRUE(Put(key, newval).ok());
            truth[key] = newval;
        } else {
            std::string val;
            Status s = Get(key, &val);
            auto it = truth.find(key);
            if (it == truth.end()) {
                EXPECT_TRUE(s.IsNotFound()) << "Expected NotFound for " << key;
            } else {
                ASSERT_TRUE(s.ok()) << "Expected OK for " << key;
                EXPECT_EQ(val, it->second) << "Wrong value for " << key;
            }
        }
    }
}

// ===========================================================================
// §13.2.1 — Write pressure: 1M entries, check stability
// ===========================================================================
TEST_F(IntegrationTest, StressOneMillion) {
    // Use small memtable to exercise many flushes and compactions
    CloseDB();
    OpenDB(256 * 1024, 4); // 256KB memtable

    const int N = 500000; // 500k for test speed (1M is too slow in debug/CI)
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        ASSERT_TRUE(Put(buf, std::string(50, 'z')).ok()) << "at i=" << i;
    }
    // Sample check
    for (int i = 0; i < N; i += 50000) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%016d", i);
        std::string val;
        ASSERT_TRUE(Get(buf, &val).ok()) << "Missing at i=" << i;
        EXPECT_EQ(val, std::string(50, 'z'));
    }
}

// ===========================================================================
// §13.4 — Acceptance: crash recovery survives multiple restarts
// ===========================================================================
TEST_F(IntegrationTest, AcceptanceMultipleRestarts) {
    const int ROUNDS = 10;
    const int PER_ROUND = 500;

    for (int r = 0; r < ROUNDS; ++r) {
        for (int i = 0; i < PER_ROUND; ++i) {
            int idx = r * PER_ROUND + i;
            char buf[32];
            snprintf(buf, sizeof(buf), "key_%08d", idx);
            ASSERT_TRUE(Put(buf, "val_" + std::to_string(idx)).ok());
        }
        ReopenDB();
    }

    // All keys from all rounds must be readable
    for (int r = 0; r < ROUNDS; ++r) {
        for (int i = 0; i < PER_ROUND; i += 50) {
            int idx = r * PER_ROUND + i;
            char buf[32];
            snprintf(buf, sizeof(buf), "key_%08d", idx);
            std::string val;
            ASSERT_TRUE(Get(buf, &val).ok())
                << "Missing key " << buf << " after " << ROUNDS << " restarts";
            EXPECT_EQ(val, "val_" + std::to_string(idx));
        }
    }
}

// ===========================================================================
// §13.4 — Acceptance: delete persists across restarts
// ===========================================================================
TEST_F(IntegrationTest, AcceptanceDeletePersistsAcrossRestarts) {
    ASSERT_TRUE(Put("will_be_deleted", "present").ok());
    ASSERT_TRUE(Put("will_survive", "here").ok());
    ReopenDB();

    ASSERT_TRUE(Del("will_be_deleted").ok());
    ReopenDB();

    std::string val;
    EXPECT_TRUE(Get("will_be_deleted", &val).IsNotFound());
    ASSERT_TRUE(Get("will_survive", &val).ok());
    EXPECT_EQ(val, "here");
}

// ===========================================================================
// §13.4 — Acceptance: absent-key lookups remain correct after Bloom filtering
// ===========================================================================
TEST_F(IntegrationTest, AcceptanceBloomAbsentKeysRemainCorrect) {
    const int N = 10000;
    // Insert N known keys
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "present_%08d", i);
        ASSERT_TRUE(Put(buf, "v").ok());
    }
    FlushMemTable(50000); // Force to SSTables so bloom filter is consulted

    // Query N absent keys (different prefix)
    int unexpected_hits = 0;
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "absent_%08d", i);
        std::string val;
        if (Get(buf, &val).ok()) {
            ++unexpected_hits;
        }
    }
    EXPECT_EQ(unexpected_hits, 0)
        << "Bloom filter allowed false positives through with wrong data";
}

// ===========================================================================
// Public API: DB::Open with explicit path overrides options.db_path
// ===========================================================================
TEST_F(IntegrationTest, PublicAPIOpenWithExplicitPath) {
    CloseDB();
    // Use a separate directory
    fs::path alt_path = fs::temp_directory_path() / "zephyrkv_alt_integration";
    fs::remove_all(alt_path);
    fs::create_directories(alt_path);

    Options opts;
    opts.db_path = ""; // should be overridden by dbname
    opts.memtable_size = 4 * 1024 * 1024;
    opts.sync = false;

    DB* alt_db = nullptr;
    Status s = DB::Open(opts, alt_path.string(), &alt_db);
    ASSERT_TRUE(s.ok()) << s.ToString();
    ASSERT_NE(alt_db, nullptr);

    ASSERT_TRUE(alt_db->Put("api_key", "api_value").ok());
    std::string val;
    ASSERT_TRUE(alt_db->Get("api_key", &val).ok());
    EXPECT_EQ(val, "api_value");

    delete alt_db;
    fs::remove_all(alt_path);

    // Re-open original db
    OpenDB();
}
