#pragma once

namespace Spark::Render
{
    enum class ViewportRenderMode;
}

namespace Editor
{
    //! The row under the menu bar: transform tools, play / build, the viewport's own
    //! controls, and what the frame cost.
    class Toolbar final
    {
    public:
        //! Height in screen pixels, so the caller can leave room for it.
        static float Height();

        Spark::Render::ViewportRenderMode Draw(Spark::Render::ViewportRenderMode viewMode);

    private:
        enum class Tool
        {
            Select,
            Move,
            Rotate,
            Scale,
        };

        enum class Space
        {
            World,
            Local,
        };

        //! What the viewport draws on top of the scene.
        struct Overlays
        {
            bool m_grid      = true;
            bool m_collision = false;
            bool m_icons     = true;
            bool m_stats     = false;
        };

        Tool     m_tool     = Tool::Move;
        Space    m_space    = Space::World;
        Overlays m_overlays;
        float    m_cameraSpeed = 10.f;
    };
}
