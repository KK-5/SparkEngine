#ifndef SPARK_LIB_COLOR_HLSLI
#define SPARK_LIB_COLOR_HLSLI

static const float3 Rec709LuminanceWeights = float3(0.2126, 0.7152, 0.0722);

// CIE XYZ Y for linear Rec.709 / sRGB values.
float LuminanceRec709(float3 linearRGB)
{
    return dot(linearRGB, Rec709LuminanceWeights);
}

#endif // SPARK_LIB_COLOR_HLSLI
