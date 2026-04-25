#pragma once

#include "lsm/status.h"
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>

namespace zephyrkv {

// ---------------------------------------------------------------------------
// RAII wrapper for std::FILE*.
//
// Hand-rolled `fclose` calls are a classic source of leaked descriptors
// whenever an error path forgets the cleanup.  unique_file_t binds the
// lifetime of the handle to a std::unique_ptr so the file is closed
// deterministically when the owner goes out of scope, including on
// early returns and exceptions.
//
// Sinks that take ownership of the handle (WalWriter, WalReader,
// SSTableBuilder) accept a unique_file_t by value — callers hand the
// handle over with std::move, making the transfer of ownership explicit.
// ---------------------------------------------------------------------------
struct FileCloser {
    void operator()(std::FILE* f) const noexcept {
        if (f) std::fclose(f);
    }
};

using unique_file_t = std::unique_ptr<std::FILE, FileCloser>;

// Open a file in the given fopen-style mode.  Returns an empty
// unique_file_t on failure — callers should check with `if (handle)`.
[[nodiscard]] inline unique_file_t OpenFile(const std::string& path,
                                            const char* mode) noexcept {
    return unique_file_t{std::fopen(path.c_str(), mode)};
}

// Same as above but composes a Status error for uniform error reporting.
[[nodiscard]] inline Status OpenFileOrError(const std::string& path,
                                             const char* mode,
                                             unique_file_t* out,
                                             std::string_view what) {
    unique_file_t h = OpenFile(path, mode);
    if (!h) {
        std::string msg;
        msg.reserve(what.size() + 2 + path.size());
        msg.append(what);
        msg.append(": ");
        msg.append(path);
        return Status::IOError(msg);
    }
    *out = std::move(h);
    return Status::OK();
}

}  // namespace zephyrkv
