#pragma once

#include "lsm/options.h"
#include "lsm/status.h"
#include <cstdint>
#include <string>
#include <vector>

namespace zephyrkv {

// Metadata for one SSTable file.
struct FileMetaData {
    uint64_t file_number = 0;
    uint64_t file_size = 0;
    std::string smallest_key;
    std::string largest_key;
};

// Records a single version change: files added and removed.
struct VersionEdit {
    uint64_t next_file_number = 0;
    uint64_t last_sequence = 0;
    uint64_t log_number = 0;  // WAL file number currently in use
    bool has_next_file_number = false;
    bool has_last_sequence = false;
    bool has_log_number = false;

    struct NewFile {
        int level;
        FileMetaData meta;
    };
    std::vector<NewFile> new_files;

    struct DeletedFile {
        int level;
        uint64_t file_number;
    };
    std::vector<DeletedFile> deleted_files;

    void AddFile(int level, const FileMetaData& meta);
    void RemoveFile(int level, uint64_t file_number);

    void SetNextFileNumber(uint64_t n) { next_file_number = n; has_next_file_number = true; }
    void SetLastSequence(uint64_t s)   { last_sequence = s; has_last_sequence = true; }
    void SetLogNumber(uint64_t n)      { log_number = n; has_log_number = true; }

    std::string EncodeTo() const;
    Status DecodeFrom(const std::string& data);
};

// A snapshot of which SSTable files exist at each level.
class Version {
public:
    static constexpr int kMaxLevel = 7;

    Version() = default;

    // Apply a VersionEdit on top of this version.
    void Apply(const VersionEdit& edit);

    // Files at each level.
    const std::vector<FileMetaData>& GetFiles(int level) const {
        return files_[level];
    }

    // Find a key in the multi-level SSTable hierarchy.
    // Returns the level and FileMetaData if found, or -1.
    int FindFileForKey(const std::string& key, int* level_out,
                       FileMetaData* meta_out) const;

    // Check if Level-0 compaction is needed.
    bool NeedsCompaction(int l0_trigger) const;

private:
    std::vector<FileMetaData> files_[kMaxLevel];
};

}  // namespace zephyrkv
