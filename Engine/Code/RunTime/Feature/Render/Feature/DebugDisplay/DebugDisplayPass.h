#pragma once

#include <Base.h>
#include <Pass/PassBuilder.h>

namespace Spark::Render
{
    class PassContext;

    //! Presents the viewport's debug signal when the viewport asks for one instead of the
    //! tonemapped image: GBuffer normals, the denoiser's history confidence, or the direct
    //! light's relative gradient, or the ReGIR cells, per ViewportRenderMode.
    //!
    //! It is an overlay on TonemapPass, not an alternative to it: the tonemap always runs and
    //! is the one that imports the swap chain, so a frame always has a correct image even
    //! while the debug signal has nothing to show (Confidence without a denoiser). This pass
    //! overwrites the view rect of that image with the signal, in Lit modes it declares
    //! nothing and the frame skips it entirely.
    //!
    //! Reading ViewportRenderSettings here, and nowhere else, is the point: the tonemap knows
    //! nothing of debug views, and the signals this pass shows (GBuffer, NRD, the light
    //! gradient) are not what a tonemap consumes.
    struct DebugDisplayPass
    {
        static RenderPassConfig DefaultConfig();

        static void SetUp(PassContext& ctx, const RenderPassConfig& cfg);
    };
}
