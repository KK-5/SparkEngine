#ifndef SPARK_LIB_MURMUR_HASH3_HLSLI
#define SPARK_LIB_MURMUR_HASH3_HLSLI

// Austin Appleby's public-domain MurmurHash3 x86_32 for a single four-byte index.
// https://github.com/aappleby/smhasher/blob/master/src/MurmurHash3.cpp
float MurmurHash3Random(uint seed, uint sampleIndex)
{
    uint block = sampleIndex * 0xcc9e2d51u;
    block = (block << 15u) | (block >> 17u);
    block *= 0x1b873593u;

    uint hash = seed ^ block;
    hash = (hash << 13u) | (hash >> 19u);
    hash = (hash * 5u + 0xe6546b64u) ^ 4u;
    hash ^= hash >> 16u;
    hash *= 0x85ebca6bu;
    hash ^= hash >> 13u;
    hash *= 0xc2b2ae35u;
    hash ^= hash >> 16u;

    return asfloat(0x3f800000u | (hash & 0x007fffffu)) - 1.0;
}

#endif // SPARK_LIB_MURMUR_HASH3_HLSLI
