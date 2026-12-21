#include "ReSTIRDIGradientPass.h"
#include "ReSTIRDIReservoir.h"

#include <Binding/Material/MaterialBinding.h>
#include <Binding/Scene/SceneBinding.h>
#include <Binding/View/ViewBinding.h>
#include <EASTL/array.h>
#include <Feature/SceneTextures/SceneTextures.h>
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
        uint32_t ProbeCount(uint32_t pixelCount)
        {
            constexpr uint32_t factor = ReSTIRDIConfidence::kGradFactor;
            return (pixelCount + factor - 1) / factor;
        }

        bool TryGetGradientView(RHI::RHIContext& rhiContext, uint32_t& viewIndex)
        {
            const auto view = rhiContext.GetView<MainViewTag, ViewIndex>(
                Exclude<DeadTag, ViewInactiveTag>).front();
            return view != RHI::NullHandle && TryGetViewIndex(rhiContext, view, viewIndex);
        }

        Ptr<Resource::ShaderAsset> LoadShader(const char* path)
        {
            auto* assets = Service<Resource::AssetManager>::Get();
            ASSERT(assets, "AssetManager is unregister.");
            auto shader = assets->LoadAsset<Resource::ShaderAsset>(
                Resource::AssetId::Of<Resource::ShaderAsset>(path));
            if (!shader)
            {
                LOG_ERROR("[ReSTIRDIGradientPass] Failed to load shader {}.", path);
            }
            return shader;
        }

        RHI::ImageDescriptor ComputeImage(uint32_t width, uint32_t height, RHI::Format format)
        {
            auto desc = RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderReadWrite,
                width, height, format);
            desc.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
            return desc;
        }
    }

    void ReSTIRDIGradientPass::SetUp(PassContext& ctx)
    {
        namespace Signal = SceneTextures::DirectLighting;
        namespace Confidence = ReSTIRDIConfidence;

        const auto gradientShader = LoadShader("engine://Shaders/Lighting/ReSTIRDIGradient.hlsl");
        const auto filterShader = LoadShader("engine://Shaders/Lighting/ReSTIRDIGradientFilter.hlsl");
        const auto confidenceShader = LoadShader("engine://Shaders/Lighting/ReSTIRDIConfidence.hlsl");

        SPARK_COMPUTE_PASS(ctx, "ReSTIRDIGradientPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(gradientShader)
            .Build([](ComputePassScopes& pass)
            {
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }

                const uint32_t width = ProbeCount(static_cast<uint32_t>(size.x));
                const uint32_t height = ProbeCount(static_cast<uint32_t>(size.y));
                pass.CreateImage(Confidence::Gradient, ComputeImage(width, height, Confidence::kGradientFormat));

                // Created before the view check: consumers bind them unconditionally.
                auto& rhiContext = *RHI::RHIExecuteContext::Current();
                uint32_t viewIndex = 0;
                if (!TryGetGradientView(rhiContext, viewIndex))
                {
                    return;
                }

                const bool hasLights = pass.ImportShared<LightBufferTag>(RHI::AttachmentId("SceneLights"));
                const bool hasMesh = pass.ImportShared<MeshGeometryPoolTag>(RHI::AttachmentId("LightingMesh"));
                pass.ImportSharedSet<MaterialTextureTag>(RHI::AttachmentId("MaterialTextures"));
                const auto sceneResource = FindReadyResource<RayTracingSceneTag>(rhiContext);
                const auto* scene = sceneResource == RHI::NullHandle ? nullptr
                    : rhiContext.TryGet<RayTracingScene>(sceneResource);
                const auto* previousScene = scene ? scene->GetPreviousTopLevel() : nullptr;
                const auto* currentScene = scene ? scene->GetCurrentTopLevel() : nullptr;
                const bool sceneReady = previousScene != nullptr && currentScene != nullptr;
                const RHI::AttachmentId sceneName("ReSTIRDIGradientTraceScene");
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
                if (hasMesh)
                {
                    scope.ReadBuffer(RHI::AttachmentId("LightingMesh"));
                    scope.ReadSet(RHI::AttachmentId("MaterialTextures"));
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
                scope.Sampler(RHI::InputName("g_MaterialSampler"), RHI::SamplerState::Create(
                    RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Wrap));
                // RTXDI's u_RestirLuminance and t_PrevRestirLuminance.
                scope.ReadImage(Signal::RestirLuminanceName()).Bind(RHI::InputName("g_Luminance"));
                scope.ReadPreviousImage(Signal::RestirLuminanceName())
                    .Bind(RHI::InputName("g_PreviousLuminance"))
                    .BindValid(RHI::InputName("previousLuminanceValid"));
                scope.ReadImage(ReSTIRDIReservoirs::TemporalSamplePositions)
                    .Bind(RHI::InputName("g_TemporalSamplePositions"));
                scope.ReadImage(ReSTIRDIReservoirs::FinalSample).Bind(RHI::InputName("g_ReservoirSample"));
                scope.ReadImage(ReSTIRDIReservoirs::FinalWeights).Bind(RHI::InputName("g_ReservoirWeights"));
                scope.ReadPreviousImage(ReSTIRDIReservoirs::FinalSample)
                    .Bind(RHI::InputName("g_PreviousReservoirSample"))
                    .BindValid(RHI::InputName("previousReservoirValid"));
                scope.ReadPreviousImage(ReSTIRDIReservoirs::FinalWeights)
                    .Bind(RHI::InputName("g_PreviousReservoirWeights"));
                scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_Depth"));
                scope.ReadPreviousImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_PreviousDepth"))
                    .BindValid(RHI::InputName("previousDepthValid"));
                scope.ReadImage(RHI::AttachmentId("GBufferWorldMotion")).Bind(RHI::InputName("g_WorldMotion"));
                for (const auto& texture : { "GBufferNormal", "GBufferSurface", "GBufferBaseColor" })
                {
                    const eastl::string input(eastl::string::CtorSprintf(), "g_%s", texture);
                    scope.ReadImage(RHI::AttachmentId(texture)).Bind(RHI::InputName(input.c_str()));
                }
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferNormal"))
                    .Bind(RHI::InputName("g_PreviousGBufferNormal"))
                    .BindValid(RHI::InputName("previousMaterialValid"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferSurface"))
                    .Bind(RHI::InputName("g_PreviousGBufferSurface"));
                scope.ReadPreviousImage(RHI::AttachmentId("GBufferBaseColor"))
                    .Bind(RHI::InputName("g_PreviousGBufferBaseColor"));
                scope.WriteImage(Confidence::Gradient).Bind(RHI::InputName("g_Gradient"));
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Constant(RHI::InputName("gradFactor"), Confidence::kGradFactor);
                scope.Constant(RHI::InputName("lightingReady"), (hasLights && hasMesh) ? 1u : 0u);
                scope.Constant(RHI::InputName("previousSceneValid"), sceneReady ? 1u : 0u);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();

        SPARK_COMPUTE_PASS(ctx, "ReSTIRDIGradientFilterPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(filterShader)
            .Build([](ComputePassScopes& pass)
            {
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }
                const uint32_t width = ProbeCount(static_cast<uint32_t>(size.x));
                const uint32_t height = ProbeCount(static_cast<uint32_t>(size.y));
                pass.CreateImage(Confidence::GradientScratch, ComputeImage(width, height, Confidence::kGradientFormat));

                uint32_t viewIndex = 0;
                if (!TryGetGradientView(*RHI::RHIExecuteContext::Current(), viewIndex))
                {
                    return;
                }

                // Start from Gradient, then alternate the destination on each pass.
                for (uint32_t passIndex = 0; passIndex < Confidence::kFilterPasses; ++passIndex)
                {
                    const bool inputFirst = (passIndex % 2) == 0;
                    auto scope = pass.Scope();
                    scope.ReadImage(inputFirst ? Confidence::Gradient : Confidence::GradientScratch)
                        .Bind(RHI::InputName("g_Input"));
                    scope.WriteImage(inputFirst ? Confidence::GradientScratch : Confidence::Gradient)
                        .Bind(RHI::InputName("g_Output"));
                    scope.Constant(RHI::InputName("size"), eastl::array<uint32_t, 2>{ width, height });
                    scope.Constant(RHI::InputName("passIndex"), passIndex);
                    scope.Dispatch(width, height);
                    scope.Close();
                }
            })
            .Finalize();

        SPARK_COMPUTE_PASS(ctx, "ReSTIRDIConfidencePass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(confidenceShader)
            .Build([](ComputePassScopes& pass)
            {
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }
                pass.CreateImage(Confidence::DiffuseConfidence, ComputeImage(static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), Confidence::kConfidenceFormat));
                pass.CreateImage(Confidence::SpecularConfidence, ComputeImage(static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), Confidence::kConfidenceFormat));

                uint32_t viewIndex = 0;
                if (!TryGetGradientView(*RHI::RHIExecuteContext::Current(), viewIndex))
                {
                    return;
                }

                auto scope = pass.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                scope.ReadImage(Confidence::FilteredGradient()).Bind(RHI::InputName("g_Gradient"));
                scope.ReadImage(RHI::AttachmentId("ResolvedVelocity")).Bind(RHI::InputName("g_Velocity"));
                scope.ReadPreviousImage(Confidence::DiffuseConfidence)
                    .Bind(RHI::InputName("g_PreviousDiffConfidence"))
                    .BindValid(RHI::InputName("previousConfidenceValid"));
                scope.ReadPreviousImage(Confidence::SpecularConfidence)
                    .Bind(RHI::InputName("g_PreviousSpecConfidence"));
                scope.Sampler(RHI::InputName("g_LinearSampler"), RHI::SamplerState::Create(
                    RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Clamp));
                scope.WriteImage(Confidence::DiffuseConfidence).Bind(RHI::InputName("g_DiffConfidence"));
                scope.WriteImage(Confidence::SpecularConfidence).Bind(RHI::InputName("g_SpecConfidence"));
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Constant(RHI::InputName("gradFactor"), Confidence::kGradFactor);
                scope.Constant(RHI::InputName("darknessBias"), Confidence::kDarknessBias);
                scope.Constant(RHI::InputName("blendFactor"), Confidence::kBlendFactor);
                scope.Dispatch(static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y));
                scope.Close();
            })
            .Finalize();
    }
}
