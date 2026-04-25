// Release-mode performance acceptance gate.
// Verifies that the engine clears conservative random read/write thresholds.

#include "lsm/db.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <numeric>
#include <random>
#include <string>
#include <vector>

using namespace zephyrkv;
using namespace std::chrono;
namespace fs = std::filesystem;

namespace {

struct PerfResult {
    double qps;
    double avg_us;
    double p99_us;
};

std::string MakeKey(int n) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%016d", n);
    return buf;
}

std::string MakeValue(int n, size_t value_size) {
    std::string v(value_size, 'v');
    std::string prefix = MakeKey(n);
    size_t copy_len = std::min(prefix.size(), v.size());
    std::memcpy(v.data(), prefix.data(), copy_len);
    return v;
}

int GetEnvInt(const char* name, int default_value) {
    const char* raw = std::getenv(name);
    if (raw == nullptr || *raw == '\0') {
        return default_value;
    }

    char* end = nullptr;
    long parsed = std::strtol(raw, &end, 10);
    if (end == raw || *end != '\0' || parsed <= 0) {
        return default_value;
    }
    return static_cast<int>(parsed);
}

double GetEnvDouble(const char* name, double default_value) {
    const char* raw = std::getenv(name);
    if (raw == nullptr || *raw == '\0') {
        return default_value;
    }

    char* end = nullptr;
    double parsed = std::strtod(raw, &end);
    if (end == raw || *end != '\0' || parsed <= 0.0) {
        return default_value;
    }
    return parsed;
}

PerfResult RunWrite(DB* db, const std::vector<int>& keys, size_t value_size,
                    const char* label) {
    std::vector<double> latencies;
    latencies.reserve(keys.size());

    auto start = steady_clock::now();
    for (int k : keys) {
        auto t0 = steady_clock::now();
        Status s = db->Put(MakeKey(k), MakeValue(k, value_size));
        auto t1 = steady_clock::now();
        if (!s.ok()) {
            std::fprintf(stderr, "%s failed: %s\n", label, s.ToString().c_str());
            std::exit(2);
        }
        latencies.push_back(duration_cast<nanoseconds>(t1 - t0).count() / 1000.0);
    }
    auto end = steady_clock::now();

    double elapsed_sec = duration_cast<microseconds>(end - start).count() / 1e6;
    double qps = keys.size() / elapsed_sec;

    std::sort(latencies.begin(), latencies.end());
    double avg = std::accumulate(latencies.begin(), latencies.end(), 0.0) /
                 static_cast<double>(latencies.size());
    double p99 = latencies[static_cast<size_t>(latencies.size() * 0.99)];

    std::printf("%-20s QPS=%8.0f  avg=%6.1f μs  P99=%6.1f μs\n", label, qps, avg, p99);
    return {qps, avg, p99};
}

PerfResult RunRead(DB* db, const std::vector<int>& keys, const char* label) {
    std::vector<double> latencies;
    latencies.reserve(keys.size());
    int found = 0;

    auto start = steady_clock::now();
    for (int k : keys) {
        std::string value;
        auto t0 = steady_clock::now();
        Status s = db->Get(MakeKey(k), &value);
        auto t1 = steady_clock::now();
        if (s.ok()) {
            ++found;
        } else if (!s.IsNotFound()) {
            std::fprintf(stderr, "%s failed: %s\n", label, s.ToString().c_str());
            std::exit(2);
        }
        latencies.push_back(duration_cast<nanoseconds>(t1 - t0).count() / 1000.0);
    }
    auto end = steady_clock::now();

    double elapsed_sec = duration_cast<microseconds>(end - start).count() / 1e6;
    double qps = keys.size() / elapsed_sec;

    std::sort(latencies.begin(), latencies.end());
    double avg = std::accumulate(latencies.begin(), latencies.end(), 0.0) /
                 static_cast<double>(latencies.size());
    double p99 = latencies[static_cast<size_t>(latencies.size() * 0.99)];

    std::printf("%-20s QPS=%8.0f  hit=%5.1f%%  avg=%6.1f μs  P99=%6.1f μs\n", label, qps,
                100.0 * found / static_cast<int>(keys.size()), avg, p99);
    return {qps, avg, p99};
}

} // namespace

int main() {
#ifndef NDEBUG
    std::fprintf(stderr, "perf_acceptance is intended for a Release build. "
                         "Run it from build_release.\n");
    return 2;
#endif

    const int entries = GetEnvInt("ZEPHYRKV_PERF_N", 100000);
    const size_t value_size =
        static_cast<size_t>(GetEnvInt("ZEPHYRKV_PERF_VALUE_SIZE", 100));
    const double min_random_write_qps =
        GetEnvDouble("ZEPHYRKV_MIN_RANDOM_WRITE_QPS", 120000.0);
    const double min_random_read_qps =
        GetEnvDouble("ZEPHYRKV_MIN_RANDOM_READ_QPS", 80000.0);

    auto db_path = fs::temp_directory_path() / "zephyrkv_perf_acceptance";
    fs::remove_all(db_path);
    fs::create_directories(db_path);

    Options opts;
    opts.db_path = db_path.string();
    opts.memtable_size = 4 * 1024 * 1024;
    opts.level0_compaction_trigger = 4;
    opts.sync = false;

    DB* db = nullptr;
    Status s = DB::Open(opts, "", &db);
    if (!s.ok()) {
        std::fprintf(stderr, "DB::Open failed: %s\n", s.ToString().c_str());
        fs::remove_all(db_path);
        return 2;
    }

    std::mt19937 write_rng(42);
    std::vector<int> write_keys(entries);
    std::iota(write_keys.begin(), write_keys.end(), 0);
    std::shuffle(write_keys.begin(), write_keys.end(), write_rng);

    std::mt19937 read_rng(43);
    std::vector<int> read_keys(entries);
    std::iota(read_keys.begin(), read_keys.end(), 0);
    std::shuffle(read_keys.begin(), read_keys.end(), read_rng);

    std::printf("\n=== ZephyrKV Performance Acceptance ===\n");
    std::printf("Entries=%d  ValueSize=%zu bytes\n", entries, value_size);
    std::printf("Thresholds: random write >= %.0f QPS, random read >= %.0f QPS\n\n",
                min_random_write_qps, min_random_read_qps);

    PerfResult random_write = RunWrite(db, write_keys, value_size, "Random Write");
    PerfResult random_read = RunRead(db, read_keys, "Random Read");

    bool passed = true;
    if (random_write.qps < min_random_write_qps) {
        std::fprintf(stderr, "Random write QPS below threshold: %.0f < %.0f\n",
                     random_write.qps, min_random_write_qps);
        passed = false;
    }
    if (random_read.qps < min_random_read_qps) {
        std::fprintf(stderr, "Random read QPS below threshold: %.0f < %.0f\n",
                     random_read.qps, min_random_read_qps);
        passed = false;
    }

    delete db;
    fs::remove_all(db_path);

    if (!passed) {
        return 1;
    }

    std::printf("\nPerformance acceptance passed.\n");
    return 0;
}
