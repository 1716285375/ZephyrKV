#pragma once

#include "db/version.h"
#include "lsm/options.h"
#include "lsm/status.h"
#include <cstdint>
#include <string>
#include <vector>

namespace zephyrkv {

// Describes which files are involved in a single compaction.
struct CompactionInput {
    int level = -1;                            // source level
    std::vector<FileMetaData> level_files;     // files from source level
    std::vector<FileMetaData> level_plus1_files; // overlapping files from target level
};

// Picks which compaction to run, and collects the involved files.
class CompactionPicker {
public:
    // Check whether any compaction is needed and fill `input`.
    // Returns true if a compaction was picked.
    static bool PickCompaction(const Version& version,
                               const Options& options,
                               CompactionInput* input);

private:
    // Collect all L0 files whose key range overlaps [smallest, largest].
    static void GetOverlappingL0Files(const Version& version,
                                      const std::string& smallest,
                                      const std::string& largest,
                                      std::vector<FileMetaData>* files);

    // Collect L(level) files whose key range overlaps [smallest, largest].
    static void GetOverlappingFiles(const Version& version, int level,
                                    const std::string& smallest,
                                    const std::string& largest,
                                    std::vector<FileMetaData>* files);
};

}  // namespace zephyrkv
