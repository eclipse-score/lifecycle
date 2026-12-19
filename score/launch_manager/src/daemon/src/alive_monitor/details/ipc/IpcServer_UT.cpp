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

#include "score/mw/launch_manager/alive_monitor/details/ipc/IpcClient.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ipc/IpcServer.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cerrno>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "score/os/utils/acl/access_control_list.h"
#include "score/os/utils/acl/access_control_list_mock.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace score::mw::lifecycle::internal::saf::ipc
{
namespace
{

struct Payload
{
    explicit Payload(std::uint32_t v = 0U) noexcept : value(v)
    {
    }
    std::uint32_t value;
};

using Server = IpcServer<Payload, 4U>;
using Client = IpcClient<Payload, 4U>;

// Mock socket to reach error mappings not producible with real shared memory
class SocketMock
{
  public:
    MOCK_METHOD(ReturnCode, create, (const char*, mode_t));
    MOCK_METHOD(ReturnCode, connect, (const char*));
    MOCK_METHOD(void, close, ());
    MOCK_METHOD(std::string_view, getName, (), (const));
    MOCK_METHOD(bool, getOverflowFlag, ());
    MOCK_METHOD(ReturnCode, tryPop, ());
    MOCK_METHOD(ReturnCode, tryPeekMock, (Payload*&));

    // gmock cannot mock member templates, so forward to a non-template mock
    template <class P>
    ReturnCode tryPeek(P*& elem)
    {
        return tryPeekMock(elem);
    }
    template <class P, typename... Args>
    ReturnCode trySendEmplace(Args&&...)
    {
        return ReturnCode::kOk;
    }
};

using StubServer = IpcServer<Payload, 4U, SocketMock>;
using StubClient = IpcClient<Payload, 4U, SocketMock>;

constexpr uid_t kUid{2121U};

using ::testing::_;
using ::testing::Return;

TEST(IpcServerAclTest, GrantReadWriteAllowsReadAndWriteForUser)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty("Description", "Verify that grantReadWrite grants read and write permission to the given user.");

    score::os::AccessControlListMock acl;
    EXPECT_CALL(acl, AllowUser(kUid, score::os::Acl::Permission::kRead))
        .WillOnce(Return(score::cpp::expected_blank<score::os::Error>{}));
    EXPECT_CALL(acl, AllowUser(kUid, score::os::Acl::Permission::kWrite))
        .WillOnce(Return(score::cpp::expected_blank<score::os::Error>{}));

    EXPECT_TRUE(Server::grantReadWrite(acl, kUid));
}

TEST(IpcServerAclTest, GrantReadWriteFailsAndSkipsWriteIfReadFails)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty("Description", "Verify that grantReadWrite returns false and does not grant write if read fails.");

    score::os::AccessControlListMock acl;
    EXPECT_CALL(acl, AllowUser(kUid, score::os::Acl::Permission::kRead))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EINVAL))));
    EXPECT_CALL(acl, AllowUser(kUid, score::os::Acl::Permission::kWrite)).Times(0);

    EXPECT_FALSE(Server::grantReadWrite(acl, kUid));
}

TEST(IpcServerAclTest, GrantReadWriteFailsIfWriteFails)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty("Description", "Verify that grantReadWrite returns false if granting write fails.");

    score::os::AccessControlListMock acl;
    EXPECT_CALL(acl, AllowUser(kUid, score::os::Acl::Permission::kRead))
        .WillOnce(Return(score::cpp::expected_blank<score::os::Error>{}));
    EXPECT_CALL(acl, AllowUser(kUid, score::os::Acl::Permission::kWrite))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EINVAL))));

    EXPECT_FALSE(Server::grantReadWrite(acl, kUid));
}

TEST(IpcServerTest, SetAccessRightsFailsIfSharedMemoryDoesNotExist)
{
    RecordProperty(
        "Description",
        "Verify that setAccessRights returns false if the shared "
        "memory has not been created.");

    Server server;
    EXPECT_FALSE(server.setAccessRights(2121U));
}

// Probes ACL support on a scratch shared memory object, independent of the code under test
bool sharedMemorySupportsAcl(const std::string& name, uid_t uid)
{
    const int fd = shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0)
    {
        return false;
    }
    bool supported{false};
    {
        score::os::AccessControlList acl{static_cast<score::os::Acl::FileDescriptor>(fd)};
        supported = acl.AllowUser(uid, score::os::Acl::Permission::kRead).has_value();
    }
    ::close(fd);
    shm_unlink(name.c_str());
    return supported;
}

TEST(IpcServerTest, SetAccessRightsOnExistingSharedMemory)
{
    RecordProperty(
        "Description", "setAccessRights grants read and write access to the given user on the shared memory.");
    const uid_t uid{::getuid()};
    if (!sharedMemorySupportsAcl("/test_ipc_server_acl_probe_" + std::to_string(getpid()), uid))
    {
        GTEST_SKIP() << "ACLs are not supported on the shared memory file system";
    }

    Server server;
    ASSERT_EQ(server.init("test_ipc_server_set_access_" + std::to_string(getpid())), Server::EIpcInitResult::kOk);
    ASSERT_TRUE(server.setAccessRights(uid));

    const int fd = shm_open(server.getPath().data(), O_RDWR, 0);
    ASSERT_GE(fd, 0);
    const score::os::AccessControlList acl{static_cast<score::os::Acl::FileDescriptor>(fd)};
    const auto readers = acl.FindUserIdsWithPermission(score::os::Acl::Permission::kRead);
    const auto writers = acl.FindUserIdsWithPermission(score::os::Acl::Permission::kWrite);
    ::close(fd);

    ASSERT_TRUE(readers.has_value());
    ASSERT_TRUE(writers.has_value());
    EXPECT_THAT(readers.value(), ::testing::Contains(uid));
    EXPECT_THAT(writers.value(), ::testing::Contains(uid));
}

TEST(IpcServerTest, DestroyViaBasePointer)
{
    RecordProperty("Description", "Server and client objects can be deleted through a pointer to the IpcBase class.");
    using Base = IpcBase<Payload, 4U, Socket<sizeof(Payload), 4U>>;
    using StubBase = IpcBase<Payload, 4U, SocketMock>;
    std::unique_ptr<Base>{std::make_unique<Server>()}.reset();
    std::unique_ptr<Base>{std::make_unique<Client>()}.reset();
    std::unique_ptr<StubBase>{std::make_unique<StubServer>()}.reset();
    std::unique_ptr<StubBase>{std::make_unique<StubClient>()}.reset();
}

TEST(IpcServerTest, ClearOverflowResetsOverflowIndication)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty(
        "Description",
        "Verify that hasOverflow() does not consume the overflow indication, that clearOverflow() resets it, and "
        "that a later overflow is indicated again.");

    Server server;
    ASSERT_EQ(server.init("test_ipc_server_clear_overflow_" + std::to_string(getpid())), Server::EIpcInitResult::kOk);

    for (std::uint32_t i{0U}; i < 4U; ++i)
    {
        ASSERT_TRUE(server.sendEmplace(Payload{i}));
    }
    EXPECT_FALSE(server.hasOverflow());
    EXPECT_FALSE(server.sendEmplace(Payload{4U}));

    EXPECT_TRUE(server.hasOverflow());
    EXPECT_TRUE(server.hasOverflow());

    server.clearOverflow();
    EXPECT_FALSE(server.hasOverflow());

    EXPECT_FALSE(server.sendEmplace(Payload{5U}));
    EXPECT_TRUE(server.hasOverflow());
}

TEST(IpcServerTest, InitMapsPermissionDenied)
{
    RecordProperty("Description", "kPermissionDenied from the socket is reported by server init.");
    auto socket = std::make_unique<SocketMock>();
    EXPECT_CALL(*socket, create(_, _)).WillOnce(Return(ReturnCode::kPermissionDenied));
    StubServer server(std::move(socket));
    EXPECT_EQ(server.init("stub"), StubServer::EIpcInitResult::kPermissionDenied);
}

TEST(IpcServerTest, InitFailsOnGenericError)
{
    RecordProperty("Description", "A generic socket error is reported as kFailed by server init.");
    auto socket = std::make_unique<SocketMock>();
    EXPECT_CALL(*socket, create(_, _)).WillOnce(Return(ReturnCode::kError));
    StubServer server(std::move(socket));
    EXPECT_EQ(server.init("stub"), StubServer::EIpcInitResult::kFailed);
}

TEST(IpcClientTest, ClientServerExchangeData)
{
    RecordProperty("Description", "A client connects to a server, sends data and the server peeks and pops it.");
    Server server;
    ASSERT_EQ(server.init("test_ipc_exchange_" + std::to_string(getpid())), Server::EIpcInitResult::kOk);
    EXPECT_FALSE(server.hasOverflow());
    Client client;
    ASSERT_EQ(client.init(server.getPath()), Client::EIpcInitResult::kOk);
    EXPECT_FALSE(client.hasOverflow());

    Payload* peeked{};
    EXPECT_EQ(server.peek(peeked), Server::EIpcPeekResult::kNoDataToRead);
    EXPECT_TRUE(client.sendEmplace(5U));
    ASSERT_EQ(server.peek(peeked), Server::EIpcPeekResult::kOk);
    EXPECT_EQ(peeked->value, 5U);
    EXPECT_TRUE(server.pop());
    EXPECT_FALSE(server.pop());
}

TEST(IpcClientTest, UninitializedObjectsRejectOperations)
{
    RecordProperty("Description", "Operations before init() fail or report no data.");
    Client client;
    Payload* peeked{};
    EXPECT_FALSE(client.hasOverflow());
    EXPECT_FALSE(client.sendEmplace(1U));
    EXPECT_EQ(client.peek(peeked), Client::EIpcPeekResult::kNoDataToRead);
    EXPECT_FALSE(client.pop());
}

TEST(IpcClientTest, InitFailsOnGenericError)
{
    RecordProperty("Description", "A generic socket error is reported as kFailed by client init.");
    auto socket = std::make_unique<SocketMock>();
    EXPECT_CALL(*socket, connect(_)).WillOnce(Return(ReturnCode::kError));
    StubClient client(std::move(socket));
    EXPECT_EQ(client.init("stub"), StubClient::EIpcInitResult::kFailed);
}

TEST(IpcClientTest, InitMapsPermissionDenied)
{
    RecordProperty("Description", "kPermissionDenied from the socket is reported by client init.");
    auto client_socket = std::make_unique<SocketMock>();
    EXPECT_CALL(*client_socket, connect(_)).WillOnce(Return(ReturnCode::kPermissionDenied));
    StubClient client(std::move(client_socket));
    EXPECT_EQ(client.init("stub"), StubClient::EIpcInitResult::kPermissionDenied);
}

TEST(IpcClientTest, PeekMapsSocketErrors)
{
    RecordProperty("Description", "peek maps kQueueEmpty to kNoDataToRead and other errors to kIpcError.");
    auto socket = std::make_unique<SocketMock>();
    EXPECT_CALL(*socket, connect(_)).WillOnce(Return(ReturnCode::kOk));
    EXPECT_CALL(*socket, tryPeekMock(_)).WillOnce(Return(ReturnCode::kQueueEmpty)).WillOnce(Return(ReturnCode::kError));
    EXPECT_CALL(*socket, close());
    StubClient client(std::move(socket));
    ASSERT_EQ(client.init("stub"), StubClient::EIpcInitResult::kOk);
    Payload* peeked{};
    EXPECT_EQ(client.peek(peeked), StubClient::EIpcPeekResult::kNoDataToRead);
    EXPECT_EQ(client.peek(peeked), StubClient::EIpcPeekResult::kIpcError);
}

TEST(IpcClientTest, MovedObjectsKeepWorking)
{
    RecordProperty("Description", "Move construction and move assignment transfer the initialized connection.");
    Server server;
    ASSERT_EQ(server.init("test_ipc_move_" + std::to_string(getpid())), Server::EIpcInitResult::kOk);
    Server moved(std::move(server));
    Server assigned;
    assigned = std::move(moved);
    Client client;
    ASSERT_EQ(client.init(assigned.getPath()), Client::EIpcInitResult::kOk);
    Client moved_client(std::move(client));
    Client assigned_client;
    assigned_client = std::move(moved_client);
    ASSERT_TRUE(assigned_client.sendEmplace(3U));
    Payload* peeked{};
    ASSERT_EQ(assigned.peek(peeked), Server::EIpcPeekResult::kOk);
    ASSERT_NE(peeked, nullptr);
    EXPECT_EQ(peeked->value, 3U);
    EXPECT_TRUE(assigned.pop());
}

TEST(IpcServerTest, ClearOverflowWithoutInitializationDoesNothing)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty("Description", "Verify that clearOverflow() on a server that is not initialised does nothing.");

    Server server;
    server.clearOverflow();
    EXPECT_FALSE(server.hasOverflow());
}

}  // namespace
}  // namespace score::mw::lifecycle::internal::saf::ipc
