#pragma once

#include <Base.h>
#include <RHI/Format.h>

#include <Pass/PassBuilder.h>

namespace Spark::Render::PostProcess
{
    //! The pipeline of a post-process pass that draws one full-screen triangle: a triangle
    //! generated from SV_VertexID (empty input layout), no depth test, no culling, and one
    //! color target in `colorFormat`. `shaderPath` is both the vertex and the fragment
    //! shader (VSMain / PSMain). A config with no shaders when the asset fails to load.
    //!
    //! The passes that present (Tonemap, DebugDisplay) share it so the target format cannot
    //! drift between them: both write the swap chain, whose format they must match.
    RenderPassConfig FullScreenPassConfig(const char* shaderPath, RHI::Format colorFormat);
}
