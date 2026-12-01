#pragma once

#include <Base.h>
#include <RHI/Attachment/AttachmentEnums.h>
#include <RHI/Format.h>

namespace Spark::Render
{
    class PassContext;

    //! Direct light history confidence before it reaches RELAX.
    namespace LightHistoryConfidence
    {
        //! One probe block's gradient in xy and the corresponding brighter reference in zw.
        //! A zero reference means there is no observation for that signal.
        inline const RHI::AttachmentId Gradient("LightHistoryGradient");

        //! The A-trous filter's ping-pong partner. The filtered result lands in Gradient.
        inline const RHI::AttachmentId GradientScratch("LightHistoryGradientScratch");

        constexpr RHI::Format kGradientFormat = RHI::Format::R32G32B32A32_FLOAT;

        //! Pixels per block edge. All candidates are screened with at most one ray per block.
        constexpr uint32_t kProbeBlockSize = 2;
    }

    struct LightHistoryGradientPass
    {
        static void SetUp(PassContext& ctx);
    };
}
