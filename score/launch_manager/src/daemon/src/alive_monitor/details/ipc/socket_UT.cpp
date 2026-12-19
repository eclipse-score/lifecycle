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

#include "score/mw/launch_manager/alive_monitor/details/ipc/socket.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cerrno>
#include <cstdint>
#include <string>

#include "tests/utils/mocks/mock_syscalls.hpp"

namespace score::mw::lifecycle::internal::saf::ipc
{

namespace
{

using ::testing::_;
using ::testing::Invoke;
using ::testing::NiceMock;
using ::testing::SetErrnoAndReturn;
using ::testing::Truly;

bool isCreate(int oflag)
{
    return (oflag & O_CREAT) != 0;
}

bool isConnect(int oflag)
{
    return (oflag & O_CREAT) == 0 && (oflag & O_RDWR) != 0;
}

struct Item
{
    explicit Item(std::uint64_t v = 0U) noexcept : value(v)
    {
    }
    std::uint64_t value;
};

using TestSocket = Socket<sizeof(Item), 4U>;

class SocketTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        name_ = "socket_ut_" + std::to_string(::getpid());
        shm_unlink(("/" + name_).c_str());
        g_syscall_mock = std::make_unique<NiceMock<SyscallMock>>();
        // Everything the socket calls goes to the real implementation unless a test injects a fault
        ON_CALL(*g_syscall_mock, shm_open).WillByDefault(Invoke(__real_shm_open));
        ON_CALL(*g_syscall_mock, shm_unlink).WillByDefault(Invoke(__real_shm_unlink));
        ON_CALL(*g_syscall_mock, ftruncate).WillByDefault(Invoke(__real_ftruncate));
        ON_CALL(*g_syscall_mock, mmap).WillByDefault(Invoke(__real_mmap));
        ON_CALL(*g_syscall_mock, munmap).WillByDefault(Invoke(__real_munmap));
        ON_CALL(*g_syscall_mock, close).WillByDefault(Invoke(__real_close));
        ON_CALL(*g_syscall_mock, fstat).WillByDefault(Invoke(__real_fstat));
        ON_CALL(*g_syscall_mock, getpid).WillByDefault(Invoke(__real_getpid));
        ON_CALL(*g_syscall_mock, access).WillByDefault(Invoke(__real_access));
    }
    void TearDown() override
    {
        g_syscall_mock.reset();
        shm_unlink(("/" + name_).c_str());
    }

    void failShmUnlink(int err)
    {
        ON_CALL(*g_syscall_mock, shm_unlink).WillByDefault(SetErrnoAndReturn(err, -1));
    }
    void failShmCreate(int err)
    {
        ON_CALL(*g_syscall_mock, shm_open(_, Truly(isCreate), _)).WillByDefault(SetErrnoAndReturn(err, -1));
    }
    void failShmConnect(int err)
    {
        ON_CALL(*g_syscall_mock, shm_open(_, Truly(isConnect), _)).WillByDefault(SetErrnoAndReturn(err, -1));
    }
    void failFtruncate(int err)
    {
        ON_CALL(*g_syscall_mock, ftruncate).WillByDefault(SetErrnoAndReturn(err, -1));
    }
    void failMmap(int err)
    {
        ON_CALL(*g_syscall_mock, mmap).WillByDefault(SetErrnoAndReturn(err, MAP_FAILED));
    }

    std::string name_;
};

TEST_F(SocketTest, CreateAddsLeadingSlashAndConnectWorks)
{
    RecordProperty("Description", "Names without a leading slash get one; a client can connect and exchange data.");
    TestSocket server;
    TestSocket client;
    ASSERT_EQ(server.create(name_.c_str(), 0600), ReturnCode::kOk);
    EXPECT_EQ(server.getName(), "/" + name_);
    ASSERT_EQ(client.connect(name_.c_str()), ReturnCode::kOk);
    Item in(42U);
    Item out{};
    EXPECT_EQ(client.trySend(in), ReturnCode::kOk);
    EXPECT_EQ(server.tryReceive(out), ReturnCode::kOk);
    EXPECT_EQ(out.value, 42U);
}

TEST_F(SocketTest, CreateReplacesStaleSharedMemory)
{
    RecordProperty("Description", "An already existing shared memory object is unlinked and recreated.");
    TestSocket stale;
    TestSocket fresh;
    ASSERT_EQ(stale.create(("/" + name_).c_str(), 0600), ReturnCode::kOk);
    Item marker{42U};
    ASSERT_EQ(stale.trySend(marker), ReturnCode::kOk);
    ASSERT_EQ(fresh.create(("/" + name_).c_str(), 0600), ReturnCode::kOk);
    Item out{};
    EXPECT_EQ(fresh.tryReceive(out), ReturnCode::kQueueEmpty);
    ASSERT_EQ(stale.tryReceive(out), ReturnCode::kOk);
    EXPECT_EQ(out.value, marker.value);
}

TEST_F(SocketTest, CreateReportsUnlinkFailure)
{
    RecordProperty("Description", "A failing unlink of stale shared memory maps EACCES to kPermissionDenied.");
    TestSocket stale;
    ASSERT_EQ(stale.create(name_.c_str(), 0600), ReturnCode::kOk);
    TestSocket fresh;
    failShmUnlink(EACCES);
    EXPECT_EQ(fresh.create(name_.c_str(), 0600), ReturnCode::kPermissionDenied);
    failShmUnlink(EIO);
    EXPECT_EQ(fresh.create(name_.c_str(), 0600), ReturnCode::kError);
    ON_CALL(*g_syscall_mock, shm_unlink).WillByDefault(Invoke(__real_shm_unlink));
}

TEST_F(SocketTest, CreateReportsOpenFailure)
{
    RecordProperty("Description", "A failing shm_open maps EACCES to kPermissionDenied, others to kError.");
    TestSocket socket;
    failShmCreate(EACCES);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kPermissionDenied);
    failShmCreate(ENOMEM);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kError);
}

TEST_F(SocketTest, CreateReportsTruncateFailure)
{
    RecordProperty("Description", "A failing ftruncate maps EACCES/EPERM to kPermissionDenied, others to kError.");
    TestSocket socket;
    failFtruncate(EACCES);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kPermissionDenied);
    failFtruncate(EPERM);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kPermissionDenied);
    failFtruncate(EINVAL);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kError);
    const std::string shm_name = "/" + name_;
    const int fd = shm_open(shm_name.c_str(), O_RDONLY, 0);
    const int open_errno = errno;
    if (fd >= 0)
    {
        ::close(fd);
    }
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(open_errno, ENOENT);
}

TEST_F(SocketTest, CreateReportsMmapFailure)
{
    RecordProperty("Description", "A failing mmap maps EACCES/EPERM to kPermissionDenied, others to kError.");
    TestSocket socket;
    failMmap(EACCES);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kPermissionDenied);
    failMmap(EPERM);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kPermissionDenied);
    failMmap(ENOMEM);
    EXPECT_EQ(socket.create(name_.c_str(), 0600), ReturnCode::kError);
    const std::string shm_name = "/" + name_;
    const int fd = shm_open(shm_name.c_str(), O_RDONLY, 0);
    const int open_errno = errno;
    if (fd >= 0)
    {
        ::close(fd);
    }
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(open_errno, ENOENT);
}

TEST_F(SocketTest, ConnectReportsOpenFailure)
{
    RecordProperty("Description", "Connecting to a missing or inaccessible shared memory fails.");
    TestSocket socket;
    EXPECT_EQ(socket.connect(name_.c_str()), ReturnCode::kError);
    EXPECT_EQ(socket.connect(""), ReturnCode::kError);
}

TEST_F(SocketTest, ConnectReportsPermissionDeniedOnOpen)
{
    RecordProperty("Description", "A shm_open failing with EACCES during connect maps to kPermissionDenied.");
    TestSocket client;
    failShmConnect(EACCES);
    EXPECT_EQ(client.connect(name_.c_str()), ReturnCode::kPermissionDenied);
}

TEST_F(SocketTest, ConnectReportsMmapFailure)
{
    RecordProperty("Description", "A failing mmap during connect maps EACCES/EPERM to kPermissionDenied.");
    TestSocket server;
    ASSERT_EQ(server.create(name_.c_str(), 0600), ReturnCode::kOk);
    TestSocket client;
    failMmap(EACCES);
    EXPECT_EQ(client.connect(name_.c_str()), ReturnCode::kPermissionDenied);
    failMmap(EPERM);
    EXPECT_EQ(client.connect(name_.c_str()), ReturnCode::kPermissionDenied);
    failMmap(ENOMEM);
    EXPECT_EQ(client.connect(name_.c_str()), ReturnCode::kError);
}

TEST_F(SocketTest, ConnectRejectsUninitializedBuffer)
{
    RecordProperty("Description", "Connecting to shared memory that the server never initialized fails.");
    const std::string shm_name = "/" + name_;
    const int fd = shm_open(shm_name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
    ASSERT_GE(fd, 0);
    ASSERT_EQ(ftruncate(fd, sizeof(RingBuffer<4U, sizeof(Item)>)), 0);
    ::close(fd);
    TestSocket client;
    EXPECT_EQ(client.connect(name_.c_str()), ReturnCode::kError);
}

TEST_F(SocketTest, ConnectedSocketSupportsEmplacePeekPopAndOverflow)
{
    RecordProperty(
        "Description",
        "Emplace, peek, pop and overflow flag work on a connected socket and report empty-queue errors.");
    TestSocket server;
    ASSERT_EQ(server.create(name_.c_str(), 0600), ReturnCode::kOk);
    Item* peeked{};
    EXPECT_FALSE(server.getOverflowFlag(true));
    EXPECT_EQ(server.tryPeek(peeked), ReturnCode::kQueueEmpty);
    EXPECT_EQ(server.tryPop(), ReturnCode::kError);
    ASSERT_EQ(server.trySendEmplace<Item>(7U), ReturnCode::kOk);
    ASSERT_EQ(server.tryPeek(peeked), ReturnCode::kOk);
    ASSERT_NE(peeked, nullptr);
    EXPECT_EQ(peeked->value, 7U);
    // A payload type of a different size than the stored element is rejected
    std::uint32_t* wrong_type{};
    EXPECT_EQ(server.tryPeek(wrong_type), ReturnCode::kError);
    EXPECT_EQ(server.tryPop(), ReturnCode::kOk);
    Item out{};
    EXPECT_EQ(server.tryReceive(out), ReturnCode::kQueueEmpty);
}

TEST_F(SocketTest, TryReceiveRejectsSizeMismatch)
{
    RecordProperty(
        "Description", "tryReceive fails and keeps the element if its type size differs from the stored one.");
    TestSocket server;
    ASSERT_EQ(server.create(name_.c_str(), 0600), ReturnCode::kOk);
    ASSERT_EQ(server.trySendEmplace<Item>(7U), ReturnCode::kOk);
    std::uint32_t wrong_type{};
    EXPECT_EQ(server.tryReceive(wrong_type), ReturnCode::kError);
    Item out{};
    EXPECT_EQ(server.tryReceive(out), ReturnCode::kOk);
    EXPECT_EQ(out.value, 7U);
}

TEST_F(SocketTest, SendFailsWhenRingIsFull)
{
    RecordProperty("Description", "trySend and trySendEmplace fail on a full ring and set the overflow flag.");
    TestSocket server;
    ASSERT_EQ(server.create(name_.c_str(), 0600), ReturnCode::kOk);
    Item item(1U);
    for (std::uint32_t i{0U}; i < 4U; ++i)
    {
        ASSERT_EQ(server.trySend(item), ReturnCode::kOk);
    }
    EXPECT_EQ(server.trySend(item), ReturnCode::kError);
    EXPECT_EQ(server.trySendEmplace<Item>(2U), ReturnCode::kError);
    EXPECT_TRUE(server.getOverflowFlag(true));
}

TEST_F(SocketTest, UnconnectedSocketRejectsOperations)
{
    RecordProperty("Description", "Operations on a socket without a mapped buffer fail.");
    TestSocket socket;
    Item item{};
    Item* peeked{};
    EXPECT_EQ(socket.tryReceive(item), ReturnCode::kQueueStateCorrupt);
    EXPECT_EQ(socket.trySend(item), ReturnCode::kError);
    EXPECT_EQ(socket.tryPeek(peeked), ReturnCode::kError);
    EXPECT_EQ(socket.tryPop(), ReturnCode::kError);
    EXPECT_EQ(socket.trySendEmplace<Item>(1U), ReturnCode::kError);
    EXPECT_FALSE(socket.getOverflowFlag());
}

}  // namespace

}  // namespace score::mw::lifecycle::internal::saf::ipc
