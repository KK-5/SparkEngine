#ifndef SPARK_LIB_LIGHT_WEIGHT_TREE_SAMPLING_HLSLI
#define SPARK_LIB_LIGHT_WEIGHT_TREE_SAMPLING_HLSLI

#include <Shaders/Lib/Sample/LightSampling.hlsli>

float GetLightWeightTotal(StructuredBuffer<float> weightTree, uint leafBase)
{
    // A zero leaf base means there is no tree to read.
    [branch]
    if (leafBase == 0u)
    {
        return 0.0;
    }
    return weightTree[1];
}

// All random inputs in this file must be uniform in [0,1).
bool SelectLight(StructuredBuffer<float> weightTree, uint leafBase,
                 float selectionSample, out uint lightSlotId, out float selectionPmf)
{
    const float totalWeight = GetLightWeightTotal(weightTree, leafBase);
    if (!(totalWeight > 0.0))
    {
        lightSlotId = INVALID_LIGHT_SLOT;
        selectionPmf = 0.0;
        return false;
    }

    float target = selectionSample * totalWeight;
    uint node = 1u;
    [loop]
    while (node < leafBase)
    {
        const uint leftNode = 2u * node;
        const float leftWeight = weightTree[leftNode];
        node = leftNode;
        // A rounded upper boundary must stay in the nonempty subtree, including
        // the last level where the right leaf can be padding.
        if (target >= leftWeight && weightTree[leftNode + 1u] > 0.0)
        {
            target -= leftWeight;
            node = leftNode + 1u;
        }
    }

    lightSlotId = node - leafBase;
    selectionPmf = weightTree[node] / totalWeight;
    return true;
}

// randomSample.x chooses among scene lights + emissive instances; .y chooses a
// mesh triangle; .zw chooses a surface point (e.g. one SobolBurley4D call).
// false means a zero contribution; do not retry zero-area/backfacing samples or
// the light/triangle selection probabilities would need renormalization.
bool SampleLight(LightSamplingContext context, StructuredBuffer<float> weightTree, uint leafBase,
                 float4 randomSample, SamplerState materialSampler, out LightSample lightSample, out float selectionPmf)
{
    lightSample = (LightSample)0;
    uint lightSlotId;
    if (!SelectLight(weightTree, leafBase, randomSample.x, lightSlotId, selectionPmf))
    {
        return false;
    }
    return SampleSelectedLight(context, lightSlotId, randomSample.yzw, materialSampler, lightSample);
}

// Complete continuous light-sampling density at an identified location. Keep
// the selection strategy paired with SampleLight here, rather than in integrators.
float EvaluateLightPdf(LightSamplingContext context, LightSampleLocation location,
                       StructuredBuffer<float> weightTree, uint leafBase)
{
    if (location.LightSlotId >= g_LightSlotCount)
    {
        return 0.0;
    }

    const float totalWeight = GetLightWeightTotal(weightTree, leafBase);
    if (!(totalWeight > 0.0))
    {
        return 0.0;
    }

    const float selectionPmf = weightTree[leafBase + location.LightSlotId] / totalWeight;
    if (selectionPmf <= 0.0)
    {
        return 0.0;
    }
    return selectionPmf * EvaluateLightSamplePdf(context, location, GetLight(location.LightSlotId));
}

#endif // SPARK_LIB_LIGHT_WEIGHT_TREE_SAMPLING_HLSLI
