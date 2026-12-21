#pragma once

namespace Spark::Render
{
    enum class ViewportRenderMode
    {
        LitNoising, //!< Lighting before denoising.
        Lit,
        Normals,
        //! Inverted ReSTIR DI history confidence. Red is diffuse, green is specular.
        Confidence,
        //! Filtered relative lighting change with the same channel layout as Confidence.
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
