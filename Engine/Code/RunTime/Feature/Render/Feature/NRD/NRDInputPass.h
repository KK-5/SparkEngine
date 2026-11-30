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

    namespace NRDInputs
    {
        inline const RHI::AttachmentId Diffuse("NRDInputDiffuse");
        inline const RHI::AttachmentId Specular("NRDInputSpecular");
        inline const RHI::AttachmentId NormalRoughness("NRDInputNormalRoughness");
        inline const RHI::AttachmentId Motion("NRDMotion");
        //!< Current-frame confidence for spatial filtering and the viewport.
        inline const RHI::AttachmentId HistoryConfidenceDiffuse("NRDHistoryConfidenceDiffuse");
        inline const RHI::AttachmentId HistoryConfidenceSpecular("NRDHistoryConfidenceSpecular");
        //!< Confidence in previous-frame UVs for temporal accumulation.
        inline const RHI::AttachmentId PreviousConfidenceDiffuse("NRDPreviousConfidenceDiffuse");
        inline const RHI::AttachmentId PreviousConfidenceSpecular("NRDPreviousConfidenceSpecular");
    }

    struct NRDInputPass
    {
        struct Shaders
        {
            Ptr<Resource::ShaderAsset> m_pack;
            Ptr<Resource::ShaderAsset> m_scatterConfidence;
            Ptr<Resource::ShaderAsset> m_resolveConfidence;
        };

        static Shaders LoadShaders();
        static void SetUp(PassContext& ctx, const Shaders& shaders, RHI::Format normalRoughnessFormat);
    };
}
