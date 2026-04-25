#pragma once

#include "lsm/db.h"
#include "lsm/status.h"
#include "memtable/skiplist.h"
#include "util/coding.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>

namespace zephyrkv {

// Internal key = user_key (variable) + tag (8 bytes, fixed LE).
// tag = (sequence << 8) | type
//
// InternalKeyComparator orders by:
//   1. user_key ascending (lexicographic)
//   2. sequence  descending (higher sequence = newer = sorts first)
//   3. type      descending (tie-breaker, kTypeValue > kTypeDeletion)

inline uint64_t PackSequenceAndType(SequenceNumber seq, ValueType type) {
    return (seq << 8) | static_cast<uint8_t>(type);
}

// Build a full internal key from components.
inline std::string BuildInternalKey(const std::string& user_key,
                                    SequenceNumber seq, ValueType type) {
    std::string result = user_key;
    char buf[8];
    EncodeFixed64(buf, PackSequenceAndType(seq, type));
    result.append(buf, 8);
    return result;
}

// Extract the user key portion (everything except the trailing 8 bytes).
inline std::string ExtractUserKey(const std::string& internal_key) {
    assert(internal_key.size() >= 8);
    return internal_key.substr(0, internal_key.size() - 8);
}

// Extract the raw tag.
inline uint64_t ExtractTag(const std::string& internal_key) {
    assert(internal_key.size() >= 8);
    return DecodeFixed64(internal_key.data() + internal_key.size() - 8);
}

inline SequenceNumber ExtractSequence(const std::string& internal_key) {
    return ExtractTag(internal_key) >> 8;
}

inline ValueType ExtractValueType(const std::string& internal_key) {
    return static_cast<ValueType>(ExtractTag(internal_key) & 0xFF);
}

// Comparator for internal keys used inside the MemTable's SkipList.
int InternalKeyCompare(const std::string& a, const std::string& b);

// MemTable: wraps SkipList with internal key encoding.
class MemTable {
public:
    explicit MemTable();
    ~MemTable() = default;

    MemTable(const MemTable&) = delete;
    MemTable& operator=(const MemTable&) = delete;

    void Put(const std::string& key, const std::string& value,
             SequenceNumber seq);
    void Delete(const std::string& key, SequenceNumber seq);

    // Returns OK + value if the key has a live value.
    // Returns NotFound if the key is absent or was deleted.
    // If `tombstone_found` is non-null, it is set to true when a deletion
    // marker was found (meaning the caller should stop searching lower levels).
    Status Get(const std::string& key, std::string* value,
               bool* tombstone_found = nullptr) const;

    size_t ApproximateMemoryUsage() const { return skiplist_.MemoryUsage(); }

    bool IsFull(size_t limit) const {
        return ApproximateMemoryUsage() >= limit;
    }

    size_t Count() const { return skiplist_.Count(); }

    // Iterator for flushing.  Keys are internal keys ordered by
    // InternalKeyComparator (user_key ASC, sequence DESC).
    SkipList::Iterator NewIterator() const {
        return SkipList::Iterator(&skiplist_);
    }

private:
    SkipList skiplist_;
};

}  // namespace zephyrkv
