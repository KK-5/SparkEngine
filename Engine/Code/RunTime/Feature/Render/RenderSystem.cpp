#include "RenderSystem.h"

#include <EASTL/optional.h>

#include <ECS/Tag.h>
#include <ECS/WorldContext.h>
#include <Log/ILogSystem.h>

#include <RHI/SwapChain/SwapChainDescriptor.h>
#include <RHI/SwapChain/SwapChain.h>
#include <RHI/Pipeline/RenderTargetLayout.h>
#include <RHI/Pipeline/PipelineStateDescriptor.h>
#include <RHI/Command/CommandList.h>
#include <RHI/Context/RHIContext.h>
#include <RHI/System/RHIHandleClearSystem.h>

#include <Pass/Pass.h>
#include <Pass/PassTag.h>
#include <Pass/PassContext.h>
#include <Pass/RenderPass.h>
#include <Pass/Component/PassComponents.h>
#include <Pass/Component/RHIComponents.h>

#include <Drawable/DrawTag.h>
#include <View/ViewportRenderSettings.h>

#include <RHI/Command/DrawArguments.h>

#include <Feature/AntiAliasing/Components.h>
#include <Feature/NRD/DenoisingSettings.h>
#include <Feature/DepthPre/DepthPrePass.h>
#include <Feature/GBuffer/GBufferPass.h>
#include <Feature/HZB/HZBPass.h>
#include <Feature/InstanceCulling/InstanceCullingPass.h>
#include <Feature/InstanceBinning/InstanceBinningPass.h>
#include <Feature/AmbientOcclusion/AmbientOcclusionPass.h>
#include <Feature/ScreenSpaceReflections/ScreenSpaceReflectionsPass.h>
#include <Feature/ShadowProjection/ShadowProjectionPass.h>
#include <Feature/Lighting/LightsPass.h>
#include <Feature/Lighting/DirectLightingPass.h>
#include <Feature/Lighting/ReSTIRDISamplingPass.h>
#include <Feature/Lighting/ReSTIRDITemporalPass.h>
#include <Feature/Lighting/ReSTIRDISpatialPass.h>
#include <Feature/Lighting/LightHistoryGradientPass.h>
#include <Feature/Lighting/RTXDIGradientPass.h>
#include <Feature/Lighting/ReGIRBuildPass.h>
#include <Feature/Lighting/IndirectDiffusePass.h>
#include <Feature/Lighting/ReflectionsPass.h>
#include <Feature/Shadow/ShadowPass.h>
#include <Feature/Skybox/SkyboxPass.h>
#include <Feature/Tonemap/TonemapPass.h>
#include <Feature/DebugDisplay/DebugDisplayPass.h>
#include <Feature/Velocity/VelocityResolvePass.h>
#include <Feature/TemporalAA/TemporalAAPass.h>
#include <Feature/Translucency/TranslucencyPass.h>
#include <Feature/SceneDownsample/SceneDownsamplePass.h>
#include <Feature/Bloom/BloomPass.h>
#include <Feature/UI/UIPass.h>

#include "../Window/IWindowSystem.h"
#include "../UI/UIBaseSystem.h"

namespace Spark::Render
{
    namespace
    {
        struct RenderFrameSettings
        {
            ViewportRenderSettings m_viewport;
            eastl::optional<AntiAliasing::AntiAliasingSettings> m_antiAliasing;
            DenoisingSettings m_denoising;
        };

        RenderFrameSettings FetchRenderSettings(const WorldContext* world)
        {
            RenderFrameSettings settings;
            if (!world)
            {
                return settings;
            }

            for (auto [entity, viewport] : world->GetView<ViewportRenderSettings>(ExcludeDeadTag).each())
            {
                settings.m_viewport = viewport;
                break;
            }
            for (auto [entity, antiAliasing] : world->GetView<AntiAliasing::AntiAliasingSettings>(ExcludeDeadTag).each())
            {
                settings.m_antiAliasing = antiAliasing;
                break;
            }
            for (auto [entity, denoising] : world->GetView<DenoisingSettings>(ExcludeDeadTag).each())
            {
                settings.m_denoising = denoising;
                break;
            }
            return settings;
        }
    }

    bool RenderSystem::InitRHIData()
    {
        auto rhi = Service<RHI::RHIInterface>::Get();
        if (!rhi)
        {
            LOG_ERROR("[RenderSystem] There is no RHI service.");
            return false;
        }

        RHI::Factory* factory = rhi->GetRHIFactory();
        if (!factory)
        {
            LOG_ERROR("[RenderSystem] Get RHI factory failed.");
            return false;
        }

        // Device is initialized by the caller (main) via rhi->InitDevice() before
        // RenderSystem::Init runs. RenderSystem is a pure consumer here.
        RHI::Device* device = rhi->GetDevice();
        if (!device)
        {
            LOG_ERROR("[RenderSystem] RHI device is not initialized — call "
                      "RHIInterface::InitDevice() before RenderSystem::Init().");
            return false;
        }

        // What the GPU-driven path needs of the device. It has no fallback, so a device
        // without all three does not run the renderer (TODO_GPUDrivenPlan.md D3).
        const RHI::DeviceFeatures& features = device->GetFeatures();
        if (!features.m_indirectMultiDrawSupported
            || !features.m_indirectDrawStartInstanceLocationSupported
            || !features.m_indirectDrawCountBufferSupported)
        {
            LOG_ERROR("[RenderSystem] The device cannot run the renderer: indirect multi-draw {}, "
                      "start instance location in indirect draws {}, indirect draw count buffer {}; "
                      "all three are required.",
                      features.m_indirectMultiDrawSupported ? "supported" : "unsupported",
                      features.m_indirectDrawStartInstanceLocationSupported ? "supported" : "unsupported",
                      features.m_indirectDrawCountBufferSupported ? "supported" : "unsupported");
            return false;
        }

        // Signal packing keeps the full-resolution lighting inputs and NRD targets live together.
        constexpr uint64_t transientImageBudgetInBytes = SPARK_WITH_NRD ? 416ull * 1024 * 1024 : 0;
        if (!m_renderGraph.Init(*device, transientImageBudgetInBytes))
        {
            LOG_ERROR("[RenderSystem] RenderGraph init failed.");
            return false;
        }

        auto window = Service<Window::IWindowSystem>::Get();
        if (!window)
        {
            LOG_ERROR("[RenderSystem] There is no window service.");
            return false;
        }

        m_swapChain = factory->CreateSwapChain();
        RHI::SwapChainDescriptor desc;
        desc.m_dimensions.m_imageCount = device->GetDescriptor().m_frameCountMax;
        desc.m_dimensions.m_imageFormat = RHI::Format::R8G8B8A8_UNORM;
        auto windowSize = window->GetWindowSize();
        desc.m_dimensions.m_imageHeight = windowSize.y;
        desc.m_dimensions.m_imageWidth = windowSize.x;
        desc.m_window = window->GetNativeHandle();
        RHI::ResultCode result = m_swapChain->Init(
            *device,
            m_renderGraph.GetCommandQueue(RHI::HardwareQueueClass::Graphics),
            desc);
        if (result != RHI::ResultCode::Success)
        {
            LOG_ERROR("[RenderSystem] Create swap chain failed!");
            return false;
        }
        m_requestedSwapChainSize = windowSize;

        if (!m_drawGroupSystem.Init(*device))
        {
            LOG_ERROR("[RenderSystem] DrawGroupSystem init failed.");
            return false;
        }
        if (!m_drawListCullingSystem.Init(*device))
        {
            LOG_ERROR("[RenderSystem] DrawListCullingSystem init failed.");
            return false;
        }

        return true;
    }

    void RenderSystem::SyncSwapChainToWindow()
    {
        auto* window = Service<Window::IWindowSystem>::Get();
        if (!window || !m_swapChain)
        {
            return;
        }

        const Math::Vector2Int windowSize = window->GetWindowSize();
        if (windowSize.x <= 0 || windowSize.y <= 0)
        {
            // Minimized: keep rendering into the swap chain as it is. Presenting to a
            // minimized window is legal, whereas skipping the frame would leave ImGui's
            // frame open — ImGui::Render only runs inside the graph, from UIPass.
            return;
        }

        if (windowSize == m_requestedSwapChainSize)
        {
            return;
        }

        if (m_renderGraph.ResizeSwapChain(windowSize))
        {
            m_requestedSwapChainSize = windowSize;
        }
    }

    bool RenderSystem::InitRenderUI()
    {
        RHI::ImGuiDescriptor desc;
        desc.m_rtvFormat = RHI::Format::R8G8B8A8_UNORM;
        desc.m_dsvFormat = RHI::Format::D32_FLOAT;
        auto* device = Service<RHI::RHIInterface>::Get()->GetDevice();
        m_rednerUI.Bind(*device, m_renderGraph.GetCommandQueue(RHI::HardwareQueueClass::Graphics), desc);
        return true;
    }

    void RenderSystem::SetUpSystemPasses(PassContext& passContext)
    {
        // Before every pass that draws meshes: it copies their new bytes into the pool.
        m_meshGeometrySystem.SetUp(passContext);
        // Before every pass that reads them: they write the material, geometry and instance
        // records, and the instance IDs, that changed.
        m_materialBindingSystem.SetUp(passContext);
        m_geometryBindingSystem.SetUp(passContext);
        m_instanceBindingSystem.SetUp(passContext);
        m_sceneBindingSystem.SetUp(passContext);
        m_rayTracingSceneSystem.SetUp(passContext);
        // After the TLAS build: a pick traces against the scene this frame.
        m_pickingSystem.SetUp(passContext);
    }

    void RenderSystem::SetUpDefaultPipeline()
    {
        auto& passContext = m_pipeline.GetPassContext();
        SetUpSystemPasses(passContext);

        // First: what each view sees, then each drawing pass's groups of it, which the passes
        // below draw the scene by.
        InstanceCullingPass::SetUp(passContext);
        InstanceBinningPass::SetUp(passContext);

        auto shadowPassCfg = ShadowPass::DefaultConfig();
        ShadowPass::SetUp(passContext, shadowPassCfg);

        auto depthPrePassCfg = DepthPrePass::DefaultConfig();
        DepthPrePass::SetUp(passContext, depthPrePassCfg);

        // GBuffer (base pass): depth-equal against DepthPrePass's SceneDepth, writes
        // Albedo/Normal/ORM MRT for the deferred lighting pass to sample.
        auto gbufferPassCfg = GBufferPass::DefaultConfig();
        GBufferPass::SetUp(passContext, gbufferPassCfg);

        auto velocityResolvePassCfg = VelocityResolvePass::DefaultConfig();
        VelocityResolvePass::SetUp(passContext, velocityResolvePassCfg);

        // Opaque lighting is direct-only, 1 spp. NRD prepares the signals before
        // composition. Shadow maps above remain available
        // to forward translucency; opaque visibility uses the TLAS instead.
        // Only the final spatial reservoir is shaded and retained for the next frame.
        ReGIRBuildPass::SetUp(passContext);
        ReSTIRDISamplingPass::SetUp(passContext);
        ReSTIRDITemporalPass::SetUp(passContext);
        ReSTIRDISpatialPass::SetUp(passContext);
        DirectLightingPass::SetUp(passContext);
        LightHistoryGradientPass::SetUp(passContext);
        RTXDIGradientPass::SetUp(passContext);
        auto& rhi = *Service<RHI::RHIInterface>::Get();
        m_nrdSystem.Init(*rhi.GetRHIFactory(), *rhi.GetDevice());
        m_nrdSystem.SetUp(passContext);
        DirectLightingPass::SetUpComposite(passContext);

        // The closest / furthest depth mip chains over the finished SceneDepth, on the frames
        // something reads them: screen-space reflections march the closest one.
        // HZBPass::SetUp(passContext);

        // Screen-space ambient occlusion from SceneDepth and GBufferNormal, which the two
        // indirect lighting passes multiply in. Before them: a reader is declared after its
        // producer.
        // AmbientOcclusionPass::SetUp(passContext);

        // Resolves the shadow atlas into ShadowMask, the screen-space visibility signal
        // the lighting reads instead of sampling the atlas itself.
        // auto shadowProjectionCfg = ShadowProjectionPass::DefaultConfig();
        // ShadowProjectionPass::SetUp(passContext, shadowProjectionCfg);

        // Deferred lighting, one pass per signal so each can be replaced on its own -- direct
        // light, indirect diffuse (later DDGI), reflections (later SSR). All three blend
        // additively into SceneColor, so this order is only for reading. After GBuffer,
        // before Skybox (which fills the sky they depth-cull).
        // auto lightsPassCfg = LightsPass::DefaultConfig();
        // LightsPass::SetUp(passContext, lightsPassCfg);

        // auto indirectDiffuseCfg = IndirectDiffusePass::DefaultConfig();
        // IndirectDiffusePass::SetUp(passContext, indirectDiffuseCfg);

        // What the mirror direction of each pixel sees on screen, which ReflectionsPass lays
        // over the environment's reflection.
        // ScreenSpaceReflectionsPass::SetUp(passContext);

        // auto reflectionsCfg = ReflectionsPass::DefaultConfig();
        // ReflectionsPass::SetUp(passContext, reflectionsCfg);

        // Skybox samples the baked cube into SceneColor (linear HDR) after depth pre.
        auto skyboxPassCfg = SkyboxPass::DefaultConfig();
        SkyboxPass::SetUp(passContext, skyboxPassCfg);

        // Translucent surfaces blend over the lit scene and the sky, back to front; before TAA
        // (BeforeDOF), so they are resolved with the rest.
        auto translucencyPassCfg = TranslucencyPass::DefaultConfig();
        TranslucencyPass::SetUp(passContext, translucencyPassCfg);

        // After everything that writes SceneColor; TonemapPass reads its output when enabled.
        auto temporalAAPassCfg = TemporalAAPass::DefaultConfig();
        TemporalAAPass::SetUp(passContext, temporalAAPassCfg);

        // Halves the finished scene color level by level, for bloom and later the exposure histogram.
        SceneDownsamplePass::SetUp(passContext);

        // Upsamples that chain back into the glow TonemapPass blends in.
        BloomPass::SetUp(passContext);

        // Final tonemap: samples the HDR SceneColor, AgX + gamma, writes the LDR
        // swap chain, which it imports. UIPass draws on top afterwards.
        auto tonemapPassCfg = TonemapPass::DefaultConfig();
        TonemapPass::SetUp(passContext, tonemapPassCfg);

        // Overlays the viewport's debug signal on the tonemapped image when one is asked for
        // (Normals / Confidence / Gradient); declares nothing, and is skipped, in Lit modes.
        // It pins itself after the tonemap with .From("TonemapPass"); UIPass still relies on
        // being declared last.
        auto debugDisplayPassCfg = DebugDisplayPass::DefaultConfig();
        DebugDisplayPass::SetUp(passContext, debugDisplayPassCfg);

        UIPass::SetUp(passContext, m_rednerUI);
    }

    void RenderSystem::InitInternal()
    {
        InitRHIData();

        // Shared render helpers are needed by custom pipelines too. Their resources are
        // released in ShutdownInternal.
        auto& rhiCtxForInit = *RHI::RHIExecuteContext::Current();
        m_sceneTextureSystem.Init(rhiCtxForInit, *Service<RHI::RHIInterface>::Get()->GetDevice());
        m_sceneBindingSystem.Init(rhiCtxForInit);
        m_viewBindingSystem.Init(rhiCtxForInit);
        m_materialBindingSystem.Init(rhiCtxForInit);
        m_meshGeometrySystem.Init(rhiCtxForInit);
        m_geometryBindingSystem.Init(rhiCtxForInit);
        m_reGIRSystem.Init(*Service<RHI::RHIInterface>::Get()->GetDevice());
        m_instanceBindingSystem.Init(rhiCtxForInit);
        m_rayTracingSceneSystem.Init(rhiCtxForInit);
        m_rayTracingBindingSystem.Init(rhiCtxForInit);
        m_pickingSystem.Init(rhiCtxForInit);
        m_shadowViewSystem.Init(rhiCtxForInit);
        m_shadowMaskSystem.Init(rhiCtxForInit);

        // ImportSwapChain materializes swap chain entities into the active RHIContext;
        // the context is owned and pushed by the RHI layer (see RHIInterface),
        // so by this point RHIExecuteContext::Current() is already valid.
        m_renderGraph.ImportSwapChain(*m_swapChain);

        InitRenderUI();

        PassExecuteContext::Push(m_pipeline.GetPassContext());
        DrawExecuteContext::Push(m_drawContext);

        TickBus::Handler::BusConnect();
    }

    void RenderSystem::ShutdownInternal()
    {
        TickBus::Handler::BusDisconnect();

        m_shadowMaskSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_cameraViewSystem.Shutdown();

        DrawExecuteContext::Pop();
        PassExecuteContext::Pop();

        // RenderGraph::Shutdown drains the GPU and destroys the swap chain
        // entities it imported into RHIContext. After that the swap chain
        // itself can be released — any in-flight Present has completed and
        // the imported ImageView entities are gone.
        m_renderGraph.Shutdown();
        m_nrdSystem.Shutdown(*RHI::RHIExecuteContext::Current());

        // Release native buffers the passes read, so only once the GPU is idle.
        m_drawListCullingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_drawGroupSystem.Shutdown(m_pipeline.GetPassContext());
        m_rayTracingBindingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_pickingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_rayTracingSceneSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_instanceBindingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_geometryBindingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_materialBindingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_sceneBindingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_reGIRSystem.Shutdown();
        m_sceneTextureSystem.Shutdown();
        m_viewBindingSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_shadowViewSystem.Shutdown(*RHI::RHIExecuteContext::Current());
        m_meshGeometrySystem.Shutdown(*RHI::RHIExecuteContext::Current());
        // Shutdown has retired the owners' handles; collect them before their pools are destroyed.
        RHI::RHIHandleClearSystem::Collect(*RHI::RHIExecuteContext::Current());
        Service<RHI::RHIInterface>::Get()->GetDevice()->FlushReleaseQueue();
    }

    void RenderSystem::OnTick(const FrameTime& time)
    {
        auto& passContext = *PassExecuteContext::Current();
        auto& rhiCtx = *RHI::RHIExecuteContext::Current();

        // Ahead of the graph, which picks this frame's back buffer by the current image index.
        SyncSwapChainToWindow();

        // Output is where the scene is displayed inside the swap chain: the editor viewport
        // panel, or the whole swap chain.
        const Math::Vector2Int swapChainSize(
            m_swapChain->GetDescriptor().m_dimensions.m_imageWidth,
            m_swapChain->GetDescriptor().m_dimensions.m_imageHeight);
        auto* ui = Service<UI::UIBaseSystem>::Get();
        const Math::Vector2Int outputOrigin = ui ? ui->GetFrameBufferPos()  : Math::Vector2Int(0, 0);
        const Math::Vector2Int outputSize   = ui ? ui->GetFrameBufferSize() : swapChainSize;
        // Screen percentage goes here. Must stay 1:1 until a temporal upscaler sits between
        // SceneColor and Tonemap, which reads its input pixel for pixel.
        const Math::Vector2Int renderSize = outputSize;

        // Snapshot the settings before building views. The editor draws later, in UIPass.
        const RenderFrameSettings settings = FetchRenderSettings(WorldExecuteContext::Current());

        // Produce this frame's views, then encode all of them in one place. A view created
        // just now still gets picked up by CompileShaderInputs later in this same frame.
        m_cameraViewSystem.Update(renderSize, outputOrigin, outputSize, swapChainSize, settings.m_viewport,
            settings.m_antiAliasing ? &*settings.m_antiAliasing : nullptr, time);
        // After the camera views: a directional light's ortho box follows the main view.
        m_shadowViewSystem.Update();
        // After the tiles are granted, before SceneBindingSystem marshals the slot it hands
        // each light into LightData.
        m_shadowMaskSystem.Update();
        m_viewBindingSystem.Update(time);
        m_nrdSystem.PrepareFrame(rhiCtx, time, settings.m_denoising);

        m_sceneTextureSystem.Update(rhiCtx);
        // Scene and instance bindings both read this frame's material slots.
        m_materialBindingSystem.Update();
        // Before the two below: what gets a geometry slot and an instance slot is what has
        // geometry, and the instance stores the geometry slot.
        m_meshGeometrySystem.Update();
        m_geometryBindingSystem.Update();
        m_reGIRSystem.Update(rhiCtx);
        // Publish mesh light slots before InstanceBindingSystem encodes their IDs.
        m_sceneBindingSystem.Update(time);
        // Last frame's draw preparation goes, before the encoding writes this frame's.
        m_drawContext.Clear();
        m_instanceBindingSystem.Update();
        m_rayTracingSceneSystem.Update();
        // What each view sees of the lists the CPU culls, from the instances the encoding listed.
        m_drawListCullingSystem.Update(rhiCtx, passContext, m_drawContext);
        // The groups of each pass from what the two above left.
        m_drawGroupSystem.Update(rhiCtx, passContext, m_drawContext);

        m_uiProcessFeature.Process();

        // After the encodings above, before the graph: latches a click for this frame's pick.
        m_pickingSystem.Update();

        m_renderGraph.ExecutePipeline(passContext, renderSize, outputSize);
        // The graph waited for the fences of a frame frameCountMax - 1 old, so this frame's
        // readback is complete.
        m_pickingSystem.EndFrame(rhiCtx);
        m_viewBindingSystem.AdvanceHistory(rhiCtx, time);
        m_swapChain->Present();
    }
}
