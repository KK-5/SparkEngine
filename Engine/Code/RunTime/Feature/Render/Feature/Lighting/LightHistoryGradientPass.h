#pragma once

#include <Base.h>
#include <RHI/Attachment/AttachmentEnums.h>
#include <RHI/Format.h>

namespace Spark::Resource
{
    class ShaderAsset;
}

namespace Spark::Render
{
    class PassContext;

    //! Direct light history confidence before it reaches RELAX.
    namespace LightHistoryConfidence
    {
        //! One probe block's gradient in xy and the cached luminance it is relative to in zw,
        //! at probe resolution. A zero reference is a block with no observation.
        inline const RHI::AttachmentId Gradient("LightHistoryGradient");

        constexpr RHI::Format kGradientFormat = RHI::Format::R32G32B32A32_FLOAT;
    }

    struct LightHistoryGradientPass
    {
        //! Probes per block edge. One sample is re-evaluated per block, so this is the ray
        //! budget: the reads still cover every pixel of the block.
        static constexpr uint32_t kProbeBlockSize = 2;

        static Ptr<Resource::ShaderAsset> LoadShader();
        static void SetUp(PassContext& ctx, const Ptr<Resource::ShaderAsset>& shader);
    };
}
