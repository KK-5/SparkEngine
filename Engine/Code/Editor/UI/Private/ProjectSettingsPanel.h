#pragma once

#include <ECS/Entity.h>

namespace Spark::AntiAliasing
{
    struct AntiAliasingSettings;
}

namespace Spark::Render
{
    struct DenoisingSettings;
}

namespace Editor
{
    void DrawProjectSettings(bool& open, Spark::AntiAliasing::AntiAliasingSettings& antiAliasing,
                             Spark::Render::DenoisingSettings& denoising, Spark::Entity settingsEntity);
}
