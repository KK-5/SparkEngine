#pragma once

#include <ECS/Entity.h>

namespace Spark::AntiAliasing
{
    struct AntiAliasingSettings;
}

namespace Editor
{
    void DrawProjectSettings(bool& open, Spark::AntiAliasing::AntiAliasingSettings& settings,
                             Spark::Entity settingsEntity);
}
