#include "NRDInputPass.h"

#include <Binding/View/ViewBinding.h>
#include <EASTL/array.h>
#include <Feature/Lighting/LightHistoryGradientPass.h>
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
        const RHI::AttachmentId kPackedPreviousConfidence("NRDPackedPreviousConfidence");

        RHI::ImageDescriptor InputImage(const Math::Vector2Int& size, RHI::Format format)
        {
            auto desc = RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderReadWrite, size.x, size.y, format);
            desc.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
            return desc;
        }

        bool TryGetMainViewIndex(RHI::RHIContext& rhiContext, uint32_t& viewIndex)
        {
            // TODO: Resolve and validate the view before building render passes.
            const auto view = rhiContext.GetView<MainViewTag, ViewIndex>(Exclude<DeadTag, ViewInactiveTag>).front();
            return view != RHI::NullHandle && TryGetViewIndex(rhiContext, view, viewIndex);
        }
    }

    NRDInputPass::Shaders NRDInputPass::LoadShaders()
    {
        auto* assets = Service<Resource::AssetManager>::Get();
        ASSERT(assets, "AssetManager is unregister.");
        const auto load = [assets](const char* path)
        {
            const auto assetId = assets->MakeAssetId(path);
            auto shader = assetId.IsValid()
                ? assets->LoadAsset<Resource::ShaderAsset>(assetId) : Ptr<Resource::ShaderAsset>{};
            if (!shader)
            {
                LOG_ERROR("[NRDInputPass] Failed to load shader {}.", path);
            }
            return shader;
        };
        return {
            load("engine://Shaders/Lighting/NRDInput.hlsl"),
            load("engine://Shaders/Lighting/NRDConfidenceScatter.hlsl"),
            load("engine://Shaders/Lighting/NRDConfidenceResolve.hlsl"),
        };
    }

    void NRDInputPass::SetUp(PassContext& ctx, const Shaders& shaders,
        RHI::Format normalRoughnessFormat)
    {
        namespace Signal = SceneTextures::DirectLighting;
        SPARK_COMPUTE_PASS(ctx, "NRDInputPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shaders.m_pack)
            .Build([normalRoughnessFormat](ComputePassScopes& pass)
            {
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }

                const auto width = static_cast<uint32_t>(size.x);
                const auto height = static_cast<uint32_t>(size.y);
                constexpr auto packedFloatFormat = RHI::Format::R16G16B16A16_FLOAT;
                pass.CreateImage(NRDInputs::Diffuse, InputImage(size, packedFloatFormat));
                pass.CreateImage(NRDInputs::Specular, InputImage(size, packedFloatFormat));
                pass.CreateImage(NRDInputs::NormalRoughness, InputImage(size, normalRoughnessFormat));
                pass.CreateImage(NRDInputs::Motion, InputImage(size, packedFloatFormat));
                pass.CreateImage(NRDInputs::HistoryConfidenceDiffuse, InputImage(size, RHI::Format::R8_UNORM));
                pass.CreateImage(NRDInputs::HistoryConfidenceSpecular, InputImage(size, RHI::Format::R8_UNORM));
                pass.CreateImage(kPackedPreviousConfidence, InputImage(size, RHI::Format::R32_UINT));

                auto scope = pass.Scope();
                scope.ReadImage(Signal::DiffuseName()).Bind(RHI::InputName("g_RawDiffuse"));
                scope.ReadImage(Signal::SpecularName()).Bind(RHI::InputName("g_RawSpecular"));
                scope.ReadImage(Signal::NormalRoughnessName()).Bind(RHI::InputName("g_RawNormalRoughness"));
                scope.ReadImage(Signal::MotionName()).Bind(RHI::InputName("g_RawMotion"));
                scope.ReadImage(Signal::ViewZName()).Bind(RHI::InputName("g_RawViewZ"));
                uint32_t viewIndex = 0;
                uint32_t probeBlockSize = 0;
                auto& rhiContext = *RHI::RHIExecuteContext::Current();
                if (TryGetMainViewIndex(rhiContext, viewIndex))
                {
                    scope.ReadBuffer(RHI::AttachmentId("Views"));
                    scope.ReadImage(LightHistoryConfidence::Gradient).Bind(RHI::InputName("g_LightGradient"));
                    probeBlockSize = LightHistoryConfidence::kProbeBlockSize;
                }
                // The previous frame's confidence, reprojected by the motion vector.
                scope.ReadPreviousImage(NRDInputs::HistoryConfidenceDiffuse)
                    .Bind(RHI::InputName("g_PreviousDiffConfidence"))
                    .BindValid(RHI::InputName("previousConfidenceValid"));
                scope.ReadPreviousImage(NRDInputs::HistoryConfidenceSpecular)
                    .Bind(RHI::InputName("g_PreviousSpecConfidence"));
                scope.Sampler(RHI::InputName("g_LinearSampler"), RHI::SamplerState::Create(
                    RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Clamp));
                scope.WriteImage(NRDInputs::Diffuse).Bind(RHI::InputName("g_Diffuse"));
                scope.WriteImage(NRDInputs::Specular).Bind(RHI::InputName("g_Specular"));
                scope.WriteImage(NRDInputs::NormalRoughness).Bind(RHI::InputName("g_NormalRoughness"));
                scope.WriteImage(NRDInputs::Motion).Bind(RHI::InputName("g_Motion"));
                scope.WriteImage(NRDInputs::HistoryConfidenceDiffuse).Bind(RHI::InputName("g_DiffConfidence"));
                scope.WriteImage(NRDInputs::HistoryConfidenceSpecular).Bind(RHI::InputName("g_SpecConfidence"));
                scope.WriteImage(kPackedPreviousConfidence).Bind(RHI::InputName("g_PackedPreviousConfidence"));
                scope.Constant(RHI::InputName("inputSize"), eastl::array<uint32_t, 2>{ width, height });
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Constant(RHI::InputName("probeBlockSize"), probeBlockSize);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();

        SPARK_COMPUTE_PASS(ctx, "NRDConfidenceScatter")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shaders.m_scatterConfidence)
            .Build([](ComputePassScopes& pass)
            {
                const auto size = pass.GetRenderSize();
                uint32_t viewIndex = 0;
                auto& rhiContext = *RHI::RHIExecuteContext::Current();
                if (size.x <= 0 || size.y <= 0 || !TryGetMainViewIndex(rhiContext, viewIndex))
                {
                    return;
                }

                auto scope = pass.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                scope.ReadImage(Signal::MotionName()).Bind(RHI::InputName("g_RawMotion"));
                scope.ReadImage(NRDInputs::HistoryConfidenceDiffuse).Bind(RHI::InputName("g_DiffConfidence"));
                scope.ReadImage(NRDInputs::HistoryConfidenceSpecular).Bind(RHI::InputName("g_SpecConfidence"));
                scope.ReadWriteImage(kPackedPreviousConfidence).Bind(RHI::InputName("g_PackedPreviousConfidence"));
                const auto width = static_cast<uint32_t>(size.x);
                const auto height = static_cast<uint32_t>(size.y);
                scope.Constant(RHI::InputName("inputSize"), eastl::array<uint32_t, 2>{ width, height });
                scope.Constant(RHI::InputName("viewIndex"), viewIndex);
                scope.Dispatch(width, height);
                scope.Close();
            })
            .Finalize();

        SPARK_COMPUTE_PASS(ctx, "NRDConfidenceResolve")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .ComputeShader(shaders.m_resolveConfidence)
            .Build([](ComputePassScopes& pass)
            {
                const auto size = pass.GetRenderSize();
                if (size.x <= 0 || size.y <= 0)
                {
                    return;
                }

                pass.CreateImage(NRDInputs::PreviousConfidenceDiffuse, InputImage(size, RHI::Format::R8_UNORM));
                pass.CreateImage(NRDInputs::PreviousConfidenceSpecular, InputImage(size, RHI::Format::R8_UNORM));
                auto scope = pass.Scope();
                scope.ReadImage(kPackedPreviousConfidence).Bind(RHI::InputName("g_PackedPreviousConfidence"));
                scope.WriteImage(NRDInputs::PreviousConfidenceDiffuse).Bind(RHI::InputName("g_DiffConfidence"));
                scope.WriteImage(NRDInputs::PreviousConfidenceSpecular).Bind(RHI::InputName("g_SpecConfidence"));
                scope.Dispatch(static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y));
                scope.Close();
            })
            .Finalize();
    }
}
