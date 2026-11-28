#pragma once

namespace Spark::Render
{
    enum class ViewportRenderMode
    {
        Lit, //!< Lighting before denoising.
        LitDenoising,
        Normals,
    };

    //! The viewport's requested settings in the world. CameraViewSystem copies them to its views.
    struct ViewportRenderSettings
    {
        ViewportRenderMode m_mode = ViewportRenderMode::LitDenoising;
    };
}
