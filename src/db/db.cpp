#include "lsm/db.h"
#include "db/db_impl.h"

namespace zephyrkv {

Status DB::Open(const Options& options, const std::string& dbname, DB** dbptr) {
    *dbptr = nullptr;

    // Build an Options with db_path set.
    Options opts = options;
    if (!dbname.empty()) {
        opts.db_path = dbname;
    }

    // Reject obviously bogus configurations before touching the disk.
    if (Status vs = opts.Validate(); !vs.ok()) {
        return vs;
    }

    DBImpl* impl = nullptr;
    Status s = DBImpl::Open(opts, &impl);
    if (s.ok()) {
        *dbptr = impl;
    }
    return s;
}

}  // namespace zephyrkv
