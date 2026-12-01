#include "TonemapPass.h"

#include <RHI/HardwareQueue.h>
#include <RHI/Command/DrawItem.h>
#include <RHI/Command/CommandList.h>
#include <RHI/Pipeline/InputStreamLayoutBuilder.h>
#include <RHI/Resource/Image/ImageView.h>
#include <RHI/Resource/Sampler/SamplerState.h>

#include <Pass/PassContext.h>
#include <Pass/PassTag.h>
#include <Pass/RenderPass.h>

#include <RenderGraph/RenderGraphBuilder.h>
#include <RenderGraph/RenderGraphCompiler.h>
#include <RenderGraph/RenderGraphExecuter.h>

#include <Binding/View/ViewBinding.h>
#include <CoreComponents/Tags.h>
#include <View/ViewTags.h>
#include <View/MainView.h>
#include <View/ViewComponents.h>
#include <View/ViewportRenderSettings.h>

#include <Feature/Lighting/LightHistoryGradientPass.h>
#include <Feature/NRD/NRDInputPass.h>
#include <Feature/NRD/NRDViewOutput.h>
#include <Feature/PostProcess/PostProcessResources.h>

#include <Resource/AssetManagerInterface.h>

namespace Spark::Render
{
    RenderPassConfig TonemapPass::DefaultConfig()
    {
        auto* assetManager = Service<Resource::AssetManager>::Get();
        ASSERT(assetManager, "AssetManager is unregister.");

        Resource::AssetId assetId = assetManager->MakeAssetId("engine://Shaders/Tonemap/Tonemap.hlsl");
        if (!assetId.IsValid())
        {
            LOG_ERROR("[TonemapPass] Failed to load shader Tonemap.hlsl.");
            return {};
        }
        auto shaderAsset = assetManager->LoadAsset<Resource::ShaderAsset>(assetId);

        // Color-only pass writing the LDR swap chain — no depth. The full-screen triangle
        // covers every pixel, so there is no depth test and no depth attachment
        // (m_depthStencilFormat stays Format::Unknown). The color format must match the
        // swap chain (R8G8B8A8_UNORM, see RenderSystem::InitRHIData).
        RHI::RenderTargetLayout rt;
        rt.m_colorAttachmentCount = 1;
        rt.m_colorFormats[0]      = RHI::Format::R8G8B8A8_UNORM;

        // Empty input layout: the full-screen triangle is generated from SV_VertexID.
        RHI::InputStreamLayoutBuilder builder;
        builder.SetTopology(RHI::PrimitiveTopology::TriangleList);
        RHI::InputStreamLayout input = builder.End();

        RHI::RenderStates states;
        states.m_depthStencilState.m_depth.m_enable   = 0;
        states.m_depthStencilState.m_stencil.m_enable = 0;
        states.m_rasterState.m_cullMode               = RHI::CullMode::None; // full-screen triangle

        RenderPassConfig cfg;
        cfg.m_vertexShader       = shaderAsset;
        cfg.m_fragmentShader     = shaderAsset;
        cfg.m_renderTargetLayout = rt;
        cfg.m_inputLayout        = input;
        cfg.m_renderStates       = states;


        return cfg;
    }

    void TonemapPass::SetUp(PassContext& ctx, const RenderPassConfig& cfg)
    {
        SPARK_RENDER_PASS(ctx, "TonemapPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .VertexShader(cfg.m_vertexShader)
            .FragmentShader(cfg.m_fragmentShader)
            .InputLayout(cfg.m_inputLayout)
            .RenderTargetLayout(cfg.m_renderTargetLayout)
            .RenderStates(cfg.m_renderStates)
            .RendersView<OutputViewTag>()
            .Build([](RenderPassScopes& p)
            {
                p.ImportShared<ViewBufferTag>(RHI::AttachmentId("Views"));
                // TonemapPass is the first pass to touch the swap chain, so it owns the import;
                // UIPass writes the same imported "SwapChain" afterwards. Cleared (black) so the
                // warmup frame — before SceneColor is ready and the draw is dropped — is not garbage.
                p.Import(RHI::AttachmentId("SwapChain"), p.GetCurrentSwapChainResource());

                RHI::AttachmentLoadStoreAction clear;
                clear.m_loadAction  = RHI::AttachmentLoadAction::Clear;
                clear.m_storeAction = RHI::AttachmentStoreAction::Store;
                clear.m_clearValue  = RHI::ClearValue::CreateVector4Float(0.f, 0.f, 0.f, 1.f);

                auto& rhiContext = *RHI::RHIExecuteContext::Current();
                bool showNormals = false;
                bool showConfidence = false;
                bool showGradient = false;
                for (auto [view, viewport] : rhiContext.GetView<OutputViewTag, ViewportRenderSettings>(Exclude<DeadTag, ViewInactiveTag>).each())
                {
                    showNormals = viewport.m_mode == ViewportRenderMode::Normals;
                    showConfidence = viewport.m_mode == ViewportRenderMode::Confidence;
                    showGradient = viewport.m_mode == ViewportRenderMode::Gradient;
                    break;
                }
                // Confidence exists only while the denoiser runs; other frames fall back to Lit.
                showConfidence = showConfidence
                    && rhiContext.GetView<MainViewTag, NRDViewOutput>(Exclude<DeadTag, ViewInactiveTag>).front() != RHI::NullHandle;

                auto s = p.Scope();
                s.ReadBuffer(RHI::AttachmentId("Views"));
                s.RenderTarget(RHI::AttachmentId("SwapChain"), clear);
                s.Constant(RHI::InputName("showNormals"), showNormals ? 1u : 0u);
                s.Constant(RHI::InputName("showConfidence"), showConfidence ? 1u : 0u);
                s.Constant(RHI::InputName("showGradient"), showGradient ? 1u : 0u);
                s.Constant(RHI::InputName("gradientBlockSize"), LightHistoryConfidence::kProbeBlockSize);
                if (showNormals)
                {
                    s.ReadImage(RHI::AttachmentId("GBufferNormal")).Bind(RHI::InputName("g_GBufferNormal"));
                    s.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT).Bind(RHI::InputName("g_SceneDepth"));
                }
                else if (showConfidence)
                {
                    s.ReadImage(NRDInputs::HistoryConfidenceDiffuse).Bind(RHI::InputName("g_DiffConfidence"));
                    s.ReadImage(NRDInputs::HistoryConfidenceSpecular).Bind(RHI::InputName("g_SpecConfidence"));
                }
                else if (showGradient)
                {
                    s.ReadImage(LightHistoryConfidence::Gradient).Bind(RHI::InputName("g_LightGradient"));
                }
                else
                {
                    s.ReadImage(PostProcess::SceneColorName(rhiContext)).Bind(RHI::InputName("g_SceneColor"));

                    // lerp(scene, glow, intensity): the light the glow scatters is taken from the
                    // scene, not added to it.
                    float sceneWeight = 1.0f;
                    float bloomWeight = 0.0f;
                    if (const ViewBloom* bloom = FindMainViewComponent<ViewBloom>(rhiContext))
                    {
                        sceneWeight = 1.0f - bloom->m_intensity;
                        bloomWeight = bloom->m_intensity * PostProcess::BloomScale(p.GetRenderSize());
                        s.ReadImage(PostProcess::BloomName()).Bind(RHI::InputName("g_Bloom"));
                    }
                    s.Constant(RHI::InputName("g_SceneWeight"), sceneWeight);
                    s.Constant(RHI::InputName("g_BloomWeight"), bloomWeight);

                    // AgX graded by the look while the view has one; otherwise Reinhard, and the look
                    // is unused.
                    const ViewTonemap* tonemap = FindMainViewComponent<ViewTonemap>(rhiContext);
                    const ViewTonemap look = tonemap != nullptr ? *tonemap : ViewTonemap{};
                    s.Constant(RHI::InputName("g_TonemapEnabled"), tonemap != nullptr ? 1u : 0u);
                    s.Constant(RHI::InputName("g_LookContrast"), look.m_contrast);
                    s.Constant(RHI::InputName("g_LookSaturation"), look.m_saturation);
                    s.Constant(RHI::InputName("g_LookGreyscale"), look.m_greyscale ? 1u : 0u);
                }

                s.Sampler(RHI::InputName("g_LinearSampler"),
                    RHI::SamplerState::Create(RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Clamp));
                s.Draw(RHI::DrawLinear(3, 0)); // full-screen triangle
                s.Close();
            })
            .Finalize()
        ;
    }
}
