// Phase 10: Crash recovery tests.
//
// These tests validate recovery from abrupt process termination, not just a
// normal close/reopen cycle. A separate helper process writes data and exits
// via std::_Exit() without running DB destructors or background-thread
// shutdown logic. Recovery on the next open must still succeed via WAL replay
// or previously flushed SSTables.

#include "db/db_impl.h"
#include "lsm/db.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

#ifndef ZEPHYRKV_CRASH_HELPER_PATH
#error "ZEPHYRKV_CRASH_HELPER_PATH must point to the crash helper executable"
#endif

namespace zephyrkv {

namespace {

class TempDir {
public:
    TempDir() {
        path_ = std::filesystem::temp_directory_path() / "zephyrkv_crash_test";
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() { std::filesystem::remove_all(path_); }
    std::string Path() const { return path_.string(); }

private:
    std::filesystem::path path_;
};

std::string QuoteArg(const std::string& arg) {
    std::string quoted = "\"";
    for (char ch : arg) {
        if (ch == '"' || ch == '\\') {
            quoted.push_back('\\');
        }
        quoted.push_back(ch);
    }
    quoted.push_back('"');
    return quoted;
}

void RunCrashHelperOrFail(const std::string& mode, const std::string& db_path) {
    const std::string command = QuoteArg(ZEPHYRKV_CRASH_HELPER_PATH) + " " +
                                QuoteArg(mode) + " " + QuoteArg(db_path);
    const int rc = std::system(command.c_str());
    ASSERT_EQ(rc, 0) << "crash helper failed: " << command;
}

} // namespace

TEST(CrashRecoveryTest, RecoverFromAbruptExitViaWAL) {
    TempDir tmp;
    RunCrashHelperOrFail("wal", tmp.Path());

    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 64 * 1024 * 1024;

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
    for (int i = 0; i < 50; ++i) {
        char key[32];
        char expected[64];
        std::snprintf(key, sizeof(key), "wal_%06d", i);
        std::snprintf(expected, sizeof(expected), "wval_%06d", i);
        std::string got;
        Status s = db->Get(key, &got);
        ASSERT_TRUE(s.ok()) << "key=" << key << " : " << s.ToString();
        EXPECT_EQ(got, expected);
    }
    delete db;
}

TEST(CrashRecoveryTest, DeleteRecoveredAfterAbruptExitViaWAL) {
    TempDir tmp;
    RunCrashHelperOrFail("wal_delete", tmp.Path());

    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 64 * 1024 * 1024;

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
    std::string val;
    EXPECT_TRUE(db->Get("gone", &val).IsNotFound());
    ASSERT_TRUE(db->Get("survivor", &val).ok());
    EXPECT_EQ(val, "alive");
    delete db;
}

TEST(CrashRecoveryTest, RecoverFromAbruptExitAfterSSTableFlush) {
    TempDir tmp;
    RunCrashHelperOrFail("sst", tmp.Path());

    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
    for (int i = 0; i < 100; ++i) {
        char key[32];
        char expected[64];
        std::snprintf(key, sizeof(key), "sst_%06d", i);
        std::snprintf(expected, sizeof(expected), "sval_%06d", i);
        std::string got;
        Status s = db->Get(key, &got);
        ASSERT_TRUE(s.ok()) << "key=" << key << " : " << s.ToString();
        EXPECT_EQ(got, expected);
    }
    delete db;
}

TEST(CrashRecoveryTest, MultipleRestarts) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 512;

    for (int cycle = 0; cycle < 5; ++cycle) {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());

        int base = cycle * 20;
        for (int i = 0; i < 20; ++i) {
            char k[32];
            char v[64];
            std::snprintf(k, sizeof(k), "mc_%06d", base + i);
            std::snprintf(v, sizeof(v), "mv_%06d", base + i);
            ASSERT_TRUE(db->Put(k, v).ok());
        }
        delete db;
    }

    DBImpl* db = nullptr;
    ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
    for (int i = 0; i < 100; ++i) {
        char k[32];
        char expected[64];
        std::snprintf(k, sizeof(k), "mc_%06d", i);
        std::snprintf(expected, sizeof(expected), "mv_%06d", i);
        std::string got;
        Status s = db->Get(k, &got);
        ASSERT_TRUE(s.ok()) << "key=" << k << " : " << s.ToString();
        EXPECT_EQ(got, expected);
    }
    delete db;
}

TEST(CrashRecoveryTest, OverwriteAndRecover) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        ASSERT_TRUE(db->Put("k", "v1").ok());
        delete db;
    }
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        std::string val;
        ASSERT_TRUE(db->Get("k", &val).ok());
        EXPECT_EQ(val, "v1");
        ASSERT_TRUE(db->Put("k", "v2").ok());
        delete db;
    }
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        std::string val;
        ASSERT_TRUE(db->Get("k", &val).ok());
        EXPECT_EQ(val, "v2");
        delete db;
    }
}

TEST(CrashRecoveryTest, DeletePersists) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();
    opts.memtable_size = 256;

    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        ASSERT_TRUE(db->Put("gone", "here").ok());
        for (int i = 0; i < 50; ++i) {
            char k[32];
            std::snprintf(k, sizeof(k), "filler_%06d", i);
            ASSERT_TRUE(db->Put(k, "v").ok());
        }
        ASSERT_TRUE(db->Delete("gone").ok());
        delete db;
    }
    {
        DBImpl* db = nullptr;
        ASSERT_TRUE(DBImpl::Open(opts, &db).ok());
        std::string val;
        EXPECT_TRUE(db->Get("gone", &val).IsNotFound());
        delete db;
    }
}

TEST(CrashRecoveryTest, PublicDBOpenAPI) {
    TempDir tmp;
    Options opts;
    opts.db_path = tmp.Path();

    DB* db = nullptr;
    Status s = DB::Open(opts, "" /* use opts.db_path */, &db);
    ASSERT_TRUE(s.ok()) << s.ToString();
    ASSERT_NE(db, nullptr);

    ASSERT_TRUE(db->Put("api_key", "api_val").ok());
    std::string val;
    ASSERT_TRUE(db->Get("api_key", &val).ok());
    EXPECT_EQ(val, "api_val");

    ASSERT_TRUE(db->Delete("api_key").ok());
    EXPECT_TRUE(db->Get("api_key", &val).IsNotFound());

    delete db;
}

} // namespace zephyrkv
