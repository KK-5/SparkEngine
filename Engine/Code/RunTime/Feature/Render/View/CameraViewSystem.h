#pragma once

#include <Math/Vector2.h>
#include <RHI/Context/RHIContext.h>
#include <Tick/FrameTime.h>

namespace Spark::AntiAliasing
{
    struct AntiAliasingSettings;
}

namespace Spark::Render
{
    struct ViewportRenderSettings;

    //! A view PRODUCER: reconciles MainViewTag view entities against the world's cameras
    //! every frame — find-or-create per camera, refresh its View and settings, reap the orphans.
    //! ViewBindingSystem encodes the g_Views row for each view, regardless of its producer.
    //!
    //! A ShadowViewSystem (lights -> N views each) would sit beside this one, not inside it.
    //!
    //! Not an ISystem: a plain helper owned by RenderSystem and driven from
    //! RenderSystem::OnTick, sequenced before the encoding step.
    //!
    //! Camera views run temporal passes, so each opts into a ViewHistory. The resolved AA
    //! settings determine whether its view gets ViewTemporalAA and sub-pixel jitter.
    //!
    //! Post-process settings (ViewBloom, ViewAmbientOcclusion, ViewScreenSpaceReflection,
    //! ViewTonemap) come from the scene's post-process volumes, the highest priority per group,
    //! unless the camera carries that group itself.
    class CameraViewSystem
    {
    public:
        //! outputOrigin / outputSize place the image inside the displayed target of size
        //! outputBufferSize. Aspect follows outputSize: renderSize is it scaled and rounded per axis.
        void Update(const Math::Vector2Int& renderSize,
                    const Math::Vector2Int& outputOrigin, const Math::Vector2Int& outputSize,
                    const Math::Vector2Int& outputBufferSize,
                    const ViewportRenderSettings& viewportSettings,
                    const AntiAliasing::AntiAliasingSettings* antiAliasingSettings,
                    const FrameTime& time);
        void Shutdown();

    private:
        bool m_bloomTieLogged                 = false;
        bool m_ambientOcclusionTieLogged      = false;
        bool m_screenSpaceReflectionTieLogged = false;
        bool m_tonemapTieLogged               = false;
    };
}
