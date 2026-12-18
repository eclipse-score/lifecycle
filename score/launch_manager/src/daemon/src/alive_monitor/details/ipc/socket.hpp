/********************************************************************************
 * Copyright (c) 2026 Contributors to the Eclipse Foundation
 *
 * See the NOTICE file(s) distributed with this work for additional
 * information regarding copyright ownership.
 *
 * This program and the accompanying materials are made available under the
 * terms of the Apache License Version 2.0 which is available at
 * https://www.apache.org/licenses/LICENSE-2.0
 *
 * SPDX-License-Identifier: Apache-2.0
 ********************************************************************************/

#ifndef IPC_DROPIN_SOCKET_HPP_
#define IPC_DROPIN_SOCKET_HPP_

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <new>
#include <string>
#include <string_view>

#include "score/mw/launch_manager/alive_monitor/details/ipc/ringbuffer.hpp"

namespace score::mw::lifecycle::internal::saf::ipc
{
enum class ReturnCode
{
    kOk,
    kError,
    kQueueEmpty,
    kPermissionDenied,
    kQueueStateCorrupt,
};

template <std::size_t ElementSize, std::size_t Capacity>
class Socket
{
  public:
    ReturnCode create(const char* name, mode_t mode)
    {
        name_ = name;
        if (name_.size() > 0 && name_[0] != '/')
        {
            name_ = "/" + name_;
        }

        // shm_open will reopen shmem files if they already exist
        // need to perform this check explicitly beforehand
        if (exists(name_, mode))
        {
            // shm was likely not cleaned up from last run (e.g. due to a crash)
            if (shm_unlink(name_.c_str()) != 0)
            {
                if (errno == EACCES)
                {
                    return ReturnCode::kPermissionDenied;
                }
                return ReturnCode::kError;
            }
        }

        const int fd = shm_open(name_.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, mode);
        if (fd < 0)
        {
            if (errno == EACCES)
            {
                return ReturnCode::kPermissionDenied;
            }
            return ReturnCode::kError;
        }
        owns_shared_memory_ = true;
        const std::size_t bytes = sizeof(RingBuffer<Capacity, ElementSize>);
        if (ftruncate(fd, bytes) != 0)
        {
            const int ftruncate_errno = errno;
            ::close(fd);
            cleanup();
            if (ftruncate_errno == EACCES || ftruncate_errno == EPERM)
            {
                return ReturnCode::kPermissionDenied;
            }
            return ReturnCode::kError;
        }
        void* mapped_ptr = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        const int mmap_errno = errno;
        // The mapping stays valid after closing the fd. Close it right away, as every open fd slows down process
        // launching on QNX.
        ::close(fd);
        if (mapped_ptr == MAP_FAILED)
        {
            cleanup();
            if (mmap_errno == EACCES || mmap_errno == EPERM)
            {
                return ReturnCode::kPermissionDenied;
            }
            return ReturnCode::kError;
        }
        // Start the object's lifetime in the mapped (zero-filled) storage; only the creator constructs.
        buffer_ = ::new (mapped_ptr) score::mw::lifecycle::internal::saf::ipc::RingBuffer<Capacity, ElementSize>();
        buffer_->initialize();
        return ReturnCode::kOk;
    }

    ReturnCode connect(const char* name) noexcept
    {
        name_ = name;
        if (name_.size() > 0 && name_[0] != '/')
        {
            name_ = "/" + name_;
        }

        const int fd = shm_open(name_.c_str(), O_RDWR | O_CLOEXEC, 0);
        if (fd < 0)
        {
            if (errno == EACCES)
            {
                return ReturnCode::kPermissionDenied;
            }
            return ReturnCode::kError;
        }
        const std::size_t bytes = sizeof(RingBuffer<Capacity, ElementSize>);
        void* mapped_ptr = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        const int mmap_errno = errno;
        // The mapping stays valid after closing the fd. Close it right away, as every open fd slows down process
        // launching on QNX.
        ::close(fd);
        if (mapped_ptr == MAP_FAILED)
        {
            if (mmap_errno == EACCES || mmap_errno == EPERM)
            {
                return ReturnCode::kPermissionDenied;
            }
            return ReturnCode::kError;
        }
        buffer_ = static_cast<RingBuffer<Capacity, ElementSize>*>(mapped_ptr);

        // Reject a creator built with a different capacity or element size: its slots would be laid out differently.
        if (!buffer_->isInitialized() || !buffer_->hasLayout())
        {
            return ReturnCode::kError;
        }
        return ReturnCode::kOk;
    }

    void close() noexcept
    {
        if (buffer_)
        {
            munmap(static_cast<void*>(buffer_), sizeof(RingBuffer<Capacity, ElementSize>));
            buffer_ = nullptr;
        }
        cleanup();
    }

    std::string_view getName() const noexcept
    {
        return name_;
    }

    bool getOverflowFlag(bool reset = false) noexcept
    {
        if (!buffer_)
        {
            return false;
        }
        return buffer_->getOverflowFlag(reset);
    }

    template <class Payload, typename... Args>
    ReturnCode trySendEmplace(Args&&... args)
    {
        static_assert(std::is_trivially_copyable<Payload>::value, "Payload must be trivially copyable");
        if (!buffer_)
        {
            return ReturnCode::kError;
        }
        return buffer_->template tryEmplace<Payload>(std::forward<Args>(args)...) ? ReturnCode::kOk
                                                                                  : ReturnCode::kError;
    }

    template <class Payload>
    ReturnCode tryPeek(Payload*& elem)
    {
        if (!buffer_)
        {
            return ReturnCode::kError;
        }
        if (buffer_->empty())
        {
            return ReturnCode::kQueueEmpty;
        }
        if (buffer_->template tryPeek<Payload>(elem))
        {
            return ReturnCode::kOk;
        }
        return ReturnCode::kError;
    }

    ReturnCode tryPop()
    {
        if (!buffer_)
        {
            return ReturnCode::kError;
        }
        return buffer_->tryPop() ? ReturnCode::kOk : ReturnCode::kError;
    }

    template <class Payload>
    ReturnCode tryReceive(Payload& elem)
    {
        if (!buffer_)
        {
            return ReturnCode::kQueueStateCorrupt;
        }
        if (buffer_->empty())
        {
            return ReturnCode::kQueueEmpty;
        }
        return buffer_->tryDequeue(elem) ? ReturnCode::kOk : ReturnCode::kError;
    }

    template <class Payload>
    ReturnCode trySend(Payload& elem)
    {
        if (!buffer_)
        {
            return ReturnCode::kError;
        }
        return buffer_->tryEnqueue(elem) ? ReturnCode::kOk : ReturnCode::kError;
    }

    Socket() = default;
    ~Socket() noexcept
    {
        close();
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&&) = delete;
    Socket& operator=(Socket&&) = delete;

  private:
    void cleanup() noexcept
    {
        if (owns_shared_memory_ && !name_.empty())
        {
            shm_unlink(name_.c_str());
            owns_shared_memory_ = false;
        }
    }

    bool owns_shared_memory_{false};
    std::string name_;
    RingBuffer<Capacity, ElementSize>* buffer_{nullptr};

    /// @brief Check if a shared memory file with given path already exists
    /// @param [in] f_name The name of shared memory file
    /// @param [in] f_mode The permission bits of shared memory file
    /// @return True if shmem file already exists, else false
    static bool exists(const std::string& f_name, mode_t f_mode) noexcept(false)
    {
        // Try opening the shmem without creating it to check if shmem files already exist
        auto fd = shm_open(f_name.c_str(), O_RDONLY, f_mode);
        if (fd >= 0)
        {
            ::close(fd);
            return true;
        }
        return false;
    }
};

}  // namespace score::mw::lifecycle::internal::saf::ipc

#endif
