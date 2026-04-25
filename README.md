# ZephyrKV

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![Language: C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.cppreference.com/w/cpp/20)
[![Build: CMake](https://img.shields.io/badge/build-CMake%203.20%2B-green.svg)](CMakeLists.txt)

A lightweight, LSM-Tree–based key-value storage engine written in modern C++20.

## Features

- **SkipList MemTable:** O(log n) insert/lookup with sorted internal keys
- **Async flush:** Full MemTable → immutable, background flush to SSTable without blocking writes
- **WAL:** 32 KB blocks, CRC32C checksums, crash-safe replay
- **SSTable:** Prefix compression, Bloom filters (<1% FP rate), mmap reads
- **Compaction:** Multi-level k-way merge, tombstone GC, never stalls foreground
- **Crash recovery:** MANIFEST + WAL deterministic replay on `DB::Open`
- **C++20:** Concepts, `operator<=>`, RAII, zero leaks (Valgrind verified)
- **Single library:** `libzephyrkv.a`, no external deps

## Architecture at a glance

![ZephyrKV Architecture](ZephyrKV.png)

Reads walk MemTable → Immutable → L0 (newest-first) → L1+ (binary search
within each level). Bloom filters short-circuit the SSTable lookup when
a key is definitely absent.

## Requirements

- C++20 compiler (GCC 10+, Clang 12+)
- CMake 3.20+
- GoogleTest (fetched automatically via `FetchContent`)

## Build

```bash
# Debug build with AddressSanitizer (default)
cmake -S . -B build
cmake --build build -j

# Release build
cmake -S . -B build_release -DCMAKE_BUILD_TYPE=Release
cmake --build build_release -j
```

## Run the tests

```bash
ctest --test-dir build --output-on-failure
```

There are 13 test binaries covering each subsystem plus an end-to-end
`integration_test`. All of them run in ~15 seconds on a modern laptop.

## Run benchmarks & perf gates

**Quick benchmark:**

```bash
./build_release/bench_write           # Sequential/random write/read, 100 k ops
./build_release/perf_acceptance       # Throughput gates (≥120k write, ≥80k read QPS)
```

**Memory safety:**

```bash
cmake --build build --target memcheck  # Full Valgrind suite
```

## Quick start

```cpp
#include "lsm/db.h"
#include <iostream>

int main() {
    zephyrkv::Options opts;
    opts.memtable_size = 4 * 1024 * 1024;   // 4 MiB

    zephyrkv::DB* db = nullptr;
    auto s = zephyrkv::DB::Open(opts, "/tmp/zephyr-demo", &db);
    if (!s.ok()) {
        std::cerr << "open failed: " << s.ToString() << "\n";
        return 1;
    }

    db->Put("hello", "world");

    std::string v;
    if (db->Get("hello", &v).ok()) {
        std::cout << "hello -> " << v << "\n";
    }

    db->Delete("hello");
    delete db;   // closes the WAL
}
```

## Project layout

| Dir               | Purpose                                        |
| ----------------- | ---------------------------------------------- |
| `include/lsm/`    | Public API: `DB`, `Options`, `Status`, `Slice` |
| `src/db/`         | `DBImpl`, Version, MANIFEST                    |
| `src/memtable/`   | SkipList + MemTable (internal-key encoding)    |
| `src/wal/`        | Block-based WAL, recovery                      |
| `src/sstable/`    | SSTable format, Bloom filter                   |
| `src/compaction/` | K-way merge, minor/major compaction            |
| `tests/`          | GoogleTest suites (13 total)                   |
| `bench/`          | Microbenchmarks + perf gates                   |

## Status

✓ 13/13 unit tests pass (ASan)  
✓ Zero Valgrind leaks/errors  
✓ ~436 k write QPS, ~97.6 k read QPS  
✓ <1% Bloom FP rate

## License

[MIT](LICENSE).
