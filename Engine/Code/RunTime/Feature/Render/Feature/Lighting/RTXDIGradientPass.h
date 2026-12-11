#pragma once

#include <Base.h>
#include <RHI/Attachment/AttachmentEnums.h>
#include <RHI/Format.h>

namespace Spark::Render
{
    class PassContext;

    //! RTXDI's gradient and confidence chain, kept as a separate pass so it can be compared
    //! against the reservoir-based LightHistoryGradient chain without sharing any code.
    namespace RTXDIGradientReference
    {
        //! RTXDI_GRAD_FACTOR: one probe per square of this many pixels.
        constexpr uint32_t kGradFactor = 3;

        //! A-trous passes applied to the gradients; the stride doubles every pass.
        constexpr uint32_t kFilterPasses = 2;

        //! ConfidencePass parameters, RTXDI's sample defaults.
        constexpr float kDarknessBias = 0.01f;
        constexpr float kSensitivity = 2.0f;
        constexpr float kBlendFactor = 0.5f;

        //! Feed RELAX from this chain instead of the reservoir-based confidence.
        constexpr bool kUseReferenceConfidence = true;

        //! Experiment: discard RELAX diffuse history above this filtered relative gradient. Zero disables it.
        constexpr float kDiffuseConfidenceResetThreshold = 0.04f;

        inline const RHI::AttachmentId Gradient("RTXDIGradient");
        inline const RHI::AttachmentId GradientScratch("RTXDIGradientScratch");
        inline const RHI::AttachmentId DiffuseConfidence("RTXDIDiffuseConfidence");
        inline const RHI::AttachmentId SpecularConfidence("RTXDISpecularConfidence");

        inline const RHI::AttachmentId& FilteredGradient()
        {
            return (kFilterPasses % 2u == 0u) ? Gradient : GradientScratch;
        }

        constexpr RHI::Format kGradientFormat = RHI::Format::R32G32B32A32_FLOAT;
        constexpr RHI::Format kConfidenceFormat = RHI::Format::R8_UNORM;
    }

    struct RTXDIGradientPass
    {
        static void SetUp(PassContext& ctx);
    };
}
