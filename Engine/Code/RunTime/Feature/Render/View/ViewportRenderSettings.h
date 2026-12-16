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
        //!< The direct light gradient behind that confidence: red the specular lobe's relative
        //!< change, green how much of the probe is specular, blue the diffuse lobe's relative
        //!< change. All ratios, so the view needs no exposure.
        Gradient,
        ReGIRCells, //!< The world-space Onion cell at each visible surface.
        InitialReservoirEnergy,
        TemporalReservoirEnergy,
        SpatialReservoirEnergy,
        SpatialReservoirWeight,
        TemporalWinner,
    };

    //! The viewport's requested settings in the world. CameraViewSystem copies them to its views.
    struct ViewportRenderSettings
    {
        ViewportRenderMode m_mode = ViewportRenderMode::Lit;

        // Normals only overrides presentation. The underlying scene uses denoised lighting.
        bool UsesDenoisedLighting() const { return m_mode != ViewportRenderMode::LitNoising; }
    };
}
