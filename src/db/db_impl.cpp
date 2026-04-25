#include "db/db_impl.h"

#include "compaction/compaction.h"
#include "compaction/merger.h"
#include "memtable/memtable.h"
#include "sstable/sstable_builder.h"
#include "util/coding.h"
#include "util/file_handle.h"
#include "wal/wal_reader.h"
#include "wal/wal_writer.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <utility>
#include <vector>

namespace zephyrkv {

namespace {

bool ParseNumberedFile(const std::filesystem::path& path, const char* extension,
                       uint64_t* number) {
    if (path.extension() != extension) {
        return false;
    }
    try {
        *number = std::stoull(path.stem().string());
        return true;
    } catch (...) {
        return false;
    }
}

Status ReplayWalFile(const std::string& path, MemTable* mem, SequenceNumber* sequence) {
    unique_file_t wf = OpenFile(path, "rb");
    if (!wf) {
        return Status::IOError("cannot open WAL " + path);
    }

    WalReader reader(std::move(wf));
    std::string record;
    while (true) {
        Status s = reader.ReadRecord(&record);
        if (s.IsNotFound()) {
            return Status::OK();
        }
        if (!s.ok()) {
            return s;
        }
        if (record.size() < 12) {
            continue;
        }

        const char* p = record.data();
        SequenceNumber seq = DecodeFixed64(p);
        p += 8;
        uint32_t count = DecodeFixed32(p);
        p += 4;
        const char* limit = record.data() + record.size();
        for (uint32_t i = 0; i < count && p < limit; ++i) {
            uint8_t type = static_cast<uint8_t>(*p++);
            std::string key;
            std::string value;
            if (!GetLengthPrefixedSlice(&p, limit, &key)) {
                break;
            }
            if (type == static_cast<uint8_t>(kTypeValue)) {
                if (!GetLengthPrefixedSlice(&p, limit, &value)) {
                    break;
                }
                mem->Put(key, value, seq + i);
            } else {
                mem->Delete(key, seq + i);
            }
        }
        *sequence = std::max(*sequence, seq + count);
    }
}

} // namespace

// ---------- Helpers ----------

std::string DBImpl::SSTableFileName(uint64_t n) const {
    char buf[32];
    snprintf(buf, sizeof(buf), "/%06lu.sst", static_cast<unsigned long>(n));
    return dbname_ + buf;
}

std::string DBImpl::WALFileName(uint64_t n) const {
    char buf[32];
    snprintf(buf, sizeof(buf), "/%06lu.wal", static_cast<unsigned long>(n));
    return dbname_ + buf;
}

std::string DBImpl::ManifestFileName() const {
    return dbname_ + "/MANIFEST";
}

std::string DBImpl::CurrentFileName() const {
    return dbname_ + "/CURRENT";
}

// ---------- Construction / Open ----------

DBImpl::DBImpl(const Options& options)
    : options_(options), dbname_(options.db_path), sequence_(0), next_file_number_(1),
      log_number_(0), imm_log_number_(0), shutting_down_(false),
      background_thread_started_(false), background_status_(Status::OK()) {}

DBImpl::~DBImpl() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shutting_down_ = true;
        background_cv_.notify_all();
        flush_cv_.notify_all();
    }
    if (background_thread_started_ && background_thread_.joinable()) {
        background_thread_.join();
    }
    for (auto& [fnum, reader] : table_cache_) {
        delete reader;
    }
}

Status DBImpl::Open(const Options& options, DBImpl** db) {
    *db = nullptr;
    std::filesystem::create_directories(options.db_path);

    auto* impl = new DBImpl(options);

    // Recover file metadata from the MANIFEST, if present.
    std::string current_path = impl->CurrentFileName();
    if (std::filesystem::exists(current_path)) {
        if (unique_file_t cf = OpenFile(current_path, "r"); cf) {
            char mbuf[256] = {};
            if (std::fgets(mbuf, sizeof(mbuf), cf.get())) {
                std::string mname(mbuf);
                while (!mname.empty() && (mname.back() == '\n' || mname.back() == '\r')) {
                    mname.pop_back();
                }
                cf.reset();

                std::string mpath = impl->dbname_ + "/" + mname;
                if (unique_file_t mf = OpenFile(mpath, "rb"); mf) {
                    WalReader mreader(std::move(mf));
                    std::string record;
                    while (true) {
                        Status s = mreader.ReadRecord(&record);
                        if (s.IsNotFound()) {
                            break;
                        }
                        if (!s.ok()) {
                            delete impl;
                            return s;
                        }
                        VersionEdit edit;
                        s = edit.DecodeFrom(record);
                        if (!s.ok()) {
                            delete impl;
                            return s;
                        }
                        impl->current_version_.Apply(edit);
                        if (edit.has_next_file_number) {
                            impl->next_file_number_ = edit.next_file_number;
                        }
                        if (edit.has_last_sequence) {
                            impl->sequence_ = edit.last_sequence;
                        }
                        if (edit.has_log_number) {
                            impl->log_number_ = edit.log_number;
                        }
                    }
                }
            }
        }
    }

    uint64_t max_existing_file = 0;
    std::vector<std::pair<uint64_t, std::string>> wal_files;
    if (std::filesystem::exists(impl->dbname_)) {
        for (const auto& entry : std::filesystem::directory_iterator(impl->dbname_)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            uint64_t file_number = 0;
            if (ParseNumberedFile(entry.path(), ".wal", &file_number)) {
                wal_files.emplace_back(file_number, entry.path().string());
                max_existing_file = std::max(max_existing_file, file_number);
                continue;
            }
            if (ParseNumberedFile(entry.path(), ".sst", &file_number)) {
                max_existing_file = std::max(max_existing_file, file_number);
            }
        }
    }
    std::sort(wal_files.begin(), wal_files.end());

    if (!wal_files.empty()) {
        auto recovered_mem = std::make_unique<MemTable>();
        for (const auto& [file_number, wal_path] : wal_files) {
            Status s = ReplayWalFile(wal_path, recovered_mem.get(), &impl->sequence_);
            if (!s.ok()) {
                delete impl;
                return s;
            }
            impl->log_number_ = std::max(impl->log_number_, file_number);
        }
        if (recovered_mem->Count() > 0) {
            impl->mem_ = std::move(recovered_mem);
        }
    }

    impl->next_file_number_ = std::max(impl->next_file_number_, max_existing_file + 1);

    if (impl->mem_ && impl->mem_->Count() > 0) {
        Status s = impl->FlushRecoveredMemTable();
        if (!s.ok()) {
            delete impl;
            return s;
        }
    }

    for (const auto& [file_number, wal_path] : wal_files) {
        std::error_code ec;
        std::filesystem::remove(wal_path, ec);
    }

    if (!impl->mem_) {
        impl->mem_ = std::make_unique<MemTable>();
    }

    uint64_t new_log = impl->NewFileNumber();
    std::string wal_path = impl->WALFileName(new_log);
    unique_file_t wf = OpenFile(wal_path, "wb");
    if (!wf) {
        delete impl;
        return Status::IOError("cannot create WAL " + wal_path);
    }
    impl->wal_ = std::make_unique<WalWriter>(std::move(wf));
    impl->log_number_ = new_log;

    {
        VersionEdit edit;
        edit.SetNextFileNumber(impl->next_file_number_);
        edit.SetLastSequence(impl->sequence_);
        edit.SetLogNumber(impl->log_number_);
        Status s = impl->LogAndApply(&edit);
        if (!s.ok()) {
            delete impl;
            return s;
        }
    }

    impl->background_thread_ = std::thread(&DBImpl::BackgroundWorkerLoop, impl);
    impl->background_thread_started_ = true;

    *db = impl;
    return Status::OK();
}

// ---------- Write path ----------

Status DBImpl::Put(const std::string& key, const std::string& value) {
    std::unique_lock<std::mutex> lock(mutex_);

    Status s = MakeRoomForWrite(lock);
    if (!s.ok()) {
        return s;
    }

    SequenceNumber seq = ++sequence_;

    std::string record;
    PutFixed64(&record, seq);
    PutFixed32(&record, 1);
    record.push_back(static_cast<char>(kTypeValue));
    PutLengthPrefixedSlice(&record, key);
    PutLengthPrefixedSlice(&record, value);

    s = wal_->AddRecord(record);
    if (!s.ok()) {
        return s;
    }

    if (options_.sync) {
        s = wal_->Sync();
    } else {
        s = wal_->Flush();
    }
    if (!s.ok()) {
        return s;
    }

    mem_->Put(key, value, seq);
    return Status::OK();
}

Status DBImpl::Delete(const std::string& key) {
    std::unique_lock<std::mutex> lock(mutex_);

    Status s = MakeRoomForWrite(lock);
    if (!s.ok()) {
        return s;
    }

    SequenceNumber seq = ++sequence_;

    std::string record;
    PutFixed64(&record, seq);
    PutFixed32(&record, 1);
    record.push_back(static_cast<char>(kTypeDeletion));
    PutLengthPrefixedSlice(&record, key);

    s = wal_->AddRecord(record);
    if (!s.ok()) {
        return s;
    }

    if (options_.sync) {
        s = wal_->Sync();
    } else {
        s = wal_->Flush();
    }
    if (!s.ok()) {
        return s;
    }

    mem_->Delete(key, seq);
    return Status::OK();
}

Status DBImpl::MakeRoomForWrite(std::unique_lock<std::mutex>& lock) {
    while (true) {
        if (!background_status_.ok()) {
            return background_status_;
        }
        if (!mem_->IsFull(options_.memtable_size)) {
            return Status::OK();
        }
        if (imm_) {
            flush_cv_.wait(lock,
                           [&]() { return imm_ == nullptr || !background_status_.ok(); });
            continue;
        }

        uint64_t new_log = NewFileNumber();
        std::string wal_path = WALFileName(new_log);
        unique_file_t wf = OpenFile(wal_path, "wb");
        if (!wf) {
            return Status::IOError("cannot create WAL " + wal_path);
        }

        auto new_mem = std::make_unique<MemTable>();
        auto new_wal = std::make_unique<WalWriter>(std::move(wf));

        imm_ = std::move(mem_);
        imm_log_number_ = log_number_;
        mem_ = std::move(new_mem);
        wal_ = std::move(new_wal);
        log_number_ = new_log;

        VersionEdit edit;
        edit.SetNextFileNumber(next_file_number_);
        edit.SetLastSequence(sequence_);
        edit.SetLogNumber(log_number_);
        Status s = LogAndApply(&edit);
        if (!s.ok()) {
            background_status_ = s;
            return s;
        }

        ScheduleBackgroundWorkLocked();
        return Status::OK();
    }
}

Status DBImpl::BuildLevel0Table(const MemTable& table, uint64_t file_number,
                                FileMetaData* meta) {
    std::string sst_path = SSTableFileName(file_number);
    unique_file_t f = OpenFile(sst_path, "wb");
    if (!f) {
        return Status::IOError("cannot create SSTable " + sst_path);
    }

    SSTableBuilder builder(options_, std::move(f));
    auto it = table.NewIterator();
    it.SeekToFirst();

    std::string smallest_key;
    std::string largest_key;
    std::string prev_user_key;
    while (it.Valid()) {
        const std::string user_key = ExtractUserKey(it.key());
        if (user_key != prev_user_key) {
            Status s = builder.AddWithFilterKey(it.key(), it.value(), user_key);
            if (!s.ok()) {
                return s;
            }
            if (smallest_key.empty()) {
                smallest_key = user_key;
            }
            largest_key = user_key;
            prev_user_key = user_key;
        }
        it.Next();
    }

    Status s = builder.Finish();
    if (!s.ok()) {
        return s;
    }

    meta->file_number = file_number;
    meta->file_size = builder.FileSize();
    meta->smallest_key = smallest_key;
    meta->largest_key = largest_key;
    return Status::OK();
}

Status DBImpl::FlushRecoveredMemTable() {
    if (!mem_ || mem_->Count() == 0) {
        return Status::OK();
    }

    uint64_t file_number = NewFileNumber();
    FileMetaData meta;
    Status s = BuildLevel0Table(*mem_, file_number, &meta);
    if (!s.ok()) {
        return s;
    }

    VersionEdit edit;
    edit.AddFile(0, meta);
    edit.SetNextFileNumber(next_file_number_);
    edit.SetLastSequence(sequence_);
    edit.SetLogNumber(log_number_);
    s = LogAndApply(&edit);
    if (!s.ok()) {
        return s;
    }

    mem_ = std::make_unique<MemTable>();
    return Status::OK();
}

Status DBImpl::LogAndApply(VersionEdit* edit) {
    std::string record = edit->EncodeTo();

    std::string mpath = ManifestFileName();
    unique_file_t mf = OpenFile(mpath, "ab");
    if (!mf) {
        return Status::IOError("cannot open MANIFEST");
    }

    WalWriter mwriter(std::move(mf));
    Status s = mwriter.AddRecord(record);
    if (!s.ok()) {
        return s;
    }

    std::string current = CurrentFileName();
    std::string tmp = current + ".tmp";
    {
        unique_file_t cf = OpenFile(tmp, "w");
        if (!cf) {
            return Status::IOError("cannot write CURRENT.tmp");
        }
        std::fprintf(cf.get(), "MANIFEST\n");
    }
    std::filesystem::rename(tmp, current);

    current_version_.Apply(*edit);
    return Status::OK();
}

// ---------- Read path ----------

Status DBImpl::Get(const std::string& key, std::string* value) {
    std::lock_guard<std::mutex> lock(mutex_);
    SequenceNumber seq = sequence_;

    bool tombstone = false;
    Status s = mem_->Get(key, value, &tombstone);
    if (s.ok() || tombstone) {
        return s;
    }

    if (imm_) {
        s = imm_->Get(key, value, &tombstone);
        if (s.ok() || tombstone) {
            return s;
        }
    }

    return SearchSSTables(key, seq, value);
}

Status DBImpl::SearchSSTables(const std::string& user_key, SequenceNumber seq,
                              std::string* value) {
    auto search_file = [&](const FileMetaData& meta, bool* tombstone_found) -> Status {
        *tombstone_found = false;
        SSTableReader* reader = GetTableReader(meta.file_number);
        if (!reader) {
            return Status::IOError("cannot open SSTable reader");
        }

        std::string found_key;
        std::string found_value;
        Status s =
            reader->GetFirstGreaterOrEqual(user_key, user_key, &found_key, &found_value);
        if (!s.ok()) {
            return s;
        }
        if (found_key.size() < 8) {
            return Status::NotFound(user_key);
        }

        const std::string found_user_key = ExtractUserKey(found_key);
        if (found_user_key != user_key) {
            return Status::NotFound(user_key);
        }

        SequenceNumber found_seq = ExtractSequence(found_key);
        ValueType found_type = ExtractValueType(found_key);
        if (found_seq > seq) {
            return Status::NotFound(user_key);
        }
        if (found_type == kTypeDeletion) {
            *tombstone_found = true;
            return Status::NotFound(user_key);
        }

        *value = found_value;
        return Status::OK();
    };

    const auto& l0_files = current_version_.GetFiles(0);
    for (const auto& meta : l0_files) {
        if (user_key < meta.smallest_key || user_key > meta.largest_key) {
            continue;
        }
        bool tombstone_found = false;
        Status s = search_file(meta, &tombstone_found);
        if (s.ok()) {
            return s;
        }
        if (tombstone_found) {
            return Status::NotFound(user_key);
        }
        if (!s.IsNotFound()) {
            return s;
        }
    }

    for (int level = 1; level < Version::kMaxLevel; ++level) {
        const auto& files = current_version_.GetFiles(level);
        if (files.empty()) {
            continue;
        }

        auto it = std::lower_bound(files.begin(), files.end(), user_key,
                                   [](const FileMetaData& f, const std::string& key) {
                                       return f.largest_key < key;
                                   });
        if (it == files.end()) {
            continue;
        }
        if (user_key < it->smallest_key) {
            continue;
        }

        bool tombstone_found = false;
        Status s = search_file(*it, &tombstone_found);
        if (s.ok()) {
            return s;
        }
        if (tombstone_found) {
            return Status::NotFound(user_key);
        }
        if (!s.IsNotFound()) {
            return s;
        }
    }

    return Status::NotFound(user_key);
}

SSTableReader* DBImpl::GetTableReader(uint64_t file_number) {
    auto it = table_cache_.find(file_number);
    if (it != table_cache_.end()) {
        return it->second;
    }

    SSTableReader* reader = nullptr;
    Status s = SSTableReader::Open(SSTableFileName(file_number), &reader);
    if (!s.ok()) {
        return nullptr;
    }

    table_cache_[file_number] = reader;
    return reader;
}

void DBImpl::RemoveTableReader(uint64_t file_number) {
    auto it = table_cache_.find(file_number);
    if (it != table_cache_.end()) {
        delete it->second;
        table_cache_.erase(it);
    }
}

// ---------- Compaction ----------

Status DBImpl::MaybeScheduleCompaction() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!background_status_.ok()) {
        return background_status_;
    }
    if (NeedsCompactionLocked()) {
        ScheduleBackgroundWorkLocked();
    }
    return Status::OK();
}

Status DBImpl::DoCompactionWork(const CompactionInput& input,
                                const Version& version_snapshot) {
    int target_level = input.level + 1;

    std::vector<std::unique_ptr<SSTableReader>> owned_readers;
    std::vector<SSTableReader*> readers;

    for (const auto& meta : input.level_files) {
        SSTableReader* reader = nullptr;
        Status s = SSTableReader::Open(SSTableFileName(meta.file_number), &reader);
        if (!s.ok()) {
            return s;
        }
        owned_readers.emplace_back(reader);
        readers.push_back(reader);
    }
    for (const auto& meta : input.level_plus1_files) {
        SSTableReader* reader = nullptr;
        Status s = SSTableReader::Open(SSTableFileName(meta.file_number), &reader);
        if (!s.ok()) {
            return s;
        }
        owned_readers.emplace_back(reader);
        readers.push_back(reader);
    }

    MergingIterator merger(readers);
    merger.SeekToFirst();

    struct OutputFile {
        uint64_t file_number = 0;
        uint64_t file_size = 0;
        std::string smallest_key;
        std::string largest_key;
    };
    std::vector<OutputFile> outputs;

    SSTableBuilder* builder = nullptr;
    uint64_t cur_file_num = 0;
    std::string cur_smallest;

    auto finish_output = [&]() -> Status {
        if (!builder) {
            return Status::OK();
        }
        Status s = builder->Finish();
        OutputFile output;
        output.file_number = cur_file_num;
        output.file_size = builder->FileSize();
        output.smallest_key = cur_smallest;
        output.largest_key = cur_smallest;
        delete builder;
        builder = nullptr;
        if (!s.ok()) {
            return s;
        }
        outputs.push_back(std::move(output));
        return Status::OK();
    };

    std::string prev_user_key;
    bool has_prev = false;

    while (merger.Valid()) {
        const std::string& ikey = merger.key();
        const std::string& ival = merger.value();

        if (ikey.size() < 8) {
            merger.Next();
            continue;
        }

        const std::string user_key = ExtractUserKey(ikey);
        ValueType type = ExtractValueType(ikey);

        if (has_prev && user_key == prev_user_key) {
            merger.Next();
            continue;
        }
        prev_user_key = user_key;
        has_prev = true;

        bool is_bottom = true;
        for (int level = target_level + 1; level < Version::kMaxLevel; ++level) {
            if (!version_snapshot.GetFiles(level).empty()) {
                is_bottom = false;
                break;
            }
        }
        if (type == kTypeDeletion && is_bottom) {
            merger.Next();
            continue;
        }

        if (!builder) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                cur_file_num = NewFileNumber();
            }
            std::string path = SSTableFileName(cur_file_num);
            unique_file_t of_handle = OpenFile(path, "wb");
            if (!of_handle) {
                return Status::IOError("cannot create output SSTable");
            }
            builder = new SSTableBuilder(options_, std::move(of_handle));
            cur_smallest = user_key;
        }

        Status s = builder->AddWithFilterKey(ikey, ival, user_key);
        if (!s.ok()) {
            delete builder;
            return s;
        }

        if (builder->FileSize() >= options_.max_file_size) {
            const std::string saved_largest = user_key;
            s = finish_output();
            if (!s.ok()) {
                return s;
            }
            outputs.back().largest_key = saved_largest;
        }

        merger.Next();
    }

    if (builder) {
        const std::string saved_largest = prev_user_key;
        Status s = finish_output();
        if (!s.ok()) {
            return s;
        }
        if (!outputs.empty()) {
            outputs.back().largest_key = saved_largest;
        }
    }

    VersionEdit edit;
    for (const auto& meta : input.level_files) {
        edit.RemoveFile(input.level, meta.file_number);
    }
    for (const auto& meta : input.level_plus1_files) {
        edit.RemoveFile(target_level, meta.file_number);
    }
    for (const auto& output : outputs) {
        FileMetaData meta;
        meta.file_number = output.file_number;
        meta.file_size = output.file_size;
        meta.smallest_key = output.smallest_key;
        meta.largest_key = output.largest_key;
        edit.AddFile(target_level, meta);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        edit.SetNextFileNumber(next_file_number_);
        edit.SetLastSequence(sequence_);
        edit.SetLogNumber(log_number_);
        Status s = LogAndApply(&edit);
        if (!s.ok()) {
            return s;
        }
        for (const auto& meta : input.level_files) {
            RemoveTableReader(meta.file_number);
        }
        for (const auto& meta : input.level_plus1_files) {
            RemoveTableReader(meta.file_number);
        }
    }

    for (const auto& meta : input.level_files) {
        std::filesystem::remove(SSTableFileName(meta.file_number));
    }
    for (const auto& meta : input.level_plus1_files) {
        std::filesystem::remove(SSTableFileName(meta.file_number));
    }

    return Status::OK();
}

bool DBImpl::NeedsCompactionLocked() const {
    CompactionInput input;
    return CompactionPicker::PickCompaction(current_version_, options_, &input);
}

void DBImpl::ScheduleBackgroundWorkLocked() {
    background_cv_.notify_one();
}

void DBImpl::BackgroundWorkerLoop() {
    while (true) {
        std::unique_lock<std::mutex> lock(mutex_);
        background_cv_.wait(lock, [&]() {
            return shutting_down_ || imm_ != nullptr || NeedsCompactionLocked();
        });

        if (!background_status_.ok()) {
            flush_cv_.notify_all();
            if (shutting_down_) {
                return;
            }
            background_cv_.wait(lock, [&]() { return shutting_down_; });
            continue;
        }

        if (imm_) {
            const MemTable* immutable = imm_.get();
            const uint64_t file_number = NewFileNumber();
            const uint64_t wal_to_delete = imm_log_number_;
            lock.unlock();

            FileMetaData meta;
            Status s = BuildLevel0Table(*immutable, file_number, &meta);

            lock.lock();
            if (!s.ok()) {
                background_status_ = s;
                flush_cv_.notify_all();
                continue;
            }

            VersionEdit edit;
            edit.AddFile(0, meta);
            edit.SetNextFileNumber(next_file_number_);
            edit.SetLastSequence(sequence_);
            edit.SetLogNumber(log_number_);
            s = LogAndApply(&edit);
            if (!s.ok()) {
                background_status_ = s;
                flush_cv_.notify_all();
                continue;
            }

            imm_.reset();
            imm_log_number_ = 0;
            ScheduleBackgroundWorkLocked();
            flush_cv_.notify_all();
            lock.unlock();

            if (wal_to_delete != 0) {
                std::error_code ec;
                std::filesystem::remove(WALFileName(wal_to_delete), ec);
            }
            continue;
        }

        CompactionInput input;
        Version version_snapshot = current_version_;
        if (!CompactionPicker::PickCompaction(version_snapshot, options_, &input)) {
            if (shutting_down_) {
                return;
            }
            continue;
        }

        lock.unlock();
        Status s = DoCompactionWork(input, version_snapshot);
        lock.lock();
        if (!s.ok()) {
            background_status_ = s;
        }
        flush_cv_.notify_all();
        if (shutting_down_ && !imm_ && !NeedsCompactionLocked()) {
            return;
        }
    }
}

} // namespace zephyrkv
