#ifndef SPARK_LIB_WEIGHTED_RESERVOIR_HLSLI
#define SPARK_LIB_WEIGHTED_RESERVOIR_HLSLI

// Add a nonnegative candidate weight and return whether the candidate replaces the selected sample.
bool UpdateWeightedReservoir(inout float weightSum, float candidateWeight, float randomSample)
{
    weightSum += candidateWeight;
    return randomSample * weightSum < candidateWeight;
}

#endif // SPARK_LIB_WEIGHTED_RESERVOIR_HLSLI
