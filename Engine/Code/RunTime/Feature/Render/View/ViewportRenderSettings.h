#pragma once

namespace Spark::Render
{
    enum class ViewportRenderMode
    {
        LitNoising, //!< Lighting before denoising.
        Lit,
        Normals,
        //!< Denoiser history confidence, inverted for display: red distrusts the diffuse
        //!< history, green the specular one; falls back to Lit when no denoiser runs.
        Confidence,
    };

    //! The viewport's requested settings in the world. CameraViewSystem copies them to its views.
    struct ViewportRenderSettings
    {
        ViewportRenderMode m_mode = ViewportRenderMode::Lit;

        // Normals only overrides presentation. The underlying scene uses denoised lighting.
        bool UsesDenoisedLighting() const { return m_mode != ViewportRenderMode::LitNoising; }
    };
}
