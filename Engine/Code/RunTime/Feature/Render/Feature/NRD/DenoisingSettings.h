#pragma once

namespace Spark::Render
{
    //! Editable RELAX settings for the current render session.
    struct DenoisingSettings
    {
        float m_diffusePrepassBlurRadius = 0.0f;
        float m_specularPrepassBlurRadius = 50.0f;
        int   m_atrousIterations = 5;

        float m_diffusePhiLuminance = 2.0f;
        float m_specularPhiLuminance = 1.0f;
        float m_minHitDistanceWeight = 0.1f;
        float m_depthThreshold = 0.003f;
        float m_lobeAngleFraction = 0.5f;
        float m_roughnessFraction = 0.15f;
        bool  m_enableRoughnessEdgeStopping = true;
        bool  m_enableAntiFirefly = false;

        float m_diffuseHistorySeconds = 0.5f;
        float m_specularHistorySeconds = 0.5f;
        float m_diffuseFastHistorySeconds = 0.2f;
        float m_specularFastHistorySeconds = 0.04f;
        float m_fastHistoryClampingSigmaScale = 2.0f;
        int   m_historyFixFrames = 0;
    };
}
