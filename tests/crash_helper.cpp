#include "db/db_impl.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace {

int CountSSTables(const std::string& db_path) {
    int count = 0;
    for (const auto& entry : fs::directory_iterator(db_path)) {
        if (entry.is_regular_file() && entry.path().extension() == ".sst") {
            ++count;
        }
    }
    return count;
}

bool WaitForSSTables(const std::string& db_path, int min_count,
                     std::chrono::milliseconds timeout) {
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (CountSSTables(db_path) >= min_count) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return CountSSTables(db_path) >= min_count;
}

void WriteWalOnly(const std::string& db_path) {
    zephyrkv::Options opts;
    opts.db_path = db_path;
    opts.memtable_size = 64 * 1024 * 1024;
    opts.sync = false;

    zephyrkv::DBImpl* db = nullptr;
    if (!zephyrkv::DBImpl::Open(opts, &db).ok()) {
        std::_Exit(2);
    }
    for (int i = 0; i < 50; ++i) {
        char key[32];
        char value[64];
        std::snprintf(key, sizeof(key), "wal_%06d", i);
        std::snprintf(value, sizeof(value), "wval_%06d", i);
        if (!db->Put(key, value).ok()) {
            std::_Exit(3);
        }
    }
    std::_Exit(0);
}

void WriteWalDelete(const std::string& db_path) {
    zephyrkv::Options opts;
    opts.db_path = db_path;
    opts.memtable_size = 64 * 1024 * 1024;
    opts.sync = false;

    zephyrkv::DBImpl* db = nullptr;
    if (!zephyrkv::DBImpl::Open(opts, &db).ok()) {
        std::_Exit(2);
    }
    if (!db->Put("gone", "here").ok()) {
        std::_Exit(3);
    }
    if (!db->Put("survivor", "alive").ok()) {
        std::_Exit(3);
    }
    if (!db->Delete("gone").ok()) {
        std::_Exit(3);
    }
    std::_Exit(0);
}

void WriteAndFlushSSTable(const std::string& db_path) {
    zephyrkv::Options opts;
    opts.db_path = db_path;
    opts.memtable_size = 256;
    opts.sync = false;

    zephyrkv::DBImpl* db = nullptr;
    if (!zephyrkv::DBImpl::Open(opts, &db).ok()) {
        std::_Exit(2);
    }
    for (int i = 0; i < 100; ++i) {
        char key[32];
        char value[64];
        std::snprintf(key, sizeof(key), "sst_%06d", i);
        std::snprintf(value, sizeof(value), "sval_%06d", i);
        if (!db->Put(key, value).ok()) {
            std::_Exit(3);
        }
    }
    if (!WaitForSSTables(db_path, 1, std::chrono::seconds(3))) {
        std::_Exit(4);
    }
    std::_Exit(0);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: crash_helper <mode> <db_path>\n");
        return 1;
    }

    const std::string mode = argv[1];
    const std::string db_path = argv[2];
    fs::create_directories(db_path);

    if (mode == "wal") {
        WriteWalOnly(db_path);
    }
    if (mode == "wal_delete") {
        WriteWalDelete(db_path);
    }
    if (mode == "sst") {
        WriteAndFlushSSTable(db_path);
    }

    std::fprintf(stderr, "unknown crash_helper mode: %s\n", mode.c_str());
    return 1;
}
