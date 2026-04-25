#include "db/version.h"
#include "util/coding.h"
#include <algorithm>

namespace zephyrkv {

// ---------- VersionEdit ----------

void VersionEdit::AddFile(int level, const FileMetaData& meta) {
    new_files.push_back({level, meta});
}

void VersionEdit::RemoveFile(int level, uint64_t file_number) {
    deleted_files.push_back({level, file_number});
}

// Simple serialisation: tag-length-value.
enum Tag : uint8_t {
    kNextFileNumber = 1,
    kLastSequence   = 2,
    kLogNumber      = 3,
    kNewFile        = 4,
    kDeletedFile    = 5,
};

std::string VersionEdit::EncodeTo() const {
    std::string dst;
    if (has_next_file_number) {
        dst.push_back(static_cast<char>(kNextFileNumber));
        PutVarint64(&dst, next_file_number);
    }
    if (has_last_sequence) {
        dst.push_back(static_cast<char>(kLastSequence));
        PutVarint64(&dst, last_sequence);
    }
    if (has_log_number) {
        dst.push_back(static_cast<char>(kLogNumber));
        PutVarint64(&dst, log_number);
    }
    for (const auto& nf : new_files) {
        dst.push_back(static_cast<char>(kNewFile));
        PutVarint32(&dst, static_cast<uint32_t>(nf.level));
        PutVarint64(&dst, nf.meta.file_number);
        PutVarint64(&dst, nf.meta.file_size);
        PutLengthPrefixedSlice(&dst, nf.meta.smallest_key);
        PutLengthPrefixedSlice(&dst, nf.meta.largest_key);
    }
    for (const auto& df : deleted_files) {
        dst.push_back(static_cast<char>(kDeletedFile));
        PutVarint32(&dst, static_cast<uint32_t>(df.level));
        PutVarint64(&dst, df.file_number);
    }
    return dst;
}

Status VersionEdit::DecodeFrom(const std::string& data) {
    const char* p = data.data();
    const char* limit = p + data.size();
    while (p < limit) {
        auto tag = static_cast<Tag>(static_cast<uint8_t>(*p++));
        switch (tag) {
            case kNextFileNumber: {
                uint64_t v;
                if (!GetVarint64(&p, limit, &v)) return Status::Corruption("bad next_file_number");
                SetNextFileNumber(v);
                break;
            }
            case kLastSequence: {
                uint64_t v;
                if (!GetVarint64(&p, limit, &v)) return Status::Corruption("bad last_sequence");
                SetLastSequence(v);
                break;
            }
            case kLogNumber: {
                uint64_t v;
                if (!GetVarint64(&p, limit, &v)) return Status::Corruption("bad log_number");
                SetLogNumber(v);
                break;
            }
            case kNewFile: {
                uint32_t level;
                FileMetaData meta;
                if (!GetVarint32(&p, limit, &level)) return Status::Corruption("bad level");
                if (!GetVarint64(&p, limit, &meta.file_number)) return Status::Corruption("bad file_number");
                if (!GetVarint64(&p, limit, &meta.file_size)) return Status::Corruption("bad file_size");
                if (!GetLengthPrefixedSlice(&p, limit, &meta.smallest_key)) return Status::Corruption("bad smallest");
                if (!GetLengthPrefixedSlice(&p, limit, &meta.largest_key)) return Status::Corruption("bad largest");
                AddFile(static_cast<int>(level), meta);
                break;
            }
            case kDeletedFile: {
                uint32_t level;
                uint64_t fnum;
                if (!GetVarint32(&p, limit, &level)) return Status::Corruption("bad del level");
                if (!GetVarint64(&p, limit, &fnum)) return Status::Corruption("bad del file_number");
                RemoveFile(static_cast<int>(level), fnum);
                break;
            }
            default:
                return Status::Corruption("unknown version edit tag");
        }
    }
    return Status::OK();
}

// ---------- Version ----------

void Version::Apply(const VersionEdit& edit) {
    // Remove deleted files.
    for (const auto& df : edit.deleted_files) {
        auto& files = files_[df.level];
        files.erase(
            std::remove_if(files.begin(), files.end(),
                [&](const FileMetaData& f) { return f.file_number == df.file_number; }),
            files.end());
    }
    // Add new files.
    for (const auto& nf : edit.new_files) {
        files_[nf.level].push_back(nf.meta);
    }
    // Sort Level-0 by file number descending (newest first).
    std::sort(files_[0].begin(), files_[0].end(),
        [](const FileMetaData& a, const FileMetaData& b) {
            return a.file_number > b.file_number;
        });
    // Sort Level-1+ by smallest key.
    for (int l = 1; l < kMaxLevel; ++l) {
        std::sort(files_[l].begin(), files_[l].end(),
            [](const FileMetaData& a, const FileMetaData& b) {
                return a.smallest_key < b.smallest_key;
            });
    }
}

bool Version::NeedsCompaction(int l0_trigger) const {
    return static_cast<int>(files_[0].size()) >= l0_trigger;
}

}  // namespace zephyrkv
