#include "memtable/memtable.h"
#include <cassert>
#include <cstring>

namespace zephyrkv {

int InternalKeyCompare(const std::string& a, const std::string& b) {
    assert(a.size() >= 8 && b.size() >= 8);

    // Compare user_key portions (everything except the trailing 8 bytes).
    size_t ua_len = a.size() - 8;
    size_t ub_len = b.size() - 8;
    size_t min_len = (ua_len < ub_len) ? ua_len : ub_len;
    int r = std::memcmp(a.data(), b.data(), min_len);
    if (r == 0) {
        if (ua_len < ub_len) r = -1;
        else if (ua_len > ub_len) r = +1;
    }
    if (r != 0) return r;

    // Same user_key — compare by tag descending (higher sequence first).
    uint64_t tag_a = DecodeFixed64(a.data() + ua_len);
    uint64_t tag_b = DecodeFixed64(b.data() + ub_len);
    if (tag_a > tag_b) return -1;  // higher tag sorts first
    if (tag_a < tag_b) return +1;
    return 0;
}

// ---------- MemTable ----------

MemTable::MemTable()
    : skiplist_(InternalKeyCompare) {}

void MemTable::Put(const std::string& key, const std::string& value,
                   SequenceNumber seq) {
    skiplist_.Insert(BuildInternalKey(key, seq, kTypeValue), value);
}

void MemTable::Delete(const std::string& key, SequenceNumber seq) {
    skiplist_.Insert(BuildInternalKey(key, seq, kTypeDeletion), "");
}

Status MemTable::Get(const std::string& key, std::string* value,
                     bool* tombstone_found) const {
    if (tombstone_found) *tombstone_found = false;

    // Build a lookup key with max sequence so Seek lands on the newest
    // entry for this user_key (the comparator puts higher seq first).
    std::string lookup = BuildInternalKey(key, UINT64_MAX >> 8, kTypeValue);

    SkipList::Iterator it(&skiplist_);
    it.Seek(lookup);

    if (it.Valid()) {
        std::string found_user_key = ExtractUserKey(it.key());
        if (found_user_key == key) {
            if (ExtractValueType(it.key()) == kTypeValue) {
                *value = it.value();
                return Status::OK();
            }
            // Found a deletion tombstone — caller must stop searching.
            if (tombstone_found) *tombstone_found = true;
            return Status::NotFound(key);
        }
    }

    return Status::NotFound(key);
}

}  // namespace zephyrkv
