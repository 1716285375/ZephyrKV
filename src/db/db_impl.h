#pragma once

#include "compaction/compaction.h"
#include "db/version.h"
#include "lsm/db.h"
#include "lsm/options.h"
#include "lsm/status.h"
#include "memtable/memtable.h"
#include "sstable/sstable_reader.h"
#include "wal/wal_writer.h"
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace zephyrkv {

class DBImpl : public DB {
public:
    explicit DBImpl(const Options& options);
    ~DBImpl() override;

    DBImpl(const DBImpl&) = delete;
    DBImpl& operator=(const DBImpl&) = delete;

    // Low-level open used internally and by DB::Open.
    static Status Open(const Options& options, DBImpl** db);

    Status Put(const std::string& key, const std::string& value) override;
    Status Get(const std::string& key, std::string* value) override;
    Status Delete(const std::string& key) override;

private:
    // Ensure there is room in the active MemTable; switch if full.
    Status MakeRoomForWrite(std::unique_lock<std::mutex>& lock);

    // Flush the recovered MemTable synchronously during DB::Open.
    Status FlushRecoveredMemTable();

    // Build a Level-0 SSTable from a MemTable snapshot.
    Status BuildLevel0Table(const MemTable& table, uint64_t file_number,
                            FileMetaData* meta);

    // Write a VersionEdit to the MANIFEST and apply it to current version.
    Status LogAndApply(VersionEdit* edit);

    // Search SSTables in the given version for key.
    Status SearchSSTables(const std::string& user_key,
                          SequenceNumber seq,
                          std::string* value);

    // Get or open an SSTableReader (simple cache by file number).
    SSTableReader* GetTableReader(uint64_t file_number);

    // Remove a cached SSTableReader (called when a file is deleted).
    void RemoveTableReader(uint64_t file_number);

    // Run compaction if any level exceeds its trigger.
    Status MaybeScheduleCompaction();

    // Execute one compaction described by `input` against a stable version
    // snapshot. Runs in the background worker thread.
    Status DoCompactionWork(const CompactionInput& input,
                            const Version& version_snapshot);

    // Background worker for immutable flushes and compaction.
    void BackgroundWorkerLoop();
    bool NeedsCompactionLocked() const;
    void ScheduleBackgroundWorkLocked();

    // Helper: SSTable file path.
    std::string SSTableFileName(uint64_t file_number) const;
    std::string WALFileName(uint64_t file_number) const;
    std::string ManifestFileName() const;
    std::string CurrentFileName() const;

    uint64_t NewFileNumber() { return next_file_number_++; }

    Options options_;
    std::string dbname_;

    std::mutex mutex_;
    SequenceNumber sequence_;
    uint64_t next_file_number_;
    uint64_t log_number_;  // current WAL file number
    uint64_t imm_log_number_;  // WAL backing the immutable MemTable

    std::unique_ptr<MemTable> mem_;
    std::unique_ptr<MemTable> imm_;  // immutable, nullptr if empty
    std::unique_ptr<WalWriter> wal_;

    std::condition_variable background_cv_;
    std::condition_variable flush_cv_;
    std::thread background_thread_;
    bool shutting_down_;
    bool background_thread_started_;
    Status background_status_;

    Version current_version_;

    // Simple table cache: file_number -> SSTableReader*
    std::map<uint64_t, SSTableReader*> table_cache_;
};

}  // namespace zephyrkv
