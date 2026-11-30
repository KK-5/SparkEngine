#include "LightHistoryGradientPass.h"

#include <Binding/Scene/SceneBinding.h>
#include <Binding/View/ViewBinding.h>
#include <Feature/SceneTextures/SceneTextures.h>
#include <Log/ILogSystem.h>
#include <Pass/ComputePass.h>
#include <RayTracing/RayTracingScene.h>
#include <Resource/AssetManagerInterface.h>
#include <Resource/Shader/ShaderAsset.h>
#include <View/MainView.h>
#include <View/ViewTags.h>

namespace Spark::Render
{
    namespace
    {
        //! Fraction of the previous far viewZ, the same convention as TAA's depth bias.
        constexpr float kDepthRejectionBias = 0.001f;
    }

    void LightHistoryGradientPass::SetUp(PassContext& ctx)
    {
        auto* assets = Service<Resource::AssetManager>::Get();
        ASSERT(assets, "AssetManager is unregister.");
        auto shader = assets->LoadAsset<Resource::ShaderAsset>(
            Resource::AssetId::Of<Resource::ShaderAsset>("engine://Shaders/Lighting/LightHistoryGradient.hlsl"));

        namespace Signal = SceneTextures::DirectLighting;
        SPARK_COMPUTE_PASS(ctx, "LightHistoryGradientPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shader)
            .Build([](ComputePassScopes& pass)
            {
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }

                auto& rhiContext = *RHI::RHIExecuteContext::Current();
                const RHI::RHIHandle view = rhiContext.GetView<MainViewTag, ViewIndex>(
                    Exclude<DeadTag, ViewInactiveTag>).front();
                uint32_t viewIndex = 0;
                if (view == RHI::NullHandle || !TryGetViewIndex(rhiContext, view, viewIndex))
                {
                    return;
                }

                const uint32_t block = LightHistoryConfidence::kProbeBlockSize;
                const auto probeCount = [block](int size)
                {
                    return (static_cast<uint32_t>(size) + block - 1) / block;
                };
                const uint32_t width = probeCount(size.x);
                const uint32_t height = probeCount(size.y);
                auto gradient = RHI::ImageDescriptor::Create2D(
                    RHI::ImageBindFlags::ShaderReadWrite, width, height, LightHistoryConfidence::kGradientFormat);
                gradient.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
                pass.CreateImage(LightHistoryConfidence::Gradient, gradient);

                const bool hasLights = pass.ImportShared<LightBufferTag>(RHI::AttachmentId("SceneLights"));
                const auto sceneResource = FindReadyResource<RayTracingSceneTag>(rhiContext);
                const auto* scene = sceneResource == RHI::NullHandle ? nullptr
                    : rhiContext.TryGet<RayTracingScene>(sceneResource);
                const auto* previousScene = scene ? scene->GetPreviousTopLevel() : nullptr;
                // Keep the descriptor valid on the first frame. The shader gates all queries
                // on previousSceneValid.
                const auto* traceScene = previousScene ? previousScene
                    : (scene ? scene->GetCurrentTopLevel() : nullptr);
                const RHI::AttachmentId sceneName("GradientTraceScene");
                if (traceScene)
                {
                    pass.Import(sceneName, sceneResource);
                }

                auto scope = pass.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                if (hasLights)
                {
                    scope.ReadBuffer(RHI::AttachmentId("SceneLights"));
                }
                if (traceScene)
                {
                    scope.ReadAccelerationStructure(sceneName)
                        .View(traceScene->m_view).AccelerationStructure(traceScene->m_structure)
                        .Bind(RHI::InputName("g_PreviousScene"));
                }
                scope.ReadImage(Signal::LightSampleIdentityName()).Bind(RHI::InputName("g_SampleIdentity"));
                scope.ReadImage(Signal::LightSampleDataName()).Bind(RHI::InputName("g_SampleData"));
                scope.ReadPreviousImage(Signal::LightSampleIdentityName())
                    .Bind(RHI::InputName("g_PreviousSampleIdentity"))
                    .BindValid(RHI::InputName("previousSamplesValid"));
                scope.ReadPreviousImage(Signal::LightSampleDataName())
                    .Bind(RHI::InputName("g_PreviousSampleData"))
                    .BindValid(RHI::InputName("previousSampleDataValid"));
                scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_Depth"));
                scope.ReadPreviousImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_PreviousDepth"))
                    .BindValid(RHI::InputName("previousDepthValid"));
                scope.ReadImage(RHI::AttachmentId("ResolvedVelocity")).Bind(RHI::InputName("g_Velocity"));
                for (const auto& texture : { "GBufferNormal", "GBufferSurface", "GBufferBaseColor",
                         "GBufferGeometricNormal", "GBufferShadowOriginOffset" })
                {
                    const eastl::string input(eastl::string::CtorSprintf(), "g_%s", texture);
                    scope.ReadImage(RHI::AttachmentId(texture)).Bind(RHI::InputName(input.c_str()));
                }
                scope.WriteImage(LightHistoryConfidence::Gradient).Bind(RHI::InputName("g_Gradient"));
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Constant(RHI::InputName("probeBlockSize"), block);
                scope.Constant(RHI::InputName("lightingReady"), hasLights ? 1u : 0u);
                scope.Constant(RHI::InputName("previousSceneValid"), previousScene ? 1u : 0u);
                scope.Constant(RHI::InputName("depthRejectionBias"), kDepthRejectionBias);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();
    }
}
