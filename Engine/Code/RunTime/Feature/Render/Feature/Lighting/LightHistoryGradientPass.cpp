#include "LightHistoryGradientPass.h"
#include "ReSTIRDIReservoir.h"

#include <Binding/Material/MaterialBinding.h>
#include <Binding/Scene/SceneBinding.h>
#include <Binding/View/ViewBinding.h>
#include <EASTL/array.h>
#include <Geometry/MeshGeometry.h>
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

        uint32_t ProbeCount(uint32_t pixelCount)
        {
            constexpr uint32_t blockSize = LightHistoryConfidence::kProbeBlockSize;
            return (pixelCount + blockSize - 1) / blockSize;
        }

        bool TryGetGradientView(RHI::RHIContext& rhiContext, uint32_t& viewIndex)
        {
            const auto view = rhiContext.GetView<MainViewTag, ViewIndex>(
                Exclude<DeadTag, ViewInactiveTag>).front();
            return view != RHI::NullHandle && TryGetViewIndex(rhiContext, view, viewIndex);
        }

        void SetUpGradientFilter(PassContext& ctx, Resource::AssetManager& assets)
        {
            auto shader = assets.LoadAsset<Resource::ShaderAsset>(Resource::AssetId::Of<Resource::ShaderAsset>(
                "engine://Shaders/Lighting/LightHistoryGradientFilter.hlsl"));
            if (!shader)
            {
                LOG_ERROR("[LightHistoryGradientFilterPass] Failed to load shader LightHistoryGradientFilter.hlsl.");
                return;
            }

            SPARK_COMPUTE_PASS(ctx, "LightHistoryGradientFilterPass")
                .Queue(RHI::HardwareQueueClass::Graphics)
                .ComputeShader(shader)
                .Build([](ComputePassScopes& pass)
                {
                    const auto size = pass.GetRenderSize();
                    uint32_t viewIndex = 0;
                    if (size.x <= 0 || size.y <= 0 || !TryGetGradientView(*RHI::RHIExecuteContext::Current(), viewIndex))
                    {
                        return;
                    }

                    const uint32_t width = ProbeCount(static_cast<uint32_t>(size.x));
                    const uint32_t height = ProbeCount(static_cast<uint32_t>(size.y));
                    const auto& gradient = LightHistoryConfidence::Gradient;
                    const RHI::AttachmentId scratch("LightHistoryGradientScratch");
                    auto desc = RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderReadWrite,
                        width, height, LightHistoryConfidence::kGradientFormat);
                    desc.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
                    pass.CreateImage(scratch, desc);

                    // Two rounds at strides 1 and 2 give a radius of three probes and leave
                    // the final result in the gradient read by NRD and the debug view.
                    for (uint32_t stepShift = 0; stepShift < 2; ++stepShift)
                    {
                        const bool first = stepShift == 0;
                        auto scope = pass.Scope();
                        scope.ReadBuffer(RHI::AttachmentId("Views"));
                        scope.ReadImage(first ? gradient : scratch).Bind(RHI::InputName("g_Input"));
                        scope.WriteImage(first ? scratch : gradient).Bind(RHI::InputName("g_Output"));
                        scope.Constant(RHI::InputName("size"), eastl::array<uint32_t, 2>{ width, height });
                        scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                        scope.Constant(RHI::InputName("probeBlockSize"), LightHistoryConfidence::kProbeBlockSize);
                        scope.Constant(RHI::InputName("stepShift"), stepShift);
                        scope.Dispatch(width, height);
                        scope.Close();
                    }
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
                uint32_t viewIndex = 0;
                if (!TryGetGradientView(rhiContext, viewIndex))
                {
                    return;
                }

                const uint32_t block = LightHistoryConfidence::kProbeBlockSize;
                const uint32_t width = ProbeCount(static_cast<uint32_t>(size.x));
                const uint32_t height = ProbeCount(static_cast<uint32_t>(size.y));
                auto gradient = RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderReadWrite,
                    width, height, LightHistoryConfidence::kGradientFormat);
                gradient.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
                pass.CreateImage(LightHistoryConfidence::Gradient, gradient);

                const bool hasLights = pass.ImportShared<LightBufferTag>(RHI::AttachmentId("SceneLights"));
                // Emissive mesh samples are rebuilt from the geometry pool and the material
                // textures, so both are part of the probe.
                const bool hasMesh = pass.ImportShared<MeshGeometryPoolTag>(RHI::AttachmentId("LightingMesh"));
                pass.ImportSharedSet<MaterialTextureTag>(RHI::AttachmentId("MaterialTextures"));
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
                // The reservoir records carry the probe's sample and the visibility its source
                // frame measured; the other frame is retested against that frame's scene.
                scope.ReadImage(ReSTIRDIReservoirs::FinalSample).Bind(RHI::InputName("g_ReservoirSample"));
                scope.ReadImage(ReSTIRDIReservoirs::FinalWeights).Bind(RHI::InputName("g_ReservoirWeights"));
                scope.ReadPreviousImage(ReSTIRDIReservoirs::FinalSample)
                    .Bind(RHI::InputName("g_PreviousReservoirSample"))
                    .BindValid(RHI::InputName("previousReservoirValid"));
                scope.ReadPreviousImage(ReSTIRDIReservoirs::FinalWeights)
                    .Bind(RHI::InputName("g_PreviousReservoirWeights"));
                if (hasMesh)
                {
                    scope.ReadBuffer(RHI::AttachmentId("LightingMesh"));
                    scope.ReadSet(RHI::AttachmentId("MaterialTextures"));
                }
                scope.Sampler(RHI::InputName("g_MaterialSampler"), RHI::SamplerState::Create(
                    RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Wrap));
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
                // The material and the geometric surface the cached luminance was shaded with.
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferNormal"))
                    .Bind(RHI::InputName("g_PreviousGBufferNormal"))
                    .BindValid(RHI::InputName("previousMaterialValid"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferSurface"))
                    .Bind(RHI::InputName("g_PreviousGBufferSurface"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferBaseColor"))
                    .Bind(RHI::InputName("g_PreviousGBufferBaseColor"));
                // Written by the same GBuffer pass, so they share the validity of the three above;
                // the shader reads none of them when the previous frame left no history.
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferGeometricNormal"))
                    .Bind(RHI::InputName("g_PreviousGBufferGeometricNormal"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferShadowOriginOffset"))
                    .Bind(RHI::InputName("g_PreviousGBufferShadowOriginOffset"));
                scope.WriteImage(LightHistoryConfidence::Gradient).Bind(RHI::InputName("g_Gradient"));
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Constant(RHI::InputName("probeBlockSize"), block);
                scope.Constant(RHI::InputName("lightingReady"), (hasLights && hasMesh) ? 1u : 0u);
                scope.Constant(RHI::InputName("previousSceneValid"), sceneReady ? 1u : 0u);
                scope.Constant(RHI::InputName("depthRejectionBias"), kDepthRejectionBias);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();

        SetUpGradientFilter(ctx, *assets);
    }
}
