#include "LightHistoryGradientPass.h"

#include <Binding/Scene/SceneBinding.h>
#include <Binding/View/ViewBinding.h>
#include <Feature/SceneTextures/SceneTextures.h>
#include <Log/ILogSystem.h>
#include <Pass/ComputePass.h>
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

    Ptr<Resource::ShaderAsset> LightHistoryGradientPass::LoadShader()
    {
        auto* assets = Service<Resource::AssetManager>::Get();
        ASSERT(assets, "AssetManager is unregister.");
        const auto assetId = assets->MakeAssetId("engine://Shaders/Lighting/LightHistoryGradient.hlsl");
        auto shader = assetId.IsValid()
            ? assets->LoadAsset<Resource::ShaderAsset>(assetId) : Ptr<Resource::ShaderAsset>{};
        if (!shader)
        {
            LOG_ERROR("[LightHistoryGradientPass] Failed to load shader LightHistoryGradient.hlsl.");
        }
        return shader;
    }

    void LightHistoryGradientPass::SetUp(PassContext& ctx, const Ptr<Resource::ShaderAsset>& shader)
    {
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

                const uint32_t block = kProbeBlockSize;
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

                auto scope = pass.Scope();
                if (hasLights)
                {
                    scope.ReadBuffer(RHI::AttachmentId("SceneLights"));
                }
                scope.ReadImage(Signal::LightSampleIdentityName()).Bind(RHI::InputName("g_SampleIdentity"));
                scope.ReadImage(Signal::LightSampleDataName()).Bind(RHI::InputName("g_SampleData"));
                scope.ReadPreviousImage(Signal::LightSampleIdentityName())
                    .Bind(RHI::InputName("g_PreviousSampleIdentity"))
                    .BindValid(RHI::InputName("previousSamplesValid"));
                scope.ReadPreviousImage(Signal::LightSampleDataName())
                    .Bind(RHI::InputName("g_PreviousSampleData"));
                scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_Depth"));
                scope.ReadPreviousImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_PreviousDepth"))
                    .BindValid(RHI::InputName("previousDepthValid"));
                scope.ReadImage(RHI::AttachmentId("ResolvedVelocity")).Bind(RHI::InputName("g_Velocity"));
                for (const auto& texture : { "GBufferNormal", "GBufferSurface", "GBufferBaseColor" })
                {
                    const eastl::string input(eastl::string::CtorSprintf(), "g_%s", texture);
                    scope.ReadImage(RHI::AttachmentId(texture)).Bind(RHI::InputName(input.c_str()));
                }
                scope.Sampler(RHI::InputName("g_MaterialSampler"), RHI::SamplerState::Create(
                    RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Wrap));
                scope.WriteImage(LightHistoryConfidence::Gradient).Bind(RHI::InputName("g_Gradient"));
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Constant(RHI::InputName("probeBlockSize"), block);
                scope.Constant(RHI::InputName("lightingReady"), hasLights ? 1u : 0u);
                scope.Constant(RHI::InputName("depthRejectionBias"), kDepthRejectionBias);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();
    }
}
