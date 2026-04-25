#pragma once

#include "lsm/status.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace zephyrkv {

// Tunables passed to DB::Open.  All fields have sane defaults; a caller
// may zero-initialise the struct and override only what they care about.
//
// The defaults target a general-purpose workload: 4 MiB MemTable,
// 4 KiB data blocks, async WAL.  Validate() rejects values that would
// produce a degenerate database (e.g. zero-byte MemTables).
struct Options {
    // MemTable switches to immutable when usage exceeds this threshold.
    // Smaller values flush more often (lower write amplification on
    // read-heavy workloads); larger values amortise flush cost.
    size_t memtable_size = 4 * 1024 * 1024;  // 4 MB

    // Maximum number of levels in the LSM tree.  Beyond this, writes
    // block until compaction frees a slot.
    int max_level = 7;

    // Bits per key for the Bloom filter (12 keeps the observed
    // false-positive rate comfortably below 1% in the test workload).
    // Set to 0 to disable Bloom filters entirely (saves space, more
    // disk reads on missing keys).
    int bloom_bits_per_key = 12;

    // Target size for a single data block inside an SSTable.  Larger
    // blocks improve scan throughput; smaller ones improve point-read
    // latency.
    size_t block_size = 4 * 1024;  // 4 KB

    // Restart interval for prefix compression in data blocks.  Higher
    // values compress more aggressively at the cost of random-seek
    // performance within a block.
    int block_restart_interval = 16;

    // Maximum number of Level-0 files before triggering compaction.
    int level0_compaction_trigger = 4;

    // Base size limit for Level-1 (each subsequent level *= 10).
    size_t level1_max_bytes = 10 * 1024 * 1024;  // 10 MB

    // Maximum size of a single SSTable file produced by compaction.
    size_t max_file_size = 2 * 1024 * 1024;  // 2 MB

    // WAL block size.  Records are padded to fit within a block.
    size_t wal_block_size = 32 * 1024;  // 32 KB

    // Whether to call fsync after every WAL write.  Durable but slow.
    bool sync = false;

    // Database directory path.  If empty, DB::Open uses its `dbname`
    // argument; otherwise this wins.
    std::string db_path;

    // Sanity-check the option values.  Returns Status::InvalidArgument
    // when a field is outside the supported range.  DB::Open calls
    // this internally, but callers may invoke it up-front to surface
    // configuration errors earlier.
    [[nodiscard]] Status Validate() const noexcept {
        if (memtable_size == 0) {
            return Status::InvalidArgument("memtable_size must be > 0");
        }
        if (max_level <= 0) {
            return Status::InvalidArgument("max_level must be > 0");
        }
        if (bloom_bits_per_key < 0) {
            return Status::InvalidArgument("bloom_bits_per_key must be >= 0");
        }
        if (block_size == 0) {
            return Status::InvalidArgument("block_size must be > 0");
        }
        if (block_restart_interval <= 0) {
            return Status::InvalidArgument(
                "block_restart_interval must be > 0");
        }
        if (level0_compaction_trigger <= 0) {
            return Status::InvalidArgument(
                "level0_compaction_trigger must be > 0");
        }
        if (level1_max_bytes == 0) {
            return Status::InvalidArgument("level1_max_bytes must be > 0");
        }
        if (max_file_size == 0) {
            return Status::InvalidArgument("max_file_size must be > 0");
        }
        if (wal_block_size == 0) {
            return Status::InvalidArgument("wal_block_size must be > 0");
        }
        return Status::OK();
    }
};

}  // namespace zephyrkv
