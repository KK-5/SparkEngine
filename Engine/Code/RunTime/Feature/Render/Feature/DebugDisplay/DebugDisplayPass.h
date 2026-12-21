#pragma once

#include <Base.h>
#include <Pass/PassBuilder.h>

namespace Spark::Render
{
    class PassContext;

    //! Overlays the selected debug signal on the tonemapped view. Lit modes skip this pass.
    //! ReSTIR DI provides gradient and confidence textures independently of the denoiser.
    struct DebugDisplayPass
    {
        static RenderPassConfig DefaultConfig();

        static void SetUp(PassContext& ctx, const RenderPassConfig& cfg);
    };
}
