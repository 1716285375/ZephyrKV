// Phase 12: Write performance benchmark.
// Measures sequential and random write throughput (QPS).

#include "lsm/db.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

using namespace zephyrkv;
using namespace std::chrono;

namespace {

struct BenchResult {
    double qps;
    double mb_per_sec;
    double p99_us;
    double avg_us;
};

// Generate a fixed-width zero-padded key.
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

BenchResult RunWrite(DB* db, const std::vector<int>& keys, size_t value_size,
                     const char* label) {
    std::vector<double> latencies;
    latencies.reserve(keys.size());

    auto start = steady_clock::now();
    for (int k : keys) {
        auto t0 = steady_clock::now();
        db->Put(MakeKey(k), MakeValue(k, value_size));
        auto t1 = steady_clock::now();
        latencies.push_back(duration_cast<nanoseconds>(t1 - t0).count() / 1000.0);
    }
    auto end = steady_clock::now();

    double elapsed_sec = duration_cast<microseconds>(end - start).count() / 1e6;
    double qps = keys.size() / elapsed_sec;
    size_t bytes_per_entry = MakeKey(0).size() + value_size;
    double mb_per_sec = qps * bytes_per_entry / (1024.0 * 1024.0);

    std::sort(latencies.begin(), latencies.end());
    double avg = 0;
    for (double l : latencies)
        avg += l;
    avg /= latencies.size();
    double p99 = latencies[static_cast<size_t>(latencies.size() * 0.99)];

    printf("%-25s  N=%7zu  QPS=%8.0f  %.1f MB/s  avg=%.1f μs  P99=%.1f μs\n", label,
           keys.size(), qps, mb_per_sec, avg, p99);

    return {qps, mb_per_sec, p99, avg};
}

BenchResult RunRead(DB* db, const std::vector<int>& keys, const char* label) {
    std::vector<double> latencies;
    latencies.reserve(keys.size());
    int found = 0;

    auto start = steady_clock::now();
    for (int k : keys) {
        std::string val;
        auto t0 = steady_clock::now();
        if (db->Get(MakeKey(k), &val).ok())
            ++found;
        auto t1 = steady_clock::now();
        latencies.push_back(duration_cast<nanoseconds>(t1 - t0).count() / 1000.0);
    }
    auto end = steady_clock::now();

    double elapsed_sec = duration_cast<microseconds>(end - start).count() / 1e6;
    double qps = keys.size() / elapsed_sec;

    std::sort(latencies.begin(), latencies.end());
    double avg = 0;
    for (double l : latencies)
        avg += l;
    avg /= latencies.size();
    double p99 = latencies[static_cast<size_t>(latencies.size() * 0.99)];

    printf("%-25s  N=%7zu  QPS=%8.0f  hit=%5.1f%%  avg=%.1f μs  P99=%.1f μs\n", label,
           keys.size(), qps, 100.0 * found / static_cast<int>(keys.size()), avg, p99);

    return {qps, 0, p99, avg};
}

} // namespace

int main() {
    auto db_path = std::filesystem::temp_directory_path() / "zephyrkv_bench";
    std::filesystem::remove_all(db_path);
    std::filesystem::create_directories(db_path);

    Options opts;
    opts.db_path = db_path.string();
    opts.memtable_size = 4 * 1024 * 1024; // 4 MB
    opts.level0_compaction_trigger = 4;
    opts.sync = false;

    const int N = 100000; // 100k entries (fast for CI)
    const size_t VALUE_SIZE = 100;

    DB* db = nullptr;
    Status s = DB::Open(opts, "", &db);
    if (!s.ok()) {
        fprintf(stderr, "DB::Open failed: %s\n", s.ToString().c_str());
        return 1;
    }

    printf("\n=== ZephyrKV Benchmark (N=%d, value=%zu bytes) ===\n\n", N, VALUE_SIZE);

    // 1. Sequential writes
    {
        std::vector<int> keys(N);
        for (int i = 0; i < N; ++i)
            keys[i] = i;
        RunWrite(db, keys, VALUE_SIZE, "Sequential Write");
    }

    // 2. Random writes (overwrite different keys)
    {
        std::mt19937 rng(42);
        std::vector<int> keys(N);
        std::iota(keys.begin(), keys.end(), 0);
        std::shuffle(keys.begin(), keys.end(), rng);
        RunWrite(db, keys, VALUE_SIZE, "Random Write");
    }

    // 3. Sequential reads (all keys present)
    {
        std::vector<int> keys(N);
        for (int i = 0; i < N; ++i)
            keys[i] = i;
        RunRead(db, keys, "Sequential Read");
    }

    // 4. Random reads (all present)
    {
        std::mt19937 rng(43);
        std::vector<int> keys(N);
        std::iota(keys.begin(), keys.end(), 0);
        std::shuffle(keys.begin(), keys.end(), rng);
        RunRead(db, keys, "Random Read");
    }

    // 5. Random reads (50% miss rate)
    {
        std::mt19937 rng(44);
        std::uniform_int_distribution<int> dist(0, N * 2 - 1);
        std::vector<int> keys(N / 2);
        for (auto& k : keys)
            k = dist(rng);
        RunRead(db, keys, "Random Read (50% miss)");
    }

    // 6. Mixed 80% read / 20% write
    {
        std::mt19937 rng(45);
        std::uniform_int_distribution<int> dist(0, N - 1);
        std::uniform_int_distribution<int> rwdist(0, 4);

        const int M = N / 2;
        auto start = steady_clock::now();
        int reads = 0, writes = 0;
        for (int i = 0; i < M; ++i) {
            int k = dist(rng);
            if (rwdist(rng) == 0) { // 20% write
                db->Put(MakeKey(k), MakeValue(k, VALUE_SIZE));
                ++writes;
            } else {
                std::string val;
                db->Get(MakeKey(k), &val);
                ++reads;
            }
        }
        auto end = steady_clock::now();
        double elapsed_sec = duration_cast<microseconds>(end - start).count() / 1e6;
        printf("%-25s  N=%7d  QPS=%8.0f  (R=%d W=%d)\n", "Mixed 80R/20W", M,
               M / elapsed_sec, reads, writes);
    }

    printf("\n");

    // Disk usage
    uint64_t total_bytes = 0;
    for (const auto& entry : std::filesystem::directory_iterator(db_path)) {
        total_bytes += std::filesystem::file_size(entry.path());
    }
    printf("Disk usage: %.2f MB  (%.1f bytes/entry)\n", total_bytes / 1024.0 / 1024.0,
           static_cast<double>(total_bytes) / N);

    delete db;
    std::filesystem::remove_all(db_path);
    return 0;
}
