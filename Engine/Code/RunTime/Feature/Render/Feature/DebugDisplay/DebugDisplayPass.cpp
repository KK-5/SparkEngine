#include "DebugDisplayPass.h"

#include <RHI/HardwareQueue.h>
#include <RHI/Command/DrawItem.h>

#include <Pass/PassContext.h>
#include <Pass/PassTag.h>
#include <Pass/RenderPass.h>

#include <Binding/View/ViewBinding.h>
#include <ReGIR/ReGIRParameters.h>
#include <View/MainView.h>
#include <View/ViewTags.h>
#include <View/ViewportRenderSettings.h>

#include <Feature/Lighting/LightHistoryGradientPass.h>
#include <Feature/Lighting/ReSTIRDIReservoir.h>
#include <Feature/Lighting/RTXDIGradientPass.h>
#include <Feature/NRD/NRDInputPass.h>
#include <Feature/NRD/NRDViewOutput.h>
#include <Feature/PostProcess/FullScreenPass.h>

namespace Spark::Render
{
    namespace
    {
        //! The debug signal this frame presents, or Lit when the tonemap's image stands.
        //!
        //! One mode per frame, not one per view: a Scope's constants are shared by every view
        //! it draws (only viewIndex is rewritten per view, see RenderGraphExecuter), and the
        //! signal's inputs are bound per pass. Viewports showing different modes at once would
        //! need the mode carried per view and the inputs bound per view, so it stays one mode
        //! for the frame until something needs more.
        ViewportRenderMode FindDebugMode(RHI::RHIContext& ctx)
        {
            const ViewportRenderSettings* settings =
                FindFirstViewComponent<OutputViewTag, ViewportRenderSettings>(ctx);
            const ViewportRenderMode mode = settings != nullptr ? settings->m_mode : ViewportRenderMode::Lit;

            // Confidence reads the denoiser's history, so it exists only while one runs; with
            // none there is nothing to distrust, and the frame presents the tonemap instead.
            if (mode == ViewportRenderMode::Confidence && FindMainViewComponent<NRDViewOutput>(ctx) == nullptr)
            {
                return ViewportRenderMode::Lit;
            }
            return mode;
        }
    }

    RenderPassConfig DebugDisplayPass::DefaultConfig()
    {
        // The target is the swap chain TonemapPass just wrote, so the color format must match
        // it (R8G8B8A8_UNORM, see RenderSystem::InitRHIData). No depth: the full-screen
        // triangle covers the view rect.
        return PostProcess::FullScreenPassConfig(
            "engine://Shaders/DebugDisplay/DebugDisplay.hlsl", RHI::Format::R8G8B8A8_UNORM);
    }

    void DebugDisplayPass::SetUp(PassContext& ctx, const RenderPassConfig& cfg)
    {
        SPARK_RENDER_PASS(ctx, "DebugDisplayPass")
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

                const ViewportRenderMode mode = FindDebugMode(rhiContext);
                if (mode == ViewportRenderMode::Lit || mode == ViewportRenderMode::LitNoising)
                {
                    // Declaring nothing skips the pass this frame: Lit is TonemapPass's to
                    // present, and this pass has nothing to add to it.
                    return;
                }

                const bool showNormals = mode == ViewportRenderMode::Normals;
                const bool showConfidence = mode == ViewportRenderMode::Confidence;
                const bool showGradient = mode == ViewportRenderMode::Gradient;
                const bool showReGIR = mode == ViewportRenderMode::ReGIRCells;
                const bool showWeight = mode == ViewportRenderMode::SpatialReservoirWeight;
                const bool initialEnergy = mode == ViewportRenderMode::InitialReservoirEnergy;
                const bool temporalEnergy = mode == ViewportRenderMode::TemporalReservoirEnergy;
                const bool showEnergy = initialEnergy || temporalEnergy
                    || mode == ViewportRenderMode::SpatialReservoirEnergy;
                const bool showWinner = mode == ViewportRenderMode::TemporalWinner;
                const bool readsMainView = showConfidence || showGradient || showReGIR || showWeight || showEnergy || showWinner;
                const auto* mainView = readsMainView
                    ? FindFirstViewComponent<MainViewTag, ViewIndex>(rhiContext) : nullptr;
                if (readsMainView && !mainView)
                {
                    return;
                }

                const RHI::AttachmentId reGIRParameters("ReGIRParameters");
                if (showReGIR && !p.ImportShared<ReGIRParameterBufferTag>(reGIRParameters))
                {
                    return;
                }

                p.ImportShared<ViewBufferTag>(RHI::AttachmentId("Views"));
                // The same swap chain TonemapPass imported; a name may be imported again for the
                // same resource, so the import itself is order-free. The write is not: see the
                // .From below.
                p.Import(RHI::AttachmentId("SwapChain"), p.GetCurrentSwapChainResource());

                // Load, not Clear: outside the view rect the tonemapped image stands (the
                // editor's other panels, another viewport). The triangle covers every pixel
                // inside the rect, so nothing of the tonemap shows through it.
                RHI::AttachmentLoadStoreAction load;
                load.m_loadAction  = RHI::AttachmentLoadAction::Load;
                load.m_storeAction = RHI::AttachmentStoreAction::Store;

                constexpr bool useReference = RTXDIGradientReference::kUseReferenceConfidence;
                auto scope = p.Scope();
                scope.ReadBuffer(RHI::AttachmentId("Views"));
                // Explicitly after the tonemap's write: the two are not interchangeable.
                // TonemapPass clears the whole swap chain and draws the Lit image, this pass only
                // overwrites the view rect on top of it, so the other order would have the clear
                // wipe the signal. .From says that in the graph instead of leaving it to the pass
                // declaration order: a write that takes a resource .From(P) goes right after P's
                // write. TonemapPass always writes the swap chain, so P is always there.
                scope.RenderTarget(RHI::AttachmentId("SwapChain"), load).From("TonemapPass");
                scope.Constant(RHI::InputName("showNormals"), showNormals ? 1u : 0u);
                scope.Constant(RHI::InputName("showConfidence"), showConfidence ? 1u : 0u);
                scope.Constant(RHI::InputName("showGradient"), showGradient ? 1u : 0u);
                scope.Constant(RHI::InputName("gradientBlockSize"),
                    useReference ? RTXDIGradientReference::kGradFactor : LightHistoryConfidence::kProbeBlockSize);
                scope.Constant(RHI::InputName("showReGIR"), showReGIR ? 1u : 0u);
                scope.Constant(RHI::InputName("showReservoirWeight"), showWeight ? 1u : 0u);
                scope.Constant(RHI::InputName("showReservoirEnergy"), showEnergy ? 1u : 0u);
                scope.Constant(RHI::InputName("showTemporalWinner"), showWinner ? 1u : 0u);
                scope.Constant(RHI::InputName("mainViewIndex"), mainView ? mainView->m_index : 0u);
                // Only the signal being presented: the shader reads no input this Scope leaves
                // unbound, and the others' resources need not exist this frame.
                if (showWeight || showEnergy)
                {
                    const auto& weights = initialEnergy ? ReSTIRDIReservoirs::InitialWeights
                        : temporalEnergy ? ReSTIRDIReservoirs::TemporalWeights : ReSTIRDIReservoirs::FinalWeights;
                    scope.ReadImage(weights).Bind(RHI::InputName("g_ReservoirWeights"));
                }
                else if (showWinner)
                {
                    scope.ReadImage(ReSTIRDIReservoirs::TemporalWinner).Bind(RHI::InputName("g_TemporalWinner"));
                }
                else if (showReGIR)
                {
                    scope.ReadBuffer(reGIRParameters);
                    scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                        .Bind(RHI::InputName("g_SceneDepth"));
                }
                else if (showNormals)
                {
                    scope.ReadImage(RHI::AttachmentId("GBufferNormal")).Bind(RHI::InputName("g_GBufferNormal"));
                    scope.ReadImage(RHI::AttachmentId("SceneDepth")).Format(RHI::Format::R32_FLOAT)
                        .Bind(RHI::InputName("g_SceneDepth"));
                }
                else if (showConfidence)
                {
                    scope.ReadImage(NRDInputs::HistoryConfidenceDiffuse).Bind(RHI::InputName("g_DiffConfidence"));
                    scope.ReadImage(NRDInputs::HistoryConfidenceSpecular).Bind(RHI::InputName("g_SpecConfidence"));
                }
                else if (showGradient)
                {
                    const auto& gradient = useReference
                        ? RTXDIGradientReference::FilteredGradient() : LightHistoryConfidence::Gradient;
                    scope.ReadImage(gradient).Bind(RHI::InputName("g_LightGradient"));
                    scope.Sampler(RHI::InputName("g_GradientSampler"), RHI::SamplerState::Create(
                        RHI::FilterMode::Linear, RHI::FilterMode::Linear, RHI::AddressMode::Clamp));
                }
                scope.Draw(RHI::DrawLinear(3, 0)); // full-screen triangle, once per view rect
                scope.Close();
            })
            .Finalize()
        ;
    }
}
