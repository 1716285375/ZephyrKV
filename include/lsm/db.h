#pragma once

#include "lsm/options.h"
#include "lsm/status.h"
#include <cstdint>
#include <string>

namespace zephyrkv {

// Abstract database interface.
//
// Implementations own a MemTable + immutable MemTable queue, a WAL, and
// a stack of SSTables organised into LSM levels.  Instances are created
// via DB::Open and must be deleted by the caller; destruction flushes
// outstanding writes and closes the WAL.
//
// Thread safety: implementations are expected to be safe for concurrent
// readers and a single writer.  External synchronisation is required
// for concurrent writers.
class DB {
public:
    // Opens (or creates) the database at `dbname`.
    //
    // On success, `*dbptr` is set to a heap-allocated DB instance whose
    // ownership is transferred to the caller.  On failure, `*dbptr` is
    // left untouched and the returned Status carries the error.
    //
    // The returned handle must be `delete`d by the caller before the
    // process exits to ensure the WAL is flushed.
    [[nodiscard]] static Status Open(const Options& options,
                                      const std::string& dbname,
                                      DB** dbptr);

    DB() = default;
    virtual ~DB() = default;

    DB(const DB&) = delete;
    DB& operator=(const DB&) = delete;

    // Inserts or overwrites the value at `key`.  Durability of the write
    // depends on `Options::sync`: with sync==true the WAL is fsynced
    // before returning.
    [[nodiscard]] virtual Status Put(const std::string& key,
                                      const std::string& value) = 0;

    // Looks up `key`.  Returns OK with `*value` populated when found,
    // Status::NotFound otherwise.  Implementations must consult the
    // MemTable, immutable MemTable queue, and every level in order to
    // respect the most recent sequence number.
    [[nodiscard]] virtual Status Get(const std::string& key,
                                      std::string* value) = 0;

    // Inserts a deletion tombstone for `key`.  Returns OK whether or
    // not the key previously existed — Delete is semantically the same
    // as Put(key, tombstone) and the physical removal happens later
    // during compaction.
    [[nodiscard]] virtual Status Delete(const std::string& key) = 0;
};

// Value types stored alongside the user key in internal keys.
// The numeric values are persisted in SSTables and the WAL, so they
// must never be reordered or reused.
enum ValueType : uint8_t {
    kTypeDeletion = 0,
    kTypeValue    = 1,
};

// Sequence number: 8-byte globally incrementing counter.  Higher
// numbers are newer; the top 56 bits of the internal-key tag carry it
// while the bottom 8 bits carry the ValueType.
using SequenceNumber = uint64_t;

}  // namespace zephyrkv
