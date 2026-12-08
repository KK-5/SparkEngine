#ifndef SPARK_LIB_MIS_HLSLI
#define SPARK_LIB_MIS_HLSLI

// Both heuristics take densities in the same measure, scaled by each
// technique's sample count.
float2 MISBalanceHeuristic(float2 densities)
{
    const float densitySum = densities.x + densities.y;
    return densitySum > 0.0 ? densities / densitySum : 0.0;
}

// Power heuristic (beta = 2).
float MISPowerHeuristic(float sampledPdf, float competingPdf)
{
    const float scale = max(sampledPdf, competingPdf);
    if (scale <= 0.0)
    {
        return 0.0;
    }
    // Normalize before squaring to avoid overflow with very narrow proposals.
    const float a = sampledPdf / scale;
    const float b = competingPdf / scale;
    return a * a / (a * a + b * b);
}

#endif // SPARK_LIB_MIS_HLSLI
