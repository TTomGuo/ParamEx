#pragma once
#include <memory>

namespace px {
// File clients can own a kernel handle without importing Windows macros.
struct CloseKernelHandle {
    void operator()(void* handle) const noexcept;
};
using UniqueHandle = std::unique_ptr<void, CloseKernelHandle>;

// CreateFile reports failure with INVALID_HANDLE_VALUE. Other kernel APIs return null.
UniqueHandle fileHandle(void* file) noexcept;
} // namespace px
