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
        //!< Current-frame confidence for RELAX and the viewport.
        inline const RHI::AttachmentId HistoryConfidenceDiffuse("NRDHistoryConfidenceDiffuse");
        inline const RHI::AttachmentId HistoryConfidenceSpecular("NRDHistoryConfidenceSpecular");
    }

    struct NRDInputPass
    {
        static Ptr<Resource::ShaderAsset> LoadShader();
        static void SetUp(PassContext& ctx, const Ptr<Resource::ShaderAsset>& shader,
            RHI::Format normalRoughnessFormat);
    };
}
