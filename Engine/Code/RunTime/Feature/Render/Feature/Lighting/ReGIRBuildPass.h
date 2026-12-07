#pragma once

namespace Spark::Render
{
    class PassContext;

    //! Fills the per-frame ReGIR light slots using uniform local-light proposals.
    struct ReGIRBuildPass
    {
        static void SetUp(PassContext& ctx);
    };
}
