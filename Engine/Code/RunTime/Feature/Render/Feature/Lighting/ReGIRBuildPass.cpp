#include "ReGIRBuildPass.h"

#include <Binding/Scene/SceneBinding.h>
#include <Geometry/MeshGeometry.h>
#include <Log/ILogSystem.h>
#include <Pass/ComputePass.h>
#include <ReGIR/ReGIRParameters.h>
#include <Resource/AssetManagerInterface.h>
#include <Resource/Shader/ShaderAsset.h>
#include <RHI/Resource/Buffer/BufferDescriptor.h>
#include <RHI/Resource/Buffer/BufferViewDescriptor.h>

namespace Spark::Render
{
    namespace
    {
        constexpr uint32_t SlotsPerCell = 64;
        constexpr uint32_t BuildSampleCount = 8;
        // ReGIRLightSlot in ReGIRParameters.hlsli.
        constexpr uint32_t LightSlotStride = 2 * sizeof(uint32_t) + sizeof(float);
    }

    void ReGIRBuildPass::SetUp(PassContext& ctx)
    {
        auto* assets = Service<Resource::AssetManager>::Get();
        ASSERT(assets, "AssetManager is unregister.");
        const auto assetId = assets->MakeAssetId("engine://Shaders/Lighting/ReGIRBuild.hlsl");
        const auto shader = assetId.IsValid()
            ? assets->LoadAsset<Resource::ShaderAsset>(assetId) : Ptr<Resource::ShaderAsset>{};
        if (!shader)
        {
            LOG_ERROR("[ReGIRBuildPass] Failed to load shader ReGIRBuild.hlsl.");
            return;
        }

        SPARK_COMPUTE_PASS(ctx, "ReGIRBuildPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shader)
            .Build([](ComputePassScopes& p)
            {
                const RHI::AttachmentId parametersName("ReGIRParameters");
                const RHI::AttachmentId lightsName("SceneLights");
                const RHI::AttachmentId activeSlotsName("ActiveLocalLightSlots");
                const RHI::AttachmentId meshName("ReGIRMeshGeometry");
                if (!p.ImportShared<ReGIRParameterBufferTag>(parametersName)
                    || !p.ImportShared<LightBufferTag>(lightsName)
                    || !p.ImportShared<ActiveLocalLightSlotBufferTag>(activeSlotsName)
                    || !p.ImportShared<MeshGeometryPoolTag>(meshName))
                {
                    return;
                }

                auto& rhiContext = *RHI::RHIExecuteContext::Current();
                const auto parameters = FindReadyResource<ReGIRParameterBufferTag>(rhiContext);
                const uint32_t slotCount = rhiContext.Get<ReGIRCellCount>(parameters).m_count * SlotsPerCell;
                const RHI::AttachmentId slotsName("ReGIRLightSlots");
                RHI::BufferDescriptor desc;
                desc.m_byteCount = static_cast<uint64_t>(slotCount) * LightSlotStride;
                desc.m_bindFlags = RHI::BufferBindFlags::ShaderReadWrite;
                p.CreateBuffer(slotsName, desc);

                auto scope = p.Scope();
                scope.ReadBuffer(parametersName);
                scope.ReadBuffer(lightsName);
                scope.ReadBuffer(activeSlotsName);
                scope.ReadBuffer(meshName);
                scope.WriteBuffer(slotsName)
                    .View(RHI::BufferViewDescriptor::CreateStructured(0, slotCount, LightSlotStride))
                    .Bind(RHI::InputName("g_ReGIRLightSlots"));
                scope.Constant(RHI::InputName("slotsPerCell"), SlotsPerCell);
                scope.Constant(RHI::InputName("buildSampleCount"), BuildSampleCount);
                scope.Dispatch(slotCount);
                scope.Close();
            })
            .Finalize();
    }
}
