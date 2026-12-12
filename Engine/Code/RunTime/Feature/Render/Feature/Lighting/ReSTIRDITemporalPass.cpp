#include "ReSTIRDITemporalPass.h"

#include "ReSTIRDIReservoir.h"

#include <Binding/Scene/SceneBinding.h>
#include <Binding/View/ViewBinding.h>
#include <Log/ILogSystem.h>
#include <Pass/ComputePass.h>
#include <Resource/AssetManagerInterface.h>
#include <Resource/Shader/ShaderAsset.h>
#include <View/MainView.h>
#include <View/ViewTags.h>

namespace Spark::Render
{
    void ReSTIRDITemporalPass::SetUp(PassContext& ctx)
    {
        auto* assets = Service<Resource::AssetManager>::Get();
        ASSERT(assets, "AssetManager is unregister.");
        if (!assets)
        {
            return;
        }
        const auto shader = assets->LoadAsset<Resource::ShaderAsset>(
            Resource::AssetId::Of<Resource::ShaderAsset>("engine://Shaders/Lighting/ReSTIRDITemporal.hlsl"));
        if (!shader)
        {
            LOG_ERROR("[ReSTIRDITemporalPass] Failed to load shader ReSTIRDITemporal.hlsl.");
            return;
        }

        SPARK_COMPUTE_PASS(ctx, "ReSTIRDITemporalPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shader)
            .Build([](ComputePassScopes& pass)
            {
                namespace Reservoirs = ReSTIRDIReservoirs;
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }

                // Previous-frame readers require a current declaration even on a history reset.
                const auto width = static_cast<uint32_t>(size.x);
                const auto height = static_cast<uint32_t>(size.y);
                pass.CreateImage(Reservoirs::FinalSample, Reservoirs::SampleDescriptor(width, height));
                pass.CreateImage(Reservoirs::FinalWeights, Reservoirs::WeightsDescriptor(width, height));
                pass.CreateImage(Reservoirs::TemporalSamplePositions,
                    Reservoirs::MakeDescriptor(width, height, RHI::Format::R16G16_SINT));

                auto& context = *RHI::RHIExecuteContext::Current();
                const auto* view = FindFirstViewComponent<MainViewTag, ViewIndex>(context);
                if (!view)
                {
                    return;
                }
                pass.ImportShared<ViewBufferTag>(RHI::AttachmentId("Views"));
                const RHI::AttachmentId lights("SceneLights");
                const bool hasLights = pass.ImportShared<LightBufferTag>(lights);
                auto scope = pass.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                if (hasLights)
                {
                    scope.ReadBuffer(lights);
                }
                scope.ReadImage(Reservoirs::InitialSample).Bind(RHI::InputName("g_InitialSample"));
                scope.ReadImage(Reservoirs::InitialWeights).Bind(RHI::InputName("g_InitialWeights"));
                scope.ReadPreviousImage(Reservoirs::FinalSample)
                    .Bind(RHI::InputName("g_PreviousSample")).BindValid(RHI::InputName("previousSampleValid"));
                scope.ReadPreviousImage(Reservoirs::FinalWeights)
                    .Bind(RHI::InputName("g_PreviousWeights")).BindValid(RHI::InputName("previousWeightsValid"));

                const RHI::AttachmentId depth("SceneDepth");
                const RHI::AttachmentId normal("GBufferNormal");
                scope.ReadImage(depth).Format(RHI::Format::R32_FLOAT).Bind(RHI::InputName("g_Depth"));
                scope.ReadImage(normal).Bind(RHI::InputName("g_Normal"));
                scope.ReadImage(RHI::AttachmentId("ResolvedVelocity")).Bind(RHI::InputName("g_Velocity"));
                scope.ReadPreviousImage(depth).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_PreviousDepth")).BindValid(RHI::InputName("previousDepthValid"));
                scope.ReadPreviousImage(normal)
                    .Bind(RHI::InputName("g_PreviousNormal")).BindValid(RHI::InputName("previousNormalValid"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferSurface"))
                    .Bind(RHI::InputName("g_PreviousSurface")).BindValid(RHI::InputName("previousSurfaceValid"));

                scope.WriteImage(Reservoirs::FinalSample).Bind(RHI::InputName("g_FinalSample"));
                scope.WriteImage(Reservoirs::FinalWeights).Bind(RHI::InputName("g_FinalWeights"));
                scope.WriteImage(Reservoirs::TemporalSamplePositions).Bind(RHI::InputName("g_TemporalSamplePositions"));
                scope.Constant(RHI::InputName("viewIndex"), view->m_index);
                scope.Constant(RHI::InputName("lightsReady"), hasLights ? 1u : 0u);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();
    }
}
