#include "compaction/compaction.h"
#include <algorithm>

namespace zephyrkv {

bool CompactionPicker::PickCompaction(const Version& version,
                                      const Options& options,
                                      CompactionInput* input) {
    // --- Priority 1: Level-0 file count trigger ---
    const auto& l0 = version.GetFiles(0);
    if (static_cast<int>(l0.size()) >= options.level0_compaction_trigger) {
        input->level = 0;

        // Start with the oldest L0 file (last in list, since L0 is sorted
        // newest-first by file number).
        const FileMetaData& seed = l0.back();
        std::string smallest = seed.smallest_key;
        std::string largest  = seed.largest_key;

        // Expand to all L0 files that overlap this range (iterate until
        // the range stabilises because L0 ranges can overlap).
        GetOverlappingL0Files(version, smallest, largest, &input->level_files);

        // Recompute the full range of the selected L0 files.
        for (const auto& f : input->level_files) {
            if (f.smallest_key < smallest) smallest = f.smallest_key;
            if (f.largest_key  > largest)  largest  = f.largest_key;
        }

        // Find overlapping files in Level-1.
        GetOverlappingFiles(version, 1, smallest, largest,
                            &input->level_plus1_files);
        return true;
    }

    // --- Priority 2: Level-1+ size trigger ---
    size_t level_max = options.level1_max_bytes;
    for (int lvl = 1; lvl < Version::kMaxLevel - 1; ++lvl) {
        const auto& files = version.GetFiles(lvl);
        uint64_t total = 0;
        for (const auto& f : files) total += f.file_size;

        if (total > level_max) {
            input->level = lvl;

            // Pick the first file (simple heuristic).
            input->level_files.push_back(files.front());

            std::string smallest = files.front().smallest_key;
            std::string largest  = files.front().largest_key;

            GetOverlappingFiles(version, lvl + 1, smallest, largest,
                                &input->level_plus1_files);
            return true;
        }
        level_max *= 10;  // each subsequent level 10× larger
    }

    return false;
}

void CompactionPicker::GetOverlappingL0Files(
        const Version& version,
        const std::string& smallest,
        const std::string& largest,
        std::vector<FileMetaData>* files) {
    files->clear();
    std::string lo = smallest;
    std::string hi = largest;

    // Iterate until stable, because including a new L0 file can widen the
    // range and bring in yet more L0 files.
    bool changed = true;
    while (changed) {
        changed = false;
        files->clear();
        for (const auto& f : version.GetFiles(0)) {
            if (f.smallest_key > hi || f.largest_key < lo) continue;
            files->push_back(f);
            if (f.smallest_key < lo) { lo = f.smallest_key; changed = true; }
            if (f.largest_key  > hi) { hi = f.largest_key;  changed = true; }
        }
    }
}

void CompactionPicker::GetOverlappingFiles(
        const Version& version, int level,
        const std::string& smallest,
        const std::string& largest,
        std::vector<FileMetaData>* files) {
    files->clear();
    for (const auto& f : version.GetFiles(level)) {
        if (f.smallest_key > largest || f.largest_key < smallest) continue;
        files->push_back(f);
    }
}

}  // namespace zephyrkv
