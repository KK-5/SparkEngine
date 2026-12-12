#pragma once

namespace Spark::Render
{
    class PassContext;

    //! ReSTIR DI light sampling: one reservoir record per G-buffer pixel, written to the
    //! initial sample and weights images for ReSTIRDITemporalPass.
    struct ReSTIRDISamplingPass
    {
        static void SetUp(PassContext& ctx);
    };
}
