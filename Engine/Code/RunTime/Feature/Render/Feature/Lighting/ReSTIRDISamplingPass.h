#pragma once

namespace Spark::Render
{
    class PassContext;

    //! ReSTIR DI light sampling: one reservoir record per G-buffer pixel, written to the
    //! final reservoir's sample and weights images. DirectLightingPass reads them back and
    //! shades the selected sample, so this pass owns candidate generation, MIS and the
    //! initial RIS normalization; it traces no shadow rays.
    struct ReSTIRDISamplingPass
    {
        static void SetUp(PassContext& ctx);
    };
}
