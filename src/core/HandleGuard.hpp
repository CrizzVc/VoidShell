#pragma once

#include <windows.h>
#include <cstddef>
#include <utility>

namespace voidshell {

class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE handle) noexcept : handle_(handle) {}

    ~UniqueHandle() noexcept { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset(std::exchange(other.handle_, nullptr));
        }
        return *this;
    }

    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

    void reset(HANDLE next = nullptr) noexcept {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
        }
        handle_ = next;
    }

private:
    HANDLE handle_ = nullptr;
};

class RemoteBuffer {
public:
    RemoteBuffer() noexcept = default;

    RemoteBuffer(HANDLE process, std::size_t size, DWORD protect = PAGE_READWRITE) noexcept
        : process_(process), size_(size) {
        if (process_ && size_ > 0) {
            ptr_ = ::VirtualAllocEx(process_, nullptr, size_, MEM_COMMIT | MEM_RESERVE, protect);
        }
    }

    ~RemoteBuffer() noexcept { reset(); }

    RemoteBuffer(const RemoteBuffer&) = delete;
    RemoteBuffer& operator=(const RemoteBuffer&) = delete;

    RemoteBuffer(RemoteBuffer&& other) noexcept
        : process_(std::exchange(other.process_, nullptr)),
          ptr_(std::exchange(other.ptr_, nullptr)),
          size_(std::exchange(other.size_, 0)) {}

    RemoteBuffer& operator=(RemoteBuffer&& other) noexcept {
        if (this != &other) {
            reset();
            process_ = std::exchange(other.process_, nullptr);
            ptr_ = std::exchange(other.ptr_, nullptr);
            size_ = std::exchange(other.size_, 0);
        }
        return *this;
    }

    void* get() const noexcept { return ptr_; }
    std::size_t size() const noexcept { return size_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    void reset() noexcept {
        if (process_ && ptr_) {
            ::VirtualFreeEx(process_, ptr_, 0, MEM_RELEASE);
        }
        process_ = nullptr;
        ptr_ = nullptr;
        size_ = 0;
    }

private:
    HANDLE process_ = nullptr;
    void* ptr_ = nullptr;
    std::size_t size_ = 0;
};

} // namespace voidshell
