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
        constexpr uint32_t kFilterPassCount = 4;

        using GradientFilterTag0 = PassTag<HashString{"LightHistoryGradientFilter0"}.value()>;
        using GradientFilterTag1 = PassTag<HashString{"LightHistoryGradientFilter1"}.value()>;
        using GradientFilterTag2 = PassTag<HashString{"LightHistoryGradientFilter2"}.value()>;
        using GradientFilterTag3 = PassTag<HashString{"LightHistoryGradientFilter3"}.value()>;

        void CreateProbeImage(ComputePassScopes& pass, const RHI::AttachmentId& name)
        {
            const auto size = pass.GetRenderSize();
            const auto probeCount = [](int size)
            {
                return (static_cast<uint32_t>(size) + LightHistoryConfidence::kProbeBlockSize - 1)
                    / LightHistoryConfidence::kProbeBlockSize;
            };
            auto desc = RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderReadWrite,
                probeCount(size.x), probeCount(size.y), LightHistoryConfidence::kGradientFormat);
            desc.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
            pass.CreateImage(name, desc);
        }

        //! One A-trous pass: source is read, destination written, the stride doubles per pass.
        template <typename Tag>
        void AddGradientFilter(PassContext& ctx, const char* name, const Ptr<Resource::ShaderAsset>& shader,
            const RHI::AttachmentId& source, const RHI::AttachmentId& destination, uint32_t stepShift)
        {
            RegisterComputePass<Tag>(ctx, ObjectName(name))
                .Queue(RHI::HardwareQueueClass::Graphics)
                .ComputeShader(shader)
                .Build([source, destination, stepShift](ComputePassScopes& pass)
                {
                    const auto size = pass.GetRenderSize();
                    if (size.x <= 0 || size.y <= 0)
                    {
                        return;
                    }
                    const uint32_t width = (static_cast<uint32_t>(size.x)
                        + LightHistoryConfidence::kProbeBlockSize - 1) / LightHistoryConfidence::kProbeBlockSize;
                    const uint32_t height = (static_cast<uint32_t>(size.y)
                        + LightHistoryConfidence::kProbeBlockSize - 1) / LightHistoryConfidence::kProbeBlockSize;
                    auto scope = pass.Scope();
                    scope.ReadImage(source).Bind(RHI::InputName("g_Input"));
                    scope.WriteImage(destination).Bind(RHI::InputName("g_Output"));
                    scope.Constant(RHI::InputName("size"), eastl::array<uint32_t, 2>{ width, height });
                    scope.Constant(RHI::InputName("stepShift"), stepShift);
                    scope.Dispatch(width, height);
                    scope.Close();
                })
                .Finalize();
        }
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
                CreateProbeImage(pass, LightHistoryConfidence::Gradient);
                CreateProbeImage(pass, LightHistoryConfidence::GradientScratch);

                const bool hasLights = pass.ImportShared<LightBufferTag>(RHI::AttachmentId("SceneLights"));
                const auto sceneResource = FindReadyResource<RayTracingSceneTag>(rhiContext);
                const auto* scene = sceneResource == RHI::NullHandle ? nullptr
                    : rhiContext.TryGet<RayTracingScene>(sceneResource);
                const auto* previousScene = scene ? scene->GetPreviousTopLevel() : nullptr;
                const auto* currentScene = scene ? scene->GetCurrentTopLevel() : nullptr;
                // Both frames' scenes are needed: the probe is retested in the other one.
                const bool sceneReady = previousScene != nullptr && currentScene != nullptr;
                const RHI::AttachmentId sceneName("GradientTraceScene");
                if (sceneReady)
                {
                    pass.Import(sceneName, sceneResource);
                }

                auto scope = pass.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                if (hasLights)
                {
                    scope.ReadBuffer(RHI::AttachmentId("SceneLights"));
                }
                if (sceneReady)
                {
                    scope.ReadAccelerationStructure(sceneName)
                        .View(previousScene->m_view).AccelerationStructure(previousScene->m_structure)
                        .Bind(RHI::InputName("g_PreviousScene"));
                    scope.ReadAccelerationStructure(sceneName)
                        .View(currentScene->m_view).AccelerationStructure(currentScene->m_structure)
                        .Bind(RHI::InputName("g_CurrentScene"));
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
                // The material the cached luminance was shaded with. The geometric normal and
                // the shadow origin offset are not kept: this frame's approximate them.
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferNormal"))
                    .Bind(RHI::InputName("g_PreviousGBufferNormal"))
                    .BindValid(RHI::InputName("previousMaterialValid"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferSurface"))
                    .Bind(RHI::InputName("g_PreviousGBufferSurface"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferBaseColor"))
                    .Bind(RHI::InputName("g_PreviousGBufferBaseColor"));
                scope.WriteImage(LightHistoryConfidence::Gradient).Bind(RHI::InputName("g_Gradient"));
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Constant(RHI::InputName("probeBlockSize"), block);
                scope.Constant(RHI::InputName("lightingReady"), hasLights ? 1u : 0u);
                scope.Constant(RHI::InputName("previousSceneValid"), sceneReady ? 1u : 0u);
                scope.Constant(RHI::InputName("depthRejectionBias"), kDepthRejectionBias);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();

        auto filterShader = assets->LoadAsset<Resource::ShaderAsset>(
            Resource::AssetId::Of<Resource::ShaderAsset>("engine://Shaders/Lighting/LightHistoryGradientFilter.hlsl"));
        if (!filterShader)
        {
            LOG_ERROR("[LightHistoryGradientPass] Failed to load shader LightHistoryGradientFilter.hlsl.");
            return;
        }
        // An even pass count leaves the filtered gradient in Gradient, where the confidence
        // mapping reads it. The stride doubles each pass, as in RTXDI's FilterGradientsPass.
        static_assert(kFilterPassCount == 4, "The ping-pong below assumes an even pass count.");
        AddGradientFilter<GradientFilterTag0>(ctx, "LightHistoryGradientFilter0", filterShader,
            LightHistoryConfidence::Gradient, LightHistoryConfidence::GradientScratch, 0u);
        AddGradientFilter<GradientFilterTag1>(ctx, "LightHistoryGradientFilter1", filterShader,
            LightHistoryConfidence::GradientScratch, LightHistoryConfidence::Gradient, 1u);
        AddGradientFilter<GradientFilterTag2>(ctx, "LightHistoryGradientFilter2", filterShader,
            LightHistoryConfidence::Gradient, LightHistoryConfidence::GradientScratch, 2u);
        AddGradientFilter<GradientFilterTag3>(ctx, "LightHistoryGradientFilter3", filterShader,
            LightHistoryConfidence::GradientScratch, LightHistoryConfidence::Gradient, 3u);
    }
}
