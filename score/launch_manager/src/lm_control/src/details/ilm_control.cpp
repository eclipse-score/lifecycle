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

#include "score/mw/lifecycle/ilm_control.hpp"

#include <cstdlib>

#include "score/filesystem/path.h"
#include "score/mw/com/runtime.h"
#include "score/mw/com/runtime_configuration.h"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/lifecycle/details/lm_control_impl.hpp"
#include "score/mw/lifecycle/execution_error.h"

// CreateLmControl<>() is instantiated here, so IWYU attributes the internals it uses to this file.
// IWYU pragma: no_include "score/language/safecpp/scoped_function/details/allocator_aware_type_erasure_pointer.h"
// IWYU pragma: no_include "score/language/safecpp/scoped_function/details/type_erasure_pointer.h"
// IWYU pragma: no_include "score/mw/com/impl/com_error.h"

namespace score::mw::lifecycle
{

namespace
{

/// @brief Adds the mw::com addon configuration at LIFECYCLE_CONTROL_ADDON_CFG_PATH, if the variable is set.
/// @details mw::com terminates if the same service is added twice, so this is done only once per process.
score::Result<void> addAddonConfiguration()
{
    static const score::Result<void> result = []() -> score::Result<void> {
        // `getenv` is not thread-safe, so no thread may change the environment while Create() runs.
        const char* const path{std::getenv("LIFECYCLE_CONTROL_ADDON_CFG_PATH")};  // NOLINT(concurrency-mt-unsafe)
        if ((path == nullptr) || (path[0] == '\0'))
        {
            return {};
        }
        return score::mw::com::runtime::AddConfiguration(
            score::mw::com::runtime::RuntimeConfiguration{score::filesystem::Path{path}});
    }();
    return result;
}

}  // namespace

score::Result<std::unique_ptr<ILmControl>> ILmControl::Create(std::string_view instance_specifier)
{
    const score::Result<void> addon_result = addAddonConfiguration();
    if (!addon_result.has_value())
    {
        LM_LOG_ERROR() << "LmControl: Adding the mw::com addon configuration failed with error" << addon_result.error();
        return score::MakeUnexpected(ExecErrc::kCommunicationError);
    }
    return internal::CreateLmControl<>(instance_specifier);
}

}  // namespace score::mw::lifecycle
