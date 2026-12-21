#pragma once

#include <Base.h>
#include <RHI/Attachment/AttachmentEnums.h>
#include <RHI/Format.h>

namespace Spark::Render
{
    class PassContext;

    //! ReSTIR DI gradient and history confidence resources shared by RELAX and debug views.
    namespace ReSTIRDIConfidence
    {
        //! RTXDI_GRAD_FACTOR: one probe per square of this many pixels.
        constexpr uint32_t kGradFactor = 3;

        //! A-trous passes applied to the gradients; the stride doubles every pass.
        constexpr uint32_t kFilterPasses = 4;

        //! Relative gradient normalization and temporal confidence blending.
        constexpr float kDarknessBias = 0.01f;
        constexpr float kBlendFactor = 0.5f;

        inline const RHI::AttachmentId Gradient("ReSTIRDIGradient");
        inline const RHI::AttachmentId GradientScratch("ReSTIRDIGradientScratch");
        inline const RHI::AttachmentId DiffuseConfidence("ReSTIRDIDiffuseConfidence");
        inline const RHI::AttachmentId SpecularConfidence("ReSTIRDISpecularConfidence");

        inline const RHI::AttachmentId& FilteredGradient()
        {
            return (kFilterPasses % 2u == 0u) ? Gradient : GradientScratch;
        }

        constexpr RHI::Format kGradientFormat = RHI::Format::R32G32B32A32_FLOAT;
        constexpr RHI::Format kConfidenceFormat = RHI::Format::R8_UNORM;
    }

    struct ReSTIRDIGradientPass
    {
        static void SetUp(PassContext& ctx);
    };
}
