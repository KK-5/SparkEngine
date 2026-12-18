#include "TonemapPass.h"

#include <RHI/HardwareQueue.h>
#include <RHI/Command/DrawItem.h>
#include <RHI/Resource/Sampler/SamplerState.h>

#include <Pass/PassContext.h>
#include <Pass/PassTag.h>
#include <Pass/RenderPass.h>

#include <RenderGraph/RenderGraphBuilder.h>

#include <Binding/View/ViewBinding.h>
#include <View/MainView.h>
#include <View/ViewTags.h>
#include <View/ViewComponents.h>

#include <Feature/PostProcess/FullScreenPass.h>
#include <Feature/PostProcess/PostProcessResources.h>

namespace Spark::Render
{
    RenderPassConfig TonemapPass::DefaultConfig()
    {
        // Color-only pass writing the LDR swap chain — no depth: the full-screen triangle
        // covers every pixel, so there is no depth test and no depth attachment
        // (m_depthStencilFormat stays Format::Unknown). The color format must match the swap
        // chain (R8G8B8A8_UNORM, see RenderSystem::InitRHIData).
        return PostProcess::FullScreenPassConfig(
            "engine://Shaders/Tonemap/Tonemap.hlsl", RHI::Format::R8G8B8A8_UNORM);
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
                auto& rhiContext = *RHI::RHIExecuteContext::Current();

                p.ImportShared<ViewBufferTag>(RHI::AttachmentId("Views"));
                // TonemapPass is the first pass to touch the swap chain, so it owns the import;
                // DebugDisplayPass and UIPass write the same imported "SwapChain" afterwards.
                // Cleared (black) so the warmup frame — before SceneColor is ready and the draw
                // is dropped — is not garbage.
                p.Import(RHI::AttachmentId("SwapChain"), p.GetCurrentSwapChainResource());

                RHI::AttachmentLoadStoreAction clear;
                clear.m_loadAction  = RHI::AttachmentLoadAction::Clear;
                clear.m_storeAction = RHI::AttachmentStoreAction::Store;
                clear.m_clearValue  = RHI::ClearValue::CreateVector4Float(0.f, 0.f, 0.f, 1.f);

                auto scope = p.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                scope.RenderTarget(RHI::AttachmentId("SwapChain"), clear);
                scope.ReadImage(PostProcess::SceneColorName(rhiContext)).Bind(RHI::InputName("g_SceneColor"));

                // lerp(scene, glow, intensity): the light the glow scatters is taken from the
                // scene, not added to it.
                float sceneWeight = 1.0f;
                float bloomWeight = 0.0f;
                if (const ViewBloom* bloom = FindMainViewComponent<ViewBloom>(rhiContext))
                {
                    sceneWeight = 1.0f - bloom->m_intensity;
                    bloomWeight = bloom->m_intensity * PostProcess::BloomScale(p.GetRenderSize());
                    scope.ReadImage(PostProcess::BloomName()).Bind(RHI::InputName("g_Bloom"));
                }
                scope.Constant(RHI::InputName("g_SceneWeight"), sceneWeight);
                scope.Constant(RHI::InputName("g_BloomWeight"), bloomWeight);

                // AgX graded by the look while the view has one; otherwise Reinhard, and the look
                // is unused.
                const ViewTonemap* tonemap = FindMainViewComponent<ViewTonemap>(rhiContext);
                const ViewTonemap look = tonemap != nullptr ? *tonemap : ViewTonemap{};
                scope.Constant(RHI::InputName("g_TonemapEnabled"), tonemap != nullptr ? 1u : 0u);
                scope.Constant(RHI::InputName("g_LookContrast"), look.m_contrast);
                scope.Constant(RHI::InputName("g_LookSaturation"), look.m_saturation);
                scope.Constant(RHI::InputName("g_LookGreyscale"), look.m_greyscale ? 1u : 0u);

                scope.Sampler(RHI::InputName("g_LinearSampler"),
                    RHI::SamplerState::Create(RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Clamp));
                scope.Draw(RHI::DrawLinear(3, 0)); // full-screen triangle
                scope.Close();
            })
            .Finalize()
        ;
    }
}
