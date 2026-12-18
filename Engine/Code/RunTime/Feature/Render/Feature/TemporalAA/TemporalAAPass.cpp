#include "TemporalAAPass.h"

#include <RHI/HardwareQueue.h>
#include <RHI/Command/DrawItem.h>
#include <RHI/Command/CommandList.h>
#include <RHI/Pipeline/InputStreamLayoutBuilder.h>
#include <RHI/Resource/Image/ImageDescriptor.h>
#include <RHI/Resource/Image/ImageView.h>
#include <RHI/Resource/Sampler/SamplerState.h>

#include <Pass/PassContext.h>
#include <Pass/PassTag.h>
#include <Pass/RenderPass.h>

#include <RenderGraph/RenderGraphBuilder.h>
#include <RenderGraph/RenderGraphCompiler.h>
#include <RenderGraph/RenderGraphExecuter.h>

#include <Binding/View/ViewBinding.h>
#include <View/ViewTags.h>
#include <View/MainView.h>
#include <View/ViewComponents.h>

#include <Feature/PostProcess/PostProcessResources.h>

#include <Resource/AssetManagerInterface.h>

namespace Spark::Render
{
    RenderPassConfig TemporalAAPass::DefaultConfig()
    {
        auto* assetManager = Service<Resource::AssetManager>::Get();
        ASSERT(assetManager, "AssetManager is unregister.");

        Resource::AssetId assetId = assetManager->MakeAssetId("engine://Shaders/TemporalAA/TemporalAA.hlsl");
        if (!assetId.IsValid())
        {
            LOG_ERROR("[TemporalAAPass] Failed to load shader TemporalAA.hlsl.");
            return {};
        }
        auto shaderAsset = assetManager->LoadAsset<Resource::ShaderAsset>(assetId);

        // Every pixel is written, so no depth test and no depth attachment.
        RHI::RenderTargetLayout rt;
        rt.m_colorAttachmentCount = 1;
        rt.m_colorFormats[0]      = RHI::Format::R16G16B16A16_FLOAT;

        RHI::InputStreamLayoutBuilder builder;
        builder.SetTopology(RHI::PrimitiveTopology::TriangleList);
        RHI::InputStreamLayout input = builder.End();

        RHI::RenderStates states;
        states.m_depthStencilState.m_depth.m_enable   = 0;
        states.m_depthStencilState.m_stencil.m_enable = 0;
        states.m_rasterState.m_cullMode               = RHI::CullMode::None;

        RenderPassConfig cfg;
        cfg.m_vertexShader       = shaderAsset;
        cfg.m_fragmentShader     = shaderAsset;
        cfg.m_renderTargetLayout = rt;
        cfg.m_inputLayout        = input;
        cfg.m_renderStates       = states;
        return cfg;
    }

    void TemporalAAPass::SetUp(PassContext& ctx, const RenderPassConfig& cfg)
    {
        SPARK_RENDER_PASS(ctx, "TemporalAAPass")
            .Queue(RHI::HardwareQueueClass::Graphics)
            .VertexShader(cfg.m_vertexShader)
            .FragmentShader(cfg.m_fragmentShader)
            .InputLayout(cfg.m_inputLayout)
            .RenderTargetLayout(cfg.m_renderTargetLayout)
            .RenderStates(cfg.m_renderStates)
            .RendersView<MainViewTag>()
            .Build([](RenderPassScopes& p)
            {
                p.ImportShared<ViewBufferTag>(RHI::AttachmentId("Views"));
                // Declaring nothing skips the pass this frame.
                const ViewTemporalAA* settings = FindMainViewComponent<ViewTemporalAA>(*RHI::RHIExecuteContext::Current());
                if (!settings)
                {
                    return;
                }

                const auto size = p.GetRenderSize();
                p.CreateImage(PostProcess::TemporalAAName(), RHI::ImageDescriptor::Create2D(
                    RHI::ImageBindFlags::Color | RHI::ImageBindFlags::ShaderRead,
                    size.x, size.y, RHI::Format::R16G16B16A16_FLOAT));

                RHI::AttachmentLoadStoreAction clear;
                clear.m_clearValue  = RHI::ClearValue::CreateVector4Float(0.f, 0.f, 0.f, 0.f);
                clear.m_loadAction  = RHI::AttachmentLoadAction::Clear;
                clear.m_storeAction = RHI::AttachmentStoreAction::Store;

                auto scope = p.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                scope.RenderTarget(PostProcess::TemporalAAName(), clear);
                scope.ReadPreviousImage(PostProcess::TemporalAAName())
                    .Bind(RHI::InputName("g_History"))
                    .BindValid(RHI::InputName("g_TemporalAAHistoryValid"));
                scope.ReadPreviousImage(RHI::AttachmentId("SceneDepth"))
                    .Format(RHI::Format::R32_FLOAT)
                    .Bind(RHI::InputName("g_PreviousDepth"))
                    .BindValid(RHI::InputName("g_PreviousDepthValid"));
                scope.ReadImage(RHI::AttachmentId("SceneColor")).Bind(RHI::InputName("g_SceneColor"));
                scope.ReadImage(RHI::AttachmentId("ResolvedVelocity")).Bind(RHI::InputName("g_Velocity"));
                // Same R32_FLOAT shader-read view over the typeless depth as LightingPass.
                scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT).Bind(RHI::InputName("g_Depth"));

                scope.Sampler(RHI::InputName("g_LinearSampler"),
                    RHI::SamplerState::Create(RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Clamp));

                scope.Constant(RHI::InputName("g_TemporalAAMinVarianceGamma"), settings->m_minVarianceGamma);
                scope.Constant(RHI::InputName("g_TemporalAAMaxVarianceGamma"), settings->m_maxVarianceGamma);
                scope.Constant(RHI::InputName("g_TemporalAAMotionRejectionPixels"), settings->m_motionRejectionPixels);
                scope.Constant(RHI::InputName("g_TemporalAADepthRejectionBias"), settings->m_depthRejectionBias);
                scope.Constant(RHI::InputName("g_ResetColorHistory"), settings->m_resetColorHistory ? 1u : 0u);

                scope.Draw(RHI::DrawLinear(3, 0)); // full-screen triangle
                scope.Close();
            })
            .Finalize()
        ;
    }
}
