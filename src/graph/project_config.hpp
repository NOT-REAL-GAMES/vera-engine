#pragma once
// The project manifest now lives in the engine core. This header keeps the old
// engine::graph names working for existing includes.
#include "core/project_config.hpp"

namespace engine::graph {
using engine::core::ProjectConfig;
using engine::core::listProjectBiomes;
using engine::core::loadProjectConfig;
using engine::core::parseProjectConfigJson;
} // namespace engine::graph
