#pragma once

#include <ECS/ISystem.h>
#include <Tick/TickOrder.h>
#include <Tick/TickBus.h>

#include <RHI/RHIInterface.h>
#include <RHI/Factory.h>
#include <RHI/RenderTargetContext/RenderTargetContext.h>

#include "Pass/Pipeline.h"

#include "RenderGraph/RenderGraph.h"

#include "Feature/UI/RenderUI.h"
#include "Feature/UI/UIProcessFeature.h"
#include "Feature/NRD/NRDSystem.h"
#include "Binding/View/ViewBindingSystem.h"
#include "View/CameraViewSystem.h"
#include "View/ShadowViewSystem.h"
#include "View/ShadowMaskSystem.h"
#include "Binding/Scene/SceneBindingSystem.h"
#include "Binding/Geometry/GeometryBindingSystem.h"
#include "Binding/Instance/InstanceBindingSystem.h"
#include "Binding/Material/MaterialBindingSystem.h"
#include "Binding/RayTracing/RayTracingBindingSystem.h"
#include "DrawList/DrawGroupSystem.h"
#include "DrawList/DrawListCullingSystem.h"
#include "Geometry/MeshGeometrySystem.h"
#include "ReGIR/ReGIRSystem.h"
#include "RayTracing/RayTracingSceneSystem.h"
#include "Picking/PickingSystem.h"
#include "Scene/SceneTextureSystem.h"

namespace Spark::Render
{
    class RenderSystem final: 
        public ISystem,
        public TickBus::Handler
    {
    public:
        // ISystem
        void InitInternal() override;
        void ShutdownInternal() override;

        eastl::vector<HashString> Request() const override
        {
            return {"LogSystem"_hs, "WindowSystem"_hs, "InputSystem"_hs};
        }

        HashString GetName() const override
        {
            return "RenderSystem"_hs;
        }

        // TickBus
        void OnTick(const FrameTime& time) override;
        
        inline unsigned int GetTickOrder() const override 
        {
            return static_cast<unsigned int>(RenderSystemTickOrder);
        }

        //! Once per context, before passes consuming scene resources.
        void SetUpSystemPasses(PassContext& passContext);
        void SetUpDefaultPipeline();

    private:
        bool InitRHIData();
        bool InitRenderUI();

        void SyncSwapChainToWindow();

        Ptr<RHI::SwapChain> m_swapChain;

        //! Compared against the window size each frame. Deliberately the size we
        //! requested, not the descriptor's — that holds the native size the backend
        //! granted, and a backend that clamps it (Vulkan, against
        //! VkSurfaceCapabilities) would then disagree with the window every frame.
        Math::Vector2Int m_requestedSwapChainSize {0, 0};

        RenderUI m_rednerUI;
        UIProcessFeature m_uiProcessFeature;
        // Producers first, then the one encoding step, which serves all of them.
        CameraViewSystem  m_cameraViewSystem;
        ShadowViewSystem  m_shadowViewSystem;
        ShadowMaskSystem  m_shadowMaskSystem;
        ViewBindingSystem m_viewBindingSystem;
        NRDSystem         m_nrdSystem;
        SceneTextureSystem m_sceneTextureSystem;
        SceneBindingSystem m_sceneBindingSystem;
        MaterialBindingSystem m_materialBindingSystem;
        MeshGeometrySystem    m_meshGeometrySystem;
        GeometryBindingSystem m_geometryBindingSystem;
        ReGIRSystem           m_reGIRSystem;
        InstanceBindingSystem m_instanceBindingSystem;
        RayTracingSceneSystem m_rayTracingSceneSystem;
        RayTracingBindingSystem m_rayTracingBindingSystem;
        PickingSystem         m_pickingSystem;
        DrawListCullingSystem m_drawListCullingSystem;
        DrawGroupSystem       m_drawGroupSystem;
        DrawContext           m_drawContext;

        Pipeline    m_pipeline {"default"};
        RenderGraph m_renderGraph;
    };
}
