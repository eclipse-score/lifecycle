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

#ifndef SCORE_LCM_ICOMPONENT_FACTORY_HPP_INCLUDED
#define SCORE_LCM_ICOMPONENT_FACTORY_HPP_INCLUDED

#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component.hpp"
#include "score/result/result.h"
#include <memory>

namespace score::mw::lifecycle::internal
{

/// @brief Creates the components which make up a graph.
class IComponentFactory
{
  public:
    virtual ~IComponentFactory() = default;

    /// @brief Create a component from its configuration.
    /// @param config Configuration of the component; must not be null. The returned component
    ///               shares ownership of it.
    /// @return The created component instance.
    ///         The concrete type is returned, because the graph needs Component::forceStop().
    [[nodiscard]] virtual Result<std::unique_ptr<Component>> create(
        std::shared_ptr<configuration::ComponentConfig> config) const = 0;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_ICOMPONENT_FACTORY_HPP_INCLUDED
