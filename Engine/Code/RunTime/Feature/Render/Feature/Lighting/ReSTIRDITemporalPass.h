#pragma once

namespace Spark::Render
{
    class PassContext;

    struct ReSTIRDITemporalPass
    {
        // BASIC by default. RAY_TRACED falls back to BASIC without a previous TLAS.
        static constexpr bool kUseRayTracedBiasCorrection = true;

        static void SetUp(PassContext& ctx);
    };
}
