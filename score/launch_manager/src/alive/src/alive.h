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

#ifndef SCORE_LCM_ALIVE_H_
#define SCORE_LCM_ALIVE_H_

#ifdef __cplusplus
#include <cstdint>
#include <memory>
#include <string_view>

namespace score::mw::lifecycle
{

// Forward declaration
class AliveImpl;

/// @brief Alive API for reporting alive notifications to the launch manager.
/// An alive notification indicates that the component is still active and functioning correctly.
/// The launch manager is configured with an expected alive notification interval,
/// and if it does not receive an alive notification within that interval,
/// it executes the configured recovery action.
///
/// Each process may only use a single Alive instance.
/// This is enforced by an instance counter, so the construction fails for the second instance.
class Alive final
{
  public:
    /// @brief Creation of an Alive.
    /// @param [in] instance  Instance specifier (currently unused)
    /// @throws std::runtime_error if the configured IPC channel to connect to launch manager is not existing
    /// @throws std::runtime_error if another Alive instance already exists within this process
    /// @throws std::bad_alloc in case of insufficient memory
    explicit Alive(const std::string_view& instance) noexcept(false);

    /// @brief The copy constructor for Alive shall not be used.
    Alive(const Alive& se) = delete;

    /// @brief Move constructor for Alive
    /// @param [in,out] se  The Alive object to be moved
    Alive(Alive&& se) noexcept;

    /// @brief The copy assignment operator for Alive shall not be used.
    Alive& operator=(const Alive& se) = delete;

    /// @brief Move assignment operator for Alive
    /// @param [in,out] se  The Alive object to be moved
    /// @return The moved Alive object
    Alive& operator=(Alive&& se) noexcept;

    /// @brief Destructor of an Alive
    ~Alive() noexcept;

    /// @brief Reports an alive notification
    /// @remark Thread safety: This method is NOT thread safe.
    void ReportAlive() const noexcept;

    /// @brief Report a direct failure
    /// @remark Thread safety: This method is NOT thread safe.
    /// @note Not Implemented. This method currently does nothing.
    void ReportFailure() const noexcept;

  private:
    /// @brief Unique pointer to implementation class of Alive
    std::unique_ptr<AliveImpl> alive_impl_ptr_;
};

}  // namespace score::mw::lifecycle

extern "C" {
#endif /* __cplusplus */

// These prototypes are required to support applications written in C, which cannot use the C++ namespaces and classes.

/// @brief Initialize an Alive instance.
/// @param [in] instanceSpecifier  Instance specifier string (must not be NULL)
/// @return Opaque pointer to the Alive instance, or NULL on failure
void* score_lcm_alive_initialize(const char* instanceSpecifier);

/// @brief Deinitialize (destroy) an Alive instance.
/// @param [in] instance  Opaque pointer previously returned by score_lcm_alive_initialize (must not be NULL)
void score_lcm_alive_deinitialize(void* instance);

/// @brief Report an alive notification.
/// @param [in] instance  Opaque pointer previously returned by score_lcm_alive_initialize (must not be NULL)
void score_lcm_alive_report_alive(void* instance);

/// @brief Report a direct failure.
/// @param [in] instance  Opaque pointer previously returned by score_lcm_alive_initialize (must not be NULL)
/// @note Not Implemented. This method currently does nothing.
void score_lcm_alive_report_failure(void* instance);

#ifdef __cplusplus
}
#endif

#endif  // SCORE_LCM_ALIVE_H_
