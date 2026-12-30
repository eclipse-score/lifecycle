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

#include <score/assert.hpp>
#include <atomic>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "score/mw/launch_manager/alive_monitor/details/AliveImpl.h"
#include "score/mw/lifecycle/alive.h"

namespace score::mw::lifecycle
{

namespace
{

/// @brief Number of Alive instances in this process
std::atomic<std::uint32_t> alive_instance_count{0U};

}  // namespace

Alive::Alive(const std::string_view& instance) noexcept(false)
{
    if (alive_instance_count.fetch_add(1U) != 0U)
    {
        alive_instance_count.fetch_sub(1U);
        throw std::runtime_error("Only a single Alive instance is allowed per process");
    }

    try
    {
        alive_impl_ptr_ = std::make_unique<AliveImpl>(instance);
    }
    catch (...)
    {
        alive_instance_count.fetch_sub(1U);
        throw;
    }
}

Alive::Alive(Alive&& se) noexcept = default;

Alive& Alive::operator=(Alive&& se) noexcept
{
    if ((this != &se) && (alive_impl_ptr_ != nullptr))
    {
        // The currently owned implementation is destroyed by the assignment below.
        alive_instance_count.fetch_sub(1U);
    }
    alive_impl_ptr_ = std::move(se.alive_impl_ptr_);
    return *this;
}

Alive::~Alive() noexcept
{
    if (alive_impl_ptr_ != nullptr)
    {
        alive_instance_count.fetch_sub(1U);
    }
}

void Alive::ReportAlive() const noexcept
{
    if (alive_impl_ptr_.get() != nullptr)
    {
        alive_impl_ptr_->ReportCheckpoint();
    }
}

void Alive::ReportFailure() const noexcept
{
    SCORE_LANGUAGE_FUTURECPP_PRECONDITION_PRD_MESSAGE(false, "Alive::ReportFailure() is not yet implemented");
}

}  // namespace score::mw::lifecycle

#ifdef __cplusplus
extern "C" {
#endif

void* score_lcm_alive_initialize(const char* instanceSpecifier)
{
    if (instanceSpecifier == nullptr)
    {
        return nullptr;
    }

    try
    {
        auto* alivePtr = new score::mw::lifecycle::Alive(instanceSpecifier);
        return static_cast<void*>(alivePtr);
    }
    catch (...)
    {
        return nullptr;
    }
}

void score_lcm_alive_deinitialize(void* instance)
{
    SCORE_LANGUAGE_FUTURECPP_PRECONDITION(instance != nullptr);
    auto* alivePtr = static_cast<score::mw::lifecycle::Alive*>(instance);
    delete alivePtr;
}

void score_lcm_alive_report_alive(void* instance)
{
    SCORE_LANGUAGE_FUTURECPP_PRECONDITION(instance != nullptr);
    static_cast<score::mw::lifecycle::Alive*>(instance)->ReportAlive();
}

void score_lcm_alive_report_failure(void* instance)
{
    SCORE_LANGUAGE_FUTURECPP_PRECONDITION(instance != nullptr);
    static_cast<score::mw::lifecycle::Alive*>(instance)->ReportFailure();
}

#ifdef __cplusplus
}
#endif
