#pragma once

namespace Spark::Render
{
    class PassContext;

    struct ReSTIRDISpatialPass
    {
        // RAY_TRACED by default. Fall back to BASIC without the current TLAS.
        static constexpr bool kUseRayTracedBiasCorrection = true;

        static void SetUp(PassContext& ctx);
    };
}
