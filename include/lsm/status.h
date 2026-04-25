#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace zephyrkv {

// Represents the outcome of an operation.  `OK` is the success state;
// everything else carries a machine-readable code and a human-readable
// message.  Modelled after LevelDB's Status: the OK path costs zero
// heap allocations.
//
// C++20 notes:
//   * Factory methods take `std::string_view` so callers can pass
//     string literals, `std::string`, or any contiguous char range
//     without forcing an allocation at the API boundary.
//   * Accessors are [[nodiscard]] — forgetting to inspect a Status is
//     almost always a bug, and the attribute makes the compiler flag it.
//   * The error-code enum is part of the public API so callers can
//     branch with `switch` on `Status::code()` instead of a cascade of
//     boolean predicates.
class Status {
public:
    enum class Code : uint8_t {
        kOK              = 0,
        kNotFound        = 1,
        kCorruption      = 2,
        kIOError         = 3,
        kNotSupported    = 4,
        kInvalidArgument = 5,
    };

    Status() = default;

    [[nodiscard]] static Status OK() { return {}; }

    [[nodiscard]] static Status NotFound(std::string_view msg) {
        return Status(Code::kNotFound, msg);
    }
    [[nodiscard]] static Status Corruption(std::string_view msg) {
        return Status(Code::kCorruption, msg);
    }
    [[nodiscard]] static Status IOError(std::string_view msg) {
        return Status(Code::kIOError, msg);
    }
    [[nodiscard]] static Status NotSupported(std::string_view msg) {
        return Status(Code::kNotSupported, msg);
    }
    [[nodiscard]] static Status InvalidArgument(std::string_view msg) {
        return Status(Code::kInvalidArgument, msg);
    }

    [[nodiscard]] bool ok() const noexcept { return !state_; }
    [[nodiscard]] bool IsNotFound()   const noexcept { return code() == Code::kNotFound; }
    [[nodiscard]] bool IsCorruption() const noexcept { return code() == Code::kCorruption; }
    [[nodiscard]] bool IsIOError()    const noexcept { return code() == Code::kIOError; }

    [[nodiscard]] Code code() const noexcept {
        if (!state_) return Code::kOK;
        return static_cast<Code>((*state_)[0]);
    }

    [[nodiscard]] std::string_view message() const noexcept {
        if (!state_) return {};
        return std::string_view{state_->data() + 1, state_->size() - 1};
    }

    [[nodiscard]] std::string ToString() const {
        if (ok()) return "OK";
        std::string_view prefix;
        switch (code()) {
            case Code::kOK:              prefix = "OK";               break;
            case Code::kNotFound:        prefix = "NotFound: ";       break;
            case Code::kCorruption:      prefix = "Corruption: ";     break;
            case Code::kIOError:         prefix = "IOError: ";        break;
            case Code::kNotSupported:    prefix = "NotSupported: ";   break;
            case Code::kInvalidArgument: prefix = "InvalidArgument: ";break;
        }
        std::string result;
        result.reserve(prefix.size() + message().size());
        result.append(prefix);
        result.append(message());
        return result;
    }

private:
    // state_ layout: [code (1 byte)][message bytes...]
    // nullptr means OK — zero allocation on the success path.
    std::shared_ptr<const std::string> state_;

    Status(Code code, std::string_view msg) {
        auto s = std::make_shared<std::string>(1, static_cast<char>(code));
        s->append(msg);
        state_ = std::move(s);
    }
};

}  // namespace zephyrkv
